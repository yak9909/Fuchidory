// Fuchidory - After Effects effect host: parameters, SmartFX pre-render / render (CPU and CUDA).
// The drawing itself is done by the engine (src/engine over src/core and src/gpu), reached through fd_engine_loader.
#include "AEConfig.h"
#include "entry.h"
#include "AE_Effect.h"
#include "AE_EffectCB.h"
#include "AE_EffectCBSuites.h"
#include "AE_Macros.h"
#include "AEFX_SuiteHelper.h"
#include "AEFX_SuiteHandlerTemplate.h"
#include "Param_Utils.h"
#include "AE_EffectGPUSuites.h"
#include "AE_GeneralPlug.h"

#include "fuchidory.h"
#include "fd_params.h"
#include "fd_params_txt.h"
#include "fd_engine_loader.h"
#include "fd_engine_params.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <atomic>
#include <mutex>
#include <cstdarg>
#include <chrono>
#define NOMINMAX
#include <windows.h>
#include <new>
#include <vector>
#include <memory>
#include "fd_capture.h"

namespace {

// debug log: FUCHIDORY_LOG=<file> appends a line per command and per render (wall-clock time to the millisecond and the
// thread first, so renders AE runs at once can be told apart)
void Log(const char* fmt, ...) {
  const char* path = std::getenv("FUCHIDORY_LOG"); if (!path) return;
  SYSTEMTIME st; GetLocalTime(&st); const unsigned long tid = GetCurrentThreadId();
  static std::mutex m; std::lock_guard<std::mutex> l(m);
  if (FILE* f = std::fopen(path, "a")) { std::fprintf(f, "%02d:%02d:%02d.%03d t%05lu ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, tid);
    va_list ap; va_start(ap, fmt); std::vfprintf(f, fmt, ap); va_end(ap); std::fputc(10, f); std::fclose(f); }
}
inline bool Logging() { return std::getenv("FUCHIDORY_LOG") != nullptr; }
inline double NowMs() { LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f); return 1000.0 * (double)c.QuadPart / (double)f.QuadPart; }

// ---------------------------------------------------------------- about / setup
PF_Err About(PF_InData* in_data, PF_OutData* out_data) {
  PF_SPRINTF(out_data->return_msg, "%s v%d.%d\r%s", FD_NAME, FD_MAJOR_VERSION, FD_MINOR_VERSION, FD_DESCRIPTION);
  return PF_Err_NONE;
}

PF_Err GlobalSetup(PF_InData* in_data, PF_OutData* out_data) {
  out_data->my_version = PF_VERSION(FD_MAJOR_VERSION, FD_MINOR_VERSION, FD_BUG_VERSION, PF_Stage_DEVELOP, FD_BUILD_VERSION);
  // NON_PARAM_VARY: on here and in the PiPL so QueryDynamicFlags may set it (polygonize motion); a flag it sets that the
  // PiPL lacks is an error that stops aerender (sweep, 2026-12-10). QueryDynamicFlags clears it when nothing moves.
  out_data->out_flags = PF_OutFlag_DEEP_COLOR_AWARE | PF_OutFlag_I_EXPAND_BUFFER | PF_OutFlag_SEND_UPDATE_PARAMS_UI | PF_OutFlag_NON_PARAM_VARY;
  out_data->out_flags2 = PF_OutFlag2_SUPPORTS_QUERY_DYNAMIC_FLAGS | PF_OutFlag2_PARAM_GROUP_START_COLLAPSED_FLAG | PF_OutFlag2_SUPPORTS_SMART_RENDER |
                         PF_OutFlag2_FLOAT_COLOR_AWARE | PF_OutFlag2_SUPPORTS_THREADED_RENDERING | PF_OutFlag2_SUPPORTS_GPU_RENDER_F32 |
                         PF_OutFlag2_I_MIX_GUID_DEPENDENCIES;
  return PF_Err_NONE;
}

// What AE's frame cache must also depend on besides the parameters and the input (I_MIX_GUID_DEPENDENCIES): the build.
// AE's disk cache outlives the process, and with the same parameters it returns frames drawn by an earlier build without
// rendering (DupliX docs/ae-test-harness.md 4.4). Mixed: this .aex file's last-write time and size, the engine DLL's
// (hot reload: it can change without the .aex), and FUCHIDORY_CACHE_SALT (tests pass a new one each run).
// AE requires the call in every PreRender (an "internal verification failure" stops the render otherwise).
std::string AexBuildId() {
  HMODULE self = nullptr; char id[96] = "aex ?";
  if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)&AexBuildId, &self)) {
    wchar_t path[MAX_PATH] = L""; WIN32_FILE_ATTRIBUTE_DATA fa;
    if (GetModuleFileNameW(self, path, MAX_PATH) && GetFileAttributesExW(path, GetFileExInfoStandard, &fa))
      std::snprintf(id, sizeof(id), "aex %08lx%08lx %lu", fa.ftLastWriteTime.dwHighDateTime, fa.ftLastWriteTime.dwLowDateTime, fa.nFileSizeLow);
  }
  return id;
}
PF_Err MixBuildIntoGuid(PF_InData* in_data, PF_PreRenderExtra* extra, const FdEngine* E) {
  static const std::string aex = AexBuildId();
  static const std::string salt = [] { const char* s = std::getenv("FUCHIDORY_CACHE_SALT"); return std::string(s ? s : ""); }();
  char b[384]; const int n = std::snprintf(b, sizeof(b), "Fuchidory|%s|engine %016llx %llu|salt %s", aex.c_str(), E->dllTime, E->dllSize, salt.c_str());
  return extra->cb->GuidMixInPtr(in_data->effect_ref, (A_u_long)std::max(0, std::min(n, (int)sizeof(b) - 1)), b);
}

// default gradient: the preview's three stops, the rest evenly spaced greys (hidden until the count includes them)
struct StopDef { double pos; unsigned char r, g, b; };
const StopDef kStops[3] = { { 0, 255, 210, 63 }, { 50, 255, 77, 109 }, { 100, 91, 60, 196 } };

PF_Err ParamsSetup(PF_InData* in_data, PF_OutData* out_data) {
  PF_ParamDef def;
  // stroke
  AEFX_CLR_STRUCT(def); PF_ADD_POPUP("Position", 3, 1, "Outside|Center|Inside", P_POSITION);
  PF_ADD_FLOAT_SLIDERX("Size", 0, 2000, 0, 200, 16, PF_Precision_TENTHS, 0, 0, P_SIZE);
  PF_ADD_FLOAT_SLIDERX("Distance", -500, 2000, -100, 200, 0, PF_Precision_TENTHS, 0, 0, P_DISTANCE);
  PF_ADD_FLOAT_SLIDERX("Blur (%)", 0, 200, 0, 200, 0, PF_Precision_TENTHS, 0, 0, P_BLUR);
  AEFX_CLR_STRUCT(def); PF_ADD_POPUP("Overlap", 2, 1, "Merge|Independent", P_OVERLAP);
  AEFX_CLR_STRUCT(def); PF_ADD_POPUP("Corner", 3, 1, "Round|Miter|Bevel", P_JOIN);
  PF_ADD_FLOAT_SLIDERX("Sharpness", 2, 100, 2, 20, 4, PF_Precision_TENTHS, 0, 0, P_MITER);
  PF_ADD_CHECKBOXX("Anti-alias", TRUE, 0, P_AA);
  // colour
  PF_ADD_TOPICX("Color", 0, P_COLOR_TOPIC);
  AEFX_CLR_STRUCT(def); PF_ADD_POPUP("Fill", 2, 1, "Solid|Gradient", P_FILL);
  AEFX_CLR_STRUCT(def); PF_ADD_COLOR("Color", 255, 90, 54, P_COLOR);
  AEFX_CLR_STRUCT(def); PF_ADD_POPUP("Interpolation", 6, 1, "OKLab|OKLCH (hue)|Linear RGB|RGB|HSV|Step", P_INTERP);
  AEFX_CLR_STRUCT(def); PF_ADD_POPUP("Gradient shape", 4, 1, "Radial (from center)|Along the line|Across the border|Linear", P_GSHAPE);
  AEFX_CLR_STRUCT(def); PF_ADD_POINT("Radial center", 50, 50, FALSE, P_RAD_CENTER);
  PF_ADD_FLOAT_SLIDERX("Repeat", 0.1, 100, 0.1, 20, 1, PF_Precision_HUNDREDTHS, 0, 0, P_LOOPS);
  PF_ADD_FLOAT_SLIDERX("Offset (%)", -10000, 10000, 0, 100, 0, PF_Precision_TENTHS, 0, 0, P_LOOP_OFF);
  PF_ADD_FLOAT_SLIDERX("Seam blur (%)", 0, 100, 0, 100, 20, PF_Precision_INTEGER, 0, 0, P_LOOP_SEAM);
  AEFX_CLR_STRUCT(def); PF_ADD_POPUP("Base", 4, 1, "Each part|Whole path|Border outline|Visible part (trim)", P_ALONG_BASE);
  PF_ADD_CHECKBOXX("Fit repeat to length", FALSE, 0, P_ALONG_FIT);
  AEFX_CLR_STRUCT(def); PF_ADD_POPUP("Overlaps", 2, 1, "Blend colors|Stack in order", P_LINE_ORDER);
  PF_ADD_FLOAT_SLIDERX("Repeat across", 1, 100, 1, 12, 1, PF_Precision_INTEGER, 0, 0, P_ACROSS_REPEAT);
  AEFX_CLR_STRUCT(def); PF_ADD_POINT("Linear center", 50, 50, FALSE, P_LIN_CENTER);
  AEFX_CLR_STRUCT(def); PF_ADD_ANGLE("Linear angle", 0, P_LIN_ANGLE);
  PF_ADD_FLOAT_SLIDERX("Linear width", 1, 20000, 10, 1200, 400, PF_Precision_INTEGER, 0, 0, P_LIN_WIDTH);
  PF_ADD_CHECKBOXX("Reverse", FALSE, 0, P_REVERSE);
  PF_ADD_TOPICX("Gradient stops", 0, P_STOPS_TOPIC);
  PF_ADD_FLOAT_SLIDERX("Stop count", 2, FD_MAX_STOPS, 2, FD_MAX_STOPS, 3, PF_Precision_INTEGER, 0, 0, P_STOP_COUNT);
  for (int k = 0; k < FD_MAX_STOPS; k++) {
    char name[32]; std::snprintf(name, sizeof(name), "Stop %d", k + 1);
    PF_ADD_TOPICX(name, 0, stopParam(k, 0));
    unsigned char r = 128, g = 128, b = 128; double pos = 100.0 * k / (FD_MAX_STOPS - 1);
    if (k < 3) { r = kStops[k].r; g = kStops[k].g; b = kStops[k].b; pos = kStops[k].pos; }
    AEFX_CLR_STRUCT(def); PF_ADD_COLOR("Color", r, g, b, stopParam(k, 1));
    PF_ADD_FLOAT_SLIDERX("Opacity (%)", 0, 100, 0, 100, 100, PF_Precision_INTEGER, 0, 0, stopParam(k, 2));
    PF_ADD_FLOAT_SLIDERX("Location (%)", 0, 100, 0, 100, pos, PF_Precision_TENTHS, 0, 0, stopParam(k, 3));
    PF_ADD_FLOAT_SLIDERX("Midpoint (%)", 1, 99, 1, 99, 50, PF_Precision_INTEGER, 0, 0, stopParam(k, 4));
    AEFX_CLR_STRUCT(def); PF_END_TOPIC(stopParam(k, 5));
  }
  AEFX_CLR_STRUCT(def); PF_END_TOPIC(P_COLOR_END);
  AEFX_CLR_STRUCT(def); PF_END_TOPIC(P_COLOR_TOPIC_END);
  // trim
  PF_ADD_TOPICX("Trim paths", 0, P_TRIM_TOPIC);
  PF_ADD_CHECKBOXX("Enable trim", FALSE, 0, P_TRIM_ON);
  PF_ADD_FLOAT_SLIDERX("Start (%)", 0, 100, 0, 100, 0, PF_Precision_TENTHS, 0, 0, P_TRIM_START);
  PF_ADD_FLOAT_SLIDERX("End (%)", 0, 100, 0, 100, 100, PF_Precision_TENTHS, 0, 0, P_TRIM_END);
  AEFX_CLR_STRUCT(def); PF_ADD_ANGLE("Offset", 0, P_TRIM_OFF);
  AEFX_CLR_STRUCT(def); PF_ADD_POPUP("Multiple contours", 2, 1, "Simultaneously|Individually (in order)", P_TRIM_MULTI);
  AEFX_CLR_STRUCT(def); PF_ADD_POPUP("Order", 4, 1, "From top left|Largest first|From left|From top", P_TRIM_ORDER);
  AEFX_CLR_STRUCT(def); PF_ADD_ANGLE("Start direction", 0, P_TRIM_ANGLE);
  AEFX_CLR_STRUCT(def); PF_ADD_POPUP("Direction", 2, 1, "Clockwise|Counterclockwise", P_TRIM_DIR);
  AEFX_CLR_STRUCT(def); PF_ADD_POPUP("Line cap", 3, 1, "Butt|Round|Projecting", P_CAP);
  AEFX_CLR_STRUCT(def); PF_ADD_POPUP("Cap squashed first", 2, 1, "End|Start", P_CAP_SQUASH);
  AEFX_CLR_STRUCT(def); PF_END_TOPIC(P_TRIM_TOPIC_END);
  // dash
  PF_ADD_TOPICX("Dashes", 0, P_DASH_TOPIC);
  PF_ADD_CHECKBOXX("Enable dashes", FALSE, 0, P_DASH_ON);
  PF_ADD_FLOAT_SLIDERX("Dash", 0.5, 5000, 0.5, 200, 20, PF_Precision_TENTHS, 0, 0, P_DASH_LEN);
  PF_ADD_FLOAT_SLIDERX("Gap", 0, 5000, 0, 200, 12, PF_Precision_TENTHS, 0, 0, P_DASH_GAP);
  PF_ADD_FLOAT_SLIDERX("Dash offset", -100000, 100000, -500, 500, 0, PF_Precision_TENTHS, 0, 0, P_DASH_OFF);
  PF_ADD_CHECKBOXX("Fit dashes to length", TRUE, 0, P_DASH_FIT);
  AEFX_CLR_STRUCT(def); PF_END_TOPIC(P_DASH_TOPIC_END);
  // polygonize
  PF_ADD_TOPICX("Polygonize", 0, P_POLY_TOPIC);
  PF_ADD_CHECKBOXX("Enable polygonize", FALSE, 0, P_POLY_ON);
  PF_ADD_FLOAT_SLIDERX("Simplify", 0.5, 500, 0.5, 80, 6, PF_Precision_TENTHS, 0, 0, P_POLY_SIMPLIFY);
  PF_ADD_FLOAT_SLIDERX("Keep corners above", 10, 180, 10, 180, 45, PF_Precision_INTEGER, 0, 0, P_POLY_CORNER);
  PF_ADD_FLOAT_SLIDERX("Detail", 0, 8, 0, 8, 0, PF_Precision_INTEGER, 0, 0, P_POLY_DETAIL);
  PF_ADD_FLOAT_SLIDERX("Roughness", 0, 200, 0, 40, 0, PF_Precision_TENTHS, 0, 0, P_POLY_ROUGH);
  AEFX_CLR_STRUCT(def); PF_ADD_POPUP("Motion", 3, 1, "Fixed|Smooth|Boil (on twos...)", P_POLY_MOTION);
  PF_ADD_FLOAT_SLIDERX("Speed (/s)", 0, 50, 0, 5, 1, PF_Precision_HUNDREDTHS, 0, 0, P_POLY_SPEED);
  PF_ADD_FLOAT_SLIDERX("Hold (frames)", 1, 60, 1, 12, 3, PF_Precision_INTEGER, 0, 0, P_POLY_HOLD);
  PF_ADD_FLOAT_SLIDERX("Seed", 0, 99999, 0, 999, 1, PF_Precision_INTEGER, 0, 0, P_POLY_SEED);
  AEFX_CLR_STRUCT(def); PF_END_TOPIC(P_POLY_TOPIC_END);
  // halftone
  PF_ADD_TOPICX("Halftone", 0, P_HT_TOPIC);
  PF_ADD_CHECKBOXX("Enable halftone", FALSE, 0, P_HT_ON);
  AEFX_CLR_STRUCT(def); PF_ADD_POPUP("Dot shape", 3, 1, "Circle|Square|Triangle", P_HT_SHAPE);
  PF_ADD_FLOAT_SLIDERX("Cell size", 1, 500, 3, 60, 10, PF_Precision_TENTHS, 0, 0, P_HT_CELL);
  AEFX_CLR_STRUCT(def); PF_ADD_ANGLE("Screen angle", 45, P_HT_ANGLE);
  AEFX_CLR_STRUCT(def); PF_ADD_ANGLE("Dot rotation", 0, P_HT_SHAPE_ROT);
  AEFX_CLR_STRUCT(def); PF_END_TOPIC(P_HT_TOPIC_END);
  // detection
  PF_ADD_TOPICX("Contour detection", 0, P_DETECT_TOPIC);
  PF_ADD_FLOAT_SLIDERX("Alpha threshold (%)", 1, 99, 1, 99, 50, PF_Precision_INTEGER, 0, 0, P_THRESH);
  PF_ADD_FLOAT_SLIDERX("Smoothing", 0, 100, 0, 30, 0, PF_Precision_TENTHS, 0, 0, P_SMOOTH);
  AEFX_CLR_STRUCT(def); PF_END_TOPIC(P_DETECT_TOPIC_END);
  // composite
  PF_ADD_TOPICX("Composite", 0, P_COMP_TOPIC);
  AEFX_CLR_STRUCT(def); PF_ADD_POPUP("Composite", 3, 1, "Behind source|In front of source|Inside source", P_COMP_MODE);
  PF_ADD_FLOAT_SLIDERX("Border opacity (%)", 0, 100, 0, 100, 100, PF_Precision_INTEGER, 0, 0, P_BORDER_OP);
  PF_ADD_FLOAT_SLIDERX("Source opacity (%)", 0, 100, 0, 100, 100, PF_Precision_INTEGER, 0, 0, P_SRC_OP);
  AEFX_CLR_STRUCT(def); PF_END_TOPIC(P_COMP_TOPIC_END);
  out_data->num_params = P_NUM_PARAMS;
  return PF_Err_NONE;
}

// ---------------------------------------------------------------- parameters -> engine
struct RenderData {
  fd::Params A;
  double radX = 0, radY = 0, linX = 0, linY = 0; // point params (layer px at the current downsample)
  PF_LRect inMax{}, outRect{};
  unsigned hash = 0; double time = 0; // (the debug log: a fingerprint of the parameters, and the frame's time in seconds)
  // the layer (AEGP, read in PreRender): layer -> comp matrix at this frame (row vectors: p' = p * M, as AE), its flags
  // and object type; lxOk = 0 if it could not be read
  int lxOk = 0; double L2W[4][4] = {}; long lxFlags = 0, lxType = -1; double compTime = 0;
};
// the layer's transform at the effect's current time (P-04: read on the render thread)
void ReadLayerXform(PF_InData* in_data, RenderData& R) {
  try {
    AEFX_SuiteScoper<AEGP_PFInterfaceSuite1> pfi(in_data, kAEGPPFInterfaceSuite, kAEGPPFInterfaceSuiteVersion1);
    AEFX_SuiteScoper<AEGP_LayerSuite9> ls(in_data, kAEGPLayerSuite, kAEGPLayerSuiteVersion9);
    AEGP_LayerH layer = nullptr; A_Time ct{};
    if (pfi->AEGP_GetEffectLayer(in_data->effect_ref, &layer) || !layer) return;
    if (pfi->AEGP_ConvertEffectToCompTime(in_data->effect_ref, in_data->current_time, in_data->time_scale, &ct)) return;
    A_Matrix4 m; if (ls->AEGP_GetLayerToWorldXform(layer, &ct, &m)) return;
    AEGP_LayerFlags fl = 0; ls->AEGP_GetLayerFlags(layer, &fl); AEGP_ObjectType ot = -1; ls->AEGP_GetLayerObjectType(layer, &ot);
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) R.L2W[i][j] = m.mat[i][j];
    R.lxFlags = (long)fl; R.lxType = (long)ot; R.compTime = ct.scale ? (double)ct.value / ct.scale : 0; R.lxOk = 1;
  } catch (...) { R.lxOk = 0; }
}
// FNV-1a of the parameters as text (the debug log tells renders of the same and of different parameter values apart)
unsigned ParamsHash(const RenderData& R) {
  std::string t = fd::paramsToText(R.A); char b[160]; std::snprintf(b, sizeof(b), "|%.9g|%.9g|%.9g|%.9g", R.radX, R.radY, R.linX, R.linY); t += b;
  unsigned h = 2166136261u; for (unsigned char c : t) { h ^= c; h *= 16777619u; } return h;
}
// whether AE asked this render to stop (it is drawn to the end all the same; the log records it)
int AbortAsked(PF_InData* in_data) { return in_data->inter.abort && in_data->inter.abort(in_data->effect_ref) != PF_Err_NONE ? 1 : 0; }
// the engine's question whether to stop (PF_ABORT: AE no longer wants this render, e.g. newer parameters while dragging);
// a stopped render returns PF_Interrupt_CANCEL and writes nothing, so AE never shows or keeps a result it did not want
int HostAbort(void* ctx) { return AbortAsked(reinterpret_cast<PF_InData*>(ctx)); }

PF_Err ReadParams(PF_InData* in_data, RenderData& R) {
  PF_Err err = PF_Err_NONE;
  auto get = [&](int idx, PF_ParamDef& p) -> PF_Err {
    AEFX_CLR_STRUCT(p);
    PF_Err e = PF_CHECKOUT_PARAM(in_data, idx, in_data->current_time, in_data->time_step, in_data->time_scale, &p);
    return e; };
  auto rel = [&](PF_ParamDef& p) { PF_CHECKIN_PARAM(in_data, &p); };
  auto flt = [&](int idx) { PF_ParamDef p; double v = 0; if (!get(idx, p)) { v = p.u.fs_d.value; rel(p); } return v; };
  auto pop = [&](int idx) { PF_ParamDef p; int v = 1; if (!get(idx, p)) { v = p.u.pd.value; rel(p); } return v; };
  auto chk = [&](int idx) { PF_ParamDef p; bool v = false; if (!get(idx, p)) { v = p.u.bd.value != 0; rel(p); } return v; };
  auto ang = [&](int idx) { PF_ParamDef p; double v = 0; if (!get(idx, p)) { v = FIX_2_FLOAT(p.u.ad.value); rel(p); } return v; };
  auto col = [&](int idx, float c[3]) { PF_ParamDef p; if (!get(idx, p)) { c[0] = p.u.cd.value.red / 255.0f; c[1] = p.u.cd.value.green / 255.0f; c[2] = p.u.cd.value.blue / 255.0f; rel(p); } };
  auto pnt = [&](int idx, double& x, double& y) { PF_ParamDef p; if (!get(idx, p)) { x = FIX_2_FLOAT(p.u.td.x_value); y = FIX_2_FLOAT(p.u.td.y_value); rel(p); } };

  fd::Params& A = R.A;
  A.position = (fd::Position)(pop(P_POSITION) - 1);
  A.width = flt(P_SIZE); A.distance = flt(P_DISTANCE); A.blur = flt(P_BLUR);
  A.overlap = (fd::Overlap)(pop(P_OVERLAP) - 1); A.join = (fd::Join)(pop(P_JOIN) - 1); A.miter = flt(P_MITER); A.aa = chk(P_AA);
  A.fill = (fd::Fill)(pop(P_FILL) - 1); col(P_COLOR, A.color);
  A.interp = (fd::Interp)(pop(P_INTERP) - 1); A.gshape = (fd::GShape)(pop(P_GSHAPE) - 1);
  pnt(P_RAD_CENTER, R.radX, R.radY);
  A.loops = flt(P_LOOPS); A.loopOff = flt(P_LOOP_OFF); A.loopSeam = flt(P_LOOP_SEAM);
  A.alongBase = (fd::AlongBase)(pop(P_ALONG_BASE) - 1); A.alongFit = chk(P_ALONG_FIT); A.lineOrder = (fd::LineOrder)(pop(P_LINE_ORDER) - 1);
  A.acrossRepeat = (int)std::lround(flt(P_ACROSS_REPEAT));
  pnt(P_LIN_CENTER, R.linX, R.linY); A.linAngle = ang(P_LIN_ANGLE); A.linWidth = flt(P_LIN_WIDTH); A.gReverse = chk(P_REVERSE);
  const int nStops = std::max(2, std::min((int)FD_MAX_STOPS, (int)std::lround(flt(P_STOP_COUNT))));
  A.stops.clear();
  for (int k = 0; k < nStops; k++) { fd::Stop s; float c[3] = { 1, 1, 1 }; col(stopParam(k, 1), c); s.r = c[0]; s.g = c[1]; s.b = c[2];
    s.a = (float)(flt(stopParam(k, 2)) / 100); s.pos = (float)(flt(stopParam(k, 3)) / 100); s.mid = (float)(flt(stopParam(k, 4)) / 100); A.stops.push_back(s); }
  A.trimOn = chk(P_TRIM_ON); A.trimStart = flt(P_TRIM_START); A.trimEnd = flt(P_TRIM_END); A.trimOff = ang(P_TRIM_OFF);
  A.trimMulti = (fd::TrimMulti)(pop(P_TRIM_MULTI) - 1); A.trimOrder = (fd::TrimOrder)(pop(P_TRIM_ORDER) - 1);
  A.trimStartAngle = ang(P_TRIM_ANGLE); A.trimCW = pop(P_TRIM_DIR) == 1;
  A.cap = (fd::Cap)(pop(P_CAP) - 1); A.capSquash = (fd::CapSquash)(pop(P_CAP_SQUASH) - 1);
  A.dashOn = chk(P_DASH_ON); A.dashLen = flt(P_DASH_LEN); A.dashGap = flt(P_DASH_GAP); A.dashOff = flt(P_DASH_OFF); A.dashFit = chk(P_DASH_FIT);
  A.polyOn = chk(P_POLY_ON); A.polySimplify = flt(P_POLY_SIMPLIFY); A.polyCorner = flt(P_POLY_CORNER); A.polyDetail = (int)std::lround(flt(P_POLY_DETAIL));
  A.polyRough = flt(P_POLY_ROUGH); A.polyMotion = (fd::PolyMotion)(pop(P_POLY_MOTION) - 1); A.polySpeed = flt(P_POLY_SPEED);
  A.polyHold = (int)std::lround(flt(P_POLY_HOLD)); A.polySeed = (int)std::lround(flt(P_POLY_SEED));
  A.htOn = chk(P_HT_ON); A.htShape = (fd::HtShape)(pop(P_HT_SHAPE) - 1); A.htCell = flt(P_HT_CELL); A.htAngle = ang(P_HT_ANGLE); A.htShapeRot = ang(P_HT_SHAPE_ROT);
  A.thresh = flt(P_THRESH); A.smooth = flt(P_SMOOTH);
  A.compMode = (fd::CompMode)(pop(P_COMP_MODE) - 1); A.borderOp = flt(P_BORDER_OP); A.srcOp = flt(P_SRC_OP);
  // time in frames (polygon motion is defined per frame at 30 fps in the preview)
  A.frame = in_data->time_step > 0 ? (double)in_data->current_time / in_data->time_step : 0;
  return err;
}

void DeleteRenderData(void* p) { delete reinterpret_cast<RenderData*>(p); }

inline double dsX(PF_InData* in_data) { return (double)in_data->downsample_x.num / std::max(1, (int)in_data->downsample_x.den); }
inline double dsY(PF_InData* in_data) { return (double)in_data->downsample_y.num / std::max(1, (int)in_data->downsample_y.den); }

// fd::Params (+ the point parameters at the current downsample) -> the engine's plain structure
FdParamsC ToEngine(const RenderData& R, double sx, double sy) {
  FdParamsC c = fdParamsToC(R.A);
  c.radCx = R.radX / sx; c.radCy = R.radY / sy; c.linCx = R.linX / sx; c.linCy = R.linY / sy;
  return c;
}
// work buffer px -> full-resolution layer px (sizes, start point and polygon noise are measured there)
FdFrameC ToFrame(int bw, int bh, const float* alpha, A_long wx0, A_long wy0, double sx, double sy) {
  FdFrameC f; std::memset(&f, 0, sizeof(f)); f.bw = bw; f.bh = bh; f.alpha = alpha;
  const double W[6] = { 1 / sx, 0, 0, 1 / sy, wx0 / sx, wy0 / sy };
  for (int i = 0; i < 6; i++) { f.W[i] = W[i]; f.B2L[i] = W[i]; f.Fg[i] = W[i]; }
  return f;
}

// debug capture (host/fd_capture.h): the parameters as fd_cli reads them, the frame, and what AE gave this render
std::string CaptureText(PF_InData* in_data, const RenderData& R, const FdParamsC& pc, const FdFrameC& fr, const char* path, const char* format,
                        A_long ix0, A_long iy0, A_long iw, A_long ih, A_long ox0, A_long oy0, A_long ow, A_long oh, A_long wx0, A_long wy0, const FdStats& st, int rc, int generation) {
  fd::Params P = R.A; P.radCx = pc.radCx; P.radCy = pc.radCy; P.linCx = pc.linCx; P.linCy = pc.linCy;
  std::string t = fd::paramsToText(P); char b[2048];
  std::snprintf(b, sizeof(b), "aeFrame 1\nW %.17g %.17g %.17g %.17g %.17g %.17g\ncx %.17g\ncy %.17g\ntime %.6f\n", fr.W[0], fr.W[1], fr.W[2], fr.W[3], fr.W[4], fr.W[5], fr.cx, fr.cy,
                (double)in_data->current_time / std::max(1, (int)in_data->time_scale));
  t += b;
  std::snprintf(b, sizeof(b),
    "info_render %s\ninfo_format %s\ninfo_effect %p\ninfo_params %08x\ninfo_time_value %ld/%lu\ninfo_downsample %ld/%ld %ld/%ld\n"
    "info_input %ld %ld %ld %ld\ninfo_output %ld %ld %ld %ld\ninfo_work %ld %ld %d %d\ninfo_layer_max %ld %ld %ld %ld\n"
    "info_points rad %.9g %.9g lin %.9g %.9g\ninfo_engine %d rc %d contours %d ms %.2f %s\n"
    "info_layer ok %d type %ld flags %08lx comp_time %.6f\ninfo_L2W %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g\n",
    path, format, (void*)in_data->effect_ref, ParamsHash(R), (long)in_data->current_time, (unsigned long)in_data->time_scale,
    (long)in_data->downsample_x.num, (long)in_data->downsample_x.den, (long)in_data->downsample_y.num, (long)in_data->downsample_y.den,
    (long)ix0, (long)iy0, (long)iw, (long)ih, (long)ox0, (long)oy0, (long)ow, (long)oh, (long)wx0, (long)wy0, fr.bw, fr.bh,
    (long)R.inMax.left, (long)R.inMax.top, (long)R.inMax.right, (long)R.inMax.bottom, R.radX, R.radY, R.linX, R.linY, generation, rc, st.contours, st.ms, st.error,
    R.lxOk, R.lxType, (unsigned long)R.lxFlags, R.compTime, R.L2W[0][0], R.L2W[0][1], R.L2W[0][2], R.L2W[0][3], R.L2W[1][0], R.L2W[1][1], R.L2W[1][2], R.L2W[1][3],
    R.L2W[2][0], R.L2W[2][1], R.L2W[2][2], R.L2W[2][3], R.L2W[3][0], R.L2W[3][1], R.L2W[3][2], R.L2W[3][3]);
  t += b;
  return t;
}

// ---------------------------------------------------------------- SmartFX
PF_Err PreRender(PF_InData* in_data, PF_OutData* out_data, PF_PreRenderExtra* extra) {
  PF_Err err = PF_Err_NONE;
  const FdEngine* E = fdGetEngine();
  ERR(MixBuildIntoGuid(in_data, extra, E)); // first, so that every branch below has made the call
  if (err) return err;
  if (!E->reachOut) { PF_SPRINTF(out_data->return_msg, "Fuchidory: %s", fdEngineLoadError()); return PF_Err_INTERNAL_STRUCT_DAMAGED; }
  RenderData* R = new (std::nothrow) RenderData(); if (!R) return PF_Err_OUT_OF_MEMORY;
  ERR(ReadParams(in_data, *R));
  if (err) { delete R; return err; }
  ReadLayerXform(in_data, *R);
  // the whole input is needed: trimming, dashes and gradients along the line depend on the full contours, and a
  // cut-off input would add false edges. AE clips the request to what the layer has.
  PF_RenderRequest req = extra->input->output_request;
  req.rect.left = -1000000; req.rect.top = -1000000; req.rect.right = 1000000; req.rect.bottom = 1000000;
  req.preserve_rgb_of_zero_alpha = FALSE;
  PF_CheckoutResult in_result;
  ERR(extra->cb->checkout_layer(in_data->effect_ref, P_INPUT, P_INPUT, &req, in_data->current_time, in_data->time_step, in_data->time_scale, &in_result));
  if (err) { delete R; return err; }
  const double ds = std::max(dsX(in_data), dsY(in_data));
  const FdParamsC pc = ToEngine(*R, dsX(in_data), dsY(in_data));
  const A_long reach = (A_long)std::ceil(E->reachOut(&pc) * ds) + 2;
  PF_LRect maxR = in_result.max_result_rect;
  if (maxR.right > maxR.left && maxR.bottom > maxR.top) { maxR.left -= reach; maxR.top -= reach; maxR.right += reach; maxR.bottom += reach; }
  PF_LRect res = extra->input->output_request.rect;
  res.left = std::max(res.left, maxR.left); res.top = std::max(res.top, maxR.top); res.right = std::min(res.right, maxR.right); res.bottom = std::min(res.bottom, maxR.bottom);
  if (res.right <= res.left || res.bottom <= res.top) res.left = res.top = res.right = res.bottom = 0;
  extra->output->result_rect = res; extra->output->max_result_rect = maxR;
  extra->output->solid = FALSE;
  if (extra->input->what_gpu == PF_GPU_Framework_CUDA) extra->output->flags |= PF_RenderOutputFlag_GPU_RENDER_POSSIBLE;
  R->inMax = in_result.max_result_rect; R->outRect = res;
  if (Logging()) { R->hash = ParamsHash(*R); R->time = (double)in_data->current_time / std::max(1, (int)in_data->time_scale);
    const PF_LRect& q = extra->input->output_request.rect;
    Log("pre fx %p t %.4f ds %g/%g params %08x req %ld,%ld..%ld,%ld res %ld,%ld..%ld,%ld max %ld,%ld..%ld,%ld gpu %d", (void*)in_data->effect_ref, R->time, dsX(in_data), dsY(in_data), R->hash,
        (long)q.left, (long)q.top, (long)q.right, (long)q.bottom, (long)res.left, (long)res.top, (long)res.right, (long)res.bottom, (long)maxR.left, (long)maxR.top, (long)maxR.right, (long)maxR.bottom,
        extra->input->what_gpu == PF_GPU_Framework_CUDA ? 1 : 0);
    Log("pre layer ok %d type %ld flags %08lx comp t %.4f L2W %.6g %.6g %.6g %.6g | %.6g %.6g %.6g %.6g | %.6g %.6g %.6g %.6g | %.6g %.6g %.6g %.6g", R->lxOk, R->lxType, (unsigned long)R->lxFlags, R->compTime,
        R->L2W[0][0], R->L2W[0][1], R->L2W[0][2], R->L2W[0][3], R->L2W[1][0], R->L2W[1][1], R->L2W[1][2], R->L2W[1][3], R->L2W[2][0], R->L2W[2][1], R->L2W[2][2], R->L2W[2][3], R->L2W[3][0], R->L2W[3][1], R->L2W[3][2], R->L2W[3][3]); }
  extra->output->pre_render_data = R; extra->output->delete_pre_render_data_func = DeleteRenderData;
  return err;
}

template <typename Pix> inline void toFloat(const Pix& p, float o[4]);
template <> inline void toFloat<PF_Pixel8>(const PF_Pixel8& p, float o[4]) { o[0] = p.red / 255.0f; o[1] = p.green / 255.0f; o[2] = p.blue / 255.0f; o[3] = p.alpha / 255.0f; }
template <> inline void toFloat<PF_Pixel16>(const PF_Pixel16& p, float o[4]) { o[0] = p.red / 32768.0f; o[1] = p.green / 32768.0f; o[2] = p.blue / 32768.0f; o[3] = p.alpha / 32768.0f; }
template <> inline void toFloat<PF_PixelFloat>(const PF_PixelFloat& p, float o[4]) { o[0] = p.red; o[1] = p.green; o[2] = p.blue; o[3] = p.alpha; }
template <typename Pix> inline void fromFloat(const float o[4], Pix& p);
inline float c01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
template <> inline void fromFloat<PF_Pixel8>(const float o[4], PF_Pixel8& p) { p.red = (A_u_char)std::lround(c01(o[0]) * 255); p.green = (A_u_char)std::lround(c01(o[1]) * 255); p.blue = (A_u_char)std::lround(c01(o[2]) * 255); p.alpha = (A_u_char)std::lround(c01(o[3]) * 255); }
template <> inline void fromFloat<PF_Pixel16>(const float o[4], PF_Pixel16& p) { p.red = (A_u_short)std::lround(c01(o[0]) * 32768); p.green = (A_u_short)std::lround(c01(o[1]) * 32768); p.blue = (A_u_short)std::lround(c01(o[2]) * 32768); p.alpha = (A_u_short)std::lround(c01(o[3]) * 32768); }
template <> inline void fromFloat<PF_PixelFloat>(const float o[4], PF_PixelFloat& p) { p.red = o[0]; p.green = o[1]; p.blue = o[2]; p.alpha = o[3]; }

template <typename Pix>
PF_Err RenderCPU(PF_InData* in_data, PF_OutData* out_data, const FdEngine* E, const RenderData& R, PF_EffectWorld* in, PF_EffectWorld* out) {
  // layer-space rectangles (at the current downsample) of the input and the output
  const A_long ix0 = in->origin_x, iy0 = in->origin_y, iw = in->width, ih = in->height;
  const A_long ox0 = R.outRect.left, oy0 = R.outRect.top, ow = out->width, oh = out->height;
  // work buffer: the union of both, so that the border can extend beyond the input
  const A_long wx0 = std::min(ix0, ox0), wy0 = std::min(iy0, oy0), wx1 = std::max(ix0 + iw, ox0 + ow), wy1 = std::max(iy0 + ih, oy0 + oh);
  const int bw = (int)(wx1 - wx0), bh = (int)(wy1 - wy0);
  std::vector<float> alpha((size_t)bw * bh, 0.0f);
  for (A_long y = 0; y < ih; y++) { const Pix* row = reinterpret_cast<const Pix*>(reinterpret_cast<const char*>(in->data) + (size_t)y * in->rowbytes);
    float* dst = &alpha[(size_t)(y + iy0 - wy0) * bw + (ix0 - wx0)];
    for (A_long x = 0; x < iw; x++) { float f[4]; toFloat(row[x], f); dst[x] = f[3]; } }
  const double sx = dsX(in_data), sy = dsY(in_data);
  const FdParamsC pc = ToEngine(R, sx, sy); FdFrameC fr = ToFrame(bw, bh, alpha.data(), wx0, wy0, sx, sy); fr.abort = HostAbort; fr.abortCtx = in_data;
  // (left uninitialised: the engine clears and fills them)
  std::unique_ptr<float[]> SP(new (std::nothrow) float[(size_t)bw * bh * 3]), SA(new (std::nothrow) float[(size_t)bw * bh]); if (!SP || !SA) return PF_Err_OUT_OF_MEMORY;
  FdStats st; std::memset(&st, 0, sizeof(st));
  const int rc = E->renderCPU(&pc, &fr, SP.get(), SA.get(), &st);
  Log("cpu engine#%d in %ld,%ld %ldx%ld out %ld,%ld %ldx%ld ds %g %g rc %d %s %.1f ms", E->generation, (long)ix0, (long)iy0, (long)iw, (long)ih, (long)ox0, (long)oy0, (long)ow, (long)oh, sx, sy, rc, st.error, st.ms);
  if (rc == 4) return PF_Interrupt_CANCEL;
  if (rc) { PF_SPRINTF(out_data->return_msg, "Fuchidory: %s", st.error); return rc == 2 ? PF_Err_OUT_OF_MEMORY : PF_Err_INTERNAL_STRUCT_DAMAGED; }
  std::string capDir; const bool cap = fdcap::wanted(capDir); std::vector<float> capSrc, capOut;
  if (cap) { capSrc.assign((size_t)bw * bh * 4, 0.0f); capOut.assign((size_t)bw * bh * 4, 0.0f);
    for (A_long y = 0; y < ih; y++) for (A_long x = 0; x < iw; x++)
      toFloat(reinterpret_cast<const Pix*>(reinterpret_cast<const char*>(in->data) + (size_t)y * in->rowbytes)[x], &capSrc[((size_t)(y + iy0 - wy0) * bw + (x + ix0 - wx0)) * 4]); }
  std::vector<float> rowIn((size_t)ow * 4), rowOut((size_t)ow * 4), rowSP((size_t)ow * 3), rowSA((size_t)ow);
  for (A_long y = 0; y < oh; y++) {
    Pix* orow = reinterpret_cast<Pix*>(reinterpret_cast<char*>(out->data) + (size_t)y * out->rowbytes);
    const A_long ly = y + oy0;
    for (A_long x = 0; x < ow; x++) {
      const A_long lx = x + ox0; float* s = &rowIn[(size_t)x * 4]; s[0] = s[1] = s[2] = s[3] = 0;
      if (lx >= ix0 && lx < ix0 + iw && ly >= iy0 && ly < iy0 + ih) toFloat(reinterpret_cast<const Pix*>(reinterpret_cast<const char*>(in->data) + (size_t)(ly - iy0) * in->rowbytes)[lx - ix0], s);
      const size_t bi = (size_t)(ly - wy0) * bw + (lx - wx0);
      rowSP[(size_t)x * 3] = SP[bi * 3]; rowSP[(size_t)x * 3 + 1] = SP[bi * 3 + 1]; rowSP[(size_t)x * 3 + 2] = SP[bi * 3 + 2]; rowSA[x] = SA[bi];
    }
    E->compositeRow(&pc, rowIn.data(), rowSP.data(), rowSA.data(), (int)ow, rowOut.data());
    for (A_long x = 0; x < ow; x++) fromFloat(&rowOut[(size_t)x * 4], orow[x]);
    if (cap) for (A_long x = 0; x < ow; x++) toFloat(orow[x], &capOut[((size_t)(ly - wy0) * bw + (x + ox0 - wx0)) * 4]); // (as stored: 8/16-bit rounded)
  }
  if (cap) {
    const char* fmtName = sizeof(Pix) == sizeof(PF_PixelFloat) ? "float32" : sizeof(Pix) == sizeof(PF_Pixel16) ? "16bit" : "8bit";
    const std::string id = fdcap::write(capDir, CaptureText(in_data, R, pc, fr, "cpu", fmtName, ix0, iy0, iw, ih, ox0, oy0, ow, oh, wx0, wy0, st, rc, E->generation), bw, bh, capSrc, capOut);
    Log("capture %s\\%s", capDir.c_str(), id.c_str());
  }
  return PF_Err_NONE;
}

PF_Err SmartRender(PF_InData* in_data, PF_OutData* out_data, PF_SmartRenderExtra* extra) {
  PF_Err err = PF_Err_NONE, err2 = PF_Err_NONE;
  const RenderData* R = reinterpret_cast<const RenderData*>(extra->input->pre_render_data);
  if (!R) return PF_Err_INTERNAL_STRUCT_DAMAGED;
  const double tStart = NowMs();
  if (Logging()) Log("cpu begin fx %p t %.4f ds %g/%g params %08x", (void*)in_data->effect_ref, R->time, dsX(in_data), dsY(in_data), R->hash);
  if (AbortAsked(in_data)) { Log("cpu stopped before start params %08x", R->hash); return PF_Interrupt_CANCEL; }
  const FdEngine* E = fdGetEngine();
  if (!E->renderCPU) { PF_SPRINTF(out_data->return_msg, "Fuchidory: %s", fdEngineLoadError()); return PF_Err_INTERNAL_STRUCT_DAMAGED; }
  PF_EffectWorld *in = nullptr, *out = nullptr;
  ERR(extra->cb->checkout_layer_pixels(in_data->effect_ref, P_INPUT, &in));
  ERR(extra->cb->checkout_output(in_data->effect_ref, &out));
  if (!err && in && out) {
    AEFX_SuiteScoper<PF_WorldSuite2> ws(in_data, kPFWorldSuite, kPFWorldSuiteVersion2, out_data);
    PF_PixelFormat fmt = PF_PixelFormat_INVALID; ERR(ws->PF_GetPixelFormat(out, &fmt));
    try {
      if (!err) switch (fmt) {
        case PF_PixelFormat_ARGB128: err = RenderCPU<PF_PixelFloat>(in_data, out_data, E, *R, in, out); break;
        case PF_PixelFormat_ARGB64: err = RenderCPU<PF_Pixel16>(in_data, out_data, E, *R, in, out); break;
        case PF_PixelFormat_ARGB32: err = RenderCPU<PF_Pixel8>(in_data, out_data, E, *R, in, out); break;
        default: err = PF_Err_BAD_CALLBACK_PARAM; break;
      }
    } catch (const std::bad_alloc&) { err = PF_Err_OUT_OF_MEMORY; } catch (...) { err = PF_Err_INTERNAL_STRUCT_DAMAGED; }
  }
  ERR2(extra->cb->checkin_layer_pixels(in_data->effect_ref, P_INPUT));
  if (Logging()) Log("cpu end fx %p t %.4f params %08x total %.1f ms err %d abort %d", (void*)in_data->effect_ref, R->time, R->hash, NowMs() - tStart, (int)err, AbortAsked(in_data));
  return err;
}

// ---------------------------------------------------------------- GPU (CUDA)
PF_Err GPUDeviceSetup(PF_InData* in_data, PF_OutData* out_data, PF_GPUDeviceSetupExtra* extra) {
  // CUDA kernels are in the engine; other frameworks (OpenCL, DirectX) render on the CPU path for now
  if (extra->input->what_gpu == PF_GPU_Framework_CUDA) out_data->out_flags2 = PF_OutFlag2_SUPPORTS_GPU_RENDER_F32;
  return PF_Err_NONE;
}

PF_Err SmartRenderGPU(PF_InData* in_data, PF_OutData* out_data, PF_SmartRenderExtra* extra) {
  PF_Err err = PF_Err_NONE, err2 = PF_Err_NONE;
  const RenderData* R = reinterpret_cast<const RenderData*>(extra->input->pre_render_data);
  if (!R) return PF_Err_INTERNAL_STRUCT_DAMAGED;
  const double tStart = NowMs();
  if (Logging()) Log("gpu begin fx %p t %.4f ds %g/%g params %08x", (void*)in_data->effect_ref, R->time, dsX(in_data), dsY(in_data), R->hash);
  if (AbortAsked(in_data)) { Log("gpu stopped before start params %08x", R->hash); return PF_Interrupt_CANCEL; }
  if (extra->input->what_gpu != PF_GPU_Framework_CUDA) return PF_Err_UNRECOGNIZED_PARAM_TYPE;
  const FdEngine* E = fdGetEngine();
  if (!E->renderGPU) { PF_SPRINTF(out_data->return_msg, "Fuchidory: %s", fdEngineLoadError()); return PF_Err_INTERNAL_STRUCT_DAMAGED; }
  PF_EffectWorld *in = nullptr, *out = nullptr;
  ERR(extra->cb->checkout_layer_pixels(in_data->effect_ref, P_INPUT, &in));
  ERR(extra->cb->checkout_output(in_data->effect_ref, &out));
  if (!err && in && out) {
    AEFX_SuiteScoper<PF_GPUDeviceSuite1> gs(in_data, kPFGPUDeviceSuite, kPFGPUDeviceSuiteVersion1, out_data);
    void *inMem = nullptr, *outMem = nullptr;
    ERR(gs->GetGPUWorldData(in_data->effect_ref, in, &inMem));
    ERR(gs->GetGPUWorldData(in_data->effect_ref, out, &outMem));
    if (!err) {
      const A_long ix0 = in->origin_x, iy0 = in->origin_y, iw = in->width, ih = in->height;
      const A_long ox0 = R->outRect.left, oy0 = R->outRect.top, ow = out->width, oh = out->height;
      const A_long wx0 = std::min(ix0, ox0), wy0 = std::min(iy0, oy0), wx1 = std::max(ix0 + iw, ox0 + ow), wy1 = std::max(iy0 + ih, oy0 + oh);
      const int bw = (int)(wx1 - wx0), bh = (int)(wy1 - wy0);
      const double sx = dsX(in_data), sy = dsY(in_data);
      const FdParamsC pc = ToEngine(*R, sx, sy); FdFrameC fr = ToFrame(bw, bh, nullptr, wx0, wy0, sx, sy); fr.abort = HostAbort; fr.abortCtx = in_data;
      FdGpuWorlds w; w.src = inMem; w.srcPitchPx = (int)(in->rowbytes / 16); w.ix0 = (int)ix0; w.iy0 = (int)iy0; w.iw = (int)iw; w.ih = (int)ih;
      w.dst = outMem; w.dstPitchPx = (int)(out->rowbytes / 16); w.ox0 = (int)ox0; w.oy0 = (int)oy0; w.ow = (int)ow; w.oh = (int)oh; w.wx0 = (int)wx0; w.wy0 = (int)wy0;
      // AE's stream: the engine waits for what AE queued on it (the input world) before it starts on its own stream
      PF_GPUDeviceInfo dev; AEFX_CLR_STRUCT(dev); w.stream = gs->GetDeviceInfo(in_data->effect_ref, extra->input->device_index, &dev) == PF_Err_NONE ? dev.command_queuePV : nullptr;
      // D-69: in an 8 bpc project the CPU render gets 8-bit input (an effect below gives it rounded) while the GPU gets
      // floats; read them as the CPU does, so that both draw the same
      w.inLevels = extra->input->bitdepth == 8 ? 255 : 0;
      FdStats st; std::memset(&st, 0, sizeof(st));
      // debug, FUCHIDORY_TIME_WAIT: how long AE's own queued work on the input takes before Fuchidory can start (reading one
      // pixel waits for AE's stream first). Changes nothing drawn; only for measuring (12/10)
      if (Logging() && std::getenv("FUCHIDORY_TIME_WAIT") && E->readGpuWorld && iw > 0 && ih > 0) {
        float px[4]; const double t0 = NowMs(); const int rr = E->readGpuWorld(inMem, w.srcPitchPx, 1, 1, w.stream, px);
        Log("gpu wait for AE's input %.1f ms (rc %d)", NowMs() - t0, rr); }
      const int rc = E->renderGPU(&pc, &fr, &w, &st);
      Log("gpu engine#%d in %ld,%ld %ldx%ld out %ld,%ld %ldx%ld pitch %ld/%ld stream %p bpc %d levels %d rc %d %s %.1f ms", E->generation, (long)ix0, (long)iy0, (long)iw, (long)ih, (long)ox0, (long)oy0, (long)ow, (long)oh,
          (long)in->rowbytes, (long)out->rowbytes, w.stream, (int)extra->input->bitdepth, w.inLevels, rc, st.error, st.ms);
      if (rc == 4) err = PF_Interrupt_CANCEL;
      else if (rc) { PF_SPRINTF(out_data->return_msg, "Fuchidory: %s", st.error); err = rc == 2 ? PF_Err_OUT_OF_MEMORY : PF_Err_INTERNAL_STRUCT_DAMAGED; }
      std::string capDir;
      if (!rc && E->readGpuWorld && fdcap::wanted(capDir)) { // (the worlds are float4 B, G, R, A, straight)
        std::vector<float> wi((size_t)iw * ih * 4), wo((size_t)ow * oh * 4), src((size_t)bw * bh * 4, 0.0f), dst((size_t)bw * bh * 4, 0.0f);
        const int r1 = E->readGpuWorld(inMem, w.srcPitchPx, (int)iw, (int)ih, w.stream, wi.data()), r2 = E->readGpuWorld(outMem, w.dstPitchPx, (int)ow, (int)oh, nullptr, wo.data());
        auto place = [&](const std::vector<float>& from, A_long x0, A_long y0, A_long fw, A_long fh, std::vector<float>& to) {
          for (A_long y = 0; y < fh; y++) for (A_long x = 0; x < fw; x++) { const float* s = &from[((size_t)y * fw + x) * 4]; float* d = &to[((size_t)(y + y0 - wy0) * bw + (x + x0 - wx0)) * 4];
            d[0] = s[2]; d[1] = s[1]; d[2] = s[0]; d[3] = s[3]; } };
        if (!r1 && !r2) { place(wi, ix0, iy0, iw, ih, src); place(wo, ox0, oy0, ow, oh, dst);
          const std::string id = fdcap::write(capDir, CaptureText(in_data, *R, pc, fr, "gpu", "float32", ix0, iy0, iw, ih, ox0, oy0, ow, oh, wx0, wy0, st, rc, E->generation) +
            "gpu_in_levels " + std::to_string(w.inLevels) + "\n", bw, bh, src, dst);
          Log("capture %s\\%s", capDir.c_str(), id.c_str()); }
        else Log("capture failed: reading the GPU worlds (%d %d)", r1, r2);
      }
    }
  }
  ERR2(extra->cb->checkin_layer_pixels(in_data->effect_ref, P_INPUT));
  if (Logging()) Log("gpu end fx %p t %.4f params %08x total %.1f ms err %d abort %d", (void*)in_data->effect_ref, R->time, R->hash, NowMs() - tStart, (int)err, AbortAsked(in_data));
  return err;
}

PF_Err QueryDynamicFlags(PF_InData* in_data, PF_OutData* out_data) {
  // the polygon outline moves over time on its own when its motion is not 'fixed'
  PF_ParamDef on, mo; AEFX_CLR_STRUCT(on); AEFX_CLR_STRUCT(mo); PF_Err err = PF_Err_NONE;
  ERR(PF_CHECKOUT_PARAM(in_data, P_POLY_ON, in_data->current_time, in_data->time_step, in_data->time_scale, &on));
  ERR(PF_CHECKOUT_PARAM(in_data, P_POLY_MOTION, in_data->current_time, in_data->time_step, in_data->time_scale, &mo));
  if (!err) { if (on.u.bd.value && mo.u.pd.value != 1) out_data->out_flags |= PF_OutFlag_NON_PARAM_VARY; else out_data->out_flags &= ~PF_OutFlag_NON_PARAM_VARY; }
  PF_CHECKIN_PARAM(in_data, &on); PF_CHECKIN_PARAM(in_data, &mo);
  return err;
}

} // namespace

extern "C" DllExport PF_Err PluginDataEntryFunction2(PF_PluginDataPtr inPtr, PF_PluginDataCB2 inPluginDataCallBackPtr, SPBasicSuite* inSPBasicSuitePtr,
                                                     const char* inHostName, const char* inHostVersion) {
  PF_Err result = PF_Err_INVALID_CALLBACK; // the registration macro assigns to 'result'
  result = PF_REGISTER_EFFECT_EXT2(inPtr, inPluginDataCallBackPtr, FD_NAME, FD_MATCH_NAME, FD_CATEGORY, AE_RESERVED_INFO, "EffectMain", "");
  return result;
}

extern "C" DllExport PF_Err EffectMain(PF_Cmd cmd, PF_InData* in_data, PF_OutData* out_data, PF_ParamDef* params[], PF_LayerDef* output, void* extra) {
  PF_Err err = PF_Err_NONE;
  try {
    switch (cmd) {
      case PF_Cmd_ABOUT: err = About(in_data, out_data); break;
      case PF_Cmd_GLOBAL_SETUP: err = GlobalSetup(in_data, out_data); break;
      case PF_Cmd_PARAMS_SETUP: err = ParamsSetup(in_data, out_data); break;
      case PF_Cmd_SMART_PRE_RENDER: err = PreRender(in_data, out_data, reinterpret_cast<PF_PreRenderExtra*>(extra)); break;
      case PF_Cmd_SMART_RENDER: err = SmartRender(in_data, out_data, reinterpret_cast<PF_SmartRenderExtra*>(extra)); break;
      case PF_Cmd_QUERY_DYNAMIC_FLAGS: err = QueryDynamicFlags(in_data, out_data); break;
      case PF_Cmd_GPU_DEVICE_SETUP: err = GPUDeviceSetup(in_data, out_data, reinterpret_cast<PF_GPUDeviceSetupExtra*>(extra)); break;
      case PF_Cmd_GPU_DEVICE_SETDOWN: break;
      case PF_Cmd_SMART_RENDER_GPU: err = SmartRenderGPU(in_data, out_data, reinterpret_cast<PF_SmartRenderExtra*>(extra)); break;
      default: break;
    }
  } catch (PF_Err& e) { err = e; } catch (...) { err = PF_Err_INTERNAL_STRUCT_DAMAGED; }
  if (Logging() && (err || (cmd != PF_Cmd_SMART_PRE_RENDER && cmd != PF_Cmd_SMART_RENDER && cmd != PF_Cmd_SMART_RENDER_GPU && cmd != PF_Cmd_QUERY_DYNAMIC_FLAGS))) Log("cmd %d err %d", (int)cmd, (int)err); // (renders log themselves, the frequent flag queries only on errors)
  return err;
}

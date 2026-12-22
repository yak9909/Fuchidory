// Fuchidory2 - After Effects effect host (CPU, SmartFX). The drawing is fd2::render (src2/core).
// Written after src/host/fuchidory.cpp (same SmartFX pattern, cache GUID, pixel conversions), without its engine DLL and GPU path.
#include "AEConfig.h"
#include "entry.h"
#include "AE_Effect.h"
#include "AE_EffectCB.h"
#include "AE_EffectCBSuites.h"
#include "AE_Macros.h"
#include "AEFX_SuiteHelper.h"
#include "AEFX_SuiteHandlerTemplate.h"
#include "Param_Utils.h"

#include "fd2_layer_image.h"
#include "fd2_render.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <new>
#include <string>
#include <vector>
#define NOMINMAX
#include <windows.h>

#define FD2_NAME "Fuchidory2"
#define FD2_DESCRIPTION "Border / outline effect, rebuilt: the contour is trimmed, then stroked."

namespace {

// Parameter indices (disk ids: before release they may change; after it, only append)
enum {
  P_INPUT = 0,
  P_DET_TOPIC, P_THRESH, P_SMOOTH, P_DET_END,
  P_POSITION, P_SIZE, P_DISTANCE, P_JOIN, P_MITER, P_AA,
  P_COL_TOPIC, P_FILL, P_COLOR, P_COLOR_A, P_COLOR_B, P_INTERP, P_REPEAT, P_GOFF, P_SEAM, P_GBASE, P_COL_END,
  P_TRIM_TOPIC, P_TRIM_ON, P_TRIM_START, P_TRIM_END, P_TRIM_OFF, P_TRIM_MULTI, P_TRIM_ORDER, P_TRIM_ANGLE, P_TRIM_DIR, P_TRIM_END_TOPIC,
  P_DASH_TOPIC, P_DASH_ON, P_DASH_LEN, P_DASH_GAP, P_DASH_OFF, P_DASH_FIT, P_DASH_END,
  P_CAP,
  P_COMP_TOPIC, P_COMP_MODE, P_STROKE_OP, P_SRC_OP, P_COMP_END,
  P_NUM
};

void Log(const char* fmt, ...) {
  const char* path = std::getenv("FUCHIDORY2_LOG"); if (!path) return;
  SYSTEMTIME st; GetLocalTime(&st); static std::mutex m; std::lock_guard<std::mutex> l(m);
  if (FILE* f = std::fopen(path, "a")) { std::fprintf(f, "%02d:%02d:%02d.%03d t%05lu ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, GetCurrentThreadId());
    va_list ap; va_start(ap, fmt); std::vfprintf(f, fmt, ap); va_end(ap); std::fputc(10, f); std::fclose(f); }
}
inline double NowMs() { LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f); return 1000.0 * (double)c.QuadPart / (double)f.QuadPart; }

PF_Err About(PF_InData* in_data, PF_OutData* out_data) { PF_SPRINTF(out_data->return_msg, "%s v0.1\r%s", FD2_NAME, FD2_DESCRIPTION); return PF_Err_NONE; }

PF_Err GlobalSetup(PF_InData* in_data, PF_OutData* out_data) {
  out_data->my_version = PF_VERSION(0, 1, 0, PF_Stage_DEVELOP, 1);
  out_data->out_flags = PF_OutFlag_DEEP_COLOR_AWARE | PF_OutFlag_I_EXPAND_BUFFER;
  out_data->out_flags2 = PF_OutFlag2_PARAM_GROUP_START_COLLAPSED_FLAG | PF_OutFlag2_SUPPORTS_SMART_RENDER | PF_OutFlag2_FLOAT_COLOR_AWARE |
                         PF_OutFlag2_SUPPORTS_THREADED_RENDERING | PF_OutFlag2_I_MIX_GUID_DEPENDENCIES |
                         PF_OutFlag2_I_USE_3D_CAMERA;
  fd2host::registerPlugin(in_data);
  return PF_Err_NONE;
}

// AE's disk cache outlives the process: mix this .aex's write time and size (and FUCHIDORY_CACHE_SALT) into the frame GUID,
// so a new build never gets frames an old one drew. Called first in every PreRender (AE requires it in every branch).
std::string AexBuildId() {
  HMODULE self = nullptr; char id[96] = "aex ?";
  if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)&AexBuildId, &self)) {
    wchar_t path[MAX_PATH] = L""; WIN32_FILE_ATTRIBUTE_DATA fa;
    if (GetModuleFileNameW(self, path, MAX_PATH) && GetFileAttributesExW(path, GetFileExInfoStandard, &fa))
      std::snprintf(id, sizeof(id), "aex %08lx%08lx %lu", fa.ftLastWriteTime.dwHighDateTime, fa.ftLastWriteTime.dwLowDateTime, fa.nFileSizeLow);
  }
  return id;
}
PF_Err MixBuildIntoGuid(PF_InData* in_data, PF_PreRenderExtra* extra) {
  static const std::string aex = AexBuildId();
  static const std::string salt = [] { const char* s = std::getenv("FUCHIDORY_CACHE_SALT"); return std::string(s ? s : ""); }();
  char b[256]; const int n = std::snprintf(b, sizeof(b), "Fuchidory2|%s|salt %s", aex.c_str(), salt.c_str());
  return extra->cb->GuidMixInPtr(in_data->effect_ref, (A_u_long)std::max(0, std::min(n, (int)sizeof(b) - 1)), b);
}

PF_Err ParamsSetup(PF_InData* in_data, PF_OutData* out_data) {
  PF_ParamDef def;
  PF_ADD_TOPICX("Detection", 0, P_DET_TOPIC);
  PF_ADD_FLOAT_SLIDERX("Alpha threshold (%)", 1, 99, 1, 99, 50, PF_Precision_TENTHS, 0, 0, P_THRESH);
  PF_ADD_FLOAT_SLIDERX("Smoothing", 0, 100, 0, 20, 0, PF_Precision_TENTHS, 0, 0, P_SMOOTH);
  AEFX_CLR_STRUCT(def); PF_END_TOPIC(P_DET_END);
  AEFX_CLR_STRUCT(def); PF_ADD_POPUP("Position", 3, 1, "Outside|Center|Inside", P_POSITION);
  PF_ADD_FLOAT_SLIDERX("Size", 0, 2000, 0, 200, 16, PF_Precision_TENTHS, 0, 0, P_SIZE);
  PF_ADD_FLOAT_SLIDERX("Distance", 0, 2000, 0, 200, 0, PF_Precision_TENTHS, 0, 0, P_DISTANCE);
  AEFX_CLR_STRUCT(def); PF_ADD_POPUP("Corner", 3, 1, "Round|Miter|Bevel", P_JOIN);
  PF_ADD_FLOAT_SLIDERX("Sharpness", 1, 100, 1, 20, 4, PF_Precision_TENTHS, 0, 0, P_MITER);
  PF_ADD_CHECKBOXX("Anti-alias", TRUE, 0, P_AA);
  PF_ADD_TOPICX("Color", 0, P_COL_TOPIC);
  AEFX_CLR_STRUCT(def); PF_ADD_POPUP("Fill", 2, 1, "Solid|Along the line", P_FILL);
  AEFX_CLR_STRUCT(def); PF_ADD_COLOR("Color", 255, 255, 255, P_COLOR);
  AEFX_CLR_STRUCT(def); PF_ADD_COLOR("Start color", 255, 210, 63, P_COLOR_A);
  AEFX_CLR_STRUCT(def); PF_ADD_COLOR("End color", 91, 60, 196, P_COLOR_B);
  AEFX_CLR_STRUCT(def); PF_ADD_POPUP("Interpolation", 2, 1, "OKLab|RGB", P_INTERP);
  PF_ADD_FLOAT_SLIDERX("Repeat", 0.1, 100, 0.1, 20, 1, PF_Precision_HUNDREDTHS, 0, 0, P_REPEAT);
  PF_ADD_FLOAT_SLIDERX("Offset (%)", -10000, 10000, 0, 100, 0, PF_Precision_TENTHS, 0, 0, P_GOFF);
  PF_ADD_FLOAT_SLIDERX("Seam blur (%)", 0, 100, 0, 100, 20, PF_Precision_INTEGER, 0, 0, P_SEAM);
  AEFX_CLR_STRUCT(def); PF_ADD_POPUP("Base", 2, 1, "Each path|Whole (in order)", P_GBASE);
  AEFX_CLR_STRUCT(def); PF_END_TOPIC(P_COL_END);
  PF_ADD_TOPICX("Trim paths", 0, P_TRIM_TOPIC);
  PF_ADD_CHECKBOXX("Trim", FALSE, 0, P_TRIM_ON);
  PF_ADD_FLOAT_SLIDERX("Start (%)", 0, 100, 0, 100, 0, PF_Precision_TENTHS, 0, 0, P_TRIM_START);
  PF_ADD_FLOAT_SLIDERX("End (%)", 0, 100, 0, 100, 100, PF_Precision_TENTHS, 0, 0, P_TRIM_END);
  AEFX_CLR_STRUCT(def); PF_ADD_ANGLE("Offset", 0, P_TRIM_OFF);
  AEFX_CLR_STRUCT(def); PF_ADD_POPUP("Multiple paths", 2, 1, "Simultaneously|Individually", P_TRIM_MULTI);
  AEFX_CLR_STRUCT(def); PF_ADD_POPUP("Order", 4, 1, "Top left first|Largest first|Left first|Top first", P_TRIM_ORDER);
  AEFX_CLR_STRUCT(def); PF_ADD_ANGLE("Start position", 0, P_TRIM_ANGLE);
  AEFX_CLR_STRUCT(def); PF_ADD_POPUP("Direction", 2, 1, "Clockwise|Counterclockwise", P_TRIM_DIR);
  AEFX_CLR_STRUCT(def); PF_END_TOPIC(P_TRIM_END_TOPIC);
  PF_ADD_TOPICX("Dashes", 0, P_DASH_TOPIC);
  PF_ADD_CHECKBOXX("Dashes", FALSE, 0, P_DASH_ON);
  PF_ADD_FLOAT_SLIDERX("Dash", 0, 5000, 0, 200, 20, PF_Precision_TENTHS, 0, 0, P_DASH_LEN);
  PF_ADD_FLOAT_SLIDERX("Gap", 0, 5000, 0, 200, 10, PF_Precision_TENTHS, 0, 0, P_DASH_GAP);
  PF_ADD_FLOAT_SLIDERX("Offset", -100000, 100000, -200, 200, 0, PF_Precision_TENTHS, 0, 0, P_DASH_OFF);
  PF_ADD_CHECKBOXX("Fit to length", TRUE, 0, P_DASH_FIT);
  AEFX_CLR_STRUCT(def); PF_END_TOPIC(P_DASH_END);
  AEFX_CLR_STRUCT(def); PF_ADD_POPUP("Line cap", 3, 1, "Butt|Round|Projecting", P_CAP);
  PF_ADD_TOPICX("Composite", 0, P_COMP_TOPIC);
  AEFX_CLR_STRUCT(def); PF_ADD_POPUP("Mode", 3, 1, "Behind source|In front of source|Inside source", P_COMP_MODE);
  PF_ADD_FLOAT_SLIDERX("Stroke opacity (%)", 0, 100, 0, 100, 100, PF_Precision_TENTHS, 0, 0, P_STROKE_OP);
  PF_ADD_FLOAT_SLIDERX("Source opacity (%)", 0, 100, 0, 100, 100, PF_Precision_TENTHS, 0, 0, P_SRC_OP);
  AEFX_CLR_STRUCT(def); PF_END_TOPIC(P_COMP_END);
  out_data->num_params = P_NUM;
  return PF_Err_NONE;
}

struct RenderData { fd2::Params2 p; PF_LRect outRect{}; fd2host::LayerView view; const char* why = ""; };
void DeleteRenderData(void* p) { delete reinterpret_cast<RenderData*>(p); }
inline double dsX(PF_InData* in_data) { return (double)in_data->downsample_x.num / std::max(1, (int)in_data->downsample_x.den); }
inline double dsY(PF_InData* in_data) { return (double)in_data->downsample_y.num / std::max(1, (int)in_data->downsample_y.den); }

PF_Err ReadParams(PF_InData* in_data, fd2::Params2& p) {
  auto get = [&](int idx, PF_ParamDef& d) { AEFX_CLR_STRUCT(d); return PF_CHECKOUT_PARAM(in_data, idx, in_data->current_time, in_data->time_step, in_data->time_scale, &d); };
  auto rel = [&](PF_ParamDef& d) { PF_CHECKIN_PARAM(in_data, &d); };
  auto flt = [&](int i) { PF_ParamDef d; double v = 0; if (!get(i, d)) { v = d.u.fs_d.value; rel(d); } return v; };
  auto pop = [&](int i) { PF_ParamDef d; int v = 1; if (!get(i, d)) { v = d.u.pd.value; rel(d); } return v; };
  auto chk = [&](int i) { PF_ParamDef d; bool v = false; if (!get(i, d)) { v = d.u.bd.value != 0; rel(d); } return v; };
  auto ang = [&](int i) { PF_ParamDef d; double v = 0; if (!get(i, d)) { v = FIX_2_FLOAT(d.u.ad.value); rel(d); } return v; };
  auto col = [&](int i) { PF_ParamDef d; fd2::RGBA c{ 1, 1, 1, 1 }; if (!get(i, d)) { c = { d.u.cd.value.red / 255.0f, d.u.cd.value.green / 255.0f, d.u.cd.value.blue / 255.0f, 1 }; rel(d); } return c; };
  p.threshold = flt(P_THRESH) / 100; p.smoothing = flt(P_SMOOTH);
  p.position = (fd2::Position)(pop(P_POSITION) - 1); p.size = flt(P_SIZE); p.distance = flt(P_DISTANCE);
  p.join = (fd2::Join)(pop(P_JOIN) - 1); p.miterLimit = flt(P_MITER); p.antialias = chk(P_AA);
  p.fill = pop(P_FILL) == 2 ? fd2::Fill::Along : fd2::Fill::Solid; p.color = col(P_COLOR); p.colorA = col(P_COLOR_A); p.colorB = col(P_COLOR_B);
  p.interp = pop(P_INTERP) == 2 ? fd2::Interp::RGB : fd2::Interp::OKLab; p.repeat = flt(P_REPEAT); p.gradOffset = flt(P_GOFF) / 100; p.seamBlur = flt(P_SEAM) / 100;
  p.gradWhole = pop(P_GBASE) == 2;
  p.trim = chk(P_TRIM_ON); p.trimStart = flt(P_TRIM_START) / 100; p.trimEnd = flt(P_TRIM_END) / 100; p.trimOffsetDeg = ang(P_TRIM_OFF);
  p.multi = pop(P_TRIM_MULTI) == 2 ? fd2::MultiMode::Individual : fd2::MultiMode::Simultaneous;
  p.order = (fd2::Order)(pop(P_TRIM_ORDER) - 1); p.startDeg = ang(P_TRIM_ANGLE); p.clockwise = pop(P_TRIM_DIR) == 1;
  p.dash = chk(P_DASH_ON); p.dashLen = flt(P_DASH_LEN); p.gapLen = flt(P_DASH_GAP); p.dashOffset = flt(P_DASH_OFF); p.dashAdjust = chk(P_DASH_FIT);
  p.cap = (fd2::Cap)(pop(P_CAP) - 1);
  p.composite = (fd2::Composite)(pop(P_COMP_MODE) - 1); p.strokeOpacity = flt(P_STROKE_OP) / 100; p.sourceOpacity = flt(P_SRC_OP) / 100;
  return PF_Err_NONE;
}

PF_Err PreRender(PF_InData* in_data, PF_OutData* out_data, PF_PreRenderExtra* extra) {
  PF_Err err = PF_Err_NONE;
  ERR(MixBuildIntoGuid(in_data, extra)); if (err) return err;
  RenderData* R = new (std::nothrow) RenderData(); if (!R) return PF_Err_OUT_OF_MEMORY;
  ReadParams(in_data, R->p);
  R->p.scale = std::max(dsX(in_data), dsY(in_data));
  const char* why = ""; R->view = fd2host::viewOf(in_data, &why); if (!R->view.use) R->why = why;
  ERR(extra->cb->GuidMixInPtr(in_data->effect_ref, (A_u_long)sizeof(R->view), &R->view)); if (err) { delete R; return err; }
  // the whole input (trimming and gradients depend on whole contours)
  PF_RenderRequest req = extra->input->output_request;
  req.rect.left = -1000000; req.rect.top = -1000000; req.rect.right = 1000000; req.rect.bottom = 1000000; req.preserve_rgb_of_zero_alpha = FALSE;
  PF_CheckoutResult in_result;
  ERR(extra->cb->checkout_layer(in_data->effect_ref, P_INPUT, P_INPUT, &req, in_data->current_time, in_data->time_step, in_data->time_scale, &in_result));
  if (err) { delete R; return err; }
  const fd2::Edges E = fd2::edgesOf(R->p);
  const double reachPx = std::max(std::fabs(E.Dn), std::fabs(E.Df)) * (R->p.join == fd2::Join::Miter ? std::max(1.0, R->p.miterLimit) : 1.0) + 2;
  const A_long reach = (A_long)std::ceil(reachPx);
  PF_LRect maxR = in_result.max_result_rect;
  if (maxR.right > maxR.left && maxR.bottom > maxR.top) { maxR.left -= reach; maxR.top -= reach; maxR.right += reach; maxR.bottom += reach; }
  PF_LRect res = extra->input->output_request.rect;
  res.left = std::max(res.left, maxR.left); res.top = std::max(res.top, maxR.top); res.right = std::min(res.right, maxR.right); res.bottom = std::min(res.bottom, maxR.bottom);
  if (res.right <= res.left || res.bottom <= res.top) res.left = res.top = res.right = res.bottom = 0;
  extra->output->result_rect = res; extra->output->max_result_rect = maxR; extra->output->solid = FALSE;
  R->outRect = res;
  extra->output->pre_render_data = R; extra->output->delete_pre_render_data_func = DeleteRenderData;
  return err;
}

template <typename Pix> inline void toFloat(const Pix& p, float o[4]);
template <> inline void toFloat<PF_Pixel8>(const PF_Pixel8& p, float o[4]) { o[0] = p.red / 255.0f; o[1] = p.green / 255.0f; o[2] = p.blue / 255.0f; o[3] = p.alpha / 255.0f; }
template <> inline void toFloat<PF_Pixel16>(const PF_Pixel16& p, float o[4]) { o[0] = p.red / 32768.0f; o[1] = p.green / 32768.0f; o[2] = p.blue / 32768.0f; o[3] = p.alpha / 32768.0f; }
template <> inline void toFloat<PF_PixelFloat>(const PF_PixelFloat& p, float o[4]) { o[0] = p.red; o[1] = p.green; o[2] = p.blue; o[3] = p.alpha; }
inline float c01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
template <typename Pix> inline void fromFloat(const float o[4], Pix& p);
template <> inline void fromFloat<PF_Pixel8>(const float o[4], PF_Pixel8& p) { p.red = (A_u_char)std::lround(c01(o[0]) * 255); p.green = (A_u_char)std::lround(c01(o[1]) * 255); p.blue = (A_u_char)std::lround(c01(o[2]) * 255); p.alpha = (A_u_char)std::lround(c01(o[3]) * 255); }
template <> inline void fromFloat<PF_Pixel16>(const float o[4], PF_Pixel16& p) { p.red = (A_u_short)std::lround(c01(o[0]) * 32768); p.green = (A_u_short)std::lround(c01(o[1]) * 32768); p.blue = (A_u_short)std::lround(c01(o[2]) * 32768); p.alpha = (A_u_short)std::lround(c01(o[3]) * 32768); }
template <> inline void fromFloat<PF_PixelFloat>(const float o[4], PF_PixelFloat& p) { p.red = o[0]; p.green = o[1]; p.blue = o[2]; p.alpha = o[3]; }

// (log only) how far the mapped contours lie from the fill AE drew: |alpha - 0.5| at their points, by the buffer's alpha
void LogFit(const fd2::LayerTrace& T, const fd2::Params2& p, const std::vector<float>& src, int w, int h) {
  if (!std::getenv("FUCHIDORY2_LOG")) return;
  fd2::Params2 q = p; q.smoothing = 0; q.join = fd2::Join::Round; fd2::Loops L; if (!fd2::mapLoops(fd2::prepareLayerContours(T, q), T.toBuf, L)) { Log("fit: behind the camera"); return; }
  double sum = 0, worst = 0; size_t n = 0, pts = 0;
  for (const auto& l : L) { pts += l.size() / 2;
    for (size_t i = 0; i + 1 < l.size(); i += 2) { const double x = l[i] - 0.5, y = l[i + 1] - 0.5; const int x0 = (int)std::floor(x), y0 = (int)std::floor(y); if (x0 < 0 || y0 < 0 || x0 + 1 >= w || y0 + 1 >= h) continue;
      auto a = [&](int X, int Y) { return (double)src[4 * ((size_t)Y * w + X) + 3]; }; const double fx = x - x0, fy = y - y0;
      const double v = std::fabs((a(x0, y0) * (1 - fx) + a(x0 + 1, y0) * fx) * (1 - fy) + (a(x0, y0 + 1) * (1 - fx) + a(x0 + 1, y0 + 1) * fx) * fy - q.threshold); sum += v; worst = std::max(worst, v); n++; } }
  Log("fit loops %d pts %d in %d mean %.4f max %.4f", (int)L.size(), (int)pts, (int)n, n ? sum / n : 0.0, worst);
}

template <typename Pix>
PF_Err RenderCPU(PF_InData* in_data, const RenderData& R, const fd2host::LayerImage* li, PF_EffectWorld* in, PF_EffectWorld* out) {
  const A_long ix0 = in->origin_x, iy0 = in->origin_y, iw = in->width, ih = in->height;
  const A_long ox0 = R.outRect.left, oy0 = R.outRect.top, ow = out->width, oh = out->height;
  // work buffer: the union of input and output (the border reaches beyond the input)
  const A_long wx0 = std::min(ix0, ox0), wy0 = std::min(iy0, oy0), wx1 = std::max(ix0 + iw, ox0 + ow), wy1 = std::max(iy0 + ih, oy0 + oh);
  const int bw = (int)(wx1 - wx0), bh = (int)(wy1 - wy0);
  std::vector<float> src((size_t)bw * bh * 4, 0.0f), dst((size_t)bw * bh * 4, 0.0f);
  for (A_long y = 0; y < ih; y++) { const Pix* row = reinterpret_cast<const Pix*>(reinterpret_cast<const char*>(in->data) + (size_t)y * in->rowbytes);
    for (A_long x = 0; x < iw; x++) toFloat(row[x], &src[((size_t)(y + iy0 - wy0) * bw + (x + ix0 - wx0)) * 4]); }
  // work buffer px -> layer px at full resolution (the start point, direction and order are measured there)
  const double sx = dsX(in_data), sy = dsY(in_data);
  fd2::Mat2 M; M.m[0] = 1 / sx; M.m[3] = 1 / sy; M.m[4] = wx0 / sx; M.m[5] = wy0 / sy;
  const double t0 = NowMs();
  fd2::LayerTrace T;
  if (li) {   // layer px -> comp px -> this resolution -> the work buffer
    T.alpha = li->alpha.data(); T.w = li->w; T.h = li->h; T.px = li->px; T.ox = li->ox; T.oy = li->oy; const double* H = R.view.toComp;
    for (int k = 0; k < 3; k++) { T.toBuf.m[k] = H[k] * sx - wx0 * H[6 + k]; T.toBuf.m[3 + k] = H[3 + k] * sy - wy0 * H[6 + k]; T.toBuf.m[6 + k] = H[6 + k]; }
    LogFit(T, R.p, src, bw, bh);
  }
  fd2::render(fd2::RenderInput{ src.data(), bw, bh, M, li ? &T : nullptr }, R.p, dst.data());
  Log("render %dx%d ds %g %g %.1f ms", bw, bh, sx, sy, NowMs() - t0);
  for (A_long y = 0; y < oh; y++) { Pix* orow = reinterpret_cast<Pix*>(reinterpret_cast<char*>(out->data) + (size_t)y * out->rowbytes);
    for (A_long x = 0; x < ow; x++) fromFloat(&dst[((size_t)(y + oy0 - wy0) * bw + (x + ox0 - wx0)) * 4], orow[x]); }
  return PF_Err_NONE;
}

PF_Err SmartRender(PF_InData* in_data, PF_OutData* out_data, PF_SmartRenderExtra* extra) {
  PF_Err err = PF_Err_NONE, err2 = PF_Err_NONE;
  const RenderData* R = reinterpret_cast<const RenderData*>(extra->input->pre_render_data);
  if (!R) return PF_Err_INTERNAL_STRUCT_DAMAGED;
  if (std::getenv("FUCHIDORY2_LOG")) Log("smart render [%s] eff %ld/%lu lay %ld/%lu", fd2host::whereOf(in_data).c_str(), (long)in_data->current_time, (unsigned long)in_data->time_scale, (long)R->view.layerT.value, (unsigned long)R->view.layerT.scale);
  PF_EffectWorld *in = nullptr, *out = nullptr;
  ERR(extra->cb->checkout_layer_pixels(in_data->effect_ref, P_INPUT, &in));
  ERR(extra->cb->checkout_output(in_data->effect_ref, &out));
  if (!err && in && out) {
    AEFX_SuiteScoper<PF_WorldSuite2> ws(in_data, kPFWorldSuite, kPFWorldSuiteVersion2, out_data);
    PF_PixelFormat fmt = PF_PixelFormat_INVALID; ERR(ws->PF_GetPixelFormat(out, &fmt));
    try {
      fd2host::LayerImage image; const fd2host::LayerImage* li = nullptr;
      if (!err && R->view.use && R->p.size > 0 && in->width > 0 && in->height > 0) {
        const double t0 = NowMs(); const char* why = "";
        if (fd2host::layerImage(in_data, R->view, fmt, image, &why)) { li = &image; double sum = 0; if (std::getenv("FUCHIDORY2_LOG")) for (size_t i = 0; i < image.alpha.size(); i++) sum += image.alpha[i] * (double)(1 + i % 9973);
          Log("layer picture sum %.6g %dx%d px %g at %g %g 3d %d %.1f ms", sum, image.w, image.h, image.px, image.ox, image.oy, (int)R->view.is3d, NowMs() - t0); }
        else Log("given picture: %s", why);
      }
      if (!R->view.use) Log("given picture: %s", R->why);
      if (!err) switch (fmt) {
        case PF_PixelFormat_ARGB128: err = RenderCPU<PF_PixelFloat>(in_data, *R, li, in, out); break;
        case PF_PixelFormat_ARGB64: err = RenderCPU<PF_Pixel16>(in_data, *R, li, in, out); break;
        case PF_PixelFormat_ARGB32: err = RenderCPU<PF_Pixel8>(in_data, *R, li, in, out); break;
        default: err = PF_Err_BAD_CALLBACK_PARAM; break;
      }
    } catch (const std::bad_alloc&) { err = PF_Err_OUT_OF_MEMORY; } catch (...) { err = PF_Err_INTERNAL_STRUCT_DAMAGED; }
  }
  ERR2(extra->cb->checkin_layer_pixels(in_data->effect_ref, P_INPUT));
  return err;
}

} // namespace

extern "C" DllExport PF_Err PluginDataEntryFunction2(PF_PluginDataPtr inPtr, PF_PluginDataCB2 inPluginDataCallBackPtr, SPBasicSuite* inSPBasicSuitePtr,
                                                    const char* inHostName, const char* inHostVersion) {
  PF_Err result = PF_Err_INVALID_CALLBACK;
  result = PF_REGISTER_EFFECT_EXT2(inPtr, inPluginDataCallBackPtr, FD2_NAME, "YK Fuchidory2", "Fuchidory", AE_RESERVED_INFO, "EffectMain", "");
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
      default: break;
    }
  } catch (...) { err = PF_Err_INTERNAL_STRUCT_DAMAGED; }
  if (err) Log("cmd %d err %d", (int)cmd, (int)err);
  return err;
}

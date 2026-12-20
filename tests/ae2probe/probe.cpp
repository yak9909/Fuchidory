// FD2Probe: a test-only effect (not shipped). It passes its input through unchanged and logs what an effect can learn about
// the layer's transform and the 3D camera, and whether it can get the layer's image before the transform.
// Built twice from this file: FDPROBE_SMART=1 (SmartFX: PF_Cmd_SMART_PRE_RENDER / SMART_RENDER) and 0 (PF_Cmd_FRAME_SETUP / RENDER).
// Log: FDPROBE_LOG (one line per fact). Images: FDPROBE_DIR/<comp>__<S|L>__<what>__f<NNN>.f32 (float RGBA, straight from AE).
// HANDOFF.md 12/20: "AE での試験".
#include "AEConfig.h"
#include "entry.h"
#include "AE_Effect.h"
#include "AE_EffectCB.h"
#include "AE_EffectCBSuites.h"
#include "AE_GeneralPlug.h"
#include "AE_Macros.h"
#include "AEFX_SuiteHelper.h"
#include "AEFX_SuiteHandlerTemplate.h"
#include "Param_Utils.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>
#define NOMINMAX
#include <windows.h>
#include <intrin.h>

#ifndef FDPROBE_SMART
#error FDPROBE_SMART must be 0 or 1
#endif
#if FDPROBE_SMART
#define PROBE_NAME "FD2Probe Smart"
#define PROBE_MATCH "YK FD2Probe Smart"
#define PROBE_TAG "S"
#else
#define PROBE_NAME "FD2Probe Legacy"
#define PROBE_MATCH "YK FD2Probe Legacy"
#define PROBE_TAG "L"
#endif

namespace {

enum { P_INPUT = 0, P_LAYER, P_TRY, P_CALL_SETUP, P_CALL_RENDER, P_NPV, P_SALT, P_NUM };
enum { TRY_NONE = 1, TRY_UPSTREAM, TRY_ITEM, TRY_PARAM, TRY_OVERRIDE };
void Log(const char* fmt, ...);
// render nesting on this thread: >1 = our render entered again from inside our own AEGP render (seen with a 3D footage
// layer and the EffectInput mark cleared: AE re-rendered the layer with this effect, 412 levels deep)
thread_local int t_renderDepth = 0;
struct DepthGuard { DepthGuard() { if (++t_renderDepth > 1) Log("[depth] render entered at depth %d (recursion)", t_renderDepth); } ~DepthGuard() { --t_renderDepth; } };

// AE internals (BEE.dll, AE 25.6; docs/results/fd2-transform-probe.md): AEGP_LayerRenderOptionsH is a BEE_LayerRenderOptions*
// (DupliX spike log 7.3). Every layer kind's Rasterize2DGraph uses, when IsGeometryOverridden, a scale-only matrix
// (GetOverrideMatrix = diag of the two floats SetOverrideScaling stores) instead of the layer-to-comp matrix: the layer is
// drawn in its own space. AE itself does this for the 3D renderer's layer textures (BEE_GetLayerTextureROForArtisan).
struct BeeFns {
  void (*SetOverrideScaling)(void* self, const double* xy) = nullptr;
  bool (*IsGeometryOverridden)(const void* self, bool) = nullptr;
  void (*SetROI)(void* self, const short* rect) = nullptr;           // M_Rect {top, left, bottom, right}, 16-bit
  const short* (*GetROI)(const void* self) = nullptr;
  // the "EffectInput" root-node parameter (AEGP_NewFromUpstreamOfEffect sets it) sends the checkout down the effect-input
  // path (sub_180451910), where the options are rebuilt and the override is lost; without it: BEE_ConformLayerRO (a copy)
  void (*ClearRootNodeParameters)(void* self) = nullptr;
  short (*GetEffectsToRender)(const void* self) = nullptr;
  short (*GetLayerStage)(const void* self) = nullptr;
  bool (*ExistRootNodeParameter)(const void* self, const void* wstr) = nullptr;
  bool ok() const { return SetOverrideScaling && IsGeometryOverridden && SetROI && GetROI; }
};
const BeeFns& Bee();

// Diagnostics: vtable slot 235 (+1880) = Rasterize2DGraph(this, IntrusivePtr* ret, const BEE_LayerRenderOptions&,
// const BEE_RenderTrace*, bool, RG_RenderNode*) of BEE_VectorLayer and BEE_TextLayer (tools/ida export, AE 25.6).
// While this thread is inside our own AEGP render (t_inProbe), each call is logged: who called, which options object
// arrived (ours or a rebuilt one), whether it carries the override. FDPROBE_FORCE=1 puts the override scale into the
// options that arrive before calling AE's function (test only: it writes into AE's object).
typedef void* (*RasterFn)(void* self, void* ret, void* ro, void* trace, char b, void* node);
RasterFn g_origVector = nullptr, g_origText = nullptr;
thread_local int t_inProbe = 0;
thread_local void* t_ourOpts = nullptr;
thread_local double t_scale = 1.0;
void* RasterHook(RasterFn orig, const char* kind, void* self, void* ret, void* ro, void* trace, char b, void* node) {
  if (t_inProbe) {
    HMODULE bee = GetModuleHandleW(L"BEE.dll");
    const uintptr_t ra = (uintptr_t)_ReturnAddress();
    HMODULE from = nullptr; GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)ra, &from);
    wchar_t mod[MAX_PATH] = L"?"; if (from) GetModuleFileNameW(from, mod, MAX_PATH);
    const bool over = Bee().IsGeometryOverridden(ro, false);
    Log("[hook] %s Rasterize2DGraph ro=%p ours=%d overridden=%d trace=%p b=%d caller=%ls+0x%llx", kind, ro, ro == t_ourOpts ? 1 : 0, over ? 1 : 0, trace, (int)b,
        std::wcsrchr(mod, L'\\') ? std::wcsrchr(mod, L'\\') + 1 : mod, (unsigned long long)(ra - (uintptr_t)from));
    {  // the call stack as module+offset (map to functions offline: tools/ida/stack.py)
      void* frames[48]; const USHORT n = RtlCaptureStackBackTrace(1, 48, frames, nullptr);
      std::string s;
      for (USHORT i = 0; i < n; i++) {
        HMODULE fm = nullptr; char b[96];
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)frames[i], &fm) && fm) {
          wchar_t mn[MAX_PATH] = L"?"; GetModuleFileNameW(fm, mn, MAX_PATH); const wchar_t* base = std::wcsrchr(mn, L'\\');
          std::snprintf(b, sizeof(b), " %ls+%llx", base ? base + 1 : mn, (unsigned long long)((uintptr_t)frames[i] - (uintptr_t)fm));
        } else std::snprintf(b, sizeof(b), " ?%p", frames[i]);
        s += b;
      }
      Log("[hook] stack%s", s.c_str());
    }
    const char* force = std::getenv("FDPROBE_FORCE");
    if (force && *force == '1' && !over) { const double s[2] = { t_scale, t_scale }; Bee().SetOverrideScaling(ro, s); Log("[hook] forced the override into ro=%p", ro); }
    (void)bee;
  }
  return orig(self, ret, ro, trace, b, node);
}
void* VectorHook(void* self, void* ret, void* ro, void* trace, char b, void* node) { return RasterHook(g_origVector, "vector", self, ret, ro, trace, b, node); }
void* TextHook(void* self, void* ret, void* ro, void* trace, char b, void* node) { return RasterHook(g_origText, "text", self, ret, ro, trace, b, node); }
bool InstallRasterHooks() {
#if !FDPROBE_SMART
  return false;  // only one of the two probes may write the slots (else the hooks chain into each other)
#endif
  static std::once_flag once; static bool ok = false;
  std::call_once(once, [] {
    HMODULE m = GetModuleHandleW(L"BEE.dll"); if (!m) return;
    struct { const char* vt; RasterFn hook; RasterFn* orig; } w[] = { { "??_7BEE_VectorLayer@@6B@", &VectorHook, &g_origVector }, { "??_7BEE_TextLayer@@6B@", &TextHook, &g_origText } };
    ok = true;
    for (auto& x : w) {
      void** vt = (void**)GetProcAddress(m, x.vt); if (!vt) { ok = false; continue; }
      void** slot = vt + 235; DWORD old = 0;
      if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) { ok = false; continue; }
      *x.orig = (RasterFn)*slot; *slot = (void*)x.hook; VirtualProtect(slot, sizeof(void*), old, &old);
      Log("[hook] %s slot 235: %p -> ours (BEE+0x%llx)", x.vt, (void*)*x.orig, (unsigned long long)((uintptr_t)*x.orig - (uintptr_t)m));
    }
  });
  return ok;
}

// 3D layers: inside our request AE renders the layer through the 3D renderer, which takes the layer's picture from
// AEGPDriver -> BEE_RenderTextureForArtisan (layer space, AE puts the override in itself: sub_1804923B0) and then
// projects it with the camera. With FDPROBE_TEX=1 the AEGPDriver import of that function is redirected while this thread
// is inside our request (t_inProbe): each texture AE returns is copied to a file with its M3 (texture px -> layer px).
// (DupliX hooks the same import: docs/experiments/2026-11-25-dev-log.md.)
typedef int (*RenderTexFn)(void* refcon, void* trace, unsigned flags, double* scale, float* rect, void** world, double* m3);
RenderTexFn g_origTex = nullptr;
thread_local int t_texIndex = 0;
thread_local std::string t_texBase;            // file name base for this request
thread_local const AEGP_WorldSuite3* t_ws = nullptr;
void WriteImage(const struct Ctx& C, const char* what, const void* base, A_long w, A_long h, A_long rowbytes, int bits, const char* note);
void LogTexture(void* world, const double* m3, const double* scale, const float* rect, unsigned flags);
int TexHook(void* refcon, void* trace, unsigned flags, double* scale, float* rect, void** world, double* m3) {
  // FDPROBE_TEXFULL=1: inside our request, ask for scale (1,1) and no suggested source rect (the whole layer, full size)
  double one[2] = { 1.0, 1.0 };
  // FDPROBE_TEXFULL=2: keep the 3D renderer's scale (its on-screen size), drop only the suggested rect
  if (t_inProbe) if (const char* f = std::getenv("FDPROBE_TEXFULL")) { if (*f == '1') { scale = one; rect = nullptr; } else if (*f == '2') rect = nullptr; }
  const int r = g_origTex(refcon, trace, flags, scale, rect, world, m3);
  if (t_inProbe && !r && world && *world) LogTexture(*world, m3, scale, rect, flags);
  return r;
}
void** FindImportSlot(HMODULE mod, const char* dll, const char* name) {
  auto* base = (unsigned char*)mod; auto* dos = (IMAGE_DOS_HEADER*)base; auto* nt = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
  const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
  if (!dir.VirtualAddress) return nullptr;
  for (auto* imp = (IMAGE_IMPORT_DESCRIPTOR*)(base + dir.VirtualAddress); imp->Name; imp++) {
    if (_stricmp((const char*)(base + imp->Name), dll)) continue;
    auto* names = (IMAGE_THUNK_DATA*)(base + (imp->OriginalFirstThunk ? imp->OriginalFirstThunk : imp->FirstThunk));
    auto* slots = (IMAGE_THUNK_DATA*)(base + imp->FirstThunk);
    for (; names->u1.AddressOfData; names++, slots++) {
      if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
      auto* ibn = (IMAGE_IMPORT_BY_NAME*)(base + names->u1.AddressOfData);
      if (!std::strcmp((const char*)ibn->Name, name)) return (void**)&slots->u1.Function;
    }
  }
  return nullptr;
}
bool InstallTexHook() {
#if !FDPROBE_SMART
  return false;
#endif
  static std::once_flag once; static bool ok = false;
  std::call_once(once, [] {
    HMODULE drv = GetModuleHandleW(L"AEGPDriver.aex"); if (!drv) { Log("[tex] AEGPDriver.aex not loaded"); return; }
    void** s = FindImportSlot(drv, "BEE.dll", "?BEE_RenderTextureForArtisan@@YAHPEAXPEAVBEE_RenderTrace@@IPEAV?$M_Vector2T@N@@PEAUM_FloatRect@@PEAPEAVPF_World@@PEAVM_Matrix3@@@Z");
    if (!s) { Log("[tex] import slot not found"); return; }
    DWORD old = 0; if (!VirtualProtect(s, sizeof(void*), PAGE_READWRITE, &old)) { Log("[tex] VirtualProtect failed"); return; }
    g_origTex = (RenderTexFn)*s; *s = (void*)&TexHook; VirtualProtect(s, sizeof(void*), old, &old);
    ok = true; Log("[tex] import hooked (orig %p)", (void*)g_origTex);
  });
  return ok;
}

const BeeFns& Bee() {
  static BeeFns f = [] {
    BeeFns b; HMODULE m = GetModuleHandleW(L"BEE.dll");
    if (m) {
      b.SetOverrideScaling = (decltype(b.SetOverrideScaling))GetProcAddress(m, "?SetOverrideScaling@BEE_LayerRenderOptions@@QEAAXAEBV?$M_Vector2T@N@@@Z");
      b.IsGeometryOverridden = (decltype(b.IsGeometryOverridden))GetProcAddress(m, "?IsGeometryOverridden@BEE_LayerRenderOptions@@QEBA_N_N@Z");
      b.SetROI = (decltype(b.SetROI))GetProcAddress(m, "?SetROI@BEE_RenderOptions@@QEAAXAEBUM_Rect@@@Z");
      b.GetROI = (decltype(b.GetROI))GetProcAddress(m, "?GetROI@BEE_RenderOptions@@QEBAAEBUM_Rect@@XZ");
      b.ClearRootNodeParameters = (decltype(b.ClearRootNodeParameters))GetProcAddress(m, "?ClearRootNodeParameters@BEE_LayerRenderOptions@@QEAAXXZ");
      b.GetEffectsToRender = (decltype(b.GetEffectsToRender))GetProcAddress(m, "?GetEffectsToRender@BEE_LayerRenderOptions@@QEBAFXZ");
      b.GetLayerStage = (decltype(b.GetLayerStage))GetProcAddress(m, "?GetLayerStage@BEE_LayerRenderOptions@@QEBAFXZ");
    }
    return b;
  }();
  return f;
}

AEGP_PluginID g_id = 0;

void Log(const char* fmt, ...) {
  const char* path = std::getenv("FDPROBE_LOG"); if (!path) return;
  static std::mutex m; std::lock_guard<std::mutex> l(m);
  if (FILE* f = std::fopen(path, "a")) {
    std::fprintf(f, "t%05lu ", GetCurrentThreadId());
    va_list ap; va_start(ap, fmt); std::vfprintf(f, fmt, ap); va_end(ap); std::fputc('\n', f); std::fclose(f);
  }
}

std::string Utf8(const A_UTF16Char* w) {
  if (!w) return "";
  const int n = WideCharToMultiByte(CP_UTF8, 0, (LPCWCH)w, -1, nullptr, 0, nullptr, nullptr);
  std::string s(n > 0 ? n - 1 : 0, '\0'); if (n > 1) WideCharToMultiByte(CP_UTF8, 0, (LPCWCH)w, -1, &s[0], n, nullptr, nullptr);
  return s;
}

// what the effect knows about where it is; filled once per call
struct Ctx {
  std::string where;      // "prerender", "render", "frame_setup"
  std::string comp = "?";
  long frame = -1;
  A_Time compT{ 0, 1 };
  bool ok = false;
};

std::string Mat(const A_Matrix4& m) {
  char b[640]; int k = 0;
  for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) k += std::snprintf(b + k, sizeof(b) - k, "%s%.6g", (r || c) ? " " : "", m.mat[r][c]);
  return b;
}

// in_data and the PF Interface / Layer suites: logs everything it can, never stops on an error
void ProbeContext(PF_InData* in_data, Ctx& C, bool callPF) {
  Log("[%s %s] in_data t=%ld/%lu step=%ld w=%ld h=%ld ds=%ld/%lu,%ld/%lu par=%ld/%lu extent=(%d,%d,%d,%d) out_origin=(%ld,%ld) pre_src_origin=(%ld,%ld) shutter=%ld/%ld",
      PROBE_TAG, C.where.c_str(), (long)in_data->current_time, (unsigned long)in_data->time_scale, (long)in_data->time_step,
      (long)in_data->width, (long)in_data->height, (long)in_data->downsample_x.num, (unsigned long)in_data->downsample_x.den,
      (long)in_data->downsample_y.num, (unsigned long)in_data->downsample_y.den, (long)in_data->pixel_aspect_ratio.num,
      (unsigned long)in_data->pixel_aspect_ratio.den, in_data->extent_hint.left, in_data->extent_hint.top, in_data->extent_hint.right,
      in_data->extent_hint.bottom, (long)in_data->output_origin_x, (long)in_data->output_origin_y, (long)in_data->pre_effect_source_origin_x,
      (long)in_data->pre_effect_source_origin_y, (long)in_data->shutter_angle, (long)in_data->shutter_phase);
  if (in_data->time_step) C.frame = (long)std::lround((double)in_data->current_time / (double)in_data->time_step);
  if (!callPF) { Log("[%s %s] pf_interface skipped (param off)", PROBE_TAG, C.where.c_str()); return; }
  A_Err e = A_Err_NONE;
  try {
    AEFX_SuiteScoper<AEGP_PFInterfaceSuite1> pfi(in_data, kAEGPPFInterfaceSuite, kAEGPPFInterfaceSuiteVersion1);
    AEFX_SuiteScoper<AEGP_LayerSuite9> ls(in_data, kAEGPLayerSuite, kAEGPLayerSuiteVersion9);
    AEFX_SuiteScoper<AEGP_CompSuite12> cs(in_data, kAEGPCompSuite, kAEGPCompSuiteVersion12);
    AEFX_SuiteScoper<AEGP_ItemSuite9> is(in_data, kAEGPItemSuite, kAEGPItemSuiteVersion9);
    AEFX_SuiteScoper<AEGP_MemorySuite1> ms(in_data, kAEGPMemorySuite, kAEGPMemorySuiteVersion1);
    AEFX_SuiteScoper<AEGP_StreamSuite6> ss(in_data, kAEGPStreamSuite, kAEGPStreamSuiteVersion6);
    AEFX_SuiteScoper<AEGP_CameraSuite2> cams(in_data, kAEGPCameraSuite, kAEGPCameraSuiteVersion2);

    AEGP_LayerH layer = nullptr;
    e = pfi->AEGP_GetEffectLayer(in_data->effect_ref, &layer);
    Log("[%s %s] GetEffectLayer err=%d layer=%p", PROBE_TAG, C.where.c_str(), (int)e, (void*)layer);
    e = pfi->AEGP_ConvertEffectToCompTime(in_data->effect_ref, in_data->current_time, in_data->time_scale, &C.compT);
    Log("[%s %s] ConvertEffectToCompTime err=%d comp_t=%ld/%lu", PROBE_TAG, C.where.c_str(), (int)e, (long)C.compT.value, (unsigned long)C.compT.scale);
    if (!layer) return;
    AEGP_CompH comp = nullptr; AEGP_ItemH compItem = nullptr;
    if (!ls->AEGP_GetLayerParentComp(layer, &comp) && comp && !cs->AEGP_GetItemFromComp(comp, &compItem) && compItem) {
      AEGP_MemHandle h = nullptr;
      if (!is->AEGP_GetItemName(g_id, compItem, &h) && h) { A_UTF16Char* p = nullptr; ms->AEGP_LockMemHandle(h, (void**)&p); C.comp = Utf8(p); ms->AEGP_UnlockMemHandle(h); ms->AEGP_FreeMemHandle(h); }
      A_long cw = 0, ch = 0; is->AEGP_GetItemDimensions(compItem, &cw, &ch);
      A_FpLong fps = 0; cs->AEGP_GetCompFramerate(comp, &fps);
      if (C.compT.scale) C.frame = (long)std::lround((double)C.compT.value / (double)C.compT.scale * fps);
      Log("[%s %s] comp '%s' %ldx%ld fps=%g frame=%ld", PROBE_TAG, C.where.c_str(), C.comp.c_str(), (long)cw, (long)ch, fps, C.frame);
    }
    AEGP_LayerFlags lf = 0; ls->AEGP_GetLayerFlags(layer, &lf);
    AEGP_ObjectType ot = AEGP_ObjectType_NONE; ls->AEGP_GetLayerObjectType(layer, &ot);
    AEGP_ItemH src = nullptr; ls->AEGP_GetLayerSourceItem(layer, &src);
    A_long sw = 0, sh = 0; if (src) is->AEGP_GetItemDimensions(src, &sw, &sh);
    AEGP_ItemType it = AEGP_ItemType_NONE; if (src) is->AEGP_GetItemType(src, &it);
    AEGP_LayerH parent = nullptr; ls->AEGP_GetLayerParent(layer, &parent);
    Log("[%s %s] layer flags=0x%x (collapse=%d 3d=%d) objtype=%d src_item=%p type=%d %ldx%ld parent=%p", PROBE_TAG, C.where.c_str(), (unsigned)lf,
        (lf & AEGP_LayerFlag_COLLAPSE) ? 1 : 0, (lf & AEGP_LayerFlag_LAYER_IS_3D) ? 1 : 0, (int)ot, (void*)src, (int)it, (long)sw, (long)sh, (void*)parent);
    A_Matrix4 m; std::memset(&m, 0, sizeof(m));
    e = ls->AEGP_GetLayerToWorldXform(layer, &C.compT, &m);
    Log("[%s %s] LayerToWorld err=%d M=[%s]", PROBE_TAG, C.where.c_str(), (int)e, Mat(m).c_str());
    const AEGP_LayerStream streams[] = { AEGP_LayerStream_ANCHORPOINT, AEGP_LayerStream_POSITION, AEGP_LayerStream_SCALE, AEGP_LayerStream_ROTATION,
                                         AEGP_LayerStream_ROTATE_X, AEGP_LayerStream_ROTATE_Y, AEGP_LayerStream_ORIENTATION };
    const char* names[] = { "anchor", "position", "scale", "rotation", "rotate_x", "rotate_y", "orientation" };
    for (int i = 0; i < 7; i++) {
      AEGP_StreamVal2 v; std::memset(&v, 0, sizeof(v)); AEGP_StreamType st = AEGP_StreamType_NO_DATA;
      e = ss->AEGP_GetLayerStreamValue(layer, streams[i], AEGP_LTimeMode_CompTime, &C.compT, FALSE, &v, &st);
      Log("[%s %s] stream %s err=%d type=%d v=(%g %g %g) one=%g", PROBE_TAG, C.where.c_str(), names[i], (int)e, (int)st, v.three_d.x, v.three_d.y, v.three_d.z, v.one_d);
    }
    AEGP_LayerH cam = nullptr;
    e = pfi->AEGP_GetEffectCamera(in_data->effect_ref, &C.compT, &cam);
    Log("[%s %s] GetEffectCamera err=%d camera=%p", PROBE_TAG, C.where.c_str(), (int)e, (void*)cam);
    if (cam) {
      A_Matrix4 cm; std::memset(&cm, 0, sizeof(cm));
      e = ls->AEGP_GetLayerToWorldXform(cam, &C.compT, &cm);
      Log("[%s %s] CameraLayerToWorld err=%d M=[%s]", PROBE_TAG, C.where.c_str(), (int)e, Mat(cm).c_str());
      AEGP_CameraType ct = AEGP_CameraType_NONE; cams->AEGP_GetCameraType(cam, &ct);
      AEGP_StreamVal2 z; std::memset(&z, 0, sizeof(z));
      e = ss->AEGP_GetLayerStreamValue(cam, AEGP_LayerStream_ZOOM, AEGP_LTimeMode_CompTime, &C.compT, FALSE, &z, nullptr);
      Log("[%s %s] camera type=%d zoom err=%d %g", PROBE_TAG, C.where.c_str(), (int)ct, (int)e, z.one_d);
    }
    A_Matrix4 em; std::memset(&em, 0, sizeof(em)); A_FpLong dist = 0; A_short pw = 0, ph = 0;
    e = pfi->AEGP_GetEffectCameraMatrix(in_data->effect_ref, &C.compT, &em, &dist, &pw, &ph);
    Log("[%s %s] GetEffectCameraMatrix err=%d dist=%g plane=%dx%d M=[%s]", PROBE_TAG, C.where.c_str(), (int)e, dist, (int)pw, (int)ph, Mat(em).c_str());
    C.ok = true;
  } catch (...) { Log("[%s %s] pf_interface: a suite is missing (exception)", PROBE_TAG, C.where.c_str()); }
}

std::string ImgPath(const Ctx& C, const char* what) {
  const char* dir = std::getenv("FDPROBE_DIR"); if (!dir) return "";
  char b[512]; std::snprintf(b, sizeof(b), "%s/%s__%s__%s__f%03ld.f32", dir, C.comp.c_str(), PROBE_TAG, what, C.frame);
  return b;
}

template <typename Pix> inline void toF(const Pix& p, float o[4]);
template <> inline void toF<PF_Pixel8>(const PF_Pixel8& p, float o[4]) { o[0] = p.red / 255.f; o[1] = p.green / 255.f; o[2] = p.blue / 255.f; o[3] = p.alpha / 255.f; }
template <> inline void toF<PF_Pixel16>(const PF_Pixel16& p, float o[4]) { o[0] = p.red / 32768.f; o[1] = p.green / 32768.f; o[2] = p.blue / 32768.f; o[3] = p.alpha / 32768.f; }
template <> inline void toF<PF_PixelFloat>(const PF_PixelFloat& p, float o[4]) { o[0] = p.red; o[1] = p.green; o[2] = p.blue; o[3] = p.alpha; }

// fmt 8 / 16 / 32: bits per channel of the rows at base
void WriteImage(const Ctx& C, const char* what, const void* base, A_long w, A_long h, A_long rowbytes, int bits, const char* note) {
  const std::string path = ImgPath(C, what);
  double sa = 0; A_long nz = 0;
  std::vector<float> buf((size_t)std::max<A_long>(w, 0) * std::max<A_long>(h, 0) * 4);
  for (A_long y = 0; y < h; y++) {
    const char* row = reinterpret_cast<const char*>(base) + (size_t)y * rowbytes;
    for (A_long x = 0; x < w; x++) {
      float* o = &buf[((size_t)y * w + x) * 4];
      if (bits == 8) toF(reinterpret_cast<const PF_Pixel8*>(row)[x], o);
      else if (bits == 16) toF(reinterpret_cast<const PF_Pixel16*>(row)[x], o);
      else toF(reinterpret_cast<const PF_PixelFloat*>(row)[x], o);
      sa += o[3]; if (o[3] > 0) nz++;
    }
  }
  if (!path.empty()) if (FILE* f = std::fopen(path.c_str(), "wb")) { std::fwrite(buf.data(), sizeof(float), buf.size(), f); std::fclose(f); }
  Log("[%s %s] image %s %ldx%ld bits=%d alpha_sum=%.1f alpha_px=%ld %s file=%s", PROBE_TAG, C.where.c_str(), what, (long)w, (long)h, bits, sa, (long)nz, note, path.c_str());
}

thread_local const Ctx* t_ctx = nullptr;
void LogTexture(void* world, const double* m3, const double* scale, const float* rect, unsigned flags) {
  if (!t_ws || !t_ctx) return;
  AEGP_WorldH wh = (AEGP_WorldH)world;
  A_long w = 0, h = 0; A_u_long rb = 0; AEGP_WorldType t = AEGP_WorldType_NONE;
  t_ws->AEGP_GetSize(wh, &w, &h); t_ws->AEGP_GetRowBytes(wh, &rb); t_ws->AEGP_GetType(wh, &t);
  const void* base = nullptr; int bits = 8;
  if (t == AEGP_WorldType_8) { PF_Pixel8* p = nullptr; t_ws->AEGP_GetBaseAddr8(wh, &p); base = p; bits = 8; }
  else if (t == AEGP_WorldType_16) { PF_Pixel16* p = nullptr; t_ws->AEGP_GetBaseAddr16(wh, &p); base = p; bits = 16; }
  else if (t == AEGP_WorldType_32) { PF_PixelFloat* p = nullptr; t_ws->AEGP_GetBaseAddr32(wh, &p); base = p; bits = 32; }
  char what[32]; std::snprintf(what, sizeof(what), "tex%d", t_texIndex++);
  char note[400];
  std::snprintf(note, sizeof(note), "flags=%u scale=(%g,%g) rect=(%g,%g,%g,%g) M3=[%g %g %g | %g %g %g | %g %g %g]", flags, scale ? scale[0] : -1, scale ? scale[1] : -1,
                rect ? rect[0] : -1, rect ? rect[1] : -1, rect ? rect[2] : -1, rect ? rect[3] : -1,
                m3 ? m3[0] : 0, m3 ? m3[1] : 0, m3 ? m3[2] : 0, m3 ? m3[3] : 0, m3 ? m3[4] : 0, m3 ? m3[5] : 0, m3 ? m3[6] : 0, m3 ? m3[7] : 0, m3 ? m3[8] : 0);
  if (base) WriteImage(*t_ctx, what, base, w, h, (A_long)rb, bits, note);
  else Log("[tex] %dx%d type %d: no base address %s", (int)w, (int)h, (int)t, note);
}

int BitsOf(PF_InData* in_data, PF_EffectWorld* w) {
  PF_PixelFormat fmt = PF_PixelFormat_INVALID;
  AEFX_SuiteScoper<PF_WorldSuite2> ws(in_data, kPFWorldSuite, kPFWorldSuiteVersion2);
  ws->PF_GetPixelFormat(w, &fmt);
  return fmt == PF_PixelFormat_ARGB128 ? 32 : fmt == PF_PixelFormat_ARGB64 ? 16 : 8;
}
void WriteWorld(PF_InData* in_data, const Ctx& C, const char* what, PF_EffectWorld* w) {
  char note[160]; std::snprintf(note, sizeof(note), "origin=(%ld,%ld) rowbytes=%ld", (long)w->origin_x, (long)w->origin_y, (long)w->rowbytes);
  WriteImage(C, what, w->data, w->width, w->height, w->rowbytes, BitsOf(in_data, w), note);
}

void WriteAegpWorld(PF_InData* in_data, const Ctx& C, const char* what, AEGP_WorldH wh, const A_LRect* region) {
  AEFX_SuiteScoper<AEGP_WorldSuite3> wsu(in_data, kAEGPWorldSuite, kAEGPWorldSuiteVersion3);
  A_long w = 0, h = 0; A_u_long rb = 0; AEGP_WorldType t = AEGP_WorldType_NONE;
  wsu->AEGP_GetSize(wh, &w, &h); wsu->AEGP_GetRowBytes(wh, &rb); wsu->AEGP_GetType(wh, &t);
  const void* base = nullptr; int bits = 8;
  if (t == AEGP_WorldType_8) { PF_Pixel8* p = nullptr; wsu->AEGP_GetBaseAddr8(wh, &p); base = p; bits = 8; }
  else if (t == AEGP_WorldType_16) { PF_Pixel16* p = nullptr; wsu->AEGP_GetBaseAddr16(wh, &p); base = p; bits = 16; }
  else if (t == AEGP_WorldType_32) { PF_PixelFloat* p = nullptr; wsu->AEGP_GetBaseAddr32(wh, &p); base = p; bits = 32; }
  char note[160]; std::snprintf(note, sizeof(note), "aegp_type=%d region=(%ld,%ld,%ld,%ld)", (int)t,
                                region ? (long)region->left : 0L, region ? (long)region->top : 0L, region ? (long)region->right : 0L, region ? (long)region->bottom : 0L);
  if (base) WriteImage(C, what, base, w, h, (A_long)rb, bits, note);
  else Log("[%s %s] image %s: no base address (type %d)", PROBE_TAG, C.where.c_str(), what, (int)t);
}

// the image of the layer before this effect (and, if AE gives it so, before the transform): AEGP render calls
void TryRender(PF_InData* in_data, const Ctx& C, int how) {
  A_Err e = A_Err_NONE;
  try {
    AEFX_SuiteScoper<AEGP_PFInterfaceSuite1> pfi(in_data, kAEGPPFInterfaceSuite, kAEGPPFInterfaceSuiteVersion1);
    AEFX_SuiteScoper<AEGP_RenderSuite5> rs(in_data, kAEGPRenderSuite, kAEGPRenderSuiteVersion5);
    if (how == TRY_OVERRIDE) {
      // only for 2D continuously rasterized layers (shape, text, collapsed): their input is transformed; and never from
      // inside our own render (a 3D footage layer recursed: see t_renderDepth)
      AEFX_SuiteScoper<AEGP_LayerSuite9> ls(in_data, kAEGPLayerSuite, kAEGPLayerSuiteVersion9);
      AEGP_LayerH layer = nullptr; pfi->AEGP_GetEffectLayer(in_data->effect_ref, &layer);
      AEGP_LayerFlags lf = 0; AEGP_ObjectType ot = AEGP_ObjectType_NONE;
      if (layer) { ls->AEGP_GetLayerFlags(layer, &lf); ls->AEGP_GetLayerObjectType(layer, &ot); }
      const bool flat = (lf & AEGP_LayerFlag_COLLAPSE) || ot == AEGP_ObjectType_VECTOR || ot == AEGP_ObjectType_TEXT;
      const bool is3d = (lf & AEGP_LayerFlag_LAYER_IS_3D) != 0;
      const char* a3 = std::getenv("FDPROBE_ALLOW3D");  // "1": also try 3D continuously rasterized layers (never 3D footage)
      const bool allow3d = a3 && *a3 == '1';
      if (!flat || (is3d && !allow3d) || t_renderDepth > 1) {
        Log("[%s %s] override: skipped (flat=%d 3d=%d depth=%d)", PROBE_TAG, C.where.c_str(), flat ? 1 : 0, is3d ? 1 : 0, t_renderDepth);
        return;
      }
    }
    if (how == TRY_UPSTREAM || how == TRY_OVERRIDE) {
      AEFX_SuiteScoper<AEGP_EffectSuite4> es(in_data, kAEGPEffectSuite, kAEGPEffectSuiteVersion4);
      AEFX_SuiteScoper<AEGP_LayerRenderOptionsSuite2> lro(in_data, kAEGPLayerRenderOptionsSuite, kAEGPLayerRenderOptionsSuiteVersion2);
      AEGP_EffectRefH eff = nullptr; AEGP_LayerRenderOptionsH opt = nullptr; AEGP_FrameReceiptH rec = nullptr;
      e = pfi->AEGP_GetNewEffectForEffect(g_id, in_data->effect_ref, &eff);
      Log("[%s %s] upstream GetNewEffectForEffect err=%d", PROBE_TAG, C.where.c_str(), (int)e);
      if (!e) e = lro->AEGP_NewFromUpstreamOfEffect(g_id, eff, &opt);
      Log("[%s %s] upstream NewFromUpstreamOfEffect err=%d", PROBE_TAG, C.where.c_str(), (int)e);
      if (!e && opt) {
        A_Time t{ 0, 1 }, st{ 0, 1 }; lro->AEGP_GetTime(opt, &t); lro->AEGP_GetTimeStep(opt, &st);
        lro->AEGP_SetTime(opt, C.compT);  // the layer's own time is the comp time here (layers start at 0)
        A_short dx = 0, dy = 0; lro->AEGP_GetDownsampleFactor(opt, &dx, &dy);
        Log("[%s %s] upstream options time=%ld/%lu step=%ld/%lu ds=%d,%d -> set %ld/%lu", PROBE_TAG, C.where.c_str(), (long)t.value, (unsigned long)t.scale,
            (long)st.value, (unsigned long)st.scale, (int)dx, (int)dy, (long)C.compT.value, (unsigned long)C.compT.scale);
        lro->AEGP_SetWorldType(opt, AEGP_WorldType_32);
        if (how == TRY_OVERRIDE) {
          const BeeFns& B = Bee();
          if (!B.ok()) { Log("[%s %s] override: BEE exports not found", PROBE_TAG, C.where.c_str()); lro->AEGP_Dispose(opt); if (eff) es->AEGP_DisposeEffect(eff); return; }
          const short* r0 = B.GetROI(opt);
          Log("[%s %s] override: before overridden=%d roi(t,l,b,r)=(%d,%d,%d,%d)", PROBE_TAG, C.where.c_str(), B.IsGeometryOverridden(opt, false) ? 1 : 0, r0[0], r0[1], r0[2], r0[3]);
          // FDPROBE_OVS: the override scale (default 1); FDPROBE_TOFF: shift the render time by this many time units
          // (the keys are held, so the picture is the same, but no cached frame can match)
          // "auto": the layer's on-screen scale this frame, sqrt|det| of LayerToWorld's 2D part
          const char* ovs = std::getenv("FDPROBE_OVS"); double sc = ovs ? std::atof(ovs) : 1.0;
          if (ovs && !std::strcmp(ovs, "auto")) {
            AEFX_SuiteScoper<AEGP_LayerSuite9> ls2(in_data, kAEGPLayerSuite, kAEGPLayerSuiteVersion9);
            AEGP_LayerH lay = nullptr; pfi->AEGP_GetEffectLayer(in_data->effect_ref, &lay);
            A_Matrix4 m; std::memset(&m, 0, sizeof(m));
            if (lay && !ls2->AEGP_GetLayerToWorldXform(lay, &C.compT, &m)) sc = std::sqrt(std::fabs(m.mat[0][0] * m.mat[1][1] - m.mat[0][1] * m.mat[1][0]));
            if (!(sc > 0.01)) sc = 1.0;
            Log("[%s %s] override: auto scale %g", PROBE_TAG, C.where.c_str(), sc);
          }
          const double s[2] = { sc, sc };
          B.SetOverrideScaling(opt, s);
          if (const char* ds = std::getenv("FDPROBE_DS")) {  // a downsample the effect's own input never has: no cache hit possible
            const short f = (short)std::max(1, std::atoi(ds)); lro->AEGP_SetDownsampleFactor(opt, f, f);
            Log("[%s %s] override: downsample %d", PROBE_TAG, C.where.c_str(), (int)f);
          }
          if (const char* toff = std::getenv("FDPROBE_TOFF")) {
            A_Time t2 = C.compT; t2.value += std::atoi(toff); lro->AEGP_SetTime(opt, t2);
            Log("[%s %s] override: time shifted to %ld/%lu", PROBE_TAG, C.where.c_str(), (long)t2.value, (unsigned long)t2.scale);
          }
          // FDPROBE_ROI: "keep" (default) | "margin:N" (grow the ROI by N on every side) | "box:t,l,b,r"
          const char* roi = std::getenv("FDPROBE_ROI");
          short nr[4] = { r0[0], r0[1], r0[2], r0[3] };
          int a = 0, b2 = 0, c = 0, d = 0;
          if (roi && std::sscanf(roi, "margin:%d", &a) == 1) { nr[0] = (short)std::max(-32000, nr[0] - a); nr[1] = (short)std::max(-32000, nr[1] - a); nr[2] = (short)std::min(32000, nr[2] + a); nr[3] = (short)std::min(32000, nr[3] + a); }
          else if (roi && std::sscanf(roi, "box:%d,%d,%d,%d", &a, &b2, &c, &d) == 4) { nr[0] = (short)a; nr[1] = (short)b2; nr[2] = (short)c; nr[3] = (short)d; }
          B.SetROI(opt, nr);
          const short* r1 = B.GetROI(opt);
          Log("[%s %s] override: after overridden=%d roi(t,l,b,r)=(%d,%d,%d,%d) mode=%s", PROBE_TAG, C.where.c_str(), B.IsGeometryOverridden(opt, false) ? 1 : 0, r1[0], r1[1], r1[2], r1[3], roi ? roi : "keep");
          if (const char* pl = std::getenv("FDPROBE_PLAIN")) if (*pl == '1') {
            if (B.ClearRootNodeParameters) {
              B.ClearRootNodeParameters(opt);
              Log("[%s %s] override: root-node parameters cleared (no EffectInput); effects_to_render=%d layer_stage=%d", PROBE_TAG, C.where.c_str(),
                  B.GetEffectsToRender ? (int)B.GetEffectsToRender(opt) : -99, B.GetLayerStage ? (int)B.GetLayerStage(opt) : -99);
            }
            else Log("[%s %s] override: ClearRootNodeParameters not found", PROBE_TAG, C.where.c_str());
          }
          if (const char* hk = std::getenv("FDPROBE_HOOK")) if (*hk == '1') {
            const bool hooked = InstallRasterHooks();
            if (!hooked) Log("[%s %s] override: hooks not installed", PROBE_TAG, C.where.c_str());
            t_inProbe = 1; t_ourOpts = opt; t_scale = sc;
          }
          if (const char* tx = std::getenv("FDPROBE_TEX")) if (*tx == '1') {
            if (!InstallTexHook()) Log("[%s %s] override: texture hook not installed", PROBE_TAG, C.where.c_str());
            t_inProbe = 1; t_ourOpts = opt; t_scale = sc;
          }
        }
        AEFX_SuiteScoper<AEGP_WorldSuite3> wsTex(in_data, kAEGPWorldSuite, kAEGPWorldSuiteVersion3);
        t_ws = wsTex.get(); t_ctx = &C; t_texIndex = 0;
        e = rs->AEGP_RenderAndCheckoutLayerFrame(opt, nullptr, nullptr, &rec);
        t_inProbe = 0; t_ourOpts = nullptr; t_ws = nullptr; t_ctx = nullptr;
        Log("[%s %s] upstream RenderAndCheckoutLayerFrame err=%d receipt=%p", PROBE_TAG, C.where.c_str(), (int)e, (void*)rec);
        if (!e && rec) {
          AEGP_WorldH wh = nullptr; A_LRect reg{ 0, 0, 0, 0 };
          const A_Err e1 = rs->AEGP_GetReceiptWorld(rec, &wh);
          Log("[%s %s] receipt world err=%d world=%p", PROBE_TAG, C.where.c_str(), (int)e1, (void*)wh);
          const A_Err e2 = wh ? rs->AEGP_GetRenderedRegion(rec, &reg) : A_Err(-1);  // crashes on a receipt without a world
          Log("[%s %s] rendered region err=%d (%ld,%ld,%ld,%ld)", PROBE_TAG, C.where.c_str(), (int)e2, (long)reg.left, (long)reg.top, (long)reg.right, (long)reg.bottom);
          if (wh) {
            AEFX_SuiteScoper<AEGP_WorldSuite3> wsu(in_data, kAEGPWorldSuite, kAEGPWorldSuiteVersion3);
            A_long ww = 0, hh = 0; AEGP_WorldType ty = AEGP_WorldType_NONE; wsu->AEGP_GetSize(wh, &ww, &hh); wsu->AEGP_GetType(wh, &ty);
            Log("[%s %s] world %ldx%ld type %d", PROBE_TAG, C.where.c_str(), (long)ww, (long)hh, (int)ty);
          }
          if (wh) WriteAegpWorld(in_data, C, how == TRY_OVERRIDE ? "override" : "upstream", wh, &reg);
          rs->AEGP_CheckinFrame(rec);
        }
        lro->AEGP_Dispose(opt);
      }
      if (eff) es->AEGP_DisposeEffect(eff);
    } else if (how == TRY_ITEM) {
      AEFX_SuiteScoper<AEGP_LayerSuite9> ls(in_data, kAEGPLayerSuite, kAEGPLayerSuiteVersion9);
      AEFX_SuiteScoper<AEGP_RenderOptionsSuite4> ro(in_data, kAEGPRenderOptionsSuite, kAEGPRenderOptionsSuiteVersion4);
      AEGP_LayerH layer = nullptr; AEGP_ItemH src = nullptr; AEGP_RenderOptionsH opt = nullptr; AEGP_FrameReceiptH rec = nullptr;
      pfi->AEGP_GetEffectLayer(in_data->effect_ref, &layer);
      if (layer) ls->AEGP_GetLayerSourceItem(layer, &src);
      Log("[%s %s] item source=%p", PROBE_TAG, C.where.c_str(), (void*)src);
      if (src) {
        e = ro->AEGP_NewFromItem(g_id, src, &opt);
        Log("[%s %s] item NewFromItem err=%d", PROBE_TAG, C.where.c_str(), (int)e);
        if (!e && opt) {
          A_Time lt{ 0, 1 }; ls->AEGP_ConvertCompToLayerTime(layer, &C.compT, &lt);
          ro->AEGP_SetTime(opt, lt); ro->AEGP_SetWorldType(opt, AEGP_WorldType_32);
          e = rs->AEGP_RenderAndCheckoutFrame(opt, nullptr, nullptr, &rec);
          Log("[%s %s] item RenderAndCheckoutFrame err=%d receipt=%p", PROBE_TAG, C.where.c_str(), (int)e, (void*)rec);
          if (!e && rec) {
            AEGP_WorldH wh = nullptr; A_LRect reg{ 0, 0, 0, 0 };
            rs->AEGP_GetReceiptWorld(rec, &wh); rs->AEGP_GetRenderedRegion(rec, &reg);
            if (wh) WriteAegpWorld(in_data, C, "item", wh, &reg);
            rs->AEGP_CheckinFrame(rec);
          }
          ro->AEGP_Dispose(opt);
        }
      }
    }
  } catch (...) { Log("[%s %s] try %d: a suite is missing (exception)", PROBE_TAG, C.where.c_str(), how); }
}

int ParamInt(PF_InData* in_data, int idx, bool popup) {
  PF_ParamDef d; AEFX_CLR_STRUCT(d);
  if (PF_CHECKOUT_PARAM(in_data, idx, in_data->current_time, in_data->time_step, in_data->time_scale, &d)) return popup ? 1 : 0;
  const int v = popup ? d.u.pd.value : d.u.bd.value; PF_CHECKIN_PARAM(in_data, &d); return v;
}

PF_Err GlobalSetup(PF_InData* in_data, PF_OutData* out_data) {
  out_data->my_version = PF_VERSION(0, 1, 0, PF_Stage_DEVELOP, 1);
  out_data->out_flags = PF_OutFlag_DEEP_COLOR_AWARE | PF_OutFlag_NON_PARAM_VARY;
  out_data->out_flags2 = PF_OutFlag2_SUPPORTS_QUERY_DYNAMIC_FLAGS | PF_OutFlag2_I_USE_3D_CAMERA
#if FDPROBE_SMART
                         | PF_OutFlag2_SUPPORTS_SMART_RENDER | PF_OutFlag2_FLOAT_COLOR_AWARE
#endif
      ;
  A_Err e = A_Err_NONE;
  try { AEFX_SuiteScoper<AEGP_UtilitySuite6> u(in_data, kAEGPUtilitySuite, kAEGPUtilitySuiteVersion6); e = u->AEGP_RegisterWithAEGP(nullptr, PROBE_NAME, &g_id); }
  catch (...) { e = -1; }
  Log("[%s global_setup] RegisterWithAEGP err=%d id=%ld", PROBE_TAG, (int)e, (long)g_id);
  return PF_Err_NONE;
}

PF_Err ParamsSetup(PF_InData* in_data, PF_OutData* out_data) {
  PF_ParamDef def;
  AEFX_CLR_STRUCT(def); PF_ADD_LAYER("Other layer", PF_LayerDefault_NONE, P_LAYER);
  AEFX_CLR_STRUCT(def); PF_ADD_POPUP("Try", 5, 1, "None|Upstream render|Source item render|Layer param checkout|Upstream, layer space (override)", P_TRY);
  AEFX_CLR_STRUCT(def); PF_ADD_CHECKBOXX("PF Interface in setup", TRUE, 0, P_CALL_SETUP);
  AEFX_CLR_STRUCT(def); PF_ADD_CHECKBOXX("PF Interface in render", TRUE, 0, P_CALL_RENDER);
  AEFX_CLR_STRUCT(def); PF_ADD_CHECKBOXX("Non-param vary", TRUE, 0, P_NPV);
  AEFX_CLR_STRUCT(def); PF_ADD_FLOAT_SLIDERX("Salt", 0, 1000000, 0, 1000000, 0, PF_Precision_INTEGER, 0, 0, P_SALT);
  out_data->num_params = P_NUM;
  return PF_Err_NONE;
}

PF_Err QueryDynamicFlags(PF_InData* in_data, PF_OutData* out_data) {
  // params[] is not valid here: check the parameter out (as src/host/fuchidory.cpp does)
  const bool npv = ParamInt(in_data, P_NPV, false) != 0;
  if (npv) out_data->out_flags |= PF_OutFlag_NON_PARAM_VARY; else out_data->out_flags &= ~PF_OutFlag_NON_PARAM_VARY;
  Log("[%s query_dynamic_flags] npv=%d", PROBE_TAG, npv ? 1 : 0);
  return PF_Err_NONE;
}

#if FDPROBE_SMART
struct PreData { Ctx C; int tryHow = TRY_NONE; bool callRender = true; };
void DeletePreData(void* p) { delete reinterpret_cast<PreData*>(p); }

PF_Err PreRender(PF_InData* in_data, PF_OutData* out_data, PF_PreRenderExtra* extra) {
  PF_Err err = PF_Err_NONE;
  PreData* P = new PreData();
  P->C.where = "prerender";
  ProbeContext(in_data, P->C, ParamInt(in_data, P_CALL_SETUP, false) != 0);
  P->tryHow = ParamInt(in_data, P_TRY, true); P->callRender = ParamInt(in_data, P_CALL_RENDER, false) != 0;
  PF_RenderRequest req = extra->input->output_request; req.preserve_rgb_of_zero_alpha = FALSE;
  PF_CheckoutResult r; AEFX_CLR_STRUCT(r);
  err = extra->cb->checkout_layer(in_data->effect_ref, P_INPUT, P_INPUT, &req, in_data->current_time, in_data->time_step, in_data->time_scale, &r);
  const PF_LRect& q = extra->input->output_request.rect;
  Log("[S prerender] request=(%ld,%ld,%ld,%ld) field=%d checkout err=%d result=(%ld,%ld,%ld,%ld) max=(%ld,%ld,%ld,%ld) ref=%ldx%ld par=%ld/%lu solid=%d",
      (long)q.left, (long)q.top, (long)q.right, (long)q.bottom, (int)extra->input->output_request.field, (int)err, (long)r.result_rect.left, (long)r.result_rect.top, (long)r.result_rect.right, (long)r.result_rect.bottom,
      (long)r.max_result_rect.left, (long)r.max_result_rect.top, (long)r.max_result_rect.right, (long)r.max_result_rect.bottom, (long)r.ref_width, (long)r.ref_height,
      (long)r.par.num, (unsigned long)r.par.den, (int)r.solid);
  if (!err && P->tryHow == TRY_PARAM) {
    PF_CheckoutResult r2; AEFX_CLR_STRUCT(r2); PF_RenderRequest q2 = req;
    q2.rect.left = q2.rect.top = -1000000; q2.rect.right = q2.rect.bottom = 1000000;
    const PF_Err e2 = extra->cb->checkout_layer(in_data->effect_ref, P_LAYER, P_LAYER, &q2, in_data->current_time, in_data->time_step, in_data->time_scale, &r2);
    Log("[S prerender] param checkout err=%d result=(%ld,%ld,%ld,%ld) max=(%ld,%ld,%ld,%ld) ref=%ldx%ld", (int)e2, (long)r2.result_rect.left, (long)r2.result_rect.top,
        (long)r2.result_rect.right, (long)r2.result_rect.bottom, (long)r2.max_result_rect.left, (long)r2.max_result_rect.top, (long)r2.max_result_rect.right,
        (long)r2.max_result_rect.bottom, (long)r2.ref_width, (long)r2.ref_height);
    if (e2) P->tryHow = TRY_NONE;
  }
  if (err) { delete P; return err; }
  extra->output->result_rect = r.result_rect; extra->output->max_result_rect = r.max_result_rect; extra->output->solid = FALSE;
  extra->output->pre_render_data = P; extra->output->delete_pre_render_data_func = DeletePreData;
  return PF_Err_NONE;
}

PF_Err SmartRender(PF_InData* in_data, PF_OutData* out_data, PF_SmartRenderExtra* extra) {
  DepthGuard dg;
  PF_Err err = PF_Err_NONE;
  const PreData* P = reinterpret_cast<const PreData*>(extra->input->pre_render_data);
  Ctx C; C.where = "render";
  ProbeContext(in_data, C, P ? P->callRender : true);
  if (!C.ok && P) { C.comp = P->C.comp; C.frame = P->C.frame; C.compT = P->C.compT; }
  PF_EffectWorld *in = nullptr, *out = nullptr;
  ERR(extra->cb->checkout_layer_pixels(in_data->effect_ref, P_INPUT, &in));
  ERR(extra->cb->checkout_output(in_data->effect_ref, &out));
  Log("[S render] checkout in err=%d in=%p out=%p", (int)err, (void*)in, (void*)out);
  if (!err && in && out) {
    WriteWorld(in_data, C, "input", in);
    // pass the input through: input rect and output rect are both the checkout result, same origin
    const A_long w = std::min(in->width, out->width), h = std::min(in->height, out->height);
    const int bits = BitsOf(in_data, in); const size_t px = bits == 32 ? 16 : bits == 16 ? 8 : 4;
    for (A_long y = 0; y < h; y++) std::memcpy((char*)out->data + (size_t)y * out->rowbytes, (const char*)in->data + (size_t)y * in->rowbytes, (size_t)w * px);
    Log("[S render] out %ldx%ld origin=(%ld,%ld)", (long)out->width, (long)out->height, (long)out->origin_x, (long)out->origin_y);
  }
  if (P && P->tryHow == TRY_PARAM) {
    PF_EffectWorld* lw = nullptr; const PF_Err e2 = extra->cb->checkout_layer_pixels(in_data->effect_ref, P_LAYER, &lw);
    Log("[S render] param pixels err=%d world=%p", (int)e2, (void*)lw);
    if (!e2 && lw) WriteWorld(in_data, C, "param", lw);
    if (!e2) extra->cb->checkin_layer_pixels(in_data->effect_ref, P_LAYER);
  } else if (P && (P->tryHow == TRY_UPSTREAM || P->tryHow == TRY_ITEM || P->tryHow == TRY_OVERRIDE)) TryRender(in_data, C, P->tryHow);
  extra->cb->checkin_layer_pixels(in_data->effect_ref, P_INPUT);
  return err;
}
#else
PF_Err FrameSetup(PF_InData* in_data, PF_OutData* out_data, PF_ParamDef* params[]) {
  Ctx C; C.where = "frame_setup";
  ProbeContext(in_data, C, params[P_CALL_SETUP]->u.bd.value != 0);
  return PF_Err_NONE;
}

PF_Err Render(PF_InData* in_data, PF_OutData* out_data, PF_ParamDef* params[], PF_LayerDef* output) {
  DepthGuard dg;
  Ctx C; C.where = "render";
  ProbeContext(in_data, C, params[P_CALL_RENDER]->u.bd.value != 0);
  PF_EffectWorld* in = &params[P_INPUT]->u.ld;
  WriteWorld(in_data, C, "input", in);
  Log("[L render] output %ldx%ld origin=(%ld,%ld) extent=(%d,%d,%d,%d)", (long)output->width, (long)output->height, (long)output->origin_x, (long)output->origin_y,
      output->extent_hint.left, output->extent_hint.top, output->extent_hint.right, output->extent_hint.bottom);
  PF_Err err = PF_COPY(in, output, nullptr, nullptr);
  const int how = params[P_TRY]->u.pd.value;
  if (how == TRY_PARAM) {
    PF_ParamDef d; AEFX_CLR_STRUCT(d);
    const PF_Err e2 = PF_CHECKOUT_PARAM(in_data, P_LAYER, in_data->current_time, in_data->time_step, in_data->time_scale, &d);
    Log("[L render] param checkout err=%d data=%p %ldx%ld", (int)e2, d.u.ld.data, (long)d.u.ld.width, (long)d.u.ld.height);
    if (!e2) { if (d.u.ld.data) WriteWorld(in_data, C, "param", &d.u.ld); PF_CHECKIN_PARAM(in_data, &d); }
  } else if (how == TRY_UPSTREAM || how == TRY_ITEM || how == TRY_OVERRIDE) TryRender(in_data, C, how);
  return err;
}
#endif

} // namespace

extern "C" DllExport PF_Err PluginDataEntryFunction2(PF_PluginDataPtr inPtr, PF_PluginDataCB2 cb, SPBasicSuite* sp, const char* host, const char* ver) {
  PF_Err result = PF_Err_INVALID_CALLBACK;  // the macro assigns to `result`
  result = PF_REGISTER_EFFECT_EXT2(inPtr, cb, PROBE_NAME, PROBE_MATCH, "Fuchidory", AE_RESERVED_INFO, "EffectMain", "");
  return result;
}

extern "C" DllExport PF_Err EffectMain(PF_Cmd cmd, PF_InData* in_data, PF_OutData* out_data, PF_ParamDef* params[], PF_LayerDef* output, void* extra) {
  PF_Err err = PF_Err_NONE;
  try {
    switch (cmd) {
      case PF_Cmd_GLOBAL_SETUP: err = GlobalSetup(in_data, out_data); break;
      case PF_Cmd_PARAMS_SETUP: err = ParamsSetup(in_data, out_data); break;
      case PF_Cmd_QUERY_DYNAMIC_FLAGS: err = QueryDynamicFlags(in_data, out_data); break;
#if FDPROBE_SMART
      case PF_Cmd_SMART_PRE_RENDER: err = PreRender(in_data, out_data, reinterpret_cast<PF_PreRenderExtra*>(extra)); break;
      case PF_Cmd_SMART_RENDER: err = SmartRender(in_data, out_data, reinterpret_cast<PF_SmartRenderExtra*>(extra)); break;
#else
      case PF_Cmd_FRAME_SETUP: err = FrameSetup(in_data, out_data, params); break;
      case PF_Cmd_RENDER: err = Render(in_data, out_data, params, output); break;
#endif
      default: break;
    }
  } catch (...) { err = PF_Err_INTERNAL_STRUCT_DAMAGED; }
  if (cmd != PF_Cmd_GLOBAL_SETUP && cmd != PF_Cmd_PARAMS_SETUP) Log("[%s cmd] %d err=%d", PROBE_TAG, (int)cmd, (int)err);
  return err;
}

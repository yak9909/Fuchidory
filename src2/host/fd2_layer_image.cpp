// Fuchidory2 - the layer's picture before its transform. From tests/ae2probe/probe.cpp (the trials that found each step).
// How: AEGP's layer render options are a BEE_LayerRenderOptions. SetOverrideScaling makes the layer draw itself with a
// scale-only matrix instead of layer-to-comp (AE's own 3D renderer does this for its layer textures); the "EffectInput"
// mark is cleared, else AE rebuilds the options and the override is lost. A 3D layer goes through the 3D renderer even so:
// there the texture it receives (BEE_RenderTextureForArtisan, imported by AEGPDriver) is copied, during our request only.
// These are AE's internals: used only with the major version they were studied in; everywhere else, and whenever a step does
// not work out, the caller draws from the picture AE gave it.
#include "fd2_layer_image.h"
#include "AEFX_SuiteHelper.h"
#include "AEFX_SuiteHandlerTemplate.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <new>
#include <type_traits>
#define NOMINMAX
#include <windows.h>

namespace fd2host {
namespace {

const int BEE_MAJOR = 25;   // After Effects 2025
AEGP_PluginID g_id = 0;
thread_local int t_depth = 0;
struct Depth { Depth() { ++t_depth; } ~Depth() { --t_depth; } };

struct Bee {
  void (*SetOverrideScaling)(void*, const double*) = nullptr;
  bool (*IsGeometryOverridden)(const void*, bool) = nullptr;
  void (*SetROI)(void*, const short*) = nullptr;                 // top, left, bottom, right
  void (*ClearRootNodeParameters)(void*) = nullptr;
  short (*GetEffectsToRender)(const void*) = nullptr;            // how many effects lie before this one
  bool ok = false;
};
int majorOf(HMODULE m) {
  HRSRC r = FindResourceW(m, MAKEINTRESOURCEW(1), MAKEINTRESOURCEW(16)); HGLOBAL g = r ? LoadResource(m, r) : nullptr;   // VS_VERSION_INFO, RT_VERSION
  const char* p = g ? (const char*)LockResource(g) : nullptr; const DWORD n = r ? SizeofResource(m, r) : 0;
  for (DWORD i = 0; p && i + sizeof(VS_FIXEDFILEINFO) <= n; i += 4) { VS_FIXEDFILEINFO f; std::memcpy(&f, p + i, sizeof f); if (f.dwSignature == 0xFEEF04BD) return (int)HIWORD(f.dwFileVersionMS); }
  return 0;
}
const Bee& bee() {
  static const Bee b = [] {
    Bee f; HMODULE m = GetModuleHandleW(L"BEE.dll"); if (!m || majorOf(m) != BEE_MAJOR) return f;
    auto get = [&](auto& fn, const char* name) { fn = (std::remove_reference_t<decltype(fn)>)GetProcAddress(m, name); return fn != nullptr; };
    f.ok = get(f.SetOverrideScaling, "?SetOverrideScaling@BEE_LayerRenderOptions@@QEAAXAEBV?$M_Vector2T@N@@@Z");
    f.ok = get(f.IsGeometryOverridden, "?IsGeometryOverridden@BEE_LayerRenderOptions@@QEBA_N_N@Z") && f.ok;
    f.ok = get(f.SetROI, "?SetROI@BEE_RenderOptions@@QEAAXAEBUM_Rect@@@Z") && f.ok;
    f.ok = get(f.ClearRootNodeParameters, "?ClearRootNodeParameters@BEE_LayerRenderOptions@@QEAAXXZ") && f.ok;
    f.ok = get(f.GetEffectsToRender, "?GetEffectsToRender@BEE_LayerRenderOptions@@QEBAFXZ") && f.ok;
    return f;
  }();
  return b;
}

bool copyAlpha(const AEGP_WorldSuite3* ws, AEGP_WorldH wh, LayerImage& o) {
  A_long w = 0, h = 0; A_u_long rb = 0; AEGP_WorldType t = AEGP_WorldType_NONE;
  if (ws->AEGP_GetSize(wh, &w, &h) || ws->AEGP_GetRowBytes(wh, &rb) || ws->AEGP_GetType(wh, &t) || w <= 0 || h <= 0) return false;
  o.w = (int)w; o.h = (int)h; o.alpha.resize((size_t)w * h);
  auto rows = [&](auto* p, float k) { if (!p) return false;
    for (A_long y = 0; y < h; y++) { auto* r = reinterpret_cast<decltype(p)>(reinterpret_cast<char*>(p) + (size_t)y * rb); for (A_long x = 0; x < w; x++) o.alpha[(size_t)y * w + x] = r[x].alpha * k; }
    return true; };
  if (t == AEGP_WorldType_8) { PF_Pixel8* p = nullptr; return !ws->AEGP_GetBaseAddr8(wh, &p) && rows(p, 1 / 255.f); }
  if (t == AEGP_WorldType_16) { PF_Pixel16* p = nullptr; return !ws->AEGP_GetBaseAddr16(wh, &p) && rows(p, 1 / 32768.f); }
  if (t == AEGP_WorldType_32) { PF_PixelFloat* p = nullptr; return !ws->AEGP_GetBaseAddr32(wh, &p) && rows(p, 1.f); }
  return false;
}

// ---- the 3D renderer's layer texture
typedef int (*RenderTexFn)(void* refcon, void* trace, unsigned flags, double* scale, float* rect, void** world, double* m3);
RenderTexFn g_tex = nullptr;
struct TexRequest { const AEGP_WorldSuite3* ws; double px; LayerImage* out; int count; bool ok; };
thread_local TexRequest* t_tex = nullptr;
int texHook(void* refcon, void* trace, unsigned flags, double* scale, float* rect, void** world, double* m3) {
  TexRequest* q = t_tex; if (!q) return g_tex(refcon, trace, flags, scale, rect, world, m3);
  double s[2] = { q->px, q->px };
  const int r = g_tex(refcon, trace, flags, s, nullptr, world, m3);   // the whole layer at our scale
  if (r || !world || !*world || !m3) return r;
  if (q->count++ == 0) {
    // m3: texture px -> layer px, row vectors
    LayerImage& o = *q->out; const double k = m3[0];
    if (k > 0 && std::fabs(m3[4] - k) < 1e-6 * k && std::fabs(m3[1]) < 1e-6 * k && std::fabs(m3[3]) < 1e-6 * k) {
      try { q->ok = copyAlpha(q->ws, (AEGP_WorldH)*world, o); } catch (...) { q->ok = false; }
      o.px = 1 / k; o.ox = m3[6]; o.oy = m3[7];
    }
  }
  return r;
}
void** importSlot(HMODULE mod, const char* dll, const char* name) {
  auto* base = (unsigned char*)mod; auto* nt = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
  const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT]; if (!dir.VirtualAddress) return nullptr;
  for (auto* imp = (IMAGE_IMPORT_DESCRIPTOR*)(base + dir.VirtualAddress); imp->Name; imp++) {
    if (_stricmp((const char*)(base + imp->Name), dll)) continue;
    auto* names = (IMAGE_THUNK_DATA*)(base + (imp->OriginalFirstThunk ? imp->OriginalFirstThunk : imp->FirstThunk)); auto* slots = (IMAGE_THUNK_DATA*)(base + imp->FirstThunk);
    for (; names->u1.AddressOfData; names++, slots++) if (!IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal) && !std::strcmp((const char*)((IMAGE_IMPORT_BY_NAME*)(base + names->u1.AddressOfData))->Name, name)) return (void**)&slots->u1.Function;
  }
  return nullptr;
}
bool installTexHook() {
  static std::once_flag once; static bool ok = false;
  std::call_once(once, [] {
    HMODULE drv = GetModuleHandleW(L"AEGPDriver.aex"); if (!drv) return;
    void** s = importSlot(drv, "BEE.dll", "?BEE_RenderTextureForArtisan@@YAHPEAXPEAVBEE_RenderTrace@@IPEAV?$M_Vector2T@N@@PEAUM_FloatRect@@PEAPEAVPF_World@@PEAVM_Matrix3@@@Z");
    DWORD old = 0; if (!s || !VirtualProtect(s, sizeof(void*), PAGE_READWRITE, &old)) return;
    // our code stays in the table until AE quits: keep this module loaded
    HMODULE self = nullptr; GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, (LPCWSTR)&texHook, &self);
    g_tex = (RenderTexFn)*s; InterlockedExchangePointer(s, (void*)&texHook); VirtualProtect(s, sizeof(void*), old, &old); ok = true;
  });
  return ok;
}

bool invert(const A_Matrix4& A, double o[4][4]) {
  double a[4][8]; for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) { a[r][c] = A.mat[r][c]; a[r][c + 4] = r == c; }
  for (int c = 0; c < 4; c++) { int p = c; for (int r = c + 1; r < 4; r++) if (std::fabs(a[r][c]) > std::fabs(a[p][c])) p = r;
    if (std::fabs(a[p][c]) < 1e-12) return false; std::swap(a[p], a[c]); const double d = a[c][c]; for (double& v : a[c]) v /= d;
    for (int r = 0; r < 4; r++) if (r != c) { const double f = a[r][c]; for (int k = 0; k < 8; k++) a[r][k] -= f * a[c][k]; } }
  for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) o[r][c] = a[r][c + 4];
  return true;
}
} // namespace

std::string whereOf(PF_InData* in_data) {
  try {
    AEFX_SuiteScoper<AEGP_PFInterfaceSuite1> pfi(in_data, kAEGPPFInterfaceSuite, kAEGPPFInterfaceSuiteVersion1);
    AEFX_SuiteScoper<AEGP_LayerSuite9> ls(in_data, kAEGPLayerSuite, kAEGPLayerSuiteVersion9);
    AEFX_SuiteScoper<AEGP_CompSuite12> cs(in_data, kAEGPCompSuite, kAEGPCompSuiteVersion12);
    AEFX_SuiteScoper<AEGP_ItemSuite9> is(in_data, kAEGPItemSuite, kAEGPItemSuiteVersion9);
    AEFX_SuiteScoper<AEGP_MemorySuite1> ms(in_data, kAEGPMemorySuite, kAEGPMemorySuiteVersion1);
    AEGP_LayerH layer = nullptr; AEGP_CompH comp = nullptr; AEGP_ItemH item = nullptr; AEGP_MemHandle h = nullptr; A_Time t{ 0, 1 };
    if (pfi->AEGP_GetEffectLayer(in_data->effect_ref, &layer) || !layer || ls->AEGP_GetLayerParentComp(layer, &comp) || cs->AEGP_GetItemFromComp(comp, &item) || is->AEGP_GetItemName(g_id, item, &h) || !h) return "?";
    pfi->AEGP_ConvertEffectToCompTime(in_data->effect_ref, in_data->current_time, in_data->time_scale, &t);
    char b[300] = "?"; A_UTF16Char* p = nullptr; if (!ms->AEGP_LockMemHandle(h, (void**)&p) && p) WideCharToMultiByte(CP_UTF8, 0, (LPCWCH)p, -1, b, 256, nullptr, nullptr); ms->AEGP_UnlockMemHandle(h); ms->AEGP_FreeMemHandle(h);
    char o[340]; std::snprintf(o, sizeof o, "%s %.4f", b, t.scale ? (double)t.value / t.scale : 0.0); return o;
  } catch (...) { return "?"; }
}
bool insideRequest() { return t_depth > 0; }

void registerPlugin(PF_InData* in_data) {
  try { AEFX_SuiteScoper<AEGP_UtilitySuite6> u(in_data, kAEGPUtilitySuite, kAEGPUtilitySuiteVersion6); if (u->AEGP_RegisterWithAEGP(nullptr, "Fuchidory2", &g_id)) g_id = 0; } catch (...) { g_id = 0; }
}

LayerView viewOf(PF_InData* in_data, const char** why) {
  LayerView v; std::memset((void*)&v, 0, sizeof v); v.compT.scale = v.layerT.scale = 1; v.px = 1;
  auto no = [&](const char* w) { *why = w; v.use = 0; return v; };
  if (in_data->appl_id != 'FXTC' || !g_id) return no("no AEGP");
  if (std::getenv("FUCHIDORY2_GIVEN")) return no("FUCHIDORY2_GIVEN");   // (tests: the old way, to compare)
  if (!bee().ok) return no("another version of After Effects");
  if (in_data->pixel_aspect_ratio.num != (A_long)in_data->pixel_aspect_ratio.den) return no("pixel aspect");
  try {
    AEFX_SuiteScoper<AEGP_PFInterfaceSuite1> pfi(in_data, kAEGPPFInterfaceSuite, kAEGPPFInterfaceSuiteVersion1);
    AEFX_SuiteScoper<AEGP_LayerSuite9> ls(in_data, kAEGPLayerSuite, kAEGPLayerSuiteVersion9);
    AEFX_SuiteScoper<AEGP_CompSuite12> cs(in_data, kAEGPCompSuite, kAEGPCompSuiteVersion12);
    AEFX_SuiteScoper<AEGP_ItemSuite9> is(in_data, kAEGPItemSuite, kAEGPItemSuiteVersion9);
    AEGP_LayerH layer = nullptr; AEGP_LayerFlags lf = 0; AEGP_ObjectType ot = AEGP_ObjectType_NONE;
    if (pfi->AEGP_GetEffectLayer(in_data->effect_ref, &layer) || !layer || ls->AEGP_GetLayerFlags(layer, &lf) || ls->AEGP_GetLayerObjectType(layer, &ot)) return no("no layer");
    if (lf & AEGP_LayerFlag_ADJUSTMENT_LAYER) return no("adjustment layer");
    const bool drawn = ot == AEGP_ObjectType_VECTOR || ot == AEGP_ObjectType_TEXT;
    if (!drawn) {
      if (!(lf & AEGP_LayerFlag_COLLAPSE)) return no("given before the transform already");
      AEGP_ItemH src = nullptr; AEGP_ItemType it = AEGP_ItemType_NONE; ls->AEGP_GetLayerSourceItem(layer, &src); if (src) is->AEGP_GetItemType(src, &it);
      if (it != AEGP_ItemType_FOOTAGE) return no("collapsed comp");   // (the override does not reach the layers inside)
    }
    v.is3d = (lf & AEGP_LayerFlag_LAYER_IS_3D) ? 1 : 0;
    if (pfi->AEGP_ConvertEffectToCompTime(in_data->effect_ref, in_data->current_time, in_data->time_scale, &v.compT) || ls->AEGP_ConvertCompToLayerTime(layer, &v.compT, &v.layerT)) return no("time");
    A_Matrix4 M; std::memset(&M, 0, sizeof M); if (ls->AEGP_GetLayerToWorldXform(layer, &v.compT, &M)) return no("matrix");
    double* H = v.toComp;
    if (!v.is3d) { const double h[9] = { M.mat[0][0], M.mat[1][0], M.mat[3][0], M.mat[0][1], M.mat[1][1], M.mat[3][1], 0, 0, 1 }; std::copy(h, h + 9, H); }
    else {
      AEGP_CompH comp = nullptr; AEGP_ItemH item = nullptr; A_long cw = 0, ch = 0; A_Matrix4 C; std::memset(&C, 0, sizeof C); A_FpLong dist = 0; A_short pw = 0, ph = 0; double I[4][4];
      if (ls->AEGP_GetLayerParentComp(layer, &comp) || !comp || cs->AEGP_GetItemFromComp(comp, &item) || is->AEGP_GetItemDimensions(item, &cw, &ch)) return no("comp");
      if (pfi->AEGP_GetEffectCameraMatrix(in_data->effect_ref, &v.compT, &C, &dist, &pw, &ph) || !(dist > 0) || !invert(C, I)) return no("camera");
      // layer (x, y) -> camera space (row vectors, M then the camera's inverse) -> dist * (X, Y) / Z + the comp's middle
      const int row[3] = { 0, 1, 3 };
      for (int k = 0; k < 3; k++) { double q[3]; for (int c = 0; c < 3; c++) { q[c] = 0; for (int j = 0; j < 4; j++) q[c] += M.mat[row[k]][j] * I[j][c]; }
        H[k] = q[0] + cw / 2.0 * q[2] / dist; H[3 + k] = q[1] + ch / 2.0 * q[2] / dist; H[6 + k] = q[2] / dist; }
    }
    A_FloatRect b{ 0, 0, 0, 0 }; if (ls->AEGP_GetLayerMaskedBounds(layer, AEGP_LTimeMode_CompTime, &v.compT, &b) || !(b.right > b.left) || !(b.bottom > b.top)) return no("bounds");
    v.bounds[0] = b.left; v.bounds[1] = b.top; v.bounds[2] = b.right; v.bounds[3] = b.bottom;
    // the picture's scale: at least 2, and as fine as the layer is shown, in powers of two - so it stays the same while the
    // layer moves, and the contour with it (a scale that followed the layer's brought the jitter back: probe, 12/21). Less
    // where the picture would grow past 40 million px or AE's 16-bit rectangles
    fd2::Mat3 T; std::copy(H, H + 9, T.m); const double mx = (b.left + b.right) / 2, my = (b.top + b.bottom) / 2; double x0, y0, x1, y1, x2, y2, s = 1;
    if (project(T, mx, my, x0, y0) && project(T, mx + 1, my, x1, y1) && project(T, mx, my + 1, x2, y2)) s = std::max(std::hypot(x1 - x0, y1 - y0), std::hypot(x2 - x0, y2 - y0));
    v.px = std::min(32.0, std::max(2.0, std::exp2(std::ceil(std::log2(std::max(s, 1e-3)) - 1e-6))));
    const double bw = b.right - b.left + 32, bh = b.bottom - b.top + 32, reachMax = 16 + std::max({ std::fabs((double)b.left), std::fabs((double)b.top), std::fabs((double)b.right), std::fabs((double)b.bottom) });
    while (v.px > 1.0 / 64 && (bw * bh * v.px * v.px > 4e7 || reachMax * v.px > 30000)) v.px /= 2;
    v.use = 1; *why = ""; return v;
  } catch (...) { return no("a suite is missing"); }
}

bool layerImage(PF_InData* in_data, const LayerView& v, PF_PixelFormat fmt, LayerImage& out, const char** why) {
  const Bee& B = bee(); *why = "";
  if (!v.use || !B.ok) { *why = "off"; return false; }
  if (t_depth > 0) { *why = "nested"; return false; }
  if (v.is3d && !installTexHook()) { *why = "no 3D texture entry"; return false; }
  Depth depth; bool ok = false;
  try {
    AEFX_SuiteScoper<AEGP_PFInterfaceSuite1> pfi(in_data, kAEGPPFInterfaceSuite, kAEGPPFInterfaceSuiteVersion1);
    AEFX_SuiteScoper<AEGP_LayerSuite9> ls(in_data, kAEGPLayerSuite, kAEGPLayerSuiteVersion9);
    AEFX_SuiteScoper<AEGP_RenderSuite5> rs(in_data, kAEGPRenderSuite, kAEGPRenderSuiteVersion5);
    AEFX_SuiteScoper<AEGP_EffectSuite4> es(in_data, kAEGPEffectSuite, kAEGPEffectSuiteVersion4);
    AEFX_SuiteScoper<AEGP_LayerRenderOptionsSuite2> lro(in_data, kAEGPLayerRenderOptionsSuite, kAEGPLayerRenderOptionsSuiteVersion2);
    AEFX_SuiteScoper<AEGP_WorldSuite3> ws(in_data, kAEGPWorldSuite, kAEGPWorldSuiteVersion3);
    struct Held {   // released on every way out
      const AEGP_EffectSuite4* es; const AEGP_LayerRenderOptionsSuite2* lro; const AEGP_RenderSuite5* rs;
      AEGP_EffectRefH eff = nullptr; AEGP_LayerRenderOptionsH opt = nullptr; AEGP_FrameReceiptH rec = nullptr;
      ~Held() { t_tex = nullptr; if (rec) rs->AEGP_CheckinFrame(rec); if (opt) lro->AEGP_Dispose(opt); if (eff) es->AEGP_DisposeEffect(eff); }
    } H{ es.get(), lro.get(), rs.get() };
    AEGP_LayerH layer = nullptr;
    if (pfi->AEGP_GetEffectLayer(in_data->effect_ref, &layer) || !layer || pfi->AEGP_GetNewEffectForEffect(g_id, in_data->effect_ref, &H.eff) || !H.eff ||
        lro->AEGP_NewFromUpstreamOfEffect(g_id, H.eff, &H.opt) || !H.opt) { *why = "options"; return false; }
    // an effect before this one works on the transformed picture: in the layer's own coordinates it gives another shape than
    // the one shown (a choker's 5 px become 7.5 at 150 %), so there is no "before the transform" to trace
    for (short i = 0, n = B.GetEffectsToRender(H.opt); i < n; i++) {
      AEGP_EffectRefH e = nullptr; AEGP_EffectFlags f = AEGP_EffectFlags_ACTIVE;
      if (es->AEGP_GetLayerEffectByIndex(g_id, layer, i, &e) || !e) { *why = "effects before"; return false; }
      es->AEGP_GetEffectFlags(e, &f); es->AEGP_DisposeEffect(e);
      if (f & AEGP_EffectFlags_ACTIVE) { *why = "an effect before this one"; return false; }
    }
    lro->AEGP_SetTime(H.opt, v.layerT); lro->AEGP_SetDownsampleFactor(H.opt, 1, 1);   // (another one also changes the 3D texture's M3, not its scale)
    lro->AEGP_SetWorldType(H.opt, fmt == PF_PixelFormat_ARGB128 ? AEGP_WorldType_32 : fmt == PF_PixelFormat_ARGB64 ? AEGP_WorldType_16 : AEGP_WorldType_8);
    double s[2] = { v.px, v.px };
    // 3D: were the same request in AE's cache, the 3D renderer would not run and no texture would come by. The texture's scale
    // is set in texHook, so this number only makes the request a new one
    if (v.is3d) { static std::atomic<unsigned> serial{ (unsigned)GetTickCount64() * 2654435761u }; s[0] = s[1] = v.px * (1 + (double)(serial++ & 0xFFFFF) / 0x100000); }
    B.SetOverrideScaling(H.opt, s);
    // the region: the layer's bounds with room for what they may leave out (strokes, italics)
    auto sh = [&](double q) { return (short)std::max(-32000.0, std::min(32000.0, q)); }; const double room = 500;
    const short roi[4] = { sh(std::floor((v.bounds[1] - room) * v.px)), sh(std::floor((v.bounds[0] - room) * v.px)), sh(std::ceil((v.bounds[3] + room) * v.px)), sh(std::ceil((v.bounds[2] + room) * v.px)) };
    B.SetROI(H.opt, roi); B.ClearRootNodeParameters(H.opt);
    if (!B.IsGeometryOverridden(H.opt, false)) { *why = "override"; return false; }
    TexRequest tex{ ws.get(), v.px, &out, 0, false }; if (v.is3d) t_tex = &tex;
    const A_Err e = rs->AEGP_RenderAndCheckoutLayerFrame(H.opt, nullptr, nullptr, &H.rec); t_tex = nullptr;
    if (e) { *why = "render"; return false; }
    if (v.is3d) { ok = tex.ok && tex.count == 1; if (!ok) *why = tex.count == 0 ? "no texture" : tex.count > 1 ? "several textures" : "texture"; }
    else {
      AEGP_WorldH wh = nullptr; A_LRect r{ 0, 0, 0, 0 };
      // (without a world, GetRenderedRegion brings AE down)
      if (!H.rec || rs->AEGP_GetReceiptWorld(H.rec, &wh) || !wh || rs->AEGP_GetRenderedRegion(H.rec, &r)) { *why = "empty"; return false; }
      ok = copyAlpha(ws.get(), wh, out) && out.w == r.right - r.left && out.h == r.bottom - r.top; out.px = v.px; out.ox = r.left / v.px; out.oy = r.top / v.px;
      if (!ok) *why = "picture";
    }
  } catch (const std::bad_alloc&) { *why = "memory"; ok = false; } catch (...) { *why = "a suite is missing"; ok = false; }
  return ok;
}

} // namespace fd2host

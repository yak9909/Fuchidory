// Fuchidory CLI: renders the border for a raw RGBA8 input buffer with the browser preview's parameters, so the C++
// engine can be compared pixel by pixel with the preview (the reference).
//   fd_cli <params.txt> <in.rgba> <w> <h> <out.rgba>
// params.txt: one "key value..." per line, using the preview's parameter names (see tools/bench/compare.cjs).
#include "../../src/core/fd_render.h"
#include "../../src/core/fd_geom.h"
#include "../../src/gpu/fd_cuda.h"
#include "../../src/core/fd_prof.h"
#include "../../src/engine/fd_engine_params.h"
#include "../../src/kernels/fd_k_contour.h"
#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <thread>
#include <atomic>
#include <chrono>
#include <algorithm>
#include <algorithm>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

using namespace fd;

static std::map<std::string, std::string> readKV(const char* path) {
  std::map<std::string, std::string> kv; std::ifstream f(path); std::string line;
  while (std::getline(f, line)) { const auto sp = line.find(' '); if (sp == std::string::npos) continue; kv[line.substr(0, sp)] = line.substr(sp + 1); }
  return kv;
}

// FD_CLI_ABORT_AT=n: the render is asked to stop the n-th time it asks (the host's PF_ABORT), to try the stopping paths
static std::atomic<int> gAbortCalls{ 0 };
static int testAbort(void*) { static const int at = std::getenv("FD_CLI_ABORT_AT") ? std::atoi(std::getenv("FD_CLI_ABORT_AT")) : 0; return at > 0 && ++gAbortCalls >= at ? 1 : 0; }

int main(int argc, char** argv) {
  if (argc < 6) { std::fprintf(stderr, "usage: fd_cli params.txt in.rgba w h out.rgba\n"); return 2; }
  auto kv = readKV(argv[1]); const int w = std::atoi(argv[3]), h = std::atoi(argv[4]);
  std::vector<unsigned char> in((size_t)w * h * 4);
  const std::string inName = argv[2]; const bool f32 = inName.size() > 4 && inName.substr(inName.size() - 4) == ".f32"; // AE dump: raw float alpha
  std::vector<float> a; if (f32) { a.resize((size_t)w * h); FILE* f = std::fopen(argv[2], "rb"); if (!f) { std::perror("in"); return 1; } std::fread(a.data(), sizeof(float), a.size(), f); std::fclose(f);
    for (size_t i = 0; i < a.size(); i++) { in[i * 4] = 250; in[i * 4 + 1] = 217; in[i * 4 + 2] = 179; in[i * 4 + 3] = (unsigned char)std::nearbyint(std::min(1.0f, std::max(0.0f, a[i])) * 255); } }
  else { FILE* f = std::fopen(argv[2], "rb"); if (!f) { std::perror("in"); return 1; } std::fread(in.data(), 1, in.size(), f); std::fclose(f); }
  if (f32 && kv.count("aeSource")) { // a capture from AE (src/host/fd_capture.h): the source's own colours, next to the parameters
    std::string p = argv[1]; const auto sl = p.find_last_of("/\\"); const std::string& src = kv["aeSource"];
    p = src.find(':') != std::string::npos || src[0] == '/' || src[0] == '\\' ? src : (sl == std::string::npos ? std::string() : p.substr(0, sl + 1)) + src; // (relative: next to the parameters)
    std::vector<unsigned char> s((size_t)w * h * 4);
    if (FILE* f = std::fopen(p.c_str(), "rb")) { if (std::fread(s.data(), 1, s.size(), f) == s.size()) for (size_t i = 0; i < s.size(); i += 4) { in[i] = s[i]; in[i + 1] = s[i + 1]; in[i + 2] = s[i + 2]; } std::fclose(f); }
    else std::fprintf(stderr, "aeSource %s not found (default colours)\n", p.c_str()); }
  auto num = [&](const char* k, double d) { auto it = kv.find(k); return it == kv.end() ? d : std::atof(it->second.c_str()); };
  auto str = [&](const char* k, const char* d) { auto it = kv.find(k); return it == kv.end() ? std::string(d) : it->second; };
  auto bol = [&](const char* k, bool d) { auto it = kv.find(k); return it == kv.end() ? d : (it->second == "true" || it->second == "1"); };
  auto hex = [](const std::string& s, float rgb[3]) { const unsigned n = (unsigned)std::strtoul(s.c_str() + 1, nullptr, 16); rgb[0] = ((n >> 16) & 255) / 255.0f; rgb[1] = ((n >> 8) & 255) / 255.0f; rgb[2] = (n & 255) / 255.0f; };

  Params A;
  A.thresh = num("thresh", 50); A.smooth = num("smooth", 0);
  { const auto p = str("position", "outside"); A.position = p == "inside" ? Position::Inside : p == "center" ? Position::Center : Position::Outside; }
  A.width = num("width", 16); A.distance = num("distance", 0); A.blur = num("blur", 0);
  A.overlap = str("overlap", "merge") == "merge" ? Overlap::Merge : Overlap::Independent;
  { const auto j = str("join", "round"); A.join = j == "miter" ? Join::Miter : j == "bevel" ? Join::Bevel : Join::Round; }
  A.miter = num("miter", 4); A.aa = bol("aa", true);
  A.polyOn = bol("polyOn", false); A.polySimplify = num("polySimplify", 6); A.polyCorner = num("polyCorner", 45); A.polyDetail = (int)num("polyDetail", 0); A.polyRough = num("polyRough", 0);
  { const auto m = str("polyMotion", "fixed"); A.polyMotion = m == "smooth" ? PolyMotion::Smooth : m == "boil" ? PolyMotion::Boil : PolyMotion::Fixed; }
  A.polySpeed = num("polySpeed", 1); A.polyHold = (int)num("polyHold", 3); A.polySeed = (int)num("polySeed", 1); A.frame = num("frame", 0);
  A.fill = str("fill", "solid") == "gradient" ? Fill::Gradient : Fill::Solid; hex(str("color", "#ff5a36"), A.color);
  { const auto s = str("interp", "oklab"); A.interp = s == "oklch" ? Interp::OkLch : s == "linear" ? Interp::Linear : s == "rgb" ? Interp::Rgb : s == "hsv" ? Interp::Hsv : s == "step" ? Interp::Step : Interp::OkLab; }
  { const auto s = str("gshape", "radial"); A.gshape = s == "along" ? GShape::Along : s == "across" ? GShape::Across : s == "linear" ? GShape::Linear : GShape::Radial; }
  A.radCx = num("radCx", 0); A.radCy = num("radCy", 0);
  { const auto s = str("alongBase", "parts"); A.alongBase = s == "path" ? AlongBase::Path : s == "outline" ? AlongBase::Outline : s == "visible" ? AlongBase::Visible : AlongBase::Parts; }
  A.alongFit = bol("alongFit", false); A.lineOrder = str("lineOrder", "blend") == "stack" ? LineOrder::Stack : LineOrder::Blend;
  A.loops = num("loops", 1); A.loopOff = num("loopOff", 0); A.loopSeam = num("loopSeam", 20); A.acrossRepeat = (int)num("acrossRepeat", 1);
  A.linCx = num("linCx", 0); A.linCy = num("linCy", 0); A.linAngle = num("linAngle", 0); A.linWidth = num("linWidth", 400); A.gReverse = bol("gReverse", false);
  if (kv.count("stops")) { A.stops.clear(); std::istringstream ss(kv["stops"]); std::string tok;
    while (ss >> tok) { Stop s; float rgb[3]; double pos, a, mid; std::string col; std::istringstream t(tok); std::string f;
      std::getline(t, f, ','); pos = std::atof(f.c_str()); std::getline(t, col, ','); std::getline(t, f, ','); a = std::atof(f.c_str()); std::getline(t, f, ','); mid = std::atof(f.c_str());
      hex(col, rgb); s.pos = (float)pos; s.r = rgb[0]; s.g = rgb[1]; s.b = rgb[2]; s.a = (float)a; s.mid = (float)mid; A.stops.push_back(s); } }
  A.trimOn = bol("trimOn", false); A.trimStart = num("trimStart", 0); A.trimEnd = num("trimEnd", 100); A.trimOff = num("trimOff", 0);
  A.trimMulti = str("trimMulti", "each") == "sequential" ? TrimMulti::Sequential : TrimMulti::Each;
  { const auto s = str("trimOrder", "topleft"); A.trimOrder = s == "size" ? TrimOrder::Size : s == "x" ? TrimOrder::X : s == "y" ? TrimOrder::Y : TrimOrder::TopLeft; }
  A.trimStartAngle = num("trimStartAngle", 0); A.trimCW = str("trimDir", "cw") == "cw";
  A.dashOn = bol("dashOn", false); A.dashLen = num("dashLen", 20); A.dashGap = num("dashGap", 12); A.dashOff = num("dashOff", 0); A.dashFit = bol("dashFit", true);
  { const auto s = str("cap", "butt"); A.cap = s == "round" ? Cap::Round : s == "square" ? Cap::Square : Cap::Butt; }
  A.capSquash = str("capSquash", "end") == "start" ? CapSquash::Start : CapSquash::End;
  A.htOn = bol("htOn", false); { const auto s = str("htShape", "circle"); A.htShape = s == "square" ? HtShape::Square : s == "triangle" ? HtShape::Triangle : HtShape::Circle; }
  A.htCell = num("htCell", 10); A.htAngle = num("htAngle", 45); A.htShapeRot = num("htShapeRot", 0);
  { const auto s = str("compMode", "behind"); A.compMode = s == "front" ? CompMode::Front : s == "inside" ? CompMode::Inside : CompMode::Behind; }
  A.borderOp = num("borderOp", 100); A.srcOp = num("srcOp", 100);

  // the preview's 'vector' source with tracking off: the buffer is the comp at resolution r
  const double r = num("res", 1), LW = 640, LH = 400;
  const Mat M = mMul(mT(num("posX", 480), num("posY", 300)), mMul(mR(num("rot", 0)), mMul(mS(num("scale", 100) / 100, num("scale", 100) / 100), mT(-LW / 2, -LH / 2))));
  Frame F; F.bw = w; F.bh = h;
  std::vector<float> alpha((size_t)w * h); for (size_t i = 0; i < alpha.size(); i++) alpha[i] = f32 ? a[i] : in[i * 4 + 3] / 255.0f;
  F.alpha = alpha.data(); const Mat B2C = mS(1 / r, 1 / r); F.W = B2C; F.B2L = mMul(mInv(M), B2C); F.Fg = B2C;
  F.cx = M[0] * LW / 2 + M[2] * LH / 2 + M[4]; F.cy = M[1] * LW / 2 + M[3] * LH / 2 + M[5];
  if (kv.count("aeFrame")) { // a frame captured from AE (src/host/fd_capture.h): its own buffer -> layer matrix, as the host sets it
    std::istringstream ws(kv["W"]); Mat Wm; for (int i = 0; i < 6; i++) ws >> Wm[i]; F.W = Wm; F.B2L = Wm; F.Fg = Wm; F.cx = num("cx", 0); F.cy = num("cy", 0); }

  // FD_CLI_K1OLD=1: the contours against the former K1 (links' direction from the samples' own gradient, before D-68):
  // whether they are the same, and how many links of each start at an edge point another link also starts at (a break)
  if (std::getenv("FD_CLI_K1OLD")) {
    const double T = fd::contourThreshold(A); const int PW = w + 2;
    auto trace = [&](bool old) { std::vector<ContourLink> L;
      for (int Y = 0; Y <= h; Y++) for (int X = 0; X <= w; X++) { long long la[2], lb[2]; float pa[4], pb[4]; int nl = fd_k1_cell(X, Y, alpha.data(), w, h, T, la, lb, pa, pb);
        if (old) for (int q = 0; q < nl; q++) { // the former rule: against the bilinear gradient of the samples at the link's middle
          const double tl = fd_k1_v(alpha.data(), w, h, X, Y), tr = fd_k1_v(alpha.data(), w, h, X + 1, Y), br = fd_k1_v(alpha.data(), w, h, X + 1, Y + 1), bl = fd_k1_v(alpha.data(), w, h, X, Y + 1);
          long long ia = la[q], ib = lb[q]; float ax = pa[2 * q], ay = pa[2 * q + 1], bx = pb[2 * q], by = pb[2 * q + 1];
          const double dx = (double)bx - ax, dy = (double)by - ay, u = ((double)ax + bx) / 2 - (X - 0.5), ww = ((double)ay + by) / 2 - (Y - 0.5);
          const double gu = (tr - tl) * (1 - ww) + (br - bl) * ww, gw = (bl - tl) * (1 - u) + (br - tr) * u;
          const double cr = dx * gw - dy * gu;
          if (cr == 0) { // (no direction: the case table's order, s0 -> s1)
            static const int C0[16] = { -1, 3, 0, 3, 1, -2, 0, 3, 3, 0, -2, 1, 3, 0, 3, -1 };
            const int c = (tl >= T ? 1 : 0) | (tr >= T ? 2 : 0) | (br >= T ? 4 : 0) | (bl >= T ? 8 : 0);
            if (C0[c] >= 0 && ib == fd_k1_eid(C0[c], X, Y, w + 2)) { std::swap(ia, ib); std::swap(ax, bx); std::swap(ay, by); } }
          else if (cr < 0) { std::swap(ia, ib); std::swap(ax, bx); std::swap(ay, by); }
          la[q] = ia; lb[q] = ib; pa[2 * q] = ax; pa[2 * q + 1] = ay; pb[2 * q] = bx; pb[2 * q + 1] = by; }
        for (int q = 0; q < nl; q++) L.push_back(ContourLink{ la[q], lb[q], pa[2 * q], pa[2 * q + 1], pb[2 * q], pb[2 * q + 1] }); }
      std::vector<int64_t> s; for (const auto& l : L) s.push_back(l.a); std::sort(s.begin(), s.end()); int dup = 0; for (size_t k = 1; k < s.size(); k++) if (s[k] == s[k - 1]) dup++;
      return std::make_pair(fd::linkContours(L), dup); };
    (void)PW; const auto o = trace(true), nw = trace(false); const fd::Loops cur = fd::extractContours(alpha.data(), w, h, T);
    bool same = o.first.size() == nw.first.size(); for (size_t k = 0; same && k < o.first.size(); k++) same = o.first[k] == nw.first[k];
    bool curOk = cur.size() == nw.first.size(); for (size_t k = 0; curOk && k < cur.size(); k++) curOk = cur[k] == nw.first[k];
    std::printf("K1 old/new: %s (old %zu loops, %d broken links; new %zu loops, %d broken links)%s\n", same ? "same" : "DIFFERENT", o.first.size(), o.second, nw.first.size(), nw.second,
                curOk ? "" : " - extractContours differs from the new trace!");
    return 0;
  }
  // FD_CLI_K1CHECK=1: the contours traced on the device (docs/12 step 6, kernel K1) against the CPU's, point by point
  if (std::getenv("FD_CLI_K1CHECK")) {
    const size_t n = (size_t)w * h; std::vector<float> world(n * 4, 0.0f); for (size_t i = 0; i < n; i++) world[4 * i + 3] = alpha[i];
    void* dsrc = fd::cuda::devUpload(world.data(), n * 16); if (!dsrc) { std::fprintf(stderr, "cuda alloc failed\n"); return 1; }
    const double T = fd::contourThreshold(A); fd::Loops g;
    const bool okg = fd::cuda::contoursFromWorld(dsrc, w, w, h, 0, 0, w, h, T, g); fd::cuda::devRelease(dsrc);
    if (!okg) { std::fprintf(stderr, "device contours failed: %s\n", fd::cuda::lastError()); return 1; }
    const fd::Loops c = fd::extractContours(alpha.data(), w, h, T); size_t pts = 0, bad = 0;
    if (g.size() != c.size()) bad++; else for (size_t k = 0; k < c.size(); k++) { if (g[k].size() != c[k].size() || std::memcmp(g[k].data(), c[k].data(), c[k].size() * sizeof(double))) bad++; pts += c[k].size() / 2; }
    std::printf("K1 check: %zu loops (device %zu), %zu points, %s\n", c.size(), g.size(), pts, bad ? "DIFFERENT" : "identical");
    return bad ? 2 : 0;
  }
  // FD_CLI_ENGINE=<FuchidoryEngine.dll>: draw through the engine DLL's C interface (as the AE host does) instead of linking
  if (const char* dll = std::getenv("FD_CLI_ENGINE")) {
    HMODULE m = LoadLibraryA(dll); if (!m) { std::fprintf(stderr, "cannot load %s\n", dll); return 1; }
    auto ver = (FdEngineApiVersionFn)GetProcAddress(m, "fdEngineApiVersion"); auto render = (FdRenderBorderCPUFn)GetProcAddress(m, "fdRenderBorderCPU");
    auto comp = (FdCompositeRowFn)GetProcAddress(m, "fdCompositeRow");
    if (!ver || ver() != FD_ENGINE_API_VERSION || !render || !comp) { std::fprintf(stderr, "engine interface mismatch\n"); return 1; }
    const FdParamsC pc = fdParamsToC(A); FdFrameC fc; std::memset(&fc, 0, sizeof(fc)); fc.bw = w; fc.bh = h; fc.alpha = alpha.data();
    for (int i = 0; i < 6; i++) { fc.W[i] = F.W[i]; fc.B2L[i] = F.B2L[i]; fc.Fg[i] = F.Fg[i]; } fc.cx = F.cx; fc.cy = F.cy;
    // FD_CLI_GPUWORLD=1: AE's GPU path - the input as a GPU world (float4 B, G, R, A, straight) through fdRenderGPU_CUDA
    if (std::getenv("FD_CLI_GPUWORLD")) {
      auto rgpu = (FdRenderGPU_CUDAFn)GetProcAddress(m, "fdRenderGPU_CUDA"); if (!rgpu) { std::fprintf(stderr, "no fdRenderGPU_CUDA\n"); return 1; }
      const size_t n = (size_t)w * h; std::vector<float> world(n * 4);
      for (size_t i = 0; i < n; i++) { world[4 * i] = in[4 * i + 2] / 255.0f; world[4 * i + 1] = in[4 * i + 1] / 255.0f; world[4 * i + 2] = in[4 * i] / 255.0f; world[4 * i + 3] = alpha[i]; }
      void* dsrc = fd::cuda::devUpload(world.data(), n * 16); std::vector<float> zero(n * 4, 0.0f); void* ddst = fd::cuda::devUpload(zero.data(), n * 16);
      if (!dsrc || !ddst) { std::fprintf(stderr, "cuda alloc failed\n"); return 1; }
      FdGpuWorlds gw; gw.src = dsrc; gw.srcPitchPx = w; gw.ix0 = 0; gw.iy0 = 0; gw.iw = w; gw.ih = h; gw.dst = ddst; gw.dstPitchPx = w; gw.ox0 = 0; gw.oy0 = 0; gw.ow = w; gw.oh = h; gw.wx0 = 0; gw.wy0 = 0; gw.stream = nullptr;
      gw.inLevels = (int)num("gpu_in_levels", 0); // D-69: as the host set it for the captured render (FD_CLI_INLEVELS overrides)
      if (const char* lv = std::getenv("FD_CLI_INLEVELS")) gw.inLevels = std::atoi(lv);
      FdStats st; std::memset(&st, 0, sizeof(st));
      { const auto tw = std::chrono::steady_clock::now();
        if (rgpu(&pc, &fc, &gw, &st)) { std::fprintf(stderr, "engine error: %s\n", st.error); return 1; } // warm-up (CUDA context, module, pools)
        if (std::getenv("FD_CLI_WARMUP")) std::printf("engine dll gpu warm-up: %.1f ms (engine %.1f ms)\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tw).count(), st.ms); }
      if (std::getenv("FD_CLI_ABORT_AT")) { FdFrameC fa = fc; fa.abort = testAbort; gAbortCalls = 0; const int rc = rgpu(&pc, &fa, &gw, &st);
        std::printf("engine dll gpu with a stop: rc %d (%s), asked %d times\n", rc, st.error, (int)gAbortCalls); const int rc2 = rgpu(&pc, &fc, &gw, &st);
        std::printf("and the next render: rc %d\n", rc2); return 0; }
      const int reps = std::getenv("FD_CLI_REPS") ? std::atoi(std::getenv("FD_CLI_REPS")) : 1; double best = 1e300;
      // FD_CLI_THREADS=n: n threads drawing at once (as AE's multi-frame rendering does), each into its own output world
      if (const int nt = std::getenv("FD_CLI_THREADS") ? std::atoi(std::getenv("FD_CLI_THREADS")) : 0; nt > 0) {
        std::vector<float> ref(n * 4); fd::cuda::devDownload(ref.data(), ddst, n * 16); // (the warm-up's output: every thread must give it bit for bit)
        std::vector<std::thread> th; std::vector<std::vector<double>> ms(nt); std::atomic<int> errs{ 0 }, wrong{ 0 };
        const auto t0 = std::chrono::steady_clock::now();
        for (int t = 0; t < nt; t++) th.emplace_back([&, t] { void* dd = fd::cuda::devUpload(zero.data(), n * 16); FdGpuWorlds g2 = gw; g2.dst = dd;
          for (int r = 0; r < std::max(1, reps); r++) { FdStats s2; std::memset(&s2, 0, sizeof(s2)); if (rgpu(&pc, &fc, &g2, &s2)) errs++; ms[t].push_back(s2.ms); }
          std::vector<float> mine(n * 4); fd::cuda::devDownload(mine.data(), dd, n * 16); if (std::memcmp(mine.data(), ref.data(), n * 16)) wrong++;
          fd::cuda::devRelease(dd); });
        for (auto& x : th) x.join();
        const double wall = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::vector<double> all; for (auto& v : ms) all.insert(all.end(), v.begin(), v.end()); std::sort(all.begin(), all.end());
        std::printf("engine dll gpu x%d threads: %zu renders in %.1f ms (%.1f ms each), per render min %.1f median %.1f max %.1f, errors %d, outputs differing %d\n", nt, all.size(), wall,
                    wall / all.size(), all.front(), all[all.size() / 2], all.back(), (int)errs, (int)wrong);
        return errs || wrong ? 1 : 0; }
      for (int r = 0; r < std::max(1, reps); r++) { if (rgpu(&pc, &fc, &gw, &st)) { std::fprintf(stderr, "engine error: %s\n", st.error); return 1; } best = std::min(best, st.ms); }
      fd::cuda::devDownload(world.data(), ddst, n * 16); fd::cuda::devRelease(dsrc); fd::cuda::devRelease(ddst);
      std::vector<unsigned char> outp(n * 4);
      for (size_t i = 0; i < n; i++) { const float c[4] = { world[4 * i + 2], world[4 * i + 1], world[4 * i], world[4 * i + 3] };
        for (int k = 0; k < 4; k++) { const float v = c[k] < 0 ? 0 : c[k] > 1 ? 1 : c[k]; outp[4 * i + k] = (unsigned char)std::nearbyint(v * 255); } }
      { FILE* f = std::fopen(argv[5], "wb"); std::fwrite(outp.data(), 1, outp.size(), f); std::fclose(f); }
      std::printf("engine dll gpu: total %.1f ms (best of %d), contours %d\n", best, std::max(1, reps), st.contours);
      return 0;
    }
    std::vector<float> SP((size_t)w * h * 3), SA((size_t)w * h); FdStats st; std::memset(&st, 0, sizeof(st));
    if (render(&pc, &fc, SP.data(), SA.data(), &st)) { std::fprintf(stderr, "engine error: %s\n", st.error); return 1; }
    // FD_CLI_THREADS=n: n threads drawing at once on the CPU path; every result must be the one above, bit for bit
    if (const int nt = std::getenv("FD_CLI_THREADS") ? std::atoi(std::getenv("FD_CLI_THREADS")) : 0; nt > 0) {
      const int reps = std::getenv("FD_CLI_REPS") ? std::atoi(std::getenv("FD_CLI_REPS")) : 1; std::atomic<int> errs{ 0 }, wrong{ 0 }; std::vector<std::thread> th;
      for (int t = 0; t < nt; t++) th.emplace_back([&] { std::vector<float> P2(SP.size()), A2(SA.size());
        for (int r = 0; r < std::max(1, reps); r++) { FdStats s2; std::memset(&s2, 0, sizeof(s2)); if (render(&pc, &fc, P2.data(), A2.data(), &s2)) errs++;
          else if (std::memcmp(P2.data(), SP.data(), SP.size() * 4) || std::memcmp(A2.data(), SA.data(), SA.size() * 4)) wrong++; } });
      for (auto& x : th) x.join();
      std::printf("engine dll cpu x%d threads: errors %d, outputs differing %d\n", nt, (int)errs, (int)wrong); return errs || wrong ? 1 : 0; }
    std::vector<float> src((size_t)w * h * 4), o((size_t)w * h * 4); for (size_t i = 0; i < src.size(); i++) src[i] = in[i] / 255.0f;
    comp(&pc, src.data(), SP.data(), SA.data(), w * h, o.data());
    std::vector<unsigned char> outp((size_t)w * h * 4);
    for (size_t i = 0; i < o.size(); i++) { const float v = o[i] < 0 ? 0 : o[i] > 1 ? 1 : o[i]; outp[i] = (unsigned char)std::nearbyint(v * 255); }
    { FILE* f = std::fopen(argv[5], "wb"); std::fwrite(outp.data(), 1, outp.size(), f); std::fclose(f); }
    std::printf("engine dll: total %.1f ms, contours %d\n", st.ms, st.contours);
    return 0;
  }

  fd::cuda::Accel* acc = std::getenv("FD_CLI_CUDA") ? fd::cuda::newAccel() : nullptr;
  if (acc) { Border warm; renderBorder(A, F, warm, fd::cuda::asEngineAccel(acc)); fd::Prof::get().t.clear(); } // CUDA context creation is not part of a render (AE has it)
  if (std::getenv("FD_CLI_ABORT_AT")) { gAbortCalls = 0; F.abort = testAbort; }
  Border B; renderBorder(A, F, B, acc ? fd::cuda::asEngineAccel(acc) : nullptr);
  if (B.aborted) { std::printf("render stopped (asked %d times)\n", (int)gAbortCalls); return 4; }
  if (acc) { std::printf("cuda accel%s %s\n", fd::cuda::lastError()[0] ? " error:" : "", fd::cuda::lastError()); fd::cuda::deleteAccel(acc); }
  std::vector<unsigned char> outp((size_t)w * h * 4);
  for (size_t i = 0; i < (size_t)w * h; i++) {
    const float src[4] = { in[i * 4] / 255.0f, in[i * 4 + 1] / 255.0f, in[i * 4 + 2] / 255.0f, in[i * 4 + 3] / 255.0f }; float o[4];
    compositePixel(A, src, &B.SP[i * 3], B.SA[i], o);
    for (int c = 0; c < 4; c++) { const float v = o[c] < 0 ? 0 : o[c] > 1 ? 1 : o[c]; outp[i * 4 + c] = (unsigned char)std::nearbyint(v * 255); } // as Uint8ClampedArray (round half to even)
  }
  { FILE* f = std::fopen(argv[5], "wb"); std::fwrite(outp.data(), 1, outp.size(), f); std::fclose(f); }
  double tot = 0; for (const auto& t : B.times) { std::printf("%s %.1f ms\n", t.name.c_str(), t.ms); tot += t.ms; }
  std::printf("total %.1f ms, contours %d\n", tot, B.contours);
  if (fd::Prof::get().on) for (const auto& e : fd::Prof::get().t) std::printf("  prof %-18s %8.1f ms (%ld)\n", e.first.c_str(), e.second.first, e.second.second);
  return 0;
}

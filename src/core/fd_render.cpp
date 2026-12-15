// Fuchidory - border render, CPU reference. One-to-one port of the browser preview's render() (pixel stage included).
#include "fd_render.h"
#include "fd_geom.h"
#include "fd_color.h"
#include "fd_raster.h"
#include "fd_parallel.h"
#include "fd_prof.h"
#include "../kernels/fd_k_island.h"
#include "../kernels/fd_k_prep.h"
#include "../kernels/fd_k_path.h"
#include "../kernels/fd_k_halftone.h"
#include "../kernels/fd_k_outline.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <limits>
#include <atomic>
#include <thread>
#include <cstdio>
#include <cstring>
#include <cstdlib>

namespace fd {

static const double PI = 3.14159265358979323846;
static const double INF = std::numeric_limits<double>::infinity();
static inline double jsRound(double x) { return std::floor(x + 0.5); }
// D-66: a contour point whose part of the border covers a pixel: path position, its rate of change per work unit, the
// pixel's signed distance from it (away from the filled side) and how much of the pixel its band covers

double contourThreshold(const Params& A) { return clampd(A.thresh / 100, 0.004, 0.996); }

double reachOut(const Params& A) {
  const double size = std::max(0.0, A.width), h = size / 2; double Dn, Df;
  if (A.position == Position::Outside) { Dn = A.distance; Df = A.distance + size; }
  else if (A.position == Position::Inside) { Dn = -A.distance; Df = -A.distance - size; }
  else { Dn = A.distance - h; Df = A.distance + h; }
  const bool polyOn = A.polyOn && size > 0; const double polySlack = polyOn ? A.polySimplify + A.polyRough * 1.5 + 2 : 0;
  const double joinK = A.join == Join::Miter ? std::max(2.0, A.miter) : A.join == Join::Bevel ? 1.5 : 1;
  return std::max({ 0.0, Dn, Df }) * joinK + polySlack + (A.htOn ? A.htCell : 0) + 3;
}

// radial gradient range: nearest and farthest distance from (cx, cy) to the border, in the frame G
static void radialRange(const std::vector<Loops>& outerL, const std::vector<Loops>& innerL, const Mat& G, double cx, double cy, double& r0, double& r1) {
  double rmax = 0, rmin = INF; bool inside = false;
  auto sd = [&](double ax, double ay, double bx, double by) { const double dx = bx - ax, dy = by - ay, L2 = dx * dx + dy * dy; double t = L2 > 0 ? ((cx - ax) * dx + (cy - ay) * dy) / L2 : 0; t = clampd(t, 0, 1); return hyp(ax + dx * t - cx, ay + dy * t - cy); };
  for (size_t k = 0; k < outerL.size(); k++) {
    Loops outer, inner; for (const auto& l : outerL[k]) outer.push_back(mapPts(l, G)); for (const auto& l : innerL[k]) inner.push_back(mapPts(l, G));
    for (const auto& l : outer) for (size_t i = 0; i < l.size(); i += 2) rmax = std::max(rmax, hyp(l[i] - cx, l[i + 1] - cy));
    if (windingAt(cx, cy, outer) != 0 && !(!inner.empty() && windingAt(cx, cy, inner) != 0)) inside = true;
    Loops all = outer; all.insert(all.end(), inner.begin(), inner.end());
    for (const auto& l : all) { const size_t m = l.size() / 2; for (size_t i = 0; i < m; i++) { const size_t j = (i + 1) % m; rmin = std::min(rmin, sd(l[2 * i], l[2 * i + 1], l[2 * j], l[2 * j + 1])); } }
  }
  if (inside || !std::isfinite(rmin)) rmin = 0;
  r0 = rmin; r1 = std::max(rmax, rmin + 1e-6);
}

// A-10 halftone
// radius table (thread-safe one-time initialisation: AE renders frames in parallel)
static const float* htR() {
  static const std::vector<float> T = [] {
    std::vector<float> t(1025);
    auto cov = [](double r) { return r <= 0.5 ? PI * r * r : r >= std::sqrt(0.5) ? 1.0 : PI * r * r - 4 * (r * r * std::acos(0.5 / r) - 0.5 * std::sqrt(r * r - 0.25)); };
    double r = 0; for (int i = 0; i <= 1024; i++) { const double a = i / 1024.0; while (r < std::sqrt(0.5) && cov(r) < a) r += 1e-4; t[i] = (float)std::min(r, std::sqrt(0.5)); }
    return t; }();
  return T.data();
}
static double boxSd(double dx, double dy) { const double ox = std::max(dx, 0.0), oy = std::max(dy, 0.0); return hyp(ox, oy) + std::min(std::max(dx, dy), 0.0); }
static double triSd(double px, double py, double r) { const double k = std::sqrt(3.0); px = std::fabs(px) - r; py = py + r / k;
  if (px + k * py > 0) { const double nx = (px - k * py) / 2, ny = (-k * px - py) / 2; px = nx; py = ny; } px -= clampd(px, -2 * r, 0); return -hyp(px, py) * (py > 0 ? 1 : py < 0 ? -1 : 0); }
// the halftone's parameters for a border whose drawn pixels lie in [minx, maxx] x [miny, maxy] (K12)
static FdK12Pd halftoneParams(const Params& A, const Mat& Fh, int bw, int bh, int minx, int miny, int maxx, int maxy) {
  FdK12Pd P; std::memset(&P, 0, sizeof(P)); const double c = A.htCell;
  const Mat G = mMul(mInv(mR(A.htAngle)), Fh), Gi = mInv(G); const double kpx = mDet(G);
  const double sr = A.htShapeRot * PI / 180, cs = std::cos(sr), sn = std::sin(sr);
  double cgx[4], cgy[4]; const double cx4[4] = { (double)minx, maxx + 1.0, (double)minx, maxx + 1.0 }, cy4[4] = { (double)miny, (double)miny, maxy + 1.0, maxy + 1.0 };
  for (int k = 0; k < 4; k++) { cgx[k] = G[0] * cx4[k] + G[2] * cy4[k] + G[4]; cgy[k] = G[1] * cx4[k] + G[3] * cy4[k] + G[5]; }
  const int ci0 = (int)std::floor(*std::min_element(cgx, cgx + 4) / c) - 1, cj0 = (int)std::floor(*std::min_element(cgy, cgy + 4) / c) - 1;
  const int ci1 = (int)std::floor(*std::max_element(cgx, cgx + 4) / c) + 1, cj1 = (int)std::floor(*std::max_element(cgy, cgy + 4) / c) + 1;
  const double ext = c * 0.9 / std::max(1e-3, kpx) + 2;
  P.c = c; P.g0 = G[0]; P.g1 = G[1]; P.g2 = G[2]; P.g3 = G[3]; P.g4 = G[4]; P.g5 = G[5]; P.gi0 = Gi[0]; P.gi1 = Gi[1]; P.gi2 = Gi[2]; P.gi3 = Gi[3]; P.gi4 = Gi[4]; P.gi5 = Gi[5];
  P.kpx = kpx; P.cs = cs; P.sn = sn; P.ext = ext; P.reach = std::sqrt(G[0] * G[0] + G[1] * G[1] + G[2] * G[2] + G[3] * G[3]) * (ext + 1.5) * 1.5;
  P.bw = bw; P.bh = bh; P.ci0 = ci0; P.cj0 = cj0; P.ni = ci1 - ci0 + 1; P.nj = cj1 - cj0 + 1; P.shape = (int)A.htShape; P.aa = A.aa ? 1 : 0;
  return P;
}
// kernel K12 (src/kernels/fd_k_halftone.h)
static void halftone(float* SP, float* SA, const std::vector<float>& NC, int bw, int bh, const Mat& Fh, const Params& A) {
  const float* HT_R = htR();
  int minx = bw, miny = bh, maxx = -1, maxy = -1;
  for (int y = 0; y < bh; y++) for (int x = 0; x < bw; x++) if (SA[(size_t)y * bw + x] > 0.002) { minx = std::min(minx, x); maxx = std::max(maxx, x); miny = std::min(miny, y); maxy = std::max(maxy, y); }
  if (maxx < 0) { std::fill(SA, SA + (size_t)bw * bh, 0.0f); std::fill(SP, SP + (size_t)bw * bh * 3, 0.0f); return; }
  FdK12P P; const FdK12Pd Pd = halftoneParams(A, Fh, bw, bh, minx, miny, maxx, maxy); FD_PARAMS_COPY(FD_K12_FIELDS, P, Pd);
  const int nc = P.ni * P.nj; std::vector<double> cell((size_t)nc * FD_K12_CELL);
  parallelRows((nc + 63) / 64, [&](int blk) { for (int ci = blk * 64; ci < std::min(nc, blk * 64 + 64); ci++) fd_k12_cell(ci, &P, SP, SA, NC.data(), HT_R, cell.data()); });
  parallelRows(bh, [&](int y) { for (int x = 0; x < bw; x++) fd_k12_px(x, y, &P, cell.data(), NC.data(), SP, SA); });
}

namespace {
struct Island { Loops S, C, N, F, nearL, blurL, outer, inner; std::vector<int> tables; std::vector<PathTable> FT; };
}

void renderBorder(const Params& A, const Frame& Fr, Border& out, Accel* accel) {
  using clk = std::chrono::steady_clock; auto t0 = clk::now();
  auto tick = [&](const char* k) { const auto t = clk::now(); out.times.push_back({ k, std::chrono::duration<double, std::milli>(t - t0).count() }); t0 = t; };
  const int bw = Fr.bw, bh = Fr.bh; const size_t npx = (size_t)bw * bh;
  out.bw = bw; out.bh = bh; out.times.clear();
  // the result: on the accelerator's border buffer when there is one (docs/12), and/or on the host (the caller's buffers,
  // or out.SP / out.SA)
  out.onDevice = false;
  bool devBorder = accel && accel->borderBegin(bw, bh);
  float *SP = nullptr, *SA = nullptr;
  auto hostBuffers = [&] { if (SP) return; ProfScope pz("border.alloc");
    if (out.extSP && out.extSA) { out.SP.clear(); out.SA.clear(); SP = out.extSP; SA = out.extSA; } else { out.SP.resize(npx * 3); out.SA.resize(npx); SP = out.SP.data(); SA = out.SA.data(); }
    parallelRows(bh, [&](int y) { std::fill(SP + (size_t)y * bw * 3, SP + (size_t)(y + 1) * bw * 3, 0.0f); std::fill(SA + (size_t)y * bw, SA + (size_t)(y + 1) * bw, 0.0f); }); }; // cleared in parallel (a 4K buffer is over 100 MB)
  if (!(devBorder && out.keepOnDevice)) hostBuffers();
  std::vector<float> NC; // A-10: how much of each pixel the border's near edge covers (the halftone's dots go only there)
  // the device failed: the border (and the halftone's coverage) to the host, and the host from here on
  auto toHost = [&] { hostBuffers(); if (!accel->borderDownload(SP, SA)) std::fill(SA, SA + npx, 0.0f); if (!NC.empty()) accel->ncDownload(NC.data()); devBorder = false; };
  const double size = std::max(0.0, A.width), h = size / 2; double Dn, Df;
  if (A.position == Position::Outside) { Dn = A.distance; Df = A.distance + size; }
  else if (A.position == Position::Inside) { Dn = -A.distance; Df = -A.distance - size; }
  else { Dn = A.distance - h; Df = A.distance + h; }
  const double Dc = (Dn + Df) / 2; const bool farOuter = Df >= Dn;
  const bool polyOn = A.polyOn && size > 0;
  const Mat W = Fr.W, Wi = mInv(W), w2l = mMul(Fr.B2L, Wi), l2w = mInv(w2l), Fg = Fr.Fg;
  const double aaW = mDet(W); const Join join = A.join; const double ml = A.miter;

  // A-2 contour
  // the host may no longer want this render (AE: newer parameters while dragging): asked between stages, at every island
  // and every contour; a stopped render leaves out.aborted set and its buffers incomplete
  auto stop = [&] { if (!out.aborted && Fr.abort && Fr.abort(Fr.abortCtx)) out.aborted = true; return out.aborted; };
  Loops rawOwn; const Loops& raw = Fr.contours ? *Fr.contours : (rawOwn = extractContours(Fr.alpha, bw, bh, contourThreshold(A)));
  if (stop()) return;
  tick("detect");
  Loops S;
  for (const auto& l : raw) { Loop q = rdpClosed(mapPts(l, W), 0.1 * aaW); if (std::fabs(area(q)) > 0.25 * aaW * aaW) S.push_back(std::move(q)); }
  if (A.smooth > 0) for (auto& l : S) l = smoothClosed(l, A.smooth);
  if (join != Join::Round || polyOn) for (auto& l : S) l = sharpenCorners(l, 2 * aaW, 20);
  S.erase(std::remove_if(S.begin(), S.end(), [](const Loop& l) { return l.size() < 6; }), S.end());
  out.contours = (int)S.size();
  tick("shape");

  // islands (outer loop + its holes)
  std::vector<double> areas; for (const auto& l : S) areas.push_back(area(l));
  int big = 0; for (size_t i = 0; i < areas.size(); i++) if (std::fabs(areas[i]) > std::fabs(areas[big])) big = (int)i;
  const double outerSign = S.empty() ? 1 : (areas[big] > 0 ? 1 : areas[big] < 0 ? -1 : 0);
  std::vector<int> outers, holes; for (size_t i = 0; i < S.size(); i++) { const double sg = areas[i] > 0 ? 1 : areas[i] < 0 ? -1 : 0; (sg == outerSign ? outers : holes).push_back((int)i); }
  std::vector<int> groupOf(S.size(), -1); for (size_t g = 0; g < outers.size(); g++) groupOf[outers[g]] = (int)g;
  for (int hi : holes) { int best = -1; double ba = INF; for (int oi : outers) { if (std::fabs(areas[oi]) < ba && windingAt(S[hi][0], S[hi][1], S[oi]) != 0) { ba = std::fabs(areas[oi]); best = oi; } } if (best >= 0) groupOf[hi] = groupOf[best]; }
  std::vector<Loops> groups;
  if (A.overlap == Overlap::Merge) { if (!S.empty()) groups.push_back(S); }
  else { std::vector<Loops> gs(outers.size()); for (size_t i = 0; i < S.size(); i++) if (groupOf[i] >= 0) gs[groupOf[i]].push_back(S[i]);
    std::vector<int> ord(outers.size()); for (size_t i = 0; i < ord.size(); i++) ord[i] = (int)i;
    std::stable_sort(ord.begin(), ord.end(), [&](int a, int b) { return std::fabs(areas[outers[a]]) > std::fabs(areas[outers[b]]); });
    for (int i : ord) groups.push_back(gs[i]); }

  // A-4 / A-5 edges per island
  const bool isGrad = A.fill == Fill::Gradient, trimming = A.trimOn || A.dashOn;
  const bool needPath = trimming || (isGrad && A.gshape == GShape::Along);
  const double B = clampd(A.blur, 0, 200) / 100 * size; const bool useBlur = B / aaW > 1.5;
  std::vector<Island> islands, all;
  if (size > 0) for (const auto& gl : groups) {
    Island I; I.S = gl;
    I.C = polyOn ? polygonize(gl, A, w2l, l2w, A.frame, farOuter, 1.5 * mDet(w2l) * aaW, 0.5 * size * mDet(w2l), std::fabs(Df) * mDet(w2l)) : gl;
    all.push_back(std::move(I)); }
  // each island's edges (N, F), the near edge half a pixel out (nearL: its mask) and the blur's edge (blurL), all at once:
  // none depends on another
  parallelItems((int)all.size() * 4, [&](int k) { Island& I = all[k / 4];
    if (k % 4 == 0) I.F = offsetLoops(I.C, Df, join, ml);
    else if (k % 4 == 1) I.nearL = offsetLoops(I.S, Dn + (farOuter ? -0.5 : 0.5) * aaW, join, ml);
    else if (k % 4 == 2) I.N = offsetLoops(I.S, Dn, join, ml);
    else if (useBlur) I.blurL = offsetLoops(I.C, Df + (farOuter ? -1 : 1) * B / 2, join, ml); });
  for (auto& I : all) {
    I.outer = farOuter ? I.F : I.N; I.inner = farOuter ? I.N : I.F;
    if (I.outer.empty()) continue;
    islands.push_back(std::move(I));
  }
  tick("edges");

  // A-7 path tables (per loop of C), start point / direction / order in layer space
  std::vector<PathTable> tablesAll; // all loops; islands refer to them by index
  if (needPath) for (auto& I : islands) {
    for (size_t ci = 0; ci < I.C.size(); ci++) {
      Loop pts = I.C[ci], pL = mapPts(pts, w2l);
      if (A.trimCW != (area(pL) > 0)) { pts = revPts(pts); pL = revPts(pL); }
      const RingPos s0 = startOnRing(pL, A.trimStartAngle); pts = rotateLoop(pts, s0.i, s0.u); pL = rotateLoop(pL, s0.i, s0.u);
      if (pts.size() < 6) continue;
      const int n = (int)(pts.size() / 2); int k = 0; double best = -1; for (int i = 0; i < n; i++) { const int j = (i + 1) % n; const double l = hyp(pts[2 * j] - pts[2 * i], pts[2 * j + 1] - pts[2 * i + 1]); if (l > best) { best = l; k = i; } }
      const int j = (k + 1) % n; const double mx = (pts[2 * k] + pts[2 * j]) / 2, my = (pts[2 * k + 1] + pts[2 * j + 1]) / 2, ux = (pts[2 * j] - pts[2 * k]) / best, uy = (pts[2 * j + 1] - pts[2 * k + 1]) / best;
      const double e = std::min(0.25, best * 0.25);
      const bool filledLeft = windingAt(mx - uy * e, my + ux * e, I.C) != 0;
      // D-60: the table (arc length along the border's centreline) is built on a simplified copy of the contour (RDP 0.5px).
      // Traced contours zigzag by a fraction of a pixel; offset by the border's centreline distance, every outward step
      // of a zigzag adds a whole arc while the inward step only trims a little, so the length grows and positions go
      // backwards (a dash ran into its neighbour). The border's own edges still come from the contour itself.
      // D-65: where the border is wider than a hole (or a narrow inlet), its centreline shrinks towards nothing and the positions
      // along it become noise; the table is then built nearer the contour, where its length is a quarter of the contour's
      const Loop tp = polyOn ? pts : rdpClosed(pts, 0.5 * aaW);
      PathTable T = buildPathTable(tp, Dc, filledLeft);
      { const double Lmin = 0.25 * buildPathTable(tp, 0, filledLeft).L;
        if (T.L < Lmin) { double lo = 0, hi = Dc; for (int it = 0; it < 40; it++) { const double mid = (lo + hi) / 2; if (buildPathTable(tp, mid, filledLeft).L >= Lmin) lo = mid; else hi = mid; }
          T = buildPathTable(tp, lo, filledLeft); } }
      T.raw = pts;
      T.srcIdx = (int)ci; T.sigma = filledLeft == (area(pts) > 0) ? 1 : -1;
      centroidOf(pL, T.cx, T.cy); T.areaL = std::fabs(area(pL));
      I.tables.push_back((int)tablesAll.size()); tablesAll.push_back(std::move(T));
    }
  }
  auto orderKey = [&](const PathTable& c) { switch (A.trimOrder) { case TrimOrder::TopLeft: return c.cx + c.cy; case TrimOrder::Size: return -c.areaL; case TrimOrder::X: return c.cx; default: return c.cy; } };
  struct Unit { std::vector<int> loops; double L; };
  std::vector<Unit> units;
  if (A.trimMulti == TrimMulti::Sequential && !tablesAll.empty()) {
    std::vector<int> ord(tablesAll.size()); for (size_t i = 0; i < ord.size(); i++) ord[i] = (int)i;
    std::stable_sort(ord.begin(), ord.end(), [&](int a, int b) { return orderKey(tablesAll[a]) < orderKey(tablesAll[b]); });
    double base = 0; for (int c : ord) { tablesAll[c].base = base; base += tablesAll[c].L; }
    units.push_back({ ord, base });
  } else for (size_t i = 0; i < tablesAll.size(); i++) { tablesAll[i].base = 0; units.push_back({ { (int)i }, tablesAll[i].L }); }
  for (auto& u : units) {
    for (int ci : u.loops) { auto& c = tablesAll[ci]; c.unitL = u.L; c.hasVis = false; c.vis.clear(); c.win0 = 0; c.winLen = 1; }
    if (u.L <= 0) { // D-64: a centreline of no length (a hole smaller than the border), as the limit of a very short one:
      // whole when nothing is cut; with dashes, whole if the dash ends have caps (they reach out by half the size), else
      // hidden; trimmed (caps stay inside the piece) or an empty trim window: hidden
      const double tw = std::fabs(A.trimEnd - A.trimStart);
      const bool trimCut = A.trimOn && tw < 100 - 1e-4, windowEmpty = A.trimOn && tw < 1e-4;
      const bool show = !(A.dashOn || trimCut) || (A.dashOn && A.cap != Cap::Butt && !windowEmpty);
      if (!show) for (int ci : u.loops) { tablesAll[ci].hasVis = true; tablesAll[ci].vis.clear(); }
      continue; }
    std::vector<std::pair<double, double>> vis = { { 0, u.L } }; double win0 = 0, winLen = 1;
    if (A.trimOn) { const double a0 = std::min(A.trimStart, A.trimEnd) / 100, a1 = std::max(A.trimStart, A.trimEnd) / 100; const double off = std::fmod(std::fmod(A.trimOff / 360, 1.0) + 1, 1.0);
      win0 = a0 + off; winLen = std::max(1e-6, a1 - a0);
      if (a1 - a0 < 1 - 1e-6) { const double x0 = a0 + off, x1 = a1 + off;
        if (x1 - x0 <= 0) vis.clear(); else if (x0 >= 1) vis = { { (x0 - 1) * u.L, (x1 - 1) * u.L } }; else if (x1 > 1) vis = { { x0 * u.L, u.L }, { 0, (x1 - 1) * u.L } }; else vis = { { x0 * u.L, x1 * u.L } }; } }
    for (int ci : u.loops) { auto& c = tablesAll[ci]; c.win0 = win0; c.winLen = winLen;
      auto cov = [&](double x) { for (const auto& p : vis) if (p.first <= x && x <= p.second) return true; return false; }; const double e = std::min(1e-3 * c.L, 0.5);
      c.seamOK = cov(c.base + e) && cov(c.base + c.L - e); }
    if (!trimming) continue;
    if (!A.dashOn && vis.size() == 1 && vis[0].second - vis[0].first >= u.L - 1e-6) continue;
    for (int ci : u.loops) {
      auto& c = tablesAll[ci];
      std::vector<std::pair<double, double>> cv; for (const auto& g : vis) { const double l0 = std::max(g.first - c.base, 0.0), l1 = std::min(g.second - c.base, c.L); if (l1 - l0 > 1e-4) cv.push_back({ l0, l1 }); }
      struct Iv { double l0, l1; bool d0, d1; }; std::vector<Iv> intervals;
      for (const auto& p : cv) intervals.push_back({ p.first, p.second, false, false });
      if (A.dashOn) {
        double a = std::max(0.1, A.dashLen), g = std::max(0.0, A.dashGap);
        if (A.dashFit) { const double nn = std::max(1.0, jsRound(c.L / (a + g))); const double k = c.L / (nn * (a + g)); a *= k; g *= k; }
        const double per = a + g; intervals.clear();
        for (const auto& p : cv) { const double v0 = p.first, v1 = p.second; const long k0 = (long)std::floor((v0 - A.dashOff) / per) - 1;
          for (long k = k0; ; k++) { const double d0 = A.dashOff + k * per; if (d0 > v1) break; const double lo = std::max(d0, v0), hi = std::min(d0 + a, v1); if (hi - lo > 1e-4) intervals.push_back({ lo, hi, d0 >= v0, d0 + a <= v1 }); } }
      }
      std::vector<Piece> v; for (const auto& iv : intervals) { Piece P; P.l0 = iv.l0; P.l1 = iv.l1; P.d0 = iv.d0; P.d1 = iv.d1; v.push_back(P); }
      std::stable_sort(v.begin(), v.end(), [](const Piece& a, const Piece& b) { return a.l0 < b.l0; });
      if (!v.empty() && v.front().l0 <= 1e-6 && v.back().l1 >= c.L - 1e-6) {
        if (v.size() == 1) { c.hasVis = false; continue; }
        const Piece first = v.front(); v.erase(v.begin()); v.back().l1 = c.L + first.l1; v.back().d1 = first.d1;
        // D-70: the joined piece goes round the whole loop (dashes with no gap round a loop shorter than a dash): the whole
        // loop, as when one piece covers it, not a piece whose two ends meet each other with a seam
        if (v.size() == 1 && v[0].l1 - v[0].l0 >= c.L - 1e-6) { c.hasVis = false; continue; }
      }
      const bool capped = A.cap != Cap::Butt;
      // D-66: the gap to the neighbouring piece on each side; a trimmed end's cap is no deeper than half of it, so that the
      // caps flatten as the gap closes and the border joins without a jump
      const size_t nv = v.size(); std::vector<double> gPrev(nv), gNext(nv);
      for (size_t i = 0; i < nv; i++) { const Piece& a = v[i]; const Piece& pv = v[(i + nv - 1) % nv]; const Piece& nx = v[(i + 1) % nv];
        gPrev[i] = std::max(0.0, nv == 1 ? c.L - (a.l1 - a.l0) : a.l0 - pv.l1 + (i == 0 ? c.L : 0));
        gNext[i] = std::max(0.0, nv == 1 ? c.L - (a.l1 - a.l0) : nx.l0 - a.l1 + (i + 1 == nv ? c.L : 0)); }
      const double rNearT = std::fabs(c.Dc - Dn), rFarT = std::fabs(Df - c.Dc), rT = std::max(rNearT, rFarT);
      for (size_t pi = 0; pi < nv; pi++) { Piece& iv = v[pi];
        double hS = h, hE = h;
        if (capped) { if (!iv.d0) hS = std::min(h, gPrev[pi] / 2); if (!iv.d1) hE = std::min(h, gNext[pi] / 2); }
        if (capped) { if (iv.d0) iv.l0 -= h; if (iv.d1) iv.l1 += h; }
        const double len = iv.l1 - iv.l0;
        double s0 = iv.l0, s1 = iv.l1, aS = h, aE = h, cF = h; bool isShort = false;
        if (capped) {
          if (hS >= h && hE >= h) { if (len >= 2 * h) { s0 = iv.l0 + h; s1 = iv.l1 - h; } else { s0 = s1 = (iv.l0 + iv.l1) / 2; aS = aE = len / 2; cF = std::max(0.0, len - h); isShort = true; } }
          else if (len >= hS + hE) { s0 = iv.l0 + hS; s1 = iv.l1 - hE; aS = hS; aE = hE; }
          else { s0 = s1 = iv.l0 + len * hS / std::max(1e-12, hS + hE); aS = s0 - iv.l0; aE = iv.l1 - s1; }
        }
        // the ends on the centreline
        double x0, y0, x1, y1, t0x, t0y, t1x, t1y;
        auto tableEnd = [&](double sv, double& x, double& y, double& tx, double& ty) { tablePoint(c, sv, x, y); double xa, ya, xb, yb; tablePoint(c, sv - 0.5, xa, ya); tablePoint(c, sv + 0.5, xb, yb);
          tx = xb - xa; ty = yb - ya; const double nn = hyp(tx, ty); if (nn > 0) { tx /= nn; ty /= nn; } else { tx = 1; ty = 0; } };
        tableEnd(s0, x0, y0, t0x, t0y); tableEnd(s1, x1, y1, t1x, t1y);
        iv.P = { x0, y0, x1, y1 };
        iv.t0[0] = t0x; iv.t0[1] = t0y; iv.t1[0] = t1x; iv.t1[1] = t1y; iv.r = rT; iv.s0 = s0; iv.s1 = s1; iv.aS = aS; iv.aE = aE; iv.cF = cF;
        iv.zero = s1 - s0 <= 1e-3; iv.isShort = isShort;
        iv.bb[0] = std::min(x0, x1) - rT - 2 * aaW; iv.bb[1] = std::min(y0, y1) - rT - 2 * aaW; iv.bb[2] = std::max(x0, x1) + rT + 2 * aaW; iv.bb[3] = std::max(y0, y1) + rT + 2 * aaW;
      }
      if (std::getenv("FD_DEBUG_PIECES")) { std::fprintf(stderr, "contour L=%.2f n=%d pieces=%d\n", c.L, c.n, (int)v.size());
        if (std::getenv("FD_DEBUG_TP")) { const double a0 = std::atof(std::getenv("FD_DEBUG_TP")); for (double s = a0; s < a0 + 20; s += 0.5) { double x, y; tablePoint(c, s, x, y);
          int lo = 0, hi = c.n - 1; while (lo < hi) { const int m = (lo + hi + 1) >> 1; if (c.Sarc[m] <= s) lo = m; else hi = m - 1; }
          std::fprintf(stderr, "  tp s=%.1f (%.2f,%.2f) i=%d Sarc=%.2f Sseg=%.2f arc=%.3f c=%.2f sh=%.2f len=%.2f\n", s, x, y, lo, c.Sarc[lo], c.Sseg[lo], c.arc[lo], c.c[lo], c.sh[lo], c.len[lo]); } }
        for (int i = 0; i < c.n; i++) if (std::fabs(c.theta[i]) > 0.4 || c.sh[i] > 2) std::fprintf(stderr, "  vtx %d (%.2f,%.2f) theta=%.3f conv=%d sh=%.2f len=%.2f lenPrev=%.2f Sseg=%.2f\n", i, c.pts[2 * i], c.pts[2 * i + 1], c.theta[i], (int)c.conv[i], c.sh[i], c.len[i], c.len[(i - 1 + c.n) % c.n], c.Sseg[i]);
        for (const auto& iv : v) std::fprintf(stderr, "  l0=%.2f l1=%.2f d0=%d d1=%d m=%d zero=%d P0=(%.1f,%.1f) P1=(%.1f,%.1f) s0=%.2f s1=%.2f\n", iv.l0, iv.l1, (int)iv.d0, (int)iv.d1, (int)(iv.P.size() / 2), (int)iv.zero,
          iv.P[0], iv.P[1], iv.P[iv.P.size() - 2], iv.P[iv.P.size() - 1], iv.s0, iv.s1); }
      c.vis = std::move(v); c.hasVis = true;
    }
  }
  // A-8 colour frames (D-59)
  const bool outlineMode = isGrad && A.gshape == GShape::Along && A.alongBase == AlongBase::Outline && !trimming;
  auto fitLoops = [&](double L, double Lmax) { return !A.alongFit || A.loops < 1 ? A.loops : std::max(1.0, jsRound(A.loops * L / std::max(1e-6, Lmax))); };
  if (!tablesAll.empty()) {
    double Lmax = 0; for (const auto& c : tablesAll) Lmax = std::max(Lmax, c.L);
    for (auto& c : tablesAll) { c.cb = c.base; c.cu = c.unitL; c.cl = A.loops; }
    if (A.alongBase == AlongBase::Parts || A.alongBase == AlongBase::Outline) for (auto& c : tablesAll) { c.cb = 0; c.cu = c.L; c.cl = fitLoops(c.L, Lmax); }
    else if (A.alongBase == AlongBase::Path) {
      std::vector<int> ord(tablesAll.size()); for (size_t i = 0; i < ord.size(); i++) ord[i] = (int)i;
      std::stable_sort(ord.begin(), ord.end(), [&](int a, int b) { return orderKey(tablesAll[a]) < orderKey(tablesAll[b]); });
      double b0 = 0; for (int c : ord) { tablesAll[c].cb = b0; b0 += tablesAll[c].L; } for (int c : ord) tablesAll[c].cu = b0; }
  }
  if (outlineMode) {
    double Lmax = 0; std::vector<PathTable*> FTall;
    for (auto& I : islands) {
      for (const auto& f0 : I.F) { Loop pts = f0, pL = mapPts(f0, w2l); if (pts.size() < 6) continue;
        if (A.trimCW != (area(pL) > 0)) { pts = revPts(pts); pL = revPts(pL); }
        const RingPos st = startOnRing(pL, A.trimStartAngle); pts = rotateLoop(pts, st.i, st.u);
        PathTable T = buildPathTable(pts, 0, true); if (T.L <= 1e-6) continue; T.cb = 0; T.cu = T.L; T.seamOK = true; I.FT.push_back(std::move(T)); }
    }
    for (auto& I : islands) for (auto& T : I.FT) { FTall.push_back(&T); Lmax = std::max(Lmax, T.L); }
    if (FTall.empty()) Lmax = 1; for (auto* T : FTall) T->cl = fitLoops(T->L, Lmax);
  }
  tick("path");

  // ===== pixel stage (A-5 .. A-9) =====
  if (A.htOn) { NC.assign(npx, farOuter ? 1.0f : 0.0f); if (devBorder && !accel->ncBegin(farOuter ? 1.0f : 0.0f)) toHost(); }
  std::vector<float> lut; if (isGrad) lut = buildLUT(A.stops, A.interp, 2048);
  const double ang = A.linAngle * PI / 180, ldx = std::cos(ang), ldy = std::sin(ang);
  const double lcx = Fr.cx + A.linCx, lcy = Fr.cy + A.linCy;
  const bool gAlong = isGrad && A.gshape == GShape::Along;
  const double rcx = Fr.cx + A.radCx, rcy = Fr.cy + A.radCy; double rad0 = 0, radSpan = 1;
  if (isGrad && A.gshape == GShape::Radial) { std::vector<Loops> ol, il; for (const auto& I : islands) { ol.push_back(I.outer); il.push_back(I.inner); }
    double r0, r1; radialRange(ol, il, mMul(Fg, Wi), rcx, rcy, r0, r1); rad0 = r0; radSpan = std::max(1e-6, r1 - r0); }
  const double smoothR = clampd(0.3 * size / aaW, 1, 64);
  const double tauX = std::max(aaW, 0.15 * size);

  // src/kernels/fd_kalong.h
  FdAlongP alongP = {}; alongP.loops = A.loops; alongP.loopOff = A.loopOff; alongP.wv = clampd(A.loopSeam, 0, 100) / 200;
  alongP.visBase = A.alongBase == AlongBase::Visible && A.trimOn; alongP.interp = (int)A.interp; alongP.reverse = A.gReverse; alongP.lutN = 2048;
  auto alongOf = [&](const PathTable& T) { FdAlongP P = alongP; P.L = T.L; P.cb = T.cb; P.cu = T.cu; P.cl = T.cl; P.base = T.base; P.unitL = T.unitL;
    P.win0 = T.win0; P.winLen = T.winLen; P.seamOK = T.seamOK; return P; };
  auto colAlong = [&](const PathTable& T, double s, float col[4]) { const FdAlongP P = alongOf(T); fd_colAlong(&P, lut.data(), s, col); };

  for (auto& I : islands) {
    double x0 = INF, y0 = INF, x1 = -INF, y1 = -INF;
    for (const auto& l : I.outer) for (size_t i = 0; i < l.size(); i += 2) { const double X = Wi[0] * l[i] + Wi[2] * l[i + 1] + Wi[4], Y = Wi[1] * l[i] + Wi[3] * l[i + 1] + Wi[5]; x0 = std::min(x0, X); x1 = std::max(x1, X); y0 = std::min(y0, Y); y1 = std::max(y1, Y); }
    const int bx0 = (int)clampd(std::floor(x0) - 3, 0, bw), by0 = (int)clampd(std::floor(y0) - 3, 0, bh), bx1 = (int)clampd(std::ceil(x1) + 3, 0, bw), by1 = (int)clampd(std::ceil(y1) + 3, 0, bh);
    const int mw = bx1 - bx0, mh = by1 - by0; if (mw <= 0 || mh <= 0) continue;
    const size_t nPix = (size_t)mw * mh;
    if (stop()) return;
    for (int attempt = 0; attempt < 2; attempt++) { bool devFail = false; // (attempt 1: the device failed partway, the island again on the host)
    const bool pathMode = (trimming || (gAlong && !outlineMode)) && !I.tables.empty();
    const bool blurPath = useBlur && pathMode, acc = pathMode && gAlong;
    const Loops &nearL = I.nearL, &blurL = I.blurL;
    const bool acrossMode = isGrad && A.gshape == GShape::Across;
    // docs/12 step 2: an island's masks on the device, when the border is there; step 4: an island drawn per contour
    // (pathMode) is drawn there too (devPath: its V and colour sums stay on the device)
    bool devPrep = false, devPath = false;
    if (devBorder) { ProfScope pp("island.devprep");
      std::vector<double> pc[4]; std::vector<int> rs[4], ri[4];
      rasterPieces(nearL, Wi, bx0, by0, mw, mh, pc[0], rs[0], ri[0]);
      if (useBlur && !pathMode) rasterPieces(blurL, Wi, bx0, by0, mw, mh, pc[1], rs[1], ri[1]);
      if (!pathMode) rasterPieces(I.F, Wi, bx0, by0, mw, mh, pc[2], rs[2], ri[2]);
      if (acrossMode) rasterPieces(I.S, Wi, bx0, by0, mw, mh, pc[3], rs[3], ri[3]);
      auto R = [&](int k) { return Accel::RasterIn{ pc[k].data(), (int)(pc[k].size() / 4), rs[k].data(), ri[k].data(), (int)ri[k].size() }; };
      const Accel::IslandPrepIn pin{ mw, mh, farOuter ? 1 : 0, R(0), useBlur && !pathMode ? 1 : 0, R(1), B / 6 / aaW, pathMode ? 0 : 1, R(2), acrossMode ? 1 : 0, R(3), A.htOn ? 1 : 0, bx0, by0 };
      devPrep = accel->islandPrep(pin);
      if (devPrep && pathMode) { devPath = accel->pathBegin(blurPath ? 1 : 0, acc ? 1 : 0); if (!devPath) devPrep = false; } }
    if (devBorder && !devPrep && A.htOn) toHost(); // (an island drawn on the host lays its near edge into the host's halftone coverage)
    std::vector<float> nearM; if (!devPrep) nearM = rasterize(nearL, Wi, bx0, by0, mw, mh);
    auto dumpMask = [&](const char* name, const std::vector<float>& m) { // debug: FD_DUMP_MASKS=<folder>
      if (const char* dir = std::getenv("FD_DUMP_MASKS")) { char path[1024]; std::snprintf(path, sizeof(path), "%s/%s_%dx%d_at_%d_%d.f32", dir, name, mw, mh, bx0, by0);
        if (FILE* f = std::fopen(path, "wb")) { std::fwrite(m.data(), sizeof(float), m.size(), f); std::fclose(f); } } };
    dumpMask("near", nearM);
    std::vector<float> farBlur;
    if (useBlur && !devPrep) { farBlur = rasterize(blurL, Wi, bx0, by0, mw, mh); boxBlur3(farBlur.data(), mw, mh, B / 6 / aaW); }
    std::vector<float> base, V;
    if (!devPrep) { base.resize(nPix); V.assign(nPix, 0.0f);
      FdKPrepP pp; pp.n = (int)nPix; pp.farOuter = farOuter ? 1 : 0; pp.pathMode = pathMode ? 1 : 0;
      parallelRows(mh, [&](int yy) { for (int m = yy * mw; m < (yy + 1) * mw; m++) fd_kprep_item(m, &pp, nearM.data(), farBlur.empty() ? nullptr : farBlur.data(), nullptr, base.data(), V.data()); });
      if (!NC.empty()) for (size_t m = 0; m < nPix; m++) { const float ne = farOuter ? 1 - nearM[m] : nearM[m]; const size_t idx = (size_t)(by0 + m / mw) * bw + bx0 + m % mw; NC[idx] = farOuter ? std::min(NC[idx], ne) : std::max(NC[idx], ne); } }
    std::vector<float> V2; if (blurPath && !devPath) V2.assign(nPix, 0.0f);
    const double bShr = (farOuter ? -1 : 1) * B / 2;
    std::vector<float> accR, accG, accB, accA, accW;
    if (devPrep && !pathMode) {} // V is on the device
    else if (!pathMode) {
      const auto farM = rasterize(I.F, Wi, bx0, by0, mw, mh);
      dumpMask("far", farM);
      for (size_t m = 0; m < nPix; m++) V[m] = farOuter ? farM[m] : 1 - farM[m];
    } else {
      if (acc && !devPath) { accR.assign(nPix, 0); accG.assign(nPix, 0); accB.assign(nPix, 0); accA.assign(nPix, 0); accW.assign(nPix, 0); }
      const bool stack = A.lineOrder == LineOrder::Stack;
      std::vector<int> tabs = I.tables; if (stack) std::stable_sort(tabs.begin(), tabs.end(), [&](int a, int b) { return tablesAll[a].base < tablesAll[b].base; });
      // the contours' offset edges (Clipper: most of the host's time here, 12/10) on all cores first. Each depends on its
      // own contour only, and the contours are then drawn in the same order as before: the results are the same, bit for bit
      struct ContourEdges { Loops Pnear, Pfar, Pfar2; };
      std::vector<ContourEdges> edges(tabs.size());
      parallelItems((int)tabs.size(), [&](int k) { const PathTable& T = tablesAll[tabs[k]];
        const double a = T.sigma * Dn, b = T.sigma * Df; const bool nearIsMax = a > b; ContourEdges& e = edges[k];
        e.Pnear = offsetLoops({ I.S[T.srcIdx] }, a + (nearIsMax ? aaW : -aaW), join, ml); e.Pfar = offsetLoops({ T.raw }, b, join, ml);
        if (blurPath && !(nearIsMax ? e.Pnear : e.Pfar).empty()) e.Pfar2 = offsetLoops({ T.raw }, T.sigma * (Df + bShr), join, ml); });
      for (size_t tk = 0; tk < tabs.size(); tk++) { const int ti = tabs[tk];
        if (stop()) return;
        const PathTable& T = tablesAll[ti];
        const double a = T.sigma * Dn, b = T.sigma * Df; const bool nearIsMax = a > b;
        const Loops& Pnear = edges[tk].Pnear; const Loops& Pfar = edges[tk].Pfar;
        const Loops& Pmax = nearIsMax ? Pnear : Pfar; const Loops& Pmin = nearIsMax ? Pfar : Pnear;
        if (Pmax.empty()) continue;
        double kx0 = INF, ky0 = INF, kx1 = -INF, ky1 = -INF;
        for (const auto& l : Pmax) for (size_t i = 0; i < l.size(); i += 2) { const double X = Wi[0] * l[i] + Wi[2] * l[i + 1] + Wi[4], Y = Wi[1] * l[i] + Wi[3] * l[i + 1] + Wi[5]; kx0 = std::min(kx0, X); kx1 = std::max(kx1, X); ky0 = std::min(ky0, Y); ky1 = std::max(ky1, Y); }
        const int Kx0 = (int)clampd(std::floor(kx0) - 2, bx0, bx1), Ky0 = (int)clampd(std::floor(ky0) - 2, by0, by1), Kx1 = (int)clampd(std::ceil(kx1) + 2, bx0, bx1), Ky1 = (int)clampd(std::ceil(ky1) + 2, by0, by1);
        const int kw = Kx1 - Kx0, kh = Ky1 - Ky0; if (kw <= 0 || kh <= 0) continue;
        const int n = T.n; const auto& Pt = T.pts; const auto& U = T.u; const auto& Ln = T.len;
        // the band of this contour (membership), then the nearest point on the contour for each of its pixels
        // exact nearest segment through a grid (the same answer as testing every segment, ties to the lowest index)
        SegGrid grid; grid.build(n, [&](int i, double& ax, double& ay, double& bx, double& by) { const int j = (i + 1) % n; ax = Pt[2 * i]; ay = Pt[2 * i + 1]; bx = Pt[2 * j]; by = Pt[2 * j + 1]; },
                                 std::max(2 * aaW, std::max({ std::fabs(Dn), std::fabs(Df), 1.0 }) / 3));
        const bool usePieces = trimming && T.hasVis;
        const double lo = std::min(Dn, Df), hi = std::max(Dn, Df), reach = std::max(std::fabs(lo), std::fabs(hi)) + 2 * aaW;
        const int CS = FD_CELL, cw = (kw + CS - 1) / CS, ch = (kh + CS - 1) / CS;
        // K4 .. K7 (src/kernels/fd_k_path.h) over this contour's window
        const FdTable tv = tableView(T); const FdAlongP alongT = alongOf(T);
        FdPathP kp7; std::memset(&kp7, 0, sizeof(kp7));
        kp7.aaW = aaW; kp7.B = B; kp7.Dn = Dn; kp7.Df = Df; kp7.lo = lo; kp7.hi = hi; kp7.reach = reach; kp7.tauX = tauX;
        kp7.xo = Kx0; kp7.yo = Ky0; kp7.w0 = W[0]; kp7.w1 = W[1]; kp7.w2 = W[2]; kp7.w3 = W[3]; kp7.w4 = W[4]; kp7.w5 = W[5]; kp7.gx0 = grid.x0; kp7.gy0 = grid.y0; kp7.gcell = grid.cell; kp7.gnx = grid.nx; kp7.gny = grid.ny;
        kp7.round = A.cap == Cap::Round ? 1 : 0; kp7.squashStart = A.capSquash == CapSquash::Start ? 1 : 0; kp7.aa = A.aa ? 1 : 0; kp7.stack = stack ? 1 : 0; kp7.acc = acc ? 1 : 0;
        kp7.blurPath = blurPath ? 1 : 0; kp7.usePieces = usePieces ? 1 : 0; kp7.kw = kw; kp7.Kx0 = Kx0; kp7.Ky0 = Ky0; kp7.bx0 = bx0; kp7.by0 = by0; kp7.mw = mw; kp7.cw = cw; kp7.ch = ch;
        // the pieces that can reach a foot (pruning only: fd_evalPiece returns nothing for the others), in order of l0
        std::vector<FdPiece> pcs; std::vector<int> pOrd; std::vector<double> pL0;
        if (usePieces) { const int np = (int)T.vis.size(); pOrd.resize(np); for (int i = 0; i < np; i++) pOrd[i] = i;
          std::sort(pOrd.begin(), pOrd.end(), [&](int a2, int b2) { return T.vis[a2].l0 < T.vis[b2].l0; });
          for (int i : pOrd) { pL0.push_back(T.vis[i].l0); kp7.pMaxLen = std::max(kp7.pMaxLen, T.vis[i].l1 - T.vis[i].l0); kp7.pMaxCap = std::max(kp7.pMaxCap, std::max(T.vis[i].aS, T.vis[i].aE)); }
          pcs.resize(np); for (int i = 0; i < np; i++) { const Piece& v = T.vis[i]; pcs[i] = FdPiece{ v.l0, v.l1, v.s0, v.s1, v.aS, v.aE, v.cF, v.zero ? 1 : 0, v.isShort ? 1 : 0 }; }
          kp7.np = np; }
        if (devPath) { ProfScope pd("path.device"); // K2, K4 .. K7 on the device
          std::vector<double> pc[4]; std::vector<int> rs[4], ri[4]; bool hasMax2 = false, hasMin2 = false;
          auto R = [&](int k) { return Accel::RasterIn{ pc[k].data(), (int)(pc[k].size() / 4), rs[k].data(), ri[k].data(), (int)ri[k].size() }; };
          rasterPieces(Pmax, Wi, Kx0, Ky0, kw, kh, pc[0], rs[0], ri[0]); if (!Pmin.empty()) rasterPieces(Pmin, Wi, Kx0, Ky0, kw, kh, pc[1], rs[1], ri[1]);
          if (blurPath) { const Loops& Pfar2 = edges[tk].Pfar2; const Loops& Pmax2 = nearIsMax ? Pnear : Pfar2; const Loops& Pmin2 = nearIsMax ? Pfar2 : Pnear;
            hasMax2 = !Pmax2.empty(); hasMin2 = !Pmin2.empty();
            if (hasMax2) rasterPieces(Pmax2, Wi, Kx0, Ky0, kw, kh, pc[2], rs[2], ri[2]); if (hasMin2) rasterPieces(Pmin2, Wi, Kx0, Ky0, kw, kh, pc[3], rs[3], ri[3]); }
          FdPathPd kpd; FD_PARAMS_COPY(FD_PATH_FIELDS, kpd, kp7); FdAlongPd apd; FD_PARAMS_COPY(FD_ALONG_FIELDS, apd, alongT);
          const Accel::PathIn pin{ &kpd, &apd, &T, kh, std::max(1, (int)std::floor(smoothR + 0.5)), gAlong ? 1 : 0, grid.start.data(), grid.items.data(), grid.nx * grid.ny, (int)grid.items.size(),
                                   T.vis.data(), (int)T.vis.size(), pOrd.data(), R(0), R(1), R(2), R(3), Pmin.empty() ? 0 : 1, hasMax2 ? 1 : 0, hasMin2 ? 1 : 0, lut.empty() ? nullptr : lut.data(), (int)(lut.size() / 4) };
          if (!accel->pathContour(pin)) { devFail = true; break; }
          continue; }
        const auto mMax = rasterize(Pmax, Wi, Kx0, Ky0, kw, kh); std::vector<float> mMin; if (!Pmin.empty()) mMin = rasterize(Pmin, Wi, Kx0, Ky0, kw, kh);
        const size_t kn = (size_t)kw * kh; std::vector<float> memb(kn, 0.0f), dK(kn, 0.0f); std::vector<int> lab(kn, -1); std::vector<double> sRaw(kn, 0.0);
        std::vector<float> memb2;
        if (blurPath) { const Loops& Pfar2 = edges[tk].Pfar2; const Loops& Pmax2 = nearIsMax ? Pnear : Pfar2; const Loops& Pmin2 = nearIsMax ? Pfar2 : Pnear;
          const auto a2 = !Pmax2.empty() ? rasterize(Pmax2, Wi, Kx0, Ky0, kw, kh) : std::vector<float>(kn, 0.0f); std::vector<float> b2; if (!Pmin2.empty()) b2 = rasterize(Pmin2, Wi, Kx0, Ky0, kw, kh);
          memb2.assign(kn, 0.0f); for (size_t q = 0; q < kn; q++) memb2[q] = a2[q] * (!b2.empty() ? 1 - b2[q] : 1); }
        FdPathB kb7; std::memset(&kb7, 0, sizeof(kb7));
        kb7.mMax = mMax.data(); kb7.mMin = mMin.empty() ? nullptr : mMin.data(); kb7.base = base.data(); kb7.memb = memb.data(); kb7.memb2 = blurPath ? memb2.data() : nullptr;
        kb7.lab = lab.data(); kb7.dK = dK.data(); kb7.sRaw = sRaw.data(); kb7.gStart = grid.start.data(); kb7.gItems = grid.items.data();
        kb7.lut = lut.empty() ? nullptr : lut.data(); kb7.V = V.data(); kb7.V2 = V2.empty() ? nullptr : V2.data();
        if (acc) { kb7.accR = accR.data(); kb7.accG = accG.data(); kb7.accB = accB.data(); kb7.accA = accA.data(); kb7.accW = accW.data(); }
        std::vector<int> bandQ;
        { ProfScope ps("nearest");
        { std::vector<std::vector<int>> rq(kh); // per row, then joined in order
          parallelRows(kh, [&](int yy) { for (int q = yy * kw; q < (yy + 1) * kw; q++) if (fd_k4_band(q, &kp7, &kb7)) rq[yy].push_back(q); });
          // joined in row order, each row writing its own stretch
          std::vector<size_t> off(kh + 1, 0); for (int yy = 0; yy < kh; yy++) off[yy + 1] = off[yy] + rq[yy].size();
          bandQ.resize(off[kh]);
          parallelRows(kh, [&](int yy) { size_t o = off[yy]; for (int q : rq[yy]) bandQ[o++] = q; }); }
        const int nb = (int)bandQ.size();
        { ProfScope pg("nearest.search");
          parallelRows((nb + 63) / 64, [&](int blk) { for (int k = blk * 64; k < std::min(nb, blk * 64 + 64); k++) fd_k4_near(bandQ[k], &kp7, &tv, &kb7); }); }
        }
        const int nb = (int)bandQ.size();
        std::vector<double> sG; if (gAlong) { std::vector<const PathTable*> tb = { &T }; smoothPath(lab, sRaw, kw, kh, tb, smoothR, sG); kb7.sG = sG.data(); }
        // D-66: the contour points whose part of the border covers this pixel ("feet": the perpendicular foot on a segment,
        // or a corner the pixel lies round), each with its path position, the position's rate of change per work unit and
        // the pixel's signed distance from it. Where parts of the contour lie closer together than the border is wide
        // (narrow gaps, small holes) a pixel has several; trimming and dashes draw it if any of them is visible, as
        // overlapping strokes do. With nothing cut this is the band itself.
        // the segments within reach, found once per 8 x 8 pixel cell (every segment within reach of any of its pixels, in
        // index order; the distance checks decide per pixel as if each pixel had searched alone), as CSR
        std::vector<int> cellStart, cellItems, cellOf;
        if (usePieces && nb > 0) { ProfScope pf("feet.cells");
          const double rad = reach + CS * aaW, Rc = CS * aaW;
          std::vector<std::vector<int>> cellSegs((size_t)cw * ch); std::vector<char> cellUsed((size_t)cw * ch, 0);
          cellOf.resize(nb); for (int k = 0; k < nb; k++) { cellOf[k] = fd_pathCell(&kp7, bandQ[k]); cellUsed[cellOf[k]] = 1; }
          parallelRows(ch, [&](int cy) { for (int cx = 0; cx < cw; cx++) { const size_t ci = (size_t)cy * cw + cx; if (!cellUsed[ci]) continue;
            const double pxb = Kx0 + cx * CS + CS / 2.0, pyb = Ky0 + cy * CS + CS / 2.0, ccx = W[0] * pxb + W[2] * pyb + W[4], ccy = W[1] * pxb + W[3] * pyb + W[5];
            auto& seen = cellSegs[ci]; grid.query(ccx, ccy, [&](int i) { seen.push_back(i); }, [&] { return rad * rad; });
            std::sort(seen.begin(), seen.end()); seen.erase(std::unique(seen.begin(), seen.end()), seen.end());
            // keep only the segments whose band strip or corner can hold one of the cell's pixels (conservatively)
            seen.erase(std::remove_if(seen.begin(), seen.end(), [&](int i) {
              const double rx = ccx - Pt[2 * i], ry = ccy - Pt[2 * i + 1], al = rx * U[2 * i] + ry * U[2 * i + 1], t = rx * T.nr[2 * i] + ry * T.nr[2 * i + 1];
              const bool strip = al > -Rc && al < Ln[i] + Rc && t >= lo - 2 * aaW - Rc && t <= hi + 2 * aaW + Rc;
              const int pv = (i - 1 + n) % n; const bool fan = rx * U[2 * pv] + ry * U[2 * pv + 1] > -Rc && al < Rc && hyp(rx, ry) <= reach + Rc;
              return !strip && !fan; }), seen.end()); } });
          cellStart.assign((size_t)cw * ch + 1, 0); for (size_t ci = 0; ci < cellSegs.size(); ci++) cellStart[ci + 1] = cellStart[ci] + (int)cellSegs[ci].size();
          cellItems.resize(cellStart.back()); for (size_t ci = 0; ci < cellSegs.size(); ci++) std::copy(cellSegs[ci].begin(), cellSegs[ci].end(), cellItems.begin() + cellStart[ci]);
        }
        kb7.cellStart = cellStart.data(); kb7.cellItems = cellItems.data(); kb7.pcs = pcs.data(); kb7.pOrd = pOrd.data(); kb7.pL0 = pL0.data();
        if (const char* dbgFeet = std::getenv("FD_DEBUG_FEET"); dbgFeet && usePieces) { int px = 0, py = 0; std::sscanf(dbgFeet, "%d,%d", &px, &py); // debug: "x,y" prints that pixel's feet
          for (int k = 0; k < nb; k++) { const int q0 = bandQ[k]; if ((int)(Kx0 + q0 % kw) != px || (int)(Ky0 + q0 / kw) != py) continue;
            FdFoot F[FD_MAXF]; const int nf = fd_feet(q0, &kp7, &tv, &kb7, F); double qx, qy; fd_pathXY(&kp7, q0, &qx, &qy);
            std::fprintf(stderr, "cpu px: memb %.5f dK %.4f sRaw %.4f sG %.4f cell %d..%d (L %.3f)\n", memb[q0], dK[q0], sRaw[q0], gAlong ? sG[q0] : 0.0, cellStart[cellOf[k]], cellStart[cellOf[k] + 1], T.L);
            { FdPathP pa = kp7; pa.cellCap = 1; FdPathB ba = kb7; std::vector<int> allN((size_t)cw * ch, -1); ba.cellN = allN.data(); FdFoot Fa[FD_MAXF]; const int na = fd_feet(q0, &pa, &tv, &ba, Fa);
              for (int f = 0; f < na; f++) std::fprintf(stderr, "all-seg foot %d: s %.4f g %.4f t %.4f bw %.4f\n", f, Fa[f].s, Fa[f].g, Fa[f].t, Fa[f].bw);
              const char* dbgSeg = std::getenv("FD_DEBUG_SEGS"); int sg0 = 0, sg1 = -1; if (dbgSeg) std::sscanf(dbgSeg, "%d,%d", &sg0, &sg1);
              for (int it = dbgSeg ? sg0 : cellStart[cellOf[k]]; it < (dbgSeg ? sg1 + 1 : cellStart[cellOf[k] + 1]); it++) { const int i = dbgSeg ? it : cellItems[it], pv = (i - 1 + n) % n; const double rx = qx - Pt[2 * i], ry = qy - Pt[2 * i + 1];
                std::fprintf(stderr, "cell seg %d: al %.9g len %.9g e0 %.9g t %.9g sh %.6g c %.6g conv %d theta %.4f\n", i, rx * U[2 * i] + ry * U[2 * i + 1], Ln[i],
                  (qx - Pt[2 * pv]) * U[2 * pv] + (qy - Pt[2 * pv + 1]) * U[2 * pv + 1] - Ln[pv], rx * T.nr[2 * i] + ry * T.nr[2 * i + 1], T.sh[i], T.c[i], (int)T.conv[i], T.theta[i]); } }
            for (int f = 0; f < nf; f++) { std::fprintf(stderr, "foot %d: s %.4f g %.4f t %.4f bw %.4f (L %.3f) at %.6f,%.6f\n", f, F[f].s, F[f].g, F[f].t, F[f].bw, T.L, qx, qy);
              for (int pi = 0; pi < kp7.np; pi++) { FdEvalR e; if (fd_evalPiece(&kp7, &tv, &pcs[pi], F[f].s, F[f].g, F[f].t, gAlong ? sG[q0] : sRaw[q0], &e))
                std::fprintf(stderr, "  piece %d [%.3f %.3f] near %d: dd %.4f d2v %.4f s %.4f\n", pi, pcs[pi].l0, pcs[pi].l1, fd_isNear(&kp7, &tv, &pcs[pi], F[f].s, fd_nearM(&kp7, &tv, F[f].g)), e.dd, e.d2v, e.s); } } } }
        ProfScope psPieces("pieces+colour");
        parallelRows((nb + 63) / 64, [&](int blk) { for (int k = blk * 64; k < std::min(nb, blk * 64 + 64); k++) fd_k67_item(bandQ[k], &kp7, &tv, &alongT, &kb7); });
      }
    }
    if (devPath && !devFail && !accel->pathEnd(B / 6 / aaW)) devFail = true;
    if (devFail) { toHost(); continue; }
    if (!V2.empty()) { boxBlur3(V2.data(), mw, mh, B / 6 / aaW); for (size_t m = 0; m < nPix; m++) V[m] = std::min(V[m], V2[m]); }
    // A-8 along the border's own outline (D-59)
    std::vector<float> OC; bool ocDev = false;
    if (outlineMode && !I.FT.empty()) { ProfScope po("outline");
      // kernel K8o (src/kernels/fd_k_outline.h): every table's segments in one grid, numbered table by table
      std::vector<int> segT, segI; for (size_t k = 0; k < I.FT.size(); k++) for (int i = 0; i < I.FT[k].n; i++) { segT.push_back((int)k); segI.push_back(i); }
      SegGrid og; og.build((int)segT.size(), [&](int g, double& ax, double& ay, double& bx, double& by) { const PathTable& T = I.FT[segT[g]]; const int i = segI[g], j = (i + 1) % T.n;
        ax = T.pts[2 * i]; ay = T.pts[2 * i + 1]; bx = T.pts[2 * j]; by = T.pts[2 * j + 1]; }, std::max(2 * aaW, std::max({ std::fabs(Dn), std::fabs(Df), 1.0 }) / 3));
      FdKoP ko; ko.xo = bx0; ko.yo = by0; ko.w0 = W[0]; ko.w1 = W[1]; ko.w2 = W[2]; ko.w3 = W[3]; ko.w4 = W[4]; ko.w5 = W[5]; ko.gx0 = og.x0; ko.gy0 = og.y0; ko.gcell = og.cell; ko.gnx = og.nx; ko.gny = og.ny; ko.mw = mw;
      std::vector<FdAlongP> alongs; for (const auto& T : I.FT) alongs.push_back(alongOf(T));
      if (devPrep) { FdKoPd kod; FD_PARAMS_COPY(FD_KO_FIELDS, kod, ko); std::vector<FdAlongPd> ad(alongs.size()); for (size_t k = 0; k < alongs.size(); k++) FD_PARAMS_COPY(FD_ALONG_FIELDS, ad[k], alongs[k]);
        std::vector<const PathTable*> tb; for (const auto& T : I.FT) tb.push_back(&T);
        const Accel::OutlineIn oin{ &kod, tb.data(), (int)tb.size(), ad.data(), og.start.data(), og.items.data(), og.nx * og.ny, (int)og.items.size(), segT.data(), segI.data(), (int)segT.size(),
                                    lut.data(), (int)(lut.size() / 4), std::max(1, (int)std::floor(smoothR + 0.5)) };
        ocDev = accel->islandOutline(oin); if (!ocDev) devFail = true; }
      else {
        std::vector<FdTable> tabs; for (const auto& T : I.FT) tabs.push_back(tableView(T));
        std::vector<int> lab(nPix); std::vector<double> sR(nPix); OC.resize(nPix * 4);
        const FdKoB kb8{ base.data(), V.data(), og.start.data(), og.items.data(), segT.data(), segI.data(), tabs.data(), alongs.data(), lut.data(), lab.data(), sR.data(), OC.data() };
        parallelRows(mh, [&](int row) { for (int m = row * mw; m < (row + 1) * mw; m++) fd_ko_near(m, &ko, &kb8); });
        std::vector<const PathTable*> tb; for (const auto& T : I.FT) tb.push_back(&T);
        std::vector<double> sS; smoothPath(lab, sR, mw, mh, tb, smoothR, sS);
        parallelRows(mh, [&](int row) { for (int m = row * mw; m < (row + 1) * mw; m++) fd_ko_col(m, &kb8, sS.data()); }); }
    }
    if (devFail) { toHost(); continue; }
    // A-8 across the border (D-58)
    std::vector<double> acS; std::vector<float> acSM;
    if (isGrad && A.gshape == GShape::Across) {
      for (const auto& l : I.S) { const size_t k = l.size() / 2; for (size_t i = 0; i < k; i++) { const size_t j = (i + 1) % k; acS.insert(acS.end(), { l[2 * i], l[2 * i + 1], l[2 * j], l[2 * j + 1] }); } }
      if (!devPrep) acSM = rasterize(I.S, Wi, bx0, by0, mw, mh); }
    // K9: the distance to the source outline is found inside K11, through this grid
    SegGrid acGrid; if (!acS.empty()) acGrid.build((int)(acS.size() / 4), [&](int i, double& ax, double& ay, double& bx, double& by) { ax = acS[4 * i]; ay = acS[4 * i + 1]; bx = acS[4 * i + 2]; by = acS[4 * i + 3]; },
                                                   std::max(2 * aaW, std::max({ std::fabs(Dn), std::fabs(Df), 1.0 }) / 3));
    // composite this island over what is already there (islands are drawn largest first): kernel K11 (docs/12)
    ProfScope psComp("composite+across");
    FdK11P kp; std::memset(&kp, 0, sizeof(kp));
    kp.mode = acc ? FD_K11_ACC : !OC.empty() || ocDev ? FD_K11_OC : !isGrad ? FD_K11_SOLID : A.gshape == GShape::Radial ? FD_K11_RADIAL : A.gshape == GShape::Across ? FD_K11_ACROSS : A.gshape == GShape::Linear ? FD_K11_LINEAR : FD_K11_GRADNONE;
    kp.bx0 = bx0; kp.by0 = by0; kp.mw = mw; kp.mh = mh; kp.bw = bw; kp.acrossRepeat = A.acrossRepeat; kp.gReverse = A.gReverse ? 1 : 0;
    kp.fg0 = Fg[0]; kp.fg1 = Fg[1]; kp.fg2 = Fg[2]; kp.fg3 = Fg[3]; kp.fg4 = Fg[4]; kp.fg5 = Fg[5]; kp.rcx = rcx; kp.rcy = rcy; kp.rad0 = rad0; kp.radSpan = radSpan;
    kp.lcx = lcx; kp.lcy = lcy; kp.ldx = ldx; kp.ldy = ldy; kp.linWidth = A.linWidth; kp.Dn = Dn; kp.Df = Df; kp.cr = A.color[0]; kp.cg = A.color[1]; kp.cb = A.color[2];
    kp.w0 = W[0]; kp.w1 = W[1]; kp.w2 = W[2]; kp.w3 = W[3]; kp.w4 = W[4]; kp.w5 = W[5]; kp.gox = 0; kp.goy = 0;
    kp.gx0 = acGrid.x0; kp.gy0 = acGrid.y0; kp.gcell = acGrid.cell; kp.gnx = acGrid.nx; kp.gny = acGrid.ny;
    const bool accH = acc && !devPath; // (devPath: the colour sums are on the device)
    const FdK11B kb{ devPrep ? nullptr : base.data(), devPrep ? nullptr : V.data(), accH ? accR.data() : nullptr, accH ? accG.data() : nullptr, accH ? accB.data() : nullptr, accH ? accA.data() : nullptr, accH ? accW.data() : nullptr,
                     OC.empty() ? nullptr : OC.data(), acS.empty() ? nullptr : acS.data(), acS.empty() ? nullptr : acGrid.start.data(), acS.empty() ? nullptr : acGrid.items.data(),
                     acSM.empty() ? nullptr : acSM.data(), lut.empty() ? nullptr : lut.data(), nullptr, nullptr };
    if (devBorder) { FdK11Pd kpd; FD_PARAMS_COPY(FD_K11_FIELDS, kpd, kp);
      const Accel::IslandIn in{ kb.base, kb.V, kb.accR, kb.accG, kb.accB, kb.accA, kb.accW, kb.OC, kb.acSM, kb.lut, (int)(lut.size() / 4),
                                acS.empty() ? nullptr : acS.data(), (int)(acS.size() / 4), kb.gStart, kb.gItems, acGrid.nx * acGrid.ny, (int)acGrid.items.size() };
      if (!accel->islandK11(kpd, in)) { toHost(); // fall back to the host from here on
        if (devPath || ocDev) continue; } } // (its V and colour sums, or its colours, were on the device only: the island again)
    if (!devBorder) { FdK11B kh = kb; kh.SP = SP; kh.SA = SA;
      if (devPrep) { // the masks were on the device only: make them here too (the same kernels)
        nearM = rasterize(nearL, Wi, bx0, by0, mw, mh);
        if (useBlur) { farBlur = rasterize(blurL, Wi, bx0, by0, mw, mh); boxBlur3(farBlur.data(), mw, mh, B / 6 / aaW); }
        const auto farM = rasterize(I.F, Wi, bx0, by0, mw, mh); base.resize(nPix); V.resize(nPix);
        FdKPrepP pp; pp.n = (int)nPix; pp.farOuter = farOuter ? 1 : 0; pp.pathMode = 0;
        for (int m = 0; m < (int)nPix; m++) fd_kprep_item(m, &pp, nearM.data(), farBlur.empty() ? nullptr : farBlur.data(), farM.data(), base.data(), V.data());
        if (acrossMode) acSM = rasterize(I.S, Wi, bx0, by0, mw, mh);
        kh.base = base.data(); kh.V = V.data(); kh.acSM = acSM.empty() ? nullptr : acSM.data(); } parallelRows(mh, [&](int yy) { for (int xx = 0; xx < mw; xx++) fd_k11_item(xx, yy, &kp, &kh); }); }
    break; }
  }
  tick("pixels");
  if (stop()) return;
  // A-10 halftone (kernel K12), on the device when the border is there
  bool htDone = false;
  if (A.htOn && devBorder) { int box[4];
    if (accel->borderBounds(box)) { FdK12Pd P; std::memset(&P, 0, sizeof(P)); if (box[2] >= 0) P = halftoneParams(A, Fg, bw, bh, box[0], box[1], box[2], box[3]);
      htDone = accel->halftone(P, htR()); }
    if (!htDone) toHost(); }
  if (devBorder) { if (out.keepOnDevice) out.onDevice = true; else if (!accel->borderDownload(SP, SA)) std::fill(SA, SA + npx, 0.0f); }
  if (A.htOn && !htDone) halftone(SP, SA, NC, bw, bh, Fg, A);
  tick("halftone");
}

void compositePixel(const Params& A, const float src[4], const float SPp[3], float SAp, float o[4]) {
  const double bo = A.borderOp / 100, so = A.srcOp / 100;
  if (A.alphaView) { const float v = (float)clampd(SAp, 0, 1); o[0] = o[1] = o[2] = v; o[3] = 1; return; }
  const double as0 = src[3], as = as0 * so;
  const double sr = src[0] * as, sg = src[1] * as, sb = src[2] * as;
  double ab = SAp * bo, br = SPp[0] * bo, bg = SPp[1] * bo, bb = SPp[2] * bo;
  if (A.compMode == CompMode::Inside) { ab *= as0; br *= as0; bg *= as0; bb *= as0; }
  double orr, og, ob, oa;
  if (A.compMode == CompMode::Behind) { const double k = 1 - as; orr = sr + br * k; og = sg + bg * k; ob = sb + bb * k; oa = as + ab * k; }
  else { const double k = 1 - ab; orr = br + sr * k; og = bg + sg * k; ob = bb + sb * k; oa = ab + as * k; }
  if (oa > 1e-6) { o[0] = (float)(orr / oa); o[1] = (float)(og / oa); o[2] = (float)(ob / oa); } else { o[0] = o[1] = o[2] = 0; }
  o[3] = (float)clampd(oa, 0, 1);
}

} // namespace fd

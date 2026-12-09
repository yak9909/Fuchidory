// Fuchidory - per-pixel helpers. Port of the preview (rasterize is an exact-area rasterizer instead of the canvas).
#include "fd_raster.h"
#include "fd_parallel.h"
#include "fd_prof.h"
#include "../kernels/fd_k_raster.h"
#include "../kernels/fd_k_blur.h"
#include "../kernels/fd_k_smooth.h"
#include <algorithm>
#include <cmath>

namespace fd {

// ---------------------------------------------------------------- coverage
// Signed-area accumulation (as in font-rs / stb_truetype v2): every edge adds its exact signed area to an accumulation
// buffer; a running sum along each row gives the winding-weighted coverage. Edges are clipped to the window's columns
// (the parts left of it become vertical edges at x = 0, so the winding of the pixels inside stays right).
// The edges are clipped to the window's columns (the parts left of it become vertical edges at x = 0, so the winding of the
// pixels inside stays right) into pieces, which are sorted into the rows they cross; each row then runs kernel K2
// (src/kernels/fd_k_raster.h, the same code as the GPU's).
void rasterPieces(const Loops& loops, const Mat& Wi, int bx0, int by0, int mw, int mh, std::vector<double>& pieces, std::vector<int>& rowStart, std::vector<int>& rowItems) {
  pieces.clear(); rowStart.assign((size_t)mh + 1, 0); rowItems.clear(); if (mw <= 0 || mh <= 0) return;
  const double W = (double)mw;
  auto edge = [&](double x0, double y0, double x1, double y1) {
    struct P { double t, x, y; }; P pts[4]; int np = 0; pts[np++] = { 0, x0, y0 };
    const double X[2] = { 0, W };
    for (double cx : X) if ((x0 - cx) * (x1 - cx) < 0) { const double t = (cx - x0) / (x1 - x0); pts[np++] = { t, cx, y0 + (y1 - y0) * t }; }
    pts[np++] = { 1, x1, y1 };
    std::sort(pts, pts + np, [](const P& a, const P& b) { return a.t < b.t; });
    for (int i = 0; i + 1 < np; i++) {
      const double mx = 0.5 * (pts[i].x + pts[i + 1].x);
      const double cxa = mx < 0 ? 0 : mx > W ? W : pts[i].x, cxb = mx < 0 ? 0 : mx > W ? W : pts[i + 1].x;
      pieces.insert(pieces.end(), { cxa, pts[i].y, cxb, pts[i + 1].y });
    } };
  for (const auto& l : loops) {
    const size_t n = l.size() / 2; if (n < 2) continue;
    for (size_t i = 0; i < n; i++) { const size_t j = (i + 1) % n;
      const double ax = Wi[0] * l[2 * i] + Wi[2] * l[2 * i + 1] + Wi[4] - bx0, ay = Wi[1] * l[2 * i] + Wi[3] * l[2 * i + 1] + Wi[5] - by0;
      const double bx = Wi[0] * l[2 * j] + Wi[2] * l[2 * j + 1] + Wi[4] - bx0, by = Wi[1] * l[2 * j] + Wi[3] * l[2 * j + 1] + Wi[5] - by0;
      edge(ax, ay, bx, by); }
  }
  // the rows each piece crosses (as the accumulation walks them), in piece order
  const int np = (int)(pieces.size() / 4); std::vector<int> ys(np), ye(np);
  for (int p = 0; p < np; p++) { double y0 = pieces[4 * p + 1], y1 = pieces[4 * p + 3]; if (std::fabs(y0 - y1) <= 1e-12) { ys[p] = ye[p] = 0; continue; }
    if (y0 > y1) std::swap(y0, y1); ys[p] = y0 < 0 ? 0 : (int)y0; ye[p] = std::min(mh, (int)std::ceil(y1)); for (int y = ys[p]; y < ye[p]; y++) rowStart[y + 1]++; }
  for (int y = 0; y < mh; y++) rowStart[y + 1] += rowStart[y];
  rowItems.resize(rowStart[mh]); std::vector<int> fill(rowStart.begin(), rowStart.end() - 1);
  for (int p = 0; p < np; p++) for (int y = ys[p]; y < ye[p]; y++) rowItems[fill[y]++] = p;
}

std::vector<float> rasterize(const Loops& loops, const Mat& Wi, int bx0, int by0, int mw, int mh) {
  ProfScope ps("rasterize");
  std::vector<float> out((size_t)mw * mh, 0.0f); if (loops.empty() || mw <= 0 || mh <= 0) return out;
  std::vector<double> pieces; std::vector<int> rowStart, rowItems; rasterPieces(loops, Wi, bx0, by0, mw, mh, pieces, rowStart, rowItems);
  parallelRows(mh, [&](int y) { std::vector<float> acc((size_t)mw + 2); fd_k2_row(y, mw, pieces.data(), rowStart.data(), rowItems.data(), acc.data(), out.data() + (size_t)y * mw); });
  return out;
}

// ---------------------------------------------------------------- blur
void boxBlur3(float* buf, int w, int h, double a) {
  ProfScope ps("boxBlur3");
  if (a <= 0) return; const int Lm = std::max(w, h);
  // rows, then columns (kernel K10); each line is independent (own scratch buffers)
  parallelRows(h, [&](int y) { std::vector<float> f(Lm), o(Lm); std::vector<double> C(Lm + 1); fd_k10_line(y, 1, w, h, a, buf, f.data(), o.data(), C.data()); });
  parallelRows(w, [&](int x) { std::vector<float> f(Lm), o(Lm); std::vector<double> C(Lm + 1); fd_k10_line(x, 0, w, h, a, buf, f.data(), o.data(), C.data()); });
}

// ---------------------------------------------------------------- A-7 seamless path coordinate
// kernel K5 (src/kernels/fd_k_smooth.h)
void smoothPath(const std::vector<int>& lab, const std::vector<double>& s, int w, int h, const std::vector<const PathTable*>& tables, double r, std::vector<double>& sS) {
  ProfScope ps("smoothPath");
  const size_t n = (size_t)w * h; std::vector<double> Ls(tables.size()); for (size_t k = 0; k < tables.size(); k++) Ls[k] = tables[k]->L;
  std::vector<float, NoInitAlloc<float>> X(n), Y(n);
  { ProfScope p1("smoothPath.init");
  parallelRows(h, [&](int y) { for (int i = y * w; i < (y + 1) * w; i++) fd_k5_init(i, lab.data(), s.data(), Ls.data(), X.data(), Y.data()); }); }
  const int R = std::max(1, (int)std::floor(r + 0.5)), Lm = std::max(w, h);
  auto pass = [&](int horiz) { parallelRows(horiz ? h : w, [&](int li) { std::vector<double> cx(Lm + 1), cy(Lm + 1); fd_k5_line(li, horiz, w, h, R, lab.data(), X.data(), Y.data(), cx.data(), cy.data()); }); };
  for (int p = 0; p < 3; p++) { { ProfScope ph("smoothPath.h"); pass(1); } { ProfScope pv("smoothPath.v"); pass(0); } }
  ProfScope p2("smoothPath.out"); sS.resize(n);
  parallelRows(h, [&](int y) { for (int i = y * w; i < (y + 1) * w; i++) fd_k5_out(i, lab.data(), X.data(), Y.data(), Ls.data(), sS.data()); });
}

} // namespace fd

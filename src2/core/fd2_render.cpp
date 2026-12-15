// Fuchidory2 - the whole render (design 4.8 - 4.12)
#include "fd2_render.h"
#include "fd2_contour.h"
#include "fd2_stroke.h"
#include "fd2_color.h"
#include "fd2_grid.h"
#include "fd2_parallel.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace fd2 {

namespace {
const double INF = std::numeric_limits<double>::infinity();

inline double segD2(double px, double py, double ax, double ay, double bx, double by) {
  const double dx = bx - ax, dy = by - ay, L2 = dx * dx + dy * dy;
  double t = L2 > 0 ? ((px - ax) * dx + (py - ay) * dy) / L2 : 0; t = t < 0 ? 0 : t > 1 ? 1 : t;
  const double qx = ax + dx * t - px, qy = ay + dy * t - py; return qx * qx + qy * qy;
}

struct Scene {
  Params2 p; BandGeom g; PathSet ps; Visible vis; Edges E;
  RowEdges rows; std::vector<double> edgeBox; BoxGrid edgeGrid;   // polygon edges (ids: 0 near, 1 far, 2 the visible stroke)
  std::vector<ColorSeg> segs; BoxGrid segGrid; double reach = 0;  // the visible stretches of the paths (along-the-line colours)
  std::vector<double> base; double Ltot = 0;
};

// the colour at (x, y): the position of the nearest point of the visible stretches; where two parts of the line are about
// equally near, mixed smoothly (no seam)
RGBA lineColour(const Scene& S, double x, double y) {
  const Params2& p = S.p; const double W = std::max(1e-6, S.E.W);
  thread_local std::vector<int> wide, paths; thread_local std::vector<std::vector<NearSeg>> near; thread_local std::vector<char> blur;
  const std::vector<int>* cand = &S.segGrid.at(x, y);
  auto nearest = [&] { double dm = INF; for (int i : *cand) { double d, s; nearestOn(S.segs[i], x, y, d, s); dm = std::min(dm, d); } return dm; };
  double dm = nearest();
  // everything within dm + W / 2 can weigh in: search wider when the cell does not surely hold it (far miter tips)
  for (double r = S.reach; !S.segs.empty() && !(dm + 0.5 * W <= r);) { r *= 2; S.segGrid.around(x, y, r, wide); cand = &wide; dm = nearest(); if (r > 1e6) break; }
  if (dm == INF) return gradientAt(p, 0);
  paths.clear(); blur.clear(); for (auto& v : near) v.clear();
  for (int i : *cand) { const ColorSeg& g = S.segs[i]; double d, s; nearestOn(g, x, y, d, s); if (d >= dm + 0.5 * W) continue;
    size_t k = 0; while (k < paths.size() && paths[k] != g.path) k++;
    if (k == paths.size()) { paths.push_back(g.path); if (near.size() < paths.size()) near.emplace_back(); blur.push_back(0); }
    near[k].push_back({ d, s }); if (g.blur) blur[k] = 1; }
  double wsum = 0, r = 0, g = 0, b = 0, a = 0; const double tau = 0.15 * W;
  for (size_t k = 0; k < paths.size(); k++) {
    double dk = INF; for (const auto& n : near[k]) dk = std::min(dk, n.d);
    const Path& P = S.ps.paths[paths[k]]; RGBA c;
    // (whole: s past the path's start point wraps back first, so it stays in this path's stretch of the whole gradient)
    if (p.gradWhole) { for (auto& n : near[k]) n.s = (n.s > P.L ? n.s - P.L : n.s) + S.base[paths[k]]; c = pathColor(p, near[k], S.Ltot, W, false, false); }
    else c = pathColor(p, near[k], P.L, W, false, blur[k] != 0);
    const double fall = std::max(0.0, 1 - (dk - dm) / (0.5 * W)), w = std::exp(-(dk - dm) / tau) * fall * fall; if (w <= 0) continue;
    r += c.r * w; g += c.g * w; b += c.b * w; a += c.a * w; wsum += w;
  }
  return { (float)(r / wsum), (float)(g / wsum), (float)(b / wsum), (float)(a / wsum) };
}

Scene makeScene(const RenderInput& in, const Params2& p, bool brute) {
  Scene S; S.p = p; S.E = edgesOf(p);
  std::vector<float> alpha((size_t)in.w * in.h); for (size_t i = 0; i < alpha.size(); i++) alpha[i] = in.srcRGBA[4 * i + 3];
  S.g = buildBand(prepareContours(alpha.data(), in.w, in.h, p), p);
  S.ps = buildPaths(S.g, p, in.bufToLayer);
  S.vis = visibleIntervals(S.ps, p);
  S.base.assign(S.ps.paths.size(), 0); for (int j : S.ps.order) { S.base[j] = S.Ltot; S.Ltot += S.ps.paths[j].L; }
  for (const auto& l : S.g.nearEdge) S.rows.add(l, 0);
  for (const auto& l : S.g.farEdge) S.rows.add(l, 1);
  if (!S.vis.all) {
    // per contour: its pieces stroked by R to both sides, then shown on the border's side of that contour only ("outside" =
    // the fill covers the line: W3C SVG Strokes 2.2, AE's stroke under a fill); the band B takes away what lies beyond its
    // edges. Ribs to both sides plus whole end discs are exactly the area a disc sweeps along the piece, so a piece that gets
    // longer or wider only ever gains (a line drawn to one side only does not have this: its ends lose area at corners).
    // (+ 1: the band is tucked half a pixel under the source)
    const double r = S.E.Dn * S.E.Df < 0 ? S.E.R + 1 : S.E.R;
    std::vector<Loops> K(S.g.contours.size()); Loops all;
    for (const Interval& I : S.vis.iv) { const Path& P = S.ps.paths[I.path];
      const Loops q = strokePiece(P, shapeOf(I, p, P.L), r, p.join, p.miterLimit, p.cap); Loops& o = K[P.contour]; o.insert(o.end(), q.begin(), q.end()); }
    for (size_t k = 0; k < K.size(); k++) if (!K[k].empty()) { const Loops q = clipLoops(K[k], nearEdgeOf(S.g, (int)k), (S.g.sigma < 0) == (S.g.outer[k] != 0)); all.insert(all.end(), q.begin(), q.end()); }
    for (const auto& l : uniteLoops(all)) S.rows.add(l, 2);
  }
  S.rows.build(in.h, brute);
  for (const Edge& e : S.rows.edges) S.edgeBox.insert(S.edgeBox.end(), { std::min(e.ax, e.bx), std::min(e.ay, e.by), std::max(e.ax, e.bx), std::max(e.ay, e.by) });
  S.edgeGrid.build(S.edgeBox, 1.0, in.w, in.h, 16, brute);
  if (p.fill == Fill::Along) {
    if (S.vis.all) for (size_t j = 0; j < S.ps.paths.size(); j++) colorSegs(S.ps.paths[j], Interval{ (int)j, 0, S.ps.paths[j].L, EndKind::Trim, EndKind::Trim, true }, S.segs);
    else for (const Interval& I : S.vis.iv) colorSegs(S.ps.paths[I.path], I, S.segs);
    std::vector<double> box; for (const ColorSeg& q : S.segs) box.insert(box.end(), { std::min(q.ax, q.bx), std::min(q.ay, q.by), std::max(q.ax, q.bx), std::max(q.ay, q.by) });
    S.reach = S.E.R + 0.5 * S.E.W + 1; S.segGrid.build(box, S.reach, in.w, in.h, std::max(8.0, std::min(32.0, S.E.h)), brute);
  }
  return S;
}
} // namespace

Loops prepareContours(const float* alpha, int w, int h, const Params2& p) {
  Loops S;
  for (const Loop& l : extractContours(alpha, w, h, p.threshold)) { Loop q = rdpClosed(l, 0.1); if (std::fabs(area(q)) > 0.25) S.push_back(std::move(q)); }
  if (p.smoothing > 0) for (auto& l : S) l = smoothClosed(l, p.smoothing * p.scale);
  if (p.join != Join::Round) for (auto& l : S) l = sharpenCorners(l, 2, 20);
  return S;
}

Image strokeLayer(const RenderInput& in, const Params2& p, bool brute) {
  Image im; im.w = in.w; im.h = in.h; im.px.assign((size_t)in.w * in.h * 4, 0.f);
  if (p.size <= 0 || p.strokeOpacity <= 0) return im;
  const Scene S = makeScene(in, p, brute);
  if (S.g.contours.empty() || S.E.W <= 0) return im;
  const bool solid = p.fill == Fill::Solid, all = S.vis.all;
  parallelRows(in.h, [&](int y) {
    double d2[3]; const double py = y + 0.5; RowEdges::Sweep sweep; sweep.start(S.rows, y, py, 3);
    for (int x = 0; x < in.w; x++) {
      const double px = x + 0.5; sweep.move(S.rows, px);
      d2[0] = d2[1] = d2[2] = INF;
      for (int i : S.edgeGrid.at(px, py)) { const Edge& e = S.rows.edges[i]; d2[e.id] = std::min(d2[e.id], segD2(px, py, e.ax, e.ay, e.bx, e.by)); }
      auto sd = [&](int id) { const double d = std::min(1.0, std::sqrt(d2[id])); return sweep.wind(id) != 0 ? -d : d; };
      double cov = bandFromSd(S.g, sd(0), sd(1)); if (cov > 0 && !all) cov = std::min(cov, strokeCoverage(sd(2), p.antialias));
      if (cov <= 0) continue;
      const RGBA c = solid ? p.color : lineColour(S, px, py);
      const double A = cov * c.a * p.strokeOpacity; float* o = &im.px[4 * ((size_t)y * in.w + x)];
      o[0] = (float)(c.r * A); o[1] = (float)(c.g * A); o[2] = (float)(c.b * A); o[3] = (float)A;
    }
  });
  return im;
}

void render(const RenderInput& in, const Params2& p, float* out) {
  const Image st = strokeLayer(in, p, false);
  const size_t n = (size_t)in.w * in.h;
  const double so = std::min(1.0, std::max(0.0, p.sourceOpacity));
  for (size_t i = 0; i < n; i++) {
    const float* s = &in.srcRGBA[4 * i]; const float* k = &st.px[4 * i];
    const double sa = s[3] * so, sr = s[0] * sa, sg = s[1] * sa, sb = s[2] * sa;   // premultiplied source
    double kr = k[0], kg = k[1], kb = k[2], ka = k[3];
    double R, G, Bc, A;
    if (p.composite == Composite::Behind) { R = sr + kr * (1 - sa); G = sg + kg * (1 - sa); Bc = sb + kb * (1 - sa); A = sa + ka * (1 - sa); }
    else {
      if (p.composite == Composite::Inside) { const double m = s[3]; kr *= m; kg *= m; kb *= m; ka *= m; }
      R = kr + sr * (1 - ka); G = kg + sg * (1 - ka); Bc = kb + sb * (1 - ka); A = ka + sa * (1 - ka);
    }
    float* o = &out[4 * i];
    if (A <= 0) { o[0] = o[1] = o[2] = o[3] = 0; continue; }
    o[0] = (float)(R / A); o[1] = (float)(G / A); o[2] = (float)(Bc / A); o[3] = (float)A;
  }
}

} // namespace fd2

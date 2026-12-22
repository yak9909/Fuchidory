// Fuchidory2 - the whole render (design 4.8 - 4.12)
#include "fd2_render.h"
#include "fd2_contour.h"
#include "fd2_stroke.h"
#include "fd2_trim.h"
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
  RowEdges rows; std::vector<double> edgeBox; BoxGrid edgeGrid;   // polygon edges (ids: 0 near, 1 far)
  TrimField tf; std::vector<std::vector<PieceShape>> shapes;      // trimming: places along the centre line, pieces per path
  std::vector<char> shown;                                        // per path: something of it is visible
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

// how far from its contour a piece can cover a point: a miter's tip lies past the border's width from its corner
double trimReach(const Scene& S) {
  return std::max(std::fabs(S.E.Dn), std::fabs(S.E.Df)) * (S.p.join == Join::Miter ? std::max(S.tf.rule.on ? 2.0 : 1.0, S.p.miterLimit) : 1.0) + 1.5;
}

// the paths the trimming is measured along where the corners are turned (round joins): a slanted side is traced as a fine
// zigzag (a few tenths of a pixel, turning 10 to 15 degrees every pixel or two), and each of its turns counted as a corner - at
// the border's width a side measured several times its length, unevenly, and the cut waved along it. The points within that
// noise of a straight line are left out (kept: the others' places among the traced points); how much room the border has
// (the medial measure) and the fill's side are still read from the contour as traced
const double TRACE_NOISE = 0.3;
PathSet straightened(PathSet S, double tol, std::vector<std::vector<int>>& kept) {
  kept.assign(S.paths.size(), {}); size_t at = 0;
  for (Path& P : S.paths) { std::vector<int>& K = kept[at++]; const int n = (int)(P.pts.size() / 2); for (int i = 0; i < n; i++) K.push_back(i); if (n < 4) continue;
    auto X = [&](int i) { return P.pts[2 * i % P.pts.size()]; }; auto Y = [&](int i) { return P.pts[(2 * i + 1) % P.pts.size()]; };
    int m = 0; double most = -1; for (int i = 1; i < n; i++) { const double d = std::hypot(X(i) - X(0), Y(i) - Y(0)); if (d > most) { most = d; m = i; } }
    std::vector<char> keep(n + 1, 0); keep[0] = keep[m] = keep[n] = 1; std::vector<std::pair<int, int>> todo = { { 0, m }, { m, n } };
    while (!todo.empty()) { const auto [a, b] = todo.back(); todo.pop_back(); if (b - a < 2) continue;
      const double ex = X(b) - X(a), ey = Y(b) - Y(a), l2 = ex * ex + ey * ey; double far = -1; int mid = a;
      for (int i = a + 1; i < b; i++) { const double t = l2 > 0 ? clampd(((X(i) - X(a)) * ex + (Y(i) - Y(a)) * ey) / l2, 0, 1) : 0, d = std::hypot(X(i) - X(a) - t * ex, Y(i) - Y(a) - t * ey); if (d > far) { far = d; mid = i; } }
      if (far > tol) { keep[mid] = 1; todo.push_back({ a, mid }); todo.push_back({ mid, b }); } }
    if (std::count(keep.begin(), keep.end() - 1, 1) < 3) continue;
    K.clear(); Loop q; for (int i = 0; i < n; i++) if (keep[i]) { K.push_back(i); q.push_back(X(i)); q.push_back(Y(i)); }
    P.pts = std::move(q); P.cum.assign(1, 0); const int c = (int)K.size();
    for (int i = 0; i < c; i++) P.cum.push_back(P.cum[i] + std::hypot(X((i + 1) % c) - X(i), Y((i + 1) % c) - Y(i))); P.L = P.cum[c]; }
  return S;
}

Scene makeScene(const RenderInput& in, const Params2& p, bool brute) {
  const bool turned = p.join == Join::Round && (p.trim || p.dash);
  Scene S; S.p = p; S.E = edgesOf(p);
  Loops layer, mapped;
  if (in.trace && mapLoops(layer = prepareLayerContours(*in.trace, p), in.trace->toBuf, mapped)) {
    S.g = buildBand(mapped, p); S.ps = buildPathsLayer(layer, in.trace->toBuf, p);
  } else {
    std::vector<float> alpha((size_t)in.w * in.h); for (size_t i = 0; i < alpha.size(); i++) alpha[i] = in.srcRGBA[4 * i + 3];
    S.g = buildBand(prepareContours(alpha.data(), in.w, in.h, p), p);
    S.ps = buildPaths(S.g, p, in.bufToLayer);
  }
  // trimming and dashes are measured on the border's centre line (spec 2026-12-16-fuchidory2-nearest-offset-trim.md):
  // each point of B belongs to its nearest contour point, and its place along the path is a length on that line
  S.tf.rule = cornerRuleOf(p); S.tf.turnInside = turned;
  TracedPaths traced; if (turned) { traced.S = S.ps; S.ps = straightened(std::move(S.ps), TRACE_NOISE, traced.kept); }
  S.tf.build(S.ps, S.g, S.E.Dc, S.E.R + 2, in.w, in.h, brute, p.medialMeasure ? &S.E : nullptr, turned ? &traced : nullptr); S.tf.join = p.join; S.tf.miterLimit = p.miterLimit;
  if (p.trim || p.dash) S.tf.widen(trimReach(S), in.w, in.h);
  S.vis = visibleIntervals(withCentreLengths(S.ps, S.tf.m), p);
  S.base.assign(S.ps.paths.size(), 0); for (int j : S.ps.order) { S.base[j] = S.Ltot; S.Ltot += S.ps.paths[j].L; }
  for (const auto& l : S.g.nearEdge) S.rows.add(l, 0);
  for (const auto& l : S.g.farEdge) S.rows.add(l, 1);
  S.shapes.assign(S.ps.paths.size(), {});
  for (const Interval& I : S.vis.iv) { S.shapes[I.path].push_back(shapeOf(I, p, S.tf.m[I.path].Lc)); if (p.cap == Cap::Round) S.tf.capDiscs(S.shapes[I.path].back()); }
  S.shown.assign(S.ps.paths.size(), 0); for (size_t j = 0; j < S.shapes.size(); j++) S.shown[j] = !S.shapes[j].empty();
  S.rows.build(in.h, brute);
  for (const Edge& e : S.rows.edges) S.edgeBox.insert(S.edgeBox.end(), { std::min(e.ax, e.bx), std::min(e.ay, e.by), std::max(e.ax, e.bx), std::max(e.ay, e.by) });
  S.edgeGrid.build(S.edgeBox, 1.0, in.w, in.h, 16, brute);
  if (p.fill == Fill::Along) {
    if (S.vis.all) for (size_t j = 0; j < S.ps.paths.size(); j++) colorSegs(S.ps.paths[j], Interval{ (int)j, 0, S.ps.paths[j].L, EndKind::Trim, EndKind::Trim, true }, S.segs);
    else for (const Interval& I : S.vis.iv) {   // (the colour's position is a length on the contour itself)
      const Path& P = S.ps.paths[I.path]; const TrimMeasure& M = S.tf.m[I.path]; Interval J = I;
      J.a = contourS(P, M, I.a); J.b = contourS(P, M, I.b); if (J.b < J.a) J.b = J.a; colorSegs(P, J, S.segs); }
    std::vector<double> box; for (const ColorSeg& q : S.segs) box.insert(box.end(), { std::min(q.ax, q.bx), std::min(q.ay, q.by), std::max(q.ax, q.bx), std::max(q.ay, q.by) });
    S.reach = S.E.R + 0.5 * S.E.W + 1; S.segGrid.build(box, S.reach, in.w, in.h, std::max(8.0, std::min(32.0, S.E.h)), brute);
  }
  return S;
}

// how much of the point the visible pieces cover: the stroke is what the pen sweeps along each visible piece (Skia, Lottie,
// AE, the AviUtl outline tracer's stamps along the contour; redraw's distance to the trimmed path), so where the reaches of
// two pieces overlap - separate parts close together, two sides of a notch - the point is covered by either. Each edge's
// reach is one-sided (away from the fill; at a concave corner up to the bisector with its neighbour, where both give the
// same place), so a line never passes through a thin part to the other side, and ends at the piece's own far edge (with
// the join's corner), so it never runs past its width where another part's border - maybe trimmed away - lies.
double trimCoverage(const Scene& S, double x, double y, double blur, std::vector<Place>& pl) {
  // one-sided: not past the near edge, towards the fill (1.5: the tuck under the source, smoothing; B cuts it there); the
  // search reaches a miter's tip, past the border's width from its corner
  const double reach = trimReach(S); double best = 0;
  S.tf.members(x, y, reach, S.E.Dn, S.g.sigma, 1.5, pl, &S.shown, [&](const Place& q) {
    if (S.g.sigma * (q.d - S.E.Dn) < -1.5) return false;
    best = std::max(best, pieceCoverage(S.shapes[q.path], q, S.tf.m[q.path].Lc, S.E.Dc, S.E.h, S.g.sigma, S.p.cap, blur));
    return best >= 1; });
  return best;
}
// the same with every path whole: how much of the point lies on the border at all, visible or trimmed away
double wholeCoverage(const Scene& S, double x, double y, double blur, std::vector<Place>& pl) {
  static const std::vector<PieceShape> whole{ PieceShape{ 0, 0, 0, 0, 0, 0, 0, true, 1 } };
  const double reach = trimReach(S); double best = 0;
  S.tf.members(x, y, reach, S.E.Dn, S.g.sigma, 1.5, pl, nullptr, [&](const Place& q) {
    if (S.g.sigma * (q.d - S.E.Dn) < -1.5) return false;
    best = std::max(best, pieceCoverage(whole, q, S.tf.m[q.path].Lc, S.E.Dc, S.E.h, S.g.sigma, S.p.cap, blur));
    return best >= 1; });
  return best;
}

// the visible share of the border within the pixel centred at (x, y): the mean over n x n parts of it. The place v jumps
// where two sides of the contour meet (a notch, a hole the border fills), and its rate there says nothing about how far the
// cut is, so one reading at the centre, faded by the rate, left such cuts jagged and put grey specks next to them (12/23).
// Each part fades over its own width only: a straight cut keeps its exact coverage. inside: the whole pixel is border
double trimShare(const Scene& S, double x, double y, bool inside, std::vector<Place>& pl) {
  if (!S.p.antialias) return trimCoverage(S, x, y, 0, pl);
  const int n = 4; double seen = 0, border = 0;
  for (int j = 0; j < n; j++) for (int i = 0; i < n; i++) {
    const double sx = x + (i + 0.5) / n - 0.5, sy = y + (j + 0.5) / n - 0.5, c = trimCoverage(S, sx, sy, 1.0 / n, pl);
    seen += c; border += inside || c >= 1 ? 1 : std::max(c, wholeCoverage(S, sx, sy, 1.0 / n, pl)); }
  return border > 0 ? seen / border : trimCoverage(S, x, y, 1, pl);
}

// the underlay at a point the source covers: the part of a fringe pixel the source leaves lies on the far side of the
// fill's edge, so the border is read there - half a pixel out from the point's nearest contour point, away from the fill -
// whatever bounds it there (the band, a cap, a trim or dash cut, another part's far edge). (An earlier trial read it at the
// point itself and at the contour point: a square cap's bottom side, lying on the fill's edge, got no underlay.)
// around(x, y): what the pixels around the point show (strokeLayer), 1 visible, 2 hidden, 3 both, 0 nothing known
template <class F> double underlayCoverage(const Scene& S, double x, double y, const F& around, std::vector<Place>& pl, std::vector<Place>& tmp) {
  if (S.vis.all) return 1;
  S.tf.places(x, y, 0, pl);
  double best = 0;
  for (const Place& q : pl) {
    double sx = q.fx + 0.5 * q.nx, sy = q.fy + 0.5 * q.ny;   // (the point right on the contour: along the edge's normal)
    if (q.dist > 1e-9) { const double s = q.d >= 0 ? 1 : -1, nx = s * (x - q.fx) / q.dist, ny = s * (y - q.fy) / q.dist; sx = q.fx + 0.5 * nx; sy = q.fy + 0.5 * ny; }
    const int k = around((int)std::floor(sx), (int)std::floor(sy));
    best = std::max(best, k == 1 ? 1.0 : k == 2 ? 0.0 : trimShare(S, sx, sy, false, tmp));
    if (best >= 1) return 1;
  }
  return best;
}
} // namespace

Loops prepareContours(const float* alpha, int w, int h, const Params2& p) {
  Loops S;
  for (const Loop& l : extractContours(alpha, w, h, p.threshold)) { Loop q = rdpClosed(l, 0.1); if (std::fabs(area(q)) > 0.25) S.push_back(std::move(q)); }
  if (p.smoothing > 0) for (auto& l : S) l = smoothClosed(l, p.smoothing * p.scale);
  if (p.join != Join::Round) for (auto& l : S) l = sharpenCorners(l, 2, 20);
  return S;
}

// (tracing's own sizes - the 0.1 px thinning, the corner rebuild's window - are the picture's px; what the user sets, and the
// smallest loop, layer px)
Loops prepareLayerContours(const LayerTrace& T, const Params2& p) {
  Loops S;
  for (const Loop& l : extractContours(T.alpha, T.w, T.h, p.threshold)) { Loop q = rdpClosed(l, 0.1); if (std::fabs(area(q)) > 0.25 * T.px * T.px) S.push_back(std::move(q)); }
  if (p.smoothing > 0) for (auto& l : S) l = smoothClosed(l, p.smoothing * T.px);
  if (p.join != Join::Round) for (auto& l : S) l = sharpenCorners(l, 2, 20);
  for (auto& l : S) for (size_t i = 0; i + 1 < l.size(); i += 2) { l[i] = l[i] / T.px + T.ox; l[i + 1] = l[i + 1] / T.px + T.oy; }
  return S;
}

bool mapLoops(const Loops& L, const Mat3& H, Loops& out) {
  out.clear();
  for (const Loop& l : L) {
    Loop q(l.size());
    for (size_t i = 0; i + 1 < l.size(); i += 2) if (!project(H, l[i], l[i + 1], q[i], q[i + 1]) || !(std::fabs(q[i]) < 1e6) || !(std::fabs(q[i + 1]) < 1e6)) return false;
    if ((area(q) > 0) != (area(l) > 0)) q = revPts(q);
    out.push_back(std::move(q));
  }
  return true;
}

Image strokeLayer(const RenderInput& in, const Params2& p, bool brute) {
  Image im; im.w = in.w; im.h = in.h; im.px.assign((size_t)in.w * in.h * 4, 0.f);
  if (p.size <= 0 || p.strokeOpacity <= 0) return im;
  const Scene S = makeScene(in, p, brute);
  if (S.g.contours.empty() || S.E.W <= 0) return im;
  const bool solid = p.fill == Fill::Solid, all = S.vis.all;
  // the underlay: only behind, and only where the border touches the fill (no gap of `distance` between them)
  const bool under = p.underlay && p.composite == Composite::Behind && S.g.sigma > 0 && S.E.Dn <= 1e-9;
  const double so = std::min(1.0, std::max(0.0, p.sourceOpacity));
  // the band, then - trimmed - whether the centre of each of its pixels is on a visible piece (1), a hidden one (0) or, on the
  // band's own edge, outside the border (2): where a pixel and the eight around it agree no cut passes through it; the others
  // are divided. (Dashes or gaps finer than 2 px could slip between the centres: then every pixel is divided)
  std::vector<float> band((size_t)in.w * in.h); std::vector<char> state;
  parallelRows(in.h, [&](int y) {
    double d2[2]; const double py = y + 0.5; RowEdges::Sweep sweep; sweep.start(S.rows, y, py, 2);
    for (int x = 0; x < in.w; x++) {
      const double px = x + 0.5; sweep.move(S.rows, px);
      d2[0] = d2[1] = INF;
      for (int i : S.edgeGrid.at(px, py)) { const Edge& e = S.rows.edges[i]; d2[e.id] = std::min(d2[e.id], segD2(px, py, e.ax, e.ay, e.bx, e.by)); }
      auto sd = [&](int id) { const double d = std::min(1.0, std::sqrt(d2[id])); return sweep.wind(id) != 0 ? -d : d; };
      band[(size_t)y * in.w + x] = (float)bandFromSd(S.g, sd(0), sd(1));
    }
  });
  const bool fine = p.dash && std::min(p.dashLen, p.gapLen) * p.scale < 2, look = !all && p.antialias && !fine;
  if (look) {
    state.assign((size_t)in.w * in.h, 2);
    parallelRows(in.h, [&](int y) {
      std::vector<Place> pl;
      for (int x = 0; x < in.w; x++) { const size_t i = (size_t)y * in.w + x; if (band[i] <= 0) continue;
        if (trimCoverage(S, x + 0.5, y + 0.5, 0, pl) > 0) state[i] = 1; else if (band[i] >= 1 || wholeCoverage(S, x + 0.5, y + 0.5, 0, pl) > 0) state[i] = 0; }
    });
  }
  auto around = [&](int x, int y) { int k = 0; if (!look) return k;
    for (int v = std::max(0, y - 1); v <= std::min(in.h - 1, y + 1); v++) for (int u = std::max(0, x - 1); u <= std::min(in.w - 1, x + 1); u++) { const char c = state[(size_t)v * in.w + u]; if (c != 2) k |= c ? 1 : 2; }
    return k; };
  parallelRows(in.h, [&](int y) {
    const double py = y + 0.5; std::vector<Place> pl, foot;
    for (int x = 0; x < in.w; x++) {
      const double px = x + 0.5; double cov = band[(size_t)y * in.w + x];
      if (cov > 0 && !all) {
        const int k = around(x, y); if (k == 0 || k == 3) cov *= trimShare(S, px, py, cov >= 1, pl); else if (k == 2) cov = 0;
      }
      if (under && cov < 1) {
        // the source covers a of the pixel; the border fills the rest (1 - a). With the source's opacity so the composite
        // keeps (1 - a) for the border: k (1 - a so) = u (1 - a), so where the source covers the whole pixel nothing shows
        // through its opacity but the background, as without the underlay
        const double a = in.srcRGBA[4 * ((size_t)y * in.w + x) + 3], rest = 1 - a * so;
        if (a > 0 && a < 1 && rest > 1e-9) cov = std::max(cov, std::min(1.0, underlayCoverage(S, px, py, around, pl, foot) * (1 - a) / rest));
      }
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

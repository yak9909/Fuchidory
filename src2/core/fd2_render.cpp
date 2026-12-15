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

// a primitive of the stroke with what it belongs to
struct Tagged { Prim q; int contour, path; bool blur; };

struct Scene {
  Params2 p; BandGeom g; PathSet ps; Visible vis; Edges E;
  std::vector<Tagged> piece, full;               // visible pieces' primitives; every path whole (closed, butt)
  std::vector<std::vector<int>> fullOfContour;   // indices into full, per contour
  BoxGrid pieceGrid, fullGrid, edgeGrid;
  RowEdges rows; std::vector<double> edgeBox;    // polygon edges (ids: 0 near, 1 far, 2 + 2k near_k, 3 + 2k far_k)
  std::vector<double> base; double Ltot = 0;
  int nIds = 0; double colorReach = 0;
  std::vector<PieceShape> shapes;                // the visible pieces with their cap rules
  double diag = 0;                               // the buffer's diagonal (no search goes farther)
};

void boxesOf(const std::vector<Tagged>& v, std::vector<double>& b) { b.clear(); for (const auto& t : v) b.insert(b.end(), { t.q.bbox[0], t.q.bbox[1], t.q.bbox[2], t.q.bbox[3] }); }

// the residue shows where the whole centerline's nearest point lies on a visible inner line (caps excluded: a residue pixel
// next to a cap's zone could sit beyond the cap's round tip)
bool visibleAt(const Scene& S, int path, double s) {
  const double L = S.ps.paths[path].L;
  for (const PieceShape& I : S.shapes) if (I.path == path && !I.ellipse && ((s >= I.ia && s <= I.ib) || (s + L >= I.ia && s + L <= I.ib))) return true;
  return false;
}

// the colour of contour k's stroke at (x, y) from the candidates cand (indices into list), with its weight distance
RGBA contourColor(const Scene& S, const std::vector<Tagged>& list, const std::vector<int>& cand, double x, double y, double& dOut) {
  const Params2& p = S.p; dOut = INF;
  thread_local std::vector<int> paths; thread_local std::vector<std::vector<NearSeg>> near; thread_local std::vector<char> blur;   // reused
  paths.clear(); blur.clear(); for (auto& v : near) v.clear();
  for (int i : cand) { const Tagged& t = list[i];
    if (t.q.kind == PrimKind::Disk) continue;   // (no join discs are built any more; kept for safety)
    const StrokeSample r = evalPrim(t.q, x, y);
    size_t k = 0; while (k < paths.size() && paths[k] != t.path) k++;
    if (k == paths.size()) { paths.push_back(t.path); if (near.size() < paths.size()) near.emplace_back(); blur.push_back(0); }
    near[k].push_back({ r.sd, r.s }); if (t.blur) blur[k] = 1; dOut = std::min(dOut, r.sd); }
  if (paths.empty()) return p.fill == Fill::Solid ? p.color : gradientAt(p, 0);
  if (p.fill == Fill::Solid) return p.color;
  double wsum = 0, r = 0, g = 0, b = 0, a = 0; const double tau = std::max(1e-6, 0.15 * S.E.W);
  for (size_t k = 0; k < paths.size(); k++) {
    double dm = INF; for (const auto& n : near[k]) dm = std::min(dm, n.d);
    const Path& P = S.ps.paths[paths[k]];
    RGBA c;
    // (whole: s past the path's start point wraps back first (s is in [0, 2L); s == L stays the end), so it stays in this
    // path's stretch of the whole gradient)
    if (p.gradWhole) { std::vector<NearSeg> sh = near[k]; for (auto& n : sh) { const double s = n.s > P.L ? n.s - P.L : n.s; n.s = s + S.base[paths[k]]; } c = pathColor(p, sh, S.Ltot, S.E.W, false, false); }
    else c = pathColor(p, near[k], P.L, S.E.W, false, blur[k] != 0);
    // (the weight falls to 0 at 0.5 W from the nearest part, smoothly: farther paths do not count)
    const double fall = std::max(0.0, 1 - (dm - dOut) / (0.5 * std::max(1e-6, S.E.W)));
    const double w = std::exp(-(dm - dOut) / tau) * fall * fall;
    if (w <= 0) continue;
    r += c.r * w; g += c.g * w; b += c.b * w; a += c.a * w; wsum += w;
  }
  return { (float)(r / wsum), (float)(g / wsum), (float)(b / wsum), (float)(a / wsum) };
}

// the colour at (x, y) from the paths near it (`list`, binned in `grid`): within W of a path its colour; 2 W or more from
// every path (a shape too thin to have a centerline) the gradient's start colour; in between both, mixed smoothly.
// One search of a fixed square holds every item that can weigh in, so the result equals a full scan's
RGBA nearColour(const Scene& S, const std::vector<Tagged>& list, const BoxGrid& grid, double x, double y, std::vector<int>& cand) {
  const double W = std::max(1e-6, S.E.W);
  // on the line (the usual case) the pixel's own cell already holds every item within 1 + W (the grid's reach)
  cand = grid.at(x, y);
  double dm = INF; for (int i : cand) if (list[i].q.kind != PrimKind::Disk) dm = std::min(dm, evalPrim(list[i].q, x, y).sd);
  if (!(dm <= 0.5)) { grid.around(x, y, 3 * W + 1 + grid.cell, cand); dm = INF; for (int i : cand) if (list[i].q.kind != PrimKind::Disk) dm = std::min(dm, evalPrim(list[i].q, x, y).sd); }
  const RGBA c0 = gradientAt(S.p, 0);
  if (!(dm < 2 * W)) return c0;
  double dd; const RGBA c = contourColor(S, list, cand, x, y, dd);
  const double f = std::min(1.0, std::max(0.0, 2 - dm / W));   // 1 within W, 0 at 2 W
  if (f >= 1) return c;
  return { (float)(c0.r + (c.r - c0.r) * f), (float)(c0.g + (c.g - c0.g) * f), (float)(c0.b + (c.b - c0.b) * f), (float)(c0.a + (c.a - c0.a) * f) };
}

Scene makeScene(const RenderInput& in, const Params2& p, bool brute) {
  Scene S; S.p = p; S.E = edgesOf(p);
  std::vector<float> alpha((size_t)in.w * in.h); for (size_t i = 0; i < alpha.size(); i++) alpha[i] = in.srcRGBA[4 * i + 3];
  S.g = buildBand(prepareContours(alpha.data(), in.w, in.h, p), p);
  S.ps = buildPaths(S.g, p, in.bufToLayer);
  S.vis = visibleIntervals(S.ps, p);
  const double h = S.E.h;
  for (size_t j = 0; j < S.ps.paths.size(); j++) { S.base.push_back(0); }
  for (int j : S.ps.order) { S.base[j] = S.Ltot; S.Ltot += S.ps.paths[j].L; }
  // primitives
  S.fullOfContour.assign(S.g.contours.size(), {});
  for (size_t j = 0; j < S.ps.paths.size(); j++) {
    const Path& P = S.ps.paths[j]; Params2 q = p; q.cap = Cap::Butt;
    const PieceShape sh = shapeOf(Interval{ (int)j, 0, P.L, EndKind::Trim, EndKind::Trim, true }, q);
    for (const Prim& pr : buildPrims(P, sh, h, Cap::Butt, 0.5)) { S.fullOfContour[P.contour].push_back((int)S.full.size()); S.full.push_back({ pr, P.contour, (int)j, true }); }
  }
  if (!S.vis.all) for (const Interval& I : S.vis.iv) {
    const Path& P = S.ps.paths[I.path]; const PieceShape sh = shapeOf(I, p); const bool blur = I.closed || (I.a < P.L && I.b > P.L);
    S.shapes.push_back(sh);
    for (const Prim& pr : buildPrims(P, sh, h, p.cap, 0.5)) S.piece.push_back({ pr, P.contour, I.path, blur });
  }
  S.colorReach = 1 + (p.fill == Fill::Along ? S.E.W : 0); S.diag = std::hypot((double)in.w, (double)in.h) + S.E.W;
  std::vector<double> boxes; const double cell = std::max(8.0, std::min(64.0, 2 * h));
  boxesOf(S.piece, boxes); S.pieceGrid.build(boxes, S.colorReach, in.w, in.h, cell, brute);
  boxesOf(S.full, boxes); S.fullGrid.build(boxes, S.colorReach, in.w, in.h, cell, brute);
  // the edge polygons
  // (per-contour ranges only matter when trimming or dashing)
  const size_t K = S.g.contours.size(); S.nIds = S.vis.all ? 2 : (int)(2 + 2 * K);
  for (const auto& l : S.g.nearEdge) S.rows.add(l, 0);
  for (const auto& l : S.g.farEdge) S.rows.add(l, 1);
  if (!S.vis.all) for (size_t k = 0; k < K; k++) { for (const auto& l : S.g.nearEdgeK[k]) S.rows.add(l, (int)(2 + 2 * k)); for (const auto& l : S.g.farEdgeK[k]) S.rows.add(l, (int)(3 + 2 * k)); }
  S.rows.build(in.h, brute);
  for (const Edge& e : S.rows.edges) S.edgeBox.insert(S.edgeBox.end(), { std::min(e.ax, e.bx), std::min(e.ay, e.by), std::max(e.ax, e.bx), std::max(e.ay, e.by) });
  S.edgeGrid.build(S.edgeBox, 1.0, in.w, in.h, 16, brute);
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
  const size_t K = S.g.contours.size();
  parallelRows(in.h, [&](int y) {
    std::vector<double> d2(S.nIds, INF); std::vector<int> touched, cand, ks; std::vector<int> stamp(K, -1);
    const double py = y + 0.5;
    RowEdges::Sweep sweep; sweep.start(S.rows, y, py, S.nIds);
    const bool solid = p.fill == Fill::Solid;
    for (int x = 0; x < in.w; x++) {
      const double px = x + 0.5;
      sweep.move(S.rows, px);
      for (int id : touched) d2[id] = INF; touched.clear();
      for (int i : S.edgeGrid.at(px, py)) { const Edge& e = S.rows.edges[i]; const double v = segD2(px, py, e.ax, e.ay, e.bx, e.by);
        if (v < d2[e.id]) { if (d2[e.id] == INF) touched.push_back(e.id); d2[e.id] = v; } }
      auto sd = [&](int id) { const double d = std::min(1.0, std::sqrt(d2[id])); return sweep.wind(id) != 0 ? -d : d; };
      const double B = bandFromSd(S.g, sd(0), sd(1)); if (B <= 0) continue;
      double cov = 0, wsum = 0, r = 0, g = 0, b = 0, a = 0; const double tau = std::max(1e-6, 0.15 * S.E.W);
      if (S.vis.all && solid) { cov = B; r = p.color.r; g = p.color.g; b = p.color.b; a = p.color.a; wsum = 1; }
      else if (S.vis.all) {
        cov = B;
        const RGBA c = nearColour(S, S.full, S.fullGrid, px, py, cand); r = c.r; g = c.g; b = c.b; a = c.a; wsum = 1;
      } else {
        // the contours that can have a range here: a crossing of their edge polygons in this row around x, or an edge
        // within 1 px (anywhere else both of a contour's edges are > 1 px away and its winding is 0: B_k = 0)
        ks.clear();
        for (int id : sweep.rowIds) if (id >= 2 && px >= sweep.lo[id] - 1 && px <= sweep.hi[id] + 1) { const int k = (id - 2) / 2; if (stamp[k] != x) { stamp[k] = x; ks.push_back(k); } }
        for (int id : touched) if (id >= 2 && d2[id] < 1) { const int k = (id - 2) / 2; if (stamp[k] != x) { stamp[k] = x; ks.push_back(k); } }
        std::sort(ks.begin(), ks.end());
        const std::vector<int>& pc = S.pieceGrid.at(px, py); const std::vector<int>& fc = S.fullGrid.at(px, py);
        for (int kk : ks) {
          const size_t k = (size_t)kk;
          const double sk = S.g.outer[k] ? 1 : -1;
          const double Bk = std::min(B, bandFromSd(S.g, sd((int)(2 + 2 * k)), sd((int)(3 + 2 * k)), sk)); if (Bk <= 0) continue;
          double covk; RGBA ck; double dk;
          if (S.ps.emptyContour[k]) {
            covk = S.vis.emptyShown[k] ? Bk : 0; if (covk <= 0) continue;
            // (no centerline of its own: the colour of the nearest paths, as without trimming)
            if (solid) ck = p.color; else ck = nearColour(S, S.full, S.fullGrid, px, py, cand);
            dk = 0;
          } else {
            double sdS = INF, sdF = INF;
            for (int i : pc) if (S.piece[i].contour == (int)k) sdS = std::min(sdS, evalPrim(S.piece[i].q, px, py).sd);
            for (int i : fc) if (S.full[i].contour == (int)k) sdF = std::min(sdF, evalPrim(S.full[i].q, px, py).sd);
            const double Sk = std::min(strokeCoverage(sdS, p.antialias), Bk), Fk = std::min(strokeCoverage(sdF, p.antialias), Bk), res = Bk - Fk;
            covk = Sk; bool fromFull = false;
            if (res > 0) {
              // the residue (design 4.8): shown where the nearest point of the whole centerline is visible
              double best = INF; int bp = -1; double bs = 0;
              for (int i : S.fullOfContour[k]) { const StrokeSample q = evalPrim(S.full[i].q, px, py); if (q.sd < best) { best = q.sd; bp = S.full[i].path; bs = q.s; } }
              if (bp >= 0 && visibleAt(S, bp, bs)) { covk += res; fromFull = Sk <= 0; }
            }
            covk = std::min(covk, Bk);   // the stroke never leaves its range
            if (covk <= 0) continue;
            if (solid) { cov = std::max(cov, covk); r += p.color.r * covk; g += p.color.g * covk; b += p.color.b * covk; a += p.color.a * covk; wsum += covk; continue; }
            cand.clear();
            if (!fromFull) { for (int i : pc) if (S.piece[i].contour == (int)k) cand.push_back(i);
              double dm = INF; for (int i : cand) dm = std::min(dm, evalPrim(S.piece[i].q, px, py).sd);
              if (!(dm <= 0.5)) fromFull = true; }
            if (fromFull) { cand = S.fullOfContour[k]; ck = contourColor(S, S.full, cand, px, py, dk); }
            else ck = contourColor(S, S.piece, cand, px, py, dk);
          }
          cov = std::max(cov, covk);
          const double w = covk * std::exp(-std::max(0.0, dk) / tau);
          r += ck.r * w; g += ck.g * w; b += ck.b * w; a += ck.a * w; wsum += w;
        }
      }
      if (cov <= 0 || wsum <= 0) continue;
      const double A = cov * (a / wsum) * p.strokeOpacity;
      float* o = &im.px[4 * ((size_t)y * in.w + x)];
      o[0] = (float)(r / wsum * A); o[1] = (float)(g / wsum * A); o[2] = (float)(b / wsum * A); o[3] = (float)A;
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

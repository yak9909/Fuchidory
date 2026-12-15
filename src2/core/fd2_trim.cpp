// Fuchidory2 - where a point of the border lies along its path (spec 2026-12-16-fuchidory2-nearest-offset-trim.md)
#include "fd2_trim.h"
#include "fd2_contour.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace fd2 {

namespace {
const double PI = 3.14159265358979323846;
// an offset by d (signed, + away from the fill) at a corner turning th (+ where it opens away from the fill):
// opening to that side it gains an arc, else each edge next to it loses |d| tan(|th| / 2) (Nehab 2020 eq. 9, 10)
inline double arcOf(double d, double th) { return d * th > 0 ? std::fabs(d) * std::fabs(th) : 0; }
inline double cutOf(double d, double th) { return d * th < 0 ? std::fabs(d) * std::tan(std::fabs(th) / 2) : 0; }
inline void edgeDir(const Path& P, int j, double& tx, double& ty, double& l) {
  const int n = (int)(P.pts.size() / 2), k = (j + 1) % n;
  const double dx = P.pts[2 * k] - P.pts[2 * j], dy = P.pts[2 * k + 1] - P.pts[2 * j + 1]; l = hyp(dx, dy);
  tx = l > 0 ? dx / l : 1; ty = l > 0 ? dy / l : 0;
}
} // namespace

TrimMeasure measureOf(const Path& P, const BandGeom& g, double dc) {
  TrimMeasure m; const int n = (int)(P.pts.size() / 2); if (n < 2) { m.Lc = 1e-6; return m; }
  std::vector<double> tx(n), ty(n), l(n);
  int jl = 0; for (int j = 0; j < n; j++) { edgeDir(P, j, tx[j], ty[j], l[j]); if (l[j] > l[jl]) jl = j; }
  {  // the side away from the fill: a hair off the middle of the longest edge
    const double mx = P.pts[2 * jl] + tx[jl] * l[jl] / 2, my = P.pts[2 * jl + 1] + ty[jl] * l[jl] / 2;
    m.side = insideLoops(g.contours, mx + 0.05 * ty[jl], my - 0.05 * tx[jl]) ? -1 : 1;
  }
  m.th.assign(n, 0);
  for (int i = 0; i < n; i++) { const int a = (i - 1 + n) % n;
    const double cr = tx[a] * ty[i] - ty[a] * tx[i], dt = tx[a] * tx[i] + ty[a] * ty[i];
    const double ang = std::min(PI - 1e-4, std::atan2(std::fabs(cr), dt));
    const double nx = m.side * ty[a], ny = -m.side * tx[a];   // the incoming edge's normal away from the fill
    m.th[i] = (tx[i] * nx + ty[i] * ny < 0 ? 1 : -1) * ang; }
  m.ex.resize(n); m.ey.resize(n); for (int j = 0; j < n; j++) { m.ex[j] = P.pts[2 * j]; m.ey[j] = P.pts[2 * j + 1]; }
  m.tx = tx; m.ty = ty; m.l = l;
  m.Vs.assign(n, 0); m.Ve.assign(n, 0); m.dc = dc;
  for (int j = 0; j < n; j++) {
    m.Ve[j] = m.Vs[j] + std::max(0.0, l[j] - m.cutStart(j, dc) - m.cutEnd(j, dc));
    if (j + 1 < n) m.Vs[j + 1] = m.Ve[j] + arcOf(dc, m.th[j + 1]);
  }
  m.Lc = std::max(1e-6, m.Ve[n - 1] + arcOf(dc, m.th[0]));
  return m;
}

// Where edge j's offset by d meets the next (previous) edge's offset at a concave corner. An edge between two concave
// corners that is shorter than its cuts is gone at that offset (the traced contour's half-pixel chamfers, a curve tighter
// than d): its neighbours' offsets meet each other instead, as the offset curve itself does.
// (Merging only ever makes the cut longer; it stops where it would not - the edges past a turn near half a circle meet
// behind, a notch narrower than 2 d - and the parts beyond belong to other points by distance anyway.)
double TrimMeasure::cutEnd(int j, double d) const {
  const int n = (int)l.size(); int k = (j + 1) % n; if (cutOf(d, th[k]) <= 0) return 0;
  const double ajx = ex[j] + d * side * ty[j], ajy = ey[j] - d * side * tx[j];
  double a = l[j] - cutOf(d, th[k]), turn = std::fabs(th[k]);
  for (int step = 0; step < 64; step++) {
    const int k1 = (k + 1) % n; if (k1 == j || cutOf(d, th[k1]) <= 0) break;
    {  // is edge k gone at this offset: does j's offset reach past k's own end cut?
      const double akx = ex[k] + d * side * ty[k], aky = ey[k] - d * side * tx[k], cr = tx[j] * ty[k] - ty[j] * tx[k];
      if (std::fabs(cr) < 1e-12) break;
      const double qx = akx - ajx, qy = aky - ajy, b = (qx * ty[j] - qy * tx[j]) / cr;
      if (b <= l[k] - cutOf(d, th[k1])) break;
    }
    if (turn + std::fabs(th[k1]) > PI - 0.05) break;
    const double akx = ex[k1] + d * side * ty[k1], aky = ey[k1] - d * side * tx[k1], cr = tx[j] * ty[k1] - ty[j] * tx[k1];
    if (std::fabs(cr) < 1e-12) break;
    const double qx = akx - ajx, qy = aky - ajy, a1 = (qx * ty[k1] - qy * tx[k1]) / cr;
    if (a1 > a) break;
    a = a1; turn += std::fabs(th[k1]); k = k1;   // edge k is gone: j meets k1
  }
  return std::max(0.0, l[j] - a);
}
double TrimMeasure::cutStart(int j, double d) const {
  const int n = (int)l.size(); int k = (j - 1 + n) % n; if (cutOf(d, th[j]) <= 0) return 0;
  const double ajx = ex[j] + d * side * ty[j], ajy = ey[j] - d * side * tx[j];
  double b = cutOf(d, th[j]), turn = std::fabs(th[j]);
  for (int step = 0; step < 64; step++) {
    const int k0 = (k - 1 + n) % n; if (k0 == j || cutOf(d, th[k]) <= 0) break;
    {  // is edge k gone: does j's offset (going back) reach past k's own start cut?  (ak + a tk = aj + b tj)
      const double akx = ex[k] + d * side * ty[k], aky = ey[k] - d * side * tx[k], cr = tx[k] * ty[j] - ty[k] * tx[j];
      if (std::fabs(cr) < 1e-12) break;
      const double qx = ajx - akx, qy = ajy - aky, a = (qx * ty[j] - qy * tx[j]) / cr;
      if (a >= cutOf(d, th[k])) break;
    }
    if (turn + std::fabs(th[k]) > PI - 0.05) break;
    const double akx = ex[k0] + d * side * ty[k0], aky = ey[k0] - d * side * tx[k0], cr = tx[k0] * ty[j] - ty[k0] * tx[j];
    if (std::fabs(cr) < 1e-12) break;
    const double qx = ajx - akx, qy = ajy - aky, b0 = (qx * ty[k0] - qy * tx[k0]) / cr;
    if (b0 < b) break;
    b = b0; turn += std::fabs(th[k]); k = k0;
  }
  return std::max(0.0, b);
}

PathSet withCentreLengths(const PathSet& S, const std::vector<TrimMeasure>& m) {
  PathSet o = S; for (size_t j = 0; j < o.paths.size(); j++) o.paths[j].L = m[j].Lc; return o;
}

double contourS(const Path& P, const TrimMeasure& m, double v) {
  const int n = (int)m.Vs.size(); if (n == 0) return 0;
  double wrap = 0; while (v >= m.Lc && m.Lc > 0) { v -= m.Lc; wrap += P.L; } if (v < 0) v = 0;
  const int j = std::max(0, (int)(std::upper_bound(m.Vs.begin(), m.Vs.end(), v) - m.Vs.begin()) - 1);
  double s = v <= m.Ve[j] ? P.cum[j] + m.cutStart(j, m.dc) + (v - m.Vs[j]) : P.cum[j + 1];   // past Ve: on the arc of vertex j + 1
  s = std::min(s, P.cum[j + 1]);
  return s + wrap;
}

void TrimField::build(const PathSet& S, const BandGeom& g, double dcIn, double reachIn, int w, int h, bool brute) {
  ps = &S; dc = dcIn; reach = reachIn; m.clear(); segPath.clear(); segEdge.clear();
  std::vector<double> box;
  for (size_t p = 0; p < S.paths.size(); p++) { const Path& P = S.paths[p]; m.push_back(measureOf(P, g, dc));
    const int n = (int)(P.pts.size() / 2);
    for (int j = 0; j < n; j++) { const int k = (j + 1) % n; segPath.push_back((int)p); segEdge.push_back(j);
      box.insert(box.end(), { std::min(P.pts[2 * j], P.pts[2 * k]), std::min(P.pts[2 * j + 1], P.pts[2 * k + 1]), std::max(P.pts[2 * j], P.pts[2 * k]), std::max(P.pts[2 * j + 1], P.pts[2 * k + 1]) }); } }
  grid.build(box, reach, w, h, 16, brute);
}

Place TrimField::placeOn(int seg, double x, double y) const {
  const int p = segPath[seg], j = segEdge[seg]; const Path& P = ps->paths[p]; const TrimMeasure& M = m[p];
  const int n = (int)(P.pts.size() / 2), k = (j + 1) % n;
  double tx, ty, l; edgeDir(P, j, tx, ty, l);
  const double ax = P.pts[2 * j], ay = P.pts[2 * j + 1];
  const double t = l > 0 ? clampd(((x - ax) * tx + (y - ay) * ty), 0, l) : 0, fx = ax + tx * t, fy = ay + ty * t;
  Place q; q.path = p; q.dist = hyp(x - fx, y - fy); q.fx = fx; q.fy = fy; q.s = P.cum[j] + t;
  const double nx = M.side * ty, ny = -M.side * tx;   // away from the fill
  double tau = t, d;
  const bool atStart = t <= 1e-9, atEnd = t >= l - 1e-9;
  if ((atStart || atEnd) && q.dist > 1e-9) {
    // the nearest point is a vertex: in the corner's open side the point takes its place on the centre line's arc by angle
    const int i = atStart ? j : k, a = (i - 1 + n) % n; double ix, iy, il, ox, oy, ol; edgeDir(P, a, ix, iy, il); edgeDir(P, i, ox, oy, ol);
    const double n0x = M.side * iy, n0y = -M.side * ix, n1x = M.side * oy, n1y = -M.side * ox;
    const double wx = x - P.pts[2 * i], wy = y - P.pts[2 * i + 1];
    double sx = n0x + n1x, sy = n0y + n1y; if (hyp(sx, sy) < 1e-6) { sx = n0x; sy = n0y; }
    const double sg = wx * sx + wy * sy >= 0 ? 1 : -1; d = sg * q.dist;
    const double th = M.th[i];
    if (sg * th > 0) {
      const double ux = sg * n0x, uy = sg * n0y, phi = clampd(std::atan2(std::fabs(ux * wy - uy * wx), ux * wx + uy * wy), 0, std::fabs(th));
      const double v0 = M.Ve[a], hasArc = dc * th > 0;
      q.d = d; q.v = v0 + (hasArc ? std::fabs(dc) * phi : 0); q.rate = std::max(1e-3, hasArc ? std::fabs(dc) / q.dist : 0);
      if (i == 0 && q.v >= M.Lc) q.v -= M.Lc;
      return q;
    }
  } else d = (x - fx) * nx + (y - fy) * ny;
  // on the edge: one to one with the centre line, so a cut across a straight edge is square to it (as AE's cut of the offset
  // path); the edge offset by the point's own d is a little longer or shorter than the centre line's part at a concave end,
  // and a stretch next to the end takes it up, so the two edges meet in the same v on the bisector.
  const double c0 = M.cutStart(j, d), c1 = M.cutEnd(j, d), eff = l - c0 - c1, effC = M.Ve[j] - M.Vs[j];
  // (the stretch: three times the difference, at most half the edge - so the mapping changes smoothly with d too - eased in
  // and out so the cut bends smoothly; the rate stays within 1 +- 1/2 where the edge is long enough)
  const double c0c = M.cutStart(j, dc), d0 = c0c - c0, d1 = M.cutEnd(j, dc) - c1;
  const double z0 = std::min(3 * std::fabs(d0), eff / 2), z1 = std::min(3 * std::fabs(d1), eff / 2);
  q.d = d;
  if (eff > 1e-9) {
    const double r0 = z0 > 0 ? clampd((tau - c0) / z0, 0, 1) : 1, r1 = z1 > 0 ? clampd((l - c1 - tau) / z1, 0, 1) : 1;
    auto ease = [](double r) { return r * r * (3 - 2 * r); };
    q.v = M.Vs[j] + (tau - c0c) + d0 * (1 - ease(r0)) - d1 * (1 - ease(r1));
    q.rate = 1 - (z0 > 0 ? d0 * 6 * r0 * (1 - r0) / z0 : 0) - (z1 > 0 ? d1 * 6 * r1 * (1 - r1) / z1 : 0);
    q.v = clampd(q.v, M.Vs[j], M.Ve[j]); q.rate = std::max(1e-3, q.rate);
  } else { q.v = M.Vs[j] + 0.5 * effC; q.rate = 1e-3; }   // (the edge is gone at this offset)
  return q;
}

void TrimField::places(double x, double y, double slack, std::vector<Place>& out) const {
  out.clear(); thread_local std::vector<int> wide;
  const std::vector<int>* cand = &grid.at(x, y);
  auto segD = [&](int s) { const Path& P = ps->paths[segPath[s]]; const int n = (int)(P.pts.size() / 2), j = segEdge[s], k = (j + 1) % n;
    const double ax = P.pts[2 * j], ay = P.pts[2 * j + 1], dx = P.pts[2 * k] - ax, dy = P.pts[2 * k + 1] - ay, L2 = dx * dx + dy * dy;
    const double t = L2 > 0 ? clampd(((x - ax) * dx + (y - ay) * dy) / L2, 0, 1) : 0; return hyp(ax + dx * t - x, ay + dy * t - y); };
  double best = std::numeric_limits<double>::infinity();
  for (int s : *cand) best = std::min(best, segD(s));
  // every segment within best + slack must be among the candidates: search wider when the cell does not surely hold them
  for (double r = reach; segPath.size() && !(best + slack <= r);) { r *= 2; grid.around(x, y, r, wide); cand = &wide; best = std::numeric_limits<double>::infinity(); for (int s : *cand) best = std::min(best, segD(s)); if (r > 1e6) break; }
  if (best == std::numeric_limits<double>::infinity()) return;
  for (int s : *cand) if (segD(s) <= best + slack) out.push_back(placeOn(s, x, y));
  std::sort(out.begin(), out.end(), [](const Place& a, const Place& b) { return a.dist < b.dist; });
}

double pieceCoverage(const std::vector<PieceShape>& shapes, const Place& q, double Lc, double dc, double h, Cap cap, bool aa) {
  double best = 0; const double across = q.d - dc, r = q.rate;
  for (const PieceShape& S : shapes) {
    if (S.closed) return 1;
    const double hc = h * S.k;
    for (double off : { 0.0, Lc, -Lc }) {
      const double v = q.v + off;
      // the inner line (only a dot's own width limits it), then the caps in (v, distance from the centre line):
      // Rougier 2013, table 1
      double sd = std::max(S.ia - v, v - S.ib) / r; if (S.k < 1) sd = std::max(sd, std::fabs(across) - hc);
      for (int e = 0; e < 2; e++) {
        const double depth = e ? S.tipB - S.ib : S.ia - S.tipA, along = e ? v - S.ib : S.ia - v;
        if (depth <= 1e-9 || cap == Cap::Butt) continue;
        // (the cap reaches back over the inner line up to its other end, so the two join without an edge between them)
        double sc;
        if (cap == Cap::Square) sc = std::max((along - depth) / r, std::fabs(across) - hc);
        else { const double u = std::max(0.0, along) / depth, w = hc > 0 ? across / hc : 1e9; sc = (std::sqrt(u * u + w * w) - 1) * std::min(depth / r, hc); }
        sc = std::max(sc, (e ? S.ia - v : v - S.ib) / r);
        sd = std::min(sd, sc);
      }
      best = std::max(best, aa ? clampd(0.5 - sd, 0, 1) : (sd <= 0 ? 1.0 : 0.0));
      if (best >= 1) return 1;
    }
  }
  return best;
}

} // namespace fd2

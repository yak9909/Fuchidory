// Fuchidory2 - where a point of the border lies along its path (spec 2026-12-16-fuchidory2-nearest-offset-trim.md)
#include "fd2_trim.h"
#include "fd2_contour.h"
#include "fd2_parallel.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>

namespace fd2 {

namespace {
const double PI = 3.14159265358979323846;
// an offset by d (signed, + away from the fill) at a corner turning th (+ where it opens away from the fill):
// opening to that side it gains an arc (Nehab 2020 eq. 9, 10); else the edges next to it are cut (cutStart / cutEnd)
inline double arcOf(double d, double th) { return d * th > 0 ? std::fabs(d) * std::fabs(th) : 0; }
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
  m.tx = tx; m.ty = ty; m.l = l; m.buildWaves();
  m.Vs.assign(n, 0); m.Ve.assign(n, 0);
  auto lengths = [&](double d) {
    m.dc = d;
    for (int j = 0; j < n; j++) {
      m.Ve[j] = m.Vs[j] + std::max(0.0, l[j] - m.cutStart(j, d) - m.cutEnd(j, d));
      if (j + 1 < n) m.Vs[j + 1] = m.Ve[j] + arcOf(d, m.th[j + 1]);
    }
    return m.Ve[n - 1] + arcOf(d, m.th[0]);
  };
  m.Lc = lengths(dc);
  // a hole smaller than the border: its centre line closes up to nothing. Then it is measured where it is still 2 px long
  // (that offset depends on the contour alone, so the measure changes continuously with the size)
  const double Lmin = std::min(2.0, 0.5 * P.L);
  if (m.Lc < Lmin && dc != 0) {
    double lo = 0, hi = dc; for (int it = 0; it < 40; it++) { const double mid = (lo + hi) / 2; (lengths(mid) >= Lmin ? lo : hi) = mid; }
    m.Lc = lengths(lo);
  }
  m.Lc = std::max(1e-6, m.Lc);
  m.csC.resize(n); m.ceC.resize(n); for (int j = 0; j < n; j++) { m.csC[j] = m.cutStart(j, m.dc); m.ceC[j] = m.cutEnd(j, m.dc); }
  return m;
}

// Where the offsets by d of edges a and b meet: ta along a from its start, tb along b from its start.
bool TrimMeasure::meet(int a, int b, double d, double& ta, double& tb) const {
  const double cr = tx[a] * ty[b] - ty[a] * tx[b]; if (std::fabs(cr) < 1e-12) return false;
  const double qx = (ex[b] + d * side * ty[b]) - (ex[a] + d * side * ty[a]), qy = (ey[b] - d * side * tx[b]) - (ey[a] - d * side * tx[a]);
  ta = (qx * ty[b] - qy * tx[b]) / cr; tb = (qx * ty[a] - qy * tx[a]) / cr; return true;
}

// The offset's concave corners as the offset grows (to each side): every edge between two concave corners shrinks from
// both ends and is gone when they meet; from then on its neighbours meet each other - at that moment exactly where it
// vanished, so the cuts and the centre line's length change continuously with d (the edge events of a straight skeleton,
// taken in order). This is what the offset curve itself does with the traced contour's half-pixel chamfers and with a
// curve tighter than d. Not merged: a corner whose turn would reach half a circle (the edges meet behind; a notch
// narrower than 2 d - the points beyond belong to other parts by distance anyway); there the edge only shrinks to nothing.
void TrimMeasure::buildWaves() {
  const int n = (int)l.size();
  for (int s = 0; s < 2; s++) {
    const double sg = s ? -1 : 1;
    std::vector<int> prev(n), next(n), ver(n, 0); std::vector<char> alive(n, 1); std::vector<double> acc(n);   // acc[e]: the turn at e's end
    std::vector<char> cc(n);   // cc[e]: the corner at e's end is concave on this side
    prv[s].assign(n, {}); nxt[s].assign(n, {});
    for (int e = 0; e < n; e++) { prev[e] = (e - 1 + n) % n; next[e] = (e + 1) % n; acc[e] = std::fabs(th[next[e]]); cc[e] = sg * th[next[e]] < 0;
      nxt[s][e].push_back({ 0.0, next[e], cc[e] != 0 }); prv[s][next[e]].push_back({ 0.0, e, cc[e] != 0 }); }
    // when edge e is gone: its start meets its end (both corners concave)
    auto vanish = [&](int e, double t0) -> double {
      const int p = prev[e], q = next[e]; if (!cc[p] || !cc[e] || p == q) return -1;
      double a0, b0, a1, b1, c0, d0, c1, d1;
      if (!meet(p, e, sg * t0, a0, b0) || !meet(e, q, sg * t0, c0, d0) || !meet(p, e, sg * (t0 + 1), a1, b1) || !meet(e, q, sg * (t0 + 1), c1, d1)) return -1;
      const double f0 = c0 - b0, f1 = c1 - b1, sl = f1 - f0;   // the edge's length at t0 and t0 + 1 (linear in t)
      if (f0 <= 0) return t0; if (sl >= 0) return -1; return t0 - f0 / sl;
    };
    using Ev = std::pair<double, std::pair<int, int>>;
    std::priority_queue<Ev, std::vector<Ev>, std::greater<Ev>> pq;
    for (int e = 0; e < n; e++) { const double t = vanish(e, 0); if (t >= 0) pq.push({ t, { e, 0 } }); }
    while (!pq.empty()) {
      const Ev ev = pq.top(); pq.pop(); const double t = ev.first; const int e = ev.second.first;
      if (!alive[e] || ev.second.second != ver[e] || t > 1e4) continue;
      const int p = prev[e], q = next[e]; if (p == q || next[q] == p) continue;
      if (acc[p] + acc[e] > PI - 0.05) continue;   // (stays, shrunk to nothing)
      alive[e] = 0; next[p] = q; prev[q] = p; acc[p] += acc[e]; cc[p] = 1;
      nxt[s][p].push_back({ t, q, true }); prv[s][q].push_back({ t, p, true });
      for (int r : { p, q }) { ver[r]++; const double tr = vanish(r, t); if (tr >= 0) pq.push({ tr, { r, ver[r] } }); }
    }
  }
}
namespace {
const TrimMeasure::Link& linkAt(const std::vector<TrimMeasure::Link>& L, double t) {
  size_t i = 0; while (i + 1 < L.size() && L[i + 1].t <= t) i++; return L[i];
}
} // namespace
double TrimMeasure::cutEnd(int j, double d) const {
  if (d == 0) return 0; const Link& k = linkAt(nxt[d > 0 ? 0 : 1][j], std::fabs(d)); if (!k.cut) return 0;
  double ta, tb; if (!meet(j, k.e, d, ta, tb)) return 0; return std::max(0.0, l[j] - ta);
}
double TrimMeasure::cutStart(int j, double d) const {
  if (d == 0) return 0; const Link& k = linkAt(prv[d > 0 ? 0 : 1][j], std::fabs(d)); if (!k.cut) return 0;
  double ta, tb; if (!meet(k.e, j, d, ta, tb)) return 0; return std::max(0.0, tb);
}

void applyOffsets(TrimMeasure& m, const Path& P, const std::vector<double>& c) {
  const int n = (int)m.l.size(); if (n < 2 || (int)c.size() != n) return;
  m.cv = c; m.ks.assign(n, 0); m.csC.assign(n, 0); m.ceC.assign(n, 0); m.Vs.assign(n, 0); m.Ve.assign(n, 0);
  auto cut = [&](int i) { return c[i] * m.th[i] < 0 ? std::fabs(c[i]) * std::tan(std::fabs(m.th[i]) / 2) : 0.0; };
  for (int j = 0; j < n; j++) {
    const int k = (j + 1) % n;
    double cs = cut(j), ce = cut(k); const double l = m.l[j];
    if (cs + ce > l) { const double f = l / (cs + ce); cs *= f; ce *= f; }   // (the edge is gone at these offsets)
    m.csC[j] = cs; m.ceC[j] = ce;
    const double eff = l - cs - ce, len = eff > 1e-9 ? std::sqrt(eff * eff + (c[k] - c[j]) * (c[k] - c[j])) : 0.0;
    m.ks[j] = eff > 1e-9 ? len / eff : 0.0;
    m.Ve[j] = m.Vs[j] + len;
    if (j + 1 < n) m.Vs[j + 1] = m.Ve[j] + arcOf(c[k], m.th[k]);
  }
  m.Lc = std::max(1e-6, m.Ve[n - 1] + arcOf(c[0], m.th[0]));
  (void)P;
}

PathSet withCentreLengths(const PathSet& S, const std::vector<TrimMeasure>& m) {
  PathSet o = S; for (size_t j = 0; j < o.paths.size(); j++) { o.paths[j].Lref = o.paths[j].L; o.paths[j].L = m[j].Lc; } return o;
}

double contourS(const Path& P, const TrimMeasure& m, double v) {
  const int n = (int)m.Vs.size(); if (n == 0) return 0;
  double wrap = 0; while (v >= m.Lc && m.Lc > 0) { v -= m.Lc; wrap += P.L; } if (v < 0) v = 0;
  const int j = std::max(0, (int)(std::upper_bound(m.Vs.begin(), m.Vs.end(), v) - m.Vs.begin()) - 1);
  const double c0 = m.cv.empty() ? m.cutStart(j, m.dc) : m.csC[j], k = m.ks.empty() ? 1.0 : std::max(1e-9, m.ks[j]);
  double s = v <= m.Ve[j] ? P.cum[j] + c0 + (v - m.Vs[j]) / k : P.cum[j + 1];   // past Ve: on the arc of vertex j + 1
  s = std::min(s, P.cum[j + 1]);
  return s + wrap;
}

void TrimField::build(const PathSet& S, const BandGeom& g, double dcIn, double reachIn, int w, int h, bool brute, const Edges* E) {
  ps = &S; dc = dcIn; reach = reachIn; m.clear(); segPath.clear(); segEdge.clear();
  std::vector<double> box;
  for (size_t p = 0; p < S.paths.size(); p++) { const Path& P = S.paths[p]; m.push_back(measureOf(P, g, dc));
    const int n = (int)(P.pts.size() / 2);
    for (int j = 0; j < n; j++) { const int k = (j + 1) % n; segPath.push_back((int)p); segEdge.push_back(j);
      box.insert(box.end(), { std::min(P.pts[2 * j], P.pts[2 * k]), std::min(P.pts[2 * j + 1], P.pts[2 * k + 1]), std::max(P.pts[2 * j], P.pts[2 * k]), std::max(P.pts[2 * j + 1], P.pts[2 * k + 1]) }); } }
  grid.build(box, reach, w, h, 16, brute);
  if (!E) return;
  // the medial measure. rho at vertex i: the largest disc on the border's side touching the contour there (centre on the
  // normal u): the smallest |q - p|^2 / (2 (q - p).u) over the contour points q in front of it (Amenta et al.'s medial axis
  // from the curve points, as Pixar 2023 3.3 does), the edges sampled every pixel so a long edge next to a concave corner
  // counts near the corner too. The tracing's half-pixel noise is kept out: u from the points 2 px before and after along
  // the contour, and points within 2 px of the vertex left out.
  const double s = E->Df >= E->Dn ? 1 : -1, nearD = s * E->Dn, farD = s * E->Df;
  if (farD <= 0) return;
  for (size_t p = 0; p < S.paths.size(); p++) {
    const Path& P = S.paths[p]; TrimMeasure& M = m[p]; const int n = (int)(P.pts.size() / 2); if (n < 3) continue;
    auto at = [&](double sa, double& x, double& y) {   // the point at arc length sa (wrapping)
      sa = std::fmod(sa, P.L); if (sa < 0) sa += P.L;
      const int j = std::max(0, std::min(n - 1, (int)(std::upper_bound(P.cum.begin(), P.cum.begin() + n, sa) - P.cum.begin()) - 1));
      const int k = (j + 1) % n; const double lj = P.cum[j + 1] - P.cum[j], t = lj > 0 ? (sa - P.cum[j]) / lj : 0;
      x = P.pts[2 * j] + (P.pts[2 * k] - P.pts[2 * j]) * t; y = P.pts[2 * j + 1] + (P.pts[2 * k + 1] - P.pts[2 * j + 1]) * t; };
    std::vector<double> c(n, dc); std::vector<char> hit(n, 0);
    parallelItems(n, [&](int i) {
      double bx, by, fx, fy; at(P.cum[i] - 2, bx, by); at(P.cum[i] + 2, fx, fy);
      double tx = fx - bx, ty = fy - by; const double tl = hyp(tx, ty); if (tl < 1e-9) return; tx /= tl; ty /= tl;
      const double ux = s * M.side * ty, uy = -s * M.side * tx;   // (away from the fill, times s: towards the border)
      const double px = P.pts[2 * i], py = P.pts[2 * i + 1];
      double rho = std::numeric_limits<double>::infinity();
      // a point q lowers rho only when |q - p| < 2 rho (|q - p|^2 / (2 (q - p).u) >= |q - p| / 2), and only rho < farD counts:
      // segments whose box lies farther away are passed over (the margin: rounding), which changes nothing in the result
      double lim = 4 * farD * farD * (1 + 1e-9);
      for (size_t sg = 0; sg < segPath.size(); sg++) {
        const double gx = std::max({ box[4 * sg] - px, px - box[4 * sg + 2], 0.0 }), gy = std::max({ box[4 * sg + 1] - py, py - box[4 * sg + 3], 0.0 });
        if (gx * gx + gy * gy > lim) continue;
        const Path& Q = S.paths[segPath[sg]]; const int qn = (int)(Q.pts.size() / 2), j = segEdge[sg], k = (j + 1) % qn;
        const double ax = Q.pts[2 * j], ay = Q.pts[2 * j + 1], ex = Q.pts[2 * k] - ax, ey = Q.pts[2 * k + 1] - ay;
        const int ns = std::max(1, (int)std::ceil(hyp(ex, ey)));
        for (int u = 0; u < ns; u++) {   // (each segment's start and every pixel along it; its end is the next one's start)
          const double dx = ax + ex * u / ns - px, dy = ay + ey * u / ns - py, dd = dx * dx + dy * dy, dn = dx * ux + dy * uy;
          if (dd < 4 || dn <= 1e-9) continue;
          rho = std::min(rho, dd / (2 * dn));
        }
        if (rho < farD) lim = 4 * rho * rho * (1 + 1e-9);
      }
      if (rho < farD) { c[i] = s * (nearD + std::max(rho, nearD)) / 2; hit[i] = 1; }
    }, 16);
    if (std::find(hit.begin(), hit.end(), 1) != hit.end()) applyOffsets(M, P, c);
  }
}

Place TrimField::placeOn(int seg, double x, double y) const {
  const int p = segPath[seg], j = segEdge[seg]; const Path& P = ps->paths[p]; const TrimMeasure& M = m[p];
  const int n = (int)(P.pts.size() / 2), k = (j + 1) % n;
  double tx, ty, l; edgeDir(P, j, tx, ty, l);
  const double ax = P.pts[2 * j], ay = P.pts[2 * j + 1];
  const double t = l > 0 ? clampd(((x - ax) * tx + (y - ay) * ty), 0, l) : 0, fx = ax + tx * t, fy = ay + ty * t;
  Place q; q.path = p; q.dist = hyp(x - fx, y - fy); q.fx = fx; q.fy = fy; q.s = P.cum[j] + t;
  const double nx = M.side * ty, ny = -M.side * tx;   // away from the fill
  q.nx = nx; q.ny = ny;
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
      // the angle from the incoming edge's normal towards the outgoing one's: inside the sector only within [0, |th|]
      const double ux = sg * n0x, uy = sg * n0y, turn = (ux * sg * n1y - uy * sg * n1x) >= 0 ? 1 : -1;
      const double raw = turn * std::atan2(ux * wy - uy * wx, ux * wx + uy * wy), phi = clampd(raw, 0, std::fabs(th));
      const double ci = M.offsetAt(i), v0 = M.Ve[a], hasArc = ci * th > 0;
      q.d = d; q.v = v0 + (hasArc ? std::fabs(ci) * phi : 0); q.rate = std::max(1e-3, hasArc ? std::fabs(ci) / q.dist : 0);
      // (next to the vertex the whole arc fits in less than a pixel: averaged over a pixel, as on a short edge below)
      const double wide = q.dist * std::fabs(th); if (hasArc && wide < 1) q.rate = std::fabs(ci) * std::fabs(th) + (1 - wide);
      // the far edge's corner, as Clipper offsets it (ClipperOffset::DoMiter / DoSquare / DoBevel), on this side
      q.dj = d;
      if (join != Join::Round) {
        const double m0x = sg * n0x, m0y = sg * n0y, m1x = sg * n1x, m1y = sg * n1y;
        double bx = m0x + m1x, by = m0y + m1y; const double bl = hyp(bx, by);
        if (bl > 1e-9) { bx /= bl; by /= bl;
          const double ch = bl / 2;   // cos of half the turn
          const double p0 = wx * m0x + wy * m0y, p1 = wx * m1x + wy * m1y, pb = wx * bx + wy * by;
          double J;
          if (join == Join::Bevel) J = std::max({ p0, p1, pb / std::max(ch, 1e-9) });
          else if (2 * ch * ch > 2 / (std::max(1.0, miterLimit) * std::max(1.0, miterLimit))) J = std::max(p0, p1);   // (1 + cos a > 2 / ML^2)
          else J = std::max({ p0, p1, pb });
          q.dj = sg * J; } }
      if (i == 0 && q.v >= M.Lc) q.v -= M.Lc;
      q.in = raw >= -1e-6 && raw <= std::fabs(th) + 1e-6;   // (outside it, an edge's own reach holds the point)
      return q;
    }
  } else d = (x - fx) * nx + (y - fy) * ny;
  // on the edge: one to one with the centre line, so a cut across a straight edge is square to it (as AE's cut of the offset
  // path); the edge offset by the point's own d is a little longer or shorter than the centre line's part at a concave end,
  // and a stretch next to the end takes it up, so the two edges meet in the same v on the bisector.
  const double c0 = M.cutStart(j, d), c1 = M.cutEnd(j, d), eff = l - c0 - c1, effC = M.Ve[j] - M.Vs[j];
  // (the stretch: three times the difference, at most half the edge - so the mapping changes smoothly with d too - eased in
  // and out so the cut bends smoothly; the rate stays within 1 +- 1/2 where the edge is long enough)
  const double c0c = M.csC[j], d0 = c0c - c0, d1 = M.ceC[j] - c1;
  const double z0 = std::min(3 * std::fabs(d0), eff / 2), z1 = std::min(3 * std::fabs(d1), eff / 2);
  q.d = d; q.dj = d;
  q.in = (!(atStart || atEnd) || q.dist <= 1e-9) && eff > 1e-9 && tau >= c0 - 1e-6 && tau <= l - c1 + 1e-6;   // (on a vertex: its own)
  if (eff > 1e-9) {
    const double r0 = z0 > 0 ? clampd((tau - c0) / z0, 0, 1) : 1, r1 = z1 > 0 ? clampd((l - c1 - tau) / z1, 0, 1) : 1;
    auto ease = [](double r) { return r * r * (3 - 2 * r); };
    const double k = M.ks.empty() ? 1.0 : M.ks[j];   // (the medial measure: the line's length per unit of contour)
    q.v = M.Vs[j] + k * ((tau - c0c) + d0 * (1 - ease(r0)) - d1 * (1 - ease(r1)));
    // the rate: v per pixel, averaged over a pixel where the edge is shorter than one (the rest at 1, the line's own speed).
    // An edge shrunk to almost nothing between two different offsets has a huge k over a hair's length: taken as it is, a
    // cut 20 px further on spread its anti-aliased edge back to here (12/22: an 8's waist, 0.967)
    const double e1 = std::max(0.0, l - M.csC[j] - M.ceC[j]), kr = M.ks.empty() || e1 >= 1 ? k : k * e1 + (1 - e1);
    q.rate = kr * (1 - (z0 > 0 ? d0 * 6 * r0 * (1 - r0) / z0 : 0) - (z1 > 0 ? d1 * 6 * r1 * (1 - r1) / z1 : 0));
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

void TrimField::members(double x, double y, double maxDist, double nearD, double sigma, double nearTol, std::vector<Place>& out,
                        const std::vector<char>* pathShown, const std::function<bool(const Place&)>& enough) const {
  out.clear(); thread_local std::vector<int> wide;
  const std::vector<int>* cand = &grid.at(x, y);
  if (maxDist > reach) { grid.around(x, y, maxDist, wide); cand = &wide; }
  for (int s : *cand) {
    if (pathShown && !(*pathShown)[segPath[s]]) continue;   // (a path with nothing visible covers nothing)
    const Path& P = ps->paths[segPath[s]]; const int n = (int)(P.pts.size() / 2), j = segEdge[s], k = (j + 1) % n;
    const double ax = P.pts[2 * j], ay = P.pts[2 * j + 1], dx = P.pts[2 * k] - ax, dy = P.pts[2 * k + 1] - ay, L2 = dx * dx + dy * dy;
    const double t = L2 > 0 ? clampd(((x - ax) * dx + (y - ay) * dy) / L2, 0, 1) : 0;
    const double fx = ax + dx * t - x, fy = ay + dy * t - y; if (hyp(fx, fy) > maxDist) continue;
    // (cheap first: a foot inside the edge with the point on the fill's side past the near edge is not in its reach)
    if (t > 0 && t < 1 && L2 > 0) { const double side = m[segPath[s]].side, il = 1 / std::sqrt(L2), d = -(fx * side * dy - fy * side * dx) * il;
      if (sigma * (d - nearD) < -nearTol) continue; }
    const Place q = placeOn(s, x, y); if (!q.in) continue;
    out.push_back(q); if (enough && enough(q)) return;
  }
}

double pieceCoverage(const std::vector<PieceShape>& shapes, const Place& q, double Lc, double dc, double h, double sigma, Cap cap, bool aa) {
  double best = 0; const double across = q.d - dc, r = q.rate;
  auto cov = [&](double sd) { return aa ? clampd(0.5 - sd, 0, 1) : (sd <= 0 ? 1.0 : 0.0); };
  for (const PieceShape& S : shapes) {
    const double hc = h * S.k;
    const double farSd = sigma * (q.dj - dc) - hc;   // the piece's own far edge (with the join's corner)
    if (S.closed) { best = std::max(best, cov(farSd)); if (best >= 1) return 1; continue; }
    const double depA = S.ia - S.tipA, depB = S.tipB - S.ib;
    const bool capA = cap != Cap::Butt && depA > 1e-9, capB = cap != Cap::Butt && depB > 1e-9;
    // a cap in (v, distance from the centre line): Rougier 2013, table 1. `a`: how far v lies past the inner line's end
    auto capSd = [&](double a, double depth) {
      if (cap == Cap::Square) return std::max((a - depth) / r, std::fabs(across) - hc);
      const double u = a / depth, w = hc > 0 ? across / hc : 1e9; return (std::sqrt(u * u + w * w) - 1) * std::min(depth / r, hc);
    };
    for (double off : { 0.0, Lc, -Lc }) {
      const double v = q.v + off;
      // one shape: past a capped end only the cap decides (no edge where the inner line meets it, also where two caps meet
      // back to back); a butt end cuts across; a dot's own width limits its inner line
      double sd;
      if (v < S.ia) sd = capA ? capSd(S.ia - v, depA) : (S.ia - v) / r;
      else if (v > S.ib) sd = capB ? capSd(v - S.ib, depB) : (v - S.ib) / r;
      else {
        sd = -1e9; if (!capA) sd = std::max(sd, (S.ia - v) / r); if (!capB) sd = std::max(sd, (v - S.ib) / r);
        if (S.k < 1) sd = std::max(sd, std::fabs(across) - hc);
      }
      best = std::max(best, cov(std::max(sd, farSd)));
      if (best >= 1) return 1;
    }
  }
  return best;
}

} // namespace fd2

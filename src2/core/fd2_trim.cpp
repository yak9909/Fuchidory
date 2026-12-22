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

CornerRule cornerRuleOf(const Params2& p) {
  const Edges E = edgesOf(p); CornerRule r; r.sigma = E.Df >= E.Dn ? 1 : -1; r.Df = r.sigma * E.Df; r.Dc = r.sigma * E.Dc; r.h = E.h; r.miterLimit = std::max(1.0, p.miterLimit);
  r.on = p.join == Join::Miter && p.cap == Cap::Round && r.h > 0 && r.Df > 0; return r;
}

// Distances towards the far edge. The disc on the first edge's line reaches (s along, d out) with its centre at
// s - sqrt(h^2 - (d - Dc)^2); over the miter the largest is its tip's, Df tan(turn / 2). The next edge's line starts where
// the centre lines cross: the disc there lies in the first edge's band. Past the miter limit (Clipper's square, at Df on the
// bisector) the same two, for the cut corner: the first edge runs until its part is filled, the next one starts where its
// disc first touches what the first edge's band leaves.
void cornerRuns(const CornerRule& r, double turn, double& after, double& before) {
  after = before = 0; if (!r.on || turn < 20 * PI / 180) return;
  const double a = turn / 2, c = std::cos(a), s = std::sin(a), D = r.Df, h = r.h, V = std::max(0.0, r.Dc) * std::tan(a);
  if (2 * c * c > 2 / (r.miterLimit * r.miterLimit)) { after = D * std::tan(a); before = V; return; }
  const double q = std::tan(a / 2), c2 = std::cos(turn), s2 = std::sin(turn), nearD = D - 2 * h;
  const double x1 = D * q, x2 = D * (s2 - c2 * q), d2 = D * (c2 + s2 * q);   // the square's two corners on the first line: (x1, D), (x2, d2)
  after = std::max(x1, d2 >= nearD ? x2 - std::sqrt(std::max(0.0, h * h - (d2 - r.Dc) * (d2 - r.Dc))) : x1 + (x2 - x1) * 2 * h / (D - d2));
  double least = 0; if (D * c < nearD) least = D * s, after = std::max(after, least);   // (off both bands: held by the nearer line)
  auto touches = [&](double u) {   // the disc u past the crossing: does it reach into the corner, off the first edge's band?
    const double w = V - u, cb = r.Dc * c + w * s, da = r.Dc * c2 + w * s2, k = da - nearD;
    if (k >= h) return false;
    const double low = da - h * c <= nearD ? cb - h : cb - k * c - std::sqrt(std::max(0.0, h * h - k * k)) * s; return low <= D; };
  double lo = 0, hi = V; if (touches(0)) hi = 0; else for (int it = 0; it < 50; it++) { const double mid = (lo + hi) / 2; (touches(mid) ? hi : lo) = mid; }
  before = std::max(V - hi, least);
}

double TrimMeasure::corner(int i, double c) const { return straight(i) ? runA[i] + runB[i] : arcOf(c, th[i]); }

int straightRun(const TrimMeasure& m, int i, bool after, double& len) {
  const int n = (int)m.l.size(); int e = after ? i : (i - 1 + n) % n, k = 0; double dev = 0; len = 0;
  while (k < n - 1) { len += m.l[e]; k++; const int v = after ? (e + 1) % n : e; dev += m.th[v]; if (std::fabs(dev) >= 20 * PI / 180 || std::fabs(m.th[v]) >= 20 * PI / 180) break; e = after ? (e + 1) % n : (e - 1 + n) % n; }
  return k;
}

void TrimMeasure::setStretches() {
  lo.clear(); hi.clear(); if (st.empty()) return;
  const int n = (int)l.size(); lo.assign(n, 0); hi.assign(n, 0); int first = -1, last = -1;
  for (int i = 0; i < n; i++) if (straight(i)) { if (first < 0) first = i; last = i; }
  double a = Vs[last] - runB[last] - Lc; for (int j = 0; j < n; j++) { if (straight(j)) a = Vs[j] - runB[j]; lo[j] = a; }
  double b = first == 0 ? Ve[n - 1] + runA[0] : Ve[first - 1] + runA[first] + Lc;
  for (int j = n - 1; j >= 0; j--) { if (j + 1 < n && straight(j + 1)) b = Ve[j] + runA[j + 1]; hi[j] = b; }
}

TrimMeasure measureOf(const Path& P, const BandGeom& g, double dc, const CornerRule& rule, const std::vector<char>* ordinary, int side) {
  TrimMeasure m; const int n = (int)(P.pts.size() / 2); if (n < 2) { m.Lc = 1e-6; return m; }
  std::vector<double> tx(n), ty(n), l(n);
  int jl = 0; for (int j = 0; j < n; j++) { edgeDir(P, j, tx[j], ty[j], l[j]); if (l[j] > l[jl]) jl = j; }
  {  // the side away from the fill: a hair off the middle of the longest edge
    const double mx = P.pts[2 * jl] + tx[jl] * l[jl] / 2, my = P.pts[2 * jl + 1] + ty[jl] * l[jl] / 2;
    m.side = side ? side : insideLoops(g.contours, mx + 0.05 * ty[jl], my - 0.05 * tx[jl]) ? -1 : 1;
  }
  m.th.assign(n, 0);
  for (int i = 0; i < n; i++) { const int a = (i - 1 + n) % n;
    const double cr = tx[a] * ty[i] - ty[a] * tx[i], dt = tx[a] * tx[i] + ty[a] * ty[i];
    const double ang = std::min(PI - 1e-4, std::atan2(std::fabs(cr), dt));
    const double nx = m.side * ty[a], ny = -m.side * tx[a];   // the incoming edge's normal away from the fill
    m.th[i] = (tx[i] * nx + ty[i] * ny < 0 ? 1 : -1) * ang; }
  m.l = l;
  if (rule.on) { m.st.assign(n, 0); m.runA.assign(n, 0); m.runB.assign(n, 0); bool any = false;
    for (int i = 0; i < n; i++) if (rule.sigma * m.th[i] > 0) { cornerRuns(rule, std::fabs(m.th[i]), m.runA[i], m.runB[i]); if (m.runA[i] > 0) m.st[i] = any = true; }
    auto farCut = [&](int i) { return rule.sigma * m.th[i] < 0 ? rule.Df * std::tan(std::fabs(m.th[i]) / 2) : 0.0; };
    auto big = [&](int i) { return std::fabs(m.th[i]) >= 20 * PI / 180; };
    for (int i = 0; i < n; i++) { if (rule.sigma * m.th[i] >= 0 || !big(i) || (ordinary && (*ordinary)[i])) continue;
      double la, lb; const int ka = straightRun(m, i, false, la), kb = straightRun(m, i, true, lb), pa = ((i - ka) % n + n) % n, pb = (i + kb) % n;
      if (farCut(i) + (big(pa) ? farCut(pa) : 0) > la || farCut(i) + (big(pb) ? farCut(pb) : 0) > lb) continue;
      const double ta = std::tan(std::fabs(m.th[i]) / 2); m.runA[i] = -(rule.Df - 2 * rule.h) * ta; m.runB[i] = -rule.Dc * ta; m.st[i] = any = true; }
    if (!any) { m.st.clear(); m.runA.clear(); m.runB.clear(); } }
  m.ex.resize(n); m.ey.resize(n); for (int j = 0; j < n; j++) { m.ex[j] = P.pts[2 * j]; m.ey[j] = P.pts[2 * j + 1]; }
  m.tx = tx; m.ty = ty; m.l = l; m.buildWaves();
  m.Vs.assign(n, 0); m.Ve.assign(n, 0);
  auto lengths = [&](double d) {
    m.dc = d; m.Vs[0] = m.straight(0) ? std::min(0.0, m.runB[0]) : 0;
    for (int j = 0; j < n; j++) {
      m.Ve[j] = m.Vs[j] + std::max(0.0, l[j] - m.cutStart(j, d) - m.cutEnd(j, d));
      if (j + 1 < n) m.Vs[j + 1] = m.Ve[j] + m.corner(j + 1, d);
    }
    return m.Ve[n - 1] + m.corner(0, d) - m.Vs[0];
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
  m.setStretches();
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
    for (int e = 0; e < n; e++) { prev[e] = (e - 1 + n) % n; next[e] = (e + 1) % n; acc[e] = std::fabs(th[next[e]]); cc[e] = sg * th[next[e]] < 0 && !straight(next[e]);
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
  m.Vs[0] = m.straight(0) ? std::min(0.0, m.runB[0]) : 0;
  auto cut = [&](int i) { return c[i] * m.th[i] < 0 && !m.straight(i) ? std::fabs(c[i]) * std::tan(std::fabs(m.th[i]) / 2) : 0.0; };
  for (int j = 0; j < n; j++) {
    const int k = (j + 1) % n;
    double cs = cut(j), ce = cut(k); const double l = m.l[j];
    if (cs + ce > l) { const double f = l / (cs + ce); cs *= f; ce *= f; }   // (the edge is gone at these offsets)
    m.csC[j] = cs; m.ceC[j] = ce;
    const double eff = l - cs - ce, len = eff > 1e-9 ? std::sqrt(eff * eff + (c[k] - c[j]) * (c[k] - c[j])) : 0.0;
    m.ks[j] = eff > 1e-9 ? len / eff : 0.0;
    m.Ve[j] = m.Vs[j] + len;
    if (j + 1 < n) m.Vs[j + 1] = m.Ve[j] + m.corner(k, c[k]);
  }
  m.Lc = std::max(1e-6, m.Ve[n - 1] + m.corner(0, c[0]) - m.Vs[0]);
  m.setStretches();
  (void)P;
}

void TrimMeasure::setPivots() {
  if (pv.empty()) return; const int n = (int)l.size(); if (ks.empty()) ks.assign(n, 1.0); if (cv.empty()) cv.assign(n, dc);
  auto V = [&](int j, double t) { const double e = l[j] - csC[j] - ceC[j]; return e > 1e-9 ? Vs[j] + (Ve[j] - Vs[j]) * clampd((t - csC[j]) / e, 0, 1) : t < csC[j] ? Vs[j] : Ve[j]; };
  for (Pivot& q : pv) { q.v0 = V(q.j1, q.t1); q.len = V(q.j2, q.t2) - q.v0; if (q.len < 0) q.len += Lc; q.len = std::max(1e-6, q.len); }
  const std::vector<double> s0 = csC, e0 = ceC; std::vector<double> v0 = Vs, v1 = Ve;
  for (int j = 0; j < n; j++) { const int p0 = pe0[j], p1 = pe1[j]; if (p0 < 0 && p1 < 0) continue;
    double a = p0 < 0 ? s0[j] : pv[p0].j2 == j ? pv[p0].t2 : l[j], b = p1 < 0 ? l[j] - e0[j] : pv[p1].j1 == j ? pv[p1].t1 : 0;
    if (p0 >= 0 && p1 >= 0 && a > b) { v0[j] = v1[j] = V(j, a); ks[j] = 0; continue; }   // (inside one turn)
    if (p0 >= 0) b = std::max(a, b); else a = std::min(a, b);
    v0[j] = V(j, a); v1[j] = V(j, b); ks[j] = b - a > 1e-9 ? (v1[j] - v0[j]) / (b - a) : 0; }
  for (int j = 0; j < n; j++) { const int p0 = pe0[j], p1 = pe1[j]; if (p0 < 0 && p1 < 0) continue;
    double a = p0 < 0 ? s0[j] : pv[p0].j2 == j ? pv[p0].t2 : l[j], b = p1 < 0 ? l[j] - e0[j] : pv[p1].j1 == j ? pv[p1].t1 : 0;
    if (p0 >= 0 && p1 >= 0 && a > b) { csC[j] = ceC[j] = l[j]; continue; }
    if (p0 >= 0) b = std::max(a, b); else a = std::min(a, b);
    csC[j] = a; ceC[j] = l[j] - b; }
  Vs = v0; Ve = v1;
  // (the pen passes a turned corner at the border's own centre line, not at the one drawn in by the medial measure)
  for (const Pivot& q : pv) for (int e = (q.j1 + 1) % n;; e = (e + 1) % n) { cv[e] = (q.far + q.near) / 2; if (e == q.j2) break; }
}

PathSet withCentreLengths(const PathSet& S, const std::vector<TrimMeasure>& m) {
  PathSet o = S; for (size_t j = 0; j < o.paths.size(); j++) { o.paths[j].Lref = o.paths[j].L; o.paths[j].L = m[j].Lc; } return o;
}

double contourS(const Path& P, const TrimMeasure& m, double v) {
  const int n = (int)m.Vs.size(); if (n == 0) return 0;
  double wrap = 0; while (v >= m.Lc && m.Lc > 0) { v -= m.Lc; wrap += P.L; } if (v < 0) v = 0;
  if (!m.st.empty()) {   // (v is not in order over the edges at a corner closing to the far edge)
    for (int j = 0; j < n; j++) { if (v > m.hi[j] || (v > m.Ve[j] && !m.straight((j + 1) % n) && j + 1 < n && v >= m.Vs[j + 1])) continue;
      const double k = m.ks.empty() ? 1.0 : std::max(1e-9, m.ks[j]); return wrap + clampd(P.cum[j] + m.csC[j] + (std::max(v, m.lo[j]) - m.Vs[j]) / k, P.cum[j], P.cum[j + 1]); }
    return wrap + P.L; }
  for (const auto& q : m.pv) for (double a : { v - q.v0, v - q.v0 + m.Lc }) if (a > 0 && a < q.len) {   // (in a pivot's turn: evenly from foot to foot)
    double s = q.s1 + (q.s2 - q.s1 + (q.s2 < q.s1 ? P.L : 0)) * a / q.len; if (a > v - q.v0) s -= P.L; return std::max(0.0, s) + wrap; }
  const int j = std::max(0, (int)(std::upper_bound(m.Vs.begin(), m.Vs.end(), v) - m.Vs.begin()) - 1);
  const double c0 = m.cv.empty() ? m.cutStart(j, m.dc) : m.csC[j], k = m.ks.empty() ? 1.0 : std::max(1e-9, m.ks[j]);
  double s = v <= m.Ve[j] ? P.cum[j] + c0 + (v - m.Vs[j]) / k : P.cum[j + 1];   // past Ve: on the arc of vertex j + 1
  s = std::min(s, P.cum[j + 1]);
  return s + wrap;
}

void TrimField::build(const PathSet& S, const BandGeom& g, double dcIn, double reachIn, int w, int h, bool brute, const Edges* E, const TracedPaths* traced) {
  ps = &S; dc = dcIn; reach = reachIn; m.clear(); segPath.clear(); segEdge.clear();
  std::vector<double> box;
  for (size_t p = 0; p < S.paths.size(); p++) { const Path& P = S.paths[p]; m.push_back(measureOf(P, g, dc, rule, nullptr, traced ? measureOf(traced->S.paths[p], g, dc, rule).side : 0));
    const int n = (int)(P.pts.size() / 2);
    for (int j = 0; j < n; j++) { const int k = (j + 1) % n; segPath.push_back((int)p); segEdge.push_back(j);
      box.insert(box.end(), { std::min(P.pts[2 * j], P.pts[2 * k]), std::min(P.pts[2 * j + 1], P.pts[2 * k + 1]), std::max(P.pts[2 * j], P.pts[2 * k]), std::max(P.pts[2 * j + 1], P.pts[2 * k + 1]) }); } }
  grid.build(box, reach, w, h, 16, brute); segBox = box; wideReach = 0;
  if (!E) return;
  // the medial measure. rho at vertex i: the largest disc on the border's side touching the contour there (centre on the
  // normal u): the smallest |q - p|^2 / (2 (q - p).u) over the contour points q in front of it (Amenta et al.'s medial axis
  // from the curve points, as Pixar 2023 3.3 does), the edges sampled every pixel so a long edge next to a concave corner
  // counts near the corner too. The tracing's half-pixel noise is kept out: u from the points 2 px before and after along
  // the contour, and points within 2 px of the vertex left out.
  // (T: the contours as traced, before S's points within the tracing's noise were left out)
  const PathSet& T = traced ? traced->S : S; std::vector<int> tPath, tEdge; std::vector<double> tBox;
  if (traced) for (size_t p = 0; p < T.paths.size(); p++) { const Loop& q = T.paths[p].pts; const int n = (int)(q.size() / 2);
    for (int j = 0; j < n; j++) { const int k = (j + 1) % n; tPath.push_back((int)p); tEdge.push_back(j);
      tBox.insert(tBox.end(), { std::min(q[2 * j], q[2 * k]), std::min(q[2 * j + 1], q[2 * k + 1]), std::max(q[2 * j], q[2 * k]), std::max(q[2 * j + 1], q[2 * k + 1]) }); } }
  const std::vector<int>& sPath = traced ? tPath : segPath; const std::vector<int>& sEdge = traced ? tEdge : segEdge; const std::vector<double>& sBox = traced ? tBox : box;
  const double s = E->Df >= E->Dn ? 1 : -1, nearD = s * E->Dn, farD = s * E->Df;
  if (farD <= 0) return;
  for (size_t p = 0; p < S.paths.size(); p++) {
    const Path& P = T.paths[p]; TrimMeasure& M = m[p]; const int n = (int)M.l.size(), tn = (int)(P.pts.size() / 2); if (n < 3) continue;
    auto place = [&](int i) { return traced ? traced->kept[p][i] : i; };
    auto at = [&](double sa, double& x, double& y) {   // the point at arc length sa (wrapping)
      sa = std::fmod(sa, P.L); if (sa < 0) sa += P.L;
      const int j = std::max(0, std::min(tn - 1, (int)(std::upper_bound(P.cum.begin(), P.cum.begin() + tn, sa) - P.cum.begin()) - 1));
      const int k = (j + 1) % tn; const double lj = P.cum[j + 1] - P.cum[j], t = lj > 0 ? (sa - P.cum[j]) / lj : 0;
      x = P.pts[2 * j] + (P.pts[2 * k] - P.pts[2 * j]) * t; y = P.pts[2 * j + 1] + (P.pts[2 * k + 1] - P.pts[2 * j + 1]) * t; };
    if (turnInside && M.st.empty()) findPivots((int)p, *E, w, h);
    std::vector<char> left; std::vector<double> c(n, dc); std::vector<char> hit(n, 0);
    // (by a straight corner closing to the far edge its own two sides do not count, only what else blocks the border there:
    // per vertex the corner, on whose two sides it lies near)
    std::vector<int> own(n, -1), na(n, 0), nb(n, 0);
    auto nearCorners = [&] { std::fill(own.begin(), own.end(), -1); if (M.st.empty()) return;
      for (int i = 0; i < n; i++) if (M.st[i] && s * M.th[i] < 0) { double q; na[i] = straightRun(M, i, false, q); nb[i] = straightRun(M, i, true, q);
        const double r = farD * std::tan(std::fabs(M.th[i]) / 2) + 1; own[i] = i;
        q = 0; for (int e = 0; e < nb[i]; e++) { q += M.l[(i + e) % n]; if (q > r) break; own[(i + e + 1) % n] = i; }
        q = 0; for (int e = 1; e <= na[i]; e++) { q += M.l[(i - e + n) % n]; if (q > r) break; own[(i - e + n) % n] = i; } } };
    nearCorners();
    for (bool again = true; again;) { again = false; std::fill(c.begin(), c.end(), dc); std::fill(hit.begin(), hit.end(), 0);
    parallelItems(n, [&](int i) {
      double bx, by, fx, fy; const int ti = place(i); at(P.cum[ti] - 2, bx, by); at(P.cum[ti] + 2, fx, fy);
      double tx = fx - bx, ty = fy - by; const double tl = hyp(tx, ty); if (tl < 1e-9) return; tx /= tl; ty /= tl;
      const double ux = s * M.side * ty, uy = -s * M.side * tx;   // (away from the fill, times s: towards the border)
      const double px = P.pts[2 * ti], py = P.pts[2 * ti + 1];
      double rho = std::numeric_limits<double>::infinity();
      // a point q lowers rho only when |q - p| < 2 rho (|q - p|^2 / (2 (q - p).u) >= |q - p| / 2), and only rho < farD counts:
      // segments whose box lies farther away are passed over (the margin: rounding), which changes nothing in the result
      double lim = 4 * farD * farD * (1 + 1e-9);
      for (size_t sg = 0; sg < sPath.size(); sg++) {
        const double gx = std::max({ sBox[4 * sg] - px, px - sBox[4 * sg + 2], 0.0 }), gy = std::max({ sBox[4 * sg + 1] - py, py - sBox[4 * sg + 3], 0.0 });
        if (gx * gx + gy * gy > lim) continue;
        if (own[i] >= 0 && sPath[sg] == (int)p) { const int f = ((sEdge[sg] - own[i]) % n + n) % n; if (f < nb[own[i]] || n - f <= na[own[i]]) continue; }
        const Path& Q = T.paths[sPath[sg]]; const int qn = (int)(Q.pts.size() / 2), j = sEdge[sg], k = (j + 1) % qn;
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
    // (blocked there: measured again as ordinary corners)
    if (left.empty()) left.assign(n, 0);
    for (int i = 0; i < n; i++) if (own[i] >= 0 && hit[i]) { left[own[i]] = 1; again = true; }
    if (again) { M = measureOf(S.paths[p], g, dc, rule, &left, (int)M.side); nearCorners(); } }
    if (std::find(hit.begin(), hit.end(), 1) != hit.end()) applyOffsets(M, S.paths[p], c);
    M.setPivots();
  }
}

// (cells growing with the distance: an edge lies in under a hundred of them)
void TrimField::widen(double maxDist, int w, int h) {
  if (maxDist <= reach || grid.brute) return;
  wideReach = maxDist; wideGrid.build(segBox, maxDist, w, h, std::max(16.0, maxDist / 4), false);
}

// The pivots: where the far edges of two sides of the contour meet, i.e. the point the border's width from both, its feet on
// both and nothing nearer to it. Only at the contour's own corners (a turn of 30 degrees or more within 3 px: the shape alone
// decides, not the size); along a curve the cut stays square to it anyway. The stretch between the feet must lie no farther than the corner of two straight sides would: a deeper notch
// is left to the medial measure, as are a hole the border fills and another path in the way.
void TrimField::findPivots(int path, const Edges& E, int w, int h) {
  const Path& P = ps->paths[path]; TrimMeasure& M = m[path]; const int n = (int)M.l.size(); const double s = E.Df >= E.Dn ? 1 : -1, far = s * E.Df;
  if (n < 3 || far <= 0) return;
  const double widest = 150 * PI / 180, reachOf = 2 * (far / std::cos(widest / 2) + 1);
  std::vector<char> sharp(n, 0);
  for (int i = 0; i < n; i++) { double turn = s * M.th[i], q = 0; int e = i; while (true) { if (turn <= -30 * PI / 180) { for (int k = i;; k = (k + 1) % n) { sharp[k] = 1; if (k == e) break; } break; }
    q += M.l[e]; e = (e + 1) % n; if (q > 3 || e == i) break; turn += s * M.th[e]; } }
  if (std::find(sharp.begin(), sharp.end(), 1) == sharp.end()) return;
  std::vector<std::vector<TrimMeasure::Pivot>> per(n);
  parallelItems(n, [&](int a) {
    const double ax = s * M.side * M.ty[a], ay = -s * M.side * M.tx[a]; std::vector<int> near;   // (away from the fill, times s)
    const int a1 = (a + 1) % n; bool corner = false;
    for (int b = a1; b != a; b = (b + 1) % n) {
      if (hyp(M.ex[b] - M.ex[a1], M.ey[b] - M.ey[a1]) > reachOf) break;
      corner = corner || sharp[b]; if (!corner) continue;
      const double bx = s * M.side * M.ty[b], by = -s * M.side * M.tx[b], cr = ax * by - ay * bx; if (std::fabs(cr) < 1e-4) continue;
      const double phi = std::atan2(std::fabs(cr), ax * bx + ay * by); if (phi > widest) continue;
      const double ca = ax * M.ex[a] + ay * M.ey[a] + far, cb = bx * M.ex[b] + by * M.ey[b] + far;
      const double x = (ca * by - cb * ay) / cr, y = (ax * cb - bx * ca) / cr;
      const double ta = (x - M.ex[a]) * M.tx[a] + (y - M.ey[a]) * M.ty[a], tb = (x - M.ex[b]) * M.tx[b] + (y - M.ey[b]) * M.ty[b];
      if (ta < -1e-9 || ta > M.l[a] + 1e-9 || tb < -1e-9 || tb > M.l[b] + 1e-9) continue;
      const double most = far / std::cos(phi / 2) + 1; bool ok = true;
      for (int e = a1; ok; e = (e + 1) % n) { if (hyp(M.ex[e] - x, M.ey[e] - y) > most) ok = false; if (e == b) break; }
      if (!ok) continue;
      if (x >= 0 && y >= 0 && x < w && y < h) near = grid.at(x, y); else grid.around(x, y, far + 1, near);
      for (int sg : near) { const int j = segEdge[sg]; const TrimMeasure& Q = m[segPath[sg]]; const double t = clampd((x - Q.ex[j]) * Q.tx[j] + (y - Q.ey[j]) * Q.ty[j], 0, Q.l[j]);
        if (hyp(Q.ex[j] + Q.tx[j] * t - x, Q.ey[j] + Q.ty[j] * t - y) < far - 1e-6) { ok = false; break; } }
      if (ok) per[a].push_back({ x, y, P.cum[a] + ta, P.cum[b] + tb, -ax, -ay, cr >= 0 ? 1.0 : -1.0, phi, E.h, E.Df, E.Dn, 0, a, b, ta, tb });
    } });
  std::vector<TrimMeasure::Pivot> found; for (const auto& q : per) found.insert(found.end(), q.begin(), q.end());
  if (found.empty()) return;
  std::sort(found.begin(), found.end(), [](const TrimMeasure::Pivot& a, const TrimMeasure::Pivot& b) { return a.phi > b.phi; });
  M.pe0.assign(n, -1); M.pe1.assign(n, -1);
  for (const auto& q : found) {   // (the wider first; one overlapping another is dropped)
    bool free = M.pe1[q.j1] < 0 && M.pe0[q.j2] < 0 && !(M.pe0[q.j1] >= 0 && M.pv[M.pe0[q.j1]].t2 > q.t1 + 1e-6) && !(M.pe1[q.j2] >= 0 && M.pv[M.pe1[q.j2]].t1 < q.t2 - 1e-6);
    for (int e = (q.j1 + 1) % n; e != q.j2 && free; e = (e + 1) % n) free = M.pe0[e] < 0 && M.pe1[e] < 0;
    if (!free) continue;
    const int id = (int)M.pv.size(); M.pv.push_back(q); M.pe1[q.j1] = id; M.pe0[q.j2] = id;
    for (int e = (q.j1 + 1) % n; e != q.j2; e = (e + 1) % n) M.pe0[e] = M.pe1[e] = id; }
}

bool TrimField::penAt(int path, double v, double& cx, double& cy, double& r) const {
  const TrimMeasure& M = m[path]; const int n = (int)M.l.size(); if (M.pv.empty()) return false;
  while (v >= M.Lc) v -= M.Lc; while (v < 0) v += M.Lc;
  bool by = false;
  for (const auto& V : M.pv) { const double turn = V.len; double a = v - V.v0; if (a < 0 && a + M.Lc <= turn) a += M.Lc; const bool in = a >= 0 && a <= turn;
    for (double off : { 0.0, M.Lc, -M.Lc }) if (a + off > -V.h && a + off < turn + V.h) by = true;
    if (!in) continue;
    const double q = V.turn * V.phi * a / turn, c = std::cos(q), s = std::sin(q), ux = V.ux * c - V.uy * s, uy = V.ux * s + V.uy * c; double hit = 1e30;
    for (int e = V.j1;; e = (e + 1) % n) {   // (where the pen's line meets the contour)
      const double cr = ux * M.ty[e] - uy * M.tx[e], wx = M.ex[e] - V.x, wy = M.ey[e] - V.y;
      if (std::fabs(cr) > 1e-9) { const double t = (wx * M.ty[e] - wy * M.tx[e]) / cr, o = (wx * uy - wy * ux) / cr; if (t > 0 && o >= -0.01 && o <= M.l[e] + 0.01) hit = std::min(hit, t); }
      if (e == V.j2) break; }
    const double far = std::fabs(V.far); hit = clampd(hit, far, far / std::cos(V.phi / 2) + 1);
    r = hit / far * V.h; cx = V.x + ux * r; cy = V.y + uy * r; return true; }
  if (!by) return false;
  for (int j = 0; j < n; j++) { const int k = (j + 1) % n;
    if (v >= M.Vs[j] && v <= M.Ve[j]) { const double eff = M.Ve[j] - M.Vs[j], f = eff > 0 ? (v - M.Vs[j]) / eff : 0, t = M.csC[j] + f * (M.l[j] - M.csC[j] - M.ceC[j]), o = (M.offsetAt(j) * (1 - f) + M.offsetAt(k) * f) * M.side;
      cx = M.ex[j] + M.tx[j] * t + o * M.ty[j]; cy = M.ey[j] + M.ty[j] * t - o * M.tx[j]; r = M.pv[0].h; return true; }
    if (v > M.Ve[j] && (k == 0 || v < M.Vs[k])) { const double all = (k ? M.Vs[k] : M.Lc + M.Vs[0]) - M.Ve[j], q = all > 0 ? (v - M.Ve[j]) / all : 0, o = M.offsetAt(k) * M.side;
      double nx = M.ty[j] * (1 - q) + M.ty[k] * q, ny = -M.tx[j] * (1 - q) - M.tx[k] * q; const double l = hyp(nx, ny); if (l < 1e-9) return false;
      cx = M.ex[k] + o * nx / l; cy = M.ey[k] + o * ny / l; r = M.pv[0].h; return true; } }
  return false;
}

void TrimField::capDiscs(PieceShape& S) const {
  S.wa = S.ia; S.wb = S.ib; const TrimMeasure& M = m[S.path]; if (S.closed || M.pv.empty() || S.tipB - S.ib <= 1e-9) return;
  const double h = M.pv[0].h, step = std::max(0.5, h / 32); S.near = 4 * h;
  // the stretches about the turns, h more to each side, in the piece's own places
  std::vector<std::pair<double, double>> W, U;
  for (const auto& V : M.pv) for (double off : { 0.0, M.Lc, -M.Lc }) W.push_back({ V.v0 - h + off, V.v0 + V.len + h + off });
  std::sort(W.begin(), W.end()); for (const auto& w : W) { if (!U.empty() && w.first <= U.back().second) U.back().second = std::max(U.back().second, w.second); else U.push_back(w); }
  double x, y, r;
  for (const auto& w : U) {
    // (the places on a grid from the stretch's own start, and the piece's end itself: a longer piece has all a shorter one had)
    auto add = [&](std::vector<PieceShape::Disc>& D, double v) { if (penAt(S.path, v, x, y, r)) D.push_back({ v, x, y, r * S.k }); };
    const double b0 = std::max({ w.first, S.ia, S.ib - S.near }), b1 = std::min(w.second, S.ib), a0 = std::max(w.first, S.ia), a1 = std::min({ w.second, S.ib, S.ia + S.near });
    if (b0 <= b1) { for (double k = std::ceil((b0 - w.first) / step); w.first + k * step < b1; k++) add(S.db, w.first + k * step); add(S.db, b1); }
    if (a0 <= a1) { for (double k = std::ceil((a0 - w.first) / step); w.first + k * step <= a1; k++) add(S.da, w.first + k * step); add(S.da, a0); }
    if (S.ib > w.first && S.ib < w.second) { S.wb = w.first; S.offB = w.first < S.ia; }
    if (S.ia > w.first && S.ia < w.second) { S.wa = w.second; S.offA = w.second > S.ib; }
  }
}

Place TrimField::placeOn(int seg, double x, double y) const {
  Place q = placeOnEdge(seg, x, y); const TrimMeasure& M = m[segPath[seg]]; if (M.pv.empty()) return q;
  // (a round cap's disc by a turn ends on the near edge: a point past that edge - its anti-aliased fringe, the underlay - counts
  // as the edge's own point, or the fringe the larger disc covered in the corner went away again as the disc shrank)
  { const double sn = M.pv[0].far >= M.pv[0].near ? 1 : -1, past = sn * (M.pv[0].near - q.d); if (past > 0) { q.x += sn * past * q.nx; q.y += sn * past * q.ny; } }
  const int j = segEdge[seg]; const double t = q.s - ps->paths[segPath[seg]].cum[j];
  const int id = M.pe0[j] >= 0 && t < M.csC[j] - 1e-9 ? M.pe0[j] : M.pe1[j] >= 0 && t > M.l[j] - M.ceC[j] + 1e-9 ? M.pe1[j] : -1;
  if (id < 0) return q;
  const TrimMeasure::Pivot& V = M.pv[id]; const double dx = x - V.x, dy = y - V.y, r = hyp(dx, dy), sg = V.far >= V.near ? 1 : -1;
  const double phi = clampd(V.turn * std::atan2(V.ux * dy - V.uy * dx, V.ux * dx + V.uy * dy), 0, V.phi);
  // (the corner behind the turn lies farther out than the near edge: filled as the pen's line passes)
  q.d = q.dj = sg * std::max(sg * V.far - r, sg * V.near); q.v = V.v0 + V.len * phi / V.phi; if (q.v >= M.Lc) q.v -= M.Lc;
  q.rate = std::max(1e-3, V.len / V.phi / std::max(r, 1e-3)); return q;
}

Place TrimField::placeOnEdge(int seg, double x, double y) const {
  const int p = segPath[seg], j = segEdge[seg]; const Path& P = ps->paths[p]; const TrimMeasure& M = m[p];
  const int n = (int)(P.pts.size() / 2), k = (j + 1) % n;
  double tx, ty, l; edgeDir(P, j, tx, ty, l);
  const double ax = P.pts[2 * j], ay = P.pts[2 * j + 1];
  const double t = l > 0 ? clampd(((x - ax) * tx + (y - ay) * ty), 0, l) : 0, fx = ax + tx * t, fy = ay + ty * t;
  Place q; q.path = p; q.x = x; q.y = y; q.dist = hyp(x - fx, y - fy); q.fx = fx; q.fy = fy; q.s = P.cum[j] + t;
  const double nx = M.side * ty, ny = -M.side * tx;   // away from the fill
  q.nx = nx; q.ny = ny; if (!M.lo.empty()) { q.lo = M.lo[j]; q.hi = M.hi[j]; }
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
      if (i == 0 && q.v >= M.Lc && M.st.empty()) q.v -= M.Lc;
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
  const bool p0 = !M.pv.empty() && M.pe0[j] >= 0, p1 = !M.pv.empty() && M.pe1[j] >= 0;   // (up to a pivot's foot: straight on)
  const double c0c = M.csC[j], d0 = p0 ? 0 : c0c - c0, d1 = p1 ? 0 : M.ceC[j] - c1;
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

Place TrimField::placePast(int seg, bool after, double x, double y) const {
  const int p = segPath[seg], j = segEdge[seg], base = seg - j; const Path& P = ps->paths[p]; const TrimMeasure& M = m[p];
  const int n = (int)(P.pts.size() / 2), k = (j + 1) % n, i = after ? k : j; const double sg = rule.sigma, nearD = rule.Df - 2 * rule.h;
  const double t = (x - M.ex[j]) * M.tx[j] + (y - M.ey[j]) * M.ty[j], nx = M.side * M.ty[j], ny = -M.side * M.tx[j];
  Place q; q.path = p; q.fx = M.ex[i]; q.fy = M.ey[i]; q.s = after ? P.cum[j + 1] : P.cum[j]; q.dist = hyp(x - q.fx, y - q.fy); q.nx = nx; q.ny = ny;
  q.d = (x - M.ex[j]) * nx + (y - M.ey[j]) * ny; q.v = after ? M.Ve[j] + (t - M.l[j]) : M.Vs[j] + t; q.lo = M.lo[j]; q.hi = M.hi[j]; q.nearCut = true;
  int e = after ? k : (j - 1 + n) % n;   // the edge across the corner
  const Place c = placeOn(base + e, x, y);
  const double te = (x - M.ex[e]) * M.tx[e] + (y - M.ey[e]) * M.ty[e];
  if (after ? te <= 0 : te >= M.l[e]) {
    if (!c.in) return q;
    // in the miter: the line the point is farther out from holds it to its own near side and beyond
    const double de = (x - M.ex[e]) * M.side * M.ty[e] - (y - M.ey[e]) * M.side * M.tx[e]; if (sg * q.d >= sg * de) { q.nearCut = false; if (sg * q.d < nearD) q.d = sg * nearD; }
    q.in = true; q.dj = c.dj; return q;
  }
  const double far = std::max(0.0, after ? M.runA[i] : M.runB[i]) + rule.Df + 2 * rule.h;
  for (double w = 0; w <= far; w += M.l[e], e = after ? (e + 1) % n : (e - 1 + n) % n) {
    if (e == j) break;
    const Place o = placeOn(base + e, x, y); if (o.in && sg * o.d >= nearD - 1.5 && sg * o.d <= rule.Df + 1) { q.in = true; q.dj = o.dj; return q; }
  }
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
  if (maxDist > reach) {
    if (maxDist <= wideReach && x >= 0 && y >= 0 && x < wideGrid.nx * wideGrid.cell && y < wideGrid.ny * wideGrid.cell) cand = &wideGrid.at(x, y);
    else { grid.around(x, y, maxDist, wide); cand = &wide; } }
  for (int s : *cand) {
    if (pathShown && !(*pathShown)[segPath[s]]) continue;   // (a path with nothing visible covers nothing)
    const Path& P = ps->paths[segPath[s]]; const int n = (int)(P.pts.size() / 2), j = segEdge[s], k = (j + 1) % n;
    const double ax = P.pts[2 * j], ay = P.pts[2 * j + 1], dx = P.pts[2 * k] - ax, dy = P.pts[2 * k + 1] - ay, L2 = dx * dx + dy * dy;
    const double t = L2 > 0 ? clampd(((x - ax) * dx + (y - ay) * dy) / L2, 0, 1) : 0;
    const double fx = ax + dx * t - x, fy = ay + dy * t - y; if (hyp(fx, fy) > maxDist) continue;
    // (cheap first: a foot inside the edge with the point on the fill's side past the near edge is not in its reach)
    if (t > 0 && t < 1 && L2 > 0) { const double side = m[segPath[s]].side, il = 1 / std::sqrt(L2), d = -(fx * side * dy - fy * side * dx) * il;
      if (sigma * (d - nearD) < -nearTol) continue; }
    const TrimMeasure& M = m[segPath[s]];
    if (!M.st.empty() && (t <= 0 || t >= 1)) {   // past a corner the pen runs straight on through
      const double raw = L2 > 0 ? ((x - ax) * dx + (y - ay) * dy) / L2 : 0; const bool after = raw > 1, before = raw < 0;
      if ((after && M.straight(k)) || (before && M.straight(j))) {
        // (cheap first: farther from the line than its discs reach)
        const double across = std::fabs(((x - ax) * dy - (y - ay) * dx) * M.side / std::sqrt(L2) - rule.sigma * rule.Dc); if (across > rule.h + 1 && rule.Df - 2 * rule.h <= 0) continue;
        const Place q = placePast(s, after, x, y); if (!q.in) continue;
        out.push_back(q); if (enough && enough(q)) return; continue; } }
    Place q = placeOn(s, x, y); if (!q.in) continue;
    // (just past the near edge by a sharp corner, but out from the edge across it: that edge's, not tucked under the source)
    if (!M.st.empty() && rule.sigma * q.d < rule.Df - 2 * rule.h) for (int v : { j, k }) if (M.st[v] && rule.sigma * M.th[v] > 0) {
      const int e = v == j ? (j - 1 + n) % n : k; const double de = (x - M.ex[e]) * M.side * M.ty[e] - (y - M.ey[e]) * M.side * M.tx[e];
      if (rule.sigma * de > rule.sigma * q.d) q.nearCut = true; }
    out.push_back(q); if (enough && enough(q)) return;
  }
}

double pieceCoverage(const std::vector<PieceShape>& shapes, const Place& q, double Lc, double dc, double h, double sigma, Cap cap, double blur) {
  double best = 0; const double across = q.d - dc, r = q.rate;
  auto cov = [&](double sd) { return blur > 0 ? clampd(0.5 - sd / blur, 0, 1) : (sd <= 0 ? 1.0 : 0.0); };
  for (const PieceShape& S : shapes) {
    const double hc = h * S.k;
    const double farSd = sigma * (q.dj - dc) - hc;   // the piece's own far edge (with the join's corner)
    if (S.closed) { best = std::max(best, cov(farSd)); if (best >= 1) return 1; continue; }
    // a cap in (v, distance from the centre line): Rougier 2013, table 1. `a`: how far v lies past the inner line's end
    auto capSd = [&](double a, double depth) {
      if (cap == Cap::Square) return std::max((a - depth) / r, std::fabs(across) - hc);
      const double u = a / depth, w = hc > 0 ? across / hc : 1e9; return (std::sqrt(u * u + w * w) - 1) * std::min(depth / r, hc);
    };
    for (double off : { 0.0, Lc, -Lc }) {
      const double v = q.v + off;
      // (CornerRule: only the part of the piece on this side of the corners, with the disc at a corner's end of it)
      const double ia = std::max(S.ia, q.lo + off), ib = std::min(S.ib, q.hi + off); if (ib < ia) continue;
      const double depA = ia > S.ia ? hc : S.ia - S.tipA, depB = ib < S.ib ? hc : S.tipB - S.ib;
      const bool capA = cap != Cap::Butt && depA > 1e-9, capB = cap != Cap::Butt && depB > 1e-9;
      // one shape: past a capped end only the cap decides (no edge where the inner line meets it, also where two caps meet
      // back to back); a butt end cuts across; a dot's own width limits its inner line
      double sd;
      auto passed = [&](const std::vector<PieceShape::Disc>& D) { double o = 1e9; for (const auto& c : D) if (std::fabs(v - c.v) < S.near) o = std::min(o, hyp(q.x - c.x, q.y - c.y) - c.r); return o; };
      const bool discs = cap == Cap::Round && S.near > 0;
      if (v < ia) sd = !capA ? (ia - v) / r : !discs ? capSd(ia - v, depA) : std::min(passed(S.da), S.offA ? 1e9 : capSd(std::max(0.0, S.wa - v), depA));
      else if (v > ib) sd = !capB ? (v - ib) / r : !discs ? capSd(v - ib, depB) : std::min(passed(S.db), S.offB ? 1e9 : capSd(std::max(0.0, v - S.wb), depB));
      else {
        sd = -1e9; if (!capA) sd = std::max(sd, (ia - v) / r); if (!capB) sd = std::max(sd, (v - ib) / r);
        if (S.k < 1) sd = std::max(sd, std::fabs(across) - hc);
        if (q.nearCut) sd = std::max(sd, -sigma * across - hc);
      }
      best = std::max(best, cov(std::max(sd, farSd)));
      if (best >= 1) return 1;
    }
  }
  return best;
}

} // namespace fd2

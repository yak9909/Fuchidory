// Fuchidory2 - centerline paths (design 4.3, 4.4)
#include "fd2_path.h"
#include "fd2_contour.h"
#include "fd2_offset.h"
#include <algorithm>
#include <limits>
#include <numeric>

namespace fd2 {

static const double PI = 3.14159265358979323846;

namespace {
// copied from src/core/fd_geom.cpp: the start point for direction deg (0 = up, clockwise): the middle of the part of the
// loop within 1 px of its outermost point in that direction
struct RingPos { int i; double u; };
RingPos startOnRing(const Loop& p, double deg) {
  const int n = (int)(p.size() / 2); const double th = deg * PI / 180, dx = std::sin(th), dy = -std::cos(th), tol = 1;
  auto hAt = [&](int i) { return p[2 * i] * dx + p[2 * i + 1] * dy; };
  double hmax = -std::numeric_limits<double>::infinity(); for (int i = 0; i < n; i++) hmax = std::max(hmax, hAt(i));
  const double lim = hmax - tol; const auto cum = arcTable(p); const double L = cum[n];
  // among the points within tol of the outermost, the one farthest to the left of the direction (AE: a tie goes to the left),
  // so two tops at nearly the same height do not swap with every small move
  int im = 0; double gmax = -std::numeric_limits<double>::infinity();
  for (int i = 0; i < n; i++) if (hAt(i) >= lim) { const double g = p[2 * i] * dy - p[2 * i + 1] * dx; if (g > gmax) { gmax = g; im = i; } }
  int a = im, b = im, steps = 0;
  while (steps < n - 1 && hAt((a - 1 + n) % n) >= lim) { a = (a - 1 + n) % n; steps++; }
  while (steps < n - 1 && hAt((b + 1) % n) >= lim) { b = (b + 1) % n; steps++; }
  if (steps >= n - 1) return { im, 0 };
  const int pa = (a - 1 + n) % n; const double ha = hAt(a), hpa = hAt(pa), ta = ha > hpa ? (ha - lim) / (ha - hpa) : 0;
  const int nb = (b + 1) % n; const double hb = hAt(b), hnb = hAt(nb), tb = hb > hnb ? (hb - lim) / (hb - hnb) : 0;
  double sA = cum[a] - ta * (cum[a] - cum[pa] + (a == 0 ? L : 0)), sB = cum[b] + tb * (cum[b + 1] - cum[b]);
  if (sB < sA) sB += L;
  double sm = std::fmod((sA + sB) / 2, L); if (sm < 0) sm += L;
  int lo = 0, hi = n - 1; while (lo < hi) { const int m = (lo + hi + 1) >> 1; if (cum[m] <= sm) lo = m; else hi = m - 1; }
  const double seg = cum[lo + 1] - cum[lo];
  return { lo, seg > 0 ? clampd((sm - cum[lo]) / seg, 0, 1 - 1e-9) : 0 };
}
Loop rotateLoop(const Loop& p, int i, double u) {
  const int n = (int)(p.size() / 2); const int j = (i + 1) % n;
  const double sx = p[2 * i] + (p[2 * j] - p[2 * i]) * u, sy = p[2 * i + 1] + (p[2 * j + 1] - p[2 * i + 1]) * u;
  Loop o = { sx, sy };
  for (int k = 1; k <= n; k++) { const int q = (i + k) % n; const double x = p[2 * q], y = p[2 * q + 1]; if (hyp(x - o[o.size() - 2], y - o[o.size() - 1]) > 1e-9) { o.push_back(x); o.push_back(y); } }
  if (o.size() >= 4 && hyp(o[o.size() - 2] - sx, o[o.size() - 1] - sy) < 1e-9) o.resize(o.size() - 2);
  return o;
}
Loop toLayer(const Loop& p, const Mat2& M) { Loop o(p.size()); for (size_t i = 0; i + 1 < p.size(); i += 2) apply(M, p[i], p[i + 1], o[i], o[i + 1]); return o; }
} // namespace

PathSet buildPaths(const BandGeom& g, const Params2& p, const Mat2& M) {
  PathSet S; S.emptyContour.assign(g.contours.size(), 0);
  const double Dc = g.E.Dc;
  for (size_t k = 0; k < g.contours.size(); k++) {
    const Loop& c = g.contours[k]; const double sk = g.outer[k] ? 1 : -1;
    Loops loops;
    if (std::fabs(Dc) < 1e-6) loops.push_back(c);
    else {
      const Loop region = g.outer[k] ? c : revPts(c);
      loops = offsetLoopsD(Loops{ region }, sk * Dc, Join::Round, 2.0);
      // D-62: drop false loops Clipper leaves in narrow inlets (every point much closer to the contour than |Dc|)
      const double need = std::fabs(Dc) - 0.5;
      loops.erase(std::remove_if(loops.begin(), loops.end(), [&](const Loop& l) {
        for (size_t i = 0; i + 1 < l.size(); i += 2) if (distToLoop(c, l[i], l[i + 1]) >= need) return false;
        return true; }), loops.end());
    }
    if (loops.empty()) { S.emptyContour[k] = 1; continue; }
    for (Loop& l : loops) {
      // direction in layer coordinates: on screen (y down) a positive shoelace area runs clockwise
      if ((area(toLayer(l, M)) > 0) != p.clockwise) l = revPts(l);
      const RingPos rp = startOnRing(toLayer(l, M), p.startDeg);
      Path P; P.contour = (int)k; P.pts = rotateLoop(l, rp.i, rp.u); P.cum = arcTable(P.pts); P.L = P.cum.back();
      if (P.L <= 1e-9 || P.pts.size() < 6) continue;
      const Loop Ly = toLayer(P.pts, M);
      double minX = 1e300, minY = 1e300, topX = 0;
      for (size_t i = 0; i + 1 < Ly.size(); i += 2) { if (Ly[i + 1] < minY) { minY = Ly[i + 1]; topX = Ly[i]; } minX = std::min(minX, Ly[i]); }
      switch (p.order) {
        case Order::TopLeft: P.orderKey[0] = minY; P.orderKey[1] = topX; break;
        case Order::Largest: P.orderKey[0] = -P.L; P.orderKey[1] = minY; break;
        case Order::Left: P.orderKey[0] = minX; P.orderKey[1] = minY; break;
        default: P.orderKey[0] = minY; P.orderKey[1] = minX; break;
      }
      S.paths.push_back(std::move(P));
    }
  }
  // order: by the primary key; keys within 0.5 px of a group's first count as equal and go by the secondary key
  std::vector<int> idx(S.paths.size()); std::iota(idx.begin(), idx.end(), 0);
  std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) { return S.paths[a].orderKey[0] < S.paths[b].orderKey[0]; });
  const double tol = p.order == Order::Largest ? 0.0 : 0.5;
  for (size_t i = 0; i < idx.size();) {
    size_t j = i + 1; while (j < idx.size() && S.paths[idx[j]].orderKey[0] - S.paths[idx[i]].orderKey[0] <= tol) j++;
    std::stable_sort(idx.begin() + i, idx.begin() + j, [&](int a, int b) { return S.paths[a].orderKey[1] < S.paths[b].orderKey[1]; });
    i = j;
  }
  S.order = idx;
  return S;
}

int segmentAt(const Path& P, double s) {
  s = std::fmod(s, P.L); if (s < 0) s += P.L;
  const int n = (int)(P.pts.size() / 2);
  int lo = 0, hi = n - 1; while (lo < hi) { const int m = (lo + hi + 1) >> 1; if (P.cum[m] <= s) lo = m; else hi = m - 1; }
  return lo;
}

void pointAtS(const Path& P, double s, double& x, double& y, double& tx, double& ty) {
  s = std::fmod(s, P.L); if (s < 0) s += P.L;
  const int n = (int)(P.pts.size() / 2), i = segmentAt(P, s), j = (i + 1) % n;
  const double seg = P.cum[i + 1] - P.cum[i], t = seg > 0 ? (s - P.cum[i]) / seg : 0;
  const double dx = P.pts[2 * j] - P.pts[2 * i], dy = P.pts[2 * j + 1] - P.pts[2 * i + 1], l = hyp(dx, dy);
  x = P.pts[2 * i] + dx * t; y = P.pts[2 * i + 1] + dy * t; tx = l > 0 ? dx / l : 1; ty = l > 0 ? dy / l : 0;
}

} // namespace fd2

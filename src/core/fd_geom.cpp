// Fuchidory - geometry stage. One-to-one port of the browser preview (the reference); see fd_geom.h.
#include "fd_geom.h"
#include "../kernels/fd_k_contour.h"
#include "fd_parallel.h"
#include "fd_grid.h"
#include "fd_prof.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <limits>
#include "clipper2/clipper.h"

namespace fd {

static const double PI = 3.14159265358979323846;
static inline double jsRound(double x) { return std::floor(x + 0.5); } // Math.round
static inline double sgn(double x) { return x > 0 ? 1.0 : x < 0 ? -1.0 : 0.0; }

// ---------------------------------------------------------------- matrices
Mat mMul(const Mat& m, const Mat& n) {
  Mat r;
  r[0] = m[0] * n[0] + m[2] * n[1]; r[1] = m[1] * n[0] + m[3] * n[1];
  r[2] = m[0] * n[2] + m[2] * n[3]; r[3] = m[1] * n[2] + m[3] * n[3];
  r[4] = m[0] * n[4] + m[2] * n[5] + m[4]; r[5] = m[1] * n[4] + m[3] * n[5] + m[5];
  return r;
}
Mat mInv(const Mat& m) {
  const double d = m[0] * m[3] - m[1] * m[2]; Mat r;
  r[0] = m[3] / d; r[1] = -m[1] / d; r[2] = -m[2] / d; r[3] = m[0] / d;
  r[4] = (m[2] * m[5] - m[3] * m[4]) / d; r[5] = (m[1] * m[4] - m[0] * m[5]) / d;
  return r;
}
Mat mT(double x, double y) { Mat r; r[4] = x; r[5] = y; return r; }
Mat mS(double x, double y) { Mat r; r[0] = x; r[3] = y; return r; }
Mat mR(double deg) { const double a = deg * PI / 180, c = std::cos(a), s = std::sin(a); Mat r; r[0] = c; r[1] = s; r[2] = -s; r[3] = c; return r; }
double mDet(const Mat& m) { return std::sqrt(std::fabs(m[0] * m[3] - m[1] * m[2])); }

// ---------------------------------------------------------------- A-2 contour tracing (marching squares)
// the loops of a list of links, from the lowest link start up (the order a scan of every edge point id gives)
Loops linkContours(std::vector<ContourLink>& L) {
  std::sort(L.begin(), L.end(), [](const ContourLink& x, const ContourLink& y) { return x.a < y.a; });
  const size_t n = L.size(); std::vector<uint8_t> used(n, 0);
  auto find = [&](int64_t id) -> long { size_t lo = 0, hi = n; while (lo < hi) { const size_t m = (lo + hi) >> 1; if (L[m].a < id) lo = m + 1; else hi = m; } return lo < n && L[lo].a == id ? (long)lo : -1; };
  Loops loops;
  for (size_t k = 0; k < n; k++) { if (used[k]) continue;
    const int64_t id = L[k].a; Loop pts; int64_t cur = id; long ck = (long)k; float x = L[k].ax, y = L[k].ay; long guard = 0;
    while (cur >= 0 && guard++ < 4000000) { pts.push_back(x); pts.push_back(y);
      int64_t nx = -1; if (ck >= 0 && !used[ck]) { nx = L[ck].b; x = L[ck].bx; y = L[ck].by; used[ck] = 1; }
      cur = nx; if (cur == id) break; if (cur >= 0) ck = find(cur); }
    if (pts.size() >= 6) loops.push_back(std::move(pts));
  }
  return loops;
}
// kernel K1 (src/kernels/fd_k_contour.h) over every cell (rows wholly inside or outside, and their neighbours, have none)
Loops extractContours(const float* alpha, int w, int h, double T) {
  ProfScope ps("contours");
  const int PW = w + 2, PH = h + 2;
  std::vector<uint8_t> rowState(PH); // 0 all outside, 1 all inside, 2 mixed (of the padded grid)
  parallelRows(PH, [&](int Y) { bool any = false, all = true;
    for (int X = 0; X < PW; X++) { const bool bb = fd_k1_v(alpha, w, h, X, Y) >= T; any = any || bb; all = all && bb; if (any && !all) break; }
    rowState[Y] = any ? (all ? 1 : 2) : 0; });
  std::vector<std::vector<ContourLink>> rows(PH - 1);
  parallelRows(PH - 1, [&](int Y) {
    if (rowState[Y] != 2 && rowState[Y] == rowState[Y + 1]) return;
    for (int X = 0; X < PW - 1; X++) { long long la[2], lb[2]; float pa[4], pb[4]; const int nl = fd_k1_cell(X, Y, alpha, w, h, T, la, lb, pa, pb);
      for (int q = 0; q < nl; q++) rows[Y].push_back(ContourLink{ la[q], lb[q], pa[2 * q], pa[2 * q + 1], pb[2 * q], pb[2 * q + 1] }); } });
  std::vector<ContourLink> L; { size_t tot = 0; for (const auto& r : rows) tot += r.size(); L.reserve(tot); for (const auto& r : rows) L.insert(L.end(), r.begin(), r.end()); }
  return linkContours(L);
}

// ---------------------------------------------------------------- polyline helpers
double area(const Loop& p) { double a = 0; const size_t n = p.size(); for (size_t i = 0; i < n; i += 2) { const size_t j = (i + 2) % n; a += p[i] * p[j + 1] - p[j] * p[i + 1]; } return a / 2; }
Loop mapPts(const Loop& p, const Mat& m) { Loop o(p.size()); for (size_t i = 0; i < p.size(); i += 2) { o[i] = m[0] * p[i] + m[2] * p[i + 1] + m[4]; o[i + 1] = m[1] * p[i] + m[3] * p[i + 1] + m[5]; } return o; }
Loop revPts(const Loop& p) { Loop o; o.reserve(p.size()); for (long i = (long)p.size() - 2; i >= 0; i -= 2) { o.push_back(p[i]); o.push_back(p[i + 1]); } return o; }

Loop rdpClosed(const Loop& p, double eps) {
  const int n = (int)(p.size() / 2); if (n < 4 || eps <= 0) return p;
  int far = 0; double fd = -1; for (int i = 1; i < n; i++) { const double d = (p[2 * i] - p[0]) * (p[2 * i] - p[0]) + (p[2 * i + 1] - p[1]) * (p[2 * i + 1] - p[1]); if (d > fd) { fd = d; far = i; } }
  std::vector<uint8_t> keep(n, 0); keep[0] = keep[far] = 1;
  std::vector<std::pair<int, int>> stack = { { 0, far }, { far, n } };
  while (!stack.empty()) {
    const auto ab = stack.back(); stack.pop_back(); const int a = ab.first, b = ab.second;
    const double ax = p[2 * (a % n)], ay = p[2 * (a % n) + 1], bx = p[2 * (b % n)], by = p[2 * (b % n) + 1];
    const double dx = bx - ax, dy = by - ay, L = hyp(dx, dy); double md = -1; int mi = -1;
    for (int k = a + 1; k < b; k++) { const int i = k % n; const double qx = p[2 * i] - ax, qy = p[2 * i + 1] - ay; const double d = L > 0 ? std::fabs(qx * dy - qy * dx) / L : hyp(qx, qy); if (d > md) { md = d; mi = k; } }
    if (md > eps) { keep[mi % n] = 1; stack.push_back({ a, mi }); stack.push_back({ mi, b }); }
  }
  Loop o; for (int i = 0; i < n; i++) if (keep[i]) { o.push_back(p[2 * i]); o.push_back(p[2 * i + 1]); }
  return o.size() >= 6 ? o : p;
}

Loop smoothClosed(const Loop& p, double sigma) {
  if (sigma <= 0) return p;
  const int n = (int)(p.size() / 2); double L = 0; for (int i = 0; i < n; i++) { const int j = (i + 1) % n; L += hyp(p[2 * j] - p[2 * i], p[2 * j + 1] - p[2 * i + 1]); }
  const int m = std::max(8, (int)jsRound(L / std::max(0.5, sigma / 3))); const double step = L / m;
  std::vector<double> rs(m * 2); int seg = 0; double acc = 0;
  auto sl = [&](int i) { const int j = (i + 1) % n; return hyp(p[2 * j] - p[2 * i], p[2 * j + 1] - p[2 * i + 1]); };
  double segLen = sl(0);
  for (int k = 0; k < m; k++) { const double target = k * step; while (acc + segLen < target && seg < n - 1) { acc += segLen; seg++; segLen = sl(seg); }
    const double t = segLen > 0 ? (target - acc) / segLen : 0; const int j = (seg + 1) % n;
    rs[2 * k] = p[2 * seg] + (p[2 * j] - p[2 * seg]) * t; rs[2 * k + 1] = p[2 * seg + 1] + (p[2 * j + 1] - p[2 * seg + 1]) * t; }
  const int K = std::min((int)std::ceil(3 * sigma / step), m / 2 - 1); std::vector<double> wts; double ws = 0;
  for (int k = -K; k <= K; k++) { const double w = std::exp(-0.5 * (k * step / sigma) * (k * step / sigma)); wts.push_back(w); ws += w; }
  Loop o(m * 2);
  for (int i = 0; i < m; i++) { double x = 0, y = 0; for (int k = -K; k <= K; k++) { const int q = ((i + k) % m + m) % m; x += rs[2 * q] * wts[k + K]; y += rs[2 * q + 1] * wts[k + K]; } o[2 * i] = x / ws; o[2 * i + 1] = y / ws; }
  return rdpClosed(o, 0.05);
}

void centroidOf(const Loop& p, double& cx, double& cy) {
  const int n = (int)(p.size() / 2); double a = 0; cx = 0; cy = 0;
  for (int i = 0; i < n; i++) { const int j = (i + 1) % n; const double cr = p[2 * i] * p[2 * j + 1] - p[2 * j] * p[2 * i + 1]; a += cr; cx += (p[2 * i] + p[2 * j]) * cr; cy += (p[2 * i + 1] + p[2 * j + 1]) * cr; }
  if (std::fabs(a) < 1e-9) { double sx = 0, sy = 0; for (int i = 0; i < n; i++) { sx += p[2 * i]; sy += p[2 * i + 1]; } cx = sx / n; cy = sy / n; return; }
  cx /= 3 * a; cy /= 3 * a;
}

static std::vector<double> arcTable(const Loop& pts, int n) { std::vector<double> cum(n + 1, 0.0); for (int i = 1; i <= n; i++) { const int a = i - 1, b = i % n; cum[i] = cum[i - 1] + hyp(pts[2 * b] - pts[2 * a], pts[2 * b + 1] - pts[2 * a + 1]); } return cum; }

RingPos startOnRing(const Loop& p, double deg) {
  const int n = (int)(p.size() / 2); const double th = deg * PI / 180, dx = std::sin(th), dy = -std::cos(th), tol = 1;
  auto hAt = [&](int i) { return p[2 * i] * dx + p[2 * i + 1] * dy; };
  double hmax = -std::numeric_limits<double>::infinity(); int im = 0; for (int i = 0; i < n; i++) { const double hv = hAt(i); if (hv > hmax) { hmax = hv; im = i; } }
  const double lim = hmax - tol; const auto cum = arcTable(p, n); const double L = cum[n];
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

int windingAt(double x, double y, const Loop& p) {
  int w = 0; const int n = (int)(p.size() / 2);
  for (int i = 0; i < n; i++) { const int j = (i + 1) % n; const double y0 = p[2 * i + 1], y1 = p[2 * j + 1];
    if (y0 <= y) { if (y1 > y && (p[2 * j] - p[2 * i]) * (y - y0) - (x - p[2 * i]) * (y1 - y0) > 0) w++; }
    else if (y1 <= y && (p[2 * j] - p[2 * i]) * (y - y0) - (x - p[2 * i]) * (y1 - y0) < 0) w--; }
  return w;
}
int windingAt(double x, double y, const Loops& loops) { int w = 0; for (const auto& p : loops) w += windingAt(x, y, p); return w; }

// ---------------------------------------------------------------- A-3 corners
static std::vector<double> turnAngles(const Loop& pts, int n) {
  std::vector<double> turn(n);
  for (int i = 0; i < n; i++) { const int a = (i - 1 + n) % n, b = (i + 1) % n;
    const double ex = pts[2 * i] - pts[2 * a], ey = pts[2 * i + 1] - pts[2 * a + 1], fx = pts[2 * b] - pts[2 * i], fy = pts[2 * b + 1] - pts[2 * i + 1];
    turn[i] = std::atan2(ex * fy - ey * fx, ex * fx + ey * fy); }
  return turn;
}
static void windowVisit(int n, const std::vector<double>& cum, double L, int i, double w, const std::function<void(int)>& f) {
  f(i); const int half = n / 2;
  auto arcd = [&](int a, int b) { const double d = std::fabs(cum[b] - cum[a]); return std::min(d, L - d); };
  for (int k = 1; k <= half; k++) { const int j = (i + k) % n; if (arcd(i, j) > w) break; f(j); }
  for (int k = 1; k < n - half; k++) { const int j = (i - k + n) % n; if (arcd(i, j) > w) break; f(j); }
}
struct Corner { int i; double s; };
static std::vector<Corner> findCorners(const Loop& pts, int n, const std::vector<double>& cum, const std::vector<double>& turn, double w1, double minDeg) {
  const double L = cum[n]; std::vector<double> score(n);
  for (int i = 0; i < n; i++) { double a = 0, b = 0; windowVisit(n, cum, L, i, w1, [&](int j) { a += turn[j]; }); windowVisit(n, cum, L, i, 4 * w1, [&](int j) { b += turn[j]; }); score[i] = std::fabs(a) - std::fabs(b) / 4; }
  const double thr = 0.75 * minDeg * PI / 180; std::vector<Corner> out;
  for (int i = 0; i < n; i++) {
    if (score[i] < thr) continue; bool ok = true;
    windowVisit(n, cum, L, i, w1, [&](int j) { if (j != i && (score[j] > score[i] || (score[j] == score[i] && j < i))) ok = false; });
    if (!ok) continue;
    double ws = 0, sw = 0;
    windowVisit(n, cum, L, i, w1, [&](int j) { double d = cum[j] - cum[i]; if (d > L / 2) d -= L; if (d < -L / 2) d += L; const double wt = std::fabs(turn[j]); ws += wt * d; sw += wt; });
    out.push_back({ i, std::fmod(std::fmod(cum[i] + (sw > 0 ? ws / sw : 0), L) + L, L) });
  }
  std::stable_sort(out.begin(), out.end(), [](const Corner& a, const Corner& b) { return a.s < b.s; });
  return out;
}
static void pointAt(const Loop& pts, int n, const std::vector<double>& cum, double s, double& x, double& y) {
  const double L = cum[n]; s = std::fmod(std::fmod(s, L) + L, L);
  int lo = 0, hi = n - 1; while (lo < hi) { const int m = (lo + hi + 1) >> 1; if (cum[m] <= s) lo = m; else hi = m - 1; }
  const int b = (lo + 1) % n; const double seg = cum[lo + 1] - cum[lo], t = seg > 0 ? (s - cum[lo]) / seg : 0;
  x = pts[2 * lo] + (pts[2 * b] - pts[2 * lo]) * t; y = pts[2 * lo + 1] + (pts[2 * b + 1] - pts[2 * lo + 1]) * t;
}

Loop sharpenCorners(const Loop& p, double w1, double minDeg) {
  const int n = (int)(p.size() / 2); if (n < 6) return p;
  const auto cum = arcTable(p, n); const double L = cum[n]; if (L < 20 * w1) return p;
  const auto turn = turnAngles(p, n); const auto corners = findCorners(p, n, cum, turn, w1, minDeg); if (corners.empty()) return p;
  std::vector<int> replIdx(n, -1); std::vector<double> replXY; std::vector<uint8_t> drop(n, 0);
  for (size_t q = 0; q < corners.size(); q++) {
    const auto& c = corners[q];
    const double sc = c.s, sp = corners[(q - 1 + corners.size()) % corners.size()].s, sn = corners[(q + 1) % corners.size()].s;
    const double gapP = corners.size() == 1 ? L : std::fmod(std::fmod(sc - sp, L) + L, L), gapN = corners.size() == 1 ? L : std::fmod(std::fmod(sn - sc, L) + L, L);
    const double g = 1.5 * w1, Lf = std::min({ 8 * w1, gapP / 2 - g, gapN / 2 - g }); if (Lf < w1) continue;
    auto fit = [&](double s0, double s1, double out[4]) {
      const int k = std::max(4, (int)std::ceil(std::fabs(s1 - s0) / (0.25 * w1))); double mx = 0, my = 0; std::vector<double> ps;
      for (int i = 0; i <= k; i++) { double x, y; pointAt(p, n, cum, s0 + (s1 - s0) * i / k, x, y); ps.push_back(x); ps.push_back(y); mx += x; my += y; }
      const double cnt = (double)(ps.size() / 2); mx /= cnt; my /= cnt;
      double sxx = 0, syy = 0, sxy = 0; for (size_t i = 0; i < ps.size(); i += 2) { const double x = ps[i] - mx, y = ps[i + 1] - my; sxx += x * x; syy += y * y; sxy += x * y; }
      const double th = 0.5 * std::atan2(2 * sxy, sxx - syy); out[0] = mx; out[1] = my; out[2] = std::cos(th); out[3] = std::sin(th); };
    double F1[4], F2[4]; fit(sc - g - Lf, sc - g, F1); fit(sc + g, sc + g + Lf, F2);
    const double px1 = F1[0], py1 = F1[1], dx = F1[2], dy = F1[3], qx1 = F2[0], qy1 = F2[1], ex = F2[2], ey = F2[3];
    const double den = dx * ey - dy * ex; if (std::fabs(den) < 1e-6) continue;
    const double t = ((qx1 - px1) * ey - (qy1 - py1) * ex) / den; const double X = px1 + dx * t, Y = py1 + dy * t;
    double cx, cy; pointAt(p, n, cum, sc, cx, cy); if (hyp(X - cx, Y - cy) > 8 * w1) continue;
    windowVisit(n, cum, L, c.i, g, [&](int j) { drop[j] = 1; });
    replIdx[c.i] = (int)(replXY.size() / 2); replXY.push_back(X); replXY.push_back(Y);
  }
  Loop out; for (int i = 0; i < n; i++) { if (replIdx[i] >= 0) { out.push_back(replXY[2 * replIdx[i]]); out.push_back(replXY[2 * replIdx[i] + 1]); } else if (!drop[i]) { out.push_back(p[2 * i]); out.push_back(p[2 * i + 1]); } }
  return out.size() >= 6 ? out : p;
}

// ---------------------------------------------------------------- Clipper wrappers (1/64 px precision, as the preview)
static const double KSC = 64;
Loops offsetLoops(const Loops& loops, double delta, Join join, double miterLimit) {
  ProfScope ps("offset");
  if (loops.empty() || std::fabs(delta) * KSC < 0.5) return loops;
  Clipper2Lib::Paths64 paths;
  for (const auto& l : loops) { Clipper2Lib::Path64 q; q.reserve(l.size() / 2); for (size_t i = 0; i < l.size(); i += 2) q.emplace_back((int64_t)jsRound(l[i] * KSC), (int64_t)jsRound(l[i + 1] * KSC)); paths.push_back(std::move(q)); }
  Clipper2Lib::ClipperOffset co(std::max(2.0, miterLimit), 0.05 * KSC);
  const auto jt = join == Join::Round ? Clipper2Lib::JoinType::Round : join == Join::Miter ? Clipper2Lib::JoinType::Miter : Clipper2Lib::JoinType::Square;
  co.AddPaths(paths, jt, Clipper2Lib::EndType::Polygon);
  Clipper2Lib::Paths64 sol; co.Execute(delta * KSC, sol);
  // D-62: every point of a true offset lies |delta| away from the input (farther at mitred / squared corners). Clipper can
  // leave small false loops inside narrow inlets (e.g. where a stroke end nearly touches the next stroke), whose points are
  // all much closer; such loops are dropped. A loop is kept as soon as one of its points is at least |delta| - 0.5px away.
  SegGrid grid; size_t nseg = 0; for (const auto& l : loops) nseg += l.size() / 2;
  std::vector<double> segs; segs.reserve(nseg * 4);
  for (const auto& l : loops) { const size_t m = l.size() / 2; for (size_t k = 0; k < m; k++) { const size_t j = (k + 1) % m; segs.insert(segs.end(), { l[2 * k], l[2 * k + 1], l[2 * j], l[2 * j + 1] }); } }
  grid.build((int)(segs.size() / 4), [&](int i, double& ax, double& ay, double& bx, double& by) { ax = segs[4 * i]; ay = segs[4 * i + 1]; bx = segs[4 * i + 2]; by = segs[4 * i + 3]; }, std::max(4.0, std::fabs(delta) / 2));
  const double need = std::fabs(delta) - 0.5;
  auto farEnough = [&](double px, double py) { double b2 = 1e300;
    grid.query(px, py, [&](int i) { const double ax = segs[4 * i], ay = segs[4 * i + 1], ex = segs[4 * i + 2] - ax, ey = segs[4 * i + 3] - ay, l2 = ex * ex + ey * ey;
      double t = l2 > 0 ? ((px - ax) * ex + (py - ay) * ey) / l2 : 0; t = t < 0 ? 0 : t > 1 ? 1 : t; const double dx = ax + ex * t - px, dy = ay + ey * t - py; b2 = std::min(b2, dx * dx + dy * dy); }, [&] { return b2; });
    return b2 >= need * need; };
  Loops out;
  for (const auto& q : sol) { if (q.size() < 3) continue;
    bool real = false; for (const auto& pt : q) if (farEnough(pt.x / KSC, pt.y / KSC)) { real = true; break; }
    if (!real) continue;
    Loop o; o.reserve(q.size() * 2); for (const auto& pt : q) { o.push_back(pt.x / KSC); o.push_back(pt.y / KSC); } out.push_back(std::move(o)); }
  return out;
}

// ---------------------------------------------------------------- A-4 polygonize
static double h3i(double x, double y, double z, double seed) {
  auto toI32 = [](double v) -> uint32_t { return (uint32_t)(int32_t)(int64_t)v; };
  uint32_t h = toI32(x) * 374761393u ^ toI32(y) * 668265263u ^ toI32(z) * 1440662683u ^ toI32(seed) * 1103515245u;
  h = (h ^ (h >> 13)) * 1274126177u; h ^= h >> 16; return h / 4294967295.0 * 2 - 1;
}
static double vnoise3(double x, double y, double z, double seed) {
  const double xi = std::floor(x), yi = std::floor(y), zi = std::floor(z); const double xf = x - xi, yf = y - yi, zf = z - zi;
  auto q = [](double t) { return t * t * t * (t * (t * 6 - 15) + 10); }; const double fx = q(xf), fy = q(yf), fz = q(zf);
  auto L = [](double a, double b, double t) { return a + (b - a) * t; };
  return L(L(L(h3i(xi, yi, zi, seed), h3i(xi + 1, yi, zi, seed), fx), L(h3i(xi, yi + 1, zi, seed), h3i(xi + 1, yi + 1, zi, seed), fx), fy),
           L(L(h3i(xi, yi, zi + 1, seed), h3i(xi + 1, yi, zi + 1, seed), fx), L(h3i(xi, yi + 1, zi + 1, seed), h3i(xi + 1, yi + 1, zi + 1, seed), fx), fy), fz);
}

struct PolyV { Loop v; std::vector<double> sv; std::vector<uint8_t> ck; bool hasSv = false; Loop p; std::vector<double> cum; double L = 0; };

static PolyV polyVertices(const Loop& p0, double eps, double cornerDeg, double maxDev, double dfL) {
  PolyV R; const RingPos st = startOnRing(p0, 0); const Loop p = rotateLoop(p0, st.i, st.u); const int n = (int)(p.size() / 2);
  if (n < 3) { R.v = p0; return R; }
  const auto cum = arcTable(p, n); const double L = cum[n]; if (L < 1e-6) { R.v = p0; return R; }
  const auto turn = turnAngles(p, n); const double w1 = clampd(eps * 0.5, 1, 4);
  const auto corners = cornerDeg < 179.5 ? findCorners(p, n, cum, turn, w1, cornerDeg) : std::vector<Corner>();
  std::vector<double> tw = turn; for (const auto& c : corners) windowVisit(n, cum, L, c.i, w1 * 1.5, [&](int j) { tw[j] = 0; });
  std::vector<double> kap(n);
  for (int i = 0; i < n; i++) { const double la = cum[i] - cum[(i - 1 + n) % n] + (i == 0 ? L : 0), lb = cum[i + 1] - cum[i]; kap[i] = tw[i] / std::max(1e-6, (la + lb) / 2); }
  const double sig = std::max(2.0, eps); std::vector<double> ks(n);
  for (int i = 0; i < n; i++) { double a = 0, wsum = 0;
    windowVisit(n, cum, L, i, 3 * sig, [&](int j) { double d = cum[j] - cum[i]; if (d > L / 2) d -= L; if (d < -L / 2) d += L; const double wt = std::exp(-0.5 * (d / sig) * (d / sig)); a += std::fabs(kap[j]) * wt; wsum += wt; });
    ks[i] = a / wsum; }
  std::vector<double> Ncum(n + 1, 0.0);
  const double dd = dfL; auto rho = [&](int i) { const double k = std::fabs(ks[i % n]); return std::sqrt((k + dd * k * k) / (8 * eps)); };
  for (int i = 0; i < n; i++) Ncum[i + 1] = Ncum[i] + 0.5 * (rho(i) + rho(i + 1)) * (cum[i + 1] - cum[i]);
  auto Nat = [&](double s) { s = std::fmod(std::fmod(s, L) + L, L); int lo = 0, hi = n - 1; while (lo < hi) { const int m = (lo + hi + 1) >> 1; if (cum[m] <= s) lo = m; else hi = m - 1; }
    const double seg = cum[lo + 1] - cum[lo]; return Ncum[lo] + (seg > 0 ? (s - cum[lo]) / seg : 0) * (Ncum[lo + 1] - Ncum[lo]); };
  auto sAtN = [&](double target) { const double tot = Ncum[n]; int wraps = 0; while (target >= tot && tot > 0) { target -= tot; wraps++; }
    int lo = 0, hi = n - 1; while (lo < hi) { const int m = (lo + hi + 1) >> 1; if (Ncum[m] <= target) lo = m; else hi = m - 1; }
    const double dn = Ncum[lo + 1] - Ncum[lo]; return wraps * L + cum[lo] + (dn > 0 ? (target - Ncum[lo]) / dn : 0) * (cum[lo + 1] - cum[lo]); };
  std::vector<Corner> anchors = corners.empty() ? std::vector<Corner>{ { 0, 0.0 } } : corners;
  Loop out; std::vector<double> sv; std::vector<uint8_t> ck;
  for (size_t q = 0; q < anchors.size(); q++) {
    const auto& a = anchors[q]; const double sA = a.s, sB = q + 1 < anchors.size() ? anchors[q + 1].s : anchors[0].s + L;
    double dv = std::fabs(cum[a.i] - sA); dv = std::min(dv, L - dv);
    double ax, ay; if (dv < 1.5) { ax = p[2 * a.i]; ay = p[2 * a.i + 1]; } else pointAt(p, n, cum, sA, ax, ay);
    out.push_back(ax); out.push_back(ay); sv.push_back(sA); ck.push_back(corners.empty() ? 0 : 1);
    const double NA = Nat(sA), NB = NA + (sB < L ? Nat(sB) - NA : Ncum[n] - NA + Nat(sB - L));
    for (int k = 1; NA + k < NB - 1e-6; k++) { const double s = sAtN(NA + k); if (s >= sB - 1e-6) break; double x, y; pointAt(p, n, cum, s, x, y); out.push_back(x); out.push_back(y); sv.push_back(s); ck.push_back(0); }
  }
  if (out.size() < 6) {
    Loop o; for (int k = 0; k < 3; k++) { double x, y; pointAt(p, n, cum, k * L / 3, x, y); o.push_back(x); o.push_back(y); }
    R.v = o; R.sv = { 0, L / 3, 2 * L / 3 }; R.ck = { 0, 0, 0 }; R.hasSv = true; R.p = p; R.cum = cum; R.L = L; return R;
  }
  for (int pass = 0; pass < 6; pass++) {
    bool added = false; const int m = (int)(out.size() / 2);
    for (int i = m - 1; i >= 0; i--) {
      const int j = (i + 1) % m; const double ax = out[2 * i], ay = out[2 * i + 1], dx = out[2 * j] - ax, dy = out[2 * j + 1] - ay, l = hyp(dx, dy); if (l < 1e-9) continue;
      double s0 = sv[i], s1 = i + 1 < m ? sv[i + 1] : sv[0] + L; const double o = std::floor(s0 / L) * L; s0 -= o; s1 -= o;
      double best = std::min(2 * eps, maxDev > 0 ? maxDev : std::numeric_limits<double>::infinity()); double bs = -1;
      for (int k = 0; k < n; k++) { double sk = cum[k]; if (sk <= s0) sk += L; if (sk <= s0 || sk >= s1) continue;
        const double d = std::fabs((p[2 * k] - ax) * dy - (p[2 * k + 1] - ay) * dx) / l; if (d > best) { best = d; bs = sk + o; } }
      if (bs >= 0) { double x, y; pointAt(p, n, cum, bs, x, y); out.insert(out.begin() + 2 * i + 2, { x, y }); sv.insert(sv.begin() + i + 1, bs); ck.insert(ck.begin() + i + 1, 0); added = true; }
    }
    if (!added) break;
  }
  R.v = out; R.sv = sv; R.ck = ck; R.hasSv = true; R.p = p; R.cum = cum; R.L = L; return R;
}

static Loop containPolygon(const Loop& v, const std::vector<double>& sv, const Loop& p, const std::vector<double>& cum, double L, double nSign, double slack) {
  const int m = (int)(v.size() / 2); if (m < 3) return v;
  const int n = (int)(p.size() / 2);
  std::vector<double> NX(m), NY(m), sh(m);
  auto firstAfter = [&](double x) { int lo = 0, hi = n; while (lo < hi) { const int mid = (lo + hi) >> 1; if (cum[mid] <= x) lo = mid + 1; else hi = mid; } return lo; };
  for (int i = 0; i < m; i++) {
    const int j = (i + 1) % m; const double ax = v[2 * i], ay = v[2 * i + 1], dx = v[2 * j] - ax, dy = v[2 * j + 1] - ay, l = hyp(dx, dy);
    const double ux = l > 1e-9 ? dx / l : 0, uy = l > 1e-9 ? dy / l : 0;
    const double nx = nSign * uy, ny = -nSign * ux; NX[i] = nx; NY[i] = ny;
    double s0 = sv[i], s1 = i + 1 < m ? sv[i + 1] : sv[0] + L; const double o = std::floor(s0 / L) * L; s0 -= o; s1 -= o;
    double mx = 0;
    if (l > 1e-9) { int k = firstAfter(s0); double base = 0;
      for (int guard = 0; guard <= n + 1; guard++) { if (k >= n) { k = 0; base += L; } if (cum[k] + base >= s1) break;
        const double d = (p[2 * k] - ax) * nx + (p[2 * k + 1] - ay) * ny; if (d > mx) mx = d; k++; } }
    sh[i] = std::max(0.0, mx - slack);
  }
  Loop out;
  for (int i = 0; i < m; i++) {
    const int h = (i - 1 + m) % m; const double a = sh[h], b = sh[i], hx = NX[h], hy = NY[h], ix = NX[i], iy = NY[i], vx = v[2 * i], vy = v[2 * i + 1];
    if (a <= 1e-9 && b <= 1e-9) { out.push_back(vx); out.push_back(vy); continue; }
    double mx, my; bool both = false;
    if (a * (hx * ix + hy * iy) >= b - 1e-9) { mx = a * hx; my = a * hy; }
    else if (b * (hx * ix + hy * iy) >= a - 1e-9) { mx = b * ix; my = b * iy; }
    else { both = true; const double det = hx * iy - hy * ix;
      if (std::fabs(det) > 1e-6) { mx = (a * iy - b * hy) / det; my = (hx * b - ix * a) / det; } else { mx = a * hx + b * ix; my = a * hy + b * iy; } }
    const double lim = 1.5 * std::max(a, b), ml = hyp(mx, my);
    if (!both || ml <= lim) { out.push_back(vx + mx); out.push_back(vy + my); continue; }
    const double ux = mx / ml, uy = my / ml;
    auto cut = [&](double nx, double ny, double c, double& rx, double& ry) { const double det = nx * uy - ny * ux;
      if (std::fabs(det) < 1e-9) { rx = ux * lim; ry = uy * lim; } else { rx = (c * uy - ny * lim) / det; ry = (nx * lim - ux * c) / det; } };
    double q1x, q1y, q2x, q2y; cut(hx, hy, a, q1x, q1y); cut(ix, iy, b, q2x, q2y);
    out.push_back(vx + q1x); out.push_back(vy + q1y); out.push_back(vx + q2x); out.push_back(vy + q2y);
  }
  return out;
}

Loops polygonize(const Loops& loopsW, const Params& A, const Mat& w2l, const Mat& l2w, double frameNo, bool farOuter, double preS, double slack, double farL) {
  const double eps = std::max(0.25, A.polySimplify), J = A.polyRough; const int detail = std::max(0, A.polyDetail);
  double tt = 0; if (A.polyMotion == PolyMotion::Smooth) tt = A.polySpeed * frameNo / 30; else if (A.polyMotion == PolyMotion::Boil) tt = std::floor(frameNo / std::max(1, A.polyHold)) * 1.618;
  const double cell = std::max(6.0, eps * 2);
  Loops loopsL; for (const auto& l : loopsW) loopsL.push_back(mapPts(l, w2l));
  Loops out;
  for (const auto& lL : loopsL) {
    PolyV pv = polyVertices(smoothClosed(lL, preS), eps, A.polyCorner, 1.5 * slack, farL); Loop v = pv.v; std::vector<double> sv = pv.sv; bool hasSv = pv.hasSv;
    if (!pv.ck.empty()) {
      const int nL = (int)(lL.size() / 2); const double r2 = (2 * preS + 0.5) * (2 * preS + 0.5);
      for (size_t i = 0; i < pv.ck.size(); i++) { if (!pv.ck[i]) continue; double bd = r2, bx = 0, by = 0; bool hit = false;
        for (int k = 0; k < nL; k++) { const double dx = lL[2 * k] - v[2 * i], dy = lL[2 * k + 1] - v[2 * i + 1], d = dx * dx + dy * dy; if (d < bd) { bd = d; bx = lL[2 * k]; by = lL[2 * k + 1]; hit = true; } }
        if (hit) { double best = -1, sx = bx, sy = by;
          for (int k = 0; k < nL; k++) { const double dx = lL[2 * k] - v[2 * i], dy = lL[2 * k + 1] - v[2 * i + 1]; if (dx * dx + dy * dy > r2) continue;
            const int a = (k - 1 + nL) % nL, b2 = (k + 1) % nL; const double ex = lL[2 * k] - lL[2 * a], ey = lL[2 * k + 1] - lL[2 * a + 1], fx = lL[2 * b2] - lL[2 * k], fy = lL[2 * b2 + 1] - lL[2 * k + 1];
            const double t = std::fabs(std::atan2(ex * fy - ey * fx, ex * fx + ey * fy)); if (t > best) { best = t; sx = lL[2 * k]; sy = lL[2 * k + 1]; } }
          v[2 * i] = sx; v[2 * i + 1] = sy; } }
      const int m = (int)pv.ck.size(); std::vector<uint8_t> keep(m, 1); auto near = [&](int i, int j) { return hyp(v[2 * i] - v[2 * j], v[2 * i + 1] - v[2 * j + 1]); };
      for (int i = 0; i < m; i++) { if (pv.ck[i]) continue; const int js[2] = { (i - 1 + m) % m, (i + 1) % m }; for (int j : js) if (pv.ck[j] && near(i, j) < 2) keep[i] = 0; }
      for (int i = 0; i < m; i++) { const int j = (i + 1) % m; if (keep[i] && keep[j] && j != i && near(i, j) < 1) keep[pv.ck[j] && !pv.ck[i] ? i : j] = 0; }
      int cnt = 0; for (int i = 0; i < m; i++) cnt += keep[i];
      if (cnt >= 3) { Loop nv; std::vector<double> ns; for (int i = 0; i < m; i++) if (keep[i]) { nv.push_back(v[2 * i]); nv.push_back(v[2 * i + 1]); ns.push_back(sv[i]); } v = nv; sv = ns; }
    }
    for (int guard = 0; guard < 50 && v.size() >= 8; guard++) {
      const int m = (int)(v.size() / 2);
      auto tr = [&](int i) { const int a = (i - 1 + m) % m, b = (i + 1) % m; const double ex = v[2 * i] - v[2 * a], ey = v[2 * i + 1] - v[2 * a + 1], fx = v[2 * b] - v[2 * i], fy = v[2 * b + 1] - v[2 * i + 1];
        return std::fabs(std::atan2(ex * fy - ey * fx, ex * fx + ey * fy)); };
      int hit = -1; for (int i = 0; i < m; i++) if (tr(i) > 2.618 && tr((i + 1) % m) > 2.618) { hit = (i + 1) % m; break; }
      if (hit < 0) break;
      v.erase(v.begin() + 2 * hit, v.begin() + 2 * hit + 2); if (hasSv) sv.erase(sv.begin() + hit);
    }
    if (detail > 0) { Loop o; std::vector<double> so; const int m = (int)(v.size() / 2);
      for (int i = 0; i < m; i++) { const int j = (i + 1) % m; const double s0 = hasSv ? sv[i] : 0, s1 = hasSv ? (i + 1 < m ? sv[i + 1] : sv[0] + pv.L) : 0;
        for (int k = 0; k <= detail; k++) { const double t = (double)k / (detail + 1); o.push_back(v[2 * i] + (v[2 * j] - v[2 * i]) * t); o.push_back(v[2 * i + 1] + (v[2 * j + 1] - v[2 * i + 1]) * t); so.push_back(s0 + (s1 - s0) * t); } }
      v = o; if (hasSv) sv = so; }
    if (J > 0) { for (size_t i = 0; i < v.size(); i += 2) { const double x = v[i] / cell, y = v[i + 1] / cell;
      v[i] += J * vnoise3(x, y, tt, A.polySeed * 2 + 1); v[i + 1] += J * vnoise3(x + 71.3, y - 37.9, tt + 13.1, A.polySeed * 2 + 2); } }
    if (hasSv) {
      const int n = (int)(lL.size() / 2); int k = 0; double best = -1; for (int i = 0; i < n; i++) { const int j = (i + 1) % n; const double l = hyp(lL[2 * j] - lL[2 * i], lL[2 * j + 1] - lL[2 * i + 1]); if (l > best) { best = l; k = i; } }
      const int j = (k + 1) % n; const double ux = (lL[2 * j] - lL[2 * k]) / best, uy = (lL[2 * j + 1] - lL[2 * k + 1]) / best, e = std::min(0.25, best * 0.25);
      const bool filledLeft = windingAt((lL[2 * k] + lL[2 * j]) / 2 - uy * e, (lL[2 * k + 1] + lL[2 * j + 1]) / 2 + ux * e, loopsL) != 0;
      v = containPolygon(v, sv, pv.p, pv.cum, pv.L, (filledLeft ? 1 : -1) * (farOuter ? 1 : -1), slack); }
    out.push_back(mapPts(v, l2w));
  }
  return out;
}

// ---------------------------------------------------------------- A-7 path tables
PathTable buildPathTable(const Loop& pts, double Dc, bool filledLeft) {
  PathTable T; const int n = (int)(pts.size() / 2); T.n = n; T.pts = pts;
  T.u.assign(2 * n, 0); T.nr.assign(2 * n, 0); T.len.assign(n, 0);
  for (int i = 0; i < n; i++) { const int j = (i + 1) % n; const double dx = pts[2 * j] - pts[2 * i], dy = pts[2 * j + 1] - pts[2 * i + 1], l = hyp(dx, dy); T.len[i] = l;
    const double ux = l > 0 ? dx / l : 1, uy = l > 0 ? dy / l : 0; T.u[2 * i] = ux; T.u[2 * i + 1] = uy;
    if (filledLeft) { T.nr[2 * i] = uy; T.nr[2 * i + 1] = -ux; } else { T.nr[2 * i] = -uy; T.nr[2 * i + 1] = ux; } }
  T.theta.assign(n, 0); T.conv.assign(n, 0); T.sh.assign(n, 0); T.arc.assign(n, 0);
  const double aD = std::fabs(Dc), sD = sgn(Dc);
  for (int i = 0; i < n; i++) { const int a = (i - 1 + n) % n;
    const double th = std::atan2(T.u[2 * a] * T.u[2 * i + 1] - T.u[2 * a + 1] * T.u[2 * i], T.u[2 * a] * T.u[2 * i] + T.u[2 * a + 1] * T.u[2 * i + 1]); T.theta[i] = th;
    T.conv[i] = (int8_t)(sgn(th) * (filledLeft ? 1 : -1));
    const double sg = T.conv[i] * sD;
    if (sg > 0) T.arc[i] = aD * std::fabs(th); else if (sg < 0) T.sh[i] = aD * std::tan(std::min(std::fabs(th), 3.0) / 2); }
  T.Sarc.assign(n, 0); T.Sseg.assign(n, 0); T.c.assign(n, 0); double s = 0;
  for (int i = 0; i < n; i++) { T.Sarc[i] = s; s += T.arc[i]; T.Sseg[i] = s; T.c[i] = std::max(0.0, T.len[i] - T.sh[i] - T.sh[(i + 1) % n]); s += T.c[i]; }
  T.L = s; T.Dc = Dc; T.aD = aD; T.sD = sD;
  return T;
}

} // namespace fd

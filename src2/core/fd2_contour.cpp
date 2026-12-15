// Fuchidory2 - contours. Copied from src/core/fd_geom.cpp (linkContours .. sharpenCorners), behaviour unchanged.
#include "fd2_contour.h"
#include "fd_k_contour.h"
#include "fd2_parallel.h"
#include <algorithm>
#include <cstdint>
#include <functional>
#include <limits>
#include <utility>

namespace fd2 {

static const double PI = 3.14159265358979323846;
static inline double jsRound(double x) { return std::floor(x + 0.5); }

Edges edgesOf(const Params2& p) {
  const double S = p.size * p.scale, D = p.distance * p.scale;
  double Dn, Df;
  switch (p.position) {
    case Position::Outside: Dn = D; Df = D + S; break;
    case Position::Center: Dn = D - S / 2; Df = D + S / 2; break;
    default: Dn = -D; Df = -D - S; break;
  }
  return Edges{ Dn, Df, (Dn + Df) / 2, S, S / 2, std::max(std::fabs(Dn), std::fabs(Df)) };
}

namespace {
struct ContourLink { int64_t a, b; float ax, ay, bx, by; };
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
} // namespace

Loops extractContours(const float* alpha, int w, int h, double T) {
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

double area(const Loop& p) { double a = 0; const size_t n = p.size(); for (size_t i = 0; i < n; i += 2) { const size_t j = (i + 2) % n; a += p[i] * p[j + 1] - p[j] * p[i + 1]; } return a / 2; }
// filled on the left (K1's convention): an outer contour's shoelace area is positive, a hole's negative (measured: contour_disc)
bool isOuter(const Loop& p) { return area(p) > 0; }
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

std::vector<double> arcTable(const Loop& pts) { const int n = (int)(pts.size() / 2); std::vector<double> cum(n + 1, 0.0); for (int i = 1; i <= n; i++) { const int a = i - 1, b = i % n; cum[i] = cum[i - 1] + hyp(pts[2 * b] - pts[2 * a], pts[2 * b + 1] - pts[2 * a + 1]); } return cum; }

int windingAt(double x, double y, const Loop& p) {
  int w = 0; const int n = (int)(p.size() / 2);
  for (int i = 0; i < n; i++) { const int j = (i + 1) % n; const double y0 = p[2 * i + 1], y1 = p[2 * j + 1];
    if (y0 <= y) { if (y1 > y && (p[2 * j] - p[2 * i]) * (y - y0) - (x - p[2 * i]) * (y1 - y0) > 0) w++; }
    else if (y1 <= y && (p[2 * j] - p[2 * i]) * (y - y0) - (x - p[2 * i]) * (y1 - y0) < 0) w--; }
  return w;
}

// ---------------------------------------------------------------- A-3 corners
namespace {
std::vector<double> turnAngles(const Loop& pts, int n) {
  std::vector<double> turn(n);
  for (int i = 0; i < n; i++) { const int a = (i - 1 + n) % n, b = (i + 1) % n;
    const double ex = pts[2 * i] - pts[2 * a], ey = pts[2 * i + 1] - pts[2 * a + 1], fx = pts[2 * b] - pts[2 * i], fy = pts[2 * b + 1] - pts[2 * i + 1];
    turn[i] = std::atan2(ex * fy - ey * fx, ex * fx + ey * fy); }
  return turn;
}
void windowVisit(int n, const std::vector<double>& cum, double L, int i, double w, const std::function<void(int)>& f) {
  f(i); const int half = n / 2;
  auto arcd = [&](int a, int b) { const double d = std::fabs(cum[b] - cum[a]); return std::min(d, L - d); };
  for (int k = 1; k <= half; k++) { const int j = (i + k) % n; if (arcd(i, j) > w) break; f(j); }
  for (int k = 1; k < n - half; k++) { const int j = (i - k + n) % n; if (arcd(i, j) > w) break; f(j); }
}
struct Corner { int i; double s; };
std::vector<Corner> findCorners(const Loop& pts, int n, const std::vector<double>& cum, const std::vector<double>& turn, double w1, double minDeg) {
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
void pointAt(const Loop& pts, int n, const std::vector<double>& cum, double s, double& x, double& y) {
  const double L = cum[n]; s = std::fmod(std::fmod(s, L) + L, L);
  int lo = 0, hi = n - 1; while (lo < hi) { const int m = (lo + hi + 1) >> 1; if (cum[m] <= s) lo = m; else hi = m - 1; }
  const int b = (lo + 1) % n; const double seg = cum[lo + 1] - cum[lo], t = seg > 0 ? (s - cum[lo]) / seg : 0;
  x = pts[2 * lo] + (pts[2 * b] - pts[2 * lo]) * t; y = pts[2 * lo + 1] + (pts[2 * b + 1] - pts[2 * lo + 1]) * t;
}
} // namespace

Loop sharpenCorners(const Loop& p, double w1, double minDeg) {
  const int n = (int)(p.size() / 2); if (n < 6) return p;
  const auto cum = arcTable(p); const double L = cum[n]; if (L < 20 * w1) return p;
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

} // namespace fd2

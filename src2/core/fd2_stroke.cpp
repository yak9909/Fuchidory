// Fuchidory2 - the colour along the visible pieces of the paths
#include "fd2_stroke.h"
#include "fd2_contour.h"
#include <algorithm>
#include <cmath>

namespace fd2 {

namespace {
struct Pts { std::vector<double> x, y, s; };
// the points of the path over [a, b] (b may pass L once)
Pts cut(const Path& P, double a, double b, bool closed) {
  Pts q; const int n = (int)(P.pts.size() / 2);
  auto push = [&](double x, double y, double s) { if (!q.x.empty() && hyp(x - q.x.back(), y - q.y.back()) < 1e-6) return; q.x.push_back(x); q.y.push_back(y); q.s.push_back(s); };
  if (closed) { for (int i = 0; i < n; i++) push(P.pts[2 * i], P.pts[2 * i + 1], P.cum[i]); return q; }
  double x, y, tx, ty; pointAtS(P, a, x, y, tx, ty); push(x, y, a);
  for (int turn = 0; turn < 2; turn++) for (int i = 0; i < n; i++) { const double s = P.cum[i] + turn * P.L; if (s > a + 1e-9 && s < b - 1e-9) push(P.pts[2 * i], P.pts[2 * i + 1], s); }
  pointAtS(P, b, x, y, tx, ty); push(x, y, b);
  return q;
}
} // namespace

void colorSegs(const Path& P, const Interval& I, std::vector<ColorSeg>& out) {
  const Pts q = cut(P, I.a, I.b, I.closed); const int m = (int)q.x.size(); const bool blur = I.closed || (I.a < P.L && I.b > P.L);
  if (m == 1) out.push_back({ q.x[0], q.y[0], q.x[0], q.y[0], I.a, I.b, I.path, blur });
  for (int i = 0; i + 1 < m; i++) out.push_back({ q.x[i], q.y[i], q.x[i + 1], q.y[i + 1], q.s[i], q.s[i + 1], I.path, blur });
  if (I.closed && m > 1) out.push_back({ q.x[m - 1], q.y[m - 1], q.x[0], q.y[0], q.s[m - 1], P.L, I.path, blur });
}
void nearestOn(const ColorSeg& g, double x, double y, double& d, double& s) {
  const double dx = g.bx - g.ax, dy = g.by - g.ay, l2 = dx * dx + dy * dy, t = l2 > 0 ? clampd(((x - g.ax) * dx + (y - g.ay) * dy) / l2, 0, 1) : 0;
  d = hyp(g.ax + dx * t - x, g.ay + dy * t - y); s = g.s0 + (g.s1 - g.s0) * t;
}

} // namespace fd2

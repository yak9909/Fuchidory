// Fuchidory2 - the stroke of the visible pieces, as polygons
#include "fd2_stroke.h"
#include "fd2_contour.h"
#include "fd2_parallel.h"
#include "clipper2/clipper.h"
#include <algorithm>
#include <cmath>

namespace fd2 {

namespace {
const double PI = 3.14159265358979323846, SC = 1e4;   // Clipper's units: 1e-4 px
using Clipper2Lib::Paths64; using Clipper2Lib::Path64;

Paths64 toClip(const Loops& L) { Paths64 o; o.reserve(L.size()); for (const Loop& l : L) { Path64 q; q.reserve(l.size() / 2); for (size_t i = 0; i + 1 < l.size(); i += 2) q.emplace_back((int64_t)std::llround(l[i] * SC), (int64_t)std::llround(l[i + 1] * SC)); o.push_back(std::move(q)); } return o; }
Loops fromClip(const Paths64& P) { Loops o; for (const Path64& q : P) { if (q.size() < 3) continue; Loop l; l.reserve(q.size() * 2); for (const auto& p : q) { l.push_back(p.x / SC); l.push_back(p.y / SC); } o.push_back(std::move(l)); } return o; }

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
double arcStep(double r) { const double tol = 0.02; return r <= tol ? PI / 2 : std::min(PI / 4, 2 * std::acos(1 - tol / r)); }
void addPart(Loops& out, Loop l) { const double A = area(l); if (std::fabs(A) < 1e-9) return; out.push_back(A > 0 ? std::move(l) : revPts(l)); }   // one orientation
// the sector around (x, y) from direction (ux, uy) turned by `turn` radians, radius r
void addSector(Loops& out, double x, double y, double ux, double uy, double turn, double r) {
  const int k = std::max(1, (int)std::ceil(std::fabs(turn) / arcStep(r))); Loop l = { x, y };
  for (int i = 0; i <= k; i++) { const double t = turn * i / k, c = std::cos(t), s = std::sin(t); l.push_back(x + r * (ux * c - uy * s)); l.push_back(y + r * (ux * s + uy * c)); }
  addPart(out, std::move(l));
}
// the join at a vertex on one side (dist: the signed offset along the normal n = (ty, -tx)), between the unit tangents t0, t1
void addJoin(Loops& out, double x, double y, double t0x, double t0y, double t1x, double t1y, double dist, Join join, double limit) {
  const double r = std::fabs(dist); if (r < 1e-9) return;
  const double cr = t0x * t1y - t0y * t1x, dt = t0x * t1x + t0y * t1y, turn = std::atan2(cr, dt); if (std::fabs(turn) < 1e-9) return;
  const double sg = dist > 0 ? 1 : -1, n0x = sg * t0y, n0y = -sg * t0x, n1x = sg * t1y, n1y = -sg * t1x;
  const bool outer = cr * dist > 0;   // the side the path turns away from
  // the inner join: without it a finely divided bend leaves gaps where the line is wider than the bend (Nehab 2020, fig. 4, 5)
  if (!outer || join == Join::Round || std::fabs(turn) < 0.02) { addSector(out, x, y, n0x, n0y, turn, r); return; }
  if (join == Join::Bevel) { addPart(out, { x, y, x + r * n0x, y + r * n0y, x + r * n1x, y + r * n1y }); return; }
  const double half = std::fabs(turn) / 2, c = std::cos(half);
  // past the limit the corner is cut square at the distance r, as the band's far edge (Clipper)
  const double ext = c * limit >= 1 ? r * std::tan(half) : r * std::tan(half / 2);
  addPart(out, { x, y, x + r * n0x, y + r * n0y, x + r * n0x + ext * t0x, y + r * n0y + ext * t0y, x + r * n1x - ext * t1x, y + r * n1y - ext * t1y, x + r * n1x, y + r * n1y });
}
// a cap: the half ellipse (round) or box (square) of depth `depth` beyond (x, y) in the direction t, across r0..r1
void addCap(Loops& out, double x, double y, double tx, double ty, double nx, double ny, double depth, double r0, double r1, Cap cap) {
  if (depth < 1e-9 || cap == Cap::Butt) return;
  if (cap == Cap::Square) { addPart(out, { x + r0 * nx, y + r0 * ny, x + r1 * nx, y + r1 * ny, x + r1 * nx + depth * tx, y + r1 * ny + depth * ty, x + r0 * nx + depth * tx, y + r0 * ny + depth * ty }); return; }
  // (r0 < 0: the two sides are quarters of their own radius)
  for (double r : { r0, r1 }) { const double R = std::fabs(r); if (R < 1e-9) continue;
    const double sg = r > 0 ? 1 : -1; const int k = std::max(2, (int)std::ceil(PI / 2 / arcStep(std::max(R, depth)))); Loop l = { x, y };
    for (int i = 0; i <= k; i++) { const double t = PI / 2 * i / k, u = depth * std::sin(t), v = sg * R * std::cos(t); l.push_back(x + u * tx + v * nx); l.push_back(y + u * ty + v * ny); }
    addPart(out, std::move(l)); }
}
} // namespace

Loops uniteLoops(const Loops& parts) {
  // in groups first (neighbours along the line overlap most), then the groups together
  const int G = 24, n = (int)parts.size(), groups = (n + G - 1) / G; if (n == 0) return {};
  std::vector<Paths64> part(groups);
  parallelItems(groups, [&](int g) { part[g] = Clipper2Lib::Union(toClip(Loops(parts.begin() + g * G, parts.begin() + std::min(n, (g + 1) * G))), Clipper2Lib::FillRule::NonZero); });
  while (part.size() > 1) { std::vector<Paths64> next((part.size() + 3) / 4);
    parallelItems((int)next.size(), [&](int g) { Paths64 a; for (size_t i = (size_t)g * 4; i < std::min(part.size(), (size_t)g * 4 + 4); i++) a.insert(a.end(), part[i].begin(), part[i].end()); next[g] = Clipper2Lib::Union(a, Clipper2Lib::FillRule::NonZero); });
    part.swap(next); }
  return fromClip(part[0]);
}
Loops clipLoops(const Loops& a, const Loops& b, bool keep) {
  if (a.empty() || (b.empty() && keep)) return {};
  if (b.empty()) return a;
  const Paths64 A = toClip(a), B = toClip(b);
  return fromClip(keep ? Clipper2Lib::Intersect(A, B, Clipper2Lib::FillRule::NonZero) : Clipper2Lib::Difference(A, B, Clipper2Lib::FillRule::NonZero));
}

Loops strokePiece(const Path& P, const PieceShape& S, double R, Join join, double limit, Cap cap) {
  Loops out; if (R <= 0) return out;
  const double r0 = -R, r1 = R;
  const Pts q = cut(P, S.ia, S.ib, S.closed); const int m = (int)q.x.size(), segs = S.closed ? m : m - 1;
  std::vector<double> tx(std::max(1, segs)), ty(std::max(1, segs));
  for (int i = 0; i < segs; i++) { const int j = (i + 1) % m; const double dx = q.x[j] - q.x[i], dy = q.y[j] - q.y[i], l = hyp(dx, dy); tx[i] = dx / l; ty[i] = dy / l; }
  for (int i = 0; i < segs; i++) { const int j = (i + 1) % m; const double nx = ty[i], ny = -tx[i];
    // inside the line each quad reaches 0.02 px into its neighbours, so that rounding (1e-4 px) leaves no hairline between
    // the parts; a cut end without a cap stays exactly where it is
    const double ea = S.closed || i > 0 || S.ia - S.tipA > 0.02 ? 0.02 : 0, eb = S.closed || i + 1 < segs || S.tipB - S.ib > 0.02 ? 0.02 : 0;
    const double ax = q.x[i] - ea * tx[i], ay = q.y[i] - ea * ty[i], bx = q.x[j] + eb * tx[i], by = q.y[j] + eb * ty[i];
    addPart(out, { ax + r0 * nx, ay + r0 * ny, bx + r0 * nx, by + r0 * ny, bx + r1 * nx, by + r1 * ny, ax + r1 * nx, ay + r1 * ny });
    if (j < segs && (S.closed || i + 1 < segs)) for (double d : { r0, r1 }) addJoin(out, q.x[j], q.y[j], tx[i], ty[i], tx[j], ty[j], d, join, limit); }
  if (!S.closed) {
    double ax = 1, ay = 0, bx = 1, by = 0;
    if (segs > 0) { ax = tx[0]; ay = ty[0]; bx = tx[segs - 1]; by = ty[segs - 1]; } else { double x, y; pointAtS(P, S.ia, x, y, ax, ay); bx = ax; by = ay; }
    addCap(out, q.x[0], q.y[0], -ax, -ay, ay, -ax, S.ia - S.tipA, r0, r1, cap);
    addCap(out, q.x[m - 1], q.y[m - 1], bx, by, by, -bx, S.tipB - S.ib, r0, r1, cap);
  }
  return uniteLoops(out);
}

double strokeCoverage(double sd, bool aa) { return aa ? clampd(0.5 - sd, 0, 1) : (sd <= 0 ? 1.0 : 0.0); }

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

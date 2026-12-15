// Fuchidory2 - visible intervals (design 4.5 - 4.7)
#include "fd2_interval.h"
#include <algorithm>
#include <cmath>

namespace fd2 {

namespace {
enum K { kTrim = 0, kDash = 1, kSeam = 2 };   // kSeam: the end lies on the path's start point and the loop goes on there
struct Seg { double a, b; int ka, kb; };
using Set = std::vector<Seg>;                 // sorted, disjoint pieces inside [0, L]
const double EPS = 1e-6;

void addWrapped(Set& out, double a, double b, int ka, int kb, double L) {
  if (b - a >= L - 1e-12) { out.push_back({ 0, L, kSeam, kSeam }); return; }
  double a0 = std::fmod(a, L); if (a0 < 0) a0 += L; const double b0 = a0 + (b - a);
  if (b0 <= L) out.push_back({ a0, b0, ka, kb });
  else { out.push_back({ a0, L, ka, kSeam }); out.push_back({ 0, b0 - L, kSeam, kb }); }
}
void sortSet(Set& s) { std::sort(s.begin(), s.end(), [](const Seg& x, const Seg& y) { return x.a < y.a; }); }
// at equal bounds a real end wins over a seam, and A's over B's
int pick(int x, int y) { return x != kSeam ? x : y; }
Set intersect(const Set& A, const Set& B) {
  Set r; size_t i = 0, j = 0;
  while (i < A.size() && j < B.size()) {
    const Seg &x = A[i], &y = B[j];
    const double a = std::max(x.a, y.a), b = std::min(x.b, y.b);
    if (b > a + 1e-12) {
      const int ka = x.a > y.a ? x.ka : y.a > x.a ? y.ka : pick(x.ka, y.ka);
      const int kb = x.b < y.b ? x.kb : y.b < x.b ? y.kb : pick(x.kb, y.kb);
      r.push_back({ a, b, ka, kb });
    }
    if (x.b < y.b) i++; else j++;
  }
  return r;
}
// touching pieces become one; pieces meeting at the start point join across it
std::vector<Interval> finish(int path, Set s, double L) {
  sortSet(s); Set m;
  for (const Seg& g : s) { if (!m.empty() && g.a - m.back().b <= EPS) { if (g.b > m.back().b) { m.back().b = g.b; m.back().kb = g.kb; } } else m.push_back(g); }
  std::vector<Interval> out;
  if (m.empty()) return out;
  if (m.size() == 1 && m[0].a <= EPS && m[0].b >= L - EPS) { out.push_back({ path, 0, L, EndKind::Trim, EndKind::Trim, true }); return out; }
  size_t first = 0, last = m.size();
  if (m.size() >= 2 && m.front().a <= EPS && m.back().b >= L - EPS) {   // across the start point
    const Seg &f = m.front(), &l = m.back();
    out.push_back({ path, l.a, L + f.b, l.ka == kDash ? EndKind::DashOwn : EndKind::Trim, f.kb == kDash ? EndKind::DashOwn : EndKind::Trim, false });
    first = 1; last = m.size() - 1;
  }
  for (size_t i = first; i < last; i++) out.push_back({ path, m[i].a, m[i].b, m[i].ka == kDash ? EndKind::DashOwn : EndKind::Trim, m[i].kb == kDash ? EndKind::DashOwn : EndKind::Trim, false });
  std::sort(out.begin(), out.end(), [](const Interval& x, const Interval& y) { return x.a < y.a; });
  return out;
}
Set dashSet(double L, const Params2& p) {
  const double sc = p.scale; double a = std::max(0.0, p.dashLen * sc), g = std::max(0.0, p.gapLen * sc); Set s;
  if (a <= 1e-9) return s;   // zero-length dashes: nothing for butt; dots are not drawn in this version
  if (p.dashAdjust) { const double P = a + g, n = std::max(1.0, std::floor(L / P + 0.5)), k = L / (n * P); a *= k; g *= k; }
  const double P = a + g;
  if (g <= 1e-9) { s.push_back({ 0, L, kSeam, kSeam }); return s; }
  double x0 = std::fmod(p.dashOffset * sc, P); if (x0 < 0) x0 += P;
  for (double x = x0 - P; x < L; x += P) {
    const double da = std::max(0.0, x), db = std::min(L, x + a);
    if (db > da + 1e-12) s.push_back({ da, db, x < 0 ? kSeam : kDash, x + a > L ? kSeam : kDash });
  }
  return s;
}
} // namespace

Visible visibleIntervals(const PathSet& S, const Params2& p) {
  Visible v; v.emptyShown.assign(S.emptyContour.size(), 0);
  const double s0 = std::min(1.0, std::max(0.0, std::min(p.trimStart, p.trimEnd))), s1 = std::min(1.0, std::max(0.0, std::max(p.trimStart, p.trimEnd)));
  const bool trimEmpty = p.trim && s1 - s0 < 1e-12, trimFull = !p.trim || s1 - s0 >= 1 - 1e-12;
  for (size_t k = 0; k < S.emptyContour.size(); k++) v.emptyShown[k] = !trimFull ? 0 : p.dash ? (p.cap != Cap::Butt) : 1;
  if (trimFull && !p.dash) { v.all = true; return v; }
  if (trimEmpty) return v;
  double off = p.trimOffsetDeg / 360; off -= std::floor(off);
  const double st = off + s0, en = off + s1;
  double T = 0; std::vector<double> base(S.paths.size(), 0);
  for (int j : S.order) { base[j] = T; T += S.paths[j].L; }
  for (size_t j = 0; j < S.paths.size(); j++) {
    const double L = S.paths[j].L; Set tr;
    if (trimFull) tr.push_back({ 0, L, kSeam, kSeam });
    else if (p.multi == MultiMode::Simultaneous) addWrapped(tr, st * L, en * L, kTrim, kTrim, L);
    else {
      // the global range [st T, en T] (and its copy one turn earlier) on this path's stretch [base, base + L]
      for (double sh : { 0.0, -T }) {
        const double ga = st * T + sh, gb = en * T + sh, a = std::max(ga, base[j]), b = std::min(gb, base[j] + L);
        if (b > a + 1e-12) tr.push_back({ a - base[j], b - base[j], a > base[j] + 1e-12 ? kTrim : kSeam, b < base[j] + L - 1e-12 ? kTrim : kSeam });
      }
    }
    sortSet(tr);
    Set r = p.dash ? intersect(tr, dashSet(L, p)) : tr;
    for (const Interval& I : finish((int)j, r, L)) v.iv.push_back(I);
  }
  return v;
}

PieceShape shapeOf(const Interval& I, const Params2& p) {
  const double h = edgesOf(p).h;
  PieceShape s{}; s.path = I.path; s.a = I.a; s.b = I.b; s.closed = I.closed; s.ellipse = false;
  s.ia = I.a; s.ib = I.b; s.tipA = I.a; s.tipB = I.b;
  if (I.closed || p.cap == Cap::Butt) return s;
  s.tipA = I.ka == EndKind::Trim ? I.a : I.a - h;
  s.tipB = I.kb == EndKind::Trim ? I.b : I.b + h;
  if (s.tipB - s.tipA >= 2 * h) { s.ia = s.tipA + h; s.ib = s.tipB - h; }
  else { s.ellipse = true; s.ellipseS = (s.tipA + s.tipB) / 2; s.ellipseHalf = (s.tipB - s.tipA) / 2; s.ia = s.ib = s.ellipseS; }
  return s;
}

} // namespace fd2

#include "check.h"
#include "fd2_interval.h"
using namespace fd2;

static PathSet fake(std::vector<double> Ls) {
  PathSet S; for (size_t i = 0; i < Ls.size(); i++) { Path P; P.contour = (int)i; P.L = Ls[i]; P.cum = { 0, Ls[i] }; S.paths.push_back(P); S.order.push_back((int)i); }
  return S;
}
static Params2 trimP(double s, double e, double off = 0) { Params2 p; p.trim = true; p.trimStart = s; p.trimEnd = e; p.trimOffsetDeg = off; return p; }
// the visible length on path j, and the number of intervals there
static double lenOn(const Visible& v, int j, int* count = nullptr) { double t = 0; int c = 0; for (auto& i : v.iv) if (i.path == j) { t += i.b - i.a; c++; } if (count) *count = c; return t; }

TEST(trim_basic) {
  const Visible v = visibleIntervals(fake({ 100 }), trimP(0.2, 0.5));
  CHECK(!v.all); CHECK(v.iv.size() == 1); if (v.iv.size() != 1) return;
  CHECK_NEAR(v.iv[0].a, 20, 1e-9); CHECK_NEAR(v.iv[0].b, 50, 1e-9); CHECK(v.iv[0].ka == EndKind::Trim && v.iv[0].kb == EndKind::Trim); CHECK(!v.iv[0].closed);
}
TEST(trim_equal_empty) { const Visible v = visibleIntervals(fake({ 100 }), trimP(0.3, 0.3)); CHECK(!v.all); CHECK(v.iv.empty()); }
TEST(trim_full_is_all) { CHECK(visibleIntervals(fake({ 100 }), trimP(0, 1)).all); CHECK(visibleIntervals(fake({ 100 }), Params2()).all); }
TEST(trim_reversed_ends) { const Visible v = visibleIntervals(fake({ 100 }), trimP(0.5, 0.2)); CHECK(v.iv.size() == 1); CHECK_NEAR(lenOn(v, 0), 30, 1e-9); }

TEST(trim_offset_wrap) {
  const Visible v = visibleIntervals(fake({ 100 }), trimP(0.8, 1.0, 90));   // [105, 125] -> one interval across the start point
  CHECK(v.iv.size() == 1); if (v.iv.size() != 1) return;
  CHECK_NEAR(v.iv[0].b - v.iv[0].a, 20, 1e-9);
  CHECK_NEAR(std::fmod(v.iv[0].a, 100.0), 5, 1e-9);
}
TEST(trim_wrap_across_start) {
  const Visible v = visibleIntervals(fake({ 100 }), trimP(0.0, 0.3, 324));   // [90, 120]: crosses s = 0, still one piece
  CHECK(v.iv.size() == 1); if (v.iv.size() != 1) return;
  CHECK_NEAR(v.iv[0].a, 90, 1e-9); CHECK_NEAR(v.iv[0].b, 120, 1e-9);
}

TEST(trim_individual) {
  Params2 p = trimP(0.5, 0.9); p.multi = MultiMode::Individual;
  const Visible v = visibleIntervals(fake({ 100, 50 }), p);   // total 150: [75, 135] -> path 0 [75,100], path 1 [0,35]
  int c0, c1; CHECK_NEAR(lenOn(v, 0, &c0), 25, 1e-9); CHECK_NEAR(lenOn(v, 1, &c1), 35, 1e-9); CHECK(c0 == 1 && c1 == 1);
  for (auto& i : v.iv) CHECK(i.ka == EndKind::Trim && i.kb == EndKind::Trim);
}
TEST(trim_individual_whole_path_closed) {
  Params2 p = trimP(0.05, 0.95); p.multi = MultiMode::Individual;
  const Visible v = visibleIntervals(fake({ 10, 100, 10 }), p);   // total 120: [6, 114] covers path 1 (10..110) whole
  int c; lenOn(v, 1, &c); CHECK(c == 1);
  for (auto& i : v.iv) if (i.path == 1) CHECK(i.closed);
}
TEST(trim_simultaneous_each) {
  const Visible v = visibleIntervals(fake({ 100, 50 }), trimP(0, 0.5));
  CHECK_NEAR(lenOn(v, 0), 50, 1e-9); CHECK_NEAR(lenOn(v, 1), 25, 1e-9);
}

TEST(dash_fixed_to_shape) {
  Params2 p = trimP(0.33, 1); p.dash = true; p.dashLen = 10; p.gapLen = 10; p.dashAdjust = false;
  const Visible v = visibleIntervals(fake({ 100 }), p);
  // dashes [0,10] [20,30] [40,50] [60,70] [80,90]; trim [33,100] -> [40,50] [60,70] [80,90] (the dashes do not move)
  CHECK(v.iv.size() == 3); if (v.iv.size() != 3) return;
  CHECK_NEAR(v.iv[0].a, 40, 1e-9); CHECK(v.iv[0].ka == EndKind::DashOwn);
  p.trimStart = 0.45; const Visible w = visibleIntervals(fake({ 100 }), p);   // trim cuts a dash: [45,50]
  CHECK(w.iv.size() == 3); if (w.iv.size() != 3) return;
  CHECK_NEAR(w.iv[0].a, 45, 1e-9); CHECK(w.iv[0].ka == EndKind::Trim); CHECK(w.iv[0].kb == EndKind::DashOwn);
}
TEST(dash_adjust) {
  Params2 p; p.dash = true; p.dashLen = 10; p.gapLen = 10; p.dashAdjust = true;
  const Visible v = visibleIntervals(fake({ 105 }), p);
  CHECK(v.iv.size() == 5); if (v.iv.size() != 5) return;
  CHECK_NEAR(v.iv[0].b - v.iv[0].a, 10.5, 1e-9); CHECK_NEAR(v.iv[1].a - v.iv[0].b, 10.5, 1e-9);
}
TEST(dash_gap0_merge) {
  Params2 p; p.dash = true; p.dashLen = 10; p.gapLen = 0; p.dashAdjust = false;
  const Visible v = visibleIntervals(fake({ 105 }), p);
  CHECK(v.iv.size() == 1); if (v.iv.size() != 1) return; CHECK(v.iv[0].closed);
}
TEST(dash_offset_moves) {
  Params2 p; p.dash = true; p.dashLen = 10; p.gapLen = 10; p.dashAdjust = false; p.dashOffset = 5;
  const Visible v = visibleIntervals(fake({ 100 }), p);
  bool found = false; for (auto& i : v.iv) if (std::fabs(i.a - 5) < 1e-9 && std::fabs(i.b - 15) < 1e-9) found = true; CHECK(found);
}

TEST(cap_shape) {   // a cap's depth is half the border's width (AE: Offset Paths -> Trim Paths -> Stroke of the size)
  Params2 p; p.size = 5; p.cap = Cap::Round; const double L = 100;
  Interval I{ 0, 20, 50, EndKind::Trim, EndKind::Trim, false };
  PieceShape s = shapeOf(I, p, L); CHECK_NEAR(s.ia, 22.5, 1e-9); CHECK_NEAR(s.ib, 47.5, 1e-9); CHECK_NEAR(s.tipA, 20, 1e-9); CHECK_NEAR(s.tipB, 50, 1e-9); CHECK_NEAR(s.k, 1, 1e-12);
  I.b = 24; s = shapeOf(I, p, L); CHECK_NEAR(s.ia, 22, 1e-9); CHECK_NEAR(s.ib, 22, 1e-9); CHECK_NEAR(s.k, 0.8, 1e-9);   // too short: a smaller dot
  I.b = 28; I.ka = I.kb = EndKind::DashOwn; s = shapeOf(I, p, L); CHECK_NEAR(s.ia, 20, 1e-9); CHECK_NEAR(s.ib, 28, 1e-9); CHECK_NEAR(s.tipA, 17.5, 1e-9); CHECK_NEAR(s.tipB, 30.5, 1e-9);
  p.cap = Cap::Butt; I = Interval{ 0, 20, 50, EndKind::Trim, EndKind::Trim, false }; s = shapeOf(I, p, L); CHECK_NEAR(s.ia, 20, 1e-9); CHECK_NEAR(s.ib, 50, 1e-9);
}
TEST(cap_short_loop_and_last_percent) {
  Params2 p; p.size = 50; p.cap = Cap::Round;
  PieceShape s = shapeOf(Interval{ 0, 0, 36, EndKind::Trim, EndKind::Trim, false }, p, 40); CHECK_NEAR(s.ia, 18, 1e-9); CHECK_NEAR(s.ib, 18, 1e-9); CHECK_NEAR(s.k, 0.72, 1e-9);
  p.size = 5; s = shapeOf(Interval{ 0, 0, 99.5, EndKind::Trim, EndKind::Trim, false }, p, 100); CHECK_NEAR(s.tipA, -1.25, 1e-6); CHECK_NEAR(s.tipB, 100.75, 1e-6);
}

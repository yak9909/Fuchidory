#include "check.h"
#include "fd2_stroke.h"
#include "fd2_band.h"
#include "fd2_contour.h"
#include <algorithm>
using namespace fd2;

static const double PI = 3.14159265358979323846;
static Path pathOf(Loop pts) { Path P; P.contour = 0; P.pts = std::move(pts); P.cum = arcTable(P.pts); P.L = P.cum.back(); return P; }
// a square path (0,0) -> (1000,0) -> (1000,1000) -> (0,1000): s = x along the top edge, the normal (ty, -tx) points up (y < 0)
static Path bigSquare() { return pathOf({ 0, 0, 1000, 0, 1000, 1000, 0, 1000 }); }
static Path circle(double r, int n) { Loop l; for (int i = 0; i < n; i++) { const double t = 2 * PI * i / n; l.push_back(100 + r * std::sin(t)); l.push_back(100 - r * std::cos(t)); } return pathOf(l); }
static PieceShape shape(const Path& P, double a, double b, Cap cap, double R, EndKind k = EndKind::Trim) {
  Params2 p; p.size = R; p.cap = cap; return shapeOf(Interval{ 0, a, b, k, k, false }, p, P.L);   // (outside: the reach R = size)
}
static double areaOf(const Loops& L) { double a = 0; for (const auto& l : L) a += area(l); return std::fabs(a); }

TEST(stroke_butt_rect) {
  const Path P = bigSquare(); const Loops S = strokePiece(P, shape(P, 20, 50, Cap::Butt, 5), 5, Join::Round, 4, Cap::Butt);
  CHECK(S.size() == 1); CHECK_NEAR(areaOf(S), 300, 0.01);
  CHECK_NEAR(sdLoops(S, 35, 3), -2, 1e-3); CHECK_NEAR(sdLoops(S, 50.5, 0), 0.5, 1e-3); CHECK_NEAR(sdLoops(S, 19.5, 0), 0.5, 1e-3);
}
TEST(stroke_round_tip_inside_interval) {
  const Path P = bigSquare(); const Loops S = strokePiece(P, shape(P, 20, 50, Cap::Round, 5), 5, Join::Round, 4, Cap::Round);
  CHECK(S.size() == 1); CHECK_NEAR(sdLoops(S, 20, 0), 0, 0.02); CHECK_NEAR(sdLoops(S, 50, 0), 0, 0.02); CHECK_NEAR(sdLoops(S, 21, 3), 0, 0.02);
  CHECK_NEAR(areaOf(S), 200 + PI * 25, 0.5);
}
TEST(stroke_dash_cap_sticks_out) {
  const Path P = bigSquare(); const Loops S = strokePiece(P, shape(P, 20, 50, Cap::Square, 5, EndKind::DashOwn), 5, Join::Round, 4, Cap::Square);
  CHECK(S.size() == 1); CHECK_NEAR(areaOf(S), 400, 0.05);
}
TEST(stroke_vanishes_with_length) {   // the caps flatten back to back: the area goes to 0 with the interval
  const Path P = bigSquare(); double prev = 0;
  for (double len : { 0.01, 1.0, 4.0, 9.99, 10.01, 20.0 }) { const double a = areaOf(strokePiece(P, shape(P, 20, 20 + len, Cap::Round, 5), 5, Join::Round, 4, Cap::Round));
    CHECK(a >= prev); if (len < 0.1) CHECK(a < 0.2); prev = a; }
}
TEST(stroke_joins) {
  const Path P = bigSquare(); const PieceShape s = shape(P, 990, 1010, Cap::Butt, 5);
  const Loops r = strokePiece(P, s, 5, Join::Round, 4, Cap::Butt), m = strokePiece(P, s, 5, Join::Miter, 4, Cap::Butt), b = strokePiece(P, s, 5, Join::Bevel, 4, Cap::Butt);
  CHECK(sdLoops(m, 1004.5, -4.5) < 0); CHECK(sdLoops(r, 1004.5, -4.5) > 0); CHECK(sdLoops(r, 1003, -3) < 0); CHECK(sdLoops(b, 1003, -3) > 0); CHECK(sdLoops(b, 1002, -2) < 0);
}
// a line wider than its bend: every point some rib reaches is covered (Nehab 2020: the inner joins), and the parts leave no
// hairline between them
TEST(stroke_wider_than_bend) {
  const Path P = circle(10, 180); const double R = 30; const PieceShape s = shape(P, 5, 25, Cap::Butt, R);
  const Loops S = strokePiece(P, s, R, Join::Round, 4, Cap::Butt); int miss = 0, n = 0;
  for (double q = 5.2; q < 24.8; q += 0.37) { double x, y, tx, ty; pointAtS(P, q, x, y, tx, ty);
    for (double d = -29.5; d <= 29.5; d += 0.5) { n++; if (sdLoops(S, x + d * ty, y - d * tx) > 0.01) miss++; } }
  CHECK(n > 1000); CHECK(miss == 0); CHECK(S.size() == 1);
}
TEST(stroke_closed_loop_no_gap) {
  const Path P = circle(50, 360); Params2 p; p.size = 5;
  const Loops S = strokePiece(P, shapeOf(Interval{ 0, 0, P.L, EndKind::Trim, EndKind::Trim, true }, p, P.L), 5, Join::Round, 4, Cap::Butt);
  CHECK(S.size() == 2); CHECK_NEAR(areaOf(S), PI * (55 * 55 - 45 * 45), 2);
}
TEST(color_position) {
  const Path P = bigSquare(); std::vector<ColorSeg> g; colorSegs(P, Interval{ 0, 3990, 4020, EndKind::Trim, EndKind::Trim, false }, g);   // across the start point
  double d, s, best = 1e9, bs = 0; for (const auto& q : g) { nearestOn(q, 10, -4, d, s); if (d < best) { best = d; bs = s; } }
  CHECK_NEAR(best, 4, 1e-9); CHECK_NEAR(bs, 4010, 1e-9); CHECK(g[0].blur);
}

#include "check.h"
#include "fd2_stroke.h"
#include "fd2_contour.h"
#include <algorithm>
using namespace fd2;

// a square path (0,0) -> (1000,0) -> (1000,1000) -> (0,1000): s = x along the top edge, tangent +x; corner at s = 1000
static Path bigSquare() { Path P; P.contour = 0; P.pts = { 0, 0, 1000, 0, 1000, 1000, 0, 1000 }; P.cum = arcTable(P.pts); P.L = P.cum.back(); return P; }
static PieceShape shape(double a, double b, Cap cap, double h = 5, EndKind ka = EndKind::Trim, EndKind kb = EndKind::Trim) {
  Params2 p; p.size = 2 * h; p.cap = cap; return shapeOf(Interval{ 0, a, b, ka, kb, false }, p);
}
static StrokeSample at(const Path& P, const PieceShape& s, Cap cap, double x, double y) { return pieceDistance(P, s, 5, cap, x, y); }

TEST(stroke_butt_edge) {
  const Path P = bigSquare(); const PieceShape s = shape(20, 50, Cap::Butt);
  CHECK_NEAR(at(P, s, Cap::Butt, 35, 3).sd, -2, 1e-9);
  CHECK_NEAR(at(P, s, Cap::Butt, 35, -3).sd, -2, 1e-9);
  CHECK_NEAR(at(P, s, Cap::Butt, 50.5, 0).sd, 0.5, 1e-9);
  CHECK_NEAR(at(P, s, Cap::Butt, 19.5, 0).sd, 0.5, 1e-9);
  CHECK_NEAR(at(P, s, Cap::Butt, 35, 0).s, 35, 1e-9);
}
TEST(stroke_round_tip) {
  const Path P = bigSquare(); const PieceShape s = shape(20, 50, Cap::Round);
  CHECK_NEAR(at(P, s, Cap::Round, 20, 0).sd, 0, 1e-9);
  CHECK_NEAR(at(P, s, Cap::Round, 21, 3).sd, 0, 1e-9);
  CHECK_NEAR(at(P, s, Cap::Round, 50, 0).sd, 0, 1e-9);
}
TEST(stroke_square_cap) {
  const Path P = bigSquare(); const PieceShape s = shape(20, 50, Cap::Square);
  CHECK_NEAR(at(P, s, Cap::Square, 20.5, 4.5).sd, -0.5, 1e-9);
  CHECK_NEAR(at(P, s, Cap::Square, 19.5, 0).sd, 0.5, 1e-9);
}
TEST(stroke_square_cap_no_seam) {   // where the cap meets the inner line the stroke is deep inside, not at an edge
  const Path P = bigSquare(); const PieceShape s = shape(20, 50, Cap::Square);
  CHECK(at(P, s, Cap::Square, 25, 0).sd <= -0.5);   // full coverage (the reported depth may be less than the true one)
  CHECK(at(P, s, Cap::Square, 45, 2).sd <= -0.5);
  CHECK(at(P, s, Cap::Square, 25, 4.6).sd <= -0.4);
}
TEST(stroke_dash_cap_sticks_out) {
  const Path P = bigSquare(); const PieceShape s = shape(20, 50, Cap::Round, 5, EndKind::DashOwn, EndKind::DashOwn);
  CHECK_NEAR(at(P, s, Cap::Round, 15, 0).sd, 0, 1e-9);
  CHECK_NEAR(at(P, s, Cap::Round, 15, 0).s, 20, 1e-9);   // the cap takes the colour of the dash's end
}
TEST(stroke_ellipse_continuity) {
  const Path P = bigSquare(); const PieceShape c = shape(20, 30, Cap::Round), e = shape(20, 30 - 1e-6, Cap::Round);
  CHECK(!c.ellipse); CHECK(e.ellipse);
  double worst = 0;
  for (int j = 0; j < 20; j++) for (int i = 0; i < 20; i++) { const double x = 15 + i * 0.6, y = -6 + j * 0.6;
    worst = std::max(worst, std::fabs(at(P, c, Cap::Round, x, y).sd - at(P, e, Cap::Round, x, y).sd)); }
  CHECK_NEAR(worst, 0, 1e-4);
  const PieceShape q = shape(20, 26, Cap::Round);   // a true ellipse: half axes 3 (along) and 5 (across), centre s = 23
  CHECK_NEAR(at(P, q, Cap::Round, 23, 5).sd, 0, 1e-9); CHECK_NEAR(at(P, q, Cap::Round, 26, 0).sd, 0, 1e-9);
  CHECK_NEAR(at(P, q, Cap::Round, 23, 7).sd, 2, 1e-9); CHECK_NEAR(at(P, q, Cap::Round, 23, 0).sd, -3, 1e-9);
  CHECK_NEAR(at(P, q, Cap::Round, 20, 0).s, 20, 1e-9); CHECK_NEAR(at(P, q, Cap::Round, 26, 0).s, 26, 1e-9);
}
TEST(stroke_ellipse_vanish) {
  const Path P = bigSquare(); const PieceShape e = shape(20, 20.01, Cap::Round); double lo = 1e9;
  for (int j = 0; j < 40; j++) for (int i = 0; i < 40; i++) lo = std::min(lo, at(P, e, Cap::Round, 18 + i * 0.1, -2 + j * 0.1).sd);
  CHECK(lo > -0.01);
}
TEST(stroke_corner_join) {
  const Path P = bigSquare(); const PieceShape s = shape(990, 1010, Cap::Butt);
  CHECK_NEAR(at(P, s, Cap::Butt, 1003, -3).sd, std::sqrt(18.0) - 5, 1e-9);
  CHECK_NEAR(at(P, s, Cap::Butt, 1004, -4).sd, std::sqrt(32.0) - 5, 1e-9);
  CHECK_NEAR(at(P, s, Cap::Butt, 1003, -3).s, 1000, 1e-9);
}
// a butt end on a finely divided arc: the join discs of the vertices near the end must not round it off
TEST(stroke_butt_end_on_dense_arc) {
  Path P; P.contour = 0; const double PI = 3.14159265358979323846;
  for (int i = 0; i < 360; i++) { const double t = i * PI / 180; P.pts.push_back(100 + 50 * std::sin(t)); P.pts.push_back(100 - 50 * std::cos(t)); }
  P.cum = arcTable(P.pts); P.L = P.cum.back();
  Params2 p; p.size = 20; p.cap = Cap::Butt; const PieceShape s = shapeOf(Interval{ 0, 100, 200, EndKind::Trim, EndKind::Trim, false }, p);
  double x, y, tx, ty; pointAtS(P, 100, x, y, tx, ty);
  // 3 px behind the cut, 5 px to either side of the centerline
  for (double side : { -5.0, 5.0 }) { const double qx = x - 3 * tx - side * ty, qy = y - 3 * ty + side * tx;
    CHECK_NEAR(pieceDistance(P, s, 10, Cap::Butt, qx, qy).sd, 3, 0.05); }
}
// inside the stroke, next to a vertex of a finely divided centerline, the depth is the true one (no seam at each vertex)
TEST(stroke_no_seam_at_vertices) {
  Path P; P.contour = 0; const double PI = 3.14159265358979323846;
  for (int i = 0; i < 360; i++) { const double t = i * PI / 180; P.pts.push_back(100 + 50 * std::sin(t)); P.pts.push_back(100 - 50 * std::cos(t)); }
  P.cum = arcTable(P.pts); P.L = P.cum.back();
  Params2 p; p.size = 10; p.cap = Cap::Butt; const PieceShape s = shapeOf(Interval{ 0, 0, P.L, EndKind::Trim, EndKind::Trim, true }, p);
  for (int i = 10; i < 20; i++) for (double r : { 52.0, 48.0 }) { const double t = i * PI / 180, x = 100 + r * std::sin(t), y = 100 - r * std::cos(t);   // on a vertex's radius, 2 px out / in
    CHECK_NEAR(pieceDistance(P, s, 5, Cap::Butt, x, y).sd, -3, 0.01); }
}
// a hairpin path (a thin slit): as the end moves on past the U-turn, the end plane must not cut the other leg away
TEST(stroke_end_past_u_turn_keeps_area) {
  Path P; P.contour = 0; P.pts = { 0, 0, 100, 0, 100, 6, 0, 6 }; P.cum = arcTable(P.pts); P.L = P.cum.back();
  Params2 p; p.size = 16; p.cap = Cap::Round; double prev = -1; bool mono = true;
  for (double b = 98; b <= 125; b += 0.5) {
    const PieceShape s = shapeOf(Interval{ 0, 40, b, EndKind::Trim, EndKind::Trim, false }, p); int n = 0;
    for (int y = -12; y <= 18; y++) for (int x = 20; x <= 115; x++) if (pieceDistance(P, s, 8, Cap::Round, x + 0.5, y + 0.5).sd <= 0) n++;
    if (n < prev) { mono = false; std::printf("  area %d -> %d at b = %.1f\n", (int)prev, n, b); }
    prev = n;
  }
  CHECK(mono);
}
TEST(stroke_cap_color) {
  const Path P = bigSquare(); const PieceShape s = shape(20, 50, Cap::Round);
  CHECK_NEAR(at(P, s, Cap::Round, 20, 0).s, 20, 1e-9);
  CHECK_NEAR(at(P, s, Cap::Round, 25, 0).s, 25, 1e-9);
  CHECK_NEAR(at(P, s, Cap::Round, 22.5, 1).s, 22.5, 1e-9);
}
TEST(stroke_closed_loop) {
  Path P; P.contour = 0; P.pts = { 0, 0, 100, 0, 100, 100, 0, 100 }; P.cum = arcTable(P.pts); P.L = P.cum.back();
  Params2 p; p.size = 10; p.cap = Cap::Butt; const PieceShape s = shapeOf(Interval{ 0, 0, 400, EndKind::Trim, EndKind::Trim, true }, p);
  CHECK_NEAR(pieceDistance(P, s, 5, Cap::Butt, 0, -2).sd, -3, 1e-9);   // at the start point: no end, no gap
  CHECK_NEAR(pieceDistance(P, s, 5, Cap::Butt, -3, -3).sd, std::sqrt(18.0) - 5, 1e-9);
}

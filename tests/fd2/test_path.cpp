#include "check.h"
#include "shapes.h"
#include "fd2_path.h"
#include "fd2_contour.h"
using namespace fd2;
using namespace fd2t;

static const double PI = 3.14159265358979323846;
static PathSet pathsOf(const Img& a, int w, int h, const Params2& p, const Mat2& M = Mat2()) {
  return buildPaths(buildBand(extractContours(a.data(), w, h, p.threshold), p), p, M);
}

TEST(path_disc_length) {
  Params2 p; p.size = 10; const PathSet ps = pathsOf(disc(200, 200, 100, 100, 50), 200, 200, p);
  CHECK(ps.paths.size() == 1);
  if (ps.paths.size() != 1) return;
  // (the traced contour has small pixel-step wiggles: its offset is ~0.3 % longer than the true circle's)
  CHECK_NEAR(ps.paths[0].L, 2 * PI * 55, 0.005 * 2 * PI * 55);
  CHECK_NEAR(ps.paths[0].cum.back(), ps.paths[0].L, 1e-9);
}

TEST(path_start_top) {
  Params2 p; p.size = 10; PathSet ps = pathsOf(disc(200, 200, 100, 100, 50), 200, 200, p);
  double x, y, tx, ty; pointAtS(ps.paths[0], 0, x, y, tx, ty);
  CHECK_NEAR(x, 100, 0.5); CHECK_NEAR(y, 45, 0.5);
  p.startDeg = 90; ps = pathsOf(disc(200, 200, 100, 100, 50), 200, 200, p); pointAtS(ps.paths[0], 0, x, y, tx, ty);
  CHECK_NEAR(x, 155, 0.5); CHECK_NEAR(y, 100, 0.5);
}

TEST(path_direction) {
  Params2 p; p.size = 10; PathSet ps = pathsOf(disc(200, 200, 100, 100, 50), 200, 200, p);
  double x, y, tx, ty; pointAtS(ps.paths[0], 5, x, y, tx, ty); CHECK(x > 100.5); CHECK(tx > 0.9);
  p.clockwise = false; ps = pathsOf(disc(200, 200, 100, 100, 50), 200, 200, p); pointAtS(ps.paths[0], 5, x, y, tx, ty); CHECK(x < 99.5); CHECK(tx < -0.9);
}

TEST(path_layer_rotation) {
  Params2 p; p.size = 10; Mat2 M; M.m[0] = 0; M.m[1] = 1; M.m[2] = -1; M.m[3] = 0;   // layer = (-y, x): layer "up" is buffer "left"
  const PathSet ps = pathsOf(disc(200, 200, 100, 100, 50), 200, 200, p, M);
  double x, y, tx, ty; pointAtS(ps.paths[0], 0, x, y, tx, ty);
  CHECK_NEAR(x, 45, 0.5); CHECK_NEAR(y, 100, 0.5);
}

TEST(path_order) {
  const Img a = unite(disc(300, 200, 80, 97, 40), disc(300, 200, 210, 100, 50));   // left one 3 px higher (top 57 vs 50: the right is higher!)
  Params2 p; p.size = 10;
  p.order = Order::TopLeft; PathSet ps = pathsOf(a, 300, 200, p);
  CHECK(ps.paths.size() == 2); if (ps.paths.size() != 2) return;
  double x0, y0, x1, y1, t, u; pointAtS(ps.paths[ps.order[0]], 0, x0, y0, t, u); pointAtS(ps.paths[ps.order[1]], 0, x1, y1, t, u);
  CHECK(x0 > x1);                  // the right disc's top (y 40) is above the left's (y 47)
  p.order = Order::Left; ps = pathsOf(a, 300, 200, p); pointAtS(ps.paths[ps.order[0]], 0, x0, y0, t, u); CHECK(x0 < 150);
  p.order = Order::Largest; ps = pathsOf(a, 300, 200, p); CHECK(ps.paths[ps.order[0]].L > ps.paths[ps.order[1]].L);
}

// two tops within 1 px of each other: the start point stays on the left one (AE: "highest point; a tie goes to the left")
TEST(path_start_tie_goes_left) {
  for (double dy : { 0.0, 0.3, -0.3, 0.8 }) {
    // one contour: two discs joined by a bar; the right disc dy px higher or lower
    const Img a = unite(unite(disc(300, 200, 90, 110, 45), disc(300, 200, 210, 110 - dy, 45)), rect(300, 200, 90, 106, 210, 114));
    Params2 p; p.size = 10; const PathSet ps = pathsOf(a, 300, 200, p);
    CHECK(ps.paths.size() == 1); if (ps.paths.size() != 1) continue;
    double x, y, tx, ty; pointAtS(ps.paths[0], 0, x, y, tx, ty); CHECK(x < 150);
  }
}
TEST(path_hole_inward) {
  Params2 p; p.size = 10; const PathSet ps = pathsOf(ring(200, 200, 100, 100, 60, 30), 200, 200, p);
  CHECK(ps.paths.size() == 2); if (ps.paths.size() != 2) return;
  const double a = std::min(ps.paths[0].L, ps.paths[1].L), b = std::max(ps.paths[0].L, ps.paths[1].L);
  CHECK_NEAR(a, 2 * PI * 25, 0.003 * 2 * PI * 25); CHECK_NEAR(b, 2 * PI * 65, 0.003 * 2 * PI * 65);
}

TEST(path_empty_small_hole) {
  Params2 p; p.size = 20; const PathSet ps = pathsOf(ring(200, 200, 100, 100, 60, 4), 200, 200, p);
  CHECK(ps.paths.size() == 1);
  int empties = 0; for (auto e : ps.emptyContour) empties += e; CHECK(empties == 1);
}

TEST(path_c_closing) {
  Params2 p; p.size = 20; const PathSet ps = pathsOf(cshape(240, 240, 120, 120, 80, 40, 6), 240, 240, p);
  CHECK(ps.paths.size() == 2);
}

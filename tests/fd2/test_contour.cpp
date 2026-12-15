#include "check.h"
#include "shapes.h"
#include "fd2_contour.h"
using namespace fd2;
using namespace fd2t;

static const double PI = 3.14159265358979323846;

TEST(contour_disc) {
  const Img a = disc(200, 200, 100, 100, 50);
  const Loops L = extractContours(a.data(), 200, 200, 0.5);
  CHECK(L.size() == 1);
  if (L.size() != 1) return;
  CHECK(isOuter(L[0]));
  CHECK_NEAR(std::fabs(area(L[0])), PI * 50 * 50, 0.005 * PI * 50 * 50);
}

TEST(contour_ring) {
  const Img a = ring(200, 200, 100, 100, 60, 30);
  const Loops L = extractContours(a.data(), 200, 200, 0.5);
  CHECK(L.size() == 2);
  if (L.size() != 2) return;
  const int o = isOuter(L[0]) ? 0 : 1;
  CHECK(isOuter(L[o]) && !isOuter(L[1 - o]));
  CHECK_NEAR(std::fabs(area(L[1 - o])), PI * 30 * 30, 0.005 * PI * 30 * 30);
}

TEST(edges_table) {
  Params2 p; p.size = 16; p.distance = 2;
  p.position = Position::Outside; Edges e = edgesOf(p); CHECK_NEAR(e.Dn, 2, 1e-12); CHECK_NEAR(e.Df, 18, 1e-12); CHECK_NEAR(e.Dc, 10, 1e-12); CHECK_NEAR(e.W, 16, 1e-12); CHECK_NEAR(e.h, 8, 1e-12);
  p.position = Position::Center; e = edgesOf(p); CHECK_NEAR(e.Dn, -6, 1e-12); CHECK_NEAR(e.Df, 10, 1e-12); CHECK_NEAR(e.Dc, 2, 1e-12);
  p.position = Position::Inside; e = edgesOf(p); CHECK_NEAR(e.Dn, -2, 1e-12); CHECK_NEAR(e.Df, -18, 1e-12); CHECK_NEAR(e.Dc, -10, 1e-12); CHECK_NEAR(e.W, 16, 1e-12);
  p.scale = 0.5; e = edgesOf(p); CHECK_NEAR(e.Dn, -1, 1e-12); CHECK_NEAR(e.Df, -9, 1e-12); CHECK_NEAR(e.h, 4, 1e-12);
}

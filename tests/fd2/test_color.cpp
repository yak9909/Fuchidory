#include "check.h"
#include "fd2_color.h"
#include "fd2_stroke.h"
#include "fd2_contour.h"
#include <algorithm>
using namespace fd2;

static double cdiff(const RGBA& a, const RGBA& b) { return std::max({ std::fabs(a.r - b.r), std::fabs(a.g - b.g), std::fabs(a.b - b.b), std::fabs(a.a - b.a) }); }
static Params2 grad(double seam = 0.2, double repeat = 1) { Params2 p; p.fill = Fill::Along; p.colorA = { 1, 0.2f, 0, 1 }; p.colorB = { 0, 0.3f, 1, 1 }; p.seamBlur = seam; p.repeat = repeat; return p; }

TEST(oklab_roundtrip) {
  for (RGBA c : { RGBA{ 1, 0, 0, 1 }, RGBA{ 0.2f, 0.7f, 0.4f, 1 }, RGBA{ 0.9f, 0.9f, 0.05f, 1 } }) {
    float L, a, b; srgbToOklab(c.r, c.g, c.b, L, a, b); float r, g, bb; oklabToSrgb(L, a, b, r, g, bb);
    CHECK_NEAR(r, c.r, 1e-5); CHECK_NEAR(g, c.g, 1e-5); CHECK_NEAR(bb, c.b, 1e-5);
  }
}
TEST(gradient_ends) {
  const Params2 p = grad(0);
  CHECK(cdiff(colorAtS(p, 0, 100, false), p.colorA) < 1e-5);
  CHECK(cdiff(colorAtS(p, 100, 100, false), p.colorB) < 1e-5);   // s = L is the end, not wrapped to the start
  CHECK(cdiff(colorAtS(p, 50, 100, false), mixColor(p, p.colorA, p.colorB, 0.5)) < 1e-5);
}
TEST(seam_blur_continuous) {
  const Params2 p = grad(0.2);
  CHECK(cdiff(colorAtS(p, 100 - 1e-4, 100, true), colorAtS(p, 1e-4, 100, true)) < 1e-3);
  const Params2 q = grad(0.2, 3);
  CHECK(cdiff(colorAtS(q, 100.0 / 3 - 1e-4, 100, true), colorAtS(q, 100.0 / 3 + 1e-4, 100, true)) < 1e-3);
}
TEST(seam_not_blurred_at_trim_end) {
  const Params2 p = grad(0.2);
  CHECK(cdiff(colorAtS(p, 100, 100, false), p.colorB) < 1e-5);
  CHECK(cdiff(colorAtS(p, 0, 100, false), p.colorA) < 1e-5);
}
TEST(pathcolor_concave_corner) {
  // a loop with a concave corner at (100,100): the legs (0,100)->(100,100) and (100,100)->(100,0) fold toward x<100, y<100
  Path P; P.contour = 0; P.pts = { 0, 100, 100, 100, 100, 0, 200, 0, 200, 200, 0, 200 }; P.cum = arcTable(P.pts); P.L = P.cum.back();
  Params2 p = grad(0.2, 4); p.size = 16; const double h = 8;
  const PieceShape S = shapeOf(Interval{ 0, 0, P.L, EndKind::Trim, EndKind::Trim, true }, p);
  const auto prims = buildPrims(P, S, h, Cap::Butt);
  auto colorAt = [&](double x, double y) { std::vector<NearSeg> near; for (const auto& q : prims) { const StrokeSample r = evalPrim(q, x, y); near.push_back({ r.sd, r.s }); } return pathColor(p, near, P.L, p.size, true, true); };
  double cross = 0, straight = 0;
  for (int i = 0; i < 60; i++) {   // across the bisector, 4 px inside the corner
    const double u0 = -3 + i * 0.1, u1 = u0 + 0.1;
    cross = std::max(cross, cdiff(colorAt(96 + u0, 96 - u0), colorAt(96 + u1, 96 - u1)));
    straight = std::max(straight, cdiff(colorAt(40 + u0, 96), colorAt(40 + u1, 96)));
  }
  CHECK(straight > 0);
  CHECK(cross <= 3 * straight);
}

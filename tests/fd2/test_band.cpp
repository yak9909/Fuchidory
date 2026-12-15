#include "check.h"
#include "shapes.h"
#include "fd2_band.h"
#include "fd2_contour.h"
#include <random>
using namespace fd2;
using namespace fd2t;

static BandGeom bandOf(const Img& a, int w, int h, const Params2& p) { return buildBand(extractContours(a.data(), w, h, p.threshold), p); }

// an exact square contour 100..200 (an outer contour: positive shoelace area, as K1 gives). Traced images chamfer corners
// by half a pixel, so corner values are tested on this one
static Loops square() { return Loops{ Loop{ 100, 100, 200, 100, 200, 200, 100, 200 } }; }

TEST(square_is_outer) { CHECK(isOuter(square()[0])); }

TEST(band_outside_round) {
  Params2 p; p.size = 10; const BandGeom g = buildBand(square(), p);
  CHECK_NEAR(bandCoverage(g, 150, 205), 1, 1e-9);
  CHECK_NEAR(bandCoverage(g, 150, 212), 0, 1e-9);
  CHECK_NEAR(bandCoverage(g, 150, 210), 0.5, 0.05);
  CHECK(bandCoverage(g, 207, 207) > 0.5);         // 9.9 px from the corner
  CHECK_NEAR(bandCoverage(g, 208, 208), 0, 1e-9);  // 11.3 px
  CHECK_NEAR(bandCoverage(g, 150, 150), 0, 1e-9);  // deep in the fill
  CHECK_NEAR(bandCoverage(g, 150, 200), 1, 1e-9);  // on the contour: tucked half a pixel under the fill
  CHECK_NEAR(fillSignedDistance(g, 150, 205), 5, 0.05);
  CHECK_NEAR(fillSignedDistance(g, 150, 190), -10, 0.05);
}

TEST(band_outside_miter_bevel) {
  Params2 p; p.size = 10; p.join = Join::Miter; p.miterLimit = 4;
  BandGeom g = buildBand(square(), p);
  CHECK_NEAR(bandCoverage(g, 209, 209), 1, 1e-6);
  p.join = Join::Bevel; g = buildBand(square(), p);
  CHECK_NEAR(bandCoverage(g, 209, 209), 0, 1e-6);
  CHECK_NEAR(bandCoverage(g, 150, 205), 1, 1e-6);
}

TEST(band_inside_no_hole_bleed) {
  // a ring, and inside its hole a separate small disc
  const Img a = unite(ring(300, 300, 150, 150, 100, 50), disc(300, 300, 150, 150, 10));
  Params2 p; p.size = 20; p.position = Position::Inside; const BandGeom g = bandOf(a, 300, 300, p);
  CHECK_NEAR(bandCoverage(g, 150, 125), 0, 1e-9);   // in the hole, 15 px from the disc and 25 px from the ring: transparent
  CHECK_NEAR(bandCoverage(g, 150, 55), 1, 1e-9);    // inside the ring's body, 5 px from its outer edge
  for (size_t k = 0; k < g.contours.size(); k++) CHECK_NEAR(contourBandCoverage(g, (int)k, 150, 125), 0, 1e-9);
}

TEST(band_gap_distance) {
  const Img a = unite(rect(300, 300, 50, 100, 144, 200), rect(300, 300, 150, 100, 250, 200));   // a 6 px gap at x 144..150
  Params2 p; p.size = 10; p.distance = 4; const BandGeom g = bandOf(a, 300, 300, p);
  CHECK_NEAR(bandCoverage(g, 147, 150), 0, 1e-9);
  for (size_t k = 0; k < g.contours.size(); k++) CHECK_NEAR(contourBandCoverage(g, (int)k, 147, 150), 0, 1e-9);
}

static void unionEqualsBand(Join join) {
  const Img a = unite(unite(rect(300, 300, 60, 60, 160, 160), disc(300, 300, 200, 190, 50)), ring(300, 300, 90, 230, 40, 15));
  for (Position pos : { Position::Outside, Position::Center, Position::Inside }) {
    Params2 p; p.size = 14; p.distance = 2; p.position = pos; p.join = join; const BandGeom g = bandOf(a, 300, 300, p);
    std::mt19937 rng(7); std::uniform_real_distribution<double> U(20, 280); double worst = 0;
    for (int i = 0; i < 4000; i++) { const double x = U(rng), y = U(rng); double m = 0;
      for (size_t k = 0; k < g.contours.size(); k++) m = std::max(m, contourBandCoverage(g, (int)k, x, y));
      worst = std::max(worst, std::fabs(m - bandCoverage(g, x, y))); }
    CHECK_NEAR(worst, 0, 0.02);   // the edges are polygons with arcs within 0.02 px: per contour and all together differ that much
  }
}
TEST(bandk_union_equals_band_round) { unionEqualsBand(Join::Round); }
TEST(bandk_union_equals_band_miter) { unionEqualsBand(Join::Miter); }

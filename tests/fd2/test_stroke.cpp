#include "check.h"
#include "fd2_stroke.h"
#include "fd2_trim.h"
#include "fd2_band.h"
#include "fd2_contour.h"
#include <algorithm>
using namespace fd2;

static const double PI = 3.14159265358979323846;
static Path pathOf(Loop pts) { Path P; P.contour = 0; P.pts = std::move(pts); P.cum = arcTable(P.pts); P.L = P.cum.back(); return P; }
// a square path (0,0) -> (1000,0) -> (1000,1000) -> (0,1000): s = x along the top edge, the normal (ty, -tx) points up (y < 0)
static Path bigSquare() { return pathOf({ 0, 0, 1000, 0, 1000, 1000, 0, 1000 }); }
// an L: the notch is the top right quarter; (500, 500) is the concave corner
static Path bigL() { return pathOf({ 0, 0, 500, 0, 500, 500, 1000, 500, 1000, 1000, 0, 1000 }); }
static BandGeom geomOf(const Path& P) { BandGeom g; g.contours = { P.pts }; g.outer = { 1 }; return g; }
static TrimField fieldOf(const PathSet& S, const BandGeom& g, double dc) { TrimField f; f.build(S, g, dc, 50, 1200, 1200, true); return f; }

// the centre line of a border offset by dc: a convex corner adds a quarter circle, a concave one takes dc from both edges
TEST(trim_centre_length) {
  const Path P = bigSquare(); const TrimMeasure m = measureOf(P, geomOf(P), 5);
  CHECK_NEAR(m.side, 1, 0); CHECK_NEAR(m.Lc, 4000 + 2 * PI * 5, 1e-6); CHECK_NEAR(m.Ve[0], 1000, 1e-9); CHECK_NEAR(m.Vs[1], 1000 + PI * 5 / 2, 1e-9);
  const Path Q = bigL(); const TrimMeasure n = measureOf(Q, geomOf(Q), 5);
  CHECK_NEAR(n.Lc, 4000 + 5 * (2 * PI * 5 / 4) - 2 * 5, 1e-6);   // five convex corners, one concave
  CHECK_NEAR(contourS(Q, n, n.Vs[2]), 1005, 1e-9);                  // the edge after the concave corner starts dc into it
}
// a traced contour's concave corner is two half turns and a half-pixel chamfer: once the chamfer's offset is gone its
// neighbours meet as at the sharp corner, and the centre line's length changes continuously with the offset (an edge that
// vanishes shrinks to nothing first)
TEST(trim_centre_length_continuous) {
  const Path sharp = bigL(), cham = pathOf({ 0, 0, 500, 0, 500, 499.5, 500.5, 500, 1000, 500, 1000, 1000, 0, 1000 });
  double prev = -1, worst = 0;
  for (double d = 0; d <= 20; d += 0.01) {
    const double a = measureOf(cham, geomOf(cham), d).Lc;
    if (d > 1) CHECK_NEAR(a, measureOf(sharp, geomOf(sharp), d).Lc, 1e-6);
    if (prev >= 0) worst = std::max(worst, std::fabs(a - prev)); prev = a;
  }
  CHECK(worst < 0.01 * (5 * PI / 2 + 2) + 1e-6);   // |dLc / dd| <= the turns' arcs + the concave corner's 2 tan(45 deg)
}
// around a convex corner the place moves on along the arc: no jump (the user, 12/16: "it can appear continuously")
TEST(trim_convex_corner_continuous) {
  const Path P = bigSquare(); PathSet S; S.paths = { P }; S.order = { 0 }; const BandGeom g = geomOf(P); const TrimField f = fieldOf(S, g, 6);
  double prev = -1, maxStep = 0;
  for (int i = 0; i <= 90; i++) { const double a = PI / 2 * i / 90, x = 1000 + 4 * std::sin(a), y = -4 * std::cos(a);   // radius 4, from up to right
    std::vector<Place> q; f.places(x, y, 0.5, q); CHECK(!q.empty()); const double v = q[0].v;
    if (prev >= 0) maxStep = std::max(maxStep, std::fabs(v - prev)); prev = v; }
  CHECK_NEAR(prev, 1000 + 6 * PI / 2, 1e-6); CHECK(maxStep < 0.2);   // 6 pi / 2 over 90 steps: 0.105 each
}
// at a concave corner both edges give the bisector the same place: the next edge goes on from where the last one ended
// (the user, 12/16: "it should grow on from the filled part")
TEST(trim_concave_corner_continuous) {
  const Path P = bigL(); PathSet S; S.paths = { P }; S.order = { 0 }; const BandGeom g = geomOf(P); const TrimField f = fieldOf(S, g, 6);
  for (double d : { 1.0, 6.0, 11.0 }) {
    const double x = 500 + d, y = 500 - d;   // on the bisector of the concave corner, in the notch
    Place a = f.placeOn(1, x - 1e-7, y), b = f.placeOn(2, x, y + 1e-7);   // edge 1 (down the notch), edge 2 (along its floor)
    CHECK_NEAR(a.v, b.v, 1e-4); CHECK_NEAR(a.dist, d, 1e-6); CHECK_NEAR(b.dist, d, 1e-6);
  }
}
TEST(color_position) {
  const Path P = bigSquare(); std::vector<ColorSeg> g; colorSegs(P, Interval{ 0, 3990, 4020, EndKind::Trim, EndKind::Trim, false }, g);   // across the start point
  double d, s, best = 1e9, bs = 0; for (const auto& q : g) { nearestOn(q, 10, -4, d, s); if (d < best) { best = d; bs = s; } }
  CHECK_NEAR(best, 4, 1e-9); CHECK_NEAR(bs, 4010, 1e-9); CHECK(g[0].blur);
}

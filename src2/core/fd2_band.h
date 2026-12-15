// Fuchidory2 - the border's range (design 4.2): B for the whole fill, B_k per contour.
#pragma once
#include "fd2_types.h"

namespace fd2 {

struct BandGeom {                  // one render's geometry, read only
  Loops contours;                  // after smoothing / corner rebuild
  std::vector<int> outer;          // 1: contours[k] is an outer contour, 0: a hole
  Loops outerEdge;                 // Miter / Bevel: the far edge of B (all contours offset together). Round: empty
  std::vector<Loops> outerEdgeK;   // Miter / Bevel: the far edge of contour k's own band. Round: empty
  Edges E;
  double sigma;                    // +1: the far edge lies outside the near one (outside, centre), -1: inside
  bool aa;
};
BandGeom buildBand(const Loops& contours, const Params2& p);
// signed distance from the fill (all contours together), outside positive
double fillSignedDistance(const BandGeom&, double px, double py);
// coverage of B (0..1)
double bandCoverage(const BandGeom&, double px, double py);
// coverage of B_k = min(B, contour k's own band)
double contourBandCoverage(const BandGeom&, int k, double px, double py);

// helpers shared with later stages
double distToLoop(const Loop& p, double x, double y);
bool insideLoops(const Loops& loops, double x, double y);   // non-zero winding

} // namespace fd2

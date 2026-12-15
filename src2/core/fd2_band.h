// Fuchidory2 - the border's range (design 4.2): B for the whole fill, B_k per contour.
// Both edges are polygons (Clipper offsets of the fill, round joins: arc error <= 0.02 px; the far edge with the chosen join),
// so a pixel needs only its inside / outside state and, within one pixel of an edge, the distance to it.
#pragma once
#include "fd2_types.h"
#include <algorithm>

namespace fd2 {

struct BandGeom {                  // one render's geometry, read only
  Loops contours;                  // after smoothing / corner rebuild
  std::vector<int> outer;          // 1: contours[k] is an outer contour, 0: a hole
  Loops nearEdge, farEdge;         // B's edges: the fill offset by Dn' (= Dn - sigma 0.5: tucked under the source) and by Df
  std::vector<Loops> nearEdgeK, farEdgeK;   // contour k's own band: its region P_k offset by sigma_k Dn', sigma_k Df
  Edges E;
  double sigma;                    // +1: the far edge lies outside the near one (outside, centre), -1: inside
  bool aa;
};
BandGeom buildBand(const Loops& contours, const Params2& p);

// the coverage formulas, from signed distances to the edge polygons (negative inside the polygon). sk: +1 outer contour, -1 hole
inline double bandCov(bool aa, double m) { return aa ? std::min(1.0, std::max(0.0, m + 0.5)) : (m >= 0 ? 1.0 : 0.0); }
inline double bandFromSd(const BandGeom& g, double sdNear, double sdFar, double sk = 1) {
  return std::min(bandCov(g.aa, sk * g.sigma * sdNear), bandCov(g.aa, -sk * g.sigma * sdFar));
}

// direct evaluation (every segment; for tests - the renderer uses the same formulas with a grid)
double fillSignedDistance(const BandGeom&, double px, double py);
double bandCoverage(const BandGeom&, double px, double py);
double contourBandCoverage(const BandGeom&, int k, double px, double py);

double distToLoop(const Loop& p, double x, double y);
double sdLoops(const Loops& loops, double x, double y);      // signed distance to the region the loops enclose (non-zero winding)
bool insideLoops(const Loops& loops, double x, double y);

} // namespace fd2

// Fuchidory2 - the paths that are trimmed, dashed and stroked: the source's contours themselves, with a start point,
// a direction and an order (layer coordinates).
#pragma once
#include "fd2_band.h"

namespace fd2 {

struct Path {
  int contour;                 // the contour it comes from
  Loop pts;                    // closed polyline; pts[0] is the start point, direction as p.clockwise (layer coordinates)
  std::vector<double> cum;     // cum[i]: length from pts[0] to vertex i; cum[n] = L
  double L;
  double Lref = 0;             // when L is the border's centre line (withCentreLengths): the contour's own length
  double orderKey[2];          // (primary, secondary), layer coordinates
};
struct PathSet {
  std::vector<Path> paths;
  std::vector<int> order;            // path indices in the order chosen by p.order
};
PathSet buildPaths(const BandGeom& g, const Params2& p, const Mat2& bufToLayer);
// layer[k]: the loop contour k was mapped from by toBuf: start point, direction and order are taken there
PathSet buildPathsLayer(const Loops& layer, const Mat3& toBuf, const Params2& p);
// point and unit tangent at arc length s (wrapped into [0, L))
void pointAtS(const Path&, double s, double& x, double& y, double& tx, double& ty);
// the segment index i with cum[i] <= s < cum[i+1] (s wrapped into [0, L))
int segmentAt(const Path&, double s);

} // namespace fd2

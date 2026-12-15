// Fuchidory2 - the border's range (design 4.2)
#include "fd2_band.h"
#include "fd2_contour.h"
#include "fd2_offset.h"
#include <limits>

namespace fd2 {

static inline double segDist2(double px, double py, double ax, double ay, double bx, double by) {
  const double dx = bx - ax, dy = by - ay, L2 = dx * dx + dy * dy;
  double t = L2 > 0 ? ((px - ax) * dx + (py - ay) * dy) / L2 : 0; t = t < 0 ? 0 : t > 1 ? 1 : t;
  const double qx = ax + dx * t - px, qy = ay + dy * t - py; return qx * qx + qy * qy;
}
double distToLoop(const Loop& p, double x, double y) {
  const size_t n = p.size() / 2; double best = std::numeric_limits<double>::infinity();
  for (size_t i = 0; i < n; i++) { const size_t j = (i + 1) % n; best = std::min(best, segDist2(x, y, p[2 * i], p[2 * i + 1], p[2 * j], p[2 * j + 1])); }
  return std::sqrt(best);
}
bool insideLoops(const Loops& loops, double x, double y) { int w = 0; for (const auto& l : loops) w += windingAt(x, y, l); return w != 0; }
double sdLoops(const Loops& L, double x, double y) {
  double d = std::numeric_limits<double>::infinity(); for (const auto& l : L) d = std::min(d, distToLoop(l, x, y));
  return insideLoops(L, x, y) ? -d : d;
}

BandGeom buildBand(const Loops& contours, const Params2& p) {
  BandGeom g; g.contours = contours; g.E = edgesOf(p); g.aa = p.antialias;
  g.sigma = g.E.Df >= g.E.Dn ? 1 : -1;
  for (const auto& c : contours) g.outer.push_back(isOuter(c) ? 1 : 0);
  if (g.E.W <= 0 || contours.empty()) return g;
  const double Dn2 = g.E.Dn - g.sigma * 0.5;
  // (an offset of 0 returns the loops themselves)
  g.nearEdge = offsetLoopsD(contours, Dn2, Join::Round, 2.0);
  g.farEdge = offsetLoopsD(contours, g.E.Df, p.join, p.miterLimit);
  for (size_t k = 0; k < contours.size(); k++) {
    const double sk = g.outer[k] ? 1 : -1; const Loop region = g.outer[k] ? contours[k] : revPts(contours[k]);
    g.nearEdgeK.push_back(offsetLoopsD(Loops{ region }, sk * Dn2, Join::Round, 2.0));
    g.farEdgeK.push_back(offsetLoopsD(Loops{ region }, sk * g.E.Df, p.join, p.miterLimit));
  }
  return g;
}

double fillSignedDistance(const BandGeom& g, double px, double py) { return sdLoops(g.contours, px, py); }

double bandCoverage(const BandGeom& g, double px, double py) {
  if (g.E.W <= 0 || g.contours.empty()) return 0;
  return bandFromSd(g, sdLoops(g.nearEdge, px, py), sdLoops(g.farEdge, px, py));
}

double contourBandCoverage(const BandGeom& g, int k, double px, double py) {
  const double B = bandCoverage(g, px, py); if (B <= 0) return 0;
  const double sk = g.outer[k] ? 1 : -1;
  return std::min(B, bandFromSd(g, sdLoops(g.nearEdgeK[k], px, py), sdLoops(g.farEdgeK[k], px, py), sk));
}

} // namespace fd2

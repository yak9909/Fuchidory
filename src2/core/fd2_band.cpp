// Fuchidory2 - the border's range (design 4.2). Exact distances to every segment; no search radius (the renderer adds a
// grid that only skips segments that cannot be the nearest).
#include "fd2_band.h"
#include "fd2_contour.h"
#include "fd2_offset.h"
#include <algorithm>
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
static double distToLoops(const Loops& L, double x, double y) { double b = std::numeric_limits<double>::infinity(); for (const auto& l : L) b = std::min(b, distToLoop(l, x, y)); return b; }
bool insideLoops(const Loops& loops, double x, double y) { int w = 0; for (const auto& l : loops) w += windingAt(x, y, l); return w != 0; }

BandGeom buildBand(const Loops& contours, const Params2& p) {
  BandGeom g; g.contours = contours; g.E = edgesOf(p); g.aa = p.antialias;
  g.sigma = g.E.Df >= g.E.Dn ? 1 : -1;
  for (const auto& c : contours) g.outer.push_back(isOuter(c) ? 1 : 0);
  if (p.join != Join::Round && g.E.W > 0) {
    g.outerEdge = offsetLoopsD(contours, g.E.Df, p.join, p.miterLimit);
    for (size_t k = 0; k < contours.size(); k++) {
      // contour k's own region P_k with a positive area (a hole's region is the hole), grown by sigma_k * Df
      const Loop region = g.outer[k] ? contours[k] : revPts(contours[k]);
      g.outerEdgeK.push_back(offsetLoopsD(Loops{ region }, (g.outer[k] ? 1 : -1) * g.E.Df, p.join, p.miterLimit));
    }
  }
  return g;
}

double fillSignedDistance(const BandGeom& g, double px, double py) {
  const double d = distToLoops(g.contours, px, py);
  return insideLoops(g.contours, px, py) ? -d : d;
}

// coverage from a signed margin (positive inside the range)
static inline double cov(const BandGeom& g, double m) { return g.aa ? clampd(m + 0.5, 0, 1) : (m >= 0 ? 1.0 : 0.0); }

// the near edge is tucked half a pixel toward the fill side of the stroke (under the source for outside / centre strokes)
static inline double nearMargin(const BandGeom& g, double e) { return g.sigma * (e - (g.E.Dn - g.sigma * 0.5)); }

double bandCoverage(const BandGeom& g, double px, double py) {
  if (g.E.W <= 0) return 0;
  const double e = fillSignedDistance(g, px, py);
  double far;
  if (g.outerEdge.empty() && g.outerEdgeK.empty()) far = g.sigma * (g.E.Df - e);
  else { const double d = distToLoops(g.outerEdge, px, py), sd = insideLoops(g.outerEdge, px, py) ? -d : d; far = -g.sigma * sd; }
  return std::min(cov(g, nearMargin(g, e)), cov(g, far));
}

double contourBandCoverage(const BandGeom& g, int k, double px, double py) {
  const double B = bandCoverage(g, px, py); if (B <= 0) return 0;
  const Loop& c = g.contours[k]; const double sk = g.outer[k] ? 1 : -1;
  const double d = distToLoop(c, px, py), ins = windingAt(px, py, c) != 0;
  // signed distance from contour k alone, positive on the side outside the fill
  const double ek = (ins ? -1 : 1) * sk * d;
  double far;
  if (g.outerEdgeK.empty()) far = g.sigma * (g.E.Df - ek);
  else { const Loops& O = g.outerEdgeK[k]; const double dO = distToLoops(O, px, py), sd = insideLoops(O, px, py) ? -dO : dO; far = -sk * g.sigma * sd; }
  return std::min(B, std::min(cov(g, nearMargin(g, ek)), cov(g, far)));
}

} // namespace fd2

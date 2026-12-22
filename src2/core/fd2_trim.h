// Fuchidory2 - where a point of the border lies along its path (spec 2026-12-16-fuchidory2-nearest-offset-trim.md).
// A point belongs to its nearest point of all contours (Schmidt 2013 eq. 1; redraw's t / sdf). Its position v is a length
// on the border's centre line - the contour offset by Dc - as AE's Offset Paths -> Trim Paths measures it: a convex corner
// becomes an arc of radius Dc (its outside points get their place on the arc by angle), at a concave corner both edges
// shorten by Dc tan(turn / 2) and meet. Trimming and dashes are cut in v.
#pragma once
#include "fd2_interval.h"
#include "fd2_grid.h"
#include <functional>

namespace fd2 {

struct TrimMeasure {
  double side = 1;                  // the side away from the fill: side * (ty, -tx) for the unit tangent (tx, ty)
  std::vector<double> th;           // per vertex i: the turn from edge i-1 to edge i, + where it opens away from the fill
  std::vector<double> Vs, Ve;       // per edge j: v where its part of the centre line starts / ends
  double Lc = 0;                    // the centre line's length (> 0)
  double dc = 0;                    // the centre line's offset
  std::vector<double> ex, ey, tx, ty, l;   // per edge: start, unit direction, length
  std::vector<double> csC, ceC;            // per edge: its cuts at the centre line's offset dc
  // the medial measure (Params2::medialMeasure): per vertex, the offset the line is measured at (empty: dc everywhere),
  // and per edge the line's length per unit of contour length between its cuts
  std::vector<double> cv, ks;
  double offsetAt(int i) const { return cv.empty() ? dc : cv[i]; }
  // how much of edge j its offset by d loses at its start / end to a concave corner (0 at a convex one)
  double cutStart(int j, double d) const;
  double cutEnd(int j, double d) const;
  // per side (0: d > 0, 1: d < 0), per edge: from offset t on, the edge before (after) it and whether they meet at a
  // concave corner; a new link where an edge between them vanished
  struct Link { double t; int e; bool cut; };
  std::vector<std::vector<Link>> prv[2], nxt[2];
  void buildWaves();
  bool meet(int a, int b, double d, double& ta, double& tb) const;
};
TrimMeasure measureOf(const Path&, const BandGeom&, double dc);
// measure on a line at a per-vertex offset c (signed like dc): edges cut at concave corners by c tan(turn / 2), arcs of
// radius c at convex ones, an edge's length from its two ends' offsets
void applyOffsets(TrimMeasure& m, const Path& P, const std::vector<double>& c);

// the paths with their centre lines' lengths as L (for visibleIntervals: trimming and dashes in v)
PathSet withCentreLengths(const PathSet&, const std::vector<TrimMeasure>&);
// v -> the arc length on the contour itself (arcs map to their vertex); v may run past Lc once
double contourS(const Path&, const TrimMeasure&, double v);

// a point's place: its path, the distance d (signed, + away from the fill) and v; rate = v per pixel across a cut
// f: the contour point, s: its arc length. in: the point lies in this edge's (or corner's) own reach - its stretch of the
// border, one-sided, up to the bisectors with its neighbours at concave corners (a convex corner: its sector)
// dj: how far out the point lies for the line's far edge (signed like d): d on an edge; in a convex corner's sector, by the
// join - round: the distance to the vertex; miter: the larger projection on the two edges' normals (past the miter limit
// also on the bisector: Clipper's square); bevel: on the bisector, measured to the chord between the two offset ends
// nx, ny: the edge's unit normal, away from the fill
struct Place { int path = -1; double dist = 0, d = 0, dj = 0, v = 0, rate = 1, fx = 0, fy = 0, s = 0, nx = 0, ny = 0; bool in = false; };

struct TrimField {
  const PathSet* ps = nullptr; std::vector<TrimMeasure> m; double dc = 0;
  std::vector<int> segPath, segEdge; BoxGrid grid; double reach = 0;
  Join join = Join::Round; double miterLimit = 4;   // the far edge's corners (as B's: Clipper's offset with this join)
  // E given: the medial measure (12/21, the user; after Pixar 2023 Stylizing Ribbons 3.3, width edges trimmed at the medial
  // axis): where the border fills the space on its side - the largest disc there touching the contour at a vertex has a
  // radius rho below the far edge - the line is measured as if the border ended at rho: offset (near + rho) / 2
  void build(const PathSet&, const BandGeom&, double dc, double reach, int w, int h, bool brute, const Edges* E = nullptr);
  // the places of the nearest contour points within `slack` of the nearest one (the nearest first)
  void places(double x, double y, double slack, std::vector<Place>& out) const;
  // every edge and corner whose own reach holds the point, within maxDist of it (the stroke as the union of what the pen
  // sweeps along each piece: overlapping parts overlap)
  // (skipping edges the point lies past the near edge nearD of, on the fill's side: sigma * (d - nearD) < -nearTol)
  // pathShown: paths with something visible (others are skipped); enough(q): stop once it says so
  void members(double x, double y, double maxDist, double nearD, double sigma, double nearTol, std::vector<Place>& out,
               const std::vector<char>* pathShown = nullptr, const std::function<bool(const Place&)>& enough = nullptr) const;
  Place placeOn(int seg, double x, double y) const;
};

// the coverage of a point at place q by the visible pieces of its path (shapes: shapeOf of the path's intervals). Each piece
// ends at its own far edge (sigma: +1 when it lies at d > dc), so a piece never reaches past its width where another
// part's border lies (the near side is B's: the tuck under the source)
double pieceCoverage(const std::vector<PieceShape>& shapes, const Place& q, double Lc, double dc, double h, double sigma, Cap cap, bool aa);

} // namespace fd2

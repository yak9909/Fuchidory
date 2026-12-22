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

// Miter corners with round caps (12/23, the user: turning point 1 without turning, with a round tip; the lab's
// StraightRoundBorder): the pen, a disc of radius h on the centre line, runs on straight past a corner until the miter is
// filled, then goes on along the next edge from where the two centre lines cross. So the round tip fills the miter instead
// of the miter standing out of it. For corners opening to the far edge that turn 20 degrees or more (the corners
// sharpenCorners rebuilds); gentler vertices stay arcs, where a miter and an arc differ by under 2 %. A corner closing to
// the far edge (20 degrees or more) the same way: straight on until the near edges' corner is filled, then along the next
// edge from the crossing - where the contour goes on nearly straight (within 20 degrees: a slanted edge is traced as a fine
// zigzag) on both sides for as long as the whole border needs, and nothing else blocks the border there; else the medial
// measure holds.
struct CornerRule { bool on = false; double sigma = 1, Df = 0, Dc = 0, h = 0, miterLimit = 4; };
CornerRule cornerRuleOf(const Params2&);
// a turn's two runs past the contour's vertex: the first edge's beyond its end, the next edge's before its start
void cornerRuns(const CornerRule&, double turn, double& after, double& before);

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
  // CornerRule's corners, per vertex (st; empty: none on this path). runA: how far past the vertex the pen goes on the line
  // before it, runB: how far before the vertex it starts on the line after it (negative at a corner closing to the far edge:
  // short of the vertex; the edges are not cut there). lo, hi per edge: the stretch of v the pen spends between the corners
  // before and after it
  std::vector<char> st; std::vector<double> runA, runB, lo, hi;
  // round joins: a corner closing to the far edge is turned too (12/23, the user), about the point (x, y) where the two sides'
  // far edges meet, as a corner opening to it is turned about the contour's vertex. The contour from s1 to s2 (the feet of
  // that point on the two sides) is one turn by phi of the pen's line. The measure is not changed by it: the turn takes the
  // len of v the centre line has between the feet, from v0 on (so a pivot that comes or goes moves nothing else); (ux, uy):
  // from the point towards the first foot. pe0, pe1 per edge: the pivot its start (up to csC) / end (from l - ceC) lies in, or -1
  struct Pivot { double x, y, s1, s2, ux, uy, turn, phi, h, far, near, v0; int j1, j2; double t1, t2, len = 0; };
  std::vector<Pivot> pv; std::vector<int> pe0, pe1;
  bool straight(int i) const { return !st.empty() && st[i]; }
  double corner(int i, double c) const;   // v from the end of the edge before vertex i to the start of the one after it
  void setStretches();
  void setPivots();   // pv, pe0, pe1 given: the edges' stretches end at the feet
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
TrimMeasure measureOf(const Path&, const BandGeom&, double dc, const CornerRule& rule = CornerRule(), const std::vector<char>* ordinary = nullptr, int side = 0);   // ordinary: vertices left out of the rule
// how far the contour goes on nearly straight from vertex i (after: forwards), in edges and length
int straightRun(const TrimMeasure&, int i, bool after, double& len);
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
struct Place { int path = -1; double dist = 0, d = 0, dj = 0, v = 0, rate = 1, fx = 0, fy = 0, s = 0, nx = 0, ny = 0; bool in = false;
  // (CornerRule) the stretch of v whose discs count here; nearCut: on an edge's line run on past its corner, cut at its near side
  double lo = -1e300, hi = 1e300; bool nearCut = false; double x = 0, y = 0; };

// the paths before their points within the tracing's noise were left out; kept[p][i]: point i of path p among them
struct TracedPaths { PathSet S; std::vector<std::vector<int>> kept; };

struct TrimField {
  const PathSet* ps = nullptr; std::vector<TrimMeasure> m; double dc = 0;
  std::vector<int> segPath, segEdge; BoxGrid grid; double reach = 0;
  std::vector<double> segBox; BoxGrid wideGrid; double wideReach = 0;   // members() farther than reach (miter tips): the edges per cell, gathered once
  void widen(double maxDist, int w, int h);
  CornerRule rule;   // (set before build)
  bool turnInside = false;   // (set before build) TrimMeasure::Pivot
  // round caps by the turned corners: the piece's discs. The pen's line is the disc's diameter, on the turn from the pivot
  // to the contour behind it (so the disc grows into the corner and back)
  void capDiscs(PieceShape& S) const;
  bool penAt(int path, double v, double& cx, double& cy, double& r) const;
  void findPivots(int path, const Edges&, int w, int h);
  Place placeOnEdge(int seg, double x, double y) const;   // placeOn without the pivots
  Join join = Join::Round; double miterLimit = 4;   // the far edge's corners (as B's: Clipper's offset with this join)
  // E given: the medial measure (12/21, the user; after Pixar 2023 Stylizing Ribbons 3.3, width edges trimmed at the medial
  // axis): where the border fills the space on its side - the largest disc there touching the contour at a vertex has a
  // radius rho below the far edge - the line is measured as if the border ended at rho: offset (near + rho) / 2
  void build(const PathSet&, const BandGeom&, double dc, double reach, int w, int h, bool brute, const Edges* E = nullptr, const TracedPaths* traced = nullptr);
  // the places of the nearest contour points within `slack` of the nearest one (the nearest first)
  void places(double x, double y, double slack, std::vector<Place>& out) const;
  // every edge and corner whose own reach holds the point, within maxDist of it (the stroke as the union of what the pen
  // sweeps along each piece: overlapping parts overlap)
  // (skipping edges the point lies past the near edge nearD of, on the fill's side: sigma * (d - nearD) < -nearTol)
  // pathShown: paths with something visible (others are skipped); enough(q): stop once it says so
  void members(double x, double y, double maxDist, double nearD, double sigma, double nearTol, std::vector<Place>& out,
               const std::vector<char>* pathShown = nullptr, const std::function<bool(const Place&)>& enough = nullptr) const;
  Place placeOn(int seg, double x, double y) const;
  // the point on edge seg's line run on past its end (after) or before its start, at a CornerRule corner. in: it lies in the
  // corner's miter or on the border next to it on the other side, no farther along than the disc can reach
  Place placePast(int seg, bool after, double x, double y) const;
};

// the coverage of a point at place q by the visible pieces of its path (shapes: shapeOf of the path's intervals). Each piece
// ends at its own far edge (sigma: +1 when it lies at d > dc), so a piece never reaches past its width where another
// part's border lies (the near side is B's: the tuck under the source). blur: the width in px its edges fade over (0: hard)
double pieceCoverage(const std::vector<PieceShape>& shapes, const Place& q, double Lc, double dc, double h, double sigma, Cap cap, double blur);

} // namespace fd2

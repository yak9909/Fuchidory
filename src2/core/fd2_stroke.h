// Fuchidory2 - the stroke of one visible piece (design 4.8): signed distance (negative inside) and the colour position s.
// A piece is broken into primitives (segment rectangles, join discs, caps, ellipse) so the renderer can bin them in a grid.
#pragma once
#include "fd2_interval.h"

namespace fd2 {

struct StrokeSample { double sd; double s; };
enum class PrimKind { Seg, Disk, CapRound, CapSquare, EllipseRound, EllipseSquare };
struct Prim {
  PrimKind kind;
  double ax, ay, bx, by;   // Seg: A -> B. Disk / caps / ellipse: centre (ax, ay), unit tangent (bx, by) (caps: pointing outward)
  double s0, s1;           // Seg: s at A, B. Disk: s. Caps: s at the root, s at the tip. Ellipse: s at the back tip, the front tip
  double h, half;          // half width; ellipse: half length along the tangent
  // Seg: a capsule (round joins come from the round ends; the minimum over capsules is the exact distance to the line).
  // Near the inner line's ends it is cut by the end planes: clipA keeps dot(p - (cax, cay), (ctax, ctay)) >= 0, clipB keeps
  // dot(p - (cbx, cby), (ctbx, ctby)) <= 0
  bool clipA, clipB; double cax, cay, ctax, ctay, cbx, cby, ctbx, ctby;
  double bbox[4];          // x0, y0, x1, y1 of the area where sd <= 0 (plus nothing)
};
// tuck: the inner line's boxes and join discs are this much wider (the renderer passes 0.5: the band's near edge is tucked
// half a pixel under the source, and B clips the other side). Caps and ellipses keep h, so their tips stay where D-55 puts them
std::vector<Prim> buildPrims(const Path&, const PieceShape&, double h, Cap cap, double tuck = 0);
StrokeSample evalPrim(const Prim&, double px, double py);
// min over all primitives (the one with the smallest sd gives s)
StrokeSample pieceDistance(const Path&, const PieceShape&, double h, Cap cap, double px, double py);
double strokeCoverage(double sd, bool aa);

} // namespace fd2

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
  double t0x, t0y, t1x, t1y;   // Disk (a join): the incoming and outgoing directions. It covers only the wedge between the
                               // two segments' ends (beyond the incoming box, before the outgoing one), as a stroker's round join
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

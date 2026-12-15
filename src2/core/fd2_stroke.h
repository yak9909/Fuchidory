// Fuchidory2 - the stroke of the visible pieces, as polygons (docs/superpowers/specs/2026-12-16-fuchidory2-reference-stroke.md).
// The path is the source's own contour. A piece [a, b] is cut out of it by arc length (Skia SkContourMeasure::getSegment,
// Rive TrimPath, Lottie applyTrimPath) and thickened by the local stroke-to-fill method (Nehab 2020, section 2 and fig. 6a):
// a quad per segment, the outer join, the inner join, the caps - every part oriented the same way - and their union.
#pragma once
#include "fd2_interval.h"

namespace fd2 {

// the piece's area: every point within R of the line along its normal, to both sides; joins as chosen, caps as S says
Loops strokePiece(const Path&, const PieceShape& S, double R, Join join, double miterLimit, Cap cap);

Loops uniteLoops(const Loops& parts);                        // non-zero union
Loops clipLoops(const Loops& a, const Loops& b, bool keep);   // keep: a inside b, else a outside b

double strokeCoverage(double sd, bool aa);

// colour: the nearest point of a visible piece's own stretch of the path gives the position s
struct ColorSeg { double ax, ay, bx, by, s0, s1; int path; bool blur; };
void colorSegs(const Path&, const Interval&, std::vector<ColorSeg>& out);   // s runs on past L when the interval crosses the start
void nearestOn(const ColorSeg&, double x, double y, double& d, double& s);

} // namespace fd2

// Fuchidory2 - the colour along the visible pieces of the paths. (The pieces' area is fd2_trim.h: each point of the border
// by its nearest contour point and its place on the border's centre line.)
#pragma once
#include "fd2_interval.h"

namespace fd2 {

// colour: the nearest point of a visible piece's own stretch of the path gives the position s
struct ColorSeg { double ax, ay, bx, by, s0, s1; int path; bool blur; };
void colorSegs(const Path&, const Interval&, std::vector<ColorSeg>& out);   // s runs on past L when the interval crosses the start
void nearestOn(const ColorSeg&, double x, double y, double& d, double& s);

} // namespace fd2

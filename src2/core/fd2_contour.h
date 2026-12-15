// Fuchidory2 - contours (design 4.1): copied from the current Fuchidory (src/core/fd_geom.cpp), unchanged in behaviour.
#pragma once
#include "fd2_types.h"
#include <cmath>

namespace fd2 {

inline double hyp(double x, double y) { return std::sqrt(x * x + y * y); }
inline double clampd(double x, double a, double b) { return x < a ? a : x > b ? b : x; }

// iso-lines of alpha (w x h, row-major, 0..1) at threshold T, marching squares with linear interpolation; filled side on the left
Loops extractContours(const float* alpha, int w, int h, double T);
double area(const Loop& p);                 // signed (shoelace)
bool isOuter(const Loop& p);                // an outer contour (fill inside) rather than a hole
Loop revPts(const Loop& p);
Loop rdpClosed(const Loop& p, double eps);
Loop smoothClosed(const Loop& p, double sigma);
Loop sharpenCorners(const Loop& p, double w1, double minDeg);   // A-3 corner rebuild
int windingAt(double x, double y, const Loop& p);
std::vector<double> arcTable(const Loop& pts);   // cum[i], i = 0..n (cum[n] = perimeter)

} // namespace fd2

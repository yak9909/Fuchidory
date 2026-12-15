// Fuchidory2 - polygon offsets with Clipper2 (double coordinates, 1e-4 px precision)
#pragma once
#include "fd2_types.h"

namespace fd2 {
// offset the regions the loops enclose (positive area = filled) by delta px (positive grows); arcTol in px
Loops offsetLoopsD(const Loops& loops, double delta, Join join, double miterLimit, double arcTol = 0.02);
}

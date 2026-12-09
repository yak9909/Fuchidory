// Fuchidory - colour: gradient interpolation (A-8) and the gradient lookup table. Port of the preview.
#pragma once
#include <vector>
#include "fd_params.h"

namespace fd {

void mixColor(const double c0[3], const double c1[3], double t, Interp mode, double out[3]);
// n entries of [r, g, b, a] (sRGB, straight), as the preview's buildLUT
std::vector<float> buildLUT(const std::vector<Stop>& stops, Interp mode, int n);

} // namespace fd

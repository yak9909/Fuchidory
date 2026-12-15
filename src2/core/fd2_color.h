// Fuchidory2 - colours (design 4.9, 4.10): two-stop gradient along the path, OKLab / RGB, seam blur, continuity blending.
// Colours are straight (not premultiplied) values as AE gives them (sRGB-encoded in 8 / 16 bpc projects).
#pragma once
#include "fd2_types.h"
#include <vector>

namespace fd2 {

void srgbToOklab(float r, float g, float b, float& L, float& A, float& B);
void oklabToSrgb(float L, float A, float B, float& r, float& g, float& b);
RGBA mixColor(const Params2&, const RGBA& c0, const RGBA& c1, double t);   // in the gradient's interpolation space, clamped to 0..1
RGBA mixColorRaw(const Params2&, const RGBA& c0, const RGBA& c1, double t); // (the same, unclamped)
RGBA gradientAt(const Params2&, double f);                                   // f in [0, 1]: colorA -> colorB
// the colour at arc length s of a path of length L (s in [0, 2L): an interval may run past the start point once; s == L is the
// end, not the start). blurStartSeam: the path goes on across its start point here (the start seam is blurred too)
RGBA colorAtS(const Params2&, double s, double L, bool blurStartSeam);
// the colour of a pixel from the candidates near it (each primitive's sd and s): nearby parts of the path blend s, far parts
// blend colours, both with weights that fall smoothly to 0 (design 4.9: the colour is continuous inside one path's stroke)
struct NearSeg { double d, s; };
RGBA pathColor(const Params2&, const std::vector<NearSeg>& near, double L, double size, bool periodic, bool blurStartSeam);

} // namespace fd2

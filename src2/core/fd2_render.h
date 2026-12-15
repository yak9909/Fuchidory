// Fuchidory2 - the whole render (design 4.8 residue, 4.10 - 4.12)
#pragma once
#include "fd2_band.h"
#include "fd2_path.h"
#include "fd2_interval.h"

namespace fd2 {

struct Image { int w = 0, h = 0; std::vector<float> px; };                // premultiplied RGBA
struct RenderInput { const float* srcRGBA; int w, h; Mat2 bufToLayer; };   // straight RGBA, w x h (already padded by the host)

// the contours as the renderer uses them: traced, thinned (0.1 px), tiny loops dropped, smoothed, corners rebuilt (miter / bevel)
Loops prepareContours(const float* alpha, int w, int h, const Params2& p);
// the stroke alone (premultiplied, before compositing). brute: evaluate every primitive and edge at every pixel (tests)
Image strokeLayer(const RenderInput&, const Params2&, bool brute = false);
// stroke and source composited (design 4.11); out: straight RGBA, w x h
void render(const RenderInput&, const Params2&, float* outStraightRGBA);

} // namespace fd2

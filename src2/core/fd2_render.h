// Fuchidory2 - the whole render (design 4.8 residue, 4.10 - 4.12)
#pragma once
#include "fd2_band.h"
#include "fd2_path.h"
#include "fd2_interval.h"

namespace fd2 {

struct Image { int w = 0, h = 0; std::vector<float> px; };                // premultiplied RGBA
// The layer's own picture, before its transform: the contours are traced, simplified, smoothed and given their start point,
// direction and order here, then mapped onto the buffer. While the layer only moves, turns, scales or is seen by a moving
// camera, they stay the same (12/22, the user: draw the border from the picture before the transform). Widths, dashes and the
// trimming's lengths are measured on the buffer, as before.
struct LayerTrace {
  const float* alpha = nullptr; int w = 0, h = 0;   // 0..1, row-major
  double px = 1, ox = 0, oy = 0;                    // px picture pixels per layer px; its top left corner in layer px
  Mat3 toBuf;                                       // layer px -> buffer px
};
struct RenderInput { const float* srcRGBA; int w, h; Mat2 bufToLayer; const LayerTrace* trace = nullptr; };   // straight RGBA, w x h (already padded by the host)

// the contours as the renderer uses them: traced, thinned (0.1 px), tiny loops dropped, smoothed, corners rebuilt (miter / bevel)
Loops prepareContours(const float* alpha, int w, int h, const Params2& p);
// the same from the layer's picture, in layer px; and loops mapped by H, still with the fill on their left (a mirrored layer
// turns them round). mapLoops is false when a point lies behind the camera: such a trace cannot be used
Loops prepareLayerContours(const LayerTrace& T, const Params2& p);
bool mapLoops(const Loops& L, const Mat3& H, Loops& out);
// the stroke alone (premultiplied, before compositing). brute: evaluate every primitive and edge at every pixel (tests)
Image strokeLayer(const RenderInput&, const Params2&, bool brute = false);
// stroke and source composited (design 4.11); out: straight RGBA, w x h
void render(const RenderInput&, const Params2&, float* outStraightRGBA);

} // namespace fd2

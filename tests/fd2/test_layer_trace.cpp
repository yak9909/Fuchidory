// Fuchidory2 - contours traced on the layer's own picture (before its transform) and mapped onto the drawing (LayerTrace):
// the shape, the start point and the direction belong to the layer, so moving, turning or scaling it does not change them.
#include "check.h"
#include "shapes.h"
#include "fd2_contour.h"
#include "fd2_render.h"
#include <algorithm>
#include <cstdio>

using namespace fd2;
using namespace fd2t;

namespace {
std::vector<float> rgbaL(const Img& a) { std::vector<float> s(a.size() * 4, 1.f); for (size_t i = 0; i < a.size(); i++) s[4 * i + 3] = a[i]; return s; }
// an L with a hole-free, unsymmetric outline and a disc beside it (two paths), in layer px
bool shapeIn(double x, double y) { return (x >= 40 && x < 60 && y >= 40 && y < 120) || (x >= 60 && x < 110 && y >= 100 && y < 120) || ((x - 95) * (x - 95) + (y - 60) * (y - 60) <= 18 * 18); }
LayerTrace traceOf(const Img& a, int w, int h) { LayerTrace T; T.alpha = a.data(); T.w = w; T.h = h; return T; }
Params2 trimmed() { Params2 p; p.size = 12; p.trim = true; p.trimEnd = 0.37; p.cap = Cap::Round; return p; }
}

TEST(layer_trace_identity_equals_the_input) {
  const int N = 160; const Img a = rasterize(N, N, shapeIn); const auto s = rgbaL(a); const Params2 p = trimmed();
  LayerTrace T = traceOf(a, N, N);
  const Image u = strokeLayer(RenderInput{ s.data(), N, N, Mat2() }, p), v = strokeLayer(RenderInput{ s.data(), N, N, Mat2(), &T }, p);
  double m = 0; for (size_t i = 0; i < u.px.size(); i++) m = std::max(m, (double)std::fabs(u.px[i] - v.px[i]));
  CHECK_NEAR(m, 0, 1e-6);
}

// a quarter turn and a mirror image map pixels onto pixels: the trimmed border must turn / mirror with the layer
TEST(layer_trace_follows_the_layer) {
  const int N = 160; const Img a = rasterize(N, N, shapeIn); const auto s = rgbaL(a);
  for (int k = 0; k < 6; k++) {
    Params2 p = trimmed(); p.join = (Join)(k / 2); if (k >= 2) p.cap = Cap::Butt;
    const Image ref = strokeLayer(RenderInput{ s.data(), N, N, Mat2() }, p);
    Img b(a.size()); auto at = [&](int x, int y, int& X, int& Y) { if (k % 2 == 0) { X = N - 1 - y; Y = x; } else { X = N - 1 - x; Y = y; } };
    for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) { int X, Y; at(x, y, X, Y); b[Y * N + X] = a[y * N + x]; }
    const auto sb = rgbaL(b); LayerTrace T = traceOf(a, N, N);
    if (k % 2 == 0) T.toBuf = { { 0, -1, (double)N, 1, 0, 0, 0, 0, 1 } }; else T.toBuf = { { -1, 0, (double)N, 0, 1, 0, 0, 0, 1 } };
    const Image im = strokeLayer(RenderInput{ sb.data(), N, N, Mat2(), &T }, p);
    double m = 0, sum = 0; for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) { int X, Y; at(x, y, X, Y); const double r = ref.px[4 * (y * N + x) + 3]; sum += r; m = std::max(m, std::fabs(r - im.px[4 * (Y * N + X) + 3])); }
    std::printf("  join %d %s: max difference %.5f\n", k / 2, k % 2 ? "mirrored" : "turned", m);
    CHECK(sum > 100); CHECK_NEAR(m, 0, k == 1 ? 0.02 : 1e-3);   // (round joins: Clipper's arc is a polygon, not symmetric in a mirror)
  }
}

// the same layer drawn finer (2 px per layer px) gives nearly the same border; the place of the cut stays
TEST(layer_trace_resolution) {
  const int N = 160; const Img a = rasterize(N, N, shapeIn); const auto s = rgbaL(a); const Params2 p = trimmed();
  const Img a2 = rasterize(2 * N, 2 * N, [](double x, double y) { return shapeIn(x / 2, y / 2); });
  LayerTrace T1 = traceOf(a, N, N), T2 = traceOf(a2, 2 * N, 2 * N); T2.px = 2;
  const Image u = strokeLayer(RenderInput{ s.data(), N, N, Mat2(), &T1 }, p), v = strokeLayer(RenderInput{ s.data(), N, N, Mat2(), &T2 }, p);
  double d = 0, sum = 0; for (size_t i = 3; i < u.px.size(); i += 4) { d += std::fabs(u.px[i] - v.px[i]); sum += u.px[i]; }
  std::printf("  difference %.1f of %.1f\n", d, sum);
  CHECK(d < 0.02 * sum);
}

// a layer partly outside the buffer: what is inside looks as in a buffer that holds all of it (the trimming still measures
// the whole contour)
TEST(layer_trace_partly_outside) {
  const int N = 160, C = 80; const Img a = rasterize(N, N, shapeIn); const auto s = rgbaL(a); const Params2 p = trimmed();
  const Image ref = strokeLayer(RenderInput{ s.data(), N, N, Mat2() }, p);
  std::vector<float> c((size_t)C * C * 4); for (int y = 0; y < C; y++) for (int x = 0; x < C; x++) for (int q = 0; q < 4; q++) c[4 * (y * C + x) + q] = s[4 * ((y + 50) * N + x + 50) + q];
  LayerTrace T = traceOf(a, N, N); T.toBuf = { { 1, 0, -50, 0, 1, -50, 0, 0, 1 } };
  const Image im = strokeLayer(RenderInput{ c.data(), C, C, Mat2(), &T }, p);
  double m = 0; for (int y = 0; y < C; y++) for (int x = 0; x < C; x++) m = std::max(m, (double)std::fabs(im.px[4 * (y * C + x) + 3] - ref.px[4 * ((y + 50) * N + x + 50) + 3]));
  CHECK_NEAR(m, 0, 2e-3);
}

// a perspective view (a 3D layer): the contour is the projected one; a point behind the camera refuses the mapping
TEST(layer_trace_perspective) {
  const Loops L = { { 0, 0, 10, 0, 10, 10, 0, 10 } }; Loops out;
  const Mat3 H{ { 1, 0, 5, 0, 1, 7, 0.1, 0, 1 } };
  CHECK(mapLoops(L, H, out)); CHECK_NEAR(out[0][2], 15.0 / 2, 1e-12); CHECK_NEAR(out[0][3], 7.0 / 2, 1e-12);
  CHECK(!mapLoops(L, Mat3{ { 1, 0, 5, 0, 1, 7, -0.2, 0, 1 } }, out));
}

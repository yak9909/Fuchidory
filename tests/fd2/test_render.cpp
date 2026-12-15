#include "check.h"
#include "shapes.h"
#include "fd2_render.h"
#include "fd2_contour.h"
#include <algorithm>
using namespace fd2;
using namespace fd2t;

static std::vector<float> rgbaOf(const Img& a) { std::vector<float> s(a.size() * 4); for (size_t i = 0; i < a.size(); i++) { s[4 * i] = 1; s[4 * i + 1] = 1; s[4 * i + 2] = 1; s[4 * i + 3] = a[i]; } return s; }
static Image layer(const Img& a, int w, int h, const Params2& p, bool brute = false) { const auto s = rgbaOf(a); return strokeLayer(RenderInput{ s.data(), w, h, Mat2() }, p, brute); }
static bool finite(const Image& im) { for (size_t i = 0; i < im.px.size(); i++) { const float v = im.px[i]; if (!std::isfinite(v) || v < 0 || v > 1 + 1e-6) { std::printf("  bad value %g at pixel %d channel %d\n", v, (int)(i / 4), (int)(i % 4)); return false; } } return true; }
static double maxAlphaDiff(const Image& a, const Image& b) { double m = 0; for (size_t i = 3; i < a.px.size(); i += 4) m = std::max(m, (double)std::fabs(a.px[i] - b.px[i])); return m; }

static std::vector<Img> shapesSet() { return { rect(200, 200, 50, 50, 150, 150), ring(200, 200, 100, 100, 70, 30), cshape(200, 200, 100, 100, 70, 35, 6) }; }

TEST(render_untrimmed_equals_band) {
  for (const Img& a : shapesSet()) for (Join j : { Join::Round, Join::Miter }) {
    Params2 p; p.size = 12; p.join = j; const Image im = layer(a, 200, 200, p); CHECK(finite(im));
    Params2 q = p; const BandGeom g = buildBand(prepareContours(a.data(), 200, 200, q), q); double worst = 0;
    for (int y = 0; y < 200; y++) for (int x = 0; x < 200; x++) worst = std::max(worst, std::fabs(im.px[4 * (y * 200 + x) + 3] - bandCoverage(g, x + 0.5, y + 0.5)));
    CHECK_NEAR(worst, 0, 1e-6);
    float mx = 0; for (size_t i = 3; i < im.px.size(); i += 4) mx = std::max(mx, im.px[i]); CHECK_NEAR(mx, 1, 1e-6);   // something is drawn
  }
}
TEST(render_trim_full_equals_band) {
  for (const Img& a : shapesSet()) { Params2 p; p.size = 12; const Image u = layer(a, 200, 200, p); p.trim = true; p.trimStart = 0; p.trimEnd = 1; CHECK_NEAR(maxAlphaDiff(u, layer(a, 200, 200, p)), 0, 1e-9); }
}
TEST(render_trim_999_differs_only_near_start) {
  const Img a = disc(200, 200, 100, 100, 60);
  for (Cap c : { Cap::Butt, Cap::Round }) {
    Params2 p; p.size = 12; p.cap = c; const Image u = layer(a, 200, 200, p);
    p.trim = true; p.trimEnd = 0.999; const Image t = layer(a, 200, 200, p); CHECK(finite(t));
    // the start point: the top of the centerline circle (radius 66)
    double far = 0;
    for (int y = 0; y < 200; y++) for (int x = 0; x < 200; x++) if (std::fabs(u.px[4 * (y * 200 + x) + 3] - t.px[4 * (y * 200 + x) + 3]) > 1e-6) far = std::max(far, std::hypot(x + 0.5 - 100, y + 0.5 - 34));
    CHECK(far <= 12 + 2);
    CHECK_NEAR(t.px[4 * (100 * 200 + 166) + 3], 1, 1e-9);   // (166, 100): on the centerline at the right, drawn
  }
}
// a round cap stays round down to the source: no flat sliver of the half-pixel tuck along the inner edge beside the cap
TEST(render_no_sliver_beside_cap) {
  const Img a = disc(200, 200, 100, 100, 60);
  Params2 p; p.size = 12; p.cap = Cap::Round; p.trim = true; p.trimEnd = 0.25; const Image t = layer(a, 200, 200, p);
  // the start cap's disc: centre ~(106, 34.3), radius 6. (101..103, 40) lies on the inner edge, inside [0, h] of s but outside the disc
  double m = 0; for (int x = 100; x <= 102; x++) m = std::max(m, (double)t.px[4 * (40 * 200 + x) + 3]);
  CHECK_NEAR(m, 0, 0.02);
}
// the residue (pixels of B the whole centerline's stroke misses, e.g. the corners of a C's gap) is not shown beyond a cap
TEST(render_no_speck_beyond_cap) {
  const Img a = cshape(260, 260, 130, 130, 80, 40, 6);
  Params2 p; p.size = 20; p.cap = Cap::Round; p.trim = true; p.trimEnd = 0.25; const Image t = layer(a, 260, 260, p);
  double m = 0; for (int y = 119; y <= 126; y++) for (int x = 169; x <= 172; x++) m = std::max(m, (double)t.px[4 * (y * 260 + x) + 3]);
  CHECK_NEAR(m, 0, 0.02);
}
// colour continuity inside the stroke: overlapping round-capped dashes along a gradient. The biggest colour step between two
// fully covered neighbours stays within a few times the typical step (a seam line would be many times bigger)
TEST(render_dash_overlap_colour_continuous) {
  const Img a = disc(260, 260, 130, 130, 70);
  Params2 p; p.size = 10; p.cap = Cap::Round; p.dash = true; p.dashLen = 20; p.gapLen = 8; p.fill = Fill::Along; p.repeat = 3;
  p.colorA = { 1, 0.85f, 0.1f, 1 }; p.colorB = { 0.1f, 0.4f, 1, 1 };
  const Image t = layer(a, 260, 260, p); std::vector<double> steps;
  auto rgb = [&](int x, int y, int c) { const float* q = &t.px[4 * (y * 260 + x)]; return (double)q[c] / q[3]; };
  for (int y = 1; y < 259; y++) for (int x = 1; x < 259; x++) for (int d = 0; d < 2; d++) {
    const int x2 = x + (d == 0), y2 = y + (d == 1);
    if (t.px[4 * (y * 260 + x) + 3] < 0.999f || t.px[4 * (y2 * 260 + x2) + 3] < 0.999f) continue;
    // the start point (130, 55): two different dashes meet there (the first and the last), a cut by design (spec 4.9)
    if (std::hypot(x + 0.5 - 130, y + 0.5 - 55) < 15) continue;
    double m = 0; for (int c = 0; c < 3; c++) m = std::max(m, std::fabs(rgb(x, y, c) - rgb(x2, y2, c))); steps.push_back(m);
    if (m > 0.05) std::printf("  step %.3f at (%d,%d)-(%d,%d)\n", m, x, y, x2, y2); }
  std::sort(steps.begin(), steps.end());
  const double med = steps[steps.size() / 2], mx = steps.back();
  std::printf("  colour steps: median %.4f max %.4f\n", med, mx);
  CHECK(mx <= 15 * med);   // a blurred repeat seam (20 % of a repeat) is itself 6-12x steeper than the gradient
}
// "whole" gradient base: a piece running past its path's start point keeps that path's colours (99.9 % vs 100 %: only the
// start points differ)
TEST(render_whole_gradient_past_start) {
  const Img a = unite(disc(300, 160, 80, 80, 45), disc(300, 160, 220, 80, 45));
  Params2 p; p.size = 10; p.fill = Fill::Along; p.gradWhole = true; p.trim = true; p.trimOffsetDeg = 180;
  p.trimEnd = 1; const Image u = layer(a, 300, 160, p);
  p.trimEnd = 0.999; const Image t = layer(a, 300, 160, p);
  int far = 0;
  for (int y = 0; y < 160; y++) for (int x = 0; x < 300; x++) {
    const float* q = &u.px[4 * (y * 300 + x)]; const float* r = &t.px[4 * (y * 300 + x)];
    if (q[3] < 0.999f || r[3] < 0.999f) continue;
    double m = 0; for (int c = 0; c < 3; c++) m = std::max(m, (double)std::fabs(q[c] - r[c]));
    // the start points: the tops of the centerline circles (radius 50): (80, 30) and (220, 30)
    if (m > 0.05 && std::min(std::hypot(x + 0.5 - 80, y + 0.5 - 30), std::hypot(x + 0.5 - 220, y + 0.5 - 30)) > 16) far++;
  }
  CHECK(far == 0);
  if (far) std::printf("  %d pixels away from the start points changed colour\n", far);
}
TEST(render_trim_zero_empty) {
  const Img a = disc(200, 200, 100, 100, 60);
  for (double s : { 0.0, 0.3 }) for (Cap c : { Cap::Butt, Cap::Round, Cap::Square }) {
    Params2 p; p.size = 12; p.cap = c; p.trim = true; p.trimStart = s; p.trimEnd = s; const Image t = layer(a, 200, 200, p);
    double m = 0; for (size_t i = 3; i < t.px.size(); i += 4) m = std::max(m, (double)t.px[i]); CHECK_NEAR(m, 0, 0);
  }
}
TEST(render_grid_matches_bruteforce) {
  for (const Img& a : shapesSet()) for (int mode = 0; mode < 3; mode++) {
    Params2 p; p.size = 12; p.fill = Fill::Along; p.repeat = 2;
    if (mode >= 1) { p.trim = true; p.trimStart = 0.1; p.trimEnd = 0.7; p.cap = Cap::Round; }
    if (mode == 2) { p.dash = true; p.dashLen = 15; p.gapLen = 7; p.join = Join::Miter; }
    const Image g = layer(a, 200, 200, p, false), b = layer(a, 200, 200, p, true);
    CHECK(g.px == b.px);
  }
}
// thin bars with an inside stroke wider than they are (no centerline: their colour comes from the nearest paths)
TEST(render_grid_matches_bruteforce_thin) {
  Img a = rect(200, 200, 30, 30, 170, 36);
  for (int i = 0; i < 5; i++) a = unite(a, rect(200, 200, 30 + 30 * i, 50, 34 + 30 * i, 180));
  a = unite(a, ring(200, 200, 100, 120, 40, 25));
  for (int mode = 0; mode < 3; mode++) {
    Params2 p; p.size = 20; p.position = Position::Inside; p.fill = Fill::Along; p.repeat = 2;
    if (mode >= 1) { p.dash = true; p.dashLen = 12; p.gapLen = 6; p.cap = Cap::Round; }
    if (mode == 2) { p.trim = true; p.trimEnd = 0.6; }
    const Image g = layer(a, 200, 200, p, false), b = layer(a, 200, 200, p, true);
    CHECK(finite(g)); CHECK(g.px == b.px);
  }
}
TEST(render_composite_modes) {
  const int w = 120, h = 120; const Img a = disc(w, h, 60, 60, 30);
  std::vector<float> src(w * h * 4); for (int i = 0; i < w * h; i++) { src[4 * i] = 1; src[4 * i + 1] = 0; src[4 * i + 2] = 0; src[4 * i + 3] = a[i] * 0.5f; }
  Params2 p; p.size = 10; p.threshold = 0.2; p.position = Position::Center; p.color = { 1, 1, 1, 1 };
  std::vector<float> out(w * h * 4);
  auto px = [&](int x, int y, int c) { return out[4 * (y * w + x) + c]; };
  p.composite = Composite::Behind; render(RenderInput{ src.data(), w, h, Mat2() }, p, out.data());
  CHECK_NEAR(px(60, 60, 0), 1, 1e-6); CHECK_NEAR(px(60, 60, 1), 0, 1e-6);       // the source's middle: red
  CHECK(px(60, 31, 1) > 0.4);                                                   // on the contour: the white stroke shows under the half-transparent red
  p.composite = Composite::Front; render(RenderInput{ src.data(), w, h, Mat2() }, p, out.data());
  CHECK_NEAR(px(60, 31, 1), 1, 1e-6);                                           // white on top
  CHECK_NEAR(px(60, 60, 1), 0, 1e-6);
  p.composite = Composite::Inside; render(RenderInput{ src.data(), w, h, Mat2() }, p, out.data());
  CHECK_NEAR(px(60, 26, 3), 0, 1e-6);                                           // outside the source: nothing
  CHECK_NEAR(px(5, 5, 0), 0, 0); CHECK_NEAR(px(5, 5, 3), 0, 0);                 // transparent stays 0 (straight output)
}

#include "check.h"
#include "shapes.h"
#include "fd2_render.h"
#include "fd2_contour.h"
#include <algorithm>
#include <cstdlib>
using namespace fd2;
using namespace fd2t;

static std::vector<float> rgbaOf(const Img& a) { std::vector<float> s(a.size() * 4); for (size_t i = 0; i < a.size(); i++) { s[4 * i] = 1; s[4 * i + 1] = 1; s[4 * i + 2] = 1; s[4 * i + 3] = a[i]; } return s; }
static Image layer(const Img& a, int w, int h, const Params2& p, bool brute = false) { const auto s = rgbaOf(a); return strokeLayer(RenderInput{ s.data(), w, h, Mat2() }, p, brute); }
static bool finite(const Image& im) { for (size_t i = 0; i < im.px.size(); i++) { const float v = im.px[i]; if (!std::isfinite(v) || v < 0 || v > 1 + 1e-6) { std::printf("  bad value %g at pixel %d channel %d\n", v, (int)(i / 4), (int)(i % 4)); return false; } } return true; }
static double maxAlphaDiff(const Image& a, const Image& b) { double m = 0; for (size_t i = 3; i < a.px.size(); i += 4) m = std::max(m, (double)std::fabs(a.px[i] - b.px[i])); return m; }

static std::vector<Img> shapesSet() { return { rect(200, 200, 50, 50, 150, 150), ring(200, 200, 100, 100, 70, 30), cshape(200, 200, 100, 100, 70, 35, 6) }; }

TEST(render_untrimmed_equals_band) {
  for (const Img& a : shapesSet()) for (Join j : { Join::Round, Join::Miter }) {
    Params2 p; p.size = 12; p.join = j; p.underlay = false;   // (the band alone: the underlay adds to it under the fringe)
    const Image im = layer(a, 200, 200, p); CHECK(finite(im));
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
    // the start point: the top of the contour (radius 60)
    double far = 0;
    for (int y = 0; y < 200; y++) for (int x = 0; x < 200; x++) if (std::fabs(u.px[4 * (y * 200 + x) + 3] - t.px[4 * (y * 200 + x) + 3]) > 0.03) far = std::max(far, std::hypot(x + 0.5 - 100, y + 0.5 - 40));
    if (far > 12 * 1.5 + 2) std::printf("  far %.1f\n", far);
    CHECK(far <= 12 * 1.5 + 2);
    CHECK_NEAR(t.px[4 * (100 * 200 + 166) + 3], 1, 1e-6);   // (166, 100): in the border at the right, drawn
  }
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
    // the start point (130, 60): two different dashes meet there (the first and the last), a cut by design (spec 4.9)
    if (std::hypot(x + 0.5 - 130, y + 0.5 - 60) < 25) continue;
    double m = 0; for (int c = 0; c < 3; c++) m = std::max(m, std::fabs(rgb(x, y, c) - rgb(x2, y2, c))); steps.push_back(m);
    if (m > 0.05) std::printf("  step %.3f at (%d,%d)-(%d,%d)\n", m, x, y, x2, y2); }
  std::sort(steps.begin(), steps.end());
  const double med = steps[steps.size() / 2], mx = steps.back();
  std::printf("  colour steps: median %.4f max %.4f\n", med, mx);
  CHECK(mx <= 18 * med);   // a blurred repeat seam (20 % of a repeat) is itself 6-12x steeper than the gradient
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
    // the start points: the tops of the contours (radius 45): (80, 35) and (220, 35)
    if (m > 0.05 && std::min(std::hypot(x + 0.5 - 80, y + 0.5 - 35), std::hypot(x + 0.5 - 220, y + 0.5 - 35)) > 16) far++;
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
// thin bars with an inside stroke wider than they are (their colour comes from the nearest paths)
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
// While only the trim end grows, nothing of a trimmed border may go away. While only the size grows, the cuts may slide a
// little - the trimming is measured on the border's centre line, whose length grows with the size, as with AE's Offset
// Paths -> Trim Paths - but never jump: a step loses far less than it gains (before 12/16 a centerline offset by half the
// size split and vanished here, and the step lost more than it gained). Outside, centre, inside; butt and round caps
TEST(render_growing_never_loses) {
  std::vector<Img> shapes = shapesSet(); shapes.push_back(unite(unite(disc(200, 200, 60, 100, 34), disc(200, 200, 140, 100, 34)), rect(200, 200, 60, 97, 140, 103)));
  auto lost = [](const Image& a, const Image& b) { double t = 0; for (size_t i = 3; i < a.px.size(); i += 4) t += std::max(0.f, a.px[i] - b.px[i]); return t; };
  for (size_t k = 0; k < shapes.size(); k++) for (Position pos : { Position::Outside, Position::Center, Position::Inside }) for (Cap cap : { Cap::Butt, Cap::Round }) {
    Params2 p; p.position = pos; p.cap = cap; p.trim = true; Image prev; double worstS = 0, worstT = 0, maxL = 0;
    // (inside: up to 16, below the C's half thickness. Wider, the reach of a wall crosses the whole shape and the cut there
    // slides by a few pixels a step - 170 px of area on the C at 29 - smoothly, as the centre line's share changes)
    const double szMax = pos == Position::Inside ? 16 : 50;
    p.trimEnd = 0.4; for (double sz = 2; sz <= szMax; sz += 1) { p.size = sz; const Image im = layer(shapes[k], 200, 200, p);
      // (lost beyond half the gain; + 50 px: a step that gains little still slides the cut a little; a jump loses hundreds.
      // The jumps themselves are caught by trim_centre_length_continuous: the centre line's length must change continuously
      // with the offset. FD2_TEST_VERBOSE=1 prints each case's largest loss)
      if (sz > 2) { const double l = lost(prev, im), g = lost(im, prev); worstS = std::max(worstS, l - 0.5 * g - 50); maxL = std::max(maxL, l); } prev = im; }
    if (std::getenv("FD2_TEST_VERBOSE")) std::printf("  shape %d position %d cap %d: size step lost max %.1f\n", (int)k, (int)pos, (int)cap, maxL);
    p.size = 16; for (int i = 0; i <= 50; i++) { p.trimEnd = i / 50.0; const Image im = layer(shapes[k], 200, 200, p); if (i) worstT = std::max(worstT, lost(prev, im)); prev = im; }
    // (round caps too: a piece shorter than its two caps is a dot that grows in place, nesting)
    const double tolS = 0, tolT = 1;
    if (worstS > tolS || worstT > tolT) std::printf("  shape %d position %d cap %d: size %.2f (lost - gained / 2 - 50) trim %.1f\n", (int)k, (int)pos, (int)cap, worstS, worstT);
    CHECK(worstS <= tolS); CHECK(worstT <= tolT);
  }
}
// A trimmed outside border stays on the side of the stretch it belongs to: a thin bar (8 px) trimmed along its top edge
// only gets no line under it, however wide the line (the user, 12/16: "the border spreads inward too and spills out as the
// size grows"). A point of the border belongs to its nearest point of the contour (Schmidt 2013 eq. 1; redraw's t / sdf;
// the research prototype stroke_proto.py), not to every stretch whose perpendicular passes through it
TEST(render_trim_no_spill_through_thin_parts) {
  const Img a = rect(200, 200, 20, 96, 180, 104);
  for (double sz : { 16.0, 30.0, 60.0 }) for (Cap cap : { Cap::Butt, Cap::Round }) {
    Params2 p; p.size = sz; p.cap = cap; p.trim = true; p.trimEnd = 0.15; const Image im = layer(a, 200, 200, p);
    double above = 0, below = 0;
    for (int y = 0; y < 200; y++) for (int x = 0; x < 200; x++) { const double v = im.px[4 * ((size_t)y * 200 + x) + 3]; if (y < 96) above += v; if (y >= 104) below += v; }
    if (below > 0.5) std::printf("  size %.0f cap %d: %.1f under the bar (%.1f above)\n", sz, (int)cap, below, above);
    CHECK(above > 100); CHECK(below <= 0.5);
  }
}
// A trimmed piece's line reaches no farther from the fill than the border's far edge, also where another part's border
// (hidden by the trimming) lies there: the line is what the pen sweeps along each visible piece (Skia, Lottie, AE: trim,
// then stroke), each with its own width. Before 12/16 10 h the far side was left to B, the union of every part's border,
// and a piece spilled up to its search reach next to a hidden neighbour (cracks between the AE test's ご and は).
// Two bars; the right one is hidden (trimmed individually, left first); the left one's line must stay within Df + 0.5 of it
// (round: the distance; miter: the square corners' box)
TEST(render_trim_piece_stops_at_its_far_edge) {
  for (Position pos : { Position::Outside, Position::Center }) for (Join j : { Join::Round, Join::Miter }) for (Cap cap : { Cap::Butt, Cap::Round }) {
    Params2 p; p.size = 16; p.position = pos; p.join = j; p.cap = cap; p.trim = true; p.multi = MultiMode::Individual; p.order = Order::Left; p.trimEnd = 0.4;
    const double Df = edgesOf(p).Df, ax0 = 30, ax1 = 90, y0 = 60, y1 = 140, bx0 = ax1 + Df + 4;
    const Img a = unite(rect(240, 200, (int)ax0, (int)y0, (int)ax1, (int)y1), rect(240, 200, (int)bx0, (int)y0, 220, (int)y1));
    const Image im = layer(a, 240, 200, p); CHECK(finite(im));
    int n = 0; double shown = 0;
    for (int y = 0; y < 200; y++) for (int x = 0; x < 240; x++) {
      const double v = im.px[4 * ((size_t)y * 240 + x) + 3]; shown += v;
      const double dx = std::max({ ax0 - (x + 0.5), 0.0, x + 0.5 - ax1 }), dy = std::max({ y0 - (y + 0.5), 0.0, y + 0.5 - y1 });
      const double d = j == Join::Round ? std::hypot(dx, dy) : std::max(dx, dy);
      if (d > Df + 0.55 && v > 0.05) { if (n < 3) std::printf("  pos %d join %d cap %d: %.2f at (%d,%d), %.2f from the bar\n", (int)pos, (int)j, (int)cap, v, x, y, d); n++; }
    }
    if (n) std::printf("  pos %d join %d cap %d: %d pixels past the far edge\n", (int)pos, (int)j, (int)cap, n);
    CHECK(shown > 100); CHECK(n == 0);
  }
}
// just below 100 % the whole border is drawn but for the cut at the start point: no hairline anywhere else
TEST(render_no_hairlines) {
  for (const Img& a : shapesSet()) for (Position pos : { Position::Outside, Position::Center, Position::Inside }) for (Join j : { Join::Round, Join::Miter }) {
    Params2 p; p.size = 24; p.position = pos; p.join = j; const Image u = layer(a, 200, 200, p); p.trim = true; p.trimEnd = 0.9999; const Image t = layer(a, 200, 200, p);
    int n = 0; for (size_t i = 3; i < u.px.size(); i += 4) if (u.px[i] - t.px[i] > 0.05) n++;
    if (n > 60) std::printf("  position %d join %d: %d pixels\n", (int)pos, (int)j, n);
    CHECK(n <= 60);   // the cuts: up to 2 contours x 24 px
  }
}
TEST(render_composite_modes) {
  const int w = 120, h = 120; const Img a = disc(w, h, 60, 60, 30);
  std::vector<float> src(w * h * 4); for (int i = 0; i < w * h; i++) { src[4 * i] = 1; src[4 * i + 1] = 0; src[4 * i + 2] = 0; src[4 * i + 3] = a[i] * 0.5f; }
  Params2 p; p.size = 10; p.threshold = 0.2; p.position = Position::Center; p.color = { 1, 1, 1, 1 };
  std::vector<float> out(w * h * 4);
  auto px = [&](int x, int y, int c) { return out[4 * (y * w + x) + c]; };
  p.composite = Composite::Behind; p.underlay = false; render(RenderInput{ src.data(), w, h, Mat2() }, p, out.data());
  CHECK_NEAR(px(60, 60, 0), 1, 1e-6); CHECK_NEAR(px(60, 60, 1), 0, 1e-6);       // the source's middle: red
  CHECK(px(60, 31, 1) > 0.4);                                                   // on the contour: the white stroke shows under the half-transparent red
  p.underlay = true; render(RenderInput{ src.data(), w, h, Mat2() }, p, out.data());
  // with the underlay the border lies under the whole half-transparent source (alpha alone cannot tell a fringe from a
  // translucent inside; the user accepted that, 12/21): red over white, opaque
  CHECK_NEAR(px(60, 60, 0), 1, 1e-6); CHECK_NEAR(px(60, 60, 1), 0.5, 1e-6); CHECK_NEAR(px(60, 60, 3), 1, 1e-6);
  p.composite = Composite::Front; render(RenderInput{ src.data(), w, h, Mat2() }, p, out.data());
  CHECK_NEAR(px(60, 31, 1), 1, 1e-6);                                           // white on top
  CHECK_NEAR(px(60, 60, 1), 0, 1e-6);
  p.composite = Composite::Inside; render(RenderInput{ src.data(), w, h, Mat2() }, p, out.data());
  CHECK_NEAR(px(60, 26, 3), 0, 1e-6);                                           // outside the source: nothing
  CHECK_NEAR(px(5, 5, 0), 0, 0); CHECK_NEAR(px(5, 5, 3), 0, 0);                 // transparent stays 0 (straight output)
}

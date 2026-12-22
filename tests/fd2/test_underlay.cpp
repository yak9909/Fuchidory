// Fuchidory2 - the underlay (Params2::underlay): behind, the border lies under every pixel the source covers at all, so
// the fill's anti-aliased fringe never lets the background through.
#include "check.h"
#include "shapes.h"
#include "fd2_render.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>

using namespace fd2;
using namespace fd2t;

namespace {
std::vector<float> rgbaOfU(const Img& a) { std::vector<float> s(a.size() * 4); for (size_t i = 0; i < a.size(); i++) { s[4 * i] = 1; s[4 * i + 1] = 1; s[4 * i + 2] = 1; s[4 * i + 3] = a[i]; } return s; }
std::vector<float> renderU(const Img& a, int w, int h, const Params2& p) { const auto s = rgbaOfU(a); std::vector<float> o((size_t)w * h * 4); render(RenderInput{ s.data(), w, h, Mat2() }, p, o.data()); return o; }
// a curved, notched shape: the ring with a slot and a disc touching it (crevices where the fringe is widest)
Img shapeU() { return unite(cshape(200, 200, 100, 100, 70, 35, 6), disc(200, 200, 160, 40, 18)); }
}

TEST(underlay_fills_the_fringe) {
  const Img a = shapeU(); Params2 p; p.size = 16; p.underlay = false;
  const auto off = renderU(a, 200, 200, p); p.underlay = true; const auto on = renderU(a, 200, 200, p);
  int below = 0, belowOff = 0, outsideChanged = 0;
  for (size_t i = 0; i < a.size(); i++) {
    if (a[i] > 0 && a[i] < 1) { if (on[4 * i + 3] < 1 - 1e-5) below++; if (off[4 * i + 3] < 1 - 1e-5) belowOff++; }
    if (a[i] == 0) for (int c = 0; c < 4; c++) if (std::fabs(on[4 * i + c] - off[4 * i + c]) > 1e-6) { outsideChanged++; break; }
  }
  std::printf("  fringe below 1: without %d, with %d; pixels outside the source changed %d\n", belowOff, below, outsideChanged);
  CHECK(belowOff > 0);   // (the case is one that shows the seam)
  CHECK(below == 0);
  CHECK(outsideChanged == 0);
}

TEST(underlay_keeps_the_source_opacity) {
  const Img a = shapeU(); Params2 p; p.size = 16; p.underlay = false; p.sourceOpacity = 0.5;
  const auto off = renderU(a, 200, 200, p); p.underlay = true; const auto on = renderU(a, 200, 200, p);
  int bad = 0, interior = 0;
  for (size_t i = 0; i < a.size(); i++) {
    if (a[i] > 0 && a[i] < 1 && on[4 * i + 3] < 1 - a[i] * 0.5 - 1e-5) bad++;
    if (a[i] >= 1) for (int c = 0; c < 4; c++) if (std::fabs(on[4 * i + c] - off[4 * i + c]) > 1e-6) { interior++; break; }
  }
  CHECK(bad == 0);
  CHECK(interior == 0);   // where the source covers the whole pixel only the background shows through its opacity
}

TEST(underlay_only_behind_and_touching) {
  const Img a = shapeU();
  for (int k = 0; k < 3; k++) {
    Params2 p; p.size = 16; p.underlay = false;
    if (k == 0) p.distance = 3;                    // a gap between the fill and the border is meant
    if (k == 1) p.composite = Composite::Front;
    if (k == 2) p.composite = Composite::Inside;
    const auto off = renderU(a, 200, 200, p); p.underlay = true; const auto on = renderU(a, 200, 200, p);
    double m = 0; for (size_t i = 0; i < on.size(); i++) m = std::max(m, (double)std::fabs(on[i] - off[i]));
    CHECK_NEAR(m, 0, 0);
  }
}

TEST(underlay_follows_trimming) {
  // trimmed: where the border is not drawn the fringe stays as it was (no border colour creeps along the fill's edge)
  const Img a = disc(200, 200, 100, 100, 60); Params2 p; p.size = 16; p.underlay = false; p.trim = true; p.trimEnd = 0.25;
  const auto off = renderU(a, 200, 200, p); p.underlay = true; const auto on = renderU(a, 200, 200, p);
  Params2 r; r.size = 0; const auto none = renderU(a, 200, 200, r);   // the source alone
  int crept = 0, filled = 0, behind = 0;
  for (int y = 0; y < 200; y++) for (int x = 0; x < 200; x++) {
    const size_t i = (size_t)y * 200 + x; if (!(a[i] > 0 && a[i] < 1)) continue;
    // the border's state 3 px around, from the render without the underlay: all drawn / none drawn
    bool allDrawn = true, noneDrawn = true;
    for (int dy = -3; dy <= 3; dy++) for (int dx = -3; dx <= 3; dx++) { const int xx = x + dx, yy = y + dy; if (xx < 0 || yy < 0 || xx >= 200 || yy >= 200) continue;
      const size_t j = (size_t)yy * 200 + xx; if (a[j] != 0) continue; if (off[4 * j + 3] < 1 - 1e-6) allDrawn = false; if (off[4 * j + 3] > 1e-6) noneDrawn = false; }
    if (noneDrawn && std::fabs(on[4 * i + 3] - none[4 * i + 3]) > 1e-6) crept++;
    if (allDrawn) { behind++; if (on[4 * i + 3] < 1 - 1e-5) filled++; }
  }
  std::printf("  trimmed: fringe px behind a drawn border %d, of them below 1: %d; underlay where no border is drawn %d\n", behind, filled, crept);
  CHECK(behind > 0);
  CHECK(filled == 0);
  CHECK(crept == 0);
}

TEST(underlay_full_in_a_notch_far_from_a_cut) {
  // an 8's waist: trimming ends far away along the path, so nothing of the cut may reach the notch. The medial measure's line
  // has edges that shrink to almost nothing there; their v per pixel (100 and more) once spread the cut's edge over 20 px of
  // the line (AE's text turned by 19.5 deg, 12/22: 0.967 at the worst fringe pixel)
  int bad = 0, seen = 0; double worst = 1;
  for (int k = 0; k < 40; k++) {
    const double t = k * 0.157, cx = 100 + 0.37 * (k % 7), cy = 100 + 0.21 * (k % 5), ux = std::cos(t), uy = std::sin(t);
    const Img a = unite(disc(200, 200, cx - 20 * ux, cy - 20 * uy, 22), disc(200, 200, cx + 22 * ux, cy + 22 * uy, 25));
    for (double e : { 0.2, 0.37, 0.55, 0.8 }) {
      Params2 p; p.size = 16; const auto full = renderU(a, 200, 200, p);
      p.trim = true; p.trimEnd = e; const auto on = renderU(a, 200, 200, p);
      for (int y = 60; y < 140; y++) for (int x = 60; x < 140; x++) {
        const size_t i = (size_t)y * 200 + x; if (!(a[i] > 0 && a[i] < 1)) continue;
        bool same = true;   // (untouched by the trimming 6 px around, the source's own pixels aside)
        for (int dy = -6; dy <= 6 && same; dy++) for (int dx = -6; dx <= 6; dx++) { const size_t j = (size_t)(y + dy) * 200 + x + dx;
          if (a[j] == 0 && std::fabs(on[4 * j + 3] - full[4 * j + 3]) > 1e-6) { same = false; break; } }
        if (!same) continue;
        seen++; if (on[4 * i + 3] < 1 - 1e-5) { bad++; worst = std::min(worst, (double)on[4 * i + 3]); }
      }
    }
  }
  std::printf("  fringe px far from a cut %d, of them below 1: %d (worst %.4f)\n", seen, bad, worst);
  CHECK(seen > 0); CHECK(bad == 0);
}

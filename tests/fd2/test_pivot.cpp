// Round joins: at a corner closing to the border's far edge the pen's line turns about the point where the two sides' far edges
// meet, as it turns about the contour's vertex at a corner opening to it (12/23, the user).
#include "check.h"
#include "shapes.h"
#include "fd2_render.h"
#include <algorithm>
#include <cmath>
using namespace fd2;
using namespace fd2t;

static Image border(const Img& a, const Params2& p) { std::vector<float> s(a.size() * 4, 1.f); for (size_t i = 0; i < a.size(); i++) s[4 * i + 3] = a[i]; return strokeLayer(RenderInput{ s.data(), 200, 200, Mat2() }, p, false); }
// an L: the inner corner at (90, 110), the border outside it to the right of x = 90 and above y = 110
static Img ell() { return unite(rect(200, 200, 40, 30, 90, 170), rect(200, 200, 40, 110, 170, 170)); }
static Params2 trimmed(Cap cap) { Params2 p; p.size = 30; p.join = Join::Round; p.cap = cap; p.trim = true; p.underlay = false; return p; }

// A butt cut in the corner: every pixel of the square between the corner and (120, 80) is on one side of a line through (120, 80)
TEST(pivot_butt_cut_is_a_line_through_the_far_corner) {
  const Img a = ell(); int seen = 0;
  for (int i = 1; i < 100; i++) { Params2 p = trimmed(Cap::Butt); p.trimEnd = i / 100.0; const Image im = border(a, p);
    int on = 0, off = 0; double loOn = 1e9, hiOn = -1e9, loOff = 1e9, hiOff = -1e9;
    for (int y = 81; y < 109; y++) for (int x = 91; x < 119; x++) { const double ang = std::atan2(y + 0.5 - 80, 120 - x - 0.5), v = im.px[4 * (y * 200 + x) + 3];   // 0: towards the vertical side
      if (std::hypot(x - 119.5, y - 79.5) < 6) continue;
      if (v > 0.99) { on++; loOn = std::min(loOn, ang); hiOn = std::max(hiOn, ang); } else if (v < 0.01) { off++; loOff = std::min(loOff, ang); hiOff = std::max(hiOff, ang); } }
    if (on < 20 || off < 20) continue; seen++;
    CHECK(hiOn <= loOff + 1e-9 || hiOff <= loOn + 1e-9); }
  CHECK(seen >= 5);
}
// Growing: nothing of the border goes away, with a round cap neither, for each position
TEST(pivot_growing_loses_nothing) {
  const Img a = ell();
  for (Position pos : { Position::Outside, Position::Center, Position::Inside }) for (Cap cap : { Cap::Butt, Cap::Round }) { Image prev; double worst = 0;
    for (int i = 0; i <= 60; i++) { Params2 p = trimmed(cap); p.position = pos; p.trimEnd = i / 60.0; const Image im = border(a, p);
      if (i) { double t = 0; for (size_t k = 3; k < im.px.size(); k += 4) t += std::max(0.f, prev.px[k] - im.px[k]); worst = std::max(worst, t); } prev = im; }
    CHECK(worst <= 1); }
}
// A round cap in the corner: one disc, so along each row of the corner's square the border is one stretch, never two (a
// cap bent by the corner showed a notch there)
TEST(pivot_round_cap_has_no_notch) {
  const Img a = ell(); int seen = 0;
  for (int i = 1; i < 100; i++) { Params2 r = trimmed(Cap::Round); r.trimEnd = i / 100.0; const Image im = border(a, r);
    int on = 0, off = 0; bool holes = false;
    for (int y = 81; y < 109; y++) { int parts = 0; bool was = false; for (int x = 91; x < 119; x++) { const float v = im.px[4 * (y * 200 + x) + 3]; const bool now = v > 0.5; if (now) on++; else off++; if (now && !was) parts++; was = now; } if (parts > 1) holes = true; }
    if (on < 20 || off < 20) continue; seen++; CHECK(!holes); }
  CHECK(seen >= 5);
}

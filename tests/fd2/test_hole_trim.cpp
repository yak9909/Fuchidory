// Fuchidory2 - trimming inside a part the border fills (a hole smaller than the border). The target (12/21, the user):
// the trimming sweeps such a part like a fan, with no specks. Fails with the present measure: the border's centre line
// closes up inside the hole and the cuts scatter into single pixels.
#include "check.h"
#include "shapes.h"
#include "fd2_render.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>

using namespace fd2;
using namespace fd2t;

TEST(trim_small_hole_sweeps_without_noise) {
  const Img a = ring(160, 160, 80, 80, 50, 10);
  std::vector<float> s(a.size() * 4); for (size_t i = 0; i < a.size(); i++) { s[4 * i] = s[4 * i + 1] = s[4 * i + 2] = 1; s[4 * i + 3] = a[i]; }
  auto isolated = [&](const Image& im) { int n = 0;
    for (int y = 1; y < 159; y++) for (int x = 1; x < 159; x++) { if ((x + 0.5 - 80) * (x + 0.5 - 80) + (y + 0.5 - 80) * (y + 0.5 - 80) > 9.5 * 9.5) continue;   // (the hole)
      // a speck: brighter or darker than all eight neighbours by more than 0.3 (an anti-aliased edge lies between them)
      const float c = im.px[4 * (y * 160 + x) + 3]; float lo = 2, hi = -1;
      for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) if (dx || dy) { const float v = im.px[4 * ((y + dy) * 160 + x + dx) + 3]; lo = std::min(lo, v); hi = std::max(hi, v); }
      if (c > hi + 0.3f || c < lo - 0.3f) { n++; if (std::getenv("FD2_TEST_VERBOSE")) std::printf("  speck (%d,%d) %.3f\n", x, y, c); } }
    return n; };
  Params2 p; p.size = 30; p.dash = true; p.dashLen = 20; p.gapLen = 10; p.underlay = false;
  CHECK(isolated(strokeLayer(RenderInput{ s.data(), 160, 160, Mat2() }, p)) == 0);
  p.dash = false; p.trim = true; std::vector<float> prev; double lost = 0;
  for (int k = 0; k <= 50; k++) { p.trimEnd = k / 50.0; const Image im = strokeLayer(RenderInput{ s.data(), 160, 160, Mat2() }, p);
    CHECK(isolated(im) == 0);
    if (!prev.empty()) for (size_t i = 3; i < im.px.size(); i += 4) lost += std::max(0.0f, prev[i] - im.px[i]);
    prev = im.px; }
  CHECK_NEAR(lost, 0, 1e-4);
}

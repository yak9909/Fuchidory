// Fuchidory2 - the edge of a trim cut is anti-aliased everywhere, also where the border fills the space between two sides of
// the contour (12/23: the cut ran as a staircase of full and empty pixels there, with grey specks beside it)
#include "check.h"
#include "shapes.h"
#include "fd2_render.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace fd2;
using namespace fd2t;

namespace {
Img star(int w, double c, double R, double r) {
  Img a((size_t)w * w, 0.f); double P[11][2]; const double PI = 3.14159265358979323846;
  for (int i = 0; i <= 10; i++) { const double q = i % 2 ? r : R, t = -PI / 2 + i * PI / 5; P[i][0] = c + q * std::cos(t); P[i][1] = c + q * std::sin(t); }
  for (int y = 0; y < w; y++) for (int x = 0; x < w; x++) { int n = 0;
    for (int v = 0; v < 16; v++) { const double sx = x + (v % 4 + 0.5) / 4, sy = y + (v / 4 + 0.5) / 4; bool in = false;
      for (int i = 0; i < 10; i++) if ((P[i][1] > sy) != (P[i + 1][1] > sy) && sx < P[i][0] + (P[i + 1][0] - P[i][0]) * (sy - P[i][1]) / (P[i + 1][1] - P[i][1])) in = !in;
      n += in; }
    a[(size_t)y * w + x] = n / 16.f; }
  return a;
}
Image layer(const Img& a, int w, const Params2& p) {
  std::vector<float> s(a.size() * 4); for (size_t i = 0; i < a.size(); i++) { s[4 * i] = s[4 * i + 1] = s[4 * i + 2] = 1; s[4 * i + 3] = a[i]; }
  return strokeLayer(RenderInput{ s.data(), w, w, Mat2() }, p);
}
} // namespace

// the cut between two valleys of a fat star slants across the pixels: grey ones all along it
TEST(cut_edge_smooth_where_two_sides_meet) {
  const Img a = star(220, 110, 80, 48); Params2 p; p.size = 40; p.trim = true; p.trimEnd = 0.45; p.underlay = false;
  const Image im = layer(a, 220, p); auto at = [&](int x, int y) { return im.px[4 * ((size_t)y * 220 + x) + 3]; };
  int rows = 0, hard = 0;
  for (int y = 180; y < 200; y++) { for (int x = 110; x < 150; x++) if (at(x, y) <= 0.02f && at(x + 1, y) > 0.02f) { rows++; if (at(x + 1, y) > 0.98f) hard++; break; } }
  if (hard > 4) std::printf("  %d of %d rows with a hard step\n", hard, rows);
  CHECK(rows == 20); CHECK(hard <= 4);
}
// inside what is drawn no pixel is darker than the eight around it
TEST(cut_edge_no_specks_beside_it) {
  const Img a = star(220, 110, 80, 48); Params2 p; p.size = 40; p.trim = true; p.underlay = false; int specks = 0;
  for (int k = 1; k < 10; k++) { p.trimEnd = k / 10.0 + 0.05; const Image im = layer(a, 220, p);
    for (int y = 1; y < 219; y++) for (int x = 1; x < 219; x++) { bool full = true; for (int v = -1; v <= 1; v++) for (int u = -1; u <= 1; u++) if ((u || v) && im.px[4 * ((size_t)(y + v) * 220 + x + u) + 3] < 1) full = false;
      if (full && im.px[4 * ((size_t)y * 220 + x) + 3] < 0.98f) specks++; } }
  if (specks) std::printf("  %d specks\n", specks);
  CHECK(specks == 0);
}

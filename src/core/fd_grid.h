// Fuchidory - uniform grid over line segments for exact nearest-segment queries (the same answer as testing every segment:
// the smallest squared distance, ties to the lowest segment index). Cells hold every segment whose bounding box overlaps them;
// a query visits rings of cells around the point and stops once the disc of the best distance lies inside the visited block.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

namespace fd {

struct SegGrid {
  double x0 = 0, y0 = 0, cell = 1; int nx = 1, ny = 1;
  std::vector<int> start, items; // CSR: cell c holds items[start[c] .. start[c + 1])

  // seg(i, ax, ay, bx, by) gives the endpoints of segment i (0 <= i < n)
  template <class SegFn> void build(int n, const SegFn& seg, double cellSize) {
    double minx = 1e300, miny = 1e300, maxx = -1e300, maxy = -1e300;
    for (int i = 0; i < n; i++) { double ax, ay, bx, by; seg(i, ax, ay, bx, by); minx = std::min({ minx, ax, bx }); maxx = std::max({ maxx, ax, bx }); miny = std::min({ miny, ay, by }); maxy = std::max({ maxy, ay, by }); }
    if (n == 0) { minx = miny = 0; maxx = maxy = 1; }
    cell = std::max(1e-3, cellSize); x0 = minx; y0 = miny;
    nx = std::max(1, std::min(4096, (int)std::ceil((maxx - minx) / cell) + 1)); ny = std::max(1, std::min(4096, (int)std::ceil((maxy - miny) / cell) + 1));
    cell = std::max(cell, std::max((maxx - minx) / std::max(1, nx - 1), (maxy - miny) / std::max(1, ny - 1))); // keep the cap honest
    std::vector<int> cnt((size_t)nx * ny + 1, 0);
    auto range = [&](int i, int& cx0, int& cy0, int& cx1, int& cy1) { double ax, ay, bx, by; seg(i, ax, ay, bx, by);
      cx0 = clampi((int)std::floor((std::min(ax, bx) - x0) / cell), 0, nx - 1); cx1 = clampi((int)std::floor((std::max(ax, bx) - x0) / cell), 0, nx - 1);
      cy0 = clampi((int)std::floor((std::min(ay, by) - y0) / cell), 0, ny - 1); cy1 = clampi((int)std::floor((std::max(ay, by) - y0) / cell), 0, ny - 1); };
    for (int i = 0; i < n; i++) { int a, b, c, d; range(i, a, b, c, d); for (int y = b; y <= d; y++) for (int x = a; x <= c; x++) cnt[(size_t)y * nx + x + 1]++; }
    for (size_t c = 1; c < cnt.size(); c++) cnt[c] += cnt[c - 1];
    start = cnt; items.assign(cnt.back(), 0); std::vector<int> fill(cnt.begin(), cnt.end() - 1);
    for (int i = 0; i < n; i++) { int a, b, c, d; range(i, a, b, c, d); for (int y = b; y <= d; y++) for (int x = a; x <= c; x++) items[fill[(size_t)y * nx + x]++] = i; }
  }
  static int clampi(int v, int a, int b) { return v < a ? a : v > b ? b : v; }

  // visit(i) tests segment i and returns nothing; best2() gives the current best squared distance.
  // Segments may be visited more than once (they sit in several cells); visit must keep the lowest index on ties.
  template <class Visit, class Best> void query(double qx, double qy, const Visit& visit, const Best& best2) const {
    const int cx = clampi((int)std::floor((qx - x0) / cell), 0, nx - 1), cy = clampi((int)std::floor((qy - y0) / cell), 0, ny - 1);
    for (int r = 0; ; r++) {
      const int xa = cx - r, xb = cx + r, ya = cy - r, yb = cy + r;
      for (int y = ya; y <= yb; y++) { if (y < 0 || y >= ny) continue;
        const bool edgeRow = y == ya || y == yb;
        for (int x = xa; x <= xb; x += edgeRow ? 1 : (xb - xa > 0 ? xb - xa : 1)) { if (x < 0 || x >= nx) { if (!edgeRow && xb == xa) break; continue; }
          const size_t c = (size_t)y * nx + x; for (int k = start[c]; k < start[c + 1]; k++) visit(items[k]); } }
      const bool all = xa <= 0 && ya <= 0 && xb >= nx - 1 && yb >= ny - 1; if (all) return;
      // the visited block [xa, xb+1) x [ya, yb+1) in cells (clipped to the grid only where the grid ends: nothing lies beyond)
      const double bx0 = xa <= 0 ? -1e300 : x0 + xa * cell, bx1 = xb >= nx - 1 ? 1e300 : x0 + (xb + 1) * cell;
      const double by0 = ya <= 0 ? -1e300 : y0 + ya * cell, by1 = yb >= ny - 1 ? 1e300 : y0 + (yb + 1) * cell;
      const double m = std::min({ qx - bx0, bx1 - qx, qy - by0, by1 - qy });
      if (m > 0 && best2() < m * m) return; // strictly inside: anything outside the block is farther (equal distances are still visited)
    }
  }
};

} // namespace fd

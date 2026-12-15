// Fuchidory2 - lookup structures that only skip items that cannot matter (the results equal a full scan):
// BoxGrid: items by bounding box (a point gets every item whose box, grown by `expand`, contains it).
// RowEdges: the polygon edges that cross each pixel row, for non-zero winding per id with windingAt's exact arithmetic.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

namespace fd2 {

struct BoxGrid {
  double cell = 16; int nx = 0, ny = 0; std::vector<std::vector<int>> cells; std::vector<int> all; bool brute = false;
  // boxes: x0, y0, x1, y1 per item; the grid covers [0, w] x [0, h]
  void build(const std::vector<double>& boxes, double expand, int w, int h, double cellSize, bool bruteAll) {
    brute = bruteAll; const int n = (int)(boxes.size() / 4);
    if (brute) { all.resize(n); for (int i = 0; i < n; i++) all[i] = i; return; }
    cell = cellSize; nx = std::max(1, (int)std::ceil(w / cell)); ny = std::max(1, (int)std::ceil(h / cell)); cells.assign((size_t)nx * ny, {});
    for (int i = 0; i < n; i++) {
      const int cx0 = std::max(0, (int)std::floor((boxes[4 * i] - expand) / cell)), cy0 = std::max(0, (int)std::floor((boxes[4 * i + 1] - expand) / cell));
      const int cx1 = std::min(nx - 1, (int)std::floor((boxes[4 * i + 2] + expand) / cell)), cy1 = std::min(ny - 1, (int)std::floor((boxes[4 * i + 3] + expand) / cell));
      for (int cy = cy0; cy <= cy1; cy++) for (int cx = cx0; cx <= cx1; cx++) cells[(size_t)cy * nx + cx].push_back(i);
    }
  }
  const std::vector<int>& at(double x, double y) const {
    if (brute) return all;
    static const std::vector<int> none;
    const int cx = (int)std::floor(x / cell), cy = (int)std::floor(y / cell);
    if (cx < 0 || cy < 0 || cx >= nx || cy >= ny) return none;
    return cells[(size_t)cy * nx + cx];
  }
};

struct Edge { double ax, ay, bx, by; int id; };
struct RowEdges {
  std::vector<Edge> edges; std::vector<std::vector<int>> rows; std::vector<int> all; bool brute = false;
  void add(const std::vector<double>& loop, int id) { const size_t n = loop.size() / 2; for (size_t i = 0; i < n; i++) { const size_t j = (i + 1) % n; edges.push_back({ loop[2 * i], loop[2 * i + 1], loop[2 * j], loop[2 * j + 1], id }); } }
  void build(int h, bool bruteAll) {
    brute = bruteAll;
    if (brute) { all.resize(edges.size()); for (size_t i = 0; i < edges.size(); i++) all[i] = (int)i; return; }
    rows.assign(h, {});
    for (size_t i = 0; i < edges.size(); i++) { const Edge& e = edges[i];
      const double lo = std::min(e.ay, e.by), hi = std::max(e.ay, e.by);
      // rows whose centre y + 0.5 satisfies lo <= y < hi could count this edge
      const int r0 = std::max(0, (int)std::floor(lo - 0.5) - 1), r1 = std::min(h - 1, (int)std::ceil(hi - 0.5) + 1);
      for (int r = r0; r <= r1; r++) rows[r].push_back((int)i); }
  }
  // adds each id's winding number at (x, y) (y = row + 0.5) into w
  void winding(int row, double x, double y, int* w) const {
    const std::vector<int>& L = brute ? all : rows[row];
    for (int i : L) { const Edge& e = edges[i];
      if (e.ay <= y) { if (e.by > y && (e.bx - e.ax) * (y - e.ay) - (x - e.ax) * (e.by - e.ay) > 0) w[e.id]++; }
      else if (e.by <= y && (e.bx - e.ax) * (y - e.ay) - (x - e.ax) * (e.by - e.ay) < 0) w[e.id]--; }
  }
};

} // namespace fd2

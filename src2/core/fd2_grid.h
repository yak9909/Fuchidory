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
  // A left-to-right sweep over one row: the edges crossing it sorted by where they cross. An edge counts for x below its crossing
  // (windingAt's test, solved for x); within a hair of the crossing windingAt's own arithmetic decides, so the result is the same.
  struct Sweep {
    struct X { double xc; int dir, id, idx; };
    std::vector<X> xs; std::vector<int> base; size_t p0 = 0, p1 = 0; double y = 0;
    void start(const RowEdges& R, int row, double yy, int nIds) {
      y = yy; xs.clear(); base.assign(nIds, 0); p0 = p1 = 0;
      const std::vector<int>& L = R.brute ? R.all : R.rows[row];
      for (int i : L) { const Edge& e = R.edges[i]; int dir;
        if (e.ay <= y && e.by > y) dir = 1; else if (e.by <= y && e.ay > y) dir = -1; else continue;
        xs.push_back({ e.ax + (e.bx - e.ax) * (y - e.ay) / (e.by - e.ay), dir, e.id, i }); base[e.id] += dir; }
      std::sort(xs.begin(), xs.end(), [](const X& a, const X& b) { return a.xc < b.xc || (a.xc == b.xc && a.idx < b.idx); });
    }
    // x must not decrease between calls; w gets every id's winding number at (x, y)
    void at(const RowEdges& R, double x, int* w) {
      const double tol = 1e-6 * (1 + std::fabs(x));
      while (p1 < xs.size() && xs[p1].xc <= x + tol) { base[xs[p1].id] -= xs[p1].dir; p1++; }
      while (p0 < xs.size() && xs[p0].xc < x - tol) p0++;
      std::copy(base.begin(), base.end(), w);
      for (size_t i = p0; i < p1; i++) { const Edge& e = R.edges[xs[i].idx]; const double isLeft = (e.bx - e.ax) * (y - e.ay) - (x - e.ax) * (e.by - e.ay);
        if (xs[i].dir > 0 ? isLeft > 0 : isLeft < 0) w[e.id] += xs[i].dir; }
    }
  };
  // adds each id's winding number at (x, y) (y = row + 0.5) into w
  void winding(int row, double x, double y, int* w) const {
    const std::vector<int>& L = brute ? all : rows[row];
    for (int i : L) { const Edge& e = edges[i];
      if (e.ay <= y) { if (e.by > y && (e.bx - e.ax) * (y - e.ay) - (x - e.ax) * (e.by - e.ay) > 0) w[e.id]++; }
      else if (e.by <= y && (e.bx - e.ax) * (y - e.ay) - (x - e.ax) * (e.by - e.ay) < 0) w[e.id]--; }
  }
};

} // namespace fd2

// Fuchidory2 tests - anti-aliased test shapes as alpha images (w x h, 0..1), coverage from 4 x 4 samples per pixel.
#pragma once
#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

namespace fd2t {
using Img = std::vector<float>;
inline Img rasterize(int w, int h, const std::function<bool(double, double)>& inside) {
  Img a(w * h);
  for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { int c = 0;
    for (int j = 0; j < 4; j++) for (int i = 0; i < 4; i++) c += inside(x + (i + 0.5) / 4, y + (j + 0.5) / 4) ? 1 : 0;
    a[y * w + x] = c / 16.f; }
  return a;
}
inline Img disc(int w, int h, double cx, double cy, double r) { return rasterize(w, h, [=](double x, double y) { return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r; }); }
inline Img ring(int w, int h, double cx, double cy, double ro, double ri) { return rasterize(w, h, [=](double x, double y) { const double d = (x - cx) * (x - cx) + (y - cy) * (y - cy); return d <= ro * ro && d > ri * ri; }); }
inline Img rect(int w, int h, double x0, double y0, double x1, double y1) { return rasterize(w, h, [=](double x, double y) { return x >= x0 && x < x1 && y >= y0 && y < y1; }); }
// a C: ring with a vertical gap of width gap on the right side
inline Img cshape(int w, int h, double cx, double cy, double ro, double ri, double gap) {
  return rasterize(w, h, [=](double x, double y) { const double d = (x - cx) * (x - cx) + (y - cy) * (y - cy); return d <= ro * ro && d > ri * ri && !(x > cx && std::fabs(y - cy) < gap / 2); });
}
inline Img unite(const Img& a, const Img& b) { Img o(a.size()); for (size_t i = 0; i < a.size(); i++) o[i] = std::max(a[i], b[i]); return o; }
} // namespace fd2t

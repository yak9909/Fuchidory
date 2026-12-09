// Fuchidory - colour. Port of the preview's mixColor / buildLUT.
#include "fd_color.h"
#include <algorithm>
#include <cmath>
#include "../kernels/fd_kcolor.h"

namespace fd {

// the expressions live in the kernel dialect (src/kernels/fd_kcolor.h), shared with the GPU
void mixColor(const double c0[3], const double c1[3], double t, Interp mode, double out[3]) { fd_mixColor(c0, c1, t, (int)mode, out); }

std::vector<float> buildLUT(const std::vector<Stop>& stops, Interp mode, int n) {
  std::vector<Stop> so = stops; std::stable_sort(so.begin(), so.end(), [](const Stop& a, const Stop& b) { return a.pos < b.pos; });
  std::vector<float> out(n * 4, 0.0f); if (so.empty()) return out;
  for (int i = 0; i < n; i++) {
    const double t = (double)i / (n - 1); size_t j = 0; while (j < so.size() - 1 && so[j + 1].pos < t) j++;
    double rgb[3], a;
    if (t <= so[0].pos) { rgb[0] = so[0].r; rgb[1] = so[0].g; rgb[2] = so[0].b; a = so[0].a; }
    else if (j >= so.size() - 1) { const auto& e = so.back(); rgb[0] = e.r; rgb[1] = e.g; rgb[2] = e.b; a = e.a; }
    else {
      const auto& s0 = so[j]; const auto& s1 = so[j + 1]; double u = (t - s0.pos) / std::max(1e-6, (double)s1.pos - s0.pos);
      if (mode == Interp::Step) { rgb[0] = s0.r; rgb[1] = s0.g; rgb[2] = s0.b; a = s0.a; }
      else { const double m = s0.mid; u = u < m ? 0.5 * u / m : 0.5 + 0.5 * (u - m) / (1 - m);
        const double c0[3] = { s0.r, s0.g, s0.b }, c1[3] = { s1.r, s1.g, s1.b }; mixColor(c0, c1, u, mode, rgb); a = s0.a + (s1.a - s0.a) * u; }
    }
    out[i * 4] = (float)rgb[0]; out[i * 4 + 1] = (float)rgb[1]; out[i * 4 + 2] = (float)rgb[2]; out[i * 4 + 3] = (float)a;
  }
  return out;
}

} // namespace fd

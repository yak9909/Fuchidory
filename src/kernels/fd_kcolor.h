// Fuchidory - colour mixing for gradients (A-8), in the kernel dialect: the same expressions as the preview's mixColor.
// fd::mixColor (fd_color.cpp) calls this, so the CPU results are the ones it had.
#pragma once
#include "fd_kdefs.h"

enum { FD_INTERP_OKLAB = 0, FD_INTERP_OKLCH = 1, FD_INTERP_LINEAR = 2, FD_INTERP_RGB = 3, FD_INTERP_HSV = 4, FD_INTERP_STEP = 5 }; // as fd::Interp

FD_DEVICE fd_real fd_s2l(fd_real c) { return c <= FD_R(0.04045) ? c / FD_R(12.92) : fd_pow((c + FD_R(0.055)) / FD_R(1.055), FD_R(2.4)); }
FD_DEVICE fd_real fd_l2s(fd_real c) { return c <= FD_R(0.0031308) ? FD_R(12.92) * c : FD_R(1.055) * fd_pow(FD_SMAX(c, FD_R(0.0)), 1 / FD_R(2.4)) - FD_R(0.055); }
FD_DEVICE void fd_lin2oklab(fd_real r, fd_real g, fd_real b, fd_real* o) {
  const fd_real l = fd_cbrt(FD_R(0.4122214708) * r + FD_R(0.5363325363) * g + FD_R(0.0514459929) * b), m = fd_cbrt(FD_R(0.2119034982) * r + FD_R(0.6806995451) * g + FD_R(0.1073969566) * b),
                s = fd_cbrt(FD_R(0.0883024619) * r + FD_R(0.2817188376) * g + FD_R(0.6299787005) * b);
  o[0] = FD_R(0.2104542553) * l + FD_R(0.7936177850) * m - FD_R(0.0040720468) * s; o[1] = FD_R(1.9779984951) * l - FD_R(2.4285922050) * m + FD_R(0.4505937099) * s;
  o[2] = FD_R(0.0259040371) * l + FD_R(0.7827717662) * m - FD_R(0.8086757660) * s;
}
FD_DEVICE void fd_oklab2lin(fd_real L, fd_real a, fd_real b, fd_real* o) {
  const fd_real l = fd_pow(L + FD_R(0.3963377774) * a + FD_R(0.2158037573) * b, FD_R(3)), m = fd_pow(L - FD_R(0.1055613458) * a - FD_R(0.0638541728) * b, FD_R(3)),
                s = fd_pow(L - FD_R(0.0894841775) * a - FD_R(1.2914855480) * b, FD_R(3));
  o[0] = FD_R(4.0767416621) * l - FD_R(3.3077115913) * m + FD_R(0.2309699292) * s; o[1] = -FD_R(1.2684380046) * l + FD_R(2.6097574011) * m - FD_R(0.3413193965) * s;
  o[2] = -FD_R(0.0041960863) * l - FD_R(0.7034186147) * m + FD_R(1.7076147010) * s;
}
FD_DEVICE void fd_rgb2hsv(fd_real r, fd_real g, fd_real b, fd_real* o) {
  const fd_real mx = FD_SMAX(FD_SMAX(r, g), b), mn = FD_SMIN(FD_SMIN(r, g), b), d = mx - mn; fd_real h = 0;
  if (d > 0) h = mx == r ? fd_fmod((g - b) / d, FD_R(6.0)) : mx == g ? (b - r) / d + 2 : (r - g) / d + 4;
  o[0] = fd_fmod(h * 60 + 360, FD_R(360.0)); o[1] = mx != 0 ? d / mx : 0; o[2] = mx;
}
FD_DEVICE void fd_hsv2rgb(fd_real h, fd_real s, fd_real v, fd_real* o) {
  const fd_real c = v * s, x = c * (1 - fd_fabs(fd_fmod(h / 60, FD_R(2.0)) - 1)), m = v - c; const int k = (int)fd_floor(h / 60) % 6;
  fd_real r, g, b;
  if (k == 0) { r = c; g = x; b = 0; } else if (k == 1) { r = x; g = c; b = 0; } else if (k == 2) { r = 0; g = c; b = x; }
  else if (k == 3) { r = 0; g = x; b = c; } else if (k == 4) { r = x; g = 0; b = c; } else { r = c; g = 0; b = x; }
  o[0] = r + m; o[1] = g + m; o[2] = b + m;
}
FD_DEVICE fd_real fd_lerpHue(fd_real a, fd_real b, fd_real t) { const fd_real d = fd_fmod(b - a + 540, FD_R(360.0)) - 180; return fd_fmod(a + d * t + 360, FD_R(360.0)); }

FD_DEVICE void fd_mixColor(const fd_real* c0, const fd_real* c1, fd_real t, int mode, fd_real* out) {
  if (mode == FD_INTERP_RGB) { for (int i = 0; i < 3; i++) out[i] = c0[i] + (c1[i] - c0[i]) * t; return; }
  if (mode == FD_INTERP_LINEAR) { for (int i = 0; i < 3; i++) { const fd_real a = fd_s2l(c0[i]), b = fd_s2l(c1[i]); out[i] = fd_l2s(a + (b - a) * t); } return; }
  if (mode == FD_INTERP_HSV) { fd_real a[3], b[3]; fd_rgb2hsv(c0[0], c0[1], c0[2], a); fd_rgb2hsv(c1[0], c1[1], c1[2], b);
    fd_hsv2rgb(fd_lerpHue(a[0], b[0], t), a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t, out); return; }
  fd_real A[3], Bv[3]; fd_lin2oklab(fd_s2l(c0[0]), fd_s2l(c0[1]), fd_s2l(c0[2]), A); fd_lin2oklab(fd_s2l(c1[0]), fd_s2l(c1[1]), fd_s2l(c1[2]), Bv);
  fd_real L, a, b;
  if (mode == FD_INTERP_OKLCH) {
    const fd_real ha = fd_atan2(A[2], A[1]) * 180 / FD_R(FD_PI), hb = fd_atan2(Bv[2], Bv[1]) * 180 / FD_R(FD_PI), ca = fd_sqrt(A[1] * A[1] + A[2] * A[2]), cb = fd_sqrt(Bv[1] * Bv[1] + Bv[2] * Bv[2]);
    const fd_real hh = fd_lerpHue(fd_fmod(ha + 360, FD_R(360.0)), fd_fmod(hb + 360, FD_R(360.0)), t) * FD_R(FD_PI) / 180, cc = ca + (cb - ca) * t;
    L = A[0] + (Bv[0] - A[0]) * t; a = cc * fd_cos(hh); b = cc * fd_sin(hh); }
  else { L = A[0] + (Bv[0] - A[0]) * t; a = A[1] + (Bv[1] - A[1]) * t; b = A[2] + (Bv[2] - A[2]) * t; }
  fd_real o[3]; fd_oklab2lin(L, a, b, o);
  for (int i = 0; i < 3; i++) { const fd_real v = fd_l2s(o[i]); out[i] = FD_CLAMP(v, FD_R(0), FD_R(1)); }
}

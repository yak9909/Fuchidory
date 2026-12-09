// Fuchidory - K10: three box blurs of radius a (fractional, exact area) along every row, then every column, as
// fd::boxBlur3 (D-53). One item per line. Prefix sums in double on every backend (lines are thousands of pixels long).
// Scratch per line: f and o (n floats each) and C (n + 1 doubles).
#pragma once
#include "fd_kdefs.h"

FD_DEVICE double fd_blurS(const FD_GLOBAL double* C, const FD_GLOBAL float* f, int n, double t) {
  if (t <= 0) return 0.0; if (t >= n) return C[n]; const int ti = (int)t; return C[ti] + (t - ti) * f[ti];
}
FD_DEVICE void fd_blurLine(const FD_GLOBAL float* f, int n, double a, FD_GLOBAL double* C, FD_GLOBAL float* out) {
  C[0] = 0; for (int i = 0; i < n; i++) C[i + 1] = C[i] + f[i];
  const double inv = 1 / (2 * a);
  for (int x = 0; x < n; x++) out[x] = (float)((fd_blurS(C, f, n, x + 0.5 + a) - fd_blurS(C, f, n, x + 0.5 - a)) * inv);
}
// line li of buf (w x h): a row when horiz, else a column
FD_DEVICE void fd_k10_line(int li, int horiz, int w, int h, double a, FD_GLOBAL float* buf, FD_GLOBAL float* f, FD_GLOBAL float* o, FD_GLOBAL double* C) {
  const int n = horiz ? w : h; const long long step = horiz ? 1 : w, base = horiz ? (long long)li * w : li;
  for (int i = 0; i < n; i++) f[i] = buf[base + i * step];
  for (int p = 0; p < 3; p++) { fd_blurLine(f, n, a, C, o); for (int i = 0; i < n; i++) f[i] = o[i]; }
  for (int i = 0; i < n; i++) buf[base + i * step] = f[i];
}

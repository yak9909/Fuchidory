// Fuchidory - K5: the seamless path coordinate (A-7), as fd::smoothPath. Each labelled pixel's path position becomes a
// point on the unit circle (one turn per loop length), the points are averaged with three box passes (rows, then
// columns, each run of one label on its own) and turned back into a position. Prefix sums in double on every backend.
#pragma once
#include "fd_kdefs.h"

#define FD_TAU (2 * 3.14159265358979323846)

// pixel i (lab: the table of each pixel or -1, s: its position, Ls: each table's loop length)
FD_DEVICE void fd_k5_init(int i, const FD_GLOBAL int* lab, const FD_GLOBAL fd_real* s, const FD_GLOBAL fd_real* Ls, FD_GLOBAL float* X, FD_GLOBAL float* Y) {
  const int k = lab[i]; if (k < 0) { X[i] = 0; Y[i] = 0; return; }
  const fd_real ph = FD_R(FD_TAU) * s[i] / Ls[k]; X[i] = (float)fd_cos(ph); Y[i] = (float)fd_sin(ph);
}
// line li (a row when horiz, else a column) of the w x h field: every run of one label averaged over +-R (clipped to the run)
FD_DEVICE void fd_k5_line(int li, int horiz, int w, int h, int R, const FD_GLOBAL int* lab, FD_GLOBAL float* X, FD_GLOBAL float* Y, FD_GLOBAL double* cx, FD_GLOBAL double* cy) {
  const int n = horiz ? w : h; const long long step = horiz ? 1 : w, base = horiz ? (long long)li * w : li; int a = 0;
  while (a < n) { const int k = lab[base + a * step]; if (k < 0) { a++; continue; } int e = a + 1;
    while (e < n && lab[base + e * step] == k) e++;
    cx[0] = 0; cy[0] = 0; for (int j = a; j < e; j++) { cx[j - a + 1] = cx[j - a] + X[base + j * step]; cy[j - a + 1] = cy[j - a] + Y[base + j * step]; }
    for (int j = a; j < e; j++) { const int lo = FD_SMAX(a, j - R) - a, hi = FD_SMIN(e - 1, j + R) - a + 1, c = hi - lo;
      X[base + j * step] = (float)((cx[hi] - cx[lo]) / c); Y[base + j * step] = (float)((cy[hi] - cy[lo]) / c); }
    a = e; }
}
// the same average for one pixel at a time (the GPU's form: one item per pixel, neighbours read side by side; the sum in
// single precision, so it agrees with fd_k5_line to rounding): pixel i of the w x h field, from Xi, Yi into Xo, Yo
FD_DEVICE void fd_k5_px(int i, int horiz, int w, int h, int R, const FD_GLOBAL int* lab, const FD_GLOBAL float* Xi, const FD_GLOBAL float* Yi, FD_GLOBAL float* Xo, FD_GLOBAL float* Yo) {
  const int k = lab[i]; if (k < 0) { Xo[i] = Xi[i]; Yo[i] = Yi[i]; return; }
  const int j = horiz ? i % w : i / w, n = horiz ? w : h, step = horiz ? 1 : w;
  int lo = j, hi = j; // the run of label k round j, clipped to +-R
  while (lo > 0 && j - lo < R && lab[i - (j - lo + 1) * step] == k) lo--;
  while (hi < n - 1 && hi - j < R && lab[i + (hi - j + 1) * step] == k) hi++;
  float sx = 0, sy = 0; for (int m = lo; m <= hi; m++) { const int o = i + (m - j) * step; sx += Xi[o]; sy += Yi[o]; }
  const float c = (float)(hi - lo + 1); Xo[i] = sx / c; Yo[i] = sy / c;
}
FD_DEVICE void fd_k5_out(int i, const FD_GLOBAL int* lab, const FD_GLOBAL float* X, const FD_GLOBAL float* Y, const FD_GLOBAL fd_real* Ls, FD_GLOBAL fd_real* sS) {
  const int k = lab[i]; if (k < 0) { sS[i] = 0; return; }
  double v = fd_atan2((double)Y[i], (double)X[i]) / FD_TAU; if (v < 0) v += 1; sS[i] = (fd_real)(v * Ls[k]);
}

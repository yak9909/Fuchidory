// Fuchidory - K12: halftone (A-10) over the finished border (SP: premultiplied rgb, SA: alpha, bw x bh), as the former
// fd::halftone. Two passes: one item per grid cell (its 4 x 4 samples of the border give the dot's size and colour), then
// one item per pixel, which adds up the dots of the cells near it in the order the cells were drawn before (row by row),
// so the sums are the same to the bit. NC: per pixel, how much of it the border's near edge covers (dots only there).
// Also the item that builds NC from each island's near edge.
#pragma once
#include "fd_kdefs.h"

#define FD_K12_FIELDS(R, I) R(c) R(g0) R(g1) R(g2) R(g3) R(g4) R(g5) R(gi0) R(gi1) R(gi2) R(gi3) R(gi4) R(gi5) R(kpx) R(cs) R(sn) R(ext) R(reach) \
  I(bw) I(bh) I(ci0) I(cj0) I(ni) I(nj) I(shape) I(aa)
FD_PARAMS_STRUCT(FdK12P, FD_K12_FIELDS)
#if !defined(__OPENCL_VERSION__)
FD_PARAMS_STRUCT_AS(FdK12Pd, FD_K12_FIELDS, FD_PARAM_RD) // the host's description (double), whatever the compiler
#endif
#define FD_K12_CELL 7 // per cell: drawn (1 / 0), r, g, b, circle radius, square half size, triangle size

// NC from one island's near edge (nearM over its window mw wide at bx0, by0): the far side's coverage kept at its least
// (border outside) or most (inside)
FD_DEVICE void fd_knc_item(int m, int mw, int bx0, int by0, int bw, int farOuter, const FD_GLOBAL float* nearM, FD_GLOBAL float* NC) {
  const float ne = farOuter ? 1 - nearM[m] : nearM[m]; const long long idx = (long long)(by0 + m / mw) * bw + bx0 + m % mw;
  NC[idx] = farOuter ? FD_SMIN(NC[idx], ne) : FD_SMAX(NC[idx], ne);
}

// cell ci (of ni x nj from ci0, cj0): its dot. HT_R: the circle radius covering a given part of a cell (1025 entries)
FD_DEVICE void fd_k12_cell(int ci, const FdK12P* P, const FD_GLOBAL float* SP, const FD_GLOBAL float* SA, const FD_GLOBAL float* NC, const FD_GLOBAL float* HT_R, FD_GLOBAL fd_real* cell) {
  const int i = P->ci0 + ci % P->ni, j = P->cj0 + ci / P->ni; const fd_real c = P->c; FD_GLOBAL fd_real* o = cell + (long long)ci * FD_K12_CELL; o[0] = 0;
  fd_real den = 0, sa = 0, r0 = 0, g0 = 0, b0 = 0;
  for (int v = 0; v < 4; v++) for (int u = 0; u < 4; u++) {
    const fd_real qx = (i + (u + FD_R(0.5)) / 4) * c, qy = (j + (v + FD_R(0.5)) / 4) * c;
    const int sx = (int)fd_floor(P->gi0 * qx + P->gi2 * qy + P->gi4), sy = (int)fd_floor(P->gi1 * qx + P->gi3 * qy + P->gi5);
    if (sx < 0 || sy < 0 || sx >= P->bw || sy >= P->bh) continue; const long long k = (long long)sy * P->bw + sx;
    den += FD_SMIN(FD_R(1.0), (fd_real)SA[k] + 1 - NC[k]); sa += SA[k]; r0 += SP[k * 3]; g0 += SP[k * 3 + 1]; b0 += SP[k * 3 + 2]; }
  if (sa <= FD_R(0.003)) return;
  const fd_real a = den / 16; if (a <= FD_R(0.003)) return;
  o[0] = 1; o[1] = r0 / sa; o[2] = g0 / sa; o[3] = b0 / sa;
  o[4] = c * HT_R[(int)fd_floor(FD_SMIN(FD_R(1.0), a) * 1024 + FD_R(0.5))]; o[5] = c / 2 * fd_sqrt(FD_SMIN(FD_R(1.0), a)); o[6] = c * fd_sqrt(4 * a / fd_sqrt(FD_R(3.0))) / 2;
}

FD_DEVICE fd_real fd_boxSd(fd_real dx, fd_real dy) { const fd_real ox = FD_SMAX(dx, FD_R(0.0)), oy = FD_SMAX(dy, FD_R(0.0)); return fd_hyp(ox, oy) + FD_SMIN(FD_SMAX(dx, dy), FD_R(0.0)); }
FD_DEVICE fd_real fd_triSd(fd_real px, fd_real py, fd_real r) {
  const fd_real k = fd_sqrt(FD_R(3.0)); px = fd_fabs(px) - r; py = py + r / k;
  if (px + k * py > 0) { const fd_real nx = (px - k * py) / 2, ny = (-k * px - py) / 2; px = nx; py = ny; }
  px -= FD_CLAMP(px, -2 * r, FD_R(0)); return -fd_hyp(px, py) * fd_sgn(py);
}
// pixel (x, y): the dots that reach it, laid in cell order; written over SP, SA
FD_DEVICE void fd_k12_px(int x, int y, const FdK12P* P, const FD_GLOBAL fd_real* cell, const FD_GLOBAL float* NC, FD_GLOBAL float* SP, FD_GLOBAL float* SA) {
  const fd_real c = P->c, pxb = x + FD_R(0.5), pyb = y + FD_R(0.5);
  // the cells whose dot can reach this pixel: those within reach in the grid (a superset; each cell's own window decides)
  const fd_real gxp = P->g0 * pxb + P->g2 * pyb + P->g4, gyp = P->g1 * pxb + P->g3 * pyb + P->g5;
  const int ia = (int)fd_floor((gxp - P->reach) / c) - 1, ib = (int)fd_floor((gxp + P->reach) / c) + 1, ja = (int)fd_floor((gyp - P->reach) / c) - 1, jb = (int)fd_floor((gyp + P->reach) / c) + 1;
  const int j0 = FD_MAX(ja, P->cj0), j1 = FD_MIN(jb, P->cj0 + P->nj - 1), i0 = FD_MAX(ia, P->ci0), i1 = FD_MIN(ib, P->ci0 + P->ni - 1);
  float HA = 0, HR = 0, HG = 0, HB = 0; const long long k = (long long)y * P->bw + x;
  for (int j = j0; j <= j1; j++) for (int i = i0; i <= i1; i++) {
    const FD_GLOBAL fd_real* o = cell + ((long long)(j - P->cj0) * P->ni + (i - P->ci0)) * FD_K12_CELL; if (o[0] == 0) continue;
    const fd_real gx = (i + FD_R(0.5)) * c, gy = (j + FD_R(0.5)) * c; const fd_real bxc = P->gi0 * gx + P->gi2 * gy + P->gi4, byc = P->gi1 * gx + P->gi3 * gy + P->gi5;
    const int x0 = FD_MAX(0, (int)fd_floor(bxc - P->ext)), x1 = FD_MIN(P->bw - 1, (int)fd_ceil(bxc + P->ext)), y0 = FD_MAX(0, (int)fd_floor(byc - P->ext)), y1 = FD_MIN(P->bh - 1, (int)fd_ceil(byc + P->ext));
    if (x < x0 || x > x1 || y < y0 || y > y1) continue;
    const fd_real lx0 = P->g0 * pxb + P->g2 * pyb + P->g4 - gx, ly0 = P->g1 * pxb + P->g3 * pyb + P->g5 - gy;
    const fd_real lx = lx0 * P->cs + ly0 * P->sn, ly = -lx0 * P->sn + ly0 * P->cs; fd_real d;
    if (P->shape == 0) d = fd_hyp(lx, ly) - o[4]; else if (P->shape == 1) d = fd_boxSd(fd_fabs(lx) - o[5], fd_fabs(ly) - o[5]); else d = fd_triSd(lx, ly, o[6]);
    const fd_real cov = (P->aa ? FD_CLAMP(FD_R(0.5) - d / FD_SMAX(FD_R(1e-3), P->kpx), FD_R(0), FD_R(1)) : (d < 0 ? FD_R(1) : FD_R(0))) * NC[k];
    if (cov > 0) { HA += (float)cov; HR += (float)(o[1] * cov); HG += (float)(o[2] * cov); HB += (float)(o[3] * cov); }
  }
  if (HA > 1) { const float f = 1 / HA; HR *= f; HG *= f; HB *= f; HA = 1; }
  SA[k] = HA; SP[k * 3] = HR; SP[k * 3 + 1] = HG; SP[k * 3 + 2] = HB;
}

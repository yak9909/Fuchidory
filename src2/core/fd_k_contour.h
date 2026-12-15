// Fuchidory - K1: contour tracing (A-2, marching squares) of the input's alpha (w x h, row-major, 0..1) at threshold T,
// per cell of the grid padded by one transparent pixel all round ((w + 2) x (h + 2) samples). An edge point is
// id = (Y * (w + 2) + X) * 2 + (0: horizontal edge, 1: vertical edge); each cell gives up to two links (from one edge point
// to the next, the filled side on the left) with both points' positions. Every link starts at an edge point that belongs
// to exactly one cell's link, so the links of all cells can be made at once; fd::linkContours then joins them into loops.
// The positions and the link's direction are computed in double with the CPU's rounding on every backend (FD_DMUL ...),
// so they are the same to the bit.
#pragma once
#include "fd_kdefs.h"

// the padded grid's sample at X, Y
FD_DEVICE double fd_k1_v(const FD_GLOBAL float* a, int w, int h, int X, int Y) { return X <= 0 || Y <= 0 || X > w || Y > h ? 0.0 : (double)a[(long long)(Y - 1) * w + (X - 1)]; }
// edge point id's position
FD_DEVICE void fd_k1_ept(long long id, const FD_GLOBAL float* a, int w, int h, double T, float* ox, float* oy) {
  const int PW = w + 2; const long long cell = id >> 1; const int horiz = (id & 1) == 0, X = (int)(cell % PW), Y = (int)(cell / PW);
  const double v0 = fd_k1_v(a, w, h, X, Y), v1 = horiz ? fd_k1_v(a, w, h, X + 1, Y) : fd_k1_v(a, w, h, X, Y + 1);
  double t = (T - v0) / FD_DSUB(v1, v0); t = t < 0 ? 0 : t > 1 ? 1 : t;
  *ox = (float)(FD_DSUB((double)X, 0.5) + (horiz ? t : 0.0)); *oy = (float)(FD_DSUB((double)Y, 0.5) + (horiz ? 0.0 : t));
}
// the id of edge e (0: top, 1: right, 2: bottom, 3: left) of cell X, Y
FD_DEVICE long long fd_k1_eid(int e, int X, int Y, int PW) {
  return e == 0 ? ((long long)Y * PW + X) * 2 : e == 2 ? ((long long)(Y + 1) * PW + X) * 2 : e == 3 ? ((long long)Y * PW + X) * 2 + 1 : ((long long)Y * PW + X + 1) * 2 + 1;
}
// cell X, Y (0 <= X <= w, 0 <= Y <= h): its links (from la[k] at (pa[2k], pa[2k+1]) to lb[k] at (pb[2k], pb[2k+1])); returns how many
FD_DEVICE int fd_k1_cell(int X, int Y, const FD_GLOBAL float* a, int w, int h, double T, long long* la, long long* lb, float* pa, float* pb) {
  const int PW = w + 2;
  const double tl = fd_k1_v(a, w, h, X, Y), tr = fd_k1_v(a, w, h, X + 1, Y), br = fd_k1_v(a, w, h, X + 1, Y + 1), bl = fd_k1_v(a, w, h, X, Y + 1);
  const int c = (tl >= T ? 1 : 0) | (tr >= T ? 2 : 0) | (br >= T ? 4 : 0) | (bl >= T ? 8 : 0);
  if (c == 0 || c == 15) return 0;
  // the edges each case joins (-2: a saddle, decided by the centre)
  const int C0[16] = { -1, 3, 0, 3, 1, -2, 0, 3, 3, 0, -2, 1, 3, 0, 3, -1 }, C1[16] = { -1, 0, 1, 1, 2, -2, 2, 2, 2, 2, -2, 2, 1, 1, 0, -1 };
  int s0[2], s1[2], ns;
  if (C0[c] == -2) { const int center = FD_DADD(FD_DADD(FD_DADD(tl, tr), br), bl) * 0.25 >= T;
    if (c == 5) { if (center) { s0[0] = 0; s1[0] = 1; s0[1] = 3; s1[1] = 2; } else { s0[0] = 3; s1[0] = 0; s0[1] = 1; s1[1] = 2; } }
    else { if (center) { s0[0] = 3; s1[0] = 0; s0[1] = 1; s1[1] = 2; } else { s0[0] = 0; s1[0] = 1; s0[1] = 3; s1[1] = 2; } }
    ns = 2; }
  else { s0[0] = C0[c]; s1[0] = C1[c]; ns = 1; }
  // the edges' middles (in half cells: top, right, bottom, left) and the corners inside (1) or not, for the direction
  const int EU[4] = { 1, 2, 1, 0 }, EW[4] = { 0, 1, 2, 1 }, btl = c & 1, btr = (c >> 1) & 1, bbr = (c >> 2) & 1, bbl = (c >> 3) & 1;
  for (int q = 0; q < ns; q++) {
    long long ia = fd_k1_eid(s0[q], X, Y, PW), ib = fd_k1_eid(s1[q], X, Y, PW); float ax, ay, bx, by; fd_k1_ept(ia, a, w, h, T, &ax, &ay); fd_k1_ept(ib, a, w, h, T, &bx, &by);
    // the filled side on the left: the direction against the gradient of the inside / outside field (bilinear over the
    // corners' 1 / 0) between the two edges' middles. Only the cell's case decides it (exact integers), so neighbouring
    // cells always agree and the links join into closed loops - also where samples equal T, which puts both of a link's
    // points on one corner (the sample values' own gradient then gave no direction and broke the loop: D-68)
    const int dx = EU[s1[q]] - EU[s0[q]], dy = EW[s1[q]] - EW[s0[q]], u4 = EU[s0[q]] + EU[s1[q]], w4 = EW[s0[q]] + EW[s1[q]]; // (middle in quarters)
    const int gu = (btr - btl) * (4 - w4) + (bbr - bbl) * w4, gw = (bbl - btl) * (4 - u4) + (bbr - btr) * u4;
    if (dx * gw - dy * gu < 0) { const long long t = ia; ia = ib; ib = t; const float tx = ax, ty = ay; ax = bx; ay = by; bx = tx; by = ty; }
    la[q] = ia; lb[q] = ib; pa[2 * q] = ax; pa[2 * q + 1] = ay; pb[2 * q] = bx; pb[2 * q + 1] = by;
  }
  return ns;
}

// Fuchidory - A-7 path table lookups in the kernel dialect: the position along the centerline of a pixel's nearest
// point (posOnTable) and the point at a position (tablePoint). fd::posOnTable / fd::tablePoint call these.
#pragma once
#include "fd_kdefs.h"

// a path table's arrays (fd::PathTable, struct of arrays; pts, u and nr hold x, y pairs); ptsD, uD, lenD, shD, cD: the
// contour as the CPU has it, in double (absolute coordinates), for decisions single precision cannot make (FD_SINGLE)
typedef struct {
  int n; fd_real L, Dc, aD;
  const FD_GLOBAL fd_real *pts, *u, *nr, *len, *theta, *sh, *arc, *Sarc, *Sseg, *c;
  const FD_GLOBAL signed char* conv;
  const FD_GLOBAL double *ptsD, *uD, *lenD, *shD, *cD;
  // FD_SINGLE: sums the CPU makes in double, made there too (where they are exactly equal single precision would not see it):
  // Sseg + c per segment, and per vertex the positions where the turn round it starts and ends (fd_posOnTable's s0, s1)
  const FD_GLOBAL fd_real *Send, *vs0, *vs1;
} FdTable;

// nearest point on segment i at bal along it (at a vertex: turned around the corner's arc)
FD_DEVICE fd_real fd_posOnTable(const FdTable* T, int i, fd_real bal, fd_real qx, fd_real qy) {
  const fd_real len = T->len[i]; const int vtx = bal <= FD_R(1e-9) ? i : bal >= len - FD_R(1e-9) ? (i + 1) % T->n : -1;
  fd_real sL;
  if (vtx < 0) sL = T->Sseg[i] + bal - T->sh[i];
  else {
    const int pv = vtx, pa = (pv - 1 + T->n) % T->n; const fd_real thv = fd_fabs(T->theta[pv]);
#if FD_SINGLE
    const fd_real s0 = T->vs0[pv], s1 = T->vs1[pv];
#else
    fd_real s0 = T->Sseg[pa] + T->len[pa] - T->sh[pa]; if (pv == 0) s0 -= T->L;
    const fd_real s1 = T->Sseg[pv] - T->sh[pv];
#endif
    if (thv > FD_R(1e-6) && fd_fabs(s1 - s0) > FD_R(1e-9)) {
      const fd_real cv = T->conv[pv], mx = cv * T->nr[2 * pa], my = cv * T->nr[2 * pa + 1], wx = qx - T->pts[2 * pv], wy = qy - T->pts[2 * pv + 1];
      const fd_real phi = FD_CLAMP(fd_atan2(mx * wy - my * wx, mx * wx + my * wy) * fd_sgn(T->theta[pv]), FD_R(0), thv);
      sL = s0 + (s1 - s0) * phi / thv;
    } else sL = s1;
  }
  return fd_fmod(fd_fmod(sL, T->L) + T->L, T->L);
}

FD_DEVICE void fd_tablePoint(const FdTable* T, fd_real s, fd_real* x, fd_real* y) {
  const int n = T->n; s = fd_fmod(fd_fmod(s, T->L) + T->L, T->L);
  int lo = 0, hi = n - 1; while (lo < hi) { const int m = (lo + hi + 1) >> 1; if (T->Sarc[m] <= s) lo = m; else hi = m - 1; }
  const int i = lo;
  if (s < T->Sseg[i] && T->arc[i] > 0) {
    const int a = (i - 1 + n) % n; const fd_real phi = (s - T->Sarc[i]) / T->aD * fd_sgn(T->theta[i]); const fd_real cs = fd_cos(phi), sn = fd_sin(phi);
    const fd_real nx = T->nr[2 * a] * cs - T->nr[2 * a + 1] * sn, ny = T->nr[2 * a] * sn + T->nr[2 * a + 1] * cs;
    *x = T->pts[2 * i] + T->Dc * nx; *y = T->pts[2 * i + 1] + T->Dc * ny; return; }
  const fd_real along = T->sh[i] + FD_SMIN(T->c[i], s - T->Sseg[i]);
  *x = T->pts[2 * i] + T->u[2 * i] * along + T->Dc * T->nr[2 * i]; *y = T->pts[2 * i + 1] + T->u[2 * i + 1] * along + T->Dc * T->nr[2 * i + 1];
}

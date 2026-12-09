// Fuchidory - K8o: the colour along the border's own outline (A-8, D-59) over one island's window (mw wide at bx0, by0).
// Per pixel where the island shows (base x V): the nearest point on any of the island's outline tables and its position
// (fd_ko_near), then, after K5 has smoothed the positions over the window (fd_k_smooth.h), the colour (fd_ko_col).
// The nearest point is searched through a grid over all the tables' segments, numbered table by table: the smallest
// squared distance, ties to the lowest number, which is the answer of testing every segment in that order.
#pragma once
#include "fd_kdefs.h"
#include "fd_kgrid.h"
#include "fd_ktable.h"
#include "fd_kalong.h"

// xo, yo: the window's corner in pixels (as the CPU counts them; the GPU: 0, 0 with w4, w5 relative to an origin)
#define FD_KO_FIELDS(R, I) R(xo) R(yo) R(w0) R(w1) R(w2) R(w3) R(w4) R(w5) R(gx0) R(gy0) R(gcell) I(gnx) I(gny) I(mw)
FD_PARAMS_STRUCT(FdKoP, FD_KO_FIELDS)
#if !defined(__OPENCL_VERSION__)
FD_PARAMS_STRUCT_AS(FdKoPd, FD_KO_FIELDS, FD_PARAM_RD)
#endif

// segment g of the grid: table segT[g], its own segment segI[g]
typedef struct {
  const FD_GLOBAL float* base; const FD_GLOBAL float* V; const FD_GLOBAL int* gStart; const FD_GLOBAL int* gItems;
  const FD_GLOBAL int* segT; const FD_GLOBAL int* segI; const FD_GLOBAL FdTable* tabs; const FD_GLOBAL FdAlongP* along; const FD_GLOBAL float* lut;
  FD_GLOBAL int* lab; FD_GLOBAL fd_real* sR; FD_GLOBAL float* OC;
} FdKoB;

FD_DEVICE void fd_ko_near(int m, const FdKoP* P, const FdKoB* b) {
  if (b->base[m] * b->V[m] <= 0.0005f) { b->lab[m] = -1; b->sR[m] = 0; return; }
  const fd_real pxb = P->xo + (fd_real)(m % P->mw) + FD_R(0.5), pyb = P->yo + (fd_real)(m / P->mw) + FD_R(0.5);
  const fd_real qx = P->w0 * pxb + P->w2 * pyb + P->w4, qy = P->w1 * pxb + P->w3 * pyb + P->w5;
  fd_real bestV = FD_INF, bal = 0; int bg = -1;
  const int cx = fd_clampi((int)fd_floor((qx - P->gx0) / P->gcell), 0, P->gnx - 1), cy = fd_clampi((int)fd_floor((qy - P->gy0) / P->gcell), 0, P->gny - 1);
  for (int r = 0; ; r++) {
    const int xa = cx - r, xb = cx + r, ya = cy - r, yb = cy + r;
    for (int y = ya; y <= yb; y++) { if (y < 0 || y >= P->gny) continue;
      const int edgeRow = y == ya || y == yb;
      for (int x = xa; x <= xb; x += edgeRow ? 1 : (xb - xa > 0 ? xb - xa : 1)) { if (x < 0 || x >= P->gnx) { if (!edgeRow && xb == xa) break; continue; }
        const int c = y * P->gnx + x;
        for (int it = b->gStart[c]; it < b->gStart[c + 1]; it++) { const int g = b->gItems[it]; const FD_GLOBAL FdTable* T = b->tabs + b->segT[g]; const int i = b->segI[g];
          const fd_real rx = qx - T->pts[2 * i], ry = qy - T->pts[2 * i + 1]; fd_real al = rx * T->u[2 * i] + ry * T->u[2 * i + 1]; if (al < 0) al = 0; else if (al > T->len[i]) al = T->len[i];
          const fd_real ex = rx - T->u[2 * i] * al, ey = ry - T->u[2 * i + 1] * al, vv = ex * ex + ey * ey; if (vv < bestV || (vv == bestV && g < bg)) { bestV = vv; bg = g; bal = al; } } } }
    if (xa <= 0 && ya <= 0 && xb >= P->gnx - 1 && yb >= P->gny - 1) break;
    const fd_real bx0 = xa <= 0 ? -FD_HUGE : P->gx0 + xa * P->gcell, bx1 = xb >= P->gnx - 1 ? FD_HUGE : P->gx0 + (xb + 1) * P->gcell;
    const fd_real by0 = ya <= 0 ? -FD_HUGE : P->gy0 + ya * P->gcell, by1 = yb >= P->gny - 1 ? FD_HUGE : P->gy0 + (yb + 1) * P->gcell;
    const fd_real mm = FD_SMIN(FD_SMIN(FD_SMIN(qx - bx0, bx1 - qx), qy - by0), by1 - qy);
    if (mm > 0 && bestV < mm * mm) break;
  }
  if (bg < 0) { b->lab[m] = -1; b->sR[m] = 0; return; }
  const int k = b->segT[bg]; const FdTable Tk = b->tabs[k]; b->lab[m] = k; b->sR[m] = fd_posOnTable(&Tk, b->segI[bg], bal, qx, qy);
}
// sS: the smoothed positions (K5)
FD_DEVICE void fd_ko_col(int m, const FdKoB* b, const FD_GLOBAL fd_real* sS) {
  const int k = b->lab[m]; FD_GLOBAL float* o = b->OC + 4 * (long long)m;
  if (k < 0) { o[0] = o[1] = o[2] = o[3] = 0; return; }
  float col[4]; const FdAlongP Ak = b->along[k]; fd_colAlong(&Ak, b->lut, sS[m], col); o[0] = col[0]; o[1] = col[1]; o[2] = col[2]; o[3] = col[3];
}

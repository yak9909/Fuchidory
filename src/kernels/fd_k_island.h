// Fuchidory - K11: an island's colour, laid over what the border buffer already holds (docs/12; islands are drawn
// largest first). One item per pixel of the island's window.
#pragma once
#include "fd_kdefs.h"
#include "fd_kgrid.h"

// colour source of the island
enum { FD_K11_SOLID = 0, FD_K11_ACC = 1, FD_K11_OC = 2, FD_K11_RADIAL = 3, FD_K11_ACROSS = 4, FD_K11_LINEAR = 5, FD_K11_GRADNONE = 6 };

#define FD_K11_FIELDS(R, I) \
  I(mode) I(bx0) I(by0) I(mw) I(mh) I(bw) I(acrossRepeat) I(gReverse) \
  R(fg0) R(fg1) R(fg2) R(fg3) R(fg4) R(fg5) R(rcx) R(rcy) R(rad0) R(radSpan) R(lcx) R(lcy) R(ldx) R(ldy) R(linWidth) R(Dn) R(Df) \
  R(cr) R(cg) R(cb)   R(w0) R(w1) R(w2) R(w3) R(w4) R(w5) R(gox) R(goy) R(gx0) R(gy0) R(gcell) I(gnx) I(gny)
FD_PARAMS_STRUCT(FdK11P, FD_K11_FIELDS)
#if !defined(__OPENCL_VERSION__)
FD_PARAMS_STRUCT_AS(FdK11Pd, FD_K11_FIELDS, FD_PARAM_RD) // the host's description (double), whatever the compiler
#endif

// the island's inputs (pointers into its window, mw x mh) and the border buffer (bw wide)
typedef struct {
  const FD_GLOBAL float* base; const FD_GLOBAL float* V;
  const FD_GLOBAL float* accR; const FD_GLOBAL float* accG; const FD_GLOBAL float* accB; const FD_GLOBAL float* accA; const FD_GLOBAL float* accW;
  const FD_GLOBAL float* OC;          // 4 per pixel
  const FD_GLOBAL fd_real* acSeg;     // the source outline's segments (ax, ay, bx, by; relative to (gox, goy)), K9
  const FD_GLOBAL int* gStart; const FD_GLOBAL int* gItems; // their grid (CSR; origin gx0, gy0, also relative)
  const FD_GLOBAL float* acSM;        // source coverage (inside: > 0.5)
  const FD_GLOBAL float* lut;         // 2048 x rgba
  FD_GLOBAL float* SP; FD_GLOBAL float* SA;
} FdK11B;

FD_DEVICE int fd_lutAt(const FdK11P* P, fd_real t) { // as the renderer's lutAt
  const fd_real u = FD_CLAMP(P->gReverse ? 1 - t : t, (fd_real)0, (fd_real)1);
  return (int)fd_floor(u * 2047 + (fd_real)0.5) * 4;
}

FD_DEVICE void fd_k11_item(int xx, int yy, const FdK11P* P, const FdK11B* b) {
  const int m = yy * P->mw + xx; const fd_real cov = (fd_real)b->base[m] * b->V[m]; if (cov <= (fd_real)0.0005) return;
  const int x = P->bx0 + xx, y = P->by0 + yy; const fd_real pxb = x + (fd_real)0.5, pyb = y + (fd_real)0.5; const long long idx = (long long)y * P->bw + x;
  fd_real cr, cg, cb, ca = 1;
  if (P->mode == FD_K11_ACC) { const fd_real w = b->accW[m]; if (w <= 0) return; ca = b->accA[m] / w; if (ca <= (fd_real)1e-6) return; cr = b->accR[m] / w / ca; cg = b->accG[m] / w / ca; cb = b->accB[m] / w / ca; }
  else if (P->mode == FD_K11_OC) { cr = b->OC[4 * m]; cg = b->OC[4 * m + 1]; cb = b->OC[4 * m + 2]; ca = b->OC[4 * m + 3]; }
  else if (P->mode >= FD_K11_RADIAL) { fd_real tg;
    if (P->mode == FD_K11_RADIAL) { const fd_real fx = P->fg0 * pxb + P->fg2 * pyb + P->fg4, fy = P->fg1 * pxb + P->fg3 * pyb + P->fg5; tg = (fd_hyp(fx - P->rcx, fy - P->rcy) - P->rad0) / P->radSpan; }
    else if (P->mode == FD_K11_ACROSS) { // K9: the distance to the source outline, signed by its coverage
      FdGrid g; g.x0 = P->gx0; g.y0 = P->gy0; g.cell = P->gcell; g.nx = P->gnx; g.ny = P->gny; g.start = b->gStart; g.items = b->gItems;
      const fd_real qx = P->w0 * pxb + P->w2 * pyb + P->w4 - P->gox, qy = P->w1 * pxb + P->w3 * pyb + P->w5 - P->goy;
      const fd_real sd = fd_sqrt(fd_gridMinSegD2(&g, b->acSeg, qx, qy, FD_INF)) * (b->acSM[m] > 0.5f ? -1 : 1), at = (sd - P->Dn) / (P->Df - P->Dn);
      const fd_real v = FD_CLAMP(at, (fd_real)0, (fd_real)1) * P->acrossRepeat; tg = v >= P->acrossRepeat ? 1 : v - fd_floor(v); }
    else if (P->mode == FD_K11_LINEAR) { const fd_real fx = P->fg0 * pxb + P->fg2 * pyb + P->fg4, fy = P->fg1 * pxb + P->fg3 * pyb + P->fg5; tg = ((fx - P->lcx) * P->ldx + (fy - P->lcy) * P->ldy) / FD_MAX((fd_real)1, P->linWidth) + (fd_real)0.5; }
    else tg = 0;
    const int k = fd_lutAt(P, tg); cr = b->lut[k]; cg = b->lut[k + 1]; cb = b->lut[k + 2]; ca = b->lut[k + 3]; }
  else { cr = P->cr; cg = P->cg; cb = P->cb; }
  const fd_real a = cov * ca, ia = 1 - a; const long long k3 = idx * 3;
  b->SP[k3] = (float)(cr * a + b->SP[k3] * ia); b->SP[k3 + 1] = (float)(cg * a + b->SP[k3 + 1] * ia); b->SP[k3 + 2] = (float)(cb * a + b->SP[k3 + 2] * ia); b->SA[idx] = (float)(a + b->SA[idx] * ia);
}

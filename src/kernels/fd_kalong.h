// Fuchidory - A-8 colour along the line (D-59): the gradient colour at a position along one contour's path, with the
// seams between repeats and at the start blended. fd::renderBorder's colAlong calls this.
#pragma once
#include "fd_kcolor.h"

// per contour (L, cb, cu, cl, base, unitL, win0, winLen, seamOK: its path table) and per layer (the rest)
#define FD_ALONG_FIELDS(R, I) R(L) R(cb) R(cu) R(cl) R(base) R(unitL) R(win0) R(winLen) R(loops) R(loopOff) R(wv) \
  I(seamOK) I(visBase) I(interp) I(reverse) I(lutN)
FD_PARAMS_STRUCT(FdAlongP, FD_ALONG_FIELDS)
#if !defined(__OPENCL_VERSION__)
FD_PARAMS_STRUCT_AS(FdAlongPd, FD_ALONG_FIELDS, FD_PARAM_RD) // the host's description (double), whatever the compiler
#endif

FD_DEVICE int fd_alongLutAt(const FdAlongP* C, fd_real t) { return (int)fd_floor(FD_CLAMP(C->reverse ? 1 - t : t, FD_R(0), FD_R(1)) * (C->lutN - 1) + FD_R(0.5)) * 4; }
FD_DEVICE fd_real fd_alongToV(const FdAlongP* C, fd_real x) {
  fd_real rel = fd_fmod(fd_fmod((x + C->base) / C->unitL - C->win0, FD_R(1.0)) + 1, FD_R(1.0)); if (rel > (1 + C->winLen) / 2) rel -= 1; return rel / C->winLen;
}
// lut: lutN RGBA entries
FD_DEVICE void fd_colAlong(const FdAlongP* C, const FD_GLOBAL float* lut, fd_real s, float* col) {
  const fd_real L = C->L, sL = s >= 0 && s <= L ? s : fd_fmod(fd_fmod(s, L) + L, L);
  fd_real vv = 0, d1 = FD_NAN, vA = 0, vB = 0, vLo = 0, vHi = 1;
  if (C->visBase) {
    vv = FD_CLAMP(fd_alongToV(C, sL), FD_R(0), FD_R(1));
    if (C->unitL > L + FD_R(1e-6)) { d1 = (sL < L / 2 ? sL : sL - L) / C->unitL / C->winLen; vA = fd_alongToV(C, 0); vB = vA + L / C->unitL / C->winLen; }
  } else { vv = (sL + C->cb) / C->cu; d1 = (sL < L / 2 ? sL : sL - L) / C->cu; vA = C->cb / C->cu; vB = (C->cb + L) / C->cu; vLo = vA; vHi = vB; }
  const fd_real lo = C->visBase ? C->loops : C->cl, off = C->loopOff / 100;
  vv = vv * lo + off; d1 *= lo; vA = vA * lo + off; vB = vB * lo + off; vLo = vLo * lo + off; vHi = vHi * lo + off;
  const fd_real wv = C->wv;
  fd_real t0v = vv - fd_floor(vv), t1v = t0v, u = 0; int seam = 0;
  if (wv > 0) {
    const fd_real vs = fd_floor(vv + FD_R(0.5)), dv = vv - vs; fd_real bst = FD_INF;
    if (vs > vLo + FD_R(1e-9) && vs < vHi - FD_R(1e-9) && fd_fabs(dv) < wv) { bst = fd_fabs(dv); seam = 1; t0v = 1 + FD_SMIN(dv, FD_R(0.0)); t1v = FD_SMAX(dv, FD_R(0.0)); u = (dv + wv) / (2 * wv); }
    if (C->seamOK && fd_fabs(d1) < wv && fd_fabs(d1) < bst) { seam = 1; const fd_real xb = vB + FD_SMIN(d1, FD_R(0.0)), xa = vA + FD_SMAX(d1, FD_R(0.0)); t0v = xb - fd_ceil(xb) + 1; t1v = xa - fd_floor(xa); u = (d1 + wv) / (2 * wv); }
    u = u * u * (3 - 2 * u);
  }
  if (!seam && t0v == 0 && vv > vLo) t0v = t1v = 1;
  const int k0 = fd_alongLutAt(C, t0v), k1 = fd_alongLutAt(C, t1v);
  if (u <= 0 || k0 == k1) { col[0] = lut[k0]; col[1] = lut[k0 + 1]; col[2] = lut[k0 + 2]; col[3] = lut[k0 + 3]; }
  else if (u >= 1) { col[0] = lut[k1]; col[1] = lut[k1 + 1]; col[2] = lut[k1 + 2]; col[3] = lut[k1 + 3]; }
  else { const fd_real c0[3] = { lut[k0], lut[k0 + 1], lut[k0 + 2] }, c1[3] = { lut[k1], lut[k1 + 1], lut[k1 + 2] }; fd_real mc[3];
    fd_mixColor(c0, c1, u, C->interp == FD_INTERP_STEP ? FD_INTERP_OKLAB : C->interp, mc);
    col[0] = (float)mc[0]; col[1] = (float)mc[1]; col[2] = (float)mc[2]; col[3] = (float)(lut[k0 + 3] + (lut[k1 + 3] - lut[k0 + 3]) * u); }
}

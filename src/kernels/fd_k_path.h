// Fuchidory - one contour's band, drawn per contour (trimming, dashes, colour along the line: docs/12): K4 (the band
// and each of its pixels' nearest point on the contour), K6 (feet) and K7 (visible pieces). One item per pixel q of the
// contour's window (kw wide): K4 decides membership and finds the nearest point; after K5 (fd_k_smooth.h) has smoothed
// the positions, K6 + K7 find the pixel's feet (D-66) where they are used, evaluate its pieces (D-65, D-66) and lay the
// result into the island's V / colour sums (A-9, D-57). The pixels of one contour's window never share an island
// pixel, so items do not race. fd::renderBorder runs these on the CPU over the band's pixels.
#pragma once
#include "fd_kdefs.h"
#include "fd_ktable.h"
#include "fd_kalong.h"

#define FD_MAXF 8   // feet per pixel (as many as the CPU kept)
#define FD_MAXE 4   // D-67: continued feet past strip ends kept per pixel (after the others, within FD_MAXF)
#define FD_FADE 2   // D-67: the width (work pixels) over which a strip fades out past its ends
#define FD_KCAND 64 // 'stack': candidate pieces gathered and sorted per pixel; more than this and every piece is tested
#define FD_CELL 8   // K6: candidate segments are listed per FD_CELL x FD_CELL pixels

typedef struct { fd_real s, g, t, bw; } FdFoot;                                  // path position, its rate, signed distance, weight
typedef struct { fd_real l0, l1, s0, s1, aS, aE, cF; int zero, isShort; } FdPiece; // the parts of fd::Piece that K7 reads
typedef struct { fd_real dd, d2v, s; } FdEvalR;

// the window: Kx0, Ky0 (its origin in the border buffer), kw; the island's: bx0, by0, mw; w0..w5: pixel -> work space,
// pixels counted from xo, yo (the CPU: Kx0, Ky0, the buffer's pixels; the GPU: 0, 0 and w4, w5 relative to an origin
// near the contour, for single precision); gx0 .. gny: the contour's segment grid (K4); cw, ch: K6 cells per window row, column; cellCap: 0 when the
// candidate segments per cell are CSR (cellStart), else each cell has cellCap slots from c x cellCap, cellN[c] used (-1:
// more than fit, every segment is a candidate)
#define FD_PATH_FIELDS(R, I) R(aaW) R(B) R(Dn) R(Df) R(lo) R(hi) R(reach) R(tauX) R(pMaxLen) R(pMaxCap) \
  R(xo) R(yo) R(w0) R(w1) R(w2) R(w3) R(w4) R(w5) R(gx0) R(gy0) R(gcell) I(gnx) I(gny) \
  I(round) I(squashStart) I(aa) I(stack) I(acc) I(blurPath) I(usePieces) I(np) I(kw) I(Kx0) I(Ky0) I(bx0) I(by0) I(mw) I(cw) I(ch) I(cellCap)
FD_PARAMS_STRUCT(FdPathP, FD_PATH_FIELDS)
#if !defined(__OPENCL_VERSION__)
FD_PARAMS_STRUCT_AS(FdPathPd, FD_PATH_FIELDS, FD_PARAM_RD) // the host's description (double), whatever the compiler
#endif

// per window pixel q: the band's rasterized edges (mMax, mMin or null), membership (memb, memb2 or null), label (lab: 0
// in the band, else -1), distance to the contour (dK), the nearest point's position (sRaw) and the smoothed one (sG, or
// null); per island pixel: base (read), V, V2 (or null) and the colour sums (or null). The contour's segment grid (CSR,
// K4), the candidate segments per cell (CSR, K6), the visible pieces, also in order of l0 (pOrd, pL0).
typedef struct {
  const FD_GLOBAL float* mMax; const FD_GLOBAL float* mMin; const FD_GLOBAL float* base;
  FD_GLOBAL float* memb; const FD_GLOBAL float* memb2; FD_GLOBAL int* lab; FD_GLOBAL float* dK; FD_GLOBAL fd_real* sRaw; const FD_GLOBAL fd_real* sG;
  const FD_GLOBAL int* gStart; const FD_GLOBAL int* gItems; const FD_GLOBAL int* cellStart; const FD_GLOBAL int* cellItems; const FD_GLOBAL int* cellN;
  const FD_GLOBAL FdPiece* pcs; const FD_GLOBAL int* pOrd; const FD_GLOBAL fd_real* pL0; const FD_GLOBAL float* lut;
  FD_GLOBAL float* V; FD_GLOBAL float* V2; FD_GLOBAL float* accR; FD_GLOBAL float* accG; FD_GLOBAL float* accB; FD_GLOBAL float* accA; FD_GLOBAL float* accW;
  const FD_GLOBAL double* wD; // FD_SINGLE: w0 .. w5 and the window's corner Kx0, Ky0 as the CPU has them (absolute, double)
} FdPathB;

// window pixel q: its island pixel, its work-space point, its K6 cell
FD_DEVICE int fd_pathGm(const FdPathP* P, int q) { return (P->Ky0 + q / P->kw - P->by0) * P->mw + (P->Kx0 + q % P->kw - P->bx0); }
FD_DEVICE void fd_pathXY(const FdPathP* P, int q, fd_real* qx, fd_real* qy) {
  const fd_real pxb = P->xo + (fd_real)(q % P->kw) + FD_R(0.5), pyb = P->yo + (fd_real)(q / P->kw) + FD_R(0.5);
  *qx = P->w0 * pxb + P->w2 * pyb + P->w4; *qy = P->w1 * pxb + P->w3 * pyb + P->w5;
}
FD_DEVICE int fd_pathCell(const FdPathP* P, int q) { return q / P->kw / FD_CELL * P->cw + q % P->kw / FD_CELL; }

// ---------------------------------------------------------------- K4: the band, and the nearest point on the contour
// membership: inside the band's edges and where the island's base shows. Returns 1 in the band.
FD_DEVICE int fd_k4_band(int q, const FdPathP* P, const FdPathB* b) {
  const float mv = b->mMax[q] * (b->mMin ? 1 - b->mMin[q] : 1); int in = 0;
  if (!(mv <= 0.0005f)) { const int gm = fd_pathGm(P, q); if (!(b->base[gm] <= 0.0005f)) in = 1; }
  b->memb[q] = in ? mv : 0; b->lab[q] = in ? 0 : -1; if (!in) { b->dK[q] = 0; b->sRaw[q] = 0; }
  return in;
}
// the nearest segment of the contour through its grid: the smallest squared distance, ties to the lowest index (the same
// answer as testing every segment; the same rings and stopping rule as fd::SegGrid::query)
FD_DEVICE void fd_k4_near(int q, const FdPathP* P, const FdTable* T, const FdPathB* b) {
  fd_real qx, qy; fd_pathXY(P, q, &qx, &qy);
  const FD_GLOBAL fd_real *Pt = T->pts, *U = T->u, *Ln = T->len; fd_real bestV = FD_INF, bal = 0; int bi = 0;
  const int cx = fd_clampi((int)fd_floor((qx - P->gx0) / P->gcell), 0, P->gnx - 1), cy = fd_clampi((int)fd_floor((qy - P->gy0) / P->gcell), 0, P->gny - 1);
  for (int r = 0; ; r++) {
    const int xa = cx - r, xb = cx + r, ya = cy - r, yb = cy + r;
    for (int y = ya; y <= yb; y++) { if (y < 0 || y >= P->gny) continue;
      const int edgeRow = y == ya || y == yb;
      for (int x = xa; x <= xb; x += edgeRow ? 1 : (xb - xa > 0 ? xb - xa : 1)) { if (x < 0 || x >= P->gnx) { if (!edgeRow && xb == xa) break; continue; }
        const int c = y * P->gnx + x;
        for (int it = b->gStart[c]; it < b->gStart[c + 1]; it++) { const int i = b->gItems[it];
          const fd_real rx = qx - Pt[2 * i], ry = qy - Pt[2 * i + 1]; fd_real al = rx * U[2 * i] + ry * U[2 * i + 1]; if (al < 0) al = 0; else if (al > Ln[i]) al = Ln[i];
          const fd_real ex = rx - U[2 * i] * al, ey = ry - U[2 * i + 1] * al, vv = ex * ex + ey * ey; if (vv < bestV || (vv == bestV && i < bi)) { bestV = vv; bi = i; bal = al; } } } }
    if (xa <= 0 && ya <= 0 && xb >= P->gnx - 1 && yb >= P->gny - 1) break;
    const fd_real bx0 = xa <= 0 ? -FD_HUGE : P->gx0 + xa * P->gcell, bx1 = xb >= P->gnx - 1 ? FD_HUGE : P->gx0 + (xb + 1) * P->gcell;
    const fd_real by0 = ya <= 0 ? -FD_HUGE : P->gy0 + ya * P->gcell, by1 = yb >= P->gny - 1 ? FD_HUGE : P->gy0 + (yb + 1) * P->gcell;
    const fd_real m = FD_SMIN(FD_SMIN(FD_SMIN(qx - bx0, bx1 - qx), qy - by0), by1 - qy);
    if (m > 0 && bestV < m * m) break;
  }
  b->dK[q] = (float)fd_sqrt(bestV); b->sRaw[q] = fd_posOnTable(T, bi, bal, qx, qy);
}

// the blur's band (memb2) of window pixel q, from its rasterized edges (a2 null: none)
FD_DEVICE void fd_k4_memb2(int q, const FD_GLOBAL float* a2, const FD_GLOBAL float* b2, FD_GLOBAL float* memb2) { memb2[q] = a2 ? a2[q] * (b2 ? 1 - b2[q] : 1) : 0; }

// ---------------------------------------------------------------- K6 cells (the GPU's): the candidate segments of cell c
// Every segment, in index order, whose band strip or corner can hold one of the cell's pixels (conservatively: the same
// test the CPU applies to the segments its grid search found, so a superset of the CPU's list; the per-pixel tests decide).
// used: the cells that hold band pixels (others get none). Up to cellCap segments, else cellN = -1 (all are candidates).
FD_DEVICE void fd_k6_cell(int c, const FdPathP* P, const FdTable* T, const FD_GLOBAL int* used, FD_GLOBAL int* cellN, FD_GLOBAL int* cellItems) {
  if (!used[c]) { cellN[c] = 0; return; }
  const int cx = c % P->cw, cy = c / P->cw; const fd_real aaW = P->aaW, Rc = FD_CELL * aaW, lo = P->lo, hi = P->hi, reach = P->reach;
  const fd_real pxb = P->xo + cx * FD_CELL + FD_CELL / FD_R(2.0), pyb = P->yo + cy * FD_CELL + FD_CELL / FD_R(2.0);
  const fd_real ccx = P->w0 * pxb + P->w2 * pyb + P->w4, ccy = P->w1 * pxb + P->w3 * pyb + P->w5;
  const FD_GLOBAL fd_real *Pt = T->pts, *U = T->u, *Ln = T->len; const int n = T->n; int m = 0;
  for (int i = 0; i < n; i++) {
    const fd_real rx = ccx - Pt[2 * i], ry = ccy - Pt[2 * i + 1], al = rx * U[2 * i] + ry * U[2 * i + 1], t = rx * T->nr[2 * i] + ry * T->nr[2 * i + 1];
    const int strip = al > -Rc && al < Ln[i] + Rc && t >= lo - 2 * aaW - Rc && t <= hi + 2 * aaW + Rc;
    const int pv = (i - 1 + n) % n; const int fan = rx * U[2 * pv] + ry * U[2 * pv + 1] > -Rc && al < Rc && fd_hyp(rx, ry) <= reach + Rc;
    if (!strip && !fan) continue;
    if (m == P->cellCap) { cellN[c] = -1; return; }
    cellItems[c * P->cellCap + m++] = i; }
  cellN[c] = m;
}

// ---------------------------------------------------------------- K6: the feet of band pixel q
// D-66: the contour points whose part of the border covers this pixel ("feet": the perpendicular foot on a segment, or a
// corner the pixel lies round), each with its path position, the position's rate of change per work unit and the
// pixel's signed distance from it. Where parts of the contour lie closer together than the border is wide (narrow gaps,
// small holes) a pixel has several; trimming and dashes draw it if any of them is visible, as overlapping strokes do.
FD_DEVICE void fd_footPush(FdFoot* F, int* nf, int* inear, fd_real* dnear, fd_real s, fd_real g, fd_real t, fd_real d) {
  if (*nf < FD_MAXF) { F[*nf].s = s; F[*nf].g = g; F[*nf].t = t; F[*nf].bw = 0; if (d < *dnear) { *dnear = d; *inear = *nf; } (*nf)++; }
}
#if FD_SINGLE
// The pixel's point and a segment's projection in double, by the CPU's expressions and rounding (fd_pathXY, fd_feet):
// where single precision lies too close to a segment's end to tell which side the pixel is on, the GPU asks these, so
// it takes the CPU's side (fonts put pixel centres exactly on segment ends, and a foot there can switch a whole pixel).
FD_DEVICE void fd_pathXYD(const FdPathP* P, const FdPathB* b, int q, double* qx, double* qy) {
  const double pxb = FD_DADD(FD_DADD(b->wD[6], (double)(q % P->kw)), 0.5), pyb = FD_DADD(FD_DADD(b->wD[7], (double)(q / P->kw)), 0.5);
  *qx = FD_DADD(FD_DADD(FD_DMUL(b->wD[0], pxb), FD_DMUL(b->wD[2], pyb)), b->wD[4]); *qy = FD_DADD(FD_DADD(FD_DMUL(b->wD[1], pxb), FD_DMUL(b->wD[3], pyb)), b->wD[5]);
}
FD_DEVICE double fd_alongD(const FdTable* T, int i, double qx, double qy) { // (q - P_i) . u_i
  return FD_DADD(FD_DMUL(FD_DSUB(qx, T->ptsD[2 * i]), T->uD[2 * i]), FD_DMUL(FD_DSUB(qy, T->ptsD[2 * i + 1]), T->uD[2 * i + 1]));
}
#endif
// where the pixel lies along segment j: before its start (*before), short of its end (*shortOfEnd); the same tests as the
// strip's own (on the GPU made again in double near either end, as in fd_feet)
typedef struct { fd_real tol; int haveD; double qxD, qyD; } FdPrec;
FD_DEVICE void fd_alongSides(const FdPathP* P, const FdTable* T, const FdPathB* b, int q, int j, fd_real qx, fd_real qy, FdPrec* pr, int* before, int* shortOfEnd) {
  const fd_real a = (qx - T->pts[2 * j]) * T->u[2 * j] + (qy - T->pts[2 * j + 1]) * T->u[2 * j + 1];
  *before = a < 0; *shortOfEnd = a < T->len[j];
#if FD_SINGLE
  if (fd_fabs(a) <= pr->tol || fd_fabs(a - T->len[j]) <= pr->tol) { if (!pr->haveD) { fd_pathXYD(P, b, q, &pr->qxD, &pr->qyD); pr->haveD = 1; }
    const double aD = fd_alongD(T, j, pr->qxD, pr->qyD); *before = aD < 0; *shortOfEnd = aD < T->lenD[j]; }
#endif
}
// D-67: does the contour carry the border on past this end of segment i (atEnd: its end, else its start) for this pixel?
// Past the end: the corner's fan (the pixel before the next segment's start) or the next segment's strip (short of its
// end), with the pixel within their reach. Past the start, the same with the previous segment.
FD_DEVICE int fd_carriedOn(const FdPathP* P, const FdTable* T, const FdPathB* b, int q, int i, int atEnd, fd_real qx, fd_real qy, FdPrec* pr) {
  const int n = T->n; const fd_real lo = P->lo, hi = P->hi, reach = P->reach, aaW = P->aaW;
  const int j = atEnd ? (i + 1) % n : (i - 1 + n) % n; int before, shortOfEnd; fd_alongSides(P, T, b, q, j, qx, qy, pr, &before, &shortOfEnd);
  int fan, strip;
  if (atEnd) { fan = before; strip = !before && shortOfEnd; } else { fan = !shortOfEnd; strip = !before && shortOfEnd; }
  if (fan) { const int v = atEnd ? j : i, pa = (v - 1 + n) % n; const fd_real rx = qx - T->pts[2 * v], ry = qy - T->pts[2 * v + 1], d = fd_hyp(rx, ry);
    const fd_real t = (rx * (T->nr[2 * pa] + T->nr[2 * v]) + ry * (T->nr[2 * pa + 1] + T->nr[2 * v + 1]) >= 0 ? 1 : -1) * d;
    return d <= reach && t >= lo - 2 * aaW && t <= hi + 2 * aaW; }
  if (strip) { const fd_real t = (qx - T->pts[2 * j]) * T->nr[2 * j] + (qy - T->pts[2 * j + 1]) * T->nr[2 * j + 1];
    return fd_fabs(t) <= reach && t >= lo - 2 * aaW && t <= hi + 2 * aaW; }
  return 0;
}
FD_DEVICE int fd_feet(int q, const FdPathP* P, const FdTable* T, const FdPathB* b, FdFoot* F) {
  fd_real qx, qy; fd_pathXY(P, q, &qx, &qy); int nf = 0, inear = -1, ne = 0; fd_real dnear = FD_INF; FdFoot E[FD_MAXE];
  const FD_GLOBAL fd_real *Pt = T->pts, *U = T->u, *Ln = T->len; const int n = T->n; const fd_real lo = P->lo, hi = P->hi, reach = P->reach, aaW = P->aaW;
  const int c = fd_pathCell(P, q); int it0, it1, all = 0;
  if (!P->cellCap) { it0 = b->cellStart[c]; it1 = b->cellStart[c + 1]; } else if (b->cellN[c] < 0) { it0 = 0; it1 = n; all = 1; } else { it0 = c * P->cellCap; it1 = it0 + b->cellN[c]; }
  // FD_SINGLE: how far single precision can be off in a projection here (coordinates are relative to the contour, so this
  // is small), and the pixel in double once it is needed
  FdPrec pr; pr.tol = FD_R(4e-6) * (fd_fabs(qx) + fd_fabs(qy) + 64); pr.haveD = 0; pr.qxD = 0; pr.qyD = 0;
  for (int it = it0; it < it1; it++) { const int i = all ? it : b->cellItems[it];
    const fd_real rx = qx - Pt[2 * i], ry = qy - Pt[2 * i + 1];
    { fd_real al = rx * U[2 * i] + ry * U[2 * i + 1]; al = al < 0 ? 0 : al > Ln[i] ? Ln[i] : al; if (fd_hyp(rx - U[2 * i] * al, ry - U[2 * i + 1] * al) > reach) continue; }
    const fd_real al = rx * U[2 * i] + ry * U[2 * i + 1];
    { // the corner at the start of segment i, when the pixel lies round it: past the end of the previous segment and
      // before the start of this one, by the very expressions their own tests use (so every point is in exactly one)
      const int pv = (i - 1 + n) % n; const fd_real e0 = (qx - Pt[2 * pv]) * U[2 * pv] + (qy - Pt[2 * pv + 1]) * U[2 * pv + 1] - Ln[pv], e1 = al;
      int corner = e0 >= 0 && e1 < 0;
#if FD_SINGLE
      if (fd_fabs(e0) <= pr.tol || fd_fabs(e1) <= pr.tol) { if (!pr.haveD) { fd_pathXYD(P, b, q, &pr.qxD, &pr.qyD); pr.haveD = 1; }
        corner = FD_DSUB(fd_alongD(T, pv, pr.qxD, pr.qyD), T->lenD[pv]) >= 0 && fd_alongD(T, i, pr.qxD, pr.qyD) < 0; }
#endif
      if (corner) { const fd_real d = fd_hyp(rx, ry), side = rx * (T->nr[2 * pv] + T->nr[2 * i]) + ry * (T->nr[2 * pv + 1] + T->nr[2 * i + 1]) >= 0 ? 1 : -1, t = side * d;
        if (d <= reach && t >= lo - 2 * aaW && t <= hi + 2 * aaW) fd_footPush(F, &nf, &inear, &dnear, fd_posOnTable(T, i, 0, qx, qy), T->arc[i] > 0 ? T->aD / FD_SMAX(FD_R(1e-9), d) : 0, t, d); } }
    int strip = al >= 0 && al < Ln[i];
#if FD_SINGLE
    if (fd_fabs(al) <= pr.tol || fd_fabs(al - Ln[i]) <= pr.tol) { if (!pr.haveD) { fd_pathXYD(P, b, q, &pr.qxD, &pr.qyD); pr.haveD = 1; }
      const double aD = fd_alongD(T, i, pr.qxD, pr.qyD); strip = aD >= 0 && aD < T->lenD[i]; }
#endif
    if (strip) { const fd_real t = rx * T->nr[2 * i] + ry * T->nr[2 * i + 1], d = fd_fabs(t);
      // short of where the centreline's straight part starts or ends (round an inner corner): the corner's position
      if (d <= reach && t >= lo - 2 * aaW && t <= hi + 2 * aaW) { const fd_real x = al - T->sh[i];
#if FD_SINGLE // (past the straight part: its end as the CPU sums it, so a corner exactly at a piece's end stays exactly there)
        const fd_real s = !(x < T->c[i]) ? T->Send[i] : T->Sseg[i] + FD_CLAMP(x, FD_R(0), T->c[i]);
#else
        const fd_real s = T->Sseg[i] + FD_CLAMP(x, FD_R(0), T->c[i]);
#endif
        int inner = x > 0 && x < T->c[i]; // (on the straight part: the position moves with the pixel)
#if FD_SINGLE
        if (fd_fabs(x) <= pr.tol || fd_fabs(x - T->c[i]) <= pr.tol) { if (!pr.haveD) { fd_pathXYD(P, b, q, &pr.qxD, &pr.qyD); pr.haveD = 1; }
          const double xD = FD_DSUB(fd_alongD(T, i, pr.qxD, pr.qyD), T->shD[i]); inner = xD > 0 && xD < T->cD[i]; }
#endif
        fd_footPush(F, &nf, &inear, &dnear, s, inner ? 1 : 0, t, d); } }
    else { // D-67: within FD_FADE work pixels past either end of the strip, the foot as if the strip went on, fading out over
      // that width (where nothing else of the contour carries on, the strip's end no longer cuts the border off sharply)
      const int atEnd = al >= 0; const fd_real ov = atEnd ? al - Ln[i] : -al;
      if (ov < FD_FADE * aaW && ne < FD_MAXE) { const fd_real t = rx * T->nr[2 * i] + ry * T->nr[2 * i + 1], d = fd_fabs(t);
        if (d <= reach && t >= lo - 2 * aaW && t <= hi + 2 * aaW && !fd_carriedOn(P, T, b, q, i, atEnd, qx, qy, &pr)) {
          // the position goes on as it was at that end: along the straight part, or held at the corner (an inner corner's shade)
          const int straight = T->c[i] > 0 && T->sh[atEnd ? (i + 1) % n : i] == 0;
#if FD_SINGLE
          const fd_real held = atEnd ? T->Send[i] : T->Sseg[i];
#else
          const fd_real held = atEnd ? T->Sseg[i] + T->c[i] : T->Sseg[i];
#endif
          E[ne].s = straight ? T->Sseg[i] + (al - T->sh[i]) : held; E[ne].g = straight ? 1 : 0; E[ne].t = t; E[ne].bw = 1 - ov / (FD_FADE * aaW); ne++; } } }
  }
  if (nf == 0) { F[0].s = b->sRaw[q]; F[0].g = 1; F[0].t = T->Dc; F[0].bw = 1; nf = 1; }
  else for (int f = 0; f < nf; f++) F[f].bw = f == inear ? 1 : FD_CLAMP(FD_R(0.5) + FD_SMIN(F[f].t - lo, hi - F[f].t) / aaW, FD_R(0), FD_R(1));
  // the continued feet after the others (never the nearest; their weight is the fade times the band's)
  for (int k = 0; k < ne && nf < FD_MAXF; k++) { F[nf] = E[k]; F[nf].bw = E[k].bw * FD_CLAMP(FD_R(0.5) + FD_SMIN(E[k].t - lo, hi - E[k].t) / aaW, FD_R(0), FD_R(1)); nf++; }
  return nf;
}

// ---------------------------------------------------------------- K7: one visible piece seen from one foot
FD_DEVICE fd_real fd_shortS(const FdPathP* P, const FD_GLOBAL FdPiece* iv, fd_real len, fd_real x) {
  const fd_real xb = P->squashStart ? iv->cF : len - iv->cF;
  const fd_real fd = FD_SMIN(FD_R(1.0), iv->cF / P->aaW); const int inShell = P->squashStart ? x < xb : x > xb;
  return iv->l0 + (x < xb ? (inShell ? len / 2 + (x / FD_SMAX(FD_R(1e-9), xb) - 1) * len / 2 * fd : x / FD_SMAX(FD_R(1e-9), xb) * len / 2)
    : (inShell ? len / 2 + (x - xb) / FD_SMAX(FD_R(1e-9), len - xb) * len / 2 * fd : len / 2 + (x - xb) / FD_SMAX(FD_R(1e-9), len - xb) * len / 2));
}
FD_DEVICE fd_real fd_capDist(fd_real along, fd_real perp, fd_real r, fd_real gi, fd_real depth) {
  const fd_real dpt = FD_SMAX(FD_R(1e-9), depth), u = along / dpt, v = perp / r, rho = fd_hyp(u, v);
  const fd_real gr = fd_hyp(u * gi / dpt, v / r) / FD_SMAX(FD_R(1e-9), rho); return (rho - 1) / FD_SMAX(FD_R(1e-12), gr);
}
// D-65, D-66: only the position along the path is cut; across the border its shape is the band's own (the same as with
// nothing trimmed). s, g: the foot's path position and its rate of change per work unit, t: the pixel's signed distance
// from the foot, sc: the position the colour uses inside the piece. 0: nothing of the piece shows here.
FD_DEVICE int fd_evalPiece(const FdPathP* P, const FdTable* T, const FD_GLOBAL FdPiece* iv, fd_real s, fd_real g, fd_real t, fd_real sc, FdEvalR* R) {
  const fd_real L = T->L, aaW = P->aaW, B = P->B, Dn = P->Dn, Df = P->Df; fd_real sk = s, bo = FD_INF;
  for (int k = -1; k <= 1; k++) { const fd_real x = s + k * L, o = x < iv->l0 ? iv->l0 - x : x > iv->l1 ? x - iv->l1 : 0; if (o < bo) { bo = o; sk = x; } }
  const fd_real gi = FD_SMAX(g, FD_R(1e-12)), len = iv->l1 - iv->l0, dout = FD_SMAX(iv->l0 - sk, sk - iv->l1);
  // past a piece by this much nothing of it shows (its edge, and its blur edge, would be at least half a pixel away):
  // butt / square ends at dout / g; a round cap, flattened across, at no less than dout x (the band's narrower half) / depth
  { const fd_real lim = FD_R(0.5) * aaW;
    if (dout / gi >= lim && (!P->round || dout * FD_SMIN(fd_fabs(T->Dc - Dn), fd_fabs(Df - T->Dc)) / FD_SMAX(FD_R(1e-9), FD_SMAX(iv->aS, iv->aE)) >= lim)) return 0; }
  if (!P->round) {
    R->dd = dout / gi; R->d2v = R->dd + B / 2;
    R->s = iv->isShort ? fd_shortS(P, iv, len, FD_CLAMP(sk - iv->l0, FD_R(0), len)) : dout <= 0 ? sc : FD_CLAMP(sk, iv->l0, iv->l1); return 1; }
  if (!iv->zero && sk >= iv->s0 && sk <= iv->s1) { R->dd = R->d2v = -FD_INF; R->s = iv->isShort ? fd_shortS(P, iv, len, FD_CLAMP(sk - iv->l0, FD_R(0), len)) : sc; return 1; }
  // the cap is a half ellipse in the band's own frame: along the path (past the end, measured on the centreline) and
  // across it (from the centreline, scaled to this side's half of the band), so it follows the band round corners and
  // reaches its edges; its signed distance is the ellipse function over its rate of change
  const int at = sk < (iv->s0 + iv->s1) / 2 ? -1 : 1; const fd_real cD = T->Dc;
  const fd_real r = FD_SMAX(FD_R(1e-6), (t - cD) * (Df - cD) >= 0 ? fd_fabs(Df - cD) : fd_fabs(cD - Dn));
  const fd_real along = at < 0 ? iv->s0 - sk : sk - iv->s1, perp = fd_fabs(t - cD), ab = at < 0 ? iv->aS : iv->aE, a2 = ab - B / 2;
  R->dd = fd_capDist(along, perp, r, gi, ab);
  R->d2v = a2 > FD_R(1e-6) ? fd_capDist(along, perp, r, gi, a2) : (along - a2) / gi;
  R->s = iv->isShort ? fd_shortS(P, iv, len, FD_CLAMP(len / 2 + (at < 0 ? -along : along), FD_R(0), len)) : FD_CLAMP(at < 0 ? iv->l0 + ab - along : iv->l1 - ab + along, iv->l0, iv->l1);
  return 1;
}

// ---------------------------------------------------------------- the pieces that can reach a foot (pruning only)
// The reach past an end that fd_evalPiece keeps, as a position distance; every piece when that covers the loop.
FD_DEVICE fd_real fd_nearM(const FdPathP* P, const FdTable* T, fd_real gv) {
  return FD_R(0.5) * P->aaW * FD_SMAX(FD_SMAX(gv, FD_R(1e-12)), P->round ? P->pMaxCap / FD_SMAX(FD_R(1e-9), FD_SMIN(fd_fabs(T->Dc - P->Dn), fd_fabs(P->Df - T->Dc))) : FD_R(0.0)) + FD_R(1e-6);
}
FD_DEVICE int fd_nearAll(const FdPathP* P, const FdTable* T, fd_real M) { return 2 * (M + P->pMaxLen) >= T->L; }
// the first j with pL0[j] >= a (std::lower_bound)
FD_DEVICE int fd_lowerBound(const FD_GLOBAL fd_real* v, int n, fd_real a) { int lo = 0, hi = n; while (lo < hi) { const int m = (lo + hi) >> 1; if (v[m] < a) lo = m + 1; else hi = m; } return lo; }
// piece i is near the foot at sv (with margin M) when, for one of the loop's turns, l0 lies in [x - M - maxLen, x + M] and l1 >= x - M
FD_DEVICE int fd_isNear(const FdPathP* P, const FdTable* T, const FD_GLOBAL FdPiece* iv, fd_real sv, fd_real M) {
  for (int t = -1; t <= 1; t++) { const fd_real x = sv + t * T->L, a2 = x - M - P->pMaxLen, b2 = x + M; if (iv->l0 >= a2 && iv->l0 <= b2 && iv->l1 >= x - M) return 1; }
  return 0;
}

// D-70: two pieces do not overlap along the path (on any turn of the loop). Ends that meet count as apart: their positions
// come from sums that may differ in the last bits (and are single precision on the GPU), so 0.01 of overlap is allowed.
FD_DEVICE int fd_piecesApart(const FdTable* T, const FD_GLOBAL FdPiece* a, const FD_GLOBAL FdPiece* b) {
  for (int k = -1; k <= 1; k++) { const fd_real o = k * T->L; if (b->l0 + o < a->l1 - FD_R(0.01) && a->l0 < b->l1 + o - FD_R(0.01)) return 0; }
  return 1;
}

// ---------------------------------------------------------------- laying a pixel's coverage into the island
FD_DEVICE fd_real fd_tcOf(const FdPathP* P, fd_real dd) { return P->aa ? FD_CLAMP(FD_R(0.5) - dd / P->aaW, FD_R(0), FD_R(1)) : (dd < 0 ? FD_R(1.0) : FD_R(0.0)); }
// 'blend' (D-57): the strongest piece, colours weighted by coverage and nearness
FD_DEVICE void fd_put(const FdPathP* P, const FdPathB* b, int gm, int q, fd_real vis, const float* col) {
  if (vis <= FD_R(0.0005)) return; if (vis > b->V[gm]) b->V[gm] = (float)vis;
  const fd_real w = vis * fd_exp(-b->dK[q] / P->tauX);
  if (col) { b->accR[gm] += (float)(col[0] * col[3] * w); b->accG[gm] += (float)(col[1] * col[3] * w); b->accB[gm] += (float)(col[2] * col[3] * w); b->accA[gm] += (float)(col[3] * w); b->accW[gm] += (float)w; }
}
// 'stack' (D-57): over what is there
FD_DEVICE void fd_layer(const FdPathB* b, int gm, fd_real v, const float* col) {
  b->V[gm] = (float)(v + b->V[gm] * (1 - v));
  if (col) { b->accR[gm] = (float)(col[0] * col[3] * v + b->accR[gm] * (1 - v)); b->accG[gm] = (float)(col[1] * col[3] * v + b->accG[gm] * (1 - v)); b->accB[gm] = (float)(col[2] * col[3] * v + b->accB[gm] * (1 - v));
    b->accA[gm] = (float)(col[3] * v + b->accA[gm] * (1 - v)); b->accW[gm] = (float)(v + b->accW[gm] * (1 - v)); }
}

// 'stack': one piece over the earlier ones; it covers the pixel as much as its best foot does.
// D-70: pieces laid one after another that meet along the path (seen from the same foot, not overlapping) cover parts of
// the pixel side by side, not one over the other: they are summed into one layer (coverage and colour), which then goes
// over what is there. Laid one over the other, two ends that meet (dashes with no gap) left 0.5 + 0.5 x 0.5 = 0.75 there:
// a seam. A layer of one piece is laid exactly as before.
typedef struct { int pi, foot, n; fd_real v, r, g, bl, a, v1; float col1[4]; } FdStackLayer; // pi: the last piece summed into it (-1: none)
FD_DEVICE void fd_stackFlush(const FdPathP* P, const FdPathB* b, int gm, FdStackLayer* G) {
  if (G->pi < 0) return; G->pi = -1;
  if (G->n == 1) { fd_layer(b, gm, G->v1, P->acc ? G->col1 : 0); return; } // (one piece: the same expression as before, to the bit)
  fd_real v = G->v, r = G->r, g = G->g, bl = G->bl, a = G->a;
  if (v > 1) { r /= v; g /= v; bl /= v; a /= v; v = 1; } // (a sum of ramps that meet can pass 1 by rounding)
  b->V[gm] = (float)(v + b->V[gm] * (1 - v));
  if (P->acc) { b->accR[gm] = (float)(r + b->accR[gm] * (1 - v)); b->accG[gm] = (float)(g + b->accG[gm] * (1 - v)); b->accB[gm] = (float)(bl + b->accB[gm] * (1 - v));
    b->accA[gm] = (float)(a + b->accA[gm] * (1 - v)); b->accW[gm] = (float)(v + b->accW[gm] * (1 - v)); }
}
FD_DEVICE void fd_stackPiece(const FdPathP* P, const FdTable* T, const FdAlongP* C, const FdPathB* b, int pi, const FdFoot* F, int nf, fd_real sc, fd_real mv, int q, int gm, FdStackLayer* G) {
  fd_real v = 0, v2 = 0, sv = 0; int bf = -1;
  for (int f = 0; f < nf; f++) { FdEvalR e; if (!fd_evalPiece(P, T, b->pcs + pi, F[f].s, F[f].g, F[f].t, sc, &e)) continue;
    const fd_real c1 = F[f].bw * fd_tcOf(P, e.dd); if (c1 > v) { v = c1; sv = e.s; bf = f; }
    if (P->blurPath) v2 = FD_SMAX(v2, F[f].bw * FD_CLAMP(FD_R(0.5) - e.d2v / P->aaW, FD_R(0), FD_R(1))); }
  if (P->blurPath) { const float w2 = (float)(b->memb2[q] * v2); if (w2 > b->V2[gm]) b->V2[gm] = w2; }
  const fd_real lv = mv * v;
  if (lv > FD_R(0.0005)) { float col[4]; if (P->acc) fd_colAlong(C, b->lut, sv, col);
    if (!(G->pi >= 0 && G->foot == bf && fd_piecesApart(T, b->pcs + G->pi, b->pcs + pi))) { fd_stackFlush(P, b, gm, G); G->v = 0; G->r = G->g = G->bl = G->a = 0; G->n = 0; }
    if (G->n == 0) { G->v1 = lv; for (int k = 0; k < 4; k++) G->col1[k] = P->acc ? col[k] : 0.0f; }
    G->n++; G->v += lv; if (P->acc) { G->r += col[0] * col[3] * lv; G->g += col[1] * col[3] * lv; G->bl += col[2] * col[3] * lv; G->a += col[3] * lv; }
    G->pi = pi; G->foot = bf; }
}

// ---------------------------------------------------------------- K6 + K7 for window pixel q (nothing outside the band)
FD_DEVICE void fd_k67_item(int q, const FdPathP* P, const FdTable* T, const FdAlongP* C, const FdPathB* b) {
  const fd_real mv = b->memb[q]; if (mv <= 0) return;
  const int gm = fd_pathGm(P, q);
  float col[4];
  if (!P->usePieces) {
    if (b->V2) { const float v2 = b->memb2[q]; if (v2 > b->V2[gm]) b->V2[gm] = v2; }
    if (P->acc) fd_colAlong(C, b->lut, b->sG[q], col);
    if (P->stack) fd_layer(b, gm, mv, P->acc ? col : 0); else fd_put(P, b, gm, q, mv, P->acc ? col : 0);
    return;
  }
  FdFoot F[FD_MAXF]; const int nf = fd_feet(q, P, T, b, F);
  const fd_real sc = b->sG ? b->sG[q] : b->sRaw[q]; const int np = P->np;
  if (P->stack) { // D-57: the pieces near any foot, in their own order
    int cand[FD_KCAND]; int nc = 0, all = 0;
    for (int f = 0; f < nf && !all; f++) { const fd_real M = fd_nearM(P, T, F[f].g);
      if (fd_nearAll(P, T, M)) { all = 1; break; }
      for (int t = -1; t <= 1 && !all; t++) { const fd_real x = F[f].s + t * T->L, a2 = x - M - P->pMaxLen, b2 = x + M;
        for (int j = fd_lowerBound(b->pL0, np, a2); j < np && b->pL0[j] <= b2; j++) { const int pi = b->pOrd[j]; if (!(b->pcs[pi].l1 >= x - M)) continue;
          int dup = 0; for (int c = 0; c < nc; c++) if (cand[c] == pi) { dup = 1; break; }
          if (dup) continue; if (nc == FD_KCAND) { all = 2; break; } cand[nc++] = pi; } } }
    FdStackLayer G; G.pi = -1; G.foot = -1; G.n = 0; G.v = G.r = G.g = G.bl = G.a = G.v1 = 0;
    if (all == 1) { for (int pi = 0; pi < np; pi++) fd_stackPiece(P, T, C, b, pi, F, nf, sc, mv, q, gm, &G); }
    else if (all == 2) { for (int pi = 0; pi < np; pi++) { int nr = 0;
                           for (int f = 0; f < nf && !nr; f++) { const fd_real M = fd_nearM(P, T, F[f].g); nr = fd_nearAll(P, T, M) || fd_isNear(P, T, b->pcs + pi, F[f].s, M); }
                           if (nr) fd_stackPiece(P, T, C, b, pi, F, nf, sc, mv, q, gm, &G); } }
    else { for (int i = 1; i < nc; i++) { const int v = cand[i]; int j = i - 1; while (j >= 0 && cand[j] > v) { cand[j + 1] = cand[j]; j--; } cand[j + 1] = v; }
           for (int c = 0; c < nc; c++) fd_stackPiece(P, T, C, b, cand[c], F, nf, sc, mv, q, gm, &G); }
    fd_stackFlush(P, b, gm, &G);
    return;
  }
  // 'blend': per foot the nearest piece (ties: the lowest index), then the best foot.
  // D-70: the runner-up piece adds its coverage when the two do not overlap along the path. Two pieces that meet (dashes
  // with no gap) are then one stroke, without a seam where their ends' edges cross (each alone covers that pixel half);
  // with a gap g the two ends' ramps add up to 1 - g / aaW, as the gap's area. Overlapping pieces (caps reaching into a
  // small gap) keep the larger coverage, as before.
  fd_real cov = 0, cov2 = 0, bestS = 0; int any = 0;
  for (int f = 0; f < nf; f++) { fd_real best = FD_INF, best2 = FD_INF, bs = 0, sec = FD_INF, sec2 = FD_INF; int bi = -1, si = -1, b2i = -1, s2i = -1;
    const fd_real M = fd_nearM(P, T, F[f].g); const int all = fd_nearAll(P, T, M);
    for (int t = all ? 1 : -1; t <= 1; t++) { const fd_real x = F[f].s + t * T->L, a2 = x - M - P->pMaxLen, b2 = x + M;
      for (int j = all ? 0 : fd_lowerBound(b->pL0, np, a2); j < np && (all || b->pL0[j] <= b2); j++) { const int pi = all ? j : b->pOrd[j]; if (!all && !(b->pcs[pi].l1 >= x - M)) continue;
        FdEvalR e; if (!fd_evalPiece(P, T, b->pcs + pi, F[f].s, F[f].g, F[f].t, sc, &e)) continue;
        if (e.dd < best || (e.dd == best && bi >= 0 && pi < bi)) { sec = best; si = bi; best = e.dd; bs = e.s; bi = pi; }
        else if (e.dd < sec || (e.dd == sec && si >= 0 && pi < si)) { sec = e.dd; si = pi; }
        if (e.d2v < best2 || (e.d2v == best2 && b2i >= 0 && pi < b2i)) { sec2 = best2; s2i = b2i; best2 = e.d2v; b2i = pi; }
        else if (e.d2v < sec2 || (e.d2v == sec2 && s2i >= 0 && pi < s2i)) { sec2 = e.d2v; s2i = pi; } } }
    if (best == FD_INF) continue;
    fd_real t1 = fd_tcOf(P, best); if (si >= 0 && fd_piecesApart(T, b->pcs + bi, b->pcs + si)) t1 = FD_SMIN(FD_R(1.0), t1 + fd_tcOf(P, sec));
    fd_real t2 = FD_CLAMP(FD_R(0.5) - best2 / P->aaW, FD_R(0), FD_R(1));
    if (s2i >= 0 && fd_piecesApart(T, b->pcs + b2i, b->pcs + s2i)) t2 = FD_SMIN(FD_R(1.0), t2 + FD_CLAMP(FD_R(0.5) - sec2 / P->aaW, FD_R(0), FD_R(1)));
    const fd_real c1 = F[f].bw * t1; if (!any || c1 > cov) { cov = c1; bestS = bs; any = 1; }
    cov2 = FD_SMAX(cov2, F[f].bw * t2); }
  if (b->V2) { const float v2 = (float)(b->memb2[q] * (P->blurPath ? cov2 : 1)); if (v2 > b->V2[gm]) b->V2[gm] = v2; }
  if (P->acc && any) fd_colAlong(C, b->lut, bestS, col);
  fd_put(P, b, gm, q, mv * cov, P->acc && any ? col : 0);
}

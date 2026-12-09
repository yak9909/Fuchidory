// Fuchidory - K2: exact-area polygon coverage (signed-area accumulation, as in font-rs / stb_truetype v2), one row per
// item. The host clips the polygon's edges to the window's columns (pieces), sorts them into the rows they cross (CSR,
// in edge order) and each row adds its pieces' exact signed areas to its own accumulation row, then a running sum gives
// the winding-weighted coverage. Always double precision, also on the GPU (the edges' rounding decides the border's
// shape; the work is small: pieces x rows crossed), so every backend gives the same coverage.
#pragma once
#include "fd_kdefs.h"

// one row of one piece (x0, y0) -> (x1, y1) in window pixels: its exact signed area into acc (stride w + 2)
FD_DEVICE void fd_rasterPieceRow(double x0, double y0, double x1, double y1, int y, int w, FD_GLOBAL float* acc) {
  if (fabs(y0 - y1) <= 1e-12) return;
  double dir = 1; if (y0 > y1) { const double tx = x0; x0 = x1; x1 = tx; const double ty = y0; y0 = y1; y1 = ty; dir = -1; }
  const double yt = y > y0 ? (double)y : y0, yb = (double)(y + 1) < y1 ? (double)(y + 1) : y1; if (yb <= yt) return;
  const double dxdy = (x1 - x0) / (y1 - y0), dy = yb - yt;
  const double x = x0 + dxdy * (yt - y0), xnext = x0 + dxdy * (yb - y0), d = dy * dir; // the edge's x where it enters and leaves the row
  double xa = x < xnext ? x : xnext, xb = x < xnext ? xnext : x;
  xa = xa < 0 ? 0 : xa > w ? (double)w : xa; xb = xb < 0 ? 0 : xb > w ? (double)w : xb;
  const double xaf = floor(xa); const int xai = (int)xaf; const double xbc = ceil(xb); const int xbi = (int)xbc;
  if (xbi <= xai + 1) {
    const double xmf = 0.5 * (xa + xb) - xaf;
    acc[xai] += (float)(d - d * xmf); acc[xai + 1] += (float)(d * xmf);
  } else {
    const double s = 1.0 / (xb - xa), xa0 = xa - xaf, a0 = 0.5 * s * (1 - xa0) * (1 - xa0), xb1 = xb - xbc + 1, am = 0.5 * s * xb1 * xb1;
    acc[xai] += (float)(d * a0);
    if (xbi == xai + 2) acc[xai + 1] += (float)(d * (1 - a0 - am));
    else {
      const double a1 = s * (1.5 - xa0); acc[xai + 1] += (float)(d * (a1 - a0));
      for (int xi = xai + 2; xi < xbi - 1; xi++) acc[xi] += (float)(d * s);
      const double a2 = a1 + (xbi - xai - 3) * s; acc[xbi - 1] += (float)(d * (1 - a2 - am));
    }
    acc[xbi] += (float)(d * am);
  }
}

// row y: its pieces (rowStart / rowItems into pieces: x0, y0, x1, y1 each), accumulated in acc (this row's w + 2 floats,
// cleared here), then the running sum into out (this row's w coverages)
FD_DEVICE void fd_k2_row(int y, int w, const FD_GLOBAL double* pieces, const FD_GLOBAL int* rowStart, const FD_GLOBAL int* rowItems,
                         FD_GLOBAL float* acc, FD_GLOBAL float* out) {
  for (int x = 0; x < w + 2; x++) acc[x] = 0;
  for (int k = rowStart[y]; k < rowStart[y + 1]; k++) { const int p = rowItems[k];
    fd_rasterPieceRow(pieces[4 * p], pieces[4 * p + 1], pieces[4 * p + 2], pieces[4 * p + 3], y, w, acc); }
  double a = 0; // each row's contributions sum to zero
  for (int x = 0; x < w; x++) { a += acc[x]; const double c = fabs(a); out[x] = (float)(c > 1 ? 1 : c); }
}

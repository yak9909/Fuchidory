// Fuchidory - segment grid searches in the kernel dialect (the same visiting order and pruning as fd::SegGrid::query,
// so on the CPU the answers are the ones the renderer had, bit for bit). The grid is CSR: cell c holds
// items[start[c] .. start[c + 1]).
#pragma once
#include "fd_kdefs.h"

typedef struct { fd_real x0, y0, cell; int nx, ny; const FD_GLOBAL int* start; const FD_GLOBAL int* items; } FdGrid;

// squared distance from (qx, qy) to segment i of segs (ax, ay, bx, by per segment), as the renderer's across search
FD_DEVICE fd_real fd_segD2(const FD_GLOBAL fd_real* segs, int i, fd_real qx, fd_real qy) {
  const fd_real ax = segs[4 * i], ay = segs[4 * i + 1], ex = segs[4 * i + 2] - ax, ey = segs[4 * i + 3] - ay, l2 = ex * ex + ey * ey;
  fd_real t = l2 > 0 ? ((qx - ax) * ex + (qy - ay) * ey) / l2 : 0; t = t < 0 ? 0 : t > 1 ? 1 : t;
  const fd_real dx = ax + ex * t - qx, dy = ay + ey * t - qy; return dx * dx + dy * dy;
}

FD_DEVICE int fd_clampi(int v, int a, int b) { return v < a ? a : v > b ? b : v; }

// the smallest squared distance from (qx, qy) to the grid's segments (rings of cells outwards until nothing closer can remain)
FD_DEVICE fd_real fd_gridMinSegD2(const FdGrid* g, const FD_GLOBAL fd_real* segs, fd_real qx, fd_real qy, fd_real inf) {
  fd_real b2 = inf;
  const int cx = fd_clampi((int)fd_floor((qx - g->x0) / g->cell), 0, g->nx - 1), cy = fd_clampi((int)fd_floor((qy - g->y0) / g->cell), 0, g->ny - 1);
  for (int r = 0; ; r++) {
    const int xa = cx - r, xb = cx + r, ya = cy - r, yb = cy + r;
    for (int y = ya; y <= yb; y++) { if (y < 0 || y >= g->ny) continue;
      const int edgeRow = y == ya || y == yb;
      for (int x = xa; x <= xb; x += edgeRow ? 1 : (xb - xa > 0 ? xb - xa : 1)) { if (x < 0 || x >= g->nx) { if (!edgeRow && xb == xa) break; continue; }
        const int c = y * g->nx + x; for (int k = g->start[c]; k < g->start[c + 1]; k++) { const fd_real d = fd_segD2(segs, g->items[k], qx, qy); if (d < b2) b2 = d; } } }
    if (xa <= 0 && ya <= 0 && xb >= g->nx - 1 && yb >= g->ny - 1) return b2;
    const fd_real bx0 = xa <= 0 ? (fd_real)-1e30 : g->x0 + xa * g->cell, bx1 = xb >= g->nx - 1 ? (fd_real)1e30 : g->x0 + (xb + 1) * g->cell;
    const fd_real by0 = ya <= 0 ? (fd_real)-1e30 : g->y0 + ya * g->cell, by1 = yb >= g->ny - 1 ? (fd_real)1e30 : g->y0 + (yb + 1) * g->cell;
    const fd_real m = FD_MIN(FD_MIN(qx - bx0, bx1 - qx), FD_MIN(qy - by0, by1 - qy));
    if (m > 0 && b2 < m * m) return b2;
  }
}

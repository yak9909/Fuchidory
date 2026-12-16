/* Driver for the original Potrace 1.16 sources: read a bitmap (text: "w h", then h lines of '0'/'1', row 0 first =
   Potrace's bottom row), run bm_to_pathlist + process_path with the default parameters, and print for each path its
   sign, the first lattice point, the length, the optimal polygon (po) and the adjusted vertices (curve.vertex,
   after the reverse() of '-' paths). */
#include <stdio.h>
#include <stdlib.h>
#include "potracelib.h"
#include "curve.h"
#include "lists.h"
#include "bitmap.h"
#include "decompose.h"
#include "trace.h"
#include "progress.h"

int main(int argc, char **argv) {
  FILE *f = fopen(argv[1], "r");
  int w, h, x, y, i;
  char *line;
  potrace_bitmap_t *bm;
  potrace_param_t *param;
  progress_t prog = {0};
  path_t *plist = NULL, *p;

  if (!f || fscanf(f, "%d %d", &w, &h) != 2) return 1;
  bm = bm_new(w, h);
  bm_clear(bm, 0);
  line = malloc(w + 8);
  for (y = 0; y < h; y++) {
    if (fscanf(f, "%s", line) != 1) return 2;
    for (x = 0; x < w; x++) BM_PUT(bm, x, y, line[x] == '1');
  }
  param = potrace_param_default();
  if (bm_to_pathlist(bm, &plist, param, &prog)) return 3;
  if (process_path(plist, param, &prog)) return 4;
  list_forall(p, plist) {
    privpath_t *pp = p->priv;
    printf("path %c %d %d len %d m %d area %d\n", p->sign, pp->pt[0].x, pp->pt[0].y, pp->len, pp->m, p->area);
    printf("po");
    for (i = 0; i < pp->m; i++) printf(" %d", pp->po[i]);
    printf("\nv");
    for (i = 0; i < pp->curve.n; i++) printf(" %.17g %.17g", pp->curve.vertex[i].x, pp->curve.vertex[i].y);
    printf("\nc %d", pp->fcurve->n);
    for (i = 0; i < pp->fcurve->n; i++) printf(" %d %.17g %.17g %.17g %.17g %.17g %.17g", pp->fcurve->tag[i],
      pp->fcurve->c[i][0].x, pp->fcurve->c[i][0].y, pp->fcurve->c[i][1].x, pp->fcurve->c[i][1].y, pp->fcurve->c[i][2].x, pp->fcurve->c[i][2].y);
    printf("\n");
  }
  return 0;
}

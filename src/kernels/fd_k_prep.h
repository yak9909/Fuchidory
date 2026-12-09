// Fuchidory - K3a: an island's base (the near edge, and the blurred far edge where the border is not drawn per contour)
// and, where the border is not drawn per contour, its V (the far edge). One item per pixel of the island's window.
#pragma once
#include "fd_kdefs.h"

#define FD_KPREP_FIELDS(R, I) I(n) I(farOuter) I(pathMode)
FD_PARAMS_STRUCT(FdKPrepP, FD_KPREP_FIELDS)

// farBlur / farM may be null (no blur / V comes from the contours)
FD_DEVICE void fd_kprep_item(int m, const FdKPrepP* P, const FD_GLOBAL float* nearM, const FD_GLOBAL float* farBlur, const FD_GLOBAL float* farM,
                             FD_GLOBAL float* base, FD_GLOBAL float* V) {
  const float ne = P->farOuter ? 1 - nearM[m] : nearM[m]; float b = ne;
  if (farBlur && !P->pathMode) b *= P->farOuter ? farBlur[m] : 1 - farBlur[m];
  base[m] = b;
  if (farM) V[m] = P->farOuter ? farM[m] : 1 - farM[m];
}

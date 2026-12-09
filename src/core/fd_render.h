// Fuchidory - the whole border render (A-2 .. A-11) for one input buffer. CPU reference: a one-to-one port of the
// browser preview's render(); the GPU paths are checked against it.
#pragma once
#include <memory>
#include <utility>
#include <vector>
#include <string>
#include "fd_params.h"
#include "fd_geom.h"
#include "fd_grid.h"
#include "../kernels/fd_k_island.h"
#include "../kernels/fd_k_path.h"
#include "../kernels/fd_k_halftone.h"
#include "../kernels/fd_k_outline.h"

namespace fd {

struct Frame {
  int bw = 0, bh = 0;
  const float* alpha = nullptr; // straight alpha of the input buffer, row-major bw x bh, 0..1
  const Loops* contours = nullptr; // or its contours, traced already at contourThreshold (docs/12 step 6; alpha may then be null)
  Mat W;    // buffer -> work space (sizes are measured here)
  Mat B2L;  // buffer -> layer space (start point, order, polygon noise live here)
  Mat Fg;   // buffer -> gradient / halftone frame
  double cx = 0, cy = 0; // layer centre in the gradient frame (radial / linear centres are offsets from it)
  int (*abort)(void* ctx) = nullptr; void* abortCtx = nullptr; // asked now and then whether to stop (AE: the render is no longer wanted)
};

using FVec = std::vector<float, NoInitAlloc<float>>;

struct Border {
  int bw = 0, bh = 0;
  FVec SP; // premultiplied border colour (r, g, b), bw x bh x 3, sRGB
  FVec SA; // border alpha
  bool keepOnDevice = false;  // request: with an accelerator, leave the result in its border buffer (onDevice) instead of the host
  bool onDevice = false;      // the result is in the accelerator's border buffer (SP / SA / ext are not filled)
  float* extSP = nullptr; float* extSA = nullptr; // when both are set, the result goes there instead (bw x bh x 3 and bw x bh; SP / SA stay empty)
  struct Stat { std::string name; double ms; };
  std::vector<Stat> times;
  int contours = 0;
  bool aborted = false; // stopped on Frame::abort: the result is incomplete and must not be used
};

// Optional accelerator (docs/12): the pixel stage on a GPU. The border buffer and each island's masks, bands, colours and
// halftone stay on the device; the host makes the geometry (contours, offsets, path tables, pieces, grids) and calls these
// in order. A false return makes renderBorder bring the border to the host and go on there (the island again, if it was
// drawn on the device only in part).
struct Accel {
  virtual ~Accel() {}
  struct RasterIn { const double* pieces; int nPieces; const int* rowStart; const int* rowItems; int nItems; }; // a raster as fd::rasterPieces gives it

  // ---- the border buffer (SP, SA: bw x bh) on the device
  // borderBegin clears it; borderDownload copies it to the host; borderDevice gives the device pointers (for the composite)
  virtual bool borderBegin(int bw, int bh) = 0;
  virtual bool borderDownload(float* SP, float* SA) = 0;
  virtual bool borderDevice(const float** SP, const float** SA) = 0;

  // ---- an island (its window mw x mh in the border buffer)
  // islandPrep: its masks (kernels K2, K10, K3a): base and, drawn as a whole, V; with nc, its near edge also goes into the
  // halftone's coverage (the window being at bx0, by0)
  struct IslandPrepIn { int mw, mh, farOuter; RasterIn nearR; int hasBlur; RasterIn blurR; double blurA; int hasFar; RasterIn farR; int hasAcross; RasterIn srcR; int nc, bx0, by0; };
  virtual bool islandPrep(const IslandPrepIn& in) = 0;
  // drawn per contour (trimming, dashes, colour along the line; kernels K2, K4, K5, K6, K7, src/kernels/fd_k_path.h):
  // pathBegin clears its V, V2 (hasV2) and colour sums (acc); pathContour draws one contour into them (its window kw x kh
  // at P->Kx0, P->Ky0: the band's edges as rasters, the contour as its path table holds it, its segment grid, the visible
  // pieces with their order of l0); pathEnd blurs V2 by blurA and keeps V <= V2
  struct PathIn { const FdPathPd* P; const FdAlongPd* C; const struct PathTable* T; int kh, smoothR, gAlong;
                  const int *gStart, *gItems; int nCell, nItems; const struct Piece* vis; int np; const int* pOrd;
                  RasterIn maxR, minR, max2R, min2R; int hasMin, hasMax2, hasMin2; const float* lut; int lutN; };
  virtual bool pathBegin(int hasV2, int acc) = 0;
  virtual bool pathContour(const PathIn& in) = 0;
  virtual bool pathEnd(double blurA) = 0;
  // the colour along the border's own outline (A-8, D-59; kernels K8o, K5, src/kernels/fd_k_outline.h), from its outline
  // tables, their colour rules and one grid over all their segments (segment g: table segT[g], its own segI[g])
  struct OutlineIn { const FdKoPd* P; const struct PathTable* const* tabs; int nTab; const FdAlongPd* along; const int *gStart, *gItems; int nCell, nItems;
                     const int *segT, *segI; int nSeg; const float* lut; int lutN; int smoothR; };
  virtual bool islandOutline(const OutlineIn& in) = 0;
  // islandK11: the island's colour laid over the border buffer (kernel K11). Its inputs come from the host (mw x mh each,
  // null where unused), or, when IslandIn::base (V, the colour sums, OC) is null, from what the calls above left on the
  // device. acSeg: K9's segments and grid (null if none)
  struct IslandIn { const float *base, *V, *accR, *accG, *accB, *accA, *accW, *OC, *acSM, *lut; int lutN;
                    const double* acSeg; int nSeg; const int *gStart, *gItems; int nCell, nItems; };
  virtual bool islandK11(const FdK11Pd& P, const IslandIn& in) = 0;

  // ---- the halftone (A-10; kernel K12, src/kernels/fd_k_halftone.h)
  // ncBegin fills its coverage NC (bw x bh) with init (islandPrep lays each island's near edge into it); ncDownload copies
  // it to the host (when falling back); borderBounds gives the box of the border's drawn pixels (SA > 0.002; maxx < 0:
  // none); halftone draws the dots over the border buffer (P.ni == 0: none, the border is cleared). radii: the 1025-entry
  // table of fd_k_halftone.h
  virtual bool ncBegin(float init) = 0;
  virtual bool ncDownload(float* NC) = 0;
  virtual bool borderBounds(int box[4]) = 0;
  virtual bool halftone(const FdK12Pd& P, const float* radii) = 0;
};

// A-2: the alpha the contours are traced at.
double contourThreshold(const Params& A);
// How far the border can reach outside the source (work units), for buffer expansion.
double reachOut(const Params& A);
void renderBorder(const Params& A, const Frame& F, Border& out, Accel* accel = nullptr);

// A-11 composite of one pixel: straight source (r, g, b, a) + border -> straight output
void compositePixel(const Params& A, const float src[4], const float SP[3], float SA, float out[4]);

} // namespace fd

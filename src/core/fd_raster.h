// Fuchidory - per-pixel helpers: polygon coverage, blur, seamless path coordinate (A-6, A-7).
#pragma once
#include <vector>
#include "fd_geom.h"

namespace fd {

// Exact-area anti-aliased coverage (nonzero) of loops mapped by Wi into a mw x mh window at (bx0, by0).
// The preview used the browser's canvas rasterizer; this computes the exact covered area of each pixel instead.
std::vector<float> rasterize(const Loops& loops, const Mat& Wi, int bx0, int by0, int mw, int mh);
// the pieces kernel K2 rasterizes (window pixels: x0, y0, x1, y1 each) and the rows they cross (CSR, in piece order)
void rasterPieces(const Loops& loops, const Mat& Wi, int bx0, int by0, int mw, int mh, std::vector<double>& pieces, std::vector<int>& rowStart, std::vector<int>& rowItems);
// 3 box passes per axis with half-width a (fractional, exact): Gaussian-like, support exactly 3a
void boxBlur3(float* buf, int w, int h, double a);
// A-7 seamless path position: smooths s as a phase inside each label's own area; returns sS (and the rate)
void smoothPath(const std::vector<int>& lab, const std::vector<double>& s, int w, int h, const std::vector<const PathTable*>& tables,
                double r, std::vector<double>& sS);

} // namespace fd

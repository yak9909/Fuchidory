// Fuchidory - geometry stage (A-2 .. A-5, A-7): contours, corner rebuild, polygonize, offsets, path tables.
// A one-to-one port of the browser preview (tools/preview/fuchidory_preview.html), which is the reference.
#pragma once
#include <memory>
#include <utility>
#include <vector>
#include <cmath>
#include <cstdint>
#include "fd_params.h"
#include "../kernels/fd_ktable.h"

namespace fd {

// an allocator whose resize leaves new elements uninitialised (big buffers are then filled in parallel)
template <class T> struct NoInitAlloc : std::allocator<T> {
  template <class U> struct rebind { using other = NoInitAlloc<U>; };
  NoInitAlloc() = default; template <class U> NoInitAlloc(const NoInitAlloc<U>&) {}
  template <class U> void construct(U* p) noexcept { ::new (static_cast<void*>(p)) U; }
  template <class U, class... Args> void construct(U* p, Args&&... a) { ::new (static_cast<void*>(p)) U(std::forward<Args>(a)...); }
};


using Loop = std::vector<double>;   // flat [x0, y0, x1, y1, ...], implicitly closed
using Loops = std::vector<Loop>;

inline double clampd(double x, double a, double b) { return x < a ? a : x > b ? b : x; }
inline double hyp(double x, double y) { return std::sqrt(x * x + y * y); }

Mat mMul(const Mat& m, const Mat& n);
Mat mInv(const Mat& m);
Mat mT(double x, double y);
Mat mS(double x, double y);
Mat mR(double deg);
double mDet(const Mat& m);

// A-2
Loops extractContours(const float* alpha, int w, int h, double T);
// A-2: one link of a contour (kernel K1, src/kernels/fd_k_contour.h): from edge point a at (ax, ay) to b at (bx, by)
struct ContourLink { int64_t a, b; float ax, ay, bx, by; };
// the loops the links make (sorts L), in the order a scan of every edge point gives
Loops linkContours(std::vector<ContourLink>& L);
// polyline helpers
double area(const Loop& p);
Loop mapPts(const Loop& p, const Mat& m);
Loop revPts(const Loop& p);
Loop rdpClosed(const Loop& p, double eps);
Loop smoothClosed(const Loop& p, double sigma);
void centroidOf(const Loop& p, double& cx, double& cy);
struct RingPos { int i; double u; };
RingPos startOnRing(const Loop& p, double deg);
Loop rotateLoop(const Loop& p, int i, double u);
int windingAt(double x, double y, const Loops& loops);
int windingAt(double x, double y, const Loop& loop);
// A-3
Loop sharpenCorners(const Loop& p, double w1, double minDeg);
// Clipper wrappers
Loops offsetLoops(const Loops& loops, double delta, Join join, double miterLimit);
// A-4
Loops polygonize(const Loops& loopsW, const Params& A, const Mat& w2l, const Mat& l2w, double frameNo, bool farOuter,
                 double preS, double slack, double farL);

// one visible piece of a trimmed / dashed contour (A-9)
struct Piece {
  double l0 = 0, l1 = 0; bool d0 = false, d1 = false;
  std::vector<double> P;                 // sampled centerline [x, y, ...]
  double t0[2] = { 1, 0 }, t1[2] = { 1, 0 };
  double r = 0, s0 = 0, s1 = 0, aS = 0, aE = 0, cF = 0; bool zero = false, isShort = false;
  double bb[4] = { 0, 0, 0, 0 };
};

// A-7 path table: per loop, length along the border's centerline (offset Dc)
struct PathTable {
  int n = 0;
  Loop pts;                                    // the loop the table is built on (lightly smoothed contour, D-60)
  Loop raw;                                    // the contour itself (for the far edge of the border)
  std::vector<double> u, nr, len, theta, sh, arc, Sarc, Sseg, c;
  std::vector<int8_t> conv;
  double L = 0, Dc = 0, aD = 0, sD = 0;
  // bookkeeping filled by the renderer
  int srcIdx = 0, sigma = 1; double cx = 0, cy = 0, areaL = 0;
  double base = 0, unitL = 0, win0 = 0, winLen = 1; bool seamOK = false;
  double cb = 0, cu = 1, cl = 1;               // colour frame (D-59)
  bool hasVis = false;                         // false: the whole loop is visible
  std::vector<Piece> vis;
};
PathTable buildPathTable(const Loop& pts, double Dc, bool filledLeft);
#if !defined(__CUDACC__) // (under nvcc fd_real is float: the device builds its own tables)
// the table's arrays as the kernels see them (valid while T lives and is not resized)
inline FdTable tableView(const PathTable& T) {
  FdTable v; v.n = T.n; v.L = T.L; v.Dc = T.Dc; v.aD = T.aD; v.pts = T.pts.data(); v.u = T.u.data(); v.nr = T.nr.data(); v.len = T.len.data();
  v.theta = T.theta.data(); v.sh = T.sh.data(); v.arc = T.arc.data(); v.Sarc = T.Sarc.data(); v.Sseg = T.Sseg.data(); v.c = T.c.data(); v.conv = T.conv.data();
  v.ptsD = T.pts.data(); v.uD = T.u.data(); v.lenD = T.len.data(); v.shD = T.sh.data(); v.cD = T.c.data(); v.Send = v.vs0 = v.vs1 = nullptr; return v;
}
// src/kernels/fd_ktable.h
inline double posOnTable(const PathTable& T, int i, double bal, double qx, double qy) { const FdTable v = tableView(T); return fd_posOnTable(&v, i, bal, qx, qy); }
inline void tablePoint(const PathTable& T, double s, double& x, double& y) { const FdTable v = tableView(T); fd_tablePoint(&v, s, &x, &y); }
#endif

} // namespace fd

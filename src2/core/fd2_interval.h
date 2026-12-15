// Fuchidory2 - the visible intervals of the paths (design 4.5 - 4.7): trimming, dashes (fixed to the shape), cap rules.
#pragma once
#include "fd2_path.h"

namespace fd2 {

enum class EndKind { Trim, DashOwn };   // Trim: the cap stays inside the interval (D-55); DashOwn: it sticks out by h (D-56)
struct Interval {
  int path; double a, b;                // on path `path`, a < b, a in [0, L); b may exceed L (the interval crosses the start point)
  EndKind ka, kb;
  bool closed;                          // the whole loop, without ends
};
struct Visible {
  bool all = false;                     // everything visible: draw the plain range B (no trimming, no dashes)
  std::vector<Interval> iv;
  std::vector<uint8_t> emptyShown;      // per contour without a centerline (D-64): 1 shows its B_k whole
};
Visible visibleIntervals(const PathSet&, const Params2&);

// an interval with the cap rules applied: the inner line [ia, ib] (none when ellipse), caps from ia back to tipA and from
// ib on to tipB (none for butt ends or closed loops); short round / square pieces become one ellipse / rectangle
struct PieceShape {
  int path; double a, b;                // the interval (colour of the tips: a and b)
  double ia, ib, tipA, tipB;
  bool ellipse; double ellipseS, ellipseHalf;
  bool closed;
};
PieceShape shapeOf(const Interval&, const Params2&);

} // namespace fd2

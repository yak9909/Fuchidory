// Fuchidory2 - the visible intervals of the paths (design 4.5 - 4.7): trimming, dashes (fixed to the shape), cap rules.
#pragma once
#include <vector>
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
};
Visible visibleIntervals(const PathSet&, const Params2&);

// an interval with the cap rules applied: the inner line [ia, ib] (a point when ia == ib) and the caps from ia back to tipA
// and from ib on to tipB (no depth: butt ends, closed loops)
struct PieceShape {
  int path; double a, b;                // the interval (colour of the tips: a and b)
  double ia, ib, tipA, tipB;
  bool closed;
  double k;                             // the caps' scale (1, or less on a piece too short for its two caps)
  // round caps by a turned corner (TrimMeasure::Pivot): the pen's discs in the picture, at places v on the line, all it has
  // passed up to the piece's end - what the pen has covered stays, so nothing goes away as the end moves on. At the ib side
  // and the ia side. wa, wb: where the cap in (v, distance) stands meanwhile (the end itself away from the corners; off: none
  // on that side). near: a disc counts for points up to this far ahead in v
  struct Disc { double v, x, y, r; };
  std::vector<Disc> da, db; double wa = 0, wb = 0, near = 0; bool offA = false, offB = false;
};
// positions and L: lengths on the border's centre line (fd2_trim.h). L: the path's length. Over the last 1 % of a closed path the caps move out of the interval until they meet, so the gap
// closes smoothly (Material Components CircularDrawingDelegate, ROUND_CAP_RAMP_DOWN_THRESHHOLD)
PieceShape shapeOf(const Interval&, const Params2&, double L);

} // namespace fd2

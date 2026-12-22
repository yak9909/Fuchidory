// Fuchidory2 - shared types (docs/superpowers/specs/2026-12-15-fuchidory2-design.md).
// Coordinates: the centre of pixel (x, y) is (x + 0.5, y + 0.5). Distances are signed: outside the fill is positive.
#pragma once
#include <vector>

namespace fd2 {

using Loop = std::vector<double>;   // [x0, y0, x1, y1, ...], implicitly closed
using Loops = std::vector<Loop>;
struct Mat2 { double m[6] = { 1, 0, 0, 1, 0, 0 }; };   // p' = (m0 x + m2 y + m4, m1 x + m3 y + m5)
inline void apply(const Mat2& M, double x, double y, double& ox, double& oy) { ox = M.m[0] * x + M.m[2] * y + M.m[4]; oy = M.m[1] * x + M.m[3] * y + M.m[5]; }

// a projective map (rows): X = (m0 x + m1 y + m2) / Z, Y = (m3 x + m4 y + m5) / Z, Z = m6 x + m7 y + m8
struct Mat3 { double m[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 }; };
inline bool project(const Mat3& H, double x, double y, double& X, double& Y) {   // false: behind the camera (or next to it)
  const double Z = H.m[6] * x + H.m[7] * y + H.m[8]; if (!(Z > 1e-3)) return false;
  X = (H.m[0] * x + H.m[1] * y + H.m[2]) / Z; Y = (H.m[3] * x + H.m[4] * y + H.m[5]) / Z; return true;
}

enum class Position { Outside, Center, Inside };
enum class Join { Round, Miter, Bevel };
enum class Cap { Butt, Round, Square };
enum class Fill { Solid, Along };
enum class Interp { OKLab, RGB };
enum class MultiMode { Simultaneous, Individual };
enum class Order { TopLeft, Largest, Left, Top };
enum class Composite { Behind, Front, Inside };
struct RGBA { float r, g, b, a; };

struct Params2 {
  double threshold = 0.5, smoothing = 0;
  Position position = Position::Outside; double size = 16, distance = 0;
  Join join = Join::Round; double miterLimit = 4; bool antialias = true;
  Fill fill = Fill::Solid; RGBA color{ 1, 1, 1, 1 }, colorA{ 1, 0, 0, 1 }, colorB{ 0, 0, 1, 1 };
  Interp interp = Interp::OKLab; double repeat = 1, gradOffset = 0, seamBlur = 0.2; bool gradWhole = false;
  bool trim = false; double trimStart = 0, trimEnd = 1, trimOffsetDeg = 0;   // start / end in 0..1
  MultiMode multi = MultiMode::Simultaneous; Order order = Order::TopLeft; double startDeg = 0; bool clockwise = true;
  bool dash = false; double dashLen = 20, gapLen = 10, dashOffset = 0; bool dashAdjust = true;
  Cap cap = Cap::Butt;
  Composite composite = Composite::Behind; double strokeOpacity = 1, sourceOpacity = 1;
  // behind, with the border touching the fill (its near edge at or inside the contour): lay the border under every pixel
  // the source covers at all (alpha > 0), so the fill's anti-aliased fringe never lets the background through (12/21, the
  // user: a seam must never show). Off only for comparisons (tests, fd2_cli --set underlay=0); the effect has no switch
  bool underlay = true;
  // trimming and dashes measured, where the border fills the space on its side (a hole smaller than the border, a narrow
  // notch, near a concave corner), as if the border ended at the medial axis there (12/21, the user; trial, may be undone)
  bool medialMeasure = true;
  double scale = 1;   // preview resolution factor (multiplies every px value)
};

// the border's edges as signed distances from the fill (design 4.2), after scale. W = Df - Dn in absolute value, h = W / 2
// R: how far the border reaches from the contour (the half width of the line drawn along it)
struct Edges { double Dn, Df, Dc, W, h, R; };
Edges edgesOf(const Params2& p);

} // namespace fd2

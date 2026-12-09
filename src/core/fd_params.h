// Fuchidory - effect parameters (the same names and meanings as the browser preview's DEFAULTS; docs/04_parameters.md).
// Plain data, no AE dependency.
#pragma once
#include <vector>

namespace fd {

enum class Position { Outside, Center, Inside };
enum class Join { Round, Miter, Bevel };
enum class Overlap { Merge, Independent };
enum class Fill { Solid, Gradient };
enum class Interp { OkLab, OkLch, Linear, Rgb, Hsv, Step };
enum class GShape { Radial, Along, Across, Linear };
enum class AlongBase { Parts, Path, Outline, Visible };
enum class LineOrder { Blend, Stack };
enum class TrimMulti { Each, Sequential };
enum class TrimOrder { TopLeft, Size, X, Y };
enum class Cap { Butt, Round, Square };
enum class CapSquash { End, Start };
enum class PolyMotion { Fixed, Smooth, Boil };
enum class HtShape { Circle, Square, Triangle };
enum class CompMode { Behind, Front, Inside };

struct Stop {
  float pos = 0;      // 0..1
  float r = 1, g = 1, b = 1; // sRGB 0..1
  float a = 1;        // opacity 0..1
  float mid = 0.5f;   // midpoint between this stop and the next, 0..1
};

struct Params {
  // detection (A-2, A-3)
  double thresh = 50;      // alpha threshold, %
  double smooth = 0;       // px
  // stroke (A-5, A-6)
  Position position = Position::Outside;
  double width = 16;       // size, px
  double distance = 0;     // px
  double blur = 0;         // % of size, 0..200
  Overlap overlap = Overlap::Merge;
  Join join = Join::Round;
  double miter = 4;
  bool aa = true;
  // polygonize (A-4)
  bool polyOn = false;
  double polySimplify = 6, polyCorner = 45; int polyDetail = 0; double polyRough = 0;
  PolyMotion polyMotion = PolyMotion::Fixed; double polySpeed = 1; int polyHold = 3; int polySeed = 1;
  // colour (A-8)
  Fill fill = Fill::Solid;
  float color[3] = { 1.0f, 90 / 255.0f, 54 / 255.0f };
  std::vector<Stop> stops;
  Interp interp = Interp::OkLab;
  GShape gshape = GShape::Radial;
  double radCx = 0, radCy = 0;
  AlongBase alongBase = AlongBase::Parts; bool alongFit = false; LineOrder lineOrder = LineOrder::Blend;
  double loops = 1, loopOff = 0, loopSeam = 20;
  int acrossRepeat = 1;
  double linCx = 0, linCy = 0, linAngle = 0, linWidth = 400;
  bool gReverse = false;
  // trim / dash (A-9)
  bool trimOn = false; double trimStart = 0, trimEnd = 100, trimOff = 0;
  TrimMulti trimMulti = TrimMulti::Each; TrimOrder trimOrder = TrimOrder::TopLeft;
  double trimStartAngle = 0; bool trimCW = true;
  bool dashOn = false; double dashLen = 20, dashGap = 12, dashOff = 0; bool dashFit = true;
  Cap cap = Cap::Butt; CapSquash capSquash = CapSquash::End;
  // halftone (A-10)
  bool htOn = false; HtShape htShape = HtShape::Circle; double htCell = 10, htAngle = 45, htShapeRot = 0;
  // composite (A-11)
  CompMode compMode = CompMode::Behind; double borderOp = 100, srcOp = 100;
  bool alphaView = false;
  // time (for polygon noise motion)
  double frame = 0;

  Params() {
    stops = { { 0.0f, 1.0f, 210 / 255.0f, 63 / 255.0f, 1, 0.5f },
              { 0.5f, 1.0f, 77 / 255.0f, 109 / 255.0f, 1, 0.5f },
              { 1.0f, 91 / 255.0f, 60 / 255.0f, 196 / 255.0f, 1, 0.5f } };
  }
};

// Affine 2x3 [a,b,c,d,e,f]: x' = a x + c y + e, y' = b x + d y + f (the preview's / canvas layout).
struct Mat { double m[6] = { 1, 0, 0, 1, 0, 0 }; double operator[](int i) const { return m[i]; } double& operator[](int i) { return m[i]; } };

} // namespace fd

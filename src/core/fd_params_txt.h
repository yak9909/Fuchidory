// Fuchidory - fd::Params as the "key value" text the comparison CLI (tools/bench/fd_cli) reads. Used by the AE host's
// debug dump (FUCHIDORY_DUMP) so that a frame rendered in AE can be reproduced and examined outside AE.
#pragma once
#include "fd_params.h"
#include <cmath>
#include <cstdio>
#include <string>

namespace fd {

inline std::string paramsToText(const Params& A) {
  std::string o; char b[256];
  auto num = [&](const char* k, double v) { std::snprintf(b, sizeof(b), "%s %.17g\n", k, v); o += b; };
  auto str = [&](const char* k, const char* v) { o += k; o += ' '; o += v; o += '\n'; };
  auto bol = [&](const char* k, bool v) { str(k, v ? "true" : "false"); };
  auto hex = [&](const float c[3]) { auto q = [](float v) { return (int)std::lround(std::fmin(1.0f, std::fmax(0.0f, v)) * 255); };
    char h[16]; std::snprintf(h, sizeof(h), "#%02x%02x%02x", q(c[0]), q(c[1]), q(c[2])); return std::string(h); };
  num("thresh", A.thresh); num("smooth", A.smooth);
  str("position", A.position == Position::Inside ? "inside" : A.position == Position::Center ? "center" : "outside");
  num("width", A.width); num("distance", A.distance); num("blur", A.blur);
  str("overlap", A.overlap == Overlap::Merge ? "merge" : "independent");
  str("join", A.join == Join::Miter ? "miter" : A.join == Join::Bevel ? "bevel" : "round");
  num("miter", A.miter); bol("aa", A.aa);
  bol("polyOn", A.polyOn); num("polySimplify", A.polySimplify); num("polyCorner", A.polyCorner); num("polyDetail", A.polyDetail); num("polyRough", A.polyRough);
  str("polyMotion", A.polyMotion == PolyMotion::Smooth ? "smooth" : A.polyMotion == PolyMotion::Boil ? "boil" : "fixed");
  num("polySpeed", A.polySpeed); num("polyHold", A.polyHold); num("polySeed", A.polySeed); num("frame", A.frame);
  str("fill", A.fill == Fill::Gradient ? "gradient" : "solid"); str("color", hex(A.color).c_str());
  str("interp", A.interp == Interp::OkLch ? "oklch" : A.interp == Interp::Linear ? "linear" : A.interp == Interp::Rgb ? "rgb" : A.interp == Interp::Hsv ? "hsv" : A.interp == Interp::Step ? "step" : "oklab");
  str("gshape", A.gshape == GShape::Along ? "along" : A.gshape == GShape::Across ? "across" : A.gshape == GShape::Linear ? "linear" : "radial");
  num("radCx", A.radCx); num("radCy", A.radCy);
  str("alongBase", A.alongBase == AlongBase::Path ? "path" : A.alongBase == AlongBase::Outline ? "outline" : A.alongBase == AlongBase::Visible ? "visible" : "parts");
  bol("alongFit", A.alongFit); str("lineOrder", A.lineOrder == LineOrder::Stack ? "stack" : "blend");
  num("loops", A.loops); num("loopOff", A.loopOff); num("loopSeam", A.loopSeam); num("acrossRepeat", A.acrossRepeat);
  num("linCx", A.linCx); num("linCy", A.linCy); num("linAngle", A.linAngle); num("linWidth", A.linWidth); bol("gReverse", A.gReverse);
  { std::string s = "stops"; for (const auto& t : A.stops) { const float c[3] = { t.r, t.g, t.b }; std::snprintf(b, sizeof(b), " %.9g,%s,%.9g,%.9g", t.pos, hex(c).c_str(), t.a, t.mid); s += b; } o += s + "\n"; }
  bol("trimOn", A.trimOn); num("trimStart", A.trimStart); num("trimEnd", A.trimEnd); num("trimOff", A.trimOff);
  str("trimMulti", A.trimMulti == TrimMulti::Sequential ? "sequential" : "each");
  str("trimOrder", A.trimOrder == TrimOrder::Size ? "size" : A.trimOrder == TrimOrder::X ? "x" : A.trimOrder == TrimOrder::Y ? "y" : "topleft");
  num("trimStartAngle", A.trimStartAngle); str("trimDir", A.trimCW ? "cw" : "ccw");
  bol("dashOn", A.dashOn); num("dashLen", A.dashLen); num("dashGap", A.dashGap); num("dashOff", A.dashOff); bol("dashFit", A.dashFit);
  str("cap", A.cap == Cap::Round ? "round" : A.cap == Cap::Square ? "square" : "butt"); str("capSquash", A.capSquash == CapSquash::Start ? "start" : "end");
  bol("htOn", A.htOn); str("htShape", A.htShape == HtShape::Square ? "square" : A.htShape == HtShape::Triangle ? "triangle" : "circle");
  num("htCell", A.htCell); num("htAngle", A.htAngle); num("htShapeRot", A.htShapeRot);
  str("compMode", A.compMode == CompMode::Front ? "front" : A.compMode == CompMode::Inside ? "inside" : "behind");
  num("borderOp", A.borderOp); num("srcOp", A.srcOp);
  return o;
}

} // namespace fd

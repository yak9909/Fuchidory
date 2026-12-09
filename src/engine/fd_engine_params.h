// Fuchidory - fd::Params -> FdParamsC (the engine's plain parameter structure). Shared by the AE host and the CLI.
#pragma once
#include "fd_engine_api.h"
#include "fd_params.h"
#include <algorithm>
#include <cstring>

inline FdParamsC fdParamsToC(const fd::Params& A) {
  FdParamsC c; std::memset(&c, 0, sizeof(c));
  c.thresh = A.thresh; c.smooth = A.smooth;
  c.position = (int)A.position; c.width = A.width; c.distance = A.distance; c.blur = A.blur; c.overlap = (int)A.overlap; c.join = (int)A.join; c.miter = A.miter; c.aa = A.aa;
  c.polyOn = A.polyOn; c.polySimplify = A.polySimplify; c.polyCorner = A.polyCorner; c.polyDetail = A.polyDetail; c.polyRough = A.polyRough;
  c.polyMotion = (int)A.polyMotion; c.polySpeed = A.polySpeed; c.polyHold = A.polyHold; c.polySeed = A.polySeed;
  c.fill = (int)A.fill; c.color[0] = A.color[0]; c.color[1] = A.color[1]; c.color[2] = A.color[2];
  c.nStops = (int)std::min<size_t>(16, A.stops.size());
  for (int k = 0; k < c.nStops; k++) { const auto& s = A.stops[k]; c.stops[k] = FdStopC{ s.pos, s.r, s.g, s.b, s.a, s.mid }; }
  c.interp = (int)A.interp; c.gshape = (int)A.gshape;
  c.radCx = A.radCx; c.radCy = A.radCy; c.alongBase = (int)A.alongBase; c.alongFit = A.alongFit; c.lineOrder = (int)A.lineOrder;
  c.loops = A.loops; c.loopOff = A.loopOff; c.loopSeam = A.loopSeam; c.acrossRepeat = A.acrossRepeat;
  c.linCx = A.linCx; c.linCy = A.linCy; c.linAngle = A.linAngle; c.linWidth = A.linWidth; c.gReverse = A.gReverse;
  c.trimOn = A.trimOn; c.trimStart = A.trimStart; c.trimEnd = A.trimEnd; c.trimOff = A.trimOff; c.trimMulti = (int)A.trimMulti; c.trimOrder = (int)A.trimOrder;
  c.trimStartAngle = A.trimStartAngle; c.trimCW = A.trimCW;
  c.dashOn = A.dashOn; c.dashLen = A.dashLen; c.dashGap = A.dashGap; c.dashOff = A.dashOff; c.dashFit = A.dashFit; c.cap = (int)A.cap; c.capSquash = (int)A.capSquash;
  c.htOn = A.htOn; c.htShape = (int)A.htShape; c.htCell = A.htCell; c.htAngle = A.htAngle; c.htShapeRot = A.htShapeRot;
  c.compMode = (int)A.compMode; c.borderOp = A.borderOp; c.srcOp = A.srcOp; c.alphaView = A.alphaView;
  c.frame = A.frame;
  return c;
}

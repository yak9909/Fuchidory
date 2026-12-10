// Fuchidory engine - implementation of the C interface (fd_engine_api.h) on top of src/core and src/gpu.
#include "fd_engine_api.h"
#include "fd_render.h"
#include "fd_cuda.h"
#include <cstdlib>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <new>
#include <vector>

#define FD_EXPORT extern "C" FD_API

namespace {

fd::Params toParams(const FdParamsC& c) {
  fd::Params A;
  A.thresh = c.thresh; A.smooth = c.smooth;
  A.position = (fd::Position)c.position; A.width = c.width; A.distance = c.distance; A.blur = c.blur;
  A.overlap = (fd::Overlap)c.overlap; A.join = (fd::Join)c.join; A.miter = c.miter; A.aa = c.aa != 0;
  A.polyOn = c.polyOn != 0; A.polySimplify = c.polySimplify; A.polyCorner = c.polyCorner; A.polyDetail = c.polyDetail; A.polyRough = c.polyRough;
  A.polyMotion = (fd::PolyMotion)c.polyMotion; A.polySpeed = c.polySpeed; A.polyHold = c.polyHold; A.polySeed = c.polySeed;
  A.fill = (fd::Fill)c.fill; A.color[0] = c.color[0]; A.color[1] = c.color[1]; A.color[2] = c.color[2];
  A.stops.clear(); for (int k = 0; k < c.nStops && k < 16; k++) { fd::Stop s; s.pos = c.stops[k].pos; s.r = c.stops[k].r; s.g = c.stops[k].g; s.b = c.stops[k].b; s.a = c.stops[k].a; s.mid = c.stops[k].mid; A.stops.push_back(s); }
  A.interp = (fd::Interp)c.interp; A.gshape = (fd::GShape)c.gshape;
  A.radCx = c.radCx; A.radCy = c.radCy; A.alongBase = (fd::AlongBase)c.alongBase; A.alongFit = c.alongFit != 0; A.lineOrder = (fd::LineOrder)c.lineOrder;
  A.loops = c.loops; A.loopOff = c.loopOff; A.loopSeam = c.loopSeam; A.acrossRepeat = c.acrossRepeat;
  A.linCx = c.linCx; A.linCy = c.linCy; A.linAngle = c.linAngle; A.linWidth = c.linWidth; A.gReverse = c.gReverse != 0;
  A.trimOn = c.trimOn != 0; A.trimStart = c.trimStart; A.trimEnd = c.trimEnd; A.trimOff = c.trimOff;
  A.trimMulti = (fd::TrimMulti)c.trimMulti; A.trimOrder = (fd::TrimOrder)c.trimOrder; A.trimStartAngle = c.trimStartAngle; A.trimCW = c.trimCW != 0;
  A.dashOn = c.dashOn != 0; A.dashLen = c.dashLen; A.dashGap = c.dashGap; A.dashOff = c.dashOff; A.dashFit = c.dashFit != 0;
  A.cap = (fd::Cap)c.cap; A.capSquash = (fd::CapSquash)c.capSquash;
  A.htOn = c.htOn != 0; A.htShape = (fd::HtShape)c.htShape; A.htCell = c.htCell; A.htAngle = c.htAngle; A.htShapeRot = c.htShapeRot;
  A.compMode = (fd::CompMode)c.compMode; A.borderOp = c.borderOp; A.srcOp = c.srcOp; A.alphaView = c.alphaView != 0;
  A.frame = c.frame;
  return A;
}
fd::Frame toFrame(const FdFrameC& f) {
  fd::Frame F; F.bw = f.bw; F.bh = f.bh; F.alpha = f.alpha;
  for (int i = 0; i < 6; i++) { F.W[i] = f.W[i]; F.B2L[i] = f.B2L[i]; F.Fg[i] = f.Fg[i]; }
  F.cx = f.cx; F.cy = f.cy; F.abort = f.abort; F.abortCtx = f.abortCtx; return F;
}
void fail(FdStats* st, const char* msg) { if (st) { std::snprintf(st->error, sizeof(st->error), "%s", msg); } }

} // namespace

FD_EXPORT int fdEngineApiVersion(void) { return FD_ENGINE_API_VERSION; }
FD_EXPORT double fdReachOut(const FdParamsC* p) { return fd::reachOut(toParams(*p)); }

FD_EXPORT int fdRenderBorderCPU(const FdParamsC* p, const FdFrameC* f, float* SP, float* SA, FdStats* st) {
  try {
    const auto t0 = std::chrono::steady_clock::now();
    if (st) { st->error[0] = 0; st->contours = 0; st->ms = 0; }
    const fd::Params A = toParams(*p); const fd::Frame F = toFrame(*f);
    fd::Border B; B.extSP = SP; B.extSA = SA; fd::renderBorder(A, F, B); // straight into the caller's buffers
    if (st) { st->contours = B.contours; st->ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); }
    if (B.aborted) { fail(st, "stopped"); return 4; }
    return 0;
  } catch (const std::bad_alloc&) { fail(st, "out of memory"); return 2; } catch (...) { fail(st, "engine error"); return 1; }
}

FD_EXPORT void fdCompositeRow(const FdParamsC* p, const float* srcRGBA, const float* SP, const float* SA, int n, float* outRGBA) {
  const fd::Params A = toParams(*p);
  for (int i = 0; i < n; i++) { float o[4]; fd::compositePixel(A, srcRGBA + 4 * (size_t)i, SP + 3 * (size_t)i, SA[i], o); for (int k = 0; k < 4; k++) outRGBA[4 * (size_t)i + k] = o[k]; }
}

FD_EXPORT int fdRenderGPU_CUDA(const FdParamsC* p, const FdFrameC* f, const FdGpuWorlds* w, FdStats* st) {
  try {
    const auto t0 = std::chrono::steady_clock::now();
    if (st) { st->error[0] = 0; st->contours = 0; st->ms = 0; }
    const int bw = f->bw, bh = f->bh;
    const fd::Params A = toParams(*p); fd::Frame F = toFrame(*f);
    if (!fd::cuda::waitForStream(w->stream)) { fail(st, fd::cuda::lastError()); return 3; } // (the input world is ready once AE's queued work is done)
    fd::Loops contours; // docs/12 step 6: traced on the device; only the links come to the host
    if (!fd::cuda::contoursFromWorld(w->src, w->srcPitchPx, w->iw, w->ih, w->ix0 - w->wx0, w->iy0 - w->wy0, bw, bh, fd::contourThreshold(A), contours, (float)w->inLevels)) { fail(st, fd::cuda::lastError()); return 3; }
    F.contours = &contours;
    fd::cuda::Accel* acc = fd::cuda::newAccel();
    fd::Accel* ea = fd::cuda::asEngineAccel(acc);
    fd::Border B; B.keepOnDevice = true; fd::renderBorder(A, F, B, ea); // docs/12: the border stays on the device when it can
    if (B.aborted) { fd::cuda::deleteAccel(acc); fail(st, "stopped"); return 4; } // (nothing is written to the output)
    fd::cuda::CompositeParams cp; cp.compMode = (int)A.compMode; cp.borderOp = (float)(A.borderOp / 100); cp.srcOp = (float)(A.srcOp / 100); cp.premultiplied = 0; cp.inLevels = (float)w->inLevels;
    const float *dSP = nullptr, *dSA = nullptr;
    const bool okc = B.onDevice && ea->borderDevice(&dSP, &dSA)
      ? fd::cuda::compositeDevice(w->src, w->srcPitchPx, w->ix0, w->iy0, w->iw, w->ih, w->dst, w->dstPitchPx, w->ox0, w->oy0, w->ow, w->oh, dSP, dSA, bw, bh, w->wx0, w->wy0, cp)
      : fd::cuda::composite(w->src, w->srcPitchPx, w->ix0, w->iy0, w->iw, w->ih, w->dst, w->dstPitchPx, w->ox0, w->oy0, w->ow, w->oh, B.SP.data(), B.SA.data(), bw, bh, w->wx0, w->wy0, cp);
    fd::cuda::deleteAccel(acc);
    if (!okc) { fail(st, fd::cuda::lastError()); return 3; }
    if (st) { st->contours = B.contours; st->ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); }
    return 0;
  } catch (const std::bad_alloc&) { fail(st, "out of memory"); return 2; } catch (...) { fail(st, "engine error"); return 1; }
}

FD_EXPORT int fdReadGpuWorld(const void* mem, int pitchPx, int w, int h, void* stream, float* out) {
  try { return fd::cuda::readWorld(mem, pitchPx, w, h, stream, out) ? 0 : 3; } catch (...) { return 1; }
}

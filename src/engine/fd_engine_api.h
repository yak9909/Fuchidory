// Fuchidory engine - C interface between the AE host (Fuchidory.aex) and the engine (all of the drawing).
// Plain data only, so that the engine can live in its own DLL and be reloaded while AE runs (development), or be linked
// into the .aex (release). Every buffer is allocated by the caller.
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FD_ENGINE_API_VERSION 4

#if defined(_WIN32) && defined(FD_ENGINE_DLL)
#define FD_API __declspec(dllexport)
#else
#define FD_API
#endif

typedef struct FdStopC { float pos, r, g, b, a, mid; } FdStopC;

// mirrors fd::Params (enums as ints, in the same order)
typedef struct FdParamsC {
  double thresh, smooth;
  int position; double width, distance, blur; int overlap, join; double miter; int aa;
  int polyOn; double polySimplify, polyCorner; int polyDetail; double polyRough; int polyMotion; double polySpeed; int polyHold, polySeed;
  int fill; float color[3]; int nStops; FdStopC stops[16]; int interp, gshape;
  double radCx, radCy; int alongBase, alongFit, lineOrder; double loops, loopOff, loopSeam; int acrossRepeat;
  double linCx, linCy, linAngle, linWidth; int gReverse;
  int trimOn; double trimStart, trimEnd, trimOff; int trimMulti, trimOrder; double trimStartAngle; int trimCW;
  int dashOn; double dashLen, dashGap, dashOff; int dashFit; int cap, capSquash;
  int htOn, htShape; double htCell, htAngle, htShapeRot;
  int compMode; double borderOp, srcOp; int alphaView;
  double frame;
} FdParamsC;

typedef struct FdFrameC {
  int bw, bh;
  const float* alpha;   // straight alpha, bw x bh (CPU render); unused by the GPU render
  double W[6], B2L[6], Fg[6];
  double cx, cy;
  int (*abort)(void* ctx); void* abortCtx; // the host asks whether to stop (AE: PF_ABORT); null: never. A stopped render returns 4
} FdFrameC;

typedef struct FdGpuWorlds {
  const void* src; int srcPitchPx, ix0, iy0, iw, ih;   // AE GPU input world (float4 BGRA, straight)
  void* dst; int dstPitchPx, ox0, oy0, ow, oh;         // AE GPU output world
  int wx0, wy0;                                        // origin of the work buffer (layer px at the current downsample)
  void* stream;                                        // AE's CUDA stream for this render (PF_GPUDeviceInfo::command_queuePV; may be null)
  int inLevels;                                        // D-69: 255 = read the input as an 8 bpc CPU render does; 0 = as given
} FdGpuWorlds;

typedef struct FdStats { double ms; int contours; char error[256]; } FdStats;

// API version of the loaded engine
FD_API int fdEngineApiVersion(void);
// how far the border can reach outside the source (full-resolution layer px), for the output rectangle
FD_API double fdReachOut(const FdParamsC* p);
// CPU: the border over the work buffer -> SP (premultiplied r, g, b; bw*bh*3) and SA (bw*bh). Returns 0 on success.
FD_API int fdRenderBorderCPU(const FdParamsC* p, const FdFrameC* f, float* SP, float* SA, FdStats* st);
// A-11 composite of n pixels: straight source rgba -> straight output rgba (out may alias src)
FD_API void fdCompositeRow(const FdParamsC* p, const float* srcRGBA, const float* SP, const float* SA, int n, float* outRGBA);
// GPU (CUDA, in the caller's current context): input world -> border -> composited output world. Returns 0 on success.
FD_API int fdRenderGPU_CUDA(const FdParamsC* p, const FdFrameC* f, const FdGpuWorlds* w, FdStats* st);
// (debug capture; optional - a host must work without it) a CUDA GPU world -> host memory (w*h float4, as stored), after
// the work queued on `stream` (may be null). Returns 0 on success.
FD_API int fdReadGpuWorld(const void* mem, int pitchPx, int w, int h, void* stream, float* out);

typedef int (*FdEngineApiVersionFn)(void);
typedef double (*FdReachOutFn)(const FdParamsC*);
typedef int (*FdRenderBorderCPUFn)(const FdParamsC*, const FdFrameC*, float*, float*, FdStats*);
typedef void (*FdCompositeRowFn)(const FdParamsC*, const float*, const float*, const float*, int, float*);
typedef int (*FdRenderGPU_CUDAFn)(const FdParamsC*, const FdFrameC*, const FdGpuWorlds*, FdStats*);
typedef int (*FdReadGpuWorldFn)(const void*, int, int, int, void*, float*);

#ifdef __cplusplus
}
#endif

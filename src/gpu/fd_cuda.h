// Fuchidory - CUDA side (kernels in fd_cuda.cu). Called from the AE host on the render thread, in AE's CUDA context.
#pragma once
#include <cstddef>
#include <vector>

namespace fd { struct Accel; using Loop = std::vector<double>; using Loops = std::vector<Loop>; } // (as fd_geom.h)
namespace fd { namespace cuda {

struct CompositeParams {
  int compMode = 0;          // 0 behind, 1 front, 2 inside
  float borderOp = 1, srcOp = 1;
  int premultiplied = 0;     // the GPU worlds' alpha convention: straight in AE 2025 (P-01, measured)
  float inLevels = 0;        // D-69: >0 = the input as the CPU render sees it in this depth (255: 8 bpc), 0 = as given
};

// this thread's stream (every kernel here runs on the per-thread default stream) waits for the work queued so far on
// another stream (AE's; null: nothing to wait for)
bool waitForStream(void* stream);
// docs/12 step 6: the contours of a GPU world's alpha (placed at offx, offy in a bw x bh buffer) at threshold T, traced on
// the device (kernel K1); only the links come to the host. inLevels: as CompositeParams::inLevels
bool contoursFromWorld(const void* src, int srcPitchPx, int iw, int ih, int offx, int offy, int bw, int bh, double T, fd::Loops& loops, float inLevels = 0);
// border (host, premultiplied r, g, b + alpha over the work buffer) composited with the source into the output world
bool composite(const void* src, int srcPitchPx, int ix0, int iy0, int iw, int ih,
               void* dst, int dstPitchPx, int ox0, int oy0, int ow, int oh,
               const float* hostSP, const float* hostSA, int bw, int bh, int wx0, int wy0, const CompositeParams& cp);
// the same from a border already on the device (docs/12: the engine leaves it there)
bool compositeDevice(const void* src, int srcPitchPx, int ix0, int iy0, int iw, int ih,
                     void* dst, int dstPitchPx, int ox0, int oy0, int ow, int oh,
                     const float* devSP, const float* devSA, int bw, int bh, int wx0, int wy0, const CompositeParams& cp);
const char* lastError();
// plain device memory for tools (the benchmark's stand-in for AE's GPU worlds)
void* devUpload(const void* host, size_t bytes);
bool devDownload(void* host, const void* dev, size_t bytes);
// a GPU world (float4 rows, pitch in pixels) to host memory (w*h*4 floats), after the work queued on `stream` (may be null)
bool readWorld(const void* mem, int pitchPx, int w, int h, void* stream, float* host);
void devRelease(void* dev);

// accelerator for the engine's brute-force searches (fd::Accel), on the current CUDA context
struct Accel;
Accel* newAccel();
void deleteAccel(Accel* a);
fd::Accel* asEngineAccel(Accel* a);

} } // namespace fd::cuda

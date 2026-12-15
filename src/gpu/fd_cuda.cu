// Fuchidory - CUDA kernels: GPU world input / output for the AE GPU render path.
#include "fd_cuda.h"
#include "fd_render.h"
#include "fd_prof.h"
#include "../kernels/fd_k_raster.h"
#include "../kernels/fd_k_contour.h"
#include "../kernels/fd_k_blur.h"
#include "../kernels/fd_k_prep.h"
#include "../kernels/fd_k_path.h"
#include "../kernels/fd_k_smooth.h"
#include "../kernels/fd_k_halftone.h"
#include "../kernels/fd_k_outline.h"
#include <vector>
#include <limits>
#include <cuda_runtime.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cstdint>
#include <mutex>
#include <memory>

namespace fd { namespace cuda {

static thread_local char gErr[256] = "";
const char* lastError() { return gErr; }
static bool ok(cudaError_t e, const char* what) {
  if (e == cudaSuccess) return true;
  std::snprintf(gErr, sizeof(gErr), "%s: %s", what, cudaGetErrorString(e)); return false;
}

// D-69: an input value as the CPU render sees it in an 8 bpc project. The host writes 8 bpc as lround(clamp01(v) * 255)
// and reads it back as byte / 255.0f; this is the same in float, so the CPU and GPU see bit for bit the same input when
// AE hands the GPU the floats it would have rounded for the CPU (an effect stacked on another). levels 0: v as given.
__device__ __forceinline__ float inLevel(float v, float levels) {
  return levels > 0 ? roundf(fminf(fmaxf(v, 0.0f), 1.0f) * levels) / levels : v;
}

__global__ void kExtractAlpha(const float4* src, int pitch, int iw, int ih, float* alpha, int bw, int offx, int offy, float levels) {
  const int x = blockIdx.x * blockDim.x + threadIdx.x, y = blockIdx.y * blockDim.y + threadIdx.y;
  if (x >= iw || y >= ih) return;
  alpha[(size_t)(y + offy) * bw + (x + offx)] = inLevel(src[(size_t)y * pitch + x].w, levels);
}

// Device memory through the device's memory pool where it has one (stream-ordered; freed blocks are kept for reuse, up
// to 1 GB, so the next call and the next frame do not pay for cudaMalloc / cudaFree); plain cudaMalloc otherwise.
static bool usePool() {
  static std::mutex m; static int state[64]; static bool init = false; std::lock_guard<std::mutex> l(m);
  if (!init) { for (int& v : state) v = -1; init = true; }
  int dev = 0; if (cudaGetDevice(&dev) != cudaSuccess || dev < 0 || dev >= 64) return false;
  if (state[dev] < 0) { int sup = 0; state[dev] = 0;
    if (cudaDeviceGetAttribute(&sup, cudaDevAttrMemoryPoolsSupported, dev) == cudaSuccess && sup) { cudaMemPool_t pool;
      if (cudaDeviceGetDefaultMemPool(&pool, dev) == cudaSuccess) { uint64_t thr = 1ull << 30; cudaMemPoolSetAttribute(pool, cudaMemPoolAttrReleaseThreshold, &thr); state[dev] = 1; } } }
  return state[dev] == 1;
}
static cudaError_t devAlloc(void** p, size_t bytes) { return usePool() ? cudaMallocAsync(p, bytes, 0) : cudaMalloc(p, bytes); }
static void devFree(void* p) { if (!p) return; if (usePool()) cudaFreeAsync(p, 0); else cudaFree(p); }

// Uploads (12/10, docs/results/phase-1.md, the section on the GPU's waits): a plain cudaMemcpy from pageable memory waits for the stream and
// for the copy (about 46 us each under WDDM, some 190 a render), so the host and the device took turns, and even an async
// copy costs some 20 us to submit. Small uploads are therefore laid side by side in a pinned staging buffer per thread,
// whose twin on the device (the arena) has the same layout: stageUp returns the data's place in the arena at once, and
// FD_LAUNCH sends everything laid since the last launch in one cudaMemcpyAsync on this thread's stream just before the
// kernel. Every kernel is launched through FD_LAUNCH (no bare <<< >>> elsewhere), so no kernel can run before its data.
// The bytes are the same: the results are too, bit for bit. Both buffers are used from their start again once the stream
// has caught up (one wait per lap). An upload larger than a quarter of the buffer goes to its slot the plain way.
// (Kept for the thread's life and never freed: freeing CUDA memory as a thread ends runs under the loader lock.)
struct Stage { char* p = nullptr; char* d = nullptr; size_t cap = 0, pos = 0, sent = 0; bool tried = false; };
static thread_local Stage gStage;
static bool stageFlush() {
  Stage& s = gStage; if (s.pos <= s.sent) return true;
  const size_t a = s.sent; s.sent = s.pos;
  return ok(cudaMemcpyAsync(s.d + a, s.p + a, s.pos - a, cudaMemcpyHostToDevice, cudaStreamPerThread), "upload");
}
#define FD_LAUNCH(k, ...) (void)stageFlush(), k<<<__VA_ARGS__>>>
// the data's place on the device (sent with the next launch), or null when it is too large for the stage
// (stageReserve: the place only, to be filled through *host before the next launch)
static void* stageReserve(size_t bytes, void** host, bool& r, const char* what) {
  Stage& s = gStage; const size_t kCap = 8u << 20;
  if (!s.tried) { s.tried = true;
    if (cudaHostAlloc((void**)&s.p, kCap, cudaHostAllocDefault) == cudaSuccess && cudaMalloc((void**)&s.d, kCap) == cudaSuccess) s.cap = kCap;
    else { if (s.p) cudaFreeHost(s.p); s.p = nullptr; s.d = nullptr; cudaGetLastError(); } }
  if (!s.cap || bytes > s.cap / 4) return nullptr;
  size_t at = (s.pos + 15) & ~(size_t)15;
  if (at + bytes > s.cap) { // a new lap: what is laid goes now, then wait until every copy and kernel of the last lap is done
    if (!stageFlush() || !ok(cudaStreamSynchronize(cudaStreamPerThread), what)) { r = false; return nullptr; }
    s.pos = s.sent = 0; at = 0; }
  *host = s.p + at; s.pos = at + bytes;
  return s.d + at;
}
static const void* stageUp(const void* h, size_t bytes, bool& r, const char* what) {
  void* at = nullptr; void* d = stageReserve(bytes, &at, r, what); if (d) std::memcpy(at, h, bytes); return d;
}

// The kernels run on the per-thread default stream (nvcc --default-stream per-thread), so frames AE draws at once do not
// wait for each other; this makes that stream wait for AE's
bool waitForStream(void* stream) {
  if (!stream) return true; cudaEvent_t e = nullptr;
  bool r = ok(cudaEventCreateWithFlags(&e, cudaEventDisableTiming), "event") && ok(cudaEventRecord(e, (cudaStream_t)stream), "event") && ok(cudaStreamWaitEvent(cudaStreamPerThread, e, 0), "wait");
  if (e) cudaEventDestroy(e); return r;
}

// docs/12 step 6: K1 contour tracing on the device. One item per cell of the padded grid; the links go to a list (the
// first pass only counts them), which the host joins into loops (fd::linkContours: the order does not matter)
__global__ void kK1(int w, int h, double T, const float* a, unsigned long long* count, fd::ContourLink* out, unsigned long long cap) {
  const int X = blockIdx.x * blockDim.x + threadIdx.x, Y = blockIdx.y; if (X > w || Y > h) return;
  long long la[2], lb[2]; float pa[4], pb[4]; const int nl = fd_k1_cell(X, Y, a, w, h, T, la, lb, pa, pb); if (!nl) return;
  const unsigned long long k = atomicAdd(count, (unsigned long long)nl); if (!out || k + nl > cap) return;
  for (int q = 0; q < nl; q++) { fd::ContourLink L; L.a = la[q]; L.b = lb[q]; L.ax = pa[2 * q]; L.ay = pa[2 * q + 1]; L.bx = pb[2 * q]; L.by = pb[2 * q + 1]; out[k + q] = L; }
}
bool contoursFromWorld(const void* src, int srcPitchPx, int iw, int ih, int offx, int offy, int bw, int bh, double T, fd::Loops& loops, float inLevels) {
  fd::ProfScope ps("contours.device");
  float* d = nullptr; unsigned long long* cnt = nullptr; fd::ContourLink* L = nullptr; const size_t bytes = (size_t)bw * bh * sizeof(float);
  if (!ok(devAlloc((void**)&d, bytes), "cudaMalloc alpha")) return false;
  bool r = ok(devAlloc((void**)&cnt, 8), "cudaMalloc contours") && ok(cudaMemset(d, 0, bytes), "cudaMemset alpha") && ok(cudaMemset(cnt, 0, 8), "cudaMemset contours");
  if (r && iw > 0 && ih > 0) { const dim3 b(16, 16), g((iw + 15) / 16, (ih + 15) / 16);
    FD_LAUNCH(kExtractAlpha, g, b)((const float4*)src, srcPitchPx, iw, ih, d, bw, offx, offy, inLevels); r = ok(cudaGetLastError(), "kExtractAlpha"); }
  const dim3 g1((unsigned)((bw + 1 + 127) / 128), (unsigned)(bh + 1));
  unsigned long long n = 0;
  if (r) { FD_LAUNCH(kK1, g1, 128)(bw, bh, T, d, cnt, nullptr, 0); r = ok(cudaGetLastError(), "kK1") && ok(cudaMemcpy(&n, cnt, 8, cudaMemcpyDeviceToHost), "down contours"); }
  std::vector<fd::ContourLink> h;
  if (r && n) { r = ok(devAlloc((void**)&L, n * sizeof(fd::ContourLink)), "cudaMalloc contours") && ok(cudaMemset(cnt, 0, 8), "cudaMemset contours");
    if (r) { FD_LAUNCH(kK1, g1, 128)(bw, bh, T, d, cnt, L, n); r = ok(cudaGetLastError(), "kK1"); }
    if (r) { h.resize(n); r = ok(cudaMemcpy(h.data(), L, n * sizeof(fd::ContourLink), cudaMemcpyDeviceToHost), "down contours"); } }
  devFree(d); devFree(cnt); devFree(L);
  if (r) { fd::ProfScope pl("contours.link"); loops = fd::linkContours(h); }
  return r;
}

// A-11 composite (the same arithmetic as fd::compositePixel), one output pixel per thread
__global__ void kComposite(const float4* src, int sp, int ix0, int iy0, int iw, int ih, float4* dst, int dp, int ox0, int oy0, int ow, int oh,
                           const float* SP, const float* SA, int bw, int wx0, int wy0, CompositeParams cp) {
  const int x = blockIdx.x * blockDim.x + threadIdx.x, y = blockIdx.y * blockDim.y + threadIdx.y;
  if (x >= ow || y >= oh) return;
  const int lx = x + ox0, ly = y + oy0;
  float sb = 0, sg = 0, sr = 0, sa = 0;    // straight source
  if (lx >= ix0 && lx < ix0 + iw && ly >= iy0 && ly < iy0 + ih) {
    float4 p = src[(size_t)(ly - iy0) * sp + (lx - ix0)];
    p.x = inLevel(p.x, cp.inLevels); p.y = inLevel(p.y, cp.inLevels); p.z = inLevel(p.z, cp.inLevels); p.w = inLevel(p.w, cp.inLevels); sa = p.w;
    if (cp.premultiplied) { if (sa > 1e-6f) { sb = p.x / sa; sg = p.y / sa; sr = p.z / sa; } } else { sb = p.x; sg = p.y; sr = p.z; } }
  const size_t bi = (size_t)(ly - wy0) * bw + (lx - wx0);
  const float as0 = sa, as = as0 * cp.srcOp;
  const float pr = sr * as, pg = sg * as, pb = sb * as;
  float ab = SA[bi] * cp.borderOp, br = SP[bi * 3] * cp.borderOp, bg = SP[bi * 3 + 1] * cp.borderOp, bb = SP[bi * 3 + 2] * cp.borderOp;
  if (cp.compMode == 2) { ab *= as0; br *= as0; bg *= as0; bb *= as0; }
  float orr, og, ob, oa;
  if (cp.compMode == 0) { const float k = 1 - as; orr = pr + br * k; og = pg + bg * k; ob = pb + bb * k; oa = as + ab * k; }
  else { const float k = 1 - ab; orr = br + pr * k; og = bg + pg * k; ob = bb + pb * k; oa = ab + as * k; }
  oa = fminf(fmaxf(oa, 0.0f), 1.0f);
  float4 o;
  if (cp.premultiplied) { o.x = ob; o.y = og; o.z = orr; o.w = oa; }   // premultiplied out
  else if (oa > 1e-6f) { o.x = ob / oa; o.y = og / oa; o.z = orr / oa; o.w = oa; } else { o.x = o.y = o.z = 0; o.w = oa; }
  dst[(size_t)y * dp + x] = o;
}

bool composite(const void* src, int srcPitchPx, int ix0, int iy0, int iw, int ih, void* dst, int dstPitchPx, int ox0, int oy0, int ow, int oh,
               const float* hostSP, const float* hostSA, int bw, int bh, int wx0, int wy0, const CompositeParams& cp) {
  float *dSP = nullptr, *dSA = nullptr; const size_t n = (size_t)bw * bh;
  bool r = ok(devAlloc((void**)&dSP, n * 3 * sizeof(float)), "cudaMalloc SP") && ok(devAlloc((void**)&dSA, n * sizeof(float)), "cudaMalloc SA");
  if (r) r = ok(cudaMemcpy(dSP, hostSP, n * 3 * sizeof(float), cudaMemcpyHostToDevice), "upload SP") && ok(cudaMemcpy(dSA, hostSA, n * sizeof(float), cudaMemcpyHostToDevice), "upload SA");
  if (r && ow > 0 && oh > 0) { const dim3 b(16, 16), g((ow + 15) / 16, (oh + 15) / 16);
    FD_LAUNCH(kComposite, g, b)((const float4*)src, srcPitchPx, ix0, iy0, iw, ih, (float4*)dst, dstPitchPx, ox0, oy0, ow, oh, dSP, dSA, bw, wx0, wy0, cp);
    r = ok(cudaGetLastError(), "kComposite"); }
  if (r) r = ok(cudaStreamSynchronize(cudaStreamPerThread), "sync composite"); // (this thread's own work: frames drawn at once do not wait for each other)
  devFree(dSP); devFree(dSA); return r;
}

bool compositeDevice(const void* src, int srcPitchPx, int ix0, int iy0, int iw, int ih, void* dst, int dstPitchPx, int ox0, int oy0, int ow, int oh,
                     const float* devSP, const float* devSA, int bw, int bh, int wx0, int wy0, const CompositeParams& cp) {
  bool r = true;
  if (ow > 0 && oh > 0) { const dim3 b(16, 16), g((ow + 15) / 16, (oh + 15) / 16);
    FD_LAUNCH(kComposite, g, b)((const float4*)src, srcPitchPx, ix0, iy0, iw, ih, (float4*)dst, dstPitchPx, ox0, oy0, ow, oh, devSP, devSA, bw, wx0, wy0, cp);
    r = ok(cudaGetLastError(), "kComposite"); }
  if (r) r = ok(cudaStreamSynchronize(cudaStreamPerThread), "sync composite"); // (this thread's own work: frames drawn at once do not wait for each other)
  return r;
}

void* devUpload(const void* host, size_t bytes) { void* d = nullptr; if (cudaMalloc(&d, bytes) != cudaSuccess) return nullptr;
  if (cudaMemcpy(d, host, bytes, cudaMemcpyHostToDevice) != cudaSuccess) { cudaFree(d); return nullptr; } return d; }
bool devDownload(void* host, const void* dev, size_t bytes) { return ok(cudaMemcpy(host, dev, bytes, cudaMemcpyDeviceToHost), "download"); }
bool readWorld(const void* mem, int pitchPx, int w, int h, void* stream, float* host) {
  if (stream && !ok(cudaStreamSynchronize((cudaStream_t)stream), "sync world")) return false;
  return ok(cudaMemcpy2D(host, (size_t)w * 16, mem, (size_t)pitchPx * 16, (size_t)w * 16, h, cudaMemcpyDeviceToHost), "read world") && ok(cudaStreamSynchronize(cudaStreamPerThread), "sync read");
}
void devRelease(void* dev) { if (dev) cudaFree(dev); }

// docs/12 K11 (src/kernels/fd_k_island.h): one thread per pixel of the island's window
__global__ void kK11(FdK11P P, FdK11B b) {
  const int xx = blockIdx.x * blockDim.x + threadIdx.x, yy = blockIdx.y * blockDim.y + threadIdx.y;
  if (xx >= P.mw || yy >= P.mh) return;
  fd_k11_item(xx, yy, &P, &b);
}

// docs/12 K2 (rasterize: one thread per row), K10 (box blur: one thread per line), K3a (an island's base and V)
__global__ void kK2(int mh, int mw, const double* pieces, const int* rowStart, const int* rowItems, float* acc, float* out) {
  const int y = blockIdx.x * blockDim.x + threadIdx.x; if (y >= mh) return;
  fd_k2_row(y, mw, pieces, rowStart, rowItems, acc + (size_t)y * (mw + 2), out + (size_t)y * mw);
}
__global__ void kK10(int lines, int horiz, int w, int h, double a, float* buf, float* f, float* o, double* C) {
  const int li = blockIdx.x * blockDim.x + threadIdx.x; if (li >= lines) return; const int n = horiz ? w : h;
  fd_k10_line(li, horiz, w, h, a, buf, f + (size_t)li * n, o + (size_t)li * n, C + (size_t)li * (n + 1));
}
__global__ void kKPrep(FdKPrepP P, const float* nearM, const float* farBlur, const float* farM, float* base, float* V) {
  const int m = blockIdx.x * blockDim.x + threadIdx.x; if (m >= P.n) return;
  fd_kprep_item(m, &P, nearM, farBlur, farM, base, V);
}

// docs/12 step 4: an island's contours drawn on the device (src/kernels/fd_k_path.h, fd_k_smooth.h), many contours per
// launch: every launch costs some 65 us of waiting under WDDM whatever its size, and one island has 5 to 13 of them per
// contour. Each contour is a PathJob with buffers of its own. A block of threads belongs to one job (map: block -> job;
// b0, c0: the job's first block), one item per pixel of the contour's window (or per row, per cell). The items' arithmetic
// is the kernels' own; kb67 lays the contours into an island pixel in their order, as one launch after the other did.
struct PathJob { FdPathP P; FdTable T; FdAlongP C; FdPathB b; int n, nc, b0, c0, kh, R; int* used; int* cellN; int* cellItems;
                 const float* Ls; float *X, *Y, *X2, *Y2, *sG; const float *a2, *b2; float* memb2; };
struct RasterJob { int mh, mw, b0; const double* pieces; const int* rowStart; const int* rowItems; float* acc; float* out; };
#define FD_JOB_Q const int j = map[blockIdx.x]; const PathJob* J = jobs + j; const int q = ((int)blockIdx.x - J->b0) * (int)blockDim.x + (int)threadIdx.x; if (q >= J->n) return
__global__ void kbRaster(const RasterJob* jobs, const int* map) {
  const RasterJob* J = jobs + map[blockIdx.x]; const int y = ((int)blockIdx.x - J->b0) * (int)blockDim.x + (int)threadIdx.x; if (y >= J->mh) return;
  fd_k2_row(y, J->mw, J->pieces, J->rowStart, J->rowItems, J->acc + (size_t)y * (J->mw + 2), J->out + (size_t)y * J->mw);
}
__global__ void kbMemb2(const PathJob* jobs, const int* map) { FD_JOB_Q; fd_k4_memb2(q, J->a2, J->b2, J->memb2); }
__global__ void kbBand(const PathJob* jobs, const int* map) { FD_JOB_Q;
  if (fd_k4_band(q, &J->P, &J->b)) { fd_k4_near(q, &J->P, &J->T, &J->b); if (J->used) J->used[fd_pathCell(&J->P, q)] = 1; }
}
__global__ void kbK5Init(const PathJob* jobs, const int* map) { FD_JOB_Q; fd_k5_init(q, J->b.lab, J->b.sRaw, J->Ls, J->X, J->Y); }
__global__ void kbK5Px(const PathJob* jobs, const int* map, int horiz) { FD_JOB_Q; // rows into X2, Y2, then columns back
  if (horiz) fd_k5_px(q, 1, J->P.kw, J->kh, J->R, J->b.lab, J->X, J->Y, J->X2, J->Y2); else fd_k5_px(q, 0, J->P.kw, J->kh, J->R, J->b.lab, J->X2, J->Y2, J->X, J->Y);
}
__global__ void kbK5Out(const PathJob* jobs, const int* map) { FD_JOB_Q; fd_k5_out(q, J->b.lab, J->X, J->Y, J->Ls, J->sG); }
__global__ void kbCells(const PathJob* jobs, const int* map) {
  const PathJob* J = jobs + map[blockIdx.x]; const int c = ((int)blockIdx.x - J->c0) * (int)blockDim.x + (int)threadIdx.x; if (c >= J->nc) return;
  fd_k6_cell(c, &J->P, &J->T, J->used, J->cellN, J->cellItems);
}
__global__ void kb67(const PathJob* jobs, int nj, int mw, int mh) { // one thread per island pixel
  const int x = blockIdx.x * blockDim.x + threadIdx.x, y = blockIdx.y * blockDim.y + threadIdx.y; if (x >= mw || y >= mh) return;
  for (int j = 0; j < nj; j++) { const PathJob* J = jobs + j; const int kx = x - (J->P.Kx0 - J->P.bx0), ky = y - (J->P.Ky0 - J->P.by0);
    if (kx >= 0 && kx < J->P.kw && ky >= 0 && ky < J->kh) fd_k67_item(ky * J->P.kw + kx, &J->P, &J->T, &J->C, &J->b); }
}
__global__ void kK5Init(int n, const int* lab, const float* s, const float* Ls, float* X, float* Y) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x; if (i >= n) return; fd_k5_init(i, lab, s, Ls, X, Y);
}
__global__ void kK5Px(int n, int horiz, int w, int h, int R, const int* lab, const float* Xi, const float* Yi, float* Xo, float* Yo) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x; if (i >= n) return; fd_k5_px(i, horiz, w, h, R, lab, Xi, Yi, Xo, Yo);
}
__global__ void kK5Out(int n, const int* lab, const float* X, const float* Y, const float* Ls, float* sS) {
  const int i = blockIdx.x * blockDim.x + threadIdx.x; if (i >= n) return; fd_k5_out(i, lab, X, Y, Ls, sS);
}
__global__ void kPathDbg(int q, FdPathP P, FdTable T, FdPathB b) { // debug: one pixel's feet and the pieces' answers
  FdFoot F[FD_MAXF]; const int nf = fd_feet(q, &P, &T, &b, F); const float sc = b.sG ? b.sG[q] : b.sRaw[q];
  if (b.cellN) { const int c = fd_pathCell(&P, q); float qx, qy; fd_pathXY(&P, q, &qx, &qy);
    for (int j = 0; j < b.cellN[c]; j++) { const int i = b.cellItems[c * P.cellCap + j], pv = (i - 1 + T.n) % T.n; const float rx = qx - T.pts[2 * i], ry = qy - T.pts[2 * i + 1];
      printf("gpu cell seg %d: al %.9g len %.9g e0 %.9g t %.9g\n", i, rx * T.u[2 * i] + ry * T.u[2 * i + 1], T.len[i], (qx - T.pts[2 * pv]) * T.u[2 * pv] + (qy - T.pts[2 * pv + 1]) * T.u[2 * pv + 1] - T.len[pv], rx * T.nr[2 * i] + ry * T.nr[2 * i + 1]); } }
  for (int f = 0; f < nf; f++) { printf("gpu foot %d: s %.4f g %.4f t %.4f bw %.4f M %.4f all %d\n", f, F[f].s, F[f].g, F[f].t, F[f].bw, fd_nearM(&P, &T, F[f].g), fd_nearAll(&P, &T, fd_nearM(&P, &T, F[f].g)));
    for (int pi = 0; pi < P.np; pi++) { FdEvalR e; const int ok = fd_evalPiece(&P, &T, b.pcs + pi, F[f].s, F[f].g, F[f].t, sc, &e);
      if (ok) printf("  piece %d [%.3f %.3f] near %d: dd %.4f d2v %.4f s %.4f\n", pi, b.pcs[pi].l0, b.pcs[pi].l1, fd_isNear(&P, &T, b.pcs + pi, F[f].s, fd_nearM(&P, &T, F[f].g)), e.dd, e.d2v, e.s); } }
}
// docs/12 step 5: K12 halftone and its coverage NC
__global__ void kNC(int n, int mw, int bx0, int by0, int bw, int farOuter, const float* nearM, float* NC) {
  const int m = blockIdx.x * blockDim.x + threadIdx.x; if (m >= n) return; fd_knc_item(m, mw, bx0, by0, bw, farOuter, nearM, NC);
}
__global__ void kFill(size_t n, float v, float* a) { const size_t i = (size_t)blockIdx.x * blockDim.x + threadIdx.x; if (i < n) a[i] = v; }
__global__ void kBounds(int bw, int bh, const float* SA, int* box) { // atomic min / max of the drawn pixels' x, y
  const int x = blockIdx.x * blockDim.x + threadIdx.x, y = blockIdx.y; if (x >= bw || y >= bh) return;
  if (SA[(size_t)y * bw + x] > 0.002f) { atomicMin(box, x); atomicMin(box + 1, y); atomicMax(box + 2, x); atomicMax(box + 3, y); }
}
__global__ void kK12Cell(int nc, FdK12P P, const float* SP, const float* SA, const float* NC, const float* R, float* cell) {
  const int ci = blockIdx.x * blockDim.x + threadIdx.x; if (ci >= nc) return; fd_k12_cell(ci, &P, SP, SA, NC, R, cell);
}
__global__ void kK12Px(FdK12P P, const float* cell, const float* NC, float* SP, float* SA) {
  const int x = blockIdx.x * blockDim.x + threadIdx.x, y = blockIdx.y * blockDim.y + threadIdx.y; if (x >= P.bw || y >= P.bh) return; fd_k12_px(x, y, &P, cell, NC, SP, SA);
}
// docs/12 step 5: K8o, the colour along the border's own outline
__global__ void kKoNear(int n, FdKoP P, FdKoB b) { const int m = blockIdx.x * blockDim.x + threadIdx.x; if (m >= n) return; fd_ko_near(m, &P, &b); }
__global__ void kKoCol(int n, FdKoB b, const float* sS) { const int m = blockIdx.x * blockDim.x + threadIdx.x; if (m >= n) return; fd_ko_col(m, &b, sS); }
__global__ void kMinV(int n, float* V, const float* V2) { const int m = blockIdx.x * blockDim.x + threadIdx.x; if (m >= n) return; V[m] = FD_SMIN(V[m], V2[m]); }

struct Accel : public fd::Accel {
  // debug: FD_DEBUG_FAIL=<call>[:<n>] makes the n-th call (default the first) of that method in each render fail, to try the host's fall-back
  char failName[64] = ""; int failAt = 0, failCount = 0;
  Accel() { if (const char* f = std::getenv("FD_DEBUG_FAIL")) { std::snprintf(failName, sizeof(failName), "%s", f); char* c = std::strchr(failName, ':'); failAt = 1; if (c) { *c = 0; failAt = std::atoi(c + 1); } } }
  bool failHere(const char* name) { if (!failName[0] || std::strcmp(name, failName)) return false; if (++failCount != failAt) return false; std::snprintf(gErr, sizeof(gErr), "debug failure in %s", name); std::fprintf(stderr, "FD_DEBUG_FAIL: %s (call %d) failed\n", name, failCount); return true; }
  // device buffers kept between calls (grown when needed)
  struct Buf { void* p = nullptr; size_t cap = 0; };
  Buf bufs[100];
  // a buffer grows by half again what is asked (allocating on the device is slow, and the sizes vary from call to call)
  void* need(int i, size_t bytes) { Buf& b = bufs[i]; if (b.cap < bytes) { devFree(b.p); b.p = nullptr; b.cap = 0; const size_t want = bytes + bytes / 2;
      if (devAlloc(&b.p, want) != cudaSuccess) { b.p = nullptr; if (devAlloc(&b.p, bytes) != cudaSuccess) return nullptr; b.cap = bytes; } else b.cap = want; } return b.p; }
  ~Accel() { for (auto& b : bufs) devFree(b.p); }
  // docs/12: the border buffer on the device (slots 16, 17), the island inputs (slots 18..27)
  int borderW = 0, borderH = 0;
  bool borderBegin(int bw, int bh) override {
    borderW = borderH = 0; ncOn = false; failCount = 0; const size_t n = (size_t)bw * bh; if (!n) return false; // (FD_DEBUG_FAIL counts per render)
    float* sp = (float*)need(16, n * 12); float* sa = (float*)need(17, n * 4);
    if (!sp || !sa) { std::snprintf(gErr, sizeof(gErr), "cudaMalloc border"); return false; }
    if (!ok(cudaMemsetAsync(sp, 0, n * 12, 0), "clear border") || !ok(cudaMemsetAsync(sa, 0, n * 4, 0), "clear border")) return false;
    borderW = bw; borderH = bh; return true;
  }
  bool islandK11(const FdK11Pd& Pd, const IslandIn& in) override {
    if (failHere("islandK11")) return false;
    if (!borderW) return false;
    FdK11P P; FD_PARAMS_COPY(FD_K11_FIELDS, P, Pd);
    const size_t n = (size_t)P.mw * P.mh; if (!n) return true;
    int slot = 18; bool r = true;
    auto up = [&](const float* h, size_t count) -> const float* { if (!h || !r) return nullptr;
      if (const void* a = count ? stageUp(h, count * 4, r, "up island") : nullptr) { slot++; return (const float*)a; } if (!r) return nullptr;
      float* d = (float*)need(slot++, std::max<size_t>(1, count) * 4);
      if (!d) { r = false; std::snprintf(gErr, sizeof(gErr), "cudaMalloc island"); return nullptr; }
      if (count) r = ok(cudaMemcpy(d, h, count * 4, cudaMemcpyHostToDevice), "up island"); return d; };
    FdK11B b; std::memset(&b, 0, sizeof(b));
    const bool fromPrep = !in.base && islandReady && islandW == P.mw && islandH == P.mh; // the island's masks are already on the device
    if (!in.base && !fromPrep) { std::snprintf(gErr, sizeof(gErr), "island masks missing"); return false; }
    b.base = fromPrep ? (const float*)bufs[36].p : up(in.base, n); b.V = fromPrep ? (const float*)bufs[37].p : up(in.V, n);
    if (fromPrep && pathOn && pathAcc && !in.accR) { // the colour sums the island's contours left on the device
      b.accR = (const float*)bufs[49].p; b.accG = (const float*)bufs[50].p; b.accB = (const float*)bufs[51].p; b.accA = (const float*)bufs[52].p; b.accW = (const float*)bufs[53].p; }
    else { b.accR = up(in.accR, n); b.accG = up(in.accG, n); b.accB = up(in.accB, n); b.accA = up(in.accA, n); b.accW = up(in.accW, n); }
    b.OC = !in.OC && fromPrep && ocOn ? (const float*)bufs[97].p : up(in.OC, n * 4); b.acSM = in.acSM ? up(in.acSM, n) : fromPrep && islandAcross ? (const float*)bufs[35].p : nullptr; b.lut = up(in.lut, (size_t)in.lutN * 4);
    if (in.acSeg && in.nSeg > 0) { // K9: segments and grid relative to the first segment's start (single precision)
      const double ox = in.acSeg[0], oy = in.acSeg[1]; std::vector<float> f((size_t)in.nSeg * 4);
      for (int i = 0; i < in.nSeg; i++) { f[4 * i] = (float)(in.acSeg[4 * i] - ox); f[4 * i + 1] = (float)(in.acSeg[4 * i + 1] - oy); f[4 * i + 2] = (float)(in.acSeg[4 * i + 2] - ox); f[4 * i + 3] = (float)(in.acSeg[4 * i + 3] - oy); }
      b.acSeg = up(f.data(), f.size());
      auto upi = [&](const int* h, size_t count) -> const int* { if (!h || !r) return nullptr;
        if (const void* a = count ? stageUp(h, count * 4, r, "up island") : nullptr) { slot++; return (const int*)a; } if (!r) return nullptr;
        int* d = (int*)need(slot++, std::max<size_t>(1, count) * 4);
        if (!d) { r = false; std::snprintf(gErr, sizeof(gErr), "cudaMalloc island"); return nullptr; }
        if (count) r = ok(cudaMemcpy(d, h, count * 4, cudaMemcpyHostToDevice), "up island"); return d; };
      b.gStart = upi(in.gStart, (size_t)in.nCell + 1); b.gItems = upi(in.gItems, (size_t)in.nItems);
      P.gox = (float)ox; P.goy = (float)oy; P.gx0 = (float)(Pd.gx0 - ox); P.gy0 = (float)(Pd.gy0 - oy); }
    if (!r) return false;
    b.SP = (float*)bufs[16].p; b.SA = (float*)bufs[17].p;
    const dim3 bl(16, 16), g((P.mw + 15) / 16, (P.mh + 15) / 16);
    FD_LAUNCH(kK11, g, bl)(P, b); return ok(cudaGetLastError(), "kK11");
  }
  bool borderDownload(float* SP, float* SA) override {
    if (!borderW) return false; const size_t n = (size_t)borderW * borderH;
    return ok(cudaMemcpy(SP, bufs[16].p, n * 12, cudaMemcpyDeviceToHost), "down border") && ok(cudaMemcpy(SA, bufs[17].p, n * 4, cudaMemcpyDeviceToHost), "down border");
  }
  bool borderDevice(const float** SP, const float** SA) override {
    if (!borderW) return false; *SP = (const float*)bufs[16].p; *SA = (const float*)bufs[17].p; return true;
  }
  // docs/12 step 2: an island's masks on the device (slots 32..47): rasterized edges, blur, base and V; K11 then reads
  // them when its IslandIn::base is null
  bool islandReady = false, islandAcross = false; int islandW = 0, islandH = 0;
  float* rasterDev(const RasterIn& R, int mw, int mh, int slotOut, bool& r) {
    float* out = (float*)need(slotOut, (size_t)mw * mh * 4); if (!out) { r = false; return nullptr; }
    if (!R.nPieces) { r = r && ok(cudaMemsetAsync(out, 0, (size_t)mw * mh * 4, 0), "clear raster"); return out; }
    float* acc = (float*)need(43, (size_t)mh * (mw + 2) * 4);
    if (!acc) { r = false; std::snprintf(gErr, sizeof(gErr), "cudaMalloc raster"); return nullptr; }
    const double* dp = upT<double>(40, R.pieces, (size_t)R.nPieces * 4, r, "up pieces"); const int* ds = upT<int>(41, R.rowStart, (size_t)mh + 1, r, "up rows");
    const int* di = upT<int>(42, R.rowItems, (size_t)R.nItems, r, "up rows");
    if (r) { FD_LAUNCH(kK2, (mh + 63) / 64, 64)(mh, mw, dp, ds, di, acc, out); r = ok(cudaGetLastError(), "kK2"); }
    return out;
  }
  bool islandPrep(const IslandPrepIn& in) override {
    if (failHere("islandPrep")) return false;
    islandReady = false; pathOn = false; ocOn = false; const int mw = in.mw, mh = in.mh; const size_t n = (size_t)mw * mh; if (!n) return false;
    bool r = true;
    const float* nearM = rasterDev(in.nearR, mw, mh, 32, r);
    if (r && in.nc) { if (!ncOn) { std::snprintf(gErr, sizeof(gErr), "halftone coverage missing"); return false; }
      FD_LAUNCH(kNC, blocks(n, 256), 256)((int)n, mw, in.bx0, in.by0, borderW, in.farOuter, nearM, (float*)bufs[82].p); r = ok(cudaGetLastError(), "kNC"); }
    float* farBlur = nullptr;
    if (r && in.hasBlur) { farBlur = rasterDev(in.blurR, mw, mh, 33, r);
      if (r && in.blurA > 0) { const int Lm = std::max(mw, mh); float* f = (float*)need(44, n * 4); float* o = (float*)need(45, n * 4); // one line's scratch per line
        double* C = (double*)need(46, (n + Lm) * 8);
        if (!f || !o || !C) { r = false; std::snprintf(gErr, sizeof(gErr), "cudaMalloc blur"); }
        if (r) { FD_LAUNCH(kK10, (mh + 63) / 64, 64)(mh, 1, mw, mh, in.blurA, farBlur, f, o, C); r = ok(cudaGetLastError(), "kK10");
                 if (r) { FD_LAUNCH(kK10, (mw + 63) / 64, 64)(mw, 0, mw, mh, in.blurA, farBlur, f, o, C); r = ok(cudaGetLastError(), "kK10"); } } } }
    const float* farM = r && in.hasFar ? rasterDev(in.farR, mw, mh, 34, r) : nullptr;
    islandAcross = false; if (r && in.hasAcross) { rasterDev(in.srcR, mw, mh, 35, r); islandAcross = r; }
    float* base = (float*)need(36, n * 4); float* V = (float*)need(37, n * 4);
    if (!base || !V) { r = false; std::snprintf(gErr, sizeof(gErr), "cudaMalloc island"); }
    if (r) { FdKPrepP P; P.n = (int)n; P.farOuter = in.farOuter; P.pathMode = in.hasFar ? 0 : 1;
      FD_LAUNCH(kKPrep, (unsigned)((n + 255) / 256), 256)(P, nearM, farBlur, farM, base, V); r = ok(cudaGetLastError(), "kKPrep"); }
    if (r) { islandReady = true; islandW = mw; islandH = mh; }
    return r;
  }
  // docs/12 step 4: an island drawn per contour on the device (slots 48..79). The island's V (slot 37, from islandPrep),
  // V2 and colour sums stay there for pathEnd and islandK11.
  bool pathOn = false; int pathV2 = 0, pathAcc = 0;
  template <class T> T* needT(int slot, size_t count, bool& r, const char* what) {
    T* p = r ? (T*)need(slot, std::max<size_t>(1, count) * sizeof(T)) : nullptr; if (r && !p) { r = false; std::snprintf(gErr, sizeof(gErr), "cudaMalloc %s", what); } return p; }
  template <class T> T* upT(int slot, const T* h, size_t count, bool& r, const char* what) {
    // (read only on the device: small ones live in the stage's arena, see stageUp)
    if (r && count) { if (const void* a = stageUp(h, count * sizeof(T), r, what)) return (T*)a; if (!r) return nullptr; }
    T* d = needT<T>(slot, count, r, what); if (r && count) r = ok(cudaMemcpy(d, h, count * sizeof(T), cudaMemcpyHostToDevice), what); return d; }
  static unsigned blocks(size_t n, int b) { return (unsigned)((n + b - 1) / b); }
  // docs/12 step 5: the halftone's coverage (slot 82) next to the border buffer, the dots' table (83), radii (84), box (85)
  bool ncOn = false;
  bool ncBegin(float init) override {
    if (failHere("ncBegin")) return false;
    ncOn = false; if (!borderW) return false; const size_t n = (size_t)borderW * borderH; bool r = true;
    float* nc = needT<float>(82, n, r, "halftone"); if (!r) return false;
    FD_LAUNCH(kFill, blocks(n, 256), 256)(n, init, nc); r = ok(cudaGetLastError(), "kFill"); ncOn = r; return r;
  }
  bool ncDownload(float* NC) override {
    if (!ncOn) return false; return ok(cudaMemcpy(NC, bufs[82].p, (size_t)borderW * borderH * 4, cudaMemcpyDeviceToHost), "down halftone");
  }
  bool borderBounds(int box[4]) override {
    if (!borderW) return false; bool r = true; int* d = needT<int>(85, 4, r, "halftone"); if (!r) return false;
    const int init[4] = { borderW, borderH, -1, -1 }; r = ok(cudaMemcpy(d, init, 16, cudaMemcpyHostToDevice), "up box"); // (written by kBounds: not the stage's arena)
    if (r) { FD_LAUNCH(kBounds, dim3((unsigned)blocks(borderW, 256), (unsigned)borderH), 256)(borderW, borderH, (const float*)bufs[17].p, d); r = ok(cudaGetLastError(), "kBounds"); }
    return r && ok(cudaMemcpy(box, d, 16, cudaMemcpyDeviceToHost), "down box");
  }
  bool halftone(const FdK12Pd& Pd, const float* radii) override {
    if (failHere("halftone")) return false;
    if (!borderW || !ncOn) return false; const size_t n = (size_t)borderW * borderH; bool r = true;
    float* SP = (float*)bufs[16].p; float* SA = (float*)bufs[17].p;
    if (Pd.ni <= 0 || Pd.nj <= 0) return ok(cudaMemsetAsync(SP, 0, n * 12, 0), "clear border") && ok(cudaMemsetAsync(SA, 0, n * 4, 0), "clear border");
    FdK12P P; FD_PARAMS_COPY(FD_K12_FIELDS, P, Pd); const int nc = P.ni * P.nj;
    float* cell = needT<float>(83, (size_t)nc * FD_K12_CELL, r, "halftone"); const float* R = upT<float>(84, radii, 1025, r, "halftone");
    if (!r) return false;
    FD_LAUNCH(kK12Cell, blocks(nc, 128), 128)(nc, P, SP, SA, (const float*)bufs[82].p, R, cell); r = ok(cudaGetLastError(), "kK12Cell");
    if (r) { const dim3 bl(16, 16), g((P.bw + 15) / 16, (P.bh + 15) / 16); FD_LAUNCH(kK12Px, g, bl)(P, cell, (const float*)bufs[82].p, SP, SA); r = ok(cudaGetLastError(), "kK12Px"); }
    return r;
  }
  // docs/12 step 5: an island's colours along its own outline (slots 86..98; the smoothing's scratch 75..79), left for
  // islandK11 (ocOn)
  bool ocOn = false;
  bool islandOutline(const OutlineIn& in) override {
    if (failHere("islandOutline")) return false;
    ocOn = false; if (!islandReady || in.nTab <= 0) return false;
    const int mw = islandW, mh = islandH; const size_t n = (size_t)mw * mh; bool r = true;
    // the tables relative to the first one's first point (single precision), as one block of arrays; then their views
    // (not std::vector<FdTable>: FdTable is float here and double on the CPU, and a template over it would be one
    // function for both)
    const double ox = in.tabs[0]->pts[0], oy = in.tabs[0]->pts[1];
    size_t tot = 0; for (int k = 0; k < in.nTab; k++) tot += (size_t)in.tabs[k]->n * 17;
    std::vector<float> h(tot); size_t off = 0; std::vector<size_t> offs(in.nTab);
    for (int k = 0; k < in.nTab; k++) { const fd::PathTable& T = *in.tabs[k]; const int nn = T.n; offs[k] = off; float* hp = h.data() + off;
      float *hu = hp + 2 * nn, *hn = hu + 2 * nn, *hl = hn + 2 * nn, *ht = hl + nn, *hs = ht + nn, *ha = hs + nn, *hA = ha + nn, *hS = hA + nn, *hc = hS + nn, *he = hc + nn, *h0 = he + nn, *h1 = h0 + nn;
      for (int i = 0; i < nn; i++) { hp[2 * i] = (float)(T.pts[2 * i] - ox); hp[2 * i + 1] = (float)(T.pts[2 * i + 1] - oy); hu[2 * i] = (float)T.u[2 * i]; hu[2 * i + 1] = (float)T.u[2 * i + 1];
        hn[2 * i] = (float)T.nr[2 * i]; hn[2 * i + 1] = (float)T.nr[2 * i + 1]; hl[i] = (float)T.len[i]; ht[i] = (float)T.theta[i]; hs[i] = (float)T.sh[i]; ha[i] = (float)T.arc[i];
        hA[i] = (float)T.Sarc[i]; hS[i] = (float)T.Sseg[i]; hc[i] = (float)T.c[i]; he[i] = (float)(T.Sseg[i] + T.c[i]);
        const int pa = (i - 1 + nn) % nn; double s0 = T.Sseg[pa] + T.len[pa] - T.sh[pa]; if (i == 0) s0 -= T.L; h0[i] = (float)s0; h1[i] = (float)(T.Sseg[i] - T.sh[i]); }
      off += (size_t)nn * 17; }
    const float* dT = upT<float>(90, h.data(), h.size(), r, "outline");
    size_t convTot = 0; for (int k = 0; k < in.nTab; k++) convTot += (size_t)in.tabs[k]->n;
    std::vector<signed char> hconv(convTot); { size_t o = 0; for (int k = 0; k < in.nTab; k++) { std::memcpy(hconv.data() + o, in.tabs[k]->conv.data(), (size_t)in.tabs[k]->n); o += (size_t)in.tabs[k]->n; } }
    const signed char* dC = upT<signed char>(91, hconv.data(), hconv.size(), r, "outline");
    if (!r) return false;
    std::vector<char> tv((size_t)in.nTab * sizeof(FdTable)); std::vector<char> av((size_t)in.nTab * sizeof(FdAlongP));
    { size_t o = 0; for (int k = 0; k < in.nTab; k++) { const fd::PathTable& T = *in.tabs[k]; const int nn = T.n; const float* d = dT + offs[k]; FdTable v; std::memset(&v, 0, sizeof(v));
        v.n = nn; v.L = (float)T.L; v.Dc = (float)T.Dc; v.aD = (float)T.aD; v.pts = d; v.u = d + 2 * nn; v.nr = d + 4 * nn; v.len = d + 6 * nn; v.theta = d + 7 * nn; v.sh = d + 8 * nn;
        v.arc = d + 9 * nn; v.Sarc = d + 10 * nn; v.Sseg = d + 11 * nn; v.c = d + 12 * nn; v.Send = d + 13 * nn; v.vs0 = d + 14 * nn; v.vs1 = d + 15 * nn; v.conv = dC + o; o += nn;
        std::memcpy(tv.data() + (size_t)k * sizeof(FdTable), &v, sizeof(v));
        FdAlongP a; FD_PARAMS_COPY(FD_ALONG_FIELDS, a, in.along[k]); std::memcpy(av.data() + (size_t)k * sizeof(FdAlongP), &a, sizeof(a)); } }
    FdKoB b; std::memset(&b, 0, sizeof(b));
    b.tabs = (const FdTable*)upT<char>(92, tv.data(), tv.size(), r, "outline"); b.along = (const FdAlongP*)upT<char>(93, av.data(), av.size(), r, "outline");
    b.base = (const float*)bufs[36].p; b.V = (const float*)bufs[37].p;
    b.gStart = upT<int>(86, in.gStart, (size_t)in.nCell + 1, r, "outline"); b.gItems = upT<int>(87, in.gItems, (size_t)in.nItems, r, "outline");
    b.segT = upT<int>(88, in.segT, (size_t)in.nSeg, r, "outline"); b.segI = upT<int>(89, in.segI, (size_t)in.nSeg, r, "outline");
    b.lut = upT<float>(94, in.lut, (size_t)in.lutN * 4, r, "outline");
    b.lab = needT<int>(95, n, r, "outline"); b.sR = needT<float>(96, n, r, "outline"); b.OC = needT<float>(97, n * 4, r, "outline");
    std::vector<float> Ls(in.nTab); for (int k = 0; k < in.nTab; k++) Ls[k] = (float)in.tabs[k]->L; const float* dL = upT<float>(98, Ls.data(), Ls.size(), r, "outline");
    float* X = needT<float>(75, n, r, "smooth"); float* Y = needT<float>(76, n, r, "smooth"); float* X2 = needT<float>(77, n, r, "smooth"); float* Y2 = needT<float>(79, n, r, "smooth");
    float* sS = needT<float>(99, n, r, "outline");
    if (!r) return false;
    FdKoP P; FD_PARAMS_COPY(FD_KO_FIELDS, P, *in.P); const FdKoPd& Pd = *in.P;
    P.xo = 0; P.yo = 0; P.w4 = (float)(Pd.w0 * Pd.xo + Pd.w2 * Pd.yo + Pd.w4 - ox); P.w5 = (float)(Pd.w1 * Pd.xo + Pd.w3 * Pd.yo + Pd.w5 - oy); P.gx0 = (float)(Pd.gx0 - ox); P.gy0 = (float)(Pd.gy0 - oy);
    FD_LAUNCH(kKoNear, blocks(n, 128), 128)((int)n, P, b); r = ok(cudaGetLastError(), "kKoNear");
    if (r) { FD_LAUNCH(kK5Init, blocks(n, 256), 256)((int)n, b.lab, b.sR, dL, X, Y); r = ok(cudaGetLastError(), "kK5Init"); }
    for (int p = 0; p < 3 && r; p++) { FD_LAUNCH(kK5Px, blocks(n, 256), 256)((int)n, 1, mw, mh, in.smoothR, b.lab, X, Y, X2, Y2); FD_LAUNCH(kK5Px, blocks(n, 256), 256)((int)n, 0, mw, mh, in.smoothR, b.lab, X2, Y2, X, Y); r = ok(cudaGetLastError(), "kK5Px"); }
    if (r) { FD_LAUNCH(kK5Out, blocks(n, 256), 256)((int)n, b.lab, X, Y, dL, sS); r = ok(cudaGetLastError(), "kK5Out"); }
    if (r) { FD_LAUNCH(kKoCol, blocks(n, 256), 256)((int)n, b, sS); r = ok(cudaGetLastError(), "kKoCol"); }
    ocOn = r; return r;
  }
  bool pathBegin(int hasV2, int acc) override {
    if (failHere("pathBegin")) return false;
    pathOn = false; pathClear(); if (!islandReady) return false;
    const size_t n = (size_t)islandW * islandH; bool r = true;
    r = ok(cudaMemsetAsync(bufs[37].p, 0, n * 4, 0), "clear V");
    if (hasV2) { float* V2 = needT<float>(48, n, r, "path"); if (r) r = ok(cudaMemsetAsync(V2, 0, n * 4, 0), "clear V2"); }
    if (acc) for (int k = 0; k < 5 && r; k++) { float* a = needT<float>(49 + k, n, r, "path"); if (r) r = ok(cudaMemsetAsync(a, 0, n * 4, 0), "clear acc"); }
    if (r) { pathOn = true; pathV2 = hasV2; pathAcc = acc; }
    return r;
  }
  // The contours given since pathBegin and not yet drawn. Their host data is gathered in blob, their device buffers are
  // places in one block (devBytes; the cells' marks apart in usedInts, cleared at once); until pathFlush a job's pointers
  // hold offsets into these (0: null, so each starts past 0). pathFlush sends the blob in one piece and launches each
  // kernel once for all of them.
  std::vector<PathJob> jobs; std::vector<RasterJob> rjobs; std::vector<char> blob; size_t devBytes = 64, usedInts = 16; bool jobsAlong = false, jobsBlur = false;
  const float* blobLutOf = nullptr; size_t blobLut = 0;
  void pathClear() { jobs.clear(); rjobs.clear(); blob.assign(16, 0); devBytes = 64; usedInts = 16; jobsAlong = jobsBlur = false; blobLutOf = nullptr; }
  template <class T> T* blobNew(size_t count, size_t* at) { const size_t o = (blob.size() + 15) & ~(size_t)15; blob.resize(o + std::max<size_t>(1, count) * sizeof(T)); *at = o; return (T*)(blob.data() + o); }
  template <class T> const T* blobAdd(const T* h, size_t count) { size_t at; T* d = blobNew<T>(count, &at); if (count) std::memcpy(d, h, count * sizeof(T)); return (const T*)at; }
  template <class T> T* devNew(size_t count) { const size_t o = devBytes; devBytes += (std::max<size_t>(1, count) * sizeof(T) + 63) & ~(size_t)63; return (T*)o; }
  template <class T> static void fix(T*& p, const void* base) { if (p) p = (T*)((size_t)base + (size_t)p); }
  static int* atUsed(size_t i) { return (int*)(i * 4); }
  const float* rasterAdd(const RasterIn& R, int mw, int mh) {
    RasterJob J; J.mh = mh; J.mw = mw; J.b0 = 0; J.out = devNew<float>((size_t)mw * mh); J.acc = devNew<float>((size_t)mh * (mw + 2));
    if (R.nPieces) { J.pieces = blobAdd(R.pieces, (size_t)R.nPieces * 4); J.rowStart = blobAdd(R.rowStart, (size_t)mh + 1); J.rowItems = blobAdd(R.rowItems, (size_t)R.nItems); }
    else { J.pieces = nullptr; J.rowStart = nullptr; J.rowItems = nullptr; } // (cleared)
    rjobs.push_back(J); return J.out;
  }
  bool pathContour(const PathIn& in) override {
    if (failHere("pathContour")) return false;
    if (!pathOn) return false;
    const fd::PathTable& T = *in.T; const FdPathPd& Pd = *in.P; const int kw = (int)Pd.kw, kh = in.kh, n = T.n; const size_t nq = (size_t)kw * kh;
    if (!nq || n <= 0 || (Pd.usePieces && in.np <= 0)) return true; // (every piece trimmed away: nothing of it shows)
    if (pathAcc && (!in.lut || in.lutN < 2)) return false;
    fd::ProfScope ps("path.gather");
    PathJob J; std::memset(&J, 0, sizeof(J)); J.n = (int)nq; J.kh = kh; J.R = in.smoothR;
    // the band's edges (and the blur's)
    const float* mMax = rasterAdd(in.maxR, kw, kh); const float* mMin = in.hasMin ? rasterAdd(in.minR, kw, kh) : nullptr;
    if (Pd.blurPath) { J.a2 = in.hasMax2 ? rasterAdd(in.max2R, kw, kh) : nullptr; J.b2 = in.hasMin2 ? rasterAdd(in.min2R, kw, kh) : nullptr; J.memb2 = devNew<float>(nq); jobsBlur = true; }
    // the contour relative to its first point (single precision), as one block of arrays
    const double ox = T.pts[0], oy = T.pts[1]; size_t hAt = 0;
    { float* hp = blobNew<float>((size_t)n * 16, &hAt);
      float *hu = hp + 2 * n, *hn = hu + 2 * n, *hl = hn + 2 * n, *ht = hl + n, *hs = ht + n, *ha = hs + n, *hA = ha + n, *hS = hA + n, *hc = hS + n, *he = hc + n, *h0 = he + n, *h1 = h0 + n;
      for (int i = 0; i < n; i++) { hp[2 * i] = (float)(T.pts[2 * i] - ox); hp[2 * i + 1] = (float)(T.pts[2 * i + 1] - oy); hu[2 * i] = (float)T.u[2 * i]; hu[2 * i + 1] = (float)T.u[2 * i + 1];
        hn[2 * i] = (float)T.nr[2 * i]; hn[2 * i + 1] = (float)T.nr[2 * i + 1]; hl[i] = (float)T.len[i]; ht[i] = (float)T.theta[i]; hs[i] = (float)T.sh[i]; ha[i] = (float)T.arc[i];
        hA[i] = (float)T.Sarc[i]; hS[i] = (float)T.Sseg[i]; hc[i] = (float)T.c[i]; he[i] = (float)(T.Sseg[i] + T.c[i]);
        const int pa = (i - 1 + n) % n; double s0 = T.Sseg[pa] + T.len[pa] - T.sh[pa]; if (i == 0) s0 -= T.L; h0[i] = (float)s0; h1[i] = (float)(T.Sseg[i] - T.sh[i]); } }
    const float* dT = (const float*)hAt; FdTable& tv = J.T; // (offsets: plain additions, as with pointers)
    tv.n = n; tv.L = (float)T.L; tv.Dc = (float)T.Dc; tv.aD = (float)T.aD; tv.pts = dT; tv.u = dT + 2 * n; tv.nr = dT + 4 * n; tv.len = dT + 6 * n; tv.theta = dT + 7 * n;
    tv.sh = dT + 8 * n; tv.arc = dT + 9 * n; tv.Sarc = dT + 10 * n; tv.Sseg = dT + 11 * n; tv.c = dT + 12 * n; tv.Send = dT + 13 * n; tv.vs0 = dT + 14 * n; tv.vs1 = dT + 15 * n;
    tv.conv = blobAdd((const signed char*)T.conv.data(), (size_t)n);
    // the contour as the CPU has it (double, absolute) for the decisions single precision cannot make (fd_feet)
    tv.ptsD = blobAdd(T.pts.data(), (size_t)n * 2); tv.uD = blobAdd(T.u.data(), (size_t)n * 2); tv.lenD = blobAdd(T.len.data(), (size_t)n); tv.shD = blobAdd(T.sh.data(), (size_t)n); tv.cD = blobAdd(T.c.data(), (size_t)n);
    FdPathP& P = J.P; FD_PARAMS_COPY(FD_PATH_FIELDS, P, Pd); FD_PARAMS_COPY(FD_ALONG_FIELDS, J.C, *in.C);
    // pixels counted from the window's corner, work space relative to the contour's first point
    P.xo = 0; P.yo = 0; P.w4 = (float)(Pd.w0 * Pd.Kx0 + Pd.w2 * Pd.Ky0 + Pd.w4 - ox); P.w5 = (float)(Pd.w1 * Pd.Kx0 + Pd.w3 * Pd.Ky0 + Pd.w5 - oy);
    P.gx0 = (float)(Pd.gx0 - ox); P.gy0 = (float)(Pd.gy0 - oy);
    FdPathB& b = J.b; b.mMax = mMax; b.mMin = mMin; b.memb2 = J.memb2;
    b.memb = devNew<float>(nq); b.lab = devNew<int>(nq); b.dK = devNew<float>(nq); b.sRaw = devNew<float>(nq);
    b.gStart = blobAdd(in.gStart, (size_t)in.nCell + 1); b.gItems = blobAdd(in.gItems, (size_t)in.nItems);
    { const double wd[8] = { Pd.w0, Pd.w1, Pd.w2, Pd.w3, Pd.w4, Pd.w5, (double)Pd.Kx0, (double)Pd.Ky0 }; b.wD = blobAdd(wd, 8); }
    if (in.gAlong) { const float L1 = (float)T.L; J.Ls = blobAdd(&L1, 1); J.X = devNew<float>(nq); J.Y = devNew<float>(nq); J.X2 = devNew<float>(nq); J.Y2 = devNew<float>(nq); J.sG = devNew<float>(nq); b.sG = J.sG; jobsAlong = true; }
    if (Pd.usePieces && in.np > 0) { const int nc = (int)Pd.cw * (int)Pd.ch; J.nc = nc; P.cellCap = 64;
      J.used = atUsed(usedInts); usedInts += (size_t)nc; J.cellN = devNew<int>((size_t)nc); J.cellItems = devNew<int>((size_t)nc * P.cellCap); b.cellN = J.cellN; b.cellItems = J.cellItems;
      size_t at; { FdPiece* pc = blobNew<FdPiece>((size_t)in.np, &at);
        for (int i = 0; i < in.np; i++) { const fd::Piece& v = in.vis[i]; pc[i] = FdPiece{ (float)v.l0, (float)v.l1, (float)v.s0, (float)v.s1, (float)v.aS, (float)v.aE, (float)v.cF, v.zero ? 1 : 0, v.isShort ? 1 : 0 }; } }
      b.pcs = (const FdPiece*)at; b.pOrd = blobAdd(in.pOrd, (size_t)in.np);
      { float* l0 = blobNew<float>((size_t)in.np, &at); for (int k = 0; k < in.np; k++) l0[k] = (float)in.vis[in.pOrd[k]].l0; } b.pL0 = (const float*)at; }
    else { P.usePieces = 0; P.np = 0; }
    if (pathAcc) { if (blobLutOf != in.lut) { blobLut = (size_t)blobAdd(in.lut, (size_t)in.lutN * 4); blobLutOf = in.lut; } b.lut = (const float*)blobLut; }
    jobs.push_back(J);
    // (windows as large as the island each: not all of them in memory at once)
    return devBytes < (size_t)128 << 20 ? true : pathFlush();
  }
  bool pathFlush() {
    if (jobs.empty()) return true;
    bool r = true; const bool prof = fd::Prof::get().on; auto sync = [&] { if (prof) { stageFlush(); cudaStreamSynchronize(cudaStreamPerThread); } };
    std::unique_ptr<fd::ProfScope> ps(new fd::ProfScope("path.upload"));
    const int nj = (int)jobs.size();
    char* dev = needT<char>(54, devBytes, r, "path"); int* used = needT<int>(68, usedInts, r, "path cells"); if (!r) return false;
    // which job each block of threads belongs to
    std::vector<int> mapQ, mapC, mapR; std::vector<RasterJob> rs;
    for (int j = 0; j < nj; j++) { PathJob& J = jobs[j]; J.b0 = (int)mapQ.size(); mapQ.insert(mapQ.end(), blocks(J.n, 128), j); J.c0 = (int)mapC.size(); if (J.nc) mapC.insert(mapC.end(), blocks(J.nc, 64), j); }
    for (const RasterJob& R : rjobs) { if (!R.pieces) { r = r && ok(cudaMemsetAsync(dev + (size_t)R.out, 0, (size_t)R.mw * R.mh * 4, 0), "clear raster"); continue; }
      RasterJob J = R; J.b0 = (int)mapR.size(); mapR.insert(mapR.end(), blocks(J.mh, 64), (int)rs.size()); rs.push_back(J); }
    const int *dMapQ = blobAdd(mapQ.data(), mapQ.size()), *dMapC = blobAdd(mapC.data(), mapC.size()), *dMapR = blobAdd(mapR.data(), mapR.size());
    size_t jAt, rAt; blobNew<PathJob>(jobs.size(), &jAt); blobNew<RasterJob>(rs.size(), &rAt);
    // the blob's place on the device first (the pointers in it need it), then its bytes
    void* host = nullptr; char* up = r ? (char*)stageReserve(blob.size(), &host, r, "path data") : nullptr; if (!r) return false;
    const bool staged = up != nullptr; if (!staged) { up = needT<char>(64, blob.size(), r, "path data"); if (!r) return false; }
    for (PathJob& J : jobs) {
      FdTable& t = J.T; fix(t.pts, up); fix(t.u, up); fix(t.nr, up); fix(t.len, up); fix(t.theta, up); fix(t.sh, up); fix(t.arc, up); fix(t.Sarc, up); fix(t.Sseg, up); fix(t.c, up); fix(t.Send, up); fix(t.vs0, up); fix(t.vs1, up); fix(t.conv, up);
      fix(t.ptsD, up); fix(t.uD, up); fix(t.lenD, up); fix(t.shD, up); fix(t.cD, up);
      FdPathB& b = J.b; fix(b.gStart, up); fix(b.gItems, up); fix(b.wD, up); fix(b.pcs, up); fix(b.pOrd, up); fix(b.pL0, up); fix(b.lut, up); fix(J.Ls, up);
      fix(b.mMax, dev); fix(b.mMin, dev); fix(b.memb, dev); fix(b.memb2, dev); fix(b.lab, dev); fix(b.dK, dev); fix(b.sRaw, dev); fix(b.sG, dev); fix(b.cellN, dev); fix(b.cellItems, dev);
      fix(J.cellN, dev); fix(J.cellItems, dev); fix(J.X, dev); fix(J.Y, dev); fix(J.X2, dev); fix(J.Y2, dev); fix(J.sG, dev); fix(J.a2, dev); fix(J.b2, dev); fix(J.memb2, dev); fix(J.used, used);
      b.base = (const float*)bufs[36].p; b.V = (float*)bufs[37].p; b.V2 = pathV2 ? (float*)bufs[48].p : nullptr;
      if (pathAcc) { b.accR = (float*)bufs[49].p; b.accG = (float*)bufs[50].p; b.accB = (float*)bufs[51].p; b.accA = (float*)bufs[52].p; b.accW = (float*)bufs[53].p; } }
    for (RasterJob& J : rs) { fix(J.pieces, up); fix(J.rowStart, up); fix(J.rowItems, up); fix(J.acc, dev); fix(J.out, dev); }
    fix(dMapQ, up); fix(dMapC, up); fix(dMapR, up);
    std::memcpy(blob.data() + jAt, jobs.data(), jobs.size() * sizeof(PathJob)); if (!rs.empty()) std::memcpy(blob.data() + rAt, rs.data(), rs.size() * sizeof(RasterJob));
    if (staged) std::memcpy(host, blob.data(), blob.size()); else r = ok(cudaMemcpy(up, blob.data(), blob.size(), cudaMemcpyHostToDevice), "up path data");
    const PathJob* dJ = (const PathJob*)(up + jAt); const RasterJob* dR = (const RasterJob*)(up + rAt); const unsigned nbQ = (unsigned)mapQ.size(), nbC = (unsigned)mapC.size(), nbR = (unsigned)mapR.size();
    sync(); ps.reset(new fd::ProfScope("path.raster"));
    if (r && nbR) { FD_LAUNCH(kbRaster, nbR, 64)(dR, dMapR); r = ok(cudaGetLastError(), "kbRaster"); }
    if (r && jobsBlur) { FD_LAUNCH(kbMemb2, nbQ, 128)(dJ, dMapQ); r = ok(cudaGetLastError(), "kbMemb2"); }
    if (r && nbC) r = ok(cudaMemsetAsync(used, 0, usedInts * 4, 0), "clear cells");
    sync(); ps.reset(new fd::ProfScope("path.K4"));
    // K4: the band and the nearest points
    if (r) { FD_LAUNCH(kbBand, nbQ, 128)(dJ, dMapQ); r = ok(cudaGetLastError(), "kbBand"); }
    sync(); ps.reset(new fd::ProfScope("path.K5"));
    // K5: the seamless path coordinate
    if (r && jobsAlong) { FD_LAUNCH(kbK5Init, nbQ, 128)(dJ, dMapQ); r = ok(cudaGetLastError(), "kbK5Init");
      for (int p = 0; p < 3 && r; p++) { FD_LAUNCH(kbK5Px, nbQ, 128)(dJ, dMapQ, 1); FD_LAUNCH(kbK5Px, nbQ, 128)(dJ, dMapQ, 0); r = ok(cudaGetLastError(), "kbK5Px"); }
      if (r) { FD_LAUNCH(kbK5Out, nbQ, 128)(dJ, dMapQ); r = ok(cudaGetLastError(), "kbK5Out"); } }
    sync(); ps.reset(new fd::ProfScope("path.cells"));
    if (r && nbC) { FD_LAUNCH(kbCells, nbC, 64)(dJ, dMapC); r = ok(cudaGetLastError(), "kbCells"); }
    sync(); ps.reset(new fd::ProfScope("path.K67"));
    // K6 + K7
    if (r) { const dim3 bl(16, 8), g(blocks(islandW, 16), blocks(islandH, 8)); FD_LAUNCH(kb67, g, bl)(dJ, nj, islandW, islandH); r = ok(cudaGetLastError(), "kb67"); }
    sync(); ps.reset();
    if (const char* dq = std::getenv("FD_DEBUG_FEET")) for (const PathJob& J : jobs) { int x = 0, y = 0; std::sscanf(dq, "%d,%d", &x, &y); x -= J.P.Kx0; y -= J.P.Ky0; // debug: one pixel's values on the device
      if (r && x >= 0 && y >= 0 && x < J.P.kw && y < J.kh) { const int kw = J.P.kw, q = y * kw + x; const FdPathB& b = J.b; float m = 0, d = 0, sr = 0, sg = 0; int lb = 0, cn = 0;
        cudaMemcpy(&m, b.memb + q, 4, cudaMemcpyDeviceToHost); cudaMemcpy(&d, b.dK + q, 4, cudaMemcpyDeviceToHost); cudaMemcpy(&sr, b.sRaw + q, 4, cudaMemcpyDeviceToHost);
        cudaMemcpy(&lb, b.lab + q, 4, cudaMemcpyDeviceToHost); if (b.sG) cudaMemcpy(&sg, b.sG + q, 4, cudaMemcpyDeviceToHost);
        if (b.cellN) cudaMemcpy(&cn, b.cellN + (q / kw / FD_CELL * J.P.cw + q % kw / FD_CELL), 4, cudaMemcpyDeviceToHost);
        FD_LAUNCH(kPathDbg, 1, 1)(q, J.P, J.T, b); cudaDeviceSynchronize();
        std::fprintf(stderr, "gpu px: memb %.5f lab %d dK %.4f sRaw %.4f sG %.4f cellN %d (L %.3f)\n", m, lb, d, sr, sg, cn, J.T.L); } }
    pathClear(); return r;
  }
  bool pathEnd(double blurA) override {
    if (failHere("pathEnd")) return false;
    if (!pathOn || !pathFlush()) return false;
    const int mw = islandW, mh = islandH; const size_t n = (size_t)mw * mh; bool r = true;
    if (pathV2) {
      float* V2 = (float*)bufs[48].p;
      if (blurA > 0) { const int Lm = std::max(mw, mh); float* f = needT<float>(44, n, r, "blur"); float* o = needT<float>(45, n, r, "blur"); double* C = needT<double>(46, n + Lm, r, "blur");
        if (r) { FD_LAUNCH(kK10, blocks(mh, 64), 64)(mh, 1, mw, mh, blurA, V2, f, o, C); FD_LAUNCH(kK10, blocks(mw, 64), 64)(mw, 0, mw, mh, blurA, V2, f, o, C); r = ok(cudaGetLastError(), "kK10"); } }
      if (r) { FD_LAUNCH(kMinV, blocks(n, 256), 256)((int)n, (float*)bufs[37].p, V2); r = ok(cudaGetLastError(), "kMinV"); } }
    return r;
  }
};
Accel* newAccel() { return new Accel(); }
void deleteAccel(Accel* a) { delete a; }
fd::Accel* asEngineAccel(Accel* a) { return a; }

} } // namespace fd::cuda

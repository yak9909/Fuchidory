// Fuchidory - the common dialect of the pixel-stage kernels (docs/12). The same kernel sources compile as C++ for the
// CPU (MSVC), as CUDA (nvcc) and as OpenCL C. A kernel is written as an "item" function that does the work of one pixel
// (or one row); each backend wraps it: the CPU calls it in a parallel loop, CUDA and OpenCL in a one-line kernel.
//
// fd_real is double on the CPU (the CPU results stay what they were, bit for bit) and float on the GPU.
// The kernel headers' types have the same names in every translation unit but not the same layout (fd_real), so host
// code compiled by nvcc must not instantiate a template over one of them (std::vector<FdPiece> ...): the linker keeps a
// single copy of such a function for the CPU code and the CUDA code alike.
//
// Parameter blocks are declared once as a field list (X-macro) and expand to a struct of fd_real / int fields, so the
// GPU side gets the same fields in float and the host code that fills it can convert field by field (FD_PARAMS_COPY).
#pragma once

#if defined(__CUDACC__)
  #define FD_DEVICE static __device__ __forceinline__
  #define FD_GLOBAL
  #define FD_SINGLE 1
  typedef float fd_real;
#elif defined(__OPENCL_VERSION__)
  #define FD_DEVICE static inline
  #define FD_GLOBAL __global
  #define FD_SINGLE 1
  typedef float fd_real;
#else
  #include <cmath>
  #define FD_DEVICE static inline
  #define FD_GLOBAL
  #define FD_SINGLE 0
  typedef double fd_real;
#endif

// double arithmetic rounded as the CPU rounds it (each operation on its own, never fused into a multiply-add), for the
// few decisions the GPU makes again in double where single precision cannot tell (FD_SINGLE)
#if defined(__CUDACC__)
  #define FD_DMUL(a, b) __dmul_rn(a, b)
  #define FD_DADD(a, b) __dadd_rn(a, b)
  #define FD_DSUB(a, b) __dsub_rn(a, b)
#else // (OpenCL: the program is built with FP_CONTRACT off)
  #define FD_DMUL(a, b) ((a) * (b))
  #define FD_DADD(a, b) ((a) + (b))
  #define FD_DSUB(a, b) ((a) - (b))
#endif

// math on fd_real (the CUDA and C++ overloads pick float or double; OpenCL's built-ins are generic)
#if defined(__OPENCL_VERSION__) || defined(__CUDACC__)
  // OpenCL's built-ins are generic; CUDA has float and double overloads of the C names
  #define fd_sqrt(x) sqrt(x)
  #define fd_floor(x) floor(x)
  #define fd_ceil(x) ceil(x)
  #define fd_fabs(x) fabs(x)
  #define fd_pow(x, y) pow(x, y)
  #define fd_cbrt(x) cbrt(x)
  #define fd_atan2(y, x) atan2(y, x)
  #define fd_cos(x) cos(x)
  #define fd_sin(x) sin(x)
  #define fd_tan(x) tan(x)
  #define fd_exp(x) exp(x)
  #define fd_fmod(x, y) fmod(x, y)
#else
  #define fd_sqrt(x) std::sqrt(x)
  #define fd_floor(x) std::floor(x)
  #define fd_ceil(x) std::ceil(x)
  #define fd_fabs(x) std::fabs(x)
  #define fd_pow(x, y) std::pow(x, y)
  #define fd_cbrt(x) std::cbrt(x)
  #define fd_atan2(y, x) std::atan2(y, x)
  #define fd_cos(x) std::cos(x)
  #define fd_sin(x) std::sin(x)
  #define fd_tan(x) std::tan(x)
  #define fd_exp(x) std::exp(x)
  #define fd_fmod(x, y) std::fmod(x, y)
#endif
#define FD_PI 3.14159265358979323846
#define FD_R(x) ((fd_real)(x)) // a literal in fd_real
#if defined(__CUDACC__)
  #define FD_INF __int_as_float(0x7f800000) // (MSVC's INFINITY is an overflowing constant nvcc warns about)
#else
  #define FD_INF ((fd_real)INFINITY)
#endif
#if defined(__OPENCL_VERSION__) || defined(__CUDACC__)
  #define FD_HUGE 1e30f // "beyond everything" in bounds (fd::SegGrid uses 1e300)
#else
  #define FD_HUGE 1e300
#endif
#define FD_NAN ((fd_real)NAN)
#define fd_sgn(x) ((x) > 0 ? FD_R(1) : (x) < 0 ? FD_R(-1) : FD_R(0)) // as fd::sgn
#define fd_hyp(x, y) fd_sqrt((x) * (x) + (y) * (y)) // as fd::hyp
#define FD_MIN(a, b) ((a) < (b) ? (a) : (b))
#define FD_MAX(a, b) ((a) > (b) ? (a) : (b))
// std::min / std::max (and their initializer-list forms) choose by operator<, so NaN and signed zeros go the same way
#define FD_SMIN(a, b) ((b) < (a) ? (b) : (a))
#define FD_SMAX(a, b) ((a) < (b) ? (b) : (a))
#define FD_CLAMP(v, lo, hi) ((v) < (lo) ? (lo) : (v) > (hi) ? (hi) : (v)) // as fd::clampd

// parameter blocks: FIELDS(R, I) lists the fields as R(name) for reals and I(name) for ints
#define FD_PARAM_R(n) fd_real n;
#define FD_PARAM_I(n) int n;
#define FD_PARAMS_STRUCT(Name, FIELDS) typedef struct { FIELDS(FD_PARAM_R, FD_PARAM_I) } Name;
// host side: copy a block of one real type into another (dst.n = src.n for every field)
#define FD_PARAM_COPY_R(n) d.n = (decltype(d.n))s.n;
#define FD_PARAM_COPY_I(n) d.n = s.n;
#define FD_PARAMS_COPY(FIELDS, dst, src) do { auto& d = (dst); const auto& s = (src); FIELDS(FD_PARAM_COPY_R, FD_PARAM_COPY_I) } while (0)
// host side: the same block with explicit float / double fields (for the backend that is not this compiler's)
#define FD_PARAM_RF(n) float n;
#define FD_PARAM_RD(n) double n;
#define FD_PARAMS_STRUCT_AS(Name, FIELDS, RMACRO) struct Name { FIELDS(RMACRO, FD_PARAM_I) };

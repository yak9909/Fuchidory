// Fuchidory - access to the engine from the AE host.
// FD_HOT_RELOAD (development): the engine is engine\FuchidoryEngine.dll next to the .aex; before each use its time stamp is
// checked and a newer build is loaded from a private copy (so the build can overwrite the DLL while AE runs). Earlier copies
// stay loaded, since another render thread may still be inside them.
// Otherwise (release): the engine is linked into the .aex.
#pragma once
#include "fd_engine_api.h"

struct FdEngine {
  FdReachOutFn reachOut = nullptr;
  FdRenderBorderCPUFn renderCPU = nullptr;
  FdCompositeRowFn compositeRow = nullptr;
  FdRenderGPU_CUDAFn renderGPU = nullptr;
  FdReadGpuWorldFn readGpuWorld = nullptr; // optional (debug capture)
  int generation = 0;          // increases with every (re)load
  // the engine DLL this came from (hot reload): its last-write time and size, mixed into AE's cache key so that a new
  // engine build renders again instead of AE returning frames of the old one (0 when linked in)
  unsigned long long dllTime = 0, dllSize = 0;
};

// the engine to use for this render (never null; functions are null only if no engine could be loaded)
const FdEngine* fdGetEngine();
// last load problem (empty if none)
const char* fdEngineLoadError();

// Fuchidory - engine loader (see fd_engine_loader.h).
#include "fd_engine_loader.h"
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

#ifdef FD_HOT_RELOAD
#define NOMINMAX
#include <windows.h>

namespace {
std::mutex gMutex;
FdEngine gEngine;                 // current functions
FILETIME gLoadedTime = { 0, 0 };  // time stamp of the DLL the current functions came from
char gError[512] = "";

std::wstring engineDir() {
  HMODULE self = nullptr;
  GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)&engineDir, &self);
  wchar_t path[MAX_PATH] = L""; GetModuleFileNameW(self, path, MAX_PATH);
  std::wstring p(path); const size_t k = p.find_last_of(L"\\/"); return (k == std::wstring::npos ? std::wstring() : p.substr(0, k + 1)) + L"engine\\";
}

void reloadIfNewer() {
  const std::wstring src = engineDir() + L"FuchidoryEngine.dll";
  WIN32_FILE_ATTRIBUTE_DATA fa; if (!GetFileAttributesExW(src.c_str(), GetFileExInfoStandard, &fa)) { std::snprintf(gError, sizeof(gError), "engine DLL not found"); return; }
  if (gEngine.renderCPU && CompareFileTime(&fa.ftLastWriteTime, &gLoadedTime) == 0) return;
  // a private copy, named by the time stamp, so that the original can be overwritten by the next build
  wchar_t tmp[MAX_PATH] = L""; GetTempPathW(MAX_PATH, tmp);
  std::wstring dir = std::wstring(tmp) + L"FuchidoryEngine\\"; CreateDirectoryW(dir.c_str(), nullptr);
  if (!gEngine.renderCPU) { // first load in this process: remove copies left by earlier sessions (those still loaded elsewhere stay)
    WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW((dir + L"engine_*.dll").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) { do DeleteFileW((dir + fd.cFileName).c_str()); while (FindNextFileW(h, &fd)); FindClose(h); } }
  wchar_t name[96]; swprintf(name, 96, L"engine_%08lx%08lx_%lu.dll", fa.ftLastWriteTime.dwHighDateTime, fa.ftLastWriteTime.dwLowDateTime, GetCurrentProcessId());
  const std::wstring copy = dir + name;
  if (!CopyFileW(src.c_str(), copy.c_str(), FALSE) && GetLastError() != ERROR_SHARING_VIOLATION) {
    if (GetFileAttributesW(copy.c_str()) == INVALID_FILE_ATTRIBUTES) { std::snprintf(gError, sizeof(gError), "cannot copy the engine DLL (%lu)", GetLastError()); return; } }
  HMODULE m = LoadLibraryW(copy.c_str());
  if (!m) { std::snprintf(gError, sizeof(gError), "cannot load the engine DLL (%lu); keeping the previous one", GetLastError()); return; } // e.g. the build is still writing it
  auto ver = (FdEngineApiVersionFn)GetProcAddress(m, "fdEngineApiVersion");
  FdEngine e; e.reachOut = (FdReachOutFn)GetProcAddress(m, "fdReachOut"); e.renderCPU = (FdRenderBorderCPUFn)GetProcAddress(m, "fdRenderBorderCPU");
  e.compositeRow = (FdCompositeRowFn)GetProcAddress(m, "fdCompositeRow"); e.renderGPU = (FdRenderGPU_CUDAFn)GetProcAddress(m, "fdRenderGPU_CUDA");
  e.readGpuWorld = (FdReadGpuWorldFn)GetProcAddress(m, "fdReadGpuWorld");
  if (!ver || ver() != FD_ENGINE_API_VERSION || !e.reachOut || !e.renderCPU || !e.compositeRow || !e.renderGPU) {
    std::snprintf(gError, sizeof(gError), "engine DLL has another interface (restart After Effects)"); return; } // never FreeLibrary: keep it simple and safe
  e.generation = gEngine.generation + 1;
  e.dllTime = ((unsigned long long)fa.ftLastWriteTime.dwHighDateTime << 32) | fa.ftLastWriteTime.dwLowDateTime;
  e.dllSize = ((unsigned long long)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
  gEngine = e; gLoadedTime = fa.ftLastWriteTime; gError[0] = 0;
}
} // namespace

const FdEngine* fdGetEngine() { std::lock_guard<std::mutex> l(gMutex); reloadIfNewer(); return &gEngine; }
const char* fdEngineLoadError() { return gError; }

#else  // release: linked in

const FdEngine* fdGetEngine() {
  static const FdEngine e = [] { FdEngine x; x.reachOut = &fdReachOut; x.renderCPU = &fdRenderBorderCPU; x.compositeRow = &fdCompositeRow; x.renderGPU = &fdRenderGPU_CUDA; x.readGpuWorld = &fdReadGpuWorld; x.generation = 1; return x; }();
  return &e;
}
const char* fdEngineLoadError() { return ""; }

#endif

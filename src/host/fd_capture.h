// Fuchidory - debug capture: one render's parameters and images, written so that tools/bench/fd_cli redraws it outside AE.
// Asked for by a file, so nothing has to be set before AE starts:
//   %LOCALAPPDATA%\Fuchidory\capture\request.txt   (folder: FUCHIDORY_CAPTURE_DIR if set)
// While it exists, the next renders (every Fuchidory instance, CPU or GPU) are written to that folder; after `count`
// renders (a line "count N" in the file; 8 if absent) the file is renamed request_done.txt. FUCHIDORY_DUMP=<folder>
// (set before AE starts) writes every render instead.
// Per render <id> = <hhmmss>_<n>:
//   <id>.txt              the parameters (fd_cli format) + the frame (aeFrame, W) + info_* lines (what AE gave the effect)
//   <id>_alpha_<w>x<h>.f32  the input's alpha over the work buffer (float32)
//   <id>_src_<w>x<h>.rgba   the input over the work buffer (8-bit straight RGBA; fd_cli takes its colours, key aeSource)
//   <id>_ae_<w>x<h>.rgba    what the effect returned to AE, over the same work buffer (8-bit straight RGBA)
// fd_cli <id>.txt <id>_alpha_<w>x<h>.f32 <w> <h> out.rgba gives the same picture as the _ae file.
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <vector>

namespace fdcap {

inline std::string captureDir() {
  if (const char* d = std::getenv("FUCHIDORY_CAPTURE_DIR")) return d;
  const char* la = std::getenv("LOCALAPPDATA"); if (!la) return std::string();
  return std::string(la) + "\\Fuchidory\\capture";
}

// whether this render is to be written; dir gets the folder. Cheap when nothing is asked (one file-attribute query).
inline bool wanted(std::string& dir) {
  if (const char* d = std::getenv("FUCHIDORY_DUMP")) { dir = d; return true; }
  dir = captureDir(); if (dir.empty()) return false;
  const std::string req = dir + "\\request.txt";
  WIN32_FILE_ATTRIBUTE_DATA fa; if (!GetFileAttributesExA(req.c_str(), GetFileExInfoStandard, &fa)) return false;
  static std::mutex m; static FILETIME seen{}; static int done = 0; std::lock_guard<std::mutex> l(m);
  if (CompareFileTime(&seen, &fa.ftLastWriteTime) != 0) { seen = fa.ftLastWriteTime; done = 0; } // a new request
  int count = 8;
  if (FILE* f = std::fopen(req.c_str(), "rb")) { char line[128]; while (std::fgets(line, sizeof(line), f)) { int n; if (std::sscanf(line, "count %d", &n) == 1 && n > 0) count = n; } std::fclose(f); }
  if (done >= count) return false;
  if (++done >= count) { const std::string fin = dir + "\\request_done.txt"; DeleteFileA(fin.c_str()); MoveFileA(req.c_str(), fin.c_str()); }
  return true;
}

inline std::string newId() {
  static std::atomic<int> seq{ 0 }; SYSTEMTIME st; GetLocalTime(&st); char b[48];
  std::snprintf(b, sizeof(b), "%02d%02d%02d_%d", st.wHour, st.wMinute, st.wSecond, seq++); return b;
}

inline void writeFile(const std::string& path, const void* data, size_t bytes) {
  if (FILE* f = std::fopen(path.c_str(), "wb")) { std::fwrite(data, 1, bytes, f); std::fclose(f); }
}
// straight RGBA floats -> 8-bit (as fd_cli writes its output)
inline void writeRGBA8(const std::string& path, const std::vector<float>& rgba) {
  std::vector<unsigned char> b(rgba.size());
  for (size_t i = 0; i < rgba.size(); i++) { const float v = rgba[i] < 0 ? 0 : rgba[i] > 1 ? 1 : rgba[i]; b[i] = (unsigned char)std::nearbyint(v * 255); }
  writeFile(path, b.data(), b.size());
}

// writes one capture: text = parameters + frame + info lines; src/out = straight RGBA over the work buffer (bw x bh)
inline std::string write(const std::string& dir, std::string text, int bw, int bh, const std::vector<float>& src, const std::vector<float>& out) {
  CreateDirectoryA(dir.c_str(), nullptr);
  const std::string id = newId(); char sz[32]; std::snprintf(sz, sizeof(sz), "_%dx%d", bw, bh);
  const std::string base = dir + "\\" + id;
  std::vector<float> a((size_t)bw * bh); for (size_t i = 0; i < a.size(); i++) a[i] = src[i * 4 + 3];
  writeFile(base + "_alpha" + sz + ".f32", a.data(), a.size() * sizeof(float));
  writeRGBA8(base + "_src" + sz + ".rgba", src);
  writeRGBA8(base + "_ae" + sz + ".rgba", out);
  text += "aeSource " + id + "_src" + sz + ".rgba\n";
  text += "info_files " + id + "_alpha" + sz + ".f32 " + id + "_src" + sz + ".rgba " + id + "_ae" + sz + ".rgba\n";
  writeFile(base + ".txt", text.data(), text.size());
  return id;
}

} // namespace fdcap

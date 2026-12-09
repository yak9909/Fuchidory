// Fuchidory - tiny profiler for the benchmark CLI: total time per named scope (thread-safe; off unless FD_PROFILE is set).
#pragma once
#include <chrono>
#include <cstdlib>
#include <map>
#include <mutex>
#include <string>

namespace fd {

struct Prof {
  static Prof& get() { static Prof p; return p; }
  bool on = std::getenv("FD_PROFILE") != nullptr;
  std::mutex m; std::map<std::string, std::pair<double, long>> t;
  void add(const char* n, double ms) { std::lock_guard<std::mutex> l(m); auto& e = t[n]; e.first += ms; e.second++; }
};
struct ProfScope {
  const char* n; std::chrono::steady_clock::time_point t0; bool on;
  explicit ProfScope(const char* name) : n(name), on(Prof::get().on) { if (on) t0 = std::chrono::steady_clock::now(); }
  ~ProfScope() { if (on) Prof::get().add(n, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count()); }
};

} // namespace fd

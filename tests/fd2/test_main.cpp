#include "check.h"
#include <cstring>

int main(int argc, char** argv) {
  const char* filter = argc > 1 ? argv[1] : "";
  int ran = 0;
  for (const auto& t : fd2t::registry()) {
    if (*filter && !std::strstr(t.name, filter)) continue;
    const int before = fd2t::failures();
    t.fn(); ran++;
    std::printf("%s %s\n", fd2t::failures() == before ? "ok  " : "FAIL", t.name);
  }
  std::printf("%d tests, %d failed checks\n", ran, fd2t::failures());
  return fd2t::failures() ? 1 : 0;
}

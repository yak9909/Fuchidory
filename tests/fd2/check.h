// Fuchidory2 - a tiny test runner: TEST(name) { ... CHECK(cond); CHECK_NEAR(a, b, tol); }
// fd2_tests.exe [filter] runs the tests whose name contains filter; exit code 1 if any check failed.
#pragma once
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace fd2t {
struct Reg { const char* name; std::function<void()> fn; };
inline std::vector<Reg>& registry() { static std::vector<Reg> r; return r; }
inline int& failures() { static int f = 0; return f; }
struct Add { Add(const char* n, std::function<void()> f) { registry().push_back({ n, std::move(f) }); } };
inline void fail(const char* file, int line, const std::string& what) { std::printf("  FAIL %s:%d: %s\n", file, line, what.c_str()); failures()++; }
}

#define FD2_CAT2(a, b) a##b
#define FD2_CAT(a, b) FD2_CAT2(a, b)
#define TEST(name) static void name(); static fd2t::Add FD2_CAT(add_, name)(#name, name); static void name()
#define CHECK(c) do { if (!(c)) fd2t::fail(__FILE__, __LINE__, #c); } while (0)
#define CHECK_NEAR(a, b, tol) do { const double va_ = (double)(a), vb_ = (double)(b); if (!(std::fabs(va_ - vb_) <= (tol))) { char m_[512]; std::snprintf(m_, sizeof m_, "%s = %.9g, %s = %.9g (tol %g)", #a, va_, #b, vb_, (double)(tol)); fd2t::fail(__FILE__, __LINE__, m_); } } while (0)

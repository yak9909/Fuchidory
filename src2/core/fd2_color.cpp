// Fuchidory2 - colours (design 4.9, 4.10)
#include "fd2_color.h"
#include <algorithm>
#include <cmath>

namespace fd2 {

static inline double toLin(double c) { return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); }
static inline double toSrgb(double c) { return c <= 0.0031308 ? c * 12.92 : 1.055 * std::pow(c, 1 / 2.4) - 0.055; }
static inline double sgnCbrt(double x) { return std::cbrt(x); }
static inline double frac(double x) { return x - std::floor(x); }

// Björn Ottosson, "A perceptual color space for image processing" (2020)
void srgbToOklab(float r, float g, float b, float& L, float& A, float& B) {
  const double lr = toLin(r), lg = toLin(g), lb = toLin(b);
  const double l = sgnCbrt(0.4122214708 * lr + 0.5363325363 * lg + 0.0514459929 * lb);
  const double m = sgnCbrt(0.2119034982 * lr + 0.6806995451 * lg + 0.1073969566 * lb);
  const double s = sgnCbrt(0.0883024619 * lr + 0.2817188376 * lg + 0.6299787005 * lb);
  L = (float)(0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s);
  A = (float)(1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s);
  B = (float)(0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s);
}
void oklabToSrgb(float L, float A, float B, float& r, float& g, float& b) {
  const double l = L + 0.3963377774 * A + 0.2158037573 * B, m = L - 0.1055613458 * A - 0.0638541728 * B, s = L - 0.0894841775 * A - 1.2914855480 * B;
  const double l3 = l * l * l, m3 = m * m * m, s3 = s * s * s;
  r = (float)toSrgb(+4.0767416621 * l3 - 3.3077115913 * m3 + 0.2309699292 * s3);
  g = (float)toSrgb(-1.2684380046 * l3 + 2.6097574011 * m3 - 0.3413193965 * s3);
  b = (float)toSrgb(-0.0041960863 * l3 - 0.7034186147 * m3 + 1.7076147010 * s3);
}

// srgbToOklab remembered for the last few colours of this thread (the same inputs give the same outputs: only faster)
static void toLabCached(const RGBA& c, float& L, float& A, float& B) {
  struct Entry { float r, g, b, L, A, B; bool used; };
  thread_local Entry cache[4] = {}; thread_local int next = 0;
  for (const Entry& e : cache) if (e.used && e.r == c.r && e.g == c.g && e.b == c.b) { L = e.L; A = e.A; B = e.B; return; }
  srgbToOklab(c.r, c.g, c.b, L, A, B);
  cache[next] = { c.r, c.g, c.b, L, A, B, true }; next = (next + 1) & 3;
}

static inline float c01(float v) { return v < 0 ? 0.f : v > 1 ? 1.f : v; }
RGBA mixColor(const Params2& p, const RGBA& c0, const RGBA& c1, double t) {
  // the ends exactly (no round trip through OKLab), and the mix kept inside 0..1 (OKLab mixes can leave the sRGB gamut slightly)
  if (t <= 0) return c0;
  if (t >= 1) return c1;
  const RGBA m = mixColorRaw(p, c0, c1, t);
  return { c01(m.r), c01(m.g), c01(m.b), c01(m.a) };
}
RGBA mixColorRaw(const Params2& p, const RGBA& c0, const RGBA& c1, double t) {
  const float a = (float)(c0.a + (c1.a - c0.a) * t);
  if (p.interp == Interp::RGB) return { (float)(c0.r + (c1.r - c0.r) * t), (float)(c0.g + (c1.g - c0.g) * t), (float)(c0.b + (c1.b - c0.b) * t), a };
  float L0, A0, B0, L1, A1, B1; toLabCached(c0, L0, A0, B0); toLabCached(c1, L1, A1, B1);
  RGBA o; oklabToSrgb((float)(L0 + (L1 - L0) * t), (float)(A0 + (A1 - A0) * t), (float)(B0 + (B1 - B0) * t), o.r, o.g, o.b); o.a = a; return o;
}
RGBA gradientAt(const Params2& p, double f) { return mixColor(p, p.colorA, p.colorB, std::min(1.0, std::max(0.0, f))); }

// the colour at gradient position u (any real): the repeats' seams are blurred over seamBlur of one repeat, except a seam
// that lies on the path's start point (uStart, uEnd): that one follows the start point's rule (colorAtS)
static RGBA atU(const Params2& p, double u, double uStart, double uEnd) {
  const double b = std::min(1.0, std::max(0.0, p.seamBlur));
  double f = frac(u); if (f == 0 && u > 0) f = 1;   // an exact repeat end reached from below keeps the end colour
  if (b > 0 && (f < b / 2 || f > 1 - b / 2)) {
    const double seam = std::floor(u + 0.5), tol = 1e-9 * (1 + std::fabs(seam));
    const bool atStart = std::fabs(seam - uStart) < tol || std::fabs(seam - uEnd) < tol;
    if (!atStart) { const double x = f < b / 2 ? f : f - 1; return mixColor(p, gradientAt(p, 1 - b / 2), gradientAt(p, b / 2), (x + b / 2) / b); }
  }
  return gradientAt(p, f);
}

RGBA colorAtS(const Params2& p, double s, double L, bool blurStartSeam) {
  if (L <= 0) return gradientAt(p, 0);
  const double r = std::max(1e-6, p.repeat), off = p.gradOffset;
  auto u = [&](double ss) { return ss / L * r + off; };
  const double sm = s > L ? s - L : s;
  const double b = std::min(1.0, std::max(0.0, p.seamBlur)), w = b / 2 * L / r;
  if (blurStartSeam && w > 0) {
    const double s0 = sm >= L ? sm - L : sm;
    double x; bool in = false;
    if (s0 < w) { x = s0; in = true; } else if (s0 > L - w) { x = s0 - L; in = true; }
    if (in) return mixColor(p, atU(p, u(L - w), u(0), u(L)), atU(p, u(w), u(0), u(L)), (x + w) / (2 * w));
  }
  return atU(p, u(sm), u(0), u(L));
}

RGBA pathColor(const Params2& p, const std::vector<NearSeg>& near, double L, double size, bool periodic, bool blurStartSeam) {
  if (near.empty()) return colorAtS(p, 0, L, blurStartSeam);
  size_t m = 0; for (size_t i = 1; i < near.size(); i++) if (near[i].d < near[m].d) m = i;
  const double dmin = near[m].d, sStar = near[m].s;
  if (size <= 0) return colorAtS(p, sStar, L, blurStartSeam);
  // every weight depends only on the pixel's position (distances, and s measured from the distance-weighted mean position
  // sRef, not from the nearest candidate, which can change abruptly), so the colour is continuous
  thread_local std::vector<double> dls, ws; thread_local std::vector<std::pair<double, double>> far;   // reused (no allocation per pixel)
  dls.assign(near.size(), 0.0); ws.assign(near.size(), 0.0); far.clear(); double sw = 0, swd = 0;
  for (size_t i = 0; i < near.size(); i++) {
    const double wd = std::max(0.0, 1 - (near[i].d - dmin) / (0.5 * size)); if (wd <= 0) continue;
    double dl = near[i].s - sStar; if (periodic && L > 0) { dl = std::fmod(dl, L); if (dl > L / 2) dl -= L; else if (dl < -L / 2) dl += L; }
    dls[i] = dl; ws[i] = wd * wd; sw += ws[i]; swd += ws[i] * dl;
  }
  const double ref = swd / sw;
  double num = 0, den = 0;   // far: (weight, s)
  for (size_t i = 0; i < near.size(); i++) { if (ws[i] <= 0) continue;
    const double gd = std::max(0.0, 1 - std::fabs(dls[i] - ref) / (2 * size)), g = gd * gd;
    num += ws[i] * g * dls[i]; den += ws[i] * g;
    if (g < 1) far.push_back({ ws[i] * (1 - g), near[i].s });
  }
  RGBA c0{ 0, 0, 0, 0 };
  if (den > 0) { double sb = sStar + num / den; if (periodic && L > 0) { sb = std::fmod(sb, L); if (sb < 0) sb += L; } c0 = colorAtS(p, sb, L, blurStartSeam); }
  if (far.empty()) return c0;
  double tw = den, r = c0.r * den, g = c0.g * den, b = c0.b * den, a = c0.a * den;
  for (const auto& f : far) { const RGBA c = colorAtS(p, f.second, L, blurStartSeam); r += c.r * f.first; g += c.g * f.first; b += c.b * f.first; a += c.a * f.first; tw += f.first; }
  return { (float)(r / tw), (float)(g / tw), (float)(b / tw), (float)(a / tw) };
}

} // namespace fd2

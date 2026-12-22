// fd2_cli - draws Fuchidory2 outside After Effects.
//   fd2_cli <params.txt|-> <alpha.f32> <w> <h> <out.f32> [--layer] [--set key=value ...]
// params: one "key value" per line, keys = Params2 members (enums by name, colours r,g,b,a). The source is white with the
// given alpha. Output: straight RGBA f32 (w x h x 4), or with --layer the stroke alone, premultiplied. Prints the time (ms,
// the best of FD2_REPS runs, default 1).
#include "fd2_render.h"
#include "fd2_band.h"
#include "fd2_interval.h"
#include "fd2_path.h"
#include "fd2_trim.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

using namespace fd2;

static bool setParam(Params2& p, const std::string& k, const std::string& v) {
  auto num = [&] { return std::atof(v.c_str()); };
  auto boo = [&] { return v == "1" || v == "true" || v == "on"; };
  auto col = [&](RGBA& c) { float a[4] = { 1, 1, 1, 1 }; std::sscanf(v.c_str(), "%f,%f,%f,%f", &a[0], &a[1], &a[2], &a[3]); c = { a[0], a[1], a[2], a[3] }; };
  if (k == "threshold") p.threshold = num(); else if (k == "smoothing") p.smoothing = num();
  else if (k == "position") p.position = v == "center" ? Position::Center : v == "inside" ? Position::Inside : Position::Outside;
  else if (k == "size") p.size = num(); else if (k == "distance") p.distance = num();
  else if (k == "join") p.join = v == "miter" ? Join::Miter : v == "bevel" ? Join::Bevel : Join::Round;
  else if (k == "miterLimit") p.miterLimit = num(); else if (k == "antialias") p.antialias = boo();
  else if (k == "fill") p.fill = v == "along" ? Fill::Along : Fill::Solid;
  else if (k == "color") col(p.color); else if (k == "colorA") col(p.colorA); else if (k == "colorB") col(p.colorB);
  else if (k == "interp") p.interp = v == "rgb" ? Interp::RGB : Interp::OKLab;
  else if (k == "repeat") p.repeat = num(); else if (k == "gradOffset") p.gradOffset = num(); else if (k == "seamBlur") p.seamBlur = num();
  else if (k == "gradWhole") p.gradWhole = boo();
  else if (k == "trim") p.trim = boo(); else if (k == "trimStart") p.trimStart = num(); else if (k == "trimEnd") p.trimEnd = num();
  else if (k == "trimOffsetDeg") p.trimOffsetDeg = num();
  else if (k == "multi") p.multi = v == "individual" ? MultiMode::Individual : MultiMode::Simultaneous;
  else if (k == "order") p.order = v == "largest" ? Order::Largest : v == "left" ? Order::Left : v == "top" ? Order::Top : Order::TopLeft;
  else if (k == "startDeg") p.startDeg = num(); else if (k == "clockwise") p.clockwise = boo();
  else if (k == "dash") p.dash = boo(); else if (k == "dashLen") p.dashLen = num(); else if (k == "gapLen") p.gapLen = num();
  else if (k == "dashOffset") p.dashOffset = num(); else if (k == "dashAdjust") p.dashAdjust = boo();
  else if (k == "cap") p.cap = v == "round" ? Cap::Round : v == "square" ? Cap::Square : Cap::Butt;
  else if (k == "composite") p.composite = v == "front" ? Composite::Front : v == "inside" ? Composite::Inside : Composite::Behind;
  else if (k == "strokeOpacity") p.strokeOpacity = num(); else if (k == "sourceOpacity") p.sourceOpacity = num();
  else if (k == "scale") p.scale = num(); else if (k == "underlay") p.underlay = boo(); else if (k == "medialMeasure") p.medialMeasure = boo();
  else return false;
  return true;
}

int main(int argc, char** argv) {
  if (argc < 6) { std::fprintf(stderr, "usage: fd2_cli <params.txt|-> <alpha.f32> <w> <h> <out.f32> [--layer] [--set key=value ...]\n"); return 2; }
  Params2 p; bool layer = false;
  if (std::strcmp(argv[1], "-") != 0) {
    std::ifstream f(argv[1]); if (!f) { std::fprintf(stderr, "cannot read %s\n", argv[1]); return 2; }
    std::string line; while (std::getline(f, line)) { std::istringstream ls(line); std::string k, v; if (!(ls >> k >> v)) continue; if (!setParam(p, k, v)) std::fprintf(stderr, "unknown key %s\n", k.c_str()); }
  }
  for (int i = 6; i < argc; i++) {
    if (!std::strcmp(argv[i], "--layer")) layer = true;
    else if (!std::strcmp(argv[i], "--set") && i + 1 < argc) { const std::string kv = argv[++i]; const size_t e = kv.find('='); if (e == std::string::npos || !setParam(p, kv.substr(0, e), kv.substr(e + 1))) { std::fprintf(stderr, "bad --set %s\n", kv.c_str()); return 2; } }
  }
  const int w = std::atoi(argv[3]), h = std::atoi(argv[4]);
  std::vector<float> alpha((size_t)w * h);
  { std::ifstream f(argv[2], std::ios::binary); if (!f.read(reinterpret_cast<char*>(alpha.data()), alpha.size() * 4)) { std::fprintf(stderr, "cannot read %s (%dx%d floats)\n", argv[2], w, h); return 2; } }
  std::vector<float> src((size_t)w * h * 4); for (size_t i = 0; i < alpha.size(); i++) { src[4 * i] = src[4 * i + 1] = src[4 * i + 2] = 1; src[4 * i + 3] = alpha[i]; }
  const RenderInput in{ src.data(), w, h, Mat2() };
  if (std::getenv("FD2_DUMP")) {   // the paths and the visible pieces, one per line (to see why a step jumps)
    const BandGeom g = buildBand(prepareContours(alpha.data(), w, h, p), p);
    const PathSet ps = buildPaths(g, p, in.bufToLayer);
    if (const char* cf = std::getenv("FD2_CONTOURS")) { std::ofstream f(cf); f.precision(9); for (const Path& P : ps.paths) { const Loop& l = P.pts; for (size_t i = 0; i < l.size(); i++) f << (i ? " " : "") << l[i]; f << "\n"; } }
    std::vector<TrimMeasure> m; for (const Path& P : ps.paths) m.push_back(measureOf(P, g, edgesOf(p).Dc, cornerRuleOf(p)));
    const Visible vis = visibleIntervals(withCentreLengths(ps, m), p);
    for (size_t j = 0; j < ps.paths.size(); j++) { const Path& P = ps.paths[j]; std::printf("path %d contour %d L %.3f Lc %.3f start %.3f %.3f\n", (int)j, P.contour, P.L, m[j].Lc, P.pts[0], P.pts[1]); }
    if (const char* sc = std::getenv("FD2_LCSCAN")) {   // "d0,d1,step": every path's centre line length at each offset d
      double d0 = 0, d1 = 0, st = 0.01; std::sscanf(sc, "%lf,%lf,%lf", &d0, &d1, &st);
      for (double d = d0; d <= d1 + 1e-9; d += st) { std::printf("lc %.4f", d); for (const Path& P : ps.paths) std::printf(" %.4f", measureOf(P, g, d).Lc); std::printf("\n"); } }
    if (const char* me = std::getenv("FD2_MEASURE")) {   // per edge of path FD2_MEASURE: start, length, turn at its start, cuts, centre part
      const int j = std::atoi(me); const TrimMeasure& M = m[j]; const double dc = edgesOf(p).Dc;
      for (size_t e = 0; e < M.l.size(); e++) std::printf("edge %d at %.2f %.2f l %.3f th %.3f cs %.3f ce %.3f Vs %.3f Ve %.3f\n", (int)e, M.ex[e], M.ey[e], M.l[e], M.th[e], M.cutStart((int)e, dc), M.cutEnd((int)e, dc), M.Vs[e], M.Ve[e]); }
    // a, b: on the contour; centre: on the border's centre line (where the trimming is measured)
    for (const Interval& I : vis.iv) { const PieceShape s = shapeOf(I, p, m[I.path].Lc); const Path& P = ps.paths[I.path];
      std::printf("piece path %d a %.3f b %.3f centre %.3f %.3f inner %.3f %.3f\n", I.path, contourS(P, m[I.path], I.a), contourS(P, m[I.path], I.b), I.a, I.b, s.ia, s.ib); }
  }
  std::vector<float> out((size_t)w * h * 4);
  const int reps = std::getenv("FD2_REPS") ? std::max(1, std::atoi(std::getenv("FD2_REPS"))) : 1; double best = 1e30;
  for (int r = 0; r < reps; r++) {
    const auto t0 = std::chrono::steady_clock::now();
    if (layer) { const Image im = strokeLayer(in, p); out = im.px; } else render(in, p, out.data());
    best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
  }
  { std::ofstream f(argv[5], std::ios::binary); f.write(reinterpret_cast<const char*>(out.data()), out.size() * 4); }
  std::printf("%.2f ms\n", best);
  return 0;
}

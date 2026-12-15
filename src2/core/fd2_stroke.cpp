// Fuchidory2 - the stroke of one visible piece (design 4.8, colour position 4.9)
#include "fd2_stroke.h"
#include "fd2_contour.h"
#include <algorithm>
#include <cmath>

namespace fd2 {

namespace {
const double BIG = 1e300;

// distance from (y0, y1) (both >= 0) to the ellipse x0^2/e0^2 + x1^2/e1^2 = 1 with e0 >= e1 > 0 (D. Eberly, "Distance from a
// Point to an Ellipse, an Ellipsoid, or a Hyperellipsoid": bisection on the root, robust also for circles and the axes)
double getRoot(double r0, double z0, double z1, double g) {
  const double n0 = r0 * z0; double s0 = z1 - 1, s1 = g < 0 ? 0 : hyp(n0, z1) - 1, s = 0;
  for (int i = 0; i < 1100; i++) {
    s = (s0 + s1) / 2; if (s == s0 || s == s1) break;
    const double ratio0 = n0 / (s + r0), ratio1 = z1 / (s + 1), gg = ratio0 * ratio0 + ratio1 * ratio1 - 1;
    if (gg > 0) s0 = s; else if (gg < 0) s1 = s; else break;
  }
  return s;
}
double distEllipseQ(double e0, double e1, double y0, double y1) {
  if (y1 > 0) {
    if (y0 > 0) {
      const double z0 = y0 / e0, z1 = y1 / e1, g = z0 * z0 + z1 * z1 - 1;
      if (g == 0) return 0;
      const double r0 = (e0 / e1) * (e0 / e1), sb = getRoot(r0, z0, z1, g);
      const double x0 = r0 * y0 / (sb + r0), x1 = y1 / (sb + 1); return hyp(x0 - y0, x1 - y1);
    }
    return std::fabs(y1 - e1);
  }
  const double numer0 = e0 * y0, denom0 = e0 * e0 - e1 * e1;
  if (numer0 < denom0) { const double xde0 = numer0 / denom0, x0 = e0 * xde0, x1 = e1 * std::sqrt(std::max(0.0, 1 - xde0 * xde0)); return hyp(x0 - y0, x1); }
  return std::fabs(y0 - e0);
}
// signed distance to the ellipse with half axes A (along u) and B (along v)
double sdEllipse(double u, double v, double A, double B) {
  u = std::fabs(u); v = std::fabs(v);
  const double lo = std::min(A, B);
  if (lo < 1e-9) {   // degenerate: a segment along the longer axis
    return A >= B ? hyp(std::max(u - A, 0.0), v) : hyp(u, std::max(v - B, 0.0));
  }
  const bool inside = (u / A) * (u / A) + (v / B) * (v / B) < 1;
  const double d = A >= B ? distEllipseQ(A, B, u, v) : distEllipseQ(B, A, v, u);
  return inside ? -d : d;
}
double sdBox(double u, double v, double hu, double hv) {   // box centred at 0 with half sizes hu, hv
  const double qx = std::fabs(u) - hu, qy = std::fabs(v) - hv;
  return hyp(std::max(qx, 0.0), std::max(qy, 0.0)) + std::min(std::max(qx, qy), 0.0);
}
void setBox(Prim& q, double r) { q.bbox[0] = q.ax - r; q.bbox[1] = q.ay - r; q.bbox[2] = q.ax + r; q.bbox[3] = q.ay + r; }
} // namespace

std::vector<Prim> buildPrims(const Path& P, const PieceShape& S, double h, Cap cap, double tuck) {
  std::vector<Prim> out; if (h <= 0) return out;
  if (S.ellipse) {
    Prim q{}; q.kind = cap == Cap::Square ? PrimKind::EllipseSquare : PrimKind::EllipseRound;
    pointAtS(P, S.ellipseS, q.ax, q.ay, q.bx, q.by); q.s0 = S.a; q.s1 = S.b; q.h = h; q.half = S.ellipseHalf;
    setBox(q, std::max(h, S.ellipseHalf)); out.push_back(q); return out;
  }
  const int n = (int)(P.pts.size() / 2);
  std::vector<double> xs, ys, ss;   // the inner line's points and their s (unwrapped)
  auto push = [&](double x, double y, double s) { if (!xs.empty() && hyp(x - xs.back(), y - ys.back()) < 1e-12) return; xs.push_back(x); ys.push_back(y); ss.push_back(s); };
  bool closed = S.closed;
  if (closed) { for (int i = 0; i < n; i++) push(P.pts[2 * i], P.pts[2 * i + 1], P.cum[i]); }
  else {
    double x, y, tx, ty; pointAtS(P, S.ia, x, y, tx, ty); push(x, y, S.ia);
    // the vertices strictly inside (ia, ib), walking from ia (the interval may cross the start point once)
    for (int turn = 0; turn < 2; turn++) for (int i = 0; i < n; i++) { const double sv = P.cum[i] + turn * P.L; if (sv > S.ia + 1e-12 && sv < S.ib - 1e-12) push(P.pts[2 * i], P.pts[2 * i + 1], sv); }
    pointAtS(P, S.ib, x, y, tx, ty); push(x, y, S.ib);
  }
  const int m = (int)xs.size(), segs = closed ? m : m - 1;
  const double hb = h + tuck;
  // the end planes of an open inner line (its first / last segment's direction), applied to the segments within 2 hb of the end
  // along the line, so the capsules' round ends next to a cut cannot reach past it
  double eax = 0, eay = 0, etax = 1, etay = 0, ebx = 0, eby = 0, etbx = 1, etby = 0;
  if (!closed && m >= 2) {
    const double l0 = hyp(xs[1] - xs[0], ys[1] - ys[0]), l1 = hyp(xs[m - 1] - xs[m - 2], ys[m - 1] - ys[m - 2]);
    eax = xs[0]; eay = ys[0]; etax = (xs[1] - xs[0]) / l0; etay = (ys[1] - ys[0]) / l0;
    ebx = xs[m - 1]; eby = ys[m - 1]; etbx = (xs[m - 1] - xs[m - 2]) / l1; etby = (ys[m - 1] - ys[m - 2]) / l1;
  }
  for (int i = 0; i < segs; i++) { const int j = (i + 1) % m;
    Prim q{}; q.kind = PrimKind::Seg; q.ax = xs[i]; q.ay = ys[i]; q.bx = xs[j]; q.by = ys[j]; q.s0 = ss[i]; q.s1 = closed && j == 0 ? P.L : ss[j]; q.h = hb;
    q.bbox[0] = std::min(q.ax, q.bx) - hb; q.bbox[1] = std::min(q.ay, q.by) - hb; q.bbox[2] = std::max(q.ax, q.bx) + hb; q.bbox[3] = std::max(q.ay, q.by) + hb;
    if (!closed) {
      q.clipA = q.s0 < S.ia + 2 * hb; q.cax = eax; q.cay = eay; q.ctax = etax; q.ctay = etay;
      q.clipB = q.s1 > S.ib - 2 * hb; q.cbx = ebx; q.cby = eby; q.ctbx = etbx; q.ctby = etby;
    }
    out.push_back(q); }
  if (!closed && cap != Cap::Butt) {
    // outward tangents at both ends: along the inner line, or the path's tangent when the inner line has no length
    double t0x, t0y, t1x, t1y;
    if (m >= 2) { const double l0 = hyp(xs[1] - xs[0], ys[1] - ys[0]), l1 = hyp(xs[m - 1] - xs[m - 2], ys[m - 1] - ys[m - 2]);
      t0x = (xs[0] - xs[1]) / l0; t0y = (ys[0] - ys[1]) / l0; t1x = (xs[m - 1] - xs[m - 2]) / l1; t1y = (ys[m - 1] - ys[m - 2]) / l1; }
    else { double x, y, tx, ty; pointAtS(P, S.ia, x, y, tx, ty); t0x = -tx; t0y = -ty; t1x = tx; t1y = ty; }
    const PrimKind k = cap == Cap::Round ? PrimKind::CapRound : PrimKind::CapSquare;
    Prim a{}; a.kind = k; a.ax = xs[0]; a.ay = ys[0]; a.bx = t0x; a.by = t0y; a.s0 = S.ia; a.s1 = S.a; a.h = h; setBox(a, 1.5 * h); out.push_back(a);
    Prim b{}; b.kind = k; b.ax = xs[m - 1]; b.ay = ys[m - 1]; b.bx = t1x; b.by = t1y; b.s0 = S.ib; b.s1 = S.b; b.h = h; setBox(b, 1.5 * h); out.push_back(b);
  }
  return out;
}

StrokeSample evalPrim(const Prim& q, double px, double py) {
  const double dx = px - q.ax, dy = py - q.ay;
  switch (q.kind) {
    case PrimKind::Seg: {
      const double ex = q.bx - q.ax, ey = q.by - q.ay, len = hyp(ex, ey); if (len < 1e-12) return { BIG, q.s0 };
      const double tx = ex / len, ty = ey / len, u = dx * tx + dy * ty, v = -dx * ty + dy * tx, t = clampd(u / len, 0, 1);
      double sd = hyp(u - t * len, v) - q.h;
      // the end planes cut only the capsule's round ends (u outside [0, len]): those are what could reach past a cut. The
      // body is never cut, so a leg that comes back past the end (a U-turn in a thin slit) is not cut away
      if (u < 0 || u > len) {
        if (q.clipA) sd = std::max(sd, -((px - q.cax) * q.ctax + (py - q.cay) * q.ctay));
        if (q.clipB) sd = std::max(sd, (px - q.cbx) * q.ctbx + (py - q.cby) * q.ctby);
      }
      return { sd, q.s0 + t * (q.s1 - q.s0) };
    }
    case PrimKind::Disk: return { hyp(dx, dy) - q.h, q.s0 };
    case PrimKind::CapRound: case PrimKind::CapSquare: {
      const double u = dx * q.bx + dy * q.by, v = -dx * q.by + dy * q.bx;
      // (the square cap's box reaches 1 px back into the inner line, so the two overlap: no thin seam where they meet)
      const double sd = q.kind == PrimKind::CapRound ? hyp(dx, dy) - q.h : sdBox(u - (q.h - 1) / 2, v, (q.h + 1) / 2, q.h);
      return { sd, q.s0 + (q.s1 - q.s0) * clampd(u / q.h, 0, 1) };
    }
    default: {
      const double u = dx * q.bx + dy * q.by, v = -dx * q.by + dy * q.bx;
      const double sd = q.kind == PrimKind::EllipseRound ? sdEllipse(u, v, q.half, q.h) : sdBox(u, v, q.half, q.h);
      const double f = q.half > 1e-12 ? clampd((u / q.half + 1) / 2, 0, 1) : 0.5;
      return { sd, q.s0 + (q.s1 - q.s0) * f };
    }
  }
}

StrokeSample pieceDistance(const Path& P, const PieceShape& S, double h, Cap cap, double px, double py) {
  StrokeSample best{ BIG, 0 };
  for (const Prim& q : buildPrims(P, S, h, cap)) { const StrokeSample r = evalPrim(q, px, py); if (r.sd < best.sd) best = r; }
  return best;
}

double strokeCoverage(double sd, bool aa) { return aa ? clampd(0.5 - sd, 0, 1) : (sd <= 0 ? 1.0 : 0.0); }

} // namespace fd2

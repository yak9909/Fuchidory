#include "fd2_offset.h"
#include "clipper2/clipper.h"
#include <cmath>

namespace fd2 {

Loops offsetLoopsD(const Loops& loops, double delta, Join join, double miterLimit, double arcTol) {
  if (loops.empty()) return {};
  const double SC = 1e4;
  Clipper2Lib::Paths64 in;
  for (const auto& l : loops) { Clipper2Lib::Path64 q; q.reserve(l.size() / 2);
    for (size_t i = 0; i + 1 < l.size(); i += 2) q.emplace_back((int64_t)std::llround(l[i] * SC), (int64_t)std::llround(l[i + 1] * SC));
    in.push_back(std::move(q)); }
  if (std::fabs(delta) * SC < 0.5) return loops;
  const auto jt = join == Join::Round ? Clipper2Lib::JoinType::Round : join == Join::Miter ? Clipper2Lib::JoinType::Miter : Clipper2Lib::JoinType::Bevel;
  Clipper2Lib::ClipperOffset co(std::max(1.0, miterLimit), arcTol * SC);
  co.AddPaths(in, jt, Clipper2Lib::EndType::Polygon);
  Clipper2Lib::Paths64 out; co.Execute(delta * SC, out);
  Loops r;
  for (const auto& q : out) { Loop l; l.reserve(q.size() * 2); for (const auto& pt : q) { l.push_back(pt.x / SC); l.push_back(pt.y / SC); } if (l.size() >= 6) r.push_back(std::move(l)); }
  return r;
}

} // namespace fd2

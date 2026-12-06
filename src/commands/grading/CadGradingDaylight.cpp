// REQ-398 / ADR-0017: the daylight station loop, shared by GRADING and Grading Optimization's re-daylight.

#include "grading/CadGradingDaylight.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

DaylightSearch GradingDaylightSearch(const CadSurface* target) {
  // The step is scaled to the surface's own triangle spacing rather than fixed, which is what keeps REQ-398's
  // stated known limit tracking the data instead of a constant.
  DaylightSearch search;
  search.stepFt = 1.0;
  search.maxOffsetFt = 1000.0;
  if (!target || !target->tin || target->tin->indices.size() < 3 || target->tin->vertsXyz.size() < 6) return search;
  // Representative triangle span = sqrt(plan bbox area / triangle count), halved so the march cannot stride over a
  // whole triangle. Clamped so a pathological surface cannot make the search either useless or unbearably slow.
  const auto& v = target->tin->vertsXyz;
  double minX = v[0], maxX = minX, minY = v[1], maxY = minY;
  for (size_t k = 0; k + 2 < v.size(); k += 3) {
    minX = std::min(minX, v[k]);
    maxX = std::max(maxX, v[k]);
    minY = std::min(minY, v[k + 1]);
    maxY = std::max(maxY, v[k + 1]);
  }
  const size_t tris = std::max<size_t>(target->tin->indices.size() / 3, 1);
  const double area = std::max(1.0, (maxX - minX) * (maxY - minY));
  const double triSpan = std::sqrt(area / static_cast<double>(tris));
  search.stepFt = std::clamp(triSpan * 0.5, 0.05, 10.0);
  search.maxOffsetFt = std::max(100.0, std::hypot(maxX - minX, maxY - minY));
  return search;
}

bool ComputeGradingDaylightLine(const CadGradingDefinition& def, const ISurfaceQuery* ground,
                                const DaylightSearch& search, const std::vector<double>& baselineLocalXyz,
                                bool closed, GradingDaylightLine* out) {
  *out = {};
  const size_t nv = baselineLocalXyz.size() / 3;
  std::vector<double> xy;
  xy.reserve(nv * 2);
  for (size_t k = 0; k < nv; ++k) {
    xy.push_back(baselineLocalXyz[k * 3 + 0]);
    xy.push_back(baselineLocalXyz[k * 3 + 1]);
  }
  std::vector<double> nxy;
  if (!BaselineOutwardNormals(xy, closed, def.sideLeft, &nxy)) return false;

  SideSlopes slopes;
  slopes.cutRun = def.cutRun;
  slopes.fillRun = def.fillRun;
  for (size_t k = 0; k < nv; ++k) {
    const double bx = baselineLocalXyz[k * 3 + 0];
    const double by = baselineLocalXyz[k * 3 + 1];
    const double bz = baselineLocalXyz[k * 3 + 2];
    const double dx = nxy[k * 2 + 0];
    const double dy = nxy[k * 2 + 1];
    if (dx == 0.0 && dy == 0.0) {
      ++out->degenerate;
      continue;
    }

    DaylightPoint d;
    if (def.target == CadGradingDefinition::Target::Surface) {
      if (!ground) {
        ++out->offSurface;
        continue;
      }
      d = SolveDaylightPoint(*ground, bx, by, bz, dx, dy, slopes, search);
    } else {
      double offset = 0.0, z = bz;
      switch (def.target) {
        case CadGradingDefinition::Target::Distance:
          offset = def.targetValue;
          z += offset * def.distanceGradePercent / 100.0;
          break;
        case CadGradingDefinition::Target::AbsoluteElevation: {
          z = def.targetValue;
          const double delta = z - bz;
          offset = std::abs(delta) * (delta > 0.0 ? slopes.cutRun : slopes.fillRun);
          break;
        }
        case CadGradingDefinition::Target::RelativeElevation: {
          const double delta = def.targetValue;
          z += delta;
          offset = std::abs(delta) * (delta > 0.0 ? slopes.cutRun : slopes.fillRun);
          break;
        }
        case CadGradingDefinition::Target::Surface: break;
      }
      d.daylighted = true;
      d.offset = offset;
      d.x = bx + dx * offset;
      d.y = by + dy * offset;
      d.z = z;
      if (!std::isfinite(d.x) || !std::isfinite(d.y) || !std::isfinite(d.z) || !std::isfinite(offset) ||
          offset < 0.0)
        d.daylighted = false;
    }
    if (!d.daylighted) {
      switch (d.why) {
        case DaylightFailure::BaselineOutsideSurface:
        case DaylightFailure::SlopeLeftSurface: ++out->offSurface; break;
        case DaylightFailure::NeverMeets:       ++out->neverMet; break;
        default:                                ++out->degenerate; break;
      }
      continue;
    }
    if (d.offset <= 1e-9)
      ++out->onGrade;
    else if (d.inCut)
      ++out->cut;
    else
      ++out->fill;
    out->xyz.insert(out->xyz.end(), {d.x, d.y, d.z});
  }
  return true;
}

std::vector<std::vector<double>> GradingMemberStrips(const std::vector<double>& baselineLocalXyz,
                                                     const std::vector<double>& daylightLocalXyz, bool closed) {
  const size_t n = baselineLocalXyz.size() / 3;
  std::vector<std::vector<double>> strips;
  if (n < 2 || daylightLocalXyz.size() != baselineLocalXyz.size()) return strips;
  strips.reserve(n);
  const auto put = [](std::vector<double>& strip, const std::vector<double>& line, size_t i) {
    strip.insert(strip.end(), {line[i * 3], line[i * 3 + 1], line[i * 3 + 2]});
  };
  for (size_t i = 0; i < (closed ? n : n - 1); ++i) {
    const size_t j = (i + 1) % n;
    std::vector<double> strip;
    strip.reserve(12);
    put(strip, baselineLocalXyz, i);
    put(strip, baselineLocalXyz, j);
    put(strip, daylightLocalXyz, j);
    put(strip, daylightLocalXyz, i);
    strips.push_back(std::move(strip));
  }
  return strips;
}

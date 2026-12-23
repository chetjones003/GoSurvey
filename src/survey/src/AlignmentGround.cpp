#include "GoSurvey/Survey/AlignmentGroundModel.hpp"

#include <algorithm>
#include <cmath>

namespace alignment {
namespace {

/// Points the alignment passes through. Mid-tangent, mid-curve, centre and PI are construction or display points, not
/// places the alignment runs over, so they are not sampled (REQ-497.3 asks for the geometry points themselves).
bool LiesOnAlignment(GeometryPointCode code) {
  switch (code) {
    case GeometryPointCode::LineMidPt:
    case GeometryPointCode::CurveMidPt:
    case GeometryPointCode::CurveCenter:
    case GeometryPointCode::CurvePI:
    case GeometryPointCode::SpiralPI:
      return false;
    default:
      return true;
  }
}

constexpr double kSameStation = 1e-9;
constexpr double kSameBreak = 1e-7;

/// Where \p side changes sign between s0 and s1, where it runs one way only.
template <typename Side>
double Crossing(const Side& side, double s0, double s1, double f0, double f1) {
  for (int i = 0; i < 100 && s1 - s0 > 1e-13 * (1.0 + std::fabs(s1)); ++i) {
    // The straight-line guess lands at once on a tangent; every other step halves, so a curve closes in too.
    const double s = i % 2 == 0 ? std::clamp(s0 + f0 / (f0 - f1) * (s1 - s0), s0, s1) : 0.5 * (s0 + s1);
    const double f = side(s);
    if (f == 0.0) return s;
    ((f < 0.0) == (f0 < 0.0) ? s0 : s1) = s;
    ((f < 0.0) == (f0 < 0.0) ? f0 : f1) = f;
  }
  return std::fabs(f0) < std::fabs(f1) ? s0 : s1;
}

}  // namespace

GroundPoint GroundAt(const Alignment& a, const survey::ElevationSampler& sampleElevation, double internalStation, double offset) {
  GroundPoint g;
  g.internalStation = internalStation;
  g.offset = offset;
  if (a.Empty()) return g;
  // A station past either end is not on the alignment, so it has no ground (the clamped point would be a lie).
  if (internalStation < a.StartStation() - kSameStation || internalStation > a.EndStation() + kSameStation) return g;
  g.point = a.GetPointFromStationOffset(internalStation, offset);
  double z = 0.0;
  if (sampleElevation && sampleElevation(g.point.x, g.point.y, &z)) {
    g.hasGround = true;
    g.ground = z;
  }
  return g;
}

bool SampleGround(const Alignment& a, const survey::ElevationSampler& sampleElevation, double interval, int maxSamples,
                  std::vector<GroundPoint>* out, std::string* err) {
  if (out == nullptr) return false;
  out->clear();
  if (a.Empty()) {
    if (err != nullptr) *err = "the alignment has no geometry";
    return false;
  }
  if (!(interval > 0.0) || !std::isfinite(interval)) {
    if (err != nullptr) *err = "the sampling interval must be a positive number";
    return false;
  }
  const double length = a.Length();
  // Stations 0, interval, 2*interval, ... up to the end (inclusive), then the end itself if the step missed it.
  const double steps = std::floor(length / interval + kSameStation);
  if (steps + 2.0 > static_cast<double>(maxSamples)) {
    if (err != nullptr) *err = "the interval gives more than " + std::to_string(maxSamples) + " samples; use a larger interval";
    return false;
  }
  std::vector<double> stations;
  stations.reserve(static_cast<size_t>(steps) + 2);
  for (double k = 0.0; k <= steps; k += 1.0) stations.push_back(std::min(k * interval, length));
  stations.push_back(length);
  for (const GeometryPoint& gp : a.GeometryPoints()) {
    if (LiesOnAlignment(gp.code)) stations.push_back(gp.internalStation - a.StartStation());
  }
  for (double& s : stations) s = std::clamp(s, 0.0, length);
  std::sort(stations.begin(), stations.end());
  stations.erase(std::unique(stations.begin(), stations.end(),
                             [](double x, double y) { return std::fabs(x - y) <= kSameStation; }),
                 stations.end());
  if (static_cast<int>(stations.size()) > maxSamples) {
    if (err != nullptr) *err = "too many samples; use a larger interval";
    return false;
  }
  out->reserve(stations.size());
  for (const double s : stations) out->push_back(GroundAt(a, sampleElevation, a.StartStation() + s, 0.0));
  return true;
}

void AddGroundBreaks(const Alignment& a, const std::vector<double>& vertsXyz, const std::vector<std::uint32_t>& indices,
                     const survey::ElevationSampler& sampleElevation, std::vector<GroundPoint>* samples) {
  const geometry::TriangleGridIndex index = geometry::BuildTriangleGridIndex(vertsXyz, indices);
  if (index.empty() || samples == nullptr) return;
  std::vector<GroundPoint> breaks;
  for (int e = 0; e < static_cast<int>(a.Entities().size()); ++e) {
    const double start = a.EntityStartStation(e), length = a.EntityEndStation(e) - start;
    // Pieces a few index cells long that turn at most 45 degrees, so the heading passes an edge's direction once at most.
    const double turn = length * std::max(std::fabs(a.GetCurvatureAtStation(start + 1e-9 * length)),
                                          std::fabs(a.GetCurvatureAtStation(start + (1.0 - 1e-9) * length)));
    const double pieces = std::clamp(std::ceil(std::max(length / (4.0 * index.cellSize), turn / (0.25 * kPi))), 1.0, 1e6);
    const double step = length / pieces, bulge = step * turn / pieces;
    for (double k = 0.0; k < pieces; k += 1.0) {
      const double from = k * step, to = k + 1.0 < pieces ? (k + 1.0) * step : length;
      const Point2 p0 = a.PointAtEntityDistance(e, from), p1 = a.PointAtEntityDistance(e, to);
      for (const std::uint32_t t : geometry::TrianglesNearBox(index, std::min(p0.x, p1.x) - bulge, std::min(p0.y, p1.y) - bulge,
                                                              std::max(p0.x, p1.x) + bulge, std::max(p0.y, p1.y) + bulge)) {
        for (size_t corner = 0; corner < 3; ++corner) {
          const size_t ia = static_cast<size_t>(indices[t * size_t{3} + corner]) * 3;
          const size_t ib = static_cast<size_t>(indices[t * size_t{3} + (corner + 1) % 3]) * 3;
          if (ia + 2 >= vertsXyz.size() || ib + 2 >= vertsXyz.size()) continue;
          const double ax = vertsXyz[ia], ay = vertsXyz[ia + 1];
          const double run = std::hypot(vertsXyz[ib] - ax, vertsXyz[ib + 1] - ay);
          if (!(run > 0.0)) continue;
          const double dx = (vertsXyz[ib] - ax) / run, dy = (vertsXyz[ib + 1] - ay) / run;
          const auto side = [&](double s) {
            const Point2 p = a.PointAtEntityDistance(e, s);
            return dx * (p.y - ay) - dy * (p.x - ax);
          };
          const auto heading = [&](double s) {
            const Point2 along = a.GetTangentAtStation(start + s);
            return dx * along.y - dy * along.x;
          };
          double cut[3] = {from, to, to};
          int parts = 1;
          if (turn > 0.0) {
            const double inset = 1e-9 * step;  // a joint belongs to the element before it
            const double h0 = heading(from + inset), h1 = heading(to - inset);
            if (h0 * h1 < 0.0) {
              cut[1] = Crossing(heading, from + inset, to - inset, h0, h1);
              parts = 2;
            }
          }
          for (int part = 0; part < parts; ++part) {
            const double f0 = side(cut[part]), f1 = side(cut[part + 1]);
            // An edge through the joint of two elements can miss both by a last digit, so an end that close is on it.
            const bool nearer = std::fabs(f0) <= std::fabs(f1);
            const bool touches = f0 * f1 >= 0.0;
            if (f0 == f1 || (touches && std::min(std::fabs(f0), std::fabs(f1)) > kSameBreak)) continue;
            const double s = touches ? cut[nearer ? part : part + 1] : Crossing(side, cut[part], cut[part + 1], f0, f1);
            const Point2 p = a.PointAtEntityDistance(e, s);
            const double along = dx * (p.x - ax) + dy * (p.y - ay);
            if (along < -kSameBreak || along > run + kSameBreak) continue;
            const double share = std::clamp(along / run, 0.0, 1.0);
            breaks.push_back({start + s, 0.0, p, true, vertsXyz[ia + 2] + share * (vertsXyz[ib + 2] - vertsXyz[ia + 2])});
          }
        }
      }
    }
  }
  if (breaks.empty()) return;
  const size_t sampled = samples->size();
  breaks.insert(breaks.begin(), samples->begin(), samples->end());
  std::vector<size_t> order(breaks.size());
  for (size_t i = 0; i < order.size(); ++i) order[i] = i;
  std::stable_sort(order.begin(), order.end(),
                   [&](size_t p, size_t q) { return breaks[p].internalStation < breaks[q].internalStation; });
  samples->clear();
  bool lastIsBreak = false;
  for (const size_t i : order) {
    const GroundPoint& next = breaks[i];
    const bool isBreak = i >= sampled;
    if (!samples->empty()) {
      GroundPoint& last = samples->back();
      if (next.internalStation - last.internalStation <= kSameBreak) {
        if (!last.hasGround && next.hasGround) {
          last.hasGround = true;
          last.ground = next.ground;
        }
        lastIsBreak = lastIsBreak || isBreak;
        continue;
      }
      if (last.hasGround && next.hasGround && (isBreak || lastIsBreak)) {
        const GroundPoint middle = GroundAt(a, sampleElevation, 0.5 * (last.internalStation + next.internalStation), 0.0);
        if (!middle.hasGround) samples->push_back(middle);
      }
    }
    samples->push_back(next);
    lastIsBreak = isBreak;
  }
}

}  // namespace alignment

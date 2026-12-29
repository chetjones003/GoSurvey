#include "GoSurvey/Terrain/tinthin.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>

#include "GoSurvey/Terrain/surfacevolume.hpp"

namespace {

constexpr double kMaxSamplerCells = 4'000'000.0;
/// How many points are looked at between two questions whether to stop.
constexpr std::size_t kStopEvery = 65'536;

/// The convex hull in plan: with it in, every other point is on the surface.
std::vector<std::size_t> PlanHull(const std::vector<TinInputPoint>& p) {
  std::vector<std::size_t> order(p.size());
  std::iota(order.begin(), order.end(), std::size_t{0});
  std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
    return p[a].x != p[b].x ? p[a].x < p[b].x : p[a].y < p[b].y;
  });
  std::vector<std::size_t> hull;
  const auto grow = [&](std::size_t floor, std::size_t i) {
    while (hull.size() >= floor + 2) {
      const TinInputPoint &a = p[hull[hull.size() - 2]], &b = p[hull.back()], &c = p[i];
      if ((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x) > 0.0)
        break;
      hull.pop_back();
    }
    hull.push_back(i);
  };
  for (const std::size_t i : order)
    grow(0, i);
  const std::size_t lower = hull.size() - 1;
  for (std::size_t k = order.size() - 1; k-- > 0;)
    grow(lower, order[k]);
  hull.pop_back();
  return hull;
}

}  // namespace

PlanGridSampler::PlanGridSampler(double minX, double minY, double maxX, double maxY, double cell)
    : grid_(minX, minY, maxX, maxY, cell, kMaxSamplerCells), cells_(grid_.size()) {}

void PlanGridSampler::measure(double x, double y, double z) {
  Cell& c = cells_[grid_.cellOf(x, y)];
  c.sum += z;
  ++c.count;
}

void PlanGridSampler::pick(double x, double y, double z) {
  Cell& c = cells_[grid_.cellOf(x, y)];
  if (c.count == 0)
    return;
  const double middle = c.sum / c.count;
  if (c.picked && std::fabs(z - middle) >= std::fabs(c.z - middle))
    return;
  c.x = x;
  c.y = y;
  c.z = z;
  c.picked = true;
}

std::size_t PlanGridSampler::filledCells() const {
  return static_cast<std::size_t>(std::count_if(cells_.begin(), cells_.end(), [](const Cell& c) { return c.count > 0; }));
}

std::vector<TinInputPoint> PlanGridSampler::points() const {
  // Two either side of a cell's edge can be so near each other that a TIN takes them for the same place: one is enough.
  std::vector<char> used(cells_.size(), 0);
  const auto repeats = [&](const Cell& c, int col, int row) {
    if (col < 0 || row < 0 || col >= grid_.cols)
      return false;
    const std::size_t i = grid_.at(col, row);
    return used[i] && std::fabs(cells_[i].x - c.x) <= kTinPlanEpsilon && std::fabs(cells_[i].y - c.y) <= kTinPlanEpsilon;
  };
  std::vector<TinInputPoint> out;
  std::size_t i = 0;
  for (int row = 0; row < grid_.rows; ++row)
    for (int col = 0; col < grid_.cols; ++col, ++i) {
      const Cell& c = cells_[i];
      if (!c.picked || repeats(c, col - 1, row) || repeats(c, col - 1, row - 1) || repeats(c, col, row - 1) ||
          repeats(c, col + 1, row - 1))
        continue;
      used[i] = 1;
      out.push_back({c.x, c.y, c.z});
    }
  return out;
}

TinThinResult ThinForTin(const std::vector<TinInputPoint>& candidates, double tolerance, std::size_t maxPoints,
                         const std::function<bool()>& stopped) {
  TinThinResult out;
  if (candidates.size() <= 3) {
    out.points = candidates;
    return out;
  }
  std::vector<char> kept(candidates.size(), 0);
  const auto keep = [&](std::size_t i) {
    if (!kept[i]) {
      kept[i] = 1;
      out.points.push_back(candidates[i]);
    }
  };
  // The hull, so that every other point is on the surface. Of a round scan with few points allowed, part of it.
  const std::vector<std::size_t> hull = PlanHull(candidates);
  const std::size_t hullStep = hull.size() / std::max<std::size_t>(3, maxPoints / 2) + 1;
  for (std::size_t i = 0; i < hull.size(); i += hullStep)
    keep(hull[i]);
  // A coarse even cover to start from, so no first triangle spans more ground than one point can mend.
  const std::size_t start = std::clamp<std::size_t>(maxPoints / 4, 1, 1000);
  double minX = candidates[0].x, maxX = minX, minY = candidates[0].y, maxY = minY;
  for (const TinInputPoint& p : candidates) {
    minX = std::min(minX, p.x);
    maxX = std::max(maxX, p.x);
    minY = std::min(minY, p.y);
    maxY = std::max(maxY, p.y);
  }
  const std::size_t across = static_cast<std::size_t>(std::sqrt(static_cast<double>(start)));
  const double wide = std::max({maxX - minX, maxY - minY, 1e-9}) / static_cast<double>(std::max<std::size_t>(1, across));
  std::vector<char> covered((across + 1) * (across + 1), 0);
  for (std::size_t i = 0; i < candidates.size(); ++i) {
    char& cell = covered[static_cast<std::size_t>((candidates[i].y - minY) / wide) * (across + 1) +
                         static_cast<std::size_t>((candidates[i].x - minX) / wide)];
    if (!cell && out.points.size() < maxPoints)
      keep(i);
    cell = 1;
  }

  for (;;) {
    const TinBuildResult tin = BuildTin(out.points);
    if (!tin.ok() || (stopped && stopped()))
      return out;
    // The point that is farthest off in each triangle.
    struct Worst {
      double off = 0.0;
      std::size_t point = 0;
    };
    std::vector<Worst> worst(static_cast<std::size_t>(tin.triangleCount()));
    const TinSpatialIndex index = BuildTinSpatialIndex(tin.vertsXyz, tin.indices);
    out.worst = 0.0;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
      if (i % kStopEvery == 0 && stopped && stopped())
        return out;
      if (kept[i])
        continue;
      double z = 0.0;
      std::size_t tri = 0;
      if (!TinElevationAtIndexed(tin.vertsXyz, tin.indices, index, candidates[i].x, candidates[i].y, &z, &tri))
        continue;
      const double off = std::fabs(candidates[i].z - z);
      out.worst = std::max(out.worst, off);
      if (off > worst[tri].off)
        worst[tri] = {off, i};
    }
    if (out.worst <= tolerance) {
      // Points beyond a hull that was only partly kept were not measured: the rest of it goes in as far as there is room.
      const std::size_t before = out.points.size();
      for (const std::size_t i : hull)
        if (out.points.size() < maxPoints)
          keep(i);
        else
          out.hitMaxPoints = out.hitMaxPoints || !kept[i];
      if (out.points.size() == before)
        return out;
      out.hitMaxPoints = false;
      continue;
    }
    if (out.points.size() >= maxPoints) {
      out.hitMaxPoints = true;
      return out;
    }
    std::vector<Worst> add;
    for (const Worst& w : worst)
      if (w.off > tolerance)
        add.push_back(w);
    // Near the limit, the ones that matter most.
    std::sort(add.begin(), add.end(), [](const Worst& a, const Worst& b) { return a.off != b.off ? a.off > b.off : a.point < b.point; });
    add.resize(std::min(add.size(), maxPoints - out.points.size()));
    for (const Worst& w : add)
      keep(w.point);
  }
}

TinFitReport TinFitOf(const std::vector<TinInputPoint>& points, const std::vector<TinInputPoint>& check,
                      const std::function<bool()>& stopped) {
  TinFitReport report;
  const TinBuildResult tin = BuildTin(points);
  if (!tin.ok())
    return report;
  const TinSpatialIndex index = BuildTinSpatialIndex(tin.vertsXyz, tin.indices);
  double sum = 0.0;
  for (std::size_t i = 0; i < check.size(); ++i) {
    if (i % kStopEvery == 0 && stopped && stopped())
      break;
    const TinInputPoint& p = check[i];
    double z = 0.0;
    if (!TinElevationAtIndexed(tin.vertsXyz, tin.indices, index, p.x, p.y, &z))
      continue;
    const double off = std::fabs(p.z - z);
    ++report.count;
    sum += off;
    report.worst = std::max(report.worst, off);
  }
  if (report.count > 0)
    report.average = sum / static_cast<double>(report.count);
  return report;
}

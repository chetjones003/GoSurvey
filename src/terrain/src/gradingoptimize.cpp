#include <GoSurvey/Terrain/gradingoptimize.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <limits>
#include <queue>
#include <utility>

namespace GoSurvey::Terrain {
namespace {

bool IsValidTin(const std::vector<double>& xyz, const std::vector<std::uint32_t>& indices) {
  if (xyz.size() < 9 || xyz.size() % 3 != 0 || indices.size() < 3 || indices.size() % 3 != 0) return false;
  const std::size_t vertexCount = xyz.size() / 3;
  return std::all_of(xyz.begin(), xyz.end(), [](double v) { return std::isfinite(v); }) &&
         std::all_of(indices.begin(), indices.end(), [&](std::uint32_t i) { return i < vertexCount; });
}

constexpr int kMaxBracketSteps = 60;
constexpr int kMaxNarrowingSteps = 64;

}  // namespace

GradingOptimizationResult OptimizeGradingElevationOffset(
    const std::vector<double>& groundVertsXyz, const std::vector<std::uint32_t>& groundIndices,
    const std::vector<double>& designVertsXyz, const std::vector<std::uint32_t>& designIndices,
    double targetNetFt3, double toleranceFt3, const std::atomic<bool>* cancel,
    const std::function<void(const GradingOptimizationStep&)>& onStep) {
  if (std::isfinite(targetNetFt3) &&
      (!IsValidTin(groundVertsXyz, groundIndices) || !IsValidTin(designVertsXyz, designIndices))) {
    GradingOptimizationResult refused;
    refused.targetNetFt3 = targetNetFt3;
    refused.message = "The ground and the grading group must both have a valid built triangulation.";
    return refused;
  }
  std::vector<double> shifted = designVertsXyz;
  const auto volumeAt = [&](double offset, SurfaceVolumeResult* volume) {
    for (std::size_t i = 2; i < shifted.size(); i += 3) {
      shifted[i] = designVertsXyz[i] + offset;
      if (!std::isfinite(shifted[i])) return false;
    }
    *volume = ComputeSurfaceVolume(groundVertsXyz, groundIndices, shifted, designIndices);
    return true;
  };
  return OptimizeGradingOffset(volumeAt, targetNetFt3, toleranceFt3, cancel, onStep);
}

GradingOptimizationResult OptimizeGradingOffset(const GradingVolumeAtOffset& volumeAt, double targetNetFt3,
                                                double toleranceFt3, const std::atomic<bool>* cancel,
                                                const std::function<void(const GradingOptimizationStep&)>& onStep) {
  GradingOptimizationResult result;
  result.targetNetFt3 = targetNetFt3;
  if (!std::isfinite(targetNetFt3)) {
    result.message = "The target net volume must be a finite number.";
    return result;
  }
  if (!std::isfinite(toleranceFt3) || toleranceFt3 <= 0.0) {
    result.message = "The volume tolerance must be a number above zero.";
    return result;
  }

  double a = 0.0, b = 0.0;  // the search interval; it holds the target once `bracketed`
  bool bracketed = false;
  // Net minus target at `offset`, or false when that offset leaves no usable comparison.
  const auto evaluate = [&](double offset, GradingOptimizationPhase phase, SurfaceVolumeResult* volume,
                            double* error) {
    if (cancel && cancel->load(std::memory_order_relaxed)) {
      result.cancelled = true;
      return false;
    }
    if (!std::isfinite(offset) || !volumeAt(offset, volume)) return false;
    if (!volume->overlapped || !std::isfinite(volume->netFt3)) return false;
    *error = volume->netFt3 - targetNetFt3;
    if (onStep) {
      GradingOptimizationStep step;
      step.index = result.evaluations;
      step.phase = phase;
      step.elevationOffset = offset;
      step.errorFt3 = *error;
      step.volumes = *volume;
      step.bracketLow = bracketed ? std::min(a, b) : offset;
      step.bracketHigh = bracketed ? std::max(a, b) : offset;
      onStep(step);
    }
    ++result.evaluations;
    return true;
  };
  const auto succeed = [&](double offset, const SurfaceVolumeResult& volume, double error) {
    result.succeeded = true;
    result.elevationOffset = offset;
    result.volumes = volume;
    result.targetErrorFt3 = error;
    result.message = offset == 0.0 ? "The target is already met; no elevation change is needed."
                                   : "Target reached.";
    return result;
  };
  const auto fail = [&](const char* message) {
    result.message = result.cancelled ? "Optimization was stopped." : message;
    return result;
  };
  const auto withinTolerance = [toleranceFt3](double error) { return std::abs(error) <= toleranceFt3; };

  SurfaceVolumeResult volumeA;
  double errorA = 0.0;
  if (!evaluate(0.0, GradingOptimizationPhase::Start, &volumeA, &errorA) || volumeA.commonAreaFt2 <= 0.0)
    return fail("The ground and the grading group have no common area.");
  if (withinTolerance(errorA)) return succeed(0.0, volumeA, errorA);

  // Net volume changes by the common area for each foot of offset, so start from that estimate and
  // double it until the target lies between the two ends.
  b = -errorA / volumeA.commonAreaFt2;
  SurfaceVolumeResult volumeB;
  double errorB = 0.0;
  bool lostOverlap = false;
  for (int step = 0; step < kMaxBracketSteps; ++step) {
    const auto phase = step == 0 ? GradingOptimizationPhase::Estimate : GradingOptimizationPhase::Bracket;
    if (!evaluate(b, phase, &volumeB, &errorB)) {
      lostOverlap = std::isfinite(b) && !result.cancelled;
      break;
    }
    if (withinTolerance(errorB)) return succeed(b, volumeB, errorB);
    if ((errorB > 0.0) != (errorA > 0.0)) {
      bracketed = true;
      break;
    }
    a = b;
    errorA = errorB;
    b *= 2.0;
  }
  if (!bracketed)
    return fail(lostOverlap ? "The ground and the grading group lost their common area during the search."
                            : "No finite elevation change reaches the target net volume.");

  // Illinois false position: keeps the bracket, converges in a step or two on a near-linear net.
  for (int step = 0; step < kMaxNarrowingSteps; ++step) {
    double c = b - errorB * (b - a) / (errorB - errorA);
    if (!std::isfinite(c) || c <= std::min(a, b) || c >= std::max(a, b)) c = 0.5 * (a + b);
    if (c == a || c == b) break;  // the bracket is as narrow as a double allows
    SurfaceVolumeResult volumeC;
    double errorC = 0.0;
    if (!evaluate(c, GradingOptimizationPhase::Narrow, &volumeC, &errorC))
      return fail("The ground and the grading group lost their common area during the search.");
    if (withinTolerance(errorC)) return succeed(c, volumeC, errorC);
    if ((errorC > 0.0) != (errorB > 0.0)) {
      a = b;
      errorA = errorB;
    } else {
      errorA *= 0.5;
    }
    b = c;
    errorB = errorC;
  }
  return fail("The target net volume could not be reached within the tolerance.");
}

GradingOptimizationPicture PictureGradingOptimization(
    const std::vector<double>& groundVertsXyz, const std::vector<std::uint32_t>& groundIndices,
    const std::vector<double>& designVertsXyz, const std::vector<std::uint32_t>& designIndices, int maxCells,
    int sectionSamples, const std::atomic<bool>* cancel) {
  GradingOptimizationPicture picture;
  if (!IsValidTin(groundVertsXyz, groundIndices) || !IsValidTin(designVertsXyz, designIndices) || maxCells < 4)
    return picture;
  double minX = designVertsXyz[0], maxX = minX, minY = designVertsXyz[1], maxY = minY;
  for (std::size_t i = 0; i + 2 < designVertsXyz.size(); i += 3) {
    minX = std::min(minX, designVertsXyz[i]);
    maxX = std::max(maxX, designVertsXyz[i]);
    minY = std::min(minY, designVertsXyz[i + 1]);
    maxY = std::max(maxY, designVertsXyz[i + 1]);
  }
  // A margin of a fifth of the larger side shows the ground the design sits in.
  const double margin = 0.2 * std::max({maxX - minX, maxY - minY, 1.0});
  picture.x0 = minX - margin;
  picture.x1 = maxX + margin;
  picture.y0 = minY - margin;
  picture.y1 = maxY + margin;
  const double w = picture.x1 - picture.x0, h = picture.y1 - picture.y0;
  const double cell = std::sqrt(w * h / static_cast<double>(maxCells));
  picture.cols = std::max(2, static_cast<int>(std::ceil(w / cell)));
  picture.rows = std::max(2, static_cast<int>(std::ceil(h / cell)));

  const TinSpatialIndex groundIndex = BuildTinSpatialIndex(groundVertsXyz, groundIndices);
  const TinSpatialIndex designIndex = BuildTinSpatialIndex(designVertsXyz, designIndices);
  const double nan = std::numeric_limits<double>::quiet_NaN();
  const auto sample = [&](const std::vector<double>& xyz, const std::vector<std::uint32_t>& indices,
                          const TinSpatialIndex& index, double x, double y) {
    double z = nan;
    return TinElevationAtIndexed(xyz, indices, index, x, y, &z) ? z : nan;
  };
  const std::size_t cells = static_cast<std::size_t>(picture.cols) * static_cast<std::size_t>(picture.rows);
  picture.groundZ.resize(cells);
  picture.designZ.resize(cells);
  for (int r = 0; r < picture.rows; ++r) {
    if (cancel && cancel->load(std::memory_order_relaxed)) return GradingOptimizationPicture{};
    const double y = picture.y0 + (static_cast<double>(r) + 0.5) * h / picture.rows;
    for (int c = 0; c < picture.cols; ++c) {
      const double x = picture.x0 + (static_cast<double>(c) + 0.5) * w / picture.cols;
      const std::size_t k = static_cast<std::size_t>(r) * static_cast<std::size_t>(picture.cols) + static_cast<std::size_t>(c);
      picture.groundZ[k] = static_cast<float>(sample(groundVertsXyz, groundIndices, groundIndex, x, y));
      picture.designZ[k] = static_cast<float>(sample(designVertsXyz, designIndices, designIndex, x, y));
    }
  }

  picture.sectionY = 0.5 * (minY + maxY);
  const int n = std::max(2, sectionSamples);
  for (int i = 0; i < n; ++i) {
    const double x = picture.x0 + w * static_cast<double>(i) / static_cast<double>(n - 1);
    picture.sectionX.push_back(x);
    picture.sectionGroundZ.push_back(sample(groundVertsXyz, groundIndices, groundIndex, x, picture.sectionY));
    picture.sectionDesignZ.push_back(sample(designVertsXyz, designIndices, designIndex, x, picture.sectionY));
  }
  return picture;
}

GradingOptimizationPicture RepictureGradingDesign(const GradingOptimizationPicture& base,
                                                  const std::vector<double>& designVertsXyz,
                                                  const std::vector<std::uint32_t>& designIndices,
                                                  const std::atomic<bool>* cancel) {
  if (base.cols == 0 || !IsValidTin(designVertsXyz, designIndices)) return {};
  GradingOptimizationPicture picture = base;
  const TinSpatialIndex designIndex = BuildTinSpatialIndex(designVertsXyz, designIndices);
  const double nan = std::numeric_limits<double>::quiet_NaN();
  const auto sample = [&](double x, double y) {
    double z = nan;
    return TinElevationAtIndexed(designVertsXyz, designIndices, designIndex, x, y, &z) ? z : nan;
  };
  const double w = picture.x1 - picture.x0, h = picture.y1 - picture.y0;
  for (int r = 0; r < picture.rows; ++r) {
    if (cancel && cancel->load(std::memory_order_relaxed)) return {};
    const double y = picture.y0 + (static_cast<double>(r) + 0.5) * h / picture.rows;
    for (int c = 0; c < picture.cols; ++c) {
      const double x = picture.x0 + (static_cast<double>(c) + 0.5) * w / picture.cols;
      picture.designZ[static_cast<std::size_t>(r) * static_cast<std::size_t>(picture.cols) + static_cast<std::size_t>(c)] =
          static_cast<float>(sample(x, y));
    }
  }
  for (std::size_t i = 0; i < picture.sectionX.size(); ++i)
    picture.sectionDesignZ[i] = sample(picture.sectionX[i], picture.sectionY);
  return picture;
}

GradingPonding FindGradingPonding(const GradingOptimizationPicture& picture, double elevationOffset,
                                  double minDepthFt, const std::vector<double>& outletsXy) {
  GradingPonding out;
  const int cols = picture.cols, rows = picture.rows;
  const std::size_t n = static_cast<std::size_t>(cols) * static_cast<std::size_t>(rows);
  if (cols < 3 || rows < 3 || picture.groundZ.size() != n || picture.designZ.size() != n) return out;
  const auto at = [cols](int c, int r) { return static_cast<std::size_t>(r) * static_cast<std::size_t>(cols) + static_cast<std::size_t>(c); };

  std::vector<double> z(n), filled(n, std::numeric_limits<double>::quiet_NaN());
  std::vector<char> design(n, 0);
  for (std::size_t k = 0; k < n; ++k) {
    const bool hasDesign = std::isfinite(picture.designZ[k]);
    design[k] = hasDesign ? 1 : 0;
    z[k] = hasDesign ? static_cast<double>(picture.designZ[k]) + elevationOffset : static_cast<double>(picture.groundZ[k]);
  }

  // Priority flood: start from every cell water can leave by (the edge, or next to no surface), then always grow from
  // the lowest water level reached so far. A cell's water level is the highest point on its lowest way out.
  using Item = std::pair<double, std::size_t>;
  std::priority_queue<Item, std::vector<Item>, std::greater<>> open;
  constexpr int dc[8] = {1, -1, 0, 0, 1, 1, -1, -1}, dr[8] = {0, 0, 1, -1, 1, -1, 1, -1};
  for (int r = 0; r < rows; ++r)
    for (int c = 0; c < cols; ++c) {
      const std::size_t k = at(c, r);
      if (!std::isfinite(z[k])) continue;
      bool outlet = c == 0 || r == 0 || c == cols - 1 || r == rows - 1;
      for (int d = 0; d < 8 && !outlet; ++d) outlet = !std::isfinite(z[at(c + dc[d], r + dr[d])]);
      if (outlet) {
        filled[k] = z[k];
        open.emplace(z[k], k);
      }
    }
  // A drain lets water out where it sits.
  const double cellW = (picture.x1 - picture.x0) / cols, cellH = (picture.y1 - picture.y0) / rows;
  for (std::size_t d = 0; d + 1 < outletsXy.size(); d += 2) {
    const int c = static_cast<int>(std::floor((outletsXy[d] - picture.x0) / cellW));
    const int r = static_cast<int>(std::floor((outletsXy[d + 1] - picture.y0) / cellH));
    if (c < 0 || r < 0 || c >= cols || r >= rows) continue;
    const std::size_t k = at(c, r);
    if (!std::isfinite(z[k]) || std::isfinite(filled[k])) continue;
    filled[k] = z[k];
    open.emplace(z[k], k);
  }
  while (!open.empty()) {
    const auto [level, k] = open.top();
    open.pop();
    const int c = static_cast<int>(k % static_cast<std::size_t>(cols)), r = static_cast<int>(k / static_cast<std::size_t>(cols));
    for (int d = 0; d < 8; ++d) {
      const int nc = c + dc[d], nr = r + dr[d];
      if (nc < 0 || nr < 0 || nc >= cols || nr >= rows) continue;
      const std::size_t m = at(nc, nr);
      if (!std::isfinite(z[m]) || std::isfinite(filled[m])) continue;
      filled[m] = std::max(z[m], level);
      open.emplace(filled[m], m);
    }
  }

  // Group the wet cells into ponds and keep the ones deep enough that touch the design.
  const double cellArea = (picture.x1 - picture.x0) / cols * ((picture.y1 - picture.y0) / rows);
  out.waterDepth.assign(n, 0.0f);
  std::vector<int> label(n, -1);
  std::vector<std::size_t> stack, members;
  for (std::size_t seed = 0; seed < n; ++seed) {
    if (label[seed] >= 0 || !(filled[seed] - z[seed] > 1e-9)) continue;
    GradingPond pond;
    bool touchesDesign = false;
    members.clear();
    stack.assign(1, seed);
    label[seed] = 0;
    while (!stack.empty()) {
      const std::size_t k = stack.back();
      stack.pop_back();
      members.push_back(k);
      const double depth = filled[k] - z[k];
      const int c = static_cast<int>(k % static_cast<std::size_t>(cols)), r = static_cast<int>(k / static_cast<std::size_t>(cols));
      pond.volumeFt3 += depth * cellArea;
      pond.maxDepthFt = std::max(pond.maxDepthFt, depth);
      pond.waterElevation = filled[k];
      pond.centroidX += picture.x0 + (c + 0.5) * (picture.x1 - picture.x0) / cols;
      pond.centroidY += picture.y0 + (r + 0.5) * (picture.y1 - picture.y0) / rows;
      touchesDesign = touchesDesign || design[k];
      for (int d = 0; d < 8; ++d) {
        const int nc = c + dc[d], nr = r + dr[d];
        if (nc < 0 || nr < 0 || nc >= cols || nr >= rows) continue;
        const std::size_t m = at(nc, nr);
        if (d < 4) touchesDesign = touchesDesign || design[m];
        if (label[m] >= 0 || !(filled[m] - z[m] > 1e-9)) continue;
        label[m] = 0;
        stack.push_back(m);
      }
    }
    if (!touchesDesign || pond.maxDepthFt < minDepthFt) continue;
    pond.cells = static_cast<int>(members.size());
    pond.areaFt2 = pond.cells * cellArea;
    pond.centroidX /= pond.cells;
    pond.centroidY /= pond.cells;
    for (const std::size_t k : members) out.waterDepth[k] = static_cast<float>(filled[k] - z[k]);
    out.ponds.push_back(pond);
  }
  std::sort(out.ponds.begin(), out.ponds.end(),
            [](const GradingPond& a, const GradingPond& b) { return a.maxDepthFt > b.maxDepthFt; });
  return out;
}


}  // namespace GoSurvey::Terrain

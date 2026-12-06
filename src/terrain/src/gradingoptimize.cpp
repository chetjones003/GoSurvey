#include <GoSurvey/Terrain/gradingoptimize.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>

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
    double targetNetFt3) {
  GradingOptimizationResult result;
  result.targetNetFt3 = targetNetFt3;
  if (!std::isfinite(targetNetFt3)) {
    result.message = "The target net volume must be a finite number.";
    return result;
  }
  if (!IsValidTin(groundVertsXyz, groundIndices) || !IsValidTin(designVertsXyz, designIndices)) {
    result.message = "The ground and the grading group must both have a valid built triangulation.";
    return result;
  }

  std::vector<double> shifted = designVertsXyz;
  // Net minus target at `offset`, or false when that offset leaves no usable comparison.
  const auto evaluate = [&](double offset, SurfaceVolumeResult* volume, double* error) {
    if (!std::isfinite(offset)) return false;
    for (std::size_t i = 2; i < shifted.size(); i += 3) {
      shifted[i] = designVertsXyz[i] + offset;
      if (!std::isfinite(shifted[i])) return false;
    }
    ++result.evaluations;
    *volume = ComputeSurfaceVolume(groundVertsXyz, groundIndices, shifted, designIndices);
    if (!volume->overlapped || !std::isfinite(volume->netFt3)) return false;
    *error = volume->netFt3 - targetNetFt3;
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
  const auto withinTolerance = [](double error) { return std::abs(error) <= kGradingOptimizationToleranceFt3; };

  SurfaceVolumeResult volumeA;
  double errorA = 0.0;
  if (!evaluate(0.0, &volumeA, &errorA) || volumeA.commonAreaFt2 <= 0.0) {
    result.message = "The ground and the grading group have no common area.";
    return result;
  }
  if (withinTolerance(errorA)) return succeed(0.0, volumeA, errorA);

  // Net volume changes by the common area for each foot of offset, so start from that estimate and
  // double it until the target lies between the two ends.
  double a = 0.0;
  double b = -errorA / volumeA.commonAreaFt2;
  SurfaceVolumeResult volumeB;
  double errorB = 0.0;
  bool bracketed = false;
  bool lostOverlap = false;
  for (int step = 0; step < kMaxBracketSteps; ++step) {
    if (!evaluate(b, &volumeB, &errorB)) {
      lostOverlap = std::isfinite(b);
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
  if (!bracketed) {
    result.message = lostOverlap
                         ? "The ground and the grading group lost their common area during the search."
                         : "No finite elevation change reaches the target net volume.";
    return result;
  }

  // Illinois false position: keeps the bracket, converges in a step or two on a near-linear net.
  for (int step = 0; step < kMaxNarrowingSteps; ++step) {
    double c = b - errorB * (b - a) / (errorB - errorA);
    if (!std::isfinite(c) || c <= std::min(a, b) || c >= std::max(a, b)) c = 0.5 * (a + b);
    if (c == a || c == b) break;  // the bracket is as narrow as a double allows
    SurfaceVolumeResult volumeC;
    double errorC = 0.0;
    if (!evaluate(c, &volumeC, &errorC)) {
      result.message = "The ground and the grading group lost their common area during the search.";
      return result;
    }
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
  result.message = "The target net volume could not be reached within 0.01 yd3.";
  return result;
}

}  // namespace GoSurvey::Terrain

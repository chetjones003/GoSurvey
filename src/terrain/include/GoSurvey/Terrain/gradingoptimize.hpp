#pragma once

/// Grading optimization (issue #813): find one vertical offset for a design surface so its
/// cut/fill net against a ground surface reaches a target.
///
/// Pure and GUI-free. It uses `ComputeSurfaceVolume`, so the volume it reaches is exactly what
/// `VOLUMES <ground>, <design>` reports for the shifted surface.

#include <GoSurvey/Terrain/surfacevolume.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace GoSurvey::Terrain {

/// The target is met when the net volume is within this many cubic feet of it (0.01 yd3).
inline constexpr double kGradingOptimizationToleranceFt3 = 0.27;

struct GradingOptimizationResult {
  bool succeeded = false;
  std::string message;           ///< Why it failed, or how it succeeded. Plain English.
  double elevationOffset = 0.0;  ///< Add this to every design elevation. Drawing units (feet).
  double targetNetFt3 = 0.0;
  double targetErrorFt3 = 0.0;   ///< Reached net minus target.
  int evaluations = 0;           ///< Volume computations run, including the unshifted one.
  SurfaceVolumeResult volumes;   ///< Ground (base) against the shifted design (comparison).
};

/// Finds one offset that, added to every Z in \p designVertsXyz, makes the net volume
/// (`fill - cut`, ground as base, design as comparison) reach \p targetNetFt3. Positive net is fill.
///
/// Net volume rises with the offset at a rate equal to the common area, so the search starts from
/// that linear estimate, widens the bracket until it holds the target, then narrows it by false
/// position. Plan coordinates and triangles never change, and nothing is mutated; the caller
/// applies the offset.
///
/// Fails with a message, and offset 0, when the target is not finite, either TIN is malformed, the
/// surfaces have no common area, or the target cannot be bracketed.
[[nodiscard]] GradingOptimizationResult OptimizeGradingElevationOffset(
    const std::vector<double>& groundVertsXyz, const std::vector<std::uint32_t>& groundIndices,
    const std::vector<double>& designVertsXyz, const std::vector<std::uint32_t>& designIndices,
    double targetNetFt3);

}  // namespace GoSurvey::Terrain

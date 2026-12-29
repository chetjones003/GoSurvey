#pragma once

/// REQ-136: a TIN volume surface — comparison elevation minus base elevation at shared plan
/// positions, triangulated as an ordinary TIN. Pure and GL-free (ADR-028 (c), ADR-039 (a)).

#include <GoSurvey/Terrain/tinbuild.hpp>

#include <cstdint>
#include <vector>

/// Builds a difference TIN from two triangulations in the **same local storage frame**.
///
/// Its corners are both surfaces' corners plus every place their edges cross, as Civil 3D's TIN volume surface has, so
/// it is exact everywhere: Z is `zComparison - zBase` (positive is fill). XY gains \p originX / \p originY.
///
/// `TooFewPoints` when the surfaces have no common ground: never a crash, never a silent zero TIN.
[[nodiscard]] TinBuildResult BuildTinVolumeSurface(const std::vector<double>& baseVertsXyz,
                                                   const std::vector<std::uint32_t>& baseIndices,
                                                   const std::vector<double>& comparisonVertsXyz,
                                                   const std::vector<std::uint32_t>& comparisonIndices,
                                                   double originX, double originY);

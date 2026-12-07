#pragma once

/// Grading optimization (issue #813): find one vertical offset for a design surface so its
/// cut/fill net against a ground surface reaches a target.
///
/// Pure and GUI-free. It uses `ComputeSurfaceVolume`, so the volume it reaches is exactly what
/// `VOLUMES <ground>, <design>` reports for the shifted surface.

#include <GoSurvey/Terrain/surfacevolume.hpp>

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace GoSurvey::Terrain {

/// The default tolerance: the target is met when the net volume is within this many cubic feet of it (0.01 yd3).
/// Callers may pass their own.
inline constexpr double kGradingOptimizationToleranceFt3 = 0.27;

/// Which part of the search produced a step.
enum class GradingOptimizationPhase : std::uint8_t {
  Start,     ///< the design where it is now (offset 0)
  Estimate,  ///< the linear estimate: net changes by the common area per foot
  Bracket,   ///< widening until the target lies between two offsets
  Narrow,    ///< false position inside the bracket
};

/// One volume computation the solver made, in the order it made them.
struct GradingOptimizationStep {
  int index = 0;  ///< 0 for the start
  GradingOptimizationPhase phase = GradingOptimizationPhase::Start;
  double elevationOffset = 0.0;
  double errorFt3 = 0.0;  ///< net minus target
  SurfaceVolumeResult volumes;
  double bracketLow = 0.0, bracketHigh = 0.0;  ///< the offsets known to hold the target; equal until found
};

struct GradingOptimizationResult {
  bool succeeded = false;
  bool cancelled = false;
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
///
/// \p cancel, when set, is checked before each volume computation; a cancelled run fails with
/// `cancelled` true. \p onStep, when given, is called after each successful computation on the
/// calling thread, so a worker can report progress.
[[nodiscard]] GradingOptimizationResult OptimizeGradingElevationOffset(
    const std::vector<double>& groundVertsXyz, const std::vector<std::uint32_t>& groundIndices,
    const std::vector<double>& designVertsXyz, const std::vector<std::uint32_t>& designIndices,
    double targetNetFt3, double toleranceFt3 = kGradingOptimizationToleranceFt3,
    const std::atomic<bool>* cancel = nullptr, const std::function<void(const GradingOptimizationStep&)>& onStep = {});

/// The volumes with the design moved by `offset`, or false when that offset gives no usable design.
using GradingVolumeAtOffset = std::function<bool(double offset, SurfaceVolumeResult* volumes)>;

/// The same search over any design that moves with one offset, measured by \p volumeAt. ADR-0017's re-daylight
/// uses it: a trial re-runs side slopes, so net volume is no longer exactly linear in the offset, and the search takes
/// real bracketing and narrowing steps. A false from \p volumeAt ends the search with a failure.
[[nodiscard]] GradingOptimizationResult OptimizeGradingOffset(
    const GradingVolumeAtOffset& volumeAt, double targetNetFt3,
    double toleranceFt3 = kGradingOptimizationToleranceFt3, const std::atomic<bool>* cancel = nullptr,
    const std::function<void(const GradingOptimizationStep&)>& onStep = {});

/// Both surfaces sampled for display: a raster over the design's plan extent (with a margin) and a section
/// across it. A step's cut or fill depth anywhere is `designZ + offset - groundZ`, so one picture serves
/// every step of a run.
struct GradingOptimizationPicture {
  double x0 = 0.0, y0 = 0.0, x1 = 0.0, y1 = 0.0;  ///< raster extent, drawing-local plan coordinates
  int cols = 0, rows = 0;
  std::vector<float> groundZ, designZ;  ///< row-major, row 0 at y0; NaN where the surface does not cover the cell
  double sectionY = 0.0;                ///< the section runs along y = sectionY from x0 to x1
  std::vector<double> sectionX, sectionGroundZ, sectionDesignZ;  ///< NaN where uncovered
};

/// Samples both surfaces at the centres of at most \p maxCells raster cells and \p sectionSamples points.
/// Returns an empty picture (`cols == 0`) for a malformed TIN, or when \p cancel is set before it finishes.
[[nodiscard]] GradingOptimizationPicture PictureGradingOptimization(
    const std::vector<double>& groundVertsXyz, const std::vector<std::uint32_t>& groundIndices,
    const std::vector<double>& designVertsXyz, const std::vector<std::uint32_t>& designIndices, int maxCells,
    int sectionSamples, const std::atomic<bool>* cancel = nullptr);

/// \p base with its design resampled from another design TIN on the same raster and section, so the two compare cell
/// by cell. The ground is kept. Returns an empty picture (`cols == 0`) for a malformed TIN or on cancel.
[[nodiscard]] GradingOptimizationPicture RepictureGradingDesign(const GradingOptimizationPicture& base,
                                                                const std::vector<double>& designVertsXyz,
                                                                const std::vector<std::uint32_t>& designIndices,
                                                                const std::atomic<bool>* cancel = nullptr);

/// The raster size both the window and GRADINGOPTIMIZE use, so their ponding reports agree.
inline constexpr int kGradingOptimizationPictureCells = 160000;
inline constexpr int kGradingOptimizationSectionSamples = 480;

/// By default, water shallower than this (0.05 ft, about 5/8 inch) is a puddle, not ponding. Callers may pass their own.
inline constexpr double kPondingMinDepthFt = 0.05;

/// One low area that holds water.
struct GradingPond {
  int cells = 0;
  double areaFt2 = 0.0;
  double volumeFt3 = 0.0;
  double maxDepthFt = 0.0;
  double waterElevation = 0.0;          ///< where the water stands before it spills
  double centroidX = 0.0, centroidY = 0.0;  ///< plan, drawing-local
};

struct GradingPonding {
  std::vector<float> waterDepth;  ///< per picture cell, feet; 0 where dry or where the pond does not touch the design
  std::vector<GradingPond> ponds;  ///< deepest first
};

/// Where water would stand on the design moved by \p elevationOffset, with the ground around it.
///
/// The surface is the moved design where it exists and the ground elsewhere. Water leaves at the edge of the picture
/// and wherever neither surface exists; every other low area fills to its spill level (priority flood). Only low areas
/// at least \p minDepthFt deep that touch the design are reported; hollows in the ground away from it are not.
[[nodiscard]] GradingPonding FindGradingPonding(const GradingOptimizationPicture& picture, double elevationOffset,
                                                double minDepthFt = kPondingMinDepthFt);

}  // namespace GoSurvey::Terrain

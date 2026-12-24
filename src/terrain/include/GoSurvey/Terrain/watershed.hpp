#pragma once

/// Watershed / water-drop / catchment on a TIN (REQ-132…134 / ADR-039 (j)).
///
/// Pure — triangulation arrays only — so Catch2 links it without GL, beside tinbuild / surfacestats.
/// Display geometry is derived here as GL_LINES buffers; it is never stored in `internal document payload`.

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

enum class DrainKind : std::uint8_t { Boundary, Depression, Flat };

struct WatershedBasin {
  int id = 0;
  DrainKind drain = DrainKind::Boundary;
  double area2d = 0.0;
  double drainX = 0.0, drainY = 0.0, drainZ = 0.0;
};

struct WatershedResult {
  bool ok = false;  ///< False for a null / empty TIN; \ref error names the refusal.
  std::string error;
  std::vector<WatershedBasin> basins;
  std::vector<double> outlines;  ///< Lines between basins, and the border: x, y, z of both ends of each.
};

struct WaterDropResult {
  bool ok = false;
  bool outside = false;
  DrainKind terminal = DrainKind::Boundary;
  std::vector<double> pathXyz;  ///< Interleaved x,y,z along the fall line.
};

struct CatchmentResult {
  bool ok = false;
  bool outside = false;
  double area2d = 0.0;
  double minZ = 0.0, maxZ = 0.0, meanZ = 0.0;
  bool inDitch = false;  ///< The outlet is in a ditch. Otherwise it is a low spot, level ground or the border.
  double outletX = 0.0, outletY = 0.0, outletZ = 0.0;
  std::vector<std::vector<double>> rings;  ///< The catchment's outline: closed rings of x, y, z.
};

/// A marked outlet in drawing-local plan coordinates. Coincident ends identify a point.
struct GradingRunoffOutlet {
  double x1 = 0.0, y1 = 0.0, x2 = 0.0, y2 = 0.0;
};

struct GradingRunoffResult {
  bool outside = false;
  std::optional<std::size_t> outlet;
};

/// Filters outlets by their index and the runoff's starting coordinates.
using GradingRunoffFilter = std::function<bool(double, double, std::size_t)>;

/// Follow steepest descent over a member TIN. A marked outlet must pass \p accepts, when supplied.
[[nodiscard]] GradingRunoffResult TraceGradingRunoff(
    const std::vector<double>& vertsXyz, const std::vector<std::uint32_t>& indices,
    double x, double y, const std::vector<GradingRunoffOutlet>& outlets,
    const GradingRunoffFilter& accepts = {});

/// \ref TraceGradingRunoff from each of \p xy's plan points (x,y pairs), indexing the TIN once for all of them.
[[nodiscard]] std::vector<GradingRunoffResult> TraceGradingRunoffPoints(
    const std::vector<double>& vertsXyz, const std::vector<std::uint32_t>& indices,
    const std::vector<double>& xy, const std::vector<GradingRunoffOutlet>& outlets,
    const GradingRunoffFilter& accepts = {});

struct GradingRunoffAreas {
  std::vector<double> outletFt2;  ///< parallel to the marked outlets
  double blockedFt2 = 0.0;
};

/// Estimate drainage areas using four equal-area runoff traces per TIN triangle.
[[nodiscard]] GradingRunoffAreas EstimateGradingRunoffAreas(
    const std::vector<double>& vertsXyz, const std::vector<std::uint32_t>& indices,
    const std::vector<GradingRunoffOutlet>& outlets,
    const GradingRunoffFilter& accepts = {});

/// The surface divided by where its water ends up, cut along the lines where it parts rather than triangle by triangle
/// (issue #1908): a run of border it leaves over, a border corner a ditch leaves at, a low spot, or level ground. Empty
/// indices → \c ok false, error "null TIN".
[[nodiscard]] WatershedResult ComputeWatershed(const std::vector<double>& vertsXyz,
                                               const std::vector<std::uint32_t>& indices);

/// The path of water put down at plan (\p x, \p y): down each face, and along a ditch once it meets one, until it reaches a
/// REQ-132 drain. Outside → \c outside true, empty path.
[[nodiscard]] WaterDropResult ComputeWaterDrop(const std::vector<double>& vertsXyz,
                                               const std::vector<std::uint32_t>& indices, double x, double y);

/// The ground whose water passes the outlet. The outlet is (\p x, \p y) if that is in a ditch; otherwise it is where water
/// from there first joins a ditch, or else everything that ends where it does. On a ridge, both sides.
[[nodiscard]] CatchmentResult ComputeCatchment(const std::vector<double>& vertsXyz,
                                               const std::vector<std::uint32_t>& indices, double x, double y);

/// Path as `GL_LINES` segments (skip if fewer than two vertices).
void AppendPathAsLines(const std::vector<double>& pathXyz, std::vector<double>* out);

/// Simple downhill chevrons along \p pathXyz (`GL_LINES`, two segments per arrow).
void AppendPathFlowArrows(const std::vector<double>& pathXyz, std::vector<double>* out);

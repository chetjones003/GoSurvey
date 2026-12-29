#pragma once

/// REQ-073: surface-to-surface cut/fill/net volume, and the spatial index it is built on
/// (TASK-095, D-2026-08-23-k).
///
/// Pure and GL/GUI-free — only `tinbuild.hpp` — so `GoSurveyTests` and `gosurvey_headless` link it
/// with no window and no GPU, beside `contourgen`/`tinbuild`/`surfaceanalysis` and for the same
/// reason (ADR-028 (c)).
///
/// **The volume is exact** (issue #1908): each triangle of one surface is cut against the triangles of the other it
/// overlaps. Over one such piece both surfaces are flat planes, so the volume between them is the prism formula an
/// engineer uses by hand: plan area times the average height difference.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <GoSurvey/Geometry/TriangleGridIndex.hpp>
#include <utility>
#include <vector>

/// A per-TIN spatial index: triangles bucketed by their 2D (plan) bounding box into a uniform grid,
/// so a point query tests only the triangles whose box could plausibly contain it. Built fresh for
/// one volume computation — unlike the display-geometry cache, it is not kept across frames, because
/// it exists only for the lifetime of one (usually off-UI-thread) recompute.
using TinSpatialIndex = geometry::TriangleGridIndex;

/// Builds a spatial index over \p vertsXyz / \p indices, cell-sized so each cell holds a handful of
/// triangles on average (a fixed triangles-per-cell target, not a fixed cell count — the index scales
/// with the surface it is built for). An empty or too-small triangulation yields an empty index
/// (`empty()` true), never a crash.
[[nodiscard]] TinSpatialIndex BuildTinSpatialIndex(const std::vector<double>& vertsXyz,
                                                   const std::vector<std::uint32_t>& indices);

/// Elevation at (\p x, \p y), narrowing the candidate triangles through \p index instead of scanning
/// every triangle — the same containment/plane-eval rule `TinElevationAt` uses
/// (`TinTriangleElevationAt`, `tinbuild.hpp`), so an indexed and a full-scan query can never disagree
/// about what "inside" or "the elevation there" means.
///
/// \param outZ receives the elevation; untouched when no triangle in the point's cell covers it.
/// \param outTri when non-null, receives the covering triangle ordinal (`indices[ord*3]`).
/// \returns true when a triangle covers the point.
[[nodiscard]] bool TinElevationAtIndexed(const std::vector<double>& vertsXyz,
                                         const std::vector<std::uint32_t>& indices,
                                         const TinSpatialIndex& index, double x, double y, double* outZ,
                                         size_t* outTri = nullptr);

/// The result of a REQ-073 volume comparison between a **Base** and a **Comparison** surface
/// (ASSUMPTION-3, TASK-095: Civil 3D's own terms).
struct SurfaceVolumeResult {
  double cutFt3 = 0.0;   ///< Base above Comparison — material that would be REMOVED reaching it.
  double fillFt3 = 0.0;  ///< Comparison above Base — material that would be ADDED reaching it.
  double netFt3 = 0.0;   ///< `fillFt3 - cutFt3`. Positive: net material must be brought in.
  double commonAreaFt2 = 0.0;
  double cutAreaFt2 = 0.0;   ///< Plan area where Base sits above Comparison (REQ-146).
  double fillAreaFt2 = 0.0;  ///< Plan area where Comparison sits above Base (REQ-146).
  /// False when the two surfaces have no common footprint at all;
  /// every other field is 0, rather than a number derived from no common area (REQ-073).
  bool overlapped = false;
};

/// A corner of one overlap piece: plan position and each surface's elevation there.
struct SurfaceOverlapPoint {
  double x = 0.0, y = 0.0, zBase = 0.0, zComparison = 0.0;
};

/// Calls \p visit with each convex, counter-clockwise piece of plan where one Base triangle lies over one Comparison
/// triangle (and inside \p clipRingXy when it has 3 or more corners). Both surfaces are planes over a piece.
void ForEachSurfaceOverlap(const std::vector<double>& baseVertsXyz, const std::vector<std::uint32_t>& baseIndices,
                           const std::vector<double>& compVertsXyz, const std::vector<std::uint32_t>& compIndices,
                           const std::vector<std::pair<double, double>>* clipRingXy,
                           const std::function<void(const std::vector<SurfaceOverlapPoint>&)>& visit);

/// Computes \ref SurfaceVolumeResult for a Base/Comparison pair by the prism formula over every piece of
/// \ref ForEachSurfaceOverlap. A piece where the surfaces cross is split on the ΔZ = 0 line, so cut and fill are
/// accumulated separately (REQ-147). Ground covered by only one surface, or neither, counts toward nothing.
///
/// \param outCutTrianglesXyz  when non-null, APPENDED to (not cleared first — the caller's choice,
///        matching `AppendTriangleEdges`'s convention) with triangles (nine floats each,
///        `GL_TRIANGLES` layout, `x0,y0,z0,x1,y1,z1,x2,y2,z2`) covering the ground where Base sits above
///        Comparison — REQ-073's cut/fill MAP, drawn at the Base surface's own elevation so it reads
///        as draped on the existing ground. Nothing is written, and no extra work done, when null —
///        a caller that does not want the map pays nothing for it.
/// \param outFillTrianglesXyz same, for ground where Comparison sits above Base.
///
/// Both outputs, when requested, contain geometry ONLY for ground covered by BOTH surfaces — "the
/// cut/fill map... shows nothing outside the common area" (REQ-073) is then a property of what is
/// generated, not of what the renderer remembers to clip.
/// \param clipRingXy  when non-null and at least 3 vertices, ground outside this closed
///        plan ring contributes neither volume nor common area (REQ-131). Coordinates
///        must match \p baseVertsXyz / \p compVertsXyz (TIN local XY). Null or a short ring is "no clip"
///        — the full overlap.
[[nodiscard]] SurfaceVolumeResult ComputeSurfaceVolume(const std::vector<double>& baseVertsXyz,
                                                       const std::vector<std::uint32_t>& baseIndices,
                                                       const std::vector<double>& compVertsXyz,
                                                       const std::vector<std::uint32_t>& compIndices,
                                                       std::vector<float>* outCutTrianglesXyz = nullptr,
                                                       std::vector<float>* outFillTrianglesXyz = nullptr,
                                                       const std::vector<std::pair<double, double>>* clipRingXy = nullptr);

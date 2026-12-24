#pragma once

/// Delaunay triangulation for TIN surfaces (REQ-068 / ADR-028 (c)).
///
/// Pure and dependency-free — only `<cstdint>`, `<string>`, `<vector>` — so `GoSurveyTests` links it
/// without a GL context or the GUI stack, which is the standing lesson of TASK-035 §11 and the same
/// reason `curveintersect`, `gltfimport` and `benchscene` live here.
///
/// **Predicates and storage are both `double`** (ADR-028 (d), ADR-054). Orientation and in-circle
/// are the classic float-instability case: a sign flip does not produce a slightly wrong triangle,
/// it produces a wrong *topology* — a visibly bad face, or an edge-flip loop that never terminates.
/// REQ-101's ±0.01 ft leaves no margin to absorb that, so coordinates are widened at the predicate
/// rather than in the store (architecture §11.8 is unchanged).
///
/// Constrained edges (breaklines, boundary rings — REQ-069) are enforced by flip-based insertion
/// (Anglada/Sloan): after the unconstrained Delaunay triangulation is built, each constraint edge not
/// already present is exposed by repeatedly flipping the triangle-edge it crosses whenever the local
/// quad is convex, deferring the rest until a later pass makes them so. This is the standard method —
/// it needs no segment-intersection retriangulation and it composes with the existing incremental
/// Bowyer–Watson build rather than replacing it.

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

/// A point going into the triangulation. X/Y decide the topology; Z is carried through untouched.
struct TinInputPoint {
  double x = 0.0;
  double y = 0.0;
  double z = 0.0;
};

/// Why a build produced no surface. Every one of these is reported, never absorbed (REQ-201).
enum class TinBuildStatus : std::uint8_t {
  Ok = 0,
  TooFewPoints,   ///< Fewer than 3 distinct plan positions.
  AllCollinear,   ///< 3+ distinct points, but no three of them form a triangle.
};

struct TinBuildResult {
  TinBuildStatus status = TinBuildStatus::TooFewPoints;

  /// Interleaved x,y,z (architecture §11.8), one triplet per surviving vertex. De-duplicated: see
  /// \ref duplicatesDropped. `double` (Phase G, issue #453, ADR-054): TIN/surface vertex storage is
  /// authoritative geometry, so it holds REQ-101's ±0.002 ft the same as every other store; the
  /// `float` narrowing moves to the GPU-upload boundary (ADR-054 (b)).
  std::vector<double> vertsXyz;
  /// Triangle list, 3 indices per triangle into \ref vertsXyz. Every triangle is counter-clockwise.
  std::vector<std::uint32_t> indices;

  /// Points discarded because another point already occupied that plan position within
  /// \ref kTinPlanEpsilon. The FIRST occurrence wins. Reported so a user can see that two shots
  /// disagreed rather than wondering why a spike vanished (REQ-201).
  int duplicatesDropped = 0;

  /// Human-readable explanation, always set when status != Ok, and set when duplicates were
  /// dropped. Empty otherwise.
  std::string message;

  /// Duplicates whose Z disagreed by more than \ref kTinPlanEpsilon at the same plan position — a
  /// subset of \ref duplicatesDropped, called out because it means two shots of the same ground
  /// disagree, not that the same shot was entered twice (REQ-069, REQ-201).
  int conflictingDuplicates = 0;

  /// Constraint edges (breaklines/boundary rings) whose exposure did not converge within the flip
  /// budget — reported, not silently left crossed (REQ-069, REQ-201).
  int constraintsUnresolved = 0;

  [[nodiscard]] bool ok() const { return status == TinBuildStatus::Ok; }
  [[nodiscard]] int vertexCount() const { return static_cast<int>(vertsXyz.size() / 3); }
  [[nodiscard]] int triangleCount() const { return static_cast<int>(indices.size() / 3); }
};

/// One edge of a breakline or boundary ring, in the caller's own coordinates — REQ-069. Endpoints are
/// **not** required to already be in \p points passed to \ref BuildTin: a constraint's own vertices
/// are inserted into the triangulation as ordinary points (deduplicated exactly like any other),
/// carrying their own elevation. A boundary ring of N vertices is N \c TinConstraint edges, one per
/// side, closing back to the first vertex.
struct TinConstraint {
  double ax = 0.0, ay = 0.0;
  double az = 0.0;
  double bx = 0.0, by = 0.0;
  double bz = 0.0;
};

/// Two constraint segments that cross in plan but disagree on elevation at the crossing point, by
/// more than \ref kTinPlanEpsilon — reported rather than silently triangulated one way or the other
/// (REQ-069's named diagnostic for this case, REQ-201).
struct TinCrossingIssue {
  size_t constraintIndexA = 0;
  size_t constraintIndexB = 0;
  double x = 0.0, y = 0.0;
  double zFromA = 0.0, zFromB = 0.0;
};

/// Finds every pair of \p constraints that cross in plan with a Z disagreement at the crossing point.
/// Pure geometry over the input segments — independent of whether they were ever built into a
/// triangulation, so it can run before \ref BuildTin is even called and be reported up front.
[[nodiscard]] std::vector<TinCrossingIssue> TinFindCrossingConflicts(const std::vector<TinConstraint>& constraints);

/// Plan-distance below which two points are the same site — a field-shot de-dup threshold, not the
/// REQ-101 coordinate-storage guarantee (issue #394/#444/#453, D-2026-09-08-i): even though TIN
/// vertex storage now holds `double` (Phase G, ADR-054), this constant decides whether two SHOTS are
/// the same ground position, a surveying/data-quality judgment independent of what the store can
/// represent. Left at 0.01 ft — tightening it would start treating distinct nearby shots as
/// duplicates, which is not what Phase G's storage widening was for.
inline constexpr double kTinPlanEpsilon = 0.01;

/// Triangulate \p points in plan (X/Y), carrying Z through to the output vertices, honouring every
/// edge in \p constraints (REQ-069): no output triangle edge crosses one. Constraint vertices are
/// folded into the point set (see \ref TinConstraint); \p constraints defaults to empty, which is
/// exactly REQ-068's unconstrained build — existing callers are unaffected.
///
/// Returns a result whose `status` is `Ok` only when there is a surface; on any other status the
/// vertex and index arrays are **empty** — there is no partial surface (REQ-001: reject, never
/// absorb).
[[nodiscard]] TinBuildResult BuildTin(const std::vector<TinInputPoint>& points,
                                      const std::vector<TinConstraint>& constraints = {});

/// How a boundary ring (REQ-069) affects the surface it is applied to.
enum class TinBoundaryKind : std::uint8_t {
  Outer,  ///< Clips the surface to inside this ring.
  Hide,   ///< Removes surface inside this ring, leaving a void.
  Show,   ///< Restores surface inside this ring — meaningful inside a Hide.
  Clip,   ///< REQ-128: same triangle cull as Outer, plus input-point filter before BuildTin.
  Mask,   ///< REQ-139: same triangle cull as Hide (hide from calculations and display).
};

/// A boundary ring: an ordered, implicitly-closed polygon in plan (X/Y). Vertex order does not need
/// to be a particular winding — containment is tested by ray casting, which is winding-independent.
struct TinBoundaryLoop {
  TinBoundaryKind kind = TinBoundaryKind::Outer;
  std::vector<std::pair<double, double>> ring;
};

/// Culls triangles from an already-built (\p vertsXyz, \p indices) by a sequence of boundary rings,
/// applied in \p loops order (REQ-069: "boundaries apply in definition order"). A triangle's
/// inclusion is decided by its **centroid**: exact when the ring's edges were also passed to
/// \ref BuildTin as constraints (no triangle straddles a constrained boundary edge), an approximation
/// otherwise. No \c Outer loop present means "no clip" (every triangle starts included); \c Hide
/// removes centroids inside its ring; \c Show restores centroids inside its ring, which only has a
/// visible effect where an earlier \c Hide removed them.
///
/// \p indices is filtered in place; \p vertsXyz is left untouched (culled vertices simply go
/// unreferenced, exactly as convex-hull exclusion already works in \ref BuildTin).
void TinCullByBoundaries(std::vector<std::uint32_t>& indices, const std::vector<double>& vertsXyz,
                         const std::vector<TinBoundaryLoop>& loops);

/// The parts of a closed plan \p ring that lie on \p tin, as edges at the surface's own elevation: one per triangle
/// crossed, so building with them trims the surface along the ring without changing its shape.
[[nodiscard]] std::vector<TinConstraint> TinRingOnSurface(const TinBuildResult& tin,
                                                          const std::vector<std::pair<double, double>>& ring);
/// The same ring at elevation 0, for a surface that has nothing but its boundary.
[[nodiscard]] std::vector<TinConstraint> TinRingAtDatum(const std::vector<std::pair<double, double>>& ring);

/// Plan containment by ray casting (winding-independent). Empty ring is outside.
[[nodiscard]] bool TinPointInPolygon(double px, double py, const std::vector<std::pair<double, double>>& ring);

/// Interpolated surface elevation at plan position (\p x, \p y) — REQ-074's spot elevation.
///
/// Finds the triangle covering the point and evaluates that triangle's plane there. Takes the raw
/// arrays rather than a `CadTin` so it stays GUI-free and testable without a GL context, like
/// everything else in this header; callers pass `tin->vertsXyz` and `tin->indices`.
///
/// **Containment is decided per triangle, never against the hull.** A convex-hull test would call a
/// point in a concave notch "inside" and then hand back an extrapolated elevation for ground that
/// was never surveyed — which REQ-074 forbids in as many words ("it never extrapolates"). Deciding
/// per triangle makes concavities, and later REQ-069's boundary voids, outside by construction:
/// there is simply no triangle there.
///
/// The arithmetic is done in `double`, matching the `double` vertex storage (Phase G, ADR-054): at
/// state-plane magnitudes a barycentric solve in `float` loses far more than REQ-101's ±0.002 ft to
/// cancellation — the same failure BUG-001 hit in picking and ADR-028 (d) recorded for the
/// triangulation predicates.
///
/// A point exactly on an edge or vertex is inside: shared edges must not have a gap between the two
/// triangles that meet there, and either triangle's plane gives the same elevation on the edge they
/// share.
///
/// \param outZ receives the elevation; untouched when the point is not on the surface.
/// \returns true when a triangle covers the point.
[[nodiscard]] bool TinElevationAt(const std::vector<double>& vertsXyz, const std::vector<std::uint32_t>& indices,
                                  double x, double y, double* outZ);

/// One triangle's containment/plane-eval test — the inner loop \ref TinElevationAt runs once per
/// triangle in a full scan. Exposed so a caller with its OWN way of narrowing which triangles are
/// worth testing (REQ-073's per-TIN spatial index, `util/surfacevolume.hpp`) reuses exactly this
/// rule rather than a second copy of it.
///
/// \returns true and writes \p outZ when (\p x, \p y) is inside triangle (\p ia, \p ib, \p ic);
///          false, \p outZ untouched, for outside, a degenerate triangle, or an out-of-range index.
[[nodiscard]] bool TinTriangleElevationAt(const std::vector<double>& vertsXyz, std::uint32_t ia,
                                          std::uint32_t ib, std::uint32_t ic, double x, double y,
                                          double* outZ);

/// The triangulation's **border**: every edge belonging to exactly one triangle (REQ-068, REQ-070's
/// "surface border" style component).
///
/// An interior edge is shared by two triangles; a border edge is not. That single rule gives the
/// outer boundary and the rim of every hole a REQ-069 hide-boundary left behind, in one pass and with
/// no special case for either — which is why the border is computed rather than tracked as the
/// triangulation is culled.
///
/// **Not the convex hull.** A concave outline, and the void inside a hide boundary, are exactly the
/// shapes a hull test gets wrong; the same distinction \ref TinElevationAt documents for containment.
///
/// \param out receives flat x,y,z pairs — six floats per border edge, the layout the line renderer
///            and the highlight buffer both already consume. Cleared first.
void TinBorderEdges(const std::vector<double>& vertsXyz, const std::vector<std::uint32_t>& indices,
                    std::vector<float>* out);

/// Flip the interior edge nearest (\p x, \p y) in plan. Writes a new index array when successful.
/// False when the pick is not on an interior edge (REQ-139).
[[nodiscard]] bool TinSwapInteriorEdgeNear(const std::vector<double>& vertsXyz, std::vector<std::uint32_t>& indices,
                                           double x, double y);

/// Remove the two triangles that share the interior edge nearest (\p x, \p y) in plan (REQ-150).
/// False when the pick is not on an interior edge.
[[nodiscard]] bool TinDeleteInteriorEdgeNear(std::vector<std::uint32_t>& indices, const std::vector<double>& vertsXyz,
                                             double x, double y);

// --- Predicates, exposed for testing -----------------------------------------------------------
// These are the two functions the whole triangulation rests on, and a sign error in either is
// invisible on most inputs. They are public so they can be pinned directly rather than only through
// the triangles they happen to produce.

/// > 0 if c is left of a→b (counter-clockwise), < 0 if right, 0 if collinear.
[[nodiscard]] double TinOrient2D(double ax, double ay, double bx, double by, double cx, double cy);

/// > 0 if d is strictly inside the circumcircle of the counter-clockwise triangle a,b,c.
[[nodiscard]] double TinInCircle(double ax, double ay, double bx, double by, double cx, double cy,
                                 double dx, double dy);

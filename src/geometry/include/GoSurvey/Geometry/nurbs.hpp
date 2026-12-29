#pragma once

#include <GoSurvey/Math/ray3d.hpp>

#include <cstdint>
#include <vector>

/// Rational tensor-product B-spline (NURBS) patch — the kernel's freeform surface (REQ-315 / ADR-048,
/// GitHub issue #147, Phase 4 of #120).
///
/// This is the **minimal subset** ADR-048 (b) allows: degree at most 3 per direction, an untrimmed
/// rectangular patch, rational weights carried so a lofted or swept circular-arc profile edge is
/// exact. Trimmed patches, higher degree, and surface–surface intersection against a patch are out
/// of scope and are not built here.
///
/// Pure and dependency-free — only `ray3d` for `Vec3` — the same ADR-002 layering that governs the
/// rest of `util/`. Everything is `double`; a caller narrows to `float` local storage above this
/// layer once the document origin is known (REQ-101). `brep` builds a \ref Patch for a
/// `SurfaceKind::Nurbs` face and integrates it numerically; this module owns only the maths of the
/// patch itself — evaluation, derivatives, the surface normal, validation, and the two builders loft
/// needs.
namespace nurbs {

using ray3d::Vec3;

/// The most smoothness a loft or a sweep between line-and-arc profiles ever needs (ADR-048 (b)).
inline constexpr int kMaxDegree = 3;

/// A rational B-spline surface patch.
///
/// Control points and their weights are a `nu * nv` grid stored **row-major**: control point
/// `(i, j)` — `i` along U, `j` along V — is at `ctrl[j * nu + i]` with weight `wts[j * nu + i]`.
/// The knot vectors are clamped (the first `degU + 1` and last `degU + 1` U-knots are equal, and
/// likewise for V), so the patch passes through its four corner control points and the parameter
/// domain is `[knotsU[degU], knotsU[nu]] x [knotsV[degV], knotsV[nv]]`.
struct Patch {
  int degU = 1;
  int degV = 1;
  int nu = 0;  ///< Number of control points along U.
  int nv = 0;  ///< Number of control points along V.
  std::vector<double> knotsU;  ///< Size `nu + degU + 1`, non-decreasing.
  std::vector<double> knotsV;  ///< Size `nv + degV + 1`, non-decreasing.
  std::vector<Vec3> ctrl;      ///< Size `nu * nv`, row-major (see above).
  std::vector<double> wts;     ///< Size `nu * nv`, each `> 0`. Row-major, parallel to \ref ctrl.
};

/// Why a \ref Patch is not a usable surface. Nothing is repaired silently (REQ-201): a patch is
/// valid or it is refused with a reason a caller can surface to the user.
enum class PatchProblem : std::uint8_t {
  Ok = 0,
  DegreeOutOfRange,        ///< A degree below 1 or above \ref kMaxDegree.
  TooFewControlPoints,     ///< Fewer than `deg + 1` control points in a direction.
  ControlCountMismatch,    ///< `ctrl.size()` or `wts.size()` is not `nu * nv`.
  KnotVectorWrongLength,   ///< A knot vector whose length is not `n + deg + 1`.
  KnotsNotNondecreasing,   ///< A knot vector that steps backward.
  KnotVectorNotClamped,    ///< The end knots are not repeated `deg + 1` times.
  DegenerateKnotDomain,    ///< The first and last distinct knots are equal — no parameter span.
  NonFiniteControlPoint,   ///< A NaN or infinity in a control point.
  NonPositiveWeight,       ///< A weight that is zero, negative, or not finite.
};

/// A short, user-facing sentence for \p p. Never returns null.
[[nodiscard]] const char* PatchProblemText(PatchProblem p);

/// Full structural check of \p patch — degrees, control counts, knot-vector lengths, monotonic and
/// clamped knots, finite control points, positive weights.
[[nodiscard]] PatchProblem ValidatePatch(const Patch& patch);

/// Convenience predicate over \ref ValidatePatch.
[[nodiscard]] inline bool IsValidPatch(const Patch& patch) {
  return ValidatePatch(patch) == PatchProblem::Ok;
}

/// The parameter domain of a valid patch: `[uMin, uMax] x [vMin, vMax]`.
[[nodiscard]] double UMin(const Patch& patch);
[[nodiscard]] double UMax(const Patch& patch);
[[nodiscard]] double VMin(const Patch& patch);
[[nodiscard]] double VMax(const Patch& patch);

/// The point on \p patch at parameter `(u, v)`. `u` and `v` are clamped to the patch domain, so a
/// caller that walks a face's parametric span never falls off the end of a knot vector.
[[nodiscard]] Vec3 Evaluate(const Patch& patch, double u, double v);

/// A point on the patch together with its first partial derivatives and the unit surface normal.
struct SurfacePoint {
  Vec3 p;       ///< The surface point.
  Vec3 du;      ///< dS/du.
  Vec3 dv;      ///< dS/dv.
  Vec3 normal;  ///< Unit `du x dv`. Zero only where the patch is degenerate at `(u, v)` (a collapsed
                ///< edge — a pole), where a caller should fall back to a neighbouring sample.
};

/// \ref Evaluate plus the first derivatives and the normal, from one basis-function pass.
[[nodiscard]] SurfacePoint EvaluateWithDerivs(const Patch& patch, double u, double v);

/// \p patch with every control point moved by \p delta. Weights, knots and degrees are unchanged.
/// The first caller is `brep::Translate` (the document-origin rebase, REQ-101).
[[nodiscard]] Patch Translate(const Patch& patch, const Vec3& delta);

/// \p patch with every control point rotated about the line through \p axisPoint with unit direction
/// \p axisUnit, by \p angleRad (REQ-332). Weights, knots and degrees are unchanged.
///
/// **Only the control points move, and that is exact rather than an approximation.** A NURBS surface
/// is an affine combination of its control points whose basis functions sum to one at every
/// parameter, so applying a rigid motion to the control net applies exactly that motion to every
/// point of the surface. The weights are ratios and carry no length, so a rotation leaves them alone.
///
/// \p axisUnit is trusted to be a unit vector, the same contract \ref ray3d::RotateVectorAboutAxis
/// keeps. `brep::Rotate`, the only caller, checks it once for the whole solid rather than per patch.
[[nodiscard]] Patch Rotate(const Patch& patch, const Vec3& axisPoint, const Vec3& axisUnit,
                           double angleRad);

/// \p patch with every control point scaled about \p basePoint by \p factor (REQ-332). Weights,
/// knots and degrees are unchanged.
///
/// Uniform, and exact for the same affine-combination reason \ref Rotate is: scaling the control net
/// scales the surface it defines. The weights are ratios, so scaling them would change the surface's
/// SHAPE rather than its size. \p factor is trusted to be finite and positive — `brep::Scale` refuses
/// anything else before it reaches here.
[[nodiscard]] Patch Scale(const Patch& patch, const Vec3& basePoint, double factor);

/// \p patch reflected across the plane through \p planePoint with unit normal \p planeUnit, with
/// its **U direction reversed** (REQ-351).
///
/// The reflection alone is exact for \ref Rotate's affine-combination reason, but it flips the
/// patch's orientation: `R·Su x R·Sv = -R·(Su x Sv)`, so a normal that pointed out of the solid would
/// point in. Reversing U negates `Su` and puts it back. Control point `(i, j)` becomes
/// `(nu - 1 - i, j)` and a U knot `k` becomes `a + b - k` for the domain `[a, b]`, so the reversed
/// patch passes through the same points: `S'(a + b - u, v) = R·S(u, v)`. A caller holding a U span
/// on this patch maps it through the same `a + b - u`. \p planeUnit is trusted to be a unit vector.
[[nodiscard]] Patch Mirror(const Patch& patch, const Vec3& planePoint, const Vec3& planeUnit);

// ---------------------------------------------------------------------------------------------
// Builders — the two shapes a loft between line-and-arc profiles produces (ADR-048 (f)).
// A sweep (increment 2) will add path-frame builders here.
// ---------------------------------------------------------------------------------------------

/// A **ruled** patch spanning straight (degree 1) from polyline \p row0 to polyline \p row1 in V,
/// interpolating each polyline's points along U at degree 1. The two polylines must have the same
/// point count (>= 2). Every weight is 1 — a straight span carries no rational data.
///
/// This is the patch a loft raises over one pair of corresponding **straight** profile edges, and,
/// chained, over a pair of whole polygonal profiles. `row0[k]` maps to `(u_k, vMin)` and `row1[k]`
/// to `(u_k, vMax)` with `u_k` the chord-length parameter along `row0`.
[[nodiscard]] Patch RuledLinear(const std::vector<Vec3>& row0, const std::vector<Vec3>& row1);

/// The degree-2 rational control points and weights of a **circular arc** of \p sweepRad radians
/// (`0 < |sweepRad| <= 2*pi`) about \p axis (unit) through \p centre, starting at \p start. Written
/// into \p outPts and \p outWts (cleared first); the arc is split into `ceil(|sweep| / (pi/2))`
/// span segments so no segment exceeds a quarter turn, giving `2 * segments + 1` control points.
/// The interior weights are `cos(halfSegmentAngle)`; the rest are 1. Exact — an evaluated point is
/// on the circle to rounding.
void RationalArc(const Vec3& centre, const Vec3& start, const Vec3& axis, double sweepRad,
                 std::vector<Vec3>* outPts, std::vector<double>* outWts);

/// A **ribbon** patch spanning straight (degree 1) in V between two circular arcs that share a sweep
/// and an axis direction — arc 0 about \p centre0 from \p start0, arc 1 about \p centre1 from
/// \p start1 — both of \p sweepRad about \p axis. Degree 2 and rational in U. This is the patch a
/// loft raises over one pair of corresponding **arc** profile edges.
[[nodiscard]] Patch ArcRibbon(const Vec3& centre0, const Vec3& start0, const Vec3& centre1,
                              const Vec3& start1, const Vec3& axis, double sweepRad);

// ---------------------------------------------------------------------------------------------
// Sweep builders (REQ-315 increment 2 / ADR-048). A sweep places one profile-edge curve at each
// end of a path segment and skins the surface between them: ruled where the segment is straight,
// rational-revolved where the segment is a circular arc. `Curve` is that profile-edge curve — a
// rational B-spline curve, the U cross-section every sweep patch shares.
// ---------------------------------------------------------------------------------------------

/// A rational B-spline curve: `pts.size()` control points of degree \ref deg, a clamped
/// \ref knots vector of length `pts.size() + deg + 1`, and a positive weight per point.
struct Curve {
  int deg = 1;
  std::vector<double> knots;
  std::vector<Vec3> pts;
  std::vector<double> wts;
};

/// The straight segment from \p p0 to \p p1 as a degree-1 \ref Curve (two control points, weight 1).
[[nodiscard]] Curve LineCurve(const Vec3& p0, const Vec3& p1);

/// A circular arc of \p sweepRad radians about \p axis (unit) through \p centre, starting at
/// \p start, as a degree-2 rational \ref Curve — the same control points \ref RationalArc produces.
[[nodiscard]] Curve ArcCurve(const Vec3& centre, const Vec3& start, const Vec3& axis, double sweepRad);

/// A **ruled** patch spanning straight (degree 1) in V from \p a to \p b — two curves that must
/// share a degree, a knot vector and a control-point count. `a` is the `vMin` edge, `b` the `vMax`
/// edge; U carries `a`'s (and `b`'s) rational shape. This is the patch a sweep raises over one
/// profile edge along a **straight** path segment.
[[nodiscard]] Patch RuledCurveToCurve(const Curve& a, const Curve& b);

/// \p c carried along \p path without turning: `S(u, v) = c(u) + path(v) - path(0)`, exact for rational curves.
[[nodiscard]] Patch CarryCurve(const Curve& c, const Curve& path);

/// The patch swept when curve \p c is **revolved** \p sweepRad radians about the axis through
/// \p axisPoint in unit direction \p axisDir — U carries `c`'s shape, V is the exact degree-2
/// rational arc of the revolution. This is the patch a sweep raises over one profile edge along a
/// circular-**arc** path segment; with a straight profile edge it reproduces \ref ArcRibbon, and the
/// solid it helps build reproduces a revolve. Every control point of \p c must lie off the axis.
[[nodiscard]] Patch RevolveCurve(const Curve& c, const Vec3& axisPoint, const Vec3& axisDir,
                                 double sweepRad);

}  // namespace nurbs

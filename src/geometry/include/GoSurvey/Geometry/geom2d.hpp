#pragma once

#include <GoSurvey/Math/ray3d.hpp>

#include <cassert>
#include <cstddef>
#include <cmath>
#include <string>
#include <vector>

/// Axis-aligned box tests and segment intersection (world/plot units, no CAD session state).

bool SegIntersectsAABB(double x0, double y0, double x1, double y1, double mnX, double mxX, double mnY, double mxY);

bool CircleIntersectsAABB(double cx, double cy, double r, double mnX, double mxX, double mnY, double mxY);

bool CircleFullyInsideRect(double cx, double cy, double r, double mnX, double mxX, double mnY, double mxY);

bool PointInsideClosedRect(double x, double y, double mnX, double mxX, double mnY, double mxY);

/// The area a selection covers: a rectangle, or a lasso drawn freehand. "Contains" is what a window selection
/// asks of an object, "Touches" what a crossing one asks.
class SelectRegion {
 public:
  struct Pt {
    double x = 0.0, y = 0.0;
  };
  /// The rectangle with these opposite corners, in any order.
  [[nodiscard]] static SelectRegion Rect(double xa, double ya, double xb, double yb);
  /// The area inside \p outline and the outline itself, closed from its last point to its first. An outline that
  /// crosses itself covers every part it goes round. Points with no finite place are left out; fewer than three
  /// left cover nothing.
  [[nodiscard]] static SelectRegion Lasso(std::vector<Pt> outline);

  double mnX = 0.0, mxX = 0.0, mnY = 0.0, mxY = 0.0;  ///< bounds; exactly the area when it is a rectangle

  [[nodiscard]] bool ContainsPoint(double x, double y) const;
  [[nodiscard]] bool ContainsSegment(double x0, double y0, double x1, double y1) const;
  [[nodiscard]] bool TouchesSegment(double x0, double y0, double x1, double y1) const;
  [[nodiscard]] bool ContainsBox(double bx0, double by0, double bx1, double by1) const;
  [[nodiscard]] bool TouchesBox(double bx0, double by0, double bx1, double by1) const;
  [[nodiscard]] bool ContainsCircle(double cx, double cy, double r) const;
  /// The circle's line, not the disk inside it.
  [[nodiscard]] bool TouchesCircle(double cx, double cy, double r) const;
  /// A point of the area. When the area touches none of an object's edges, it is wholly inside the object
  /// exactly when this point is.
  [[nodiscard]] Pt AnyPoint() const;

 private:
  [[nodiscard]] int BandOf(double y) const;
  [[nodiscard]] bool CrossesOutline(double x0, double y0, double x1, double y1) const;
  [[nodiscard]] bool OutlineMeetsCircle(double cx, double cy, double r) const;
  std::vector<Pt> m_Outline;             ///< empty for a rectangle
  std::vector<std::vector<int>> m_Bands;  ///< outline edges by the horizontal band they pass through
};

/// World XY minus a view anchor, cast to float (keeps sub-unit detail near large state-plane values).
void WorldToViewRelativeFloat(double worldX, double worldY, double anchorX, double anchorY, float* relX,
                              float* relY);

/// Circle point in view-relative coords: (local center − anchor) + r·(cos, sin). Stable at high zoom.
void CirclePointViewRel(double localCx, double localCy, double anchorX, double anchorY, double r, double angleRad,
                        double* relX, double* relY);

/// Circle/arc chord count from on-screen size (~4 px per segment, clamped).
/// \param maxSegmentCap upper clamp on returned segment count (AutoCAD-style "Arc and circle smoothness" / VIEWRES).
[[nodiscard]] int CircleTessellationSegmentCount(double radiusWorld, double orthoHalfHeightWorld,
                                                 int framebufferHeightPx, int maxSegmentCap = 512);

/// Point on a circle in world space (double precision: center + radius * trig).
void CirclePointWorld(double cx, double cy, double r, double angleRad, double* outX, double* outY);

/// Circular arc that a DXF-style bulge (`tan(theta/4)`) turns a chord p0->p1 into (ADR-047).
/// `valid` is false for a straight segment (|bulge| ~ 0), a degenerate chord, or a zero sweep —
/// callers then treat p0->p1 as a line. Angles are radians; `sweep` is signed (CCW positive) and
/// its magnitude is the arc's included angle. All math is double precision.
struct BulgeArcSpan {
  bool valid = false;
  double cx = 0.0, cy = 0.0;  // arc centre
  double radius = 0.0;
  double startAngle = 0.0;  // atan2(p0 - centre)
  double sweep = 0.0;       // signed; endAngle = startAngle + sweep
};
[[nodiscard]] BulgeArcSpan BulgeArc(double x0, double y0, double x1, double y1, double bulge);

/// Chord count for sampling a planar circular bulge arc within 0.002 drawing units of sagitta.
/// Shared by rendering and picking/selection/export so visible curves match hit-testing.
[[nodiscard]] int PlanBulgeArcSegmentCount(const BulgeArcSpan& arc);

/// Samples XY bulge segments with Z interpolated by arc length. The input is packed XYZ,
/// and a closed output repeats the first point. Missing bulges describe straight segments.
void SamplePlanBulgeChain(const double* xyz, std::size_t vertexCount, bool closed,
                          const std::vector<double>* bulges, std::vector<ray3d::Vec3>& path);

/// Walks the chord p0→p1 as a line, or as \p segs equal arc steps when the bulge is a real arc.
/// \p addSeg is called as addSeg(xA, yA, xB, yB) for each sample chord (paper overlay and PDF plot).
template <class SegFn>
void ForEachBulgeChord(double x0, double y0, double x1, double y1, double bulge, int segs, SegFn&& addSeg) {
  assert(segs > 0);
  assert(std::isfinite(x0) && std::isfinite(y0) && std::isfinite(x1) && std::isfinite(y1));
  const BulgeArcSpan span = BulgeArc(x0, y0, x1, y1, bulge);
  if (!span.valid) {
    addSeg(x0, y0, x1, y1);
    return;
  }
  double px = x0;
  double py = y0;
  for (int i = 1; i <= segs; ++i) {
    const double ang = span.startAngle + span.sweep * static_cast<double>(i) / static_cast<double>(segs);
    const double qx = span.cx + span.radius * std::cos(ang);
    const double qy = span.cy + span.radius * std::sin(ang);
    addSeg(px, py, qx, qy);
    px = qx;
    py = qy;
  }
}

/// Arc length of the segment p0->p1 carrying `bulge`; the plain chord length when it is straight.
[[nodiscard]] double BulgeSegmentLength(double x0, double y0, double x1, double y1, double bulge);

/// The bulge of \p part (0 to 1) of an arc whose whole bulge is \p bulge.
[[nodiscard]] double BulgePart(double bulge, double part);

/// A point on the segment p0->p1 and how far along its length it lies (0 at p0, 1 at p1).
struct BulgePoint {
  double x = 0.0, y = 0.0, fraction = 0.0;
};
[[nodiscard]] BulgePoint PointOnBulgeSegment(double x0, double y0, double x1, double y1, double bulge, double fraction);
[[nodiscard]] BulgePoint ClosestPointOnBulgeSegment(double x0, double y0, double x1, double y1, double bulge, double px,
                                                    double py);

/// Exact plan area of a closed polyline with arcs, positive counter-clockwise. \p xyz is packed XYZ;
/// segments past \p bulgeCount are straight.
[[nodiscard]] double SignedPlanArea(const double* xyz, std::size_t vertexCount, const double* bulges,
                                    std::size_t bulgeCount);

/// The DXF bulge for an arc from (ax,ay) to (bx,by) that also passes through (px,py) — used when a
/// grip drags an arc segment's midpoint. 0 when the three points are collinear or degenerate.
[[nodiscard]] double ArcBulgeThrough(double ax, double ay, double px, double py, double bx, double by);

/// Exact squared distance from (px,py) to the circular arc `span` (centre, radius, start, sweep).
/// Analytic — no sampling — so a hover/pick aperture means the same thing on a curve as on a line.
[[nodiscard]] double PointArcDistanceSq(double px, double py, const BulgeArcSpan& span);

void AppendLineSeg3(std::vector<float>& out, double x0, double y0, double z, double x1, double y1);

/// Tessellated arc/ellipse as GL_LINES triplets in world coordinates (double math).
void AppendArcLineSegments(std::vector<float>& out, double cx, double cy, double r, double startRad, double sweepRad,
                           int segments, double z);
void AppendEllipseLineSegments(std::vector<float>& out, double cx, double cy, double majVx, double majVy, double ratio,
                               int segments, double z);

/// Expand an axis-aligned bbox (double); \p any set true on first point.
void ExpandExtents(double x, double y, double* mnX, double* mxX, double* mnY, double* mxY, bool* any);

/// REQ-444 REVCLOUD. The closed outline of scalloped arcs round the corner list \p xy (x,y pairs, at
/// least three). Each edge is cut into the fewest equal scallops whose ARC length is no more than
/// \p arcLength; the arcs bulge away from the enclosed area, or into it when \p reverse. \p outXy and
/// \p outBulge receive one entry per vertex of the closed polyline (the bulge of the segment that
/// LEAVES that vertex, REQ-316), so they drop straight into the polyline store.
/// False, with the reason in \p why, for fewer than three distinct corners, a non-positive or
/// non-finite arc length, a path that encloses no area, or an arc length so small the cloud would
/// need more than kRevisionCloudMaxScallops arcs.
inline constexpr int kRevisionCloudMaxScallops = 20000;
/// The bulge (`tan(theta/4)`) every scallop carries: about a 106 degree arc, the familiar cloud look.
inline constexpr double kRevisionCloudBulge = 0.5;
/// How much longer a scallop's ARC is than the chord it spans, for \ref kRevisionCloudBulge.
[[nodiscard]] double RevisionCloudArcPerChord();
[[nodiscard]] bool BuildRevisionCloud(const std::vector<double>& xy, double arcLength, bool reverse,
                                      std::vector<double>* outXy, std::vector<double>* outBulge,
                                      std::string* why);

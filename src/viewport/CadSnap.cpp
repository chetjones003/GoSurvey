#include "CadSnap.hpp"

#include "GoSurvey/Survey/SurveyPointRecords.hpp"
#include "GoSurvey/Survey/AlignmentModel.hpp"
#include <GoSurvey/Geometry/geom2d.hpp>
#include "GoSurvey/Document/cadblock.hpp"
#include "GoSurvey/Document/cadpiperun.hpp"
#include <GoSurvey/Document/EntityKindSnap.hpp>
#include <GoSurvey/Geometry/curveintersect.hpp>
#include "GoSurvey/PointCloud/CacheStorage.hpp"
#include "GoSurvey/PointCloud/OctreeIndex.hpp"
#include "util/solidpick.hpp"

#include <algorithm>
#include <functional>
#include <limits>
#include <cmath>
#include <cstdint>
#include <optional>
#include <vector>

namespace CadSnap {

double WorldToleranceFromPixels(double viewportHeightPx, float orthoHalfHeightWorld, double pixels) {
  const double vph = std::max(viewportHeightPx, 1.0);
  const double worldPerPixel = (2.0 * orthoHalfHeightWorld) / vph;
  return pixels * worldPerPixel;
}

namespace {

// Shared with Document's per-kind snap candidates (EntityKindSnap.hpp, issue #1700 phase 5).
using GoSurvey::Document::DistSqPointToSegment;

[[nodiscard]] double MinDistSqToSurveyMarker(double wx, double wy, double e, double n, double halfArmWorld) {
  const double s = std::max(halfArmWorld, 1.e-8);
  const double d1 = DistSqPointToSegment(wx, wy, e - s, n - s, e + s, n + s);
  const double d2 = DistSqPointToSegment(wx, wy, e - s, n + s, e + s, n - s);
  return std::min(d1, d2);
}

/// The point of chord AB nearest the cursor: in plan the foot from (\p wx, \p wy); with an orbited
/// \p ray, the point of AB closest to the ray in 3D, so raised geometry is measured where it is.
[[nodiscard]] ray3d::Vec3 NearestOnChord(const ray3d::Ray* ray, double wx, double wy, const ray3d::Vec3& a,
                                         const ray3d::Vec3& b) {
  const ray3d::Vec3 u = ray3d::Sub(b, a);
  double t = 0.0;
  if (ray) {
    const ray3d::Vec3 w0 = ray3d::Sub(a, ray->origin);
    const double uu = ray3d::Dot(u, u), ud = ray3d::Dot(u, ray->dir), dd = ray3d::Dot(ray->dir, ray->dir);
    const double uw = ray3d::Dot(u, w0), dw = ray3d::Dot(ray->dir, w0);
    const double den = uu * dd - ud * ud;
    t = den > 1e-18 ? (ud * dw - dd * uw) / den : 0.0;
  } else {
    const double len2 = u.x * u.x + u.y * u.y;
    t = len2 > 1e-18 ? ((wx - a.x) * u.x + (wy - a.y) * u.y) / len2 : 0.0;
  }
  t = std::clamp(t, 0.0, 1.0);
  return ray3d::Add(a, ray3d::Scale(u, t));
}

struct SnapPickAccum {
  /// When set, candidates are measured against this world ray instead of the plan-view XY
  /// distance (REQ-058). The cursor ray crosses the work plane at one XY and elevated geometry at
  /// another, so a plan test measures to the wrong place and nothing within tolerance is found —
  /// which is why snapping appeared to stop working entirely once the view was orbited.
  const ray3d::Ray* ray = nullptr;
  Hit best{};
  /// True cursor-to-candidate-point distance (issue #103): the metric every kind is ranked by, so
  /// a candidate whose ACCEPTANCE test is a heuristic (e.g. a survey point's distance to its
  /// plotted X marker, so hovering anywhere on the marker still offers its centre) never wins purely because that heuristic
  /// reads small — only because its actual point is genuinely the nearest valid candidate.
  double bestRankDistSq = 0.0;
  int bestPri = -1;
  /// The EFFECTIVE \ref SnapClass of \c best: 1 only when its true point was inside the aperture.
  int bestCls = 0;
  /// The live section clip (REQ-341). A candidate on its removed side is not drawn, so it is not
  /// offered (code review on #478, finding 5). Inactive in paper space and when the clip is off.
  SectionClipPlane clip{};
};

/// \param snapZ elevation of the candidate point. Only consulted when \c acc->ray is set; the
///        plan-view path ignores Z exactly as it always has.
/// \param pickDistSq the ACCEPTANCE metric (tolerance test) — may be a heuristic distance (e.g. a
///        survey point's distance to its X marker) that differs from the true distance to the returned point.
///        Ranking against other candidates always uses the true point distance, never this value,
///        so a kind with a generous heuristic acceptance radius cannot out-rank a kind that is
///        genuinely closer to the cursor (issue #103).
/// \param heuristicAccept true when \p pickDistSq is a "cursor is over the SHAPE" heuristic (a
///        survey-point CENTRE is offered whenever the cursor is anywhere over its X marker, not
///        only near the point; circle, ellipse and closed-polyline centres are plain point snaps
///        so the cursor is never pulled across a shape to its centre). The plan-XY heuristic is
///        meaningless once the view tilts, so an ORBITED caller passes true only after recomputing
///        \p pickDistSq at the cursor ray's crossing of the shape's own plane (see
///        \ref CenterHeuristicPoint); it passes false — plain ray-distance acceptance only — when
///        that crossing does not exist (an edge-on view). With it set, the ray path accepts on
///        EITHER that recomputed heuristic OR the plain ray distance, whichever is smaller (issue
///        #372). Ranking is always the true ray distance, as issue #103 requires.
void ConsiderSnap(SnapPickAccum* acc, double wx, double wy, double snapX, double snapY, Kind kind, double pickDistSq,
                  double tolWorld, double snapZ = 0.0, bool heuristicAccept = false, bool solid = false) {
  const double tol2 = tolWorld * tolWorld;
  const double rdx = snapX - wx;
  const double rdy = snapY - wy;
  double rankDistSq = rdx * rdx + rdy * rdy;
  // Orbited: re-measure the candidate against the cursor ray in 3D. Doing it here — at the one
  // place every candidate funnels through — means each generator keeps its own 2D construction
  // logic and only the comparison changes. The ray distance to the actual point is always the
  // ranking metric; for an ordinary kind it is the acceptance metric too (the caller's plan-XY
  // pickDistSq means nothing once the view tilts). A \p heuristicAccept kind keeps the caller's
  // pickDistSq — which for the orbited path the caller has already recomputed in the shape's plane.
  if (acc->ray) {
    const double d = ray3d::RayPointDistance(*acc->ray, ray3d::Vec3{snapX, snapY, snapZ});
    rankDistSq = d * d;
    // Ordinary kind: the ray distance IS the acceptance test. Heuristic kind: accept on EITHER the
    // shape heuristic (cursor is over the shape) OR the plain ray distance (cursor points almost
    // straight at the point) — the latter keeps the pre-#372 envelope for a shape smaller than the
    // aperture, which "over the shape" alone would shrink. A phantom needs BOTH to be large, so
    // taking the min never revives one.
    pickDistSq = heuristicAccept ? std::min(pickDistSq, rankDistSq) : rankDistSq;
  }
  if (!(pickDistSq <= tol2) || pickDistSq > 1.e290)
    return;
  if (acc->clip.active && !acc->clip.KeepsWorldPoint(snapX, snapY, snapZ))
    return;
  const int pri = Priority(kind);
  const double eps = 1.e-9 * std::max(tol2, 1.0);
  // A named feature only gets its class once its ACTUAL point is inside the aperture. Several
  // class-1 kinds are accepted on a "cursor is over the shape" heuristic — a survey point across
  // its marker, `CenterOfFace` anywhere
  // on the face — and letting those outrank by class made a centroid hundreds of feet away beat the
  // Surface or Face point under the cursor (code review on #478, finding 2). Accepted that way, a
  // feature competes on true distance, exactly as it did before `SnapClass` existed.
  const int cls = (SnapClass(kind) == 1 && rankDistSq <= tol2) ? 1 : 0;
  if (!acc->best.valid) {
    acc->best.valid = true;
    acc->best.kind = kind;
    acc->best.x = snapX;
    acc->best.y = snapY;
    acc->best.z = snapZ;
    acc->best.solid = solid;
    acc->bestRankDistSq = rankDistSq;
    acc->bestPri = pri;
    acc->bestCls = cls;
    return;
  }
  // Class before distance: a named feature inside the aperture beats a nearest-anywhere point
  // however far off it is, and a nearest-anywhere point never displaces a feature. Without this
  // the `Face` candidate — always sitting exactly under the cursor, so always at distance ~0 —
  // wins every comparison, and a solid's midpoints and vertices can only be reached by landing on
  // them to within `eps`. See `SnapClass` for the measurements.
  if (cls != acc->bestCls) {
    if (cls > acc->bestCls) {
      acc->best.kind = kind;
      acc->best.x = snapX;
      acc->best.y = snapY;
      acc->best.z = snapZ;
      acc->best.solid = solid;
      acc->bestRankDistSq = rankDistSq;
      acc->bestPri = pri;
      acc->bestCls = cls;
    }
    return;
  }
  if (rankDistSq < acc->bestRankDistSq - eps) {
    acc->best.kind = kind;
    acc->best.x = snapX;
    acc->best.y = snapY;
    acc->best.z = snapZ;
    acc->best.solid = solid;
    acc->bestRankDistSq = rankDistSq;
    acc->bestPri = pri;
    return;
  }
  if (rankDistSq > acc->bestRankDistSq + eps)
    return;
  // True distance tie: fall back to the kind priority table.
  if (pri > acc->bestPri) {
    acc->best.kind = kind;
    acc->best.x = snapX;
    acc->best.y = snapY;
    acc->best.z = snapZ;
    acc->best.solid = solid;
    acc->bestPri = pri;
  }
}

void Consider(SnapPickAccum* acc, double wx, double wy, double px, double py, Kind kind, double tolWorld,
              double pz = 0.0, bool solid = false) {
  const double dx = px - wx;
  const double dy = py - wy;
  ConsiderSnap(acc, wx, wy, px, py, kind, dx * dx + dy * dy, tolWorld, pz, /*heuristicAccept=*/false, solid);
}


/// Where the cursor ray crosses the horizontal plane z = \p planeZ, as XY. Returns false when the
/// ray is (near-)parallel to that plane or the crossing is behind the camera.
///
/// This is the point at which a "cursor is over the SHAPE" CENTRE heuristic must be evaluated once
/// the view is orbited (issue #372). `wx,wy` handed to \ref FindBest is the ray's crossing of the
/// WORK plane, a different plane — testing containment there let a ray passing over an elevated
/// shape's footprint, or above a large one in a shallow orbit, read "inside" and fire a phantom
/// CENTRE. Every plan-view CENTRE heuristic (`MinDistSqToSurveyMarker`) is a pure-XY
/// test, i.e. it already treats a curve as living in the plane z = its own elevation; this feeds it
/// the cursor position in that same plane. A ray parallel to the plane (an edge-on FRONT / LEFT /
/// RIGHT / BACK view of a plan drawing) has no crossing; the caller then falls back to accepting
/// CENTRE only when the ray points almost exactly at the point (see \ref CenterHeuristicPoint).
[[nodiscard]] bool RayXyAtPlaneZ(const ray3d::Ray& ray, double planeZ, double* hx, double* hy) {
  const double dz = ray.dir.z;
  if (dz > -1.e-6 && dz < 1.e-6)
    return false;
  const double t = (planeZ - ray.origin.z) / dz;
  if (t < 0.0)
    return false;
  *hx = ray.origin.x + t * ray.dir.x;
  *hy = ray.origin.y + t * ray.dir.y;
  return true;
}

/// Resolves where a plan-view CENTRE-family heuristic (`MinDistSqToSurveyMarker`) should
/// be evaluated for a candidate whose plane is z = \p planeZ, and whether that point can be trusted.
///
/// \p px,\p py always come back usable: the plain cursor (\p wx,\p wy) in plan / paper space, or —
/// orbited — the cursor ray's crossing of the shape's plane. The return value is whether the
/// heuristic applies: false when an orbited ray is (near-)parallel to the plane (an edge-on
/// FRONT / LEFT / RIGHT / BACK view), in which case \p px,\p py stay at the raw cursor and the
/// caller should fall back to the plain ray-distance acceptance (\c heuristicAccept = false) —
/// i.e. the CENTRE still resolves when the ray points almost exactly at it, as it did before
/// issue #372, just not from "anywhere over the shape".
[[nodiscard]] bool CenterHeuristicPoint(const SnapPickAccum& acc, double wx, double wy, double planeZ, double* px,
                                        double* py) {
  *px = wx;
  *py = wy;
  if (!acc.ray)
    return true;
  return RayXyAtPlaneZ(*acc.ray, planeZ, px, py);
}

/// Foot of perpendicular from \p ref onto segment AB (clamped). Cursor \p wx,\p wy only gates distance.
///
/// \param az,bz elevations of A and B. The foot lies at parameter \p t along AB, so its elevation
///        is the same interpolation (REQ-058). Without it the candidate defaulted to Z 0 and was
///        measured against the cursor ray at the wrong depth — the snap was either missed entirely
///        or accepted and then committed on the datum instead of on the segment.
/// \param anywhere the user asked for Perpendicular by name, so pointing at any part of the segment is enough.
void AppendPerpendicularFromRef(double refX, double refY, double wx, double wy, double ax, double ay, double bx,
                                double by, double tolWorld, SnapPickAccum* acc, double az = 0.0, double bz = 0.0,
                                bool anywhere = false) {
  const double vx = bx - ax;
  const double vy = by - ay;
  const double len2 = vx * vx + vy * vy;
  if (len2 < 1.e-18)
    return;
  double t = ((refX - ax) * vx + (refY - ay) * vy) / len2;
  t = std::clamp(t, 0.0, 1.0);
  const double qx = ax + t * vx;
  const double qy = ay + t * vy;
  if (anywhere) {
    const double u = std::clamp(((wx - ax) * vx + (wy - ay) * vy) / len2, 0.0, 1.0);
    const double d = acc->ray ? ray3d::RaySegmentDistance(*acc->ray, {ax, ay, az}, {bx, by, bz})
                              : std::hypot(ax + u * vx - wx, ay + u * vy - wy);
    ConsiderSnap(acc, wx, wy, qx, qy, Kind::Perpendicular, d * d, tolWorld, az + t * (bz - az), true);
    return;
  }
  Consider(acc, wx, wy, qx, qy, Kind::Perpendicular, tolWorld, az + t * (bz - az));
}

// --- Intersection snaps (REQ-062) ---------------------------------------------------------------
//
// Both INT and APPINT are pairwise, which makes them the only snaps whose cost is not linear in the
// drawing. They stay affordable because an intersection point lies ON both objects, so an object
// can only contribute if it passes within the snap aperture of the cursor — see GatherNearCursor,
// which reduces the pairwise work to the handful of objects actually under the pointer.

/// A line segment or polyline edge, with the elevation of each end (REQ-057).
struct IsectSeg {
  double x0 = 0.0, y0 = 0.0, z0 = 0.0;
  double x1 = 0.0, y1 = 0.0, z1 = 0.0;
  /// A display chord of alignment `owner` (-1 for real linework), `seq` along it. Neighbouring chords of one alignment
  /// meet at a sample vertex, which is not an intersection (REQ-490).
  int owner = -1;
  int seq = 0;
  [[nodiscard]] curveisect::Seg xy() const { return curveisect::Seg{{x0, y0}, {x1, y1}}; }
  [[nodiscard]] double zAt(double t) const { return z0 + (z1 - z0) * t; }
};

/// Two chords of the same alignment that touch end to end (REQ-490): their shared vertex is a sample, not a crossing.
[[nodiscard]] bool NeighbourChords(const IsectSeg& a, const IsectSeg& b) {
  return a.owner >= 0 && a.owner == b.owner && std::abs(a.seq - b.seq) <= 1;
}

/// A circle, arc or ellipse in a plane parallel to XY, so one elevation describes it.
///
/// REQ-312 lets an arc or circle lie in an arbitrary plane, and such a curve is NOT representable
/// here: a tilted circle projects to an ellipse whose intersection with another curve is a
/// different problem from the planar one this type solves. Tilted curves are therefore left out of
/// the candidate set by the collector below rather than flattened into it -- flattening would offer
/// an intersection point that is not on either curve, which is a wrong answer presented as a
/// correct one (REQ-201). True 3D curve-curve intersection belongs with the modelling kernel
/// (issue #146).
struct IsectConic {
  curveisect::Conic k;
  double z = 0.0;
};

/// Distance from the cursor to a point, measured the way ConsiderSnap will measure it: against the
/// 3D pick ray when the view is orbited, in plan XY otherwise.
[[nodiscard]] double CursorDistanceTo(const ray3d::Ray* ray, double wx, double wy, double px, double py, double pz) {
  if (ray)
    return ray3d::RayPointDistance(*ray, ray3d::Vec3{px, py, pz});
  return std::hypot(px - wx, py - wy);
}

/// Conservative near-cursor test for a whole object, from its bounding sphere.
///
/// An intersection lies on the object, so if the object never comes within \p tol of the cursor it
/// cannot produce an accepted candidate. By the triangle inequality
/// `dist(cursor, centre) ≤ dist(cursor, P) + radius`, so this rejects only objects that could not
/// have contributed — no true intersection is lost to the cull.
[[nodiscard]] bool NearCursor(const ray3d::Ray* ray, double wx, double wy, double cx, double cy, double cz,
                              double radius, double tol) {
  return CursorDistanceTo(ray, wx, wy, cx, cy, cz) <= tol + radius;
}

/// Collect the segments and conics close enough to the cursor to take part in an intersection.
/// \p skip says which Document entities take no part (isolated out, or following the cursor), \p skipAlignment
/// which alignments.
void GatherNearCursor(const AppCommandState& cmd, double wx, double wy, double tol, const ray3d::Ray* ray,
                      const std::function<bool(EntityKind, size_t)>& skip,
                      const std::function<bool(size_t)>& skipAlignment, std::vector<IsectSeg>* segs,
                      std::vector<IsectConic>* conics) {
  // Each Document kind's straight segments and exact flat curves (ADR-0011, issue #1700 phase 5b),
  // culled to the ones whose bounding sphere reaches the cursor.
  namespace doc = GoSurvey::Document;
  std::vector<doc::EntitySnapChord> pieces;
  std::vector<doc::EntityIntersectionCurve> curves;
  doc::ForEachDocumentKind([&](EntityKind kind) {
    const size_t n = doc::EntityCountForKind(cmd.drawing, kind);
    for (size_t i = 0; i < n; ++i) {
      if (skip && skip(kind, i))
        continue;
      pieces.clear();
      curves.clear();
      doc::CollectEntityIntersectionShapes(cmd.drawing, EntityRef{kind, static_cast<int>(i)}, &pieces, &curves);
      for (const doc::EntitySnapChord& c : pieces) {
        IsectSeg sg{c.a.x, c.a.y, c.a.z, c.b.x, c.b.y, c.b.z};
        const double r = 0.5 * std::sqrt((sg.x1 - sg.x0) * (sg.x1 - sg.x0) + (sg.y1 - sg.y0) * (sg.y1 - sg.y0) +
                                         (sg.z1 - sg.z0) * (sg.z1 - sg.z0));
        if (NearCursor(ray, wx, wy, 0.5 * (sg.x0 + sg.x1), 0.5 * (sg.y0 + sg.y1), 0.5 * (sg.z0 + sg.z1), r, tol))
          segs->push_back(sg);
      }
      for (const doc::EntityIntersectionCurve& k : curves)
        if (NearCursor(ray, wx, wy, k.centre.x, k.centre.y, k.centre.z, k.radius, tol))
          conics->push_back(IsectConic{k.k, k.z});
    }
  });

  // REQ-490: alignments participate in INT/APPINT with lines, arcs and other alignments (exact geometry sampled to
  // segments only for display tolerance — same chord height as the viewport uses at this aperture).
  // An entity with a chord near the cursor is sampled again finely, so the crossing found lies on the true curve.
  const double alignChord = std::max(tol * 0.25, 1e-6);
  constexpr double kSnapChord = 1e-4;
  for (size_t ai = 0; ai < cmd.drawing.alignments.size(); ++ai) {
    const alignment::Alignment& al = cmd.drawing.alignments[ai];
    if (al.Empty() || skipAlignment(ai))
      continue;
    const int nEnt = static_cast<int>(al.Entities().size());
    int seq = 0;
    for (int ei = 0; ei < nEnt; ++ei) {
      std::vector<alignment::Point2> pts = al.SampleEntityForDisplay(ei, alignChord);
      if (pts.size() < 2)
        continue;
      bool near = false;
      for (size_t k = 1; k < pts.size() && !near; ++k) {
        const double r = 0.5 * std::hypot(pts[k].x - pts[k - 1].x, pts[k].y - pts[k - 1].y);
        near = NearCursor(ray, wx, wy, 0.5 * (pts[k].x + pts[k - 1].x), 0.5 * (pts[k].y + pts[k - 1].y), 0.0, r, tol);
      }
      if (!near) {
        seq += static_cast<int>(pts.size()) - 1;
        continue;
      }
      if (alignChord > kSnapChord) pts = al.SampleEntityForDisplay(ei, kSnapChord);
      for (size_t k = 1; k < pts.size(); ++k, ++seq) {
        IsectSeg s{pts[k - 1].x, pts[k - 1].y, 0.0, pts[k].x, pts[k].y, 0.0, static_cast<int>(ai), seq};
        const double mx = 0.5 * (s.x0 + s.x1);
        const double my = 0.5 * (s.y0 + s.y1);
        const double r = 0.5 * std::hypot(s.x1 - s.x0, s.y1 - s.y0);
        if (NearCursor(ray, wx, wy, mx, my, 0.0, r, tol))
          segs->push_back(s);
      }
    }
  }
}

/// One resolved intersection point in world space.
struct IsectCandidate {
  double x = 0.0, y = 0.0, z = 0.0;
};

/// True 3-D intersections: the XY paths cross AND the elevations agree there within REQ-101.
///
/// The elevation test is what separates INT from APPINT. Two segments crossing in plan at different
/// elevations do not touch, and reporting a snap there would place geometry on nothing.
void ComputeTrueIntersections(const std::vector<IsectSeg>& segs, const std::vector<IsectConic>& conics,
                              std::vector<IsectCandidate>* out) {
  constexpr double kReq101 = 0.002;  ///< ±0.002 ft — the project coordinate tolerance.
  std::vector<curveisect::Hit2> hits;

  for (size_t i = 0; i < segs.size(); ++i) {
    for (size_t j = i + 1; j < segs.size(); ++j) {
      if (NeighbourChords(segs[i], segs[j]))
        continue;
      hits.clear();
      curveisect::IntersectSegSeg(segs[i].xy(), segs[j].xy(), &hits);
      for (const auto& h : hits) {
        const double za = segs[i].zAt(h.tA);
        const double zb = segs[j].zAt(h.tB);
        if (std::fabs(za - zb) > kReq101)
          continue;  // they cross in plan but miss in space — that is APPINT's business, not INT's
        out->push_back(IsectCandidate{h.p.x, h.p.y, 0.5 * (za + zb)});
      }
    }
  }

  for (const IsectSeg& s : segs) {
    for (const IsectConic& c : conics) {
      hits.clear();
      curveisect::IntersectSegConic(s.xy(), c.k, &hits);
      for (const auto& h : hits) {
        const double za = s.zAt(h.tA);
        if (std::fabs(za - c.z) > kReq101)
          continue;
        out->push_back(IsectCandidate{h.p.x, h.p.y, 0.5 * (za + c.z)});
      }
    }
  }

  for (size_t i = 0; i < conics.size(); ++i) {
    for (size_t j = i + 1; j < conics.size(); ++j) {
      if (std::fabs(conics[i].z - conics[j].z) > kReq101)
        continue;  // parallel planes at different heights never meet
      hits.clear();
      curveisect::IntersectConicConic(conics[i].k, conics[j].k, &hits);
      for (const auto& h : hits)
        out->push_back(IsectCandidate{h.p.x, h.p.y, 0.5 * (conics[i].z + conics[j].z)});
    }
  }
}

/// Apparent intersections: the objects cross **as projected into the view**, whether or not they
/// meet in space.
///
/// Everything is projected into the camera's right/up plane and intersected there. Two properties
/// make this work with no second implementation of the math:
///   - projection is linear, so a segment stays a segment and a conic stays a conic — an orbited
///     circle really does project to an ellipse, and `curveisect::Conic` represents that exactly;
///   - the projection preserves each shape's parametrization, so a parameter solved on screen reads
///     straight back as the world point via the *unprojected* shape.
/// Of the two candidate world points, the one NEARER THE CAMERA is returned — the object the user
/// is visually pointing at (REQ-062; AutoCAD uses "the first object picked", which we have no
/// equivalent of).
void ComputeApparentIntersections(const Camera& cam, const std::vector<IsectSeg>& segs,
                                  const std::vector<IsectConic>& conics, std::vector<IsectCandidate>* out) {
  const ray3d::Vec3 rW = cam.RightWorld();
  const ray3d::Vec3 uW = cam.UpWorld();
  const ray3d::Vec3 fW = cam.ForwardWorld();
  const double right[3] = {rW.x, rW.y, rW.z};
  const double up[3] = {uW.x, uW.y, uW.z};

  // Depth along the view direction; smaller is nearer the eye.
  const auto depth = [&](double x, double y, double z) { return x * fW.x + y * fW.y + z * fW.z; };
  const auto emitNearer = [&](double xa, double ya, double za, double xb, double yb, double zb) {
    const bool aNearer = depth(xa, ya, za) <= depth(xb, yb, zb);
    out->push_back(IsectCandidate{aNearer ? xa : xb, aNearer ? ya : yb, aNearer ? za : zb});
  };

  std::vector<curveisect::Hit2> hits;

  for (size_t i = 0; i < segs.size(); ++i) {
    const curveisect::Seg pi = curveisect::ProjectSeg(segs[i].x0, segs[i].y0, segs[i].z0, segs[i].x1, segs[i].y1,
                                                      segs[i].z1, right, up);
    for (size_t j = i + 1; j < segs.size(); ++j) {
      if (NeighbourChords(segs[i], segs[j]))
        continue;
      const curveisect::Seg pj = curveisect::ProjectSeg(segs[j].x0, segs[j].y0, segs[j].z0, segs[j].x1, segs[j].y1,
                                                        segs[j].z1, right, up);
      hits.clear();
      curveisect::IntersectSegSeg(pi, pj, &hits);
      for (const auto& h : hits) {
        const IsectSeg& A = segs[i];
        const IsectSeg& B = segs[j];
        emitNearer(A.x0 + (A.x1 - A.x0) * h.tA, A.y0 + (A.y1 - A.y0) * h.tA, A.zAt(h.tA),
                   B.x0 + (B.x1 - B.x0) * h.tB, B.y0 + (B.y1 - B.y0) * h.tB, B.zAt(h.tB));
      }
    }
  }

  for (const IsectSeg& s : segs) {
    const curveisect::Seg ps = curveisect::ProjectSeg(s.x0, s.y0, s.z0, s.x1, s.y1, s.z1, right, up);
    for (const IsectConic& c : conics) {
      const curveisect::Conic pc = curveisect::ProjectConic(c.k, c.z, right, up);
      hits.clear();
      curveisect::IntersectSegConic(ps, pc, &hits);
      for (const auto& h : hits) {
        const curveisect::Vec2 onCurve = c.k.point(h.tB);  // the UNPROJECTED conic, same parameter
        emitNearer(s.x0 + (s.x1 - s.x0) * h.tA, s.y0 + (s.y1 - s.y0) * h.tA, s.zAt(h.tA), onCurve.x, onCurve.y, c.z);
      }
    }
  }

  for (size_t i = 0; i < conics.size(); ++i) {
    const curveisect::Conic pi = curveisect::ProjectConic(conics[i].k, conics[i].z, right, up);
    for (size_t j = i + 1; j < conics.size(); ++j) {
      const curveisect::Conic pj = curveisect::ProjectConic(conics[j].k, conics[j].z, right, up);
      hits.clear();
      curveisect::IntersectConicConic(pi, pj, &hits);
      for (const auto& h : hits) {
        const curveisect::Vec2 pa = conics[i].k.point(h.tA);
        const curveisect::Vec2 pb = conics[j].k.point(h.tB);
        emitNearer(pa.x, pa.y, conics[i].z, pb.x, pb.y, conics[j].z);
      }
    }
  }
}

[[nodiscard]] bool PerpendicularReference(const AppCommandState& cmd, double* refX, double* refY) {
  if (const auto* ls = cmd.sessionAs<stepengine::LineSession>();
      ls && ls->phase == stepengine::LinePhase::NeedNextPoint) {
    *refX = cmd.anchorX;
    *refY = cmd.anchorY;
    return true;
  }
  if (const auto* pls = cmd.sessionAs<stepengine::PolylineSession>();
      pls && pls->phase == stepengine::PolylinePhase::NeedNextPoint) {
    *refX = cmd.anchorX;
    *refY = cmd.anchorY;
    return true;
  }
  if (const auto* as = cmd.sessionAs<stepengine::ArcSession>()) {
    switch (as->phase) {
    case stepengine::ArcPhase::WaitMid:
      *refX = as->ax;
      *refY = as->ay;
      return true;
    case stepengine::ArcPhase::WaitEnd:
      *refX = as->bx;
      *refY = as->by;
      return true;
    default:
      break;
    }
  }
  if (const auto* es = cmd.sessionAs<stepengine::EllipseSession>();
      es && es->phase == stepengine::EllipsePhase::WaitMajorEnd) {
    *refX = es->cx;
    *refY = es->cy;
    return true;
  }
  if (const auto* cs = cmd.sessionAs<stepengine::CircleSession>()) {
    using CP = stepengine::CirclePhase;
    switch (cs->phase) {
    case CP::WaitRadius:
      *refX = cs->cx;
      *refY = cs->cy;
      return true;
    case CP::ThreeP_WaitP2:
      *refX = cs->c3p1x;
      *refY = cs->c3p1y;
      return true;
    case CP::ThreeP_WaitP3:
      *refX = cs->c3p2x;
      *refY = cs->c3p2y;
      return true;
    default:
      break;
    }
  }
  // A line-endpoint grip drag (REQ-356) runs with no active command, so none of the branches above
  // ever match it — but it has exactly as good a reference as an in-progress LINE does: the line's
  // OTHER (fixed) endpoint, unmoved since the drag was armed. Dropping a perpendicular foot from
  // that point is exactly what "stretch this endpoint onto a perpendicular from the line's far end"
  // means.
  if (cmd.entityGripMoveActive && cmd.entityGripType == SelectedEntity::Type::LineSeg) {
    *refX = cmd.entityGripWhich == 0 ? cmd.entityGripOrigX1 : cmd.entityGripOrigX0;
    *refY = cmd.entityGripWhich == 0 ? cmd.entityGripOrigY1 : cmd.entityGripOrigY0;
    return true;
  }
  return false;
}


/// The point ON THE RAY nearest to \p e — a starting point for the projection back onto the edge.
///
/// A coarse scan and then one projection, rather than a closed form. The closed form exists for a
/// line but not for a general arc-against-a-ray, and a two-code-path version of this would be a
/// place for the two to disagree about which point is "nearest" — which shows up as a snap that
/// jumps between a straight edge and a curved one under the same cursor. 32 samples puts the coarse
/// answer within a hundredth of a turn, and \ref brep::ClosestPointOnEdge does the rest exactly.
ray3d::Vec3 ClosestRayPointToEdge(const ray3d::Ray& ray, const brep::Solid& s, const brep::Edge& e) {
  const int n = e.kind == brep::CurveKind::Line ? 1 : 32;
  double bestD = std::numeric_limits<double>::max();
  ray3d::Vec3 best = brep::EdgePointAt(s, e, 0.0);
  for (int i = 0; i <= n; ++i) {
    const ray3d::Vec3 p = brep::EdgePointAt(s, e, static_cast<double>(i) / static_cast<double>(n));
    const double d = ray3d::RayPointDistance(ray, p);
    if (d < bestD) {
      bestD = d;
      best = p;
    }
  }
  const double t = ray3d::Dot(ray3d::Sub(best, ray.origin), ray.dir);
  return ray.at(t > 0.0 ? t : 0.0);
}

/// Does \p ray come near \p b at all? A slab test, used to reject a whole solid before its triangles
/// are walked.
///
/// This is not a micro-optimisation. Object snapping runs on HOVER, every frame, and the triangle
/// walk below is O(triangles) per solid — a few hundred solids at a couple of thousand triangles
/// each is most of a million ray-triangle tests per frame, which is REQ-100's budget gone on a
/// cursor that is not near any of them. Four compares that discard a solid first is the difference.
///
/// The box is padded by \p pad so a ray passing just outside a solid still reaches the triangles: a
/// snap that silently misses is worse than a slow one, which is the same call the surface pick makes
/// about its own plan-AABB reject.
/// Delegates to \ref solidpick::RayNearBounds, which is the same slab test lifted into the shared
/// pick module (REQ-318). Kept as a local name so the call sites below read unchanged; the point of
/// the move is that the snap and the sub-object pick cannot drift apart in what they reject.
[[nodiscard]] bool RayNearBounds(const ray3d::Ray& ray, const brep::Bounds& b, double pad) {
  return solidpick::RayNearBounds(ray, b, pad);
}

/// Nearest front-facing triangle hit along \p ray, over the flat 9-floats-per-triangle buffer the
/// solid display cache holds. Writes the hit point and the FACE the triangle belongs to.
///
/// The ray/triangle test itself is \ref ray3d::RayTriangleIntersect, shared with the sub-object
/// pick (REQ-318). It was open-coded here before that existed; two copies of a pick are two sets of
/// numerics that can disagree under one cursor, which is what the move prevents — the local copy
/// used an absolute determinant epsilon and exact barycentric bounds, so it fell through the
/// hairline crack between two faces of the deliberately unwelded tessellation where the shared one
/// reports a hit.
///
/// Two-sided, unchanged: a solid can be viewed from inside (an orbit that puts the camera in
/// the middle of a box is ordinary), and a one-sided test would report nothing there rather than the
/// far wall. Nearest hit wins, which is what makes the snap land on the surface facing the user.
bool RayHitSolidFace(const ray3d::Ray& ray, const std::vector<float>& triVerts,
                     const std::vector<int>& triFaceIds, ray3d::Vec3* outHit, int* outFace) {
  const size_t triCount = triVerts.size() / 9;
  double bestT = std::numeric_limits<double>::max();
  bool found = false;
  for (size_t t = 0; t < triCount; ++t) {
    const size_t b = t * 9;
    const ray3d::Vec3 v0{triVerts[b], triVerts[b + 1], triVerts[b + 2]};
    const ray3d::Vec3 v1{triVerts[b + 3], triVerts[b + 4], triVerts[b + 5]};
    const ray3d::Vec3 v2{triVerts[b + 6], triVerts[b + 7], triVerts[b + 8]};
    ray3d::Vec3 hit;
    double hitT = 0.0;
    if (!ray3d::RayTriangleIntersect(ray, v0, v1, v2, &hit, &hitT))
      continue;
    if (hitT >= bestT)
      continue;
    bestT = hitT;
    found = true;
    if (outHit)
      *outHit = hit;
    if (outFace)
      *outFace = t < triFaceIds.size() ? triFaceIds[t] : -1;
  }
  return found;
}

/// REQ-490: alignment tangents/spirals offer Quadrant when their heading matches a UCS axis; curves do not.
[[nodiscard]] bool AlignmentDirectionCardinalInUcs(double azimuth, const ucs::Ucs& ucs) {
  const double dx = std::sin(azimuth);
  const double dy = std::cos(azimuth);
  const auto axisParallel = [&](double ux, double uy) {
    const double len = std::hypot(ux, uy);
    if (len < 1.e-12)
      return false;
    const double dot = (dx * ux + dy * uy) / len;
    return std::fabs(dot) >= 1.0 - 1.e-6;
  };
  return axisParallel(ucs.xAxis.x, ucs.xAxis.y) || axisParallel(ucs.yAxis.x, ucs.yAxis.y);
}

void ConsiderSegmentQuadrant(SnapPickAccum* acc, double wx, double wy, double x0, double y0, double x1, double y1,
                             double tolWorld) {
  assert(acc != nullptr);
  const double dx = x1 - x0;
  const double dy = y1 - y0;
  const double len2 = dx * dx + dy * dy;
  if (len2 < 1.e-24)
    return;
  const double t = std::clamp(((wx - x0) * dx + (wy - y0) * dy) / len2, 0.0, 1.0);
  const double px = x0 + t * dx;
  const double py = y0 + t * dy;
  Consider(acc, wx, wy, px, py, Kind::Quadrant, tolWorld, 0.0);
}

void AppendAlignmentQuadrantCandidates(SnapPickAccum* acc, double wx, double wy, const alignment::Alignment& al,
                                       const ucs::Ucs& activeUcs, double tolWorld) {
  assert(acc != nullptr);
  const std::vector<alignment::Entity>& ents = al.Entities();
  for (size_t ei = 0; ei < ents.size(); ++ei) {
    const alignment::Entity& e = ents[ei];
    if (e.kind == alignment::EntityKind::Arc)
      continue;
    if (e.kind == alignment::EntityKind::Line) {
      if (!AlignmentDirectionCardinalInUcs(e.startAzimuth, activeUcs))
        continue;
      const double sinA = std::sin(e.startAzimuth);
      const double cosA = std::cos(e.startAzimuth);
      ConsiderSegmentQuadrant(acc, wx, wy, e.start.x, e.start.y, e.start.x + e.length * sinA,
                              e.start.y + e.length * cosA, tolWorld);
      continue;
    }
    if (e.kind != alignment::EntityKind::Spiral)
      continue;
    constexpr int kSteps = 48;
    const int iEnt = static_cast<int>(ei);
    bool prevCard = false;
    for (int step = 0; step <= kSteps; ++step) {
      const double dist = e.length * (static_cast<double>(step) / kSteps);
      const double sta = al.EntityStartStation(iEnt) + dist;
      const bool card = AlignmentDirectionCardinalInUcs(al.GetBearingAtStation(sta), activeUcs);
      if (card && !prevCard) {
        const alignment::Point2 p = al.GetPointAtStation(sta);
        Consider(acc, wx, wy, p.x, p.y, Kind::Quadrant, tolWorld, 0.0);
      }
      prevCard = card;
    }
  }
}
/// Whether the object moves with the cursor: \p exclude, or an object a grip drag is reshaping, joined ones
/// included. Its own points, and its crossings with whatever it is dragged over, would always be in reach.
bool FollowsCursor(const AppCommandState& cmd, const SnapExclude& exclude, SelectedEntity::Type type, int index) {
  if (exclude.valid && exclude.type == type && exclude.index == index)
    return true;
  if (type == SelectedEntity::Type::Annotation)
    return (cmd.dimGripMoveActive && cmd.dimGripAnnotationIndex == index) ||
           (cmd.mtextGripMoveActive && cmd.mtextGripAnnotationIndex == index);
  if (!cmd.entityGripMoveActive)
    return false;
  if (cmd.entityGripType == type && cmd.entityGripEntityIndex == index)
    return true;
  return std::any_of(cmd.entityGripCompanions.begin(), cmd.entityGripCompanions.end(),
                     [&](const auto& c) { return c.type == type && c.index == index; });
}

} // namespace

Hit FindBest(double wx, double wy, AppCommandState& cmd, bool commandActive, double tolWorld,
             SnapExclude exclude, const ray3d::Ray* pickRay, const Kind* onlyKind, Hit* trackHint) {
  SnapPickAccum acc{};
  if (trackHint)
    *trackHint = Hit{};
  double trackHintDistSq = static_cast<double>(tolWorld) * static_cast<double>(tolWorld);
  const auto isolatedOut = [&](const std::vector<EntityAttributes>& attrs, size_t index) {
    return !cmd.hiddenEntityIds.empty() && index < attrs.size() &&
           CadEntityIdHidden(&cmd.hiddenEntityIds, attrs[index].id);
  };
  // Null (plan view, paper space) leaves every candidate measured exactly as before.
  acc.ray = (pickRay && pickRay->valid()) ? pickRay : nullptr;
  if (cmd.activeSpaceIndex < 0)
    acc.clip = CadActiveSectionClip(cmd);  // storage coordinates, like every candidate here

  // issue #103: with an override active, a kind is wanted purely because it IS the override — the
  // persistent per-type toggle is irrelevant (that toggle is exactly what the override exists to
  // bypass). With no override, behavior is unchanged: wanted iff the toggle says so.
  const auto want = [&](Kind k, bool toggle) { return onlyKind ? (*onlyKind == k) : toggle; };
  // OSNAP (F3) is the master switch for every 2D running snap, as F4 is for the 3D ones below.
  const bool osnap = cmd.objectSnapEnabled;
  const bool wantEndpoint = want(Kind::Endpoint, osnap && cmd.objectSnapEndpoint);
  const bool wantMidpoint = want(Kind::Midpoint, osnap && cmd.objectSnapMidpoint);
  const bool wantCenter = want(Kind::Center, osnap && cmd.objectSnapCenter);
  const bool wantQuadrant = want(Kind::Quadrant, osnap && cmd.objectSnapQuadrant);
  const bool wantStation =
      want(Kind::Station, osnap && cmd.objectSnapStation && cmd.objectSnapStationDisplayedValid);
  const bool wantNode = want(Kind::Node, osnap && cmd.objectSnapNode);
  const bool wantGeometricCenter = want(Kind::GeometricCenter, osnap && cmd.objectSnapGeometricCenter);
  const bool wantIntersection = want(Kind::Intersection, osnap && cmd.objectSnapIntersection);
  const bool wantApparentIntersection =
      want(Kind::ApparentIntersection, osnap && cmd.objectSnapApparentIntersection);
  const bool wantSurveyPoint = want(Kind::SurveyCenter, osnap && cmd.objectSnapSurveyPoint);
  const bool wantPerpendicular = want(Kind::Perpendicular, osnap && cmd.objectSnapPerpendicular);
  const bool wantSurface = want(Kind::Surface, osnap && cmd.objectSnapSurface);
  const bool wantPointCloud = want(Kind::PointCloud, osnap && cmd.objectSnapPointCloud);
  const bool wantNearest = want(Kind::Nearest, false);
  const bool wantCenterOfFace = want(Kind::CenterOfFace, cmd.objectSnap3dEnabled && cmd.objectSnap3dCenterFace);
  const bool wantKnot = want(Kind::Knot, cmd.objectSnap3dEnabled && cmd.objectSnap3dKnot);

  double refPx = 0.0;
  double refPy = 0.0;
  const bool havePerpRef = commandActive && wantPerpendicular && PerpendicularReference(cmd, &refPx, &refPy);
  // 3D Object Snap's own Perpendicular mode (REQ-325/#395) uses the SAME reference-point machinery
  // as the 2D Perpendicular toggle above, but is gated independently by the F4 master + its own
  // per-mode flag — it must fire even when the 2D `objectSnapPerpendicular` toggle is off.
  const bool have3dPerpRef = commandActive && (!onlyKind || *onlyKind == Kind::Perpendicular) &&
                             cmd.objectSnap3dEnabled && cmd.objectSnap3dPerpendicular &&
                             PerpendicularReference(cmd, &refPx, &refPy);

  // REQ-118: while a POLYLINE/3DPOLY draft is open, its STARTING vertex is an Endpoint candidate,
  // so the cursor can land on it exactly and the ordinary snap marker shows it. This is the only
  // candidate here that comes from uncommitted geometry — the draft is in no store yet.
  //
  // Offered only from three vertices on. REQ-118 keeps the existing minimum (three to close) and
  // expresses it by WITHHOLDING the affordance rather than refusing the close afterwards: a snap
  // the user is never offered cannot be mis-clicked, so "invalid attempts handled gracefully" needs
  // no message. Below that, the start point is still an ordinary place to put a vertex.
  //
  // This does NOT decide the close. SubmitPolylineVertex compares the committed point against the
  // stored first vertex; the snap only makes that point reachable (D-2026-08-25-j).
  if (const auto* pls = cmd.sessionAs<stepengine::PolylineSession>();
      pls && wantEndpoint && pls->draftVerts.size() >= 9) {
    Consider(&acc, wx, wy, pls->draftVerts[0], pls->draftVerts[1], Kind::Endpoint,
             tolWorld, pls->draftVerts[2]);
  }

  // REQ-303 (issue #80): while POLYLINE/3DPOLY is actively drawing (they share one state machine —
  // polylineDraft3d only changes the label and Z handling), its own start point is offered as an
  // ordinary Endpoint snap, so the "click to close" cue is the same glyph/priority/tolerance as any
  // other endpoint rather than a separate mechanism. SubmitViewportPickImpl reads this back by exact
  // equality against polyFirstX/Y, which is safe because Consider() below copies px/py through with
  // no arithmetic.
  if (const auto* pls = cmd.sessionAs<stepengine::PolylineSession>();
      commandActive && wantEndpoint && pls &&
      pls->phase == stepengine::PolylinePhase::NeedNextPoint &&
      pls->draftVerts.size() >= 3) {
    Consider(&acc, wx, wy, pls->firstX, pls->firstY, Kind::Endpoint, tolWorld,
             pls->draftVerts[2]);
  }

  // Every Document kind's snap candidates come from its per-kind operation (ADR-0011, issue #1700
  // phase 5): points ranked here as before, and the path's chords for Perpendicular and Nearest.
  // Isolation and SnapExclude apply to every kind alike.
  {
    namespace doc = GoSurvey::Document;
    using F = doc::EntitySnapFeature;
    doc::EntitySnapContext snapCtx;
    snapCtx.activeUcs = cmd.activeUcs;
    const auto bit = [](F f) { return doc::EntitySnapContext::SnapFeatureBit(f); };
    snapCtx.features = (wantEndpoint ? bit(F::Endpoint) : 0u) | (wantMidpoint ? bit(F::Midpoint) : 0u) |
                       (wantCenter ? bit(F::Center) : 0u) | (wantQuadrant ? bit(F::Quadrant) : 0u) |
                       (wantNode ? bit(F::Node) : 0u) | (wantGeometricCenter ? bit(F::GeometricCenter) : 0u) |
                       (wantSurveyPoint || wantCenter ? bit(F::MarkerCenter) : 0u);
    snapCtx.chords = havePerpRef || wantNearest;
    std::vector<doc::EntitySnapPoint> pts;
    std::vector<doc::EntitySnapChord> chords;
    std::vector<doc::EntitySnapChord> outline;
    doc::EntitySnapContext outlineCtx = snapCtx;
    outlineCtx.features = 0u;
    outlineCtx.chords = true;
    // Outline-acquired centre: hovering the circumference/outline of a circle, arc, ellipse or closed
    // polyline snaps to its centre (Center / GeometricCenter) and also reports it via trackHint for
    // object snap tracking. Accepted via heuristicAccept so any direct feature on the rim (Quadrant,
    // Endpoint, Intersection, etc., class 1) still outranks it.
    const double tolSq = static_cast<double>(tolWorld) * static_cast<double>(tolWorld);
    const auto considerOutlineCenter = [&](const EntityRef& ref, const doc::EntitySnapPoint& sp, Kind k) {
      if (acc.clip.active && !acc.clip.KeepsWorldPoint(sp.p.x, sp.p.y, sp.p.z))
        return;  // a sectioned-away centre is not offered as a snap or a tracking point
      double hx = 0.0;
      double hy = 0.0;
      if (!CenterHeuristicPoint(acc, wx, wy, sp.p.z, &hx, &hy))
        return;
      const size_t i = static_cast<size_t>(ref.index);
      double d2 = std::numeric_limits<double>::infinity();
      // Flat circles and arcs are measured exactly: a sampled outline sits a sagitta inside a big one.
      // Anything tilted falls back to its drawn chords, whose plan projection is what a plan view shows.
      if (ref.kind == EntityKind::Circle && CircleIsFlat(cmd.drawing.userCircleNormals, i)) {
        const CadCircleRecord c = cmd.drawing.circle(i);
        const double d = std::hypot(hx - c.cx, hy - c.cy) - c.r;
        d2 = d * d;
      } else if (const CadArc* a = ref.kind == EntityKind::Arc && i < cmd.drawing.userArcs.size()
                                       ? &cmd.drawing.userArcs[i] : nullptr;
                 a && IsFlatNormal(a->nx, a->ny, a->nz)) {
        if (curveisect::MakeArc(a->cx, a->cy, a->r, a->startRad, a->sweepRad)
                .containsAngle(std::atan2(hy - a->cy, hx - a->cx))) {
          const double d = std::hypot(hx - a->cx, hy - a->cy) - a->r;
          d2 = d * d;
        }
      } else {
        outline.clear();
        doc::CollectEntitySnaps(cmd.drawing, ref, outlineCtx, nullptr, &outline);
        for (const doc::EntitySnapChord& c : outline)
          d2 = std::min(d2, DistSqPointToSegment(hx, hy, c.a.x, c.a.y, c.b.x, c.b.y));
      }
      if (!(d2 <= tolSq))
        return;
      ConsiderSnap(&acc, wx, wy, sp.p.x, sp.p.y, k, d2, tolWorld, sp.p.z, /*heuristicAccept=*/true);
      if (trackHint && d2 <= trackHintDistSq) {
        trackHintDistSq = d2;
        *trackHint = Hit{true, k, sp.p.x, sp.p.y, sp.p.z, false};
      }
    };
    if (snapCtx.features != 0u || snapCtx.chords) {
      doc::ForEachDocumentKind([&](EntityKind kind) {
        const std::vector<EntityAttributes>* attrs = doc::EntityAttrsForKind(cmd.drawing, kind);
        const size_t n = doc::EntityCountForKind(cmd.drawing, kind);
        for (size_t i = 0; i < n; ++i) {
          if (attrs && isolatedOut(*attrs, i))
            continue;
          if (FollowsCursor(cmd, exclude, SelectionTypeForEntityKind(kind), static_cast<int>(i)))
            continue;
          const EntityRef ref{kind, static_cast<int>(i)};
          pts.clear();
          chords.clear();
          doc::CollectEntitySnaps(cmd.drawing, ref, snapCtx, &pts, &chords);
          for (const doc::EntitySnapPoint& sp : pts) {
            Kind k = Kind::Endpoint;
            switch (sp.feature) {
            case F::Endpoint:        k = Kind::Endpoint; break;
            case F::Midpoint:        k = Kind::Midpoint; break;
            case F::Center:          k = Kind::Center; break;
            case F::Quadrant:        k = Kind::Quadrant; break;
            case F::Node:            k = Kind::Node; break;
            case F::GeometricCenter: k = Kind::GeometricCenter; break;
            case F::MarkerCenter:    k = wantSurveyPoint ? Kind::SurveyCenter : Kind::Center; break;
            }
            Consider(&acc, wx, wy, sp.p.x, sp.p.y, k, tolWorld, sp.p.z);
            if (sp.feature == F::Center || sp.feature == F::GeometricCenter)
              considerOutlineCenter(ref, sp, k);
          }
          if (chords.empty())
            continue;
          if (havePerpRef)
            for (const doc::EntitySnapChord& c : chords)
              AppendPerpendicularFromRef(refPx, refPy, wx, wy, c.a.x, c.a.y, c.b.x, c.b.y, tolWorld, &acc, c.a.z,
                                         c.b.z, onlyKind != nullptr);
          if (wantNearest) {  // REQ-443: the one point of the drawn path nearest the cursor
            bool found = false;
            double best = std::numeric_limits<double>::infinity();
            ray3d::Vec3 q{};
            for (const doc::EntitySnapChord& c : chords) {
              if (!c.exact)
                continue;  // a sampled curve's chord runs inside the curve
              const ray3d::Vec3 f = NearestOnChord(acc.ray, wx, wy, c.a, c.b);
              const double d2 = acc.ray ? ray3d::RayPointDistance(*acc.ray, f) * ray3d::RayPointDistance(*acc.ray, f)
                                        : (f.x - wx) * (f.x - wx) + (f.y - wy) * (f.y - wy);
              if (d2 < best) {
                best = d2;
                q = f;
                found = true;
              }
            }
            if (found)
              Consider(&acc, wx, wy, q.x, q.y, Kind::Nearest, tolWorld, q.z);
          }
        }
      });
    }
  }

  if (want(Kind::Connection, cmd.objectSnap3dEnabled)) {
    std::vector<CadBlockWorldConnection> ports;
    for (size_t i = 0; i < cmd.drawing.cadBlockRefs.size(); ++i) {
      if (isolatedOut(cmd.drawing.cadBlockRefAttrs, i) ||
          FollowsCursor(cmd, exclude, SelectedEntity::Type::BlockRef, static_cast<int>(i)))
        continue;
      ports.clear();
      CadBlockCollectWorldConnections(cmd.drawing.blockDefs, cmd.drawing.cadBlockRefs[i], static_cast<int>(i), &ports);
      for (const CadBlockWorldConnection& p : ports)
        Consider(&acc, wx, wy, p.x, p.y, Kind::Connection, tolWorld, p.z, true);
    }
    const auto* routing = cmd.sessionAs<stepengine::PipeRunSession>();
    for (size_t i = 0; i < cmd.drawing.cadPipeRuns.size(); ++i) {
      CadPipeRunEndPort start, end;
      if (isolatedOut(cmd.drawing.cadPipeRunAttrs, i) || (routing && routing->liveIndex == static_cast<int>(i)) ||
          !CadPipeRunEndPorts(cmd.drawing.cadPipeRuns[i], &start, &end))
        continue;
      for (const CadPipeRunEndPort* p : {&start, &end})
        Consider(&acc, wx, wy, p->point.x, p->point.y, Kind::Connection, tolWorld, p->point.z, true);
    }
  }

  // REQ-490 alignments (issue #121 Phase 1): the geometry points a designer snaps to - beginning, end, PC, PT,
  // PI (a point no geometry passes through), curve centre and midpoints - plus Nearest on the true curve.
  // Computed from the exact geometry, never from a tessellation.
  const auto alignmentFollows = [&](const alignment::Alignment& al) {
    return FollowsCursor(cmd, exclude, SelectedEntity::Type::Alignment,
                         static_cast<int>(&al - cmd.drawing.alignments.data()));
  };
  for (const alignment::Alignment& al : cmd.drawing.alignments) {
    if (al.Empty() || alignmentFollows(al))
      continue;
    if (wantEndpoint || wantMidpoint || wantCenter || wantNode) {
      for (const alignment::GeometryPoint& gp : al.GeometryPoints()) {
        using GC = alignment::GeometryPointCode;
        const bool pi = gp.code == GC::TanTan || gp.code == GC::CurvePI || gp.code == GC::SpiralPI;
        if (pi && wantNode)  // REQ-490.2: the PIs are Node points; Endpoint keeps offering them too
          Consider(&acc, wx, wy, gp.point.x, gp.point.y, Kind::Node, tolWorld, 0.0);
        Kind k = Kind::Endpoint;
        if (gp.code == GC::CurveCenter) {
          if (!wantCenter) continue;
          k = Kind::Center;
        } else if (gp.code == GC::LineMidPt || gp.code == GC::CurveMidPt) {
          if (!wantMidpoint) continue;
          k = Kind::Midpoint;
        } else if (!wantEndpoint) {
          continue;
        }
        Consider(&acc, wx, wy, gp.point.x, gp.point.y, k, tolWorld, 0.0);
      }
    }
    if (wantNearest) {
      const alignment::Point2 n = al.GetClosestPoint(wx, wy);
      Consider(&acc, wx, wy, n.x, n.y, Kind::Nearest, tolWorld, 0.0);
    }
    if (wantQuadrant)
      AppendAlignmentQuadrantCandidates(&acc, wx, wy, al, cmd.activeUcs, tolWorld);
  }

  if (wantStation) {
    for (const alignment::Alignment& al : cmd.drawing.alignments) {
      if (al.Empty() || alignmentFollows(al))
        continue;
      const std::vector<double> raws = al.RawStationsForDisplayed(cmd.objectSnapStationDisplayed);
      for (const double raw : raws) {
        const alignment::Point2 p = al.GetPointAtStation(raw);
        Consider(&acc, wx, wy, p.x, p.y, Kind::Station, tolWorld, 0.0);
      }
    }
  }

  // Intersection / apparent intersection (REQ-062). Gathered once and shared: both walk the same
  // near-cursor object list, and the cull is the only thing that keeps a pairwise snap affordable.
  if (wantIntersection || wantApparentIntersection) {
    std::vector<IsectSeg> isectSegs;
    std::vector<IsectConic> isectConics;
    GatherNearCursor(
        cmd, wx, wy, static_cast<double>(tolWorld), acc.ray,
        [&](EntityKind kind, size_t i) {
          const std::vector<EntityAttributes>* attrs = GoSurvey::Document::EntityAttrsForKind(cmd.drawing, kind);
          return (attrs && isolatedOut(*attrs, i)) ||
                 FollowsCursor(cmd, exclude, SelectionTypeForEntityKind(kind), static_cast<int>(i));
        },
        [&](size_t i) { return FollowsCursor(cmd, exclude, SelectedEntity::Type::Alignment, static_cast<int>(i)); },
        &isectSegs, &isectConics);
    if (isectSegs.size() + isectConics.size() >= 2) {
      std::vector<IsectCandidate> cand;
      if (wantIntersection) {
        ComputeTrueIntersections(isectSegs, isectConics, &cand);
        for (const IsectCandidate& c : cand)
          Consider(&acc, wx, wy, c.x, c.y, Kind::Intersection, tolWorld, c.z);
      }
      if (wantApparentIntersection) {
        cand.clear();
        ComputeApparentIntersections(CadViewCamera(cmd), isectSegs, isectConics, &cand);
        for (const IsectCandidate& c : cand)
          Consider(&acc, wx, wy, c.x, c.y, Kind::ApparentIntersection, tolWorld, c.z);
      }
    }
  }

  if (wantSurveyPoint) {
    for (size_t i = 0; i < cmd.drawing.surveyPoints.size(); ++i) {
      if (static_cast<int>(i) == exclude.surveyPointIndex) continue;
      const SurveyPoint& sp = cmd.drawing.surveyPoints[i];
      const double ex = sp.easting;
      const double ey = sp.northing;
      const double ez = sp.elevation;
      // Same size as the drawn marker: annotative markers follow the current annotation scale (D-2026-11-06-a).
      const SurveyPointStyleDefinition* markerStyle = FindSurveyPointStyle(cmd.drawing.surveyPointStyles, sp.styleName);
      const double arm = SurveyPointCrossHalfWorldFromPaper(cmd.drawing.display.surveyPointCrossSpanPlottedInches,
          static_cast<float>(ModelObjectUnitsPerPlottedInch(markerStyle == nullptr || markerStyle->annotative,
              cmd.activeSpaceIndex == kModelSpaceIndex, cmd.drawing.modelUnitsPerPlottedInch, cmd.drawing.annotationScales,
              cmd.currentAnnotationScaleIndex)));
      // Exact centre: needed when the cursor sits on the point node (ALIGN / IMPORT workflows)
      // even if it is not over the plotted X arms.
      Consider(&acc, wx, wy, ex, ey, Kind::SurveyCenter, tolWorld, ez);
      // The X marker's half-span is a fixed plotted size, so at a zoomed-out view it is many
      // apertures wide — so it keeps a "cursor is over the SHAPE" heuristic, with the same
      // orbited-view breakage (issue #372): evaluate it where the ray meets the point's own plane.
      double hx = 0.0;
      double hy = 0.0;
      const bool heur = CenterHeuristicPoint(acc, wx, wy, ez, &hx, &hy);
      const double p2 = MinDistSqToSurveyMarker(hx, hy, ex, ey, arm);
      ConsiderSnap(&acc, wx, wy, ex, ey, Kind::SurveyCenter,
                   p2, tolWorld, ez,
                   /*heuristicAccept=*/heur);  // elevation IS the point's Z (REQ-057)
    }
  }

  // --- 3D Object Snap: B-rep solid snaps (REQ-325/#395, supersedes REQ-313/REQ-301/ADR-045) --------
  //
  // Center on a circular or elliptical solid edge uses the ordinary F3 Center setting.
  // The six 3D Object Snap modes run under the independent F4 master and per-mode flags:
  //
  //   Vertex            its VERTICES               -> Kind::Endpoint, objectSnap3dVertex
  //   Midpoint on edge  its EDGE MIDDLES            -> Kind::Midpoint, objectSnap3dMidpointEdge
  //   Nearest to face   nearest point ON a face,    -> Kind::Face,     objectSnap3dNearestFace
  //                     or along an edge (kept as
  //                     one flag: same "nearest to
  //                     the solid under the cursor"
  //                     claim REQ-301 already made)   Kind::Edge,     objectSnap3dNearestFace
  //   Center of face    a face's centroid           -> Kind::CenterOfFace, objectSnap3dCenterFace
  //   Knot              a NURBS face's knot points  -> Kind::Knot,     objectSnap3dKnot
  //   Perpendicular     foot of the perpendicular   -> Kind::Perpendicular, objectSnap3dPerpendicular
  //                     from a command reference
  //                     onto a PLANAR face
  //
  // The FACE answer needs care. The ray is tested against the cached triangles to decide which face
  // is under the cursor, and the hit is then projected onto that face's ANALYTIC surface — so on a
  // cylinder the point comes back on the cylinder rather than a sagitta short of it, on the chord
  // the tessellator happened to draw (#120: "the resulting point should lie exactly on the selected
  // face"). Face/CenterOfFace/Knot all need a pick ray and are skipped without one: in a plan view
  // with no ray there is no "under the cursor" to resolve, and answering with the work-plane point
  // would be an invention.
  //
  // A pipe run's and a block's solids answer the face kinds only (issue #1624): their seam vertices and
  // edges are artefacts of how the shape is built, and their own ends and ports already snap as points.
  // Of all the faces under the cursor, the nearest one to the viewer answers.
  if (cmd.objectSnap3dEnabled || onlyKind || wantCenter) {
    const bool snap3d = cmd.objectSnap3dEnabled;
    const bool wantSolidVertex = want(Kind::Endpoint, snap3d && cmd.objectSnap3dVertex);
    const bool wantSolidMidpoint = want(Kind::Midpoint, snap3d && cmd.objectSnap3dMidpointEdge);
    const bool wantSolidNearest = want(Kind::Face, snap3d && cmd.objectSnap3dNearestFace) ||
                                  want(Kind::Edge, snap3d && cmd.objectSnap3dNearestFace);
    const bool wantSolidCenterFace = wantCenterOfFace;
    const bool wantSolidKnot = wantKnot;
    const bool pickFaces = acc.ray && (wantSolidNearest || wantSolidCenterFace || have3dPerpRef);
    const ray3d::Vec3 cursor{wx, wy, acc.ray ? acc.ray->origin.z : 0.0};
    double nearestFaceT = std::numeric_limits<double>::max();
    const brep::Solid* nearestSolid = nullptr;
    const brep::Face* nearestFace = nullptr;
    ray3d::Vec3 nearestHit{};
    ray3d::Vec3 solidCenter{};
    double solidCenterDistance = std::numeric_limits<double>::infinity();
    double solidCenterDepth = std::numeric_limits<double>::infinity();
    bool solidCenterFromRim = false;
    const auto considerEdgeCenter = [&](const brep::Solid& solid, const brep::Edge& edge) {
      if (edge.kind != brep::CurveKind::Arc && edge.kind != brep::CurveKind::Ellipse)
        return;
      const auto& center = edge.frame.origin;
      if (acc.clip.active && !acc.clip.KeepsWorldPoint(center.x, center.y, center.z))
        return;
      double distance = CursorDistanceTo(acc.ray, wx, wy, center.x, center.y, center.z);
      const bool fromRim = distance > tolWorld;
      auto target = center;
      if (fromRim) {
        if (!onlyKind || (std::isfinite(solidCenterDistance) && !solidCenterFromRim) ||
            distance > edge.radius + tolWorld)
          return;
        const ray3d::Ray planRay{{wx, wy, center.z + edge.radius + 1.0}, {0.0, 0.0, -1.0}};
        const auto& ray = acc.ray ? *acc.ray : planRay;
        ray3d::Vec3 probe{};
        if (ray3d::RayPlaneIntersect(ray, {center, edge.frame.zAxis}, &probe)) {
          target = brep::ClosestPointOnEdge(solid, edge, probe);
          distance = ray3d::RayPointDistance(ray, target);
        }
        // The plane intersection can miss a rim whose projection is within the aperture,
        // especially on a grazing ray. Fall back to the same edge probe as the Solid edge snap.
        if (distance > tolWorld) {
          target = brep::ClosestPointOnEdge(solid, edge, ClosestRayPointToEdge(ray, solid, edge));
          distance = ray3d::RayPointDistance(ray, target);
        }
        if (acc.clip.active && !acc.clip.KeepsWorldPoint(target.x, target.y, target.z))
          return;
      }
      if (!(distance <= tolWorld))
        return;
      const double depth = acc.ray ? ray3d::Dot(ray3d::Sub(target, acc.ray->origin), acc.ray->dir) : -target.z;
      if (acc.ray && depth < 0.0)
        return;
      // On a coaxial solid the two rims (or their centres) can overlap in the view.
      // Break a distance tie by using the feature closest to the viewer.
      constexpr double kDistanceTie = 1e-9;
      if ((!fromRim && solidCenterFromRim) || distance < solidCenterDistance - kDistanceTie ||
          (std::fabs(distance - solidCenterDistance) <= kDistanceTie && depth < solidCenterDepth)) {
        solidCenter = center;
        solidCenterDistance = distance;
        solidCenterDepth = depth;
        solidCenterFromRim = fromRim;
      }
    };
    const auto considerFaces = [&](const CadSolidPtr& sp) {
      // Reject the whole solid before touching its triangles — see RayNearBounds. Hover runs this
      // every frame, and the walk below is O(triangles).
      if (!RayNearBounds(*acc.ray, brep::ComputeBounds(*sp), static_cast<double>(tolWorld)))
        return;
      const CadSolidTessellation* it = FindSolidTessellation(cmd, sp);
      if (it == nullptr || it->triVerts.empty())
        return;
      ray3d::Vec3 hit{};
      int faceIndex = -1;
      if (!RayHitSolidFace(*acc.ray, it->triVerts, it->triFaceIds, &hit, &faceIndex) || faceIndex < 0 ||
          static_cast<size_t>(faceIndex) >= sp->faces.size())
        return;
      if (acc.clip.active && !acc.clip.KeepsWorldPoint(hit.x, hit.y, hit.z))
        return;
      const double t = ray3d::Dot(ray3d::Sub(hit, acc.ray->origin), acc.ray->dir);
      if (t >= nearestFaceT)
        return;
      nearestFaceT = t;
      nearestSolid = sp.get();
      nearestFace = &sp->faces[static_cast<size_t>(faceIndex)];
      nearestHit = hit;
    };
    if (pickFaces) {
      for (size_t i = 0; i < cmd.blockRefWorldSolids.size(); ++i)
        if (BlockRefWorldSolidVisible(cmd, i))
          considerFaces(cmd.blockRefWorldSolids[i]);
      const auto* routing = cmd.sessionAs<stepengine::PipeRunSession>();
      for (size_t i = 0; i < cmd.pipeRunWorldSolids.size(); ++i) {
        const int owner = i < cmd.pipeRunWorldSolidOwnerIndex.size() ? cmd.pipeRunWorldSolidOwnerIndex[i] : -1;
        if (PipeRunWorldSolidVisible(cmd, i) && !(routing && owner >= 0 && owner == routing->liveIndex))
          considerFaces(cmd.pipeRunWorldSolids[i]);
      }
    }

    for (size_t si = 0; si < cmd.drawing.cadSolids.size(); ++si) {
      if (!SolidVisible(cmd, si))
        continue;  // layer off/frozen or isolated out — invisible and unclickable must not disagree
      if (FollowsCursor(cmd, exclude, SelectedEntity::Type::Solid, static_cast<int>(si)))
        continue;
      const CadSolidPtr& sp = cmd.drawing.cadSolids[si];
      if (!sp)
        continue;

      if (wantCenter || wantSolidVertex || wantSolidMidpoint || wantSolidNearest) {
        if (wantSolidVertex) {
          for (const brep::Vertex& v : sp->vertices)
            Consider(&acc, wx, wy, v.p.x, v.p.y, Kind::Endpoint, tolWorld, v.p.z, true);
        }
        for (const brep::Edge& e : sp->edges) {
          if (wantCenter)
            considerEdgeCenter(*sp, e);
          if (wantSolidMidpoint) {
            const ray3d::Vec3 mid = brep::EdgePointAt(*sp, e, 0.5);
            Consider(&acc, wx, wy, mid.x, mid.y, Kind::Midpoint, tolWorld, mid.z, true);
          }
          if (wantSolidNearest) {
            // Measured from the cursor RAY where there is one, so an orbited view snaps to the edge
            // the user is pointing at rather than to whatever passes under the same plan XY.
            //
            // With no ray — a plan view — the probe is the cursor at the datum, and the answer is
            // still a point ON the edge; `ConsiderSnap` then ranks it by plan XY distance, which is
            // what plan view does for every other kind. For the horizontal and vertical edges every
            // primitive is mostly made of, that lands on the same point a proper 2D projection
            // would; on a slanted edge it can favour the lower end, which is a bias in WHICH point
            // of the edge is offered, never in whether the point is on it.
            const ray3d::Vec3 probe = acc.ray ? ClosestRayPointToEdge(*acc.ray, *sp, e) : cursor;
            const ray3d::Vec3 on = brep::ClosestPointOnEdge(*sp, e, probe);
            Consider(&acc, wx, wy, on.x, on.y, Kind::Edge, tolWorld, on.z, true);
          }
        }
      }

      if (pickFaces)
        considerFaces(sp);

      if (wantSolidKnot && acc.ray && RayNearBounds(*acc.ray, brep::ComputeBounds(*sp), static_cast<double>(tolWorld))) {
        for (const brep::Face& face : sp->faces) {
          if (face.surface.kind != brep::SurfaceKind::Nurbs)
            continue;
          const nurbs::Patch& patch = face.surface.patch;
          auto distinctKnots = [](const std::vector<double>& knots, double lo, double hi) {
            std::vector<double> out;
            for (double k : knots) {
              if (k < lo - 1e-9 || k > hi + 1e-9)
                continue;
              if (out.empty() || std::fabs(out.back() - k) > 1e-9)
                out.push_back(k);
            }
            return out;
          };
          const std::vector<double> us = distinctKnots(patch.knotsU, face.uStart, face.uEnd);
          const std::vector<double> vs = distinctKnots(patch.knotsV, face.vStart, face.vEnd);
          for (double u : us) {
            for (double v : vs) {
              const ray3d::Vec3 p = nurbs::Evaluate(patch, u, v);
              Consider(&acc, wx, wy, p.x, p.y, Kind::Knot, tolWorld, p.z, true);
            }
          }
        }
      }
    }

    if (std::isfinite(solidCenterDistance)) {
      ConsiderSnap(&acc, wx, wy, solidCenter.x, solidCenter.y, Kind::Center,
                   solidCenterDistance * solidCenterDistance, tolWorld, solidCenter.z, solidCenterFromRim, true);
    }

    if (nearestFace) {
      const brep::Face& face = *nearestFace;
      if (wantSolidNearest) {
        // The triangle told us WHICH face; the surface tells us WHERE on it.
        const ray3d::Vec3 exact = brep::ClosestPointOnSurface(face.surface, nearestHit);
        Consider(&acc, wx, wy, exact.x, exact.y, Kind::Face, tolWorld, exact.z, true);
      }
      if (wantSolidCenterFace) {
        ray3d::Vec3 c{};
        if (face.surface.kind == brep::SurfaceKind::Plane) {
          c = brep::PlanarFaceCentroid(*nearestSolid, face);
        } else {
          // Curved (and Nurbs) faces: the parameter-domain midpoint, NOT an area-weighted
          // triangle centroid. A full-revolution face (e.g. a cylinder's whole lateral
          // surface) is rotationally symmetric about its axis, so a triangle-area centroid
          // averages to a point ON THE AXIS — a degenerate input to `ClosestPointOnSurface`,
          // which for a Cylinder/Cone returns that axis point UNPROJECTED (there is no single
          // nearest point on the surface from the axis itself), landing the glyph nowhere
          // near the visible face. `CurvedFaceMidpoint` evaluates the surface directly at its
          // own (u, v) midpoint instead, which has no such degeneracy.
          c = brep::CurvedFaceMidpoint(face);
        }
        // heuristicAccept: the cursor ray already hit THIS face (that is what put us inside
        // this block), so — matching AutoCAD, and the same "cursor anywhere over the shape"
        // treatment a survey point's marker gets (issue #372) — Center of face is offered
        // no matter where on the face the cursor sits, not only when it happens to land within
        // the ordinary aperture of the centroid itself. pickDistSq=0 always clears the
        // tolerance test; ranking against other candidates still uses the true ray distance to
        // the centroid, so a genuinely closer Endpoint/Edge on the same face still wins.
        ConsiderSnap(&acc, wx, wy, c.x, c.y, Kind::CenterOfFace, 0.0, tolWorld, c.z,
                     /*heuristicAccept=*/true, /*solid=*/true);
      }
      if (have3dPerpRef && face.surface.kind == brep::SurfaceKind::Plane) {
        // A true 90-degree foot only exists for a planar feature; curved faces have no single
        // well-defined "perpendicular" point in general, matching AutoCAD's own 3D Perpendicular.
        const ray3d::Vec3 refW{refPx, refPy, 0.0};
        const ray3d::Vec3 foot = brep::ClosestPointOnSurface(face.surface, refW);
        Consider(&acc, wx, wy, foot.x, foot.y, Kind::Perpendicular, tolWorld, foot.z, true);
      }
    }
  }

  if (wantSurface) {
    double z = 0.0;
    if (SurfaceSnapElevation(cmd, wx, wy, &z))
      Consider(&acc, wx, wy, wx, wy, Kind::Surface, tolWorld, z);
  }

  if (wantPointCloud) {
    // The nearest REAL point of any visible point cloud within the aperture — REQ-348. Reuses the
    // same octree ray-cylinder culling REQ-347's EXTRACTCENTERLINE hover query already uses
    // (`pointcloud::SelectLodLeavesInCylinder`), just at the snap tolerance instead of the
    // centerline search radius, and the same cache-once-per-cloud handle
    // (`GetOrOpenPointCloudCache`) so a hovering cursor does not reopen a `.gscloud` file's
    // header/octree every frame. Leaf SELECTION reads only `pc->octree`, which is already resident
    // in memory (`CadPointCloud::octree`) — no disk IO happens at all unless a candidate leaf is
    // actually found near the cursor.
    constexpr int kMaxSnapProbeLeaves = 8;
    const pointcloud::Slice& slice = cmd.pointCloudDisplay.slice;
    for (size_t pci = 0; pci < cmd.drawing.cadPointClouds.size(); ++pci) {
      if (!PointCloudVisible(cmd, pci))
        continue;
      const std::shared_ptr<const CadPointCloud>& pc = cmd.drawing.cadPointClouds[pci];
      if (!pc)
        continue;
      bool found = false;
      double bestPx = 0.0, bestPy = 0.0, bestPz = 0.0;
      bool searchedRealDensity = false;
      if (pc->hasOutOfCoreCache()) {
        std::vector<std::int32_t> leaves;
        bool placementUnusable = false;
        const pointcloud::Placement& place = pc->placement;
        if (acc.ray || !place.isIdentity()) {
          // The octree is in cache coordinates (issue #1700): the probe line goes into them through
          // the cloud's placement. A placed cloud seen in plan is probed down the vertical line
          // through the cursor, so the leaves nearest a viewer looking down come first.
          double o[3] = {wx, wy, 0.0}, d[3] = {0.0, 0.0, -1.0};
          if (acc.ray) {
            o[0] = acc.ray->origin.x; o[1] = acc.ray->origin.y; o[2] = acc.ray->origin.z;
            d[0] = acc.ray->dir.x; d[1] = acc.ray->dir.y; d[2] = acc.ray->dir.z;
          }
          double radius = static_cast<double>(tolWorld);
          bool ok = true;
          if (!place.isIdentity()) {
            double co[3], cd[3];
            const double sc = place.scale();
            ok = place.toCache(o[0], o[1], o[2], co) && place.directionToCache(d[0], d[1], d[2], cd) && sc > 0.0;
            if (ok) {
              const double dl = std::sqrt(cd[0] * cd[0] + cd[1] * cd[1] + cd[2] * cd[2]);
              for (int k = 0; k < 3; ++k) {
                o[k] = co[k];
                d[k] = dl > 0.0 ? cd[k] / dl : cd[k];
              }
              radius /= sc;
            }
          }
          if (ok) {
            const std::vector<pointcloud::CylinderLodLeaf> cl = pointcloud::SelectLeavesInSlice(
                pc->octree, place, slice, o, d, radius, kMaxSnapProbeLeaves);
            for (const pointcloud::CylinderLodLeaf& l : cl)
              leaves.push_back(l.leafNodeIndex);
          } else {
            placementUnusable = true;  // search the placed preview below instead
          }
        } else {
          // Plan view has no ray (REQ-058 parity) — cull by XY footprint alone, at any Z, which is
          // the only tolerance a plan cursor can express.
          for (int ni = 0; ni < static_cast<int>(pc->octree.nodes.size()); ++ni) {
            const pointcloud::Node& n = pc->octree.nodes[static_cast<size_t>(ni)];
            if (!n.isLeaf() || n.pointCount == 0)  // empty: clipped away
              continue;
            if (n.bounds.maxX < wx - tolWorld || n.bounds.minX > wx + tolWorld ||
                n.bounds.maxY < wy - tolWorld || n.bounds.minY > wy + tolWorld)
              continue;
            if (!slice.meets(n.bounds, place))
              continue;
            leaves.push_back(ni);
            if (static_cast<int>(leaves.size()) >= kMaxSnapProbeLeaves)
              break;
          }
        }
        if (placementUnusable) {
          // leave searchedRealDensity false: the preview is searched
        } else if (leaves.empty()) {
          searchedRealDensity = true;  // definitive: no candidate leaf near the cursor at all
        } else {
          const pointcloudcache::OpenCache* cache =
              GetOrOpenPointCloudCache(cmd, static_cast<int>(pci));
          if (cache) {
            searchedRealDensity = true;
            std::vector<double> leafXyz;
            std::vector<float> leafColors, leafIntensity;
            double bestD2 = 1.e300;
            for (std::int32_t leaf : leaves) {
              leafXyz.clear();
              leafColors.clear();
              leafIntensity.clear();
              if (!pointcloudcache::ReadLeafPoints(*cache, leaf, leafXyz, leafColors, leafIntensity))
                continue;
              place.mapToDrawing(leafXyz);  // cache coordinates to the drawing (issue #1700)
              for (size_t i = 0; i + 2 < leafXyz.size(); i += 3) {
                double d2;
                if (acc.ray) {
                  const double d = ray3d::RayPointDistance(
                      *acc.ray, ray3d::Vec3{leafXyz[i], leafXyz[i + 1], leafXyz[i + 2]});
                  d2 = d * d;
                } else {
                  const double dx = leafXyz[i] - wx, dy = leafXyz[i + 1] - wy;
                  d2 = dx * dx + dy * dy;
                }
                if (d2 < bestD2 && slice.shows({leafXyz[i], leafXyz[i + 1], leafXyz[i + 2]})) {
                  bestD2 = d2;
                  found = true;
                  bestPx = leafXyz[i];
                  bestPy = leafXyz[i + 1];
                  bestPz = leafXyz[i + 2];
                }
              }
            }
          }
          // else: cache open failed — searchedRealDensity stays false, fall through to the bounded
          // preview sample below (rare: a missing/corrupt cache file).
        }
      }
      if (!searchedRealDensity) {
        // Cache-less (small, in-memory-only) cloud, or a failed cache open: the bounded REQ-171
        // preview sample already resident.
        const std::vector<double>& P = pc->pointsXyz;
        double bestD2 = 1.e300;
        for (size_t i = 0; i + 2 < P.size(); i += 3) {
          double d2;
          if (acc.ray) {
            const double d = ray3d::RayPointDistance(*acc.ray, ray3d::Vec3{P[i], P[i + 1], P[i + 2]});
            d2 = d * d;
          } else {
            const double dx = P[i] - wx, dy = P[i + 1] - wy;
            d2 = dx * dx + dy * dy;
          }
          if (d2 < bestD2 && slice.shows({P[i], P[i + 1], P[i + 2]})) {
            bestD2 = d2;
            found = true;
            bestPx = P[i];
            bestPy = P[i + 1];
            bestPz = P[i + 2];
          }
        }
      }
      if (found)
        Consider(&acc, wx, wy, bestPx, bestPy, Kind::PointCloud, tolWorld, bestPz);
    }
  }

  // --- PDF underlay snap points ---
  if (cmd.objectSnapEnabled) {
    for (const PdfAttachment& att : cmd.drawing.pdfAttachments) {
      if (!att.snapEnabled || !att.snapData)
        continue;
      const PdfAttachment::SnapData& sd = *att.snapData;
      const double sc   = att.scale;

      // A PDF-space point to local (drawing) space, and the cursor back to the page, through the
      // underlay's one placement mapping (mirror included).
      auto pdfToLocal = [&](double px, double py, double* lx, double* ly) { PdfPageToWorld(att, px, py, lx, ly); };
      double pdfCurXd = 0.0, pdfCurYd = 0.0;
      PdfWorldToPage(att, wx, wy, &pdfCurXd, &pdfCurYd);
      const double pdfCurX   = pdfCurXd;
      const double pdfCurY   = pdfCurYd;
      const double pdfTol    = (sc > 1e-9) ? static_cast<double>(static_cast<double>(tolWorld) / sc) : 0.0;

      // ---- Calm snap (REQ-391): same SnapPoints + SnapIndex path as the PDF viewer ----
      const bool useCalmSnap = sd.snapCalmIndex.Size() > 0 && pdfTol > 0.0;
      const double calmMerge  = 0.6 * pdfTol;
      if (useCalmSnap && (wantEndpoint || wantCenter)) {
        const bool linesOk   = att.snapLines && wantEndpoint;
        const bool circlesOk = att.snapCircles && wantCenter;
        if (linesOk || circlesOk) {
          pdfview::SnapIndex::Pt hit{};
          float weight = 0.f;
          if (sd.snapCalmIndex.Nearest(static_cast<float>(pdfCurX), static_cast<float>(pdfCurY),
                                         static_cast<float>(pdfTol), hit, static_cast<float>(calmMerge), &weight, linesOk, circlesOk)) {
            double lx = 0.0, ly = 0.0;
            pdfToLocal(hit.first, hit.second, &lx, &ly);
            if (weight >= 3.5 && circlesOk)
              Consider(&acc, wx, wy, lx, ly, Kind::Center, tolWorld);
            else if (linesOk)
              Consider(&acc, wx, wy, lx, ly, Kind::Endpoint, tolWorld);
          }
        }
      } else {
      // ---- Endpoint snap via spatial grid (legacy attachments without calm index) ----
      if (att.snapLines && wantEndpoint) {
        // Visibility-mask check: returns true if pdfX,pdfY is inside or
        // adjacent to a cell marked as having visible foreground content.
        // This filters out snap endpoints that land in visually blank areas
        // (construction lines extending past viewport, etc.).
        const bool hasMask = !sd.snapVisMask.empty();
        constexpr int MW = PdfAttachment::kVisMaskW;
        constexpr int MH = PdfAttachment::kVisMaskH;
        auto visOk = [&](double pdfX, double pdfY) -> bool {
          if (!hasMask || att.pageWidthPts <= 0.0 || att.pageHeightPts <= 0.0)
            return true;
          // Map PDF coords (y-up, origin BL) to mask coords (row 0 = top of page).
          const int cx = std::clamp(static_cast<int>(pdfX / att.pageWidthPts  * MW), 0, MW - 1);
          const int cy = std::clamp(static_cast<int>((1.0 - pdfY / att.pageHeightPts) * MH), 0, MH - 1);
          auto cellForeground = [&](int mx, int my) -> bool {
            if (mx < 0 || mx >= MW || my < 0 || my >= MH)
              return false;
            return sd.snapVisMask[static_cast<size_t>(my) * MW + static_cast<size_t>(mx)] != 0;
          };
          if (cellForeground(cx, cy))
            return true;
          // Vector endpoints and the 256² raster mask can disagree by a few cells when strokes are
          // thin, anti-aliased, or the point sits inside a ring (circle centre). Search a small
          // neighbourhood before rejecting a path-derived endpoint.
          for (int dy = -2; dy <= 2; ++dy) {
            for (int dx = -2; dx <= 2; ++dx) {
              if (dx == 0 && dy == 0)
                continue;
              if (cellForeground(cx + dx, cy + dy))
                return true;
            }
          }
          return false;
        };

        const auto& grid = sd.snapEndptGrid;
        if (grid.cols > 0 && !grid.pts.empty()) {
          // Enumerate all cells that overlap [cursor ± pdfTol].
          const int col0 = std::max(0, static_cast<int>(
              (pdfCurX - pdfTol - grid.originX) / grid.cellW));
          const int col1 = std::min(grid.cols - 1, static_cast<int>(
              (pdfCurX + pdfTol - grid.originX) / grid.cellW));
          const int row0 = std::max(0, static_cast<int>(
              (pdfCurY - pdfTol - grid.originY) / grid.cellH));
          const int row1 = std::min(grid.rows - 1, static_cast<int>(
              (pdfCurY + pdfTol - grid.originY) / grid.cellH));
          for (int gr = row0; gr <= row1; ++gr) {
            for (int gc = col0; gc <= col1; ++gc) {
              const size_t cellIdx = static_cast<size_t>(gr * grid.cols + gc);
              const uint32_t start = grid.offsets[cellIdx];
              const uint32_t end   = grid.offsets[cellIdx + 1];
              for (uint32_t k = start; k < end; ++k) {
                const double epdfX = grid.pts[static_cast<size_t>(k) * 2];
                const double epdfY = grid.pts[static_cast<size_t>(k) * 2 + 1];
                if (!visOk(epdfX, epdfY)) continue; // blank area → skip
                double lx = 0.0, ly = 0.0;
                pdfToLocal(epdfX, epdfY, &lx, &ly);
                Consider(&acc, wx, wy, lx, ly, Kind::Endpoint, tolWorld);
              }
            }
          }
        } else {
          // Fallback: linear scan for attachments built without the grid
          // (e.g. loaded from an older saved file or extremely small drawings).
          const auto& SL = sd.snapLinesFlat;
          for (size_t i = 0; i + 3 < SL.size(); i += 4) {
            double lx0 = 0.0, ly0 = 0.0, lx1 = 0.0, ly1 = 0.0;
            pdfToLocal(SL[i],     SL[i + 1], &lx0, &ly0);
            pdfToLocal(SL[i + 2], SL[i + 3], &lx1, &ly1);
            Consider(&acc, wx, wy, lx0, ly0, Kind::Endpoint, tolWorld);
            Consider(&acc, wx, wy, lx1, ly1, Kind::Endpoint, tolWorld);
          }
        }
      }

      // ---- Midpoint snap (snapLinesFlat with PDF-space bbox pre-filter) ----
      if (att.snapLines && wantMidpoint) {
        const auto& SL = sd.snapLinesFlat;
        for (size_t i = 0; i + 3 < SL.size(); i += 4) {
          // Cheap PDF-space bbox reject — avoids pdfToLocal for distant lines.
          const double bxMin = std::min(SL[i], SL[i + 2]);
          const double bxMax = std::max(SL[i], SL[i + 2]);
          const double byMin = std::min(SL[i + 1], SL[i + 3]);
          const double byMax = std::max(SL[i + 1], SL[i + 3]);
          if (pdfCurX < bxMin - pdfTol || pdfCurX > bxMax + pdfTol ||
              pdfCurY < byMin - pdfTol || pdfCurY > byMax + pdfTol)
            continue;
          double lx0 = 0.0, ly0 = 0.0, lx1 = 0.0, ly1 = 0.0;
          pdfToLocal(SL[i],     SL[i + 1], &lx0, &ly0);
          pdfToLocal(SL[i + 2], SL[i + 3], &lx1, &ly1);
          Consider(&acc, wx, wy, 0.5 * (lx0 + lx1), 0.5 * (ly0 + ly1),
                   Kind::Midpoint, tolWorld);
        }
      }

      // ---- Perpendicular snap (same pre-filter approach) -------------------
      if (att.snapLines && havePerpRef) {
        const auto& SL = sd.snapLinesFlat;
        for (size_t i = 0; i + 3 < SL.size(); i += 4) {
          const double bxMin = std::min(SL[i], SL[i + 2]);
          const double bxMax = std::max(SL[i], SL[i + 2]);
          const double byMin = std::min(SL[i + 1], SL[i + 3]);
          const double byMax = std::max(SL[i + 1], SL[i + 3]);
          if (pdfCurX < bxMin - pdfTol || pdfCurX > bxMax + pdfTol ||
              pdfCurY < byMin - pdfTol || pdfCurY > byMax + pdfTol)
            continue;
          double lx0 = 0.0, ly0 = 0.0, lx1 = 0.0, ly1 = 0.0;
          pdfToLocal(SL[i],     SL[i + 1], &lx0, &ly0);
          pdfToLocal(SL[i + 2], SL[i + 3], &lx1, &ly1);
          AppendPerpendicularFromRef(refPx, refPy, wx, wy, lx0, ly0, lx1, ly1, tolWorld, &acc, 0.0, 0.0,
                                     onlyKind != nullptr);
        }
      }

      // ---- Circle center snap ---------------------------------------------
      if (att.snapCircles && wantCenter) {
        const auto& SC = sd.snapCirclesCxCyR;
        for (size_t i = 0; i + 2 < SC.size(); i += 3) {
          double lcx = 0.0, lcy = 0.0;
          pdfToLocal(SC[i], SC[i + 1], &lcx, &lcy);
          Consider(&acc, wx, wy, lcx, lcy, Kind::Center, tolWorld, 0.0);
        }
      }
      } // !useCalmSnap

      // ---- Text insertion-point snap --------------------------------------
      // NOTE: Text positions are intentionally NOT emitted here.
      // Firing them as Kind::Endpoint causes the snap to trigger at text-label
      // baselines scattered across the PDF (room numbers, dimensions, callouts),
      // which appear as "snap on nothing" to the user.  Text snap positions
      // are stored so the feature can be surfaced later via a dedicated
      // Insert/Node snap type without polluting general endpoint snap.
    }
  }

  return acc.best;
}

bool CommandHasPerpendicularSnapReference(const AppCommandState& cmd, bool commandActive, bool ignoreToggle) {
  if (!commandActive || (!ignoreToggle && !cmd.objectSnapPerpendicular))
    return false;
  double rx = 0.0;
  double ry = 0.0;
  return PerpendicularReference(cmd, &rx, &ry);
}

std::optional<ray3d::Vec3> SurveyLabelGripPosition(const AppCommandState& cmd, int pointIndex,
    const GripSnapView& view, int* labelIndex) {
  const auto& drawing = cmd.drawing;
  if (pointIndex < 0 || static_cast<size_t>(pointIndex) >= drawing.surveyPoints.size() ||
      view.width <= 0 || view.height <= 0) return std::nullopt;
  const auto& point = drawing.surveyPoints[static_cast<size_t>(pointIndex)];
  const auto* pointLayer = FindDrawingLayerRowCi(cmd, point.layer);
  if ((pointLayer && (!pointLayer->on || pointLayer->frozen)) || point.labelSuppressed ||
      !SurveyPointLabelVisible(point, drawing.surveyPointStyles) ||
      !SurveyPointNamedLabelVisible(point, drawing.surveyPointLabelStyles)) return std::nullopt;
  const int index = FindSurveyLabelAnnIndex(cmd, point);
  if (index < 0) return std::nullopt;
  if (static_cast<size_t>(index) < drawing.cadAnnotationAttrs.size()) {
    const auto& attrs = drawing.cadAnnotationAttrs[static_cast<size_t>(index)];
    const auto* layer = FindDrawingLayerRowCi(cmd, attrs.layer);
    if (CadEntityIdHidden(&cmd.hiddenEntityIds, attrs.id) ||
        (layer && (!layer->on || layer->frozen || layer->locked))) return std::nullopt;
  }
  if (labelIndex) *labelIndex = index;
  float markerX = 0, markerY = 0;
  view.camera.WorldToScreen(point.easting, point.northing, point.elevation, view.width, view.height, &markerX, &markerY);
  const auto& label = drawing.cadAnnotations[static_cast<size_t>(index)];
  if (label.surveyLabelHasUserOffset) {
    const ray3d::Vec3 anchor{label.boxMinX, .5 * (label.boxMinY + label.boxMaxY), label.insZ};
    double anchorX = 0, anchorY = 0;
    view.camera.WorldToScreen(anchor.x, anchor.y, anchor.z, view.width, view.height, &anchorX, &anchorY);
    if (std::hypot(anchorX - markerX, anchorY - markerY) >= 14) return anchor;
  }
  const auto ray = view.camera.ScreenRay(markerX, markerY - 15, view.width, view.height);
  ray3d::Vec3 grip;
  // Intersect the screen-offset ray with the view plane through the marker. This remains defined
  // in side views and projects back to the square at the same depth as the marker.
  if (!ray3d::RayPlaneIntersect(ray, {{point.easting, point.northing, point.elevation}, view.camera.ForwardWorld()}, &grip))
    return std::nullopt;
  return grip;
}

Hit FindGripSnap(double wx, double wy, const AppCommandState& cmd, double tolWorld, SnapExclude exclude,
                 const GripSnapView* view) {
  SnapPickAccum acc{};
  const double tol2 = static_cast<double>(tolWorld) * static_cast<double>(tolWorld);

  /// \param gz the grip's own elevation (REQ-058). Grip snap outranks every geometry snap
  ///        (Priority(Grip) == 4), so a grip reported at Z 0 does not merely miss — it WINS over
  ///        a correct endpoint candidate and drags the commit down to the datum.
  auto gripCandidate = [&](double gx, double gy, double gz) {
    const double dx = gx - wx;
    const double dy = gy - wy;
    if (dx * dx + dy * dy <= tol2)
      ConsiderSnap(&acc, wx, wy, gx, gy, Kind::Grip, 0.0, tolWorld, gz);
  };

  // CAD entity grips
  for (const SelectedEntity& sel : cmd.selection) {
    // The moving entity must not snap its own live grip back to the preceding mouse frame; that
    // turns a drag into a sticky cursor. Other selected entities' grips remain valid targets.
    if (FollowsCursor(cmd, exclude, sel.type, sel.index)) continue;
    if (sel.type == SelectedEntity::Type::LineSeg) {
      const size_t li = static_cast<size_t>(sel.index);
      if (li < cmd.drawing.lineCount()) {
        const CadLineRecord ln = cmd.drawing.line(li);
        gripCandidate(ln.x0, ln.y0, ln.z0);
        gripCandidate(ln.x1, ln.y1, ln.z1);
      }
    } else if (sel.type == SelectedEntity::Type::Circle) {
      const size_t ci = static_cast<size_t>(sel.index);
      if (ci < cmd.drawing.circleCount()) {
        const CadCircleRecord c = cmd.drawing.circle(ci);
        gripCandidate(c.cx, c.cy, c.cz);
        if (CircleHasRadiusGrip(cmd, ci)) {
          for (int q = 1; q <= 4; ++q) {  // issue #1624: quadrant grips
            double gx = 0.0, gy = 0.0;
            CadCircleGripPoint(c.cx, c.cy, c.r, q, &gx, &gy);
            gripCandidate(gx, gy, c.cz);
          }
        }
      }
    } else if (sel.type == SelectedEntity::Type::Polyline) {
      const int np = static_cast<int>(cmd.drawing.userPolylineOffsets.size() > 0 ? cmd.drawing.userPolylineOffsets.size() - 1 : 0);
      if (sel.index >= 0 && sel.index < np) {
        const int startV = cmd.drawing.userPolylineOffsets[static_cast<size_t>(sel.index)];
        const int endV   = cmd.drawing.userPolylineOffsets[static_cast<size_t>(sel.index + 1)];
        for (int vi = 0; vi < endV - startV; ++vi) {
          const size_t xIdx = static_cast<size_t>(startV + vi);
          if (xIdx >= cmd.drawing.vertexCount()) break;
          const CadPolyVertex v = cmd.drawing.vertex(xIdx);
          gripCandidate(v.x, v.y, v.z);
        }
        CadForEachPolylineEdgeMidGrip(cmd, sel.index, [&](int, double x, double y, double z) { gripCandidate(x, y, z); });
      }
    } else if (sel.type == SelectedEntity::Type::Arc) {
      if (sel.index >= 0 && static_cast<size_t>(sel.index) < cmd.drawing.userArcs.size()) {
        ray3d::Vec3 points[3];
        ArcGripPoints(cmd.drawing.userArcs[static_cast<size_t>(sel.index)], points);
        for (const ray3d::Vec3& p : points)
          gripCandidate(p.x, p.y, p.z);
      }
    } else if (sel.type == SelectedEntity::Type::Ellipse) {
      if (sel.index >= 0 && static_cast<size_t>(sel.index) < cmd.drawing.userEllipses.size()) {
        const CadEllipse& el = cmd.drawing.userEllipses[static_cast<size_t>(sel.index)];
        const double perpX = -static_cast<double>(el.majVy), perpY = static_cast<double>(el.majVx);
        gripCandidate(el.cx, el.cy, el.z);
        gripCandidate(el.cx + el.majVx,            el.cy + el.majVy,            el.z);
        gripCandidate(el.cx + perpX * el.ratio,     el.cy + perpY * el.ratio,    el.z);
      }
    } else if (sel.type == SelectedEntity::Type::Annotation) {
      if (cmd.mtextGripMoveActive && sel.index == cmd.mtextGripAnnotationIndex) continue;
      if (sel.index >= 0 && static_cast<size_t>(sel.index) < cmd.drawing.cadAnnotations.size()) {
        const CadAnnotation& a = cmd.drawing.cadAnnotations[static_cast<size_t>(sel.index)];
        if (a.kind == CadAnnotation::Kind::Text || a.kind == CadAnnotation::Kind::Mtext) {
          if (a.kind == CadAnnotation::Kind::Mtext && a.surveyPointLabelForId >= 0) continue;
          double x = a.insX, y = a.insY;
          if (a.kind == CadAnnotation::Kind::Mtext) CadMtextInsertionFromBox(a, &x, &y);
          const ray3d::Vec3 q = CadAnnotationPlaneToLocal(a, x, y);
          gripCandidate(q.x, q.y, q.z);
        }
      }
    }
  }

  // Survey point grips (selected survey points)
  for (const int idx : cmd.selectedSurveyPointIndices) {
    if (idx == exclude.surveyPointIndex) continue;
    if (idx >= 0 && static_cast<size_t>(idx) < cmd.drawing.surveyPoints.size())
      gripCandidate(cmd.drawing.surveyPoints[static_cast<size_t>(idx)].easting,
                    cmd.drawing.surveyPoints[static_cast<size_t>(idx)].northing,
                    cmd.drawing.surveyPoints[static_cast<size_t>(idx)].elevation);  // elevation IS Z (REQ-057)
  }

  if (view && view->width > 0 && view->height > 0 && view->camera.orthoHalfH > 0) {
    const auto screenDistance = [&](double x, double y, double z) {
      double sx = 0, sy = 0;
      view->camera.WorldToScreen(x, y, z, view->width, view->height, &sx, &sy);
      return std::hypot(sx - view->cursorX, sy - view->cursorY);
    };
    double nearest = static_cast<double>(tolWorld) * view->height / (2.0 * view->camera.orthoHalfH);
    if (acc.best.valid) nearest = std::min(nearest, screenDistance(acc.best.x, acc.best.y, acc.best.z));
    for (int index : cmd.selectedSurveyPointIndices) {
      if (index == exclude.surveyPointIndex) continue;
      int annotation = -1;
      const auto grip = SurveyLabelGripPosition(cmd, index, *view, &annotation);
      if (!grip || (exclude.valid && exclude.type == SelectedEntity::Type::Annotation && exclude.index == annotation))
        continue;
      const double distance = screenDistance(grip->x, grip->y, grip->z);
      if (distance <= nearest) {
        nearest = distance;
        acc.best = {true, Kind::Grip, grip->x, grip->y, grip->z};
      }
    }
  }
  return acc.best;
}

TrackingHit FindTrackingAlignment(double wx, double wy, const std::vector<ray3d::Vec3>& points, double tolWorld,
                                  const AppCommandState* cmd) {
  TrackingHit hit;
  double bestH = tolWorld;  // a horizontal path is measured across Y, a vertical one across X
  double bestV = tolWorld;
  for (size_t i = 0; i < points.size(); ++i) {
    const double dy = std::abs(wy - points[i].y);
    if (dy <= bestH) {
      bestH = dy;
      hit.horizontalFrom = static_cast<int>(i);
    }
    const double dx = std::abs(wx - points[i].x);
    if (dx <= bestV) {
      bestV = dx;
      hit.verticalFrom = static_cast<int>(i);
    }
  }
  if (hit.horizontalFrom < 0 && hit.verticalFrom < 0)
    return hit;
  hit.valid = true;
  const ray3d::Vec3* h = hit.horizontalFrom >= 0 ? &points[static_cast<size_t>(hit.horizontalFrom)] : nullptr;
  const ray3d::Vec3* v = hit.verticalFrom >= 0 ? &points[static_cast<size_t>(hit.verticalFrom)] : nullptr;
  hit.x = v ? v->x : wx;
  hit.y = h ? h->y : wy;
  hit.z = h ? h->z : v->z;
  if (!cmd || (h && v) || !cmd->objectSnapEnabled)
    return hit;  // two paths already pin the point where they cross

  // Every candidate is ranked from the cursor's own place on the path, not from the last one taken.
  const double px = hit.x;
  const double py = hit.y;
  const double pz = hit.z;
  const SectionClipPlane clip = cmd->activeSpaceIndex < 0 ? CadActiveSectionClip(*cmd) : SectionClipPlane{};
  double best = tolWorld;
  const auto take = [&](double x, double y, double z, Kind k) {
    const double d = std::hypot(x - px, y - py);
    if (d > best || (clip.active && !clip.KeepsWorldPoint(x, y, z)))
      return;
    best = d;
    hit.onFeature = true;
    hit.kind = k;
    hit.x = x;
    hit.y = y;
    hit.z = z;
  };
  double refX = 0.0;
  double refY = 0.0;
  if (cmd->objectSnapPerpendicular && PerpendicularReference(*cmd, &refX, &refY))
    take(h ? refX : px, h ? py : refY, pz, Kind::Perpendicular);
  if (cmd->objectSnapIntersection) {
    std::vector<IsectSeg> segs;
    std::vector<IsectConic> conics;
    GatherNearCursor(
        *cmd, px, py, tolWorld, nullptr,
        [&](EntityKind kind, size_t i) {
          const std::vector<EntityAttributes>* attrs = GoSurvey::Document::EntityAttrsForKind(cmd->drawing, kind);
          return (!cmd->hiddenEntityIds.empty() && attrs && i < attrs->size() &&
                  CadEntityIdHidden(&cmd->hiddenEntityIds, (*attrs)[i].id)) ||
                 FollowsCursor(*cmd, {}, SelectionTypeForEntityKind(kind), static_cast<int>(i));
        },
        [&](size_t i) { return FollowsCursor(*cmd, {}, SelectedEntity::Type::Alignment, static_cast<int>(i)); },
        &segs, &conics);
    // The stretch of the path the cursor can reach; its crossings are the candidates.
    const curveisect::Seg path = h ? curveisect::Seg{{px - tolWorld, py}, {px + tolWorld, py}}
                                   : curveisect::Seg{{px, py - tolWorld}, {px, py + tolWorld}};
    std::vector<curveisect::Hit2> crossings;
    for (const IsectSeg& s : segs) {
      crossings.clear();
      curveisect::IntersectSegSeg(path, s.xy(), &crossings);
      for (const curveisect::Hit2& c : crossings)
        take(c.p.x, c.p.y, s.zAt(c.tB), Kind::Intersection);
    }
    for (const IsectConic& k : conics) {
      crossings.clear();
      curveisect::IntersectSegConic(path, k.k, &crossings);
      for (const curveisect::Hit2& c : crossings)
        take(c.p.x, c.p.y, k.z, Kind::Intersection);
    }
  }
  return hit;
}

} // namespace CadSnap

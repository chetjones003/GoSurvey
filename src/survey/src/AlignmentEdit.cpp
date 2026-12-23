// AlignmentEdit.cpp - constraint-aware editing, whole-object transforms, offsets and intersections
// (REQ-486..489, issue #121 Phase 2). Split from Alignment.cpp so each file stays one concern.
#include "GoSurvey/Survey/AlignmentModel.hpp"
#include "GoSurvey/Survey/Clothoid.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <limits>
#include <utility>

namespace alignment {
namespace {

/// The curve definition an edit of `param` enters (REQ-481.5a).
Entity::SizeBy SizeByFor(EditParam param) {
  switch (param) {
    case EditParam::CurveDegree: return Entity::SizeBy::DegreeOfCurve;
    case EditParam::CurveTangent: return Entity::SizeBy::TangentLength;
    case EditParam::CurveChord: return Entity::SizeBy::ChordLength;
    case EditParam::CurveExternal: return Entity::SizeBy::External;
    case EditParam::CurveMiddleOrdinate: return Entity::SizeBy::MiddleOrdinate;
    case EditParam::SpiralA: return Entity::SizeBy::SpiralA;
    default: return Entity::SizeBy::Radius;
  }
}

double NormAz(double a) {
  a = std::fmod(a, kTwoPi);
  if (a < 0.0) a += kTwoPi;
  return a;
}

double Sinc(double x) {
  if (std::fabs(x) < 1e-4) {
    const double x2 = x * x;
    return 1.0 - x2 / 6.0 + x2 * x2 / 120.0;
  }
  return std::sin(x) / x;
}

double Curvature(const Entity& e) {
  if (e.kind == EntityKind::Line) return 0.0;
  if (e.kind == EntityKind::Arc) return (e.right ? 1.0 : -1.0) / e.radius;
  return SpiralKappaStart(e);
}

double HeadingChange(const Entity& e) {
  if (e.kind == EntityKind::Line) return 0.0;
  if (e.kind == EntityKind::Arc) return Curvature(e) * e.length;
  return SpiralHeadingDelta(e, e.length);
}

Point2 Displacement(const Entity& e, double s) {
  if (e.kind == EntityKind::Line) return {s * std::sin(e.startAzimuth), s * std::cos(e.startAzimuth)};
  if (e.kind == EntityKind::Spiral) return SpiralDisplacementLocal(e, s);
  const double theta = Curvature(e) * s;
  const double chord = s * Sinc(theta * 0.5);
  const double mid = e.startAzimuth + theta * 0.5;
  return {chord * std::sin(mid), chord * std::cos(mid)};
}

Point2 EndOf(const Entity& e) {
  const Point2 d = Displacement(e, e.length);
  return {e.start.x + d.x, e.start.y + d.y};
}

double EndAzOf(const Entity& e) { return NormAz(e.startAzimuth + HeadingChange(e)); }

double AzimuthAt(const Entity& e, double s) {
  return e.startAzimuth + (e.kind == EntityKind::Spiral ? SpiralHeadingDelta(e, s) : Curvature(e) * s);
}

bool Valid(const Entity& e) {
  if (!(e.length > 0.0) || !std::isfinite(e.length) || !std::isfinite(e.start.x) || !std::isfinite(e.start.y) ||
      !std::isfinite(e.startAzimuth))
    return false;
  if (e.kind == EntityKind::Arc && (!(e.radius > 0.0) || !std::isfinite(e.radius) || e.length / e.radius >= kTwoPi))
    return false;
  if (e.kind == EntityKind::Spiral) {
    if (!std::isfinite(e.startRadius) || !std::isfinite(e.radius)) return false;
    if (std::fabs(EntityEndCurvature(e) - EntityStartCurvature(e)) < 1e-15) return false;
  }
  return true;
}

std::string Row(int i) { return "entity " + std::to_string(i + 1); }

/// "entity 3 is a Free curve between entity 2 and entity 4": a Free curve's refusal names its tangents (D-2026-11-04-g).
std::string FreeCurveRow(int i) {
  assert(i >= 0);
  assert(i < std::numeric_limits<int>::max());
  return Row(i) + " is a Free curve between " + Row(i - 1) + " and " + Row(i + 1);
}

}  // namespace

// ---------------------------------------------------------------- solver

bool Alignment::Resolve(std::string* whyNot) {
  const int n = static_cast<int>(entities_.size());
  auto fail = [&](const std::string& m) {
    if (whyNot != nullptr) *whyNot = m;
    return false;
  };
  const auto forwardPass = [&] {
    for (int j = 1; j < n; ++j) {
      Entity& e = entities_[static_cast<size_t>(j)];
      if (e.constraint != Entity::Constraint::FloatOnPrev) continue;
      const Entity& p = entities_[static_cast<size_t>(j) - 1];
      e.start = EndOf(p);
      e.startAzimuth = EndAzOf(p);
    }
  };
  const auto backwardPass = [&] {
    for (int j = n - 2; j >= 0; --j) {
      Entity& e = entities_[static_cast<size_t>(j)];
      if (e.constraint != Entity::Constraint::FloatOnNext) continue;
      const Entity& nx = entities_[static_cast<size_t>(j) + 1];
      e.startAzimuth = NormAz(nx.startAzimuth - HeadingChange(e));
      const Point2 d = Displacement(e, e.length);
      e.start = {nx.start.x - d.x, nx.start.y - d.y};
    }
  };
  forwardPass();
  backwardPass();
  for (int j = 0; j < n; ++j) {
    Entity& ent = entities_[static_cast<size_t>(j)];
    if (ent.constraint != Entity::Constraint::Free) continue;
    if (ent.kind == EntityKind::Line) {
      if (j < 1 || j > n - 2 || entities_[static_cast<size_t>(j) - 1].kind != EntityKind::Arc ||
          entities_[static_cast<size_t>(j) + 1].kind != EntityKind::Arc)
        return fail(Row(j) + ": a Free tangent must lie between two curves");
      Entity& a1 = entities_[static_cast<size_t>(j) - 1];
      Entity& a2 = entities_[static_cast<size_t>(j) + 1];
      if (a1.constraint == Entity::Constraint::FloatOnNext || a1.constraint == Entity::Constraint::Free ||
          a2.constraint == Entity::Constraint::FloatOnPrev || a2.constraint == Entity::Constraint::Free)
        return fail(Row(j) + ", " + Row(j - 1) + " and " + Row(j + 1) +
                    ": a Free tangent needs a Fixed or following curve before it and a Fixed or leading curve after it");
      const double s1 = a1.right ? 1.0 : -1.0;
      const double s2 = a2.right ? 1.0 : -1.0;
      const Point2 c1{a1.start.x + s1 * a1.radius * std::cos(a1.startAzimuth),
                      a1.start.y - s1 * a1.radius * std::sin(a1.startAzimuth)};
      const Point2 c2{a2.start.x + s2 * a2.radius * std::cos(a2.startAzimuth),
                      a2.start.y - s2 * a2.radius * std::sin(a2.startAzimuth)};
      const double endAz2 = EndAzOf(a2);
      const double dx = c2.x - c1.x, dy = c2.y - c1.y;
      const double dist = std::hypot(dx, dy);
      const double deltaR = s2 * a2.radius - s1 * a1.radius;
      if (!(dist > std::fabs(deltaR) + 1e-9))
        return fail(Row(j) + ": no common tangent fits between " + Row(j - 1) + " and " + Row(j + 1));
      const double L = std::sqrt(dist * dist - deltaR * deltaR);
      const double az = NormAz(std::atan2(dx, dy) + std::atan2(-deltaR, L));
      const double nx = std::cos(az), ny = -std::sin(az);
      const Point2 t1{c1.x - s1 * a1.radius * nx, c1.y - s1 * a1.radius * ny};
      const Point2 t2{c2.x - s2 * a2.radius * nx, c2.y - s2 * a2.radius * ny};
      auto sweep = [](double fromAz, double toAz, bool right) {
        double d = right ? NormAz(toAz - fromAz) : NormAz(fromAz - toAz);
        if (d < 1e-12) d = kTwoPi;
        return d;
      };
      const double d1 = sweep(a1.startAzimuth, az, a1.right);
      const double d2 = sweep(az, endAz2, a2.right);
      if (!(d1 > 1e-9 && d1 < kTwoPi - 1e-9) || !(d2 > 1e-9 && d2 < kTwoPi - 1e-9))
        return fail(Row(j) + ": common tangent between " + Row(j - 1) + " and " + Row(j + 1) + " collapses an adjacent curve");
      a1.length = a1.radius * d1;
      ent.start = t1;
      ent.startAzimuth = az;
      ent.length = L;
      a2.start = t2;
      a2.startAzimuth = az;
      a2.length = a2.radius * d2;
      continue;
    }
    Entity& arc = ent;
    if (arc.kind != EntityKind::Arc) return fail(Row(j) + ": only a curve or tangent between curves can be Free");
    if (j < 1 || j > n - 2 || entities_[static_cast<size_t>(j) - 1].kind != EntityKind::Line ||
        entities_[static_cast<size_t>(j) + 1].kind != EntityKind::Line)
      return fail(Row(j) + ": a Free curve must lie between two tangents");
    Entity& l1 = entities_[static_cast<size_t>(j) - 1];
    Entity& l2 = entities_[static_cast<size_t>(j) + 1];
    if (l1.constraint == Entity::Constraint::FloatOnNext || l1.constraint == Entity::Constraint::Free ||
        l2.constraint == Entity::Constraint::FloatOnPrev || l2.constraint == Entity::Constraint::Free)
      return fail(Row(j) + ", " + Row(j - 1) + " and " + Row(j + 1) +
                  ": a Free curve needs a Fixed or following tangent before it and a Fixed or leading tangent after it");
    const double az1 = l1.startAzimuth, az2 = l2.startAzimuth;
    const double d1x = std::sin(az1), d1y = std::cos(az1), d2x = std::sin(az2), d2y = std::cos(az2);
    const Point2 e2 = EndOf(l2);  // the second tangent keeps its end
    const double cross = d1x * d2y - d1y * d2x;
    if (std::fabs(cross) < 1e-12)
      return fail(Row(j) + ": its tangents (" + Row(j - 1) + " and " + Row(j + 1) + ") are parallel, so no curve fits between them");
    // start1 + t*d1 = e2 - u*d2
    const double rx = e2.x - l1.start.x, ry = e2.y - l1.start.y;
    const double t = (rx * d2y - ry * d2x) / cross;
    const double u = (d1x * ry - d1y * rx) / cross;  // t*d1 + u*d2 = e2 - start1
    double defl = std::fmod(az2 - az1, kTwoPi);
    if (defl > kPi) defl -= kTwoPi;
    if (defl < -kPi) defl += kTwoPi;
    const double T = arc.radius * std::tan(std::fabs(defl) * 0.5);
    if (!(t > 0.0) || !(u > 0.0) || !(t - T > 1e-9) || !(u - T > 1e-9))
      return fail(Row(j) + ": the curve (tangent length " + std::to_string(T) + ") does not fit between its tangents, " +
                  Row(j - 1) + " and " + Row(j + 1));
    const Point2 pi{l1.start.x + t * d1x, l1.start.y + t * d1y};
    l1.length = t - T;
    arc.start = {pi.x - T * d1x, pi.y - T * d1y};
    arc.startAzimuth = az1;
    arc.right = defl > 0.0;
    arc.length = arc.radius * std::fabs(defl);
    l2.start = {pi.x + T * d2x, pi.y + T * d2y};
    l2.length = u - T;
  }
  forwardPass();
  for (int j = 0; j < n; ++j) {
    if (!Valid(entities_[static_cast<size_t>(j)])) return fail(Row(j) + " would have a non-positive length or radius, or sweep a full circle");
  }
  return true;
}

bool Alignment::EditEntity(int i, EditParam param, double value, std::string* whyNot) {
  auto fail = [&](const std::string& m) {
    if (whyNot != nullptr) *whyNot = m;
    return false;
  };
  if (i < 0 || static_cast<size_t>(i) >= entities_.size()) return fail("no such entity");
  if (!std::isfinite(value)) return fail("the value is not a number");
  Alignment work = *this;
  Entity& e = work.entities_[static_cast<size_t>(i)];
  const bool arc = e.kind == EntityKind::Arc;
  const bool spiral = e.kind == EntityKind::Spiral;
  const std::string row = Row(i);
  switch (param) {
    case EditParam::LineAzimuth:
      if (arc || spiral) return fail(row + " is not a tangent");
      if (e.constraint != Entity::Constraint::Fixed)
        return fail(row + "'s bearing is derived from the entity it is attached to; make it Fixed to edit the bearing");
      if ((e.locks & Entity::kLockBearing) != 0) return fail(row + " has a fixed bearing");
      e.startAzimuth = NormAz(value);
      break;
    case EditParam::LineLength:
      if (arc) return fail(row + " is a curve, not a tangent");
      if (spiral) return fail(row + " is a spiral; edit its length with LENGTH on that row");
      if ((e.locks & Entity::kLockLength) != 0) return fail(row + " has a fixed length");
      if (!(value > 0.0)) return fail("the length must be positive");
      e.length = value;
      break;
    case EditParam::CurveRadius:
      if (!arc && !spiral) return fail(row + " is a tangent, not a curve or spiral");
      if ((e.locks & Entity::kLockRadius) != 0) return fail(row + " has a fixed radius");
      if (value < 0.0 || !std::isfinite(value)) return fail("the radius must be zero (tangent) or positive");
      if (arc && !(value > 0.0)) return fail("the radius must be positive");
      // D-2026-11-04-f: a curve keeps what it was defined by. A radius-and-delta curve keeps its delta, so its length
      // follows the radius; a radius-and-length curve keeps its length; a Free curve takes its delta from its tangents.
      if (arc && !e.definedByLength && e.constraint != Entity::Constraint::Free) {
        if ((e.locks & Entity::kLockLength) != 0)
          return fail(row + " has a fixed length, and keeping its delta would change it; unlock the length first");
        e.length = value * (e.length / e.radius);
      }
      e.radius = value;
      break;
    case EditParam::CurveLength:
      if (!arc && !spiral) return fail(row + " is a tangent, not a curve or spiral");
      if (arc && e.constraint == Entity::Constraint::Free)
        return fail(FreeCurveRow(i) + ": its length comes from its radius and those tangents; edit the radius");
      if ((e.locks & Entity::kLockLength) != 0) return fail(row + " has a fixed length");
      if (!(value > 0.0)) return fail("the length must be positive");
      e.length = value;
      if (arc) e.definedByLength = true;  // D-2026-11-04-g: the curve is now defined by radius and this length
      break;
    case EditParam::CurveDelta:
      if (!arc) return fail(row + " is not a circular curve");
      if (e.constraint == Entity::Constraint::Free)
        return fail(FreeCurveRow(i) + ": its delta comes from those tangents; edit a tangent's bearing");
      if ((e.locks & Entity::kLockLength) != 0) return fail(row + " has a fixed length, so its delta cannot change");
      if (!(value > 0.0) || value >= kTwoPi) return fail("the delta must be between 0 and 360 degrees");
      e.length = e.radius * value;  // the radius is kept
      e.definedByLength = false;    // D-2026-11-04-g: the curve is now defined by radius and this delta
      break;
    case EditParam::CurveDirection:
      if (!arc && !spiral) return fail(row + " is a tangent, not a curve or spiral");
      if (arc && e.constraint == Entity::Constraint::Free)
        return fail(FreeCurveRow(i) + ": it turns the way those tangents turn");
      e.right = value != 0.0;
      break;
    case EditParam::SpiralStartRadius:
      if (!spiral) return fail(row + " is not a spiral");
      if ((e.locks & Entity::kLockRadius) != 0) return fail(row + " has a fixed radius");
      if (value < 0.0 || !std::isfinite(value)) return fail("the start radius must be zero (tangent) or positive");
      e.startRadius = value;
      break;
    case EditParam::Constraint: {
      const int c = static_cast<int>(value);
      if (c < 0 || c > 3) return fail("unknown constraint state");
      const auto cs = static_cast<Entity::Constraint>(c);
      if (i == 0 && cs != Entity::Constraint::Fixed && cs != Entity::Constraint::FloatOnNext)
        return fail(row + " is the first entity and has nothing before it to follow");
      if (i == static_cast<int>(entities_.size()) - 1 && cs != Entity::Constraint::Fixed && cs != Entity::Constraint::FloatOnPrev)
        return fail(row + " is the last entity and has nothing after it to follow");
      e.constraint = cs;
      break;
    }
    case EditParam::Locks:
      e.locks = static_cast<unsigned char>(static_cast<int>(value) & Entity::kLockMask);
      work.entities_[static_cast<size_t>(i)] = e;
      *this = std::move(work);  // locks never move geometry
      return true;
    case EditParam::CurveDegree:
    case EditParam::CurveTangent:
    case EditParam::CurveChord:
    case EditParam::CurveExternal:
    case EditParam::CurveMiddleOrdinate: {
      if (!arc) return fail(row + " is not a circular curve");
      double radius = 0.0;
      if (!RadiusForCurveParameter(param, value, e.length / e.radius, &radius))
        return fail("no curve with that central angle has that value; it must be positive (and a chord or middle "
                    "ordinate small enough for the angle)");
      if ((e.locks & Entity::kLockRadius) != 0) return fail(row + " has a fixed radius");
      if ((e.locks & Entity::kLockLength) != 0 && e.constraint != Entity::Constraint::Free)
        return fail(row + " has a fixed length, and keeping its delta would change it; unlock the length first");
      if (e.constraint != Entity::Constraint::Free) e.length = radius * (e.length / e.radius);  // the delta is kept
      e.radius = radius;
      e.definedByLength = false;
      e.sizeBy = SizeByFor(param);
      break;
    }
    case EditParam::SpiralA: {
      if (!spiral) return fail(row + " is not a spiral");
      const double dk = std::fabs((e.radius > 0.0 ? 1.0 / e.radius : 0.0) - (e.startRadius > 0.0 ? 1.0 / e.startRadius : 0.0));
      if (!(value > 0.0) || !(dk > 0.0)) return fail("A must be positive, on a spiral whose radius changes");
      if ((e.locks & Entity::kLockLength) != 0) return fail(row + " has a fixed length");
      e.length = value * value * dk;  // A^2 = Ls / |change of curvature|
      e.sizeBy = Entity::SizeBy::SpiralA;
      break;
    }
  }
  if (param == EditParam::CurveRadius || param == EditParam::CurveDelta) e.sizeBy = Entity::SizeBy::Radius;
  if (spiral && param == EditParam::CurveLength) e.sizeBy = Entity::SizeBy::Radius;  // a spiral entered by length
  std::string why;
  if (!work.Resolve(&why)) return fail(why);
  work.Rebuild();
  if (!work.StationLocksHold(*this, -1, -1, &why)) return fail(why);
  *this = std::move(work);
  PruneOrphanEquations();
  return true;
}

bool ParameterEditable(const Entity& e, EditParam param) {
  if (param == EditParam::Constraint || param == EditParam::Locks) return true;
  const bool free = e.constraint == Entity::Constraint::Free;
  const bool sizeParam = param == EditParam::CurveDegree || param == EditParam::CurveTangent ||
                         param == EditParam::CurveChord || param == EditParam::CurveExternal ||
                         param == EditParam::CurveMiddleOrdinate;
  switch (e.kind) {
    case EntityKind::Line:
      if (free) return false;
      return param == EditParam::LineLength || (param == EditParam::LineAzimuth && e.constraint == Entity::Constraint::Fixed);
    case EntityKind::Arc:
      if (param == EditParam::CurveRadius || sizeParam) return true;  // REQ-481.5a: any of them sets the size
      if (free) return false;  // its length, delta and direction come from its two tangents
      return param == EditParam::CurveDirection || (param == EditParam::CurveLength && e.definedByLength) ||
             (param == EditParam::CurveDelta && !e.definedByLength);
    case EntityKind::Spiral:
      return param == EditParam::CurveLength || param == EditParam::CurveRadius || param == EditParam::SpiralStartRadius ||
             param == EditParam::SpiralA;
  }
  return false;
}

const char* ParameterConstraintName(const Entity& e) {
  // REQ-481.5a: the parameter the size was entered by, then what else fixes the curve.
  static const std::array<const char*, 7> kFixed{"Radius, delta",           "Degree of curve, delta",
                                                 "Tangent length, delta",   "Chord length, delta",
                                                 "External, delta",         "Middle ordinate, delta",
                                                 "Through point, delta"};
  static const std::array<const char*, 7> kFree{"Radius (between tangents)",          "Degree of curve (between tangents)",
                                                "Tangent length (between tangents)",  "Chord length (between tangents)",
                                                "External (between tangents)",        "Middle ordinate (between tangents)",
                                                "Through point (between tangents)"};
  const size_t size = std::min<size_t>(static_cast<size_t>(e.sizeBy), kFixed.size() - 1);
  switch (e.kind) {
    case EntityKind::Line:
      if (e.constraint == Entity::Constraint::Free) return "Between curves";
      return e.constraint == Entity::Constraint::Fixed ? "Length, bearing" : "Length";
    case EntityKind::Arc:
      if (e.constraint == Entity::Constraint::Free) return kFree[size];
      return e.definedByLength ? "Radius, length" : kFixed[size];
    case EntityKind::Spiral: return e.sizeBy == Entity::SizeBy::SpiralA ? "A, radii" : "Length, radii";
  }
  return "";
}

bool RadiusForCurveParameter(EditParam param, double value, double delta, double* radius) {
  assert(radius != nullptr);
  assert(std::isfinite(delta));
  if (!(value > 0.0) || !std::isfinite(value) || !(delta > 0.0) || delta >= kTwoPi) return false;
  const double half = 0.5 * delta;
  const double versine = 2.0 * std::sin(0.5 * half) * std::sin(0.5 * half);  // 1 - cos, without losing digits on flat curves
  double r = 0.0;
  switch (param) {
    case EditParam::CurveRadius: r = value; break;
    case EditParam::CurveLength: r = value / delta; break;
    case EditParam::CurveDegree: r = 100.0 * 180.0 / (kPi * value); break;  // arc definition, per 100 units of arc
    case EditParam::CurveTangent: r = std::fabs(std::cos(half)) > 1e-12 ? value / std::tan(half) : 0.0; break;
    case EditParam::CurveChord: r = std::sin(half) > 1e-12 ? value / (2.0 * std::sin(half)) : 0.0; break;
    case EditParam::CurveExternal: r = std::cos(half) > 1e-12 ? value * std::cos(half) / versine : 0.0; break;
    case EditParam::CurveMiddleOrdinate: r = value / versine; break;
    default: return false;
  }
  if (!(r > 0.0) || !std::isfinite(r)) return false;
  *radius = r;
  return true;
}

bool Alignment::EditCurveThroughPoint(int i, Point2 p, std::string* whyNot) {
  assert(std::isfinite(p.x) && std::isfinite(p.y));
  assert(entities_.size() < 100000000);
  auto fail = [&](const std::string& m) {
    if (whyNot != nullptr) *whyNot = m;
    return false;
  };
  if (i < 0 || static_cast<size_t>(i) >= entities_.size()) return fail("no such entity");
  const Entity& e = entities_[static_cast<size_t>(i)];
  if (e.kind != EntityKind::Arc || e.constraint != Entity::Constraint::Free)
    return fail(Row(i) + " is not a Free curve between two tangents; only such a curve can be fitted through a point");
  // The PI and the incoming direction are fixed by the tangents. The centre is PI + R w with w = n - tan(Δ/2) u, so
  // |PI + R w - p| = R is the quadratic tan²(Δ/2) R² + 2 (d·w) R + |d|² = 0 with d = PI - p.
  const double delta = e.length / e.radius, t = std::tan(0.5 * delta);
  const Point2 u{std::sin(e.startAzimuth), std::cos(e.startAzimuth)};
  const Point2 n = e.right ? Point2{u.y, -u.x} : Point2{-u.y, u.x};
  const Point2 pi{e.start.x + e.radius * t * u.x, e.start.y + e.radius * t * u.y};
  const Point2 w{n.x - t * u.x, n.y - t * u.y}, d{pi.x - p.x, pi.y - p.y};
  const double b = d.x * w.x + d.y * w.y, c = d.x * d.x + d.y * d.y, a = t * t, disc = b * b - a * c;
  if (!(a > 1e-18) || disc < 0.0) return fail("no curve tangent to both tangents passes through that point");
  for (const double r : {(-b - std::sqrt(disc)) / a, (-b + std::sqrt(disc)) / a}) {
    Alignment trial = *this;
    if (!(r > 0.0) || !trial.EditEntity(i, EditParam::CurveRadius, r, nullptr)) continue;
    const StationOffset so = trial.GetStationOffset(p.x, p.y);
    const bool onArc = so.entityIndex == i && std::fabs(so.offset) <= 1e-6 * std::max(1.0, r);
    if (!onArc) continue;
    trial.entities_[static_cast<size_t>(i)].sizeBy = Entity::SizeBy::ThroughPoint;
    *this = std::move(trial);
    return true;
  }
  return fail("no curve tangent to both tangents passes through that point between them");
}

bool Alignment::StationLocksHold(const Alignment& before, int inserted, int removed, std::string* whyNot) const {
  assert(inserted < 0 || removed < 0);
  assert(inserted <= static_cast<int>(entities_.size()));
  std::string moved;
  const int n = static_cast<int>(before.entities_.size());
  for (int j = 0; j < n; ++j) {
    if ((before.entities_[static_cast<size_t>(j)].locks & Entity::kLockStation) == 0) continue;
    if (j == removed) {
      if (whyNot != nullptr) *whyNot = Row(j) + " has a fixed station and cannot be removed; unlock its station first";
      return false;
    }
    const int k = (inserted >= 0 && j >= inserted) ? j + 1 : (removed >= 0 && j > removed) ? j - 1 : j;
    if (k < 0 || k >= static_cast<int>(entities_.size())) continue;
    const double was = before.EntityStartStation(j);
    const double now = EntityStartStation(k);
    if (std::fabs(now - was) <= 1e-9) continue;
    moved += (moved.empty() ? "" : "; ") + Row(j) + " would move from " + FormatStation(before.DisplayedStation(was, true)) +
             " to " + FormatStation(DisplayedStation(now, true));
  }
  if (moved.empty()) return true;
  if (whyNot != nullptr) *whyNot = "a fixed station would move (" + moved + ")";
  return false;
}

bool Alignment::InsertTangentAfter(int i, double length, std::string* whyNot) {
  auto fail = [&](const char* m) {
    if (whyNot != nullptr) *whyNot = m;
    return false;
  };
  if (i < 0 || static_cast<size_t>(i) >= entities_.size()) return fail("no such entity");
  if (!(length > 0.0)) return fail("the length must be positive");
  Alignment work = *this;
  Entity e;
  e.kind = EntityKind::Line;
  e.length = length;
  e.constraint = Entity::Constraint::FloatOnPrev;
  work.entities_.insert(work.entities_.begin() + i + 1, e);
  std::string why;
  if (!work.Resolve(&why)) return fail(why.c_str());
  work.Rebuild();
  if (!work.StationLocksHold(*this, i + 1, -1, &why)) return fail(why.c_str());
  *this = std::move(work);
  PruneOrphanEquations();
  return true;
}

bool Alignment::InsertCurveAfter(int i, double radius, double arcLength, bool right, std::string* whyNot) {
  auto fail = [&](const char* m) {
    if (whyNot != nullptr) *whyNot = m;
    return false;
  };
  if (i < 0 || static_cast<size_t>(i) >= entities_.size()) return fail("no such entity");
  if (!(radius > 0.0) || !(arcLength > 0.0)) return fail("the radius and length must be positive");
  Alignment work = *this;
  Entity e;
  e.kind = EntityKind::Arc;
  e.radius = radius;
  e.length = arcLength;
  e.right = right;
  e.constraint = Entity::Constraint::FloatOnPrev;
  e.definedByLength = false;  // ALIGNMENTINSERT enters a curve by radius and delta (D-2026-11-04-f)
  work.entities_.insert(work.entities_.begin() + i + 1, e);
  std::string why;
  if (!work.Resolve(&why)) return fail(why.c_str());
  work.Rebuild();
  if (!work.StationLocksHold(*this, i + 1, -1, &why)) return fail(why.c_str());
  *this = std::move(work);
  PruneOrphanEquations();
  return true;
}

bool Alignment::InsertSpiralAfter(int i, double length, double startRadius, double endRadius, bool right, std::string* whyNot) {
  auto fail = [&](const char* m) {
    if (whyNot != nullptr) *whyNot = m;
    return false;
  };
  if (i < 0 || static_cast<size_t>(i) >= entities_.size()) return fail("no such entity");
  if (!(length > 0.0)) return fail("the length must be positive");
  Alignment work = *this;
  Entity e;
  e.kind = EntityKind::Spiral;
  e.length = length;
  e.startRadius = startRadius;
  e.radius = endRadius;
  e.right = right;
  e.constraint = Entity::Constraint::FloatOnPrev;
  work.entities_.insert(work.entities_.begin() + i + 1, e);
  std::string why;
  if (!work.Resolve(&why)) return fail(why.c_str());
  work.Rebuild();
  if (!work.StationLocksHold(*this, i + 1, -1, &why)) return fail(why.c_str());
  *this = std::move(work);
  PruneOrphanEquations();
  return true;
}

bool Alignment::DeleteEntity(int i, std::string* whyNot) {
  if (i < 0 || static_cast<size_t>(i) >= entities_.size()) {
    if (whyNot != nullptr) *whyNot = "no such entity";
    return false;
  }
  Alignment work = *this;
  work.entities_.erase(work.entities_.begin() + i);
  if (!work.entities_.empty()) {
    // The new first entity cannot follow something that no longer precedes it; it keeps the position it solved to.
    if (work.entities_.front().constraint == Entity::Constraint::FloatOnPrev)
      work.entities_.front().constraint = Entity::Constraint::Fixed;
    if (work.entities_.back().constraint == Entity::Constraint::FloatOnNext)
      work.entities_.back().constraint = Entity::Constraint::Fixed;
  }
  std::string why;
  if (!work.Resolve(&why)) {
    if (whyNot != nullptr) *whyNot = why;
    return false;
  }
  work.Rebuild();
  if (!work.StationLocksHold(*this, -1, i, &why)) {
    if (whyNot != nullptr) *whyNot = why;
    return false;
  }
  *this = std::move(work);
  PruneOrphanEquations();
  return true;
}

// ---------------------------------------------------------------- PI and tangent grips (REQ-487.1)

namespace {

/// Where the line through `p` along `az1` meets the line through `q` along `az2`; false when they are parallel.
bool LinesMeet(Point2 p, double az1, Point2 q, double az2, Point2* at) {
  assert(at != nullptr);
  const double d1x = std::sin(az1), d1y = std::cos(az1), d2x = std::sin(az2), d2y = std::cos(az2);
  const double cross = d1x * d2y - d1y * d2x;
  if (std::fabs(cross) < 1e-12) return false;
  const double t = ((q.x - p.x) * d2y - (q.y - p.y) * d2x) / cross;
  *at = {p.x + t * d1x, p.y + t * d1y};
  assert(std::isfinite(at->x) && std::isfinite(at->y));
  return true;
}

double AzimuthTo(Point2 a, Point2 b) { return NormAz(std::atan2(b.x - a.x, b.y - a.y)); }

double Distance(Point2 a, Point2 b) { return std::hypot(b.x - a.x, b.y - a.y); }

}  // namespace

bool Alignment::PiAfterTangent(int line, Point2* pi, int* nextLine) const {
  assert(pi != nullptr);
  const int n = static_cast<int>(entities_.size());
  if (line < 0 || line >= n || entities_[static_cast<size_t>(line)].kind != EntityKind::Line) return false;
  const Entity& l = entities_[static_cast<size_t>(line)];
  if (line + 1 < n && entities_[static_cast<size_t>(line) + 1].kind == EntityKind::Line) {
    const Entity& m = entities_[static_cast<size_t>(line) + 1];
    const double turn = std::fabs(std::remainder(m.startAzimuth - l.startAzimuth, kTwoPi));
    if (Distance(EndOf(l), m.start) > 1e-6 || turn < 1e-9) return false;  // a gap, or straight on: no corner
    *pi = m.start;
    if (nextLine != nullptr) *nextLine = line + 1;
    return true;
  }
  if (line + 2 < n && entities_[static_cast<size_t>(line) + 1].kind == EntityKind::Arc &&
      entities_[static_cast<size_t>(line) + 1].constraint == Entity::Constraint::Free &&
      entities_[static_cast<size_t>(line) + 2].kind == EntityKind::Line) {
    const Entity& m = entities_[static_cast<size_t>(line) + 2];
    if (!LinesMeet(l.start, l.startAzimuth, m.start, m.startAzimuth, pi)) return false;
    if (nextLine != nullptr) *nextLine = line + 2;
    return true;
  }
  assert(line < n);
  return false;
}

bool Alignment::MovePi(int line, Point2 to, std::string* whyNot) {
  auto fail = [&](const std::string& m) {
    if (whyNot != nullptr) *whyNot = m;
    return false;
  };
  assert(std::isfinite(to.x) && std::isfinite(to.y));
  Point2 pi;
  int next = -1;
  if (!PiAfterTangent(line, &pi, &next)) return fail(Row(line) + " does not end at a PI");
  const Entity& a = entities_[static_cast<size_t>(line)];
  const Entity& b = entities_[static_cast<size_t>(next)];
  if (a.constraint != Entity::Constraint::Fixed || b.constraint != Entity::Constraint::Fixed)
    return fail(Row(line) + " and " + Row(next) + " must be Fixed tangents to move the PI between them");
  if (((a.locks | b.locks) & (Entity::kLockBearing | Entity::kLockLength)) != 0)
    return fail(Row(line) + " or " + Row(next) + " has a fixed bearing or length");
  // The far PIs stay: the one before `a` (its start, or the PI over a Free curve before it) and the one after `b`.
  Point2 from = a.start, far = EndOf(b);
  Point2 p;
  int k = -1;
  if (PiAfterTangent(line - 2, &p, &k) && k == line) from = p;
  if (PiAfterTangent(next, &p)) far = p;
  if (Distance(from, to) < 1e-9 || Distance(to, far) < 1e-9) return fail("the PI cannot sit on the next PI");
  Alignment work = *this;
  Entity& wa = work.entities_[static_cast<size_t>(line)];
  Entity& wb = work.entities_[static_cast<size_t>(next)];
  wa.start = from;
  wa.startAzimuth = AzimuthTo(from, to);
  wa.length = Distance(from, to);
  wb.start = to;
  wb.startAzimuth = AzimuthTo(to, far);
  wb.length = Distance(to, far);
  std::string why;
  if (!work.Resolve(&why)) return fail(why);
  work.Rebuild();
  if (!work.StationLocksHold(*this, -1, -1, &why)) return fail(why);
  *this = std::move(work);
  PruneOrphanEquations();
  assert(!entities_.empty());
  return true;
}

bool Alignment::MoveTangent(int line, double dx, double dy, std::string* whyNot) {
  auto fail = [&](const std::string& m) {
    if (whyNot != nullptr) *whyNot = m;
    return false;
  };
  assert(std::isfinite(dx) && std::isfinite(dy));
  const int n = static_cast<int>(entities_.size());
  if (line < 0 || line >= n || entities_[static_cast<size_t>(line)].kind != EntityKind::Line) return fail("no such tangent");
  const Entity& l = entities_[static_cast<size_t>(line)];
  if (l.constraint != Entity::Constraint::Fixed) return fail(Row(line) + " follows its neighbour; make it Fixed to move it");
  if ((l.locks & Entity::kLockLength) != 0) return fail(Row(line) + " has a fixed length");
  const Point2 dir{std::sin(l.startAzimuth), std::cos(l.startAzimuth)};
  const double across = dx * dir.y - dy * dir.x;  // right of travel is (cos az, -sin az)
  const Point2 shift{across * dir.y, -across * dir.x};
  Alignment work = *this;
  Entity& w = work.entities_[static_cast<size_t>(line)];
  const Point2 end = EndOf(l);
  w.start = {l.start.x + shift.x, l.start.y + shift.y};
  Point2 newEnd{end.x + shift.x, end.y + shift.y};
  Point2 at;
  int k = -1;
  // A corner before: the previous tangent keeps its start and bearing and runs to the moved line.
  if (PiAfterTangent(line - 1, &at, &k) && k == line) {
    Entity& prev = work.entities_[static_cast<size_t>(line) - 1];
    if (!LinesMeet(prev.start, prev.startAzimuth, w.start, w.startAzimuth, &at)) return fail("the tangents are parallel");
    prev.length = (at.x - prev.start.x) * std::sin(prev.startAzimuth) + (at.y - prev.start.y) * std::cos(prev.startAzimuth);
    w.start = at;
  } else if (line > 0) {  // otherwise the neighbour must re-fit (Free) or follow (FloatOnNext)
    const Entity::Constraint c = entities_[static_cast<size_t>(line) - 1].constraint;
    if (c != Entity::Constraint::Free && c != Entity::Constraint::FloatOnNext)
      return fail(Row(line) + " is attached to " + Row(line - 1) + ", which cannot follow a moved tangent");
  }
  // A corner after: the next tangent keeps its end and bearing and starts at the moved line.
  if (PiAfterTangent(line, &at, &k) && k == line + 1) {
    Entity& nx = work.entities_[static_cast<size_t>(line) + 1];
    const Point2 nxEnd = EndOf(nx);
    if (!LinesMeet(w.start, w.startAzimuth, nx.start, nx.startAzimuth, &at)) return fail("the tangents are parallel");
    nx.start = at;
    nx.length = Distance(at, nxEnd);
    newEnd = at;
  } else if (line + 1 < n) {
    const Entity::Constraint c = entities_[static_cast<size_t>(line) + 1].constraint;
    if (c != Entity::Constraint::Free && c != Entity::Constraint::FloatOnPrev)
      return fail(Row(line) + " is attached to " + Row(line + 1) + ", which cannot follow a moved tangent");
  }
  w.length = (newEnd.x - w.start.x) * dir.x + (newEnd.y - w.start.y) * dir.y;
  std::string why;
  if (!work.Resolve(&why)) return fail(why);
  work.Rebuild();
  if (!work.StationLocksHold(*this, -1, -1, &why)) return fail(why);
  *this = std::move(work);
  PruneOrphanEquations();
  assert(!entities_.empty());
  return true;
}

int Alignment::PruneOrphanEquations() {
  int removed = 0;
  for (auto it = equations.begin(); it != equations.end();) {
    if (it->rawBack > EndStation() + 1e-9 || entities_.empty()) {
      it = equations.erase(it);
      ++removed;
    } else {
      ++it;
    }
  }
  return removed;
}

// ---------------------------------------------------------------- transforms

void Alignment::Translate(double dx, double dy) {
  for (Entity& e : entities_) {
    e.start.x += dx;
    e.start.y += dy;
  }
}

void Alignment::Rotate(double cx, double cy, double cw) {
  const double c = std::cos(cw), s = std::sin(cw);  // clockwise rotation of (x,y) with y north
  for (Entity& e : entities_) {
    const double x = e.start.x - cx, y = e.start.y - cy;
    e.start = {cx + x * c + y * s, cy - x * s + y * c};
    e.startAzimuth = NormAz(e.startAzimuth + cw);
  }
}

bool Alignment::Scale(double cx, double cy, double f) {
  if (!(f > 0.0) || !std::isfinite(f)) return false;
  for (Entity& e : entities_) {
    e.start = {cx + (e.start.x - cx) * f, cy + (e.start.y - cy) * f};
    e.length *= f;
    if (e.kind == EntityKind::Arc) e.radius *= f;
    if (e.kind == EntityKind::Spiral) {
      if (!IsInfiniteSpiralRadius(e.startRadius)) e.startRadius *= f;
      if (!IsInfiniteSpiralRadius(e.radius)) e.radius *= f;
    }
  }
  Rebuild();
  for (StationEquation& q : equations) {  // distances scale, so raw stations measured from the start do too
    q.rawBack = startingStation + (q.rawBack - startingStation) * f;
  }
  return true;
}

bool Alignment::Mirror(double ax, double ay, double bx, double by) {
  const double dx = bx - ax, dy = by - ay;
  const double len = std::hypot(dx, dy);
  if (!(len > 0.0)) return false;
  const double ux = dx / len, uy = dy / len;
  const auto reflect = [&](double x, double y) {
    const double rx = x - ax, ry = y - ay;
    const double dot = rx * ux + ry * uy;
    return Point2{ax + 2.0 * dot * ux - rx, ay + 2.0 * dot * uy - ry};
  };
  for (Entity& e : entities_) {
    e.start = reflect(e.start.x, e.start.y);
    const double vx = std::sin(e.startAzimuth), vy = std::cos(e.startAzimuth);
    const double dot = vx * ux + vy * uy;
    const double mx = 2.0 * dot * ux - vx, my = 2.0 * dot * uy - vy;  // reflected direction
    e.startAzimuth = NormAz(std::atan2(mx, my));
    if (e.kind != EntityKind::Line) e.right = !e.right;  // travel still runs start to end, so the radii stay put
  }
  return true;
}


// ---------------------------------------------------------------- offsets (REQ-488)

bool Alignment::ExtractRange(double fromStation, double toStation, Alignment* out, std::string* whyNot) const {
  assert(out != nullptr);
  assert(cumStart_.size() == entities_.size() + 1);
  auto fail = [&](const std::string& m) {
    if (whyNot != nullptr) *whyNot = m;
    return false;
  };
  if (out == nullptr) return false;
  if (entities_.empty()) return fail("the alignment has no geometry");
  const double d0 = std::max(0.0, fromStation - startingStation), d1 = std::min(length_, toStation - startingStation);
  if (!(d1 - d0 > 1e-9)) return fail("the station range must run forward within the alignment");
  Alignment made;
  for (size_t i = 0; i < entities_.size(); ++i) {
    const double s0 = std::max(d0, cumStart_[i]) - cumStart_[i], s1 = std::min(d1, cumStart_[i + 1]) - cumStart_[i];
    if (!(s1 - s0 > 1e-12)) continue;  // outside the range, or only touching it
    Entity e = entities_[i];
    e.start = PointInEntity(static_cast<int>(i), s0);
    e.startAzimuth = AzimuthInEntity(static_cast<int>(i), s0);
    e.length = s1 - s0;
    if (e.kind == EntityKind::Spiral) {  // a piece of a clothoid is a clothoid between the curvatures at its ends
      const double k0 = std::fabs(SignedCurvatureAt(entities_[i], s0)), k1 = std::fabs(SignedCurvatureAt(entities_[i], s1));
      e.startRadius = k0 > 1e-15 ? 1.0 / k0 : 0.0;
      e.radius = k1 > 1e-15 ? 1.0 / k1 : 0.0;
    }
    e.constraint = made.Empty() ? Entity::Constraint::Fixed : e.constraint;
    if (!made.AppendRaw(e)) return fail("entity " + std::to_string(i + 1) + " could not be cut at the range");
  }
  made.startingStation = startingStation + d0;
  *out = std::move(made);
  return true;
}

bool MakeOffset(const Alignment& parent, double distance, Alignment* out, std::string* whyNot) {
  auto fail = [&](const std::string& m) {
    if (whyNot != nullptr) *whyNot = m;
    return false;
  };
  if (out == nullptr) return false;
  if (parent.Empty()) return fail("the parent alignment has no geometry");
  if (!std::isfinite(distance) || distance == 0.0) return fail("the offset distance must be a non-zero number");
  for (size_t si = 0; si < parent.Entities().size(); ++si) {
    if (parent.Entities()[si].kind == EntityKind::Spiral)
      return fail("entity " + std::to_string(si + 1) +
                  " is a spiral; GoSurvey does not offset alignments that contain spirals");
  }
  for (const ContinuityIssue& c : parent.CheckContinuity()) {
    if (!c.c0) return fail("the parent has a gap after entity " + std::to_string(c.afterEntity + 1) + "; an offset needs a continuous alignment");
    if (!c.c1)
      return fail("the parent changes direction after entity " + std::to_string(c.afterEntity + 1) +
                  " (not tangent); GoSurvey does not trim or extend offset corners");
  }
  Alignment made;
  for (size_t i = 0; i < parent.Entities().size(); ++i) {
    Entity e = parent.Entities()[i];
    const double az = e.startAzimuth;
    const double rx = std::cos(az), ry = -std::sin(az);  // right of travel
    e.start = {e.start.x + distance * rx, e.start.y + distance * ry};
    if (e.kind == EntityKind::Arc) {
      // Right (clockwise) curves have their centre on the right: a right offset moves toward the centre.
      const double newR = e.right ? e.radius - distance : e.radius + distance;
      if (!(newR > 0.0))
        return fail("entity " + std::to_string(i + 1) + " is a curve of radius " + std::to_string(e.radius) +
                    "; an offset of " + std::to_string(distance) + " would collapse it");
      const double delta = e.length / e.radius;
      e.radius = newR;
      e.length = newR * delta;
    } else if (e.kind == EntityKind::Spiral) {
      return fail("entity " + std::to_string(i + 1) + " is a spiral; GoSurvey does not offset spirals");
    }
    e.locks = 0;
    e.constraint = i == 0 ? Entity::Constraint::Fixed : Entity::Constraint::FloatOnPrev;
    if (!made.AppendRaw(e)) return fail("entity " + std::to_string(i + 1) + " could not be offset");
  }
  made.id = out->id;
  made.name = out->name;
  made.description = out->description;
  made.layer = out->layer;
  made.style = out->style;
  made.type = AlignmentType::Offset;
  made.startingStation = parent.startingStation;  // GoSurvey rule: stationing starts where the parent's does
  made.parentId = parent.id;
  made.offsetDistance = distance;
  *out = std::move(made);
  return true;
}

// ---------------------------------------------------------------- intersections (REQ-489)

Alignment MakeLineObject(Point2 a, Point2 b) {
  Alignment o;
  const double dx = b.x - a.x, dy = b.y - a.y;
  (void)o.AppendTangent(a, std::atan2(dx, dy), std::hypot(dx, dy));
  return o;
}

Alignment MakeCircleObject(Point2 c, double r, double startAngleCcw, double sweepCcw) {
  Alignment o;
  Entity e;
  e.kind = EntityKind::Arc;
  e.radius = r;
  e.length = r * std::fabs(sweepCcw);
  const double a0 = sweepCcw >= 0.0 ? startAngleCcw : startAngleCcw + sweepCcw;  // always run the arc CCW from a0
  e.start = {c.x + r * std::cos(a0), c.y + r * std::sin(a0)};
  e.right = false;
  e.startAzimuth = NormAz(std::atan2(-std::sin(a0), std::cos(a0)));
  if (sweepCcw < 0.0) {  // clockwise: start at the CCW end, run right
    const double a1 = a0 + std::fabs(sweepCcw);
    e.start = {c.x + r * std::cos(a1), c.y + r * std::sin(a1)};
    e.right = true;
    e.startAzimuth = NormAz(std::atan2(std::sin(a1), -std::cos(a1)));
  }
  (void)o.AppendRaw(e);
  return o;
}

namespace {

struct Cand {
  Point2 p;
  double sA = 0.0;  ///< Distance along entity A.
  double sB = 0.0;
  bool tangential = false;
};

/// Distance along an arc entity (from its start) of a point known to lie on its circle; -1 if outside the sweep.
double ArcParam(const Entity& e, Point2 p, Point2 centre) {
  const double sgn = e.right ? 1.0 : -1.0;
  const double a0 = std::atan2(e.start.x - centre.x, e.start.y - centre.y);
  const double ap = std::atan2(p.x - centre.x, p.y - centre.y);
  double phi = std::fmod(sgn * (ap - a0), kTwoPi);
  if (phi < 0.0) phi += kTwoPi;
  const double sweep = e.length / e.radius;
  constexpr double kTol = 1e-9;
  if (phi >= kTwoPi - kTol) phi = 0.0;
  if (phi > sweep + kTol) return -1.0;
  return std::min(phi * e.radius, e.length);
}

Point2 CentreOf(const Entity& e) {
  const double sgn = e.right ? 1.0 : -1.0;
  return {e.start.x + sgn * e.radius * std::cos(e.startAzimuth), e.start.y - sgn * e.radius * std::sin(e.startAzimuth)};
}

void LineLine(const Entity& a, const Entity& b, std::vector<Cand>* out, std::vector<IntersectionOverlap>* overlaps, double baseA) {
  const double d1x = std::sin(a.startAzimuth), d1y = std::cos(a.startAzimuth);
  const double d2x = std::sin(b.startAzimuth), d2y = std::cos(b.startAzimuth);
  const double cross = d1x * d2y - d1y * d2x;
  const double rx = b.start.x - a.start.x, ry = b.start.y - a.start.y;
  constexpr double kTol = 1e-9;
  if (std::fabs(cross) < 1e-12) {
    if (std::fabs(rx * d1y - ry * d1x) > 1e-7) return;  // parallel, not collinear
    // Collinear: project B's ends onto A and report the shared range.
    const double t0 = rx * d1x + ry * d1y;
    const double t1 = t0 + b.length * (d1x * d2x + d1y * d2y);
    const double lo = std::max(0.0, std::min(t0, t1)), hi = std::min(a.length, std::max(t0, t1));
    if (hi - lo > kTol && overlaps != nullptr) overlaps->push_back({baseA + lo, baseA + hi});
    if (std::fabs(hi - lo) <= kTol && hi >= -kTol && lo <= a.length + kTol) {  // touch at one end
      Cand c;
      c.sA = lo;
      c.p = {a.start.x + lo * d1x, a.start.y + lo * d1y};
      c.sB = std::hypot(c.p.x - b.start.x, c.p.y - b.start.y);
      out->push_back(c);
    }
    return;
  }
  const double t = (rx * d2y - ry * d2x) / cross;
  const double u = (rx * d1y - ry * d1x) / cross;
  if (t < -kTol || t > a.length + kTol || u < -kTol || u > b.length + kTol) return;
  Cand c;
  c.sA = std::clamp(t, 0.0, a.length);
  c.sB = std::clamp(u, 0.0, b.length);
  c.p = {a.start.x + t * d1x, a.start.y + t * d1y};
  out->push_back(c);
}

void LineArc(const Entity& line, const Entity& arc, std::vector<Cand>* out, bool lineIsA) {
  const Point2 c = CentreOf(arc);
  const double dx = std::sin(line.startAzimuth), dy = std::cos(line.startAzimuth);
  const double fx = line.start.x - c.x, fy = line.start.y - c.y;
  const double b = fx * dx + fy * dy;
  const double disc = b * b - (fx * fx + fy * fy - arc.radius * arc.radius);
  constexpr double kTol = 1e-9;
  if (disc < -1e-9 * std::max(1.0, arc.radius * arc.radius)) return;
  const double root = std::sqrt(std::max(0.0, disc));
  const bool tangential = root < 1e-6 * std::max(1.0, arc.radius);
  for (const double t : tangential ? std::vector<double>{-b} : std::vector<double>{-b - root, -b + root}) {
    if (t < -kTol || t > line.length + kTol) continue;
    const Point2 p{line.start.x + t * dx, line.start.y + t * dy};
    const double sArc = ArcParam(arc, p, c);
    if (sArc < 0.0) continue;
    Cand cd;
    cd.p = p;
    cd.tangential = tangential;
    const double sLine = std::clamp(t, 0.0, line.length);
    cd.sA = lineIsA ? sLine : sArc;
    cd.sB = lineIsA ? sArc : sLine;
    out->push_back(cd);
  }
}

void ArcArc(const Entity& a, const Entity& b, std::vector<Cand>* out) {
  const Point2 ca = CentreOf(a), cb = CentreOf(b);
  const double dx = cb.x - ca.x, dy = cb.y - ca.y;
  const double d = std::hypot(dx, dy);
  const double r1 = a.radius, r2 = b.radius;
  if (d < 1e-12) return;  // concentric: no isolated points
  const double tolR = 1e-9 * std::max(r1, r2);
  if (d > r1 + r2 + tolR || d < std::fabs(r1 - r2) - tolR) return;
  const double x = (d * d + r1 * r1 - r2 * r2) / (2.0 * d);
  const double h2 = r1 * r1 - x * x;
  const bool tangential = h2 < 1e-12 * std::max(1.0, r1 * r1);
  const double h = std::sqrt(std::max(0.0, h2));
  const double ux = dx / d, uy = dy / d;
  const Point2 mid{ca.x + x * ux, ca.y + x * uy};
  const Point2 pts[2] = {{mid.x - h * uy, mid.y + h * ux}, {mid.x + h * uy, mid.y - h * ux}};
  for (int k = 0; k < (tangential ? 1 : 2); ++k) {
    const double sa = ArcParam(a, pts[k], ca), sb = ArcParam(b, pts[k], cb);
    if (sa < 0.0 || sb < 0.0) continue;
    Cand c;
    c.p = pts[k];
    c.sA = sa;
    c.sB = sb;
    c.tangential = tangential;
    out->push_back(c);
  }
}

/// Newton's method on "the two paths are at the same place": moves a crossing found on a spiral's chords onto the
/// spiral itself. Leaves \p c alone where the paths only touch, or never quite meet.
void SettleCrossing(const Entity& a, const Entity& b, Cand* c) {
  assert(c != nullptr);
  double sA = std::clamp(c->sA, 0.0, a.length), sB = std::clamp(c->sB, 0.0, b.length);
  constexpr int kMaxSteps = 20;
  for (int step = 0; step < kMaxSteps; ++step) {
    const Point2 da = Displacement(a, sA), db = Displacement(b, sB);
    // Start to start first: at state-plane coordinates the sums would lose the last digits.
    const double gx = (b.start.x - a.start.x) + (db.x - da.x), gy = (b.start.y - a.start.y) + (db.y - da.y);
    if (std::hypot(gx, gy) < 1e-10) {
      c->sA = sA;
      c->sB = sB;
      c->p = {a.start.x + da.x, a.start.y + da.y};
      return;
    }
    const double azA = AzimuthAt(a, sA), azB = AzimuthAt(b, sB);
    const double cross = std::sin(azB - azA);
    if (std::fabs(cross) < 1e-6) return;
    const double nextA = std::clamp(sA + (gy * std::sin(azB) - gx * std::cos(azB)) / cross, 0.0, a.length);
    const double nextB = std::clamp(sB + (gy * std::sin(azA) - gx * std::cos(azA)) / cross, 0.0, b.length);
    if (std::fabs(nextA - sA) + std::fabs(nextB - sB) < 1e-13) {  // stopped at an end, or as close as doubles go
      if (std::hypot(gx, gy) > 1e-8) return;
      c->sA = nextA;
      c->sB = nextB;
      c->p = {a.start.x + da.x, a.start.y + da.y};
      return;
    }
    sA = nextA;
    sB = nextB;
  }
}

void IntersectSpiralWithEntity(const Alignment& alA, int idxA, const Alignment& alB, int idxB,
                               std::vector<Cand>* out) {
  const Entity& ea = alA.Entities()[static_cast<size_t>(idxA)];
  const Entity& eb = alB.Entities()[static_cast<size_t>(idxB)];
  auto chordsOf = [](const Alignment& al, int idx) {
    const Entity& e = al.Entities()[static_cast<size_t>(idx)];
    constexpr double kTol = 1e-4;
    const std::vector<Point2> pts = al.SampleEntityForDisplay(idx, kTol);
    std::vector<std::pair<Entity, double>> segs;
    if (pts.size() < 2) return segs;
    segs.reserve(pts.size() - 1);
    std::vector<double> chordStations(pts.size(), 0.0);
    double chordLength = 0.0;
    for (size_t k = 1; k < pts.size(); ++k)
      chordLength += std::hypot(pts[k].x - pts[k - 1].x, pts[k].y - pts[k - 1].y);
    double walked = 0.0;
    for (size_t k = 1; k < pts.size(); ++k) {
      walked += std::hypot(pts[k].x - pts[k - 1].x, pts[k].y - pts[k - 1].y);
      chordStations[k] = chordLength > 0.0 ? e.length * walked / chordLength : 0.0;
    }
    for (size_t k = 0; k + 1 < pts.size(); ++k) {
      const double dx = pts[k + 1].x - pts[k].x, dy = pts[k + 1].y - pts[k].y;
      const double len = std::hypot(dx, dy);
      if (!(len > 1e-12)) continue;
      Entity seg;
      seg.kind = EntityKind::Line;
      seg.start = pts[k];
      seg.startAzimuth = std::atan2(dx, dy);
      seg.length = len;
      const double s0 = chordStations[k];
      segs.emplace_back(seg, s0);
    }
    return segs;
  };
  if (ea.kind == EntityKind::Spiral && eb.kind != EntityKind::Spiral) {
    for (const auto& [seg, s0] : chordsOf(alA, idxA)) {
      std::vector<Cand> sub;
      if (eb.kind == EntityKind::Line) LineLine(seg, eb, &sub, nullptr, 0.0);
      else LineArc(seg, eb, &sub, true);
      for (Cand c : sub) {
        c.sA += s0;
        out->push_back(c);
      }
    }
    if (eb.kind == EntityKind::Line) {
      const auto pts = alA.SampleEntityForDisplay(idxA, 1e-4);
      const Entity& spiral = alA.Entities()[static_cast<size_t>(idxA)];
      const double dx = std::sin(eb.startAzimuth), dy = std::cos(eb.startAzimuth);
      const double chordLength = [&] {
        double total = 0.0;
        for (size_t k = 1; k < pts.size(); ++k)
          total += std::hypot(pts[k].x - pts[k - 1].x, pts[k].y - pts[k - 1].y);
        return total;
      }();
      if (pts.size() >= 3 && chordLength > 0.0) {
        auto signedDistance = [&](Point2 p) { return (p.x - eb.start.x) * dy - (p.y - eb.start.y) * dx; };
        double walked = 0.0;
        std::vector<double> samples(pts.size(), 0.0);
        for (size_t k = 1; k < pts.size(); ++k) {
          walked += std::hypot(pts[k].x - pts[k - 1].x, pts[k].y - pts[k - 1].y);
          samples[k] = spiral.length * walked / chordLength;
        }
        for (size_t k = 1; k + 1 < pts.size(); ++k) {
          const double d0 = signedDistance(pts[k - 1]), d1 = signedDistance(pts[k]), d2 = signedDistance(pts[k + 1]);
          if ((d1 - d0) * (d2 - d1) > 0.0) continue;
          double lo = samples[k - 1], hi = samples[k + 1];
          constexpr double phi = 0.6180339887498948482;
          double x1 = hi - phi * (hi - lo), x2 = lo + phi * (hi - lo);
          auto absDistance = [&](double s) { return std::fabs(signedDistance(alA.PointAtEntityDistance(idxA, s))); };
          double f1 = absDistance(x1), f2 = absDistance(x2);
          for (int iter = 0; iter < 36; ++iter) {
            if (f1 <= f2) { hi = x2; x2 = x1; f2 = f1; x1 = hi - phi * (hi - lo); f1 = absDistance(x1); }
            else { lo = x1; x1 = x2; f1 = f2; x2 = lo + phi * (hi - lo); f2 = absDistance(x2); }
          }
          const double s = f1 <= f2 ? x1 : x2;
          const Point2 p = alA.PointAtEntityDistance(idxA, s);
          const double along = (p.x - eb.start.x) * dx + (p.y - eb.start.y) * dy;
          if (std::min(f1, f2) <= 1e-7 && along >= -1e-8 && along <= eb.length + 1e-8)
            out->push_back({p, s, std::clamp(along, 0.0, eb.length), true});
        }
      }
    }
  } else if (eb.kind == EntityKind::Spiral && ea.kind != EntityKind::Spiral) {
    for (const auto& [seg, s0] : chordsOf(alB, idxB)) {
      std::vector<Cand> sub;
      if (ea.kind == EntityKind::Line) LineLine(ea, seg, &sub, nullptr, 0.0);
      else LineArc(seg, ea, &sub, false);
      for (Cand c : sub) {
        c.sB += s0;
        out->push_back(c);
      }
    }
    if (ea.kind == EntityKind::Line) {
      const auto pts = alB.SampleEntityForDisplay(idxB, 1e-4);
      const Entity& spiral = alB.Entities()[static_cast<size_t>(idxB)];
      const double dx = std::sin(ea.startAzimuth), dy = std::cos(ea.startAzimuth);
      double chordLength = 0.0;
      for (size_t k = 1; k < pts.size(); ++k)
        chordLength += std::hypot(pts[k].x - pts[k - 1].x, pts[k].y - pts[k - 1].y);
      if (pts.size() >= 3 && chordLength > 0.0) {
        auto signedDistance = [&](Point2 p) { return (p.x - ea.start.x) * dy - (p.y - ea.start.y) * dx; };
        std::vector<double> samples(pts.size(), 0.0);
        double walked = 0.0;
        for (size_t k = 1; k < pts.size(); ++k) {
          walked += std::hypot(pts[k].x - pts[k - 1].x, pts[k].y - pts[k - 1].y);
          samples[k] = spiral.length * walked / chordLength;
        }
        for (size_t k = 1; k + 1 < pts.size(); ++k) {
          const double d0 = signedDistance(pts[k - 1]), d1 = signedDistance(pts[k]), d2 = signedDistance(pts[k + 1]);
          if ((d1 - d0) * (d2 - d1) > 0.0) continue;
          double lo = samples[k - 1], hi = samples[k + 1];
          constexpr double phi = 0.6180339887498948482;
          double x1 = hi - phi * (hi - lo), x2 = lo + phi * (hi - lo);
          auto absDistance = [&](double s) { return std::fabs(signedDistance(alB.PointAtEntityDistance(idxB, s))); };
          double f1 = absDistance(x1), f2 = absDistance(x2);
          for (int iter = 0; iter < 36; ++iter) {
            if (f1 <= f2) { hi = x2; x2 = x1; f2 = f1; x1 = hi - phi * (hi - lo); f1 = absDistance(x1); }
            else { lo = x1; x1 = x2; f1 = f2; x2 = lo + phi * (hi - lo); f2 = absDistance(x2); }
          }
          const double s = f1 <= f2 ? x1 : x2;
          const Point2 p = alB.PointAtEntityDistance(idxB, s);
          const double along = (p.x - ea.start.x) * dx + (p.y - ea.start.y) * dy;
          if (std::min(f1, f2) <= 1e-7 && along >= -1e-8 && along <= ea.length + 1e-8)
            out->push_back({p, std::clamp(along, 0.0, ea.length), s, true});
        }
      }
    }
  } else {
    const auto segsA = chordsOf(alA, idxA);
    const auto segsB = chordsOf(alB, idxB);
    for (const auto& [sa, s0a] : segsA) {
      for (const auto& [sb, s0b] : segsB) {
        std::vector<Cand> sub;
        LineLine(sa, sb, &sub, nullptr, 0.0);
        for (Cand c : sub) {
          c.sA += s0a;
          c.sB += s0b;
          out->push_back(c);
        }
      }
    }
  }
}

}  // namespace

std::vector<Intersection> IntersectAlignments(const Alignment& a, const Alignment& b,
                                              std::vector<IntersectionOverlap>* overlaps) {
  std::vector<Intersection> result;
  for (size_t i = 0; i < a.Entities().size(); ++i) {
    const Entity& ea = a.Entities()[i];
    const double baseA = a.EntityStartStation(static_cast<int>(i));
    for (size_t j = 0; j < b.Entities().size(); ++j) {
      const Entity& eb = b.Entities()[j];
      const double baseB = b.EntityStartStation(static_cast<int>(j));
      std::vector<Cand> cs;
      if (ea.kind == EntityKind::Spiral || eb.kind == EntityKind::Spiral) {
        IntersectSpiralWithEntity(a, static_cast<int>(i), b, static_cast<int>(j), &cs);
        for (Cand& c : cs)
          if (!c.tangential) SettleCrossing(ea, eb, &c);
      } else if (ea.kind == EntityKind::Line && eb.kind == EntityKind::Line) LineLine(ea, eb, &cs, overlaps, baseA);
      else if (ea.kind == EntityKind::Line) LineArc(ea, eb, &cs, true);
      else if (eb.kind == EntityKind::Line) LineArc(eb, ea, &cs, false);
      else ArcArc(ea, eb, &cs);
      for (const Cand& c : cs) {
        Intersection it;
        it.point = c.p;
        it.stationA = baseA + c.sA;
        it.stationB = baseB + c.sB;
        it.tangential = c.tangential;
        const double azA = a.GetBearingAtStation(it.stationA), azB = b.GetBearingAtStation(it.stationB);
        double ang = std::fabs(NormAz(azA) - NormAz(azB));
        if (ang > kPi) ang = kTwoPi - ang;
        if (ang > kPi * 0.5) ang = kPi - ang;
        it.angle = ang;
        // The same crossing found at a junction of two entities is one intersection.
        bool dup = false;
        for (const Intersection& q : result) {
          if (std::hypot(q.point.x - it.point.x, q.point.y - it.point.y) < 1e-7) {
            dup = true;
            break;
          }
        }
        if (!dup) result.push_back(it);
      }
    }
  }
  std::sort(result.begin(), result.end(), [](const Intersection& x, const Intersection& y) { return x.stationA < y.stationA; });
  return result;
}

}  // namespace alignment

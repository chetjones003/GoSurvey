#pragma once

// The parallel of a polyline or an ellipse at an exact distance (issue #1908). OFFSET and its live preview share it.
// A positive distance is to the left of the direction the polyline is drawn in, and outside an ellipse.

#include "modify/CadPolylineSpan.hpp"

#include <GoSurvey/Geometry/spline.hpp>
#include <GoSurvey/Math/ucs.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace pathoffset {

struct Dir {
  double x = 0.0, y = 0.0;
};
inline double Dot(const Dir& a, const Dir& b) { return a.x * b.x + a.y * b.y; }
inline double Cross(const Dir& a, const Dir& b) { return a.x * b.y - a.y * b.x; }

/// One segment of the source polyline, and how far its two ends slide along the parallel to meet their neighbours.
struct Piece {
  size_t from = 0;        ///< Source corner it leaves.
  double length = 0.0;    ///< Straight only.
  double radius = 0.0;    ///< 0 for a straight segment.
  double sweep = 0.0;     ///< Arc only, always positive.
  double turn = 0.0;      ///< +1 for an arc curving left, -1 right, 0 straight.
  Dir startLeft, endLeft; ///< Unit left normals at the two ends.
  double startSlide = 0.0, endSlide = 0.0;  ///< Straight: feet. Arc: radians. Positive is forward.
};

/// Where two neighbouring parallels meet, measured from their shared source corner.
struct Meeting {
  bool found = false;
  Dir at;
};

/// \p line is the straight one's left normal; \p arc is the curved one, whose left normal at the corner is \p m.
inline Meeting MeetLineArc(const Dir& line, const Piece& arc, const Dir& m, double d) {
  const Dir along{line.y, -line.x};
  const double r = arc.radius - arc.turn * d;
  // The gap between the line and the arc's far side. Written with 1 - cos so a tangent joint loses no digits.
  const double sine = Cross(line, m), cosine = Dot(line, m);
  const double gap = arc.radius * (cosine > 0.0 ? sine * sine / (1.0 + cosine) : 1.0 - cosine);
  const double square = gap * (2.0 * r - gap);
  if (square < 0.0)
    return {};
  const double centre = arc.turn * arc.radius * Dot(along, m);  // along the line, from the corner to the arc's centre
  const double t = centre + (centre > 0.0 ? -1.0 : 1.0) * std::sqrt(square);
  return {true, {line.x * d + along.x * t, line.y * d + along.y * t}};
}

inline Meeting MeetArcArc(const Piece& a, const Dir& ma, const Piece& b, const Dir& mb, double d) {
  const double ra = a.turn * a.radius, rb = b.turn * b.radius;
  const Dir ca{ma.x * ra, ma.y * ra}, cb{mb.x * rb, mb.y * rb}, between{cb.x - ca.x, cb.y - ca.y};
  const double apart = std::hypot(between.x, between.y);
  if (apart <= 1e-12 * (a.radius + b.radius))
    return {true, {ma.x * d, ma.y * d}};  // two parts of one circle
  const Dir u{between.x / apart, between.y / apart}, v{-u.y, u.x};
  const double foot = -Dot(ca, u), side = -Dot(ca, v), change = (ra - rb) / apart;
  const double newFoot = foot - d * change;
  double square = side * side + d * d * (1.0 - change * change) - 2.0 * d * (ra - foot * change);
  if (square < 0.0 && square > -1e-12 * (ra * ra + rb * rb))
    square = 0.0;
  if (square < 0.0)
    return {};
  const double newSide = (side < 0.0 ? -1.0 : 1.0) * std::sqrt(square);
  return {true, {ca.x + u.x * newFoot + v.x * newSide, ca.y + u.y * newFoot + v.y * newSide}};
}

inline Meeting Meet(const Piece& a, const Piece& b, double d) {
  const Dir &p = a.endLeft, &q = b.startLeft;
  if (a.turn == 0.0 && b.turn == 0.0) {
    const double open = 1.0 + Dot(p, q);
    if (open < 1e-9)
      return {};  // the line doubles back on itself
    return {true, {d * (p.x + q.x) / open, d * (p.y + q.y) / open}};
  }
  if (a.turn == 0.0)
    return MeetLineArc(p, b, q, d);
  if (b.turn == 0.0)
    return MeetLineArc(q, a, p, d);
  return MeetArcArc(a, p, b, q, d);
}

/// How far along \p piece's parallel \p at sits from that end's own parallel point. \p at is from the source corner.
inline double Slide(const Piece& piece, const Dir& left, const Dir& at, double d) {
  if (piece.turn == 0.0)
    return at.x * left.y - at.y * left.x;
  const double r = piece.turn * piece.radius;
  const Dir was{left.x * (d - r), left.y * (d - r)}, now{at.x - left.x * r, at.y - left.y * r};
  return piece.turn * std::atan2(Cross(was, now), Dot(was, now));
}

/// \p src moved \p d to its left, arcs staying arcs about the same centres. False, with the reason, when no such
/// polyline exists.
inline bool OffsetPolyline(const PolyVerts& src, bool closed, double d, PolyVerts* out, std::string* why) {
  std::vector<Piece> pieces;
  for (size_t i = 0; i < PolySegmentCount(src, closed); ++i) {
    const PolyVert &a = src[i], &b = src[(i + 1) % src.size()];
    if (a.TiltedArc())
      return *why = "the polyline has an arc on a tilted plane.", false;
    Piece piece;
    piece.from = i;
    piece.length = std::hypot(b.x - a.x, b.y - a.y);
    if (piece.length < 1e-9)
      continue;  // a repeated corner has no direction to move in
    const Dir chordLeft{-(b.y - a.y) / piece.length, (b.x - a.x) / piece.length};
    piece.startLeft = piece.endLeft = chordLeft;
    if (std::fabs(a.bulge) > 1e-9) {
      const double half = 2.0 * std::atan(a.bulge), c = std::cos(half), s = std::sin(half);
      piece.turn = a.bulge > 0.0 ? 1.0 : -1.0;
      piece.sweep = 2.0 * std::fabs(half);
      piece.radius = piece.length / (2.0 * std::fabs(s));
      piece.startLeft = {chordLeft.x * c + chordLeft.y * s, chordLeft.y * c - chordLeft.x * s};
      piece.endLeft = {chordLeft.x * c - chordLeft.y * s, chordLeft.y * c + chordLeft.x * s};
      if (piece.radius - piece.turn * d <= 1e-6)
        return *why = "the distance is not smaller than the radius of one of its arcs.", false;
    }
    pieces.push_back(piece);
  }
  if (pieces.empty())
    return *why = "the polyline has no length.", false;

  // Work out every corner first: the shared point, or an arc about the source corner where the two parallels miss.
  struct Corner {
    Dir end, start;
    double bulge = 0.0;  ///< Of the arc from end to start; 0 when they are one point.
  };
  std::vector<Corner> corners(pieces.size());  // corners[i] is between pieces i and i + 1
  const size_t joints = closed ? pieces.size() : pieces.size() - 1;
  for (size_t i = 0; i < joints; ++i) {
    Piece &a = pieces[i], &b = pieces[(i + 1) % pieces.size()];
    const Dir &p = a.endLeft, &q = b.startLeft;
    const Meeting m = Meet(a, b, d);
    if (m.found) {
      corners[i] = {m.at, m.at, 0.0};
      a.endSlide = Slide(a, p, m.at, d);
      b.startSlide = Slide(b, q, m.at, d);
      continue;
    }
    const double angle = Dot(p, q) < 0.0 && std::fabs(Cross(p, q)) < 1e-9 ? (d > 0.0 ? -3.14159265358979323846 : 3.14159265358979323846)
                                                                        : std::atan2(Cross(p, q), Dot(p, q));
    if (angle * d > 0.0)
      return *why = "the distance is too large for the polyline to keep its shape.", false;
    corners[i] = {{p.x * d, p.y * d}, {q.x * d, q.y * d}, std::tan(angle / 4.0)};
  }

  out->clear();
  const auto add = [&](size_t corner, const Dir& at, double bulge) {
    PolyVert v = src[corner];
    v.x += at.x;
    v.y += at.y;
    v.bulge = bulge;
    out->push_back(v);
  };
  for (size_t i = 0; i < pieces.size(); ++i) {
    const Piece& piece = pieces[i];
    double bulge = 0.0;
    if (piece.turn == 0.0) {
      if (piece.length + piece.endSlide - piece.startSlide <= 1e-9)
        return *why = "the distance is too large for the polyline to keep its shape.", false;
    } else {
      const double sweep = piece.sweep + piece.endSlide - piece.startSlide;
      if (sweep <= 1e-12 || sweep >= 6.28318530717958)
        return *why = "the distance is too large for the polyline to keep its shape.", false;
      bulge = piece.turn * std::tan(sweep / 4.0);
    }
    const bool first = i == 0 && !closed;
    const Corner& before = corners[(i + pieces.size() - 1) % pieces.size()];
    add(piece.from, first ? Dir{piece.startLeft.x * d, piece.startLeft.y * d} : before.start, bulge);
    if (i < joints && corners[i].bulge != 0.0)
      add((piece.from + 1) % src.size(), corners[i].end, corners[i].bulge);
  }
  if (!closed)
    add(pieces.back().from + 1, {pieces.back().endLeft.x * d, pieces.back().endLeft.y * d}, 0.0);
  return true;
}

/// Which side of the polyline (px,py) is on: +1 left, -1 right.
inline double PolylineSide(const PolyVerts& p, bool closed, double px, double py) {
  double best = -1.0, side = 1.0;
  Dir summed;
  for (size_t i = 0; i < PolySegmentCount(p, closed); ++i) {
    const PolyVert &a = p[i], &b = p[(i + 1) % p.size()];
    const double length = std::hypot(b.x - a.x, b.y - a.y);
    if (length < 1e-9)
      continue;
    const BulgePoint q = ClosestPointOnBulgeSegment(a.x, a.y, b.x, b.y, a.bulge, px, py);
    const double turned = 2.0 * std::atan(a.bulge) * (2.0 * q.fraction - 1.0), c = std::cos(turned), s = std::sin(turned);
    const Dir chordLeft{-(b.y - a.y) / length, (b.x - a.x) / length};
    const Dir left{chordLeft.x * c - chordLeft.y * s, chordLeft.y * c + chordLeft.x * s}, away{px - q.x, py - q.y};
    const double distance = std::hypot(away.x, away.y);
    // Beyond a corner both of its segments are equally near, and only their two normals together tell the side.
    const bool tie = best >= 0.0 && std::fabs(distance - best) <= 1e-9 * (1.0 + best);
    if (!tie && best >= 0.0 && distance > best)
      continue;
    summed = tie ? Dir{summed.x + left.x, summed.y + left.y} : left;
    best = tie ? std::min(best, distance) : distance;
    side = Dot(summed, away) >= 0.0 ? 1.0 : -1.0;
  }
  return side;
}

/// The curve exactly \p d outside (negative: inside) an ellipse. It is not an ellipse, so it comes back as a closed
/// spline that stays within a millionth of the true parallel.
inline bool OffsetEllipse(const CadEllipse& e, double d, spline::Spline* out, std::string* why) {
  const double a = std::hypot(e.majVx, e.majVy), b = a * e.ratio, small = std::min(a, b), large = std::max(a, b);
  if (small < 1e-8)
    return *why = "degenerate ellipse.", false;
  if (small * small / large + d <= 1e-6)
    return *why = "the distance is not smaller than the ellipse's tightest radius.", false;
  const ucs::Ucs plane = CurvePlane(e);
  const Dir u{e.majVx / a, e.majVy / a};
  const auto at = [&](double t) {
    const double c = std::cos(t), s = std::sin(t), n = std::hypot(b * c, a * s);
    return Dir{a * c + d * b * c / n, b * s + d * a * s / n};
  };
  constexpr double kTwoPi = 6.28318530717958647692;
  for (int count = 64;; count *= 2) {
    std::vector<ray3d::Vec3> fit;
    for (int i = 0; i < count; ++i) {
      const Dir p = at(kTwoPi * i / count);
      fit.push_back({p.x, p.y, 0.0});
    }
    if (!spline::MakeFit(fit, true, out, why))
      return false;
    const double from = spline::DomainMin(*out), step = (spline::DomainMax(*out) - from) / count;
    double worst = 0.0;
    for (int i = 0; i < count; ++i) {
      const ray3d::Vec3 p = spline::Evaluate(*out, from + step * (i + 0.5));
      const Dir q = at(kTwoPi * (i + 0.5) / count);
      worst = std::max(worst, std::hypot(p.x - q.x, p.y - q.y));
    }
    if (worst > 1e-6 && count < 2048)
      continue;
    spline::MapPoints(out, [&](const ray3d::Vec3& p) {
      return ucs::PlaneToWorld(plane, ucs::Point2D{p.x * u.x - p.y * u.y, p.x * u.y + p.y * u.x});
    });
    return true;
  }
}

/// +1 when (px,py) is outside a plan-view ellipse.
inline double EllipseSide(const CadEllipse& e, double px, double py) {
  const double a = std::hypot(e.majVx, e.majVy);
  if (a < 1e-8 || !(e.ratio > 0.0))
    return 1.0;
  const Dir u{e.majVx / a, e.majVy / a}, p{px - e.cx, py - e.cy};
  return std::hypot(Dot(p, u) / a, Cross(u, p) / (a * e.ratio)) >= 1.0 ? 1.0 : -1.0;
}

}  // namespace pathoffset

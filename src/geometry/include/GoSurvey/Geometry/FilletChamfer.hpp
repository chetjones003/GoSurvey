#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

// FILLET and CHAMFER geometry in one plane, in closed form. The picks only say which parts to keep; every distance is
// measured from where the two curves (run on past their ends if need be) cross.

/// A picked line or arc. \c a and \c b are the line's ends; an arc is its circle, start and signed sweep.
struct FilletCurve {
  bool isLine = true;
  double ax = 0.0, ay = 0.0, bx = 0.0, by = 0.0;
  double cx = 0.0, cy = 0.0, r = 0.0, startRad = 0.0, sweepRad = 0.0;
};

struct FilletPoint {
  double x = 0.0, y = 0.0;
};

/// Where one curve now ends, and which of its ends moves there (the first: a line's \c a, an arc's start).
struct FilletCut {
  double x = 0.0, y = 0.0;
  bool movesFirst = false;
};

/// A finished corner. The arc runs from \c cut[0] to \c cut[1]; a chamfer leaves it unset.
struct FilletCorner {
  FilletCut cut[2];
  double cx = 0.0, cy = 0.0, r = 0.0, startRad = 0.0, sweepRad = 0.0;
};

enum class FilletFit {
  Ok,
  NoCorner,  ///< parallel lines, or curves no arc of this radius can touch
  TooLarge,  ///< the corner needs more of a line than there is
};

/// A line must keep at least this much. It is far below anything drawn and far above rounding at state-plane size.
inline constexpr double kFilletLeastKept = 1e-6;
inline constexpr double kFilletTwoPi = 6.28318530717958647692;

/// Counter-clockwise turn from \p from to \p to, in [0, 2 pi).
inline double FilletCcwAngleDelta(double from, double to) {
  const double d = std::fmod(to - from, kFilletTwoPi);
  return d < 0.0 ? d + kFilletTwoPi : d;
}

inline FilletPoint FilletLineDirection(const FilletCurve& c) {
  const double len = std::hypot(c.bx - c.ax, c.by - c.ay);
  return len > 0.0 ? FilletPoint{(c.bx - c.ax) / len, (c.by - c.ay) / len} : FilletPoint{};
}

/// How far along \p c's direction from \p from the point \p to lies.
inline double FilletAlong(const FilletPoint& u, double fromX, double fromY, double toX, double toY) {
  return (toX - fromX) * u.x + (toY - fromY) * u.y;
}

/// True when two lines point the same or opposite ways to within 1e-4 radian: FILLET caps those with a semicircle.
inline bool FilletLinesAreParallel(const FilletCurve& c1, const FilletCurve& c2) {
  const FilletPoint u = FilletLineDirection(c1), v = FilletLineDirection(c2);
  return std::fabs(u.x * v.y - u.y * v.x) < 1e-4;
}

/// Where two curves cross, each run on without end.
inline std::vector<FilletPoint> FilletCrossings(const FilletCurve& c1, const FilletCurve& c2) {
  if (!c1.isLine && c2.isLine)
    return FilletCrossings(c2, c1);
  if (c1.isLine && c2.isLine) {
    const FilletPoint u = FilletLineDirection(c1), v = FilletLineDirection(c2);
    const double det = u.x * v.y - u.y * v.x;
    if (std::fabs(det) < 1e-12)
      return {};
    const double t = ((c2.ax - c1.ax) * v.y - (c2.ay - c1.ay) * v.x) / det;
    return {{c1.ax + t * u.x, c1.ay + t * u.y}};
  }
  // From the foot on the line (or on the line joining the centres), half a chord each way.
  FilletPoint foot, u;
  double half2 = 0.0;
  if (c1.isLine) {
    u = FilletLineDirection(c1);
    const double t = FilletAlong(u, c1.ax, c1.ay, c2.cx, c2.cy);
    const double off = (c2.cx - c1.ax) * u.y - (c2.cy - c1.ay) * u.x;
    foot = {c1.ax + t * u.x, c1.ay + t * u.y};
    half2 = (c2.r - off) * (c2.r + off);
  } else {
    const double dx = c2.cx - c1.cx, dy = c2.cy - c1.cy, d = std::hypot(dx, dy);
    if (d < 1e-12)
      return {};
    const double t = 0.5 * (d + (c1.r - c2.r) * (c1.r + c2.r) / d);
    foot = {c1.cx + dx / d * t, c1.cy + dy / d * t};
    u = {-dy / d, dx / d};
    half2 = (c1.r - t) * (c1.r + t);
  }
  if (half2 < 0.0)
    return {};
  const double half = std::sqrt(half2);
  return {{foot.x + half * u.x, foot.y + half * u.y}, {foot.x - half * u.x, foot.y - half * u.y}};
}

/// Cuts line \p c at \p at and keeps the part that leaves it along \p sense times the line's own direction.
inline bool FilletCutLine(const FilletCurve& c, const FilletPoint& at, double sense, FilletCut* out) {
  const FilletPoint u = FilletLineDirection(c);
  const bool keepsLast = sense > 0.0;
  *out = {at.x, at.y, keepsLast};
  return sense * FilletAlong(u, at.x, at.y, keepsLast ? c.bx : c.ax, keepsLast ? c.by : c.ay) > kFilletLeastKept;
}

/// Which way along line \p c, from the crossing, the pick asks to keep (+1 toward \c b). The pick is first brought back
/// onto the line; one that lands on the crossing keeps the longer side.
inline double FilletPickSense(const FilletCurve& c, const FilletPoint& cross, const FilletPoint& pick) {
  const FilletPoint u = FilletLineDirection(c);
  const double len = std::hypot(c.bx - c.ax, c.by - c.ay);
  const double at = FilletAlong(u, c.ax, c.ay, cross.x, cross.y);
  const double t = std::clamp(FilletAlong(u, c.ax, c.ay, pick.x, pick.y), 0.0, len);
  return std::fabs(t - at) > 1e-9 ? (t > at ? 1.0 : -1.0) : (0.5 * len > at ? 1.0 : -1.0);
}

inline void FilletSetArc(FilletCorner* out, double cx, double cy, double r) {
  constexpr double kPi = 0.5 * kFilletTwoPi;
  out->cx = cx, out->cy = cy, out->r = r;
  out->startRad = std::atan2(out->cut[0].y - cy, out->cut[0].x - cx);
  const double turn = FilletCcwAngleDelta(out->startRad, std::atan2(out->cut[1].y - cy, out->cut[1].x - cx));
  out->sweepRad = turn > kPi ? turn - kFilletTwoPi : turn;
}

/// Two lines: the arc sits in the corner the picks name, r / tan(half the corner) back along each line.
inline FilletFit SolveLineFillet(const FilletCurve& c1, const FilletCurve& c2, double radius, const FilletPoint& pick1,
                                 const FilletPoint& pick2, FilletCorner* out) {
  const std::vector<FilletPoint> cross = FilletCrossings(c1, c2);
  if (cross.empty())
    return FilletFit::NoCorner;
  const FilletPoint p = cross[0];
  const double s1 = FilletPickSense(c1, p, pick1), s2 = FilletPickSense(c2, p, pick2);
  FilletPoint u = FilletLineDirection(c1), v = FilletLineDirection(c2);
  u = {u.x * s1, u.y * s1}, v = {v.x * s2, v.y * s2};
  const double dot = u.x * v.x + u.y * v.y, det = u.x * v.y - u.y * v.x;
  const double back = radius * (dot < 0.0 ? std::fabs(det) / (1.0 - dot) : (1.0 + dot) / std::fabs(det));
  const FilletPoint t1{p.x + u.x * back, p.y + u.y * back}, t2{p.x + v.x * back, p.y + v.y * back};
  if (!FilletCutLine(c1, t1, s1, &out->cut[0]) || !FilletCutLine(c2, t2, s2, &out->cut[1]))
    return FilletFit::TooLarge;
  const double side = det > 0.0 ? radius : -radius;
  FilletSetArc(out, t1.x - u.y * side, t1.y + u.x * side, radius);
  return FilletFit::Ok;
}

/// Radius 0 with an arc in the pair: both curves meet at the crossing nearest the picks. A line keeps its picked side.
/// An arc cut inside its length keeps the picked part; one run on to the crossing moves the end nearer the pick.
inline FilletFit SolveSharpCorner(const FilletCurve& c1, const FilletCurve& c2, const FilletPoint& pick1,
                                  const FilletPoint& pick2, FilletCorner* out) {
  const std::vector<FilletPoint> cross = FilletCrossings(c1, c2);
  if (cross.empty())
    return FilletFit::NoCorner;
  const auto far = [&](const FilletPoint& p) {
    return std::hypot(p.x - pick1.x, p.y - pick1.y) + std::hypot(p.x - pick2.x, p.y - pick2.y);
  };
  const FilletPoint p = far(cross[1]) < far(cross[0]) ? cross[1] : cross[0];
  const auto cut = [&p](const FilletCurve& c, const FilletPoint& pick, FilletCut* to) {
    if (c.isLine)
      return FilletCutLine(c, p, FilletPickSense(c, p, pick), to);
    const double sense = c.sweepRad < 0.0 ? -1.0 : 1.0, sweep = std::fabs(c.sweepRad);
    const auto along = [&](const FilletPoint& q) {
      const double angle = std::atan2(q.y - c.cy, q.x - c.cx);
      return sense > 0.0 ? FilletCcwAngleDelta(c.startRad, angle) : FilletCcwAngleDelta(angle, c.startRad);
    };
    const double at = along(p), picked = along(pick);
    *to = {p.x, p.y, at <= sweep ? picked >= at : picked <= 0.5 * sweep};
    return true;
  };
  return cut(c1, pick1, &out->cut[0]) && cut(c2, pick2, &out->cut[1]) ? FilletFit::Ok : FilletFit::TooLarge;
}

/// The arc of \p radius that joins two curves smoothly. Several arcs can touch a circle; the one whose ends are nearest
/// the picks is used.
inline FilletFit SolveFillet(const FilletCurve& c1, const FilletCurve& c2, double radius, const FilletPoint& pick1,
                             const FilletPoint& pick2, FilletCorner* out) {
  if (c1.isLine && c2.isLine)
    return SolveLineFillet(c1, c2, radius, pick1, pick2, out);
  if (radius <= 0.0)
    return SolveSharpCorner(c1, c2, pick1, pick2, out);

  // The arc's centre is one radius from each curve, so it is where the two curves, moved over by a radius, cross.
  const auto moved = [radius](FilletCurve c, double side) {
    if (c.isLine) {
      const FilletPoint u = FilletLineDirection(c);
      c.ax -= u.y * side * radius, c.bx -= u.y * side * radius;
      c.ay += u.x * side * radius, c.by += u.x * side * radius;
    } else {
      c.r += side * radius;
    }
    return c;
  };
  const auto touch = [](const FilletCurve& c, const FilletPoint& centre) -> FilletPoint {
    if (c.isLine) {
      const FilletPoint u = FilletLineDirection(c);
      const double t = FilletAlong(u, c.ax, c.ay, centre.x, centre.y);
      return {c.ax + t * u.x, c.ay + t * u.y};
    }
    const double dx = centre.x - c.cx, dy = centre.y - c.cy, d = std::hypot(dx, dy);
    return {c.cx + dx / d * c.r, c.cy + dy / d * c.r};
  };
  // Keeps the part of \p c that carries straight on from the arc, which leaves the touch point along (dx, dy).
  const auto cut = [](const FilletCurve& c, const FilletPoint& at, double dx, double dy, FilletCut* to) {
    if (c.isLine) {
      const FilletPoint u = FilletLineDirection(c);
      return FilletCutLine(c, at, u.x * dx + u.y * dy > 0.0 ? 1.0 : -1.0, to);
    }
    const bool ccw = (at.x - c.cx) * dy - (at.y - c.cy) * dx > 0.0;
    *to = {at.x, at.y, ccw == (c.sweepRad >= 0.0)};
    return true;
  };

  bool touches = false, found = false;
  double best = 0.0;
  for (const double side1 : {1.0, -1.0}) {
    for (const double side2 : {1.0, -1.0}) {
      const FilletCurve m1 = moved(c1, side1), m2 = moved(c2, side2);
      if ((!m1.isLine && m1.r <= kFilletLeastKept) || (!m2.isLine && m2.r <= kFilletLeastKept))
        continue;
      for (const FilletPoint& centre : FilletCrossings(m1, m2)) {
        touches = true;
        const FilletPoint t1 = touch(c1, centre), t2 = touch(c2, centre);
        FilletCorner corner;
        corner.cut[0] = {t1.x, t1.y, false}, corner.cut[1] = {t2.x, t2.y, false};
        FilletSetArc(&corner, centre.x, centre.y, radius);
        const double s = corner.sweepRad > 0.0 ? 1.0 : -1.0;
        if (!cut(c1, t1, s * (t1.y - centre.y), -s * (t1.x - centre.x), &corner.cut[0]) ||
            !cut(c2, t2, -s * (t2.y - centre.y), s * (t2.x - centre.x), &corner.cut[1]))
          continue;
        const double away = std::hypot(t1.x - pick1.x, t1.y - pick1.y) + std::hypot(t2.x - pick2.x, t2.y - pick2.y);
        if (!found || away < best)
          found = true, best = away, *out = corner;
      }
    }
  }
  return found ? FilletFit::Ok : touches ? FilletFit::TooLarge : FilletFit::NoCorner;
}

/// Two parallel lines are capped by the half circle that spans them, whatever the radius setting: from line 1's end
/// nearest the pick, bulging away from both lines. TooLarge when line 2 does not run alongside line 1 there.
inline FilletFit SolveParallelCap(const FilletCurve& c1, const FilletCurve& c2, const FilletPoint& pick1, FilletCorner* out) {
  const bool atFirst = std::hypot(pick1.x - c1.ax, pick1.y - c1.ay) <= std::hypot(pick1.x - c1.bx, pick1.y - c1.by);
  const FilletPoint end = atFirst ? FilletPoint{c1.ax, c1.ay} : FilletPoint{c1.bx, c1.by};
  FilletPoint in = FilletLineDirection(c1);
  if (!atFirst)
    in = {-in.x, -in.y};
  const FilletPoint v = FilletLineDirection(c2);
  const double t = FilletAlong(v, c2.ax, c2.ay, end.x, end.y);
  const FilletPoint across{c2.ax + t * v.x, c2.ay + t * v.y};
  const double r = 0.5 * std::hypot(across.x - end.x, across.y - end.y);
  if (r < 1e-4)
    return FilletFit::NoCorner;
  out->cut[0] = {end.x, end.y, atFirst};
  if (!FilletCutLine(c2, across, v.x * in.x + v.y * in.y > 0.0 ? 1.0 : -1.0, &out->cut[1]))
    return FilletFit::TooLarge;
  FilletSetArc(out, 0.5 * (end.x + across.x), 0.5 * (end.y + across.y), r);
  // A counter-clockwise half turn passes on the right of the straight way across, so it suits lines lying on the left.
  const bool linesAreLeft = (across.x - end.x) * in.y - (across.y - end.y) * in.x > 0.0;
  out->sweepRad = linesAreLeft ? 0.5 * kFilletTwoPi : -0.5 * kFilletTwoPi;
  return FilletFit::Ok;
}

/// Chamfer points \p dist1 and \p dist2 back from the crossing along each picked side.
inline FilletFit SolveChamfer(const FilletCurve& c1, const FilletCurve& c2, double dist1, double dist2, const FilletPoint& pick1,
                              const FilletPoint& pick2, FilletCorner* out) {
  const std::vector<FilletPoint> cross = FilletCrossings(c1, c2);
  if (cross.empty())
    return FilletFit::NoCorner;
  const auto cut = [&](const FilletCurve& c, double dist, const FilletPoint& pick, FilletCut* to) {
    const FilletPoint u = FilletLineDirection(c);
    const double s = FilletPickSense(c, cross[0], pick);
    return FilletCutLine(c, {cross[0].x + s * dist * u.x, cross[0].y + s * dist * u.y}, s, to);
  };
  return cut(c1, dist1, pick1, &out->cut[0]) && cut(c2, dist2, pick2, &out->cut[1]) ? FilletFit::Ok : FilletFit::TooLarge;
}

/// The second distance of a chamfer given as a distance along line 1 and the angle, at that point, between line 1 and the
/// chamfer (sine rule). False when a chamfer at that angle never reaches line 2.
inline bool ChamferSecondDistance(const FilletCurve& c1, const FilletCurve& c2, double dist1, double angleRad,
                                  const FilletPoint& pick1, const FilletPoint& pick2, double* dist2) {
  const std::vector<FilletPoint> cross = FilletCrossings(c1, c2);
  if (cross.empty())
    return false;
  const FilletPoint u = FilletLineDirection(c1), v = FilletLineDirection(c2);
  const double s = FilletPickSense(c1, cross[0], pick1) * FilletPickSense(c2, cross[0], pick2);
  const double corner = std::atan2(std::fabs(u.x * v.y - u.y * v.x), s * (u.x * v.x + u.y * v.y));
  const double left = 0.5 * kFilletTwoPi - corner - angleRad;
  if (left <= 1e-9)
    return false;
  *dist2 = dist1 * std::sin(angleRad) / std::sin(left);
  return true;
}

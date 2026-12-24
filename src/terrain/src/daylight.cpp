#include <GoSurvey/Terrain/daylight.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace {

/// Tight enough that the bracketing step, not this, decides the answer; loose enough to stop.
constexpr double kOnGradeEps = 1e-9;
constexpr double kBisectTolFt = 1e-7;  // 20,000x inside REQ-101, so the tolerance is the REQ's
constexpr int kBisectMaxIters = 80;

/// The stretch of a ray over one triangle, and the ground at each end of it.
struct SlopePiece {
  double from = 0.0, to = 0.0, groundFrom = 0.0, groundTo = 0.0;
};

std::vector<SlopePiece> SlopePieces(const DaylightTriangles& tin, double bx, double by, double dirX, double dirY,
                                     double reach) {
  constexpr double kOnEdgeFt = 1e-9;  // a ray run along a side is over both its triangles
  const std::vector<double>& v = *tin.vertsXyz;
  const std::vector<std::uint32_t>& idx = *tin.indices;
  std::vector<SlopePiece> found;
  for (const std::uint32_t t :
       geometry::TrianglesNearBox(tin.index, bx, by, bx + dirX * reach, by + dirY * reach)) {
    if (3 * static_cast<std::size_t>(t) + 2 >= idx.size()) continue;
    std::array<double, 9> p{};  // the corners, from the ray's start
    bool known = true;
    for (std::size_t k = 0; k < 3; ++k) {
      const std::size_t at = 3 * static_cast<std::size_t>(idx[3 * static_cast<std::size_t>(t) + k]);
      known = known && at + 2 < v.size();
      if (!known) break;
      p[3 * k] = v[at] - bx;
      p[3 * k + 1] = v[at + 1] - by;
      p[3 * k + 2] = v[at + 2];
    }
    if (!known) continue;
    const double ux = p[3] - p[0], uy = p[4] - p[1], wx = p[6] - p[0], wy = p[7] - p[1];
    const double twice = ux * wy - uy * wx;
    if (!(std::fabs(twice) > 0.0)) continue;
    SlopePiece c{0.0, reach, 0.0, 0.0};
    for (std::size_t k = 0; k < 3 && c.from <= c.to; ++k) {
      const std::size_t j = (k + 1) % 3;
      const double ex = p[3 * j] - p[3 * k], ey = p[3 * j + 1] - p[3 * k + 1];
      const double size = std::copysign(std::hypot(ex, ey), twice);
      // How far inside this side the ray starts, and how fast it moves in.
      const double start = (ey * p[3 * k] - ex * p[3 * k + 1]) / size, rate = (ex * dirY - ey * dirX) / size;
      if (std::fabs(rate) < 1e-15) {
        if (start < -kOnEdgeFt) c.to = -1.0;
      } else if (rate > 0.0) {
        c.from = std::max(c.from, -start / rate);
      } else {
        c.to = std::min(c.to, -start / rate);
      }
    }
    if (c.to < c.from) continue;
    const auto ground = [&](double at) {
      const double x = dirX * at - p[0], y = dirY * at - p[1];
      return p[2] + (x * wy - y * wx) / twice * (p[5] - p[2]) + (y * ux - x * uy) / twice * (p[8] - p[2]);
    };
    c.groundFrom = ground(c.from);
    c.groundTo = ground(c.to);
    found.push_back(c);
  }
  std::sort(found.begin(), found.end(), [](const SlopePiece& a, const SlopePiece& b) { return a.from < b.from; });
  return found;
}

/// Follows the slope over \p tin's triangles. Between two sides both the ground and the slope are straight, so where
/// they meet is worked out, not searched for.
DaylightPoint FollowSlope(DaylightPoint r, const DaylightTriangles& tin, double bx, double by, double bz, double dirX,
                              double dirY, double rate, double reach) {
  constexpr double kGapFt = 1e-7;
  const double away = r.inCut ? -1.0 : 1.0;
  double reached = 0.0;
  for (const SlopePiece& c : SlopePieces(tin, bx, by, dirX, dirY, reach)) {
    if (c.to < reached) continue;
    if (c.from > reached + kGapFt) break;
    const double f0 = away * (bz + rate * c.from - c.groundFrom), f1 = away * (bz + rate * c.to - c.groundTo);
    if (f1 <= 0.0) {
      const double share = f0 > 0.0 ? f0 / (f0 - f1) : 0.0;
      r.daylighted = true;
      r.offset = c.from + share * (c.to - c.from);
      r.x = bx + dirX * r.offset;
      r.y = by + dirY * r.offset;
      r.z = c.groundFrom + share * (c.groundTo - c.groundFrom);
      return r;
    }
    reached = c.to;
  }
  r.why = reached >= reach - kGapFt ? DaylightFailure::NeverMeets : DaylightFailure::SlopeLeftSurface;
  return r;
}

}  // namespace

double SlopePercentFromRun(double run) {
  if (!(run > 0.0) || !std::isfinite(run))
    return 0.0;
  return 100.0 / run;  // run:rise -> rise/run as a percentage
}

DaylightPoint SolveDaylightPoint(const ISurfaceQuery& ground, double bx, double by, double bz,
                                 double dirX, double dirY, const SideSlopes& slopes,
                                 const DaylightSearch& search) {
  DaylightPoint r;

  double g0 = 0.0;
  if (!ground.elevationAt(bx, by, &g0)) {
    r.why = DaylightFailure::BaselineOutsideSurface;
    return r;
  }

  const double delta = bz - g0;
  if (std::fabs(delta) <= kOnGradeEps) {
    // The design already sits on the ground here, so it daylights where it stands. Marching would
    // find a crossing further out and report a side slope that does not exist.
    r.daylighted = true;
    r.offset = 0.0;
    r.x = bx;
    r.y = by;
    r.z = g0;
    return r;
  }

  r.inCut = delta < 0.0;
  const double run = r.inCut ? slopes.cutRun : slopes.fillRun;
  if (!(run > 0.0) || !std::isfinite(run)) {
    r.why = DaylightFailure::DegenerateSlope;
    return r;
  }
  if (!(search.stepFt > 0.0) || !(search.maxOffsetFt > 0.0)) {
    r.why = DaylightFailure::DegenerateSlope;
    return r;
  }

  // The slope always leaves the baseline heading back TOWARD the ground: down when the design sits
  // high (fill), up when it sits low (cut). One signed rate covers both cases, which is what keeps
  // the two from drifting apart as separate code paths.
  const double rate = r.inCut ? (1.0 / run) : (-1.0 / run);
  if (search.triangles)
    return FollowSlope(r, *search.triangles, bx, by, bz, dirX, dirY, rate, search.maxOffsetFt);

  // f(t) = slope elevation - ground elevation along the outward ray. f(0) has the sign of delta,
  // and daylight is f(t) == 0.
  const auto f = [&](double t, double* out) -> bool {
    double g = 0.0;
    if (!ground.elevationAt(bx + dirX * t, by + dirY * t, &g))
      return false;
    *out = (bz + rate * t) - g;
    return true;
  };

  double tPrev = 0.0;
  double fPrev = delta;
  for (double t = search.stepFt; t <= search.maxOffsetFt + 0.5 * search.stepFt; t += search.stepFt) {
    double fc = 0.0;
    if (!f(t, &fc)) {
      // Off the edge of the surface before meeting it. REQ-074: say so; do not extrapolate the
      // ground outward to manufacture an intersection.
      r.why = DaylightFailure::SlopeLeftSurface;
      return r;
    }
    if ((fPrev > 0.0) != (fc > 0.0) || std::fabs(fc) <= kOnGradeEps) {
      double lo = tPrev;
      double hi = t;
      double flo = fPrev;
      for (int i = 0; i < kBisectMaxIters && (hi - lo) > kBisectTolFt; ++i) {
        const double mid = 0.5 * (lo + hi);
        double fm = 0.0;
        if (!f(mid, &fm)) {
          r.why = DaylightFailure::SlopeLeftSurface;
          return r;
        }
        if ((flo > 0.0) == (fm > 0.0)) {
          lo = mid;
          flo = fm;
        } else {
          hi = mid;
        }
      }
      const double t0 = 0.5 * (lo + hi);
      const double px = bx + dirX * t0;
      const double py = by + dirY * t0;
      double g = 0.0;
      if (!ground.elevationAt(px, py, &g)) {
        r.why = DaylightFailure::SlopeLeftSurface;
        return r;
      }
      // The reported elevation is the SURFACE's, not the slope's: the daylight point is a point on
      // existing ground, and quoting the ray's own elevation would hide any residual bracket error.
      r.daylighted = true;
      r.offset = t0;
      r.x = px;
      r.y = py;
      r.z = g;
      return r;
    }
    tPrev = t;
    fPrev = fc;
  }

  r.why = DaylightFailure::NeverMeets;
  return r;
}

bool BaselineOutwardNormals(const std::vector<double>& xy, bool closed, bool leftSide,
                            std::vector<double>* outNxy, std::vector<double>* outReach) {
  if (!outNxy)
    return false;
  outNxy->clear();
  if (outReach)
    outReach->assign(xy.size() / 2, 1.0);

  const std::size_t n = xy.size() / 2;
  if (n < 2)
    return false;

  // Everything below is expressed against the LEFT-hand normal of a directed edge, so that
  // `leftSide` means what it says. One sign flips it to the right-hand side.
  //
  // A closed ring decides its own outward from its signed area, so a ring drawn clockwise and the
  // same ring drawn counter-clockwise both grade away from the interior. Vertex order is an
  // accident of how it was drawn; the enclosed side is not.
  double sideSign = leftSide ? 1.0 : -1.0;
  if (closed) {
    double twiceArea = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
      const std::size_t j = (i + 1) % n;
      twiceArea += xy[2 * i] * xy[2 * j + 1] - xy[2 * j] * xy[2 * i + 1];
    }
    // Counter-clockwise (positive area) keeps its interior on the LEFT of each directed edge, so
    // outward is the right-hand normal — the left normal flipped.
    sideSign = (twiceArea >= 0.0) ? -1.0 : 1.0;
  }

  // Left-hand normal of a directed edge: rotate the edge +90 degrees. Scaled by `sideSign`.
  const auto edgeNormal = [&](std::size_t i, std::size_t j, double* nx, double* ny) -> bool {
    const double ex = xy[2 * j] - xy[2 * i];
    const double ey = xy[2 * j + 1] - xy[2 * i + 1];
    const double len = std::hypot(ex, ey);
    if (!(len > 0.0) || !std::isfinite(len))
      return false;
    *nx = sideSign * (-ey / len);
    *ny = sideSign * (ex / len);
    return true;
  };

  outNxy->assign(2 * n, 0.0);
  bool any = false;
  for (std::size_t i = 0; i < n; ++i) {
    // Average the normals of the edges meeting at this vertex, so the slope leaves a corner along
    // its bisector rather than jumping between two directions.
    double ax = 0.0, ay = 0.0;
    int contributions = 0;
    double nx = 0.0, ny = 0.0;

    const bool hasBack = closed ? true : (i > 0);
    const bool hasFwd = closed ? true : (i + 1 < n);
    if (hasBack) {
      const std::size_t p = (i == 0) ? (n - 1) : (i - 1);
      if (edgeNormal(p, i, &nx, &ny)) { ax += nx; ay += ny; ++contributions; }
    }
    if (hasFwd) {
      const std::size_t q = (i + 1) % n;
      if (edgeNormal(i, q, &nx, &ny)) { ax += nx; ay += ny; ++contributions; }
    }
    if (contributions == 0)
      continue;

    double len = std::hypot(ax, ay);
    if (outReach && len > 1e-12)
      (*outReach)[i] = contributions / len;
    if (!(len > 1e-12)) {
      // A 180-degree reversal cancels the two normals. Fall back to one edge's normal rather than
      // emitting a zero direction that would send the projection nowhere.
      const std::size_t q = (i + 1) % n;
      if (!edgeNormal(i, q, &ax, &ay)) {
        const std::size_t p = (i == 0) ? (n - 1) : (i - 1);
        if (!edgeNormal(p, i, &ax, &ay))
          continue;
      }
      len = std::hypot(ax, ay);
      if (!(len > 1e-12))
        continue;
    }
    (*outNxy)[2 * i] = ax / len;
    (*outNxy)[2 * i + 1] = ay / len;
    any = true;
  }
  return any;
}

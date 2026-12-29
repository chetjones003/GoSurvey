#include <GoSurvey/Geometry/curveintersect.hpp>

#include <algorithm>
#include <cmath>

namespace curveisect {
namespace {

constexpr double kTwoPi = 6.283185307179586;
constexpr double kEps = 1.e-12;

double Cross(const Vec2& a, const Vec2& b) { return a.x * b.y - a.y * b.x; }
Vec2 Sub(const Vec2& a, const Vec2& b) { return Vec2{a.x - b.x, a.y - b.y}; }

/// Wrap to [0, 2π) so a solved angle can be range-tested against a sweep.
double Wrap2Pi(double t) {
  double w = std::fmod(t, kTwoPi);
  if (w < 0.0)
    w += kTwoPi;
  return w;
}

/// Solve `α·cos t + β·sin t = γ` for every root in [0, 2π).
///
/// Rewritten as R·cos(t − φ) = γ with R = hypot(α, β). |γ| > R means the line misses the conic;
/// |γ| == R is a tangency, reported once rather than as two coincident roots — a doubled root would
/// put two identical snap candidates on top of each other.
int SolveHarmonic(double alpha, double beta, double gamma, double* out) {
  const double R = std::hypot(alpha, beta);
  if (R < kEps)
    return 0;  // degenerate conic in this direction
  const double phi = std::atan2(beta, alpha);
  double c = gamma / R;
  if (c > 1.0 + 1.e-9 || c < -1.0 - 1.e-9)
    return 0;
  c = std::clamp(c, -1.0, 1.0);
  const double d = std::acos(c);
  if (d < 1.e-9) {  // tangent: one root
    out[0] = Wrap2Pi(phi);
    return 1;
  }
  out[0] = Wrap2Pi(phi + d);
  out[1] = Wrap2Pi(phi - d);
  return 2;
}

bool NearlyEqual(const Vec2& a, const Vec2& b, double tol) {
  return std::fabs(a.x - b.x) <= tol && std::fabs(a.y - b.y) <= tol;
}

/// Drop duplicates so a tangency found by two different brackets is reported once.
void PushUnique(std::vector<Hit2>* out, const Hit2& h, double tol) {
  for (const Hit2& e : *out) {
    if (NearlyEqual(e.p, h.p, tol))
      return;
  }
  out->push_back(h);
}

/// True when a conic is a true circle: perpendicular axes of equal length. Only then is the
/// analytic circle×circle path valid — a projected circle usually fails this and must go numeric.
bool IsCircle(const Conic& k, double* radius) {
  const double lu = std::hypot(k.u.x, k.u.y);
  const double lv = std::hypot(k.v.x, k.v.y);
  if (lu < kEps || lv < kEps)
    return false;
  if (std::fabs(lu - lv) > 1.e-9 * std::max(1.0, lu))
    return false;
  if (std::fabs(Cross(k.u, k.v)) < (1.0 - 1.e-12) * lu * lv)
    return false;  // not perpendicular
  *radius = lu;
  return true;
}

/// Angle of point \p p on conic \p k, by projecting onto the (u, v) basis. Handles the non-
/// orthogonal case (a projected circle) via the inverse of the 2×2 [u v] matrix.
double AngleOf(const Conic& k, const Vec2& p) {
  const Vec2 d = Sub(p, k.c);
  const double det = Cross(k.u, k.v);
  if (std::fabs(det) < kEps)
    return 0.0;
  const double cs = (d.x * k.v.y - d.y * k.v.x) / det;   // cos t
  const double sn = (k.u.x * d.y - k.u.y * d.x) / det;   // sin t
  return Wrap2Pi(std::atan2(sn, cs));
}

} // namespace

bool Conic::isFullTurn() const { return std::fabs(tSweep) >= kTwoPi - 1.e-9; }

bool Conic::containsAngle(double t) const {
  if (isFullTurn())
    return true;
  const double rel = Wrap2Pi((tSweep >= 0.0 ? t - tStart : tStart - t));
  return rel <= std::fabs(tSweep) + 1.e-9;
}

Vec2 Conic::point(double t) const {
  const double c = std::cos(t);
  const double s = std::sin(t);
  return Vec2{this->c.x + u.x * c + v.x * s, this->c.y + u.y * c + v.y * s};
}

Vec2 Conic::tangent(double t) const {
  const double c = std::cos(t);
  const double s = std::sin(t);
  return Vec2{-u.x * s + v.x * c, -u.y * s + v.y * c};
}

Conic MakeCircle(double cx, double cy, double r) {
  Conic k;
  k.c = {cx, cy};
  k.u = {r, 0.0};
  k.v = {0.0, r};
  return k;
}

Conic MakeArc(double cx, double cy, double r, double startRad, double sweepRad) {
  Conic k = MakeCircle(cx, cy, r);
  k.tStart = startRad;
  k.tSweep = sweepRad;
  return k;
}

Conic MakeEllipse(double cx, double cy, double majVx, double majVy, double ratio) {
  Conic k;
  k.c = {cx, cy};
  k.u = {majVx, majVy};
  k.v = {-majVy * ratio, majVx * ratio};  // perpendicular, scaled by the minor/major ratio
  return k;
}

void IntersectSegSeg(const Seg& a, const Seg& b, std::vector<Hit2>* out) {
  if (!out)
    return;
  const Vec2 r = Sub(a.b, a.a);
  const Vec2 s = Sub(b.b, b.a);
  const double denom = Cross(r, s);
  if (std::fabs(denom) < kEps)
    return;  // parallel or collinear — see the header note
  const Vec2 d = Sub(b.a, a.a);
  const double t = Cross(d, s) / denom;
  const double u = Cross(d, r) / denom;
  if (t < -1.e-9 || t > 1.0 + 1.e-9 || u < -1.e-9 || u > 1.0 + 1.e-9)
    return;  // crossing lies off one of the segments
  Hit2 h;
  h.tA = std::clamp(t, 0.0, 1.0);
  h.tB = std::clamp(u, 0.0, 1.0);
  h.p = Vec2{a.a.x + r.x * h.tA, a.a.y + r.y * h.tA};
  out->push_back(h);
}

void IntersectSegConic(const Seg& s, const Conic& k, std::vector<Hit2>* out) {
  if (!out)
    return;
  const Vec2 d = Sub(s.b, s.a);
  const double len2 = d.x * d.x + d.y * d.y;
  if (len2 < kEps)
    return;
  // Every point of the segment satisfies cross(d, P - s.a) == 0. Substituting P = c + u·cos t +
  // v·sin t turns that into a harmonic equation in t alone — the segment parameter drops out and
  // comes back below. This is why ellipses need no special case.
  const Vec2 w = Sub(k.c, s.a);
  const double alpha = Cross(d, k.u);
  const double beta = Cross(d, k.v);
  const double gamma = -Cross(d, w);
  double roots[2];
  const int n = SolveHarmonic(alpha, beta, gamma, roots);
  for (int i = 0; i < n; ++i) {
    const double t = roots[i];
    if (!k.containsAngle(t))
      continue;
    const Vec2 p = k.point(t);
    const double sp = ((p.x - s.a.x) * d.x + (p.y - s.a.y) * d.y) / len2;
    if (sp < -1.e-9 || sp > 1.0 + 1.e-9)
      continue;
    Hit2 h;
    h.p = p;
    h.tA = std::clamp(sp, 0.0, 1.0);
    h.tB = t;
    PushUnique(out, h, 1.e-9);
  }
}

void IntersectConicConic(const Conic& a, const Conic& b, std::vector<Hit2>* out) {
  if (!out)
    return;

  double ra = 0.0;
  double rb = 0.0;
  if (IsCircle(a, &ra) && IsCircle(b, &rb)) {
    // Analytic: the radical line of two circles. Concentric pairs (d ≈ 0) have either no
    // intersection or infinitely many (identical circles) — neither is a snap point.
    const Vec2 delta = Sub(b.c, a.c);
    const double dist = std::hypot(delta.x, delta.y);
    if (dist < kEps || dist > ra + rb + 1.e-9 || dist < std::fabs(ra - rb) - 1.e-9)
      return;
    const double aa = ((ra - rb) * (ra + rb) + dist * dist) / (2.0 * dist);
    const double h2 = (ra - aa) * (ra + aa);
    const double h = h2 > 0.0 ? std::sqrt(h2) : 0.0;
    const Vec2 mid{a.c.x + delta.x * aa / dist, a.c.y + delta.y * aa / dist};
    const Vec2 perp{-delta.y / dist, delta.x / dist};
    const int n = (h > 1.e-9) ? 2 : 1;  // tangent circles meet once
    for (int i = 0; i < n; ++i) {
      const double sgn = (i == 0) ? 1.0 : -1.0;
      Hit2 hit;
      hit.p = Vec2{mid.x + perp.x * h * sgn, mid.y + perp.y * h * sgn};
      hit.tA = AngleOf(a, hit.p);
      hit.tB = AngleOf(b, hit.p);
      if (a.containsAngle(hit.tA) && b.containsAngle(hit.tB))
        PushUnique(out, hit, 1.e-9);
    }
    return;
  }

  // General case — at least one ellipse, or a projected circle. Measured along \p a's own axes, \p b stays a
  // conic and \p a becomes the unit circle, so b meets a where g(t) = |b(t)|² − 1 changes sign. g is a sum of
  // waves of one and two turns: it is smooth, has at most four roots, and between neighbouring samples has at
  // most one turning point, which is looked at too, so a pair of close crossings is never stepped over.
  const double det = Cross(a.u, a.v);
  if (std::fabs(det) < kEps)
    return;
  const auto inA = [&](const Vec2& d) { return Vec2{Cross(d, a.v) / det, Cross(a.u, d) / det}; };
  const Vec2 c = inA(Sub(b.c, a.c)), u = inA(b.u), v = inA(b.v);
  const auto g = [&](double t) {
    const double cs = std::cos(t), sn = std::sin(t);
    const double x = c.x + u.x * cs + v.x * sn, y = c.y + u.y * cs + v.y * sn;
    return x * x + y * y - 1.0;
  };
  const double size = std::max(std::hypot(a.u.x, a.u.y), std::hypot(a.v.x, a.v.y));
  const double touching = 2.e-9 / size;  // g of a point 1e-9 off the curve
  const auto add = [&](double t) {
    Hit2 hit;
    hit.p = b.point(t);
    hit.tA = AngleOf(a, hit.p);
    hit.tB = Wrap2Pi(t);
    if (a.containsAngle(hit.tA) && b.containsAngle(hit.tB))
      PushUnique(out, hit, 1.e-9);
  };
  const auto root = [&](double lo, double hi) {
    const bool low = g(lo) < 0.0;
    for (int i = 0; i < 60; ++i) {
      const double mid = 0.5 * (lo + hi);
      ((g(mid) < 0.0) == low ? lo : hi) = mid;
    }
    add(0.5 * (lo + hi));
  };
  constexpr int kSteps = 360;
  constexpr double kStep = kTwoPi / kSteps;
  double at[kSteps + 2];
  double most = 0.0;
  for (int i = 0; i < kSteps + 2; ++i) {
    at[i] = g(kStep * i);
    most = std::max(most, std::fabs(at[i]));
  }
  if (most < touching)
    return;  // the same curve: a shared stretch, not a point
  for (int i = 0; i < kSteps; ++i) {
    if ((at[i] < 0.0) != (at[i + 1] < 0.0))
      root(kStep * i, kStep * (i + 1));
    const double sign = at[i + 1] < 0.0 ? -1.0 : 1.0;
    if ((at[i] < 0.0) != (at[i + 1] < 0.0) || (at[i + 2] < 0.0) != (at[i + 1] < 0.0) ||
        sign * at[i + 1] > sign * at[i] || sign * at[i + 1] > sign * at[i + 2])
      continue;
    double lo = kStep * i, hi = kStep * (i + 2);
    for (int k = 0; k < 60; ++k) {
      const double p = hi - 0.6180339887498949 * (hi - lo), q = lo + 0.6180339887498949 * (hi - lo);
      (sign * g(p) < sign * g(q) ? hi : lo) = sign * g(p) < sign * g(q) ? q : p;
    }
    const double turn = 0.5 * (lo + hi);
    if (std::fabs(g(turn)) <= touching) {
      add(turn);
    } else if (sign * g(turn) < 0.0) {
      root(kStep * i, turn);
      root(turn, kStep * (i + 2));
    }
  }
}

Vec2 ProjectPoint(double wx, double wy, double wz, const double right[3], const double up[3]) {
  return Vec2{wx * right[0] + wy * right[1] + wz * right[2], wx * up[0] + wy * up[1] + wz * up[2]};
}

Seg ProjectSeg(double x0, double y0, double z0, double x1, double y1, double z1, const double right[3],
               const double up[3]) {
  Seg s;
  s.a = ProjectPoint(x0, y0, z0, right, up);
  s.b = ProjectPoint(x1, y1, z1, right, up);
  return s;
}

Conic ProjectConic(const Conic& k, double z, const double right[3], const double up[3]) {
  Conic o = k;
  o.c = ProjectPoint(k.c.x, k.c.y, z, right, up);
  // u and v are DIRECTIONS in the entity's plane, so they carry no elevation of their own — the
  // plane is horizontal, so their Z component is zero and only the map's XY rows apply. Projecting
  // them as if they were points would add the plane's elevation to each axis and shear the conic.
  o.u = ProjectPoint(k.u.x, k.u.y, 0.0, right, up);
  o.v = ProjectPoint(k.v.x, k.v.y, 0.0, right, up);
  return o;
}

} // namespace curveisect

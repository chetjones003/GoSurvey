#include "FieldArcFit.hpp"

#include <algorithm>
#include <cmath>
#include <queue>
#include <utility>

namespace GoSurvey::Survey::f2f::detail {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kDegToRad = kPi / 180.0;
/// The most one shot-to-shot step may turn around the centre. The corners of a rectangle lie on a circle too,
/// 90 degrees apart, and must not become one.
constexpr double kMaxStepRad = 75.0 * kDegToRad;
/// How far a 3-shot curve may be from tangent to the segments beside it. A straight segment is tangent, while one
/// more chord of the same curve is off by half a step, so the limit is also half way between: a quarter step.
constexpr double kMaxTangentErrorRad = 6.0 * kDegToRad;
constexpr double kMaxTangentErrorSteps = 0.25;
/// The same for 4 shots, which carry some evidence of their own: crews rarely shoot the exact end of a curve.
constexpr double kMaxTangentErrorRad4 = 15.0 * kDegToRad;
constexpr double kMaxTangentErrorSteps4 = 0.4;
/// The bow of a curve must be at least this many tolerances, or its shots are a straight line with noise.
constexpr double kMinBowTolerances = 4.0;
/// Shots a run may try to reach past when one more does not fit: a few closely spaced shots are too noisy to
/// show a large circle that a longer run shows clearly.
constexpr std::size_t kLookAhead = 6;

struct Run {
  PlanCircle circle;
  double sweep = 0.0;     ///< Signed, counter-clockwise positive.
  double residual = 0.0;  ///< Largest distance of a shot from the circle.
  std::size_t distinct = 1;  ///< Shots, counting those closer together than the tolerance as one.
  double smallestStep = 2.0 * kPi;  ///< Smallest turn around the centre between distinct shots.
};

double WrapPi(double a) {
  while (a > kPi) a -= 2.0 * kPi;
  while (a <= -kPi) a += 2.0 * kPi;
  return a;
}

double Distance(const PlanPoint& a, const PlanPoint& b) { return std::hypot(b.x - a.x, b.y - a.y); }

/// Moves a least-squares circle to the one with the smallest squared distances to the points (Gauss-Newton).
/// The algebraic fit reads a short, noisy arc too tight.
bool RefineCircle(const PlanPoint* pts, std::size_t count, PlanCircle* circle) {
  PlanCircle c = *circle;
  const double n = static_cast<double>(count);
  for (int iteration = 0; iteration < 20; ++iteration) {
    double meanD = 0.0, meanU = 0.0, meanV = 0.0;
    for (std::size_t k = 0; k < count; ++k) {
      const double dx = pts[k].x - c.cx, dy = pts[k].y - c.cy;
      const double d = std::hypot(dx, dy);
      if (!(d > 1e-12)) return false;
      meanD += d / n;
      meanU += dx / d / n;
      meanV += dy / d / n;
    }
    double suu = 0.0, svv = 0.0, suv = 0.0, sue = 0.0, sve = 0.0;
    for (std::size_t k = 0; k < count; ++k) {
      const double dx = pts[k].x - c.cx, dy = pts[k].y - c.cy;
      const double d = std::hypot(dx, dy);
      const double u = dx / d - meanU, v = dy / d - meanV, e = d - meanD;
      suu += u * u;
      svv += v * v;
      suv += u * v;
      sue += u * e;
      sve += v * e;
    }
    const double det = suu * svv - suv * suv;
    if (!(det > 1e-14 * (suu + svv) * (suu + svv))) return false;
    const double stepX = (sue * svv - sve * suv) / det;
    const double stepY = (suu * sve - suv * sue) / det;
    c.cx += stepX;
    c.cy += stepY;
    if (!std::isfinite(c.cx) || !std::isfinite(c.cy)) return false;
    if (std::hypot(stepX, stepY) <= 1e-10 * std::max(1.0, meanD)) break;
  }
  c.r = 0.0;
  for (std::size_t k = 0; k < count; ++k) c.r += std::hypot(pts[k].x - c.cx, pts[k].y - c.cy) / n;
  *circle = c;
  return true;
}

/// Checks \p circle against the shots: radius in range, every shot within tolerance, and steady progress
/// around the centre in one direction.
bool CheckCircle(const PlanPoint* pts, std::size_t count, const PlanCircle& circle, const ArcLimits& lim, Run* out) {
  if (!std::isfinite(circle.r) || circle.r < lim.minRadius || circle.r > lim.maxRadius) return false;
  Run run;
  run.circle = circle;
  double direction = 0.0;
  double previous = 0.0;
  for (std::size_t k = 0; k < count; ++k) {
    const double dx = pts[k].x - circle.cx, dy = pts[k].y - circle.cy;
    run.residual = std::max(run.residual, std::fabs(std::hypot(dx, dy) - circle.r));
    if (run.residual > lim.tolerance) return false;
    const double angle = std::atan2(dy, dx);
    if (k > 0) {
      const double step = WrapPi(angle - previous);
      if (Distance(pts[k - 1], pts[k]) > lim.tolerance) {
        if (step == 0.0 || std::fabs(step) > kMaxStepRad) return false;
        if (direction == 0.0) direction = step > 0.0 ? 1.0 : -1.0;
        if (step * direction < 0.0) return false;
        ++run.distinct;
        run.smallestStep = std::min(run.smallestStep, std::fabs(step));
      }
      run.sweep += step;
    }
    previous = angle;
  }
  if (run.distinct < 3) return false;
  // A cul-de-sac may be shot a little past its start, but not twice around.
  if (std::fabs(run.sweep) > 2.0 * kPi + kMaxStepRad) return false;
  *out = run;
  return true;
}

/// Fits and checks the shots. \p refine asks for the best circle rather than the first that passes.
bool FitRun(const PlanPoint* pts, std::size_t count, const ArcLimits& lim, bool refine, Run* out) {
  PlanCircle algebraic;
  if (count < 3 || !FitCircle(pts, count, &algebraic)) return false;
  const bool passed = CheckCircle(pts, count, algebraic, lim, out);
  if (count == 3 || (passed && !refine)) return passed;
  PlanCircle refined = algebraic;
  Run better;
  if (RefineCircle(pts, count, &refined) && CheckCircle(pts, count, refined, lim, &better)) {
    *out = better;
    return true;
  }
  return passed;
}

/// True when the curve bows clearly away from its chord.
bool BowsEnough(const Run& run, double tolerance) {
  const double half = 0.5 * std::fabs(run.sweep);
  return half >= 0.5 * kPi || run.circle.r * (1.0 - std::cos(half)) >= kMinBowTolerances * tolerance;
}

FittedCurve MakeCurve(const PlanPoint* pts, const Run& run) {
  FittedCurve c;
  c.radius = run.circle.r;
  c.centerX = run.circle.cx;
  c.centerY = run.circle.cy;
  c.startAngleRad = std::atan2(pts[0].y - run.circle.cy, pts[0].x - run.circle.cx);
  c.sweepRad = run.sweep;
  c.maxResidual = run.residual;
  return c;
}

/// Finds the curves of one open chain of shots. For a closed string the chain repeats its first shot at the end.
class ChainFitter {
public:
  ChainFitter(const std::vector<PlanPoint>& pts, bool closed, std::vector<char> used, const ArcLimits& lim,
              std::vector<double>& bulges)
      : m_Pts(pts), m_Closed(closed), m_Used(std::move(used)), m_Lim(lim), m_Bulges(bulges) {}

  std::vector<FittedCurve> Solve() {
    for (std::size_t i = 0; i + 2 < m_Pts.size(); ++i) Push(i, Reach(i));
    std::vector<FittedCurve> curves;
    while (!m_Queue.empty()) {
      const Candidate c = m_Queue.top();
      m_Queue.pop();
      std::size_t end = c.from;
      while (end < c.to && !m_Used[end]) ++end;
      if (end < c.to) {  // a longer run took part of it
        Push(c.from, end);
        continue;
      }
      if (c.run.distinct <= 4 && !TangentToNeighbours(c)) continue;
      const double sign = c.run.sweep > 0.0 ? 1.0 : -1.0;
      for (std::size_t k = c.from; k < c.to; ++k) {
        // Each sub-arc has exactly the fitted radius, through the shots as surveyed.
        const double chord = Distance(m_Pts[k], m_Pts[k + 1]);
        m_Used[k] = 1;
        if (chord <= m_Lim.tolerance) continue;  // the same place shot twice
        const double angle = 2.0 * std::asin(std::min(1.0, 0.5 * chord / c.run.circle.r));
        m_Bulges[k] = sign * std::tan(0.25 * angle);
      }
      FittedCurve curve = MakeCurve(&m_Pts[c.from], c.run);
      curve.fromVertex = c.from;
      curve.toVertex = c.to;
      curve.shotCount = c.to - c.from + 1;
      curves.push_back(curve);
    }
    std::sort(curves.begin(), curves.end(),
              [](const FittedCurve& a, const FittedCurve& b) { return a.fromVertex < b.fromVertex; });
    return curves;
  }

private:
  struct Candidate {
    std::size_t from = 0;
    std::size_t to = 0;
    Run run;
  };
  struct Worse {
    bool operator()(const Candidate& a, const Candidate& b) const {
      const std::size_t na = a.to - a.from, nb = b.to - b.from;
      if (na != nb) return na < nb;
      if (a.run.residual != b.run.residual) return a.run.residual > b.run.residual;
      return a.from > b.from;
    }
  };

  void Push(std::size_t from, std::size_t to) {
    if (to < from + 2) return;
    Candidate c;
    c.from = from;
    c.to = to;
    if (FitRun(&m_Pts[from], to - from + 1, m_Lim, true, &c.run) && BowsEnough(c.run, m_Lim.tolerance))
      m_Queue.push(c);
  }

  /// The last shot of the longest run starting at \p from; \p from itself when there is none.
  std::size_t Reach(std::size_t from) {
    std::size_t limit = from;
    while (limit + 1 < m_Pts.size() && !m_Used[limit]) ++limit;
    std::size_t best = from;
    std::size_t next = from + 2;
    Run run;
    // The run that started one shot earlier almost always still fits without that shot.
    if (m_LastReach > next && m_LastReach <= limit &&
        FitRun(&m_Pts[from], m_LastReach - from + 1, m_Lim, false, &run)) {
      best = m_LastReach;
      next = best + 1;
    }
    for (std::size_t misses = 0; next <= limit && misses < kLookAhead; ++next) {
      if (FitRun(&m_Pts[from], next - from + 1, m_Lim, false, &run)) {
        best = next;
        misses = 0;
      } else {
        ++misses;
      }
    }
    m_LastReach = best;
    return best;
  }

  /// Three shots fit a circle exactly and four around an even corner do too, so the segments beside them have to
  /// agree with it. Three shots with nothing beside them are not evidence of a curve.
  bool TangentToNeighbours(const Candidate& c) const {
    const bool before = AgreesWithNeighbour(c, c.from, /*forward=*/false);
    return before && AgreesWithNeighbour(c, c.to, /*forward=*/true) &&
           (c.run.distinct > 3 || NeighbourSegment(c.from, false) != kNone || NeighbourSegment(c.to, true) != kNone);
  }

  static constexpr std::size_t kNone = static_cast<std::size_t>(-1);

  /// The first real segment past vertex \p v, skipping repeated shots; kNone at the end of an open string.
  std::size_t NeighbourSegment(std::size_t v, bool forward) const {
    const std::size_t segments = m_Pts.size() - 1;
    for (std::size_t i = 0; i < segments; ++i) {
      if (!m_Closed && (forward ? v + i >= segments : v < i + 1)) return kNone;
      const std::size_t k = forward ? (v + i) % segments : (v + 2 * segments - 1 - i) % segments;
      if (Distance(m_Pts[k], m_Pts[k + 1]) > m_Lim.tolerance) return k;
    }
    return kNone;
  }

  static double TangentAt(const PlanPoint& p, const Run& run) {
    return std::atan2(p.y - run.circle.cy, p.x - run.circle.cx) + (run.sweep > 0.0 ? 0.5 * kPi : -0.5 * kPi);
  }

  bool AgreesWithNeighbour(const Candidate& c, std::size_t v, bool forward) const {
    const std::size_t k = NeighbourSegment(v, forward);
    if (k == kNone) return true;
    const bool three = c.run.distinct == 3;
    const double limit = std::min(three ? kMaxTangentErrorRad : kMaxTangentErrorRad4,
                                  (three ? kMaxTangentErrorSteps : kMaxTangentErrorSteps4) * c.run.smallestStep);
    const double tangent = TangentAt(m_Pts[v], c.run);
    // An arc already found there starts or ends half its own turn away from its chord.
    const double chord = std::atan2(m_Pts[k + 1].y - m_Pts[k].y, m_Pts[k + 1].x - m_Pts[k].x);
    const double direction = chord + (forward ? -2.0 : 2.0) * std::atan(m_Bulges[k]);
    if (std::fabs(WrapPi(direction - tangent)) <= limit) return true;
    if (three) return false;
    // The neighbour may be another 4-shot curve still waiting for its own check, as in a short reverse curve.
    if (forward ? v + 3 >= m_Pts.size() : v < 3) return false;
    const std::size_t first = forward ? v : v - 3;
    Run other;
    return !m_Used[first] && !m_Used[first + 1] && !m_Used[first + 2] &&
           FitRun(&m_Pts[first], 4, m_Lim, true, &other) && other.distinct == 4 && BowsEnough(other, m_Lim.tolerance) &&
           std::fabs(WrapPi(TangentAt(m_Pts[v], other) - tangent)) <= kMaxTangentErrorRad;
  }

  const std::vector<PlanPoint>& m_Pts;
  bool m_Closed;
  std::vector<char> m_Used;  ///< Per segment: blocked, or already part of a curve.
  ArcLimits m_Lim;
  std::vector<double>& m_Bulges;
  std::size_t m_LastReach = 0;
  std::priority_queue<Candidate, std::vector<Candidate>, Worse> m_Queue;
};

}  // namespace

bool FitCircle(const PlanPoint* pts, std::size_t count, PlanCircle* out) {
  if (count < 3) return false;
  double totalChord = 0.0;
  for (std::size_t k = 0; k + 1 < count; ++k) totalChord += std::hypot(pts[k + 1].x - pts[k].x, pts[k + 1].y - pts[k].y);
  if (!(totalChord > 1e-9) || !std::isfinite(totalChord)) return false;

  PlanCircle c;
  if (count == 3) {
    const double x1 = pts[1].x - pts[0].x, y1 = pts[1].y - pts[0].y;
    const double x2 = pts[2].x - pts[0].x, y2 = pts[2].y - pts[0].y;
    const double d = 2.0 * (x1 * y2 - y1 * x2);
    if (std::fabs(d) <= 1e-12 * totalChord * totalChord) return false;
    const double s1 = x1 * x1 + y1 * y1;
    const double s2 = x2 * x2 + y2 * y2;
    const double lx = (y2 * s1 - y1 * s2) / d;
    const double ly = (x1 * s2 - x2 * s1) / d;
    c = {pts[0].x + lx, pts[0].y + ly, std::hypot(lx, ly)};
  } else {
    // Mean-centred Kasa algebraic least-squares circle fit.
    const double n = static_cast<double>(count);
    double meanX = 0.0, meanY = 0.0;
    for (std::size_t k = 0; k < count; ++k) {
      meanX += pts[k].x;
      meanY += pts[k].y;
    }
    meanX /= n;
    meanY /= n;
    double sxx = 0.0, syy = 0.0, sxy = 0.0, sxz = 0.0, syz = 0.0;
    for (std::size_t k = 0; k < count; ++k) {
      const double xi = pts[k].x - meanX;
      const double yi = pts[k].y - meanY;
      const double zi = xi * xi + yi * yi;
      sxx += xi * xi;
      syy += yi * yi;
      sxy += xi * yi;
      sxz += xi * zi;
      syz += yi * zi;
    }
    const double det = sxx * syy - sxy * sxy;
    const double trace = sxx + syy;
    if (!(det > 1e-12 * trace * trace) || !std::isfinite(det)) return false;
    const double a = 0.5 * (sxz * syy - syz * sxy) / det;
    const double b = 0.5 * (sxx * syz - sxy * sxz) / det;
    const double r2 = a * a + b * b + trace / n;
    if (!(r2 > 0.0) || !std::isfinite(r2)) return false;
    c = {meanX + a, meanY + b, std::sqrt(r2)};
  }
  if (!std::isfinite(c.cx) || !std::isfinite(c.cy) || !std::isfinite(c.r) || c.r <= 1e-9 || c.r > 1e5 * totalChord)
    return false;
  *out = c;
  return true;
}

std::vector<FittedCurve> FitArcs(const std::vector<PlanPoint>& pts, bool closed, const std::vector<char>& blocked,
                                 const ArcLimits& lim, std::vector<double>& bulges) {
  const std::size_t n = pts.size();
  if (n < 3 || !(lim.tolerance > 0.0) || !(lim.maxRadius >= lim.minRadius)) return {};
  if (!closed) return ChainFitter(pts, false, blocked, lim, bulges).Solve();

  // A closed string is cut open at vertex `start`. A curve running through the cut would be split there, so
  // it is solved once to find a place that is not inside a curve, then again cut at that place.
  const auto solveFrom = [&](std::size_t start, std::vector<double>* outBulges) {
    std::vector<PlanPoint> chain(n + 1);
    std::vector<char> used(n);
    std::vector<double> b(n);
    for (std::size_t k = 0; k <= n; ++k) chain[k] = pts[(start + k) % n];
    for (std::size_t k = 0; k < n; ++k) {
      used[k] = blocked[(start + k) % n];
      b[k] = bulges[(start + k) % n];
    }
    std::vector<FittedCurve> curves = ChainFitter(chain, true, std::move(used), lim, b).Solve();
    for (FittedCurve& c : curves) {
      c.fromVertex = (start + c.fromVertex) % n;
      c.toVertex = (start + c.toVertex) % n;
      c.shotCount = std::min(c.shotCount, n);  // a full circle ends on its first shot
    }
    for (std::size_t k = 0; k < n; ++k) (*outBulges)[(start + k) % n] = b[k];
    return curves;
  };
  std::vector<double> first(n);
  std::vector<FittedCurve> curves = solveFrom(0, &first);
  const bool fullCircle = curves.size() == 1 && curves[0].fromVertex == curves[0].toVertex;
  if (!fullCircle) {
    // A curve that ended at the cut may go on past it; its start is a place where no curve does.
    std::size_t cut = n / 2;
    if (!curves.empty()) cut = curves[0].toVertex != 0 ? curves[0].toVertex : curves[0].fromVertex;
    curves = solveFrom(cut, &first);
  }
  bulges = std::move(first);
  return curves;
}

bool DescribeArc(const std::vector<PlanPoint>& pts, std::size_t from, std::size_t to, const ArcLimits& limits,
                 FittedCurve* out) {
  const std::size_t n = pts.size();
  if (from >= n || to >= n) return false;
  std::vector<PlanPoint> chain{pts[from]};
  for (std::size_t k = from; chain.size() == 1 || k != to;) {
    k = (k + 1) % n;
    chain.push_back(pts[k]);
  }
  Run run;
  if (!FitRun(chain.data(), chain.size(), limits, true, &run) || !BowsEnough(run, limits.tolerance))
    return false;
  *out = MakeCurve(chain.data(), run);
  out->fromVertex = from;
  out->toVertex = to;
  out->shotCount = std::min(chain.size(), n);
  return true;
}

}  // namespace GoSurvey::Survey::f2f::detail

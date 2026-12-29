#include "GoSurvey/PointCloud/PipeSquare.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace pipesquare {
namespace {

using ray3d::Add;
using ray3d::Cross;
using ray3d::Dot;
using ray3d::Length;
using ray3d::Normalize;
using ray3d::Scale;
using ray3d::Sub;
using ray3d::Vec3;

constexpr double kDegree = 3.14159265358979323846 / 180.0;

struct Leg {
  Vec3 dir;
  double length = 0.0;
  double slope = 0.0;    ///< degrees above level
  double heading = 0.0;  ///< degrees; of no meaning on a plumb one
};

std::vector<Leg> LegsOf(const std::vector<Vec3>& route) {
  std::vector<Leg> legs;
  for (std::size_t i = 0; i + 1 < route.size(); ++i) {
    const Vec3 d = Sub(route[i + 1], route[i]);
    const double plan = std::hypot(d.x, d.y);
    legs.push_back({Normalize(d), Length(d), std::atan2(d.z, plan) / kDegree, std::atan2(d.y, d.x) / kDegree});
  }
  return legs;
}

double TurnDegrees(const Vec3& a, const Vec3& b) { return std::atan2(Length(Cross(a, b)), Dot(a, b)) / kDegree; }

/// \p degrees moved to the multiple of 45 from \p from that is within \p tolerance of it, if one is.
double Snapped(double degrees, double from, double tolerance) {
  const double to = from + 45.0 * std::round((degrees - from) / 45.0);
  return std::fabs(degrees - to) <= tolerance ? to : degrees;
}

/// Solves the symmetric system \p a x = \p b in place, row by row. False when it has no single answer.
bool Solve(std::vector<double>* a, std::vector<double>* b) {
  const std::size_t n = b->size();
  const auto at = [&](std::size_t r, std::size_t c) -> double& { return (*a)[r * n + c]; };
  for (std::size_t k = 0; k < n; ++k) {
    std::size_t pivot = k;
    for (std::size_t r = k + 1; r < n; ++r)
      if (std::fabs(at(r, k)) > std::fabs(at(pivot, k)))
        pivot = r;
    if (!(std::fabs(at(pivot, k)) > 1e-12))
      return false;
    if (pivot != k) {
      for (std::size_t c = 0; c < n; ++c)
        std::swap(at(k, c), at(pivot, c));
      std::swap((*b)[k], (*b)[pivot]);
    }
    for (std::size_t r = k + 1; r < n; ++r) {
      const double f = at(r, k) / at(k, k);
      for (std::size_t c = k; c < n; ++c)
        at(r, c) -= f * at(k, c);
      (*b)[r] -= f * (*b)[k];
    }
  }
  for (std::size_t k = n; k-- > 0;) {
    for (std::size_t c = k + 1; c < n; ++c)
      (*b)[k] -= at(k, c) * (*b)[c];
    (*b)[k] /= at(k, k);
  }
  return true;
}

}  // namespace

OffSquare MeasureOffSquare(const std::vector<Vec3>& route, double toleranceDegrees) {
  OffSquare off;
  const auto count = [](OffSquare::Worst* worst, double degrees) {
    ++worst->count;
    worst->degrees = std::max(worst->degrees, degrees);
  };
  const std::vector<Leg> legs = LegsOf(route);
  for (const Leg& leg : legs) {
    const double slope = std::fabs(leg.slope);
    if (slope <= toleranceDegrees)
      count(&off.level, slope);
    else if (90.0 - slope <= toleranceDegrees)
      count(&off.plumb, 90.0 - slope);
    else if (std::fabs(slope - 45.0) <= toleranceDegrees)
      count(&off.diagonal, std::fabs(slope - 45.0));
    else
      count(&off.sloped, std::min(slope, 90.0 - slope));
  }
  for (std::size_t i = 0; i + 1 < legs.size(); ++i) {
    const double turn = TurnDegrees(legs[i].dir, legs[i + 1].dir);
    const double right = turn < 67.5 ? 45.0 : 90.0;
    if (turn <= toleranceDegrees)
      count(&off.slight, turn);
    else if (std::fabs(turn - right) <= toleranceDegrees)
      count(&off.bends, std::fabs(turn - right));
    else
      count(&off.oddBends, std::fabs(turn - right));
  }
  return off;
}

bool SquareUp(const std::vector<Vec3>& route, double toleranceDegrees, std::vector<Vec3>* out) {
  const std::vector<Leg> legs = LegsOf(route);
  if (legs.empty())
    return false;
  const auto isPlumb = [&](const Leg& leg) { return 90.0 - std::fabs(leg.slope) <= toleranceDegrees; };
  // The longest level straight says which way the pipework runs; failing one, the longest that has a heading.
  double longest = 0.0;
  std::size_t chief = 0;
  for (const bool levelOnly : {true, false}) {
    for (std::size_t i = 0; i < legs.size(); ++i)
      if (legs[i].length > longest && !isPlumb(legs[i]) && (!levelOnly || std::fabs(legs[i].slope) <= toleranceDegrees)) {
        longest = legs[i].length;
        chief = i;
      }
    if (longest > 0.0)
      break;
  }
  // The others are turned to it, or, where they run at some other angle to it, to the straight before them on the way out.
  std::vector<double> headings;
  for (const Leg& leg : legs)
    headings.push_back(leg.heading);
  const auto turnTo = [&](std::size_t i, std::size_t from) {
    headings[i] = Snapped(legs[i].heading, legs[chief].heading, toleranceDegrees);
    if (headings[i] == legs[i].heading && !isPlumb(legs[from]))
      headings[i] = Snapped(legs[i].heading, headings[from], toleranceDegrees);
  };
  for (std::size_t i = chief + 1; i < legs.size(); ++i)
    turnTo(i, i - 1);
  for (std::size_t i = chief; i-- > 0;)
    turnTo(i, i + 1);
  std::vector<Vec3> dir;
  for (std::size_t i = 0; i < legs.size(); ++i) {
    const Leg& leg = legs[i];
    if (isPlumb(leg)) {
      dir.push_back({0.0, 0.0, leg.slope > 0.0 ? 1.0 : -1.0});
      continue;
    }
    const double slope = Snapped(leg.slope, 0.0, toleranceDegrees) * kDegree;
    const double heading = headings[i] * kDegree;
    dir.push_back({std::cos(slope) * std::cos(heading), std::cos(slope) * std::sin(heading), std::sin(slope)});
  }

  // Corner k is the start plus the straights before it. Least squares for the start (3) and their lengths (n), about the
  // first corner to keep the numbers small.
  const std::size_t n = legs.size(), size = n + 3;
  std::vector<double> a(size * size, 0.0), b(size, 0.0);
  for (std::size_t k = 0; k <= n; ++k) {
    const Vec3 at = Sub(route[k], route[0]);
    const double want[3] = {at.x, at.y, at.z};
    for (std::size_t axis = 0; axis < 3; ++axis) {
      std::vector<double> row(size, 0.0);
      row[axis] = 1.0;
      for (std::size_t i = 0; i < k; ++i)
        row[3 + i] = axis == 0 ? dir[i].x : axis == 1 ? dir[i].y : dir[i].z;
      for (std::size_t r = 0; r < size; ++r) {
        if (row[r] == 0.0)
          continue;
        for (std::size_t c = 0; c < size; ++c)
          a[r * size + c] += row[r] * row[c];
        b[r] += row[r] * want[axis];
      }
    }
  }
  if (!Solve(&a, &b))
    return false;
  std::vector<Vec3> square{Add(route[0], {b[0], b[1], b[2]})};
  for (std::size_t i = 0; i < n; ++i) {
    if (!(b[3 + i] > 0.25 * legs[i].length))
      return false;
    const Vec3 next = Add(square.back(), Scale(dir[i], b[3 + i]));
    if (i > 0 && TurnDegrees(dir[i - 1], dir[i]) < 1e-6)
      square.back() = next;
    else
      square.push_back(next);
  }
  *out = std::move(square);
  return true;
}

}  // namespace pipesquare

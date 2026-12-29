#include "GoSurvey/PointCloud/PipeTrace.hpp"

#include "GoSurvey/PointCloud/CylinderFit.hpp"
#include "PointMath.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>

namespace pipetrace {
namespace {

using namespace pointcloud::detail;

constexpr int kSectors = 12;
/// Stations are this many pipe radii apart: near enough to follow an elbow, and as far as needed to have this many points
/// each where the scan is thin.
constexpr double kNearestStep = 0.5, kFarthestStep = 1.2;
constexpr double kPointsPerStation = 60.0;
/// Points typically farther than this many radii from the wall are the edge of something, not a pipe.
constexpr double kMostNoise = 0.1;
/// The most points one fit looks at. More only cost time.
constexpr std::size_t kMostFitPoints = 3000;
constexpr std::size_t kMostKeptPoints = 50'000;

double AngleBetween(const Vec3& a, const Vec3& b) { return std::atan2(Length(Cross(a, b)), Dot(a, b)); }

int SectorOf(double u, double v) {
  return std::clamp(static_cast<int>((std::atan2(v, u) + kPi) / (2.0 * kPi) * kSectors), 0, kSectors - 1);
}

/// One look at the pipe across its axis.
struct Station {
  Vec3 at;
  double noise = 0.0;          ///< typical distance of its points from the pipe's wall
  std::vector<double> points;  ///< the ones on the pipe
};

/// The pipe near where it was clicked.
struct Seed {
  Vec3 at, dir;
  double r = 0.0, noise = 0.0;
  double step = 0.0;  ///< between stations
};

/// The circle of the pipe's radius near \p guess that fits the points in a slab across \p dir. None when the pipe is not
/// there.
std::optional<Station> CrossSection(const std::vector<double>& xyz, const Vec3& guess, const Vec3& dir, const Seed& pipe) {
  const double r = pipe.r, noise = pipe.noise;
  const Frame f(dir);
  struct Flat {
    double u, v;
    std::size_t i;
  };
  std::vector<Flat> flat;
  for (std::size_t i = 0; i < xyz.size() / 3; ++i) {
    const Vec3 d = Sub(PointAt(xyz, i), guess);
    if (std::fabs(Dot(d, f.w)) > 0.5 * pipe.step)
      continue;
    const double u = Dot(d, f.u), v = Dot(d, f.v), away = std::hypot(u, v);
    if (away > 0.5 * r && away < 1.5 * r)
      flat.push_back({u, v, i});
  }
  if (flat.size() < 8)
    return std::nullopt;
  double cu = 0.0, cv = 0.0;
  const double finest = std::max(0.04 * r, 2.0 * noise);
  for (int pass = 0; pass < 25; ++pass) {
    // Wide at first, to find the pipe when the guess is off; then only what is near its wall counts.
    const double width = std::max(finest, 0.3 * r * std::pow(0.7, pass));
    double a = 0.0, b = 0.0, c = 0.0, p = 0.0, q = 0.0;
    for (const Flat& at : flat) {
      const double du = at.u - cu, dv = at.v - cv, d = std::hypot(du, dv);
      if (d < 1e-12)
        continue;
      const double off = (d - r) / width, weight = 1.0 / ((1.0 + off * off) * (1.0 + off * off));
      const double nu = du / d, nv = dv / d;
      a += weight * nu * nu, b += weight * nu * nv, c += weight * nv * nv;
      p += weight * nu * (d - r), q += weight * nv * (d - r);
    }
    const double det = a * c - b * b;
    if (!(det > 1e-4 * (a + c) * (a + c)))
      return std::nullopt;  // seen as good as from one side only: nothing says where the centre is
    const double su = (p * c - q * b) / det, sv = (q * a - p * b) / det;
    cu += su, cv += sv;
    if (pass > 12 && std::hypot(su, sv) < 1e-7 * r)
      break;
  }
  if (!(std::hypot(cu, cv) < 0.6 * r))
    return std::nullopt;
  Station s;
  s.at = Add(guess, Add(Scale(f.u, cu), Scale(f.v, cv)));
  const double wall = std::max(0.12 * r, 3.0 * noise);
  std::array<int, kSectors> seen{};
  std::vector<double> misses;
  double offSum = 0.0, su = 0.0, sv = 0.0, suu = 0.0, suv = 0.0, svv = 0.0;
  for (const Flat& at : flat) {
    const double off = std::fabs(std::hypot(at.u - cu, at.v - cv) - r);
    if (off > wall)
      continue;
    ++seen[static_cast<std::size_t>(SectorOf(at.u - cu, at.v - cv))];
    misses.push_back(off);
    offSum += off * off;
    su += at.u, sv += at.v, suu += at.u * at.u, suv += at.u * at.v, svv += at.v * at.v;
    Append(&s.points, PointAt(xyz, at.i));
  }
  if (misses.size() < 8 || misses.size() * 2 < flat.size() ||
      std::count_if(seen.begin(), seen.end(), [](int n) { return n > 0; }) < 4)
    return std::nullopt;
  // A flat wall passes for a side of a small pipe where the scan is noisy: a circle has to fit clearly better than a line.
  const double n = static_cast<double>(misses.size());
  const double uu = suu / n - su * su / (n * n), uv = suv / n - su * sv / (n * n), vv = svv / n - sv * sv / (n * n);
  const double offLine = 0.5 * (uu + vv) - std::hypot(0.5 * (uu - vv), uv);  // the mean square
  if (offLine < 2.25 * offSum / n)
    return std::nullopt;
  s.noise = Middle(std::move(misses));
  return s;
}

/// Looks at more and more points round \p at until a pipe fits them.
std::optional<Seed> FindSeed(const Vec3& at, const Settings& settings, const PointsNear& pointsNear) {
  for (double reach = 2.0 * settings.smallestRadius; reach < 4.0 * settings.largestRadius; reach *= 1.35) {
    std::vector<double> xyz;
    if (!pointsNear(at, reach, &xyz))
      return std::nullopt;
    if (xyz.size() / 3 < 40)
      continue;
    const cylinderfit::FitResult fit = cylinderfit::FitCylinderAxisLeastSquares(Thinned(xyz, kMostFitPoints), {30, 0.15});
    if (!fit.ok || fit.radius < settings.smallestRadius || fit.radius > settings.largestRadius || reach < 1.3 * fit.radius)
      continue;
    const Vec3 dir = Normalize({fit.axisX, fit.axisY, fit.axisZ}), c{fit.centerX, fit.centerY, fit.centerZ};
    const Vec3 on = Add(c, Scale(dir, Dot(Sub(at, c), dir)));
    if (std::fabs(Length(Sub(at, on)) - fit.radius) > 0.25 * fit.radius)
      continue;  // some other pipe
    Seed seed{on, dir, fit.radius, fit.rmsResidual, kFarthestStep * fit.radius};
    const auto section = CrossSection(xyz, on, dir, seed);
    if (!section || section->noise > kMostNoise * fit.radius)
      continue;
    seed.at = section->at;
    seed.noise = section->noise;
    const double perLength = static_cast<double>(section->points.size()) / 3.0 / seed.step;
    seed.step = std::clamp(kPointsPerStation / perLength, kNearestStep * seed.r, kFarthestStep * seed.r);
    return seed;
  }
  return std::nullopt;
}

/// Goes along the pipe from \p seed in direction \p dir and gives the stations after it. False when stopped, and when
/// it comes back to where it began: that is the rim of something.
bool Follow(const Seed& seed, const Vec3& dir, const Settings& settings, const PointsNear& pointsNear, std::vector<Station>* out) {
  const double step = seed.step;
  std::vector<Vec3> path{seed.at};
  Vec3 heading = dir, chordBefore = dir;
  double gap = 0.0, gone = 0.0;
  std::vector<double> xyz;
  while (gone < settings.longest) {
    const Vec3 guess = Add(path.back(), Scale(heading, step + gap));
    xyz.clear();
    if (!pointsNear(guess, 1.9 * seed.r, &xyz))
      return false;
    std::optional<Station> s = CrossSection(xyz, guess, heading, seed);
    // Beyond a gap it has to be in line: something else could have a pipe's shape as well.
    if (s && Length(Sub(s->at, guess)) > (gap > 0.0 ? 0.25 : 0.5) * seed.r)
      s.reset();
    if (!s) {
      if (gap == 0.0 && path.size() > 4) {
        // Across a gap the pipe is taken to be straight, in the direction it had over the last few stations.
        const Vec3 steady = Normalize(Sub(path.back(), path[path.size() - std::min<std::size_t>(path.size(), 9)]));
        if (AngleBetween(steady, chordBefore) < 4.0 * kPi / 180.0)
          heading = steady;
      }
      gap += step;
      if (gap > settings.longestGap)
        return true;
      continue;
    }
    const Vec3 chord = Normalize(Sub(s->at, path.back()));
    if (gap == 0.0) {
      // On a bend the direction goes on turning as it did.
      heading = Normalize(Add(chord, Scale(Sub(chord, chordBefore), 0.6)));
      chordBefore = chord;
    }
    gone += step + gap;
    gap = 0.0;
    if (gone > 4.0 * seed.r && Length(Sub(s->at, seed.at)) < seed.r)
      return false;
    path.push_back(s->at);
    out->push_back(std::move(*s));
  }
  return true;
}

struct Line {
  Vec3 at, dir;
};

/// The straight line nearest \p stations from \p first to \p last, and how far the farthest is from it.
Line LineThrough(const std::vector<Station>& stations, std::size_t first, std::size_t last, double* worst) {
  Line line;
  const double n = static_cast<double>(last - first + 1);
  for (std::size_t i = first; i <= last; ++i)
    line.at = Add(line.at, Scale(stations[i].at, 1.0 / n));
  line.dir = Normalize(Sub(stations[last].at, stations[first].at));
  for (int pass = 0; pass < 6; ++pass) {  // power iteration, from a start that is close
    Vec3 next;
    for (std::size_t i = first; i <= last; ++i) {
      const Vec3 d = Sub(stations[i].at, line.at);
      next = Add(next, Scale(d, Dot(d, line.dir)));
    }
    if (!(Length(next) > 0.0))
      break;
    line.dir = Normalize(next);
  }
  *worst = 0.0;
  for (std::size_t i = first; i <= last; ++i)
    *worst = std::max(*worst, Length(Cross(Sub(stations[i].at, line.at), line.dir)));
  return line;
}

struct Straight {
  std::size_t first = 0, last = 0;  ///< stations
  Line line;
};

/// The straight pieces of the pipe from station \p first to \p last, in order along it.
void FindStraights(const std::vector<Station>& s, std::size_t first, std::size_t last, double r, double tol,
                   std::vector<Straight>* out) {
  if (last <= first + 3)
    return;
  // The longest one that starts anywhere; each is grown in strides that double, then halve.
  Straight best;
  double bestLength = 0.0;
  const auto fits = [&](std::size_t a, std::size_t b, Line* line) {
    double worst = 0.0;
    *line = LineThrough(s, a, b, &worst);
    return worst <= tol;
  };
  for (std::size_t a = first; a + 3 <= last;) {
    std::size_t good = a + 3;
    Line line, tried;
    if (!fits(a, good, &line)) {
      ++a;
      continue;
    }
    for (std::size_t stride = 4; good < last && stride > 0;) {
      const std::size_t b = std::min(last, good + stride);
      if (fits(a, b, &tried)) {
        good = b;
        line = tried;
        stride *= 2;
      } else {
        stride /= 2;
      }
    }
    if (const double length = Length(Sub(s[good].at, s[a].at)); length > bestLength) {
      bestLength = length;
      best = {a, good, line};
    }
    a += std::max<std::size_t>(1, (good - a) / 8);
  }
  if (bestLength < 2.5 * r)
    return;
  if (best.first > first)
    FindStraights(s, first, best.first - 1, r, tol, out);
  out->push_back(best);
  if (best.last < last)
    FindStraights(s, best.last + 1, last, r, tol, out);
}

/// Joins neighbours that are one straight but for a station or two that something beside the pipe pushed off it.
void MergeStraights(const std::vector<Station>& s, double tol, std::vector<Straight>* straights) {
  for (std::size_t i = 0; i + 1 < straights->size();) {
    Straight &a = (*straights)[i], &b = (*straights)[i + 1];
    double worst = 0.0;
    const Line line = LineThrough(s, a.first, b.last, &worst);
    if (AngleBetween(a.line.dir, b.line.dir) < 0.05 && worst <= 2.5 * tol) {
      a = {a.first, b.last, line};
      straights->erase(straights->begin() + static_cast<std::ptrdiff_t>(i) + 1);
    } else {
      ++i;
    }
  }
}

/// Whether \p s go round one wide circle, as the edge of a flange does and a pipe does not.
bool IsRim(const std::vector<Station>& s, double r) {
  const Vec3 a = s.front().at, b = Sub(s[s.size() / 2].at, a), c = Sub(s.back().at, a), across = Cross(b, c);
  const double area2 = Dot(across, across);
  if (!(area2 > 1e-12 * Dot(b, b) * Dot(c, c)))
    return false;  // straight
  const Vec3 normal = Normalize(across);
  const Vec3 toCentre = Scale(Add(Scale(Cross(across, b), Dot(c, c)), Scale(Cross(c, across), Dot(b, b))), 0.5 / area2);
  const double round = Length(toCentre);
  double length = 0.0;
  std::size_t off = 0;  // a few are, where the end of a rim is seen badly
  for (std::size_t i = 0; i < s.size(); ++i) {
    const Vec3 d = Sub(Sub(s[i].at, a), toCentre);
    if (std::hypot(Dot(d, normal), Length(d) - round) > 0.4 * r)
      ++off;
    length += i > 0 ? Length(Sub(s[i].at, s[i - 1].at)) : 0.0;
  }
  // A return bend goes round as far, but tightly.
  return round > 4.0 * r && length > 1.7 * round && off * 3 < s.size();
}

Vec3 OnLine(const Line& line, const Vec3& p) { return Add(line.at, Scale(line.dir, Dot(Sub(p, line.at), line.dir))); }

/// Where two axes meet, or pass nearest each other: after \p after on the first, before \p before on the second. None when
/// they do not.
std::optional<Vec3> Corner(const Line& a, const Line& b, const Vec3& after, const Vec3& before, double r) {
  const double c = Dot(a.dir, b.dir), sin2 = 1.0 - c * c;
  if (sin2 < 1e-3)
    return std::nullopt;
  const Vec3 d = Sub(b.at, a.at);
  const double s = (Dot(d, a.dir) - c * Dot(d, b.dir)) / sin2, t = (c * Dot(d, a.dir) - Dot(d, b.dir)) / sin2;
  const Vec3 pa = Add(a.at, Scale(a.dir, s)), pb = Add(b.at, Scale(b.dir, t));
  if (Length(Sub(pa, pb)) > 0.6 * r || Dot(Sub(pa, after), a.dir) < -0.5 * r || Dot(Sub(pb, before), b.dir) > 0.5 * r)
    return std::nullopt;
  const Vec3 mid = Scale(Add(pa, pb), 0.5);
  if (Length(Sub(mid, after)) > 6.0 * (Length(Sub(before, after)) + r))
    return std::nullopt;
  return mid;
}

/// Adds the corners between \p a and \p b, which have the stations \p from to \p to between them.
void JoinStraights(const std::vector<Station>& s, const Line& a, const Line& b, std::size_t from, std::size_t to, double r,
                   int depth, std::vector<Vec3>* route) {
  const Vec3 after = OnLine(a, s[from].at), before = OnLine(b, s[to].at);
  const double turn = AngleBetween(a.dir, b.dir);
  if (const auto corner = Corner(a, b, after, before, r); corner && turn < 2.4) {
    route->push_back(*corner);
    return;
  }
  if (turn < 0.05 && Length(Cross(Sub(before, after), a.dir)) < 0.3 * r) {
    route->push_back(Scale(Add(after, before), 0.5));
    return;
  }
  if (depth < 3 && to - from >= 4) {
    // Two bends without a straight between them: take the pipe's direction halfway as one.
    const std::size_t mid = (from + to) / 2;
    const Line between{s[mid].at, Normalize(Sub(s[mid + 1].at, s[mid - 1].at))};
    JoinStraights(s, a, between, from, mid, r, depth + 1, route);
    JoinStraights(s, between, b, mid, to, r, depth + 1, route);
    return;
  }
  route->push_back(after);
  route->push_back(before);
}

/// The pipe's end near \p at along \p dir: the last station can be a step short of it, or a little past.
Vec3 PipeEnd(const Line& line, const Vec3& at, const Vec3& dir, double r, double noise, double step,
             const PointsNear& pointsNear) {
  std::vector<double> xyz, along;
  const Vec3 on = OnLine(line, at);
  if (!pointsNear(on, 1.9 * r, &xyz))
    return on;
  for (std::size_t i = 0; i < xyz.size() / 3; ++i) {
    const Vec3 d = Sub(PointAt(xyz, i), on);
    const double t = Dot(d, dir);
    if (std::fabs(Length(Sub(d, Scale(dir, t))) - r) <= std::max(0.06 * r, 2.0 * noise))
      along.push_back(t);
  }
  std::sort(along.begin(), along.end());
  // The end is where the points thin out, not at the last stray one.
  double end = -r;
  for (const double t : along)
    if (t > end) {
      if (t - end > std::max(0.2 * r, 0.5 * step))
        break;
      end = t;
    }
  return Add(on, Scale(dir, end));
}

/// Collars round the straight from \p from to \p to, looking a little past both. False when stopped.
bool FindCollars(const Vec3& from, const Vec3& to, double r, double noise, const PointsNear& pointsNear, std::vector<Collar>* out) {
  const double length = Length(Sub(to, from));
  if (!(length > r))
    return true;
  const Frame f(Normalize(Sub(to, from)));
  const double bin = std::max(0.1 * r, 2.0 * noise), past = 2.5 * r, reach = 3.2 * r;
  const std::size_t bins = static_cast<std::size_t>((length + 2.0 * past) / bin) + 1;
  std::vector<std::array<double, kSectors>> farthest(bins, std::array<double, kSectors>{});
  std::vector<double> xyz;
  for (double t = -past; t < length + past + r; t += 2.0 * r) {
    xyz.clear();
    if (!pointsNear(Add(from, Scale(f.w, t)), std::hypot(reach, r), &xyz))
      return false;
    for (std::size_t i = 0; i < xyz.size() / 3; ++i) {
      const Vec3 d = Sub(PointAt(xyz, i), from);
      const double along = Dot(d, f.w), u = Dot(d, f.u), v = Dot(d, f.v), away = std::hypot(u, v);
      if (std::fabs(along - t) > r || away > reach || along < -past || along >= length + past)
        continue;
      double& far = farthest[static_cast<std::size_t>((along + past) / bin)][static_cast<std::size_t>(SectorOf(u, v))];
      far = std::max(far, away);
    }
  }
  // It is a rim where most of the sectors seen reach out as far as each other. 0 when it is not.
  const auto rimAt = [&](std::size_t i) {
    std::vector<double> seen;
    for (const double d : farthest[i])
      if (d > 0.9 * r)
        seen.push_back(d);
    if (seen.size() < 4)
      return 0.0;
    const double middle = Middle(seen);
    const auto alike = std::count_if(seen.begin(), seen.end(), [&](double d) { return std::fabs(d - middle) < 0.08 * middle; });
    const bool rim = middle > 1.25 * r && middle < 0.97 * reach && alike >= 4 && alike * 3 >= static_cast<std::ptrdiff_t>(seen.size()) * 2;
    return rim ? middle : 0.0;
  };
  for (std::size_t i = 0; i < bins; ++i) {
    if (rimAt(i) == 0.0)
      continue;
    std::size_t last = i;
    std::vector<double> radii;
    for (std::size_t k = i; k < bins && k <= last + 1; ++k)
      if (const double rim = rimAt(k); rim > 0.0) {
        radii.push_back(rim);
        last = k;
      }
    const double a = static_cast<double>(i) * bin - past, b = static_cast<double>(last + 1) * bin - past;
    // Thicker than this it is a valve, insulation, or the shell the pipe goes into.
    if (b - a < 1.5 * r + 2.0 * bin)
      out->push_back({Add(from, Scale(f.w, a)), Add(from, Scale(f.w, b)), *std::max_element(radii.begin(), radii.end())});
    i = last + 1;
  }
  return true;
}

/// The radius of the pipe from the points of its straights, by fits that leave it free.
double MeasuredRadius(const std::vector<Station>& s, const std::vector<Straight>& straights, const Seed& seed) {
  const double r = seed.r;
  std::vector<double> radii;
  const auto window = static_cast<std::size_t>(std::ceil(4.0 * r / seed.step));  // long enough to fix the axis
  for (const Straight& leg : straights)
    for (std::size_t a = leg.first; a + window <= leg.last + 1; a += window) {
      std::vector<double> xyz;
      for (std::size_t i = a; i < a + window; ++i)
        xyz.insert(xyz.end(), s[i].points.begin(), s[i].points.end());
      const cylinderfit::FitResult fit = cylinderfit::FitCylinderAxisLeastSquares(Thinned(xyz, kMostFitPoints), {30, 0.15});
      if (fit.ok && std::fabs(fit.radius - r) < 0.25 * r)
        radii.push_back(fit.radius);
    }
  return radii.empty() ? r : Middle(std::move(radii));
}

/// The pipe's centres one after another, both ways from \p seed. False when stopped.
bool FollowBothWays(const Seed& seed, const Settings& settings, const PointsNear& pointsNear, std::vector<Station>* stations) {
  stations->clear();
  if (!Follow(seed, Scale(seed.dir, -1.0), settings, pointsNear, stations))
    return false;
  std::reverse(stations->begin(), stations->end());
  std::vector<double> xyz;
  if (!pointsNear(seed.at, 1.9 * seed.r, &xyz))
    return false;
  if (auto here = CrossSection(xyz, seed.at, seed.dir, seed))
    stations->push_back(std::move(*here));
  return Follow(seed, seed.dir, settings, pointsNear, stations);
}

/// The stations closer to a straight line than this are on one.
double StraightWithin(const std::vector<Station>& stations, double r) {
  std::vector<double> scatter;
  for (std::size_t i = 1; i + 1 < stations.size(); ++i)
    scatter.push_back(Length(Sub(stations[i].at, Scale(Add(stations[i - 1].at, stations[i + 1].at), 0.5))));
  return std::clamp(4.0 * Middle(std::move(scatter)), 0.05 * r, 0.2 * r);
}

/// The direction of the pipe at its first station, or its last, going out. Two stations next to each other say little.
Vec3 WayOut(const std::vector<Station>& s, bool last, double r) {
  const auto at = [&](std::size_t i) { return s[last ? s.size() - 1 - i : i].at; };
  std::size_t back = 1;
  while (back + 1 < s.size() && Length(Sub(at(back), at(0))) < 1.2 * r)
    ++back;
  return Normalize(Sub(at(0), at(back)));
}

/// Leaves out a last piece of \p route that is no longer than the pipe is wide and turns off only a little.
void DropStub(std::vector<Vec3>* route, double r) {
  if (route->size() < 3)
    return;
  const Vec3 tip = route->back(), corner = (*route)[route->size() - 2], before = (*route)[route->size() - 3];
  const Vec3 dir = Normalize(Sub(corner, before)), stub = Sub(tip, corner);
  if (Length(stub) > 2.5 * r || AngleBetween(dir, stub) > 0.5)
    return;
  route->pop_back();
  route->back() = Add(corner, Scale(dir, Dot(stub, dir)));
}

std::vector<Vec3> RouteThrough(const std::vector<Station>& s, const std::vector<Straight>& straights, const Seed& seed,
                               const PointsNear& pointsNear) {
  const double r = seed.r;
  const std::size_t n = s.size();
  std::vector<Vec3> route;
  // A pipe that ends in a bend goes on in the direction it has there.
  if (const Straight& first = straights.front(); first.first > 3) {
    route.push_back(s[0].at);
    JoinStraights(s, {s[0].at, Scale(WayOut(s, false, r), -1.0)}, first.line, 0, first.first, r, 0, &route);
  } else {
    route.push_back(PipeEnd(first.line, s[first.first].at, Scale(first.line.dir, -1.0), r, seed.noise, seed.step, pointsNear));
  }
  for (std::size_t i = 0; i + 1 < straights.size(); ++i)
    JoinStraights(s, straights[i].line, straights[i + 1].line, straights[i].last, straights[i + 1].first, r, 0, &route);
  if (const Straight& last = straights.back(); last.last + 4 < n) {
    JoinStraights(s, last.line, {s[n - 1].at, WayOut(s, true, r)}, last.last, n - 1, r, 0, &route);
    route.push_back(s[n - 1].at);
  } else {
    route.push_back(PipeEnd(last.line, s[last.last].at, last.line.dir, r, seed.noise, seed.step, pointsNear));
  }
  std::vector<Vec3> apart;  // no two in one place
  for (const Vec3& p : route)
    if (apart.empty() || Length(Sub(p, apart.back())) > 0.05 * r)
      apart.push_back(p);
  for (int end = 0; end < 2; ++end) {
    DropStub(&apart, r);
    std::reverse(apart.begin(), apart.end());
  }
  return apart;
}

/// From how near the pipe passes to a corner follows the radius it is bent to.
double BendRadius(const std::vector<Station>& s, const std::vector<Vec3>& route) {
  std::vector<double> bends;
  for (std::size_t i = 1; i + 1 < route.size(); ++i) {
    const double turn = AngleBetween(Sub(route[i], route[i - 1]), Sub(route[i + 1], route[i]));
    if (turn < 0.3)
      continue;  // too slight to tell
    double nearest = 1e300;
    for (std::size_t k = 0; k + 1 < s.size(); ++k) {
      const Vec3 a = s[k].at, ab = Sub(s[k + 1].at, a);
      const double t = std::clamp(Dot(Sub(route[i], a), ab) / std::max(1e-300, Dot(ab, ab)), 0.0, 1.0);
      nearest = std::min(nearest, Length(Sub(route[i], Add(a, Scale(ab, t)))));
    }
    bends.push_back(nearest / (1.0 / std::cos(0.5 * turn) - 1.0));
  }
  return Middle(std::move(bends));
}

/// From a point on the pipe itself.
Trace TraceFrom(const Vec3& at, const Settings& settings, const PointsNear& pointsNear) {
  Trace trace;
  std::optional<Seed> seed = FindSeed(at, settings, pointsNear);
  if (!seed)
    return trace;

  std::vector<Station> stations;
  std::vector<Straight> straights;
  for (int pass = 0; pass < 3; ++pass) {
    if (!FollowBothWays(*seed, settings, pointsNear, &stations) || stations.size() < 4)
      return trace;
    straights.clear();
    const double tol = StraightWithin(stations, seed->r);
    FindStraights(stations, 0, stations.size() - 1, seed->r, tol, &straights);
    MergeStraights(stations, tol, &straights);
    if (straights.empty() || IsRim(stations, seed->r))
      return trace;
    // What is seen near the click fixes the radius only roughly, and a wrong one moves every centre: follow it again with
    // the radius of the whole pipe.
    const double before = std::exchange(seed->r, MeasuredRadius(stations, straights, *seed));
    if (std::fabs(seed->r - before) < 0.002 * before)
      break;
  }

  trace.radius = seed->r;
  trace.route = RouteThrough(stations, straights, *seed, pointsNear);
  if (trace.route.size() < 2)
    return trace;
  trace.bendRadius = BendRadius(stations, trace.route);
  for (std::size_t i = 0; i + 1 < trace.route.size(); ++i)
    if (!FindCollars(trace.route[i], trace.route[i + 1], seed->r, seed->noise, pointsNear, &trace.collars))
      return trace;
  std::vector<double> all;
  for (const Station& s : stations)
    all.insert(all.end(), s.points.begin(), s.points.end());
  trace.onPipe = Thinned(all, kMostKeptPoints);
  trace.ok = true;
  return trace;
}

/// Whether \p at is on the pipe's wall or on one of its collars.
bool IsOn(const Trace& trace, const Vec3& at) {
  // On the wall, or the rim or a face, of the cylinder round \p from to \p to.
  const auto on = [&](const Vec3& from, const Vec3& to, double radius, double innermost) {
    const Vec3 along = Sub(to, from), d = Sub(at, from), dir = Normalize(along);
    const double t = Dot(d, dir), slack = 0.2 * radius, away = Length(Sub(d, Scale(dir, t)));
    return t > -slack && t < Length(along) + slack && away > innermost && away < radius + slack;
  };
  for (const Collar& c : trace.collars)
    if (on(c.from, c.to, c.radius, 0.0))
      return true;
  for (std::size_t i = 0; i + 1 < trace.route.size(); ++i)
    if (on(trace.route[i], trace.route[i + 1], trace.radius, 0.8 * trace.radius))
      return true;
  return false;
}

/// The pipe that has \p at on its wall or flange, found from one of the scan points round about. Edges and corners of a
/// flange pass for a bit of small pipe, so it is the one with the most points on it.
Trace PipeRoundAbout(const Vec3& at, const Settings& settings, const PointsNear& pointsNear) {
  constexpr std::size_t kTries = 16;
  Trace best;
  std::size_t most = 0;
  for (const double share : {0.3, 0.6, 1.0, 1.6}) {
    const double reach = share * settings.largestRadius;
    std::vector<double> xyz;
    if (!pointsNear(at, reach, &xyz))
      return {};
    Settings nearby = settings;
    nearby.longest = std::min(settings.longest, 3.0 * reach);
    const std::vector<double> tries = Thinned(xyz, kTries);
    for (std::size_t i = 0; i < tries.size() / 3; ++i) {
      const Trace trace = TraceFrom(PointAt(tries, i), nearby, pointsNear);
      if (trace.ok && trace.onPipe.size() > most && IsOn(trace, at)) {
        // The whole of it can still turn out to be a rim.
        if (Trace whole = TraceFrom(PointAt(tries, i), settings, pointsNear); whole.ok) {
          most = trace.onPipe.size();
          best = std::move(whole);
        }
      }
    }
  }
  return best;
}

}  // namespace

Trace TracePipe(const Vec3& at, const Settings& settings, const PointsNear& pointsNear) {
  Trace trace = TraceFrom(at, settings, pointsNear);
  double length = 0.0;
  for (std::size_t i = 0; i + 1 < trace.route.size(); ++i)
    length += Length(Sub(trace.route[i + 1], trace.route[i]));
  if (trace.ok && length > std::min(30.0 * trace.radius, 0.9 * settings.longest))
    return trace;
  // Nothing, or something short that may be the edge of a flange.
  if (Trace other = PipeRoundAbout(at, settings, pointsNear); other.ok && (!trace.ok || other.radius > 1.2 * trace.radius))
    return other;
  return trace;
}

Piece PieceOfPipe(const Vec3& at, double reach, const std::vector<double>& xyz) {
  Settings settings;
  settings.largestRadius = reach;
  settings.smallestRadius = std::min(settings.smallestRadius, 0.015 * reach);
  const auto seed = FindSeed(at, settings, [&](const Vec3& middle, double radius, std::vector<double>* out) {
    for (std::size_t i = 0; i + 2 < xyz.size(); i += 3)
      if (Length(Sub({xyz[i], xyz[i + 1], xyz[i + 2]}, middle)) <= radius)
        out->insert(out->end(), xyz.begin() + i, xyz.begin() + i + 3);
    return true;
  });
  if (!seed)
    return {};

  // Farther along it and nearer its wall each time, as the direction and the size get better. The size is only rough at first.
  Vec3 on = seed->at, dir = seed->dir;
  double r = seed->r;
  std::vector<double> along;
  for (const auto& [share, thick] : {std::pair{0.5, 0.25}, {1.0, 0.2}, {1.0, 0.1}, {1.0, 0.1}}) {
    std::vector<double> skin;
    along.clear();
    for (std::size_t i = 0; i + 2 < xyz.size(); i += 3) {
      const Vec3 p{xyz[i], xyz[i + 1], xyz[i + 2]}, off = Sub(p, on);
      const double t = Dot(off, dir);
      if (std::fabs(t) > share * reach || std::fabs(Length(Sub(off, Scale(dir, t))) - r) > std::max(3.0 * seed->noise, thick * r))
        continue;
      skin.insert(skin.end(), {p.x, p.y, p.z});
      along.push_back(t);
    }
    const cylinderfit::FitResult fit = cylinderfit::FitCylinderAxisLeastSquares(Thinned(skin, kMostFitPoints), {30, 0.15});
    if (!fit.ok || std::fabs(fit.radius - r) > 0.25 * r)
      break;
    const Vec3 way{fit.axisX, fit.axisY, fit.axisZ}, middle{fit.centerX, fit.centerY, fit.centerZ};
    const Vec3 moved = Add(middle, Scale(way, Dot(Sub(on, middle), way)));
    for (double& t : along)
      t = Dot(Sub(Add(on, Scale(dir, t)), moved), way);
    on = moved, dir = way, r = fit.radius;
  }
  if (along.empty())
    return {};
  std::sort(along.begin(), along.end());
  const auto start = std::lower_bound(along.begin(), along.end(), Dot(Sub(at, on), dir));
  std::size_t last = std::min<std::size_t>(start - along.begin(), along.size() - 1), first = last;
  while (first > 0 && along[first] - along[first - 1] <= r)
    --first;
  while (last + 1 < along.size() && along[last + 1] - along[last] <= r)
    ++last;
  return {true, r, seed->noise, Add(on, Scale(dir, along[first])), Add(on, Scale(dir, along[last]))};
}

}  // namespace pipetrace

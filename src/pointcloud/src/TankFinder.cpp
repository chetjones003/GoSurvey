#include "GoSurvey/PointCloud/TankFinder.hpp"

#include "GoSurvey/PointCloud/PlaneFit.hpp"
#include "PointMath.hpp"

#include <deque>
#include <limits>
#include <map>
#include <optional>
#include <set>

namespace pointcloud {

using namespace detail;

namespace {

/// How many places round it the shell is looked at.
constexpr int kRound = 48;

/// A small piece of the scanned surface.
struct Piece {
  Vec3 at, normal;
};

/// A cylinder without ends.
struct Shell {
  Vec3 at;  ///< on the axis
  Vec3 dir;
  double radius = 0.0;
};

/// The surface at \p at, which is about there and faces about \p normal. None when nothing flat enough is.
std::optional<Piece> PieceAt(const Vec3& at, const Vec3& normal, double reach, double slack, const PointsNear& pointsNear, bool* stopped) {
  std::vector<double> xyz;
  if (!pointsNear(at, reach, &xyz)) {
    *stopped = true;
    return std::nullopt;
  }
  if (xyz.size() / 3 < 10)
    return std::nullopt;
  const PlaneFit rough = RefinePlane(xyz, at, normal, slack);
  const PlaneFit fit = rough.ok ? RefinePlane(xyz, rough.at, rough.normal, std::max(0.02, 0.15 * reach)) : rough;
  if (!fit.ok || fit.points < 8 || Dot(fit.normal, normal) < 0.85)
    return std::nullopt;
  // The place on it nearest the one asked for, so that they stay evenly spread.
  return Piece{Sub(at, Scale(fit.normal, Dot(Sub(at, fit.at), fit.normal))), fit.normal};
}

/// Pieces of the surface about \p stride apart, from \p start outwards, at most \p most.
std::vector<Piece> SurfaceFrom(const Piece& start, double stride, double reach, std::size_t most, const PointsNear& pointsNear, bool* stopped) {
  std::vector<Piece> out{start};
  std::set<std::array<int, 3>> been;
  const auto box = [&](const Vec3& p) {
    const Vec3 d = Scale(Sub(p, start.at), 1.0 / (0.7 * stride));
    return std::array<int, 3>{static_cast<int>(std::floor(d.x + 0.5)), static_cast<int>(std::floor(d.y + 0.5)), static_cast<int>(std::floor(d.z + 0.5))};
  };
  been.insert(box(start.at));
  for (std::size_t i = 0; i < out.size() && out.size() < most; ++i) {
    const Piece from = out[i];
    const Frame f(from.normal);
    for (const Vec3& way : {f.u, f.v, Scale(f.u, -1.0), Scale(f.v, -1.0)}) {
      const Vec3 guess = Add(from.at, Scale(way, stride));
      if (!been.insert(box(guess)).second)
        continue;
      const auto piece = PieceAt(guess, from.normal, reach + 0.1 * stride, 0.1 * stride + 0.03, pointsNear, stopped);
      if (*stopped)
        return out;
      if (piece)
        out.push_back(*piece);
    }
  }
  return out;
}

struct Flat {
  double u = 0.0, v = 0.0;
};
struct Circle {
  double u = 0.0, v = 0.0, r = 0.0;
};
/// The circle nearest \p points. Those far off it count for little. With \p radius over 0 it has that one.
std::optional<Circle> FitCircle(const std::vector<Flat>& points, double radius) {
  if (points.size() < 5)
    return std::nullopt;
  double m[3][4] = {}, k[3];
  Flat mid;
  for (const Flat& p : points)
    mid.u += p.u / static_cast<double>(points.size()), mid.v += p.v / static_cast<double>(points.size());
  for (const Flat& p : points) {
    const double u = p.u - mid.u, v = p.v - mid.v, row[4] = {u, v, 1.0, u * u + v * v};
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 4; ++j)
        m[i][j] += row[i] * row[j];
  }
  if (!Solve(m, k))
    return std::nullopt;
  Circle c{mid.u + 0.5 * k[0], mid.v + 0.5 * k[1], std::sqrt(std::max(0.0, k[2] + 0.25 * (k[0] * k[0] + k[1] * k[1])))};
  if (radius > 0.0)
    c.r = radius;
  for (int pass = 0; pass < 20; ++pass) {
    std::vector<double> off;
    for (const Flat& p : points)
      off.push_back(std::fabs(std::hypot(p.u - c.u, p.v - c.v) - c.r));
    const double width = std::max(3.0 * Middle(off), 1e-4 * c.r + 0.003);
    double a[3][4] = {}, move[3];
    for (const Flat& p : points) {
      const double du = p.u - c.u, dv = p.v - c.v, d = std::hypot(du, dv);
      if (!(d > 0.0))
        continue;
      const double miss = d - c.r, t = miss / width, weight = 1.0 / ((1.0 + t * t) * (1.0 + t * t)), row[4] = {du / d, dv / d, 1.0, miss};
      for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 4; ++j)
          a[i][j] += weight * row[i] * row[j];
    }
    if (radius > 0.0)
      a[2][2] += 1e12;
    if (!Solve(a, move))
      return std::nullopt;
    c.u += move[0], c.v += move[1], c.r += move[2];
    if (std::fabs(move[0]) + std::fabs(move[1]) + std::fabs(move[2]) < 1e-7 * c.r)
      break;
  }
  if (!std::isfinite(c.u + c.v + c.r) || !(c.r > 0.0))
    return std::nullopt;
  return c;
}

/// How much of the way round is between the first and the last of \p angles, the widest gap left out: radians.
double ArcOf(std::vector<double> angles) {
  if (angles.size() < 2)
    return 0.0;
  std::sort(angles.begin(), angles.end());
  double gap = angles.front() + 2.0 * kPi - angles.back();
  for (std::size_t i = 1; i < angles.size(); ++i)
    gap = std::max(gap, angles[i] - angles[i - 1]);
  return 2.0 * kPi - gap;
}

/// The cylinder most of \p pieces are on, when enough of the way round is seen to tell.
std::optional<Shell> ShellOf(const std::vector<Piece>& pieces, const TankSettings& settings) {
  if (pieces.size() < 12)
    return std::nullopt;
  SpreadSum all;
  for (const Piece& p : pieces)
    all.add(p.normal);
  Vec3 dir = all.spread().axis[0];
  std::vector<const Piece*> on;
  for (int pass = 0; pass < 5; ++pass) {
    // Its heads face along it.
    SpreadSum sum;
    on.clear();
    for (const Piece& p : pieces)
      if (std::fabs(Dot(p.normal, dir)) < (pass < 2 ? 0.3 : 0.1)) {
        sum.add(p.normal);
        on.push_back(&p);
      }
    if (on.size() < 12)
      return std::nullopt;
    dir = sum.spread().axis[0];
  }
  if (on.size() * 2 < pieces.size())
    return std::nullopt;  // a ball
  const Frame f(dir);
  std::vector<Flat> flat;
  for (const Piece* p : on)
    flat.push_back({Dot(Sub(p->at, on.front()->at), f.u), Dot(Sub(p->at, on.front()->at), f.v)});
  const auto circle = FitCircle(flat, 0.0);
  if (!circle || circle->r < settings.smallestRadius || circle->r > settings.largestRadius)
    return std::nullopt;
  std::vector<double> angles, off;
  int facing = 0;
  for (std::size_t i = 0; i < flat.size(); ++i) {
    const double du = flat[i].u - circle->u, dv = flat[i].v - circle->v, d = std::hypot(du, dv);
    off.push_back(std::fabs(d - circle->r));
    if (off.back() < 0.03 * circle->r)
      angles.push_back(std::atan2(dv, du));
    facing += std::fabs(Dot(on[i]->normal, Add(Scale(f.u, du / d), Scale(f.v, dv / d)))) > 0.97;
  }
  if (ArcOf(angles) < 0.9 || Middle(off) > 0.01 * circle->r + 0.01 || facing * 5 < static_cast<int>(flat.size()) * 4)
    return std::nullopt;
  return Shell{Add(on.front()->at, Add(Scale(f.u, circle->u), Scale(f.v, circle->v))), dir, circle->r};
}

/// What is seen of the shell at one place along it.
struct RingLook {
  std::array<double, kRound> radius{};  ///< from the axis, at even angles; 0 where it is not seen
  int seen = 0;
};

class Shells {
 public:
  Shells(const Shell& shell, const PointsNear& pointsNear) : shell_(shell), f_(shell.dir), pointsNear_(pointsNear) {}

  [[nodiscard]] Vec3 at(double along) const { return Add(shell_.at, Scale(f_.w, along)); }
  [[nodiscard]] Vec3 out(int k) const {
    const double a = 2.0 * kPi * k / kRound;
    return Add(Scale(f_.u, std::cos(a)), Scale(f_.v, std::sin(a)));
  }
  [[nodiscard]] double spot() const { return std::max(0.12, 0.012 * shell_.radius); }

  /// Looks all round the shell. None when stopped.
  std::optional<RingLook> look(double along, std::vector<double>* points) const {
    RingLook ring;
    const double slack = 0.02 * shell_.radius + 0.1;
    std::vector<double> xyz, away;
    for (int k = 0; k < kRound; ++k) {
      const Vec3 middle = Add(at(along), Scale(out(k), shell_.radius));
      xyz.clear();
      away.clear();
      if (!pointsNear_(middle, std::hypot(spot(), slack), &xyz))
        return std::nullopt;
      for (std::size_t i = 0; i < xyz.size() / 3; ++i) {
        const Vec3 d = Sub(PointAt(xyz, i), at(along));
        const double t = Dot(d, f_.w);
        const Vec3 across = Sub(d, Scale(f_.w, t));
        if (std::fabs(t) > spot() || std::fabs(Length(across) - shell_.radius) > slack || Length(Sub(across, Scale(out(k), Length(across)))) > spot())
          continue;
        away.push_back(Length(across));
        if (points && points->size() < 3'000'000)
          Append(points, PointAt(xyz, i));
      }
      if (away.size() < 5)
        continue;
      ring.radius[static_cast<std::size_t>(k)] = Middle(away);
      ++ring.seen;
    }
    return ring;
  }

  /// Moves \p along to the last of the shell's points there in direction \p way. False when stopped.
  bool toLastPoint(double way, double* along) const {
    std::vector<double> xyz, past;
    for (int k = 0; k < kRound; ++k) {
      const std::size_t first = xyz.size() / 3;
      if (!pointsNear_(Add(at(*along), Scale(out(k), shell_.radius)), 2.0 * spot(), &xyz))
        return false;
      for (std::size_t i = first; i < xyz.size() / 3; ++i) {
        const Vec3 d = Sub(PointAt(xyz, i), at(*along));
        const double t = Dot(d, f_.w);
        if (std::fabs(Length(Sub(d, Scale(f_.w, t))) - shell_.radius) < 0.01 * shell_.radius + 0.02)
          past.push_back(way * t);
      }
    }
    std::sort(past.begin(), past.end());
    double last = -spot();
    // A few loose ones beyond it are not of the shell.
    for (std::size_t i = 0; i + 5 < past.size(); ++i)
      if (past[i] > last) {
        if (past[i + 5] - last > spot())
          break;
        last = past[i];
      }
    *along += way * last;
    return true;
  }

  /// The circle through what \p ring saw, about this axis.
  [[nodiscard]] std::optional<Circle> circle(const RingLook& ring) const {
    std::vector<Flat> flat;
    std::vector<double> angles;
    for (int k = 0; k < kRound; ++k)
      if (const double r = ring.radius[static_cast<std::size_t>(k)]; r > 0.0) {
        const double a = 2.0 * kPi * k / kRound;
        flat.push_back({r * std::cos(a), r * std::sin(a)});
        angles.push_back(a);
      }
    const double arc = ArcOf(angles);
    if (arc < 0.7)
      return std::nullopt;
    // Of less than half a circle the middle is not certain, and the radius less so.
    return FitCircle(flat, arc > 3.6 ? 0.0 : shell_.radius);
  }
  [[nodiscard]] Vec3 onAxis(double along, const Circle& c) const { return Add(at(along), Add(Scale(f_.u, c.u), Scale(f_.v, c.v))); }
  [[nodiscard]] const Shell& shell() const { return shell_; }
  [[nodiscard]] const Frame& frame() const { return f_; }

 private:
  Shell shell_;
  Frame f_;
  const PointsNear& pointsNear_;
};

/// Whether \p ring is of the shell and not of a head, where it gets narrower.
bool OnShell(const RingLook& ring, double radius) {
  std::vector<double> r;
  for (const double v : ring.radius)
    if (v > 0.0)
      r.push_back(v);
  return r.size() >= 5 && std::fabs(Middle(r) - radius) < 0.012 * radius + 0.02;
}

/// How far the shell goes on from \p along in direction \p way, by rings \p step apart. Those on it are added to \p rings.
/// False when stopped.
bool GoAlong(const Shells& shells, double along, double way, double step, const TankSettings& settings, std::map<double, RingLook>* rings,
             std::vector<double>* points, double* end) {
  *end = along;
  double gap = 0.0;
  while (std::fabs(*end - along) < settings.longest) {
    const double t = *end + way * (step + gap);
    const auto ring = shells.look(t, points);
    if (!ring)
      return false;
    if (OnShell(*ring, shells.shell().radius)) {
      (*rings)[t] = *ring;
      *end = t;
      gap = 0.0;
      continue;
    }
    gap += step;
    if (gap > settings.longestGap)
      break;
  }
  // The end is somewhere in the next step.
  for (double half = 0.5 * step; half > 0.02; half *= 0.5) {
    const auto ring = shells.look(*end + way * half, nullptr);
    if (!ring)
      return false;
    if (OnShell(*ring, shells.shell().radius))
      *end += way * half;
  }
  return shells.toLastPoint(way, end);
}

/// Where the head beyond \p end is, looked at down lines along the axis. The shell goes over into it without a mark, so the
/// end is moved to where the head that fits best begins.
bool LookAtHead(const Shells& shells, double* end, double way, const PointsNear& pointsNear, TankHead* head) {
  const double r = shells.shell().radius, spot = std::clamp(0.05 * r, 0.1, 0.6);
  struct Height {
    double q = 0.0, h = 0.0;
  };
  std::vector<Height> seen;
  std::vector<double> xyz;
  for (const double q : {0.15, 0.35, 0.55, 0.7, 0.82, 0.92}) {
    std::vector<double> tops;
    for (int k = 0; k < kRound; k += 4) {
      const Vec3 line = Add(shells.at(*end), Scale(shells.out(k), q * r)), along = Scale(shells.frame().w, way);
      std::vector<double> heights;
      for (double h = -0.12 * r; h < 1.1 * r; h += 1.5 * spot) {
        xyz.clear();
        if (!pointsNear(Add(line, Scale(along, h)), spot, &xyz))
          return false;
        for (std::size_t i = 0; i < xyz.size() / 3; ++i) {
          const Vec3 d = Sub(PointAt(xyz, i), line);
          const double t = Dot(d, along);
          if (Length(Sub(d, Scale(along, t))) < 0.5 * spot)
            heights.push_back(t);
        }
      }
      // The outermost, but for a stray one.
      if (heights.size() >= 6)
        tops.push_back(Quantile(heights, 0.9));
    }
    if (tops.size() >= 2)
      seen.push_back({q, Middle(tops)});
  }
  if (seen.size() < 2)
    return true;
  head->seen = true;
  double best = std::numeric_limits<double>::infinity(), moved = 0.0;
  for (const TankEnd shape : {TankEnd::Flat, TankEnd::Cone, TankEnd::Elliptical}) {
    const auto part = [&](double q) { return shape == TankEnd::Flat ? 0.0 : shape == TankEnd::Cone ? 1.0 - q : std::sqrt(1.0 - q * q); };
    // h = start + depth part
    double n = 0.0, h = 0.0, p = 0.0, pp = 0.0, ph = 0.0;
    for (const Height& s : seen)
      n += 1.0, h += s.h, p += part(s.q), pp += part(s.q) * part(s.q), ph += part(s.q) * s.h;
    const double det = n * pp - p * p;
    double depth = shape == TankEnd::Flat || !(det > 1e-9) ? 0.0 : (n * ph - p * h) / det;
    double from = (h - depth * p) / n;
    // The shell was followed this far, so the head does not begin much before it, or after.
    if (std::fabs(from) > 0.12 * r)
      from = std::clamp(from, -0.12 * r, 0.12 * r), depth = pp > 0.0 ? (ph - from * p) / pp : 0.0;
    if (depth < 0.0 || (shape != TankEnd::Flat && depth < 0.01 * r))
      continue;
    double off = 0.0;
    for (const Height& s : seen)
      off += (s.h - from - depth * part(s.q)) * (s.h - from - depth * part(s.q));
    if (off < 0.9 * best)
      best = off, moved = from, head->shape = shape, head->depth = depth;
  }
  if (std::isfinite(best)) {
    *end += way * moved;
    head->off = std::sqrt(best / static_cast<double>(seen.size()));
  }
  return true;
}

/// The area of a disc of \p radius below a line \p above its middle.
double AreaBelow(double radius, double above) {
  if (!(radius > 0.0) || above <= -radius)
    return 0.0;
  if (above >= radius)
    return kPi * radius * radius;
  return radius * radius * (kPi - std::acos(above / radius)) + above * std::sqrt(radius * radius - above * above);
}

/// Of a length of shell whose radius goes evenly from \p a to \p b.
double ConeVolume(double length, double a, double b) { return kPi * length * (a * a + a * b + b * b) / 3.0; }

double LengthOf(const ScannedTank& tank) { return Length(Sub(tank.to, tank.from)); }

}  // namespace

ScannedTank FindTank(const Vec3& at, const TankSettings& settings, const PointsNear& pointsNear) {
  ScannedTank tank;
  bool stopped = false;
  std::optional<Piece> start;
  double reach = 0.0;
  for (reach = 0.1; !start && reach < 2.0; reach *= 1.5) {
    std::vector<double> xyz;
    if (!pointsNear(at, reach, &xyz))
      return tank;
    if (xyz.size() / 3 < 30)
      continue;
    const PlaneFit plane = FindPlane(xyz, at, std::max(0.02, 0.1 * reach));
    if (plane.ok && plane.points * 2 > static_cast<int>(xyz.size() / 3))
      start = Piece{at, plane.normal};
  }
  if (!start)
    return tank;
  std::optional<Shell> shell;
  for (double stride = std::max(0.25, reach); !shell && stride < 20.0; stride *= 2.0) {
    const std::vector<Piece> pieces = SurfaceFrom(*start, stride, reach, 700, pointsNear, &stopped);
    if (stopped)
      return tank;
    shell = ShellOf(pieces, settings);
    if (shell && stride > 0.6 * shell->radius)
      shell.reset();
  }
  if (!shell)
    return tank;

  // All of the shell, twice: from one side its direction is only known well once it is seen to its ends.
  std::map<double, RingLook> rings;
  double ends[2] = {};
  std::vector<double> points;
  std::optional<Shells> shells;
  for (int pass = 0; pass < 3; ++pass) {
    shells.emplace(*shell, pointsNear);
    rings.clear();
    points.clear();
    const double click = Dot(Sub(at, shell->at), shells->frame().w);
    const auto first = shells->look(click, &points);
    if (!first || !OnShell(*first, shell->radius))
      return tank;
    rings[click] = *first;
    const double step = std::clamp(0.12 * shell->radius, 0.25, 2.0);
    for (const int side : {0, 1})
      if (!GoAlong(*shells, click, side == 0 ? -1.0 : 1.0, step, settings, &rings, &points, &ends[side]))
        return tank;
    if (pass == 2)
      break;
    // The straight through the middles of the rings.
    std::vector<Vec3> middles;
    std::vector<double> radii;
    for (const auto& [t, ring] : rings)
      if (const auto c = shells->circle(ring); c && std::hypot(c->u, c->v) < 0.1 * shell->radius) {
        middles.push_back(shells->onAxis(t, *c));
        radii.push_back(c->r);
      }
    if (middles.size() < 3)
      break;
    Vec3 mean, dir = shells->frame().w;
    for (const Vec3& m : middles)
      mean = Add(mean, Scale(Sub(m, middles.front()), 1.0 / static_cast<double>(middles.size())));
    mean = Add(mean, middles.front());
    // Of a shell that is shorter than it is wide the direction is better known from its surface.
    if (ends[1] - ends[0] > 0.8 * shell->radius) {
      SpreadSum sum;
      for (const Vec3& m : middles)
        sum.add(Sub(m, mean));
      dir = sum.spread().axis[2];
    }
    if (Dot(dir, shells->frame().w) < 0.0)
      dir = Scale(dir, -1.0);
    shell = Shell{mean, dir, Middle(radii)};
  }
  if (!(ends[1] - ends[0] > 0.1 * shell->radius) || rings.size() < 2)
    return tank;
  for (const int side : {0, 1})
    if (!LookAtHead(*shells, &ends[side], side == 0 ? -1.0 : 1.0, pointsNear, &tank.heads[static_cast<std::size_t>(side)]))
      return tank;

  std::vector<double> radii;
  for (const auto& [t, ring] : rings) {
    std::vector<double> r, own;
    // How round it is, is seen from its own middle: a shell that bows is still round.
    const auto circle = shells->circle(ring);
    for (int k = 0; k < kRound; ++k) {
      // The middle one of three in a row: a pipe or a ladder is on one alone.
      std::vector<double> three;
      for (const int j : {k - 1, k, k + 1})
        if (const double v = ring.radius[static_cast<std::size_t>((j + kRound) % kRound)]; v > 0.0)
          three.push_back(v);
      if (ring.radius[static_cast<std::size_t>(k)] > 0.0 && three.size() == 3) {
        r.push_back(Middle(three));
        const double a = 2.0 * kPi * k / kRound;
        own.push_back(circle ? std::hypot(r.back() * std::cos(a) - circle->u, r.back() * std::sin(a) - circle->v) : r.back());
      }
    }
    if (r.size() < 3)
      continue;
    tank.rings.push_back({t - ends[0], Middle(r), *std::min_element(own.begin(), own.end()), *std::max_element(own.begin(), own.end()),
                          static_cast<double>(ring.seen) / kRound});
    radii.push_back(tank.rings.back().radius);
  }
  if (radii.empty())
    return tank;
  tank.radius = Middle(radii);
  tank.from = shells->at(ends[0]);
  tank.to = shells->at(ends[1]);
  tank.points = Thinned(points, 50'000);
  if (tank.to.z < tank.from.z) {
    const double length = ends[1] - ends[0];
    std::swap(tank.from, tank.to);
    std::swap(tank.heads[0], tank.heads[1]);
    std::reverse(tank.rings.begin(), tank.rings.end());
    for (TankRing& ring : tank.rings)
      ring.along = length - ring.along;
  }
  tank.ok = true;
  return tank;
}

ScannedTank SquareTank(const ScannedTank& tank, double toleranceDegrees, double radius) {
  ScannedTank out = tank;
  const double length = LengthOf(tank);
  const Vec3 dir = Scale(Sub(tank.to, tank.from), 1.0 / length);
  const double up = std::asin(std::clamp(dir.z, -1.0, 1.0)) * 180.0 / kPi;
  if (90.0 - up <= toleranceDegrees) {
    out.to = Add(tank.from, {0.0, 0.0, length});
  } else if (const double step = std::round(up / 45.0) * 45.0; std::fabs(up - step) <= toleranceDegrees) {
    // About its middle: neither end of a level vessel is the one that is right.
    const double a = step * kPi / 180.0;
    const Vec3 flat = Normalize({dir.x, dir.y, 0.0}), mid = Scale(Add(tank.from, tank.to), 0.5);
    const Vec3 half = Scale({flat.x * std::cos(a), flat.y * std::cos(a), std::sin(a)}, 0.5 * length);
    out.from = Sub(mid, half);
    out.to = Add(mid, half);
  }
  out.radius = radius;
  out.rings = {{0.0, radius, radius, radius, 1.0}};
  return out;
}

double RadiusAt(const ScannedTank& tank, double along) {
  const double length = LengthOf(tank);
  if (along < 0.0 || along > length) {
    const TankHead& head = tank.heads[along < 0.0 ? 0 : 1];
    const double q = (along < 0.0 ? -along : along - length) / head.depth;
    if (!(head.depth > 0.0) || q >= 1.0)
      return 0.0;
    return tank.radius * (head.shape == TankEnd::Cone ? 1.0 - q : head.shape == TankEnd::Elliptical ? std::sqrt(1.0 - q * q) : 0.0);
  }
  if (tank.rings.empty())
    return tank.radius;
  const auto next = std::lower_bound(tank.rings.begin(), tank.rings.end(), along, [](const TankRing& r, double t) { return r.along < t; });
  if (next == tank.rings.begin())
    return next->radius;
  if (next == tank.rings.end())
    return tank.rings.back().radius;
  const TankRing &a = *(next - 1), &b = *next;
  const double share = (along - a.along) / (b.along - a.along);
  return a.radius + share * (b.radius - a.radius);
}

TankVolume::TankVolume(const ScannedTank& tank)
    : tank_(tank), length_(LengthOf(tank)), widest_(tank.radius), dir_(Scale(Sub(tank.to, tank.from), 1.0 / length_)) {
  const auto add = [&](double along) {
    const double radius = RadiusAt(tank_, along);
    const double volume = shell_.empty() ? 0.0 : shell_.back().volume + ConeVolume(along - shell_.back().along, shell_.back().radius, radius);
    shell_.push_back({along, radius, volume});
    widest_ = std::max(widest_, radius);
  };
  add(0.0);
  for (const TankRing& r : tank_.rings)
    if (r.along > shell_.back().along && r.along < length_)
      add(r.along);
  add(length_);
}

double TankVolume::before(double along) const {
  // Of a head, from the shell out to a share \p q of its depth.
  const auto head = [&](std::size_t end, double q) {
    const TankHead& h = tank_.heads[end];
    q = std::clamp(q, 0.0, 1.0);
    const double disc = kPi * tank_.radius * tank_.radius * h.depth;
    return h.shape == TankEnd::Cone ? disc * (1.0 - std::pow(1.0 - q, 3.0)) / 3.0 : h.shape == TankEnd::Elliptical ? disc * (q - q * q * q / 3.0) : 0.0;
  };
  const double first = head(0, 1.0);
  if (along < 0.0)
    return tank_.heads[0].depth > 0.0 ? first - head(0, -along / tank_.heads[0].depth) : 0.0;
  if (along >= length_)
    return first + shell_.back().volume + (tank_.heads[1].depth > 0.0 ? head(1, (along - length_) / tank_.heads[1].depth) : 0.0);
  const Knot& k = *(std::upper_bound(shell_.begin(), shell_.end(), along, [](double t, const Knot& knot) { return t < knot.along; }) - 1);
  return first + k.volume + ConeVolume(along - k.along, k.radius, RadiusAt(tank_, along));
}

double TankVolume::below(double z) const {
  const double lean = std::hypot(dir_.x, dir_.y);
  // Discs across the axis. The level cuts those between here and there; the ones before are all below it.
  const double infinite = std::numeric_limits<double>::infinity(), above = z - tank_.from.z, slack = widest_ * lean;
  const double cutFrom = dir_.z > 1e-12 ? (above - slack) / dir_.z : -infinite, cutTo = dir_.z > 1e-12 ? (above + slack) / dir_.z : infinite;
  double volume = cutFrom > -infinite ? before(cutFrom) : 0.0;
  const auto cut = [&](double partFrom, double partTo) {
    const double from = std::max(partFrom, cutFrom), to = std::min(partTo, cutTo);
    if (!(lean > 0.0) || !(to > from))
      return;
    constexpr double kDisc = 0.25;  // feet
    const int discs = static_cast<int>(std::clamp((to - from) / kDisc, 64.0, 400.0));
    const double step = (to - from) / discs;
    for (int i = 0; i < discs; ++i) {
      const double along = from + (i + 0.5) * step;
      volume += step * AreaBelow(RadiusAt(tank_, along), (above - along * dir_.z) / lean);
    }
  };
  cut(-tank_.heads[0].depth, 0.0);
  cut(0.0, length_);
  cut(length_, length_ + tank_.heads[1].depth);
  return volume;
}

std::array<double, 2> ReachOf(const ScannedTank& tank) {
  const double length = LengthOf(tank);
  const Vec3 dir = Scale(Sub(tank.to, tank.from), 1.0 / length);
  const double lean = std::hypot(dir.x, dir.y);
  std::array<double, 2> reach{std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity()};
  constexpr int kSteps = 400;
  const double from = -tank.heads[0].depth, to = length + tank.heads[1].depth;
  for (int i = 0; i <= kSteps; ++i) {
    const double along = from + (to - from) * i / kSteps, z = tank.from.z + along * dir.z, r = RadiusAt(tank, along) * lean;
    reach = {std::min(reach[0], z - r), std::max(reach[1], z + r)};
  }
  return reach;
}

}  // namespace pointcloud

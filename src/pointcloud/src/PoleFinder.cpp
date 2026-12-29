#include "GoSurvey/PointCloud/PoleFinder.hpp"

#include "CircleFit.hpp"
#include "GoSurvey/PointCloud/PlaneFit.hpp"
#include "PointMath.hpp"

#include <array>
#include <deque>
#include <limits>
#include <map>
#include <set>

namespace pointcloud {

using namespace detail;

namespace {

/// The shaft where it was looked at.
struct Ring {
  Vec3 middle;
  double radius = 0.0, seen = 0.0;
  bool round = true;
  std::vector<double> points;
};

/// The points within \p half of the height of \p at and \p reach of it in plan.
bool Disc(const Vec3& at, double reach, double half, const PointsNear& pointsNear, std::vector<double>* out) {
  std::vector<double> around;
  if (!pointsNear(at, std::hypot(reach, half), &around))
    return false;
  for (std::size_t i = 0; i < around.size() / 3; ++i)
    if (const Vec3 p = PointAt(around, i); std::fabs(p.z - at.z) <= half && std::hypot(p.x - at.x, p.y - at.y) <= reach)
      Append(out, p);
  return true;
}

/// The shaft that \p points, a thin disc of the scan about \p at, go round.
std::optional<Ring> RingOf(const std::vector<double>& points, const Vec3& at, const PoleSettings& settings) {
  const std::size_t n = points.size() / 3;
  constexpr std::size_t kFewest = 8;
  if (n < kFewest)
    return std::nullopt;
  std::vector<Flat> flat;
  for (std::size_t i = 0; i < n; ++i)
    flat.push_back({points[i * 3] - at.x, points[i * 3 + 1] - at.y});
  const auto c = FitCircle(flat, 0.0);
  if (!c || c->r < settings.smallestRadius || c->r > settings.largestRadius)
    return std::nullopt;
  const double slack = 0.02 + 0.1 * c->r;  // bark
  Ring ring;
  std::vector<double> angles;
  for (std::size_t i = 0; i < n; ++i)
    if (const double du = flat[i].u - c->u, dv = flat[i].v - c->v; std::fabs(std::hypot(du, dv) - c->r) <= slack) {
      angles.push_back(std::atan2(dv, du));
      Append(&ring.points, PointAt(points, i));
    }
  if (angles.size() < kFewest || angles.size() * 10 < n * 6)
    return std::nullopt;
  const double arc = ArcOf(angles);
  if (arc < kPi / 3.0)
    return std::nullopt;
  ring.middle = {at.x + c->u, at.y + c->v, at.z};
  ring.radius = c->r;
  ring.seen = arc / (2.0 * kPi);
  return ring;
}

/// A post too thin to tell its shape, or one that is not round: a bunch of points no wider than half a foot with nothing beside it.
std::optional<Ring> ThinPost(const std::vector<double>& points, const Vec3& at) {
  constexpr double kWidest = 0.5, kClear = 0.35;
  std::vector<double> xs, ys;
  std::vector<double> in;
  for (std::size_t i = 0; i < points.size() / 3; ++i)
    if (const Vec3 p = PointAt(points, i); std::hypot(p.x - at.x, p.y - at.y) <= kWidest) {
      xs.push_back(p.x), ys.push_back(p.y);
      Append(&in, p);
    }
  if (xs.size() < 5)
    return std::nullopt;
  Ring ring;
  const double x0 = Quantile(xs, 0.02), x1 = Quantile(xs, 0.98), y0 = Quantile(ys, 0.02), y1 = Quantile(ys, 0.98);
  ring.middle = {0.5 * (x0 + x1), 0.5 * (y0 + y1), at.z};
  double widest = 0.0;
  for (std::size_t i = 0; i < xs.size(); ++i)
    widest = std::max(widest, std::hypot(xs[i] - ring.middle.x, ys[i] - ring.middle.y));
  if (2.0 * widest > kWidest || widest < 0.02)
    return std::nullopt;
  for (std::size_t i = 0; i < points.size() / 3; ++i)
    if (const Vec3 p = PointAt(points, i); std::hypot(p.x - ring.middle.x, p.y - ring.middle.y) > widest + 0.02 &&
                                           std::hypot(p.x - ring.middle.x, p.y - ring.middle.y) < widest + kClear)
      return std::nullopt;
  ring.radius = widest;
  ring.round = false;
  ring.points = std::move(in);
  return ring;
}

/// The shaft with the clicked point on it, however thick it is.
std::optional<Ring> FirstRing(const Vec3& at, const PoleSettings& settings, const PointsNear& pointsNear, bool* stopped) {
  for (const double half : {0.15, 0.4, 1.0}) {
    for (double reach = 0.25; reach < 4.0 * settings.largestRadius; reach *= 1.5) {
      std::vector<double> points;
      if (!Disc(at, reach, half, pointsNear, &points)) {
        *stopped = true;
        return std::nullopt;
      }
      auto ring = RingOf(points, at, settings);
      const double from = ring ? std::hypot(ring->middle.x - at.x, ring->middle.y - at.y) : 0.0;
      // All of its near side is in the disc, and the click is on it.
      if (ring && ring->radius < 0.65 * reach && std::fabs(from - ring->radius) < 0.05 + 0.15 * ring->radius)
        return ring;
    }
    std::vector<double> points;
    if (!Disc(at, 1.0, half, pointsNear, &points)) {
      *stopped = true;
      return std::nullopt;
    }
    if (auto post = ThinPost(points, at))
      return post;
  }
  return std::nullopt;
}

/// x and y as they go with z, nearest the middles of the rings. Those far off count for little.
struct Line {
  Vec3 at;  ///< on it
  double dx = 0.0, dy = 0.0;  ///< for each foot up
  [[nodiscard]] Vec3 on(double z) const { return {at.x + dx * (z - at.z), at.y + dy * (z - at.z), z}; }
};
Line LineOf(const std::vector<Ring>& rings) {
  Line line;
  line.at = rings.front().middle;
  std::vector<double> weight(rings.size(), 1.0);
  for (int pass = 0; pass < 8; ++pass) {
    double all = 0.0, zz = 0.0, zx = 0.0, zy = 0.0;
    Vec3 middle;
    for (std::size_t i = 0; i < rings.size(); ++i) {
      middle = Add(middle, Scale(Sub(rings[i].middle, rings.front().middle), weight[i]));
      all += weight[i];
    }
    middle = Scale(middle, 1.0 / all);
    for (std::size_t i = 0; i < rings.size(); ++i) {
      const Vec3 d = Sub(Sub(rings[i].middle, rings.front().middle), middle);
      zz += weight[i] * d.z * d.z, zx += weight[i] * d.z * d.x, zy += weight[i] * d.z * d.y;
    }
    line.at = Add(rings.front().middle, middle);
    constexpr double kShort = 0.05;  // too low to tell a lean
    line.dx = zz > kShort * all ? zx / zz : 0.0;
    line.dy = zz > kShort * all ? zy / zz : 0.0;
    std::vector<double> off;
    for (const Ring& r : rings)
      off.push_back(Length(Sub(r.middle, line.on(r.middle.z))));
    const double width = std::max(0.01, 3.0 * Middle(off));
    for (std::size_t i = 0; i < rings.size(); ++i)
      weight[i] = 1.0 / ((1.0 + off[i] * off[i] / (width * width)) * (1.0 + off[i] * off[i] / (width * width)));
  }
  return line;
}

/// Follows the shaft from \p first up, or down with \p way -1, and adds what it finds. False when it was stopped.
bool Follow(const Ring& first, double way, const PoleSettings& settings, const PointsNear& pointsNear, std::vector<Ring>* out) {
  constexpr double kStep = 0.5;
  constexpr std::size_t kLook = 8;  // rings that say where it goes on
  std::vector<Ring> last{first};
  double lastZ = first.middle.z;
  const double steepest = std::tan(settings.steepest * kPi / 180.0);
  for (double z = first.middle.z + way * kStep; std::fabs(z - lastZ) <= settings.longestGap && std::fabs(z - first.middle.z) <= settings.tallest; z += way * kStep) {
    const Ring& before = last.back();
    const Line line = last.size() >= 4 ? LineOf(last) : Line{before.middle, 0.0, 0.0};
    const Vec3 at = line.on(z);
    std::vector<double> points;
    if (!Disc(at, 1.5 * before.radius + 0.2, 0.2, pointsNear, &points))
      return false;
    auto ring = first.round ? RingOf(points, at, settings) : std::nullopt;
    if (!ring)
      ring = before.radius < 0.3 ? ThinPost(points, at) : std::nullopt;
    if (!ring)
      continue;
    const double strayed = std::hypot(ring->middle.x - at.x, ring->middle.y - at.y), up = std::fabs(z - lastZ);
    const double grown = std::fabs(ring->radius - before.radius);
    if (strayed > 0.05 + 0.3 * before.radius + (last.size() < 4 ? steepest * up : 0.05 * up) || grown > 0.03 + 0.2 * before.radius + 0.02 * up)
      continue;
    ring->round = ring->round && first.round;
    lastZ = z;
    last.push_back(*ring);
    if (last.size() > kLook)
      last.erase(last.begin());
    out->push_back(std::move(*ring));
  }
  return true;
}

/// The ground about the foot: the middle of the lowest points on each side, so that a slope evens out.
std::optional<double> GroundAt(const Line& axis, double low, double radius, const PointsNear& pointsNear, bool* stopped) {
  constexpr double kDown = 8.0, kUp = 2.0, kOut = 3.0;
  constexpr int kSides = 8;
  std::array<std::vector<double>, kSides> heights;
  const double inner = 1.2 * radius + 0.15, outer = radius + kOut;
  for (double z = low - kDown; z <= low + kUp; z += 1.0) {
    std::vector<double> points;
    if (!Disc(axis.on(z), outer, 0.5, pointsNear, &points)) {
      *stopped = true;
      return std::nullopt;
    }
    for (std::size_t i = 0; i < points.size() / 3; ++i) {
      const Vec3 d = Sub(PointAt(points, i), axis.on(z));
      if (std::hypot(d.x, d.y) >= inner)
        heights[static_cast<std::size_t>((std::atan2(d.y, d.x) + kPi) / (2.0 * kPi) * kSides) % kSides].push_back(z + d.z);
    }
  }
  constexpr std::size_t kFewest = 5;
  std::vector<double> sides;
  for (const auto& side : heights)
    if (side.size() >= kFewest)
      sides.push_back(Quantile(side, 0.1));
  if (sides.size() < 2)
    return std::nullopt;
  // Lower than most of the rest is a hole, higher is a wall or a bush that hides the ground.
  const double middle = Middle(sides);
  double sum = 0.0;
  int count = 0;
  for (const double z : sides)
    if (std::fabs(z - middle) < 1.0)
      sum += z, ++count;
  return sum / count;
}

/// What is joined to the shaft: leaves, arms, wires, a sign.
class Joined {
 public:
  static constexpr double kCube = 0.75;

  Joined(const Line& axis, double low, const PoleSettings& settings) : axis_(axis), low_(low), settings_(settings) {}

  /// Goes outwards from the axis between \p from and \p to. False when it was stopped.
  bool find(double from, double to, const PointsNear& pointsNear) {
    std::deque<Key> next;
    const auto visit = [&](const Key& k) {
      if (joined_.count(k) || cubes_.find(k) == cubes_.end())
        return;
      joined_.insert(k);
      next.push_back(k);
    };
    for (double z = from; z <= to; z += 0.5 * kCube) {
      const Key k = cubeAt(axis_.on(z));
      if (!load(k, pointsNear))
        return false;
      forBeside(k, visit);
    }
    while (!next.empty() && blocks_.size() < kMostBlocks) {
      const Key k = next.front();
      next.pop_front();
      if (!load(k, pointsNear))
        return false;
      forBeside(k, visit);
    }
    return true;
  }

  struct Cube {
    Vec3 middle;
    double top = -std::numeric_limits<double>::infinity();
    std::vector<double> points;  ///< near the axis only
    int count = 0;
  };
  /// Gives \p use each joined cube and how far its middle is from the axis.
  template <class Use>
  void forEach(Use use) const {
    for (const Key& k : joined_) {
      const Cube& c = cubes_.at(k);
      const Vec3 a = axis_.on(c.middle.z);
      use(c, c.middle.x - a.x, c.middle.y - a.y);
    }
  }

 private:
  using Key = std::array<int, 3>;
  static constexpr int kBlock = 4;  ///< cubes read at once, each way
  static constexpr std::size_t kMostBlocks = 20'000;

  static int cubeOf(double v) { return static_cast<int>(std::floor(v / kCube)); }
  [[nodiscard]] Key cubeAt(const Vec3& p) const { return {cubeOf(p.x - axis_.at.x), cubeOf(p.y - axis_.at.y), cubeOf(p.z - axis_.at.z)}; }
  static int blockOf(int cube) { return cube >= 0 ? cube / kBlock : (cube + 1) / kBlock - 1; }

  template <class Use>
  static void forBeside(const Key& k, Use use) {
    for (int i = 0; i < 27; ++i)
      use({k[0] + i % 3 - 1, k[1] + i / 3 % 3 - 1, k[2] + i / 9 - 1});
  }

  /// Reads the blocks the cube \p k and those beside it are in.
  bool load(const Key& k, const PointsNear& pointsNear) {
    bool ok = true;
    forBeside(k, [&](const Key& beside) {
      const Key block{blockOf(beside[0]), blockOf(beside[1]), blockOf(beside[2])};
      if (!ok || !blocks_.insert(block).second)
        return;
      const double side = kBlock * kCube;
      const Vec3 middle = Add(axis_.at, Scale({block[0] + 0.5, block[1] + 0.5, block[2] + 0.5}, side));
      const Vec3 a = axis_.on(middle.z);
      if (std::hypot(middle.x - a.x, middle.y - a.y) > settings_.widestCrown || middle.z > low_ + settings_.tallest)
        return;
      std::vector<double> points;
      ok = pointsNear(middle, 0.5 * std::sqrt(3.0) * side, &points);
      for (std::size_t i = 0; ok && i < points.size() / 3; ++i) {
        const Vec3 p = PointAt(points, i);
        const Key at = cubeAt(p);
        if (p.z < low_ || Key{blockOf(at[0]), blockOf(at[1]), blockOf(at[2])} != block)
          continue;
        Cube& c = cubes_[at];
        ++c.count;
        c.middle = Add(c.middle, Scale(Sub(p, c.middle), 1.0 / c.count));
        c.top = std::max(c.top, p.z);
        constexpr double kKept = 9.0;  // where a sign can be
        constexpr std::size_t kMostKept = 3 * 60;
        const Vec3 on = axis_.on(p.z);
        if (c.points.size() < kMostKept && std::hypot(p.x - on.x, p.y - on.y) < kKept)
          Append(&c.points, p);
      }
    });
    return ok;
  }

  Line axis_;
  double low_;
  PoleSettings settings_;
  std::map<Key, Cube> cubes_;
  std::set<Key> joined_, blocks_;
};

/// Leaves are on most sides of a trunk, and many. Arms, wires and lamps are not.
bool HasLeaves(const Joined& joined, double radius) {
  constexpr std::size_t kSides = 8;
  constexpr double kReach = 8.0;
  constexpr int kFewest = 60, kFewestOnSide = 4;
  std::array<int, kSides> on{};
  int all = 0;
  joined.forEach([&](const Joined::Cube&, double dx, double dy) {
    if (const double d = std::hypot(dx, dy); d < radius + 0.75 || d > radius + kReach)
      return;
    ++all;
    ++on[static_cast<std::size_t>((std::atan2(dy, dx) + kPi) / (2.0 * kPi) * kSides) % kSides];
  });
  return all >= kFewest && std::count_if(on.begin(), on.end(), [](int n) { return n >= kFewestOnSide; }) >= 6;
}

/// How many steps out from the trunk one side of a crown goes, before the next tree. \p tops is the highest leaf at each step, and
/// -infinity where there is none. Two crowns that touch have a dip between them, deeper than \p dip on both sides.
std::size_t EndOfCrown(const std::vector<double>& tops, double dip) {
  constexpr std::size_t kGap = 4;  // steps without a leaf; fewer are only thin
  double highest = -std::numeric_limits<double>::infinity(), lowest = -highest;
  std::size_t last = 0, at = 0;
  for (std::size_t i = 0; i < tops.size(); ++i) {
    if (std::isinf(tops[i]))
      continue;
    if (tops[i] > lowest + dip)
      return at;
    if (!std::isinf(highest) && i > last + kGap)
      return last + 1;
    highest = std::max(highest, tops[i]);
    if (tops[i] < std::min(highest - dip, lowest)) {
      lowest = tops[i];
      at = i;
    }
    last = i;
  }
  return tops.size();
}

/// How far the leaves reach: the middle of what each side does up to the next tree, so that a tree or a wire that touches it counts for
/// little. When not \p allRound, as with bare branches, only the sides that have something count.
void MeasureCrown(const Joined& joined, bool allRound, double radius, ScannedPole* pole) {
  constexpr std::size_t kSides = 16;
  constexpr double kNone = -std::numeric_limits<double>::infinity();
  const auto sideOf = [](double dx, double dy) { return static_cast<std::size_t>((std::atan2(dy, dx) + kPi) / (2.0 * kPi) * kSides) % kSides; };
  const auto stepOf = [](double dx, double dy) { return static_cast<std::size_t>(std::hypot(dx, dy) / Joined::kCube); };
  std::array<std::vector<double>, kSides> tops, reach;
  double highest = pole->top.z;
  joined.forEach([&](const Joined::Cube& c, double dx, double dy) {
    std::vector<double>& side = tops[sideOf(dx, dy)];
    const std::size_t step = stepOf(dx, dy);
    side.resize(std::max(side.size(), step + 1), kNone);
    side[step] = std::max(side[step], c.top);
    highest = std::max(highest, c.top);
  });
  const double dip = std::max(2.0, 0.08 * (highest - pole->foot.z));  // less is a limb
  std::array<std::size_t, kSides> end{};
  for (std::size_t i = 0; i < kSides; ++i)
    end[i] = EndOfCrown(tops[i], dip);
  joined.forEach([&](const Joined::Cube&, double dx, double dy) {
    if (const std::size_t i = sideOf(dx, dy); stepOf(dx, dy) < end[i])
      reach[i].push_back(std::hypot(dx, dy) + 0.25 * Joined::kCube);
  });
  std::vector<double> sides;
  for (const auto& side : reach)
    if (const double out = Quantile(side, 0.98); allRound || out > radius + Joined::kCube)
      sides.push_back(out);
  pole->crownRadius = Middle(sides);
  joined.forEach([&](const Joined::Cube& c, double dx, double dy) {
    if (std::hypot(dx, dy) <= pole->crownRadius && stepOf(dx, dy) < end[sideOf(dx, dy)])
      pole->crownTop = std::max(pole->crownTop, c.top);
  });
}

/// The largest flat upright plate fixed to the post. \p alone says whether it is most of what there is on it.
std::optional<SignPanel> PanelOn(const Joined& joined, const Line& axis, double radius, bool* alone) {
  std::vector<double> plate;
  std::map<int, std::vector<double>> byHeight;
  joined.forEach([&](const Joined::Cube& c, double, double) {
    for (std::size_t i = 0; i < c.points.size() / 3; ++i) {
      const Vec3 p = PointAt(c.points, i), a = axis.on(p.z);
      if (std::hypot(p.x - a.x, p.y - a.y) < radius + 0.06)
        continue;
      Append(&plate, p);
      Append(&byHeight[static_cast<int>(std::floor(2.0 * p.z))], p);
    }
  });
  constexpr std::size_t kFewest = 40;
  if (plate.size() / 3 < kFewest)
    return std::nullopt;
  const auto most = std::max_element(byHeight.begin(), byHeight.end(), [](const auto& a, const auto& b) { return a.second.size() < b.second.size(); });
  constexpr double kThick = 0.08;
  PlaneFit plane;
  for (const std::size_t k : {std::size_t{1}, std::size_t{3}, std::size_t{5}})  // one of a few points of it: some are not on the plate
    if (const PlaneFit f = FindPlane(plate, PointAt(most->second, most->second.size() / 3 * k / 6), kThick); f.ok && f.points > plane.points)
      plane = f;
  constexpr double kUpright = 0.35;
  if (!plane.ok || std::fabs(plane.normal.z) > kUpright)
    return std::nullopt;
  *alone = static_cast<std::size_t>(plane.points) * 10 >= plate.size() / 3 * 6;
  const Vec3 normal = Normalize({plane.normal.x, plane.normal.y, 0.0}), along{-normal.y, normal.x, 0.0};
  if (std::fabs(Dot(Sub(axis.on(plane.at.z), plane.at), normal)) > radius + 0.6)
    return std::nullopt;  // it is not on the post
  std::vector<double> us, vs;
  constexpr double kCell = 0.35;
  std::set<std::pair<int, int>> filled;
  for (std::size_t i = 0; i < plate.size() / 3; ++i) {
    const Vec3 d = Sub(PointAt(plate, i), plane.at);
    if (std::fabs(Dot(d, plane.normal)) > kThick)
      continue;
    us.push_back(Dot(d, along)), vs.push_back(d.z);
    filled.insert({static_cast<int>(std::floor(us.back() / kCell)), static_cast<int>(std::floor(vs.back() / kCell))});
  }
  const double u0 = Quantile(us, 0.005), u1 = Quantile(us, 0.995), v0 = Quantile(vs, 0.005), v1 = Quantile(vs, 0.995);
  SignPanel panel;
  panel.width = u1 - u0, panel.height = v1 - v0;
  if (panel.width < 0.6 || panel.height < 0.4 || panel.width > 12.0 * panel.height)
    return std::nullopt;  // an arm, or a bracket
  constexpr double kFilled = 0.6;
  if (static_cast<double>(filled.size()) * kCell * kCell < kFilled * panel.width * panel.height)
    return std::nullopt;
  panel.normal = normal;
  panel.middle = Add(plane.at, Add(Scale(along, 0.5 * (u0 + u1)), Vec3{0.0, 0.0, 0.5 * (v0 + v1)}));
  return panel;
}

/// How high the shaft goes above its last ring: a cap, or where it gets too thin to measure.
bool TipAbove(const Line& axis, double radius, double* z, const PointsNear& pointsNear) {
  constexpr double kGap = 1.0;
  for (double at = *z; at < *z + kGap; at += 0.5) {
    std::vector<double> points;
    if (!Disc(axis.on(at), radius + 0.1, 0.25, pointsNear, &points))
      return false;
    for (std::size_t i = 0; i < points.size() / 3; ++i)
      *z = std::max(*z, points[i * 3 + 2]);
  }
  return true;
}

}  // namespace

double RadiusAt(const ScannedPole& pole, double z) {
  const auto& r = pole.rings;
  if (r.empty())
    return 0.0;
  if (z <= r.front().z)
    return r.front().radius;
  for (std::size_t i = 1; i < r.size(); ++i)
    if (z <= r[i].z)
      return r[i - 1].radius + (r[i].radius - r[i - 1].radius) * (z - r[i - 1].z) / (r[i].z - r[i - 1].z);
  return r.back().radius;
}

Vec3 AxisAt(const ScannedPole& pole, double z) {
  const double height = pole.top.z - pole.foot.z;
  return height > 0.0 ? Add(pole.foot, Scale(Sub(pole.top, pole.foot), (z - pole.foot.z) / height)) : pole.foot;
}

ScannedPole FindPole(const Vec3& at, const PoleSettings& settings, const PointsNear& pointsNear) {
  bool stopped = false;
  const auto first = FirstRing(at, settings, pointsNear, &stopped);
  if (!first)
    return {};
  std::vector<Ring> up{*first}, down;
  if (!Follow(*first, 1.0, settings, pointsNear, &up) || !Follow(*first, -1.0, settings, pointsNear, &down))
    return {};
  std::vector<Ring> rings(down.rbegin(), down.rend());
  rings.insert(rings.end(), up.begin(), up.end());
  constexpr std::size_t kFewestRings = 3;
  if (rings.size() < kFewestRings)
    return {};
  const Line axis = LineOf(rings);
  if (std::hypot(axis.dx, axis.dy) > std::tan(settings.steepest * kPi / 180.0))
    return {};

  ScannedPole pole;
  pole.round = first->round;
  std::vector<double> radii;
  for (const Ring& r : rings)
    radii.push_back(r.radius);
  for (std::size_t i = 0; i < rings.size(); ++i) {
    // The middle one of five, so that a bracket or a knot does not show.
    const std::size_t from = i < 2 ? 0 : i - 2, to = std::min(rings.size(), i + 3);
    pole.rings.push_back({rings[i].middle.z, Middle({radii.begin() + static_cast<std::ptrdiff_t>(from), radii.begin() + static_cast<std::ptrdiff_t>(to)}), rings[i].seen});
    pole.points.insert(pole.points.end(), rings[i].points.begin(), rings[i].points.end());
  }
  constexpr std::size_t kMostPoints = 20'000;
  pole.points = Thinned(pole.points, kMostPoints);
  const double radius = Middle(radii), low = pole.rings.front().z;
  const auto ground = GroundAt(axis, low, pole.rings.front().radius, pointsNear, &stopped);
  if (stopped)
    return {};
  pole.groundSeen = ground && *ground < pole.rings.back().z;
  const double foot = pole.groundSeen ? *ground : low;
  double top = pole.rings.back().z;
  if (!TipAbove(axis, RadiusAt(pole, top), &top, pointsNear))
    return {};
  pole.foot = axis.on(foot);
  pole.top = axis.on(top);
  pole.crownTop = top;

  constexpr double kClear = 2.5;  // of the ground and what grows on it
  if (top > foot + kClear) {
    Joined joined(axis, foot + kClear, settings);
    if (!joined.find(foot + kClear, top + settings.longestGap, pointsNear))
      return {};
    // Both are measured whatever it looks like: the user can say that it is the other.
    const bool leaves = HasLeaves(joined, radius);
    MeasureCrown(joined, leaves, radius, &pole);
    bool alone = false;
    pole.panel = PanelOn(joined, axis, radius, &alone);
    if (leaves)
      pole.kind = PoleKind::Tree;
    else if (pole.panel && alone)
      pole.kind = PoleKind::Sign;
  }
  pole.ok = true;
  return pole;
}

}  // namespace pointcloud

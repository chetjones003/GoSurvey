#include "GoSurvey/PointCloud/EdgeFinder.hpp"

#include "GoSurvey/PointCloud/PlaneFit.hpp"
#include "PointMath.hpp"

#include <array>
#include <limits>
#include <optional>

namespace pointcloud {

using namespace detail;

namespace {

constexpr double kDegree = kPi / 180.0;
/// Lengths for a dense scan, in feet. A thin one is looked at with all of them two or four times as long.
constexpr double kBin = 0.04;     ///< across the edge
constexpr double kBeside = 0.4;   ///< of the ground on each side that is taken as flat
constexpr double kReach = 1.0;    ///< to each side of where the edge is expected
constexpr double kSlab = 0.6;     ///< along the edge
constexpr double kStride = 0.5;   ///< between looks

struct Look {
  Vec3 top, bottom;
  double height = 0.0;  ///< of the step, more than 0 when the higher side is on the left of the heading
  double turn = 0.0;    ///< of the slope at a break, radians
  double score = 0.0;
};

/// The straight z = at + slope x of some of the bins, from sums.
struct Sums {
  double n = 0.0, x = 0.0, z = 0.0, xx = 0.0, xz = 0.0, zz = 0.0;
  void add(double px, double pz) { n += 1.0, x += px, z += pz, xx += px * px, xz += px * pz, zz += pz * pz; }
  Sums operator-(const Sums& o) const { return {n - o.n, x - o.x, z - o.z, xx - o.xx, xz - o.xz, zz - o.zz}; }
  /// False with fewer than 4. \p left is the sum of the squares left over.
  bool fit(double* at, double* slope, double* left) const {
    const double det = n * xx - x * x;
    if (n < 4.0 || !(det > 1e-12))
      return false;
    *slope = (n * xz - x * z) / det;
    *at = (z - *slope * x) / n;
    *left = std::max(0.0, zz - *at * z - *slope * xz);
    return true;
  }
};

Vec3 LeftOf(const Vec3& heading) { return {-heading.y, heading.x, 0.0}; }

class Finder {
 public:
  Finder(const EdgeSettings& settings, double scale) : settings_(settings), scale_(scale) {}

  [[nodiscard]] double radius() const { return scale_ * std::hypot(kReach, 0.5 * kSlab); }
  [[nodiscard]] double stride() const { return scale_ * kStride; }

  /// The edge across \p heading, which is level, at most \p aside of \p at. \p asBreak: a break in slope, not a step.
  [[nodiscard]] std::optional<Look> look(const std::vector<double>& xyz, const Vec3& at, const Vec3& heading, double aside, bool asBreak) const {
    const Vec3 left = LeftOf(heading);
    const double bin = scale_ * kBin, reach = scale_ * kReach;
    const std::size_t bins = 2 * static_cast<std::size_t>(reach / bin);
    std::vector<std::vector<double>> places(bins), heights(bins);
    struct Flat {
      double x, z;
    };
    std::vector<Flat> flat;
    for (std::size_t i = 0; i < xyz.size() / 3; ++i) {
      const Vec3 d = Sub(PointAt(xyz, i), at);
      const double x = Dot(d, left);
      if (std::fabs(Dot(d, heading)) > 0.5 * scale_ * kSlab || std::fabs(x) >= reach || std::fabs(d.z) > reach)
        continue;
      const std::size_t in = std::min(bins - 1, static_cast<std::size_t>((x + reach) / bin));
      places[in].push_back(x);
      heights[in].push_back(d.z);
      flat.push_back({x, d.z});
    }
    // With fewer, noise alone looks like an edge.
    if (const auto filled = std::count_if(heights.begin(), heights.end(), [](const auto& h) { return !h.empty(); });
        static_cast<std::ptrdiff_t>(flat.size()) < 2 * filled)
      return std::nullopt;
    // Sums up to each bin, so that any stretch of them is fitted at once.
    std::vector<Sums> upTo(bins + 1);
    for (std::size_t i = 0; i < bins; ++i) {
      upTo[i + 1] = upTo[i];
      if (!heights[i].empty())
        upTo[i + 1].add(Middle(places[i]), Middle(heights[i]));
    }
    const std::size_t beside = static_cast<std::size_t>(scale_ * kBeside / bin), widest = asBreak ? 1 : 8;
    const double noise = std::max(0.004, 0.1 * bin);
    std::optional<Look> best;
    double breakAt = 0.0;
    for (std::size_t s = beside / 2; s + beside / 2 < bins; ++s) {
      const double from = -reach + static_cast<double>(s) * bin;
      if (std::fabs(from) > aside)
        continue;
      for (std::size_t e = s; e < s + widest && e + beside / 2 <= bins; ++e) {
        double lowAt = 0.0, lowSlope = 0.0, lowRest = 0.0, highAt = 0.0, highSlope = 0.0, highRest = 0.0;
        const Sums low = upTo[s] - upTo[s > beside ? s - beside : 0], high = upTo[std::min(bins, e + beside)] - upTo[e];
        if (!low.fit(&lowAt, &lowSlope, &lowRest) || !high.fit(&highAt, &highSlope, &highRest))
          continue;
        const double to = -reach + static_cast<double>(e) * bin;
        const double rough = std::sqrt((lowRest + highRest) / (low.n + high.n));
        if (rough > 0.03 * scale_ + noise)
          continue;
        const double right = lowAt + lowSlope * from, leftSide = highAt + highSlope * to;
        if (asBreak) {
          if (lowSlope == highSlope || 4.0 * std::min(low.n, high.n) < 3.0 * static_cast<double>(beside))
            continue;
          const double bend = std::atan(highSlope) - std::atan(lowSlope), turn = std::fabs(bend), x = (lowAt - highAt) / (highSlope - lowSlope);
          if (turn < settings_.smallestBreak * kDegree || std::fabs(x - from) > 1.5 * bin)
            continue;
          const double score = turn - 8.0 * rough;
          if (score > 0.0 && (!best || score > best->score)) {
            breakAt = x;
            best = Look{{}, {}, 0.0, bend, score};
          }
          continue;
        }
        const double height = leftSide - right;
        // Between two banks the step is steeper than both.
        const double face = std::max(to - from, bin), steep = std::fabs(height) / face;
        if (std::fabs(height) < std::max(settings_.smallestStep, 6.0 * rough) || steep < 0.7 || steep < 4.0 * std::max(std::fabs(lowSlope), std::fabs(highSlope)))
          continue;
        // Where the slope only breaks, the two sides are at one height somewhere here.
        const auto apart = [&](double x) { return (highAt + highSlope * x - lowAt - lowSlope * x) / height; };
        if (std::min(apart(from), apart(to)) < 0.6)
          continue;
        const double score = std::fabs(height) - 3.0 * rough - 0.15 * (to - from);
        if (best && score <= best->score)
          continue;
        // The face, from the points on the middle of it, meets the ground on both sides.
        const double lowZ = std::min(leftSide, right), size = std::fabs(height);
        Sums across;  // x as it changes with z
        for (const Flat& p : flat)
          if (p.x > from - bin && p.x < to + bin && p.z > lowZ + 0.25 * size && p.z < lowZ + 0.75 * size)
            across.add(p.z, p.x);
        double xRight = from, xLeft = to, ax = 0.0, k = 0.0, unused = 0.0;
        if (across.n >= 4.0) {
          if (!across.fit(&ax, &k, &unused) || std::fabs(k) > 1.5)
            ax = across.z / across.n, k = 0.0;
          const auto meet = [&](double z, double slope, double was) {
            const double x = (ax + k * z) / (1.0 - k * slope);
            return std::fabs(x - was) < 2.5 * bin ? x : was;
          };
          xRight = meet(lowAt, lowSlope, from), xLeft = meet(highAt, highSlope, to);
        }
        const Vec3 r = Add(at, Add(Scale(left, xRight), Vec3{0, 0, lowAt + lowSlope * xRight}));
        const Vec3 l = Add(at, Add(Scale(left, xLeft), Vec3{0, 0, highAt + highSlope * xLeft}));
        best = height > 0.0 ? Look{l, r, height, 0.0, score} : Look{r, l, height, 0.0, score};
      }
    }
    if (best && asBreak) {
      // The bin with the break in it belongs to neither side, so the sides are fitted again from the points themselves.
      double z = 0.0;
      for (int pass = 0; pass < 3; ++pass) {
        Sums low, high;
        for (const Flat& p : flat)
          if (const double off = p.x - breakAt; std::fabs(off) > 0.5 * bin && std::fabs(off) < 1.5 * scale_ * kBeside)
            (off < 0.0 ? low : high).add(p.x, p.z);
        double lowAt = 0.0, lowSlope = 0.0, highAt = 0.0, highSlope = 0.0, unused = 0.0;
        if (!low.fit(&lowAt, &lowSlope, &unused) || !high.fit(&highAt, &highSlope, &unused) || lowSlope == highSlope)
          return std::nullopt;
        const double x = (lowAt - highAt) / (highSlope - lowSlope);
        if (std::fabs(x) > aside + 2.0 * bin)
          return std::nullopt;
        breakAt = x;
        z = lowAt + lowSlope * x;
      }
      best->top = best->bottom = Add(at, Add(Scale(left, breakAt), Vec3{0, 0, z}));
    }
    return best;
  }

 private:
  const EdgeSettings& settings_;
  double scale_;
};

Vec3 Level(const Vec3& v) { return Normalize({v.x, v.y, 0.0}); }
Vec3 Heading(double angle) { return {std::cos(angle), std::sin(angle), 0.0}; }
double LevelLength(const Vec3& v) { return std::hypot(v.x, v.y); }
Vec3 MiddleOf(const Look& l) { return Scale(Add(l.top, l.bottom), 0.5); }

/// The best look of any heading from \p from to \p to, \p step apart.
std::optional<std::pair<Look, double>> Turned(const Finder& finder, const std::vector<double>& xyz, const Vec3& at, double from, double to,
                                              double step, double aside, bool asBreak) {
  std::optional<std::pair<Look, double>> best;
  for (double angle = from; angle < to; angle += step)
    if (const auto l = finder.look(xyz, at, Heading(angle), aside, asBreak); l && (!best || l->score > best->first.score))
      best = {*l, angle};
  return best;
}

/// The points of one look. More than this of them only cost time. False when stopped.
bool PointsRound(const Vec3& at, double radius, const PointsNear& pointsNear, std::vector<double>* xyz) {
  constexpr std::size_t kMostPoints = 40'000;
  xyz->clear();
  if (!pointsNear(at, radius, xyz))
    return false;
  if (xyz->size() / 3 > kMostPoints)
    *xyz = Thinned(*xyz, kMostPoints);
  return true;
}

struct Path {
  std::vector<Look> looks;
  std::vector<std::size_t> corners;  ///< the edge turns sharply after these
  bool closed = false;
};

/// Goes along the edge from \p seed. False when stopped.
bool Follow(const Finder& finder, const Look& seed, const Vec3& start, const EdgeSettings& settings, const PointsNear& pointsNear, Path* path) {
  const bool asBreak = seed.height == 0.0;
  const double stride = finder.stride();
  path->looks = {seed};
  Vec3 heading = start;
  double gone = 0.0, gap = 0.0;
  std::vector<double> xyz;
  const auto same = [&](const std::optional<Look>& l) {
    if (l && asBreak)
      return l->turn * seed.turn > 0.0 && std::fabs(l->turn) > 0.6 * std::fabs(seed.turn);
    return l && ((l->height * seed.height > 0.0 && std::fabs(l->height) > 0.3 * std::fabs(seed.height) &&
                             std::fabs(l->height) < 2.0 * std::fabs(seed.height)));
  };
  while (gone < settings.longest) {
    const Vec3 last = MiddleOf(path->looks.back()), guess = Add(last, Scale(heading, stride + gap));
    if (!PointsRound(guess, finder.radius(), pointsNear, &xyz))
      return false;
    std::optional<Look> l = finder.look(xyz, guess, heading, 0.5 * stride, asBreak);
    if (!same(l) && gap == 0.0 && !asBreak) {
      // A corner: it goes on in another direction from somewhere before the next stride.
      std::optional<std::pair<Look, double>> best;
      const double now = std::atan2(heading.y, heading.x);
      for (const double before : {0.0, 0.5, 1.0})
        for (const double side : {-1.0, 1.0}) {
          const Vec3 corner = Add(last, Scale(heading, before * stride));
          for (double turn = 30.0; turn <= 120.0; turn += 15.0) {
            const double angle = now + side * turn * kDegree;
            const Vec3 at = Add(corner, Scale(Heading(angle), 1.2 * stride));
            if (!PointsRound(at, finder.radius(), pointsNear, &xyz))
              return false;
            if (const auto t = Turned(finder, xyz, at, angle - 7.0 * kDegree, angle + 7.5 * kDegree, 3.5 * kDegree, 0.7 * stride, asBreak);
                t && same(t->first) && (!best || t->first.score > best->first.score))
              best = t;
          }
        }
      if (best) {
        l = best->first;
        heading = Heading(best->second);
        path->corners.push_back(path->looks.size() - 1);
      }
    }
    if (!same(l)) {
      gap += 0.5 * stride;
      if (gap > settings.longestGap)
        return true;
      continue;
    }
    const Vec3 at = MiddleOf(*l), chord = Sub(at, last);
    if (!(LevelLength(chord) > 0.2 * stride))
      return true;  // it does not get anywhere
    gone += LevelLength(chord);
    gap = 0.0;
    path->looks.push_back(*l);
    if (path->corners.empty() || path->corners.back() + 2 < path->looks.size()) {
      const Vec3 way = Level(chord);
      // On a curve the direction goes on turning as it did.
      heading = Level(Add(way, Scale(Sub(way, heading), 0.4)));
    }
    if (gone > 5.0 * stride && LevelLength(Sub(at, MiddleOf(seed))) < 0.75 * stride) {
      path->looks.pop_back();
      path->closed = true;
      return true;
    }
  }
  return true;
}

struct Line {
  Vec3 at, dir;
};
Line LineThrough(const std::vector<Vec3>& p, std::size_t from, std::size_t to) {
  Line line;
  const std::size_t n = to - from + 1;
  for (std::size_t i = from; i <= to; ++i)
    line.at = Add(line.at, Scale(Sub(p[i % p.size()], p[from % p.size()]), 1.0 / static_cast<double>(n)));
  line.at = Add(line.at, p[from % p.size()]);
  const Vec3 way = Sub(p[to % p.size()], p[from % p.size()]);
  if (n == 2) {
    line.dir = Normalize(way);
    return line;
  }
  SpreadSum sum;
  for (std::size_t i = from; i <= to; ++i)
    sum.add(Sub(p[i % p.size()], line.at));
  line.dir = sum.spread().axis[2];
  if (Dot(line.dir, way) < 0.0)
    line.dir = Scale(line.dir, -1.0);
  return line;
}
Vec3 OnLine(const Line& l, const Vec3& p) { return Add(l.at, Scale(l.dir, Dot(Sub(p, l.at), l.dir))); }

/// Where two lines pass each other seen from above, at the mean of their heights. None when they are nearly in line.
std::optional<Vec3> Meet(const Line& a, const Line& b) {
  const double cross = a.dir.x * b.dir.y - a.dir.y * b.dir.x;
  if (std::fabs(cross) < 0.05 * LevelLength(a.dir) * LevelLength(b.dir) || cross == 0.0)
    return std::nullopt;
  const Vec3 d = Sub(b.at, a.at);
  const double s = (d.x * b.dir.y - d.y * b.dir.x) / cross, t = (d.x * a.dir.y - d.y * a.dir.x) / cross;
  const Vec3 pa = Add(a.at, Scale(a.dir, s)), pb = Add(b.at, Scale(b.dir, t));
  return Vec3{pa.x, pa.y, 0.5 * (pa.z + pb.z)};
}

/// Puts a point where the straights before and after each sharp corner of \p line meet.
std::vector<Vec3> WithCorners(const std::vector<Vec3>& line, const std::vector<std::size_t>& corners, double most) {
  std::vector<Vec3> out;
  for (std::size_t i = 0; i < line.size(); ++i) {
    out.push_back(line[i]);
    if (std::find(corners.begin(), corners.end(), i) == corners.end() || i < 1 || i + 2 >= line.size())
      continue;
    const auto corner = Meet(LineThrough(line, i >= 3 ? i - 3 : 0, i), LineThrough(line, i + 1, std::min(line.size() - 1, i + 4)));
    if (corner && Length(Sub(*corner, line[i])) < most && Length(Sub(*corner, line[i + 1])) < most)
      out.push_back(*corner);
  }
  return out;
}

double DistanceToPiece(const Vec3& p, const Vec3& a, const Vec3& b) {
  const Vec3 d = Sub(b, a);
  const double size = Dot(d, d);
  const double t = size > 0.0 ? std::clamp(Dot(Sub(p, a), d) / size, 0.0, 1.0) : 0.0;
  return Length(Sub(p, Add(a, Scale(d, t))));
}

void KeepBetween(const std::vector<Vec3>& line, std::size_t from, std::size_t to, double within, std::vector<std::size_t>* kept) {
  // Without recursion: a line can have thousands of points.
  std::vector<std::pair<std::size_t, std::size_t>> todo{{from, to}};
  while (!todo.empty()) {
    const auto [a, b] = todo.back();
    todo.pop_back();
    double worst = within;
    std::size_t at = a;
    for (std::size_t i = a + 1; i < b; ++i)
      if (const double off = DistanceToPiece(line[i % line.size()], line[a % line.size()], line[b % line.size()]); off > worst)
        worst = off, at = i;
    if (at == a)
      continue;
    kept->push_back(at);
    todo.push_back({a, at});
    todo.push_back({at, b});
  }
}

/// Which points of \p line are kept. Of a closed one they start at its corner farthest from its first point, and the
/// first is again at the end, one turn on.
std::vector<std::size_t> Kept(const std::vector<Vec3>& line, bool closed, double within) {
  std::vector<std::size_t> kept;
  if (closed && line.size() > 2) {
    const auto farthest = [&](std::size_t from) {
      std::size_t to = from;
      for (std::size_t i = 0; i < line.size(); ++i)
        if (Length(Sub(line[i], line[from])) > Length(Sub(line[to], line[from])))
          to = i;
      return to;
    };
    std::size_t a = farthest(0), b = farthest(a);
    if (a > b)
      std::swap(a, b);
    kept = {a, b, a + line.size()};
    KeepBetween(line, a, b, within, &kept);
    KeepBetween(line, b, a + line.size(), within, &kept);
    // One that is smaller than that still goes round something: it keeps the places farthest out on both sides.
    if (kept.size() == 3)
      for (const auto& [from, to] : {std::pair{a, b}, std::pair{b, a + line.size()}}) {
        double most = 1e-6;
        std::size_t out = from;
        for (std::size_t i = from + 1; i < to; ++i)
          if (const double off = DistanceToPiece(line[i % line.size()], line[a], line[b]); off > most)
            most = off, out = i;
        if (out != from)
          kept.push_back(out);
      }
  } else {
    kept = {0, line.size() - 1};
    KeepBetween(line, 0, line.size() - 1, within, &kept);
  }
  std::sort(kept.begin(), kept.end());
  return kept;
}

}  // namespace

std::vector<Vec3> SimplifyLine(const std::vector<Vec3>& line, bool closed, double within) {
  if (line.size() < 3)
    return line;
  std::vector<std::size_t> kept = Kept(line, closed, within);
  if (closed)
    kept.pop_back();
  std::vector<Vec3> out;
  for (const std::size_t i : kept)
    out.push_back(line[i % line.size()]);
  return out;
}

std::vector<Vec3> StraightenLine(const std::vector<Vec3>& line, bool closed, double within) {
  if (line.size() < 3)
    return line;
  const std::vector<std::size_t> kept = Kept(line, closed, within);
  std::vector<Line> straights;
  for (std::size_t i = 0; i + 1 < kept.size(); ++i) {
    // The points at its ends can be round the corner already.
    const bool trim = kept[i + 1] - kept[i] >= 4;
    straights.push_back(LineThrough(line, kept[i] + trim, kept[i + 1] - trim));
  }
  const std::size_t corners = closed ? straights.size() : kept.size();
  const auto cornerAt = [&](std::size_t i) {
    const Vec3& was = line[kept[i] % line.size()];
    if (!closed && (i == 0 || i == straights.size()))
      return OnLine(i == 0 ? straights.front() : straights.back(), was);
    const Line &a = straights[(i + straights.size() - 1) % straights.size()], &b = straights[i];
    if (const auto at = Meet(a, b); at && Length(Sub(*at, was)) <= 4.0 * within)
      return *at;
    return Scale(Add(OnLine(a, was), OnLine(b, was)), 0.5);
  };
  std::vector<Vec3> out;
  for (std::size_t i = 0; i < corners; ++i)
    out.push_back(cornerAt(i));
  // The best straight for most points can pass one of them farther off than \p within. It then goes from scanned point to
  // scanned point, which passes none that far off. That moves the straights beside it, so they are looked at again.
  std::vector<char> scanned(corners, 0);
  for (bool changed = true; changed;) {
    changed = false;
    for (std::size_t s = 0; s < straights.size(); ++s) {
      const std::size_t from = s, to = (s + 1) % corners;
      if (scanned[from] && scanned[to])
        continue;
      bool stays = true;
      for (std::size_t i = kept[s]; i <= kept[s + 1] && stays; ++i)
        stays = DistanceToPiece(line[i % line.size()], out[from], out[to]) <= within;
      if (stays)
        continue;
      for (const std::size_t corner : {from, to})
        out[corner] = line[kept[corner] % line.size()], scanned[corner] = 1;
      changed = true;
    }
  }
  return out;
}

double DistanceToLine(const std::vector<Vec3>& line, bool closed, const Vec3& p) {
  double best = std::numeric_limits<double>::infinity();
  for (std::size_t i = 0; i + (closed ? 0 : 1) < line.size(); ++i)
    best = std::min(best, DistanceToPiece(p, line[i], line[(i + 1) % line.size()]));
  return best;
}

ScannedEdge FindEdge(const Vec3& at, const EdgeSettings& settings, const PointsNear& pointsNear) {
  ScannedEdge edge;
  for (const bool asBreak : {false, true})
    for (const double scale : {1.0, 2.0, 4.0}) {
      const Finder finder(settings, scale);
      std::vector<double> xyz;
      if (!PointsRound(at, finder.radius(), pointsNear, &xyz))
        return edge;
      const double aside = 0.5 * scale;
      auto found = Turned(finder, xyz, at, 0.0, kPi, 5.0 * kDegree, aside, asBreak);
      if (!found)
        continue;
      found = Turned(finder, xyz, at, found->second - 4.0 * kDegree, found->second + 4.5 * kDegree, kDegree, aside, asBreak);
      if (!found)
        continue;
      const Look seed = found->first;
      const Vec3 heading = Heading(found->second);
      Path on, back;
      if (!Follow(finder, seed, heading, settings, pointsNear, &on))
        return edge;
      if (!on.closed) {
        Look other = seed;  // seen the other way its higher side is on the other hand
        other.height = -seed.height;
        if (!Follow(finder, other, Scale(heading, -1.0), settings, pointsNear, &back))
          return edge;
      }
      // One look is anything.
      if (on.looks.size() + back.looks.size() < 5)
        continue;
      std::vector<Look> all;
      std::vector<std::size_t> corners;
      for (std::size_t i = back.looks.size(); i > 1; --i)
        all.push_back(back.looks[i - 1]);
      // After a point going back is before it going on.
      for (const std::size_t c : back.corners)
        if (c + 2 <= back.looks.size())
          corners.push_back(back.looks.size() - 2 - c);
      for (const std::size_t c : on.corners)
        corners.push_back(all.size() + c);
      all.insert(all.end(), on.looks.begin(), on.looks.end());
      std::vector<double> heights;
      for (const Look& l : all) {
        edge.top.push_back(l.top);
        edge.bottom.push_back(l.bottom);
        heights.push_back(l.top.z - l.bottom.z);
      }
      edge.closed = on.closed;
      edge.top = WithCorners(edge.top, corners, 2.5 * finder.stride());
      edge.bottom = WithCorners(edge.bottom, corners, 2.5 * finder.stride());
      edge.step = !asBreak;
      edge.height = Middle(heights);
      edge.lowest = *std::min_element(heights.begin(), heights.end());
      edge.highest = *std::max_element(heights.begin(), heights.end());
      edge.ok = true;
      return edge;
    }
  return edge;
}

}  // namespace pointcloud

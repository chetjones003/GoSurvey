#include "GoSurvey/PointCloud/FlatFace.hpp"

#include "GoSurvey/PointCloud/EdgeFinder.hpp"
#include "GoSurvey/PointCloud/PlaneFit.hpp"
#include "PointMath.hpp"

#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <limits>
#include <map>
#include <set>
#include <unordered_map>

namespace pointcloud {

using namespace detail;

namespace {

/// A place on a plane.
struct Flat {
  double u = 0.0, v = 0.0;
};
Flat operator-(const Flat& a, const Flat& b) { return {a.u - b.u, a.v - b.v}; }
double Dot(const Flat& a, const Flat& b) { return a.u * b.u + a.v * b.v; }
double Turn(const Flat& a, const Flat& b) { return a.u * b.v - a.v * b.u; }
double Size(const Flat& a) { return std::hypot(a.u, a.v); }

/// The plane near the click, and how fine the scan is there.
struct FaceSeed {
  PlaneFit plane;
  double within = 0.0;  ///< a point this near the plane is on it
  double spacing = 0.0;
  double reach = 0.0;
};

/// How far the points of a face bend away from \p plane towards its edges, the way they do so most.
double BulgeOf(const std::vector<double>& xyz, const PlaneFit& plane, double within) {
  const Frame f(plane.normal);
  std::vector<Vec3> on;
  double uu = 0.0, vv = 0.0;
  for (std::size_t i = 0; i < xyz.size() / 3; ++i) {
    const Vec3 d = Sub(PointAt(xyz, i), plane.at), p{ray3d::Dot(d, f.u), ray3d::Dot(d, f.v), ray3d::Dot(d, f.w)};
    if (std::fabs(p.z) > within)
      continue;
    on.push_back(p);
    uu += p.x * p.x, vv += p.y * p.y;
  }
  // Out to the edge of an evenly covered face.
  const double n = static_cast<double>(on.size()), eu = std::sqrt(3.0 * uu / n), ev = std::sqrt(3.0 * vv / n);
  if (on.size() < 12 || !(eu > 0.0) || !(ev > 0.0))
    return 0.0;
  double m[6][7] = {}, k[6];
  for (const Vec3& p : on) {
    const double u = p.x / eu, v = p.y / ev, term[7] = {1.0, u, v, u * u, u * v, v * v, p.z};
    for (int i = 0; i < 6; ++i)
      for (int j = 0; j < 7; ++j)
        m[i][j] += term[i] * term[j];
  }
  if (!Solve(m, k))
    return 0.0;
  return 0.5 * std::fabs(k[3] + k[5]) + std::hypot(0.5 * (k[3] - k[5]), 0.5 * k[4]);
}

std::optional<FaceSeed> FindFaceSeed(const Vec3& at, const PointsNear& pointsNear) {
  for (double reach = 0.12; reach < 5.0; reach *= 1.5) {
    std::vector<double> xyz;
    if (!pointsNear(at, reach, &xyz))
      return std::nullopt;
    const std::size_t n = xyz.size() / 3;
    if (n < 60)
      continue;
    const PlaneFit rough = FindPlane(xyz, at, 0.12 * reach);
    if (!rough.ok)
      continue;
    const double within = std::clamp(4.0 * rough.noise, 0.012, 0.06);
    const PlaneFit plane = RefinePlane(xyz, rough.at, rough.normal, within);
    if (!plane.ok || static_cast<std::size_t>(plane.points) * 5 < n * 2 ||
        std::fabs(ray3d::Dot(Sub(at, plane.at), plane.normal)) > within)
      continue;
    // Too rough when its points are spread over all of the thickness allowed.
    if ((plane.noise > 0.45 * within && plane.noise > 0.012) || BulgeOf(xyz, plane, within) > 0.004 + 0.5 * plane.noise)
      continue;
    return FaceSeed{plane, std::clamp(4.0 * plane.noise, 0.012, 0.06), reach * std::sqrt(kPi / plane.points), reach};
  }
  return std::nullopt;
}

using Cell = std::pair<int, int>;
struct CellHash {
  std::size_t operator()(const Cell& c) const {
    return std::hash<std::uint64_t>{}((static_cast<std::uint64_t>(static_cast<std::uint32_t>(c.first)) << 32) |
                                      static_cast<std::uint32_t>(c.second));
  }
};
constexpr std::pair<int, int> kBeside[4] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}};

/// The cells of a plane that have scan points on it.
class Patch {
 public:
  Patch(const FaceSeed& seed, double cell)
      : plane_(seed.plane), axes_(seed.plane.normal), within_(seed.within), cell_(cell) {}

  /// Looks further and further from the middle, as far as the plane goes on, but not beyond \p farthest. False when stopped.
  bool grow(double farthest, const PointsNear& pointsNear) {
    constexpr std::size_t kMostTiles = 20'000;
    std::deque<Cell> todo{{0, 0}};
    std::set<Cell> seen{{0, 0}};
    std::vector<double> xyz;
    while (!todo.empty()) {
      const Cell tile = todo.front();
      todo.pop_front();
      const Flat middle{(tile.first + 0.5) * kTile * cell_, (tile.second + 0.5) * kTile * cell_};
      xyz.clear();
      if (!pointsNear(at(middle), 0.7072 * kTile * cell_ + within_, &xyz))
        return false;
      std::set<Cell> here;
      for (std::size_t i = 0; i < xyz.size() / 3; ++i) {
        const Vec3 p = PointAt(xyz, i), d = Sub(p, plane_.at);
        if (std::fabs(ray3d::Dot(d, axes_.w)) > within_)
          continue;
        const Flat f = flat(p);
        const Cell c = cellOf(f);
        if (tileOf(c) != tile)
          continue;
        here.insert(c);
        points_[c].push_back(f);
        Append(&xyz_, p);
      }
      std::array<bool, 4> goesOn{};
      for (const Cell& c : here) {
        const int x = c.first - tile.first * kTile, y = c.second - tile.second * kTile;
        goesOn[0] |= x >= kTile - 2, goesOn[1] |= y >= kTile - 2, goesOn[2] |= x <= 1, goesOn[3] |= y <= 1;
      }
      if (tile == Cell{0, 0})
        goesOn = {true, true, true, true};  // the middle is at its corner
      for (std::size_t side = 0; side < 4; ++side) {
        const Cell next{tile.first + kBeside[side].first, tile.second + kBeside[side].second};
        if (!goesOn[side] || seen.count(next))
          continue;
        if (std::hypot(next.first, next.second) * kTile * cell_ > farthest || seen.size() >= kMostTiles) {
          reachedLimit_ = true;
          continue;
        }
        seen.insert(next);
        todo.push_back(next);
      }
    }
    return true;
  }
  /// It went on past the farthest.
  [[nodiscard]] bool reachedLimit() const { return reachedLimit_; }
  [[nodiscard]] const std::vector<double>& xyz() const { return xyz_; }
  [[nodiscard]] double cell() const { return cell_; }
  [[nodiscard]] const PlaneFit& plane() const { return plane_; }
  [[nodiscard]] Vec3 at(const Flat& f) const { return Add(plane_.at, Add(Scale(axes_.u, f.u), Scale(axes_.v, f.v))); }
  [[nodiscard]] Flat flat(const Vec3& p) const {
    const Vec3 d = Sub(p, plane_.at);
    return {ray3d::Dot(d, axes_.u), ray3d::Dot(d, axes_.v)};
  }
  [[nodiscard]] const std::vector<Flat>* in(const Cell& c) const {
    const auto it = points_.find(c);
    return it == points_.end() ? nullptr : &it->second;
  }
  [[nodiscard]] Cell cellOf(const Flat& f) const {
    return {static_cast<int>(std::floor(f.u / cell_)), static_cast<int>(std::floor(f.v / cell_))};
  }

  /// The cells of the piece of the face that has \p from on it. Gaps of a cell or two are closed, and what is only a cell
  /// wide, such as where another face crosses the plane, is left out.
  [[nodiscard]] std::set<Cell> piece(const Flat& from) const {
    std::set<Cell> on;
    for (const auto& [c, points] : points_)
      on.insert(c);
    on = Eroded(Grown(on));
    std::set<Cell> wide;
    for (const Cell& c : Grown(Eroded(on)))
      if (on.count(c))
        wide.insert(c);
    // From the nearest cell: the click can be on the very edge.
    const Cell start = cellOf(from);
    const Cell* nearest = nullptr;
    double best = 4.5;
    for (const Cell& c : wide)
      if (const double off = std::hypot(c.first - start.first, c.second - start.second); off < best)
        best = off, nearest = &c;
    if (!nearest)
      return {};
    std::set<Cell> out{*nearest};
    std::deque<Cell> todo{*nearest};
    while (!todo.empty()) {
      const Cell c = todo.front();
      todo.pop_front();
      for (const auto& [x, y] : kBeside)
        if (const Cell next{c.first + x, c.second + y}; wide.count(next) && out.insert(next).second)
          todo.push_back(next);
    }
    return out;
  }

 private:
  static constexpr int kTile = 16;

  [[nodiscard]] static Cell tileOf(const Cell& c) {
    const auto down = [](int a) { return a >= 0 ? a / kTile : -((kTile - 1 - a) / kTile); };
    return {down(c.first), down(c.second)};
  }
  [[nodiscard]] static std::set<Cell> Grown(const std::set<Cell>& on) {
    std::set<Cell> out;
    for (const Cell& c : on)
      for (int x = -1; x <= 1; ++x)
        for (int y = -1; y <= 1; ++y)
          out.insert({c.first + x, c.second + y});
    return out;
  }
  [[nodiscard]] static std::set<Cell> Eroded(const std::set<Cell>& on) {
    std::set<Cell> out;
    for (const Cell& c : on) {
      bool all = true;
      for (int x = -1; x <= 1 && all; ++x)
        for (int y = -1; y <= 1 && all; ++y)
          all = on.count({c.first + x, c.second + y}) > 0;
      if (all)
        out.insert(c);
    }
    return out;
  }

  PlaneFit plane_;
  Frame axes_;
  double within_, cell_;
  bool reachedLimit_ = false;
  std::unordered_map<Cell, std::vector<Flat>, CellHash> points_;
  std::vector<double> xyz_;
};

double AreaOf(const std::vector<Flat>& loop) {
  double twice = 0.0;
  for (std::size_t i = 0; i < loop.size(); ++i)
    twice += Turn(loop[i], loop[(i + 1) % loop.size()]);
  return 0.5 * twice;
}

/// The borders of \p cells, in cells: the outside counter-clockwise, the holes clockwise.
std::vector<std::vector<Flat>> Borders(const std::set<Cell>& cells) {
  std::multimap<Cell, Cell> next;  // corner to corner, with the face on the left
  for (const auto& [x, y] : cells) {
    if (!cells.count({x, y - 1}))
      next.insert({{x, y}, {x + 1, y}});
    if (!cells.count({x + 1, y}))
      next.insert({{x + 1, y}, {x + 1, y + 1}});
    if (!cells.count({x, y + 1}))
      next.insert({{x + 1, y + 1}, {x, y + 1}});
    if (!cells.count({x - 1, y}))
      next.insert({{x, y + 1}, {x, y}});
  }
  std::vector<std::vector<Flat>> loops;
  while (!next.empty()) {
    std::vector<Flat> loop;
    const Cell start = next.begin()->first;
    Cell at = start, before = start;
    do {
      loop.push_back({static_cast<double>(at.first), static_cast<double>(at.second)});
      const auto [first, last] = next.equal_range(at);
      // Where two cells touch at a corner only, turning left stays on the same one.
      const auto left = [&](const Cell& to) {
        return (at.first - before.first) * (to.second - at.second) - (at.second - before.second) * (to.first - at.first);
      };
      auto pick = first;
      for (auto it = first; it != last; ++it)
        if (left(it->second) > left(pick->second))
          pick = it;
      before = at;
      at = pick->second;
      next.erase(pick);
    } while (at != start && next.count(at) > 0);
    loops.push_back(std::move(loop));
  }
  return loops;
}

/// \p cells without the inlets and the spurs that are at most twice \p n wide: the shadows of what stands before a face.
std::set<Cell> Smoothed(const std::set<Cell>& cells, int n) {
  if (n < 1 || cells.empty())
    return cells;
  Cell low = *cells.begin(), high = low;
  for (const auto& [x, y] : cells)
    low = {std::min(low.first, x), std::min(low.second, y)}, high = {std::max(high.first, x), std::max(high.second, y)};
  const int margin = 2 * n + 1, w = high.first - low.first + 1 + 2 * margin, h = high.second - low.second + 1 + 2 * margin;
  std::vector<unsigned char> on(static_cast<std::size_t>(w) * h, 0), next(on.size());
  const auto place = [&](int x, int y) { return static_cast<std::size_t>(y) * w + x; };
  for (const auto& [x, y] : cells)
    on[place(x - low.first + margin, y - low.second + margin)] = 1;
  // Each cell takes on \p value when one within n along the line, which goes \p stride a step, has it.
  const auto spread = [&](unsigned char value, int lines, int length, std::size_t line, std::size_t stride) {
    for (int i = 0; i < lines; ++i) {
      const std::size_t first = static_cast<std::size_t>(i) * line;
      int last = -length;  // where the value was seen last
      const auto look = [&](int k) {
        if (k < length && on[first + static_cast<std::size_t>(k) * stride] == value)
          last = k;
      };
      for (int k = 0; k < n; ++k)
        look(k);
      for (int k = 0; k < length; ++k) {
        look(k + n);
        next[first + static_cast<std::size_t>(k) * stride] = k - last <= n ? value : static_cast<unsigned char>(1 - value);
      }
    }
    on.swap(next);
  };
  for (const bool grow : {true, false, false, true}) {
    const unsigned char value = grow ? 1 : 0;
    spread(value, h, w, static_cast<std::size_t>(w), 1);
    spread(value, w, h, 1, static_cast<std::size_t>(w));
  }
  std::set<Cell> out;
  for (int x = 0; x < w; ++x)
    for (int y = 0; y < h; ++y)
      if (on[place(x, y)])
        out.insert(out.end(), {x + low.first - margin, y + low.second - margin});
  return out;
}

std::vector<Flat> Simplified(const std::vector<Flat>& loop, double within) {
  std::vector<Vec3> line;
  for (const Flat& f : loop)
    line.push_back({f.u, f.v, 0.0});
  std::vector<Flat> out;
  for (const Vec3& p : SimplifyLine(line, true, within))
    out.push_back({p.x, p.y});
  return out;
}

/// A side of an outline: through a place, along a direction, with the face on its left.
struct Side {
  Flat at, dir;
  double length = 0.0;
};

/// The corners where each side meets the one before it. One that would land farther than \p most from where it was, or
/// between two sides that are nearly in line, stays there.
std::vector<Flat> CornersOf(const std::vector<Side>& sides, const std::vector<Flat>& were, double most) {
  std::vector<Flat> out;
  for (std::size_t i = 0; i < sides.size(); ++i) {
    const Side &a = sides[(i + sides.size() - 1) % sides.size()], &b = sides[i];
    const Flat was = were[i];
    const double sine = Turn(a.dir, b.dir);
    if (std::fabs(sine) > 0.15) {
      const double t = Turn(b.at - a.at, b.dir) / sine;
      const Flat meet{a.at.u + t * a.dir.u, a.at.v + t * a.dir.v};
      if (Size(meet - was) <= most) {
        out.push_back(meet);
        continue;
      }
    }
    const auto onto = [&](const Side& s) {
      const double t = Dot(was - s.at, s.dir);
      return Flat{s.at.u + t * s.dir.u, s.at.v + t * s.dir.v};
    };
    const Flat pa = onto(a), pb = onto(b);
    if (Size(pa - pb) < 0.25 * most) {
      out.push_back({0.5 * (pa.u + pb.u), 0.5 * (pa.v + pb.v)});
    } else {  // a jog
      out.push_back(pa);
      out.push_back(pb);
    }
  }
  return out;
}

/// The straight o = at + slope t nearest \p o, without the ones far off it.
bool FitStraight(const std::vector<double>& t, const std::vector<double>& o, double finest, double* at, double* slope) {
  *at = Middle(o), *slope = 0.0;
  double slack = std::numeric_limits<double>::infinity();
  for (int pass = 0; pass < 3; ++pass) {
    double n = 0.0, st = 0.0, so = 0.0, stt = 0.0, sto = 0.0;
    std::vector<double> off;
    for (std::size_t i = 0; i < t.size(); ++i) {
      off.push_back(std::fabs(o[i] - *at - *slope * t[i]));
      if (off.back() > slack)
        continue;
      n += 1.0, st += t[i], so += o[i], stt += t[i] * t[i], sto += t[i] * o[i];
    }
    slack = std::max(finest, 2.5 * Middle(off));
    const double det = n * stt - st * st;
    if (n < 4.0 || !(det > 0.0))
      return false;
    *slope = (n * sto - st * so) / det;
    *at = (so - *slope * st) / n;
  }
  return true;
}

/// The side from \p a to \p b, moved to the outermost scan points along it instead of the borders of cells. It can be
/// \p within cells off.
Side FitSide(const Patch& patch, const Flat& a, const Flat& b, double within) {
  const double cell = patch.cell();
  Side side{a, b - a, Size(b - a)};
  side.dir = {side.dir.u / side.length, side.dir.v / side.length};
  if (side.length < 5.0 * cell)
    return side;
  const Flat out{side.dir.v, -side.dir.u};
  const std::size_t bins = static_cast<std::size_t>(side.length / (1.5 * cell)) + 1;
  const double bin = side.length / static_cast<double>(bins);
  std::vector<double> outermost(bins, -std::numeric_limits<double>::infinity());
  std::set<Cell> looked;
  for (double t = 0.0; t <= side.length; t += 0.7 * cell)
    for (double w = -within - 0.8; w <= within + 0.8; w += 0.7) {
      const Cell c = patch.cellOf({a.u + t * side.dir.u + w * cell * out.u, a.v + t * side.dir.v + w * cell * out.v});
      const std::vector<Flat>* points = patch.in(c);
      if (!points || !looked.insert(c).second)
        continue;
      for (const Flat& p : *points) {
        const double along = Dot(p - a, side.dir), away = Dot(p - a, out);
        // The ends belong to the corners.
        if (along < cell || along > side.length - cell || std::fabs(away) > within * cell)
          continue;
        double& o = outermost[std::min(bins - 1, static_cast<std::size_t>(along / bin))];
        o = std::max(o, away);
      }
    }
  std::vector<double> t, o;
  for (std::size_t i = 0; i < bins; ++i)
    if (std::isfinite(outermost[i])) {
      t.push_back((static_cast<double>(i) + 0.5) * bin);
      o.push_back(outermost[i]);
    }
  double at = 0.0, slope = 0.0;
  if (t.size() < 4 || !FitStraight(t, o, 0.1 * cell, &at, &slope) || std::fabs(slope) * side.length > 1.5 * within * cell)
    return side;
  const Flat dir{side.dir.u + slope * out.u, side.dir.v + slope * out.v};
  const double size = Size(dir);
  return {{a.u + at * out.u, a.v + at * out.v}, {dir.u / size, dir.v / size}, side.length};
}

struct Stretch {
  double low = 0.0, high = 0.0;
};

/// The stretches of the line through \p on along \p dir, which is in the plane of \p face, where the face is: where the line
/// crosses it, and where its outline runs no farther than \p reach from the line. In order, and apart from each other.
std::vector<Stretch> AlongLine(const FlatFace& face, const Vec3& on, const Vec3& dir, double reach) {
  const Vec3 side = Cross(face.normal, dir);
  std::vector<Stretch> all;
  std::vector<double> crossings;
  for (std::size_t i = 0; i < face.outline.size(); ++i) {
    const Vec3 p = Sub(face.outline[i], on), q = Sub(face.outline[(i + 1) % face.outline.size()], on);
    const double tp = ray3d::Dot(p, dir), tq = ray3d::Dot(q, dir), op = ray3d::Dot(p, side), oq = ray3d::Dot(q, side);
    const auto at = [&](double off) { return tp + (tq - tp) * std::clamp((off - op) / (oq - op), 0.0, 1.0); };
    if ((op >= 0.0) != (oq >= 0.0))
      crossings.push_back(at(0.0));
    if (std::min(op, oq) > reach || std::max(op, oq) < -reach)
      continue;
    // The part of this side that is near the line.
    const double t1 = std::fabs(op) <= reach ? tp : at(std::copysign(reach, op)), t2 = std::fabs(oq) <= reach ? tq : at(std::copysign(reach, oq));
    all.push_back({std::min(t1, t2), std::max(t1, t2)});
  }
  std::sort(crossings.begin(), crossings.end());
  for (std::size_t i = 0; i + 1 < crossings.size(); i += 2)
    all.push_back({crossings[i], crossings[i + 1]});
  std::sort(all.begin(), all.end(), [](const Stretch& a, const Stretch& b) { return a.low < b.low; });
  std::vector<Stretch> out;
  for (const Stretch& s : all)
    if (!out.empty() && s.low <= out.back().high + 1e-6)
      out.back().high = std::max(out.back().high, s.high);
    else
      out.push_back(s);
  return out;
}

}  // namespace

FlatFace FindFlatFace(const Vec3& at, const FaceSettings& settings, const PointsNear& pointsNear) {
  FlatFace face;
  std::optional<FaceSeed> seed = FindFaceSeed(at, pointsNear);
  if (!seed)
    return face;
  // It is grown from the click, so that is the middle of its cells.
  const auto throughClick = [&](PlaneFit plane) {
    plane.at = Sub(at, Scale(plane.normal, ray3d::Dot(Sub(at, plane.at), plane.normal)));
    return plane;
  };
  seed->plane = throughClick(seed->plane);
  // Far from the click a small error in the plane is a large one, so it is fitted again each time more of it is known.
  std::optional<Patch> patch;
  double farthest = std::min(6.0 * seed->reach, settings.farthest);
  for (int pass = 0; pass < 12; ++pass) {
    const double cell = std::clamp(std::max(2.5 * seed->spacing, farthest / 1500.0), 0.02, 1.0);
    patch.emplace(*seed, cell);
    if (!patch->grow(farthest, pointsNear))
      return face;
    const PlaneFit better = RefinePlane(Thinned(patch->xyz(), 200'000), seed->plane.at, seed->plane.normal, seed->within);
    if (!better.ok)
      return face;
    const bool moved = Length(Sub(better.normal, seed->plane.normal)) * farthest > 0.2 * seed->within;
    const bool whole = !patch->reachedLimit() || farthest >= settings.farthest;
    if (whole && !moved)
      break;
    seed->plane = throughClick(better);
    if (!whole)
      farthest = std::min(3.0 * farthest, settings.farthest);
  }
  // The side of a tank is flat near the click only.
  if (BulgeOf(Thinned(patch->xyz(), 200'000), patch->plane(), seed->within) > 0.7 * seed->within)
    return face;
  const std::set<Cell> cells = patch->piece(patch->flat(at));
  if (cells.size() < 9)
    return face;
  // A clean outline is kept as fine as the scan. One that comes out ragged, as pavement and decks do between all that
  // stands on them, is taken more and more coarsely.
  constexpr std::size_t kFewSides = 40;
  const double coarsest = 0.02 * std::sqrt(static_cast<double>(cells.size()));
  std::vector<Flat> loop;
  double detail = 1.3;
  for (;; detail = std::min(1.5 * detail, coarsest)) {
    const std::vector<std::vector<Flat>> borders = Borders(Smoothed(cells, static_cast<int>(detail) - 1));
    if (borders.empty())
      return face;
    const auto outside = std::max_element(borders.begin(), borders.end(), [](const auto& a, const auto& b) { return AreaOf(a) < AreaOf(b); });
    loop = Simplified(*outside, detail);
    face.holes = 0;
    for (const auto& border : borders)
      face.holes += AreaOf(border) < -4.0 * detail * detail;
    if (loop.size() <= kFewSides || detail >= coarsest)
      break;
  }
  if (loop.size() < 3)
    return face;
  const double cell = patch->cell();
  for (Flat& f : loop)
    f = {f.u * cell, f.v * cell};
  std::vector<Side> sides;
  for (std::size_t i = 0; i < loop.size(); ++i)
    sides.push_back(FitSide(*patch, loop[i], loop[(i + 1) % loop.size()], std::max(2.0, detail)));
  for (const Flat& f : CornersOf(sides, loop, std::max(4.0, 2.0 * detail) * cell))
    face.outline.push_back(patch->at(f));
  std::vector<double> on;
  for (std::size_t i = 0; i < patch->xyz().size() / 3; ++i)
    if (const Vec3 p = PointAt(patch->xyz(), i); cells.count(patch->cellOf(patch->flat(p))) > 0)
      Append(&on, p);
  face.points = Thinned(on, 50'000);
  face.at = patch->plane().at;
  face.normal = patch->plane().normal;
  face.spacing = seed->spacing;
  face.cutOff = patch->reachedLimit();
  face.ok = true;
  return face;
}

std::optional<FlatFace> SquareFace(const FlatFace& face, double toleranceDegrees) {
  constexpr double kDegree = kPi / 180.0;
  const double tolerance = toleranceDegrees * kDegree;
  FlatFace out = face;
  // The nearest of level, 45 degrees and plumb.
  const double tilt = std::acos(std::clamp(std::fabs(face.normal.z), 0.0, 1.0));
  const double steps = std::round(tilt / (45.0 * kDegree));
  if (std::fabs(tilt - steps * 45.0 * kDegree) <= tolerance) {
    const double up = face.normal.z < 0.0 ? -1.0 : 1.0;
    const Vec3 across = Normalize({face.normal.x, face.normal.y, 0.0});
    const Vec3 upright{0.0, 0.0, up};
    out.normal = steps == 0.0 ? upright : steps == 2.0 ? across : Normalize(Add(across, upright));
  }
  // About the middle of its outline, wherever it was clicked.
  Vec3 middle;
  double weight = 0.0;
  for (std::size_t i = 0; i < face.outline.size(); ++i) {
    const Vec3 &a = face.outline[i], &b = face.outline[(i + 1) % face.outline.size()];
    const double length = Length(Sub(b, a));
    middle = Add(middle, Scale(Sub(Scale(Add(a, b), 0.5), face.at), length));
    weight += length;
  }
  if (!(weight > 0.0))
    return std::nullopt;
  out.at = Add(face.at, Scale(middle, 1.0 / weight));
  const Frame axes(out.normal);  // u is level, unless the face is
  std::vector<Flat> loop;
  for (const Vec3& p : face.outline) {
    const Vec3 d = Sub(p, out.at);
    loop.push_back({ray3d::Dot(d, axes.u), ray3d::Dot(d, axes.v)});
  }
  std::vector<Side> sides;
  double around = 0.0;
  for (std::size_t i = 0; i < loop.size(); ++i) {
    const Flat a = loop[i], b = loop[(i + 1) % loop.size()], d = b - a;
    const double length = Size(d);
    if (!(length > 0.0))
      return std::nullopt;
    sides.push_back({{0.5 * (a.u + b.u), 0.5 * (a.v + b.v)}, {d.u / length, d.v / length}, length});
    around += length;
  }
  // The longest side gives the direction the others go by. On a face that is not level it is made level or square to
  // that itself when it nearly is.
  const Side& longest = *std::max_element(sides.begin(), sides.end(), [](const Side& a, const Side& b) { return a.length < b.length; });
  double reference = std::atan2(longest.dir.v, longest.dir.u);
  if (const double off = reference - std::round(reference / (0.5 * kPi)) * 0.5 * kPi;
      std::fabs(out.normal.z) < 0.999 && std::fabs(off) <= tolerance)
    reference -= off;
  for (Side& s : sides) {
    const double angle = std::atan2(s.dir.v, s.dir.u), step = 0.25 * kPi;
    const double square = reference + std::round((angle - reference) / step) * step;
    if (std::fabs(angle - square) <= tolerance)
      s.dir = {std::cos(square), std::sin(square)};
  }
  out.outline.clear();
  for (const Flat& f : CornersOf(sides, loop, 0.1 * around))
    out.outline.push_back(Add(out.at, Add(Scale(axes.u, f.u), Scale(axes.v, f.v))));
  if (!(std::fabs(AreaOf(out) - AreaOf(face)) < 0.2 * AreaOf(face)))
    return std::nullopt;
  return out;
}

std::vector<std::pair<Vec3, Vec3>> WhereFacesMeet(const FlatFace& a, const FlatFace& b, double reach) {
  const Vec3 across = Cross(a.normal, b.normal);
  const double sine2 = ray3d::Dot(across, across);
  if (sine2 < 0.03)
    return {};  // under 10 degrees nothing says where the line is
  // The place on both planes nearest the middle of the two.
  const Vec3 mid = Scale(Add(a.at, b.at), 0.5);
  const double da = ray3d::Dot(Sub(a.at, mid), a.normal), db = ray3d::Dot(Sub(b.at, mid), b.normal);
  const Vec3 on = Add(mid, Scale(Add(Scale(Cross(b.normal, across), da), Scale(Cross(across, a.normal), db)), 1.0 / sine2));
  const Vec3 dir = Normalize(across);
  const std::vector<Stretch> sa = AlongLine(a, on, dir, reach), sb = AlongLine(b, on, dir, reach);
  std::vector<std::pair<Vec3, Vec3>> out;
  for (std::size_t i = 0, k = 0; i < sa.size() && k < sb.size();) {
    const double low = std::max(sa[i].low, sb[k].low), high = std::min(sa[i].high, sb[k].high);
    if (high - low > 0.5 * reach)
      out.push_back({Add(on, Scale(dir, low)), Add(on, Scale(dir, high))});
    ++(sa[i].high < sb[k].high ? i : k);
  }
  return out;
}

double AreaOf(const FlatFace& face) {
  Vec3 twice;
  for (std::size_t i = 0; i < face.outline.size(); ++i)
    twice = Add(twice, Cross(Sub(face.outline[i], face.at), Sub(face.outline[(i + 1) % face.outline.size()], face.at)));
  return 0.5 * Length(twice);
}

}  // namespace pointcloud

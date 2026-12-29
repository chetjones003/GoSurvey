#include "GoSurvey/PointCloud/ScanFit.hpp"

#include "GoSurvey/PointCloud/PlaneFit.hpp"
#include "Jacobi.hpp"
#include "PointMath.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace pointcloud {

using namespace detail;

namespace {

using Quaternion = std::array<double, 4>;

Quaternion Unit(const Quaternion& q) {
  const double size = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
  if (!(size > 0.0))
    return {1.0, 0.0, 0.0, 0.0};
  const double by = (q[0] < 0.0 ? -1.0 : 1.0) / size;
  return {q[0] * by, q[1] * by, q[2] * by, q[3] * by};
}

/// The turn \p a and then \p b.
Quaternion Then(const Quaternion& a, const Quaternion& b) {
  return Unit({b[0] * a[0] - b[1] * a[1] - b[2] * a[2] - b[3] * a[3], b[0] * a[1] + b[1] * a[0] + b[2] * a[3] - b[3] * a[2],
               b[0] * a[2] - b[1] * a[3] + b[2] * a[0] + b[3] * a[1], b[0] * a[3] + b[1] * a[2] - b[2] * a[1] + b[3] * a[0]});
}

/// The turn about \p v by its length.
Quaternion TurnBy(const Vec3& v) {
  const double angle = Length(v);
  if (!(angle > 0.0))
    return {1.0, 0.0, 0.0, 0.0};
  const Vec3 a = Scale(v, std::sin(0.5 * angle) / angle);
  return {std::cos(0.5 * angle), a.x, a.y, a.z};
}

/// The eigenvector of the largest eigenvalue of the symmetric \p m.
Quaternion Largest(std::array<std::array<double, 4>, 4> m) {
  double size = 0.0;
  for (const auto& row : m)
    for (const double v : row)
      size = std::max(size, std::fabs(v));
  if (!(size > 0.0))
    return {1.0, 0.0, 0.0, 0.0};
  for (auto& row : m)
    for (double& v : row)
      v /= size;
  std::array<std::array<double, 4>, 4> vectors{};
  JacobiEigenSymmetric(m, vectors);
  std::size_t best = 0;
  for (std::size_t i = 1; i < 4; ++i)
    if (m[i][i] > m[best][best])
      best = i;
  return Unit({vectors[0][best], vectors[1][best], vectors[2][best], vectors[3][best]});
}

/// Horn's closed form: the turn that brings the \p from nearest the \p to, both about their middles.
Quaternion TurnOf(const std::vector<Vec3>& from, const std::vector<Vec3>& to) {
  double s[3][3] = {};
  for (std::size_t i = 0; i < from.size(); ++i) {
    const double a[3] = {from[i].x, from[i].y, from[i].z}, b[3] = {to[i].x, to[i].y, to[i].z};
    for (int r = 0; r < 3; ++r)
      for (int c = 0; c < 3; ++c)
        s[r][c] += a[r] * b[c];
  }
  return Largest({{{s[0][0] + s[1][1] + s[2][2], s[1][2] - s[2][1], s[2][0] - s[0][2], s[0][1] - s[1][0]},
                   {s[1][2] - s[2][1], s[0][0] - s[1][1] - s[2][2], s[0][1] + s[1][0], s[2][0] + s[0][2]},
                   {s[2][0] - s[0][2], s[0][1] + s[1][0], s[1][1] - s[0][0] - s[2][2], s[1][2] + s[2][1]},
                   {s[0][1] - s[1][0], s[2][0] + s[0][2], s[1][2] + s[2][1], s[2][2] - s[0][0] - s[1][1]}}});
}

/// They are far enough from one line, by the second and third axes of their spread, to say how to tip a scan.
bool OutOfLine(const std::vector<Vec3>& about) {
  SpreadSum sum;
  for (const Vec3& p : about)
    sum.add(p);
  const Spread s = sum.spread();
  constexpr double kOutOfLine = 0.02;  // of their length
  return s.along[2] > 0.0 && s.along[1] > kOutOfLine * kOutOfLine * s.along[2];
}

}  // namespace

Vec3 RigidMove::turned(const Vec3& v) const {
  const Vec3 q{turn[1], turn[2], turn[3]}, t = Scale(Cross(q, v), 2.0);
  return Add(Add(v, Scale(t, turn[0])), Cross(q, t));
}
Vec3 RigidMove::moved(const Vec3& p) const { return Add(Add(pivot, turned(Sub(p, pivot))), shift); }
double RigidMove::angle() const { return 2.0 * std::atan2(std::sqrt(turn[1] * turn[1] + turn[2] * turn[2] + turn[3] * turn[3]), std::fabs(turn[0])); }
Vec3 RigidMove::axis() const {
  const Vec3 v = Scale({turn[1], turn[2], turn[3]}, turn[0] < 0.0 ? -1.0 : 1.0);
  return Length(v) > 0.0 ? Scale(v, 1.0 / Length(v)) : Vec3{0.0, 0.0, 1.0};
}
double RigidMove::tilt() const {
  const Vec3 up = turned({0.0, 0.0, 1.0});
  return std::atan2(std::hypot(up.x, up.y), up.z);
}
double RigidMove::planTurn() const { return 2.0 * std::atan2(turn[0] < 0.0 ? -turn[3] : turn[3], std::fabs(turn[0])); }

std::optional<PairsFit> FitPairs(const std::vector<FitPair>& pairs, bool level) {
  std::vector<Vec3> from, to;
  Vec3 middleFrom, middleTo;
  for (const FitPair& p : pairs)
    if (p.used) {
      from.push_back(p.from);
      to.push_back(p.to);
    }
  if (from.empty())
    return std::nullopt;
  // About the first one: drawing coordinates can be large.
  const Vec3 baseFrom = from.front(), baseTo = to.front();
  const double each = 1.0 / static_cast<double>(from.size());
  for (std::size_t i = 0; i < from.size(); ++i) {
    from[i] = Sub(from[i], baseFrom);
    to[i] = Sub(to[i], baseTo);
    middleFrom = Add(middleFrom, Scale(from[i], each));
    middleTo = Add(middleTo, Scale(to[i], each));
  }
  double sizeFrom = 0.0, sizeTo = 0.0, planFrom = 0.0, planTo = 0.0, along = 0.0, across = 0.0;
  for (std::size_t i = 0; i < from.size(); ++i) {
    const Vec3 a = from[i] = Sub(from[i], middleFrom), b = to[i] = Sub(to[i], middleTo);
    sizeFrom += Dot(a, a), sizeTo += Dot(b, b);
    planFrom += a.x * a.x + a.y * a.y, planTo += b.x * b.x + b.y * b.y;
    along += a.x * b.x + a.y * b.y, across += a.x * b.y - a.y * b.x;
  }
  PairsFit fit;
  fit.used = static_cast<int>(from.size());
  fit.move.pivot = Add(baseFrom, middleFrom);
  fit.move.shift = Sub(Add(baseTo, middleTo), fit.move.pivot);
  // Straight above one another, or on one spot, they do not say how to turn it.
  constexpr double kSpot = 1e-6;
  if (sizeFrom > kSpot && sizeTo > kSpot)
    fit.scale = std::sqrt(sizeTo / sizeFrom);
  if (!level && from.size() >= 3 && OutOfLine(from) && OutOfLine(to)) {
    fit.move.turn = TurnOf(from, to);
    fit.turned = fit.tilted = true;
  } else if (planFrom > std::max(kSpot, 1e-4 * sizeFrom) && planTo > std::max(kSpot, 1e-4 * sizeTo)) {
    fit.move.turn = TurnBy({0.0, 0.0, std::atan2(across, along)});
    fit.turned = true;
  }
  return fit;
}

SurfaceCells::SurfaceCells(double size, std::size_t most) : size_(size), most_(most) {}

void SurfaceCells::Sum::add(const Sum& other) {
  const double all = count + other.count;
  const Vec3 d = Sub(other.middle, middle);
  const double w = count * other.count / all;
  const std::array<double, 6> between{d.x * d.x, d.x * d.y, d.x * d.z, d.y * d.y, d.y * d.z, d.z * d.z};
  for (std::size_t i = 0; i < 6; ++i)
    spread[i] += other.spread[i] + w * between[i];
  middle = Add(middle, Scale(d, other.count / all));
  count = all;
}

namespace {

/// Cubes are numbered from -kMostCubes to kMostCubes each way.
constexpr std::int64_t kMostCubes = 1 << 20;

/// The number of the cube with \p d, from the start; nothing when it is too far away.
std::optional<std::uint64_t> CubeOf(const Vec3& d, double size) {
  std::uint64_t key = 0;
  for (const double v : {d.x, d.y, d.z}) {
    const double at = std::floor(v / size);
    if (!(std::fabs(at) < static_cast<double>(kMostCubes - 1)))
      return std::nullopt;
    key = (key << 21) | static_cast<std::uint64_t>(static_cast<std::int64_t>(at) + kMostCubes);
  }
  return key;
}

}  // namespace

void SurfaceCells::add(const Vec3& p) {
  if (!started_) {
    start_ = p;
    started_ = true;
  }
  const auto key = CubeOf(Sub(p, start_), size_);
  if (!key)
    return;
  Sum one;
  one.count = 1.0;
  one.middle = p;
  cells_[*key].add(one);
  while (cells_.size() > most_)
    coarsen();
}

void SurfaceCells::coarsen() {
  size_ *= 2.0;
  std::unordered_map<std::uint64_t, Sum> larger;
  larger.reserve(cells_.size() / 2);
  for (const auto& [key, sum] : cells_) {
    std::uint64_t half = 0;
    for (const int shift : {42, 21, 0}) {
      const auto at = static_cast<std::int64_t>((key >> shift) & 0x1fffff) - kMostCubes;
      half = (half << 21) | static_cast<std::uint64_t>((at >= 0 ? at / 2 : (at - 1) / 2) + kMostCubes);
    }
    larger[half].add(sum);
  }
  cells_ = std::move(larger);
}

std::vector<SurfaceCells::Flat> SurfaceCells::flat() const {
  constexpr double kFewest = 6.0;
  constexpr double kThin = 0.04;  // its thickness squared, of its lesser width squared
  std::vector<Flat> out;
  for (const auto& [key, sum] : cells_) {
    if (sum.count < kFewest)
      continue;
    const auto& s = sum.spread;
    const double size = std::max({s[0], s[3], s[5]});
    if (!(size > 0.0))
      continue;
    std::array<std::array<double, 3>, 3> m{{{s[0] / size, s[1] / size, s[2] / size}, {s[1] / size, s[3] / size, s[4] / size}, {s[2] / size, s[4] / size, s[5] / size}}}, axes{};
    JacobiEigenSymmetric(m, axes);
    std::array<std::size_t, 3> order{0, 1, 2};
    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return m[a][a] < m[b][b]; });
    const std::size_t least = order[0];
    // Wide both ways too: the side of a cube cuts slivers.
    if (m[least][least] > kThin * m[order[1]][order[1]] || m[order[1]][order[1]] < 0.05 * m[order[2]][order[2]])
      continue;
    out.push_back({sum.middle, Normalize({axes[0][least], axes[1][least], axes[2][least]})});
  }
  // The order of the map is not the same everywhere, and the result should be.
  std::sort(out.begin(), out.end(), [](const Flat& a, const Flat& b) {
    return a.at.x != b.at.x ? a.at.x < b.at.x : a.at.y != b.at.y ? a.at.y < b.at.y : a.at.z < b.at.z;
  });
  return out;
}

namespace {

/// Finds the piece of the fixed scan nearest a place.
class PieceFinder {
 public:
  /// \p most is how far off its face a place may be, whatever the \p size of the cubes.
  PieceFinder(std::vector<SurfaceCells::Flat> pieces, double size, double most) : pieces_(std::move(pieces)), size_(size), most_(most) {
    if (!pieces_.empty())
      start_ = pieces_.front().at;
    for (std::size_t i = 0; i < pieces_.size(); ++i)
      if (const auto key = CubeOf(Sub(pieces_[i].at, start_), size_))
        cubes_[*key].push_back(i);
  }

  /// The nearest one that faces about \p normal, or the other way; null when none is within about a cube.
  [[nodiscard]] const SurfaceCells::Flat* nearest(const Vec3& at, const Vec3& normal) const {
    constexpr double kAlike = 0.9;
    const SurfaceCells::Flat* best = nullptr;
    double least = 1.5 * size_;
    for (int i = 0; i < 27; ++i) {
      const Vec3 beside{size_ * (i % 3 - 1), size_ * (i / 3 % 3 - 1), size_ * (i / 9 - 1)};
      const auto key = CubeOf(Sub(Add(at, beside), start_), size_);
      const auto cube = key ? cubes_.find(*key) : cubes_.end();
      if (cube == cubes_.end())
        continue;
      for (const std::size_t k : cube->second)
        if (const double d = Length(Sub(at, pieces_[k].at)); d < least && std::fabs(Dot(pieces_[k].normal, normal)) > kAlike &&
                                                             std::fabs(Dot(pieces_[k].normal, Sub(at, pieces_[k].at))) <= most_) {
          least = d;
          best = &pieces_[k];
        }
    }
    return best;
  }

 private:
  std::vector<SurfaceCells::Flat> pieces_;
  double size_, most_;
  Vec3 start_;
  std::unordered_map<std::uint64_t, std::vector<std::size_t>> cubes_;
};

/// At most \p most of \p pieces, spread over all of them.
std::vector<SurfaceCells::Flat> Some(const std::vector<SurfaceCells::Flat>& pieces, std::size_t most) {
  const std::size_t step = pieces.size() / most + 1;
  std::vector<SurfaceCells::Flat> out;
  for (std::size_t i = 0; i < pieces.size(); i += step)
    out.push_back(pieces[i]);
  return out;
}

using Six = std::array<double, 6>;
/// A piece of the moving scan where it is now, with what it is laid on.
struct Laid {
  Vec3 at, own;     ///< its place and normal
  Vec3 on, normal;  ///< those of the other
  double off = 0.0;
};

std::vector<Laid> LayOn(const std::vector<SurfaceCells::Flat>& moving, const PieceFinder& fixed, const RigidMove& move) {
  std::vector<Laid> laid;
  for (const SurfaceCells::Flat& piece : moving) {
    const Vec3 at = move.moved(piece.at), own = move.turned(piece.normal);
    if (const SurfaceCells::Flat* on = fixed.nearest(at, own))
      laid.push_back({at, Dot(own, on->normal) < 0.0 ? Scale(own, -1.0) : own, on->at, on->normal, Dot(on->normal, Sub(at, on->at))});
  }
  return laid;
}

constexpr std::size_t kFewestLaid = 40;

/// How far off a piece may be to count about half: a few times the middle one of all.
double WidthOf(const std::vector<Laid>& laid) {
  std::vector<double> off;
  for (const Laid& l : laid)
    off.push_back(std::fabs(l.off));
  return std::max(3.0 * Middle(std::move(off)), 1e-6);
}

/// The equations of one step: a turn about \p middle, in units of 1 / \p reach, and a shift that take the most off \ref Laid::off.
struct Step {
  std::array<Six, 6> along{};         ///< the ways it can move, one in each column
  /// How much each is held, 0 to 1. The noise of a scan tilts its pieces, so flat ground seems to hold a little every way. The noise of
  /// the other scan is not the same, so what both say is without it.
  std::array<double, 6> hold{};
  std::array<double, 6> move{};  ///< how far to go, times \ref hold
};
Step StepOf(const std::vector<Laid>& laid, const Vec3& middle, double reach, bool level, double width) {
  std::array<Six, 6> m{}, both{};
  Six right{};
  const auto rowOf = [&](const Vec3& at, const Vec3& normal) {
    const Vec3 turn = Scale(Cross(Sub(at, middle), normal), 1.0 / reach);
    return Six{level ? 0.0 : turn.x, level ? 0.0 : turn.y, turn.z, normal.x, normal.y, normal.z};
  };
  double all = 0.0;
  for (const Laid& l : laid) {
    const double t = l.off / width, weight = 1.0 / ((1.0 + t * t) * (1.0 + t * t));
    const Six row = rowOf(l.at, l.normal), own = rowOf(l.at, l.own);
    for (std::size_t i = 0; i < 6; ++i) {
      for (std::size_t j = 0; j < 6; ++j) {
        m[i][j] += weight * row[i] * row[j];
        both[i][j] += weight * own[i] * row[j];
      }
      right[i] -= weight * row[i] * l.off;
    }
    all += weight;
  }
  for (std::size_t i = 0; i < 6; ++i) {
    right[i] /= all;
    for (std::size_t j = 0; j < 6; ++j) {
      m[i][j] /= all;
      both[i][j] /= all;
    }
  }
  Step step;
  JacobiEigenSymmetric(m, step.along);
  for (std::size_t k = 0; k < 6; ++k) {
    for (std::size_t i = 0; i < 6; ++i) {
      step.move[k] += step.along[i][k] * right[i];
      for (std::size_t j = 0; j < 6; ++j)
        step.hold[k] += step.along[i][k] * both[i][j] * step.along[j][k];
    }
  }
  return step;
}

/// Whether one of the ways of \p count pieces is held: by a share of them, and by a few whole ones.
bool Held(double hold, std::size_t count) { return hold > std::max(2e-4, 3.0 / static_cast<double>(count)); }

/// The scan laid on the other one with cubes of one size.
struct Level {
  RigidMove move;
  std::vector<Laid> laid;
  Step step;
};

/// Goes on from \p move until the pieces \p used lie as near as they can. Nothing when too few find another: the cubes are too coarse for
/// what there is, or it is too sparse for finer ones. Also when it was stopped.
std::optional<Level> LayLevel(const std::vector<SurfaceCells::Flat>& used, const PieceFinder& on, const RigidMove& move, bool level,
                              double size, const std::function<bool()>& stopped) {
  Level now;
  now.move = move;
  // Most pieces are ground, and that soon fits closely. The few on walls are not to be taken for strays because they are still
  // off: what counts is narrowed slowly.
  double wide = 0.5 * size;
  constexpr double kNarrower = 0.75;
  constexpr int kMostPasses = 60;
  for (int pass = 0; pass < kMostPasses; ++pass) {
    if (stopped())
      return std::nullopt;
    now.laid = LayOn(used, on, now.move);
    const std::vector<Laid>& laid = now.laid;
    if (laid.size() < kFewestLaid)
      return std::nullopt;
    const double count = static_cast<double>(laid.size());
    Vec3 middle;
    for (const Laid& l : laid)
      middle = Add(middle, Scale(Sub(l.at, laid.front().at), 1.0 / count));
    middle = Add(middle, laid.front().at);
    double far2 = 0.0;
    for (const Laid& l : laid)
      far2 += Dot(Sub(l.at, middle), Sub(l.at, middle)) / count;
    const double reach = std::max(std::sqrt(far2), size), width = WidthOf(laid);
    now.step = StepOf(laid, middle, reach, level, std::max(width, wide));
    Six go{};
    for (std::size_t j = 0; j < 6; ++j)
      if (Held(now.step.hold[j], laid.size()))
        for (std::size_t i = 0; i < 6; ++i)
          go[i] += now.step.along[i][j] * now.step.move[j] / now.step.hold[j];
    // The step turns about the middle of what is laid, the move about its own pivot.
    RigidMove by;
    by.pivot = middle;
    by.turn = TurnBy(Scale({go[0], go[1], go[2]}, 1.0 / reach));
    by.shift = {go[3], go[4], go[5]};
    now.move.shift = Sub(by.moved(Add(now.move.pivot, now.move.shift)), now.move.pivot);
    now.move.turn = Then(now.move.turn, by.turn);
    if (wide <= width && Length({go[0], go[1], go[2]}) + Length(by.shift) < 1e-5 * size)
      break;
    wide *= kNarrower;
  }
  now.laid = LayOn(used, on, now.move);
  if (now.laid.size() < kFewestLaid)
    return std::nullopt;
  return now;
}

/// What \p at tells of how well it lies, of \p used pieces.
ScanFit FitOf(const Level& at, std::size_t used, bool level) {
  ScanFit fit;
  fit.ok = true;
  fit.move = at.move;
  fit.pieces = static_cast<int>(at.laid.size());
  fit.shared = static_cast<double>(at.laid.size()) / static_cast<double>(used);
  std::vector<double> off;
  double sum = 0.0, squares = 0.0;
  for (const Laid& l : at.laid) {
    off.push_back(std::fabs(l.off));
    sum += std::fabs(l.off), squares += l.off * l.off;
  }
  fit.average = sum / static_cast<double>(off.size());
  fit.rootMeanSquare = std::sqrt(squares / static_cast<double>(off.size()));
  fit.within95 = Quantile(std::move(off), 0.95);
  const auto& along = at.step.along;
  for (std::size_t j = 0; j < 6; ++j) {
    if (Held(at.step.hold[j], at.laid.size()))
      continue;
    const Vec3 turn{along[0][j], along[1][j], along[2][j]}, shift{along[3][j], along[4][j], along[5][j]};
    const bool turns = Length(turn) > Length(shift);
    const Vec3 way = Normalize(turns ? turn : shift);
    if (turns && level && std::fabs(way.z) < 0.5)
      continue;  // it was not to be tipped
    fit.loose.push_back(turns ? ScanFit::Loose{{}, way} : ScanFit::Loose{way, {}});
  }
  return fit;
}

}  // namespace

ScanFit FitScans(SurfaceCells moving, SurfaceCells fixed, const RigidMove& start, const ScanFitSettings& settings,
                 const std::function<bool()>& stopped) {
  while (moving.size() < 0.75 * fixed.size())
    moving.coarsen();
  while (fixed.size() < 0.75 * moving.size())
    fixed.coarsen();
  // From cubes about as wide as the scan may be off, down to the finest ones.
  std::vector<SurfaceCells> movingBy{std::move(moving)}, fixedBy{std::move(fixed)};
  while (movingBy.back().size() < settings.reach) {
    movingBy.push_back(movingBy.back());
    movingBy.back().coarsen();
    fixedBy.push_back(fixedBy.back());
    fixedBy.back().coarsen();
  }
  ScanFit fit;
  fit.move = start;
  constexpr std::size_t kMostUsed = 20'000;
  for (std::size_t k = movingBy.size(); k-- > 0;) {
    const double size = movingBy[k].size();
    const std::vector<SurfaceCells::Flat> used = Some(movingBy[k].flat(), kMostUsed);
    const PieceFinder on(fixedBy[k].flat(), size, settings.reach);
    const std::optional<Level> laid = LayLevel(used, on, fit.move, settings.level, size, stopped);
    if (stopped())
      return {};
    if (laid)  // else the move stays the one that the report is about
      fit = FitOf(*laid, used.size(), settings.level);
  }
  return fit;
}

}  // namespace pointcloud

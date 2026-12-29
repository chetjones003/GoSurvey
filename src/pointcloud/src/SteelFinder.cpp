#include "GoSurvey/PointCloud/SteelFinder.hpp"

#include "GoSurvey/PointCloud/ParallelFor.hpp"
#include "GoSurvey/PointCloud/PlaneFit.hpp"
#include "PointMath.hpp"

#include <array>
#include <limits>
#include <map>
#include <set>

namespace pointcloud {

using namespace detail;

namespace {

constexpr double kDegree = kPi / 180.0;
/// Half the size of the largest shape, corner to corner, and a little.
constexpr double kWidestReach = 4.2;
/// The length of a member that is looked at as one cross-section.
constexpr double kSlab = 0.5;
/// A point this near an outline is on it. A scanner that is carried can put every face half an inch out, and is given more when nothing
/// fits closely.
constexpr double kOnClosely = 0.03, kOnLoosely = 0.055;
/// The finest squares a cross-section is evened out by, for each of those.
constexpr double kFinestStep = 0.01, kFinestLooseStep = 0.0196;

/// How far from the steel points can be in the inside corners of a shape \p x by \p y in size. There is a fillet, and a scanner that
/// is carried rounds them off much more, over a good part of a flange.
double FilletReach(double x, double y) { return std::max(0.05, 0.16 * std::min(x, y)); }

struct Place2 {
  double x = 0.0, y = 0.0;
};
Place2 operator-(const Place2& a, const Place2& b) { return {a.x - b.x, a.y - b.y}; }
double Size(const Place2& a) { return std::hypot(a.x, a.y); }

/// A shape's outline as it lies in a cross-section.
using Outline = std::vector<Place2>;

Outline Placed(const SteelSection& shape, const SteelFit& fit) {
  const double c = std::cos(fit.turn), s = std::sin(fit.turn);
  Outline out;
  for (const Vec3& p : shape.outline) {
    const double x = fit.mirrored ? -p.x : p.x;
    out.push_back({fit.x + c * x - s * p.y, fit.y + s * x + c * p.y});
  }
  return out;
}

double LengthOf(const Outline& o) {
  double length = 0.0;
  for (std::size_t i = 0; i < o.size(); ++i)
    length += Size(o[(i + 1) % o.size()] - o[i]);
  return length;
}

struct Nearest {
  double distance = std::numeric_limits<double>::infinity();
  Place2 at;
  std::size_t side = 0;
  double along = 0.0;  ///< that side
};
Nearest NearestOn(const Outline& o, const Place2& p) {
  Nearest best;
  for (std::size_t i = 0; i < o.size(); ++i) {
    const Place2 a = o[i], d = o[(i + 1) % o.size()] - a, q = p - a;
    const double length = Size(d);
    const double t = std::clamp((q.x * d.x + q.y * d.y) / (length * length), 0.0, 1.0);
    const Place2 at{a.x + t * d.x, a.y + t * d.y};
    if (const double off = Size(p - at); off < best.distance)
      best = {off, at, i, t * length};
  }
  return best;
}

bool Inside(const Outline& o, const Place2& p) {
  bool in = false;
  for (std::size_t i = 0, j = o.size() - 1; i < o.size(); j = i++)
    if ((o[i].y > p.y) != (o[j].y > p.y) && p.x < (o[j].x - o[i].x) * (p.y - o[i].y) / (o[j].y - o[i].y) + o[i].x)
      in = !in;
  return in;
}

/// Points in a cross-section, evened out: one for each small square that has any.
struct Section {
  double on = kOnClosely;  ///< a point this near an outline is on it
  double step = 0.0;
  std::vector<Place2> points;
};

/// Moves \p fit to where the points near its outline are, and turns it.
void Settle(const SteelSection& shape, const Section& section, SteelFit* fit) {
  const double on = section.on;
  for (int pass = 0; pass < 15; ++pass) {
    const Outline o = Placed(shape, *fit);
    const double width = std::max(0.3 * on, 1.5 * on * std::pow(0.8, pass));
    double m[3][4] = {};
    for (const Place2& p : section.points) {
      const Nearest n = NearestOn(o, p);
      if (n.distance > 2.0 * on || n.distance < 1e-12)
        continue;
      const Place2 way{(p.x - n.at.x) / n.distance, (p.y - n.at.y) / n.distance};
      const double off = n.distance / width, weight = 1.0 / ((1.0 + off * off) * (1.0 + off * off));
      const double row[3] = {way.x, way.y, (n.at.x - fit->x) * way.y - (n.at.y - fit->y) * way.x};
      for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j)
          m[i][j] += weight * row[i] * row[j];
        m[i][3] += weight * row[i] * n.distance;
      }
    }
    // Where nothing says which way to move it stays.
    const double hold = 1e-3 * (m[0][0] + m[1][1]) + 1e-12;
    m[0][0] += hold, m[1][1] += hold, m[2][2] += 0.1 * hold;
    double move[3];
    if (!Solve(m, move))
      return;
    fit->x += move[0], fit->y += move[1], fit->turn += std::clamp(move[2], -0.05, 0.05);
    if (std::fabs(move[0]) + std::fabs(move[1]) + std::fabs(move[2]) < 1e-7)
      break;
  }
}

/// For each side of an outline the longer one that is the other face of the same wall, or itself. What is seen of the two
/// counts once: a scan hardly tells them apart, and else a thicker shape than the real one would have more to show.
std::vector<std::size_t> OtherFaces(const Outline& o) {
  std::vector<std::size_t> other;
  double area = 0.0;
  for (std::size_t i = 0; i < o.size(); ++i)
    area += o[i].x * o[(i + 1) % o.size()].y - o[(i + 1) % o.size()].x * o[i].y;
  const double left = area > 0.0 ? 1.0 : -1.0;  // the side the steel is on; a mirrored outline goes round the other way
  for (std::size_t i = 0; i < o.size(); ++i) {
    other.push_back(i);
    if (o.size() <= 4)
      continue;  // a tube shows only its outside
    const Place2 a = o[i], d = o[(i + 1) % o.size()] - a;
    const double length = Size(d);
    double wall = length;  // the ends of a flange are farther apart than they are long
    for (std::size_t k = 0; k < o.size(); ++k) {
      const Place2 b = o[k], e = o[(k + 1) % o.size()] - b, across = b - a;
      const double facing = Size(e), apart = left * (d.x * across.y - d.y * across.x) / length;
      const double from = (across.x * d.x + across.y * d.y) / length, to = from + (e.x * d.x + e.y * d.y) / length;
      const bool beside = std::min(length, std::max(from, to)) - std::max(0.0, std::min(from, to)) > 0.5 * length;
      if (d.x * e.x + d.y * e.y < -0.99 * length * facing && apart > 0.0 && apart < wall && beside &&
          (facing > length + 1e-9 || (facing > length - 1e-9 && k < i))) {
        wall = apart;
        other.back() = k;
      }
    }
  }
  return other;
}

/// How much of a line has points, which are at \p along on it and evened out to \p step: all but the gaps.
double Covered(std::vector<double> along, double step) {
  std::sort(along.begin(), along.end());
  double length = 0.0;
  for (std::size_t i = 1; i < along.size(); ++i)
    if (const double gap = along[i] - along[i - 1]; gap < 0.03 + 1.5 * step)
      length += gap;
  return length;
}

/// How \p points and an outline agree. Lengths are counted in steps of \p step.
struct Agreement {
  double seen = 0.0;     ///< length of the outline with points on it
  double off = 0.0;      ///< average distance of those points
  double square = 0.0;   ///< average of the square of it
  double against = 0.0;  ///< length seen that cannot be there, in the open part of the shape or beyond the ends of its sides
  bool runsOn = false;   ///< sides of both directions go on beyond the shape, as in the corner of a room
};
Agreement Agree(const Outline& o, const Section& section) {
  Agreement a;
  const double step = section.step, onWithin = section.on;
  // In the shape's own directions, as the outline can lie a little turned.
  const Place2 way{(o[1].x - o[0].x) / Size(o[1] - o[0]), (o[1].y - o[0].y) / Size(o[1] - o[0])};
  const auto own = [&](const Place2& p) { return Place2{p.x * way.x + p.y * way.y, p.y * way.x - p.x * way.y}; };
  Place2 low = own(o.front()), high = low;
  for (const Place2& corner : o) {
    const Place2 c = own(corner);
    low = {std::min(low.x, c.x), std::min(low.y, c.y)}, high = {std::max(high.x, c.x), std::max(high.y, c.y)};
  }
  // The sides along x by their y, and those along y by their x.
  std::vector<double> sidesInX, sidesInY;
  for (std::size_t i = 0; i < o.size(); ++i) {
    const Place2 a = own(o[i]), b = own(o[(i + 1) % o.size()]);
    if (std::fabs(a.y - b.y) < std::fabs(a.x - b.x))
      sidesInX.push_back(a.y);
    else
      sidesInY.push_back(a.x);
  }
  const double filletReach = FilletReach(high.x - low.x, high.y - low.y);
  // Taken loosely a shape can be turned a little, and what goes on beyond it is then farther out of line.
  const double lineWithin = onWithin > kOnClosely ? onWithin : 0.5 * onWithin;
  const auto inLine = [lineWithin](const std::vector<double>& lines, double at) {
    return std::any_of(lines.begin(), lines.end(), [&](double line) { return std::fabs(line - at) < lineWithin; });
  };
  const std::vector<std::size_t> other = OtherFaces(o);
  std::vector<std::vector<double>> on(o.size());
  std::set<std::pair<int, int>> beside;
  std::vector<double> beyond[4];  // the ends of the sides along y, and along x
  int n = 0;
  const double beyondReach = 5.0 * onWithin;  // far enough past the end to be clearly beyond it
  for (const Place2& at : section.points) {
    const Place2 p = own(at);
    if (p.x < low.x - beyondReach || p.x > high.x + beyondReach || p.y < low.y - beyondReach || p.y > high.y + beyondReach)
      continue;
    const Nearest nearest = NearestOn(o, at);
    if (nearest.distance <= onWithin) {
      double along = nearest.along;
      const std::size_t side = other[nearest.side];
      if (side != nearest.side) {
        const Place2 d = o[(side + 1) % o.size()] - o[side], q = nearest.at - o[side];
        along = std::clamp((q.x * d.x + q.y * d.y) / Size(d), 0.0, Size(d));
      }
      on[side].push_back(along);
      a.off += nearest.distance, a.square += nearest.distance * nearest.distance;
      ++n;
      continue;
    }
    const bool within = p.x > low.x && p.x < high.x && p.y > low.y && p.y < high.y;
    // A fillet fills a corner of the open part.
    const bool fillet = within && nearest.distance < filletReach && !Inside(o, at);
    // In line with a side, which goes on beyond the shape.
    const bool alongX = (p.x < low.x || p.x > high.x) && inLine(sidesInX, p.y);
    const bool alongY = (p.y < low.y || p.y > high.y) && inLine(sidesInY, p.x);
    if (alongX)
      beyond[p.x > high.x ? 3 : 2].push_back(p.x);
    if (alongY)
      beyond[p.y > high.y ? 1 : 0].push_back(p.y);
    if ((within && !fillet) || alongX || alongY)
      beside.insert({static_cast<int>(std::floor(p.x / step)), static_cast<int>(std::floor(p.y / step))});
  }
  for (const std::vector<double>& side : on)
    a.seen += Covered(side, step);
  a.against = static_cast<double>(beside.size()) * step;
  const auto goesOn = [&](const std::vector<double>& at) { return Covered(at, step) > 0.4 * beyondReach; };
  a.runsOn = (goesOn(beyond[0]) || goesOn(beyond[1])) && (goesOn(beyond[2]) || goesOn(beyond[3]));
  if (n > 0)
    a.off /= n, a.square /= n;
  return a;
}

double ScoreOf(const Outline& o, const Agreement& a, double on) {
  // A little off counts for much: sizes of one depth differ by no more.
  // Of two that explain the same the simpler one is likelier: from two sides, a tube and not an angle.
  return a.seen * std::max(0.0, 1.0 - a.square / (0.36 * on * on)) - 0.15 * (LengthOf(o) - a.seen) - 0.7 * a.against -
         0.01 * static_cast<double>(o.size());
}

/// The squares are as small as the points near the click allow. What stands farther off is often seen worse.
Section Evened(const std::vector<Place2>& all, double on) {
  constexpr double kNear = 0.7;
  Section s;
  s.on = on;
  for (s.step = on > kOnClosely ? kFinestLooseStep : kFinestStep;; s.step *= 1.4) {
    std::map<std::pair<int, int>, std::array<double, 3>> squares;
    for (const Place2& p : all) {
      auto& sum = squares[{static_cast<int>(std::floor(p.x / s.step)), static_cast<int>(std::floor(p.y / s.step))}];
      sum[0] += p.x, sum[1] += p.y, sum[2] += 1.0;
    }
    std::size_t nearby = 0, taken = 0;
    for (const auto& [square, sum] : squares)
      if (std::hypot(sum[0], sum[1]) < kNear * sum[2])
        nearby += static_cast<std::size_t>(sum[2]), ++taken;
    if (nearby < 3 * taken && s.step < 0.028)
      continue;
    for (const auto& [square, sum] : squares)
      s.points.push_back({sum[0] / sum[2], sum[1] / sum[2]});
    return s;
  }
}

/// Which small squares have points, added up along rows, columns and over areas, so that how much of a side is seen is
/// known at once. The sides of the shapes run along rows and columns.
class Squares {
 public:
  explicit Squares(const Section& s) : step_(s.step), half_(static_cast<int>(kWidestReach / s.step) + 2), n_(2 * half_ + 1) {
    std::vector<unsigned char> on(static_cast<std::size_t>(n_) * n_, 0);
    for (const Place2& p : s.points)
      if (const int x = cell(p.x), y = cell(p.y); x > 0 && y > 0 && x < n_ - 1 && y < n_ - 1)
        on[at(x, y)] = 1;
    rows_.assign(static_cast<std::size_t>(n_ + 1) * (n_ + 1), 0);
    columns_ = areas_ = rows_;
    for (int y = 1; y < n_ - 1; ++y)
      for (int x = 1; x < n_ - 1; ++x) {
        // A square beside the line counts: the line is seldom in the middle of one.
        const int row = on[at(x, y - 1)] | on[at(x, y)] | on[at(x, y + 1)], column = on[at(x - 1, y)] | on[at(x, y)] | on[at(x + 1, y)];
        rows_[sum(x + 1, y)] = rows_[sum(x, y)] + row;
        columns_[sum(x, y + 1)] = columns_[sum(x, y)] + column;
      }
    for (int y = 0; y < n_; ++y)
      for (int x = 0; x < n_; ++x)
        areas_[sum(x + 1, y + 1)] = areas_[sum(x, y + 1)] + areas_[sum(x + 1, y)] - areas_[sum(x, y)] + on[at(x, y)];
  }
  [[nodiscard]] double step() const { return step_; }
  /// How many squares of the row at \p y have points, from \p x0 to \p x1.
  [[nodiscard]] int row(double y, double x0, double x1) const {
    const int r = held(cell(y));
    return std::max(0, rows_[sum(held(cell(x1)), r)] - rows_[sum(held(cell(x0)), r)]);
  }
  [[nodiscard]] int column(double x, double y0, double y1) const {
    const int c = held(cell(x));
    return std::max(0, columns_[sum(c, held(cell(y1)))] - columns_[sum(c, held(cell(y0)))]);
  }
  [[nodiscard]] int area(double x0, double y0, double x1, double y1) const {
    if (x1 <= x0 || y1 <= y0)
      return 0;
    const int a = held(cell(x0)), b = held(cell(y0)), c = held(cell(x1)), d = held(cell(y1));
    return areas_[sum(c, d)] - areas_[sum(a, d)] - areas_[sum(c, b)] + areas_[sum(a, b)];
  }

 private:
  [[nodiscard]] int cell(double v) const { return static_cast<int>(std::floor(v / step_)) + half_; }
  [[nodiscard]] int held(int c) const { return std::clamp(c, 1, n_ - 1); }
  [[nodiscard]] std::size_t at(int x, int y) const { return static_cast<std::size_t>(y) * n_ + x; }
  [[nodiscard]] std::size_t sum(int x, int y) const { return static_cast<std::size_t>(y) * (n_ + 1) + x; }

  double step_;
  int half_, n_;
  std::vector<int> rows_, columns_, areas_;
};

/// The places \p shape can have with the click, 0,0, on its outline: the best one, by the squares.
SteelFit RoughFit(const Squares& squares, const SteelSection& shape) {
  SteelFit best;
  best.score = -std::numeric_limits<double>::infinity();
  const double step = squares.step();
  std::vector<std::set<std::pair<long, long>>> tried;  // a shape that is its own mirror image, or the same upside down
  for (int way = 0; way < 8; ++way) {
    SteelFit fit;
    fit.turn = 0.5 * kPi * (way % 4);
    fit.mirrored = way >= 4;
    const Outline o = Placed(shape, fit);
    std::set<std::pair<long, long>> corners;
    std::vector<double> xs, ys;
    for (const Place2& c : o) {
      corners.insert({std::lround(c.x * 1e6), std::lround(c.y * 1e6)});
      xs.push_back(c.x), ys.push_back(c.y);
    }
    if (std::find(tried.begin(), tried.end(), corners) != tried.end())
      continue;
    tried.push_back(std::move(corners));
    const auto distinct = [](std::vector<double>* v) {
      std::sort(v->begin(), v->end());
      v->erase(std::unique(v->begin(), v->end(), [](double a, double b) { return b - a < 1e-9; }), v->end());
    };
    distinct(&xs);
    distinct(&ys);
    const double length = LengthOf(o), fillet = FilletReach(xs.back() - xs.front(), ys.back() - ys.front());
    const auto score = [&](double dx, double dy) {
      int seen = 0, against = 0;
      for (std::size_t i = 0; i < o.size(); ++i) {
        const Place2 a = o[i], b = o[(i + 1) % o.size()];
        constexpr double kFrom = 0.04, kTo = 0.14;  // beyond the ends of a side
        if (std::fabs(a.y - b.y) < std::fabs(a.x - b.x)) {
          const double x0 = std::min(a.x, b.x) + dx, x1 = std::max(a.x, b.x) + dx, y = a.y + dy;
          seen += squares.row(y, x0, x1);
          if (a.y < ys.front() + 1e-9 || a.y > ys.back() - 1e-9)
            against += squares.row(y, x0 - kTo, x0 - kFrom) + squares.row(y, x1 + kFrom, x1 + kTo);
        } else {
          const double y0 = std::min(a.y, b.y) + dy, y1 = std::max(a.y, b.y) + dy, x = a.x + dx;
          seen += squares.column(x, y0, y1);
          if (a.x < xs.front() + 1e-9 || a.x > xs.back() - 1e-9)
            against += squares.column(x, y0 - kTo, y0 - kFrom) + squares.column(x, y1 + kFrom, y1 + kTo);
        }
      }
      for (std::size_t i = 0; i + 1 < xs.size(); ++i)
        for (std::size_t j = 0; j + 1 < ys.size(); ++j)
          against += squares.area(xs[i] + dx + fillet, ys[j] + dy + fillet, xs[i + 1] + dx - fillet, ys[j + 1] + dy - fillet);
      return (1.15 * seen - 0.7 * against) * step - 0.15 * length;
    };
    for (std::size_t i = 0; i < o.size(); ++i) {
      const Place2 a = o[i], d = o[(i + 1) % o.size()] - a;
      const double side = Size(d);
      for (double t = 0.0; t <= side; t += step) {
        fit.x = -(a.x + t / side * d.x);
        fit.y = -(a.y + t / side * d.y);
        fit.score = score(fit.x, fit.y);
        if (fit.score > best.score)
          best = fit;
      }
    }
  }
  return best;
}

SteelFit FineFit(const Section& whole, const SteelSection& shape, SteelFit fit) {
  // Only what is round it matters, and a plant has much else within reach.
  double reach = 0.0;
  for (const Vec3& c : shape.outline)
    reach = std::max(reach, std::hypot(c.x, c.y));
  Section section{whole.on, whole.step, {}};
  for (const Place2& p : whole.points)
    if (std::hypot(p.x - fit.x, p.y - fit.y) < reach + 0.3)
      section.points.push_back(p);
  // From places a little aside as well: where only one side was seen, a face can settle on the points of the other face of its wall,
  // and the right shape then looks worse than its neighbours.
  constexpr double kNear = 0.025, kFar = 0.05, kSame = 1e-3;
  std::vector<SteelFit> settled;
  SteelFit best;
  best.score = -std::numeric_limits<double>::infinity();
  for (const Place2& aside : {Place2{0, 0}, Place2{kNear, 0}, Place2{-kNear, 0}, Place2{0, kNear}, Place2{0, -kNear}, Place2{kFar, 0},
                              Place2{-kFar, 0}, Place2{0, kFar}, Place2{0, -kFar}}) {
    SteelFit tried = fit;
    tried.x += aside.x, tried.y += aside.y;
    Settle(shape, section, &tried);
    if (std::any_of(settled.begin(), settled.end(), [&](const SteelFit& s) {
          return std::hypot(s.x - tried.x, s.y - tried.y) < kSame && std::fabs(s.turn - tried.turn) < kSame;
        }))
      continue;
    settled.push_back(tried);
    const Outline o = Placed(shape, tried);
    const Agreement a = Agree(o, section);
    tried.score = ScoreOf(o, a, section.on);
    tried.off = a.off;
    if (tried.score > best.score)
      best = tried;
  }
  return best;
}

/// Whether \p fit is more than a wall or the corner of a room: it is seen from two sides, and its sides end where they should.
bool IsMember(const SteelSection& shape, const SteelFit& fit, const Section& section) {
  const Outline o = Placed(shape, fit);
  const Agreement a = Agree(o, section);
  if (a.runsOn || fit.score < 0.2 * LengthOf(o) || a.seen < 0.3 * LengthOf(o) || a.against > 0.35 * a.seen || a.off > 0.4 * section.on)
    return false;
  std::vector<std::vector<double>> on(o.size());
  for (const Place2& p : section.points)
    if (const Nearest n = NearestOn(o, p); n.distance <= section.on)
      on[n.side].push_back(n.along);
  double across = 0.0, up = 0.0;
  for (std::size_t i = 0; i < on.size(); ++i)
    (i % 2 == 0 ? across : up) += Covered(on[i], section.step);
  return std::min(across, up) > 0.12 * a.seen;
}

/// The face through 0,0,0 when the points \p beside it are on both faces of a thin wall, which were scanned from two sides.
PlaneFit OneFace(const std::vector<Vec3>& beside) {
  constexpr double kFlat = 0.009;
  std::vector<double> xyz;
  for (const Vec3& d : beside)
    Append(&xyz, d);
  PlaneFit fit = FindPlane(xyz, {}, kFlat);
  fit.ok = fit.ok && fit.points * 3 > static_cast<int>(beside.size());
  return fit;
}

/// The directions the scan's surfaces near \p at all run along, the likeliest first.
std::vector<Vec3> AxesNear(const std::vector<double>& xyz) {
  const std::vector<double> few = Thinned(xyz, 15'000), at = Thinned(few, 220);
  std::vector<Vec3> normals;
  for (std::size_t i = 0; i < at.size() / 3; ++i) {
    const Vec3 p = PointAt(at, i);
    for (double reach = 0.07; reach < 0.25; reach *= 1.5) {
      Vec3 middle;
      std::vector<Vec3> beside;
      for (std::size_t k = 0; k < few.size() / 3; ++k)
        if (const Vec3 d = Sub(PointAt(few, k), p); Dot(d, d) < reach * reach) {
          beside.push_back(d);
          middle = Add(middle, d);
        }
      if (beside.size() < 9)
        continue;
      middle = Scale(middle, 1.0 / static_cast<double>(beside.size()));
      SpreadSum sum;
      for (const Vec3& d : beside)
        sum.add(Sub(d, middle));
      if (const Spread s = sum.spread(); std::sqrt(s.along[0]) < 0.012 && s.along[0] < 0.08 * s.along[1])
        normals.push_back(s.axis[0]);
      else if (const PlaneFit one = OneFace(beside); one.ok)
        normals.push_back(one.normal);
      break;
    }
  }
  struct Way {
    Vec3 dir;
    int votes = 0;
  };
  std::vector<Way> ways;
  constexpr double kAcross = 0.12;
  for (std::size_t i = 0; i < normals.size(); ++i)
    for (std::size_t k = i + 1; k < normals.size(); k += 3) {
      const Vec3 cross = Cross(normals[i], normals[k]);
      if (Length(cross) < 0.6)
        continue;
      Way w{Normalize(cross), 0};
      for (const Vec3& n : normals)
        w.votes += std::fabs(Dot(n, w.dir)) < kAcross;
      ways.push_back(w);
    }
  std::stable_sort(ways.begin(), ways.end(), [](const Way& a, const Way& b) { return a.votes > b.votes; });
  std::vector<Vec3> out;
  for (const Way& w : ways) {
    if (out.size() == 3 || w.votes * 5 < static_cast<int>(normals.size()))
      break;
    if (std::any_of(out.begin(), out.end(), [&](const Vec3& o) { return std::fabs(Dot(o, w.dir)) > 0.95; }))
      continue;
    Vec3 dir = w.dir;
    for (int pass = 0; pass < 4; ++pass) {
      SpreadSum sum;
      for (const Vec3& n : normals)
        if (std::fabs(Dot(n, dir)) < kAcross)
          sum.add(n);
      dir = sum.spread().axis[0];
    }
    out.push_back(dir);
  }
  return out;
}

/// Points of \p xyz in the slab across \p f.w at \p at, in the slab.
std::vector<Place2> Across(const std::vector<double>& xyz, const Vec3& at, const Frame& f, double reach) {
  std::vector<Place2> out;
  for (std::size_t i = 0; i < xyz.size() / 3; ++i) {
    const Vec3 d = Sub(PointAt(xyz, i), at);
    if (std::fabs(Dot(d, f.w)) > 0.5 * kSlab)
      continue;
    if (const Place2 p{Dot(d, f.u), Dot(d, f.v)}; Size(p) < reach)
      out.push_back(p);
  }
  return out;
}

/// The way most of \p points lie in rows, from -45 to 45 degrees: as steel has square corners there is only one.
double RowsTurn(const std::vector<Place2>& points) {
  // Rows give many points the same place across them.
  const auto rows = [&](double turn) {
    const double c = std::cos(turn), s = std::sin(turn);
    std::map<int, int> across, up;
    for (const Place2& p : points)
      ++across[static_cast<int>(std::floor((c * p.x + s * p.y) / 0.015))], ++up[static_cast<int>(std::floor((c * p.y - s * p.x) / 0.015))];
    double sum = 0.0;
    for (const auto* lines : {&across, &up})
      for (const auto& [line, n] : *lines)
        sum += static_cast<double>(n) * n;
    return sum;
  };
  double best = 0.0, most = -1.0;
  for (int i = -45; i < 45; ++i)
    if (const double r = rows(i * kDegree); r > most)
      most = r, best = i * kDegree;
  for (double step = 0.5 * kDegree; step > 0.1 * kDegree; step *= 0.5)
    for (const double turn : {best - step, best + step})
      if (const double r = rows(turn); r > most)
        most = r, best = turn;
  return best;
}

Frame Turned(const Frame& f, double turn) {
  Frame out = f;
  out.u = Add(Scale(f.u, std::cos(turn)), Scale(f.v, std::sin(turn)));
  out.v = Cross(f.w, out.u);
  return out;
}

struct Seed {
  Frame f{Vec3{0, 0, 1}};
  Section section;
  std::vector<SteelFit> fits;
};

/// The fits of all \p shapes on one cross-section, the best first.
std::vector<SteelFit> FitsOf(const Section& section, const std::vector<SteelSection>& shapes) {
  const Squares squares(section);
  // Tubes that differ in their wall look the same, and are fitted once.
  std::vector<std::vector<std::size_t>> alike;
  std::map<std::vector<std::pair<long, long>>, std::size_t> known;
  for (std::size_t i = 0; i < shapes.size(); ++i) {
    std::vector<std::pair<long, long>> corners;
    for (const Vec3& c : shapes[i].outline)
      corners.push_back({std::lround(c.x * 1e6), std::lround(c.y * 1e6)});
    if (const auto [at, isNew] = known.insert({std::move(corners), alike.size()}); isNew)
      alike.push_back({i});
    else
      alike[at->second].push_back(i);
  }
  struct Tried {
    std::size_t alike = 0;
    SteelFit fit;
  };
  std::vector<Tried> rough(alike.size());
  ParallelFor(alike.size(), 4, [&](std::size_t i) { rough[i] = {i, RoughFit(squares, shapes[alike[i].front()])}; });
  std::stable_sort(rough.begin(), rough.end(), [](const Tried& a, const Tried& b) { return a.fit.score > b.fit.score; });
  std::vector<Tried> close;
  std::map<int, int> ofKind;
  // The squares are too coarse for the thickness of a wall, so many are looked at closely.
  constexpr std::size_t kLookedAt = 80;
  constexpr int kOfEachKind = 50;
  for (std::size_t i = 0; i < rough.size(); ++i)
    if (rough[i].fit.score > 0.0 && (++ofKind[shapes[alike[rough[i].alike].front()].kind] <= kOfEachKind || i < kLookedAt))
      close.push_back(rough[i]);
  ParallelFor(close.size(), 1, [&](std::size_t i) { close[i].fit = FineFit(section, shapes[alike[close[i].alike].front()], close[i].fit); });
  std::vector<SteelFit> fine;
  for (const Tried& t : close)
    for (const std::size_t same : alike[t.alike]) {
      fine.push_back(t.fit);
      fine.back().shape = same;
    }
  std::stable_sort(fine.begin(), fine.end(), [](const SteelFit& a, const SteelFit& b) { return a.score > b.score; });
  return fine;
}

/// A look at the member farther along.
struct Station {
  Vec3 at;  ///< its middle
  double turn = 0.0;
};

/// The middle of the member in the slab at \p guess. None when it is not there.
std::optional<Station> Look(const std::vector<double>& xyz, const Vec3& guess, const Frame& f, const SteelSection& shape,
                            const SteelFit& best, double reach, double seen, double on) {
  const Section s = Evened(Across(xyz, guess, f, reach), on);
  if (s.points.size() < 8)
    return std::nullopt;
  SteelFit fit = best;
  fit.x = fit.y = 0.0;
  Settle(shape, s, &fit);
  const Outline o = Placed(shape, fit);
  const Agreement a = Agree(o, s);
  if (a.seen < 0.55 * seen || a.off > 0.5 * on || std::hypot(fit.x, fit.y) > 2.0 * on || std::fabs(fit.turn - best.turn) > 0.06)
    return std::nullopt;
  return Station{Add(guess, Add(Scale(f.u, fit.x), Scale(f.v, fit.y))), fit.turn};
}

}  // namespace

std::optional<SteelFit> FitSteelSection(const ScannedSteel& steel, const SteelSection& shape) {
  std::vector<Place2> all;
  for (std::size_t i = 0; i < steel.section.size() / 3; ++i)
    all.push_back({steel.section[i * 3], steel.section[i * 3 + 1]});
  const Section section = Evened(all, steel.within);
  SteelFit fit = FineFit(section, shape, RoughFit(Squares(section), shape));
  if (!(fit.off > 0.0))
    return std::nullopt;
  return fit;
}

ScannedSteel FindSteel(const Vec3& at, const std::vector<SteelSection>& shapes, const SteelSettings& settings, const PointsNear& pointsNear) {
  ScannedSteel steel;
  std::vector<double> wide;
  if (!pointsNear(at, kWidestReach, &wide))
    return steel;
  // Its direction, from more and more round the click: a small member has other things near it, a large one little of
  // itself.
  Seed seed;
  std::vector<Frame> frames;
  std::vector<Vec3> tried;
  for (const double reach : {0.35, 0.7, 1.4}) {
    std::vector<double> xyz;
    if (!pointsNear(at, reach, &xyz))
      return steel;
    if (xyz.size() / 3 < 60)
      continue;
    for (const Vec3& dir : AxesNear(xyz)) {
      if (std::any_of(tried.begin(), tried.end(), [&](const Vec3& t) { return std::fabs(Dot(t, dir)) > 0.99995; }))
        continue;
      tried.push_back(dir);
      Frame f(dir);
      f = Turned(f, RowsTurn(Evened(Across(wide, at, f, std::max(1.5 * reach, 0.6)), kOnClosely).points));
      frames.push_back(f);
    }
  }
  for (const double on : {kOnClosely, kOnLoosely}) {
    if (!seed.fits.empty())
      break;
    for (const Frame& f : frames) {
      Seed s{f, Evened(Across(wide, at, f, kWidestReach), on), {}};
      if (s.section.points.size() < 12)
        continue;
      s.fits = FitsOf(s.section, shapes);
      s.fits.erase(std::remove_if(s.fits.begin(), s.fits.end(), [&](const SteelFit& fit) { return !IsMember(shapes[fit.shape], fit, s.section); }),
                   s.fits.end());
      if (!s.fits.empty() && (seed.fits.empty() || s.fits.front().score > seed.fits.front().score))
        seed = std::move(s);
    }
  }
  if (seed.fits.empty())
    return steel;
  const SteelFit best = seed.fits.front();
  const double onWithin = steel.within = seed.section.on;
  const SteelSection& shape = shapes[best.shape];
  Frame f = seed.f;
  double reach = 0.0;
  for (const Vec3& c : shape.outline)
    reach = std::max(reach, std::hypot(c.x, c.y));
  reach += 0.15;
  const double seen = Agree(Placed(shape, best), seed.section).seen;
  const Vec3 middle = Add(at, Add(Scale(f.u, best.x), Scale(f.v, best.y)));

  std::vector<Station> stations{{middle, best.turn}};
  std::vector<double> xyz;
  for (const double way : {-1.0, 1.0}) {
    std::vector<Station> path{{middle, best.turn}};
    Vec3 heading = Scale(f.w, way);
    double gone = 0.0, gap = 0.0;
    while (gone < settings.longest) {
      const Vec3 guess = Add(path.back().at, Scale(heading, kSlab + gap));
      xyz.clear();
      if (!pointsNear(guess, std::hypot(reach, 0.5 * kSlab), &xyz))
        return steel;
      const auto s = Look(xyz, guess, f, shape, best, reach, seen, onWithin);
      if (!s) {
        gap += kSlab;
        if (gap > settings.longestGap)
          break;
        continue;
      }
      gone += kSlab + gap;
      gap = 0.0;
      path.push_back(*s);
      if (path.size() > 3)
        heading = Normalize(Sub(path.back().at, path.front().at));
    }
    stations.insert(way < 0.0 ? stations.begin() : stations.end(), path.begin() + 1, path.end());
    if (way < 0.0)
      std::reverse(stations.begin(), stations.begin() + static_cast<std::ptrdiff_t>(path.size()) - 1);
  }
  // The straight through the middles, twice: those far off it the second time are left out.
  Vec3 on = middle, dir = f.w;
  if (stations.size() > 2) {
    double most = std::numeric_limits<double>::infinity();
    for (int pass = 0; pass < 3; ++pass) {
      std::vector<Vec3> used;
      std::vector<double> off;
      Vec3 mid;
      for (const Station& s : stations) {
        off.push_back(Length(Cross(Sub(s.at, on), dir)));
        if (off.back() <= most)
          used.push_back(s.at), mid = Add(mid, Sub(s.at, middle));
      }
      if (used.size() < 3)
        break;
      on = Add(middle, Scale(mid, 1.0 / static_cast<double>(used.size())));
      SpreadSum sum;
      for (const Vec3& p : used)
        sum.add(Sub(p, on));
      dir = sum.spread().axis[2];
      if (Dot(dir, f.w) < 0.0)
        dir = Scale(dir, -1.0);
      off.clear();
      for (const Station& s : stations)
        off.push_back(Length(Cross(Sub(s.at, on), dir)));
      most = std::max(0.01, 3.0 * Middle(off));
    }
  }
  std::vector<double> turns;
  for (const Station& s : stations) {
    turns.push_back(s.turn);
    steel.bow = std::max(steel.bow, Length(Cross(Sub(s.at, on), dir)));
  }
  const double turn = Middle(turns) - best.turn;
  Frame axes = f;
  axes.w = dir;
  axes.u = Normalize(Sub(f.u, Scale(dir, Dot(f.u, dir))));
  axes.v = Cross(dir, axes.u);
  axes = Turned(axes, turn);
  steel.u = axes.u, steel.v = axes.v;

  // Its ends, and the points on it.
  SteelFit centred = best;
  centred.x = centred.y = 0.0;
  const Outline o = Placed(shape, centred);
  const auto along = [&](const Vec3& p) { return Dot(Sub(p, on), dir); };
  double ends[2] = {along(stations.front().at), along(stations.back().at)};
  const auto takeOn = [&](double t, double half, std::vector<double>* out, std::vector<double>* where) {
    xyz.clear();
    if (!pointsNear(Add(on, Scale(dir, t)), std::hypot(reach, half), &xyz))
      return false;
    for (std::size_t i = 0; i < xyz.size() / 3; ++i) {
      const Vec3 p = PointAt(xyz, i), d = Sub(p, on);
      const double w = Dot(d, dir);
      if (std::fabs(w - t) > half || NearestOn(o, {Dot(d, axes.u), Dot(d, axes.v)}).distance > onWithin)
        continue;
      if (out)
        Append(out, p);
      if (where)
        where->push_back(w);
    }
    return true;
  };
  for (int end = 0; end < 2; ++end) {
    const double way = end == 0 ? -1.0 : 1.0;
    std::vector<double> where;
    if (!takeOn(ends[end], kSlab, nullptr, &where))
      return steel;
    for (double& w : where)
      w = way * (w - ends[end]);
    std::sort(where.begin(), where.end());
    // A run of fewer than this is something else that the outline passes.
    const std::size_t few = where.size() / 60 + 2;
    double last = -0.5 * kSlab;
    for (std::size_t i = 0; i + few < where.size(); ++i)
      if (where[i] > last) {
        if (where[i + few] - last > 0.1)
          break;
        last = where[i];
      }
    ends[end] += way * last;
  }
  constexpr double kShortest = 2.0;  // feet. An edge of something else looks like a member for less than that.
  if (!(ends[1] - ends[0] > kShortest))
    return steel;
  std::vector<double> points;
  for (double t = ends[0] + 0.5 * kSlab; t < ends[1] + 0.5 * kSlab; t += kSlab)
    if (!takeOn(std::min(t, ends[1]), 0.5 * kSlab, &points, nullptr))
      return steel;
  steel.points = Thinned(points, 50'000);
  steel.from = Add(on, Scale(dir, ends[0]));
  steel.to = Add(on, Scale(dir, ends[1]));
  for (const Place2& p : seed.section.points)
    Append(&steel.section, {p.x, p.y, 0.0});
  steel.fits = std::move(seed.fits);
  steel.ok = true;
  return steel;
}

SteelPlace PlaceOf(const ScannedSteel& steel, const SteelFit& fit) {
  const SteelFit& best = steel.fits.front();
  const Vec3 aside = Add(Scale(steel.u, fit.x - best.x), Scale(steel.v, fit.y - best.y));
  SteelPlace place{Add(steel.from, aside), Add(steel.to, aside), {}, {}};
  const double c = std::cos(fit.turn), s = std::sin(fit.turn);
  place.x = Add(Scale(steel.u, c), Scale(steel.v, s));
  place.y = Add(Scale(steel.u, -s), Scale(steel.v, c));
  if (fit.mirrored) {  // seen from the other end it is not
    place.x = Scale(place.x, -1.0);
    std::swap(place.from, place.to);
  }
  return place;
}

SteelPlace SquareSteel(const SteelPlace& place, double toleranceDegrees) {
  const double tolerance = toleranceDegrees * kDegree;
  const Vec3 along = Sub(place.to, place.from), mid = Scale(Add(place.from, place.to), 0.5);
  const double length = Length(along);
  Vec3 dir = Scale(along, 1.0 / length);
  const double up = std::asin(std::clamp(dir.z, -1.0, 1.0)), step = 0.25 * kPi, square = std::round(up / step) * step;
  if (std::fabs(up - square) <= tolerance) {
    const Vec3 level = Normalize({dir.x, dir.y, 0.0});
    dir = std::fabs(square) > 1.5 ? Vec3{0.0, 0.0, square > 0.0 ? 1.0 : -1.0} : Add(Scale(level, std::cos(square)), Vec3{0.0, 0.0, std::sin(square)});
  }
  SteelPlace out;
  out.from = Sub(mid, Scale(dir, 0.5 * length));
  out.to = Add(mid, Scale(dir, 0.5 * length));
  out.x = Normalize(Sub(place.x, Scale(dir, Dot(place.x, dir))));
  if (std::fabs(dir.z) < 0.999) {  // a column has no upright
    const Vec3 level = Normalize(Cross({0, 0, 1}, dir)), upright = Cross(dir, level);
    const double turn = std::atan2(Dot(out.x, upright), Dot(out.x, level)), quarter = std::round(turn / (0.5 * kPi)) * 0.5 * kPi;
    if (std::fabs(turn - quarter) <= tolerance)
      out.x = Add(Scale(level, std::cos(quarter)), Scale(upright, std::sin(quarter)));
  }
  out.y = Cross(dir, out.x);
  return out;
}

double DistanceToSteel(const SteelSection& shape, const SteelPlace& place, const Vec3& p) {
  const Vec3 d = Sub(p, place.from);
  return NearestOn(Placed(shape, {}), {Dot(d, place.x), Dot(d, place.y)}).distance;
}

}  // namespace pointcloud

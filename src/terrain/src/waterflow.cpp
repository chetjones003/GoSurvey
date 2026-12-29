#include <GoSurvey/Terrain/watershed.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <numeric>
#include <set>
#include <utility>
#include <vector>

// Water on a triangulated surface, worked exactly (issue #1908). On a face it runs down the steepest way. At a side it
// goes on into the next face, or, where that face slopes back at it, along the side to its lower end: that is a ditch.
// At a corner it takes the steepest of the ways down. A level ditch empties by the nearest way out along it, so its water
// parts in the middle if both ends have one. Water stops at a corner with no way out (a low spot), on level ground, or where it leaves the surface. So water parts at sides that are ridges and along the lines of steepest climb
// from corners, and those lines cut across triangles; a triangle is not all in one basin.

namespace {

constexpr std::uint32_t kNowhere = 0xFFFFFFFFu;
constexpr double kTouch = 1.0e-9;       ///< Feet: closer than this to a corner is at the corner.
constexpr double kLevelGrade = 1.0e-8;  ///< Rise over run: no steeper than this is level ground.
constexpr double kPicked = 1.0e-3;      ///< Feet: a picked spot this close to a side or corner is on it.

struct Place {
  double x = 0.0, y = 0.0, z = 0.0;
};

/// Where water stops: off the border at a side or a corner, in a low corner, on a level face, or at the asked-for outlet.
struct Stop {
  enum Kind : std::uint32_t { Border, BorderCorner, Low, Level, Outlet };
  Kind kind = Low;
  std::uint32_t at = 0;
  bool operator<(const Stop& o) const { return kind != o.kind ? kind < o.kind : at < o.at; }
};

/// Water somewhere on its way: in a face, on the line \c s across the flow; at a corner; or stopped.
struct Water {
  enum Where { InFace, AtCorner, Stopped };
  Where where = Stopped;
  std::uint32_t at = 0;  ///< Face or corner.
  double s = 0.0;
  Stop stop;
};

/// A spot a catchment is asked for: a corner, or a place on the side \c edge (the lower-numbered half-edge).
struct Target {
  std::uint32_t corner = kNowhere, edge = kNowhere;
  double t = 0.0;  ///< Share of the way along \c edge.
  [[nodiscard]] bool Set() const { return corner != kNowhere || edge != kNowhere; }
};

Place Between(const Place& a, const Place& b, double t) {
  if (t <= 0.0) return a;
  if (t >= 1.0) return b;
  return {a.x + t * (b.x - a.x), a.y + t * (b.y - a.y), a.z + t * (b.z - a.z)};
}

double TwiceArea(const Place& a, const Place& b, const Place& c) {
  return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

class Flow {
public:
  struct Face {
    double dx = 0.0, dy = 0.0, grade = 0.0;  ///< Downhill direction, and rise over run.
    bool level = true;
  };
  /// A face, or the part of one from \c lo to \c hi across the flow, with the number of the stop its water ends at.
  struct Piece {
    std::uint32_t face = 0;
    double lo = 0.0, hi = 0.0;
    int id = 0;
  };

  Flow(const std::vector<double>& verts, const std::vector<std::uint32_t>& indices) : verts_(verts) {
    const size_t count = verts.size() / 3;
    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
      std::uint32_t a = indices[i], b = indices[i + 1], c = indices[i + 2];
      if (std::max({a, b, c}) >= count)
        continue;
      const Place p = Corner(a), q = Corner(b), r = Corner(c);
      const double twice = TwiceArea(p, q, r);
      if (twice == 0.0 || !std::isfinite(twice))
        continue;
      if (twice < 0.0)
        std::swap(b, c);  // an imported surface may list its corners clockwise
      corner_.insert(corner_.end(), {a, b, c});
      Face f;
      const double gx = ((q.z - p.z) * (r.y - p.y) - (r.z - p.z) * (q.y - p.y)) / twice;
      const double gy = ((r.z - p.z) * (q.x - p.x) - (q.z - p.z) * (r.x - p.x)) / twice;
      f.grade = std::hypot(gx, gy);
      f.level = !(f.grade > kLevelGrade);
      if (!f.level) {
        f.dx = -gx / f.grade;
        f.dy = -gy / f.grade;
      }
      faces_.push_back(f);
    }
    if (corner_.empty())
      return;
    const Place origin = Corner(corner_[0]);
    across_.resize(corner_.size());
    for (std::uint32_t h = 0; h < corner_.size(); ++h) {
      const Place p = Corner(corner_[h]);
      const Face& f = faces_[h / 3];
      across_[h] = f.dx * (p.y - origin.y) - f.dy * (p.x - origin.x);
    }
    Link(count);
    Gather(count);
  }

  [[nodiscard]] bool Empty() const { return corner_.empty(); }
  [[nodiscard]] size_t FaceCount() const { return faces_.size(); }
  [[nodiscard]] const std::vector<Stop>& Stops() const { return stops_; }
  [[nodiscard]] Place Corner(std::uint32_t v) const {
    return {verts_[size_t{v} * 3], verts_[size_t{v} * 3 + 1], verts_[size_t{v} * 3 + 2]};
  }

  /// Cuts every face along the lines where water parts, so all of a strip ends in one place. \p targets part water too:
  /// what joins a ditch above one passes it, what joins below doesn't.
  void Cut(const std::vector<Target>& targets) {
    targets_ = targets;
    std::vector<std::pair<std::uint32_t, double>> cuts;
    for (std::uint32_t h = 0; h < corner_.size(); ++h) {
      const double s = across_[h];
      if (!faces_[h / 3].level && across_[Prev(h)] < s - kTouch && s + kTouch < across_[Next(h)])
        Climb(h / 3, s, &cuts);
    }
    const auto part = [&](std::uint32_t h, double t) {
      Climb(h / 3, At(h, t), &cuts);
      Climb(twin_[h] / 3, At(twin_[h], 1.0 - t), &cuts);
    };
    for (const Target& target : targets_)
      if (target.edge != kNowhere)
        part(target.edge, target.t);
    for (std::uint32_t h = 0; h < corner_.size(); ++h) {
      if (!IsDitch(h) || h > twin_[h] || !LevelSide(h))
        continue;
      const double t = Parting(h);
      if (t > 1.0e-9 && t < 1.0 - 1.0e-9)
        part(h, t);
    }
    std::sort(cuts.begin(), cuts.end());
    firstStrip_.assign(faces_.size() + 1, 0);
    low_.clear();
    size_t c = 0;
    for (std::uint32_t f = 0; f < faces_.size(); ++f) {
      firstStrip_[f] = static_cast<std::uint32_t>(low_.size());
      double last = -std::numeric_limits<double>::infinity();
      low_.push_back(last);
      for (; c < cuts.size() && cuts[c].first == f; ++c)
        if (cuts[c].second > last + kTouch)
          low_.push_back(last = cuts[c].second);
    }
    firstStrip_[faces_.size()] = static_cast<std::uint32_t>(low_.size());
    stripStop_.assign(low_.size(), -1);
    cornerStop_.assign(verts_.size() / 3, -1);
    stops_.clear();
    ids_.clear();
  }

  /// Every face, in parts where its water parts; a face's pieces run from low \c s to high. Needs \ref Cut.
  std::vector<Piece> Pieces() {
    std::vector<Piece> out;
    for (std::uint32_t f = 0; f < faces_.size(); ++f) {
      if (faces_[f].level) {
        out.push_back({f, 0.0, 0.0, IdOf(StopLevel(f).stop)});
        continue;
      }
      const double s0 = across_[size_t{f} * 3], s1 = across_[size_t{f} * 3 + 1], s2 = across_[size_t{f} * 3 + 2];
      const double lo = std::min({s0, s1, s2}), hi = std::max({s0, s1, s2});
      const size_t before = out.size();
      for (std::uint32_t i = firstStrip_[f]; i < firstStrip_[f + 1]; ++i) {
        const double a = std::max(lo, low_[i]), b = std::min(hi, i + 1 < firstStrip_[f + 1] ? low_[i + 1] : hi);
        if (b - a <= 2.0 * kTouch)
          continue;
        const int id = Resolve({Water::InFace, f, 0.5 * (a + b), {}});
        if (out.size() > before && out.back().id == id)
          out.back().hi = b;
        else
          out.push_back({f, out.size() > before ? out.back().hi : lo, b, id});
      }
      if (out.size() > before)
        out.back().hi = hi;
    }
    return out;
  }

  /// The corners of \p p, in order.
  [[nodiscard]] std::vector<Place> Outline(const Piece& p) const {
    std::vector<Place> out;
    for (std::uint32_t h = p.face * 3; h < p.face * 3 + 3; ++h) {
      const Place a = Corner(corner_[h]), b = Corner(corner_[Next(h)]);
      if (faces_[p.face].level) {
        out.push_back(a);
        continue;
      }
      const double sa = across_[h], sb = across_[Next(h)];
      if (sa >= p.lo && sa <= p.hi)
        out.push_back(a);
      for (const double s : {sa < sb ? p.lo : p.hi, sa < sb ? p.hi : p.lo})
        if ((sa < s && s < sb) || (sb < s && s < sa))
          out.push_back(Between(a, b, (s - sa) / (sb - sa)));
    }
    return out;
  }

  /// The lines between pieces whose \p group differs, and the surface's border where \p border(group) says so: two ends
  /// (x, y, z) to a line.
  template <typename Group, typename Border>
  [[nodiscard]] std::vector<double> Limits(const std::vector<Piece>& pieces, Group group, Border border) const {
    std::vector<double> out;
    const auto add = [&out](const Place& a, const Place& b) { out.insert(out.end(), {a.x, a.y, a.z, b.x, b.y, b.z}); };
    std::vector<size_t> first(faces_.size() + 1, pieces.size());
    for (size_t i = pieces.size(); i-- > 0;)
      first[pieces[i].face] = i;
    for (size_t f = faces_.size(); f-- > 0;)
      first[f] = std::min(first[f], first[f + 1]);
    struct Part {
      double from, to;  // shares of the way along the side
      int group;
    };
    const auto along = [&](std::uint32_t h) {
      std::vector<Part> parts;
      const double sa = across_[h], sb = across_[Next(h)];
      for (size_t i = first[h / 3]; i < first[h / 3 + 1]; ++i) {
        const Piece& p = pieces[i];
        double from = 0.0, to = 1.0;
        if (!faces_[h / 3].level) {
          if (std::fabs(sb - sa) <= kTouch) {  // the water runs along this side
            if (sa < p.lo - kTouch || sa > p.hi + kTouch || !parts.empty())
              continue;
          } else {
            from = std::clamp(((sa < sb ? p.lo : p.hi) - sa) / (sb - sa), 0.0, 1.0);
            to = std::clamp(((sa < sb ? p.hi : p.lo) - sa) / (sb - sa), 0.0, 1.0);
          }
        }
        if (to > from)
          parts.push_back({from, to, group(p.id)});
      }
      if (parts.size() > 1 && parts.front().from > parts.back().from)
        std::reverse(parts.begin(), parts.end());
      return parts;
    };
    for (std::uint32_t h = 0; h < corner_.size(); ++h) {
      const Place a = Corner(corner_[h]), b = Corner(corner_[Next(h)]);
      if (twin_[h] == kNowhere) {
        for (const Part& p : along(h))
          if (border(p.group))
            add(Between(a, b, p.from), Between(a, b, p.to));
      } else if (h < twin_[h]) {
        const std::vector<Part> mine = along(h), theirs = along(twin_[h]);
        for (const Part& p : mine)
          for (const Part& q : theirs) {
            const double from = std::max(p.from, 1.0 - q.to), to = std::min(p.to, 1.0 - q.from);
            if (p.group != q.group && to - from > 1.0e-12)
              add(Between(a, b, from), Between(a, b, to));
          }
      }
    }
    for (size_t i = 1; i < pieces.size(); ++i) {
      if (pieces[i].face != pieces[i - 1].face || group(pieces[i].id) == group(pieces[i - 1].id))
        continue;
      std::vector<Place> ends;
      const double s = pieces[i].lo;
      for (std::uint32_t h = pieces[i].face * 3; h < pieces[i].face * 3 + 3; ++h) {
        const double sa = across_[h], sb = across_[Next(h)];
        if (sa == s)
          ends.push_back(Corner(corner_[h]));
        else if ((sa < s && s < sb) || (sb < s && s < sa))
          ends.push_back(Between(Corner(corner_[h]), Corner(corner_[Next(h)]), (s - sa) / (sb - sa)));
      }
      if (ends.size() == 2)
        add(ends[0], ends[1]);
    }
    return out;
  }

  /// Where water put down at (x, y) starts; empty when off the surface. A ridge starts it down both sides, steeper first.
  /// \p ditch is set when the spot is in a ditch.
  std::vector<Water> Start(double x, double y, Place* place, Target* ditch) const {
    std::uint32_t face = kNowhere, edge = kNowhere;
    double best = -std::numeric_limits<double>::infinity(), share = 0.0;
    for (std::uint32_t f = 0; f < faces_.size(); ++f) {
      double least = std::numeric_limits<double>::infinity(), t = 0.0;
      std::uint32_t side = kNowhere;
      for (std::uint32_t h = f * 3; h < f * 3 + 3; ++h) {
        const Place a = Corner(corner_[h]), b = Corner(corner_[Next(h)]);
        const double length = std::hypot(b.x - a.x, b.y - a.y);
        const double inside = TwiceArea(a, b, {x, y, 0.0}) / length;
        if (inside < least) {
          least = inside;
          side = h;
          t = ((x - a.x) * (b.x - a.x) + (y - a.y) * (b.y - a.y)) / (length * length);
        }
      }
      if (least > best) {
        best = least;
        face = f;
        edge = side;
        share = t;
      }
    }
    if (face == kNowhere || best < -1.0e-7)
      return {};
    for (std::uint32_t h = face * 3; h < face * 3 + 3; ++h) {
      const Place c = Corner(corner_[h]);
      if (std::hypot(x - c.x, y - c.y) > kPicked)
        continue;
      *place = c;
      if (DitchEndsAt(corner_[h]))
        ditch->corner = corner_[h];
      return {{Water::AtCorner, corner_[h], 0.0, {}}};
    }
    const Place a = Corner(corner_[edge]), b = Corner(corner_[Next(edge)]), c = Corner(corner_[Prev(edge)]);
    if (best <= kPicked) {
      share = std::clamp(share, 0.0, 1.0);
      *place = Between(a, b, share);
      const std::uint32_t other = twin_[edge];
      std::vector<std::pair<double, Water>> ways;
      if (Falls(edge) < 0.0)
        ways.push_back({faces_[edge / 3].grade, {Water::InFace, edge / 3, At(edge, share), {}}});
      if (other != kNowhere && Falls(other) < 0.0)
        ways.push_back({faces_[other / 3].grade, {Water::InFace, other / 3, At(other, 1.0 - share), {}}});
      std::stable_sort(ways.begin(), ways.end(), [](const auto& p, const auto& q) { return p.first > q.first; });
      std::vector<Water> out;
      for (const auto& w : ways)
        out.push_back(w.second);
      if (!out.empty())
        return out;
      if (IsDitch(edge) && !Pond(edge))
        *ditch = {kNowhere, std::min(edge, other), edge < other ? share : 1.0 - share};
      if (faces_[edge / 3].level)
        return {StopLevel(edge / 3)};
      if (other == kNowhere && !(Falls(edge) > 0.0))  // runs along the border
        return {{Water::AtCorner, corner_[a.z < b.z ? edge : Next(edge)], 0.0, {}}};
      return {Cross(edge, share)};
    }
    const double twice = TwiceArea(a, b, c), wb = TwiceArea(a, {x, y, 0.0}, c) / twice, wc = TwiceArea(a, b, {x, y, 0.0}) / twice;
    *place = {x, y, a.z + wb * (b.z - a.z) + wc * (c.z - a.z)};
    const Face& f = faces_[face];
    if (f.level)
      return {StopLevel(face)};
    return {{Water::InFace, face, across_[edge] + f.dx * (y - a.y) - f.dy * (x - a.x), {}}};
  }

  /// Moves water on to the next face, corner or stop. \p at collects the places it reaches. \p ditch, if given, becomes the
  /// place where it joins a ditch, if it does.
  Water Step(const Water& water, std::vector<Place>* at, Target* ditch) const {
    std::uint32_t exit = kNowhere;
    double t = 0.0;
    const Water next = water.where == Water::AtCorner ? FromCorner(water.at) : FromFace(water.at, water.s, &exit, &t);
    if (exit != kNowhere)
      at->push_back(Between(Corner(corner_[exit]), Corner(corner_[Next(exit)]), t));
    if (next.where != Water::AtCorner)
      return next;
    if (ditch && exit != kNowhere && !Pond(exit))
      *ditch = {kNowhere, std::min(exit, twin_[exit]), exit < twin_[exit] ? t : 1.0 - t};
    else
      at->push_back(Corner(next.at));
    if (ditch && exit == kNowhere && DitchEndsAt(next.at))
      ditch->corner = next.at;
    return next;
  }

  /// One place that stands for a stop: the low corner, the lowest corner of a run of border, or the middle of a level face.
  [[nodiscard]] Place Drain(const Stop& stop) const {
    if (stop.kind != Stop::Level)
      return Corner(stop.kind == Stop::Border ? runLow_.at(stop.at) : stop.at);
    const Place a = Corner(corner_[size_t{stop.at} * 3]), b = Corner(corner_[size_t{stop.at} * 3 + 1]),
                c = Corner(corner_[size_t{stop.at} * 3 + 2]);
    return {(a.x + b.x + c.x) / 3.0, (a.y + b.y + c.y) / 3.0, (a.z + b.z + c.z) / 3.0};
  }

private:
  const std::vector<double>& verts_;
  std::vector<std::uint32_t> corner_;  ///< Half-edge h runs from corner_[h] to corner_[Next(h)], its face on the left.
  std::vector<std::uint32_t> twin_;    ///< The same side seen from the face across it, or kNowhere on the border.
  std::vector<Face> faces_;
  /// Each corner's distance to the left of its face's flow. Water keeps its s all the way across a face, and leaves over
  /// the sides along which s grows.
  std::vector<double> across_;
  std::vector<std::uint32_t> around_, firstAround_;  ///< The half-edges that start at each corner.
  std::vector<char> onBorder_;
  std::vector<std::uint32_t> run_;  ///< Per half-edge: the run of border that water leaves over, or kNowhere.
  std::map<std::uint32_t, std::uint32_t> runLow_;
  std::vector<std::uint32_t> level_;  ///< Per face: joined level faces share a root.
  std::vector<std::uint32_t> pond_;   ///< Per corner: low corners joined by level sides share a root.
  std::vector<double> toOut_;        ///< Per corner: how far along level sides to one with a way out. 0: it has one itself.
  std::vector<std::uint32_t> onto_;  ///< Per corner without a way down: the next one on the way out, or kNowhere.
  std::vector<Target> targets_;
  std::vector<std::uint32_t> firstStrip_;
  std::vector<double> low_;  ///< The low s of each strip.
  std::vector<int> stripStop_, cornerStop_;
  std::vector<Stop> stops_;
  std::map<Stop, int> ids_;

  static std::uint32_t Next(std::uint32_t h) { return h % 3 == 2 ? h - 2 : h + 1; }
  static std::uint32_t Prev(std::uint32_t h) { return h % 3 == 0 ? h + 2 : h - 1; }
  static std::uint32_t Root(std::vector<std::uint32_t>& parent, std::uint32_t i) {
    while (parent[i] != i)
      i = parent[i] = parent[parent[i]];
    return i;
  }
  static void Join(std::vector<std::uint32_t>& parent, std::uint32_t a, std::uint32_t b) {
    a = Root(parent, a);
    b = Root(parent, b);
    parent[std::max(a, b)] = std::min(a, b);
  }
  static void Flatten(std::vector<std::uint32_t>& parent) {
    for (std::uint32_t i = 0; i < parent.size(); ++i)
      parent[i] = parent[parent[i]];  // a root is always the lowest number, so it is flat already
  }

  /// More than 0: water in h's face leaves over side h. Less: it comes in over it. 0: it runs along it, or stands.
  [[nodiscard]] double Falls(std::uint32_t h) const {
    const double d = across_[Next(h)] - across_[h];
    return faces_[h / 3].level || std::fabs(d) <= kTouch ? 0.0 : d;
  }
  [[nodiscard]] double At(std::uint32_t h, double t) const { return across_[h] + t * (across_[Next(h)] - across_[h]); }
  [[nodiscard]] bool IsDitch(std::uint32_t h) const {
    const std::uint32_t g = twin_[h];
    return g != kNowhere && !faces_[h / 3].level && !faces_[g / 3].level && Falls(h) >= 0.0 && Falls(g) >= 0.0;
  }
  /// Whether the direction (dx, dy) from border corner \p v is off the surface.
  [[nodiscard]] bool PointsOff(std::uint32_t v, double dx, double dy) const {
    // Turning left from the side that leaves v to the side that arrives there goes over the surface.
    double leftOfOut = 0.0, leftOfBack = 0.0, ox = 0.0, oy = 0.0, bx = 0.0, by = 0.0;
    const Place here = Corner(v);
    for (std::uint32_t i = firstAround_[v]; i < firstAround_[v + 1]; ++i) {
      const std::uint32_t h = around_[i];
      if (twin_[h] == kNowhere) {
        const Place p = Corner(corner_[Next(h)]);
        ox = p.x - here.x, oy = p.y - here.y;
        leftOfOut = (ox * dy - oy * dx) / std::hypot(ox, oy);
      }
      if (twin_[Prev(h)] == kNowhere) {
        const Place p = Corner(corner_[Prev(h)]);
        bx = p.x - here.x, by = p.y - here.y;
        leftOfBack = (bx * dy - by * dx) / std::hypot(bx, by);
      }
    }
    if (ox * by - oy * bx > 0.0)
      return leftOfOut < -kTouch || leftOfBack > kTouch;
    return leftOfBack > kTouch && leftOfOut < -kTouch;
  }
  /// A ditch comes down to corner \p v and goes on. At a low spot or a pond it doesn't: water stands there.
  [[nodiscard]] bool DitchEndsAt(std::uint32_t v) const {
    if (std::isinf(toOut_[v]))
      return false;
    for (std::uint32_t i = firstAround_[v]; i < firstAround_[v + 1]; ++i) {
      const std::uint32_t h = around_[i];
      if (IsDitch(h) && (LevelSide(h) ? Parting(h) > 0.0 : Corner(corner_[Next(h)]).z > Corner(v).z))
        return true;
    }
    return false;
  }
  [[nodiscard]] bool Pond(std::uint32_t h) const { return LevelSide(h) && std::isnan(Parting(h)); }
  [[nodiscard]] bool LevelSide(std::uint32_t h) const { return Corner(corner_[h]).z == Corner(corner_[Next(h)]).z; }
  /// How far along the level ditch \p h its water parts: what joins before runs back to the start. NaN when it has no way out.
  [[nodiscard]] double Parting(std::uint32_t h) const {
    const std::uint32_t a = corner_[h], b = corner_[Next(h)];
    if (onto_[a] == b)
      return 0.0;
    if (onto_[b] == a)
      return 1.0;
    const double length = std::hypot(Corner(b).x - Corner(a).x, Corner(b).y - Corner(a).y);
    return 0.5 + 0.5 * (toOut_[b] - toOut_[a]) / length;  // neither: infinity less infinity
  }
  [[nodiscard]] Water StopLevel(std::uint32_t f) const { return {Water::Stopped, 0, 0.0, {Stop::Level, level_[f]}}; }

  void Link(size_t count) {
    std::vector<std::pair<std::uint64_t, std::uint32_t>> sides;
    sides.reserve(corner_.size());
    for (std::uint32_t h = 0; h < corner_.size(); ++h) {
      const std::uint32_t a = corner_[h], b = corner_[Next(h)];
      sides.push_back({(static_cast<std::uint64_t>(std::min(a, b)) << 32) | std::max(a, b), h});
    }
    std::sort(sides.begin(), sides.end());
    twin_.assign(corner_.size(), kNowhere);
    for (size_t i = 1; i < sides.size(); ++i)
      if (sides[i].first == sides[i - 1].first && twin_[sides[i - 1].second] == kNowhere) {
        twin_[sides[i].second] = sides[i - 1].second;
        twin_[sides[i - 1].second] = sides[i].second;
      }
    firstAround_.assign(count + 1, 0);
    for (const std::uint32_t v : corner_)
      ++firstAround_[v + 1];
    std::partial_sum(firstAround_.begin(), firstAround_.end(), firstAround_.begin());
    around_.resize(corner_.size());
    std::vector<std::uint32_t> next(firstAround_.begin(), firstAround_.end() - 1);
    for (std::uint32_t h = 0; h < corner_.size(); ++h)
      around_[next[corner_[h]]++] = h;
    onBorder_.assign(count, 0);
    for (std::uint32_t h = 0; h < corner_.size(); ++h)
      if (twin_[h] == kNowhere)
        onBorder_[corner_[h]] = onBorder_[corner_[Next(h)]] = 1;
  }

  /// Joins up the stops that are one place: a run of border that water leaves over, level faces, and level ditches.
  void Gather(size_t count) {
    std::vector<std::uint32_t> parent(corner_.size());
    std::iota(parent.begin(), parent.end(), 0u);
    std::vector<std::uint32_t> leaving(count, kNowhere);
    for (std::uint32_t h = 0; h < corner_.size(); ++h) {
      if (twin_[h] != kNowhere || !(Falls(h) > 0.0))
        continue;
      for (const std::uint32_t v : {corner_[h], corner_[Next(h)]}) {
        if (leaving[v] == kNowhere)
          leaving[v] = h;
        else
          Join(parent, h, leaving[v]);
      }
    }
    Flatten(parent);
    run_.assign(corner_.size(), kNowhere);
    for (std::uint32_t h = 0; h < corner_.size(); ++h) {
      if (twin_[h] != kNowhere || !(Falls(h) > 0.0))
        continue;
      run_[h] = parent[h];
      for (const std::uint32_t v : {corner_[h], corner_[Next(h)]}) {
        const auto [it, isNew] = runLow_.emplace(run_[h], v);
        if (!isNew && Corner(v).z < Corner(it->second).z)
          it->second = v;
      }
    }
    level_.resize(faces_.size());
    std::iota(level_.begin(), level_.end(), 0u);
    for (std::uint32_t h = 0; h < corner_.size(); ++h)
      if (twin_[h] != kNowhere && faces_[h / 3].level && faces_[twin_[h] / 3].level)
        Join(level_, h / 3, twin_[h] / 3);
    Flatten(level_);
    pond_.resize(count);
    std::iota(pond_.begin(), pond_.end(), 0u);
    onto_.assign(count, kNowhere);
    toOut_.assign(count, 0.0);
    for (const std::uint32_t v : corner_) {
      const Water w = FromCorner(v);
      if (w.where == Water::Stopped && w.stop.kind == Stop::Low)
        toOut_[v] = std::numeric_limits<double>::infinity();
    }
    // Shortest ways along level sides, from every corner that has a way out to those that haven't.
    std::set<std::pair<double, std::uint32_t>> reached;
    for (const std::uint32_t v : corner_)
      if (toOut_[v] == 0.0)
        reached.insert({0.0, v});
    while (!reached.empty()) {
      const std::uint32_t v = reached.begin()->second;
      reached.erase(reached.begin());
      for (std::uint32_t i = firstAround_[v]; i < firstAround_[v + 1]; ++i)
        for (const std::uint32_t w : {corner_[Next(around_[i])], corner_[Prev(around_[i])]}) {
          const Place p = Corner(v), q = Corner(w);
          const double far = toOut_[v] + std::hypot(q.x - p.x, q.y - p.y);
          if (p.z != q.z || far >= toOut_[w])
            continue;
          reached.erase({toOut_[w], w});
          reached.insert({toOut_[w] = far, w});
          onto_[w] = v;
        }
    }
    for (std::uint32_t h = 0; h < corner_.size(); ++h)
      if (std::isinf(toOut_[corner_[h]]) && std::isinf(toOut_[corner_[Next(h)]]) && LevelSide(h))
        Join(pond_, corner_[h], corner_[Next(h)]);
    Flatten(pond_);
  }

  int IdOf(const Stop& stop) {
    const auto [it, isNew] = ids_.emplace(stop, static_cast<int>(stops_.size()));
    if (isNew)
      stops_.push_back(stop);
    return it->second;
  }

  /// The number of the stop where \p water ends up.
  int Resolve(Water water) {
    std::vector<std::uint32_t> strips, corners;
    int id = -1;
    // Water only ever goes down, so it can't come back to where it was; the limit is for damaged data.
    for (size_t steps = 0; id < 0; ++steps) {
      if (water.where == Water::Stopped) {
        id = IdOf(water.stop);
      } else if (steps > 4 * low_.size() + 64) {
        id = IdOf({Stop::Low, water.where == Water::AtCorner ? water.at : corner_[size_t{water.at} * 3]});
      } else if (water.where == Water::AtCorner) {
        id = cornerStop_[water.at];
        if (id < 0) {
          corners.push_back(water.at);
          water = FromCorner(water.at);
        }
      } else {
        bool certain = false;
        const std::uint32_t strip = StripAt(water.at, water.s, &certain);
        if (certain) {
          id = stripStop_[strip];
          strips.push_back(strip);
        }
        if (id < 0)
          water = FromFace(water.at, water.s);
      }
    }
    for (const std::uint32_t s : strips)
      stripStop_[s] = id;
    for (const std::uint32_t v : corners)
      cornerStop_[v] = id;
    return id;
  }

  /// The strip of face \p f that holds \p s; \p certain is false within a touch of a line where water parts.
  std::uint32_t StripAt(std::uint32_t f, double s, bool* certain) const {
    const auto begin = low_.begin() + firstStrip_[f], end = low_.begin() + firstStrip_[f + 1];
    const auto it = std::upper_bound(begin, end, s);
    *certain = (it == end || *it - s > kTouch) && s - *(it - 1) > kTouch;
    return static_cast<std::uint32_t>(it - 1 - low_.begin());
  }

  /// Follows the line of steepest climb from \p s in face \p f, until it meets a ridge, a corner or the border.
  void Climb(std::uint32_t f, double s, std::vector<std::pair<std::uint32_t, double>>* cuts) const {
    for (size_t steps = 0; steps < 4 * faces_.size() + 64; ++steps) {
      cuts->push_back({f, s});
      std::uint32_t top = kNowhere;
      for (std::uint32_t h = f * 3; h < f * 3 + 3; ++h)
        if (across_[Next(h)] < s - kTouch && s + kTouch < across_[h])
          top = h;
      if (top == kNowhere || twin_[top] == kNowhere || !(Falls(twin_[top]) > 0.0))
        return;
      const double t = (s - across_[top]) / (across_[Next(top)] - across_[top]);
      f = twin_[top] / 3;
      s = At(twin_[top], 1.0 - t);
    }
  }

  /// Water that leaves its face over side \p h, a share \p t of the way along.
  [[nodiscard]] Water Cross(std::uint32_t h, double t) const {
    const std::uint32_t g = twin_[h];
    if (g == kNowhere)
      return {Water::Stopped, 0, 0.0, {Stop::Border, run_[h]}};
    if (faces_[g / 3].level)
      return StopLevel(g / 3);
    if (Falls(g) < 0.0)
      return {Water::InFace, g / 3, At(g, 1.0 - t), {}};
    // A ditch: along the side to its lower end.
    const std::uint32_t a = corner_[h], b = corner_[Next(h)];
    const double za = Corner(a).z, zb = Corner(b).z, parting = za == zb ? Parting(h) : 0.0;
    const bool toA = za == zb ? !(t > parting) : za < zb;  // in a pond, either end
    for (const Target& target : targets_) {
      if (target.edge != std::min(h, g))
        continue;
      const double ahead = (h < g ? target.t : 1.0 - target.t) - t;  // the outlet lies this much further on, toward b
      if (toA ? ahead <= 1.0e-12 : ahead >= -1.0e-12)
        return {Water::Stopped, 0, 0.0, {Stop::Outlet, 0}};
    }
    return {Water::AtCorner, toA ? a : b, 0.0, {}};
  }

  /// Water on the line \p s of face \p f. \p exit and \p share, if given, say where it leaves over a side.
  Water FromFace(std::uint32_t f, double s, std::uint32_t* exit = nullptr, double* share = nullptr) const {
    std::uint32_t nearest = f * 3;
    for (std::uint32_t h = f * 3; h < f * 3 + 3; ++h) {
      if (std::fabs(across_[h] - s) < std::fabs(across_[nearest] - s))
        nearest = h;
      if (!(Falls(h) > 0.0) || s <= across_[h] + kTouch || s >= across_[Next(h)] - kTouch)
        continue;
      const double t = (s - across_[h]) / (across_[Next(h)] - across_[h]);
      if (exit) {
        *exit = h;
        *share = t;
      }
      return Cross(h, t);
    }
    return {Water::AtCorner, corner_[nearest], 0.0, {}};
  }

  /// Water at corner \p v takes the steepest way down.
  [[nodiscard]] Water FromCorner(std::uint32_t v) const {
    for (const Target& target : targets_)
      if (target.corner == v)
        return {Water::Stopped, 0, 0.0, {Stop::Outlet, 0}};
    const Place here = Corner(v);
    const Water off{Water::Stopped, 0, 0.0, {Stop::BorderCorner, v}};
    Water best = onBorder_[v] ? off : Water{Water::Stopped, 0, 0.0, {Stop::Low, pond_[v]}};
    double steepest = 0.0;
    const auto offer = [&](double grade, const Water& way) {
      if (grade > steepest) {
        steepest = grade;
        best = way;
      }
    };
    for (std::uint32_t i = firstAround_[v]; i < firstAround_[v + 1]; ++i) {
      const std::uint32_t h = around_[i], back = Prev(h);
      for (const std::uint32_t w : {corner_[Next(h)], corner_[back]}) {
        const Place there = Corner(w);
        offer((here.z - there.z) / std::hypot(there.x - here.x, there.y - here.y), {Water::AtCorner, w, 0.0, {}});
      }
      const Face& f = faces_[h / 3];
      if (f.level) {
        if (steepest == 0.0 && !onBorder_[v])
          best = StopLevel(h / 3);
        continue;
      }
      const double s = across_[h];
      if (across_[Next(h)] < s - kTouch && s + kTouch < across_[back])
        offer(f.grade, {Water::InFace, h / 3, s, {}});
      if ((twin_[h] == kNowhere || twin_[back] == kNowhere) && PointsOff(v, f.dx, f.dy))
        offer(f.grade, off);
    }
    if (best.where == Water::Stopped && best.stop.kind == Stop::Low && onto_[v] != kNowhere)
      best = {Water::AtCorner, onto_[v], 0.0, {}};
    // Along a side the water goes by any outlet on it.
    for (const Target& target : targets_)
      if (best.where == Water::AtCorner && target.edge != kNowhere) {
        const std::uint32_t a = corner_[target.edge], b = corner_[Next(target.edge)];
        if ((a == v && b == best.at) || (b == v && a == best.at))
          return {Water::Stopped, 0, 0.0, {Stop::Outlet, 0}};
      }
    return best;
  }
};

DrainKind KindOf(const Stop& stop) {
  return stop.kind == Stop::Low ? DrainKind::Depression : stop.kind == Stop::Level ? DrainKind::Flat : DrainKind::Boundary;
}

/// Joins two-ended lines into rings of places. A ring's last place joins back to its first.
std::vector<std::vector<double>> Rings(const std::vector<double>& lines) {
  constexpr double kSame = 1.0e-6;
  const size_t count = lines.size() / 3;
  std::vector<size_t> order(count), node(count, count);
  std::iota(order.begin(), order.end(), size_t{0});
  std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return lines[a * 3] < lines[b * 3]; });
  std::vector<std::vector<size_t>> ends;  // the line ends that meet at each node
  for (size_t i = 0; i < count; ++i) {
    if (node[order[i]] != count)
      continue;
    ends.emplace_back();
    for (size_t j = i; j < count && lines[order[j] * 3] - lines[order[i] * 3] <= kSame; ++j)
      if (node[order[j]] == count && std::fabs(lines[order[j] * 3 + 1] - lines[order[i] * 3 + 1]) <= kSame) {
        node[order[j]] = ends.size() - 1;
        ends.back().push_back(order[j]);
      }
  }
  std::vector<char> used(count / 2, 0);
  std::vector<std::vector<double>> rings;
  for (size_t first = 0; first < count / 2; ++first) {
    if (used[first])
      continue;
    std::vector<double> ring;
    for (size_t end = first * 2;;) {
      used[end / 2] = 1;
      for (size_t k = 0; k < 3; ++k)
        ring.push_back(lines[end * 3 + k]);
      const std::vector<size_t>& here = ends[node[end ^ size_t{1}]];
      const auto next = std::find_if(here.begin(), here.end(), [&](size_t e) { return !used[e / 2]; });
      if (next == here.end())
        break;
      end = *next;
    }
    rings.push_back(std::move(ring));
  }
  return rings;
}

}  // namespace

WatershedResult ComputeWatershed(const std::vector<double>& vertsXyz, const std::vector<std::uint32_t>& indices) {
  WatershedResult r;
  Flow flow(vertsXyz, indices);
  if (flow.Empty()) {
    r.error = "null TIN";
    return r;
  }
  flow.Cut({});
  const std::vector<Flow::Piece> pieces = flow.Pieces();
  for (const Stop& stop : flow.Stops()) {
    const Place at = flow.Drain(stop);
    WatershedBasin b;
    b.id = static_cast<int>(r.basins.size());
    b.drain = KindOf(stop);
    b.drainX = at.x;
    b.drainY = at.y;
    b.drainZ = at.z;
    r.basins.push_back(b);
  }
  for (const Flow::Piece& p : pieces) {
    const std::vector<Place> c = flow.Outline(p);
    for (size_t i = 1; i + 1 < c.size(); ++i)
      r.basins[static_cast<size_t>(p.id)].area2d += 0.5 * TwiceArea(c[0], c[i], c[i + 1]);
  }
  r.outlines = flow.Limits(pieces, [](int id) { return id; }, [](int) { return true; });
  r.ok = true;
  return r;
}

WaterDropResult ComputeWaterDrop(const std::vector<double>& vertsXyz, const std::vector<std::uint32_t>& indices, double x,
                                 double y) {
  WaterDropResult d;
  const Flow flow(vertsXyz, indices);
  if (flow.Empty())
    return d;
  d.ok = true;
  Place start;
  Target ditch;
  const std::vector<Water> starts = flow.Start(x, y, &start, &ditch);
  if (starts.empty()) {
    d.outside = true;
    return d;
  }
  std::vector<Place> path{start};
  Water water = starts.front();
  if (water.where == Water::AtCorner)
    path.push_back(flow.Corner(water.at));  // put down in a ditch, it goes along it first
  for (size_t steps = 0; water.where != Water::Stopped && steps < 16 * flow.FaceCount() + 64; ++steps)
    water = flow.Step(water, &path, nullptr);
  d.terminal = water.where == Water::Stopped ? KindOf(water.stop) : DrainKind::Depression;
  for (size_t i = 0; i < path.size(); ++i)
    if (i == 0 || path[i].x != path[i - 1].x || path[i].y != path[i - 1].y)
      d.pathXyz.insert(d.pathXyz.end(), {path[i].x, path[i].y, path[i].z});
  return d;
}

CatchmentResult ComputeCatchment(const std::vector<double>& vertsXyz, const std::vector<std::uint32_t>& indices, double x,
                                 double y) {
  CatchmentResult c;
  Flow flow(vertsXyz, indices);
  if (flow.Empty())
    return c;
  c.ok = true;
  Place outlet;
  Target ditch;
  const std::vector<Water> starts = flow.Start(x, y, &outlet, &ditch);
  if (starts.empty()) {
    c.outside = true;
    return c;
  }
  // The outlet is the picked spot if it is in a ditch, or else where water from it joins one: open ground has no catchment
  // of its own.
  std::vector<Target> targets;
  std::vector<Stop> stops;
  if (ditch.Set())
    targets.push_back(ditch);
  else
    for (size_t i = 0; i < starts.size(); ++i) {
      Water water = starts[i];
      std::vector<Place> path{outlet};
      ditch = {};
      for (size_t steps = 0; water.where != Water::Stopped && !ditch.Set() && steps < 16 * flow.FaceCount() + 64; ++steps)
        water = flow.Step(water, &path, &ditch);
      if (ditch.Set())
        targets.push_back(ditch);
      else
        stops.push_back(water.stop);
      if (i == 0 && starts.size() == 1)
        outlet = path.back();
    }
  c.inDitch = !targets.empty();
  c.outletX = outlet.x;
  c.outletY = outlet.y;
  c.outletZ = outlet.z;
  flow.Cut(targets);
  const std::vector<Flow::Piece> pieces = flow.Pieces();
  std::vector<int> in;
  for (const Stop& s : flow.Stops())
    in.push_back(s.kind == Stop::Outlet ||
                 std::any_of(stops.begin(), stops.end(), [&](const Stop& w) { return w.kind == s.kind && w.at == s.at; }));
  c.minZ = c.maxZ = c.meanZ = outlet.z;
  double sumZ = 0.0;
  for (const Flow::Piece& p : pieces) {
    if (!in[static_cast<size_t>(p.id)])
      continue;
    const std::vector<Place> q = flow.Outline(p);
    for (const Place& at : q) {
      c.minZ = std::min(c.minZ, at.z);
      c.maxZ = std::max(c.maxZ, at.z);
    }
    for (size_t i = 1; i + 1 < q.size(); ++i) {
      const double area = 0.5 * TwiceArea(q[0], q[i], q[i + 1]);
      c.area2d += area;
      sumZ += area * (q[0].z + q[i].z + q[i + 1].z) / 3.0;
    }
  }
  if (c.area2d > 0.0)
    c.meanZ = sumZ / c.area2d;
  c.rings = Rings(flow.Limits(pieces, [&in](int id) { return in[static_cast<size_t>(id)]; }, [](int inside) { return inside != 0; }));
  return c;
}

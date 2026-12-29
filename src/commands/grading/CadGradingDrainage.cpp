// Issue #1784 / ADR-0020: Grading Optimization level C regrades each Auto infill point by point so every point drains.
//
// It runs on top of a level B answer. The answer's trial gives each infill its boundary and the surface the solve
// starts from. The points are the boundary's vertices (with the ends of its edge outlets inserted), the drains and
// shed points on it, its spots, and a grid at the chosen spacing. They are triangulated once, and the drainage solve
// (terrain/gradingdrainage) chooses their elevations. The boundary moves only when it is the infill's own line, and a
// locked vertex never does. The group's net is then made to meet the target by re-solving with a corrected share.
// Every result is checked on the surface it really builds: water from each boundary and interior point is traced downhill.

#include "CadCommandsInternal.hpp"
#include "grading/CadGradingPlanInternal.hpp"
#include "surface/CadSurfaceInternal.hpp"

#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Terrain/gradingdrainage.hpp>
#include <GoSurvey/Terrain/surfacequery.hpp>
#include <GoSurvey/Terrain/surfacevolume.hpp>
#include <GoSurvey/Terrain/tinbuild.hpp>
#include <GoSurvey/Terrain/watershed.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace grading_drainage_detail {

using GoSurvey::Terrain::DrainageGradingResult;
using GoSurvey::Terrain::DrainageGradingSettings;
using GoSurvey::Terrain::DrainageLinearRule;
using GoSurvey::Terrain::DrainageNode;

constexpr double kSameFt = 1e-6;       ///< two points closer than this are one
constexpr double kMaxPoints = 20000;   ///< more points than this is a spacing too fine to solve in a moment
constexpr int kNetRounds = 4;          ///< re-solves to bring the group's net onto the target
constexpr double kValleyCells = 4.0;     ///< a flow path is a valley once this many grid cells drain through it,
constexpr double kValleyShare = 0.1;     ///< and this share of the member's area
constexpr double kShortestLine = 2.0;    ///< ridge and valley lines shorter than this many spacings are left out
constexpr double kFlatShare = 0.5;       ///< every triangle falls at least this share of the valley grade

/// The plan length of polyline \p xyz (stride 3).
double PlanLength(const std::vector<double>& xyz) {
  double length = 0.0;
  for (size_t v = 3; v + 2 < xyz.size(); v += 3) length += std::hypot(xyz[v] - xyz[v - 3], xyz[v + 1] - xyz[v - 2]);
  return length;
}

/// Distance in plan from (px, py) to segment a-b, and in \p t how far along it the nearest point is (0 to 1).
double SegmentDistance(double px, double py, double ax, double ay, double bx, double by, double* t) {
  const double dx = bx - ax, dy = by - ay, len2 = dx * dx + dy * dy;
  double s = len2 > 0.0 ? ((px - ax) * dx + (py - ay) * dy) / len2 : 0.0;
  s = std::clamp(s, 0.0, 1.0);
  if (t) *t = s;
  return std::hypot(px - (ax + s * dx), py - (ay + s * dy));
}

/// Points bucketed by plan cell, to find the ones near a place without looking at all of them.
class PointBuckets {
 public:
  explicit PointBuckets(double cell) : cell_(cell > 0.0 ? cell : 1.0) {}
  void add(double x, double y, int id) { buckets_[key(cellOf(x), cellOf(y))].push_back({x, y, id}); }
  /// The id of the nearest point within \p r of (x, y), or -1.
  [[nodiscard]] int nearest(double x, double y, double r) const {
    int best = -1;
    double bestD = r;
    const long long cx = cellOf(x), cy = cellOf(y);
    const long long reach = static_cast<long long>(std::ceil(r / cell_));
    for (long long i = cx - reach; i <= cx + reach; ++i)
      for (long long j = cy - reach; j <= cy + reach; ++j) {
        const auto it = buckets_.find(key(i, j));
        if (it == buckets_.end()) continue;
        for (const Entry& e : it->second)
          if (const double d = std::hypot(e.x - x, e.y - y); d <= bestD) bestD = d, best = e.id;
      }
    return best;
  }

 private:
  struct Entry {
    double x, y;
    int id;
  };
  [[nodiscard]] long long cellOf(double v) const { return static_cast<long long>(std::floor(v / cell_)); }
  static long long key(long long i, long long j) { return i * 73856093LL ^ j * 19349663LL; }
  double cell_;
  std::unordered_map<long long, std::vector<Entry>> buckets_;
};

/// An interior point before triangulation.
struct Inner {
  double x = 0.0, y = 0.0;
  bool outlet = false;
  const CadDrain* drain = nullptr;
};

/// One infill being regraded.
struct Work {
  size_t member = 0;
  std::vector<double> ring;  ///< drawing-local XYZ, edge outlet ends inserted
  bool ringFree = false;
  std::vector<DrainageNode> nodes;
  std::vector<std::uint32_t> tris;
  std::vector<int> ringVertex;  ///< per node: the ring vertex it is, or -1 for an interior point
  std::vector<DrainageLinearRule> rules;
  DrainageGradingSettings settings;
  double areaFt2 = 0.0;
  DrainageGradingResult result;
};

/// Inserts (x, y) into \p ring on the edge it lies on, unless a vertex is already there.
void InsertOnRing(std::vector<double>& ring, double x, double y) {
  const size_t n = ring.size() / 3;
  for (size_t v = 0; v < n; ++v)
    if (std::hypot(ring[v * 3] - x, ring[v * 3 + 1] - y) <= kTinPlanEpsilon) return;
  for (size_t i = 0; i < n; ++i) {
    const size_t j = (i + 1) % n;
    double t = 0.0;
    if (SegmentDistance(x, y, ring[i * 3], ring[i * 3 + 1], ring[j * 3], ring[j * 3 + 1], &t) > kTinPlanEpsilon ||
        t <= 0.0 || t >= 1.0)
      continue;
    const double z = ring[i * 3 + 2] + t * (ring[j * 3 + 2] - ring[i * 3 + 2]);
    ring.insert(ring.begin() + static_cast<std::ptrdiff_t>((i + 1) * 3), {x, y, z});
    return;
  }
}

/// The corners of the triangle of \p w under (x, y), weighted by barycentric share; empty when none is.
std::vector<std::pair<int, double>> PointTerms(const Work& w, double x, double y) {
  for (size_t t = 0; t + 2 < w.tris.size(); t += 3) {
    const auto& a = w.nodes[w.tris[t]];
    const auto& b = w.nodes[w.tris[t + 1]];
    const auto& c = w.nodes[w.tris[t + 2]];
    const double det = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
    if (std::abs(det) < 1e-12) continue;
    const double l1 = ((b.y - c.y) * (x - c.x) + (c.x - b.x) * (y - c.y)) / det;
    const double l2 = ((c.y - a.y) * (x - c.x) + (a.x - c.x) * (y - c.y)) / det;
    const double l3 = 1.0 - l1 - l2;
    if (l1 < -1e-9 || l2 < -1e-9 || l3 < -1e-9) continue;
    return {{static_cast<int>(w.tris[t]), l1}, {static_cast<int>(w.tris[t + 1]), l2}, {static_cast<int>(w.tris[t + 2]), l3}};
  }
  return {};
}

/// Sets up member \p m of \p trial for the solve: its points, triangles, bounds and rules. False, with why, when it
/// cannot be.
bool BuildWork(const GradingOptimizationPlan& plan, const MoveTrial& trial, const ISurfaceQuery& start,
               const ISurfaceQuery& ground, size_t m, const CadGradingOptimizeSettings& options, Work* w,
               std::string* why) {
  const CadGradingGroupMember& member = trial.members[m];
  const std::string& name = plan.memberNames[m];
  if (!member.strips || member.strips->size() != 1) {
    *why = "\"" + name + "\" has more than one boundary ring";
    return false;
  }
  w->member = m;
  w->ring = member.strips->front();
  w->ringFree = plan.ringLine[m] != 0;
  std::vector<std::array<double, 4>> edgeOutlets;
  std::vector<std::array<double, 2>> shedPoints;
  for (const auto& o : member.outlets) {
    if (o[0] == o[2] && o[1] == o[3]) {
      shedPoints.push_back({o[0], o[1]});
      InsertOnRing(w->ring, o[0], o[1]);  // a shed point on the edge is a ring vertex; inside, it is left alone
      continue;
    }
    edgeOutlets.push_back(o);
    InsertOnRing(w->ring, o[0], o[1]);
    InsertOnRing(w->ring, o[2], o[3]);
  }
  for (const CadDrain& drain : plan.drains) InsertOnRing(w->ring, drain.x, drain.y);
  CadGradingGroupMember shape;
  shape.infill = true;
  shape.strips = std::make_shared<const std::vector<std::vector<double>>>(std::vector<std::vector<double>>{w->ring});
  const size_t ringCount = w->ring.size() / 3;
  const auto nearRing = [&](double x, double y, double r) {
    for (size_t i = 0; i < ringCount; ++i) {
      const size_t j = (i + 1) % ringCount;
      if (SegmentDistance(x, y, w->ring[i * 3], w->ring[i * 3 + 1], w->ring[j * 3], w->ring[j * 3 + 1], nullptr) <= r)
        return true;
    }
    return false;
  };

  // Interior points: drains, shed points and spots first, then the grid where none of them already stands.
  const double spacing = options.drainageSpacingFt;
  std::vector<Inner> inner;
  PointBuckets placed(spacing);
  const auto place = [&](const Inner& p) {
    placed.add(p.x, p.y, static_cast<int>(inner.size()));
    inner.push_back(p);
  };
  for (const CadDrain& d : plan.drains) {
    const bool interior = GradingMemberContainsSpot(shape, d.x, d.y);
    if (!interior && !nearRing(d.x, d.y, kSameFt)) continue;
    if (interior) place({d.x, d.y, true, &d});
    // The sump's rim points, where the build would add them, so the surface is solved on the points it is built on.
    if (d.sumpDepthFt <= 0.0 || d.sumpRadiusFt <= 0.0) continue;
    const double turn = 2.0 * std::acos(-1.0) / kGradingSumpRimPoints;
    for (int k = 0; k < kGradingSumpRimPoints; ++k) {
      const double x = d.x + d.sumpRadiusFt * std::cos(k * turn), y = d.y + d.sumpRadiusFt * std::sin(k * turn);
      if (GradingMemberContainsSpot(shape, x, y) && placed.nearest(x, y, kTinPlanEpsilon) < 0) place({x, y});
    }
  }
  for (const auto& s : shedPoints)
    if (GradingMemberContainsSpot(shape, s[0], s[1]) && placed.nearest(s[0], s[1], kTinPlanEpsilon) < 0)
      place({s[0], s[1], true, nullptr});
  if (member.spots)
    for (size_t i = 0; i + 2 < member.spots->size(); i += 3) {
      const double x = (*member.spots)[i], y = (*member.spots)[i + 1];
      if (GradingMemberContainsSpot(shape, x, y) && placed.nearest(x, y, kTinPlanEpsilon) < 0) place({x, y});
    }
  double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
  for (size_t v = 0; v < ringCount; ++v) {
    x0 = std::min(x0, w->ring[v * 3]), x1 = std::max(x1, w->ring[v * 3]);
    y0 = std::min(y0, w->ring[v * 3 + 1]), y1 = std::max(y1, w->ring[v * 3 + 1]);
  }
  // A triangular lattice: unlike a square grid it has no four points on one circle, so it triangulates one way only and
  // the group builds the very triangles the solve shaped.
  const double rowStep = spacing * std::sqrt(3.0) / 2.0;
  if ((x1 - x0) / spacing * ((y1 - y0) / rowStep) > kMaxPoints) {
    *why = "a " + FormatLinear(spacing, 2) + " ft spacing puts too many points on \"" + name +
           "\"; use a larger Spacing";
    return false;
  }
  const size_t seeded = inner.size();
  for (long long row = static_cast<long long>(std::ceil(y0 / rowStep)); row * rowStep < y1; ++row) {
    const double gy = row * rowStep, shift = (row % 2 != 0) ? 0.5 * spacing : 0.0;
    for (double gx = std::ceil((x0 - shift) / spacing) * spacing + shift; gx < x1; gx += spacing) {
      if (!GradingMemberContainsSpot(shape, gx, gy) || nearRing(gx, gy, 0.25 * spacing)) continue;
      if (const int near = placed.nearest(gx, gy, 0.5 * spacing); near >= 0 && static_cast<size_t>(near) < seeded)
        continue;
      place({gx, gy});
    }
  }

  // Triangulate the boundary and the interior points as the group would, without sumps: they are cut afterwards.
  std::vector<double> spotXyz;
  for (const Inner& p : inner) {
    double z = 0.0;
    if (!start.elevationAt(p.x, p.y, &z)) {
      *why = "\"" + name + "\" has no grade at " + FormatLinear(p.x, 2) + ", " + FormatLinear(p.y, 2);
      return false;
    }
    spotXyz.insert(spotXyz.end(), {p.x, p.y, z});
  }
  shape.spots = std::make_shared<const std::vector<double>>(std::move(spotXyz));
  std::string buildWhy;
  const std::shared_ptr<CadTin> tin = BuildGradingGroupTin({shape}, {}, plan.originX, plan.originY, &buildWhy);
  if (!tin) {
    *why = "\"" + name + "\" could not be triangulated: " + buildWhy;
    return false;
  }

  PointBuckets ringAt(spacing), innerAt(spacing);
  for (size_t v = 0; v < ringCount; ++v) ringAt.add(w->ring[v * 3], w->ring[v * 3 + 1], static_cast<int>(v));
  for (size_t i = 0; i < inner.size(); ++i) innerAt.add(inner[i].x, inner[i].y, static_cast<int>(i));
  const auto locked = [&](double x, double y) {
    return std::any_of(plan.lockXy.begin(), plan.lockXy.end(),
                       [&](const auto& l) { return std::hypot(l[0] - x, l[1] - y) <= kSameFt; });
  };
  const auto onEdgeOutlet = [&](double x, double y) {
    return std::any_of(edgeOutlets.begin(), edgeOutlets.end(), [&](const auto& o) {
      return SegmentDistance(x, y, o[0], o[1], o[2], o[3], nullptr) <= kTinPlanEpsilon;
    }) || std::any_of(shedPoints.begin(), shedPoints.end(),
                      [&](const auto& s) { return std::hypot(s[0] - x, s[1] - y) <= kTinPlanEpsilon; });
  };
  const auto constrainRim = [](DrainageNode& node, const CadDrain& drain) {
    const double sump = drain.sumpDepthFt > 0.0 && drain.sumpRadiusFt > 0.0 ? drain.sumpDepthFt : 0.0;
    if (drain.rim == CadDrain::Rim::Fixed) node.low = node.high = drain.rimFt + sump;
    else if (drain.hasRange) node.low = drain.rimMinFt + sump, node.high = drain.rimMaxFt + sump;
  };
  const size_t n = tin->vertsXyz.size() / 3;
  w->nodes.resize(n);
  w->ringVertex.assign(n, -1);
  std::vector<bool> onGround(n, false);
  std::vector<const CadDrain*> nodeDrains(n, nullptr);
  for (size_t i = 0; i < n; ++i) {
    DrainageNode& node = w->nodes[i];
    node.x = tin->vertsXyz[i * 3], node.y = tin->vertsXyz[i * 3 + 1], node.z = tin->vertsXyz[i * 3 + 2];
    onGround[i] = ground.elevationAt(node.x, node.y, &node.groundZ);
    if (!onGround[i]) node.groundZ = node.z;
    const auto hold = [&node] { node.low = node.high = node.z; };
    if (const int v = ringAt.nearest(node.x, node.y, kSameFt * 1e3); v >= 0) {
      w->ringVertex[i] = v;
      node.outlet = onEdgeOutlet(node.x, node.y);
      const bool fixedBoundary = !w->ringFree || locked(node.x, node.y);
      for (const CadDrain& drain : plan.drains) {
        if (std::hypot(node.x - drain.x, node.y - drain.y) > kTinPlanEpsilon) continue;
        node.outlet = true;
        nodeDrains[i] = &drain;
        constrainRim(node, drain);
        if (fixedBoundary && (node.z < node.low - kSameFt || node.z > node.high + kSameFt)) {
          *why = "the held boundary does not meet the rim of drain \"" + drain.name + "\"";
          return false;
        }
        break;
      }
      if (fixedBoundary) hold();
      continue;
    }
    const int k = innerAt.nearest(node.x, node.y, kSameFt * 1e3);
    if (k < 0) {  // a point the triangulation made: it stays where it is
      hold();
      continue;
    }
    node.outlet = inner[static_cast<size_t>(k)].outlet;
    nodeDrains[i] = inner[static_cast<size_t>(k)].drain;
    if (nodeDrains[i]) constrainRim(node, *nodeDrains[i]);
  }
  // Drainage areas: a drain with an area takes only that area's water, and the area's points may go nowhere else; a
  // drain or outlet inside another drain's area takes nothing, so its water runs on to that drain.
  for (size_t i = 0; i < n && !plan.drainAreas.empty(); ++i) {
    DrainageNode& node = w->nodes[i];
    if (const CadDrain* d = nodeDrains[i]) {
      const size_t drain = static_cast<size_t>(d - plan.drains.data());
      if (std::any_of(plan.drainAreas.begin(), plan.drainAreas.end(), [drain](const auto& a) { return a.drain == drain; })) {
        node.areaGroup = static_cast<int>(drain);
        continue;
      }
    }
    if (const auto assigned = AssignedGradingDrain(plan.drainAreas, node.x, node.y)) {
      node.areaGroup = static_cast<int>(*assigned);
      node.outlet = false;
    }
  }
  w->tris = tin->indices;
  for (size_t t = 0; t + 2 < w->tris.size(); t += 3) {
    const auto& a = w->nodes[w->tris[t]];
    const auto& b = w->nodes[w->tris[t + 1]];
    const auto& c = w->nodes[w->tris[t + 2]];
    const double area = 0.5 * std::abs((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y));
    w->areaFt2 += area;
    for (int k = 0; k < 3; ++k)
      if (onGround[w->tris[t + k]]) w->nodes[w->tris[t + k]].area += area / 3.0;
  }

  // The group's rules that act on single points of this member.
  DrainageGradingSettings& s = w->settings;
  s.smoothness = options.drainageSmoothness;
  std::optional<double> valleyGrade;
  for (const GradingResolvedRule& r : plan.rules) {
    if (r.rule.kind != CadGradingRule::Kind::Valley || !r.stale.empty()) continue;
    const double grade = r.rule.v1 / 100.0;
    valleyGrade = std::max(valleyGrade.value_or(grade), grade);
  }
  s.valleyGrade = valleyGrade.value_or(s.valleyGrade);
  s.minSlope = kFlatShare * s.valleyGrade;  // no triangle is left flat, where water would stand still
  for (const GradingResolvedRule& r : plan.rules) {
    using Kind = CadGradingRule::Kind;
    const bool here = std::find(r.membersA.begin(), r.membersA.end(), m) != r.membersA.end();
    const CadGradingRule& rule = r.rule;
    if (!r.stale.empty()) continue;
    if (rule.kind == Kind::Slope && here) {
      s.minSlope = std::max(s.minSlope, rule.v1 / 100.0);
      s.maxSlope = std::min(s.maxSlope, rule.v2 / 100.0);
    } else if (rule.kind == Kind::Depth && here) {
      for (size_t i = 0; i < n; ++i)
        if (onGround[i] && w->nodes[i].low < w->nodes[i].high) {
          DrainageNode& node = w->nodes[i];
          node.low = std::max(node.low, node.groundZ - rule.v1);
          node.high = std::min(node.high, node.groundZ + rule.v1);
        }
    } else if (rule.kind == Kind::Elevation || rule.kind == Kind::Range) {
      DrainageLinearRule row;
      row.terms = PointTerms(*w, rule.x1, rule.y1);
      if (row.terms.empty()) continue;
      row.low = rule.v1;
      row.high = rule.kind == Kind::Elevation ? rule.v1 : rule.v2;
      w->rules.push_back(std::move(row));
    } else if (rule.kind == Kind::Same) {
      DrainageLinearRule row;
      row.terms = PointTerms(*w, rule.x1, rule.y1);
      auto other = PointTerms(*w, rule.x2, rule.y2);
      if (row.terms.empty() || other.empty()) continue;
      for (auto& [node, weight] : other) row.terms.push_back({node, -weight});
      row.low = row.high = 0.0;
      w->rules.push_back(std::move(row));
    }
  }
  for (DrainageNode& node : w->nodes)
    if (node.low > node.high) node.low = node.high = 0.5 * (node.low + node.high);
  s.holdNet = true;
  for (const DrainageNode& node : w->nodes) s.targetNetFt3 += node.area * (node.z - node.groundZ);
  return true;
}

/// Open polylines along the flow paths that carry water from at least kValleyCells grid cells (valleys), and along
/// the edges between points that start a path and drain to different outlets (ridges).
void FoldLines(const Work& w, double spacing, GradingDrainedMember* out) {
  const auto& tree = w.result.tree;
  const auto& z = w.result.z;
  const size_t n = w.nodes.size();
  if (tree.next.size() != n || z.size() != n) return;
  std::vector<double> carried(n, 0.0);
  std::vector<int> inflow(n, 0);
  for (size_t i = 0; i < n; ++i) {
    carried[i] = std::max(w.nodes[i].area, 1e-9);
    if (tree.next[i] >= 0) ++inflow[static_cast<size_t>(tree.next[i])];
  }
  {  // accumulate from the sources down: each point passes what it carries to the one it drains through
    std::vector<int> left = inflow;
    std::vector<size_t> ready;
    for (size_t i = 0; i < n; ++i)
      if (left[i] == 0) ready.push_back(i);
    while (!ready.empty()) {
      const size_t i = ready.back();
      ready.pop_back();
      if (const int nx = tree.next[i]; nx >= 0) {
        carried[static_cast<size_t>(nx)] += carried[i];
        if (--left[static_cast<size_t>(nx)] == 0) ready.push_back(static_cast<size_t>(nx));
      }
    }
  }
  const auto xyz = [&](size_t i) { return std::array<double, 3>{w.nodes[i].x, w.nodes[i].y, z[i]}; };
  const auto bothOnRing = [&](size_t a, size_t b) { return w.ringVertex[a] >= 0 && w.ringVertex[b] >= 0; };
  const double valleyArea = std::max(kValleyCells * spacing * spacing, kValleyShare * w.areaFt2);
  const double shortest = kShortestLine * spacing;
  std::vector<bool> valleyOut(n, false), valleyIn(n, false);
  for (size_t i = 0; i < n; ++i)
    if (const int nx = tree.next[i]; nx >= 0 && carried[i] >= valleyArea && !bothOnRing(i, static_cast<size_t>(nx)))
      valleyOut[i] = valleyIn[static_cast<size_t>(nx)] = true;
  std::vector<bool> used(n, false);
  for (size_t i = 0; i < n; ++i) {
    if (!valleyOut[i] || valleyIn[i]) continue;
    std::vector<double> line;
    size_t at = i;
    while (true) {
      const auto p = xyz(at);
      line.insert(line.end(), p.begin(), p.end());
      if (!valleyOut[at] || used[at]) break;
      used[at] = true;
      at = static_cast<size_t>(tree.next[at]);
    }
    if (PlanLength(line) >= shortest) out->valleys.push_back(std::move(line));
  }

  // Ridges: points nothing drains into, beside a point that drains to another outlet.
  std::vector<std::vector<size_t>> adjacent(n);
  for (size_t t = 0; t + 2 < w.tris.size(); t += 3)
    for (int k = 0; k < 3; ++k) {
      const size_t a = w.tris[t + static_cast<size_t>(k)], b = w.tris[t + static_cast<size_t>((k + 1) % 3)];
      adjacent[a].push_back(b);
      adjacent[b].push_back(a);
    }
  std::vector<bool> ridge(n, false);
  for (size_t i = 0; i < n; ++i) {
    if (inflow[i] != 0 || tree.outletOf[i] < 0 || w.nodes[i].outlet) continue;
    for (const size_t j : adjacent[i])
      if (tree.outletOf[j] >= 0 && tree.outletOf[j] != tree.outletOf[i]) ridge[i] = true;
  }
  std::vector<bool> walked(n, false);
  const auto ridgeNext = [&](size_t a) -> int {
    for (const size_t b : adjacent[a])
      if (ridge[b] && !walked[b] && !bothOnRing(a, b)) return static_cast<int>(b);
    return -1;
  };
  const auto extend = [&](std::vector<size_t>& path) {
    for (int nx = ridgeNext(path.back()); nx >= 0; nx = ridgeNext(path.back())) {
      walked[static_cast<size_t>(nx)] = true;
      path.push_back(static_cast<size_t>(nx));
    }
  };
  for (size_t i = 0; i < n; ++i) {
    if (!ridge[i] || walked[i]) continue;
    // Walk away from i as far as the ridge goes, then the other way, and join the two halves at i.
    walked[i] = true;
    std::vector<size_t> forward{i}, backward{i};
    extend(forward);
    extend(backward);
    std::vector<size_t> path(backward.rbegin(), backward.rend() - 1);
    path.insert(path.end(), forward.begin(), forward.end());
    std::vector<double> line;
    for (const size_t k : path) {
      const auto p = xyz(k);
      line.insert(line.end(), p.begin(), p.end());
    }
    if (PlanLength(line) >= shortest) out->ridges.push_back(std::move(line));
  }
}

/// \p trial's members with \p works' solved points in place, and the group rebuilt from them.
bool PutIntoTrial(const GradingOptimizationPlan& plan, const std::vector<Work>& works, double spacing,
                  MoveTrial* trial, std::vector<GradingDrainedMember>* drained, std::string* why) {
  drained->clear();
  for (const Work& w : works) {
    GradingDrainedMember out;
    out.member = w.member;
    out.ring = w.ring;
    for (size_t i = 0; i < w.nodes.size(); ++i) {
      const double z = w.result.z[i];
      if (const int v = w.ringVertex[i]; v >= 0) out.ring[static_cast<size_t>(v) * 3 + 2] = z;
      else out.spots.insert(out.spots.end(), {w.nodes[i].x, w.nodes[i].y, z});
    }
    FoldLines(w, spacing, &out);
    CadGradingGroupMember& m = trial->members[w.member];
    m.strips = std::make_shared<const std::vector<std::vector<double>>>(std::vector<std::vector<double>>{out.ring});
    m.spots = out.spots.empty() ? nullptr : std::make_shared<const std::vector<double>>(out.spots);
    std::vector<std::vector<double>> lines = out.valleys;
    lines.insert(lines.end(), out.ridges.begin(), out.ridges.end());
    m.breaklines = lines.empty() ? nullptr : std::make_shared<const std::vector<std::vector<double>>>(std::move(lines));
    m.breaklineIds.clear();
    m.valleyLines = out.valleys.size();
    drained->push_back(std::move(out));
  }
  std::string buildWhy;
  trial->tin = BuildGradingGroupTin(trial->members, plan.drains, plan.originX, plan.originY, &buildWhy);
  if (!trial->tin) *why = "the regraded group could not be built: " + buildWhy;
  return trial->tin != nullptr;
}

/// Traces water from each drained member's boundary and interior points over the TIN it builds.
void TraceDrained(const GradingOptimizationPlan& plan, const MoveTrial& trial, std::vector<GradingDrainedMember>* drained) {
  for (GradingDrainedMember& d : *drained) {
    const CadGradingGroupMember& member = trial.members[d.member];
    std::vector<double> xy;
    for (const auto* points : {&d.ring, &d.spots})
      for (size_t i = 0; i + 2 < points->size(); i += 3) xy.insert(xy.end(), {(*points)[i], (*points)[i + 1]});
    d.points = static_cast<int>(xy.size() / 2);
    const auto& verts = trial.tin->vertsXyz;
    const auto triangles = GradingMemberTriangles(*trial.tin, member);
    if (triangles.empty()) continue;
    std::vector<GradingRunoffOutlet> outlets;
    std::vector<size_t> drainIds;
    const TinSurfaceQuery query(verts, triangles);
    for (size_t i = 0; i < plan.drains.size(); ++i) {
      const CadDrain& drain = plan.drains[i];
      double z = 0.0;
      if (!query.elevationAt(drain.x, drain.y, &z)) continue;
      if (!GradingDrainMeetsRim(drain, z)) continue;
      drainIds.push_back(i);
      outlets.push_back({drain.x, drain.y, drain.x, drain.y});
    }
    for (const auto& o : member.outlets) outlets.push_back({o[0], o[1], o[2], o[3]});
    const auto accepts = [&](double x, double y, size_t outlet) {
      const std::optional<size_t> drain = outlet < drainIds.size() ? std::optional{drainIds[outlet]} : std::nullopt;
      return GradingOutletAllowed(plan.drainAreas, x, y, drain);
    };
    const auto routes = TraceGradingRunoffPoints(verts, triangles, xy, outlets, accepts);
    d.draining = static_cast<int>(std::count_if(routes.begin(), routes.end(),
                                              [](const auto& route) { return route.outlet.has_value(); }));
  }
}

}  // namespace grading_drainage_detail

std::optional<size_t> AssignedGradingDrain(const std::vector<GradingOptimizationPlan::DrainArea>& areas,
                                          double x, double y) {
  for (const auto& area : areas) {
    if (TinPointInPolygon(x, y, area.ring)) return area.drain;
    for (size_t i = 0, j = area.ring.size() - 1; i < area.ring.size(); j = i++)
      if (grading_drainage_detail::SegmentDistance(x, y, area.ring[j].first, area.ring[j].second, area.ring[i].first, area.ring[i].second,
                          nullptr) <= kTinPlanEpsilon) return area.drain;
  }
  return std::nullopt;
}

std::vector<std::uint32_t> GradingMemberTriangles(const CadTin& tin, const CadGradingGroupMember& member) {
  if (!member.strips || member.strips->empty()) return {};
  auto triangles = tin.indices;
  std::vector<TinBoundaryLoop> loops;
  for (const auto& strip : *member.strips) {
    auto& loop = loops.emplace_back();
    loop.kind = TinBoundaryKind::Clip;
    for (size_t i = 0; i + 2 < strip.size(); i += 3) loop.ring.emplace_back(strip[i], strip[i + 1]);
  }
  TinCullByBoundaries(triangles, tin.vertsXyz, loops);
  return triangles;
}

bool GradingDrainMeetsRim(const CadDrain& drain, double elevation) {
  constexpr double kRimToleranceFt = 1e-4;
  return (drain.rim != CadDrain::Rim::Fixed || std::abs(elevation - drain.rimFt) <= kRimToleranceFt) &&
         (!drain.hasRange || (elevation >= drain.rimMinFt - kRimToleranceFt &&
                              elevation <= drain.rimMaxFt + kRimToleranceFt));
}

bool GradingOutletAllowed(const std::vector<GradingOptimizationPlan::DrainArea>& areas,
                          double x, double y, std::optional<size_t> drain) {
  if (const auto assigned = AssignedGradingDrain(areas, x, y)) return drain == assigned;
  return !drain || std::none_of(areas.begin(), areas.end(), [&](const auto& a) { return a.drain == *drain; });
}

GradingDrainageOutcome DrainGradingGroup(const GradingOptimizationPlan& plan, const CadTin& ground,
                                         const GradingMove& move, double targetNetFt3,
                                         const CadGradingOptimizeSettings& settings,
                                         const std::atomic<bool>* cancel) {
  using namespace grading_drainage_detail;
  GradingDrainageOutcome out;
  const auto stopped = [&] {
    if (!cancel || !cancel->load()) return false;
    out.message = "Stopped.";
    return true;
  };
  if (stopped()) return out;
  std::string why;
  if (!RunTrial(plan, move, &out.trial, &why)) {
    out.message = why;
    return out;
  }
  // The surface each infill starts from: the answer's, before any sump is cut into it.
  const auto plain = BuildGradingGroupTin(out.trial.members, {}, plan.originX, plan.originY, &why);
  if (!plain) {
    out.message = "the moved group could not be built: " + why + ".";
    return out;
  }
  const TinSurfaceQuery start(plain->vertsXyz, plain->indices);
  const TinSurfaceQuery groundAt(ground.vertsXyz, ground.indices);
  std::vector<Work> works;
  for (size_t m = 0; m < plan.members.size(); ++m) {
    if (!plan.drainable[m]) continue;
    if (stopped()) return out;
    Work w;
    if (!BuildWork(plan, out.trial, start, groundAt, m, settings, &w, &why)) {
      out.message = why + ".";
      return out;
    }
    works.push_back(std::move(w));
  }
  if (works.empty()) {
    out.message = "no infill of \"" + plan.groupName + "\" has mode Auto, so Drainage has nothing to regrade.";
    return out;
  }
  double totalArea = 0.0;
  for (const Work& w : works) totalArea += w.areaFt2;

  MoveTrial base = out.trial;
  for (int round = 0; round < kNetRounds; ++round) {
    for (Work& w : works) {
      w.result = GoSurvey::Terrain::SolveDrainageGrading(w.nodes, w.tris, w.rules, w.settings, cancel);
      if (w.result.cancelled) {
        out.message = "Stopped.";
        return out;
      }
    }
    if (stopped()) return out;
    out.trial = base;
    if (!PutIntoTrial(plan, works, settings.drainageSpacingFt, &out.trial, &out.members, &why)) {
      out.message = why + ".";
      return out;
    }
    out.volumes = ComputeSurfaceVolume(ground.vertsXyz, ground.indices, out.trial.tin->vertsXyz, out.trial.tin->indices);
    const double miss = targetNetFt3 - out.volumes.netFt3;
    if (std::abs(miss) <= settings.toleranceFt3 || totalArea <= 0.0) break;
    for (Work& w : works) {  // each infill takes its share of the miss, and starts from where it got to
      w.settings.targetNetFt3 += miss * w.areaFt2 / totalArea;
      for (size_t i = 0; i < w.nodes.size(); ++i) w.nodes[i].z = w.result.z[i];
    }
  }
  if (stopped()) return out;
  TraceDrained(plan, out.trial, &out.members);
  out.ran = true;
  bool met = true;
  for (const Work& w : works) {
    out.unreachable += static_cast<int>(w.result.tree.unreachable.size());
    out.worstMissFt = std::max({out.worstMissFt, w.result.worstFlowMissFt, w.result.worstSlopeMissFt,
                                w.result.worstRuleMissFt});
    met = met && w.result.succeeded;
    if (!w.result.succeeded && out.message.empty()) out.message = w.result.message;
  }
  const bool allDrain = std::all_of(out.members.begin(), out.members.end(),
                                    [](const GradingDrainedMember& d) { return d.draining == d.points; });
  out.succeeded = met && allDrain && std::abs(targetNetFt3 - out.volumes.netFt3) <= settings.toleranceFt3;
  return out;
}

std::vector<std::vector<std::uint64_t>> WriteGradingDrainageLines(AppCommandState& st, const CadSurface& group,
                                                                  const GradingOptimizationPlan& plan,
                                                                  const GradingDrainageOutcome& outcome) {
  // The lines an earlier run left go first, so a rerun replaces them rather than piling up.
  std::vector<int> gone;
  for (const GradingDrainedMember& d : outcome.members)
    if (d.member < group.gradingMembers.size())
      for (const std::uint64_t id : group.gradingMembers[d.member].breaklineIds)
        if (const int li = FindEntityIndexById(st.drawing.featureLineAttrs, id); li >= 0) gone.push_back(li);
  std::sort(gone.rbegin(), gone.rend());
  gone.erase(std::unique(gone.begin(), gone.end()), gone.end());
  if (!gone.empty()) st.selection.clear();
  for (const int li : gone) EraseFeatureLineByIndex(st, li);

  const auto add = [&st](const std::string& name, const std::vector<double>& xyz) {
    if (st.drawing.featureLineOffsets.empty()) st.drawing.featureLineOffsets.push_back(0);
    const int first = st.drawing.featureLineOffsets.back();
    st.drawing.featureLineVerts.insert(st.drawing.featureLineVerts.end(), xyz.begin(), xyz.end());
    st.drawing.featureLineElevPt.resize(static_cast<size_t>(first), 0);
    st.drawing.featureLineElevPt.insert(st.drawing.featureLineElevPt.end(), xyz.size() / 3, 0);
    st.drawing.featureLineOffsets.push_back(first + static_cast<int>(xyz.size() / 3));
    st.drawing.featureLineClosed.push_back(0);
    CadFeatureLineInfo info;
    info.name = name;
    st.drawing.featureLineInfo.push_back(std::move(info));
    st.drawing.featureLineAttrs.push_back(MakeNewObjectAttrs(st, ObjectLayerKind::FeatureLine, name));
    return st.drawing.featureLineAttrs.size() - 1;
  };
  std::vector<std::vector<size_t>> made;  // line indices; a new line's id is issued by the sweep below
  for (const GradingDrainedMember& d : outcome.members) {
    const std::string& base = plan.memberNames[d.member];
    std::vector<size_t> lines;
    for (size_t k = 0; k < d.valleys.size(); ++k) lines.push_back(add(base + " Valley " + std::to_string(k + 1), d.valleys[k]));
    for (size_t k = 0; k < d.ridges.size(); ++k) lines.push_back(add(base + " Ridge " + std::to_string(k + 1), d.ridges[k]));
    made.push_back(std::move(lines));
  }
  BumpCadGpuCache(st);
  EnsureEntityIds(st);
  std::vector<std::vector<std::uint64_t>> ids;
  for (const auto& lines : made) {
    ids.emplace_back();
    for (const size_t li : lines) ids.back().push_back(st.drawing.featureLineAttrs[li].id);
  }
  return ids;
}

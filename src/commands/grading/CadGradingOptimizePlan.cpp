// ADR-0017: how Grading Optimization moves a grading group.
//
// A plan resolves the group's members and sources once, on the UI thread, into plain data. A trial raises every member
// that may move by one offset: a Slope member re-runs its daylight against its own target exactly as GRADING would, a
// Hard-edge member moves whole, and a Fixed member stays. It then builds the group surface, all without touching
// drawing state, so the window can run trials on a worker. Apply runs the winning trial again and writes it back to
// the feature lines and the group as one undo step. Rigid is the v1 behaviour: only the group's strips move.

#include "CadCommandsInternal.hpp"
#include "grading/CadGradingPlanInternal.hpp"
#include "surface/CadSurfaceInternal.hpp"

#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Terrain/gradingoptimize.hpp>
#include <GoSurvey/Terrain/surfacevolume.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

std::shared_ptr<const RedaylightTarget> MakeTarget(const AppCommandState& st, const CadSurface& s) {
  auto t = std::make_shared<RedaylightTarget>();
  t->search = GradingDaylightSearch(&s);
  if ((s.kind == SurfaceKind::Grid || s.kind == SurfaceKind::GridVolume) &&
      GridIndexValid(s.gridCols, s.gridRows, s.gridZ)) {
    t->gridZ = s.gridZ;
    t->query = std::make_unique<GridSurfaceQuery>(s.gridOriginX - st.drawing.worldDocumentOriginX,
                                                  s.gridOriginY - st.drawing.worldDocumentOriginY, s.gridSpacingX,
                                                  s.gridSpacingY, s.gridCols, s.gridRows, t->gridZ);
  } else if (s.tin) {
    t->tin = s.tin;
    t->query = std::make_unique<TinSurfaceQuery>(t->tin->vertsXyz, t->tin->indices);
  } else {
    return nullptr;
  }
  return t;
}

/// Feature line \p id's vertices, drawing-local, or false when it is not a feature line with at least two.
bool FeatureLineXyz(const AppCommandState& st, std::uint64_t id, std::vector<double>* xyz, bool* closed,
                    size_t* index = nullptr) {
  const int ix = FindEntityIndexById(st.drawing.featureLineAttrs, id);
  if (ix < 0 || static_cast<size_t>(ix) + 1 >= st.drawing.featureLineOffsets.size()) return false;
  const size_t li = static_cast<size_t>(ix);
  const int a = st.drawing.featureLineOffsets[li], b = st.drawing.featureLineOffsets[li + 1];
  if (b - a < 2) return false;
  xyz->assign(st.drawing.featureLineVerts.begin() + static_cast<std::ptrdiff_t>(a) * 3,
              st.drawing.featureLineVerts.begin() + static_cast<std::ptrdiff_t>(b) * 3);
  *closed = li < st.drawing.featureLineClosed.size() && st.drawing.featureLineClosed[li] != 0;
  if (index) *index = li;
  return true;
}

std::string FeatureLineName(const AppCommandState& st, std::uint64_t id) {
  const int ix = FindEntityIndexById(st.drawing.featureLineAttrs, id);
  if (ix >= 0 && static_cast<size_t>(ix) < st.drawing.featureLineInfo.size() &&
      !st.drawing.featureLineInfo[static_cast<size_t>(ix)].name.empty())
    return st.drawing.featureLineInfo[static_cast<size_t>(ix)].name;
  return "grading " + std::to_string(id);
}

/// \p xyz with every vertex moved by unit \p u.
std::vector<double> Moved(const GradingOptimizationPlan& plan, const std::vector<std::array<double, 3>>& moves, int u,
                          std::vector<double> xyz) {
  if (u < 0) return xyz;
  for (size_t v = 0; v + 2 < xyz.size(); v += 3) xyz[v + 2] += UnitDelta(plan, moves, static_cast<size_t>(u), xyz[v], xyz[v + 1]);
  return xyz;
}

/// A basis for the moves c (in \p basis's coefficients) that leave every row of \p rows at zero: each row is
/// (1, x - cx, y - cy) for a point that must not move. Gaussian elimination on the k x n system.
std::vector<std::array<double, 3>> NullSpace(const std::vector<std::array<double, 3>>& basis,
                                             const std::vector<std::array<double, 3>>& rows) {
  const size_t n = basis.size();
  std::vector<std::vector<double>> a;
  for (const auto& row : rows) {
    std::vector<double> r(n);
    double norm = 0.0;
    for (size_t k = 0; k < n; ++k) {
      r[k] = row[0] * basis[k][0] + row[1] * basis[k][1] + row[2] * basis[k][2];
      norm = std::max(norm, std::abs(r[k]));
    }
    if (norm < 1e-12) continue;
    for (double& v : r) v /= norm;
    a.push_back(std::move(r));
  }
  std::vector<int> pivotCol;
  size_t rank = 0;
  for (size_t col = 0; col < n && rank < a.size(); ++col) {
    size_t best = rank;
    for (size_t r = rank + 1; r < a.size(); ++r)
      if (std::abs(a[r][col]) > std::abs(a[best][col])) best = r;
    if (std::abs(a[best][col]) < 1e-9) continue;
    std::swap(a[rank], a[best]);
    const double pv = a[rank][col];
    for (double& v : a[rank]) v /= pv;
    for (size_t r = 0; r < a.size(); ++r)
      if (r != rank && a[r][col] != 0.0) {
        const double f = a[r][col];
        for (size_t k = 0; k < n; ++k) a[r][k] -= f * a[rank][k];
      }
    pivotCol.push_back(static_cast<int>(col));
    ++rank;
  }
  std::vector<std::array<double, 3>> out;
  for (size_t free = 0; free < n; ++free) {
    if (std::find(pivotCol.begin(), pivotCol.end(), static_cast<int>(free)) != pivotCol.end()) continue;
    std::vector<double> c(n, 0.0);
    c[free] = 1.0;
    for (size_t r = 0; r < rank; ++r) c[static_cast<size_t>(pivotCol[r])] = -a[r][free];
    std::array<double, 3> v{0.0, 0.0, 0.0};
    for (size_t k = 0; k < n; ++k)
      for (int j = 0; j < 3; ++j) v[j] += c[k] * basis[k][j];
    out.push_back(v);
  }
  return out;
}

/// Solves the small symmetric system m x = r (n <= 3) by Gaussian elimination; a tiny ridge keeps it solvable.
std::vector<double> SolveSmall(std::vector<std::vector<double>> m, std::vector<double> r) {
  const size_t n = r.size();
  for (size_t i = 0; i < n; ++i) m[i][i] += 1e-12;
  for (size_t col = 0; col < n; ++col) {
    size_t best = col;
    for (size_t i = col + 1; i < n; ++i)
      if (std::abs(m[i][col]) > std::abs(m[best][col])) best = i;
    std::swap(m[col], m[best]);
    std::swap(r[col], r[best]);
    if (std::abs(m[col][col]) < 1e-15) continue;
    for (size_t i = 0; i < n; ++i)
      if (i != col) {
        const double f = m[i][col] / m[col][col];
        for (size_t k = 0; k < n; ++k) m[i][k] -= f * m[col][k];
        r[i] -= f * r[col];
      }
  }
  std::vector<double> x(n, 0.0);
  for (size_t i = 0; i < n; ++i)
    if (std::abs(m[i][i]) >= 1e-15) x[i] = r[i] / m[i][i];
  return x;
}

}  // namespace

std::vector<std::array<double, 3>> UnitMoves(const GradingOptimizationPlan& plan, const GradingMove& move) {
  std::vector<std::array<double, 3>> out(plan.units.size(), {0.0, 0.0, 0.0});
  size_t at = 0;
  for (size_t u = 0; u < plan.units.size(); ++u) {
    const auto& unit = plan.units[u];
    for (size_t k = 0; k < unit.basis.size(); ++k, ++at) {
      const double c = (at < move.shape.size() ? move.shape[at] : 0.0) + move.offset * unit.raise[k];
      for (int j = 0; j < 3; ++j) out[u][j] += c * unit.basis[k][j];
    }
  }
  return out;
}

double UnitDelta(const GradingOptimizationPlan& plan, const std::vector<std::array<double, 3>>& moves, size_t u,
                 double x, double y) {
  const auto& m = moves[u];
  return m[0] + m[1] * (x - plan.units[u].cx) + m[2] * (y - plan.units[u].cy);
}

bool RunTrial(const GradingOptimizationPlan& plan, const GradingMove& move, MoveTrial* trial, std::string* why) {
  const std::vector<std::array<double, 3>> moves = UnitMoves(plan, move);
  trial->members = plan.members;
  trial->daylights.assign(plan.graded.size(), {});
  std::vector<bool> done(plan.members.size(), false);
  for (size_t g = 0; g < plan.graded.size(); ++g) {
    const auto& graded = plan.graded[g];
    const std::vector<double> baseline = Moved(plan, moves, plan.unitOf[graded.member], graded.baselineLocal);
    GradingDaylightLine line;
    const DaylightSearch search = graded.target ? graded.target->search : GradingDaylightSearch(nullptr);
    if (!ComputeGradingDaylightLine(graded.def, graded.target ? graded.target->query.get() : nullptr, search,
                                    baseline, graded.closed, &line) ||
        line.skippedAny() || line.xyz.size() != baseline.size()) {
      if (why) {
        *why = "the side slopes of \"" + graded.name + "\" no longer reach the ground at every station";
        if (line.offSurface > 0) *why += " (" + std::to_string(line.offSurface) + " run past the surface edge)";
        else if (line.neverMet > 0) *why += " (" + std::to_string(line.neverMet) + " never meet it)";
        *why += ". Make it a hard edge, or use Rigid to keep the footprints.";
      }
      return false;
    }
    trial->members[graded.member].strips = std::make_shared<const std::vector<std::vector<double>>>(
        GradingMemberStrips(baseline, line.xyz, graded.closed));
    trial->daylights[g] = std::move(line.xyz);
    done[graded.member] = true;
  }
  for (const auto& link : plan.linked) {
    const auto& graded = plan.graded[link.graded];
    std::vector<double> ring = link.baseline ? Moved(plan, moves, plan.unitOf[link.member], graded.baselineLocal)
                                             : trial->daylights[link.graded];
    trial->members[link.member].strips =
        std::make_shared<const std::vector<std::vector<double>>>(std::vector<std::vector<double>>{std::move(ring)});
    done[link.member] = true;
  }
  for (size_t m = 0; m < trial->members.size(); ++m) {
    if (done[m] || !plan.moves[m] || !trial->members[m].strips) continue;
    auto strips = *trial->members[m].strips;
    for (auto& strip : strips) strip = Moved(plan, moves, plan.unitOf[m], std::move(strip));
    trial->members[m].strips = std::make_shared<const std::vector<std::vector<double>>>(std::move(strips));
  }
  std::string buildWhy;
  trial->tin = BuildGradingGroupTin(trial->members, plan.originX, plan.originY, &buildWhy);
  if (!trial->tin && why) *why = "the moved group could not be built: " + buildWhy + ".";
  return trial->tin != nullptr;
}

/// Whether (x, y) lies on member \p m's footprint: inside any of its strips, each a ring of XYZ (even-odd).
bool MemberCovers(const CadGradingGroupMember& m, double x, double y) {
  if (!m.strips) return false;
  for (const auto& ring : *m.strips) {
    bool inside = false;
    const size_t n = ring.size() / 3;
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
      const double xi = ring[i * 3], yi = ring[i * 3 + 1], xj = ring[j * 3], yj = ring[j * 3 + 1];
      if ((yi > y) != (yj > y) && x < (xj - xi) * (y - yi) / (yj - yi) + xi) inside = !inside;
    }
    if (inside) return true;
  }
  return false;
}

namespace {

/// The grading definition behind member \p m, or null for an infill or a grading whose line is gone.
const CadGradingDefinition* GradingOf(const AppCommandState& st, const CadGradingGroupMember& m) {
  if (m.infill) return nullptr;
  const int ix = FindEntityIndexById(st.drawing.featureLineAttrs, m.gradingId);
  if (ix < 0 || static_cast<size_t>(ix) >= st.drawing.featureLineInfo.size()) return nullptr;
  const auto& grading = st.drawing.featureLineInfo[static_cast<size_t>(ix)].grading;
  return grading ? &*grading : nullptr;
}

[[maybe_unused]] void AddOnce(std::vector<std::uint64_t>& lines, std::uint64_t id) {
  if (id != 0 && std::find(lines.begin(), lines.end(), id) == lines.end()) lines.push_back(id);
}

}  // namespace

bool FeatureLineVertexAt(const std::vector<double>& xyz, double x, double y, double toleranceFt, size_t* vertex) {
  double best = toleranceFt * toleranceFt;
  bool found = false;
  for (size_t v = 0; v + 2 < xyz.size(); v += 3) {
    const double d = (xyz[v] - x) * (xyz[v] - x) + (xyz[v + 1] - y) * (xyz[v + 1] - y);
    if (d <= best) {
      best = d;
      found = true;
      if (vertex) *vertex = v / 3;
    }
  }
  return found;
}

std::shared_ptr<const GradingOptimizationPlan> PrepareGradingOptimizationPlan(const AppCommandState& st,
                                                                              const std::string& groupName,
                                                                              bool rigid, std::string* why) {
  const auto refuse = [why](std::string message) -> std::shared_ptr<const GradingOptimizationPlan> {
    if (why) *why = std::move(message);
    return nullptr;
  };
  const int groupIx = FindSurfaceIndex(st, groupName);
  if (groupIx < 0 || !st.drawing.cadSurfaces[static_cast<size_t>(groupIx)].gradingGroup)
    return refuse("No grading group named \"" + groupName + "\".");
  const CadSurface& group = st.drawing.cadSurfaces[static_cast<size_t>(groupIx)];
  const std::uint64_t groupId = static_cast<size_t>(groupIx) < st.drawing.cadSurfaceAttrs.size()
                                    ? st.drawing.cadSurfaceAttrs[static_cast<size_t>(groupIx)].id
                                    : 0;
  const auto& members = group.gradingMembers;

  auto plan = std::make_shared<GradingOptimizationPlan>();
  plan->groupName = group.name;
  plan->originX = st.drawing.worldDocumentOriginX;
  plan->originY = st.drawing.worldDocumentOriginY;
  plan->rigid = rigid;
  plan->members = members;

  // An infill on a grading's baseline or daylight line is the same feature as that grading, so it takes the
  // grading's mode and edge.
  std::vector<const CadGradingDefinition*> defs(members.size(), nullptr);
  for (size_t m = 0; m < members.size(); ++m) defs[m] = GradingOf(st, members[m]);
  std::vector<CadGradingGroupMember::Mode> mode(members.size());
  std::vector<CadGradingGroupMember::Edge> edge(members.size());
  for (size_t m = 0; m < members.size(); ++m) {
    mode[m] = members[m].mode;
    edge[m] = members[m].edge;
    if (!members[m].infill) continue;
    for (size_t g = 0; g < members.size(); ++g)
      if (defs[g] && (members[m].gradingId == defs[g]->baselineId || members[m].gradingId == members[g].gradingId)) {
        mode[m] = members[g].mode;
        edge[m] = members[g].edge;
        break;
      }
  }
  // An infill and the grading it follows are one feature, so they move as one unit.
  std::vector<size_t> root(members.size());
  for (size_t m = 0; m < members.size(); ++m) root[m] = m;
  const auto find = [&root](size_t m) {
    while (root[m] != m) m = root[m] = root[root[m]];
    return m;
  };
  for (size_t m = 0; m < members.size(); ++m) {
    if (!members[m].infill) continue;
    for (size_t g = 0; g < members.size(); ++g)
      if (defs[g] && (members[m].gradingId == defs[g]->baselineId || members[m].gradingId == members[g].gradingId))
        root[find(m)] = find(g);
  }
  // Locks are Must (ADR-0017): a locked vertex, or a Fixed rim on a member, is a point its unit may not move. A Shift
  // unit cannot keep a point still, so it holds; a tilting one pivots about up to two of them.
  const double ox = st.drawing.worldDocumentOriginX, oy = st.drawing.worldDocumentOriginY;
  std::vector<std::vector<std::array<double, 2>>> pinned(members.size());  // by unit root
  for (const CadGradingVertexLock& lock : group.gradingLocks) {
    std::vector<double> xyz;
    bool closed = false;
    if (!FeatureLineXyz(st, lock.lineId, &xyz, &closed) || !FeatureLineVertexAt(xyz, lock.x, lock.y, 1e-6, nullptr))
      return refuse("The lock at " + FormatLinear(lock.x + ox, 4) + ", " + FormatLinear(lock.y + oy, 4) +
                    " is no longer on a vertex of \"" + FeatureLineName(st, lock.lineId) + "\". Unlock it with "
                    "GRADINGGROUP " + group.name + ", Unlock " + FormatLinear(lock.x + ox, 4) + " " +
                    FormatLinear(lock.y + oy, 4) + ".");
    for (size_t m = 0; m < members.size(); ++m)
      if (members[m].gradingId == lock.lineId || (defs[m] && defs[m]->baselineId == lock.lineId))
        pinned[find(m)].push_back({lock.x, lock.y});
  }
  for (const CadDrain& drain : st.drawing.drains)
    if (drain.rim == CadDrain::Rim::Fixed)
      for (size_t m = 0; m < members.size(); ++m)
        if (MemberCovers(members[m], drain.x, drain.y)) pinned[find(m)].push_back({drain.x, drain.y});

  plan->moves.assign(members.size(), false);
  plan->unitOf.assign(members.size(), -1);
  for (size_t r = 0; r < members.size(); ++r) {
    if (find(r) != r) continue;
    GradingOptimizationPlan::Unit unit;
    for (size_t m = 0; m < members.size(); ++m)
      if (find(m) == r) unit.members.push_back(m);
    // The unit's own mode: an infill takes its grading's (see above), so any member's will do; prefer a grading's.
    size_t lead = unit.members.front();
    for (const size_t m : unit.members)
      if (!members[m].infill) lead = m;
    if (mode[lead] == CadGradingGroupMember::Mode::Fixed) {
      plan->fixedMembers += static_cast<int>(unit.members.size());
      continue;
    }
    // Where the unit is drawn: its strips' vertices, and how far its source lines rise and fall.
    double zLo = 1e300, zHi = -1e300;
    for (const size_t m : unit.members) {
      if (members[m].strips)
        for (const auto& ring : *members[m].strips)
          for (size_t v = 0; v + 2 < ring.size(); v += 3) {
            unit.sampleXy.push_back(ring[v]);
            unit.sampleXy.push_back(ring[v + 1]);
          }
      std::vector<double> xyz;
      bool closed = false;
      if (FeatureLineXyz(st, defs[m] ? defs[m]->baselineId : members[m].gradingId, &xyz, &closed))
        for (size_t v = 2; v < xyz.size(); v += 3) zLo = std::min(zLo, xyz[v]), zHi = std::max(zHi, xyz[v]);
    }
    const size_t samples = unit.sampleXy.size() / 2;
    for (size_t v = 0; v < samples; ++v) unit.cx += unit.sampleXy[v * 2], unit.cy += unit.sampleXy[v * 2 + 1];
    if (samples > 0) unit.cx /= static_cast<double>(samples), unit.cy /= static_cast<double>(samples);
    const bool drawnFlat = !(zHi - zLo > 0.01);
    unit.tilts = mode[lead] == CadGradingGroupMember::Mode::ShiftTilt ||
                 (mode[lead] == CadGradingGroupMember::Mode::Auto && !drawnFlat);
    unit.basis = {{1.0, 0.0, 0.0}};
    if (unit.tilts) unit.basis.push_back({0.0, 1.0, 0.0}), unit.basis.push_back({0.0, 0.0, 1.0});
    std::vector<std::array<double, 3>> rows;
    for (const auto& pt : pinned[r]) rows.push_back({1.0, pt[0] - unit.cx, pt[1] - unit.cy});
    if (!rows.empty()) unit.basis = NullSpace(unit.basis, rows);
    if (unit.basis.empty() || samples == 0) {
      plan->heldMembers += static_cast<int>(unit.members.size());
      continue;
    }
    // The raise closest to a uniform 1 ft over the unit, and a step that moves it about 1 ft, by least squares.
    const size_t n = unit.basis.size();
    std::vector<std::vector<double>> normal(n, std::vector<double>(n, 0.0));
    std::vector<double> rhs(n, 0.0), sq(n, 0.0);
    for (size_t v = 0; v < samples; ++v) {
      const double dx = unit.sampleXy[v * 2] - unit.cx, dy = unit.sampleXy[v * 2 + 1] - unit.cy;
      std::vector<double> phi(n);
      for (size_t k = 0; k < n; ++k) phi[k] = unit.basis[k][0] + unit.basis[k][1] * dx + unit.basis[k][2] * dy;
      for (size_t i = 0; i < n; ++i) {
        rhs[i] += phi[i];
        sq[i] += phi[i] * phi[i];
        for (size_t k = 0; k < n; ++k) normal[i][k] += phi[i] * phi[k];
      }
    }
    unit.raise = SolveSmall(normal, rhs);
    for (size_t k = 0; k < n; ++k)
      unit.stepScale.push_back(sq[k] > 0.0 ? 1.0 / std::sqrt(sq[k] / static_cast<double>(samples)) : 0.0);
    unit.name = FeatureLineName(st, defs[lead] ? defs[lead]->baselineId : members[lead].gradingId);
    for (const size_t m : unit.members) {
      plan->moves[m] = true;
      plan->unitOf[m] = static_cast<int>(plan->units.size());
    }
    plan->shapeSize += n;
    plan->units.push_back(std::move(unit));
  }
  if (plan->fixedMembers + plan->heldMembers == static_cast<int>(members.size()))
    return refuse("Every member of \"" + group.name + "\" is Fixed" +
                  (plan->heldMembers > 0 ? std::string(" or held by a lock") : std::string()) +
                  ", so nothing can move.");
  ResolveGradingRules(st, group, defs, plan.get());
  if (rigid) return plan;  // v1: only the group's strips move; no source line is read or written

  std::map<std::uint64_t, std::shared_ptr<const RedaylightTarget>> targets;
  const auto targetFor = [&](std::uint64_t surfaceId) -> std::shared_ptr<const RedaylightTarget> {
    if (surfaceId == 0 || surfaceId == groupId) return nullptr;
    if (const auto it = targets.find(surfaceId); it != targets.end()) return it->second;
    std::shared_ptr<const RedaylightTarget> made;
    for (size_t i = 0; i < st.drawing.cadSurfaces.size() && i < st.drawing.cadSurfaceAttrs.size(); ++i)
      if (st.drawing.cadSurfaceAttrs[i].id == surfaceId) made = MakeTarget(st, st.drawing.cadSurfaces[i]);
    targets[surfaceId] = made;
    return made;
  };
  std::vector<std::uint64_t> frozenLines;  // lines of Fixed members, which nothing may move
  const auto raise = [&](std::uint64_t id, size_t member) {
    std::vector<double> xyz;
    bool closed = false;
    if (!FeatureLineXyz(st, id, &xyz, &closed) ||
        std::find(plan->raisedLines.begin(), plan->raisedLines.end(), id) != plan->raisedLines.end())
      return;
    plan->raisedLines.push_back(id);
    plan->raisedUnit.push_back(plan->unitOf[member]);
  };

  // Gradings first, so infills can find the lines they follow.
  for (size_t m = 0; m < members.size(); ++m) {
    const auto& member = members[m];
    if (member.infill) continue;
    const CadGradingDefinition* def = defs[m];
    if (!plan->moves[m]) {
      AddOnce(frozenLines, member.gradingId);
      if (def) AddOnce(frozenLines, def->baselineId);
      continue;
    }
    GradingOptimizationPlan::Graded graded;
    std::vector<double> daylight;
    bool daylightClosed = false;
    const bool usable =
        edge[m] == CadGradingGroupMember::Edge::Slope && def &&
        FeatureLineXyz(st, def->baselineId, &graded.baselineLocal, &graded.closed) &&
        FeatureLineXyz(st, member.gradingId, &daylight, &daylightClosed) &&
        daylight.size() == graded.baselineLocal.size() && daylightClosed == graded.closed;
    if (usable)
      graded.target = def->target == CadGradingDefinition::Target::Surface ? targetFor(def->surfaceId) : nullptr;
    if (!usable || (def->target == CadGradingDefinition::Target::Surface && !graded.target)) {
      // A hard edge, by choice or because there is nothing to re-run: the member moves whole, footprint and all.
      ++plan->hardEdges;
      raise(member.gradingId, m);
      if (def) raise(def->baselineId, m);
      continue;
    }
    graded.member = m;
    graded.daylightId = member.gradingId;
    graded.baselineId = def->baselineId;
    graded.name = FeatureLineName(st, member.gradingId);
    graded.def = *def;
    plan->graded.push_back(std::move(graded));
  }
  for (const auto& graded : plan->graded) raise(graded.baselineId, graded.member);

  for (size_t m = 0; m < members.size(); ++m) {
    const auto& member = members[m];
    if (!member.infill) continue;
    if (!plan->moves[m]) {
      AddOnce(frozenLines, member.gradingId);
      continue;
    }
    bool linked = false;
    for (size_t g = 0; g < plan->graded.size() && !linked; ++g) {
      const auto& graded = plan->graded[g];
      if (member.gradingId != graded.baselineId && member.gradingId != graded.daylightId) continue;
      if (!graded.closed) break;  // an infill boundary must be a ring; leave it to move whole
      plan->linked.push_back({m, g, member.gradingId == graded.baselineId});
      linked = true;
    }
    if (!linked) raise(member.gradingId, m);
  }

  // A daylight line that some other member also moves would be moved twice: chained gradings need level B's
  // per-member moves.
  for (const auto& graded : plan->graded)
    if (std::find(plan->raisedLines.begin(), plan->raisedLines.end(), graded.daylightId) != plan->raisedLines.end())
      return refuse("\"" + graded.name +
                    "\" is also the baseline or boundary of another member. Re-daylight cannot move chained "
                    "gradings yet; use Rigid.");
  for (const std::uint64_t id : frozenLines) {
    const bool moved = std::find(plan->raisedLines.begin(), plan->raisedLines.end(), id) != plan->raisedLines.end() ||
                       std::any_of(plan->graded.begin(), plan->graded.end(),
                                   [id](const auto& g) { return g.daylightId == id; });
    if (moved)
      return refuse("\"" + FeatureLineName(st, id) +
                    "\" belongs to a Fixed member and to one that moves. Make both Fixed, or neither.");
  }
  return plan;
}

std::shared_ptr<const CadTin> BuildMovedGradingGroup(const GradingOptimizationPlan& plan, const GradingMove& move,
                                                     std::string* why) {
  MoveTrial trial;
  if (!RunTrial(plan, move, &trial, why)) return nullptr;
  return trial.tin;
}

std::shared_ptr<const CadTin> BuildMovedGradingGroup(const GradingOptimizationPlan& plan, double offsetFt,
                                                     std::string* why) {
  return BuildMovedGradingGroup(plan, GradingMove{{}, offsetFt}, why);
}

GradingPlanCounts CountGradingPlan(const GradingOptimizationPlan& plan) {
  return {static_cast<int>(plan.graded.size()), plan.hardEdges, plan.fixedMembers, plan.heldMembers};
}

GoSurvey::Terrain::GradingOptimizationResult OptimizeGradingGroup(
    const GradingOptimizationPlan& plan, const CadTin& ground, double targetNetFt3, double toleranceFt3,
    const std::atomic<bool>* cancel,
    const std::function<void(const GoSurvey::Terrain::GradingOptimizationStep&)>& onStep) {
  std::string lastWhy;
  const auto volumeAt = [&](double offset, SurfaceVolumeResult* volume) {
    MoveTrial trial;
    if (!RunTrial(plan, GradingMove{{}, offset}, &trial, &lastWhy)) return false;
    *volume = ComputeSurfaceVolume(ground.vertsXyz, ground.indices, trial.tin->vertsXyz, trial.tin->indices);
    return true;
  };
  auto result = GoSurvey::Terrain::OptimizeGradingOffset(volumeAt, targetNetFt3, toleranceFt3, cancel, onStep);
  if (!result.succeeded && !result.cancelled && !lastWhy.empty()) {
    lastWhy[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(lastWhy[0])));
    result.message = lastWhy;
  }
  return result;
}

bool ApplyGradingOptimization(AppCommandState& st, size_t groupIx, const GradingOptimizationPlan& plan,
                              const GradingMove& move, const CadGradingOptimizeSettings& settings,
                              std::vector<std::string>& log) {
  MoveTrial trial;
  std::string why;
  if (!RunTrial(plan, move, &trial, &why)) {
    log.push_back("GRADINGOPTIMIZE - nothing changed; " + why);
    return false;
  }
  // The plan was made from this drawing a moment ago, but check every line it writes is still where it was.
  std::vector<size_t> raised, daylights;
  for (const std::uint64_t id : plan.raisedLines) {  // parallel to plan.raisedUnit
    std::vector<double> xyz;
    bool closed = false;
    size_t li = 0;
    if (!FeatureLineXyz(st, id, &xyz, &closed, &li)) {
      log.push_back("GRADINGOPTIMIZE - nothing changed; a source feature line is gone.");
      return false;
    }
    raised.push_back(li);
  }
  for (size_t g = 0; g < plan.graded.size(); ++g) {
    std::vector<double> xyz;
    bool closed = false;
    size_t li = 0;
    if (!FeatureLineXyz(st, plan.graded[g].daylightId, &xyz, &closed, &li) ||
        xyz.size() != trial.daylights[g].size()) {
      log.push_back("GRADINGOPTIMIZE - nothing changed; the daylight line of \"" + plan.graded[g].name +
                    "\" changed.");
      return false;
    }
    daylights.push_back(li);
  }
  CadSurface candidate = st.drawing.cadSurfaces[groupIx];
  candidate.gradingMembers = std::move(trial.members);
  candidate.gradingOptimize = settings;
  std::vector<std::string> buildLog;
  if (!BuildSurfaceFromSources(st, candidate, buildLog)) {
    for (const std::string& line : buildLog) log.push_back(line);
    log.push_back("GRADINGOPTIMIZE - nothing changed; the moved group could not be built.");
    return false;
  }

  PushUndoSnapshot(st, "Grading optimization");
  auto& verts = st.drawing.featureLineVerts;
  const auto moves = UnitMoves(plan, move);
  for (size_t i = 0; i < raised.size(); ++i) {
    if (plan.raisedUnit[i] < 0) continue;
    const size_t li = raised[i], u = static_cast<size_t>(plan.raisedUnit[i]);
    for (int v = st.drawing.featureLineOffsets[li]; v < st.drawing.featureLineOffsets[li + 1]; ++v) {
      double* p = &verts[static_cast<size_t>(v) * 3];
      p[2] += UnitDelta(plan, moves, u, p[0], p[1]);
    }
  }
  for (size_t g = 0; g < daylights.size(); ++g)
    std::copy(trial.daylights[g].begin(), trial.daylights[g].end(),
              verts.begin() + static_cast<std::ptrdiff_t>(st.drawing.featureLineOffsets[daylights[g]]) * 3);
  st.drawing.cadSurfaces[groupIx] = std::move(candidate);
  BumpCadGpuCache(st);
  MarkVolumeSurfacesDirtyForParent(st, st.drawing.cadSurfaces[groupIx].name);
  RefreshSurfaceDependentsAfterReplacement(st, groupIx, log);  // labels, profiles, draped entities follow
  st.drawing.cadSurfaces[groupIx].builtAtRevision = st.cadGpuRevision;
  return true;
}

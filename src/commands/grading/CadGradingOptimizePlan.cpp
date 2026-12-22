// ADR-0019: how Grading Optimization moves a grading group.
//
// A plan resolves the group's members and sources once, on the UI thread, into plain data. Members that are one feature
// (a grading, the infill on its line, gradings built on its daylight line) form a unit, and each unit moves on its own:
// up or down, and tilted when its mode allows. A trial moves every unit by its share of a move: a Slope member re-runs
// its daylight against its own target exactly as GRADING would, a Hard-edge member moves whole, and a Fixed member
// stays. It then builds the group surface, all without touching drawing state, so the window can run trials on a
// worker. Apply runs the winning trial again and writes it back to the feature lines and the group as one undo step,
// after checking that every line it writes is still as the plan read it. Rigid is the v1 behaviour: only the group's
// strips move.

#include "CadCommandsInternal.hpp"
#include "grading/CadGradingPlanInternal.hpp"
#include "surface/CadSurfaceInternal.hpp"

#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Terrain/gradingoptimize.hpp>
#include <GoSurvey/Terrain/surfacevolume.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr double kLockMatchFt = 1e-6;  ///< a lock holds the vertex at exactly the point it was placed on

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
  return GradingLineName(st, id, "grading " + std::to_string(id));
}

/// \p xyz with every vertex moved by unit \p u.
std::vector<double> Moved(const GradingOptimizationPlan& plan, const std::vector<std::array<double, 3>>& moves, int u,
                          std::vector<double> xyz) {
  if (u < 0) return xyz;
  for (size_t v = 0; v + 2 < xyz.size(); v += 3) xyz[v + 2] += UnitDelta(plan, moves, static_cast<size_t>(u), xyz[v], xyz[v + 1]);
  return xyz;
}

/// A basis for the moves c (in \p basis's coefficients) that leave every row of \p rows at zero: each row is
/// (1, x - cx, y - cy) for a point that must not move further. Gaussian elimination on the k x n system.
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

/// A point a unit must move by exactly \p dz: 0 for a locked vertex, the rise to its rim for a Fixed-rim drain.
struct Pin {
  double x = 0.0, y = 0.0, dz = 0.0;
};
constexpr double kPinMissFt = 1e-4;  ///< a pin the unit's move misses by more than this is not met

/// The move of \p basis that meets \p pins with the least change over the unit's sample points: the pins are weighted
/// far above the samples, so they are met (by least squares when they conflict) and the samples settle the rest.
std::array<double, 3> PinnedMove(const std::vector<std::array<double, 3>>& basis, const std::vector<Pin>& pins,
                                 const std::vector<double>& sampleXy, double cx, double cy) {
  std::array<double, 3> out{0.0, 0.0, 0.0};
  const size_t n = basis.size();
  if (n == 0 || std::none_of(pins.begin(), pins.end(), [](const Pin& p) { return std::abs(p.dz) > 1e-12; }))
    return out;
  const auto phi = [&](double x, double y) {
    std::vector<double> f(n);
    for (size_t k = 0; k < n; ++k) f[k] = basis[k][0] + basis[k][1] * (x - cx) + basis[k][2] * (y - cy);
    return f;
  };
  std::vector<std::vector<double>> samples(n, std::vector<double>(n, 0.0)), pinned(n, std::vector<double>(n, 0.0));
  std::vector<double> rhs(n, 0.0);
  double traceSamples = 0.0, tracePins = 0.0;
  for (size_t v = 0; v + 1 < sampleXy.size(); v += 2) {
    const auto f = phi(sampleXy[v], sampleXy[v + 1]);
    for (size_t i = 0; i < n; ++i)
      for (size_t k = 0; k < n; ++k) samples[i][k] += f[i] * f[k];
  }
  for (const Pin& p : pins) {
    const auto f = phi(p.x, p.y);
    for (size_t i = 0; i < n; ++i) {
      rhs[i] += f[i] * p.dz;
      for (size_t k = 0; k < n; ++k) pinned[i][k] += f[i] * f[k];
    }
  }
  for (size_t i = 0; i < n; ++i) traceSamples += samples[i][i], tracePins += pinned[i][i];
  const double w = 1e8 * std::max(traceSamples, 1.0) / std::max(tracePins, 1e-30);
  std::vector<std::vector<double>> m(n, std::vector<double>(n, 0.0));
  for (size_t i = 0; i < n; ++i) {
    rhs[i] *= w;
    for (size_t k = 0; k < n; ++k) m[i][k] = w * pinned[i][k] + samples[i][k];
  }
  const std::vector<double> c = SolveSmall(m, rhs);
  for (size_t k = 0; k < n; ++k)
    for (int j = 0; j < 3; ++j) out[j] += c[k] * basis[k][j];
  return out;
}

/// The mode a feature moves by: the most restrictive of its members' (Fixed, then Shift, then Auto, then Shift + tilt).
/// An infill takes the mode of the grading it follows, so its own setting only counts when it stands alone.
CadGradingGroupMember::Mode FeatureMode(const std::vector<CadGradingGroupMember>& members,
                                        const std::vector<size_t>& unitMembers) {
  using Mode = CadGradingGroupMember::Mode;
  const auto rank = [](Mode m) {
    switch (m) {
      case Mode::Fixed: return 0;
      case Mode::Shift: return 1;
      case Mode::Auto: return 2;
      case Mode::ShiftTilt: return 3;
    }
    return 2;
  };
  const bool anyGrading =
      std::any_of(unitMembers.begin(), unitMembers.end(), [&](size_t m) { return !members[m].infill; });
  Mode mode = Mode::ShiftTilt;
  for (const size_t m : unitMembers)
    if ((!anyGrading || !members[m].infill) && rank(members[m].mode) < rank(mode)) mode = members[m].mode;
  return mode;
}

/// The edge each member moves with: an infill on a grading's baseline or daylight line takes the grading's.
std::vector<CadGradingGroupMember::Edge> MemberEdges(const std::vector<CadGradingGroupMember>& members,
                                                     const std::vector<const CadGradingDefinition*>& defs) {
  std::vector<CadGradingGroupMember::Edge> edge(members.size());
  for (size_t m = 0; m < members.size(); ++m) {
    edge[m] = members[m].edge;
    if (!members[m].infill) continue;
    for (size_t g = 0; g < members.size(); ++g)
      if (defs[g] && (members[m].gradingId == defs[g]->baselineId || members[m].gradingId == members[g].gradingId)) {
        edge[m] = members[g].edge;
        break;
      }
  }
  return edge;
}

/// Each feature's members, keyed by its root (see GradingFeatureRoots).
std::map<size_t, std::vector<size_t>> Features(const std::vector<size_t>& roots) {
  std::map<size_t, std::vector<size_t>> out;
  for (size_t m = 0; m < roots.size(); ++m) out[roots[m]].push_back(m);
  return out;
}

void AddOnce(std::vector<std::uint64_t>& lines, std::uint64_t id) {
  if (id != 0 && std::find(lines.begin(), lines.end(), id) == lines.end()) lines.push_back(id);
}

/// Folds \p bytes into the FNV-1a hash \p h.
void HashBytes(std::uint64_t* h, const void* bytes, size_t size) {
  const auto* p = static_cast<const unsigned char*>(bytes);
  for (size_t i = 0; i < size; ++i) *h = (*h ^ p[i]) * 1099511628211ull;
}

/// FNV over 8-byte words: whole triangulations are hashed twice a second, so byte by byte is too slow.
void HashWords(std::uint64_t* h, const void* bytes, size_t size) {
  const auto* p = static_cast<const unsigned char*>(bytes);
  size_t i = 0;
  for (; i + 8 <= size; i += 8) {
    std::uint64_t word = 0;
    std::memcpy(&word, p + i, 8);
    *h = (*h ^ word) * 1099511628211ull;
  }
  HashBytes(h, p + i, size - i);
  HashBytes(h, &size, sizeof size);
}

void HashTin(std::uint64_t* h, const CadTin* tin) {
  if (!tin) return HashBytes(h, "-", 1);
  HashWords(h, tin->vertsXyz.data(), tin->vertsXyz.size() * sizeof(double));
  HashWords(h, tin->indices.data(), tin->indices.size() * sizeof(std::uint32_t));
}

}  // namespace

std::vector<std::array<double, 3>> UnitMoves(const GradingOptimizationPlan& plan, const GradingMove& move) {
  std::vector<std::array<double, 3>> out(plan.units.size(), {0.0, 0.0, 0.0});
  size_t at = 0;
  for (size_t u = 0; u < plan.units.size(); ++u) {
    const auto& unit = plan.units[u];
    out[u] = unit.particular;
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
  trial->unitMoves = UnitMoves(plan, move);
  const auto& moves = trial->unitMoves;
  trial->members = plan.members;
  trial->daylights.assign(plan.graded.size(), {});
  std::vector<std::vector<double>> baselines(plan.graded.size());
  std::vector<bool> done(plan.members.size(), false);
  for (size_t g = 0; g < plan.graded.size(); ++g) {  // a parent comes before the gradings built on it
    const auto& graded = plan.graded[g];
    baselines[g] = graded.parent >= 0 ? trial->daylights[static_cast<size_t>(graded.parent)]
                                      : Moved(plan, moves, plan.unitOf[graded.member], graded.baselineLocal);
    const std::vector<double>& baseline = baselines[g];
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
    std::vector<double> ring = link.baseline ? baselines[link.graded] : trial->daylights[link.graded];
    trial->members[link.member].strips =
        std::make_shared<const std::vector<std::vector<double>>>(std::vector<std::vector<double>>{std::move(ring)});
    done[link.member] = true;
  }
  for (size_t m = 0; m < trial->members.size(); ++m) {
    if (plan.moves[m] && trial->members[m].spots)
      trial->members[m].spots = std::make_shared<const std::vector<double>>(
          Moved(plan, moves, plan.unitOf[m], *trial->members[m].spots));
    if (plan.moves[m] && trial->members[m].breaklines) {
      auto lines = *trial->members[m].breaklines;
      for (auto& line : lines) line = Moved(plan, moves, plan.unitOf[m], std::move(line));
      trial->members[m].breaklines = std::make_shared<const std::vector<std::vector<double>>>(std::move(lines));
    }
    if (done[m] || !plan.moves[m] || !trial->members[m].strips) continue;
    auto strips = *trial->members[m].strips;
    for (auto& strip : strips) strip = Moved(plan, moves, plan.unitOf[m], std::move(strip));
    trial->members[m].strips = std::make_shared<const std::vector<std::vector<double>>>(std::move(strips));
  }
  std::string buildWhy;
  trial->tin = BuildGradingGroupTin(trial->members, plan.drains, plan.originX, plan.originY, &buildWhy);
  if (!trial->tin && why) *why = "the moved group could not be built: " + buildWhy + ".";
  return trial->tin != nullptr;
}

SurfaceVolumeResult TrialVolumes(const GradingOptimizationPlan& plan, const CadTin& ground, const MoveTrial& trial) {
  (void)plan;  // the sumps are in the trial's surface, so its volume is the whole answer
  return ComputeSurfaceVolume(ground.vertsXyz, ground.indices, trial.tin->vertsXyz, trial.tin->indices);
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

std::vector<const CadGradingDefinition*> GradingMemberDefinitions(const AppCommandState& st, const CadSurface& group) {
  std::vector<const CadGradingDefinition*> defs;
  for (const CadGradingGroupMember& m : group.gradingMembers) {
    const CadGradingDefinition* def = nullptr;
    const int ix = m.infill ? -1 : FindEntityIndexById(st.drawing.featureLineAttrs, m.gradingId);
    if (ix >= 0 && static_cast<size_t>(ix) < st.drawing.featureLineInfo.size() &&
        st.drawing.featureLineInfo[static_cast<size_t>(ix)].grading)
      def = &*st.drawing.featureLineInfo[static_cast<size_t>(ix)].grading;
    defs.push_back(def);
  }
  return defs;
}

std::vector<size_t> GradingFeatureRoots(const std::vector<CadGradingGroupMember>& members,
                                        const std::vector<const CadGradingDefinition*>& defs) {
  std::vector<size_t> root(members.size());
  for (size_t m = 0; m < members.size(); ++m) root[m] = m;
  const auto find = [&root](size_t m) {
    while (root[m] != m) m = root[m] = root[root[m]];
    return m;
  };
  for (size_t m = 0; m < members.size(); ++m)
    for (size_t g = 0; g < members.size(); ++g) {
      if (g == m || !defs[g]) continue;
      // An infill on the grading's baseline or daylight line, or a grading built on its daylight line.
      const bool infillOn = members[m].infill && (members[m].gradingId == defs[g]->baselineId ||
                                                  members[m].gradingId == members[g].gradingId);
      const bool chained = defs[m] && defs[m]->baselineId == members[g].gradingId;
      if (infillOn || chained) root[find(m)] = find(g);
    }
  for (size_t m = 0; m < members.size(); ++m) root[m] = find(m);
  return root;
}

std::string GradingLineName(const AppCommandState& st, std::uint64_t id, const std::string& fallback) {
  const int ix = FindEntityIndexById(st.drawing.featureLineAttrs, id);
  if (ix >= 0 && static_cast<size_t>(ix) < st.drawing.featureLineInfo.size() &&
      !st.drawing.featureLineInfo[static_cast<size_t>(ix)].name.empty())
    return st.drawing.featureLineInfo[static_cast<size_t>(ix)].name;
  return fallback;
}

std::vector<size_t> GradingMembersOnLine(const std::vector<CadGradingGroupMember>& members,
                                         const std::vector<const CadGradingDefinition*>& defs, std::uint64_t id,
                                         GradingLineMatch match) {
  std::vector<size_t> own, built;
  for (size_t m = 0; m < members.size(); ++m) {
    if (members[m].gradingId == id) own.push_back(m);
    else if (m < defs.size() && defs[m] && defs[m]->baselineId == id) built.push_back(m);
  }
  if (match == GradingLineMatch::OwnFirst) return own.empty() ? built : own;
  own.insert(own.end(), built.begin(), built.end());
  std::sort(own.begin(), own.end());
  return own;
}

std::vector<std::uint64_t> GradingMemberLines(const AppCommandState& st, const CadSurface& group) {
  std::vector<std::uint64_t> lines;
  const auto defs = GradingMemberDefinitions(st, group);
  for (size_t m = 0; m < group.gradingMembers.size(); ++m) {
    AddOnce(lines, group.gradingMembers[m].gradingId);
    if (defs[m]) AddOnce(lines, defs[m]->baselineId);
  }
  return lines;
}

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

bool GradingLockElevation(const AppCommandState& st, const CadGradingVertexLock& lock, double* z) {
  std::vector<double> xyz;
  bool closed = false;
  size_t v = 0;
  if (!FeatureLineXyz(st, lock.lineId, &xyz, &closed) || !FeatureLineVertexAt(xyz, lock.x, lock.y, kLockMatchFt, &v))
    return false;
  *z = xyz[v * 3 + 2];
  return true;
}

std::vector<GradingLockMark> GradingGroupLockMarks(const AppCommandState& st, const CadSurface& group) {
  std::vector<GradingLockMark> out;
  for (const CadGradingVertexLock& lock : group.gradingLocks)
    if (double z = 0.0; GradingLockElevation(st, lock, &z)) out.push_back({lock.x, lock.y, z, false});
  const auto& members = group.gradingMembers;
  for (const auto& [root, unitMembers] : Features(GradingFeatureRoots(members, GradingMemberDefinitions(st, group)))) {
    if (FeatureMode(members, unitMembers) != CadGradingGroupMember::Mode::Fixed) continue;
    GradingLockMark mark;
    mark.wholeMember = true;
    size_t n = 0;
    for (const size_t m : unitMembers)
      if (members[m].strips)
        for (const auto& ring : *members[m].strips)
          for (size_t v = 0; v + 2 < ring.size(); v += 3, ++n) mark.x += ring[v], mark.y += ring[v + 1], mark.z += ring[v + 2];
    if (n == 0) continue;
    mark.x /= static_cast<double>(n), mark.y /= static_cast<double>(n), mark.z /= static_cast<double>(n);
    out.push_back(mark);
  }
  return out;
}

std::vector<double> GradingDrainOutletsXy(const AppCommandState& st) {
  std::vector<double> out;
  for (const CadDrain& drain : st.drawing.drains) out.insert(out.end(), {drain.x, drain.y});
  return out;
}

std::vector<GradingDrainMark> GradingGroupDrainMarks(const AppCommandState& st, const CadSurface& group) {
  std::vector<GradingDrainMark> out;
  for (const CadDrain& drain : st.drawing.drains)
    if (std::any_of(group.gradingMembers.begin(), group.gradingMembers.end(),
                    [&](const CadGradingGroupMember& m) { return MemberCovers(m, drain.x, drain.y); }))
      out.push_back({drain.name, drain.x, drain.y, drain.rim == CadDrain::Rim::Fixed});
  return out;
}

double GradingDrainElevation(const AppCommandState& st, const CadDrain& drain) {
  // The grade under the drain on a grading group, which a sump has already sunk to the rim.
  for (const CadSurface& s : st.drawing.cadSurfaces) {
    if (!s.gradingGroup || !s.tin) continue;
    const auto& v = s.tin->vertsXyz;
    const auto& ix = s.tin->indices;
    for (size_t t = 0; t + 2 < ix.size(); t += 3) {
      const double* a = &v[static_cast<size_t>(ix[t]) * 3];
      const double* b = &v[static_cast<size_t>(ix[t + 1]) * 3];
      const double* c = &v[static_cast<size_t>(ix[t + 2]) * 3];
      const double d = (b[1] - c[1]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[1] - c[1]);
      if (std::abs(d) < 1e-12) continue;
      const double l1 = ((b[1] - c[1]) * (drain.x - c[0]) + (c[0] - b[0]) * (drain.y - c[1])) / d;
      const double l2 = ((c[1] - a[1]) * (drain.x - c[0]) + (a[0] - c[0]) * (drain.y - c[1])) / d;
      const double l3 = 1.0 - l1 - l2;
      if (l1 >= -1e-9 && l2 >= -1e-9 && l3 >= -1e-9) return l1 * a[2] + l2 * b[2] + l3 * c[2];
    }
  }
  if (drain.rim == CadDrain::Rim::Fixed) return drain.rimFt;
  if (drain.hasRange) return 0.5 * (drain.rimMinFt + drain.rimMaxFt);
  return 0.0;
}

std::string GradingOptimizationInputsSignature(const AppCommandState& st) {
  std::uint64_t h = 1469598103934665603ull;
  const auto num = [&h](double v) { HashBytes(&h, &v, sizeof v); };
  const auto text = [&h](const std::string& s) {
    HashBytes(&h, s.data(), s.size());
    HashBytes(&h, "|", 1);
  };
  const auto line = [&](std::uint64_t id) {
    HashBytes(&h, &id, sizeof id);
    std::vector<double> xyz;
    bool closed = false;
    const bool found = FeatureLineXyz(st, id, &xyz, &closed);
    num(found);
    num(closed);
    if (found && !xyz.empty()) HashWords(&h, xyz.data(), xyz.size() * sizeof(double));
  };
  for (const CadSurface& s : st.drawing.cadSurfaces) {
    text(s.name);
    HashTin(&h, s.tin.get());  // by content: a rebuilt surface may reuse a freed one's address
    if (!s.gradingGroup) continue;
    num(s.gradingRulesSet ? 1.0 : 0.0);
    for (const CadGradingRule& r : s.gradingRules) {
      num(static_cast<double>(r.kind)), num(r.must), num(static_cast<double>(r.a)), num(static_cast<double>(r.b));
      num(r.x1), num(r.y1), num(r.x2), num(r.y2), num(r.v1), num(r.v2), num(r.points);
      text(r.drain);
    }
    for (const CadGradingVertexLock& l : s.gradingLocks) num(l.x), num(l.y), num(static_cast<double>(l.lineId));
    for (const CadGradingDrainageArea& a : s.gradingAreas) {
      line(a.lineId);
      text(a.drain);
    }
    for (const CadGradingGroupMember& m : s.gradingMembers) {
      num(static_cast<double>(m.gradingId)), num(static_cast<double>(m.mode)), num(static_cast<double>(m.edge));
      if (m.strips)
        for (const auto& strip : *m.strips) HashWords(&h, strip.data(), strip.size() * sizeof(double));
      if (m.spots) HashWords(&h, m.spots->data(), m.spots->size() * sizeof(double));
      if (m.breaklines)
        for (const auto& xyz : *m.breaklines) HashWords(&h, xyz.data(), xyz.size() * sizeof(double));
      for (const std::uint64_t id : m.breaklineIds) line(id);
      for (const auto& outlet : m.outlets) HashWords(&h, outlet.data(), outlet.size() * sizeof(double));
    }
    for (const std::uint64_t id : GradingMemberLines(st, s)) line(id);
  }
  for (const CadDrain& d : st.drawing.drains) {
    text(d.name);
    num(d.x), num(d.y), num(static_cast<double>(d.rim)), num(d.rimFt), num(d.hasRange), num(d.rimMinFt);
    num(d.rimMaxFt), num(d.sumpDepthFt), num(d.sumpRadiusFt);
  }
  return std::to_string(h);
}

std::string ResolveGradingDrainageAreas(const AppCommandState& st, const CadSurface& group,
                                         std::vector<GradingOptimizationPlan::DrainArea>* areas) {
  const auto& drains = st.drawing.drains;
  std::string stale;
  for (const CadGradingDrainageArea& a : group.gradingAreas) {
    const auto d = std::find_if(drains.begin(), drains.end(),
                                [&a](const CadDrain& drain) { return drain.name == a.drain; });
    std::vector<double> xyz;
    bool closed = false;
    if (d == drains.end() || !FeatureLineXyz(st, a.lineId, &xyz, &closed) || !closed || xyz.size() < 9) {
      if (stale.empty())
        stale = "The drainage area \"" + FeatureLineName(st, a.lineId) + "\" to drain \"" + a.drain +
                "\" has lost its drain or its closed line. Remove it with GRADINGGROUP " + group.name +
                ", Unarea " + a.drain + " to clear the areas assigned to that drain.";
      continue;
    }
    GradingOptimizationPlan::DrainArea area;
    area.drain = static_cast<size_t>(d - drains.begin());
    for (size_t v = 0; v + 2 < xyz.size(); v += 3) area.ring.emplace_back(xyz[v], xyz[v + 1]);
    areas->push_back(std::move(area));
  }
  return stale;
}

std::shared_ptr<const GradingOptimizationPlan> PrepareGradingOptimizationPlan(const AppCommandState& st,
                                                                              const std::string& groupName,
                                                                              bool rigid, std::string* why, bool drainage) {
  using Mode = CadGradingGroupMember::Mode;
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

  const std::vector<const CadGradingDefinition*> defs = GradingMemberDefinitions(st, group);
  const std::vector<size_t> roots = GradingFeatureRoots(members, defs);
  const std::vector<CadGradingGroupMember::Edge> edge = MemberEdges(members, defs);
  // A member a Fall rule names must be free to tilt, even when it is drawn flat.
  std::vector<bool> falls(members.size(), false);
  for (const CadGradingRule& rule : EffectiveGradingRules(group))
    if (rule.kind == CadGradingRule::Kind::Fall)
      for (const size_t m : GradingMembersOnLine(members, defs, rule.a, GradingLineMatch::OwnFirst)) falls[roots[m]] = true;

  // Locks are Must (ADR-0019): a locked vertex may not move, and a Fixed rim on a member must meet the grade (its rim
  // plus its sump). Each pins its feature's move; a Shift feature meets them by its raise alone, a tilting one also by
  // its tilt.
  const double ox = st.drawing.worldDocumentOriginX, oy = st.drawing.worldDocumentOriginY;
  std::map<size_t, std::vector<Pin>> pins;  // by feature root
  const auto pinFeatures = [&](double x, double y, double dz, const auto& onMember) {
    std::vector<size_t> hit;
    for (size_t m = 0; m < members.size(); ++m)
      if (onMember(m) && std::find(hit.begin(), hit.end(), roots[m]) == hit.end()) hit.push_back(roots[m]);
    for (const size_t r : hit) pins[r].push_back({x, y, dz});
  };
  for (const CadGradingVertexLock& lock : group.gradingLocks) {
    double z = 0.0;
    if (!GradingLockElevation(st, lock, &z))
      return refuse("The lock at " + FormatLinear(lock.x + ox, 4) + ", " + FormatLinear(lock.y + oy, 4) +
                    " is no longer on a vertex of \"" + FeatureLineName(st, lock.lineId) + "\". Unlock it with "
                    "GRADINGGROUP " + group.name + ", Unlock " + FormatLinear(lock.x + ox, 4) + " " +
                    FormatLinear(lock.y + oy, 4) + ".");
    plan->lockXy.push_back({lock.x, lock.y});
    const std::vector<size_t> locked = GradingMembersOnLine(members, defs, lock.lineId, GradingLineMatch::OwnFirst);
    pinFeatures(lock.x, lock.y, 0.0,
                [&](size_t m) { return std::find(locked.begin(), locked.end(), m) != locked.end(); });
  }
  // The group as it builds now, sumps sunk, as every trial builds it: the bottom of a sump is the drain's rim.
  plan->drains = st.drawing.drains;
  if (std::string stale = ResolveGradingDrainageAreas(st, group, &plan->drainAreas); drainage && !stale.empty())
    return refuse(std::move(stale));
  std::string baseWhy;
  const std::shared_ptr<CadTin> base = BuildGradingGroupTin(members, plan->drains, plan->originX, plan->originY, &baseWhy);
  std::unique_ptr<TinSurfaceQuery> drawn;
  if (base) drawn = std::make_unique<TinSurfaceQuery>(base->vertsXyz, base->indices);
  for (const CadDrain& drain : plan->drains) {
    const bool onGroup = std::any_of(members.begin(), members.end(),
                                     [&](const CadGradingGroupMember& m) { return MemberCovers(m, drain.x, drain.y); });
    if (!onGroup || drain.rim != CadDrain::Rim::Fixed) continue;
    double z = 0.0;
    if (!drawn || !drawn->elevationAt(drain.x, drain.y, &z))
      return refuse("Drain \"" + drain.name + "\" has a Fixed rim but no grade under it on \"" + group.name + "\"" +
                    (baseWhy.empty() ? std::string() : " (" + baseWhy + ")") +
                    ". Move it onto the group, or give it a Range rim.");
    const double dz = drain.rimFt - z;
    pinFeatures(drain.x, drain.y, dz, [&](size_t m) { return MemberCovers(members[m], drain.x, drain.y); });
  }

  plan->moves.assign(members.size(), false);
  plan->unitOf.assign(members.size(), -1);
  for (const auto& member : members) plan->memberNames.push_back(FeatureLineName(st, member.gradingId));
  plan->drainable.assign(members.size(), false);
  plan->ringLine.assign(members.size(), 0);
  plan->ringLineXyz.assign(members.size(), {});
  for (const auto& [root, unitMembers] : Features(roots)) {
    GradingOptimizationPlan::Unit unit;
    unit.members = unitMembers;
    size_t lead = unit.members.front();  // name the unit after its first grading's baseline, else its infill
    for (const size_t m : unit.members)
      if (!members[m].infill) {
        lead = m;
        break;
      }
    unit.name = FeatureLineName(st, defs[lead] ? defs[lead]->baselineId : members[lead].gradingId);
    const Mode mode = FeatureMode(members, unit.members);
    for (const size_t m : unit.members) plan->drainable[m] = mode == Mode::Auto && members[m].infill;
    if (mode == Mode::Fixed) {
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
    if (samples == 0) {
      plan->heldMembers += static_cast<int>(unit.members.size());
      continue;
    }
    for (size_t v = 0; v < samples; ++v) unit.cx += unit.sampleXy[v * 2], unit.cy += unit.sampleXy[v * 2 + 1];
    unit.cx /= static_cast<double>(samples), unit.cy /= static_cast<double>(samples);
    const bool drawnFlat = !(zHi - zLo > 0.01);
    unit.tilts = mode == Mode::ShiftTilt || (mode == Mode::Auto && (!drawnFlat || falls[root]));
    unit.basis = {{1.0, 0.0, 0.0}};
    if (unit.tilts) unit.basis.push_back({0.0, 1.0, 0.0}), unit.basis.push_back({0.0, 0.0, 1.0});
    if (const auto it = pins.find(root); it != pins.end()) {
      std::vector<std::array<double, 3>> rows;
      for (const Pin& pin : it->second) rows.push_back({1.0, pin.x - unit.cx, pin.y - unit.cy});
      unit.particular = PinnedMove(unit.basis, it->second, unit.sampleXy, unit.cx, unit.cy);
      // Pins that no move of this unit meets together are solved by least squares; say so rather than miss one.
      for (const Pin& pin : it->second) {
        const double met = unit.particular[0] + unit.particular[1] * (pin.x - unit.cx) +
                           unit.particular[2] * (pin.y - unit.cy);
        if (std::abs(met - pin.dz) > kPinMissFt)
          return refuse("The locks and Fixed drain rims on \"" + unit.name + "\" disagree: no " +
                        (unit.tilts ? "shift and tilt" : "shift") + " of it meets them all (the one at " +
                        FormatLinear(pin.x + ox, 4) + ", " + FormatLinear(pin.y + oy, 4) + " would be " +
                        FormatLinear(std::abs(met - pin.dz), 4) + " ft off). Unlock a vertex, or change a rim.");
      }
      unit.basis = NullSpace(unit.basis, rows);
    }
    const bool pinnedStill = std::abs(unit.particular[0]) + std::abs(unit.particular[1]) +
                                 std::abs(unit.particular[2]) < 1e-12;
    if (unit.basis.empty() && pinnedStill) {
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
    for (const size_t m : unit.members) {
      plan->moves[m] = true;
      plan->unitOf[m] = static_cast<int>(plan->units.size());
    }
    plan->shapeSize += n;
    plan->units.push_back(std::move(unit));
  }
  const bool canDrain = drainage && std::any_of(plan->drainable.begin(), plan->drainable.end(), [](bool m) { return m; });
  if (!canDrain && plan->fixedMembers + plan->heldMembers == static_cast<int>(members.size()))
    return refuse("Every member of \"" + group.name + "\" is Fixed" +
                  (plan->heldMembers > 0 ? std::string(" or held by a lock") : std::string()) +
                  ", so nothing can move.");
  // The net target is met along the units' raise. When locks and Fixed drain rims pin every unit's height, that raise
  // lifts nothing, and no move can chase the target.
  const auto canLift = [&] {
    for (const auto& unit : plan->units) {
      const size_t samples = unit.sampleXy.size() / 2;
      double lift = 0.0;
      for (size_t v = 0; v < samples; ++v) {
        const double dx = unit.sampleXy[v * 2] - unit.cx, dy = unit.sampleXy[v * 2 + 1] - unit.cy;
        for (size_t k = 0; k < unit.basis.size(); ++k)
          lift += unit.raise[k] * (unit.basis[k][0] + unit.basis[k][1] * dx + unit.basis[k][2] * dy);
      }
      if (samples > 0 && std::abs(lift) / static_cast<double>(samples) > 1e-6) return true;
    }
    return false;
  };
  if (!canDrain && !canLift())
    return refuse("Locks and Fixed drain rims set the height of every member of \"" + group.name +
                  "\" that can move, so nothing is left free to reach the target. Unlock a vertex, or give a drain "
                  "a Range rim.");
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
    plan->raisedXyz.push_back(std::move(xyz));
  };

  // Gradings first, so infills can find the lines they follow, and parents before the gradings built on their
  // daylight lines, so a child re-runs from its parent's re-run daylight.
  std::vector<size_t> order;
  {
    std::vector<size_t> pending;
    for (size_t m = 0; m < members.size(); ++m)
      if (!members[m].infill) pending.push_back(m);
    const auto parentOf = [&](size_t m) -> int {
      if (!defs[m]) return -1;
      for (size_t g = 0; g < members.size(); ++g)
        if (g != m && !members[g].infill && members[g].gradingId == defs[m]->baselineId) return static_cast<int>(g);
      return -1;
    };
    while (!pending.empty()) {
      const auto ready = std::find_if(pending.begin(), pending.end(), [&](size_t m) {
        const int p = parentOf(m);
        return p < 0 || std::find(order.begin(), order.end(), static_cast<size_t>(p)) != order.end();
      });
      if (ready == pending.end()) return refuse("The gradings of \"" + group.name + "\" are built on each other in a loop.");
      order.push_back(*ready);
      pending.erase(ready);
    }
  }
  std::map<std::uint64_t, int> gradedByDaylight;  // a re-run daylight line -> its index in plan->graded
  for (const size_t m : order) {
    const auto& member = members[m];
    const CadGradingDefinition* def = defs[m];
    if (!plan->moves[m]) {
      AddOnce(frozenLines, member.gradingId);
      if (def) AddOnce(frozenLines, def->baselineId);
      continue;
    }
    const auto parent = def ? gradedByDaylight.find(def->baselineId) : gradedByDaylight.end();
    GradingOptimizationPlan::Graded graded;
    bool daylightClosed = false;
    const bool usable =
        edge[m] == CadGradingGroupMember::Edge::Slope && def &&
        FeatureLineXyz(st, def->baselineId, &graded.baselineLocal, &graded.closed) &&
        FeatureLineXyz(st, member.gradingId, &graded.daylightLocal, &daylightClosed) &&
        graded.daylightLocal.size() == graded.baselineLocal.size() && daylightClosed == graded.closed;
    if (usable)
      graded.target = def->target == CadGradingDefinition::Target::Surface ? targetFor(def->surfaceId) : nullptr;
    if (!usable || (def->target == CadGradingDefinition::Target::Surface && !graded.target)) {
      // A hard edge, by choice or because there is nothing to re-run: the member moves whole, footprint and all. Its
      // baseline must then move whole too, which a parent's re-run daylight line does not.
      if (parent != gradedByDaylight.end())
        return refuse("\"" + FeatureLineName(st, member.gradingId) + "\" is built on the daylight line of \"" +
                      plan->graded[static_cast<size_t>(parent->second)].name +
                      "\", which re-runs to the ground. Give both a Hard edge, or neither.");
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
    graded.parent = parent != gradedByDaylight.end() ? parent->second : -1;
    if (graded.parent < 0) raise(graded.baselineId, m);
    gradedByDaylight[graded.daylightId] = static_cast<int>(plan->graded.size());
    plan->graded.push_back(std::move(graded));
  }

  for (size_t m = 0; m < members.size(); ++m) {
    const auto& member = members[m];
    if (!member.infill) continue;
    // ADR-0020: Drainage may regrade the boundary vertex by vertex only when no other member is built on its line.
    const bool shared = std::any_of(defs.begin(), defs.end(), [&](const CadGradingDefinition* d) {
      return d && d->baselineId == member.gradingId;
    }) || std::count_if(members.begin(), members.end(), [&](const auto& o) { return o.gradingId == member.gradingId; }) > 1;
    bool ringClosed = false;
    if (plan->drainable[m] && !shared && FeatureLineXyz(st, member.gradingId, &plan->ringLineXyz[m], &ringClosed) &&
        ringClosed)
      plan->ringLine[m] = member.gradingId;
    if (!plan->moves[m]) {
      AddOnce(frozenLines, member.gradingId);
      for (const std::uint64_t id : member.breaklineIds) AddOnce(frozenLines, id);
      continue;
    }
    for (const std::uint64_t id : member.breaklineIds) raise(id, m);  // its ridges and valleys move with it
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

  // A re-run daylight line that another member moves whole would be moved twice.
  for (const auto& graded : plan->graded)
    if (std::find(plan->raisedLines.begin(), plan->raisedLines.end(), graded.daylightId) != plan->raisedLines.end())
      return refuse("\"" + graded.name +
                    "\" re-runs to the ground, but another member moves its daylight line whole. Give \"" +
                    graded.name + "\" a Hard edge, or use Rigid.");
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

GradingPlanCounts CountGradingPlan(const GradingOptimizationPlan& plan) {
  return {static_cast<int>(plan.graded.size()), plan.hardEdges, plan.fixedMembers, plan.heldMembers};
}

bool ApplyGradingOptimization(AppCommandState& st, size_t groupIx, const GradingOptimizationPlan& plan,
                              const GradingMove& move, const CadGradingOptimizeSettings& settings,
                              std::vector<std::string>& log, const GradingDrainageOutcome* drainage) {
  MoveTrial trial;
  std::string why;
  if (drainage) {
    trial = drainage->trial;
  } else if (!RunTrial(plan, move, &trial, &why)) {
    log.push_back("GRADINGOPTIMIZE - nothing changed; " + why);
    return false;
  }
  // The plan read every line it writes; refuse when one has changed since, rather than write a stale answer.
  const auto changed = [&](std::uint64_t id) {
    log.push_back("GRADINGOPTIMIZE - nothing changed; \"" + FeatureLineName(st, id) +
                  "\" changed since the search. Run it again.");
    return false;
  };
  std::vector<size_t> raised, daylights;
  for (size_t i = 0; i < plan.raisedLines.size(); ++i) {  // parallel to plan.raisedUnit and plan.raisedXyz
    std::vector<double> xyz;
    bool closed = false;
    size_t li = 0;
    if (!FeatureLineXyz(st, plan.raisedLines[i], &xyz, &closed, &li) || xyz != plan.raisedXyz[i])
      return changed(plan.raisedLines[i]);
    raised.push_back(li);
  }
  for (size_t g = 0; g < plan.graded.size(); ++g) {
    std::vector<double> xyz;
    bool closed = false;
    size_t li = 0;
    if (!FeatureLineXyz(st, plan.graded[g].daylightId, &xyz, &closed, &li) || xyz != plan.graded[g].daylightLocal ||
        xyz.size() != trial.daylights[g].size())
      return changed(plan.graded[g].daylightId);
    if (std::vector<double> base; !FeatureLineXyz(st, plan.graded[g].baselineId, &base, &closed) ||
                                  base != plan.graded[g].baselineLocal)
      return changed(plan.graded[g].baselineId);
    daylights.push_back(li);
  }
  std::vector<std::pair<size_t, const GradingDrainedMember*>> rings;  // ADR-0020: boundary lines regraded vertex by vertex
  if (drainage)
    for (const GradingDrainedMember& d : drainage->members) {
      const std::uint64_t id = plan.ringLine[d.member];
      if (id == 0) continue;
      std::vector<double> xyz;
      bool closed = false;
      size_t li = 0;
      if (!FeatureLineXyz(st, id, &xyz, &closed, &li) || xyz != plan.ringLineXyz[d.member]) return changed(id);
      rings.push_back({li, &d});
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
  const auto write = [&](size_t li, const std::vector<double>& xyz) {
    std::copy(xyz.begin(), xyz.end(), verts.begin() + static_cast<std::ptrdiff_t>(st.drawing.featureLineOffsets[li]) * 3);
  };
  for (size_t i = 0; i < raised.size(); ++i)
    write(raised[i], Moved(plan, trial.unitMoves, plan.raisedUnit[i], plan.raisedXyz[i]));
  for (size_t g = 0; g < daylights.size(); ++g) write(daylights[g], trial.daylights[g]);
  for (const auto& [li, d] : rings) {
    // A vertex the drainage solve inserted (an edge outlet's end) is an elevation point; the rest keep their flags.
    const std::vector<double>& before = plan.ringLineXyz[d->member];
    const int first = st.drawing.featureLineOffsets[li];
    std::vector<uint8_t> flags;
    for (size_t v = 0; v + 2 < d->ring.size(); v += 3) {
      size_t old = 0;
      const bool kept = FeatureLineVertexAt(before, d->ring[v], d->ring[v + 1], kLockMatchFt, &old);
      const size_t at = static_cast<size_t>(first) + old;
      flags.push_back(kept && at < st.drawing.featureLineElevPt.size() ? st.drawing.featureLineElevPt[at] : 1);
    }
    ReplaceFeatureLineVertices(st, li, d->ring, flags, true);
  }
  if (drainage) {
    const std::vector<std::vector<std::uint64_t>> ids =
        WriteGradingDrainageLines(st, st.drawing.cadSurfaces[groupIx], plan, *drainage);
    for (size_t k = 0; k < ids.size(); ++k) candidate.gradingMembers[drainage->members[k].member].breaklineIds = ids[k];
  }
  st.drawing.cadSurfaces[groupIx] = std::move(candidate);
  BumpCadGpuCache(st);
  MarkVolumeSurfacesDirtyForParent(st, st.drawing.cadSurfaces[groupIx].name);
  RefreshSurfaceDependentsAfterReplacement(st, groupIx, log);  // labels, profiles, draped entities follow
  st.drawing.cadSurfaces[groupIx].builtAtRevision = st.cadGpuRevision;
  return true;
}

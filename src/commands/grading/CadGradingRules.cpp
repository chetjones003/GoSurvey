// Issue #1783 / ADR-0019: Grading Optimization rules. GRADINGRULE edits a group's rules; a plan resolves them to plain
// data (ResolveGradingRules) so any trial, on any thread, can be judged against them (JudgeGradingTrial).

#include "CadCommandsInternal.hpp"
#include "grading/CadGradingPlanInternal.hpp"
#include "grading/CadGradingSyntax.hpp"

#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>
#include <GoSurvey/Terrain/gradingoptimize.hpp>
#include <GoSurvey/Terrain/gradingrules.hpp>
#include <GoSurvey/Terrain/surfacequery.hpp>
#include <GoSurvey/Terrain/watershed.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace {

using Kind = CadGradingRule::Kind;

/// A rule's unit: within `tolerance` of its limit it is met, and `scale` of excess counts as much as the same scale
/// of any other unit, so the search can weigh a Fall rule's degrees against an Elevation rule's feet.
struct RuleUnit {
  double tolerance, scale;
};
constexpr RuleUnit kFeet{0.005, 0.1};
constexpr RuleUnit kPercent{0.005, 1.0};
constexpr RuleUnit kDegrees{0.05, 10.0};
constexpr RuleUnit kWaterDepth{0.0, 0.1};  ///< standing water: any depth past the ponding minimum breaks it
constexpr double kCrossReachFt = 1.0;  ///< Cross slope: measured this far out on each side of the line
constexpr double kDefaultValleyPct = 0.5;  ///< Valley: the least fall when the rule gives none, and Drainage's default
constexpr size_t kFlowSamples = 256;  ///< Flow: at most this many triangles traced, evenly spread, per trial
constexpr double kFlatGradient = 1e-4;  ///< Fall: a plane flatter than this (0.01%) falls no way at all

std::string Usage() {
  return std::string("GRADINGRULE - usage: ") + kGradingRuleSyntax +
         ". Rules: Slope, <member>, <min %>, <max %> | Fall, <member>, <x>, <y> or <drain>[, <deg>] | Elevation, <x>, "
         "<y>, <z> | Range, <x>, <y>, <low>, <high> | Below, <member>, <other member>, <ft>[, <x>, <y>, <other x>, "
         "<other y>] | Depth, <member>, <ft> | Grade, <feature line>, <max %> | Cross, <feature line>, <max %> | Same, "
         "<x1>, <y1>, <x2>, <y2> | Drain | Flow, <member> | Valley[, <min %>]. New rules are Must.";
}

std::string LineName(const AppCommandState& st, std::uint64_t id) {
  const int ix = FindEntityIndexById(st.drawing.featureLineAttrs, id);
  if (ix >= 0 && static_cast<size_t>(ix) < st.drawing.featureLineInfo.size())
    return st.drawing.featureLineInfo[static_cast<size_t>(ix)].name;
  return "a missing line";
}

std::string Point(const AppCommandState& st, double x, double y, int p) {
  return "(" + FormatLinear(x + st.drawing.worldDocumentOriginX, p) + ", " +
         FormatLinear(y + st.drawing.worldDocumentOriginY, p) + ")";
}

std::string Pct(double v) { return FormatLinear(v, 2) + "%"; }

/// A line names a member when it is a member's own line or a member grading's baseline.
bool IsMemberLine(const AppCommandState& st, const CadSurface& group, std::uint64_t id) {
  const std::vector<std::uint64_t> lines = GradingMemberLines(st, group);
  return std::find(lines.begin(), lines.end(), id) != lines.end();
}

/// Whether lines \p a and \p b name members of one feature, which move together, so one cannot sit below the other.
bool SameFeature(const AppCommandState& st, const CadSurface& group, std::uint64_t a, std::uint64_t b) {
  const auto defs = GradingMemberDefinitions(st, group);
  const auto roots = GradingFeatureRoots(group.gradingMembers, defs);
  for (const size_t ma : GradingMembersOnLine(group.gradingMembers, defs, a, GradingLineMatch::OwnFirst))
    for (const size_t mb : GradingMembersOnLine(group.gradingMembers, defs, b, GradingLineMatch::OwnFirst))
      if (roots[ma] == roots[mb]) return true;
  return false;
}

std::string Label(const AppCommandState& st, const CadGradingRule& r) {
  const int p = st.displayLinearPrecision;
  const auto q = [&st](std::uint64_t id) { return "\"" + LineName(st, id) + "\""; };
  switch (r.kind) {
    case Kind::Slope: return "Slope of " + q(r.a) + " " + Pct(r.v1) + " to " + Pct(r.v2);
    case Kind::Fall:
      return q(r.a) + " falls toward " + (r.drain.empty() ? Point(st, r.x1, r.y1, p) : "drain \"" + r.drain + "\"") +
             " within " + FormatLinear(r.v1, 0) + " deg";
    case Kind::Elevation: return "Elevation " + FormatLinear(r.v1, p) + " at " + Point(st, r.x1, r.y1, p);
    case Kind::Range:
      return "Elevation " + FormatLinear(r.v1, p) + " to " + FormatLinear(r.v2, p) + " at " + Point(st, r.x1, r.y1, p);
    case Kind::Below:
      return q(r.a) + " at least " + FormatLinear(r.v1, p) + " ft below " + q(r.b) +
             (r.points ? " between " + Point(st, r.x1, r.y1, p) + " and " + Point(st, r.x2, r.y2, p) : "");
    case Kind::Depth: return q(r.a) + " cuts or fills no deeper than " + FormatLinear(r.v1, p) + " ft";
    case Kind::Grade: return "Grade along " + q(r.a) + " at most " + Pct(r.v1);
    case Kind::Cross: return "Cross slope of " + q(r.a) + " at most " + Pct(r.v1);
    case Kind::Same: return "Same elevation at " + Point(st, r.x1, r.y1, p) + " and " + Point(st, r.x2, r.y2, p);
    case Kind::Drain: return "No water stands on the group";
    case Kind::Flow: return "Water on " + q(r.a) + " reaches an outlet";
    case Kind::Valley: return "Valleys fall at least " + Pct(r.v1);
  }
  return "Rule";
}

/// The rule in the window's columns: what kind, what it applies to, and its value.
void Columns(const AppCommandState& st, const CadGradingRule& r, GradingResolvedRule* out) {
  const int p = st.displayLinearPrecision;
  const auto q = [&st](std::uint64_t id) { return "\"" + LineName(st, id) + "\""; };
  const auto set = [out](std::string type, std::string appliesTo, std::string value) {
    out->type = std::move(type);
    out->appliesTo = std::move(appliesTo);
    out->value = std::move(value);
  };
  switch (r.kind) {
    case Kind::Slope: set("Slope", q(r.a), Pct(r.v1) + " to " + Pct(r.v2)); return;
    case Kind::Fall:
      set("Fall", q(r.a),
          "toward " + (r.drain.empty() ? Point(st, r.x1, r.y1, p) : "drain \"" + r.drain + "\"") + " within " +
              FormatLinear(r.v1, 0) + " deg");
      return;
    case Kind::Elevation: set("Elevation", Point(st, r.x1, r.y1, p), FormatLinear(r.v1, p) + " ft"); return;
    case Kind::Range:
      set("Elevation range", Point(st, r.x1, r.y1, p), FormatLinear(r.v1, p) + " to " + FormatLinear(r.v2, p) + " ft");
      return;
    case Kind::Below:
      set("Below", q(r.a) + " under " + q(r.b),
          "at least " + FormatLinear(r.v1, p) + " ft" +
              (r.points ? " between " + Point(st, r.x1, r.y1, p) + " and " + Point(st, r.x2, r.y2, p) : ""));
      return;
    case Kind::Depth: set("Cut or fill depth", q(r.a), "at most " + FormatLinear(r.v1, p) + " ft"); return;
    case Kind::Grade: set("Grade", q(r.a), "at most " + Pct(r.v1)); return;
    case Kind::Cross: set("Cross slope", q(r.a), "at most " + Pct(r.v1)); return;
    case Kind::Same: set("Same elevation", Point(st, r.x1, r.y1, p) + " and " + Point(st, r.x2, r.y2, p), "equal"); return;
    case Kind::Drain: set("Drainage", "the whole group", "no standing water"); return;
    case Kind::Flow: set("Flow", q(r.a), "reaches an outlet"); return;
    case Kind::Valley: set("Valley fall", "the group's valleys", "at least " + Pct(r.v1)); return;
  }
}

/// Parses the fields after the kind into \p r. Coordinates are typed in world and stored drawing-local.
bool ParseRule(const AppCommandState& st, const CadSurface& group, Kind kind, const std::vector<std::string>& a,
               CadGradingRule* r, std::string* why) {
  r->kind = kind;
  const double ox = st.drawing.worldDocumentOriginX, oy = st.drawing.worldDocumentOriginY;
  const auto member = [&](const std::string& name, std::uint64_t* id) {
    *id = GradingFindLineByName(st, name, why);
    if (*id == 0) return false;
    if (!IsMemberLine(st, group, *id)) {
      *why = "\"" + name + "\" is not a member of \"" + group.name + "\" or a member grading's baseline.";
      return false;
    }
    return true;
  };
  const auto xy = [&](size_t i, double* x, double* y) {
    if (!ParseFiniteNumber(a[i], x) || !ParseFiniteNumber(a[i + 1], y)) return false;
    *x -= ox;
    *y -= oy;
    return true;
  };
  const auto count = [&](size_t lo, size_t hi) {
    if (a.size() >= lo && a.size() <= hi) return true;
    *why = "that rule takes " + std::to_string(lo) + (hi > lo ? " to " + std::to_string(hi) : "") + " value(s).";
    return false;
  };
  const auto bad = [why](const std::string& message) {
    *why = message;
    return false;
  };
  switch (kind) {
    case Kind::Slope:
      if (!count(3, 3) || !member(a[0], &r->a)) return false;
      if (!ParseFiniteNumber(a[1], &r->v1) || !ParseFiniteNumber(a[2], &r->v2) || r->v1 < 0.0 || r->v1 > r->v2)
        return bad("a slope range is two percentages, low then high, neither below 0.");
      return true;
    case Kind::Fall: {
      if (!count(2, 4) || !member(a[0], &r->a)) return false;
      size_t next = 2;
      double x = 0.0;
      if (ParseFiniteNumber(a[1], &x)) {
        if (a.size() < 3 || !xy(1, &r->x1, &r->y1)) return bad("fall toward needs an x and a y, or a drain's name.");
        next = 3;
      } else {
        const std::string key = StringUtil::toLowerAsciiCopy(StringUtil::trimCopy(a[1]));
        const auto& drains = st.drawing.drains;
        const auto it = std::find_if(drains.begin(), drains.end(), [&key](const CadDrain& d) {
          return StringUtil::toLowerAsciiCopy(d.name) == key;
        });
        if (it == drains.end()) return bad("no drain is named \"" + StringUtil::trimCopy(a[1]) + "\".");
        r->drain = it->name;
      }
      r->v1 = 30.0;
      if (a.size() > next && (!ParseFiniteNumber(a[next], &r->v1) || r->v1 <= 0.0 || r->v1 > 180.0 || a.size() > next + 1))
        return bad("the fall tolerance is an angle above 0 and at most 180 degrees.");
      return true;
    }
    case Kind::Elevation:
      if (!count(3, 3) || !xy(0, &r->x1, &r->y1) || !ParseFiniteNumber(a[2], &r->v1)) return bad("an elevation rule is x, y, z.");
      return true;
    case Kind::Range:
      if (!count(4, 4) || !xy(0, &r->x1, &r->y1) || !ParseFiniteNumber(a[2], &r->v1) || !ParseFiniteNumber(a[3], &r->v2) || r->v1 > r->v2)
        return bad("an elevation range is x, y, low, high.");
      return true;
    case Kind::Below:
      if (a.size() != 3 && a.size() != 7) return bad("below is a member, another member, a height, and optionally "
                                                     "a point on each.");
      if (!member(a[0], &r->a) || !member(a[1], &r->b)) return false;
      if (SameFeature(st, group, r->a, r->b))
        return bad("\"" + StringUtil::trimCopy(a[0]) + "\" and \"" + StringUtil::trimCopy(a[1]) +
                   "\" are one feature and move together, so one cannot be kept below the other. Name members of "
                   "two features.");
      if (!ParseFiniteNumber(a[2], &r->v1)) return bad("the height between the members must be a number.");
      if (a.size() == 7) {
        if (!xy(3, &r->x1, &r->y1) || !xy(5, &r->x2, &r->y2)) return bad("the two points must be numbers.");
        r->points = true;
      }
      return true;
    case Kind::Depth:
      if (!count(2, 2) || !member(a[0], &r->a)) return false;
      if (!ParseFiniteNumber(a[1], &r->v1) || r->v1 <= 0.0) return bad("a depth limit must be above 0 ft.");
      return true;
    case Kind::Grade:
    case Kind::Cross:
      if (!count(2, 2) || (r->a = GradingFindLineByName(st, a[0], why)) == 0) return false;
      if (!ParseFiniteNumber(a[1], &r->v1) || r->v1 <= 0.0) return bad("the most a grade may be is a percentage above 0.");
      return true;
    case Kind::Same:
      if (!count(4, 4) || !xy(0, &r->x1, &r->y1) || !xy(2, &r->x2, &r->y2)) return bad("same elevation is two points.");
      return true;
    case Kind::Drain:
      return count(0, 0);
    case Kind::Flow:
      return count(1, 1) && member(a[0], &r->a);
    case Kind::Valley:
      if (!count(0, 1)) return false;
      r->v1 = kDefaultValleyPct;
      if (a.size() == 1 && (!ParseFiniteNumber(a[0], &r->v1) || r->v1 <= 0.0))
        return bad("the least a valley may fall is a percentage above 0.");
      return true;
  }
  return false;
}

/// ---- judging a trial ---------------------------------------------------------------------------------------------

/// The triangles of the trial surface whose centre lies on any of \p members.
std::vector<size_t> TrianglesOn(const MoveTrial& trial, const std::vector<size_t>& members) {
  std::vector<size_t> out;
  const CadTin& tin = *trial.tin;
  for (size_t t = 0; t * 3 + 2 < tin.indices.size(); ++t) {
    double cx = 0.0, cy = 0.0;
    for (size_t k = 0; k < 3; ++k) {
      cx += tin.vertsXyz[static_cast<size_t>(tin.indices[t * 3 + k]) * 3] / 3.0;
      cy += tin.vertsXyz[static_cast<size_t>(tin.indices[t * 3 + k]) * 3 + 1] / 3.0;
    }
    for (const size_t m : members)
      if (MemberCovers(trial.members[m], cx, cy)) {
        out.push_back(t);
        break;
      }
  }
  return out;
}

/// The member strips' vertices, drawing-local XYZ.
std::vector<double> MemberVertices(const MoveTrial& trial, const std::vector<size_t>& members) {
  std::vector<double> out;
  for (const size_t m : members)
    if (trial.members[m].strips)
      for (const auto& ring : *trial.members[m].strips) out.insert(out.end(), ring.begin(), ring.end());
  return out;
}

/// The line a Grade or Cross rule measures, where the trial put it: a re-run daylight line has moved in plan.
std::vector<double> LineInTrial(const GradingOptimizationPlan& plan, const MoveTrial& trial,
                                const GradingResolvedRule& rule) {
  std::vector<double> line = rule.lineXyz;
  for (size_t g = 0; g < plan.graded.size(); ++g)
    if (plan.graded[g].daylightId == rule.lineId && g < trial.daylights.size() && !trial.daylights[g].empty()) {
      line = trial.daylights[g];
      break;
    }
  if (rule.lineClosed && line.size() >= 9) line.insert(line.end(), {line[0], line[1], line[2]});
  return line;
}

/// Whether unit \p u may tilt at all, once its locks and rims have pinned it.
bool UnitTilts(const GradingOptimizationPlan& plan, int u) {
  if (u < 0) return false;
  for (const auto& b : plan.units[static_cast<size_t>(u)].basis)
    if (b[1] != 0.0 || b[2] != 0.0) return true;
  return false;
}

// The deepest water left standing on the trial once the drains let theirs out.
double DeepestStandingWater(const GradingOptimizationPlan& plan, const MoveTrial& trial, const CadTin& ground,
                            double minDepthFt, int pictureCells) {
  const auto picture = GoSurvey::Terrain::PictureGradingOptimization(
      ground.vertsXyz, ground.indices, trial.tin->vertsXyz, trial.tin->indices, pictureCells,
      GoSurvey::Terrain::kGradingOptimizationSectionSamples);
  if (picture.cols == 0) return 0.0;
  const auto ponding = GoSurvey::Terrain::FindGradingPonding(picture, 0.0, minDepthFt, plan.drainXy);
  return ponding.ponds.empty() ? 0.0 : ponding.ponds.front().maxDepthFt;  // deepest first
}

/// The share, in percent, of \p members' plan area whose water never reaches a drain or a marked outlet. Triangles
/// on them are traced from their centres and count by their area; a large member is sampled at an even stride, as
/// the search judges every trial.
std::optional<double> BlockedSharePct(const GradingOptimizationPlan& plan, const MoveTrial& trial,
                                      const std::vector<size_t>& members, const ISurfaceQuery& query) {
  const CadTin& tin = *trial.tin;
  std::vector<GradingRunoffOutlet> outlets;
  std::vector<size_t> drainIds;
  for (size_t i = 0; i < plan.drains.size(); ++i) {
    const auto& drain = plan.drains[i];
    double z = 0.0;
    if (!query.elevationAt(drain.x, drain.y, &z) || !GradingDrainMeetsRim(drain, z)) continue;
    drainIds.push_back(i);
    outlets.push_back({drain.x, drain.y, drain.x, drain.y});
  }
  const auto accepts = [&](double x, double y, size_t outlet) {
    const std::optional<size_t> drain = outlet < drainIds.size() ? std::optional{drainIds[outlet]} : std::nullopt;
    return GradingOutletAllowed(plan.drainAreas, x, y, drain);
  };
  double total = 0.0, blocked = 0.0;
  for (const size_t m : members) {
    const auto& member = trial.members[m];
    const auto indices = GradingMemberTriangles(tin, member);
    const size_t triangleCount = indices.size() / 3;
    if (triangleCount == 0) continue;
    auto memberOutlets = outlets;
    for (const auto& o : member.outlets) memberOutlets.push_back({o[0], o[1], o[2], o[3]});
    const size_t stride = (triangleCount + kFlowSamples - 1) / kFlowSamples;
    std::vector<double> areas, centres;
    for (size_t t = 0; t < triangleCount; t += stride) {
      double x[3], y[3];
      for (size_t k = 0; k < 3; ++k) {
        x[k] = tin.vertsXyz[static_cast<size_t>(indices[t * 3 + k]) * 3];
        y[k] = tin.vertsXyz[static_cast<size_t>(indices[t * 3 + k]) * 3 + 1];
      }
      areas.push_back(0.5 * std::abs((x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0])));
      total += areas.back();
      centres.insert(centres.end(), {(x[0] + x[1] + x[2]) / 3.0, (y[0] + y[1] + y[2]) / 3.0});
    }
    const auto runs = TraceGradingRunoffPoints(tin.vertsXyz, indices, centres, memberOutlets, accepts);
    for (size_t i = 0; i < runs.size(); ++i)
      if (!runs[i].outlet) blocked += areas[i];
  }
  if (total <= 0.0) return std::nullopt;
  return 100.0 * blocked / total;
}

/// The flattest fall, in percent, along any segment of the trial's valley lines, each read the way it falls end to
/// end; nothing when the group has no valleys.
std::optional<double> FlattestValleyPct(const MoveTrial& trial) {
  std::optional<double> flattest;
  for (const auto& m : trial.members) {
    if (!m.breaklines) continue;
    for (size_t l = 0; l < m.valleyLines && l < m.breaklines->size(); ++l) {
      const std::vector<double>& v = (*m.breaklines)[l];
      if (v.size() < 6) continue;
      const double way = v[v.size() - 1] <= v[2] ? 1.0 : -1.0;  // downhill from first to last, or the other way
      for (size_t i = 0; i + 5 < v.size(); i += 3) {
        const double run = std::hypot(v[i + 3] - v[i], v[i + 4] - v[i + 1]);
        if (run < 1e-9) continue;
        const double pct = 100.0 * way * (v[i + 2] - v[i + 5]) / run;
        flattest = flattest ? std::min(*flattest, pct) : pct;
      }
    }
  }
  return flattest;
}

}  // namespace

std::uint64_t GradingFindLineByName(const AppCommandState& st, const std::string& name, std::string* why) {
  const std::string key = StringUtil::toLowerAsciiCopy(StringUtil::trimCopy(name));
  std::uint64_t found = 0;
  for (size_t i = 0; i < st.drawing.featureLineInfo.size() && i < st.drawing.featureLineAttrs.size(); ++i) {
    if (StringUtil::toLowerAsciiCopy(st.drawing.featureLineInfo[i].name) != key) continue;
    if (found != 0) {
      *why = "more than one feature line is named \"" + StringUtil::trimCopy(name) + "\"; rename one.";
      return 0;
    }
    found = st.drawing.featureLineAttrs[i].id;
  }
  if (found == 0) *why = "no feature line is named \"" + StringUtil::trimCopy(name) + "\".";
  return found;
}

std::vector<CadGradingRule> EffectiveGradingRules(const CadSurface& group) {
  if (group.gradingRulesSet) return group.gradingRules;
  return {CadGradingRule{}};  // ADR-0019: Must drain is on until the group's rules are edited
}

void ResolveGradingRules(const AppCommandState& st, const CadSurface& group,
                         const std::vector<const CadGradingDefinition*>& defs, GradingOptimizationPlan* plan) {
  const auto& members = group.gradingMembers;
  const std::vector<CadGradingRule> rules = EffectiveGradingRules(group);
  for (size_t i = 0; i < rules.size(); ++i) {
    GradingResolvedRule r;
    r.rule = rules[i];
    r.number = static_cast<int>(i) + 1;
    r.label = Label(st, r.rule);
    Columns(st, r.rule, &r);
    const Kind k = r.rule.kind;
    if (k == Kind::Slope || k == Kind::Fall || k == Kind::Below || k == Kind::Depth || k == Kind::Flow) {
      r.membersA = GradingMembersOnLine(members, defs, r.rule.a, GradingLineMatch::OwnFirst);
      if (r.membersA.empty()) r.stale = "\"" + LineName(st, r.rule.a) + "\" is no longer in the group";
    }
    if (k == Kind::Below) {
      r.membersB = GradingMembersOnLine(members, defs, r.rule.b, GradingLineMatch::OwnFirst);
      if (r.membersB.empty()) r.stale = "\"" + LineName(st, r.rule.b) + "\" is no longer in the group";
    }
    if (k == Kind::Fall) {
      if (!r.rule.drain.empty()) {
        const auto& drains = st.drawing.drains;
        const auto it = std::find_if(drains.begin(), drains.end(),
                                     [&r](const CadDrain& d) { return d.name == r.rule.drain; });
        if (it == drains.end()) r.stale = "drain \"" + r.rule.drain + "\" is gone";
        else {
          r.rule.x1 = it->x;
          r.rule.y1 = it->y;
        }
      }
      // The way a member falls is the plane of its source lines as drawn, tilted by its unit's move.
      std::vector<double> xyz;
      for (const size_t m : r.membersA) {
        const std::uint64_t line = defs[m] ? defs[m]->baselineId : members[m].gradingId;
        const int ix = FindEntityIndexById(st.drawing.featureLineAttrs, line);
        if (ix < 0 || static_cast<size_t>(ix) + 1 >= st.drawing.featureLineOffsets.size()) continue;
        const auto& off = st.drawing.featureLineOffsets;
        xyz.insert(xyz.end(), st.drawing.featureLineVerts.begin() + off[static_cast<size_t>(ix)] * 3,
                   st.drawing.featureLineVerts.begin() + off[static_cast<size_t>(ix) + 1] * 3);
        if (r.unit < 0) r.unit = plan->unitOf[m];
      }
      r.plane = GoSurvey::Terrain::FitGradingPlane(xyz);
      if (!r.plane && r.stale.empty()) r.stale = "\"" + LineName(st, r.rule.a) + "\" has no plane to fall";
    }
    if (k == Kind::Grade || k == Kind::Cross) {
      r.lineId = r.rule.a;
      const int ix = FindEntityIndexById(st.drawing.featureLineAttrs, r.rule.a);
      if (ix < 0 || static_cast<size_t>(ix) + 1 >= st.drawing.featureLineOffsets.size()) {
        r.stale = "its feature line is gone";
      } else {
        const auto& off = st.drawing.featureLineOffsets;
        const size_t li = static_cast<size_t>(ix);
        r.lineClosed = li < st.drawing.featureLineClosed.size() && st.drawing.featureLineClosed[li] != 0;
        r.lineXyz.assign(st.drawing.featureLineVerts.begin() + off[static_cast<size_t>(ix)] * 3,
                         st.drawing.featureLineVerts.begin() + off[static_cast<size_t>(ix) + 1] * 3);
      }
    }
    plan->rules.push_back(std::move(r));
  }
  // A drain on the group is a rule of its own: a Fixed rim must meet the grade, a Free rim stay within its range. A
  // sump is sunk into the group's surface, so the rim is the grade at the drain.
  const int p = st.displayLinearPrecision;
  plan->drainXy = GradingDrainOutletsXy(st);
  for (const CadDrain& drain : st.drawing.drains) {
    if (drain.rim == CadDrain::Rim::Free && !drain.hasRange) continue;
    if (std::none_of(members.begin(), members.end(),
                     [&drain](const CadGradingGroupMember& m) { return MemberCovers(m, drain.x, drain.y); }))
      continue;
    GradingResolvedRule r;
    r.rule.x1 = drain.x;
    r.rule.y1 = drain.y;
    if (drain.rim == CadDrain::Rim::Fixed) {
      r.rule.kind = Kind::Elevation;
      r.rule.v1 = drain.rimFt;
      r.label = "Drain \"" + drain.name + "\" rim " + FormatLinear(drain.rimFt, p) + " meets the grade";
      r.value = "meets the grade at " + FormatLinear(drain.rimFt, p) + " ft";
    } else {
      r.rule.kind = Kind::Range;
      r.rule.v1 = drain.rimMinFt;
      r.rule.v2 = drain.rimMaxFt;
      r.label = "Drain \"" + drain.name + "\" rim within " + FormatLinear(drain.rimMinFt, p) + " to " +
                FormatLinear(drain.rimMaxFt, p);
      r.value = FormatLinear(drain.rimMinFt, p) + " to " + FormatLinear(drain.rimMaxFt, p) + " ft";
    }
    if (drain.sumpDepthFt > 0.0) r.value += ", " + FormatLinear(drain.sumpDepthFt, p) + " ft sump";
    r.type = "Drain rim";
    r.appliesTo = "drain \"" + drain.name + "\"";
    plan->rules.push_back(std::move(r));
  }
}

std::vector<GradingRuleStatus> UnjudgedGradingRules(const GradingOptimizationPlan& plan) {
  std::vector<GradingRuleStatus> out;
  for (const GradingResolvedRule& rr : plan.rules) {
    GradingRuleStatus s;
    s.number = rr.number;
    s.label = rr.label;
    s.type = rr.type;
    s.appliesTo = rr.appliesTo;
    s.value = rr.value;
    s.must = rr.number == 0 || rr.rule.must;
    out.push_back(std::move(s));
  }
  return out;
}

std::vector<GradingResolvedRule> GradingDrainageRules(const GradingOptimizationPlan& plan) {
  std::vector<GradingResolvedRule> rules = plan.rules;
  if (std::any_of(rules.begin(), rules.end(), [](const GradingResolvedRule& r) { return r.rule.kind == Kind::Valley; }))
    return rules;
  GradingResolvedRule r;
  r.rule.kind = Kind::Valley;
  r.rule.v1 = kDefaultValleyPct;
  r.label = "Valleys fall at least " + Pct(r.rule.v1) + " (the Drainage default)";
  r.type = "Valley fall";
  r.appliesTo = "the group's valleys";
  r.value = "at least " + Pct(r.rule.v1);
  rules.push_back(std::move(r));
  return rules;
}

std::vector<GradingRuleStatus> JudgeGradingTrial(const GradingOptimizationPlan& plan, const MoveTrial& trial,
                                                 const CadTin& ground, double pondingMinDepthFt, int pictureCells,
                                                 const std::vector<GradingResolvedRule>* rules) {
  namespace T = GoSurvey::Terrain;
  std::vector<GradingRuleStatus> out;
  if (!trial.tin) return out;
  const TinSurfaceQuery design(trial.tin->vertsXyz, trial.tin->indices);
  const TinSurfaceQuery groundQuery(ground.vertsXyz, ground.indices);
  const auto ft = [](double v) { return FormatLinear(v, 2) + " ft"; };
  for (const GradingResolvedRule& rr : rules ? *rules : plan.rules) {
    const CadGradingRule& r = rr.rule;
    GradingRuleStatus s;
    s.number = rr.number;
    s.label = rr.label;
    s.type = rr.type;
    s.appliesTo = rr.appliesTo;
    s.value = rr.value;
    s.must = r.must;
    const auto judge = [&s](double excess, const RuleUnit& unit, std::string detail) {
      const T::GradingRuleVerdict v = T::JudgeGradingRule(excess, unit.tolerance);
      s.excess = v.excess;
      s.met = v.met;
      s.severity = v.met ? 0.0 : v.excess / unit.scale;
      s.detail = std::move(detail);
    };
    const auto broken = [&s](std::string why) {
      s.met = false;
      s.excess = s.severity = std::numeric_limits<double>::infinity();
      s.detail = std::move(why);
    };
    const auto at = [&design](double x, double y, double* z) { return design.elevationAt(x, y, z); };
    // A drain's rule reads its rim: the grade at the drain, at the bottom of any sump.
    const auto pointText = [&rr](double z) {
      return rr.number == 0 ? "the rim would sit at " + FormatLinear(z, 2) : "the grade there is " + FormatLinear(z, 2);
    };
    double z1 = 0.0, z2 = 0.0;
    if (!rr.stale.empty()) {
      broken(rr.stale);
    } else {
      switch (r.kind) {
        case Kind::Slope: {
          const auto range = T::TriangleSlopeRange(trial.tin->vertsXyz, trial.tin->indices,
                                                   TrianglesOn(trial, rr.membersA));
          if (!range) broken("the member has no surface");
          else
            judge(std::max(range->steepestPct - r.v2, r.v1 - range->flattestPct), kPercent,
                  "slopes run " + Pct(range->flattestPct) + " to " + Pct(range->steepestPct));
          break;
        }
        case Kind::Fall: {
          const T::GradingPlane& plane = *rr.plane;
          const std::array<double, 3> move =
              rr.unit >= 0 ? trial.unitMoves[static_cast<size_t>(rr.unit)] : std::array<double, 3>{0.0, 0.0, 0.0};
          const double sx = plane.sx + move[1], sy = plane.sy + move[2];
          if (std::hypot(r.x1 - plane.cx, r.y1 - plane.cy) < 1e-9) {
            broken("the point is at the member's centre");
          } else if (const auto off = T::FallAngleOffDeg(sx, sy, plane.cx, plane.cy, r.x1, r.y1, kFlatGradient)) {
            judge(*off - r.v1, kDegrees, "it falls " + FormatLinear(*off, 0) + " deg off that way");
          } else {
            judge(180.0 - r.v1, kDegrees,
                  UnitTilts(plan, rr.unit) ? "it is flat" : "it is flat and does not tilt");
          }
          break;
        }
        case Kind::Elevation:
          if (!at(r.x1, r.y1, &z1)) broken("the point is off the group");
          else judge(std::abs(z1 - r.v1), kFeet, pointText(z1));
          break;
        case Kind::Range:
          if (!at(r.x1, r.y1, &z1)) {
            broken("the point is off the group");
          } else {
            const double z = z1;
            judge(std::max(r.v1 - z, z - r.v2), kFeet, pointText(z));
          }
          break;
        case Kind::Same:
          if (!at(r.x1, r.y1, &z1) || !at(r.x2, r.y2, &z2)) broken("a point is off the group");
          else judge(std::abs(z1 - z2), kFeet, "they differ by " + ft(std::abs(z1 - z2)));
          break;
        case Kind::Below: {
          std::optional<double> below;
          if (!r.points) below = T::ClosestVerticalGapFt(MemberVertices(trial, rr.membersA),
                                                         MemberVertices(trial, rr.membersB));
          else if (at(r.x1, r.y1, &z1) && at(r.x2, r.y2, &z2)) below = z2 - z1;
          if (!below) broken(r.points ? "a point is off the group" : "a member has no surface");
          else
            judge(r.v1 - *below, kFeet,
                  *below >= 0.0 ? "it is " + ft(*below) + " below" : "it is " + ft(-*below) + " above");
          break;
        }
        case Kind::Depth: {
          const auto deepest = T::DeepestCutOrFillFt(MemberVertices(trial, rr.membersA), groundQuery);
          if (!deepest) broken("the member is off the ground");
          else judge(*deepest - r.v1, kFeet, "the deepest cut or fill is " + ft(*deepest));
          break;
        }
        case Kind::Grade:
        case Kind::Cross: {
          const std::vector<double> line = LineInTrial(plan, trial, rr);
          const auto worst = r.kind == Kind::Grade ? T::SteepestLineGradePct(line, design)
                                                   : T::SteepestCrossSlopePct(line, design, kCrossReachFt);
          if (!worst) broken("the line is off the group");
          else judge(*worst - r.v1, kPercent, "the steepest is " + Pct(*worst));
          break;
        }
        case Kind::Drain: {
          const double deepest = DeepestStandingWater(plan, trial, ground, pondingMinDepthFt, pictureCells);
          judge(deepest, kWaterDepth, deepest > 0.0 ? "water stands " + ft(deepest) + " deep" : "it drains");
          break;
        }
        case Kind::Flow: {
          const auto blocked = BlockedSharePct(plan, trial, rr.membersA, design);
          if (!blocked) broken("the member has no surface");
          else
            judge(*blocked, kPercent,
                  *blocked > 0.0 ? Pct(*blocked) + " of it drains nowhere" : "all of it reaches an outlet");
          break;
        }
        case Kind::Valley: {
          const auto flattest = FlattestValleyPct(trial);
          if (!flattest) judge(0.0, kPercent, "the group has no valleys");
          else judge(r.v1 - *flattest, kPercent, "the flattest valley falls " + Pct(*flattest));
          break;
        }
      }
    }
    out.push_back(std::move(s));
  }
  return out;
}

std::vector<GradingRuleStatus> JudgeGradingPlanAt(const GradingOptimizationPlan& plan, const GradingMove& move,
                                                  const CadTin& ground, double pondingMinDepthFt) {
  MoveTrial trial;
  if (!RunTrial(plan, move, &trial, nullptr)) return {};
  return JudgeGradingTrial(plan, trial, ground, pondingMinDepthFt,
                           GoSurvey::Terrain::kGradingOptimizationPictureCells);
}

void ExecuteGradingRuleCommand(AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
  std::vector<std::string> f = SplitCommaFields(args);
  if (f.empty() || f[0].empty()) {
    log.push_back(Usage());
    return;
  }
  const int groupIx = FindSurfaceIndex(st, f[0]);
  if (groupIx < 0 || !st.drawing.cadSurfaces[static_cast<size_t>(groupIx)].gradingGroup) {
    log.push_back("GRADINGRULE - no grading group named \"" + f[0] + "\".");
    return;
  }
  const CadSurface& group = st.drawing.cadSurfaces[static_cast<size_t>(groupIx)];
  std::vector<CadGradingRule> rules = EffectiveGradingRules(group);
  const std::string verb = f.size() > 1 ? StringUtil::toLowerAsciiCopy(StringUtil::trimCopy(f[1])) : "list";
  const auto commit = [&](const char* undo, const std::string& message) {
    PushUndoSnapshot(st, undo);
    CadSurface& changed = st.drawing.cadSurfaces[static_cast<size_t>(groupIx)];
    changed.gradingRules = std::move(rules);
    changed.gradingRulesSet = true;
    log.push_back("GRADINGRULE - \"" + changed.name + "\": " + message);
  };

  if (f.size() == 1 || (verb == "list" && f.size() == 2)) {
    log.push_back("GRADINGRULE - \"" + group.name + "\": " + std::to_string(rules.size()) + " rule(s).");
    for (size_t i = 0; i < rules.size(); ++i)
      log.push_back("  " + std::to_string(i + 1) + ". " + (rules[i].must ? "Must" : "Should") + " - " +
                    Label(st, rules[i]));
    return;
  }
  if (group.dataShortcutReadOnly) {
    log.push_back("GRADINGRULE - nothing changed; \"" + group.name +
                  "\" is a data shortcut. Open its source drawing to change its rules.");
    return;
  }
  if (verb == "remove" || verb == "must" || verb == "should") {
    double n = 0.0;
    if (f.size() != 3 || !ParseFiniteNumber(f[2], &n) || n < 1.0 || n > static_cast<double>(rules.size()) ||
        n != std::floor(n)) {
      log.push_back("GRADINGRULE - give the number of a rule, 1 to " + std::to_string(rules.size()) +
                    "; GRADINGRULE " + group.name + ", List shows them.");
      return;
    }
    const size_t i = static_cast<size_t>(n) - 1;
    const std::string label = Label(st, rules[i]);
    if (verb == "remove") {
      rules.erase(rules.begin() + static_cast<std::ptrdiff_t>(i));
      commit("Remove grading rule", "removed rule " + std::to_string(i + 1) + ", " + label + ".");
    } else {
      rules[i].must = verb == "must";
      commit("Grading rule strength", "rule " + std::to_string(i + 1) + " is now " +
                                          (rules[i].must ? "Must" : "Should") + ": " + label + ".");
    }
    return;
  }

  Kind kind = Kind::Drain;
  if (!ParseGradingRuleKindWord(verb, &kind)) {
    log.push_back("GRADINGRULE - \"" + StringUtil::trimCopy(f[1]) + "\" is not a rule, List, Remove, Must or Should.");
    log.push_back(Usage());
    return;
  }
  CadGradingRule rule;
  std::vector<std::string> values(f.begin() + 2, f.end());
  if (!values.empty()) {
    const std::string last = StringUtil::toLowerAsciiCopy(StringUtil::trimCopy(values.back()));
    if (last == "should" || last == "must") {
      rule.must = last == "must";
      values.pop_back();
    }
  }
  std::string why;
  if (!ParseRule(st, group, kind, values, &rule, &why)) {
    log.push_back("GRADINGRULE - " + why);
    return;
  }
  rules.push_back(rule);
  commit("Add grading rule", "added rule " + std::to_string(rules.size()) + ", " +
                                 (rule.must ? "Must" : "Should") + " - " + Label(st, rule) + ".");
}

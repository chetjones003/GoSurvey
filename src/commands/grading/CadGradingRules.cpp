// Issue #1783 / ADR-0017: Grading Optimization rules. GRADINGRULE edits a group's rules; a plan resolves them to plain
// data (ResolveGradingRules) so any trial, on any thread, can be judged against them (JudgeGradingTrial).

#include "CadCommandsInternal.hpp"
#include "grading/CadGradingPlanInternal.hpp"

#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>
#include <GoSurvey/Terrain/gradingoptimize.hpp>
#include <GoSurvey/Terrain/surfacequery.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

namespace {

using Kind = CadGradingRule::Kind;

constexpr double kElevationToleranceFt = 0.005;
constexpr double kPercentTolerance = 0.005;
constexpr double kDegreeTolerance = 0.05;
constexpr double kCrossReachFt = 1.0;  ///< Cross slope: sampled this far either side of the line

struct KindName {
  Kind kind;
  const char* word;
};
constexpr KindName kKinds[] = {{Kind::Slope, "slope"}, {Kind::Fall, "fall"},   {Kind::Elevation, "elevation"},
                               {Kind::Range, "range"}, {Kind::Below, "below"}, {Kind::Depth, "depth"},
                               {Kind::Grade, "grade"}, {Kind::Cross, "cross"}, {Kind::Same, "same"},
                               {Kind::Drain, "drain"}};

constexpr const char* kUsage =
    "GRADINGRULE - usage: GRADINGRULE <group>[, List]; GRADINGRULE <group>, <rule>[, Should]; GRADINGRULE <group>, "
    "Remove/Must/Should, <n>. Rules: Slope, <member>, <min %>, <max %> | Fall, <member>, <x>, <y> or <drain>[, <deg>] "
    "| Elevation, <x>, <y>, <z> | Range, <x>, <y>, <low>, <high> | Below, <member>, <other member>, <ft>[, <x>, <y>, "
    "<other x>, <other y>] | Depth, <member>, <ft> | Grade, <feature line>, <max %> | Cross, <feature line>, <max %> | "
    "Same, <x1>, <y1>, <x2>, <y2> | Drain. New rules are Must.";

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

/// The feature line named \p name (ignoring case), or 0 with why: none, or more than one.
std::uint64_t FindLineByName(const AppCommandState& st, const std::string& name, std::string* why) {
  const std::string key = StringUtil::toLowerAsciiCopy(StringUtil::trimCopy(name));
  std::uint64_t found = 0;
  for (size_t i = 0; i < st.drawing.featureLineInfo.size() && i < st.drawing.featureLineAttrs.size(); ++i) {
    if (StringUtil::toLowerAsciiCopy(st.drawing.featureLineInfo[i].name) != key) continue;
    if (found != 0) {
      *why = "more than one feature line is named \"" + name + "\"; rename one.";
      return 0;
    }
    found = st.drawing.featureLineAttrs[i].id;
  }
  if (found == 0) *why = "no feature line is named \"" + name + "\".";
  return found;
}

/// The members a line names: the member built from it, or else the gradings whose baseline it is.
std::vector<size_t> MembersOf(const std::vector<CadGradingGroupMember>& members,
                              const std::vector<const CadGradingDefinition*>& defs, std::uint64_t id) {
  std::vector<size_t> out;
  for (size_t m = 0; m < members.size(); ++m)
    if (members[m].gradingId == id) out.push_back(m);
  if (out.empty())
    for (size_t m = 0; m < members.size(); ++m)
      if (m < defs.size() && defs[m] && defs[m]->baselineId == id) out.push_back(m);
  return out;
}

/// A line names a member when it is a member's own line or a member grading's baseline.
bool IsMemberLine(const AppCommandState& st, const CadSurface& group, std::uint64_t id) {
  for (const auto& member : group.gradingMembers) {
    if (member.gradingId == id) return true;
    const int ix = FindEntityIndexById(st.drawing.featureLineAttrs, member.gradingId);
    if (!member.infill && ix >= 0 && static_cast<size_t>(ix) < st.drawing.featureLineInfo.size() &&
        st.drawing.featureLineInfo[static_cast<size_t>(ix)].grading &&
        st.drawing.featureLineInfo[static_cast<size_t>(ix)].grading->baselineId == id)
      return true;
  }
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
  }
}

bool Num(const std::string& text, double* v) { return ParseFiniteNumber(StringUtil::trimCopy(text), v); }

/// Parses the fields after the kind into \p r. Coordinates are typed in world and stored drawing-local.
bool ParseRule(const AppCommandState& st, const CadSurface& group, Kind kind, const std::vector<std::string>& a,
               CadGradingRule* r, std::string* why) {
  r->kind = kind;
  const double ox = st.drawing.worldDocumentOriginX, oy = st.drawing.worldDocumentOriginY;
  const auto member = [&](const std::string& name, std::uint64_t* id) {
    *id = FindLineByName(st, name, why);
    if (*id == 0) return false;
    if (!IsMemberLine(st, group, *id)) {
      *why = "\"" + name + "\" is not a member of \"" + group.name + "\" or a member grading's baseline.";
      return false;
    }
    return true;
  };
  const auto xy = [&](size_t i, double* x, double* y) {
    if (!Num(a[i], x) || !Num(a[i + 1], y)) return false;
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
      if (!Num(a[1], &r->v1) || !Num(a[2], &r->v2) || r->v1 < 0.0 || r->v1 > r->v2)
        return bad("a slope range is two percentages, low then high, neither below 0.");
      return true;
    case Kind::Fall: {
      if (!count(2, 4) || !member(a[0], &r->a)) return false;
      size_t next = 2;
      double x = 0.0;
      if (Num(a[1], &x)) {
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
      if (a.size() > next && (!Num(a[next], &r->v1) || r->v1 <= 0.0 || r->v1 > 180.0 || a.size() > next + 1))
        return bad("the fall tolerance is an angle above 0 and at most 180 degrees.");
      return true;
    }
    case Kind::Elevation:
      if (!count(3, 3) || !xy(0, &r->x1, &r->y1) || !Num(a[2], &r->v1)) return bad("an elevation rule is x, y, z.");
      return true;
    case Kind::Range:
      if (!count(4, 4) || !xy(0, &r->x1, &r->y1) || !Num(a[2], &r->v1) || !Num(a[3], &r->v2) || r->v1 > r->v2)
        return bad("an elevation range is x, y, low, high.");
      return true;
    case Kind::Below:
      if (a.size() != 3 && a.size() != 7) return bad("below is a member, another member, a height, and optionally "
                                                     "a point on each.");
      if (!member(a[0], &r->a) || !member(a[1], &r->b)) return false;
      if (!Num(a[2], &r->v1)) return bad("the height between the members must be a number.");
      if (a.size() == 7) {
        if (!xy(3, &r->x1, &r->y1) || !xy(5, &r->x2, &r->y2)) return bad("the two points must be numbers.");
        r->points = true;
      }
      return true;
    case Kind::Depth:
      if (!count(2, 2) || !member(a[0], &r->a)) return false;
      if (!Num(a[1], &r->v1) || r->v1 <= 0.0) return bad("a depth limit must be above 0 ft.");
      return true;
    case Kind::Grade:
    case Kind::Cross:
      if (!count(2, 2) || (r->a = FindLineByName(st, a[0], why)) == 0) return false;
      if (!Num(a[1], &r->v1) || r->v1 <= 0.0) return bad("the most a grade may be is a percentage above 0.");
      return true;
    case Kind::Same:
      if (!count(4, 4) || !xy(0, &r->x1, &r->y1) || !xy(2, &r->x2, &r->y2)) return bad("same elevation is two points.");
      return true;
    case Kind::Drain:
      return count(0, 0);
  }
  return false;
}

// ---- judging a trial ---------------------------------------------------------------------------------------------

struct TriangleFacts {
  double cx = 0.0, cy = 0.0, planArea = 0.0;
  double dzdx = 0.0, dzdy = 0.0;  ///< the plane's gradient
  bool vertical = false;
};

TriangleFacts Facts(const CadTin& tin, size_t t) {
  const double* p0 = &tin.vertsXyz[static_cast<size_t>(tin.indices[t * 3]) * 3];
  const double* p1 = &tin.vertsXyz[static_cast<size_t>(tin.indices[t * 3 + 1]) * 3];
  const double* p2 = &tin.vertsXyz[static_cast<size_t>(tin.indices[t * 3 + 2]) * 3];
  const double ux = p1[0] - p0[0], uy = p1[1] - p0[1], uz = p1[2] - p0[2];
  const double vx = p2[0] - p0[0], vy = p2[1] - p0[1], vz = p2[2] - p0[2];
  const double nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
  TriangleFacts f;
  f.cx = (p0[0] + p1[0] + p2[0]) / 3.0;
  f.cy = (p0[1] + p1[1] + p2[1]) / 3.0;
  f.planArea = std::abs(nz) / 2.0;
  f.vertical = std::abs(nz) < 1e-12;
  if (!f.vertical) {
    f.dzdx = -nx / nz;
    f.dzdy = -ny / nz;
  }
  return f;
}

/// The triangles of the trial surface whose centre lies on any of \p members.
std::vector<size_t> TrianglesOn(const MoveTrial& trial, const std::vector<size_t>& members) {
  std::vector<size_t> out;
  const CadTin& tin = *trial.tin;
  for (size_t t = 0; t * 3 + 2 < tin.indices.size(); ++t) {
    const TriangleFacts f = Facts(tin, t);
    for (const size_t m : members)
      if (MemberCovers(trial.members[m], f.cx, f.cy)) {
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
  for (size_t g = 0; g < plan.graded.size(); ++g)
    if (plan.graded[g].daylightId == rule.lineId && g < trial.daylights.size() && !trial.daylights[g].empty())
      return trial.daylights[g];
  return rule.lineXyz;
}

/// Ponding on the trial, less every low area a drain lets out.
double DeepestStandingWater(const GradingOptimizationPlan& plan, const MoveTrial& trial, const CadTin& ground,
                            double minDepthFt, int pictureCells) {
  const auto picture = GoSurvey::Terrain::PictureGradingOptimization(
      ground.vertsXyz, ground.indices, trial.tin->vertsXyz, trial.tin->indices, pictureCells,
      GoSurvey::Terrain::kGradingOptimizationSectionSamples);
  if (picture.cols == 0) return 0.0;
  auto ponding = GoSurvey::Terrain::FindGradingPonding(picture, 0.0, minDepthFt);
  std::vector<float>& depth = ponding.waterDepth;
  const int cols = picture.cols, rows = picture.rows;
  if (depth.size() != static_cast<size_t>(cols) * static_cast<size_t>(rows)) return 0.0;
  // Clears the wet area around one cell and returns its deepest point.
  const auto flood = [&](int c0, int r0) {
    double deepest = 0.0;
    std::vector<int> stack{r0 * cols + c0};
    while (!stack.empty()) {
      const int cell = stack.back();
      stack.pop_back();
      if (depth[static_cast<size_t>(cell)] <= 0.0f) continue;
      deepest = std::max(deepest, static_cast<double>(depth[static_cast<size_t>(cell)]));
      depth[static_cast<size_t>(cell)] = 0.0f;
      const int c = cell % cols, r = cell / cols;
      if (c > 0) stack.push_back(cell - 1);
      if (c + 1 < cols) stack.push_back(cell + 1);
      if (r > 0) stack.push_back(cell - cols);
      if (r + 1 < rows) stack.push_back(cell + cols);
    }
    return deepest;
  };
  const double cw = (picture.x1 - picture.x0) / cols, ch = (picture.y1 - picture.y0) / rows;
  for (size_t d = 0; d + 1 < plan.drainXy.size(); d += 2) {
    const int c = static_cast<int>(std::floor((plan.drainXy[d] - picture.x0) / cw));
    const int r = static_cast<int>(std::floor((plan.drainXy[d + 1] - picture.y0) / ch));
    if (c >= 0 && c < cols && r >= 0 && r < rows) (void)flood(c, r);
  }
  double deepest = 0.0;
  for (int cell = 0; cell < cols * rows; ++cell)
    if (depth[static_cast<size_t>(cell)] > 0.0f) {
      const double d = flood(cell % cols, cell / cols);
      if (d >= minDepthFt) deepest = std::max(deepest, d);
    }
  return deepest;
}

}  // namespace

std::vector<CadGradingRule> EffectiveGradingRules(const CadSurface& group) {
  if (group.gradingRulesSet) return group.gradingRules;
  return {CadGradingRule{}};  // ADR-0017: Must drain is on until the group's rules are edited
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
    if (k == Kind::Slope || k == Kind::Fall || k == Kind::Below || k == Kind::Depth) {
      r.membersA = MembersOf(members, defs, r.rule.a);
      if (r.membersA.empty()) r.stale = "\"" + LineName(st, r.rule.a) + "\" is no longer in the group";
    }
    if (k == Kind::Below) {
      r.membersB = MembersOf(members, defs, r.rule.b);
      if (r.membersB.empty()) r.stale = "\"" + LineName(st, r.rule.b) + "\" is no longer in the group";
    }
    if (k == Kind::Fall && !r.rule.drain.empty()) {
      const auto& drains = st.drawing.drains;
      const auto it = std::find_if(drains.begin(), drains.end(),
                                   [&r](const CadDrain& d) { return d.name == r.rule.drain; });
      if (it == drains.end()) r.stale = "drain \"" + r.rule.drain + "\" is gone";
      else {
        r.rule.x1 = it->x;
        r.rule.y1 = it->y;
      }
    }
    if (k == Kind::Grade || k == Kind::Cross) {
      r.lineId = r.rule.a;
      const int ix = FindEntityIndexById(st.drawing.featureLineAttrs, r.rule.a);
      if (ix < 0 || static_cast<size_t>(ix) + 1 >= st.drawing.featureLineOffsets.size()) {
        r.stale = "its feature line is gone";
      } else {
        const auto& off = st.drawing.featureLineOffsets;
        r.lineXyz.assign(st.drawing.featureLineVerts.begin() + off[static_cast<size_t>(ix)] * 3,
                         st.drawing.featureLineVerts.begin() + off[static_cast<size_t>(ix) + 1] * 3);
      }
    }
    plan->rules.push_back(std::move(r));
  }
  // A drain on the group is a rule of its own: a Fixed rim must meet the grade, a Free rim stay within its range.
  const int p = st.displayLinearPrecision;
  for (const CadDrain& drain : st.drawing.drains) {
    plan->drainXy.push_back(drain.x);
    plan->drainXy.push_back(drain.y);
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

std::vector<GradingRuleStatus> JudgeGradingTrial(const GradingOptimizationPlan& plan, const MoveTrial& trial,
                                                 const CadTin& ground, double pondingMinDepthFt, int pictureCells) {
  std::vector<GradingRuleStatus> out;
  if (!trial.tin) return out;
  const TinSurfaceQuery design(trial.tin->vertsXyz, trial.tin->indices);
  const TinSurfaceQuery groundQuery(ground.vertsXyz, ground.indices);
  const auto ft = [](double v) { return FormatLinear(v, 2) + " ft"; };
  for (const GradingResolvedRule& rr : plan.rules) {
    const CadGradingRule& r = rr.rule;
    GradingRuleStatus s;
    s.number = rr.number;
    s.label = rr.label;
    s.type = rr.type;
    s.appliesTo = rr.appliesTo;
    s.value = rr.value;
    s.must = r.must;
    const auto judge = [&s](double excess, double tolerance, std::string detail) {
      s.excess = std::max(0.0, excess);
      s.met = excess <= tolerance;
      s.detail = std::move(detail);
    };
    const auto broken = [&s](std::string why) {
      s.met = false;
      s.excess = std::numeric_limits<double>::infinity();
      s.detail = std::move(why);
    };
    const auto at = [&design](double x, double y, double* z) { return design.elevationAt(x, y, z); };
    double z1 = 0.0, z2 = 0.0;
    if (!rr.stale.empty()) {
      broken(rr.stale);
    } else {
      switch (r.kind) {
        case Kind::Slope: {
          double steep = 0.0, flat = std::numeric_limits<double>::infinity();
          for (const size_t t : TrianglesOn(trial, rr.membersA)) {
            const TriangleFacts f = Facts(*trial.tin, t);
            if (f.vertical) continue;
            const double pct = std::hypot(f.dzdx, f.dzdy) * 100.0;
            steep = std::max(steep, pct);
            flat = std::min(flat, pct);
          }
          if (!std::isfinite(flat)) {
            broken("the member has no surface");
            break;
          }
          judge(std::max(steep - r.v2, r.v1 - flat), kPercentTolerance,
                "slopes run " + Pct(flat) + " to " + Pct(steep));
          break;
        }
        case Kind::Fall: {
          double gx = 0.0, gy = 0.0, cx = 0.0, cy = 0.0, area = 0.0;
          for (const size_t t : TrianglesOn(trial, rr.membersA)) {
            const TriangleFacts f = Facts(*trial.tin, t);
            if (f.vertical) continue;
            gx += f.dzdx * f.planArea;
            gy += f.dzdy * f.planArea;
            cx += f.cx * f.planArea;
            cy += f.cy * f.planArea;
            area += f.planArea;
          }
          if (area <= 0.0) {
            broken("the member has no surface");
            break;
          }
          gx /= area, gy /= area, cx /= area, cy /= area;
          const double tx = r.x1 - cx, ty = r.y1 - cy;
          if (std::hypot(gx, gy) < 1e-4) {
            judge(r.v1 + 180.0, 0.0, "it is flat");
            break;
          }
          if (std::hypot(tx, ty) < 1e-9) {
            broken("the point is at the member's centre");
            break;
          }
          const double c = (-gx * tx - gy * ty) / (std::hypot(gx, gy) * std::hypot(tx, ty));
          const double off = std::acos(std::clamp(c, -1.0, 1.0)) * 180.0 / 3.14159265358979323846;
          judge(off - r.v1, kDegreeTolerance, "it falls " + FormatLinear(off, 0) + " deg off that way");
          break;
        }
        case Kind::Elevation:
          if (!at(r.x1, r.y1, &z1)) broken("the point is off the group");
          else judge(std::abs(z1 - r.v1), kElevationToleranceFt, "the grade there is " + FormatLinear(z1, 2));
          break;
        case Kind::Range:
          if (!at(r.x1, r.y1, &z1)) broken("the point is off the group");
          else judge(std::max(r.v1 - z1, z1 - r.v2), kElevationToleranceFt, "the grade there is " + FormatLinear(z1, 2));
          break;
        case Kind::Same:
          if (!at(r.x1, r.y1, &z1) || !at(r.x2, r.y2, &z2)) broken("a point is off the group");
          else judge(std::abs(z1 - z2), kElevationToleranceFt, "they differ by " + ft(std::abs(z1 - z2)));
          break;
        case Kind::Below: {
          if (r.points) {
            if (!at(r.x1, r.y1, &z1) || !at(r.x2, r.y2, &z2)) {
              broken("a point is off the group");
              break;
            }
          } else {
            const std::vector<double> va = MemberVertices(trial, rr.membersA), vb = MemberVertices(trial, rr.membersB);
            double best = std::numeric_limits<double>::infinity();
            for (size_t i = 0; i + 2 < va.size(); i += 3)
              for (size_t j = 0; j + 2 < vb.size(); j += 3) {
                const double d = std::hypot(va[i] - vb[j], va[i + 1] - vb[j + 1]);
                if (d < best) best = d, z1 = va[i + 2], z2 = vb[j + 2];
              }
            if (!std::isfinite(best)) {
              broken("a member has no surface");
              break;
            }
          }
          const double below = z2 - z1;
          judge(r.v1 - below, kElevationToleranceFt,
                below >= 0.0 ? "it is " + ft(below) + " below" : "it is " + ft(-below) + " above");
          break;
        }
        case Kind::Depth: {
          double deepest = 0.0;
          const std::vector<double> v = MemberVertices(trial, rr.membersA);
          for (size_t i = 0; i + 2 < v.size(); i += 3)
            if (double g = 0.0; groundQuery.elevationAt(v[i], v[i + 1], &g)) deepest = std::max(deepest, std::abs(v[i + 2] - g));
          judge(deepest - r.v1, kElevationToleranceFt, "the deepest cut or fill is " + ft(deepest));
          break;
        }
        case Kind::Grade:
        case Kind::Cross: {
          const std::vector<double> line = LineInTrial(plan, trial, rr);
          double worst = 0.0;
          bool any = false;
          const size_t n = line.size() / 3;
          for (size_t i = 0; i < n; ++i) {
            const double x = line[i * 3], y = line[i * 3 + 1];
            if (r.kind == Kind::Grade) {
              if (i + 1 >= n) break;
              const double x2 = line[i * 3 + 3], y2 = line[i * 3 + 4], run = std::hypot(x2 - x, y2 - y);
              if (run < 1e-6 || !at(x, y, &z1) || !at(x2, y2, &z2)) continue;
              worst = std::max(worst, std::abs(z2 - z1) / run * 100.0);
              any = true;
            } else {
              const size_t a = i > 0 ? i - 1 : i, b = i + 1 < n ? i + 1 : i;
              const double dx = line[b * 3] - line[a * 3], dy = line[b * 3 + 1] - line[a * 3 + 1];
              const double len = std::hypot(dx, dy);
              if (len < 1e-9) continue;
              const double px = -dy / len * kCrossReachFt, py = dx / len * kCrossReachFt;
              if (!at(x + px, y + py, &z1) || !at(x - px, y - py, &z2)) continue;
              worst = std::max(worst, std::abs(z1 - z2) / (2.0 * kCrossReachFt) * 100.0);
              any = true;
            }
          }
          if (!any) broken("the line is off the group");
          else judge(worst - r.v1, kPercentTolerance, "the steepest is " + Pct(worst));
          break;
        }
        case Kind::Drain: {
          const double deepest = DeepestStandingWater(plan, trial, ground, pondingMinDepthFt, pictureCells);
          judge(deepest, 0.0, deepest > 0.0 ? "water stands " + ft(deepest) + " deep" : "it drains");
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
    log.push_back(kUsage);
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
  if (verb == "remove" || verb == "must" || verb == "should") {
    double n = 0.0;
    if (f.size() != 3 || !Num(f[2], &n) || n < 1.0 || n > static_cast<double>(rules.size()) || n != std::floor(n)) {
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

  const auto kind = std::find_if(std::begin(kKinds), std::end(kKinds),
                                 [&verb](const KindName& k) { return verb == k.word; });
  if (kind == std::end(kKinds)) {
    log.push_back("GRADINGRULE - \"" + StringUtil::trimCopy(f[1]) + "\" is not a rule, List, Remove, Must or Should.");
    log.push_back(kUsage);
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
  if (!ParseRule(st, group, kind->kind, values, &rule, &why)) {
    log.push_back("GRADINGRULE - " + why);
    return;
  }
  rules.push_back(rule);
  commit("Add grading rule", "added rule " + std::to_string(rules.size()) + ", " +
                                 (rule.must ? "Must" : "Should") + " - " + Label(st, rule) + ".");
}

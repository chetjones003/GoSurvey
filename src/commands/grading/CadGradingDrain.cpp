// Issue #1783 / ADR-0017: DRAIN places, edits, lists and removes drains: points the finished grade must meet at
// their rim. A sump is sunk into the grading groups under it, so its cut is in their surface. Grading Optimization
// pins a Fixed rim's member so the grade there, at the bottom of any sump, is the rim, and keeps a Free rim within
// its range.

#include "CadCommandsInternal.hpp"
#include "grading/CadGradingPlanInternal.hpp"
#include "grading/CadGradingSyntax.hpp"
#include "surface/CadSurfaceInternal.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace {

std::string Usage() {
  return std::string("DRAIN - usage: ") + kDrainSyntax +
         " places or moves a drain; DRAIN <name>, <options> edits one; DRAIN <name>, Remove; DRAIN List. A Fixed rim "
         "is held at its elevation; a Free rim follows the grade, within the range when one is set. A sump sinks the "
         "grading group under it that deep at the drain, back up to the grade at its radius.";
}

bool HasSump(const CadDrain& d) { return d.sumpDepthFt > 0.0 && d.sumpRadiusFt > 0.0; }

// Whether \p before and \p after shape a grading group differently: a sump added, removed, moved or resized.
bool SumpChanged(const CadDrain* before, const CadDrain* after) {
  const bool a = before && HasSump(*before), b = after && HasSump(*after);
  if (!a && !b) return false;
  if (a != b) return true;
  return before->x != after->x || before->y != after->y || before->sumpDepthFt != after->sumpDepthFt ||
         before->sumpRadiusFt != after->sumpRadiusFt;
}

// Replaces the drawing's drains with \p drains as one undo step, rebuilding every grading group whose surface a sump
// change reshapes (one under \p before or \p after). Changes nothing, and says why, when a group cannot rebuild.
bool CommitDrains(AppCommandState& st, std::vector<CadDrain> drains, const CadDrain* before, const CadDrain* after,
                  const char* undo, std::vector<std::string>& log) {
  std::vector<std::pair<size_t, CadSurface>> rebuilt;
  if (SumpChanged(before, after)) {
    const auto under = [](const CadSurface& group, const CadDrain* d) {
      return d && HasSump(*d) &&
             std::any_of(group.gradingMembers.begin(), group.gradingMembers.end(),
                         [d](const CadGradingGroupMember& m) { return MemberCovers(m, d->x, d->y); });
    };
    std::swap(st.drawing.drains, drains);  // the groups build against the drains as they will be
    for (size_t i = 0; i < st.drawing.cadSurfaces.size(); ++i) {
      const CadSurface& group = st.drawing.cadSurfaces[i];
      if (!group.gradingGroup || group.dataShortcutReadOnly || (!under(group, before) && !under(group, after)))
        continue;
      CadSurface candidate = group;
      std::vector<std::string> buildLog;
      if (!BuildSurfaceFromSources(st, candidate, buildLog)) {
        std::swap(st.drawing.drains, drains);
        std::string why = candidate.lastBuildMessage;
        while (!why.empty() && why.back() == '.') why.pop_back();
        log.push_back("DRAIN - nothing changed; grading group \"" + group.name + "\" could not be rebuilt with the "
                      "sump" + (why.empty() ? std::string() : ": " + why) + ".");
        return false;
      }
      rebuilt.emplace_back(i, std::move(candidate));
    }
    std::swap(st.drawing.drains, drains);
  }
  PushUndoSnapshot(st, undo);
  st.drawing.drains = std::move(drains);
  if (rebuilt.empty()) return true;
  BumpCadGpuCache(st);
  for (auto& [i, candidate] : rebuilt) {
    st.drawing.cadSurfaces[i] = std::move(candidate);
    st.drawing.cadSurfaces[i].builtAtRevision = st.cadGpuRevision;
    MarkVolumeSurfacesDirtyForParent(st, st.drawing.cadSurfaces[i].name);
    log.push_back("DRAIN - rebuilt grading group \"" + st.drawing.cadSurfaces[i].name + "\" around the sump.");
  }
  return true;
}

int FindDrain(const AppCommandState& st, const std::string& name) {
  const std::string key = StringUtil::toLowerAsciiCopy(name);
  const auto& drains = st.drawing.drains;
  for (size_t i = 0; i < drains.size(); ++i)
    if (StringUtil::toLowerAsciiCopy(drains[i].name) == key) return static_cast<int>(i);
  return -1;
}

// "Range 101 102" or "Sump 0.5 2": a keyword, then exactly \p count numbers.
bool KeyedNumbers(const std::string& word, const std::string& key, size_t count, double* out) {
  return word.rfind(key + " ", 0) == 0 && ParseFiniteNumbers(word.substr(key.size() + 1), count, out);
}

}  // namespace

std::string DrainRimText(const CadDrain& drain, int precision) {
  if (drain.rim == CadDrain::Rim::Fixed) return "RIM " + FormatLinear(drain.rimFt, precision);
  if (drain.hasRange)
    return "RIM " + FormatLinear(drain.rimMinFt, precision) + " to " + FormatLinear(drain.rimMaxFt, precision);
  return "RIM FREE";
}

void ExecuteDrainCommand(AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
  const std::vector<std::string> f = SplitCommaFields(args);
  if (f.empty() || f[0].empty()) {
    log.push_back(Usage());
    return;
  }
  const int p = st.displayLinearPrecision;
  const auto describe = [&](const CadDrain& d) {
    std::string text = "\"" + d.name + "\" at " + FormatLinear(d.x + st.drawing.worldDocumentOriginX, p) + ", " +
                       FormatLinear(d.y + st.drawing.worldDocumentOriginY, p) + ": " + DrainRimText(d, p);
    if (d.sumpDepthFt > 0.0)
      text += ", sump " + FormatLinear(d.sumpDepthFt, p) + " ft deep, " + FormatLinear(d.sumpRadiusFt, p) + " ft radius";
    return text;
  };
  if (f.size() == 1 && StringUtil::toLowerAsciiCopy(f[0]) == "list") {
    if (st.drawing.drains.empty()) {
      log.push_back("DRAIN - the drawing has no drains.");
      return;
    }
    log.push_back("DRAIN - " + std::to_string(st.drawing.drains.size()) + " drain(s):");
    for (const CadDrain& d : st.drawing.drains) log.push_back("  " + describe(d));
    return;
  }

  const int existing = FindDrain(st, f[0]);
  if (f.size() == 2 && StringUtil::toLowerAsciiCopy(f[1]) == "remove") {
    if (existing < 0) {
      log.push_back("DRAIN - no drain named \"" + f[0] + "\".");
      return;
    }
    const CadDrain gone = st.drawing.drains[static_cast<size_t>(existing)];
    std::vector<CadDrain> drains = st.drawing.drains;
    drains.erase(drains.begin() + existing);
    if (CommitDrains(st, std::move(drains), &gone, nullptr, "Remove drain", log))
      log.push_back("DRAIN - \"" + gone.name + "\" removed.");
    return;
  }

  CadDrain drain = existing >= 0 ? st.drawing.drains[static_cast<size_t>(existing)] : CadDrain{};
  if (existing < 0) drain.name = StringUtil::trimCopy(f[0]);
  if (existing < 0 && StringUtil::toLowerAsciiCopy(drain.name) == "list") {
    log.push_back("DRAIN - \"List\" lists the drains, so a drain cannot be named that.");
    return;
  }
  size_t next = 1;
  double x = 0.0, y = 0.0;
  if (f.size() >= 3 && ParseFiniteNumber(f[1], &x) && ParseFiniteNumber(f[2], &y)) {
    drain.x = x - st.drawing.worldDocumentOriginX;  // typed in world coordinates, stored drawing-local
    drain.y = y - st.drawing.worldDocumentOriginY;
    next = 3;
  } else if (existing < 0) {
    log.push_back("DRAIN - a new drain needs its x and y: DRAIN " + drain.name + ", <x>, <y>.");
    return;
  }
  bool haveRim = false, haveSump = false;
  for (size_t i = next; i < f.size(); ++i) {
    const std::string word = StringUtil::toLowerAsciiCopy(StringUtil::trimCopy(f[i]));
    double v[2] = {0.0, 0.0};
    if (!haveRim && word == "rim free") {
      drain.rim = CadDrain::Rim::Free;
      drain.hasRange = false;
      haveRim = true;
    } else if (!haveRim && KeyedNumbers(word, "rim", 1, v)) {
      drain.rim = CadDrain::Rim::Fixed;
      drain.rimFt = v[0];
      haveRim = true;
    } else if (!haveRim && KeyedNumbers(word, "range", 2, v)) {
      if (v[0] > v[1]) {
        log.push_back("DRAIN - the range's low end is above its high end.");
        return;
      }
      drain.rim = CadDrain::Rim::Free;
      drain.hasRange = true;
      drain.rimMinFt = v[0];
      drain.rimMaxFt = v[1];
      haveRim = true;
    } else if (!haveSump && word == "sump none") {
      drain.sumpDepthFt = drain.sumpRadiusFt = 0.0;
      haveSump = true;
    } else if (!haveSump && KeyedNumbers(word, "sump", 2, v)) {
      if (v[0] <= 0.0 || v[1] <= 0.0) {
        log.push_back("DRAIN - a sump needs a depth and a radius above 0 ft; use Sump None to remove it.");
        return;
      }
      drain.sumpDepthFt = v[0];
      drain.sumpRadiusFt = v[1];
      haveSump = true;
    } else {
      log.push_back("DRAIN - \"" + f[i] + "\" is not Rim, Range or Sump.");
      log.push_back(Usage());
      return;
    }
  }
  if (existing >= 0 && next == 1 && f.size() == 1) {
    log.push_back("DRAIN - " + describe(drain) + ".");
    return;
  }

  std::vector<CadDrain> drains = st.drawing.drains;
  const CadDrain before = existing >= 0 ? drains[static_cast<size_t>(existing)] : CadDrain{};
  if (existing < 0) drains.push_back(drain);
  else drains[static_cast<size_t>(existing)] = drain;
  if (CommitDrains(st, std::move(drains), existing >= 0 ? &before : nullptr, &drain,
                   existing < 0 ? "Place drain" : "Edit drain", log))
    log.push_back(std::string("DRAIN - ") + (existing < 0 ? "placed " : "updated ") + describe(drain) + ".");
}

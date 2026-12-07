// Issue #1783 / ADR-0017: DRAIN places, edits, lists and removes drains: points the finished grade must meet at
// their rim. Grading Optimization pins a Fixed rim's member so the grade there is the rim plus the sump, keeps a Free
// rim within its range, and counts each sump on the group as cut.

#include "CadCommandsInternal.hpp"
#include "grading/CadGradingSyntax.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>

#include <string>
#include <vector>

namespace {

std::string Usage() {
  return std::string("DRAIN - usage: ") + kDrainSyntax +
         " places or moves a drain; DRAIN <name>, <options> edits one; DRAIN <name>, Remove; DRAIN List. A Fixed rim "
         "is held at its elevation; a Free rim follows the grade, within the range when one is set. A sump sits that "
         "far below the grade around it.";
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
    PushUndoSnapshot(st, "Remove drain");
    const std::string name = st.drawing.drains[static_cast<size_t>(existing)].name;
    st.drawing.drains.erase(st.drawing.drains.begin() + existing);
    log.push_back("DRAIN - \"" + name + "\" removed.");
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

  PushUndoSnapshot(st, existing < 0 ? "Place drain" : "Edit drain");
  if (existing < 0) st.drawing.drains.push_back(drain);
  else st.drawing.drains[static_cast<size_t>(existing)] = drain;
  log.push_back(std::string("DRAIN - ") + (existing < 0 ? "placed " : "updated ") + describe(drain) + ".");
}

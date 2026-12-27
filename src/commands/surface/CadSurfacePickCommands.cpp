// The mouse side of SURFLABEL, SURFACELEGEND and SURFACEVISIBILITY: leave the coordinates off and the command asks for
// them in the drawing. Each one ends by running the typed form, so both ways make the same labels.
#include "CadCommandsInternal.hpp"
#include "CadCoordinateFrame.hpp"
#include "SurfaceStyle.hpp"
#include "engine/StepEngine.hpp"
#include "surface/CadSurfaceInternal.hpp"

#include <GoSurvey/Core/Units.hpp>
#include <GoSurvey/Terrain/contourgen.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

/// Exact enough to land on the same contour again when the typed form reads it back.
std::string PickNumber(double v) {
  char text[64];
  std::snprintf(text, sizeof(text), "%.10f", v);
  return text;
}

std::string WorldPair(const AppCommandState& st, const std::pair<double, double>& local) {
  return PickNumber(local.first + st.drawing.worldDocumentOriginX) + ", " +
         PickNumber(local.second + st.drawing.worldDocumentOriginY);
}

/// The displayed contour nearest to a click, and the point on it.
bool NearestContour(const CadSurface& surface, const std::vector<double>& levels, double px, double py, double* level,
                    std::pair<double, double>* at) {
  const auto& verts = surface.tin->vertsXyz;
  const auto& indices = surface.tin->indices;
  double best = -1.0;
  for (size_t t = 0; t + 2 < indices.size(); t += 3) {
    double x[3], y[3], z[3];
    for (size_t c = 0; c < 3; ++c) {
      const size_t v = static_cast<size_t>(indices[t + c]) * 3;
      x[c] = verts[v];
      y[c] = verts[v + 1];
      z[c] = verts[v + 2];
    }
    const double low = std::min({z[0], z[1], z[2]}), high = std::max({z[0], z[1], z[2]});
    for (auto it = std::lower_bound(levels.begin(), levels.end(), low); it != levels.end() && *it <= high; ++it) {
      double cx[3], cy[3];
      size_t n = 0;
      for (size_t a = 0; a < 3; ++a) {
        const size_t b = (a + 1) % 3;
        if (z[a] == z[b] || *it < std::min(z[a], z[b]) || *it > std::max(z[a], z[b])) continue;
        const double k = (*it - z[a]) / (z[b] - z[a]);
        cx[n] = x[a] + (x[b] - x[a]) * k;
        cy[n++] = y[a] + (y[b] - y[a]) * k;
      }
      for (size_t i = 1; i < n; ++i) {
        const double dx = cx[i] - cx[0], dy = cy[i] - cy[0], len2 = dx * dx + dy * dy;
        const double k = len2 > 0.0 ? std::clamp(((px - cx[0]) * dx + (py - cy[0]) * dy) / len2, 0.0, 1.0) : 0.0;
        const double qx = cx[0] + dx * k, qy = cy[0] + dy * k, d = std::hypot(px - qx, py - qy);
        if (best >= 0.0 && d >= best) continue;
        best = d;
        *level = *it;
        *at = {qx, qy};
      }
    }
  }
  return best >= 0.0;
}

}  // namespace

std::vector<double> SurfaceDisplayedContourLevels(const AppCommandState& st, const CadSurface& surface, bool majorOnly) {
  const SurfaceStyle* style = SurfaceStyles::Find(st.drawing.surfaceStyles, surface.styleName);
  if (!style || !surface.tin || surface.tin->vertsXyz.size() < 3) return {};
  if (!style->userContourFt.empty()) {
    std::vector<double> levels = style->userContourFt;
    std::sort(levels.begin(), levels.end());
    return levels;
  }
  double low = surface.tin->vertsXyz[2], high = low;
  for (size_t i = 5; i < surface.tin->vertsXyz.size(); i += 3) {
    low = std::min(low, surface.tin->vertsXyz[i]);
    high = std::max(high, surface.tin->vertsXyz[i]);
  }
  constexpr double kMostLevels = 5000.0;
  const double interval = majorOnly ? style->majorIntervalFt : style->minorIntervalFt;
  std::vector<double> levels;
  if (interval > 0.0 && ContourLevelCount(low, high, interval) <= kMostLevels) ContourLevels(low, high, interval, &levels);
  return levels;
}

namespace stepengine {

namespace {

const char* PickVerb(SurfacePickMode mode) {
  switch (mode) {
  case SurfacePickMode::Legend: return "SURFACELEGEND";
  case SurfacePickMode::SightLine:
  case SurfacePickMode::ViewArea: return "SURFACEVISIBILITY";
  case SurfacePickMode::VolumeTable: return "VOLTABLE";
  default: return "SURFLABEL";
  }
}

/// How high somebody's eyes are, in the drawing's units.
double DefaultEyeHeight(const AppCommandState& st) {
  constexpr double kFeet = 5.5, kMeters = 1.7;
  constexpr int kInsFeet = 2;
  const double metersPerUnit = GoSurvey::Core::MetersPerInsUnit(st.drawing.drawingInsUnits, false);
  return st.drawing.drawingInsUnits == kInsFeet || !(metersPerUnit > 0.0) ? kFeet : kMeters / metersPerUnit;
}

}  // namespace

CadCommandKind SurfacePickSession::kind() const {
  switch (mode) {
  case SurfacePickMode::Legend: return CadCommandKind::SurfaceLegendPick;
  case SurfacePickMode::SightLine:
  case SurfacePickMode::ViewArea: return CadCommandKind::SurfaceVisibilityPick;
  case SurfacePickMode::VolumeTable: return CadCommandKind::VolumeTablePick;
  default: return CadCommandKind::SurfaceLabelPick;
  }
}

/// SightLine asks for eye, eye height, target, target height; ViewArea for observer, eye height, target height, radius.
SurfacePickSession::Asks SurfacePickSession::asks() const {
  if (mode == SurfacePickMode::SightLine) return step % 2 == 0 ? Asks::Point : Asks::Height;
  if (mode == SurfacePickMode::ViewArea) return step == 0 ? Asks::Point : step == 3 ? Asks::Radius : Asks::Height;
  return Asks::Point;
}

double SurfacePickSession::defaultHeight(const AppCommandState& st) const {
  return heights.empty() ? DefaultEyeHeight(st) : 0.0;
}

StepDescriptor SurfacePickSession::currentStep(const AppCommandState& st) const {
  const std::string verb = std::string(PickVerb(mode)) + ": ";
  if (asks() == Asks::Height)
    return StepDescriptor::Distance(verb + (heights.empty() ? "Eye height above the ground <" : "Target height above the ground <") +
                                    FormatLinear(defaultHeight(st), st.displayLinearPrecision) + "> | ESC cancel");
  StepDynInputSpec dyn;
  if (!points.empty()) {
    dyn.haveBase = true;
    dyn.basePoint = {points.back().first, points.back().second, 0.0};
  }
  if (asks() == Asks::Radius)
    return StepDescriptor::Distance(verb + "How far to look: click a point or type a distance | ESC cancel",
                                    BlankEnterPolicy::Custom, StepClickRoute::SnappedPointPick, dyn);
  const char* prompt = "Click where the table goes";
  switch (mode) {
  case SurfacePickMode::Legend:
  case SurfacePickMode::VolumeTable: break;
  case SurfacePickMode::LabelSpot: prompt = "Click a spot to label its elevation"; break;
  case SurfacePickMode::LabelSlope: prompt = points.empty() ? "Click where the slope starts" : "Click where the slope ends"; break;
  case SurfacePickMode::LabelContour: prompt = "Click a contour to label it"; break;
  case SurfacePickMode::LabelContourLine:
    prompt = points.empty() ? "Click the start of a line across the contours" : "Click the end of the line";
    break;
  case SurfacePickMode::SightLine: prompt = points.empty() ? "Click where you are standing" : "Click what you are looking at"; break;
  case SurfacePickMode::ViewArea: prompt = "Click where you are standing"; break;
  }
  return StepDescriptor::Point(verb + prompt + " | ESC when done", dyn);
}

StepSubmitResult SurfacePickSession::finish(AppCommandState& st, std::vector<std::string>& log) {
  const std::string name = surfaceName + ", ";
  // Labels repeat until Esc: nobody places just one.
  bool repeat = true;
  switch (mode) {
  case SurfacePickMode::LabelSpot: RunSurfaceLabel(st, name + "SPOT, " + WorldPair(st, points[0]), log); break;
  case SurfacePickMode::LabelSlope:
    RunSurfaceLabel(st, name + "SLOPE, " + WorldPair(st, points[0]) + ", " + WorldPair(st, points[1]), log);
    break;
  case SurfacePickMode::LabelContourLine:
    RunSurfaceLabel(st, name + "CONTOUR, MAJOR, GUIDE, " + WorldPair(st, points[0]) + ", " + WorldPair(st, points[1]), log);
    break;
  case SurfacePickMode::LabelContour: {
    const int si = FindSurfaceIndex(st, surfaceName);
    double level = 0.0;
    std::pair<double, double> at;
    if (si < 0 || !st.drawing.cadSurfaces[static_cast<size_t>(si)].tin)
      log.push_back("SURFLABEL — \"" + surfaceName + "\" is not a built surface.");
    else if (const CadSurface& surface = st.drawing.cadSurfaces[static_cast<size_t>(si)];
             !NearestContour(surface, SurfaceDisplayedContourLevels(st, surface, false), points[0].first, points[0].second,
                             &level, &at))
      log.push_back("SURFLABEL — \"" + surfaceName + "\" shows no contours to label.");
    else
      RunSurfaceLabel(st, name + "CONTOUR, " + PickNumber(level) + ", " + WorldPair(st, at), log);
    break;
  }
  case SurfacePickMode::Legend:
    RunSurfaceLegend(st, name + legendKind + ", " + WorldPair(st, points[0]), log);
    repeat = false;
    break;
  case SurfacePickMode::SightLine:
    RunSurfaceVisibility(st, name + "LOS, " + WorldPair(st, points[0]) + ", " + PickNumber(heights[0]) + ", " +
                                 WorldPair(st, points[1]) + ", " + PickNumber(heights[1]), log);
    repeat = false;
    break;
  case SurfacePickMode::ViewArea:
    RunSurfaceVisibility(st, name + "ZVI, " + WorldPair(st, points[0]) + ", " + PickNumber(heights[0]) + ", " +
                                 PickNumber(heights[1]) + ", " + PickNumber(radius), log);
    repeat = false;
    break;
  case SurfacePickMode::VolumeTable:
    InsertVolumeTable(st, points[0].first, points[0].second, log);
    repeat = false;
    break;
  }
  if (repeat) {
    step = 0;
    points.clear();
    return StepSubmitResult::Handled;
  }
  EndSession(st);
  return StepSubmitResult::Handled;
}

StepSubmitResult SurfacePickSession::advance(AppCommandState& st, std::vector<std::string>& log) {
  ++step;
  const bool twoPoints = mode == SurfacePickMode::LabelSlope || mode == SurfacePickMode::LabelContourLine;
  const bool withHeights = mode == SurfacePickMode::SightLine || mode == SurfacePickMode::ViewArea;
  return step < (withHeights ? 4 : twoPoints ? 2 : 1) ? StepSubmitResult::Handled : finish(st, log);
}

StepSubmitResult SurfacePickSession::onText(AppCommandState& st, const std::string& trimmedLine,
                                            std::vector<std::string>& log) {
  if (asks() != Asks::Point) {
    double value = 0.0;
    const bool zeroOk = asks() == Asks::Height;
    if (!ParseDistanceToken(trimmedLine, zeroOk, false, &value, st.drawing.drawingInsUnits, CadUsSurveyFoot(st))) {
      log.push_back(std::string(PickVerb(mode)) + (zeroOk ? " — type a height of zero or more." : " — type a distance above zero."));
      return StepSubmitResult::Handled;
    }
    if (zeroOk) heights.push_back(value);
    else radius = value;
    return advance(st, log);
  }
  double x = 0.0, y = 0.0;
  const bool second = !points.empty();
  if (!ParseStoragePoint(st, trimmedLine, &x, &y, second, second ? points.back().first : 0.0,
                         second ? points.back().second : 0.0)) {
    log.push_back(std::string(PickVerb(mode)) + " — type X,Y (World) or pick a point in the drawing.");
    return StepSubmitResult::Handled;
  }
  points.emplace_back(x, y);
  return advance(st, log);
}

StepSubmitResult SurfacePickSession::onBlankEnter(AppCommandState& st, std::vector<std::string>& log) {
  if (asks() == Asks::Height) {
    heights.push_back(defaultHeight(st));
    return advance(st, log);
  }
  if (step == 0) EndSession(st);  // Enter ends a run of labels, like Esc
  return StepSubmitResult::Handled;
}

void SurfacePickSession::onViewportPick(AppCommandState& st, const StepPickInput& pick, std::vector<std::string>& log) {
  if (asks() == Asks::Height) return;
  if (asks() == Asks::Radius) {
    radius = std::hypot(pick.localX - points[0].first, pick.localY - points[0].second);
    if (!(radius > 0.0)) return;
  } else {
    points.emplace_back(pick.localX, pick.localY);
  }
  advance(st, log);
}

void SurfacePickSession::onCancel(AppCommandState&, std::vector<std::string>&) {}

}  // namespace stepengine

void StartDrapePickCommand(AppCommandState& st, const std::string& surfaceName, std::vector<std::string>& log) {
  if (st.active != AppCommandState::Kind::None) {
    log.push_back("DRAPE - finish or cancel the active command first.");
    return;
  }
  // The surface was selected to get its ribbon; what it is about to be given starts empty.
  st.selection.clear();
  stepengine::ScriptedStepSpec pick;
  pick.kind = stepengine::StepKind::SelectObjects;
  pick.verbUpper = "DRAPE";
  pick.prompt = "DRAPE: Select the lines to lay on \"" + surfaceName + "\", then press Enter | ESC cancel";
  stepengine::BeginSession(st, std::make_unique<stepengine::ScriptedStepSession>(
      CadCommandKind::DrapePick, "DRAPE canceled.", std::vector<stepengine::ScriptedStepSpec>{pick},
      [surfaceName](AppCommandState& state, std::vector<std::string>& messages) {
        ExecuteDrapeCommand(state, surfaceName + ", LINK", messages);
      }), false);
  log.push_back(ActiveCommandPromptHint(st));
}

void StartSurfacePickCommand(AppCommandState& st, const std::string& surfaceName, stepengine::SurfacePickMode mode,
                             const std::string& legendKind, std::vector<std::string>& log) {
  auto session = std::make_unique<stepengine::SurfacePickSession>();
  session->mode = mode;
  session->surfaceName = surfaceName;
  session->legendKind = legendKind;
  const std::string verb = stepengine::PickVerb(mode);
  if (st.active != AppCommandState::Kind::None) {
    log.push_back(verb + " — finish or cancel the active command first.");
    return;
  }
  ClearPendingViewportZoom(st);
  stepengine::BeginSession(st, std::move(session), false);
  log.push_back(ActiveCommandPromptHint(st));
}

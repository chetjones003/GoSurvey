#include "GoSurvey/Survey/SurveyPointStyleEdit.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <tuple>

namespace {

constexpr unsigned kMaxMarkerType = 2;     // AutoCAD POINT, custom, block
constexpr unsigned kMaxCustomMarker = 4;   // dot, blank, plus, X, vertical tick
constexpr unsigned kMaxMarkerOverlay = 3;  // circle | square
constexpr unsigned kMaxSizeOption = 3;
constexpr unsigned kMaxOrientation = 2;    // object, view, WCS
constexpr unsigned kMaxDisplay3d = 2;      // point elevation, flatten, exaggerate
constexpr float kFallbackSpanInches = 0.1f;

double FiniteOr(double value, double fallback) { return std::isfinite(value) ? value : fallback; }

double NonZeroOr(double value, double fallback) {
  return std::isfinite(value) && std::fabs(value) > 1.e-12 ? value : fallback;
}

}  // namespace

bool SurveyPointStyleNameEquals(const std::string& a, const std::string& b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i)
    if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
      return false;
  return true;
}

std::string UniqueSurveyPointStyleName(const std::vector<SurveyPointStyleDefinition>& styles,
                                       const std::string& base) {
  const std::string root = base.empty() ? std::string("Point Style") : base;
  if (FindSurveyPointStyle(styles, root) == nullptr) return root;
  for (int n = 2;; ++n) {
    std::string candidate = root + " (" + std::to_string(n) + ")";
    if (FindSurveyPointStyle(styles, candidate) == nullptr) return candidate;
  }
}

bool SurveyPointStylesIdentical(const SurveyPointStyleDefinition& a, const SurveyPointStyleDefinition& b) {
  auto component = [](const SurveyPointStyleComponent& c) {
    return std::tie(c.visible, c.color, c.layer, c.linetype, c.lineweight, c.linetypeScale);
  };
  for (std::size_t i = 0; i < a.displayComponents.size(); ++i)
    if (component(a.displayComponents[i]) != component(b.displayComponents[i])) return false;
  return std::tie(a.name, a.description, a.createdBy, a.lastModifiedBy, a.crossSpanPlottedInches, a.color,
                  a.labelStyleName, a.markerVisible, a.labelVisible, a.annotative, a.hasExplicitMarkerGeometry,
                  a.markerType, a.customMarker, a.markerOverlay, a.markerSizeType, a.markerOrientation,
                  a.markerDisplay3dType, a.markerSize, a.markerRotationRad, a.markerFixedScale, a.markerElevation,
                  a.markerScaleFactor, a.markerBlockName) ==
         std::tie(b.name, b.description, b.createdBy, b.lastModifiedBy, b.crossSpanPlottedInches, b.color,
                  b.labelStyleName, b.markerVisible, b.labelVisible, b.annotative, b.hasExplicitMarkerGeometry,
                  b.markerType, b.customMarker, b.markerOverlay, b.markerSizeType, b.markerOrientation,
                  b.markerDisplay3dType, b.markerSize, b.markerRotationRad, b.markerFixedScale, b.markerElevation,
                  b.markerScaleFactor, b.markerBlockName);
}

bool SurveyPointStyleIsStandard(const std::string& name) {
  return SurveyPointStyleNameEquals(name, kSurveyPointStandardStyleName);
}

std::string SurveyPointStyleNameProblem(const std::vector<SurveyPointStyleDefinition>& styles,
                                        const std::string& candidate, const std::string& originalName) {
  const auto first = candidate.find_first_not_of(" \t");
  if (first == std::string::npos) return "Name is required.";
  if (candidate.front() == ' ' || candidate.back() == ' ' || candidate.front() == '\t' ||
      candidate.back() == '\t')
    return "Name cannot start or end with a space.";
  if (SurveyPointStyleNameEquals(candidate, "<none>")) return "\"<none>\" is reserved.";
  if (SurveyPointStyleIsStandard(originalName) && !SurveyPointStyleIsStandard(candidate))
    return "The Standard style cannot be renamed. New points use it.";
  for (const auto& style : styles) {
    if (!originalName.empty() && style.name == originalName) continue;
    if (SurveyPointStyleNameEquals(style.name, candidate)) return "A point style with this name already exists.";
  }
  return {};
}

SurveyPointStyleDefinition SurveyPointStyleForEditing(SurveyPointStyleDefinition style,
                                                      float defaultSpanPlottedInches) {
  if (!style.hasExplicitMarkerGeometry) {
    style.crossSpanPlottedInches = defaultSpanPlottedInches;
    style.markerType = 1;
    style.customMarker = 3;
    style.markerOverlay = 0;
    style.markerSizeType = static_cast<unsigned>(SurveyPointMarkerSizeOption::DrawingScale);
    style.markerRotationRad = 0.0;
    style.markerDisplay3dType = 0;
    for (const auto view : {SurveyPointStyleView::Plan, SurveyPointStyleView::Model, SurveyPointStyleView::Section}) {
      auto& marker = style.displayComponents[SurveyPointStyleMarkerComponent(view)];
      marker.visible = style.markerVisible;
      marker.color = style.color.empty() ? std::string("ByLayer") : style.color;
      style.displayComponents[SurveyPointStyleLabelComponent(view)].visible = style.labelVisible;
    }
  }
  if (!std::isfinite(style.crossSpanPlottedInches) || style.crossSpanPlottedInches <= 0.f)
    style.crossSpanPlottedInches = defaultSpanPlottedInches > 0.f ? defaultSpanPlottedInches : kFallbackSpanInches;
  // An unknown size option opens (and is saved) as drawing scale, the option the dialog shows for it.
  if (style.markerSizeType > kMaxSizeOption)
    style.markerSizeType = static_cast<unsigned>(SurveyPointMarkerSizeOption::DrawingScale);
  // Screen-relative and absolute sizes need a positive size; open on Civil 3D's defaults otherwise.
  if (!std::isfinite(style.markerSize) || style.markerSize <= 0.0) {
    if (style.markerSizeType == static_cast<unsigned>(SurveyPointMarkerSizeOption::RelativeToScreen))
      style.markerSize = 5.0;
    else if (style.markerSizeType == static_cast<unsigned>(SurveyPointMarkerSizeOption::AbsoluteUnits))
      style.markerSize = 1.0;
  }
  return style;
}

void FinalizeEditedSurveyPointStyle(SurveyPointStyleDefinition& style) {
  style.hasExplicitMarkerGeometry = true;
  style.markerType = std::min(style.markerType, kMaxMarkerType);
  // A block marker with no block would draw nothing; Civil 3D requires a block, so fall back.
  if (style.markerType == 2 && style.markerBlockName.empty()) style.markerType = 1;
  style.customMarker = std::min(style.customMarker, kMaxCustomMarker);
  style.markerOverlay = std::min(style.markerOverlay, kMaxMarkerOverlay);
  style.markerSizeType = std::min(style.markerSizeType, kMaxSizeOption);
  style.markerOrientation = std::min(style.markerOrientation, kMaxOrientation);
  style.markerDisplay3dType = std::min(style.markerDisplay3dType, kMaxDisplay3d);
  if (!std::isfinite(style.crossSpanPlottedInches) || style.crossSpanPlottedInches <= 0.f)
    style.crossSpanPlottedInches = kFallbackSpanInches;
  style.markerSize = std::max(FiniteOr(style.markerSize, 0.0), 0.0);
  style.markerRotationRad = FiniteOr(style.markerRotationRad, 0.0);
  for (double& scale : style.markerFixedScale) scale = NonZeroOr(scale, 1.0);
  style.markerElevation = FiniteOr(style.markerElevation, 0.0);
  style.markerScaleFactor = NonZeroOr(style.markerScaleFactor, 1.0);
  for (auto& component : style.displayComponents) {
    if (component.color.empty()) component.color = "ByLayer";
    if (component.linetype.empty()) component.linetype = "ByLayer";
    if (!std::isfinite(component.linetypeScale) || component.linetypeScale <= 0.0) component.linetypeScale = 1.0;
  }
  const auto& planMarker = style.displayComponents[SurveyPointStyleMarkerComponent(SurveyPointStyleView::Plan)];
  style.markerVisible = planMarker.visible;
  style.labelVisible = style.displayComponents[SurveyPointStyleLabelComponent(SurveyPointStyleView::Plan)].visible;
  style.color = planMarker.color;
}

std::size_t ReassignSurveyPointStyle(std::vector<SurveyPoint>& points, std::vector<PointGroup>& groups,
                                     const std::string& from, const std::string& to) {
  if (from.empty() || from == to) return 0;
  std::size_t changed = 0;
  for (auto& point : points) {
    if (!SurveyPointStyleNameEquals(point.styleName, from)) continue;
    point.styleName = to;
    ++changed;
  }
  for (auto& group : groups)
    if (SurveyPointStyleNameEquals(group.pointStyleName, from)) group.pointStyleName = to;
  return changed;
}

std::string SurveyPointStyleDeleteFallback(const std::vector<SurveyPointStyleDefinition>& styles,
                                           const std::string& target) {
  for (const auto& style : styles)
    if (!SurveyPointStyleNameEquals(style.name, target) && SurveyPointStyleNameEquals(style.name, "Standard"))
      return style.name;
  for (const auto& style : styles)
    if (!SurveyPointStyleNameEquals(style.name, target)) return style.name;
  return "<none>";
}

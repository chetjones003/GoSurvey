#pragma once

// Editing rules for named survey point styles (the Civil 3D Point Style dialog): naming, the
// values the dialog shows for a style, the values it stores back, and reassigning the points and
// point groups that name a style when it is renamed or deleted. Pure functions over Survey data.

#include <cstddef>
#include <string>
#include <vector>

#include "GoSurvey/Survey/PointGroupRule.hpp"
#include "GoSurvey/Survey/SurveyPointRecords.hpp"

/// `SurveyPointStyleDefinition::markerSizeType` values, in the order of Civil 3D's Size Options.
enum class SurveyPointMarkerSizeOption : unsigned {
  DrawingScale = 0,      ///< plotted inches, scaled by the drawing / annotation scale
  RelativeToScreen = 1,  ///< percent of the view height
  AbsoluteUnits = 2,     ///< drawing units
  FixedScale = 3,        ///< plotted inches with fixed X/Y/Z block scale
};

/// Display components in `SurveyPointStyleDefinition::displayComponents`: one marker and one label
/// per view direction.
enum class SurveyPointStyleView : std::size_t { Plan = 0, Model = 1, Section = 2 };

[[nodiscard]] constexpr std::size_t SurveyPointStyleMarkerComponent(SurveyPointStyleView view) {
  return static_cast<std::size_t>(view) * 2;
}
[[nodiscard]] constexpr std::size_t SurveyPointStyleLabelComponent(SurveyPointStyleView view) {
  return static_cast<std::size_t>(view) * 2 + 1;
}

/// Case-insensitive, like \ref FindSurveyPointStyle.
[[nodiscard]] bool SurveyPointStyleNameEquals(const std::string& a, const std::string& b);

/// \p base if no style has that name, otherwise `base (2)`, `base (3)`, ...
[[nodiscard]] std::string UniqueSurveyPointStyleName(const std::vector<SurveyPointStyleDefinition>& styles,
                                                     const std::string& base);

/// The style new survey points use (SurveyPoint::styleName). It cannot be renamed or deleted, so new
/// points always name a style that exists.
inline constexpr const char* kSurveyPointStandardStyleName = "Standard";

/// Whether \p name is the protected "Standard" style (case-insensitive).
[[nodiscard]] bool SurveyPointStyleIsStandard(const std::string& name);

/// Why a name cannot be saved, or empty when it can. \p originalName is the style being edited
/// (empty for a new style); keeping its own name, or changing only its case, is allowed. The
/// "Standard" style keeps its name.
[[nodiscard]] std::string SurveyPointStyleNameProblem(const std::vector<SurveyPointStyleDefinition>& styles,
                                                      const std::string& candidate,
                                                      const std::string& originalName);

/// The values the dialog shows. A style without explicit marker geometry draws as the default
/// X marker at \p defaultSpanPlottedInches with its plain marker/label visibility and colour; the
/// result says so explicitly, so the dialog opens on what the viewport draws.
[[nodiscard]] SurveyPointStyleDefinition SurveyPointStyleForEditing(SurveyPointStyleDefinition style,
                                                                    float defaultSpanPlottedInches);

/// Makes an edited style draw from its marker settings and display components: sets explicit
/// marker geometry, mirrors the plan components into the plain visibility and colour fields the
/// plan view reads, and clamps sizes, enums and scales to valid values.
void FinalizeEditedSurveyPointStyle(SurveyPointStyleDefinition& style);

/// Whether two styles are identical in every saved field (the name compares case-sensitively).
/// Keep in step with SurveyPointStyleDefinition and SurveyPointStyleComponent.
[[nodiscard]] bool SurveyPointStylesIdentical(const SurveyPointStyleDefinition& a, const SurveyPointStyleDefinition& b);

/// Points and point groups that name \p from (case-insensitive) now name \p to. Returns the
/// number of points changed; groups are changed too but not counted.
std::size_t ReassignSurveyPointStyle(std::vector<SurveyPoint>& points, std::vector<PointGroup>& groups,
                                     const std::string& from, const std::string& to);

/// The style points move to when \p target is deleted: "Standard" if it stays, otherwise the first
/// remaining style, otherwise "<none>".
[[nodiscard]] std::string SurveyPointStyleDeleteFallback(const std::vector<SurveyPointStyleDefinition>& styles,
                                                         const std::string& target);

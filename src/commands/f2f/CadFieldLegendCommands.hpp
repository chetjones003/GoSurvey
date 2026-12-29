#pragma once

#include <GoSurvey/Survey/FieldLegend.hpp>

#include <string>
#include <vector>

struct AppCommandState;

/// Managed block definition name for the live automatic drawing legend (issue #1871).
inline constexpr const char* kAutoLegendBlockName = "F2F_AUTO_LEGEND";

/// Scans the drawing for optional non-code legend items (surface contours, utility pipes, boundary lines).
[[nodiscard]] GoSurvey::Survey::f2f::DrawingLegendExtraContext DetectDrawingLegendExtraContext(
    const AppCommandState& st);

/// Returns the ordered legend entries that will be drawn for the current drawing under \p options.
[[nodiscard]] std::vector<GoSurvey::Survey::f2f::LegendEntry> CollectDrawingLegendEntries(
    const AppCommandState& st,
    const GoSurvey::Survey::f2f::DrawingLegendOptions& options);

/// True when at least one `F2F_AUTO_LEGEND` insert exists in Model Space or any Paper Space layout.
[[nodiscard]] bool HasPlacedDrawingLegend(const AppCommandState& st);

/// Rebuilds the `F2F_AUTO_LEGEND` block definition in place if it is placed anywhere in the drawing.
/// Called automatically from Field-to-Finish rebuilds so live legends stay current as codes are added/removed.
bool RefreshDrawingLegend(AppCommandState& st);

/// Saves \p options on the drawing, rebuilds `F2F_AUTO_LEGEND`, and inserts a new legend block reference
/// into the active space (Paper Space inches on a Layout tab, Model Space scaled by drawing scale on Model).
bool PlaceDrawingLegend(AppCommandState& st,
                        const GoSurvey::Survey::f2f::DrawingLegendOptions& options,
                        bool hasExplicitPos, double x, double y,
                        std::vector<std::string>& log);

/// Saves \p options on the drawing and refreshes every placed `F2F_AUTO_LEGEND` insert in place (undoable).
bool UpdateDrawingLegendOptions(AppCommandState& st,
                                const GoSurvey::Survey::f2f::DrawingLegendOptions& options,
                                std::vector<std::string>& log);

/// Command-line entry point for `LEGEND` / `F2FLEGEND` / `AUTOLEGEND`.
void RunDrawingLegendCommand(AppCommandState& st,
                             const std::string& args,
                             std::vector<std::string>& log);

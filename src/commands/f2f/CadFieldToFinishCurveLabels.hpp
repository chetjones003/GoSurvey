#pragma once

struct AppCommandState;
namespace GoSurvey::Survey::f2f {
struct FieldToFinishResult;
}

/// Brings the labels on the arcs Field-to-Finish fitted by itself (issue #1864) in line with \p built: adds,
/// updates and removes them. A label keeps its id and text style; a detached one is left alone.
void SyncFieldToFinishCurveLabels(AppCommandState& st, const GoSurvey::Survey::f2f::FieldToFinishResult& built);

/// Refits the labels' frames after the drawing scale changed their text height.
void RescaleFieldToFinishCurveLabels(AppCommandState& st);

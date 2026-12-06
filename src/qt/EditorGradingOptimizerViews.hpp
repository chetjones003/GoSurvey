#pragma once
// Issue #813: the views of the Grading Optimization window (EditorGradingOptimizer.cpp) and what they draw.

#include <GoSurvey/Terrain/gradingoptimize.hpp>

#include <QColor>
#include <QString>

#include <memory>
#include <vector>

class QWidget;

namespace gradingopt {

bool IsDark();

struct Palette {
  QColor canvas, grid, text, muted, accent, warn, cut, fill, neutral, ground, design, ghost, water;
};
Palette ThemePalette();

QString PhaseName(GoSurvey::Terrain::GradingOptimizationPhase phase);
QColor PhaseColor(GoSurvey::Terrain::GradingOptimizationPhase phase, const Palette& p);
/// \p value with a + when positive, and no sign when it rounds to zero at \p decimals.
QString Signed(double value, int decimals);
/// Cubic feet as unsigned-looking cubic yards text, "400.00 yd³".
QString Yd3(double ft3, int decimals);
/// "2 low areas · deepest 1.12 ft over 2300 ft²"; empty when nothing ponds.
QString PondNote(const GoSurvey::Terrain::GradingPonding& ponding);
/// A round number near `span / divisions`: 1, 2 or 5 times a power of ten.
double NiceStep(double span, int divisions);

// What the three views draw. The window owns it; the views read it on paint.
struct Scene {
  std::shared_ptr<const GoSurvey::Terrain::GradingOptimizationPicture> picture;
  std::vector<float> hillshade;  // per raster cell, 0..1; NaN where there is no ground
  std::vector<GoSurvey::Terrain::GradingOptimizationStep> steps;  // shown so far
  double offset = 0.0;           // the pad's shown offset, animated between steps
  double targetFt3 = 0.0;
  double toleranceFt3 = GoSurvey::Terrain::kGradingOptimizationToleranceFt3;  // the target is met within this
  double depthScale = 1.0;       // depth, in feet, that reaches full colour
  double contourInterval = 0.0;  // ground contour spacing in feet; 0 draws none
  bool finished = false;
  QString groundName, groupName;
  int precision = 2;  // decimals for volumes and offsets, from the drawing's display precision
  GoSurvey::Terrain::GradingPonding ponding;  // where water stands at the settled step; empty while the pad moves
};

/// The views read \p scene on every paint; the window owns it and calls update() when it changes.
QWidget* MakeSiteView(const Scene& scene, QWidget* parent);     ///< 3D view; drag to turn
QWidget* MakePlanView(const Scene& scene, QWidget* parent);     ///< plan: cut and fill depth, contours
QWidget* MakeSectionView(const Scene& scene, QWidget* parent);  ///< section A-A'
QWidget* MakeSearchView(const Scene& scene, QWidget* parent);   ///< net volume against elevation change

}  // namespace gradingopt

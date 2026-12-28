#pragma once
// Issues #813 and #1783: the views of the Grading Optimization window (EditorGradingOptimizer.cpp) and what they draw.

#include <GoSurvey/Terrain/gradingoptimize.hpp>

#include <QColor>
#include <QPointF>
#include <QPolygonF>
#include <QString>

#include <cstdint>
#include <memory>
#include <vector>

class QPainter;
class QRect;
class QWidget;

namespace gradingopt {

bool IsDark();

struct Palette {
  QColor canvas, grid, text, muted, accent, warn, cut, fill, neutral, ground, design, ghost, water;
};
Palette ThemePalette();
/// \p a blended towards \p b by \p t in 0..1.
QColor Mix(const QColor& a, const QColor& b, double t);

/// \p value with a + when positive, and no sign when it rounds to zero at \p decimals.
QString Signed(double value, int decimals);
/// Cubic feet as unsigned-looking cubic yards text, "400.00 yd³".
QString Yd3(double ft3, int decimals);
/// "2 low areas · deepest 1.12 ft over 2300 ft²"; empty when nothing ponds.
QString PondNote(const GoSurvey::Terrain::GradingPonding& ponding);
/// A round number near `span / divisions`: 1, 2 or 5 times a power of ten.
double NiceStep(double span, int divisions);
/// Decimals that tell ticks \p step apart: 0 for 1 or more, 1 for 0.2, 2 for 0.05.
int StepDecimals(double step);
/// Contours through a triangulation (\p vertsXyz, \p indices) at every multiple of \p interval, as GL_LINES endpoint
/// pairs (x,y,z each). Every fifth level goes to \p major, the rest to \p minor.
void ContourSegments(const std::vector<double>& vertsXyz, const std::vector<std::uint32_t>& indices, double interval,
                     std::vector<double>* minor, std::vector<double>* major);

/// One answer the search tried, as the Search chart plots it.
struct Candidate {
  double cutFt3 = 0.0, fillFt3 = 0.0;
  bool breaksMust = false, breaksShould = false;
  bool best = false;  ///< it ranked above every answer before it when it was tried
};

/// A rule drawn on the views (issue #1783): a lock, a drain, the way a member must fall, or (issue #1784) a shed
/// point. Drawing-local plan coordinates.
struct Marker {
  enum class Kind { Lock, Drain, Fall, Outlet } kind = Kind::Lock;
  double x = 0.0, y = 0.0;
  double towardDeg = 0.0;  ///< Fall: the downhill direction, counter-clockwise from east
  QString label;
};

/// Shared by the views: the colour legend along a view's foot, a rule's symbol at \p at (\p dir is its screen
/// direction, y down), and the view's title with a note on the right.
void DrawMeaningLegend(QPainter& g, const QRect& r, bool showStart, bool showWater, const Palette& p);
void DrawMarker(QPainter& g, const Marker& m, QPointF at, QPointF dir, const Palette& p);
void DrawPanelTitle(QPainter& g, const QRect& r, const QString& title, const QString& note, const Palette& p);

/// A line drawn on the views (issue #1784): an edge outlet, or a valley or ridge Drainage drew. Drawing-local XYZ.
struct SceneLine {
  enum class Kind { Outlet, Valley, Ridge } kind = Kind::Outlet;
  std::vector<double> xyz;
};
/// \p line through its screen points \p at.
void DrawSceneLine(QPainter& g, SceneLine::Kind kind, const QPolygonF& at, const Palette& p);

// What the views draw. The window owns it; the views read it on paint.
struct Scene {
  /// The ground and the group as drawn: the start every answer is measured from.
  std::shared_ptr<const GoSurvey::Terrain::GradingOptimizationPicture> picture;
  /// The answer on show, on the same raster as `picture`; null shows the group as drawn.
  std::shared_ptr<const GoSurvey::Terrain::GradingOptimizationPicture> moved;
  std::vector<float> hillshade;  // per raster cell, 0..1; NaN where there is no ground
  std::vector<Candidate> candidates;  // every answer tried so far, in order
  std::vector<int> answers;           // the candidates the search kept, best first (indices into `candidates`)
  int shownAnswer = -1;               // the one on show, an index into `answers`
  bool haveVolumes = false;
  double cutFt3 = 0.0, fillFt3 = 0.0, netFt3 = 0.0;  // of the answer on show
  QString moveNote;                   // how the answer on show moves the group, in a few words
  double targetFt3 = 0.0;
  double depthScale = 1.0;       // depth, in feet, that reaches full colour
  double contourInterval = 0.0;  // ground contour spacing in feet; 0 draws none
  bool finished = false;
  QString groundName, groupName;
  int precision = 2;  // decimals for volumes and offsets, from the drawing's display precision
  GoSurvey::Terrain::GradingPonding ponding;  // where water stands with the answer on show
  std::vector<Marker> markers;
  std::vector<SceneLine> ruleLines;    // the group's edge outlets
  std::vector<SceneLine> answerLines;  // the valleys and ridges of the answer on show, when Drainage regraded it

  /// The design elevation on show at raster cell \p k: the answer's, or the drawn one.
  [[nodiscard]] float DesignZ(size_t k) const { return (moved ? *moved : *picture).designZ[k]; }
  [[nodiscard]] const std::vector<double>& SectionDesignZ() const { return (moved ? *moved : *picture).sectionDesignZ; }
};

/// The views read \p scene on every paint; the window owns it and calls update() when it changes.
QWidget* MakeSiteView(const Scene& scene, QWidget* parent);     ///< 3D view, drawn by the viewport renderer (EditorGradingOptimizer3D.cpp)
QWidget* MakePlanView(const Scene& scene, QWidget* parent);     ///< plan: cut and fill depth, contours, rules
QWidget* MakeSectionView(const Scene& scene, QWidget* parent);  ///< section A-A'
QWidget* MakeSearchView(const Scene& scene, QWidget* parent);   ///< earthwork of every answer tried

}  // namespace gradingopt

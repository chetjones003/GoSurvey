// The Properties panel gives the hand-calculated answer, the same one every command gives (issue #1906).
// Runs the real editor window, off screen: each course is typed as a LINE, selected, and read off the panel.

#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QLabel>
#include <QLineEdit>
#include <QScrollArea>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "../HandMath.hpp"
#include "../HandMathShapes.hpp"
#include "CadCommands.hpp"
#include "EditorWindow.hpp"

namespace {

using handmath::Course;
using handmath::Typed;

/// What the panel shows under \p name.
template <typename Widget>
std::string Shown(EditorWindow& window, const char* name) {
  auto* panel = window.findChild<QScrollArea*>("propertiesPanel");
  auto* field = panel && panel->widget() ? panel->widget()->findChild<Widget*>(name) : nullptr;
  return field ? field->text().remove(QLocale().groupSeparator()).toStdString() : std::string("(no ") + name + ")";
}

/// Puts \p text in the field \p name, or leaves it as it is, and presses Enter.
void Enter(EditorWindow& window, const char* name, const char* text = nullptr) {
  auto* field = window.findChild<QScrollArea*>("propertiesPanel")->widget()->findChild<QLineEdit*>(name);
  REQUIRE(field);
  if (text) field->setText(text);
  field->editingFinished();
  QCoreApplication::processEvents();
}

/// Shapes against HandMathShapes.py and HandMathAreas.py, several at once, and what typing in the panel stores (issue #1908).
void ShapesAndEdits(EditorWindow& window) {
  AppCommandState& st = window.State();
  using T = SelectedEntity::Type;
  const std::vector<handmath::Shape> shapes = handmath::AddShapes(st.drawing);
  int wrong = 0, checked = 0;
  std::string first;
  const auto expect = [&](size_t i, const char* what, std::string shown, const std::string& answer) {
    ++checked;
    if (shown.size() > 2 && shown.substr(shown.size() - 2) == "\xC2\xB0") shown.resize(shown.size() - 2);
    shown = shown.substr(0, shown.find(' '));
    if (shown != answer && ++wrong <= 12) first += "\n  shape " + std::to_string(i) + " " + what + ": shown " + shown + ", by hand " + answer;
  };
  using handmath::Rounded;
  using handmath::RoundedMils;
  for (size_t i = 0; i < shapes.size(); ++i) {
    const handmath::Shape& s = shapes[i];
    const int places = i % 2 ? 2 : 4;
    st.displayLinearPrecision = places;
    st.selection = {s.entity};
    window.Submit("REGEN");
    const auto label = [&](const char* name) { return Shown<QLabel>(window, name); };
    const auto centre = [&](const std::string& text) {
      return text.substr(0, text.rfind(' '));  // without the elevation
    };
    // Tenths of a second to degrees, by long division.
    const long long tenths = std::llabs(s.sweep), degrees = tenths / 36000;
    long long left = tenths % 36000;
    std::string sweep = std::to_string(degrees) + ".";
    for (int k = 0; k < 20; ++k, left = left * 10 % 36000) sweep += static_cast<char>('0' + left * 10 / 36000);
    if (s.entity.type == T::Circle) {
      expect(i, "Circumference", label("propDerivedCircumference"), Rounded(s.length, places));
      expect(i, "Area", label("propDerivedArea"), Rounded(s.area, places));
      expect(i, "Diameter", label("propDerivedDiameter"), RoundedMils(2 * s.radius, places));
      expect(i, "Radius", Shown<QLineEdit>(window, "propCircleRadius"), RoundedMils(s.radius, places));
      expect(i, "Center X", Shown<QLineEdit>(window, "propCircleCenterX"), RoundedMils(s.e, places));
      expect(i, "Center Y", Shown<QLineEdit>(window, "propCircleCenterY"), RoundedMils(s.n, places));
    } else if (s.entity.type == T::Arc) {
      expect(i, "Arc length", label("propArcLength"), Rounded(s.length, places));
      expect(i, "Arc radius", label("propArcRadius"), RoundedMils(s.radius, places));
      expect(i, "Arc sweep", label("propArcSweep"), Rounded(sweep, places));
      CHECK(centre(label("propArcCenter")) == RoundedMils(s.e, places) + " " + RoundedMils(s.n, places));
    } else if (s.entity.type == T::Ellipse) {
      expect(i, "Ellipse length", label("propEllipseLength"), Rounded(s.length, places));
      expect(i, "Ellipse area", label("propEllipseArea"), Rounded(s.area, places));
      expect(i, "Major radius", label("propEllipseMajor"), Rounded(s.major, places));
      expect(i, "Minor radius", label("propEllipseMinor"), Rounded(s.minor, places));
      expect(i, "Ellipse sweep", label("propEllipseSweep"), Rounded(sweep, places));
      CHECK(centre(label("propEllipseCenter")) == RoundedMils(s.e, places) + " " + RoundedMils(s.n, places));
    } else if (s.entity.type == T::Spline) {
      expect(i, "Spline length", label("propSplineLength"), Rounded(s.length, places));
    } else {
      expect(i, "Plan length", label("propPolylinePlanLength"), Rounded(s.length, places));
      expect(i, "Spatial length", label("propPolylineSpatialLength"), Rounded(s.length, places));
      if (!s.area.empty()) expect(i, "Polyline area", label("propPolylineArea"), Rounded(s.area, places));
    }
  }
  INFO(wrong << " of " << checked << " wrong" << first);
  CHECK(wrong == 0);
  CHECK(checked >= 1000);

  // Several at once: the same answer when they agree, not one of them when they don't.
  st.displayLinearPrecision = 3;
  st.selection = {shapes[0].entity, shapes[0].entity};
  window.Submit("REGEN");
  CHECK(Shown<QLabel>(window, "propMultiArea") == Rounded(shapes[0].area, 3));
  CHECK(Shown<QLabel>(window, "propMultiCircumference") == Rounded(shapes[0].length, 3));
  st.selection = {shapes[0].entity, shapes[1].entity};
  window.Submit("REGEN");
  CHECK(Shown<QLabel>(window, "propMultiArea") != Rounded(shapes[0].area, 3));

  // Enter in a field that shows a rounded number leaves the number behind it alone; a typed one is kept whole.
  st.displayLinearPrecision = 2;
  const size_t c = static_cast<size_t>(shapes[2].entity.index);
  st.drawing.circleComponent(c, CadCircleComponent::Radius) = 123.456789;
  st.selection = {shapes[2].entity};
  window.Submit("REGEN");
  CHECK(Shown<QLineEdit>(window, "propCircleRadius") == "123.46");
  Enter(window, "propCircleRadius");
  CHECK(st.drawing.circle(c).r == 123.456789);
  Enter(window, "propCircleRadius", "98.7654321");
  CHECK(st.drawing.circle(c).r == 98.7654321);
  Enter(window, "propCircleCenterX", "2345678.901");
  CHECK(st.drawing.circle(c).cx == 2345678.901 - st.drawing.worldDocumentOriginX);

  SurveyPoint point;
  point.id = 7001;
  point.easting = 403.123456;
  point.northing = 88.654321;
  point.elevation = 101.987654;
  st.drawing.surveyPoints.push_back(point);
  const size_t p = st.drawing.surveyPoints.size() - 1;
  st.selection.clear();
  st.selectedSurveyPointIndices = {static_cast<int>(p)};
  window.Submit("REGEN");
  for (const char* name : {"propSurveyPointEasting", "propSurveyPointNorthing", "propSurveyPointElevation"}) Enter(window, name);
  CHECK(st.drawing.surveyPoints[p].easting == 403.123456);
  CHECK(st.drawing.surveyPoints[p].northing == 88.654321);
  CHECK(st.drawing.surveyPoints[p].elevation == 101.987654);
  Enter(window, "propSurveyPointNorthing", "654321.098");
  CHECK(st.drawing.surveyPoints[p].northing == 654321.098 - st.drawing.worldDocumentOriginY);
  st.selectedSurveyPointIndices.clear();

  alignment::Alignment route;
  REQUIRE(route.AppendTangent({0.0, 0.0}, 0.3, 403.0));
  route.name = "Route";
  route.startingStation = 1000.123456;
  st.drawing.alignments.push_back(route);
  st.selection = {{T::Alignment, static_cast<int>(st.drawing.alignments.size()) - 1}};
  window.Submit("REGEN");
  Enter(window, "propAlignmentStartStation");
  CHECK(st.drawing.alignments.back().StartStation() == 1000.123456);
  Enter(window, "propAlignmentStartStation", "20+00.5");
  CHECK(st.drawing.alignments.back().StartStation() == 2000.5);
}

}  // namespace

TEST_CASE("The Properties panel matches hand math", "[qt][handmath][issue1906]") {
  // Its own settings and folders, so a run never touches the user's GoSurvey.
  QStandardPaths::setTestModeEnabled(true);
  QTemporaryDir home;
  for (const char* folder : {"APPDATA", "LOCALAPPDATA"}) qputenv(folder, home.path().toLocal8Bit());
  int argc = 1;
  char name[] = "GoSurveyQtTests";
  char* argv[] = {name, nullptr};
  QApplication app(argc, argv);
  app.setOrganizationName("GoSurveyTests");
  app.setApplicationName("PropertiesPanel");
  EditorWindow window;
  AppCommandState& st = window.State();
  std::snprintf(st.defaultDrawingTemplatePathUtf8, sizeof(st.defaultDrawingTemplatePathUtf8), "%s", GOSURVEY_DEFAULT_TEMPLATE);
  window.Submit("NEW");
  REQUIRE(st.activeDrawingIdx > 0);

  int wrong = 0, checked = 0;
  std::string first;
  const auto expect = [&](const Course& c, const char* what, const std::string& shown, const std::string& answer) {
    ++checked;
    if (shown == answer) return;
    if (++wrong <= 12)
      first += "\n  " + Typed(c.e) + "," + Typed(c.n) + " + " + Typed(c.dE) + "," + Typed(c.dN) + " " + what + "\n    shown    " +
               shown + "\n    expected " + answer;
  };
  std::vector<std::string> log;
  size_t index = 0;
  for (const Course& c : handmath::kCourses) {
    ++index;
    // Straight to the command engine: the window redraws after everything typed in it, which is slow.
    for (const std::string& line : {std::string("LINE"), Typed(c.e) + "," + Typed(c.n),
                                    Typed(c.e + c.dE) + "," + Typed(c.n + c.dN)}) {
      char buf[256];
      std::snprintf(buf, sizeof(buf), "%s", line.c_str());
      ProcessCommandLineSubmit(buf, sizeof(buf), st, log);
    }
    CancelActiveCommand(st, log);
    REQUIRE(st.drawing.lineCount() == index);
    for (const int places : {2, 4}) {
      st.displayLinearPrecision = places;
      st.angleDisplayPrecision = places == 2 ? 0 : 1;
      st.angleDisplayType = static_cast<int>(index % 3);
      st.selection = {{SelectedEntity::Type::LineSeg, static_cast<int>(index) - 1}};
      window.Submit("REGEN");
      const std::string length = Shown<QLabel>(window, "propDerivedLength");
      expect(c, "Length", length.substr(0, length.find(' ')), handmath::Rounded(c.distance, places));
      const std::string direction = st.angleDisplayType == 0   ? handmath::Degrees(c, st.angleDisplayPrecision)
                                    : st.angleDisplayType == 1 ? handmath::DegMinSec(c, st.angleDisplayPrecision)
                                                               : handmath::Bearing(c, st.angleDisplayPrecision);
      expect(c, "Rotation rel. north", Shown<QLabel>(window, "propDerivedBearing"), direction);
      expect(c, "Start X", Shown<QLineEdit>(window, "propLineStartX"), handmath::RoundedMils(c.e, places));
      expect(c, "Start Y", Shown<QLineEdit>(window, "propLineStartY"), handmath::RoundedMils(c.n, places));
      expect(c, "End X", Shown<QLineEdit>(window, "propLineEndX"), handmath::RoundedMils(c.e + c.dE, places));
      expect(c, "End Y", Shown<QLineEdit>(window, "propLineEndY"), handmath::RoundedMils(c.n + c.dN, places));
    }
  }
  INFO(wrong << " of " << checked << " wrong" << first);
  CHECK(checked == 12 * static_cast<int>(std::size(handmath::kCourses)));
  CHECK(wrong == 0);
  ShapesAndEdits(window);
}

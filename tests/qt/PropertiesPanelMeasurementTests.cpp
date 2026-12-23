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
}

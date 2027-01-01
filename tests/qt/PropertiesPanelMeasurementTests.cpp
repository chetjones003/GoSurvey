// The Properties panel gives the hand-calculated answer, the same one every command gives (issue #1906).
// Runs the real editor window, off screen: each course is typed as a LINE, selected, and read off the panel.

#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QEventLoop>
#include <QFile>
#include <QLabel>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSlider>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "../HandMath.hpp"
#include "../HandMathShapes.hpp"
#include "AdjustmentWindow.hpp"
#include "CadCommands.hpp"
#include "CompactStyle.hpp"
#include "EditorAlignmentCreate.hpp"
#include "EditorWindow.hpp"
#include "QtAppearance.hpp"
#include "RibbonCatalog.hpp"
#include "StyleEditors.hpp"
#include "TraverseActions.hpp"
#include <GoSurvey/Pdf/PdfDocument.hpp>
#include <GoSurvey/Survey/CoordinateSystems.hpp>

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

/// Runs \p open. When the window \p name comes up, does \p edit there and presses OK; every other one is closed.
bool PressOk(const char* name, const std::function<void()>& open, const std::function<void(QDialog&)>& edit = {}) {
  bool pressed = false;
  QObject waiting;  // its end takes the last look still to come with it
  std::function<void()> look = [&] {
    QTimer::singleShot(20, &waiting, look);  // before the press: a window may open another
    auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    if (!dialog) return;
    if (dialog->objectName() == name && !pressed) {
      if (edit) edit(*dialog);
      pressed = true;
      for (auto* button : dialog->findChildren<QPushButton*>())
        if (button->text().remove('&') == "OK") return button->click();
      dialog->reject();
    } else if (auto* modify = dialog->findChild<QPushButton*>("pageSetupModify"); modify && !pressed) {
      dialog->findChild<QListWidget*>("pageSetupList")->setCurrentRow(0);
      modify->click();
    } else {
      dialog->reject();
    }
  };
  QTimer::singleShot(0, &waiting, look);
  open();
  return pressed;
}

/// A window that is opened and closed with OK stores what was there, to the last digit, and an edit to one box leaves the
/// others alone (issue #1908).
void OkChangesNothing(EditorWindow& window) {
  AppCommandState& st = window.State();
  const double third = 1.0 / 3.0;

  // A 4 degree curve: 5729.577951 / 4.
  const alignment::CurveSettings curve = {true, 1432.3944878270581, 250.12345678901234, 175.98765432109876};
  st.alignmentCurveSettings = curve;
  QString command;
  CHECK(PressOk("curveSpiralSettingsDialog", [&] { command = RunCurveSpiralSettingsDialog(&window, st, {}); }));
  st.alignmentCurveSettings = {};
  window.Submit(command);
  CHECK(st.alignmentCurveSettings.radius == curve.radius);
  CHECK(st.alignmentCurveSettings.spiralInLength == curve.spiralInLength);
  CHECK(st.alignmentCurveSettings.spiralOutLength == curve.spiralOutLength);

  DimensionStyle dim;
  dim.name = "Metric";
  dim.unitScale = 1200.0 / 3937.0;  // US survey feet shown in metres
  dim.textSizeInches = 0.0787401574803149;
  dim.arrowSizeInches = third;
  DimensionStyle dim_after = dim;
  CHECK(PressOk("dimensionStyleEditor", [&] { EditDimensionStyleDialog(&window, &dim_after, false, {}, 2); }));
  CHECK(dim_after.unitScale == dim.unitScale);
  CHECK(dim_after.textSizeInches == dim.textSizeInches);
  CHECK(dim_after.arrowSizeInches == dim.arrowSizeInches);
  // Feet and inches in a drawing in metres: 1 / 0.0254 inches in each.
  dim_after.unitScale = 1.0;
  CHECK(PressOk("dimensionStyleEditor", [&] { EditDimensionStyleDialog(&window, &dim_after, false, {}, 6); }, [](QDialog& d) {
    auto* format = d.findChild<QComboBox*>("unitFormat");
    format->setCurrentText(DimUnitFormatName(DimUnitFormat::Architectural));
  }));
  CHECK(std::fabs(dim_after.unitScale - 39.370078740157480) < 1e-11);

  TextStyle text;
  text.name = "Slant";
  text.heightInches = third, text.widthFactor = 0.8765432109876543, text.obliqueDeg = 14.123456789012345;
  TextStyle text_after = text;
  CHECK(PressOk("textStyleEditor", [&] { EditTextStyleDialog(&window, &text_after, false); }));
  CHECK(text_after.heightInches == text.heightInches);
  CHECK(text_after.widthFactor == text.widthFactor);
  CHECK(text_after.obliqueDeg == text.obliqueDeg);

  // Contours every 0.1 and 0.5 m in a drawing in feet; then the major one is changed to 1 m.
  SurfaceStyle contours;
  contours.name = "Metric contours";
  contours.minorIntervalFt = 0.1 / 0.3048, contours.majorIntervalFt = 0.5 / 0.3048;
  contours.analysisMode = SurfaceAnalysisMode::Elevation;
  contours.bands.resize(1);
  contours.bands[0].upperBound = 100.0 / 0.3048;
  st.drawing.surfaceStyles.push_back(contours);
  st.surfaceStyleEditorFocusName = contours.name;
  st.showSurfaceStyleWindow = true;
  CHECK(PressOk("surfaceStyleDialog", [&] { window.Submit("REGEN"); }, [&](QDialog& d) {
    auto* bound = d.findChild<QDoubleSpinBox*>("surfaceStyleBound_bands_0");
    REQUIRE(bound);
    bound->editingFinished();
    CHECK(st.drawing.surfaceStyles.back().bands[0].upperBound == contours.bands[0].upperBound);
    d.findChild<QDoubleSpinBox*>("surfaceStyleMajorInterval")->setValue(1.0 / 0.3048);
  }));
  CHECK(st.drawing.surfaceStyles.back().minorIntervalFt == contours.minorIntervalFt);
  CHECK(std::fabs(st.drawing.surfaceStyles.back().majorIntervalFt - 1.0 / 0.3048) < 1e-11);

  // A 1:3 slope, as cut and as fill.
  CadGradingPreset grading;
  grading.name = "Thirds";
  grading.cutRun = third, grading.fillRun = 2.0 * third;
  grading.target = CadGradingDefinition::Target::Distance, grading.targetValue = 10.0 * third, grading.distanceGradePercent = -2.0 * third;
  st.drawing.gradingPresets = {grading};
  for (auto* action : window.findChildren<QAction*>())
    if (action->property("ribbonCommand").toString() == "GRADING") {
      action->trigger();
      break;
    }
  auto* palette = window.findChild<QDialog*>("gradingToolsPalette");
  REQUIRE(palette);
  QApplication::processEvents();
  // Issue #2016: Grading inputs, right-column tools, and status footer must never overlap,
  // and the default size must show the entire dialog without scrolling.
  {
    auto* scroll = palette->findChild<QScrollArea*>("gradingPaletteScroll");
    auto* status = palette->findChild<QLabel*>("gradingStatus");
    auto* inputsBox = palette->findChild<QWidget*>("gradingInputsGroup");
    auto* groupBox = palette->findChild<QWidget*>("gradingGroupToolsBox");
    auto* presetBox = palette->findChild<QWidget*>("gradingPresetsBox");
    auto* copyBox = palette->findChild<QWidget*>("gradingCopyBox");
    auto* cutField = palette->findChild<QWidget*>("gradingCutSlope");
    auto* fillField = palette->findChild<QWidget*>("gradingFillSlope");
    auto* groupName = palette->findChild<QWidget*>("gradingGroupName");
    auto* addBtn = palette->findChild<QWidget*>("gradingAdd");
    REQUIRE((scroll && status && inputsBox && groupBox && presetBox && copyBox &&
             cutField && fillField && groupName && addBtn && scroll->widget()));
    const auto rectInBody = [&](QWidget* w) {
      return QRect(w->mapTo(scroll->widget(), QPoint(0, 0)), w->size());
    };
    const auto checkLayout = [&](bool expectNoScroll) {
      QApplication::processEvents();
      const char* const leftRows[] = {
          "gradingFeatureLine", "gradingTarget", "gradingSurface",
          "gradingTargetValue", "gradingDistanceGrade", "gradingCutSlope",
          "gradingSide", "gradingApply"};
      QRect previous;
      for (const char* fieldName : leftRows) {
        auto* field = palette->findChild<QWidget*>(fieldName);
        REQUIRE(field);
        const QRect rect = rectInBody(field);
        CHECK(rect.height() >= 18);
        if (!previous.isNull()) {
          CHECK(rect.top() > previous.bottom());
          CHECK_FALSE(rect.intersects(previous));
        }
        previous = rect;
      }
      const QRect cutRect = rectInBody(cutField);
      const QRect fillRect = rectInBody(fillField);
      CHECK(fillRect.height() >= 18);
      CHECK(fillRect.left() > cutRect.right());
      CHECK_FALSE(fillRect.intersects(cutRect));

      const QRect inputsRect = rectInBody(inputsBox);
      const QRect groupRect = rectInBody(groupBox);
      const QRect presetRect = rectInBody(presetBox);
      const QRect copyRect = rectInBody(copyBox);
      CHECK(groupRect.left() > inputsRect.right());
      CHECK(presetRect.top() > groupRect.bottom());
      CHECK(copyRect.top() > presetRect.bottom());
      CHECK(rectInBody(addBtn).top() > rectInBody(groupName).bottom());

      const QRect scrollRect(scroll->mapTo(palette, QPoint(0, 0)), scroll->size());
      const QRect statusRect(status->mapTo(palette, QPoint(0, 0)), status->size());
      CHECK(statusRect.top() > scrollRect.bottom());
      CHECK_FALSE(statusRect.intersects(scrollRect));
      if (expectNoScroll) {
        CHECK(scroll->verticalScrollBar()->maximum() == 0);
      }
    };
    const QSize defaultSize = palette->size();
    checkLayout(true);
    palette->resize(480, 320);
    checkLayout(false);
    palette->resize(defaultSize);
    QApplication::processEvents();
  }
  auto* presets = palette->findChild<QComboBox*>("gradingPreset");
  presets->setCurrentIndex(-1);
  presets->setCurrentIndex(0);
  palette->findChild<QPushButton*>("gradingPresetUpdate")->click();
  REQUIRE(st.drawing.gradingPresets.size() == 1);
  CHECK(st.drawing.gradingPresets[0].cutRun == grading.cutRun);
  CHECK(st.drawing.gradingPresets[0].fillRun == grading.fillRun);
  CHECK(st.drawing.gradingPresets[0].targetValue == grading.targetValue);
  CHECK(st.drawing.gradingPresets[0].distanceGradePercent == grading.distanceGradePercent);
  palette->close();

  // A plotted sheet: A1 in inches, 1 : 8 1/3.
  REQUIRE_FALSE(st.drawing.paperLayouts.empty());
  auto& sheet = st.drawing.paperLayouts[0];
  PageSetup setup = PageSetupFromLayout(sheet, "");
  setup.presetIdx = -1, setup.fitToPaper = false, setup.centerPlot = false;
  setup.portraitWidthIn = 594.0 / 25.4, setup.portraitHeightIn = 841.0 / 25.4, setup.scaleModelPerPaperIn = 25.0 / 3.0;
  setup.offsetXIn = 5.0 / 25.4, setup.offsetYIn = 7.0 / 25.4;
  ApplyPageSetupToLayout(sheet, setup);
  st.pageSetupLayoutIdx = 0;
  st.showPageSetupManager = true;
  CHECK(PressOk("pageSetupEditor", [&] { window.Submit("REGEN"); }));
  const PageSetup after = PageSetupFromLayout(st.drawing.paperLayouts[0], "");
  CHECK(after.portraitWidthIn == setup.portraitWidthIn);
  CHECK(after.portraitHeightIn == setup.portraitHeightIn);
  CHECK(after.scaleModelPerPaperIn == setup.scaleModelPerPaperIn);
  CHECK(after.offsetXIn == setup.offsetXIn);
  CHECK(after.offsetYIn == setup.offsetYIn);
}

/// A traverse saved in metres and opened in the window of a drawing in feet: the lengths and the instrument's errors by hand,
/// k as it was, before and after a setting is applied (issue #1908).
void TraverseFromAnotherUnit(EditorWindow& window) {
  AppCommandState& st = window.State();
  st.drawing.drawingInsUnits = 2;
  st.drawing.drawingSettings.footDefinition = decltype(st.drawing.drawingSettings.footDefinition)::International;
  TraverseData job;
  job.metersPerUnit = 1.0;
  job.refractionCoeff = 0.1428571;
  job.applyCurvRefCorr = true;
  for (const double metres : {100.0, 87.654, 1234.567}) {
    TraverseLeg leg;
    leg.stationId = static_cast<int>(job.legs.size()) + 2;
    leg.horizAngleDeg = 91.5, leg.hasHorizAngle = true;
    leg.horizDist = metres, leg.hasHorizDist = true;
    job.legs.push_back(leg);
  }
  TraverseMeasSet reading;
  reading.setNo = 1, reading.f1HzDec = 91.5, reading.hasF1 = true;
  for (TraverseLeg& leg : job.legs) leg.rawSets = {reading};
  LsaWeights errors;
  errors.sigmaDistConstFt = 0.002, errors.sigmaDistPpm = 1.23456, errors.sigmaAngleSec = 1.0 / 3.0;
  errors.centeringInstrumentFt = 0.0015, errors.centeringTargetFt = 0.0025;
  errors.refractionCoefficient = 0.0714285714;
  QTemporaryDir folder;
  const QString path = folder.path() + "/metres.gstrav";
  std::string why;
  REQUIRE(SaveTraverseDataFile(path.toUtf8().toStdString(), job, errors, why));

  std::vector<std::string> log;
  AdjustmentWindow adjustment(st, log, &window);
  QString reason;
  REQUIRE(adjustment.LoadFile(path, reason));
  auto* apply = adjustment.findChild<QPushButton*>("issue915ApplySettings");
  CHECK_FALSE(apply->isEnabled());  // nothing was edited yet
  auto* corrected = adjustment.findChild<QCheckBox*>("adjustmentCurvRefr");
  corrected->toggle();
  corrected->toggle();
  adjustment.findChild<QDoubleSpinBox*>("issue915ZenithSigma")->setValue(7.0);
  CHECK(apply->isEnabled());
  apply->click();

  const TraverseData& is = st.traverseData;
  REQUIRE(is.legs.size() == 3);
  // By hand: metres / 0.3048.
  CHECK(std::fabs(is.legs[0].horizDist - 328.08398950131234) < 1e-10);
  CHECK(std::fabs(is.legs[1].horizDist - 287.57874015748031) < 1e-10);
  CHECK(std::fabs(is.legs[2].horizDist - 4050.4166666666667) < 1e-9);
  CHECK(is.refractionCoeff == job.refractionCoeff);
  const LsaWeights& now = st.traverseLsaWeights;
  CHECK(now.sigmaZenithSec == 7.0);
  CHECK(std::fabs(now.sigmaDistConstFt - 0.0065616797900262467) < 1e-17);
  CHECK(std::fabs(now.centeringInstrumentFt - 0.0049212598425196850) < 1e-17);
  CHECK(std::fabs(now.centeringTargetFt - 0.0082020997375328084) < 1e-17);
  CHECK(now.sigmaDistPpm == errors.sigmaDistPpm);
  CHECK(now.sigmaAngleSec == errors.sigmaAngleSec);
  CHECK(now.refractionCoefficient == errors.refractionCoefficient);

  // Changing one word of the text changes only what that word says, and keeps an edit not applied yet.
  auto* text = adjustment.findChild<QPlainTextEdit*>("adjustmentCommands");
  auto* azimuth = adjustment.findChild<QDoubleSpinBox*>("issue915AzimuthSigma");
  REQUIRE((text && azimuth));
  azimuth->setValue(2.5);
  const QStringList lines = text->toPlainText().split('\n');
  QStringList changed;
  for (const QString& line : lines) changed << (line.startsWith("#ERRORS") ? QString("#ERRORS 1.5 0.03 4") : line);
  REQUIRE(changed != lines);
  text->setPlainText(changed.join('\n'));
  apply->click();
  CHECK((now.sigmaAngleSec == 1.5 && now.sigmaDistConstFt == 0.03 && now.sigmaDistPpm == 4.0));
  CHECK((now.sigmaAzimuthSec == 2.5 && now.sigmaZenithSec == 7.0));
  CHECK(std::fabs(now.centeringInstrumentFt - 0.0049212598425196850) < 1e-17);
  CHECK(now.refractionCoefficient == errors.refractionCoefficient);
  CHECK(st.traverseData.refractionCoeff == job.refractionCoeff);
  CHECK(std::fabs(st.traverseData.legs[1].horizDist - 287.57874015748031) < 1e-10);
  CHECK_FALSE(apply->isEnabled());
  CHECK(st.traverseData.legs[1].rawSets.size() == 1);

  // An error of zero is less than its box holds, and is not an edit. The box follows the next change of the text.
  const auto errorsLine = [&](const char* line) {
    QStringList all = text->toPlainText().split(QChar(10));
    for (QString& one : all) if (one.startsWith("#ERRORS")) one = line;
    text->setPlainText(all.join(QChar(10)));
  };
  const auto applyZenith = [&](double seconds) {
    adjustment.findChild<QDoubleSpinBox*>("issue915ZenithSigma")->setValue(seconds);
    apply->click();
  };
  errorsLine("#ERRORS 1.5 0 4");
  applyZenith(8.0);
  CHECK(now.sigmaDistConstFt == 0.0);
  CHECK_FALSE(apply->isEnabled());
  // Typing the number that box shows is an edit: it is not the zero in use.
  auto* constant = adjustment.findChild<QDoubleSpinBox*>("issue915DistanceConstant");
  auto* typed = constant->findChild<QLineEdit*>();
  typed->selectAll();
  typed->insert("0.000001");
  CHECK(apply->isEnabled());
  apply->click();
  CHECK(now.sigmaDistConstFt == 0.000001);
  CHECK_FALSE(apply->isEnabled());
  errorsLine("#ERRORS 1.5 0.02 4");
  applyZenith(9.0);
  CHECK((now.sigmaDistConstFt == 0.02 && now.sigmaZenithSec == 9.0));

  // The box shows what is used, so typing the metres job's shown error rounded is a change, and is kept.
  REQUIRE(adjustment.LoadFile(path, reason));
  CHECK(std::fabs(constant->text().toDouble() - 0.0065616797900262467) < 1e-12);
  constant->setValue(0.006562);
  apply->click();
  CHECK(now.sigmaDistConstFt == 0.006562);
}

/// A loop 5,000 ft out and 2,500 ft back misses by 2,500 ft, times the drawing's grid factor when that is on.
void SummaryUsesTheScale(EditorWindow& window) {
  if (!geo::DictionariesLoaded()) REQUIRE(geo::LoadDictionaries(GOSURVEY_CSMAP_DICTIONARY_DIR));
  AppCommandState& st = window.State();
  st.drawing.drawingInsUnits = 2;
  st.drawing.drawingSettings.zoneCode = "HARN/TX.TX-CF";
  st.drawing.drawingSettings.transform.refGridE = 3115243.14;
  st.drawing.drawingSettings.transform.refGridN = 10077391.26;
  double factor = 1.0;
  REQUIRE(ResolveTraverseScaleFactor(st, TraverseData::ScaleFactorKind::Combined, &factor) == "");
  REQUIRE(std::fabs(factor - 1.0) * 2500.0 > 0.01);
  std::vector<std::string> log;
  AdjustmentWindow adjustment(st, log, &window);
  auto* text = adjustment.findChild<QPlainTextEdit*>("adjustmentCommands");
  auto* summary = adjustment.findChild<QLabel*>("adjustmentSummary");
  REQUIRE((text && summary));
  const auto misclosure = [&](const char* scale) {
    text->setPlainText(QString("STATION 1 0 0 0|BEARING 90|#LOOP ON|#SCALE %1 COMBINED|STN 1 2|HANG REF 1 2 0|HDIST 1 2 5000|STN 2 1|HANG 1 2 1 0|HDIST 2 1 2500")
                           .arg(scale).replace(QChar('|'), QChar(10)));
    QEventLoop wait;  // the window reads the text shortly after it stops changing
    QTimer::singleShot(2000, &wait, &QEventLoop::quit);
    wait.exec();
    const QString line = summary->text().section("Misclosure: ", 1).section(QChar(10), 0, 0);
    INFO(summary->text().toStdString());
    CHECK_FALSE(line.isEmpty());
    return line.toDouble();
  };
  CHECK(std::fabs(misclosure("ON") - 2500.0 * factor) < 0.000051);
  CHECK(misclosure("OFF") == 2500.0);
}

/// Issue #1937: LSA Editor command/buttons, raw F1/F2 table visibility and editing, and .gstrav round-trip.
void LsaEditorRawObservationsWorkflow(EditorWindow& window) {
  int lsaButtons = 0;
  for (const qtribbon::Button& btn : qtribbon::kButtons) {
    if (std::string(btn.id) == "##CgdTraverse" || std::string(btn.id) == "##SvyTraverse") {
      ++lsaButtons;
      CHECK(std::string(btn.command) == "LSAEDITOR");
      CHECK(std::string(btn.label).find("LSA") != std::string::npos);
      CHECK(std::string(btn.tooltip).find("LSAEDITOR") != std::string::npos);
    }
  }
  CHECK(lsaButtons == 2);

  AppCommandState& st = window.State();
  st.drawing.drawingInsUnits = 2;
  st.drawing.drawingSettings.footDefinition = decltype(st.drawing.drawingSettings.footDefinition)::UsSurvey;
  st.traverseData = TraverseData{};

  std::vector<std::string> log;
  AdjustmentWindow adjustment(st, log, &window);
  CHECK(adjustment.windowTitle().contains("LSA Editor"));

  QTemporaryDir folder;
  const QString fbkPath = folder.path() + "/issue1937.fbk";
  {
    QFile f(fbkPath);
    REQUIRE(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(
        "UNITS FOOT DMS\n"
        "NEZ \"P1\" 1000.0 1000.0 100.0\n"
        "NEZ \"REF\" 1100.0 1000.0 100.0\n"
        "PRISM 4.050\n"
        "STN \"P1\" 5.000\n"
        "BS \"REF\" 0.00000\n"
        "F1 VA \"REF\" 0.00000 100.000 90.00000\n"
        "F1 VA \"P2\" 90.00000 100.000 90.00000\n"
        "F1 VA \"P2\" 90.00000 100.000 90.00000\n"
        "STN \"P2\" 5.000\n"
        "BS \"P1\" 270.00000\n"
        "PRISM 4.980\n"
        "F1 VA \"P3\" 0.00000 100.000 90.00000\n"
        "PRISM 5.400\n"
        "!Disabled by user F2 VA \"P3\" 180.01000 100.500 270.00000\n"
        "F2 VA \"P3\" 180.00000 100.000 270.00000\n"
        "STN \"P3\" 5.000\n"
        "BS \"P2\" 180.00000\n"
        "PRISM 4.980\n"
        "F1 VA \"P2\" 180.00000 100.000 90.00000\n"
        "F1 VA \"P2\" 180.00120 100.000 90.00000\n"
        "F1 VA \"P1.1\" 315.00000 141.4214 90.00000\n"
        "F2 VA \"P1.1\" 135.00000 141.4214 270.00000\n");
  }
  QStringList failures;
  REQUIRE(adjustment.ImportFiles({fbkPath}, failures) == 1);
  CHECK(failures.isEmpty());

  auto* workspaceTabs = adjustment.findChild<QTabWidget*>("adjustmentWorkspace");
  auto* rawObsPage = adjustment.findChild<QWidget*>("adjustmentRawObservationsPage");
  auto* stationsTable = adjustment.findChild<QTableWidget*>("adjustmentStationsTable");
  auto* planDock = adjustment.findChild<QWidget*>("adjustmentPlanDock");
  auto* dashboard = adjustment.findChild<QWidget*>("adjustmentDashboard");
  auto* commands = adjustment.findChild<QPlainTextEdit*>("adjustmentCommands");
  auto* rawTable = adjustment.findChild<QTableWidget*>("adjustmentRawObservations");
  auto* legSummary = adjustment.findChild<QTableWidget*>("adjustmentLegReductions");
  auto* angleFormat = adjustment.findChild<QComboBox*>("adjustmentAngleFormat");
  auto* rawSourceView = adjustment.findChild<QPlainTextEdit*>("adjustmentRawSourceView");
  auto* addBtn = adjustment.findChild<QPushButton*>("adjustmentAddRawObs");
  auto* removeAction = adjustment.findChild<QAction*>("adjustmentRemoveRawObs");
  REQUIRE((workspaceTabs && rawObsPage && stationsTable && planDock && dashboard &&
           commands && rawTable && legSummary && angleFormat && rawSourceView && addBtn && removeAction));

  // Importing a raw file lands directly on the Observations tab with the live Plan dock visible.
  CHECK(workspaceTabs->currentWidget() == rawObsPage);
  CHECK(stationsTable->rowCount() >= 3);
  CHECK(dashboard->accessibleDescription().contains("Horizontal spread: 12.0″ at P3 backsight"));
  CHECK(rawTable->horizontalHeaderItem(1)->text() == "Use Z");

  // The table also has a heading row for each setup; these read the shots alone.
  const auto shotRow = [](const QTableWidget* table, int shot) {
    for (int row = 0; row < table->rowCount(); ++row)
      if (table->item(row, 0)->data(Qt::UserRole).toInt() >= 0 && shot-- == 0) return row;
    return -1;
  };
  const auto shot = [&](const QTableWidget* table, int index, int column) { return table->item(shotRow(table, index), column); };
  const auto shotCount = [&](const QTableWidget* table) {
    int count = 0;
    while (shotRow(table, count) >= 0) ++count;
    return count;
  };

  // Three shots on leg one's setup, three on leg two's, and four on leg three's.
  REQUIRE(shotCount(rawTable) == 10);
  REQUIRE(legSummary->rowCount() == 3);
  CHECK(legSummary->item(1, 1)->text().contains("1 off"));
  CHECK(rawSourceView->toPlainText().contains("!Disabled by user"));
  CHECK(commands->toPlainText().contains("NAME"));
  CHECK(commands->toPlainText().contains("BSF1"));
  CHECK(commands->toPlainText().contains("F1"));
  CHECK(commands->toPlainText().contains("F2"));
  CHECK(commands->toPlainText().contains("HT"));
  CHECK(commands->toPlainText().contains("OFF"));

  auto* commandsPage = adjustment.findChild<QWidget*>("adjustmentCommandsPage");
  auto* sections = adjustment.findChild<QComboBox*>("adjustmentCommandSections");
  auto* reading = adjustment.findChild<QLabel*>("adjustmentCommandLineValues");
  auto* jumpToError = adjustment.findChild<QPushButton*>("adjustmentCommandJumpToError");
  auto* fix = adjustment.findChild<QPushButton*>("adjustmentCommandFix");
  auto* expected = adjustment.findChild<QLabel*>("adjustmentCommandExpected");
  auto* completer = commands->findChild<QCompleter*>("adjustmentCommandCompleter");
  REQUIRE((commandsPage && sections && reading && jumpToError && fix && expected && completer));
  const QString originalText = commands->toPlainText();
  const int legSection = sections->findText("Leg P2 → P3", Qt::MatchStartsWith);
  REQUIRE(legSection >= 0);
  workspaceTabs->setCurrentWidget(commandsPage);
  sections->activated(legSection);
  CHECK(commands->textCursor().block().text().startsWith("STN"));
  CHECK(reading->text().contains("Sighted point P3"));
  REQUIRE(commands->find("BSF1", QTextDocument::FindBackward));
  CHECK(reading->text().contains("Horizontal circle"));
  CHECK(reading->text().contains("Sight P1 → REF"));
  CHECK(reading->text().contains("Rod height 4.0500 ft"));
  CHECK(commands->toPlainText() == originalText);

  commands->setPlainText(originalText + "\n\t#scal\n");
  QTextCursor caret = commands->textCursor();
  caret.movePosition(QTextCursor::End);
  caret.movePosition(QTextCursor::PreviousBlock);
  caret.movePosition(QTextCursor::EndOfBlock);
  commands->setTextCursor(caret);
  QKeyEvent suggestions(QEvent::KeyPress, Qt::Key_Space, Qt::ControlModifier, " ");
  QApplication::sendEvent(commands, &suggestions);
  REQUIRE(completer->completionCount() == 1);
  CHECK(completer->currentCompletion() == "SCALE");
  completer->activated(completer->currentIndex());
  CHECK(commands->textCursor().block().text() == "\t#SCALE ");
  CHECK(expected->text().contains("ON, OFF"));
  QApplication::sendEvent(commands, &suggestions);
  REQUIRE(completer->completionCount() == 2);
  CHECK(completer->currentCompletion() == "ON");
  completer->activated(completer->currentIndex());
  CHECK(commands->textCursor().block().text() == "\t#SCALE ON ");
  CHECK(expected->text().contains("COMBINED, GRID"));

  commands->setPlainText(originalText + "\n  #SCLAE OFF COMBINED\n");
  adjustment.ValidateNow();
  CHECK(fix->text() == "Use SCALE");
  REQUIRE(fix->isVisibleTo(commandsPage));
  fix->click();
  CHECK(commands->textCursor().block().text() == "  #SCALE OFF COMBINED");
  adjustment.ValidateNow();
  CHECK(jumpToError->isHidden());

  commands->setPlainText(originalText + "\nBADCOMMAND\n");
  adjustment.ValidateNow();
  CHECK(jumpToError->isVisibleTo(commandsPage));
  jumpToError->click();
  CHECK(commands->textCursor().block().text() == "BADCOMMAND");
  commands->setPlainText(originalText);
  adjustment.ValidateNow();
  CHECK(jumpToError->isHidden());
  workspaceTabs->setCurrentWidget(rawObsPage);

  // Row 0 is the Backsight shot on Leg 1; Row 1 is Leg 1 Set 1 F1 with HT 4.0500 and blank PC.
  CHECK(shot(rawTable, 0, 2)->text() == "BS");
  CHECK(shot(rawTable, 1, 2)->text() == "Leg");
  CHECK(shot(rawTable, 1, 3)->text().contains("P1"));
  CHECK(shot(rawTable, 1, 3)->text().contains("P2"));
  CHECK(shot(rawTable, 1, 5)->text() == "F1");
  CHECK(shot(rawTable, 1, 10)->text() == "4.0500");
  CHECK(shot(rawTable, 1, 11)->text().isEmpty());
  CHECK_FALSE(shot(rawTable, 1, 13)->text().isEmpty());  // source line number

  // Leg 2 shows both rod heights (4.9800 on F1, 5.4000 on disabled F2 and active F2).
  CHECK(shot(rawTable, 3, 10)->text() == "4.9800");
  CHECK(shot(rawTable, 4, 0)->checkState() == Qt::Unchecked);
  CHECK(shot(rawTable, 4, 10)->text() == "5.4000");
  CHECK(shot(rawTable, 5, 0)->checkState() == Qt::Checked);

  // Switch angle format to Decimal degrees and verify display updates.
  angleFormat->setCurrentIndex(1);
  CHECK(shot(rawTable, 1, 6)->text() == "90.000000");

  // Re-enable the disabled F2 shot via checkbox and verify OFF disappears and leg summary updates.
  shot(rawTable, 4, 0)->setCheckState(Qt::Checked);
  CHECK_FALSE(legSummary->item(1, 1)->text().contains("off"));
  // Toggle it back off so disabled state round-trips through .gstrav.
  shot(rawTable, 4, 0)->setCheckState(Qt::Unchecked);
  CHECK(legSummary->item(1, 1)->text().contains("1 off"));

  // Ignore Z on row 1 via the Z checkbox and verify NOZ appears in GSTC.
  CHECK(shot(rawTable, 1, 1)->checkState() == Qt::Checked);
  shot(rawTable, 1, 1)->setCheckState(Qt::Unchecked);
  CHECK(commands->toPlainText().contains("NOZ"));

  // Edit target height and prism constant on row 1 in the Observations table and verify commands & save update.
  shot(rawTable, 1, 10)->setText("5.25");
  shot(rawTable, 1, 11)->setText("-0.10");
  CHECK(commands->toPlainText().contains("HT"));
  CHECK(commands->toPlainText().contains("5.2500"));
  CHECK(commands->toPlainText().contains("PC"));
  CHECK(commands->toPlainText().contains("-0.1000"));

  // Save .gstrav and reload into a fresh LSA Editor to confirm every raw detail & verbatim source survives.
  const QString savedPath = folder.path() + "/edited_raw.gstrav";
  QString error;
  REQUIRE(adjustment.SaveFile(savedPath, error));

  AdjustmentWindow reopened(st, log, &window);
  REQUIRE(reopened.LoadFile(savedPath, error));
  auto* reopenedTable = reopened.findChild<QTableWidget*>("adjustmentRawObservations");
  auto* reopenedSrc = reopened.findChild<QPlainTextEdit*>("adjustmentRawSourceView");
  REQUIRE((reopenedTable && reopenedSrc));
  REQUIRE(shotCount(reopenedTable) == 10);
  CHECK(shot(reopenedTable, 1, 1)->checkState() == Qt::Unchecked);
  CHECK(shot(reopenedTable, 1, 10)->text() == "5.2500");
  CHECK(shot(reopenedTable, 1, 11)->text() == "-0.1000");
  CHECK(shot(reopenedTable, 2, 10)->text() == "4.0500");
  CHECK(shot(reopenedTable, 2, 11)->text().isEmpty());
  CHECK(shot(reopenedTable, 4, 0)->checkState() == Qt::Unchecked);
  CHECK(reopenedSrc->toPlainText().contains("!Disabled by user"));

  // Add F2 observation to the unmatched F1 set (row 1), then remove it again.
  rawTable->selectRow(shotRow(rawTable, 1));
  addBtn->click();
  CHECK(shotCount(rawTable) == 11);
  rawTable->clearSelection();
  rawTable->selectRow(shotRow(rawTable, 2));
  removeAction->trigger();
  CHECK(shotCount(rawTable) == 10);

  // Undo steps back through both edits to the text as it was, and Redo repeats them.
  auto* undo = adjustment.findChild<QAction*>("adjustmentUndoAction");
  auto* redo = adjustment.findChild<QAction*>("adjustmentRedoAction");
  REQUIRE((undo && redo));
  const QString afterRemove = commands->toPlainText();
  undo->trigger();
  CHECK(shotCount(rawTable) == 11);
  const QString afterAdd = commands->toPlainText();
  undo->trigger();
  CHECK(shotCount(rawTable) == 10);
  CHECK(rawSourceView->toPlainText().contains("!Disabled by user"));
  redo->trigger();
  CHECK(commands->toPlainText() == afterAdd);
  redo->trigger();
  CHECK(commands->toPlainText() == afterRemove);
  CHECK_FALSE(redo->isEnabled());
}

void BatchPlotDialogWorkflow(EditorWindow& window) {
  AppCommandState& st = window.State();
  REQUIRE(st.activeDrawingIdx > 0);
  window.Submit("LAYOUT NEW C-101 Overview");
  window.Submit("LAYOUT NEW C-102 Profiles");
  REQUIRE(st.drawing.paperLayouts.size() >= 2);
  const int layoutCount = static_cast<int>(st.drawing.paperLayouts.size());

  QTemporaryDir outDir;
  REQUIRE(outDir.isValid());
  const QString pdfPath = outDir.filePath("sheet-set.pdf");
  QString err;
  std::vector<int> indices;
  for (int i = 0; i < layoutCount; ++i) indices.push_back(i);
  REQUIRE(window.BatchPlotLayoutsToFile(indices, pdfPath, &err));
  CHECK(err.isEmpty());
  auto opened = pdfview::PdfDocument::Open(std::filesystem::path(pdfPath.toStdWString()));
  REQUIRE(opened.doc != nullptr);
  CHECK(opened.doc->PageCount() == layoutCount);

  int listRows = 0;
  bool selectNoneDisabledPlot = false;
  bool selectAllEnabledPlot = false;
  bool openAfterDefaultOn = false;
  const bool sawDialog = PressOk("batchPlotDialog", [&] { window.Submit("BATCHPLOT"); }, [&](QDialog& dlg) {
    auto* list = dlg.findChild<QListWidget*>("batchPlotList");
    auto* noneBtn = dlg.findChild<QPushButton*>("batchPlotSelectNone");
    auto* allBtn = dlg.findChild<QPushButton*>("batchPlotSelectAll");
    auto* okBtn = dlg.findChild<QPushButton*>("batchPlotOk");
    auto* openBox = dlg.findChild<QCheckBox*>("batchPlotOpenAfter");
    if (list && noneBtn && allBtn && okBtn && openBox) {
      listRows = list->count();
      openAfterDefaultOn = openBox->isChecked();
      noneBtn->click();
      selectNoneDisabledPlot = !okBtn->isEnabled();
      allBtn->click();
      selectAllEnabledPlot = okBtn->isEnabled();
    }
  });
  CHECK(sawDialog);
  CHECK(listRows == layoutCount);
  CHECK(openAfterDefaultOn);
  CHECK(selectNoneDisabledPlot);
  CHECK(selectAllEnabledPlot);
  CHECK_FALSE(st.showBatchPlotDialog);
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
  OkChangesNothing(window);
  TraverseFromAnotherUnit(window);
  SummaryUsesTheScale(window);
  LsaEditorRawObservationsWorkflow(window);
  BatchPlotDialogWorkflow(window);

  // App-wide wheel/trackpad guard: scrolling over any spinbox, closed combobox, or slider — whether
  // focused or unfocused, and without any opt-in page property — must never mutate values and must
  // forward smoothly to the enclosing QScrollArea.
  {
    InstallWheelNeedsFocus();
    QScrollArea scroll;
    scroll.resize(320, 180);
    auto* page = new QWidget;
    auto* lay = new QVBoxLayout(page);
    auto* elev = new QDoubleSpinBox(page);
    elev->setRange(-1000.0, 10000.0);
    elev->setDecimals(4);
    elev->setSuffix(" ft");
    elev->setValue(101.38);
    auto* count = new QSpinBox(page);
    count->setRange(0, 100);
    count->setValue(42);
    auto* combo = new QComboBox(page);
    combo->addItems({"A", "B", "C"});
    combo->setCurrentIndex(1);
    auto* slider = new QSlider(Qt::Horizontal, page);
    slider->setRange(0, 100);
    slider->setValue(50);
    auto* spacer = new QWidget(page);
    spacer->setMinimumHeight(600);
    lay->addWidget(elev);
    lay->addWidget(count);
    lay->addWidget(combo);
    lay->addWidget(slider);
    lay->addWidget(spacer);
    scroll.setWidget(page);
    scroll.setWidgetResizable(true);
    scroll.show();
    QApplication::processEvents();
    REQUIRE(scroll.verticalScrollBar()->maximum() > 0);

    auto sendWheel = [](QWidget* target, QPoint pixelDelta, QPoint angleDelta) {
      const QPointF local(10.0, 10.0);
      const QPointF global = target->mapToGlobal(local);
      QWheelEvent ev(local, global, pixelDelta, angleDelta, Qt::NoButton, Qt::NoModifier, Qt::ScrollUpdate, false);
      QApplication::sendEvent(target, &ev);
    };

    // Unfocused mouse wheel + trackpad scroll on every control (including spinbox's child QLineEdit).
    sendWheel(elev, QPoint(0, 0), QPoint(0, -120));
    sendWheel(elev->findChild<QLineEdit*>(), QPoint(0, -30), QPoint(0, -120));
    sendWheel(count, QPoint(0, 0), QPoint(0, 120));
    sendWheel(combo, QPoint(0, 0), QPoint(0, -120));
    sendWheel(slider, QPoint(0, 0), QPoint(0, -120));
    CHECK(elev->value() == 101.38);
    CHECK(count->value() == 42);
    CHECK(combo->currentIndex() == 1);
    CHECK(slider->value() == 50);
    CHECK(scroll.verticalScrollBar()->value() > 0);

    // Focused mouse wheel + trackpad scroll must ALSO never mutate values.
    scroll.verticalScrollBar()->setValue(0);
    elev->setFocus();
    QApplication::processEvents();
    sendWheel(elev, QPoint(0, 0), QPoint(0, -120));
    sendWheel(elev->findChild<QLineEdit*>(), QPoint(0, -40), QPoint(0, -120));
    CHECK(elev->value() == 101.38);
    CHECK(scroll.verticalScrollBar()->value() > 0);

    combo->setFocus();
    QApplication::processEvents();
    sendWheel(combo, QPoint(0, 0), QPoint(0, -120));
    CHECK(combo->currentIndex() == 1);
  }
}

TEST_CASE("Grading Tools palette uses a non-overlapping two-column layout", "[qt][grading-palette][issue2016]") {
  QStandardPaths::setTestModeEnabled(true);
  QTemporaryDir home;
  for (const char* folder : {"APPDATA", "LOCALAPPDATA"}) qputenv(folder, home.path().toLocal8Bit());

  int argc = 1;
  char name[] = "GoSurveyQtTests";
  char* argv[] = {name, nullptr};
  QApplication* app = qobject_cast<QApplication*>(QCoreApplication::instance());
  std::unique_ptr<QApplication> ownedApp;
  if (!app) {
    ownedApp = std::make_unique<QApplication>(argc, argv);
    app = ownedApp.get();
  }
  ApplyQtAppearance(*app, /*light=*/false);

  EditorWindow window;
  window.resize(1280, 720);
  AppCommandState& st = window.State();
  std::snprintf(st.defaultDrawingTemplatePathUtf8, sizeof(st.defaultDrawingTemplatePathUtf8), "%s",
                GOSURVEY_DEFAULT_TEMPLATE);
  window.Submit("NEW");
  REQUIRE(st.activeDrawingIdx > 0);
  window.show();
  QApplication::processEvents();

  for (auto* action : window.findChildren<QAction*>()) {
    if (action->property("ribbonCommand").toString() == "GRADING") {
      action->trigger();
      break;
    }
  }
  auto* palette = window.findChild<QDialog*>("gradingToolsPalette");
  REQUIRE(palette);
  for (int i = 0; i < 4; ++i) QApplication::processEvents();

  auto* scroll = palette->findChild<QScrollArea*>("gradingPaletteScroll");
  auto* status = palette->findChild<QLabel*>("gradingStatus");
  auto* inputsBox = palette->findChild<QWidget*>("gradingInputsGroup");
  auto* groupBox = palette->findChild<QWidget*>("gradingGroupToolsBox");
  auto* presetBox = palette->findChild<QWidget*>("gradingPresetsBox");
  auto* copyBox = palette->findChild<QWidget*>("gradingCopyBox");
  auto* cutField = palette->findChild<QWidget*>("gradingCutSlope");
  auto* fillField = palette->findChild<QWidget*>("gradingFillSlope");
  auto* groupName = palette->findChild<QWidget*>("gradingGroupName");
  auto* addBtn = palette->findChild<QWidget*>("gradingAdd");
  auto* applyBtn = palette->findChild<QPushButton*>("gradingApply");
  REQUIRE((scroll && status && inputsBox && groupBox && presetBox && copyBox &&
           cutField && fillField && groupName && addBtn && applyBtn && scroll->widget()));
  CHECK(applyBtn->property("primary").toBool());

  const auto rectInBody = [&](QWidget* w) {
    return QRect(w->mapTo(scroll->widget(), QPoint(0, 0)), w->size());
  };
  const auto checkLayout = [&](bool expectNoScroll) {
    for (int i = 0; i < 4; ++i) QApplication::processEvents();
    const char* const leftRows[] = {
        "gradingFeatureLine", "gradingTarget", "gradingSurface",
        "gradingTargetValue", "gradingDistanceGrade", "gradingCutSlope",
        "gradingSide", "gradingApply"};
    QRect previous;
    for (const char* fieldName : leftRows) {
      auto* field = palette->findChild<QWidget*>(fieldName);
      REQUIRE(field);
      const QRect rect = rectInBody(field);
      CHECK(rect.height() >= 18);
      if (!previous.isNull()) {
        CHECK(rect.top() > previous.bottom());
        CHECK_FALSE(rect.intersects(previous));
      }
      previous = rect;
    }
    const QRect cutRect = rectInBody(cutField);
    const QRect fillRect = rectInBody(fillField);
    CHECK(fillRect.height() >= 18);
    CHECK(fillRect.left() > cutRect.right());
    CHECK_FALSE(fillRect.intersects(cutRect));

    const QRect inputsRect = rectInBody(inputsBox);
    const QRect groupRect = rectInBody(groupBox);
    const QRect presetRect = rectInBody(presetBox);
    const QRect copyRect = rectInBody(copyBox);
    CHECK(groupRect.left() > inputsRect.right());
    CHECK(presetRect.top() > groupRect.bottom());
    CHECK(copyRect.top() > presetRect.bottom());
    CHECK(rectInBody(addBtn).top() > rectInBody(groupName).bottom());

    const QRect scrollRect(scroll->mapTo(palette, QPoint(0, 0)), scroll->size());
    const QRect statusRect(status->mapTo(palette, QPoint(0, 0)), status->size());
    CHECK(statusRect.top() > scrollRect.bottom());
    CHECK_FALSE(statusRect.intersects(scrollRect));
    if (expectNoScroll) {
      CHECK(scroll->verticalScrollBar()->maximum() == 0);
      if (QGuiApplication::platformName() != QStringLiteral("offscreen")) {
        CHECK(scroll->horizontalScrollBar()->maximum() == 0);
      }
    }
  };

  const QSize defaultSize = palette->size();
  checkLayout(true);
  palette->resize(480, 320);
  checkLayout(false);
  CHECK(palette->height() <= 320);
  palette->resize(defaultSize);
  palette->close();
}

TEST_CASE("Create Surface Profile dialog creates multi-surface profiles and wires ribbon buttons", "[qt][profile-dialog][issue2019]") {
  int wiredButtons = 0;
  for (const qtribbon::Button& btn : qtribbon::kButtons) {
    const std::string id(btn.id);
    if (id == "##CdProfile" || id == "##PsvProfileView" || id == "##AlSurfaceProfile" || id == "##AlProfileView") {
      ++wiredButtons;
      CHECK_FALSE(btn.placeholder);
      CHECK(std::string(btn.command) == "@createSurfaceProfile");
    }
  }
  CHECK(wiredButtons == 4);

  QStandardPaths::setTestModeEnabled(true);
  QTemporaryDir home;
  for (const char* folder : {"APPDATA", "LOCALAPPDATA"}) qputenv(folder, home.path().toLocal8Bit());

  int argc = 1;
  char name[] = "GoSurveyQtTests";
  char* argv[] = {name, nullptr};
  QApplication* app = qobject_cast<QApplication*>(QCoreApplication::instance());
  std::unique_ptr<QApplication> ownedApp;
  if (!app) {
    ownedApp = std::make_unique<QApplication>(argc, argv);
    app = ownedApp.get();
  }
  ApplyQtAppearance(*app, /*light=*/false);

  EditorWindow window;
  window.resize(1280, 720);
  AppCommandState& st = window.State();
  std::snprintf(st.defaultDrawingTemplatePathUtf8, sizeof(st.defaultDrawingTemplatePathUtf8), "%s",
                GOSURVEY_DEFAULT_TEMPLATE);
  window.Submit("NEW");
  REQUIRE(st.activeDrawingIdx > 0);
  window.show();
  QApplication::processEvents();

  for (const char* cmd : {
           "SURFACECREATE Existing Ground",
           "SURFACEADDPOINT Existing Ground, 0, 0, 100",
           "SURFACEADDPOINT Existing Ground, 100, 0, 104",
           "SURFACEADDPOINT Existing Ground, 100, 100, 106",
           "SURFACEADDPOINT Existing Ground, 0, 100, 102",
           "SURFACEREBUILD Existing Ground",
           "SURFACECREATE Final Grading",
           "SURFACEADDPOINT Final Grading, 0, 0, 103",
           "SURFACEADDPOINT Final Grading, 100, 0, 103",
           "SURFACEADDPOINT Final Grading, 100, 100, 103",
           "SURFACEADDPOINT Final Grading, 0, 100, 103",
           "SURFACEREBUILD Final Grading"}) {
    window.Submit(cmd);
  }
  st.drawing.pushLine(CadLineRecord{0.0, 50.0, 0.0, 100.0, 50.0, 0.0});
  st.drawing.userLineAttrs.push_back(EntityAttributes{});
  EnsureEntityIds(st);
  st.selection = {{SelectedEntity::Type::LineSeg, static_cast<int>(st.drawing.lineCount()) - 1}};
  window.Submit("CREATEALIGNMENTFROMOBJECTS Section A-A");
  REQUIRE(st.drawing.alignments.size() == 1);

  for (auto* action : window.findChildren<QAction*>()) {
    if (action->property("ribbonCommand").toString() == "@createSurfaceProfile") {
      action->trigger();
      break;
    }
  }
  auto* dialog = window.findChild<QDialog*>("createSurfaceProfileDialog");
  REQUIRE(dialog);
  for (int i = 0; i < 4; ++i) QApplication::processEvents();

  auto* scroll = dialog->findChild<QScrollArea*>("createSurfaceProfileScroll");
  auto* status = dialog->findChild<QLabel*>("profileCreateStatus");
  auto* surfaceList = dialog->findChild<QListWidget*>("profileCreateSurfaces");
  auto* placement = dialog->findChild<QComboBox*>("profileCreatePlacement");
  auto* originX = dialog->findChild<QDoubleSpinBox*>("profileCreateOriginX");
  auto* originY = dialog->findChild<QDoubleSpinBox*>("profileCreateOriginY");
  auto* okBtn = dialog->findChild<QPushButton*>("profileCreateOk");
  REQUIRE((scroll && status && surfaceList && placement && originX && originY && okBtn && scroll->widget()));
  CHECK(okBtn->property("primary").toBool());
  CHECK(surfaceList->count() == 2);

  // Verify non-overlapping layout at default size and when shrunk.
  const auto checkLayout = [&](bool expectNoScroll) {
    for (int i = 0; i < 4; ++i) QApplication::processEvents();
    auto* sourceBox = dialog->findChild<QWidget*>("profileCreateSourceBox");
    auto* viewBox = dialog->findChild<QWidget*>("profileCreateViewBox");
    REQUIRE((sourceBox && viewBox));
    const QRect srcRect(sourceBox->mapTo(scroll->widget(), QPoint(0, 0)), sourceBox->size());
    const QRect viewRect(viewBox->mapTo(scroll->widget(), QPoint(0, 0)), viewBox->size());
    CHECK(viewRect.left() > srcRect.right());
    CHECK_FALSE(viewRect.intersects(srcRect));
    const QRect scrollRect(scroll->mapTo(dialog, QPoint(0, 0)), scroll->size());
    const QRect statusRect(status->mapTo(dialog, QPoint(0, 0)), status->size());
    CHECK(statusRect.top() > scrollRect.bottom());
    CHECK_FALSE(statusRect.intersects(scrollRect));
    if (expectNoScroll) {
      CHECK(scroll->verticalScrollBar()->maximum() == 0);
      if (QGuiApplication::platformName() != QStringLiteral("offscreen")) {
        CHECK(scroll->horizontalScrollBar()->maximum() == 0);
      }
    }
  };
  const QSize defSize = dialog->size();
  checkLayout(true);
  dialog->resize(460, 320);
  checkLayout(false);
  CHECK(dialog->height() <= 320);
  dialog->resize(defSize);
  for (int i = 0; i < 4; ++i) QApplication::processEvents();

  // Check both surfaces, rename both independently, and plot EG + FG together on one shared grid in one click.
  auto* nameEdit = dialog->findChild<QLineEdit*>("profileCreateName");
  auto* vScale = dialog->findChild<QDoubleSpinBox*>("profileCreateVScale");
  REQUIRE((nameEdit && vScale));
  for (int r = 0; r < surfaceList->count(); ++r)
    surfaceList->item(r)->setCheckState(Qt::Checked);
  surfaceList->setCurrentRow(0);
  QApplication::processEvents();
  CHECK(nameEdit->isEnabled());
  nameEdit->setText("EG-Custom");
  Q_EMIT nameEdit->textEdited("EG-Custom");
  surfaceList->setCurrentRow(1);
  QApplication::processEvents();
  CHECK(nameEdit->isEnabled());
  nameEdit->setText("FG-Custom");
  Q_EMIT nameEdit->textEdited("FG-Custom");
  originX->setValue(500.0);
  originY->setValue(500.0);
  vScale->setValue(5.0);
  for (int i = 0; i < 4; ++i) QApplication::processEvents();
  if (const QString shotDir = qEnvironmentVariable("GOSURVEY_PROFILE_SHOTS_DIR"); !shotDir.isEmpty()) {
    dialog->grab().save(shotDir + "/create-surface-profile-dialog.png");
  }
  okBtn->click();
  for (int i = 0; i < 4; ++i) QApplication::processEvents();

  REQUIRE(st.drawing.surfaceProfiles.size() == 2);
  CHECK(st.drawing.surfaceProfiles[0].name == "EG-Custom");
  CHECK(st.drawing.surfaceProfiles[1].name == "FG-Custom");
  CHECK(st.drawing.surfaceProfiles[0].viewX == Catch::Approx(st.drawing.surfaceProfiles[1].viewX));
  CHECK(st.drawing.surfaceProfiles[0].viewY == Catch::Approx(st.drawing.surfaceProfiles[1].viewY));

  // Re-opening the dialog suggests a non-overlapping default origin, lists the existing frame,
  // and updates the exaggeration readout when the 5x existing frame is chosen.
  for (auto* action : window.findChildren<QAction*>()) {
    if (action->property("ribbonCommand").toString() == "@createSurfaceProfile") {
      action->trigger();
      break;
    }
  }
  auto* dialog2 = window.findChild<QDialog*>("createSurfaceProfileDialog");
  REQUIRE(dialog2);
  for (int i = 0; i < 4; ++i) QApplication::processEvents();
  auto* placement2 = dialog2->findChild<QComboBox*>("profileCreatePlacement");
  auto* originX2 = dialog2->findChild<QDoubleSpinBox*>("profileCreateOriginX");
  auto* exag2 = dialog2->findChild<QLabel*>("profileCreateExaggeration");
  REQUIRE((placement2 && originX2 && exag2));
  CHECK(originX2->value() > 500.0);
  REQUIRE(placement2->count() == 2);
  placement2->setCurrentIndex(1);
  QApplication::processEvents();
  CHECK_FALSE(originX2->isEnabled());
  CHECK(originX2->value() == Catch::Approx(500.0));
  CHECK(exag2->text() == "5x V");
  if (const QString shotDir = qEnvironmentVariable("GOSURVEY_PROFILE_SHOTS_DIR"); !shotDir.isEmpty()) {
    dialog2->grab().save(shotDir + "/create-surface-profile-existing.png");
  }
  dialog2->close();
}

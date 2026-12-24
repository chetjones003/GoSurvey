#include "AdjustmentWindow.hpp"
#include "EditorWindow.hpp"
#include "TraverseActions.hpp"
#include "QtText.hpp"
#include "ProjectFiles.hpp"
#include "QtTheme.hpp"
#include "GoSurvey/Survey/TraverseReport.hpp"
#include "GoSurvey/Qt/FullPrecisionSpinBox.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/Units.hpp>
#include <QAction>
#include <QColor>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>
#include <QLabel>
#include <QApplication>
#include <QVBoxLayout>
#include <QGroupBox>
#include <set>
#include <QSaveFile>
#include <QSplitter>
#include <QTabBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolBar>
#include <QTimer>
#include <QCloseEvent>
#include <QMenuBar>
#include <QStatusBar>
#include <QFormLayout>
#include <QDoubleSpinBox>
#include <QDebug>
#include <QDialogButtonBox>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QColor>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QTextBlock>
#include <QTextCursor>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <limits>

namespace {
/// The weights the Settings boxes hold, in the boxes' order.
constexpr double LsaWeights::* kWeightMembers[] = {
    &LsaWeights::sigmaDistConstFt, &LsaWeights::sigmaDistPpm, &LsaWeights::sigmaAngleSec,
    &LsaWeights::sigmaAzimuthSec, &LsaWeights::sigmaZenithSec, &LsaWeights::sigmaVertConstFt,
    &LsaWeights::sigmaVertPpm, &LsaWeights::sigmaLevelFt, &LsaWeights::centeringInstrumentFt,
    &LsaWeights::centeringTargetFt, &LsaWeights::centeringVerticalFt};

/// Gives \p now, read from the text, the parts of \p was the text has no words for.
void KeepWhatTheTextOmits(TraverseData& now, const TraverseData& was) {
  now.importedFiles = was.importedFiles;
  now.applyCurvRefCorr = was.applyCurvRefCorr;
  now.refractionCoeff = was.refractionCoeff;
  now.metersPerUnit = was.metersPerUnit;
  now.importedFromMetric = was.importedFromMetric;
  now.useFace1Face2 = was.useFace1Face2;
  now.gpsVectors = was.gpsVectors;
  now.gpsOriginLatDeg = was.gpsOriginLatDeg;
  now.gpsOriginLonDeg = was.gpsOriginLonDeg;
  now.hasGpsOrigin = was.hasGpsOrigin;
  // A leg keeps its raw readings while the measurements worked out from them stand as they were.
  for (TraverseLeg& leg : now.legs) {
    const auto old = std::find_if(was.legs.begin(), was.legs.end(), [&leg](const TraverseLeg& other) {
      return other.stationId == leg.stationId && other.hasHorizAngle == leg.hasHorizAngle && other.horizAngleDeg == leg.horizAngleDeg &&
             other.hasHorizDist == leg.hasHorizDist && other.horizDist == leg.horizDist && other.hasSlopeDist == leg.hasSlopeDist &&
             other.slopeDist == leg.slopeDist && other.hasVertAngle == leg.hasVertAngle && other.vertAngleDeg == leg.vertAngleDeg;
    });
    if (old == was.legs.end()) continue;
    leg.rawSets = old->rawSets;
    leg.hasBacksightCircle = old->hasBacksightCircle, leg.backsightCircleDeg = old->backsightCircleDeg;
    leg.hasFace1 = old->hasFace1, leg.face1HorizDeg = old->face1HorizDeg, leg.face1VertDeg = old->face1VertDeg;
    leg.hasFace2 = old->hasFace2, leg.face2HorizDeg = old->face2HorizDeg, leg.face2VertDeg = old->face2VertDeg;
    leg.face1HorizBuf = old->face1HorizBuf, leg.face1VertBuf = old->face1VertBuf;
    leg.face2HorizBuf = old->face2HorizBuf, leg.face2VertBuf = old->face2VertBuf;
  }
}

class ConciseDoubleSpinBox : public QDoubleSpinBox {
 public:
  using QDoubleSpinBox::QDoubleSpinBox;
 protected:
  // Every digit the value has: the box reads its own text back when Enter is pressed (issue #1908).
  QString textFromValue(double value) const override { return locale().toString(value, 'f', QLocale::FloatingPointShortest); }
};

class ConvergenceSpinBox final : public ConciseDoubleSpinBox {
 public:
  using ConciseDoubleSpinBox::ConciseDoubleSpinBox;
 protected:
  QString textFromValue(double value) const override {
    if (value > 0.0 && value < 1.e-6) return locale().toString(value, 'g', QLocale::FloatingPointShortest);
    return ConciseDoubleSpinBox::textFromValue(value);
  }
};

class AdjustmentReportHighlighter final : public QSyntaxHighlighter {
 public:
  explicit AdjustmentReportHighlighter(QTextDocument* document) : QSyntaxHighlighter(document) {}
 protected:
  void highlightBlock(const QString& text) override {
    const QString line = text.trimmed();
    if (line.isEmpty()) return;
    const bool section = line.contains("Summary of Files Used") || line == "Project Option Settings" ||
        line == "Instrument Standard Error Settings" || line == "Adjustment Results" ||
        line == "Measurement Residuals" || line == "Adjusted Coordinates";
    QTextCharFormat format;
    if (section) {
      const bool dark = !qApp->property("cadLightTheme").toBool();
      format.setForeground(QColor(QtAccentFor(dark).link));
      format.setFontWeight(QFont::DemiBold);
      format.setFontPointSize(qApp->font().pointSizeF() + 1.0);
      setFormat(0, static_cast<int>(text.size()), format);
      return;
    }
    if (line.startsWith("===") || line.startsWith("---")) {
      format.setForeground(qApp->palette().color(QPalette::Mid));
      setFormat(0, static_cast<int>(text.size()), format);
      return;
    }
    if (line.startsWith("Kind") && line.contains("StdResid")) {
      format.setForeground(qApp->palette().color(QPalette::Text));
      format.setFontWeight(QFont::DemiBold);
      setFormat(0, static_cast<int>(text.size()), format);
    }
  }
};

// Index of the first `#SCALE` / `SCALE` directive line in the command text, or -1.
int FindScaleLine(const QStringList& lines) {
  for (int i = 0; i < lines.size(); ++i) {
    QString text = lines[i].trimmed();
    if (text.startsWith('#')) text = text.mid(1).trimmed();
    if (text.section(QRegularExpression("\\s+"), 0, 0).compare("SCALE", Qt::CaseInsensitive) == 0) return i;
  }
  return -1;
}
// Where a missing `#SCALE` line goes: after the last header directive, else at the top.
int ScaleInsertLine(const QStringList& lines) {
  int after = -1;
  for (int i = 0; i < lines.size(); ++i) {
    QString text = lines[i].trimmed();
    if (text.startsWith('#')) text = text.mid(1).trimmed();
    const QString word = text.section(QRegularExpression("\\s+"), 0, 0).toUpper();
    if (word == "STATION" || word == "BEARING" || word == "ENDPOINT" || word == "LOOP" || word == "ERRORS") after = i;
  }
  return after + 1;
}
constexpr double kTypicalRefractionLimit = 2.0;  // 0.7.4 warns outside -2..+2.

int DirectiveEditDistance(const QString& left, const QString& right) {
  const QString a = left.toUpper();
  const QString b = right.toUpper();
  std::vector<int> previous(b.size() + 1), current(b.size() + 1);
  for (int j = 0; j <= b.size(); ++j) previous[j] = j;
  for (int i = 1; i <= a.size(); ++i) {
    current[0] = i;
    for (int j = 1; j <= b.size(); ++j)
      current[j] = std::min({current[j - 1] + 1, previous[j] + 1,
                             previous[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1)});
    std::swap(previous, current);
  }
  return previous[b.size()];
}

// The traverse is in the drawing's unit; 0 when the drawing's unit has no fixed length here.
double MetersPerTraverseUnit(const AppCommandState& state) {
  return GoSurvey::Core::MetersPerInsUnit(state.drawing.drawingInsUnits,
      state.drawing.drawingSettings.footDefinition == DrawingSettings::FootDefinition::UsSurvey);
}

QString AddDirectiveSuggestion(const QString& error) {
  static const QStringList commands = {"IMPORT", "STATION", "BEARING", "ENDPOINT", "LOOP", "SCALE", "ERRORS",
      "STN", "HANG", "HDIST", "SDIST", "VANG", "DESC", "HEIGHTS", "PRISM", "POLE", "TSERR", "CTRL",
      "ANGLE", "DIST", "AZIMUTH", "EDIF", "LEVEL", "ZENITH", "DIR"};
  static const QRegularExpression unknown(R"(unknown directive\s+[\"']([^\"']+)[\"'])",
                                           QRegularExpression::CaseInsensitiveOption);
  const auto match = unknown.match(error);
  if (!match.hasMatch()) return error;
  const QString typed = match.captured(1).toUpper();
  QString best;
  int bestDistance = std::numeric_limits<int>::max();
  for (const auto& command : commands) {
    const int distance = DirectiveEditDistance(typed, command);
    if (distance < bestDistance) { bestDistance = distance; best = command; }
  }
  const int limit = typed.size() >= 6 ? 2 : 1;
  return bestDistance <= limit ? error + "\nDid you mean " + best + "?" : error;
}

QString AdjustmentChromeStyle(bool dark) {
  QString style = dark ? QString::fromLatin1(R"(
    QMainWindow { background: @n3@; color: @n19@; }
    QMenuBar { background: @n3@; color: @n18@; border-bottom: 1px solid @n5@; padding: 2px 6px; }
    QMenuBar::item { background: transparent; padding: 3px 10px; border-radius: 4px; }
    QMenuBar::item:selected, QMenuBar::item:pressed { background: @n4@; color: @n20@; }
    QWidget#adjustmentOptions { background: @n3@; border-bottom: 1px solid @n5@; }
    QLabel#adjustmentUnits { background: @n4@; color: @n18@; border: 1px solid @n6@; border-radius: 5px; padding: 2px 9px; font-size: 11px; font-weight: 600; }
    QLabel#adjustmentScaleReadout { color: @n15@; font-size: 11px; font-weight: 500; }
    QSplitter::handle { background: transparent; width: 6px; }
    QSplitter::handle:hover { background: rgba(224, 152, 62, 55); border-radius: 2px; }
    QTabWidget#adjustmentContextTabs, QTabWidget#adjustmentWorkspace, QTabWidget#adjustmentResults { background: transparent; border: 0; }
    QTabWidget#adjustmentContextTabs::pane, QTabWidget#adjustmentWorkspace::pane {
      background: @n3@; border: 1px solid @n5@; border-radius: 6px; margin-top: 4px; padding: 4px;
    }
    QTabWidget#adjustmentResults::pane {
      background: transparent; border: 0; margin-top: 6px; padding: 0;
    }
    QTabWidget#adjustmentContextTabs QTabBar, QTabWidget#adjustmentWorkspace QTabBar, QTabWidget#adjustmentResults QTabBar {
      background: transparent;
    }
    QScrollArea#adjustmentSettingsPane { background: transparent; border: 0; }
    QScrollArea#adjustmentSettingsPane > QWidget > QWidget { background: transparent; }
    QLabel#adjustmentFiles, QLabel#adjustmentSummary { color: @n17@; font-size: 11px; background: transparent; }
    QLabel#adjustmentReportHeading { color: @n19@; font-size: 11.5px; font-weight: 600; background: transparent; }
    QLabel#adjustmentResidualNote {
      background: @n3@; color: @n14@; border: 1px solid @n5@; border-left: 2.5px solid @strong@;
      border-radius: 5px; padding: 5px 9px; font-size: 11px; margin-bottom: 4px;
    }
    QListWidget#issue913ImportedFiles {
      background: @n2@; color: @n17@; border: 1px solid @n5@; border-radius: 5px; padding: 3px; outline: 0;
    }
    QListWidget#issue913ImportedFiles::item { padding: 4px 7px; border-radius: 4px; }
    QListWidget#issue913ImportedFiles::item:selected { background: @selection@; color: #fff8f0; }
    QPlainTextEdit#adjustmentOutput {
      background: @n2@; color: @n18@; border: 1px solid @n5@; border-radius: 6px; padding: 0;
      selection-background-color: @fill@; selection-color: @n20@;
    }
    QTableWidget#adjustmentCoordinates, QTableWidget#adjustmentResiduals {
      background: @n2@; alternate-background-color: @n3@; color: @n18@;
      border: 1px solid @n5@; border-radius: 6px; gridline-color: transparent; outline: 0;
      selection-background-color: @selection@; selection-color: #fff8f0;
    }
    QTableWidget#adjustmentCoordinates::item, QTableWidget#adjustmentResiduals::item {
      padding: 3px 8px; border-bottom: 1px solid @n4@;
    }
    QHeaderView::section {
      background: @n4@; color: @n17@; padding: 5px 10px; border: 0;
      border-right: 1px solid @n5@; border-bottom: 1px solid @n6@; font-size: 11px; font-weight: 600;
    }
    QCheckBox { color: @n18@; spacing: 6px; }
    QCheckBox::indicator { width: 14px; height: 14px; border: 1px solid @n8@; border-radius: 3px; background: @n2@; }
    QCheckBox::indicator:checked { background: @fill@; border-color: @strong@; image: url(@checkmark@); }
    QPushButton {
      background: @n4@; color: @n18@; border: 1px solid @n6@; border-radius: 5px;
      padding: 4px 11px; font-size: 11px; font-weight: 500;
    }
    QPushButton:hover { background: @n5@; border-color: @n7@; color: @n19@; }
    QPushButton:disabled { color: @n11@; background: @n3@; border-color: @n5@; }
    QPushButton#issue915ApplySettings {
      background: @selection@; color: @onTint@; border: 1px solid @strong@; font-weight: 600; padding: 4px 12px;
    }
    QPushButton#issue915ApplySettings:hover { background: @selectionHover@; color: @n20@; }
    QPushButton#issue915ApplySettings:disabled { background: @n4@; color: @n11@; border-color: @n5@; }
    QStatusBar { background: @n3@; border-top: 1px solid @n5@; min-height: 24px; padding: 0 8px; }
    QStatusBar::item { border: 0; }
    QStatusBar QLabel { color: @n14@; font-size: 11px; }
    QScrollBar:vertical { background: transparent; width: 7px; margin: 4px 2px 4px 0; }
    QScrollBar::handle:vertical { background: @scroll@; min-height: 28px; border-radius: 3px; margin: 0; }
    QScrollBar::handle:vertical:hover { background: @scrollHover@; }
    QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical, QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; height: 0; }
    QScrollBar:horizontal { background: transparent; height: 7px; margin: 0 4px 2px 4px; }
    QScrollBar::handle:horizontal { background: @scroll@; min-width: 28px; border-radius: 3px; margin: 0; }
    QScrollBar::handle:horizontal:hover { background: @scrollHover@; }
    QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal, QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: transparent; width: 0; }
  )") : QString::fromLatin1(R"(
    QMainWindow { background: @n2@; color: @n19@; }
    QMenuBar { background: @n3@; color: @n18@; border-bottom: 1px solid @n4@; padding: 2px 6px; }
    QMenuBar::item { background: transparent; padding: 3px 10px; border-radius: 4px; }
    QMenuBar::item:selected, QMenuBar::item:pressed { background: @n3@; color: @n20@; }
    QWidget#adjustmentOptions { background: @n2@; border-bottom: 1px solid @n4@; }
    QLabel#adjustmentUnits { background: @n2@; color: @n18@; border: 1px solid @n5@; border-radius: 5px; padding: 2px 9px; font-size: 11px; font-weight: 600; }
    QLabel#adjustmentScaleReadout { color: @n14@; font-size: 11px; font-weight: 500; }
    QSplitter::handle { background: transparent; width: 6px; }
    QSplitter::handle:hover { background: rgba(180, 102, 14, 48); border-radius: 2px; }
    QTabWidget#adjustmentContextTabs, QTabWidget#adjustmentWorkspace, QTabWidget#adjustmentResults { background: transparent; border: 0; }
    QTabWidget#adjustmentContextTabs::pane, QTabWidget#adjustmentWorkspace::pane {
      background: @n1@; border: 1px solid @n4@; border-radius: 6px; margin-top: 4px; padding: 4px;
    }
    QTabWidget#adjustmentResults::pane {
      background: transparent; border: 0; margin-top: 6px; padding: 0;
    }
    QTabWidget#adjustmentContextTabs QTabBar, QTabWidget#adjustmentWorkspace QTabBar, QTabWidget#adjustmentResults QTabBar {
      background: transparent;
    }
    QScrollArea#adjustmentSettingsPane { background: transparent; border: 0; }
    QScrollArea#adjustmentSettingsPane > QWidget > QWidget { background: transparent; }
    QLabel#adjustmentFiles, QLabel#adjustmentSummary { color: @n16@; font-size: 11px; background: transparent; }
    QLabel#adjustmentReportHeading { color: @n19@; font-size: 11.5px; font-weight: 600; background: transparent; }
    QLabel#adjustmentResidualNote {
      background: @n2@; color: @n14@; border: 1px solid @n4@; border-left: 2.5px solid @strong@;
      border-radius: 5px; padding: 5px 9px; font-size: 11px; margin-bottom: 4px;
    }
    QListWidget#issue913ImportedFiles {
      background: @n1@; color: @n18@; border: 1px solid @n4@; border-radius: 5px; padding: 3px; outline: 0;
    }
    QListWidget#issue913ImportedFiles::item { padding: 4px 7px; border-radius: 4px; }
    QListWidget#issue913ImportedFiles::item:selected { background: @selection@; color: @n19@; }
    QPlainTextEdit#adjustmentOutput {
      background: @n1@; color: @n19@; border: 1px solid @n4@; border-radius: 6px; padding: 0;
      selection-background-color: @fill@; selection-color: @n1@;
    }
    QTableWidget#adjustmentCoordinates, QTableWidget#adjustmentResiduals {
      background: @n1@; alternate-background-color: @n2@; color: @n19@;
      border: 1px solid @n4@; border-radius: 6px; gridline-color: transparent; outline: 0;
      selection-background-color: @selection@; selection-color: @n19@;
    }
    QTableWidget#adjustmentCoordinates::item, QTableWidget#adjustmentResiduals::item {
      padding: 3px 8px; border-bottom: 1px solid @n2@;
    }
    QHeaderView::section {
      background: @n2@; color: @n16@; padding: 5px 10px; border: 0;
      border-right: 1px solid @n3@; border-bottom: 1px solid @n4@; font-size: 11px; font-weight: 600;
    }
    QCheckBox { color: @n18@; spacing: 6px; }
    QCheckBox::indicator { width: 14px; height: 14px; border: 1px solid @n8@; border-radius: 3px; background: @n1@; }
    QCheckBox::indicator:checked { background: @fill@; border-color: @strong@; image: url(@checkmark@); }
    QPushButton {
      background: @n1@; color: @n18@; border: 1px solid @n5@; border-radius: 5px;
      padding: 4px 11px; font-size: 11px; font-weight: 500;
    }
    QPushButton:hover { background: @n2@; border-color: @n8@; color: @n20@; }
    QPushButton:disabled { color: @n8@; background: @n2@; border-color: @n3@; }
    QPushButton#issue915ApplySettings {
      background: @selection@; color: @onTint@; border: 1px solid @strong@; font-weight: 600; padding: 4px 12px;
    }
    QPushButton#issue915ApplySettings:hover { background: @selectionHover@; color: #5d3002; }
    QPushButton#issue915ApplySettings:disabled { background: @n2@; color: @n8@; border-color: @n3@; }
    QStatusBar { background: @n2@; border-top: 1px solid @n4@; min-height: 24px; padding: 0 8px; }
    QStatusBar::item { border: 0; }
    QStatusBar QLabel { color: @n15@; font-size: 11px; }
    QScrollBar:vertical { background: transparent; width: 7px; margin: 4px 2px 4px 0; }
    QScrollBar::handle:vertical { background: @scroll@; min-height: 28px; border-radius: 3px; margin: 0; }
    QScrollBar::handle:vertical:hover { background: @scrollHover@; }
    QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical, QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; height: 0; }
    QScrollBar:horizontal { background: transparent; height: 7px; margin: 0 4px 2px 4px; }
    QScrollBar::handle:horizontal { background: @scroll@; min-width: 28px; border-radius: 3px; margin: 0; }
    QScrollBar::handle:horizontal:hover { background: @scrollHover@; }
    QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal, QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: transparent; width: 0; }
  )");
  style.replace("@checkmark@", QCoreApplication::applicationDirPath() + "/resources/icons/checkmark_white.svg");
  return QtApplyTheme(style + QtInputSubcontrolStyle(dark), dark);
}

QString AdjustmentToolbarStyle(bool dark) {
  return QtApplyTheme(dark ? QString::fromLatin1(R"(
    QToolBar#adjustmentToolbar {
      background: @n3@; border: 0; border-bottom: 1px solid @n5@; padding: 5px 8px; spacing: 4px;
    }
    QToolBar#adjustmentToolbar::separator { width: 1px; background: @n5@; margin: 3px 6px; }
    QToolButton {
      background: transparent; color: @n18@; border: 1px solid transparent; border-radius: 5px;
      padding: 4px 10px; font-size: 11.5px; font-weight: 500;
    }
    QToolButton:hover:!disabled { background: @n5@; border-color: @n6@; color: @n20@; }
    QToolButton:pressed { background: @selection@; border-color: @strong@; color: #fff7ec; }
    QToolButton:disabled { background: transparent; color: @n11@; border-color: transparent; }
    QToolButton#adjustmentRunButton {
      background: @selection@; color: @onTint@; border: 1px solid @strong@; font-weight: 600; padding: 4px 12px;
    }
    QToolButton#adjustmentRunButton:hover:!disabled { background: @selectionHover@; color: @n20@; }
    QToolButton#adjustmentRunButton:pressed { background: @fill@; color: @n20@; }
    QToolButton#adjustmentRunButton:disabled { background: @n4@; color: @n11@; border-color: @n5@; }
  )") : QString::fromLatin1(R"(
    QToolBar#adjustmentToolbar {
      background: @n1@; border: 0; border-bottom: 1px solid @n4@; padding: 5px 8px; spacing: 4px;
    }
    QToolBar#adjustmentToolbar::separator { width: 1px; background: @n3@; margin: 3px 6px; }
    QToolButton {
      background: transparent; color: @n18@; border: 1px solid transparent; border-radius: 5px;
      padding: 4px 10px; font-size: 11.5px; font-weight: 500;
    }
    QToolButton:hover:!disabled { background: @n2@; border-color: @n5@; color: @n20@; }
    QToolButton:pressed { background: @selection@; border-color: @strong@; color: @n19@; }
    QToolButton:disabled { background: transparent; color: @n8@; border-color: transparent; }
    QToolButton#adjustmentRunButton {
      background: @selection@; color: @onTint@; border: 1px solid @strong@; font-weight: 600; padding: 4px 12px;
    }
    QToolButton#adjustmentRunButton:hover:!disabled { background: @selectionHover@; color: #5d3002; }
    QToolButton#adjustmentRunButton:pressed { background: @fill@; color: @n1@; }
    QToolButton#adjustmentRunButton:disabled { background: @n2@; color: @n8@; border-color: @n3@; }
  )"), dark);
}

void SetAdjustmentMessage(QPlainTextEdit* output, const QString& message) {
  output->setLineWrapMode(QPlainTextEdit::NoWrap);
  output->setPlainText(message);
}
}

AdjustmentWindow::AdjustmentWindow(AppCommandState& state, std::vector<std::string>& log, QWidget* parent)
    : QMainWindow(parent, Qt::Window), m_State(state), m_Log(log),
      m_Data(state.traverseData), m_Weights(state.traverseLsaWeights) {
  m_State.measureAnnotationText = MeasureQtText;
  setAttribute(Qt::WA_DeleteOnClose);
  setWindowTitle("GoSurvey | Least-squares adjustment[*]");
  resize(1040, 640);
  auto* toolbar = addToolBar("Adjustment");
  toolbar->setObjectName("adjustmentToolbar");
  toolbar->setMovable(false);
  toolbar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  toolbar->setIconSize(QSize(16, 16));
  const bool darkToolbar = !qApp->property("cadLightTheme").toBool();
  toolbar->setStyleSheet(AdjustmentToolbarStyle(darkToolbar));
  auto* importAction = toolbar->addAction(CadCommandIcon("file-open.svg"), "Import observations...", this, [this] { Import(); });
  importAction->setObjectName("adjustmentImportAction");
  importAction->setProperty("cadIcon", "file-open.svg");
  importAction->setToolTip("Import observation files");
  auto* saveAction = toolbar->addAction(CadCommandIcon("file-save.svg"), "Save", this, [this] { Save(); });
  saveAction->setObjectName("adjustmentSaveAction");
  saveAction->setProperty("cadIcon", "file-save.svg");
  saveAction->setToolTip("Save the traverse command file");
  auto* editSettingsAction = toolbar->addAction("Edit settings", this, [this] { ShowSettings(); });
  editSettingsAction->setObjectName("adjustmentEditSettingsAction");
  editSettingsAction->setToolTip("Edit adjustment and instrument settings");
  toolbar->addSeparator();
  m_RunAction = toolbar->addAction(CadCommandIcon("adjust.svg"), "Run adjustment", this, [this] { Calculate(); });
  m_RunAction->setObjectName("adjustmentRunAction");
  m_RunAction->setProperty("cadIcon", "adjust.svg");
  m_RunAction->setShortcut(QKeySequence(Qt::Key_F5));
  m_RunAction->setToolTip("Run the least-squares adjustment (F5)");
  if (auto* runBtn = toolbar->widgetForAction(m_RunAction)) {
    runBtn->setObjectName("adjustmentRunButton");
    runBtn->setCursor(Qt::PointingHandCursor);
  }
  m_StopAction = toolbar->addAction("Stop", this, [this] {
    if (m_CancelRequested) m_CancelRequested->store(true, std::memory_order_release);
    m_StopAction->setEnabled(false);
    SetAdjustmentMessage(m_Output, "Stopping adjustment...");
    statusBar()->showMessage("Stopping adjustment...");
  });
  m_StopAction->setObjectName("stopAdjustmentAction");
  m_StopAction->setToolTip("Stop the running adjustment");
  m_AcceptAction = toolbar->addAction("Accept result", this, [this] {
    QString error; if (!AcceptResult(error)) QMessageBox::warning(this, "Accept result", error);
  });
  m_AcceptAction->setToolTip("Accept the solved adjustment results");
  m_CommitAction = toolbar->addAction("Commit to drawing", this, [this] { CommitToDrawing(); });
  m_CommitAction->setToolTip("Place the accepted adjusted stations in the drawing");
  auto* file = menuBar()->addMenu("&File");
  file->addAction("Open / Import...", QKeySequence::Open, this, [this] { Import(); });
  file->addAction("Save", QKeySequence::Save, this, [this] { Save(); });
  file->addAction("Save As...", QKeySequence::SaveAs, this, [this] { Save(true); });
  file->addAction("Export report...", this, [this] { ExportReport(); });
  auto* splitter = new QSplitter(this);
  // Keep the Session/Settings context beside a full-width Commands/Results workspace.
  auto* contextTabs = new QTabWidget(splitter);
  contextTabs->setObjectName("adjustmentContextTabs");
  contextTabs->setDocumentMode(true);
  contextTabs->tabBar()->setDrawBase(false);
  contextTabs->tabBar()->setCursor(Qt::PointingHandCursor);
  m_ContextTabs = contextTabs;
  contextTabs->setMinimumWidth(350);
  auto* left = new QWidget(contextTabs);
  left->setObjectName("adjustmentLeftPanel");
  auto* leftLayout = new QVBoxLayout(left);
  leftLayout->setContentsMargins(6, 6, 6, 6);
  leftLayout->setSpacing(8);
  auto* files = new QGroupBox("Files", left);
  auto* filesLayout = new QVBoxLayout(files);
  m_Files = new QLabel(files);
  m_Files->setObjectName("adjustmentFiles");
  m_Files->setWordWrap(true);
  m_Files->setTextInteractionFlags(Qt::TextSelectableByMouse);
  filesLayout->addWidget(m_Files);
  auto* importFilesButton = new QPushButton("Import raw files…", files);
  importFilesButton->setObjectName("issue913ImportRawFiles");
  connect(importFilesButton, &QPushButton::clicked, this, [this] {
    if (IsBusy()) return;
    const QStringList paths = QFileDialog::getOpenFileNames(this, "Import raw traverse files", {},
        "Raw traverse files (*.fbk *.dat *.rw5 *.jxl *.xml);;All files (*)");
    if (paths.isEmpty()) return;
    QStringList failures;
    const int imported = ImportFiles(paths, failures);
    if (imported == 0 && !failures.isEmpty())
      QMessageBox::warning(this, "Import raw files", failures.join("\n"));
    else if (!failures.isEmpty())
      statusBar()->showMessage(QString("Imported %1 file(s); %2 failed. See Files for details.").arg(imported).arg(failures.size()));
  });
  filesLayout->addWidget(importFilesButton);
  m_ImportedFiles = new QListWidget(files);
  m_ImportedFiles->setObjectName("issue913ImportedFiles");
  m_ImportedFiles->setWordWrap(true);
  m_ImportedFiles->setMaximumHeight(m_ImportedFiles->fontMetrics().height() * 5 + 16);
  filesLayout->addWidget(m_ImportedFiles, 1);
  RefreshImportedFiles();
  auto* summary = new QGroupBox("Summary", left);
  auto* summaryLayout = new QVBoxLayout(summary);
  m_Summary = new QLabel(summary);
  m_Summary->setObjectName("adjustmentSummary");
  m_Summary->setWordWrap(true);
  m_Summary->setAlignment(Qt::AlignLeft | Qt::AlignTop);
  summaryLayout->addWidget(m_Summary);
  leftLayout->addWidget(files);
  leftLayout->addWidget(summary, 1);
  auto* workspaceTabs = new QTabWidget(splitter);
  workspaceTabs->setObjectName("adjustmentWorkspace");
  workspaceTabs->setDocumentMode(true);
  workspaceTabs->tabBar()->setDrawBase(false);
  workspaceTabs->tabBar()->setCursor(Qt::PointingHandCursor);
  m_WorkspaceTabs = workspaceTabs;
  m_Editor = new AdjustmentCodeEdit(workspaceTabs);
  m_Editor->setObjectName("adjustmentCommands");
  m_Editor->setPlainText(QString::fromUtf8(SerializeTraverseCommandText(state.traverseData, state.traverseLsaWeights).c_str()));
  m_SourceText = m_SavedText = m_Editor->toPlainText();
  workspaceTabs->addTab(m_Editor, "Commands");
  auto* results = new QTabWidget(workspaceTabs);
  results->setObjectName("adjustmentResults");
  results->setDocumentMode(true);
  results->tabBar()->setDrawBase(false);
  results->tabBar()->setCursor(Qt::PointingHandCursor);
  workspaceTabs->addTab(results, "Results");
  auto* reportPage = new QWidget(results);
  auto* reportLayout = new QVBoxLayout(reportPage);
  reportLayout->setContentsMargins(4, 2, 4, 4);
  reportLayout->setSpacing(6);
  auto* reportActions = new QHBoxLayout();
  reportActions->setSpacing(6);
  reportActions->setContentsMargins(2, 2, 2, 2);
  auto* reportHeading = new QLabel("Adjustment report", reportPage);
  reportHeading->setObjectName("adjustmentReportHeading");
  reportActions->addWidget(reportHeading);
  reportActions->addStretch(1);
  auto* exportTxt = new QPushButton("Export TXT…", reportPage);
  exportTxt->setObjectName("issue915ExportTxt");
  auto* exportRtf = new QPushButton("Export RTF…", reportPage);
  exportRtf->setObjectName("issue915ExportRtf");
  auto* exportPdf = new QPushButton("Export PDF…", reportPage);
  exportPdf->setObjectName("issue915ExportPdf");
  reportActions->addWidget(exportTxt);
  reportActions->addWidget(exportRtf);
  reportActions->addWidget(exportPdf);
  reportLayout->addLayout(reportActions);
  m_Output = new QPlainTextEdit(reportPage);
  m_Output->setObjectName("adjustmentOutput");
  m_Output->setReadOnly(true);
  m_Output->setLineWrapMode(QPlainTextEdit::WidgetWidth);
  m_Output->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  {
    QFont reportFont(QStringLiteral("Cascadia Mono"));
    reportFont.setStyleHint(QFont::Monospace);
    reportFont.setPointSizeF(9.0);
    if (!reportFont.exactMatch()) reportFont.setFamily(QStringLiteral("Consolas"));
    m_Output->setFont(reportFont);
  }
  m_Output->document()->setDocumentMargin(10);
  m_ReportHighlighter = new AdjustmentReportHighlighter(m_Output->document());
  m_Output->setMinimumWidth(560);
  SetAdjustmentMessage(m_Output, "Import observations or enter GoSurvey traverse commands, then run adjustment.");
  m_ResultPlan = new AdjustmentPlanView(results);
  m_ResultPlan->setObjectName("adjustmentResultPlan");
  m_ResultPlan->SetUnitLabel(QString::fromUtf8(CadDrawingInsUnitsAbbrev(state.drawing.drawingInsUnits)));
  reportLayout->addWidget(m_Output, 1);
  results->addTab(reportPage, "Report");
  results->addTab(m_ResultPlan, "Plan plot");
  connect(exportTxt, &QPushButton::clicked, this, [this] { ExportReportAs("txt"); });
  connect(exportRtf, &QPushButton::clicked, this, [this] { ExportReportAs("rtf"); });
  connect(exportPdf, &QPushButton::clicked, this, [this] { ExportReportAs("pdf"); });
  m_Coordinates = new QTableWidget(results);
  m_Coordinates->setObjectName("adjustmentCoordinates");
  m_Coordinates->setColumnCount(4);
  m_Coordinates->setHorizontalHeaderLabels({"Station", "Easting", "Northing", "Elevation"});
  m_Residuals = new QTableWidget(results);
  m_Residuals->setObjectName("adjustmentResiduals");
  m_Residuals->setColumnCount(6);
  m_Residuals->setHorizontalHeaderLabels({"Measurement", "From", "To", "Residual", "Std. residual", "Flag"});
  for (auto* table : {m_Coordinates, m_Residuals}) {
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setAlternatingRowColors(true);
    table->setShowGrid(false);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setDefaultSectionSize(26);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table->horizontalHeader()->setStretchLastSection(true);
  }
  results->addTab(m_Coordinates, "Adjusted coordinates");
  auto* residualsPage = new QWidget(results);
  auto* residualsLayout = new QVBoxLayout(residualsPage);
  residualsLayout->setContentsMargins(4, 2, 4, 4);
  residualsLayout->setSpacing(6);
  m_ResidualNote = new QLabel(residualsPage);
  m_ResidualNote->setObjectName("adjustmentResidualNote");
  m_ResidualNote->setWordWrap(true);
  residualsLayout->addWidget(m_ResidualNote);
  residualsLayout->addWidget(m_Residuals, 1);
  results->addTab(residualsPage, "Residuals");
  contextTabs->addTab(left, "Session");
  auto* settingsScroll = new QScrollArea(contextTabs);
  settingsScroll->setObjectName("adjustmentSettingsPane");
  settingsScroll->setWidgetResizable(true);
  settingsScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  auto* settingsPage = new QWidget(settingsScroll);
  settingsPage->setStyleSheet("QComboBox, QAbstractSpinBox { padding-top:1px; padding-bottom:1px; min-height:18px; }");
  auto* settingsLayout = new QVBoxLayout(settingsPage);
  settingsLayout->setContentsMargins(6, 4, 6, 8);
  settingsLayout->setSpacing(8);
  m_SettingsStatus = new QLabel(settingsPage);
  m_SettingsStatus->setObjectName("issue915SettingsStatus");
  m_SettingsStatus->setWordWrap(false);
  m_SettingsStatus->setMinimumWidth(0);
  m_SettingsStatus->setMaximumWidth(260);
  m_SettingsStatus->hide();
  auto* projectOptions = new QGroupBox("Project options", settingsPage);
  auto* projectForm = new QFormLayout(projectOptions);
  constexpr int settingsLabelWidth = 190;
  projectForm->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  projectForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  projectForm->setVerticalSpacing(2);
  m_SettingsAdjustmentType = new QComboBox(projectOptions);
  m_SettingsAdjustmentType->setObjectName("issue915AdjustmentType");
  m_SettingsAdjustmentType->addItems({"2D", "3D"});
  auto* adjustmentTypeLabel = new QLabel("Adjustment type", projectOptions);
  adjustmentTypeLabel->setMinimumWidth(settingsLabelWidth);
  projectForm->addRow(adjustmentTypeLabel, m_SettingsAdjustmentType);
  m_SettingsMaxIterations = new QSpinBox(projectOptions);
  m_SettingsMaxIterations->setObjectName("issue915MaxIterations");
  m_SettingsMaxIterations->setFixedHeight(22);
  m_SettingsMaxIterations->setRange(1, std::numeric_limits<int>::max());
  auto* maxIterationsLabel = new QLabel("Maximum iterations", projectOptions);
  maxIterationsLabel->setMinimumWidth(settingsLabelWidth);
  projectForm->addRow(maxIterationsLabel, m_SettingsMaxIterations);
  auto* convergence = new ConvergenceSpinBox(projectOptions);
  convergence->setObjectName("issue915ConvergenceLimit");
  convergence->setDecimals(12); convergence->setRange(1.e-12, 1.0);
  convergence->setMinimumHeight(24);
  convergence->setFixedHeight(22);
  auto* convergenceLabel = new QLabel("Convergence limit", projectOptions);
  convergenceLabel->setMinimumWidth(settingsLabelWidth);
  projectForm->addRow(convergenceLabel, convergence);
  auto* refraction = new ConciseDoubleSpinBox(projectOptions);
  refraction->setObjectName("issue915RefractionCoefficient");
  refraction->setDecimals(12); refraction->setRange(0.0, 1.0);
  refraction->setFixedHeight(22);
  refraction->setToolTip("Least-squares observation weighting. This is separate from the traverse curvature correction k above.");
  auto* refractionLabel = new QLabel("LSA refraction coefficient", projectOptions);
  refractionLabel->setMinimumWidth(settingsLabelWidth);
  projectForm->addRow(refractionLabel, refraction);
  settingsLayout->addWidget(projectOptions);
  auto* instrumentOptions = new QGroupBox("Instrument standard errors", settingsPage);
  auto* instrumentForm = new QFormLayout(instrumentOptions);
  instrumentForm->setContentsMargins(6, 7, 6, 7);
  instrumentForm->setVerticalSpacing(2);
  instrumentForm->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  instrumentForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  struct SettingsField { const char* name; const char* label; double LsaWeights::* member; double minimum; double maximum; bool linear; };
  const SettingsField settingsFields[] = {
      {"issue915DistanceConstant", "Distance constant", &LsaWeights::sigmaDistConstFt, 0.000001, 1000, true},
      {"issue915DistancePpm", "Distance ppm", &LsaWeights::sigmaDistPpm, 0, 100000, false},
      {"issue915AngleSigma", "Angle (arc-sec)", &LsaWeights::sigmaAngleSec, 0.000001, 3600, false},
      {"issue915AzimuthSigma", "Azimuth / bearing (arc-sec)", &LsaWeights::sigmaAzimuthSec, 0.000001, 3600, false},
      {"issue915ZenithSigma", "Zenith (arc-sec)", &LsaWeights::sigmaZenithSec, 0.000001, 3600, false},
      {"issue915ElevationConstant", "Elevation constant", &LsaWeights::sigmaVertConstFt, 0.000001, 1000, true},
      {"issue915ElevationPpm", "Elevation ppm", &LsaWeights::sigmaVertPpm, 0, 100000, false},
      {"issue915LevelSigma", "Differential level run", &LsaWeights::sigmaLevelFt, 0.000001, 1000, true},
      {"issue915InstrumentCentering", "Instrument centering", &LsaWeights::centeringInstrumentFt, 0, 1000, true},
      {"issue915TargetCentering", "Target centering", &LsaWeights::centeringTargetFt, 0, 1000, true},
      {"issue915VerticalCentering", "Vertical centering", &LsaWeights::centeringVerticalFt, 0, 1000, true},
  };
  for (const auto& field : settingsFields) {
    auto* editor = new ConciseDoubleSpinBox(instrumentOptions);
    editor->setObjectName(field.name);
    editor->setDecimals(12);
    editor->setRange(field.minimum, field.maximum);
    editor->setFixedHeight(22);
    QString label = QString::fromUtf8(field.label);
    if (field.linear) label += " (" + UnitSuffix() + ")";
    auto* fieldLabel = new QLabel(label, instrumentOptions);
    fieldLabel->setMinimumWidth(settingsLabelWidth);
    instrumentForm->addRow(fieldLabel, editor);
    m_SettingsWeightEditors.push_back(editor);
  }
  settingsLayout->addWidget(instrumentOptions);
  auto* settingsButtons = new QHBoxLayout();
  settingsButtons->addWidget(m_SettingsStatus, 1);
  settingsButtons->addStretch(1);
  auto* discardSettings = new QPushButton("Discard edits", settingsPage);
  discardSettings->setObjectName("issue915DiscardSettings");
  auto* applySettings = new QPushButton("Apply settings", settingsPage);
  applySettings->setObjectName("issue915ApplySettings");
  applySettings->setDefault(true);
  applySettings->setAutoDefault(true);
  settingsButtons->addWidget(discardSettings);
  settingsButtons->addWidget(applySettings);
  settingsLayout->addLayout(settingsButtons);
  settingsLayout->addStretch(1);
  settingsScroll->setWidget(settingsPage);
  contextTabs->addTab(settingsScroll, "Settings");
  connect(discardSettings, &QPushButton::clicked, this, [this] { ResetSettingsDraft(); });
  connect(applySettings, &QPushButton::clicked, this, [this] { ApplySettingsDraft(); });
  const auto refreshDraftActions = [this] { UpdateSettingsDraftActions(); };
  connect(m_SettingsAdjustmentType, qOverload<int>(&QComboBox::currentIndexChanged), this, refreshDraftActions);
  connect(m_SettingsMaxIterations, qOverload<int>(&QSpinBox::valueChanged), this, refreshDraftActions);
  connect(convergence, qOverload<double>(&QDoubleSpinBox::valueChanged), this, refreshDraftActions);
  connect(refraction, qOverload<double>(&QDoubleSpinBox::valueChanged), this, refreshDraftActions);
  for (auto* editor : m_SettingsWeightEditors)
    connect(editor, qOverload<double>(&QDoubleSpinBox::valueChanged), this, refreshDraftActions);
  ResetSettingsDraft();
  // After the boxes' own note of an edit, which typing the number already shown also is.
  for (auto* editor : instrumentOptions->findChildren<QLineEdit*>()) connect(editor, &QLineEdit::textEdited, this, refreshDraftActions);
  for (auto* editor : projectOptions->findChildren<QLineEdit*>()) connect(editor, &QLineEdit::textEdited, this, refreshDraftActions);
  splitter->insertWidget(0, contextTabs);
  m_Editor->setMinimumWidth(280);
  m_Editor->setLineWrapMode(QPlainTextEdit::NoWrap);
  m_Editor->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  splitter->setSizes({320, 960});
  splitter->setStretchFactor(1, 1);
  connect(contextTabs, &QTabWidget::currentChanged, this, [splitter](int index) {
    if (splitter->width() <= 0) return;
    const int contextWidth = index == 1 ? 430 : 320;
    splitter->setSizes({contextWidth, splitter->width() - contextWidth});
  });
  auto* central = new QWidget(this);
  auto* centralLayout = new QVBoxLayout(central);
  centralLayout->setContentsMargins(0, 0, 0, 0);
  centralLayout->setSpacing(0);
  BuildOptionsBar(central);
  centralLayout->addWidget(m_OptionsBar);
  auto* workspaceFrame = new QWidget(central);
  auto* workspaceFrameLayout = new QVBoxLayout(workspaceFrame);
  workspaceFrameLayout->setContentsMargins(8, 6, 8, 6);
  workspaceFrameLayout->setSpacing(0);
  workspaceFrameLayout->addWidget(splitter, 1);
  centralLayout->addWidget(workspaceFrame, 1);
  setCentralWidget(central);
  setStyleSheet(AdjustmentChromeStyle(!qApp->property("cadLightTheme").toBool()));
  m_TextStatus = new QLabel(this);
  m_TextStatus->setObjectName("adjustmentTextStatus");
  statusBar()->addPermanentWidget(m_TextStatus, 1);
  m_ValidateTimer = new QTimer(this);
  m_ValidateTimer->setSingleShot(true);
  m_ValidateTimer->setInterval(300);
  connect(m_ValidateTimer, &QTimer::timeout, this, [this] { ValidateNow(); });
  const auto palette = AdjustmentPalette(!qApp->property("cadLightTheme").toBool());
  m_Editor->SetPalette(palette);
  m_ResultPlan->SetPalette(palette);
  m_Poll = new QTimer(this);
  // Results are derived and tied to a particular drawing/session. Reopening the
  // editor requires a fresh solve before accepting or committing them.
  m_State.traverseLsaComputed = false;
  m_State.traverseLsaAccepted = false;
  m_Poll->setInterval(20);
  connect(m_Poll, &QTimer::timeout, this, [this] { PollCalculation(); });
  connect(m_Editor, &QPlainTextEdit::textChanged, this, [this] {
    SyncOptionsFromText();
    InvalidateResult();
    setWindowModified(HasUnsavedChanges());
    m_ValidateTimer->start();  // REQ-431 clause 3: check once the typing pauses
    RefreshPreview();          // any earlier result no longer matches the text
  });
  SyncOptionsFromText();
  SetBusy(false);
  ValidateNow();
}

// REQ-431 clause 3: read the text without touching the working traverse, the results or any file.
void AdjustmentWindow::ValidateNow() {
  m_ValidateTimer->stop();
  TraverseData data;
  LsaWeights weights = m_Weights;
  std::string reason;
  if (ParseTraverseCommandText(m_Editor->toPlainText().toUtf8().toStdString(), data, weights, reason)) {
    // With the same options as the adjustment, so the summary's misclosure is the report's.
    KeepWhatTheTextOmits(data, m_Data);
    if (const double metersPerUnit = MetersPerTraverseUnit(m_State); metersPerUnit > 0.0) data.metersPerUnit = metersPerUnit;
    if (data.applyScaleFactor) (void)ResolveTraverseScaleFactor(m_State, data.scaleFactorKind, &data.scaleFactor);
    ComputeTraverse(data);
    m_PreviewData = std::move(data);
    m_Editor->SetError(0, {});
    m_TextStatus->setText("Traverse commands are valid.");
    m_TextStatus->setStyleSheet({});
    m_TextStatusIsError = false;
  } else {
    const QString message = AddDirectiveSuggestion(QString::fromUtf8(reason.c_str()));
    int line = 0;
    QString detail = message;
    if (message.startsWith("line ")) {
      const int colon = static_cast<int>(message.indexOf(':'));
      line = message.mid(5, colon - 5).toInt();
      if (colon > 0) detail = message.mid(colon + 1).trimmed();
    }
    m_Editor->SetError(line, detail);
    m_TextStatus->setText("Parse error \u2014 " + message);
    m_TextStatus->setStyleSheet("color:" + m_Editor->Palette().error.name());
    m_TextStatusIsError = true;
  }
  RefreshPreview();
}

void AdjustmentWindow::RefreshPreview() {
  const bool current = m_State.traverseLsaComputed && m_State.traverseLsaResult.ok;
  m_ResultPlan->SetTraverse(m_PreviewData, current ? &m_State.traverseLsaResult : nullptr);
  RefreshFilesAndSummary();
}

void AdjustmentWindow::RefreshFilesAndSummary() {
  auto path = [](const std::string& value) { return value.empty() ? QString("(unsaved)") : QString::fromUtf8(value.c_str()); };
  m_Files->setText(".gstrav: " + path(m_State.traverseFilePath) + "\n.gsdat: " + path(m_State.traverseGsdatFilePath));
  const auto& data = m_PreviewData;
  std::set<int> ids;  // a loop's last foresight is the start monument, so it counts once
  if (!data.legs.empty() || data.networkStations.empty()) ids.insert(data.startStationId);
  for (const auto& leg : data.legs) ids.insert(leg.stationId);
  for (const auto& station : data.networkStations) ids.insert(station.id);
  const int stations = static_cast<int>(ids.size());
  QStringList lines{QString("Stations: %1").arg(stations)};
  if (data.closureValid) {
    lines << QString("Misclosure: %1").arg(QString::fromStdString(FormatLinear(data.closureLinear, 4)));
    lines << (data.closureLinear > 1e-6 ? QString("Precision: 1:%1").arg(QString::fromStdString(FormatLinear(data.closurePrecision, 0)))
                                        : QString("Precision: perfect"));
  } else {
    lines << "No closure (open traverse or not computed).";
  }
  const auto& result = m_State.traverseLsaResult;
  if (m_State.traverseLsaComputed && result.ok) {
    lines << QString("Std dev of unit weight: %1").arg(QString::fromStdString(FormatLinear(result.refStdDev, 4)));
    lines << QString("Redundancy: %1").arg(result.redundancy);
  } else if (m_State.traverseLsaComputed) {
    lines << "LSA: " + QString::fromUtf8(result.message.c_str());
  } else {
    lines << "Run adjustment for the standard deviation and redundancy.";
  }
  m_Summary->setText(lines.join('\n'));
}

void AdjustmentWindow::InvalidateResult() {
  m_State.traverseLsaComputed = false;
  m_State.traverseLsaAccepted = false;
  m_AcceptAction->setEnabled(false); m_CommitAction->setEnabled(false);
}

QString AdjustmentWindow::UnitSuffix() const {
  const QString unit = QString::fromUtf8(CadDrawingInsUnitsAbbrev(m_State.drawing.drawingInsUnits));
  return unit.isEmpty() ? QString("drawing units") : unit;
}

// Units label, curvature + refraction, and the ground-to-grid scale factor (REQ-401). The scale
// option IS the command text's `#SCALE` line, so the bar and the text are kept in step both ways;
// curvature/refraction is a bar setting that survives re-reading the text.
void AdjustmentWindow::BuildOptionsBar(QWidget* parent) {
  m_OptionsBar = new QWidget(parent);
  m_OptionsBar->setObjectName("adjustmentOptions");
  m_OptionsBar->setAttribute(Qt::WA_StyledBackground, true);
  m_OptionsBar->setStyleSheet("QComboBox, QAbstractSpinBox { padding-top:1px; padding-bottom:1px; min-height:18px; }");
  auto* row = new QHBoxLayout(m_OptionsBar);
  row->setContentsMargins(10, 6, 10, 6);
  m_UnitsLabel = new QLabel(m_OptionsBar);
  m_UnitsLabel->setObjectName("adjustmentUnits");
  m_UnitsLabel->setToolTip("Distances entered and shown in this editor use the active drawing's linear unit,\n"
                           "set in Drawing Settings or the UNITS command.");
  row->addWidget(m_UnitsLabel);
  row->addSpacing(16);
  m_CurvRefr = new QCheckBox("Curvature + refraction", m_OptionsBar);
  m_CurvRefr->setObjectName("adjustmentCurvRefr");
  m_CurvRefr->setChecked(m_Data.applyCurvRefCorr);
  m_CurvRefr->setToolTip("Apply the combined earth curvature + atmospheric refraction correction\n"
                         "C = (1 - k) * D^2 / (2R) to each leg's elevation difference.\n"
                         "Off = plain trigonometry.");
  row->addWidget(m_CurvRefr);
  row->addWidget(new QLabel("k", m_OptionsBar));
  m_RefractionK = new ConciseDoubleSpinBox(m_OptionsBar);
  m_RefractionK->setObjectName("adjustmentRefractionK");
  m_RefractionK->setDecimals(12);
  m_RefractionK->setRange(-1000.0, 1000.0);
  m_RefractionK->setSingleStep(0.01);
  FillBox(*m_RefractionK, m_Data.refractionCoeff);
  m_RefractionK->setToolTip("Refraction coefficient k (typical range -2 to +2).\n0.14 = average atmospheric conditions (default).");
  row->addWidget(m_RefractionK);
  m_RefractionWarning = new QLabel("k outside the typical -2..+2 range", m_OptionsBar);
  m_RefractionWarning->setObjectName("adjustmentRefractionWarning");
  m_RefractionWarning->setStyleSheet("color:" + QString(QtAccentFor(!qApp->property("cadLightTheme").toBool()).warn) + ";");
  row->addWidget(m_RefractionWarning);
  row->addSpacing(16);
  m_ScaleCheck = new QCheckBox("Scale factor", m_OptionsBar);
  m_ScaleCheck->setObjectName("adjustmentScaleFactor");
  m_ScaleCheck->setToolTip("Reduce each leg's horizontal distance from ground to grid using the active\n"
                           "drawing's coordinate system (Drawing Settings > Transformation tab).\n"
                           "Off by default; existing traverses are unaffected unless turned on.");
  row->addWidget(m_ScaleCheck);
  m_ScaleKind = new QComboBox(m_OptionsBar);
  m_ScaleKind->setObjectName("adjustmentScaleKind");
  m_ScaleKind->addItems({"Combined", "Grid only"});
  m_ScaleKind->setToolTip("Combined: grid scale factor x elevation/sea-level factor, as resolved by the\n"
                          "Transformation tab's reference point.\n"
                          "Grid only: the map-projection grid scale factor alone, ignoring elevation/sea-level\n"
                          "reduction even if the Transformation tab has it enabled.");
  row->addWidget(m_ScaleKind);
  m_ScaleReadout = new QLabel(m_OptionsBar);
  m_ScaleReadout->setObjectName("adjustmentScaleReadout");
  row->addWidget(m_ScaleReadout);
  row->addStretch(1);
  auto curvChanged = [this] {
    if (m_SyncingOptions) return;
    ApplyOptionsToData();
    InvalidateResult();
    RefreshOptionsBar();
    ValidateNow();  // the summary's misclosure follows the options
  };
  connect(m_CurvRefr, &QCheckBox::toggled, this, curvChanged);
  connect(m_RefractionK, &QDoubleSpinBox::valueChanged, this, curvChanged);
  connect(m_ScaleCheck, &QCheckBox::toggled, this, [this] { if (!m_SyncingOptions) WriteScaleDirective(); });
  connect(m_ScaleKind, &QComboBox::currentIndexChanged, this, [this] { if (!m_SyncingOptions) WriteScaleDirective(); });
}

// The `#SCALE` line is the source of truth for the scale option; mirror it into the bar.
void AdjustmentWindow::SyncOptionsFromText() {
  const QStringList lines = m_Editor->toPlainText().split('\n');
  const int at = FindScaleLine(lines);
  bool on = false, grid = false;
  if (at >= 0) {
    QString text = lines[at].trimmed();
    if (text.startsWith('#')) text = text.mid(1).trimmed();
    const QStringList tokens = text.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
    on = tokens.size() > 1 && tokens[1].compare("ON", Qt::CaseInsensitive) == 0;
    grid = tokens.size() > 2 && tokens[2].compare("GRID", Qt::CaseInsensitive) == 0;
  }
  m_SyncingOptions = true;
  m_ScaleCheck->setChecked(on);
  m_ScaleKind->setCurrentIndex(grid ? 1 : 0);
  m_SyncingOptions = false;
  RefreshOptionsBar();
}

// Bar -> text: rewrite (or add) the `#SCALE` line in place so the rest of the text is untouched.
void AdjustmentWindow::WriteScaleDirective() {
  const QString directive = QString("#SCALE %1 %2").arg(m_ScaleCheck->isChecked() ? "ON" : "OFF",
                                                       m_ScaleKind->currentIndex() == 1 ? "GRID" : "COMBINED");
  const QStringList lines = m_Editor->toPlainText().split('\n');
  const int at = FindScaleLine(lines);
  QTextDocument* document = m_Editor->document();
  QTextCursor cursor(document);
  cursor.beginEditBlock();
  if (at >= 0) {
    cursor.setPosition(document->findBlockByNumber(at).position());
    cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    cursor.insertText(directive);
  } else {
    const int insert = ScaleInsertLine(lines);
    if (insert < document->blockCount()) {
      cursor.setPosition(document->findBlockByNumber(insert).position());
      cursor.insertText(directive + "\n");
    } else {
      cursor.movePosition(QTextCursor::End);
      cursor.insertText((document->isEmpty() ? QString() : QString("\n")) + directive);
    }
  }
  cursor.endEditBlock();
}

void AdjustmentWindow::ApplyOptionsToData() {
  m_Data.applyCurvRefCorr = m_CurvRefr->isChecked();
  m_Data.refractionCoeff = UneditedOr(m_Data.refractionCoeff, *m_RefractionK);
  if (const double metersPerUnit = MetersPerTraverseUnit(m_State); metersPerUnit > 0.0) m_Data.metersPerUnit = metersPerUnit;
}

// Refreshes everything the bar shows that depends on the drawing or on the other fields. A factor
// that no longer matches the solved one makes that result stale.
void AdjustmentWindow::RefreshOptionsBar() {
  int unitIndex = 2;  // Feet, the fallback default (REQ-357).
  for (int i = 0; i < kDrawingUnitCount; ++i)
    if (kDrawingUnitCodes[i] == m_State.drawing.drawingInsUnits) unitIndex = i;
  m_UnitsLabel->setText(QString("Units: ") + kDrawingUnitNames[unitIndex]);
  const QString unit = UnitSuffix();
  m_Coordinates->setHorizontalHeaderLabels({"Station", "Easting (" + unit + ")", "Northing (" + unit + ")", "Elevation (" + unit + ")"});
  m_ResidualNote->setText("Angle residuals are in arc-seconds; distance, vertical and GPS residuals are in " + unit +
                          ". A flag appears when the standardized residual exceeds 3.");
  m_RefractionK->setEnabled(m_CurvRefr->isChecked());
  m_RefractionWarning->setVisible(m_CurvRefr->isChecked() && std::fabs(m_RefractionK->value()) > kTypicalRefractionLimit);
  const bool scaleOn = m_ScaleCheck->isChecked();
  m_ScaleKind->setEnabled(scaleOn);
  m_ScaleReadout->setVisible(scaleOn);
  if (!scaleOn) return;
  double factor = 1.0;
  const std::string reason = ResolveTraverseScaleFactor(m_State,
      m_ScaleKind->currentIndex() == 1 ? TraverseData::ScaleFactorKind::GridOnly : TraverseData::ScaleFactorKind::Combined, &factor);
  if (reason.empty()) {
    m_ScaleReadout->setStyleSheet({});
    m_ScaleReadout->setText(QString("k = %1").arg(QString::fromStdString(FormatLinear(factor, 6))));
  } else {
    m_ScaleReadout->setStyleSheet("color:" + QString(QtAccentFor(!qApp->property("cadLightTheme").toBool()).warn) + ";");
    m_ScaleReadout->setText("(" + QString::fromUtf8(reason.c_str()) + ")");
    factor = 1.0;
  }
  if (m_State.traverseLsaComputed && factor != m_Data.scaleFactor && !IsBusy()) {
    InvalidateResult();
    SetBusy(false);
  }
}

// Resolves the drawing's ground->grid factor into the traverse (REQ-401 sections 3 and 5). When
// the drawing cannot supply one, the traverse stays unscaled and the reason is returned for display.
QString AdjustmentWindow::ApplyResolvedScale() {
  m_Data.scaleFactor = 1.0;
  if (!m_Data.applyScaleFactor) return {};
  double factor = 1.0;
  const std::string reason = ResolveTraverseScaleFactor(m_State, m_Data.scaleFactorKind, &factor);
  if (!reason.empty()) return QString::fromUtf8(reason.c_str());
  m_Data.scaleFactor = factor;
  return {};
}

void AdjustmentWindow::changeEvent(QEvent* event) {
  QMainWindow::changeEvent(event);
  if (event->type() == QEvent::ApplicationPaletteChange || event->type() == QEvent::StyleChange) {
    const bool dark = !qApp->property("cadLightTheme").toBool();
    if (auto* toolbar = findChild<QToolBar*>("adjustmentToolbar"))
      toolbar->setStyleSheet(AdjustmentToolbarStyle(dark));
    const QString chromeStyle = AdjustmentChromeStyle(dark);
    if (styleSheet() != chromeStyle) setStyleSheet(chromeStyle);
    const auto palette = AdjustmentPalette(dark);
    if (m_Editor) m_Editor->SetPalette(palette);
    if (m_ReportHighlighter) m_ReportHighlighter->rehighlight();
    if (m_ResultPlan) m_ResultPlan->SetPalette(palette);
    if (m_TextStatus && m_TextStatusIsError)
      m_TextStatus->setStyleSheet("color:" + palette.error.name());
    if (m_RefractionWarning) m_RefractionWarning->setStyleSheet("color:" + QString(QtAccentFor(dark).warn) + ";");
    if (m_Residuals) {
      const QColor warning(QtAccentFor(dark).warn);
      for (int row = 0; row < m_Residuals->rowCount(); ++row) {
        const auto* flag = m_Residuals->item(row, 5);
        if (!flag || flag->text().isEmpty()) continue;
        for (int column = 0; column < m_Residuals->columnCount(); ++column)
          if (auto* item = m_Residuals->item(row, column)) item->setForeground(warning);
      }
    }
    for (auto* action : findChildren<QAction*>())
      if (action->property("cadIcon").isValid())
        action->setIcon(CadCommandIcon(action->property("cadIcon").toString()));
    RefreshOptionsBar();
    UpdateSettingsDraftActions();
  }
  // The drawing's units or coordinate system may have changed while another window was in front.
  if (event->type() == QEvent::ActivationChange && isActiveWindow()) RefreshOptionsBar();
}

void AdjustmentWindow::Import() {
  if (IsBusy()) return;
  const QString path = QFileDialog::getOpenFileName(this, "Import observations", {},
      "Survey observations (*.gstrav *.gsdat *.gstc *.fbk *.dat *.rw5 *.jxl *.xml);;All files (*)");
  if (path.isEmpty()) return;
  const QString suffix = QFileInfo(path).suffix().toLower();
  const bool raw = suffix == "fbk" || suffix == "dat" || suffix == "rw5" || suffix == "jxl" || suffix == "xml";
  if (!raw && !ConfirmDiscard()) return;
  QString error;
  if (!LoadFile(path, error)) QMessageBox::warning(this, "Import observations", error);
}

bool AdjustmentWindow::LoadFile(const QString& path, QString& reason) {
  if (IsBusy()) { reason = "An adjustment is running."; return false; }
  const QString suffix = QFileInfo(path).suffix().toLower();
  if (suffix == "fbk" || suffix == "dat" || suffix == "rw5" || suffix == "jxl" || suffix == "xml") {
    QStringList failures;
    if (ImportFiles({path}, failures) > 0) return true;
    reason = failures.join("\n");
    return false;
  }
  TraverseData data;
  LsaWeights weights;  // not the open job's: a file reads the same whatever was open before it
  std::string error;
  const QByteArray utf8 = path.toUtf8();
  bool ok = false;
  if (suffix == "gstrav") ok = LoadTraverseDataFile(utf8.toStdString(), data, weights, error);
  else {
    QFile file(path);
    if (file.open(QIODevice::ReadOnly)) ok = ParseTraverseCommandText(file.readAll().toStdString(), data, weights, error);
    else error = file.errorString().toUtf8().toStdString();
  }
  if (!ok) { reason = QString::fromUtf8(error.c_str()); return false; }
  // A job saved in another drawing's unit comes in as this drawing's, the same lengths on the ground.
  if (suffix == "gstrav" && data.unitKnown) {
    const double factor = TraverseConvertImportedUnits(data, MetersPerTraverseUnit(m_State));
    for (double* length : {&weights.sigmaDistConstFt, &weights.sigmaVertConstFt, &weights.sigmaLevelFt, &weights.centeringInstrumentFt,
                           &weights.centeringTargetFt, &weights.centeringVerticalFt})
      *length *= factor;
    if (factor != 1.0)
      m_Log.push_back("TRAVERSE — the job was saved in another unit; its lengths were converted to this drawing's (1 unit = " +
                      FormatLinear(factor, 6) + " here).");
  }
  data.unitKnown = true;
  m_Data = data; m_Weights = weights;
  ResetSettingsDraft();  // or Apply would store the last job's settings in this one (issue #1908)
  m_SyncingOptions = true;
  m_CurvRefr->setChecked(data.applyCurvRefCorr);
  FillBox(*m_RefractionK, data.refractionCoeff);
  m_SyncingOptions = false;
  m_Editor->setPlainText(QString::fromUtf8(SerializeTraverseCommandText(data, weights).c_str()));
  m_SourceText = m_SavedText = m_Editor->toPlainText();
  m_Path = suffix == "gstrav" || suffix == "gstc" || suffix == "gsdat" ? path : QString{};
  m_Imported = m_Path.isEmpty();
  if (suffix == "gstrav") m_State.traverseFilePath = path.toUtf8().toStdString();
  else if (suffix == "gsdat") m_State.traverseGsdatFilePath = path.toUtf8().toStdString();
  m_Coordinates->setRowCount(0); m_Residuals->setRowCount(0);
    SetAdjustmentMessage(m_Output, "Loaded " + path + "\nSave as .gstrav to retain raw measurement sets.");
  RefreshImportedFiles();
  setWindowModified(HasUnsavedChanges());
  ValidateNow();
  return true;
}

int AdjustmentWindow::ImportFiles(const QStringList& paths, QStringList& failures) {
  failures.clear();
  if (paths.isEmpty()) return 0;
  if (IsBusy()) { failures.push_back("An adjustment is running."); return 0; }
  QString parseError;
  if (!ParseEditor(parseError)) { failures.push_back(parseError); return 0; }

  int importedCount = 0;
  std::size_t totalLegs = 0;
  for (const QString& path : paths) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    const QByteArray utf8 = path.toUtf8();
    TraverseData imported;
    std::string reason;
    bool ok = false;
    const char* format = "raw traverse";
    if (suffix == "fbk") { ok = ImportTraverseMeasurements("fbk", utf8.constData(), imported, reason); format = "FBK"; }
    else if (suffix == "dat") { ok = ImportTraverseMeasurements("dat", utf8.constData(), imported, reason); format = "STAR*NET"; }
    else if (suffix == "rw5") { ok = ImportTraverseMeasurements("rw5", utf8.constData(), imported, reason); format = "RW5"; }
    else if (suffix == "jxl" || suffix == "xml") { ok = ImportTraverseMeasurements("jxl", utf8.constData(), imported, reason); format = "JobXML"; }
    else reason = "Unsupported raw traverse file type.";

    if (!ok) {
      const QString message = QString("%1 — %2").arg(path, QString::fromUtf8(reason.c_str()));
      failures.push_back(message);
      auto* item = new QListWidgetItem("Failed · " + QFileInfo(path).fileName() + " — " + QString::fromUtf8(reason.c_str()), m_ImportedFiles);
      item->setForeground(QColor(176, 55, 48));
      item->setToolTip(message);
      m_Log.push_back("TRAVERSE — " + std::string(format) + " import failed (" + utf8.toStdString() + "): " + reason);
      continue;
    }

    const double drawingUnit = MetersPerTraverseUnit(m_State);
    TraverseConvertImportedUnits(imported, drawingUnit);
    if (!(drawingUnit > 0.0))
      m_Log.push_back("TRAVERSE — this drawing has no unit, so the traverse's lengths are in feet. Set one with UNITS before "
                      "importing to get them in that unit.");
    const std::size_t importedLegs = imported.legs.size();
    TraverseAppendImported(m_Data, std::move(imported));
    m_Data.importedFiles.push_back(utf8.toStdString());
    totalLegs += importedLegs;
    ++importedCount;
    auto* item = new QListWidgetItem(QString("Imported · %1 (%2 legs)").arg(QFileInfo(path).fileName()).arg(importedLegs), m_ImportedFiles);
    item->setForeground(QColor(34, 120, 78));
    item->setToolTip(path);
    m_Log.push_back("TRAVERSE — imported " + std::string(format) + " (" + std::to_string(importedLegs) + " legs): " + utf8.toStdString());
  }

  if (importedCount == 0) return 0;
  m_Path.clear();
  m_Imported = true;
  m_Editor->setPlainText(QString::fromUtf8(SerializeTraverseCommandText(m_Data, m_Weights).c_str()));
  m_SourceText = m_Editor->toPlainText();
  m_Coordinates->setRowCount(0);
  m_Residuals->setRowCount(0);
  SetAdjustmentMessage(m_Output, QString("Imported %1 file(s), %2 leg(s).\nSave as .gstrav to retain raw measurement sets.")
      .arg(importedCount).arg(totalLegs));
  setWindowModified(HasUnsavedChanges());
  statusBar()->showMessage(QString("Imported %1 raw file(s)%2.").arg(importedCount)
      .arg(failures.isEmpty() ? QString{} : QString("; %1 failed — see Files").arg(failures.size())));
  return importedCount;
}

void AdjustmentWindow::RefreshImportedFiles() {
  m_ImportedFiles->clear();
  for (const std::string& path : m_Data.importedFiles) {
    auto* item = new QListWidgetItem("Imported · " + QFileInfo(QString::fromUtf8(path.c_str())).fileName(), m_ImportedFiles);
    item->setToolTip(QString::fromUtf8(path.c_str()));
  }
}

void AdjustmentWindow::Calculate() {
  if (IsBusy()) return;
  QString error;
  if (!ParseEditor(error)) { SetAdjustmentMessage(m_Output, error); return; }
  ApplyOptionsToData();
  m_ScaleNote = ApplyResolvedScale();
  RefreshOptionsBar();
  m_ResultDrawingUid = m_State.activeDrawingIdx > 0 ? m_State.drawingTabs[m_State.activeDrawingIdx].uid : 0;
  m_CancelRequested = std::make_shared<std::atomic<bool>>(false);
  SetBusy(true);
  m_State.traverseLsaComputed = false;
  m_State.traverseLsaAccepted = false;
  const auto cancelRequested = m_CancelRequested;
  m_Work = std::async(std::launch::async, [data = m_Data, weights = m_Weights, cancelRequested]() mutable {
    ComputeTraverse(data);
    auto result = ComputeTraverseLeastSquares(data, weights, cancelRequested.get());
    return std::make_pair(std::move(data), std::move(result));
  });
  SetAdjustmentMessage(m_Output, "Computing adjustment...");
  m_Poll->start();
}

void AdjustmentWindow::PollCalculation() {
  if (!m_Work.valid() || m_Work.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
  m_Poll->stop();
  try {
    auto completed = m_Work.get();
    const bool cancelled = (m_CancelRequested && m_CancelRequested->load(std::memory_order_acquire)) || completed.second.cancelled;
    m_CancelRequested.reset();
    if (cancelled) {
      m_State.traverseLsaComputed = false;
      m_State.traverseLsaAccepted = false;
      SetAdjustmentMessage(m_Output, "Adjustment cancelled. No partial results were kept.");
      m_Log.push_back("TRAVERSE: adjustment cancelled; no partial results were kept.");
      SetBusy(false);
      ValidateNow();
      return;
    }
    m_Data = std::move(completed.first);
    m_State.traverseLsaResult = std::move(completed.second);
    m_State.traverseData = m_Data;
    m_State.traverseLsaWeights = m_Weights;
    m_State.traverseLsaComputed = true;
    PresentResult();
  } catch (const std::exception& error) {
    m_CancelRequested.reset();
    m_State.traverseLsaComputed = false;
    SetAdjustmentMessage(m_Output, QString("TRAVERSE: adjustment failed: ") + QString::fromUtf8(error.what()));
    m_Log.push_back("TRAVERSE: adjustment failed: " + std::string(error.what()));
  }
  SetBusy(false);
  ValidateNow();  // the plan and summary take the finished result
}

void AdjustmentWindow::PresentResult() {
  if (m_WorkspaceTabs) m_WorkspaceTabs->setCurrentIndex(1);
  const auto& result = m_State.traverseLsaResult;
  m_State.traverseLsaAccepted = false;
  m_Log.push_back(result.message);
  QString report = QString::fromUtf8(traverserpt::BuildReportText(m_Data, m_Weights, result, "",
      CadDrawingInsUnitsAbbrev(m_State.drawing.drawingInsUnits)).c_str());
  if (!m_ScaleNote.isEmpty()) report = "Scale factor not applied (computed unscaled): " + m_ScaleNote + "\n\n" + report;
  m_Output->setLineWrapMode(QPlainTextEdit::NoWrap);
  m_Output->setPlainText(report);
  QTextCursor resultsHeading = m_Output->document()->find("Adjustment Results");
  if (!resultsHeading.isNull()) {
    resultsHeading.clearSelection();
    m_Output->setTextCursor(resultsHeading);
    m_Output->centerCursor();
  }
  m_Coordinates->setRowCount(static_cast<int>(result.stationIds.size()));
  for (int row = 0; row < static_cast<int>(result.stationIds.size()); ++row) {
    const QStringList cells = {QString::number(result.stationIds[row]),
        QString::fromStdString(FormatLinear(result.adjEasting[row], 6)), QString::fromStdString(FormatLinear(result.adjNorthing[row], 6)),
        TraverseAdjustmentHasElevations(result) && row < static_cast<int>(result.adjElevation.size()) ?
          QString::fromStdString(FormatLinear(result.adjElevation[row], 6)) : "--"};
    for (int col = 0; col < cells.size(); ++col) m_Coordinates->setItem(row, col, new QTableWidgetItem(cells[col]));
  }
  m_Residuals->setRowCount(static_cast<int>(result.measResiduals.size()));
  for (int row = 0; row < static_cast<int>(result.measResiduals.size()); ++row) {
    const auto& residual = result.measResiduals[row];
    const QStringList cells = {QString::fromUtf8(LsaMeasKindName(residual.kind)),
        QString::number(residual.fromStationId), QString::number(residual.toStationId),
        QString::number(residual.residual, 'g', 10), QString::number(residual.stdResidual, 'f', 4),
        residual.flagged ? "> 3 sigma" : ""};
    for (int col = 0; col < cells.size(); ++col) {
      auto* item = new QTableWidgetItem(cells[col]);
      if (residual.flagged) {
        const bool dark = QApplication::palette().color(QPalette::Window).lightness() < 128;
        item->setForeground(QColor(QtAccentFor(dark).warn));
      }
      m_Residuals->setItem(row, col, item);
    }
  }
}

void AdjustmentWindow::SaveText() {
  Save(true);
}

AdjustmentWindow::~AdjustmentWindow() {
  if (!m_Work.valid()) return;
  try { m_Work.wait(); }
  catch (const std::exception& error) { qWarning() << "Adjustment worker wait failed during shutdown:" << error.what(); }
}

bool AdjustmentWindow::HasUnsavedChanges() const {
  return m_Imported || m_Editor->toPlainText() != m_SavedText;
}

bool AdjustmentWindow::ParseEditor(QString& error) {
  if (m_Editor->toPlainText() == m_SourceText) return true;
  TraverseData data;
  LsaWeights weights = m_Weights;
  std::string reason;
  if (!ParseTraverseCommandText(m_Editor->toPlainText().toUtf8().toStdString(), data, weights, reason)) {
    error = AddDirectiveSuggestion(QString::fromUtf8(reason.c_str())); return false;
  }
  KeepWhatTheTextOmits(data, m_Data);
  const LsaWeights was = m_Weights;
  m_Data = std::move(data); m_Weights = weights;
  RefreshUneditedSettings(was);
  m_SourceText = m_Editor->toPlainText();
  return true;
}

bool AdjustmentWindow::SaveFile(const QString& path, QString& error) {
  if (IsBusy()) { error = "An adjustment is running."; return false; }
  if (!ParseEditor(error)) return false;
  ApplyOptionsToData();
  ApplyResolvedScale();  // keep the saved factor current; an unresolvable one is saved as 1.0
  if (QFileInfo(path).suffix().compare("gstrav", Qt::CaseInsensitive) == 0) {
    std::string reason;
    if (!SaveTraverseDataFile(path.toUtf8().toStdString(), m_Data, m_Weights, reason)) {
      error = QString::fromUtf8(reason.c_str()); return false;
    }
  } else {
    QSaveFile file(path);
    const QByteArray text = m_Editor->toPlainText().toUtf8();
    if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size() || !file.commit()) {
      error = file.errorString(); return false;
    }
  }
  m_Path = path; m_Imported = false;
  m_State.traverseData = m_Data; m_State.traverseLsaWeights = m_Weights;
  if (QFileInfo(path).suffix().compare("gstrav", Qt::CaseInsensitive) == 0)
    m_State.traverseFilePath = path.toUtf8().toStdString();
  else m_State.traverseGsdatFilePath = path.toUtf8().toStdString();
  m_SavedText = m_Editor->toPlainText(); setWindowModified(false);
  const int tab = m_State.activeDrawingIdx;
  if (tab > 0) {
    const auto uid = m_State.drawingTabs[tab].projectUid;
    for (const auto& project : m_State.openProjects)
      if (project.uid == uid && !project.readOnly && projfiles::IsInsideProject(project.project, std::filesystem::path(path.toStdWString())))
        TrackProjectFile(m_State, uid, path.toUtf8().toStdString(), m_Log);
  }
  statusBar()->showMessage("Saved " + path);
  RefreshFilesAndSummary();
  return true;
}

bool AdjustmentWindow::Save(bool saveAs) {
  if (IsBusy()) return false;
  QString path = m_Path;
  if (saveAs || path.isEmpty()) {
    QString filter = "Traverse session (*.gstrav)";
    path = QFileDialog::getSaveFileName(this, "Save traverse", path,
        "Traverse session (*.gstrav);;Command text (*.gsdat)", &filter);
    if (path.isEmpty()) return false;
    if (QFileInfo(path).suffix().isEmpty()) path += filter.contains("gstrav") ? ".gstrav" : ".gsdat";
  }
  QString error;
  if (!SaveFile(path, error)) { QMessageBox::warning(this, "Save traverse", error); return false; }
  return true;
}

bool AdjustmentWindow::ConfirmDiscard() {
  if (!HasUnsavedChanges()) return true;
  const auto answer = QMessageBox::question(this, "Unsaved traverse", "Save the changes to this traverse?",
      QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
  return answer == QMessageBox::Discard || (answer == QMessageBox::Save && Save());
}

void AdjustmentWindow::closeEvent(QCloseEvent* event) {
  if (IsBusy()) { statusBar()->showMessage("Stop the adjustment and wait for it to stop before closing."); event->ignore(); return; }
  if (!ConfirmDiscard()) { event->ignore(); return; }
  event->accept();
}

void AdjustmentWindow::SetBusy(bool busy) {
  m_Editor->setReadOnly(busy);
  UpdateSettingsDraftActions();
  m_RunAction->setEnabled(!busy);
  m_StopAction->setEnabled(busy && m_CancelRequested && !m_CancelRequested->load(std::memory_order_acquire));
  const bool solved = m_State.traverseLsaComputed && m_State.traverseLsaResult.ok;
  m_AcceptAction->setEnabled(!busy && solved && !m_State.traverseLsaAccepted);
  m_CommitAction->setEnabled(!busy && solved);
  for (const char* name : {"issue915ExportTxt", "issue915ExportRtf", "issue915ExportPdf"})
    if (auto* exportButton = findChild<QPushButton*>(name)) exportButton->setEnabled(!busy && solved);
}

bool AdjustmentWindow::AcceptResult(QString& error) {
  if (IsBusy() || !m_State.traverseLsaComputed || m_Editor->toPlainText() != m_SourceText) {
    error = "Run an adjustment for the current observations first."; return false;
  }
  std::string reason;
  if (!AcceptTraverseAdjustment(m_Data, m_State.traverseLsaResult, reason)) {
    error = QString::fromUtf8(reason.c_str()); return false;
  }
  m_State.traverseData = m_Data; m_State.traverseLsaAccepted = true;
  m_Log.push_back("TRAVERSE: accepted least-squares adjustment.");
  SetBusy(false);
  statusBar()->showMessage("Adjustment accepted. Commit to drawing to place adjusted stations.");
  RefreshPreview();
  return true;
}

int AdjustmentWindow::CommitToDrawing() {
  if (IsBusy() || !m_State.traverseLsaComputed || !m_State.traverseLsaResult.ok || m_Editor->toPlainText() != m_SourceText) return 0;
  const auto activeUid = m_State.activeDrawingIdx > 0 ? m_State.drawingTabs[m_State.activeDrawingIdx].uid : 0;
  if (activeUid != m_ResultDrawingUid) {
    QMessageBox::warning(this, "Commit traverse", "The active drawing changed. Select the original drawing before committing this adjustment.");
    return 0;
  }
  const int count = CommitTraverseToDrawing(m_State, m_Data,
      m_State.traverseLsaAccepted ? &m_State.traverseLsaResult : nullptr, m_Log);
  if (drawingChanged) drawingChanged();
  if (count == 0) {  // REQ-431 clause 7: say why nothing was placed
    const QString why = m_Log.empty() ? QString("No points were placed.") : QString::fromUtf8(m_Log.back().c_str());
    QMessageBox::warning(this, "Commit traverse", why);
    return 0;
  }
  statusBar()->showMessage(QString("Committed %1 points to the drawing.").arg(count));
  return count;
}

void AdjustmentWindow::ExportReport() {
  if (IsBusy() || !m_State.traverseLsaComputed || !m_State.traverseLsaResult.ok) {
    QMessageBox::information(this, "Export report", "Run a successful adjustment first."); return;
  }
  QString filter = "Text report (*.txt)";
  QString path = QFileDialog::getSaveFileName(this, "Export report", {},
      "Text report (*.txt);;Rich text (*.rtf);;PDF (*.pdf)", &filter);
  if (path.isEmpty()) return;
  if (QFileInfo(path).suffix().isEmpty()) path += filter.contains("pdf") ? ".pdf" : filter.contains("rtf") ? ".rtf" : ".txt";
  QString error;
  if (!ExportReportFile(path, error)) QMessageBox::warning(this, "Export report", error);
}

bool AdjustmentWindow::ExportReportFile(const QString& path, QString& error) {
  if (IsBusy() || !m_State.traverseLsaComputed || !m_State.traverseLsaResult.ok) {
    error = "Run a successful adjustment before exporting its report.";
    return false;
  }
  const auto report = traverserpt::BuildReportText(m_Data, m_Weights, m_State.traverseLsaResult, "",
      CadDrawingInsUnitsAbbrev(m_State.drawing.drawingInsUnits));
  const auto utf8 = path.toUtf8().toStdString();
  const auto suffix = QFileInfo(path).suffix().toLower();
  std::string reason;
  const bool ok = ExportTraverseReport(suffix.toStdString(), utf8, report, reason);
  if (!ok) {
    error = reason.empty() ? "Choose a .txt, .rtf, or .pdf report file." : QString::fromUtf8(reason.c_str());
    return false;
  }
  return true;
}

void AdjustmentWindow::ExportReportAs(const QString& extension) {
  if (IsBusy() || !m_State.traverseLsaComputed || !m_State.traverseLsaResult.ok) {
    QMessageBox::information(this, "Export report", "Run a successful adjustment first.");
    return;
  }
  const QString ext = extension.toLower();
  const QString filter = ext == "pdf" ? "PDF report (*.pdf)" :
      ext == "rtf" ? "Rich text report (*.rtf)" : "Text report (*.txt)";
  QString path = QFileDialog::getSaveFileName(this, "Export " + ext.toUpper() + " report", {}, filter);
  if (path.isEmpty()) return;
  if (QFileInfo(path).suffix().isEmpty()) path += "." + ext;
  QString error;
  if (!ExportReportFile(path, error)) QMessageBox::warning(this, "Export report", error);
}

void AdjustmentWindow::ShowSettings() {
  if (m_ContextTabs) m_ContextTabs->setCurrentIndex(1);
  if (m_WorkspaceTabs) m_WorkspaceTabs->setCurrentIndex(0);
}

/// The text changed the settings from \p was: the boxes follow, but for those with an edit not applied yet.
void AdjustmentWindow::RefreshUneditedSettings(const LsaWeights& was) {
  const auto follow = [](QDoubleSpinBox* box, double before, double now) {
    if (box && UneditedOr(before, *box) == before) FillBox(*box, now);
  };
  for (std::size_t i = 0; i < m_SettingsWeightEditors.size(); ++i)
    follow(m_SettingsWeightEditors[i], was.*kWeightMembers[i], m_Weights.*kWeightMembers[i]);
  follow(findChild<QDoubleSpinBox*>("issue915ConvergenceLimit"), was.convergenceLimit, m_Weights.convergenceLimit);
  follow(findChild<QDoubleSpinBox*>("issue915RefractionCoefficient"), was.refractionCoefficient, m_Weights.refractionCoefficient);
  if (m_SettingsMaxIterations && m_SettingsMaxIterations->value() == was.maxIterations)
    m_SettingsMaxIterations->setValue(m_Weights.maxIterations);
  if (m_SettingsAdjustmentType && m_SettingsAdjustmentType->currentIndex() == (was.adjustmentIs3D ? 1 : 0))
    m_SettingsAdjustmentType->setCurrentIndex(m_Weights.adjustmentIs3D ? 1 : 0);
  UpdateSettingsDraftActions();
}

void AdjustmentWindow::ResetSettingsDraft() {
  for (std::size_t i = 0; i < m_SettingsWeightEditors.size(); ++i)
    FillBox(*m_SettingsWeightEditors[i], m_Weights.*kWeightMembers[i]);
  if (m_SettingsAdjustmentType) m_SettingsAdjustmentType->setCurrentIndex(m_Weights.adjustmentIs3D ? 1 : 0);
  if (m_SettingsMaxIterations) m_SettingsMaxIterations->setValue(m_Weights.maxIterations);
  if (auto* editor = findChild<QDoubleSpinBox*>("issue915ConvergenceLimit")) FillBox(*editor, m_Weights.convergenceLimit);
  if (auto* editor = findChild<QDoubleSpinBox*>("issue915RefractionCoefficient")) FillBox(*editor, m_Weights.refractionCoefficient);
  if (m_SettingsStatus) { m_SettingsStatus->clear(); m_SettingsStatus->hide(); }
  UpdateSettingsDraftActions();
}

bool AdjustmentWindow::SettingsDraftIsDirty() const {
  const auto* convergence = findChild<QDoubleSpinBox*>("issue915ConvergenceLimit");
  const auto* refraction = findChild<QDoubleSpinBox*>("issue915RefractionCoefficient");
  if (!m_SettingsAdjustmentType || !m_SettingsMaxIterations || !convergence || !refraction ||
      m_SettingsAdjustmentType->currentIndex() != (m_Weights.adjustmentIs3D ? 1 : 0) ||
      m_SettingsMaxIterations->value() != m_Weights.maxIterations ||
      UneditedOr(m_Weights.convergenceLimit, *convergence) != m_Weights.convergenceLimit ||
      UneditedOr(m_Weights.refractionCoefficient, *refraction) != m_Weights.refractionCoefficient)
    return true;
  for (std::size_t i = 0; i < m_SettingsWeightEditors.size(); ++i)
    if (UneditedOr(m_Weights.*kWeightMembers[i], *m_SettingsWeightEditors[i]) != m_Weights.*kWeightMembers[i]) return true;
  return false;
}

void AdjustmentWindow::UpdateSettingsDraftActions() {
  const bool dirty = SettingsDraftIsDirty();
  if (auto* apply = findChild<QPushButton*>("issue915ApplySettings")) apply->setEnabled(dirty && !IsBusy());
  if (auto* discard = findChild<QPushButton*>("issue915DiscardSettings")) discard->setEnabled(dirty && !IsBusy());
  if (m_SettingsStatus) {
    m_SettingsStatus->setProperty("settingsDraftDirty", dirty);
    if (dirty) {
      const auto& accent = QtAccentFor(!qApp->property("cadLightTheme").toBool());
      const bool dark = !qApp->property("cadLightTheme").toBool();
      m_SettingsStatus->setStyleSheet(QString("color:%1; background:%2; border:1px solid %3; border-radius:4px; padding:3px 7px; font-weight:600;")
          .arg(dark ? accent.link : QStringLiteral("#623500"),
               dark ? accent.tint : QStringLiteral("#fff0d8"),
               dark ? accent.strong : QString(QtAccentFor(dark).strong)));
    }
  }
  if (!m_SettingsStatus) return;
  if (dirty && (m_SettingsStatus->isHidden() || m_SettingsStatus->text().startsWith("Settings applied"))) {
    m_SettingsStatus->setText("Unapplied changes");
    m_SettingsStatus->show();
  } else if (!dirty && m_SettingsStatus->text() == "Unapplied changes") {
    m_SettingsStatus->clear();
    m_SettingsStatus->hide();
    m_SettingsStatus->setStyleSheet({});
  }
}

void AdjustmentWindow::ApplySettingsDraft() {
  if (IsBusy()) return;
  QString error;
  if (!ParseEditor(error)) {
    m_SettingsStatus->setText("Settings were not applied: " + error);
    m_SettingsStatus->show();
    return;
  }
  for (std::size_t i = 0; i < m_SettingsWeightEditors.size(); ++i)
    m_Weights.*kWeightMembers[i] = UneditedOr(m_Weights.*kWeightMembers[i], *m_SettingsWeightEditors[i]);
  m_Weights.adjustmentIs3D = m_SettingsAdjustmentType->currentIndex() == 1;
  m_Weights.maxIterations = m_SettingsMaxIterations->value();
  m_Weights.convergenceLimit = UneditedOr(m_Weights.convergenceLimit, *findChild<QDoubleSpinBox*>("issue915ConvergenceLimit"));
  m_Weights.refractionCoefficient = UneditedOr(m_Weights.refractionCoefficient, *findChild<QDoubleSpinBox*>("issue915RefractionCoefficient"));
  m_State.traverseData = m_Data;
  m_State.traverseLsaWeights = m_Weights;
  m_Editor->setPlainText(QString::fromUtf8(SerializeTraverseCommandText(m_Data, m_Weights).c_str()));
  m_SourceText = m_Editor->toPlainText();
  m_Imported = true;
  InvalidateResult();
  SetBusy(false);
  setWindowModified(true);
  m_SettingsStatus->setText("Settings applied. Save .gstrav to keep them.");
  m_SettingsStatus->show();
  SetAdjustmentMessage(m_Output, "Settings changed. Run the adjustment to update the report and plot.");
  RefreshPreview();
  UpdateSettingsDraftActions();
}

bool AdjustmentWindow::RunSmokeChecks(QString& error) {
  Calculate();
  if (m_Work.valid()) m_Work.wait();
  PollCalculation();
  const auto& result = m_State.traverseLsaResult;
  if (!result.ok || result.adjClosureLinear >= 0.001 || m_Coordinates->rowCount() == 0 || m_Residuals->rowCount() == 0) {
    error = "Qt adjustment editor failed its closed-loop solve: " + QString::fromUtf8(result.message.c_str());
    return false;
  }
  return true;
}

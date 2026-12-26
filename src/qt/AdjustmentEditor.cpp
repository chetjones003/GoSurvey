#include "AdjustmentEditor.hpp"
#include "AdjustmentWindow.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Qt/QtTheme.hpp>
#include <QAction>
#include <QApplication>
#include <QAbstractItemView>
#include <QComboBox>
#include <QCompleter>
#include <QCoreApplication>
#include <QFileInfo>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QStatusBar>
#include <QStandardItemModel>
#include <QSyntaxHighlighter>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextBlock>
#include <QTextDocument>
#include <QTimer>
#include <QToolTip>
#include <QVBoxLayout>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <limits>
#include <set>
#include <unordered_map>

AdjustmentEditorPalette AdjustmentPalette(bool dark) {
  AdjustmentEditorPalette p;
  if (!dark) {
    p.background = QtNeutral(dark, 1); p.text = QtNeutral(dark, 19); p.keyword = "#0047b3"; p.option = "#8c4b07";
    p.number = "#0a6b57"; p.comment = QtNeutral(dark, 11); p.fieldCode = "#9d5407";
    p.gutterBackground = QtNeutral(dark, 2); p.gutterText = QtNeutral(dark, 10); p.error = "#c9302c";
    p.planLeg = "#2b6cb0"; p.planPoint = QtNeutral(dark, 19); p.planEllipse = "#c95b1e";
    p.planSide = QtNeutral(dark, 10); p.planCheck = "#2f855a";
  } else {
    p.background = QtNeutral(dark, 1); p.text = QtNeutral(dark, 18); p.keyword = "#6cc2df"; p.option = "#e8a84e";
    p.number = "#7fd6a8"; p.comment = QtNeutral(dark, 11); p.fieldCode = "#e49664";
    p.gutterBackground = QtNeutral(dark, 2); p.gutterText = QtNeutral(dark, 10); p.error = "#ff7b72";
    p.planLeg = "#59aee8"; p.planPoint = QtNeutral(dark, 18); p.planEllipse = "#f29457";
    p.planSide = QtNeutral(dark, 11); p.planCheck = "#5dc48a";
  }
  return p;
}

QString AdjustmentChromeStyle(bool dark) {
  QString style = dark ? QString::fromLatin1(R"(
    QMainWindow { background: @n3@; color: @n19@; }
    QMenuBar { background: @n3@; color: @n18@; border-bottom: 1px solid @n5@; padding: 2px 6px; }
    QMenuBar::item { background: transparent; padding: 3px 10px; border-radius: 4px; }
    QMenuBar::item:selected, QMenuBar::item:pressed { background: @n4@; color: @n20@; }
    QWidget#adjustmentPlanDock { background: @n2@; border: 1px solid @n5@; border-radius: 6px; }
    QLabel#adjustmentPlanTitle { color: @n18@; font-size: 11.5px; font-weight: 600; background: transparent; }
    QListWidget#adjustmentSetupList, QListWidget#adjustmentFindings { background: transparent; border: 0; outline: 0; }
    QLabel#adjustmentPanelTitle { color: @n15@; font-size: 11px; font-weight: 700; background: transparent; }
    QLabel#adjustmentSelectedCount { color: @link@; font-size: 11.5px; font-weight: 700; background: transparent; }
    QLabel#adjustmentEmptyTitle { color: @n19@; font-size: 20px; font-weight: 600; background: transparent; }
    QLabel#adjustmentEmptyNote { color: @n14@; font-size: 12px; background: transparent; }
    QWidget#adjustmentEmpty { background: @n2@; border: 2px dashed @n7@; border-radius: 10px; }
    QPushButton[chip="true"] { background: transparent; border: 1px solid @n5@; border-radius: 11px; padding: 3px 10px; color: @n15@; }
    QPushButton[chip="true"]:hover { background: @n4@; color: @n19@; }
    QPushButton[chip="true"]:checked { background: @selection@; border-color: @strong@; color: @onTint@; font-weight: 600; }
    QLabel#adjustmentUnits { background: @n4@; color: @n18@; border: 1px solid @n6@; border-radius: 5px; padding: 2px 9px; font-size: 11px; font-weight: 600; }
    QLabel#adjustmentScaleReadout { color: @n15@; font-size: 11px; font-weight: 500; }
    QSplitter::handle { background: transparent; width: 6px; }
    QSplitter::handle:hover { background: rgba(224, 152, 62, 55); border-radius: 2px; }
    QTabWidget#adjustmentContextTabs, QTabWidget#adjustmentWorkspace, QTabWidget#adjustmentResults { background: transparent; border: 0; }
    QTabWidget#adjustmentContextTabs::pane, QTabWidget#adjustmentWorkspace::pane {
      background: @n3@; border: 1px solid @n5@; border-radius: 6px; margin-top: 4px; padding: 4px;
    }
    QTabWidget#adjustmentResults::pane { background: transparent; border: 0; margin-top: 6px; padding: 0; }
    QTabWidget#adjustmentContextTabs QTabBar, QTabWidget#adjustmentWorkspace QTabBar, QTabWidget#adjustmentResults QTabBar { background: transparent; }
    QScrollArea#adjustmentSettingsPane { background: transparent; border: 0; }
    QScrollArea#adjustmentSettingsPane > QWidget > QWidget { background: transparent; }
    QLabel#adjustmentFiles, QLabel#adjustmentSummary, QLabel#adjustmentGuide { color: @n17@; font-size: 11px; background: transparent; }
    QLabel#adjustmentReportHeading { color: @n19@; font-size: 11.5px; font-weight: 600; background: transparent; }
    QLabel#adjustmentResidualNote {
      background: @n3@; color: @n14@; border: 1px solid @n5@; border-left: 2.5px solid @strong@;
      border-radius: 5px; padding: 5px 9px; font-size: 11px; margin-bottom: 4px;
    }
    QListWidget#issue913ImportedFiles {
      background: @n2@; color: @n17@; border: 1px solid @n5@; border-radius: 5px; padding: 3px; outline: 0;
    }
    QListWidget#issue913ImportedFiles::item { padding: 4px 7px; border-radius: 4px; }
    QListWidget#issue913ImportedFiles::item:selected { background: @selection@; color: @onTint@; }
    QPlainTextEdit#adjustmentOutput {
      background: @n2@; color: @n18@; border: 1px solid @n5@; border-radius: 6px; padding: 0;
      selection-background-color: @fill@; selection-color: @n20@;
    }
    QTableWidget#adjustmentCoordinates, QTableWidget#adjustmentResiduals, QTableWidget#adjustmentRawObservations, QTableWidget#adjustmentLegReductions, QTableWidget#adjustmentStationsTable {
      background: @n2@; alternate-background-color: @n3@; color: @n18@;
      border: 1px solid @n5@; border-radius: 6px; gridline-color: transparent; outline: 0;
      selection-background-color: @selection@; selection-color: @onTint@;
    }
    QTableWidget#adjustmentCoordinates::item, QTableWidget#adjustmentResiduals::item, QTableWidget#adjustmentRawObservations::item, QTableWidget#adjustmentLegReductions::item, QTableWidget#adjustmentStationsTable::item {
      padding: 2px 6px; border-bottom: 1px solid @n4@;
    }
    QTableWidget#adjustmentRawObservations::indicator {
      width: 13px; height: 13px; border: 1px solid @n7@; border-radius: 3px; background: @n2@;
    }
    QTableWidget#adjustmentRawObservations::indicator:checked {
      background: @n5@; border-color: @n9@; image: url(@checkmark@);
    }
    QHeaderView::section {
      background: @n4@; color: @n17@; padding: 5px 8px; border: 0;
      border-right: 1px solid @n5@; border-bottom: 1px solid @n6@; font-size: 11px; font-weight: 600;
    }
    QCheckBox { color: @n18@; spacing: 6px; }
    QCheckBox::indicator { width: 14px; height: 14px; border: 1px solid @n8@; border-radius: 3px; background: @n2@; }
    QCheckBox::indicator:checked { background: @fill@; border-color: @strong@; image: url(@checkmark@); }
    QPushButton {
      background: @n4@; color: @n18@; border: 1px solid @n6@; border-radius: 5px;
      padding: 4px 10px; font-size: 11px; font-weight: 500;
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
    QWidget#adjustmentPlanDock { background: @n1@; border: 1px solid @n4@; border-radius: 6px; }
    QLabel#adjustmentPlanTitle { color: @n19@; font-size: 11.5px; font-weight: 600; background: transparent; }
    QListWidget#adjustmentSetupList, QListWidget#adjustmentFindings { background: transparent; border: 0; outline: 0; }
    QLabel#adjustmentPanelTitle { color: @n14@; font-size: 11px; font-weight: 700; background: transparent; }
    QLabel#adjustmentSelectedCount { color: @link@; font-size: 11.5px; font-weight: 700; background: transparent; }
    QLabel#adjustmentEmptyTitle { color: @n19@; font-size: 20px; font-weight: 600; background: transparent; }
    QLabel#adjustmentEmptyNote { color: @n13@; font-size: 12px; background: transparent; }
    QWidget#adjustmentEmpty { background: @n1@; border: 2px dashed @n6@; border-radius: 10px; }
    QPushButton[chip="true"] { background: transparent; border: 1px solid @n4@; border-radius: 11px; padding: 3px 10px; color: @n14@; }
    QPushButton[chip="true"]:hover { background: @n2@; color: @n20@; }
    QPushButton[chip="true"]:checked { background: @selection@; border-color: @strong@; color: @onTint@; font-weight: 600; }
    QLabel#adjustmentUnits { background: @n2@; color: @n18@; border: 1px solid @n5@; border-radius: 5px; padding: 2px 9px; font-size: 11px; font-weight: 600; }
    QLabel#adjustmentScaleReadout { color: @n14@; font-size: 11px; font-weight: 500; }
    QSplitter::handle { background: transparent; width: 6px; }
    QSplitter::handle:hover { background: rgba(180, 102, 14, 48); border-radius: 2px; }
    QTabWidget#adjustmentContextTabs, QTabWidget#adjustmentWorkspace, QTabWidget#adjustmentResults { background: transparent; border: 0; }
    QTabWidget#adjustmentContextTabs::pane, QTabWidget#adjustmentWorkspace::pane {
      background: @n1@; border: 1px solid @n4@; border-radius: 6px; margin-top: 4px; padding: 4px;
    }
    QTabWidget#adjustmentResults::pane { background: transparent; border: 0; margin-top: 6px; padding: 0; }
    QTabWidget#adjustmentContextTabs QTabBar, QTabWidget#adjustmentWorkspace QTabBar, QTabWidget#adjustmentResults QTabBar { background: transparent; }
    QScrollArea#adjustmentSettingsPane { background: transparent; border: 0; }
    QScrollArea#adjustmentSettingsPane > QWidget > QWidget { background: transparent; }
    QLabel#adjustmentFiles, QLabel#adjustmentSummary, QLabel#adjustmentGuide { color: @n16@; font-size: 11px; background: transparent; }
    QLabel#adjustmentReportHeading { color: @n19@; font-size: 11.5px; font-weight: 600; background: transparent; }
    QLabel#adjustmentResidualNote {
      background: @n2@; color: @n14@; border: 1px solid @n4@; border-left: 2.5px solid @strong@;
      border-radius: 5px; padding: 5px 9px; font-size: 11px; margin-bottom: 4px;
    }
    QListWidget#issue913ImportedFiles {
      background: @n1@; color: @n18@; border: 1px solid @n4@; border-radius: 5px; padding: 3px; outline: 0;
    }
    QListWidget#issue913ImportedFiles::item { padding: 4px 7px; border-radius: 4px; }
    QListWidget#issue913ImportedFiles::item:selected { background: @selection@; color: @onTint@; }
    QPlainTextEdit#adjustmentOutput {
      background: @n1@; color: @n19@; border: 1px solid @n4@; border-radius: 6px; padding: 0;
      selection-background-color: @fill@; selection-color: @n1@;
    }
    QTableWidget#adjustmentCoordinates, QTableWidget#adjustmentResiduals, QTableWidget#adjustmentRawObservations, QTableWidget#adjustmentLegReductions, QTableWidget#adjustmentStationsTable {
      background: @n1@; alternate-background-color: @n2@; color: @n19@;
      border: 1px solid @n4@; border-radius: 6px; gridline-color: transparent; outline: 0;
      selection-background-color: @selection@; selection-color: @onTint@;
    }
    QTableWidget#adjustmentCoordinates::item, QTableWidget#adjustmentResiduals::item, QTableWidget#adjustmentRawObservations::item, QTableWidget#adjustmentLegReductions::item, QTableWidget#adjustmentStationsTable::item {
      padding: 2px 6px; border-bottom: 1px solid @n2@;
    }
    QTableWidget#adjustmentRawObservations::indicator {
      width: 13px; height: 13px; border: 1px solid @n7@; border-radius: 3px; background: @n1@;
    }
    QTableWidget#adjustmentRawObservations::indicator:checked {
      background: @n12@; border-color: @n14@; image: url(@checkmark@);
    }
    QHeaderView::section {
      background: @n2@; color: @n16@; padding: 5px 8px; border: 0;
      border-right: 1px solid @n3@; border-bottom: 1px solid @n4@; font-size: 11px; font-weight: 600;
    }
    QCheckBox { color: @n18@; spacing: 6px; }
    QCheckBox::indicator { width: 14px; height: 14px; border: 1px solid @n8@; border-radius: 3px; background: @n1@; }
    QCheckBox::indicator:checked { background: @fill@; border-color: @strong@; image: url(@checkmark@); }
    QPushButton {
      background: @n1@; color: @n18@; border: 1px solid @n5@; border-radius: 5px;
      padding: 4px 10px; font-size: 11px; font-weight: 500;
    }
    QPushButton:hover { background: @n2@; border-color: @n8@; color: @n20@; }
    QPushButton:disabled { color: @n8@; background: @n2@; border-color: @n3@; }
    QPushButton#issue915ApplySettings {
      background: @selection@; color: @onTint@; border: 1px solid @strong@; font-weight: 600; padding: 4px 12px;
    }
    QPushButton#issue915ApplySettings:hover { background: @selectionHover@; color: @onTint@; }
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
  style += QStringLiteral(R"(
    QWidget#adjustmentCommandReading { background: @n2/1@; border: 1px solid @n5/4@; border-left: 3px solid @link@; border-radius: 5px; }
    QLabel#adjustmentCommandLineTitle { color: @n19@; font-weight: 600; }
    QLabel#adjustmentCommandLineValues { color: @n15@; }
    QLabel#adjustmentCommandExpected { color: @link@; }
    QLabel#adjustmentCommandError { background: @n2/1@; border: 1px solid @n6/5@; border-radius: 5px; padding: 6px 9px; }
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
    QToolButton:checked { background: @selection@; border-color: @strong@; color: @onTint@; }
    QToolButton#adjustmentFileButton::menu-indicator { width: 0; }
    QPushButton[chip="true"] { background: transparent; border: 1px solid @n7@; border-radius: 5px; padding: 3px 9px; font-size: 11px; color: @n15@; }
    QPushButton[chip="true"]:checked { background: @selection@; border-color: @strong@; color: @onTint@; font-weight: 600; }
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
    QToolButton:checked { background: @selection@; border-color: @strong@; color: @onTint@; }
    QToolButton#adjustmentFileButton::menu-indicator { width: 0; }
    QPushButton[chip="true"] { background: transparent; border: 1px solid @n7@; border-radius: 5px; padding: 3px 9px; font-size: 11px; color: @n15@; }
    QPushButton[chip="true"]:checked { background: @selection@; border-color: @strong@; color: @onTint@; font-weight: 600; }
    QToolButton:pressed { background: @selection@; border-color: @strong@; color: @n19@; }
    QToolButton:disabled { background: transparent; color: @n8@; border-color: transparent; }
    QToolButton#adjustmentRunButton {
      background: @selection@; color: @onTint@; border: 1px solid @strong@; font-weight: 600; padding: 4px 12px;
    }
    QToolButton#adjustmentRunButton:hover:!disabled { background: @selectionHover@; color: @onTint@; }
    QToolButton#adjustmentRunButton:pressed { background: @fill@; color: @n1@; }
    QToolButton#adjustmentRunButton:disabled { background: @n2@; color: @n8@; border-color: @n3@; }
  )"), dark);
}

namespace {
bool IsKeyword(const QString& upper) {
  static const char* const keywords[] = {
      "STATION", "NAME", "BEARING", "ENDPOINT", "LOOP", "SCALE", "ERRORS", "STN", "BS", "BSF1", "BSF2", "F1", "F2",
      "HT", "PC", "HI", "HANG", "HDIST", "SDIST", "VANG",
      "DESC", "HEIGHTS", "PRISM", "POLE", "TSERR", "CTRL", "ANGLE", "DIST", "AZIMUTH", "EDIF", "LEVEL", "DIR", "ON", "OFF",
      "ZENITH", "ELEV", "SIDE", "CHECK", "COMBINED", "GRID", "REF", "NOZ", "IMPORT"};
  for (const char* keyword : keywords) if (upper == QLatin1String(keyword)) return true;
  return false;
}

bool IsNumber(const QString& word) {
  int i = 0;
  if (i < word.size() && (word[i] == '-' || word[i] == '+')) ++i;
  bool digit = false, dot = false;
  for (; i < word.size(); ++i) {
    if (word[i].isDigit() && word[i].unicode() < 128) digit = true;
    else if (word[i] == '.' && !dot) dot = true;
    else return false;
  }
  return digit;
}

bool IsBlank(QChar c) { return c == ' ' || c == '\t'; }
}  // namespace

QVector<AdjustmentSpan> ClassifyAdjustmentLine(const QString& line) {
  QVector<AdjustmentSpan> spans;
  int i = 0;
  while (i < line.size() && IsBlank(line[i])) ++i;
  if (i + 1 < line.size() && line[i] == '/' && line[i + 1] == '/') {
    spans.push_back({i, static_cast<int>(line.size()) - i, AdjustmentToken::Comment});
    return spans;
  }
  while (i < line.size()) {
    if (IsBlank(line[i])) { ++i; continue; }
    int end = i;
    while (end < line.size() && !IsBlank(line[end])) ++end;
    const QString word = line.mid(i, end - i);
    if (word[0] == '\'' || word[0] == '`') {
      spans.push_back({i, static_cast<int>(line.size()) - i, AdjustmentToken::FieldCode});
      return spans;
    }
    if (word[0] == '#') spans.push_back({i, end - i, AdjustmentToken::Option});
    else if (IsKeyword(word.toUpper())) spans.push_back({i, end - i, AdjustmentToken::Keyword});
    else if (IsNumber(word)) spans.push_back({i, end - i, AdjustmentToken::Number});
    i = end;
  }
  return spans;
}

namespace {
QStringList CommandWords(const QString& line) {
  static const QRegularExpression whitespace("\\s+");
  return line.split(whitespace, Qt::SkipEmptyParts);
}

QString CommandVerb(const QString& word) {
  return (word.startsWith('#') ? word.mid(1) : word).toUpper();
}

QString CommandStation(const TraverseData& data, const QString& word) {
  bool ok = false;
  const int id = word.toInt(&ok);
  return ok ? FormatStationLabel(data, id) : word;
}

  struct Guide { const char* verb; const char* title; const char* fields; };
  constexpr Guide kCommandGuide[] = {
      {"IMPORT", "Imported source note", "File path"},
      {"STN", "Declare a leg, side shot or check shot", "Occupied station ID|Sighted point ID"},
      {"F1", "Face 1 observation", "Occupied station ID|Sighted point ID|Set number|Horizontal circle|Slope distance|Zenith"},
      {"F2", "Face 2 observation", "Occupied station ID|Sighted point ID|Set number|Horizontal circle|Slope distance|Zenith"},
      {"BSF1", "Face 1 backsight", "Occupied station ID|Destination leg ID|Set number|Horizontal circle|Slope distance|Zenith"},
      {"BSF2", "Face 2 backsight", "Occupied station ID|Destination leg ID|Set number|Horizontal circle|Slope distance|Zenith"},
      {"DESC", "Field description", "Occupied station ID|Sighted point ID|Description"},
      {"STATION", "Start coordinates", "Station|Easting|Northing|Elevation"},
      {"NAME", "Field station name", "Station ID|Name"},
      {"BEARING", "Start reference bearing", "Degrees clockwise from north"},
      {"ENDPOINT", "Known end coordinates", "Easting|Northing|Elevation"},
      {"LOOP", "Close back to the start", "Setting"},
      {"SCALE", "Ground to grid conversion", "Setting|Factor type"},
      {"ERRORS", "Instrument standard errors", "Angle (arcsec)|Distance constant|Distance (ppm)"},
      {"BS", "Backsight reference", "Occupied station|Destination leg or point|Horizontal circle (degrees)"},
      {"HI", "Instrument height", "Occupied station|Destination leg or point|Height"},
      {"HANG", "Turned horizontal angle", "Backsight|Occupied station|Sighted point|Angle (degrees)"},
      {"HDIST", "Horizontal distance", "Occupied station|Sighted point|Distance"},
      {"SDIST", "Slope distance", "Occupied station|Sighted point|Distance"},
      {"VANG", "Vertical angle", "Occupied station|Sighted point|Angle (degrees)|Angle type"},
      {"HEIGHTS", "Instrument and rod heights", "Occupied station|Sighted point|Instrument height|Rod height"},
      {"PRISM", "Prism correction and standard error", "Occupied station|Sighted point|Constant|Standard error"},
      {"POLE", "Pole centering standard error", "Occupied station|Sighted point|Standard error"},
      {"TSERR", "Instrument errors for this leg", "Occupied station|Sighted point|Angle (arcsec)|Distance constant|Distance (ppm)"},
      {"CTRL", "Network control coordinates", "Station|Easting|Northing"},
      {"ANGLE", "Network angle", "Occupied station|Backsight|Sighted point|Angle (degrees)|Standard error (arcsec)"},
      {"DIST", "Network distance", "From|To|Distance|Standard error"},
      {"AZIMUTH", "Network bearing", "From|To|Azimuth (degrees)|Standard error (arcsec)"},
      {"EDIF", "Elevation difference", "From|To|Rise|Standard error"},
      {"LEVEL", "Level run", "From|To|Rise|Standard error"},
      {"ZENITH", "Network zenith", "From|To|Angle (degrees)|Standard error (arcsec)"},
      {"DIR", "Network direction set", "Set|Occupied station|Sighted point|Direction (degrees)|Standard error (arcsec)"},
  };

struct CommandReading {
  QString title;
  QString details;
};

struct CursorField {
  int start = 0;
  int end = 0;
  QString prefix;
  QStringList before;
  bool available = false;
};

CursorField FieldAtCursor(const QTextCursor& cursor) {
  const QString text = cursor.block().text();
  const int caret = cursor.positionInBlock();
  const auto codeStart = text.indexOf(QRegularExpression("['`]"));
  if (cursor.hasSelection() || text.trimmed().startsWith("//") || (codeStart >= 0 && caret > codeStart)) return {};
  int start = caret, end = caret;
  while (start > 0 && !text[start - 1].isSpace() && text[start - 1] != '#') --start;
  while (end < text.size() && !text[end].isSpace() && (codeStart < 0 || end < codeStart)) ++end;
  QString previous = text.left(start).trimmed();
  if (previous.startsWith('#')) previous = previous.mid(1).trimmed();
  return {start, end, text.mid(start, caret - start), CommandWords(previous), true};
}

struct CommandCandidate { QString token, label; };
struct FieldHelp {
  QString label;
  QVector<CommandCandidate> candidates;
};

FieldHelp HelpForField(const CursorField& field) {
  if (!field.available) return {};
  const auto& before = field.before;
  const int pos = static_cast<int>(before.size());
  FieldHelp help;
  if (pos == 0) {
    help.label = "Command";
    for (const Guide& entry : kCommandGuide)
      help.candidates.push_back({QString::fromLatin1(entry.verb), QString::fromLatin1(entry.title)});
    return help;
  }
  const QString verb = CommandVerb(before.front());
  if ((verb == "LOOP" || verb == "SCALE") && pos == 1)
    return {"Setting", {{"ON", "Enable"}, {"OFF", "Disable"}}};
  if (verb == "SCALE" && pos == 2)
    return {"Optional scale factor", {{"COMBINED", "Grid and elevation"}, {"GRID", "Grid only"}}};
  if (verb == "VANG" && pos == 4)
    return {"Optional angle type", {{"ZENITH", "Measured from straight up"}, {"ELEV", "Measured from horizontal"}}};
  if (verb == "CTRL" && pos >= 4 && pos <= 7) {
    const QVector<CommandCandidate> fixes{{"!", "Hold coordinate fixed"}, {"*", "Leave coordinate free"}};
    if (pos == 4) return {"Optional elevation or easting fix", fixes};
    if (pos == 5) return {"Easting fix with elevation, northing fix without", fixes};
    if (pos == 6) return {"Northing fix with elevation", fixes};
    return {"Elevation fix", fixes};
  }
  if (verb == "STN" && pos == 3)
    return {"Optional shot type", {{"SIDE", "Side shot"}, {"CHECK", "Check shot"}}};
  if (verb == "STN" && before.value(3).compare("CHECK", Qt::CaseInsensitive) == 0) {
    if (pos == 4) return {"Optional known easting", {}};
    if (pos == 5) return {"Known northing", {}};
  }
  if ((verb == "F1" || verb == "F2" || verb == "BSF1" || verb == "BSF2") && pos >= 7) {
    QVector<CommandCandidate> options{{"HT", "Rod height"}, {"PC", "Prism constant"},
                                      {"NOZ", "Ignore the vertical reading"}, {"OFF", "Omit the shot"}};
    for (int i = 7; i < pos; ++i) {
      const QString tag = before[i].toUpper();
      options.erase(std::remove_if(options.begin(), options.end(), [&](const CommandCandidate& candidate) {
        return candidate.token == tag;
      }), options.end());
      if (tag != "HT" && tag != "PC") continue;
      if (++i == pos) return {tag == "HT" ? "Rod height" : "Prism constant", {}};
    }
    return {"Optional shot flag", options};
  }
  for (const Guide& entry : kCommandGuide) {
    if (verb == QLatin1String(entry.verb)) return {QString::fromLatin1(entry.fields).split('|').value(pos - 1), {}};
  }
  return {};
}

QString SuggestedDirective(const QString& error);

QString HoverCard(const QString& title, const QString& value, const QString& detail) {
  const auto safe = [](const QString& text) { return text.toHtmlEscaped(); };
  QString card = "<qt><b>" + safe(title) + "</b>";
  if (!value.isEmpty()) card += "<br><code>" + safe(value) + "</code>";
  if (!detail.isEmpty()) card += "<br>" + safe(detail);
  return card + "</qt>";
}

QString CommandTokenHover(const QString& token, const CursorField& field, const TraverseData& preview, const QString& unit) {
  if (field.before.isEmpty()) {
    const QString verb = CommandVerb(token);
    for (const Guide& entry : kCommandGuide) {
      if (verb != QLatin1String(entry.verb)) continue;
      QString syntax = token.toUpper() + " <" + QString::fromLatin1(entry.fields).replace('|', QString("> <")) + ">";
      QString detail;
      if (verb == "LOOP") syntax = token.toUpper() + " ON|OFF";
      if (verb == "SCALE") syntax = token.toUpper() + " ON|OFF [COMBINED|GRID]";
      if (verb == "CTRL") {
        syntax += " [<E fix> <N fix> or <Z> <E fix> <N fix> <Z fix>]";
        detail = "Use ! to hold a coordinate fixed, * to leave it free, or a positive standard error to weight it.";
      }
      if (verb == "STN") syntax += " [SIDE|CHECK]";
      if (verb == "F1" || verb == "F2" || verb == "BSF1" || verb == "BSF2") {
        syntax += " [HT height] [PC constant] [NOZ] [OFF]";
        detail = "Angles accept decimal degrees or a value like 90d30m0s.";
      }
      return HoverCard(QString::fromLatin1(entry.title), syntax, detail);
    }
    return {};
  }

  const FieldHelp help = HelpForField(field);
  if (help.label.isEmpty()) return {};
  for (const CommandCandidate& choice : help.candidates)
    if (token.compare(choice.token, Qt::CaseInsensitive) == 0) return HoverCard(choice.token, {}, choice.label);

  const QString name = help.label;
  const QString lowered = name.toLower();
  QString detail;
  QString value = token;
  bool numeric = false;
  (void)token.toDouble(&numeric);
  if (lowered.contains("station") || lowered == "sighted point" || lowered == "destination leg or point" ||
      lowered == "destination leg id" || lowered == "from" || lowered == "to" || lowered == "backsight") {
    const QString station = CommandStation(preview, token);
    if (station != token) detail = "Field name: " + station;
    if (lowered == "destination leg id")
      detail += (detail.isEmpty() ? QString() : " · ") + QString("Foresight ID of the leg this backsight belongs to.");
  } else if (lowered.contains("degrees") || name == "Horizontal circle" || name == "Zenith") {
    double degrees = 0.0;
    if (TraverseParseAngle(token.toStdString(), &degrees) && std::isfinite(degrees)) {
      value = QString::number(degrees, 'g', 13) + "°";
      if (degrees >= 0.0 && degrees < 360.0) detail = FormatAngleDisplay(degrees, true);
    }
  } else if (numeric && !unit.isEmpty() && (lowered.contains("height") || lowered.contains("distance") ||
              lowered == "prism constant" || lowered.contains("easting") || lowered.contains("northing") ||
              lowered == "elevation" || lowered == "rise") && !lowered.contains("ppm")) {
    value += " " + unit;
  }
  return HoverCard(name, value, detail);
}

CommandReading ReadCommand(const QString& line, const TraverseData& data, const QString& unit) {
  const QStringList words = CommandWords(line);
  if (words.isEmpty()) return {"Blank line", {}};
  if (words.front().startsWith("//")) return {"Comment", "Notes in this line do not affect the adjustment."};
  const QString verb = CommandVerb(words.front());
  const auto station = [&](int i) { return CommandStation(data, words.value(i)); };
  const auto angle = [&](int i) {
    const QString value = words.value(i);
    bool ok = false;
    const double degrees = value.toDouble(&ok);
    return ok && degrees >= 0.0 && degrees < 360.0 ? FormatAngleDisplay(degrees, true) : value;
  };
  const auto length = [&](int i) { return unit.isEmpty() ? words[i] : words[i] + " " + unit; };
  const bool backsight = verb == "BSF1" || verb == "BSF2";
  if (backsight || verb == "F1" || verb == "F2") {
    const QString face = verb.endsWith('2') ? "Face 2" : "Face 1";
    const QString title = face + (backsight ? " backsight" : " observation");
    if (words.size() < 7) return {title, "Expected: occupied station, destination leg or point, set, horizontal circle, slope distance, zenith."};
    QString route = station(1) + " → " + station(2);
    if (backsight) {
      route.prepend("Leg ");
      const int at = words[1].toInt(), to = words[2].toInt();
      for (std::size_t i = 0; i < data.legs.size(); ++i) {
        const int occupied = i == 0 ? data.startStationId : data.legs[i - 1].stationId;
        if (occupied != at || data.legs[i].stationId != to) continue;
        const int backsightId = TraverseBacksightStation(data, i);
        const QString target = backsightId != 0 ? FormatStationLabel(data, backsightId)
                                               : QString::fromUtf8(data.legs[i].backsightName.c_str());
        if (!target.isEmpty()) route = "Sight " + station(1) + " → " + target;
        break;
      }
    }
    QStringList values{route, "Set " + words[3], "Horizontal circle " + angle(4),
                       "Slope distance " + length(5), "Zenith " + angle(6)};
    for (int i = 7; i < words.size(); ++i) {
      const QString option = words[i].toUpper();
      if (option == "HT" && i + 1 < words.size()) values << "Rod height " + length(++i);
      else if (option == "PC" && i + 1 < words.size()) values << "Prism constant " + length(++i);
      else if (option == "OFF") values << "Omitted";
      else if (option == "NOZ") values << "Vertical reading ignored";
      else break;
    }
    return {title, values.join("  ·  ")};
  }
  if (verb == "STN" && words.size() >= 3) {
    const QString role = words.value(3).toUpper();
    return {role == "SIDE" ? QString("Side shot") : role == "CHECK" ? QString("Check shot") : QString("Traverse leg"),
            "Occupied station " + station(1) + "  ·  Sighted point " + station(2)};
  }
  if (verb == "IMPORT") return {"Imported source", words.mid(1).join(' ')};
  if (verb == "DESC") return {"Field description", words.mid(3).join(' ')};
  for (const Guide& entry : kCommandGuide) {
    if (verb != QLatin1String(entry.verb)) continue;
    const QStringList fields = QString::fromLatin1(entry.fields).split('|');
    QStringList details;
    for (int i = 0; i < fields.size() && i + 1 < words.size(); ++i)
      details << fields[i] + " " + words[i + 1];
    return {QString::fromLatin1(entry.title), details.isEmpty() ? fields.join("  ·  ") : details.join("  ·  ")};
  }
  return {verb, {}};
}

class AdjustmentHighlighter final : public QSyntaxHighlighter {
public:
  explicit AdjustmentHighlighter(QTextDocument* document) : QSyntaxHighlighter(document) {}
  void SetColors(const AdjustmentEditorPalette& palette) {
    m_Palette = palette;
    rehighlight();
  }
protected:
  void highlightBlock(const QString& text) override {
    for (const auto& span : ClassifyAdjustmentLine(text)) {
      QTextCharFormat format;
      switch (span.kind) {
        case AdjustmentToken::Keyword: {
          const QString word = text.mid(span.start, span.length).toUpper();
          format.setForeground(word == "STN" || word == "CTRL" || word == "OFF" || word == "NOZ"
                                   ? m_Palette.option : m_Palette.keyword);
          format.setFontWeight(QFont::DemiBold);
          break;
        }
        case AdjustmentToken::Option: format.setForeground(m_Palette.option); break;
        case AdjustmentToken::Number: format.setForeground(m_Palette.number); break;
        case AdjustmentToken::Comment: format.setForeground(m_Palette.comment); format.setFontItalic(true); break;
        case AdjustmentToken::FieldCode: format.setForeground(m_Palette.fieldCode); break;
      }
      setFormat(span.start, span.length, format);
    }
  }
private:
  AdjustmentEditorPalette m_Palette;
};
}  // namespace

class AdjustmentGutter final : public QWidget {
public:
  explicit AdjustmentGutter(AdjustmentCodeEdit* edit) : QWidget(edit), m_Edit(edit) { setObjectName("adjustmentGutter"); }
  QSize sizeHint() const override { return {m_Edit->GutterWidth(), 0}; }
protected:
  void paintEvent(QPaintEvent* event) override { m_Edit->PaintGutter(event); }
private:
  AdjustmentCodeEdit* m_Edit;
};

AdjustmentCodeEdit::AdjustmentCodeEdit(QWidget* parent) : QPlainTextEdit(parent), m_Gutter(new AdjustmentGutter(this)) {
  setLineWrapMode(QPlainTextEdit::NoWrap);
  QFont mono(QStringLiteral("Cascadia Mono"));
  mono.setStyleHint(QFont::Monospace);
  mono.setPointSizeF(9.5);
  if (!mono.exactMatch()) mono.setFamily(QStringLiteral("Consolas"));
  setFont(mono);
  m_Highlighter = new AdjustmentHighlighter(document());
  connect(this, &QPlainTextEdit::blockCountChanged, this, [this] { UpdateGutterWidth(); });
  connect(this, &QPlainTextEdit::cursorPositionChanged, this, [this] {
    if (m_CommandAids) m_Gutter->update();
  });
  connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect& rect, int dy) {
    if (dy) m_Gutter->scroll(0, dy); else m_Gutter->update(0, rect.y(), m_Gutter->width(), rect.height());
    if (rect.contains(viewport()->rect())) UpdateGutterWidth();
  });
  SetPalette(AdjustmentPalette(true));
  UpdateGutterWidth();
}

void AdjustmentCodeEdit::SetPalette(const AdjustmentEditorPalette& palette) {
  m_Palette = palette;
  const bool dark = palette.background.lightness() < 128;
  // The application stylesheet paints text boxes, so the editor's own colours go through one too.
  auto mix = [](const QColor& from, const QColor& to, float amount) {
    auto blend = [amount](qreal a, qreal b) { return static_cast<float>(a + (b - a) * amount); };
    return QColor::fromRgbF(blend(from.redF(), to.redF()), blend(from.greenF(), to.greenF()), blend(from.blueF(), to.blueF()));
  };
  const QString border = QString(QtNeutral(dark, 5, 4));
  setStyleSheet(QString(
      "QPlainTextEdit { background:%1; color:%2; selection-background-color:%3; selection-color:%2; "
      "border:1px solid %4; border-radius:6px; padding:2px; }"
      "QPlainTextEdit QScrollBar:vertical { background:transparent; width:7px; margin:4px 2px 4px 0; }"
      "QPlainTextEdit QScrollBar::handle:vertical { background:%5; min-height:28px; border-radius:3px; }"
      "QPlainTextEdit QScrollBar::handle:vertical:hover { background:%6; }"
      "QPlainTextEdit QScrollBar::add-line:vertical, QPlainTextEdit QScrollBar::sub-line:vertical, "
      "QPlainTextEdit QScrollBar::add-page:vertical, QPlainTextEdit QScrollBar::sub-page:vertical { background:transparent; height:0; }"
      "QPlainTextEdit QScrollBar:horizontal { background:transparent; height:7px; margin:0 4px 2px 4px; }"
      "QPlainTextEdit QScrollBar::handle:horizontal { background:%5; min-width:28px; border-radius:3px; }"
      "QPlainTextEdit QScrollBar::handle:horizontal:hover { background:%6; }"
      "QPlainTextEdit QScrollBar::add-line:horizontal, QPlainTextEdit QScrollBar::sub-line:horizontal, "
      "QPlainTextEdit QScrollBar::add-page:horizontal, QPlainTextEdit QScrollBar::sub-page:horizontal { background:transparent; width:0; }")
                    .arg(palette.background.name(), palette.text.name(),
                         mix(palette.background, palette.keyword, 0.32f).name(),
                         border, QtScrollThumb(dark, false), QtScrollThumb(dark, true)));
  static_cast<AdjustmentHighlighter*>(m_Highlighter)->SetColors(palette);
  m_Gutter->update();
  viewport()->update();
}

void AdjustmentCodeEdit::SetError(int line, const QString& message) {
  if (line == m_ErrorLine && message == m_ErrorMessage) return;
  m_ErrorLine = line;
  m_ErrorMessage = message;
  m_Gutter->update();
  viewport()->update();
}

void AdjustmentCodeEdit::SetCommandAids(bool enabled) {
  m_CommandAids = enabled;
  if (enabled && !m_Completer) {
    auto* model = new QStandardItemModel(this);
    m_Completer = new QCompleter(model, this);
    m_Completer->setObjectName("adjustmentCommandCompleter");
    m_Completer->setWidget(this);
    m_Completer->setCaseSensitivity(Qt::CaseInsensitive);
    m_Completer->setCompletionRole(Qt::UserRole);
    m_Completer->setMaxVisibleItems(7);
    m_Completer->popup()->setAccessibleName("Command suggestions");
    connect(m_Completer, qOverload<const QModelIndex&>(&QCompleter::activated), this, [this](const QModelIndex& pick) {
      InsertCompletion(pick.data(Qt::UserRole).toString());
    });
  }
  if (!enabled && m_Completer) m_Completer->popup()->hide();
  viewport()->update();
}

void AdjustmentCodeEdit::ShowSuggestions() { CompleteAtCursor(true); }

void AdjustmentCodeEdit::SetHoverContext(const TraverseData& preview, const QString& unit) {
  m_HoverPreview = &preview;
  m_HoverUnit = unit;
}

bool AdjustmentCodeEdit::viewportEvent(QEvent* event) {
  if (m_CommandAids && event->type() == QEvent::ToolTip) {
    if (ShowHoverHelp(static_cast<QHelpEvent*>(event))) return true;
    QToolTip::hideText();
    event->ignore();
    return true;
  }
  return QPlainTextEdit::viewportEvent(event);
}

bool AdjustmentCodeEdit::ShowHoverHelp(QHelpEvent* event) {
  if (!m_HoverPreview || (m_Completer && m_Completer->popup()->isVisible())) return false;
  const QPoint point = event->pos();
  QTextCursor at = cursorForPosition(point);
  const QTextBlock block = at.block();
  const QString text = block.text();
  if (!block.isValid() || text.trimmed().startsWith("//")) return false;
  static const QRegularExpression words("[^\\s'`]+");
  const auto codeStart = text.indexOf(QRegularExpression("['`]"));
  auto tokens = words.globalMatch(text);
  while (tokens.hasNext()) {
    const auto token = tokens.next();
    if (codeStart >= 0 && token.capturedStart() >= codeStart) break;
    at.setPosition(block.position() + static_cast<int>(token.capturedStart()));
    const QRect first = cursorRect(at);
    const CursorField field = FieldAtCursor(at);
    at.setPosition(block.position() + static_cast<int>(token.capturedEnd()));
    const QRect last = cursorRect(at);
    const QRect hit(first.topLeft(), QSize(last.left() - first.left(), first.height()));
    if (!hit.contains(point)) continue;
    const QString card = CommandTokenHover(token.captured(), field, *m_HoverPreview, m_HoverUnit);
    if (card.isEmpty()) return false;
    QToolTip::showText(event->globalPos(), card, viewport(), hit);
    return true;
  }
  return false;
}

void AdjustmentCodeEdit::keyPressEvent(QKeyEvent* event) {
  if (!m_CommandAids || isReadOnly()) {
    QPlainTextEdit::keyPressEvent(event);
    return;
  }
  if (event->key() == Qt::Key_Space && event->modifiers() == Qt::ControlModifier) {
    ShowSuggestions();
    event->accept();
    return;
  }
  if (m_Completer->popup()->isVisible()) {
    switch (event->key()) {
      case Qt::Key_Enter: case Qt::Key_Return: case Qt::Key_Tab: case Qt::Key_Backtab: case Qt::Key_Escape:
        event->ignore();  // The popup owns acceptance and dismissal keys while it is open.
        return;
      default: break;
    }
  }
  const bool editingKey = !event->text().isEmpty() || event->key() == Qt::Key_Backspace || event->key() == Qt::Key_Delete;
  const int oldRevision = document()->revision();
  QPlainTextEdit::keyPressEvent(event);
  if (editingKey && oldRevision != document()->revision() && event->key() != Qt::Key_Return && event->key() != Qt::Key_Enter)
    CompleteAtCursor(false);
  else
    m_Completer->popup()->hide();
}

void AdjustmentCodeEdit::CompleteAtCursor(bool requested) {
  if (!m_CommandAids || !m_Completer || isReadOnly()) return;
  const auto field = FieldAtCursor(textCursor());
  const auto choices = HelpForField(field).candidates;
  auto* model = static_cast<QStandardItemModel*>(m_Completer->model());
  model->clear();
  // Offer commands after a prefix. At a choice position an empty prefix can list the valid options.
  if (!requested && field.before.isEmpty() && field.prefix.isEmpty()) {
    m_Completer->popup()->hide();
    return;
  }
  if (!requested && std::any_of(choices.begin(), choices.end(), [&](const CommandCandidate& choice) {
        return choice.token.compare(field.prefix, Qt::CaseInsensitive) == 0;
      })) {
    m_Completer->popup()->hide();
    return;
  }
  int width = 200;
  for (const CommandCandidate& choice : choices) {
    if (!choice.token.startsWith(field.prefix, Qt::CaseInsensitive)) continue;
    const QString text = choice.token + "  ·  " + choice.label;
    auto* item = new QStandardItem(text);
    item->setData(choice.token, Qt::UserRole);
    model->appendRow(item);
    width = std::max(width, QFontMetrics(m_Completer->popup()->font()).horizontalAdvance(text) + 32);
  }
  m_Completer->setCompletionPrefix(field.prefix);
  if (model->rowCount() == 0 || !m_Completer->setCurrentRow(0)) {
    m_Completer->popup()->hide();
    return;
  }
  QRect place = cursorRect();
  place.setWidth(std::min(width, std::max(200, viewport()->width() - place.left())));
  place.translate(viewport()->mapTo(this, QPoint()));
  m_Completer->complete(place);
  m_Completer->popup()->setCurrentIndex(m_Completer->currentIndex());
}

void AdjustmentCodeEdit::InsertCompletion(const QString& completion) {
  if (completion.isEmpty() || isReadOnly()) return;
  QTextCursor cursor = textCursor();
  const CursorField field = FieldAtCursor(cursor);
  if (!field.available || !completion.startsWith(field.prefix, Qt::CaseInsensitive)) return;
  const auto choices = HelpForField(field).candidates;
  if (std::none_of(choices.begin(), choices.end(), [&](const CommandCandidate& candidate) {
        return candidate.token == completion;
      })) return;
  m_Completer->popup()->hide();
  const QTextBlock block = cursor.block();
  cursor.setPosition(block.position() + field.start);
  cursor.setPosition(block.position() + field.end, QTextCursor::KeepAnchor);
  const bool needsSpace = field.end >= block.text().size() || !block.text()[field.end].isSpace();
  cursor.insertText(needsSpace ? completion + ' ' : completion);
  if (!needsSpace && cursor.positionInBlock() < cursor.block().length() - 1) cursor.movePosition(QTextCursor::Right);
  setTextCursor(cursor);
}

int AdjustmentCodeEdit::GutterWidth() const {
  const int digits = static_cast<int>(QString::number(std::max(1, blockCount())).size());
  return 14 + fontMetrics().horizontalAdvance(QLatin1Char('9')) * digits + 8;
}

QWidget* AdjustmentCodeEdit::Gutter() const { return m_Gutter; }

int AdjustmentCodeEdit::FirstVisibleLine() const { return firstVisibleBlock().blockNumber() + 1; }

void AdjustmentCodeEdit::UpdateGutterWidth() {
  setViewportMargins(GutterWidth(), 0, 0, 0);
  m_Gutter->setGeometry(QRect(contentsRect().left(), contentsRect().top(), GutterWidth(), contentsRect().height()));
}

void AdjustmentCodeEdit::resizeEvent(QResizeEvent* event) {
  QPlainTextEdit::resizeEvent(event);
  UpdateGutterWidth();
}

void AdjustmentCodeEdit::PaintGutter(QPaintEvent* event) {
  QPainter painter(m_Gutter);
  painter.fillRect(event->rect(), m_Palette.gutterBackground);
  QTextBlock block = firstVisibleBlock();
  int top = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
  int bottom = top + qRound(blockBoundingRect(block).height());
  while (block.isValid() && top <= event->rect().bottom()) {
    if (block.isVisible() && bottom >= event->rect().top()) {
      const bool bad = block.blockNumber() + 1 == m_ErrorLine;
      const bool active = m_CommandAids && block == textCursor().block();
      painter.setPen(bad ? m_Palette.error : active ? m_Palette.text : m_Palette.gutterText);
      QFont font = painter.font();
      font.setBold(bad || active);
      painter.setFont(font);
      painter.drawText(0, top, m_Gutter->width() - 8, fontMetrics().height(), Qt::AlignRight | Qt::AlignVCenter,
                       QString::number(block.blockNumber() + 1));
      if (bad) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(m_Palette.error);
        painter.drawEllipse(QPointF(7, top + fontMetrics().height() / 2.0), 3.0, 3.0);
      }
    }
    block = block.next();
    top = bottom;
    bottom = top + qRound(blockBoundingRect(block).height());
  }
}

void AdjustmentCodeEdit::paintEvent(QPaintEvent* event) {
  QPlainTextEdit::paintEvent(event);
  if (m_ErrorLine <= 0) return;
  const QTextBlock block = document()->findBlockByNumber(m_ErrorLine - 1);
  if (!block.isValid()) return;
  QPainter painter(viewport());
  const QRectF rect = blockBoundingGeometry(block).translated(contentOffset());
  QColor tint = m_Palette.error;
  tint.setAlpha(36);
  painter.fillRect(QRectF(0, rect.top(), viewport()->width(), rect.height()), tint);
  const qreal textStart = rect.left() + document()->documentMargin();
  const qreal textEnd = textStart + fontMetrics().horizontalAdvance(block.text());
  const qreal y = rect.top() + fontMetrics().height() - 1;
  painter.setPen(QPen(m_Palette.error, 1.5));
  for (int step = 0; textStart + 4 * step < textEnd; ++step) {  // wavy underline
    const qreal x = textStart + 4 * step;
    painter.drawLine(QPointF(x, y), QPointF(std::min(x + 2, textEnd), y + ((step % 2) ? 1.5 : -0.5)));
  }
  const qreal messageX = textEnd + 20;
  const int room = viewport()->width() - static_cast<int>(messageX) - 6;
  if (!m_CommandAids && room > 60) {
    QFont font = painter.font();
    font.setItalic(true);
    painter.setFont(font);
    painter.drawText(QPointF(messageX, rect.top() + fontMetrics().ascent()),
                     QFontMetrics(font).elidedText(m_ErrorMessage, Qt::ElideRight, room));
  }
}

AdjustmentCommandsPage::AdjustmentCommandsPage(const TraverseData& preview, QWidget* parent)
    : QWidget(parent), m_Preview(preview), m_Edit(new AdjustmentCodeEdit(this)), m_Sections(new QComboBox(this)),
      m_LineTitle(new QLabel(this)), m_LineValues(new QLabel(this)), m_Error(new QLabel(this)),
      m_JumpToError(new QPushButton(this)), m_Fix(new QPushButton(this)), m_Expected(new QLabel(this)),
      m_RebuildTimer(new QTimer(this)) {
  setObjectName("adjustmentCommandsPage");
  m_Edit->SetCommandAids(true);
  m_Edit->SetHoverContext(m_Preview, m_Unit);
  auto* page = new QVBoxLayout(this);
  page->setContentsMargins(0, 0, 0, 0);
  page->setSpacing(6);
  auto* bar = new QHBoxLayout;
  auto* label = new QLabel("Go to", this);
  label->setBuddy(m_Sections);
  m_Sections->setObjectName("adjustmentCommandSections");
  m_Sections->setAccessibleName("Go to command section");
  m_Sections->setToolTip("Jump to the start, an imported file, a leg, a side shot or a control point.");
  m_Sections->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  m_Sections->setMinimumContentsLength(18);
  m_JumpToError->setObjectName("adjustmentCommandJumpToError");
  m_JumpToError->hide();
  m_Fix->setObjectName("adjustmentCommandFix");
  m_Fix->hide();
  auto* suggest = new QPushButton("Suggest", this);
  suggest->setToolTip("See valid commands or options at the cursor (Ctrl+Space).");
  connect(suggest, &QPushButton::clicked, this, [this] {
    m_Edit->setFocus();
    m_Edit->ShowSuggestions();
  });
  bar->addWidget(label);
  bar->addWidget(m_Sections, 1);
  bar->addWidget(suggest);
  bar->addWidget(m_JumpToError);
  bar->addWidget(m_Fix);
  page->addLayout(bar);
  m_Error->setObjectName("adjustmentCommandError");
  m_Error->setTextFormat(Qt::PlainText);
  m_Error->setWordWrap(true);
  m_Error->setTextInteractionFlags(Qt::TextSelectableByMouse);
  m_Error->hide();
  page->addWidget(m_Error);
  page->addWidget(m_Edit, 1);

  auto* reading = new QWidget(this);
  reading->setObjectName("adjustmentCommandReading");
  reading->setAttribute(Qt::WA_StyledBackground);
  auto* details = new QVBoxLayout(reading);
  details->setContentsMargins(10, 6, 10, 7);
  details->setSpacing(3);
  m_LineTitle->setObjectName("adjustmentCommandLineTitle");
  m_LineValues->setObjectName("adjustmentCommandLineValues");
  m_Expected->setObjectName("adjustmentCommandExpected");
  for (QLabel* line : {m_LineTitle, m_LineValues, m_Expected}) {
    line->setTextFormat(Qt::PlainText);
    line->setWordWrap(true);
    line->setTextInteractionFlags(Qt::TextSelectableByMouse);
    details->addWidget(line);
  }
  page->addWidget(reading);

  m_RebuildTimer->setSingleShot(true);
  m_RebuildTimer->setInterval(200);
  connect(m_RebuildTimer, &QTimer::timeout, this, [this] { RebuildSections(); });
  connect(m_Edit, &QPlainTextEdit::textChanged, this, [this] {
    m_Replacement.clear();
    m_Edit->SetError(0, {});
    m_Error->hide();
    m_JumpToError->hide();
    m_Fix->hide();
    m_Sections->setEnabled(false);
    m_RebuildTimer->start();
    DescribeActiveLine();
  });
  connect(m_Edit, &QPlainTextEdit::cursorPositionChanged, this, [this] { DescribeActiveLine(); });
  connect(m_Sections, &QComboBox::activated, this, [this](int index) {
    if (index >= 0 && index < static_cast<int>(m_SectionLines.size())) GoToLine(m_SectionLines[index], true);
  });
  connect(m_JumpToError, &QPushButton::clicked, this, [this] { GoToLine(m_Edit->ErrorLine()); });
  connect(m_Fix, &QPushButton::clicked, this, [this] { ApplySuggestedFix(); });
  RebuildSections();
}

void AdjustmentCommandsPage::GoToLine(int line, bool startSection) {
  if (line <= 0) return;
  const QTextBlock block = m_Edit->document()->findBlockByNumber(line - 1);
  if (!block.isValid()) return;
  m_Edit->setTextCursor(QTextCursor(block));
  if (startSection) m_Edit->verticalScrollBar()->setValue(block.blockNumber());
  else m_Edit->centerCursor();
  m_Edit->setFocus();
}

void AdjustmentCommandsPage::SetValidation(int line, const QString& message) {
  m_Edit->SetError(line, message);
  m_Error->setText(message);
  m_Error->setVisible(!message.isEmpty());
  m_Error->setStyleSheet(QString("color: %1;").arg(m_Edit->Palette().error.name()));
  m_JumpToError->setText(QString("Jump to line %1").arg(line));
  m_JumpToError->setVisible(line > 0);
  m_Replacement = line > 0 ? SuggestedDirective(message) : QString();
  m_DiagnosticRevision = m_Edit->document()->revision();
  m_Fix->setText("Use " + m_Replacement);
  m_Fix->setVisible(!m_Replacement.isEmpty() && !m_Edit->isReadOnly());
  RebuildSections();  // A newly parsed NAME may change the labels.
}

void AdjustmentCommandsPage::ApplySuggestedFix() {
  if (m_Edit->isReadOnly() || m_Replacement.isEmpty() || m_DiagnosticRevision != m_Edit->document()->revision()) return;
  const QTextBlock block = m_Edit->document()->findBlockByNumber(m_Edit->ErrorLine() - 1);
  if (!block.isValid()) return;
  static const QRegularExpression firstWord("^\\s*#?\\s*(\\S+)");
  const auto match = firstWord.match(block.text());
  if (!match.hasMatch()) return;
  QTextCursor edit(block);
  edit.setPosition(block.position() + static_cast<int>(match.capturedStart(1)));
  edit.setPosition(block.position() + static_cast<int>(match.capturedEnd(1)), QTextCursor::KeepAnchor);
  const QString replacement = m_Replacement;  // textChanged clears the diagnostic.
  edit.insertText(replacement);
  m_Edit->setTextCursor(edit);
  m_Edit->setFocus();
}

void AdjustmentCommandsPage::SetUnitLabel(const QString& unit) {
  if (m_Unit == unit) return;
  m_Unit = unit;
  m_Edit->SetHoverContext(m_Preview, m_Unit);
  DescribeActiveLine();
}

void AdjustmentCommandsPage::RebuildSections() {
  m_RebuildTimer->stop();
  m_Sections->clear();
  m_SectionLines.clear();
  const auto add = [&](int line, const QString& title) {
    m_SectionLines.push_back(line);
    m_Sections->addItem(QString("%1  ·  line %2").arg(title).arg(line));
  };
  add(1, "Start of file");
  for (QTextBlock block = m_Edit->document()->begin(); block.isValid(); block = block.next()) {
    const QStringList words = CommandWords(block.text());
    const QString verb = CommandVerb(words.value(0));
    const int line = block.blockNumber() + 1;
    if (line == 1) continue;
    if (verb == "IMPORT") {
      const QString path = words.mid(1).join(' ').remove('"');
      add(line, "Import · " + QFileInfo(path).fileName());
    } else if (verb == "STN" && words.size() >= 3) {
      const QString kind = words.value(3).toUpper();
      const QString type = kind == "SIDE" ? "Side" : kind == "CHECK" ? "Check" : "Leg";
      add(line, type + " " + CommandStation(m_Preview, words[1]) + " → " + CommandStation(m_Preview, words[2]));
    } else if (verb == "CTRL" && words.size() >= 2) {
      add(line, "Control " + CommandStation(m_Preview, words[1]));
    }
  }
  m_Sections->setEnabled(m_SectionLines.size() > 1);
  DescribeActiveLine();
}

void AdjustmentCommandsPage::DescribeActiveLine() {
  const QTextCursor cursor = m_Edit->textCursor();
  const int line = cursor.blockNumber() + 1;
  const CommandReading reading = ReadCommand(cursor.block().text(), m_Preview, m_Unit);
  m_LineTitle->setText(QString("Line %1  ·  %2").arg(line).arg(reading.title));
  m_LineValues->setText(reading.details);
  m_LineValues->setVisible(!reading.details.isEmpty());
  const auto field = FieldAtCursor(cursor);
  const auto help = HelpForField(field);
  QString hint;
  if (!help.label.isEmpty()) {
    hint = (field.start == field.end && !field.before.isEmpty() ? "Next field: " : "At cursor: ") + help.label;
    if (!field.before.isEmpty() && !help.candidates.isEmpty()) {
      QStringList options;
      for (const auto& choice : help.candidates) options << choice.token;
      hint += "  ·  " + options.join(", ");
    }
  }
  m_Expected->setText(hint);
  m_Expected->setVisible(!hint.isEmpty());
  if (m_Sections->isEnabled()) {
    const auto section = std::upper_bound(m_SectionLines.begin(), m_SectionLines.end(), line);
    m_Sections->setCurrentIndex(static_cast<int>(section - m_SectionLines.begin()) - 1);
  }
  QTextEdit::ExtraSelection current;
  current.cursor = cursor;
  current.cursor.clearSelection();
  QColor fill = m_Edit->Palette().keyword;
  fill.setAlpha(25);
  current.format.setBackground(fill);
  current.format.setProperty(QTextFormat::FullWidthSelection, true);
  m_Edit->setExtraSelections({current});
}

namespace {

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

void CopySetSourceLinesHelper(std::vector<TraverseMeasSet>& dst, const std::vector<TraverseMeasSet>& src) {
  for (TraverseMeasSet& d : dst) {
    for (const TraverseMeasSet& s : src) {
      if (s.setNo != d.setNo) continue;
      d.sourceFileIndex = s.sourceFileIndex;
      if (d.hasF1 && s.hasF1 && d.f1SourceLine == 0) d.f1SourceLine = s.f1SourceLine;
      if (d.hasF2 && s.hasF2 && d.f2SourceLine == 0) d.f2SourceLine = s.f2SourceLine;
      break;
    }
  }
}

}  // namespace

QSyntaxHighlighter* CreateAdjustmentReportHighlighter(QTextDocument* document) {
  return new AdjustmentReportHighlighter(document);
}

namespace {
QString SuggestedDirective(const QString& error) {
  static const QRegularExpression unknown(R"(unknown directive\s+[\"']([^\"']+)[\"'])",
                                           QRegularExpression::CaseInsensitiveOption);
  const auto match = unknown.match(error);
  if (!match.hasMatch()) return {};
  const QString typed = match.captured(1).toUpper();
  if (typed.size() > 10) return {};
  QString best;
  int bestDistance = std::numeric_limits<int>::max();
  for (const Guide& entry : kCommandGuide) {
    const QString command = QString::fromLatin1(entry.verb);
    int distance = DirectiveEditDistance(typed, command);
    if (distance == 2 && typed.size() == command.size()) {
      QString swapped = typed;
      for (int i = 1; i < swapped.size(); ++i) {
        const QChar left = swapped[i - 1], right = swapped[i];
        swapped[i - 1] = right;
        swapped[i] = left;
        if (swapped == command) { distance = 1; break; }
        swapped[i - 1] = left;
        swapped[i] = right;
      }
    }
    if (distance < bestDistance) { bestDistance = distance; best = command; }
    else if (distance == bestDistance) best.clear();
  }
  const int limit = typed.size() >= 6 ? 2 : 1;
  return bestDistance <= limit ? best : QString();
}
}  // namespace

QString AddAdjustmentDirectiveSuggestion(const QString& error) {
  const QString suggestion = SuggestedDirective(error);
  return suggestion.isEmpty() ? error : error + "\nDid you mean " + suggestion + "?";
}

int FindTraverseScaleLine(const QStringList& lines) {
  for (int i = 0; i < lines.size(); ++i) {
    QString text = lines[i].trimmed();
    if (text.startsWith('#')) text = text.mid(1).trimmed();
    if (text.section(QRegularExpression("\\s+"), 0, 0).compare("SCALE", Qt::CaseInsensitive) == 0) return i;
  }
  return -1;
}

int TraverseScaleInsertLine(const QStringList& lines) {
  int after = -1;
  for (int i = 0; i < lines.size(); ++i) {
    QString text = lines[i].trimmed();
    if (text.startsWith('#')) text = text.mid(1).trimmed();
    const QString word = text.section(QRegularExpression("\\s+"), 0, 0).toUpper();
    if (word == "STATION" || word == "BEARING" || word == "ENDPOINT" || word == "LOOP" || word == "ERRORS") after = i;
  }
  return after + 1;
}

void KeepTraverseMetadataFromPrevious(TraverseData& now, const TraverseData& was) {
  now.importedFiles = was.importedFiles;
  now.rawSourceFiles = was.rawSourceFiles;
  now.applyCurvRefCorr = was.applyCurvRefCorr;
  now.refractionCoeff = was.refractionCoeff;
  now.metersPerUnit = was.metersPerUnit;
  now.importedFromMetric = was.importedFromMetric;
  now.useFace1Face2 = was.useFace1Face2;
  now.gpsVectors = was.gpsVectors;
  now.gpsOriginLatDeg = was.gpsOriginLatDeg;
  now.gpsOriginLonDeg = was.gpsOriginLonDeg;
  now.hasGpsOrigin = was.hasGpsOrigin;
  for (TraverseLeg& leg : now.legs) {
    for (const TraverseLeg& prev : was.legs) {
      if (prev.stationId != leg.stationId) continue;
      if (leg.backsightStationId == 0) leg.backsightStationId = prev.backsightStationId;
      if (leg.backsightName.empty()) leg.backsightName = prev.backsightName;
      CopySetSourceLinesHelper(leg.rawSets, prev.rawSets);
      CopySetSourceLinesHelper(leg.backsightRawSets, prev.backsightRawSets);
      break;
    }
  }
  for (TraverseSideShot& ss : now.sideShots) {
    for (const TraverseSideShot& prev : was.sideShots) {
      if (prev.stationId != ss.stationId || prev.atStationId != ss.atStationId) continue;
      CopySetSourceLinesHelper(ss.rawSets, prev.rawSets);
      break;
    }
  }
}

QString CanonicalTraverseBaseName(const TraverseData& td, int stationId, const QString& fallback) {
  const std::string* named = TraverseStationName(td, stationId);
  QString raw = (named && !named->empty()) ? QString::fromUtf8(named->c_str()) : fallback;
  const qsizetype dot = raw.lastIndexOf('.');
  if (dot > 0 && dot + 1 < raw.size()) {
    bool allDigits = true;
    for (qsizetype i = dot + 1; i < raw.size(); ++i)
      if (!raw[i].isDigit()) { allDigits = false; break; }
    if (allDigits) raw = raw.left(dot);
  }
  return raw;
}

QString FormatTableNumber(double value, int prec) {
  if (std::abs(value) < 1e-13) value = 0.0;
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.*f", prec, value);
  return QString::fromLatin1(buf);
}

QString FormatRawNumber(double value, int prec) {
  if (std::abs(value) < 1e-13) value = 0.0;
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.*f", prec, value);
  if (std::abs(std::strtod(buf, nullptr) - value) <= 1e-12) return QString::fromLatin1(buf);
  const auto full = std::to_chars(buf, buf + sizeof(buf), value);
  return QString::fromLatin1(buf, static_cast<int>(full.ptr - buf));
}

QString FormatStationLabel(const TraverseData& td, int id) {
  const std::string* name = TraverseStationName(td, id);
  if (name && !name->empty()) return QString::fromUtf8(name->c_str());
  return QString::number(id);
}

QString FormatAngleDisplay(double deg, bool useDms) {
  if (!useDms) return FormatRawNumber(deg, 6);
  return QString::fromUtf8(TraverseFormatBearing(deg).c_str());
}

void AdjustmentWindow::RefreshRawSourceView() {
  if (!m_RawSourceSelector || !m_RawSourceView) return;
  const int prev = m_RawSourceSelector->currentIndex();
  m_RawSourceSelector->blockSignals(true);
  m_RawSourceSelector->clear();
  for (const TraverseData::RawSourceFile& src : m_Data.rawSourceFiles) {
    const QString name = QFileInfo(QString::fromUtf8(src.path.c_str())).fileName();
    const int lines = static_cast<int>(std::count(src.content.begin(), src.content.end(), '\n')) + (src.content.empty() ? 0 : 1);
    const QString label = QString("%1 (%2 \u00B7 %3 lines)")
                              .arg(name.isEmpty() ? QStringLiteral("raw") : name,
                                   QString::fromUtf8(src.format.c_str()),
                                   QString::number(lines));
    m_RawSourceSelector->addItem(label);
    m_RawSourceSelector->setItemData(m_RawSourceSelector->count() - 1, QString::fromUtf8(src.path.c_str()), Qt::ToolTipRole);
  }
  const int targetIdx = (prev >= 0 && prev < m_RawSourceSelector->count()) ? prev : (m_RawSourceSelector->count() - 1);
  if (targetIdx >= 0) m_RawSourceSelector->setCurrentIndex(targetIdx);
  m_RawSourceSelector->blockSignals(false);
  if (targetIdx >= 0 && static_cast<std::size_t>(targetIdx) < m_Data.rawSourceFiles.size()) {
    m_RawSourceView->setPlainText(QString::fromUtf8(m_Data.rawSourceFiles[static_cast<std::size_t>(targetIdx)].content.c_str()));
  } else {
    m_RawSourceView->setPlainText("// Import a raw file (.fbk, .rw5, .jxl, .dat) to inspect its verbatim contents here.");
  }
  if (m_ViewRawSourceAction) m_ViewRawSourceAction->setEnabled(!m_Data.rawSourceFiles.empty());
}

void AdjustmentWindow::JumpToRawSourceLine(int line, int fileIndex) {
  if (!m_RawSourcePage || !m_RawSourceView || !m_WorkspaceTabs) return;
  if (m_Data.rawSourceFiles.empty()) {
    statusBar()->showMessage("No raw source file attached to this session.");
    return;
  }
  if (fileIndex < 0 && m_Data.rawSourceFiles.size() == 1) fileIndex = 0;
  if (line <= 0 || fileIndex < 0 || static_cast<std::size_t>(fileIndex) >= m_Data.rawSourceFiles.size()) {
    statusBar()->showMessage("This shot has no exact raw source location. Browse its file in Raw source.");
    m_WorkspaceTabs->setCurrentWidget(m_RawSourcePage);
    return;
  }
  m_RawSourceSelector->setCurrentIndex(fileIndex);
  m_WorkspaceTabs->setCurrentWidget(m_RawSourcePage);
  const QTextBlock block = m_RawSourceView->document()->findBlockByNumber(line - 1);
  if (!block.isValid()) return;
  QTextCursor cursor(block);
  cursor.select(QTextCursor::LineUnderCursor);
  m_RawSourceView->setTextCursor(cursor);
  m_RawSourceView->centerCursor();
  m_RawSourceView->setFocus();
}

void AdjustmentWindow::RefreshLegReductions() {
  if (!m_LegReductionTable) return;
  const bool useDms = !m_AngleFormat || m_AngleFormat->currentIndex() == 0;
  const bool dark = !qApp->property("cadLightTheme").toBool();
  const QColor warnColor(QtAccentFor(dark).warn);
  QFont monoFont(QStringLiteral("Cascadia Mono"));
  monoFont.setStyleHint(QFont::Monospace);
  monoFont.setPointSizeF(8.8);
  if (!monoFont.exactMatch()) monoFont.setFamily(QStringLiteral("Consolas"));
  m_LegReductionTable->setRowCount(static_cast<int>(m_PreviewData.legs.size()));
  for (std::size_t li = 0; li < m_PreviewData.legs.size(); ++li) {
    const TraverseLeg& leg = m_PreviewData.legs[li];
    const int atId = (li == 0) ? m_PreviewData.startStationId : m_PreviewData.legs[li - 1].stationId;
    const TraverseLegDiagnostics diag = ComputeLegDiagnostics(leg);
    const QString legName = FormatStationLabel(m_PreviewData, atId) + " \u2192 " + FormatStationLabel(m_PreviewData, leg.stationId);
    QString activeStr = QString("%1 F1, %2 F2").arg(diag.activeF1).arg(diag.activeF2);
    if (diag.disabledCount > 0) activeStr += QString(" (%1 off)").arg(diag.disabledCount);
    const int bsActive = diag.activeBsF1 + diag.activeBsF2;
    QString bsStr = bsActive > 0 ? QString::number(bsActive) : QStringLiteral("--");
    if (diag.disabledBsCount > 0) bsStr += QString(" (%1 off)").arg(diag.disabledBsCount);
    const QString bsCirc = leg.hasBacksightCircle ? FormatAngleDisplay(leg.backsightCircleDeg, useDms) : QStringLiteral("--");
    const QString hzStr = leg.hasHorizAngle ? FormatAngleDisplay(leg.horizAngleDeg, useDms) : QStringLiteral("--");
    QString distStr = QStringLiteral("--");
    if (leg.hasSlopeDist) distStr = FormatTableNumber(leg.slopeDist, 4) + " SD";
    else if (leg.hasHorizDist) distStr = FormatTableNumber(leg.horizDist, 4) + " HD";
    const QString vaStr = leg.hasVertAngle ? FormatAngleDisplay(leg.vertAngleDeg, useDms) : QStringLiteral("--");
    QStringList hParts;
    if (leg.hasInstrumentHeight) hParts << ("HI " + FormatTableNumber(leg.instrumentHeight, 3));
    if (leg.hasTargetHeight) hParts << (QString("HT %1%2").arg(FormatTableNumber(leg.targetHeight, 3), diag.targetHeightVaries ? "*" : ""));
    if (leg.hasPrismConstant) hParts << (QString("PC %1%2").arg(FormatTableNumber(leg.prismConstant, 4), diag.prismConstantVaries ? "*" : ""));
    const QString heightsStr = hParts.isEmpty() ? QStringLiteral("--") : hParts.join("  ");
    QStringList spreadParts;
    bool spreadWarn = false;
    if (diag.hasHzSpread) {
      spreadParts << QString("Hz %1\"").arg(FormatTableNumber(diag.maxHzSpreadSec, 1));
      if (diag.maxHzSpreadSec > 10.0) spreadWarn = true;
    }
    if (diag.hasVaSpread) {
      spreadParts << QString("V %1\"").arg(FormatTableNumber(diag.maxVaSpreadSec, 1));
      if (diag.maxVaSpreadSec > 15.0) spreadWarn = true;
    }
    if (diag.hasSdSpread) {
      spreadParts << QString("SD %1").arg(FormatTableNumber(diag.maxSdSpread, 4));
      if (diag.maxSdSpread > 0.02) spreadWarn = true;
    }
    const QString spreadStr = spreadParts.isEmpty() ? QStringLiteral("--") : spreadParts.join("  ");
    const QStringList cells = {legName, activeStr, bsStr, hzStr, distStr, vaStr, heightsStr, spreadStr};
    for (int col = 0; col < cells.size(); ++col) {
      auto* item = new QTableWidgetItem(cells[col]);
      if (col == 2) item->setToolTip("BS circle: " + bsCirc);
      if (col >= 3 && col <= 5) {
        item->setFont(monoFont);
        item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
      } else if (col == 1 || col == 2) {
        item->setTextAlignment(Qt::AlignCenter);
      }
      if ((col == 6 && (diag.targetHeightVaries || diag.prismConstantVaries)) || (col == 7 && spreadWarn))
        item->setForeground(warnColor);
      m_LegReductionTable->setItem(static_cast<int>(li), col, item);
    }
  }
}

// Dockable Field Review panel (issue #1860 Slice 4).
#include "EditorViewport.hpp"
#include "EditorWindow.hpp"
#include "QtTheme.hpp"

#include <GoSurvey/Survey/FieldReview.hpp>

#include <QCheckBox>
#include <QComboBox>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMap>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <memory>

namespace f2f = GoSurvey::Survey::f2f;

namespace {

QString Utf8(const std::string& s) { return QString::fromUtf8(s.c_str()); }
std::string ToUtf8(const QString& s) { return s.toUtf8().toStdString(); }

QString LinearUnitSuffix(int drawingInsUnits) {
  switch (drawingInsUnits) {
  case 1: return " in";
  case 4: return " mm";
  case 5: return " cm";
  case 6: return " m";
  default: return " ft";
  }
}

QColor CategoryTint(f2f::ReviewIssueKind kind, bool dark) {
  switch (kind) {
  case f2f::ReviewIssueKind::UnknownCode: return QColor(dark ? "#fb923c" : "#c2410c");
  case f2f::ReviewIssueKind::RodHeightBust: return QColor(dark ? "#f87171" : "#b91c1c");
  case f2f::ReviewIssueKind::ZigZag: return QColor(dark ? "#facc15" : "#a16207");
  case f2f::ReviewIssueKind::CrossingBreaklines: return QColor(dark ? "#e879f9" : "#a21caf");
  case f2f::ReviewIssueKind::SurfaceSpike: return QColor(dark ? "#fb7185" : "#be123c");
  case f2f::ReviewIssueKind::OpenBegin: return QColor(dark ? "#38bdf8" : "#0369a1");
  case f2f::ReviewIssueKind::DuplicatePoint: return QColor(dark ? "#a78bfa" : "#6d28d9");
  case f2f::ReviewIssueKind::AutoMappedCode: return QColor(dark ? "#34d399" : "#047857");
  case f2f::ReviewIssueKind::FittedArc: return QColor(dark ? "#2dd4bf" : "#0f766e");
  case f2f::ReviewIssueKind::SquaredBuilding: return QColor(dark ? "#60a5fa" : "#1d4ed8");
  case f2f::ReviewIssueKind::OutOfSquareCorner: return QColor(dark ? "#fbbf24" : "#b45309");
  case f2f::ReviewIssueKind::UtilityInvertAboveRim: return QColor(dark ? "#f87171" : "#dc2626");
  case f2f::ReviewIssueKind::UtilityPipeSlope: return QColor(dark ? "#f59e0b" : "#b45309");
  }
  return QColor(QtNeutral(dark, 15));
}

QColor ResolveSwatchColor(const std::string& rawColor, bool dark) {
  const QString c = Utf8(rawColor).trimmed();
  if (c.isEmpty() || c.compare("ByLayer", Qt::CaseInsensitive) == 0 ||
      c.compare("ByBlock", Qt::CaseInsensitive) == 0) {
    return QColor(dark ? "#94a3b8" : "#64748b");
  }
  if (c.compare("Red", Qt::CaseInsensitive) == 0) return QColor("#ef4444");
  if (c.compare("Yellow", Qt::CaseInsensitive) == 0) return QColor("#eab308");
  if (c.compare("Green", Qt::CaseInsensitive) == 0) return QColor("#22c55e");
  if (c.compare("Cyan", Qt::CaseInsensitive) == 0) return QColor("#06b6d4");
  if (c.compare("Blue", Qt::CaseInsensitive) == 0) return QColor("#3b82f6");
  if (c.compare("Magenta", Qt::CaseInsensitive) == 0) return QColor("#d946ef");
  if (c.compare("Orange", Qt::CaseInsensitive) == 0) return QColor("#f97316");
  if (c.compare("Gray", Qt::CaseInsensitive) == 0 || c.compare("Grey", Qt::CaseInsensitive) == 0)
    return QColor("#9ca3af");
  if (c.compare("White", Qt::CaseInsensitive) == 0) return QColor(dark ? "#e2e8f0" : "#475569");
  if (c.compare("Black", Qt::CaseInsensitive) == 0) return QColor(dark ? "#94a3b8" : "#1e293b");
  const QColor parsed(c);
  return parsed.isValid() ? parsed : QColor(dark ? "#94a3b8" : "#64748b");
}

QIcon MakeColorDotIcon(const QColor& color) {
  QPixmap pm(12, 12);
  pm.fill(Qt::transparent);
  QPainter p(&pm);
  p.setRenderHint(QPainter::Antialiasing, true);
  p.setPen(QPen(color.darker(145), 1.0));
  p.setBrush(color);
  p.drawEllipse(QRectF(1.5, 1.5, 9.0, 9.0));
  return QIcon(pm);
}

bool RawCodeMatchesLibrary(const std::string& raw, const f2f::FieldCodeLibrary& library) {
  const QString trimmed = Utf8(raw).trimmed();
  if (trimmed.isEmpty()) return true;
  const auto actions = f2f::ParseFieldRawDescription(raw, library);
  if (actions.empty()) return false;
  for (const auto& act : actions) {
    if (!library.Find(act.code)) {
      const auto* alias = library.FindAlias(act.code);
      if (!alias || !library.Find(alias->toCode)) return false;
    }
  }
  return true;
}

}  // namespace

void EditorWindow::ShowFieldReviewDock() {
  auto* dock = findChild<QDockWidget*>("fieldReviewDock");
  const bool newDock = (dock == nullptr);
  const bool wasVisible = (dock != nullptr && dock->isVisible());
  if (newDock) {
    dock = new QDockWidget("Field Review", this);
    dock->setObjectName("fieldReviewDock");
    dock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
  }

  const bool dark = palette().color(QPalette::Window).lightness() < 128;
  const QString unitSuffix = LinearUnitSuffix(m_State.drawing.drawingInsUnits);

  auto* content = new QWidget(dock);
  content->setObjectName("fieldReviewPanel");

  const QString okBg = dark ? "rgba(62, 166, 102, 42)" : "rgba(31, 116, 64, 24)";
  const QString okFg = dark ? "#8fdba9" : "#1f7440";
  const QString okBorder = dark ? "rgba(143, 219, 169, 90)" : "rgba(31, 116, 64, 90)";
  const QString warnBg = dark ? "rgba(242, 155, 68, 38)" : "rgba(157, 84, 7, 22)";
  const QString warnBorder = dark ? "rgba(242, 155, 68, 110)" : "rgba(157, 84, 7, 90)";

  content->setStyleSheet(
      QtApplyTheme(QStringLiteral(R"(
        QWidget#fieldReviewPanel { background:@n2/2@; color:@n18@; }
        QFrame[frCard="true"] {
          background:@n3/1@;
          border:1px solid @n6/4@;
          border-radius:8px;
        }
        QFrame[frDivider="true"] { background:@n5/4@; max-height:1px; min-height:1px; border:0; }
        QLabel[frMuted="true"] { color:@n12@; font-size:11px; }
        QLabel[frTitle="true"] { color:@n19@; font-size:12.5px; font-weight:600; }
        QLabel[frReason="true"] { color:@n15@; font-size:11.5px; }
        QLabel[frBadge="true"] {
          background:@n4/2@;
          border:1px solid @n6/4@;
          border-radius:9px;
          padding:1px 8px;
          font-size:10.5px;
          font-weight:600;
        }
        QTreeWidget#fieldReviewTree {
          background:@n2/1@;
          alternate-background-color:@n3/2@;
          color:@n18@;
          border:1px solid @n6/4@;
          border-radius:7px;
          outline:0;
        }
        QTreeWidget#fieldReviewTree::item {
          padding:3px 6px;
          min-height:24px;
        }
        QTreeWidget#fieldReviewTree::item:selected {
          background:@selection@;
          color:@onTint@;
        }
        QListWidget#fieldReviewCandidates, QListWidget#fieldReviewResolutions, QListWidget#fieldReviewAliasesList {
          background:@n2/1@;
          color:@n18@;
          border:1px solid @n6/4@;
          border-radius:6px;
          padding:2px;
          outline:0;
          font-size:11.5px;
        }
        QListWidget#fieldReviewCandidates::item, QListWidget#fieldReviewResolutions::item,
        QListWidget#fieldReviewAliasesList::item {
          padding:4px 6px;
          border-radius:4px;
        }
        QListWidget#fieldReviewCandidates::item:hover, QListWidget#fieldReviewResolutions::item:hover,
        QListWidget#fieldReviewAliasesList::item:hover {
          background:@n4/2@;
        }
        QListWidget#fieldReviewCandidates::item:selected, QListWidget#fieldReviewResolutions::item:selected,
        QListWidget#fieldReviewAliasesList::item:selected {
          background:@selection@;
          color:@onTint@;
        }
        QScrollArea#fieldReviewFixScroll {
          background:transparent;
          border:0;
        }
      )"),
                   dark) +
      QString(
          "QLabel[frStatus=\"ok\"] { background:%1; color:%2; border:1px solid %3; border-radius:10px; padding:2px 10px; font-size:11px; font-weight:600; }"
          "QLabel[frStatus=\"warn\"] { background:%4; color:%5; border:1px solid %6; border-radius:10px; padding:2px 10px; font-size:11px; font-weight:600; }")
          .arg(okBg, okFg, okBorder, warnBg, QString::fromLatin1(QtAccentFor(dark).link), warnBorder));

  auto* root = new QVBoxLayout(content);
  root->setContentsMargins(10, 10, 10, 10);
  root->setSpacing(8);

  // =========================================================================
  // Top Bar: Status pill + Prev / Next stepping + Auto-zoom + Drawers + Rescan
  // =========================================================================
  auto* topRow = new QHBoxLayout;
  topRow->setSpacing(6);
  auto* summaryPill = new QLabel("Scanning…", content);
  summaryPill->setObjectName("fieldReviewSummary");

  auto* prevBtn = new QPushButton(QString::fromUtf8("◀"), content);
  prevBtn->setObjectName("fieldReviewPrev");
  prevBtn->setToolTip("Previous issue (auto-zooms)");
  prevBtn->setFixedWidth(28);
  prevBtn->setStyleSheet("padding:0;");

  auto* nextBtn = new QPushButton(QString::fromUtf8("▶"), content);
  nextBtn->setObjectName("fieldReviewNext");
  nextBtn->setToolTip("Next issue (auto-zooms)");
  nextBtn->setFixedWidth(28);
  nextBtn->setStyleSheet("padding:0;");

  auto* autoZoomCheck = new QCheckBox("Auto-zoom", content);
  autoZoomCheck->setObjectName("fieldReviewAutoZoom");
  autoZoomCheck->setToolTip("Auto-zoom viewport when selecting an issue");
  autoZoomCheck->setChecked(true);

  auto* aliasesToggle = new QPushButton("Fixes", content);
  aliasesToggle->setObjectName("fieldReviewAliasesToggle");
  aliasesToggle->setCheckable(true);
  aliasesToggle->setToolTip("Review or delete remembered typo-to-code mappings");

  auto* threshToggle = new QPushButton("Thresholds", content);
  threshToggle->setObjectName("fieldReviewThresholdsToggle");
  threshToggle->setCheckable(true);

  auto* rescanBtn = new QPushButton("Rescan", content);
  rescanBtn->setObjectName("fieldReviewRescan");

  topRow->addWidget(summaryPill);
  topRow->addWidget(prevBtn);
  topRow->addWidget(nextBtn);
  topRow->addSpacing(4);
  topRow->addWidget(autoZoomCheck);
  topRow->addStretch();
  topRow->addWidget(aliasesToggle);
  topRow->addWidget(threshToggle);
  topRow->addWidget(rescanBtn);
  root->addLayout(topRow);

  // =========================================================================
  // Collapsible Remembered Typo Fixes Card (issue #1862)
  // =========================================================================
  auto* aliasesCard = new QFrame(content);
  aliasesCard->setObjectName("fieldReviewAliasesPanel");
  aliasesCard->setProperty("frCard", true);
  aliasesCard->setVisible(false);
  auto* aliasesLay = new QVBoxLayout(aliasesCard);
  aliasesLay->setContentsMargins(10, 8, 10, 8);
  aliasesLay->setSpacing(6);
  auto* aliasesHeader = new QLabel("Remembered typo fixes (applied automatically on import)", aliasesCard);
  aliasesHeader->setProperty("frMuted", true);
  aliasesHeader->setWordWrap(true);
  aliasesLay->addWidget(aliasesHeader);
  auto* aliasesBodyRow = new QHBoxLayout;
  aliasesBodyRow->setSpacing(8);
  auto* aliasesList = new QListWidget(aliasesCard);
  aliasesList->setObjectName("fieldReviewAliasesList");
  aliasesList->setMaximumHeight(92);
  auto* removeAliasBtn = new QPushButton("Delete mapping", aliasesCard);
  removeAliasBtn->setObjectName("fieldReviewRemoveAlias");
  removeAliasBtn->setEnabled(false);
  aliasesBodyRow->addWidget(aliasesList, 1);
  aliasesBodyRow->addWidget(removeAliasBtn, 0, Qt::AlignTop);
  aliasesLay->addLayout(aliasesBodyRow);
  root->addWidget(aliasesCard);
  connect(aliasesToggle, &QPushButton::toggled, content, [aliasesCard, threshToggle](bool on) {
    aliasesCard->setVisible(on);
    if (on && threshToggle->isChecked()) threshToggle->setChecked(false);
  });

  // =========================================================================
  // Collapsible Thresholds Card (compact two-column grid so Apply/Reset never clip)
  // =========================================================================
  auto* threshCard = new QFrame(content);
  threshCard->setObjectName("fieldReviewThresholdsPanel");
  threshCard->setProperty("frCard", true);
  threshCard->setVisible(false);
  auto* threshWrap = new QVBoxLayout(threshCard);
  threshWrap->setContentsMargins(12, 10, 12, 10);
  threshWrap->setSpacing(8);

  auto* threshGrid = new QGridLayout;
  threshGrid->setContentsMargins(0, 0, 0, 0);
  threshGrid->setHorizontalSpacing(12);
  threshGrid->setVerticalSpacing(6);

  auto makeSpin = [&](double minV, double maxV, int decimals, double step, const QString& suffix) {
    auto* s = new QDoubleSpinBox(threshCard);
    s->setRange(minV, maxV);
    s->setDecimals(decimals);
    s->setSingleStep(step);
    s->setSuffix(suffix);
    return s;
  };
  auto* rodSpin = makeSpin(0.0, 500.0, 2, 0.5, unitSuffix);
  auto* zigSpin = makeSpin(45.0, 179.0, 1, 5.0, QString::fromUtf8(" °"));
  auto* xingSpin = makeSpin(0.0, 100.0, 3, 0.05, unitSuffix);
  auto* dupSpin = makeSpin(0.0, 50.0, 3, 0.01, unitSuffix);
  auto* spikeGradeSpin = makeSpin(10.0, 2000.0, 0, 10.0, " %");
  auto* spikeRatioSpin = makeSpin(1.5, 20.0, 1, 0.5, "x");
  auto* arcTolSpin = makeSpin(0.0001, 1000.0, 4, 0.01, unitSuffix);
  arcTolSpin->setObjectName("fieldReviewArcTolerance");
  arcTolSpin->setToolTip("How far a shot may be from the circle to be drawn as an arc without PC/PT.\n"
                         "Codes set to Soft edge allow 3 times this.");
  auto* arcMinSpin = makeSpin(0.0, 1.0e6, 2, 1.0, unitSuffix);
  auto* arcMaxSpin = makeSpin(0.0, 1.0e8, 2, 100.0, unitSuffix);
  auto* bldgAngleSpin = makeSpin(0.0, 20.0, 1, 0.5, QString::fromUtf8(" °"));
  bldgAngleSpin->setObjectName("fieldReviewBuildingSquareAngle");
  bldgAngleSpin->setToolTip("Building corners within this many degrees of 90° are squared by least squares.");
  auto* bldgMoveSpin = makeSpin(0.0, 100.0, 3, 0.05, unitSuffix);
  bldgMoveSpin->setObjectName("fieldReviewBuildingSquareMaxMove");
  bldgMoveSpin->setToolTip("Maximum plan distance a building corner may move during squaring; corners exceeding this are flagged.");

  auto addThreshField = [&](int row, int colPair, const QString& label, QDoubleSpinBox* spin) {
    auto* lbl = new QLabel(label, threshCard);
    lbl->setProperty("frMuted", true);
    threshGrid->addWidget(lbl, row, colPair * 2);
    threshGrid->addWidget(spin, row, colPair * 2 + 1);
  };
  addThreshField(0, 0, "Rod-height jump", rodSpin);
  addThreshField(1, 0, "Zig-zag angle", zigSpin);
  addThreshField(2, 0, "Crossing ΔZ", xingSpin);
  addThreshField(3, 0, "Duplicate tol", dupSpin);
  addThreshField(4, 0, "Spike min grade", spikeGradeSpin);
  addThreshField(5, 0, "Spike ratio", spikeRatioSpin);

  addThreshField(0, 1, "Arc tolerance", arcTolSpin);
  addThreshField(1, 1, "Smallest arc rad", arcMinSpin);
  addThreshField(2, 1, "Largest arc rad", arcMaxSpin);
  addThreshField(3, 1, "Square angle tol", bldgAngleSpin);
  addThreshField(4, 1, "Square max move", bldgMoveSpin);

  threshGrid->setColumnStretch(1, 1);
  threshGrid->setColumnStretch(3, 1);
  threshWrap->addLayout(threshGrid);

  auto* threshBtnRow = new QHBoxLayout;
  threshBtnRow->setSpacing(6);
  auto* applyThreshBtn = new QPushButton("Apply", threshCard);
  applyThreshBtn->setObjectName("fieldReviewApplyThresholds");
  applyThreshBtn->setProperty("primaryAction", true);
  auto* resetThreshBtn = new QPushButton("Reset defaults", threshCard);
  resetThreshBtn->setObjectName("fieldReviewResetThresholds");
  threshBtnRow->addWidget(applyThreshBtn);
  threshBtnRow->addWidget(resetThreshBtn);
  threshBtnRow->addStretch();
  threshWrap->addLayout(threshBtnRow);
  root->addWidget(threshCard);

  connect(threshToggle, &QPushButton::toggled, content, [threshCard, aliasesToggle](bool on) {
    threshCard->setVisible(on);
    if (on && aliasesToggle->isChecked()) aliasesToggle->setChecked(false);
  });

  // =========================================================================
  // Two-Column Splitter: Findings Tree (left) + Quick-Fix Inspector (right)
  // =========================================================================
  auto* splitter = new QSplitter(Qt::Horizontal, content);
  splitter->setObjectName("fieldReviewSplitter");
  splitter->setChildrenCollapsible(false);
  splitter->setHandleWidth(8);

  // --- Left column: search + category filter + full-height findings tree ---
  auto* leftPane = new QWidget(splitter);
  leftPane->setMinimumWidth(195);
  auto* leftLay = new QVBoxLayout(leftPane);
  leftLay->setContentsMargins(0, 0, 0, 0);
  leftLay->setSpacing(6);

  auto* filterEdit = new QLineEdit(leftPane);
  filterEdit->setObjectName("fieldReviewFilter");
  filterEdit->setPlaceholderText("Filter by code, point ID…");
  filterEdit->setClearButtonEnabled(true);

  auto* categoryCombo = new QComboBox(leftPane);
  categoryCombo->setObjectName("fieldReviewCategoryFilter");
  categoryCombo->addItem("All types", -1);
  categoryCombo->addItem("Unknown code", static_cast<int>(f2f::ReviewIssueKind::UnknownCode));
  categoryCombo->addItem("Auto-mapped", static_cast<int>(f2f::ReviewIssueKind::AutoMappedCode));
  categoryCombo->addItem("Rod-height bust", static_cast<int>(f2f::ReviewIssueKind::RodHeightBust));
  categoryCombo->addItem("Zig-zag", static_cast<int>(f2f::ReviewIssueKind::ZigZag));
  categoryCombo->addItem("Crossing breaklines", static_cast<int>(f2f::ReviewIssueKind::CrossingBreaklines));
  categoryCombo->addItem("Open BEG", static_cast<int>(f2f::ReviewIssueKind::OpenBegin));
  categoryCombo->addItem("Duplicate point", static_cast<int>(f2f::ReviewIssueKind::DuplicatePoint));
  categoryCombo->addItem("Surface spike", static_cast<int>(f2f::ReviewIssueKind::SurfaceSpike));
  categoryCombo->addItem("Fitted arc", static_cast<int>(f2f::ReviewIssueKind::FittedArc));
  categoryCombo->addItem("Squared building", static_cast<int>(f2f::ReviewIssueKind::SquaredBuilding));
  categoryCombo->addItem("Out-of-square corner", static_cast<int>(f2f::ReviewIssueKind::OutOfSquareCorner));
  categoryCombo->addItem("Invert above rim", static_cast<int>(f2f::ReviewIssueKind::UtilityInvertAboveRim));
  categoryCombo->addItem("Utility pipe slope", static_cast<int>(f2f::ReviewIssueKind::UtilityPipeSlope));

  leftLay->addWidget(filterEdit);
  leftLay->addWidget(categoryCombo);

  auto* tree = new QTreeWidget(leftPane);
  tree->setObjectName("fieldReviewTree");
  tree->setColumnCount(1);
  tree->setHeaderHidden(true);
  tree->setAlternatingRowColors(true);
  tree->setRootIsDecorated(true);
  tree->setIndentation(14);
  tree->setTextElideMode(Qt::ElideRight);
  leftLay->addWidget(tree, 1);

  auto* restoreBtn = new QPushButton("Restore dismissed", leftPane);
  restoreBtn->setObjectName("fieldReviewRestore");
  restoreBtn->setVisible(false);
  leftLay->addWidget(restoreBtn);
  splitter->addWidget(leftPane);

  // --- Right column: Quick-Fix Inspector Card + anchored action footer ---
  auto* rightPane = new QFrame(splitter);
  rightPane->setObjectName("fieldReviewFixFrame");
  rightPane->setProperty("frCard", true);
  rightPane->setMinimumWidth(275);
  auto* rightLay = new QVBoxLayout(rightPane);
  rightLay->setContentsMargins(0, 0, 0, 0);
  rightLay->setSpacing(0);

  auto* fixScroll = new QScrollArea(rightPane);
  fixScroll->setObjectName("fieldReviewFixScroll");
  fixScroll->setWidgetResizable(true);
  fixScroll->setFrameShape(QFrame::NoFrame);
  fixScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

  auto* fixCard = new QWidget(fixScroll);
  auto* cardLay = new QVBoxLayout(fixCard);
  cardLay->setContentsMargins(10, 10, 10, 8);
  cardLay->setSpacing(6);

  // Preserve QLabel's height-for-width flag when allowing horizontal shrinking on wrapped labels.
  auto setHorizontalIgnored = [](QLabel* label) {
    QSizePolicy policy = label->sizePolicy();
    policy.setHorizontalPolicy(QSizePolicy::Ignored);
    if (label->wordWrap()) policy.setHeightForWidth(true);
    label->setSizePolicy(policy);
  };

  auto* detailHeader = new QHBoxLayout;
  detailHeader->setSpacing(8);
  auto* kindBadge = new QLabel("Issue", fixCard);
  kindBadge->setProperty("frBadge", true);
  auto* detailTitle = new QLabel("Select an issue on the left", fixCard);
  detailTitle->setObjectName("fieldReviewDetailTitle");
  detailTitle->setProperty("frTitle", true);
  detailTitle->setWordWrap(true);
  setHorizontalIgnored(detailTitle);
  detailHeader->addWidget(kindBadge, 0, Qt::AlignTop);
  detailHeader->addWidget(detailTitle, 1);
  cardLay->addLayout(detailHeader);

  auto* detailReason = new QLabel(fixCard);
  detailReason->setObjectName("fieldReviewDetailReason");
  detailReason->setProperty("frReason", true);
  detailReason->setWordWrap(true);
  setHorizontalIgnored(detailReason);
  cardLay->addWidget(detailReason);

  auto* cardDiv = new QFrame(fixCard);
  cardDiv->setProperty("frDivider", true);
  cardLay->addWidget(cardDiv);

  auto* fixForm = new QFormLayout;
  fixForm->setContentsMargins(0, 0, 0, 0);
  fixForm->setHorizontalSpacing(10);
  fixForm->setVerticalSpacing(5);
  fixForm->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);

  auto* targetPtRow = new QHBoxLayout;
  targetPtRow->setSpacing(6);
  auto* targetPtCombo = new QComboBox(fixCard);
  targetPtCombo->setObjectName("fieldReviewTargetPoint");
  targetPtCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  targetPtCombo->setMinimumContentsLength(10);
  targetPtCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  auto* zoomPtBtn = new QPushButton("Zoom Pt", fixCard);
  zoomPtBtn->setObjectName("fieldReviewZoomPoint");
  zoomPtBtn->setToolTip("Center viewport directly on this survey point");
  targetPtRow->addWidget(targetPtCombo, 1);
  targetPtRow->addWidget(zoomPtBtn);

  auto* fixCodeEdit = new QLineEdit(fixCard);
  fixCodeEdit->setObjectName("fieldReviewFixCode");
  fixCodeEdit->setPlaceholderText("Raw field code (e.g. EP1 BEG)");
  fixCodeEdit->setMinimumWidth(80);

  auto* fixElevSpin = new QDoubleSpinBox(fixCard);
  fixElevSpin->setObjectName("fieldReviewFixElev");
  fixElevSpin->setRange(-100000.0, 1000000.0);
  fixElevSpin->setDecimals(4);
  fixElevSpin->setSingleStep(0.1);
  fixElevSpin->setSuffix(unitSuffix);
  fixElevSpin->setMinimumWidth(80);

  fixForm->addRow("Shot", targetPtRow);
  fixForm->addRow("Raw code", fixCodeEdit);
  fixForm->addRow("Elevation", fixElevSpin);
  cardLay->addLayout(fixForm);

  // Candidate code suggestions box (shown automatically for unmatched/broken codes).
  auto* candidatesBox = new QWidget(fixCard);
  candidatesBox->setObjectName("fieldReviewCandidatesBox");
  candidatesBox->setVisible(false);
  auto* candLay = new QVBoxLayout(candidatesBox);
  candLay->setContentsMargins(0, 2, 0, 2);
  candLay->setSpacing(4);

  auto* candHeader = new QHBoxLayout;
  candHeader->setContentsMargins(0, 0, 0, 0);
  candHeader->setSpacing(6);
  auto* candTitle = new QLabel("Suggested codes", candidatesBox);
  candTitle->setProperty("frTitle", true);
  auto* candHint = new QLabel("Double-click to apply", candidatesBox);
  candHint->setProperty("frMuted", true);
  setHorizontalIgnored(candHint);
  auto* candAllToggle = new QPushButton("All", candidatesBox);
  candAllToggle->setObjectName("fieldReviewCandidatesAll");
  candAllToggle->setCheckable(true);
  candAllToggle->setToolTip("Show every code in the active Field Code Library");
  candAllToggle->setMaximumWidth(44);
  candHeader->addWidget(candTitle);
  candHeader->addWidget(candHint, 1);
  candHeader->addWidget(candAllToggle);
  candLay->addLayout(candHeader);

  auto* candList = new QListWidget(candidatesBox);
  candList->setObjectName("fieldReviewCandidates");
  candList->setMinimumHeight(104);
  candList->setMaximumHeight(168);
  candList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  candList->setTextElideMode(Qt::ElideRight);
  candList->setUniformItemSizes(true);
  candLay->addWidget(candList);

  auto* rememberRow = new QHBoxLayout;
  rememberRow->setContentsMargins(0, 2, 0, 0);
  rememberRow->setSpacing(6);
  auto* rememberCheck = new QCheckBox("Remember for future imports", candidatesBox);
  rememberCheck->setObjectName("fieldReviewRememberAlias");
  rememberCheck->setChecked(true);
  auto* fixAllBtn = new QPushButton("Fix all", candidatesBox);
  fixAllBtn->setObjectName("fieldReviewFixAll");
  fixAllBtn->setToolTip("Apply this correction non-destructively to every shot with this typo (raw descriptions stay unchanged)");
  rememberRow->addWidget(rememberCheck, 1);
  rememberRow->addWidget(fixAllBtn);
  candLay->addLayout(rememberRow);
  cardLay->addWidget(candidatesBox);

  // Conflict-resolution suggestions box (shown for ZigZag, RodHeightBust, CrossingBreaklines,
  // OpenBegin, DuplicatePoint, and SurfaceSpike findings).
  auto* resBox = new QWidget(fixCard);
  resBox->setObjectName("fieldReviewResolutionsBox");
  resBox->setVisible(false);
  auto* resLay = new QVBoxLayout(resBox);
  resLay->setContentsMargins(0, 2, 0, 2);
  resLay->setSpacing(4);

  auto* resHeader = new QHBoxLayout;
  resHeader->setContentsMargins(0, 0, 0, 0);
  resHeader->setSpacing(6);
  auto* resTitle = new QLabel("Suggested fixes", resBox);
  resTitle->setProperty("frTitle", true);
  auto* resHint = new QLabel("Double-click or click Apply", resBox);
  resHint->setProperty("frMuted", true);
  setHorizontalIgnored(resHint);
  resHeader->addWidget(resTitle);
  resHeader->addWidget(resHint, 1);
  resLay->addLayout(resHeader);

  auto* resList = new QListWidget(resBox);
  resList->setObjectName("fieldReviewResolutions");
  resList->setMinimumHeight(88);
  resList->setMaximumHeight(148);
  resList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  resList->setTextElideMode(Qt::ElideRight);
  resList->setUniformItemSizes(true);
  resLay->addWidget(resList);

  auto* resDetailLabel = new QLabel(resBox);
  resDetailLabel->setObjectName("fieldReviewResolutionDetail");
  resDetailLabel->setProperty("frMuted", true);
  resDetailLabel->setWordWrap(true);
  setHorizontalIgnored(resDetailLabel);
  resLay->addWidget(resDetailLabel);

  auto* applyResBtn = new QPushButton("Apply Suggested Fix", resBox);
  applyResBtn->setObjectName("fieldReviewApplyResolution");
  applyResBtn->setProperty("primaryAction", true);
  resLay->addWidget(applyResBtn);
  cardLay->addWidget(resBox);

  cardLay->addStretch(1);
  fixScroll->setWidget(fixCard);
  rightLay->addWidget(fixScroll, 1);

  // Anchored bottom action bar inside the right card so Apply / Zoom / Dismiss never scroll away.
  // Raw Data sits on its own row when RW5 observations are present so narrow inspector widths never clip actions.
  auto* footerDiv = new QFrame(rightPane);
  footerDiv->setProperty("frDivider", true);
  rightLay->addWidget(footerDiv);

  auto* footerLay = new QVBoxLayout;
  footerLay->setContentsMargins(10, 8, 10, 10);
  footerLay->setSpacing(6);

  auto* rawDataBtn = new QPushButton("Raw Data\u2026", rightPane);
  rawDataBtn->setObjectName("fieldReviewRawData");
  rawDataBtn->setToolTip("Open the Raw Observations Editor focused on this shot to fix HI or rod height at the source");
  rawDataBtn->setVisible(false);
  footerLay->addWidget(rawDataBtn);

  auto* actionRow = new QHBoxLayout;
  actionRow->setContentsMargins(0, 0, 0, 0);
  actionRow->setSpacing(6);
  auto* applyFixBtn = new QPushButton("Apply Fix", rightPane);
  applyFixBtn->setObjectName("fieldReviewApplyFix");
  applyFixBtn->setProperty("primaryAction", true);
  auto* zoomBtn = new QPushButton("Zoom Issue", rightPane);
  zoomBtn->setObjectName("fieldReviewZoom");
  zoomBtn->setToolTip("Frame the issue location in the viewport");
  auto* dismissBtn = new QPushButton("Dismiss", rightPane);
  dismissBtn->setObjectName("fieldReviewDismiss");
  actionRow->addWidget(applyFixBtn, 1);
  actionRow->addWidget(zoomBtn);
  actionRow->addWidget(dismissBtn);
  footerLay->addLayout(actionRow);
  rightLay->addLayout(footerLay);

  splitter->addWidget(rightPane);
  splitter->setStretchFactor(0, 4);
  splitter->setStretchFactor(1, 6);
  splitter->setSizes({215, 337});
  root->addWidget(splitter, 1);

  // =========================================================================
  // Logic & live syncing
  // =========================================================================
  auto itemsPtr = std::make_shared<std::vector<f2f::FieldReviewItem>>();
  auto resolutionsPtr = std::make_shared<std::vector<f2f::FieldReviewResolution>>();
  auto suppressAutoZoom = std::make_shared<bool>(false);

  auto viewportAspect = [this]() -> float {
    if (!m_Viewport || m_Viewport->height() <= 0) return 1.6f;
    return static_cast<float>(m_Viewport->width()) / static_cast<float>(m_Viewport->height());
  };

  auto focusItem = [this, viewportAspect](const f2f::FieldReviewItem& item, int pointIdOverride) {
    if (FocusFieldReviewItem(m_State, item, viewportAspect(), pointIdOverride)) {
      Refresh();
      if (m_Viewport) m_Viewport->update();
    }
  };

  auto syncThresholdsToUi = [=] {
    const f2f::FieldReviewThresholds t = EffectiveFieldReviewThresholds(m_State);
    const QSignalBlocker b1(rodSpin), b2(zigSpin), b3(xingSpin), b4(dupSpin), b5(spikeGradeSpin), b6(spikeRatioSpin),
        b7(arcTolSpin), b8(arcMinSpin), b9(arcMaxSpin), b10(bldgAngleSpin), b11(bldgMoveSpin);
    rodSpin->setValue(t.rodHeightJump);
    zigSpin->setValue(t.zigZagTurnDeg);
    xingSpin->setValue(t.crossingElevDelta);
    dupSpin->setValue(t.duplicateTolerance);
    spikeGradeSpin->setValue(t.surfaceSpikeGradePct);
    spikeRatioSpin->setValue(t.surfaceSpikeNeighborRatio);
    arcTolSpin->setValue(t.arcTolerance);
    arcMinSpin->setValue(t.arcMinRadius);
    arcMaxSpin->setValue(t.arcMaxRadius);
    bldgAngleSpin->setValue(t.buildingSquareAngleDeg);
    bldgMoveSpin->setValue(t.buildingSquareMaxMove);
    const bool writable = !ActiveDrawingReadOnly() && !m_State.blockEditActive;
    applyThreshBtn->setEnabled(writable);
    resetThreshBtn->setEnabled(writable);
  };

  auto currentItemPtr = [=]() -> const f2f::FieldReviewItem* {
    const auto* item = tree->currentItem();
    if (!item || !item->parent() || item->isHidden()) return nullptr;
    const int idx = item->data(0, Qt::UserRole).toInt();
    if (idx < 0 || static_cast<std::size_t>(idx) >= itemsPtr->size()) return nullptr;
    return &(*itemsPtr)[static_cast<std::size_t>(idx)];
  };

  auto visibleLeafItems = [=]() -> QList<QTreeWidgetItem*> {
    QList<QTreeWidgetItem*> out;
    for (int g = 0; g < tree->topLevelItemCount(); ++g) {
      auto* grp = tree->topLevelItem(g);
      if (grp->isHidden()) continue;
      for (int c = 0; c < grp->childCount(); ++c) {
        auto* child = grp->child(c);
        if (!child->isHidden()) out.push_back(child);
      }
    }
    return out;
  };

  auto syncRememberedAliasDelta = [this, content](const std::vector<f2f::FieldCodeAlias>& beforeAliases) {
    std::string err;
    if (!SyncRememberedAliasDeltas(beforeAliases, m_State.drawing.fieldToFinish.library.aliases, &err)) {
      QMessageBox::warning(
          content, "Remembered Typo Fixes",
          QString("The change was applied to this drawing, but could not be saved for future imports:\n\n%1")
              .arg(Utf8(err)));
    }
  };

  auto syncAliasesToUi = [=] {
    const auto& aliases = m_State.drawing.fieldToFinish.library.aliases;
    aliasesToggle->setText(aliases.empty() ? QStringLiteral("Fixes")
                                           : QString("Fixes (%1)").arg(aliases.size()));
    const QSignalBlocker block(aliasesList);
    aliasesList->clear();
    for (const f2f::FieldCodeAlias& a : aliases) {
      auto* row = new QListWidgetItem(
          QString::fromUtf8("%1  \u2192  %2").arg(Utf8(a.fromCode), Utf8(a.toCode)), aliasesList);
      row->setData(Qt::UserRole, Utf8(a.fromCode));
    }
    const bool writable = !ActiveDrawingReadOnly() && !m_State.blockEditActive;
    removeAliasBtn->setEnabled(writable && aliasesList->currentItem() != nullptr);
    if (aliases.empty()) {
      aliasesHeader->setText("No remembered typo fixes yet. Check \"Remember for future imports\" when fixing a code.");
    } else {
      aliasesHeader->setText("Remembered typo fixes (applied automatically on import):");
    }
  };

  auto effectiveCodeForPoint = [this](const SurveyPoint& pt) -> std::string {
    const auto ov = m_State.drawing.fieldToFinish.pointCodeOverrides.find(pt.id);
    if (ov != m_State.drawing.fieldToFinish.pointCodeOverrides.end()) return ov->second;
    return pt.rawDescription;
  };

  auto countMatchingTypoPoints = [this, effectiveCodeForPoint](const std::string& fromBase) -> int {
    if (fromBase.empty()) return 0;
    int count = 0;
    for (const SurveyPoint& pt : m_State.drawing.surveyPoints) {
      const std::string eff = effectiveCodeForPoint(pt);
      if (!f2f::ReplaceBaseCodeInRaw(eff, fromBase, "X", m_State.drawing.fieldToFinish.library).empty()) {
        ++count;
      }
    }
    return count;
  };

  auto refreshCandidates = [=](const std::string& rawForSuggestions) {
    const f2f::FieldReviewItem* it = currentItemPtr();
    const int pid = targetPtCombo->currentData().toInt();
    const bool hasPoint = pid > 0;
    const auto& lib = m_State.drawing.fieldToFinish.library;
    const bool unmatched = !RawCodeMatchesLibrary(rawForSuggestions, lib);
    const bool isUnknownIssue = (it != nullptr && it->kind == f2f::ReviewIssueKind::UnknownCode);
    const bool show = hasPoint && !lib.entries.empty() && (isUnknownIssue || unmatched);

    candidatesBox->setVisible(show);
    if (!show) return;

    const std::size_t limit = candAllToggle->isChecked() ? lib.entries.size() : std::size_t{6};
    const std::vector<f2f::FieldCodeCandidate> cands = f2f::SuggestFieldCodeCandidates(
        rawForSuggestions, lib, limit, &m_State.drawing.surveyPoints, pid,
        &m_State.drawing.fieldToFinish.pointCodeOverrides);

    const QSignalBlocker block(candList);
    candList->clear();
    for (const f2f::FieldCodeCandidate& c : cands) {
      QString label = Utf8(c.suggestedRaw);
      if (!c.fullDescription.empty()) {
        label += QString::fromUtf8("  \u2014  ") + Utf8(c.fullDescription);
      }
      auto* row = new QListWidgetItem(MakeColorDotIcon(ResolveSwatchColor(c.color, dark)), label, candList);
      row->setData(Qt::UserRole, Utf8(c.suggestedRaw));
      row->setData(Qt::UserRole + 1, Utf8(c.code));
      const QString kindStr = (c.kind == f2f::FeatureKind::Line) ? "Line" : "Point";
      row->setToolTip(QString("%1 (%2)\nLayer: %3  \u00B7  %4\nMatch: %5")
                          .arg(Utf8(c.code), Utf8(c.fullDescription), Utf8(c.layer), kindStr, Utf8(c.matchHint)));
    }
    if (candList->count() > 0) candList->setCurrentRow(0);
    const bool writable = !ActiveDrawingReadOnly() && !m_State.blockEditActive;
    candList->setEnabled(writable);

    // Update Fix All button with the number of shots sharing this exact mistyped base code.
    const int ptIdx = SurveyPointIndexForId(m_State, pid);
    std::string sourceRaw = rawForSuggestions;
    if (ptIdx >= 0 && static_cast<std::size_t>(ptIdx) < m_State.drawing.surveyPoints.size()) {
      const std::string eff = effectiveCodeForPoint(m_State.drawing.surveyPoints[static_cast<std::size_t>(ptIdx)]);
      if (!f2f::ExtractUnmatchedBaseCode(eff, lib).empty()) sourceRaw = eff;
    }
    const std::string badBase = f2f::ExtractUnmatchedBaseCode(sourceRaw, lib);
    const int matchCount = countMatchingTypoPoints(badBase);
    fixAllBtn->setVisible(!badBase.empty() && candList->count() > 0);
    fixAllBtn->setEnabled(writable && !badBase.empty() && matchCount > 0 && candList->count() > 0);
    fixAllBtn->setText(matchCount > 1 ? QString("Fix all (%1)").arg(matchCount) : QStringLiteral("Fix all"));
  };

  auto loadSelectedPointIntoEditors = [=] {
    const bool writable = !ActiveDrawingReadOnly() && !m_State.blockEditActive;
    const int pid = targetPtCombo->currentData().toInt();
    const int ptIdx = pid > 0 ? SurveyPointIndexForId(m_State, pid) : -1;
    if (ptIdx >= 0 && static_cast<std::size_t>(ptIdx) < m_State.drawing.surveyPoints.size()) {
      const SurveyPoint& pt = m_State.drawing.surveyPoints[static_cast<std::size_t>(ptIdx)];
      const std::string eff = effectiveCodeForPoint(pt);
      {
        const QSignalBlocker b(fixCodeEdit);
        fixCodeEdit->setText(Utf8(eff));
      }
      fixElevSpin->setValue(pt.elevation);
      fixCodeEdit->setEnabled(writable);
      fixElevSpin->setEnabled(writable);
      applyFixBtn->setEnabled(writable);
      zoomPtBtn->setEnabled(true);
      refreshCandidates(eff);
    } else {
      {
        const QSignalBlocker b(fixCodeEdit);
        fixCodeEdit->clear();
      }
      fixCodeEdit->setEnabled(false);
      fixElevSpin->setEnabled(false);
      applyFixBtn->setEnabled(false);
      zoomPtBtn->setEnabled(false);
      candidatesBox->setVisible(false);
    }
  };

  auto syncInspectorMinWidth = [=] {
    const int actionMin = applyFixBtn->minimumSizeHint().width() + zoomBtn->minimumSizeHint().width() +
                          dismissBtn->minimumSizeHint().width() + actionRow->spacing() * 2;
    const int rawMin = rawDataBtn->isVisibleTo(rightPane) ? rawDataBtn->minimumSizeHint().width() : 0;
    const QMargins fm = footerLay->contentsMargins();
    const int footerMin = std::max(actionMin, rawMin) + fm.left() + fm.right() + 4;
    rightPane->setMinimumWidth(std::max(275, footerMin));
  };

  auto setApplyFixMode = [=](bool hasSuggestedFixes) {
    const bool primary = !hasSuggestedFixes;
    applyFixBtn->setText(hasSuggestedFixes ? QStringLiteral("Apply Edit") : QStringLiteral("Apply Fix"));
    if (applyFixBtn->property("primaryAction").toBool() != primary) {
      applyFixBtn->setProperty("primaryAction", primary);
      applyFixBtn->style()->unpolish(applyFixBtn);
      applyFixBtn->style()->polish(applyFixBtn);
      applyFixBtn->update();
    }
    syncInspectorMinWidth();
  };

  auto updateDetailPane = [=] {
    const bool writable = !ActiveDrawingReadOnly() && !m_State.blockEditActive;
    const f2f::FieldReviewItem* it = currentItemPtr();
    if (!it) {
      kindBadge->setStyleSheet({});  // drop the last issue's color
      kindBadge->setText(itemsPtr->empty() ? QString::fromUtf8("✓ Clean") : "None");
      detailTitle->setText(itemsPtr->empty() ? "No field review issues found" : "Select an issue on the left");
      detailReason->setText(itemsPtr->empty() ? "All surveyed linework, codes, and surfaces passed checks." : "");
      {
        const QSignalBlocker b(targetPtCombo);
        targetPtCombo->clear();
        targetPtCombo->setEnabled(false);
      }
      fixCodeEdit->clear();
      fixCodeEdit->setEnabled(false);
      fixElevSpin->setEnabled(false);
      applyFixBtn->setEnabled(false);
      setApplyFixMode(false);
      zoomPtBtn->setEnabled(false);
      zoomBtn->setEnabled(false);
      dismissBtn->setEnabled(false);
      rawDataBtn->setVisible(false);
      candidatesBox->setVisible(false);
      resBox->setVisible(false);
      resolutionsPtr->clear();
      return;
    }

    const QColor tint = CategoryTint(it->kind, dark);
    kindBadge->setText(f2f::ReviewIssueKindLabel(it->kind));
    kindBadge->setStyleSheet(QString("color:%1;").arg(tint.name()));
    detailTitle->setText(Utf8(it->title));
    detailReason->setText(Utf8(it->reason));
    zoomBtn->setEnabled(true);
    dismissBtn->setEnabled(writable);
    rawDataBtn->setVisible(!m_State.drawing.fieldToFinish.rawObservations.shots.empty());

    // Populate target shot combo with primary point first, then any related points.
    {
      const QSignalBlocker b(targetPtCombo);
      targetPtCombo->clear();
      std::vector<int> ids;
      if (it->primaryPointId > 0) ids.push_back(it->primaryPointId);
      for (int rid : it->relatedPointIds) {
        if (rid > 0 && std::find(ids.begin(), ids.end(), rid) == ids.end()) ids.push_back(rid);
      }
      for (int pid : ids) {
        const int idx = SurveyPointIndexForId(m_State, pid);
        QString label = QString("Pt %1").arg(pid);
        if (idx >= 0 && static_cast<std::size_t>(idx) < m_State.drawing.surveyPoints.size()) {
          const SurveyPoint& pt = m_State.drawing.surveyPoints[static_cast<std::size_t>(idx)];
          if (!pt.rawDescription.empty()) label += "  (" + Utf8(pt.rawDescription) + ")";
        }
        targetPtCombo->addItem(label, pid);
      }
      targetPtCombo->setEnabled(targetPtCombo->count() > 0);
    }
    loadSelectedPointIntoEditors();

    // Populate conflict-resolution suggestions for non-code issues.
    *resolutionsPtr = SuggestResolutionsForFieldReviewItem(m_State, *it);
    const bool showRes = !resolutionsPtr->empty();
    resBox->setVisible(showRes);
    setApplyFixMode(showRes);
    if (showRes) {
      const QSignalBlocker block(resList);
      resList->clear();
      for (std::size_t ri = 0; ri < resolutionsPtr->size(); ++ri) {
        const f2f::FieldReviewResolution& r = (*resolutionsPtr)[ri];
        const QColor dotColor = r.recommended ? QColor(dark ? "#4ade80" : "#16a34a")
                                              : QColor(dark ? "#94a3b8" : "#64748b");
        const QString text = r.recommended ? (Utf8(r.label) + "  (Recommended)") : Utf8(r.label);
        auto* row = new QListWidgetItem(MakeColorDotIcon(dotColor), text, resList);
        row->setData(Qt::UserRole, static_cast<int>(ri));
        row->setToolTip(Utf8(r.detail));
      }
      resList->setCurrentRow(0);
      resDetailLabel->setText(Utf8((*resolutionsPtr)[0].detail));
      resList->setEnabled(writable);
      applyResBtn->setEnabled(writable);
    } else {
      resDetailLabel->clear();
    }

    if (autoZoomCheck->isChecked() && !*suppressAutoZoom) {
      focusItem(*it, 0);
    }
  };

  auto applyFilter = [=] {
    const QString needle = filterEdit->text().trimmed();
    const int wantedKind = categoryCombo->currentData().toInt();
    int visible = 0;
    for (int g = 0; g < tree->topLevelItemCount(); ++g) {
      auto* group = tree->topLevelItem(g);
      const int groupKind = group->data(0, Qt::UserRole).toInt();
      const bool kindOk = (wantedKind < 0) || (groupKind == wantedKind);
      int groupMatches = 0;
      for (int c = 0; c < group->childCount(); ++c) {
        auto* child = group->child(c);
        const bool textOk = needle.isEmpty() || child->text(0).contains(needle, Qt::CaseInsensitive) ||
                            child->toolTip(0).contains(needle, Qt::CaseInsensitive) ||
                            group->text(0).contains(needle, Qt::CaseInsensitive);
        const bool show = kindOk && textOk;
        child->setHidden(!show);
        if (show) ++groupMatches;
      }
      group->setHidden(groupMatches == 0);
      visible += groupMatches;
    }

    if (itemsPtr->empty()) {
      summaryPill->setText(QString::fromUtf8("✓ All clear"));
      summaryPill->setProperty("frStatus", "ok");
    } else if (visible == static_cast<int>(itemsPtr->size())) {
      summaryPill->setText(QString("%1 issue%2").arg(visible).arg(visible == 1 ? "" : "s"));
      summaryPill->setProperty("frStatus", "warn");
    } else {
      summaryPill->setText(QString("%1 of %2").arg(visible).arg(itemsPtr->size()));
      summaryPill->setProperty("frStatus", "warn");
    }
    summaryPill->style()->unpolish(summaryPill);
    summaryPill->style()->polish(summaryPill);

    const bool hasVisible = visible > 0;
    prevBtn->setEnabled(hasVisible);
    nextBtn->setEnabled(hasVisible);

    // Select the first visible leaf if current item is missing or hidden (without unexpectedly jerking camera).
    if (!currentItemPtr()) {
      const auto leaves = visibleLeafItems();
      if (!leaves.isEmpty()) {
        *suppressAutoZoom = true;
        tree->setCurrentItem(leaves.first());
        *suppressAutoZoom = false;
      }
    }
    updateDetailPane();
  };

  auto populate = [=] {
    syncThresholdsToUi();
    syncAliasesToUi();
    std::size_t dismissedCount = 0;
    *itemsPtr = RunFullFieldReview(m_State, &dismissedCount);

    QFont groupFont = tree->font();
    groupFont.setBold(true);

    *suppressAutoZoom = true;
    {
      const QSignalBlocker block(tree);
      tree->clear();
      QMap<int, QTreeWidgetItem*> groups;
      for (std::size_t i = 0; i < itemsPtr->size(); ++i) {
        const f2f::FieldReviewItem& it = (*itemsPtr)[i];
        const int kindKey = static_cast<int>(it.kind);
        auto*& grp = groups[kindKey];
        if (!grp) {
          grp = new QTreeWidgetItem(tree);
          grp->setFont(0, groupFont);
          grp->setForeground(0, CategoryTint(it.kind, dark));
          grp->setData(0, Qt::UserRole, kindKey);
          grp->setFlags(grp->flags() & ~Qt::ItemIsSelectable);
        }
        auto* child = new QTreeWidgetItem(grp, {Utf8(it.title)});
        child->setData(0, Qt::UserRole, static_cast<int>(i));
        child->setToolTip(0, Utf8(it.reason));
      }
      for (auto it = groups.begin(); it != groups.end(); ++it) {
        const auto kind = static_cast<f2f::ReviewIssueKind>(it.key());
        it.value()->setText(0, QString("%1 (%2)").arg(f2f::ReviewIssueKindLabel(kind)).arg(it.value()->childCount()));
        it.value()->setExpanded(true);
      }
    }

    restoreBtn->setVisible(dismissedCount > 0);
    restoreBtn->setEnabled(!ActiveDrawingReadOnly() && !m_State.blockEditActive && dismissedCount > 0);
    restoreBtn->setText(QString("Restore dismissed (%1)").arg(dismissedCount));
    applyFilter();
    *suppressAutoZoom = false;
  };

  auto stepSelection = [=](qsizetype delta) {
    const auto leaves = visibleLeafItems();
    if (leaves.isEmpty()) return;
    qsizetype pos = leaves.indexOf(tree->currentItem());
    if (pos < 0) pos = (delta >= 0) ? 0 : (leaves.size() - 1);
    else pos = (pos + delta + leaves.size()) % leaves.size();
    tree->setCurrentItem(leaves[pos]);
    tree->scrollToItem(leaves[pos]);
    if (const auto* it = currentItemPtr()) {
      focusItem(*it, 0);
    }
  };

  auto applyFix = [=] {
    if (ActiveDrawingReadOnly() || m_State.blockEditActive) return;
    const int pid = targetPtCombo->currentData().toInt();
    if (pid <= 0) return;
    const int ptIdx = SurveyPointIndexForId(m_State, pid);
    if (ptIdx < 0 || static_cast<std::size_t>(ptIdx) >= m_State.drawing.surveyPoints.size()) return;

    fixElevSpin->interpretText();
    const std::string newCode = ToUtf8(fixCodeEdit->text().trimmed());
    const double newElev = fixElevSpin->value();
    const SurveyPoint& cur = m_State.drawing.surveyPoints[static_cast<std::size_t>(ptIdx)];
    const std::string curEff = effectiveCodeForPoint(cur);
    const bool codeChanged = (newCode != curEff);
    const bool elevChanged = (std::fabs(newElev - cur.elevation) > 1e-9);
    if (!codeChanged && !elevChanged) return;

    // Remember typo mapping ONLY when an unmatched clause was replaced by a valid code (issue #1862).
    std::string remFrom;
    std::string remTo;
    if (codeChanged && rememberCheck->isChecked()) {
      const auto& lib = m_State.drawing.fieldToFinish.library;
      if (const auto inferred = f2f::InferTypoMappingFromEdit(curEff, newCode, lib); inferred.has_value()) {
        remFrom = inferred->first;
        remTo = inferred->second;
      }
    }

    const std::vector<f2f::FieldCodeAlias> beforeAliases = m_State.drawing.fieldToFinish.library.aliases;
    PushUndoSnapshot(m_State, "Fix field shot in Field Review");
    SurveyPoint& pt = m_State.drawing.surveyPoints[static_cast<std::size_t>(ptIdx)];
    // Issue #1862: never rewrite SurveyPoint::rawDescription; store corrected code alongside it.
    // An explicit empty string is kept as an override so clearing a code removes unwanted linework.
    if (codeChanged) {
      if (newCode == pt.rawDescription) {
        m_State.drawing.fieldToFinish.pointCodeOverrides.erase(pt.id);
      } else {
        m_State.drawing.fieldToFinish.pointCodeOverrides[pt.id] = newCode;
      }
      if (!remFrom.empty() && !remTo.empty()) {
        m_State.drawing.fieldToFinish.library.SetAlias(remFrom, remTo);
      }
    }
    if (elevChanged) {
      pt.elevation = newElev;
    }
    EnsureSurveyPointLabelMtext(m_State, static_cast<std::size_t>(ptIdx), nullptr);
    RebuildFieldToFinish(m_State, &m_Log, /*forceEvenIfAutoOff=*/true);
    for (CadSurface& surf : m_State.drawing.cadSurfaces) {
      if ((surf.fieldToFinishBreaklines || surf.fieldToFinishPoints) && !surf.dataShortcutReadOnly) {
        BuildSurfaceFromSources(m_State, surf, m_Log);
        surf.builtAtRevision = m_State.cadGpuRevision;
      }
    }
    BumpCadGpuCache(m_State);
    if (!remFrom.empty() && !remTo.empty()) {
      syncRememberedAliasDelta(beforeAliases);
    }
    Refresh();
    if (m_Viewport) m_Viewport->update();
    populate();
  };

  connect(tree, &QTreeWidget::currentItemChanged, content, updateDetailPane);
  connect(tree, &QTreeWidget::itemDoubleClicked, content, [=] {
    if (const auto* it = currentItemPtr()) {
      focusItem(*it, 0);
      if (m_Viewport) m_Viewport->setFocus();
    }
  });
  connect(targetPtCombo, qOverload<int>(&QComboBox::currentIndexChanged), content, loadSelectedPointIntoEditors);
  connect(zoomPtBtn, &QPushButton::clicked, content, [=] {
    const auto* it = currentItemPtr();
    const int pid = targetPtCombo->currentData().toInt();
    if (it && pid > 0) {
      focusItem(*it, pid);
      if (m_Viewport) m_Viewport->setFocus();
    }
  });
  connect(zoomBtn, &QPushButton::clicked, content, [=] {
    if (const auto* it = currentItemPtr()) {
      focusItem(*it, 0);
      if (m_Viewport) m_Viewport->setFocus();
    }
  });
  connect(rawDataBtn, &QPushButton::clicked, content, [=] {
    const int pid = targetPtCombo->currentData().toInt();
    ShowRawObservationsWindow(pid);
    populate();
  });
  connect(prevBtn, &QPushButton::clicked, content, [=] { stepSelection(-1); });
  connect(nextBtn, &QPushButton::clicked, content, [=] { stepSelection(+1); });
  connect(filterEdit, &QLineEdit::textChanged, content, applyFilter);
  connect(categoryCombo, qOverload<int>(&QComboBox::currentIndexChanged), content, applyFilter);
  connect(rescanBtn, &QPushButton::clicked, content, populate);
  connect(applyFixBtn, &QPushButton::clicked, content, applyFix);
  connect(fixCodeEdit, &QLineEdit::returnPressed, content, applyFix);
  if (auto* elevLine = fixElevSpin->findChild<QLineEdit*>()) {
    connect(elevLine, &QLineEdit::returnPressed, content, applyFix);
  }
  connect(fixCodeEdit, &QLineEdit::textEdited, content, [=](const QString& text) {
    refreshCandidates(ToUtf8(text));
  });
  connect(candAllToggle, &QPushButton::toggled, content, [=] {
    refreshCandidates(ToUtf8(fixCodeEdit->text()));
  });
  connect(candList, &QListWidget::itemClicked, content, [=](QListWidgetItem* item) {
    if (!item || !fixCodeEdit->isEnabled()) return;
    const QSignalBlocker b(fixCodeEdit);
    fixCodeEdit->setText(item->data(Qt::UserRole).toString());
  });
  connect(candList, &QListWidget::itemDoubleClicked, content, [=](QListWidgetItem* item) {
    if (!item || !fixCodeEdit->isEnabled()) return;
    {
      const QSignalBlocker b(fixCodeEdit);
      fixCodeEdit->setText(item->data(Qt::UserRole).toString());
    }
    applyFix();
  });
  connect(fixAllBtn, &QPushButton::clicked, content, [=] {
    if (ActiveDrawingReadOnly() || m_State.blockEditActive) return;
    const int pid = targetPtCombo->currentData().toInt();
    const int ptIdx = pid > 0 ? SurveyPointIndexForId(m_State, pid) : -1;
    if (ptIdx < 0 || static_cast<std::size_t>(ptIdx) >= m_State.drawing.surveyPoints.size()) return;

    const auto& lib = m_State.drawing.fieldToFinish.library;
    const std::string curEff = effectiveCodeForPoint(m_State.drawing.surveyPoints[static_cast<std::size_t>(ptIdx)]);
    const std::string badBase = f2f::ExtractUnmatchedBaseCode(curEff, lib);
    if (badBase.empty()) return;

    std::string targetCode;
    if (const auto* sel = candList->currentItem()) {
      targetCode = ToUtf8(sel->data(Qt::UserRole + 1).toString());
    }
    if (targetCode.empty()) {
      const auto parsed = f2f::ParseFieldRawDescription(ToUtf8(fixCodeEdit->text().trimmed()), lib);
      for (const auto& act : parsed) {
        if (const auto* e = lib.Find(act.code)) { targetCode = e->code; break; }
      }
    }
    if (targetCode.empty()) return;

    const bool remember = rememberCheck->isChecked();
    const std::vector<f2f::FieldCodeAlias> beforeAliases = m_State.drawing.fieldToFinish.library.aliases;
    if (FixAllTypoCodeOccurrences(m_State, badBase, targetCode, remember, &m_Log) > 0 || remember) {
      if (remember) syncRememberedAliasDelta(beforeAliases);
      Refresh();
      if (m_Viewport) m_Viewport->update();
      populate();
    }
  });
  connect(aliasesList, &QListWidget::currentItemChanged, content, [=] {
    const bool writable = !ActiveDrawingReadOnly() && !m_State.blockEditActive;
    removeAliasBtn->setEnabled(writable && aliasesList->currentItem() != nullptr);
  });
  connect(removeAliasBtn, &QPushButton::clicked, content, [=] {
    const auto* item = aliasesList->currentItem();
    if (!item) return;
    const std::string fromCode = ToUtf8(item->data(Qt::UserRole).toString());
    const std::vector<f2f::FieldCodeAlias> beforeAliases = m_State.drawing.fieldToFinish.library.aliases;
    if (RemoveRememberedTypoAlias(m_State, fromCode, &m_Log)) {
      syncRememberedAliasDelta(beforeAliases);
      Refresh();
      if (m_Viewport) m_Viewport->update();
      populate();
    }
  });
  auto applySelectedResolution = [=] {
    if (ActiveDrawingReadOnly() || m_State.blockEditActive) return;
    const auto* row = resList->currentItem();
    if (!row) return;
    const int idx = row->data(Qt::UserRole).toInt();
    if (idx < 0 || static_cast<std::size_t>(idx) >= resolutionsPtr->size()) return;
    const f2f::FieldReviewResolution chosen = (*resolutionsPtr)[static_cast<std::size_t>(idx)];
    const std::vector<f2f::FieldCodeAlias> beforeAliases = m_State.drawing.fieldToFinish.library.aliases;
    if (ApplyFieldReviewResolution(m_State, chosen, &m_Log)) {
      if (chosen.action == f2f::ReviewResolutionAction::ForgetAlias) {
        syncRememberedAliasDelta(beforeAliases);
      }
      Refresh();
      if (m_Viewport) m_Viewport->update();
      populate();
    }
  };
  connect(resList, &QListWidget::currentRowChanged, content, [=](int row) {
    if (row >= 0 && static_cast<std::size_t>(row) < resolutionsPtr->size()) {
      resDetailLabel->setText(Utf8((*resolutionsPtr)[static_cast<std::size_t>(row)].detail));
    } else {
      resDetailLabel->clear();
    }
  });
  connect(resList, &QListWidget::itemDoubleClicked, content, [=] { applySelectedResolution(); });
  connect(applyResBtn, &QPushButton::clicked, content, applySelectedResolution);
  connect(dismissBtn, &QPushButton::clicked, content, [=] {
    if (const auto* it = currentItemPtr()) {
      DismissFieldReviewItem(m_State, it->itemKey, &m_Log);
      Refresh();
      populate();
    }
  });
  connect(restoreBtn, &QPushButton::clicked, content, [=] {
    RestoreDismissedFieldReviewItems(m_State, &m_Log);
    Refresh();
    populate();
  });
  // Arc and building-squaring settings shape the linework itself, so a change to them redraws it.
  auto showNewThresholds = [=](const f2f::FieldReviewThresholds& before) {
    const f2f::FieldReviewThresholds now = EffectiveFieldReviewThresholds(m_State);
    if (now.arcTolerance != before.arcTolerance || now.arcMinRadius != before.arcMinRadius ||
        now.arcMaxRadius != before.arcMaxRadius ||
        now.buildingSquareAngleDeg != before.buildingSquareAngleDeg ||
        now.buildingSquareMaxMove != before.buildingSquareMaxMove)
      RebuildFieldToFinish(m_State, &m_Log, /*forceEvenIfAutoOff=*/true);
    BumpCadGpuCache(m_State);
    Refresh();
    if (m_Viewport) m_Viewport->update();
  };
  connect(applyThreshBtn, &QPushButton::clicked, content, [=] {
    if (ActiveDrawingReadOnly() || m_State.blockEditActive) return;
    const f2f::FieldReviewThresholds before = EffectiveFieldReviewThresholds(m_State);
    PushUndoSnapshot(m_State, "Update Field Review thresholds");
    auto& f2fSt = m_State.drawing.fieldToFinish;
    f2fSt.customReviewThresholds = true;
    f2fSt.reviewThresholds.rodHeightJump = rodSpin->value();
    f2fSt.reviewThresholds.zigZagTurnDeg = zigSpin->value();
    f2fSt.reviewThresholds.crossingElevDelta = xingSpin->value();
    f2fSt.reviewThresholds.duplicateTolerance = dupSpin->value();
    f2fSt.reviewThresholds.surfaceSpikeGradePct = spikeGradeSpin->value();
    f2fSt.reviewThresholds.surfaceSpikeNeighborRatio = spikeRatioSpin->value();
    f2fSt.reviewThresholds.arcTolerance = arcTolSpin->value();
    f2fSt.reviewThresholds.arcMinRadius = arcMinSpin->value();
    f2fSt.reviewThresholds.arcMaxRadius = std::max(arcMinSpin->value(), arcMaxSpin->value());
    f2fSt.reviewThresholds.buildingSquareAngleDeg = bldgAngleSpin->value();
    f2fSt.reviewThresholds.buildingSquareMaxMove = bldgMoveSpin->value();
    showNewThresholds(before);
    threshToggle->setChecked(false);
    populate();
  });
  connect(resetThreshBtn, &QPushButton::clicked, content, [=] {
    if (ActiveDrawingReadOnly() || m_State.blockEditActive) return;
    const f2f::FieldReviewThresholds before = EffectiveFieldReviewThresholds(m_State);
    PushUndoSnapshot(m_State, "Reset Field Review thresholds");
    m_State.drawing.fieldToFinish.customReviewThresholds = false;
    m_State.drawing.fieldToFinish.reviewThresholds =
        f2f::DefaultFieldReviewThresholds(m_State.drawing.drawingInsUnits);
    showNewThresholds(before);
    populate();
  });

  populate();

  if (auto* previous = dock->widget()) {
    previous->hide();
    previous->deleteLater();
  }
  dock->setWidget(content);
  if (newDock) {
    addDockWidget(Qt::RightDockWidgetArea, dock);
    if (m_ToolspaceDock && !m_ToolspaceDock->isFloating())
      tabifyDockWidget(m_ToolspaceDock, dock);
  }
  if (!wasVisible && m_PropertiesDock && m_PropertiesDock->isVisible() && !m_PropertiesDock->isFloating()) {
    m_PropertiesDockWanted = false;
    m_PropertiesDockExpandedCompact = false;
    m_PropertiesDock->hide();
    UpdateAdaptiveDocks();
  }
  dock->setMinimumWidth(500);
  dock->show();
  dock->raise();
  resizeDocks({dock}, {580}, Qt::Horizontal);
}

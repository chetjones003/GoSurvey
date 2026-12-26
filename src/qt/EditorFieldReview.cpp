// Field Review dock panel (issue #1860 Slice 4): lists suspicious shots from Field-to-Finish and
// TIN surfaces, zooms to them, lets the user fix the raw code / elevation inline to immediately
// rebuild linework and clear the item, and supports persisted per-item dismissals and thresholds.
#include "EditorWindow.hpp"
#include "EditorViewport.hpp"

#include <GoSurvey/Qt/EditorToolspace.hpp>
#include <GoSurvey/Survey/FieldReview.hpp>

#include <QAbstractItemView>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMap>
#include <QPlainTextEdit>
#include <QPushButton>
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

}  // namespace

void EditorWindow::ShowFieldReviewDock() {
  auto* dock = findChild<QDockWidget*>("fieldReviewDock");
  const bool newDock = !dock;
  if (newDock) {
    dock = new QDockWidget("Field Review", this);
    dock->setObjectName("fieldReviewDock");
    dock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    dock->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable);
    toolspace::InstallDockTitleBar(dock, "Field Review", toolspace::DockEmblem::Properties);
  }

  auto* content = new QWidget(dock);
  content->setMinimumWidth(340);
  auto* root = new QVBoxLayout(content);
  root->setContentsMargins(12, 12, 12, 12);
  root->setSpacing(8);

  // Header bar: summary count + Thresholds toggle + Rescan button
  auto* headerRow = new QHBoxLayout;
  auto* summaryLabel = new QLabel(content);
  QFont boldFont = summaryLabel->font();
  boldFont.setBold(true);
  summaryLabel->setFont(boldFont);
  headerRow->addWidget(summaryLabel, 1);

  auto* threshBtn = new QPushButton("Thresholds", content);
  threshBtn->setCheckable(true);
  headerRow->addWidget(threshBtn);

  auto* rescanBtn = new QPushButton("Rescan", content);
  headerRow->addWidget(rescanBtn);
  root->addLayout(headerRow);

  // Collapsible thresholds panel
  auto* threshPanel = new QFrame(content);
  threshPanel->setFrameShape(QFrame::StyledPanel);
  threshPanel->setVisible(false);
  auto* threshForm = new QFormLayout(threshPanel);
  threshForm->setContentsMargins(8, 8, 8, 8);
  threshForm->setSpacing(6);

  const QString unit = QString::fromUtf8(CadDrawingInsUnitsAbbrev(m_State.drawing.drawingInsUnits));
  const QString unitSuffix = unit.isEmpty() ? QString() : (QStringLiteral(" ") + unit);

  auto makeSpin = [&](double lo, double hi, int dec, double step, const QString& suffix) {
    auto* sp = new QDoubleSpinBox(threshPanel);
    sp->setRange(lo, hi);
    sp->setDecimals(dec);
    sp->setSingleStep(step);
    sp->setSuffix(suffix);
    return sp;
  };
  auto* rodSpin = makeSpin(0.01, 10000.0, 2, 0.5, unitSuffix);
  auto* zigSpin = makeSpin(15.0, 179.0, 0, 5.0, "°");
  auto* xingSpin = makeSpin(0.0, 1000.0, 3, 0.05, unitSuffix);
  auto* dupSpin = makeSpin(0.0, 100.0, 3, 0.01, unitSuffix);
  auto* spikeGradeSpin = makeSpin(10.0, 10000.0, 0, 10.0, "%");
  auto* spikeRatioSpin = makeSpin(1.1, 100.0, 1, 0.5, "×");

  threshForm->addRow("Rod-height jump", rodSpin);
  threshForm->addRow("Zig-zag turn", zigSpin);
  threshForm->addRow("Crossing ΔZ", xingSpin);
  threshForm->addRow("Duplicate tol", dupSpin);
  threshForm->addRow("Spike grade", spikeGradeSpin);
  threshForm->addRow("Spike ratio", spikeRatioSpin);

  auto* threshBtns = new QHBoxLayout;
  auto* applyThreshBtn = new QPushButton("Apply", threshPanel);
  auto* resetThreshBtn = new QPushButton("Defaults", threshPanel);
  threshBtns->addWidget(applyThreshBtn);
  threshBtns->addWidget(resetThreshBtn);
  threshForm->addRow(threshBtns);
  root->addWidget(threshPanel);

  connect(threshBtn, &QPushButton::toggled, threshPanel, &QWidget::setVisible);

  // Filter box
  auto* filterEdit = new QLineEdit(content);
  filterEdit->setObjectName("fieldReviewFilter");
  filterEdit->setPlaceholderText("Filter by issue, code, or point ID...");
  filterEdit->setClearButtonEnabled(true);
  root->addWidget(filterEdit);

  // Split tree + details / inline fix
  auto* splitter = new QSplitter(Qt::Vertical, content);
  splitter->setChildrenCollapsible(false);

  auto* tree = new QTreeWidget(splitter);
  tree->setObjectName("fieldReviewTree");
  tree->setHeaderLabels({"Issue", "Point"});
  tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
  tree->setUniformRowHeights(true);
  tree->setAlternatingRowColors(true);
  tree->setSelectionMode(QAbstractItemView::SingleSelection);
  splitter->addWidget(tree);

  auto* detailPane = new QWidget(splitter);
  auto* detailLayout = new QVBoxLayout(detailPane);
  detailLayout->setContentsMargins(0, 6, 0, 0);
  detailLayout->setSpacing(6);

  auto* detailTitle = new QLabel("Select an item to inspect or fix", detailPane);
  detailTitle->setFont(boldFont);
  detailTitle->setWordWrap(true);
  detailLayout->addWidget(detailTitle);

  auto* detailReason = new QPlainTextEdit(detailPane);
  detailReason->setObjectName("fieldReviewReason");
  detailReason->setReadOnly(true);
  detailReason->setMinimumHeight(64);
  detailReason->setMaximumHeight(110);
  detailLayout->addWidget(detailReason);

  // Inline shot quick-fix form
  auto* fixFrame = new QFrame(detailPane);
  fixFrame->setFrameShape(QFrame::StyledPanel);
  auto* fixForm = new QFormLayout(fixFrame);
  fixForm->setContentsMargins(8, 8, 8, 8);
  fixForm->setSpacing(6);

  auto* fixCodeEdit = new QLineEdit(fixFrame);
  fixCodeEdit->setObjectName("fieldReviewFixCode");
  fixCodeEdit->setPlaceholderText("Edit raw field code (e.g. EP1 END)...");

  auto* fixElevSpin = new QDoubleSpinBox(fixFrame);
  fixElevSpin->setObjectName("fieldReviewFixElev");
  fixElevSpin->setRange(-1e7, 1e7);
  fixElevSpin->setDecimals(4);
  fixElevSpin->setSuffix(unitSuffix);

  auto* fixBtnRow = new QHBoxLayout;
  auto* applyFixBtn = new QPushButton("Apply Fix", fixFrame);
  applyFixBtn->setObjectName("fieldReviewApplyFix");
  applyFixBtn->setProperty("primaryAction", true);
  auto* dismissBtn = new QPushButton("Dismiss", fixFrame);
  dismissBtn->setObjectName("fieldReviewDismiss");
  fixBtnRow->addWidget(applyFixBtn, 1);
  fixBtnRow->addWidget(dismissBtn);

  fixForm->addRow("Raw code", fixCodeEdit);
  fixForm->addRow("Elevation", fixElevSpin);
  fixForm->addRow(fixBtnRow);
  detailLayout->addWidget(fixFrame);
  splitter->addWidget(detailPane);
  splitter->setStretchFactor(0, 3);
  splitter->setStretchFactor(1, 2);
  root->addWidget(splitter, 1);

  // Bottom action row
  auto* bottomRow = new QHBoxLayout;
  auto* zoomBtn = new QPushButton("Zoom to shot", content);
  zoomBtn->setObjectName("fieldReviewZoom");
  zoomBtn->setIcon(CadCommandIcon("zoom-extents.svg"));
  zoomBtn->setIconSize(QSize(15, 15));
  auto* restoreBtn = new QPushButton("Restore dismissed", content);
  restoreBtn->setObjectName("fieldReviewRestore");
  bottomRow->addWidget(zoomBtn, 1);
  bottomRow->addWidget(restoreBtn);
  root->addLayout(bottomRow);

  auto itemsPtr = std::make_shared<std::vector<f2f::FieldReviewItem>>();
  auto syncThresholdsToUi = [=] {
    const f2f::FieldReviewThresholds t = EffectiveFieldReviewThresholds(m_State);
    const QSignalBlocker b1(rodSpin), b2(zigSpin), b3(xingSpin), b4(dupSpin), b5(spikeGradeSpin), b6(spikeRatioSpin);
    rodSpin->setValue(t.rodHeightJump);
    zigSpin->setValue(t.zigZagTurnDeg);
    xingSpin->setValue(t.crossingElevDelta);
    dupSpin->setValue(t.duplicateTolerance);
    spikeGradeSpin->setValue(t.surfaceSpikeGradePct);
    spikeRatioSpin->setValue(t.surfaceSpikeNeighborRatio);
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

  auto updateDetailPane = [=] {
    const bool writable = !ActiveDrawingReadOnly() && !m_State.blockEditActive;
    const f2f::FieldReviewItem* it = currentItemPtr();
    if (!it) {
      detailTitle->setText(itemsPtr->empty() ? "No issues found" : "Select an item to inspect or fix");
      detailReason->clear();
      fixCodeEdit->clear();
      fixCodeEdit->setEnabled(false);
      fixElevSpin->setEnabled(false);
      applyFixBtn->setEnabled(false);
      dismissBtn->setEnabled(false);
      zoomBtn->setEnabled(false);
      return;
    }
    detailTitle->setText(Utf8(it->title));
    detailReason->setPlainText(Utf8(it->reason));
    zoomBtn->setEnabled(true);
    dismissBtn->setEnabled(writable);

    const int ptIdx = it->primaryPointId > 0 ? SurveyPointIndexForId(m_State, it->primaryPointId) : -1;
    if (ptIdx >= 0 && static_cast<std::size_t>(ptIdx) < m_State.drawing.surveyPoints.size()) {
      const SurveyPoint& pt = m_State.drawing.surveyPoints[static_cast<std::size_t>(ptIdx)];
      fixCodeEdit->setText(Utf8(pt.rawDescription));
      fixElevSpin->setValue(pt.elevation);
      fixCodeEdit->setEnabled(writable);
      fixElevSpin->setEnabled(writable);
      applyFixBtn->setEnabled(writable);
    } else {
      fixCodeEdit->clear();
      fixCodeEdit->setEnabled(false);
      fixElevSpin->setEnabled(false);
      applyFixBtn->setEnabled(false);
    }
  };

  auto applyFilter = [=] {
    const QString needle = filterEdit->text().trimmed();
    int visible = 0;
    for (int g = 0; g < tree->topLevelItemCount(); ++g) {
      auto* group = tree->topLevelItem(g);
      int groupMatches = 0;
      for (int c = 0; c < group->childCount(); ++c) {
        auto* child = group->child(c);
        const bool match = needle.isEmpty() || child->text(0).contains(needle, Qt::CaseInsensitive) ||
                           child->text(1).contains(needle, Qt::CaseInsensitive) ||
                           group->text(0).contains(needle, Qt::CaseInsensitive);
        child->setHidden(!match);
        if (match) ++groupMatches;
      }
      group->setHidden(groupMatches == 0);
      visible += groupMatches;
    }
    if (itemsPtr->empty()) {
      summaryLabel->setText("Field Review — all clear");
    } else if (needle.isEmpty()) {
      summaryLabel->setText(QString("%1 issue(s)").arg(visible));
    } else {
      summaryLabel->setText(QString("%1 of %2 issue(s)").arg(visible).arg(itemsPtr->size()));
    }
    updateDetailPane();
  };

  auto populate = [=] {
    syncThresholdsToUi();
    std::size_t dismissedCount = 0;
    *itemsPtr = RunFullFieldReview(m_State, &dismissedCount);

    const QSignalBlocker block(tree);
    tree->clear();
    QMap<int, QTreeWidgetItem*> groups;
    for (std::size_t i = 0; i < itemsPtr->size(); ++i) {
      const f2f::FieldReviewItem& it = (*itemsPtr)[i];
      const int kindKey = static_cast<int>(it.kind);
      auto*& grp = groups[kindKey];
      if (!grp) {
        grp = new QTreeWidgetItem(tree);
        grp->setFont(0, boldFont);
        grp->setData(0, Qt::UserRole, kindKey);
      }
      const QString ptCol = it.primaryPointId > 0 ? QString("Pt %1").arg(it.primaryPointId) : QString("—");
      auto* child = new QTreeWidgetItem(grp, {Utf8(it.title), ptCol});
      child->setData(0, Qt::UserRole, static_cast<int>(i));
      child->setToolTip(0, Utf8(it.reason));
    }
    for (auto it = groups.begin(); it != groups.end(); ++it) {
      const auto kind = static_cast<f2f::ReviewIssueKind>(it.key());
      it.value()->setText(0, QString("%1 (%2)").arg(f2f::ReviewIssueKindLabel(kind)).arg(it.value()->childCount()));
      it.value()->setExpanded(true);
    }

    restoreBtn->setEnabled(!ActiveDrawingReadOnly() && dismissedCount > 0);
    restoreBtn->setText(dismissedCount > 0 ? QString("Restore (%1)").arg(dismissedCount)
                                           : QString("Restore dismissed"));
    applyFilter();
  };

  auto applyFix = [=] {
    if (ActiveDrawingReadOnly() || m_State.blockEditActive) return;
    const f2f::FieldReviewItem* it = currentItemPtr();
    if (!it || it->primaryPointId <= 0) return;
    const int ptIdx = SurveyPointIndexForId(m_State, it->primaryPointId);
    if (ptIdx < 0 || static_cast<std::size_t>(ptIdx) >= m_State.drawing.surveyPoints.size()) return;

    const std::string newRaw = ToUtf8(fixCodeEdit->text().trimmed());
    const double newElev = fixElevSpin->value();
    const SurveyPoint& cur = m_State.drawing.surveyPoints[static_cast<std::size_t>(ptIdx)];
    if (newRaw == cur.rawDescription && std::fabs(newElev - cur.elevation) <= 1e-9) return;

    PushUndoSnapshot(m_State, "Fix field shot in Field Review");
    SurveyPoint& pt = m_State.drawing.surveyPoints[static_cast<std::size_t>(ptIdx)];
    if (pt.description.empty() || pt.description == pt.rawDescription) pt.description = newRaw;
    pt.rawDescription = newRaw;
    pt.elevation = newElev;
    EnsureSurveyPointLabelMtext(m_State, static_cast<std::size_t>(ptIdx), nullptr);
    RebuildFieldToFinish(m_State, &m_Log, /*forceEvenIfAutoOff=*/true);
    // Rebuild any live Field-to-Finish surfaces immediately so surface spikes clear right away.
    for (CadSurface& surf : m_State.drawing.cadSurfaces) {
      if ((surf.fieldToFinishBreaklines || surf.fieldToFinishPoints) && !surf.dataShortcutReadOnly) {
        BuildSurfaceFromSources(m_State, surf, m_Log);
        surf.builtAtRevision = m_State.cadGpuRevision;
      }
    }
    BumpCadGpuCache(m_State);
    Refresh();
    populate();
  };

  connect(tree, &QTreeWidget::currentItemChanged, content, updateDetailPane);
  connect(tree, &QTreeWidget::itemDoubleClicked, content, [=] {
    if (const auto* it = currentItemPtr()) {
      FocusFieldReviewItem(m_State, *it);
      Refresh();
      m_Viewport->setFocus();
    }
  });
  connect(filterEdit, &QLineEdit::textChanged, content, applyFilter);
  connect(rescanBtn, &QPushButton::clicked, content, populate);
  connect(zoomBtn, &QPushButton::clicked, content, [=] {
    if (const auto* it = currentItemPtr()) {
      FocusFieldReviewItem(m_State, *it);
      Refresh();
      m_Viewport->setFocus();
    }
  });
  connect(applyFixBtn, &QPushButton::clicked, content, applyFix);
  connect(fixCodeEdit, &QLineEdit::returnPressed, content, applyFix);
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
  connect(applyThreshBtn, &QPushButton::clicked, content, [=] {
    if (ActiveDrawingReadOnly()) return;
    PushUndoSnapshot(m_State, "Update Field Review thresholds");
    auto& f2fSt = m_State.drawing.fieldToFinish;
    f2fSt.customReviewThresholds = true;
    f2fSt.reviewThresholds.rodHeightJump = rodSpin->value();
    f2fSt.reviewThresholds.zigZagTurnDeg = zigSpin->value();
    f2fSt.reviewThresholds.crossingElevDelta = xingSpin->value();
    f2fSt.reviewThresholds.duplicateTolerance = dupSpin->value();
    f2fSt.reviewThresholds.surfaceSpikeGradePct = spikeGradeSpin->value();
    f2fSt.reviewThresholds.surfaceSpikeNeighborRatio = spikeRatioSpin->value();
    BumpCadGpuCache(m_State);
    populate();
  });
  connect(resetThreshBtn, &QPushButton::clicked, content, [=] {
    if (ActiveDrawingReadOnly()) return;
    PushUndoSnapshot(m_State, "Reset Field Review thresholds");
    m_State.drawing.fieldToFinish.customReviewThresholds = false;
    m_State.drawing.fieldToFinish.reviewThresholds =
        f2f::DefaultFieldReviewThresholds(m_State.drawing.drawingInsUnits);
    BumpCadGpuCache(m_State);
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
  dock->show();
  dock->raise();
  resizeDocks({dock}, {380}, Qt::Horizontal);
}

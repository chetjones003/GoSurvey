// Raw Observations Editor & RW5 Raw Data Import dialog (issue #1861).
#include "EditorViewport.hpp"
#include "EditorWindow.hpp"
#include "QtTheme.hpp"

#include <GoSurvey/Core/Units.hpp>
#include <GoSurvey/Survey/RawObservations.hpp>

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <GoSurvey/Qt/QtFilePicker.hpp>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QTabWidget>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace rawobs = GoSurvey::Survey::rawobs;

namespace {

QString Utf8(const std::string& s) {
  return QString::fromUtf8(s.data(), static_cast<int>(s.size()));
}

QString FmtNum(double v, int dec = 3) {
  return QString::number(v, 'f', dec);
}

QString FmtDms(double deg) {
  const double a = std::fabs(deg);
  int d = static_cast<int>(std::floor(a + 1e-9));
  double rem = (a - d) * 60.0;
  int m = static_cast<int>(std::floor(rem + 1e-7));
  double s = (rem - m) * 60.0;
  if (s >= 59.95) {
    s = 0.0;
    ++m;
  }
  if (m >= 60) {
    m = 0;
    ++d;
  }
  return QString("%1%2\u00B0%3'%4\"")
      .arg(deg < 0.0 ? "-" : "")
      .arg(d)
      .arg(m, 2, 10, QChar('0'))
      .arg(s, 4, 'f', 1, QChar('0'));
}

QString UnitSuffix(int insUnits) {
  switch (insUnits) {
  case 2: return " ft";
  case 6: return " m";
  case 4: return " mm";
  case 5: return " cm";
  case 1: return " in";
  default: return "";
  }
}

bool PointMatchesLastApplied(const SurveyPoint& pt, const rawobs::RawObservationBook& book, const rawobs::RawShot& sh) {
  constexpr double kTol = 1e-5;
  if (const auto it = book.lastAppliedByPointId.find(pt.id); it != book.lastAppliedByPointId.end()) {
    const auto& b = it->second;
    return std::fabs(pt.easting - b.easting) <= kTol &&
           std::fabs(pt.northing - b.northing) <= kTol &&
           std::fabs(pt.elevation - b.elevation) <= kTol;
  }
  if (!sh.hasLastApplied) return true;
  return std::fabs(pt.easting - sh.lastAppliedEasting) <= kTol &&
         std::fabs(pt.northing - sh.lastAppliedNorthing) <= kTol &&
         std::fabs(pt.elevation - sh.lastAppliedElevation) <= kTol;
}

}  // namespace

void EditorWindow::PromptImportRw5RawObservations() {
  if (ActiveDrawingReadOnly()) {
    QMessageBox::information(this, "Import RW5 Raw Data", "The active project is read-only.");
    return;
  }
  if (m_State.blockEditActive) {
    QMessageBox::information(this, "Import RW5 Raw Data", "Close the block editor (BCLOSE) first.");
    return;
  }

  m_ModalOpen = true;
  const QString file = QtFilePicker::getOpenFileName(
      this, "Import RW5 Raw Observations", {}, "Carlson / TDS RW5 Files (*.rw5 *.raw);;All files (*)");
  m_ModalOpen = false;
  if (file.isEmpty()) return;

  std::string err;
  const std::string pathUtf8 = file.toUtf8().toStdString();
  if (!ImportRw5RawObservations(m_State, pathUtf8, /*runAutoF2f=*/true, &m_Log, &err)) {
    QMessageBox::warning(this, "Import RW5 Raw Data",
                         QString("Could not import RW5 file:\n\n%1").arg(Utf8(err)));
    Refresh();
    return;
  }

  if (m_State.drawing.fieldToFinish.autoRebuild && !RunFullFieldReview(m_State).empty()) {
    m_State.showFieldReviewDock = true;
  }
  Refresh();
  if (m_Viewport) m_Viewport->update();
  ShowRawObservationsWindow(0);
}

void EditorWindow::ShowRawObservationsWindow(int focusPointId) {
  const bool dark = palette().color(QPalette::Window).lightness() < 128;
  const QString suffix = UnitSuffix(m_State.drawing.drawingInsUnits);

  QDialog dlg(this);
  dlg.setObjectName("rawObservationsDialog");
  dlg.setWindowTitle("Raw Observations Editor (HI / Rod Height Recompute)");
  dlg.resize(1120, 720);
  dlg.setMinimumSize(860, 540);
  m_ModalOpen = true;

  auto* root = new QVBoxLayout(&dlg);
  root->setContentsMargins(12, 10, 12, 10);
  root->setSpacing(10);

  // --- Top summary & action bar ---
  auto* topBar = new QHBoxLayout();
  topBar->setSpacing(8);
  auto* summaryLabel = new QLabel(&dlg);
  summaryLabel->setObjectName("rawObsSummaryLabel");
  QFont sumFont = summaryLabel->font();
  sumFont.setBold(true);
  summaryLabel->setFont(sumFont);

  auto* importBtn = new QPushButton("Import RW5\u2026", &dlg);
  importBtn->setObjectName("rawObsImportBtn");
  auto* reviewBtn = new QPushButton("Field Review", &dlg);
  reviewBtn->setObjectName("rawObsFieldReviewBtn");
  auto* closeBtn = new QPushButton("Close", &dlg);
  closeBtn->setObjectName("rawObsCloseBtn");

  topBar->addWidget(summaryLabel, 1);
  topBar->addWidget(importBtn);
  topBar->addWidget(reviewBtn);
  topBar->addWidget(closeBtn);
  root->addLayout(topBar);

  auto* tabs = new QTabWidget(&dlg);
  tabs->setObjectName("rawObsTabs");
  root->addWidget(tabs, 1);

  // ======================== TAB 1: RAW OBSERVATIONS ========================
  auto* obsTab = new QWidget(tabs);
  auto* obsLay = new QVBoxLayout(obsTab);
  obsLay->setContentsMargins(8, 8, 8, 8);
  obsLay->setSpacing(8);

  // Controls row: Setup HI card + Rod Height Range Fix card side by side.
  auto* controlsRow = new QHBoxLayout();
  controlsRow->setSpacing(10);

  // 1) Setup Instrument Height (HI) card — physical bounds scaled to drawing units (e.g. ±100 m = ±100,000 mm).
  const double drawingMpu = GoSurvey::Core::MetersPerInsUnit(m_State.drawing.drawingInsUnits, /*usSurveyFoot=*/false);
  const double maxHeightUnits = std::max(100.0, (drawingMpu > 1e-9) ? (100.0 / drawingMpu) : 1000.0);
  auto* hiGroup = new QGroupBox("Instrument Height (HI) by Setup", obsTab);
  auto* hiLay = new QHBoxLayout(hiGroup);
  hiLay->setSpacing(6);
  auto* setupCombo = new QComboBox(hiGroup);
  setupCombo->setObjectName("rawObsSetupCombo");
  setupCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  setupCombo->setMinimumContentsLength(20);
  auto* hiSpin = new QDoubleSpinBox(hiGroup);
  hiSpin->setObjectName("rawObsHiSpin");
  hiSpin->setDecimals(3);
  hiSpin->setRange(-maxHeightUnits, maxHeightUnits);
  hiSpin->setSingleStep(0.1);
  hiSpin->setSuffix(suffix);
  auto* applyHiBtn = new QPushButton("Apply HI Fix", hiGroup);
  applyHiBtn->setObjectName("rawObsApplyHiBtn");
  hiLay->addWidget(setupCombo, 1);
  hiLay->addWidget(new QLabel("New HI:", hiGroup));
  hiLay->addWidget(hiSpin);
  hiLay->addWidget(applyHiBtn);

  // 2) Rod Height (HR) single shot or range fix card
  auto* hrGroup = new QGroupBox("Rod Height (HR) — Single Shot or Range", obsTab);
  auto* hrLay = new QHBoxLayout(hrGroup);
  hrLay->setSpacing(6);
  auto* fromPtSpin = new QSpinBox(hrGroup);
  fromPtSpin->setObjectName("rawObsFromPtSpin");
  fromPtSpin->setRange(1, 2000000000);
  auto* toPtSpin = new QSpinBox(hrGroup);
  toPtSpin->setObjectName("rawObsToPtSpin");
  toPtSpin->setRange(1, 2000000000);
  auto* hrSpin = new QDoubleSpinBox(hrGroup);
  hrSpin->setObjectName("rawObsHrSpin");
  hrSpin->setDecimals(3);
  hrSpin->setRange(-maxHeightUnits, maxHeightUnits);
  hrSpin->setSingleStep(0.1);
  hrSpin->setSuffix(suffix);
  auto* applyHrBtn = new QPushButton("Apply Rod Fix", hrGroup);
  applyHrBtn->setObjectName("rawObsApplyHrBtn");
  applyHrBtn->setProperty("primaryAction", true);
  hrLay->addWidget(new QLabel("From Pt:", hrGroup));
  hrLay->addWidget(fromPtSpin);
  hrLay->addWidget(new QLabel("To Pt:", hrGroup));
  hrLay->addWidget(toPtSpin);
  hrLay->addWidget(new QLabel("New HR:", hrGroup));
  hrLay->addWidget(hrSpin);
  hrLay->addWidget(applyHrBtn);

  controlsRow->addWidget(hiGroup, 4);
  controlsRow->addWidget(hrGroup, 5);
  obsLay->addLayout(controlsRow);

  // Secondary options bar
  auto* optBar = new QHBoxLayout();
  optBar->setSpacing(12);
  auto* overwriteHandCheck = new QCheckBox(
      "Overwrite points hand-edited since import (unchecked preserves manual edits)", obsTab);
  overwriteHandCheck->setObjectName("rawObsOverwriteHandCheck");
  overwriteHandCheck->setChecked(false);
  auto* statusNote = new QLabel("Select any row(s) to populate From/To Pt, or type a shot range directly. Double-click a row to zoom.", obsTab);
  statusNote->setObjectName("rawObsStatusNote");
  optBar->addWidget(overwriteHandCheck);
  optBar->addStretch(1);
  optBar->addWidget(statusNote);
  obsLay->addLayout(optBar);

  // Raw shots table
  auto* shotsTable = new QTableWidget(obsTab);
  shotsTable->setObjectName("rawObsShotsTable");
  shotsTable->setColumnCount(13);
  shotsTable->setHorizontalHeaderLabels({
      "Pt", "Rec", "Setup", "Field Code", "Hz Angle", "Vert", "Dist",
      "HI (Orig \u2192 Cur)", "HR (Orig \u2192 Cur)", "Northing", "Easting", "Elevation", "Status"
  });
  shotsTable->setSelectionBehavior(QAbstractItemView::SelectRows);
  shotsTable->setSelectionMode(QAbstractItemView::ExtendedSelection);
  shotsTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
  shotsTable->setAlternatingRowColors(true);
  shotsTable->verticalHeader()->setVisible(false);
  shotsTable->horizontalHeader()->setStretchLastSection(true);
  obsLay->addWidget(shotsTable, 1);

  tabs->addTab(obsTab, "Raw Shots && Setups");

  // ======================== TAB 2: AUDIT TRAIL ========================
  auto* auditTab = new QWidget(tabs);
  auto* auditLay = new QVBoxLayout(auditTab);
  auditLay->setContentsMargins(8, 8, 8, 8);
  auditLay->setSpacing(8);

  auto* auditSplit = new QSplitter(Qt::Vertical, auditTab);

  auto* auditTable = new QTableWidget(auditSplit);
  auditTable->setObjectName("rawObsAuditTable");
  auditTable->setColumnCount(9);
  auditTable->setHorizontalHeaderLabels({
      "Timestamp", "User", "Field", "Scope", "Original", "New", "Points Moved", "Max |\u0394Z|", "Max 3D Move"
  });
  auditTable->setSelectionBehavior(QAbstractItemView::SelectRows);
  auditTable->setSelectionMode(QAbstractItemView::SingleSelection);
  auditTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
  auditTable->setAlternatingRowColors(true);
  auditTable->verticalHeader()->setVisible(false);
  auditTable->horizontalHeader()->setStretchLastSection(true);

  auto* deltaBox = new QWidget(auditSplit);
  auto* deltaLay = new QVBoxLayout(deltaBox);
  deltaLay->setContentsMargins(0, 4, 0, 0);
  deltaLay->setSpacing(4);
  auto* deltaHeader = new QLabel("Affected Points (select an audit entry above)", deltaBox);
  deltaLay->addWidget(deltaHeader);
  auto* deltaTable = new QTableWidget(deltaBox);
  deltaTable->setObjectName("rawObsDeltaTable");
  deltaTable->setColumnCount(6);
  deltaTable->setHorizontalHeaderLabels({"Pt", "Name", "\u0394E", "\u0394N", "\u0394Z", "3D Move / Status"});
  deltaTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
  deltaTable->setSelectionBehavior(QAbstractItemView::SelectRows);
  deltaTable->setAlternatingRowColors(true);
  deltaTable->verticalHeader()->setVisible(false);
  deltaTable->horizontalHeader()->setStretchLastSection(true);
  deltaLay->addWidget(deltaTable, 1);

  auditSplit->setStretchFactor(0, 3);
  auditSplit->setStretchFactor(1, 2);
  auditLay->addWidget(auditSplit, 1);

  tabs->addTab(auditTab, "Audit Trail");

  const QColor editedBg = dark ? QColor(120, 74, 24, 95) : QColor(254, 243, 199);
  const QColor handBg = dark ? QColor(30, 64, 110, 95) : QColor(219, 234, 254);

  auto populateAuditDeltas = [this, auditTable, deltaTable, deltaHeader, suffix]() {
    deltaTable->setRowCount(0);
    const auto& trail = m_State.drawing.fieldToFinish.rawObservations.auditTrail;
    const int row = auditTable->currentRow();
    if (row < 0 || static_cast<std::size_t>(row) >= trail.size()) {
      deltaHeader->setText("Affected Points (select an audit entry above)");
      return;
    }
    const auto& entry = trail[static_cast<std::size_t>(row)];
    deltaHeader->setText(QString("Affected Points for %1 (%2 \u2192 %3) — %4 point(s)")
                             .arg(Utf8(entry.scopeLabel), FmtNum(entry.originalValue, 3) + suffix,
                                  FmtNum(entry.newValue, 3) + suffix)
                             .arg(entry.affectedPoints.size()));
    deltaTable->setRowCount(static_cast<int>(entry.affectedPoints.size()));
    for (std::size_t i = 0; i < entry.affectedPoints.size(); ++i) {
      const auto& d = entry.affectedPoints[i];
      const int r = static_cast<int>(i);
      deltaTable->setItem(r, 0, new QTableWidgetItem(QString::number(d.pointId)));
      deltaTable->setItem(r, 1, new QTableWidgetItem(Utf8(d.pointName)));
      deltaTable->setItem(r, 2, new QTableWidgetItem(FmtNum(d.dE, 4)));
      deltaTable->setItem(r, 3, new QTableWidgetItem(FmtNum(d.dN, 4)));
      deltaTable->setItem(r, 4, new QTableWidgetItem((d.dZ >= 0.0 ? "+" : "") + FmtNum(d.dZ, 4)));
      deltaTable->setItem(r, 5, new QTableWidgetItem(
          d.skippedHandEdited
              ? QString("Skipped (hand-edited; would move %1)").arg(FmtNum(d.dist3d, 4) + suffix)
              : (FmtNum(d.dist3d, 4) + suffix)));
    }
    deltaTable->resizeColumnsToContents();
  };

  auto repopulate = [this, summaryLabel, importBtn, setupCombo, hiSpin, applyHiBtn, fromPtSpin, toPtSpin, hrSpin, applyHrBtn,
                     shotsTable, auditTable, tabs, editedBg, handBg, suffix, populateAuditDeltas](int selectPtId) {
    const bool writable = !ActiveDrawingReadOnly() && !m_State.blockEditActive;
    importBtn->setEnabled(writable);
    const auto& book = m_State.drawing.fieldToFinish.rawObservations;

    if (book.empty()) {
      summaryLabel->setText("No RW5 raw observations stored in this drawing yet — click Import RW5\u2026 to load a raw file.");
    } else {
      summaryLabel->setText(QString("%1  \u00B7  %2 setup(s)  \u00B7  %3 raw shot(s)  \u00B7  %4 audit edit(s)")
                                .arg(book.sourceFileName.empty() ? QStringLiteral("RW5 Raw Data") : Utf8(book.sourceFileName))
                                .arg(book.setups.size())
                                .arg(book.shots.size())
                                .arg(book.auditTrail.size()));
    }

    tabs->setTabText(1, book.auditTrail.empty()
                            ? QStringLiteral("Audit Trail")
                            : QString("Audit Trail (%1)").arg(book.auditTrail.size()));

    // Populate setups combo
    {
      const int prevSetup = setupCombo->currentIndex();
      const QSignalBlocker b(setupCombo);
      setupCombo->clear();
      for (std::size_t i = 0; i < book.setups.size(); ++i) {
        const auto& s = book.setups[i];
        QString label = QString("Setup %1 — Stn %2").arg(s.setupNumber).arg(Utf8(s.occupiedName));
        if (!s.backsightName.empty()) label += QString(" (BS %1)").arg(Utf8(s.backsightName));
        if (s.hasInstrumentHeight) {
          label += QString(" · HI %1").arg(FmtNum(s.instrumentHeight, 3) + suffix);
        }
        setupCombo->addItem(label, static_cast<int>(i));
      }
      if (prevSetup >= 0 && prevSetup < setupCombo->count()) setupCombo->setCurrentIndex(prevSetup);
    }
    const bool hasSetups = !book.setups.empty();
    setupCombo->setEnabled(hasSetups);
    hiSpin->setEnabled(writable && hasSetups);
    applyHiBtn->setEnabled(writable && hasSetups);
    if (hasSetups) {
      const int si = std::max(0, setupCombo->currentIndex());
      const QSignalBlocker b(hiSpin);
      hiSpin->setValue(book.setups[static_cast<std::size_t>(si)].instrumentHeight);
    }

    // Build point lookup for hand-edit detection
    std::unordered_map<int, const SurveyPoint*> ptById;
    ptById.reserve(m_State.drawing.surveyPoints.size());
    for (const SurveyPoint& pt : m_State.drawing.surveyPoints) ptById[pt.id] = &pt;

    // Populate shots table
    const QSignalBlocker shotBlk(shotsTable);
    shotsTable->setRowCount(static_cast<int>(book.shots.size()));
    int minId = 0;
    int maxId = 0;
    int focusRow = -1;
    for (std::size_t i = 0; i < book.shots.size(); ++i) {
      const auto& sh = book.shots[i];
      const int r = static_cast<int>(i);
      if (sh.pointId > 0) {
        if (minId == 0 || sh.pointId < minId) minId = sh.pointId;
        if (sh.pointId > maxId) maxId = sh.pointId;
      }
      if (selectPtId > 0 && sh.pointId == selectPtId && focusRow < 0) focusRow = r;

      bool hasHi = false;
      const double curHi = rawobs::EffectiveInstrumentHeight(book, sh, &hasHi);
      const bool hiEdited = hasHi && std::fabs(curHi - sh.origInstrumentHeight) > 1e-6;
      const bool hrEdited = sh.hasRodHeight && std::fabs(sh.rodHeight - sh.origRodHeight) > 1e-6;

      bool handEdited = false;
      double dispN = sh.computedNorthing;
      double dispE = sh.computedEasting;
      double dispZ = sh.computedElevation;
      if (const auto ptIt = ptById.find(sh.pointId); ptIt != ptById.end() && ptIt->second) {
        handEdited = !PointMatchesLastApplied(*ptIt->second, book, sh);
        dispN = ptIt->second->northing;
        dispE = ptIt->second->easting;
        dispZ = ptIt->second->elevation;
      }

      const QString setupText = (sh.setupIndex >= 0 && static_cast<std::size_t>(sh.setupIndex) < book.setups.size())
                                    ? QString("#%1 (%2)")
                                          .arg(book.setups[static_cast<std::size_t>(sh.setupIndex)].setupNumber)
                                          .arg(Utf8(book.setups[static_cast<std::size_t>(sh.setupIndex)].occupiedName))
                                    : QStringLiteral("—");
      const QString hzText = sh.hasHorizAngle ? FmtDms(sh.horizAngleDeg) : QStringLiteral("—");
      const QString vaText = sh.hasVertAngle ? FmtDms(sh.vertAngleDeg) : QStringLiteral("—");
      const QString distText = sh.hasSlopeDist
                                   ? ("SD " + FmtNum(sh.slopeDist, 3))
                                   : (sh.hasHorizDist ? ("HD " + FmtNum(sh.horizDist, 3)) : QStringLiteral("—"));
      const QString hiText = hasHi
                                 ? (hiEdited ? QString("%1 \u2192 %2").arg(FmtNum(sh.origInstrumentHeight, 3), FmtNum(curHi, 3))
                                             : FmtNum(curHi, 3))
                                 : QStringLiteral("—");
      const QString hrText = sh.hasRodHeight
                                 ? (hrEdited ? QString("%1 \u2192 %2").arg(FmtNum(sh.origRodHeight, 3), FmtNum(sh.rodHeight, 3))
                                             : FmtNum(sh.rodHeight, 3))
                                 : QStringLiteral("—");
      QString status = "Live";
      if (!sh.computed) status = "Unresolved";
      else if (handEdited) status = "Hand-edited";
      else if (hiEdited || hrEdited) status = "Edited";

      auto* ptItem = new QTableWidgetItem(QString::number(sh.pointId));
      ptItem->setData(Qt::UserRole, sh.pointId);
      shotsTable->setItem(r, 0, ptItem);
      shotsTable->setItem(r, 1, new QTableWidgetItem(rawobs::RawRecordKindLabel(sh.kind)));
      shotsTable->setItem(r, 2, new QTableWidgetItem(setupText));
      shotsTable->setItem(r, 3, new QTableWidgetItem(Utf8(sh.rawCode)));
      shotsTable->setItem(r, 4, new QTableWidgetItem(hzText));
      shotsTable->setItem(r, 5, new QTableWidgetItem(vaText));
      shotsTable->setItem(r, 6, new QTableWidgetItem(distText));
      shotsTable->setItem(r, 7, new QTableWidgetItem(hiText));
      shotsTable->setItem(r, 8, new QTableWidgetItem(hrText));
      shotsTable->setItem(r, 9, new QTableWidgetItem(FmtNum(dispN, 3)));
      shotsTable->setItem(r, 10, new QTableWidgetItem(FmtNum(dispE, 3)));
      shotsTable->setItem(r, 11, new QTableWidgetItem(FmtNum(dispZ, 3)));
      shotsTable->setItem(r, 12, new QTableWidgetItem(status));

      if (handEdited || hiEdited || hrEdited) {
        const QColor bg = handEdited ? handBg : editedBg;
        for (int c = 0; c < shotsTable->columnCount(); ++c) {
          if (auto* cell = shotsTable->item(r, c)) cell->setBackground(bg);
        }
      }
    }
    shotsTable->resizeColumnsToContents();

    const bool hasShots = !book.shots.empty();
    fromPtSpin->setEnabled(writable && hasShots);
    toPtSpin->setEnabled(writable && hasShots);
    hrSpin->setEnabled(writable && hasShots);
    applyHrBtn->setEnabled(writable && hasShots);
    if (hasShots) {
      if (focusRow >= 0) {
        shotsTable->selectRow(focusRow);
        shotsTable->scrollToItem(shotsTable->item(focusRow, 0), QAbstractItemView::PositionAtCenter);
        const auto& sh = book.shots[static_cast<std::size_t>(focusRow)];
        fromPtSpin->setValue(sh.pointId);
        toPtSpin->setValue(sh.pointId);
        hrSpin->setValue(sh.rodHeight);
      } else if (minId > 0) {
        fromPtSpin->setValue(minId);
        toPtSpin->setValue(maxId);
        hrSpin->setValue(book.shots.front().rodHeight);
      }
    }

    // Populate audit trail table
    const QSignalBlocker audBlk(auditTable);
    auditTable->setRowCount(static_cast<int>(book.auditTrail.size()));
    for (std::size_t i = 0; i < book.auditTrail.size(); ++i) {
      const auto& ae = book.auditTrail[i];
      const int r = static_cast<int>(i);
      std::size_t moved = 0;
      double maxDz = 0.0;
      double max3d = 0.0;
      for (const auto& d : ae.affectedPoints) {
        if (!d.skippedHandEdited) {
          ++moved;
          maxDz = std::max(maxDz, std::fabs(d.dZ));
          max3d = std::max(max3d, d.dist3d);
        }
      }
      auditTable->setItem(r, 0, new QTableWidgetItem(Utf8(ae.timestampIso)));
      auditTable->setItem(r, 1, new QTableWidgetItem(Utf8(ae.userName)));
      auditTable->setItem(r, 2, new QTableWidgetItem(Utf8(ae.field)));
      auditTable->setItem(r, 3, new QTableWidgetItem(Utf8(ae.scopeLabel)));
      auditTable->setItem(r, 4, new QTableWidgetItem(FmtNum(ae.originalValue, 3) + suffix));
      auditTable->setItem(r, 5, new QTableWidgetItem(FmtNum(ae.newValue, 3) + suffix));
      auditTable->setItem(r, 6, new QTableWidgetItem(QString::number(moved)));
      auditTable->setItem(r, 7, new QTableWidgetItem(FmtNum(maxDz, 4) + suffix));
      auditTable->setItem(r, 8, new QTableWidgetItem(FmtNum(max3d, 4) + suffix));
    }
    auditTable->resizeColumnsToContents();
    if (!book.auditTrail.empty()) {
      auditTable->selectRow(static_cast<int>(book.auditTrail.size()) - 1);
    }
    populateAuditDeltas();
  };

  connect(setupCombo, qOverload<int>(&QComboBox::currentIndexChanged), &dlg, [this, hiSpin](int idx) {
    const auto& setups = m_State.drawing.fieldToFinish.rawObservations.setups;
    if (idx >= 0 && static_cast<std::size_t>(idx) < setups.size()) {
      const QSignalBlocker b(hiSpin);
      hiSpin->setValue(setups[static_cast<std::size_t>(idx)].instrumentHeight);
    }
  });

  connect(shotsTable, &QTableWidget::itemSelectionChanged, &dlg, [this, shotsTable, fromPtSpin, toPtSpin, hrSpin] {
    const auto selected = shotsTable->selectionModel()->selectedRows();
    if (selected.isEmpty()) return;
    const auto& shots = m_State.drawing.fieldToFinish.rawObservations.shots;
    int minPt = 0;
    int maxPt = 0;
    double firstHr = 0.0;
    bool haveFirst = false;
    for (const QModelIndex& mi : selected) {
      const int row = mi.row();
      if (row < 0 || static_cast<std::size_t>(row) >= shots.size()) continue;
      const auto& sh = shots[static_cast<std::size_t>(row)];
      if (!haveFirst) {
        firstHr = sh.rodHeight;
        haveFirst = true;
      }
      if (sh.pointId > 0) {
        if (minPt == 0 || sh.pointId < minPt) minPt = sh.pointId;
        if (sh.pointId > maxPt) maxPt = sh.pointId;
      }
    }
    if (minPt > 0) {
      fromPtSpin->setValue(minPt);
      toPtSpin->setValue(maxPt);
      if (haveFirst) {
        const QSignalBlocker b(hrSpin);
        hrSpin->setValue(firstHr);
      }
    }
  });

  connect(shotsTable, &QTableWidget::cellDoubleClicked, &dlg, [this, shotsTable](int row, int) {
    if (auto* item = shotsTable->item(row, 0)) {
      const int pid = item->data(Qt::UserRole).toInt();
      if (pid > 0) {
        GoSurvey::Survey::f2f::FieldReviewItem fake;
        fake.primaryPointId = pid;
        const float aspect = (m_Viewport && m_Viewport->height() > 0)
                                 ? static_cast<float>(m_Viewport->width()) / static_cast<float>(m_Viewport->height())
                                 : 1.6f;
        FocusFieldReviewItem(m_State, fake, aspect, pid);
        if (m_Viewport) m_Viewport->update();
      }
    }
  });

  connect(applyHiBtn, &QPushButton::clicked, &dlg,
          [this, &dlg, setupCombo, hiSpin, overwriteHandCheck, statusNote, suffix, repopulate] {
            hiSpin->interpretText();
            const int si = setupCombo->currentIndex();
            RawObsRecomputeSummary sum;
            if (EditRawSetupInstrumentHeight(m_State, si, hiSpin->value(), overwriteHandCheck->isChecked(),
                                             CurrentRawObsUserName(), &m_Log, &sum)) {
              statusNote->setText(
                  QString("Updated Setup HI: %1 point(s) recomputed (max |\u0394Z| %2)%3. One Ctrl+Z undoes this edit.")
                      .arg(sum.pointsMoved)
                      .arg(FmtNum(sum.maxDeltaZ, 3) + suffix)
                      .arg(sum.skippedHandEdited > 0
                               ? QString(", %1 hand-edited skipped").arg(sum.skippedHandEdited)
                               : QString()));
              Refresh();
              if (m_Viewport) m_Viewport->update();
              repopulate(0);
            } else {
              QMessageBox::information(&dlg, "Instrument Height", "No setup was updated.");
            }
          });

  connect(applyHrBtn, &QPushButton::clicked, &dlg,
          [this, &dlg, fromPtSpin, toPtSpin, hrSpin, overwriteHandCheck, statusNote, suffix, repopulate] {
            hrSpin->interpretText();
            const int pFrom = fromPtSpin->value();
            const int pTo = toPtSpin->value();
            RawObsRecomputeSummary sum;
            if (EditRawShotRodHeightRange(m_State, pFrom, pTo, hrSpin->value(), overwriteHandCheck->isChecked(),
                                          CurrentRawObsUserName(), &m_Log, &sum)) {
              statusNote->setText(
                  QString("Updated HR on Pt %1..%2: %3 point(s) recomputed (max |\u0394Z| %4)%5. One Ctrl+Z undoes this edit.")
                      .arg(std::min(pFrom, pTo))
                      .arg(std::max(pFrom, pTo))
                      .arg(sum.pointsMoved)
                      .arg(FmtNum(sum.maxDeltaZ, 3) + suffix)
                      .arg(sum.skippedHandEdited > 0
                               ? QString(", %1 hand-edited skipped").arg(sum.skippedHandEdited)
                               : QString()));
              Refresh();
              if (m_Viewport) m_Viewport->update();
              repopulate(pFrom);
            } else {
              QMessageBox::information(&dlg, "Rod Height",
                                       QString("No raw shots found in point range %1..%2.").arg(pFrom).arg(pTo));
            }
          });

  connect(auditTable, &QTableWidget::itemSelectionChanged, &dlg, populateAuditDeltas);

  connect(importBtn, &QPushButton::clicked, &dlg, [this, &dlg, repopulate] {
    const QString file = QtFilePicker::getOpenFileName(
        &dlg, "Import RW5 Raw Observations", {}, "Carlson / TDS RW5 Files (*.rw5 *.raw);;All files (*)");
    if (file.isEmpty()) return;
    std::string err;
    if (!ImportRw5RawObservations(m_State, file.toUtf8().toStdString(), /*runAutoF2f=*/true, &m_Log, &err)) {
      QMessageBox::warning(&dlg, "Import RW5 Raw Data", QString("Could not import RW5 file:\n\n%1").arg(Utf8(err)));
      return;
    }
    Refresh();
    if (m_Viewport) m_Viewport->update();
    repopulate(0);
  });

  connect(reviewBtn, &QPushButton::clicked, &dlg, [this, &dlg] {
    dlg.accept();
    ShowFieldReviewDock();
  });
  connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);

  repopulate(focusPointId);
  dlg.exec();
  m_ModalOpen = false;
  Refresh();
}

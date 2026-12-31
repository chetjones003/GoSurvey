// Client CAD Standard / Code Library Switcher & Side-by-Side Deliverable Exporter (issue #1863).
#include "EditorViewport.hpp"
#include "EditorWindow.hpp"
#include "QtTheme.hpp"

#include <GoSurvey/Survey/FieldToFinish.hpp>

#include <QAbstractItemView>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <GoSurvey/Qt/QtFilePicker.hpp>
#include <QFileInfo>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QTableWidget>
#include <QVBoxLayout>

#include <memory>
#include <unordered_set>

namespace f2f = GoSurvey::Survey::f2f;

namespace {

QString Utf8(const std::string& s) {
  return QString::fromUtf8(s.data(), static_cast<int>(s.size()));
}

QString FmtArrow(const std::string& before, const std::string& after) {
  const QString b = before.empty() ? QStringLiteral("—") : Utf8(before);
  const QString a = after.empty() ? QStringLiteral("—") : Utf8(after);
  if (b == a) return a;
  return QString::fromUtf8("%1  \u2192  %2").arg(b, a);
}

}  // namespace

void EditorWindow::ShowClientStandardWindow() {
  const bool dark = palette().color(QPalette::Window).lightness() < 128;

  QDialog dlg(this);
  dlg.setObjectName("clientStandardDialog");
  dlg.setWindowTitle("Rebuild Through Client Standard / Code Library");
  dlg.resize(980, 650);
  dlg.setMinimumSize(780, 500);
  m_ModalOpen = true;

  auto* root = new QVBoxLayout(&dlg);
  root->setContentsMargins(14, 12, 14, 12);
  root->setSpacing(10);

  auto* subtitle = new QLabel(
      QString("Current standard: %1  \u00B7  %2 survey point(s)  \u00B7  Points and raw descriptions stay untouched.")
          .arg(Utf8(m_State.drawing.fieldToFinish.library.name))
          .arg(m_State.drawing.surveyPoints.size()),
      &dlg);
  subtitle->setObjectName("clientStandardSubtitle");
  QFont subFont = subtitle->font();
  subFont.setBold(true);
  subtitle->setFont(subFont);
  root->addWidget(subtitle);

  // --- Target standard picker ---
  auto* pickerGroup = new QGroupBox("Target Client Standard / Code Library", &dlg);
  auto* pickerLay = new QHBoxLayout(pickerGroup);
  pickerLay->setSpacing(8);

  auto builtIn = std::make_shared<std::vector<f2f::FieldCodeLibrary>>(f2f::BuiltInClientStandards());
  auto loadedCustom = std::make_shared<std::optional<f2f::FieldCodeLibrary>>();

  auto* stdCombo = new QComboBox(pickerGroup);
  stdCombo->setObjectName("clientStandardCombo");
  for (const auto& lib : *builtIn) {
    stdCombo->addItem(QString("%1 (%2 codes)").arg(Utf8(lib.name)).arg(lib.entries.size()));
  }
  // Pre-select the first standard that differs from the current drawing library name.
  if (builtIn->size() > 1 && (*builtIn)[0].name == m_State.drawing.fieldToFinish.library.name) {
    stdCombo->setCurrentIndex(1);
  }

  auto* loadFileBtn = new QPushButton("Load Standard File\u2026", pickerGroup);
  loadFileBtn->setObjectName("clientStandardLoadFile");
  loadFileBtn->setToolTip(
      "Import a GoSurvey (.json, .xlsx, .csv), Carlson (.fld), or Civil 3D (.fdb_x, .f2f_x, .xml) code library");

  pickerLay->addWidget(new QLabel("Standard:", pickerGroup));
  pickerLay->addWidget(stdCombo, 1);
  pickerLay->addWidget(loadFileBtn);
  root->addWidget(pickerGroup);

  // --- Options row ---
  auto* optsGroup = new QGroupBox("Rebuild Options", &dlg);
  auto* optsLay = new QHBoxLayout(optsGroup);
  optsLay->setSpacing(14);

  auto* keepDetachedRadio = new QRadioButton(
      QString("Keep hand-edited (detached) geometry (%1)").arg(m_State.drawing.fieldToFinish.detachedKeys.size()),
      optsGroup);
  keepDetachedRadio->setObjectName("clientStandardKeepDetached");
  keepDetachedRadio->setChecked(true);

  auto* relinkAllRadio = new QRadioButton("Reset && rebuild all geometry to target standard", optsGroup);
  relinkAllRadio->setObjectName("clientStandardRelinkAll");

  auto* keepAliasesCheck = new QCheckBox("Keep remembered typo fixes", optsGroup);
  keepAliasesCheck->setObjectName("clientStandardKeepAliases");
  keepAliasesCheck->setChecked(true);

  optsLay->addWidget(keepDetachedRadio);
  optsLay->addWidget(relinkAllRadio);
  optsLay->addStretch(1);
  optsLay->addWidget(keepAliasesCheck);
  root->addWidget(optsGroup);

  // --- Impact summary banner ---
  auto* previewSummary = new QLabel(&dlg);
  previewSummary->setObjectName("clientStandardPreviewSummary");
  previewSummary->setWordWrap(true);
  root->addWidget(previewSummary);

  // --- Diff preview table ---
  auto* diffTable = new QTableWidget(&dlg);
  diffTable->setObjectName("clientStandardDiffTable");
  diffTable->setColumnCount(7);
  diffTable->setHorizontalHeaderLabels({
      "Code", "Shots", "Layer (Current \u2192 Target)", "Linetype", "Block Symbol", "Label Style", "Status"
  });
  diffTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
  diffTable->setSelectionBehavior(QAbstractItemView::SelectRows);
  diffTable->setAlternatingRowColors(true);
  diffTable->verticalHeader()->setVisible(false);
  diffTable->horizontalHeader()->setStretchLastSection(true);
  root->addWidget(diffTable, 1);

  // --- Bottom action buttons ---
  auto* btnRow = new QHBoxLayout();
  btnRow->setSpacing(8);
  auto* saveCopyBtn = new QPushButton("Save Copy as New Drawing\u2026", &dlg);
  saveCopyBtn->setObjectName("clientStandardSaveCopy");
  saveCopyBtn->setToolTip(
      "Rebuilds a copy through the selected standard and saves it as a new DWG/DXF without changing the open drawing");
  auto* rebuildBtn = new QPushButton("Rebuild Current Drawing", &dlg);
  rebuildBtn->setObjectName("clientStandardRebuild");
  rebuildBtn->setProperty("primaryAction", true);
  rebuildBtn->setToolTip("Switches this drawing to the target standard in one undoable step");
  auto* closeBtn = new QPushButton("Close", &dlg);
  closeBtn->setObjectName("clientStandardClose");

  const bool writable = !ActiveDrawingReadOnly() && !m_State.blockEditActive;
  rebuildBtn->setEnabled(writable);
  saveCopyBtn->setEnabled(!m_State.blockEditActive);

  btnRow->addWidget(saveCopyBtn);
  btnRow->addStretch(1);
  btnRow->addWidget(rebuildBtn);
  btnRow->addWidget(closeBtn);
  root->addLayout(btnRow);

  const QColor changedBg = dark ? QColor(30, 72, 110, 90) : QColor(219, 234, 254);
  const QColor warnBg = dark ? QColor(120, 50, 36, 105) : QColor(254, 226, 226);

  auto currentTargetLib = [stdCombo, builtIn, loadedCustom]() -> const f2f::FieldCodeLibrary* {
    const int idx = stdCombo->currentIndex();
    if (idx >= 0 && static_cast<std::size_t>(idx) < builtIn->size()) {
      return &(*builtIn)[static_cast<std::size_t>(idx)];
    }
    if (loadedCustom->has_value()) return &(*loadedCustom).value();
    return nullptr;
  };

  auto currentOptions = [keepDetachedRadio, keepAliasesCheck]() -> StandardRebuildOptions {
    StandardRebuildOptions opts;
    opts.detachedPolicy = keepDetachedRadio->isChecked() ? f2f::DetachedContentPolicy::PreserveDetached
                                                         : f2f::DetachedContentPolicy::RelinkAll;
    opts.preserveRememberedAliases = keepAliasesCheck->isChecked();
    opts.autoCreateMissingBlockDefs = true;
    return opts;
  };

  auto refreshPreview = [this, currentTargetLib, currentOptions, previewSummary, diffTable, changedBg, warnBg]() {
    const f2f::FieldCodeLibrary* target = currentTargetLib();
    diffTable->setRowCount(0);
    if (!target) {
      previewSummary->setText("Select a target client standard above.");
      return;
    }

    const StandardRebuildOptions opts = currentOptions();
    const std::unordered_set<std::string> detached(m_State.drawing.fieldToFinish.detachedKeys.begin(),
                                                   m_State.drawing.fieldToFinish.detachedKeys.end());
    const f2f::StandardSwitchPreview pv = f2f::PreviewStandardSwitch(
        m_State.drawing.surveyPoints, m_State.drawing.fieldToFinish.library, *target, detached,
        m_State.drawing.fieldToFinish.pointCodeOverrides, opts.detachedPolicy, opts.preserveRememberedAliases);

    QString summary = QString("Preview: %1 \u2192 %2 string(s)  \u00B7  %3 \u2192 %4 symbol(s)  \u00B7  %5 layer, %6 symbol, %7 linetype, %8 label style change(s)")
                          .arg(pv.stringsBefore)
                          .arg(pv.stringsAfter)
                          .arg(pv.symbolsBefore)
                          .arg(pv.symbolsAfter)
                          .arg(pv.layerChanges)
                          .arg(pv.symbolChanges)
                          .arg(pv.linetypeChanges)
                          .arg(pv.labelStyleChanges);
    if (pv.newlyUnmatchedPoints > 0) {
      summary += QString("  \u00B7  Warning: %1 shot(s) would become unmatched in target standard")
                     .arg(pv.newlyUnmatchedPoints);
    }
    if (pv.preservedDetachedCount > 0) {
      summary += QString("  \u00B7  %1 detached item(s) preserved").arg(pv.preservedDetachedCount);
    }
    previewSummary->setText(summary);

    diffTable->setRowCount(static_cast<int>(pv.codeDiffs.size()));
    for (std::size_t i = 0; i < pv.codeDiffs.size(); ++i) {
      const auto& d = pv.codeDiffs[i];
      const int r = static_cast<int>(i);
      diffTable->setItem(r, 0, new QTableWidgetItem(Utf8(d.code)));
      diffTable->setItem(r, 1, new QTableWidgetItem(QString::number(d.shotCount)));
      diffTable->setItem(r, 2, new QTableWidgetItem(FmtArrow(d.fromLayer, d.toLayer)));
      diffTable->setItem(r, 3, new QTableWidgetItem(FmtArrow(d.fromLinetype, d.toLinetype)));
      diffTable->setItem(r, 4, new QTableWidgetItem(FmtArrow(d.fromSymbol, d.toSymbol)));
      diffTable->setItem(r, 5, new QTableWidgetItem(FmtArrow(d.fromLabelStyle, d.toLabelStyle)));
      const QString status = !d.matchedInTarget ? QStringLiteral("Unmatched in target")
                                                : (d.changed ? QStringLiteral("Updated") : QStringLiteral("Unchanged"));
      diffTable->setItem(r, 6, new QTableWidgetItem(status));

      if (!d.matchedInTarget || d.changed) {
        const QColor bg = !d.matchedInTarget ? warnBg : changedBg;
        for (int c = 0; c < diffTable->columnCount(); ++c) {
          if (auto* cell = diffTable->item(r, c)) cell->setBackground(bg);
        }
      }
    }
    diffTable->resizeColumnsToContents();
  };

  connect(stdCombo, qOverload<int>(&QComboBox::currentIndexChanged), &dlg, refreshPreview);
  connect(keepDetachedRadio, &QRadioButton::toggled, &dlg, refreshPreview);
  connect(keepAliasesCheck, &QCheckBox::toggled, &dlg, refreshPreview);

  connect(loadFileBtn, &QPushButton::clicked, &dlg, [this, &dlg, stdCombo, builtIn, loadedCustom, refreshPreview]() {
    const QString file = QtFilePicker::getOpenFileName(
        &dlg, "Load Client Standard / Code Library", {},
        "Code Libraries (*.json *.xlsx *.csv *.fld *.fdb_x *.f2f_x *.xml);;All files (*)");
    if (file.isEmpty()) return;
    f2f::FieldCodeLibrary lib;
    QString summary;
    QString err;
    if (!ImportFieldToFinishLibraryFromFile(file, &lib, &summary, &err)) {
      QMessageBox::warning(&dlg, "Load Client Standard",
                           QString("Could not load code library:\n\n%1").arg(err));
      return;
    }
    if (lib.entries.empty()) {
      QMessageBox::warning(&dlg, "Load Client Standard",
                           "The selected code library file contains no feature code entries.");
      return;
    }
    if (lib.name.empty()) lib.name = QFileInfo(file).completeBaseName().toUtf8().toStdString();
    *loadedCustom = std::move(lib);
    const int customIdx = static_cast<int>(builtIn->size());
    const QString label = QString("File: %1 (%2 codes)")
                              .arg(Utf8((*loadedCustom)->name))
                              .arg((*loadedCustom)->entries.size());
    if (stdCombo->count() > customIdx) {
      stdCombo->setItemText(customIdx, label);
    } else {
      stdCombo->addItem(label);
    }
    stdCombo->setCurrentIndex(customIdx);
    refreshPreview();
  });

  connect(rebuildBtn, &QPushButton::clicked, &dlg, [this, &dlg, currentTargetLib, currentOptions]() {
    const f2f::FieldCodeLibrary* target = currentTargetLib();
    if (!target) return;
    FieldToFinishRebuildSummary sum;
    if (RebuildDrawingWithCodeLibrary(m_State, *target, currentOptions(), &m_Log, &sum)) {
      Refresh();
      if (m_Viewport) m_Viewport->update();
      dlg.accept();
    }
  });

  connect(saveCopyBtn, &QPushButton::clicked, &dlg, [this, &dlg, currentTargetLib, currentOptions]() {
    const f2f::FieldCodeLibrary* target = currentTargetLib();
    if (!target) return;
    const QString baseName = QString("%1.dwg").arg(Utf8(target->name).replace('/', '-').replace(' ', '_'));
    QString suggested = baseName;
    if (!m_State.activeDocFilePath.empty()) {
      suggested = QFileInfo(Utf8(m_State.activeDocFilePath)).dir().filePath(baseName);
    }
    const QString outPath = QtFilePicker::getSaveFileName(
        &dlg, "Save Rebuilt Deliverable Copy", suggested,
        "AutoCAD Drawing (*.dwg);;AutoCAD DXF (*.dxf)");
    if (outPath.isEmpty()) return;
    const auto losses = SaveLosses(outPath, DwgSaveVersion::R2018);
    if (!losses.empty() && !ConfirmSaveLosses(&dlg, outPath, losses)) return;
    std::string err;
    if (ExportDrawingWithCodeLibrary(m_State, *target, currentOptions(), outPath.toUtf8().toStdString(), &m_Log, &err)) {
      QMessageBox::information(
          &dlg, "Client Deliverable Saved",
          QString("Saved side-by-side deliverable using \"%1\" to:\n%2\n\nYour active drawing was not modified.")
              .arg(Utf8(target->name), outPath));
    } else {
      QMessageBox::warning(&dlg, "Save Deliverable Copy",
                           QString("Could not save deliverable:\n\n%1").arg(Utf8(err)));
    }
  });

  connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::reject);

  refreshPreview();
  dlg.exec();
  m_ModalOpen = false;
  Refresh();
}

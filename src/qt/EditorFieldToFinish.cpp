// Field-to-Finish Code Library dialog (issue #1860).
#include "EditorWindow.hpp"

#include <GoSurvey/Survey/FieldToFinish.hpp>

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <GoSurvey/Qt/QtFilePicker.hpp>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <optional>

namespace f2f = GoSurvey::Survey::f2f;

namespace {

QString Utf8(const std::string& s) { return QString::fromUtf8(s.c_str()); }

std::string ToUtf8(const QString& s) { return s.toUtf8().toStdString(); }

enum Col {
  ColCode = 0,
  ColKind,
  ColLayer,
  ColColor,
  ColLinetype,
  ColFullDesc,
  ColBreakline,
  Col3D,
  ColPointStyle,
  ColBlockName,
  ColBlockScale,
  ColArcFit,
  ColSquareCorners,
  ColUtilityStruct,
  ColTreeFeature,
  ColCount
};

}  // namespace

void EditorWindow::ShowFieldToFinishLibrary() {
  m_ModalOpen = true;
  QDialog dialog(this);
  dialog.setObjectName("fieldToFinishLibraryDialog");
  dialog.setWindowTitle("Field-to-Finish Code Library");
  dialog.resize(1290, 560);

  const bool readOnly = ActiveDrawingReadOnly();

  auto* root = new QVBoxLayout(&dialog);
  root->setContentsMargins(14, 12, 14, 12);
  root->setSpacing(10);

  if (readOnly) {
    root->addWidget(new QLabel("This project is open read-only. Changes cannot be applied to the drawing.", &dialog));
  }

  auto* topBar = new QHBoxLayout;
  topBar->addWidget(new QLabel("Library name:", &dialog));
  auto* nameEdit = new QLineEdit(Utf8(m_State.drawing.fieldToFinish.library.name), &dialog);
  nameEdit->setObjectName("f2fLibraryName");
  nameEdit->setEnabled(!readOnly);
  topBar->addWidget(nameEdit, 1);

  auto* autoCheck = new QCheckBox("Auto-run Field-to-Finish on point imports and code edits", &dialog);
  autoCheck->setObjectName("f2fAutoRebuild");
  autoCheck->setChecked(m_State.drawing.fieldToFinish.autoRebuild);
  autoCheck->setEnabled(!readOnly);
  topBar->addWidget(autoCheck);

  topBar->addWidget(new QLabel("Arc labels:", &dialog));
  auto* curveLabelCombo = new QComboBox(&dialog);
  curveLabelCombo->setObjectName("f2fCurveLabels");
  using CurveLabels = DrawingContent::CurveLabelContent;
  curveLabelCombo->addItem("Off", static_cast<int>(CurveLabels::Off));
  curveLabelCombo->addItem("Radius", static_cast<int>(CurveLabels::Radius));
  curveLabelCombo->addItem("Radius, length, delta", static_cast<int>(CurveLabels::RadiusLengthDelta));
  curveLabelCombo->setCurrentIndex(
      curveLabelCombo->findData(static_cast<int>(m_State.drawing.fieldToFinish.curveLabels)));
  curveLabelCombo->setToolTip("The label on each arc drawn without PC/PT codes");
  curveLabelCombo->setEnabled(!readOnly);
  topBar->addWidget(curveLabelCombo);
  root->addLayout(topBar);

  auto* tabs = new QTabWidget(&dialog);
  tabs->setObjectName("f2fLibraryTabs");
  auto* codesTab = new QWidget(tabs);
  auto* codesLayout = new QVBoxLayout(codesTab);
  codesLayout->setContentsMargins(6, 8, 6, 6);
  codesLayout->setSpacing(8);

  auto* filterEdit = new QLineEdit(codesTab);
  filterEdit->setObjectName("f2fLibraryFilter");
  filterEdit->setPlaceholderText("Filter codes by code, layer, or description...");
  filterEdit->setClearButtonEnabled(true);
  codesLayout->addWidget(filterEdit);

  auto* table = new QTableWidget(codesTab);
  table->setObjectName("f2fLibraryTable");
  table->setColumnCount(ColCount);
  table->setHorizontalHeaderLabels({"Code", "Kind", "Layer", "Color", "Linetype", "Full description",
                                    "Breakline", "3D", "Point style", "Block symbol", "Block scale", "Auto arc",
                                    "Square", "Utility", "Tree"});
  table->horizontalHeaderItem(ColArcFit)->setToolTip(
      "Draw shots that lie on a circle as arcs, without PC/PT codes.\n"
      "Hard edge: curb, pavement. Soft edge: shoulder, gravel (3 times the tolerance).");
  table->horizontalHeaderItem(ColSquareCorners)->setToolTip(
      "Square near-90° corners by least squares (building codes). Out-of-tolerance corners are flagged in Field Review.");
  table->horizontalHeaderItem(ColUtilityStruct)->setToolTip(
      "Treat shots as gravity utility structures (rim/invert attributes, pipes, flow arrows, F2FSTRUCTTABLE).");
  table->horizontalHeaderItem(ColTreeFeature)->setToolTip(
      "Treat shots as trees (DBH-scaled symbol, canopy dripline circle, label, F2FTREETABLE).");
  table->verticalHeader()->hide();
  table->verticalHeader()->setDefaultSectionSize(28);
  table->setSelectionBehavior(QAbstractItemView::SelectRows);
  table->setSelectionMode(QAbstractItemView::SingleSelection);
  table->setAlternatingRowColors(true);
  table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
  table->horizontalHeader()->setSectionResizeMode(ColFullDesc, QHeaderView::Stretch);
  table->horizontalHeader()->setStretchLastSection(false);
  codesLayout->addWidget(table, 1);

  // Tree Species & Canopy tab (issue #1867)
  auto* speciesTab = new QWidget(tabs);
  auto* speciesLayout = new QVBoxLayout(speciesTab);
  speciesLayout->setContentsMargins(6, 8, 6, 6);
  speciesLayout->setSpacing(8);

  auto* canopyBar = new QHBoxLayout;
  canopyBar->addWidget(new QLabel("Canopy radius / DBH ratio:", speciesTab));
  auto* canopyRatioSpin = new QDoubleSpinBox(speciesTab);
  canopyRatioSpin->setObjectName("f2fTreeCanopyRatio");
  canopyRatioSpin->setRange(0.0, 20.0);
  canopyRatioSpin->setSingleStep(0.25);
  canopyRatioSpin->setDecimals(2);
  canopyRatioSpin->setSuffix(" ft/in  (0 = explicit dripline only)");
  canopyRatioSpin->setToolTip(
      "Fallback canopy circle radius per inch of DBH (1.0 = 1 ft radius per 1\" DBH, or 0.12 m per 1 cm in metric).\n"
      "Set to 0 to draw canopy circles only when D/DRIP/CAN attributes are shot.");
  canopyRatioSpin->setEnabled(!readOnly);
  canopyBar->addWidget(canopyRatioSpin);
  canopyBar->addStretch();
  speciesLayout->addLayout(canopyBar);

  auto* treeLabelBar = new QHBoxLayout;
  auto* showTreeLabelCheck = new QCheckBox("Show tree labels", speciesTab);
  showTreeLabelCheck->setObjectName("f2fTreeShowLabel");
  showTreeLabelCheck->setToolTip("Draw generated tree MTEXT labels (e.g. 18\" Live Oak) above each tree symbol.");
  showTreeLabelCheck->setEnabled(!readOnly);
  auto* showTreePointLabelCheck = new QCheckBox("Show main point labels on tree shots", speciesTab);
  showTreePointLabelCheck->setObjectName("f2fTreeShowPointLabel");
  showTreePointLabelCheck->setToolTip(
      "Show the standard survey-point label (point #, elevation, raw description) on tree shots.\n"
      "Off by default so tree labels stay clean; enable to display both or turn both off.");
  showTreePointLabelCheck->setEnabled(!readOnly);
  treeLabelBar->addWidget(showTreeLabelCheck);
  treeLabelBar->addSpacing(14);
  treeLabelBar->addWidget(showTreePointLabelCheck);
  treeLabelBar->addStretch();
  speciesLayout->addLayout(treeLabelBar);

  auto* speciesTable = new QTableWidget(speciesTab);
  speciesTable->setObjectName("f2fTreeSpeciesTable");
  speciesTable->setColumnCount(3);
  speciesTable->setHorizontalHeaderLabels({"Abbreviation", "Species name", "Conifer"});
  speciesTable->verticalHeader()->hide();
  speciesTable->verticalHeader()->setDefaultSectionSize(26);
  speciesTable->setSelectionBehavior(QAbstractItemView::SelectRows);
  speciesTable->setSelectionMode(QAbstractItemView::SingleSelection);
  speciesTable->setAlternatingRowColors(true);
  speciesTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
  speciesTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
  speciesTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
  speciesLayout->addWidget(speciesTable, 1);

  auto* speciesBtns = new QHBoxLayout;
  auto* addSpBtn = new QPushButton("Add species", speciesTab);
  auto* delSpBtn = new QPushButton("Remove species", speciesTab);
  auto* resetSpBtn = new QPushButton("Reset default species", speciesTab);
  addSpBtn->setEnabled(!readOnly);
  delSpBtn->setEnabled(!readOnly);
  resetSpBtn->setEnabled(!readOnly);
  speciesBtns->addWidget(addSpBtn);
  speciesBtns->addWidget(delSpBtn);
  speciesBtns->addWidget(resetSpBtn);
  speciesBtns->addStretch();
  speciesLayout->addLayout(speciesBtns);

  tabs->addTab(codesTab, "Field Codes");
  tabs->addTab(speciesTab, "Tree Species && Canopy");
  root->addWidget(tabs, 1);

  auto addSpeciesRow = [&](const f2f::TreeSpeciesEntry& sp) {
    const int r = speciesTable->rowCount();
    speciesTable->insertRow(r);
    auto* cCode = new QTableWidgetItem(Utf8(sp.code));
    auto* cName = new QTableWidgetItem(Utf8(sp.fullName));
    auto* cCon = new QTableWidgetItem;
    cCon->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled | (readOnly ? Qt::NoItemFlags : Qt::ItemIsUserCheckable));
    cCon->setCheckState(sp.conifer ? Qt::Checked : Qt::Unchecked);
    if (readOnly) {
      cCode->setFlags(cCode->flags() & ~Qt::ItemIsEditable);
      cName->setFlags(cName->flags() & ~Qt::ItemIsEditable);
    }
    speciesTable->setItem(r, 0, cCode);
    speciesTable->setItem(r, 1, cName);
    speciesTable->setItem(r, 2, cCon);
  };

  connect(addSpBtn, &QPushButton::clicked, &dialog, [&] {
    addSpeciesRow({"NEW", "New Species", false});
    const int r = speciesTable->rowCount() - 1;
    speciesTable->selectRow(r);
    speciesTable->scrollToItem(speciesTable->item(r, 0));
    speciesTable->editItem(speciesTable->item(r, 0));
  });
  connect(delSpBtn, &QPushButton::clicked, &dialog, [&] {
    const int r = speciesTable->currentRow();
    if (r >= 0) speciesTable->removeRow(r);
  });
  connect(resetSpBtn, &QPushButton::clicked, &dialog, [&] {
    const QSignalBlocker sb(speciesTable);
    speciesTable->setRowCount(0);
    for (const f2f::TreeSpeciesEntry& sp : f2f::DefaultTreeSpecies()) addSpeciesRow(sp);
  });

  auto addEntryRow = [&](const f2f::FieldCodeEntry& e) {
    const int row = table->rowCount();
    table->insertRow(row);

    auto makeText = [&](int col, const std::string& val) {
      auto* item = new QTableWidgetItem(Utf8(val));
      if (readOnly) item->setFlags(item->flags() & ~Qt::ItemIsEditable);
      table->setItem(row, col, item);
    };
    auto makeCheck = [&](int col, bool checked) {
      auto* item = new QTableWidgetItem;
      item->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled | (readOnly ? Qt::NoItemFlags : Qt::ItemIsUserCheckable));
      item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
      table->setItem(row, col, item);
    };

    makeText(ColCode, e.code);
    table->item(row, ColCode)->setData(Qt::UserRole, Utf8(e.labelStyleName));  // no column of its own

    auto* kindCombo = new QComboBox(table);
    kindCombo->addItems({"Point", "Line"});
    kindCombo->setCurrentIndex(e.kind == f2f::FeatureKind::Line ? 1 : 0);
    kindCombo->setEnabled(!readOnly);
    table->setCellWidget(row, ColKind, kindCombo);

    makeText(ColLayer, e.layer);
    makeText(ColColor, e.color);
    makeText(ColLinetype, e.linetype);
    makeText(ColFullDesc, e.fullDescription);
    makeCheck(ColBreakline, e.breakline);
    makeCheck(Col3D, e.connect3d);
    makeText(ColPointStyle, e.pointStyleName);
    makeText(ColBlockName, e.blockName);
    makeText(ColBlockScale, QString::number(e.blockScale, 'g', 17).toStdString());

    auto* arcCombo = new QComboBox(table);
    arcCombo->addItem("Off", static_cast<int>(f2f::ArcFit::Off));
    arcCombo->addItem("Hard edge", static_cast<int>(f2f::ArcFit::HardEdge));
    arcCombo->addItem("Soft edge", static_cast<int>(f2f::ArcFit::SoftEdge));
    arcCombo->setCurrentIndex(arcCombo->findData(static_cast<int>(e.arcFit)));
    arcCombo->setEnabled(!readOnly && e.kind == f2f::FeatureKind::Line);
    table->setCellWidget(row, ColArcFit, arcCombo);
    makeCheck(ColSquareCorners, e.kind == f2f::FeatureKind::Line && e.squareCorners);
    makeCheck(ColUtilityStruct, e.utilityStructure);
    makeCheck(ColTreeFeature, e.treeFeature);
    auto* sqItem = table->item(row, ColSquareCorners);
    if (sqItem && e.kind != f2f::FeatureKind::Line) {
      sqItem->setFlags(sqItem->flags() & ~Qt::ItemIsEnabled);
    }
    connect(kindCombo, qOverload<int>(&QComboBox::currentIndexChanged), arcCombo,
            [readOnly, arcCombo, sqItem](int kind) {
              const bool isLine = (kind == 1);
              arcCombo->setEnabled(!readOnly && isLine);
              if (sqItem) {
                Qt::ItemFlags fl = Qt::ItemIsSelectable | (readOnly ? Qt::NoItemFlags : Qt::ItemIsUserCheckable);
                if (isLine) fl |= Qt::ItemIsEnabled;
                else sqItem->setCheckState(Qt::Unchecked);
                sqItem->setFlags(fl);
              }
            });
  };

  // The remembered typo fixes are not in the table: Field Review adds and removes them. They stay with the drawing
  // whatever happens to the codes here; an imported library can add to them.
  f2f::FieldCodeLibrary remembered;
  remembered.aliases = m_State.drawing.fieldToFinish.library.aliases;

  auto populateTable = [&](const f2f::FieldCodeLibrary& lib) {
    const QSignalBlocker block(table);
    table->setRowCount(0);
    nameEdit->setText(Utf8(lib.name));
    for (const f2f::FieldCodeEntry& e : lib.entries) addEntryRow(e);
    for (const f2f::FieldCodeAlias& a : lib.aliases) remembered.SetAlias(a.fromCode, a.toCode);
    table->resizeColumnsToContents();
    table->setColumnWidth(ColCode, std::max(table->columnWidth(ColCode), 74));
    table->setColumnWidth(ColKind, std::max(table->columnWidth(ColKind), 104));
    table->setColumnWidth(ColBreakline, 74);
    table->setColumnWidth(Col3D, 50);
    table->setColumnWidth(ColBlockScale, 84);
    table->setColumnWidth(ColArcFit, 140);
    table->setColumnWidth(ColSquareCorners, 64);
    table->setColumnWidth(ColUtilityStruct, 60);
    table->setColumnWidth(ColTreeFeature, 52);
    const QSignalBlocker spBlock(speciesTable);
    speciesTable->setRowCount(0);
    const auto& species = lib.treeSpecies.empty() ? f2f::DefaultTreeSpecies() : lib.treeSpecies;
    for (const f2f::TreeSpeciesEntry& sp : species) addSpeciesRow(sp);
    canopyRatioSpin->setValue((std::isfinite(lib.treeCanopyRatio) && lib.treeCanopyRatio >= 0.0) ? lib.treeCanopyRatio : 1.0);
    showTreeLabelCheck->setChecked(lib.treeShowLabel);
    showTreePointLabelCheck->setChecked(lib.treeShowPointLabel);
  };

  auto readRowFromUi = [&](int row, bool allowBlankCode) -> std::optional<f2f::FieldCodeEntry> {
    if (row < 0 || row >= table->rowCount()) return std::nullopt;
    auto cellText = [&](int col) -> std::string {
      auto* item = table->item(row, col);
      return item ? ToUtf8(item->text().trimmed()) : std::string();
    };
    f2f::FieldCodeEntry e;
    e.code = f2f::UpperAscii(cellText(ColCode));
    if (e.code.empty() && !allowBlankCode) return std::nullopt;
    if (auto* combo = qobject_cast<QComboBox*>(table->cellWidget(row, ColKind))) {
      e.kind = combo->currentIndex() == 1 ? f2f::FeatureKind::Line : f2f::FeatureKind::Point;
    }
    e.layer = cellText(ColLayer);
    e.color = cellText(ColColor);
    if (e.color.empty()) e.color = "ByLayer";
    e.linetype = cellText(ColLinetype);
    if (e.linetype.empty()) e.linetype = "ByLayer";
    e.fullDescription = cellText(ColFullDesc);
    e.breakline = table->item(row, ColBreakline) && table->item(row, ColBreakline)->checkState() == Qt::Checked;
    e.connect3d = !table->item(row, Col3D) || table->item(row, Col3D)->checkState() == Qt::Checked;
    e.pointStyleName = cellText(ColPointStyle);
    if (auto* item = table->item(row, ColCode)) e.labelStyleName = ToUtf8(item->data(Qt::UserRole).toString());
    e.blockName = cellText(ColBlockName);
    bool ok = false;
    const double sc = table->item(row, ColBlockScale) ? table->item(row, ColBlockScale)->text().toDouble(&ok) : 1.0;
    e.blockScale = (ok && std::isfinite(sc) && sc > 0.0) ? sc : 1.0;
    if (auto* combo = qobject_cast<QComboBox*>(table->cellWidget(row, ColArcFit));
        combo && e.kind == f2f::FeatureKind::Line)
      e.arcFit = static_cast<f2f::ArcFit>(combo->currentData().toInt());
    e.squareCorners = e.kind == f2f::FeatureKind::Line && table->item(row, ColSquareCorners) &&
                      table->item(row, ColSquareCorners)->checkState() == Qt::Checked;
    e.utilityStructure = table->item(row, ColUtilityStruct) &&
                         table->item(row, ColUtilityStruct)->checkState() == Qt::Checked;
    e.treeFeature = table->item(row, ColTreeFeature) &&
                    table->item(row, ColTreeFeature)->checkState() == Qt::Checked;
    return e;
  };

  auto readLibraryFromUi = [&]() -> f2f::FieldCodeLibrary {
    f2f::FieldCodeLibrary lib;
    lib.name = ToUtf8(nameEdit->text().trimmed());
    if (lib.name.empty()) lib.name = "Custom";
    lib.aliases = remembered.aliases;
    for (int row = 0; row < table->rowCount(); ++row) {
      if (auto entry = readRowFromUi(row, /*allowBlankCode=*/false)) {
        lib.entries.push_back(std::move(*entry));
      }
    }
    lib.treeCanopyRatio = canopyRatioSpin->value();
    lib.treeShowLabel = showTreeLabelCheck->isChecked();
    lib.treeShowPointLabel = showTreePointLabelCheck->isChecked();
    for (int row = 0; row < speciesTable->rowCount(); ++row) {
      auto* cCode = speciesTable->item(row, 0);
      auto* cName = speciesTable->item(row, 1);
      auto* cCon = speciesTable->item(row, 2);
      const std::string code = cCode ? f2f::UpperAscii(ToUtf8(cCode->text().trimmed())) : std::string();
      const std::string full = cName ? ToUtf8(cName->text().trimmed()) : std::string();
      if (!code.empty() && !full.empty()) {
        lib.treeSpecies.push_back({code, full, cCon && cCon->checkState() == Qt::Checked});
      }
    }
    return lib;
  };

  auto applyFilter = [&] {
    const QString needle = filterEdit->text().trimmed();
    for (int row = 0; row < table->rowCount(); ++row) {
      bool match = needle.isEmpty();
      for (int col : {ColCode, ColLayer, ColFullDesc, ColPointStyle, ColBlockName}) {
        if (auto* item = table->item(row, col)) {
          if (item->text().contains(needle, Qt::CaseInsensitive)) {
            match = true;
            break;
          }
        }
      }
      table->setRowHidden(row, !match);
    }
  };
  connect(filterEdit, &QLineEdit::textChanged, &dialog, applyFilter);

  auto* rowTools = new QHBoxLayout;
  auto* addBtn = new QPushButton("Add code", &dialog);
  auto* dupBtn = new QPushButton("Duplicate", &dialog);
  auto* delBtn = new QPushButton("Remove", &dialog);
  auto* resetBtn = new QPushButton("Reset to defaults", &dialog);
  auto* importBtn = new QPushButton("Import…", &dialog);
  importBtn->setObjectName("f2fImportLibrary");
  importBtn->setToolTip("Import Excel .xlsx, Google Sheets .csv, Carlson .fld, Civil 3D .fdb_x/.f2f_x/Desc Keys, or GoSurvey JSON");
  auto* exportBtn = new QPushButton("Export…", &dialog);
  exportBtn->setObjectName("f2fExportLibrary");
  auto* templateBtn = new QPushButton("Template Creator…", &dialog);
  templateBtn->setObjectName("f2fOpenTemplateCreator");
  templateBtn->setToolTip("Open the Field-to-Finish Template Creator window (F2FTEMPLATE)");
  auto* saveUserBtn = new QPushButton("Save as user default", &dialog);
  auto* saveProjBtn = new QPushButton("Save to project", &dialog);
  auto* relinkBtn = new QPushButton("Re-link detached", &dialog);
  auto* surfaceBtn = new QPushButton("Create / Link Surface", &dialog);

  addBtn->setEnabled(!readOnly);
  dupBtn->setEnabled(!readOnly);
  delBtn->setEnabled(!readOnly);
  resetBtn->setEnabled(!readOnly);
  importBtn->setEnabled(!readOnly);
  relinkBtn->setEnabled(!readOnly && !m_State.drawing.fieldToFinish.detachedKeys.empty());
  surfaceBtn->setEnabled(!readOnly && !m_State.blockEditActive);

  const std::uint32_t activeProjUid = ActiveOrHomeProjectUid(m_State);
  bool projectWritable = false;
  for (const auto& s : m_State.openProjects) {
    if (s.uid == activeProjUid && !s.readOnly) {
      projectWritable = true;
      break;
    }
  }
  saveProjBtn->setEnabled(projectWritable);

  rowTools->addWidget(addBtn);
  rowTools->addWidget(dupBtn);
  rowTools->addWidget(delBtn);
  rowTools->addWidget(resetBtn);
  rowTools->addWidget(importBtn);
  rowTools->addWidget(exportBtn);
  rowTools->addWidget(templateBtn);
  rowTools->addStretch();
  rowTools->addWidget(relinkBtn);
  rowTools->addWidget(surfaceBtn);
  rowTools->addWidget(saveUserBtn);
  rowTools->addWidget(saveProjBtn);
  root->addLayout(rowTools);

  connect(addBtn, &QPushButton::clicked, &dialog, [&] {
    f2f::FieldCodeEntry e;
    e.code = "NEW";
    e.kind = f2f::FeatureKind::Line;
    e.layer = "0";
    addEntryRow(e);
    const int r = table->rowCount() - 1;
    table->selectRow(r);
    table->scrollToItem(table->item(r, ColCode));
    table->editItem(table->item(r, ColCode));
  });

  connect(dupBtn, &QPushButton::clicked, &dialog, [&] {
    const int r = table->currentRow();
    if (auto copy = readRowFromUi(r, /*allowBlankCode=*/true)) {
      copy->code = copy->code.empty() ? "NEW_COPY" : (copy->code + "_COPY");
      addEntryRow(*copy);
      table->selectRow(table->rowCount() - 1);
    }
  });

  connect(delBtn, &QPushButton::clicked, &dialog, [&] {
    const int r = table->currentRow();
    if (r >= 0) table->removeRow(r);
  });

  connect(resetBtn, &QPushButton::clicked, &dialog, [&] {
    if (QMessageBox::question(&dialog, "Reset code library",
                              "Replace the current table with GoSurvey's built-in default codes?",
                              QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) {
      return;
    }
    populateTable(f2f::DefaultFieldCodeLibrary());
    applyFilter();
  });

  connect(importBtn, &QPushButton::clicked, &dialog, [&] {
    const QString file = QtFilePicker::getOpenFileName(
        &dialog, "Import Field-to-Finish Code Library", BundledFieldCodeTemplatesDir(),
        "All supported code libraries (*.xlsx *.fld *.fdb_x *.f2f_x *.xml *.csv *.json);;"
        "Excel / Google Sheets Workbook (*.xlsx);;"
        "Carlson Field-to-Finish (*.fld);;"
        "Civil 3D Figure Prefix / Linework / Desc Keys (*.fdb_x *.f2f_x *.xml *.csv);;"
        "GoSurvey JSON (*.json);;All files (*)");
    if (file.isEmpty()) return;

    f2f::FieldCodeLibrary imported;
    QString summary, err;
    if (!ImportFieldToFinishLibraryFromFile(file, &imported, &summary, &err)) {
      QMessageBox::warning(&dialog, "Import failed", err);
      return;
    }

    QMessageBox modeBox(QMessageBox::Question, "Import Code Library",
                        summary + "\n\nMerge imported codes into the current table, or replace it?",
                        QMessageBox::NoButton, &dialog);
    auto* mergeBtn = modeBox.addButton("Merge", QMessageBox::AcceptRole);
    auto* replaceBtn = modeBox.addButton("Replace", QMessageBox::DestructiveRole);
    modeBox.addButton(QMessageBox::Cancel);
    modeBox.setDefaultButton(mergeBtn);
    modeBox.exec();

    if (modeBox.clickedButton() == mergeBtn) {
      f2f::FieldCodeLibrary merged = readLibraryFromUi();
      for (const f2f::FieldCodeEntry& incoming : imported.entries) {
        bool updated = false;
        for (f2f::FieldCodeEntry& existing : merged.entries) {
          if (f2f::CodeEqualsIgnoreCase(existing.code, incoming.code)) {
            existing = incoming;
            updated = true;
            break;
          }
        }
        if (!updated) merged.entries.push_back(incoming);
      }
      for (const f2f::FieldCodeAlias& a : imported.aliases) merged.SetAlias(a.fromCode, a.toCode);
      for (const f2f::TreeSpeciesEntry& sp : imported.treeSpecies) {
        bool updated = false;
        for (f2f::TreeSpeciesEntry& ex : merged.treeSpecies) {
          if (f2f::CodeEqualsIgnoreCase(ex.code, sp.code)) {
            ex = sp;
            updated = true;
            break;
          }
        }
        if (!updated) merged.treeSpecies.push_back(sp);
      }
      populateTable(merged);
      applyFilter();
    } else if (modeBox.clickedButton() == replaceBtn) {
      populateTable(imported);
      applyFilter();
    }
  });

  connect(exportBtn, &QPushButton::clicked, &dialog, [&] {
    const QString file = QtFilePicker::getSaveFileName(
        &dialog, "Export Field-to-Finish Code Library", "field-codes.xlsx",
        "Excel Workbook (*.xlsx);;Google Sheets / Excel CSV (*.csv);;GoSurvey Code Library (*.json);;All files (*)");
    if (file.isEmpty()) return;
    QString err;
    if (ExportFieldToFinishLibraryToFile(file, readLibraryFromUi(), &err)) {
      QMessageBox::information(&dialog, "Exported", "Saved Field-to-Finish code library.");
    } else {
      QMessageBox::warning(&dialog, "Export failed", err);
    }
  });

  connect(templateBtn, &QPushButton::clicked, &dialog, [&] {
    m_State.showFieldToFinishTemplateWindow = true;
    dialog.reject();
  });

  connect(saveUserBtn, &QPushButton::clicked, &dialog, [&] {
    std::string err;
    if (SaveFieldToFinishLibraryToUserDefault(readLibraryFromUi(), &err)) {
      QMessageBox::information(&dialog, "Saved user default",
                               "Saved as your default Field-to-Finish code library for new drawings.");
    } else {
      QMessageBox::warning(&dialog, "Save failed", Utf8(err));
    }
  });

  connect(saveProjBtn, &QPushButton::clicked, &dialog, [&] {
    std::string err;
    if (SaveFieldToFinishLibraryToProject(activeProjUid, readLibraryFromUi(), &err)) {
      QMessageBox::information(&dialog, "Saved to project",
                               "Saved the Field-to-Finish code library to the project.");
    } else {
      QMessageBox::warning(&dialog, "Save failed", Utf8(err));
    }
  });

  connect(relinkBtn, &QPushButton::clicked, &dialog, [&] {
    RelinkAndRebuildFieldToFinish(m_State, &m_Log);
    relinkBtn->setEnabled(false);
    Refresh();
  });

  connect(surfaceBtn, &QPushButton::clicked, &dialog, [&] {
    if (readOnly) return;
    CreateOrLinkFieldToFinishSurface(m_State, {}, &m_Log);
    Refresh();
  });

  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
  auto* applyBtn = buttons->addButton("Apply && Rebuild", QDialogButtonBox::AcceptRole);
  applyBtn->setObjectName("f2fApplyRebuild");
  applyBtn->setProperty("primaryAction", true);
  applyBtn->setEnabled(!readOnly);
  root->addWidget(buttons);

  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  connect(applyBtn, &QPushButton::clicked, &dialog, [&] {
    if (readOnly) return;
    PushUndoSnapshot(m_State, "Update Field-to-Finish code library");
    m_State.drawing.fieldToFinish.library = readLibraryFromUi();
    m_State.drawing.fieldToFinish.autoRebuild = autoCheck->isChecked();
    m_State.drawing.fieldToFinish.curveLabels =
        static_cast<DrawingContent::CurveLabelContent>(curveLabelCombo->currentData().toInt());
    RebuildFieldToFinish(m_State, &m_Log, /*forceEvenIfAutoOff=*/true, /*syncLayerStyles=*/true);
    dialog.accept();
  });

  populateTable(m_State.drawing.fieldToFinish.library);
  dialog.exec();
  m_ModalOpen = false;
  Refresh();
}

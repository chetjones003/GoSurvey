// Field-to-Finish Template Creator window (issue #1860).
#include "EditorWindow.hpp"

#include <GoSurvey/Survey/FieldToFinish.hpp>

#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QTableWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <cmath>
#include <optional>
#include <set>
#include <unordered_map>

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
  ColCount
};

f2f::FieldCodeEntry MakeLine(const char* code, const char* desc, const char* layer, const char* lt, bool breakline,
                             bool connect3d = true) {
  f2f::FieldCodeEntry e;
  e.code = code;
  e.fullDescription = desc;
  e.layer = layer;
  e.color = "ByLayer";
  e.linetype = lt;
  e.kind = f2f::FeatureKind::Line;
  e.breakline = breakline;
  e.connect3d = connect3d;
  return e;
}

f2f::FieldCodeEntry MakePoint(const char* code, const char* desc, const char* layer) {
  f2f::FieldCodeEntry e;
  e.code = code;
  e.fullDescription = desc;
  e.layer = layer;
  e.color = "ByLayer";
  e.linetype = "ByLayer";
  e.kind = f2f::FeatureKind::Point;
  e.breakline = false;
  e.connect3d = true;
  return e;
}

f2f::FieldCodeLibrary RoadwayPreset() {
  f2f::FieldCodeLibrary lib;
  lib.name = "Roadway & Curb Template";
  lib.entries = {
      MakeLine("EP", "Edge of Pavement", "V-ROAD-EDGE", "ByLayer", true),
      MakeLine("TBC", "Top Back of Curb", "V-ROAD-CURB", "ByLayer", true),
      MakeLine("TC", "Top of Curb", "V-ROAD-CURB", "ByLayer", true),
      MakeLine("FL", "Flow Line", "V-ROAD-GUTR", "ByLayer", true),
      MakeLine("LIP", "Lip of Gutter", "V-ROAD-CURB", "ByLayer", true),
      MakeLine("CL", "Centerline", "V-ROAD-CNTR", "CENTER", true),
      MakeLine("CROWN", "Road Crown", "V-ROAD-CRWN", "ByLayer", true),
      MakeLine("SHLD", "Shoulder", "V-ROAD-SHLD", "ByLayer", true),
      MakeLine("SW", "Sidewalk", "V-ROAD-SWLK", "ByLayer", true),
      MakeLine("DWY", "Driveway", "V-ROAD-DRWY", "ByLayer", true),
      MakeLine("GUARD", "Guardrail", "V-ROAD-GRDR", "ByLayer", false),
      MakeLine("STRIPE", "Pavement Marking", "V-ROAD-MRKG", "DASHED", false, false),
      MakePoint("SIGN", "Traffic Sign", "V-SITE-SIGN"),
      MakePoint("LP", "Light Pole", "V-LITE-POLE"),
  };
  return lib;
}

f2f::FieldCodeLibrary UtilityPreset() {
  f2f::FieldCodeLibrary lib;
  lib.name = "Utilities & Drainage Template";
  lib.entries = {
      MakePoint("SSMH", "Sanitary Sewer Manhole", "V-SSWR-STRC"),
      MakePoint("STMH", "Storm Manhole", "V-STRM-STRC"),
      MakePoint("CB", "Catch Basin", "V-STRM-STRC"),
      MakePoint("HYD", "Fire Hydrant", "V-DOMW-HYDR"),
      MakePoint("WV", "Water Valve", "V-DOMW-VALV"),
      MakePoint("WM", "Water Meter", "V-DOMW-METR"),
      MakePoint("PP", "Power Pole", "V-POWR-POLE"),
      MakeLine("CULV", "Culvert Invert", "V-STRM-CULV", "ByLayer", true),
      MakeLine("DITCH", "Ditch Flow Line", "V-TOPO-DTCH", "ByLayer", true),
      MakeLine("SWALE", "Swale Flow Line", "V-TOPO-DTCH", "ByLayer", true),
      MakeLine("OHW", "Overhead Wire", "V-POWR-OHLN", "DASHED", false, false),
      MakeLine("GAS", "Gas Line Mark", "V-NGAS-PIPE", "DASHED", false, false),
      MakeLine("ELEC", "Underground Electric", "V-POWR-UGLN", "DASHED", false, false),
      MakeLine("TEL", "Telecom / Fiber Mark", "V-COMM-UGLN", "DASHED", false, false),
  };
  return lib;
}

f2f::FieldCodeLibrary BoundaryPreset() {
  f2f::FieldCodeLibrary lib;
  lib.name = "Boundary & Control Template";
  lib.entries = {
      MakePoint("MON", "Monument", "V-PROP-MONU"),
      MakePoint("IP", "Iron Pin", "V-PROP-MONU"),
      MakePoint("IRF", "Iron Rod Found", "V-PROP-MONU"),
      MakePoint("IRS", "Iron Rod Set", "V-PROP-MONU"),
      MakePoint("PKN", "PK Nail", "V-PROP-MONU"),
      MakePoint("MAG", "Mag Nail", "V-PROP-MONU"),
      MakePoint("BM", "Benchmark", "V-CTRL-BNCH"),
      MakeLine("FNC", "Fence", "V-SITE-FENC", "DASHED", false),
      MakeLine("BLDG", "Building", "V-BLDG", "ByLayer", false),
      MakeLine("WALL", "Retaining Wall", "V-SITE-WALL", "ByLayer", true),
  };
  return lib;
}

}  // namespace

void EditorWindow::ShowFieldToFinishTemplateCreator() {
  m_ModalOpen = true;
  QDialog dialog(this);
  dialog.setObjectName("fieldToFinishTemplateCreatorDialog");
  dialog.setWindowTitle("Field-to-Finish Template Creator");
  dialog.resize(1080, 660);

  const bool readOnly = ActiveDrawingReadOnly();
  const std::uint32_t activeProjUid = ActiveOrHomeProjectUid(m_State);
  bool projectWritable = false;
  for (const auto& s : m_State.openProjects) {
    if (s.uid == activeProjUid && !s.readOnly) {
      projectWritable = true;
      break;
    }
  }

  auto* root = new QVBoxLayout(&dialog);
  root->setContentsMargins(14, 12, 14, 12);
  root->setSpacing(10);

  // Header: template set name + starter preset loader.
  auto* headerRow = new QHBoxLayout;
  headerRow->addWidget(new QLabel("Template set name:", &dialog));
  auto* nameEdit = new QLineEdit(Utf8(m_State.drawing.fieldToFinish.library.name), &dialog);
  nameEdit->setObjectName("f2fTemplateName");
  headerRow->addWidget(nameEdit, 1);

  headerRow->addWidget(new QLabel("Load starter preset:", &dialog));
  auto* presetCombo = new QComboBox(&dialog);
  presetCombo->setObjectName("f2fTemplatePreset");
  presetCombo->addItems({"Current Drawing Library", "GoSurvey Standard Topo", "Roadway & Curb",
                         "Utilities & Drainage", "Boundary & Control", "Blank Template"});
  auto* loadPresetBtn = new QPushButton("Load Preset", &dialog);
  headerRow->addWidget(presetCombo);
  headerRow->addWidget(loadPresetBtn);
  root->addLayout(headerRow);

  auto* tabs = new QTabWidget(&dialog);
  tabs->setObjectName("f2fTemplateTabs");
  root->addWidget(tabs, 1);

  // =========================================================================
  // Tab 1: Feature Codes editor + discipline quick-add + live validation
  // =========================================================================
  auto* codesTab = new QWidget(tabs);
  auto* codesLayout = new QVBoxLayout(codesTab);
  codesLayout->setContentsMargins(8, 8, 8, 8);
  codesLayout->setSpacing(8);

  auto* validationLabel = new QLabel(codesTab);
  validationLabel->setObjectName("f2fTemplateValidation");
  validationLabel->setWordWrap(true);
  codesLayout->addWidget(validationLabel);

  auto* table = new QTableWidget(codesTab);
  table->setObjectName("f2fTemplateTable");
  table->setColumnCount(ColCount);
  table->setHorizontalHeaderLabels({"Code", "Kind", "Layer", "Color", "Linetype", "Full Description",
                                    "Breakline", "3D", "Point Style", "Block Symbol", "Block Scale"});
  table->setSelectionBehavior(QAbstractItemView::SelectRows);
  table->setSelectionMode(QAbstractItemView::SingleSelection);
  table->setAlternatingRowColors(true);
  table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
  table->horizontalHeader()->setStretchLastSection(true);
  codesLayout->addWidget(table, 1);

  auto* tableTools = new QHBoxLayout;
  auto* addRowBtn = new QPushButton("Add Code", codesTab);
  auto* dupRowBtn = new QPushButton("Duplicate", codesTab);
  auto* delRowBtn = new QPushButton("Remove", codesTab);
  auto* addRoadBtn = new QPushButton("+ Roadway", codesTab);
  auto* addUtilBtn = new QPushButton("+ Utilities", codesTab);
  auto* addBndBtn = new QPushButton("+ Boundary", codesTab);
  tableTools->addWidget(addRowBtn);
  tableTools->addWidget(dupRowBtn);
  tableTools->addWidget(delRowBtn);
  tableTools->addSpacing(12);
  tableTools->addWidget(new QLabel("Quick-add group:", codesTab));
  tableTools->addWidget(addRoadBtn);
  tableTools->addWidget(addUtilBtn);
  tableTools->addWidget(addBndBtn);
  tableTools->addStretch();
  codesLayout->addLayout(tableTools);

  tabs->addTab(codesTab, "1. Feature Codes");

  // =========================================================================
  // Tab 2: Live Code Tester (test sample field shots against this template)
  // =========================================================================
  auto* testerTab = new QWidget(tabs);
  auto* testerLayout = new QVBoxLayout(testerTab);
  testerLayout->setContentsMargins(8, 8, 8, 8);
  testerLayout->setSpacing(8);

  testerLayout->addWidget(
      new QLabel("Type sample field descriptions (one shot per line) to preview how this template parses codes, "
                 "control flags (BEG/B, END/E, CLO/CLS/C, PC, PT), string numbers, layers, and expanded descriptions:",
                 testerTab));

  auto* sampleEdit = new QPlainTextEdit(testerTab);
  sampleEdit->setObjectName("f2fTemplateSampleInput");
  sampleEdit->setMaximumHeight(140);
  sampleEdit->setPlainText("EP1 BEG\nEP1 PC\nEP1 PT END / HYD\nB TBC2\nTREE 18 OAK\nBLDG1 CLO\nUNKNOWN99");
  testerLayout->addWidget(sampleEdit);

  auto* previewTable = new QTableWidget(testerTab);
  previewTable->setObjectName("f2fTemplatePreviewTable");
  previewTable->setColumnCount(7);
  previewTable->setHorizontalHeaderLabels(
      {"Shot", "Code & String", "Control Flags", "Status", "Kind / Layer", "Breakline / 3D", "Expanded Description"});
  previewTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
  previewTable->setAlternatingRowColors(true);
  previewTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
  previewTable->horizontalHeader()->setStretchLastSection(true);
  testerLayout->addWidget(previewTable, 1);

  tabs->addTab(testerTab, "2. Live Code Tester");

  // =========================================================================
  // Tab 3: Excel, Google Sheets & Third-Party Spreadsheets
  // =========================================================================
  auto* sheetsTab = new QWidget(tabs);
  auto* sheetsLayout = new QVBoxLayout(sheetsTab);
  sheetsLayout->setContentsMargins(12, 12, 12, 12);
  sheetsLayout->setSpacing(12);

  auto* shippedGroup = new QGroupBox("Shipped Excel & Google Sheets Templates", sheetsTab);
  auto* shippedLayout = new QVBoxLayout(shippedGroup);
  const QString templatesDir = BundledFieldCodeTemplatesDir();
  auto* shippedText = new QLabel(
      "GoSurvey ships ready-to-edit spreadsheet templates so survey crews and CAD managers can maintain firm-wide "
      "template sets in Microsoft Excel or Google Sheets:\n\n"
      "  • GoSurvey-Field-Code-Template.xlsx — Microsoft Excel workbook with dropdown validation, frozen headers, "
      "instructions, and starter codes.\n"
      "  • GoSurvey-Field-Code-Template-Google-Sheets.xlsx — Upload to Google Sheets (File → Import → Upload), "
      "share with crews, and download as .xlsx or .csv.\n"
      "  • GoSurvey-Field-Code-Template-Google-Sheets.csv — Lightweight UTF-8 CSV ready for 1-click import.\n\n"
      "Folder: " +
          (templatesDir.isEmpty() ? QStringLiteral("(not found in runtime resources)") : templatesDir),
      shippedGroup);
  shippedText->setWordWrap(true);
  shippedLayout->addWidget(shippedText);

  auto* openFolderBtn = new QPushButton("Open Shipped Templates Folder", shippedGroup);
  openFolderBtn->setObjectName("f2fOpenTemplatesFolder");
  openFolderBtn->setEnabled(!templatesDir.isEmpty());
  shippedLayout->addWidget(openFolderBtn, 0, Qt::AlignLeft);
  sheetsLayout->addWidget(shippedGroup);

  auto* xferGroup = new QGroupBox("Export or Import This Template Set", sheetsTab);
  auto* xferLayout = new QHBoxLayout(xferGroup);
  auto* exportXlsxBtn = new QPushButton("Export Excel Workbook (.xlsx)…", xferGroup);
  auto* exportCsvBtn = new QPushButton("Export Google Sheets CSV (.csv)…", xferGroup);
  auto* exportJsonBtn = new QPushButton("Export GoSurvey JSON (.json)…", xferGroup);
  auto* importAnyBtn = new QPushButton("Import Excel / CSV / Carlson / Civil 3D…", xferGroup);
  xferLayout->addWidget(exportXlsxBtn);
  xferLayout->addWidget(exportCsvBtn);
  xferLayout->addWidget(exportJsonBtn);
  xferLayout->addWidget(importAnyBtn);
  xferLayout->addStretch();
  sheetsLayout->addWidget(xferGroup);
  sheetsLayout->addStretch();

  tabs->addTab(sheetsTab, "3. Excel & Google Sheets");

  // =========================================================================
  // Shared table helpers
  // =========================================================================
  auto addEntryRow = [&](const f2f::FieldCodeEntry& e) {
    const int row = table->rowCount();
    table->insertRow(row);
    auto makeText = [&](int col, const std::string& val) {
      table->setItem(row, col, new QTableWidgetItem(Utf8(val)));
    };
    auto makeCheck = [&](int col, bool checked) {
      auto* item = new QTableWidgetItem;
      item->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
      item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
      table->setItem(row, col, item);
    };

    makeText(ColCode, e.code);
    auto* kindCombo = new QComboBox(table);
    kindCombo->addItems({"Point", "Line"});
    kindCombo->setCurrentIndex(e.kind == f2f::FeatureKind::Line ? 1 : 0);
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
    e.blockName = cellText(ColBlockName);
    bool ok = false;
    const double sc = table->item(row, ColBlockScale) ? table->item(row, ColBlockScale)->text().toDouble(&ok) : 1.0;
    e.blockScale = (ok && std::isfinite(sc) && sc > 0.0) ? sc : 1.0;
    return e;
  };

  auto readLibraryFromUi = [&]() -> f2f::FieldCodeLibrary {
    f2f::FieldCodeLibrary lib;
    lib.name = ToUtf8(nameEdit->text().trimmed());
    if (lib.name.empty()) lib.name = "Custom Template";
    for (int row = 0; row < table->rowCount(); ++row) {
      if (auto entry = readRowFromUi(row, /*allowBlankCode=*/false)) {
        lib.entries.push_back(std::move(*entry));
      }
    }
    return lib;
  };

  auto updateValidationAndTester = [&] {
    int blankCodes = 0;
    int missingLayers = 0;
    std::unordered_map<std::string, int> counts;
    for (int row = 0; row < table->rowCount(); ++row) {
      auto e = readRowFromUi(row, /*allowBlankCode=*/true);
      if (!e) continue;
      if (e->code.empty()) {
        ++blankCodes;
      } else {
        ++counts[e->code];
        if (e->layer.empty()) ++missingLayers;
      }
    }
    QStringList dupList;
    for (const auto& [code, n] : counts) {
      if (n > 1) dupList.push_back(Utf8(code));
    }
    dupList.sort();

    const int validCodes = static_cast<int>(counts.size());
    QStringList notices;
    if (!dupList.isEmpty()) notices.push_back("Duplicate code(s): " + dupList.join(", "));
    if (blankCodes > 0) notices.push_back(QString("%1 blank code row(s) will be skipped").arg(blankCodes));
    if (missingLayers > 0) notices.push_back(QString("%1 code(s) have empty layer (will use \"0\")").arg(missingLayers));

    if (notices.isEmpty()) {
      validationLabel->setText(
          QString("Valid template set: %1 unique code(s) ready to apply or export.").arg(validCodes));
    } else {
      validationLabel->setText(QString("%1 code(s) — %2").arg(validCodes).arg(notices.join(" · ")));
    }

    // Update live tester table.
    const f2f::FieldCodeLibrary lib = readLibraryFromUi();
    previewTable->setRowCount(0);
    const QStringList lines = sampleEdit->toPlainText().split('\n');
    int shotNo = 1;
    for (const QString& rawLine : lines) {
      const QString trimmed = rawLine.trimmed();
      if (trimmed.isEmpty()) continue;
      const auto actions = f2f::ParseFieldRawDescription(ToUtf8(trimmed), lib);
      if (actions.empty()) {
        const int r = previewTable->rowCount();
        previewTable->insertRow(r);
        previewTable->setItem(r, 0, new QTableWidgetItem(QString("#%1: %2").arg(shotNo).arg(trimmed)));
        previewTable->setItem(r, 3, new QTableWidgetItem("No code parsed"));
      }
      for (const f2f::ParsedCodeAction& act : actions) {
        const int r = previewTable->rowCount();
        previewTable->insertRow(r);
        previewTable->setItem(r, 0, new QTableWidgetItem(QString("#%1: %2").arg(shotNo).arg(trimmed)));
        const QString codeStr = Utf8(act.code) + (act.stringNumber.empty() ? QString() : ":" + Utf8(act.stringNumber));
        previewTable->setItem(r, 1, new QTableWidgetItem(codeStr));
        QStringList flags;
        if (act.begin) flags << "BEG";
        if (act.end) flags << "END";
        if (act.close) flags << "CLO";
        if (act.beginCurve) flags << "PC";
        if (act.endCurve) flags << "PT";
        previewTable->setItem(r, 2, new QTableWidgetItem(flags.isEmpty() ? "-" : flags.join(" ")));

        if (const f2f::FieldCodeEntry* entry = lib.Find(act.code)) {
          previewTable->setItem(r, 3, new QTableWidgetItem("Matched"));
          const QString kindLayer =
              QString("%1 · %2")
                  .arg(entry->kind == f2f::FeatureKind::Line ? "Line" : "Point")
                  .arg(entry->layer.empty() ? QString("0") : Utf8(entry->layer));
          previewTable->setItem(r, 4, new QTableWidgetItem(kindLayer));
          previewTable->setItem(r, 5,
                                new QTableWidgetItem(QString("%1 / %2")
                                                         .arg(entry->breakline ? "Breakline" : "Normal")
                                                         .arg(entry->connect3d ? "3D" : "2D")));
          std::string desc = entry->fullDescription;
          if (!act.notes.empty() && !desc.empty()) desc += " " + act.notes;
          else if (desc.empty()) desc = act.notes;
          previewTable->setItem(r, 6, new QTableWidgetItem(Utf8(desc)));
        } else {
          previewTable->setItem(r, 3, new QTableWidgetItem("Unmatched (will flag in Field Review)"));
          previewTable->setItem(r, 4, new QTableWidgetItem("-"));
          previewTable->setItem(r, 5, new QTableWidgetItem("-"));
          previewTable->setItem(r, 6, new QTableWidgetItem(Utf8(act.notes)));
        }
      }
      ++shotNo;
    }
    previewTable->resizeColumnsToContents();
  };

  auto populateTable = [&](const f2f::FieldCodeLibrary& lib) {
    const QSignalBlocker block(table);
    table->setRowCount(0);
    nameEdit->setText(Utf8(lib.name));
    for (const f2f::FieldCodeEntry& e : lib.entries) addEntryRow(e);
    table->resizeColumnsToContents();
    updateValidationAndTester();
  };

  auto mergeGroupIntoTable = [&](const f2f::FieldCodeLibrary& group) {
    f2f::FieldCodeLibrary cur = readLibraryFromUi();
    for (const f2f::FieldCodeEntry& incoming : group.entries) {
      bool exists = false;
      for (const f2f::FieldCodeEntry& existing : cur.entries) {
        if (f2f::CodeEqualsIgnoreCase(existing.code, incoming.code)) {
          exists = true;
          break;
        }
      }
      if (!exists) cur.entries.push_back(incoming);
    }
    populateTable(cur);
  };

  connect(table, &QTableWidget::itemChanged, &dialog, [&](QTableWidgetItem*) { updateValidationAndTester(); });
  connect(sampleEdit, &QPlainTextEdit::textChanged, &dialog, updateValidationAndTester);
  connect(tabs, &QTabWidget::currentChanged, &dialog, [&](int) { updateValidationAndTester(); });

  connect(loadPresetBtn, &QPushButton::clicked, &dialog, [&] {
    switch (presetCombo->currentIndex()) {
      case 0: populateTable(m_State.drawing.fieldToFinish.library); break;
      case 1: populateTable(f2f::DefaultFieldCodeLibrary()); break;
      case 2: populateTable(RoadwayPreset()); break;
      case 3: populateTable(UtilityPreset()); break;
      case 4: populateTable(BoundaryPreset()); break;
      default: {
        f2f::FieldCodeLibrary blank;
        blank.name = "Custom Template";
        populateTable(blank);
        break;
      }
    }
  });

  connect(addRowBtn, &QPushButton::clicked, &dialog, [&] {
    addEntryRow(MakeLine("NEW", "", "0", "ByLayer", false));
    const int r = table->rowCount() - 1;
    table->selectRow(r);
    table->scrollToItem(table->item(r, ColCode));
    table->editItem(table->item(r, ColCode));
    updateValidationAndTester();
  });

  connect(dupRowBtn, &QPushButton::clicked, &dialog, [&] {
    const int r = table->currentRow();
    if (auto copy = readRowFromUi(r, /*allowBlankCode=*/true)) {
      copy->code = copy->code.empty() ? "NEW_COPY" : (copy->code + "_COPY");
      addEntryRow(*copy);
      table->selectRow(table->rowCount() - 1);
      updateValidationAndTester();
    }
  });

  connect(delRowBtn, &QPushButton::clicked, &dialog, [&] {
    const int r = table->currentRow();
    if (r >= 0) {
      table->removeRow(r);
      updateValidationAndTester();
    }
  });

  connect(addRoadBtn, &QPushButton::clicked, &dialog, [&] { mergeGroupIntoTable(RoadwayPreset()); });
  connect(addUtilBtn, &QPushButton::clicked, &dialog, [&] { mergeGroupIntoTable(UtilityPreset()); });
  connect(addBndBtn, &QPushButton::clicked, &dialog, [&] { mergeGroupIntoTable(BoundaryPreset()); });

  connect(openFolderBtn, &QPushButton::clicked, &dialog, [&] {
    if (!templatesDir.isEmpty()) QDesktopServices::openUrl(QUrl::fromLocalFile(templatesDir));
  });

  auto doExport = [&](const QString& title, const QString& defaultName, const QString& filter) {
    const QString file = QFileDialog::getSaveFileName(&dialog, title, defaultName, filter);
    if (file.isEmpty()) return;
    QString err;
    if (ExportFieldToFinishLibraryToFile(file, readLibraryFromUi(), &err)) {
      QMessageBox::information(&dialog, "Template exported",
                               "Saved Field-to-Finish template set to:\n" + file);
    } else {
      QMessageBox::warning(&dialog, "Export failed", err);
    }
  };

  connect(exportXlsxBtn, &QPushButton::clicked, &dialog, [&] {
    doExport("Export Excel Template Set", "GoSurvey-Field-Codes.xlsx",
             "Excel Workbook (*.xlsx);;All files (*)");
  });
  connect(exportCsvBtn, &QPushButton::clicked, &dialog, [&] {
    doExport("Export Google Sheets CSV Template", "GoSurvey-Field-Codes.csv",
             "CSV (Google Sheets / Excel) (*.csv);;All files (*)");
  });
  connect(exportJsonBtn, &QPushButton::clicked, &dialog, [&] {
    doExport("Export GoSurvey JSON Code Library", "GoSurvey-Field-Codes.json",
             "GoSurvey Code Library (*.json);;All files (*)");
  });

  connect(importAnyBtn, &QPushButton::clicked, &dialog, [&] {
    const QString file = QFileDialog::getOpenFileName(
        &dialog, "Import Template Set or Code Library", templatesDir,
        "All supported templates (*.xlsx *.csv *.json *.fld *.fdb_x *.f2f_x *.xml);;"
        "Excel / Google Sheets Workbook (*.xlsx);;"
        "CSV Template / Civil 3D Desc Keys (*.csv);;"
        "GoSurvey JSON (*.json);;"
        "Carlson Field-to-Finish (*.fld);;"
        "Civil 3D XML (*.fdb_x *.f2f_x *.xml);;"
        "All files (*)");
    if (file.isEmpty()) return;
    f2f::FieldCodeLibrary imported;
    QString summary, err;
    if (!ImportFieldToFinishLibraryFromFile(file, &imported, &summary, &err)) {
      QMessageBox::warning(&dialog, "Import failed", err);
      return;
    }
    QMessageBox modeBox(QMessageBox::Question, "Import Template Set",
                        summary + "\n\nMerge into this template set, or replace it?",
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
      populateTable(merged);
    } else if (modeBox.clickedButton() == replaceBtn) {
      populateTable(imported);
    }
  });

  // =========================================================================
  // Bottom bar: save defaults / apply to drawing / close
  // =========================================================================
  auto* bottomRow = new QHBoxLayout;
  auto* saveUserBtn = new QPushButton("Save as User Default", &dialog);
  auto* saveProjBtn = new QPushButton("Save to Project", &dialog);
  saveProjBtn->setEnabled(projectWritable);
  auto* applyBtn = new QPushButton("Apply to Drawing && Rebuild", &dialog);
  applyBtn->setObjectName("f2fTemplateApply");
  applyBtn->setProperty("primaryAction", true);
  applyBtn->setEnabled(!readOnly && !m_State.blockEditActive);
  auto* closeBtn = new QPushButton("Close", &dialog);

  bottomRow->addWidget(saveUserBtn);
  bottomRow->addWidget(saveProjBtn);
  bottomRow->addStretch();
  bottomRow->addWidget(applyBtn);
  bottomRow->addWidget(closeBtn);
  root->addLayout(bottomRow);

  connect(saveUserBtn, &QPushButton::clicked, &dialog, [&] {
    std::string err;
    if (SaveFieldToFinishLibraryToUserDefault(readLibraryFromUi(), &err)) {
      QMessageBox::information(&dialog, "Saved user default",
                               "Saved as your default Field-to-Finish template set for new drawings.");
    } else {
      QMessageBox::warning(&dialog, "Save failed", Utf8(err));
    }
  });

  connect(saveProjBtn, &QPushButton::clicked, &dialog, [&] {
    std::string err;
    if (SaveFieldToFinishLibraryToProject(activeProjUid, readLibraryFromUi(), &err)) {
      QMessageBox::information(&dialog, "Saved to project",
                               "Saved the Field-to-Finish template set to the active project.");
    } else {
      QMessageBox::warning(&dialog, "Save failed", Utf8(err));
    }
  });

  connect(applyBtn, &QPushButton::clicked, &dialog, [&] {
    if (readOnly || m_State.blockEditActive) return;
    PushUndoSnapshot(m_State, "Apply Field-to-Finish template set");
    m_State.drawing.fieldToFinish.library = readLibraryFromUi();
    RebuildFieldToFinish(m_State, &m_Log, /*forceEvenIfAutoOff=*/true);
    dialog.accept();
  });
  connect(closeBtn, &QPushButton::clicked, &dialog, &QDialog::reject);

  populateTable(m_State.drawing.fieldToFinish.library);
  dialog.exec();
  m_ModalOpen = false;
  Refresh();
}

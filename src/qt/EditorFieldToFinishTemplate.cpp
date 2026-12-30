// Field-to-Finish Template Creator window (issue #1860).
#include "EditorWindow.hpp"
#include "QtTheme.hpp"

#include <GoSurvey/Survey/FieldToFinish.hpp>

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDoubleSpinBox>
#include <GoSurvey/Qt/QtFilePicker.hpp>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTabWidget>
#include <QTableWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <set>
#include <unordered_map>

namespace f2f = GoSurvey::Survey::f2f;

namespace {

QString Utf8(const std::string& s) { return QString::fromUtf8(s.c_str()); }
std::string ToUtf8(const QString& s) { return s.toUtf8().toStdString(); }

enum ListCol {
  ListColCode = 0,
  ListColKind,
  ListColLayer,
  ListColDesc,
  ListColFlags,
  ListColCount
};

enum class KindFilter { All = 0, Lines, Points, Breaklines };

f2f::FieldCodeEntry MakeLine(const char* code, const char* desc, const char* layer, const char* color,
                             const char* lt, bool breakline, bool connect3d = true) {
  f2f::FieldCodeEntry e;
  e.code = code;
  e.fullDescription = desc;
  e.layer = layer;
  e.color = color;
  e.linetype = lt;
  e.kind = f2f::FeatureKind::Line;
  e.breakline = breakline;
  e.connect3d = connect3d;
  return e;
}

f2f::FieldCodeEntry MakePoint(const char* code, const char* desc, const char* layer, const char* color) {
  f2f::FieldCodeEntry e;
  e.code = code;
  e.fullDescription = desc;
  e.layer = layer;
  e.color = color;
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
      MakeLine("EP", "Edge of Pavement", "V-ROAD-EDGE", "#CBD5E1", "ByLayer", true),
      MakeLine("TBC", "Top Back of Curb", "V-ROAD-CURB", "Yellow", "ByLayer", true),
      MakeLine("TC", "Top of Curb", "V-ROAD-CURB", "Yellow", "ByLayer", true),
      MakeLine("FL", "Flow Line", "V-ROAD-GUTR", "Cyan", "ByLayer", true),
      MakeLine("LIP", "Lip of Gutter", "V-ROAD-CURB", "Yellow", "ByLayer", true),
      MakeLine("CL", "Centerline", "V-ROAD-CNTR", "Red", "CENTER", true),
      MakeLine("CROWN", "Road Crown", "V-ROAD-CRWN", "Red", "ByLayer", true),
      MakeLine("SHLD", "Shoulder", "V-ROAD-SHLD", "#94A3B8", "ByLayer", true),
      MakeLine("SW", "Sidewalk", "V-ROAD-SWLK", "#E2D9C8", "ByLayer", true),
      MakeLine("DWY", "Driveway", "V-ROAD-DRWY", "#CBD5E1", "ByLayer", true),
      MakeLine("GUARD", "Guardrail", "V-ROAD-GRDR", "Orange", "ByLayer", false),
      MakeLine("STRIPE", "Pavement Marking", "V-ROAD-MRKG", "Yellow", "DASHED", false, false),
      MakePoint("SIGN", "Traffic Sign", "V-SITE-SIGN", "Orange"),
      MakePoint("LP", "Light Pole", "V-LITE-POLE", "#FDE047"),
  };
  for (f2f::FieldCodeEntry& e : lib.entries) {
    if (e.kind != f2f::FeatureKind::Line || e.code == "GUARD" || e.code == "STRIPE") continue;
    e.arcFit = e.code == "SHLD" ? f2f::ArcFit::SoftEdge : f2f::ArcFit::HardEdge;
  }
  return lib;
}

f2f::FieldCodeLibrary UtilityPreset() {
  f2f::FieldCodeLibrary lib;
  lib.name = "Utilities & Drainage Template";
  lib.entries = {
      MakePoint("SSMH", "Sanitary Sewer Manhole", "V-SSWR-STRC", "Green"),
      MakePoint("STMH", "Storm Manhole", "V-STRM-STRC", "Green"),
      MakePoint("CB", "Catch Basin", "V-STRM-STRC", "Green"),
      MakePoint("HYD", "Fire Hydrant", "V-DOMW-HYDR", "#3B82F6"),
      MakePoint("WV", "Water Valve", "V-DOMW-VALV", "#3B82F6"),
      MakePoint("WM", "Water Meter", "V-DOMW-METR", "#3B82F6"),
      MakePoint("PP", "Power Pole", "V-POWR-POLE", "Red"),
      MakeLine("STM", "Storm Drain Pipe", "V-STRM-PIPE", "Green", "ByLayer", false),
      MakeLine("SAN", "Sanitary Sewer Pipe", "V-SSWR-PIPE", "#16A34A", "ByLayer", false),
      MakeLine("CULV", "Culvert Invert", "V-STRM-CULV", "Cyan", "ByLayer", true),
      MakeLine("DITCH", "Ditch Flow Line", "V-TOPO-DTCH", "#38BDF8", "ByLayer", true),
      MakeLine("SWALE", "Swale Flow Line", "V-TOPO-DTCH", "#38BDF8", "ByLayer", true),
      MakeLine("OHW", "Overhead Wire", "V-POWR-OHLN", "Red", "DASHED", false, false),
      MakeLine("GAS", "Gas Line Mark", "V-NGAS-PIPE", "#FACC15", "DASHED", false, false),
      MakeLine("ELEC", "Underground Electric", "V-POWR-UGLN", "Red", "DASHED", false, false),
      MakeLine("TEL", "Telecom / Fiber Mark", "V-COMM-UGLN", "Orange", "DASHED", false, false),
  };
  for (f2f::FieldCodeEntry& e : lib.entries) {
    if (e.code == "SSMH" || e.code == "STMH" || e.code == "CB") e.utilityStructure = true;
  }
  return lib;
}

f2f::FieldCodeLibrary BoundaryPreset() {
  f2f::FieldCodeLibrary lib;
  lib.name = "Boundary & Control Template";
  lib.entries = {
      MakePoint("MON", "Monument", "V-PROP-MONU", "Magenta"),
      MakePoint("IP", "Iron Pin", "V-PROP-MONU", "Magenta"),
      MakePoint("IRF", "Iron Rod Found", "V-PROP-MONU", "Magenta"),
      MakePoint("IRS", "Iron Rod Set", "V-PROP-MONU", "Magenta"),
      MakePoint("PKN", "PK Nail", "V-PROP-MONU", "Magenta"),
      MakePoint("MAG", "Mag Nail", "V-PROP-MONU", "Magenta"),
      MakePoint("BM", "Benchmark", "V-CTRL-BNCH", "Cyan"),
      MakeLine("FNC", "Fence", "V-SITE-FENC", "Magenta", "DASHED", false),
      MakeLine("BLDG", "Building", "V-BLDG", "#F59E0B", "ByLayer", false),
      MakeLine("WALL", "Retaining Wall", "V-SITE-WALL", "Orange", "ByLayer", true),
  };
  for (f2f::FieldCodeEntry& e : lib.entries) {
    if (e.code == "BLDG") e.squareCorners = true;
  }
  return lib;
}

QString FlagsSummary(const f2f::FieldCodeEntry& e) {
  QStringList parts;
  if (e.kind == f2f::FeatureKind::Line && e.breakline) parts << "Breakline";
  if (e.kind == f2f::FeatureKind::Line && e.arcFit != f2f::ArcFit::Off) parts << "Arcs";
  if (e.kind == f2f::FeatureKind::Line && e.squareCorners) parts << "Square";
  if (e.utilityStructure) parts << "Utility";
  if (e.treeFeature) parts << "Tree";
  parts << (e.connect3d ? "3D" : "2D");
  if (!e.blockName.empty()) parts << "Block";
  return parts.join(" · ");
}

QFrame* MakeCard(QWidget* parent) {
  auto* card = new QFrame(parent);
  card->setProperty("f2fCard", true);
  return card;
}

QLabel* MakeSectionLabel(const QString& text, QWidget* parent) {
  auto* lbl = new QLabel(text, parent);
  lbl->setProperty("f2fSection", true);
  return lbl;
}

}  // namespace

void EditorWindow::ShowFieldToFinishTemplateCreator() {
  m_ModalOpen = true;
  QDialog dialog(this);
  dialog.setObjectName("fieldToFinishTemplateCreatorDialog");
  dialog.setWindowTitle("Field-to-Finish Template Creator");
  dialog.resize(1140, 700);
  dialog.setMinimumSize(940, 580);

  const bool dark = palette().color(QPalette::Window).lightness() < 128;
  const bool readOnly = ActiveDrawingReadOnly();
  const std::uint32_t activeProjUid = ActiveOrHomeProjectUid(m_State);
  bool projectWritable = false;
  for (const auto& s : m_State.openProjects) {
    if (s.uid == activeProjUid && !s.readOnly) {
      projectWritable = true;
      break;
    }
  }

  // Theme-driven studio styling matching GoSurvey's Dark Graphite & Classic Light palette.
  const QString okBg = dark ? "rgba(62, 166, 102, 42)" : "rgba(31, 116, 64, 24)";
  const QString okFg = dark ? "#8fdba9" : "#1f7440";
  const QString okBorder = dark ? "rgba(143, 219, 169, 90)" : "rgba(31, 116, 64, 90)";
  const QString warnBg = dark ? "rgba(242, 208, 76, 36)" : "rgba(157, 84, 7, 22)";
  const QString warnBorder = dark ? "rgba(242, 208, 76, 105)" : "rgba(157, 84, 7, 90)";

  dialog.setStyleSheet(
      QtApplyTheme(QStringLiteral(R"(
        QDialog#fieldToFinishTemplateCreatorDialog { background:@n2/2@; color:@n18@; }
        QFrame[f2fCard="true"] {
          background:@n3/1@;
          border:1px solid @n6/4@;
          border-radius:8px;
        }
        QFrame[f2fHeaderCard="true"] {
          background:qlineargradient(x1:0,y1:0,x2:0,y2:1,stop:0 @n4/1@,stop:1 @n3/1@);
          border:1px solid @n6/4@;
          border-top-color:@n7/4@;
          border-radius:8px;
        }
        QFrame[f2fPreviewBox="true"] {
          background:@n2/2@;
          border:1px solid @n6/4@;
          border-left:3px solid @strong@;
          border-radius:6px;
        }
        QFrame[f2fDivider="true"] { background:@n5/4@; max-height:1px; min-height:1px; border:0; }
        QLabel[f2fSection="true"] {
          color:@n12@;
          font-size:10px;
          font-weight:700;
          letter-spacing:0.6px;
          padding-top:4px;
        }
        QLabel[f2fMuted="true"] { color:@n12@; font-size:11.5px; }
        QLabel[f2fCardTitle="true"] { color:@n19@; font-size:14px; font-weight:600; }
        QLabel[f2fInspectorCode="true"] {
          color:@onTint@;
          background:@tint@;
          border:1px solid @edge@;
          border-radius:5px;
          padding:2px 8px;
          font-family:"Cascadia Mono","Consolas",monospace;
          font-size:13px;
          font-weight:700;
        }
        QLabel[f2fPill="true"] {
          color:@n15@;
          background:@n4/2@;
          border:1px solid @n6/4@;
          border-radius:10px;
          padding:2px 9px;
          font-size:11px;
          font-weight:600;
        }
        QPushButton[f2fChip="true"] {
          background:transparent;
          color:@n14@;
          border:1px solid @n6/4@;
          border-radius:13px;
          padding:3px 11px;
          font-size:11.5px;
          font-weight:500;
          min-height:22px;
        }
        QPushButton[f2fChip="true"]:hover { background:@n5/2@; color:@n19@; }
        QPushButton[f2fChip="true"]:checked {
          background:@tint@;
          color:@onTint@;
          border-color:@edge@;
          font-weight:600;
        }
        QPushButton[f2fSeg="true"] {
          background:@n2/2@;
          color:@n14@;
          border:1px solid @n6/4@;
          border-radius:6px;
          padding:4px 12px;
          font-weight:500;
          min-height:24px;
        }
        QPushButton[f2fSeg="true"]:hover { background:@n4/2@; color:@n19@; }
        QPushButton[f2fSeg="true"]:checked {
          background:@tint@;
          color:@onTint@;
          border-color:@strong@;
          font-weight:600;
        }
        QTableWidget#f2fTemplateTable, QTableWidget#f2fTemplatePreviewTable {
          background:@n2/1@;
          alternate-background-color:@n3/2@;
          color:@n18@;
          border:1px solid @n6/4@;
          border-radius:7px;
          outline:0;
          selection-background-color:@selection@;
          selection-color:@onTint@;
        }
        QTableWidget#f2fTemplateTable::item, QTableWidget#f2fTemplatePreviewTable::item {
          padding:4px 8px;
          border-bottom:1px solid @n4/3@;
        }
        QTableWidget#f2fTemplateTable::item:selected, QTableWidget#f2fTemplatePreviewTable::item:selected {
          background:@selection@;
          color:@onTint@;
        }
        QHeaderView::section {
          background:@n4/2@;
          color:@n13@;
          border:0;
          border-bottom:1px solid @n6/4@;
          padding:6px 8px;
          font-size:11px;
          font-weight:600;
        }
        QPlainTextEdit#f2fTemplateSampleInput {
          background:@n2/1@;
          color:@n19@;
          border:1px solid @n6/4@;
          border-radius:7px;
          padding:8px;
          font-family:"Cascadia Mono","Consolas",monospace;
          font-size:12px;
        }
        QTabWidget#f2fTemplateTabs::pane {
          border:0;
          margin-top:8px;
        }
        QScrollArea#f2fInspectorScroll { background:transparent; border:0; }
        QScrollArea#f2fInspectorScroll > QWidget > QWidget { background:transparent; }
      )"),
                   dark) +
      QString(
          "QLabel[f2fPillStatus=\"ok\"] { background:%1; color:%2; border:1px solid %3; border-radius:10px; padding:2px 10px; font-size:11px; font-weight:600; }"
          "QLabel[f2fPillStatus=\"warn\"] { background:%4; color:%5; border:1px solid %6; border-radius:10px; padding:2px 10px; font-size:11px; font-weight:600; }")
          .arg(okBg, okFg, okBorder, warnBg, QString::fromLatin1(QtAccentFor(dark).warn), warnBorder));

  // Working in-memory model owned by the dialog (zero mutation of drawing state until Apply!).
  f2f::FieldCodeLibrary working = m_State.drawing.fieldToFinish.library;
  // Loading a preset or a file replaces the codes, not the typo fixes this drawing remembers.
  const auto keepRememberedFixes = [&](const std::vector<f2f::FieldCodeAlias>& remembered) {
    for (const f2f::FieldCodeAlias& a : remembered)
      if (!working.FindAlias(a.fromCode)) working.SetAlias(a.fromCode, a.toCode);
  };
  int selectedIndex = working.entries.empty() ? -1 : 0;
  KindFilter activeFilter = KindFilter::All;

  auto* root = new QVBoxLayout(&dialog);
  root->setContentsMargins(16, 14, 16, 14);
  root->setSpacing(12);

  // =========================================================================
  // Top Studio Header Card
  // =========================================================================
  auto* headerCard = new QFrame(&dialog);
  headerCard->setProperty("f2fHeaderCard", true);
  auto* headerCol = new QVBoxLayout(headerCard);
  headerCol->setContentsMargins(14, 11, 14, 11);
  headerCol->setSpacing(8);

  auto* topRow = new QHBoxLayout;
  topRow->setSpacing(10);
  auto* nameLbl = new QLabel("Template Set", headerCard);
  nameLbl->setProperty("f2fMuted", true);
  auto* nameEdit = new QLineEdit(Utf8(working.name), headerCard);
  nameEdit->setObjectName("f2fTemplateName");
  nameEdit->setPlaceholderText("e.g. Acme Standard Topo");
  nameEdit->setMinimumWidth(240);

  auto* presetLbl = new QLabel("Starter Preset", headerCard);
  presetLbl->setProperty("f2fMuted", true);
  auto* presetCombo = new QComboBox(headerCard);
  presetCombo->setObjectName("f2fTemplatePreset");
  presetCombo->setMinimumWidth(195);
  presetCombo->addItems({"Current Drawing Library", "GoSurvey Standard Topo", "Roadway & Curb",
                         "Utilities & Drainage", "Boundary & Control", "Blank Template"});
  auto* loadPresetBtn = new QPushButton("Load", headerCard);

  topRow->addWidget(nameLbl);
  topRow->addWidget(nameEdit, 1);
  topRow->addSpacing(8);
  topRow->addWidget(presetLbl);
  topRow->addWidget(presetCombo);
  topRow->addWidget(loadPresetBtn);
  headerCol->addLayout(topRow);

  // KPI / Status pill strip
  auto* statsRow = new QHBoxLayout;
  statsRow->setSpacing(8);
  auto* pillTotal = new QLabel(headerCard);
  auto* pillLines = new QLabel(headerCard);
  auto* pillPoints = new QLabel(headerCard);
  auto* pillBreaklines = new QLabel(headerCard);
  auto* pillStatus = new QLabel(headerCard);
  pillStatus->setObjectName("f2fTemplateValidation");
  for (QLabel* p : {pillTotal, pillLines, pillPoints, pillBreaklines}) p->setProperty("f2fPill", true);
  statsRow->addWidget(pillTotal);
  statsRow->addWidget(pillLines);
  statsRow->addWidget(pillPoints);
  statsRow->addWidget(pillBreaklines);
  statsRow->addStretch();
  statsRow->addWidget(pillStatus);
  headerCol->addLayout(statsRow);
  root->addWidget(headerCard);

  // =========================================================================
  // Tabs
  // =========================================================================
  auto* tabs = new QTabWidget(&dialog);
  tabs->setObjectName("f2fTemplateTabs");
  root->addWidget(tabs, 1);

  // =========================================================================
  // Tab 1: Feature Codes — Master / Detail Studio
  // =========================================================================
  auto* codesTab = new QWidget(tabs);
  auto* codesLayout = new QVBoxLayout(codesTab);
  codesLayout->setContentsMargins(0, 4, 0, 0);
  codesLayout->setSpacing(10);

  // Toolbar: Search + Filter chips + Add / Duplicate / Remove / + Add Group menu
  auto* toolRow = new QHBoxLayout;
  toolRow->setSpacing(8);
  auto* searchEdit = new QLineEdit(codesTab);
  searchEdit->setObjectName("f2fTemplateSearch");
  searchEdit->setPlaceholderText("Search codes, layers, or descriptions…");
  searchEdit->setClearButtonEnabled(true);
  searchEdit->setMaximumWidth(270);
  toolRow->addWidget(searchEdit);

  auto* chipGroup = new QButtonGroup(codesTab);
  chipGroup->setExclusive(true);
  auto makeChip = [&](const QString& label, KindFilter f, bool checked = false) {
    auto* btn = new QPushButton(label, codesTab);
    btn->setProperty("f2fChip", true);
    btn->setCheckable(true);
    btn->setChecked(checked);
    chipGroup->addButton(btn, static_cast<int>(f));
    toolRow->addWidget(btn);
    return btn;
  };
  makeChip("All", KindFilter::All, true);
  makeChip("Lines", KindFilter::Lines);
  makeChip("Points", KindFilter::Points);
  makeChip("Breaklines", KindFilter::Breaklines);

  toolRow->addStretch();

  auto* addRowBtn = new QPushButton("+ New Code", codesTab);
  auto* dupRowBtn = new QPushButton("Duplicate", codesTab);
  auto* delRowBtn = new QPushButton("Delete", codesTab);
  auto* addGroupBtn = new QPushButton("+ Add Group", codesTab);
  auto* groupMenu = new QMenu(addGroupBtn);
  QAction* actAddRoad = groupMenu->addAction("Roadway && Curb (14 codes)");
  QAction* actAddUtil = groupMenu->addAction("Utilities && Drainage (14 codes)");
  QAction* actAddBnd = groupMenu->addAction("Boundary && Control (10 codes)");
  addGroupBtn->setMenu(groupMenu);

  toolRow->addWidget(addRowBtn);
  toolRow->addWidget(dupRowBtn);
  toolRow->addWidget(delRowBtn);
  toolRow->addWidget(addGroupBtn);
  codesLayout->addLayout(toolRow);

  // Master / Detail Splitter
  auto* splitter = new QSplitter(Qt::Horizontal, codesTab);
  splitter->setChildrenCollapsible(false);
  splitter->setHandleWidth(10);

  // Left: Clean scannable table (no cramped cell widgets!)
  auto* table = new QTableWidget(splitter);
  table->setObjectName("f2fTemplateTable");
  table->setColumnCount(ListColCount);
  table->setHorizontalHeaderLabels({"Code", "Kind", "Layer", "Full Description", "Behavior"});
  table->verticalHeader()->hide();
  table->verticalHeader()->setDefaultSectionSize(30);
  table->setShowGrid(false);
  table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  table->setSelectionBehavior(QAbstractItemView::SelectRows);
  table->setSelectionMode(QAbstractItemView::SingleSelection);
  table->setAlternatingRowColors(true);
  table->horizontalHeader()->setHighlightSections(false);
  table->horizontalHeader()->setSectionResizeMode(ListColCode, QHeaderView::Fixed);
  table->horizontalHeader()->setSectionResizeMode(ListColKind, QHeaderView::Fixed);
  table->horizontalHeader()->setSectionResizeMode(ListColLayer, QHeaderView::Interactive);
  table->horizontalHeader()->setSectionResizeMode(ListColDesc, QHeaderView::Stretch);
  table->horizontalHeader()->setSectionResizeMode(ListColFlags, QHeaderView::Fixed);
  table->setColumnWidth(ListColCode, 84);
  table->setColumnWidth(ListColKind, 72);
  table->setColumnWidth(ListColLayer, 140);
  table->setColumnWidth(ListColFlags, 128);

  // Right: Polished Code Inspector Card
  auto* inspectorCard = MakeCard(splitter);
  auto* inspectorOuter = new QVBoxLayout(inspectorCard);
  inspectorOuter->setContentsMargins(0, 0, 0, 0);
  inspectorOuter->setSpacing(0);

  auto* inspectorScroll = new QScrollArea(inspectorCard);
  inspectorScroll->setObjectName("f2fInspectorScroll");
  inspectorScroll->setWidgetResizable(true);
  inspectorScroll->setFrameShape(QFrame::NoFrame);
  auto* inspectorBody = new QWidget(inspectorScroll);
  auto* inspLayout = new QVBoxLayout(inspectorBody);
  inspLayout->setContentsMargins(16, 14, 16, 14);
  inspLayout->setSpacing(10);

  // Inspector header
  auto* inspHeader = new QHBoxLayout;
  auto* inspBadge = new QLabel("EP", inspectorBody);
  inspBadge->setProperty("f2fInspectorCode", true);
  auto* inspTitle = new QLabel("Select a code to edit", inspectorBody);
  inspTitle->setProperty("f2fCardTitle", true);
  inspHeader->addWidget(inspBadge);
  inspHeader->addWidget(inspTitle, 1);
  inspLayout->addLayout(inspHeader);

  auto* div1 = new QFrame(inspectorBody);
  div1->setProperty("f2fDivider", true);
  inspLayout->addWidget(div1);

  // Identity section
  inspLayout->addWidget(MakeSectionLabel("IDENTITY", inspectorBody));
  auto* idForm = new QFormLayout;
  idForm->setHorizontalSpacing(12);
  idForm->setVerticalSpacing(8);
  auto* edCode = new QLineEdit(inspectorBody);
  edCode->setPlaceholderText("e.g. EP, TBC, MH");
  auto* edDesc = new QLineEdit(inspectorBody);
  edDesc->setPlaceholderText("e.g. Edge of Pavement");

  auto* kindSegWidget = new QWidget(inspectorBody);
  auto* kindSegRow = new QHBoxLayout(kindSegWidget);
  kindSegRow->setContentsMargins(0, 0, 0, 0);
  kindSegRow->setSpacing(6);
  auto* btnKindLine = new QPushButton("Line (connected string)", kindSegWidget);
  auto* btnKindPoint = new QPushButton("Point / Symbol", kindSegWidget);
  btnKindLine->setProperty("f2fSeg", true);
  btnKindPoint->setProperty("f2fSeg", true);
  btnKindLine->setCheckable(true);
  btnKindPoint->setCheckable(true);
  auto* kindSegGroup = new QButtonGroup(kindSegWidget);
  kindSegGroup->setExclusive(true);
  kindSegGroup->addButton(btnKindLine, 1);
  kindSegGroup->addButton(btnKindPoint, 0);
  kindSegRow->addWidget(btnKindLine, 1);
  kindSegRow->addWidget(btnKindPoint, 1);

  idForm->addRow("Field code", edCode);
  idForm->addRow("Full description", edDesc);
  idForm->addRow("Feature kind", kindSegWidget);
  inspLayout->addLayout(idForm);

  // CAD Styling section
  inspLayout->addWidget(MakeSectionLabel("CAD APPEARANCE", inspectorBody));
  auto* cadForm = new QFormLayout;
  cadForm->setHorizontalSpacing(12);
  cadForm->setVerticalSpacing(8);

  auto* edLayer = new QComboBox(inspectorBody);
  edLayer->setEditable(true);
  {
    std::set<std::string> layers = {"0", "V-ROAD-EDGE", "V-ROAD-CURB", "V-ROAD-GUTR", "V-ROAD-CNTR", "V-TOPO-BRKL",
                                    "V-NODE-TOPO", "V-STRM-STRC", "V-DOMW-HYDR", "V-SITE-FENC", "V-BLDG",
                                    "V-PROP-MONU"};
    for (const auto& r : m_State.drawing.drawingLayerTable) {
      if (!r.name.empty()) layers.insert(r.name);
    }
    for (const std::string& l : layers) edLayer->addItem(Utf8(l));
  }

  auto* edColor = new QComboBox(inspectorBody);
  edColor->setEditable(true);
  edColor->addItems({"ByLayer", "White", "Red", "Yellow", "Green", "Cyan", "Blue", "Magenta", "8", "9"});

  auto* edLinetype = new QComboBox(inspectorBody);
  edLinetype->setEditable(true);
  edLinetype->addItems({"ByLayer", "Continuous", "DASHED", "CENTER", "HIDDEN", "PHANTOM"});

  cadForm->addRow("Layer", edLayer);
  cadForm->addRow("Color", edColor);
  cadForm->addRow("Linetype", edLinetype);
  inspLayout->addLayout(cadForm);

  // Survey Behavior section
  inspLayout->addWidget(MakeSectionLabel("3D & SURFACE BEHAVIOR", inspectorBody));
  auto* chk3d = new QCheckBox("Preserve surveyed 3D elevations (uncheck for 2D planimetric Z = 0)", inspectorBody);
  auto* chkBreakline = new QCheckBox("Feed linked TIN surfaces as a live 3D breakline (F2FSURFACE)", inspectorBody);
  auto* chkSquareCorners = new QCheckBox("Square near-90° corners by least squares (building codes)", inspectorBody);
  chkSquareCorners->setObjectName("f2fTemplateSquareCorners");
  auto* chkUtilityStruct = new QCheckBox("Utility structure (rim/invert attributes, pipes, structure table)", inspectorBody);
  chkUtilityStruct->setObjectName("f2fTemplateUtilityStructure");
  auto* chkTreeFeature = new QCheckBox("Tree symbol (DBH-scaled symbol, canopy circle, label & tree table)", inspectorBody);
  chkTreeFeature->setObjectName("f2fTemplateTreeFeature");
  inspLayout->addWidget(chk3d);
  inspLayout->addWidget(chkBreakline);
  inspLayout->addWidget(chkSquareCorners);
  inspLayout->addWidget(chkUtilityStruct);
  inspLayout->addWidget(chkTreeFeature);
  auto* arcForm = new QFormLayout;
  arcForm->setHorizontalSpacing(12);
  auto* edArcFit = new QComboBox(inspectorBody);
  edArcFit->setObjectName("f2fTemplateArcFit");
  edArcFit->addItem("Off", static_cast<int>(f2f::ArcFit::Off));
  edArcFit->addItem("Hard edge (curb, pavement)", static_cast<int>(f2f::ArcFit::HardEdge));
  edArcFit->addItem("Soft edge (shoulder, gravel)", static_cast<int>(f2f::ArcFit::SoftEdge));
  edArcFit->setToolTip("Draw shots that lie on a circle as arcs, without PC/PT codes");
  arcForm->addRow("Automatic arcs", edArcFit);
  inspLayout->addLayout(arcForm);

  // Point & Symbol section
  inspLayout->addWidget(MakeSectionLabel("POINT STYLE & BLOCK SYMBOL", inspectorBody));
  auto* symForm = new QFormLayout;
  symForm->setHorizontalSpacing(12);
  symForm->setVerticalSpacing(8);

  auto* edPointStyle = new QComboBox(inspectorBody);
  edPointStyle->setEditable(true);
  edPointStyle->addItem("");
  for (const auto& ps : m_State.drawing.surveyPointStyles) {
    if (!ps.name.empty()) edPointStyle->addItem(Utf8(ps.name));
  }

  auto* edBlock = new QComboBox(inspectorBody);
  edBlock->setEditable(true);
  edBlock->addItem("");
  for (const auto& bd : m_State.drawing.blockDefs) {
    if (!bd.name.empty() && bd.name[0] != '*') edBlock->addItem(Utf8(bd.name));
  }

  auto* edScale = new QDoubleSpinBox(inspectorBody);
  edScale->setRange(0.001, 100000.0);
  edScale->setDecimals(4);
  edScale->setSingleStep(0.25);
  edScale->setValue(1.0);

  symForm->addRow("Point style", edPointStyle);
  symForm->addRow("Block symbol", edBlock);
  symForm->addRow("Block scale", edScale);
  inspLayout->addLayout(symForm);

  // Live single-shot preview box
  auto* previewBox = new QFrame(inspectorBody);
  previewBox->setProperty("f2fPreviewBox", true);
  auto* previewBoxLay = new QVBoxLayout(previewBox);
  previewBoxLay->setContentsMargins(10, 8, 10, 8);
  previewBoxLay->setSpacing(2);
  auto* previewHeading = new QLabel("LIVE EXAMPLE", previewBox);
  previewHeading->setProperty("f2fSection", true);
  auto* previewLine = new QLabel(previewBox);
  previewLine->setWordWrap(true);
  previewLine->setProperty("f2fMuted", true);
  previewBoxLay->addWidget(previewHeading);
  previewBoxLay->addWidget(previewLine);
  inspLayout->addWidget(previewBox);
  inspLayout->addStretch(1);

  inspectorScroll->setWidget(inspectorBody);
  inspectorOuter->addWidget(inspectorScroll);

  splitter->addWidget(table);
  splitter->addWidget(inspectorCard);
  splitter->setStretchFactor(0, 3);
  splitter->setStretchFactor(1, 2);
  splitter->setSizes({660, 420});
  codesLayout->addWidget(splitter, 1);

  tabs->addTab(codesTab, "1. Feature Codes");

  // =========================================================================
  // Tab 2: Live Code Tester
  // =========================================================================
  auto* testerTab = new QWidget(tabs);
  auto* testerLayout = new QVBoxLayout(testerTab);
  testerLayout->setContentsMargins(0, 4, 0, 0);
  testerLayout->setSpacing(10);

  auto* testerSplit = new QSplitter(Qt::Horizontal, testerTab);
  testerSplit->setChildrenCollapsible(false);
  testerSplit->setHandleWidth(10);

  auto* testerLeft = MakeCard(testerSplit);
  auto* testerLeftLay = new QVBoxLayout(testerLeft);
  testerLeftLay->setContentsMargins(14, 12, 14, 12);
  testerLeftLay->setSpacing(8);
  auto* sampleTitle = new QLabel("Sample Field Descriptions", testerLeft);
  sampleTitle->setProperty("f2fCardTitle", true);
  auto* sampleHint = new QLabel(
      "Enter one shot per line to test codes, string numbers, prefix/suffix control codes "
      "(BEG/B, END/E, CLO/CLS/C, PC, PT), multi-code '/' shots, and notes.",
      testerLeft);
  sampleHint->setWordWrap(true);
  sampleHint->setProperty("f2fMuted", true);

  auto* samplePresetsRow = new QHBoxLayout;
  samplePresetsRow->setSpacing(6);
  auto* sampleRoadBtn = new QPushButton("Roadway && Arc", testerLeft);
  auto* sampleMultiBtn = new QPushButton("Multi-Code", testerLeft);
  auto* sampleTopoBtn = new QPushButton("Topo && Notes", testerLeft);
  samplePresetsRow->addWidget(sampleRoadBtn);
  samplePresetsRow->addWidget(sampleMultiBtn);
  samplePresetsRow->addWidget(sampleTopoBtn);
  samplePresetsRow->addStretch();

  auto* sampleEdit = new QPlainTextEdit(testerLeft);
  sampleEdit->setObjectName("f2fTemplateSampleInput");
  sampleEdit->setPlainText("EP1 BEG\nEP1 PC\nEP1 PT END / HYD\nB TBC2\nTREE 18 OAK\nBLDG1 CLO\nUNKNOWN99");

  testerLeftLay->addWidget(sampleTitle);
  testerLeftLay->addWidget(sampleHint);
  testerLeftLay->addLayout(samplePresetsRow);
  testerLeftLay->addWidget(sampleEdit, 1);

  auto* testerRight = MakeCard(testerSplit);
  auto* testerRightLay = new QVBoxLayout(testerRight);
  testerRightLay->setContentsMargins(14, 12, 14, 12);
  testerRightLay->setSpacing(8);
  auto* parsedTitle = new QLabel("Parsed Field-to-Finish Output", testerRight);
  parsedTitle->setProperty("f2fCardTitle", true);

  auto* previewTable = new QTableWidget(testerRight);
  previewTable->setObjectName("f2fTemplatePreviewTable");
  previewTable->setColumnCount(6);
  previewTable->setHorizontalHeaderLabels(
      {"Shot", "Code / String", "Control", "Status", "Target Layer", "Expanded Description"});
  previewTable->verticalHeader()->hide();
  previewTable->verticalHeader()->setDefaultSectionSize(28);
  previewTable->setShowGrid(false);
  previewTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
  previewTable->setAlternatingRowColors(true);
  previewTable->horizontalHeader()->setHighlightSections(false);
  previewTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Interactive);
  previewTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
  previewTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
  previewTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Fixed);
  previewTable->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Interactive);
  previewTable->horizontalHeader()->setSectionResizeMode(5, QHeaderView::Stretch);
  previewTable->setColumnWidth(0, 145);
  previewTable->setColumnWidth(1, 96);
  previewTable->setColumnWidth(2, 74);
  previewTable->setColumnWidth(3, 96);
  previewTable->setColumnWidth(4, 130);

  testerRightLay->addWidget(parsedTitle);
  testerRightLay->addWidget(previewTable, 1);

  testerSplit->addWidget(testerLeft);
  testerSplit->addWidget(testerRight);
  testerSplit->setStretchFactor(0, 2);
  testerSplit->setStretchFactor(1, 3);
  testerSplit->setSizes({380, 680});
  testerLayout->addWidget(testerSplit, 1);

  tabs->addTab(testerTab, "2. Live Code Tester");

  // =========================================================================
  // Tab 3: Excel & Google Sheets (use double && so Qt displays literal '&'!)
  // =========================================================================
  auto* sheetsTab = new QWidget(tabs);
  auto* sheetsLayout = new QVBoxLayout(sheetsTab);
  sheetsLayout->setContentsMargins(0, 4, 0, 0);
  sheetsLayout->setSpacing(12);

  const QString templatesDir = BundledFieldCodeTemplatesDir();

  auto* cardsRow = new QHBoxLayout;
  cardsRow->setSpacing(12);

  // Card A: Microsoft Excel
  auto* excelCard = MakeCard(sheetsTab);
  auto* excelLay = new QVBoxLayout(excelCard);
  excelLay->setContentsMargins(18, 16, 18, 16);
  excelLay->setSpacing(10);
  auto* excelTitle = new QLabel("Microsoft Excel (.xlsx)", excelCard);
  excelTitle->setProperty("f2fCardTitle", true);
  auto* excelBody = new QLabel(
      "Edit your firm's code table in Excel with frozen headers, column filters, and dropdown validation "
      "for Kind, Breakline, and 3D.\n\n"
      "1. Open GoSurvey-Field-Code-Template.xlsx or export this set.\n"
      "2. Edit the 'Field Codes' sheet and save as .xlsx.\n"
      "3. Click Import below to load directly — no CSV conversion needed.",
      excelCard);
  excelBody->setWordWrap(true);
  excelBody->setProperty("f2fMuted", true);
  auto* excelBtns = new QHBoxLayout;
  auto* exportXlsxBtn = new QPushButton("Export Excel Workbook (.xlsx)…", excelCard);
  exportXlsxBtn->setProperty("primaryAction", true);
  auto* openFolderBtn = new QPushButton("Open Shipped Templates", excelCard);
  openFolderBtn->setObjectName("f2fOpenTemplatesFolder");
  openFolderBtn->setEnabled(!templatesDir.isEmpty());
  excelBtns->addWidget(exportXlsxBtn);
  excelBtns->addWidget(openFolderBtn);
  excelBtns->addStretch();
  excelLay->addWidget(excelTitle);
  excelLay->addWidget(excelBody);
  excelLay->addStretch();
  excelLay->addLayout(excelBtns);
  cardsRow->addWidget(excelCard, 1);

  // Card B: Google Sheets
  auto* gsheetCard = MakeCard(sheetsTab);
  auto* gsheetLay = new QVBoxLayout(gsheetCard);
  gsheetLay->setContentsMargins(18, 16, 18, 16);
  gsheetLay->setSpacing(10);
  auto* gsheetTitle = new QLabel("Google Sheets (.xlsx / .csv)", gsheetCard);
  gsheetTitle->setProperty("f2fCardTitle", true);
  auto* gsheetBody = new QLabel(
      "Collaborate with field crews and office techs in Google Sheets using the same template structure.\n\n"
      "1. In Google Sheets, choose File → Import → Upload and pick GoSurvey-Field-Code-Template-Google-Sheets.xlsx "
      "(or .csv).\n"
      "2. Share and maintain your firm's codes online.\n"
      "3. Choose File → Download → Microsoft Excel (.xlsx) or CSV (.csv), then import here.",
      gsheetCard);
  gsheetBody->setWordWrap(true);
  gsheetBody->setProperty("f2fMuted", true);
  auto* gsheetBtns = new QHBoxLayout;
  auto* exportCsvBtn = new QPushButton("Export Google Sheets CSV (.csv)…", gsheetCard);
  gsheetBtns->addWidget(exportCsvBtn);
  gsheetBtns->addStretch();
  gsheetLay->addWidget(gsheetTitle);
  gsheetLay->addWidget(gsheetBody);
  gsheetLay->addStretch();
  gsheetLay->addLayout(gsheetBtns);
  cardsRow->addWidget(gsheetCard, 1);

  sheetsLayout->addLayout(cardsRow);

  // Bottom Import / JSON exchange card
  auto* xferCard = MakeCard(sheetsTab);
  auto* xferCol = new QVBoxLayout(xferCard);
  xferCol->setContentsMargins(18, 14, 18, 14);
  xferCol->setSpacing(10);
  auto* xferTitle = new QLabel("Import Existing Libraries & JSON Exchange", xferCard);
  xferTitle->setProperty("f2fCardTitle", true);
  auto* xferDesc = new QLabel(
      "Bring in an existing Excel workbook (.xlsx), Google Sheets CSV (.csv), Carlson Field-to-Finish (.fld), "
      "Civil 3D Figure Prefix / Linework / Description Key file (.fdb_x, .f2f_x, .xml, .csv), or GoSurvey JSON.",
      xferCard);
  xferDesc->setWordWrap(true);
  xferDesc->setProperty("f2fMuted", true);
  auto* xferBtns = new QHBoxLayout;
  auto* importAnyBtn = new QPushButton("Import Template / Library…", xferCard);
  auto* exportJsonBtn = new QPushButton("Export GoSurvey JSON (.json)…", xferCard);
  xferBtns->addWidget(importAnyBtn);
  xferBtns->addWidget(exportJsonBtn);
  xferBtns->addStretch();
  auto* folderCaption = new QLabel(
      "Shipped templates folder: " +
          (templatesDir.isEmpty() ? QStringLiteral("(not found in runtime resources)") : templatesDir),
      xferCard);
  folderCaption->setProperty("f2fMuted", true);
  folderCaption->setWordWrap(true);
  xferCol->addWidget(xferTitle);
  xferCol->addWidget(xferDesc);
  xferCol->addLayout(xferBtns);
  xferCol->addWidget(folderCaption);
  sheetsLayout->addWidget(xferCard);
  sheetsLayout->addStretch(1);

  tabs->addTab(sheetsTab, "3. Excel && Google Sheets");

  // =========================================================================
  // Model <-> UI synchronization
  // =========================================================================
  bool syncingInspector = false;

  auto refreshStatsAndTester = [&] {
    int lineCount = 0, ptCount = 0, brkCount = 0, blankCodes = 0, missingLayers = 0;
    std::unordered_map<std::string, int> counts;
    for (const f2f::FieldCodeEntry& e : working.entries) {
      if (e.kind == f2f::FeatureKind::Line) {
        ++lineCount;
        if (e.breakline) ++brkCount;
      } else {
        ++ptCount;
      }
      const std::string u = f2f::UpperAscii(e.code);
      if (u.empty()) {
        ++blankCodes;
      } else {
        ++counts[u];
        if (e.layer.empty()) ++missingLayers;
      }
    }
    QStringList dups;
    for (const auto& [code, n] : counts) {
      if (n > 1) dups << Utf8(code);
    }
    dups.sort();

    pillTotal->setText(QString("%1 codes").arg(working.entries.size()));
    pillLines->setText(QString("%1 lines").arg(lineCount));
    pillPoints->setText(QString("%1 points").arg(ptCount));
    pillBreaklines->setText(QString("%1 breaklines").arg(brkCount));

    QStringList warnings;
    if (!dups.isEmpty()) warnings << ("Duplicate: " + dups.join(", "));
    if (blankCodes > 0) warnings << QString("%1 blank code").arg(blankCodes);
    if (missingLayers > 0) warnings << QString("%1 default layer \"0\"").arg(missingLayers);

    if (warnings.isEmpty()) {
      pillStatus->setText(QString::fromUtf8("✓ Valid template set"));
      pillStatus->setProperty("f2fPillStatus", "ok");
    } else {
      pillStatus->setText(QString::fromUtf8("⚠ ") + warnings.join(" · "));
      pillStatus->setProperty("f2fPillStatus", "warn");
    }
    pillStatus->style()->unpolish(pillStatus);
    pillStatus->style()->polish(pillStatus);

    // Refresh Live Code Tester table.
    previewTable->setRowCount(0);
    const QColor matchColor(dark ? "#8fdba9" : "#1f7440");
    const QColor missColor(QtAccentFor(dark).warn);
    const QStringList lines = sampleEdit->toPlainText().split('\n');
    int shotNo = 1;
    for (const QString& rawLine : lines) {
      const QString trimmed = rawLine.trimmed();
      if (trimmed.isEmpty()) continue;
      const auto actions = f2f::ParseFieldRawDescription(ToUtf8(trimmed), working);
      for (const f2f::ParsedCodeAction& act : actions) {
        const int r = previewTable->rowCount();
        previewTable->insertRow(r);
        previewTable->setItem(r, 0, new QTableWidgetItem(QString("#%1  %2").arg(shotNo).arg(trimmed)));
        const QString codeStr = Utf8(act.code) + (act.stringNumber.empty() ? QString() : ":" + Utf8(act.stringNumber));
        auto* codeItem = new QTableWidgetItem(codeStr);
        QFont mono("Cascadia Mono");
        mono.setBold(true);
        codeItem->setFont(mono);
        previewTable->setItem(r, 1, codeItem);

        QStringList flags;
        if (act.begin) flags << "BEG";
        if (act.end) flags << "END";
        if (act.close) flags << "CLO";
        if (act.beginCurve) flags << "PC";
        if (act.endCurve) flags << "PT";
        if (act.rect) {
          if (act.hasRectWidth) {
            flags << QString("RECT %1%2")
                         .arg(std::fabs(act.rectWidth), 0, 'g', 6)
                         .arg(act.rectWidth < 0.0 ? "L" : "R");
          } else {
            flags << "RECT";
          }
        }
        previewTable->setItem(r, 2, new QTableWidgetItem(flags.isEmpty() ? "—" : flags.join(" ")));

        if (const f2f::FieldCodeEntry* entry = working.Find(act.code)) {
          auto* stItem = new QTableWidgetItem(QString::fromUtf8("✓ Matched"));
          stItem->setForeground(matchColor);
          previewTable->setItem(r, 3, stItem);
          previewTable->setItem(
              r, 4,
              new QTableWidgetItem(QString("%1 · %2")
                                       .arg(entry->kind == f2f::FeatureKind::Line ? "Line" : "Point")
                                       .arg(entry->layer.empty() ? QString("0") : Utf8(entry->layer))));
          std::string desc = entry->fullDescription;
          if (!act.notes.empty() && !desc.empty()) desc += " " + act.notes;
          else if (desc.empty()) desc = act.notes;
          previewTable->setItem(r, 5, new QTableWidgetItem(Utf8(desc)));
        } else {
          auto* stItem = new QTableWidgetItem(QString::fromUtf8("⚠ Unmatched"));
          stItem->setForeground(missColor);
          previewTable->setItem(r, 3, stItem);
          previewTable->setItem(r, 4, new QTableWidgetItem("—"));
          previewTable->setItem(r, 5, new QTableWidgetItem(Utf8(act.notes)));
        }
      }
      ++shotNo;
    }
  };

  auto updateInspectorPreview = [&] {
    if (selectedIndex < 0 || selectedIndex >= static_cast<int>(working.entries.size())) {
      previewLine->setText("Select or add a feature code to preview how shots are mapped.");
      return;
    }
    const f2f::FieldCodeEntry& e = working.entries[static_cast<std::size_t>(selectedIndex)];
    const QString code = e.code.empty() ? QString("CODE") : Utf8(e.code);
    const QString layer = e.layer.empty() ? QString("0") : Utf8(e.layer);
    if (e.kind == f2f::FeatureKind::Line) {
      previewLine->setText(QString("Shot \"%11 BEG\" → %2 %3polyline on layer %4%5.")
                               .arg(code, e.connect3d ? "3D" : "2D", e.breakline ? "live breakline " : "", layer,
                                    e.fullDescription.empty() ? QString()
                                                              : QString(" (expands to \"%1\")").arg(Utf8(e.fullDescription))));
    } else {
      previewLine->setText(QString("Shot \"%1\" → %2 point on layer %3%4%5.")
                               .arg(code, e.connect3d ? "3D" : "2D", layer,
                                    e.blockName.empty() ? QString() : QString(" + block \"%1\"").arg(Utf8(e.blockName)),
                                    e.fullDescription.empty() ? QString()
                                                              : QString(" (expands to \"%1\")").arg(Utf8(e.fullDescription))));
    }
  };

  auto populateInspector = [&] {
    syncingInspector = true;
    const bool valid = selectedIndex >= 0 && selectedIndex < static_cast<int>(working.entries.size());
    inspectorBody->setEnabled(valid);
    dupRowBtn->setEnabled(valid);
    delRowBtn->setEnabled(valid);
    if (!valid) {
      inspBadge->setText("—");
      inspTitle->setText("No code selected");
      edCode->clear();
      edDesc->clear();
      edLayer->setCurrentText("0");
      edColor->setCurrentText("ByLayer");
      edLinetype->setCurrentText("ByLayer");
      chk3d->setChecked(true);
      chkBreakline->setChecked(false);
      chkSquareCorners->setChecked(false);
      chkUtilityStruct->setChecked(false);
      chkTreeFeature->setChecked(false);
      edArcFit->setCurrentIndex(0);
      edPointStyle->setCurrentText("");
      edBlock->setCurrentText("");
      edScale->setValue(1.0);
      syncingInspector = false;
      updateInspectorPreview();
      return;
    }
    const f2f::FieldCodeEntry& e = working.entries[static_cast<std::size_t>(selectedIndex)];
    inspBadge->setText(e.code.empty() ? "NEW" : Utf8(e.code));
    inspTitle->setText(e.fullDescription.empty() ? (e.kind == f2f::FeatureKind::Line ? "Line Feature" : "Point Feature")
                                                 : Utf8(e.fullDescription));
    edCode->setText(Utf8(e.code));
    edDesc->setText(Utf8(e.fullDescription));
    btnKindLine->setChecked(e.kind == f2f::FeatureKind::Line);
    btnKindPoint->setChecked(e.kind == f2f::FeatureKind::Point);
    edLayer->setCurrentText(Utf8(e.layer.empty() ? "0" : e.layer));
    edColor->setCurrentText(Utf8(e.color.empty() ? "ByLayer" : e.color));
    edLinetype->setCurrentText(Utf8(e.linetype.empty() ? "ByLayer" : e.linetype));
    chk3d->setChecked(e.connect3d);
    chkBreakline->setEnabled(e.kind == f2f::FeatureKind::Line);
    chkBreakline->setChecked(e.kind == f2f::FeatureKind::Line && e.breakline);
    chkSquareCorners->setEnabled(e.kind == f2f::FeatureKind::Line);
    chkSquareCorners->setChecked(e.kind == f2f::FeatureKind::Line && e.squareCorners);
    chkUtilityStruct->setChecked(e.utilityStructure);
    chkTreeFeature->setChecked(e.treeFeature);
    edArcFit->setEnabled(e.kind == f2f::FeatureKind::Line);
    edArcFit->setCurrentIndex(
        edArcFit->findData(static_cast<int>(e.kind == f2f::FeatureKind::Line ? e.arcFit : f2f::ArcFit::Off)));
    edPointStyle->setCurrentText(Utf8(e.pointStyleName));
    edBlock->setCurrentText(Utf8(e.blockName));
    edScale->setValue((std::isfinite(e.blockScale) && e.blockScale > 0.0) ? e.blockScale : 1.0);
    syncingInspector = false;
    updateInspectorPreview();
  };

  auto refreshRowInTable = [&](int entryIdx) {
    if (entryIdx < 0 || entryIdx >= static_cast<int>(working.entries.size())) return;
    const f2f::FieldCodeEntry& e = working.entries[static_cast<std::size_t>(entryIdx)];
    const QColor lineTint(QtAccentFor(dark).link);
    const QColor ptTint(dark ? "#93c6fa" : "#1c60a8");
    const QColor mutedInk(QtNeutral(dark, 12));
    for (int r = 0; r < table->rowCount(); ++r) {
      if (table->item(r, ListColCode)->data(Qt::UserRole).toInt() != entryIdx) continue;
      table->item(r, ListColCode)->setText(Utf8(e.code));
      table->item(r, ListColKind)->setText(e.kind == f2f::FeatureKind::Line ? "Line" : "Point");
      table->item(r, ListColKind)->setForeground(e.kind == f2f::FeatureKind::Line ? lineTint : ptTint);
      table->item(r, ListColLayer)->setText(Utf8(e.layer.empty() ? "0" : e.layer));
      table->item(r, ListColDesc)->setText(Utf8(e.fullDescription));
      table->item(r, ListColFlags)->setText(FlagsSummary(e));
      table->item(r, ListColFlags)->setForeground(e.breakline ? lineTint : mutedInk);
      break;
    }
  };

  auto rebuildTable = [&] {
    const QSignalBlocker block(table);
    table->setRowCount(0);
    const QString needle = searchEdit->text().trimmed();
    const QColor lineTint(QtAccentFor(dark).link);
    const QColor ptTint(dark ? "#93c6fa" : "#1c60a8");
    const QColor mutedInk(QtNeutral(dark, 12));
    QFont codeFont("Cascadia Mono");
    codeFont.setBold(true);

    int rowToSelect = -1;
    for (int i = 0; i < static_cast<int>(working.entries.size()); ++i) {
      const f2f::FieldCodeEntry& e = working.entries[static_cast<std::size_t>(i)];
      if (activeFilter == KindFilter::Lines && e.kind != f2f::FeatureKind::Line) continue;
      if (activeFilter == KindFilter::Points && e.kind != f2f::FeatureKind::Point) continue;
      if (activeFilter == KindFilter::Breaklines && (e.kind != f2f::FeatureKind::Line || !e.breakline)) continue;
      if (!needle.isEmpty()) {
        const bool hit = Utf8(e.code).contains(needle, Qt::CaseInsensitive) ||
                         Utf8(e.layer).contains(needle, Qt::CaseInsensitive) ||
                         Utf8(e.fullDescription).contains(needle, Qt::CaseInsensitive) ||
                         Utf8(e.blockName).contains(needle, Qt::CaseInsensitive);
        if (!hit) continue;
      }

      const int r = table->rowCount();
      table->insertRow(r);

      auto* cCode = new QTableWidgetItem(Utf8(e.code));
      cCode->setData(Qt::UserRole, i);
      cCode->setFont(codeFont);
      table->setItem(r, ListColCode, cCode);

      auto* cKind = new QTableWidgetItem(e.kind == f2f::FeatureKind::Line ? "Line" : "Point");
      cKind->setTextAlignment(Qt::AlignCenter);
      cKind->setForeground(e.kind == f2f::FeatureKind::Line ? lineTint : ptTint);
      table->setItem(r, ListColKind, cKind);

      table->setItem(r, ListColLayer, new QTableWidgetItem(Utf8(e.layer.empty() ? "0" : e.layer)));
      table->setItem(r, ListColDesc, new QTableWidgetItem(Utf8(e.fullDescription)));

      auto* cFlags = new QTableWidgetItem(FlagsSummary(e));
      cFlags->setForeground(e.breakline ? lineTint : mutedInk);
      table->setItem(r, ListColFlags, cFlags);

      if (i == selectedIndex) rowToSelect = r;
    }

    if (rowToSelect < 0 && table->rowCount() > 0) {
      rowToSelect = 0;
      selectedIndex = table->item(0, ListColCode)->data(Qt::UserRole).toInt();
    } else if (table->rowCount() == 0) {
      selectedIndex = -1;
    }
    if (rowToSelect >= 0) table->selectRow(rowToSelect);
    populateInspector();
    refreshStatsAndTester();
  };

  auto commitInspectorToModel = [&] {
    if (syncingInspector || selectedIndex < 0 || selectedIndex >= static_cast<int>(working.entries.size())) return;
    f2f::FieldCodeEntry& e = working.entries[static_cast<std::size_t>(selectedIndex)];
    e.code = f2f::UpperAscii(ToUtf8(edCode->text().trimmed()));
    e.fullDescription = ToUtf8(edDesc->text().trimmed());
    e.kind = btnKindLine->isChecked() ? f2f::FeatureKind::Line : f2f::FeatureKind::Point;
    e.layer = ToUtf8(edLayer->currentText().trimmed());
    if (e.layer.empty()) e.layer = "0";
    e.color = ToUtf8(edColor->currentText().trimmed());
    if (e.color.empty()) e.color = "ByLayer";
    e.linetype = ToUtf8(edLinetype->currentText().trimmed());
    if (e.linetype.empty()) e.linetype = "ByLayer";
    e.connect3d = chk3d->isChecked();
    chkBreakline->setEnabled(e.kind == f2f::FeatureKind::Line);
    chkSquareCorners->setEnabled(e.kind == f2f::FeatureKind::Line);
    if (e.kind != f2f::FeatureKind::Line) {
      const QSignalBlocker b(chkBreakline), b2(chkSquareCorners);
      chkBreakline->setChecked(false);
      chkSquareCorners->setChecked(false);
      e.breakline = false;
      e.squareCorners = false;
    } else {
      e.breakline = chkBreakline->isChecked();
      e.squareCorners = chkSquareCorners->isChecked();
    }
    e.utilityStructure = chkUtilityStruct->isChecked();
    e.treeFeature = chkTreeFeature->isChecked();
    edArcFit->setEnabled(e.kind == f2f::FeatureKind::Line);
    if (e.kind != f2f::FeatureKind::Line) {
      const QSignalBlocker b(edArcFit);
      edArcFit->setCurrentIndex(0);
    }
    e.arcFit = static_cast<f2f::ArcFit>(edArcFit->currentData().toInt());
    e.pointStyleName = ToUtf8(edPointStyle->currentText().trimmed());
    e.blockName = ToUtf8(edBlock->currentText().trimmed());
    e.blockScale = edScale->value();

    inspBadge->setText(e.code.empty() ? "NEW" : Utf8(e.code));
    inspTitle->setText(e.fullDescription.empty() ? (e.kind == f2f::FeatureKind::Line ? "Line Feature" : "Point Feature")
                                                 : Utf8(e.fullDescription));
    refreshRowInTable(selectedIndex);
    updateInspectorPreview();
    refreshStatsAndTester();
  };

  auto buildCleanLibrary = [&]() -> f2f::FieldCodeLibrary {
    f2f::FieldCodeLibrary out;
    out.name = ToUtf8(nameEdit->text().trimmed());
    if (out.name.empty()) out.name = "Custom Template";
    out.aliases = working.aliases;
    out.treeSpecies = working.treeSpecies;
    out.treeCanopyRatio = working.treeCanopyRatio;
    out.treeShowLabel = working.treeShowLabel;
    out.treeShowPointLabel = working.treeShowPointLabel;
    for (f2f::FieldCodeEntry e : working.entries) {
      e.code = f2f::UpperAscii(e.code);
      if (e.code.empty()) continue;
      if (e.layer.empty()) e.layer = "0";
      if (e.color.empty()) e.color = "ByLayer";
      if (e.linetype.empty()) e.linetype = "ByLayer";
      if (!std::isfinite(e.blockScale) || e.blockScale <= 0.0) e.blockScale = 1.0;
      out.entries.push_back(std::move(e));
    }
    return out;
  };

  // Wire table, search, chips, inspector, tester, presets
  connect(table, &QTableWidget::currentCellChanged, &dialog, [&](int curRow, int, int, int) {
    if (curRow < 0 || !table->item(curRow, ListColCode)) {
      selectedIndex = -1;
    } else {
      selectedIndex = table->item(curRow, ListColCode)->data(Qt::UserRole).toInt();
    }
    populateInspector();
  });
  connect(searchEdit, &QLineEdit::textChanged, &dialog, rebuildTable);
  connect(chipGroup, &QButtonGroup::idClicked, &dialog, [&](int id) {
    activeFilter = static_cast<KindFilter>(id);
    rebuildTable();
  });

  connect(edCode, &QLineEdit::textChanged, &dialog, commitInspectorToModel);
  connect(edDesc, &QLineEdit::textChanged, &dialog, commitInspectorToModel);
  connect(edArcFit, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, commitInspectorToModel);
  connect(kindSegGroup, &QButtonGroup::idClicked, &dialog, [&](int) { commitInspectorToModel(); });
  connect(edLayer, &QComboBox::currentTextChanged, &dialog, commitInspectorToModel);
  connect(edColor, &QComboBox::currentTextChanged, &dialog, commitInspectorToModel);
  connect(edLinetype, &QComboBox::currentTextChanged, &dialog, commitInspectorToModel);
  connect(chk3d, &QCheckBox::toggled, &dialog, commitInspectorToModel);
  connect(chkBreakline, &QCheckBox::toggled, &dialog, commitInspectorToModel);
  connect(chkSquareCorners, &QCheckBox::toggled, &dialog, commitInspectorToModel);
  connect(chkUtilityStruct, &QCheckBox::toggled, &dialog, commitInspectorToModel);
  connect(chkTreeFeature, &QCheckBox::toggled, &dialog, commitInspectorToModel);
  connect(edPointStyle, &QComboBox::currentTextChanged, &dialog, commitInspectorToModel);
  connect(edBlock, &QComboBox::currentTextChanged, &dialog, commitInspectorToModel);
  connect(edScale, qOverload<double>(&QDoubleSpinBox::valueChanged), &dialog, commitInspectorToModel);
  connect(nameEdit, &QLineEdit::textChanged, &dialog, [&](const QString& t) { working.name = ToUtf8(t.trimmed()); });

  connect(sampleEdit, &QPlainTextEdit::textChanged, &dialog, refreshStatsAndTester);
  connect(tabs, &QTabWidget::currentChanged, &dialog, [&](int) { refreshStatsAndTester(); });
  connect(sampleRoadBtn, &QPushButton::clicked, &dialog, [&] {
    sampleEdit->setPlainText("EP1 BEG\nEP1 PC\nEP1\nEP1 PT END\nTBC1 BEG\nTBC1 END");
  });
  connect(sampleMultiBtn, &QPushButton::clicked, &dialog, [&] {
    sampleEdit->setPlainText("EP1 END / TBC1 BEG\nFL1 BEG / CB\nB EP2 / HYD");
  });
  connect(sampleTopoBtn, &QPushButton::clicked, &dialog, [&] {
    sampleEdit->setPlainText("EG\nTREE 18 OAK\nMH RIM\nBLDG1 BEG\nBLDG1 CLO\nMON FOUND");
  });

  auto mergeGroupIntoWorking = [&](const f2f::FieldCodeLibrary& group) {
    for (const f2f::FieldCodeEntry& incoming : group.entries) {
      bool exists = false;
      for (const f2f::FieldCodeEntry& existing : working.entries) {
        if (f2f::CodeEqualsIgnoreCase(existing.code, incoming.code)) {
          exists = true;
          break;
        }
      }
      if (!exists) working.entries.push_back(incoming);
    }
    rebuildTable();
  };

  connect(loadPresetBtn, &QPushButton::clicked, &dialog, [&] {
    const std::vector<f2f::FieldCodeAlias> remembered = working.aliases;
    switch (presetCombo->currentIndex()) {
      case 0: working = m_State.drawing.fieldToFinish.library; break;
      case 1: working = f2f::DefaultFieldCodeLibrary(); break;
      case 2: working = RoadwayPreset(); break;
      case 3: working = UtilityPreset(); break;
      case 4: working = BoundaryPreset(); break;
      default:
        working = {};
        working.name = "Custom Template";
        break;
    }
    keepRememberedFixes(remembered);
    nameEdit->setText(Utf8(working.name));
    selectedIndex = working.entries.empty() ? -1 : 0;
    rebuildTable();
  });

  connect(addRowBtn, &QPushButton::clicked, &dialog, [&] {
    working.entries.push_back(MakeLine("NEW", "", "0", "ByLayer", "ByLayer", false));
    selectedIndex = static_cast<int>(working.entries.size()) - 1;
    if (activeFilter != KindFilter::All) {
      activeFilter = KindFilter::All;
      if (auto* allBtn = chipGroup->button(static_cast<int>(KindFilter::All))) allBtn->setChecked(true);
    }
    searchEdit->clear();
    rebuildTable();
    edCode->setFocus();
    edCode->selectAll();
  });

  connect(dupRowBtn, &QPushButton::clicked, &dialog, [&] {
    if (selectedIndex < 0 || selectedIndex >= static_cast<int>(working.entries.size())) return;
    f2f::FieldCodeEntry copy = working.entries[static_cast<std::size_t>(selectedIndex)];
    copy.code = copy.code.empty() ? "NEW_COPY" : (copy.code + "_COPY");
    working.entries.push_back(std::move(copy));
    selectedIndex = static_cast<int>(working.entries.size()) - 1;
    rebuildTable();
    edCode->setFocus();
    edCode->selectAll();
  });

  connect(delRowBtn, &QPushButton::clicked, &dialog, [&] {
    if (selectedIndex < 0 || selectedIndex >= static_cast<int>(working.entries.size())) return;
    working.entries.erase(working.entries.begin() + selectedIndex);
    if (selectedIndex >= static_cast<int>(working.entries.size())) {
      selectedIndex = static_cast<int>(working.entries.size()) - 1;
    }
    rebuildTable();
  });

  connect(actAddRoad, &QAction::triggered, &dialog, [&] { mergeGroupIntoWorking(RoadwayPreset()); });
  connect(actAddUtil, &QAction::triggered, &dialog, [&] { mergeGroupIntoWorking(UtilityPreset()); });
  connect(actAddBnd, &QAction::triggered, &dialog, [&] { mergeGroupIntoWorking(BoundaryPreset()); });

  connect(openFolderBtn, &QPushButton::clicked, &dialog, [&] {
    if (!templatesDir.isEmpty()) QDesktopServices::openUrl(QUrl::fromLocalFile(templatesDir));
  });

  auto doExport = [&](const QString& title, const QString& defaultName, const QString& filter) {
    const QString file = QtFilePicker::getSaveFileName(&dialog, title, defaultName, filter);
    if (file.isEmpty()) return;
    QString err;
    if (ExportFieldToFinishLibraryToFile(file, buildCleanLibrary(), &err)) {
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
    const QString file = QtFilePicker::getOpenFileName(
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
      for (const f2f::FieldCodeEntry& incoming : imported.entries) {
        bool updated = false;
        for (f2f::FieldCodeEntry& existing : working.entries) {
          if (f2f::CodeEqualsIgnoreCase(existing.code, incoming.code)) {
            existing = incoming;
            updated = true;
            break;
          }
        }
        if (!updated) working.entries.push_back(incoming);
      }
      for (const f2f::FieldCodeAlias& a : imported.aliases) working.SetAlias(a.fromCode, a.toCode);
      rebuildTable();
    } else if (modeBox.clickedButton() == replaceBtn) {
      const std::vector<f2f::FieldCodeAlias> remembered = working.aliases;
      working = std::move(imported);
      keepRememberedFixes(remembered);
      nameEdit->setText(Utf8(working.name));
      selectedIndex = working.entries.empty() ? -1 : 0;
      rebuildTable();
    }
  });

  // =========================================================================
  // Bottom Footer Bar
  // =========================================================================
  auto* footerDiv = new QFrame(&dialog);
  footerDiv->setProperty("f2fDivider", true);
  root->addWidget(footerDiv);

  auto* bottomRow = new QHBoxLayout;
  bottomRow->setSpacing(8);
  auto* saveUserBtn = new QPushButton("Save as User Default", &dialog);
  auto* saveProjBtn = new QPushButton("Save to Project", &dialog);
  saveProjBtn->setEnabled(projectWritable);
  auto* closeBtn = new QPushButton("Close", &dialog);
  auto* applyBtn = new QPushButton("Apply to Drawing && Rebuild", &dialog);
  applyBtn->setObjectName("f2fTemplateApply");
  applyBtn->setProperty("primaryAction", true);
  applyBtn->setEnabled(!readOnly && !m_State.blockEditActive);

  bottomRow->addWidget(saveUserBtn);
  bottomRow->addWidget(saveProjBtn);
  bottomRow->addStretch();
  bottomRow->addWidget(closeBtn);
  bottomRow->addWidget(applyBtn);
  root->addLayout(bottomRow);

  connect(saveUserBtn, &QPushButton::clicked, &dialog, [&] {
    std::string err;
    if (SaveFieldToFinishLibraryToUserDefault(buildCleanLibrary(), &err)) {
      QMessageBox::information(&dialog, "Saved user default",
                               "Saved as your default Field-to-Finish template set for new drawings.");
    } else {
      QMessageBox::warning(&dialog, "Save failed", Utf8(err));
    }
  });

  connect(saveProjBtn, &QPushButton::clicked, &dialog, [&] {
    std::string err;
    if (SaveFieldToFinishLibraryToProject(activeProjUid, buildCleanLibrary(), &err)) {
      QMessageBox::information(&dialog, "Saved to project",
                               "Saved the Field-to-Finish template set to the active project.");
    } else {
      QMessageBox::warning(&dialog, "Save failed", Utf8(err));
    }
  });

  connect(applyBtn, &QPushButton::clicked, &dialog, [&] {
    if (readOnly || m_State.blockEditActive) return;
    PushUndoSnapshot(m_State, "Apply Field-to-Finish template set");
    m_State.drawing.fieldToFinish.library = buildCleanLibrary();
    RebuildFieldToFinish(m_State, &m_Log, /*forceEvenIfAutoOff=*/true, /*syncLayerStyles=*/true);
    dialog.accept();
  });
  connect(closeBtn, &QPushButton::clicked, &dialog, &QDialog::reject);

  rebuildTable();
  dialog.exec();
  m_ModalOpen = false;
  Refresh();
}

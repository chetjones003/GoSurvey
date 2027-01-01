// Qt Create Surface and Surface Properties dialogs, and the Toolspace surface menus (issue #893).
//
// The edit rules (what is refused, the exact messages, what one undo step covers) are the shared
// `surfedit::` services in commands/CadSurfaceEdit — so
// this file only supplies widgets. Create Surface and Surface Properties are modal; the Surfaces
// manager (EditorSurfaceManager.cpp) and the Surface Style editor (EditorSurfaceStyles.cpp) follow.
#include "QtTheme.hpp"
#include "EditorWindow.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Qt/EditorToolspace.hpp>
#include "CadSurfaceEdit.hpp"
#include "EditorSurfaceUi.hpp"
#include "GoSurvey/Qt/FullPrecisionSpinBox.hpp"
#include "SurfaceStyle.hpp"
#include <GoSurvey/Terrain/surfacestats.hpp>
#include "GoSurvey/Survey/SurveyPointStyleEdit.hpp"
#include "EditorViewport.hpp"
#include <QFileInfo>

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

using surfaceui::Q;
using surfaceui::S;

namespace {
bool ToolspaceItemBelongsToProject(const QTreeWidgetItem* item, std::uint32_t projectUid) {
  if (projectUid == 0) return false;
  for (; item; item = item->parent()) {
    if (item->data(0, Qt::UserRole + 1).toString() == QStringLiteral("project"))
      return item->data(0, Qt::UserRole + 4).toUInt() == projectUid;
  }
  return false;
}

QPushButton* PrimaryButton(const QString& text, QWidget* parent, const char* name) {
  auto* button = new QPushButton(text, parent);
  button->setObjectName(name);
  button->setProperty("primary", true);
  button->setDefault(true);
  return button;
}

QTableWidgetItem* ReadOnlyItem(const QString& text) {
  auto* item = new QTableWidgetItem(text);
  item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
  return item;
}

QTableWidget* MakeTable(QWidget* parent, const char* name, const QStringList& headers) {
  auto* table = new QTableWidget(parent);
  table->setObjectName(name);
  table->setColumnCount(static_cast<int>(headers.size()));
  table->setHorizontalHeaderLabels(headers);
  table->horizontalHeader()->setStretchLastSection(true);
  table->verticalHeader()->setVisible(false);
  table->setSelectionBehavior(QAbstractItemView::SelectRows);
  table->setSelectionMode(QAbstractItemView::SingleSelection);
  table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  return table;
}

}  // namespace

// --- Create Surface ---------------------------------------------------------------------------------

void EditorWindow::ShowCreateSurface() {
  if (findChild<QDialog*>("createSurfaceDialog")) return;
  SurfaceStyles::EnsureStandard(m_State.drawing.surfaceStyles);
  const bool outerModal = m_ModalOpen;
  m_ModalOpen = true;

  QDialog dialog(this);
  dialog.setObjectName("createSurfaceDialog");
  dialog.setWindowTitle("Create Surface");
  dialog.setMinimumWidth(560);
  auto* root = new QVBoxLayout(&dialog);
  surfaceui::AddBanner(root, &dialog, "Create Surface", "Add a TIN, grid, corridor or volume surface to this drawing.");

  auto* typeBox = new QGroupBox("Surface type", &dialog);
  auto* typeForm = new QFormLayout(typeBox);
  auto* kind = new QComboBox(typeBox);
  kind->setObjectName("createSurfaceKind");
  kind->addItems({"TIN surface", "Grid surface", "Corridor surface", "TIN volume surface", "Grid volume surface"});
  typeForm->addRow("Type", kind);

  auto* gridBox = new QGroupBox("Grid", typeBox);
  gridBox->setObjectName("createSurfaceGridGroup");
  auto* gridForm = new QFormLayout(gridBox);
  const auto makeSpin = [&](const char* name, double value, double lo, double hi) {
    auto* spin = new FullPrecisionSpinBox(gridBox);
    spin->setObjectName(name);
    spin->setRange(lo, hi);
    spin->setValue(value);
    return spin;
  };
  auto* originX = makeSpin("createSurfaceOriginX", 0.0, -1.0e12, 1.0e12);
  auto* originY = makeSpin("createSurfaceOriginY", 0.0, -1.0e12, 1.0e12);
  auto* spacingX = makeSpin("createSurfaceSpacingX", 10.0, -1.0e9, 1.0e9);
  auto* spacingY = makeSpin("createSurfaceSpacingY", 10.0, -1.0e9, 1.0e9);
  auto* cols = new QSpinBox(gridBox);
  cols->setObjectName("createSurfaceColumns");
  cols->setRange(2, 100000);
  cols->setValue(2);
  auto* rows = new QSpinBox(gridBox);
  rows->setObjectName("createSurfaceRows");
  rows->setRange(2, 100000);
  rows->setValue(2);
  gridForm->addRow("Grid origin X", originX);
  gridForm->addRow("Grid origin Y", originY);
  gridForm->addRow("Spacing X", spacingX);
  gridForm->addRow("Spacing Y", spacingY);
  gridForm->addRow("Columns", cols);
  gridForm->addRow("Rows", rows);
  typeForm->addRow(gridBox);

  auto* volumeBox = new QGroupBox("Volume surfaces", typeBox);
  volumeBox->setObjectName("createSurfaceVolumeGroup");
  auto* volumeForm = new QFormLayout(volumeBox);
  auto* base = new QComboBox(volumeBox);
  base->setObjectName("createSurfaceBase");
  auto* comparison = new QComboBox(volumeBox);
  comparison->setObjectName("createSurfaceComparison");
  volumeForm->addRow("Base surface", base);
  volumeForm->addRow("Comparison", comparison);
  typeForm->addRow(volumeBox);
  root->addWidget(typeBox);

  auto* infoBox = new QGroupBox("Properties", &dialog);
  auto* infoForm = new QFormLayout(infoBox);
  auto* name = new QLineEdit(surfaceui::Q(surfedit::NextSurfaceName(m_State)), infoBox);
  name->setObjectName("createSurfaceName");
  auto* description = new QLineEdit(infoBox);
  description->setObjectName("createSurfaceDescription");
  auto* style = new QComboBox(infoBox);
  style->setObjectName("createSurfaceStyle");
  for (const SurfaceStyle& entry : m_State.drawing.surfaceStyles) style->addItem(Q(entry.name));
  style->setCurrentText(SurfaceStyles::kStandardName);
  auto* layer = new QComboBox(infoBox);
  layer->setObjectName("createSurfaceLayer");
  auto* layerButton = new QPushButton("...", infoBox);
  layerButton->setObjectName("createSurfaceLayerManager");
  layerButton->setToolTip("Layer manager");
  layerButton->setFixedWidth(32);
  auto* layerRow = new QHBoxLayout;
  layerRow->addWidget(layer, 1);
  layerRow->addWidget(layerButton);
  infoForm->addRow("Name", name);
  infoForm->addRow("Description", description);
  infoForm->addRow("Style", style);
  infoForm->addRow("Surface layer", layerRow);
  root->addWidget(infoBox);

  auto* hint = new QLabel("Selecting OK will create a new surface which will appear in the list of surfaces in the Toolspace.", &dialog);
  hint->setWordWrap(true);
  root->addWidget(hint);
  auto* error = new QLabel(&dialog);
  error->setObjectName("createSurfaceError");
  error->setWordWrap(true);
  QtSetTone(error, "error");
  root->addWidget(error);

  auto* buttons = new QHBoxLayout;
  buttons->addStretch();
  auto* ok = PrimaryButton("OK", &dialog, "ok");
  ok->setObjectName("createSurfaceOk");
  auto* cancel = new QPushButton("Cancel", &dialog);
  cancel->setObjectName("createSurfaceCancel");
  buttons->addWidget(ok);
  buttons->addWidget(cancel);
  root->addLayout(buttons);
  surfaceui::StyleDialog(&dialog);

  bool layerChosen = false;  // REQ-361: follows the name's Object Layers layer until a layer is chosen
  const auto syncLayer = [&] {
    const auto& row = m_State.drawing.drawingSettings.ObjectLayer(ObjectLayerKind::Surface);
    const QSignalBlocker blocker(layer);
    QString shown = layer->currentText();
    if (!layerChosen || row.locked) shown = Q(ResolveObjectLayer(m_State.drawing.drawingSettings, ObjectLayerKind::Surface, S(name->text())));
    layer->clear();
    for (const CadLayerRow& entry : m_State.drawing.drawingLayerTable) layer->addItem(Q(entry.name));
    if (layer->findText(shown) < 0) layer->insertItem(0, shown);
    layer->setCurrentText(shown);
    layer->setEnabled(!row.locked);
    layer->setToolTip(row.locked ? "Locked in Drawing Settings > Object Layers." : QString());
  };
  const auto fillVolumeCombo = [&](QComboBox* combo, bool gridsOnly, const QString& keep) {
    const QSignalBlocker blocker(combo);
    combo->clear();
    combo->addItem("(select)", QString());
    for (const CadSurface& surface : m_State.drawing.cadSurfaces) {
      if (gridsOnly && surface.kind != SurfaceKind::Grid) continue;
      combo->addItem(Q(surface.name), Q(surface.name));
    }
    const int at = combo->findData(keep);
    combo->setCurrentIndex(at >= 0 ? at : 0);
  };
  QString baseName, comparisonName;
  if (m_State.drawing.cadSurfaces.size() >= 2) {
    baseName = Q(m_State.drawing.cadSurfaces[0].name);
    comparisonName = Q(m_State.drawing.cadSurfaces[1].name);
  }
  const auto syncKind = [&] {
    const int index = kind->currentIndex();
    gridBox->setVisible(index == static_cast<int>(surfedit::CreateKind::Grid));
    const bool volume = index == static_cast<int>(surfedit::CreateKind::TinVolume) ||
                        index == static_cast<int>(surfedit::CreateKind::GridVolume);
    volumeBox->setVisible(volume);
    if (volume) {
      const bool gridsOnly = index == static_cast<int>(surfedit::CreateKind::GridVolume);
      fillVolumeCombo(base, gridsOnly, baseName);
      fillVolumeCombo(comparison, gridsOnly, comparisonName);
    }
    error->clear();
    dialog.adjustSize();
  };
  syncLayer();
  syncKind();

  QObject::connect(kind, &QComboBox::currentIndexChanged, &dialog, [&](int) { syncKind(); });
  QObject::connect(base, &QComboBox::currentIndexChanged, &dialog, [&](int) { baseName = base->currentData().toString(); });
  QObject::connect(comparison, &QComboBox::currentIndexChanged, &dialog, [&](int) { comparisonName = comparison->currentData().toString(); });
  QObject::connect(name, &QLineEdit::textChanged, &dialog, [&](const QString& text) {
    ok->setEnabled(!text.isEmpty());
    syncLayer();
  });
  QObject::connect(layer, &QComboBox::activated, &dialog, [&](int) { layerChosen = true; });
  QObject::connect(layerButton, &QPushButton::clicked, &dialog, [&] {
    const bool wasModal = m_ModalOpen;
    ShowLayers();
    m_ModalOpen = wasModal;
    syncLayer();
  });
  QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
  QObject::connect(ok, &QPushButton::clicked, &dialog, [&] {
    surfedit::CreateRequest request;
    request.kind = static_cast<surfedit::CreateKind>(kind->currentIndex());
    request.name = S(name->text());
    request.description = S(description->text());
    request.styleName = S(style->currentText());
    request.layer = S(layer->currentText());
    request.gridOriginX = originX->value();
    request.gridOriginY = originY->value();
    request.gridSpacingX = spacingX->value();
    request.gridSpacingY = spacingY->value();
    request.gridCols = cols->value();
    request.gridRows = rows->value();
    request.volumeBase = S(base->currentData().toString());
    request.volumeComparison = S(comparison->currentData().toString());
    const std::string why = surfedit::CreateSurface(m_State, request, m_Log);
    if (why.empty()) {
      dialog.accept();
    } else {
      error->setText(Q(why));
    }
  });
  dialog.exec();
  m_ModalOpen = outerModal;
  Refresh();
}

// --- Surface Properties -----------------------------------------------------------------------------

void EditorWindow::ShowSurfaceProperties(int surfaceIndex) {
  if (findChild<QDialog*>("surfacePropertiesDialog")) return;
  if (surfaceIndex < 0 || surfaceIndex >= static_cast<int>(m_State.drawing.cadSurfaces.size())) return;
  SurfaceStyles::EnsureStandard(m_State.drawing.surfaceStyles);
  const bool outerModal = m_ModalOpen;
  m_ModalOpen = true;
  const int si = surfaceIndex;

  QDialog dialog(this);
  dialog.setObjectName("surfacePropertiesDialog");
  dialog.resize(600, 480);
  auto* root = new QVBoxLayout(&dialog);
  auto* banner = surfaceui::AddBanner(root, &dialog, "Surface Properties", "Name, definition, analysis and statistics.");
  auto* tabs = new QTabWidget(&dialog);
  tabs->setObjectName("surfacePropertiesTabs");
  root->addWidget(tabs, 1);

  // Information -- staged until OK / Apply, like the 0.7.4 window.
  auto* info = new QWidget(tabs);
  auto* infoLayout = new QVBoxLayout(info);
  auto* nameBox = new QGroupBox("Surface", info);
  auto* nameForm = new QFormLayout(nameBox);
  auto* nameEdit = new QLineEdit(nameBox);
  nameEdit->setObjectName("surfacePropsName");
  auto* descriptionEdit = new QPlainTextEdit(nameBox);
  descriptionEdit->setObjectName("surfacePropsDescription");
  descriptionEdit->setFixedHeight(88);
  nameForm->addRow("Name", nameEdit);
  nameForm->addRow("Description", descriptionEdit);
  auto* nameProblem = new QLabel(nameBox);
  nameProblem->setObjectName("surfacePropsNameProblem");
  nameProblem->setWordWrap(true);
  QtSetTone(nameProblem, "error");
  nameForm->addRow(nameProblem);
  infoLayout->addWidget(nameBox);
  auto* styleBox = new QGroupBox("Default styles", info);
  auto* styleRow = new QHBoxLayout(styleBox);
  auto* styleCombo = new QComboBox(styleBox);
  styleCombo->setObjectName("surfacePropsStyle");
  auto* editStyle = new QPushButton("Edit...", styleBox);
  editStyle->setObjectName("surfacePropsEditStyle");
  styleRow->addWidget(new QLabel("Surface style:", styleBox));
  styleRow->addWidget(styleCombo, 1);
  styleRow->addWidget(editStyle);
  infoLayout->addWidget(styleBox);
  infoLayout->addStretch();
  tabs->addTab(info, "Information");

  // Definition
  auto* definition = new QWidget(tabs);
  auto* definitionLayout = new QVBoxLayout(definition);
  auto* summary = MakeTable(definition, "surfacePropsDefinitionOptions", {"Definition Options", "Value"});
  summary->setRowCount(3);
  summary->setFixedHeight(132);
  summary->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  definitionLayout->addWidget(summary);
  auto* f2fBox = new QGroupBox("Field-to-Finish live sources", definition);
  auto* f2fLayout = new QVBoxLayout(f2fBox);
  auto* f2fBreaklinesCheck = new QCheckBox("Include Field-to-Finish breaklines (live)", f2fBox);
  f2fBreaklinesCheck->setObjectName("surfacePropsF2fBreaklines");
  auto* f2fPointsCheck = new QCheckBox("Include Field-to-Finish ground points (live)", f2fBox);
  f2fPointsCheck->setObjectName("surfacePropsF2fPoints");
  f2fLayout->addWidget(f2fBreaklinesCheck);
  f2fLayout->addWidget(f2fPointsCheck);
  definitionLayout->addWidget(f2fBox);
  definitionLayout->addWidget(new QLabel("Operations", definition));
  auto* operationsRow = new QHBoxLayout;
  auto* operations = MakeTable(definition, "surfacePropsOperations", {"Operation Type", "Parameters"});
  auto* moveColumn = new QVBoxLayout;
  auto* moveUp = new QPushButton("Move up", definition);
  moveUp->setObjectName("surfacePropsMoveUp");
  auto* moveDown = new QPushButton("Move down", definition);
  moveDown->setObjectName("surfacePropsMoveDown");
  moveColumn->addWidget(moveUp);
  moveColumn->addWidget(moveDown);
  moveColumn->addStretch();
  operationsRow->addLayout(moveColumn);
  operationsRow->addWidget(operations, 1);
  definitionLayout->addLayout(operationsRow, 1);
  auto* noItems = new QLabel("(no definition items \xe2\x80\x94 add them from the Surfaces manager)", definition);
  noItems->setObjectName("surfacePropsNoItems");
  definitionLayout->addWidget(noItems);
  tabs->addTab(definition, "Definition");

  // Analysis
  auto* analysis = new QWidget(tabs);
  auto* analysisLayout = new QVBoxLayout(analysis);
  auto* analysisBox = new QGroupBox("Ranges", analysis);
  auto* analysisForm = new QFormLayout(analysisBox);
  auto* analysisType = new QComboBox(analysisBox);
  analysisType->setObjectName("surfacePropsAnalysisType");
  analysisType->addItems({"None", "Elevations", "Slope", "Direction", "Slope angle"});
  auto* rangeCount = new QSpinBox(analysisBox);
  rangeCount->setObjectName("surfacePropsRangeCount");
  rangeCount->setRange(1, 64);
  rangeCount->setValue(8);
  auto* run = new QPushButton("Run", analysisBox);
  run->setObjectName("surfacePropsRun");
  analysisForm->addRow("Analysis type", analysisType);
  analysisForm->addRow("Range count", rangeCount);
  analysisForm->addRow(run);
  analysisLayout->addWidget(analysisBox);
  analysisLayout->addWidget(new QLabel("Range Details", analysis));
  auto* bands = MakeTable(analysis, "surfacePropsBands", {"ID", "Upper bound", "Color"});
  analysisLayout->addWidget(bands, 1);
  tabs->addTab(analysis, "Analysis");

  // Statistics
  auto* statistics = new QWidget(tabs);
  auto* statisticsLayout = new QVBoxLayout(statistics);
  auto* statisticsNote = new QLabel(statistics);
  statisticsNote->setObjectName("surfacePropsStatsNote");
  statisticsNote->setWordWrap(true);
  auto* statisticsTable = MakeTable(statistics, "surfacePropsStatistics", {"Property", "Value"});
  statisticsLayout->addWidget(statisticsNote);
  statisticsLayout->addWidget(statisticsTable, 1);
  tabs->addTab(statistics, "Statistics");

  auto* buttons = new QHBoxLayout;
  buttons->addStretch();
  auto* ok = PrimaryButton("OK", &dialog, "ok");
  ok->setObjectName("surfacePropsOk");
  auto* cancel = new QPushButton("Cancel", &dialog);
  cancel->setObjectName("surfacePropsCancel");
  auto* apply = new QPushButton("Apply", &dialog);
  apply->setObjectName("surfacePropsApply");
  buttons->addWidget(ok);
  buttons->addWidget(cancel);
  buttons->addWidget(apply);
  root->addLayout(buttons);
  surfaceui::StyleDialog(&dialog);

  const auto surface = [&]() -> CadSurface& { return m_State.drawing.cadSurfaces[static_cast<size_t>(si)]; };
  std::string committedStyle = surface().styleName.empty() ? std::string(SurfaceStyles::kStandardName) : surface().styleName;
  const auto fillStyles = [&](const std::string& select) {
    const QSignalBlocker blocker(styleCombo);
    styleCombo->clear();
    for (const SurfaceStyle& entry : m_State.drawing.surfaceStyles) styleCombo->addItem(Q(entry.name));
    if (styleCombo->findText(Q(select)) < 0) styleCombo->addItem(Q(select));
    styleCombo->setCurrentText(Q(select));
  };
  const auto retitle = [&] {
    dialog.setWindowTitle(Q("Surface Properties - " + surface().name));
    banner->setText(QString("<div style='font-size:15pt;font-weight:600'>Surface Properties</div><div>%1</div>")
                        .arg(Q(surface().name).toHtmlEscaped()));
  };
  nameEdit->setText(Q(surface().name));
  descriptionEdit->setPlainText(Q(surface().description));
  fillStyles(committedStyle);
  retitle();

  std::vector<surfedit::DefinitionRow> definitionRows;
  const auto loadDefinition = [&](int select) {
    const CadSurface& s = surface();
    summary->setItem(0, 0, ReadOnlyItem("Build"));
    summary->setItem(0, 1, ReadOnlyItem("automatic"));
    summary->setItem(1, 0, ReadOnlyItem("Data operations"));
    QString dataText = QString("%1 group(s), %2 file(s), %3 breakline(s)")
                           .arg(s.sourcePointGroups.size()).arg(s.sourcePointFiles.size()).arg(s.breaklines.size());
    if (s.scan.linked()) dataText += " + point cloud";
    if (s.fieldToFinishBreaklines || s.fieldToFinishPoints) dataText += " + Field-to-Finish (live)";
    summary->setItem(1, 1, ReadOnlyItem(dataText));
    const bool f2fEligible = !ActiveDrawingReadOnly() && !m_State.blockEditActive && !s.dataShortcutReadOnly &&
                             !s.isVolumeSurface() && !s.gradingGroup && s.kind == SurfaceKind::Tin;
    {
      const QSignalBlocker b1(f2fBreaklinesCheck);
      const QSignalBlocker b2(f2fPointsCheck);
      f2fBreaklinesCheck->setChecked(s.fieldToFinishBreaklines);
      f2fPointsCheck->setChecked(s.fieldToFinishPoints);
      f2fBreaklinesCheck->setEnabled(f2fEligible);
      f2fPointsCheck->setEnabled(f2fEligible);
    }
    summary->setItem(2, 0, ReadOnlyItem("Edit operations"));
    summary->setItem(2, 1, ReadOnlyItem(QString("%1 edge swap(s), %2 added point(s), %3 deleted point(s)")
                                             .arg(s.swappedEdgePicks.size()).arg(s.addedPointXyz.size() / 3).arg(s.deletedPointPicks.size())));
    definitionRows = surfedit::DefinitionRows(s);
    operations->setRowCount(static_cast<int>(definitionRows.size()));
    for (int row = 0; row < static_cast<int>(definitionRows.size()); ++row) {
      operations->setItem(row, 0, ReadOnlyItem(definitionRows[static_cast<size_t>(row)].type));
      operations->setItem(row, 1, ReadOnlyItem(Q(definitionRows[static_cast<size_t>(row)].param)));
    }
    noItems->setVisible(definitionRows.empty());
    if (!definitionRows.empty()) operations->selectRow(std::clamp(select, 0, static_cast<int>(definitionRows.size()) - 1));
    const int current = operations->currentRow();
    moveUp->setEnabled(surfedit::CanMoveDefinitionRow(definitionRows, current, -1));
    moveDown->setEnabled(surfedit::CanMoveDefinitionRow(definitionRows, current, 1));
  };
  const auto currentStyle = [&]() -> SurfaceStyle* {
    SurfaceStyle* found = SurfaceStyles::Find(m_State.drawing.surfaceStyles, surface().styleName);
    return found ? found : &SurfaceStyles::EnsureStandard(m_State.drawing.surfaceStyles);
  };
  const auto loadAnalysis = [&] {
    const SurfaceStyle* style = currentStyle();
    {
      const QSignalBlocker blocker(analysisType);
      analysisType->setCurrentIndex(static_cast<int>(style->analysisMode));
    }
    bands->setRowCount(static_cast<int>(style->bands.size()));
    for (int row = 0; row < static_cast<int>(style->bands.size()); ++row) {
      const SurfaceBand& band = style->bands[static_cast<size_t>(row)];
      bands->setItem(row, 0, ReadOnlyItem(QString::number(row + 1)));
      bands->setItem(row, 1, ReadOnlyItem(QString::number(band.upperBound, 'g', 4)));
      auto* color = ReadOnlyItem(Q(band.color));
      color->setIcon(surfaceui::Swatch(band.color));
      bands->setItem(row, 2, color);
    }
  };
  const auto loadStatistics = [&] {
    const CadSurface& s = surface();
    const SurfaceStats stats = s.tin ? ComputeSurfaceStats(s.tin->vertsXyz, s.tin->indices, SurfaceBreaklineCount(m_State, s),
                                                           s.isVolumeSurface())
                                     : SurfaceStats{};
    statisticsTable->setRowCount(0);
    if (!stats.built) {
      statisticsNote->setText(QString("Not built. Add definition items from the Surfaces manager, then Rebuild.%1")
                                  .arg(s.lastBuildMessage.empty() ? QString() : "\n" + Q(s.lastBuildMessage)));
      statisticsTable->hide();
      return;
    }
    statisticsNote->clear();
    statisticsTable->show();
    const auto add = [&](const QString& key, const QString& value) {
      const int row = statisticsTable->rowCount();
      statisticsTable->insertRow(row);
      statisticsTable->setItem(row, 0, ReadOnlyItem(key));
      statisticsTable->setItem(row, 1, ReadOnlyItem(value));
    };
    add("Points", QString::number(stats.points));
    add("Triangles", QString::number(stats.triangles));
    add("Edges", QString::number(stats.uniqueEdges));
    add("Breaklines", QString::number(stats.breaklineEdges));
    // Statistics are in the drawing's local frame; show world coordinates, as Civil 3D does.
    add("X range", QString("%1 to %2").arg(QString::fromStdString(FormatLinear(stats.minX + m_State.drawing.worldDocumentOriginX, 3))).arg(QString::fromStdString(FormatLinear(stats.maxX + m_State.drawing.worldDocumentOriginX, 3))));
    add("Y range", QString("%1 to %2").arg(QString::fromStdString(FormatLinear(stats.minY + m_State.drawing.worldDocumentOriginY, 3))).arg(QString::fromStdString(FormatLinear(stats.maxY + m_State.drawing.worldDocumentOriginY, 3))));
    add("Elevation", QString("%1 to %2").arg(QString::fromStdString(FormatLinear(stats.minZ, 3))).arg(QString::fromStdString(FormatLinear(stats.maxZ, 3))));
    add("2D area", QString::fromStdString(FormatLinear(stats.area2d, 3)));
    add("3D area", QString::fromStdString(FormatLinear(stats.area3d, 3)));
    add("Slope", QString("%1% to %2% (mean %3%)").arg(QString::fromStdString(FormatLinear(stats.minSlopePct, 2))).arg(QString::fromStdString(FormatLinear(stats.maxSlopePct, 2))).arg(QString::fromStdString(FormatLinear(stats.meanSlopePct, 2))));
    add("Slope (deg)", QString("%1 to %2 (mean %3)").arg(QString::fromStdString(FormatLinear(stats.minSlopeDeg, 2))).arg(QString::fromStdString(FormatLinear(stats.maxSlopeDeg, 2))).arg(QString::fromStdString(FormatLinear(stats.meanSlopeDeg, 2))));
    if (s.isVolumeSurface()) {
      const int units = m_State.drawing.drawingInsUnits;
      const auto volume = [&](double v) { return Q(FormatLinear(VolumeInCountedUnit(v, units), 3)); };
      add(QString("Volume (%1)").arg(VolumeUnitLabel(units)),
          QString("cut %1  fill %2").arg(volume(stats.volumeCutFt3), volume(stats.volumeFillFt3)));
    }
  };
  // Analysis edits apply immediately and undoably (as in 0.7.4); they may copy a shared style, which
  // moves this surface to the copy, so the staged style follows when the user had not changed it.
  const auto afterStyleChange = [&] {
    const std::string now = surface().styleName.empty() ? std::string(SurfaceStyles::kStandardName) : surface().styleName;
    if (S(styleCombo->currentText()) == committedStyle) fillStyles(now);
    committedStyle = now;
    loadAnalysis();
    m_Viewport->update();
  };
  loadDefinition(0);
  loadAnalysis();
  loadStatistics();

  QObject::connect(operations, &QTableWidget::currentCellChanged, &dialog, [&](int row, int, int, int) {
    moveUp->setEnabled(surfedit::CanMoveDefinitionRow(definitionRows, row, -1));
    moveDown->setEnabled(surfedit::CanMoveDefinitionRow(definitionRows, row, 1));
  });
  const auto moveSelected = [&](int delta) {
    const int row = operations->currentRow();
    if (surfedit::MoveDefinitionRow(m_State, si, definitionRows, row, delta)) {
      loadDefinition(row + delta);
      m_Viewport->update();
    }
  };
  QObject::connect(moveUp, &QPushButton::clicked, &dialog, [&] { moveSelected(-1); });
  QObject::connect(moveDown, &QPushButton::clicked, &dialog, [&] { moveSelected(1); });
  auto toggleF2fSource = [&](bool breaklinesFlag, bool checked) {
    if (ActiveDrawingReadOnly() || m_State.blockEditActive) return;
    CadSurface& s = surface();
    if (s.dataShortcutReadOnly || s.isVolumeSurface() || s.gradingGroup || s.kind != SurfaceKind::Tin) return;
    PushUndoSnapshot(m_State, breaklinesFlag ? "Toggle Field-to-Finish breaklines" : "Toggle Field-to-Finish points");
    CadSurface& target = surface();
    if (breaklinesFlag)
      target.fieldToFinishBreaklines = checked;
    else
      target.fieldToFinishPoints = checked;
    target.importedFixedTin = false;
    BuildSurfaceFromSources(m_State, target, m_Log);
    BumpCadGpuCache(m_State);
    target.builtAtRevision = m_State.cadGpuRevision;
    loadDefinition(operations->currentRow());
    loadStatistics();
    m_Viewport->update();
  };
  QObject::connect(f2fBreaklinesCheck, &QCheckBox::toggled, &dialog,
                   [&](bool checked) { toggleF2fSource(true, checked); });
  QObject::connect(f2fPointsCheck, &QCheckBox::toggled, &dialog,
                   [&](bool checked) { toggleF2fSource(false, checked); });
  QObject::connect(analysisType, &QComboBox::activated, &dialog, [&](int index) {
    surfedit::SetAnalysisMode(m_State, si, static_cast<SurfaceAnalysisMode>(index), m_Log);
    afterStyleChange();
  });
  QObject::connect(run, &QPushButton::clicked, &dialog, [&] {
    surfedit::RunAnalysisBands(m_State, si, rangeCount->value(), m_Log);
    afterStyleChange();
  });
  QObject::connect(editStyle, &QPushButton::clicked, &dialog, [&] {
    const bool wasModal = m_ModalOpen;
    ShowSurfaceStyles(styleCombo->currentText(), false);
    m_ModalOpen = wasModal;
    std::string keep = S(styleCombo->currentText());
    if (!SurfaceStyles::Find(m_State.drawing.surfaceStyles, keep)) keep = surface().styleName.empty() ? std::string(SurfaceStyles::kStandardName) : surface().styleName;
    committedStyle = surface().styleName.empty() ? std::string(SurfaceStyles::kStandardName) : surface().styleName;
    fillStyles(keep);
    loadAnalysis();
  });
  const auto applyInfo = [&]() -> bool {
    if (!surfedit::ApplySurfaceInfo(m_State, si, S(nameEdit->text()), S(descriptionEdit->toPlainText()), S(styleCombo->currentText()), m_Log))
      return false;
    committedStyle = S(styleCombo->currentText());
    retitle();
    loadAnalysis();
    loadStatistics();
    return true;
  };
  // A refused name keeps the dialog open and says why (the reason is also in the command history).
  const auto commit = [&]() -> bool {
    const bool applied = applyInfo();
    nameProblem->setText(applied || m_Log.empty() ? QString() : Q(m_Log.back()));
    return applied;
  };
  QObject::connect(apply, &QPushButton::clicked, &dialog, [&] { commit(); });
  QObject::connect(ok, &QPushButton::clicked, &dialog, [&] {
    if (commit()) dialog.accept();
  });
  QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
  dialog.exec();
  m_ModalOpen = outerModal;
  Refresh();
}

void EditorWindow::ShowSurfaceSpotGrid(int surfaceIndex) {
  if (surfaceIndex < 0 || static_cast<size_t>(surfaceIndex) >= m_State.drawing.cadSurfaces.size()) return;
  const CadSurface& surf = m_State.drawing.cadSurfaces[static_cast<size_t>(surfaceIndex)];
  const bool outerModal = m_ModalOpen;
  m_ModalOpen = true;

  QDialog dialog(this);
  dialog.setObjectName("surfaceSpotGridDialog");
  dialog.setWindowTitle("Spot Elevations on Grid");
  dialog.setModal(true);
  auto* root = new QVBoxLayout(&dialog);
  root->setContentsMargins(14, 12, 14, 12);
  root->setSpacing(10);
  surfaceui::AddBanner(root, &dialog, "Spot Elevations on Grid",
                       QString("Place linked %1 labels at regular X/Y grid intersections on \"%2\".")
                           .arg(surf.isVolumeSurface() ? "cut/fill depth" : "spot elevation", Q(surf.name)));

  auto* form = new QFormLayout;
  form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  form->setHorizontalSpacing(12);
  form->setVerticalSpacing(8);
  const QString unitText = Q(CadDrawingInsUnitsAbbrev(m_State.drawing.drawingInsUnits));
  auto* dxSpin = new FullPrecisionSpinBox(&dialog);
  dxSpin->setObjectName("surfaceSpotGridDx");
  dxSpin->setRange(0.1, 100000.0);
  dxSpin->setValue(20.0);
  dxSpin->setSuffix(" " + unitText);
  auto* dySpin = new FullPrecisionSpinBox(&dialog);
  dySpin->setObjectName("surfaceSpotGridDy");
  dySpin->setRange(0.1, 100000.0);
  dySpin->setValue(20.0);
  dySpin->setSuffix(" " + unitText);
  auto* decSpin = new QSpinBox(&dialog);
  decSpin->setObjectName("surfaceSpotGridDecimals");
  decSpin->setRange(0, 4);
  decSpin->setValue(surf.isVolumeSurface() ? 0 : std::clamp(m_State.displayLinearPrecision, 0, 4));
  form->addRow("X spacing", dxSpin);
  form->addRow("Y spacing", dySpin);
  form->addRow("Decimal places", decSpin);
  root->addLayout(form);

  auto* buttons = new QHBoxLayout;
  buttons->addStretch(1);
  auto* cancel = new QPushButton("Cancel", &dialog);
  cancel->setObjectName("surfaceSpotGridCancel");
  auto* ok = new QPushButton("Place Grid", &dialog);
  ok->setObjectName("surfaceSpotGridOk");
  ok->setProperty("primary", true);
  ok->setDefault(true);
  buttons->addWidget(cancel);
  buttons->addWidget(ok);
  root->addLayout(buttons);

  QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
  QObject::connect(ok, &QPushButton::clicked, &dialog, &QDialog::accept);
  dialog.resize(400, 230);
  const int result = dialog.exec();
  m_ModalOpen = outerModal;
  if (result == QDialog::Accepted) {
    const std::string escaped = surf.name.find(',') == std::string::npos ? surf.name : ("\"" + surf.name + "\"");
    Submit(QString("SURFLABEL %1, GRID, %2, %3, %4")
               .arg(Q(escaped))
               .arg(dxSpin->value(), 0, 'f', 4)
               .arg(dySpin->value(), 0, 'f', 4)
               .arg(decSpin->value()));
  }
  Refresh();
}

void EditorWindow::ShowCreateSurfaceProfile(int preferredSurfaceIndex) {
  if (auto* prior = findChild<QDialog*>("createSurfaceProfileDialog")) {
    prior->close();
  }

  auto* dialog = new QDialog(this);
  dialog->setObjectName("createSurfaceProfileDialog");
  dialog->setWindowTitle("Create Surface Profile");
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setModal(false);

  auto* root = new QVBoxLayout(dialog);
  root->setContentsMargins(14, 12, 14, 12);
  root->setSpacing(10);
  surfaceui::AddBanner(root, dialog, "Create Surface Profile",
                       "Sample one or more built surfaces along an alignment and place a labeled profile view.");

  auto* scroll = new QScrollArea(dialog);
  scroll->setObjectName("createSurfaceProfileScroll");
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  auto* body = new QWidget(scroll);
  auto* bodyLayout = new QHBoxLayout(body);
  bodyLayout->setContentsMargins(0, 0, 0, 0);
  bodyLayout->setSpacing(12);

  // --- Alignment & surfaces ---
  auto* sourceBox = new QGroupBox("Alignment and surfaces", body);
  sourceBox->setObjectName("profileCreateSourceBox");
  auto* sourceLayout = new QVBoxLayout(sourceBox);
  sourceLayout->setContentsMargins(10, 12, 10, 10);
  sourceLayout->setSpacing(8);
  auto* sourceForm = new QFormLayout;
  sourceForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  sourceForm->setHorizontalSpacing(12);
  sourceForm->setVerticalSpacing(6);

  auto* alignCombo = new QComboBox(sourceBox);
  alignCombo->setObjectName("profileCreateAlignment");
  alignCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  alignCombo->setMinimumContentsLength(12);
  int selectedAlignRow = -1;
  std::uint64_t selectedAlignId = 0;
  for (const SelectedEntity& sel : m_State.selection) {
    if (sel.type == SelectedEntity::Type::Alignment && sel.index >= 0 &&
        static_cast<size_t>(sel.index) < m_State.drawing.alignments.size()) {
      selectedAlignId = m_State.drawing.alignments[static_cast<size_t>(sel.index)].id;
      break;
    }
  }
  alignment::StationFormat staFmt = m_State.drawing.alignmentStationFormat;
  staFmt.decimals = 0;
  for (size_t i = 0; i < m_State.drawing.alignments.size(); ++i) {
    const auto& a = m_State.drawing.alignments[i];
    const QString label = QString("%1 (%2\xe2\x80\x93%3)")
                              .arg(Q(a.name),
                                   Q(alignment::FormatStation(a.StartStation(), staFmt)),
                                   Q(alignment::FormatStation(a.EndStationWithEquations(), staFmt)));
    alignCombo->addItem(label, Q(a.name));
    alignCombo->setItemData(static_cast<int>(i), QVariant::fromValue<qulonglong>(a.id), Qt::UserRole + 1);
    if (selectedAlignId != 0 && a.id == selectedAlignId) selectedAlignRow = static_cast<int>(i);
  }
  if (selectedAlignRow >= 0) alignCombo->setCurrentIndex(selectedAlignRow);
  sourceForm->addRow("Alignment", alignCombo);

  auto* surfaceList = new QListWidget(sourceBox);
  surfaceList->setObjectName("profileCreateSurfaces");
  surfaceList->setSelectionMode(QAbstractItemView::SingleSelection);
  surfaceList->setFixedHeight(104);
  int defaultCheckRow = -1;
  for (size_t i = 0; i < m_State.drawing.cadSurfaces.size(); ++i) {
    const CadSurface& s = m_State.drawing.cadSurfaces[i];
    if (!s.tin || s.tin->indices.empty()) continue;
    auto* item = new QListWidgetItem(Q(s.name), surfaceList);
    item->setData(Qt::UserRole, Q(s.name));
    item->setData(Qt::UserRole + 1, QString());
    item->setData(Qt::UserRole + 2, false);
    item->setFlags(item->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable);
    item->setCheckState(Qt::Unchecked);
    const int row = surfaceList->count() - 1;
    if (static_cast<int>(i) == preferredSurfaceIndex) {
      defaultCheckRow = row;
    } else if (defaultCheckRow < 0 && !s.isVolumeSurface()) {
      defaultCheckRow = row;
    }
  }
  if (defaultCheckRow < 0 && surfaceList->count() > 0) defaultCheckRow = 0;
  if (defaultCheckRow >= 0) {
    surfaceList->item(defaultCheckRow)->setCheckState(Qt::Checked);
    surfaceList->setCurrentRow(defaultCheckRow);
  }
  sourceForm->addRow("Surfaces to sample", surfaceList);

  auto* nameEdit = new QLineEdit(sourceBox);
  nameEdit->setObjectName("profileCreateName");
  nameEdit->setPlaceholderText("Profile name");
  sourceForm->addRow("Profile name", nameEdit);
  sourceLayout->addLayout(sourceForm);

  auto* surfaceHint = new QLabel(sourceBox);
  surfaceHint->setObjectName("profileCreateNamePreview");
  surfaceHint->setWordWrap(true);
  QtSetTone(surfaceHint, "quiet");
  sourceLayout->addWidget(surfaceHint);
  sourceLayout->addStretch(1);
  bodyLayout->addWidget(sourceBox, 10);

  // --- Profile view placement & scales ---
  auto* viewBox = new QGroupBox("Profile view and scales", body);
  viewBox->setObjectName("profileCreateViewBox");
  auto* viewLayout = new QVBoxLayout(viewBox);
  viewLayout->setContentsMargins(10, 12, 10, 10);
  viewLayout->setSpacing(8);
  auto* viewForm = new QFormLayout;
  viewForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  viewForm->setHorizontalSpacing(12);
  viewForm->setVerticalSpacing(6);

  struct ExistingFrame {
    std::uint64_t alignmentId = 0;
    double worldX = 0.0;
    double worldY = 0.0;
    double hScale = 1.0;
    double vScale = 10.0;
    QString label;
  };
  auto existingFrames = std::make_shared<std::vector<ExistingFrame>>();
  for (const CadSurfaceProfile& p : m_State.drawing.surfaceProfiles) {
    const double wx = p.viewX + m_State.drawing.worldDocumentOriginX;
    const double wy = p.viewY + m_State.drawing.worldDocumentOriginY;
    const bool seen = std::any_of(existingFrames->begin(), existingFrames->end(), [&](const ExistingFrame& f) {
      return f.alignmentId == p.alignmentId &&
             std::abs(f.worldX - wx) < 1.0e-3 && std::abs(f.worldY - wy) < 1.0e-3 &&
             std::abs(f.hScale - p.horizontalScale) < 1.0e-6 && std::abs(f.vScale - p.verticalScale) < 1.0e-6;
    });
    if (seen) continue;
    QString frameTitle = Q(p.name);
    for (const auto& a : m_State.drawing.alignments) {
      if (a.id == p.alignmentId && !a.name.empty()) {
        frameTitle = Q(a.name);
        break;
      }
    }
    existingFrames->push_back({p.alignmentId, wx, wy, p.horizontalScale, p.verticalScale,
                               QString("Existing: %1 (%2, %3)")
                                   .arg(frameTitle)
                                   .arg(wx, 0, 'f', 0)
                                   .arg(wy, 0, 'f', 0)});
  }

  auto* placementCombo = new QComboBox(viewBox);
  placementCombo->setObjectName("profileCreatePlacement");
  placementCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  placementCombo->setMinimumContentsLength(12);
  auto matchingFrames = std::make_shared<std::vector<ExistingFrame>>();
  auto populatePlacement = [alignCombo, placementCombo, existingFrames, matchingFrames]() {
    const QSignalBlocker bp(placementCombo);
    const std::uint64_t currentAlignId = alignCombo->currentData(Qt::UserRole + 1).toULongLong();
    placementCombo->clear();
    matchingFrames->clear();
    placementCombo->addItem("New profile view at origin");
    for (const ExistingFrame& f : *existingFrames) {
      if (currentAlignId != 0 && f.alignmentId != currentAlignId) continue;
      matchingFrames->push_back(f);
      placementCombo->addItem(f.label);
    }
  };
  populatePlacement();
  viewForm->addRow("Placement", placementCombo);

  // Suggest a clean default origin to the right of built surfaces and existing profile views
  // so immediate OK creates a distinct non-overlapping frame rather than colliding with an older one.
  double maxLocalX = 0.0, minLocalY = 0.0, maxLocalY = 0.0;
  bool haveExtent = false;
  auto extendBox = [&](double x, double y) {
    if (!haveExtent) { maxLocalX = x; minLocalY = y; maxLocalY = y; haveExtent = true; }
    else { maxLocalX = std::max(maxLocalX, x); minLocalY = std::min(minLocalY, y); maxLocalY = std::max(maxLocalY, y); }
  };
  for (const CadSurface& s : m_State.drawing.cadSurfaces) {
    if (!s.tin) continue;
    for (size_t vi = 0; vi + 2 < s.tin->vertsXyz.size(); vi += 3) {
      extendBox(s.tin->vertsXyz[vi], s.tin->vertsXyz[vi + 1]);
    }
  }
  for (const CadSurfaceProfile& p : m_State.drawing.surfaceProfiles) {
    const double spanX = p.stations.empty() ? 0.0 : p.stations.back() * std::max(0.001, p.horizontalScale);
    extendBox(p.viewX + spanX, p.viewY);
  }
  double defaultWorldX = 0.0, defaultWorldY = 0.0;
  if (haveExtent) {
    const double suggestedLocalX = maxLocalX + 120.0;
    const double suggestedLocalY = minLocalY + (maxLocalY - minLocalY) * 0.25;
    defaultWorldX = suggestedLocalX + m_State.drawing.worldDocumentOriginX;
    defaultWorldY = suggestedLocalY + m_State.drawing.worldDocumentOriginY;
    defaultWorldX = std::ceil(defaultWorldX / 10.0) * 10.0;
    defaultWorldY = std::round(defaultWorldY / 10.0) * 10.0;
  }

  auto* originX = new FullPrecisionSpinBox(viewBox);
  originX->setObjectName("profileCreateOriginX");
  originX->setRange(-1.0e9, 1.0e9);
  originX->setValue(defaultWorldX);
  originX->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  originX->setMinimumWidth(96);

  auto* originY = new FullPrecisionSpinBox(viewBox);
  originY->setObjectName("profileCreateOriginY");
  originY->setRange(-1.0e9, 1.0e9);
  originY->setValue(defaultWorldY);
  originY->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  originY->setMinimumWidth(96);

  auto* pickOrigin = new QPushButton("Pick in Drawing...", viewBox);
  pickOrigin->setObjectName("profileCreatePickOrigin");
  pickOrigin->setToolTip("Click the bottom-left origin for the profile view grid in model space.");

  auto* originRow = new QHBoxLayout;
  originRow->setContentsMargins(0, 0, 0, 0);
  originRow->setSpacing(6);
  auto* eLbl = new QLabel("E", viewBox); QtSetTone(eLbl, "quiet");
  auto* nLbl = new QLabel("N", viewBox); QtSetTone(nLbl, "quiet");
  originRow->addWidget(eLbl);
  originRow->addWidget(originX, 1);
  originRow->addWidget(nLbl);
  originRow->addWidget(originY, 1);
  viewForm->addRow("View origin", originRow);
  viewForm->addRow("", pickOrigin);

  const QString unitText = Q(CadDrawingInsUnitsAbbrev(m_State.drawing.drawingInsUnits));
  auto* intervalSpin = new FullPrecisionSpinBox(viewBox);
  intervalSpin->setObjectName("profileCreateInterval");
  intervalSpin->setRange(0.1, 10000.0);
  intervalSpin->setValue(5.0);
  intervalSpin->setSuffix(" " + unitText);
  intervalSpin->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  intervalSpin->setMinimumWidth(96);
  viewForm->addRow("Sample interval", intervalSpin);

  auto* hScaleSpin = new FullPrecisionSpinBox(viewBox);
  hScaleSpin->setObjectName("profileCreateHScale");
  hScaleSpin->setRange(0.001, 1000.0);
  hScaleSpin->setValue(1.0);
  hScaleSpin->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  hScaleSpin->setMinimumWidth(80);

  auto* vScaleSpin = new FullPrecisionSpinBox(viewBox);
  vScaleSpin->setObjectName("profileCreateVScale");
  vScaleSpin->setRange(0.001, 1000.0);
  vScaleSpin->setValue(10.0);
  vScaleSpin->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  vScaleSpin->setMinimumWidth(80);

  auto* exagLabel = new QLabel(viewBox);
  exagLabel->setObjectName("profileCreateExaggeration");
  QtSetTone(exagLabel, "quiet");

  auto* scaleRow = new QHBoxLayout;
  scaleRow->setContentsMargins(0, 0, 0, 0);
  scaleRow->setSpacing(6);
  auto* hLbl = new QLabel("H", viewBox); QtSetTone(hLbl, "quiet");
  auto* vLbl = new QLabel("V", viewBox); QtSetTone(vLbl, "quiet");
  scaleRow->addWidget(hLbl);
  scaleRow->addWidget(hScaleSpin, 1);
  scaleRow->addWidget(vLbl);
  scaleRow->addWidget(vScaleSpin, 1);
  scaleRow->addWidget(exagLabel);
  viewForm->addRow("Grid scale", scaleRow);
  viewLayout->addLayout(viewForm);
  viewLayout->addStretch(1);
  bodyLayout->addWidget(viewBox, 11);

  scroll->setWidget(body);
  root->addWidget(scroll, 1);

  auto* rule = new QFrame(dialog);
  rule->setFrameShape(QFrame::HLine);
  rule->setFrameShadow(QFrame::Plain);
  root->addWidget(rule);

  auto* status = new QLabel(dialog);
  status->setObjectName("profileCreateStatus");
  status->setWordWrap(true);
  QtSetTone(status, "quiet");
  root->addWidget(status);

  auto* buttons = new QHBoxLayout;
  buttons->addStretch(1);
  auto* cancel = new QPushButton("Cancel", dialog);
  cancel->setObjectName("profileCreateCancel");
  auto* ok = PrimaryButton("Create Profile View", dialog, "profileCreateOk");
  ok->setDefault(true);
  buttons->addWidget(cancel);
  buttons->addWidget(ok);
  root->addLayout(buttons);

  auto uniqueProfileName = [this](const QString& base, const QStringList& pending) {
    auto taken = [&](const QString& candidate) {
      const std::string utf8 = S(candidate);
      if (pending.contains(candidate, Qt::CaseInsensitive)) return true;
      return std::any_of(m_State.drawing.surfaceProfiles.begin(), m_State.drawing.surfaceProfiles.end(),
                         [&](const CadSurfaceProfile& p) { return p.name == utf8; });
    };
    if (!taken(base)) return base;
    for (int n = 2; n < 1000; ++n) {
      const QString next = QString("%1 %2").arg(base).arg(n);
      if (!taken(next)) return next;
    }
    return base;
  };

  auto checkedRows = [surfaceList]() {
    QList<int> rows;
    for (int r = 0; r < surfaceList->count(); ++r) {
      auto* item = surfaceList->item(r);
      if (item && item->checkState() == Qt::Checked) rows.push_back(r);
    }
    return rows;
  };

  auto activeEditRow = [surfaceList, checkedRows]() -> int {
    const QList<int> rows = checkedRows();
    if (rows.isEmpty()) return -1;
    const int cur = surfaceList->currentRow();
    if (rows.contains(cur)) return cur;
    return rows.front();
  };

  auto ensureRowNames = [alignCombo, surfaceList, uniqueProfileName]() {
    const QSignalBlocker bl(surfaceList);
    const QString alignName = alignCombo->currentData().toString();
    QStringList assigned;
    for (int r = 0; r < surfaceList->count(); ++r) {
      auto* item = surfaceList->item(r);
      if (!item || item->checkState() != Qt::Checked) continue;
      const bool edited = item->data(Qt::UserRole + 2).toBool();
      QString n = item->data(Qt::UserRole + 1).toString();
      if (!edited && !alignName.isEmpty()) {
        n = uniqueProfileName(QString("%1 - %2").arg(item->data(Qt::UserRole).toString(), alignName), assigned);
        item->setData(Qt::UserRole + 1, n);
      }
      assigned.push_back(n);
    }
  };

  auto refreshUi = [this, alignCombo, surfaceList, nameEdit, surfaceHint, placementCombo, matchingFrames,
                    originX, originY, pickOrigin, hScaleSpin, vScaleSpin, exagLabel, status, ok,
                    checkedRows, activeEditRow, ensureRowNames]() {
    const int placeIx = placementCombo->currentIndex();
    const bool newView = (placeIx <= 0);
    originX->setEnabled(newView);
    originY->setEnabled(newView);
    pickOrigin->setEnabled(newView);
    hScaleSpin->setEnabled(newView);
    vScaleSpin->setEnabled(newView);
    if (!newView && placeIx - 1 < static_cast<int>(matchingFrames->size())) {
      const ExistingFrame& f = (*matchingFrames)[static_cast<size_t>(placeIx - 1)];
      const QSignalBlocker bx(originX), by(originY), bh(hScaleSpin), bv(vScaleSpin);
      originX->setValue(f.worldX);
      originY->setValue(f.worldY);
      hScaleSpin->setValue(f.hScale);
      vScaleSpin->setValue(f.vScale);
    }
    const double vex = hScaleSpin->value() > 1.0e-9 ? (vScaleSpin->value() / hScaleSpin->value()) : 1.0;
    exagLabel->setText(QString("%1x V").arg(vex, 0, 'f', std::abs(vex - std::round(vex)) < 0.05 ? 0 : 1));

    ensureRowNames();
    const QList<int> rows = checkedRows();
    const int editRow = activeEditRow();
    if (editRow >= 0) {
      auto* item = surfaceList->item(editRow);
      nameEdit->setEnabled(true);
      if (nameEdit->text() != item->data(Qt::UserRole + 1).toString()) {
        const QSignalBlocker b(nameEdit);
        nameEdit->setText(item->data(Qt::UserRole + 1).toString());
      }
    } else {
      nameEdit->setEnabled(false);
    }
    if (rows.size() == 1) {
      surfaceHint->setText("Check additional surfaces above to plot them together on the same profile grid.");
    } else if (rows.size() > 1) {
      QStringList preview;
      for (int r : rows) preview.push_back(surfaceList->item(r)->data(Qt::UserRole + 1).toString());
      surfaceHint->setText(QString("Creates %1 profiles on one shared grid: %2 (select a surface row to edit its name)")
                               .arg(preview.size())
                               .arg(preview.join(", ")));
    } else {
      surfaceHint->setText("Check one or more built surfaces to sample along the alignment.");
    }

    if (alignCombo->count() == 0) {
      status->setText("Create an alignment first (Home \xe2\x86\x92 Create Design \xe2\x86\x92 Alignment).");
      ok->setEnabled(false);
    } else if (surfaceList->count() == 0) {
      status->setText("Build at least one surface before creating a surface profile.");
      ok->setEnabled(false);
    } else if (rows.isEmpty()) {
      status->setText("Check at least one surface to sample.");
      ok->setEnabled(false);
    } else {
      status->setText(newView
                          ? "Ready. Adjust the origin or click Pick in Drawing to choose where the grid is placed."
                          : "Ready. Selected surface(s) will share the existing profile view grid and elevation datum.");
      ok->setEnabled(true);
    }
  };

  QObject::connect(nameEdit, &QLineEdit::textEdited, dialog, [surfaceList, activeEditRow, refreshUi](const QString& text) {
    const int row = activeEditRow();
    if (row >= 0) {
      const QSignalBlocker bl(surfaceList);
      auto* item = surfaceList->item(row);
      item->setData(Qt::UserRole + 1, text);
      item->setData(Qt::UserRole + 2, true);
    }
    refreshUi();
  });
  QObject::connect(alignCombo, qOverload<int>(&QComboBox::currentIndexChanged), dialog, [populatePlacement, refreshUi] {
    populatePlacement();
    refreshUi();
  });
  QObject::connect(surfaceList, &QListWidget::itemChanged, dialog, [surfaceList, refreshUi](QListWidgetItem* item) {
    if (item && item->checkState() == Qt::Checked) {
      const QSignalBlocker bs(surfaceList);
      surfaceList->setCurrentItem(item);
    }
    refreshUi();
  });
  QObject::connect(surfaceList, &QListWidget::currentRowChanged, dialog, [refreshUi](int) { refreshUi(); });
  QObject::connect(placementCombo, qOverload<int>(&QComboBox::currentIndexChanged), dialog, refreshUi);
  QObject::connect(hScaleSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), dialog, refreshUi);
  QObject::connect(vScaleSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), dialog, refreshUi);
  refreshUi();

  auto ownedPickToken = std::make_shared<std::weak_ptr<int>>();
  QObject::connect(pickOrigin, &QPushButton::clicked, dialog, [this, dialog, originX, originY, status, ownedPickToken] {
    if (!m_Viewport) return;
    m_Log.push_back("Create Surface Profile \xe2\x80\x94 click the bottom-left origin of the profile view. Esc to cancel.");
    Refresh();
    const QRect where = dialog->geometry();
    dialog->hide();
    QPointer<QDialog> guard(dialog);
    auto token = std::make_shared<int>(1);
    *ownedPickToken = token;
    m_Viewport->pointPick = [this, guard, where, originX, originY, status, token](std::optional<ray3d::Vec3> pt) {
      (void)token;
      if (!guard) return;
      guard->setGeometry(where);
      guard->show();
      guard->setGeometry(where);
      guard->raise();
      guard->activateWindow();
      if (pt) {
        const double wx = pt->x + m_State.drawing.worldDocumentOriginX;
        const double wy = pt->y + m_State.drawing.worldDocumentOriginY;
        originX->setValue(wx);
        originY->setValue(wy);
        status->setText(QString("Origin picked at E %1, N %2.").arg(wx, 0, 'f', 2).arg(wy, 0, 'f', 2));
      } else {
        status->setText("Origin pick cancelled.");
      }
    };
    m_Viewport->setFocus();
  });

  QObject::connect(dialog, &QObject::destroyed, this, [viewport = QPointer<EditorViewport>(m_Viewport), ownedPickToken] {
    if (viewport && !ownedPickToken->expired()) viewport->pointPick = nullptr;
  });

  QObject::connect(cancel, &QPushButton::clicked, dialog, &QDialog::close);
  QObject::connect(ok, &QPushButton::clicked, dialog, [this, dialog, alignCombo, surfaceList, nameEdit, originX, originY,
                                                       intervalSpin, hScaleSpin, vScaleSpin, status,
                                                       checkedRows, activeEditRow, ensureRowNames] {
    const QString alignName = alignCombo->currentData().toString().trimmed();
    const int editRow = activeEditRow();
    if (editRow >= 0 && surfaceList->item(editRow)->data(Qt::UserRole + 1).toString() != nameEdit->text()) {
      surfaceList->item(editRow)->setData(Qt::UserRole + 1, nameEdit->text());
      surfaceList->item(editRow)->setData(Qt::UserRole + 2, true);
    }
    ensureRowNames();
    const QList<int> rows = checkedRows();
    if (alignName.isEmpty() || rows.isEmpty()) {
      status->setText("Choose an alignment and check at least one surface.");
      return;
    }
    auto quoteField = [](const QString& field) {
      return field.contains(',') ? QString("\"%1\"").arg(field) : field;
    };
    QStringList surfaces;
    QStringList names;
    for (int r : rows) {
      auto* item = surfaceList->item(r);
      const QString surfName = item->data(Qt::UserRole).toString();
      const QString profName = item->data(Qt::UserRole + 1).toString().trimmed();
      if (profName.isEmpty()) {
        status->setText(QString("Enter a profile name for \"%1\".").arg(surfName));
        return;
      }
      if (names.contains(profName, Qt::CaseInsensitive)) {
        status->setText(QString("Duplicate profile name \"%1\" in selection. Give each profile a unique name.").arg(profName));
        return;
      }
      const std::string utf8 = S(profName);
      const bool duplicate = std::any_of(m_State.drawing.surfaceProfiles.begin(), m_State.drawing.surfaceProfiles.end(),
                                         [&](const CadSurfaceProfile& p) { return p.name == utf8; });
      if (duplicate) {
        status->setText(QString("A profile named \"%1\" already exists. Choose a different name.").arg(profName));
        return;
      }
      surfaces.push_back(surfName);
      names.push_back(profName);
    }
    for (int i = 0; i < surfaces.size(); ++i) {
      Submit(QString("CREATEPROFILEFROMSURFACE %1, %2, %3, %4, %5, %6, %7, %8")
                 .arg(quoteField(surfaces[i]), quoteField(alignName), quoteField(names[i]))
                 .arg(intervalSpin->value(), 0, 'g', 17)
                 .arg(originX->value(), 0, 'g', 17)
                 .arg(originY->value(), 0, 'g', 17)
                 .arg(hScaleSpin->value(), 0, 'g', 17)
                 .arg(vScaleSpin->value(), 0, 'g', 17));
    }
    Refresh();
    dialog->close();
  });

  dialog->resize(840, 500);
  dialog->show();
  dialog->raise();
  dialog->activateWindow();
}

// --- Toolspace menus -------------------------------------------------------------------------------

void EditorWindow::ShowToolspaceContextMenu(QTreeWidget* tree, const QPoint& position) {
  QTreeWidgetItem* item = tree->itemAt(position);
  if (!item) return;
  QMenu* menu = BuildToolspaceMenu(item);
  if (!menu) return;
  menu->exec(tree->viewport()->mapToGlobal(position));
  menu->deleteLater();
}

// The right-click menu for one Toolspace row (REQ-142). An entry with no working command yet is shown disabled with
// a "not implemented yet" tooltip (REQ-084). Returns nullptr for a row that has no menu.
QMenu* EditorWindow::BuildToolspaceMenu(QTreeWidgetItem* item) {
  const QString kind = item->data(0, Qt::UserRole + 1).toString();
  if (kind.isEmpty()) return nullptr;
  const int surface = item->data(0, Qt::UserRole + 2).isValid() ? item->data(0, Qt::UserRole + 2).toInt() : -1;
  const QString styleName = item->data(0, Qt::UserRole + 3).toString();
  QMenu* menuPtr = new QMenu(this);
  QMenu& menu = *menuPtr;
  menu.setObjectName("toolspaceMenu");
  // The project and drawing state every project entry depends on.
  const int drawingIdx = m_State.activeDrawingIdx;
  const std::uint32_t activeProject = drawingIdx > 0 && drawingIdx < static_cast<int>(m_State.drawingTabs.size())
      ? m_State.drawingTabs[static_cast<size_t>(drawingIdx)].projectUid : 0;
  const bool drawingWritable = !ActiveDrawingReadOnly();
  const bool activeWritable = activeProject != 0 && drawingWritable;
  const bool owningProjectWritable = drawingWritable && ToolspaceItemBelongsToProject(item, activeProject);
  const auto unavailable = [&](const QString& text, const char* name) {
    QAction* entry = menu.addAction(text);
    entry->setObjectName(name);
    entry->setEnabled(false);
    entry->setToolTip("Not implemented yet");
  };
  const auto add = [&](const QString& text, const char* name, bool enabled, std::function<void()> action) {
    QAction* entry = menu.addAction(text);
    entry->setObjectName(name);
    entry->setEnabled(enabled);
    if (!enabled) entry->setToolTip("Not available right now");
    connect(entry, &QAction::triggered, this, [action = std::move(action)] { action(); });  // NOLINT(bugprone-exception-escape): a slot, like every other lambda in this file
  };
  const bool valid = surface >= 0 && surface < static_cast<int>(m_State.drawing.cadSurfaces.size());
  if (kind == "surfacesFolder") {
    add("Create Surface...", "toolspaceCreateSurface", true, [this] { m_State.showCreateSurfaceWindow = true; Refresh(); });
    add("Surfaces Manager...", "toolspaceSurfaceManager", true, [this] { m_State.showSurfaceManagerWindow = true; Refresh(); });
    menu.addSeparator();
    add("Rebuild Out of Date Items", "toolspaceRebuildAll", !m_State.drawing.cadSurfaces.empty(), [this] { Submit("SURFACEREBUILD"); });
  } else if (kind == "surface" && valid) {
    const std::string name = m_State.drawing.cadSurfaces[static_cast<size_t>(surface)].name;
    add("Surface Properties...", "toolspaceSurfaceProperties", true, [this, surface] {
      m_State.surfacePropertiesIndex = surface;
      m_State.showSurfacePropertiesWindow = true;
      Refresh();
    });
    add("Edit Surface Style...", "toolspaceEditSurfaceStyle", true, [this, surface] {
      const CadSurface& s = m_State.drawing.cadSurfaces[static_cast<size_t>(surface)];
      m_State.surfaceStyleEditorFocusName = s.styleName.empty() ? std::string(SurfaceStyles::kStandardName) : s.styleName;
      m_State.surfaceStyleUseSurfacesTitle = false;
      m_State.showSurfaceStyleWindow = true;
      Refresh();
    });
    menu.addSeparator();
    add("Rebuild", "toolspaceRebuildSurface", true, [this, name] { Submit(Q("SURFACEREBUILD " + name)); }); // NOLINT(bugprone-exception-escape): a slot; allocation failure propagates like any other in this file
    add("Delete", "toolspaceDeleteSurface", true, [this, surface] {
      surfedit::DeleteSurface(m_State, surface, m_Log);
      Refresh();
    });
    menu.addSeparator();
    add("Select", "toolspaceSelectSurface", true, [this, surface] {
      m_State.selection.clear();
      m_State.selectedSurveyPointIndices.clear();
      m_State.selection.push_back({SelectedEntity::Type::Surface, surface});
      Refresh();
    });
  } else if (kind == "stylesFolder") {
    add("Properties", "toolspaceSurfaceStyles", true, [this] { m_State.showSurfaceStyleWindow = true; Refresh(); });
  } else if (kind == "style") {
    add("Properties", "toolspaceSurfaceStyle", true, [this, styleName] {
      m_State.surfaceStyleEditorFocusName = S(styleName);
      m_State.surfaceStyleUseSurfacesTitle = false;
      m_State.showSurfaceStyleWindow = true;
      Refresh();
    });
  } else if (kind == "drawingRoot") {
    add("Drawing Settings...", "toolspaceDrawingSettings", true, [this] { Submit("DRAWINGSETTINGS"); });
    add("Units...", "toolspaceUnits", true, [this] { ShowUnits(); });
    add("Zoom Extents", "toolspaceZoomExtents", true, [this] { Submit("ZOOMEXTENTS"); });
  } else if (kind == "points") {
    add("Create Points...", "toolspaceCreatePoints", true, [this] { ShowCreatePoints(); });
    add("Import Points...", "toolspaceImportPoints", true, [this] { m_State.showImportPointsWindow = true; Refresh(); });
    add("Export Points...", "toolspaceExportPoints", true, [this] { m_State.showExportPointsWindow = true; Refresh(); });
    menu.addSeparator();
    add("Survey Point Grid...", "toolspacePointGrid", true, [this] { m_State.showSurveyPointGridWindow = true; Refresh(); });
    add("Zoom Extents", "toolspacePointsZoom", true, [this] { Submit("ZOOMEXTENTS"); });
    unavailable("Select", "toolspacePointsSelect");
    unavailable("Pan To", "toolspacePointsPan");
  } else if (kind == "pointGroupsFolder") {
    add("Point Group Manager...", "toolspacePointGroupManager", true, [this] { m_State.showPointGroupManagerWindow = true; Refresh(); });
  } else if (kind == "pointGroup") {
    add("Properties...", "toolspacePointGroupProperties", true, [this] { m_State.showPointGroupManagerWindow = true; Refresh(); });
  } else if (kind == "blocksFolder") {
    add("Block Library...", "toolspaceBlockLibrary", true, [this] { Submit("BLOCKLIB"); });
    add("Insert Block...", "toolspaceInsertBlock", true, [this] { Submit("INSERT"); });
  } else if (kind == "block") {
    add("Insert", "toolspaceInsertNamedBlock", true, [this, styleName] { Submit(QStringLiteral("INSERT ") + styleName); });
    add("Edit in Place...", "toolspaceEditBlock", true, [this, styleName] { Submit(QStringLiteral("BEDIT ") + styleName); });
  } else if (kind == "featureLinesFolder") {
    add("Feature Line List", "toolspaceFeatureLineList", true, [this] { Submit("FEATURELINELIST"); });
    add("Create Feature Line...", "toolspaceCreateFeatureLine", true, [this] { Submit("FEATURELINE"); });
  } else if (kind == "featureLine") {
    const int index = item->data(0, Qt::UserRole + 2).toInt();
    add("Edit Elevations...", "toolspaceFeatureLineElevations", true, [this, index] {
      m_State.featureLineElevIndex = index;
      m_State.showFeatureLineElevWindow = true;
      Refresh();
    });
    add("Feature Line List", "toolspaceFeatureLineListOne", true, [this] { Submit("FEATURELINELIST"); });
    unavailable("Zoom To", "toolspaceFeatureLineZoom");
  } else if (kind == "projectsFolder") {
    add("Refresh Project Files", "toolspaceRefreshFiles", activeWritable, [this] { Submit("REFRESH"); });
    add("Add PDF...", "toolspaceAddPdfEntry", activeWritable, [this] { Submit("ADDPDFTOPROJECT"); });
    menu.addSeparator();
    add("Project Health...", "toolspaceHealthEntry", activeProject != 0, [this] { Submit("PROJECTHEALTH"); });
  } else if (kind == "project") {
    // The project commands act on the project of the active drawing, so they are enabled only for that project.
    const bool isActive = item->data(0, Qt::UserRole + 4).toUInt() == activeProject && activeProject != 0;
    add("Project Settings...", "toolspaceProjectSettings", isActive, [this] { Submit("PROJECTSETTINGS"); });
    add("Project Health...", "toolspaceProjectHealthEntry", isActive, [this] { Submit("PROJECTHEALTH"); });
    add("Share Project...", "toolspacePackProject", isActive, [this] { Submit("PACKPROJECT"); });
    add("Turnover...", "toolspaceTurnover", isActive, [this] { Submit("TURNOVER"); });
    menu.addSeparator();
    add("Refresh Project Files", "toolspaceRefreshProject", isActive && !ActiveDrawingReadOnly(), [this] { Submit("REFRESH"); });
  } else if (kind == "projectFolder") {
    add("Add PDF...", "toolspaceAddPdfToFolder", owningProjectWritable, [this] { Submit("ADDPDFTOPROJECT"); });
    add("Refresh Project Files", "toolspaceRefreshFolder", owningProjectWritable, [this] { Submit("REFRESH"); });
  } else if (kind == "linkedFolder") {
    add("Copy Links Into Project", "toolspaceCopyLinks", owningProjectWritable, [this] { Submit("PROJECTHEALTH"); });
  } else if (kind == "trackedItem") {
    const QString path = item->data(0, Qt::UserRole + 5).toString();
    const bool linked = item->data(0, Qt::UserRole + 6).toBool();
    const QString suffix = QFileInfo(path).suffix();
    const bool isPdf = suffix.compare(QStringLiteral("pdf"), Qt::CaseInsensitive) == 0;
    const bool isDrawing = suffix.compare(QStringLiteral("dwg"), Qt::CaseInsensitive) == 0;
    if (isDrawing)
      add("Open", "toolspaceOpenTrackedDrawing", QFileInfo::exists(path), [this, path] { OpenDrawing(path); });
    else
      add("Open", "toolspaceOpenTrackedItem", isPdf && QFileInfo::exists(path), [this, path] { ShowPdfFile(path); });
    if (linked) add("Copy Into Project", "toolspaceCopyLinkIntoProject", owningProjectWritable, [this] { Submit("PROJECTHEALTH"); });
  } else if (kind == "drawingsFolder") {
    add("Refresh Project Files", "toolspaceRefreshDrawings", activeWritable, [this] { Submit("REFRESH"); });
  } else if (kind == "projectDrawing") {
    const int index = item->data(0, Qt::UserRole).toInt();
    add("Switch to Drawing", "toolspaceSwitchDrawing", true, [this, index] { SwitchDrawing(index); });
    add("Drawing Settings...", "toolspaceDrawingSettingsOf", true, [this, index] {
      if (SwitchDrawing(index)) Submit("DRAWINGSETTINGS");
    });
  } else if (kind == "pointLabelStylesFolder") {
    add("New...", "toolspacePointLabelStyleNew", drawingWritable, [this] { CreatePointLabelStyle(); });
  } else if (kind == "pointLabelStyle") {
    const QString styleName = item->data(0, Qt::UserRole + 3).toString();
    add("Edit...", "toolspacePointLabelStyleEdit", !styleName.isEmpty(),
        [this, styleName] { EditPointLabelStyle(styleName); });
    add("Copy...", "toolspacePointLabelStyleCopy", drawingWritable && !styleName.isEmpty(),
        [this, styleName] { CopyPointLabelStyle(styleName); });
    add("New...", "toolspacePointLabelStyleNew", drawingWritable, [this] { CreatePointLabelStyle(); });
    menu.addSeparator();
    add("Delete...", "toolspacePointLabelStyleDelete",
        drawingWritable && !styleName.isEmpty() && m_State.drawing.surveyPointLabelStyles.size() > 1,
        [this, styleName] { DeletePointLabelStyle(styleName); });
  } else if (kind == "pointStylesFolder") {
    add("New...", "toolspacePointStyleNew", drawingWritable, [this] { CreatePointStyle(); });
  } else if (kind == "pointStyle") {
    const QString styleName = item->data(0, Qt::UserRole + 3).toString();
    add("Edit...", "toolspacePointStyleEdit", !styleName.isEmpty(), [this, styleName] { EditPointStyle(styleName); });
    add("Copy...", "toolspacePointStyleCopy", drawingWritable && !styleName.isEmpty(),
        [this, styleName] { CopyPointStyle(styleName); });
    add("New...", "toolspacePointStyleNew", drawingWritable, [this] { CreatePointStyle(); });
    menu.addSeparator();
    add("Delete...", "toolspacePointStyleDelete",
        drawingWritable && !styleName.isEmpty() && m_State.drawing.surveyPointStyles.size() > 1 &&
            !SurveyPointStyleIsStandard(styleName.toUtf8().toStdString()),
        [this, styleName] { DeletePointStyle(styleName); });
  } else if (kind == "settingsFolder" || kind == "pointSettingsFolder" || kind == "tableStylesFolder" ||
             kind == "tableStyle") {
    // Civil-style Settings folders without their own manager yet: the drawing's settings are the one place to edit them.
    add("Drawing Settings...", "toolspaceFolderSettings", true, [this] { Submit("DRAWINGSETTINGS"); });
  } else if (kind == "generalFolder") {
    add("Drawing Settings...", "toolspaceGeneralSettings", true, [this] { Submit("DRAWINGSETTINGS"); });
  } else if (kind == "textStylesFolder" || kind == "textStyle") {
    add("Text Style Manager...", "toolspaceTextStyles", true, [this] { m_State.showTextStyleManagerWindow = true; Refresh(); });
  } else if (kind == "layersFolder" || kind == "layer") {
    add("Layer Manager...", "toolspaceLayers", true, [this] { m_State.showLayerManagerWindow = true; Refresh(); });
  } else if (kind == "dimensionFolder" || kind == "dimensionStyle") {
    add("Dimension Styles...", "toolspaceDimensionStyles", true, [this] { Submit("DIMSTY"); });
  } else if (kind == "multileaderStylesFolder" || kind == "multileaderStyle") {
    add("Multileader Styles...", "toolspaceMultileaderStyles", true,
        [this] { OpenRibbonStyleManager(QStringLiteral("ribbonMleaderStyleGallery")); });
  } else if (kind == "surfaceSettingsFolder") {
    add("Surface Styles...", "toolspaceSurfaceStylesSettings", true, [this] { m_State.showSurfaceStyleWindow = true; Refresh(); });
  } else {
    menuPtr->deleteLater();
    return nullptr;
  }
  return menuPtr;
}

void EditorWindow::ShowFeatureLineElevations() {
  if (auto* prior = findChild<QDialog*>("featureLineElevations")) {
    delete prior;
  }
  auto* dialog = new QDialog(this);
  dialog->setObjectName("featureLineElevations");
  dialog->setWindowTitle("Feature Line Elevations");
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setProperty("documentGeneration", QVariant::fromValue<qulonglong>(m_DocumentGeneration));
  auto* layout = new QVBoxLayout(dialog);
  layout->setContentsMargins(18, 16, 18, 14);
  layout->setSpacing(12);
  auto* header = new QHBoxLayout;
  auto* featureLabel = new QLabel("&Feature line", dialog);
  auto* feature = new QComboBox(dialog); feature->setObjectName("featureLineElevationsFeature");
  featureLabel->setBuddy(feature);
  header->addWidget(featureLabel);
  feature->setMinimumContentsLength(22);
  feature->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  header->addWidget(feature);
  header->addStretch();
  auto* summary = new QLabel(dialog);
  header->addWidget(summary);
  layout->addLayout(header);
  EnsureEntityIds(m_State);
  auto refreshFeatureLines = [this, feature](std::uint64_t preferredId) {
    EnsureEntityIds(m_State);
    const QSignalBlocker blocker(feature);
    feature->clear();
    for (size_t i = 0; i + 1 < m_State.drawing.featureLineOffsets.size(); ++i) {
      const QString label = i < m_State.drawing.featureLineInfo.size() && !m_State.drawing.featureLineInfo[i].name.empty()
          ? QString::fromUtf8(m_State.drawing.featureLineInfo[i].name.c_str()) : QString("Feature line %1").arg(i + 1);
      feature->addItem(label, QVariant::fromValue<qulonglong>(m_State.drawing.featureLineAttrs[i].id));
    }
    feature->setCurrentIndex(feature->findData(QVariant::fromValue<qulonglong>(preferredId)));
  };
  const std::uint64_t preferredFeatureId = m_State.featureLineElevIndex >= 0 &&
      static_cast<size_t>(m_State.featureLineElevIndex) < m_State.drawing.featureLineAttrs.size()
      ? m_State.drawing.featureLineAttrs[static_cast<size_t>(m_State.featureLineElevIndex)].id : 0;
  refreshFeatureLines(preferredFeatureId);
  if (feature->currentIndex() < 0 && feature->count() > 0) feature->setCurrentIndex(0);
  auto* table = new QTableWidget(dialog); table->setObjectName("featureLineElevationsTable");
  table->setColumnCount(6);
  table->setHorizontalHeaderLabels({"Station", "Elevation", "Run ahead", "Back grade %", "Ahead grade %", "Point type"});
  table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
  table->horizontalHeader()->setSectionResizeMode(5, QHeaderView::ResizeToContents);
  table->verticalHeader()->setDefaultSectionSize(28);
  table->setAlternatingRowColors(true);
  table->setShowGrid(false);
  table->setStyleSheet(
      "QTableWidget::item { padding: 0 10px; border-right: 1px solid palette(mid); }"
      "QTableWidget::item:selected { background: #35566b; color: #ffffff; }");
  const QFont fixedFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
  for (int column = 0; column < 5; ++column)
    table->horizontalHeaderItem(column)->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
  table->horizontalHeaderItem(2)->setToolTip("Plan distance to the next point");
  table->setSelectionMode(QAbstractItemView::SingleSelection);
  table->setSelectionBehavior(QAbstractItemView::SelectItems);
  table->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed |
                         QAbstractItemView::AnyKeyPressed);
  layout->addWidget(table, 1);
  auto* actions = new QHBoxLayout;
  auto* raise = new QPushButton("Raise / lower…", dialog); raise->setObjectName("featureLineElevRaise");
  auto* insert = new QPushButton("Insert elevation point…", dialog); insert->setObjectName("featureLineElevInsert");
  auto* remove = new QPushButton("Delete elevation point", dialog); remove->setObjectName("featureLineElevDelete");
  actions->addWidget(raise);
  actions->addWidget(insert);
  actions->addWidget(remove);
  actions->addStretch();
  auto* close = new QPushButton("Close", dialog);
  connect(close, &QPushButton::clicked, dialog, &QDialog::close);
  actions->addWidget(close);
  layout->addLayout(actions);
  auto* status = new QLabel(dialog); status->setObjectName("featureLineElevStatus"); status->setWordWrap(true); layout->addWidget(status);
  const auto updateActions = [table, raise, insert, remove] {
    const auto* point = table->item(table->currentRow(), 5);
    raise->setEnabled(table->rowCount() > 0);
    insert->setEnabled(table->rowCount() > 0);
    remove->setEnabled(point && point->data(Qt::UserRole + 1).toBool());
  };
  connect(table, &QTableWidget::currentCellChanged, dialog, updateActions);

  auto fill = [this, feature, table, status, summary, updateActions, fixedFont]() {
    table->setProperty("documentGeneration", QVariant::fromValue<qulonglong>(m_DocumentGeneration));
    table->setProperty("cadGpuRevision", m_State.cadGpuRevision);
    const int fi = FindEntityIndexById(m_State.drawing.featureLineAttrs, feature->currentData().toULongLong());
    const int previousRow = table->currentRow(), previousColumn = table->currentColumn();
    const QSignalBlocker blockTable(table);
    std::vector<FeatureLineElevRow> rows;
    if (!BuildFeatureLineElevTable(m_State, fi, &rows)) {
      table->setRowCount(0);
      summary->clear();
      status->setText(fi < 0 ? "Select a feature line." : "This feature line needs at least two points.");
      updateActions();
      return;
    }
    table->setRowCount(static_cast<int>(rows.size()));
    for (size_t r = 0; r < rows.size(); ++r) {
      const auto& row = rows[r];
      const QStringList values{QString::fromStdString(FormatLinear(row.station, 3)), QString::fromStdString(FormatLinear(row.elevation, 3)),
          QString::fromStdString(FormatLinear(row.lengthAhead, 3)), std::isnan(row.gradeBackPct) ? QString("—") : QString::fromStdString(FormatLinear(row.gradeBackPct, 3)),
          std::isnan(row.gradeAheadPct) ? QString("—") : QString::fromStdString(FormatLinear(row.gradeAheadPct, 3)),
          row.isElevationPoint ? QString("Elevation point") : QString("PI")};
      for (int c = 0; c < table->columnCount(); ++c) {
        auto* item = new QTableWidgetItem(values[c]);
        item->setData(Qt::UserRole, row.vertexIndex + 1);
        item->setData(Qt::UserRole + 1, row.isElevationPoint);
        item->setTextAlignment((c == 5 ? Qt::AlignHCenter : Qt::AlignRight) | Qt::AlignVCenter);
        if (c != 5) {
          QFont numberFont = fixedFont;
          numberFont.setPointSizeF(table->font().pointSizeF());
          item->setFont(numberFont);
        }
        if (c == 0 || c == 2 || c == 5 || (c == 3 && std::isnan(row.gradeBackPct)) ||
            (c == 4 && std::isnan(row.gradeAheadPct))) {
          item->setFlags(item->flags() & ~Qt::ItemIsEditable);
        } else {
          QFont editable = item->font();
          editable.setBold(true);
          item->setFont(editable);
        }
        table->setItem(static_cast<int>(r), c, item);
      }
    }
    table->setCurrentCell(std::clamp(previousRow, 0, table->rowCount() - 1),
                          previousColumn < 0 ? 1 : previousColumn);
    summary->setText(QString("%1 points  ·  Plan length %2").arg(rows.size()).arg(QString::fromStdString(FormatLinear(
        rows.back().station + rows.back().lengthAhead, 3))));
    status->setText("Double-click a bold value or press F2 to edit.");
    updateActions();
  };
  auto ensureCurrent = [this, dialog, feature, table, status, fill, refreshFeatureLines]() {
    const bool sameDocument = dialog->property("documentGeneration").toULongLong() == m_DocumentGeneration;
    if (sameDocument && table->property("cadGpuRevision").toUInt() == m_State.cadGpuRevision) return true;
    const std::uint64_t preferredId = sameDocument ? feature->currentData().toULongLong() : 0;
    refreshFeatureLines(preferredId);
    dialog->setProperty("documentGeneration", QVariant::fromValue<qulonglong>(m_DocumentGeneration));
    fill();
    status->setText("Drawing changed. Elevation rows were refreshed; review the selected line before editing.");
    return false;
  };
  QObject::connect(feature, qOverload<int>(&QComboBox::currentIndexChanged), dialog, [this, feature, fill](int i) {
    if (i >= 0) {
      m_State.featureLineElevIndex = FindEntityIndexById(m_State.drawing.featureLineAttrs, feature->currentData().toULongLong());
      fill();
    }
  });
  QObject::connect(table, &QTableWidget::itemChanged, dialog, [this, feature, status, fill, ensureCurrent](QTableWidgetItem* item) {
    if (!item || !(item->flags() & Qt::ItemIsEditable)) return;
    if (!ensureCurrent()) return;
    bool ok = false; const double value = item->text().toDouble(&ok);
    const int featureIndex = FindEntityIndexById(m_State.drawing.featureLineAttrs,
        feature->currentData().toULongLong());
    if (featureIndex < 0) { status->setText("Select a feature line before editing."); return; }
    const int fl = featureIndex + 1;
    const int point = item->data(Qt::UserRole).toInt();
    bool applied = false;
    if (ok && std::isfinite(value) && value >= std::numeric_limits<float>::lowest() &&
        value <= std::numeric_limits<float>::max()) {
      if (item->column() == 1) applied = SetFeatureLinePointElevation(m_State, fl, point, value, m_Log);
      else if (item->column() == 3) applied = SetFeatureLineGradeBack(m_State, fl, point, value, m_Log);
      else if (item->column() == 4) applied = SetFeatureLineGradeAhead(m_State, fl, point, value, m_Log);
    }
    const bool parsed = ok && std::isfinite(value);
    const bool inRange = parsed && value >= std::numeric_limits<float>::lowest() &&
                         value <= std::numeric_limits<float>::max();
    const QString message = applied ? "Elevation edit applied." :
        !parsed ? "Enter a finite number." :
        !inRange ? "Elevation is outside the supported range." :
        (m_Log.empty() ? "Invalid elevation or grade." : QString::fromUtf8(m_Log.back().c_str()));
    if (applied) Refresh();
    fill();
    status->setText(message);
  });
  QObject::connect(raise, &QPushButton::clicked, dialog, [this, feature, status, fill, ensureCurrent] {
    if (!ensureCurrent()) return;
    bool ok = false; const double delta = QInputDialog::getDouble(this, "Raise / lower elevations", "Elevation change", 0.0, -1.0e9, 1.0e9, 3, &ok);
    if (!ok || !ensureCurrent()) return;
    const int featureIndex = FindEntityIndexById(m_State.drawing.featureLineAttrs, feature->currentData().toULongLong());
    const bool changed = featureIndex >= 0 && RaiseFeatureLineElevations(m_State, featureIndex + 1, delta, m_Log);
    if (changed) Refresh();
    fill();
    status->setText(changed ? "Feature line elevations adjusted." : featureIndex < 0
        ? "Select a feature line before raising or lowering elevations."
        : (m_Log.empty() ? "No change." : QString::fromUtf8(m_Log.back().c_str())));
  });
  QObject::connect(insert, &QPushButton::clicked, dialog, [this, dialog, feature, table, status, fill, ensureCurrent] {
    if (!ensureCurrent()) return;
    const int featureIndex = FindEntityIndexById(m_State.drawing.featureLineAttrs, feature->currentData().toULongLong());
    std::vector<FeatureLineElevRow> rows;
    if (!BuildFeatureLineElevTable(m_State, featureIndex, &rows)) return;
    size_t from = static_cast<size_t>(std::max(0, table->currentRow()));
    if (from == rows.size() - 1 && rows[from].lengthAhead == 0.0) --from;
    const auto& start = rows[from];
    const auto& end = rows[(from + 1) % rows.size()];
    QDialog input(dialog);
    input.setWindowTitle("Insert Elevation Point");
    QFormLayout form(&input);
    FullPrecisionSpinBox station(&input), elevation(&input);
    station.setRange(0.0, rows.back().station + rows.back().lengthAhead);
    station.setValue(start.station + start.lengthAhead * 0.5);
    elevation.setRange(-1.0e9, 1.0e9);
    elevation.setValue((static_cast<double>(start.elevation) + end.elevation) * 0.5);
    form.addRow("&Station", &station);
    form.addRow("&Elevation", &elevation);
    QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &input);
    buttons.button(QDialogButtonBox::Ok)->setText("Insert");
    connect(&buttons, &QDialogButtonBox::accepted, &input, &QDialog::accept);
    connect(&buttons, &QDialogButtonBox::rejected, &input, &QDialog::reject);
    form.addRow(&buttons);
    if (input.exec() != QDialog::Accepted || !ensureCurrent()) return;
    const bool changed = InsertFeatureLineElevationPoint(m_State, featureIndex + 1, station.value(),
                                                        elevation.value(), m_Log);
    if (changed) Refresh();
    fill();
    status->setText(changed ? "Elevation point inserted." :
        (m_Log.empty() ? "Could not insert elevation point." : QString::fromUtf8(m_Log.back().c_str())));
  });
  QObject::connect(remove, &QPushButton::clicked, dialog, [this, feature, table, status, fill, ensureCurrent] {
    if (!ensureCurrent()) return;
    const int row = table->currentRow();
    if (row < 0 || !table->item(row, 1)) { status->setText("Select an elevation point to delete."); return; }
    const int point = table->item(row, 1)->data(Qt::UserRole).toInt();
    const int featureIndex = FindEntityIndexById(m_State.drawing.featureLineAttrs, feature->currentData().toULongLong());
    const bool changed = featureIndex >= 0 && DeleteFeatureLineElevationPoint(m_State, featureIndex + 1, point, m_Log);
    if (changed) Refresh();
    fill();
    status->setText(changed ? "Elevation point deleted." : featureIndex < 0
        ? "Select a feature line before deleting an elevation point."
        : (m_Log.empty() ? "Only elevation points can be deleted here." : QString::fromUtf8(m_Log.back().c_str())));
  });
  fill();
  dialog->setMinimumSize(690, 340);
  const int visibleRows = std::clamp(table->rowCount(), 5, 12);
  dialog->resize(740, 142 + visibleRows * table->verticalHeader()->defaultSectionSize());
  dialog->show();
}

toolspace::SelectionSummary EditorWindow::DescribeToolspaceSelection(QTreeWidget* tree, QTreeWidgetItem* item) {
  toolspace::SelectionSummary out;
  const int drawingIdx = m_State.activeDrawingIdx;
  const std::uint32_t activeProject = drawingIdx > 0 && drawingIdx < static_cast<int>(m_State.drawingTabs.size())
      ? m_State.drawingTabs[static_cast<size_t>(drawingIdx)].projectUid : 0;
  const bool drawingWritable = !ActiveDrawingReadOnly();

  if (!item) {
    if (tree == m_ToolspaceProject && m_State.openProjects.empty()) {
      out.title = "No project open";
      out.subtitle = "Project";
      out.actions.push_back({"Open Project…", "Open an existing GoSurvey project", true, true,
                             [this] { Submit("OPENPROJECT"); }});
      out.actions.push_back({"New Project…", "Create a new GoSurvey project", false, true,
                             [this] { Submit("NEWPROJECT"); }});
    }
    return out;
  }

  const QString kind = item->data(0, Qt::UserRole + 1).toString();
  if (kind.isEmpty()) {
    if (tree == m_ToolspaceProject && m_State.openProjects.empty()) {
      out.title = "No project open";
      out.subtitle = "Project";
      out.actions.push_back({"Open Project…", "Open an existing GoSurvey project", true, true,
                             [this] { Submit("OPENPROJECT"); }});
      out.actions.push_back({"New Project…", "Create a new GoSurvey project", false, true,
                             [this] { Submit("NEWPROJECT"); }});
    }
    return out;
  }

  out.title = item->text(0);
  const int surface = item->data(0, Qt::UserRole + 2).isValid() ? item->data(0, Qt::UserRole + 2).toInt() : -1;
  const QString styleName = item->data(0, Qt::UserRole + 3).toString();
  const bool validSurface = surface >= 0 && surface < static_cast<int>(m_State.drawing.cadSurfaces.size());

  if (kind == "drawingRoot") {
    out.subtitle = "Active Drawing";
    out.actions.push_back({"Settings", "Open Drawing Settings (DRAWINGSETTINGS)", true, true,
                           [this] { Submit("DRAWINGSETTINGS"); }});
    out.actions.push_back({"Units", "Configure drawing units", false, true, [this] { ShowUnits(); }});
    out.actions.push_back({"Extents", "Zoom Extents (ZOOMEXTENTS)", false, true,
                           [this] { Submit("ZOOMEXTENTS"); }});
  } else if (kind == "points") {
    out.subtitle = QString("%1 pts").arg(m_State.drawing.surveyPoints.size());
    out.actions.push_back({"Create", "Create survey points", true, true, [this] { ShowCreatePoints(); }});
    out.actions.push_back({"Import", "Import points from file", false, true,
                           [this] { m_State.showImportPointsWindow = true; Refresh(); }});
    out.actions.push_back({"Grid", "Open Survey Point Grid", false, true,
                           [this] { m_State.showSurveyPointGridWindow = true; Refresh(); }});
  } else if (kind == "pointGroupsFolder" || kind == "pointGroup") {
    out.subtitle = kind == "pointGroup" ? "Point Group" : "Collection";
    out.actions.push_back({"Manage Groups…", "Open Point Group Manager", true, true,
                           [this] { m_State.showPointGroupManagerWindow = true; Refresh(); }});
  } else if (kind == "surfacesFolder") {
    out.subtitle = "Collection";
    out.actions.push_back({"New Surface…", "Create a new surface", true, true,
                           [this] { m_State.showCreateSurfaceWindow = true; Refresh(); }});
    out.actions.push_back({"Manager…", "Open Surfaces Manager", false, true,
                           [this] { m_State.showSurfaceManagerWindow = true; Refresh(); }});
  } else if ((kind == "surface" || kind == "surfaceDefinitionNode") && validSurface) {
    const CadSurface& s = m_State.drawing.cadSurfaces[static_cast<size_t>(surface)];
    const std::string name = s.name;
    out.title = QString::fromUtf8(name.c_str());
    out.subtitle = "TIN Surface";
    out.actions.push_back({"Properties", "Edit Surface Properties", true, true, [this, surface] {
      m_State.surfacePropertiesIndex = surface;
      m_State.showSurfacePropertiesWindow = true;
      Refresh();
    }});
    out.actions.push_back({"Style", "Edit Surface Style", false, true, [this, surface] {
      const CadSurface& surf = m_State.drawing.cadSurfaces[static_cast<size_t>(surface)];
      m_State.surfaceStyleEditorFocusName = surf.styleName.empty() ? std::string(SurfaceStyles::kStandardName) : surf.styleName;
      m_State.surfaceStyleUseSurfacesTitle = false;
      m_State.showSurfaceStyleWindow = true;
      Refresh();
    }});
    out.actions.push_back({"Rebuild", "Rebuild this surface", false, true,
                           [this, name] { Submit(Q("SURFACEREBUILD " + name)); }});
  } else if (kind == "blocksFolder") {
    out.subtitle = "Collection";
    out.actions.push_back({"Library…", "Open Block Library (BLOCKLIB)", true, true,
                           [this] { Submit("BLOCKLIB"); }});
    out.actions.push_back({"Insert…", "Insert a block (INSERT)", false, true, [this] { Submit("INSERT"); }});
  } else if (kind == "block") {
    out.subtitle = "Block";
    out.actions.push_back({"Insert", "Insert this block", true, true,
                           [this, styleName] { Submit(QStringLiteral("INSERT ") + styleName); }});
    out.actions.push_back({"Edit…", "Open in Block Editor (BEDIT)", false, true,
                           [this, styleName] { Submit(QStringLiteral("BEDIT ") + styleName); }});
  } else if (kind == "featureLinesFolder") {
    out.subtitle = "Collection";
    out.actions.push_back({"Create…", "Create a feature line", true, true, [this] { Submit("FEATURELINE"); }});
    out.actions.push_back({"List", "Open Feature Line List", false, true,
                           [this] { Submit("FEATURELINELIST"); }});
  } else if (kind == "featureLine") {
    out.subtitle = "Feature Line";
    const int index = item->data(0, Qt::UserRole + 2).toInt();
    out.actions.push_back({"Elevations…", "Open Elevation Editor", true, true,
                           [this, index] {
      m_State.featureLineElevIndex = index;
      m_State.showFeatureLineElevWindow = true;
      Refresh();
    }});
    out.actions.push_back({"List", "Open Feature Line List", false, true,
                           [this] { Submit("FEATURELINELIST"); }});
  } else if (kind == "project") {
    const bool isActive = item->data(0, Qt::UserRole + 4).toUInt() == activeProject && activeProject != 0;
    out.subtitle = "Project";
    out.actions.push_back({"Settings", "Open Project Settings", true, isActive,
                           [this] { Submit("PROJECTSETTINGS"); }});
    out.actions.push_back({"Share", "Share this project with a coworker", false, isActive,
                           [this] { Submit("PACKPROJECT"); }});
    out.actions.push_back({"Turnover", "Create Turnover package", false, isActive,
                           [this] { Submit("TURNOVER"); }});
  } else if (kind == "projectDrawing") {
    const int index = item->data(0, Qt::UserRole).toInt();
    out.subtitle = index == drawingIdx ? "Active Tab" : "Project Drawing";
    out.actions.push_back({"Switch", "Switch to this drawing tab", true, index != drawingIdx,
                           [this, index] { SwitchDrawing(index); }});
    out.actions.push_back({"Settings…", "Open Drawing Settings", false, true, [this, index] {
      if (SwitchDrawing(index)) Submit("DRAWINGSETTINGS");
    }});
  } else if (kind == "trackedItem") {
    const QString path = item->data(0, Qt::UserRole + 5).toString();
    const bool linked = item->data(0, Qt::UserRole + 6).toBool();
    const QString suffix = QFileInfo(path).suffix();
    const bool isPdf = suffix.compare(QStringLiteral("pdf"), Qt::CaseInsensitive) == 0;
    const bool isDwg = suffix.compare(QStringLiteral("dwg"), Qt::CaseInsensitive) == 0;
    out.subtitle = isDwg ? "Drawing" : (isPdf ? "PDF Document" : "Tracked File");
    if (isDwg) {
      out.actions.push_back({"Open Drawing", "Open this project drawing", true, QFileInfo::exists(path),
                             [this, path] { OpenDrawing(path); }});
    } else if (isPdf) {
      out.actions.push_back({"Open PDF", "Open in GoSurvey PDF Viewer", true, QFileInfo::exists(path),
                             [this, path] { ShowPdfFile(path); }});
    }
    if (linked) {
      const bool owningProjectWritable = drawingWritable && ToolspaceItemBelongsToProject(item, activeProject);
      out.actions.push_back({"Copy In…", "Copy linked file into project", false, owningProjectWritable,
                             [this] { Submit("PROJECTHEALTH"); }});
    }
  } else if (kind == "textStylesFolder" || kind == "textStyle") {
    out.subtitle = kind == "textStyle" ? "Text Style" : "Style Table";
    out.actions.push_back({"Text Styles…", "Open Text Style Manager", true, true,
                           [this] { m_State.showTextStyleManagerWindow = true; Refresh(); }});
  } else if (kind == "layersFolder" || kind == "layer") {
    out.subtitle = kind == "layer" ? "Layer" : "Style Table";
    out.actions.push_back({"Layer Manager…", "Open Layer Properties Manager", true, true,
                           [this] { m_State.showLayerManagerWindow = true; Refresh(); }});
  } else if (kind == "dimensionFolder" || kind == "dimensionStyle") {
    out.subtitle = kind == "dimensionStyle" ? "Dimension Style" : "Style Table";
    out.actions.push_back({"Edit Dimension Styles…", "Open Dimension Style Manager (DIMSTY)", true, true,
                           [this] { Submit("DIMSTY"); }});
  } else if (kind == "multileaderStylesFolder" || kind == "multileaderStyle") {
    out.subtitle = kind == "multileaderStyle" ? "Multileader Style" : "Style Table";
    out.actions.push_back({"Multileader Styles…", "Open Multileader Style Manager", true, true,
                           [this] { OpenRibbonStyleManager(QStringLiteral("ribbonMleaderStyleGallery")); }});
  } else if (kind == "pointLabelStyle") {
    out.subtitle = "Point Label Style";
    out.actions.push_back({"Edit…", "Open Label Style Composer", true, !styleName.isEmpty(),
                           [this, styleName] { EditPointLabelStyle(styleName); }});
    out.actions.push_back({"Copy…", "Duplicate this label style", false, drawingWritable && !styleName.isEmpty(),
                           [this, styleName] { CopyPointLabelStyle(styleName); }});
  } else if (kind == "pointStyle") {
    out.subtitle = "Point Style";
    out.actions.push_back({"Edit…", "Open Point Style", true, !styleName.isEmpty(),
                           [this, styleName] { EditPointStyle(styleName); }});
    out.actions.push_back({"Copy…", "Duplicate this point style", false, drawingWritable && !styleName.isEmpty(),
                           [this, styleName] { CopyPointStyle(styleName); }});
  } else if (kind == "pointStylesFolder") {
    out.subtitle = "Style Table";
    out.actions.push_back({"New Point Style…", "Create a new point style", true, drawingWritable,
                           [this] { CreatePointStyle(); }});
  } else if (kind == "pointLabelStylesFolder") {
    out.subtitle = "Style Table";
    out.actions.push_back({"New Label Style…", "Create a new point label style", true, drawingWritable,
                           [this] { CreatePointLabelStyle(); }});
  } else if (kind == "stylesFolder" || kind == "style" || kind == "surfaceSettingsFolder") {
    out.subtitle = kind == "style" ? "Surface Style" : "Style Table";
    out.actions.push_back({"Surface Styles…", "Open Surface Style Editor", true, true, [this, kind, styleName] {
      if (kind == "style" && !styleName.isEmpty()) {
        m_State.surfaceStyleEditorFocusName = S(styleName);
        m_State.surfaceStyleUseSurfacesTitle = false;
      }
      m_State.showSurfaceStyleWindow = true;
      Refresh();
    }});
  } else {
    out.subtitle = "Settings";
    out.actions.push_back({"Drawing Settings…", "Open Drawing Settings (DRAWINGSETTINGS)", true, true,
                           [this] { Submit("DRAWINGSETTINGS"); }});
  }
  return out;
}

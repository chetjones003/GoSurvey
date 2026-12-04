// Qt Create Surface and Surface Properties dialogs, and the Toolspace surface menus (issue #893).
//
// The edit rules (what is refused, the exact messages, what one undo step covers) are the shared
// `surfedit::` services in commands/CadSurfaceEdit — so
// this file only supplies widgets. Create Surface and Surface Properties are modal; the Surfaces
// manager (EditorSurfaceManager.cpp) and the Surface Style editor (EditorSurfaceStyles.cpp) follow.
#include "EditorWindow.hpp"
#include <GoSurvey/Qt/EditorToolspace.hpp>
#include "CadSurfaceEdit.hpp"
#include "EditorSurfaceUi.hpp"
#include "SurfaceStyle.hpp"
#include <GoSurvey/Terrain/surfacestats.hpp>
#include "EditorViewport.hpp"
#include <QFileInfo>

#include <QCheckBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cstdio>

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
    auto* spin = new QDoubleSpinBox(gridBox);
    spin->setObjectName(name);
    spin->setDecimals(4);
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
  error->setStyleSheet("color:#c54646;");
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
  nameProblem->setStyleSheet("color:#c54646;");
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
    summary->setItem(1, 1, ReadOnlyItem(QString("%1 group(s), %2 file(s), %3 breakline(s)")
                                             .arg(s.sourcePointGroups.size()).arg(s.sourcePointFiles.size()).arg(s.breaklines.size())));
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
    const SurfaceStats stats = s.tin ? ComputeSurfaceStats(s.tin->vertsXyz, s.tin->indices, static_cast<int>(s.breaklines.size()),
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
    add("Breakline edges", QString::number(stats.breaklineEdges));
    // Statistics are in the drawing's local frame; show world coordinates, as Civil 3D does.
    add("X range", QString("%1 to %2").arg(stats.minX + m_State.drawing.worldDocumentOriginX, 0, 'f', 3).arg(stats.maxX + m_State.drawing.worldDocumentOriginX, 0, 'f', 3));
    add("Y range", QString("%1 to %2").arg(stats.minY + m_State.drawing.worldDocumentOriginY, 0, 'f', 3).arg(stats.maxY + m_State.drawing.worldDocumentOriginY, 0, 'f', 3));
    add("Elevation", QString("%1 to %2").arg(stats.minZ, 0, 'f', 3).arg(stats.maxZ, 0, 'f', 3));
    add("2D area", QString::number(stats.area2d, 'f', 3));
    add("3D area", QString::number(stats.area3d, 'f', 3));
    add("Slope", QString("%1% to %2% (mean %3%)").arg(stats.minSlopePct, 0, 'f', 2).arg(stats.maxSlopePct, 0, 'f', 2).arg(stats.meanSlopePct, 0, 'f', 2));
    add("Slope (deg)", QString("%1 to %2 (mean %3)").arg(stats.minSlopeDeg, 0, 'f', 2).arg(stats.maxSlopeDeg, 0, 'f', 2).arg(stats.meanSlopeDeg, 0, 'f', 2));
    if (s.isVolumeSurface()) add("Volume (ft3)", QString("cut %1  fill %2").arg(stats.volumeCutFt3, 0, 'f', 3).arg(stats.volumeFillFt3, 0, 'f', 3));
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
  QObject::connect(analysisType, &QComboBox::activated, &dialog, [&](int index) {
    surfedit::SetAnalysisMode(m_State, si, static_cast<SurfaceAnalysisMode>(index), m_Log);
    afterStyleChange();
  });
  QObject::connect(run, &QPushButton::clicked, &dialog, [&] {
    surfedit::RunElevationBands(m_State, si, rangeCount->value(), m_Log);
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
    add("Pack Project...", "toolspacePackProject", isActive, [this] { Submit("PACKPROJECT"); });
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
  } else if (kind == "settingsFolder" || kind == "pointSettingsFolder" || kind == "pointStyle" || kind == "tableStylesFolder" ||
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
    out.actions.push_back({"Pack", "Pack Project archive", false, isActive,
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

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
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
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

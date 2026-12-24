#include "EditorPointTableDialog.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include "EditorViewport.hpp"
#include "EditorWindow.hpp"
#include "StyleEditors.hpp"

#include "CadCommands.hpp"
#include "GoSurvey/Survey/SurveyPointRecords.hpp"
#include "GoSurvey/Document/cadtablestyle.hpp"

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QEventLoop>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QObject>
#include <QRadioButton>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <set>
#include <string>
#include <vector>

namespace {

QString FromUtf8(const std::string& value) { return QString::fromUtf8(value.c_str()); }

class PointTablePicker : public QObject {
 public:
  PointTablePicker(EditorViewport& viewport, AppCommandState& state, QDialog& controls)
      : m_Viewport(viewport), m_State(state), m_Controls(controls) {}

  bool eventFilter(QObject* receiver, QEvent* event) override {
    if (receiver == m_Controls.parentWidget() && event->type() == QEvent::Close) {
      m_Controls.reject();
      event->ignore();
      return true;
    }
    if (event->type() == QEvent::Shortcut || event->type() == QEvent::ShortcutOverride) {
      event->accept();
      return true;
    }
    if (event->type() == QEvent::KeyPress) {
      const int key = static_cast<QKeyEvent*>(event)->key();
      if (key == Qt::Key_Escape) m_Controls.reject();
      else if (key == Qt::Key_Return || key == Qt::Key_Enter) m_Controls.accept();
      else if (const auto* widget = qobject_cast<QWidget*>(receiver); widget && m_Controls.isAncestorOf(widget))
        return false;
      return true;
    }
    const auto type = event->type();
    if (type != QEvent::MouseButtonPress && type != QEvent::MouseButtonRelease &&
        type != QEvent::MouseButtonDblClick && type != QEvent::Wheel && type != QEvent::ContextMenu) return false;
    if (const auto* widget = qobject_cast<QWidget*>(receiver);
        widget && (widget == &m_Controls || m_Controls.isAncestorOf(widget))) return false;
    if (receiver != &m_Viewport || type == QEvent::ContextMenu) return true;
    if (type == QEvent::Wheel) return false;
    const auto* mouse = static_cast<QMouseEvent*>(event);
    if (mouse->button() == Qt::MiddleButton) return false;
    if (type == QEvent::MouseButtonPress && mouse->button() == Qt::LeftButton) {
      const int index = m_Viewport.SurveyPointAt(mouse->position());
      if (index >= 0) {
        auto& selection = m_State.selectedSurveyPointIndices;
        const auto found = std::find(selection.begin(), selection.end(), index);
        if (found == selection.end()) selection.push_back(index);
        else selection.erase(found);
        m_Viewport.update();
      }
    }
    if (type == QEvent::MouseButtonRelease && mouse->button() == Qt::RightButton)
      m_Controls.accept();
    return true;
  }

 private:
  EditorViewport& m_Viewport;
  AppCommandState& m_State;
  QDialog& m_Controls;
};

void PickPointTableRows(QWidget* parent, EditorViewport& viewport, AppCommandState& state, QTableWidget& list) {
  const int previousSpace = state.activeSpaceIndex;
  const auto previousPoints = state.selectedSurveyPointIndices;
  const auto previousEntities = state.selection;
  if (previousSpace != kModelSpaceIndex && !InFloatingModelSpace(state))
    SetActiveSpace(state, kModelSpaceIndex);
  state.selection.clear();
  state.selectedSurveyPointIndices.clear();
  std::set<int> checked;
  for (int row = 0; row < list.rowCount(); ++row)
    if (list.item(row, 0)->checkState() == Qt::Checked)
      checked.insert(list.item(row, 0)->data(Qt::UserRole).toInt());
  for (std::size_t i = 0; i < state.drawing.surveyPoints.size(); ++i)
    if (checked.count(state.drawing.surveyPoints[i].id))
      state.selectedSurveyPointIndices.push_back(static_cast<int>(i));

  QDialog controls(parent, Qt::Tool);
  controls.setWindowTitle("Select survey points");
  QVBoxLayout layout(&controls);
  layout.addWidget(new QLabel("Click points to add or remove them. Press Enter when done.", &controls));
  QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &controls);
  layout.addWidget(&buttons);
  QObject::connect(&buttons, &QDialogButtonBox::accepted, &controls, &QDialog::accept);
  QObject::connect(&buttons, &QDialogButtonBox::rejected, &controls, &QDialog::reject);
  QEventLoop loop;
  QObject::connect(&controls, &QDialog::finished, &loop, &QEventLoop::quit);
  PointTablePicker picker(viewport, state, controls);
  qApp->installEventFilter(&picker);
  controls.adjustSize();
  controls.move(viewport.mapToGlobal(QPoint(viewport.width() - controls.width() - 20, 60)));
  controls.show();
  viewport.setFocus();
  viewport.update();
  loop.exec();
  qApp->removeEventFilter(&picker);
  if (controls.result() == QDialog::Accepted) {
    checked.clear();
    for (int index : state.selectedSurveyPointIndices)
      checked.insert(state.drawing.surveyPoints[static_cast<std::size_t>(index)].id);
    for (int row = 0; row < list.rowCount(); ++row) {
      auto* item = list.item(row, 0);
      item->setCheckState(checked.count(item->data(Qt::UserRole).toInt()) ? Qt::Checked : Qt::Unchecked);
    }
  }
  if (state.activeSpaceIndex != previousSpace) SetActiveSpace(state, previousSpace);
  state.selection = previousEntities;
  state.selectedSurveyPointIndices = previousPoints;
  viewport.update();
}

}  // namespace

void ShowAddPointTableDialog(QWidget* parent, EditorViewport& viewport, AppCommandState& state,
                             std::vector<std::string>& log) {
  std::vector<const CadTableStyle*> pointStyles;
  for (const CadTableStyle& s : state.drawing.tableStyles) {
    if (s.point && !s.pointColumns.empty() &&
        (s.columnExpressions.empty() || s.columnExpressions.size() == s.pointColumns.size()))
      pointStyles.push_back(&s);
  }
  if (pointStyles.empty()) {
    log.push_back("ADDPOINTTABLE — this drawing has no point table style.");
    return;
  }
  if (state.drawing.surveyPoints.empty()) {
    log.push_back("ADDPOINTTABLE — this drawing has no survey points.");
    return;
  }
  std::vector<SurveyPoint> points = state.drawing.surveyPoints;
  std::sort(points.begin(), points.end(), [](const SurveyPoint& a, const SurveyPoint& b) { return a.id < b.id; });

  QDialog dialog(parent);
  dialog.setObjectName("addPointTableDialog");
  dialog.setWindowTitle("Point Table Creation");
  dialog.resize(780, 690);

  auto* root = new QVBoxLayout(&dialog);
  root->setContentsMargins(14, 12, 14, 12);
  root->setSpacing(10);

  auto* controls = new QHBoxLayout;
  controls->addWidget(new QLabel("Table style:", &dialog));
  auto* styleCombo = new QComboBox(&dialog);
  styleCombo->setObjectName("pointTableStyle");
  for (const CadTableStyle* s : pointStyles)
    styleCombo->addItem(FromUtf8(s->name));
  controls->addWidget(styleCombo, 1);
  auto* styleEdit = new QPushButton("Edit style…", &dialog);
  styleEdit->setObjectName("pointTableEditStyle");
  controls->addWidget(styleEdit);
  root->addLayout(controls);

  auto* layerRow = new QHBoxLayout;
  layerRow->addWidget(new QLabel("Table layer:", &dialog));
  auto* tableLayer = new QComboBox(&dialog);
  tableLayer->setObjectName("pointTableLayer");
  tableLayer->addItem("V-NODE-TABL");
  for (const auto& layer : state.drawing.drawingLayerTable) {
    if (tableLayer->findText(FromUtf8(layer.name), Qt::MatchFixedString) < 0) tableLayer->addItem(FromUtf8(layer.name));
  }
  if (!state.pointTableLayer.empty()) {
    if (tableLayer->findText(FromUtf8(state.pointTableLayer), Qt::MatchFixedString) < 0)
      tableLayer->addItem(FromUtf8(state.pointTableLayer));
    tableLayer->setCurrentIndex(tableLayer->findText(FromUtf8(state.pointTableLayer), Qt::MatchFixedString));
  }
  layerRow->addWidget(tableLayer, 1);
  root->addLayout(layerRow);

  auto* selection = new QGroupBox("Selection", &dialog);
  auto* selectionLayout = new QVBoxLayout(selection);
  auto* sources = new QHBoxLayout;
  auto* labelStyles = new QFormLayout;
  auto* styleList = new QListWidget(selection);
  styleList->setObjectName("pointTableLabelStyles");
  styleList->setMaximumHeight(58);
  auto* groups = new QFormLayout;
  auto* groupList = new QListWidget(selection);
  groupList->setObjectName("pointTableGroups");
  groupList->setMaximumHeight(58);
  auto addChoice = [](QListWidget* list, const QString& name) {
    auto* item = new QListWidgetItem(name, list);
    item->setCheckState(Qt::Unchecked);
  };
  std::set<std::string> styleNames;
  for (const auto& point : points) {
    if (!point.labelStyleName.empty() && point.labelStyleName != "<none>")
      styleNames.insert(point.labelStyleName);
  }
  for (const auto& name : styleNames) addChoice(styleList, FromUtf8(name));
  for (const auto& group : state.drawing.pointGroups) addChoice(groupList, FromUtf8(group.name));
  labelStyles->addRow("Label styles", styleList);
  groups->addRow("Point groups", groupList);
  sources->addLayout(labelStyles, 1);
  sources->addLayout(groups, 1);
  selectionLayout->addLayout(sources);
  auto* pointControls = new QHBoxLayout;
  pointControls->addWidget(new QLabel("Individual points", selection));
  pointControls->addStretch();
  const QString pickPointsLabel = dialog.tr("Select points from drawing");
  auto* pickPoints = new QPushButton(CadCommandIcon(QStringLiteral("select.svg")), QString(), selection);
  pickPoints->setObjectName("pointTableSelectFromDrawing");
  pickPoints->setIconSize(QSize(20, 20));
  pickPoints->setFixedSize(36, 36);
  pickPoints->setToolTip(pickPointsLabel);
  pickPoints->setAccessibleName(pickPointsLabel);
  pointControls->addWidget(pickPoints);
  selectionLayout->addLayout(pointControls);
  root->addWidget(selection, 1);

  auto* list = new QTableWidget(static_cast<int>(points.size()), 6, &dialog);
  list->setObjectName("pointTableList");
  list->setAlternatingRowColors(true);
  list->setShowGrid(false);
  list->setHorizontalHeaderLabels({"Use", "Point", "Northing", "Easting", "Elevation", "Description"});
  list->verticalHeader()->setVisible(false);
  list->verticalHeader()->setDefaultSectionSize(22);
  list->setSelectionMode(QAbstractItemView::NoSelection);
  list->setEditTriggers(QAbstractItemView::NoEditTriggers);
  list->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
  list->horizontalHeader()->setStretchLastSection(true);
  for (int r = 0; r < static_cast<int>(points.size()); ++r) {
    const SurveyPoint& p = points[static_cast<size_t>(r)];
    auto* use = new QTableWidgetItem();
    use->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
    use->setCheckState(Qt::Unchecked);
    use->setData(Qt::UserRole, p.id);
    list->setItem(r, 0, use);
    list->setItem(r, 1, new QTableWidgetItem(QString::number(p.id)));
    list->setItem(r, 2, new QTableWidgetItem(QString::fromStdString(FormatLinear(p.northing + state.drawing.worldDocumentOriginY, state.displayLinearPrecision))));
    list->setItem(r, 3, new QTableWidgetItem(QString::fromStdString(FormatLinear(p.easting + state.drawing.worldDocumentOriginX, state.displayLinearPrecision))));
    list->setItem(r, 4, new QTableWidgetItem(QString::fromStdString(FormatLinear(p.elevation, state.displayLinearPrecision))));
    list->setItem(r, 5, new QTableWidgetItem(FromUtf8(p.description)));
  }
  selectionLayout->addWidget(list, 1);
  list->setMinimumHeight(list->horizontalHeader()->sizeHint().height() + 6 * list->verticalHeader()->defaultSectionSize() + 4);

  auto* split = new QGroupBox(&dialog);
  auto* splitLayout = new QFormLayout(split);
  auto* splitEnabled = new QCheckBox("Split table", split);
  splitEnabled->setObjectName("pointTableSplit");
  splitEnabled->setChecked(true);
  splitLayout->addRow(splitEnabled);
  auto* maxRows = new QSpinBox(split);
  maxRows->setObjectName("pointTableMaxRows");
  maxRows->setRange(1, 10000);
  maxRows->setValue(20);
  auto* maxTables = new QSpinBox(split);
  maxTables->setObjectName("pointTableMaxStack");
  maxTables->setRange(1, 1000);
  maxTables->setValue(3);
  auto* limits = new QHBoxLayout;
  limits->addWidget(new QLabel("Rows per table", split));
  limits->addWidget(maxRows, 1);
  limits->addWidget(new QLabel("Tables per stack", split));
  limits->addWidget(maxTables, 1);
  splitLayout->addRow(limits);
  auto* offset = new QDoubleSpinBox(split);
  offset->setObjectName("pointTableOffset");
  offset->setRange(0.0, 100000.0);
  offset->setDecimals(4);
  offset->setValue(0.5);
  offset->setSuffix(" in");
  auto* tileRow = new QHBoxLayout;
  tileRow->addWidget(new QLabel("Offset", split));
  tileRow->addWidget(offset, 1);
  tileRow->addWidget(new QLabel("Tile tables:", split));
  auto* across = new QRadioButton("Across", split);
  across->setObjectName("pointTableAcross");
  across->setChecked(true);
  auto* down = new QRadioButton("Down", split);
  down->setObjectName("pointTableDown");
  tileRow->addWidget(across);
  tileRow->addWidget(down);
  tileRow->addStretch(1);
  splitLayout->addRow(tileRow);
  QObject::connect(splitEnabled, &QCheckBox::toggled, &dialog, [=](bool enabled) {
    for (QWidget* control : std::array<QWidget*, 5>{maxRows, maxTables, offset, across, down})
      control->setEnabled(enabled);
  });
  root->addWidget(split);

  auto* behavior = new QGroupBox("Behavior", &dialog);
  auto* behaviorLayout = new QHBoxLayout(behavior);
  behaviorLayout->addWidget(new QLabel("Reactivity mode:", behavior));
  auto* staticMode = new QRadioButton("Static", behavior);
  staticMode->setObjectName("pointTableStatic");
  auto* dynamicMode = new QRadioButton("Dynamic", behavior);
  dynamicMode->setObjectName("pointTableDynamic");
  dynamicMode->setChecked(true);
  behaviorLayout->addWidget(staticMode);
  behaviorLayout->addWidget(dynamicMode);
  behaviorLayout->addStretch(1);
  root->addWidget(behavior);

  QObject::connect(styleEdit, &QPushButton::clicked, &dialog, [&state, styleCombo, &dialog] {
    auto it = std::find_if(state.drawing.tableStyles.begin(), state.drawing.tableStyles.end(), [&](const CadTableStyle& style) {
      return style.name == styleCombo->currentText().toUtf8().toStdString();
    });
    if (it == state.drawing.tableStyles.end()) return;
    const std::string name = it->name;
    CadTableStyle edited = *it;
    QStringList names;
    for (const auto& text : state.drawing.textStyles) names << FromUtf8(text.name);
    if (!EditTableStyleDialog(&dialog, &edited, false, names)) return;
    PushUndoSnapshot(state, "ADDPOINTTABLE table style");
    it = std::find_if(state.drawing.tableStyles.begin(), state.drawing.tableStyles.end(), [&](const CadTableStyle& style) { return style.name == name; });
    if (it != state.drawing.tableStyles.end()) *it = std::move(edited);
  });

  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
  buttons->setObjectName("addPointTableButtons");
  QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  root->addWidget(buttons);

  constexpr int pickFromDrawing = QDialog::Accepted + 1;
  QObject::connect(pickPoints, &QPushButton::clicked, &dialog, [&] { dialog.done(pickFromDrawing); });
  int result = dialog.exec();
  while (result == pickFromDrawing) {
    PickPointTableRows(parent, viewport, state, *list);
    result = dialog.exec();
  }
  if (result != QDialog::Accepted)
    return;

  std::set<int> selected;
  std::vector<std::string> selectedGroups;
  for (int row = 0; row < groupList->count(); ++row) {
    if (groupList->item(row)->checkState() != Qt::Checked) continue;
    const PointGroup& group = state.drawing.pointGroups[static_cast<std::size_t>(row)];
    if (!ResolvePointGroup(state, group).empty()) selectedGroups.push_back(group.name);
  }
  std::set<QString> selectedStyles;
  for (int row = 0; row < styleList->count(); ++row)
    if (styleList->item(row)->checkState() == Qt::Checked) selectedStyles.insert(styleList->item(row)->text());
  for (int r = 0; r < list->rowCount(); ++r) {
    QTableWidgetItem* use = list->item(r, 0);
    if (use->checkState() == Qt::Checked ||
        selectedStyles.count(FromUtf8(points[static_cast<std::size_t>(r)].labelStyleName)) != 0)
      selected.insert(use->data(Qt::UserRole).toInt());
  }
  if (selected.empty() && selectedGroups.empty()) {
    log.push_back("ADDPOINTTABLE — the selection contains no survey points.");
    return;
  }
  const std::string style = styleCombo->currentText().toUtf8().toStdString();
  state.pointTableLayer = tableLayer->currentText().trimmed().toUtf8().toStdString();
  state.pointTableSplitEnabled = splitEnabled->isChecked();
  state.pointTableMaxRows = maxRows->value();
  state.pointTableMaxStack = maxTables->value();
  state.pointTableOffset = offset->value();
  state.pointTableTileAcross = across->isChecked();
  state.pointTableDynamic = dynamicMode->isChecked();
  BeginAddPointTableWithPoints(state, style, {selected.begin(), selected.end()}, log, selectedGroups);
}

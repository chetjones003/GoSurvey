// The drawing's right-click: shortcut menu, Right-click Customization and the Selection list
// (issue #891; REQ-054, REQ-084).
//
// Which verdict a right-click gets is `CadClassifyRightClick`; this file builds the Qt menu and
// dialogs that verdict opens. Every item runs the matching Start*/Apply* command.
#include "EditorWindow.hpp"
#include "QtTheme.hpp"

#include "EditorViewport.hpp"
#include "UserPrefs.hpp"
#include <GoSurvey/Qt/EditorToolspace.hpp>

#include <QButtonGroup>
#include <QCheckBox>
#include <QDialog>
#include <QDockWidget>
#include <QHBoxLayout>
#include <QDialogButtonBox>
#include <QGroupBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMap>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QPalette>
#include <QRadioButton>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <QSplitter>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <tuple>

namespace {
QString Text(const std::string& text) { return QString::fromUtf8(text.c_str()); }

QString OutlierEntityType(const AppCommandState& st, const SelectedEntity& entity) {
  using T = SelectedEntity::Type;
  switch (entity.type) {
  case T::LineSeg: return "Line";
  case T::Circle: return "Circle";
  case T::Arc: return "Arc";
  case T::Ellipse: return "Ellipse";
  case T::Spline: return "Spline";
  case T::Polyline: return "Polyline";
  case T::Annotation: {
    const auto kind = st.drawing.cadAnnotations[static_cast<size_t>(entity.index)].kind;
    if (kind == CadAnnotation::Kind::Mtext) return "MText";
    if (kind == CadAnnotation::Kind::Text) return "Text";
    return "Annotation";
  }
  case T::Table: return "Table";
  case T::BlockRef: return "Block";
  case T::FilledRegion: return "Hatch";
  case T::Surface: return "Surface";
  case T::Mesh: return "Mesh";
  case T::Solid: return "Solid";
  case T::FeatureLine: return "Feature line";
  case T::PipeRun: return "Pipe run";
  case T::PointCloud: return "Point cloud";
  case T::Point: return "CAD point";
  case T::PositionMarker: return "Position marker";
  case T::Multileader: return "Multileader";
  case T::Alignment: return "Alignment";
  case T::PdfUnderlay: return "PDF underlay";
  case T::SectionPlane: return "Section plane";
  }
  return "Entity";
}

QString EntityLabel(const AppCommandState& st, const SelectedEntity& e) {
  using T = SelectedEntity::Type;
  const QString n = QString::number(e.index + 1);
  switch (e.type) {
  case T::LineSeg: return "Line " + n;
  case T::Circle: return "Circle " + n;
  case T::Arc: return "Arc " + n;
  case T::Ellipse: return "Ellipse " + n;
  case T::Spline: return "Spline " + n;
  case T::Polyline: return "Polyline " + n;
  case T::Annotation:
    if (e.index >= 0 && static_cast<size_t>(e.index) < st.drawing.cadAnnotations.size()) {
      const auto& a = st.drawing.cadAnnotations[static_cast<size_t>(e.index)];
      const QString kind = a.kind == CadAnnotation::Kind::Mtext ? "MText" : a.kind == CadAnnotation::Kind::Text ? "Text" : "Dimension";
      return kind + " " + n + " \"" + Text(a.text).left(24) + "\"";
    }
    return "Annotation " + n;
  case T::Table: return "Table " + n;
  case T::BlockRef: return "Block " + n;
  case T::FilledRegion: return "Hatch " + n;
  case T::Surface: return "Surface " + n;
  default: return "Object " + n;
  }
}
}  // namespace

void EditorWindow::ShowDrawingContextMenu(const QPoint& globalPosition) {
  using AK = AppCommandState::Kind;
  auto& st = m_State;
  const bool gripActive = st.dimGripMoveActive || st.entityGripMoveActive || st.mtextGripMoveActive ||
                          st.mtextRichEditorOpen || st.tableCellEditorOpen;
  if (gripActive) return;
  if (auto* existing = findChild<QMenu*>("drawingContextMenu")) { existing->close(); existing->deleteLater(); }
  const bool hasSel = !st.selection.empty() || !st.selectedSurveyPointIndices.empty();
  auto* menu = new QMenu(this);
  menu->setObjectName("drawingContextMenu");
  menu->setAttribute(Qt::WA_DeleteOnClose);
  // Every item changes the drawing or starts a command, so redraw once it has run.
  auto run = [this](std::function<void()> action) {
    return [this, action] { action(); Refresh(); if (m_Viewport) m_Viewport->update(); };
  };
  auto add = [&](QMenu* into, const QString& label, std::function<void()> action, bool enabled = true,
                 const char* name = nullptr) {
    auto* item = into->addAction(label, this, run(std::move(action)));
    item->setEnabled(enabled);
    if (name) item->setObjectName(name);
    return item;
  };

  if (st.active != AK::None) {
    // Command Mode: only what a half-finished command can use.
    add(menu, "Enter", [this] {
      ResetDraftingInput();
      char empty[2]{};
      ProcessCommandLineSubmit(empty, sizeof(empty), m_State, m_Log);
    }, true, "ctxEnter");
    add(menu, "Cancel", [this] {
      ResetDraftingInput();
      CancelActiveCommand(m_State, m_Log);
    }, true, "ctxCancel");
    menu->popup(globalPosition);
    return;
  }

  // The 0.7.4 order, under small group captions.
  auto caption = [&](const QString& text) {
    menu->addSeparator();
    auto* title = menu->addAction(text.toUpper());
    title->setEnabled(false);
    QFont bold = title->font(); bold.setBold(true); bold.setPointSizeF(bold.pointSizeF() * 0.85); title->setFont(bold);
  };
  struct Tool { const char* label; void (*start)(AppCommandState&, std::vector<std::string>&); };
  const Tool first[] = {{"Move", StartMoveCommand}, {"Copy Selection", StartCopyCommand}, {"Rotate", StartRotateCommand},
                        {"Scale", StartScaleCommand}, {"Mirror", StartMirrorCommand}, {"Lengthen", StartLengthenCommand},
                        {"Erase", StartDeleteCommand}};
  const Tool second[] = {{"Offset", StartOffsetCommand}, {"Trim", StartTrimCommand}, {"Extend", StartExtendCommand},
                         {"Break", StartBreakCommand}, {"Stretch", StartStretchCommand}, {"Fillet", StartFilletCommand},
                         {"Chamfer", StartChamferCommand}, {"Join", StartJoinCommand}};
  const bool hasClip = !st.clipboard.empty();
  caption("Recent");
  if (st.lastCommand != AK::None)
    add(menu, QString("Repeat %1").arg(AppCommandState::KindName(st.lastCommand)), [this] { RepeatLastCommand(m_State, m_Log); }, true, "ctxRepeat");
  auto* recent = menu->addMenu("Recent Input");
  recent->setObjectName("ctxRecentInput");
  recent->setEnabled(!m_CommandHistory.isEmpty());
  for (int i = static_cast<int>(m_CommandHistory.size()); i-- > 0;) {
    const QString entry = m_CommandHistory[i];
    recent->addAction(entry, this, [this, entry] { Submit(entry); Refresh(); });
  }

  caption("Isolation and clipboard");
  auto* isolate = menu->addMenu("Isolate Objects");
  isolate->setObjectName("ctxIsolate");
  add(isolate, "Isolate Objects", [this] { IsolateSelectedObjects(m_State, m_Log); }, hasSel, "ctxIsolateObjects");
  add(isolate, "Hide Objects", [this] { HideSelectedObjects(m_State, m_Log); }, hasSel, "ctxHideObjects");
  add(isolate, "End Object Isolation", [this] { EndObjectIsolation(m_State, m_Log); }, !st.hiddenEntityIds.empty(), "ctxEndIsolation");

  auto* clipboard = menu->addMenu("Clipboard");
  clipboard->setObjectName("ctxClipboard");
  add(clipboard, "Cut\tCtrl+X", [this] { CutSelection(); }, hasSel, "ctxCut");
  add(clipboard, "Copy\tCtrl+C", [this] { CopySelectionToClipboard(m_State, m_Log); }, hasSel, "ctxCopy");
  add(clipboard, "Paste\tCtrl+V", [this] { StartPasteCommand(m_State, m_Log); }, hasClip, "ctxPaste");
  add(clipboard, "Paste at Original Coordinates", [this] { StartPasteOrigCommand(m_State, m_Log); }, hasClip, "ctxPasteOriginal");

  caption("Modify");
  auto* modify = menu->addMenu("Basic Modify Tools");
  modify->setObjectName("ctxModify");
  modify->setEnabled(hasSel);
  for (const auto& tool : first) add(modify, tool.label, [this, start = tool.start] { start(m_State, m_Log); });
  modify->addSeparator();
  for (const auto& tool : second) add(modify, tool.label, [this, start = tool.start] { start(m_State, m_Log); });
  caption("View");

  add(menu, "Pan", [this] { StartPanCommand(m_State, m_Log); }, true, "ctxPan");
  add(menu, "Zoom", [this] { StartZoomWindowCommand(m_State, m_Log); }, true, "ctxZoom");
  add(menu, "Free Orbit", [this] { StartOrbitCommand(m_State, m_Log); }, true, "ctxOrbit");
  caption("Tools");
  // No "Find..." item: GoSurvey has no drawing-wide FIND, and a control that does nothing is what
  // REQ-201 forbids (recorded in REQ-084).
  add(menu, "Quick Select...", [this] { StartQuickSelectCommand(m_State, m_Log); }, true, "ctxQuickSelect");
  add(menu, "Options...", [this] { StartOptionsCommand(m_State, m_Log); }, true, "ctxOptions");
  if (hasSel) {
    caption("Selection");
    if (!st.selectedSurveyPointIndices.empty()) {
      add(menu, "Reset Label Position", [this] {
        if (!ActiveDrawingReadOnly()) ResetSelectedSurveyLabelPositions(m_State);
      }, !ActiveDrawingReadOnly() && CanResetSelectedSurveyLabelPositions(st), "ctxResetSurveyLabelPosition");
    }
    add(menu, "Select similar", [this] { SelectSimilarToCurrentSelection(m_State, &m_Log); }, true, "ctxSelectSimilar");
    add(menu, "Selection...", [this] {
      m_State.selectionCycleEntities = m_State.selection;
      m_State.selectionCycleSurveyPoints = m_State.selectedSurveyPointIndices;
      m_State.showSelectionCyclingWindow = true;
    }, true, "ctxSelectionList");
    add(menu, "Clear selection", [this] { ClearCadSelection(m_State); BumpCadGpuCache(m_State); }, true, "ctxClearSelection");
  }
  menu->popup(globalPosition);
}

void EditorWindow::ShowSelectionList() {
  if (auto* existing = findChild<QDialog*>("selectionList")) {
    existing->raise();
    existing->activateWindow();
    return;
  }
  auto* dialog = new QDialog(this);
  dialog->setObjectName("selectionList");
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowTitle("Selection");
  dialog->resize(320, 380);
  auto* layout = new QVBoxLayout(dialog);
  auto* count = new QLabel(dialog);
  count->setObjectName("selectionListCount");
  layout->addWidget(count);
  auto* list = new QListWidget(dialog);
  list->setObjectName("selectionListItems");
  layout->addWidget(list, 1);
  auto isSelected = [this](const SelectedEntity& e) {
    return std::any_of(m_State.selection.begin(), m_State.selection.end(),
                       [&](const SelectedEntity& s) { return s.type == e.type && s.index == e.index; });
  };
  auto fill = [this, count, list, isSelected] {
    const QSignalBlocker block(list);
    list->clear();
    for (const auto& e : m_State.selectionCycleEntities) {
      auto* item = new QListWidgetItem(EntityLabel(m_State, e), list);
      item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
      item->setCheckState(isSelected(e) ? Qt::Checked : Qt::Unchecked);
    }
    for (int index : m_State.selectionCycleSurveyPoints) {
      const bool known = static_cast<size_t>(index) < m_State.drawing.surveyPoints.size();
      auto* item = new QListWidgetItem(known ? QString("Survey Pt #%1").arg(m_State.drawing.surveyPoints[static_cast<size_t>(index)].id)
                                             : QString("Survey Pt %1").arg(index + 1), list);
      item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
      item->setCheckState(std::find(m_State.selectedSurveyPointIndices.begin(), m_State.selectedSurveyPointIndices.end(), index) !=
                          m_State.selectedSurveyPointIndices.end() ? Qt::Checked : Qt::Unchecked);
    }
    const int total = list->count();
    count->setText(QString("%1 item%2 in list").arg(total).arg(total == 1 ? "" : "s"));
  };
  fill();
  // Ticking an item adds or removes exactly that object from the live selection.
  connect(list, &QListWidget::itemChanged, dialog, [this, list](QListWidgetItem* item) {
    const int row = list->row(item);
    const int cad = static_cast<int>(m_State.selectionCycleEntities.size());
    const bool on = item->checkState() == Qt::Checked;
    if (row < cad) {
      const SelectedEntity e = m_State.selectionCycleEntities[static_cast<size_t>(row)];
      auto same = [&](const SelectedEntity& s) { return s.type == e.type && s.index == e.index; };
      auto& sel = m_State.selection;
      if (on && std::none_of(sel.begin(), sel.end(), same)) sel.push_back(e);
      if (!on) sel.erase(std::remove_if(sel.begin(), sel.end(), same), sel.end());
      EnsureAttrCounts(m_State);
    } else {
      const int index = m_State.selectionCycleSurveyPoints[static_cast<size_t>(row - cad)];
      auto& sel = m_State.selectedSurveyPointIndices;
      if (on && std::find(sel.begin(), sel.end(), index) == sel.end()) sel.push_back(index);
      if (!on) sel.erase(std::remove(sel.begin(), sel.end(), index), sel.end());
    }
    BumpCadGpuCache(m_State);
    Refresh();
  });
  auto* buttons = new QHBoxLayout();
  auto* refresh = new QPushButton("Refresh", dialog);
  auto* none = new QPushButton("Deselect All", dialog);
  auto* all = new QPushButton("Select All", dialog);
  refresh->setObjectName("selectionListRefresh"); none->setObjectName("selectionListDeselectAll"); all->setObjectName("selectionListSelectAll");
  for (auto* b : {refresh, none, all}) buttons->addWidget(b);
  layout->addLayout(buttons);
  connect(refresh, &QPushButton::clicked, dialog, [this, fill] {
    m_State.selectionCycleEntities = m_State.selection;
    m_State.selectionCycleSurveyPoints = m_State.selectedSurveyPointIndices;
    fill();
  });
  connect(none, &QPushButton::clicked, dialog, [this, fill] { ClearCadSelection(m_State); BumpCadGpuCache(m_State); Refresh(); fill(); });
  connect(all, &QPushButton::clicked, dialog, [this, fill, isSelected] {
    for (const auto& e : m_State.selectionCycleEntities) if (!isSelected(e)) m_State.selection.push_back(e);
    for (int index : m_State.selectionCycleSurveyPoints)
      if (std::find(m_State.selectedSurveyPointIndices.begin(), m_State.selectedSurveyPointIndices.end(), index) == m_State.selectedSurveyPointIndices.end())
        m_State.selectedSurveyPointIndices.push_back(index);
    EnsureAttrCounts(m_State); BumpCadGpuCache(m_State); Refresh(); fill();
  });
  dialog->show();
}

void EditorWindow::ShowOutlierInspector(std::vector<DrawingOutlier> outliers) {
  using Type = SelectedEntity::Type;
  const auto uid = m_State.drawingTabs[m_State.activeDrawingIdx].uid;
  const auto revision = m_State.cadGpuRevision;
  auto* dock = findChild<QDockWidget*>("outlierInspector");
  const bool newDock = !dock;
  if (newDock) {
    dock = new QDockWidget("Drawing Outliers", this);
    dock->setObjectName("outlierInspector");
    dock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    dock->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable);
    toolspace::InstallDockTitleBar(dock, "Drawing Outliers", toolspace::DockEmblem::Properties);
  }

  // A rescan in the same drawing keeps the starting view available, even if the user has jumped.
  if (newDock || !dock->isVisible() || dock->property("outlierDrawingUid").toUInt() != uid) {
    dock->setProperty("outlierDrawingUid", uid);
    dock->setProperty("outlierOriginalX", m_State.viewportPanX);
    dock->setProperty("outlierOriginalY", m_State.viewportPanY);
    dock->setProperty("outlierOriginalZ", m_State.viewportPanZ);
    dock->setProperty("outlierOriginalZoom", m_State.viewportZoom);
  }
  const auto sameDrawing = [this, uid] {
    return m_State.activeSpaceIndex == kModelSpaceIndex && !m_State.blockEditActive &&
           m_State.drawingTabs[m_State.activeDrawingIdx].uid == uid;
  };
  const auto isCurrent = [this, sameDrawing, revision] {
    return sameDrawing() && m_State.cadGpuRevision == revision;
  };
  const auto candidates = std::make_shared<const std::vector<DrawingOutlier>>(std::move(outliers));
  const auto number = [precision = std::clamp(m_State.displayLinearPrecision, 0, 8)](double value) {
    return QLocale().toString(value, 'f', precision);
  };

  auto* content = new QWidget(dock);
  content->setMinimumWidth(320);
  auto* layout = new QVBoxLayout(content);
  layout->setContentsMargins(12, 12, 12, 12);
  layout->setSpacing(8);
  auto* tools = new QHBoxLayout;
  auto* summary = new QLabel(content);
  auto bold = summary->font();
  bold.setBold(true);
  summary->setFont(bold);
  tools->addWidget(summary, 1);
  auto* showAll = new QPushButton("Show all", content);
  showAll->setToolTip("Select and frame all outlier candidates");
  showAll->setEnabled(!candidates->empty());
  tools->addWidget(showAll);
  auto* rescan = new QPushButton("Rescan", content);
  tools->addWidget(rescan);
  layout->addLayout(tools);

  auto* filter = new QLineEdit(content);
  filter->setObjectName("outlierFilter");
  filter->setAccessibleName("Filter by type or layer");
  filter->setPlaceholderText("Filter by type or layer");
  filter->setClearButtonEnabled(true);
  layout->addWidget(filter);

  auto* panes = new QSplitter(Qt::Vertical, content);
  panes->setChildrenCollapsible(false);
  auto* tree = new QTreeWidget;
  tree->setObjectName("outlierResults");
  tree->setHeaderLabels({"Object / layer", "Plan size"});
  tree->headerItem()->setToolTip(1, "Width × height of the object's plan bounds, in drawing units");
  tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
  tree->setUniformRowHeights(true);
  tree->setAlternatingRowColors(true);
  tree->setSelectionMode(QAbstractItemView::SingleSelection);
  panes->addWidget(tree);

  // Groups make repeated imports reviewable together and keep individual objects addressable.
  QMap<QString, QTreeWidgetItem*> groups;
  for (size_t i = 0; i < candidates->size(); ++i) {
    const auto& candidate = (*candidates)[i];
    const int index = candidate.entity.index;
    QString kind, layer, name;
    if (candidate.surveyPoint) {
      const auto& point = m_State.drawing.surveyPoints[static_cast<size_t>(index)];
      kind = "Survey point";
      name = QString("Survey point %1").arg(point.id);
      layer = Text(point.layer);
    } else {
      kind = OutlierEntityType(m_State, candidate.entity);
      name = QString("%1 %2").arg(kind).arg(index + 1);
      if (const auto* attrs = CadEditableAttrsForSelected(m_State, candidate.entity)) layer = Text(attrs->layer);
    }
    if (layer.isEmpty()) layer = "0";
    const auto key = kind + QStringLiteral(" · ") + layer;
    auto*& group = groups[key];
    if (!group) {
      group = new QTreeWidgetItem(tree);
      group->setData(0, Qt::UserRole, key);
      group->setFont(0, bold);
    }
    const QString size = QStringLiteral("%1 × %2")
        .arg(QLocale().toString(candidate.max.x - candidate.min.x, 'g', 4),
             QLocale().toString(candidate.max.y - candidate.min.y, 'g', 4));
    auto* item = new QTreeWidgetItem(group, {name, size});
    item->setData(0, Qt::UserRole, static_cast<int>(i));
    item->setToolTip(1, number(candidate.distance) + " drawing units from the main drawing");
    item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
  }
  for (auto* group : groups) {
    group->setText(0, QString("%1 (%2)").arg(group->data(0, Qt::UserRole).toString()).arg(group->childCount()));
    group->setToolTip(0, group->text(0));
    group->setExpanded(groups.size() == 1);
  }

  auto* inspector = new QWidget;
  auto* inspectorLayout = new QVBoxLayout(inspector);
  inspectorLayout->setContentsMargins(0, 8, 0, 0);
  auto* heading = new QLabel("Choose a group or object", inspector);
  heading->setFont(bold);
  heading->setTextFormat(Qt::PlainText);
  heading->setWordWrap(true);
  inspectorLayout->addWidget(heading);
  auto* details = new QPlainTextEdit(inspector);
  details->setObjectName("outlierObjectReport");
  details->setReadOnly(true);
  details->setPlaceholderText("Coordinates and geometry appear here.");
  details->setMinimumHeight(90);
  inspectorLayout->addWidget(details, 1);
  panes->addWidget(inspector);
  panes->setStretchFactor(0, 3);
  panes->setStretchFactor(1, 2);
  layout->addWidget(panes, 1);

  auto* actions = new QHBoxLayout;
  auto* focus = new QPushButton("Show in drawing", content);
  focus->setObjectName("outlierZoomObject");
  actions->addWidget(focus, 1);
  auto* goBack = new QPushButton("Previous view", content);
  actions->addWidget(goBack);
  layout->addLayout(actions);

  const auto selectedCandidates = [tree, candidates] {
    std::vector<DrawingOutlier> selection;
    const auto* item = tree->currentItem();
    if (!item || item->isHidden()) return selection;
    if (item->parent()) {
      selection.push_back((*candidates)[static_cast<size_t>(item->data(0, Qt::UserRole).toInt())]);
    } else {
      for (int i = 0; i < item->childCount(); ++i) {
        const auto* child = item->child(i);
        if (!child->isHidden())
          selection.push_back((*candidates)[static_cast<size_t>(child->data(0, Qt::UserRole).toInt())]);
      }
    }
    return selection;
  };
  const auto showDetails = [=] {
    const auto selection = selectedCandidates();
    const bool current = isCurrent();
    focus->setEnabled(current && !selection.empty());
    goBack->setEnabled(sameDrawing());
    if (!current || selection.empty()) {
      heading->setText(!current ? "Rescan to update the results" : "Choose a group or object");
      details->clear();
      return;
    }
    heading->setText(tree->currentItem()->text(0));
    double west = selection.front().min.x, east = selection.front().max.x;
    double south = selection.front().min.y, north = selection.front().max.y;
    double low = selection.front().min.z, high = selection.front().max.z;
    double near = selection.front().distance, far = near;
    for (const auto& candidate : selection) {
      west = std::min(west, candidate.min.x);
      east = std::max(east, candidate.max.x);
      south = std::min(south, candidate.min.y);
      north = std::max(north, candidate.max.y);
      low = std::min(low, candidate.min.z);
      high = std::max(high, candidate.max.z);
      near = std::min(near, candidate.distance);
      far = std::max(far, candidate.distance);
    }
    const auto range = [number](double first, double last) {
      return first == last ? number(first) : number(first) + QStringLiteral(" to ") + number(last);
    };
    const auto& drawing = m_State.drawing;
    QStringList lines{
      QString("Easting   %1").arg(range(west + drawing.worldDocumentOriginX, east + drawing.worldDocumentOriginX)),
      QString("Northing   %1").arg(range(south + drawing.worldDocumentOriginY, north + drawing.worldDocumentOriginY)),
      QString("Elevation   %1").arg(range(low, high)),
      QString("Distance from main drawing   %1").arg(range(near, far)),
    };
    if (tree->currentItem()->parent()) {
      const auto& candidate = selection.front();
      const auto index = static_cast<size_t>(candidate.entity.index);
      if (candidate.surveyPoint) {
        const auto& point = drawing.surveyPoints[index];
        if (!point.rawDescription.empty()) lines << "" << Text(point.rawDescription);
      } else if (candidate.entity.type == Type::Mesh) {
        const auto& mesh = *drawing.cadMeshes[index];
        lines << "" << QString("%1 vertices · %2 triangles").arg(mesh.vertexCount()).arg(mesh.triangleCount());
        if (!mesh.sourceName.empty()) lines << QString("Source   %1").arg(Text(mesh.sourceName));
      } else {
        for (const auto& line : DescribeModelEntity(m_State, candidate.entity))
          if (line.rfind("LIST", 0) != 0) lines << "" << "LIST (local coordinates)" << Text(line);
      }
    } else {
      lines << "" << QString("%1 objects in this selection").arg(selection.size());
    }
    details->setPlainText(lines.join('\n'));
  };
  const auto applyFilter = [=](const QString& text) {
    const QString query = text.trimmed();
    int visible = 0;
    for (auto* group : groups) {
      int matches = 0;
      for (int i = 0; i < group->childCount(); ++i) {
        auto* item = group->child(i);
        const bool match = group->text(0).contains(query, Qt::CaseInsensitive) ||
                           item->text(0).contains(query, Qt::CaseInsensitive);
        item->setHidden(!match);
        if (match) ++matches;
      }
      group->setHidden(matches == 0);
      if (!query.isEmpty() && matches > 0) group->setExpanded(true);
      visible += matches;
    }
    summary->setText(candidates->empty() ? QStringLiteral("No outliers found")
                     : query.isEmpty() ? QString("%1 %2").arg(visible).arg(visible == 1 ? "candidate" : "candidates")
                                       : QString("%1 of %2 candidates").arg(visible).arg(candidates->size()));
    showDetails();
  };
  const auto jump = [=](bool all) {
    if (!isCurrent() || m_State.active != AppCommandState::Kind::None) {
      heading->setText("Finish the current command or rescan this drawing.");
      return;
    }
    const auto selection = all ? *candidates : selectedCandidates();
    if (selection.empty()) return;
    FocusDrawingOutliers(m_State, selection, 0.45f);
    Refresh();
    m_Viewport->setFocus();
  };
  connect(tree, &QTreeWidget::currentItemChanged, content, showDetails);
  connect(tree, &QTreeWidget::itemDoubleClicked, content, [jump] { jump(false); });
  connect(filter, &QLineEdit::textChanged, content, applyFilter);
  connect(focus, &QPushButton::clicked, content, [jump] { jump(false); });
  connect(showAll, &QPushButton::clicked, content, [jump] { jump(true); });
  connect(rescan, &QPushButton::clicked, content, [this] { Submit("FINDOUTLIERS"); });
  connect(goBack, &QPushButton::clicked, content, [=] {
    if (!sameDrawing() || m_State.active != AppCommandState::Kind::None) return;
    ClearPendingViewportZoom(m_State);
    m_State.viewportPanX = dock->property("outlierOriginalX").toDouble();
    m_State.viewportPanY = dock->property("outlierOriginalY").toDouble();
    m_State.viewportPanZ = dock->property("outlierOriginalZ").toDouble();
    m_State.viewportZoom = dock->property("outlierOriginalZoom").toFloat();
    ClearCadSelection(m_State);
    BumpCadGpuCacheOnly(m_State);
    Refresh();
    m_Viewport->setFocus();
  });
  applyFilter({});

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

void EditorWindow::ShowRightClickCustomization() {
  if (auto* existing = findChild<QDialog*>("rightClickCustomization")) {
    existing->raise();
    existing->activateWindow();
    return;
  }
  using DM = AppCommandState::RightClickDefaultMode;
  using EM = AppCommandState::RightClickEditMode;
  using CM = AppCommandState::RightClickCommandMode;
  auto* dialog = new QDialog(this);
  dialog->setObjectName("rightClickCustomization");
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowTitle("Right-Click Customization");
  auto* layout = new QVBoxLayout(dialog);
  {  // graphite banner over bordered cards
    layout->setContentsMargins(0, 0, 0, 12);
    auto* banner = new QLabel("<b style='font-size:15px'>Right-Click Customization</b><br>Choose what right-click does, and whether a quick click means ENTER.", dialog);
    banner->setObjectName("rightClickBanner");
    banner->setStyleSheet(palette().color(QPalette::Window).lightness() < 128
        ? QtApplyTheme("background:@n5@; color:@n20@; border-bottom:2px solid @strong@; padding:6px 10px; font-size:13px;", true)
        : QtApplyTheme("background:@hoverTint@; color:@n17@; border-bottom:2px solid @strong@; padding:6px 10px; font-size:13px;", false));
    layout->addWidget(banner);
  }
  // Everything is staged in the widgets; nothing reaches the preferences until Apply & Close.
  auto* timed = new QCheckBox("Turn on time-sensitive right-click:", dialog);
  timed->setObjectName("rightClickTimeSensitive");
  timed->setChecked(m_State.rightClickTimeSensitive);
  layout->addWidget(timed);
  auto* rule = new QLabel("Quick click for ENTER\nLonger click to display Shortcut Menu", dialog);
  rule->setContentsMargins(24, 0, 0, 0);
  layout->addWidget(rule);
  auto* durationRow = new QHBoxLayout();
  durationRow->setContentsMargins(24, 0, 0, 0);
  auto* duration = new QSpinBox(dialog);
  duration->setObjectName("rightClickLongerClickMs");
  duration->setRange(AppCommandState::kRightClickMinMs, AppCommandState::kRightClickMaxMs);
  duration->setValue(m_State.rightClickLongerClickMs);
  durationRow->addWidget(new QLabel("Longer click duration:", dialog));
  durationRow->addWidget(duration);
  durationRow->addWidget(new QLabel("milliseconds", dialog));
  durationRow->addStretch();
  layout->addLayout(durationRow);

  auto* groups = new QVBoxLayout();
  layout->addLayout(groups);
  auto group = [&](const QString& title, const QString& sentence, const char* name, const QStringList& options, int current) {
    auto* box = new QGroupBox(title, dialog);
    box->setObjectName(name);
    auto* inner = new QVBoxLayout(box);
    inner->addWidget(new QLabel(sentence, box));
    auto* buttons = new QButtonGroup(box);
    for (int i = 0; i < options.size(); ++i) {
      auto* radio = new QRadioButton(options[i], box);
      radio->setObjectName(QString("%1_%2").arg(name).arg(i));
      radio->setChecked(i == current);
      buttons->addButton(radio, i);
      inner->addWidget(radio);
    }
    box->setStyleSheet("QGroupBox { border:1px solid palette(mid); border-radius:4px; margin-top:12px; padding:10px 8px 6px 8px; } QGroupBox::title { subcontrol-origin:margin; left:10px; font-weight:bold; }");
    groups->addWidget(box);
    return buttons;
  };
  auto* defaults = group("Default Mode", "If no objects are selected, right-click means", "rightClickDefaultMode",
                         {"Repeat Last Command", "Shortcut Menu"}, static_cast<int>(m_State.rightClickDefaultMode));
  auto* edits = group("Edit Mode", "If one or more objects are selected, right-click means", "rightClickEditMode",
                      {"Repeat Last Command", "Shortcut Menu"}, static_cast<int>(m_State.rightClickEditMode));
  auto* commands = group("Command Mode", "If a command is in progress, right-click means", "rightClickCommandMode",
                         {"ENTER", "Shortcut Menu: always enabled", "Shortcut Menu: enabled when command options are present"},
                         static_cast<int>(m_State.rightClickCommandMode));
  // The timer, not the preference, decides Default and Command Mode while it is on; greying them
  // says so rather than silently ignoring them (REQ-084 (a), REQ-201). Edit Mode stays live.
  auto syncEnabled = [=] {
    duration->setEnabled(timed->isChecked());
    defaults->button(0)->parentWidget()->setEnabled(!timed->isChecked());
    commands->button(0)->parentWidget()->setEnabled(!timed->isChecked());
  };
  connect(timed, &QCheckBox::toggled, dialog, syncEnabled);
  syncEnabled();

  auto* buttons = new QDialogButtonBox(dialog);
  auto* apply = buttons->addButton("Apply && Close", QDialogButtonBox::AcceptRole);
  apply->setObjectName("rightClickApply");
  auto* cancel = buttons->addButton("Cancel", QDialogButtonBox::RejectRole);
  cancel->setObjectName("rightClickCancel");
  auto* help = buttons->addButton("Help", QDialogButtonBox::HelpRole);
  help->setObjectName("rightClickHelp");
  layout->addWidget(buttons);
  connect(help, &QPushButton::clicked, dialog, [dialog] {
    QMessageBox::information(dialog, "Right-Click Customization",
        "Default Mode: what right-click does when nothing is selected.\n"
        "Edit Mode: what it does when objects are selected.\n"
        "Command Mode: what it does while a command is running.\n\n"
        "With time-sensitive right-click on, a quick click is ENTER and a longer click opens the "
        "shortcut menu; Default and Command Mode are then decided by the timer.");
  });
  connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
  connect(apply, &QPushButton::clicked, dialog, [this, dialog, timed, duration, defaults, edits, commands] {
    auto& st = m_State;
    const auto before = std::tuple(st.rightClickTimeSensitive, st.rightClickLongerClickMs, st.rightClickDefaultMode,
                                   st.rightClickEditMode, st.rightClickCommandMode);
    st.rightClickTimeSensitive = timed->isChecked();
    st.rightClickLongerClickMs = duration->value();
    st.rightClickDefaultMode = static_cast<DM>(defaults->checkedId());
    st.rightClickEditMode = static_cast<EM>(edits->checkedId());
    st.rightClickCommandMode = static_cast<CM>(commands->checkedId());
    if (SaveUserStartupPrefs(st)) {
      m_Log.push_back("Right-click customization saved (gosurvey-user.json).");
      dialog->accept();
      Refresh();
      return;
    }
    // A failed write must not leave behaviour that will not survive a restart.
    std::tie(st.rightClickTimeSensitive, st.rightClickLongerClickMs, st.rightClickDefaultMode, st.rightClickEditMode,
             st.rightClickCommandMode) = before;
    m_Log.push_back("Error: failed to write gosurvey-user.json (check directory permissions).");
    QMessageBox::warning(dialog, "Right-Click Customization", "Your right-click settings could not be saved. Nothing was changed.");
  });
  dialog->show();
}

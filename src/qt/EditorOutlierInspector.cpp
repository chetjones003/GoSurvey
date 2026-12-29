// FINDOUTLIERS' Drawing Outliers dock: groups candidates by type and layer, frames them in the drawing,
// and returns to the previous view (issue #1849).
#include "EditorViewport.hpp"
#include "EditorWindow.hpp"

#include <GoSurvey/Qt/EditorToolspace.hpp>

#include <QAbstractItemView>
#include <QDockWidget>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSplitter>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace {
QString OutlierText(const std::string& text) { return QString::fromUtf8(text.c_str()); }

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
}  // namespace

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
  const QString unit = QString::fromUtf8(CadDrawingInsUnitsAbbrev(m_State.drawing.drawingInsUnits));
  const QString unitSuffix = unit.isEmpty() ? QString() : QStringLiteral(" ") + unit;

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
      layer = OutlierText(point.layer);
    } else {
      kind = OutlierEntityType(m_State, candidate.entity);
      name = QString("%1 %2").arg(kind).arg(index + 1);
      if (const auto* attrs = CadEditableAttrsForSelected(m_State, candidate.entity)) layer = OutlierText(attrs->layer);
    }
    if (layer.isEmpty()) layer = "0";
    const auto key = kind + QStringLiteral(" · ") + layer;
    auto*& group = groups[key];
    if (!group) {
      group = new QTreeWidgetItem(tree);
      group->setData(0, Qt::UserRole, key);
      group->setFont(0, bold);
    }
    const QString size = QStringLiteral("%1 × %2%3")
        .arg(number(candidate.max.x - candidate.min.x),
             number(candidate.max.y - candidate.min.y),
             unitSuffix);
    auto* item = new QTreeWidgetItem(group, {name, size});
    item->setData(0, Qt::UserRole, static_cast<int>(i));
    item->setToolTip(1, number(candidate.distance) + (unitSuffix.isEmpty() ? QStringLiteral(" units") : unitSuffix) + " from the main drawing");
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
  focus->setProperty("primaryAction", true);
  focus->setIcon(CadCommandIcon("zoom-extents.svg"));
  focus->setIconSize(QSize(15, 15));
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
        if (!point.rawDescription.empty()) lines << "" << OutlierText(point.rawDescription);
      } else if (candidate.entity.type == Type::Mesh) {
        const auto& mesh = *drawing.cadMeshes[index];
        lines << "" << QString("%1 vertices · %2 triangles").arg(mesh.vertexCount()).arg(mesh.triangleCount());
        if (!mesh.sourceName.empty()) lines << QString("Source   %1").arg(OutlierText(mesh.sourceName));
      } else {
        for (const auto& line : DescribeModelEntity(m_State, candidate.entity))
          if (line.rfind("LIST", 0) != 0) lines << "" << "LIST (local coordinates)" << OutlierText(line);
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

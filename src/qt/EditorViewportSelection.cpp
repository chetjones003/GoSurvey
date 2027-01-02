#include <GL/glew.h>
#include <GoSurvey/Core/NumFormat.hpp>
#include "EditorViewport.hpp"
#include "EditorLayerManager.hpp"
#include "QtAnnotations.hpp"
#include "QtTheme.hpp"
#include <QLabel>
#include "QtViewCube.hpp"
#include <QApplication>
#include <QCursor>
#include <QPainterPath>
#include <QGuiApplication>
#include <QTimer>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QLineF>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>
#include <QWheelEvent>
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <utility>

namespace {

/// REQ-356: keeps the grip menu out of the way. A press outside it goes to the drawing, and it closes once the
/// pointer leaves both the grip and the menu, or has been off the menu for one second. Polled rather than driven by
/// Enter/Leave: an open popup grabs the mouse, and those events do not reliably reach it.
class GripMenuDismissFilter final : public QObject {
public:
  GripMenuDismissFilter(QMenu* menu, QPoint grip, std::function<void(const QMouseEvent&)> pressOutside)
      : QObject(menu), m_Menu(menu), m_Grip(grip), m_PressOutside(std::move(pressOutside)) {
    m_Timer.setInterval(kTickMs);
    connect(&m_Timer, &QTimer::timeout, this, [this] {
      if (!m_Menu->isVisible()) return;
      const QPoint at = QCursor::pos();
      const bool over = m_Menu->geometry().adjusted(-6, -6, 6, 6).contains(at);
      m_OffMs = over ? 0 : m_OffMs + kTickMs;
      // On the way from the grip to the menu the pointer stays in the box around the two.
      const bool near = m_Menu->geometry().united(QRect(m_Grip, QSize(1, 1))).adjusted(-16, -16, 16, 16).contains(at);
      if (!near || m_OffMs >= 1000) m_Menu->close();
    });
    m_Timer.start();
    menu->setAttribute(Qt::WA_NoMouseReplay);  // the press is handed on below, once
    menu->installEventFilter(this);
  }
  bool eventFilter(QObject* watched, QEvent* event) override {
    if (watched == m_Menu && event->type() == QEvent::MouseButtonPress) {
      const auto& press = static_cast<const QMouseEvent&>(*event);
      if (!m_Menu->rect().contains(press.position().toPoint())) {
        const auto handOn = m_PressOutside;
        const std::unique_ptr<QEvent> copy(press.clone());
        m_Menu->close();
        handOn(static_cast<const QMouseEvent&>(*copy));
        return true;
      }
    }
    return QObject::eventFilter(watched, event);
  }

private:
  static constexpr int kTickMs = 50;
  QMenu* m_Menu;
  QPoint m_Grip;
  std::function<void(const QMouseEvent&)> m_PressOutside;
  QTimer m_Timer;
  int m_OffMs = 0;
};

}  // namespace

/// The grip menu (REQ-356, issue #1624) opened by hovering a selected object's grip.
void EditorViewport::ShowGripMenu() {
  const int entityIndex = m_State.gripMenuHoverEntityIndex;
  const int which = m_State.gripMenuHoverWhich;
  if (entityIndex < 0 || which < 0 || m_State.active != AppCommandState::Kind::None ||
      m_State.selection.empty() || m_State.selBoxWaitingSecond || !m_PointerInside) return;
  const std::uint64_t projectUid = m_State.activeDrawingIdx > 0 &&
      m_State.activeDrawingIdx < static_cast<int>(m_State.drawingTabs.size())
      ? m_State.drawingTabs[static_cast<size_t>(m_State.activeDrawingIdx)].projectUid : 0u;
  const bool readOnly = projectUid && std::any_of(m_State.openProjects.begin(), m_State.openProjects.end(),
      [projectUid](const auto& project) { return project.uid == projectUid && project.readOnly; });
  if (readOnly) return;
  const auto type = m_GripMenuType;
  const double gx = m_GripMenuPoint.x, gy = m_GripMenuPoint.y;
  m_State.gripMenuPendingEntityIndex = entityIndex;
  m_State.gripMenuPendingWhich = which;
  auto* menu = new QMenu(this);
  menu->setAttribute(Qt::WA_DeleteOnClose);
  // Issue #1624: AutoCAD's multifunction grip options. A polyline vertex stretches, adds or removes a
  // vertex; a segment midpoint stretches its edge (or arc) or adds a vertex there.
  const bool polyline = type == SelectedEntity::Type::Polyline;
  const bool polyVertex = polyline && which < kPolyBulgeGripBase;
  QAction* stretch = menu->addAction(polyVertex ? "Stretch Vertex" : "Stretch");
  QAction* lengthen = type == SelectedEntity::Type::LineSeg ? menu->addAction("Lengthen") : nullptr;
  QAction* addVertex = polyline ? menu->addAction("Add Vertex") : nullptr;
  QAction* removeVertex = polyVertex ? menu->addAction("Remove Vertex") : nullptr;
  const auto vertexEdit = [this, entityIndex, which](bool add) {
    const bool done = add ? CadGripMenuAddPolylineVertex(m_State, entityIndex, which, &m_Log)
                          : CadGripMenuRemovePolylineVertex(m_State, entityIndex, which, &m_Log);
    if (done) m_GripMovedWithButton = false;
    if (changed) changed();
    update();
  };
  if (addVertex) connect(addVertex, &QAction::triggered, this, [vertexEdit] { vertexEdit(true); });
  if (removeVertex) connect(removeVertex, &QAction::triggered, this, [vertexEdit] { vertexEdit(false); });
  const auto arm = [this, entityIndex, type, gx, gy](bool alongLine) {
    const Camera camera = CadViewCamera(m_State);
    const double tolerance = camera.orthoHalfH * 12.f / static_cast<double>(std::max(1, height()));
    // Issue #1805: refuse up front, so a coincident grip of another (unlocked) object is not armed instead.
    if (CadEntityGripEditLocked(m_State, SelectedEntity{type, entityIndex}, &m_Log,
                                alongLine ? "Lengthen" : "Stretch")) {
      if (changed) changed();
      return;
    }
    if (!TryBeginEntityGripAtLocal(m_State, gx, gy, tolerance, &m_Log) ||
        m_State.entityGripType != type ||
        m_State.entityGripEntityIndex != entityIndex) return;
    m_State.entityGripLengthenMode = alongLine;
    if (alongLine) {
      const CadLineRecord seg = m_State.drawing.line(static_cast<size_t>(entityIndex));
      const bool startGrip = m_State.entityGripWhich == 0;
      const double dx = startGrip ? seg.x0 - seg.x1 : seg.x1 - seg.x0;
      const double dy = startGrip ? seg.y0 - seg.y1 : seg.y1 - seg.y0;
      const double length = std::hypot(dx, dy);
      if (length > 1e-8) {
        m_State.entityGripLengthenDirX = dx / length;
        m_State.entityGripLengthenDirY = dy / length;
      }
    }
    m_GripMovedWithButton = false;
    if (changed) changed();
    update();
  };
  if (lengthen) connect(lengthen, &QAction::triggered, this, [arm] { arm(true); });
  connect(stretch, &QAction::triggered, this, [arm] { arm(false); });
  connect(menu, &QMenu::aboutToHide, this, [this] {
    m_State.gripMenuPendingEntityIndex = -1;
    m_State.gripMenuPendingWhich = -1;
    // The popup swallowed every move while it was open, so the crosshair still sits on the grip.
    // Once it is gone, put the crosshair where the pointer actually is.
    QTimer::singleShot(0, this, [this] {
      const QPoint global = QCursor::pos();
      const QPointF local = mapFromGlobal(global);
      if (!rect().contains(local.toPoint())) return;
      QMouseEvent move(QEvent::MouseMove, local, QPointF(global), Qt::NoButton,
                       QGuiApplication::mouseButtons(), QGuiApplication::keyboardModifiers());
      mouseMoveEvent(&move);
    });
  });
  // Beside the grip, never over it: the grip stays there to be clicked and dragged.
  double sx = 0.0, sy = 0.0;
  CadViewCamera(m_State).WorldToScreen(m_GripMenuPoint.x, m_GripMenuPoint.y, m_GripMenuPoint.z, width(), height(), &sx, &sy);
  const QPoint grip = mapToGlobal(QPointF(sx, sy)).toPoint();
  constexpr int kGapPx = 16;
  const QSize size = menu->sizeHint();
  const QRect area = screen() ? screen()->availableGeometry() : QRect(grip, size * 4);
  QPoint at = grip + QPoint(kGapPx, kGapPx);
  if (at.x() + size.width() > area.right()) at.setX(grip.x() - kGapPx - size.width());
  if (at.y() + size.height() > area.bottom()) at.setY(grip.y() - kGapPx - size.height());
  new GripMenuDismissFilter(menu, grip, [this](const QMouseEvent& press) { PressThroughGripMenu(press); });
  menu->popup(at);
}

/// A press beside the open grip menu, given to the drawing as if the menu had not been there: on the grip it grabs it.
void EditorViewport::PressThroughGripMenu(const QMouseEvent& press) {
  const QPointF local = mapFromGlobal(press.globalPosition());
  if (!rect().contains(local.toPoint())) return;
  m_PointerInside = true;
  QMouseEvent own(QEvent::MouseButtonPress, local, press.globalPosition(), press.button(), press.buttons(),
                  press.modifiers());
  own.setTimestamp(press.timestamp());
  mousePressEvent(&own);
}

/// Issue #1814: the padlock drawn in place of the grips of a selected object on a locked layer, centred on
/// (x, y). Amber with a dark outline so it reads on both the dark and the light canvas.
void EditorViewport::PaintLockedObjectBadge(QPainter& painter, double x, double y) {
  painter.save();
  painter.setRenderHint(QPainter::Antialiasing, true);
  const QColor outline("#213b50");
  const QRectF body(x - 6.0, y - 2.0, 12.0, 9.0);
  QPainterPath shackle;
  shackle.moveTo(x - 3.5, body.top());
  shackle.lineTo(x - 3.5, y - 5.0);
  shackle.arcTo(QRectF(x - 3.5, y - 8.5, 7.0, 7.0), 180.0, -180.0);
  shackle.lineTo(x + 3.5, body.top());
  painter.setBrush(Qt::NoBrush);
  painter.setPen(QPen(outline, 4.0, Qt::SolidLine, Qt::RoundCap));
  painter.drawPath(shackle);
  painter.setPen(QPen(QColor("#f5b942"), 2.0, Qt::SolidLine, Qt::RoundCap));
  painter.drawPath(shackle);
  painter.setPen(QPen(outline, 1.25));
  painter.setBrush(QColor("#f5b942"));
  painter.drawRoundedRect(body, 1.5, 1.5);
  painter.setPen(Qt::NoPen);
  painter.setBrush(outline);
  painter.drawEllipse(QPointF(x, y + 1.8), 1.3, 1.3);
  painter.drawRect(QRectF(x - 0.6, y + 2.2, 1.2, 2.6));
  painter.restore();
}

std::optional<EditorViewport::SurveyPointGrip> EditorViewport::SurveyPointGripAt(int pointIndex) const {
  if (pointIndex < 0 || static_cast<size_t>(pointIndex) >= m_State.drawing.surveyPoints.size()) return std::nullopt;
  const auto& drawing = m_State.drawing;
  const auto& point = drawing.surveyPoints[static_cast<size_t>(pointIndex)];
  const auto* layer = FindDrawingLayerRowCi(m_State, point.layer);
  if (layer && (!layer->on || layer->frozen)) return std::nullopt;
  const Camera camera = CadViewCamera(m_State);
  const auto project = [&](double x, double y, double z) {
    double sx = 0, sy = 0;
    camera.WorldToScreen(x, y, z, width(), height(), &sx, &sy);
    return QPointF(sx, sy);
  };
  SurveyPointGrip grip{-1, project(point.easting, point.northing, point.elevation), {},
                       !layer || !layer->locked};
  const CadSnap::GripSnapView view{camera, width(), height(), 0, 0};
  if (const auto label = CadSnap::SurveyLabelGripPosition(m_State, pointIndex, view, &grip.labelIndex))
    grip.label = project(label->x, label->y, label->z);
  else
    grip.labelIndex = -1;
  return grip;
}

void EditorViewport::PaintSurveyPointGrips(QPainter& painter) const {
  if (m_State.active != AppCommandState::Kind::None || m_State.mtextRichEditorOpen) return;
  painter.save();
  painter.setPen(QPen(QColor("#213b50"), 1));
  painter.setBrush(QColor("#63d6f6"));
  for (int index : m_State.selectedSurveyPointIndices) {
    const auto grip = SurveyPointGripAt(index);
    if (!grip) continue;
    const auto& point = m_State.drawing.surveyPoints[static_cast<size_t>(index)];
    const auto* drag = m_SurveyPointGripDrag && m_SurveyPointGripDrag->drawingIndex == m_State.activeDrawingIdx &&
        m_SurveyPointGripDrag->pointId == point.id ? &*m_SurveyPointGripDrag : nullptr;
    QPointF offset;
    if (drag) {
      double x = 0, y = 0;
      CadViewCamera(m_State).WorldToScreen(point.easting + drag->delta.x, point.northing + drag->delta.y,
          point.elevation, width(), height(), &x, &y);
      offset = QPointF(x, y) - grip->marker;
    }
    if (grip->canMovePoint) {
      const QPointF at = grip->marker + (drag && !drag->labelOnly ? offset : QPointF());
      painter.drawPolygon(QPolygonF{at + QPointF(0, -6), at + QPointF(6, 0),
                                    at + QPointF(0, 6), at + QPointF(-6, 0)});
    }
    if (grip->labelIndex >= 0) {
      QPointF at = grip->label + offset;
      if (drag && drag->labelOnly && (m_Snap.valid || drag->delta.x || drag->delta.y)) {
        double x = 0, y = 0;
        CadViewCamera(m_State).WorldToScreen(drag->anchor.x + drag->delta.x, drag->anchor.y + drag->delta.y,
            drag->anchor.z, width(), height(), &x, &y);
        at = QPointF(x, y);
      }
      painter.drawRect(QRectF(at - QPointF(4, 4), QSizeF(8, 8)));
    }
  }
  painter.restore();
}

bool EditorViewport::StartSurveyPointGrip(QPointF screen) {
  if (ActiveProjectPointsReadOnly(m_State)) return false;
  double nearest = 7;
  int picked = -1;
  bool labelOnly = false;
  for (int index : m_State.selectedSurveyPointIndices) {
    const auto grip = SurveyPointGripAt(index);
    if (!grip) continue;
    const double markerDistance = QLineF(grip->marker, screen).length();
    const double labelDistance = QLineF(grip->label, screen).length();
    if (grip->canMovePoint && markerDistance <= nearest) {
      nearest = markerDistance;
      picked = index;
      labelOnly = false;
    }
    if (grip->labelIndex >= 0 && labelDistance <= nearest) {
      nearest = labelDistance;
      picked = index;
      labelOnly = true;
    }
  }
  if (picked < 0) return false;
  const auto& point = m_State.drawing.surveyPoints[static_cast<size_t>(picked)];
  const Camera camera = CadViewCamera(m_State);
  const auto ray = camera.ScreenRay(screen.x(), screen.y(), width(), height());
  const ray3d::Plane plane{{0, 0, point.elevation}, {0, 0, 1}};
  ray3d::Vec3 start, anchor{point.easting, point.northing, point.elevation};
  if (!ray3d::RayPlaneIntersect(ray, plane, &start)) return false;
  if (labelOnly) {
    const auto& label = m_State.drawing.cadAnnotations[static_cast<size_t>(SurveyPointGripAt(picked)->labelIndex)];
    anchor = {label.boxMinX, .5 * (label.boxMinY + label.boxMaxY), label.insZ};
  }
  m_SurveyPointGripDrag = SurveyPointGripDrag{m_State.activeDrawingIdx, point.id, labelOnly, screen, start, anchor, {}};
  update();
  return true;
}

void EditorViewport::UpdateSurveyPointGrip(QPointF screen) {
  auto& drag = *m_SurveyPointGripDrag;
  ray3d::Vec3 current;
  const auto ray = CadViewCamera(m_State).ScreenRay(screen.x(), screen.y(), width(), height());
  if (ray3d::RayPlaneIntersect(ray, {drag.start, {0, 0, 1}}, &current)) {
    drag.delta = ray3d::Sub(current, drag.start);
    CadSnap::SnapExclude exclude;
    const int pointIndex = SurveyPointIndexForId(m_State, drag.pointId);
    exclude.surveyPointIndex = pointIndex;
    if (const auto grip = SurveyPointGripAt(pointIndex); grip && grip->labelIndex >= 0) {
      exclude.valid = true;
      exclude.type = SelectedEntity::Type::Annotation;
      exclude.index = grip->labelIndex;
    }
    ray3d::Vec3 snapOrigin = current;
    WorldPoint(screen, snapOrigin);  // Use the same cursor plane as the other grips for snap candidates.
    m_Snap = FindGripMoveSnap(screen, snapOrigin, exclude);
    m_Cursor = m_Snap.valid ? ray3d::Vec3{m_Snap.x, m_Snap.y, m_Snap.z} : snapOrigin;
    if (m_Snap.valid) {
      drag.delta.x = m_Snap.x - drag.anchor.x;
      drag.delta.y = m_Snap.y - drag.anchor.y;
    } else if (m_State.orthoMode || m_State.polarMode) {
      double x = drag.anchor.x + drag.delta.x, y = drag.anchor.y + drag.delta.y;
      ApplyOrthoConstrainFromAnchor(m_State, drag.anchor.x, drag.anchor.y, &x, &y, m_State.orthoMode);
      drag.delta.x = x - drag.anchor.x;
      drag.delta.y = y - drag.anchor.y;
    }
  } else {
    m_Snap = {};
    m_Tracking = {};
  }
  update();
}

CadSnap::Hit EditorViewport::FindGripMoveSnap(QPointF screen, const ray3d::Vec3& raw, CadSnap::SnapExclude exclude) {
  const Camera camera = CadViewCamera(m_State);
  const auto ray = camera.ScreenRay(screen.x(), screen.y(), width(), height());
  const auto overrideKind = static_cast<CadSnap::Kind>(m_State.objectSnapKindOverrideKind);
  const auto* onlyKind = m_State.objectSnapKindOverrideValid ? &overrideKind : nullptr;
  const double pixel = camera.orthoHalfH / static_cast<double>(std::max(1, height()));
  auto hit = CadSnap::FindBest(raw.x, raw.y, m_State, true, pixel * 16.0, exclude, &ray, onlyKind);
  const CadSnap::GripSnapView view{camera, width(), height(), screen.x(), screen.y()};
  const auto grip = CadSnap::FindGripSnap(raw.x, raw.y, m_State, pixel * m_State.objectSnapAperturePx, exclude, &view);
  if (grip.valid && (!hit.valid || CadSnap::Priority(grip.kind) > CadSnap::Priority(hit.kind))) hit = grip;
  return hit;
}

void EditorViewport::UpdateTextMoveGrip(QPointF screen) {
  m_Last = screen;
  m_Snap = {};
  m_Tracking = {};
  if (WorldPoint(screen, m_Cursor) || ViewPoint(screen, m_Cursor)) {
    m_Snap = FindGripMoveSnap(screen, m_Cursor,
        {true, SelectedEntity::Type::Annotation, m_State.mtextGripAnnotationIndex});
    if (m_Snap.valid) m_Cursor = {m_Snap.x, m_Snap.y, m_Snap.z};
    DragAnnotationGrip(false);
  }
}

void EditorViewport::FinishSurveyPointGrip() {
  const auto drag = *m_SurveyPointGripDrag;
  m_SurveyPointGripDrag.reset();
  if (m_Snap.valid) m_State.objectSnapKindOverrideValid = false;
  m_Snap = {};
  m_Tracking = {};
  update();
  if (drag.drawingIndex != m_State.activeDrawingIdx || m_State.active != AppCommandState::Kind::None ||
      ActiveProjectPointsReadOnly(m_State) ||
      (!drag.delta.x && !drag.delta.y)) return;
  const int index = SurveyPointIndexForId(m_State, drag.pointId);
  const auto& selection = m_State.selectedSurveyPointIndices;
  if (std::find(selection.begin(), selection.end(), index) == selection.end()) return;
  const auto grip = SurveyPointGripAt(index);
  if (!grip || (drag.labelOnly ? grip->labelIndex < 0 : !grip->canMovePoint)) return;
  PushUndoSnapshot(m_State, drag.labelOnly ? "Move survey point label" : "Move survey point");
  auto& point = m_State.drawing.surveyPoints[static_cast<size_t>(index)];
  if (drag.labelOnly) {
    auto& label = m_State.drawing.cadAnnotations[static_cast<size_t>(grip->labelIndex)];
    label.surveyLabelUserOffsetEast = drag.anchor.x + drag.delta.x - point.easting;
    label.surveyLabelUserOffsetNorth = drag.anchor.y + drag.delta.y - point.northing;
    label.surveyLabelHasUserOffset = true;
  } else {
    point.easting += drag.delta.x;
    point.northing += drag.delta.y;
  }
  RepositionSurveyLabelMtextForPoint(m_State, static_cast<size_t>(index));
  BumpCadGpuCache(m_State);
  if (changed) changed();
}

void EditorViewport::CancelSelectionBox() {
  if (m_HasSelectionBoxSnapshot) {
    m_State.selection = m_SelectionBeforeBox;
    m_State.selectedSurveyPointIndices = m_SurveySelectionBeforeBox;
  }
  m_HasSelectionBoxSnapshot = false;
  m_SelectionBeforeBox.clear();
  m_SurveySelectionBeforeBox.clear();
  m_State.selBoxWaitingSecond = false;
  m_State.selBoxPreview.clear();
  m_State.selBoxLasso.clear();
  m_LeftDragSelection = false;
  if (changed) changed();
  update();
}

// Escape or right-click during a grip drag puts the object back exactly as it was. Returns whether a grip
// edit was in progress, so the caller can stop there rather than also cancelling the command.
bool EditorViewport::CancelGripEdit() {
  if (m_SurveyPointGripDrag) {
    m_SurveyPointGripDrag.reset();
    m_Snap = {};
    m_Tracking = {};
    update();
    return true;
  }
  if (m_State.alignLabelDragActive) {  // REQ-492.5: put a dragged station label back where it was
    std::vector<std::string> cancelLog;
    FinishAlignmentLabelDrag(m_State, false, cancelLog);
    return true;
  }
  if (m_State.entityGripMoveActive) {
    RestoreEntityGripOriginal(m_State);
    ClearEntityGripInteraction(m_State);
  } else if (m_State.mtextGripMoveActive) {
    AbortMtextGripInteraction(m_State);
  } else if (m_State.dimGripMoveActive) {
    RestoreDimGripOriginal(m_State);
    ClearDimGripInteraction(m_State);
  } else {
    return false;
  }
  m_GripMovedWithButton = false;
  BumpCadGpuCache(m_State);
  return true;
}

// The cursor in the annotation's own plane (issue #1700): the snapped point dropped onto it, else where the
// line of sight meets it. The plan cursor for one in plan seen in plan, and for a box gripped on the datum.
// False when its plane is seen edge-on.
bool EditorViewport::AnnotationGripCursor(const CadAnnotation& ann, double* x, double* y) const {
  *x = m_Cursor.x;
  *y = m_Cursor.y;
  const bool datumBox = ann.kind != CadAnnotation::Kind::Text && !CadMtextHasFrameGrips(ann) && ann.kind != CadAnnotation::Kind::DimAligned &&
      ann.kind != CadAnnotation::Kind::DimLinear;
  if (!CadAnnotationTilted(ann) && (datumBox || CadViewIsPlan(m_State))) return true;
  const Camera camera = CadViewCamera(m_State);
  if (!CadAnnotationRayInPlane(ann, camera.ScreenRay(m_Last.x(), m_Last.y(),
          width(), height()), x, y))
    return false;  // edge-on, snapped or not
  if (m_Snap.valid) {
    const ucs::Point2D q = CadAnnotationLocalToPlane(ann, m_Cursor);
    *x = q.x;
    *y = q.y;
  }
  return true;
}

// Moves the MTEXT or dimension grip being dragged to the cursor.
void EditorViewport::DragAnnotationGrip(bool leftHeld) {
  if (m_State.mtextGripMoveActive && m_State.mtextGripAnnotationIndex >= 0 &&
      static_cast<std::size_t>(m_State.mtextGripAnnotationIndex) < m_State.drawing.cadAnnotations.size()) {
    CadAnnotation& ann = m_State.drawing.cadAnnotations[static_cast<std::size_t>(m_State.mtextGripAnnotationIndex)];
    if (leftHeld) m_GripMovedWithButton = true;
    double gripX = m_Cursor.x, gripY = m_Cursor.y;
    if (!AnnotationGripCursor(ann, &gripX, &gripY)) {  // its plane went edge-on: hold it where it is
      return;
    }
    if (m_State.mtextGripCorner == 4) {
      const double anchorX = m_State.mtextGripFixedCornerX, anchorY = m_State.mtextGripFixedCornerY;
      const double downX = m_State.mtextGripDownWorldX, downY = m_State.mtextGripDownWorldY;
      if (m_Snap.valid) {
        gripX += downX - anchorX;
        gripY += downY - anchorY;
      } else if (!CadAnnotationTilted(ann) && (m_State.orthoMode || m_State.polarMode)) {
        double x = gripX - downX + anchorX;
        double y = gripY - downY + anchorY;
        ApplyOrthoConstrainFromAnchor(m_State, anchorX, anchorY, &x, &y, m_State.orthoMode);
        gripX = x - anchorX + downX;
        gripY = y - anchorY + downY;
      }
    }
    if (ann.kind == CadAnnotation::Kind::Text) {
      ann.insX = m_State.mtextGripFixedCornerX + static_cast<double>(gripX - m_State.mtextGripDownWorldX);
      ann.insY = m_State.mtextGripFixedCornerY + static_cast<double>(gripY - m_State.mtextGripDownWorldY);
      BumpCadGpuCache(m_State);
      return;
    }
    if (ann.kind == CadAnnotation::Kind::Mtext && ann.surveyPointLabelForId < 0) {
      // Issue #1667: move by the insertion grip, resize in the text's own frame by a corner.
      if (m_State.mtextGripCorner == 4) {
        const double dx = static_cast<double>(gripX) - m_State.mtextGripDownWorldX;
        const double dy = static_cast<double>(gripY) - m_State.mtextGripDownWorldY;
        ann.boxMinX = m_State.mtextGripOrigBoxMinX + dx; ann.boxMaxX = m_State.mtextGripOrigBoxMaxX + dx;
        ann.boxMinY = m_State.mtextGripOrigBoxMinY + dy; ann.boxMaxY = m_State.mtextGripOrigBoxMaxY + dy;
        CadMtextSyncInsertion(ann);
      } else {
        CadMtextResizeFromGrip(ann, CadMtextModelDisplayFactor(m_State, ann), m_State.mtextGripFixedCornerX,
                               m_State.mtextGripFixedCornerY, gripX,
                               static_cast<double>(gripY));
        CadMtextFitHeight(m_State, ann);  // the corner sets the wrap width; the height follows the text
      }
      BumpCadGpuCache(m_State);
    } else if (m_State.mtextGripCorner == 4 && ann.surveyPointLabelForId >= 0) {
      const double dx = static_cast<double>(gripX) - m_State.mtextGripDownWorldX;
      const double dy = static_cast<double>(gripY) - m_State.mtextGripDownWorldY;
      ann.boxMinX = m_State.mtextGripOrigBoxMinX + dx; ann.boxMaxX = m_State.mtextGripOrigBoxMaxX + dx;
      ann.boxMinY = m_State.mtextGripOrigBoxMinY + dy; ann.boxMaxY = m_State.mtextGripOrigBoxMaxY + dy;
    } else {
      ann.boxMinX = std::min(m_State.mtextGripFixedCornerX, gripX);
      ann.boxMaxX = std::max(m_State.mtextGripFixedCornerX, gripX);
      ann.boxMinY = std::min(m_State.mtextGripFixedCornerY, gripY);
      ann.boxMaxY = std::max(m_State.mtextGripFixedCornerY, gripY);
    }
    if (!(ann.kind == CadAnnotation::Kind::Mtext && ann.surveyPointLabelForId < 0)) {
      ann.insX = ann.boxMinX; ann.insY = ann.boxMinY; BumpCadGpuCache(m_State);
    }
  }
  if (m_State.dimGripMoveActive && m_State.dimGripAnnotationIndex >= 0 &&
      static_cast<std::size_t>(m_State.dimGripAnnotationIndex) < m_State.drawing.cadAnnotations.size()) {
    const CadAnnotation& ann = m_State.drawing.cadAnnotations[static_cast<std::size_t>(m_State.dimGripAnnotationIndex)];
    if (leftHeld) m_GripMovedWithButton = true;
    double gripX = m_Cursor.x, gripY = m_Cursor.y;
    if (!AnnotationGripCursor(ann, &gripX, &gripY)) {  // its plane went edge-on: hold it where it is
      return;
    }
    ApplyDimGripPoint(m_State, gripX, gripY);
    BumpCadGpuCache(m_State);
  }
}

void EditorViewport::ClearTransientInput() {
  m_Snap = {};
  m_Tracking = {};
  m_TrackHint = {};
  m_TrackPoints.clear();  // a cancelled or changed command takes its tracking points with it
  m_TrackDwellTimer.stop();
  m_TrackDwellArmed = false;
  m_TrackDwellDone = false;
  m_State.viewportSnapPickValid = false;
  m_State.resolvedPointZValid = false;
}

double EditorViewport::LeftHeldMs(const QMouseEvent& event) const {
  return event.timestamp() > m_LeftPressTime ? static_cast<double>(event.timestamp() - m_LeftPressTime) : 0.0;
}

bool EditorViewport::PressWasDrag(const QMouseEvent& event) const {
  return IsDrag(QLineF(event.position(), m_SelectionPress).length(), LeftHeldMs(event));
}

void EditorViewport::SubmitSelectionBox(const ray3d::Vec3& corner, QPointF at, Qt::KeyboardModifiers modifiers) {
  const auto ray = CadViewCamera(m_State).ScreenRay(at.x(), at.y(), width(), height());
  SubmitViewportPick(m_State, corner.x, corner.y, m_Log, modifiers & Qt::ShiftModifier, SelectionBoxIsWindow(at.x()),
      CadViewIsPlan(m_State) ? nullptr : &ray);
  m_HasSelectionBoxSnapshot = false;
  m_SelectionBeforeBox.clear();
  m_SurveySelectionBeforeBox.clear();
}

void EditorViewport::ExtendDragPath(QPointF point) {
  constexpr double kStepPx = 3.0;
  m_DragReach = std::max(m_DragReach, QLineF(point, m_SelectionPress).length());
  if (!m_DragPath.empty() && QLineF(point, m_DragPathEnd).length() < kStepPx) return;
  ray3d::Vec3 place;
  if (!WorldPoint(point, place) && !ViewPoint(point, place)) return;
  m_DragPath.push_back(place);
  m_DragPathEnd = point;
  if (m_State.selBoxWaitingSecond && !m_State.selBoxLasso.empty()) m_State.selBoxLasso.push_back(place);
}

void EditorViewport::TryStartLasso(double heldMs) {
  if (!LassoPending()) return;
  // A click made in passing is over sooner than this, and should not flash an outline.
  constexpr double kShowAfterMs = 150.0;
  // The farthest the pointer went, not where it is: a loop comes back round to where it began.
  if (heldMs >= kShowAfterMs && IsDrag(m_DragReach, std::numeric_limits<double>::infinity())) m_DragShown = true;
  if (!IsDrag(m_DragReach, heldMs)) return;
  if (m_PendingIdleSelectionClick) TurnPendingClickIntoBox();
  if (m_State.selBoxWaitingSecond) m_State.selBoxLasso = m_DragPath;
}

bool EditorViewport::LassoPending() const {
  // ZOOM Window and STRETCH work on the rectangle itself, so theirs stays one.
  return (m_PendingIdleSelectionClick || (m_LeftDragSelection && m_State.selBoxWaitingSecond)) &&
         m_State.selBoxLasso.empty() && m_State.active != AppCommandState::Kind::Stretch &&
         !stepengine::ActiveIsZoomRegionBox(m_State);
}

void EditorViewport::PaintSelectionBox(QPainter& painter) {
  const bool pending = LassoPending();
  if (pending ? !m_DragShown : !m_State.selBoxWaitingSecond) return;
  SyncSelectionBoxAnchor();
  const bool window = SelectionBoxIsWindow(m_Last.x());
  const QColor color = window ? QColor(70, 140, 220) : QColor(65, 190, 125);
  painter.setPen(QPen(color, 1, window ? Qt::SolidLine : Qt::DashLine));
  const QBrush fill(QColor(color.red(), color.green(), color.blue(), 35));
  const std::vector<ray3d::Vec3>& path = pending ? m_DragPath : m_State.selBoxLasso;
  if (path.empty()) {
    painter.setBrush(fill);
    painter.drawRect(QRectF(QPointF(m_State.selBoxAnchorScreenX, m_State.selBoxAnchorScreenY), m_Last).normalized());
    return;
  }
  QPolygonF lasso;
  const Camera camera = CadViewCamera(m_State);
  for (const ray3d::Vec3& p : path) {
    double x = 0.0, y = 0.0;
    camera.WorldToScreen(p.x, p.y, p.z, width(), height(), &x, &y);
    lasso << QPointF(x, y);
  }
  lasso << m_Last;
  // It fills once letting go selects; until then letting go leaves a box open, or picks the object pressed.
  painter.setBrush(pending ? QBrush(Qt::NoBrush) : fill);
  painter.drawPolygon(lasso, Qt::WindingFill);
}

bool EditorViewport::SelectionBoxIsWindow(double x) const {
  const std::vector<ray3d::Vec3>& path = LassoPending() ? m_DragPath : m_State.selBoxLasso;
  if (path.empty()) return x >= m_State.selBoxAnchorScreenX;
  // A lasso comes back round to where it began, so its direction is the side it reached farthest on.
  const Camera camera = CadViewCamera(m_State);
  double start = 0.0, sy = 0.0;
  camera.WorldToScreen(path[0].x, path[0].y, path[0].z, width(), height(), &start, &sy);
  double right = x - start, left = start - x;
  for (const ray3d::Vec3& p : path) {
    double sx = 0.0;
    camera.WorldToScreen(p.x, p.y, p.z, width(), height(), &sx, &sy);
    right = std::max(right, sx - start);
    left = std::max(left, start - sx);
  }
  return right >= left;
}

void EditorViewport::RefreshSelectionBoxPreview() {
  if (!m_State.selBoxWaitingSecond || !InModel()) return;
  if (LassoPending()) {  // letting go now selects nothing, so nothing lights up
    m_State.selBoxPreview.clear();
    m_State.selBoxPreviewKeyValid = false;
    return;
  }
  const Camera camera = CadViewCamera(m_State);
  UpdateSelectionBoxPreview(m_State, m_Cursor.x, m_Cursor.y, SelectionBoxIsWindow(m_Last.x()),
      CadViewIsPlan(m_State) ? nullptr : &camera, width(), height());
}

void EditorViewport::TurnPendingClickIntoBox() {
  ray3d::Vec3 corner;
  if (!WorldPoint(m_SelectionPress, corner) && !ViewPoint(m_SelectionPress, corner)) return;
  m_PendingIdleSelectionClick = false;
  m_PendingIdlePick = {};
  m_SelectionBeforeBox = std::move(m_SelectionBeforePendingClick);
  m_SurveySelectionBeforeBox = std::move(m_SurveySelectionBeforePendingClick);
  m_SelectionBeforePendingClick.clear();
  m_SurveySelectionBeforePendingClick.clear();
  m_SubObjectSelectionBeforePendingClick.clear();
  m_HasSelectionBoxSnapshot = true;
  m_State.uiCursorWorldZ = corner.z;
  BeginSelectionBoxCorner(m_State, corner.x, corner.y, m_SelectionPress.x(), m_SelectionPress.y());
  m_LeftDragSelection = true;
}

void EditorViewport::CommitPendingIdleSelectionClick(Qt::KeyboardModifiers modifiers) {
  if (!m_PendingIdleSelectionClick)
    return;
  const ViewportPickResult& hit = m_PendingIdlePick;
  if (hit.family == ViewportPickFamily::None)
    return;
  const SelectedEntity picked = hit.entity;
  if (hit.family == ViewportPickFamily::SurveyPoint && hit.surveyPointIndex >= 0 &&
      static_cast<std::size_t>(hit.surveyPointIndex) < m_State.drawing.surveyPoints.size()) {
    const int spIndex = hit.surveyPointIndex;
    if (m_State.fieldReplay.active) {
      m_State.fieldReplay.pendingJumpToPointId = m_State.drawing.surveyPoints[static_cast<std::size_t>(spIndex)].id;
    }
    if (modifiers & Qt::ShiftModifier) {
      ApplySurveyPointClickSelection(m_State, spIndex, true, &m_Log);
      SyncSurveyPointLinkedMtextSelection(m_State, spIndex);
    } else {
      ClearCadSelection(m_State);
      m_State.selectedSurveyPointIndices.clear();
      ApplySurveyPointClickSelection(m_State, spIndex, false, &m_Log);
      SyncSurveyPointLinkedMtextSelection(m_State, spIndex);
    }
  } else if (hit.family == ViewportPickFamily::Solid) {
    m_State.subObjectSelection.clear();
    const auto it = std::find_if(m_State.selection.begin(), m_State.selection.end(),
        [&](const SelectedEntity& entry) { return entry.type == hit.entity.type && entry.index == hit.entity.index; });
    if (modifiers & Qt::ShiftModifier) {
      if (it != m_State.selection.end()) m_State.selection.erase(it);
      else m_State.selection.push_back(hit.entity);
    } else {
      ClearCadSelection(m_State);
      m_State.selectedSurveyPointIndices.clear();
      m_State.selection.push_back(hit.entity);
    }
  } else if (hit.family == ViewportPickFamily::Annotation && hit.entity.index >= 0 &&
             static_cast<std::size_t>(hit.entity.index) < m_State.drawing.cadAnnotations.size()) {
    const CadAnnotation& annotation = m_State.drawing.cadAnnotations[static_cast<std::size_t>(hit.entity.index)];
    const bool linked = annotation.kind == CadAnnotation::Kind::Mtext && annotation.surveyPointLabelForId >= 0;
    if (linked && m_State.fieldReplay.active && annotation.surveyPointLabelForId > 0) {
      m_State.fieldReplay.pendingJumpToPointId = annotation.surveyPointLabelForId;
    }
    if (modifiers & Qt::ShiftModifier) {
      auto it = std::find_if(m_State.selection.begin(), m_State.selection.end(), [&](const SelectedEntity& entry) {
        return entry.type == hit.entity.type && entry.index == hit.entity.index;
      });
      if (it == m_State.selection.end()) m_State.selection.push_back(hit.entity);
      else m_State.selection.erase(it);
      if (linked) ApplyLinkedSurveyForAnnotationPick(m_State, hit.entity.index, true);
    } else {
      ClearCadSelection(m_State);
      if (linked) ApplyLinkedSurveyForAnnotationPick(m_State, hit.entity.index, false);
      else m_State.selectedSurveyPointIndices.clear();
      m_State.selection.push_back(hit.entity);
      if (linked) SyncSurveyPointLinkedMtextSelection(m_State,
          SurveyPointIndexForId(m_State, annotation.surveyPointLabelForId));
    }
  } else {
    auto it = std::find_if(m_State.selection.begin(), m_State.selection.end(),
        [&](const SelectedEntity& entry) { return entry.type == picked.type && entry.index == picked.index; });
    if (modifiers & Qt::ShiftModifier) {
      if (it != m_State.selection.end()) m_State.selection.erase(it);
      else m_State.selection.push_back(picked);
    } else {
      ClearCadSelection(m_State);
      m_State.selectedSurveyPointIndices.clear();
      m_State.selection.push_back(picked);
    }
  }
  if (changed) changed();
}

// The box's first corner is a place in the drawing: after a pan or zoom it is somewhere else on screen.
void EditorViewport::SyncSelectionBoxAnchor() {
  if (!m_State.selBoxWaitingSecond) return;
  double x = 0.0, y = 0.0;
  CadViewCamera(m_State).WorldToScreen(m_State.selBoxAnchorX, m_State.selBoxAnchorY, m_State.selBoxAnchorZ,
      width(), height(), &x, &y);
  if (!std::isfinite(x) || !std::isfinite(y)) return;
  m_State.selBoxAnchorScreenX = x;
  m_State.selBoxAnchorScreenY = y;
}
void EditorViewport::mouseReleaseEvent(QMouseEvent* event) {
  if (event->button() == Qt::LeftButton && m_PressedSetupMarker >= 0) {
    const int marker = std::exchange(m_PressedSetupMarker, -1);
    if (setupMarkerClicked && m_State.active == AppCommandState::Kind::None &&
        SetupMarkerAt(event->position()) == marker)
      setupMarkerClicked(marker);
    event->accept();
    return;
  }
  if (m_SurveyPointGripDrag && event->button() == Qt::LeftButton) {
    if (QLineF(event->position(), m_SurveyPointGripDrag->press).length() >= 3) {
      UpdateSurveyPointGrip(event->position());
      FinishSurveyPointGrip();
    }
    event->accept();
    return;
  }
  if (m_CubePressed && event->button() != Qt::MiddleButton) {  // the press was the ViewCube's
    m_CubePressed = false;
    event->accept();
    return;
  }
  if (event->button() == Qt::LeftButton && m_State.alignLabelDragActive) {  // REQ-492.5
    FinishAlignmentLabelDrag(m_State, m_GripMovedWithButton, m_Log);
    m_GripMovedWithButton = false;
    if (changed) changed();
    update();
    event->accept();
    return;
  }
  if (event->button() == Qt::LeftButton && m_GripMovedWithButton && m_State.entityGripMoveActive) {
    ClearEntityGripInteraction(m_State);
  }
  if (event->button() == Qt::LeftButton && m_GripMovedWithButton && m_State.dimGripMoveActive) ClearDimGripInteraction(m_State);
  if (event->button() == Qt::LeftButton && m_GripMovedWithButton && m_State.mtextGripMoveActive) {
    if (m_State.mtextGripCorner == 4) {
      UpdateTextMoveGrip(event->position());
      if (m_Snap.valid) m_State.objectSnapKindOverrideValid = false;
    }
    const int index = m_State.mtextGripAnnotationIndex;
    if (index >= 0 && static_cast<std::size_t>(index) < m_State.drawing.cadAnnotations.size()) {
      CadAnnotation& ann = m_State.drawing.cadAnnotations[static_cast<std::size_t>(index)];
      if (ann.surveyPointLabelForId >= 0 && m_State.mtextGripCorner == 4) {
        const int pointIndex = SurveyPointIndexForId(m_State, ann.surveyPointLabelForId);
        if (pointIndex >= 0) {
          const SurveyPoint& point = m_State.drawing.surveyPoints[static_cast<std::size_t>(pointIndex)];
          ann.surveyLabelUserOffsetEast = ann.boxMinX - point.easting;
          ann.surveyLabelUserOffsetNorth = .5 * (ann.boxMinY + ann.boxMaxY) - point.northing;
          ann.surveyLabelHasUserOffset = true;
        }
      }
    }
    ClearMtextGripInteraction(m_State);
  }
  if (event->button() == Qt::LeftButton && m_GripMovedWithButton) m_GripMovedWithButton = false;
  if (event->button() == Qt::LeftButton && m_PendingIdleSelectionClick) {
    CommitPendingIdleSelectionClick(event->modifiers());
    m_PendingIdleSelectionClick = false;
    m_SelectionBeforePendingClick.clear();
    m_SurveySelectionBeforePendingClick.clear();
    m_SubObjectSelectionBeforePendingClick.clear();
    m_PendingIdlePick = {};
  }
  // Quick TRIM: a fence dragged out from empty space ends where the button is released, however quick the drag.
  if (const auto* trim = m_State.sessionAs<stepengine::TrimSession>();
      event->button() == Qt::LeftButton && trim && trim->phase == stepengine::TrimPhase::Quick && trim->fence &&
      (event->position() - m_SelectionPress).manhattanLength() > 5.0) {
    ray3d::Vec3 point;
    if (WorldPoint(event->position(), point)) {
      SubmitViewportPick(m_State, point.x, point.y, m_Log, false, false, nullptr);
      if (changed) changed();
      update();
    }
  }
  if (event->button() == Qt::LeftButton && m_LeftDragSelection) {
    m_Last = event->position();
    ExtendDragPath(m_Last);
    TryStartLasso(LeftHeldMs(*event));
    // A click leaves the box open for its second corner; only a real drag ends it here.
    if (m_State.selBoxWaitingSecond && (!m_State.selBoxLasso.empty() || PressWasDrag(*event))) {
      ray3d::Vec3 point;
      if (WorldPoint(event->position(), point)) SubmitSelectionBox(point, event->position(), event->modifiers());
    }
    m_LeftDragSelection = false;
    RefreshSelectionBoxPreview();
  }
  if (event->button() == Qt::LeftButton) {
    const auto camera = CadViewCamera(m_State);
    const auto ray = camera.ScreenRay(event->position().x(),
        event->position().y(), width(),
        height());
    const double tol = CadSnap::WorldToleranceFromPixels(
        height(), camera.orthoHalfH, kGizmoHandleGrabPx);
    if (m_State.sectionPlaneGripDrag >= 0)
      (void)SubmitSectionPlaneClick(m_State, ray, tol, m_Log);
    // A click on a handle only takes hold of it, for a typed distance or a second click; a drag ends here.
    else if (m_State.gizmoDragActive && PressWasDrag(*event))
      (void)SubmitGizmoClick(m_State, ray, tol, m_Log);
    if (changed) changed();
    update();
  }
  if (event->button() == Qt::RightButton && m_RightPending) {
    m_RightPending = false;
    m_RightTimer.stop();
    PerformRightClick(CadRightClickHoldIsMenu(static_cast<double>(m_RightHeld.elapsed()), m_State.rightClickLongerClickMs)
                          ? RightClickAction::ShortcutMenu : RightClickAction::Enter, m_RightGlobal);
    update();
    return;
  }
  m_NavDragRecordedHistory = false;
  QOpenGLWidget::mouseReleaseEvent(event);
}

void EditorViewport::ClearObjectHoverCard() {
  m_ObjectHoverTimer.stop();
  if (m_ObjectHoverCard) m_ObjectHoverCard->hide();
}

void EditorViewport::ShowObjectHoverCard() {
  if (!m_PointerInside || !InModel() || !m_State.displayShowRolloverTooltips ||
      m_State.active != AppCommandState::Kind::None || m_State.selBoxWaitingSecond ||
      m_State.entityGripMoveActive || OverViewCube(m_Last) || childAt(m_Last.toPoint()))
    return;

  ray3d::Vec3 world;
  if (!WorldPoint(m_Last, world))
    return;
  const auto text = [](const std::string& value) { return QString::fromStdString(value); };
  const auto length = [this](double value) {
    return QString::fromStdString(FormatLinear(value, std::clamp(m_State.displayLinearPrecision, 0, 8)));
  };
  const auto valid = [](int index, std::size_t count) {
    return index >= 0 && static_cast<std::size_t>(index) < count;
  };
  const bool dark = !qApp->property("cadLightTheme").toBool();
  const QtAccent& accent = QtAccentFor(dark);
  const QString foreground = QString(QtNeutral(dark, 19));
  const QString secondary = QString::fromLatin1(accent.quiet);
  const QString divider = QString(QtNeutral(dark, 7, 3));
  QString card;
  const auto title = [&](const QString& name) {
    card += QStringLiteral("<tr><td colspan='2' style='padding-bottom:2px;'>"
                           "<span style='color:%1; font-size:13px; font-weight:700;'>%2</span></td></tr>")
                .arg(foreground, name.toHtmlEscaped());
  };
  const auto detail = [&](const QString& content) {
    card += QStringLiteral("<tr><td colspan='2' style='color:%1; font-size:11px; padding-bottom:2px;'>"
                           "%2</td></tr>").arg(secondary, content.toHtmlEscaped());
  };
  const auto rule = [&] {
    card += QStringLiteral("<tr><td colspan='2'><hr style='color:%1;'></td></tr>").arg(divider);
  };
  const auto field = [&](const QString& key, const QString& value) {
    card += QStringLiteral("<tr><td style='color:%1; font-size:11px; padding-right:9px;'>%2</td>"
                           "<td align='right' style='font-size:11px;'>%3</td></tr>")
                .arg(secondary, key.toHtmlEscaped(), value.toHtmlEscaped());
  };
  int pointIndex = m_State.viewportHoverSurveyPointIndex;
  if (pointIndex < 0) {
    if (const int badgePtId = HitTestFieldPhotoBadge(m_State, width(), height(), m_Last); badgePtId > 0)
      pointIndex = SurveyPointIndexForId(m_State, badgePtId);
  }
  if (pointIndex < 0 && m_State.viewportHoverEntityValid) {
    const auto& hit = m_State.viewportHoverEntity;
    if (hit.type == SelectedEntity::Type::Annotation && valid(hit.index, m_State.drawing.cadAnnotations.size()))
      pointIndex = SurveyPointIndexForId(m_State,
          m_State.drawing.cadAnnotations[static_cast<std::size_t>(hit.index)].surveyPointLabelForId);
  }
  if (valid(pointIndex, m_State.drawing.surveyPoints.size())) {
    const auto& point = m_State.drawing.surveyPoints[static_cast<std::size_t>(pointIndex)];
    title(tr("Survey point %1").arg(point.id));
    if (!point.rawDescription.empty()) detail(text(point.rawDescription));
    rule();
    field(tr("Elevation"), length(point.elevation));
    field(tr("Layer"), text(point.layer));
    const auto photos = FieldPhotosForPoint(m_State, point.id);
    if (!photos.empty()) {
      rule();
      const auto& firstPhoto = photos.front();
      const QString absPath = QString::fromUtf8(ResolveFieldPhotoAbsolutePath(m_State, firstPhoto).c_str());
      const QString dataUri = LoadFieldPhotoThumbnailDataUri(absPath, QSize(220, 145));
      if (!dataUri.isEmpty()) {
        card += QStringLiteral("<tr><td colspan='2' style='padding-top:4px; padding-bottom:4px;'>"
                               "<img src='%1' /></td></tr>").arg(dataUri);
      }
      QString meta = QString::fromUtf8(firstPhoto.fileName.c_str());
      if (!firstPhoto.capturedAtIso.empty()) meta += QStringLiteral("  •  %1").arg(QString::fromUtf8(firstPhoto.capturedAtIso.c_str()));
      detail(meta);
      detail(photos.size() == 1 ? tr("1 linked photo — click camera badge to view")
                                : tr("1 of %1 linked photos — click camera badge to view").arg(photos.size()));
    }
  } else if (m_State.viewportHoverEntityValid) {
    const auto& hit = m_State.viewportHoverEntity;
    if (hit.type == SelectedEntity::Type::FeatureLine) {
      const auto* line = valid(hit.index, m_State.drawing.featureLineInfo.size())
          ? &m_State.drawing.featureLineInfo[static_cast<std::size_t>(hit.index)] : nullptr;
      title(line && !line->name.empty() ? tr("Feature line - %1").arg(text(line->name)) : tr("Feature line"));
      if (line && !line->description.empty()) detail(text(line->description));
      if (valid(hit.index, m_State.drawing.featureLineAttrs.size())) {
        rule();
        field(tr("Layer"), text(m_State.drawing.featureLineAttrs[static_cast<std::size_t>(hit.index)].layer));
      }
    } else if (hit.type == SelectedEntity::Type::Alignment && valid(hit.index, m_State.drawing.alignments.size())) {
      const auto& alignment = m_State.drawing.alignments[static_cast<std::size_t>(hit.index)];
      if (!alignment.Empty()) {
        const auto stationOffset = alignment.GetStationOffset(world.x, world.y);
        title(tr("Alignment - %1").arg(text(alignment.name)));
        rule();
        field(tr("Station"), length(alignment.DisplayedStation(stationOffset.internalStation, true)));
        field(tr("Offset"), length(stationOffset.offset));
        field(tr("Layer"), text(alignment.layer));
      }
    } else {
      QString kindLabel;
      switch (hit.type) {
        case SelectedEntity::Type::LineSeg: kindLabel = tr("Line"); break;
        case SelectedEntity::Type::Polyline: kindLabel = tr("Polyline"); break;
        case SelectedEntity::Type::Circle: kindLabel = tr("Circle"); break;
        case SelectedEntity::Type::Arc: kindLabel = tr("Arc"); break;
        case SelectedEntity::Type::Ellipse: kindLabel = tr("Ellipse"); break;
        case SelectedEntity::Type::Spline: kindLabel = tr("Spline"); break;
        case SelectedEntity::Type::FilledRegion: kindLabel = tr("Hatch"); break;
        case SelectedEntity::Type::BlockRef: kindLabel = tr("Block"); break;
        case SelectedEntity::Type::Solid: kindLabel = tr("3D Solid"); break;
        case SelectedEntity::Type::Surface: kindLabel = tr("Surface"); break;
        case SelectedEntity::Type::PipeRun: kindLabel = tr("Pipe"); break;
        case SelectedEntity::Type::Annotation: kindLabel = tr("Annotation"); break;
        case SelectedEntity::Type::Multileader: kindLabel = tr("Multileader"); break;
        default: break;
      }
      if (!kindLabel.isEmpty()) {
        QString layerName;
        if (const auto* attrs = CadEditableAttrsForSelected(m_State, hit))
          layerName = text(attrs->layer);
        const QString lineHtml = layerName.isEmpty()
            ? QStringLiteral("<span style='color:%1; font-size:11.5px; font-weight:600;'>%2</span>")
                .arg(foreground, kindLabel.toHtmlEscaped())
            : QStringLiteral("<span style='color:%1; font-size:11.5px; font-weight:600;'>%2</span>"
                             "<span style='color:%3; font-size:11.5px;'> · %4</span>")
                .arg(foreground, kindLabel.toHtmlEscaped(), secondary, layerName.toHtmlEscaped());
        card += QStringLiteral("<tr><td colspan='2'>%1</td></tr>").arg(lineHtml);
      }
    }
  }
  if (card.isEmpty()) {
    std::vector<SurfaceHoverRow> surfaces;
    BuildSurfaceHoverRows(m_State, world.x, world.y, &surfaces);
    if (!surfaces.empty()) {
      card += QStringLiteral(
          "<tr><td style='color:%1; font-size:12px; padding-bottom:5px;'>%2</td>"
          "<td align='right' style='color:%1; font-size:12px; padding-bottom:5px;'>%3</td></tr>")
          .arg(secondary, tr("Surface").toHtmlEscaped(), tr("Elevation").toHtmlEscaped());
    }
    for (const auto& surface : surfaces) {
      card += QStringLiteral(
          "<tr><td style='border-top:1px solid %1; padding:6px 12px 1px 0; color:%2;"
          " font-size:14px; font-weight:600;'>%3</td>"
          "<td align='right' style='border-top:1px solid %1; padding:6px 0 1px 0; color:%2;"
          " font-family:Consolas; font-size:15px; font-weight:600;'>%4</td></tr>")
          .arg(divider, foreground, text(surface.name).toHtmlEscaped(), text(surface.elevation).toHtmlEscaped());
      detail(text(surface.style));
      detail(tr("Layer %1").arg(text(surface.layer)));
    }
  }
  if (card.isEmpty()) return;
  m_ObjectHoverCard->setStyleSheet(QtApplyTheme("QLabel { background:@n2/1@; color:@n19@; border:1px solid @n6/5@;"
        " border-radius:6px; padding:5px 9px; }", dark));
  m_ObjectHoverCard->setText(QStringLiteral("<table width='100%' cellspacing='1' cellpadding='0'>%1</table>").arg(card));
  m_ObjectHoverCard->adjustSize();
  const int gap = 15;
  const int x = m_Last.x() + gap + m_ObjectHoverCard->width() <= width()
      ? static_cast<int>(m_Last.x()) + gap : static_cast<int>(m_Last.x()) - gap - m_ObjectHoverCard->width();
  const int y = m_Last.y() + gap + m_ObjectHoverCard->height() <= height()
      ? static_cast<int>(m_Last.y()) + gap : static_cast<int>(m_Last.y()) - gap - m_ObjectHoverCard->height();
  m_ObjectHoverCard->move(std::max(0, x), std::max(0, y));
  m_ObjectHoverCard->raise();
  m_ObjectHoverCard->show();
}

void EditorViewport::RightPress(const QPoint& globalPosition) {
  const bool hasSelection = !m_State.selection.empty() || !m_State.selectedSurveyPointIndices.empty();
  if (CadRightClickIsTimed(m_State, hasSelection)) {
    // Quick click = ENTER, held past the threshold = the menu, which appears as soon as the
    // threshold passes if the button is still down.
    m_RightPending = true;
    m_RightGlobal = globalPosition;
    m_RightHeld.start();
    m_RightTimer.start(m_State.rightClickLongerClickMs);
    return;
  }
  PerformRightClick(CadClassifyRightClick(m_State, hasSelection), globalPosition);
}

void EditorViewport::RightClickAsEnter() {
  if (m_State.active != AppCommandState::Kind::None) {
    char empty[2]{};
    ProcessCommandLineSubmit(empty, sizeof(empty), m_State, m_Log);
  } else if (m_State.lastCommand != AppCommandState::Kind::None) {
    RepeatLastCommand(m_State, m_Log);
  }
}

void EditorViewport::PerformRightClick(RightClickAction action, const QPoint& globalPosition) {
  switch (action) {
  case RightClickAction::Enter: RightClickAsEnter(); break;
  case RightClickAction::RepeatLast: RepeatLastCommand(m_State, m_Log); break;
  case RightClickAction::ShortcutMenu:
    if (contextMenuRequested) contextMenuRequested(globalPosition);
    if (refreshRequested) refreshRequested();
    return;
  }
  if (changed) changed();
}

int EditorViewport::SurveyPointAt(QPointF position) const {
  const Camera camera = CadViewCamera(m_State);
  ray3d::Vec3 point;
  if (!CameraPoint(camera, position, point)) return -1;
  const auto ray = camera.ScreenRay(position.x(), position.y(),
                                    width(), height());
  const double tolerance = camera.orthoHalfH * 16.f / static_cast<double>(std::max(1, height()));
  return PickClosestSurveyPoint(m_State, point.x, point.y, tolerance,
                                CadViewIsPlan(m_State) ? nullptr : &ray, camera.orthoHalfH);
}

void EditorViewport::RecordViewHistoryForWheel() {
  const Viewport* vp = CadFloatingViewport(m_State);
  const bool vpLocked = vp != nullptr && vp->locked;
  const bool sameBurst = m_WheelHistoryTimer.isValid() && m_WheelHistoryTimer.elapsed() <= 600 &&
                         m_WheelBurstDrawingIdx == m_State.activeDrawingIdx &&
                         m_WheelBurstSpaceIndex == m_State.activeSpaceIndex &&
                         m_WheelBurstFloatingLayout == m_State.floatingViewportLayout &&
                         m_WheelBurstFloatingIndex == m_State.floatingViewportIndex &&
                         m_WheelBurstZoomLocked == m_State.viewportZoomLocked &&
                         m_WheelBurstViewportLocked == vpLocked &&
                         m_WheelBurstSerial == m_State.viewHistoryMutationSerial;
  if (!sameBurst)
    PushViewHistory(m_State);
  m_WheelBurstDrawingIdx = m_State.activeDrawingIdx;
  m_WheelBurstSpaceIndex = m_State.activeSpaceIndex;
  m_WheelBurstFloatingLayout = m_State.floatingViewportLayout;
  m_WheelBurstFloatingIndex = m_State.floatingViewportIndex;
  m_WheelBurstZoomLocked = m_State.viewportZoomLocked;
  m_WheelBurstViewportLocked = vpLocked;
  m_WheelBurstSerial = m_State.viewHistoryMutationSerial;
  m_WheelHistoryTimer.restart();
}

void EditorViewport::RecordViewHistoryForDrag() {
  if (m_NavDragRecordedHistory) return;
  PushViewHistory(m_State);
  m_NavDragRecordedHistory = true;
}

void EditorViewport::wheelEvent(QWheelEvent* event) {
  ClearObjectHoverCard();
  if (event->angleDelta().y() == 0) {
    event->accept();
    return;
  }
  ray3d::Vec3 before, after;
  const double factor = std::pow(static_cast<double>(m_State.displayWheelZoomFactor), event->angleDelta().y() / 120.0);
  if (Viewport* inside = NavigatedViewport()) {
    RecordViewHistoryForWheel();
    const bool anchor = ViewPoint(event->position(), before);
    inside->scaleModelPerPaperIn = std::clamp(inside->safeScale() / factor, 1.e-6, 1.e9);
    if (anchor && ViewPoint(event->position(), after))
      CadPanFloatingView(*inside, CadViewCamera(m_State), ray3d::Sub(before, after));
    ++m_State.cadGpuRevision;  // the drawing changed; its geometry did not
    update();
    event->accept();
    return;
  }
  CancelPanZoomAnimation(true);  // the wheel zooms from where a command's zoom was going
  RecordViewHistoryForWheel();
  const auto cameraNow = [this] { return InFloatingModelSpace(m_State) ? CadSheetCamera(m_State) : CadViewCamera(m_State); };
  const bool anchor = CameraPoint(cameraNow(), event->position(), before);
  m_State.viewportZoom = static_cast<float>(std::clamp(static_cast<double>(m_State.viewportZoom) * factor, 1.e-8, 1.e8));
  if (anchor && CameraPoint(cameraNow(), event->position(), after)) {
    m_State.viewportPanX += before.x - after.x;
    m_State.viewportPanY += before.y - after.y;
    m_State.viewportPanZ += before.z - after.z;
  }
  NoteCameraShown();  // the wheel follows the hand; only a command's jump is eased
  update();
  event->accept();
}

void EditorViewport::SetOrientation(float azimuth, float elevation) {
  const Viewport* floatingViewport = CurrentViewport(m_State);
  if (CadViewIsSheet(m_State) || (InFloatingModelSpace(m_State) && floatingViewport != nullptr && floatingViewport->locked))
    return;
  CancelPanZoomAnimation(true);
  PushViewHistory(m_State);
  m_State.viewportAzimuthDeg = azimuth;
  m_State.viewportElevationDeg = elevation;
  m_State.viewportRollDeg = 0.f;
  update();
}

void EditorViewport::SyncCameraTransition() {
  // Smoothly animate command-driven Zoom Extents / Zoom Window camera jumps without changing engine commands.
  // The wheel and a pan call NoteCameraShown, so they never reach the easing below.
  const bool sameContext = m_LastCameraValid &&
      m_LastCameraDocIdx == m_State.activeDrawingIdx &&
      m_LastCameraSpaceIdx == m_State.activeSpaceIndex;
  if (!sameContext) {
    if (m_PanZoomAnimActive) CancelPanZoomAnimation(false);
  } else if (m_State.viewportZoom > 0.f && m_LastCameraZoom > 0.0) {
    const double curZoom = static_cast<double>(m_State.viewportZoom);
    const double zoomRatio = curZoom > m_LastCameraZoom ? curZoom / m_LastCameraZoom : m_LastCameraZoom / curZoom;
    const double panDelta = std::hypot(m_State.viewportPanX - m_LastCameraPanX, m_State.viewportPanY - m_LastCameraPanY);
    const double viewSpan = 100.0 / std::max(curZoom, 1e-6);
    if (zoomRatio > 1.08 || panDelta > viewSpan * 0.08) {
      const double targetX = m_State.viewportPanX;
      const double targetY = m_State.viewportPanY;
      const double targetZ = m_State.viewportPanZ;
      const double targetZoom = curZoom;
      m_State.viewportPanX = m_LastCameraPanX;
      m_State.viewportPanY = m_LastCameraPanY;
      m_State.viewportPanZ = m_LastCameraPanZ;
      m_State.viewportZoom = static_cast<float>(m_LastCameraZoom);
      StartPanZoomAnimation(targetX, targetY, targetZ, targetZoom, 0.5);
    }
  }
  NoteCameraShown();
}

void EditorViewport::NoteCameraShown() {
  m_LastCameraValid = true;
  m_LastCameraDocIdx = m_State.activeDrawingIdx;
  m_LastCameraSpaceIdx = m_State.activeSpaceIndex;
  m_LastCameraPanX = m_State.viewportPanX;
  m_LastCameraPanY = m_State.viewportPanY;
  m_LastCameraPanZ = m_State.viewportPanZ;
  m_LastCameraZoom = static_cast<double>(m_State.viewportZoom);
}

void EditorViewport::StartViewAnimationClock() {
  m_ViewAnimClock.start();
  if (!m_ViewAnimTimer.isActive()) m_ViewAnimTimer.start();
}

void EditorViewport::StartPanZoomAnimation(double targetPanX, double targetPanY, double targetPanZ,
                                           double targetZoom, double durationSec) {
  if (!std::isfinite(targetPanX) || !std::isfinite(targetPanY) || !std::isfinite(targetPanZ) ||
      !std::isfinite(targetZoom) || targetZoom <= 0.0) return;
  m_PanZoomStartX = m_State.viewportPanX;
  m_PanZoomStartY = m_State.viewportPanY;
  m_PanZoomStartZ = m_State.viewportPanZ;
  m_PanZoomStartZoom = std::max(static_cast<double>(m_State.viewportZoom), 1e-8);
  m_PanZoomTargetX = targetPanX;
  m_PanZoomTargetY = targetPanY;
  m_PanZoomTargetZ = targetPanZ;
  m_PanZoomTargetZoom = std::clamp(targetZoom, 1e-8, 1e8);
  m_PanZoomDuration = std::max(0.05, durationSec);
  m_PanZoomElapsed = 0.0;
  m_PanZoomAnimActive = true;
  NoteCameraShown();
  StartViewAnimationClock();
}

void EditorViewport::CancelPanZoomAnimation(bool snapToTarget) {
  if (!m_PanZoomAnimActive) return;
  if (snapToTarget) {
    m_State.viewportPanX = m_PanZoomTargetX;
    m_State.viewportPanY = m_PanZoomTargetY;
    m_State.viewportPanZ = m_PanZoomTargetZ;
    m_State.viewportZoom = static_cast<float>(m_PanZoomTargetZoom);
  }
  m_PanZoomAnimActive = false;
  if (!m_State.viewAnimActive) m_ViewAnimTimer.stop();
}

void EditorViewport::StepViewAnimation() {
  if (!m_State.viewAnimActive && !m_PanZoomAnimActive) { m_ViewAnimTimer.stop(); return; }
  const double dt = std::clamp(static_cast<double>(m_ViewAnimClock.restart()) / 1000.0, 0.0, 0.1);
  if (m_State.viewAnimActive)
    CadTickViewAnimation(m_State, static_cast<float>(dt));
  if (m_PanZoomAnimActive) {
    // Validate ownership before writing camera state so external doc/space switches, drags, or zoom commands
    // that happened before this timeout are never overwritten by a stale animation.
    const bool sameContext = m_LastCameraValid &&
        m_LastCameraDocIdx == m_State.activeDrawingIdx &&
        m_LastCameraSpaceIdx == m_State.activeSpaceIndex;
    const double curZoom = static_cast<double>(m_State.viewportZoom);
    const bool cameraUnchanged =
        std::abs(m_State.viewportPanX - m_LastCameraPanX) <= 1e-9 &&
        std::abs(m_State.viewportPanY - m_LastCameraPanY) <= 1e-9 &&
        std::abs(m_State.viewportPanZ - m_LastCameraPanZ) <= 1e-9 &&
        std::abs(curZoom - m_LastCameraZoom) <= std::max(1e-7, m_LastCameraZoom * 1e-5);
    if (!sameContext || !cameraUnchanged) {
      CancelPanZoomAnimation(false);
    } else {
      m_PanZoomElapsed += dt;
      const double u = std::clamp(m_PanZoomElapsed / m_PanZoomDuration, 0.0, 1.0);
      if (u >= 1.0) {
        m_State.viewportPanX = m_PanZoomTargetX;
        m_State.viewportPanY = m_PanZoomTargetY;
        m_State.viewportPanZ = m_PanZoomTargetZ;
        m_State.viewportZoom = static_cast<float>(m_PanZoomTargetZoom);
        m_PanZoomAnimActive = false;
      } else {
        const double ease = u < 0.5 ? 4.0 * u * u * u : 1.0 - 4.0 * std::pow(1.0 - u, 3.0);  // cubic ease in and out
        const double logRatio = std::log(m_PanZoomTargetZoom) - std::log(m_PanZoomStartZoom);
        const double logZoom = std::log(m_PanZoomStartZoom) + logRatio * ease;
        // Interpolate pan by the inverse-zoom change so the point both views share stays put.
        const double panEase = std::abs(logRatio) < 1e-12
            ? ease
            : std::expm1(-logRatio * ease) / std::expm1(-logRatio);
        m_State.viewportPanX = m_PanZoomStartX + (m_PanZoomTargetX - m_PanZoomStartX) * panEase;
        m_State.viewportPanY = m_PanZoomStartY + (m_PanZoomTargetY - m_PanZoomStartY) * panEase;
        m_State.viewportPanZ = m_PanZoomStartZ + (m_PanZoomTargetZ - m_PanZoomStartZ) * panEase;
        m_State.viewportZoom = static_cast<float>(std::clamp(std::exp(logZoom), 1e-8, 1e8));
      }
      m_LastCameraPanX = m_State.viewportPanX;
      m_LastCameraPanY = m_State.viewportPanY;
      m_LastCameraPanZ = m_State.viewportPanZ;
      m_LastCameraZoom = static_cast<double>(m_State.viewportZoom);
    }
  }
  if (!m_State.viewAnimActive && !m_PanZoomAnimActive) m_ViewAnimTimer.stop();
  update();
}

// REQ-059: the widget's orientation changes ease to the target instead of snapping.
void EditorViewport::AnimateToOrientation(float azimuth, float elevation) {
  const Viewport* floatingViewport = CurrentViewport(m_State);
  if (CadViewIsSheet(m_State) || (InFloatingModelSpace(m_State) && floatingViewport != nullptr && floatingViewport->locked))
    return;
  PushViewHistory(m_State);
  CadStartViewAnimation(m_State, azimuth, elevation);
  StartViewAnimationClock();
  update();
}

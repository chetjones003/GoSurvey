// The mouse pointer's shape over the drawing (PAN, 3D Orbit, text boxes, the ViewCube), and the ViewCube under it.
// Split from EditorViewport.cpp, which owns the crosshair.

#include <GL/glew.h>  // before Qt's OpenGL headers
#include "EditorViewport.hpp"

#include <QCursor>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPlainTextEdit>

#include <utility>

void EditorViewport::RefreshCommandCursor() {
  if (m_State.active == AppCommandState::Kind::Pan || m_State.active == AppCommandState::Kind::Orbit)
    ClearTransientInput();
  if (QWidget* under = childAt(mapFromGlobal(QCursor::pos()))) {
    for (QWidget* widget = under; widget && widget != this; widget = widget->parentWidget()) {
      if (qobject_cast<QLineEdit*>(widget) || qobject_cast<QPlainTextEdit*>(widget) || widget->inherits("QTextEdit")) {
        setCursor(Qt::IBeamCursor);
        return;
      }
      if (widget->testAttribute(Qt::WA_SetCursor)) {
        setCursor(widget->cursor());
        return;
      }
    }
    setCursor(Qt::ArrowCursor);
    return;
  }
  const bool overCube = OverViewCube(m_Last);
  if (!overCube && m_PointerInside && m_State.active == AppCommandState::Kind::Orbit) {
    // Qt has no orbit shape, so draw the 3D Orbit symbol (an axis ringed by an arrowed orbit) at cursor
    // size: white over a dark outline, readable on light and dark drawings alike. Hotspot at the centre.
    static const QCursor orbit = [] {
      QPixmap pixmap(32, 32);
      pixmap.fill(Qt::transparent);
      QPainter painter(&pixmap);
      painter.setRenderHint(QPainter::Antialiasing, true);
      const QRectF ring(3.5, 11.5, 25.0, 9.0);
      QPainterPath arrow;  // head on the ring's front-right, pointing along the orbit
      arrow.moveTo(22.0, 17.0); arrow.lineTo(27.5, 20.5); arrow.lineTo(21.0, 22.5); arrow.closeSubpath();
      for (const auto& [color, width] : {std::pair{QColor(20, 20, 20), 3.4}, std::pair{QColor(255, 255, 255), 1.5}}) {
        painter.setPen(QPen(color, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.setBrush(Qt::NoBrush);
        painter.drawLine(QPointF(16.0, 2.5), QPointF(16.0, 29.5));
        painter.drawEllipse(ring);
        painter.setBrush(color);
        painter.drawPath(arrow);
      }
      painter.end();
      return QCursor(pixmap, 16, 16);
    }();
    setCursor(orbit);
    return;
  }
  if (overCube) setCursor(Qt::ArrowCursor);
  else if (m_PointerInside && m_State.active == AppCommandState::Kind::Pan) setCursor(Qt::OpenHandCursor);
  else if (const auto crosshair = NativeCrosshair()) setCursor(*crosshair);
  else setCursor(m_Ready ? Qt::BlankCursor : Qt::CrossCursor);
}

bool EditorViewport::OverViewCube(QPointF point) const {
  return !CadViewIsSheet(m_State) && viewcube::Contains(CubeScene(), point.x(), point.y());  // a sheet has no cube
}

viewcube::Scene EditorViewport::CubeScene() const {
  const viewcube::Point origin = viewcube::OriginFor(width());
  return viewcube::BuildScene(CadViewCamera(m_State), origin.x, origin.y, CadUcsViewAzimuthOffsetDeg(m_State));
}

void EditorViewport::ClickViewCube(QPointF point) {
  const viewcube::Scene scene = CubeScene();
  viewcube::Target target;
  if (viewcube::TargetFor(viewcube::HitTest(scene, point.x(), point.y()), CadViewCamera(m_State),
                          scene.ucsAzimuthOffsetDeg, &target))
    AnimateToOrientation(target.azimuthDeg, target.elevationDeg);
}

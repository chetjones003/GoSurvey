// The pointer over the drawing: the crosshair and pickbox, and the shapes PAN, 3D Orbit and the ViewCube use.

#include <GL/glew.h>  // before Qt's OpenGL headers
#include "EditorViewport.hpp"
#include "CadCommands.hpp"
#include "ViewportPickPolicy.hpp"

#include <QCursor>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPlainTextEdit>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <utility>

bool EditorViewport::CursorHeldOnPoint() const {
  return (m_Snap.valid || m_Tracking.valid) && (m_SurveyPointGripDrag || !ViewportIsObjectSelectionStep(m_State));
}

std::optional<QCursor> EditorViewport::NativeCrosshair() {
  constexpr double kMaxCursorPx = 255.0;  // larger cursors are not drawn by the display hardware
  if (!m_Ready || CursorHeldOnPoint()) return std::nullopt;
  const ViewportCursorShape shape = ViewportCursorShapeFor(m_State, width(), height());
  const double dpr = devicePixelRatioF();
  const double arm = shape.arms ? shape.armLengthPx * 0.5 : 0.0;
  const int reach = qCeil(std::max(arm, static_cast<double>(shape.pickHalfPx)) * dpr);
  if ((shape.arms && shape.fullViewport) || 2.0 * reach + 1.0 > kMaxCursorPx) return std::nullopt;
  const std::array<double, 7> key{shape.arms ? 1.0 : 0.0, arm, shape.pickHalfPx, m_State.viewportCrosshairR,
                                  m_State.viewportCrosshairG, m_State.viewportCrosshairB, dpr};
  if (m_CrosshairCursor && key == m_CrosshairCursorKey) return m_CrosshairCursor;
  // Qt takes the hotspot in whole logical pixels; pick one that is also a whole device pixel.
  int hotspot = qCeil(reach / dpr);
  for (int extra = 0; extra < 8; ++extra) {
    const double device = (hotspot + extra) * dpr;
    if (std::abs(device - std::round(device)) < 1e-6) { hotspot += extra; break; }
  }
  const int centre = qRound(hotspot * dpr);
  QPixmap pixmap(2 * centre + 1, 2 * centre + 1);
  pixmap.fill(Qt::transparent);
  {
    QPainter painter(&pixmap);
    painter.setPen(QPen(QColor::fromRgbF(std::clamp(m_State.viewportCrosshairR, 0.f, 1.f),
                                         std::clamp(m_State.viewportCrosshairG, 0.f, 1.f),
                                         std::clamp(m_State.viewportCrosshairB, 0.f, 1.f)), 1));
    if (shape.arms) {
      const int length = qRound(arm * dpr);
      painter.drawLine(centre - length, centre, centre + length, centre);
      painter.drawLine(centre, centre - length, centre, centre + length);
    }
    const int half = qRound(shape.pickHalfPx * dpr);
    painter.drawRect(centre - half, centre - half, 2 * half, 2 * half);
  }
  pixmap.setDevicePixelRatio(dpr);
  m_CrosshairCursor = QCursor(pixmap, hotspot, hotspot);
  m_CrosshairCursorKey = key;
  return m_CrosshairCursor;
}

// REQ-450: crosshair arms plus a central pickbox; an object-selection step keeps the pickbox only.
void EditorViewport::DrawCursor(QPainter& painter) {
  const ViewportCursorShape shape = ViewportCursorShapeFor(m_State, width(), height());
  const QColor color = QColor::fromRgbF(std::clamp(m_State.viewportCrosshairR, 0.f, 1.f),
                                        std::clamp(m_State.viewportCrosshairG, 0.f, 1.f),
                                        std::clamp(m_State.viewportCrosshairB, 0.f, 1.f));
  painter.save();
  painter.setRenderHint(QPainter::Antialiasing, false);
  painter.setPen(QPen(color, 0));
  painter.setBrush(Qt::NoBrush);
  double x = std::floor(m_Last.x()) + 0.5;
  double y = std::floor(m_Last.y()) + 0.5;
  if (CursorHeldOnPoint()) {
    const Camera camera = CadViewCamera(m_State);
    double sx = 0.0, sy = 0.0;
    camera.WorldToScreen(m_Cursor.x, m_Cursor.y, m_Cursor.z,
        width(), height(), &sx, &sy);
    if (std::isfinite(sx) && std::isfinite(sy)) {
      x = std::floor(static_cast<double>(sx)) + 0.5;
      y = std::floor(static_cast<double>(sy)) + 0.5;
    }
  }
  const double half = static_cast<double>(shape.pickHalfPx);
  if (shape.arms) {
    if (shape.fullViewport) {
      painter.drawLine(QPointF(0, y), QPointF(width(), y));
      painter.drawLine(QPointF(x, 0), QPointF(x, height()));
    } else {
      const double arm = static_cast<double>(shape.armLengthPx) * 0.5;
      painter.drawLine(QPointF(x - arm, y), QPointF(x + arm, y));
      painter.drawLine(QPointF(x, y - arm), QPointF(x, y + arm));
    }
  }
  painter.drawRect(QRectF(x - half, y - half, half * 2.0, half * 2.0));
  painter.restore();
}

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

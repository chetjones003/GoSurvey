// Object snap tracking (OTRACK, F11): acquiring tracking points, locking the cursor to their paths,
// and drawing them. Split from EditorViewport.cpp, which owns the mouse handlers that call in here.
#include "EditorViewport.hpp"
#include <QPainter>
#include <QPolygonF>
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace {
[[nodiscard]] bool SamePoint(const ray3d::Vec3& a, const ray3d::Vec3& b) {
  return std::abs(a.x - b.x) <= 1e-9 && std::abs(a.y - b.y) <= 1e-9 && std::abs(a.z - b.z) <= 1e-9;
}
}  // namespace

// Object snap tracking (OTRACK). Runs after the object snap: a real snap in the aperture wins, and the
// tracking paths only steer a cursor that nothing snapped. The points last until the next pick or the
// end of the command.
void EditorViewport::ApplyObjectTracking(bool snapping, float tolWorld) {
  m_Tracking = {};
  if (!snapping || !m_State.objectSnapTracking || m_TrackCommand != m_State.active) {
    m_TrackPoints.clear();
    m_TrackCommand = m_State.active;
  }
  if (!snapping || !m_State.objectSnapTracking) {
    m_TrackHint = {};
    m_TrackDwellArmed = false;
    m_TrackDwellTimer.stop();
    return;
  }
  if (m_TrackPoints.empty()) return;
  if (!m_Snap.valid) {
    m_Tracking = CadSnap::FindTrackingAlignment(m_Cursor.x, m_Cursor.y, m_TrackPoints, tolWorld, &m_State);
    if (m_Tracking.valid) m_Cursor = {m_Tracking.x, m_Tracking.y, m_Tracking.z};
  }
  if (!m_Tracking.valid && CursorLeftTrackPoints()) m_TrackPoints.clear();
}

// Moving away releases the tracking points: the cursor is off every path and outside the box the points
// span, grown by kTrackReleasePx. Every crossing of two paths lies inside that box, so heading for one
// keeps them.
bool EditorViewport::CursorLeftTrackPoints() const {
  const Camera camera = CadViewCamera(m_State);
  double left = std::numeric_limits<double>::infinity(), top = left;
  double right = -left, bottom = -left;
  for (const ray3d::Vec3& p : m_TrackPoints) {
    float sx = 0.f, sy = 0.f;
    camera.WorldToScreen(p.x, p.y, p.z, static_cast<float>(width()), static_cast<float>(height()), &sx, &sy);
    if (!std::isfinite(sx) || !std::isfinite(sy)) return false;
    left = std::min(left, static_cast<double>(sx)); right = std::max(right, static_cast<double>(sx));
    top = std::min(top, static_cast<double>(sy)); bottom = std::max(bottom, static_cast<double>(sy));
  }
  return m_Last.x() < left - kTrackReleasePx || m_Last.x() > right + kTrackReleasePx ||
         m_Last.y() < top - kTrackReleasePx || m_Last.y() > bottom + kTrackReleasePx;
}

// What the cursor rests on: the snapped point, else the centre of the outline under it. Resting there
// for kTrackDwellMs toggles it as a tracking point, so passing over objects acquires nothing. The clock
// restarts whenever the pointer moves more than kTrackRestPx: sliding along a circle's outline keeps
// the same centre in view but is not a rest.
//
// A rest only counts again once the cursor has really left: slipping off the aperture's edge and back
// keeps the same rest, so a point just acquired is not dropped by the hand's own jitter.
void EditorViewport::ArmTrackingDwell() {
  std::optional<ray3d::Vec3> target;
  bool fromHint = false;
  if (m_Snap.valid && m_Snap.kind != CadSnap::Kind::Grip) {
    target = ray3d::Vec3{m_Snap.x, m_Snap.y, m_Snap.z};
  } else if (m_TrackHint.valid) {
    target = ray3d::Vec3{m_TrackHint.x, m_TrackHint.y, m_TrackHint.z};
    fromHint = true;
  }
  if (!m_State.objectSnapTracking) {
    m_TrackDwellArmed = false;
    m_TrackDwellTimer.stop();
    return;
  }
  if (!target) {
    m_TrackDwellTimer.stop();
    if (m_TrackDwellArmed) {
      float sx = 0.f, sy = 0.f;
      CadViewCamera(m_State).WorldToScreen(m_TrackDwellPoint.x, m_TrackDwellPoint.y, m_TrackDwellPoint.z,
          static_cast<float>(width()), static_cast<float>(height()), &sx, &sy);
      const double away = std::hypot(sx - m_Last.x(), sy - m_Last.y());
      if (!std::isfinite(away) || away > 2.0 * static_cast<double>(m_State.objectSnapAperturePx))
        m_TrackDwellArmed = false;
    }
    return;
  }
  if (m_TrackDwellArmed && SamePoint(*target, m_TrackDwellPoint)) {  // the same rest
    m_TrackDwellFromHint = m_TrackDwellFromHint && fromHint;
    if (m_TrackDwellDone) return;
    const QPointF moved = m_Last - m_TrackDwellRestAt;
    if (std::hypot(moved.x(), moved.y()) > kTrackRestPx || !m_TrackDwellTimer.isActive()) {
      m_TrackDwellRestAt = m_Last;
      m_TrackDwellTimer.start();
    }
    return;
  }
  m_TrackDwellRestAt = m_Last;
  m_TrackDwellPoint = *target;
  m_TrackDwellFromHint = fromHint;
  m_TrackDwellArmed = true;
  m_TrackDwellDone = false;
  m_TrackDwellTimer.start();
}

void EditorViewport::ToggleTrackPoint() {
  if (!m_TrackDwellArmed || m_TrackDwellDone || !m_State.objectSnapTracking) return;
  m_TrackDwellDone = true;
  const auto it = std::find_if(m_TrackPoints.begin(), m_TrackPoints.end(),
                               [&](const ray3d::Vec3& p) { return SamePoint(p, m_TrackDwellPoint); });
  if (it != m_TrackPoints.end()) {
    // Only resting on the point itself drops it. Crossing a circle's outline on the way to a second
    // point would otherwise throw away the centre just acquired.
    if (!m_TrackDwellFromHint) m_TrackPoints.erase(it);
  } else {
    if (m_TrackPoints.size() >= kMaxTrackPoints) m_TrackPoints.erase(m_TrackPoints.begin());
    m_TrackPoints.push_back(m_TrackDwellPoint);
  }
  update();
}

// Tracking points as a small cross, the hovered centre with its snap marker, and a dotted path from
// each point the cursor is locked to, out through the cursor to the edge of the drawing.
void EditorViewport::DrawObjectTracking(QPainter& painter) {
  if (!m_State.objectSnapTracking || (m_TrackPoints.empty() && !m_TrackHint.valid)) return;
  const Camera camera = CadViewCamera(m_State);
  const auto screen = [&](double x, double y, double z, QPointF* out) {
    float sx = 0.f, sy = 0.f;
    camera.WorldToScreen(x, y, z, static_cast<float>(width()), static_cast<float>(height()), &sx, &sy);
    *out = QPointF(sx, sy);
    return std::isfinite(sx) && std::isfinite(sy);
  };
  const QColor green = QColor::fromRgbF(0.15f, 0.92f, 0.38f);
  painter.save();
  painter.setRenderHint(QPainter::Antialiasing, true);
  painter.setBrush(Qt::NoBrush);
  QPointF cursor;
  if (m_Tracking.valid && screen(m_Cursor.x, m_Cursor.y, m_Cursor.z, &cursor)) {
    painter.setPen(QPen(green, 1.0, Qt::DotLine));
    const double reach = static_cast<double>(width() + height());
    for (const int from : {m_Tracking.horizontalFrom, m_Tracking.verticalFrom}) {
      QPointF origin;
      if (from < 0 || !screen(m_TrackPoints[static_cast<std::size_t>(from)].x,
                              m_TrackPoints[static_cast<std::size_t>(from)].y,
                              m_TrackPoints[static_cast<std::size_t>(from)].z, &origin)) continue;
      const QPointF along = cursor - origin;
      const double length = std::hypot(along.x(), along.y());
      if (length < 1.0) continue;  // the cursor is on the point itself
      painter.drawLine(origin, cursor + along * (reach / length));
    }
    if (m_Tracking.onFeature) {  // the object snap's own marker for what the path found
      const double half = static_cast<double>(std::clamp(m_State.objectSnapGlyphHalfPx, 3.f, 48.f));
      painter.setPen(QPen(green, 2.0));
      if (m_Tracking.kind == CadSnap::Kind::Perpendicular) {
        painter.drawLine(cursor + QPointF(-half, half), cursor + QPointF(half, half));
        painter.drawLine(cursor + QPointF(-half, half), cursor + QPointF(-half, -half));
        painter.drawPolyline(QPolygonF({cursor + QPointF(-half, 0.0), cursor + QPointF(0.0, 0.0),
                                        cursor + QPointF(0.0, half)}));
      } else {
        painter.drawLine(cursor + QPointF(-half, -half), cursor + QPointF(half, half));
        painter.drawLine(cursor + QPointF(-half, half), cursor + QPointF(half, -half));
      }
    }
  }
  painter.setPen(QPen(green, 1.5));
  for (const ray3d::Vec3& p : m_TrackPoints) {
    QPointF at;
    if (!screen(p.x, p.y, p.z, &at)) continue;
    painter.drawLine(at + QPointF(-4.0, 0.0), at + QPointF(4.0, 0.0));
    painter.drawLine(at + QPointF(0.0, -4.0), at + QPointF(0.0, 4.0));
  }
  QPointF hint;  // a snap in the aperture shows its own marker; the hint would be a second one
  if (m_TrackHint.valid && !m_Snap.valid && screen(m_TrackHint.x, m_TrackHint.y, m_TrackHint.z, &hint)) {
    const double half = static_cast<double>(std::clamp(m_State.objectSnapGlyphHalfPx, 3.f, 48.f));
    painter.setPen(QPen(green, 2.0));
    if (m_TrackHint.kind == CadSnap::Kind::GeometricCenter) {  // the same markers the snap itself shows
      painter.drawRect(QRectF(hint.x() - half, hint.y() - half, half * 2.0, half * 2.0));
      const double cross = half * 0.42;
      painter.drawLine(hint + QPointF(-cross, -cross), hint + QPointF(cross, cross));
      painter.drawLine(hint + QPointF(-cross, cross), hint + QPointF(cross, -cross));
    } else {
      painter.drawEllipse(hint, half * 0.85, half * 0.85);
    }
  }
  painter.restore();
}

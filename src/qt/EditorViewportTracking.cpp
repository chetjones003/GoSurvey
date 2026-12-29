// Object snap tracking (OTRACK, F11): acquiring tracking points, locking the cursor to their paths,
// and drawing them, plus the faint guides ORTHO, POLAR and tracking lay under the drawing. Split from EditorViewport.cpp, which owns the mouse handlers that call in here.
#include "EditorViewport.hpp"
#include <QPainter>
#include <QPolygonF>
#include <QScopedValueRollback>
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace {
[[nodiscard]] bool SamePoint(const ray3d::Vec3& a, const ray3d::Vec3& b) {
  return std::abs(a.x - b.x) <= 1e-9 && std::abs(a.y - b.y) <= 1e-9 && std::abs(a.z - b.z) <= 1e-9;
}
}  // namespace

bool EditorViewport::WorldPoint(QPointF point, ray3d::Vec3& world) const {
  const auto ray = CadViewCamera(m_State).ScreenRay(point.x(),
      point.y(), width(), height());
  return ray3d::RayPlaneIntersect(ray, CadPipeRunCompassPlane(m_State).value_or(CadActiveWorkPlane(m_State)), &world);
}

void EditorViewport::ForgetCursorSnap() {
  m_Snap = {};
  m_Tracking = {};
  m_TrackHint = {};
  m_State.viewportSnapPickValid = false;
  m_State.resolvedPointZValid = false;
}

bool EditorViewport::OnSolidNearest() const {
  return m_Snap.valid && !m_State.objectSnapKindOverrideValid &&
         (m_Snap.kind == CadSnap::Kind::Face || m_Snap.kind == CadSnap::Kind::Edge);
}

std::optional<ray3d::Vec3> EditorViewport::CursorAtElevation(double z) const {
  ray3d::Vec3 at;
  if (CadViewIsPlan(m_State) ||
      !ray3d::RayPlaneIntersect(CadViewCamera(m_State).ScreenRay(m_Last.x(), m_Last.y(), width(), height()),
                                {{0.0, 0.0, z}, {0.0, 0.0, 1.0}}, &at))
    return std::nullopt;
  return at;
}

// Object snap tracking (OTRACK). Runs after the object snap: a real snap in the aperture wins, and the
// tracking paths only steer a cursor that nothing snapped. A solid's nearest face or edge is under the cursor
// everywhere on that solid, so it does not hold off a path. The points last until the next pick or the end of
// the command.
void EditorViewport::ApplyObjectTracking(bool snapping, double tolWorld) {
  m_Tracking = {};
  // Over a slab the nearest face is always under the cursor; it does not pull a pipe off its compass.
  if (OnSolidNearest() && CadPipeRunCompassPlane(m_State)) m_Snap = {};
  if (!snapping || !m_State.objectSnapTracking || m_TrackCommand != m_State.active) {
    m_TrackPoints.clear();
    m_TrackCommand = m_State.active;
  }
  // OFFSET asks which side of an object: in a tilted view that is read at the object's own height.
  if (const auto z = m_Snap.valid ? std::nullopt : CadOffsetObjectElevation(m_State))
    if (const auto at = CursorAtElevation(*z)) m_Cursor = *at;
  if (!snapping || !m_State.objectSnapTracking) {
    m_TrackHint = {};
    m_TrackDwellArmed = false;
    m_TrackDwellTimer.stop();
    return;
  }
  if (m_TrackPoints.empty()) return;
  if (!m_Snap.valid || OnSolidNearest()) {
    // Paths run level through the points, so a tilted view reads the cursor at the newest point's height.
    const double level = m_TrackPoints.back().z;
    const std::optional<ray3d::Vec3> at = CursorAtElevation(level);
    const ray3d::Vec3 from = at.value_or(m_Cursor);
    m_Tracking = CadSnap::FindTrackingAlignment(from.x, from.y, m_TrackPoints, tolWorld, &m_State);
    // Seen from an angle, something that crosses the path only in plan is not at the cursor.
    if (at && m_Tracking.onFeature && std::abs(m_Tracking.z - level) > 1e-6)
      m_Tracking = CadSnap::FindTrackingAlignment(from.x, from.y, m_TrackPoints, tolWorld);
    if (m_Tracking.valid) {
      m_Cursor = {m_Tracking.x, m_Tracking.y, m_Tracking.z};
      m_Snap = {};
    }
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
    double sx = 0.0, sy = 0.0;
    camera.WorldToScreen(p.x, p.y, p.z, width(), height(), &sx, &sy);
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
    fromHint = m_TrackHint.valid && SamePoint(*target, {m_TrackHint.x, m_TrackHint.y, m_TrackHint.z});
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
      double sx = 0.0, sy = 0.0;
      CadViewCamera(m_State).WorldToScreen(m_TrackDwellPoint.x, m_TrackDwellPoint.y, m_TrackDwellPoint.z,
          width(), height(), &sx, &sy);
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

// Tracking points as a small cross and the hovered centre with its snap marker. The paths the cursor is locked
// to are guides (AppendGuideLines).
void EditorViewport::DrawObjectTracking(QPainter& painter) {
  if (!m_State.objectSnapTracking || (m_TrackPoints.empty() && !m_TrackHint.valid)) return;
  const Camera camera = CadViewCamera(m_State);
  const auto screen = [&](double x, double y, double z, QPointF* out) {
    double sx = 0.0, sy = 0.0;
    camera.WorldToScreen(x, y, z, width(), height(), &sx, &sy);
    *out = QPointF(sx, sy);
    return std::isfinite(sx) && std::isfinite(sy);
  };
  const QColor green = QColor::fromRgbF(0.15f, 0.92f, 0.38f);
  painter.save();
  painter.setRenderHint(QPainter::Antialiasing, true);
  painter.setBrush(Qt::NoBrush);
  QPointF cursor;
  if (m_Tracking.valid && screen(m_Cursor.x, m_Cursor.y, m_Cursor.z, &cursor)) {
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

// The guides, as world end pairs for the renderer to draw under the drawing: one unbroken line each, to the edge
// of the view. ORTHO / POLAR / the PIPERUN compass lock a line through the draft anchor, found with the constraint
// the shared preview and commit path use; object snap tracking locks a path out from each point it runs through.
void EditorViewport::AppendGuideLines(const Camera& camera, std::vector<double>* out) const {
  const ray3d::Vec3 across = camera.RightWorld(), up = camera.UpWorld();
  const ray3d::Vec3 target{camera.targetX, camera.targetY, camera.targetZ};
  const double reach = 1.1 * static_cast<double>(camera.orthoHalfH) *
      std::hypot(1.0, static_cast<double>(width()) / std::max(1, height())) *
      (camera.projection == Camera::Projection::Perspective ? 10.0 : 1.0);
  const auto append = [&](const ray3d::Vec3& from, const ray3d::Vec3& through, bool bothWays) {
    const ray3d::Vec3 along = ray3d::Sub(through, from);
    const double length = std::sqrt(ray3d::Dot(along, along));
    if (!std::isfinite(length) || length <= 1e-12) return;
    // Measured on the screen, so a line leaning away from the viewer still reaches the edge.
    const double dx = ray3d::Dot(along, across) / length, dy = ray3d::Dot(along, up) / length;
    const double facing = dx * dx + dy * dy;
    if (facing < 1e-6) return;  // seen end-on
    const ray3d::Vec3 centre = ray3d::Sub(target, from);
    const double middle = (ray3d::Dot(centre, across) * dx + ray3d::Dot(centre, up) * dy) / facing;
    const double half = reach / std::sqrt(facing);
    const double start = bothWays ? middle - half : std::max(0.0, middle - half), end = middle + half;
    if (start >= end) return;
    for (const double t : {start, end})
      out->insert(out->end(), {from.x + along.x * t / length, from.y + along.y * t / length,
                               from.z + along.z * t / length});
  };
  if (m_State.objectSnapTracking && m_Tracking.valid)
    for (const int from : {m_Tracking.horizontalFrom, m_Tracking.verticalFrom})
      if (from >= 0) append(m_TrackPoints[static_cast<std::size_t>(from)], m_Cursor, false);
  const bool pipeCompass = m_State.active == AppCommandState::Kind::PipeRun && m_State.pipeRunCompassOn;
  if (!m_State.polarMode && !pipeCompass && !m_State.orthoMode) return;
  const std::optional<ray3d::Vec3> anchor = DraftAnchor();
  if (!anchor) return;
  ray3d::Vec3 to = m_Cursor;
  if (pipeCompass) ApplyPipeRunCompassFromAnchor(m_State, anchor->x, anchor->y, &to.x, &to.y, true, anchor->z, to.z, &to.z);
  else if (m_State.polarMode) ApplyPolarConstrainFromAnchor(m_State, anchor->x, anchor->y, &to.x, &to.y, true, anchor->z, to.z, &to.z);
  else ApplyOrthoConstrainFromAnchor(m_State, anchor->x, anchor->y, &to.x, &to.y, true, anchor->z, to.z, &to.z);
  append(*anchor, to, true);
}

bool EditorViewport::VerifyFullViewportCrosshair() {
  const QPoint position(width() / 4, height() / 3);
  const QScopedValueRollback cursor(m_Last, QPointF(position));
  const QScopedValueRollback size(m_State.displayCrosshairSizePct, 100);
  QImage image(this->size(), QImage::Format_ARGB32);
  image.fill(Qt::transparent);
  {
    QPainter painter(&image);
    DrawCursor(painter);
  }
  if (image.pixelColor(0, position.y()).alpha() == 0 ||
      image.pixelColor(width() - 1, position.y()).alpha() == 0 ||
      image.pixelColor(position.x(), 0).alpha() == 0 ||
      image.pixelColor(position.x(), height() - 1).alpha() == 0)
    return false;

  QImage scaledImage(this->size() * 2, QImage::Format_ARGB32);
  scaledImage.setDevicePixelRatio(2);
  scaledImage.fill(Qt::transparent);
  {
    QPainter painter(&scaledImage);
    DrawCursor(painter);
  }
  int horizontalPixels = 0;
  int verticalPixels = 0;
  for (int y = 0; y < scaledImage.height(); ++y)
    horizontalPixels += scaledImage.pixelColor(0, y).alpha() != 0;
  for (int x = 0; x < scaledImage.width(); ++x)
    verticalPixels += scaledImage.pixelColor(x, 0).alpha() != 0;
  return horizontalPixels == 1 && verticalPixels == 1;
}

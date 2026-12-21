#include "QtViewCube.hpp"

#include "QtTheme.hpp"

#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

QPointF ToQt(const viewcube::Point& p) { return {p.x, p.y}; }

void CenteredLabel(QPainter& painter, const QPointF& at, const char* text, const QColor& color,
                   double maxWidth, bool bold = false, double basePt = 7.8) {
  QFont font = painter.font();
  font.setPointSizeF(basePt);
  font.setWeight(bold ? QFont::Bold : QFont::DemiBold);
  font.setLetterSpacing(QFont::AbsoluteSpacing, 0.6);
  const QFontMetricsF natural(font);
  const double width = natural.horizontalAdvance(QString::fromLatin1(text));
  if (width > maxWidth && width > 1.0) font.setPointSizeF(std::max(5.0, font.pointSizeF() * maxWidth / width));
  painter.save();
  painter.setFont(font);
  painter.setPen(color);
  painter.drawText(QRectF(at.x() - 60, at.y() - 12, 120, 24), Qt::AlignCenter, QString::fromLatin1(text));
  painter.restore();
}

// Slim 1.5 px Tabler-style rotation arc with an open chevron tip.
void RotationArrow(QPainter& painter, const viewcube::Scene& s, double a0Deg, bool ccw, const QColor& color) {
  const double kDeg = 3.14159265358979323846 / 180.0;
  const double r = s.arrowRadius, dir = ccw ? 1.0 : -1.0, headBack = 6.5;
  const double a0 = a0Deg * kDeg, aTip = (a0Deg + dir * viewcube::kArrowSpanDeg) * kDeg;
  const double aNeck = (a0Deg + dir * (viewcube::kArrowSpanDeg - headBack)) * kDeg;
  auto at = [&](double a, double radius) {
    return QPointF(s.center.x + std::cos(a) * radius, s.center.y - std::sin(a) * radius);
  };
  QPainterPath arc(at(a0, r));
  for (int i = 1; i <= 14; ++i) arc.lineTo(at(a0 + (aTip - a0) * i / 14.0, r));
  painter.setBrush(Qt::NoBrush);
  painter.setPen(QPen(color, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  painter.drawPath(arc);
  const double wing = 3.2;
  QPainterPath head(at(aNeck, r - wing));
  head.lineTo(at(aTip, r));
  head.lineTo(at(aNeck, r + wing));
  painter.drawPath(head);
}

// Sleek circular pill Home button with 1.5 px line-art house glyph matching Tabler icons.
void HomeGlyph(QPainter& painter, const viewcube::Scene& s, bool hot, const QColor& accent) {
  const double r = s.homeRadius;
  const QPointF c(s.home.x, s.home.y);
  const double pillR = r * 1.45;
  painter.setPen(QPen(hot ? accent : QColor(52, 68, 79, 220), 1.1));
  painter.setBrush(hot ? QColor(242, 155, 68, 36) : QColor(22, 31, 38, 220));
  painter.drawEllipse(c, pillR, pillR);

  const double w = r * 0.72, h = r * 0.68;
  painter.setBrush(Qt::NoBrush);
  painter.setPen(QPen(hot ? accent : QColor(180, 194, 204), 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  QPainterPath roof(QPointF(c.x() - w, c.y() - h * 0.05));
  roof.lineTo(QPointF(c.x(), c.y() - h * 0.95));
  roof.lineTo(QPointF(c.x() + w, c.y() - h * 0.05));
  painter.drawPath(roof);
  QPainterPath body(QPointF(c.x() - w * 0.68, c.y() - h * 0.1));
  body.lineTo(QPointF(c.x() - w * 0.68, c.y() + h * 0.78));
  body.lineTo(QPointF(c.x() + w * 0.68, c.y() + h * 0.78));
  body.lineTo(QPointF(c.x() + w * 0.68, c.y() - h * 0.1));
  painter.drawPath(body);
}

QColor FaceShade(int face) {
  // Subtle directional slate-graphite shading for the 6 principal faces (Top brightest, Bottom darkest).
  switch (face) {
    case 0: return QColor(36, 48, 58, 238);  // TOP
    case 1: return QColor(20, 28, 35, 238);  // BOTTOM
    case 2: return QColor(28, 38, 47, 238);  // FRONT
    case 3: return QColor(24, 33, 41, 238);  // BACK
    case 4: return QColor(26, 36, 44, 238);  // LEFT
    case 5: return QColor(31, 42, 52, 238);  // RIGHT
    default: return QColor(29, 40, 49, 238);
  }
}

void DrawCompassTicks(QPainter& painter, const QPolygonF& ring, const QPointF& center) {
  const int n = ring.size();
  if (n < 8) return;
  // Draw graduated azimuth ticks around the surveyor compass dial.
  const int tickCount = 24;
  for (int i = 0; i < tickCount; ++i) {
    const int idx = (i * n) / tickCount;
    const QPointF p = ring[idx];
    const QPointF dir = p - center;
    const double len = std::hypot(dir.x(), dir.y());
    if (len < 10.0) continue;
    const bool major = (i % 6) == 0;
    const bool mid = (i % 3) == 0;
    const double tickLen = major ? 5.0 : mid ? 3.5 : 2.0;
    const QPointF inner = p - dir * (tickLen / len);
    painter.setPen(QPen(major ? QColor(112, 132, 146, 175) : QColor(82, 100, 114, 110), major ? 1.2 : 0.9));
    painter.drawLine(inner, p);
  }
}

void DrawCompassLabel(QPainter& painter, const viewcube::Scene& scene, const viewcube::CompassLabel& label,
                      const QColor& accent) {
  const bool isNorth = std::strcmp(label.text, "N") == 0;
  const QPointF at = ToQt(label.at);
  if (isNorth) {
    // Signature amber North pointer + bold N so surveyors immediately read azimuth orientation.
    const QPointF c = ToQt(scene.center);
    const QPointF dir = at - c;
    const double len = std::hypot(dir.x(), dir.y());
    if (len > 4.0) {
      const QPointF u = dir / len;
      const QPointF perp(-u.y(), u.x());
      const QPointF tip = at + u * 8.5;
      const QPointF base = at + u * 4.0;
      painter.setPen(Qt::NoPen);
      painter.setBrush(accent);
      painter.drawPolygon(QPolygonF({tip, base + perp * 3.0, base - perp * 3.0}));
    }
    CenteredLabel(painter, at, label.text, accent, 20.0, true, 8.2);
  } else {
    CenteredLabel(painter, at, label.text, QColor(148, 164, 176), 20.0, false, 7.2);
  }
}

}  // namespace

void PaintViewCube(QPainter& painter, const viewcube::Scene& scene, const viewcube::Hit& hover) {
  using viewcube::Part;
  const QtAccent& accent = QtAccentFor(true);  // the viewport is graphite in both appearances
  const QColor hot(accent.strong);
  painter.save();
  painter.setRenderHint(QPainter::Antialiasing, true);

  // Surveyor's translucent graduated compass dial.
  QPolygonF ring;
  for (const auto& p : scene.ring) ring << ToQt(p);
  const QPointF center = ToQt(scene.center);
  painter.setPen(QPen(QColor(58, 76, 88, 220), 1.2));
  painter.setBrush(QColor(16, 23, 29, 205));
  painter.drawPolygon(ring);
  DrawCompassTicks(painter, ring, center);

  // Subtle inner reference track.
  if (ring.size() >= 8) {
    QPolygonF innerRing;
    innerRing.reserve(ring.size());
    for (const QPointF& p : ring) innerRing << (center + (p - center) * 0.84);
    painter.setPen(QPen(QColor(52, 68, 79, 95), 0.9));
    painter.setBrush(Qt::NoBrush);
    painter.drawPolygon(innerRing);
  }

  RotationArrow(painter, scene, viewcube::kArrowMidDeg + viewcube::kArrowGapDeg, true,
                hover.part == Part::TurnCcw ? hot : QColor(152, 166, 176));
  RotationArrow(painter, scene, viewcube::kArrowMidDeg - viewcube::kArrowGapDeg, false,
                hover.part == Part::TurnCw ? hot : QColor(152, 166, 176));
  HomeGlyph(painter, scene, hover.part == Part::Home, hot);

  // Far-side compass labels behind the orientation prism.
  for (const auto& label : scene.compass)
    if (label.shown && label.behind) DrawCompassLabel(painter, scene, label, hot);

  // Dark brushed slate orientation prism (far to near).
  for (const auto& quad : scene.quads) {
    if (!quad.visible) continue;
    QPolygonF poly;
    for (const auto& p : quad.pts) poly << ToQt(p);
    const bool isHot = hover.part == Part::Face && hover.face == quad.face;
    painter.setPen(QPen(isHot ? hot : QColor(68, 86, 100, 230), isHot ? 1.6 : 1.1, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(isHot ? QColor(62, 50, 38, 245) : FaceShade(quad.face));
    painter.drawPolygon(poly);
    if (quad.labelled) {
      CenteredLabel(painter, ToQt(quad.labelAt), viewcube::kFaces[quad.face].label,
                    isHot ? QColor("#ffbe6b") : QColor(220, 228, 234), quad.labelMaxWidth, isHot, 7.6);
    }
  }

  // Near-side compass labels in front of the prism.
  for (const auto& label : scene.compass)
    if (label.shown && !label.behind) DrawCompassLabel(painter, scene, label, hot);

  painter.restore();
}

#include "QtViewCube.hpp"

#include "QtTheme.hpp"

#include <QFont>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QRadialGradient>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kDeg = kPi / 180.0;

QPointF ToQt(const viewcube::Point& p) { return {p.x, p.y}; }

void DrawTextCentered(QPainter& painter, const QPointF& at, const QString& text, const QColor& color,
                      double ptSize, QFont::Weight weight = QFont::DemiBold, double tracking = 0.4) {
  QFont font = painter.font();
  font.setPointSizeF(ptSize);
  font.setWeight(weight);
  font.setLetterSpacing(QFont::AbsoluteSpacing, tracking);
  painter.save();
  painter.setFont(font);
  painter.setPen(color);
  painter.drawText(QRectF(at.x() - 48.0, at.y() - 12.0, 96.0, 24.0), Qt::AlignCenter, text);
  painter.restore();
}

// Shared dark-glass circular bezel button that integrates Home, CCW, and CW into the gimbal ring.
void DrawBezelButton(QPainter& painter, const QPointF& c, double r, bool hot, const QColor& accent) {
  if (hot) {
    QRadialGradient glow(c, r + 5.0);
    glow.setColorAt(0.0, QColor(accent.red(), accent.green(), accent.blue(), 85));
    glow.setColorAt(1.0, QColor(accent.red(), accent.green(), accent.blue(), 0));
    painter.setPen(Qt::NoPen);
    painter.setBrush(glow);
    painter.drawEllipse(c, r + 5.0, r + 5.0);
  }
  painter.setPen(QPen(hot ? accent : QColor(68, 92, 108, 195), hot ? 1.3 : 1.0));
  painter.setBrush(hot ? QColor(42, 34, 26, 235) : QColor(18, 26, 33, 225));
  painter.drawEllipse(c, r, r);
}

// Tabler-style 1.5 px rotate-left (CCW) or rotate-right (CW) glyph inside its integrated bezel pill.
void RotateButtonGlyph(QPainter& painter, const QPointF& c, double r, bool ccw, bool hot, const QColor& accent) {
  DrawBezelButton(painter, c, r, hot, accent);
  const QColor ink = hot ? accent : QColor(184, 198, 210);
  painter.setBrush(Qt::NoBrush);
  painter.setPen(QPen(ink, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  const double gr = r * 0.48;
  const QRectF arcRect(c.x() - gr, c.y() - gr, gr * 2.0, gr * 2.0);
  if (ccw) {
    // Counter-clockwise arc from 10° sweeping +250° to 260°? Sweep from -35° +245° to 210° with tip at top-left.
    painter.drawArc(arcRect, -45 * 16, 250 * 16);
    const double tipA = 205.0 * kDeg;
    const QPointF tip(c.x() + std::cos(tipA) * gr, c.y() - std::sin(tipA) * gr);
    painter.drawLine(tip, tip + QPointF(-0.8, -3.2));
    painter.drawLine(tip, tip + QPointF(3.0, -0.6));
  } else {
    painter.drawArc(arcRect, 225 * 16, -250 * 16);
    const double tipA = -25.0 * kDeg;
    const QPointF tip(c.x() + std::cos(tipA) * gr, c.y() - std::sin(tipA) * gr);
    painter.drawLine(tip, tip + QPointF(0.8, -3.2));
    painter.drawLine(tip, tip + QPointF(-3.0, -0.6));
  }
}

// Integrated bezel Home pill with crisp 1.4 px Tabler house glyph.
void HomeGlyph(QPainter& painter, const viewcube::Scene& s, bool hot, const QColor& accent) {
  const double r = static_cast<double>(s.homeRadius);
  const QPointF c(s.home.x, s.home.y);
  DrawBezelButton(painter, c, r, hot, accent);

  const double w = r * 0.46, h = r * 0.44;
  painter.setBrush(Qt::NoBrush);
  painter.setPen(QPen(hot ? accent : QColor(184, 198, 210), 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  QPainterPath roof(QPointF(c.x() - w, c.y() - h * 0.05));
  roof.lineTo(QPointF(c.x(), c.y() - h * 0.95));
  roof.lineTo(QPointF(c.x() + w, c.y() - h * 0.05));
  painter.drawPath(roof);
  QPainterPath body(QPointF(c.x() - w * 0.68, c.y() - h * 0.1));
  body.lineTo(QPointF(c.x() - w * 0.68, c.y() + h * 0.80));
  body.lineTo(QPointF(c.x() + w * 0.68, c.y() + h * 0.80));
  body.lineTo(QPointF(c.x() + w * 0.68, c.y() - h * 0.1));
  painter.drawPath(body);
}

struct FaceVisual {
  const char* shortLabel;
  QColor color;
};

FaceVisual VisualForFace(int face) {
  switch (face) {
    case 0: return {"Z", QColor("#f29b44")};  // TOP (+Z) — GoSurvey Amber
    case 1: return {"B", QColor("#e07a5f")};  // BOTTOM (-Z) — Subterranean Terracotta
    case 2: return {"S", QColor("#4fd1a5")};  // FRONT (-Y South) — Surveyor Emerald
    case 3: return {"N", QColor("#4fd1a5")};  // BACK (+Y North) — Surveyor Emerald
    case 4: return {"W", QColor("#5ea8ff")};  // LEFT (-X West) — Precision Sky
    case 5: return {"E", QColor("#5ea8ff")};  // RIGHT (+X East) — Precision Sky
    default: return {"?", QColor("#98a6b0")};
  }
}

QPointF ProjectUnitAxis(const viewcube::Scene& s, double nx, double ny, double nz, double radius, double* outDepth) {
  const double az = s.cameraAzimuthDeg * kDeg;
  const double el = s.cameraElevationDeg * kDeg;
  const double rx = std::cos(az), ry = -std::sin(az), rz = 0.0;
  const double fx = -std::sin(az) * std::cos(el), fy = -std::cos(az) * std::cos(el), fz = std::sin(el);
  const double ux = std::sin(az) * std::sin(el), uy = std::cos(az) * std::sin(el), uz = std::cos(el);
  const double sx = nx * rx + ny * ry + nz * rz;
  const double sy = nx * ux + ny * uy + nz * uz;
  const double sz = nx * fx + ny * fy + nz * fz;  // positive = closer to eye
  if (outDepth) *outDepth = sz;
  return QPointF(s.center.x + sx * radius, s.center.y - sy * radius);
}

void DrawGreatCircle(QPainter& painter, const viewcube::Scene& s, double radius, int planeAxis, const QColor& color) {
  constexpr int kSteps = 48;
  QPainterPath path;
  for (int i = 0; i <= kSteps; ++i) {
    const double t = (2.0 * kPi * i) / kSteps;
    const double c = std::cos(t), sn = std::sin(t);
    double x = 0.0, y = 0.0, z = 0.0;
    if (planeAxis == 0) { y = c; z = sn; }
    else if (planeAxis == 1) { x = c; z = sn; }
    else { x = c; y = sn; }
    const QPointF pt = ProjectUnitAxis(s, x, y, z, radius, nullptr);
    if (i == 0) path.moveTo(pt);
    else path.lineTo(pt);
  }
  painter.setBrush(Qt::NoBrush);
  painter.setPen(QPen(color, 0.9));
  painter.drawPath(path);
}

void DrawHorizonTicks(QPainter& painter, const QPolygonF& ring, const QPointF& center, bool belowHorizon) {
  const int n = ring.size();
  if (n < 12) return;
  constexpr int kTicks = 36;
  for (int i = 0; i < kTicks; ++i) {
    const int idx = (i * n) / kTicks;
    const QPointF p = ring[idx];
    const QPointF dir = p - center;
    const double len = std::hypot(dir.x(), dir.y());
    if (len < 10.0) continue;
    const bool cardinal = (i % 9) == 0;
    const bool major = (i % 3) == 0;
    const double tickLen = cardinal ? 5.0 : major ? 3.2 : 1.8;
    const QPointF inner = p - dir * (tickLen / len);
    const QColor col = belowHorizon
        ? (cardinal ? QColor(214, 134, 108, 175) : QColor(166, 104, 86, 100))
        : (cardinal ? QColor(128, 154, 172, 170) : QColor(88, 110, 126, 95));
    painter.setPen(QPen(col, cardinal ? 1.2 : 0.85));
    painter.drawLine(inner, p);
  }
}

void DrawNorthPointer(QPainter& painter, const viewcube::Scene& scene, const QColor& accent) {
  for (const auto& label : scene.compass) {
    if (!label.shown || std::strcmp(label.text, "N") != 0) continue;
    const QPointF at = ToQt(label.at);
    const QPointF c = ToQt(scene.center);
    const QPointF dir = at - c;
    const double len = std::hypot(dir.x(), dir.y());
    if (len <= 4.0) continue;
    const QPointF u = dir / len;
    const QPointF perp(-u.y(), u.x());
    const QPointF tip = at + u * 8.5;
    const QPointF base = at + u * 2.5;
    painter.setPen(Qt::NoPen);
    painter.setBrush(accent);
    painter.drawPolygon(QPolygonF({tip, base + perp * 3.4, base - perp * 3.4}));
    break;
  }
}

// Translucent ground plane disc: cool solid slate-teal when viewed from above,
// warm dashed subterranean underside tint when viewed from below horizontal.
void DrawGroundPlaneDisc(QPainter& painter, const QPolygonF& ring, const QPointF& center, bool belowHorizon) {
  if (ring.size() < 8) return;
  QPolygonF innerDisc;
  innerDisc.reserve(ring.size());
  for (const QPointF& p : ring) innerDisc << (center + (p - center) * 0.96);

  painter.setPen(Qt::NoPen);
  painter.setBrush(belowHorizon ? QColor(88, 46, 36, 105) : QColor(34, 54, 68, 115));
  painter.drawPolygon(innerDisc);

  QPen rimPen(belowHorizon ? QColor(214, 126, 98, 195) : QColor(84, 114, 134, 185), belowHorizon ? 1.25 : 1.15);
  if (belowHorizon) rimPen.setStyle(Qt::DashLine);
  painter.setPen(rimPen);
  painter.setBrush(Qt::NoBrush);
  painter.drawPolygon(ring);
  DrawHorizonTicks(painter, ring, center, belowHorizon);
}

}  // namespace

void PaintViewCube(QPainter& painter, const viewcube::Scene& scene, const viewcube::Hit& hover) {
  using viewcube::Part;
  const QtAccent& accent = QtAccentFor(true);
  const QColor amber(accent.strong);  // #f29b44
  const QPointF center = ToQt(scene.center);
  const double gimbalR = static_cast<double>(scene.gimbalRadius);
  const bool belowHorizon = scene.cameraElevationDeg < 0.0f;

  painter.save();
  painter.setRenderHint(QPainter::Antialiasing, true);

  // 1. Subtle radial HUD atmosphere + whisper-thin outer bezel track uniting Home, CCW, and CW with the gimbal.
  const double bezelR = static_cast<double>(scene.bezelRadius);
  const double haloR = bezelR * 1.08;
  QRadialGradient bg(center, haloR);
  bg.setColorAt(0.0, QColor(14, 21, 27, 175));
  bg.setColorAt(0.78, QColor(14, 21, 27, 115));
  bg.setColorAt(1.0, QColor(14, 21, 27, 0));
  painter.setPen(Qt::NoPen);
  painter.setBrush(bg);
  painter.drawEllipse(center, haloR, haloR);

  // Subtle instrument bezel arc tying the shoulder buttons to the gimbal body.
  painter.setPen(QPen(QColor(68, 92, 108, 72), 1.0));
  painter.setBrush(Qt::NoBrush);
  painter.drawEllipse(center, bezelR, bezelR);

  QPolygonF ring;
  for (const auto& p : scene.ring) ring << ToQt(p);

  // 2. Subtle vertical meridian rings.
  DrawGreatCircle(painter, scene, gimbalR, 0, QColor(88, 114, 132, 38));
  DrawGreatCircle(painter, scene, gimbalR, 1, QColor(88, 114, 132, 38));

  // 3. Paint the 6 orbital nodes from scene.nodes (exact same coordinates as viewcube::HitTest).
  auto drawNode = [&](const viewcube::AxisNode& node, bool behindGround) {
    const FaceVisual vis = VisualForFace(node.face);
    const QPointF screen = ToQt(node.at);
    const bool isHot = hover.part == Part::Face && hover.face == node.face;
    const bool frontFacing = node.depth >= -0.05f;
    const QPointF vec = screen - center;
    const double dist = std::hypot(vec.x(), vec.y());
    const bool prominent = isHot || (node.positive && !behindGround) || (belowHorizon && node.nz < -0.5f);
    const double orbR = isHot ? 10.5 : (prominent ? 8.8 : 6.8);
    const double dimFactor = behindGround && !isHot ? 0.48 : 1.0;

    if (dist > orbR + 3.5) {
      const QPointF u = vec / dist;
      const QPointF start = center + u * 3.5;
      const QPointF end = screen - u * orbR;
      QColor rayColor = isHot ? amber : vis.color;
      rayColor.setAlpha(static_cast<int>((isHot ? 245 : (prominent ? 195 : 95)) * dimFactor));
      painter.setPen(QPen(rayColor, isHot ? 2.2 : (prominent ? 1.7 : 1.1),
                          behindGround && !isHot ? Qt::DashLine : Qt::SolidLine, Qt::RoundCap));
      painter.drawLine(start, end);
    }

    if (prominent) {
      const double auraR = isHot ? 16.5 : 13.0;
      QRadialGradient aura(screen, auraR);
      const QColor c = isHot ? amber : vis.color;
      aura.setColorAt(0.0, QColor(c.red(), c.green(), c.blue(), isHot ? 115 : 55));
      aura.setColorAt(1.0, QColor(c.red(), c.green(), c.blue(), 0));
      painter.setPen(Qt::NoPen);
      painter.setBrush(aura);
      painter.drawEllipse(screen, auraR, auraR);

      const QColor fill = isHot ? amber : vis.color;
      painter.setPen(QPen(isHot ? QColor("#fff2de") : QColor(14, 21, 27, 210), isHot ? 1.5 : 1.0));
      painter.setBrush(fill);
      painter.drawEllipse(screen, orbR, orbR);
      DrawTextCentered(painter, screen, QString::fromLatin1(vis.shortLabel),
                       QColor("#0e151b"), isHot ? 8.0 : 7.4, QFont::Bold, 0.2);
    } else {
      QColor rim = vis.color;
      rim.setAlpha(static_cast<int>((frontFacing ? 195 : 125) * dimFactor));
      painter.setPen(QPen(rim, 1.3));
      painter.setBrush(QColor(16, 23, 29, behindGround ? 150 : 225));
      painter.drawEllipse(screen, orbR, orbR);
      if (frontFacing || behindGround) {
        DrawTextCentered(painter, screen, QString::fromLatin1(vis.shortLabel), rim, 6.4, QFont::DemiBold, 0.2);
      }
    }
  };

  // Nodes strictly behind the ground plane first:
  for (const auto& node : scene.nodes) {
    const bool behindGround = belowHorizon ? (node.nz > 0.5f) : (node.nz < -0.5f);
    if (behindGround) drawNode(node, true);
  }

  // Translucent ground plane disc + horizon ticks + North pointer!
  DrawGroundPlaneDisc(painter, ring, center, belowHorizon);
  DrawNorthPointer(painter, scene, amber);

  // Horizontal (XY) nodes and the near-side vertical node:
  bool hubDrawn = false;
  const auto drawHub = [&] {
    if (hubDrawn) return;
    hubDrawn = true;
    painter.setPen(QPen(QColor(150, 172, 188, 210), 1.1));
    painter.setBrush(QColor(16, 23, 29, 240));
    painter.drawEllipse(center, 3.2, 3.2);
    painter.setPen(Qt::NoPen);
    painter.setBrush(belowHorizon ? QColor("#e07a5f") : amber);
    painter.drawEllipse(center, 1.3, 1.3);
  };

  for (const auto& node : scene.nodes) {
    const bool behindGround = belowHorizon ? (node.nz > 0.5f) : (node.nz < -0.5f);
    if (behindGround) continue;
    if (node.depth >= 0.0f) drawHub();
    drawNode(node, false);
  }
  drawHub();

  // Integrated bezel buttons: Home (upper-left shoulder) and CCW / CW rotate (upper-right shoulder).
  HomeGlyph(painter, scene, hover.part == Part::Home, amber);
  RotateButtonGlyph(painter, ToQt(scene.turnCcw), static_cast<double>(scene.homeRadius), true,
                    hover.part == Part::TurnCcw, amber);
  RotateButtonGlyph(painter, ToQt(scene.turnCw), static_cast<double>(scene.homeRadius), false,
                    hover.part == Part::TurnCw, amber);

  // Only show the face name when hovering a face (no permanent AZ/EL text).
  if (hover.part == Part::Face && hover.face >= 0 && hover.face < 6) {
    const QPointF badgePos(center.x(), center.y() + static_cast<double>(scene.ringRadius) + 14.0);
    DrawTextCentered(painter, badgePos, QString::fromLatin1(viewcube::kFaces[hover.face].label),
                     amber, 7.4, QFont::DemiBold, 0.6);
  }

  painter.restore();
}

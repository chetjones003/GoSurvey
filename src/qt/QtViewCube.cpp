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

// Slim 1.4 px Tabler-style rotation arc with an open chevron tip.
void RotationArrow(QPainter& painter, const viewcube::Scene& s, double a0Deg, bool ccw, const QColor& color) {
  const double r = s.arrowRadius, dir = ccw ? 1.0 : -1.0, headBack = 6.5;
  const double a0 = a0Deg * kDeg, aTip = (a0Deg + dir * viewcube::kArrowSpanDeg) * kDeg;
  const double aNeck = (a0Deg + dir * (viewcube::kArrowSpanDeg - headBack)) * kDeg;
  auto at = [&](double a, double radius) {
    return QPointF(s.center.x + std::cos(a) * radius, s.center.y - std::sin(a) * radius);
  };
  QPainterPath arc(at(a0, r));
  for (int i = 1; i <= 14; ++i) arc.lineTo(at(a0 + (aTip - a0) * i / 14.0, r));
  painter.setBrush(Qt::NoBrush);
  painter.setPen(QPen(color, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  painter.drawPath(arc);
  const double wing = 3.0;
  QPainterPath head(at(aNeck, r - wing));
  head.lineTo(at(aTip, r));
  head.lineTo(at(aNeck, r + wing));
  painter.drawPath(head);
}

// Translucent circular Home pill with 1.5 px Tabler line-art house.
void HomeGlyph(QPainter& painter, const viewcube::Scene& s, bool hot, const QColor& accent) {
  const double r = s.homeRadius;
  const QPointF c(s.home.x, s.home.y);
  const double pillR = r * 1.45;
  painter.setPen(QPen(hot ? accent : QColor(64, 84, 98, 180), 1.1));
  painter.setBrush(hot ? QColor(242, 155, 68, 42) : QColor(16, 23, 29, 190));
  painter.drawEllipse(c, pillR, pillR);

  const double w = r * 0.70, h = r * 0.66;
  painter.setBrush(Qt::NoBrush);
  painter.setPen(QPen(hot ? accent : QColor(180, 196, 208), 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  QPainterPath roof(QPointF(c.x() - w, c.y() - h * 0.05));
  roof.lineTo(QPointF(c.x(), c.y() - h * 0.92));
  roof.lineTo(QPointF(c.x() + w, c.y() - h * 0.05));
  painter.drawPath(roof);
  QPainterPath body(QPointF(c.x() - w * 0.66, c.y() - h * 0.1));
  body.lineTo(QPointF(c.x() - w * 0.66, c.y() + h * 0.76));
  body.lineTo(QPointF(c.x() + w * 0.66, c.y() + h * 0.76));
  body.lineTo(QPointF(c.x() + w * 0.66, c.y() - h * 0.1));
  painter.drawPath(body);
}

struct AxisSpec {
  int face;
  double nx, ny, nz;
  const char* shortLabel;
  bool positive;
  QColor color;
};

struct ProjectedNode {
  int face;
  QPointF screen;
  double depth;
  double nz;
  const char* shortLabel;
  bool positive;
  QColor color;
};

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
  const double gimbalR = std::max(24.0, static_cast<double>(scene.ringRadius) * 0.64);
  const bool belowHorizon = scene.cameraElevationDeg < 0.0f;

  painter.save();
  painter.setRenderHint(QPainter::Antialiasing, true);

  // 1. Subtle radial HUD atmosphere.
  const double haloR = static_cast<double>(scene.ringRadius) * 1.12;
  QRadialGradient bg(center, haloR);
  bg.setColorAt(0.0, QColor(14, 21, 27, 175));
  bg.setColorAt(0.78, QColor(14, 21, 27, 115));
  bg.setColorAt(1.0, QColor(14, 21, 27, 0));
  painter.setPen(Qt::NoPen);
  painter.setBrush(bg);
  painter.drawEllipse(center, haloR, haloR);

  QPolygonF ring;
  for (const auto& p : scene.ring) ring << ToQt(p);

  // 2. Subtle vertical meridian rings.
  DrawGreatCircle(painter, scene, gimbalR, 0, QColor(88, 114, 132, 38));
  DrawGreatCircle(painter, scene, gimbalR, 1, QColor(88, 114, 132, 38));

  // 3. Build and depth-sort the 6 orthogonal Survey Axis nodes.
  const std::array<AxisSpec, 6> specs{{
      {0,  0.0,  0.0,  1.0, "Z", true,  QColor("#f29b44")},  // TOP (+Z) — GoSurvey Amber
      {1,  0.0,  0.0, -1.0, "B", false, QColor("#e07a5f")},  // BOTTOM (-Z) — Subterranean Terracotta
      {3,  0.0,  1.0,  0.0, "N", true,  QColor("#4fd1a5")},  // BACK (+Y North) — Surveyor Emerald
      {2,  0.0, -1.0,  0.0, "S", false, QColor("#4fd1a5")},  // FRONT (-Y South)
      {5,  1.0,  0.0,  0.0, "E", true,  QColor("#5ea8ff")},  // RIGHT (+X East) — Precision Sky
      {4, -1.0,  0.0,  0.0, "W", false, QColor("#5ea8ff")},  // LEFT (-X West)
  }};
  std::array<ProjectedNode, 6> nodes{};
  for (std::size_t i = 0; i < specs.size(); ++i) {
    double depth = 0.0;
    const QPointF pt = ProjectUnitAxis(scene, specs[i].nx, specs[i].ny, specs[i].nz, gimbalR, &depth);
    nodes[i] = {specs[i].face, pt, depth, specs[i].nz, specs[i].shortLabel, specs[i].positive, specs[i].color};
  }
  std::sort(nodes.begin(), nodes.end(), [](const ProjectedNode& a, const ProjectedNode& b) {
    return a.depth < b.depth;  // far to near
  });

  // Paint the translucent ground-plane disc right at depth 0 so nodes on the far side of the
  // horizon are visibly occluded behind the ground plane while nodes on your side sit cleanly in front!
  auto drawNode = [&](const ProjectedNode& node, bool behindGround) {
    const bool isHot = hover.part == Part::Face && hover.face == node.face;
    const bool frontFacing = node.depth >= -0.05;
    const QPointF vec = node.screen - center;
    const double dist = std::hypot(vec.x(), vec.y());
    const bool prominent = isHot || (node.positive && !behindGround) || (belowHorizon && node.nz < -0.5);
    const double orbR = isHot ? 10.5 : (prominent ? 8.8 : 6.8);
    const double dimFactor = behindGround && !isHot ? 0.48 : 1.0;

    if (dist > orbR + 3.5) {
      const QPointF u = vec / dist;
      const QPointF start = center + u * 3.5;
      const QPointF end = node.screen - u * orbR;
      QColor rayColor = isHot ? amber : node.color;
      rayColor.setAlpha(static_cast<int>((isHot ? 245 : (prominent ? 195 : 95)) * dimFactor));
      painter.setPen(QPen(rayColor, isHot ? 2.2 : (prominent ? 1.7 : 1.1),
                          behindGround && !isHot ? Qt::DashLine : Qt::SolidLine, Qt::RoundCap));
      painter.drawLine(start, end);
    }

    if (prominent) {
      const double auraR = isHot ? 16.5 : 13.0;
      QRadialGradient aura(node.screen, auraR);
      const QColor c = isHot ? amber : node.color;
      aura.setColorAt(0.0, QColor(c.red(), c.green(), c.blue(), isHot ? 115 : 55));
      aura.setColorAt(1.0, QColor(c.red(), c.green(), c.blue(), 0));
      painter.setPen(Qt::NoPen);
      painter.setBrush(aura);
      painter.drawEllipse(node.screen, auraR, auraR);

      const QColor fill = isHot ? amber : node.color;
      painter.setPen(QPen(isHot ? QColor("#fff2de") : QColor(14, 21, 27, 210), isHot ? 1.5 : 1.0));
      painter.setBrush(fill);
      painter.drawEllipse(node.screen, orbR, orbR);
      DrawTextCentered(painter, node.screen, QString::fromLatin1(node.shortLabel),
                       QColor("#0e151b"), isHot ? 8.0 : 7.4, QFont::Bold, 0.2);
    } else {
      QColor rim = node.color;
      rim.setAlpha(static_cast<int>((frontFacing ? 195 : 125) * dimFactor));
      painter.setPen(QPen(rim, 1.3));
      painter.setBrush(QColor(16, 23, 29, behindGround ? 150 : 225));
      painter.drawEllipse(node.screen, orbR, orbR);
      if (frontFacing || behindGround) {
        DrawTextCentered(painter, node.screen, QString::fromLatin1(node.shortLabel), rim, 6.4, QFont::DemiBold, 0.2);
      }
    }
  };

  // Nodes strictly behind the ground plane first:
  // Above horizon -> -Z (B) is behind ground; Below horizon -> +Z (Z) is behind ground.
  for (const auto& node : nodes) {
    const bool behindGround = belowHorizon ? (node.nz > 0.5) : (node.nz < -0.5);
    if (behindGround) drawNode(node, true);
  }

  // Translucent ground plane disc + horizon ticks + North pointer!
  DrawGroundPlaneDisc(painter, ring, center, belowHorizon);
  DrawNorthPointer(painter, scene, amber);

  // Horizontal (XY) nodes and the near-side vertical node (+Z above ground / -Z below ground):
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

  for (const auto& node : nodes) {
    const bool behindGround = belowHorizon ? (node.nz > 0.5) : (node.nz < -0.5);
    if (behindGround) continue;
    if (node.depth >= 0.0) drawHub();
    drawNode(node, false);
  }
  drawHub();

  // Home pill & slim roll chevrons.
  RotationArrow(painter, scene, viewcube::kArrowMidDeg + viewcube::kArrowGapDeg, true,
                hover.part == Part::TurnCcw ? amber : QColor(142, 160, 174, 190));
  RotationArrow(painter, scene, viewcube::kArrowMidDeg - viewcube::kArrowGapDeg, false,
                hover.part == Part::TurnCw ? amber : QColor(142, 160, 174, 190));
  HomeGlyph(painter, scene, hover.part == Part::Home, amber);

  // Only show the face name when hovering a face (no permanent AZ/EL text).
  if (hover.part == Part::Face && hover.face >= 0 && hover.face < 6) {
    const QPointF badgePos(center.x(), center.y() + static_cast<double>(scene.ringRadius) + 14.0);
    DrawTextCentered(painter, badgePos, QString::fromLatin1(viewcube::kFaces[hover.face].label),
                     amber, 7.4, QFont::DemiBold, 0.6);
  }

  painter.restore();
}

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

// Builds a closed annular sector (curved bezel segment) from startDeg to endDeg (math CCW degrees).
QPainterPath AnnularSectorPath(const QPointF& c, double rIn, double rOut, double startDeg, double endDeg) {
  const QRectF outerRect(c.x() - rOut, c.y() - rOut, rOut * 2.0, rOut * 2.0);
  const QRectF innerRect(c.x() - rIn, c.y() - rIn, rIn * 2.0, rIn * 2.0);
  QPainterPath path;
  path.arcMoveTo(outerRect, startDeg);
  path.arcTo(outerRect, startDeg, endDeg - startDeg);
  path.arcTo(innerRect, endDeg, startDeg - endDeg);
  path.closeSubpath();
  return path;
}

// Sleek curved directional arrow following the curvature of the lens collar (CCW on left, CW on right).
void DrawCollarRotateGlyph(QPainter& painter, const QPointF& center, double midR, double segMidDeg, bool ccw,
                           const QColor& ink) {
  // Draw an arc of +/- 11° along the collar's own concentric track, with an analytical chevron at the leading tip.
  const double halfSpan = 10.5;
  // For CCW (left segment around 228.5°), sweep clockwise visually toward lower-left? Wait: rotating the camera CCW
  // turns the view to the left (arrow curving toward the bottom-left / upper-left along the collar).
  const double startDeg = ccw ? (segMidDeg + halfSpan) : (segMidDeg - halfSpan);
  const double spanDeg = ccw ? (-2.0 * halfSpan) : (2.0 * halfSpan);
  const QRectF trackRect(center.x() - midR, center.y() - midR, midR * 2.0, midR * 2.0);
  painter.setBrush(Qt::NoBrush);
  painter.setPen(QPen(ink, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  painter.drawArc(trackRect, static_cast<int>(std::lround(startDeg * 16.0)),
                  static_cast<int>(std::lround(spanDeg * 16.0)));

  const double endRad = (startDeg + spanDeg) * kDeg;
  const QPointF tip(center.x() + std::cos(endRad) * midR, center.y() - std::sin(endRad) * midR);
  const double sign = spanDeg >= 0.0 ? 1.0 : -1.0;
  const QPointF tang(-std::sin(endRad) * sign, -std::cos(endRad) * sign);
  const QPointF back(-tang.x(), -tang.y());
  constexpr double barbLen = 3.4;
  constexpr double barbAng = 38.0 * kDeg;
  const double cs = std::cos(barbAng), sn = std::sin(barbAng);
  const QPointF b1(back.x() * cs - back.y() * sn, back.x() * sn + back.y() * cs);
  const QPointF b2(back.x() * cs + back.y() * sn, -back.x() * sn + back.y() * cs);
  QPainterPath head(tip + b1 * barbLen);
  head.lineTo(tip);
  head.lineTo(tip + b2 * barbLen);
  painter.drawPath(head);
}

// Crisp Tabler-style 1.5 px Home glyph centered in the collar's middle segment.
void DrawHomeGlyph(QPainter& painter, const QPointF& c, const QColor& ink) {
  painter.setBrush(Qt::NoBrush);
  painter.setPen(QPen(ink, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  QPainterPath roof(QPointF(c.x() - 5.2, c.y() - 0.1));
  roof.lineTo(QPointF(c.x(), c.y() - 4.8));
  roof.lineTo(QPointF(c.x() + 5.2, c.y() - 0.1));
  painter.drawPath(roof);
  QPainterPath body(QPointF(c.x() - 3.4, c.y() - 1.0));
  body.lineTo(QPointF(c.x() - 3.4, c.y() + 4.2));
  body.lineTo(QPointF(c.x() + 3.4, c.y() + 4.2));
  body.lineTo(QPointF(c.x() + 3.4, c.y() - 1.0));
  painter.drawPath(body);
}

// Curved concentric dark-glass lens collar physically wrapped around the bottom 124° of the gimbal.
void DrawLensCollar(QPainter& painter, const viewcube::Scene& s, const viewcube::Hit& hover, const QColor& accent) {
  using viewcube::Part;
  using viewcube::Scene;
  const QPointF c = ToQt(s.center);
  const double rIn = static_cast<double>(s.collarInnerRadius);
  const double rOut = static_cast<double>(s.collarOuterRadius);
  const double midR = (rIn + rOut) * 0.5;
  const bool collarHot = hover.part == Part::TurnCcw || hover.part == Part::Home || hover.part == Part::TurnCw;

  const QPainterPath fullCollar =
      AnnularSectorPath(c, rIn, rOut, Scene::kCollarStartDeg, Scene::kCollarEndDeg);

  // Dark-glass collar body matching the gimbal's optics.
  painter.setPen(Qt::NoPen);
  painter.setBrush(QColor(20, 23, 30, 232));
  painter.drawPath(fullCollar);

  // Warm-amber highlight fill on whichever radial segment is hovered.
  if (collarHot) {
    const double segA = hover.part == Part::TurnCw
        ? Scene::kCollarStartDeg
        : (hover.part == Part::Home ? Scene::kCollarSplit1Deg : Scene::kCollarSplit2Deg);
    const double segB = hover.part == Part::TurnCw
        ? Scene::kCollarSplit1Deg
        : (hover.part == Part::Home ? Scene::kCollarSplit2Deg : Scene::kCollarEndDeg);
    const QPainterPath activeSeg = AnnularSectorPath(c, rIn, rOut, segA, segB);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(accent.red(), accent.green(), accent.blue(), 50));
    painter.drawPath(activeSeg);
  }

  // Radial segment dividers at kCollarSplit1Deg and kCollarSplit2Deg.
  auto radialPoint = [&](double deg, double r) {
    const double rad = deg * kDeg;
    return QPointF(c.x() + std::cos(rad) * r, c.y() - std::sin(rad) * r);
  };
  painter.setPen(QPen(QColor(106, 110, 119, 140), 1.0));
  painter.drawLine(radialPoint(Scene::kCollarSplit1Deg, rIn), radialPoint(Scene::kCollarSplit1Deg, rOut));
  painter.drawLine(radialPoint(Scene::kCollarSplit2Deg, rIn), radialPoint(Scene::kCollarSplit2Deg, rOut));

  // Crisp machined outer/inner collar border.
  painter.setBrush(Qt::NoBrush);
  painter.setPen(QPen(collarHot ? QColor(accent.red(), accent.green(), accent.blue(), 175)
                                : QColor(106, 110, 119, 180),
                      1.1, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  painter.drawPath(fullCollar);

  // Icons inside each curved segment: left rotates scene left (TurnCw), right rotates scene right (TurnCcw).
  const QColor idleInk(194, 210, 222);
  DrawCollarRotateGlyph(painter, c, midR, (Scene::kCollarStartDeg + Scene::kCollarSplit1Deg) * 0.5, true,
                        hover.part == Part::TurnCw ? accent : idleInk);
  DrawHomeGlyph(painter, ToQt(s.home), hover.part == Part::Home ? accent : idleInk);
  DrawCollarRotateGlyph(painter, c, midR, (Scene::kCollarSplit2Deg + Scene::kCollarEndDeg) * 0.5, false,
                        hover.part == Part::TurnCcw ? accent : idleInk);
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
    default: return {"?", QColor("#a0a4ac")};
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
  const int n = static_cast<int>(ring.size());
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
        : (cardinal ? QColor(146, 150, 160, 170) : QColor(103, 107, 116, 95));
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
  painter.setBrush(belowHorizon ? QColor(88, 46, 36, 105) : QColor(48, 51, 60, 115));
  painter.drawPolygon(innerDisc);

  QPen rimPen(belowHorizon ? QColor(214, 126, 98, 195) : QColor(106, 110, 119, 185), belowHorizon ? 1.25 : 1.15);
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

  // 1. Subtle radial HUD atmosphere + crisp glass outer rim around the gimbal sphere.
  const double bezelR = static_cast<double>(scene.bezelRadius);
  const double haloR = bezelR * 1.10;
  QRadialGradient bg(center, haloR);
  bg.setColorAt(0.0, QColor(17, 20, 27, 180));
  bg.setColorAt(0.78, QColor(17, 20, 27, 120));
  bg.setColorAt(1.0, QColor(17, 20, 27, 0));
  painter.setPen(Qt::NoPen);
  painter.setBrush(bg);
  painter.drawEllipse(center, haloR, haloR);

  painter.setPen(QPen(QColor(96, 100, 110, 95), 1.0));
  painter.setBrush(Qt::NoBrush);
  painter.drawEllipse(center, bezelR, bezelR);

  QPolygonF ring;
  for (const auto& p : scene.ring) ring << ToQt(p);

  // 2. Subtle vertical meridian rings.
  DrawGreatCircle(painter, scene, gimbalR, 0, QColor(106, 110, 120, 38));
  DrawGreatCircle(painter, scene, gimbalR, 1, QColor(106, 110, 120, 38));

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
      painter.setPen(QPen(isHot ? QColor("#fff2de") : QColor(17, 20, 27, 210), isHot ? 1.5 : 1.0));
      painter.setBrush(fill);
      painter.drawEllipse(screen, orbR, orbR);
      DrawTextCentered(painter, screen, QString::fromLatin1(vis.shortLabel),
                       QColor("#12141a"), isHot ? 8.0 : 7.4, QFont::Bold, 0.2);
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
    painter.setPen(QPen(QColor(164, 168, 179, 210), 1.1));
    painter.setBrush(QColor(19, 22, 30, 240));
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

  // Curved concentric lens collar physically wrapped around the bottom 124° of the gimbal.
  DrawLensCollar(painter, scene, hover, amber);

  // Only show the face name when hovering an orbital node (no permanent AZ/EL text).
  if (hover.part == Part::Face && hover.face >= 0 && hover.face < 6) {
    const QPointF badgePos(center.x(), center.y() + static_cast<double>(scene.collarOuterRadius) + 10.0);
    DrawTextCentered(painter, badgePos, QString::fromLatin1(viewcube::kFaces[hover.face].label),
                     amber, 7.4, QFont::DemiBold, 0.6);
  }

  painter.restore();
}

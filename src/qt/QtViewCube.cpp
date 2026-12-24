#include "QtViewCube.hpp"

#include "QtTheme.hpp"

#include <QFont>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QRadialGradient>

#include <algorithm>
#include <cmath>
#include <iterator>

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

QColor WithAlpha(QColor color, double alpha) {
  color.setAlphaF(static_cast<float>(std::clamp(alpha, 0.0, 1.0)));
  return color;
}

QColor Mix(const QColor& a, const QColor& b, double t) {
  const auto part = [t](int x, int y) { return static_cast<int>(std::lround(x + (y - x) * t)); };
  return {part(a.red(), b.red()), part(a.green(), b.green()), part(a.blue(), b.blue())};
}

// A great circle through the poles and two opposite level nodes; its near half is drawn stronger than its far half.
void DrawMeridian(QPainter& painter, const QPointF& center, const viewcube::AxisNode& level,
                  const viewcube::AxisNode& pole) {
  constexpr int kSteps = 72;
  const QPointF a = ToQt(level.at) - center, b = ToQt(pole.at) - center;
  painter.setBrush(Qt::NoBrush);
  QPointF from = center + a;
  for (int i = 1; i <= kSteps; ++i) {
    const double t = 2.0 * kPi * i / kSteps, c = std::cos(t), s = std::sin(t);
    const QPointF to = center + a * c + b * s;
    const double depth = level.depth * c + pole.depth * s;
    painter.setPen(QPen(QColor(126, 131, 142, static_cast<int>(std::lround(38.0 + 30.0 * depth))), 0.9,
                        Qt::SolidLine, Qt::FlatCap));
    painter.drawLine(from, to);
    from = to;
  }
}

// The level plane through the hub: a glass disc, its rim with degree ticks, and the north mark. The plane holds the
// hub, so a point part way along a spoke is that part of the spoke on screen too.
void DrawHorizon(QPainter& painter, const viewcube::Scene& scene, const QPointF& center, bool belowHorizon,
                 const QColor& accent) {
  constexpr int kSegments = viewcube::Scene::kRingSegments;
  QPolygonF ring;
  for (const auto& p : scene.ring) ring << ToQt(p);
  painter.setPen(Qt::NoPen);
  painter.setBrush(belowHorizon ? QColor(88, 46, 36, 95) : QColor(58, 62, 73, 105));
  painter.drawPolygon(ring);
  painter.setPen(QPen(belowHorizon ? QColor(214, 126, 98, 190) : QColor(118, 123, 134, 190), 1.15));
  painter.setBrush(Qt::NoBrush);
  painter.drawPolygon(ring);

  // Edge-on the ticks crowd into a smear, so they go as the ring closes.
  const double open = std::clamp((std::fabs(std::sin(scene.cameraElevationDeg * kDeg)) - 0.08) / 0.25, 0.0, 1.0);
  if (open > 0.0)
    for (int i = 0; i < kSegments; i += 2) {
      const bool cardinal = i % (kSegments / 4) == 0, major = i % 6 == 0;
      const double part = cardinal ? 0.11 : major ? 0.075 : 0.045;
      const QColor col = belowHorizon ? QColor(214, 134, 108) : QColor(150, 155, 166);
      painter.setPen(QPen(WithAlpha(col, (cardinal ? 0.75 : major ? 0.5 : 0.32) * open), cardinal ? 1.2 : 0.85,
                          Qt::SolidLine, Qt::FlatCap));
      painter.drawLine(center + (ring[i] - center) * (1.0 - part), ring[i]);
    }

  // North: a mark lying in the plane with its point on the rim. ring[0] is north, ring[18] east.
  const QPointF north = ring[0] - center, east = ring[kSegments / 4] - center;
  painter.setPen(Qt::NoPen);
  painter.setBrush(accent);
  painter.drawPolygon(QPolygonF({center + north * 1.0, center + north * 0.85 + east * 0.085,
                                 center + north * 0.85 - east * 0.085}));
}

}  // namespace

void PaintViewCube(QPainter& painter, const viewcube::Scene& scene, const viewcube::Hit& hover) {
  using viewcube::Part;
  const QtAccent& accent = QtAccentFor(true);
  const QColor amber(accent.strong);  // #f29b44
  const QPointF center = ToQt(scene.center);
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

  // 2. Subtle vertical meridian rings.
  const auto nodeOf = [&](int face) -> const viewcube::AxisNode& {
    return *std::find_if(std::begin(scene.nodes), std::end(scene.nodes),
                         [face](const viewcube::AxisNode& n) { return n.face == face; });
  };
  DrawMeridian(painter, center, nodeOf(3), nodeOf(0));
  DrawMeridian(painter, center, nodeOf(5), nodeOf(0));

  // 3. Paint the 6 orbital nodes from scene.nodes (exact same coordinates as viewcube::HitTest). A node loses size
  // and strength with its distance from the eye.
  const QColor glass(17, 20, 27);
  auto drawNode = [&](const viewcube::AxisNode& node) {
    const FaceVisual vis = VisualForFace(node.face);
    const QPointF screen = ToQt(node.at);
    const bool isHot = hover.part == Part::Face && hover.face == node.face;
    const double shown = isHot ? 1.0 : node.shown;
    if (shown <= 0.0) return;
    const QPointF vec = screen - center;
    const double dist = std::hypot(vec.x(), vec.y());
    const bool solid = isHot || node.positive;
    const double near = 0.5 + 0.5 * node.depth;  // 0 far, 1 near
    const double orbR = isHot ? 10.5 : (solid ? 8.8 : 7.6) * (0.86 + 0.18 * near);
    const QColor color = isHot ? amber : Mix(glass, vis.color, 0.68 + 0.32 * near);

    painter.setOpacity(shown);
    if (dist > orbR + 3.5) {
      const QPointF u = vec / dist;
      painter.setPen(QPen(WithAlpha(color, solid ? 0.85 : 0.5), isHot ? 2.2 : solid ? 1.8 : 1.2, Qt::SolidLine,
                          Qt::FlatCap));
      painter.drawLine(center + u * 3.5, screen - u * orbR);
    }
    if (solid) {
      const double auraR = orbR + (isHot ? 6.0 : 4.0);
      QRadialGradient aura(screen, auraR);
      aura.setColorAt(0.0, WithAlpha(color, isHot ? 0.45 : 0.22));
      aura.setColorAt(1.0, WithAlpha(color, 0.0));
      painter.setPen(Qt::NoPen);
      painter.setBrush(aura);
      painter.drawEllipse(screen, auraR, auraR);
    }
    // A dark edge keeps a node apart from the one it passes in front of.
    painter.setPen(Qt::NoPen);
    painter.setBrush(glass);
    painter.drawEllipse(screen, orbR + 1.2, orbR + 1.2);
    painter.setPen(solid ? (isHot ? QPen(QColor("#fff2de"), 1.5) : QPen(Qt::NoPen)) : QPen(color, 1.3));
    painter.setBrush(solid ? color : Mix(glass, vis.color, 0.10));
    painter.drawEllipse(screen, orbR, orbR);
    DrawTextCentered(painter, screen, QString::fromLatin1(vis.shortLabel), solid ? QColor("#12141a") : color,
                     isHot ? 8.0 : solid ? 7.4 : 6.6, solid ? QFont::Bold : QFont::DemiBold, 0.2);
    painter.setOpacity(1.0);
  };

  // The pole on the far side of the level plane shows through it, so it goes first.
  const auto beyondPlane = [&](const viewcube::AxisNode& node) {
    return belowHorizon ? node.nz > 0.5 : node.nz < -0.5;
  };
  for (const auto& node : scene.nodes)
    if (beyondPlane(node)) drawNode(node);
  DrawHorizon(painter, scene, center, belowHorizon, amber);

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
    if (beyondPlane(node)) continue;
    if (node.depth >= 0.0) drawHub();
    drawNode(node);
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

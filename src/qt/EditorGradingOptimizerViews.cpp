// Issue #813: the four views of the Grading Optimization window. See EditorGradingOptimizerViews.hpp.

#include "EditorGradingOptimizerViews.hpp"

#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Qt/QtTheme.hpp>

#include <QApplication>
#include <QFontMetricsF>
#include <QImage>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>
#include <vector>

namespace gradingopt {

using GoSurvey::Terrain::GradingOptimizationPhase;
using GoSurvey::Terrain::GradingOptimizationPicture;
using GoSurvey::Terrain::GradingOptimizationStep;
using GoSurvey::Terrain::GradingPonding;

bool IsDark() { return !qApp->property("cadLightTheme").toBool(); }

Palette ThemePalette() {
  const bool dark = IsDark();
  const QtAccent& a = QtAccentFor(dark);
  if (dark)
    return {QColor("#1b1f22"), QColor("#2c3338"), QColor("#e6e9eb"), QColor("#8f9aa1"), QColor(a.strong),
            QColor(a.warn),    QColor("#e5573f"), QColor("#3f8fe0"), QColor("#d9d3c3"), QColor("#9c7a52"),
            QColor(a.strong),  QColor("#7d878d"), QColor("#3fd0e0")};
  return {QColor("#fbfaf7"), QColor("#e3e0d8"), QColor("#22272b"), QColor("#66717a"), QColor(a.strong),
          QColor(a.warn),    QColor("#c8402a"), QColor("#2a72c0"), QColor("#efe9da"), QColor("#8a6a44"),
          QColor(a.strong),  QColor("#9aa3a9"), QColor("#0f9fb3")};
}

QColor Mix(const QColor& a, const QColor& b, double t) {
  t = std::clamp(t, 0.0, 1.0);
  return QColor::fromRgbF(static_cast<float>(a.redF() + (b.redF() - a.redF()) * t),
                          static_cast<float>(a.greenF() + (b.greenF() - a.greenF()) * t),
                          static_cast<float>(a.blueF() + (b.blueF() - a.blueF()) * t),
                          static_cast<float>(a.alphaF() + (b.alphaF() - a.alphaF()) * t));
}

QString PhaseName(GradingOptimizationPhase phase) {
  switch (phase) {
    case GradingOptimizationPhase::Start: return "Start";
    case GradingOptimizationPhase::Estimate: return "Estimate";
    case GradingOptimizationPhase::Bracket: return "Bracket";
    case GradingOptimizationPhase::Narrow: return "Narrow";
  }
  return {};
}

QColor PhaseColor(GradingOptimizationPhase phase, const Palette& p) {
  switch (phase) {
    case GradingOptimizationPhase::Start: return p.muted;
    case GradingOptimizationPhase::Estimate: return p.accent;
    case GradingOptimizationPhase::Bracket: return p.warn;
    case GradingOptimizationPhase::Narrow: return QColor("#4fb59c");
  }
  return p.muted;
}

QString Signed(double value, int decimals) {
  if (std::abs(value) < 0.5 * std::pow(10.0, -decimals)) value = 0.0;
  return (value > 0.0 ? "+" : "") + QString::number(value, 'f', decimals);
}

// "2 low areas · deepest 1.12 ft over 2300 ft²".
QString PondNote(const GradingPonding& ponding) {
  if (ponding.ponds.empty()) return {};
  const auto& deepest = ponding.ponds.front();
  const int n = static_cast<int>(ponding.ponds.size());
  return (n == 1 ? QString("1 low area") : QString::number(n) + " low areas") + " · deepest " +
         QString::number(deepest.maxDepthFt, 'f', 2) + " ft over " + QString::number(deepest.areaFt2, 'f', 0) + " ft²";
}

QString Yd3(double ft3, int decimals) { return Signed(ft3 / kCubicFeetPerCubicYard, decimals).remove('+') + " yd³"; }

// A round number near `span / divisions` for axis ticks: 1, 2 or 5 times a power of ten.
double NiceStep(double span, int divisions) {
  if (!(span > 0.0)) return 1.0;
  const double raw = span / divisions;
  const double power = std::pow(10.0, std::floor(std::log10(raw)));
  const double f = raw / power;
  return (f < 1.5 ? 1.0 : f < 3.5 ? 2.0 : f < 7.5 ? 5.0 : 10.0) * power;
}

namespace {

// A label in a rounded box with a short leader to the point it names.
void DrawCallout(QPainter& g, QPointF at, QPointF shift, const QString& title, const QString& detail,
                 const QColor& swatch, const Palette& p) {
  QFont bold = g.font();
  bold.setBold(true);
  const QFontMetricsF fb(bold), fm(g.font());
  const double w = std::max(fb.horizontalAdvance(title) + (swatch.isValid() ? 16 : 0), fm.horizontalAdvance(detail)) + 16;
  const double h = detail.isEmpty() ? fb.height() + 8 : fb.height() + fm.height() + 8;
  const QRectF box(at.x() + shift.x() - w / 2, at.y() + shift.y() - h / 2, w, h);
  g.save();
  g.setRenderHint(QPainter::Antialiasing);
  g.setPen(QPen(p.text, 1));
  g.drawLine(at, QPointF(std::clamp(at.x(), box.left(), box.right()), std::clamp(at.y(), box.top(), box.bottom())));
  g.setBrush(p.text);
  g.drawEllipse(at, 2.5, 2.5);
  QColor back = p.canvas;
  back.setAlphaF(0.9f);
  g.setBrush(back);
  g.setPen(QPen(swatch.isValid() ? swatch : p.grid, 1.2));
  g.drawRoundedRect(box, 5, 5);
  double x = box.left() + 8;
  if (swatch.isValid()) {
    g.setPen(Qt::NoPen);
    g.setBrush(swatch);
    g.drawRoundedRect(QRectF(x, box.top() + 4 + (fb.height() - 10) / 2, 10, 10), 2, 2);
    x += 16;
  }
  g.setFont(bold);
  g.setPen(p.text);
  g.drawText(QRectF(x, box.top() + 4, box.right() - x, fb.height()), Qt::AlignLeft | Qt::AlignVCenter, title);
  if (!detail.isEmpty()) {
    QFont normal = bold;
    normal.setBold(false);
    g.setFont(normal);
    g.setPen(p.muted);
    g.drawText(QRectF(box.left() + 8, box.top() + 4 + fb.height(), w - 16, fm.height()), Qt::AlignLeft, detail);
  }
  g.restore();
}

// What the colours and lines mean, in words, along the bottom of a view.
void DrawMeaningLegend(QPainter& g, const QRect& r, bool showStart, bool showWater, const Palette& p) {
  g.save();
  g.setRenderHint(QPainter::Antialiasing);
  const QFontMetrics fm(g.font());
  double x = r.left() + 12;
  const double y = r.bottom() - 16;
  const auto chip = [&](const QColor& c, const QString& text) {
    g.setPen(Qt::NoPen);
    g.setBrush(c);
    g.drawRoundedRect(QRectF(x, y - 5, 12, 10), 2, 2);
    g.setPen(p.text);
    g.drawText(QPointF(x + 18, y + 4), text);
    x += 18 + fm.horizontalAdvance(text) + 18;
  };
  chip(p.fill, "Fill: above the ground, soil brought in");
  chip(p.cut, "Cut: below the ground, soil dug out");
  if (showWater) chip(p.water, "Water: no way out");
  if (showStart) {
    g.setPen(QPen(p.ghost, 1.4, Qt::DashLine));
    g.drawLine(QPointF(x, y), QPointF(x + 18, y));
    g.setPen(p.text);
    g.drawText(QPointF(x + 24, y + 4), "Where it started");
  }
  g.restore();
}

void DrawPanelTitle(QPainter& g, const QRect& r, const QString& title, const QString& note, const Palette& p) {
  QFont f = g.font();
  f.setBold(true);
  g.setFont(f);
  g.setPen(p.text);
  g.drawText(r.adjusted(10, 6, -10, 0), Qt::AlignLeft | Qt::AlignTop, title);
  f.setBold(false);
  g.setFont(f);
  g.setPen(p.muted);
  g.drawText(r.adjusted(10, 6, -10, 0), Qt::AlignRight | Qt::AlignTop, note);
}

// 3D view: the ground as shaded terrain and the grading group as a slab that rises or sinks into it. Fill and cut
// are the walls and tops between the two, coloured and labelled. Drag to turn it; double-click to reset.
class SiteView final : public QWidget {
public:
  explicit SiteView(const Scene& scene, QWidget* parent) : QWidget(parent), m_Scene(scene) {
    setMinimumSize(320, 240);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setCursor(Qt::OpenHandCursor);
    setToolTip("Drag to turn the view. Double-click to reset it.");
  }

protected:
  void mousePressEvent(QMouseEvent* e) override {
    m_Drag = e->position();
    m_Dragging = true;
    setCursor(Qt::ClosedHandCursor);
  }
  void mouseMoveEvent(QMouseEvent* e) override {
    if (!m_Dragging) return;
    const QPointF d = e->position() - m_Drag;
    m_Drag = e->position();
    m_Azimuth += d.x() * 0.4;
    m_Elevation = std::clamp(m_Elevation + d.y() * 0.3, 12.0, 85.0);
    update();
  }
  void mouseReleaseEvent(QMouseEvent*) override {
    m_Dragging = false;
    setCursor(Qt::OpenHandCursor);
  }
  void mouseDoubleClickEvent(QMouseEvent*) override {
    m_Azimuth = kAzimuth;
    m_Elevation = kElevation;
    update();
  }

  void paintEvent(QPaintEvent*) override {
    const Palette p = ThemePalette();
    QPainter g(this);
    g.fillRect(rect(), p.canvas);
    if (!m_Scene.picture || m_Scene.picture->cols == 0) {
      g.setPen(p.muted);
      g.drawText(rect(), Qt::AlignCenter, "Sampling the surfaces…");
      DrawPanelTitle(g, rect(), "3D view", "", p);
      return;
    }
    EnsureMesh();
    const Mesh& m = m_Mesh;
    const double off = m_Scene.offset;
    double offLo = std::min(0.0, off), offHi = std::max(0.0, off);
    for (const auto& s : m_Scene.steps) {
      offLo = std::min(offLo, s.elevationOffset);
      offHi = std::max(offHi, s.elevationOffset);
    }
    const double zLo = std::min(m.groundMin, m.designMin + offLo), zHi = std::max(m.groundMax, m.designMax + offHi);
    const double zMid = 0.5 * (zLo + zHi);
    const double az = m_Azimuth * kRadPerDeg, el = m_Elevation * kRadPerDeg;
    const double ca = std::cos(az), sa = std::sin(az), se = std::sin(el), ce = std::cos(el);
    const double exag = m.exaggeration;
    const auto raw = [&](double x, double y, double z) {
      const double dx = x - m.cx, dy = y - m.cy;
      return QPointF(dx * ca - dy * sa, -(dx * sa + dy * ca) * se - (z - zMid) * exag * ce);
    };
    const auto depthOf = [&](double x, double y) { return (x - m.cx) * sa + (y - m.cy) * ca; };  // larger is farther

    // Fit the whole site at its lowest and highest to the panel, so the model does not jump as the pad moves.
    double u0 = 1e300, u1 = -1e300, v0 = 1e300, v1 = -1e300;
    for (const double x : {m.x0, m.x1})
      for (const double y : {m.y0, m.y1})
        for (const double z : {zLo, zHi}) {
          const QPointF q = raw(x, y, z);
          u0 = std::min(u0, q.x());
          u1 = std::max(u1, q.x());
          v0 = std::min(v0, q.y());
          v1 = std::max(v1, q.y());
        }
    const QRectF area = QRectF(rect()).adjusted(20, 34, -20, -40);
    const double k = std::min(area.width() / std::max(u1 - u0, 1e-9), area.height() / std::max(v1 - v0, 1e-9));
    const QPointF origin(area.center().x() - k * (u0 + u1) / 2, area.center().y() - k * (v0 + v1) / 2);
    const auto P = [&](int i, int j, double z) {
      const QPointF q = raw(m.xs[static_cast<size_t>(i)], m.ys[static_cast<size_t>(j)], z);
      return QPointF(origin.x() + k * q.x(), origin.y() + k * q.y());
    };
    const auto G = [&](int i, int j) { return static_cast<double>(m.gz[static_cast<size_t>(j * m.nx + i)]); };
    const auto D = [&](int i, int j) { return static_cast<double>(m.dz[static_cast<size_t>(j * m.nx + i)]); };
    const auto hasGround = [&](int i, int j) {
      return i >= 0 && j >= 0 && i + 1 < m.nx && j + 1 < m.ny && std::isfinite(G(i, j)) && std::isfinite(G(i + 1, j)) &&
             std::isfinite(G(i, j + 1)) && std::isfinite(G(i + 1, j + 1));
    };
    const auto isPad = [&](int i, int j) {
      return hasGround(i, j) && std::isfinite(D(i, j)) && std::isfinite(D(i + 1, j)) && std::isfinite(D(i, j + 1)) &&
             std::isfinite(D(i + 1, j + 1));
    };

    // Back to front.
    std::vector<std::pair<double, int>> order;
    order.reserve(static_cast<size_t>((m.nx - 1) * (m.ny - 1)));
    for (int j = 0; j + 1 < m.ny; ++j)
      for (int i = 0; i + 1 < m.nx; ++i)
        if (hasGround(i, j))
          order.emplace_back(depthOf(0.5 * (m.xs[static_cast<size_t>(i)] + m.xs[static_cast<size_t>(i + 1)]),
                                     0.5 * (m.ys[static_cast<size_t>(j)] + m.ys[static_cast<size_t>(j + 1)])),
                             j * m.nx + i);
    std::sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first > b.first; });

    const bool dark = IsDark();
    const QColor earthLow = dark ? QColor("#4a4034") : QColor("#a8936f");
    const QColor earthHigh = dark ? QColor("#a39477") : QColor("#f1e8d4");
    const double lx = -0.45, ly = 0.55, lz = 0.70;  // light from the north-west, high
    const auto shade = [&](int i, int j, double z00, double z10, double z01) {
      const double cw = m.xs[static_cast<size_t>(i + 1)] - m.xs[static_cast<size_t>(i)];
      const double chh = m.ys[static_cast<size_t>(j + 1)] - m.ys[static_cast<size_t>(j)];
      const double nx = -(z10 - z00) * exag * chh, ny = -(z01 - z00) * exag * cw, nz = cw * chh;
      const double len = std::sqrt(nx * nx + ny * ny + nz * nz);
      return std::clamp((nx * lx + ny * ly + nz * lz) / std::max(len, 1e-12), 0.0, 1.0);
    };
    const double scale = std::max(m_Scene.depthScale, 1e-6);
    const auto depthColor = [&](double d) {
      const double t = std::pow(std::min(1.0, std::abs(d) / scale), 0.75);
      return Mix(p.neutral, d > 0 ? p.fill : p.cut, 0.2 + 0.8 * t);
    };

    g.setRenderHint(QPainter::Antialiasing, false);
    double fillX = 0, fillY = 0, fillZ = 0, cutX = 0, cutY = 0, cutZ = 0, padX = 0, padY = 0, padZ = 0;
    int fillN = 0, cutN = 0, padN = 0;
    std::vector<std::pair<QPointF, QPointF>> startOutline;
    // Standing water: a flat sheet at each wet node's water level, over whatever is beneath it.
    const auto& water = m_Scene.ponding.waterDepth;
    const auto wet = [&](int i, int j) {
      const size_t s = m.src[static_cast<size_t>(j * m.nx + i)];
      return s < water.size() ? static_cast<double>(water[s]) : 0.0;
    };
    const auto surfaceZ = [&](int i, int j) { return std::isfinite(D(i, j)) ? D(i, j) + off : G(i, j); };
    QColor waterColor = p.water;
    waterColor.setAlphaF(0.82f);
    const auto drawWater = [&](int i, int j) {
      if (water.empty()) return;
      const double w00 = wet(i, j), w10 = wet(i + 1, j), w11 = wet(i + 1, j + 1), w01 = wet(i, j + 1);
      if (w00 <= 0 && w10 <= 0 && w11 <= 0 && w01 <= 0) return;
      g.setPen(Qt::NoPen);
      g.setBrush(waterColor);
      g.drawPolygon(QPolygonF{P(i, j, surfaceZ(i, j) + w00), P(i + 1, j, surfaceZ(i + 1, j) + w10),
                              P(i + 1, j + 1, surfaceZ(i + 1, j + 1) + w11), P(i, j + 1, surfaceZ(i, j + 1) + w01)});
    };
    for (const auto& [depth, id] : order) {
      (void)depth;
      const int i = id % m.nx, j = id / m.nx;
      if (!isPad(i, j)) {
        const double s = shade(i, j, G(i, j), G(i + 1, j), G(i, j + 1));
        const QColor c = Mix(earthLow, earthHigh, s);
        g.setPen(QPen(c, 1));
        g.setBrush(c);
        g.drawPolygon(QPolygonF{P(i, j, G(i, j)), P(i + 1, j, G(i + 1, j)), P(i + 1, j + 1, G(i + 1, j + 1)),
                                P(i, j + 1, G(i, j + 1))});
        drawWater(i, j);
        continue;
      }
      // The pad's top, coloured by how far it sits above (fill) or below (cut) the ground.
      const double d = 0.25 * (D(i, j) + D(i + 1, j) + D(i, j + 1) + D(i + 1, j + 1) - G(i, j) - G(i + 1, j) -
                               G(i, j + 1) - G(i + 1, j + 1)) + off;
      const double s = shade(i, j, D(i, j), D(i + 1, j), D(i, j + 1));
      const QColor top = Mix(depthColor(d), QColor(Qt::black), 0.25 * (1.0 - s));
      g.setPen(QPen(top, 1));
      g.setBrush(top);
      g.drawPolygon(QPolygonF{P(i, j, D(i, j) + off), P(i + 1, j, D(i + 1, j) + off),
                              P(i + 1, j + 1, D(i + 1, j + 1) + off), P(i, j + 1, D(i, j + 1) + off)});
      const double cx = 0.5 * (m.xs[static_cast<size_t>(i)] + m.xs[static_cast<size_t>(i + 1)]);
      const double cy = 0.5 * (m.ys[static_cast<size_t>(j)] + m.ys[static_cast<size_t>(j + 1)]);
      const double cz = 0.25 * (D(i, j) + D(i + 1, j) + D(i, j + 1) + D(i + 1, j + 1)) + off;
      padX += cx, padY += cy, padZ += cz, ++padN;
      if (d > 0) fillX += cx, fillY += cy, fillZ += cz, ++fillN;
      else cutX += cx, cutY += cy, cutZ += cz, ++cutN;

      // Walls where the pad ends: the face of the fill (seen from outside) or of the cut (seen from inside).
      struct Edge { int ai, aj, bi, bj, ni, nj; double ox, oy; };
      const Edge edges[4] = {{i, j, i + 1, j, i, j - 1, 0, -1},
                             {i + 1, j, i + 1, j + 1, i + 1, j, 1, 0},
                             {i + 1, j + 1, i, j + 1, i, j + 1, 0, 1},
                             {i, j + 1, i, j, i - 1, j, -1, 0}};
      for (const Edge& e : edges) {
        if (isPad(e.ni, e.nj)) continue;
        const double da = D(e.ai, e.aj) + off - G(e.ai, e.aj), db = D(e.bi, e.bj) + off - G(e.bi, e.bj);
        startOutline.emplace_back(P(e.ai, e.aj, D(e.ai, e.aj)), P(e.bi, e.bj, D(e.bi, e.bj)));
        const bool facesViewer = e.ox * sa + e.oy * ca < 0.0;
        const bool fillWall = da + db > 0.0;
        if (fillWall != facesViewer) continue;
        QColor c = Mix(fillWall ? p.fill : p.cut, QColor(Qt::black), facesViewer ? 0.25 : 0.4);
        g.setPen(QPen(c, 1));
        g.setBrush(c);
        g.drawPolygon(QPolygonF{P(e.ai, e.aj, D(e.ai, e.aj) + off), P(e.bi, e.bj, D(e.bi, e.bj) + off),
                                P(e.bi, e.bj, G(e.bi, e.bj)), P(e.ai, e.aj, G(e.ai, e.aj))});
      }
      drawWater(i, j);
    }

    g.setRenderHint(QPainter::Antialiasing);
    // The section line A-A', draped on whatever is on top along it.
    {
      const auto& pic = *m_Scene.picture;
      QPolygonF line;
      for (size_t n = 0; n < pic.sectionX.size(); ++n) {
        double z = pic.sectionGroundZ[n];
        if (std::isfinite(pic.sectionDesignZ[n])) z = pic.sectionDesignZ[n] + off;
        if (!std::isfinite(z)) continue;
        const QPointF q = raw(pic.sectionX[n], pic.sectionY, z);
        line << QPointF(origin.x() + k * q.x(), origin.y() + k * q.y());
      }
      if (line.size() > 1) {
        g.setPen(QPen(p.accent, 1.6, Qt::DashLine));
        g.setBrush(Qt::NoBrush);
        g.drawPolyline(line);
        g.setPen(p.accent);
        g.drawText(line.front() + QPointF(-14, -4), "A");
        g.drawText(line.back() + QPointF(4, -4), "A′");
      }
    }
    if (std::abs(off) > 1e-3) {
      g.setPen(QPen(p.ghost, 1.3, Qt::DashLine));
      for (const auto& [a, b] : startOutline) g.drawLine(a, b);
    }

    // Labels, placed from the model so they follow it as it turns.
    const auto at = [&](double x, double y, double z) {
      const QPointF q = raw(x, y, z);
      return QPointF(origin.x() + k * q.x(), origin.y() + k * q.y());
    };
    const GradingOptimizationStep* last = m_Scene.steps.empty() ? nullptr : &m_Scene.steps.back();
    if (fillN > 0)
      DrawCallout(g, at(fillX / fillN, fillY / fillN, fillZ / fillN), QPointF(-90, -50), "Fill",
                  last ? Yd3(last->volumes.fillFt3, m_Scene.precision) + " brought in" : QString(), p.fill, p);
    if (cutN > 0)
      DrawCallout(g, at(cutX / cutN, cutY / cutN, cutZ / cutN), QPointF(90, -50), "Cut",
                  last ? Yd3(last->volumes.cutFt3, m_Scene.precision) + " dug out" : QString(), p.cut, p);
    if (!m_Scene.ponding.ponds.empty()) {
      const auto& pond = m_Scene.ponding.ponds.front();
      DrawCallout(g, at(pond.centroidX, pond.centroidY, pond.waterElevation), QPointF(0, 60), "Holds water",
                  PondNote(m_Scene.ponding), p.water, p);
    }
    if (padN > 0) {
      const QString move = std::abs(off) < 5e-4 ? QString("where it is now")
                                                : (off > 0 ? "raised " : "lowered ") + QString::number(std::abs(off), 'f', 2) + " ft";
      DrawCallout(g, at(padX / padN, padY / padN, padZ / padN), QPointF(0, -k * (v1 - v0) * 0.28 - 20),
                  m_Scene.groupName.isEmpty() ? "Grading group" : m_Scene.groupName, move, QColor(), p);
    }
    // Name the ground at the nearest corner of the site.
    {
      double best = 1e300, bx = m.x0, by = m.y0;
      for (const double x : {m.x0, m.x1})
        for (const double y : {m.y0, m.y1})
          if (depthOf(x, y) < best) best = depthOf(x, y), bx = x, by = y;
      const double fx = bx + (m.cx - bx) * 0.12, fy = by + (m.cy - by) * 0.12;
      const int gi = std::clamp(static_cast<int>((fx - m.x0) / (m.x1 - m.x0) * (m.nx - 1)), 0, m.nx - 1);
      const int gj = std::clamp(static_cast<int>((fy - m.y0) / (m.y1 - m.y0) * (m.ny - 1)), 0, m.ny - 1);
      if (std::isfinite(G(gi, gj)))
        DrawCallout(g, at(fx, fy, G(gi, gj)), QPointF(-150, -24),
                    m_Scene.groundName.isEmpty() ? "Ground" : m_Scene.groundName, "existing ground", QColor(), p);
    }

    DrawMeaningLegend(g, rect(), std::abs(off) > 1e-3, !m_Scene.ponding.ponds.empty(), p);
    DrawPanelTitle(g, rect(), "3D view",
                   "heights exaggerated ×" + QString::number(exag, 'g', 3) + " · drag to turn · double-click to reset", p);
  }

private:
  static constexpr double kAzimuth = 30.0, kElevation = 32.0, kRadPerDeg = 3.14159265358979323846 / 180.0;

  struct Mesh {
    std::shared_ptr<const GradingOptimizationPicture> source;
    int nx = 0, ny = 0;
    std::vector<double> xs, ys;
    std::vector<float> gz, dz;
    std::vector<size_t> src;  // the picture cell each node samples
    double x0 = 0, x1 = 0, y0 = 0, y1 = 0, cx = 0, cy = 0;
    double groundMin = 0, groundMax = 0, designMin = 0, designMax = 0, exaggeration = 1;
  };

  // A coarser grid of the picture, about 90 cells across, with a height exaggeration that keeps relief visible.
  void EnsureMesh() {
    if (m_Mesh.source == m_Scene.picture) return;
    const GradingOptimizationPicture& pic = *m_Scene.picture;
    Mesh m;
    m.source = m_Scene.picture;
    const int stride = std::max(1, (std::max(pic.cols, pic.rows) + 89) / 90);
    m.nx = (pic.cols + stride - 1) / stride;
    m.ny = (pic.rows + stride - 1) / stride;
    const double cw = (pic.x1 - pic.x0) / pic.cols, ch = (pic.y1 - pic.y0) / pic.rows;
    for (int i = 0; i < m.nx; ++i) m.xs.push_back(pic.x0 + (std::min(i * stride, pic.cols - 1) + 0.5) * cw);
    for (int j = 0; j < m.ny; ++j) m.ys.push_back(pic.y0 + (std::min(j * stride, pic.rows - 1) + 0.5) * ch);
    m.x0 = m.xs.front();
    m.x1 = m.xs.back();
    m.y0 = m.ys.front();
    m.y1 = m.ys.back();
    m.cx = 0.5 * (m.x0 + m.x1);
    m.cy = 0.5 * (m.y0 + m.y1);
    m.groundMin = m.designMin = 1e300;
    m.groundMax = m.designMax = -1e300;
    for (int j = 0; j < m.ny; ++j)
      for (int i = 0; i < m.nx; ++i) {
        const size_t src = static_cast<size_t>(std::min(j * stride, pic.rows - 1)) * static_cast<size_t>(pic.cols) +
                           static_cast<size_t>(std::min(i * stride, pic.cols - 1));
        const float gzv = pic.groundZ[src], dzv = pic.designZ[src];
        m.src.push_back(src);
        m.gz.push_back(gzv);
        m.dz.push_back(dzv);
        if (std::isfinite(gzv)) m.groundMin = std::min(m.groundMin, double(gzv)), m.groundMax = std::max(m.groundMax, double(gzv));
        if (std::isfinite(dzv)) m.designMin = std::min(m.designMin, double(dzv)), m.designMax = std::max(m.designMax, double(dzv));
      }
    if (m.groundMin > m.groundMax) m.groundMin = m.groundMax = 0;
    if (m.designMin > m.designMax) m.designMin = m.designMax = m.groundMin;
    // Relief as a fifth of the site's width reads well; round the factor to 1, 2 or 5 times a power of ten.
    const double relief = std::max({m.groundMax, m.designMax}) - std::min({m.groundMin, m.designMin});
    const double want = std::clamp(0.2 * std::max(m.x1 - m.x0, m.y1 - m.y0) / std::max(relief, 0.5), 1.0, 50.0);
    const double power = std::pow(10.0, std::floor(std::log10(want)));
    const double f = want / power;
    m.exaggeration = (f >= 5 ? 5.0 : f >= 2 ? 2.0 : 1.0) * power;
    m_Mesh = std::move(m);
  }

  const Scene& m_Scene;
  Mesh m_Mesh;
  double m_Azimuth = kAzimuth, m_Elevation = kElevation;
  QPointF m_Drag;
  bool m_Dragging = false;
};

// Plan view: cut and fill depth over the pad, hillshaded ground around it, the grade-break line, the section line.
class PlanView final : public QWidget {
public:
  explicit PlanView(const Scene& scene, QWidget* parent) : QWidget(parent), m_Scene(scene) {
    setMinimumSize(320, 240);
    setAttribute(Qt::WA_OpaquePaintEvent);
  }

protected:
  void paintEvent(QPaintEvent*) override {
    const Palette p = ThemePalette();
    QPainter g(this);
    g.fillRect(rect(), p.canvas);
    g.setRenderHint(QPainter::Antialiasing);
    const auto& pic = m_Scene.picture;
    if (!pic || pic->cols == 0) {
      g.setPen(p.muted);
      g.drawText(rect(), Qt::AlignCenter, "Sampling the surfaces…");
      DrawPanelTitle(g, rect(), "Plan", "cut and fill depth", p);
      return;
    }
    const QRectF area = QRectF(rect()).adjusted(14, 30, -14, -66);
    const double w = pic->x1 - pic->x0, h = pic->y1 - pic->y0;
    const double scale = std::min(area.width() / w, area.height() / h);
    const QRectF image(area.center().x() - w * scale / 2, area.center().y() - h * scale / 2, w * scale, h * scale);

    g.drawImage(image, Render(p));
    g.setPen(QPen(p.grid, 1));
    g.setBrush(Qt::NoBrush);
    g.drawRect(image);

    // The section line A-A'.
    const double sy = image.bottom() - (pic->sectionY - pic->y0) * scale;
    g.setPen(QPen(p.accent, 1.4, Qt::DashLine));
    g.drawLine(QPointF(image.left(), sy), QPointF(image.right(), sy));
    g.setPen(p.accent);
    g.drawText(QPointF(image.left() + 4, sy - 5), "A");
    g.drawText(QPointF(image.right() - 12, sy - 5), "A′");

    DrawLabels(g, image, p);
    DrawScaleBar(g, image, scale, p);
    DrawLegend(g, p);
    DrawMeaningLegend(g, rect(), false, !m_Scene.ponding.ponds.empty(), p);
    DrawPanelTitle(g, rect(), "Plan",
                   m_Scene.contourInterval > 0
                       ? "cut and fill depth · ground contours every " + QString::number(m_Scene.contourInterval, 'g', 3) + " ft"
                       : "cut and fill depth",
                   p);
  }

private:
  QImage Render(const Palette& p) const {
    const auto& pic = *m_Scene.picture;
    QImage img(pic.cols, pic.rows, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    const double offset = m_Scene.offset;
    const double scale = std::max(m_Scene.depthScale, 1e-6);
    const auto depthAt = [&](int c, int r) {
      const size_t k = static_cast<size_t>(r) * static_cast<size_t>(pic.cols) + static_cast<size_t>(c);
      const float gz = pic.groundZ[k], dz = pic.designZ[k];
      return std::isfinite(gz) && std::isfinite(dz) ? static_cast<double>(dz) + offset - gz
                                                     : std::numeric_limits<double>::quiet_NaN();
    };
    const auto waterAt = [&](int c, int r) {
      const size_t k = static_cast<size_t>(r) * static_cast<size_t>(pic.cols) + static_cast<size_t>(c);
      return k < m_Scene.ponding.waterDepth.size() ? static_cast<double>(m_Scene.ponding.waterDepth[k]) : 0.0;
    };
    const QColor terrainLow = Mix(p.canvas, p.ground, 0.35), terrainHigh = Mix(p.canvas, QColor("#d8cdb8"), 0.55);
    const double interval = m_Scene.contourInterval;
    const auto band = [&](int c, int r) {
      const float z = pic.groundZ[static_cast<size_t>(r) * static_cast<size_t>(pic.cols) + static_cast<size_t>(c)];
      return std::isfinite(z) ? std::floor(z / interval) : std::numeric_limits<double>::quiet_NaN();
    };
    // A ground contour crosses a cell when the contour band changes towards its east or north neighbour.
    const auto onContour = [&](int c, int r) {
      const double here = band(c, r);
      if (!std::isfinite(here)) return false;
      const double e = c + 1 < pic.cols ? band(c + 1, r) : here, n = r + 1 < pic.rows ? band(c, r + 1) : here;
      return (std::isfinite(e) && e != here) || (std::isfinite(n) && n != here);
    };
    const QColor contourOnGround = Mix(terrainLow, p.text, 0.35);
    for (int r = 0; r < pic.rows; ++r) {
      auto* line = reinterpret_cast<QRgb*>(img.scanLine(pic.rows - 1 - r));  // row 0 is south: draw it at the bottom
      for (int c = 0; c < pic.cols; ++c) {
        const double d = depthAt(c, r);
        if (std::isfinite(d)) {
          // The grade break: where the depth changes sign between neighbours, cut meets fill.
          const double right = c + 1 < pic.cols ? depthAt(c + 1, r) : d;
          const double up = r + 1 < pic.rows ? depthAt(c, r + 1) : d;
          if ((std::isfinite(right) && (right > 0) != (d > 0)) || (std::isfinite(up) && (up > 0) != (d > 0))) {
            line[c] = p.accent.rgba();
            continue;
          }
          const double t = std::pow(std::min(1.0, std::abs(d) / scale), 0.75);
          const QColor depth = Mix(p.neutral, d > 0 ? p.fill : p.cut, 0.15 + 0.85 * t);
          line[c] = (interval > 0 && onContour(c, r) ? Mix(depth, p.canvas, 0.3) : depth).rgba();
          if (const double w = waterAt(c, r); w > 0) line[c] = Mix(Mix(depth, p.water, 0.65), p.water, std::min(1.0, w / 1.5)).rgba();
          continue;
        }
        const size_t k = static_cast<size_t>(r) * static_cast<size_t>(pic.cols) + static_cast<size_t>(c);
        const float shade = k < m_Scene.hillshade.size() ? m_Scene.hillshade[k] : std::numeric_limits<float>::quiet_NaN();
        if (!std::isfinite(shade)) continue;
        line[c] = (interval > 0 && onContour(c, r) ? contourOnGround : Mix(terrainLow, terrainHigh, shade)).rgba();
        if (const double w = waterAt(c, r); w > 0) line[c] = Mix(Mix(QColor(line[c]), p.water, 0.65), p.water, std::min(1.0, w / 1.5)).rgba();
      }
    }
    return img;
  }

  // Name what is on the map: the ground, the group, where the fill and the cut are, and north.
  void DrawLabels(QPainter& g, const QRectF& image, const Palette& p) const {
    const auto& pic = *m_Scene.picture;
    double fx = 0, fy = 0, cx = 0, cy = 0, minR = 1e9;
    int fn = 0, cn = 0;
    double padTop = 0, padX = 0;
    int padN = 0;
    for (int r = 0; r < pic.rows; ++r)
      for (int c = 0; c < pic.cols; ++c) {
        const size_t k = static_cast<size_t>(r) * static_cast<size_t>(pic.cols) + static_cast<size_t>(c);
        if (!std::isfinite(pic.groundZ[k]) || !std::isfinite(pic.designZ[k])) continue;
        const double d = pic.designZ[k] + m_Scene.offset - pic.groundZ[k];
        if (d > 0) fx += c, fy += r, ++fn;
        else cx += c, cy += r, ++cn;
        padTop = std::max(padTop, static_cast<double>(r));
        padX += c, ++padN;
        minR = std::min(minR, static_cast<double>(r));
      }
    const auto at = [&](double c, double r) {
      return QPointF(image.left() + (c + 0.5) / pic.cols * image.width(), image.bottom() - (r + 0.5) / pic.rows * image.height());
    };
    const GradingOptimizationStep* last = m_Scene.steps.empty() ? nullptr : &m_Scene.steps.back();
    if (fn > 0)
      DrawCallout(g, at(fx / fn, fy / fn), QPointF(0, 34), "Fill", last ? Yd3(last->volumes.fillFt3, m_Scene.precision) : QString(), p.fill, p);
    if (cn > 0)
      DrawCallout(g, at(cx / cn, cy / cn), QPointF(0, 34), "Cut", last ? Yd3(last->volumes.cutFt3, m_Scene.precision) : QString(), p.cut, p);
    if (!m_Scene.ponding.ponds.empty()) {
      const auto& pond = m_Scene.ponding.ponds.front();
      DrawCallout(g, QPointF(image.left() + (pond.centroidX - pic.x0) / (pic.x1 - pic.x0) * image.width(),
                             image.bottom() - (pond.centroidY - pic.y0) / (pic.y1 - pic.y0) * image.height()),
                  QPointF(0, -40), "Holds water", PondNote(m_Scene.ponding), p.water, p);
    }
    if (padN > 0)
      DrawCallout(g, at(padX / padN, padTop), QPointF(0, -26),
                  m_Scene.groupName.isEmpty() ? "Grading group" : m_Scene.groupName, "", QColor(), p);
    DrawCallout(g, image.topLeft() + QPointF(10, 10), QPointF(70, 14),
                m_Scene.groundName.isEmpty() ? "Ground" : m_Scene.groundName, "existing ground", QColor(), p);
    (void)minR;
    // North arrow.
    const QPointF n = image.topRight() + QPointF(-18, 34);
    g.setPen(Qt::NoPen);
    g.setBrush(p.text);
    g.drawPolygon(QPolygonF{n + QPointF(0, -14), n + QPointF(6, 4), n + QPointF(0, 0), n + QPointF(-6, 4)});
    g.setPen(p.text);
    g.drawText(QRectF(n.x() - 10, n.y() - 32, 20, 16), Qt::AlignCenter, "N");
  }

  void DrawScaleBar(QPainter& g, const QRectF& image, double scale, const Palette& p) const {
    const double worldLen = NiceStep((image.width() / scale) * 0.8, 4);
    const double px = worldLen * scale;
    const QPointF a(image.left(), image.bottom() + 18), b(image.left() + px, image.bottom() + 18);
    g.setPen(QPen(p.text, 1.5));
    g.drawLine(a, b);
    g.drawLine(a + QPointF(0, -4), a + QPointF(0, 4));
    g.drawLine(b + QPointF(0, -4), b + QPointF(0, 4));
    g.setPen(p.muted);
    g.drawText(QPointF(b.x() + 6, b.y() + 4), QString::number(worldLen, 'g', 4) + " ft");
  }

  void DrawLegend(QPainter& g, const Palette& p) const {
    const QRectF bar(width() - 250, height() - 46, 150, 9);
    QLinearGradient grad(bar.topLeft(), bar.topRight());
    grad.setColorAt(0.0, p.cut);
    grad.setColorAt(0.5, p.neutral);
    grad.setColorAt(1.0, p.fill);
    g.setPen(Qt::NoPen);
    g.setBrush(grad);
    g.drawRoundedRect(bar, 3, 3);
    g.setPen(p.muted);
    const QString s = QString::number(m_Scene.depthScale, 'f', 1);
    g.drawText(QRectF(bar.left() - 84, bar.top() - 4, 80, 16), Qt::AlignRight | Qt::AlignVCenter, "Cut " + s + " ft");
    g.drawText(QRectF(bar.right() + 4, bar.top() - 4, 84, 16), Qt::AlignLeft | Qt::AlignVCenter, s + " ft Fill");
  }

  const Scene& m_Scene;
};

// Section A-A': ground, the pad where it started (ghost) and where it is now, with the cut and fill between.
class SectionView final : public QWidget {
public:
  explicit SectionView(const Scene& scene, QWidget* parent) : QWidget(parent), m_Scene(scene) {
    setMinimumSize(300, 180);
    setAttribute(Qt::WA_OpaquePaintEvent);
  }

protected:
  void paintEvent(QPaintEvent*) override {
    const Palette p = ThemePalette();
    QPainter g(this);
    g.fillRect(rect(), p.canvas);
    g.setRenderHint(QPainter::Antialiasing);
    DrawPanelTitle(g, rect(), "Section A–A′", m_Scene.picture ? "ground, start (dashed) and now" : "", p);
    const auto& pic = m_Scene.picture;
    if (!pic || pic->sectionX.size() < 2) return;

    double zMin = std::numeric_limits<double>::max(), zMax = std::numeric_limits<double>::lowest();
    double offMin = 0.0, offMax = 0.0;
    for (const auto& s : m_Scene.steps) {
      offMin = std::min(offMin, s.elevationOffset);
      offMax = std::max(offMax, s.elevationOffset);
    }
    for (size_t i = 0; i < pic->sectionX.size(); ++i) {
      if (std::isfinite(pic->sectionGroundZ[i])) {
        zMin = std::min(zMin, pic->sectionGroundZ[i]);
        zMax = std::max(zMax, pic->sectionGroundZ[i]);
      }
      if (std::isfinite(pic->sectionDesignZ[i])) {
        zMin = std::min(zMin, pic->sectionDesignZ[i] + std::min(offMin, m_Scene.offset));
        zMax = std::max(zMax, pic->sectionDesignZ[i] + std::max(offMax, m_Scene.offset));
      }
    }
    if (zMin > zMax) return;
    const double pad = std::max(0.5, 0.18 * (zMax - zMin));
    zMin -= pad;
    zMax += pad;

    const QRectF plot = QRectF(rect()).adjusted(52, 30, -14, -26);
    const double x0 = pic->sectionX.front(), x1 = pic->sectionX.back();
    const auto X = [&](double x) { return plot.left() + (x - x0) / (x1 - x0) * plot.width(); };
    const auto Y = [&](double z) { return plot.bottom() - (z - zMin) / (zMax - zMin) * plot.height(); };

    // Elevation grid.
    const double step = NiceStep(zMax - zMin, 4);
    g.setPen(QPen(p.grid, 1));
    for (double z = std::ceil(zMin / step) * step; z <= zMax; z += step) {
      g.drawLine(QPointF(plot.left(), Y(z)), QPointF(plot.right(), Y(z)));
      g.save();
      g.setPen(p.muted);
      g.drawText(QRectF(4, Y(z) - 8, 44, 16), Qt::AlignRight | Qt::AlignVCenter, QString::number(z, 'f', step < 1 ? 1 : 0));
      g.restore();
    }

    // Ground: earth body and its line.
    QPainterPath earth;
    bool open = false;
    for (size_t i = 0; i < pic->sectionX.size(); ++i) {
      const double z = pic->sectionGroundZ[i];
      if (!std::isfinite(z)) continue;
      const QPointF pt(X(pic->sectionX[i]), Y(z));
      if (!open) {
        earth.moveTo(pt.x(), plot.bottom());
        earth.lineTo(pt);
        open = true;
      } else {
        earth.lineTo(pt);
      }
    }
    if (open) {
      earth.lineTo(earth.currentPosition().x(), plot.bottom());
      earth.closeSubpath();
      QLinearGradient soil(0, plot.top(), 0, plot.bottom());
      soil.setColorAt(0, Mix(p.canvas, p.ground, 0.55));
      soil.setColorAt(1, Mix(p.canvas, p.ground, 0.15));
      g.setPen(Qt::NoPen);
      g.setBrush(soil);
      g.drawPath(earth);
    }

    // Cut and fill between the ground and the pad at the shown offset.
    for (size_t i = 0; i + 1 < pic->sectionX.size(); ++i) {
      const double g0 = pic->sectionGroundZ[i], g1 = pic->sectionGroundZ[i + 1];
      const double d0 = pic->sectionDesignZ[i], d1 = pic->sectionDesignZ[i + 1];
      if (!std::isfinite(g0) || !std::isfinite(g1) || !std::isfinite(d0) || !std::isfinite(d1)) continue;
      const double a0 = d0 + m_Scene.offset, a1 = d1 + m_Scene.offset;
      QPolygonF quad;
      quad << QPointF(X(pic->sectionX[i]), Y(g0)) << QPointF(X(pic->sectionX[i + 1]), Y(g1))
           << QPointF(X(pic->sectionX[i + 1]), Y(a1)) << QPointF(X(pic->sectionX[i]), Y(a0));
      QColor c = (a0 + a1) > (g0 + g1) ? p.fill : p.cut;
      c.setAlphaF(0.55f);
      g.setBrush(c);
      g.drawPolygon(quad);
    }
    g.setBrush(Qt::NoBrush);
    g.setPen(QPen(Mix(p.ground, p.text, 0.25), 1.6));
    g.drawPath(Polyline(pic->sectionX, pic->sectionGroundZ, 0.0, X, Y));
    g.setPen(QPen(p.ghost, 1.3, Qt::DashLine));
    g.drawPath(Polyline(pic->sectionX, pic->sectionDesignZ, 0.0, X, Y));
    g.setPen(QPen(p.design, 2.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    g.drawPath(Polyline(pic->sectionX, pic->sectionDesignZ, m_Scene.offset, X, Y));

    // How far the pad has moved: an arrow from the ghost to the pad at the middle of the section.
    const size_t mid = pic->sectionX.size() / 2;
    if (std::isfinite(pic->sectionDesignZ[mid]) && std::abs(m_Scene.offset) > 1e-6) {
      const double x = X(pic->sectionX[mid]);
      const QPointF from(x, Y(pic->sectionDesignZ[mid])), to(x, Y(pic->sectionDesignZ[mid] + m_Scene.offset));
      g.setPen(QPen(p.text, 1.2));
      g.drawLine(from, to);
      const double dir = to.y() < from.y() ? 1.0 : -1.0;
      QPolygonF head;
      head << to << to + QPointF(-4, 7 * dir) << to + QPointF(4, 7 * dir);
      g.setBrush(p.text);
      g.drawPolygon(head);
      const QString label = Signed(m_Scene.offset, 2) + " ft";
      const QRectF box(x + 8, std::min(from.y(), to.y()) - 22, g.fontMetrics().horizontalAdvance(label) + 10, 18);
      g.setPen(Qt::NoPen);
      g.setBrush(Mix(p.canvas, p.text, 0.08));
      g.drawRoundedRect(box, 4, 4);
      g.setPen(p.text);
      g.drawText(box, Qt::AlignCenter, label);
    }
    g.setPen(p.muted);
    g.drawText(QRectF(plot.left(), plot.bottom() + 4, plot.width(), 18), Qt::AlignLeft, "A");
    g.drawText(QRectF(plot.left(), plot.bottom() + 4, plot.width(), 18), Qt::AlignRight, "A′");
  }

private:
  template <class FX, class FY>
  static QPainterPath Polyline(const std::vector<double>& xs, const std::vector<double>& zs, double add, FX X, FY Y) {
    QPainterPath path;
    bool open = false;
    for (size_t i = 0; i < xs.size(); ++i) {
      if (!std::isfinite(zs[i])) {
        open = false;
        continue;
      }
      const QPointF pt(X(xs[i]), Y(zs[i] + add));
      if (open) path.lineTo(pt);
      else path.moveTo(pt);
      open = true;
    }
    return path;
  }

  const Scene& m_Scene;
};

// The search: each trial's net volume against its elevation change, on the straight line they all share.
class ChartView final : public QWidget {
public:
  explicit ChartView(const Scene& scene, QWidget* parent) : QWidget(parent), m_Scene(scene) {
    setMinimumSize(300, 180);
    setAttribute(Qt::WA_OpaquePaintEvent);
  }

protected:
  void paintEvent(QPaintEvent*) override {
    const Palette p = ThemePalette();
    QPainter g(this);
    g.fillRect(rect(), p.canvas);
    g.setRenderHint(QPainter::Antialiasing);
    DrawPanelTitle(g, rect(), "Search", "net volume against elevation change", p);
    const auto& steps = m_Scene.steps;
    const double target = m_Scene.targetFt3 / kCubicFeetPerCubicYard;
    if (steps.empty()) {
      g.setPen(p.muted);
      g.drawText(rect(), Qt::AlignCenter, "Waiting for the first step…");
      return;
    }
    // Moving the whole group by d changes net by d times the common area, so every trial lies on one line.
    const double start = steps.front().volumes.netFt3 / kCubicFeetPerCubicYard;
    const double slope = steps.front().volumes.commonAreaFt2 / kCubicFeetPerCubicYard;  // yd3 per ft
    double xLo = 0.0, xHi = 0.0;
    for (const auto& s : steps) {
      xLo = std::min(xLo, s.elevationOffset);
      xHi = std::max(xHi, s.elevationOffset);
    }
    if (slope > 0.0) {
      const double hit = (target - start) / slope;
      xLo = std::min(xLo, hit);
      xHi = std::max(xHi, hit);
    }
    const double xPad = std::max(0.25, 0.2 * (xHi - xLo));
    xLo -= xPad;
    xHi += xPad;
    double lo = std::min(target, start), hi = std::max(target, start);
    for (const auto& s : steps) {
      lo = std::min(lo, s.volumes.netFt3 / kCubicFeetPerCubicYard);
      hi = std::max(hi, s.volumes.netFt3 / kCubicFeetPerCubicYard);
    }
    if (slope > 0.0) {
      lo = std::min({lo, start + slope * xLo, start + slope * xHi});
      hi = std::max({hi, start + slope * xLo, start + slope * xHi});
    }
    const double pad = std::max(1.0, 0.08 * (hi - lo));
    lo -= pad;
    hi += pad;
    const QRectF plot = QRectF(rect()).adjusted(62, 30, -16, -40);
    const auto X = [&](double x) { return plot.left() + (x - xLo) / (xHi - xLo) * plot.width(); };
    const auto Y = [&](double v) { return plot.bottom() - (v - lo) / (hi - lo) * plot.height(); };

    const double tick = NiceStep(hi - lo, 4);
    for (double v = std::ceil(lo / tick) * tick; v <= hi; v += tick) {
      g.setPen(QPen(p.grid, 1));
      g.drawLine(QPointF(plot.left(), Y(v)), QPointF(plot.right(), Y(v)));
      g.setPen(p.muted);
      g.drawText(QRectF(2, Y(v) - 8, 56, 16), Qt::AlignRight | Qt::AlignVCenter, QString::number(v, 'f', tick < 1 ? 1 : 0));
    }
    const double xTick = NiceStep(xHi - xLo, 4);
    for (double x = std::ceil(xLo / xTick) * xTick; x <= xHi; x += xTick) {
      g.setPen(QPen(p.grid, 1, x == 0.0 ? Qt::SolidLine : Qt::DotLine));
      g.drawLine(QPointF(X(x), plot.top()), QPointF(X(x), plot.bottom()));
      g.setPen(p.muted);
      g.drawText(QRectF(X(x) - 30, plot.bottom() + 3, 60, 14), Qt::AlignCenter, Signed(x, xTick < 1 ? 2 : 0));
    }
    g.setPen(p.muted);
    g.drawText(QRectF(plot.right() - 120, plot.bottom() + 15, 120, 14), Qt::AlignRight, "elevation change (ft)");
    // Target, with the 0.01 yd3 tolerance drawn as a band at least a couple of pixels thick.
    QColor band = p.accent;
    band.setAlphaF(0.16f);
    g.setPen(Qt::NoPen);
    g.setBrush(band);
    const double tol = GoSurvey::Terrain::kGradingOptimizationToleranceFt3 / kCubicFeetPerCubicYard;
    const double bandHalf = std::max(std::abs(Y(target + tol) - Y(target)), 2.0);
    g.drawRect(QRectF(plot.left(), Y(target) - bandHalf, plot.width(), 2 * bandHalf));
    g.setPen(QPen(p.accent, 1.4, Qt::DashLine));
    g.drawLine(QPointF(plot.left(), Y(target)), QPointF(plot.right(), Y(target)));
    g.setPen(p.accent);
    g.drawText(QRectF(plot.left() + 4, Y(target) - 18, 200, 16), Qt::AlignLeft | Qt::AlignVCenter,
               "Target " + Yd3(m_Scene.targetFt3, m_Scene.precision));

    // The response line: a straight line through the start with the common area as its slope.
    if (slope > 0.0) {
      g.setPen(QPen(p.ghost, 1.2, Qt::DashLine));
      g.drawLine(QPointF(X(xLo), Y(start + slope * xLo)), QPointF(X(xHi), Y(start + slope * xHi)));
      g.setPen(p.muted);
      g.drawText(QRectF(plot.left(), plot.bottom() - 18, plot.width() - 4, 16), Qt::AlignRight | Qt::AlignVCenter,
                 QString::number(slope, 'f', slope < 10 ? 2 : 0) + " yd³ per ft (common area)");
    }
    // Each trial, joined in the order the solver made them; the newest one rings while the run is live.
    for (size_t i = 1; i < steps.size(); ++i) {
      const QPointF a(X(steps[i - 1].elevationOffset), Y(steps[i - 1].volumes.netFt3 / kCubicFeetPerCubicYard));
      const QPointF b(X(steps[i].elevationOffset), Y(steps[i].volumes.netFt3 / kCubicFeetPerCubicYard));
      g.setPen(QPen(p.text, 1.6));
      g.drawLine(a, b);
      const QPointF mid = (a + b) / 2, dir = (b - a) / std::max(1.0, std::hypot(b.x() - a.x(), b.y() - a.y()));
      QPolygonF head;
      head << mid + dir * 6 << mid - dir * 4 + QPointF(-dir.y(), dir.x()) * 4 << mid - dir * 4 - QPointF(-dir.y(), dir.x()) * 4;
      g.setBrush(p.text);
      g.setPen(Qt::NoPen);
      g.drawPolygon(head);
    }
    for (size_t i = 0; i < steps.size(); ++i) {
      const QPointF pt(X(steps[i].elevationOffset), Y(steps[i].volumes.netFt3 / kCubicFeetPerCubicYard));
      const bool last = i + 1 == steps.size();
      const QColor c = PhaseColor(steps[i].phase, p);
      g.setPen(QPen(p.canvas, 1.5));
      g.setBrush(c);
      g.drawEllipse(pt, last ? 6.5 : 5.0, last ? 6.5 : 5.0);
      if (last && !m_Scene.finished) {
        g.setBrush(Qt::NoBrush);
        g.setPen(QPen(c, 1.5));
        g.drawEllipse(pt, 11.0, 11.0);
      }
      g.setPen(p.text);
      g.drawText(QRectF(pt.x() + 8, pt.y() + 2, 40, 16), Qt::AlignLeft | Qt::AlignVCenter, QString::number(steps[i].index));
    }
  }

private:
  const Scene& m_Scene;
};

}  // namespace

QWidget* MakeSiteView(const Scene& scene, QWidget* parent) { return new SiteView(scene, parent); }
QWidget* MakePlanView(const Scene& scene, QWidget* parent) { return new PlanView(scene, parent); }
QWidget* MakeSectionView(const Scene& scene, QWidget* parent) { return new SectionView(scene, parent); }
QWidget* MakeSearchView(const Scene& scene, QWidget* parent) { return new ChartView(scene, parent); }

}  // namespace gradingopt

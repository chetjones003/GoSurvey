// Issues #813 and #1783: the four views of the Grading Optimization window. See EditorGradingOptimizerViews.hpp.

#include "EditorGradingOptimizerViews.hpp"

#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Qt/QtTheme.hpp>
#include <GoSurvey/Terrain/contourgen.hpp>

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

using GoSurvey::Terrain::GradingOptimizationPicture;
using GoSurvey::Terrain::GradingPonding;

bool IsDark() { return !qApp->property("cadLightTheme").toBool(); }

Palette ThemePalette() {
  const bool dark = IsDark();
  const QtAccent& a = QtAccentFor(dark);
  if (dark)
    return {QColor(QtNeutral(dark, 2)), QColor(QtNeutral(dark, 5)), QColor(QtNeutral(dark, 18)), QColor(QtNeutral(dark, 12)), QColor(a.strong),
            QColor(a.warn),    QColor("#e5573f"), QColor("#3f8fe0"), QColor("#d9d3c3"), QColor("#9c7a52"),
            QColor(a.strong),  QColor(QtNeutral(dark, 10)), QColor("#3fd0e0")};
  return {QColor(QtNeutral(dark, 1)), QColor(QtNeutral(dark, 3)), QColor(QtNeutral(dark, 19)), QColor(QtNeutral(dark, 12)), QColor(a.strong),
          QColor(a.warn),    QColor("#c8402a"), QColor("#2a72c0"), QColor("#efe9da"), QColor("#8a6a44"),
          QColor(a.strong),  QColor(QtNeutral(dark, 8)), QColor("#0f9fb3")};
}

QColor Mix(const QColor& a, const QColor& b, double t) {
  t = std::clamp(t, 0.0, 1.0);
  return QColor::fromRgbF(static_cast<float>(a.redF() + (b.redF() - a.redF()) * t),
                          static_cast<float>(a.greenF() + (b.greenF() - a.greenF()) * t),
                          static_cast<float>(a.blueF() + (b.blueF() - a.blueF()) * t),
                          static_cast<float>(a.alphaF() + (b.alphaF() - a.alphaF()) * t));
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

int StepDecimals(double step) {
  return step > 0.0 ? std::clamp(static_cast<int>(std::ceil(-std::log10(step) - 1e-9)), 0, 6) : 0;
}

void ContourSegments(const std::vector<double>& vertsXyz, const std::vector<std::uint32_t>& indices, double interval,
                     std::vector<double>* minor, std::vector<double>* major) {
  if (!(interval > 0.0) || vertsXyz.size() < 9 || indices.empty()) return;
  double lo = std::numeric_limits<double>::infinity(), hi = -lo;
  for (size_t k = 2; k < vertsXyz.size(); k += 3) lo = std::min(lo, vertsXyz[k]), hi = std::max(hi, vertsXyz[k]);
  std::vector<double> levels;
  ContourLevels(lo, hi, interval, &levels);
  ContourResult result;
  GenerateContours(vertsXyz, indices, levels, &result);
  for (int c = 0; c < result.contourCount(); ++c) {
    const double ratio = result.levels[static_cast<size_t>(c)] / (5.0 * interval);
    std::vector<double>* out = std::abs(ratio - std::round(ratio)) < 1e-6 ? major : minor;
    if (!out) continue;
    const int b = result.offsets[static_cast<size_t>(c)], e = result.offsets[static_cast<size_t>(c) + 1];
    const auto add = [&](int v) {
      for (int a = 0; a < 3; ++a) out->push_back(result.vertsXyz[static_cast<size_t>(v) * 3 + static_cast<size_t>(a)]);
    };
    for (int v = b; v + 1 < e; ++v) add(v), add(v + 1);
    if (result.closed[static_cast<size_t>(c)] && e - b > 2) add(e - 1), add(b);
  }
}

namespace {

// A label in a rounded box with a short leader to the point it names. It stands \p shift from that point, or on
// another side of it where that would cover one of the \p placed labels; its own box joins them.
void DrawCallout(QPainter& g, QPointF at, QPointF shift, const QString& title, const QString& detail,
                 const QColor& swatch, const Palette& p, std::vector<QRectF>& placed) {
  QFont bold = g.font();
  bold.setBold(true);
  const QFontMetricsF fb(bold), fm(g.font());
  const double w = std::max(fb.horizontalAdvance(title) + (swatch.isValid() ? 16 : 0), fm.horizontalAdvance(detail)) + 16;
  const double h = detail.isEmpty() ? fb.height() + 8 : fb.height() + fm.height() + 8;
  const auto boxAt = [&](QPointF by) { return QRectF(at.x() + by.x() - w / 2, at.y() + by.y() - h / 2, w, h); };
  QRectF box = boxAt(shift);
  const auto covers = [&](const QRectF& b) {
    return std::any_of(placed.begin(), placed.end(), [&](const QRectF& other) { return other.adjusted(-3, -3, 3, 3).intersects(b); });
  };
  if (covers(box)) {
    const double side = w / 2 + 16, up = h / 2 + 16;
    for (const QPointF by : {QPointF(0, up), QPointF(0, -up), QPointF(side, 0), QPointF(-side, 0), QPointF(side, up), QPointF(-side, up),
                             QPointF(side, -up), QPointF(-side, -up), QPointF(0, 2 * up + h / 2), QPointF(0, -2 * up - h / 2)})
      if (!covers(boxAt(by))) {
        box = boxAt(by);
        break;
      }
  }
  placed.push_back(box);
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

}  // namespace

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

// A rule's symbol at \p at: a padlock, a drain grate, or an arrow pointing the way the member must fall (\p dir is
// the screen direction, y down).
void DrawMarker(QPainter& g, const Marker& m, QPointF at, QPointF dir, const Palette& p) {
  g.save();
  g.setRenderHint(QPainter::Antialiasing);
  QColor back = p.canvas;
  back.setAlphaF(0.85f);
  switch (m.kind) {
    case Marker::Kind::Lock: {
      g.setPen(QPen(p.text, 1.6));
      g.setBrush(Qt::NoBrush);
      g.drawArc(QRectF(at.x() - 4, at.y() - 10, 8, 9), 0, 180 * 16);
      g.setBrush(p.warn);
      g.drawRoundedRect(QRectF(at.x() - 6, at.y() - 5, 12, 10), 2, 2);
      break;
    }
    case Marker::Kind::Drain: {
      g.setPen(QPen(p.text, 1.4));
      g.setBrush(back);
      g.drawEllipse(at, 7, 7);
      for (const double d : {-3.0, 0.0, 3.0}) g.drawLine(at + QPointF(d, -5), at + QPointF(d, 5));
      break;
    }
    case Marker::Kind::Outlet: {  // a shed point: water may leave here
      g.setPen(QPen(p.water, 1.8));
      g.setBrush(back);
      g.drawPolygon(QPolygonF{at + QPointF(-6, -5), at + QPointF(6, -5), at + QPointF(0, 6)});
      break;
    }
    case Marker::Kind::Fall: {
      const double len = std::hypot(dir.x(), dir.y());
      if (len < 1e-9) break;
      const QPointF u = dir / len, n(-u.y(), u.x());
      const QPointF tip = at + u * 26;
      g.setPen(QPen(p.accent, 2.4, Qt::SolidLine, Qt::RoundCap));
      g.drawLine(at - u * 10, tip);
      g.setPen(Qt::NoPen);
      g.setBrush(p.accent);
      g.drawPolygon(QPolygonF{tip + u * 4, tip - u * 7 + n * 6, tip - u * 7 - n * 6});
      break;
    }
  }
  if (!m.label.isEmpty()) {
    const QFontMetricsF fm(g.font());
    const QRectF box(at.x() + 10, at.y() - fm.height() - 6, fm.horizontalAdvance(m.label) + 8, fm.height() + 2);
    g.setPen(Qt::NoPen);
    g.setBrush(back);
    g.drawRoundedRect(box, 3, 3);
    g.setPen(m.kind == Marker::Kind::Fall ? p.accent : p.text);
    g.drawText(box, Qt::AlignCenter, m.label);
  }
  g.restore();
}

void DrawSceneLine(QPainter& g, SceneLine::Kind kind, const QPolygonF& at, const Palette& p) {
  if (at.size() < 2) return;
  g.save();
  g.setRenderHint(QPainter::Antialiasing);
  g.setBrush(Qt::NoBrush);
  switch (kind) {
    case SceneLine::Kind::Outlet: g.setPen(QPen(p.water, 4.0, Qt::SolidLine, Qt::RoundCap)); break;
    case SceneLine::Kind::Valley: g.setPen(QPen(p.water, 2.0, Qt::SolidLine, Qt::RoundCap)); break;
    case SceneLine::Kind::Ridge: g.setPen(QPen(p.text, 1.8, Qt::DashLine, Qt::RoundCap)); break;
  }
  g.drawPolyline(at);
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

namespace {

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
    for (const auto* lines : {&m_Scene.ruleLines, &m_Scene.answerLines})
      for (const SceneLine& line : *lines) {
        QPolygonF at;
        for (size_t v = 0; v + 2 < line.xyz.size(); v += 3)
          at << QPointF(image.left() + (line.xyz[v] - pic->x0) * scale, image.bottom() - (line.xyz[v + 1] - pic->y0) * scale);
        DrawSceneLine(g, line.kind, at, p);
      }
    for (const Marker& m : m_Scene.markers) {
      if (m.x < pic->x0 || m.x > pic->x1 || m.y < pic->y0 || m.y > pic->y1) continue;
      const QPointF at(image.left() + (m.x - pic->x0) * scale, image.bottom() - (m.y - pic->y0) * scale);
      const double rad = m.towardDeg * 3.14159265358979323846 / 180.0;
      DrawMarker(g, m, at, QPointF(std::cos(rad), -std::sin(rad)), p);
    }
    DrawScaleBar(g, image, scale, p);
    DrawLegend(g, p);
    DrawMeaningLegend(g, rect(), false, !m_Scene.ponding.ponds.empty(), p);
    DrawPanelTitle(g, rect(), "Plan",
                   QString("cut and fill depth · rules") +
                       (m_Scene.answerLines.empty() ? QString() : QString(" · valleys and ridges")) +
                       (m_Scene.contourInterval > 0
                            ? " · ground contours every " + QString::number(m_Scene.contourInterval, 'g', 3) + " ft"
                            : QString()),
                   p);
  }

private:
  QImage Render(const Palette& p) const {
    const auto& pic = *m_Scene.picture;
    QImage img(pic.cols, pic.rows, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    const double scale = std::max(m_Scene.depthScale, 1e-6);
    const auto depthAt = [&](int c, int r) {
      const size_t k = static_cast<size_t>(r) * static_cast<size_t>(pic.cols) + static_cast<size_t>(c);
      const float gz = pic.groundZ[k], dz = m_Scene.DesignZ(k);
      return std::isfinite(gz) && std::isfinite(dz) ? static_cast<double>(dz) - gz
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
        if (!std::isfinite(pic.groundZ[k]) || !std::isfinite(m_Scene.DesignZ(k))) continue;
        const double d = m_Scene.DesignZ(k) - pic.groundZ[k];
        if (d > 0) fx += c, fy += r, ++fn;
        else cx += c, cy += r, ++cn;
        padTop = std::max(padTop, static_cast<double>(r));
        padX += c, ++padN;
        minR = std::min(minR, static_cast<double>(r));
      }
    const auto at = [&](double c, double r) {
      return QPointF(image.left() + (c + 0.5) / pic.cols * image.width(), image.bottom() - (r + 0.5) / pic.rows * image.height());
    };
    const bool known = m_Scene.haveVolumes;
    std::vector<QRectF> placed;
    DrawCallout(g, image.topLeft() + QPointF(10, 10), QPointF(70, 14),
                m_Scene.groundName.isEmpty() ? "Ground" : m_Scene.groundName, "existing ground", QColor(), p, placed);
    if (fn > 0)
      DrawCallout(g, at(fx / fn, fy / fn), QPointF(0, 34), "Fill", known ? Yd3(m_Scene.fillFt3, m_Scene.precision) : QString(), p.fill, p, placed);
    if (cn > 0)
      DrawCallout(g, at(cx / cn, cy / cn), QPointF(0, 34), "Cut", known ? Yd3(m_Scene.cutFt3, m_Scene.precision) : QString(), p.cut, p, placed);
    if (!m_Scene.ponding.ponds.empty()) {
      const auto& pond = m_Scene.ponding.ponds.front();
      DrawCallout(g, QPointF(image.left() + (pond.centroidX - pic.x0) / (pic.x1 - pic.x0) * image.width(),
                             image.bottom() - (pond.centroidY - pic.y0) / (pic.y1 - pic.y0) * image.height()),
                  QPointF(0, -40), "Holds water", PondNote(m_Scene.ponding), p.water, p, placed);
    }
    if (padN > 0)
      DrawCallout(g, at(padX / padN, padTop), QPointF(0, -26),
                  m_Scene.groupName.isEmpty() ? "Grading group" : m_Scene.groupName, "", QColor(), p, placed);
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
    DrawPanelTitle(g, rect(), "Section A–A′", m_Scene.picture ? "ground, as drawn (dashed) and the answer" : "", p);
    const auto& pic = m_Scene.picture;
    if (!pic || pic->sectionX.size() < 2) return;

    double zMin = std::numeric_limits<double>::max(), zMax = std::numeric_limits<double>::lowest();
    const std::vector<double>& now = m_Scene.SectionDesignZ();
    for (size_t i = 0; i < pic->sectionX.size(); ++i)
      for (const double z : {pic->sectionGroundZ[i], pic->sectionDesignZ[i], i < now.size() ? now[i] : NAN})
        if (std::isfinite(z)) {
          zMin = std::min(zMin, z);
          zMax = std::max(zMax, z);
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
      g.drawText(QRectF(4, Y(z) - 8, 44, 16), Qt::AlignRight | Qt::AlignVCenter, QString::number(z, 'f', StepDecimals(step)));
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

    // Cut and fill between the ground and the answer on show.
    for (size_t i = 0; i + 1 < pic->sectionX.size() && i + 1 < now.size(); ++i) {
      const double g0 = pic->sectionGroundZ[i], g1 = pic->sectionGroundZ[i + 1];
      const double a0 = now[i], a1 = now[i + 1];
      if (!std::isfinite(g0) || !std::isfinite(g1) || !std::isfinite(a0) || !std::isfinite(a1)) continue;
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
    if (m_Scene.moved) {
      g.setPen(QPen(p.ghost, 1.3, Qt::DashLine));
      g.drawPath(Polyline(pic->sectionX, pic->sectionDesignZ, 0.0, X, Y));
    }
    g.setPen(QPen(p.design, 2.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    g.drawPath(Polyline(pic->sectionX, now, 0.0, X, Y));

    // How far the group moved here: an arrow from where it started at the middle of the section.
    const size_t mid = pic->sectionX.size() / 2;
    const double moveHere = mid < now.size() ? now[mid] - pic->sectionDesignZ[mid] : NAN;
    if (std::isfinite(moveHere) && std::abs(moveHere) > 1e-6) {
      const double x = X(pic->sectionX[mid]);
      const QPointF from(x, Y(pic->sectionDesignZ[mid])), to(x, Y(now[mid]));
      g.setPen(QPen(p.text, 1.2));
      g.drawLine(from, to);
      const double dir = to.y() < from.y() ? 1.0 : -1.0;
      QPolygonF head;
      head << to << to + QPointF(-4, 7 * dir) << to + QPointF(4, 7 * dir);
      g.setBrush(p.text);
      g.drawPolygon(head);
      const QString label = Signed(moveHere, 2) + " ft";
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

// The search: the earthwork of every answer tried, in the order tried, with the best so far as a line. Answers
// that break a Must rule are hollow; the kept answers are numbered and the one on show is ringed.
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
    const auto& tries = m_Scene.candidates;
    DrawPanelTitle(g, rect(), "Search",
                   tries.empty() ? QString("earthwork of each answer tried")
                                 : QString::number(tries.size()) + " answers tried · earthwork · line: best so far",
                   p);
    if (tries.empty()) {
      g.setPen(p.muted);
      g.drawText(rect(), Qt::AlignCenter, "Waiting for the first answer…");
      return;
    }
    const auto work = [](const Candidate& c) { return (c.cutFt3 + c.fillFt3) / kCubicFeetPerCubicYard; };
    double lo = work(tries.front()), hi = lo;
    for (const Candidate& c : tries) {
      lo = std::min(lo, work(c));
      hi = std::max(hi, work(c));
    }
    const double pad = std::max(1.0, 0.08 * (hi - lo));
    lo = std::max(0.0, lo - pad);
    hi += pad;
    const QRectF plot = QRectF(rect()).adjusted(62, 30, -16, -34);
    const double n = std::max<double>(1.0, static_cast<double>(tries.size() - 1));
    const auto X = [&](size_t i) { return plot.left() + static_cast<double>(i) / n * plot.width(); };
    const auto Y = [&](double v) { return plot.bottom() - (v - lo) / (hi - lo) * plot.height(); };

    const double tick = NiceStep(hi - lo, 4);
    for (double v = std::ceil(lo / tick) * tick; v <= hi; v += tick) {
      g.setPen(QPen(p.grid, 1));
      g.drawLine(QPointF(plot.left(), Y(v)), QPointF(plot.right(), Y(v)));
      g.setPen(p.muted);
      g.drawText(QRectF(2, Y(v) - 8, 56, 16), Qt::AlignRight | Qt::AlignVCenter,
                 QString::number(v, 'f', StepDecimals(tick)));
    }
    g.setPen(p.muted);
    g.drawText(QRectF(plot.left(), plot.bottom() + 4, plot.width(), 14), Qt::AlignLeft, "first try");
    g.drawText(QRectF(plot.left(), plot.bottom() + 4, plot.width(), 14), Qt::AlignRight, "yd³ · latest try");

    // Every try: grey when it keeps every rule, amber when it breaks a Should rule, hollow red when it breaks a Must.
    for (size_t i = 0; i < tries.size(); ++i) {
      const QPointF pt(X(i), Y(work(tries[i])));
      QColor c = tries[i].breaksShould ? p.warn : p.muted;
      if (tries[i].breaksMust) {
        g.setPen(QPen(p.cut, 1.2));
        g.setBrush(Qt::NoBrush);
      } else {
        c.setAlphaF(0.7f);
        g.setPen(Qt::NoPen);
        g.setBrush(c);
      }
      g.drawEllipse(pt, 2.6, 2.6);
    }
    // The best answer so far, as the search ranks them: rules first, then earthwork.
    QPainterPath best;
    double bestSoFar = std::numeric_limits<double>::quiet_NaN();
    for (size_t i = 0; i < tries.size(); ++i) {
      if (!tries[i].best) continue;
      const bool first = !std::isfinite(bestSoFar);
      if (!first) best.lineTo(X(i), Y(bestSoFar));
      bestSoFar = work(tries[i]);
      if (first) best.moveTo(X(i), Y(bestSoFar));
      else best.lineTo(X(i), Y(bestSoFar));
    }
    if (std::isfinite(bestSoFar)) {
      best.lineTo(X(tries.size() - 1), Y(bestSoFar));
      g.setPen(QPen(p.accent, 1.8));
      g.setBrush(Qt::NoBrush);
      g.drawPath(best);
    }
    // The kept answers, numbered; the one on show is ringed.
    for (size_t a = 0; a < m_Scene.answers.size(); ++a) {
      const int i = m_Scene.answers[a];
      if (i < 0 || static_cast<size_t>(i) >= tries.size()) continue;
      const QPointF pt(X(static_cast<size_t>(i)), Y(work(tries[static_cast<size_t>(i)])));
      g.setPen(QPen(p.canvas, 1.5));
      g.setBrush(p.accent);
      g.drawEllipse(pt, 5.5, 5.5);
      if (static_cast<int>(a) == m_Scene.shownAnswer) {
        g.setBrush(Qt::NoBrush);
        g.setPen(QPen(p.accent, 1.6));
        g.drawEllipse(pt, 10.0, 10.0);
      }
      g.setPen(p.text);
      g.drawText(QRectF(pt.x() - 20, pt.y() - 26, 40, 14), Qt::AlignCenter, QString::number(a + 1));
    }
  }

private:
  const Scene& m_Scene;
};

}  // namespace

QWidget* MakePlanView(const Scene& scene, QWidget* parent) { return new PlanView(scene, parent); }
QWidget* MakeSectionView(const Scene& scene, QWidget* parent) { return new SectionView(scene, parent); }
QWidget* MakeSearchView(const Scene& scene, QWidget* parent) { return new ChartView(scene, parent); }

}  // namespace gradingopt

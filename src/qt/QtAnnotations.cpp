#include "QtAnnotations.hpp"
#include "QtText.hpp"
#include <GoSurvey/Qt/QtTheme.hpp>
#include "CadCommands.hpp"
#include "CadColor.hpp"
#include "CadField.hpp"
#include "CadDimStroke.hpp"
#include "CadLinetype.hpp"
#include "CadCoordinateFrame.hpp"
#include "GoSurvey/Survey/AlignmentLabels.hpp"
#include "GoSurvey/Survey/AlignmentDesign.hpp"
#include "GoSurvey/Survey/AlignmentTables.hpp"
#include <GoSurvey/Core/CadFontName.hpp>
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/ShxFont.hpp>
#include "GoSurvey/Document/MtextRichFormat.hpp"
#include <QDataStream>
#include <QIODevice>
#include <QLineF>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QRegion>
#include <QFontMetricsF>
#include <QTextDocument>
#include <QTextBlock>
#include <QTextCursor>
#include <QFontMetricsF>
#include <QTransform>
#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>
#include <unordered_map>

using namespace mtextstroke;

namespace {
/// A solid pen: dashes come from DrawLinetypeLine, not Qt's pen styles, whose dashes are a few pixels long.
QPen AnnotationStylePen(const std::string& color, const std::string& weight, const CadLayerRow* layer,
                        QColor inherited, bool selected) {
  float rgb[3] = {inherited.redF(), inherited.greenF(), inherited.blueF()};
  if (!color.empty() && color != "ByBlock")
    CadColorResolveRgb(CadColorEffectiveStorage(color, layer ? layer->color : "White"), rgb[0], rgb[1], rgb[2], rgb);
  QPen pen(selected ? QColor("#62aaff") : QColor::fromRgbF(rgb[0], rgb[1], rgb[2]), 1.2);
  pen.setCosmetic(true);
  const double mm = weight == "ByLayer" ? (layer ? layer->lineweightMm : -1) :
      weight.empty() || weight == "ByBlock" || weight == "Default" ? -1 : std::strtod(weight.c_str(), nullptr);
  // At least a pixel, as AutoCAD shows thin lineweights: a sub-pixel line breaks into dots under multisampling.
  if (mm >= 0) pen.setWidthF(std::max(1.0, mm * 96 / 25.4));
  return pen;
}

/// Draws \p a to \p b (screen pixels) in \p linetype with the pattern the GL viewport uses for a LINE: the same
/// definitions and the same view-relative scale (CadLinetypeViewPatternScale), so a PHANTOM extension line
/// matches a PHANTOM line next to it.
void DrawLinetypeLine(QPainter& painter, QPointF a, QPointF b, const std::string& linetype, const CadLayerRow* layer,
                      double width, double height) {
  const std::string type = linetype == "ByLayer" && layer ? layer->linetype : linetype;
  if (type.empty() || CadLinetypeIsSolidCi(type)) {
    painter.drawLine(a, b);
    return;
  }
  const float pixelsPerPatternUnit = CadLinetypeViewPatternScale(static_cast<float>(0.5 * std::max(width, height)));
  constexpr float rgba[4]{};
  // The pattern is in pixels, so a line's dash count grows with zoom. Tessellate about the view centre and clip
  // to a square a little larger than the view: off-screen dashes cost nothing and the phase is kept.
  const QPointF centre(0.5 * width, 0.5 * height);
  const QPointF ra = a - centre;
  const QPointF rb = b - centre;
  const float xy[4]{static_cast<float>(ra.x()), static_cast<float>(ra.y()), static_cast<float>(rb.x()),
                    static_cast<float>(rb.y())};
  std::vector<float> vertices;  // GL_LINES pairs, 7 floats a vertex: xyz then rgba
  CadTessellateLinetypeChainVc(xy, 2, 0.f, false, type, pixelsPerPatternUnit, rgba, &vertices, nullptr,
                               static_cast<float>(std::max(width, height)));
  for (std::size_t i = 0; i + 14 <= vertices.size(); i += 14)
    painter.drawLine(QPointF(vertices[i], vertices[i + 1]) + centre, QPointF(vertices[i + 7], vertices[i + 8]) + centre);
}

/// True when \p local, under the painter's current transform, would show nothing: it misses the painter's device,
/// or it is under a pixel each way. Every annotation is drawn every frame, so those are skipped.
bool Unseen(const QPainter& painter, const QRectF& local, double strokeMargin = 0.0) {
  const QPaintDevice* device = painter.device();
  // Where it lands on the device: a sheet's viewport is painted through a window and viewport that shift it as
  // the sheet is zoomed and panned.
  QRectF shown = painter.worldTransform().mapRect(local);
  if (painter.viewTransformEnabled()) {
    const QRectF window = painter.window(), viewport = painter.viewport();
    const double sx = viewport.width() / window.width(), sy = viewport.height() / window.height();
    shown = QRectF(viewport.x() + (shown.x() - window.x()) * sx, viewport.y() + (shown.y() - window.y()) * sy,
                   shown.width() * sx, shown.height() * sy);
  }
  if (strokeMargin == 0.0 && shown.width() < 1 && shown.height() < 1) return true;
  // Two pixels of margin for antialiased edges, added to the shape too: QRectF::intersects is false for a rect with
  // no height, such as a level leader's bound.
  const double margin = 2.0 + strokeMargin;
  return !shown.adjusted(-margin, -margin, margin, margin)
      .intersects(QRectF(0, 0, device->width(), device->height()));
}

// Qt's miter limit is measured in pen widths. A square cap can reach a full width along
// the screen axes; use that as the minimum margin for all cap and join styles.
double StrokeMargin(const QPainter& painter, const QPen& pen) {
  if (pen.style() == Qt::NoPen) return 0.0;
  const double width = std::max(1.0, pen.widthF());
  const double reach = width * std::max(1.0, pen.miterLimit());
  if (pen.isCosmetic()) return reach;
  const QRectF mapped = painter.worldTransform().mapRect(QRectF(-reach, -reach, 2 * reach, 2 * reach));
  return 0.5 * std::max(mapped.width(), mapped.height());
}

bool TextUnseen(const QPainter& painter, const std::string& text, double textHeight,
                double minimumPixels, double frameExtent = 0.0) {
  double heightFactor = 1.0, advanceFactor = 1.0;
  if (text.find("[[") != std::string::npos) {
    std::vector<MtextRichSpan> spans;
    MtextRichBuildSpans(text, &spans);
    for (const auto& span : spans) {
      const double height = std::max<double>(1.f, span.heightFactor);
      heightFactor = std::max(heightFactor, height);
      advanceFactor = std::max<double>(advanceFactor, height * std::max<double>(1.f, span.widthFactor) * std::max<double>(1.f, span.tracking));
    }
  }
  const QTransform& transform = painter.worldTransform();
  if (std::hypot(transform.m21(), transform.m22()) * textHeight * heightFactor < minimumPixels) return true;
  // Allow for wide glyphs, attachment, oblique strokes and wrap within the MTEXT frame.
  const double reach = 4.0 * std::max(static_cast<double>(text.size() + 1) * textHeight *
      std::max(heightFactor, advanceFactor), frameExtent);
  return Unseen(painter, QRectF(-reach, -reach, 2 * reach, 2 * reach), StrokeMargin(painter, painter.pen()));
}

void DrawQtLeaderPath(QPainter& painter, const CadMultileader& ml, const std::vector<double>& path,
                      const Camera& camera, double width, double height, double arrowSize) {
  assert(width > 0.f);
  assert(height > 0.f);
  auto project = [&](double x, double y, double z) {
    float sx = 0.f, sy = 0.f;
    camera.WorldToScreen(x, y, z, width, height, &sx, &sy);
    return QPointF(sx, sy);
  };
  const CadLeaderArrowHead arrow = CadMultileaderArrow(ml, path, arrowSize);
  {
    QPolygonF reach;
    for (std::size_t i = 0; i + 2 < path.size(); i += 3) reach << project(path[i], path[i + 1], path[i + 2]);
    if (arrow.valid)
      reach << project(arrow.b1x, arrow.b1y, arrow.b1z) << project(arrow.b2x, arrow.b2y, arrow.b2z);
    if (reach.isEmpty() || Unseen(painter, reach.boundingRect(), StrokeMargin(painter, painter.pen()))) return;
  }
  if (ml.splinePath && path.size() >= 9) {
    QPainterPath curve(project(path[0], path[1], path[2]));
    for (std::size_t i = 3; i + 5 < path.size(); i += 3) {
      const auto control = project(path[i], path[i + 1], path[i + 2]);
      const auto next = project(path[i + 3], path[i + 4], path[i + 5]);
      curve.quadTo(control, i + 6 == path.size() ? next : (control + next) * .5);
    }
    painter.drawPath(curve);
  } else for (size_t i = 0; i + 5 < path.size(); i += 3)
    painter.drawLine(project(path[i], path[i + 1], path[i + 2]),
                     project(path[i + 3], path[i + 4], path[i + 5]));
  if (!arrow.valid)
    return;
  painter.setBrush(painter.pen().color());
  painter.drawPolygon(QPolygonF{project(arrow.tipX, arrow.tipY, arrow.tipZ),
                                project(arrow.b1x, arrow.b1y, arrow.b1z),
                                project(arrow.b2x, arrow.b2y, arrow.b2z)});
  painter.setBrush(Qt::NoBrush);
}

/// The advance of the character at \p at of \p plain as DrawStrokeText lays it out: the stroke glyph's, or
/// the outline fallback's for a character the SHX font lacks.
double StrokeAdvance(Shx::Font& font, float pixels, const QFontMetricsF& fallback, const std::string& plain, size_t at) {
  const size_t count = std::min(Utf8Length(static_cast<unsigned char>(plain[at])), plain.size() - at);
  double glyphScale = pixels / font.capHeight();
  if (const auto* glyph = StrokeGlyph(font, Utf8Codepoint(plain, at, count), glyphScale)) return glyph->advance * glyphScale;
  return fallback.horizontalAdvance(QString::fromUtf8(plain.data() + at, static_cast<qsizetype>(count)));
}

/// The width DrawStrokeText lays \p plain out to: every advance, line breaks skipped.
float StrokeTextWidth(Shx::Font& font, float pixels, const QFontMetricsF& fallback, const std::string& plain) {
  float width = 0.f;
  for (size_t at = 0; at < plain.size();) {
    if (plain[at] == '\n') { ++at; continue; }
    width += static_cast<float>(StrokeAdvance(font, pixels, fallback, plain, at));
    at += std::min(Utf8Length(static_cast<unsigned char>(plain[at])), plain.size() - at);
  }
  return width;
}

bool DrawStrokeText(QPainter& painter, const CadAnnotation& annotation, float pixels,
                     const std::string& text, bool baseline, int attachment = 1) {
  if (!cadfont::IsShxFontName(annotation.fontFamily)) return false;
  auto* font = Shx::Resolve(annotation.fontFamily);
  if (!font || !font->valid()) return false;
  const float scale = pixels / font->capHeight();
  const int attach = std::clamp(attachment, 1, 9) - 1;
  const int column = attach % 3;
  const int row = attach / 3;
  const std::string plain = MtextRichFlattenToPlain(text);
  const QFont unicodeFont = QtCapHeightFont("Arial", pixels);
  const QFontMetricsF unicodeMetrics(unicodeFont);
  const float width = StrokeTextWidth(*font, pixels, unicodeMetrics, plain);
  float x = column == 1 ? -width * 0.5f : column == 2 ? -width : 0.f;
  float y = baseline ? 0.f : row == 0 ? pixels : row == 1 ? pixels * 0.5f : 0.f;
  const double shear = std::tan(annotation.obliqueDeg * 3.14159265358979323846 / 180.0);
  const QFont savedFont = painter.font();
  QPainterPath strokes;  // drawn in one go: a draw call for every stroke of every letter made panning crawl
  for (size_t at = 0; at < plain.size();) {
    const unsigned char first = static_cast<unsigned char>(plain[at]);
    if (first == '\n') { x = 0; y += pixels * 1.4f; ++at; continue; }
    const size_t count = std::min(Utf8Length(first), plain.size() - at);
    double glyphScale = scale;
    if (const auto* glyph = StrokeGlyph(*font, Utf8Codepoint(plain, at, count), glyphScale)) {
      for (const auto& stroke : glyph->strokes) {
        if (stroke.size() < 2) continue;
        QPolygonF line;
        for (const auto& point : stroke)
          line << QPointF(x + (point.x + shear * point.y) * glyphScale, y - point.y * glyphScale);
        strokes.addPolygon(line);
      }
    } else {
      painter.setFont(unicodeFont);
      painter.drawText(QPointF(x, y), QString::fromUtf8(plain.data() + at, static_cast<qsizetype>(count)));
    }
    x += static_cast<float>(StrokeAdvance(*font, pixels, unicodeMetrics, plain, at));
    at += count;
  }
  painter.setFont(savedFont);
  painter.strokePath(strokes, painter.pen());
  return true;
}

/// The advance of a character no stroke font has, drawn in the outline fallback at \p capHeight pixels.
double OutlineAdvance(char32_t code, double capHeight) {
  return QFontMetricsF(QtCapHeightFont("Arial", static_cast<float>(capHeight))).horizontalAdvance(QString::fromUcs4(&code, 1));
}

void DrawStrokeLayout(QPainter& painter, Shx::Font& font, const StrokeLayout& layout,
                      const std::vector<MtextRichSpan>& spans, float pixels, double dx, double dy) {
  const QPen base = painter.pen();
  const auto penFor = [&](int run) {
    QPen pen = base;
    if (run >= 0 && static_cast<std::size_t>(run) < spans.size() && spans[static_cast<std::size_t>(run)].hasColor &&
        base.color() != QColor("#62aaff"))
      pen.setColor(QColor::fromRgb(spans[static_cast<std::size_t>(run)].color));
    return pen;
  };
  // The strokes of neighbouring letters in one pen are drawn in one go, as DrawStrokeText does.
  QPainterPath strokes;
  const auto flush = [&] {
    if (!strokes.isEmpty()) painter.strokePath(strokes, painter.pen());
    strokes.clear();
  };
  for (const StrokeItem& item : layout.items) {
    double glyphScale = 1.0;
    const Shx::Glyph* glyph = StrokeGlyph(font, item.code, glyphScale);
    if (const QPen pen = penFor(item.run); pen != painter.pen()) {
      flush();
      painter.setPen(pen);
    }
    if (!glyph) {
      const char32_t code = item.code;
      painter.save();
      painter.translate(dx + item.x, dy + item.y);
      painter.shear(-item.shear, 0);
      painter.scale(item.sx / item.sy, 1);
      painter.setFont(QtCapHeightFont("Arial", static_cast<float>(item.sy * font.capHeight())));
      painter.drawText(QPointF(), QString::fromUcs4(&code, 1));
      painter.restore();
      continue;
    }
    for (const auto& stroke : glyph->strokes) {
      if (stroke.size() < 2) continue;
      QPolygonF line;
      for (const auto& point : stroke)
        line << QPointF(dx + item.x + (point.x * item.sx + item.shear * point.y * item.sy) * glyphScale,
                        dy + item.y - point.y * item.sy * glyphScale);
      strokes.addPolygon(line);
    }
  }
  flush();
  for (const StrokeDeco& deco : layout.decos) {
    if (deco.run < 0 || static_cast<std::size_t>(deco.run) >= spans.size()) continue;
    const MtextRichSpan& span = spans[static_cast<std::size_t>(deco.run)];
    painter.setPen(penFor(deco.run));
    const double h = pixels * span.heightFactor;
    if (span.underline) painter.drawLine(QPointF(dx + deco.x0, dy + deco.y + h * 0.2), QPointF(dx + deco.x1, dy + deco.y + h * 0.2));
    if (span.overline) painter.drawLine(QPointF(dx + deco.x0, dy + deco.y - h * 1.2), QPointF(dx + deco.x1, dy + deco.y - h * 1.2));
    if (span.strike) painter.drawLine(QPointF(dx + deco.x0, dy + deco.y - h * 0.5), QPointF(dx + deco.x1, dy + deco.y - h * 0.5));
  }
  painter.setPen(base);
  for (const StrokeBar& bar : layout.bars) painter.drawLine(QPointF(dx + bar.x0, dy + bar.y0), QPointF(dx + bar.x1, dy + bar.y1));
}

bool DrawStrokeMtext(QPainter& painter, const CadAnnotation& annotation, float pixels, const std::string& text,
                     double boxWidth, double boxHeight) {
  if (!cadfont::IsShxFontName(annotation.fontFamily)) return false;
  auto* font = Shx::Resolve(annotation.fontFamily);
  if (!font || !font->valid()) return false;
  const StrokeLayout layout = LayoutStrokeMtext(*font, pixels, text, boxWidth, annotation.mtextAttach,
                                                annotation.obliqueDeg, OutlineAdvance, annotation.mtextBaselineSpacing);
  std::vector<MtextRichSpan> spans;
  MtextRichBuildSpans(text, &spans);
  const int row = (std::clamp(annotation.mtextAttach, 1, 9) - 1) / 3;
  // From the top line's capitals to the last baseline, which AutoCAD puts on a bottom attachment (issue #1700).
  const double dy = row == 1 ? (boxHeight - layout.height) * 0.5 : row == 2 ? boxHeight - layout.height : 0.0;
  DrawStrokeLayout(painter, *font, layout, spans, pixels, 0.0, dy);
  return true;
}

std::string SurveyPointDisplayColor(const AppCommandState& state, const SurveyPoint& point,
                                    const std::string& color, const CadLayerRow* componentLayer) {
  if (color == "ByBlock") {
    const auto* pointLayer = FindDrawingLayerRowCi(state, point.layer);
    return CadColorEffectiveStorage(point.color, pointLayer ? pointLayer->color : "White");
  }
  return CadColorEffectiveStorage(color, componentLayer ? componentLayer->color : "White");
}

void DrawPointMarkerBlock(QPainter& painter, const AppCommandState& state, const SurveyPoint& point,
                          const SurveyPointStyleDefinition& style, const SurveyPointStyleComponent& component,
                          const Camera& camera, double width, double height, double span, QColor highlight) {
  if (style.markerBlockName.empty()) return;
  CadBlockRef reference;
  reference.defName = style.markerBlockName;
  double minX = 0, minY = 0, maxX = 0, maxY = 0;
  CadBlockWorldAabb(state.drawing.blockDefs, reference, &minX, &minY, &maxX, &maxY);
  const double extent = std::max(maxX - minX, maxY - minY);
  const double scale = style.markerSizeType == 3 ? 1.0 : extent > 1.e-12 ? span / extent : 1.0;
  reference.xf.x = point.easting;
  reference.xf.y = point.northing;
  reference.xf.z = style.markerDisplay3dType == 1 ? style.markerElevation : point.elevation;
  reference.xf.rotZ = style.markerRotationRad;
  reference.xf.sx = scale * (style.markerSizeType == 3 ? style.markerFixedScale[0] : 1.0);
  reference.xf.sy = scale * (style.markerSizeType == 3 ? style.markerFixedScale[1] : 1.0);
  reference.xf.sz = scale * (style.markerSizeType == 3 ? style.markerFixedScale[2] : 1.0);
  EntityAttributes insert;
  insert.layer = component.layer.empty() || component.layer == "0" ? point.layer : component.layer;
  insert.color = SurveyPointDisplayColor(state, point, component.color, FindDrawingLayerRowCi(state, insert.layer));
  auto color = [&](const EntityAttributes& attributes) {
    if (highlight.isValid()) return highlight;
    const auto layer = std::find_if(state.drawing.drawingLayerTable.begin(), state.drawing.drawingLayerTable.end(),
        [&](const CadLayerRow& value) { return value.name == attributes.layer; });
    float rgb[3] = {1, 1, 1};
    CadColorResolveRgb(CadColorEffectiveStorage(attributes.color,
        layer == state.drawing.drawingLayerTable.end() ? "White" : layer->color), 1, 1, 1, rgb);
    return QColor::fromRgbF(rgb[0], rgb[1], rgb[2]);
  };
  std::vector<CadBlockWorldSeg> segments;
  CadBlockCollectWorldLines(state.drawing.blockDefs, reference, insert, &segments);
  for (const auto& segment : segments) {
    const auto layer = std::find_if(state.drawing.drawingLayerTable.begin(), state.drawing.drawingLayerTable.end(),
        [&](const CadLayerRow& value) { return value.name == segment.attr.layer; });
    if (layer != state.drawing.drawingLayerTable.end() && (!layer->on || layer->frozen)) continue;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    camera.WorldToScreen(segment.x0, segment.y0, segment.z0, width, height, &x0, &y0);
    camera.WorldToScreen(segment.x1, segment.y1, segment.z1, width, height, &x1, &y1);
    painter.setPen(QPen(color(segment.attr), highlight.isValid() ? 2.6 : 1.5));
    painter.drawLine(QPointF(x0, y0), QPointF(x1, y1));
  }
  std::vector<CadAnnotation> labels;
  CadBlockCollectWorldAnnotations(state.drawing.blockDefs, reference, &labels);
  for (CadAnnotation& label : labels) {
    CadAnnotationFlattenToPlan(label);  // a marker's text faces the screen
    float x = 0, y = 0, ex = 0, ey = 0;
    const double size = label.plottedHeightInches * state.drawing.modelUnitsPerPlottedInch;
    camera.WorldToScreen(label.insX, label.insY, label.insZ, width, height, &x, &y);
    camera.WorldToScreen(label.insX + camera.RightWorld().x * size,
                        label.insY + camera.RightWorld().y * size,
                        label.insZ + camera.RightWorld().z * size, width, height, &ex, &ey);
    const float pixels = static_cast<float>(std::hypot(ex - x, ey - y));
    if (!std::isfinite(pixels) || pixels <= 0.f) continue;
    painter.save();
    painter.translate(x, y);
    painter.rotate(-label.rotationRad * 180.0 / 3.14159265358979323846);
    painter.setPen(color(insert));
    if (!DrawStrokeText(painter, label, pixels, label.text, true, label.mtextAttach)) {
      QFont font(QString::fromUtf8(label.fontFamily.c_str()));
      font.setPixelSize(std::max(1, qRound(pixels)));
      painter.setFont(font);
      painter.drawText(QPointF(0, 0), QString::fromUtf8(MtextRichFlattenToPlain(label.text).c_str()));
    }
    painter.restore();
  }
}
}

static const SurveyPoint& PreviewSurveyPoint(const SurveyPoint& source, const SurveyPointMovePreview* preview,
                                             SurveyPoint& moved) {
  if (!preview || preview->labelOnly || preview->pointId != source.id) return source;
  moved = source;
  moved.easting += preview->dx;
  moved.northing += preview->dy;
  return moved;
}

namespace {

QRectF FieldPhotoBadgeScreenRect(double ptX, double ptY, double markerHalfPx, int photoCount) {
  const double offset = std::clamp(markerHalfPx, 5.0, 14.0);
  const double w = photoCount > 1 ? 26.0 : 18.0;
  const double h = 14.0;
  return QRectF(ptX - offset - w - 3.0, ptY - offset - h * 0.55, w, h);
}

void DrawFieldPhotoBadge(QPainter& painter, const QRectF& r, int photoCount, bool active) {
  painter.save();
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(QPen(active ? QColor("#fbbf24") : QColor("#38bdf8"), active ? 1.5 : 1.1));
  painter.setBrush(QColor(15, 23, 34, 228));
  painter.drawRoundedRect(r, 3.5, 3.5);

  // Miniature vector camera icon on the left side of the pill.
  const double cx = r.left() + 4.0;
  const double cy = r.top() + 4.2;
  painter.setPen(QPen(active ? QColor("#fde68a") : QColor("#e0f2fe"), 1.0));
  painter.setBrush(Qt::NoBrush);
  painter.drawRoundedRect(QRectF(cx, cy, 10.0, 6.8), 1.3, 1.3);
  // Top viewfinder bump
  painter.drawLine(QPointF(cx + 2.6, cy), QPointF(cx + 3.4, cy - 1.5));
  painter.drawLine(QPointF(cx + 3.4, cy - 1.5), QPointF(cx + 6.6, cy - 1.5));
  painter.drawLine(QPointF(cx + 6.6, cy - 1.5), QPointF(cx + 7.4, cy));
  // Lens circle
  painter.drawEllipse(QPointF(cx + 5.0, cy + 3.5), 1.9, 1.9);

  if (photoCount > 1) {
    QFont f = painter.font();
    f.setPixelSize(9);
    f.setBold(true);
    painter.setFont(f);
    painter.setPen(active ? QColor("#fde68a") : QColor("#7dd3fc"));
    painter.drawText(QRectF(r.left() + 14.5, r.top(), r.width() - 16.0, r.height()),
                     Qt::AlignCenter, QString::number(std::min(photoCount, 99)));
  }
  painter.restore();
}

void DrawFieldReplayTrail(QPainter& painter, const AppCommandState& state, const Camera& camera,
                          const Viewport* viewport, double width, double height) {
  const auto& replay = state.fieldReplay;
  if (!replay.active || !replay.showTrail || replay.trail.size() < 2) return;

  // Build visible point-ID set respecting layer on/frozen and floating-viewport freeze rules.
  std::unordered_set<int> layerVisibleIds;
  layerVisibleIds.reserve(state.drawing.surveyPoints.size());
  for (const SurveyPoint& pt : state.drawing.surveyPoints) {
    if (viewport && IsLayerFrozenInViewport(*viewport, pt.layer)) continue;
    const auto layer = std::find_if(state.drawing.drawingLayerTable.begin(), state.drawing.drawingLayerTable.end(),
        [&pt](const auto& row) { return row.name == pt.layer; });
    if (layer != state.drawing.drawingLayerTable.end() && (!layer->on || layer->frozen)) continue;
    layerVisibleIds.insert(pt.id);
  }

  painter.save();
  painter.setRenderHint(QPainter::Antialiasing, true);
  const std::size_t n = replay.trail.size();
  for (std::size_t i = 1; i < n; ++i) {
    const auto& a = replay.trail[i - 1];
    const auto& b = replay.trail[i];
    if (layerVisibleIds.find(a.pointId) == layerVisibleIds.end() ||
        layerVisibleIds.find(b.pointId) == layerVisibleIds.end()) {
      continue;
    }
    float ax = 0, ay = 0, bx = 0, by = 0;
    camera.WorldToScreen(a.easting, a.northing, a.elevation, width, height, &ax, &ay);
    camera.WorldToScreen(b.easting, b.northing, b.elevation, width, height, &bx, &by);
    if (!std::isfinite(ax) || !std::isfinite(ay) || !std::isfinite(bx) || !std::isfinite(by)) continue;
    const double segLen = std::hypot(bx - ax, by - ay);
    if (segLen < 0.5) continue;

    if (b.startsNewSegment) {
      // Gap or setup move: draw a subtle dashed connector; omit connectors to untimestamped appendix points.
      if (b.isGapBreak || b.isSetupBreak) {
        QColor gapColor = b.isGapBreak ? QColor(245, 158, 11, 130) : QColor(148, 163, 184, 115);
        QPen dashPen(gapColor, 1.4, Qt::DashLine, Qt::RoundCap);
        painter.setPen(dashPen);
        painter.drawLine(QPointF(ax, ay), QPointF(bx, by));
      }
      continue;
    }

    // Age gradient: older segments fade softly, latest segments glow cyan -> warm amber.
    const double age = (n <= 2) ? 1.0 : static_cast<double>(i) / static_cast<double>(n - 1);
    const int alpha = static_cast<int>(70 + 165 * age);
    const int r = static_cast<int>(56 + (245 - 56) * std::max(0.0, (age - 0.72) / 0.28));
    const int g = static_cast<int>(189 + (196 - 189) * age);
    const int bl = static_cast<int>(248 - (248 - 72) * std::max(0.0, (age - 0.72) / 0.28));
    const double penW = 1.6 + 1.6 * age;
    painter.setPen(QPen(QColor(r, g, bl, alpha), penW, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawLine(QPointF(ax, ay), QPointF(bx, by));

    // Small directional arrowhead on sufficiently long recent segments.
    if (segLen >= 22.0 && age >= 0.35) {
      const double ux = (bx - ax) / segLen;
      const double uy = (by - ay) / segLen;
      const double mx = ax + (bx - ax) * 0.55;
      const double my = ay + (by - ay) * 0.55;
      const double headLen = 5.5;
      const double headW = 3.2;
      const QPointF tip(mx + ux * headLen * 0.5, my + uy * headLen * 0.5);
      const QPointF left(mx - ux * headLen * 0.5 - uy * headW, my - uy * headLen * 0.5 + ux * headW);
      const QPointF right(mx - ux * headLen * 0.5 + uy * headW, my - uy * headLen * 0.5 - ux * headW);
      painter.drawLine(left, tip);
      painter.drawLine(right, tip);
    }
  }
  painter.restore();
}

void DrawFieldReplayCurrentBeacon(QPainter& painter, double x, double y, double markerHalf) {
  painter.save();
  painter.setRenderHint(QPainter::Antialiasing, true);
  const double innerR = std::clamp(markerHalf + 5.0, 9.0, 18.0);
  const double outerR = innerR + 6.0;
  painter.setPen(Qt::NoPen);
  painter.setBrush(QColor(56, 189, 248, 48));
  painter.drawEllipse(QPointF(x, y), outerR, outerR);
  painter.setPen(QPen(QColor(250, 204, 21, 245), 2.4));
  painter.setBrush(QColor(250, 204, 21, 36));
  painter.drawEllipse(QPointF(x, y), innerR, innerR);
  painter.setPen(QPen(QColor(15, 23, 42, 210), 1.0));
  painter.setBrush(Qt::NoBrush);
  painter.drawEllipse(QPointF(x, y), innerR + 1.4, innerR + 1.4);
  painter.restore();
}

void DrawFieldReplayHud(QPainter& painter, const AppCommandState& state, double width) {
  const auto& replay = state.fieldReplay;
  if (!replay.active || replay.hudTitle.empty() || width < 220.0) return;

  painter.save();
  painter.setRenderHint(QPainter::Antialiasing, true);
  QFont titleFont = painter.font();
  titleFont.setPixelSize(12);
  titleFont.setWeight(QFont::DemiBold);
  QFont subFont = painter.font();
  subFont.setPixelSize(10);
  subFont.setWeight(QFont::Normal);

  const QString title = QString::fromUtf8(replay.hudTitle.c_str());
  const QString sub = QString::fromUtf8(replay.hudSubtitle.c_str());
  const QFontMetricsF tfm(titleFont);
  const QFontMetricsF sfm(subFont);
  const double textW = std::max(tfm.horizontalAdvance(title), sfm.horizontalAdvance(sub));
  const double boxW = std::min(width - 28.0, std::max(180.0, textW + 34.0));
  const double boxH = sub.isEmpty() ? 30.0 : 44.0;
  const QRectF box(14.0, 14.0, boxW, boxH);

  painter.setPen(QPen(QColor(56, 189, 248, 170), 1.2));
  painter.setBrush(QColor(15, 23, 42, 218));
  painter.drawRoundedRect(box, 7.0, 7.0);

  // Accent live dot
  painter.setPen(Qt::NoPen);
  painter.setBrush(QColor("#facc15"));
  painter.drawEllipse(QPointF(box.left() + 12.0, box.top() + 14.0), 3.6, 3.6);

  painter.setFont(titleFont);
  painter.setPen(QColor("#f8fafc"));
  painter.drawText(QRectF(box.left() + 22.0, box.top() + 4.0, box.width() - 28.0, 18.0),
                   Qt::AlignVCenter | Qt::AlignLeft, tfm.elidedText(title, Qt::ElideRight, box.width() - 28.0));
  if (!sub.isEmpty()) {
    painter.setFont(subFont);
    painter.setPen(QColor("#94a3b8"));
    painter.drawText(QRectF(box.left() + 22.0, box.top() + 22.0, box.width() - 28.0, 16.0),
                     Qt::AlignVCenter | Qt::AlignLeft, sfm.elidedText(sub, Qt::ElideRight, box.width() - 28.0));
  }
  painter.restore();
}

}  // namespace

void DrawQtSurveyPoints(QPainter& painter, const AppCommandState& state, double width, double height,
                        const SurveyPointMovePreview* preview) {
  const auto camera = CadViewCamera(state);
  const auto* viewport = CadFloatingViewport(state);
  const auto right = camera.RightWorld();
  std::unordered_map<int, int> photoCounts;
  if (!state.drawing.fieldPhotos.empty()) {
    photoCounts.reserve(state.drawing.fieldPhotos.size());
    for (const auto& ph : state.drawing.fieldPhotos) {
      if (ph.pointId > 0) ++photoCounts[ph.pointId];
    }
  }
  painter.save();
  painter.setRenderHint(QPainter::Antialiasing);
  const bool replayActive = state.fieldReplay.active;
  if (replayActive) {
    DrawFieldReplayTrail(painter, state, camera, viewport, width, height);
  }
  double currentBeaconX = 0.0, currentBeaconY = 0.0, currentBeaconHalf = 6.0;
  bool haveCurrentBeacon = false;
  for (std::size_t i = 0; i < state.drawing.surveyPoints.size(); ++i) {
    SurveyPoint moved;
    const auto& point = PreviewSurveyPoint(state.drawing.surveyPoints[i], preview, moved);
    bool replayGhost = false;
    if (replayActive) {
      const bool isVisible =
          state.fieldReplay.visiblePointIds.find(point.id) != state.fieldReplay.visiblePointIds.end();
      if (!isVisible) {
        if (state.fieldReplay.ghostFutureShots &&
            state.fieldReplay.filteredAllPointIds.find(point.id) != state.fieldReplay.filteredAllPointIds.end()) {
          replayGhost = true;
        } else {
          continue;
        }
      }
    }
    if (viewport && IsLayerFrozenInViewport(*viewport, point.layer)) continue;
    const auto layer = std::find_if(state.drawing.drawingLayerTable.begin(), state.drawing.drawingLayerTable.end(),
        [&point](const auto& row) { return row.name == point.layer; });
    if (layer != state.drawing.drawingLayerTable.end() && (!layer->on || layer->frozen)) continue;
    const SurveyPointStyleDefinition* pointStyle = FindSurveyPointStyle(state.drawing.surveyPointStyles, point.styleName);
    const double pointMup = ModelObjectUnitsPerPlottedInch(pointStyle == nullptr || pointStyle->annotative,
        state.activeSpaceIndex == kModelSpaceIndex, state.drawing.modelUnitsPerPlottedInch, state.drawing.annotationScales,
        state.currentAnnotationScaleIndex);
    const bool explicitGeometry = pointStyle != nullptr && pointStyle->hasExplicitMarkerGeometry;
    const std::size_t componentIndex = std::fabs(camera.ForwardWorld().z) > .999 ? 0 : 2;
    const auto* component = explicitGeometry ? &pointStyle->displayComponents[componentIndex] : nullptr;
    const std::string markerLayer = component != nullptr && !component->layer.empty() && component->layer != "0"
        ? component->layer : point.layer;
    const auto markerLayerRow = std::find_if(state.drawing.drawingLayerTable.begin(), state.drawing.drawingLayerTable.end(),
        [&](const CadLayerRow& value) { return value.name == markerLayer; });
    const bool markerLayerVisible = (markerLayerRow == state.drawing.drawingLayerTable.end() ||
                                     (markerLayerRow->on && !markerLayerRow->frozen)) &&
                                    (!viewport || !IsLayerFrozenInViewport(*viewport, markerLayer));
    const bool markerVisible = markerLayerVisible && (component != nullptr && componentIndex != 0
        ? component->visible : SurveyPointMarkerVisible(point, state.drawing.surveyPointStyles));
    // The viewport ID is independent of the MTEXT label (labelStyle None only means no MTEXT label).
    const auto* labelComponent = explicitGeometry ? &pointStyle->displayComponents[componentIndex + 1] : nullptr;
    const bool labelVisible = (!viewport || !labelComponent || !IsLayerFrozenInViewport(*viewport, labelComponent->layer)) &&
        SurveyPointNamedLabelVisible(point, state.drawing.surveyPointLabelStyles) &&
        (explicitGeometry && componentIndex != 0 ? pointStyle->displayComponents[componentIndex + 1].visible :
                                                 SurveyPointLabelVisible(point, state.drawing.surveyPointStyles));
    if (!markerVisible && !(labelVisible && state.drawing.display.surveyPointShowIdInViewport)) continue;
    double arm = SurveyPointMarkerHalfWorld(pointStyle, state.drawing.display.surveyPointCrossSpanPlottedInches, static_cast<float>(pointMup),
                                            camera.orthoHalfH);
    float x = 0, y = 0, ex = 0, ey = 0;
    camera.WorldToScreen(point.easting, point.northing, point.elevation, width, height, &x, &y);
    camera.WorldToScreen(point.easting + right.x * arm, point.northing + right.y * arm,
                        point.elevation + right.z * arm, width, height, &ex, &ey);
    double half = std::hypot(ex - x, ey - y);
    if (explicitGeometry && pointStyle->markerSizeType == 1 && half > 1.e-9) {
      const double screenHalf = height * pointStyle->markerSize * .005;
      arm *= screenHalf / half;
      half = screenHalf;
    }
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(half)) continue;
    if (Unseen(painter, QRectF(x - half, y - half, 2 * half, 2 * half), 1.0)) continue;
    const bool selected = std::find(state.selectedSurveyPointIndices.begin(), state.selectedSurveyPointIndices.end(),
        static_cast<int>(i)) != state.selectedSurveyPointIndices.end();
    const bool hovered = state.viewportHoverSurveyPointIndex == static_cast<int>(i);
    if (replayActive && !replayGhost && point.id == state.fieldReplay.currentPointId) {
      currentBeaconX = x;
      currentBeaconY = y;
      currentBeaconHalf = half;
      haveCurrentBeacon = true;
    }
    if (replayGhost) {
      painter.save();
      painter.setOpacity(0.22);
    }
    if (markerVisible) {
      QColor markerColor("#f97316");
      if (pointStyle != nullptr) {
        float rgb[3] = {1.f, 0.45f, 0.08f};
        const std::string effective = SurveyPointDisplayColor(state, point,
            component != nullptr ? component->color : pointStyle->color,
            markerLayerRow == state.drawing.drawingLayerTable.end() ? nullptr : &*markerLayerRow);
        CadColorResolveRgb(effective, rgb[0], rgb[1], rgb[2], rgb);
        markerColor = QColor::fromRgbF(std::clamp(rgb[0], 0.f, 1.f), std::clamp(rgb[1], 0.f, 1.f),
                                       std::clamp(rgb[2], 0.f, 1.f));
      }
      painter.setPen(QPen(selected ? QColor(255, 235, 38) : hovered ? QColor(100, 215, 255) : markerColor,
                          selected ? 2.8 : hovered ? 2.6 : 1.5));
      if (explicitGeometry && pointStyle->markerType == 2) {
        DrawPointMarkerBlock(painter, state, point, *pointStyle, *component, camera, width, height,
                             arm * 2.0, selected ? QColor(255, 235, 38) : hovered ? QColor(100, 215, 255) : QColor());
      } else {
        painter.save();
        painter.translate(x, y);
        painter.rotate(explicitGeometry ? -pointStyle->markerRotationRad * 180.0 / 3.14159265358979323846 : 0.0);
        // An AutoCAD POINT marker (markerType 0) draws as a dot without the custom-marker overlays.
        const bool pointMarker = explicitGeometry && pointStyle->markerType == 0;
        const unsigned shape = pointMarker ? 0u : explicitGeometry ? pointStyle->customMarker : 3u;
        if (shape == 0) painter.drawPoint(QPointF(0, 0));
        if (shape == 2) {
          painter.drawLine(QPointF(-half, 0), QPointF(half, 0));
          painter.drawLine(QPointF(0, -half), QPointF(0, half));
        }
        if (shape == 3) {
          painter.drawLine(QPointF(-half, -half), QPointF(half, half));
          painter.drawLine(QPointF(-half, half), QPointF(half, -half));
        }
        if (shape == 4) painter.drawLine(QPointF(0, -half), QPointF(0, half));
        if (explicitGeometry && !pointMarker && (pointStyle->markerOverlay & 1u) != 0)
          painter.drawEllipse(QRectF(-half, -half, half * 2, half * 2));
        if (explicitGeometry && !pointMarker && (pointStyle->markerOverlay & 2u) != 0)
          painter.drawRect(QRectF(-half, -half, half * 2, half * 2));
        painter.restore();
      }
    }
    if (labelVisible && state.drawing.display.surveyPointShowIdInViewport) {
      const double labelMup = ModelSpaceAnnotativeModelUnitsPerPlottedInch(state.drawing.modelUnitsPerPlottedInch,
          &state.drawing.annotationScales, state.currentAnnotationScaleIndex);
      const double textWorld = state.drawing.display.surveyPointLabelPlottedHeightInches * labelMup;
      camera.WorldToScreen(point.easting + right.x * textWorld, point.northing + right.y * textWorld,
                          point.elevation + right.z * textWorld, width, height, &ex, &ey);
      const double textPixels = std::hypot(ex - x, ey - y);
      if (std::isfinite(textPixels) && textPixels > 0.0) {
        painter.save();
        painter.translate(x + 6, y - textPixels * .35);
        const double visibleScale = textPixels / kSurveyLabelLayoutCapPixels;
        painter.scale(visibleScale, visibleScale);
        QFont font = painter.font();
        font.setPixelSize(static_cast<int>(kSurveyLabelLayoutCapPixels));
        painter.setFont(font);
        painter.setPen(QColor(255, 248, 200));
        painter.drawText(QPointF(0, QFontMetricsF(font).ascent()), QString::number(point.id));
        painter.restore();
      }
    }
    if (!photoCounts.empty() && markerVisible && !replayGhost) {
      if (const auto pit = photoCounts.find(point.id); pit != photoCounts.end() && pit->second > 0) {
        const QRectF badge = FieldPhotoBadgeScreenRect(x, y, half, pit->second);
        DrawFieldPhotoBadge(painter, badge, pit->second, selected || hovered);
      }
    }
    if (replayGhost) {
      painter.restore();
    }
  }
  if (haveCurrentBeacon) {
    DrawFieldReplayCurrentBeacon(painter, currentBeaconX, currentBeaconY, currentBeaconHalf);
  }
  if (replayActive) {
    DrawFieldReplayHud(painter, state, width);
  }
  painter.restore();
}

int HitTestFieldPhotoBadge(const AppCommandState& state, double width, double height, const QPointF& pos) {
  if (state.drawing.fieldPhotos.empty() || width <= 0.0 || height <= 0.0) return 0;
  std::unordered_map<int, int> photoCounts;
  photoCounts.reserve(state.drawing.fieldPhotos.size());
  for (const auto& ph : state.drawing.fieldPhotos) {
    if (ph.pointId > 0) ++photoCounts[ph.pointId];
  }
  if (photoCounts.empty()) return 0;

  const auto camera = CadViewCamera(state);
  const auto* viewport = CadFloatingViewport(state);
  const auto right = camera.RightWorld();
  for (std::size_t i = 0; i < state.drawing.surveyPoints.size(); ++i) {
    const SurveyPoint& point = state.drawing.surveyPoints[i];
    if (state.fieldReplay.active &&
        state.fieldReplay.visiblePointIds.find(point.id) == state.fieldReplay.visiblePointIds.end()) {
      continue;
    }
    const auto pit = photoCounts.find(point.id);
    if (pit == photoCounts.end() || pit->second <= 0) continue;
    if (viewport && IsLayerFrozenInViewport(*viewport, point.layer)) continue;
    const auto layer = std::find_if(state.drawing.drawingLayerTable.begin(), state.drawing.drawingLayerTable.end(),
        [&point](const auto& row) { return row.name == point.layer; });
    if (layer != state.drawing.drawingLayerTable.end() && (!layer->on || layer->frozen)) continue;
    const SurveyPointStyleDefinition* pointStyle = FindSurveyPointStyle(state.drawing.surveyPointStyles, point.styleName);
    const double pointMup = ModelObjectUnitsPerPlottedInch(pointStyle == nullptr || pointStyle->annotative,
        state.activeSpaceIndex == kModelSpaceIndex, state.drawing.modelUnitsPerPlottedInch, state.drawing.annotationScales,
        state.currentAnnotationScaleIndex);
    double arm = SurveyPointMarkerHalfWorld(pointStyle, state.drawing.display.surveyPointCrossSpanPlottedInches,
                                            static_cast<float>(pointMup), camera.orthoHalfH);
    float x = 0, y = 0, ex = 0, ey = 0;
    camera.WorldToScreen(point.easting, point.northing, point.elevation, width, height, &x, &y);
    camera.WorldToScreen(point.easting + right.x * arm, point.northing + right.y * arm,
                         point.elevation + right.z * arm, width, height, &ex, &ey);
    double half = std::hypot(ex - x, ey - y);
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(half)) continue;
    const QRectF badge = FieldPhotoBadgeScreenRect(x, y, half, pit->second).adjusted(-3.0, -3.0, 3.0, 3.0);
    if (badge.contains(pos)) return point.id;
  }
  return 0;
}

namespace {

// REQ-492 / REQ-495.2: the alignment overlay (ticks, markers, arrows, labels, design flags) is placed in screen space.
struct AlignmentView {
  const Camera& camera;
  double width = 0.0;
  double height = 0.0;
  double textPx = 0.0;  ///< Label text height on screen (REQ-492.5: a plotted height, so it follows the zoom).
  [[nodiscard]] QPointF Project(alignment::Point2 p) const {
    float sx = 0.f, sy = 0.f;
    camera.WorldToScreen(p.x, p.y, 0.0, width, height, &sx, &sy);
    return QPointF(sx, sy);
  }
};

// An alignment station on screen: the point, unit screen vectors along travel and to its left, and the screen pixels
// per drawing unit there.
struct AlignmentScreenFrame {
  QPointF point;
  QPointF along{1.0, 0.0};
  QPointF left{0.0, -1.0};
  double pixelsPerUnit = 0.0;
};

AlignmentScreenFrame FrameAt(const AlignmentView& view, const alignment::Alignment& al, double rawStation) {
  const alignment::Point2 p = al.GetPointAtStation(rawStation);
  const double az = al.GetBearingAtStation(rawStation);
  AlignmentScreenFrame f;
  f.point = view.Project(p);
  // Bearings run clockwise from north: travel is (sin, cos) and its left is (-cos, sin), one drawing unit long.
  const QPointF along = view.Project({p.x + std::sin(az), p.y + std::cos(az)}) - f.point;
  const QPointF left = view.Project({p.x - std::cos(az), p.y + std::sin(az)}) - f.point;
  const double alongLength = std::hypot(along.x(), along.y());
  const double leftLength = std::hypot(left.x(), left.y());
  assert(std::isfinite(alongLength));
  assert(std::isfinite(leftLength));
  if (alongLength > 1.e-9) f.along = along / alongLength;
  if (leftLength > 1.e-9) f.left = left / leftLength;
  f.pixelsPerUnit = leftLength;
  return f;
}

QColor ResolvedColor(const std::string& storage, const std::string& layerColor) {
  float rgb[3]{1.f, 1.f, 1.f};
  CadColorResolveRgb(CadColorEffectiveStorage(storage.empty() ? std::string("ByLayer") : storage, layerColor), 1.f, 1.f,
                     1.f, rgb);
  return QColor::fromRgbF(rgb[0], rgb[1], rgb[2]);
}

// Splits UTF-8 text into runs of ASCII and of other characters, in order: a stroke font can draw only the first kind.
std::vector<std::pair<bool, std::string>> AsciiRuns(const std::string& text) {
  std::vector<std::pair<bool, std::string>> runs;
  for (const char c : text) {
    const bool ascii = (static_cast<unsigned char>(c) & 0x80u) == 0;
    if (runs.empty() || runs.back().first != ascii) runs.emplace_back(ascii, std::string{});
    runs.back().second.push_back(c);
  }
  return runs;
}

// The face one kind of alignment label is written in (REQ-492.5): its label style's text style, plotted height and
// colour. In an SHX text style the ASCII characters are stroked in that font and any other character (°, Δ, ∞) in a
// TrueType face of the same cap height, because the stroke fonts have no such glyphs (CadFontName.hpp).
struct LabelFace {
  QColor color;
  double px = 0.0;  ///< Cap height on screen.
  Shx::Font* stroke = nullptr;  ///< The SHX font, when the text style names one that loads.
  std::string strokeFamily;
  QFont ttf;
  // REQ-492.5 formatting from the label style: every line is written as prefix + text + suffix; numbers use `linear`
  // decimals and stations `station`; a View-oriented label stays level on the screen.
  std::string prefix, suffix;
  bool viewOriented = false;
  int linear = 2;
  alignment::StationFormat station;

  [[nodiscard]] bool Drawable() const { return std::isfinite(px) && px >= 2.0; }
  [[nodiscard]] double RunWidth(bool ascii, const std::string& run) const {
    if (ascii && stroke != nullptr) return Shx::MeasureWidthPx(*stroke, run, static_cast<float>(px));
    return QFontMetricsF(ttf).horizontalAdvance(QString::fromUtf8(run.c_str()));
  }
  [[nodiscard]] double Width(const std::string& text) const {
    double w = 0.0;
    for (const auto& [ascii, run] : AsciiRuns(prefix + text + suffix)) w += RunWidth(ascii, run);
    return w;
  }
  // Writes `text` with its baseline starting at `start`, in the painter's current transform.
  void Draw(QPainter& painter, QPointF start, const std::string& line) const {
    const std::string text = prefix + line + suffix;
    QPen pen(color, 1.0);
    pen.setCosmetic(true);
    painter.setPen(pen);
    painter.setFont(ttf);
    CadAnnotation strokeText;
    strokeText.fontFamily = strokeFamily;
    double x = start.x();
    for (const auto& [ascii, run] : AsciiRuns(text)) {
      bool drawn = false;
      if (ascii && stroke != nullptr) {
        painter.save();
        painter.translate(x, start.y());
        drawn = DrawStrokeText(painter, strokeText, static_cast<float>(px), run, true);
        painter.restore();
      }
      if (!drawn) painter.drawText(QPointF(x, start.y()), QString::fromUtf8(run.c_str()));
      x += RunWidth(ascii, run);
    }
  }
};

LabelFace MakeLabelFace(const AppCommandState& state, const std::string& styleName, double pixelsPerUnit,
                        const std::string& layerColor) {
  assert(std::isfinite(pixelsPerUnit));
  assert(pixelsPerUnit >= 0.0);
  const AlignmentLabelStyle& style = AlignmentLabelStyles::Resolve(state.drawing.alignmentLabelStyles, styleName);
  LabelFace face;
  face.prefix = style.prefix;
  face.suffix = style.suffix;
  face.viewOriented = style.viewOriented;
  face.linear = AlignmentLabelStyles::Precision(style, state.displayLinearPrecision);
  face.station = AlignmentLabelStyles::StationFormatFor(style, state.drawing.alignmentStationFormat);
  face.color = ResolvedColor(style.color, layerColor);
  face.px = AlignmentLabelStyles::TextHeight(style, state.drawing.modelUnitsPerPlottedInch) * pixelsPerUnit;
  const TextStyle* textStyle = TextStyles::Find(state.drawing.textStyles, style.textStyle);
  const std::string family = TextStyles::EffectiveFontFamily(textStyle != nullptr ? textStyle->fontFamily : std::string{});
  if (cadfont::IsShxFontName(family)) {
    Shx::Font* font = Shx::Resolve(family);
    if (font != nullptr && font->valid()) {
      face.stroke = font;
      face.strokeFamily = family;
    }
  }
  face.ttf = QFont(QString::fromUtf8(cadfont::IsShxFontName(family) ? "Arial" : family.c_str()));
  // A TrueType pixel size is the em height; a capital is about 0.7 em, and a CAD text height is the capital's height.
  face.ttf.setPixelSize(std::clamp(qRound(face.px / 0.7), 1, 4096));
  return face;
}

// Draws `text` along the screen direction `along`, turned so it never reads upside down. `start` is where the text
// begins, or its middle when `centered`. `lift` moves the baseline off the anchor, in pixels, towards the text's top.
void DrawTextAlong(QPainter& painter, const LabelFace& face, QPointF start, QPointF along, const std::string& text,
                   bool centered, double lift) {
  assert(std::isfinite(start.x()) && std::isfinite(start.y()));
  assert(std::isfinite(along.x()) && std::isfinite(along.y()));
  const double textWidth = face.Width(text);
  double angle = face.viewOriented ? 0.0 : std::atan2(along.y(), along.x()) * 180.0 / alignment::kPi;
  double x = centered ? -0.5 * textWidth : 0.0;
  if (face.viewOriented && !centered && along.x() < 0.0) x = -textWidth;  // still reads away from its anchor
  if (angle > 90.0 || angle < -90.0) {
    angle += 180.0;
    if (!centered) x = -textWidth;
  }
  painter.save();
  painter.translate(start);
  painter.rotate(angle);
  face.Draw(painter, QPointF(x, -lift), text);
  painter.restore();
}

// The screen boxes already claimed by an alignment's labels (D-2026-11-04-e). Labels are placed one after another; each
// takes the first of its candidate positions whose box is free, as Civil 3D's dragged labels would be laid out by hand.
class LabelBoxes {
 public:
  [[nodiscard]] bool Free(const QPolygonF& box) const { return Overlaps(box) == 0; }
  [[nodiscard]] std::size_t Overlaps(const QPolygonF& box) const {
    return static_cast<std::size_t>(
        std::count_if(taken_.begin(), taken_.end(), [&](const QPolygonF& t) { return t.intersects(box); }));
  }
  void Take(QPolygonF box) { taken_.push_back(std::move(box)); }

 private:
  std::vector<QPolygonF> taken_;
};

// The box of a band of text beside the line, parallel to it: `width` long, from `nearPx` to `farPx` off the line.
QPolygonF BesideBox(const AlignmentScreenFrame& f, double side, double nearPx, double farPx, double width) {
  assert(farPx >= nearPx);
  assert(width >= 0.0);
  const QPointF a = f.along * (0.5 * width);
  const QPointF n0 = f.left * side * nearPx;
  const QPointF n1 = f.left * side * farPx;
  return QPolygonF({f.point - a + n0, f.point + a + n0, f.point + a + n1, f.point - a + n1});
}

// Text centred `offset` pixels beside the alignment and parallel to it (stations, segments, equations). `side` is +1
// for the left of travel, -1 for the right.
void DrawTextBeside(QPainter& painter, const LabelFace& face, const AlignmentScreenFrame& f, double offset,
                    const std::string& text, double side = 1.0) {
  assert(offset >= 0.0);
  assert(side == 1.0 || side == -1.0);
  if (text.empty() || !face.Drawable()) return;
  DrawTextAlong(painter, face, f.point + f.left * side * (offset + 0.5 * face.px), f.along, text, true, -0.5 * face.px);
}

// Lines of text stacked beside the line at the first free row, from `firstPx` outward, trying `sides` in order. When no
// row is free, the one overlapping the fewest labels is used. Claims the box it uses.
void PlaceStack(QPainter& painter, const LabelFace& face, const AlignmentScreenFrame& f,
                const std::vector<std::string>& lines, const std::vector<double>& sides, double firstPx, LabelBoxes* boxes) {
  assert(boxes != nullptr);
  assert(!sides.empty());
  if (lines.empty() || !face.Drawable()) return;
  double width = 0.0;
  for (const std::string& line : lines) width = std::max(width, face.Width(line));
  const double pad = 0.3 * face.px, step = 1.4 * face.px;
  const double depth = step * static_cast<double>(lines.size() - 1) + face.px;
  constexpr int kRows = 5;  // rows tried per side; alignment::LabelledBounds leaves room for them
  double side = sides.front(), offset = firstPx;
  std::size_t fewest = std::numeric_limits<std::size_t>::max();
  for (int row = 0; row < kRows && fewest > 0; ++row) {
    for (const double s : sides) {
      const double near = firstPx + step * row;
      const std::size_t overlaps = boxes->Overlaps(BesideBox(f, s, near - pad, near + depth + pad, width + 2.0 * pad));
      if (overlaps >= fewest) continue;
      fewest = overlaps;
      side = s;
      offset = near;
      if (fewest == 0) break;
    }
  }
  boxes->Take(BesideBox(f, side, offset - pad, offset + depth + pad, width + 2.0 * pad));
  // Lines read top to bottom on screen: when the stack grows upward, its first line is the outermost.
  const bool upward = (f.left * side).y() < 0.0;
  const size_t n = lines.size();
  for (size_t k = 0; k < n; ++k)
    DrawTextBeside(painter, face, f, offset + step * static_cast<double>(upward ? n - 1 - k : k), lines[k], side);
}

// A leader across the alignment with the text written along it, as Civil 3D draws geometry-point and design-speed
// labels. `side` is +1 for the left of travel, -1 for the right. Claims the leader's box.
void DrawLeaderLabel(QPainter& painter, const LabelFace& face, const AlignmentScreenFrame& f, double side,
                     const std::string& text, LabelBoxes* boxes) {
  assert(side == 1.0 || side == -1.0);
  assert(boxes != nullptr);
  if (text.empty() || !face.Drawable()) return;
  const QPointF out = f.left * side;
  const QPointF across(-out.y(), out.x());
  const double textStart = alignment::kLeaderTextStartHeights * face.px;
  const QPointF p0 = f.point + out * (alignment::kLeaderGapHeights * face.px);
  const QPointF p1 = f.point + out * (textStart + face.Width(text) + alignment::kLeaderOvershootHeights * face.px);
  const QPointF h = across * (1.4 * face.px);
  boxes->Take(QPolygonF({p0 - h, p1 - h, p1 + h, p0 + h}));
  QPen pen(face.color, 1.0);
  pen.setCosmetic(true);
  painter.setPen(pen);
  painter.drawLine(p0, p1);
  DrawTextAlong(painter, face, f.point + out * textStart, out, text, false, 0.25 * face.px);
}

// REQ-492.1/.2 major station text (minor stations are ticks only, D-2026-11-04-c) and equation labels. Station text
// sits left of the line, as Civil 3D draws it, unless something is already there (D-2026-11-04-e).
void DrawAlignmentStationText(QPainter& painter, const AppCommandState& state, const AlignmentView& view,
                              const alignment::Alignment& al, const std::vector<alignment::StationTickLabel>& ticks,
                              const AlignmentLabelSet& ls, double majorTickLength, const std::string& layerColor,
                              LabelBoxes* boxes) {
  assert(ls.majorInterval > 0.0);
  assert(boxes != nullptr);
  const double ppu = FrameAt(view, al, al.StartStation()).pixelsPerUnit;
  const double rowPx = 0.5 * majorTickLength * ppu;
  const LabelFace major = MakeLabelFace(state, ls.majorStyle, ppu, layerColor);
  for (const alignment::StationTickLabel& tick : ticks) {
    if (!tick.major) continue;
    PlaceStack(painter, major, FrameAt(view, al, tick.rawStation), {alignment::FormatStation(tick.displayedStation, major.station)},
               {1.0, -1.0}, rowPx + 0.3 * major.px, boxes);
  }
  if (!ls.equationsOn) return;
  const LabelFace equation = MakeLabelFace(state, ls.equationStyle, ppu, layerColor);
  for (const alignment::EquationLabel& eq : alignment::CollectEquationLabels(al)) {
    const std::string text = "EQ " + alignment::FormatStation(eq.backDisplayed, equation.station) + " = " +
                             alignment::FormatStation(eq.aheadDisplayed, equation.station);
    PlaceStack(painter, equation, FrameAt(view, al, eq.rawStation), {text}, {1.0, -1.0}, rowPx + 0.3 * equation.px, boxes);
  }
}

// A line's bearing goes above it (left of travel) and its length below, as Civil 3D draws them. When either is in the
// way of another label, both are stacked at the first free row on either side (D-2026-11-04-e).
void DrawLineLabel(QPainter& painter, const LabelFace& face, const AlignmentScreenFrame& f,
                   const std::vector<std::string>& lines, LabelBoxes* boxes) {
  assert(lines.size() == 2);
  assert(boxes != nullptr);
  if (!face.Drawable()) return;
  const double pad = 0.3 * face.px, inner = 0.4 * face.px;
  const QPolygonF above = BesideBox(f, 1.0, inner - pad, inner + face.px + pad, face.Width(lines[0]) + 2.0 * pad);
  const QPolygonF below = BesideBox(f, -1.0, inner - pad, inner + face.px + pad, face.Width(lines[1]) + 2.0 * pad);
  if (boxes->Free(above) && boxes->Free(below)) {
    boxes->Take(above);
    boxes->Take(below);
    DrawTextBeside(painter, face, f, inner, lines[0], 1.0);
    DrawTextBeside(painter, face, f, inner, lines[1], -1.0);
    return;
  }
  PlaceStack(painter, face, f, lines, {-1.0, 1.0}, inner, boxes);
}

// REQ-492.3/.5: a label at the middle of each segment once the alignment's segments are labelled. A curve or spiral
// stacks its values on the inside of the turn, as Civil 3D does, moving out or across when that is taken.
void DrawAlignmentSegmentText(QPainter& painter, const AppCommandState& state, const AlignmentView& view,
                              const alignment::Alignment& al, const LabelFace& face, LabelBoxes* boxes) {
  assert(!al.Empty());
  assert(state.displayLinearPrecision >= 0);
  const AngleDisplaySettings angles = CadAngleDisplaySettings(state);
  const int n = static_cast<int>(al.Entities().size());
  const std::vector<std::string> tags = alignment::ShowsTagLabels(al) ? alignment::SegmentTags(al) : std::vector<std::string>{};
  for (int i = 0; i < n; ++i) {
    if (!alignment::SegmentIsLabelled(al, i)) continue;  // REQ-492.3 single segment labels
    const alignment::Entity& e = al.Entities()[static_cast<size_t>(i)];
    const double mid = 0.5 * (al.EntityStartStation(i) + al.EntityEndStation(i));
    const AlignmentScreenFrame f = FrameAt(view, al, mid);
    if (!tags.empty()) {  // REQ-493.1: a table lists these segments, so each label is its tag
      PlaceStack(painter, face, f, {tags[static_cast<size_t>(i)]}, {1.0, -1.0}, 0.6 * face.px, boxes);
      continue;
    }
    alignment::CurveData cd;
    alignment::SpiralData sd;
    std::vector<std::string> lines;
    if (e.kind == alignment::EntityKind::Line) {
      DrawLineLabel(painter, face, f, alignment::LineLabelLines(e, face.linear, angles), boxes);
      continue;
    }
    if (e.kind == alignment::EntityKind::Arc && al.CurveDataFor(i, &cd))
      lines = alignment::CurveLabelLines(cd, face.linear, angles);
    else if (e.kind == alignment::EntityKind::Spiral && alignment::SpiralDataFor(i, al, &sd))
      lines = alignment::SpiralLabelLines(sd, face.linear);
    const double inside = e.right ? -1.0 : 1.0;
    PlaceStack(painter, face, f, lines, {inside, -inside}, 0.6 * face.px, boxes);
  }
}

// REQ-492: every label an alignment's label set and segment flag ask for, each in its label style (REQ-492.5).
void DrawAlignmentLabels(QPainter& painter, const AppCommandState& state, const AlignmentView& view,
                         const alignment::Alignment& al, const std::vector<alignment::StationTickLabel>& ticks,
                         const AlignmentLabelSet& ls, const AlignmentStyle* sty, const std::string& layerColor,
                         LabelBoxes* claimed) {
  assert(!al.Empty());
  assert(claimed != nullptr);
  const double ppu = FrameAt(view, al, al.StartStation()).pixelsPerUnit;
  // Leaders first (they stay where Civil 3D puts them), then the long segment labels, then the short station text,
  // each stepping around what is already placed (D-2026-11-04-e).
  LabelBoxes& boxes = *claimed;
  if (ls.geometryPointsOn) {  // REQ-492.1: the first Geometry Points item, then any further ones in their own styles
    std::vector<std::pair<const std::string*, const std::vector<std::string>*>> items{{&ls.geometryStyle, &ls.geometryCodes}};
    for (const AlignmentGeometryLabelItem& item : ls.extraGeometryItems) items.emplace_back(&item.style, &item.codes);
    for (const auto& [styleName, codes] : items) {
      const LabelFace face = MakeLabelFace(state, *styleName, ppu, layerColor);
      for (const alignment::GeometryPointLabel& gp : alignment::CollectGeometryPointLabels(al, face.station))
        if (AlignmentLabelStyles::ItemLabelsCode(*codes, alignment::GeometryPointAbbreviation(gp.code)))
          DrawLeaderLabel(painter, face, FrameAt(view, al, gp.internalStation), 1.0, gp.text, &boxes);
    }
  }
  if (ls.designSpeedsOn) {
    const LabelFace face = MakeLabelFace(state, ls.speedStyle, ppu, layerColor);
    const bool metric = state.drawing.drawingInsUnits == 4 || state.drawing.drawingInsUnits == 6;
    for (const alignment::DesignSpeedLabel& d : alignment::CollectDesignSpeedLabels(al, metric, face.station))
      DrawLeaderLabel(painter, face, FrameAt(view, al, d.internalStation), -1.0, d.text, &boxes);
  }
  if (alignment::HasSegmentLabels(al))
    DrawAlignmentSegmentText(painter, state, view, al, MakeLabelFace(state, ls.segmentStyle, ppu, layerColor), &boxes);
  DrawAlignmentStationText(painter, state, view, al, ticks, ls, sty != nullptr ? sty->majorTickLength : 0.0, layerColor,
                           &boxes);
  // REQ-492.4: station/offset labels, fixed or relative, drawn where they resolve on the current geometry.
  const LabelFace offsetFace = MakeLabelFace(state, ls.offsetStyle, ppu, layerColor);
  for (const alignment::StationOffsetLabel& sl : al.stationLabels) {
    const alignment::StationOffsetLabelPlacement placed =
        alignment::PlaceStationOffsetLabel(al, sl, offsetFace.linear, offsetFace.station);
    if (!placed.onAlignment || !offsetFace.Drawable()) continue;
    if (!placed.dragged && !sl.showCoordinates) {
      offsetFace.Draw(painter, view.Project(placed.point), placed.text);
      continue;
    }
    const QPointF anchor = view.Project(placed.point);
    const QPointF target = view.Project(placed.labelPoint);
    std::vector<std::string> lines = placed.lines;
    if (sl.showCoordinates) {
      const double worldE = placed.point.x + state.drawing.worldDocumentOriginX;
      const double worldN = placed.point.y + state.drawing.worldDocumentOriginY;
      lines.push_back("NORTHING=" + FormatLinear(worldN, offsetFace.linear));
      lines.push_back("EASTING=" + FormatLinear(worldE, offsetFace.linear));
    }
    if (lines.empty()) lines.push_back(placed.text);
    const double lineStep = offsetFace.px * 1.35;
    double maxW = 0.0;
    for (const std::string& line : lines) maxW = std::max(maxW, offsetFace.Width(line));
    const bool toLeft = target.x() < anchor.x();
    const double landing = std::max(6.0, offsetFace.px * 0.6);
    const QPointF elbow = target;
    const QPointF textOrigin = toLeft ? QPointF(elbow.x() - landing - maxW, elbow.y())
                                      : QPointF(elbow.x() + landing, elbow.y());
    if (placed.dragged) {
      painter.setPen(QPen(offsetFace.color, 1));
      painter.drawLine(anchor, elbow);
      painter.drawLine(elbow, QPointF(toLeft ? elbow.x() - landing : elbow.x() + landing, elbow.y()));
      const double cross = std::max(2.5, offsetFace.px * 0.25);
      painter.drawLine(QPointF(anchor.x() - cross, anchor.y()), QPointF(anchor.x() + cross, anchor.y()));
      painter.drawLine(QPointF(anchor.x(), anchor.y() - cross), QPointF(anchor.x(), anchor.y() + cross));
    }
    const QPointF labelOrigin = placed.dragged ? textOrigin : anchor;
    const double startY = labelOrigin.y() - 0.5 * (static_cast<double>(lines.size()) - 1.0) * lineStep;
    for (std::size_t li = 0; li < lines.size(); ++li)
      offsetFace.Draw(painter, QPointF(labelOrigin.x(), startY + static_cast<double>(li) * lineStep), lines[li]);
  }
}

// REQ-491 Markers tab: one geometry point marker in its shape, `halfSize` drawing units across each way.
void DrawAlignmentMarker(QPainter& painter, const AlignmentView& view, alignment::Point2 q, const AlignmentMarkerSpec& m) {
  assert(std::isfinite(q.x) && std::isfinite(q.y));
  assert(m.halfSize >= 0.0);
  const double h = m.halfSize;
  switch (m.shape) {
    case AlignmentMarkerShape::Cross:
      painter.drawLine(view.Project({q.x - h, q.y}), view.Project({q.x + h, q.y}));
      painter.drawLine(view.Project({q.x, q.y - h}), view.Project({q.x, q.y + h}));
      return;
    case AlignmentMarkerShape::X:
      painter.drawLine(view.Project({q.x - h, q.y - h}), view.Project({q.x + h, q.y + h}));
      painter.drawLine(view.Project({q.x - h, q.y + h}), view.Project({q.x + h, q.y - h}));
      return;
    case AlignmentMarkerShape::Circle: {
      const QPointF c = view.Project(q);
      const double r = std::hypot(view.Project({q.x + h, q.y}).x() - c.x(), view.Project({q.x + h, q.y}).y() - c.y());
      painter.setBrush(Qt::NoBrush);
      painter.drawEllipse(c, r, r);
      return;
    }
    case AlignmentMarkerShape::Square:
      painter.setBrush(Qt::NoBrush);
      painter.drawPolygon(QPolygonF({view.Project({q.x - h, q.y - h}), view.Project({q.x + h, q.y - h}),
                                     view.Project({q.x + h, q.y + h}), view.Project({q.x - h, q.y + h})}));
      return;
    case AlignmentMarkerShape::None: return;
  }
}

// REQ-491 station ticks across the alignment at its label-set stations, and geometry point crosses.
void DrawAlignmentTicksAndMarkers(QPainter& painter, const AlignmentView& view, const alignment::Alignment& al,
                                  const std::vector<alignment::StationTickLabel>& ticks, const AlignmentStyle& sty,
                                  const std::string& layerColor) {
  assert(sty.majorTickLength >= 0.0 && sty.minorTickLength >= 0.0);
  assert(sty.markerHalfSize >= 0.0);
  if (sty.ticks.visible) {
    painter.setPen(QPen(ResolvedColor(sty.ticks.color, layerColor), 1));
    double a0 = -0.5, a1 = 0.5;  // side 0: both sides of the line
    if (sty.tickSide == 1) { a0 = 0.0; a1 = -1.0; }  // left
    if (sty.tickSide == 2) { a0 = 0.0; a1 = 1.0; }   // right
    for (const alignment::StationTickLabel& tick : ticks) {
      const alignment::Point2 p = al.GetPointAtStation(tick.rawStation);
      const double az = al.GetBearingAtStation(tick.rawStation);
      const double nx = std::cos(az), ny = -std::sin(az);  // right of travel
      const double len = tick.major ? sty.majorTickLength : sty.minorTickLength;
      painter.drawLine(view.Project({p.x + a0 * len * nx, p.y + a0 * len * ny}),
                       view.Project({p.x + a1 * len * nx, p.y + a1 * len * ny}));
    }
  }
  if (!sty.markers.visible) return;
  const QColor styleColor = ResolvedColor(sty.markers.color, layerColor);
  for (const alignment::GeometryPoint& gp : al.GeometryPoints()) {
    using GC = alignment::GeometryPointCode;
    // Only points on the line are marked; a curve's PI and centre lie off it, as in Civil 3D's default styles.
    if (gp.code == GC::LineMidPt || gp.code == GC::CurveMidPt || gp.code == GC::CurveCenter || gp.code == GC::CurvePI ||
        gp.code == GC::SpiralPI)
      continue;
    const std::string code = alignment::GeometryPointAbbreviation(gp.code);
    const auto spec = std::find_if(sty.codeMarkers.begin(), sty.codeMarkers.end(),
                                   [&](const AlignmentMarkerSpec& m) { return m.code == code; });
    AlignmentMarkerSpec marker{code, AlignmentMarkerShape::Cross, sty.markerHalfSize, "ByLayer"};
    if (spec != sty.codeMarkers.end()) marker = *spec;
    const bool byLayer = marker.color.empty() || marker.color == "ByLayer";
    painter.setPen(QPen(byLayer ? styleColor : ResolvedColor(marker.color, layerColor), 1));
    DrawAlignmentMarker(painter, view, gp.point, marker);
  }
}

// REQ-491 direction arrow at the middle of the alignment.
void DrawAlignmentArrow(QPainter& painter, const AlignmentView& view, const alignment::Alignment& al,
                        const AlignmentStyle& sty, const std::string& layerColor) {
  assert(!al.Empty());
  assert(sty.arrowLength >= 0.0);
  painter.setPen(QPen(ResolvedColor(sty.arrows.color, layerColor), 1));
  const double mid = 0.5 * (al.StartStation() + al.EndStation());
  const alignment::Point2 p = al.GetPointAtStation(mid);
  const double az = al.GetBearingAtStation(mid);
  const double tx = std::sin(az), ty = std::cos(az);
  const double L = sty.arrowLength;
  const alignment::Point2 tip{p.x + 0.5 * L * tx, p.y + 0.5 * L * ty};
  painter.drawLine(view.Project({p.x - 0.5 * L * tx, p.y - 0.5 * L * ty}), view.Project(tip));
  for (const double turn : {0.5236, -0.5236}) {  // the two barbs, 30 degrees either side of the back-pointing direction
    const double c = std::cos(turn), sn = std::sin(turn);
    const double bx = -tx * c + ty * sn;  // (-tx, -ty) rotated by turn
    const double by = -tx * sn - ty * c;
    painter.drawLine(view.Project(tip), view.Project({tip.x + 0.25 * L * bx, tip.y + 0.25 * L * by}));
  }
}

// REQ-502: where the design-check markers go, one per failing entity, at the entity's midpoint on screen.
std::vector<QPointF> DesignWarningPoints(const AppCommandState& state, const AlignmentView& view,
                                         const alignment::Alignment& al) {
  assert(!al.Empty());
  assert(view.width > 0.f && view.height > 0.f);
  std::vector<QPointF> points;
  const alignment::AlignmentCheckSet* checkSet =
      alignment::FindCheckSet(state.drawing.alignmentCheckSets, AlignmentStyles::EffectiveCheckSetName(state.drawing.alignmentStyles, al));
  if (checkSet == nullptr) return points;
  for (const alignment::DesignFinding& fd : alignment::CheckDesign(al, *checkSet, state.displayLinearPrecision)) {
    const int idx = fd.entity - 1;
    points.push_back(view.Project(al.GetPointAtStation(0.5 * (al.EntityStartStation(idx) + al.EntityEndStation(idx)))));
  }
  return points;
}

// The marker's height in pixels: one label text height on paper, but never under 10 pixels, so a failure stays visible
// when zoomed out (D-2026-11-04-d).
double DesignWarningHeight(const AlignmentView& view) {
  constexpr double kMinPx = 10.0;
  return std::isfinite(view.textPx) ? std::max(view.textPx, kMinPx) : kMinPx;
}

// REQ-502 / D-2026-11-04-d: an amber warning triangle with "!" centred on each entity that fails its design check,
// whatever the style shows, as Civil 3D marks a criteria violation.
void DrawAlignmentDesignWarnings(QPainter& painter, const AlignmentView& view, const std::vector<QPointF>& points) {
  assert(view.width > 0.f && view.height > 0.f);
  assert(std::isfinite(view.textPx));
  const double h = DesignWarningHeight(view);
  const QColor amber("#f5a31a");
  QPen pen(amber, std::max(1.5, 0.1 * h));
  pen.setJoinStyle(Qt::MiterJoin);
  painter.setBrush(Qt::NoBrush);
  for (const QPointF& c : points) {
    const double half = h / std::sqrt(3.0);  // half the side of an equilateral triangle of height h
    painter.setPen(pen);
    painter.drawPolygon(QPolygonF({c + QPointF(0.0, -2.0 * h / 3.0), c + QPointF(half, h / 3.0), c + QPointF(-half, h / 3.0)}));
    painter.drawLine(c + QPointF(0.0, -0.33 * h), c + QPointF(0.0, 0.05 * h));
    painter.setPen(Qt::NoPen);
    painter.setBrush(amber);
    painter.drawEllipse(c + QPointF(0.0, 0.18 * h), 0.06 * h, 0.06 * h);
    painter.setBrush(Qt::NoBrush);
  }
}

void DrawQtAlignmentOverlay(QPainter& painter, const AppCommandState& state, AlignmentView view,
                            const alignment::Alignment& al) {
  assert(view.width > 0.f && view.height > 0.f);
  assert(std::isfinite(view.width) && std::isfinite(view.height));
  if (al.Empty() || CadEntityIdHidden(&state.hiddenEntityIds, al.id)) return;
  view.textPx = AlignmentLabelStyles::TextHeight(AlignmentLabelStyles::Resolve(state.drawing.alignmentLabelStyles,
                                                                               AlignmentLabelStyles::kStandardName),
                                                 state.drawing.modelUnitsPerPlottedInch) *
                FrameAt(view, al, al.StartStation()).pixelsPerUnit;
  const CadLayerRow* layer = FindDrawingLayerRowCi(state, al.layer.empty() ? std::string("0") : al.layer);
  if (layer != nullptr && (!layer->on || layer->frozen)) return;  // REQ-495.4
  const std::string layerColor = layer != nullptr ? layer->color : "White";
  // The label set decides the station TEXT and where ticks sit; the style decides what is drawn (REQ-491). A missing
  // style or label set (already logged at load) reads as Standard.
  const AlignmentLabelSet* ls = AlignmentLabelSets::Resolve(state.drawing.alignmentLabelSets, al.labelSet);
  const AlignmentStyle* sty = AlignmentStyles::Resolve(state.drawing.alignmentStyles, al.style);
  const std::vector<alignment::StationTickLabel> ticks =
      ls != nullptr ? alignment::CollectMajorMinorStationTicks(al, ls->majorInterval, ls->minorInterval,
                                                               ls->majorStationsOn, ls->minorStationsOn)
                    : std::vector<alignment::StationTickLabel>{};
  const std::vector<QPointF> warnings = DesignWarningPoints(state, view, al);
  // Text under two pixels cannot be read; each label face skips it, as other drawing text is skipped zoomed far out.
  if (ls != nullptr && (sty == nullptr || sty->labelsVisible)) {
    LabelBoxes boxes;  // labels keep clear of the design-check markers
    const double h = DesignWarningHeight(view);
    for (const QPointF& c : warnings) boxes.Take(QPolygonF(QRectF(c.x() - h, c.y() - h, 2.0 * h, 2.0 * h)));
    DrawAlignmentLabels(painter, state, view, al, ticks, *ls, sty, layerColor, &boxes);
  }
  if (sty != nullptr) DrawAlignmentTicksAndMarkers(painter, view, al, ticks, *sty, layerColor);
  if (sty != nullptr && sty->arrows.visible) DrawAlignmentArrow(painter, view, al, *sty, layerColor);
  DrawAlignmentDesignWarnings(painter, view, warnings);
}

}  // namespace

void MeasureQtDrawnText(float pixels, const std::string& wire, const std::string& family, float* width, float* height) {
  // The model view draws an SHX-named TEXT with DrawStrokeText, whatever its characters (issue #1624).
  auto* font = cadfont::IsShxFontName(family) ? Shx::Resolve(family) : nullptr;
  if (!font || !font->valid()) {
    MeasureQtText(pixels, wire, family, width, height);
    return;
  }
  const QFontMetricsF fallback(QtCapHeightFont("Arial", pixels));
  if (width) *width = StrokeTextWidth(*font, pixels, fallback, MtextRichFlattenToPlain(wire));
  // Cap height plus room for descenders, which drop about a third of it below the baseline.
  if (height) *height = pixels * 4.f / 3.f;
}

float MeasureQtMtextHeight(float pixels, const std::string& wire, const std::string& family, float wrapWidthPx) {
  // The same two layouts DrawQtModelAnnotations draws with: SHX strokes, else a Qt text document.
  if (cadfont::IsShxFontName(family))
    if (auto* font = Shx::Resolve(family); font && font->valid())
      return static_cast<float>(LayoutStrokeMtext(*font, pixels, wire, wrapWidthPx, 1, 0.0, OutlineAdvance).height + pixels * 0.3);
  QTextDocument document;
  PopulateQtText(document, pixels, wire, family);
  document.setTextWidth(std::max(1.f, wrapWidthPx));
  return static_cast<float>(document.size().height());
}

// Whether the object \p is names shows as selected: picked, under the cursor, or caught by the open selection
// box. Only where it can be picked: model space, or the layout viewport being edited.
template <class Is>
static bool AnyLit(const AppCommandState& state, const Viewport* vp, const Is& is) {
  if (vp != nullptr && vp != CadFloatingViewport(state)) return false;
  return std::any_of(state.selection.begin(), state.selection.end(), is) ||
         (state.viewportHoverEntityValid && is(state.viewportHoverEntity)) ||
         (state.selBoxWaitingSecond && std::any_of(state.selBoxPreview.begin(), state.selBoxPreview.end(), is));
}

// The model view, or with \p vp a sheet viewport's: its annotation scale and frozen layers apply, and the
// selection, drafts and drawing aids of the model view are left out.
QTextDocument& QtAnnotationTextCache::layout(float pixels, const std::string& text, const std::string& family,
                                           const QColor& color) {
  const int capHeight = std::clamp(qRound(pixels), 1, 4096);
  QByteArray key;
  QDataStream stream(&key, QIODevice::WriteOnly);
  stream << capHeight << color << QByteArray::fromStdString(family) << QByteArray::fromStdString(text);
  if (auto* cached = m_Layouts.object(key))
    return *cached;
  auto document = std::make_unique<QTextDocument>();
  PopulateQtText(*document, static_cast<float>(capHeight), text, family, color);
  document->adjustSize();
  auto* result = document.release();
  m_Layouts.insert(key, result);
  return *result;
}

static double LayoutAnnotationMtext(QTextDocument& document, const CadAnnotation& annotation,
                                    float fontPixels, double boxWidth, double boxHeight) {
  document.setTextWidth(boxWidth);
  if (annotation.surveyPointLabelForId >= 0) document.setTextWidth(std::max(boxWidth, document.idealWidth()));
  const int attachment = std::clamp(annotation.mtextAttach, 1, 9) - 1;
  auto option = document.defaultTextOption();
  option.setAlignment(attachment % 3 == 1 ? Qt::AlignHCenter : attachment % 3 == 2 ? Qt::AlignRight : Qt::AlignLeft);
  document.setDefaultTextOption(option);
  if (annotation.mtextBaselineSpacing != 1.4 || annotation.mtextExactSpacing) {
    const auto rule = annotation.mtextExactSpacing ? QTextBlockFormat::FixedHeight : QTextBlockFormat::MinimumHeight;
    for (QTextBlock block = document.begin(); block.isValid(); block = block.next()) {
      QTextCursor cursor(block);
      auto format = block.blockFormat();
      format.setLineHeight(fontPixels * annotation.mtextBaselineSpacing, rule);
      cursor.setBlockFormat(format);
    }
  }
  // AutoCAD measures the frame from the top line's capitals to the last baseline.
  const QFontMetricsF metrics(document.defaultFont());
  const double above = metrics.ascent() - fontPixels;
  const double block = document.size().height() - above - metrics.descent();
  return .5 * (attachment / 3) * (boxHeight - block) - above;
}

void DrawQtPaperAnnotationText(QPainter& painter, const CadAnnotation& annotation, double pixelsPerInch) {
  constexpr float cap = 100.f;
  const double scale = annotation.plottedHeightInches * pixelsPerInch / cap;
  if (!(scale > 0.0) || !std::isfinite(scale)) return;
  painter.save();
  painter.scale(scale, scale);
  QPen pen = painter.pen();
  pen.setCosmetic(true);
  painter.setPen(pen);
  painter.setFont(QtCapHeightFont(annotation.fontFamily, cap));
  if (annotation.kind == CadAnnotation::Kind::Mtext) {
    const double width = CadMtextFrameWidth(annotation) * pixelsPerInch / scale;
    const double height = CadMtextFrameHeight(annotation) * pixelsPerInch / scale;
    if (!DrawStrokeMtext(painter, annotation, cap, annotation.text, width, height)) {
      QTextDocument document;
      PopulateQtText(document, cap, annotation.text, annotation.fontFamily, painter.pen().color());
      painter.translate(0, LayoutAnnotationMtext(document, annotation, cap, width, height));
      document.drawContents(&painter);
    }
  } else if (DrawStrokeText(painter, annotation, cap, annotation.text, false)) {
    if (annotation.underline) {
      auto* font = Shx::Resolve(annotation.fontFamily);
      const auto plain = MtextRichFlattenToPlain(annotation.text);
      const float width = StrokeTextWidth(*font, cap, QFontMetricsF(QtCapHeightFont("Arial", cap)), plain);
      painter.drawLine(QPointF(0, cap * 1.1), QPointF(width, cap * 1.1));
    }
  } else {
    QFont font = painter.font();
    font.setUnderline(annotation.underline);
    painter.setFont(font);
    painter.drawText(QPointF(0, cap), QString::fromUtf8(annotation.text.c_str()));
  }
  painter.restore();
}

bool QtAnnotationTextCache::drawModelText(QPainter& painter, const CadAnnotation& annotation,
                                          const std::string& text, const QColor& color,
                                          float fontPixels, double worldPerPixel) {
  const bool mtext = annotation.kind == CadAnnotation::Kind::Mtext;
  const QTransform transform = painter.worldTransform();
  const double scale = painter.device()->devicePixelRatioF() *
      std::max(std::hypot(transform.m11(), transform.m12()), std::hypot(transform.m21(), transform.m22()));
  if (!(scale > 0.0 && scale <= 1.0)) return false;
  // Use the next resolution up so zooming and panning can reuse the same glyph image.
  const double rasterScale = std::exp2(std::ceil(std::log2(std::max(scale, 1.0 / 16.0))));
  const double boxWidth = mtext ? std::max(1.0, CadMtextFrameWidth(annotation) / worldPerPixel) : 0.0;
  const double boxHeight = mtext ? std::max(1.0, CadMtextFrameHeight(annotation) / worldPerPixel) : 0.0;
  QByteArray key;
  QDataStream stream(&key, QIODevice::WriteOnly);
  stream << mtext << fontPixels << color << boxWidth << boxHeight
         << (mtext ? annotation.mtextAttach : 0) << rasterScale
         << QByteArray::fromStdString(annotation.fontFamily) << QByteArray::fromStdString(text);
  auto* cached = m_ModelText.object(key);
  if (!cached) {
    QTextDocument document;
    PopulateQtText(document, fontPixels, text, annotation.fontFamily, color);
    double offset = 0.0;
    if (mtext)
      offset = LayoutAnnotationMtext(document, annotation, fontPixels, boxWidth, boxHeight);
    else {
      document.adjustSize();
      offset = -QFontMetricsF(document.defaultFont()).ascent();
    }
    const int padding = qCeil(fontPixels * .25 * rasterScale) + 2;
    const double w = document.size().width() * rasterScale + 2 * padding;
    const double h = document.size().height() * rasterScale + 2 * padding;
    if (!(w > 0 && w <= 2048 && h > 0 && h <= 1024 && std::isfinite(offset))) return false;
    auto entry = std::make_unique<ModelTextImage>();
    entry->image = QImage(qCeil(w), qCeil(h), QImage::Format_ARGB32_Premultiplied);
    if (entry->image.isNull()) return false;
    entry->image.fill(Qt::transparent);
    QPainter raster(&entry->image);
    raster.setRenderHint(QPainter::TextAntialiasing);
    raster.translate(padding, padding);
    raster.scale(rasterScale, rasterScale);
    document.drawContents(&raster);
    raster.end();
    entry->bounds = QRectF(-padding / rasterScale, offset - padding / rasterScale,
                          entry->image.width() / rasterScale, entry->image.height() / rasterScale);
    const qsizetype cost = entry->image.sizeInBytes() + key.size() + static_cast<qsizetype>(sizeof(ModelTextImage));
    if (cost > m_ModelText.maxCost()) return false;
    cached = entry.release();
    m_ModelText.insert(key, cached, cost);
  }
  painter.setRenderHint(QPainter::SmoothPixmapTransform);
  painter.drawImage(cached->bounds, cached->image);
  return true;
}

template <class Project, class Ink, class StoredColor>
static void DrawTable(QPainter& painter, const AppCommandState& state, const CadTable& table,
                      const EntityAttributes* attrs, const CadLayerRow* layer, bool selected,
                      bool modelSpace, float modelUnitsPerPlottedInch, Project project, Ink ink,
                      StoredColor storedColor) {
  if (table.cols <= 0) return;
  const CadTableStyle* tableStyle = CadTableFindStyle(state.drawing.tableStyles, table.styleName);
  const std::map<std::string, std::string> noProperties;
  const auto& properties = tableStyle ? tableStyle->props : noProperties;
  const auto cellKind = [&](std::size_t ci) -> std::string {
    const auto row = ci / static_cast<std::size_t>(table.cols);
    return row == 0 && table.mergeTitleRow ? "Title" : row == static_cast<std::size_t>(table.mergeTitleRow ? 1 : 0) ? "Header" : "Data";
  };
  const CadLayerRow* layerForColor = layer;
  auto resolveTableColor = [&](const std::string& storage, float fallbackR, float fallbackG, float fallbackB) {
    float rgb[3] = {fallbackR, fallbackG, fallbackB};
    if (!storage.empty())
      CadColorResolveRgb(CadColorEffectiveStorage(storage, layerForColor ? layerForColor->color : "White"),
                         fallbackR, fallbackG, fallbackB, rgb);
    else if (attrs)
      CadColorResolveRgb(storedColor(attrs->color, layerForColor), fallbackR, fallbackG, fallbackB, rgb);
    return selected ? QColor("#62aaff") : QColor::fromRgbF(rgb[0], rgb[1], rgb[2]);
  };
  const QColor gridColor = ink(resolveTableColor(tableStyle ? tableStyle->gridLineColor : std::string{}, 1.f, 1.f, 1.f));
  const QColor borderColor = ink(resolveTableColor(tableStyle ? tableStyle->borderColor : std::string{}, 1.f, 1.f, 1.f));
  QPen gridPen(gridColor, selected ? 1.8 : 1.2);
  gridPen.setCosmetic(true);
  painter.setPen(gridPen);
  std::vector<CadTableCellRect> cells;
  CadTableLayoutWorldCells(table, &cells);
  const auto cellProject = [&](double x, double y) {
    // Where the point stands: in the table's own plane when it is tilted (issue #1700).
    const ray3d::Vec3 q = CadTableLocalToPoint3(table, x, y);
    return project(q.x, q.y, q.z);
  };
  {
    QPolygonF corners;  // the cells' corners bound the table, its text included (it is clipped to its cells)
    for (std::size_t ci = 0; ci < cells.size(); ++ci) {
      const auto cell = CadTableLocalCellRect(table, static_cast<int>(ci));
      corners << cellProject(cell.x0, cell.y0) << cellProject(cell.x1, cell.y0) << cellProject(cell.x0, cell.y1)
              << cellProject(cell.x1, cell.y1);
    }
    if (!corners.isEmpty() && Unseen(painter, corners.boundingRect(), StrokeMargin(painter, gridPen))) return;
  }
  for (std::size_t ci = 0; ci < cells.size(); ++ci) {
    const auto cell = CadTableLocalCellRect(table, static_cast<int>(ci));
    if (cell.x1 <= cell.x0 || cell.y1 <= cell.y0) continue;
    const auto tl = cellProject(cell.x0, cell.y0), tr = cellProject(cell.x1, cell.y0);
    const std::string kind = cellKind(ci);
    const auto fill = StyleProperty(properties, kind + ".fillColor", "None");
    painter.save();
    if (const std::string* swatch = CadTableLegendSwatch(table, ci)) painter.setBrush(QColor(QString::fromStdString(*swatch)));
    else if (fill != "None") painter.setBrush(resolveTableColor(fill, 1, 1, 1));
    else painter.setBrush(Qt::NoBrush);
    if (!StyleFlag(properties, kind + ".bordersVisible", true) && !selected) painter.setPen(Qt::NoPen);
    else {
      QPen borderPen = gridPen;
      borderPen.setColor(ink(resolveTableColor(StyleProperty(properties, kind + ".borderColor"), 1, 1, 1)));
      painter.setPen(borderPen);
    }
    painter.drawPolygon(QPolygonF{tl, tr, cellProject(cell.x1, cell.y1), cellProject(cell.x0, cell.y1)});
    painter.restore();
  }
  for (std::size_t ci = 0; ci < cells.size(); ++ci) {
    const auto cell = CadTableLocalCellRect(table, static_cast<int>(ci));
    if (cell.x1 <= cell.x0 || cell.y1 <= cell.y0) continue;
    if (ci >= table.cells.size() || table.cells[ci].empty() || CadTableLegendSwatch(table, ci)) continue;
    // The cell's edges as its text reads: rows may run up from the top edge (issue #1700).
    const double textTop = CadTableCellTextTop(table, cell), textBottom = CadTableCellTextBottom(table, cell);
    const auto tl = cellProject(cell.x0, textTop), tr = cellProject(cell.x1, textTop);
    const std::size_t row = ci / static_cast<std::size_t>(table.cols);
    const std::string& textColorStorage = tableStyle == nullptr ? std::string{} :
        row == 0 && table.mergeTitleRow ? tableStyle->titleTextColor :
        row == static_cast<std::size_t>(table.mergeTitleRow ? 1 : 0) ? tableStyle->headerTextColor :
                                                                           tableStyle->dataTextColor;
    const QColor textColor = ink(resolveTableColor(textColorStorage, 1.f, 1.f, 1.f));
    const auto kind = cellKind(ci);
    const double textHeight =
        CadTableCellTextHeight(table, ci, StyleNumber(properties, kind + ".textHeight", table.plottedHeightInches));
    if (!(textHeight > 0.f) || !std::isfinite(textHeight)) continue;
    std::string family = table.fontFamily;
    const std::string styleName = StyleProperty(properties, kind + ".textStyle");
    if (const auto* style = TextStyles::Find(state.drawing.textStyles, styleName)) family = style->fontFamily;
    const double textWorld = std::max(textHeight * modelUnitsPerPlottedInch, 1.e-5);
    const auto cap = cellProject(cell.x0, textTop + textWorld);
    const double cellWidth = cell.x1 - cell.x0, cellHeight = cell.y1 - cell.y0;
    const double pxDown = std::hypot(cap.x() - tl.x(), cap.y() - tl.y());
    const double pxRow = std::hypot(tr.x() - tl.x(), tr.y() - tl.y()) * textWorld / cellWidth;
    const double pxMax = std::max(pxDown, pxRow);
    if (!std::isfinite(pxMax) || (!modelSpace && pxMax < .5)) continue;
    // Lay out the cell in its own plane so glyph spacing and truncation stay stable while zooming.
    constexpr float fontPx = 100.f;
    const QFont font = QtCapHeightFont(family, fontPx);
    painter.save();
    painter.setFont(font);
    QPen textPen(textColor);
    textPen.setCosmetic(true);  // SHX strokes keep their width through the projected axes
    painter.setPen(textPen);
    const auto alignment = CadTableCellAlignment(
        table, ci, StyleProperty(properties, kind + ".alignment", CadTableDefaultTextAlignment(table, row)));
    const bool centerInCell = alignment.find("Center") != std::string::npos;
    const auto bottom = cellProject(cell.x0, textBottom);
    // One text pixel along the row and down the cell, as they project: the text lies in the table's
    // surface in any view (issue #1700). In plan this is a plain rotation.
    const double worldPerPixel = textWorld / fontPx;
    const QPointF alongRow = (tr - tl) * (worldPerPixel / cellWidth), downCell = (bottom - tl) * (worldPerPixel / cellHeight);
    if (!std::isfinite(alongRow.x()) || !std::isfinite(alongRow.y()) || !std::isfinite(downCell.x()) ||
        !std::isfinite(downCell.y())) {
      painter.restore();
      continue;
    }
    const float boxWidth = static_cast<float>(cellWidth / worldPerPixel);
    const float pad = static_cast<float>(std::max(0.0, StyleNumber(properties, kind + ".horizontalMargin", 0) * table.styleMarginScale * fontPx / textHeight));
    const float verticalPad = static_cast<float>(std::max(0.0, StyleNumber(properties, kind + ".verticalMargin", 0) * table.styleMarginScale * fontPx / textHeight));
    const float boxHeight = static_cast<float>(cellHeight / worldPerPixel);
    const QPolygonF cellPoly{tl, tr, cellProject(cell.x1, textBottom), cellProject(cell.x0, textBottom)};
    painter.setClipRegion(QRegion(cellPoly.toPolygon()), Qt::IntersectClip);
    painter.setWorldTransform(QTransform(alongRow.x(), alongRow.y(), downCell.x(), downCell.y(), tl.x(), tl.y()), true);
    const auto plain = MtextRichFlattenToPlain(table.cells[ci]);
    const QFontMetricsF metrics(font);
    QString drawn = QString::fromUtf8(plain.c_str());
    auto* shx = cadfont::PreferShxStrokes(family, plain) ? Shx::Resolve(family) : nullptr;
    const double availableWidth = std::max(boxWidth - 2.f * pad, 1.f);
    if (table.nativeDwgTable && !table.surveyPointDataRows &&
        (plain.find('\n') != std::string::npos ||
         (shx && shx->valid() ? Shx::MeasureWidthPx(*shx, plain, fontPx)
                              : metrics.horizontalAdvance(drawn)) > availableWidth)) {
      CadAnnotation label;
      label.kind = CadAnnotation::Kind::Mtext;
      label.fontFamily = family;
      label.text = table.cells[ci];
      label.plottedHeightInches = fontPx;
      label.mtextBaselineSpacing = 5.0 / 3.0;
      const int column = centerInCell ? 1 : alignment.find("Right") != std::string::npos ? 2 : 0;
      const int band = alignment.find("Middle") != std::string::npos ? 1 :
                       alignment.find("Bottom") != std::string::npos ? 2 : 0;
      label.mtextAttach = 1 + band * 3 + column;
      CadMtextPlaceFrame(label, static_cast<float>(availableWidth), std::max(boxHeight - 2.f * verticalPad, 1.f));
      painter.translate(pad, verticalPad);
      painter.rotate(-StyleNumber(properties, kind + ".textAngle", 0));
      DrawQtPaperAnnotationText(painter, label, 1.0);
      painter.restore();
      continue;
    }
    float textWidth = 0.f;
    if (shx && shx->valid()) {
      textWidth = Shx::MeasureWidthPx(*shx, plain, fontPx);
    } else {
      drawn = metrics.elidedText(drawn, Qt::ElideRight, std::max(boxWidth - pad * 2.f, 1.f));
      textWidth = static_cast<float>(metrics.horizontalAdvance(drawn));
    }
    const float left = centerInCell ? (boxWidth - textWidth) * .5f : alignment.find("Right") != std::string::npos ? boxWidth - pad - textWidth : pad;
    const float baseline = alignment.find("Middle") != std::string::npos ? (boxHeight + fontPx) * .5f :
        alignment.find("Bottom") != std::string::npos ? boxHeight - verticalPad : verticalPad + fontPx;
    painter.translate(left, baseline);
    painter.rotate(-StyleNumber(properties, kind + ".textAngle", 0));
    CadAnnotation annotation;
    annotation.fontFamily = family;
    if (!DrawStrokeText(painter, annotation, fontPx, drawn.toUtf8().constData(), true))
      painter.drawText(QPointF(0, 0), drawn);
    painter.restore();
  }
  if (!selected && tableStyle != nullptr && !tableStyle->borderColor.empty()) {
    QPen outlinePen(borderColor, 1.8);
    outlinePen.setCosmetic(true);
    painter.setPen(outlinePen);
    painter.setBrush(Qt::NoBrush);
    const auto corner = [&](double lx, double ly) { return cellProject(lx, ly); };
    const auto topLeft = corner(0.f, 0.f);
    const auto topRight = corner(table.width, 0.f);
    const auto bottomRight = corner(table.width, table.height);
    const auto bottomLeft = corner(0.f, table.height);
    painter.drawPolygon(QPolygonF{topLeft, topRight, bottomRight, bottomLeft});
  }
}

void DrawQtPaperTable(QPainter& painter, const AppCommandState& state, const CadTable& table,
                      const EntityAttributes* attrs, const QPointF& paperOrigin, double pixelsPerInch, bool selected) {
  const auto* layer = attrs ? FindDrawingLayerRowCi(state, attrs->layer) : nullptr;
  if (layer && (!layer->on || layer->frozen)) return;
  const auto project = [&](double x, double y, double) {
    return paperOrigin + QPointF(x * pixelsPerInch, -y * pixelsPerInch);
  };
  const auto ink = [](QColor color) {
    return color.red() > 220 && color.green() > 220 && color.blue() > 220 ? QColor("#20252a") : color;
  };
  const auto storedColor = [](const std::string& own, const CadLayerRow* row) {
    return CadColorEffectiveStorage(own, row ? row->color : "White");
  };
  painter.save();
  DrawTable(painter, state, table, attrs, layer, selected, false, 1.f, project, ink, storedColor);
  painter.restore();
}

namespace {
constexpr float kNoLayerGray = 217.f / 255.f;

QColor SheetHatchColor(const AppCommandState& state, const EntityAttributes* attrs) {
  float rgba[4] = {kNoLayerGray, kNoLayerGray, kNoLayerGray, 1.f};
  if (attrs != nullptr) {
    const CadLayerRow* layer = FindDrawingLayerRowCi(state, attrs->layer.empty() ? "0" : attrs->layer);
    ResolveEntityRgbaForViewport(*attrs, layer, kNoLayerGray, kNoLayerGray, kNoLayerGray, rgba);
    if (CadColorIsPaperBlack(CadColorEffectiveStorage(attrs->color, layer ? layer->color : "White")))
      rgba[0] = rgba[1] = rgba[2] = 0.f;
  }
  return QColor::fromRgbF(rgba[0], rgba[1], rgba[2], rgba[3]);
}

void DrawSheetHatch(QPainter& painter, AppCommandState& state, const CadFilledRegion& fill, const EntityAttributes* attrs,
               const std::function<QPointF(double, double)>& project) {
  if (attrs != nullptr && !SheetLayerShown(state, attrs->layer)) return;
  const QColor color = SheetHatchColor(state, attrs);
  if (!fill.isSolid()) {
    const std::vector<double>& lines = CachedHatchPatternLines(state, fill);
    QVector<QLineF> drawn;
    drawn.reserve(static_cast<qsizetype>(lines.size() / 6));
    for (std::size_t k = 0; k + 5 < lines.size(); k += 6)
      drawn.append(QLineF(project(lines[k], lines[k + 1]), project(lines[k + 3], lines[k + 4])));
    painter.setPen(QPen(color, 0));
    painter.drawLines(drawn);
    return;
  }
  QPainterPath path;  // one even-odd path, so holes stay open
  path.setFillRule(Qt::OddEvenFill);
  for (std::size_t lp = 0; lp < fill.loopStart.size(); ++lp) {
    const int begin = fill.loopStart[lp], count = fill.loopCount(lp);
    if (count < 3) continue;
    QPolygonF loop;
    for (int k = 0; k < count; ++k) {
      const std::size_t vi = static_cast<std::size_t>(begin + k) * 3;
      if (vi + 1 < fill.vertsXyz.size()) loop << project(fill.vertsXyz[vi], fill.vertsXyz[vi + 1]);
    }
    path.addPolygon(loop);
    path.closeSubpath();
  }
  painter.setPen(Qt::NoPen);
  painter.setBrush(color);
  painter.drawPath(path);
}
}  // namespace

void DrawQtSheetHatches(QPainter& painter, AppCommandState& state, const PaperLayout& layout,
                        const std::function<QPointF(double, double)>& project) {
  for (std::size_t i = 0; i < layout.paperFilledRegions.size(); ++i)
    DrawSheetHatch(painter, state, layout.paperFilledRegions[i],
              i < layout.paperFilledRegionAttrs.size() ? &layout.paperFilledRegionAttrs[i] : nullptr, project);
  if (std::none_of(state.drawing.blockDefs.begin(), state.drawing.blockDefs.end(),
                   [](const CadBlockDefinition& def) { return !def.content.cadFilledRegions.empty(); }))
    return;
  for (std::size_t i = 0; i < layout.paperBlockRefs.size(); ++i) {
    const EntityAttributes insert = i < layout.paperBlockRefAttrs.size() ? layout.paperBlockRefAttrs[i] : EntityAttributes{};
    const CadLayerRow* layer = FindDrawingLayerRowCi(state, insert.layer.empty() ? "0" : insert.layer);
    if (layer != nullptr && layer->frozen) continue;  // a frozen insert hides its whole block
    std::vector<CadFilledRegion> fills;
    std::vector<EntityAttributes> attrs;
    CadBlockCollectWorldFills(state.drawing.blockDefs, layout.paperBlockRefs[i], insert, &fills, &attrs);
    for (std::size_t k = 0; k < fills.size(); ++k) DrawSheetHatch(painter, state, fills[k], &attrs[k], project);
  }
}

bool DrawQtPaperDimension(QPainter& painter, const AppCommandState& state, const CadAnnotation& annotation,
                          const EntityAttributes* attrs, const QColor& ink, const QPointF& paperOrigin, double pixelsPerInch) {
  if (!CadAnnotationIsDimension(annotation)) return false;
  const DimensionStyle& style = CadDimensionStyleForAnnotation(state, annotation);
  const auto colors = DimensionStyles::ColorsOf(annotation, style);
  const CadDimStrokeParams parameters =  // a sheet is in plotted inches
      CadDimStrokeParamsFor(annotation, style, 1.0, nullptr, -1, nullptr, false, state.viewportDimArrowScale);
  CadDimWorldStrokes strokes;
  if (!CadDimBuildWorldStrokes(annotation, parameters, &strokes)) return true;
  const auto at = [&](double x, double y) { return paperOrigin + QPointF(x * pixelsPerInch, -y * pixelsPerInch); };
  // A style's ByLayer keeps the dimension's ink; the dimension's own takes its layer's color whatever that ink is.
  const CadLayerRow* layer = FindDrawingLayerRowCi(state, attrs == nullptr || attrs->layer.empty() ? "0" : attrs->layer);
  const CadDimOverrides& set = annotation.dimOverrides;
  const auto pen = [&](const std::string& color, const std::string& itsOwn, const char* weight) {
    const bool ownLayer = itsOwn == "ByLayer" && layer != nullptr;
    QPen own = AnnotationStylePen(ownLayer ? CadColorEffectiveStorage("ByLayer", layer->color) : color == "ByLayer" ? "" : color,
                                  StyleProperty(style.props, weight), nullptr, ink, false);
    if (own.color().red() > 220 && own.color().green() > 220 && own.color().blue() > 220) own.setColor(QColor("#20252a"));
    return own;
  };
  painter.save();
  painter.setBrush(Qt::NoBrush);
  for (const CadDimWorldSeg& segment : strokes.segs) {
    painter.setPen(segment.kind == CadDimWorldSeg::Kind::Extension ? pen(colors.extLine, set.extLineColor, "extLineWeight")
                   : segment.kind == CadDimWorldSeg::Kind::Arrow   ? pen(colors.arrow, set.dimLineColor, "dimLineWeight")
                                                                   : pen(colors.dimLine, set.dimLineColor, "dimLineWeight"));
    painter.drawLine(at(segment.x0, segment.y0), at(segment.x1, segment.y1));
  }
  const QPen arrowPen = pen(colors.arrow, set.dimLineColor, "");
  painter.setPen(arrowPen);
  painter.setBrush(arrowPen.color());
  for (const auto& arrow : strokes.arrows)
    painter.drawPolygon(QPolygonF{at(arrow.x0, arrow.y0), at(arrow.x1, arrow.y1), at(arrow.x2, arrow.y2)});
  // The label, laid out as one MTEXT line centred on its point.
  CadAnnotation label = annotation;
  label.kind = CadAnnotation::Kind::Mtext;
  label.text = CadAnnotationResolvedText(state, annotation);
  label.plottedHeightInches = CadDimTextHeightWorld(annotation, &style, parameters.modelUnitsPerPlottedInch);
  label.mtextAttach = 5;  // middle center
  const double frame = 100.0 * label.plottedHeightInches;  // wide enough that no label wraps
  label.boxMinX = -0.5 * frame;
  label.boxMaxX = 0.5 * frame;
  label.boxMinY = label.boxMaxY = 0.0;
  if (!annotation.ovFont && !style.textFont.empty()) {
    const TextStyle* textStyle = TextStyles::Find(state.drawing.textStyles, style.textFont);
    label.fontFamily = textStyle ? textStyle->fontFamily : style.textFont;
  }
  painter.setPen(pen(colors.text, set.textColor, ""));
  painter.setBrush(Qt::NoBrush);
  painter.translate(at(strokes.labelX, strokes.labelY));
  painter.rotate(-strokes.labelRotRad * 180.0 / 3.14159265358979323846);
  painter.translate(label.boxMinX * pixelsPerInch, 0.0);
  DrawQtPaperAnnotationText(painter, label, pixelsPerInch);
  painter.restore();
  return true;
}

static void DrawAnnotations(QPainter& painter, const AppCommandState& state, double width, double height,
                            const Camera& camera, const Viewport* vp, QtAnnotationTextCache* surveyLabels,
                            const SurveyPointMovePreview* preview) {
  const bool modelSpace = vp == nullptr && state.activeSpaceIndex == kModelSpaceIndex;
  const auto shown = [&](const CadLayerRow* layer) {
    return layer == nullptr || (layer->on && !layer->frozen && (vp == nullptr || !IsLayerFrozenInViewport(*vp, layer->name)));
  };
  const auto activeScaleName = CadActiveAnnotationScaleName(&state.drawing.annotationScales,
      state.currentAnnotationScaleIndex, vp, state.drawing.modelUnitsPerPlottedInch);
  auto project = [&](double x, double y, double z) {
    float sx = 0, sy = 0;
    camera.WorldToScreen(x, y, z, width, height, &sx, &sy);
    return QPointF(sx, sy);
  };
  // A sheet viewport's VP Color override beats the object's own colour, as it does in a plot; near-white
  // ink shows dark on the sheet (REQ-048). Fills keep their colour.
  const auto vpColor = [&](const CadLayerRow* layer) -> const std::string* {
    return vp != nullptr && layer != nullptr ? ViewportLayerColorOverride(*vp, layer->name) : nullptr;
  };
  CadLayerRow vpLayer;
  const auto inViewport = [&](const CadLayerRow* layer) -> const CadLayerRow* {
    const std::string* over = vpColor(layer);
    if (!over) return layer;
    vpLayer = *layer;
    vpLayer.color = *over;
    return &vpLayer;
  };
  const auto storedColor = [&](const std::string& own, const CadLayerRow* layer) {
    const std::string* over = vpColor(layer);
    return over ? *over : CadColorEffectiveStorage(own, layer ? layer->color : "White");
  };
  const auto ink = [&](QColor color) {
    if (vp == nullptr) return color;
    const bool nearWhite = 0.299f * color.redF() + 0.587f * color.greenF() + 0.114f * color.blueF() >= 0.92f;
    return nearWhite ? QColor(Qt::black) : color;  // the plot's threshold (AdaptWhiteBlackToBackground)
  };
  const auto inkPen = [&](QPen pen) {
    pen.setColor(ink(pen.color()));
    return pen;
  };
  painter.save();
  painter.setRenderHint(QPainter::Antialiasing);
  // The drawing's annotations, then the texts its block inserts show (issue #1732).
  const std::vector<CadBlockShownText> blockTexts =
      CadBlockShownTexts(state.drawing.blockDefs, state.drawing.cadBlockRefs, state.drawing.cadBlockRefAttrs, vp,
                         state.drawing.modelUnitsPerPlottedInch, &state.drawing.annotationScales, state.currentAnnotationScaleIndex);
  const std::size_t ownCount = state.drawing.cadAnnotations.size();
  std::unordered_map<int, int> surveyPointIndices;
  const auto surveyPointIndex = [&](int id) {
    if (surveyPointIndices.empty()) {
      surveyPointIndices.reserve(state.drawing.surveyPoints.size());
      for (std::size_t i = 0; i < state.drawing.surveyPoints.size(); ++i)
        surveyPointIndices.try_emplace(state.drawing.surveyPoints[i].id, static_cast<int>(i));
    }
    const auto it = surveyPointIndices.find(id);
    return it == surveyPointIndices.end() ? -1 : it->second;
  };
  for (std::size_t i = 0; i < ownCount + blockTexts.size(); ++i) {
    const CadBlockShownText* blockText = i >= ownCount ? &blockTexts[i - ownCount] : nullptr;
    CadAnnotation annotation = blockText ? blockText->text : state.drawing.cadAnnotations[i];
    if (preview && !blockText && annotation.surveyPointLabelForId == preview->pointId) {
      annotation.insX += preview->dx;
      annotation.insY += preview->dy;
      annotation.boxMinX += preview->dx;
      annotation.boxMaxX += preview->dx;
      annotation.boxMinY += preview->dy;
      annotation.boxMaxY += preview->dy;
      annotation.surveyLabelHasUserOffset |= preview->labelOnly;
    }
    if (CadAnnotationIsDimension(annotation)) {
      const auto& style = CadDimensionStyleForAnnotation(state, annotation);
      // Size (style height, Overall scale, annotation scale, overrides) is resolved below by
      // CadDimTextHeightWorld, the same rule the arrows use (issue #1676) — not baked in here.
      if (!annotation.ovHeight) annotation.plottedHeightInches = style.textSizeInches;
      if (!annotation.ovFont) {
        const auto* textStyle = TextStyles::Find(state.drawing.textStyles, style.textFont);
        annotation.fontFamily = textStyle ? textStyle->fontFamily : style.textFont;
      }
    } else if (const auto* style = TextStyles::Find(state.drawing.textStyles, annotation.styleName)) {
      // Native zero-height styles leave each entity's chosen height intact.
      const double height = annotation.plottedHeightInches;
      TextStyles::RebakeAnnotation(annotation, *style);
      // A block's text keeps the height its insert's scale gives it.
      if (style->heightInches == 0 || blockText) annotation.plottedHeightInches = height;
    }
    // The text being edited in place is shown by its editor (issue #1624).
    if (!blockText && state.mtextRichEditorOpen && !state.mtextRichEditorPaper && !state.mtextRichEditorPlacement &&
        state.mtextRichEditorMarkerIndex < 0 && state.mtextRichEditorMultileaderIndex < 0 &&
        state.mtextRichEditorAnnIndex == static_cast<int>(i))
      continue;
    const auto* attrs = blockText ? &blockText->attr
        : i < state.drawing.cadAnnotationAttrs.size() ? &state.drawing.cadAnnotationAttrs[i] : nullptr;
    if (attrs && CadEntityIdHidden(&state.hiddenEntityIds, attrs->id)) continue;
    if (blockText) {  // an insert on a frozen layer hides its whole block
      const std::string insertLayer = blockText->insertLayer.empty() ? "0" : blockText->insertLayer;
      const CadLayerRow* row = FindDrawingLayerRowCi(state, insertLayer);
      if ((row && row->frozen) || (vp != nullptr && IsLayerFrozenInViewport(*vp, insertLayer))) continue;
    }
    if (annotation.annotative && !annotation.annotativeVisibleScaleNames.empty() && !activeScaleName.empty() &&
        std::find(annotation.annotativeVisibleScaleNames.begin(), annotation.annotativeVisibleScaleNames.end(), activeScaleName) ==
            annotation.annotativeVisibleScaleNames.end()) continue;
    // Issue #1667: an annotative MTEXT's frame (wrap width, box) follows the annotation scale with its text.
    annotation = CadAnnotationAsDrawn(annotation, vp, state.drawing.modelUnitsPerPlottedInch,
                                      &state.drawing.annotationScales, state.currentAnnotationScaleIndex);
    const CadLayerRow* layer = nullptr;
    const int ownerIndex = annotation.surveyPointLabelForId < 0 ? -1 : surveyPointIndex(annotation.surveyPointLabelForId);
    const SurveyPoint* owner = ownerIndex < 0 ? nullptr : &state.drawing.surveyPoints[static_cast<size_t>(ownerIndex)];
    const SurveyPointLabelStyleDefinition* civilLabel = nullptr;
    const SurveyPointStyleDefinition* pointMarker = nullptr;
    if (owner) {
      if (state.fieldReplay.active &&
          state.fieldReplay.visiblePointIds.find(owner->id) == state.fieldReplay.visiblePointIds.end()) {
        continue;
      }
      if (!shown(FindDrawingLayerRowCi(state, owner->layer))) continue;
      for (const auto& style : state.drawing.surveyPointLabelStyles) {
        if (style.name == owner->labelStyleName && !style.civilTextContents.empty()) {
          civilLabel = &style;
          break;
        }
      }
      pointMarker = FindSurveyPointStyle(state.drawing.surveyPointStyles, owner->styleName);
    }
    const size_t labelComponent = std::fabs(camera.ForwardWorld().z) > .999 ? 1 : 3;
    if (civilLabel) {
      layer = FindDrawingLayerRowCi(state, CivilSurveyLabelLayer(*owner, *civilLabel, pointMarker, labelComponent));
      if (!shown(layer) || (pointMarker && pointMarker->hasExplicitMarkerGeometry &&
                           !pointMarker->displayComponents[labelComponent].visible)) continue;
      layer = inViewport(layer);
    } else if (attrs) {
      for (const auto& row : state.drawing.drawingLayerTable) if (row.name == attrs->layer) { layer = &row; break; }
      if (!shown(layer)) continue;
      layer = inViewport(layer);
    }
    float rgb[3]{1, 1, 1};
    if (civilLabel) {
      const auto setting = CivilSurveyLabelColor(*civilLabel, pointMarker, labelComponent);
      CadColorResolveRgb(setting == "ByBlock" ? SurveyPointDisplayColor(state, *owner, setting, layer)
                                             : storedColor(setting, layer), 1, 1, 1, rgb);
    } else if (attrs) {
      CadColorResolveRgb(storedColor(attrs->color, layer), 1, 1, 1, rgb);
    }
    QColor color = ink(QColor::fromRgbF(rgb[0], rgb[1], rgb[2]));
    QColor textColor = color;
    if (CadAnnotationIsDimension(annotation)) {
      const std::string& own = DimensionStyles::ColorsOf(annotation, CadDimensionStyleForAnnotation(state, annotation)).text;
      if (!own.empty() && own != "ByLayer" && own != "ByBlock") {
        float trgb[3]{1, 1, 1};
        CadColorResolveRgb(own, 1, 1, 1, trgb);
        textColor = ink(QColor::fromRgbF(trgb[0], trgb[1], trgb[2]));
      } else if (annotation.dimOverrides.textColor == "ByLayer" && attrs) {
        float trgb[3]{1, 1, 1};
        CadColorResolveRgb(storedColor("ByLayer", layer), 1, 1, 1, trgb);
        textColor = ink(QColor::fromRgbF(trgb[0], trgb[1], trgb[2]));
      }
    }
    const bool selected = AnyLit(state, vp, [&](const SelectedEntity& value) {
      return blockText ? value.type == SelectedEntity::Type::BlockRef && value.index == blockText->ref
                       : value.type == SelectedEntity::Type::Annotation && value.index == static_cast<int>(i);
    });
    if (selected) color = textColor = QColor("#62aaff");
    QPen pen(color, 1.2); pen.setCosmetic(true);
    painter.setPen(pen); painter.setBrush(Qt::NoBrush);
    double x = annotation.insX, y = annotation.insY, rotation = annotation.rotationRad;
    const bool dimension = CadAnnotationIsDimension(annotation);
    double dimensionTextWorld = 0.0;
    if (dimension) {
      const DimensionStyle& dimStyle = CadDimensionStyleForAnnotation(state, annotation);
      CadDimStrokeParams parameters;
      parameters.modelUnitsPerPlottedInch = CadDimModelUnitsPerPlottedInch(  // issue #1676
          annotation, &dimStyle, state.drawing.modelUnitsPerPlottedInch, &state.drawing.annotationScales,
          state.currentAnnotationScaleIndex, vp, modelSpace);
      dimensionTextWorld = CadDimTextHeightWorld(annotation, &dimStyle, parameters.modelUnitsPerPlottedInch);
      parameters.arrowSizeInches = dimStyle.arrowSizeInches;
      parameters.arrowScale = state.viewportDimArrowScale;
      parameters.arrowType = dimStyle.arrowType;
      parameters.style = &dimStyle;
      CadDimWorldStrokes strokes;
      if (!CadDimBuildWorldStrokes(annotation, parameters, &strokes)) continue;
      // Stroke points are in the dimension's plane: at insZ in plan, in its own plane when tilted.
      const auto dimProject = [&](double px, double py) {
        const ray3d::Vec3 q = CadAnnotationPlaneToLocal(annotation, px, py);
        return project(q.x, q.y, q.z);
      };
      const auto colors = DimensionStyles::ColorsOf(annotation, dimStyle);
      const QPen dimensionPen = inkPen(AnnotationStylePen(colors.dimLine,
          StyleProperty(dimStyle.props, "dimLineWeight"), layer, color, selected));
      const QPen extensionPen = inkPen(AnnotationStylePen(colors.extLine,
          StyleProperty(dimStyle.props, "extLineWeight"), layer, color, selected));
      const QPen arrowLinePen = inkPen(AnnotationStylePen(colors.arrow,
          StyleProperty(dimStyle.props, "dimLineWeight"), layer, color, selected));
      const QPen arrowFillPen = inkPen(AnnotationStylePen(colors.arrow, "", layer, color, selected));
      for (const auto& segment : strokes.segs) {
        const bool extension = segment.kind == CadDimWorldSeg::Kind::Extension;
        const QPen& strokePen = extension ? extensionPen :
            segment.kind == CadDimWorldSeg::Kind::Arrow ? arrowLinePen : dimensionPen;
        const QPointF a = dimProject(segment.x0, segment.y0), b = dimProject(segment.x1, segment.y1);
        if (Unseen(painter, QRectF(a, b).normalized(), StrokeMargin(painter, strokePen))) continue;
        painter.setPen(strokePen);
        DrawLinetypeLine(painter, a, b, extension ? dimStyle.extLineType : dimStyle.dimLineType, layer, width, height);
      }
      painter.setPen(arrowFillPen);
      painter.setBrush(arrowFillPen.color());
      for (const auto& arrow : strokes.arrows) {
        const QPolygonF polygon{dimProject(arrow.x0, arrow.y0), dimProject(arrow.x1, arrow.y1),
                                dimProject(arrow.x2, arrow.y2)};
        if (!Unseen(painter, polygon.boundingRect(), StrokeMargin(painter, arrowFillPen))) painter.drawPolygon(polygon);
      }
      painter.setBrush(Qt::NoBrush);
      // Cosmetic like every other text pen: the label is drawn in a 100-units-per-text-height space, where a
      // 1-unit pen is a sub-pixel hairline and SHX strokes break up into dots.
      QPen textPen(textColor, 1.2);
      textPen.setCosmetic(true);
      painter.setPen(textPen);
      x = strokes.labelX; y = strokes.labelY; rotation = strokes.labelRotRad;
    } else if (annotation.kind != CadAnnotation::Kind::Text && annotation.kind != CadAnnotation::Kind::Mtext) continue;
    const double annotationMup = AnnotativeModelUnitsPerPlottedInch(annotation, vp,
        state.drawing.modelUnitsPerPlottedInch, &state.drawing.annotationScales, state.currentAnnotationScaleIndex);
    const double textWorld = dimension ? dimensionTextWorld : CadAnnotationHeightWorld(annotation, annotationMup);
    if (!(textWorld > 0) || !std::isfinite(textWorld)) continue;
    std::string text = CadAnnotationResolvedText(state, annotation);
    if (annotation.bold) { text.insert(0, "[[b]]"); text.append("[[/b]]"); }
    if (annotation.italic) { text.insert(0, "[[i]]"); text.append("[[/i]]"); }
    if (annotation.underline) { text.insert(0, "[[u]]"); text.append("[[/u]]"); }
    constexpr float fontPixels = 100;
    const double worldPerPixel = textWorld / fontPixels;
    if (annotation.kind == CadAnnotation::Kind::Mtext) { x = annotation.boxMinX; y = annotation.boxMaxY; }
    if (annotation.surveyLabelHasUserOffset) {  // a model view aid, in screen pixels
      const int pointIndex = surveyPointIndex(annotation.surveyPointLabelForId);
      if (pointIndex >= 0) {
        SurveyPoint moved;
        const auto& point = PreviewSurveyPoint(state.drawing.surveyPoints[static_cast<std::size_t>(pointIndex)], preview, moved);
        const SurveyPointLabelStyleDefinition* leaderStyle = nullptr;
        for (const auto& candidate : state.drawing.surveyPointLabelStyles) {
          if (candidate.name == point.labelStyleName) {
            leaderStyle = &candidate;
            break;
          }
        }
        if (const auto leader = BuildSurveyLabelLeader(state, point, annotation, annotationMup,
                                                        &camera, width, height)) {
          const auto screen = [](const auto& v) { return QPointF(v.x, v.y); };
          QColor leaderQColor = color;
          if (leaderStyle != nullptr) {
            const auto& leaderColor = leaderStyle->leaderColor;
            const auto inherited = storedColor(attrs ? attrs->color : "ByLayer", layer);
            const auto effective = leaderColor.empty() || leaderColor == "ByBlock" ? inherited
                : storedColor(leaderColor, layer);
            float lrgb[3]{1, 1, 1};
            CadColorResolveRgb(effective, rgb[0], rgb[1], rgb[2], lrgb);
            leaderQColor = ink(QColor::fromRgbF(lrgb[0], lrgb[1], lrgb[2]));
          }
          const bool hovered = vp == nullptr && state.viewportHoverSurveyPointIndex == pointIndex;
          if (hovered) leaderQColor = QColor("#62aaff");
          painter.save();
          painter.setPen(QPen(leaderQColor, 1.5));
          painter.drawPolyline(QPolygonF{screen(leader->label), screen(leader->elbow), screen(leader->tip)});
          painter.setBrush(leaderQColor);
          painter.drawPolygon(QPolygonF{screen(leader->tip), screen(leader->arrowLeft), screen(leader->arrowRight)});
          painter.restore();
        }
      }
    }
    if (surveyLabels != nullptr && annotation.surveyPointLabelForId >= 0) {
      // Survey labels face the screen.
      const auto right = camera.RightWorld();
      const int pointIndex = surveyPointIndex(annotation.surveyPointLabelForId);
      const SurveyPointLabelStyleDefinition* namedStyle = nullptr;
      if (pointIndex >= 0) {
        const auto& pt = state.drawing.surveyPoints[static_cast<std::size_t>(pointIndex)];
        for (const auto& candidate : state.drawing.surveyPointLabelStyles) {
          if (candidate.name == pt.labelStyleName) {
            namedStyle = &candidate;
            break;
          }
        }
      }
      if (pointIndex >= 0 && namedStyle != nullptr &&
          (!namedStyle->components.empty() || !namedStyle->civilTextContents.empty())) {
        SurveyPoint moved;
        const auto& pt = PreviewSurveyPoint(state.drawing.surveyPoints[static_cast<std::size_t>(pointIndex)], preview, moved);
        const double mup = std::max(static_cast<double>(annotationMup), 1.e-6);
        const QPointF ptScreen = project(pt.easting, pt.northing, pt.elevation);
        const QPointF ptRight = project(pt.easting + right.x * mup, pt.northing + right.y * mup,
                                        pt.elevation + right.z * mup);
        const double rawPxPerIn = std::hypot(ptRight.x() - ptScreen.x(), ptRight.y() - ptScreen.y());
        if (std::isfinite(rawPxPerIn) && rawPxPerIn > 1.e-6) {
          const double pxPerIn = rawPxPerIn;
          double tallestIn = std::max(0.10, static_cast<double>(namedStyle->textHeightPlottedInches));
          bool hasRichText = text.find("[[") != std::string::npos;
          for (const auto& component : namedStyle->components) {
            if (!component.visible) continue;
            tallestIn = std::max(tallestIn, static_cast<double>(component.textHeightPlottedInches));
            hasRichText |= component.contents.find("[[") != std::string::npos;
          }
          for (const auto& contents : namedStyle->civilTextContents)
            hasRichText |= contents.find("[[") != std::string::npos;
          if (annotation.surveyLabelHasUserOffset)
            tallestIn = std::max(tallestIn, static_cast<double>(namedStyle->draggedTextHeightInches));
          if (!hasRichText && tallestIn * pxPerIn < 1.0) continue;
          // Skip the layout of a label that cannot show. Its stored box (kept by the survey label regen) lies
          // within the box's farthest corner of the point, at any heading; a point being dragged carries the
          // label with it, so the reach is measured from where the point is drawn.
          double reach = 0.0;
          for (const auto& corner : {project(annotation.boxMinX, annotation.boxMinY, annotation.insZ),
                                     project(annotation.boxMaxX, annotation.boxMinY, annotation.insZ),
                                     project(annotation.boxMinX, annotation.boxMaxY, annotation.insZ),
                                     project(annotation.boxMaxX, annotation.boxMaxY, annotation.insZ)})
            reach = std::max(reach, std::hypot(corner.x() - ptScreen.x(), corner.y() - ptScreen.y()));
          if (std::isfinite(reach) &&
              Unseen(painter, QRectF(ptScreen.x() - reach, ptScreen.y() - reach, 2 * reach, 2 * reach))) continue;
          const SurveyPointStyleDefinition* markerStyle =
              FindSurveyPointStyle(state.drawing.surveyPointStyles, pt.styleName);
          const double markerHalfIn =
              0.5 * static_cast<double>(markerStyle != nullptr && markerStyle->hasExplicitMarkerGeometry
                                            ? markerStyle->crossSpanPlottedInches
                                            : state.drawing.display.surveyPointCrossSpanPlottedInches);
          const std::string fontFamily = !namedStyle->fontFamily.empty() ? namedStyle->fontFamily : annotation.fontFamily;
          auto measurePart = [&](const std::string& partText, double heightIn, double* outW, double* outH) {
            const QTextDocument& probe =
                surveyLabels->layout(kSurveyLabelLayoutCapPixels, partText, fontFamily, color);
            const double inchesPerLayoutPx = heightIn / kSurveyLabelLayoutCapPixels;
            *outW = probe.idealWidth() * inchesPerLayoutPx;
            *outH = probe.size().height() * inchesPerLayoutPx;
          };
          const QPointF east = project(pt.easting + mup, pt.northing, pt.elevation) - ptScreen;
          const double heading = namedStyle->orientationReference == "View" ? 0.0
              : std::atan2(-east.y(), east.x()) * 180.0 / 3.14159265358979323846;
          QTransform orientation;
          orientation.rotate(-heading);
          SurveyPointLabelFormat format = SurveyPointLabelFormatOf(state.drawing);
          format.orientationDegrees = heading;
          const auto parts = LayoutSurveyPointLabelComponents(
              pt, *namedStyle, markerHalfIn, state.surveyPointDisplayPrecision,
              state.drawing.worldDocumentOriginX, state.drawing.worldDocumentOriginY, measurePart,
              annotation.surveyLabelHasUserOffset, format);
          if (!parts.empty()) {
            QPointF originScreen = ptScreen;
            if (annotation.surveyLabelHasUserOffset) {
              double uMinX = parts[0].minX, uMinY = parts[0].minY;
              double uMaxX = parts[0].maxX, uMaxY = parts[0].maxY;
              for (const auto& part : parts) {
                uMinX = std::min(uMinX, part.minX);
                uMinY = std::min(uMinY, part.minY);
                uMaxX = std::max(uMaxX, part.maxX);
                uMaxY = std::max(uMaxY, part.maxY);
              }
              const QPointF boxCenter = project(.5 * (annotation.boxMinX + annotation.boxMaxX),
                                                .5 * (annotation.boxMinY + annotation.boxMaxY), annotation.insZ);
              originScreen = boxCenter - orientation.map(QPointF(.5 * (uMinX + uMaxX) * pxPerIn,
                                                               -.5 * (uMinY + uMaxY) * pxPerIn));
            }
            for (const auto& part : parts) {
              QColor partColor = color;
              if (!selected && !part.color.empty() && (!civilLabel || part.color != "ByLayer")) {
                float prgb[3]{1, 1, 1};
                const auto effective = part.color == "ByBlock"
                    ? SurveyPointDisplayColor(state, pt, part.color, layer) : storedColor(part.color, layer);
                CadColorResolveRgb(effective, 1, 1, 1, prgb);
                partColor = ink(QColor::fromRgbF(prgb[0], prgb[1], prgb[2]));
              }
              const double displayScale = part.textHeightIn * pxPerIn / kSurveyLabelLayoutCapPixels;
              QTextDocument& doc = surveyLabels->layout(kSurveyLabelLayoutCapPixels, part.text, fontFamily, partColor);
              const QPointF attachScreen =
                  originScreen + orientation.map(QPointF(part.attachX * pxPerIn, -part.attachY * pxPerIn));
              const QPointF topLeftLocal((part.left - part.attachX) * pxPerIn,
                                         -(part.top - part.attachY) * pxPerIn);
              painter.save();
              painter.translate(attachScreen);
              painter.rotate(-heading - static_cast<double>(part.rotationDeg));
              painter.translate(topLeftLocal);
              const double pad = static_cast<double>(part.borderGapIn) * pxPerIn;
              const QRectF box(-pad, -pad * 0.4, doc.idealWidth() * displayScale + pad * 2.0,
                               doc.size().height() * displayScale + pad * 0.8);
              if (Unseen(painter, box)) {
                painter.restore();
                continue;
              }
              if (part.backgroundMask) painter.fillRect(box, QColor(22, 26, 31, 235));
              if (part.borderVisible) {
                painter.setPen(QPen(partColor, 1.0));
                painter.setBrush(Qt::NoBrush);
                painter.drawRect(box);
              }
              painter.scale(displayScale, displayScale);
              doc.drawContents(&painter);
              painter.restore();
            }
            continue;
          }
        }
      }
      if (vp == nullptr) {
        const QPointF anchor = project(x, y, annotation.insZ);
        const QPointF edge = project(x + right.x * textWorld, y + right.y * textWorld,
                                     annotation.insZ + right.z * textWorld);
        const double pixels = std::hypot(edge.x() - anchor.x(), edge.y() - anchor.y());
        if (!std::isfinite(pixels) || pixels <= 0.0) continue;
        const double displayScale = pixels / kSurveyLabelLayoutCapPixels;
        const QPointF center = project(.5 * (annotation.boxMinX + annotation.boxMaxX),
                                      .5 * (annotation.boxMinY + annotation.boxMaxY), annotation.insZ);
        painter.save();
        painter.translate(center);
        painter.scale(displayScale, displayScale);
        if (TextUnseen(painter, text, kSurveyLabelLayoutCapPixels, 1.0)) {
          painter.restore();
          continue;
        }
        QTextDocument& document =
            surveyLabels->layout(kSurveyLabelLayoutCapPixels, text, annotation.fontFamily, color);
        painter.translate(-0.5 * document.idealWidth(), -0.5 * document.size().height());
        if (!DrawStrokeText(painter, annotation, kSurveyLabelLayoutCapPixels, text, false))
          document.drawContents(&painter);
        painter.restore();
        continue;
      }
    }
    // A point of the text's own plane, projected: text in plan is at insZ, and tilted TEXT and MTEXT
    // (issue #1700) lie in their plane, so the same affine glyph transform draws both.
    const auto projectInPlane = [&](double px, double py) {
      const ray3d::Vec3 q = CadAnnotationPlaneToLocal(annotation, px, py);
      return project(q.x, q.y, q.z);
    };
    const QPointF origin = projectInPlane(x, y);
    const double c = std::cos(rotation), s = std::sin(rotation);
    const QPointF right = projectInPlane(x + c * worldPerPixel, y + s * worldPerPixel) - origin;
    const QPointF down = projectInPlane(x + s * worldPerPixel, y - c * worldPerPixel) - origin;
    if (!std::isfinite(origin.x()) || !std::isfinite(origin.y()) || !std::isfinite(right.x()) ||
        !std::isfinite(right.y()) || !std::isfinite(down.x()) || !std::isfinite(down.y())) continue;
    painter.save();
    painter.setWorldTransform(QTransform(right.x(), right.y(), down.x(), down.y(), origin.x(), origin.y()));
    if (const auto* style = TextStyles::Find(state.drawing.textStyles, annotation.styleName))
      painter.scale(style->widthFactor * (StyleFlag(style->props, "backwards") ? -1 : 1),
                    StyleFlag(style->props, "upsideDown") ? -1 : 1);
    const double frameExtent = annotation.kind == CadAnnotation::Kind::Mtext
        ? std::max(CadMtextFrameWidth(annotation), CadMtextFrameHeight(annotation)) / worldPerPixel : 0.0;
    if (TextUnseen(painter, text, fontPixels, 1.0, frameExtent)) {
      painter.restore();
      continue;
    }
    const auto drawDimensionTextBox = [&](const QRectF& rect) {
      if (!dimension) return;
      const auto& style = CadDimensionStyleForAnnotation(state, annotation);
      const QRectF frame = rect.adjusted(-fontPixels * .15, -fontPixels * .1, fontPixels * .15, fontPixels * .1);
      const auto fill = StyleProperty(style.props, "textFill", "None");
      if (fill != "None") painter.fillRect(frame, AnnotationStylePen(fill, "", layer, color, false).color());
      if (StyleFlag(style.props, "drawFrame") || StyleProperty(style.props, "tolMethod") == "Basic") painter.drawRect(frame);
    };
    // A symbol the font lacks, such as an angle's degree sign, is laid out from the bundled one.
    if (dimension && cadfont::IsShxFontName(annotation.fontFamily)) {
      if (auto* font = Shx::Resolve(annotation.fontFamily); font && font->valid()) {
        const StrokeLayout layout = LayoutStrokeMtext(*font, fontPixels, text, 0.0, 1, annotation.obliqueDeg, OutlineAdvance);
        std::vector<MtextRichSpan> spans;
        MtextRichBuildSpans(text, &spans);
        double labelWidth = 0.0;
        for (const StrokeDeco& deco : layout.decos) labelWidth = std::max(labelWidth, deco.x1);
        drawDimensionTextBox(QRectF(-labelWidth * .5, -layout.height * .5, labelWidth, layout.height));
        DrawStrokeLayout(painter, *font, layout, spans, fontPixels, -labelWidth * .5, -layout.height * .5);
        painter.restore(); continue;
      }
    }
    if (annotation.kind == CadAnnotation::Kind::Mtext &&
        DrawStrokeMtext(painter, annotation, fontPixels, text, CadMtextFrameWidth(annotation) / worldPerPixel,
                        CadMtextFrameHeight(annotation) / worldPerPixel)) {
      painter.restore(); continue;
    }
    if (DrawStrokeText(painter, annotation, fontPixels, text, annotation.kind == CadAnnotation::Kind::Text)) {
      painter.restore(); continue;
    }
    text = MtextRichUnstack(text);  // an outline font draws its fractions on the line
    if (modelSpace && surveyLabels && annotation.surveyPointLabelForId < 0 &&
        (annotation.kind == CadAnnotation::Kind::Text || annotation.kind == CadAnnotation::Kind::Mtext) &&
        surveyLabels->drawModelText(painter, annotation, text, color, fontPixels, worldPerPixel)) {
      painter.restore(); continue;
    }
    QTextDocument document;
    PopulateQtText(document, fontPixels, text, annotation.fontFamily, dimension ? textColor : color);
    if (annotation.kind == CadAnnotation::Kind::Mtext) {
      const double boxWidth = std::max(1.0, CadMtextFrameWidth(annotation) / worldPerPixel);
      const double boxHeight = std::max(1.0, CadMtextFrameHeight(annotation) / worldPerPixel);
      painter.translate(0, LayoutAnnotationMtext(document, annotation, fontPixels, boxWidth, boxHeight));
    } else {
      document.adjustSize();
      if (dimension) {
        drawDimensionTextBox(QRectF(-document.idealWidth() * .5, -document.size().height() * .5,
                                   document.idealWidth(), document.size().height()));
        painter.translate(-document.idealWidth() * 0.5, -document.size().height() * 0.5);
      }
      else painter.translate(0, -QFontMetricsF(document.defaultFont()).ascent());
    }
    document.drawContents(&painter);
    painter.restore();
  }
  for (std::size_t i = 0; i < state.drawing.cadMultileaders.size(); ++i) {
    CadMultileader ml = state.drawing.cadMultileaders[i];
    const auto* namedStyle = MultileaderStyles::Find(state.drawing.multileaderStyles, ml.styleName);
    const MultileaderStyle& style = namedStyle ? *namedStyle : state.drawing.activeMultileaderStyle;
    // Annotative multileaders take their arrow and text size from the annotation scale (D-2026-11-06-a).
    const double mlMup = vp != nullptr && ml.annotative
        ? ViewportAnnotationScaleModelUnitsPerPaperInch(*vp, &state.drawing.annotationScales)
        : ModelObjectUnitsPerPlottedInch(ml.annotative, modelSpace || vp != nullptr, state.drawing.modelUnitsPerPlottedInch,
                                         state.drawing.annotationScales, state.currentAnnotationScaleIndex);
    const bool mlFollowsAnnotationScale = ml.annotative && (modelSpace || vp != nullptr);
    const double drawingMup = std::max<double>(state.drawing.modelUnitsPerPlottedInch, 1.e-6);
    const double displayFactor = mlFollowsAnnotationScale ? mlMup / drawingMup : 1.0;
    const double leaderArrow = ml.arrowSizeWorld > 0.f ? ml.arrowSizeWorld * displayFactor :
        std::max(style.arrowSizeInches, .001) * std::max(mlMup, 1.e-6);
    if (style.props.count("leaderType")) ml.splinePath = StyleProperty(style.props, "leaderType") == "Spline";
    if (StyleProperty(style.props, "arrowSymbol") == "None") ml.showArrow = false;
    const EntityAttributes* attrs = i < state.drawing.cadMultileaderAttrs.size() ? &state.drawing.cadMultileaderAttrs[i] : nullptr;
    if (attrs && CadEntityIdHidden(&state.hiddenEntityIds, attrs->id)) continue;
    const CadLayerRow* layer = nullptr;
    if (attrs) for (const auto& row : state.drawing.drawingLayerTable) if (row.name == attrs->layer) { layer = &row; break; }
    if (!shown(layer)) continue;
    layer = inViewport(layer);
    float rgb[3]{1.f, 1.f, 1.f};
    if (attrs) CadColorResolveRgb(storedColor(attrs->color, layer), 1, 1, 1, rgb);
    QColor color = ink(QColor::fromRgbF(rgb[0], rgb[1], rgb[2]));
    if (AnyLit(state, vp, [i](const SelectedEntity& e) { return e.type == SelectedEntity::Type::Multileader && e.index == static_cast<int>(i); }))
        color = QColor("#62aaff");
    if (!StyleProperty(style.props, "leaderColor").empty()) {
      float rgbStyle[3] = {color.redF(), color.greenF(), color.blueF()};
      CadColorResolveRgb(CadColorEffectiveStorage(StyleProperty(style.props, "leaderColor"), layer ? layer->color : "White"), rgbStyle[0], rgbStyle[1], rgbStyle[2], rgbStyle);
      color = ink(QColor::fromRgbF(rgbStyle[0], rgbStyle[1], rgbStyle[2]));
    }
    QPen pen(color, 1.2); pen.setCosmetic(true);
    painter.setPen(pen); painter.setBrush(Qt::NoBrush);
    if (StyleProperty(style.props, "leaderType") != "None") DrawQtLeaderPath(painter, ml, ml.pathXyz, camera, width, height, leaderArrow);
    for (const auto& branch : ml.extraLeaderPaths)
      DrawQtLeaderPath(painter, ml, branch, camera, width, height, leaderArrow);
    const bool editingThisLabel = vp == nullptr && state.mtextRichEditorOpen && !state.mtextRichEditorPaper &&
        state.mtextRichEditorMultileaderIndex == static_cast<int>(i);
    if (!editingThisLabel && !ml.label.text.empty() && StyleProperty(style.props, "contentType", "Mtext") == "Mtext") {
      CadAnnotation label = ml.label;
      if (!label.ovHeight && ml.labelHeightWorld <= 0.f) label.plottedHeightInches = style.textSizeInches;
      if (!label.ovFont && (ml.labelHeightWorld <= 0.f || label.fontFamily.empty())) {
        const auto* textStyle = TextStyles::Find(state.drawing.textStyles, style.textFont);
        label.fontFamily = textStyle ? textStyle->fontFamily : style.textFont;
      }
      // Older GS files also store the DWG context's model height, even without override flags.
      const double heightWorld = !label.ovHeight && ml.labelHeightWorld > 0.f
          ? ml.labelHeightWorld * displayFactor : label.plottedHeightInches * mlMup;
      const double textWorld = std::max(heightWorld, 1.e-6);
      // Glyphs are drawn through the projected axes of the label's plane at a nominal font size, as TEXT
      // and MTEXT are, so the label lies in its plane in any view, a twisted viewport's too (issue #1700).
      constexpr float pixels = 64.f;
      const double worldPerPixel = textWorld / pixels;
      const auto projectInPlane = [&](double px, double py) {
        const ray3d::Vec3 q = CadAnnotationPlaneToLocal(label, px, py);
        return project(q.x, q.y, q.z);
      };
      const double x = label.insX, y = label.insY, rc = std::cos(label.rotationRad), rs = std::sin(label.rotationRad);
      const QPointF origin = projectInPlane(x, y);
      const QPointF right = projectInPlane(x + rc * worldPerPixel, y + rs * worldPerPixel) - origin;
      const QPointF down = projectInPlane(x + rs * worldPerPixel, y - rc * worldPerPixel) - origin;
      const double capPixels = std::hypot(down.x(), down.y()) * pixels;
      if (std::isfinite(origin.x()) && std::isfinite(origin.y()) && std::isfinite(right.x()) && std::isfinite(right.y()) &&
          std::isfinite(capPixels)) {
        painter.save();
        painter.setWorldTransform(QTransform(right.x(), right.y(), down.x(), down.y(), origin.x(), origin.y()), true);
        const double frameExtent = std::max(CadMtextFrameWidth(label), CadMtextFrameHeight(label)) / worldPerPixel;
        if (TextUnseen(painter, label.text, pixels, .5, frameExtent)) {
          painter.restore();
          continue;
        }
        if (!StyleProperty(style.props, "textColor").empty()) {
          float rgbText[3]{1, 1, 1};
          CadColorResolveRgb(CadColorEffectiveStorage(StyleProperty(style.props, "textColor"), layer ? layer->color : "White"), 1, 1, 1, rgbText);
          QPen textPen = painter.pen();
          textPen.setColor(ink(QColor::fromRgbF(rgbText[0], rgbText[1], rgbText[2])));
          painter.setPen(textPen);
        }
        // The label is MTEXT: its lines hang about the insertion by the attachment, as a plot and a sheet
        // lay them out (issue #1700). It does not wrap: the file keeps no width of its own for it.
        const QFont font = QtCapHeightFont(label.fontFamily, pixels);
        painter.setFont(font);
        const QStringList lines = QString::fromUtf8(MtextRichFlattenToPlain(label.text).c_str()).split(QLatin1Char('\n'));
        auto* shx = cadfont::PreferShxStrokes(label.fontFamily, label.text) ? Shx::Resolve(label.fontFamily) : nullptr;
        if (shx && !shx->valid()) shx = nullptr;
        const int attach = std::clamp(label.mtextAttach, 1, 9) - 1;
        const double pitch = pixels * 1.4;
        double baseline = pixels - .5 * (attach / 3) * (pixels + pitch * static_cast<double>(lines.size() - 1));
        QRectF bounds;
        for (const QString& line : lines) {
          const std::string utf8 = line.toUtf8().toStdString();
          const double lineWidth = shx ? Shx::MeasureWidthPx(*shx, utf8, pixels) : QFontMetricsF(font).horizontalAdvance(line);
          const double left = -.5 * (attach % 3) * lineWidth;
          bounds |= QRectF(left, baseline - pixels, lineWidth, pixels);
          if (shx) {
            painter.save();
            painter.translate(left, baseline);
            DrawStrokeText(painter, label, pixels, utf8, true);
            painter.restore();
          } else {
            painter.drawText(QPointF(left, baseline), line);
          }
          baseline += pitch;
        }
        if (StyleFlag(style.props, "textFrame")) painter.drawRect(bounds.adjusted(-.25 * pixels, -.25 * pixels, .25 * pixels, .25 * pixels));
        painter.restore();
      }
    }
  }
  const double markerRadius = PositionMarkerRadiusWorld(state);
  for (std::size_t i = 0; vp == nullptr && i < state.drawing.cadPositionMarkers.size(); ++i) {  // they do not plot
    const auto& marker = state.drawing.cadPositionMarkers[i];
    const EntityAttributes* attrs = i < state.drawing.cadPositionMarkerAttrs.size() ? &state.drawing.cadPositionMarkerAttrs[i] : nullptr;
    if (attrs && CadEntityIdHidden(&state.hiddenEntityIds, attrs->id)) continue;
    const CadLayerRow* layer = nullptr;
    if (attrs) for (const auto& row : state.drawing.drawingLayerTable) if (row.name == attrs->layer) { layer = &row; break; }
    if (!shown(layer)) continue;
    float rgb[3]{0.9f, 0.9f, 0.9f};
    if (attrs) CadColorResolveRgb(CadColorEffectiveStorage(attrs->color, layer ? layer->color : "White"),
                                  0.9f, 0.9f, 0.9f, rgb);
    QColor color = QColor::fromRgbF(rgb[0], rgb[1], rgb[2]);
    bool selected = false;
    selected = AnyLit(state, vp, [i](const SelectedEntity& e) { return e.type == SelectedEntity::Type::PositionMarker && e.index == static_cast<int>(i); });
    const QPointF center = project(marker.x, marker.y, marker.z);
    const QPointF edge = project(marker.x + markerRadius, marker.y, marker.z);
    const double radius = std::max(4.0, std::hypot(edge.x() - center.x(), edge.y() - center.y()));
    if (selected) color = QColor("#62aaff");
    QPen markerPen(color, selected ? 2.0 : 1.5); markerPen.setCosmetic(true);
    painter.setPen(markerPen); painter.setBrush(Qt::NoBrush);
    painter.drawEllipse(center, radius, radius);
    painter.drawLine(QPointF(center.x() - radius, center.y()), QPointF(center.x() + radius, center.y()));
    painter.drawLine(QPointF(center.x(), center.y() - radius), QPointF(center.x(), center.y() + radius));
    if (!(state.mtextRichEditorOpen && state.mtextRichEditorMarkerIndex == static_cast<int>(i)) && !marker.label.text.empty()) {
      painter.setPen(color);
      painter.drawText(QPointF(center.x() + radius + 4, center.y() - 4),
                       QString::fromUtf8(marker.label.text.c_str()));
    }
  }
  // TABLE lives in the dedicated cadTables store, so the annotation loop above never paints it.
  // Keep model-space tables in the same overlay pass as selectable annotations; otherwise picking
  // succeeds on geometry that the user cannot see.
  for (std::size_t ti = 0; ti < state.drawing.cadTables.size(); ++ti) {
    const double viewFactor = vp != nullptr && state.drawing.cadTables[ti].surveyPointDataRows
        ? AnnotativeDisplayScaleFactor(vp, state.drawing.modelUnitsPerPlottedInch, &state.drawing.annotationScales) : 1.0;
    CadTable scaledTable;
    const CadTable& table = CadTableAsDrawn(state.drawing.cadTables[ti], viewFactor, scaledTable);
    const EntityAttributes* attrs = ti < state.drawing.cadTableAttrs.size() ? &state.drawing.cadTableAttrs[ti] : nullptr;
    if (attrs && CadEntityIdHidden(&state.hiddenEntityIds, attrs->id))
      continue;
    const CadLayerRow* layer = nullptr;
    if (attrs) for (const auto& row : state.drawing.drawingLayerTable) if (row.name == attrs->layer) { layer = &row; break; }
    if (!shown(layer)) continue;
    layer = inViewport(layer);
    const bool selected = AnyLit(state, vp, [ti](const SelectedEntity& e) {
      return e.type == SelectedEntity::Type::Table && e.index == static_cast<int>(ti);
    });
    DrawTable(painter, state, table, attrs, layer, selected, modelSpace,
              static_cast<float>(state.drawing.modelUnitsPerPlottedInch * viewFactor), project, ink, storedColor);
  }
  if (vp != nullptr) {  // the rest are the model view's own aids
    painter.restore();
    return;
  }
  if (state.drawing.drawingSettings.Geolocated()) {
    const double x = state.drawing.drawingSettings.markerX - state.drawing.worldDocumentOriginX;
    const double y = state.drawing.drawingSettings.markerY - state.drawing.worldDocumentOriginY;
    const double angle = state.drawing.drawingSettings.markerNorthDeg * 3.14159265358979323846 / 180.0;
    const QPointF center = project(x, y, 0.0);
    const QPointF north = project(x + std::cos(angle), y + std::sin(angle), 0.0);
    QPointF direction = north - center;
    const double length = std::hypot(direction.x(), direction.y());
    if (length > 1.e-6) {
      direction /= length;
      const QPointF tip = center + direction * 25.0;
      const QColor geoColor("#f47721");
      QPen geoPen(geoColor, 2.0); geoPen.setCosmetic(true);
      painter.setPen(geoPen); painter.setBrush(Qt::NoBrush);
      painter.drawEllipse(center, 8.0, 8.0);
      painter.setBrush(geoColor);
      painter.drawEllipse(center, 2.5, 2.5);
      painter.drawLine(center + direction * 8.0, tip);
      const QPointF perpendicular(-direction.y(), direction.x());
      painter.drawPolygon(QPolygonF{tip, tip - direction * 8.0 + perpendicular * 4.0,
                                    tip - direction * 8.0 - perpendicular * 4.0});
      painter.drawText(tip + direction * 8.0 + QPointF(-4, 4), "N");
    }
  }

  for (const alignment::Alignment& al : state.drawing.alignments) DrawQtAlignmentOverlay(painter, state, AlignmentView{camera, width, height}, al);
  // REQ-517: each view frame carries its name at its centre, in plan. Its outline is drawn with the model geometry.
  const CadLayerRow* frameLayer = FindDrawingLayerRowCi(state, "0");  // frames follow layer 0 (REQ-495.4)
  const bool frameLayerHidden = frameLayer != nullptr && (!frameLayer->on || frameLayer->frozen);
  if (!state.drawing.viewFrameGroups.empty() && !frameLayerHidden) {
    QFont frameFont;
    frameFont.setPointSizeF(9.0);
    painter.setFont(frameFont);
    painter.setPen(QColor(230, 230, 230));
    for (const alignment::ViewFrameGroup& group : state.drawing.viewFrameGroups) {
      if (CadEntityIdHidden(&state.hiddenEntityIds, group.id)) continue;
      for (const alignment::ViewFrame& frame : group.frames)
        painter.drawText(project(frame.centre.x, frame.centre.y, 0.0) + QPointF(4.0, -4.0), QString::fromStdString(frame.name));
    }
  }
  // REQ-519.1: each sample line carries its station at its right-hand end, in plan, on layer 0 like the frames.
  if (!state.drawing.sampleLines.empty() && !frameLayerHidden) {
    painter.setPen(QColor(230, 230, 230));
    for (const alignment::SampleLine& line : state.drawing.sampleLines) {
      if (CadEntityIdHidden(&state.hiddenEntityIds, line.id)) continue;
      const double rx = line.origin.x + line.rightWidth * line.direction.x;
      const double ry = line.origin.y + line.rightWidth * line.direction.y;
      painter.drawText(project(rx, ry, 0.0) + QPointF(4.0, -4.0), QString::fromStdString(line.name));
    }
  }
  // Issue #1783: a lock (ADR-0019) is a small padlock: a body with a shackle over it, its top left at \p at.
  const auto drawPadlock = [&painter](QPointF at) {
    painter.drawRect(QRectF(at + QPointF(0.0, 4.0), QSizeF(8.0, 6.0)));
    painter.drawArc(QRectF(at + QPointF(1.5, 0.0), QSizeF(5.0, 8.0)), 0, 180 * 16);
  };
  // The symbols take the chrome's accent tokens, so they follow the Dark and Light appearances.
  const QtAccent& accent = QtAccentFor(!QCoreApplication::instance() ||
                                       !QCoreApplication::instance()->property("cadLightTheme").toBool());
  // Each locked vertex of a grading group at its elevation, and each Fixed member at the middle of its footprint.
  {
    QPen lockPen(QColor(accent.strong), 1.5);
    lockPen.setCosmetic(true);
    painter.setPen(lockPen);
    painter.setBrush(Qt::NoBrush);
    for (const CadSurface& surface : state.drawing.cadSurfaces) {
      if (!surface.gradingGroup) continue;
      for (const GradingLockMark& mark : GradingGroupLockMarks(state, surface)) {
        const QPointF at = project(mark.x, mark.y, mark.z);
        if (!mark.wholeMember) painter.drawEllipse(at, 3.0, 3.0);
        drawPadlock(at + (mark.wholeMember ? QPointF(-4.0, -5.0) : QPointF(4.0, -12.0)));
      }
    }
  }
  // Each drain is a grate symbol, a ring when it has a sump, and its name and rim beside it; a Fixed rim is a lock.
  // Drawn where its rim sits on the grading group, so it sits on the grade in a 3D view.
  if (!state.drawing.drains.empty()) {
    const QColor drainColor(accent.quiet);
    QPen drainPen(drainColor, 1.5);
    drainPen.setCosmetic(true);
    painter.setPen(drainPen);
    painter.setBrush(Qt::NoBrush);
    for (const CadDrain& drain : state.drawing.drains) {
      const double z = GradingDrainElevation(state, drain);
      const QPointF at = project(drain.x, drain.y, z);
      constexpr double kHalf = 6.0;
      painter.drawRect(QRectF(at - QPointF(kHalf, kHalf), at + QPointF(kHalf, kHalf)));
      for (double t : {-kHalf / 2.0, 0.0, kHalf / 2.0})
        painter.drawLine(at + QPointF(t, -kHalf), at + QPointF(t, kHalf));
      if (drain.sumpDepthFt > 0.0) {
        const QPointF edge = project(drain.x + drain.sumpRadiusFt, drain.y, z);
        const double r = std::max(kHalf + 3.0, std::hypot(edge.x() - at.x(), edge.y() - at.y()));
        painter.drawEllipse(at, r, r);
      }
      painter.drawText(at + QPointF(kHalf + 4.0, -2.0), QString::fromStdString(drain.name));
      painter.drawText(at + QPointF(kHalf + 4.0, 11.0),
                       QString::fromStdString(DrainRimText(drain, state.displayLinearPrecision)));
      if (drain.rim == CadDrain::Rim::Fixed) drawPadlock(at + QPointF(-kHalf - 12.0, -kHalf - 4.0));
    }
  }
  painter.restore();
}

void DrawQtAnnotationDrafts(QPainter& painter, const AppCommandState& state, double width, double height) {
  const Camera camera = CadViewCamera(state);
  const auto project = [&](double x, double y, double z) {
    float sx = 0, sy = 0;
    camera.WorldToScreen(x, y, z, width, height, &sx, &sy);
    return QPointF(sx, sy);
  };
  painter.save();
  painter.setRenderHint(QPainter::Antialiasing);
  const auto* dimSess = state.sessionAs<stepengine::DimSession>();
  const auto* angSess = state.sessionAs<stepengine::DimAngularSession>();
  if (((dimSess && dimSess->phase == stepengine::DimPhase::WaitDimLinePt) ||
      (angSess && angSess->phase == stepengine::DimAngularPhase::WaitArc))) {
    CadAnnotation draft{};
    bool hasDraft = false;
    double cursorLocalX = 0.0;
    double cursorLocalY = 0.0;
    CadCoord::LocalFromWorld(state, static_cast<double>(state.uiCursorWorldX),
                             static_cast<double>(state.uiCursorWorldY), &cursorLocalX, &cursorLocalY);
    if (state.active == AppCommandState::Kind::DimAligned)
      hasDraft = CadDimAlignedBuildDraft(state, cursorLocalX, cursorLocalY, &draft);
    else if (state.active == AppCommandState::Kind::DimLinear)
      hasDraft = CadDimLinearBuildDraft(const_cast<AppCommandState&>(state), cursorLocalX, cursorLocalY,
                                        &draft);
    else
      hasDraft = CadDimAngularBuildDraft(state, cursorLocalX, cursorLocalY, &draft);
    if (hasDraft) {
      const DimensionStyle& dimStyle = state.drawing.activeDimensionStyle;
      std::string strokeColor = dimStyle.dimLineColor;
      if (strokeColor.empty() || strokeColor == "ByLayer" || strokeColor == "ByBlock") {
        if (!dimStyle.textColor.empty() && dimStyle.textColor != "ByLayer" && dimStyle.textColor != "ByBlock")
          strokeColor = dimStyle.textColor;
        else
          strokeColor = "#f0c75e";
      }
      float drgb[3]{1.f, 1.f, 1.f};
      CadColorResolveRgb(strokeColor, 1.f, 1.f, 1.f, drgb);
      QColor color = QColor::fromRgbF(drgb[0], drgb[1], drgb[2]);
      QColor textColor = color;
      if (!dimStyle.textColor.empty() && dimStyle.textColor != "ByLayer" && dimStyle.textColor != "ByBlock") {
        float trgb[3]{1.f, 1.f, 1.f};
        CadColorResolveRgb(dimStyle.textColor, 1.f, 1.f, 1.f, trgb);
        textColor = QColor::fromRgbF(trgb[0], trgb[1], trgb[2]);
      }
      CadDimStrokeParams parameters;
      parameters.modelUnitsPerPlottedInch = CadDimModelUnitsPerPlottedInch(  // issue #1676
          draft, &state.drawing.activeDimensionStyle, state.drawing.modelUnitsPerPlottedInch,
          &state.drawing.annotationScales, state.currentAnnotationScaleIndex, nullptr,
          state.activeSpaceIndex == kModelSpaceIndex);
      parameters.arrowSizeInches = state.drawing.activeDimensionStyle.arrowSizeInches;
      parameters.arrowScale = state.viewportDimArrowScale;
      parameters.arrowType = state.drawing.activeDimensionStyle.arrowType;
      parameters.style = &state.drawing.activeDimensionStyle;
      CadDimWorldStrokes strokes;
      if (CadDimBuildWorldStrokes(draft, parameters, &strokes)) {
        painter.save();
        painter.setPen(QPen(color, 1.2));
        painter.setBrush(color);
        for (const auto& segment : strokes.segs)
          painter.drawLine(project(segment.x0, segment.y0, draft.insZ),
                           project(segment.x1, segment.y1, draft.insZ));
        for (const auto& arrow : strokes.arrows)
          painter.drawPolygon(QPolygonF{project(arrow.x0, arrow.y0, draft.insZ),
                                        project(arrow.x1, arrow.y1, draft.insZ),
                                        project(arrow.x2, arrow.y2, draft.insZ)});
        const double textWorld =
            CadDimTextHeightWorld(draft, &state.drawing.activeDimensionStyle, parameters.modelUnitsPerPlottedInch);
        const QPointF base = project(strokes.labelX, strokes.labelY, draft.insZ);
        const QPointF top = project(strokes.labelX, strokes.labelY + textWorld, draft.insZ);
        QFont font = painter.font();
        font.setPixelSize(std::clamp(qRound(std::hypot(top.x() - base.x(), top.y() - base.y())), 7, 80));
        painter.setFont(font);
        painter.setPen(textColor);
        painter.drawText(base, QString::fromUtf8(draft.text.c_str()));
        painter.restore();
      }
    }
  }
  // TABLE remains in its own command state until insertion. Show the same layout
  // the user is about to place, anchored at the current cursor, so placement is
  // visible before the click instead of leaving a stale prompt as the only cue.
  if (const auto* ts = state.sessionAs<stepengine::TableSession>(); ts && ts->stage == 3) {
    if (const CadTableStyle* style = CadTableFindStyle(state.drawing.tableStyles, state.tablePendingStyle)) {
      CadTable preview;
      CadTableStyle sizing = *style;
      sizing.columnWidthInches = state.tablePendingColumnWidthInches;
      sizing.rowHeightInches = state.tablePendingRowHeightInches;
      CadTableApplyStyleSize(&preview, sizing, state.tablePendingRows, state.tablePendingCols,
                             state.drawing.modelUnitsPerPlottedInch);
      preview.insX = state.uiCursorWorldX;
      preview.insY = state.uiCursorWorldY;
      preview.insZ = state.uiCursorWorldZ;
      const QColor color("#f0c75e");
      QPen pen(color, 1.5);
      pen.setCosmetic(true);
      painter.save();
      painter.setPen(pen);
      painter.setBrush(Qt::NoBrush);
      std::vector<CadTableCellRect> cells;
      CadTableLayoutWorldCells(preview, &cells);
      const double textWorld = std::max(preview.plottedHeightInches * state.drawing.modelUnitsPerPlottedInch, 1.e-5);
      const QPointF textBase = project(preview.insX, preview.insY, preview.insZ);
      const QPointF textTop = project(preview.insX, preview.insY - textWorld, preview.insZ);
      QFont previewFont(QString::fromUtf8(preview.fontFamily.c_str()));
      previewFont.setPixelSize(std::clamp(qRound(std::hypot(textTop.x() - textBase.x(),
                                                         textTop.y() - textBase.y()) * 0.8), 7, 80));
      painter.setFont(previewFont);
      for (const auto& cell : cells) {
        const QRectF rect(project(cell.x0, cell.y0, preview.insZ), project(cell.x1, cell.y1, preview.insZ));
        painter.drawRect(rect.normalized());
        painter.drawText(rect.normalized().adjusted(3, 1, -2, -1), Qt::AlignLeft | Qt::AlignVCenter, "Data");
      }
      painter.restore();
    }
  }
  painter.restore();
}

void DrawQtModelAnnotations(QPainter& painter, const AppCommandState& state, double width, double height,
                            QtAnnotationTextCache& surveyLabels, const SurveyPointMovePreview* preview) {
  DrawAnnotations(painter, state, width, height, CadViewCamera(state), nullptr, &surveyLabels, preview);
}

void DrawQtViewportAnnotations(QPainter& painter, const AppCommandState& state, const Viewport& viewport,
                               const Camera& camera, double width, double height, QtAnnotationTextCache& surveyLabels,
                               const SurveyPointMovePreview* preview) {
  DrawAnnotations(painter, state, width, height, camera, &viewport, &surveyLabels, preview);
}

void DrawQtTransformAnnotationPreviews(QPainter& painter, const AppCommandState& state, double cursorLocalX,
                                       double cursorLocalY, double width, double height) {
  std::vector<CadAnnotation> previews;
  CadAnnotationCollectTransformPreviews(state, cursorLocalX, cursorLocalY, &previews);
  if (previews.empty())
    return;
  const auto camera = CadViewCamera(state);
  auto project = [&](double x, double y, double z) {
    float sx = 0, sy = 0;
    camera.WorldToScreen(x, y, z, width, height, &sx, &sy);
    return QPointF(sx, sy);
  };
  painter.save();
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setOpacity(0.55);
  for (const CadAnnotation& annotation : previews) {
    if (annotation.kind != CadAnnotation::Kind::Text && annotation.kind != CadAnnotation::Kind::Mtext)
      continue;
    float rgb[3]{0.38f, 0.67f, 1.f};
    QColor color = QColor::fromRgbF(rgb[0], rgb[1], rgb[2]);
    QPen pen(color, 1.2);
    pen.setCosmetic(true);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    double x = annotation.insX, y = annotation.insY, rotation = annotation.rotationRad;
    const double annotationMup = AnnotativeModelUnitsPerPlottedInch(annotation, nullptr,
        state.drawing.modelUnitsPerPlottedInch, &state.drawing.annotationScales, state.currentAnnotationScaleIndex);
    const double textWorld = CadAnnotationHeightWorld(annotation, annotationMup);
    if (!(textWorld > 0) || !std::isfinite(textWorld))
      continue;
    std::string text = CadAnnotationResolvedText(state, annotation);
    constexpr float fontPixels = 100;
    const double worldPerPixel = textWorld / fontPixels;
    if (annotation.kind == CadAnnotation::Kind::Mtext) {
      x = annotation.boxMinX;
      y = annotation.boxMaxY;
    }
    // A point of the text's own plane, projected: text in plan is at insZ, and tilted TEXT and MTEXT
    // (issue #1700) lie in their plane, so the same affine glyph transform draws both.
    const auto projectInPlane = [&](double px, double py) {
      const ray3d::Vec3 q = CadAnnotationPlaneToLocal(annotation, px, py);
      return project(q.x, q.y, q.z);
    };
    const QPointF origin = projectInPlane(x, y);
    const double c = std::cos(rotation), s = std::sin(rotation);
    const QPointF right = projectInPlane(x + c * worldPerPixel, y + s * worldPerPixel) - origin;
    const QPointF down = projectInPlane(x + s * worldPerPixel, y - c * worldPerPixel) - origin;
    if (!std::isfinite(origin.x()) || !std::isfinite(origin.y()) || !std::isfinite(right.x()) ||
        !std::isfinite(right.y()) || !std::isfinite(down.x()) || !std::isfinite(down.y()))
      continue;
    painter.save();
    painter.setWorldTransform(QTransform(right.x(), right.y(), down.x(), down.y(), origin.x(), origin.y()));
    if (annotation.kind == CadAnnotation::Kind::Mtext &&
        DrawStrokeMtext(painter, annotation, fontPixels, text, CadMtextFrameWidth(annotation) / worldPerPixel,
                        CadMtextFrameHeight(annotation) / worldPerPixel)) {
      painter.restore();
      continue;
    }
    if (DrawStrokeText(painter, annotation, fontPixels, text, annotation.kind == CadAnnotation::Kind::Text)) {
      painter.restore();
      continue;
    }
    QTextDocument document;
    PopulateQtText(document, fontPixels, text, annotation.fontFamily, color);
    if (annotation.kind == CadAnnotation::Kind::Mtext) {
      const double boxWidth = std::max(1.0, CadMtextFrameWidth(annotation) / worldPerPixel);
      document.setTextWidth(boxWidth);
    } else {
      document.adjustSize();
      painter.translate(0, -QFontMetricsF(document.defaultFont()).ascent());
    }
    document.drawContents(&painter);
    painter.restore();
  }
  painter.restore();
}

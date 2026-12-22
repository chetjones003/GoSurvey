#include "AdjustmentEditor.hpp"
#include <GoSurvey/Qt/QtTheme.hpp>
#include <QFontMetrics>
#include <QFontMetricsF>
#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSyntaxHighlighter>
#include <QTextBlock>
#include <QTextDocument>
#include <QToolTip>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <set>

AdjustmentEditorPalette AdjustmentPalette(bool dark) {
  AdjustmentEditorPalette p;
  if (!dark) {
    p.background = QtNeutral(dark, 1); p.text = QtNeutral(dark, 19); p.keyword = "#0047b3"; p.option = "#8c4b07";
    p.number = "#0a6b57"; p.comment = QtNeutral(dark, 11); p.fieldCode = "#9d5407";
    p.gutterBackground = QtNeutral(dark, 2); p.gutterText = QtNeutral(dark, 10); p.error = "#c9302c";
    p.planLeg = "#2b6cb0"; p.planPoint = QtNeutral(dark, 19); p.planEllipse = "#c95b1e";
    p.planSide = QtNeutral(dark, 10); p.planCheck = "#2f855a";
  } else {
    p.background = QtNeutral(dark, 1); p.text = QtNeutral(dark, 18); p.keyword = "#6cc2df"; p.option = "#e8a84e";
    p.number = "#7fd6a8"; p.comment = QtNeutral(dark, 11); p.fieldCode = "#e49664";
    p.gutterBackground = QtNeutral(dark, 2); p.gutterText = QtNeutral(dark, 10); p.error = "#ff7b72";
    p.planLeg = "#59aee8"; p.planPoint = QtNeutral(dark, 18); p.planEllipse = "#f29457";
    p.planSide = QtNeutral(dark, 11); p.planCheck = "#5dc48a";
  }
  return p;
}

namespace {
bool IsKeyword(const QString& upper) {
  static const char* const keywords[] = {
      "STATION", "BEARING", "ENDPOINT", "LOOP", "SCALE", "ERRORS", "STN", "HANG", "HDIST", "SDIST", "VANG",
      "DESC", "PRISM", "POLE", "TSERR", "CTRL", "ANGLE", "DIST", "AZIMUTH", "EDIF", "DIR", "ON", "OFF",
      "ZENITH", "ELEV", "SIDE", "CHECK", "COMBINED", "GRID", "REF"};
  for (const char* keyword : keywords) if (upper == QLatin1String(keyword)) return true;
  return false;
}

bool IsNumber(const QString& word) {
  int i = 0;
  if (i < word.size() && (word[i] == '-' || word[i] == '+')) ++i;
  bool digit = false, dot = false;
  for (; i < word.size(); ++i) {
    if (word[i].isDigit() && word[i].unicode() < 128) digit = true;
    else if (word[i] == '.' && !dot) dot = true;
    else return false;
  }
  return digit;
}

bool IsBlank(QChar c) { return c == ' ' || c == '\t'; }
}  // namespace

QVector<AdjustmentSpan> ClassifyAdjustmentLine(const QString& line) {
  QVector<AdjustmentSpan> spans;
  int i = 0;
  while (i < line.size() && IsBlank(line[i])) ++i;
  if (i + 1 < line.size() && line[i] == '/' && line[i + 1] == '/') {
    spans.push_back({i, static_cast<int>(line.size()) - i, AdjustmentToken::Comment});
    return spans;
  }
  while (i < line.size()) {
    if (IsBlank(line[i])) { ++i; continue; }
    int end = i;
    while (end < line.size() && !IsBlank(line[end])) ++end;
    const QString word = line.mid(i, end - i);
    if (word[0] == '\'' || word[0] == '`') {
      spans.push_back({i, static_cast<int>(line.size()) - i, AdjustmentToken::FieldCode});
      return spans;
    }
    if (word[0] == '#') spans.push_back({i, end - i, AdjustmentToken::Option});
    else if (IsKeyword(word.toUpper())) spans.push_back({i, end - i, AdjustmentToken::Keyword});
    else if (IsNumber(word)) spans.push_back({i, end - i, AdjustmentToken::Number});
    i = end;
  }
  return spans;
}

namespace {
class AdjustmentHighlighter final : public QSyntaxHighlighter {
public:
  explicit AdjustmentHighlighter(QTextDocument* document) : QSyntaxHighlighter(document) {}
  void SetColors(const AdjustmentEditorPalette& palette) {
    m_Palette = palette;
    rehighlight();
  }
protected:
  void highlightBlock(const QString& text) override {
    for (const auto& span : ClassifyAdjustmentLine(text)) {
      QTextCharFormat format;
      switch (span.kind) {
        case AdjustmentToken::Keyword: format.setForeground(m_Palette.keyword); format.setFontWeight(QFont::DemiBold); break;
        case AdjustmentToken::Option: format.setForeground(m_Palette.option); break;
        case AdjustmentToken::Number: format.setForeground(m_Palette.number); break;
        case AdjustmentToken::Comment: format.setForeground(m_Palette.comment); format.setFontItalic(true); break;
        case AdjustmentToken::FieldCode: format.setForeground(m_Palette.fieldCode); break;
      }
      setFormat(span.start, span.length, format);
    }
  }
private:
  AdjustmentEditorPalette m_Palette;
};
}  // namespace

class AdjustmentGutter final : public QWidget {
public:
  explicit AdjustmentGutter(AdjustmentCodeEdit* edit) : QWidget(edit), m_Edit(edit) { setObjectName("adjustmentGutter"); }
  QSize sizeHint() const override { return {m_Edit->GutterWidth(), 0}; }
protected:
  void paintEvent(QPaintEvent* event) override { m_Edit->PaintGutter(event); }
private:
  AdjustmentCodeEdit* m_Edit;
};

AdjustmentCodeEdit::AdjustmentCodeEdit(QWidget* parent) : QPlainTextEdit(parent), m_Gutter(new AdjustmentGutter(this)) {
  setLineWrapMode(QPlainTextEdit::NoWrap);
  QFont mono(QStringLiteral("Cascadia Mono"));
  mono.setStyleHint(QFont::Monospace);
  mono.setPointSizeF(9.5);
  if (!mono.exactMatch()) mono.setFamily(QStringLiteral("Consolas"));
  setFont(mono);
  m_Highlighter = new AdjustmentHighlighter(document());
  connect(this, &QPlainTextEdit::blockCountChanged, this, [this] { UpdateGutterWidth(); });
  connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect& rect, int dy) {
    if (dy) m_Gutter->scroll(0, dy); else m_Gutter->update(0, rect.y(), m_Gutter->width(), rect.height());
    if (rect.contains(viewport()->rect())) UpdateGutterWidth();
  });
  SetPalette(AdjustmentPalette(true));
  UpdateGutterWidth();
}

void AdjustmentCodeEdit::SetPalette(const AdjustmentEditorPalette& palette) {
  m_Palette = palette;
  const bool dark = palette.background.lightness() < 128;
  // The application stylesheet paints text boxes, so the editor's own colours go through one too.
  auto mix = [](const QColor& from, const QColor& to, float amount) {
    auto blend = [amount](qreal a, qreal b) { return static_cast<float>(a + (b - a) * amount); };
    return QColor::fromRgbF(blend(from.redF(), to.redF()), blend(from.greenF(), to.greenF()), blend(from.blueF(), to.blueF()));
  };
  const QString border = QString(QtNeutral(dark, 5, 4));
  const QString scrollHandle = dark ? QStringLiteral("rgba(134,140,150,85)") : QStringLiteral("rgba(108,112,122,85)");
  const QString scrollHover = dark ? QStringLiteral("rgba(168,174,184,150)") : QStringLiteral("rgba(88,92,102,145)");
  setStyleSheet(QString(
      "QPlainTextEdit { background:%1; color:%2; selection-background-color:%3; selection-color:%2; "
      "border:1px solid %4; border-radius:6px; padding:2px; }"
      "QPlainTextEdit QScrollBar:vertical { background:transparent; width:7px; margin:4px 2px 4px 0; }"
      "QPlainTextEdit QScrollBar::handle:vertical { background:%5; min-height:28px; border-radius:3px; }"
      "QPlainTextEdit QScrollBar::handle:vertical:hover { background:%6; }"
      "QPlainTextEdit QScrollBar::add-line:vertical, QPlainTextEdit QScrollBar::sub-line:vertical, "
      "QPlainTextEdit QScrollBar::add-page:vertical, QPlainTextEdit QScrollBar::sub-page:vertical { background:transparent; height:0; }"
      "QPlainTextEdit QScrollBar:horizontal { background:transparent; height:7px; margin:0 4px 2px 4px; }"
      "QPlainTextEdit QScrollBar::handle:horizontal { background:%5; min-width:28px; border-radius:3px; }"
      "QPlainTextEdit QScrollBar::handle:horizontal:hover { background:%6; }"
      "QPlainTextEdit QScrollBar::add-line:horizontal, QPlainTextEdit QScrollBar::sub-line:horizontal, "
      "QPlainTextEdit QScrollBar::add-page:horizontal, QPlainTextEdit QScrollBar::sub-page:horizontal { background:transparent; width:0; }")
                    .arg(palette.background.name(), palette.text.name(),
                         mix(palette.background, palette.keyword, 0.32f).name(),
                         border, scrollHandle, scrollHover));
  static_cast<AdjustmentHighlighter*>(m_Highlighter)->SetColors(palette);
  m_Gutter->update();
  viewport()->update();
}

void AdjustmentCodeEdit::SetError(int line, const QString& message) {
  if (line == m_ErrorLine && message == m_ErrorMessage) return;
  m_ErrorLine = line;
  m_ErrorMessage = message;
  m_Gutter->update();
  viewport()->update();
}

int AdjustmentCodeEdit::GutterWidth() const {
  const int digits = static_cast<int>(QString::number(std::max(1, blockCount())).size());
  return 14 + fontMetrics().horizontalAdvance(QLatin1Char('9')) * digits + 8;
}

QWidget* AdjustmentCodeEdit::Gutter() const { return m_Gutter; }

int AdjustmentCodeEdit::FirstVisibleLine() const { return firstVisibleBlock().blockNumber() + 1; }

void AdjustmentCodeEdit::UpdateGutterWidth() {
  setViewportMargins(GutterWidth(), 0, 0, 0);
  m_Gutter->setGeometry(QRect(contentsRect().left(), contentsRect().top(), GutterWidth(), contentsRect().height()));
}

void AdjustmentCodeEdit::resizeEvent(QResizeEvent* event) {
  QPlainTextEdit::resizeEvent(event);
  UpdateGutterWidth();
}

void AdjustmentCodeEdit::PaintGutter(QPaintEvent* event) {
  QPainter painter(m_Gutter);
  painter.fillRect(event->rect(), m_Palette.gutterBackground);
  QTextBlock block = firstVisibleBlock();
  int top = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
  int bottom = top + qRound(blockBoundingRect(block).height());
  while (block.isValid() && top <= event->rect().bottom()) {
    if (block.isVisible() && bottom >= event->rect().top()) {
      const bool bad = block.blockNumber() + 1 == m_ErrorLine;
      painter.setPen(bad ? m_Palette.error : m_Palette.gutterText);
      QFont font = painter.font();
      font.setBold(bad);
      painter.setFont(font);
      painter.drawText(0, top, m_Gutter->width() - 8, fontMetrics().height(), Qt::AlignRight | Qt::AlignVCenter,
                       QString::number(block.blockNumber() + 1));
      if (bad) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(m_Palette.error);
        painter.drawEllipse(QPointF(7, top + fontMetrics().height() / 2.0), 3.0, 3.0);
      }
    }
    block = block.next();
    top = bottom;
    bottom = top + qRound(blockBoundingRect(block).height());
  }
}

void AdjustmentCodeEdit::paintEvent(QPaintEvent* event) {
  QPlainTextEdit::paintEvent(event);
  if (m_ErrorLine <= 0) return;
  const QTextBlock block = document()->findBlockByNumber(m_ErrorLine - 1);
  if (!block.isValid()) return;
  QPainter painter(viewport());
  const QRectF rect = blockBoundingGeometry(block).translated(contentOffset());
  QColor tint = m_Palette.error;
  tint.setAlpha(36);
  painter.fillRect(QRectF(0, rect.top(), viewport()->width(), rect.height()), tint);
  const qreal textEnd = document()->documentMargin() + fontMetrics().horizontalAdvance(block.text());
  const qreal y = rect.top() + fontMetrics().height() - 1;
  painter.setPen(QPen(m_Palette.error, 1.5));
  for (int step = 0; document()->documentMargin() + 4 * step < textEnd; ++step) {  // wavy underline
    const qreal x = document()->documentMargin() + 4 * step;
    painter.drawLine(QPointF(x, y), QPointF(std::min(x + 2, textEnd), y + ((step % 2) ? 1.5 : -0.5)));
  }
  const qreal messageX = textEnd + 20;
  const int room = viewport()->width() - static_cast<int>(messageX) - 6;
  if (room > 60) {
    QFont font = painter.font();
    font.setItalic(true);
    painter.setFont(font);
    painter.drawText(QPointF(messageX, rect.top() + fontMetrics().ascent()),
                     QFontMetrics(font).elidedText(m_ErrorMessage, Qt::ElideRight, room));
  }
}

// ---------------------------------------------------------------- plan preview

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kPad = 56.0;
constexpr double kMinimumEllipsePixels = 14.0;
}

AdjustmentPlanView::AdjustmentPlanView(QWidget* parent) : QWidget(parent) {
  setObjectName("adjustmentPlan");
  setMouseTracking(true);
  setMinimumSize(160, 120);
  m_Palette = AdjustmentPalette(true);
}

void AdjustmentPlanView::SetPalette(const AdjustmentEditorPalette& palette) { m_Palette = palette; update(); }
void AdjustmentPlanView::SetUnitLabel(const QString& unit) { m_Unit = unit; }

void AdjustmentPlanView::SetTraverse(const TraverseData& data, const LsaResult* adjustment) {
  m_Stations.clear();
  m_Segments.clear();
  std::set<int> seen;
  auto add = [&](int id, double e, double n) -> Station* {
    if (!seen.insert(id).second) return nullptr;
    Station station;
    station.id = id;
    station.position = {e, n};
    if (adjustment) for (std::size_t i = 0; i < adjustment->stationIds.size(); ++i) {
      if (adjustment->stationIds[i] != id) continue;
      station.position = {adjustment->adjEasting[i], adjustment->adjNorthing[i]};
      if (i < adjustment->stationSemiMajorFt.size() && i < adjustment->stationSemiMinorFt.size() &&
          i < adjustment->stationEllipseAzimuthDeg.size()) {
        station.hasEllipse = true;
        station.semiMajor = adjustment->stationSemiMajorFt[i];
        station.semiMinor = adjustment->stationSemiMinorFt[i];
        station.azimuthDeg = adjustment->stationEllipseAzimuthDeg[i];
      }
      break;
    }
    m_Stations.push_back(station);
    return &m_Stations.back();
  };
  auto position = [&](int id) -> const Station* {
    for (const auto& station : m_Stations) if (station.id == id) return &station;
    return nullptr;
  };
  if (!data.legs.empty() || data.networkStations.empty())
    add(data.startStationId, data.startEasting, data.startNorthing);
  auto adjusted = [&](int id) {
    return adjustment && std::find(adjustment->stationIds.begin(), adjustment->stationIds.end(), id) != adjustment->stationIds.end();
  };
  for (const auto& leg : data.legs) {
    if (!leg.computed && !adjusted(leg.stationId)) continue;  // unresolved leg: nothing to plot yet
    add(leg.stationId, leg.computedEasting, leg.computedNorthing);
  }
  for (const auto& station : data.networkStations)
    if (station.easting.present && station.northing.present)
      add(station.id, station.easting.value, station.northing.value);
  if (adjustment) for (std::size_t i = 0; i < adjustment->stationIds.size(); ++i)
    add(adjustment->stationIds[i], adjustment->adjEasting[i], adjustment->adjNorthing[i]);

  // The backbone runs through the start station and every plotted leg, in order.
  const Station* previous = data.legs.empty() && !data.networkStations.empty() ? nullptr : position(data.startStationId);
  for (const auto& leg : data.legs) {
    const Station* station = position(leg.stationId);
    if (station && previous && station != previous) m_Segments.push_back({previous->position, station->position, Segment::Leg, {}});
    if (station) previous = station;
  }
  if (data.isClosedLoop && m_Stations.size() > 2 && !data.legs.empty() && previous && previous->id != data.startStationId)
    m_Segments.push_back({previous->position, position(data.startStationId)->position, Segment::Closing, {}});
  for (const auto& dist : data.networkDists) {
    const Station* from = position(dist.fromId);
    const Station* to = position(dist.toId);
    if (from && to) m_Segments.push_back({from->position, to->position, Segment::Leg, {}});
  }
  for (const auto& shot : data.sideShots) {
    if (!shot.computed) continue;
    const Station* at = position(shot.atStationId);
    const QPointF point(shot.computedEasting, shot.computedNorthing);
    const QString label = shot.description.empty() ? QString::number(shot.stationId) : QString::fromUtf8(shot.description.c_str());
    if (at) m_Segments.push_back({at->position, point, shot.isCheckShot ? Segment::Check : Segment::Side, label});
    else m_Segments.push_back({point, point, shot.isCheckShot ? Segment::Check : Segment::Side, label});
  }

  QRectF bounds;
  bool first = true;
  auto grow = [&](const QPointF& p) {
    if (first) { bounds = QRectF(p, QSizeF(0, 0)); first = false; return; }
    bounds.setLeft(std::min(bounds.left(), p.x())); bounds.setRight(std::max(bounds.right(), p.x()));
    bounds.setTop(std::min(bounds.top(), p.y())); bounds.setBottom(std::max(bounds.bottom(), p.y()));
  };
  for (const auto& station : m_Stations) grow(station.position);
  for (const auto& segment : m_Segments) if (segment.kind == Segment::Side || segment.kind == Segment::Check) grow(segment.to);
  if (!first) {
    const bool disjoint = m_HavePrevious && (bounds.right() < m_Previous.left() || bounds.left() > m_Previous.right() ||
                                              bounds.bottom() < m_Previous.top() || bounds.top() > m_Previous.bottom());
    m_Previous = bounds;
    m_HavePrevious = true;
    if (!m_Initialised || disjoint) { ZoomExtents(); m_Initialised = true; }
  }
  update();
}

int AdjustmentPlanView::LegCount() const {
  return static_cast<int>(std::count_if(m_Segments.begin(), m_Segments.end(), [](const Segment& s) { return s.kind == Segment::Leg; }));
}
int AdjustmentPlanView::SideShotCount() const {
  return static_cast<int>(std::count_if(m_Segments.begin(), m_Segments.end(),
      [](const Segment& s) { return s.kind == Segment::Side || s.kind == Segment::Check; }));
}
bool AdjustmentPlanView::HasClosingLeg() const {
  return std::any_of(m_Segments.begin(), m_Segments.end(), [](const Segment& s) { return s.kind == Segment::Closing; });
}
int AdjustmentPlanView::EllipseCount() const {
  return static_cast<int>(std::count_if(m_Stations.begin(), m_Stations.end(), [](const Station& s) { return s.hasEllipse; }));
}

void AdjustmentPlanView::ZoomExtents() {
  if (!m_HavePrevious) return;
  m_UserNavigated = false;
  m_Center = m_Previous.center();
  const double spanE = std::max(1e-6, m_Previous.width()), spanN = std::max(1e-6, m_Previous.height());
  const double margin = std::max(kPad, std::min(width(), height()) * 0.08);
  m_Scale = std::min(std::max(10.0, width() - 2 * margin) / spanE, std::max(10.0, height() - 2 * margin) / spanN);
  update();
}

void AdjustmentPlanView::resizeEvent(QResizeEvent* event) {
  QWidget::resizeEvent(event);
  if (m_HavePrevious && !m_UserNavigated) ZoomExtents();
}

QPointF AdjustmentPlanView::ToScreen(double easting, double northing) const {
  return {width() / 2.0 + (easting - m_Center.x()) * m_Scale, height() / 2.0 - (northing - m_Center.y()) * m_Scale};
}

void AdjustmentPlanView::ZoomAt(const QPointF& at, double steps) {
  m_UserNavigated = true;
  const double e = m_Center.x() + (at.x() - width() / 2.0) / m_Scale;
  const double n = m_Center.y() - (at.y() - height() / 2.0) / m_Scale;
  m_Scale = std::clamp(m_Scale * std::pow(1.1, steps), 1e-6, 1e9);
  m_Center = {e - (at.x() - width() / 2.0) / m_Scale, n + (at.y() - height() / 2.0) / m_Scale};
  update();
}

void AdjustmentPlanView::PanBy(const QPointF& pixels) {
  m_UserNavigated = true;
  m_Center -= QPointF(pixels.x() / m_Scale, -pixels.y() / m_Scale);
  update();
}

double AdjustmentPlanView::EllipseFactor() const {
  double largest = 0;
  for (const auto& station : m_Stations) if (station.hasEllipse) largest = std::max(largest, station.semiMajor);
  const double pixels = largest * m_Scale;
  if (pixels <= 0 || pixels >= kMinimumEllipsePixels) return 1.0;
  const double wanted = kMinimumEllipsePixels / pixels;
  const double decade = std::pow(10.0, std::floor(std::log10(wanted)));
  for (double step : {1.0, 2.0, 5.0, 10.0}) if (step * decade >= wanted) return step * decade;
  return 10.0 * decade;
}

QPolygonF AdjustmentPlanView::EllipseOutline(const Station& station, double factor) const {
  const QPointF c = ToScreen(station.position.x(), station.position.y());
  const double major = station.semiMajor * m_Scale * factor, minor = station.semiMinor * m_Scale * factor;
  const double rotation = station.azimuthDeg * kPi / 180.0;
  QPolygonF polygon;
  for (int i = 0; i <= 48; ++i) {
    const double t = 2 * kPi * i / 48;
    const double lx = major * std::cos(t), ly = minor * std::sin(t);
    polygon << QPointF(c.x() + lx * std::sin(rotation) + ly * std::cos(rotation),
                       c.y() - (lx * std::cos(rotation) - ly * std::sin(rotation)));
  }
  return polygon;
}

const AdjustmentPlanView::Station* AdjustmentPlanView::StationAt(const QPoint& position) const {
  const double factor = EllipseFactor();
  const Station* best = nullptr;
  double bestDistance = 1e30;
  for (const auto& station : m_Stations) {
    const QPointF c = ToScreen(station.position.x(), station.position.y());
    const double dx = position.x() - c.x(), dy = position.y() - c.y();
    const double distance = dx * dx + dy * dy;
    bool inside = false;
    if (station.hasEllipse && (station.semiMajor > 1e-9 || station.semiMinor > 1e-9)) {
      const double major = station.semiMajor * m_Scale * factor, minor = station.semiMinor * m_Scale * factor;
      const double rotation = station.azimuthDeg * kPi / 180.0;
      const double u = dx * std::sin(rotation) + dy * std::cos(rotation);
      const double v = dx * std::cos(rotation) - dy * std::sin(rotation);
      if (major > 1e-6 && minor > 1e-6) inside = u * u / (major * major) + v * v / (minor * minor) <= 1.0;
    }
    if ((distance <= 64.0 || inside) && distance < bestDistance) { bestDistance = distance; best = &station; }
  }
  return best;
}

QString AdjustmentPlanView::TooltipAt(const QPoint& position) const {
  const Station* station = StationAt(position);
  if (!station) return {};
  if (!station->hasEllipse)
    return QString("Station %1 — no error ellipse (run the least-squares adjustment).").arg(station->id);
  return QString("Station %1 — 1-sigma error ellipse\nSemi-major: %2 %5\nSemi-minor: %3 %5\nAzimuth: %4°")
      .arg(station->id).arg(station->semiMajor, 0, 'f', 4).arg(station->semiMinor, 0, 'f', 4)
      .arg(station->azimuthDeg, 0, 'f', 1).arg(m_Unit);
}

void AdjustmentPlanView::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  QColor background = m_Palette.background;
  painter.fillRect(rect(), background);
  if (!HasEnoughStations()) {
    painter.setPen(m_Palette.gutterText);
    painter.drawText(rect(), Qt::AlignCenter, "Not enough computed stations yet.");
    return;
  }
  QColor gridColor = m_Palette.gutterBackground;
  gridColor.setAlpha(112);
  painter.setPen(QPen(gridColor, 1.0, Qt::DotLine));
  for (int x = 32; x < width(); x += 80) painter.drawLine(x, 0, x, height());
  for (int y = 32; y < height(); y += 80) painter.drawLine(0, y, width(), y);
  for (const auto& segment : m_Segments) {
    if (segment.kind == Segment::Leg) painter.setPen(QPen(m_Palette.planLeg, 1.5));
    else if (segment.kind == Segment::Closing) { QColor c = m_Palette.planLeg; c.setAlpha(140); painter.setPen(QPen(c, 1.0, Qt::DashLine)); }
    else painter.setPen(QPen(segment.kind == Segment::Check ? m_Palette.planCheck : m_Palette.planSide, 1.0));
    painter.drawLine(ToScreen(segment.from.x(), segment.from.y()), ToScreen(segment.to.x(), segment.to.y()));
    if (segment.kind == Segment::Side || segment.kind == Segment::Check) {
      const QPointF p = ToScreen(segment.to.x(), segment.to.y());
      painter.setBrush(painter.pen().color());
      painter.drawEllipse(p, 2.5, 2.5);
      painter.drawText(p + QPointF(5, 4), segment.label);
    }
  }
  const double factor = EllipseFactor();
  const Station* hover = underMouse() ? StationAt(mapFromGlobal(QCursor::pos())) : nullptr;
  painter.setBrush(Qt::NoBrush);
  for (const auto& station : m_Stations) {
    const bool hot = &station == hover;
    if (station.hasEllipse && (station.semiMajor > 1e-9 || station.semiMinor > 1e-9)) {
      QColor c = m_Palette.planEllipse;
      c.setAlpha(210);
      painter.setPen(QPen(c, hot ? 2.5 : 1.25));
      painter.drawPolyline(EllipseOutline(station, factor));
    }
  }
  for (const auto& station : m_Stations) {
    const QPointF c = ToScreen(station.position.x(), station.position.y());
    painter.setPen(Qt::NoPen);
    painter.setBrush(m_Palette.planPoint);
    painter.drawEllipse(c, &station == hover ? 4.0 : 3.0, &station == hover ? 4.0 : 3.0);
    const QString label = QString::number(station.id);
    const QFontMetricsF metrics(painter.font());
    const double labelWidth = metrics.horizontalAdvance(label);
    // Put station numbers beyond the rendered ellipse, not just beyond the station point.
    // The ellipses are intentionally enlarged for readability and can extend much farther
    // than the marker at the point itself.
    const bool onLeft = c.x() < width() / 2.0;
    QRectF visualBounds(c.x() - 4.0, c.y() - 4.0, 8.0, 8.0);
    if (station.hasEllipse && (station.semiMajor > 1e-9 || station.semiMinor > 1e-9))
      visualBounds = visualBounds.united(EllipseOutline(station, factor).boundingRect());
    QRectF labelBounds(0, 0, labelWidth + 8.0, metrics.height() + 4.0);
    if (onLeft) labelBounds.moveRight(visualBounds.left() - 5.0);
    else labelBounds.moveLeft(visualBounds.right() + 5.0);
    labelBounds.moveCenter(QPointF(labelBounds.center().x(), c.y()));
    const QRectF scaleAdornment(width() - 190.0, height() - 58.0, 184.0, 54.0);
    if (labelBounds.intersects(scaleAdornment))
      labelBounds.moveBottom(visualBounds.top() - 6.0);
    QColor labelOutline = m_Palette.planEllipse;
    labelOutline.setAlpha(185);
    painter.setPen(QPen(labelOutline, 1.0));
    painter.setBrush(m_Palette.background);
    painter.drawRoundedRect(labelBounds.adjusted(-4, -2, 4, 2), 3, 3);
    painter.setPen(m_Palette.text);
    painter.drawText(QPointF(labelBounds.left() + 4.0, labelBounds.top() + 2.0 + metrics.ascent()), label);
  }
  // North and a scale bar keep the plan readable as a drawing, not just a shape preview.
  painter.setPen(QPen(m_Palette.text, 1.4));
  const QPointF north(width() - 30.0, 43.0);
  painter.drawText(QPointF(north.x() - 4, 14), "N");
  painter.drawLine(north + QPointF(0, 8), north + QPointF(0, -13));
  QPolygonF arrow; arrow << north + QPointF(0, -18) << north + QPointF(-5, -8) << north + QPointF(5, -8);
  painter.setBrush(m_Palette.text); painter.drawPolygon(arrow); painter.setBrush(Qt::NoBrush);
  const double target = 110.0 / std::max(1e-9, m_Scale);
  const double decade = std::pow(10.0, std::floor(std::log10(std::max(1e-9, target))));
  double scaleValue = decade;
  for (double step : {1.0, 2.0, 5.0, 10.0}) if (step * decade <= target) scaleValue = step * decade;
  const double scalePixels = scaleValue * m_Scale;
  const double scaleY = height() - 20.0;
  const double scaleRight = width() - 58.0;
  painter.setPen(QPen(m_Palette.text, 1.4));
  painter.drawLine(QPointF(scaleRight - scalePixels, scaleY), QPointF(scaleRight, scaleY));
  painter.drawLine(QPointF(scaleRight - scalePixels, scaleY - 5), QPointF(scaleRight - scalePixels, scaleY + 2));
  painter.drawLine(QPointF(scaleRight, scaleY - 5), QPointF(scaleRight, scaleY + 2));
  painter.drawText(QPointF(scaleRight - scalePixels, scaleY - 12), QString("%1 %2").arg(scaleValue, 0, 'g', 3).arg(m_Unit));
  if (factor > 1.0) {
    painter.setPen(m_Palette.text);
    const QString caption = QString("Ellipses drawn ×%1 (hover for true size)").arg(factor, 0, 'g', 6);
    painter.drawText(QRect(8, height() - 36, width() - 16, 32),
        Qt::AlignLeft | Qt::AlignBottom | Qt::TextWordWrap, caption);
  }
}

void AdjustmentPlanView::wheelEvent(QWheelEvent* event) {
  if (event->angleDelta().y() == 0) return;
  ZoomAt(event->position(), event->angleDelta().y() / 120.0);
  event->accept();
}

void AdjustmentPlanView::mousePressEvent(QMouseEvent* event) {
  if (event->button() != Qt::MiddleButton) return;
  m_Panning = true;
  m_LastMouse = event->position().toPoint();
  setCursor(Qt::SizeAllCursor);
}

void AdjustmentPlanView::mouseMoveEvent(QMouseEvent* event) {
  if (m_Panning) {
    const QPoint now = event->position().toPoint();
    PanBy(now - m_LastMouse);
    m_LastMouse = now;
  } else update();  // hover highlight
}

void AdjustmentPlanView::mouseReleaseEvent(QMouseEvent* event) {
  if (event->button() != Qt::MiddleButton) return;
  m_Panning = false;
  unsetCursor();
}

void AdjustmentPlanView::mouseDoubleClickEvent(QMouseEvent* event) {
  if (event->button() == Qt::MiddleButton) ZoomExtents();
}

bool AdjustmentPlanView::event(QEvent* e) {
  if (e->type() == QEvent::ToolTip) {
    auto* help = static_cast<QHelpEvent*>(e);
    const QString text = TooltipAt(help->pos());
    if (text.isEmpty()) QToolTip::hideText(); else QToolTip::showText(help->globalPos(), text, this);
    return true;
  }
  return QWidget::event(e);
}

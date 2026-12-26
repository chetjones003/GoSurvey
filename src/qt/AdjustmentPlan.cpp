// The LSA Editor's plan: the traverse north up, coloured by how well each sight checks, with error ellipses and the
// shift of every station once it is adjusted. Clicking a sight or a station tells the window.
#include "AdjustmentEditor.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>
#include <QVariantAnimation>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <set>

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kPad = 56.0;
constexpr double kMinimumEllipsePixels = 14.0;
constexpr double kShiftPixels = 30.0;

/// The nearest 1-2-5 step at or above \p wanted.
double RoundStep(double wanted) {
  const double decade = std::pow(10.0, std::floor(std::log10(wanted)));
  for (double step : {1.0, 2.0, 5.0}) if (step * decade >= wanted) return step * decade;
  return 10.0 * decade;
}

double DistanceToSegment(const QPointF& p, const QPointF& a, const QPointF& b) {
  const QPointF ab = b - a, ap = p - a;
  const double length = QPointF::dotProduct(ab, ab);
  const double t = length > 0.0 ? std::clamp(QPointF::dotProduct(ap, ab) / length, 0.0, 1.0) : 0.0;
  const QPointF off = ap - ab * t;
  return std::sqrt(QPointF::dotProduct(off, off));
}

bool Crosses(const QLineF& line, const QRectF& box) {
  if (box.contains(line.p1()) || box.contains(line.p2())) return true;
  const QLineF diagonals[] = {{box.topLeft(), box.bottomRight()}, {box.topRight(), box.bottomLeft()}};
  for (const QLineF& diagonal : diagonals)
    if (line.intersects(diagonal, nullptr) == QLineF::BoundedIntersection) return true;
  return false;
}

/// Finds room for a label around a point, away from other labels and off the lines where it can.
class LabelPlacer {
public:
  explicit LabelPlacer(const QRectF& page) : m_Page(page) {}
  void Block(const QRectF& box) { m_Boxes.push_back(box); }
  void AddLine(const QLineF& line) { m_Lines.push_back(line); }
  /// Returns false when every spot covers another label.
  bool Place(const QPointF& at, const QSizeF& size, double gap, QRectF& out) {
    const double w = size.width(), h = size.height(), d = gap * 0.7;
    const QPointF corners[] = {{gap, -h / 2}, {-w - gap, -h / 2}, {-w / 2, -h - gap}, {-w / 2, gap},
                               {d, -h - d}, {d, d}, {-w - d, -h - d}, {-w - d, d}};
    double best = 1000.0;
    for (const QPointF& corner : corners) {
      const QRectF box(at + corner, size);
      double cost = m_Page.contains(box) ? 0.0 : 20.0;
      for (const QRectF& other : m_Boxes) if (box.intersects(other)) cost += 100.0;
      for (const QLineF& line : m_Lines) if (Crosses(line, box)) cost += 5.0;
      if (cost < best) { best = cost; out = box; }
    }
    if (best >= 100.0) return false;
    m_Boxes.push_back(out.adjusted(-2, -1, 2, 1));
    return true;
  }
private:
  QRectF m_Page;
  std::vector<QRectF> m_Boxes;
  std::vector<QLineF> m_Lines;
};
}  // namespace

AdjustmentPlanView::AdjustmentPlanView(QWidget* parent) : QWidget(parent), m_SettleMove(new QVariantAnimation(this)) {
  setObjectName("adjustmentPlan");
  setMouseTracking(true);
  setMinimumSize(160, 120);
  m_Palette = AdjustmentPalette(true);
  m_SettleMove->setStartValue(0.0);
  m_SettleMove->setEndValue(1.0);
  connect(m_SettleMove, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
    m_Settle = value.toDouble();
    update();
  });
}

void AdjustmentPlanView::SetPalette(const AdjustmentEditorPalette& palette) { m_Palette = palette; update(); }
void AdjustmentPlanView::SetUnitLabel(const QString& unit) { m_Unit = unit; }
void AdjustmentPlanView::SetHighlightedLeg(int fromId, int toId) {
  m_HighlightFromId = fromId;
  m_HighlightToId = toId;
  m_HighlightStationId = 0;
  update();
}
void AdjustmentPlanView::SetHighlightedStation(int stationId) {
  m_HighlightFromId = 0;
  m_HighlightToId = 0;
  m_HighlightStationId = stationId;
  update();
}
void AdjustmentPlanView::SetSightLevels(const std::map<std::pair<int, int>, LsaLevel>& levels) { m_Levels = levels; update(); }
void AdjustmentPlanView::SetShowEllipses(bool show) { m_ShowEllipses = show; update(); }
void AdjustmentPlanView::SetShowLabels(bool show) { m_ShowLabels = show; update(); }
void AdjustmentPlanView::SetShowSideShots(bool show) { m_ShowSideShots = show; update(); }
void AdjustmentPlanView::SetShowShifts(bool show) { m_ShowShifts = show; update(); }

void AdjustmentPlanView::PlaySettle(int milliseconds) {
  m_SettleMove->stop();
  m_SettleMove->setDuration(milliseconds);
  m_SettleMove->start();
}

void AdjustmentPlanView::SetTraverse(const TraverseData& data, const LsaResult* adjustment) {
  m_Stations.clear();
  m_Segments.clear();
  std::set<int> seen;
  const auto stationDisplay = [&](int id) -> QString {
    if (const std::string* nm = TraverseStationName(data, id); nm && !nm->empty()) return QString::fromUtf8(nm->c_str());
    return QString::number(id);
  };
  const auto add = [&](int id, const QPointF& raw, double z, bool hasZ, bool isFixed, bool isTie) {
    if (!seen.insert(id).second) return;
    Station station;
    station.id = id;
    station.name = stationDisplay(id);
    station.position = station.raw = raw;
    station.elevation = z;
    station.hasElevation = hasZ;
    station.isFixed = isFixed;
    station.isTie = isTie;
    if (adjustment) for (std::size_t i = 0; i < adjustment->stationIds.size(); ++i) {
      if (adjustment->stationIds[i] != id) continue;
      station.position = {adjustment->adjEasting[i], adjustment->adjNorthing[i]};
      if (TraverseAdjustmentHasElevations(*adjustment) && i < adjustment->adjElevation.size()) {
        station.elevation = adjustment->adjElevation[i];
        station.hasElevation = true;
      }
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
  };
  if (!data.legs.empty() || data.networkStations.empty())
    add(data.startStationId, {data.startEasting, data.startNorthing}, data.startElevation, true, true, false);
  const auto adjusted = [&](int id) {
    return adjustment && std::find(adjustment->stationIds.begin(), adjustment->stationIds.end(), id) != adjustment->stationIds.end();
  };
  for (std::size_t li = 0; li < data.legs.size(); ++li) {
    const auto& leg = data.legs[li];
    if (!leg.computed && !adjusted(leg.stationId)) continue;
    add(leg.stationId, {leg.computedEasting, leg.computedNorthing}, leg.computedElevation, true,
        data.hasEndCoordinates && li + 1 == data.legs.size(), false);
  }
  for (const auto& station : data.networkStations)
    if (station.easting.present && station.northing.present)
      add(station.id, {station.easting.value, station.northing.value}, station.elevation.value, station.elevation.present,
          station.easting.fix == NetworkFix::Fixed && station.northing.fix == NetworkFix::Fixed, false);
  if (adjustment) for (std::size_t i = 0; i < adjustment->stationIds.size(); ++i) {
    // A tie point's own position is where the first setup that shot it puts it.
    QPointF raw(adjustment->adjEasting[i], adjustment->adjNorthing[i]);
    for (const auto& shot : data.sideShots)
      if (shot.computed && shot.stationId == adjustment->stationIds[i]) { raw = {shot.computedEasting, shot.computedNorthing}; break; }
    add(adjustment->stationIds[i], raw, 0.0, false, false, true);
  }

  // The backbone runs through the start station and every plotted leg, in order.
  const Station* previous = data.legs.empty() && !data.networkStations.empty() ? nullptr : StationById(data.startStationId);
  for (const auto& leg : data.legs) {
    const Station* station = StationById(leg.stationId);
    if (station && previous && station != previous)
      m_Segments.push_back({previous->id, station->id, previous->position, station->position, Segment::Leg, {}, {}});
    if (station) previous = station;
  }
  if (data.isClosedLoop && m_Stations.size() > 2 && !data.legs.empty() && previous && previous->id != data.startStationId) {
    if (const Station* start = StationById(data.startStationId))
      m_Segments.push_back({previous->id, start->id, previous->position, start->position, Segment::Closing, {}, {}});
  }
  for (const auto& dist : data.networkDists) {
    const Station* from = StationById(dist.fromId);
    const Station* to = StationById(dist.toId);
    if (from && to) m_Segments.push_back({from->id, to->id, from->position, to->position, Segment::Leg, {}, {}});
  }
  for (const auto& shot : data.sideShots) {
    if (!shot.computed) continue;
    const Station* at = StationById(shot.atStationId);
    const QPointF point(shot.computedEasting, shot.computedNorthing);
    const QString note = QString::fromUtf8(shot.description.c_str());
    m_Segments.push_back({at ? at->id : 0, shot.stationId, at ? at->position : point, point,
                          shot.isCheckShot ? Segment::Check : Segment::Side, note.isEmpty() ? stationDisplay(shot.stationId) : note,
                          CanonicalTraverseBaseName(data, shot.stationId, note)});
  }

  QRectF bounds;
  bool first = true;
  const auto grow = [&](const QPointF& p) {
    if (first) { bounds = QRectF(p, QSizeF(0, 0)); first = false; return; }
    bounds.setLeft(std::min(bounds.left(), p.x())); bounds.setRight(std::max(bounds.right(), p.x()));
    bounds.setTop(std::min(bounds.top(), p.y())); bounds.setBottom(std::max(bounds.bottom(), p.y()));
  };
  for (const auto& station : m_Stations) grow(station.position);
  for (const auto& segment : m_Segments) if (segment.IsSide()) grow(segment.to);
  if (!first) {
    const bool disjoint = m_HavePrevious && (bounds.right() < m_Previous.left() || bounds.left() > m_Previous.right() ||
                                              bounds.bottom() < m_Previous.top() || bounds.top() > m_Previous.bottom());
    m_Previous = bounds;
    m_HavePrevious = true;
    if (!m_Initialised || disjoint || !m_UserNavigated) {
      ZoomExtents();
      m_Initialised = true;
    }
  }
  update();
}

const AdjustmentPlanView::Station* AdjustmentPlanView::StationById(int id) const {
  for (const auto& station : m_Stations) if (station.id == id) return &station;
  return nullptr;
}

int AdjustmentPlanView::LegCount() const {
  return static_cast<int>(std::count_if(m_Segments.begin(), m_Segments.end(), [](const Segment& s) { return s.kind == Segment::Leg; }));
}
int AdjustmentPlanView::SideShotCount() const {
  return static_cast<int>(std::count_if(m_Segments.begin(), m_Segments.end(), [](const Segment& s) { return s.IsSide(); }));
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
  return pixels <= 0 || pixels >= kMinimumEllipsePixels ? 1.0 : RoundStep(kMinimumEllipsePixels / pixels);
}

double AdjustmentPlanView::ShiftFactor() const {
  double largest = 0;
  for (const auto& station : m_Stations) {
    const QPointF shift = station.position - station.raw;
    largest = std::max(largest, std::hypot(shift.x(), shift.y()));
  }
  const double pixels = largest * m_Scale;
  return largest < 1e-6 || pixels >= kShiftPixels ? 1.0 : RoundStep(kShiftPixels / pixels / 2.0);
}

QPointF AdjustmentPlanView::ScreenOf(const Station& station, double shiftFactor) const {
  const QPointF from = (station.raw - station.position) * shiftFactor * (1.0 - m_Settle);
  return ToScreen(station.position.x() + from.x(), station.position.y() + from.y());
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
    if (m_ShowEllipses && station.hasEllipse && (station.semiMajor > 1e-9 || station.semiMinor > 1e-9)) {
      const double major = station.semiMajor * m_Scale * factor, minor = station.semiMinor * m_Scale * factor;
      const double rotation = station.azimuthDeg * kPi / 180.0;
      const double u = dx * std::sin(rotation) - dy * std::cos(rotation);
      const double v = dx * std::cos(rotation) + dy * std::sin(rotation);
      if (major > 1e-6 && minor > 1e-6) inside = u * u / (major * major) + v * v / (minor * minor) <= 1.0;
    }
    if ((distance <= 64.0 || inside) && distance < bestDistance) { bestDistance = distance; best = &station; }
  }
  return best;
}

const AdjustmentPlanView::Segment* AdjustmentPlanView::SegmentAt(const QPoint& position) const {
  const Segment* best = nullptr;
  double bestDistance = 6.0;
  for (const auto& segment : m_Segments) {
    if ((segment.IsSide() && !m_ShowSideShots) || segment.kind == Segment::Closing) continue;
    // A leg wins over a side shot lying along it.
    const double distance = DistanceToSegment(position, ToScreen(segment.from.x(), segment.from.y()), ToScreen(segment.to.x(), segment.to.y())) +
                            (segment.IsSide() ? 1.5 : 0.0);
    if (distance < bestDistance) { bestDistance = distance; best = &segment; }
  }
  return best;
}

LsaLevel AdjustmentPlanView::LevelOf(const Segment& segment) const {
  LsaLevel level = LsaLevel::Fine;
  for (const auto& key : {std::pair(segment.fromId, segment.toId), std::pair(segment.toId, segment.fromId)})
    if (const auto it = m_Levels.find(key); it != m_Levels.end()) level = std::max(level, it->second);
  return level;
}

QString AdjustmentPlanView::TooltipAt(const QPoint& position) const {
  const Station* station = StationAt(position);
  if (!station) return {};
  const QString title = station->name == QString::number(station->id)
                            ? QString("Station %1").arg(station->id)
                            : QString("Station %1 (ID %2)").arg(station->name).arg(station->id);
  const auto number = [](double value, int places) { return QString::fromStdString(FormatLinear(value, places)); };
  QString tip = QString("%1%2\nE: %3 %5   N: %4 %5")
                    .arg(title, station->isFixed ? " [Control]" : "", number(station->position.x(), 4), number(station->position.y(), 4), m_Unit);
  if (station->hasElevation) tip += QString("\nZ: %1 %2").arg(number(station->elevation, 4), m_Unit);
  if (station->position != station->raw)
    tip += QString("\nMoved: %1 E, %2 N %3").arg(number(station->position.x() - station->raw.x(), 4),
                                                   number(station->position.y() - station->raw.y(), 4), m_Unit);
  if (station->hasEllipse)
    tip += QString("\n1-sigma ellipse: %1 x %2 %4 @ Az %3°")
               .arg(number(station->semiMajor, 4), number(station->semiMinor, 4), number(station->azimuthDeg, 1), m_Unit);
  return tip;
}

void AdjustmentPlanView::PaintGrid(QPainter& painter) const {
  QRadialGradient glow(rect().center(), std::max(width(), height()) * 0.62);
  glow.setColorAt(0, m_Palette.gutterBackground);
  glow.setColorAt(1, m_Palette.background);
  painter.fillRect(rect(), glow);
  // Lines at round coordinates, so the grid moves with the traverse.
  const double step = RoundStep(64.0 / std::max(1e-9, m_Scale));
  const double west = m_Center.x() - width() / 2.0 / m_Scale, south = m_Center.y() - height() / 2.0 / m_Scale;
  painter.setPen(QPen(LsaFaded(m_Palette.gutterText, 34), 1));
  for (double e = std::ceil(west / step) * step; e < west + width() / m_Scale; e += step) {
    const double x = std::round(ToScreen(e, 0).x()) + 0.5;
    painter.drawLine(QPointF(x, 0), QPointF(x, height()));
  }
  for (double n = std::ceil(south / step) * step; n < south + height() / m_Scale; n += step) {
    const double y = std::round(ToScreen(0, n).y()) + 0.5;
    painter.drawLine(QPointF(0, y), QPointF(width(), y));
  }
}

void AdjustmentPlanView::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  if (!HasEnoughStations()) {
    painter.fillRect(rect(), m_Palette.background);
    painter.setPen(m_Palette.gutterText);
    painter.drawText(rect().adjusted(24, 0, -24, 0), Qt::AlignCenter | Qt::TextWordWrap, "The traverse is drawn here once it has two stations.");
    return;
  }
  PaintGrid(painter);
  const LsaInk ink(m_Palette.background.lightness() < 128);
  const double factor = EllipseFactor(), shiftFactor = ShiftFactor();
  const Station* hover = underMouse() ? StationAt(mapFromGlobal(QCursor::pos())) : nullptr;
  const Segment* hoverSight = underMouse() && !hover ? SegmentAt(mapFromGlobal(QCursor::pos())) : nullptr;
  const auto end = [&](int id, const QPointF& fallback) {
    const Station* station = StationById(id);
    return station ? ScreenOf(*station, shiftFactor) : ToScreen(fallback.x(), fallback.y());
  };
  const auto isHot = [&](const Segment& s) {
    return &s == hoverSight || (m_HighlightFromId != 0 && ((s.fromId == m_HighlightFromId && s.toId == m_HighlightToId) ||
                                                           (s.fromId == m_HighlightToId && s.toId == m_HighlightFromId)));
  };
  LabelPlacer labels(QRectF(rect()).adjusted(4, 4, -4, -4));
  labels.Block(QRectF(width() - 190.0, height() - 48.0, 184.0, 44.0));
  labels.Block(QRectF(width() - 46.0, 6.0, 40.0, 48.0));

  if (m_ShowSideShots) for (const auto& segment : m_Segments) {
    if (!segment.IsSide()) continue;
    const bool hot = isHot(segment);
    const LsaLevel level = LevelOf(segment);
    const QColor color = hot ? m_Palette.option : level != LsaLevel::Fine ? ink.Level(level) : segment.kind == Segment::Check ? m_Palette.planCheck : m_Palette.planSide;
    const QLineF line(end(segment.fromId, segment.from), ToScreen(segment.to.x(), segment.to.y()));
    painter.setPen(QPen(LsaFaded(color, hot ? 255 : 105), hot ? 1.8 : 1.0, Qt::DashLine));
    painter.drawLine(line);
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawEllipse(line.p2(), hot ? 3.4 : 2.3, hot ? 3.4 : 2.3);
    labels.Block(QRectF(line.p2() - QPointF(3, 3), QSizeF(6, 6)));
  }
  for (const auto& segment : m_Segments) {
    if (segment.IsSide()) continue;
    const QLineF line(end(segment.fromId, segment.from), end(segment.toId, segment.to));
    labels.AddLine(line);
    const bool hot = isHot(segment);
    const LsaLevel level = LevelOf(segment);
    const QColor color = hot ? m_Palette.option : ink.Level(level);
    if (segment.kind == Segment::Closing) {
      painter.setPen(QPen(LsaFaded(color, 150), 1.3, Qt::DashLine));
      painter.drawLine(line);
      continue;
    }
    // A soft halo lifts the backbone off the side shots, wider where the leg needs a look.
    for (const auto& [width, alpha] : {std::pair(hot || level == LsaLevel::Over ? 13.0 : 9.0, 26), std::pair(5.5, 60)}) {
      painter.setPen(QPen(LsaFaded(color, alpha), width, Qt::SolidLine, Qt::RoundCap));
      painter.drawLine(line);
    }
    painter.setPen(QPen(color, hot ? 2.8 : 2.2, Qt::SolidLine, Qt::RoundCap));
    painter.drawLine(line);
  }

  bool shiftsShown = false;
  if (m_ShowShifts) for (const auto& station : m_Stations) {
    const QPointF moved = station.position - station.raw;
    if (std::hypot(moved.x(), moved.y()) < 1e-6) continue;
    const QPointF tail = ToScreen(station.position.x() - moved.x() * shiftFactor, station.position.y() - moved.y() * shiftFactor);
    const QPointF head = ScreenOf(station, shiftFactor);
    if (QLineF(tail, head).length() < 3.0) continue;
    shiftsShown = true;
    painter.setPen(QPen(LsaFaded(m_Palette.option, 190), 1.4, Qt::SolidLine, Qt::RoundCap));
    painter.drawLine(tail, head);
    painter.setBrush(m_Palette.background);
    painter.drawEllipse(tail, 2.2, 2.2);
  }
  bool ellipsesShown = false;
  if (m_ShowEllipses) for (const auto& station : m_Stations) {
    if (!station.hasEllipse || (station.semiMajor <= 1e-9 && station.semiMinor <= 1e-9)) continue;
    ellipsesShown = true;
    const bool hot = &station == hover || station.id == m_HighlightStationId;
    painter.setPen(QPen(LsaFaded(m_Palette.planEllipse, 225), hot ? 2.2 : 1.3));
    painter.setBrush(LsaFaded(m_Palette.planEllipse, hot ? 70 : 34));
    painter.drawPolygon(EllipseOutline(station, factor * std::clamp(m_Settle * 1.6 - 0.6, 0.02, 1.0)));
  }

  std::set<QString> named;
  const QFont plain = font();
  for (const auto& station : m_Stations) {
    const QPointF c = ScreenOf(station, shiftFactor);
    const bool hot = &station == hover || station.id == m_HighlightStationId ||
                     (m_HighlightFromId != 0 && (station.id == m_HighlightFromId || station.id == m_HighlightToId));
    const QColor color = hot ? m_Palette.option : station.isFixed || station.isTie ? m_Palette.planCheck : m_Palette.planPoint;
    painter.setPen(QPen(color, 1.7));
    painter.setBrush(m_Palette.background);
    if (station.isFixed) {
      const double r = hot ? 8.0 : 7.0;
      painter.drawPolygon(QPolygonF{c + QPointF(0, -r), c + QPointF(-r * 0.9, r * 0.65), c + QPointF(r * 0.9, r * 0.65)});
    } else if (station.isTie) {
      painter.drawPolygon(QPolygonF{c + QPointF(0, -4), c + QPointF(4, 0), c + QPointF(0, 4), c + QPointF(-4, 0)});
    } else {
      painter.drawEllipse(c, hot ? 5.2 : 4.4, hot ? 5.2 : 4.4);
    }
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawEllipse(c, 1.7, 1.7);
    labels.Block(QRectF(c - QPointF(6, 6), QSizeF(12, 12)));
  }
  if (m_ShowLabels) for (const auto& station : m_Stations) {
    const QPointF c = ScreenOf(station, shiftFactor);
    const bool hot = &station == hover || station.id == m_HighlightStationId ||
                     (m_HighlightFromId != 0 && (station.id == m_HighlightFromId || station.id == m_HighlightToId));
    double gap = 11.0;
    if (m_ShowEllipses && station.hasEllipse) gap = std::max(gap, station.semiMajor * m_Scale * factor + 5.0);
    QFont face = plain;
    face.setPointSizeF(station.isTie ? 8.0 : 9.0);
    face.setWeight(station.isTie ? QFont::Normal : QFont::DemiBold);
    const QFontMetricsF metrics(face);
    QRectF box;
    named.insert(station.name);
    if (!labels.Place(c, {metrics.horizontalAdvance(station.name) + 12.0, metrics.height() + 3.0}, std::min(gap, 60.0), box)) continue;
    painter.setFont(face);
    if (!station.isTie) {
      const QColor outline = hot ? m_Palette.option : station.isFixed ? m_Palette.planCheck : m_Palette.planLeg;
      painter.setPen(QPen(LsaFaded(outline, hot ? 255 : 140), 1.0));
      painter.setBrush(LsaFaded(m_Palette.background, 225));
      painter.drawRoundedRect(box, 4, 4);
    }
    painter.setPen(hot ? m_Palette.option : station.isTie ? m_Palette.planCheck : m_Palette.text);
    painter.drawText(box, Qt::AlignCenter, station.name);
  }
  // One label per point: 201 and 201.1 are the same mark shot from two setups.
  if (m_ShowSideShots && m_ShowLabels) {
    QFont face = plain;
    face.setPointSizeF(8.0);
    painter.setFont(face);
    const QFontMetricsF metrics(face);
    for (const auto& segment : m_Segments) {
      if (!segment.IsSide() || segment.label.isEmpty()) continue;
      const bool hot = isHot(segment);
      if (!hot && !named.insert(segment.baseName.isEmpty() ? segment.label : segment.baseName).second) continue;
      QRectF box;
      if (!labels.Place(ToScreen(segment.to.x(), segment.to.y()), {metrics.horizontalAdvance(segment.label) + 4.0, metrics.height()}, 5.0, box)) continue;
      painter.setPen(hot ? m_Palette.option : segment.kind == Segment::Check ? m_Palette.planCheck : m_Palette.planSide);
      painter.drawText(box, Qt::AlignCenter, segment.label);
    }
  }
  painter.setFont(plain);
  PaintFurniture(painter, ellipsesShown ? factor : 0.0, shiftsShown ? shiftFactor : 0.0);
  const Segment* described = hoverSight;
  if (!described && m_HighlightFromId != 0)
    for (const auto& segment : m_Segments) if (isHot(segment)) { described = &segment; break; }
  if (described) PaintSightCard(painter, *described);
}

/// North, the scale bar, and how much the ellipses and shifts are enlarged.
void AdjustmentPlanView::PaintFurniture(QPainter& painter, double ellipseFactor, double shiftFactor) const {
  const QPointF north(width() - 26.0, 30.0);
  painter.setPen(QPen(LsaFaded(m_Palette.gutterText, 130), 1));
  painter.setBrush(LsaFaded(m_Palette.background, 190));
  painter.drawEllipse(north, 17, 17);
  painter.setPen(Qt::NoPen);
  painter.setBrush(m_Palette.option);
  painter.drawPolygon(QPolygonF{north + QPointF(0, -13), north + QPointF(-4.5, 5), north + QPointF(0, 2)});
  painter.setBrush(m_Palette.gutterText);
  painter.drawPolygon(QPolygonF{north + QPointF(0, -13), north + QPointF(4.5, 5), north + QPointF(0, 2)});
  QFont small = font();
  small.setPointSizeF(8.0);
  painter.setFont(small);
  painter.setPen(m_Palette.gutterText);
  painter.drawText(QRectF(north.x() - 10, north.y() + 4, 20, 13), Qt::AlignCenter, "N");

  const double value = RoundStep(110.0 / std::max(1e-9, m_Scale) / 2.0);
  const double pixels = value * m_Scale;
  const QPointF right(width() - 20.0, height() - 16.0);
  for (int half = 0; half < 2; ++half) {
    painter.setPen(QPen(m_Palette.text, 1));
    painter.setBrush(half ? m_Palette.background : m_Palette.text);
    painter.drawRect(QRectF(right.x() - pixels + half * pixels / 2, right.y() - 4, pixels / 2, 4));
  }
  painter.setPen(m_Palette.text);
  painter.drawText(QRectF(right.x() - 170, right.y() - 21, 170, 14), Qt::AlignRight | Qt::AlignVCenter,
                   QString("%1 %2").arg(value, 0, 'g', 6).arg(m_Unit));
  QStringList enlarged;
  if (ellipseFactor > 1.0) enlarged << QString("Ellipses ×%1").arg(ellipseFactor, 0, 'f', 0);
  if (shiftFactor > 1.0) enlarged << QString("Shifts ×%1").arg(shiftFactor, 0, 'f', 0);
  painter.setPen(m_Palette.gutterText);
  painter.drawText(QRectF(10, 8, width() - 70, 16), Qt::AlignLeft | Qt::AlignVCenter, enlarged.join(" · "));
}

void AdjustmentPlanView::PaintSightCard(QPainter& painter, const Segment& segment) const {
  const QStringList lines = sightNote ? sightNote(segment.fromId, segment.toId) : QStringList{};
  if (lines.isEmpty()) return;
  QFont title = font(), body = font();
  title.setPointSizeF(9.5);
  title.setWeight(QFont::DemiBold);
  body.setPointSizeF(8.5);
  const QFontMetricsF titleMetrics(title), bodyMetrics(body);
  double wide = titleMetrics.horizontalAdvance(lines.first());
  for (const QString& line : lines.mid(1)) wide = std::max(wide, bodyMetrics.horizontalAdvance(line));
  const double tall = titleMetrics.height() + bodyMetrics.height() * (lines.size() - 1) + 16;
  const QRectF card(10, height() - tall - 10, wide + 24, tall);
  painter.setPen(QPen(LsaFaded(m_Palette.option, 150), 1));
  painter.setBrush(LsaFaded(m_Palette.gutterBackground, 238));
  painter.drawRoundedRect(card, 6, 6);
  double y = card.top() + 7;
  for (qsizetype i = 0; i < lines.size(); ++i) {
    painter.setFont(i ? body : title);
    painter.setPen(i ? m_Palette.text : m_Palette.option);
    const double step = i ? bodyMetrics.height() : titleMetrics.height() + 1;
    painter.drawText(QRectF(card.left() + 12, y, wide + 4, step), Qt::AlignLeft | Qt::AlignVCenter, lines[i]);
    y += step;
  }
}

void AdjustmentPlanView::wheelEvent(QWheelEvent* event) {
  if (event->angleDelta().y() == 0) return;
  ZoomAt(event->position(), event->angleDelta().y() / 120.0);
  event->accept();
}

void AdjustmentPlanView::mousePressEvent(QMouseEvent* event) {
  if (event->button() != Qt::MiddleButton && event->button() != Qt::LeftButton) return;
  m_Panning = true;
  m_Dragged = event->button() == Qt::MiddleButton;
  m_PressedAt = m_LastMouse = event->position().toPoint();
}

void AdjustmentPlanView::mouseMoveEvent(QMouseEvent* event) {
  const QPoint now = event->position().toPoint();
  if (m_Panning) {
    if (!m_Dragged && (now - m_PressedAt).manhattanLength() < 5) return;  // still a click
    if (!m_Dragged) m_LastMouse = m_PressedAt;
    m_Dragged = true;
    setCursor(Qt::ClosedHandCursor);
    PanBy(now - m_LastMouse);
    m_LastMouse = now;
    return;
  }
  setCursor(StationAt(now) || SegmentAt(now) ? Qt::PointingHandCursor : Qt::ArrowCursor);
  update();  // hover highlight
}

void AdjustmentPlanView::mouseReleaseEvent(QMouseEvent* event) {
  if (event->button() != Qt::MiddleButton && event->button() != Qt::LeftButton) return;
  const bool click = m_Panning && !m_Dragged;
  m_Panning = false;
  unsetCursor();
  if (!click) return;
  const QPoint at = event->position().toPoint();
  if (const Station* station = StationAt(at)) {
    if (stationClicked) stationClicked(station->id);
  } else if (const Segment* segment = SegmentAt(at)) {
    if (sightClicked) sightClicked(segment->fromId, segment->toId);
  }
}

void AdjustmentPlanView::mouseDoubleClickEvent(QMouseEvent* event) {
  if (event->button() == Qt::MiddleButton || event->button() == Qt::LeftButton) ZoomExtents();
}

void AdjustmentPlanView::leaveEvent(QEvent*) { update(); }

bool AdjustmentPlanView::event(QEvent* e) {
  if (e->type() == QEvent::ToolTip) {
    auto* help = static_cast<QHelpEvent*>(e);
    const QString text = TooltipAt(help->pos());
    if (text.isEmpty()) QToolTip::hideText(); else QToolTip::showText(help->globalPos(), text, this);
    return true;
  }
  return QWidget::event(e);
}

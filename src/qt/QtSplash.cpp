#include "QtSplash.hpp"
#include "QtTheme.hpp"
#include <GoSurvey/Core/AngleFormat.hpp>
#include <QColor>
#include <QFont>
#include <QFontMetrics>
#include <QLineF>
#include <QPainter>
#include <QPainterPath>
#include <QRectF>
#include <QPolygonF>
#include <algorithm>
#include <cmath>
#include <iterator>

namespace qtsplash {
namespace {
constexpr int kCardWidth = 800;
constexpr int kCardHeight = 450;
constexpr double kCardRadius = 14;
constexpr int kLeft = 48;
constexpr double kBarHeight = 4;
constexpr double kBarTop = kCardHeight - 40;

QColor Neutral(int step, int alpha = 255) {
  QColor color(QtNeutral(true, step));
  color.setAlpha(alpha);
  return color;
}

QFont SplashFont(int pixels, QFont::Weight weight = QFont::Normal) {
  QFont font("Segoe UI");
  font.setPixelSize(pixels);
  font.setWeight(weight);
  return font;
}

QPainterPath CardOutline(double inset = 0) {
  QPainterPath path;
  path.addRoundedRect(QRectF(0, 0, kCardWidth, kCardHeight).adjusted(inset, inset, -inset, -inset),
                      kCardRadius - inset, kCardRadius - inset);
  return path;
}

QPixmap ScaleBackdropSource(const QPixmap& source, int physW, int physH) {
  if (source.isNull()) {
    QPixmap card(physW, physH);
    card.fill(Neutral(1));
    return card;
  }
  QPixmap card =
      source.scaled(QSize(physW, physH), Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
  if (card.width() > physW || card.height() > physH) {
    const int x = (card.width() - physW) / 2;
    const int y = (card.height() - physH) / 2;
    card = card.copy(x, y, physW, physH);
  } else if (card.width() != physW || card.height() != physH) {
    card = card.scaled(physW, physH, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
  }
  return card;
}
}  // namespace

namespace {
constexpr int kPhaseCount = 7;
// The last phase is the update check; its start is where the bar holds while that check is pending.
constexpr double kCheckingPhaseStart = static_cast<double>(kPhaseCount - 1) / kPhaseCount;
}  // namespace

double ProgressAt(qint64 elapsedMs) {
  return std::clamp(static_cast<double>(elapsedMs) / kMinimumDisplayMs, 0.0, 1.0);
}

double ProgressAt(qint64 elapsedMs, bool updateCheckPending) {
  const double progress = ProgressAt(elapsedMs);
  return updateCheckPending ? std::min(progress, kCheckingPhaseStart) : progress;
}

QString PhaseLabelAt(qint64 elapsedMs) {
  static const QString kPhases[] = {
      QStringLiteral("Starting GoSurvey…"),         QStringLiteral("Gathering resources…"),
      QStringLiteral("Preparing workspace…"),       QStringLiteral("Setting up drawing tools…"),
      QStringLiteral("Loading your settings…"),     QStringLiteral("Almost ready…"),
      QStringLiteral("Checking for updates…")};
  static_assert(std::size(kPhases) == kPhaseCount);
  const int phase = std::min(static_cast<int>(ProgressAt(elapsedMs) * kPhaseCount), kPhaseCount - 1);
  return kPhases[phase];
}

namespace {
constexpr double kPi = 3.14159265358979323846;
/// Width of the artwork, whose own pixel positions the survey points below use.
constexpr double kArtworkWidth = 1672;
constexpr double kArtworkScale = kCardWidth / kArtworkWidth;

constexpr QPointF ArtworkPoint(double x, double y) { return QPointF(x * kArtworkScale, y * kArtworkScale); }

constexpr QPointF kStationFoot = ArtworkPoint(1500, 700);

// The instrument's sheet, as tools/gen_splash_station.py lays it out: cell n faces kFirstHeading + n * kHeadingStep.
constexpr double kFirstHeading = 170;
constexpr double kHeadingStep = 2;
constexpr int kHeadings = 80;
constexpr int kSheetColumns = 10;
constexpr double kCellWidth = 232;
constexpr double kCellHeight = 272;
constexpr QPointF kCellAxis = ArtworkPoint(116, 236);  // the turning axis at the bottom of the body, within a cell
constexpr QPointF kStationAxis = ArtworkPoint(1506, 637);  // where that lands on the artwork's tripod
constexpr QPointF kTelescope = ArtworkPoint(1506, 522);    // where the line of sight crosses the axis
constexpr double kLensReach = 60 * kArtworkScale;          // from there to the objective
constexpr double kForeshortening = 0.25882;                // sin of the sheet's 15 degree camera tilt

struct Shot {
  QPointF at;
  QPointF labelOffset = QPointF(12, -20);  // the readout's top left, clear of the lines that meet at the point
};
struct Lot {
  int first, count;  // its corners in kShots
  const char* name;
};
/// Boundary corners drawn in the artwork, in the order the station measures them.
constexpr Shot kShots[] = {
    {ArtworkPoint(1031, 708)},
    {ArtworkPoint(854, 587), QPointF(-106, 2)},
    {ArtworkPoint(805, 507), QPointF(-106, -14)},
    {ArtworkPoint(967, 457)},
    {ArtworkPoint(1031, 520), QPointF(12, -14)},
    {ArtworkPoint(858, 411), QPointF(10, -36)},
    {ArtworkPoint(724, 449), QPointF(-60, 12)},
    {ArtworkPoint(606, 362), QPointF(-60, -40)},
    {ArtworkPoint(858, 314), QPointF(12, -32)}};
constexpr Lot kLots[] = {{0, 5, "LOT 14"}, {5, 4, "LOT 15"}};
constexpr double kFeetPerUnit = 0.8;  // ground feet per card unit, which makes the lots an ordinary size

/// From the station to a card point on the ground, in card units as seen from above: x right, y away from the viewer.
QPointF PlanOffset(const QPointF& at) {
  return QPointF(at.x() - kTelescope.x(), (kTelescope.y() - at.y()) / kForeshortening);
}

/// Clockwise degrees from straight away from the viewer, which is the station's zero.
double HeadingTo(const QPointF& at) {
  const QPointF plan = PlanOffset(at);
  const double degrees = std::atan2(plan.x(), plan.y()) * 180 / kPi;
  return degrees < 0 ? degrees + 360 : degrees;
}

QString AngleText(double heading) {
  AngleDisplaySettings wholeSeconds;
  wholeSeconds.type = AngleDisplayType::DegMinSec;
  wholeSeconds.precision = 0;
  return "Hz: " + QString::fromStdString(FormatBearing(heading, wholeSeconds));
}

QString DistanceText(const QPointF& at) {
  const QPointF plan = PlanOffset(at);
  return QStringLiteral("Dist: %1").arg(std::hypot(plan.x(), plan.y()) * kFeetPerUnit, 0, 'f', 2);
}

QString AreaText(const Lot& lot) {
  double doubled = 0;
  for (int i = 0; i < lot.count; ++i) {
    const QPointF a = PlanOffset(kShots[lot.first + i].at);
    const QPointF b = PlanOffset(kShots[lot.first + (i + 1) % lot.count].at);
    doubled += a.x() * b.y() - b.x() * a.y();
  }
  constexpr double kSquareFeetPerAcre = 43560;
  return QStringLiteral("%1 ac").arg(std::abs(doubled) / 2 * kFeetPerUnit * kFeetPerUnit / kSquareFeetPerAcre, 0, 'f', 3);
}

/// Mesh corners in the artwork that glint now and then.
constexpr QPointF kGlints[] = {
    ArtworkPoint(1418, 180), ArtworkPoint(1580, 147), ArtworkPoint(1495, 297), ArtworkPoint(1550, 295),
    ArtworkPoint(1348, 325), ArtworkPoint(1257, 255), ArtworkPoint(715, 886),  ArtworkPoint(673, 781),
    ArtworkPoint(508, 900),  ArtworkPoint(737, 831),  ArtworkPoint(393, 851),  ArtworkPoint(1238, 765)};

// The loop's timeline, in seconds.
constexpr double kLoop = Scene::kLoopMs / 1000.0;
constexpr double kFirstShot = 0.45;
constexpr double kShotEvery = 0.6;
constexpr double kBeamTime = 0.2;
constexpr double kLineTime = 0.32;
constexpr double kTurnTime = 0.3;  // the station settles on a point just before its beam leaves
constexpr double kSettleTime = 0.02;
constexpr double kParkedHeading = 180;  // facing the viewer, where the loop starts and ends
constexpr double kParkStart = 6.2;
constexpr double kParkEnd = 7.7;
constexpr double kFadeStart = 7.1;
constexpr double kFadeEnd = 7.8;
constexpr double kStillAt = 7.08;  // the finished survey, once the last readout has gone

double Ramp(double value, double from, double to) {
  const double x = std::clamp((value - from) / (to - from), 0.0, 1.0);
  return x * x * (3 - 2 * x);
}

double ShotTime(int shot) { return kFirstShot + shot * kShotEvery; }

/// Where the station points at `time`: it stops on each point for its shot, then returns to where it began.
double HeadingAt(double time) {
  double heading = kParkedHeading;
  for (int i = 0; i < static_cast<int>(std::size(kShots)); ++i) {
    const double arrive = ShotTime(i) - kSettleTime;
    heading += (HeadingTo(kShots[i].at) - heading) * Ramp(time, arrive - kTurnTime, arrive);
  }
  return heading + (kParkedHeading - heading) * Ramp(time, kParkStart, kParkEnd);
}

/// The objective lens as the card shows it while the station faces `heading`.
QPointF LensAt(double heading) {
  const double angle = heading * kPi / 180;
  return kTelescope + QPointF(std::sin(angle), -std::cos(angle) * kForeshortening) * kLensReach;
}

bool FacesViewer(double heading) { return heading > 90 && heading < 270; }

QColor Amber(double opacity) {
  QColor color(QtAccentFor(true).strong);
  color.setAlphaF(static_cast<float>(std::clamp(opacity, 0.0, 1.0)));
  return color;
}

QPixmap TransparentCard(qreal dpr) {
  QPixmap card(qRound(kCardWidth * dpr), qRound(kCardHeight * dpr));
  card.setDevicePixelRatio(dpr);
  card.fill(Qt::transparent);
  return card;
}

/// Lights the artwork's linework inside a ring that grows from the station's foot, flattened to lie on the ground.
void DrawScanWave(QPainter& painter, const QPixmap& glow, qreal dpr, double phase, double strength) {
  if (phase <= 0 || phase >= 1) return;
  constexpr double kReach = 760;
  constexpr double kBand = 0.28;
  const double radius = kReach * (1 + kBand) * phase;
  QPixmap lit = TransparentCard(dpr);
  QPainter mask(&lit);
  mask.drawPixmap(0, 0, glow);
  mask.setCompositionMode(QPainter::CompositionMode_DestinationIn);
  QRadialGradient ring(QPointF(0, 0), radius);
  const double tail = std::clamp(1 - kReach * kBand / radius, 0.0, 0.94);
  const double opacity = strength * (1 - Ramp(phase, .6, 1));
  ring.setColorAt(0, Qt::transparent);
  ring.setColorAt(tail, Qt::transparent);
  ring.setColorAt(tail + (1 - tail) * .82, QColor::fromRgbF(1, 1, 1, static_cast<float>(opacity)));
  ring.setColorAt(1, Qt::transparent);
  mask.translate(kStationFoot);
  mask.scale(1, .55);
  mask.fillRect(QRectF(-2 * kReach, -2 * kReach, 4 * kReach, 4 * kReach), ring);
  mask.end();
  painter.setCompositionMode(QPainter::CompositionMode_Plus);
  painter.drawPixmap(0, 0, lit);
  painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
}

void DrawGlowLine(QPainter& painter, const QPointF& from, const QPointF& to, double opacity, double width) {
  painter.setPen(QPen(Amber(opacity * .22), width * 4.5, Qt::SolidLine, Qt::RoundCap));
  painter.drawLine(from, to);
  painter.setPen(QPen(Amber(opacity), width, Qt::SolidLine, Qt::RoundCap));
  painter.drawLine(from, to);
}

void DrawHalo(QPainter& painter, const QPointF& at, double radius, double opacity) {
  QRadialGradient halo(at, radius);
  halo.setColorAt(0, QColor::fromRgbF(1, .92f, .8f, static_cast<float>(std::clamp(opacity, 0.0, 1.0))));
  halo.setColorAt(.25, Amber(opacity * .7));
  halo.setColorAt(1, Amber(0));
  painter.setPen(Qt::NoPen);
  painter.setBrush(halo);
  painter.drawEllipse(at, radius, radius);
}

/// The beam leaves the lens, reaches the point, then fades before the station turns on.
void DrawBeam(QPainter& painter, double time) {
  for (int i = 0; i < static_cast<int>(std::size(kShots)); ++i) {
    const double since = time - ShotTime(i);
    const double beam = 1 - Ramp(since, kBeamTime + .01, kShotEvery - kTurnTime - kSettleTime);
    if (since <= 0 || beam <= 0) continue;
    const QPointF lens = LensAt(HeadingTo(kShots[i].at));
    const QPointF tip = lens + (kShots[i].at - lens) * Ramp(since, 0, kBeamTime);
    DrawGlowLine(painter, lens, tip, .85 * beam, .9);
    DrawHalo(painter, lens, 13, .9 * beam);
    DrawHalo(painter, tip, 7, beam);
  }
}

/// The angle and distance just measured, on a dark plate so they read over the artwork.
void DrawReadout(QPainter& painter, const Shot& shot, double opacity) {
  painter.setFont(SplashFont(11, QFont::DemiBold));
  const QString angle = AngleText(HeadingTo(shot.at));
  const QString distance = DistanceText(shot.at);
  const QFontMetricsF metrics(painter.font());
  constexpr double kLineHeight = 14;
  const QRectF plate(shot.at + shot.labelOffset,
                     QSizeF(std::max(metrics.horizontalAdvance(angle), metrics.horizontalAdvance(distance)) + 12,
                            2 * kLineHeight + 6));
  painter.setPen(Qt::NoPen);
  painter.setBrush(Neutral(1, qRound(205 * opacity)));
  painter.drawRoundedRect(plate, 4, 4);
  const QRectF line(plate.x() + 6, plate.y() + 3, plate.width() - 12, kLineHeight);
  painter.setPen(Neutral(20, qRound(255 * opacity)));
  painter.drawText(line, Qt::AlignLeft | Qt::AlignVCenter, angle);
  painter.drawText(line.translated(0, kLineHeight), Qt::AlignLeft | Qt::AlignVCenter, distance);
}

/// The survey itself: lots, boundary lines and measured points.
void DrawSurvey(QPainter& painter, double time, bool animated) {
  const double shown = 1 - Ramp(time, kFadeStart, kFadeEnd);
  const auto lotClosed = [](const Lot& lot) { return ShotTime(lot.first + lot.count - 1) + kBeamTime + 2 * kLineTime; };
  for (const Lot& lot : kLots) {
    QPolygonF corners;
    QPointF centre;
    for (int i = 0; i < lot.count; ++i) {
      corners << kShots[lot.first + i].at;
      centre += kShots[lot.first + i].at / lot.count;
    }
    const double closed = lotClosed(lot);
    const double filled = Ramp(time, closed - .1, closed + .4) * shown;
    if (filled > 0) {
      // A flash as the lot closes that settles to a tint.
      painter.setPen(Qt::NoPen);
      painter.setBrush(Amber(filled * (.13 + .22 * (1 - Ramp(time, closed + .1, closed + 1)))));
      painter.drawPolygon(corners);
    }
    for (int i = 0; i < lot.count; ++i) {
      const int from = lot.first + i;
      const bool closing = i + 1 == lot.count;
      const int to = closing ? lot.first : from + 1;
      const double start = ShotTime(closing ? from : to) + kBeamTime + (closing ? kLineTime : 0);
      const double drawn = Ramp(time, start, start + kLineTime);
      if (drawn > 0)
        DrawGlowLine(painter, kShots[from].at, kShots[from].at + (kShots[to].at - kShots[from].at) * drawn, .95 * shown, 1.3);
    }
    // A light runs round the closed boundary.
    const double lap = (time - closed - .2) / 1.5;
    if (animated && lap > 0 && lap < 1) {
      double length = 0;
      for (int i = 0; i < lot.count; ++i) length += QLineF(corners[i], corners[(i + 1) % lot.count]).length();
      double along = Ramp(lap, 0, 1) * length;
      for (int i = 0; i < lot.count; ++i) {
        const QLineF side(corners[i], corners[(i + 1) % lot.count]);
        if (along <= side.length()) {
          DrawHalo(painter, side.pointAt(along / side.length()), 9, std::min(1.0, 6 * lap * (1 - lap)) * shown);
          break;
        }
        along -= side.length();
      }
    }
    if (filled > 0) {
      painter.setPen(Neutral(20, qRound(235 * filled)));
      painter.setFont(SplashFont(10, QFont::DemiBold));
      painter.drawText(QRectF(centre.x() - 40, centre.y() - 13, 80, 13), Qt::AlignCenter, lot.name);
      painter.setPen(Amber(filled));
      painter.setFont(SplashFont(9));
      painter.drawText(QRectF(centre.x() - 40, centre.y() - 1, 80, 12), Qt::AlignCenter, AreaText(lot));
    }
  }
  for (int i = 0; i < static_cast<int>(std::size(kShots)); ++i) {
    const QPointF at = kShots[i].at;
    const double since = time - ShotTime(i);
    if (since <= 0) continue;
    const double hit = since - kBeamTime;
    if (hit <= 0) continue;
    for (const double delay : {0.0, .16}) {
      const double ping = (hit - delay) / .75;
      if (ping <= 0 || ping >= 1) continue;
      const double radius = 4 + 20 * (1 - (1 - ping) * (1 - ping));
      painter.setBrush(Qt::NoBrush);
      painter.setPen(QPen(Amber((1 - ping) * .9), 1.2));
      painter.drawEllipse(at, radius, radius * .62);
    }
    const double mark = Ramp(hit, 0, .15) * shown;
    painter.setPen(QPen(Amber(mark), 1));
    painter.setBrush(Qt::NoBrush);
    painter.drawEllipse(at, 5, 5);
    for (const QPointF& way : {QPointF(1, 0), QPointF(-1, 0), QPointF(0, 1), QPointF(0, -1)})
      painter.drawLine(at + way * 3.2, at + way * 8.5);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(255, 244, 226, qRound(255 * mark)));
    painter.drawEllipse(at, 1.8, 1.8);
  }
  for (int i = 0; i < static_cast<int>(std::size(kShots)); ++i) {
    const double hit = time - ShotTime(i) - kBeamTime;
    const double note = Ramp(hit, 0, .15) * (1 - Ramp(hit, 1.3, 1.6));
    if (note > 0) DrawReadout(painter, kShots[i], note);
  }
}
}  // namespace

Scene::Scene(const QPixmap& artwork, const QImage& glow, const QImage& station, const QString& version,
             qreal devicePixelRatio, bool animated)
    : m_Dpr(std::max<qreal>(1.0, devicePixelRatio)), m_Animated(animated) {
  const QSize pixels(qRound(kCardWidth * m_Dpr), qRound(kCardHeight * m_Dpr));
  m_Artwork = ScaleBackdropSource(artwork, pixels.width(), pixels.height());
  m_Artwork.setDevicePixelRatio(m_Dpr);
  if (!glow.isNull()) {
    QImage lit(pixels, QImage::Format_ARGB32);
    lit.fill(QColor(QtAccentFor(true).strong));
    lit.setAlphaChannel(glow.scaled(pixels, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                            .convertToFormat(QImage::Format_Grayscale8));
    m_Glow = QPixmap::fromImage(lit.convertToFormat(QImage::Format_ARGB32_Premultiplied));
    m_Glow.setDevicePixelRatio(m_Dpr);
  }

  if (!station.isNull()) {
    const QSizeF sheet(kSheetColumns * kCellWidth, kHeadings / kSheetColumns * kCellHeight);
    m_Station = station.convertToFormat(QImage::Format_ARGB32_Premultiplied)
                    .scaled((sheet * kArtworkScale * m_Dpr).toSize(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
  }

  // Keeps the text readable over the artwork.
  m_Shade = TransparentCard(m_Dpr);
  QPainter shade(&m_Shade);
  QLinearGradient side(0, 0, kCardWidth * .66, 0);
  side.setColorAt(0, Neutral(1, 245));
  side.setColorAt(.5, Neutral(1, 190));
  side.setColorAt(1, Neutral(1, 0));
  shade.fillRect(QRect(0, 0, kCardWidth, kCardHeight), side);
  QLinearGradient bottom(0, kCardHeight - 120, 0, kCardHeight);
  bottom.setColorAt(0, Neutral(1, 0));
  bottom.setColorAt(1, Neutral(1, 225));
  shade.fillRect(QRect(0, kCardHeight - 120, kCardWidth, 120), bottom);
  shade.end();

  m_Text = TransparentCard(m_Dpr);
  QPainter painter(&m_Text);
  painter.setRenderHints(QPainter::TextAntialiasing | QPainter::Antialiasing);
  constexpr int kWordmarkBaseline = 212;
  QFont wordmark = SplashFont(60, QFont::DemiBold);
  wordmark.setLetterSpacing(QFont::AbsoluteSpacing, -1.2);
  painter.setFont(wordmark);
  painter.setPen(QColor(QtAccentFor(true).strong));
  painter.drawText(kLeft - 3, kWordmarkBaseline, "Go");
  painter.setPen(Neutral(20));
  painter.drawText(kLeft - 3 + QFontMetrics(wordmark).horizontalAdvance("Go"), kWordmarkBaseline, "Survey");
  painter.setPen(Neutral(16));
  painter.setFont(SplashFont(19));
  painter.drawText(kLeft, kWordmarkBaseline + 36, "Tools for the Surveyor");
  painter.setPen(Neutral(13));
  painter.setFont(SplashFont(12));
  painter.drawText(kLeft, kWordmarkBaseline + 64, "Version " + version);
  painter.setPen(QPen(Neutral(8), 1));
  painter.setBrush(Qt::NoBrush);
  painter.drawPath(CardOutline(.5));
}

void Scene::DrawStation(QPainter& painter, double heading) const {
  if (m_Station.isNull()) return;
  const double cell = std::clamp((heading - kFirstHeading) / kHeadingStep, 0.0, kHeadings - 1.0);
  const int nearest = static_cast<int>(cell);
  const double w = static_cast<double>(m_Station.width()) / kSheetColumns;
  const double h = static_cast<double>(m_Station.height()) / (kHeadings / kSheetColumns);
  const QRectF target(kStationAxis - kCellAxis, QSizeF(kCellWidth, kCellHeight) * kArtworkScale);
  const auto draw = [&](int index, double opacity) {
    painter.setOpacity(opacity);
    painter.drawImage(target, m_Station, QRectF(index % kSheetColumns * w, index / kSheetColumns * h, w, h));
  };
  // Blending into the next cell keeps the turn smooth between the sheet's headings.
  draw(nearest, 1);
  if (nearest + 1 < kHeadings) draw(nearest + 1, cell - nearest);
  painter.setOpacity(1);
}

QPixmap Scene::Frame(qint64 elapsedMs, double progress, const QString& label) const {
  const double time = m_Animated ? std::fmod(elapsedMs / 1000.0, kLoop) : kStillAt;
  QPixmap scene = TransparentCard(m_Dpr);
  QPainter painter(&scene);
  painter.setRenderHints(QPainter::TextAntialiasing | QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
  // A slow push in and back out, anchored on the station.
  const double zoom = m_Animated ? 1 + .02 * (1 - std::cos(2 * kPi * time / kLoop)) : 1;
  painter.translate(kTelescope);
  painter.scale(zoom, zoom);
  painter.translate(-kTelescope);
  const QTransform push = painter.transform();
  painter.drawPixmap(0, 0, m_Artwork);
  if (m_Animated) {
    if (!m_Glow.isNull()) {
      DrawScanWave(painter, m_Glow, m_Dpr, (time - .1) / 2.6, .75);
      DrawScanWave(painter, m_Glow, m_Dpr, (time - 5.1) / 2.6, 1);
    }
    for (int i = 0; i < static_cast<int>(std::size(kGlints)); ++i) {
      const double wave = std::sin(2 * kPi * (time / kLoop * 2 + i * .37));
      if (wave > .55) DrawHalo(painter, kGlints[i], 8, (wave - .55) / .45 * .8);
    }
  }
  painter.resetTransform();
  painter.drawPixmap(0, 0, m_Shade);
  painter.setTransform(push);
  DrawSurvey(painter, time, m_Animated);
  // The lens is on the far side of the instrument when it faces away from the viewer.
  const double heading = m_Animated ? HeadingAt(time) : HeadingTo(std::end(kShots)[-1].at);
  const bool facesViewer = FacesViewer(heading);
  if (!facesViewer) DrawBeam(painter, time);
  DrawStation(painter, heading);
  if (facesViewer) DrawBeam(painter, time);
  painter.resetTransform();
  painter.drawPixmap(0, 0, m_Text);

  painter.setPen(Neutral(17));
  painter.setFont(SplashFont(13));
  painter.drawText(kLeft, static_cast<int>(kBarTop) - 13, label);
  painter.setPen(Qt::NoPen);
  const QRectF track(kLeft, kBarTop, kCardWidth - 2 * kLeft, kBarHeight);
  painter.setBrush(Neutral(7));
  painter.drawRoundedRect(track, kBarHeight / 2, kBarHeight / 2);
  const double filled = track.width() * std::clamp(progress, 0.0, 1.0);
  if (filled >= kBarHeight) {
    painter.setBrush(QColor(QtAccentFor(true).strong));
    painter.drawRoundedRect(QRectF(track.topLeft(), QSizeF(filled, kBarHeight)), kBarHeight / 2, kBarHeight / 2);
  }
  painter.end();

  // A textured fill, unlike a clip path, keeps the rounded corners smooth.
  QPixmap card = TransparentCard(m_Dpr);
  QPainter rounded(&card);
  rounded.setRenderHint(QPainter::Antialiasing);
  rounded.fillPath(CardOutline(), QBrush(scene));
  return card;
}

}  // namespace qtsplash

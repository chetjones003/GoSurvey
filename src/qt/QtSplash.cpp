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
#include <QtMath>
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

constexpr QPointF kScanCentre = ArtworkPoint(1500, 700);

// The instrument's sheet. tools/gen_splash_station.py reads these and kCorners from this file and renders the poses in the
// order the animation plays them, so rerun it after changing any of them.
constexpr int kFlopFrames = 20;  // from one shot to the next
constexpr int kSheetColumns = 14;
constexpr double kCellWidth = 184;
constexpr double kCellHeight = 256;
constexpr QPointF kCellAxis = ArtworkPoint(92, 228);  // the turning axis at the bottom of the body, within a cell
constexpr QPointF kStationAxis = ArtworkPoint(1506, 637);  // where that lands on the artwork's tripod
constexpr QPointF kTelescope = ArtworkPoint(1506, 522);    // where the line of sight crosses the axis
constexpr QPointF kStationFoot = ArtworkPoint(1506, 760);  // the ground mark, nearer the viewer than every point
constexpr double kLensReach = 62 * kArtworkScale;          // from the telescope's axis to the objective
constexpr double kCameraTiltSin = 0.25882;                 // the sheet is seen from 15 degrees above level
constexpr double kGroundForeshortening = 0.85;             // how much the artwork flattens the ground

struct Corner {
  QPointF at;
  QPointF labelOffset = QPointF(12, -20);  // the readout's top left, clear of the lines that meet at the point
};
/// The lot's corners, drawn in the artwork, in the order the station measures them.
constexpr Corner kCorners[] = {
    {ArtworkPoint(1031, 708)},
    {ArtworkPoint(854, 587), QPointF(-106, 2)},
    {ArtworkPoint(805, 507), QPointF(-106, -14)},
    {ArtworkPoint(967, 457), QPointF(10, -36)},
    {ArtworkPoint(1031, 520), QPointF(12, -14)}};
constexpr int kCornerCount = static_cast<int>(std::size(kCorners));
constexpr double kFeetPerUnit = 1.44;  // ground feet per card unit, which makes the lot an ordinary size

/// From the station to a card point on the ground, in card units as seen from above: x right, y away from the viewer.
QPointF PlanOffset(const QPointF& at) {
  return QPointF(at.x() - kStationFoot.x(), (kStationFoot.y() - at.y()) / kGroundForeshortening);
}

/// Clockwise degrees from straight away from the viewer, which is the station's zero.
double HeadingTo(const QPointF& at) {
  const QPointF plan = PlanOffset(at);
  const double degrees = std::atan2(plan.x(), plan.y()) * 180 / kPi;
  return degrees < 0 ? degrees + 360 : degrees;
}

/// Face 2 reads half a turn from face 1, and a few seconds and a hundredth away from it as a real pair does.
QString AngleText(int corner, bool face2) {
  double heading = HeadingTo(kCorners[corner].at);
  if (face2) heading = std::fmod(heading + 180 + (corner * 5 % 7 - 3) / 3600.0, 360);
  AngleDisplaySettings wholeSeconds;
  wholeSeconds.type = AngleDisplayType::DegMinSec;
  wholeSeconds.precision = 0;
  return "Hz: " + QString::fromStdString(FormatBearing(heading, wholeSeconds));
}

QString DistanceText(int corner, bool face2) {
  const QPointF plan = PlanOffset(kCorners[corner].at);
  const double feet = std::hypot(plan.x(), plan.y()) * kFeetPerUnit + (face2 ? (corner % 3 - 1) * .01 : 0);
  return QStringLiteral("Dist: %1").arg(feet, 0, 'f', 2);
}

QString AreaText() {
  double doubled = 0;
  for (int i = 0; i < kCornerCount; ++i) {
    const QPointF a = PlanOffset(kCorners[i].at);
    const QPointF b = PlanOffset(kCorners[(i + 1) % kCornerCount].at);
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
// Every corner is shot on face 1, then on face 2, with a flop between any two shots.
constexpr int kShotCount = 2 * kCornerCount;
constexpr double kFirstShot = 0.25;
constexpr double kShotEvery = 0.62;
constexpr double kBeamTime = 0.15;   // for the beam to reach the point
constexpr double kFlopTime = 0.4;
constexpr double kSettleTime = 0.02;  // the station is still for this long before each beam leaves
constexpr double kLineTime = 0.28;
constexpr double kReturnStart = 6.3;  // the flop back to the first corner
constexpr double kReturnEnd = 6.9;
constexpr double kFadeStart = 7.4;
constexpr double kFadeEnd = 7.85;
constexpr double kStillAt = 7.3;  // the finished survey

double Ramp(double value, double from, double to) {
  const double x = std::clamp((value - from) / (to - from), 0.0, 1.0);
  return x * x * (3 - 2 * x);
}

double ShotTime(int corner, bool face2) { return kFirstShot + (2 * corner + (face2 ? 1 : 0)) * kShotEvery; }
/// When the pair of shots at a corner is complete.
double MeasuredTime(int corner) { return ShotTime(corner, true) + kBeamTime; }

/// How many flops the station has made at `time`. A whole number is a rest on a shot: even on face 1, odd on face 2.
double FlopsAt(double time) {
  double flops = Ramp(time, kReturnStart, kReturnEnd);
  for (int i = 1; i < kShotCount; ++i) {
    const double arrive = kFirstShot + i * kShotEvery - kSettleTime;
    flops += Ramp(time, arrive - kFlopTime, arrive);
  }
  return flops;
}
constexpr int kStationFrames = kShotCount * kFlopFrames;
constexpr int kSheetRows = (kStationFrames + kSheetColumns - 1) / kSheetColumns;

/// The objective lens on the card while the barrel lies along the line to `at`.
QPointF LensAt(const QPointF& at) {
  const double heading = HeadingTo(at) * kPi / 180;
  const double slope = (kTelescope.y() - at.y()) / (at.x() - kTelescope.x());
  const double cameraCos = std::sqrt(1 - kCameraTiltSin * kCameraTiltSin);
  const double tilt = std::atan((slope * std::sin(heading) - std::cos(heading) * kCameraTiltSin) / cameraCos);
  const double across = std::sin(heading) * std::cos(tilt) * kLensReach;
  return kTelescope + QPointF(across, -across * slope);
}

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

/// Lights the artwork's linework inside a ring that grows from below the station, flattened to lie on the ground.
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
  mask.translate(kScanCentre);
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

/// The beam leaves the lens, reaches the point, then fades before the station flops.
void DrawBeam(QPainter& painter, double time) {
  for (int i = 0; i < kShotCount; ++i) {
    const double since = time - ShotTime(i / 2, i % 2 == 1);
    const double beam = 1 - Ramp(since, kBeamTime, kShotEvery - kFlopTime - kSettleTime);
    if (since <= 0 || beam <= 0) continue;
    const QPointF at = kCorners[i / 2].at;
    const QPointF lens = LensAt(at);
    const QPointF tip = lens + (at - lens) * Ramp(since, 0, kBeamTime);
    DrawGlowLine(painter, lens, tip, .85 * beam, .9);
    DrawHalo(painter, lens, 13, .9 * beam);
    DrawHalo(painter, tip, 7, beam);
  }
}

/// The angle and distance just measured, on a dark plate so they read over the artwork.
void DrawReadout(QPainter& painter, int corner, bool face2, double opacity) {
  QFont font = SplashFont(11, QFont::DemiBold);
  font.setFeature("tnum", 1);  // digits of equal width, so the two faces line up
  painter.setFont(font);
  const QString angle = AngleText(corner, face2);
  const QString distance = DistanceText(corner, face2);
  const QFontMetricsF metrics(painter.font());
  constexpr double kLineHeight = 14;
  const QRectF plate(kCorners[corner].at + kCorners[corner].labelOffset,
                     QSizeF(std::max(metrics.horizontalAdvance(angle), metrics.horizontalAdvance(distance)) + 12,
                            2 * kLineHeight + 6));
  painter.setPen(Qt::NoPen);
  painter.setBrush(Neutral(1, qRound(205 * opacity)));
  painter.drawRoundedRect(plate, 6, 6);
  const QRectF line(plate.x() + 6, plate.y() + 3, plate.width() - 12, kLineHeight);
  painter.setPen(Neutral(20, qRound(255 * opacity)));
  painter.drawText(line, Qt::AlignLeft | Qt::AlignVCenter, angle);
  painter.drawText(line.translated(0, kLineHeight), Qt::AlignLeft | Qt::AlignVCenter, distance);
}

/// The survey itself: the lot, its boundary lines and the measured points.
void DrawSurvey(QPainter& painter, double time, bool animated) {
  const double shown = 1 - Ramp(time, kFadeStart, kFadeEnd);
  QPolygonF corners;
  QPointF centre;
  for (const Corner& corner : kCorners) {
    corners << corner.at;
    centre += corner.at / kCornerCount;
  }
  const double closed = MeasuredTime(kCornerCount - 1) + 2 * kLineTime;
  const double filled = Ramp(time, closed - .1, closed + .3) * shown;
  if (filled > 0) {
    // A flash as the lot closes that settles to a tint.
    painter.setPen(Qt::NoPen);
    painter.setBrush(Amber(filled * (.13 + .22 * (1 - Ramp(time, closed + .1, closed + .7)))));
    painter.drawPolygon(corners);
  }
  for (int from = 0; from < kCornerCount; ++from) {
    const bool closing = from + 1 == kCornerCount;
    const int to = closing ? 0 : from + 1;
    const double start = MeasuredTime(closing ? from : to) + (closing ? kLineTime : 0);
    const double drawn = Ramp(time, start, start + kLineTime);
    if (drawn > 0) DrawGlowLine(painter, corners[from], corners[from] + (corners[to] - corners[from]) * drawn, .95 * shown, 1.3);
  }
  // A light runs round the closed boundary.
  const double lap = (time - closed) / 1.1;
  if (animated && lap > 0 && lap < 1) {
    double length = 0;
    for (int i = 0; i < kCornerCount; ++i) length += QLineF(corners[i], corners[(i + 1) % kCornerCount]).length();
    double along = Ramp(lap, 0, 1) * length;
    for (int i = 0; i < kCornerCount; ++i) {
      const QLineF side(corners[i], corners[(i + 1) % kCornerCount]);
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
    painter.drawText(QRectF(centre.x() - 40, centre.y() - 13, 80, 13), Qt::AlignCenter, "LOT 14");
    painter.setPen(Amber(filled));
    painter.setFont(SplashFont(10));
    painter.drawText(QRectF(centre.x() - 40, centre.y() - 1, 80, 12), Qt::AlignCenter, AreaText());
  }
  for (int i = 0; i < kCornerCount; ++i) {
    const QPointF at = corners[i];
    const double hit = time - ShotTime(i, false) - kBeamTime;
    const double checked = time - MeasuredTime(i);
    if (hit <= 0) continue;
    for (const double sinceHit : {hit, checked}) {
      const double ping = sinceHit / .75;
      if (!animated || ping <= 0 || ping >= 1) continue;
      const double radius = 4 + 20 * (1 - (1 - ping) * (1 - ping));
      painter.setBrush(Qt::NoBrush);
      painter.setPen(QPen(Amber((1 - ping) * .9), 1.2));
      painter.drawEllipse(at, radius, radius * .62);
    }
    const double mark = Ramp(hit, 0, .15) * shown;
    painter.setPen(QPen(Amber(mark), 1));
    painter.setBrush(Qt::NoBrush);
    painter.drawEllipse(at, 5, 5);
    if (checked > 0) painter.drawEllipse(at, 7.5, 7.5);  // the second ring: measured on both faces
    for (const QPointF& way : {QPointF(1, 0), QPointF(-1, 0), QPointF(0, 1), QPointF(0, -1)})
      painter.drawLine(at + way * 3.2, at + way * 8.5);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(255, 244, 226, qRound(255 * mark)));
    painter.drawEllipse(at, 1.8, 1.8);
    if (!animated) continue;
    // Face 2's readout takes the place of face 1's.
    if (checked <= 0) DrawReadout(painter, i, false, Ramp(hit, 0, .1));
    else if (checked < 1.2) DrawReadout(painter, i, true, 1 - Ramp(checked, 1, 1.2));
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

  // A sheet of any other size was made for other poses than these.
  const QSizeF sheet(kSheetColumns * kCellWidth, kSheetRows * kCellHeight);
  if (station.size() == sheet.toSize()) {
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

void Scene::DrawStation(QPainter& painter, double frame) const {
  if (m_Station.isNull()) return;
  const int whole = static_cast<int>(frame);
  const double w = static_cast<double>(m_Station.width()) / kSheetColumns;
  const double h = static_cast<double>(m_Station.height()) / kSheetRows;
  QImage pose(qCeil(w), qCeil(h), QImage::Format_ARGB32_Premultiplied);
  pose.fill(Qt::transparent);
  QPainter blend(&pose);
  blend.setRenderHint(QPainter::SmoothPixmapTransform);
  // In Source mode an opacity mixes the image with what is there, transparency included, so neighbouring poses blend
  // without leaving an outline behind or letting the background through.
  blend.setCompositionMode(QPainter::CompositionMode_Source);
  const auto mix = [&](int index, double weight) {
    index %= kStationFrames;  // the last flop ends on the first cell
    blend.setOpacity(weight);
    blend.drawImage(QRectF(pose.rect()), m_Station, QRectF(index % kSheetColumns * w, index / kSheetColumns * h, w, h));
  };
  mix(whole, 1);
  if (frame > whole) mix(whole + 1, frame - whole);
  blend.end();
  painter.drawImage(QRectF(kStationAxis - kCellAxis, QSizeF(kCellWidth, kCellHeight) * kArtworkScale), pose);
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
  // Every point is beyond the station, so its body hides the near end of the beam.
  if (m_Animated) DrawBeam(painter, time);
  // Animations off: the station rests on the last corner it shot.
  const double flops = m_Animated ? FlopsAt(time) : kShotCount - 1;
  DrawStation(painter, flops * kFlopFrames);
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

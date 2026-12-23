#pragma once
#include <QImage>
#include <QPixmap>
#include <QString>

class QPainter;

// REQ-093 / issue #1028: the Qt startup splash. The progress bar and phase label are cosmetic
// (they report elapsed time, never real startup work) and run for a fixed minimum display time,
// counted from the moment the main window has been built.
namespace qtsplash {

constexpr int kMinimumDisplayMs = 8000;

// Fraction 0..1 of the minimum display time that has passed.
double ProgressAt(qint64 elapsedMs);

// Issue #1201: the final phase is "Checking for updates…". While the startup update check is still
// pending, the bar holds at the point where that phase begins instead of filling to 100%.
double ProgressAt(qint64 elapsedMs, bool updateCheckPending);

// Neutral phase label for the elapsed time; the display time is split evenly across the phases.
QString PhaseLabelAt(qint64 elapsedMs);

/// The animated splash card. A total station turns to the artwork's boundary points one after another and measures them,
/// the lines and lots between them fill in, and scan waves light the artwork's linework. The animation loops every
/// kLoopMs without a jump and starts on the plain artwork. The corners outside the rounded card are transparent, so the
/// splash window needs Qt::WA_TranslucentBackground.
class Scene {
 public:
  /// `glow` is a grey mask of the artwork's linework (qt-splash-glow.png). `station` holds the instrument at every
  /// heading (qt-splash-station.png, from tools/gen_splash_station.py). `devicePixelRatio` keeps the card sharp on HiDPI
  /// displays. With `animated` off (Windows "animation effects" disabled) the finished survey is shown still.
  Scene(const QPixmap& artwork, const QImage& glow, const QImage& station, const QString& version,
        qreal devicePixelRatio, bool animated);

  /// The card at `elapsedMs` with the phase label and a progress bar filled to `progress` (clamped to 0..1).
  QPixmap Frame(qint64 elapsedMs, double progress, const QString& label) const;

  static constexpr int kLoopMs = 8000;

 private:
  void DrawStation(QPainter& painter, double heading) const;

  qreal m_Dpr;
  bool m_Animated;
  QPixmap m_Artwork;  // card sized
  QPixmap m_Glow;     // amber linework, card sized
  QImage m_Station;   // the instrument's headings, at card scale
  QPixmap m_Shade;    // darkens the text side and the bottom
  QPixmap m_Text;     // wordmark, version and card outline
};

}  // namespace qtsplash

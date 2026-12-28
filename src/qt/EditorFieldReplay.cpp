// Dockable Field Day Replay timeline panel (issue #1869).
#include "EditorViewport.hpp"
#include "EditorWindow.hpp"
#include "QtTheme.hpp"

#include <GoSurvey/Survey/FieldReplay.hpp>

#include <QCheckBox>
#include <QComboBox>
#include <QDockWidget>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTimer>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>

namespace gs_replay = GoSurvey::Survey;

namespace {

QString ReplayUtf8(const std::string& s) {
  return QString::fromUtf8(s.c_str());
}

// Custom painted timeline scrubber with gap bands, setup markers, and out-of-sequence ticks.
class FieldReplayTimelineBar final : public QWidget {
public:
  explicit FieldReplayTimelineBar(QWidget* parent = nullptr) : QWidget(parent) {
    setObjectName("fieldReplayTimelineBar");
    setMinimumHeight(52);
    setMaximumHeight(58);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
  }

  std::function<void(int)> onScrubShot;

  void SetTimeline(const gs_replay::FieldReplayTimeline* tl, int currentIndex) {
    m_Timeline = tl;
    m_CurrentIndex = currentIndex;
    update();
  }

protected:
  void paintEvent(QPaintEvent*) override {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const bool dark = palette().color(QPalette::Window).lightness() < 128;
    const QRectF track = TrackRect();

    // Base track pill
    p.setPen(QPen(dark ? QColor("#334155") : QColor("#cbd5e1"), 1.0));
    p.setBrush(dark ? QColor("#1e293b") : QColor("#e2e8f0"));
    p.drawRoundedRect(track, 4.0, 4.0);

    if (!m_Timeline || m_Timeline->shots.empty()) {
      QFont f = font();
      f.setPixelSize(11);
      p.setFont(f);
      p.setPen(dark ? QColor("#94a3b8") : QColor("#64748b"));
      p.drawText(rect(), Qt::AlignCenter, QStringLiteral("No survey points in this filter"));
      return;
    }

    const auto& tl = *m_Timeline;
    const auto xForFrac = [&](double frac) {
      return track.left() + std::clamp(frac, 0.0, 1.0) * track.width();
    };

    // 1. Gap bands (lunch / breaks / setup moves >= 15 min)
    for (const auto& gap : tl.gaps) {
      const double x0 = xForFrac(gap.startFraction);
      const double x1 = xForFrac(gap.endFraction);
      const double w = std::max(5.0, x1 - x0);
      const double left = std::min(x0, track.right() - w);
      const QRectF band(left, track.top() - 2.0, w, track.height() + 4.0);
      const QColor fill = gap.isSetupMove
                              ? (dark ? QColor(168, 85, 247, 115) : QColor(147, 51, 234, 75))
                              : (dark ? QColor(245, 158, 11, 125) : QColor(217, 119, 6, 85));
      const QColor edge = gap.isSetupMove ? QColor("#c084fc") : QColor("#f59e0b");
      p.setPen(QPen(edge, 1.0));
      p.setBrush(fill);
      p.drawRoundedRect(band, 2.5, 2.5);
    }

    // 2. Filled progress up to current shot
    const int cur = std::clamp(m_CurrentIndex, 0, static_cast<int>(tl.shots.size()) - 1);
    const double curX = xForFrac(tl.shots[static_cast<std::size_t>(cur)].timelineFraction);
    if (curX > track.left() + 1.0) {
      const QRectF prog(track.left(), track.top(), curX - track.left(), track.height());
      p.setPen(Qt::NoPen);
      p.setBrush(dark ? QColor(56, 189, 248, 150) : QColor(2, 132, 199, 150));
      p.drawRoundedRect(prog, 4.0, 4.0);
    }

    // 3. Setup-change labels above the track
    QFont tagFont = font();
    tagFont.setPixelSize(9);
    tagFont.setWeight(QFont::DemiBold);
    p.setFont(tagFont);
    double lastLabelRight = -1e9;
    for (const auto& s : tl.setups) {
      if (s.firstShotIndex < 0 || s.setupNumber <= 0) continue;
      const double sx = xForFrac(s.startFraction);
      p.setPen(QPen(dark ? QColor("#94a3b8") : QColor("#475569"), 1.0));
      p.drawLine(QPointF(sx, track.top() - 6.0), QPointF(sx, track.top()));
      const QString tag = QStringLiteral("S%1").arg(s.setupNumber);
      if (sx - 10.0 > lastLabelRight + 2.0) {
        p.drawText(QRectF(sx - 10.0, 1.0, 26.0, 13.0), Qt::AlignLeft | Qt::AlignVCenter, tag);
        lastLabelRight = sx + 14.0;
      }
    }

    // 4. Individual shot ticks (highlight out-of-sequence point IDs in coral/amber)
    for (std::size_t i = 0; i < tl.shots.size(); ++i) {
      const auto& sh = tl.shots[i];
      const double sx = xForFrac(sh.timelineFraction);
      const bool reached = static_cast<int>(i) <= cur;
      if (sh.isOutOfSequence) {
        p.setPen(QPen(QColor("#fb7185"), 2.0));
        p.drawLine(QPointF(sx, track.top() - 3.5), QPointF(sx, track.bottom() + 3.5));
      } else if (tl.shots.size() <= 400) {
        p.setPen(QPen(reached ? (dark ? QColor("#e0f2fe") : QColor("#0369a1"))
                              : (dark ? QColor("#64748b") : QColor("#94a3b8")),
                      1.0));
        p.drawLine(QPointF(sx, track.top() + 1.5), QPointF(sx, track.bottom() - 1.5));
      }
    }

    // 5. Draggable playhead thumb
    p.setPen(QPen(dark ? QColor("#0f172a") : QColor("#ffffff"), 2.0));
    p.setBrush(QColor("#facc15"));
    p.drawEllipse(QPointF(curX, track.center().y()), 6.5, 6.5);

    // 6. Bottom clock / sequence labels
    QFont clockFont = font();
    clockFont.setPixelSize(10);
    p.setFont(clockFont);
    p.setPen(dark ? QColor("#cbd5e1") : QColor("#334155"));
    const QRectF foot(track.left(), track.bottom() + 4.0, track.width(), 16.0);
    const auto& curShot = tl.shots[static_cast<std::size_t>(cur)];
    if (tl.hasRealTimestamps) {
      const QString leftTxt = ReplayUtf8(gs_replay::FormatReplayClock(tl.startTimestampIso));
      const QString rightTxt = ReplayUtf8(gs_replay::FormatReplayClock(tl.endTimestampIso));
      const QString midTxt =
          curShot.hasTimestamp
              ? QStringLiteral("%1  (%2 / %3)")
                    .arg(ReplayUtf8(gs_replay::FormatReplayClock(curShot.timestampIso)))
                    .arg(cur + 1)
                    .arg(tl.shots.size())
              : QStringLiteral("Untimestamped  (%1 / %2)").arg(cur + 1).arg(tl.shots.size());
      p.drawText(foot, Qt::AlignLeft | Qt::AlignVCenter, leftTxt);
      p.drawText(foot, Qt::AlignCenter, midTxt);
      p.drawText(foot, Qt::AlignRight | Qt::AlignVCenter, rightTxt);
    } else {
      p.drawText(foot, Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("Shot 1"));
      p.drawText(foot, Qt::AlignCenter,
                 QStringLiteral("Shot %1 / %2  (capture order)").arg(cur + 1).arg(tl.shots.size()));
      p.drawText(foot, Qt::AlignRight | Qt::AlignVCenter,
                 QStringLiteral("Shot %1").arg(tl.shots.size()));
    }
  }

  void mousePressEvent(QMouseEvent* event) override {
    if (event->button() == Qt::LeftButton) {
      m_Dragging = true;
      ScrubAtX(event->position().x());
      event->accept();
      return;
    }
    QWidget::mousePressEvent(event);
  }

  void mouseMoveEvent(QMouseEvent* event) override {
    if (m_Dragging) {
      ScrubAtX(event->position().x());
      event->accept();
      return;
    }
    UpdateHoverTooltip(event->position(), event->globalPosition().toPoint());
    QWidget::mouseMoveEvent(event);
  }

  void mouseReleaseEvent(QMouseEvent* event) override {
    if (event->button() == Qt::LeftButton && m_Dragging) {
      m_Dragging = false;
      event->accept();
      return;
    }
    QWidget::mouseReleaseEvent(event);
  }

private:
  QRectF TrackRect() const {
    return QRectF(12.0, 18.0, std::max(40.0, static_cast<double>(width()) - 24.0), 10.0);
  }

  void ScrubAtX(double px) {
    if (!m_Timeline || m_Timeline->shots.empty() || !onScrubShot) return;
    const QRectF track = TrackRect();
    const double frac = std::clamp((px - track.left()) / std::max(1.0, track.width()), 0.0, 1.0);
    const int idx = gs_replay::FindFieldReplayShotAtFraction(*m_Timeline, frac);
    if (idx >= 0) onScrubShot(idx);
  }

  void UpdateHoverTooltip(const QPointF& localPos, const QPoint& globalPos) {
    if (!m_Timeline || m_Timeline->shots.empty()) {
      QToolTip::hideText();
      return;
    }
    const QRectF track = TrackRect();
    const double frac = std::clamp((localPos.x() - track.left()) / std::max(1.0, track.width()), 0.0, 1.0);
    // Check gap bands first so hovering a lunch/setup break explains it immediately.
    for (const auto& gap : m_Timeline->gaps) {
      const double pad = 4.0 / std::max(1.0, track.width());
      if (frac >= gap.startFraction - pad && frac <= gap.endFraction + pad) {
        const QString tip = QStringLiteral("%1\n%2 \u2192 %3")
                                .arg(ReplayUtf8(gap.label), ReplayUtf8(gap.startClock), ReplayUtf8(gap.endClock));
        QToolTip::showText(globalPos, tip, this);
        return;
      }
    }
    const int idx = gs_replay::FindFieldReplayShotAtFraction(*m_Timeline, frac);
    if (idx >= 0 && static_cast<std::size_t>(idx) < m_Timeline->shots.size()) {
      const auto& sh = m_Timeline->shots[static_cast<std::size_t>(idx)];
      QString tip = QStringLiteral("Pt %1").arg(sh.pointId);
      if (!sh.rawCode.empty()) tip += QStringLiteral(" \u00B7 %1").arg(ReplayUtf8(sh.rawCode));
      if (sh.hasTimestamp) tip += QStringLiteral("\n%1").arg(ReplayUtf8(sh.timestampIso));
      if (!sh.setupLabel.empty()) tip += QStringLiteral("\n%1").arg(ReplayUtf8(sh.setupLabel));
      if (sh.isOutOfSequence) tip += QStringLiteral("\nOut-of-sequence point number");
      QToolTip::showText(globalPos, tip, this);
    }
  }

  const gs_replay::FieldReplayTimeline* m_Timeline = nullptr;
  int m_CurrentIndex = 0;
  bool m_Dragging = false;
};

struct FieldReplayDockController final : public QObject {
  AppCommandState& state;
  EditorViewport* viewport = nullptr;
  QDockWidget* dock = nullptr;

  FieldReplayTimelineBar* scrubber = nullptr;
  QPushButton* btnFirst = nullptr;
  QPushButton* btnPrev = nullptr;
  QPushButton* btnPlay = nullptr;
  QPushButton* btnNext = nullptr;
  QPushButton* btnLast = nullptr;
  QComboBox* speedCombo = nullptr;
  QComboBox* setupCombo = nullptr;
  QCheckBox* trailCheck = nullptr;
  QCheckBox* ghostCheck = nullptr;
  QCheckBox* followCheck = nullptr;
  QPushButton* oosBtn = nullptr;
  QLabel* statusLabel = nullptr;
  QLabel* shotDetailLabel = nullptr;

  QTimer* playTimer = nullptr;
  gs_replay::FieldReplayTimeline timeline;
  int currentShotIndex = 0;
  int setupFilter = -1;
  bool playing = false;
  double shotsPerSecond = 2.0;
  bool followShot = false;
  std::size_t lastPointCount = 0;
  std::uint32_t lastDrawingUid = 0;
  std::int64_t lastGpuRevision = -1;

  FieldReplayDockController(AppCommandState& st, EditorViewport* vp, QDockWidget* d)
      : QObject(d), state(st), viewport(vp), dock(d) {
    playTimer = new QTimer(this);
    playTimer->setTimerType(Qt::PreciseTimer);
    connect(playTimer, &QTimer::timeout, this, [this] { StepForwardDuringPlayback(); });
  }

  std::uint32_t ActiveDrawingUid() const {
    if (state.activeDrawingIdx >= 0 &&
        static_cast<std::size_t>(state.activeDrawingIdx) < state.drawingTabs.size()) {
      return state.drawingTabs[static_cast<std::size_t>(state.activeDrawingIdx)].uid;
    }
    return 0;
  }

  void SetPlaying(bool on) {
    if (timeline.shots.size() <= 1) on = false;
    playing = on;
    if (playing) {
      if (currentShotIndex >= static_cast<int>(timeline.shots.size()) - 1) {
        currentShotIndex = 0;
        ApplyCurrentShotToState();
      }
      const int ms = std::clamp(static_cast<int>(std::llround(1000.0 / std::max(0.25, shotsPerSecond))), 30, 4000);
      playTimer->start(ms);
    } else {
      playTimer->stop();
    }
    if (btnPlay) {
      btnPlay->setText(playing ? QStringLiteral("Pause") : QStringLiteral("Play"));
    }
  }

  void StepForwardDuringPlayback() {
    if (!playing || timeline.shots.empty()) {
      SetPlaying(false);
      return;
    }
    if (currentShotIndex + 1 >= static_cast<int>(timeline.shots.size())) {
      SetPlaying(false);
      return;
    }
    ++currentShotIndex;
    ApplyCurrentShotToState();
  }

  void JumpToShot(int idx, bool pauseIfPlaying) {
    if (timeline.shots.empty()) return;
    if (pauseIfPlaying && playing) SetPlaying(false);
    currentShotIndex = std::clamp(idx, 0, static_cast<int>(timeline.shots.size()) - 1);
    ApplyCurrentShotToState();
  }

  void JumpToNextOutOfSequence() {
    if (timeline.outOfSequenceShotIndices.empty()) return;
    if (playing) SetPlaying(false);
    for (int idx : timeline.outOfSequenceShotIndices) {
      if (idx > currentShotIndex) {
        JumpToShot(idx, true);
        return;
      }
    }
    JumpToShot(timeline.outOfSequenceShotIndices.front(), true);
  }

  void RebuildTimeline(bool preservePointId) {
    const int prevPointId =
        (preservePointId && currentShotIndex >= 0 &&
         static_cast<std::size_t>(currentShotIndex) < timeline.shots.size())
            ? timeline.shots[static_cast<std::size_t>(currentShotIndex)].pointId
            : 0;

    gs_replay::FieldReplayOptions opts;
    opts.gapThresholdSeconds = 900;  // 15 minutes
    opts.setupFilter = setupFilter;
    const auto* rawBook = state.drawing.fieldToFinish.rawObservations.empty()
                              ? nullptr
                              : &state.drawing.fieldToFinish.rawObservations;
    timeline = gs_replay::BuildFieldReplayTimeline(state.drawing.surveyPoints, rawBook, opts);
    lastPointCount = state.drawing.surveyPoints.size();
    lastDrawingUid = ActiveDrawingUid();
    lastGpuRevision = state.cadGpuRevision;

    // Sync setup filter dropdown
    if (setupCombo) {
      const QSignalBlocker blk(setupCombo);
      setupCombo->clear();
      setupCombo->addItem(
          QStringLiteral("All Setups (%1)").arg(timeline.totalDrawingPoints), -1);
      int selectIdx = 0;
      for (const auto& s : timeline.setups) {
        setupCombo->addItem(
            QStringLiteral("%1 (%2)").arg(ReplayUtf8(s.label)).arg(s.shotCount), s.setupNumber);
        if (s.setupNumber == setupFilter) selectIdx = setupCombo->count() - 1;
      }
      setupCombo->setCurrentIndex(selectIdx);
      if (selectIdx == 0 && setupFilter != -1) {
        setupFilter = -1;
        opts.setupFilter = -1;
        timeline = gs_replay::BuildFieldReplayTimeline(state.drawing.surveyPoints, rawBook, opts);
      }
    }

    if (timeline.shots.empty()) {
      currentShotIndex = -1;
      SetPlaying(false);
    } else {
      int restored = (prevPointId > 0) ? gs_replay::FindFieldReplayShotByPointId(timeline, prevPointId) : -1;
      if (restored >= 0) {
        currentShotIndex = restored;
      } else {
        currentShotIndex = std::clamp(currentShotIndex, 0, static_cast<int>(timeline.shots.size()) - 1);
      }
    }

    if (oosBtn) {
      if (timeline.outOfSequenceCount > 0) {
        oosBtn->setVisible(true);
        oosBtn->setText(QStringLiteral("%1 out-of-seq \u25B8").arg(timeline.outOfSequenceCount));
      } else {
        oosBtn->setVisible(false);
      }
    }

    ApplyCurrentShotToState();
  }

  void ApplyCurrentShotToState() {
    auto& r = state.fieldReplay;
    r.active = (dock && dock->isVisible());
    r.setupFilter = setupFilter;
    r.showTrail = trailCheck ? trailCheck->isChecked() : true;
    r.ghostFutureShots = ghostCheck ? ghostCheck->isChecked() : false;
    r.visiblePointIds.clear();
    r.filteredAllPointIds.clear();
    r.trail.clear();
    r.currentPointId = 0;
    r.currentShotIndex = currentShotIndex;
    r.hudTitle.clear();
    r.hudSubtitle.clear();

    if (r.active && !timeline.shots.empty() && currentShotIndex >= 0) {
      const int cur = std::clamp(currentShotIndex, 0, static_cast<int>(timeline.shots.size()) - 1);
      r.filteredAllPointIds.reserve(timeline.shots.size());
      for (const auto& sh : timeline.shots) {
        r.filteredAllPointIds.insert(sh.pointId);
      }
      r.visiblePointIds.reserve(static_cast<std::size_t>(cur + 1));
      r.trail.reserve(static_cast<std::size_t>(cur + 1));
      for (int i = 0; i <= cur; ++i) {
        const auto& sh = timeline.shots[static_cast<std::size_t>(i)];
        r.visiblePointIds.insert(sh.pointId);
        r.trail.push_back({sh.easting, sh.northing, sh.elevation, sh.pointId, sh.startsNewSegment,
                           sh.isGapAfterPrev, sh.isSetupChangeAfterPrev});
      }
      const auto& curShot = timeline.shots[static_cast<std::size_t>(cur)];
      r.currentPointId = curShot.pointId;

      std::string title = "Pt " + std::to_string(curShot.pointId);
      if (!curShot.rawCode.empty()) title += " \xC2\xB7 " + curShot.rawCode;
      if (curShot.hasTimestamp) title += " \xC2\xB7 " + gs_replay::FormatReplayClock(curShot.timestampIso);
      r.hudTitle = std::move(title);

      std::string sub = "Shot " + std::to_string(cur + 1) + " / " + std::to_string(timeline.shots.size());
      if (!curShot.setupLabel.empty()) sub += " \xC2\xB7 " + curShot.setupLabel;
      if (curShot.isGapAfterPrev) sub += " \xC2\xB7 +" + gs_replay::FormatReplayDuration(curShot.deltaPrevSeconds) + " gap";
      if (curShot.isOutOfSequence) sub += " \xC2\xB7 OUT-OF-SEQ";
      r.hudSubtitle = std::move(sub);

      if (followShot && viewport) {
        const Camera cam = CadViewCamera(state);
        float sx = 0, sy = 0;
        cam.WorldToScreen(curShot.easting, curShot.northing, curShot.elevation,
                          viewport->width(), viewport->height(), &sx, &sy);
        const double marginX = viewport->width() * 0.14;
        const double marginY = viewport->height() * 0.14;
        if (!std::isfinite(sx) || !std::isfinite(sy) ||
            sx < marginX || sx > viewport->width() - marginX ||
            sy < marginY || sy > viewport->height() - marginY) {
          state.viewportPanX = curShot.easting;
          state.viewportPanY = curShot.northing;
          state.viewportPanZ = curShot.elevation;
        }
      }
    }

    ++r.revision;
    UpdateLabels();
    if (scrubber) scrubber->SetTimeline(&timeline, currentShotIndex);
    if (viewport) viewport->update();
  }

  void UpdateLabels() {
    if (!statusLabel || !shotDetailLabel) return;
    if (timeline.shots.empty()) {
      statusLabel->setText(QStringLiteral("No survey points to replay."));
      shotDetailLabel->setText(QStringLiteral("Import an RW5, JobXML, or CSV point file to play back the field day."));
      return;
    }
    const int cur = std::clamp(currentShotIndex, 0, static_cast<int>(timeline.shots.size()) - 1);
    const auto& sh = timeline.shots[static_cast<std::size_t>(cur)];

    QString summary;
    if (timeline.hasRealTimestamps) {
      summary = QStringLiteral("%1 shots  \u00B7  Span %2  \u00B7  %3 gap%4")
                    .arg(timeline.shots.size())
                    .arg(ReplayUtf8(gs_replay::FormatReplayDuration(timeline.totalSpanSeconds)))
                    .arg(timeline.gaps.size())
                    .arg(timeline.gaps.size() == 1 ? "" : "s");
    } else {
      summary = QStringLiteral("%1 shots  \u00B7  No timestamps (replaying in capture order)")
                    .arg(timeline.shots.size());
    }
    statusLabel->setText(summary);

    QString detail = QStringLiteral("<b>Pt %1</b>").arg(sh.pointId);
    if (!sh.rawCode.empty()) detail += QStringLiteral("  %1").arg(ReplayUtf8(sh.rawCode).toHtmlEscaped());
    detail += QStringLiteral("  \u00B7  Z %1").arg(QString::number(sh.elevation, 'f', 2));
    if (sh.hasTimestamp) {
      detail += QStringLiteral("  \u00B7  %1").arg(ReplayUtf8(sh.timestampIso));
    } else if (sh.shotOrder > 0) {
      detail += QStringLiteral("  \u00B7  Seq #%1").arg(sh.shotOrder);
    }
    if (!sh.setupLabel.empty()) {
      detail += QStringLiteral("  \u00B7  %1").arg(ReplayUtf8(sh.setupLabel).toHtmlEscaped());
    }
    if (sh.isGapAfterPrev) {
      detail += QStringLiteral("  \u00B7  <span style=\"color:#f59e0b;\">+%1 gap</span>")
                    .arg(ReplayUtf8(gs_replay::FormatReplayDuration(sh.deltaPrevSeconds)));
    }
    if (sh.isOutOfSequence) {
      detail += QStringLiteral("  \u00B7  <span style=\"color:#fb7185;\">Out-of-sequence ID</span>");
    }
    shotDetailLabel->setText(detail);
  }

  void HandleSync() {
    if (!dock || !dock->isVisible()) return;
    const bool drawingChanged = (lastDrawingUid != ActiveDrawingUid()) ||
                                (lastPointCount != state.drawing.surveyPoints.size()) ||
                                (lastGpuRevision != state.cadGpuRevision);
    if (drawingChanged) {
      RebuildTimeline(/*preservePointId=*/true);
    }
    if (state.fieldReplay.pendingJumpToPointId > 0) {
      const int targetId = state.fieldReplay.pendingJumpToPointId;
      state.fieldReplay.pendingJumpToPointId = 0;
      int idx = gs_replay::FindFieldReplayShotByPointId(timeline, targetId);
      if (idx < 0 && setupFilter != -1) {
        setupFilter = -1;
        RebuildTimeline(/*preservePointId=*/false);
        idx = gs_replay::FindFieldReplayShotByPointId(timeline, targetId);
      }
      if (idx >= 0) {
        JumpToShot(idx, /*pauseIfPlaying=*/true);
      }
    }
  }

  void Deactivate() {
    SetPlaying(false);
    auto& r = state.fieldReplay;
    r.active = false;
    r.visiblePointIds.clear();
    r.filteredAllPointIds.clear();
    r.trail.clear();
    r.currentPointId = 0;
    r.currentShotIndex = -1;
    r.pendingJumpToPointId = 0;
    r.hudTitle.clear();
    r.hudSubtitle.clear();
    ++r.revision;
    if (viewport) viewport->update();
  }
};

}  // namespace

void EditorWindow::ShowFieldReplayDock() {
  auto* dock = findChild<QDockWidget*>("fieldReplayDock");
  if (dock) {
    dock->show();
    dock->raise();
    if (auto* ctrl = static_cast<FieldReplayDockController*>(dock->findChild<QObject*>("fieldReplayController"))) {
      ctrl->RebuildTimeline(/*preservePointId=*/true);
    }
    return;
  }

  dock = new QDockWidget(QStringLiteral("Field Day Replay"), this);
  dock->setObjectName("fieldReplayDock");
  dock->setAllowedAreas(Qt::BottomDockWidgetArea | Qt::TopDockWidgetArea |
                        Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);

  auto* ctrl = new FieldReplayDockController(m_State, m_Viewport, dock);
  ctrl->setObjectName("fieldReplayController");

  auto* panel = new QWidget(dock);
  panel->setObjectName("fieldReplayPanel");
  const bool dark = palette().color(QPalette::Window).lightness() < 128;
  const QString warnFg = dark ? QStringLiteral("#fda4af") : QStringLiteral("#be123c");
  const QString warnBg = dark ? QStringLiteral("rgba(251, 113, 133, 42)") : QStringLiteral("rgba(190, 18, 60, 22)");
  panel->setStyleSheet(QtApplyTheme(QStringLiteral(R"(
    QWidget#fieldReplayPanel { background:@n2/2@; color:@n18@; }
    QPushButton[frTransport="true"] {
      background:@n4/2@; border:1px solid @n6/4@; border-radius:4px;
      padding:3px 9px; color:@n19@; font-weight:600; min-height:24px;
    }
    QPushButton[frTransport="true"]:hover { background:@n5/3@; }
    QPushButton[frPrimary="true"] {
      background:#0284c7; border:1px solid #38bdf8; border-radius:4px;
      padding:3px 14px; color:#ffffff; font-weight:600; min-height:24px;
    }
    QPushButton[frPrimary="true"]:hover { background:#0369a1; }
    QPushButton[frWarn="true"] {
      background:%1; border:1px solid rgba(251, 113, 133, 150);
      border-radius:10px; padding:2px 9px; color:%2; font-size:11px; font-weight:600;
    }
    QLabel[frMuted="true"] { color:@n12@; font-size:11px; }
  )").arg(warnBg, warnFg), dark));

  auto* root = new QVBoxLayout(panel);
  root->setContentsMargins(10, 6, 10, 6);
  root->setSpacing(4);

  // Row 1: Transport controls + speed + setup filter + toggles + out-of-seq badge
  auto* topRow = new QHBoxLayout();
  topRow->setSpacing(6);

  ctrl->btnFirst = new QPushButton(QStringLiteral("|<"), panel);
  ctrl->btnFirst->setObjectName("fieldReplayFirst");
  ctrl->btnFirst->setProperty("frTransport", true);
  ctrl->btnFirst->setToolTip(QStringLiteral("First shot"));

  ctrl->btnPrev = new QPushButton(QStringLiteral("<"), panel);
  ctrl->btnPrev->setObjectName("fieldReplayPrev");
  ctrl->btnPrev->setProperty("frTransport", true);
  ctrl->btnPrev->setToolTip(QStringLiteral("Previous shot"));

  ctrl->btnPlay = new QPushButton(QStringLiteral("Play"), panel);
  ctrl->btnPlay->setObjectName("fieldReplayPlay");
  ctrl->btnPlay->setProperty("frPrimary", true);
  ctrl->btnPlay->setToolTip(QStringLiteral("Play / Pause field day timeline"));

  ctrl->btnNext = new QPushButton(QStringLiteral(">"), panel);
  ctrl->btnNext->setObjectName("fieldReplayNext");
  ctrl->btnNext->setProperty("frTransport", true);
  ctrl->btnNext->setToolTip(QStringLiteral("Next shot"));

  ctrl->btnLast = new QPushButton(QStringLiteral(">|"), panel);
  ctrl->btnLast->setObjectName("fieldReplayLast");
  ctrl->btnLast->setProperty("frTransport", true);
  ctrl->btnLast->setToolTip(QStringLiteral("Last shot"));

  auto* speedLabel = new QLabel(QStringLiteral("Speed:"), panel);
  speedLabel->setProperty("frMuted", true);
  ctrl->speedCombo = new QComboBox(panel);
  ctrl->speedCombo->setObjectName("fieldReplaySpeed");
  ctrl->speedCombo->addItem(QStringLiteral("0.5 / s"), 0.5);
  ctrl->speedCombo->addItem(QStringLiteral("1 / s"), 1.0);
  ctrl->speedCombo->addItem(QStringLiteral("2 / s"), 2.0);
  ctrl->speedCombo->addItem(QStringLiteral("5 / s"), 5.0);
  ctrl->speedCombo->addItem(QStringLiteral("10 / s"), 10.0);
  ctrl->speedCombo->addItem(QStringLiteral("25 / s"), 25.0);
  ctrl->speedCombo->setCurrentIndex(2);

  auto* setupLabel = new QLabel(QStringLiteral("Setup:"), panel);
  setupLabel->setProperty("frMuted", true);
  ctrl->setupCombo = new QComboBox(panel);
  ctrl->setupCombo->setObjectName("fieldReplaySetupFilter");
  ctrl->setupCombo->setMinimumWidth(140);

  ctrl->trailCheck = new QCheckBox(QStringLiteral("Trail"), panel);
  ctrl->trailCheck->setObjectName("fieldReplayTrailCheck");
  ctrl->trailCheck->setChecked(true);

  ctrl->ghostCheck = new QCheckBox(QStringLiteral("Ghost future"), panel);
  ctrl->ghostCheck->setObjectName("fieldReplayGhostCheck");
  ctrl->ghostCheck->setChecked(false);

  ctrl->followCheck = new QCheckBox(QStringLiteral("Follow"), panel);
  ctrl->followCheck->setObjectName("fieldReplayFollowCheck");
  ctrl->followCheck->setChecked(false);
  ctrl->followCheck->setToolTip(QStringLiteral("Pan the view automatically when the current shot moves off-screen"));

  ctrl->oosBtn = new QPushButton(panel);
  ctrl->oosBtn->setObjectName("fieldReplayOutOfSeq");
  ctrl->oosBtn->setProperty("frWarn", true);
  ctrl->oosBtn->setVisible(false);
  ctrl->oosBtn->setToolTip(QStringLiteral("Jump to the next out-of-sequence point number"));

  topRow->addWidget(ctrl->btnFirst);
  topRow->addWidget(ctrl->btnPrev);
  topRow->addWidget(ctrl->btnPlay);
  topRow->addWidget(ctrl->btnNext);
  topRow->addWidget(ctrl->btnLast);
  topRow->addSpacing(6);
  topRow->addWidget(speedLabel);
  topRow->addWidget(ctrl->speedCombo);
  topRow->addSpacing(6);
  topRow->addWidget(setupLabel);
  topRow->addWidget(ctrl->setupCombo);
  topRow->addSpacing(6);
  topRow->addWidget(ctrl->trailCheck);
  topRow->addWidget(ctrl->ghostCheck);
  topRow->addWidget(ctrl->followCheck);
  topRow->addStretch(1);
  topRow->addWidget(ctrl->oosBtn);
  root->addLayout(topRow);

  // Row 2: Timeline scrubber with gap bands & setup ticks
  ctrl->scrubber = new FieldReplayTimelineBar(panel);
  ctrl->scrubber->onScrubShot = [ctrl](int shotIdx) {
    ctrl->JumpToShot(shotIdx, /*pauseIfPlaying=*/true);
  };
  root->addWidget(ctrl->scrubber);

  // Row 3: Shot readout + summary
  auto* infoRow = new QHBoxLayout();
  infoRow->setSpacing(10);
  ctrl->shotDetailLabel = new QLabel(panel);
  ctrl->shotDetailLabel->setObjectName("fieldReplayShotDetail");
  ctrl->shotDetailLabel->setTextFormat(Qt::RichText);
  ctrl->statusLabel = new QLabel(panel);
  ctrl->statusLabel->setObjectName("fieldReplaySummary");
  ctrl->statusLabel->setProperty("frMuted", true);
  infoRow->addWidget(ctrl->shotDetailLabel, 1);
  infoRow->addWidget(ctrl->statusLabel);
  root->addLayout(infoRow);

  dock->setWidget(panel);
  addDockWidget(Qt::BottomDockWidgetArea, dock);
  dock->show();
  dock->raise();

  QObject::connect(ctrl->btnFirst, &QPushButton::clicked, ctrl, [ctrl] { ctrl->JumpToShot(0, true); });
  QObject::connect(ctrl->btnPrev, &QPushButton::clicked, ctrl, [ctrl] { ctrl->JumpToShot(ctrl->currentShotIndex - 1, true); });
  QObject::connect(ctrl->btnPlay, &QPushButton::clicked, ctrl, [ctrl] { ctrl->SetPlaying(!ctrl->playing); });
  QObject::connect(ctrl->btnNext, &QPushButton::clicked, ctrl, [ctrl] { ctrl->JumpToShot(ctrl->currentShotIndex + 1, true); });
  QObject::connect(ctrl->btnLast, &QPushButton::clicked, ctrl, [ctrl] {
    ctrl->JumpToShot(static_cast<int>(ctrl->timeline.shots.size()) - 1, true);
  });
  QObject::connect(ctrl->speedCombo, qOverload<int>(&QComboBox::currentIndexChanged), ctrl, [ctrl](int) {
    ctrl->shotsPerSecond = ctrl->speedCombo->currentData().toDouble();
    if (ctrl->playing) ctrl->SetPlaying(true);
  });
  QObject::connect(ctrl->setupCombo, qOverload<int>(&QComboBox::currentIndexChanged), ctrl, [ctrl](int) {
    ctrl->setupFilter = ctrl->setupCombo->currentData().toInt();
    ctrl->RebuildTimeline(/*preservePointId=*/false);
  });
  QObject::connect(ctrl->trailCheck, &QCheckBox::toggled, ctrl, [ctrl](bool) { ctrl->ApplyCurrentShotToState(); });
  QObject::connect(ctrl->ghostCheck, &QCheckBox::toggled, ctrl, [ctrl](bool) { ctrl->ApplyCurrentShotToState(); });
  QObject::connect(ctrl->followCheck, &QCheckBox::toggled, ctrl, [ctrl](bool on) { ctrl->followShot = on; });
  QObject::connect(ctrl->oosBtn, &QPushButton::clicked, ctrl, [ctrl] { ctrl->JumpToNextOutOfSequence(); });
  QObject::connect(dock, &QDockWidget::visibilityChanged, ctrl, [ctrl](bool visible) {
    if (visible) {
      ctrl->RebuildTimeline(/*preservePointId=*/true);
    } else {
      ctrl->Deactivate();
    }
  });

  ctrl->RebuildTimeline(/*preservePointId=*/false);
}

void EditorWindow::SyncFieldReplayDock() {
  auto* dock = findChild<QDockWidget*>("fieldReplayDock");
  if (!dock) return;
  if (auto* ctrl = static_cast<FieldReplayDockController*>(dock->findChild<QObject*>("fieldReplayController"))) {
    ctrl->HandleSync();
  }
}

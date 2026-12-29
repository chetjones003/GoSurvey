// Live surveyor-first canvas jig & HUD overlay for active Transparent Commands ('BD, 'AD, 'SS,
// 'ZD, 'DD, 'SO, 'PN, 'PO, 'SE, 'GR, 'BI, 'DI, 'BDX). Split from EditorViewport.cpp.

#include <GL/glew.h>  // before Qt's OpenGL headers
#include "EditorViewport.hpp"
#include "EditorWindow.hpp"
#include "EditorChrome.hpp"
#include "EditorCalcDialog.hpp"

#include <GoSurvey/Survey/TransparentMath.hpp>

#include <QApplication>
#include <QDir>
#include <QFont>
#include <QFontMetrics>
#include <QLineEdit>
#include <QListView>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>

#include <algorithm>
#include <cmath>

namespace {

constexpr double kPi = 3.14159265358979323846;

bool LocalToScreen(const Camera& cam, const ray3d::Vec3& localPt, int w, int h, QPointF* out) {
  double sx = 0.0, sy = 0.0;
  cam.WorldToScreen(localPt.x, localPt.y, localPt.z, w, h, &sx, &sy);
  if (!std::isfinite(sx) || !std::isfinite(sy)) return false;
  *out = QPointF(sx, sy);
  return true;
}

void PaintCalloutBox(QPainter& p, const QPointF& anchor, const QString& line1, const QString& line2,
                     int viewW, int viewH) {
  if (line1.isEmpty() && line2.isEmpty()) return;
  QFont f("Consolas");
  f.setStyleHint(QFont::Monospace);
  f.setPixelSize(11);
  f.setWeight(QFont::DemiBold);
  p.setFont(f);
  const QFontMetrics fm(f);
  const int tw = std::max(fm.horizontalAdvance(line1), fm.horizontalAdvance(line2));
  const int boxW = tw + 16;
  const int boxH = line2.isEmpty() ? 24 : 38;
  double bx = anchor.x() + 14.0;
  double by = anchor.y() - boxH - 8.0;
  if (bx + boxW > viewW - 10) bx = anchor.x() - boxW - 14.0;
  if (by < 10.0) by = anchor.y() + 14.0;
  bx = std::clamp(bx, 8.0, static_cast<double>(std::max(8, viewW - boxW - 8)));
  by = std::clamp(by, 8.0, static_cast<double>(std::max(8, viewH - boxH - 8)));

  const QRectF box(bx, by, boxW, boxH);
  p.setPen(QPen(QColor(242, 155, 68, 175), 1.0));
  p.setBrush(QColor(20, 23, 28, 230));
  p.drawRoundedRect(box, 5.0, 5.0);

  p.setPen(QColor("#f29b44"));
  p.drawText(QRectF(bx + 8, by + 3, boxW - 16, 16), Qt::AlignLeft | Qt::AlignVCenter, line1);
  if (!line2.isEmpty()) {
    p.setPen(QColor("#e2e8f0"));
    p.drawText(QRectF(bx + 8, by + 19, boxW - 16, 15), Qt::AlignLeft | Qt::AlignVCenter, line2);
  }
}

void PaintClosureHud(QPainter& p, const stepengine::TransparentPreview& prev, int viewW) {
  if (!prev.hasClosure) return;
  QFont f("Consolas");
  f.setStyleHint(QFont::Monospace);
  f.setPixelSize(11);
  f.setWeight(QFont::DemiBold);
  p.setFont(f);
  const QString txt = QString("Segs %1  |  To POB %2  |  Perim %3")
                          .arg(prev.segmentCount)
                          .arg(prev.closureDist, 0, 'f', 2)
                          .arg(prev.perimeter, 0, 'f', 2);
  const QFontMetrics fm(f);
  const int boxW = fm.horizontalAdvance(txt) + 20;
  const int boxH = 26;
  // Place cleanly to the left of the top-right ViewCube/nav strip.
  const QRectF box(std::max(12, viewW - boxW - 96), 12, boxW, boxH);
  p.setPen(QPen(QColor(127, 209, 160, 120), 1.0));
  p.setBrush(QColor(20, 24, 30, 225));
  p.drawRoundedRect(box, 6.0, 6.0);
  p.setPen(QColor("#7fd1a0"));
  p.drawText(box, Qt::AlignCenter, txt);
}

}  // namespace

void EditorViewport::SetTransparentLiveText(const QString& text) {
  if (m_TransparentLiveText == text) return;
  m_TransparentLiveText = text;
  if (m_State.transparentSession) update();
}

void EditorViewport::PaintTransparentOverlay(QPainter& painter) {
  if (!m_State.transparentSession) return;
  const double curLx = m_State.uiCursorWorldX - m_State.drawing.worldDocumentOriginX;
  const double curLy = m_State.uiCursorWorldY - m_State.drawing.worldDocumentOriginY;
  const stepengine::TransparentPreview prev = stepengine::BuildTransparentPreview(
      m_State, m_TransparentLiveText.toUtf8().toStdString(), curLx, curLy);
  if (!prev.active) return;

  const Camera cam = CadViewCamera(m_State);
  const int w = width();
  const int h = height();
  const QColor amber("#f29b44");
  const QColor cyan("#8fd3ff");
  const QColor green("#7fd1a0");

  painter.save();
  painter.setRenderHint(QPainter::Antialiasing, true);

  QPointF occScr{};
  const bool hasOccScr = prev.hasOccupied && LocalToScreen(cam, prev.occupiedLocal, w, h, &occScr);

  // 1. Live Compass Rose ('BD / 'ZD)
  if (prev.showCompass && hasOccScr) {
    constexpr qreal R = 64.0;
    const QRectF circle(occScr.x() - R, occScr.y() - R, R * 2.0, R * 2.0);
    if (prev.activeQuadrant >= 1 && prev.activeQuadrant <= 4) {
      // Qt angles: 0 deg = East (3 o'clock), positive CCW, in 1/16ths of a degree.
      int startDeg = 0;
      if (prev.activeQuadrant == 1) startDeg = 0;         // NE: 0..90
      else if (prev.activeQuadrant == 2) startDeg = 270;  // SE: 270..360
      else if (prev.activeQuadrant == 3) startDeg = 180;  // SW: 180..270
      else if (prev.activeQuadrant == 4) startDeg = 90;   // NW: 90..180
      painter.setPen(QPen(QColor(242, 155, 68, 130), 1.0));
      painter.setBrush(QColor(242, 155, 68, 36));
      painter.drawPie(circle, startDeg * 16, 90 * 16);
    }
    painter.setPen(QPen(QColor(255, 255, 255, 42), 1.0, Qt::DashLine));
    painter.setBrush(Qt::NoBrush);
    painter.drawEllipse(circle);
    painter.setPen(QPen(QColor(255, 255, 255, 60), 1.0));
    painter.drawLine(QPointF(occScr.x() - R - 10, occScr.y()), QPointF(occScr.x() + R + 10, occScr.y()));
    painter.drawLine(QPointF(occScr.x(), occScr.y() - R - 10), QPointF(occScr.x(), occScr.y() + R + 10));

    QFont f("Segoe UI");
    f.setPixelSize(10);
    f.setWeight(QFont::Bold);
    painter.setFont(f);
    painter.setPen(amber);
    painter.drawText(QRectF(occScr.x() - 10, occScr.y() - R - 24, 20, 14), Qt::AlignCenter, "N");
    painter.setPen(QColor(180, 190, 205, 160));
    painter.drawText(QRectF(occScr.x() + R + 11, occScr.y() - 7, 16, 14), Qt::AlignCenter, "E");
    painter.drawText(QRectF(occScr.x() - 10, occScr.y() + R + 10, 20, 14), Qt::AlignCenter, "S");
    painter.drawText(QRectF(occScr.x() - R - 27, occScr.y() - 7, 16, 14), Qt::AlignCenter, "W");
  }

  // 2. Backsight Ray & Turned Angle Protractor Arc ('AD / 'SS / 'DD)
  if (prev.showBacksight && hasOccScr) {
    QPointF bsScr{};
    if (LocalToScreen(cam, prev.backsightLocal, w, h, &bsScr)) {
      painter.setPen(QPen(cyan, 1.6, Qt::DashLine));
      painter.drawLine(occScr, bsScr);
      painter.setPen(QPen(cyan, 1.8));
      painter.setBrush(QColor(20, 23, 28));
      painter.drawEllipse(bsScr, 4.5, 4.5);

      if (prev.showTurnedArc) {
        constexpr qreal R = 56.0;
        const double bsScreenAngleRad = std::atan2(-(bsScr.y() - occScr.y()), bsScr.x() - occScr.x());
        const double bsDegQt = bsScreenAngleRad * 180.0 / kPi;
        const double sweepDegQt = prev.turnedRight ? -prev.turnedAngleDeg : prev.turnedAngleDeg;
        const QRectF arcRect(occScr.x() - R, occScr.y() - R, R * 2.0, R * 2.0);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(242, 155, 68, 30));
        painter.drawPie(arcRect, qRound(bsDegQt * 16.0), qRound(sweepDegQt * 16.0));
        painter.setPen(QPen(amber, 2.2));
        painter.setBrush(Qt::NoBrush);
        painter.drawArc(arcRect, qRound(bsDegQt * 16.0), qRound(sweepDegQt * 16.0));
      }
    }
  }

  // 3. Alignment Station/Offset Perpendicular Rail ('SO)
  if (prev.showStationRail && prev.hasTarget) {
    QPointF clScr{}, tgtScr{};
    if (LocalToScreen(cam, prev.stationCenterLocal, w, h, &clScr) &&
        LocalToScreen(cam, prev.targetLocal, w, h, &tgtScr)) {
      painter.setPen(QPen(amber, 2.0, Qt::DashLine));
      painter.drawLine(clScr, tgtScr);
      painter.setPen(Qt::NoPen);
      painter.setBrush(cyan);
      painter.drawEllipse(clScr, 4.5, 4.5);
    }
  }

  // 4. Target Foresight Ray & Ghost Point
  if (prev.hasTarget) {
    QPointF tgtScr{};
    if (LocalToScreen(cam, prev.targetLocal, w, h, &tgtScr)) {
      if (hasOccScr) {
        painter.setPen(QPen(amber, 2.0, Qt::DashLine));
        painter.drawLine(occScr, tgtScr);
        painter.setPen(QPen(QColor(20, 23, 28), 1.5));
        painter.setBrush(amber);
        painter.drawEllipse(occScr, 4.5, 4.5);
      }
      if (prev.hasClosure) {
        QPointF pobScr{};
        if (LocalToScreen(cam, prev.pobLocal, w, h, &pobScr)) {
          painter.setPen(QPen(QColor(127, 209, 160, 110), 1.2, Qt::DotLine));
          painter.drawLine(tgtScr, pobScr);
        }
      }
      painter.setPen(QPen(amber, 2.0));
      painter.setBrush(QColor(242, 155, 68, 60));
      painter.drawEllipse(tgtScr, 5.5, 5.5);

      PaintCalloutBox(painter, tgtScr, QString::fromUtf8(prev.calloutLine1.c_str()),
                      QString::fromUtf8(prev.calloutLine2.c_str()), w, h);
    }
  }

  // Secondary solution ghost ('DI / 'BDX)
  if (prev.hasAltTarget) {
    QPointF altScr{};
    if (LocalToScreen(cam, prev.altTargetLocal, w, h, &altScr)) {
      painter.setPen(QPen(cyan, 1.5, Qt::DashLine));
      painter.setBrush(QColor(143, 211, 255, 35));
      painter.drawEllipse(altScr, 5.0, 5.0);
    }
  }

  // 5. Point-Chain Ghost Preview ('PN)
  if (!prev.chainLocal.empty()) {
    QPolygonF poly;
    poly.reserve(static_cast<int>(prev.chainLocal.size()));
    for (const ray3d::Vec3& pt : prev.chainLocal) {
      QPointF s{};
      if (LocalToScreen(cam, pt, w, h, &s)) poly.append(s);
    }
    if (poly.size() >= 2) {
      painter.setPen(QPen(amber, 2.2, Qt::DashLine));
      painter.setBrush(Qt::NoBrush);
      painter.drawPolyline(poly);
    }
    QFont f("Consolas");
    f.setPixelSize(10);
    f.setWeight(QFont::DemiBold);
    painter.setFont(f);
    for (int i = 0; i < poly.size(); ++i) {
      painter.setPen(QPen(QColor(20, 23, 28), 1.4));
      painter.setBrush(amber);
      painter.drawEllipse(poly[i], 4.5, 4.5);
      if (i < static_cast<int>(prev.chainLabels.size()) && !prev.chainLabels[static_cast<std::size_t>(i)].empty()) {
        painter.setPen(QColor("#f7be7d"));
        painter.drawText(poly[i] + QPointF(7, -6), QString::fromUtf8(prev.chainLabels[static_cast<std::size_t>(i)].c_str()));
      }
    }
  }

  // 6. Closure HUD Pill
  PaintClosureHud(painter, prev, w);

  painter.restore();
}

bool EditorWindow::RunTransparentTourCapture(const QString& outDir) {
  QDir().mkpath(outDir);
  if (m_State.drawingTabs.size() < 2) CreateDrawingFromTemplate();
  SwitchDrawing(1);
  if (m_State.activeDrawingIdx != 1) return false;

  auto pump = [&](int ms = 120) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) {
      QApplication::processEvents(QEventLoop::AllEvents, 20);
      if (m_Viewport) m_Viewport->repaint();
    }
  };

  auto saveShot = [&](const QString& filename) {
    pump(180);
    QPixmap shot = grab();
    QPainter p(&shot);
    if (m_Viewport) {
      const QImage fb = m_Viewport->grabFramebuffer();
      const QPoint vpPos = m_Viewport->mapTo(this, QPoint(0, 0));
      p.drawImage(QRect(vpPos, m_Viewport->size()), fb);
      if (m_CommandBar && m_CommandBar->isVisible()) {
        const QPixmap bar = m_CommandBar->grab();
        const QPoint barPos = m_CommandBar->mapTo(this, QPoint(0, 0));
        p.drawPixmap(barPos, bar);
      }
    }
    if (m_CommandSuggestions && m_CommandSuggestions->isVisible()) {
      const QPixmap pop = m_CommandSuggestions->grab();
      const QPoint pos = mapFromGlobal(m_CommandSuggestions->mapToGlobal(QPoint(0, 0)));
      p.drawPixmap(pos, pop);
    }
    shot.save(QDir(outDir).filePath(filename));
  };

  auto frameRect = [&](double cx, double cy, double halfH) {
    const double aspect = static_cast<double>(std::max(1, m_Viewport->width())) /
                          static_cast<double>(std::max(1, m_Viewport->height()));
    const double halfW = halfH * aspect;
    Submit("ZOOM");
    Submit("W");
    Submit(QString("%1,%2").arg(cx - halfW, 0, 'f', 2).arg(cy - halfH, 0, 'f', 2));
    Submit(QString("%1,%2").arg(cx + halfW, 0, 'f', 2).arg(cy + halfH, 0, 'f', 2));
    pump(120);
  };

  // Seed realistic COGO survey points & a curved alignment
  auto addPt = [&](int id, double e, double n, double z, const char* desc) {
    SurveyPoint p;
    p.id = id;
    p.easting = e;
    p.northing = n;
    p.elevation = z;
    p.rawDescription = desc;
    p.description = desc;
    m_State.drawing.surveyPoints.push_back(p);
  };
  addPt(101, 40.0, 20.0, 810.40, "EP");
  addPt(102, 115.0, 48.0, 811.85, "EP");
  addPt(103, 195.0, 74.0, 813.10, "EP");
  addPt(104, 280.0, 88.0, 814.25, "EP");
  addPt(105, 365.0, 102.0, 815.60, "EP");
  addPt(106, 440.0, 78.0, 816.80, "EP");
  addPt(204, 165.0, 12.0, 809.90, "TREE");
  addPt(205, 320.0, 35.0, 812.10, "FENCE");

  alignment::Alignment al;
  al.name = "Main St CL";
  al.AppendTangent({20.0, 180.0}, 1.35, 220.0);
  al.AppendCurve(180.0, 140.0, false);
  al.AppendTangent(140.0);
  m_State.drawing.alignments.push_back(al);
  BumpCadGpuCache(m_State);
  m_Viewport->InvalidateGeometry();
  Refresh();
  pump(250);

  // Regression test for real `'` keypress during LINE (both with command-bar focus and viewport focus).
  Submit("LINE");
  m_Command->setFocus(Qt::OtherFocusReason);
  m_Command->clear();
  {
    QKeyEvent apostrophe(QEvent::KeyPress, Qt::Key_Apostrophe, Qt::NoModifier, QStringLiteral("'"));
    QApplication::sendEvent(m_Command, &apostrophe);
  }
  if (m_Command->text() != QStringLiteral("'") || !m_CommandSuggestions->isVisible()) return false;
  m_CommandSuggestions->hide();
  m_Command->clear();
  {
    QKeyEvent apostrophe(QEvent::KeyPress, Qt::Key_Apostrophe, Qt::NoModifier, QStringLiteral("'"));
    QApplication::sendEvent(m_Viewport, &apostrophe);
  }
  if (m_Command->text() != QStringLiteral("'") || !m_CommandSuggestions->isVisible()) return false;
  m_CommandSuggestions->hide();
  m_Command->clear();
  CancelDraftingInput();

  // 1. Quick-Picker (`'` typed during POLYLINE)
  frameRect(240.0, 150.0, 200.0);
  Submit("POLYLINE");
  Submit("60,40");
  m_Command->setFocus(Qt::OtherFocusReason);
  m_Command->setText("'");
  Q_EMIT m_Command->textEdited("'");
  saveShot("01-quick-picker.png");
  m_CommandSuggestions->hide();
  m_Command->clear();

  // 2. 'BD Bearing & Distance — Live Compass Rose + Closure HUD
  m_State.angleInputDdmmss = true;
  Submit("'bd N36.5212E 150");
  Submit("S78.1500E 145");
  m_Command->setText("N67.0015E 179.25");
  m_Viewport->SetTransparentLiveText("N67.0015E 179.25");
  saveShot("02-bd-compass-live.png");
  Submit("N67.0015E 179.25");
  CancelDraftingInput();  // pop 'BD
  Submit("");             // finish POLYLINE

  // 3. 'AD Angle & Distance — Live Backsight Ray + Swept Protractor Arc
  frameRect(220.0, 145.0, 185.0);
  Submit("LINE");
  Submit("80,100");
  Submit("240,100");
  Submit("'ad");
  m_Command->setText("118.2430 164.50");
  m_Viewport->SetTransparentLiveText("118.2430 164.50");
  saveShot("03-ad-backsight-arc.png");
  CancelDraftingInput();  // pop 'AD
  CancelDraftingInput();  // cancel LINE

  // 4. 'SO Station & Offset — Live Perpendicular Offset Rail on Curved Alignment
  frameRect(240.0, 210.0, 165.0);
  Submit("POLYLINE");
  Submit("'so");
  m_Command->setText("2+50 -35");
  m_Viewport->SetTransparentLiveText("2+50 -35");
  saveShot("04-so-station-offset.png");
  CancelDraftingInput();  // pop 'SO
  CancelDraftingInput();  // cancel POLYLINE

  // 5. 'PN Point Number Chain — Live Ghost Preview of 101-106 EP
  frameRect(240.0, 75.0, 135.0);
  Submit("POLYLINE");
  Submit("'pn");
  m_Command->setText("101-106 EP");
  m_Viewport->SetTransparentLiveText("101-106 EP");
  saveShot("05-pn-point-chain.png");
  CancelDraftingInput();
  CancelDraftingInput();

  // 6. Surveyor Calculator (Ctrl+8)
  ToggleQuickCalc();
  if (auto* dlg = findChild<QDialog*>("surveyorQuickCalc")) {
    pump(180);
    dlg->grab().save(QDir(outDir).filePath("06-surveyor-calc.png"));
    dlg->hide();
  }

  return true;
}

void EditorWindow::ToggleQuickCalc() {
  if (auto* existing = static_cast<EditorCalcDialog*>(findChild<QDialog*>("surveyorQuickCalc"))) {
    if (existing->isVisible()) {
      existing->hide();
    } else {
      existing->show();
      existing->raise();
      existing->activateWindow();
      existing->FocusExpression();
    }
    return;
  }
  QuickCalcHost host;
  host.sendToCommandLine = [this](const QString& text) {
    if (text.trimmed().isEmpty()) return;
    Submit(text);
    if (m_Command) m_Command->setFocus(Qt::OtherFocusReason);
  };
  host.pickViewportPoint = [this](const QString& prompt, int snapKindOrdinal,
                                  std::function<void(bool, double, double, double)> done) {
    if (!m_Viewport || m_State.activeDrawingIdx <= 0) {
      if (done) done(false, 0.0, 0.0, 0.0);
      return;
    }
    if (m_CommandBar) m_CommandBar->Append(prompt);
    m_Viewport->pointPickSelectObject = false;
    if (snapKindOrdinal >= 0) {
      m_State.objectSnapKindOverrideValid = true;
      m_State.objectSnapKindOverrideKind = snapKindOrdinal;
    } else {
      m_State.objectSnapKindOverrideValid = false;
    }
    m_Viewport->pointPick = [this, done = std::move(done)](std::optional<ray3d::Vec3> pt) mutable {
      m_State.objectSnapKindOverrideValid = false;
      m_Viewport->pointPickSelectObject = false;
      m_Viewport->RefreshCommandCursor();
      if (!pt) {
        if (done) done(false, 0.0, 0.0, 0.0);
        return;
      }
      const double wx = pt->x + m_State.drawing.worldDocumentOriginX;
      const double wy = pt->y + m_State.drawing.worldDocumentOriginY;
      if (done) done(true, wx, wy, pt->z);
    };
    m_Viewport->RefreshCommandCursor();
    m_Viewport->setFocus(Qt::OtherFocusReason);
  };
  host.pickObjectInfo = [this](const QString& prompt,
                               std::function<void(bool ok, QuickCalcObjectInfo info)> done) {
    if (!m_Viewport || m_State.activeDrawingIdx <= 0) {
      if (done) done(false, {});
      return;
    }
    if (m_CommandBar) m_CommandBar->Append(prompt);
    m_State.objectSnapKindOverrideValid = false;
    m_Viewport->pointPickSelectObject = true;
    m_Viewport->pointPick = [this, done = std::move(done)](std::optional<ray3d::Vec3> pt) mutable {
      m_Viewport->pointPickSelectObject = false;
      m_State.viewportHoverEntityValid = false;
      m_State.viewportHoverSurveyPointIndex = -1;
      m_Viewport->RefreshCommandCursor();
      m_Viewport->update();
      if (!pt) {
        if (done) done(false, {});
        return;
      }
      const auto& d = m_State.drawing;
      const double ox = d.worldDocumentOriginX;
      const double oy = d.worldDocumentOriginY;
      const Camera cam = CadViewCamera(m_State);
      const int vw = std::max(1, m_Viewport->width());
      const int vh = std::max(1, m_Viewport->height());
      // Use exact screen-space cursor so Grid Snap or distant OSNAP never pulls Pick Obj off the clicked entity.
      QPointF clickPx = m_Viewport->mapFromGlobal(QCursor::pos());
      if (clickPx.x() < 0 || clickPx.y() < 0 || clickPx.x() > vw || clickPx.y() > vh) {
        LocalToScreen(cam, *pt, vw, vh, &clickPx);
      }

      auto distSegPx = [](const QPointF& a, const QPointF& b, const QPointF& q) {
        const double vx = b.x() - a.x(), vy = b.y() - a.y();
        const double l2 = vx * vx + vy * vy;
        if (l2 < 1e-12) return std::hypot(q.x() - a.x(), q.y() - a.y());
        const double t = std::clamp(((q.x() - a.x()) * vx + (q.y() - a.y()) * vy) / l2, 0.0, 1.0);
        return std::hypot(q.x() - (a.x() + t * vx), q.y() - (a.y() + t * vy));
      };

      enum class HitKind { None, SurveyPt, Circle, Arc, Line, Polyline, Ellipse, BlockRef, Annotation };
      HitKind bestKind = HitKind::None;
      std::size_t bestIdx = 0;
      double bestDistPx = 22.0;  // generous 22 px screen-space pick radius

      // 1. Survey points
      for (std::size_t i = 0; i < d.surveyPoints.size(); ++i) {
        const auto& sp = d.surveyPoints[i];
        QPointF s;
        if (!LocalToScreen(cam, {sp.easting - ox, sp.northing - oy, sp.elevation}, vw, vh, &s)) continue;
        const double dist = std::hypot(clickPx.x() - s.x(), clickPx.y() - s.y());
        if (dist < bestDistPx) { bestDistPx = dist; bestKind = HitKind::SurveyPt; bestIdx = i; }
      }
      // 2. Circles (edge or center)
      for (std::size_t i = 0; i < d.circleCount(); ++i) {
        const auto c = d.circle(i);
        QPointF sc, se;
        if (!LocalToScreen(cam, {c.cx, c.cy, c.cz}, vw, vh, &sc) ||
            !LocalToScreen(cam, {c.cx + c.r, c.cy, c.cz}, vw, vh, &se))
          continue;
        const double rPx = std::hypot(se.x() - sc.x(), se.y() - sc.y());
        const double dcPx = std::hypot(clickPx.x() - sc.x(), clickPx.y() - sc.y());
        const double dist = std::min(std::fabs(dcPx - rPx), dcPx);
        if (dist < bestDistPx) { bestDistPx = dist; bestKind = HitKind::Circle; bestIdx = i; }
      }
      // 3. Arcs
      for (std::size_t i = 0; i < d.userArcs.size(); ++i) {
        const auto& a = d.userArcs[i];
        QPointF sc, se;
        if (!LocalToScreen(cam, {a.cx, a.cy, a.z}, vw, vh, &sc) ||
            !LocalToScreen(cam, {a.cx + a.r, a.cy, a.z}, vw, vh, &se))
          continue;
        const double rPx = std::hypot(se.x() - sc.x(), se.y() - sc.y());
        const double dcPx = std::hypot(clickPx.x() - sc.x(), clickPx.y() - sc.y());
        const double dist = std::fabs(dcPx - rPx);
        if (dist < bestDistPx) { bestDistPx = dist; bestKind = HitKind::Arc; bestIdx = i; }
      }
      // 4. Lines
      for (std::size_t i = 0; i < d.lineCount(); ++i) {
        const auto seg = d.line(i);
        QPointF a, b;
        if (!LocalToScreen(cam, {seg.x0, seg.y0, seg.z0}, vw, vh, &a) ||
            !LocalToScreen(cam, {seg.x1, seg.y1, seg.z1}, vw, vh, &b))
          continue;
        const double dist = distSegPx(a, b, clickPx);
        if (dist < bestDistPx) { bestDistPx = dist; bestKind = HitKind::Line; bestIdx = i; }
      }
      // 5. Polylines
      for (std::size_t pi = 0; pi + 1 < d.userPolylineOffsets.size(); ++pi) {
        const int first = d.userPolylineOffsets[pi];
        const int last = d.userPolylineOffsets[pi + 1];
        for (int k = first; k + 1 < last; ++k) {
          if (k < 0 || static_cast<std::size_t>(k + 1) >= d.vertexCount()) break;
          const auto va = d.vertex(static_cast<std::size_t>(k));
          const auto vb = d.vertex(static_cast<std::size_t>(k + 1));
          QPointF a, b;
          if (!LocalToScreen(cam, {va.x, va.y, va.z}, vw, vh, &a) ||
              !LocalToScreen(cam, {vb.x, vb.y, vb.z}, vw, vh, &b))
            continue;
          const double dist = distSegPx(a, b, clickPx);
          if (dist < bestDistPx) { bestDistPx = dist; bestKind = HitKind::Polyline; bestIdx = pi; }
        }
      }
      // 6. Ellipses
      for (std::size_t i = 0; i < d.userEllipses.size(); ++i) {
        const auto& e = d.userEllipses[i];
        QPointF sc, se;
        if (!LocalToScreen(cam, {e.cx, e.cy, e.z}, vw, vh, &sc) ||
            !LocalToScreen(cam, {e.cx + e.majVx, e.cy + e.majVy, e.z}, vw, vh, &se))
          continue;
        const double rPx = std::hypot(se.x() - sc.x(), se.y() - sc.y());
        const double dcPx = std::hypot(clickPx.x() - sc.x(), clickPx.y() - sc.y());
        const double dist = std::min(dcPx, std::fabs(dcPx - rPx));
        if (dist < bestDistPx) { bestDistPx = dist; bestKind = HitKind::Ellipse; bestIdx = i; }
      }
      // 7. Block Inserts
      for (std::size_t i = 0; i < d.cadBlockRefs.size(); ++i) {
        const auto& ref = d.cadBlockRefs[i];
        QPointF s;
        if (!LocalToScreen(cam, {ref.xf.x, ref.xf.y, ref.xf.z}, vw, vh, &s)) continue;
        const double dist = std::hypot(clickPx.x() - s.x(), clickPx.y() - s.y());
        if (dist < bestDistPx) { bestDistPx = dist; bestKind = HitKind::BlockRef; bestIdx = i; }
      }
      // 8. Text / MText / Annotations
      for (std::size_t i = 0; i < d.cadAnnotations.size(); ++i) {
        const auto& ann = d.cadAnnotations[i];
        QPointF s;
        if (!LocalToScreen(cam, {ann.insX, ann.insY, ann.insZ}, vw, vh, &s)) continue;
        const double dist = std::hypot(clickPx.x() - s.x(), clickPx.y() - s.y());
        if (dist < bestDistPx) { bestDistPx = dist; bestKind = HitKind::Annotation; bestIdx = i; }
      }

      QuickCalcObjectInfo info;
      auto addScalar = [&](const QString& lbl, double val, const QString& detail) {
        info.props.push_back({lbl, detail, false, val, 0.0, 0.0, 0.0});
      };
      auto addPoint = [&](const QString& lbl, double x, double y, double z) {
        info.props.push_back({lbl, QString("[%1, %2, %3]").arg(x, 0, 'f', 3).arg(y, 0, 'f', 3).arg(z, 0, 'f', 3),
                              true, 0.0, x, y, z});
      };

      switch (bestKind) {
        case HitKind::Circle: {
          const auto c = d.circle(bestIdx);
          info.objectTitle = "Circle";
          addScalar("Radius", c.r, QString::number(c.r, 'f', 4));
          addScalar("Diameter", c.r * 2.0, QString::number(c.r * 2.0, 'f', 4));
          addScalar("Circumference", 2.0 * kPi * c.r, QString::number(2.0 * kPi * c.r, 'f', 4));
          addScalar("Area", kPi * c.r * c.r, QString::number(kPi * c.r * c.r, 'f', 4));
          addPoint("Center", c.cx + ox, c.cy + oy, c.cz);
          break;
        }
        case HitKind::Arc: {
          const auto& a = d.userArcs[bestIdx];
          const double sweepDeg = std::fabs(a.sweepRad) * (180.0 / kPi);
          const double arcLen = a.r * std::fabs(a.sweepRad);
          const double chord = 2.0 * a.r * std::sin(std::fabs(a.sweepRad) * 0.5);
          info.objectTitle = "Arc";
          addScalar("Radius", a.r, QString::number(a.r, 'f', 4));
          addScalar("Arc Length", arcLen, QString::number(arcLen, 'f', 4));
          addScalar("Delta Angle", sweepDeg,
                    QString("%1  (%2°)")
                        .arg(QString::fromStdString(survey::transparent::FormatAngleDms(sweepDeg)))
                        .arg(sweepDeg, 0, 'f', 4));
          addScalar("Chord Length", chord, QString::number(chord, 'f', 4));
          addPoint("Center", a.cx + ox, a.cy + oy, a.z);
          break;
        }
        case HitKind::Line: {
          const auto s = d.line(bestIdx);
          const double dx = s.x1 - s.x0, dy = s.y1 - s.y0, dz = s.z1 - s.z0;
          const double len2d = std::hypot(dx, dy);
          const double len3d = std::sqrt(dx * dx + dy * dy + dz * dz);
          double az = 0.0;
          const bool hasAz = survey::transparent::AzimuthBetween({s.x0, s.y0}, {s.x1, s.y1}, &az);
          double mathDeg = std::atan2(dy, dx) * (180.0 / kPi);
          if (mathDeg < 0.0) mathDeg += 360.0;
          const double gradePct = len2d > 1e-9 ? (dz / len2d) * 100.0 : 0.0;
          info.objectTitle = "Line";
          addScalar("Length (2D)", len2d, QString::number(len2d, 'f', 4));
          if (std::fabs(dz) > 1e-6) addScalar("Length (3D)", len3d, QString::number(len3d, 'f', 4));
          if (hasAz) {
            addScalar("Azimuth / Bearing", az,
                      QString("%1  (%2°)")
                          .arg(QString::fromStdString(survey::transparent::FormatBearingDms(az)))
                          .arg(az, 0, 'f', 4));
          }
          addScalar("Angle (CCW from +X)", mathDeg, QString("%1°").arg(mathDeg, 0, 'f', 4));
          if (std::fabs(dz) > 1e-6) addScalar("Grade %", gradePct, QString("%1%").arg(gradePct, 0, 'f', 3));
          addPoint("Delta [dE, dN, dZ]", dx, dy, dz);
          break;
        }
        case HitKind::Polyline: {
          const int first = d.userPolylineOffsets[bestIdx];
          const int last = d.userPolylineOffsets[bestIdx + 1];
          double totalLen = 0.0;
          double area2 = 0.0;
          const int count = std::max(0, last - first);
          for (int k = first; k + 1 < last; ++k) {
            if (k < 0 || static_cast<std::size_t>(k + 1) >= d.vertexCount()) break;
            const auto a = d.vertex(static_cast<std::size_t>(k));
            const auto b = d.vertex(static_cast<std::size_t>(k + 1));
            totalLen += std::hypot(b.x - a.x, b.y - a.y);
            area2 += (a.x * b.y - b.x * a.y);
          }
          if (count >= 3 && first >= 0 && static_cast<std::size_t>(last - 1) < d.vertexCount()) {
            const auto a = d.vertex(static_cast<std::size_t>(last - 1));
            const auto b = d.vertex(static_cast<std::size_t>(first));
            area2 += (a.x * b.y - b.x * a.y);
          }
          const double area = std::fabs(area2) * 0.5;
          info.objectTitle = QString("Polyline (%1 pts)").arg(count);
          addScalar("Total Length", totalLen, QString::number(totalLen, 'f', 4));
          if (count >= 3 && area > 1e-6) {
            addScalar("Area (sq ft)", area,
                      QString("%1  (%2 ac)").arg(area, 0, 'f', 2).arg(area / 43560.0, 0, 'f', 4));
          }
          addScalar("Vertex Count", static_cast<double>(count), QString::number(count));
          break;
        }
        case HitKind::Ellipse: {
          const auto& e = d.userEllipses[bestIdx];
          const double maj = std::hypot(e.majVx, e.majVy);
          const double minR = maj * e.ratio;
          info.objectTitle = "Ellipse";
          addScalar("Major Radius", maj, QString::number(maj, 'f', 4));
          addScalar("Minor Radius", minR, QString::number(minR, 'f', 4));
          addScalar("Area", kPi * maj * minR, QString::number(kPi * maj * minR, 'f', 4));
          addPoint("Center", e.cx + ox, e.cy + oy, e.z);
          break;
        }
        case HitKind::BlockRef: {
          const auto& ref = d.cadBlockRefs[bestIdx];
          const double rotDeg = ref.xf.rotZ * (180.0 / kPi);
          info.objectTitle = QString("Block: %1").arg(QString::fromStdString(ref.defName));
          addScalar("Scale X", ref.xf.sx, QString::number(ref.xf.sx, 'f', 4));
          if (std::fabs(ref.xf.sy - ref.xf.sx) > 1e-6)
            addScalar("Scale Y", ref.xf.sy, QString::number(ref.xf.sy, 'f', 4));
          if (std::fabs(ref.xf.sz - ref.xf.sx) > 1e-6)
            addScalar("Scale Z", ref.xf.sz, QString::number(ref.xf.sz, 'f', 4));
          addScalar("Rotation", rotDeg, QString("%1°").arg(rotDeg, 0, 'f', 4));
          addPoint("Insertion Pt", ref.xf.x + ox, ref.xf.y + oy, ref.xf.z);
          break;
        }
        case HitKind::Annotation: {
          const auto& ann = d.cadAnnotations[bestIdx];
          const double rotDeg = ann.rotationRad * (180.0 / kPi);
          info.objectTitle = ann.kind == CadAnnotation::Kind::Mtext ? "MText" : "Text / Annotation";
          addScalar("Plotted Height", ann.plottedHeightInches, QString("%1 in").arg(ann.plottedHeightInches, 0, 'f', 4));
          addScalar("Rotation", rotDeg, QString("%1°").arg(rotDeg, 0, 'f', 4));
          addPoint("Insertion Pt", ann.insX + ox, ann.insY + oy, ann.insZ);
          break;
        }
        case HitKind::SurveyPt: {
          const auto& sp = d.surveyPoints[bestIdx];
          info.objectTitle = QString("Survey Point #%1%2")
                                 .arg(sp.id)
                                 .arg(sp.description.empty() ? QString()
                                                             : QString(" (%1)").arg(QString::fromStdString(sp.description)));
          addScalar("Elevation (Z)", sp.elevation, QString::number(sp.elevation, 'f', 4));
          addScalar("Northing (N)", sp.northing, QString::number(sp.northing, 'f', 4));
          addScalar("Easting (E)", sp.easting, QString::number(sp.easting, 'f', 4));
          addPoint("Coordinates", sp.easting, sp.northing, sp.elevation);
          break;
        }
        case HitKind::None:
          break;
      }

      if (done) done(true, std::move(info));
    };
    m_Viewport->RefreshCommandCursor();
    m_Viewport->update();
    m_Viewport->setFocus(Qt::OtherFocusReason);
  };
  host.combinedScaleFactor = [this]() -> double {
    const auto& ds = m_State.drawing.drawingSettings;
    if (std::isfinite(ds.transform.userScaleFactor) && ds.transform.userScaleFactor > 0.0)
      return ds.transform.userScaleFactor;
    return 1.0;
  };
  auto* dlg = new EditorCalcDialog(std::move(host), this);
  dlg->show();
  dlg->raise();
  dlg->activateWindow();
  dlg->FocusExpression();
}

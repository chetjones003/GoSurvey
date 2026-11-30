// REQ-391 - how the Qt PDF window paints a dimension: the strokes and label the saved file gets (shared through
// pdfview::DimensionStrokes / DimensionLabel*), so the page on screen and the exported PDF agree.
#include "PdfWindow.hpp"

#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <QPolygonF>
#include <QStatusBar>
#include <QStringList>
#include <algorithm>
#include <cstdint>

void PdfWindow::PaintDimension(QPainter& painter, const pdfview::Annot& a,
                               const std::function<QPointF(float, float)>& toCanvas, double pixelsPerPoint) const {
  painter.save();
  for (const auto& stroke : pdfview::DimensionStrokes(a)) {
    QPolygonF polygon;
    for (const auto& pt : stroke.pts) polygon << toCanvas(pt.first, pt.second);
    if (stroke.filled) { painter.setBrush(painter.pen().color()); painter.drawPolygon(polygon); }
    else { painter.setBrush(Qt::NoBrush); painter.drawPolyline(polygon); }
  }
  const QString label = QString::fromUtf8(pdfview::DimensionLabel(a, CurrentScale()).c_str());
  QFont font(QString::fromStdString(a.font));
  font.setPixelSize(std::max(1, qRound(std::max(4.f, a.fontSize) * pixelsPerPoint)));
  painter.setFont(font);
  const auto anchor = pdfview::DimensionLabelAnchor(a);
  painter.translate(toCanvas(anchor.first, anchor.second));
  painter.rotate(-pdfview::DimensionLabelAngleDeg(a));  // page y is up, the screen's is down
  const QFontMetricsF metrics(font);
  const QStringList lines = label.split(QLatin1Char('\n'));
  double y = -metrics.height() * lines.size() * 0.5;
  for (const QString& line : lines) {
    const double width = metrics.horizontalAdvance(line);
    painter.drawText(QRectF(-width * 0.5 - 2, y, width + 4, metrics.height()), Qt::AlignCenter, line);
    y += metrics.height();
  }
  painter.restore();
}

QString PdfWindow::ToolPrompt(int tool, std::size_t picks) const {
  if (tool == kToolSelect) return "Select an annotation; drag it or a grip to edit.";
  if (tool == kToolBrowse) return "Browse pages";
  if (tool == kToolCheck) return "Check: click the two ends of a dimension the drawing states.";
  if (tool == kPdfToolCallout) return "Click the thing to point at, then click where the note goes.";
  if (tool == kPdfToolRevisionCloud)
    return m_CloudPolygon ? "Click the corners of the cloud. Enter finishes; Esc cancels." : "Click two opposite corners of the cloud.";
  switch (static_cast<pdfview::Annot::Kind>(tool)) {
  case pdfview::Annot::Kind::Length:
    return picks == 0 ? "Click the first point to measure." : picks == 1 ? "Click the second point." : "Click where the dimension line should sit.";
  case pdfview::Annot::Kind::Angle:
    return picks == 0 ? "Click a point on the first leg of the angle." : picks == 1 ? "Click the corner of the angle." : "Click a point on the second leg.";
  case pdfview::Annot::Kind::PolyLength:
    return picks < 2 ? "Click the points of the path." : "Click the next point. Enter or right-click finishes; Esc cancels.";
  case pdfview::Annot::Kind::Area:
    return picks < 3 ? "Click the corners of the area." : "Click the next corner. Enter or right-click finishes; Esc cancels.";
  default: return "Click points on the page. Right-click cancels.";
  }
}

bool PdfWindow::DimensionScaleReady() {
  const auto kind = static_cast<pdfview::Annot::Kind>(m_Tool);
  const bool measuresLength = kind == pdfview::Annot::Kind::Length || kind == pdfview::Annot::Kind::PolyLength || kind == pdfview::Annot::Kind::Area;
  if (!measuresLength || EffectiveScale(ActivePage()) != nullptr) return true;
  const int page = ActivePage();
  ShowSetScale(); // may leave the tool for Calibrate, which says what to do next itself
  if (m_Tool != kToolCalibrate)
    statusBar()->showMessage(EffectiveScale(page) ? ToolPrompt(m_Tool, 0) : QString("This page has no scale. Set one before measuring."));
  return false;
}

std::size_t PdfWindow::EnterFinishPoints() const {
  switch (static_cast<pdfview::Annot::Kind>(m_Tool)) {
  case pdfview::Annot::Kind::PolyLength: return 2;
  case pdfview::Annot::Kind::Area: return 3;
  case pdfview::Annot::Kind::RevCloud: return m_CloudPolygon ? 3 : SIZE_MAX;
  default: return SIZE_MAX;
  }
}

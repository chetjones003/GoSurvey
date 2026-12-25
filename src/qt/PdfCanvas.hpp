#pragma once
// The PDF page surface: a bitmap with an overlay painted over it, and the pointer events the window needs.
#include "QtTheme.hpp"
#include <QApplication>
#include <QIcon>
#include <QImage>
#include <QMouseEvent>
#include <QPainter>
#include <QWidget>
#include <functional>

class PdfCanvas final : public QWidget {
public:
  explicit PdfCanvas(QWidget* parent) : QWidget(parent) { setObjectName("pdfCanvas"); resize(300, 170); setMouseTracking(true); setFocusPolicy(Qt::ClickFocus); }
  QImage image;
  QPoint imageOrigin;  ///< where the picture sits in a page imageFull big
  QSize imageFull;     ///< empty: the picture is the whole page
  QIcon placeholderIcon;
  QString placeholder = "Open a PDF to begin"; ///< drawn only while there is no picture and no document
  std::function<void(QPointF, Qt::MouseButton)> clicked;
  std::function<void()> doubleClicked;
  std::function<void(QPointF)> moved;   ///< REQ-430: the pointer moved (snap marker)
  std::function<void()> left;           ///< the pointer left the page
  std::function<void(QPointF, Qt::MouseButton)> pressed;  ///< coordinate extraction: drag start
  std::function<void(QPointF, Qt::MouseButton)> released; ///< coordinate extraction: drag end
  std::function<void(QPainter&)> overlay;
  /// Continuous layout: paints every page that meets the exposed rectangle itself and returns true.
  std::function<bool(QPainter&, const QRect&)> paintStrip;
protected:
  void paintEvent(QPaintEvent* event) override {
    QPainter painter(this);
    if (paintStrip && paintStrip(painter, event->rect())) return;
    if (image.isNull()) { if (!placeholder.isEmpty()) PaintPlaceholder(painter); return; }
    // A picture covers the whole page or, when the page is too large to draw whole, only the window of it around the
    // view (imageOrigin, in the pixels of a page imageFull big). It is scaled to the page's current size, so a picture
    // of another zoom stands in until the new render arrives and zooming never blanks the page.
    const QSize full = imageFull.isEmpty() ? image.size() : imageFull;
    const double factor = static_cast<double>(width()) / std::max(1, full.width());
    if (!imageFull.isEmpty()) painter.fillRect(rect(), Qt::white);
    const QRectF target(imageOrigin.x() * factor, imageOrigin.y() * factor, image.width() * factor, image.height() * factor);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, factor != 1.0);
    painter.drawImage(target, image);
    painter.setRenderHint(QPainter::Antialiasing);
    if (overlay) overlay(painter);
  }
  void PaintPlaceholder(QPainter& painter) {
    const bool dark = !qApp->property("cadLightTheme").toBool();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QColor(QtNeutral(dark, 6, 5)));
    painter.setBrush(QColor(QtNeutral(dark, 3, 1)));
    painter.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 8, 8);
    constexpr int kIcon = 56;
    placeholderIcon.paint(&painter, QRect((width() - kIcon) / 2, 28, kIcon, kIcon));
    QFont title = font(); title.setPixelSize(13); title.setWeight(QFont::DemiBold);
    painter.setFont(title); painter.setPen(QColor(QtNeutral(dark, 19)));
    painter.drawText(QRect(0, 98, width(), 20), Qt::AlignCenter, placeholder);
    QFont hint = font(); hint.setPixelSize(11);
    painter.setFont(hint); painter.setPen(QColor(QtNeutral(dark, 13)));
    painter.drawText(QRect(0, 120, width(), 16), Qt::AlignCenter, "Choose Open on the Open/View tab");
  }
  void mousePressEvent(QMouseEvent* event) override {
    if (pressed) pressed(event->position(), event->button());
    if (clicked) clicked(event->position(), event->button());
  }
  void mouseReleaseEvent(QMouseEvent* event) override { if (released) released(event->position(), event->button()); }
  void mouseDoubleClickEvent(QMouseEvent*) override { if (doubleClicked) doubleClicked(); }
  void mouseMoveEvent(QMouseEvent* event) override { if (moved) moved(event->position()); }
  void leaveEvent(QEvent*) override { if (left) left(); }
};

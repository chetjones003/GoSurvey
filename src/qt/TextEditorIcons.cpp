#include "TextEditorIcons.hpp"

#include <QFont>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>

#include <cmath>

namespace {

/// Letters drawn in a 16-unit box.
void Letters(QPainter& p, const QString& text, const QRectF& box, double size, bool bold = false, bool italic = false,
             bool serif = false) {
  QFont font(serif ? "Georgia" : "Segoe UI");
  font.setPixelSize(static_cast<int>(size));
  font.setBold(bold);
  font.setItalic(italic);
  p.setFont(font);
  p.drawText(box, Qt::AlignCenter, text);
}

/// Four lines of text in a paragraph, set as \p align says.
void Paragraph(QPainter& p, char align) {
  const double lengths[] = {12, 8, 12, 6};
  for (int i = 0; i < 4; ++i) {
    double w = lengths[i], x = 2;
    if (align == 'j' || align == 'd') w = (align == 'd' || i < 3) ? 12 : 6;
    if (align == 'c') x = 8 - w / 2;
    if (align == 'r') x = 14 - w;
    const double y = 3.5 + i * 3;
    p.drawLine(QPointF(x, y), QPointF(x + w, y));
  }
}

}  // namespace

QIcon TextEditorIcon(const QString& id, const QColor& ink, const QColor& accent, int size) {
  QIcon icon;
  for (const qreal ratio : {1.0, 2.0}) {
    QPixmap pixmap(QSize(size, size) * ratio);
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    p.scale(size / 16.0, size / 16.0);
    QPen pen(ink, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    const QRectF box(0, 0, 16, 16);
    if (id == "bold") Letters(p, "B", box, 13, true);
    else if (id == "italic") Letters(p, "I", box, 13, false, true, true);
    else if (id == "strike") {
      Letters(p, "S", box, 13);
      p.setPen(QPen(accent, 1.4));
      p.drawLine(QPointF(2.5, 8.5), QPointF(13.5, 8.5));
    } else if (id == "underline") {
      Letters(p, "U", box.adjusted(0, -2, 0, -2), 12);
      p.setPen(QPen(accent, 1.4));
      p.drawLine(QPointF(3.5, 14.2), QPointF(12.5, 14.2));
    } else if (id == "overline") {
      Letters(p, "O", box.adjusted(0, 2, 0, 2), 12);
      p.setPen(QPen(accent, 1.4));
      p.drawLine(QPointF(3.5, 1.8), QPointF(12.5, 1.8));
    } else if (id == "caps") Letters(p, "AB", box, 9.5, true);
    else if (id == "case") Letters(p, "Aa", box, 11);
    else if (id == "sup" || id == "sub") {
      Letters(p, "x", QRectF(0, 1, 11, 15), 12);
      p.setPen(accent);
      Letters(p, "2", id == "sup" ? QRectF(9, 0, 7, 8) : QRectF(9, 8, 7, 8), 8, true);
    } else if (id == "stack") {
      Letters(p, "a", QRectF(0, -1, 16, 8), 8);
      Letters(p, "b", QRectF(0, 8, 16, 8), 8);
      p.setPen(QPen(accent, 1.2));
      p.drawLine(QPointF(3, 8), QPointF(13, 8));
    } else if (id.startsWith("align")) {
      const char align = id == "alignCenter" ? 'c' : id == "alignRight" ? 'r' : id == "alignJustify" ? 'j'
                         : id == "alignDistribute" ? 'd' : 'l';
      Paragraph(p, align);
      if (id == "alignDefault") {  // the object's own: a small anchor
        p.setPen(Qt::NoPen);
        p.setBrush(accent);
        p.drawEllipse(QPointF(13, 13), 2.2, 2.2);
      }
    } else if (id == "bullets") {
      p.setPen(Qt::NoPen);
      p.setBrush(accent);
      for (int i = 0; i < 3; ++i) p.drawEllipse(QPointF(3, 3.5 + i * 4.5), 1.4, 1.4);
      p.setPen(pen);
      for (int i = 0; i < 3; ++i) p.drawLine(QPointF(6.5, 3.5 + i * 4.5), QPointF(14, 3.5 + i * 4.5));
    } else if (id == "undo" || id == "redo") {
      if (id == "redo") {
        p.translate(16, 0);
        p.scale(-1, 1);
      }
      QPainterPath arc;
      arc.moveTo(4, 7);
      arc.cubicTo(6, 3.5, 13.5, 3.5, 13.5, 9);
      arc.cubicTo(13.5, 12, 11, 13.5, 8.5, 13.5);
      p.drawPath(arc);
      p.drawLine(QPointF(4, 7), QPointF(3.5, 2.8));
      p.drawLine(QPointF(4, 7), QPointF(8, 6.6));
    } else if (id == "ruler") {
      p.drawRect(QRectF(1.5, 5, 13, 6));
      for (int i = 0; i < 6; ++i) p.drawLine(QPointF(3.5 + i * 2, 5), QPointF(3.5 + i * 2, i % 2 ? 7 : 8.5));
    } else if (id == "find") {
      p.drawEllipse(QPointF(6.5, 6.5), 4.3, 4.3);
      p.setPen(QPen(ink, 2.2, Qt::SolidLine, Qt::RoundCap));
      p.drawLine(QPointF(9.8, 9.8), QPointF(14, 14));
    } else if (id == "symbol") Letters(p, "@", box, 14);
    else if (id == "justify") {
      Letters(p, "A", box.adjusted(2, -2, 2, -2), 12, true);
      p.setPen(Qt::NoPen);
      for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) {
          p.setBrush(r == 0 && c == 0 ? accent : ink);
          p.drawEllipse(QPointF(1.5 + c * 2.6, 10 + r * 2.4), 0.9, 0.9);
        }
    } else if (id == "close") {
      p.setPen(QPen(QColor("#3fb950"), 2.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
      p.drawPolyline(QPolygonF{{2.5, 8.5}, {6.5, 12.5}, {13.5, 3.5}});
    } else if (id == "more") {
      p.setPen(Qt::NoPen);
      p.setBrush(ink);
      for (int i = 0; i < 3; ++i) p.drawEllipse(QPointF(3.5 + i * 4.5, 8), 1.4, 1.4);
    } else if (id == "annotative") {
      p.drawLine(QPointF(8, 2), QPointF(3, 14));
      p.drawLine(QPointF(8, 2), QPointF(13, 14));
      p.drawLine(QPointF(5, 10), QPointF(11, 10));
      p.setPen(QPen(accent, 1.3));
      p.drawLine(QPointF(1, 15), QPointF(15, 15));
    } else if (id == "oblique") {
      p.drawLine(QPointF(12.5, 2.5), QPointF(6.5, 13.5));
      p.setPen(QPen(accent, 1.3, Qt::SolidLine, Qt::RoundCap));
      p.drawLine(QPointF(2.5, 13.5), QPointF(13.5, 13.5));
      p.drawArc(QRectF(4.0, 9.0, 8.0, 8.0), 0, 55 * 16);
    } else if (id == "tracking") {
      Letters(p, "a", QRectF(0.5, 0, 7, 10), 9.5);
      Letters(p, "b", QRectF(8.5, 0, 7, 10), 9.5);
      p.setPen(QPen(accent, 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
      p.drawLine(QPointF(2.5, 12.5), QPointF(13.5, 12.5));
      p.drawPolyline(QPolygonF{{4.5, 10.8}, {2.2, 12.5}, {4.5, 14.2}});
      p.drawPolyline(QPolygonF{{11.5, 10.8}, {13.8, 12.5}, {11.5, 14.2}});
    } else if (id == "width") {
      Letters(p, "A", QRectF(0, 0, 16, 10), 10, true);
      p.setPen(QPen(accent, 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
      p.drawLine(QPointF(2.5, 12.5), QPointF(13.5, 12.5));
      p.drawPolyline(QPolygonF{{4.5, 10.8}, {2.2, 12.5}, {4.5, 14.2}});
      p.drawPolyline(QPolygonF{{11.5, 10.8}, {13.8, 12.5}, {11.5, 14.2}});
    } else {
      return QIcon();
    }
    p.end();
    icon.addPixmap(pixmap);
  }
  return icon;
}

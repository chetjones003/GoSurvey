#pragma once
// The segmented tabs at the top of a side panel: a recessed track with a raised pill under the open tab. Toolspace and the
// PDF window's side panel paint theirs with these.
#include "QtTheme.hpp"
#include <QLinearGradient>
#include <QPainter>
#include <algorithm>

inline void PaintSegmentTrack(QPainter& p, const QRectF& track, bool dark) {
  p.setBrush(QColor(QtNeutral(dark, 2, 3)));
  p.setPen(QPen(QColor(QtNeutral(dark, 4)), 1.0));
  p.drawRoundedRect(track.adjusted(0.5, 0.5, -0.5, -0.5), 7.0, 7.0);
}

/// One tab's background; an idle tab has none.
inline void PaintSegment(QPainter& p, const QRectF& pill, bool dark, bool active, bool hovered) {
  if (active) {
    if (dark) {
      QLinearGradient grad(pill.topLeft(), pill.bottomLeft());
      grad.setColorAt(0.0, QColor(QtNeutral(true, 5)));
      grad.setColorAt(1.0, QColor(QtNeutral(true, 4)));
      p.setBrush(grad);
      p.setPen(QPen(QColor(QtNeutral(true, 6)), 1.0));
      p.drawRoundedRect(pill.adjusted(0.5, 0.5, -0.5, -0.5), 5.0, 5.0);
      // Subtle specular top edge
      p.setPen(QPen(QColor(255, 255, 255, 24), 1.0));
      p.drawLine(QPointF(pill.left() + 5.0, pill.top() + 1.0), QPointF(pill.right() - 5.0, pill.top() + 1.0));
    } else {
      // Soft bottom lift shadow
      p.setPen(Qt::NoPen);
      p.setBrush(QColor(15, 25, 40, 18));
      p.drawRoundedRect(pill.translated(0.0, 1.0), 5.0, 5.0);
      p.setBrush(QColor(QtNeutral(false, 1)));
      p.setPen(QPen(QColor(QtNeutral(false, 5)), 1.0));
      p.drawRoundedRect(pill.adjusted(0.5, 0.5, -0.5, -0.5), 5.0, 5.0);
    }
    // Centred amber bar along the bottom inner edge
    const qreal barW = std::min(22.0, pill.width() * 0.34);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(QtAccentFor(dark).strong));
    p.drawRoundedRect(QRectF(pill.center().x() - barW * 0.5, pill.bottom() - 2.4, barW, 2.0), 1.0, 1.0);
  } else if (hovered) {
    p.setPen(Qt::NoPen);
    p.setBrush(dark ? QColor(255, 255, 255, 11) : QColor(255, 255, 255, 120));
    p.drawRoundedRect(pill, 5.0, 5.0);
  }
}

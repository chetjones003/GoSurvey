#include <GoSurvey/Qt/EditorToolspace.hpp>

#include "QtTheme.hpp"
#include "TopographicArtwork.hpp"

#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QDockWidget>
#include <QEvent>
#include <QFrame>
#include <QHash>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPersistentModelIndex>
#include <QPixmap>
#include <QPushButton>
#include <QSet>
#include <QStyledItemDelegate>
#include <QTabBar>
#include <QTabWidget>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <utility>

namespace toolspace {
namespace {

constexpr int kRootRowHeight = 32;
constexpr int kSectionTopGap = 8;
constexpr int kCategoryRowHeight = 26;
constexpr int kLeafRowHeight = 24;
constexpr int kSubtleLeafRowHeight = 22;
constexpr int kEmptyRowHeight = 30;
constexpr int kIconPx = 16;
constexpr int kActionIconPx = 14;

enum class ActionGlyph : std::uint8_t {
  Refresh = 0,
  AddPdf,
  ProjectHealth,
  ExpandAll,
  CollapseAll,
  Search,
  ClearSearch,
  DockFloat,
  DockClose,
  TitleEmblem,
  PropertiesEmblem,
  ReportsEmblem,
  LayersEmblem,
  AlignmentEmblem,
};

struct PaletteColors {
  QColor bg;
  QColor rootCardBg;
  QColor rootCardBorder;
  QColor sectionDivider;
  QColor hoverBg;
  QColor selectedBg;
  QColor selectedBorder;
  QColor accent;
  QColor guideLine;
  QColor chevron;
  QColor chevronHover;
  QColor textRoot;
  QColor textCategory;
  QColor textLeaf;
  QColor textSubtleLeaf;
  QColor textEmpty;
  QColor textSelected;
  QColor badgeBg;
  QColor badgeBorder;
  QColor badgeText;
  QColor badgeZeroText;
  QColor badgeSelectedBg;
  QColor badgeSelectedBorder;
  QColor badgeSelectedText;
  QColor tagNeutralBg;
  QColor tagNeutralBorder;
  QColor tagNeutralText;
  QColor tagAccentBg;
  QColor tagAccentBorder;
  QColor tagAccentText;
  QColor tagInfoBg;
  QColor tagInfoBorder;
  QColor tagInfoText;
};

PaletteColors ColorsFor(bool dark) {
  if (dark) {
    return {
        QColor(QtNeutral(true, 3)),
        QColor(QtNeutral(true, 4)),
        QColor(QtNeutral(true, 5)),
        QColor(QtNeutral(true, 5)),
        QColor(255, 255, 255, 13),
        QColor(QtAccentFor(true).selection),
        QColor(242, 155, 68, 72),
        QColor(QtAccentFor(true).strong),
        QColor(QtNeutral(true, 4)),
        QColor(QtNeutral(true, 11)),
        QColor(QtNeutral(true, 17)),
        QColor(QtNeutral(true, 19)),
        QColor(QtNeutral(true, 18)),
        QColor(QtNeutral(true, 16)),
        QColor(QtNeutral(true, 11)),
        QColor(QtNeutral(true, 11)),
        QColor("#fff8f0"),
        QColor(QtNeutral(true, 4)),
        QColor(QtNeutral(true, 6)),
        QColor(QtNeutral(true, 15)),
        QColor(QtNeutral(true, 9)),
        QColor(242, 155, 68, 42),
        QColor(242, 155, 68, 96),
        QColor(QtAccentFor(true).linkHover),
        QColor(QtNeutral(true, 5)),
        QColor(QtNeutral(true, 6)),
        QColor(QtNeutral(true, 14)),
        QColor(242, 155, 68, 36),
        QColor(242, 155, 68, 96),
        QColor("#f6bc7d"),
        QColor(92, 164, 218, 30),
        QColor(92, 164, 218, 86),
        QColor("#8bc7f2"),
    };
  }
  return {
      QColor(QtNeutral(false, 1)),
      QColor(QtNeutral(false, 2)),
      QColor(QtNeutral(false, 3)),
      QColor(QtNeutral(false, 3)),
      QColor(24, 38, 56, 11),
      QColor(QtAccentFor(false).selection),
      QColor(157, 84, 7, 56),
      QColor(QtAccentFor(false).strong),
      QColor(QtNeutral(false, 3)),
      QColor(QtNeutral(false, 11)),
      QColor(QtNeutral(false, 18)),
      QColor(QtNeutral(false, 19)),
      QColor(QtNeutral(false, 18)),
      QColor(QtNeutral(false, 16)),
      QColor(QtNeutral(false, 12)),
      QColor(QtNeutral(false, 11)),
      QColor(QtNeutral(false, 19)),
      QColor(QtNeutral(false, 2)),
      QColor(QtNeutral(false, 4)),
      QColor(QtNeutral(false, 15)),
      QColor(QtNeutral(false, 8)),
      QColor(157, 84, 7, 26),
      QColor(157, 84, 7, 70),
      QColor(QtAccentFor(false).linkHover),
      QColor(QtNeutral(false, 2)),
      QColor(QtNeutral(false, 5)),
      QColor(QtNeutral(false, 14)),
      QColor(QtAccentFor(false).selection),
      QColor(QtAccentFor(false).edge),
      QColor(QtAccentFor(false).onTint),
      QColor(QtNeutral(false, 2)),
      QColor("#9ec4e7"),
      QColor("#245b88"),
  };
}

QIcon RenderVectorIcon(int logicalPx, const std::function<void(QPainter&, qreal)>& draw) {
  constexpr qreal kScale = 2.0;
  const int px = static_cast<int>(std::lround(logicalPx * kScale));
  QPixmap pixmap(px, px);
  pixmap.setDevicePixelRatio(kScale);
  pixmap.fill(Qt::transparent);
  QPainter painter(&pixmap);
  painter.setRenderHint(QPainter::Antialiasing, true);
  draw(painter, static_cast<qreal>(logicalPx));
  painter.end();
  return QIcon(pixmap);
}

QIcon RenderActionIcon(ActionGlyph glyph, bool dark, bool disabled = false) {
  const QColor ink = disabled
      ? (QColor(QtNeutral(dark, 11, 8)))
      : (QColor(QtNeutral(dark, 17, 16)));
  const QColor subtle = disabled
      ? ink
      : (QColor(QtNeutral(dark, 12)));
  const QColor accent = disabled ? ink : QColor(QtAccentFor(dark).strong);

  return RenderVectorIcon(kActionIconPx, [&](QPainter& p, qreal) {
    QPen pen(ink, 1.35, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    switch (glyph) {
      case ActionGlyph::Refresh: {
        p.drawArc(QRectF(2.2, 2.2, 9.6, 9.6), 35 * 16, 280 * 16);
        QPainterPath head;
        head.moveTo(9.4, 2.0);
        head.lineTo(12.0, 2.2);
        head.lineTo(11.3, 4.9);
        p.drawPath(head);
        break;
      }
      case ActionGlyph::AddPdf: {
        QPainterPath doc;
        doc.moveTo(3.0, 2.0);
        doc.lineTo(8.2, 2.0);
        doc.lineTo(10.5, 4.3);
        doc.lineTo(10.5, 11.8);
        doc.lineTo(3.0, 11.8);
        doc.closeSubpath();
        p.drawPath(doc);
        p.setPen(QPen(accent, 1.45, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(9.8, 7.6), QPointF(9.8, 12.2));
        p.drawLine(QPointF(7.5, 9.9), QPointF(12.1, 9.9));
        break;
      }
      case ActionGlyph::ProjectHealth: {
        QPainterPath shield;
        shield.moveTo(7.0, 1.8);
        shield.lineTo(11.6, 3.4);
        shield.lineTo(11.6, 7.0);
        shield.cubicTo(11.6, 9.7, 9.5, 11.4, 7.0, 12.4);
        shield.cubicTo(4.5, 11.4, 2.4, 9.7, 2.4, 7.0);
        shield.lineTo(2.4, 3.4);
        shield.closeSubpath();
        p.drawPath(shield);
        p.setPen(QPen(accent, 1.45, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath check;
        check.moveTo(4.8, 7.0);
        check.lineTo(6.4, 8.6);
        check.lineTo(9.4, 5.4);
        p.drawPath(check);
        break;
      }
      case ActionGlyph::ExpandAll: {
        QPainterPath top;
        top.moveTo(3.5, 3.8);
        top.lineTo(7.0, 7.0);
        top.lineTo(10.5, 3.8);
        p.drawPath(top);
        QPainterPath bottom;
        bottom.moveTo(3.5, 7.6);
        bottom.lineTo(7.0, 10.8);
        bottom.lineTo(10.5, 7.6);
        p.drawPath(bottom);
        break;
      }
      case ActionGlyph::CollapseAll: {
        QPainterPath top;
        top.moveTo(3.5, 6.4);
        top.lineTo(7.0, 3.2);
        top.lineTo(10.5, 6.4);
        p.drawPath(top);
        QPainterPath bottom;
        bottom.moveTo(3.5, 10.2);
        bottom.lineTo(7.0, 7.0);
        bottom.lineTo(10.5, 10.2);
        p.drawPath(bottom);
        break;
      }
      case ActionGlyph::Search: {
        p.setPen(QPen(subtle, 1.35, Qt::SolidLine, Qt::RoundCap));
        p.drawEllipse(QPointF(6.0, 6.0), 3.6, 3.6);
        p.drawLine(QPointF(8.8, 8.8), QPointF(11.6, 11.6));
        break;
      }
      case ActionGlyph::ClearSearch: {
        p.setPen(QPen(subtle, 1.35, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(4.0, 4.0), QPointF(10.0, 10.0));
        p.drawLine(QPointF(10.0, 4.0), QPointF(4.0, 10.0));
        break;
      }
      case ActionGlyph::DockFloat: {
        p.setPen(QPen(subtle, 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawRoundedRect(QRectF(2.5, 4.5, 6.8, 6.8), 1.2, 1.2);
        QPainterPath back;
        back.moveTo(5.2, 4.5);
        back.lineTo(5.2, 2.7);
        back.lineTo(11.5, 2.7);
        back.lineTo(11.5, 9.0);
        back.lineTo(9.3, 9.0);
        p.drawPath(back);
        break;
      }
      case ActionGlyph::DockClose: {
        p.setPen(QPen(subtle, 1.35, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(3.8, 3.8), QPointF(10.2, 10.2));
        p.drawLine(QPointF(10.2, 3.8), QPointF(3.8, 10.2));
        break;
      }
      case ActionGlyph::TitleEmblem: {
        // Minimal stacked topographic diamond emblem with amber crest.
        p.setPen(QPen(accent, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath top;
        top.moveTo(7.0, 2.0);
        top.lineTo(12.2, 4.8);
        top.lineTo(7.0, 7.6);
        top.lineTo(1.8, 4.8);
        top.closeSubpath();
        p.drawPath(top);
        p.setPen(QPen(ink, 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath mid;
        mid.moveTo(2.2, 7.6);
        mid.lineTo(7.0, 10.2);
        mid.lineTo(11.8, 7.6);
        p.drawPath(mid);
        QPainterPath bot;
        bot.moveTo(2.2, 10.2);
        bot.lineTo(7.0, 12.6);
        bot.lineTo(11.8, 10.2);
        p.drawPath(bot);
        break;
      }
      case ActionGlyph::PropertiesEmblem: {
        // Minimal inspector sliders emblem matching Toolspace's line weight and amber accent.
        p.setPen(QPen(ink, 1.25, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(2.0, 3.6), QPointF(12.0, 3.6));
        p.drawLine(QPointF(2.0, 7.0), QPointF(12.0, 7.0));
        p.drawLine(QPointF(2.0, 10.4), QPointF(12.0, 10.4));
        p.setBrush(QColor(QtNeutral(dark, 4, 2)));
        p.setPen(QPen(accent, 1.35));
        p.drawEllipse(QPointF(5.2, 3.6), 1.6, 1.6);
        p.setPen(QPen(ink, 1.3));
        p.drawEllipse(QPointF(9.2, 7.0), 1.6, 1.6);
        p.drawEllipse(QPointF(5.8, 10.4), 1.6, 1.6);
        break;
      }
      case ActionGlyph::ReportsEmblem: {
        // Crisp survey report sheet with warm amber header bar and tabular lines.
        QPainterPath page;
        page.moveTo(2.8, 1.8);
        page.lineTo(8.8, 1.8);
        page.lineTo(11.2, 4.2);
        page.lineTo(11.2, 12.2);
        page.lineTo(2.8, 12.2);
        page.closeSubpath();
        p.setPen(QPen(ink, 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPath(page);
        p.setPen(QPen(accent, 1.4, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(4.6, 5.4), QPointF(9.4, 5.4));
        p.setPen(QPen(subtle, 1.15, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(4.6, 7.8), QPointF(9.4, 7.8));
        p.drawLine(QPointF(4.6, 10.0), QPointF(8.0, 10.0));
        break;
      }
      case ActionGlyph::LayersEmblem: {
        // Crisp isometric stacked layer planes with warm amber top sheet.
        QPainterPath top;
        top.moveTo(7.0, 2.0); top.lineTo(12.2, 4.6); top.lineTo(7.0, 7.2); top.lineTo(1.8, 4.6);
        top.closeSubpath();
        p.setPen(QPen(accent, 1.35, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(QColor(accent.red(), accent.green(), accent.blue(), 42));
        p.drawPath(top);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(ink, 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath mid;
        mid.moveTo(2.0, 7.2); mid.lineTo(7.0, 9.7); mid.lineTo(12.0, 7.2);
        p.drawPath(mid);
        p.setPen(QPen(subtle, 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath bot;
        bot.moveTo(2.0, 9.7); bot.lineTo(7.0, 12.2); bot.lineTo(12.0, 9.7);
        p.drawPath(bot);
        break;
      }
      case ActionGlyph::AlignmentEmblem: {
        // Horizontal alignment curve with tangent ticks and amber station nodes.
        QPainterPath curve;
        curve.moveTo(2.0, 11.2);
        curve.cubicTo(4.2, 5.2, 8.6, 8.8, 12.0, 2.8);
        p.setPen(QPen(ink, 1.35, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(curve);
        p.setBrush(accent);
        p.setPen(Qt::NoPen);
        p.drawEllipse(QPointF(2.4, 10.8), 1.45, 1.45);
        p.drawEllipse(QPointF(7.0, 7.1), 1.45, 1.45);
        p.drawEllipse(QPointF(11.6, 3.2), 1.45, 1.45);
        break;
      }
    }
  });
}

QIcon MakeStatefulActionIcon(ActionGlyph glyph, bool dark) {
  QIcon icon = RenderActionIcon(glyph, dark, false);
  const QIcon disabled = RenderActionIcon(glyph, dark, true);
  icon.addPixmap(disabled.pixmap(kActionIconPx, kActionIconPx), QIcon::Disabled);
  return icon;
}

void DrawMiniTabGlyph(QPainter& p, int tabIndex, const QRectF& box, const QColor& color, const QColor& accent, bool active) {
  p.save();
  p.setRenderHint(QPainter::Antialiasing, true);
  p.translate(box.topLeft());
  const qreal s = box.width() / 12.0;
  p.scale(s, s);
  p.setBrush(Qt::NoBrush);
  p.setPen(QPen(color, 1.25, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  if (tabIndex == 0) {
    // Project folder
    QPainterPath f;
    f.moveTo(1.5, 3.0); f.lineTo(4.7, 3.0); f.lineTo(5.8, 4.3); f.lineTo(10.5, 4.3);
    f.lineTo(10.5, 9.8); f.lineTo(1.5, 9.8); f.closeSubpath();
    p.drawPath(f);
    if (active) {
      p.setPen(QPen(accent, 1.3, Qt::SolidLine, Qt::RoundCap));
      p.drawLine(QPointF(3.4, 7.2), QPointF(8.6, 7.2));
    }
  } else if (tabIndex == 1) {
    // Prospector tree / hierarchy
    p.setPen(QPen(active ? accent : color, 1.25, Qt::SolidLine, Qt::RoundCap));
    p.drawRect(QRectF(2.0, 1.8, 3.0, 2.4));
    p.setPen(QPen(color, 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawLine(QPointF(3.5, 4.2), QPointF(3.5, 9.6));
    p.drawLine(QPointF(3.5, 6.4), QPointF(6.2, 6.4));
    p.drawLine(QPointF(3.5, 9.6), QPointF(6.2, 9.6));
    p.drawLine(QPointF(6.8, 6.4), QPointF(10.2, 6.4));
    p.drawLine(QPointF(6.8, 9.6), QPointF(9.6, 9.6));
  } else {
    // Settings sliders
    p.drawLine(QPointF(1.8, 3.4), QPointF(10.2, 3.4));
    p.drawLine(QPointF(1.8, 6.2), QPointF(10.2, 6.2));
    p.drawLine(QPointF(1.8, 9.0), QPointF(10.2, 9.0));
    p.setBrush(active ? accent : color);
    p.setPen(Qt::NoPen);
    p.drawEllipse(QPointF(4.4, 3.4), 1.35, 1.35);
    p.setBrush(color);
    p.drawEllipse(QPointF(7.8, 6.2), 1.35, 1.35);
    p.drawEllipse(QPointF(4.8, 9.0), 1.35, 1.35);
  }
  p.restore();
}

/// Custom-painted tactile segmented capsule tab bar (preserves full QTabWidget / tabText compatibility).
class ToolspaceTabBar final : public QTabBar {
 public:
  explicit ToolspaceTabBar(QWidget* parent = nullptr) : QTabBar(parent) {
    setMouseTracking(true);
    setDrawBase(false);
    setExpanding(true);
    setUsesScrollButtons(false);
    setFixedHeight(42);
    setCursor(Qt::PointingHandCursor);
  }

  QSize sizeHint() const override {
    return QSize(QTabBar::sizeHint().width(), 42);
  }

  QSize tabSizeHint(int index) const override {
    const int n = std::max(1, count());
    const int innerW = std::max(120, width() - 16);
    Q_UNUSED(index);
    return QSize(innerW / n, 42);
  }

 protected:
  void mouseMoveEvent(QMouseEvent* event) override {
    const int next = tabAt(event->position().toPoint());
    if (next != m_Hovered) {
      m_Hovered = next;
      update();
    }
    QTabBar::mouseMoveEvent(event);
  }

  void leaveEvent(QEvent* event) override {
    if (m_Hovered != -1) {
      m_Hovered = -1;
      update();
    }
    QTabBar::leaveEvent(event);
  }

  void paintEvent(QPaintEvent*) override {
    const bool dark = !qApp->property("cadLightTheme").toBool();
    const QColor accent(QtAccentFor(dark).strong);

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    // Seamless header canvas background
    p.fillRect(rect(), QColor(QtNeutral(dark, 3, 1)));

    // Recessed track capsule
    const QRectF track = QRectF(rect()).adjusted(8.0, 7.0, -8.0, -5.0);
    p.setBrush(QColor(QtNeutral(dark, 2, 3)));
    p.setPen(QPen(QColor(QtNeutral(dark, 4)), 1.0));
    p.drawRoundedRect(track.adjusted(0.5, 0.5, -0.5, -0.5), 7.0, 7.0);

    const int n = count();
    if (n <= 0) return;

    const QRectF inner = track.adjusted(2.5, 2.5, -2.5, -2.5);

    QFont baseFont = font();
    baseFont.setPixelSize(11);

    for (int i = 0; i < n; ++i) {
      const bool active = (i == currentIndex());
      const bool hovered = (!active && i == m_Hovered);
      const QRectF seg = QRectF(tabRect(i)).intersected(inner);
      if (seg.isEmpty()) continue;
      const QRectF pill = seg.adjusted(0.5, 0.0, -0.5, 0.0);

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
          p.drawLine(QPointF(pill.left() + 5.0, pill.top() + 1.0),
                     QPointF(pill.right() - 5.0, pill.top() + 1.0));
        } else {
          // Soft bottom lift shadow
          p.setPen(Qt::NoPen);
          p.setBrush(QColor(15, 25, 40, 18));
          p.drawRoundedRect(pill.translated(0.0, 1.0), 5.0, 5.0);
          p.setBrush(QColor(QtNeutral(false, 1)));
          p.setPen(QPen(QColor(QtNeutral(false, 5)), 1.0));
          p.drawRoundedRect(pill.adjusted(0.5, 0.5, -0.5, -0.5), 5.0, 5.0);
        }
        // Refined centered amber accent pill along bottom inner edge
        const qreal barW = std::min(22.0, pill.width() * 0.34);
        const QRectF bar(pill.center().x() - barW * 0.5, pill.bottom() - 2.4, barW, 2.0);
        p.setPen(Qt::NoPen);
        p.setBrush(accent);
        p.drawRoundedRect(bar, 1.0, 1.0);
      } else if (hovered) {
        p.setPen(Qt::NoPen);
        p.setBrush(dark ? QColor(255, 255, 255, 11) : QColor(255, 255, 255, 120));
        p.drawRoundedRect(pill, 5.0, 5.0);
      }

      QFont f = baseFont;
      f.setWeight(active ? QFont::DemiBold : QFont::Medium);
      const QFontMetrics fm(f);
      const QString label = tabText(i);
      const int textW = fm.horizontalAdvance(label);
      const QColor fg = active
          ? (QColor(QtNeutral(dark, 19, 20)))
          : hovered
              ? (QColor(QtNeutral(dark, 17, 18)))
              : (QColor(QtNeutral(dark, 12, 14)));

      const bool showIcon = (seg.width() >= 76.0);
      constexpr qreal iconSz = 12.0;
      constexpr qreal gap = 4.0;
      const qreal contentW = showIcon ? (iconSz + gap + textW) : textW;
      qreal x = seg.center().x() - contentW * 0.5;
      const qreal cy = seg.center().y() - (active ? 0.5 : 0.0);

      if (showIcon) {
        DrawMiniTabGlyph(p, i, QRectF(x, cy - iconSz * 0.5, iconSz, iconSz),
                         active ? (QColor(QtNeutral(dark, 17, 16))) : fg, accent, active);
        x += iconSz + gap;
      }

      p.setFont(f);
      p.setPen(fg);
      p.drawText(QRectF(x, seg.top() - (active ? 0.5 : 0.0), textW + 2.0, seg.height()),
                 Qt::AlignVCenter | Qt::AlignLeft, label);
    }
  }

  void resizeEvent(QResizeEvent* event) override {
    QTabBar::resizeEvent(event);
    updateGeometry();
  }

 private:
  int m_Hovered = -1;
};

class ToolspaceTabWidget final : public QTabWidget {
 public:
  explicit ToolspaceTabWidget(QWidget* parent = nullptr) : QTabWidget(parent) {
    setTabBar(new ToolspaceTabBar(this));
    setDocumentMode(true);
  }
};

class ToolspaceDockTitleBar final : public QWidget {
 public:
  explicit ToolspaceDockTitleBar(QDockWidget* dock, const QString& title, DockEmblem emblem)
      : QWidget(dock), m_Dock(dock), m_EmblemKind(emblem) {
    setObjectName("toolspaceTitleBar");
    auto* row = new QHBoxLayout(this);
    // QDockWidget reserves the title widget's size hint above the panel.
    row->setContentsMargins(9, 4, 5, 4);
    row->setSpacing(6);

    m_Emblem = new QLabel(this);
    m_Emblem->setFixedSize(16, 16);
    m_Emblem->setAttribute(Qt::WA_TransparentForMouseEvents);

    m_Title = new QLabel(title, this);
    m_Title->setObjectName("toolspaceTitleLabel");
    m_Title->setAttribute(Qt::WA_TransparentForMouseEvents);

    const QString floatTip = QString("Float or dock %1").arg(title);
    const QString closeTip = QString("Hide %1").arg(title);
    auto makeBtn = [&](const char* name, const QString& tip, ActionGlyph glyph, auto slot) {
      auto* btn = new QToolButton(this);
      btn->setObjectName(name);
      btn->setProperty("toolspaceHeaderBtn", true);
      btn->setProperty("toolspaceActionGlyph", static_cast<int>(glyph));
      btn->setToolTip(tip);
      btn->setIconSize(QSize(13, 13));
      btn->setFixedSize(22, 22);
      btn->setCursor(Qt::PointingHandCursor);
      connect(btn, &QToolButton::clicked, dock, slot);
      return btn;
    };

    m_FloatBtn = makeBtn("toolspaceFloatBtn", floatTip, ActionGlyph::DockFloat,
                         [dock] { dock->setFloating(!dock->isFloating()); });
    m_CloseBtn = makeBtn("toolspaceCloseBtn", closeTip, ActionGlyph::DockClose,
                         [dock] { dock->close(); });

    row->addWidget(m_Emblem);
    row->addWidget(m_Title, 1);
    row->addWidget(m_FloatBtn);
    row->addWidget(m_CloseBtn);

    ApplyTheme(!qApp->property("cadLightTheme").toBool());
  }

  void ApplyTheme(bool dark) {
    const ActionGlyph glyph = m_EmblemKind == DockEmblem::Properties ? ActionGlyph::PropertiesEmblem
        : m_EmblemKind == DockEmblem::Reports ? ActionGlyph::ReportsEmblem
        : m_EmblemKind == DockEmblem::Layers ? ActionGlyph::LayersEmblem
        : m_EmblemKind == DockEmblem::Alignment ? ActionGlyph::AlignmentEmblem
        : ActionGlyph::TitleEmblem;
    m_Emblem->setPixmap(RenderActionIcon(glyph, dark).pixmap(14, 14));
    m_FloatBtn->setIcon(MakeStatefulActionIcon(ActionGlyph::DockFloat, dark));
    m_CloseBtn->setIcon(MakeStatefulActionIcon(ActionGlyph::DockClose, dark));
    setStyleSheet(QtApplyTheme(dark ? QString::fromLatin1(R"(
      QWidget#toolspaceTitleBar {
        background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 @n4@, stop:1 @n3@);
        border: 0;
        border-bottom: 1px solid @n5@;
        border-radius: 5px 5px 0 0;
      }
      QLabel#toolspaceTitleLabel {
        color: @n19@;
        font-size: 11.5px;
        font-weight: 600;
        background: transparent;
      }
      QToolButton[toolspaceHeaderBtn="true"] {
        background: transparent;
        border: 1px solid transparent;
        border-radius: 4px;
        padding: 0;
      }
      QToolButton[toolspaceHeaderBtn="true"]:hover {
        background: @n5@;
        border-color: @n7@;
      }
      QToolButton#toolspaceCloseBtn:hover {
        background: rgba(196, 43, 28, 175);
        border-color: #c42b1c;
      }
    )") : QString::fromLatin1(R"(
      QWidget#toolspaceTitleBar {
        background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 @n2@, stop:1 @n3@);
        border: 0;
        border-bottom: 1px solid @n4@;
        border-radius: 5px 5px 0 0;
      }
      QLabel#toolspaceTitleLabel {
        color: @n19@;
        font-size: 11.5px;
        font-weight: 600;
        background: transparent;
      }
      QToolButton[toolspaceHeaderBtn="true"] {
        background: transparent;
        border: 1px solid transparent;
        border-radius: 4px;
        padding: 0;
      }
      QToolButton[toolspaceHeaderBtn="true"]:hover {
        background: @n3@;
        border-color: @n6@;
      }
      QToolButton#toolspaceCloseBtn:hover {
        background: #d94133;
        border-color: #c42b1c;
      }
    )"), dark));
  }

 private:
  QDockWidget* m_Dock = nullptr;
  DockEmblem m_EmblemKind = DockEmblem::Toolspace;
  QLabel* m_Emblem = nullptr;
  QLabel* m_Title = nullptr;
  QToolButton* m_FloatBtn = nullptr;
  QToolButton* m_CloseBtn = nullptr;
};

class ToolspaceSelectionFooter final : public QFrame {
 public:
  ToolspaceSelectionFooter(QWidget* parent, QTabWidget* tabs,
                           std::function<SelectionSummary(QTreeWidget*, QTreeWidgetItem*)> describe)
      : QFrame(parent), m_Tabs(tabs), m_Describe(std::move(describe)) {
    setObjectName("toolspaceSelectionFooter");
    setProperty("toolspaceFooter", true);
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(12, 8, 12, 9);
    root->setSpacing(6);

    auto* headerRow = new QHBoxLayout;
    headerRow->setContentsMargins(0, 0, 0, 0);
    headerRow->setSpacing(6);

    m_Title = new QLabel(this);
    m_Title->setObjectName("toolspaceFooterTitle");
    m_Title->setMinimumWidth(0);

    m_Subtitle = new QLabel(this);
    m_Subtitle->setObjectName("toolspaceFooterSubtitle");
    m_Subtitle->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

    headerRow->addWidget(m_Title, 1);
    headerRow->addWidget(m_Subtitle);
    root->addLayout(headerRow);

    m_ActionRowHost = new QWidget(this);
    m_ActionRowHost->setAttribute(Qt::WA_TranslucentBackground);
    m_ActionLayout = new QHBoxLayout(m_ActionRowHost);
    m_ActionLayout->setContentsMargins(0, 0, 0, 0);
    m_ActionLayout->setSpacing(4);
    root->addWidget(m_ActionRowHost);

    Refresh();
  }

  void Refresh() {
    while (QLayoutItem* item = m_ActionLayout->takeAt(0)) {
      if (QWidget* w = item->widget()) {
        w->hide();
        w->setParent(nullptr);
        w->deleteLater();
      }
      delete item;
    }

    QTreeWidget* activeTree = ActiveTree();
    QTreeWidgetItem* current = activeTree ? activeTree->currentItem() : nullptr;
    for (auto* item = current; item; item = item->parent()) {
      if (item->isHidden()) {
        current = nullptr;
        break;
      }
    }
    SelectionSummary summary;
    if (m_Describe) summary = m_Describe(activeTree, current);

    if (summary.title.isEmpty() && summary.actions.empty()) {
      m_Title->setText("Right-click any item for actions");
      m_Title->setProperty("toolspaceFooterMuted", true);
      m_Subtitle->setText({});
      m_Subtitle->hide();
      m_ActionRowHost->hide();
    } else {
      m_Title->setText(summary.title);
      m_Title->setProperty("toolspaceFooterMuted", false);
      if (summary.subtitle.isEmpty()) {
        m_Subtitle->hide();
      } else {
        m_Subtitle->setText(summary.subtitle);
        m_Subtitle->show();
      }
      if (summary.actions.empty()) {
        m_ActionRowHost->hide();
      } else {
        m_ActionRowHost->show();
        for (const auto& action : summary.actions) {
          auto* btn = new QPushButton(action.label, m_ActionRowHost);
          btn->setProperty("toolspaceQuickAction", true);
          btn->setProperty("toolspaceQuickPrimary", action.primary);
          btn->setToolTip(action.toolTip.isEmpty() ? action.label : action.toolTip);
          btn->setEnabled(action.enabled);
          btn->setMinimumWidth(0);
          btn->setCursor(Qt::PointingHandCursor);
          if (action.trigger) {
            connect(btn, &QPushButton::clicked, btn, [fn = action.trigger] { fn(); });
          }
          m_ActionLayout->addWidget(btn, 1);
        }
      }
    }
    m_Title->style()->unpolish(m_Title);
    m_Title->style()->polish(m_Title);
  }

 private:
  QTreeWidget* ActiveTree() const {
    if (!m_Tabs) return nullptr;
    QWidget* page = m_Tabs->currentWidget();
    return page ? page->findChild<QTreeWidget*>() : nullptr;
  }

  QTabWidget* m_Tabs = nullptr;
  std::function<SelectionSummary(QTreeWidget*, QTreeWidgetItem*)> m_Describe;
  QLabel* m_Title = nullptr;
  QLabel* m_Subtitle = nullptr;
  QWidget* m_ActionRowHost = nullptr;
  QHBoxLayout* m_ActionLayout = nullptr;
};

class FilterEscapeHandler final : public QObject {
 public:
  explicit FilterEscapeHandler(QLineEdit* edit, QTreeWidget* tree)
      : QObject(edit), m_Edit(edit), m_Tree(tree) {}

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override {
    if (watched == m_Edit && event->type() == QEvent::KeyPress) {
      const auto* key = static_cast<QKeyEvent*>(event);
      if (key->key() == Qt::Key_Escape) {
        if (!m_Edit->text().isEmpty()) {
          m_Edit->clear();
        }
        if (m_Tree) m_Tree->setFocus(Qt::OtherFocusReason);
        return true;
      }
      if (key->key() == Qt::Key_Down && m_Tree) {
        m_Tree->setFocus(Qt::OtherFocusReason);
        return true;
      }
    }
    return QObject::eventFilter(watched, event);
  }

 private:
  QLineEdit* m_Edit = nullptr;
  QTreeWidget* m_Tree = nullptr;
};

bool IsSubsequentTopLevelRoot(const QModelIndex& index) {
  return !index.parent().isValid() && index.row() > 0 &&
         static_cast<RowKind>(index.data(kRoleRowKind).toUInt()) == RowKind::Root;
}

class ToolspaceItemDelegate final : public QStyledItemDelegate {
 public:
  using QStyledItemDelegate::QStyledItemDelegate;

  QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
    QSize s = QStyledItemDelegate::sizeHint(option, index);
    const auto rowKind = static_cast<RowKind>(index.data(kRoleRowKind).toUInt());
    int h = kLeafRowHeight;
    switch (rowKind) {
      case RowKind::Root:
        h = kRootRowHeight + (IsSubsequentTopLevelRoot(index) ? kSectionTopGap : 0);
        break;
      case RowKind::Category:
        h = kCategoryRowHeight;
        break;
      case RowKind::SubtleLeaf:
        h = kSubtleLeafRowHeight;
        break;
      case RowKind::EmptyState:
        h = kEmptyRowHeight;
        break;
      case RowKind::Leaf:
      case RowKind::Standard:
      default:
        h = kLeafRowHeight;
        break;
    }
    s.setHeight(h);
    return s;
  }

  void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
    const bool dark = !qApp->property("cadLightTheme").toBool();
    const PaletteColors colors = ColorsFor(dark);
    const auto* view = qobject_cast<const QAbstractItemView*>(option.widget);
    const bool selected = (view && view->selectionModel() && view->selectionModel()->isSelected(index)) ||
                          ((option.state & QStyle::State_Selected) != 0);
    const auto rowKind = static_cast<RowKind>(index.data(kRoleRowKind).toUInt());
    const QVariant countVar = index.data(kRoleBadgeCount);
    const int badgeCount = countVar.isValid() ? countVar.toInt() : -1;
    const QString tagText = index.data(kRoleTagText).toString();
    const auto tagTone = static_cast<TagTone>(index.data(kRoleTagTone).toUInt());

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    const int topOffset = IsSubsequentTopLevelRoot(index) ? kSectionTopGap : 0;
    const QRect rect = option.rect.adjusted(0, topOffset, 0, 0);
    int left = rect.left() + 3;
    int right = rect.right() - 12;

    // 1. Icon
    const QIcon icon = index.data(Qt::DecorationRole).value<QIcon>();
    if (!icon.isNull()) {
      const QRect iconRect(left, rect.top() + (rect.height() - kIconPx) / 2, kIconPx, kIconPx);
      icon.paint(painter, iconRect, Qt::AlignCenter,
                 selected ? QIcon::Selected : QIcon::Normal);
      left += kIconPx + 6;
    }

    // 2. Right-aligned count badge
    if (badgeCount >= 0 && right - left > 28) {
      const QString countStr = QString::number(badgeCount);
      QFont badgeFont = option.font;
      badgeFont.setPointSizeF(std::max(7.5, option.font.pointSizeF() - 1.2));
      badgeFont.setWeight(badgeCount > 0 ? QFont::DemiBold : QFont::Normal);
      const QFontMetrics badgeFm(badgeFont);
      const int textW = badgeFm.horizontalAdvance(countStr);

      if (badgeCount > 0) {
        const int pillW = std::max(18, textW + 10);
        const int pillH = 16;
        const QRect pillRect(right - pillW, rect.top() + (rect.height() - pillH) / 2, pillW, pillH);
        painter->setBrush(selected ? colors.badgeSelectedBg : colors.badgeBg);
        painter->setPen(QPen(selected ? colors.badgeSelectedBorder : colors.badgeBorder, 1.0));
        painter->drawRoundedRect(QRectF(pillRect).adjusted(0.5, 0.5, -0.5, -0.5), 7.5, 7.5);
        painter->setFont(badgeFont);
        painter->setPen(selected ? colors.badgeSelectedText : colors.badgeText);
        painter->drawText(pillRect, Qt::AlignCenter, countStr);
        right = pillRect.left() - 6;
      } else {
        const int numW = std::max(18, textW + 10);
        const QRect numRect(right - numW, rect.top(), numW, rect.height());
        painter->setFont(badgeFont);
        painter->setPen(selected ? colors.badgeSelectedText : colors.badgeZeroText);
        painter->drawText(numRect, Qt::AlignCenter, countStr);
        right = numRect.left() - 6;
      }
    }

    // 3. Optional inline status tag pill (e.g., "current", "read-only", "link", "active")
    QFont tagFont = option.font;
    tagFont.setPointSizeF(std::max(7.5, option.font.pointSizeF() - 1.4));
    tagFont.setWeight(QFont::DemiBold);
    const QFontMetrics tagFm(tagFont);
    const int tagW = tagText.isEmpty() ? 0 : (tagFm.horizontalAdvance(tagText) + 10);
    const int tagReserve = tagText.isEmpty() ? 0 : (tagW + 6);

    // 4. Label text
    QFont labelFont = option.font;
    QColor labelColor = colors.textLeaf;
    switch (rowKind) {
      case RowKind::Root:
        labelFont.setWeight(QFont::DemiBold);
        labelColor = colors.textRoot;
        break;
      case RowKind::Category:
        labelFont.setWeight(QFont::Medium);
        labelColor = colors.textCategory;
        break;
      case RowKind::SubtleLeaf:
        labelFont.setWeight(QFont::Normal);
        labelColor = colors.textSubtleLeaf;
        break;
      case RowKind::EmptyState:
        labelFont.setItalic(true);
        labelColor = colors.textEmpty;
        break;
      case RowKind::Leaf:
      case RowKind::Standard:
      default:
        labelFont.setWeight(QFont::Normal);
        labelColor = colors.textLeaf;
        break;
    }
    if (selected) labelColor = colors.textSelected;

    const int availForText = std::max(0, right - left - (tagText.isEmpty() ? 0 : tagReserve));
    const QString fullText = index.data(Qt::DisplayRole).toString();
    const QFontMetrics labelFm(labelFont);
    const QString elided = labelFm.elidedText(fullText, Qt::ElideRight, availForText);
    const int drawnTextW = std::min(availForText, labelFm.horizontalAdvance(elided));

    painter->setFont(labelFont);
    painter->setPen(labelColor);
    painter->drawText(QRect(left, rect.top(), availForText, rect.height()),
                      Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine, elided);

    if (!tagText.isEmpty() && left + drawnTextW + 6 + tagW <= right + 2) {
      const int pillH = 16;
      const QRect tagRect(left + drawnTextW + 6, rect.top() + (rect.height() - pillH) / 2, tagW, pillH);
      QColor bg = colors.tagNeutralBg;
      QColor border = colors.tagNeutralBorder;
      QColor fg = colors.tagNeutralText;
      if (tagTone == TagTone::Accent) {
        bg = colors.tagAccentBg;
        border = colors.tagAccentBorder;
        fg = colors.tagAccentText;
      } else if (tagTone == TagTone::Info) {
        bg = colors.tagInfoBg;
        border = colors.tagInfoBorder;
        fg = colors.tagInfoText;
      }
      painter->setBrush(bg);
      painter->setPen(QPen(border, 1.0));
      painter->drawRoundedRect(QRectF(tagRect).adjusted(0.5, 0.5, -0.5, -0.5), 3.5, 3.5);
      painter->setFont(tagFont);
      painter->setPen(fg);
      painter->drawText(tagRect, Qt::AlignCenter, tagText);
    }

    painter->restore();
  }
};

class ToolspaceTreeWidget final : public QTreeWidget {
 public:
  explicit ToolspaceTreeWidget(QWidget* parent = nullptr) : QTreeWidget(parent) {
    setHeaderHidden(true);
    setUniformRowHeights(false);
    setIndentation(16);
    setIconSize(QSize(kIconPx, kIconPx));
    setRootIsDecorated(true);
    setAnimated(false);
    setMouseTracking(true);
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setTextElideMode(Qt::ElideRight);
    setMinimumWidth(0);
    setContextMenuPolicy(Qt::CustomContextMenu);
    setItemDelegate(new ToolspaceItemDelegate(this));
    ClearNativeHighlight();
  }

  void ClearNativeHighlight() {
    QPalette pal = palette();
    pal.setColor(QPalette::Active, QPalette::Highlight, Qt::transparent);
    pal.setColor(QPalette::Inactive, QPalette::Highlight, Qt::transparent);
    pal.setColor(QPalette::Disabled, QPalette::Highlight, Qt::transparent);
    setPalette(pal);
  }

  void RememberPreFilterExpansion() {
    if (m_SavedExpansionValid) return;
    m_SavedExpansion.clear();
    for (QTreeWidgetItemIterator it(this); *it; ++it) {
      if ((*it)->isExpanded()) m_SavedExpansion.insert(ItemPath(*it));
    }
    m_SavedExpansionValid = true;
  }

  void RestorePreFilterExpansion() {
    if (!m_SavedExpansionValid) return;
    for (QTreeWidgetItemIterator it(this); *it; ++it) {
      (*it)->setExpanded(m_SavedExpansion.contains(ItemPath(*it)));
    }
    m_SavedExpansion.clear();
    m_SavedExpansionValid = false;
  }

 protected:
  void mouseMoveEvent(QMouseEvent* event) override {
    const QModelIndex next = indexAt(event->position().toPoint());
    const QModelIndex prev = m_HoveredIndex;
    if (next != prev) {
      m_HoveredIndex = next;
      if (prev.isValid()) viewport()->update(FullRowRect(prev));
      if (m_HoveredIndex.isValid()) viewport()->update(FullRowRect(m_HoveredIndex));
    }
    QTreeWidget::mouseMoveEvent(event);
  }

  void leaveEvent(QEvent* event) override {
    if (m_HoveredIndex.isValid()) {
      const QModelIndex prev = m_HoveredIndex;
      m_HoveredIndex = QPersistentModelIndex();
      viewport()->update(FullRowRect(prev));
    }
    QTreeWidget::leaveEvent(event);
  }

  void drawRow(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
    const bool dark = !qApp->property("cadLightTheme").toBool();
    const PaletteColors colors = ColorsFor(dark);
    const bool selected = selectionModel() && selectionModel()->isSelected(index);
    const bool hovered = (index == m_HoveredIndex);
    const auto rowKind = static_cast<RowKind>(index.data(kRoleRowKind).toUInt());
    const bool interactive = rowKind != RowKind::EmptyState;
    const bool subRoot = IsSubsequentTopLevelRoot(index);
    const int topOffset = subRoot ? kSectionTopGap : 0;

    const QRect fullRow(0, option.rect.top(), viewport()->width(), option.rect.height());
    const QRect bodyRow = fullRow.adjusted(0, topOffset, 0, 0);

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    if (subRoot) {
      const qreal sepY = fullRow.top() + 3.5;
      painter->setPen(QPen(colors.sectionDivider, 1.0));
      painter->drawLine(QPointF(6.0, sepY), QPointF(viewport()->width() - 8.0, sepY));
    }

    if (rowKind == RowKind::Root) {
      const QRectF card = QRectF(bodyRow).adjusted(2.0, 2.0, -6.0, -2.0);
      if (selected) {
        painter->setBrush(colors.selectedBg);
        painter->setPen(QPen(colors.selectedBorder, 1.0));
        painter->drawRoundedRect(card.adjusted(0.5, 0.5, -0.5, -0.5), 5.0, 5.0);
        painter->setPen(Qt::NoPen);
        painter->setBrush(colors.accent);
        painter->drawRoundedRect(QRectF(card.left(), card.top() + 4.0, 2.5, std::max(4.0, card.height() - 8.0)), 1.25, 1.25);
      } else {
        painter->setBrush(hovered ? (QColor(QtNeutral(dark, 4, 2))) : colors.rootCardBg);
        painter->setPen(QPen(colors.rootCardBorder, 1.0));
        painter->drawRoundedRect(card.adjusted(0.5, 0.5, -0.5, -0.5), 5.0, 5.0);
      }
    } else if (rowKind == RowKind::EmptyState) {
      const QRectF card = QRectF(bodyRow).adjusted(2.0, 2.0, -6.0, -2.0);
      painter->setBrush(QColor(QtNeutral(dark, 3, 2)));
      painter->setPen(QPen(QColor(QtNeutral(dark, 5, 3)), 1.0, Qt::DashLine));
      painter->drawRoundedRect(card.adjusted(0.5, 0.5, -0.5, -0.5), 5.0, 5.0);
    } else if (interactive && (selected || hovered)) {
      const QRectF pill = QRectF(bodyRow).adjusted(2.0, 1.0, -6.0, -1.0);
      if (selected) {
        painter->setBrush(colors.selectedBg);
        painter->setPen(QPen(colors.selectedBorder, 1.0));
        painter->drawRoundedRect(pill.adjusted(0.5, 0.5, -0.5, -0.5), 4.5, 4.5);
        painter->setPen(Qt::NoPen);
        painter->setBrush(colors.accent);
        const QRectF accentBar(pill.left(), pill.top() + 3.0, 2.5, std::max(4.0, pill.height() - 6.0));
        painter->drawRoundedRect(accentBar, 1.25, 1.25);
      } else {
        painter->setPen(Qt::NoPen);
        painter->setBrush(colors.hoverBg);
        painter->drawRoundedRect(pill, 4.5, 4.5);
      }
    }
    painter->restore();

    QStyleOptionViewItem rowOpt = option;
    rowOpt.state &= ~(QStyle::State_Selected | QStyle::State_HasFocus | QStyle::State_MouseOver);
    QTreeWidget::drawRow(painter, rowOpt, index);
  }

  void drawBranches(QPainter* painter, const QRect& rect, const QModelIndex& index) const override {
    if (rect.isEmpty()) return;
    const bool dark = !qApp->property("cadLightTheme").toBool();
    const PaletteColors colors = ColorsFor(dark);
    const int indent = indentation();
    const bool selected = selectionModel() && selectionModel()->isSelected(index);
    const bool hovered = (index == m_HoveredIndex);
    const int topOffset = IsSubsequentTopLevelRoot(index) ? kSectionTopGap : 0;
    const QRect bodyRect = rect.adjusted(0, topOffset, 0, 0);

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    // Subtle vertical indent guides for nested levels (skip root level 0).
    int depth = 0;
    for (QModelIndex p = index.parent(); p.isValid(); p = p.parent()) ++depth;
    if (depth > 0 && indent > 0) {
      QColor guide = colors.guideLine;
      if (selected) guide.setAlpha(90);
      painter->setPen(QPen(guide, 1.0));
      for (int level = 0; level < depth; ++level) {
        const qreal gx = rect.left() + level * indent + indent * 0.5 + 3.5;
        if (gx < rect.right() - indent) {
          painter->drawLine(QPointF(gx, rect.top()), QPointF(gx, rect.bottom() + 1));
        }
      }
    }

    // Minimal vector disclosure chevron for expandable items.
    if (model() && model()->hasChildren(index)) {
      const QRect chevBox(bodyRect.right() - indent + 1, bodyRect.top(), indent, bodyRect.height());
      const QPointF c = QRectF(chevBox).center() + QPointF(2.0, 0.0);
      QColor chevColor = colors.chevron;
      if (selected) chevColor = colors.accent;
      else if (hovered) chevColor = colors.chevronHover;
      painter->setPen(QPen(chevColor, 1.35, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
      painter->setBrush(Qt::NoBrush);
      QPainterPath path;
      if (isExpanded(index)) {
        path.moveTo(c.x() - 3.2, c.y() - 1.5);
        path.lineTo(c.x(), c.y() + 1.8);
        path.lineTo(c.x() + 3.2, c.y() - 1.5);
      } else {
        path.moveTo(c.x() - 1.5, c.y() - 3.2);
        path.lineTo(c.x() + 1.8, c.y());
        path.lineTo(c.x() - 1.5, c.y() + 3.2);
      }
      painter->drawPath(path);
    }

    painter->restore();
  }

  void paintEvent(QPaintEvent* event) override {
    QTreeWidget::paintEvent(event);
    if (qApp->property("cadLightTheme").toBool()) return;
    // Draw GoSurvey's rising topographic contour artwork cleanly in the open lower area only.
    QRegion openBackground(viewport()->rect());
    for (QTreeWidgetItemIterator it(this); *it; ++it) {
      if ((*it)->isHidden()) continue;
      const QRect row = visualItemRect(*it);
      if (row.isEmpty()) continue;
      openBackground -= QRect(0, row.top() - 1, viewport()->width(), row.height() + 2);
    }
    if (openBackground.isEmpty()) return;
    QPainter painter(viewport());
    painter.setClipRegion(openBackground);
    const qreal artWidth = viewport()->width() * 0.84;
    const qreal artHeight = artWidth * (120.0 / 220.0);
    const QRectF area(viewport()->width() - artWidth, viewport()->height() - artHeight, artWidth, artHeight);
    qtArtwork::DrawRisingContours(painter, area, 0.85);
  }

 private:
  QRect FullRowRect(const QModelIndex& index) const {
    const QRect r = visualRect(index);
    return r.isEmpty() ? QRect() : QRect(0, r.top(), viewport()->width(), r.height());
  }

  static QString ItemPath(const QTreeWidgetItem* item) {
    QStringList parts;
    for (; item; item = item->parent()) parts.prepend(item->text(0));
    return parts.join(QChar(0x1f));
  }

  QPersistentModelIndex m_HoveredIndex;
  QSet<QString> m_SavedExpansion;
  bool m_SavedExpansionValid = false;
};

QString ToolspaceStyleSheet(bool dark) {
  return QtApplyTheme(dark ? QString::fromLatin1(R"(
    QWidget#toolspaceContainer {
      background: @n3@;
    }
    QTabWidget#toolspaceTabs {
      background: @n3@;
      border: 0;
    }
    QTabWidget#toolspaceTabs::pane {
      border: 0;
      background: @n3@;
      margin: 0;
      padding: 0;
    }
    QWidget[toolspaceTabPage="true"] {
      background: @n3@;
    }
    QFrame[toolspaceTopZone="true"] {
      background: @n3@;
      border: 0;
      border-bottom: 1px solid @n5@;
    }
    QLineEdit[toolspaceFilter="true"] {
      background: @n2@;
      color: @n19@;
      border: 1px solid @n5@;
      border-radius: 5px;
      padding: 1px 6px 1px 4px;
      min-height: 23px;
      max-height: 23px;
      font-size: 11px;
      selection-background-color: @fill@;
      selection-color: white;
    }
    QLineEdit[toolspaceFilter="true"]:hover {
      border-color: @n7@;
    }
    QLineEdit[toolspaceFilter="true"]:focus {
      border: 1px solid @strong@;
      background: @n2@;
    }
    QToolButton[toolspaceToolBtn="true"] {
      background: transparent;
      border: 1px solid transparent;
      border-radius: 4px;
      padding: 0;
      min-width: 24px;
      max-width: 24px;
      min-height: 24px;
      max-height: 24px;
    }
    QToolButton[toolspaceToolBtn="true"]:hover {
      background: @n4@;
      border-color: @n6@;
    }
    QToolButton[toolspaceToolBtn="true"]:pressed {
      background: @tint@;
      border-color: @strong@;
    }
    QPushButton[toolspaceProjectAction="true"] {
      background: @n4@;
      color: @n18@;
      border: 1px solid @n5@;
      border-radius: 5px;
      padding: 2px 6px;
      min-height: 23px;
      font-size: 11px;
      font-weight: 500;
    }
    QPushButton[toolspaceProjectAction="true"]:hover {
      background: @n5@;
      border-color: @edge@;
      color: @n19@;
    }
    QPushButton[toolspaceProjectAction="true"]:pressed {
      background: @tint@;
      border-color: @strong@;
    }
    QPushButton[toolspaceProjectAction="true"]:disabled {
      background: @n3@;
      color: @n11@;
      border-color: @n4@;
    }
    QFrame[toolspaceFooter="true"] {
      background: @n3@;
      border: 0;
      border-top: 1px solid @n5@;
    }
    QLabel#toolspaceFooterTitle {
      color: @n19@;
      font-size: 11px;
      font-weight: 600;
      background: transparent;
    }
    QLabel#toolspaceFooterTitle[toolspaceFooterMuted="true"] {
      color: @n11@;
      font-weight: 400;
    }
    QLabel#toolspaceFooterSubtitle {
      color: @n14@;
      font-size: 10px;
      background: @n4@;
      border: 1px solid @n6@;
      border-radius: 3px;
      padding: 1px 5px;
    }
    QPushButton[toolspaceQuickAction="true"] {
      background: @n4@;
      color: @n18@;
      border: 1px solid @n6@;
      border-radius: 4px;
      padding: 3px 6px;
      min-height: 22px;
      font-size: 11px;
      font-weight: 500;
    }
    QPushButton[toolspaceQuickAction="true"]:hover {
      background: @n5@;
      border-color: @edge@;
      color: @n19@;
    }
    QPushButton[toolspaceQuickAction="true"]:pressed {
      background: @tint@;
      border-color: @strong@;
    }
    QPushButton[toolspaceQuickAction="true"][toolspaceQuickPrimary="true"] {
      background: rgba(242, 155, 68, 34);
      color: @onTint@;
      border: 1px solid rgba(242, 155, 68, 105);
      font-weight: 600;
    }
    QPushButton[toolspaceQuickAction="true"][toolspaceQuickPrimary="true"]:hover {
      background: rgba(242, 155, 68, 56);
      border-color: @strong@;
      color: #fff4e6;
    }
    QPushButton[toolspaceQuickAction="true"]:disabled {
      background: @n3@;
      color: @n11@;
      border-color: @n4@;
    }
    QTreeView[toolspaceTree="true"] {
      background: @n3@;
      border: 0;
      outline: 0;
      padding: 4px 2px 4px 6px;
      show-decoration-selected: 0;
    }
    QTreeView[toolspaceTree="true"] QScrollBar:vertical {
      background: transparent;
      width: 7px;
      margin: 4px 1px 4px 0;
    }
    QTreeView[toolspaceTree="true"] QScrollBar::handle:vertical {
      background: rgba(130, 148, 162, 85);
      min-height: 28px;
      border-radius: 3px;
      margin: 0;
    }
    QTreeView[toolspaceTree="true"] QScrollBar::handle:vertical:hover {
      background: rgba(164, 182, 196, 150);
    }
    QTreeView[toolspaceTree="true"] QScrollBar::add-line:vertical,
    QTreeView[toolspaceTree="true"] QScrollBar::sub-line:vertical,
    QTreeView[toolspaceTree="true"] QScrollBar::add-page:vertical,
    QTreeView[toolspaceTree="true"] QScrollBar::sub-page:vertical {
      background: transparent;
      height: 0;
    }
    QTreeView[toolspaceTree="true"]::item,
    QTreeView[toolspaceTree="true"]::item:selected,
    QTreeView[toolspaceTree="true"]::item:hover {
      background: transparent;
      border: 0;
      padding: 0;
    }
    QTreeView[toolspaceTree="true"]::branch,
    QTreeView[toolspaceTree="true"]::branch:selected,
    QTreeView[toolspaceTree="true"]::branch:hover {
      background: transparent;
      border: 0;
      border-image: none;
      image: none;
    }
  )") : QString::fromLatin1(R"(
    QWidget#toolspaceContainer {
      background: @n1@;
    }
    QTabWidget#toolspaceTabs {
      background: @n1@;
      border: 0;
    }
    QTabWidget#toolspaceTabs::pane {
      border: 0;
      background: @n1@;
      margin: 0;
      padding: 0;
    }
    QWidget[toolspaceTabPage="true"] {
      background: @n1@;
    }
    QFrame[toolspaceTopZone="true"] {
      background: @n1@;
      border: 0;
      border-bottom: 1px solid @n3@;
    }
    QLineEdit[toolspaceFilter="true"] {
      background: @n1@;
      color: @n19@;
      border: 1px solid @n4@;
      border-radius: 5px;
      padding: 1px 6px 1px 4px;
      min-height: 23px;
      max-height: 23px;
      font-size: 11px;
      selection-background-color: @fill@;
      selection-color: white;
    }
    QLineEdit[toolspaceFilter="true"]:hover {
      border-color: @n8@;
      background: @n1@;
    }
    QLineEdit[toolspaceFilter="true"]:focus {
      border: 1px solid @strong@;
      background: @n1@;
    }
    QToolButton[toolspaceToolBtn="true"] {
      background: transparent;
      border: 1px solid transparent;
      border-radius: 4px;
      padding: 0;
      min-width: 24px;
      max-width: 24px;
      min-height: 24px;
      max-height: 24px;
    }
    QToolButton[toolspaceToolBtn="true"]:hover {
      background: @n2@;
      border-color: @n5@;
    }
    QToolButton[toolspaceToolBtn="true"]:pressed {
      background: @tint@;
      border-color: @strong@;
    }
    QPushButton[toolspaceProjectAction="true"] {
      background: @n1@;
      color: @n18@;
      border: 1px solid @n4@;
      border-radius: 5px;
      padding: 2px 6px;
      min-height: 23px;
      font-size: 11px;
      font-weight: 500;
    }
    QPushButton[toolspaceProjectAction="true"]:hover {
      background: @hoverTint@;
      border-color: @edge@;
      color: @n19@;
    }
    QPushButton[toolspaceProjectAction="true"]:pressed {
      background: @tint@;
      border-color: @strong@;
    }
    QPushButton[toolspaceProjectAction="true"]:disabled {
      background: @n2@;
      color: @n9@;
      border-color: @n3@;
    }
    QFrame[toolspaceFooter="true"] {
      background: @n2@;
      border: 0;
      border-top: 1px solid @n3@;
    }
    QLabel#toolspaceFooterTitle {
      color: @n19@;
      font-size: 11px;
      font-weight: 600;
      background: transparent;
    }
    QLabel#toolspaceFooterTitle[toolspaceFooterMuted="true"] {
      color: @n11@;
      font-weight: 400;
    }
    QLabel#toolspaceFooterSubtitle {
      color: @n13@;
      font-size: 10px;
      background: @n2@;
      border: 1px solid @n4@;
      border-radius: 3px;
      padding: 1px 5px;
    }
    QPushButton[toolspaceQuickAction="true"] {
      background: @n1@;
      color: @n18@;
      border: 1px solid @n5@;
      border-radius: 4px;
      padding: 3px 6px;
      min-height: 22px;
      font-size: 11px;
      font-weight: 500;
    }
    QPushButton[toolspaceQuickAction="true"]:hover {
      background: @hoverTint@;
      border-color: @edge@;
      color: @n20@;
    }
    QPushButton[toolspaceQuickAction="true"]:pressed {
      background: @tint@;
      border-color: @strong@;
    }
    QPushButton[toolspaceQuickAction="true"][toolspaceQuickPrimary="true"] {
      background: @selection@;
      color: @linkHover@;
      border: 1px solid @edge@;
      font-weight: 600;
    }
    QPushButton[toolspaceQuickAction="true"][toolspaceQuickPrimary="true"]:hover {
      background: @selectionHover@;
      border-color: @strong@;
    }
    QPushButton[toolspaceQuickAction="true"]:disabled {
      background: @n2@;
      color: @n9@;
      border-color: @n3@;
    }
    QTreeView[toolspaceTree="true"] {
      background: @n1@;
      border: 0;
      outline: 0;
      padding: 4px 2px 4px 6px;
      show-decoration-selected: 0;
    }
    QTreeView[toolspaceTree="true"] QScrollBar:vertical {
      background: transparent;
      width: 7px;
      margin: 4px 1px 4px 0;
    }
    QTreeView[toolspaceTree="true"] QScrollBar::handle:vertical {
      background: rgba(100, 114, 128, 80);
      min-height: 28px;
      border-radius: 3px;
      margin: 0;
    }
    QTreeView[toolspaceTree="true"] QScrollBar::handle:vertical:hover {
      background: rgba(80, 94, 108, 145);
    }
    QTreeView[toolspaceTree="true"] QScrollBar::add-line:vertical,
    QTreeView[toolspaceTree="true"] QScrollBar::sub-line:vertical,
    QTreeView[toolspaceTree="true"] QScrollBar::add-page:vertical,
    QTreeView[toolspaceTree="true"] QScrollBar::sub-page:vertical {
      background: transparent;
      height: 0;
    }
    QTreeView[toolspaceTree="true"]::item,
    QTreeView[toolspaceTree="true"]::item:selected,
    QTreeView[toolspaceTree="true"]::item:hover {
      background: transparent;
      border: 0;
      padding: 0;
    }
    QTreeView[toolspaceTree="true"]::branch,
    QTreeView[toolspaceTree="true"]::branch:selected,
    QTreeView[toolspaceTree="true"]::branch:hover {
      background: transparent;
      border: 0;
      border-image: none;
      image: none;
    }
  )"), dark);
}

void ShowAllRecursive(QTreeWidgetItem* item) {
  item->setHidden(false);
  for (int i = 0; i < item->childCount(); ++i) ShowAllRecursive(item->child(i));
}

bool FilterItemRecursive(QTreeWidgetItem* item, const QString& needle) {
  const bool selfMatches = item->text(0).contains(needle, Qt::CaseInsensitive) ||
                           item->data(0, kRoleTagText).toString().contains(needle, Qt::CaseInsensitive);
  if (selfMatches) {
    ShowAllRecursive(item);
    return true;
  }
  bool childMatches = false;
  for (int i = 0; i < item->childCount(); ++i) {
    if (FilterItemRecursive(item->child(i), needle)) childMatches = true;
  }
  item->setHidden(!childMatches);
  if (childMatches) item->setExpanded(true);
  return childMatches;
}

QWidget* BuildTabPage(QWidget* parent, const char* pageObjectName, QTreeWidget* tree,
                      const QString& filterPlaceholder, const char* filterObjectName,
                      QLineEdit*& outFilter, QLayout* topActionRow = nullptr) {
  auto* page = new QWidget(parent);
  page->setObjectName(pageObjectName);
  page->setProperty("toolspaceTabPage", true);
  auto* layout = new QVBoxLayout(page);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  auto* topZone = new QFrame(page);
  topZone->setProperty("toolspaceTopZone", true);
  auto* topCol = new QVBoxLayout(topZone);
  topCol->setContentsMargins(8, 3, 8, 7);
  topCol->setSpacing(6);

  if (topActionRow) topCol->addLayout(topActionRow);

  auto* filterRow = new QHBoxLayout;
  filterRow->setContentsMargins(0, 0, 0, 0);
  filterRow->setSpacing(4);

  auto* filterEdit = new QLineEdit(topZone);
  filterEdit->setObjectName(filterObjectName);
  filterEdit->setProperty("toolspaceFilter", true);
  filterEdit->setPlaceholderText(filterPlaceholder);
  filterEdit->setClearButtonEnabled(false);
  filterEdit->setMinimumWidth(0);
  auto* searchAction = filterEdit->addAction(QIcon(), QLineEdit::LeadingPosition);
  searchAction->setObjectName("toolspaceSearchAction");
  auto* clearAction = filterEdit->addAction(QIcon(), QLineEdit::TrailingPosition);
  clearAction->setObjectName("toolspaceClearAction");
  clearAction->setToolTip("Clear filter (Esc)");
  clearAction->setVisible(false);
  QObject::connect(clearAction, &QAction::triggered, filterEdit, &QLineEdit::clear);
  QObject::connect(filterEdit, &QLineEdit::textChanged, clearAction,
                   [clearAction](const QString& text) { clearAction->setVisible(!text.isEmpty()); });
  filterEdit->installEventFilter(new FilterEscapeHandler(filterEdit, tree));
  outFilter = filterEdit;

  auto makeToolBtn = [&](const char* name, const char* tip, ActionGlyph glyph, auto slot) {
    auto* btn = new QToolButton(topZone);
    btn->setObjectName(name);
    btn->setProperty("toolspaceToolBtn", true);
    btn->setProperty("toolspaceActionGlyph", static_cast<int>(glyph));
    btn->setToolTip(tip);
    btn->setIconSize(QSize(kActionIconPx, kActionIconPx));
    btn->setCursor(Qt::PointingHandCursor);
    QObject::connect(btn, &QToolButton::clicked, tree, slot);
    return btn;
  };
  auto* expandBtn = makeToolBtn("toolspaceExpandAll", "Expand all", ActionGlyph::ExpandAll,
                                [tree] { tree->expandAll(); });
  auto* collapseBtn = makeToolBtn("toolspaceCollapseAll", "Collapse all", ActionGlyph::CollapseAll,
                                  [tree] { tree->collapseAll(); });

  filterRow->addWidget(filterEdit, 1);
  filterRow->addWidget(expandBtn);
  filterRow->addWidget(collapseBtn);
  topCol->addLayout(filterRow);

  QObject::connect(filterEdit, &QLineEdit::textChanged, tree, [tree](const QString& text) {
    ApplyTreeFilter(tree, text);
  });

  layout->addWidget(topZone);
  layout->addWidget(tree, 1);
  return page;
}

}  // namespace

QIcon NodeIcon(Glyph glyph, bool dark) {
  if (glyph == Glyph::None) return {};
  static QHash<quint32, QIcon> cache;
  const quint32 key = (static_cast<quint32>(glyph) << 1u) | (dark ? 1u : 0u);
  const auto found = cache.constFind(key);
  if (found != cache.constEnd()) return found.value();

  const QColor ink = QColor(QtNeutral(dark, 15));
  const QColor subtle = QColor(QtNeutral(dark, 10));
  const QColor amber = QColor(QtAccentFor(dark).strong);
  const QColor teal = dark ? QColor("#5ec4c0") : QColor("#187d7a");
  const QColor sky = dark ? QColor("#6ab0e8") : QColor("#256ba8");
  const QColor emerald = dark ? QColor("#67c78e") : QColor("#257e4c");
  const QColor coral = dark ? QColor("#e57b72") : QColor("#b83b32");

  const QIcon icon = RenderVectorIcon(kIconPx, [&](QPainter& p, qreal) {
    QPen stroke(ink, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(stroke);
    p.setBrush(Qt::NoBrush);

    switch (glyph) {
      case Glyph::Drawing: {
        QPainterPath sheet;
        sheet.moveTo(3.2, 2.0);
        sheet.lineTo(9.8, 2.0);
        sheet.lineTo(12.8, 5.0);
        sheet.lineTo(12.8, 14.0);
        sheet.lineTo(3.2, 14.0);
        sheet.closeSubpath();
        p.drawPath(sheet);
        p.setPen(QPen(amber, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(QPointF(9.8, 2.2), QPointF(9.8, 5.0));
        p.drawLine(QPointF(9.8, 5.0), QPointF(12.6, 5.0));
        p.drawLine(QPointF(5.5, 9.6), QPointF(10.5, 9.6));
        p.drawLine(QPointF(5.5, 11.6), QPointF(8.6, 11.6));
        break;
      }
      case Glyph::Project: {
        QPainterPath folder;
        folder.moveTo(2.0, 4.2);
        folder.lineTo(6.2, 4.2);
        folder.lineTo(7.6, 5.8);
        folder.lineTo(14.0, 5.8);
        folder.lineTo(14.0, 13.0);
        folder.lineTo(2.0, 13.0);
        folder.closeSubpath();
        p.drawPath(folder);
        p.setPen(QPen(amber, 1.4, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(4.4, 9.5), QPointF(11.6, 9.5));
        break;
      }
      case Glyph::Folder: {
        QPainterPath folder;
        folder.moveTo(2.0, 4.2);
        folder.lineTo(6.0, 4.2);
        folder.lineTo(7.4, 5.7);
        folder.lineTo(14.0, 5.7);
        folder.lineTo(14.0, 12.8);
        folder.lineTo(2.0, 12.8);
        folder.closeSubpath();
        p.drawPath(folder);
        break;
      }
      case Glyph::LinkedFolder: {
        p.setPen(QPen(subtle, 1.25, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath folder;
        folder.moveTo(2.0, 4.0);
        folder.lineTo(5.8, 4.0);
        folder.lineTo(7.1, 5.4);
        folder.lineTo(13.5, 5.4);
        folder.lineTo(13.5, 11.8);
        folder.lineTo(2.0, 11.8);
        folder.closeSubpath();
        p.drawPath(folder);
        p.setPen(QPen(sky, 1.4, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(8.5, 10.2), QPointF(12.2, 6.5));
        p.drawLine(QPointF(10.0, 6.5), QPointF(12.2, 6.5));
        p.drawLine(QPointF(12.2, 6.5), QPointF(12.2, 8.7));
        break;
      }
      case Glyph::SurveyPoints: {
        p.setPen(QPen(teal, 1.35, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(3.5, 3.5), QPointF(12.5, 12.5));
        p.drawLine(QPointF(12.5, 3.5), QPointF(3.5, 12.5));
        p.setPen(QPen(amber, 1.2));
        p.setBrush(QColor(QtNeutral(dark, 3, 1)));
        p.drawEllipse(QPointF(8.0, 8.0), 2.1, 2.1);
        break;
      }
      case Glyph::PointGroups: {
        p.setPen(QPen(teal, 1.3));
        p.drawEllipse(QPointF(5.2, 5.4), 1.8, 1.8);
        p.drawEllipse(QPointF(10.8, 5.8), 1.8, 1.8);
        p.drawEllipse(QPointF(7.8, 10.8), 1.8, 1.8);
        break;
      }
      case Glyph::Surface: {
        p.setPen(QPen(teal, 1.3, Qt::SolidLine, Qt::RoundCap));
        QPainterPath w1;
        w1.moveTo(2.0, 6.4);
        w1.cubicTo(5.0, 3.2, 8.2, 8.8, 14.0, 4.4);
        p.drawPath(w1);
        p.setPen(QPen(amber, 1.35, Qt::SolidLine, Qt::RoundCap));
        QPainterPath w2;
        w2.moveTo(2.0, 9.6);
        w2.cubicTo(5.2, 6.4, 8.6, 11.8, 14.0, 7.8);
        p.drawPath(w2);
        p.setPen(QPen(teal, 1.2, Qt::SolidLine, Qt::RoundCap));
        QPainterPath w3;
        w3.moveTo(2.4, 12.6);
        w3.cubicTo(5.8, 9.8, 9.2, 13.8, 13.8, 11.0);
        p.drawPath(w3);
        break;
      }
      case Glyph::SurfaceSub:
      case Glyph::Contour: {
        p.setPen(QPen(subtle, 1.2, Qt::SolidLine, Qt::RoundCap));
        QPainterPath w1;
        w1.moveTo(2.6, 6.6);
        w1.cubicTo(5.6, 4.0, 9.2, 8.6, 13.4, 5.4);
        p.drawPath(w1);
        QPainterPath w2;
        w2.moveTo(2.6, 10.4);
        w2.cubicTo(5.8, 7.8, 9.4, 12.2, 13.4, 9.2);
        p.drawPath(w2);
        break;
      }
      case Glyph::Mask: {
        p.setPen(QPen(subtle, 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawRoundedRect(QRectF(2.8, 3.2, 10.4, 9.6), 1.6, 1.6);
        p.drawLine(QPointF(5.0, 10.6), QPointF(11.0, 5.4));
        break;
      }
      case Glyph::Watershed: {
        p.setPen(QPen(subtle, 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath drop;
        drop.moveTo(8.0, 2.6);
        drop.cubicTo(11.2, 6.6, 12.0, 8.8, 12.0, 10.0);
        drop.cubicTo(12.0, 12.2, 10.2, 13.6, 8.0, 13.6);
        drop.cubicTo(5.8, 13.6, 4.0, 12.2, 4.0, 10.0);
        drop.cubicTo(4.0, 8.8, 4.8, 6.6, 8.0, 2.6);
        p.drawPath(drop);
        break;
      }
      case Glyph::Boundary: {
        p.setPen(QPen(subtle, 1.2, Qt::DashLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath poly;
        poly.moveTo(3.4, 4.2);
        poly.lineTo(12.4, 3.2);
        poly.lineTo(13.0, 11.4);
        poly.lineTo(4.2, 12.8);
        poly.closeSubpath();
        p.drawPath(poly);
        break;
      }
      case Glyph::Breakline: {
        p.setPen(QPen(subtle, 1.25, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath zig;
        zig.moveTo(2.6, 11.4);
        zig.lineTo(6.2, 5.2);
        zig.lineTo(9.8, 9.6);
        zig.lineTo(13.4, 4.2);
        p.drawPath(zig);
        break;
      }
      case Glyph::GridDem: {
        p.setPen(QPen(subtle, 1.15, Qt::SolidLine, Qt::RoundCap));
        p.drawRoundedRect(QRectF(2.8, 2.8, 10.4, 10.4), 1.2, 1.2);
        p.drawLine(QPointF(6.3, 2.8), QPointF(6.3, 13.2));
        p.drawLine(QPointF(9.7, 2.8), QPointF(9.7, 13.2));
        p.drawLine(QPointF(2.8, 6.3), QPointF(13.2, 6.3));
        p.drawLine(QPointF(2.8, 9.7), QPointF(13.2, 9.7));
        break;
      }
      case Glyph::DrawingObjects: {
        p.setPen(QPen(subtle, 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawEllipse(QPointF(6.0, 6.4), 3.0, 3.0);
        p.drawRect(QRectF(7.6, 7.8, 5.2, 5.0));
        break;
      }
      case Glyph::EditTool: {
        p.setPen(QPen(subtle, 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath penPath;
        penPath.moveTo(3.4, 12.6);
        penPath.lineTo(4.4, 9.4);
        penPath.lineTo(10.6, 3.2);
        penPath.lineTo(12.8, 5.4);
        penPath.lineTo(6.6, 11.6);
        penPath.closeSubpath();
        p.drawPath(penPath);
        break;
      }
      case Glyph::QueryFilter: {
        p.setPen(QPen(subtle, 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath funnel;
        funnel.moveTo(2.8, 3.4);
        funnel.lineTo(13.2, 3.4);
        funnel.lineTo(9.2, 8.0);
        funnel.lineTo(9.2, 12.4);
        funnel.lineTo(6.8, 11.2);
        funnel.lineTo(6.8, 8.0);
        funnel.closeSubpath();
        p.drawPath(funnel);
        break;
      }
      case Glyph::Commands: {
        p.setPen(QPen(subtle, 1.25, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath prompt;
        prompt.moveTo(3.4, 4.6);
        prompt.lineTo(6.8, 8.0);
        prompt.lineTo(3.4, 11.4);
        p.drawPath(prompt);
        p.drawLine(QPointF(8.4, 11.2), QPointF(12.6, 11.2));
        break;
      }
      case Glyph::Blocks:
      case Glyph::BlockItem: {
        const qreal inset = (glyph == Glyph::BlockItem) ? 1.0 : 0.0;
        const QPointF top(8.0, 2.2 + inset);
        const QPointF left(3.0 + inset * 0.7, 5.1 + inset * 0.4);
        const QPointF right(13.0 - inset * 0.7, 5.1 + inset * 0.4);
        const QPointF mid(8.0, 8.0);
        const QPointF botL(3.0 + inset * 0.7, 10.9 - inset * 0.4);
        const QPointF botR(13.0 - inset * 0.7, 10.9 - inset * 0.4);
        const QPointF bot(8.0, 13.8 - inset);
        p.setPen(QPen(glyph == Glyph::Blocks ? sky : ink, 1.25, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath hex;
        hex.moveTo(top); hex.lineTo(right); hex.lineTo(botR); hex.lineTo(bot); hex.lineTo(botL); hex.lineTo(left); hex.closeSubpath();
        p.drawPath(hex);
        p.drawLine(left, mid);
        p.drawLine(right, mid);
        p.drawLine(mid, bot);
        break;
      }
      case Glyph::FeatureLines: {
        p.setPen(QPen(emerald, 1.35, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath poly;
        poly.moveTo(2.6, 11.8);
        poly.lineTo(6.4, 5.4);
        poly.lineTo(10.0, 9.2);
        poly.lineTo(13.4, 4.0);
        p.drawPath(poly);
        p.setBrush(emerald);
        for (const QPointF& pt : {QPointF(2.6, 11.8), QPointF(6.4, 5.4), QPointF(10.0, 9.2), QPointF(13.4, 4.0)}) {
          p.drawEllipse(pt, 1.3, 1.3);
        }
        break;
      }
      case Glyph::Alignments: {
        p.setPen(QPen(amber, 1.45, Qt::SolidLine, Qt::RoundCap));
        QPainterPath curve;
        curve.moveTo(2.6, 12.8);
        curve.cubicTo(3.2, 6.2, 12.8, 9.8, 13.4, 3.2);
        p.drawPath(curve);
        p.setPen(QPen(ink, 1.15, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(5.5, 7.6), QPointF(7.6, 9.4));
        p.drawLine(QPointF(8.6, 6.4), QPointF(10.7, 8.2));
        break;
      }
      case Glyph::Settings: {
        p.setPen(QPen(ink, 1.25, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(2.5, 4.5), QPointF(13.5, 4.5));
        p.drawLine(QPointF(2.5, 8.0), QPointF(13.5, 8.0));
        p.drawLine(QPointF(2.5, 11.5), QPointF(13.5, 11.5));
        p.setBrush(QColor(QtNeutral(dark, 4, 2)));
        p.setPen(QPen(amber, 1.35));
        p.drawEllipse(QPointF(5.6, 4.5), 1.7, 1.7);
        p.setPen(QPen(ink, 1.35));
        p.drawEllipse(QPointF(10.4, 8.0), 1.7, 1.7);
        p.drawEllipse(QPointF(6.4, 11.5), 1.7, 1.7);
        break;
      }
      case Glyph::TextStyle: {
        QFont f("Segoe UI");
        f.setPixelSize(11);
        f.setWeight(QFont::DemiBold);
        p.setFont(f);
        p.setPen(ink);
        p.drawText(QRectF(0.5, 0.5, 15.0, 15.0), Qt::AlignCenter, "Aa");
        break;
      }
      case Glyph::Layer: {
        p.setPen(QPen(sky, 1.25, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath top;
        top.moveTo(8.0, 2.6); top.lineTo(13.6, 5.6); top.lineTo(8.0, 8.6); top.lineTo(2.4, 5.6); top.closeSubpath();
        p.drawPath(top);
        p.setPen(QPen(ink, 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath mid;
        mid.moveTo(2.8, 8.5); mid.lineTo(8.0, 11.3); mid.lineTo(13.2, 8.5);
        p.drawPath(mid);
        QPainterPath bot;
        bot.moveTo(2.8, 11.1); bot.lineTo(8.0, 13.8); bot.lineTo(13.2, 11.1);
        p.drawPath(bot);
        break;
      }
      case Glyph::DimensionStyle: {
        p.setPen(QPen(ink, 1.2, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(3.0, 3.2), QPointF(3.0, 12.8));
        p.drawLine(QPointF(13.0, 3.2), QPointF(13.0, 12.8));
        p.setPen(QPen(amber, 1.3, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(3.2, 8.0), QPointF(12.8, 8.0));
        p.drawLine(QPointF(5.2, 6.2), QPointF(3.2, 8.0));
        p.drawLine(QPointF(5.2, 9.8), QPointF(3.2, 8.0));
        p.drawLine(QPointF(10.8, 6.2), QPointF(12.8, 8.0));
        p.drawLine(QPointF(10.8, 9.8), QPointF(12.8, 8.0));
        break;
      }
      case Glyph::MultileaderStyle: {
        p.setPen(QPen(amber, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(QPointF(3.0, 12.4), QPointF(8.0, 5.2));
        p.drawLine(QPointF(8.0, 5.2), QPointF(13.2, 5.2));
        p.drawLine(QPointF(3.0, 12.4), QPointF(5.6, 11.6));
        p.drawLine(QPointF(3.0, 12.4), QPointF(3.3, 9.8));
        p.setPen(QPen(ink, 1.2, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(9.2, 8.2), QPointF(13.2, 8.2));
        break;
      }
      case Glyph::TableStyle: {
        p.drawRoundedRect(QRectF(2.4, 3.0, 11.2, 10.0), 1.4, 1.4);
        p.drawLine(QPointF(2.4, 6.4), QPointF(13.6, 6.4));
        p.drawLine(QPointF(2.4, 9.7), QPointF(13.6, 9.7));
        p.drawLine(QPointF(6.8, 6.4), QPointF(6.8, 13.0));
        break;
      }
      case Glyph::PointStyle: {
        p.setPen(QPen(teal, 1.3, Qt::SolidLine, Qt::RoundCap));
        p.drawEllipse(QPointF(8.0, 8.0), 3.6, 3.6);
        p.drawLine(QPointF(8.0, 2.2), QPointF(8.0, 4.4));
        p.drawLine(QPointF(8.0, 11.6), QPointF(8.0, 13.8));
        p.drawLine(QPointF(2.2, 8.0), QPointF(4.4, 8.0));
        p.drawLine(QPointF(11.6, 8.0), QPointF(13.8, 8.0));
        break;
      }
      case Glyph::SurfaceStyle: {
        p.setPen(QPen(teal, 1.25, Qt::SolidLine, Qt::RoundCap));
        QPainterPath c1;
        c1.moveTo(2.2, 7.6);
        c1.cubicTo(5.0, 4.6, 8.2, 9.6, 13.6, 5.6);
        p.drawPath(c1);
        QPainterPath c2;
        c2.moveTo(2.2, 11.4);
        c2.cubicTo(5.2, 8.6, 8.4, 13.2, 13.6, 9.6);
        p.drawPath(c2);
        p.setBrush(amber);
        p.setPen(Qt::NoPen);
        p.drawEllipse(QPointF(11.6, 4.0), 2.1, 2.1);
        break;
      }
      case Glyph::PdfFile: {
        QPainterPath doc;
        doc.moveTo(3.4, 2.0);
        doc.lineTo(9.8, 2.0);
        doc.lineTo(12.6, 4.8);
        doc.lineTo(12.6, 14.0);
        doc.lineTo(3.4, 14.0);
        doc.closeSubpath();
        p.drawPath(doc);
        p.setPen(Qt::NoPen);
        p.setBrush(coral);
        p.drawRoundedRect(QRectF(4.8, 8.4, 6.4, 3.4), 1.0, 1.0);
        break;
      }
      case Glyph::PointCloudFile: {
        p.setPen(Qt::NoPen);
        p.setBrush(sky);
        for (const QPointF& pt : {QPointF(4.5, 5.2), QPointF(8.4, 3.6), QPointF(11.8, 5.8),
                                  QPointF(6.2, 8.4), QPointF(9.8, 8.0), QPointF(12.4, 10.0),
                                  QPointF(4.2, 11.2), QPointF(8.2, 11.8)}) {
          p.drawEllipse(pt, 1.25, 1.25);
        }
        break;
      }
      case Glyph::GenericFile: {
        QPainterPath doc;
        doc.moveTo(3.4, 2.0);
        doc.lineTo(9.8, 2.0);
        doc.lineTo(12.6, 4.8);
        doc.lineTo(12.6, 14.0);
        doc.lineTo(3.4, 14.0);
        doc.closeSubpath();
        p.drawPath(doc);
        p.setPen(QPen(subtle, 1.15, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(5.4, 8.0), QPointF(10.6, 8.0));
        p.drawLine(QPointF(5.4, 10.6), QPointF(9.0, 10.6));
        break;
      }
      case Glyph::Info: {
        p.setPen(QPen(subtle, 1.25));
        p.drawEllipse(QPointF(8.0, 8.0), 5.4, 5.4);
        p.setPen(QPen(subtle, 1.4, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(8.0, 7.6), QPointF(8.0, 11.0));
        p.setBrush(subtle);
        p.setPen(Qt::NoPen);
        p.drawEllipse(QPointF(8.0, 5.3), 0.9, 0.9);
        break;
      }
      case Glyph::None:
        break;
    }
  });
  cache.insert(key, icon);
  return icon;
}

void StyleItem(QTreeWidgetItem* item, Glyph glyph, RowKind kind, bool dark,
               int badgeCount, const QString& tagText, TagTone tagTone) {
  if (!item) return;
  item->setData(0, kRoleRowKind, static_cast<quint8>(kind));
  item->setData(0, kRoleGlyph, static_cast<quint8>(glyph));
  if (badgeCount >= 0) item->setData(0, kRoleBadgeCount, badgeCount);
  else item->setData(0, kRoleBadgeCount, QVariant());
  if (!tagText.isEmpty()) {
    item->setData(0, kRoleTagText, tagText);
    item->setData(0, kRoleTagTone, static_cast<quint8>(tagTone));
  } else {
    item->setData(0, kRoleTagText, QVariant());
    item->setData(0, kRoleTagTone, QVariant());
  }
  item->setIcon(0, NodeIcon(glyph, dark));
  if (kind == RowKind::EmptyState) {
    item->setFlags(item->flags() & ~Qt::ItemIsSelectable);
  }
  if (item->toolTip(0).isEmpty()) {
    QString tip = item->text(0);
    if (!tagText.isEmpty()) tip += " (" + tagText + ")";
    if (badgeCount >= 0) tip += QString(" — %1 %2").arg(badgeCount).arg(badgeCount == 1 ? "item" : "items");
    item->setToolTip(0, tip);
  }
}

void ApplyTreeFilter(QTreeWidget* tree, const QString& filterText) {
  if (!tree) return;
  auto* customTree = dynamic_cast<ToolspaceTreeWidget*>(tree);
  const QString needle = filterText.trimmed();
  if (needle.isEmpty()) {
    for (int i = 0; i < tree->topLevelItemCount(); ++i) ShowAllRecursive(tree->topLevelItem(i));
    if (customTree) customTree->RestorePreFilterExpansion();
    return;
  }
  if (customTree) customTree->RememberPreFilterExpansion();
  for (int i = 0; i < tree->topLevelItemCount(); ++i) FilterItemRecursive(tree->topLevelItem(i), needle);
}

void InstallDockTitleBar(QDockWidget* dock, const QString& title, DockEmblem emblem) {
  if (!dock) return;
  dock->setTitleBarWidget(new ToolspaceDockTitleBar(dock, title, emblem));
}

void ApplyDockTitleBarAppearance(QDockWidget* dock, bool dark) {
  if (!dock) return;
  if (auto* titleBar = dynamic_cast<ToolspaceDockTitleBar*>(dock->titleBarWidget())) {
    titleBar->ApplyTheme(dark);
  }
}

void RefreshSelectionFooter(QWidget* root) {
  if (!root) return;
  if (auto* footer = dynamic_cast<ToolspaceSelectionFooter*>(root->findChild<QFrame*>("toolspaceSelectionFooter"))) {
    footer->Refresh();
  }
}

void ApplyAppearance(QDockWidget* dock, bool dark) {
  if (!dock) return;
  if (auto* titleBar = dynamic_cast<ToolspaceDockTitleBar*>(dock->titleBarWidget())) {
    titleBar->ApplyTheme(dark);
  }
  QWidget* container = dock->widget();
  if (!container) return;
  container->setStyleSheet(ToolspaceStyleSheet(dark));
  if (auto* tabs = container->findChild<QTabWidget*>("toolspaceTabs")) {
    tabs->tabBar()->update();
  }
  const QIcon searchIcon = RenderActionIcon(ActionGlyph::Search, dark);
  const QIcon clearIcon = RenderActionIcon(ActionGlyph::ClearSearch, dark);
  for (auto* action : container->findChildren<QAction*>("toolspaceSearchAction")) {
    action->setIcon(searchIcon);
  }
  for (auto* action : container->findChildren<QAction*>("toolspaceClearAction")) {
    action->setIcon(clearIcon);
  }
  for (auto* btn : container->findChildren<QToolButton*>()) {
    const QVariant glyphVar = btn->property("toolspaceActionGlyph");
    if (!glyphVar.isValid()) continue;
    btn->setIcon(MakeStatefulActionIcon(static_cast<ActionGlyph>(glyphVar.toInt()), dark));
  }
  for (auto* btn : container->findChildren<QPushButton*>()) {
    const QVariant glyphVar = btn->property("toolspaceActionGlyph");
    if (!glyphVar.isValid()) continue;
    btn->setIcon(MakeStatefulActionIcon(static_cast<ActionGlyph>(glyphVar.toInt()), dark));
  }
  for (auto* tree : container->findChildren<QTreeWidget*>()) {
    if (auto* customTree = dynamic_cast<ToolspaceTreeWidget*>(tree)) customTree->ClearNativeHighlight();
    for (QTreeWidgetItemIterator it(tree); *it; ++it) {
      const QVariant glyphVar = (*it)->data(0, kRoleGlyph);
      if (glyphVar.isValid()) {
        (*it)->setIcon(0, NodeIcon(static_cast<Glyph>(glyphVar.toUInt()), dark));
      }
    }
    tree->viewport()->update();
  }
  RefreshSelectionFooter(container);
}

PanelWidgets BuildPanel(QWidget* parent, const PanelCallbacks& callbacks) {
  PanelWidgets out;
  auto* container = new QWidget(parent);
  container->setObjectName("toolspaceContainer");
  auto* outer = new QVBoxLayout(container);
  outer->setContentsMargins(0, 0, 0, 0);
  outer->setSpacing(0);
  out.container = container;

  auto* tabs = new ToolspaceTabWidget(container);
  tabs->setObjectName("toolspaceTabs");
  out.tabs = tabs;

  auto* footer = new ToolspaceSelectionFooter(container, tabs, callbacks.describeSelection);

  auto makeTree = [&](const char* name) {
    auto* tree = new ToolspaceTreeWidget(tabs);
    tree->setObjectName(name);
    tree->setProperty("toolspaceTree", true);
    if (callbacks.contextMenu) {
      QObject::connect(tree, &QWidget::customContextMenuRequested, tree,
                       [cb = callbacks.contextMenu, tree](const QPoint& pos) { cb(tree, pos); });
    }
    if (callbacks.itemActivated) {
      QObject::connect(tree, &QTreeWidget::itemDoubleClicked, tree,
                       [cb = callbacks.itemActivated](QTreeWidgetItem* item, int) { cb(item); });
    }
    QObject::connect(tree, &QTreeWidget::currentItemChanged, footer,
                     [footer](QTreeWidgetItem*, QTreeWidgetItem*) { footer->Refresh(); });
    return tree;
  };

  // Prospector is created first so it stays the dock's first tree (REQ-142).
  out.prospectorTree = makeTree("toolspaceProspectorTree");
  out.projectTree = makeTree("toolspaceProjectTree");
  out.settingsTree = makeTree("toolspaceSettingsTree");

  // Compact single-row Project action toolbar integrated inside the Project top chrome zone.
  auto* projectRow = new QHBoxLayout;
  projectRow->setContentsMargins(0, 0, 0, 0);
  projectRow->setSpacing(4);

  auto makeActionBtn = [&](const QString& label, const char* objName, const QString& tip,
                           ActionGlyph glyph, const std::function<void()>& cb) {
    auto* btn = new QPushButton(label, tabs);
    btn->setObjectName(objName);
    btn->setProperty("toolspaceProjectAction", true);
    btn->setProperty("toolspaceActionGlyph", static_cast<int>(glyph));
    btn->setIconSize(QSize(kActionIconPx, kActionIconPx));
    btn->setToolTip(tip);
    btn->setMinimumWidth(0);
    btn->setCursor(Qt::PointingHandCursor);
    if (cb) QObject::connect(btn, &QPushButton::clicked, btn, [cb] { cb(); });
    return btn;
  };

  out.refreshButton = makeActionBtn("Refresh", "toolspaceRefresh",
                                    "Refresh project files (REFRESH)",
                                    ActionGlyph::Refresh, callbacks.refreshProject);
  out.addPdfButton = makeActionBtn("Add PDF", "toolspaceAddPdf",
                                   "Add PDF to project… (ADDPDFTOPROJECT)",
                                   ActionGlyph::AddPdf, callbacks.addPdf);
  out.projectHealthButton = makeActionBtn("Health", "toolspaceProjectHealth",
                                          "Project Health — inspect missing links and project status (PROJECTHEALTH)",
                                          ActionGlyph::ProjectHealth, callbacks.projectHealth);
  projectRow->addWidget(out.refreshButton, 1);
  projectRow->addWidget(out.addPdfButton, 1);
  projectRow->addWidget(out.projectHealthButton, 1);

  QWidget* projectPage = BuildTabPage(tabs, "toolspaceProjectPage", out.projectTree,
                                      "Filter project…", "toolspaceProjectFilter",
                                      out.projectFilter, projectRow);
  QWidget* prospectorPage = BuildTabPage(tabs, "toolspaceProspectorPage", out.prospectorTree,
                                         "Filter drawing objects…", "toolspaceProspectorFilter",
                                         out.prospectorFilter);
  QWidget* settingsPage = BuildTabPage(tabs, "toolspaceSettingsPage", out.settingsTree,
                                       "Filter styles & settings…", "toolspaceSettingsFilter",
                                       out.settingsFilter);

  tabs->addTab(projectPage, "Project");
  tabs->addTab(prospectorPage, "Prospector");
  tabs->addTab(settingsPage, "Settings");

  QObject::connect(tabs, &QTabWidget::currentChanged, footer, [footer](int) { footer->Refresh(); });
  for (auto* filter : {out.projectFilter, out.prospectorFilter, out.settingsFilter}) {
    QObject::connect(filter, &QLineEdit::textChanged, footer, [footer] { footer->Refresh(); });
  }

  outer->addWidget(tabs, 1);
  outer->addWidget(footer);

  const bool dark = !qApp->property("cadLightTheme").toBool();
  container->setStyleSheet(ToolspaceStyleSheet(dark));
  const QIcon searchIcon = RenderActionIcon(ActionGlyph::Search, dark);
  const QIcon clearIcon = RenderActionIcon(ActionGlyph::ClearSearch, dark);
  for (auto* action : container->findChildren<QAction*>("toolspaceSearchAction")) action->setIcon(searchIcon);
  for (auto* action : container->findChildren<QAction*>("toolspaceClearAction")) action->setIcon(clearIcon);
  for (auto* btn : container->findChildren<QToolButton*>()) {
    const QVariant glyphVar = btn->property("toolspaceActionGlyph");
    if (glyphVar.isValid()) btn->setIcon(MakeStatefulActionIcon(static_cast<ActionGlyph>(glyphVar.toInt()), dark));
  }
  for (auto* btn : container->findChildren<QPushButton*>()) {
    const QVariant glyphVar = btn->property("toolspaceActionGlyph");
    if (glyphVar.isValid()) btn->setIcon(MakeStatefulActionIcon(static_cast<ActionGlyph>(glyphVar.toInt()), dark));
  }

  return out;
}

}  // namespace toolspace

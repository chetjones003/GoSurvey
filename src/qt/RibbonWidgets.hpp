#pragma once
// The drawing pieces of a ribbon, shared by the main window (EditorRibbon.cpp) and the PDF window (PdfRibbon.hpp): sizes,
// tabs, large buttons and the minimize arrow. Their colours are the `#ribbon` rules in QtAppearance.cpp.
#include "QtTheme.hpp"
#include <QApplication>
#include <QElapsedTimer>
#include <QIcon>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QStyleOptionToolButton>
#include <QStylePainter>
#include <QTabBar>
#include <QTabWidget>
#include <QToolButton>
#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>

inline constexpr int kRibbonTabBarHeight = 26;
inline constexpr int kRibbonPanelHeight = 86;
inline constexpr int kRibbonPageMargin = 4;  // the tray showing around the cards, on every side
inline constexpr int kRibbonPageHeight = kRibbonPanelHeight + 2 * kRibbonPageMargin;
// The tray's 1 px border is outside its page, and its top edge overlaps the tab bar by 1 px.
inline constexpr int kRibbonHeight = kRibbonTabBarHeight + kRibbonPageHeight + 1;
inline constexpr int kRibbonCompactHeaderHeight = 24;
inline constexpr int kRibbonCaptionBottomSpace = 2;
inline constexpr int kRibbonPanelGap = 5;
inline constexpr int kRibbonLargeIcon = 32;
inline constexpr int kRibbonLargeIconTop = 4;   // from the top of the card
inline constexpr int kRibbonLargeTextTop = 38;  // from the top of the card
inline constexpr int kRibbonPanelTopMargin = 2;

/// Draws a ribbon button's background, and its menu arrow when `option` has one; the button draws its own text and icon.
inline void DrawRibbonButtonFrame(QStylePainter& painter, QStyleOptionToolButton option) {
  option.text.clear();
  option.icon = QIcon();
  painter.drawComplexControl(QStyle::CC_ToolButton, option);
}

/// A large ribbon button, or a whole panel collapsed to one. Qt centres the icon and text together, so one-line and
/// two-line names would put their icons at different heights; this one pins both to the same lines on every card.
class RibbonLargeButton final : public QToolButton {
 public:
  RibbonLargeButton(QWidget* parent, int cardOffset) : QToolButton(parent), m_CardOffset(cardOffset) {}

 protected:
  void paintEvent(QPaintEvent*) override {
    QStylePainter painter(this);
    QStyleOptionToolButton option;
    initStyleOption(&option);
    const bool hasMenu = option.features.testFlag(QStyleOptionToolButton::HasMenu);
    option.features &= ~QStyleOptionToolButton::HasMenu;
    DrawRibbonButtonFrame(painter, option);

    const bool dark = !qApp->property("cadLightTheme").toBool();
    const bool hot = option.state.testFlag(QStyle::State_MouseOver) || isDown();
    const QIcon::Mode mode = !isEnabled() ? QIcon::Disabled : hot ? QIcon::Active : QIcon::Normal;
    const int arrowRoom = hasMenu && popupMode() == QToolButton::MenuButtonPopup ? 12 : 0;
    const QRect body = rect().adjusted(0, 0, -arrowRoom, 0);
    const QSize icon = iconSize();
    this->icon().paint(&painter, QRect(QPoint(body.center().x() + 1 - icon.width() / 2, kRibbonLargeIconTop - m_CardOffset), icon),
                       Qt::AlignCenter, mode);
    const QColor ink(!isEnabled() ? QtNeutral(dark, 11, 9) : hot ? QtNeutral(dark, 20) : QtNeutral(dark, 18));
    painter.setPen(ink);
    painter.setFont(font());
    painter.drawText(body.adjusted(2, kRibbonLargeTextTop - m_CardOffset, -2, 0),
                     Qt::AlignHCenter | Qt::AlignTop | Qt::TextShowMnemonic, text());
    if (!hasMenu) return;
    // The arrow of a collapsed panel sits on the caption line of the panels beside it.
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor(QtNeutral(dark, isEnabled() ? (hot ? 19 : 13) : 9)), 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    const QPointF tip = m_CardOffset == 0 ? QPointF(width() / 2.0, height() - 8)
                            : QPointF(width() - 7, kRibbonLargeIconTop - m_CardOffset + icon.height() / 2.0 + 2);
    painter.drawPolyline(QPolygonF{tip + QPointF(-3.5, -3.5), tip, tip + QPointF(3.5, -3.5)});
  }

 private:
  int m_CardOffset;  // how far below the top of its card this button starts
};

inline QIcon RibbonMinimizeIcon(bool minimized, bool dark) {
  constexpr int kLogical = 12;
  constexpr qreal kScale = 2.0;
  QPixmap pixmap(static_cast<int>(kLogical * kScale), static_cast<int>(kLogical * kScale));
  pixmap.setDevicePixelRatio(kScale);
  pixmap.fill(Qt::transparent);
  QPainter p(&pixmap);
  p.setRenderHint(QPainter::Antialiasing, true);
  p.setPen(QPen(QColor(QtNeutral(dark, 15, 14)), 1.45, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  QPainterPath chevron;
  if (minimized) {
    chevron.moveTo(2.6, 4.4);
    chevron.lineTo(6.0, 7.8);
    chevron.lineTo(9.4, 4.4);
  } else {
    chevron.moveTo(2.6, 7.6);
    chevron.lineTo(6.0, 4.2);
    chevron.lineTo(9.4, 7.6);
  }
  p.drawPath(chevron);
  p.end();
  return QIcon(pixmap);
}

inline bool IsContextualRibbonTab(const QString& tabId) {
  return tabId.endsWith(QStringLiteral("Ctx")) || tabId == QStringLiteral("Layout") ||
      tabId == QStringLiteral("BlockEditor") || tabId == QStringLiteral("TestBlock");
}

/// Custom-painted precision CAD ribbon tab bar matching Toolspace & Properties.
class RibbonTabBar final : public QTabBar {
 public:
  explicit RibbonTabBar(QTabWidget* tabs) : QTabBar(tabs), m_Tabs(tabs) {
    setDrawBase(false);
    setExpanding(false);
    setUsesScrollButtons(false);
    setMouseTracking(true);
    setAttribute(Qt::WA_Hover, true);
    setFixedHeight(kRibbonTabBarHeight);
    setCursor(Qt::PointingHandCursor);
  }

  QSize sizeHint() const override {
    return QSize(QTabBar::sizeHint().width(), kRibbonTabBarHeight);
  }

  QSize tabSizeHint(int index) const override {
    QFont f = font();
    f.setPixelSize(11);
    f.setWeight(QFont::DemiBold);
    const QFontMetrics fm(f);
    const int textWidth = fm.horizontalAdvance(tabText(index));
    return QSize(std::max(48, textWidth + 24), kRibbonTabBarHeight);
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
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    const bool dark = !qApp->property("cadLightTheme").toBool();
    const QColor accent(QtAccentFor(dark).strong);
    const QColor paneTop = QColor(QtNeutral(dark, 2, 3));
    const QColor paneBorder = QColor(QtNeutral(dark, 6, 4));
    const QColor textActive = QColor(QtNeutral(dark, 19, 20));
    const QColor textInactive = QColor(QtNeutral(dark, 13, 14));
    const QColor textHover = QColor(QtNeutral(dark, 18, 19));
    const QColor hoverFill = dark ? QColor(255, 255, 255, 14) : QColor(24, 38, 56, 12);
    const QColor hoverBorder = QColor(QtNeutral(dark, 5, 4));
    const QColor ctxPillFill = dark ? QColor(224, 152, 62, 24) : QColor(180, 102, 14, 18);
    const QColor ctxPillBorder = dark ? QColor(224, 152, 62, 82) : QColor(180, 102, 14, 72);
    const QColor ctxSelectedFill = dark ? QColor("#493d32") : QColor("#fdf5eb");
    const QColor ctxText = dark ? QColor(QtAccentFor(dark).onTint) : QColor(QtAccentFor(dark).fillHover);

    const int cur = currentIndex();
    for (int i = 0; i < count(); ++i) {
      if (!isTabVisible(i)) continue;
      const QRect raw = tabRect(i);
      if (!raw.isValid() || raw.width() <= 0) continue;

      const bool active = (i == cur);
      const bool hovered = (i == m_Hovered) && !active;
      const QWidget* page = m_Tabs ? m_Tabs->widget(i) : nullptr;
      const bool contextual = page && IsContextualRibbonTab(page->property("ribbonTab").toString());

      const QRectF r(raw.left() + 1.5, raw.top() + 1.5, raw.width() - 3.0, raw.height() - 1.5);
      if (active) {
        // Seamless rounded-top tab merging cleanly into the elevated ribbon deck.
        p.save();
        p.setClipRect(QRectF(raw.left(), raw.top(), raw.width(), raw.height()));
        const QRectF tabBox(r.left(), r.top(), r.width(), r.height() + 6.0);
        // Lit from the crown bar down into the ribbon.
        QLinearGradient lit(tabBox.topLeft(), QPointF(tabBox.left(), raw.bottom()));
        QColor glow(QtAccentFor(true).strong);  // the bright amber in both appearances
        glow.setAlpha(dark ? 105 : 130);
        lit.setColorAt(0, glow);
        glow.setAlpha(0);
        lit.setColorAt(1, glow);
        p.setBrush(contextual ? ctxSelectedFill : paneTop);
        p.setPen(QPen(contextual ? ctxPillBorder : paneBorder, 1.0));
        p.drawRoundedRect(tabBox, 6.0, 6.0);
        p.setBrush(lit);
        p.drawRoundedRect(tabBox, 6.0, 6.0);
        // Signature topo-amber crown bar along the top edge.
        const qreal inset = contextual ? 5.0 : 8.0;
        const QRectF bar(r.left() + inset, r.top() + 0.5, std::max<qreal>(8.0, r.width() - inset * 2.0), 2.0);
        p.setPen(Qt::NoPen);
        p.setBrush(accent);
        p.drawRoundedRect(bar, 1.0, 1.0);
        p.restore();
      } else if (contextual) {
        const QRectF pill(r.left() + 0.5, r.top() + 2.0, r.width() - 1.0, r.height() - 4.5);
        p.setBrush(hovered ? (dark ? QColor(224, 152, 62, 38) : QColor(180, 102, 14, 28)) : ctxPillFill);
        p.setPen(QPen(ctxPillBorder, 1.0));
        p.drawRoundedRect(pill, 5.0, 5.0);
      } else if (hovered) {
        const QRectF pill(r.left() + 0.5, r.top() + 2.0, r.width() - 1.0, r.height() - 4.5);
        p.setBrush(hoverFill);
        p.setPen(QPen(hoverBorder, 1.0));
        p.drawRoundedRect(pill, 5.0, 5.0);
      }

      QFont f = font();
      f.setPixelSize(11);
      f.setWeight(active ? QFont::DemiBold : QFont::Medium);
      p.setFont(f);
      p.setPen(contextual ? ctxText : active ? textActive : hovered ? textHover : textInactive);
      const QRectF textRect(raw.left() + 4.0, raw.top() + (active ? 2.0 : 0.0),
                            raw.width() - 8.0, raw.height() - (active ? 2.0 : 1.0));
      p.drawText(textRect, Qt::AlignCenter, tabText(i));
    }
  }

 private:
  QTabWidget* m_Tabs = nullptr;
  int m_Hovered = -1;
};

class RibbonTabWidget final : public QTabWidget {
 public:
  explicit RibbonTabWidget(QWidget* parent = nullptr) : QTabWidget(parent) {
    setTabBar(new RibbonTabBar(this));
  }
};

// Splits a collapsed panel's title over two lines at the space nearest its middle, so its button stays narrow.
inline QString TwoLineTitle(QString title) {
  qsizetype split = -1;
  for (qsizetype i = title.indexOf(' '); i >= 0; i = title.indexOf(' ', i + 1))
    if (split < 0 || std::abs(2 * i - title.size()) < std::abs(2 * split - title.size())) split = i;
  if (split >= 0) title[split] = '\n';
  return title;
}

/// The arrow button that minimizes a ribbon. `run` toggles it.
inline QToolButton* MakeRibbonMinimizeButton(QWidget* parent, const std::function<void()>& run) {
  auto* button = new QToolButton(parent);
  button->setObjectName("ribbonMinimize");
  button->setAutoRaise(true);
  button->setFixedSize(20, 20);
  button->setIconSize(QSize(12, 12));
  button->setCursor(Qt::PointingHandCursor);
  button->setAccessibleName("Minimize ribbon");
  QObject::connect(button, &QToolButton::clicked, parent, run);
  return button;
}

/// Points a minimize button's arrow the right way; call it again when the appearance changes.
inline void ShowRibbonMinimized(QToolButton* button, bool minimized) {
  button->setIcon(RibbonMinimizeIcon(minimized, !qApp->property("cadLightTheme").toBool()));
  button->setToolTip(minimized ? "Expand the ribbon (Ctrl+F1)" : "Minimize the ribbon (Ctrl+F1)");
}

/// A click on a tab of a minimized ribbon expands it; a double click minimizes it. The first click of a double click may
/// already have expanded it, and that double click must not minimize it again.
inline void WireRibbonTabMinimize(QTabBar* tabs, const std::function<bool()>& minimized, const std::function<void(bool)>& set) {
  auto expandedAt = std::make_shared<QElapsedTimer>();
  QObject::connect(tabs, &QTabBar::tabBarClicked, tabs, [minimized, set, expandedAt](int index) {
    if (index < 0 || !minimized() || !(QGuiApplication::mouseButtons() & Qt::LeftButton)) return;
    set(false);
    expandedAt->start();
  });
  QObject::connect(tabs, &QTabBar::tabBarDoubleClicked, tabs, [set, expandedAt](int index) {
    const bool justExpanded = expandedAt->isValid() && expandedAt->elapsed() <= QApplication::doubleClickInterval() * 2;
    expandedAt->invalidate();
    if (index >= 0 && !justExpanded) set(true);
  });
}

#pragma once
// The PDF window's ribbon (REQ-455): the same look and behaviour as the main window's ribbon (EditorRibbon.cpp):
// tabs of panels with captions, large and small buttons, and whole panels that collapse into menus holding the very
// same actions (live selectors included) and then into a "More" menu, so narrowing the window never loses a command.
// This is a deliberate copy kept next to the PDF window (decision of the user, issue #1037): the main ribbon is
// untouched, and the two should be kept in step by hand.
#include "QtAccent.hpp"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QResizeEvent>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTabBar>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>
#include <QWidgetAction>
#include <type_traits>
#include <algorithm>
#include <vector>

QIcon CadCommandIcon(const QString& icon); // EditorWindow.cpp: the application's command artwork

namespace pdfribbon {
constexpr int kRows = 2;       // small buttons to a column
constexpr int kTabBarHeight = 26;
constexpr int kRowHeight = 22;
constexpr int kPanelHeight = kRows * kRowHeight + 4;
constexpr int kPageHeight = kPanelHeight + 4;
constexpr int kHeight = kPageHeight + kTabBarHeight;

/// Custom-painted precision ribbon tab bar matching the main GoSurvey ribbon.
class TabBar final : public QTabBar {
 public:
  explicit TabBar(QWidget* parent = nullptr) : QTabBar(parent) {
    setDrawBase(false);
    setExpanding(false);
    setUsesScrollButtons(false);
    setMouseTracking(true);
    setAttribute(Qt::WA_Hover, true);
    setFixedHeight(kTabBarHeight);
    setCursor(Qt::PointingHandCursor);
  }

  QSize sizeHint() const override { return QSize(QTabBar::sizeHint().width(), kTabBarHeight); }

  QSize tabSizeHint(int index) const override {
    QFont f = font();
    f.setPixelSize(11);
    f.setWeight(QFont::DemiBold);
    const QFontMetrics fm(f);
    return QSize(std::max(56, fm.horizontalAdvance(tabText(index)) + 26), kTabBarHeight);
  }

 protected:
  void mouseMoveEvent(QMouseEvent* event) override {
    const int next = tabAt(event->position().toPoint());
    if (next != m_Hovered) { m_Hovered = next; update(); }
    QTabBar::mouseMoveEvent(event);
  }

  void leaveEvent(QEvent* event) override {
    if (m_Hovered != -1) { m_Hovered = -1; update(); }
    QTabBar::leaveEvent(event);
  }

  void paintEvent(QPaintEvent*) override {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    const bool dark = !qApp->property("cadLightTheme").toBool();
    const QColor accent(QtAccentFor(dark).strong);
    const QColor paneTop = dark ? QColor("#22282f") : QColor("#ffffff");
    const QColor paneBorder = dark ? QColor("#323c45") : QColor("#cbd4de");
    const QColor textActive = dark ? QColor("#f5f9fc") : QColor("#172028");
    const QColor textInactive = dark ? QColor("#94a4b2") : QColor("#51606e");
    const QColor textHover = dark ? QColor("#e3ecf3") : QColor("#1c2630");
    const QColor hoverFill = dark ? QColor(255, 255, 255, 14) : QColor(24, 38, 56, 12);
    const QColor hoverBorder = dark ? QColor("#2e3740") : QColor("#d0d9e3");

    const int cur = currentIndex();
    for (int i = 0; i < count(); ++i) {
      if (!isTabVisible(i)) continue;
      const QRect raw = tabRect(i);
      if (!raw.isValid() || raw.width() <= 0) continue;
      const bool active = (i == cur);
      const bool hovered = (i == m_Hovered) && !active;
      const QRectF r(raw.left() + 1.5, raw.top() + 1.5, raw.width() - 3.0, raw.height() - 1.5);
      if (active) {
        p.save();
        p.setClipRect(QRectF(raw.left(), raw.top(), raw.width(), raw.height()));
        const QRectF tabBox(r.left(), r.top(), r.width(), r.height() + 6.0);
        p.setBrush(paneTop);
        p.setPen(QPen(paneBorder, 1.0));
        p.drawRoundedRect(tabBox, 6.0, 6.0);
        const QRectF bar(r.left() + 8.0, r.top() + 0.5, std::max<qreal>(8.0, r.width() - 16.0), 2.0);
        p.setPen(Qt::NoPen);
        p.setBrush(accent);
        p.drawRoundedRect(bar, 1.0, 1.0);
        p.restore();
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
      p.setPen(active ? textActive : hovered ? textHover : textInactive);
      const QRectF textRect(raw.left() + 4.0, raw.top() + (active ? 2.0 : 0.0),
                            raw.width() - 8.0, raw.height() - (active ? 2.0 : 1.0));
      p.drawText(textRect, Qt::AlignCenter, tabText(i));
    }
  }

 private:
  int m_Hovered = -1;
};

class TabWidget final : public QTabWidget {
 public:
  explicit TabWidget(QWidget* parent = nullptr) : QTabWidget(parent) {
    setTabBar(new TabBar(this));
  }
};

inline QString WindowStyleSheet(bool dark) {
  return QtApplyAccent((dark ? QString::fromLatin1(R"(
    QMainWindow { background: #161a1d; color: #e6edf3; }
    QMainWindow::separator { background: #2c343c; width: 3px; height: 3px; }
    QMainWindow > QScrollArea { background: #14181b; border: 0; }
    QToolBar { background: #1a1f24; border: 0; border-bottom: 1px solid #2b333b; spacing: 4px; padding: 3px 6px; }
    QToolBar QToolButton { color: #dde6ee; padding: 3px 8px; border: 1px solid transparent; border-radius: 5px; background: transparent; }
    QToolBar QToolButton:hover { background: #2a333c; border-color: #3f4c58; color: #f6fafd; }
    QToolBar QToolButton:checked, QToolBar QToolButton:pressed { background: #3c2a15; border-color: @strong@; color: #fff7ec; }
    QToolBar QLabel, QToolBar QCheckBox { color: #dde6ee; }
    #pdfFindEdit { background: #14181c; color: #edf3f7; border: 1px solid #353f48; border-radius: 5px; padding: 3px 8px; min-height: 20px; }
    #pdfFindEdit:focus { border-color: @strong@; }
    #pdfCommandBar { background: #161a1d; border-top: 1px solid #282f36; border-bottom: 1px solid #2d353d; padding: 0; }
    #pdfRibbon::pane { border: 1px solid #323c45; border-radius: 6px; top: -1px; background: qlineargradient(x1:0,y1:0,x2:0,y2:1,stop:0 #22282f,stop:1 #1b2026); }
    #pdfRibbon QTabBar { background: transparent; }
    #pdfRibbon QToolButton { font-size: 11px; padding: 1px 6px; border-radius: 5px; color: #dde6ee; border: 1px solid transparent; background: transparent; }
    #pdfRibbon QToolButton:hover { background: #2a333c; border-color: #3f4c58; color: #f6fafd; }
    #pdfRibbon QToolButton:pressed, #pdfRibbon QToolButton:checked, #pdfRibbon QToolButton:open { background: #3c2a15; border-color: @strong@; color: #fff7ec; }
    #pdfRibbon QToolButton:disabled { color: #62707c; background: transparent; border-color: transparent; }
    #pdfRibbon QWidget[ribbonPanel="true"] { background: transparent; border-right: 1px solid #2b333c; }
    #pdfRibbon QLabel, #pdfRibbon QCheckBox { color: #dde6ee; font-size: 11px; }
    #pdfRibbon QSpinBox, #pdfRibbon QDoubleSpinBox, #pdfRibbon QComboBox { background: #151a1f; border: 1px solid #313b44; border-radius: 4px; padding: 0 20px 0 6px; min-height: 18px; font-size: 11px; color: #edf3f7; }
    #pdfRibbon QSpinBox:hover, #pdfRibbon QDoubleSpinBox:hover, #pdfRibbon QComboBox:hover { background: #1c2228; border-color: #4b5966; }
    #pdfRibbon QSpinBox:focus, #pdfRibbon QDoubleSpinBox:focus, #pdfRibbon QComboBox:focus, #pdfRibbon QComboBox:on { border-color: @strong@; }
    #pdfRibbon QPushButton { background: #232a31; border: 1px solid #354049; border-radius: 5px; padding: 2px 10px; color: #dde6ee; font-size: 11px; font-weight: 500; }
    #pdfRibbon QPushButton:hover { background: #2c353e; border-color: #4b5a67; color: #f6fafd; }
    #pdfRibbon QPushButton:disabled { color: #62707c; background: #1b2025; border-color: #272f37; }
    QDockWidget#pdfThumbnails { background: #171b1e; color: #e6edf3; border: 1px solid #333c44; border-radius: 5px; }
    #pdfSideStrip { background: qlineargradient(x1:0,y1:0,x2:0,y2:1,stop:0 #262c32,stop:1 #1d2227); border-bottom: 1px solid #2d353c; }
    #pdfSideStrip QToolButton { font-size: 11px; font-weight: 500; color: #96a5b2; border: 1px solid transparent; border-radius: 5px; padding: 2px 9px; background: transparent; }
    #pdfSideStrip QToolButton:hover:!checked { background: #293138; color: #e1eaf1; border-color: #37434d; }
    #pdfSideStrip QToolButton:checked { background: #2b333c; color: #f5f9fc; border: 1px solid #404d59; border-bottom: 2px solid @strong@; font-weight: 600; }
    #pdfSidePanel, #pdfSidePages { background: #171b1e; }
    #pdfThumbnailList { background: #171b1e; color: #cfd8da; border: 0; padding: 4px; outline: 0; selection-background-color: transparent; selection-color: #ffffff; }
    #pdfThumbnailList QScrollBar:vertical { background: transparent; width: 7px; margin: 4px 2px 4px 0; }
    #pdfThumbnailList QScrollBar::handle:vertical { background: rgba(130,148,162,85); min-height: 28px; border-radius: 3px; }
    #pdfThumbnailList QScrollBar::handle:vertical:hover { background: rgba(164,182,196,150); }
    #pdfThumbnailList QScrollBar::add-line:vertical, #pdfThumbnailList QScrollBar::sub-line:vertical, #pdfThumbnailList QScrollBar::add-page:vertical, #pdfThumbnailList QScrollBar::sub-page:vertical { background: transparent; height: 0; }
    #pdfToolChest, #pdfProperties { background: #171b1e; }
    #pdfToolChest QToolButton { color: #d8e2eb; font-size: 11px; border: 1px solid transparent; border-radius: 5px; padding: 2px 6px; background: transparent; text-align: left; }
    #pdfToolChest QToolButton:hover { background: #262e36; border-color: #3a4651; color: #f6fafd; }
    #pdfToolChest QToolButton:checked { background: #3c2a15; border-color: @strong@; color: #fff7ec; }
    #pdfToolChest QLabel, #pdfProperties QLabel { color: #cfd9e2; font-size: 11px; }
    #pdfPanelHeading { background: #20262c; color: #eef3f8; font-size: 11px; font-weight: 600; border: 1px solid #2d363f; border-left: 2.5px solid @strong@; border-radius: 4px; border-top-left-radius: 2px; border-bottom-left-radius: 2px; padding: 4px 8px; }
    QStatusBar { background: #161a1d; border-top: 1px solid #2b333b; min-height: 26px; padding: 0 6px; }
    QStatusBar::item { border: 0; }
    QStatusBar QLabel { color: #b9c6d1; font-size: 11px; }
    QStatusBar QToolButton { color: #dde6ee; padding: 0; border-radius: 5px; border: 1px solid transparent; background: transparent; }
    QStatusBar QToolButton:hover { background: #2a333c; border-color: #3f4c58; }
    QStatusBar QSpinBox { background: #14181c; border: 1px solid #353f48; border-radius: 4px; padding: 0 4px; min-height: 18px; font-size: 11px; color: #edf3f7; }
    QStatusBar QSpinBox:focus { border-color: @strong@; }
    #pdfScaleLabel { background: #1d2329; border: 1px solid #343f49; border-radius: 9px; padding: 1px 8px; color: #d6e2ec; font-weight: 600; font-size: 10.5px; }
    #pdfSnapStatus { color: @strong@; font-weight: 600; font-size: 11px; }
  )") : QString::fromLatin1(R"(
    QMainWindow { background: #edf0f4; color: #1f2730; }
    QMainWindow::separator { background: #cdd5df; width: 3px; height: 3px; }
    QMainWindow > QScrollArea { background: #e6ebf0; border: 0; }
    QToolBar { background: #f4f6f9; border: 0; border-bottom: 1px solid #cfd7e0; spacing: 4px; padding: 3px 6px; }
    QToolBar QToolButton { color: #232f3a; padding: 3px 8px; border: 1px solid transparent; border-radius: 5px; background: transparent; }
    QToolBar QToolButton:hover { background: #e8eef5; border-color: #c2cdd9; color: #151e26; }
    QToolBar QToolButton:checked, QToolBar QToolButton:pressed { background: #f8e5cd; border-color: @strong@; color: #1a2229; }
    QToolBar QLabel, QToolBar QCheckBox { color: #232f3a; }
    #pdfFindEdit { background: #ffffff; color: #1f2730; border: 1px solid #c4cdd7; border-radius: 5px; padding: 3px 8px; min-height: 20px; }
    #pdfFindEdit:focus { border-color: @strong@; }
    #pdfCommandBar { background: #edf0f4; border-top: 1px solid #d4dae2; border-bottom: 1px solid #c6ced8; padding: 0; }
    #pdfRibbon::pane { border: 1px solid #cbd4de; border-radius: 6px; top: -1px; background: qlineargradient(x1:0,y1:0,x2:0,y2:1,stop:0 #ffffff,stop:1 #f5f7fa); }
    #pdfRibbon QTabBar { background: transparent; }
    #pdfRibbon QToolButton { font-size: 11px; padding: 1px 6px; border-radius: 5px; color: #232f3a; border: 1px solid transparent; background: transparent; }
    #pdfRibbon QToolButton:hover { background: #e9eff5; border-color: #c3ceda; color: #151e26; }
    #pdfRibbon QToolButton:pressed, #pdfRibbon QToolButton:checked, #pdfRibbon QToolButton:open { background: #f8e5cd; border-color: @strong@; color: #1a2229; }
    #pdfRibbon QToolButton:disabled { color: #8e9aa6; background: transparent; border-color: transparent; }
    #pdfRibbon QWidget[ribbonPanel="true"] { background: transparent; border-right: 1px solid #dfe5ec; }
    #pdfRibbon QLabel, #pdfRibbon QCheckBox { color: #232f3a; font-size: 11px; }
    #pdfRibbon QSpinBox, #pdfRibbon QDoubleSpinBox, #pdfRibbon QComboBox { background: #ffffff; border: 1px solid #c7d0da; border-radius: 4px; padding: 0 20px 0 6px; min-height: 18px; font-size: 11px; color: #1f2730; }
    #pdfRibbon QSpinBox:hover, #pdfRibbon QDoubleSpinBox:hover, #pdfRibbon QComboBox:hover { background: #f8fafc; border-color: #98a7b6; }
    #pdfRibbon QSpinBox:focus, #pdfRibbon QDoubleSpinBox:focus, #pdfRibbon QComboBox:focus, #pdfRibbon QComboBox:on { border-color: @strong@; }
    #pdfRibbon QPushButton { background: #ffffff; border: 1px solid #c4cdd7; border-radius: 5px; padding: 2px 10px; color: #232f3a; font-size: 11px; font-weight: 500; }
    #pdfRibbon QPushButton:hover { background: #edf2f7; border-color: #9aa9b8; color: #182028; }
    #pdfRibbon QPushButton:disabled { color: #93a0ac; background: #f3f5f8; border-color: #dce2e9; }
    QDockWidget#pdfThumbnails { background: #ffffff; color: #1f2730; border: 1px solid #c5ced8; border-radius: 5px; }
    #pdfSideStrip { background: qlineargradient(x1:0,y1:0,x2:0,y2:1,stop:0 #f5f7f9,stop:1 #e7ebf0); border-bottom: 1px solid #cdd4dc; }
    #pdfSideStrip QToolButton { font-size: 11px; font-weight: 500; color: #52606e; border: 1px solid transparent; border-radius: 5px; padding: 2px 9px; background: transparent; }
    #pdfSideStrip QToolButton:hover:!checked { background: #e1e7ee; color: #1c2630; border-color: #c5cfd9; }
    #pdfSideStrip QToolButton:checked { background: #ffffff; color: #182028; border: 1px solid #c3ceda; border-bottom: 2px solid @strong@; font-weight: 600; }
    #pdfSidePanel, #pdfSidePages { background: #ffffff; }
    #pdfThumbnailList { background: #ffffff; color: #283440; border: 0; padding: 4px; outline: 0; selection-background-color: transparent; selection-color: #182028; }
    #pdfThumbnailList QScrollBar:vertical { background: transparent; width: 7px; margin: 4px 2px 4px 0; }
    #pdfThumbnailList QScrollBar::handle:vertical { background: rgba(100,114,128,85); min-height: 28px; border-radius: 3px; }
    #pdfThumbnailList QScrollBar::handle:vertical:hover { background: rgba(80,94,108,145); }
    #pdfThumbnailList QScrollBar::add-line:vertical, #pdfThumbnailList QScrollBar::sub-line:vertical, #pdfThumbnailList QScrollBar::add-page:vertical, #pdfThumbnailList QScrollBar::sub-page:vertical { background: transparent; height: 0; }
    #pdfToolChest, #pdfProperties { background: #ffffff; }
    #pdfToolChest QToolButton { color: #25313c; font-size: 11px; border: 1px solid transparent; border-radius: 5px; padding: 2px 6px; background: transparent; text-align: left; }
    #pdfToolChest QToolButton:hover { background: #edf2f7; border-color: #c6d1dc; color: #161f27; }
    #pdfToolChest QToolButton:checked { background: #f8e5cd; border-color: @strong@; color: #1a2229; }
    #pdfToolChest QLabel, #pdfProperties QLabel { color: #2b3844; font-size: 11px; }
    #pdfPanelHeading { background: #f4f7fa; color: #1f2831; font-size: 11px; font-weight: 600; border: 1px solid #dfe6ee; border-left: 2.5px solid @strong@; border-radius: 4px; border-top-left-radius: 2px; border-bottom-left-radius: 2px; padding: 4px 8px; }
    QStatusBar { background: #edf0f4; border-top: 1px solid #cbd3dd; min-height: 26px; padding: 0 6px; }
    QStatusBar::item { border: 0; }
    QStatusBar QLabel { color: #364452; font-size: 11px; }
    QStatusBar QToolButton { color: #232f3a; padding: 0; border-radius: 5px; border: 1px solid transparent; background: transparent; }
    QStatusBar QToolButton:hover { background: #dfe6ee; border-color: #c2ccd7; }
    QStatusBar QSpinBox { background: #ffffff; border: 1px solid #c4cdd7; border-radius: 4px; padding: 0 4px; min-height: 18px; font-size: 11px; color: #1f2730; }
    QStatusBar QSpinBox:focus { border-color: @strong@; }
    #pdfScaleLabel { background: #f4f7fa; border: 1px solid #cbd5df; border-radius: 9px; padding: 1px 8px; color: #243240; font-weight: 600; font-size: 10.5px; }
    #pdfSnapStatus { color: @strong@; font-weight: 600; font-size: 11px; }
  )")) + QtInputSubcontrolStyle(dark), dark);
}

inline QString WorkflowDialogStyleSheet(bool dark) {
  QString style = dark ? QString::fromLatin1(R"(
    QDialog { background: #171b1e; color: #e6edf3; }
    QDialog#pdfCoordinateReview { background: #1d2227; border: 1px solid #38434c; border-radius: 8px; }
    QLabel { color: #dce5ed; }
    QLabel:disabled { color: #6e7d8a; }
    QCheckBox { color: #dce5ed; spacing: 6px; }
    QCheckBox::indicator { width: 14px; height: 14px; border: 1px solid #52606b; border-radius: 3px; background: #14181c; }
    QCheckBox::indicator:checked { background: @fill@; border-color: @strong@; image: url(@checkmark@); }
    QPushButton { background: #222930; border: 1px solid #354049; border-radius: 5px; padding: 4px 12px; color: #dde6ee; font-weight: 500; }
    QPushButton:hover { background: #2b343d; border-color: #4b5a67; color: #f6fafd; }
    QPushButton:disabled { color: #5e6c78; background: #1b2025; border-color: #272f37; }
    QPushButton[pdfPrimaryAction="true"] { background: #3c2a15; border-color: @strong@; color: #ffe5c4; font-weight: 600; }
    QPushButton[pdfPrimaryAction="true"]:hover { background: #4e361a; color: #ffffff; }
    QPushButton[pdfPrimaryAction="true"]:disabled { background: #1f252a; border-color: #2c353d; color: #62707c; }
    QLineEdit, QDoubleSpinBox, QSpinBox { background: #14181c; border: 1px solid #353f48; border-radius: 5px; padding: 2px 6px; color: #edf3f7; selection-background-color: @fill@; selection-color: #ffffff; }
    QLineEdit:focus, QDoubleSpinBox:focus, QSpinBox:focus { border: 1px solid @strong@; }
    QTableWidget { background: #14181c; alternate-background-color: #191f24; border: 1px solid #2b333b; border-radius: 6px; color: #d8e2eb; gridline-color: #242c34; selection-background-color: #3c2a15; selection-color: #fff8f0; outline: 0; }
    QHeaderView::section { background: #20262c; color: #cbd6e0; padding: 5px 8px; border: 0; border-right: 1px solid #2c353d; border-bottom: 1px solid #313b44; font-weight: 600; }
    QProgressBar { background: #14181c; border: 1px solid #323c45; border-radius: 4px; color: #e6edf3; text-align: center; }
    QProgressBar#pdfAuditProgress { min-height: 8px; max-height: 8px; }
    QProgressBar::chunk { background: @fill@; border-radius: 3px; }
    QLabel#pdfAuditSummary[pdfAuditRunning="true"] { background: #3c2a15; border: 1px solid @strong@; border-left: 3px solid @strong@; border-radius: 5px; }
  )") : QString::fromLatin1(R"(
    QDialog { background: #ffffff; color: #1f2730; }
    QDialog#pdfCoordinateReview { background: #f7f9fc; border: 1px solid #c5cfd9; border-radius: 8px; }
    QLabel { color: #24303c; }
    QLabel:disabled { color: #8c98a4; }
    QCheckBox { color: #24303c; spacing: 6px; }
    QCheckBox::indicator { width: 14px; height: 14px; border: 1px solid #9aa8b5; border-radius: 3px; background: #ffffff; }
    QCheckBox::indicator:checked { background: @fill@; border-color: @strong@; image: url(@checkmark@); }
    QPushButton { background: #ffffff; border: 1px solid #c4cdd7; border-radius: 5px; padding: 4px 12px; color: #232f3a; font-weight: 500; }
    QPushButton:hover { background: #edf2f7; border-color: #9aa9b8; color: #182028; }
    QPushButton:disabled { color: #93a0ac; background: #f3f5f8; border-color: #dce2e9; }
    QPushButton[pdfPrimaryAction="true"] { background: #faead6; border-color: @strong@; color: #7c4205; font-weight: 600; }
    QPushButton[pdfPrimaryAction="true"]:hover { background: #f4dcbe; color: #5d3002; }
    QPushButton[pdfPrimaryAction="true"]:disabled { background: #f1f4f7; border-color: #d8dfe7; color: #96a2ae; }
    QLineEdit, QDoubleSpinBox, QSpinBox { background: #ffffff; border: 1px solid #c4cdd7; border-radius: 5px; padding: 2px 6px; color: #1f2730; selection-background-color: @fill@; selection-color: #ffffff; }
    QLineEdit:focus, QDoubleSpinBox:focus, QSpinBox:focus { border: 1px solid @strong@; }
    QTableWidget { background: #ffffff; alternate-background-color: #f7f9fc; border: 1px solid #d2dbe4; border-radius: 6px; color: #1f2831; gridline-color: #e4eaf0; selection-background-color: #f8e5cd; selection-color: #1a2229; outline: 0; }
    QHeaderView::section { background: #f3f6fa; color: #3d4c5a; padding: 5px 8px; border: 0; border-right: 1px solid #dfe5ec; border-bottom: 1px solid #ced7e0; font-weight: 600; }
    QProgressBar { background: #eff3f7; border: 1px solid #cfd8e2; border-radius: 4px; color: #1f2730; text-align: center; }
    QProgressBar#pdfAuditProgress { min-height: 8px; max-height: 8px; }
    QProgressBar::chunk { background: @fill@; border-radius: 3px; }
    QLabel#pdfAuditSummary[pdfAuditRunning="true"] { background: #faead6; border: 1px solid @strong@; border-left: 3px solid @strong@; border-radius: 5px; }
  )");
  style.replace("@checkmark@", QCoreApplication::applicationDirPath() + "/resources/icons/checkmark_white.svg");
  return QtApplyAccent(style + QtInputSubcontrolStyle(dark), dark);
}

class Page final : public QWidget {
  struct Panel { QWidget* expanded; QToolButton* collapsed; QMenu* menu; int priority; };
  std::vector<Panel> m_Panels;
  std::vector<int> m_PriorityOrder;
  std::vector<int> m_OverflowPanelIndices;
  QHBoxLayout* m_Row;
  QToolButton* m_More;
  QMenu* m_Overflow;

  // The integer and decimal spin boxes mirror the same way; only the decimals differ.
  template <class Spin>
  void MirrorSpinBoxes(QWidget* panel, QMenu* menu) {
    for (auto* source : panel->findChildren<Spin*>()) {
      auto* mirror = new Spin(menu); mirror->setRange(source->minimum(), source->maximum());
      if constexpr (std::is_same_v<Spin, QDoubleSpinBox>) mirror->setDecimals(source->decimals());
      mirror->setSingleStep(source->singleStep()); mirror->setPrefix(source->prefix()); mirror->setSuffix(source->suffix());
      auto* entry = new QWidgetAction(menu); entry->setDefaultWidget(mirror); menu->addAction(entry);
      connect(menu, &QMenu::aboutToShow, mirror, [source, mirror] { const QSignalBlocker block(mirror); mirror->setValue(source->value()); mirror->setEnabled(source->isEnabled()); });
      connect(mirror, &Spin::valueChanged, source, &Spin::setValue);
    }
  }
  // A collapsed panel keeps its live controls in its menu: each gets a mirror that reads the real control when the
  // menu opens and writes back to it, so no state is duplicated and no widget leaves the ribbon's layout.
  void MirrorControls(QWidget* panel, QMenu* menu) {
    for (auto* source : panel->findChildren<QComboBox*>()) {
      auto* widget = new QWidget(menu); auto* row = new QHBoxLayout(widget); row->setContentsMargins(8, 3, 8, 3);
      row->addWidget(new QLabel(source->accessibleName(), widget));
      auto* mirror = new QComboBox(widget); mirror->setMinimumWidth(150); row->addWidget(mirror);
      auto* entry = new QWidgetAction(menu); entry->setDefaultWidget(widget); menu->addAction(entry);
      connect(menu, &QMenu::aboutToShow, mirror, [source, mirror] {
        const QSignalBlocker block(mirror); mirror->clear();
        for (int i = 0; i < source->count(); ++i) mirror->addItem(source->itemIcon(i), source->itemText(i));
        mirror->setCurrentIndex(source->currentIndex());
        mirror->setEnabled(source->isEnabled());
      });
      connect(mirror, &QComboBox::activated, source, [source](int index) { source->setCurrentIndex(index); });
    }
    MirrorSpinBoxes<QDoubleSpinBox>(panel, menu);
    MirrorSpinBoxes<QSpinBox>(panel, menu);
    for (auto* source : panel->findChildren<QCheckBox*>()) {
      auto* mirror = new QCheckBox(source->text(), menu);
      auto* entry = new QWidgetAction(menu); entry->setDefaultWidget(mirror); menu->addAction(entry);
      connect(menu, &QMenu::aboutToShow, mirror, [source, mirror] { const QSignalBlocker block(mirror); mirror->setChecked(source->isChecked()); mirror->setEnabled(source->isEnabled()); });
      connect(mirror, &QCheckBox::toggled, source, &QCheckBox::setChecked);
    }
    for (auto* source : panel->findChildren<QPushButton*>()) {
      auto* mirror = new QPushButton(source->text(), menu); mirror->setFlat(true);
      auto* entry = new QWidgetAction(menu); entry->setDefaultWidget(mirror); menu->addAction(entry);
      connect(menu, &QMenu::aboutToShow, mirror, [source, mirror] { mirror->setText(source->text()); mirror->setEnabled(source->isEnabled()); });
      connect(mirror, &QPushButton::clicked, source, [source, menu] { menu->hide(); source->click(); });
    }
  }

public:
  explicit Page(QWidget* parent) : QWidget(parent) {
    setMinimumWidth(0); setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed); setFixedHeight(kPageHeight);
    m_Row = new QHBoxLayout(this); m_Row->setContentsMargins(2, 1, 2, 1); m_Row->setSpacing(2);
    m_More = new QToolButton(this); m_More->setObjectName("pdfRibbonMore"); m_More->setText("More");
    m_More->setIcon(CadCommandIcon("layers.png")); m_More->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    m_More->setPopupMode(QToolButton::InstantPopup); m_More->setAutoRaise(true); m_More->setFixedSize(40, kPanelHeight); m_More->setIconSize(QSize(16, 16));
    m_Overflow = new QMenu(m_More); m_More->setMenu(m_Overflow); m_More->hide();
    m_Row->addWidget(m_More); m_Row->addStretch();
  }
  void AddPanel(QWidget* panel, const QString& title, const QList<QAction*>& actions, int priority) {
    panel->setParent(this); panel->setProperty("ribbonPanel", true);
    panel->setFixedSize(panel->sizeHint().width() + 10, kPanelHeight);
    auto* collapsed = new QToolButton(this); collapsed->setObjectName("collapsed_" + panel->objectName());
    collapsed->setText(title); collapsed->setToolTip(title); collapsed->setAutoRaise(true);
    collapsed->setFixedSize(std::clamp(fontMetrics().horizontalAdvance(title) + 12, 44, 110), kPanelHeight);
    collapsed->setIconSize(QSize(16, 16)); collapsed->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    collapsed->setPopupMode(QToolButton::InstantPopup); // the whole button opens the menu, as in the main ribbon
    auto* menu = new QMenu(title, collapsed); menu->setToolTipsVisible(true); collapsed->setMenu(menu);
    if (!actions.empty()) { collapsed->setIcon(actions.front()->icon()); menu->setIcon(actions.front()->icon()); }
    for (auto* action : actions) menu->addAction(action);
    MirrorControls(panel, menu);
    m_Row->insertWidget(m_Row->count() - 2, panel); m_Row->insertWidget(m_Row->count() - 2, collapsed);
    m_Panels.push_back({panel, collapsed, menu, priority});
    m_PriorityOrder.push_back(static_cast<int>(m_Panels.size() - 1));
    std::stable_sort(m_PriorityOrder.begin(), m_PriorityOrder.end(), [this](int a, int b) { return m_Panels[a].priority > m_Panels[b].priority; });
    Fit();
  }
  void Fit() {
    if (m_Panels.empty()) return;
    int used = 6;
    for (const auto& p : m_Panels) used += p.collapsed->width() + 2;
    std::vector<bool> shown(m_Panels.size(), true);
    if (used > width()) {
      std::fill(shown.begin(), shown.end(), false); used = 6 + m_More->width() + 2;
      for (const int i : m_PriorityOrder) if (used + m_Panels[i].collapsed->width() + 2 <= width()) {
        shown[i] = true; used += m_Panels[i].collapsed->width() + 2;
      }
    }
    std::vector<int> overflowPanels;
    for (int i = 0; i < static_cast<int>(m_Panels.size()); ++i) if (!shown[i]) overflowPanels.push_back(i);
    if (overflowPanels != m_OverflowPanelIndices) {
      m_Overflow->clear();
      for (const int i : overflowPanels) m_Overflow->addMenu(m_Panels[i].menu);
      m_OverflowPanelIndices = std::move(overflowPanels);
    }
    if (m_More->isHidden() == !m_OverflowPanelIndices.empty()) m_More->setVisible(!m_OverflowPanelIndices.empty());
    std::vector<bool> expanded(m_Panels.size(), false);
    for (const int i : m_PriorityOrder) {
      if (!shown[i]) continue;
      auto& p = m_Panels[i]; const int extra = p.expanded->width() - p.collapsed->width();
      if (used + extra <= width()) { expanded[i] = true; used += extra; }
    }
    for (int i = 0; i < static_cast<int>(m_Panels.size()); ++i) {
      auto& p = m_Panels[i];
      if (p.expanded->isHidden() == expanded[i]) p.expanded->setVisible(expanded[i]);
      const bool collapsedVisible = shown[i] && !expanded[i];
      if (p.collapsed->isHidden() == collapsedVisible) p.collapsed->setVisible(collapsedVisible);
    }
  }
protected:
  void resizeEvent(QResizeEvent* event) override { QWidget::resizeEvent(event); Fit(); }
  void showEvent(QShowEvent* event) override { QWidget::showEvent(event); Fit(); }
};

// One panel being filled: icon-and-text buttons in two short rows. The panel has no caption (its name titles the
// menu it collapses into), so the page keeps the height. Finish() hands the panel to its page.
struct PanelBuilder {
  QWidget* panel = nullptr;
  QGridLayout* grid = nullptr;
  QList<QAction*> actions;
  QString title;
  int col = 0, row = 0;

  PanelBuilder(QWidget* parent, const QString& tab, const QString& name) : title(name) {
    panel = new QWidget(parent); panel->setObjectName("pdfRibbonPanel_" + tab + "_" + name);
    auto* column = new QVBoxLayout(panel); column->setContentsMargins(5, 2, 5, 2); column->setSpacing(0);
    grid = new QGridLayout; grid->setContentsMargins(0, 0, 0, 0); grid->setHorizontalSpacing(3); grid->setVerticalSpacing(2);
    column->addLayout(grid, 1);
    for (int r = 0; r < kRows; ++r) grid->setRowMinimumHeight(r, kRowHeight);
  }
  QToolButton* Small(QAction* action, bool iconOnly = false) {
    auto* button = MakeButton(action);
    button->setToolButtonStyle(iconOnly ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon); button->setIconSize(QSize(16, 16));
    if (iconOnly) button->setFixedWidth(22);
    button->setFixedHeight(kRowHeight); Next(button);
    return button;
  }
  // A native control (spin box, combo, check box, label) occupies the next small cell.
  void Widget(QWidget* widget) { widget->setParent(panel); Next(widget); }
  void Finish(Page* page, int priority) { page->AddPanel(panel, title, actions, priority); }
private:
  QToolButton* MakeButton(QAction* action) {
    actions.append(action);
    auto* button = new QToolButton(panel); button->setObjectName("tool_" + action->objectName());
    button->setDefaultAction(action); button->setAutoRaise(true); button->setAttribute(Qt::WA_AlwaysShowToolTips);
    button->setAccessibleName(action->text()); return button;
  }
  void Next(QWidget* widget) {
    grid->addWidget(widget, row++, col);
    if (row == kRows) { row = 0; ++col; }
  }
};
}  // namespace pdfribbon

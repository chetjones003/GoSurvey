#include "CompactStyle.hpp"
#include "GoSurvey/Qt/WindowPlacement.hpp"
#include <QAbstractItemView>
#include <QAbstractSlider>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QByteArray>
#include <QComboBox>
#include <QDialog>
#include <QEvent>
#include <QMainWindow>
#include <QMenu>
#include <QPointer>
#include <QScreen>
#include <QScrollBar>
#include <QStyledItemDelegate>
#include <QWindow>
#include <algorithm>

CompactStyle::CompactStyle() : QProxyStyle("Fusion") {}

int CompactStyle::pixelMetric(PixelMetric metric, const QStyleOption* option, const QWidget* widget) const {
  switch (metric) {
    case PM_LayoutLeftMargin:
    case PM_LayoutTopMargin:
    case PM_LayoutRightMargin:
    case PM_LayoutBottomMargin:
      return 6;
    case PM_LayoutHorizontalSpacing:
    case PM_LayoutVerticalSpacing:
      return 4;
    case PM_ToolBarIconSize:
      return 18;
    case PM_DockWidgetTitleMargin:
      return 1;
    case PM_DockWidgetTitleBarButtonMargin:
      return 0;
    default:
      return QProxyStyle::pixelMetric(metric, option, widget);
  }
}

namespace {
// Room for the native frame when its window does not report it yet: frameGeometry() only does once it is on screen.
constexpr int kFrameWidth = 16;
constexpr int kFrameHeight = 40;
constexpr char kPlacementProperty[] = "gsWindowPlacement";
constexpr char kStyleEditorPlacement[] = "styleEditor";
constexpr char kPlacedProperty[] = "gsWindowPlaced";

class WindowScreenFit final : public QObject {
public:
  using QObject::QObject;

protected:
  bool eventFilter(QObject* watched, QEvent* event) override {
    if (event->type() != QEvent::Show || event->spontaneous()) return QObject::eventFilter(watched, event);
    auto* window = qobject_cast<QWidget*>(watched);
    if (!window || !window->isWindow() || !(qobject_cast<QDialog*>(window) || qobject_cast<QMainWindow*>(window)) ||
        window->isMaximized() || window->isFullScreen() || window->windowFlags().testFlag(Qt::FramelessWindowHint))
      return QObject::eventFilter(watched, event);
    // Let the window handle its show first: a message box sizes itself there, and QDialog centres itself on its
    // parent. Then place it, before the native window appears.
    const QPoint before = window->pos();
    const bool placedByCode = window->testAttribute(Qt::WA_Moved);
    const bool firstShow = !window->property(kPlacedProperty).toBool();
    window->setProperty(kPlacedProperty, true);
    static_cast<QObject*>(window)->event(event);
    Place(*window, firstShow && !placedByCode, before);
    return true;
  }

private:
  // The screen the user is working on: the one under the window's owner, else the active window's.
  static QScreen* ScreenFor(const QWidget& window) {
    if (const QWidget* parent = window.parentWidget()) return parent->window()->screen();
    if (const QWidget* active = QApplication::activeWindow(); active && active != &window) return active->screen();
    return window.screen();
  }

  // The width and height the native frame adds, from the platform window once it exists.
  static QSize FrameBorder(const QWidget& window) {
    if (const QWindow* handle = window.windowHandle()) {
      const QMargins margins = handle->frameMargins();
      if (!margins.isNull()) return {margins.left() + margins.right(), margins.top() + margins.bottom()};
    }
    return {kFrameWidth, kFrameHeight};
  }

  // `open` places a window nobody has placed yet. Any other window (a remembered position, a palette's spot, a
  // dialog shown again) goes back to `before`, where it was, unless it had to shrink to fit the screen.
  static void Place(QWidget& window, bool open, QPoint before) {
    QScreen* screen = ScreenFor(window);
    if (!screen) return;
    const QRect work = screen->availableGeometry();
    const QSize border = FrameBorder(window);
    const QSize limit(std::max(1, work.width() - border.width()), std::max(1, work.height() - border.height()));
    if (window.minimumWidth() > limit.width()) window.setMinimumWidth(limit.width());
    if (window.minimumHeight() > limit.height()) window.setMinimumHeight(limit.height());
    const QSize fitted = window.size().boundedTo(limit);
    const bool resized = fitted != window.size();
    if (resized) window.resize(fitted);
    QRect frame(before, window.size() + border);
    if (open) {
      if (window.property(kPlacementProperty).toByteArray() == kStyleEditorPlacement)
        frame.moveTopLeft(work.topLeft() + QPoint(work.width() / 10, work.height() / 10));
      else
        frame.moveCenter(work.center());
    } else if (!resized) {
      if (window.pos() != before) window.move(before);
      return;
    }
    frame.moveLeft(std::clamp(frame.left(), work.left(), std::max(work.left(), work.right() + 1 - frame.width())));
    frame.moveTop(std::clamp(frame.top(), work.top(), std::max(work.top(), work.bottom() + 1 - frame.height())));
    window.move(frame.topLeft());
  }
};

class WheelNeedsFocus final : public QObject {
public:
  using QObject::QObject;

protected:
  bool eventFilter(QObject* watched, QEvent* event) override {
    if ((event->type() != QEvent::Wheel && event->type() != QEvent::Polish) || !TakesWheel(watched))
      return QObject::eventFilter(watched, event);
    auto* field = static_cast<QWidget*>(watched);
    if (!OnMarkedPage(field)) return QObject::eventFilter(watched, event);
    if (event->type() == QEvent::Polish) {
      field->setFocusPolicy(Qt::StrongFocus); // or the wheel itself would give it the focus
      return QObject::eventFilter(watched, event);
    }
    if (field->hasFocus()) return QObject::eventFilter(watched, event);
    event->ignore(); // on to the page
    return true;
  }

private:
  static bool TakesWheel(QObject* object) {
    return qobject_cast<QAbstractSpinBox*>(object) || qobject_cast<QComboBox*>(object) ||
           (qobject_cast<QAbstractSlider*>(object) && !qobject_cast<QScrollBar*>(object));
  }
  static bool OnMarkedPage(const QWidget* widget) {
    for (; widget && !widget->isWindow(); widget = widget->parentWidget())
      if (widget->property("wheelNeedsFocus").toBool()) return true;
    return false;
  }
};

class PopupPolishFilter final : public QObject {
 public:
  using QObject::QObject;

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override {
    if (event->type() != QEvent::Polish) return QObject::eventFilter(watched, event);
    if (auto* menu = qobject_cast<QMenu*>(watched)) {
      if (!menu->property("gsPopupPolished").toBool()) {
        menu->setProperty("gsPopupPolished", true);
        if (!menu->isVisible()) {
          menu->setWindowFlag(Qt::NoDropShadowWindowHint, true);
          menu->setAttribute(Qt::WA_TranslucentBackground, true);
        }
      }
    } else if (auto* combo = qobject_cast<QComboBox*>(watched)) {
      if (!combo->property("gsPopupPolished").toBool()) {
        combo->setProperty("gsPopupPolished", true);
        if (auto* delegate = combo->itemDelegate();
            delegate && QByteArray(delegate->metaObject()->className()) == "QComboBoxDelegate") {
          combo->setItemDelegate(new QStyledItemDelegate(combo));
        }
        if (auto* view = combo->view()) {
          view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
          if (QWidget* popup = view->window(); popup && popup != combo->window()) {
            if (popup->objectName().isEmpty()) popup->setObjectName("comboPopupFrame");
            if (!popup->isVisible()) {
              popup->setWindowFlag(Qt::NoDropShadowWindowHint, true);
              popup->setAttribute(Qt::WA_TranslucentBackground, true);
            }
          }
        }
      }
    }
    return QObject::eventFilter(watched, event);
  }
};
}  // namespace

void OpenAsStyleEditor(QWidget& window) { window.setProperty(kPlacementProperty, QByteArray(kStyleEditorPlacement)); }

void InstallWindowScreenFit() {
  static QPointer<QObject> installed;
  if (installed) return;
  installed = new WindowScreenFit(qApp);
  qApp->installEventFilter(installed);
}

void InstallWheelNeedsFocus() {
  static QPointer<QObject> installed;
  if (installed) return;
  installed = new WheelNeedsFocus(qApp);
  qApp->installEventFilter(installed);
}

void InstallPopupPolish() {
  static QPointer<QObject> installed;
  if (installed) return;
  installed = new PopupPolishFilter(qApp);
  qApp->installEventFilter(installed);
}

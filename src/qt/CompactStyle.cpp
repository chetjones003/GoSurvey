#include "CompactStyle.hpp"
#include <QAbstractItemView>
#include <QAbstractSlider>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QByteArray>
#include <QComboBox>
#include <QEvent>
#include <QMenu>
#include <QPointer>
#include <QScrollBar>
#include <QStyledItemDelegate>

CompactStyle::CompactStyle() : QProxyStyle("Fusion") {}

int CompactStyle::pixelMetric(PixelMetric metric, const QStyleOption* option, const QWidget* widget) const {
  switch (metric) {
    case PM_LayoutLeftMargin:
    case PM_LayoutTopMargin:
    case PM_LayoutRightMargin:
    case PM_LayoutBottomMargin:
      return widget && widget->isWindow() ? 10 : 6; // a dialog's own edge needs more room than a nested layout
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

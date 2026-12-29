#include "CompactStyle.hpp"
#include <QAbstractItemView>
#include <QAbstractScrollArea>
#include <QAbstractSlider>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QByteArray>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QPointer>
#include <QScrollBar>
#include <QSpinBox>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QWheelEvent>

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
    if (m_Forwarding) return QObject::eventFilter(watched, event);

    const QEvent::Type type = event->type();

    // Polish every wheel-sensitive input widget app-wide so wheel never grabs focus and typing feels smooth.
    if (type == QEvent::Polish) {
      if (TakesWheel(watched)) {
        auto* field = static_cast<QWidget*>(watched);
        if (!field->property("allowWheelEdit").toBool() && field->focusPolicy() == Qt::WheelFocus) {
          field->setFocusPolicy(Qt::StrongFocus);
        }
        if (auto* spin = qobject_cast<QAbstractSpinBox*>(field)) {
          spin->setCorrectionMode(QAbstractSpinBox::CorrectToNearestValue);
        }
      }
      return QObject::eventFilter(watched, event);
    }

    // Block mouse wheel & trackpad scrolling from mutating spinboxes, closed comboboxes, and sliders app-wide,
    // forwarding the scroll cleanly to the nearest enclosing scroll area instead.
    if (type == QEvent::Wheel) {
      QWidget* guarded = GuardedWheelOwner(watched);
      if (guarded) {
        auto* wheel = static_cast<QWheelEvent*>(event);
        ForwardWheelToScrollArea(guarded, wheel);
        return true;
      }
      return QObject::eventFilter(watched, event);
    }

    // Double-clicking a spinbox's text selects the full numeric value (including decimal point), not just one word.
    if (type == QEvent::MouseButtonDblClick) {
      if (auto* edit = qobject_cast<QLineEdit*>(watched)) {
        if (auto* spin = qobject_cast<QAbstractSpinBox*>(edit->parentWidget()); spin && !spin->isReadOnly()) {
          QPointer<QAbstractSpinBox> safeSpin(spin);
          QTimer::singleShot(0, spin, [safeSpin] {
            if (safeSpin && safeSpin->hasFocus()) safeSpin->selectAll();
          });
        }
      }
      return QObject::eventFilter(watched, event);
    }

    // Clicking past the number onto a spinbox's suffix (e.g. " ft") without dragging places the caret cleanly
    // right at the end of the numeric part rather than trapping it in the suffix.
    if (type == QEvent::MouseButtonRelease) {
      if (auto* edit = qobject_cast<QLineEdit*>(watched)) {
        if (auto* spin = qobject_cast<QAbstractSpinBox*>(edit->parentWidget()); spin && !spin->isReadOnly()) {
          if (!edit->hasSelectedText()) {
            const QString suffix = SpinSuffix(spin);
            if (!suffix.isEmpty()) {
              const QString text = edit->text();
              if (text.endsWith(suffix)) {
                const int maxPos = static_cast<int>(text.size() - suffix.size());
                if (edit->cursorPosition() > maxPos) {
                  edit->setCursorPosition(maxPos);
                }
              }
            }
          }
        }
      }
      return QObject::eventFilter(watched, event);
    }

    return QObject::eventFilter(watched, event);
  }

private:
  bool m_Forwarding = false;

  static bool TakesWheel(QObject* object) {
    if (qobject_cast<QAbstractSpinBox*>(object)) return true;
    if (qobject_cast<QComboBox*>(object)) return true;
    if (qobject_cast<QAbstractSlider*>(object) && !qobject_cast<QScrollBar*>(object)) return true;
    return false;
  }

  static QString SpinSuffix(const QAbstractSpinBox* spin) {
    if (const auto* dbl = qobject_cast<const QDoubleSpinBox*>(spin)) return dbl->suffix();
    if (const auto* integer = qobject_cast<const QSpinBox*>(spin)) return integer->suffix();
    return {};
  }

  static QWidget* GuardedWheelOwner(QObject* watched) {
    auto* w = qobject_cast<QWidget*>(watched);
    if (!w) return nullptr;

    QWidget* owner = nullptr;
    if (TakesWheel(w)) {
      owner = w;
    } else if (qobject_cast<QLineEdit*>(w) && TakesWheel(w->parentWidget())) {
      // Child line edit inside a QSpinBox / QDoubleSpinBox / editable QComboBox.
      owner = w->parentWidget();
    }
    if (!owner || owner->property("allowWheelEdit").toBool()) return nullptr;

    // Never interfere with an open QComboBox dropdown popup list.
    if (auto* combo = qobject_cast<QComboBox*>(owner)) {
      if (combo->view() && combo->view()->isVisible()) return nullptr;
    }
    return owner;
  }

  static bool ScrollAreaCanScroll(const QAbstractScrollArea* area, const QWheelEvent* wheel) {
    if (!area || !area->viewport()) return false;
    const QPoint px = wheel->pixelDelta();
    const QPoint deg = wheel->angleDelta();
    const bool wantsV = (px.y() != 0 || deg.y() != 0);
    const bool wantsH = (px.x() != 0 || deg.x() != 0);
    const bool hasV = area->verticalScrollBar() && area->verticalScrollBar()->maximum() > area->verticalScrollBar()->minimum();
    const bool hasH = area->horizontalScrollBar() && area->horizontalScrollBar()->maximum() > area->horizontalScrollBar()->minimum();
    if (wantsV && hasV) return true;
    if (wantsH && hasH) return true;
    return hasV || hasH;
  }

  void ForwardWheelToScrollArea(QWidget* from, QWheelEvent* wheel) {
    QAbstractScrollArea* fallbackArea = nullptr;
    QAbstractScrollArea* targetArea = nullptr;
    for (QWidget* p = from->parentWidget(); p; p = p->parentWidget()) {
      if (auto* area = qobject_cast<QAbstractScrollArea*>(p); area && area->viewport()) {
        if (!fallbackArea) fallbackArea = area;
        if (ScrollAreaCanScroll(area, wheel)) {
          targetArea = area;
          break;
        }
      }
      if (p->isWindow()) break;
    }
    if (!targetArea) targetArea = fallbackArea;
    if (!targetArea || !targetArea->viewport()) {
      wheel->ignore();
      return;
    }

    QWidget* vp = targetArea->viewport();
    const QPointF localPos = vp->mapFromGlobal(wheel->globalPosition());
    QWheelEvent forwarded(localPos, wheel->globalPosition(), wheel->pixelDelta(), wheel->angleDelta(),
                          wheel->buttons(), wheel->modifiers(), wheel->phase(), wheel->inverted(), wheel->source());
    m_Forwarding = true;
    QCoreApplication::sendEvent(vp, &forwarded);
    m_Forwarding = false;
    wheel->setAccepted(forwarded.isAccepted());
  }
};

class WidgetPolishFilter final : public QObject {
 public:
  using QObject::QObject;

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override {
    if (event->type() == QEvent::Show) {
      if (auto* list = qobject_cast<QListWidget*>(watched); list && !list->property("gsListLayoutPolished").toBool()) {
        // An initial selection can cache row positions before Qt applies stylesheet padding.
        // Rebuild those positions once, after polish and before the first paint.
        list->setProperty("gsListLayoutPolished", true);
        list->doItemsLayout();
      }
    }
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

void InstallWidgetPolish() {
  static QPointer<QObject> installed;
  if (installed) return;
  installed = new WidgetPolishFilter(qApp);
  qApp->installEventFilter(installed);
}

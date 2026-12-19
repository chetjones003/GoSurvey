#include "GoSurvey/Qt/WindowPlacement.hpp"
#include <GoSurvey/Qt/WindowChrome.hpp>
#include <QApplication>
#include <QDialog>
#include <QEvent>
#include <QGuiApplication>
#include <QMainWindow>
#include <QPointer>
#include <QScreen>
#include <QTimer>
#include <QWidget>
#include <QWindow>
#include <algorithm>

namespace {
// Room for the native frame when its window does not report it yet.
constexpr int kFrameWidth = 16;
constexpr int kFrameHeight = 40;
constexpr char kNearTopLeftProperty[] = "gsOpenNearTopLeft";
constexpr char kPlacedProperty[] = "gsWindowPlaced";

// The screen the user is working on: the one under the window's owner, else the active window's.
QScreen* OwnerScreen(const QWidget& window) {
  if (const QWidget* parent = window.parentWidget()) return parent->window()->screen();
  if (const QWidget* active = QApplication::activeWindow(); active && active != &window) return active->screen();
  return window.screen();
}

// The width and height the native frame adds, from the platform window once it exists.
QSize FrameBorder(const QWidget& window) {
  if (HasSecondaryWindowChrome(window)) return {0, 0};
  if (const QWindow* handle = window.windowHandle()) {
    const QMargins margins = handle->frameMargins();
    if (!margins.isNull()) return {margins.left() + margins.right(), margins.top() + margins.bottom()};
  }
  return {kFrameWidth, kFrameHeight};
}

// Shrinks the window to fit `work`; true when it had to.
bool FitInto(QWidget& window, const QRect& work) {
  const QSize border = FrameBorder(window);
  const QSize limit(std::max(1, work.width() - border.width()), std::max(1, work.height() - border.height()));
  if (window.minimumWidth() > limit.width()) window.setMinimumWidth(limit.width());
  if (window.minimumHeight() > limit.height()) window.setMinimumHeight(limit.height());
  const QSize fitted = window.size().boundedTo(limit);
  if (fitted == window.size()) return false;
  window.resize(fitted);
  return true;
}

// Moves the window's frame to `frameTopLeft`, kept inside `work`.
void MoveInside(QWidget& window, const QRect& work, QPoint frameTopLeft) {
  QRect frame(frameTopLeft, window.size() + FrameBorder(window));
  frame.moveLeft(std::clamp(frame.left(), work.left(), std::max(work.left(), work.right() + 1 - frame.width())));
  frame.moveTop(std::clamp(frame.top(), work.top(), std::max(work.top(), work.bottom() + 1 - frame.height())));
  window.move(frame.topLeft());
}

void PlaceOnOpening(QWidget& window) {
  const QScreen* screen = OwnerScreen(window);
  if (!screen) return;
  const QRect work = screen->availableGeometry();
  if (window.property(kNearTopLeftProperty).toBool()) {
    // Fit into what is left right of and below the 10% point, so a small screen keeps the offset.
    const QRect area = work.adjusted(work.width() / 10, work.height() / 10, 0, 0);
    FitInto(window, area);
    MoveInside(window, area, area.topLeft());
    return;
  }
  FitInto(window, work);
  QRect frame(QPoint(), window.size() + FrameBorder(window));
  frame.moveCenter(work.center());
  MoveInside(window, work, frame.topLeft());
}

// Keeps a newly shown window at its opening place while its show finishes: a message box sizes itself in its own
// showEvent, after the application filter has placed it. Show is synchronous, so the watch ends on the next turn of
// the event loop, before the user can move or resize the window.
class OpeningSizeWatch final : public QObject {
public:
  explicit OpeningSizeWatch(QWidget& window) : QObject(&window) {
    window.installEventFilter(this);
    QTimer::singleShot(0, this, [this, &window] {
      window.removeEventFilter(this);
      deleteLater();
    });
  }

protected:
  bool eventFilter(QObject* watched, QEvent* event) override {
    if (event->type() == QEvent::Resize) PlaceOnOpening(*static_cast<QWidget*>(watched));
    return QObject::eventFilter(watched, event);
  }
};

class WindowPlacement final : public QObject {
public:
  using QObject::QObject;

protected:
  bool eventFilter(QObject* watched, QEvent* event) override {
    if (event->type() == QEvent::Show && !event->spontaneous()) {
      auto* window = qobject_cast<QWidget*>(watched);
      if (window && window->isWindow() && (qobject_cast<QDialog*>(window) || qobject_cast<QMainWindow*>(window)) &&
          !window->isMaximized() && !window->isFullScreen() &&
          (!window->windowFlags().testFlag(Qt::FramelessWindowHint) || HasSecondaryWindowChrome(*window)))
        Place(*window);
    }
    return QObject::eventFilter(watched, event);
  }

private:
  static void Place(QWidget& window) {
    const bool firstShow = !window.property(kPlacedProperty).toBool();
    window.setProperty(kPlacedProperty, true);
    // Moving the window here also stops QDialog's showEvent re-centring it on its parent.
    if (firstShow && !window.testAttribute(Qt::WA_Moved)) {
      PlaceOnOpening(window);
      new OpeningSizeWatch(window);
      return;
    }
    // Placed by its own code, or shown again: it stays on the screen it is on, where it is, unless it must shrink.
    const QPoint centre = window.pos() + QPoint(window.width() / 2, window.height() / 2);
    const QScreen* screen = QGuiApplication::screenAt(centre);
    if (!screen) screen = OwnerScreen(window);
    if (!screen) return;
    const QRect work = screen->availableGeometry();
    if (FitInto(window, work)) MoveInside(window, work, window.pos());
  }
};
}  // namespace

void OpenNearTopLeft(QWidget& window) { window.setProperty(kNearTopLeftProperty, true); }

void MoveToOpeningPlace(QWidget& window) { PlaceOnOpening(window); }

void InstallWindowPlacement() {
  static QPointer<QObject> installed;
  if (installed) return;
  installed = new WindowPlacement(qApp);
  qApp->installEventFilter(installed);
}

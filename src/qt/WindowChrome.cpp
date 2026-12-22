#include <GoSurvey/Qt/WindowChrome.hpp>

#include "QtTheme.hpp"
#include "TopographicArtwork.hpp"
#include <QIcon>
#include <QAbstractNativeEventFilter>
#include <QApplication>
#include <QDockWidget>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QOperatingSystemVersion>
#include <QPainter>
#include <QPointer>
#include <QToolButton>
#include <QWindow>
#ifdef _WIN32
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#endif

namespace {
/// Windows 11 rounds top-level windows and draws their border itself. Earlier versions cannot, so there the
/// windows stay square and paint their own outline.
bool SystemRoundsWindows() {
  static const bool rounds = QOperatingSystemVersion::current() >= QOperatingSystemVersion::Windows11;
  return rounds;
}

int WindowOutlineWidth() { return SystemRoundsWindows() ? 0 : 2; }

class WindowOutline final : public QWidget {
public:
  explicit WindowOutline(QWidget& window) : QWidget(&window) {
    setObjectName("secondaryWindowOutline");
    setAttribute(Qt::WA_TransparentForMouseEvents);
  }

protected:
  void resizeEvent(QResizeEvent*) override {
    const int edge = WindowOutlineWidth();
    setMask(QRegion(rect()) - QRegion(rect().adjusted(edge, edge, -edge, -edge)));
  }

  void paintEvent(QPaintEvent*) override {
    const bool dark = palette().color(QPalette::Window).lightness() < 128;
    const bool active = window()->isActiveWindow();
    const QColor edge(QtNeutral(dark, active ? 11 : 9, active ? 13 : 10));
    const qreal inset = WindowOutlineWidth() / 2.0;
    QPainter painter(this);
    painter.setPen(QPen(edge, WindowOutlineWidth()));
    painter.drawRect(QRectF(rect()).adjusted(inset, inset, -inset, -inset));
  }
};

enum class CaptionControl { Minimize, Maximize, Close };

class CaptionButton final : public QToolButton {
public:
  CaptionButton(QWidget* parent, CaptionControl control) : QToolButton(parent), m_Control(control) {
    setFixedSize(40, 28);
    setAutoRaise(true);
  }

protected:
  void paintEvent(QPaintEvent* event) override {
    QToolButton::paintEvent(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(width() / 2.0, height() / 2.0);
    const QColor color = m_Control == CaptionControl::Close && underMouse()
                             ? QColor(Qt::white) : palette().color(QPalette::ButtonText);
    painter.setPen(QPen(color, 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    switch (m_Control) {
      case CaptionControl::Minimize:
        painter.drawLine(QPointF(-4.5, 2.5), QPointF(4.5, 2.5));
        break;
      case CaptionControl::Maximize:
        if (window()->isMaximized()) {
          painter.drawRect(QRectF(-5, -2, 7, 7));
          painter.drawPolyline(QPolygonF{QPointF(-2, -2), QPointF(-2, -5), QPointF(5, -5),
                                        QPointF(5, 2), QPointF(2, 2)});
        } else {
          painter.drawRect(QRectF(-4.5, -4.5, 9, 9));
        }
        break;
      case CaptionControl::Close:
        painter.drawLine(QPointF(-4, -4), QPointF(4, 4));
        painter.drawLine(QPointF(-4, 4), QPointF(4, -4));
        break;
    }
  }

private:
  CaptionControl m_Control;
};

class TitleStrip final : public QWidget {
public:
  explicit TitleStrip(QWidget& window) : QWidget(&window), m_Window(window) {
    setObjectName("editorTitleBar");
    setFixedHeight(36);
    window.installEventFilter(this);
  }
  void SetCaptionLabel(QLabel& caption) {
    m_Caption = &caption;
    UpdateCaption();
  }

protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    const bool dark = palette().color(QPalette::Window).lightness() < 128;
    QLinearGradient background(0, 0, width(), height());
    background.setColorAt(0.0, QColor(QtNeutral(dark, 2, 1)));
    background.setColorAt(0.55, QColor(QtNeutral(dark, 3, 1)));
    background.setColorAt(1.0, QColor(QtNeutral(dark, 5, 2)));
    painter.fillRect(rect(), background);
    if (dark) {
      static const QPixmap terrain = [] {
        QPixmap image(560, 411);
        image.fill(Qt::transparent);
        QPainter artwork(&image);
        qtArtwork::DrawTerrainContours(artwork, QRectF(0, 0, image.width(), image.height()), true);
        QLinearGradient fade(0, 0, image.width(), 0);
        fade.setColorAt(0, Qt::transparent);
        fade.setColorAt(.22, Qt::white);
        fade.setColorAt(.76, Qt::white);
        fade.setColorAt(1, Qt::transparent);
        artwork.setCompositionMode(QPainter::CompositionMode_DestinationIn);
        artwork.fillRect(image.rect(), fade);
        return image;
      }();
      painter.drawPixmap(width() - terrain.width() - 96, -194, terrain);
    }
    painter.fillRect(0, height() - 1, width(), 1, QColor(QtNeutral(dark, 5, 4)));
  }

  bool eventFilter(QObject* watched, QEvent* event) override {
    if (watched == &m_Window) {
      if (event->type() == QEvent::WindowStateChange) {
        if (auto* button = findChild<QToolButton*>("windowMaximize")) button->update();
      } else if (event->type() == QEvent::WindowTitleChange || event->type() == QEvent::ModifiedChange) {
        UpdateCaption();
      }
    }
    return QWidget::eventFilter(watched, event);
  }
  void mousePressEvent(QMouseEvent* event) override {
    if (event->button() == Qt::LeftButton && m_Window.windowHandle()) {
      if (m_Window.windowHandle()->startSystemMove()) {
        event->accept();
        return;
      }
    }
    QWidget::mousePressEvent(event);
  }
  void mouseDoubleClickEvent(QMouseEvent* event) override {
    if (event->button() == Qt::LeftButton && findChild<QToolButton*>("windowMaximize")) {
      m_Window.isMaximized() ? m_Window.showNormal() : m_Window.showMaximized();
      event->accept();
    } else {
      QWidget::mouseDoubleClickEvent(event);
    }
  }
private:
  void UpdateCaption() {
    if (m_Caption)
      m_Caption->setText(m_Window.windowTitle().replace("[*]", m_Window.isWindowModified() ? "*" : ""));
  }

  QWidget& m_Window;
  QPointer<QLabel> m_Caption;
};

constexpr char kCustomChrome[] = "gsCustomWindowChrome";

#ifdef _WIN32
void AddSecondaryTitleBar(QWidget& window) {
  const Qt::WindowFlags flags = window.windowFlags();
  const auto type = window.windowType();
  if ((type != Qt::Window && type != Qt::Dialog && type != Qt::Tool) ||
      flags.testFlag(Qt::FramelessWindowHint) || !flags.testFlag(Qt::WindowTitleHint) ||
      qobject_cast<QDockWidget*>(&window))
    return;

  auto* strip = new TitleStrip(window);
  auto* row = new QHBoxLayout(strip);
  row->setContentsMargins(10, 0, 4, 0);
  row->setSpacing(8);
  auto* mark = new QLabel(strip);
  mark->setObjectName("windowBrandMark");
  mark->setPixmap(QIcon(QCoreApplication::applicationDirPath() + "/resources/icons/app.ico").pixmap(18, 18));
  mark->setAttribute(Qt::WA_TransparentForMouseEvents);
  row->addWidget(mark);
  auto* title = new QLabel(strip);
  title->setObjectName("windowBrandTitle");
  title->setTextFormat(Qt::PlainText);
  title->setAttribute(Qt::WA_TransparentForMouseEvents);
  title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  row->addWidget(title, 1);
  strip->SetCaptionLabel(*title);
  AddWindowCaptionButtons(window, *row, flags.testFlag(Qt::WindowMinimizeButtonHint),
                         flags.testFlag(Qt::WindowMaximizeButtonHint), flags.testFlag(Qt::WindowCloseButtonHint));

  window.setProperty(kCustomChrome, true);
  window.setWindowFlag(Qt::FramelessWindowHint);
  // Some dialogs rebuild their layouts when they show or when their contents change.
  // Reserve space on the widget itself so those layouts still fit under the title bar.
  const int edge = WindowOutlineWidth();
  window.setContentsMargins(window.contentsMargins() + QMargins(edge, strip->height() + edge, edge, edge));
  strip->setGeometry(edge, edge, qMax(0, window.width() - 2 * edge), strip->height());
  if (edge > 0) {
    auto* outline = new WindowOutline(window);
    outline->setGeometry(window.rect());
  }
}

void EnableSecondaryFrame(QWidget& window) {
  const auto flags = window.windowFlags();
  const HWND hwnd = reinterpret_cast<HWND>(window.winId());
  const LONG_PTR original = GetWindowLongPtrW(hwnd, GWL_STYLE);
  LONG_PTR style = original | WS_CAPTION;
  if (!flags.testFlag(Qt::MSWindowsFixedSizeDialogHint)) style |= WS_THICKFRAME;
  if (flags.testFlag(Qt::WindowCloseButtonHint)) style |= WS_SYSMENU;
  if (flags.testFlag(Qt::WindowMinimizeButtonHint)) style |= WS_MINIMIZEBOX;
  if (flags.testFlag(Qt::WindowMaximizeButtonHint)) style |= WS_MAXIMIZEBOX;
  if (style != original) {
    SetWindowLongPtrW(hwnd, GWL_STYLE, style);
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
  }
}

/// Rounded corners and a theme-coloured border for every GoSurvey window, floating panel and popup. Popups with a
/// translucent background already paint their own rounded shape. Windows squares a maximized window by itself.
void RoundWindowCorners(QWidget& window) {
  if (!SystemRoundsWindows() || window.testAttribute(Qt::WA_TranslucentBackground) || !window.internalWinId()) return;
  const HWND hwnd = reinterpret_cast<HWND>(window.internalWinId()); // NOLINT(performance-no-int-to-ptr)
  const bool popup = window.windowType() == Qt::ToolTip || window.windowType() == Qt::Popup;
  const DWM_WINDOW_CORNER_PREFERENCE corners = popup ? DWMWCP_ROUNDSMALL : DWMWCP_ROUND;
  DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
  const bool dark = !qApp->property("cadLightTheme").toBool();
  const QColor edge(QtNeutral(dark, window.isActiveWindow() ? 9 : 7));
  const COLORREF border = RGB(edge.red(), edge.green(), edge.blue());
  DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &border, sizeof(border));
}
#endif

class WindowChromeFilter final : public QObject, public QAbstractNativeEventFilter {
public:
  explicit WindowChromeFilter(QApplication& app) : QObject(&app) {
    app.installEventFilter(this);
    app.installNativeEventFilter(this);
  }

  bool eventFilter(QObject* watched, QEvent* event) override {
    const auto type = event->type();
    if (type != QEvent::Polish && type != QEvent::Show && type != QEvent::Resize &&
        type != QEvent::ActivationChange && type != QEvent::PaletteChange)
      return false;
    auto* window = qobject_cast<QWidget*>(watched);
    if (!window || !window->isWindow()) return false;
#ifdef _WIN32
    if (type == QEvent::Show || type == QEvent::ActivationChange || type == QEvent::PaletteChange) RoundWindowCorners(*window);
#endif
    if (type == QEvent::Polish && !HasSecondaryWindowChrome(*window)) {
      // Other platforms keep the window manager’s native resize borders.
#ifdef _WIN32
      AddSecondaryTitleBar(*window);
#endif
    } else if (HasSecondaryWindowChrome(*window)) {
      if (auto* strip = window->findChild<QWidget*>("editorTitleBar", Qt::FindDirectChildrenOnly)) {
        auto* outline = window->findChild<QWidget*>("secondaryWindowOutline", Qt::FindDirectChildrenOnly);
        if (type == QEvent::Resize) {
          strip->resize(qMax(0, window->width() - 2 * WindowOutlineWidth()), strip->height());
          if (outline) outline->setGeometry(window->rect());
        }
        if (type == QEvent::ActivationChange && outline) outline->update();
        if (type == QEvent::Show) {
          strip->raise();
          if (outline) outline->raise();
#ifdef _WIN32
          EnableSecondaryFrame(*window);
#endif
        }
      }
    }
    return false;
  }

  bool nativeEventFilter(const QByteArray& type, void* message, qintptr* result) override {
#ifdef _WIN32
    if (type == "windows_generic_MSG") {
      const auto* msg = static_cast<MSG*>(message);
      if (msg->message == WM_NCCALCSIZE || msg->message == WM_NCHITTEST) {
        auto* window = QWidget::find(reinterpret_cast<WId>(msg->hwnd));
        if (window && HasSecondaryWindowChrome(*window))
          return HandleWindowFrameEvent(*window, message, result);
      }
    }
#endif
    return false;
  }
};

} // namespace

QWidget* CreateWindowTitleBar(QWidget& window) { return new TitleStrip(window); }

bool HasSecondaryWindowChrome(const QWidget& window) { return window.property(kCustomChrome).toBool(); }

void AddWindowCaptionButtons(QWidget& window, QHBoxLayout& row, bool minimize, bool maximize, bool close) {
  auto control = [&](const char* name, const char* label, CaptionControl kind) {
    auto* button = new CaptionButton(row.parentWidget(), kind);
    button->setObjectName(name);
    button->setAccessibleName(label);
    button->setToolTip(label);
    row.addWidget(button);
    return button;
  };
  if (minimize)
    QObject::connect(control("windowMinimize", "Minimize", CaptionControl::Minimize), &QToolButton::clicked,
                     &window, &QWidget::showMinimized);
  if (maximize)
    QObject::connect(control("windowMaximize", "Maximize / Restore", CaptionControl::Maximize),
                     &QToolButton::clicked, &window, [&window] {
      window.isMaximized() ? window.showNormal() : window.showMaximized();
    });
  if (close)
    QObject::connect(control("windowClose", "Close", CaptionControl::Close), &QToolButton::clicked,
                     &window, &QWidget::close);
}

bool HandleWindowFrameEvent(QWidget& window, void* message, qintptr* result) {
#ifdef _WIN32
  const auto* msg = static_cast<MSG*>(message);
  if (msg->message == WM_NCCALCSIZE) {
    // A maximized Win32 frame overhangs the monitor by the size of its sizing border.
    if (msg->wParam && IsZoomed(msg->hwnd) && !window.isFullScreen()) {
      auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(msg->lParam); // NOLINT(performance-no-int-to-ptr)
      const UINT dpi = GetDpiForWindow(msg->hwnd);
      const int borderX = GetSystemMetricsForDpi(SM_CXFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
      const int borderY = GetSystemMetricsForDpi(SM_CYFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
      params->rgrc[0].left += borderX;
      params->rgrc[0].right -= borderX;
      params->rgrc[0].top += borderY;
      params->rgrc[0].bottom -= borderY;
    }
    *result = 0;
    return true;
  }
  if (msg->message == WM_NCHITTEST) {
    POINT point{GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam)};
    ScreenToClient(msg->hwnd, &point);
    const qreal ratio = window.devicePixelRatioF();
    const QPoint local(qRound(point.x / ratio), qRound(point.y / ratio));
    if (!window.isMaximized() && !window.isFullScreen() &&
        !window.windowFlags().testFlag(Qt::MSWindowsFixedSizeDialogHint)) {
      const int edge = qMax(1, qRound(8 * ratio));
      const bool horizontal = window.minimumWidth() < window.maximumWidth();
      const bool vertical = window.minimumHeight() < window.maximumHeight();
      const bool left = horizontal && point.x < edge;
      const bool right = horizontal && point.x >= qRound(window.width() * ratio) - edge;
      const bool top = vertical && point.y < edge;
      const bool bottom = vertical && point.y >= qRound(window.height() * ratio) - edge;
      if (top && left) *result = HTTOPLEFT;
      else if (top && right) *result = HTTOPRIGHT;
      else if (bottom && left) *result = HTBOTTOMLEFT;
      else if (bottom && right) *result = HTBOTTOMRIGHT;
      else if (left) *result = HTLEFT;
      else if (right) *result = HTRIGHT;
      else if (top) *result = HTTOP;
      else if (bottom) *result = HTBOTTOM;
      if (left || right || top || bottom) return true;
    }
    *result = HTCLIENT;
    if (auto* title = window.findChild<QWidget*>("editorTitleBar", Qt::FindDirectChildrenOnly);
        title && title->isVisible() && title->geometry().contains(local)) {
      QWidget* child = window.childAt(local);
      while (child && child != title && !qobject_cast<QToolButton*>(child)) child = child->parentWidget();
      if (child == title) *result = HTCAPTION;
    }
    return true;
  }
#endif
  return false;
}

void InstallWindowChrome() {
  static QPointer<WindowChromeFilter> installed;
  if (!installed) installed = new WindowChromeFilter(*qApp);
}

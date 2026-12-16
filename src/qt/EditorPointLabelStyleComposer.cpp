#include <GoSurvey/Core/Units.hpp>
// Modal Civil 3D-style Label Style Composer for Point Label Styles (Toolspace -> Settings -> Point -> Label Styles).
#include "EditorWindow.hpp"
#include "QtAccent.hpp"

#include "GoSurvey/Survey/SurveyPointRecords.hpp"

#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFocusEvent>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

QString Utf8(const std::string& value) { return QString::fromUtf8(value.c_str()); }

std::string StdUtf8(const QString& value) { return value.toUtf8().toStdString(); }

QString BoolLabel(bool value) { return value ? QStringLiteral("True") : QStringLiteral("False"); }

bool IsDarkTheme() { return !qApp->property("cadLightTheme").toBool(); }

std::string NormalizeColorDisplay(const std::string& storage) {
  if (storage.empty() || storage == "ByBlock" || storage == "BYBLOCK") return "BYBLOCK";
  if (storage == "ByLayer" || storage == "BYLAYER") return "BYLAYER";
  return storage;
}

QColor ResolvePreviewColor(const std::string& storage, const std::string& fallbackStyleColor,
                           const QColor& defaultColor) {
  QColor color;
  if (!storage.empty() && EditorWindow::CadColorOf(storage, &color)) return color;
  if (!fallbackStyleColor.empty() && EditorWindow::CadColorOf(fallbackStyleColor, &color)) return color;
  return defaultColor;
}

QPixmap ColorSwatchPixmap(const std::string& storage, const QColor& fallback = QColor(232, 236, 242)) {
  QPixmap pm(13, 13);
  pm.fill(Qt::transparent);
  QColor c = fallback;
  EditorWindow::CadColorOf(storage, &c);
  QPainter p(&pm);
  p.setRenderHint(QPainter::Antialiasing, true);
  p.setBrush(c);
  p.setPen(QPen(QColor(115, 124, 136), 1.0));
  p.drawRoundedRect(QRectF(0.5, 0.5, 12.0, 12.0), 2.0, 2.0);
  return pm;
}

enum class ToolGlyph { Add, Copy, Delete, MoveUp, MoveDown };

QIcon MakeToolIcon(ToolGlyph glyph, bool dark) {
  auto drawVariant = [&](const QColor& stroke) {
    QPixmap pm(16, 16);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    QPen pen(stroke, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    switch (glyph) {
      case ToolGlyph::Add:
        p.drawLine(QPointF(8.0, 3.2), QPointF(8.0, 12.8));
        p.drawLine(QPointF(3.2, 8.0), QPointF(12.8, 8.0));
        break;
      case ToolGlyph::Copy:
        p.drawRoundedRect(QRectF(5.5, 5.5, 7.5, 8.0), 1.2, 1.2);
        p.drawLine(QPointF(3.0, 10.5), QPointF(3.0, 3.0));
        p.drawLine(QPointF(3.0, 3.0), QPointF(10.0, 3.0));
        break;
      case ToolGlyph::Delete:
        p.drawLine(QPointF(4.2, 4.2), QPointF(11.8, 11.8));
        p.drawLine(QPointF(11.8, 4.2), QPointF(4.2, 11.8));
        break;
      case ToolGlyph::MoveUp:
        p.drawLine(QPointF(8.0, 12.5), QPointF(8.0, 3.8));
        p.drawLine(QPointF(4.5, 7.2), QPointF(8.0, 3.5));
        p.drawLine(QPointF(11.5, 7.2), QPointF(8.0, 3.5));
        break;
      case ToolGlyph::MoveDown:
        p.drawLine(QPointF(8.0, 3.5), QPointF(8.0, 12.2));
        p.drawLine(QPointF(4.5, 8.8), QPointF(8.0, 12.5));
        p.drawLine(QPointF(11.5, 8.8), QPointF(8.0, 12.5));
        break;
    }
    return pm;
  };
  QIcon icon;
  const QColor normal = (glyph == ToolGlyph::Delete)
                            ? (dark ? QColor(232, 122, 114) : QColor(186, 56, 48))
                            : (dark ? QColor(220, 227, 234) : QColor(42, 50, 60));
  const QColor disabled = dark ? QColor(100, 109, 120) : QColor(168, 176, 186);
  icon.addPixmap(drawVariant(normal), QIcon::Normal, QIcon::Off);
  icon.addPixmap(drawVariant(disabled), QIcon::Disabled, QIcon::Off);
  return icon;
}

QString BuildComposerStylesheet(bool dark) {
  const QString base = dark ? QStringLiteral(R"(
    QDialog#pointLabelStyleComposer, QDialog#pointLabelTextComponentEditor {
      background: #2f3842;
      color: #e4eaf0;
    }
    QTabWidget#labelStyleComposerTabs::pane {
      border: 1px solid #434f5c;
      border-radius: 5px;
      background: #333d48;
      top: -1px;
    }
    QTabWidget#labelStyleComposerTabs QTabBar::tab {
      background: #2f3842;
      color: #9aa7b4;
      border: 1px solid #404c5a;
      border-bottom: none;
      border-top-left-radius: 4px;
      border-top-right-radius: 4px;
      padding: 6px 14px;
      margin-right: 3px;
      font-weight: 500;
    }
    QTabWidget#labelStyleComposerTabs QTabBar::tab:hover:!selected {
      color: #dce4ec;
      background: #38444f;
    }
    QTabWidget#labelStyleComposerTabs QTabBar::tab:selected {
      background: #333d48;
      color: #f3f7fa;
      border-color: #434f5c;
      border-top: 2px solid @strong@;
      font-weight: 600;
    }
    QFrame#lscCard, QFrame#lscPreviewCard {
      background: #2f3944;
      border: 1px solid #424d5b;
      border-radius: 5px;
    }
    QFrame#lscPreviewHeader {
      background: #37424f;
      border: none;
      border-bottom: 1px solid #424d5b;
      border-top-left-radius: 4px;
      border-top-right-radius: 4px;
    }
    QFrame#lscPreviewFooter {
      background: #2e3843;
      border: none;
      border-top: 1px solid #3f4a58;
      border-bottom-left-radius: 4px;
      border-bottom-right-radius: 4px;
    }
    QLabel#lscPreviewTitle, QLabel#lscToolbarLabel {
      color: #dce4ec;
      font-weight: 600;
    }
    QLabel#lscPreviewBadge {
      color: #b7c4d0;
      background: #3f4b5a;
      border: 1px solid #4a5766;
      border-radius: 10px;
      padding: 2px 9px;
      font-size: 11px;
    }
    QLabel#lscPreviewMeta, QLabel#lscFooterHint {
      color: #8b99a7;
      font-size: 11px;
    }
    QTreeWidget#lscGeneralTree, QTreeWidget#lscLayoutTree, QTreeWidget#lscDraggedTree, QTreeWidget#lscSummaryTree {
      background: #2e3742;
      border: 1px solid #424d5b;
      border-radius: 5px;
      outline: none;
      color: #dce4ec;
      show-decoration-selected: 0;
    }
    QTreeWidget#lscGeneralTree::item, QTreeWidget#lscLayoutTree::item, QTreeWidget#lscDraggedTree::item, QTreeWidget#lscSummaryTree::item {
      border-bottom: 1px solid #384350;
      padding: 2px 4px;
    }
    QTreeWidget#lscGeneralTree::item:hover, QTreeWidget#lscLayoutTree::item:hover, QTreeWidget#lscDraggedTree::item:hover, QTreeWidget#lscSummaryTree::item:hover {
      background: #343f4c;
    }
    QTreeWidget#lscGeneralTree QHeaderView::section, QTreeWidget#lscLayoutTree QHeaderView::section, QTreeWidget#lscDraggedTree QHeaderView::section, QTreeWidget#lscSummaryTree QHeaderView::section {
      background: #37424f;
      color: #a9b6c3;
      border: none;
      border-right: 1px solid #424e5c;
      border-bottom: 1px solid #434f5c;
      padding: 5px 8px;
      font-weight: 600;
      font-size: 11px;
    }
    QLineEdit, QComboBox, QDoubleSpinBox, QPlainTextEdit {
      background: #2a333d;
      color: #e6ecf2;
      border: 1px solid #465260;
      border-radius: 4px;
      padding: 2px 7px;
      selection-background-color: @fill@;
      selection-color: #ffffff;
    }
    QLineEdit:hover, QComboBox:hover, QDoubleSpinBox:hover, QPlainTextEdit:hover {
      border-color: #556374;
    }
    QLineEdit:focus, QComboBox:focus, QDoubleSpinBox:focus, QPlainTextEdit:focus {
      border-color: @strong@;
      background: #26303b;
    }
    QLineEdit:disabled, QComboBox:disabled, QDoubleSpinBox:disabled, QPlainTextEdit:disabled {
      color: #717d89;
      background: #2f3944;
      border-color: #3f4955;
    }
    QToolButton#lscToolBtn {
      background: #37424f;
      border: 1px solid #465261;
      border-radius: 4px;
      padding: 0px;
    }
    QToolButton#lscToolBtn:hover:enabled {
      background: #404d5d;
      border-color: @edge@;
    }
    QToolButton#lscToolBtn:pressed:enabled {
      background: @tint@;
      border-color: @strong@;
    }
    QToolButton#lscToolBtn:disabled {
      background: #303944;
      border-color: #3c4754;
    }
    QToolButton#lscCompContentsPicker {
      background: #394451;
      color: #dce4ec;
      border: 1px solid #485563;
      border-radius: 4px;
      font-weight: 600;
    }
    QToolButton#lscCompContentsPicker:hover:enabled {
      background: #424f5f;
      border-color: @edge@;
    }
    QPushButton#lscColorBtn {
      background: #2a333d;
      color: #e6ecf2;
      border: 1px solid #465260;
      border-radius: 4px;
      padding: 2px 8px;
      text-align: left;
    }
    QPushButton#lscColorBtn:hover:enabled {
      border-color: @edge@;
      background: #313b47;
    }
    QPushButton#lscOkButton, QPushButton#tceOkButton {
      background: @fill@;
      color: #ffffff;
      border: 1px solid @strong@;
      border-radius: 4px;
      padding: 5px 18px;
      font-weight: 600;
      min-width: 78px;
    }
    QPushButton#lscOkButton:hover:enabled, QPushButton#tceOkButton:hover:enabled {
      background: @fillHover@;
    }
    QPushButton#lscOkButton:disabled {
      background: #574e42;
      border-color: #61584b;
      color: #888078;
    }
    QPushButton#lscCancelButton, QPushButton#lscApplyButton, QPushButton#tceCancelButton, QPushButton#tceInsertButton {
      background: #394451;
      color: #e2e8ef;
      border: 1px solid #495665;
      border-radius: 4px;
      padding: 5px 16px;
      min-width: 78px;
    }
    QPushButton#lscCancelButton:hover:enabled, QPushButton#lscApplyButton:hover:enabled,
    QPushButton#tceCancelButton:hover:enabled, QPushButton#tceInsertButton:hover:enabled {
      background: #424f5d;
      border-color: @edge@;
    }
    QPushButton#lscApplyButton:disabled {
      color: #6d7885;
      background: #323b46;
      border-color: #3f4955;
    }
    QFrame#lscDivider {
      background: #424d5b;
      max-height: 1px;
      min-height: 1px;
    }
    QSplitter::handle:horizontal {
      width: 10px;
      background: transparent;
    }
    QSplitter::handle:horizontal:hover {
      background: #3f4b59;
      border-radius: 3px;
    }
  )") : QStringLiteral(R"(
    QDialog#pointLabelStyleComposer, QDialog#pointLabelTextComponentEditor {
      background: #f4f6f9;
      color: #1f262e;
    }
    QTabWidget#labelStyleComposerTabs::pane {
      border: 1px solid #cfd6df;
      border-radius: 5px;
      background: #ffffff;
      top: -1px;
    }
    QTabWidget#labelStyleComposerTabs QTabBar::tab {
      background: #ebeff4;
      color: #4f5c69;
      border: 1px solid #cfd6df;
      border-bottom: none;
      border-top-left-radius: 4px;
      border-top-right-radius: 4px;
      padding: 6px 14px;
      margin-right: 3px;
      font-weight: 500;
    }
    QTabWidget#labelStyleComposerTabs QTabBar::tab:selected {
      background: #ffffff;
      color: #1c232b;
      border-top: 2px solid @strong@;
      font-weight: 600;
    }
    QFrame#lscCard, QFrame#lscPreviewCard {
      background: #ffffff;
      border: 1px solid #d0d7e0;
      border-radius: 5px;
    }
    QFrame#lscPreviewHeader {
      background: #f1f4f8;
      border: none;
      border-bottom: 1px solid #d0d7e0;
      border-top-left-radius: 4px;
      border-top-right-radius: 4px;
    }
    QFrame#lscPreviewFooter {
      background: #f6f8fb;
      border: none;
      border-top: 1px solid #dce2ea;
      border-bottom-left-radius: 4px;
      border-bottom-right-radius: 4px;
    }
    QLabel#lscPreviewTitle, QLabel#lscToolbarLabel {
      color: #212932;
      font-weight: 600;
    }
    QLabel#lscPreviewBadge {
      color: #495664;
      background: #e3e8ef;
      border: 1px solid #cbd3dd;
      border-radius: 10px;
      padding: 2px 9px;
      font-size: 11px;
    }
    QLabel#lscPreviewMeta, QLabel#lscFooterHint {
      color: #5e6b78;
      font-size: 11px;
    }
    QTreeWidget#lscGeneralTree, QTreeWidget#lscLayoutTree, QTreeWidget#lscDraggedTree, QTreeWidget#lscSummaryTree {
      background: #ffffff;
      border: 1px solid #d0d7e0;
      border-radius: 5px;
      outline: none;
      color: #1f262e;
      show-decoration-selected: 0;
    }
    QTreeWidget#lscGeneralTree::item, QTreeWidget#lscLayoutTree::item, QTreeWidget#lscDraggedTree::item, QTreeWidget#lscSummaryTree::item {
      border-bottom: 1px solid #eef2f6;
      padding: 2px 4px;
    }
    QTreeWidget#lscGeneralTree QHeaderView::section, QTreeWidget#lscLayoutTree QHeaderView::section, QTreeWidget#lscDraggedTree QHeaderView::section, QTreeWidget#lscSummaryTree QHeaderView::section {
      background: #f1f4f8;
      color: #4f5c69;
      border: none;
      border-right: 1px solid #d8dfe7;
      border-bottom: 1px solid #cfd6df;
      padding: 5px 8px;
      font-weight: 600;
      font-size: 11px;
    }
    QLineEdit, QComboBox, QDoubleSpinBox, QPlainTextEdit {
      background: #ffffff;
      color: #1f262e;
      border: 1px solid #c3ccd6;
      border-radius: 4px;
      padding: 2px 7px;
      selection-background-color: @fill@;
      selection-color: #ffffff;
    }
    QLineEdit:focus, QComboBox:focus, QDoubleSpinBox:focus, QPlainTextEdit:focus {
      border-color: @strong@;
    }
    QToolButton#lscToolBtn, QToolButton#lscCompContentsPicker {
      background: #f2f5f8;
      color: #212932;
      border: 1px solid #c5ced8;
      border-radius: 4px;
    }
    QToolButton#lscToolBtn:hover:enabled, QToolButton#lscCompContentsPicker:hover:enabled {
      background: @hoverTint@;
      border-color: @edge@;
    }
    QPushButton#lscColorBtn {
      background: #ffffff;
      color: #1f262e;
      border: 1px solid #c3ccd6;
      border-radius: 4px;
      padding: 2px 8px;
      text-align: left;
    }
    QPushButton#lscOkButton, QPushButton#tceOkButton {
      background: @fill@;
      color: #ffffff;
      border: 1px solid @strong@;
      border-radius: 4px;
      padding: 5px 18px;
      font-weight: 600;
      min-width: 78px;
    }
    QPushButton#lscOkButton:hover:enabled, QPushButton#tceOkButton:hover:enabled {
      background: @fillHover@;
    }
    QPushButton#lscCancelButton, QPushButton#lscApplyButton, QPushButton#tceCancelButton, QPushButton#tceInsertButton {
      background: #f2f5f8;
      color: #1f262e;
      border: 1px solid #c3ccd6;
      border-radius: 4px;
      padding: 5px 16px;
      min-width: 78px;
    }
    QFrame#lscDivider {
      background: #d0d7e0;
      max-height: 1px;
      min-height: 1px;
    }
    QSplitter::handle:horizontal {
      width: 10px;
      background: transparent;
    }
  )");
  return QtApplyAccent(base, dark) + "\n" + QtInputSubcontrolStyle(dark);
}

std::string UniqueLabelStyleName(const std::vector<SurveyPointLabelStyleDefinition>& styles,
                                 const std::string& base) {
  auto exists = [&](const std::string& candidate) {
    return std::any_of(styles.begin(), styles.end(),
                       [&](const SurveyPointLabelStyleDefinition& s) { return s.name == candidate; });
  };
  if (!exists(base)) return base;
  for (int n = 2; n < 10000; ++n) {
    const std::string candidate = base + " (" + std::to_string(n) + ")";
    if (!exists(candidate)) return candidate;
  }
  return base;
}

std::string UniqueComponentName(const std::vector<SurveyPointLabelComponent>& components,
                                const std::string& base) {
  auto exists = [&](const std::string& candidate) {
    return std::any_of(components.begin(), components.end(),
                       [&](const SurveyPointLabelComponent& c) { return c.name == candidate; });
  };
  if (!exists(base)) return base;
  for (int n = 1; n < 10000; ++n) {
    const std::string candidate = base + "." + std::to_string(n);
    if (!exists(candidate)) return candidate;
  }
  return base;
}

// Modal dialog that does not close when Escape is pressed (Cancel / X still closes it).
class NoEscDialog : public QDialog {
 public:
  using QDialog::QDialog;

 protected:
  void keyPressEvent(QKeyEvent* event) override {
    if (event->key() == Qt::Key_Escape) {
      if (QWidget* focused = focusWidget()) focused->clearFocus();
      event->accept();
      return;
    }
    QDialog::keyPressEvent(event);
  }
};

// Numeric spinbox that immediately selects its full numeric value on click or focus
// so the user can start typing a new number right away.
class SelectAllDoubleSpinBox : public QDoubleSpinBox {
 public:
  explicit SelectAllDoubleSpinBox(QWidget* parent = nullptr) : QDoubleSpinBox(parent) {
    if (QLineEdit* le = lineEdit()) le->installEventFilter(this);
  }

 protected:
  void focusInEvent(QFocusEvent* event) override {
    QDoubleSpinBox::focusInEvent(event);
    if (event->reason() == Qt::MouseFocusReason) {
      m_SelectOnRelease = true;
    } else {
      QTimer::singleShot(0, this, [this] { selectAll(); });
    }
  }

  void keyPressEvent(QKeyEvent* event) override {
    if (event->key() == Qt::Key_Escape) {
      clearFocus();
      event->accept();
      return;
    }
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
      interpretText();
      selectAll();
      event->accept();
      return;
    }
    QDoubleSpinBox::keyPressEvent(event);
  }

  bool eventFilter(QObject* watched, QEvent* event) override {
    if (watched == lineEdit()) {
      if (event->type() == QEvent::MouseButtonPress) {
        auto* me = static_cast<QMouseEvent*>(event);
        if (me->button() == Qt::LeftButton && !hasFocus()) m_SelectOnRelease = true;
      } else if (event->type() == QEvent::MouseButtonRelease && m_SelectOnRelease) {
        m_SelectOnRelease = false;
        if (!lineEdit()->hasSelectedText()) selectAll();
      }
    }
    return QDoubleSpinBox::eventFilter(watched, event);
  }

 private:
  bool m_SelectOnRelease = false;
};

struct PreviewCameraState {
  double yawDeg = 0.0;
  double pitchDeg = 90.0;  // 90 = top-down plan view, down to 8 = oblique 3D
  double panX = 0.0;
  double panY = 0.0;
  double zoom = 1.0;

  void ResetTop() {
    yawDeg = 0.0;
    pitchDeg = 90.0;
    panX = 0.0;
    panY = 0.0;
    zoom = 1.0;
  }

  bool IsTopView() const {
    double normYaw = std::fmod(yawDeg, 360.0);
    if (normYaw > 180.0) normYaw -= 360.0;
    if (normYaw < -180.0) normYaw += 360.0;
    return pitchDeg >= 84.0 && std::fabs(normYaw) <= 6.0;
  }
};

// Interactive 3D pannable, orbitable, zoomable CAD preview canvas inside the Preview card.
class LabelStylePreviewWidget : public QWidget {
 public:
  explicit LabelStylePreviewWidget(std::shared_ptr<PreviewCameraState> camera, QWidget* parent = nullptr)
      : QWidget(parent), m_Camera(std::move(camera)) {
    setMinimumSize(270, 260);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setMouseTracking(true);
    setCursor(Qt::OpenHandCursor);
    setToolTip(QStringLiteral("Drag: Pan  •  Right-drag or Shift+drag: Orbit  •  Wheel: Zoom  •  Click TOP/3D: Reset"));
  }

  void SetStyle(const SurveyPointLabelStyleDefinition& style, int displayPrecision, bool draggedMode,
                int highlightedComponent, const AppCommandState& state) {
    m_Style = style;
    m_LegacyTemplates = state.drawing.display.surveyLabelTemplates;
    m_MetersPerDrawingUnit = GoSurvey::Core::MetersPerInsUnit(state.drawing.drawingInsUnits,
        state.drawing.drawingSettings.footDefinition == DrawingSettings::FootDefinition::UsSurvey);
    m_Precision = displayPrecision;
    m_DraggedMode = draggedMode;
    m_HighlightedComponent = highlightedComponent;
    update();
  }

 protected:
  QRectF ViewCubeRect() const { return QRectF(rect().right() - 50.0, rect().top() + 12.0, 38.0, 34.0); }

  QPointF Project(double wx, double wy, double wz) const {
    constexpr double kDegToRad = 3.14159265358979323846 / 180.0;
    const double yaw = m_Camera->yawDeg * kDegToRad;
    const double pitch = m_Camera->pitchDeg * kDegToRad;
    const double cy = std::cos(yaw);
    const double sy = std::sin(yaw);
    const double rx = wx * cy - wy * sy;
    const double ry = wx * sy + wy * cy;
    const double cxScreen = rect().width() * 0.5 + m_Camera->panX;
    const double cyScreen = rect().height() * 0.5 + m_Camera->panY;
    const double sx = cxScreen + rx * m_Camera->zoom;
    const double syScreen = cyScreen - (ry * std::sin(pitch) + wz * std::cos(pitch)) * m_Camera->zoom;
    return QPointF(sx, syScreen);
  }

  void mousePressEvent(QMouseEvent* event) override {
    const QPointF pos = event->position();
    if (event->button() == Qt::LeftButton && ViewCubeRect().contains(pos)) {
      m_Camera->ResetTop();
      update();
      event->accept();
      return;
    }
    const bool shiftHeld = (event->modifiers() & Qt::ShiftModifier) != 0;
    if (event->button() == Qt::RightButton ||
        ((event->button() == Qt::MiddleButton || event->button() == Qt::LeftButton) && shiftHeld)) {
      m_DragMode = DragMode::Orbit;
      m_LastPos = pos;
      setCursor(Qt::SizeAllCursor);
      event->accept();
      return;
    }
    if (event->button() == Qt::LeftButton || event->button() == Qt::MiddleButton) {
      m_DragMode = DragMode::Pan;
      m_LastPos = pos;
      setCursor(Qt::ClosedHandCursor);
      event->accept();
      return;
    }
    QWidget::mousePressEvent(event);
  }

  void mouseMoveEvent(QMouseEvent* event) override {
    const QPointF pos = event->position();
    const bool overCube = ViewCubeRect().contains(pos);
    if (overCube != m_HoverCube) {
      m_HoverCube = overCube;
      update();
    }
    if (m_DragMode == DragMode::None) {
      setCursor(overCube ? Qt::PointingHandCursor : Qt::OpenHandCursor);
      return;
    }
    const QPointF delta = pos - m_LastPos;
    m_LastPos = pos;
    if (m_DragMode == DragMode::Pan) {
      m_Camera->panX += delta.x();
      m_Camera->panY += delta.y();
    } else if (m_DragMode == DragMode::Orbit) {
      m_Camera->yawDeg = std::fmod(m_Camera->yawDeg + delta.x() * 0.55, 360.0);
      m_Camera->pitchDeg = std::clamp(m_Camera->pitchDeg - delta.y() * 0.45, 8.0, 90.0);
    }
    update();
    event->accept();
  }

  void mouseReleaseEvent(QMouseEvent* event) override {
    if (m_DragMode != DragMode::None) {
      m_DragMode = DragMode::None;
      setCursor(ViewCubeRect().contains(event->position()) ? Qt::PointingHandCursor : Qt::OpenHandCursor);
      event->accept();
      return;
    }
    QWidget::mouseReleaseEvent(event);
  }

  void mouseDoubleClickEvent(QMouseEvent* event) override {
    if (event->button() == Qt::LeftButton || event->button() == Qt::MiddleButton) {
      m_Camera->ResetTop();
      update();
      event->accept();
      return;
    }
    QWidget::mouseDoubleClickEvent(event);
  }

  void wheelEvent(QWheelEvent* event) override {
    const double delta = static_cast<double>(event->angleDelta().y());
    if (std::fabs(delta) < 1e-6) return;
    const double oldZoom = m_Camera->zoom;
    const double factor = std::pow(1.12, delta / 120.0);
    const double newZoom = std::clamp(oldZoom * factor, 0.35, 4.5);
    const QPointF cursor = event->position();
    const double cx = rect().width() * 0.5;
    const double cy = rect().height() * 0.5;
    const double ratio = newZoom / oldZoom;
    m_Camera->panX = (cursor.x() - cx) - ((cursor.x() - cx) - m_Camera->panX) * ratio;
    m_Camera->panY = (cursor.y() - cy) - ((cursor.y() - cy) - m_Camera->panY) * ratio;
    m_Camera->zoom = newZoom;
    update();
    event->accept();
  }

  void leaveEvent(QEvent* event) override {
    if (m_HoverCube) {
      m_HoverCube = false;
      update();
    }
    QWidget::leaveEvent(event);
  }

  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);

    const QRect r = rect();
    painter.fillRect(r, QColor(22, 27, 34));

    // Projected 3D ground grid on Z = 0 plane.
    constexpr int kExtent = 240;
    constexpr int kStep = 30;
    for (int g = -kExtent; g <= kExtent; g += kStep) {
      const bool major = (g == 0);
      painter.setPen(QPen(major ? QColor(48, 58, 72) : QColor(33, 40, 50), major ? 1.1 : 1.0));
      painter.drawLine(Project(g, -kExtent, 0.0), Project(g, kExtent, 0.0));
      painter.drawLine(Project(-kExtent, g, 0.0), Project(kExtent, g, 0.0));
    }

    // Subtle 3D world axes triad at origin when orbited away from pure TOP.
    const bool tilted = m_Camera->pitchDeg < 88.0;
    if (tilted || std::fabs(m_Camera->yawDeg) > 1.0) {
      const QPointF o = Project(0.0, 0.0, 0.0);
      painter.setPen(QPen(QColor(214, 86, 86, 175), 1.3));
      painter.drawLine(o, Project(34.0, 0.0, 0.0));
      painter.setPen(QPen(QColor(86, 194, 118, 175), 1.3));
      painter.drawLine(o, Project(0.0, 34.0, 0.0));
      if (tilted) {
        painter.setPen(QPen(QColor(88, 156, 232, 185), 1.3));
        painter.drawLine(o, Project(0.0, 0.0, 34.0));
      }
    }

    // Two sample survey points matching Civil 3D's Point Label Style preview, with 3D elevations.
    SurveyPoint sampleA{};
    sampleA.id = 101;
    sampleA.easting = 963.9980;
    sampleA.northing = 1365.5194;
    sampleA.elevation = 84.97;
    sampleA.description = "RANDOM";
    sampleA.rawDescription = "RND";

    SurveyPoint sampleB{};
    sampleB.id = 102;
    sampleB.easting = 948.2100;
    sampleB.northing = 1342.1050;
    sampleB.elevation = 85.42;
    sampleB.description = "RANDOM";
    sampleB.rawDescription = "RND";

    const QColor defaultTextColor(234, 240, 246);
    const QColor accentHighlight(242, 155, 68);
    const bool viewAligned = m_Style.orientationReference == "View";

    auto drawPoint = [&](const SurveyPoint& pt, double wx, double wy, double wz, bool showHighlight) {
      const QPointF pos = Project(wx, wy, wz);
      if (tilted) {
        const QPointF ground = Project(wx, wy, 0.0);
        painter.setPen(QPen(QColor(115, 130, 148, 130), 1.0, Qt::DashLine));
        painter.drawLine(ground, pos);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(115, 130, 148, 150));
        painter.drawEllipse(ground, 2.2, 2.2);
      }

      // True 3D X marker in the point's XY plane.
      constexpr double worldArm = 9.0;
      painter.setPen(QPen(QColor(242, 155, 68), 1.45, Qt::SolidLine, Qt::RoundCap));
      painter.drawLine(Project(wx - worldArm, wy - worldArm, wz), Project(wx + worldArm, wy + worldArm, wz));
      painter.drawLine(Project(wx - worldArm, wy + worldArm, wz), Project(wx + worldArm, wy - worldArm, wz));

      if (!m_Style.visible) return;

      const double zoomScale = std::clamp(m_Camera->zoom, 0.55, 2.6);
      const double pxPerIn = 140.0 * zoomScale;
      const double markerHalfIn = worldArm / pxPerIn;
      const QString fontName = m_Style.fontFamily.empty() ? QStringLiteral("Segoe UI") : Utf8(m_Style.fontFamily);
      auto measureIn = [&](const std::string& partText, float heightIn, double* outW, double* outH) {
        QFont f(fontName);
        const double px = std::clamp(static_cast<double>(heightIn) * pxPerIn, 9.0, 42.0);
        f.setPixelSize(static_cast<int>(std::lround(px)));
        const QFontMetricsF fm(f);
        const QRectF bounds = fm.boundingRect(QRectF(0, 0, 500, 240), Qt::AlignLeft | Qt::AlignTop, Utf8(partText));
        *outW = bounds.width() / pxPerIn;
        *outH = bounds.height() / pxPerIn;
      };
      const auto parts = LayoutSurveyPointLabelComponents(pt, m_Style, markerHalfIn, m_Precision, 0.0, 0.0,
                                                          measureIn, m_DraggedMode,
                                                          {m_MetersPerDrawingUnit, &m_LegacyTemplates,
                                                           viewAligned ? 0.0 : m_Camera->yawDeg});
      if (parts.empty()) return;

      QPointF origin = pos;
      if (m_DraggedMode) {
        const QPointF draggedShift(44.0 * zoomScale, -22.0 * zoomScale);
        origin = pos + draggedShift;
        if (m_Style.leaderVisible) {
          const QColor leaderCol = ResolvePreviewColor(m_Style.leaderColor, m_Style.color, QColor(196, 208, 222));
          painter.setPen(QPen(leaderCol, 1.15));
          painter.drawLine(pos, QPointF(origin.x() - 8.0 * zoomScale, origin.y()));
          painter.drawLine(QPointF(origin.x() - 8.0 * zoomScale, origin.y()), origin);
        }
      }

      for (const SurveyPointLabelPlacedPart& part : parts) {
        QFont f(fontName);
        const double px = std::clamp(static_cast<double>(part.textHeightIn) * pxPerIn, 9.0, 42.0);
        f.setPixelSize(static_cast<int>(std::lround(px)));
        const QString text = Utf8(part.text);
        const QFontMetricsF fm(f);
        const QRectF bounds = fm.boundingRect(QRectF(0, 0, 500, 240), Qt::AlignLeft | Qt::AlignTop, text);
        const QColor partColor = ResolvePreviewColor(part.color, m_Style.color, defaultTextColor);

        const double heading = viewAligned ? 0.0 : m_Camera->yawDeg;
        QTransform orientation;
        orientation.rotate(-heading);
        const double rotDeg = -static_cast<double>(part.rotationDeg) - heading;
        const QPointF attachScreen = origin + orientation.map(QPointF(part.attachX * pxPerIn, -part.attachY * pxPerIn));
        const QPointF topLeftLocal((part.left - part.attachX) * pxPerIn, -(part.top - part.attachY) * pxPerIn);
        painter.save();
        painter.translate(attachScreen);
        if (std::fabs(rotDeg) > 1e-3) painter.rotate(rotDeg);
        painter.translate(topLeftLocal);
        const double pad = std::clamp(static_cast<double>(part.borderGapIn) * pxPerIn, 2.5, 12.0);
        const QRectF box(-pad, -pad * 0.45, bounds.width() + pad * 2.0, bounds.height() + pad * 0.9);
        if (part.backgroundMask) painter.fillRect(box, QColor(22, 27, 34, 240));
        if (part.borderVisible) {
          painter.setPen(QPen(partColor, 1.0));
          painter.drawRect(box);
        } else if (showHighlight && m_HighlightedComponent >= 0 && part.componentIndex == m_HighlightedComponent) {
          QPen hiPen(QColor(accentHighlight.red(), accentHighlight.green(), accentHighlight.blue(), 145), 1.0,
                     Qt::DashLine);
          painter.setPen(hiPen);
          painter.setBrush(QColor(accentHighlight.red(), accentHighlight.green(), accentHighlight.blue(), 22));
          painter.drawRoundedRect(box, 2.5, 2.5);
        }
        painter.setFont(f);
        painter.setPen(partColor);
        painter.drawText(QRectF(0, 0, bounds.width() + 8.0, bounds.height() + 4.0),
                         Qt::AlignLeft | Qt::AlignTop, text);
        painter.restore();
      }
    };

    drawPoint(sampleA, 28.0, 44.0, 14.0, true);
    drawPoint(sampleB, -68.0, -48.0, 26.0, false);

    // Interactive ViewCube reset button in top-right corner.
    const QRectF topBadge = ViewCubeRect();
    const bool isTop = m_Camera->IsTopView();
    painter.setPen(QPen(m_HoverCube ? accentHighlight : QColor(74, 84, 98), 1.1));
    painter.setBrush(m_HoverCube ? QColor(68, 78, 92, 235) : QColor(48, 56, 66, 215));
    painter.drawRoundedRect(topBadge, 4.0, 4.0);
    QFont badgeFont = font();
    badgeFont.setPointSize(7);
    badgeFont.setBold(true);
    painter.setFont(badgeFont);
    painter.setPen(m_HoverCube ? QColor(255, 240, 220) : QColor(214, 222, 232));
    painter.drawText(topBadge, Qt::AlignCenter, isTop ? QStringLiteral("TOP") : QStringLiteral("3D"));

    // Bottom overlay: WCS on left, subtle navigation hint on right.
    QFont hudFont = font();
    hudFont.setPointSize(7);
    painter.setFont(hudFont);
    painter.setPen(QColor(112, 124, 138));
    painter.drawText(r.adjusted(10, 0, -10, -8), Qt::AlignLeft | Qt::AlignBottom, QStringLiteral("WCS"));
    painter.drawText(r.adjusted(10, 0, -10, -8), Qt::AlignRight | Qt::AlignBottom,
                     QStringLiteral("Drag: Pan  •  Right-drag: Orbit  •  Wheel: Zoom"));

    if (!m_Style.visible) {
      QFont hintFont = font();
      hintFont.setPointSize(9);
      painter.setFont(hintFont);
      painter.setPen(QColor(154, 166, 180));
      painter.drawText(r, Qt::AlignCenter, QStringLiteral("Label visibility is False"));
    }
  }

 private:
  enum class DragMode { None, Pan, Orbit };
  std::shared_ptr<PreviewCameraState> m_Camera;
  SurveyPointLabelStyleDefinition m_Style;
  SurveyLabelStyleTemplates m_LegacyTemplates;
  double m_MetersPerDrawingUnit = 0.0;
  int m_Precision = 2;
  bool m_DraggedMode = false;
  int m_HighlightedComponent = -1;
  DragMode m_DragMode = DragMode::None;
  QPointF m_LastPos;
  bool m_HoverCube = false;
};

struct PreviewCardHandles {
  LabelStylePreviewWidget* canvas = nullptr;
  QLabel* meta = nullptr;
};

QWidget* BuildPreviewCard(QWidget* parent, const QString& badgeText,
                          const std::shared_ptr<PreviewCameraState>& camera, PreviewCardHandles& out) {
  auto* card = new QFrame(parent);
  card->setObjectName(QStringLiteral("lscPreviewCard"));
  auto* cardLayout = new QVBoxLayout(card);
  cardLayout->setContentsMargins(0, 0, 0, 0);
  cardLayout->setSpacing(0);

  auto* header = new QFrame(card);
  header->setObjectName(QStringLiteral("lscPreviewHeader"));
  header->setFixedHeight(34);
  auto* headerLayout = new QHBoxLayout(header);
  headerLayout->setContentsMargins(10, 4, 10, 4);
  headerLayout->setSpacing(6);
  auto* title = new QLabel(QStringLiteral("Preview"), header);
  title->setObjectName(QStringLiteral("lscPreviewTitle"));
  headerLayout->addWidget(title);
  headerLayout->addStretch(1);
  auto* badge = new QLabel(badgeText, header);
  badge->setObjectName(QStringLiteral("lscPreviewBadge"));
  headerLayout->addWidget(badge);
  cardLayout->addWidget(header);

  out.canvas = new LabelStylePreviewWidget(camera, card);
  cardLayout->addWidget(out.canvas, 1);

  auto* footer = new QFrame(card);
  footer->setObjectName(QStringLiteral("lscPreviewFooter"));
  footer->setFixedHeight(26);
  auto* footerLayout = new QHBoxLayout(footer);
  footerLayout->setContentsMargins(10, 2, 10, 2);
  out.meta = new QLabel(footer);
  out.meta->setObjectName(QStringLiteral("lscPreviewMeta"));
  footerLayout->addWidget(out.meta, 1);
  cardLayout->addWidget(footer);

  return card;
}

void UpdatePreviewMeta(QLabel* meta, const SurveyPointLabelStyleDefinition& style) {
  if (meta == nullptr) return;
  if (!style.visible) {
    meta->setText(QStringLiteral("Label hidden  •  Layer: ") + Utf8(style.layer.empty() ? "0" : style.layer));
    return;
  }
  const auto comps = MaterializeSurveyPointLabelComponents(style);
  int visibleCount = 0;
  float firstH = style.textHeightPlottedInches > 0.f ? style.textHeightPlottedInches : 0.10f;
  bool gotH = false;
  for (const auto& c : comps) {
    if (!c.visible) continue;
    ++visibleCount;
    if (!gotH && c.textHeightPlottedInches > 0.f) {
      firstH = c.textHeightPlottedInches;
      gotH = true;
    }
  }
  meta->setText(QStringLiteral("%1 visible %2  •  %3\"  •  Layer: %4")
                    .arg(visibleCount)
                    .arg(visibleCount == 1 ? QStringLiteral("component") : QStringLiteral("components"))
                    .arg(QString::number(firstH, 'f', 4))
                    .arg(Utf8(style.layer.empty() ? "0" : style.layer)));
}

bool RunTextComponentEditor(QWidget* parent, QString* contents, int displayPrecision) {
  const bool dark = IsDarkTheme();
  QDialog dlg(parent);
  dlg.setObjectName(QStringLiteral("pointLabelTextComponentEditor"));
  dlg.setWindowTitle(QStringLiteral("Text Component Editor - Contents"));
  dlg.setWindowModality(Qt::WindowModal);
  dlg.setStyleSheet(BuildComposerStylesheet(dark));
  dlg.resize(660, 380);

  auto* root = new QVBoxLayout(&dlg);
  root->setContentsMargins(14, 14, 14, 14);
  root->setSpacing(10);

  auto* body = new QHBoxLayout;
  body->setSpacing(12);

  // Left card: property builder.
  auto* leftCard = new QFrame(&dlg);
  leftCard->setObjectName(QStringLiteral("lscCard"));
  leftCard->setFixedWidth(230);
  auto* leftBox = new QVBoxLayout(leftCard);
  leftBox->setContentsMargins(12, 12, 12, 12);
  leftBox->setSpacing(8);
  auto* propTitle = new QLabel(QStringLiteral("Insert Property"), leftCard);
  propTitle->setObjectName(QStringLiteral("lscToolbarLabel"));
  leftBox->addWidget(propTitle);

  auto* propCombo = new QComboBox(leftCard);
  propCombo->setObjectName(QStringLiteral("tcePropertyCombo"));
  propCombo->setFixedHeight(26);
  propCombo->addItem(QStringLiteral("Point Number"), QStringLiteral("Point Number"));
  propCombo->addItem(QStringLiteral("Point Elevation"), QStringLiteral("Point Elevation"));
  propCombo->addItem(QStringLiteral("Full Description"), QStringLiteral("Full Description"));
  propCombo->addItem(QStringLiteral("Raw Description"), QStringLiteral("Raw Description"));
  propCombo->addItem(QStringLiteral("Northing"), QStringLiteral("Northing"));
  propCombo->addItem(QStringLiteral("Easting"), QStringLiteral("Easting"));
  leftBox->addWidget(propCombo);

  auto* modForm = new QFormLayout;
  modForm->setContentsMargins(0, 4, 0, 4);
  modForm->setSpacing(8);
  auto* precCombo = new QComboBox(leftCard);
  precCombo->setObjectName(QStringLiteral("tcePrecisionCombo"));
  precCombo->setFixedHeight(26);
  precCombo->addItem(QStringLiteral("1 (0 dec)"), QStringLiteral("P0"));
  precCombo->addItem(QStringLiteral("0.1 (1 dec)"), QStringLiteral("P1"));
  precCombo->addItem(QStringLiteral("0.01 (2 dec)"), QStringLiteral("P2"));
  precCombo->addItem(QStringLiteral("0.001 (3 dec)"), QStringLiteral("P3"));
  precCombo->addItem(QStringLiteral("0.0001 (4 dec)"), QStringLiteral("P4"));
  precCombo->setCurrentIndex(2);
  modForm->addRow(QStringLiteral("Precision"), precCombo);

  auto* capCombo = new QComboBox(leftCard);
  capCombo->setObjectName(QStringLiteral("tceCaseCombo"));
  capCombo->setFixedHeight(26);
  capCombo->addItem(QStringLiteral("Preserve"), QStringLiteral("CP"));
  capCombo->addItem(QStringLiteral("UPPERCASE"), QStringLiteral("CU"));
  capCombo->addItem(QStringLiteral("lowercase"), QStringLiteral("CL"));
  modForm->addRow(QStringLiteral("Case"), capCombo);
  leftBox->addLayout(modForm);

  auto* insertBtn = new QPushButton(QStringLiteral("Insert  →"), leftCard);
  insertBtn->setObjectName(QStringLiteral("tceInsertButton"));
  insertBtn->setFixedHeight(28);
  leftBox->addWidget(insertBtn);
  leftBox->addStretch(1);
  body->addWidget(leftCard, 0);

  // Right card: expression editor + live sample output.
  auto* rightCard = new QFrame(&dlg);
  rightCard->setObjectName(QStringLiteral("lscCard"));
  auto* rightBox = new QVBoxLayout(rightCard);
  rightBox->setContentsMargins(12, 12, 12, 12);
  rightBox->setSpacing(8);
  auto* exprTitle = new QLabel(QStringLiteral("Expression  (use \\P for a new line)"), rightCard);
  exprTitle->setObjectName(QStringLiteral("lscToolbarLabel"));
  rightBox->addWidget(exprTitle);

  auto* editor = new QPlainTextEdit(rightCard);
  editor->setObjectName(QStringLiteral("tceEditor"));
  editor->setPlainText(*contents);
  rightBox->addWidget(editor, 1);

  auto* previewLabel = new QLabel(rightCard);
  previewLabel->setObjectName(QStringLiteral("tcePreview"));
  previewLabel->setWordWrap(true);
  previewLabel->setStyleSheet(
      dark ? QStringLiteral("background:#2a333d; border:1px solid #404c5b; border-radius:4px; padding:6px 8px; color:#d4dee8;")
           : QStringLiteral("background:#f3f6fa; border:1px solid #d0d7e0; border-radius:4px; padding:6px 8px; color:#242d36;"));
  rightBox->addWidget(previewLabel);
  body->addWidget(rightCard, 1);

  root->addLayout(body, 1);

  auto* divider = new QFrame(&dlg);
  divider->setObjectName(QStringLiteral("lscDivider"));
  root->addWidget(divider);

  auto* buttons = new QHBoxLayout;
  buttons->setSpacing(8);
  buttons->addStretch(1);
  auto* okBtn = new QPushButton(QStringLiteral("OK"), &dlg);
  okBtn->setObjectName(QStringLiteral("tceOkButton"));
  okBtn->setDefault(true);
  auto* cancelBtn = new QPushButton(QStringLiteral("Cancel"), &dlg);
  cancelBtn->setObjectName(QStringLiteral("tceCancelButton"));
  buttons->addWidget(okBtn);
  buttons->addWidget(cancelBtn);
  root->addLayout(buttons);

  auto syncModifierVisibility = [&]() {
    const QString prop = propCombo->currentData().toString();
    const bool isNumeric =
        prop == QStringLiteral("Point Elevation") || prop == QStringLiteral("Northing") ||
        prop == QStringLiteral("Easting");
    const bool isDesc =
        prop == QStringLiteral("Full Description") || prop == QStringLiteral("Raw Description");
    precCombo->setEnabled(isNumeric);
    capCombo->setEnabled(isDesc);
  };
  auto syncPreview = [&]() {
    SurveyPoint sample{};
    sample.id = 104;
    sample.easting = 963.9980;
    sample.northing = 1365.5194;
    sample.elevation = 84.9692;
    sample.description = "SUBGRADE";
    sample.rawDescription = "SG";
    const std::string rendered =
        FormatSurveyPointLabelExpression(sample, StdUtf8(editor->toPlainText()), displayPrecision);
    previewLabel->setText(
        QStringLiteral("Sample output:  ") +
        (rendered.empty() ? QStringLiteral("(empty)") : Utf8(rendered).replace('\n', QStringLiteral("  ↵  "))));
  };
  syncModifierVisibility();
  syncPreview();

  QObject::connect(propCombo, qOverload<int>(&QComboBox::currentIndexChanged), &dlg, [&](int) {
    syncModifierVisibility();
  });
  QObject::connect(insertBtn, &QPushButton::clicked, &dlg, [&]() {
    const QString prop = propCombo->currentData().toString();
    QString token;
    if (prop == QStringLiteral("Point Number")) {
      token = QStringLiteral("<[Point Number(Sn)]>");
    } else if (prop == QStringLiteral("Point Elevation") || prop == QStringLiteral("Northing") ||
               prop == QStringLiteral("Easting")) {
      token = QStringLiteral("<[") + prop + QStringLiteral("(Uft|") + precCombo->currentData().toString() +
              QStringLiteral("|RN|AP|Sn|OF)]>");
    } else {
      token = QStringLiteral("<[") + prop + QStringLiteral("(") + capCombo->currentData().toString() +
              QStringLiteral(")]>");
    }
    editor->insertPlainText(token);
    editor->setFocus();
  });
  QObject::connect(editor, &QPlainTextEdit::textChanged, &dlg, syncPreview);
  QObject::connect(okBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
  QObject::connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);

  if (dlg.exec() != QDialog::Accepted) return false;
  *contents = editor->toPlainText();
  return true;
}

QTreeWidget* MakePropertyTree(QWidget* parent, const char* objectName) {
  auto* tree = new QTreeWidget(parent);
  tree->setObjectName(QString::fromLatin1(objectName));
  tree->setColumnCount(2);
  tree->setHeaderLabels({QStringLiteral("Property"), QStringLiteral("Value")});
  tree->setRootIsDecorated(true);
  tree->setAlternatingRowColors(false);
  tree->setSelectionMode(QAbstractItemView::NoSelection);
  tree->setFocusPolicy(Qt::NoFocus);
  tree->setIndentation(16);
  tree->header()->setStretchLastSection(true);
  tree->header()->setSectionResizeMode(0, QHeaderView::Interactive);
  tree->header()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  tree->setColumnWidth(0, 178);
  return tree;
}

QTreeWidgetItem* AddCategoryRow(QTreeWidget* tree, const QString& title, bool dark) {
  auto* cat = new QTreeWidgetItem(tree, {title, QString()});
  cat->setFirstColumnSpanned(true);
  QFont f = cat->font(0);
  f.setBold(true);
  cat->setFont(0, f);
  cat->setBackground(0, dark ? QColor(57, 68, 82) : QColor(238, 242, 247));
  cat->setForeground(0, dark ? QColor(238, 243, 248) : QColor(30, 38, 48));
  cat->setSizeHint(0, QSize(0, 28));
  cat->setExpanded(true);
  cat->setFlags(Qt::ItemIsEnabled);
  return cat;
}

QTreeWidgetItem* AddPropRow(QTreeWidgetItem* category, const QString& label, QWidget* editor) {
  auto* row = new QTreeWidgetItem(category, {label, QString()});
  row->setFlags(Qt::ItemIsEnabled);
  row->setSizeHint(0, QSize(0, 32));
  row->setSizeHint(1, QSize(0, 32));
  if (editor != nullptr) {
    auto* cell = new QWidget(category->treeWidget());
    auto* lay = new QHBoxLayout(cell);
    lay->setContentsMargins(4, 3, 6, 3);
    lay->setSpacing(0);
    editor->setMinimumHeight(25);
    editor->setMaximumHeight(25);
    lay->addWidget(editor, 1);
    category->treeWidget()->setItemWidget(row, 1, cell);
  }
  return row;
}

void PopulateAnchorCombo(QComboBox* combo) {
  static const char* kAnchors[] = {
      "Top Left",    "Top Center",    "Top Right",
      "Middle Left", "Middle Center", "Middle Right",
      "Bottom Left", "Bottom Center", "Bottom Right",
  };
  for (const char* a : kAnchors) combo->addItem(QString::fromLatin1(a));
}

void SetComboByTextInsensitive(QComboBox* combo, const std::string& text) {
  const QString q = Utf8(text);
  for (int i = 0; i < combo->count(); ++i) {
    if (combo->itemText(i).compare(q, Qt::CaseInsensitive) == 0) {
      combo->setCurrentIndex(i);
      return;
    }
  }
  if (combo->isEditable()) combo->setCurrentText(q);
}

void UpdateColorButton(QPushButton* button, const std::string& storage) {
  button->setIcon(QIcon(ColorSwatchPixmap(storage)));
  button->setIconSize(QSize(13, 13));
  button->setText(QStringLiteral("  ") + QString::fromUtf8(NormalizeColorDisplay(storage).c_str()));
}

bool RunPointLabelStyleComposerDialog(EditorWindow* window, AppCommandState& state,
                                      SurveyPointLabelStyleDefinition initialStyle,
                                      const std::string& originalName, bool isNewStyle,
                                      bool readOnly, std::function<void()> onApplied) {
  const bool dark = IsDarkTheme();
  SurveyPointLabelStyleDefinition working = std::move(initialStyle);
  working.components = MaterializeSurveyPointLabelComponents(working);
  if (working.layer.empty()) working.layer = "0";
  if (working.orientationReference.empty()) working.orientationReference = "Object";
  if (working.leaderColor.empty()) working.leaderColor = "ByBlock";
  if (working.draggedTextHeightInches <= 0.f)
    working.draggedTextHeightInches = working.textHeightPlottedInches > 0.f ? working.textHeightPlottedInches : 0.10f;

  // Track the currently saved name so repeated Apply clicks update the same entry cleanly.
  std::string committedName = originalName;
  bool committedAsNew = !isNewStyle;
  int activeComponent = working.components.empty() ? -1 : 0;
  auto sharedCamera = std::make_shared<PreviewCameraState>();

  NoEscDialog dialog(window);
  dialog.setObjectName(QStringLiteral("pointLabelStyleComposer"));
  dialog.setWindowModality(Qt::WindowModal);
  dialog.setWindowTitle(QStringLiteral("Label Style Composer - ") + Utf8(working.name));
  dialog.setStyleSheet(BuildComposerStylesheet(dark));
  dialog.setMinimumSize(800, 520);
  dialog.resize(940, 620);

  auto* root = new QVBoxLayout(&dialog);
  root->setContentsMargins(12, 12, 12, 12);
  root->setSpacing(10);

  auto* tabs = new QTabWidget(&dialog);
  tabs->setObjectName(QStringLiteral("labelStyleComposerTabs"));
  tabs->setDocumentMode(false);
  root->addWidget(tabs, 1);

  // --- Tab 1: Information ---
  auto* infoPage = new QWidget(&dialog);
  auto* infoOuter = new QVBoxLayout(infoPage);
  infoOuter->setContentsMargins(14, 14, 14, 14);
  infoOuter->setSpacing(10);

  auto* infoCard = new QFrame(infoPage);
  infoCard->setObjectName(QStringLiteral("lscCard"));
  auto* infoCardLayout = new QVBoxLayout(infoCard);
  infoCardLayout->setContentsMargins(16, 16, 16, 16);
  infoCardLayout->setSpacing(10);

  auto* infoForm = new QFormLayout;
  infoForm->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
  infoForm->setHorizontalSpacing(16);
  infoForm->setVerticalSpacing(10);

  auto* nameEdit = new QLineEdit(Utf8(working.name), infoCard);
  nameEdit->setObjectName(QStringLiteral("lscNameEdit"));
  nameEdit->setFixedHeight(28);
  nameEdit->setReadOnly(readOnly);
  infoForm->addRow(QStringLiteral("Name:"), nameEdit);

  auto* validationLabel = new QLabel(infoCard);
  validationLabel->setObjectName(QStringLiteral("lscValidationLabel"));
  validationLabel->setStyleSheet(QStringLiteral("color:#e06c5c; font-size:11px;"));
  validationLabel->setVisible(false);
  infoForm->addRow(QString(), validationLabel);

  auto* descEdit = new QPlainTextEdit(Utf8(working.description), infoCard);
  descEdit->setObjectName(QStringLiteral("lscDescriptionEdit"));
  descEdit->setMaximumHeight(110);
  descEdit->setReadOnly(readOnly);
  infoForm->addRow(QStringLiteral("Description:"), descEdit);

  auto* createdByEdit = new QLineEdit(Utf8(working.createdBy.empty() ? "GoSurvey" : working.createdBy), infoCard);
  createdByEdit->setObjectName(QStringLiteral("lscCreatedByEdit"));
  createdByEdit->setFixedHeight(28);
  createdByEdit->setReadOnly(readOnly);
  infoForm->addRow(QStringLiteral("Created by:"), createdByEdit);

  auto* modifiedByEdit = new QLineEdit(Utf8(working.lastModifiedBy), infoCard);
  modifiedByEdit->setObjectName(QStringLiteral("lscModifiedByEdit"));
  modifiedByEdit->setFixedHeight(28);
  modifiedByEdit->setReadOnly(readOnly);
  infoForm->addRow(QStringLiteral("Last modified by:"), modifiedByEdit);

  infoCardLayout->addLayout(infoForm);
  infoOuter->addWidget(infoCard);
  infoOuter->addStretch(1);
  tabs->addTab(infoPage, QStringLiteral("Information"));

  // --- Tab 2: General ---
  auto* generalPage = new QWidget(&dialog);
  auto* generalSplit = new QSplitter(Qt::Horizontal, generalPage);
  generalSplit->setChildrenCollapsible(false);

  auto* generalTree = MakePropertyTree(generalSplit, "lscGeneralTree");
  auto* generalCatLabel = AddCategoryRow(generalTree, QStringLiteral("Label"), dark);

  auto* textStyleCombo = new QComboBox(generalTree);
  textStyleCombo->setEditable(true);
  textStyleCombo->setEnabled(!readOnly);
  auto addUniqueItem = [](QComboBox* combo, const QString& text) {
    if (text.isEmpty()) return;
    for (int i = 0; i < combo->count(); ++i)
      if (combo->itemText(i).compare(text, Qt::CaseInsensitive) == 0) return;
    combo->addItem(text);
  };
  addUniqueItem(textStyleCombo, QStringLiteral("Standard"));
  for (const auto& ts : state.drawing.textStyles) {
    addUniqueItem(textStyleCombo, Utf8(ts.fontFamily.empty() ? ts.name : ts.fontFamily));
  }
  addUniqueItem(textStyleCombo, QStringLiteral("Simplex"));
  addUniqueItem(textStyleCombo, QStringLiteral("Arial"));
  addUniqueItem(textStyleCombo, QStringLiteral("Segoe UI"));
  if (!working.fontFamily.empty()) addUniqueItem(textStyleCombo, Utf8(working.fontFamily));
  SetComboByTextInsensitive(textStyleCombo, working.fontFamily.empty() ? "Standard" : working.fontFamily);
  AddPropRow(generalCatLabel, QStringLiteral("Text Style"), textStyleCombo);

  auto* labelVisCombo = new QComboBox(generalTree);
  labelVisCombo->setObjectName(QStringLiteral("lscLabelVisibilityCombo"));
  labelVisCombo->addItems({QStringLiteral("True"), QStringLiteral("False")});
  labelVisCombo->setCurrentIndex(working.visible ? 0 : 1);
  labelVisCombo->setEnabled(!readOnly);
  AddPropRow(generalCatLabel, QStringLiteral("Label Visibility"), labelVisCombo);

  auto* layerCombo = new QComboBox(generalTree);
  layerCombo->setObjectName(QStringLiteral("lscLayerCombo"));
  layerCombo->setEditable(true);
  layerCombo->setEnabled(!readOnly);
  addUniqueItem(layerCombo, QStringLiteral("0"));
  for (const auto& layer : state.drawing.drawingLayerTable) addUniqueItem(layerCombo, Utf8(layer.name));
  addUniqueItem(layerCombo, Utf8(working.layer));
  SetComboByTextInsensitive(layerCombo, working.layer);
  AddPropRow(generalCatLabel, QStringLiteral("Layer"), layerCombo);

  auto* generalCatBehavior = AddCategoryRow(generalTree, QStringLiteral("Behavior"), dark);
  auto* orientCombo = new QComboBox(generalTree);
  orientCombo->addItems({QStringLiteral("Object"), QStringLiteral("View"), QStringLiteral("World Coordinate System")});
  SetComboByTextInsensitive(orientCombo, working.orientationReference);
  orientCombo->setEnabled(!readOnly);
  AddPropRow(generalCatBehavior, QStringLiteral("Orientation Reference"), orientCombo);

  auto* generalCatPlan = AddCategoryRow(generalTree, QStringLiteral("Plan Readability"), dark);
  auto* planReadableCombo = new QComboBox(generalTree);
  planReadableCombo->addItems({QStringLiteral("True"), QStringLiteral("False")});
  planReadableCombo->setCurrentIndex(working.planReadable ? 0 : 1);
  planReadableCombo->setEnabled(!readOnly);
  AddPropRow(generalCatPlan, QStringLiteral("Plan Readable"), planReadableCombo);

  PreviewCardHandles generalPreview{};
  generalSplit->addWidget(generalTree);
  generalSplit->addWidget(BuildPreviewCard(generalSplit, QStringLiteral("Point Label Style"), sharedCamera, generalPreview));
  generalSplit->setSizes({480, 420});
  auto* generalLayout = new QVBoxLayout(generalPage);
  generalLayout->setContentsMargins(12, 12, 12, 12);
  generalLayout->addWidget(generalSplit, 1);
  tabs->addTab(generalPage, QStringLiteral("General"));

  // --- Tab 3: Layout ---
  auto* layoutPage = new QWidget(&dialog);
  auto* layoutSplit = new QSplitter(Qt::Horizontal, layoutPage);
  layoutSplit->setChildrenCollapsible(false);

  auto* layoutLeft = new QWidget(layoutSplit);
  auto* layoutLeftBox = new QVBoxLayout(layoutLeft);
  layoutLeftBox->setContentsMargins(0, 0, 0, 0);
  layoutLeftBox->setSpacing(8);

  // Single aligned component toolbar matching the Preview header bar height.
  auto* compBarFrame = new QFrame(layoutLeft);
  compBarFrame->setObjectName(QStringLiteral("lscCard"));
  compBarFrame->setFixedHeight(36);
  auto* compBar = new QHBoxLayout(compBarFrame);
  compBar->setContentsMargins(8, 4, 6, 4);
  compBar->setSpacing(5);

  auto* compLabel = new QLabel(QStringLiteral("Component"), compBarFrame);
  compLabel->setObjectName(QStringLiteral("lscToolbarLabel"));
  compBar->addWidget(compLabel);

  auto* compCombo = new QComboBox(compBarFrame);
  compCombo->setObjectName(QStringLiteral("lscComponentCombo"));
  compCombo->setFixedHeight(26);
  compBar->addWidget(compCombo, 1);

  auto makeTool = [&](const char* objName, ToolGlyph glyph, const QString& tip) {
    auto* btn = new QToolButton(compBarFrame);
    btn->setObjectName(QStringLiteral("lscToolBtn"));
    btn->setProperty("toolRole", QString::fromLatin1(objName));
    btn->setIcon(MakeToolIcon(glyph, dark));
    btn->setIconSize(QSize(14, 14));
    btn->setToolTip(tip);
    btn->setEnabled(!readOnly);
    btn->setFixedSize(26, 26);
    compBar->addWidget(btn);
    return btn;
  };
  auto* addCompBtn = makeTool("lscAddComponent", ToolGlyph::Add, QStringLiteral("Add text component"));
  auto* copyCompBtn = makeTool("lscCopyComponent", ToolGlyph::Copy, QStringLiteral("Copy component"));
  auto* delCompBtn = makeTool("lscDeleteComponent", ToolGlyph::Delete, QStringLiteral("Delete component"));
  auto* sep = new QFrame(compBarFrame);
  sep->setFrameShape(QFrame::VLine);
  sep->setFixedHeight(16);
  sep->setStyleSheet(dark ? QStringLiteral("color:#465362;") : QStringLiteral("color:#ccd4de;"));
  compBar->addWidget(sep);
  auto* upCompBtn = makeTool("lscMoveComponentUp", ToolGlyph::MoveUp, QStringLiteral("Move component up"));
  auto* downCompBtn = makeTool("lscMoveComponentDown", ToolGlyph::MoveDown, QStringLiteral("Move component down"));
  layoutLeftBox->addWidget(compBarFrame);

  auto* layoutTree = MakePropertyTree(layoutLeft, "lscLayoutTree");
  auto* compCatGeneral = AddCategoryRow(layoutTree, QStringLiteral("General"), dark);
  auto* compNameEdit = new QLineEdit(layoutTree);
  compNameEdit->setObjectName(QStringLiteral("lscCompNameEdit"));
  compNameEdit->setReadOnly(readOnly);
  AddPropRow(compCatGeneral, QStringLiteral("Name"), compNameEdit);

  auto* compVisCombo = new QComboBox(layoutTree);
  compVisCombo->setObjectName(QStringLiteral("lscCompVisibilityCombo"));
  compVisCombo->addItems({QStringLiteral("True"), QStringLiteral("False")});
  compVisCombo->setEnabled(!readOnly);
  AddPropRow(compCatGeneral, QStringLiteral("Visibility"), compVisCombo);

  auto* compAnchorCompCombo = new QComboBox(layoutTree);
  compAnchorCompCombo->setEnabled(!readOnly);
  AddPropRow(compCatGeneral, QStringLiteral("Anchor Component"), compAnchorCompCombo);

  auto* compAnchorPtCombo = new QComboBox(layoutTree);
  PopulateAnchorCombo(compAnchorPtCombo);
  compAnchorPtCombo->setEnabled(!readOnly);
  AddPropRow(compCatGeneral, QStringLiteral("Anchor Point"), compAnchorPtCombo);

  auto* compCatText = AddCategoryRow(layoutTree, QStringLiteral("Text"), dark);
  auto* contentsHolder = new QWidget(layoutTree);
  auto* contentsRow = new QHBoxLayout(contentsHolder);
  contentsRow->setContentsMargins(0, 0, 0, 0);
  contentsRow->setSpacing(4);
  auto* compContentsEdit = new QLineEdit(contentsHolder);
  compContentsEdit->setObjectName(QStringLiteral("lscCompContentsEdit"));
  compContentsEdit->setFixedHeight(25);
  compContentsEdit->setReadOnly(readOnly);
  auto* compContentsBtn = new QToolButton(contentsHolder);
  compContentsBtn->setObjectName(QStringLiteral("lscCompContentsPicker"));
  compContentsBtn->setText(QStringLiteral("..."));
  compContentsBtn->setToolTip(QStringLiteral("Open Text Component Editor"));
  compContentsBtn->setFixedSize(26, 25);
  compContentsBtn->setEnabled(!readOnly);
  contentsRow->addWidget(compContentsEdit, 1);
  contentsRow->addWidget(compContentsBtn);
  AddPropRow(compCatText, QStringLiteral("Contents"), contentsHolder);

  auto* compHeightSpin = new SelectAllDoubleSpinBox(layoutTree);
  compHeightSpin->setObjectName(QStringLiteral("lscCompHeightSpin"));
  compHeightSpin->setRange(0.01, 5.0);
  compHeightSpin->setDecimals(4);
  compHeightSpin->setSingleStep(0.01);
  compHeightSpin->setSuffix(QStringLiteral("\""));
  compHeightSpin->setEnabled(!readOnly);
  AddPropRow(compCatText, QStringLiteral("Text Height"), compHeightSpin);

  auto* compRotSpin = new SelectAllDoubleSpinBox(layoutTree);
  compRotSpin->setObjectName(QStringLiteral("lscCompRotationSpin"));
  compRotSpin->setRange(-360.0, 360.0);
  compRotSpin->setDecimals(4);
  compRotSpin->setSingleStep(15.0);
  compRotSpin->setSuffix(QStringLiteral(" (d)"));
  compRotSpin->setEnabled(!readOnly);
  AddPropRow(compCatText, QStringLiteral("Rotation Angle"), compRotSpin);

  auto* compAttachCombo = new QComboBox(layoutTree);
  PopulateAnchorCombo(compAttachCombo);
  compAttachCombo->setEnabled(!readOnly);
  AddPropRow(compCatText, QStringLiteral("Attachment"), compAttachCombo);

  auto* compXOffSpin = new SelectAllDoubleSpinBox(layoutTree);
  compXOffSpin->setRange(-10.0, 10.0);
  compXOffSpin->setDecimals(4);
  compXOffSpin->setSingleStep(0.02);
  compXOffSpin->setSuffix(QStringLiteral("\""));
  compXOffSpin->setEnabled(!readOnly);
  AddPropRow(compCatText, QStringLiteral("X Offset"), compXOffSpin);

  auto* compYOffSpin = new SelectAllDoubleSpinBox(layoutTree);
  compYOffSpin->setRange(-10.0, 10.0);
  compYOffSpin->setDecimals(4);
  compYOffSpin->setSingleStep(0.02);
  compYOffSpin->setSuffix(QStringLiteral("\""));
  compYOffSpin->setEnabled(!readOnly);
  AddPropRow(compCatText, QStringLiteral("Y Offset"), compYOffSpin);

  auto* compColorBtn = new QPushButton(layoutTree);
  compColorBtn->setObjectName(QStringLiteral("lscColorBtn"));
  compColorBtn->setEnabled(!readOnly);
  AddPropRow(compCatText, QStringLiteral("Color"), compColorBtn);

  auto* compCatBorder = AddCategoryRow(layoutTree, QStringLiteral("Border"), dark);
  auto* compBorderVisCombo = new QComboBox(layoutTree);
  compBorderVisCombo->addItems({QStringLiteral("True"), QStringLiteral("False")});
  compBorderVisCombo->setEnabled(!readOnly);
  AddPropRow(compCatBorder, QStringLiteral("Visibility"), compBorderVisCombo);

  auto* compMaskCombo = new QComboBox(layoutTree);
  compMaskCombo->addItems({QStringLiteral("True"), QStringLiteral("False")});
  compMaskCombo->setEnabled(!readOnly);
  AddPropRow(compCatBorder, QStringLiteral("Background Mask"), compMaskCombo);

  auto* compGapSpin = new SelectAllDoubleSpinBox(layoutTree);
  compGapSpin->setRange(0.0, 2.0);
  compGapSpin->setDecimals(4);
  compGapSpin->setSingleStep(0.01);
  compGapSpin->setSuffix(QStringLiteral("\""));
  compGapSpin->setEnabled(!readOnly);
  AddPropRow(compCatBorder, QStringLiteral("Gap"), compGapSpin);

  layoutLeftBox->addWidget(layoutTree, 1);

  PreviewCardHandles layoutPreview{};
  layoutSplit->addWidget(layoutLeft);
  layoutSplit->addWidget(BuildPreviewCard(layoutSplit, QStringLiteral("Point Label Style"), sharedCamera, layoutPreview));
  layoutSplit->setSizes({480, 420});
  auto* layoutTabBox = new QVBoxLayout(layoutPage);
  layoutTabBox->setContentsMargins(12, 12, 12, 12);
  layoutTabBox->addWidget(layoutSplit, 1);
  tabs->addTab(layoutPage, QStringLiteral("Layout"));

  // --- Tab 4: Dragged State ---
  auto* draggedPage = new QWidget(&dialog);
  auto* draggedSplit = new QSplitter(Qt::Horizontal, draggedPage);
  draggedSplit->setChildrenCollapsible(false);

  auto* draggedTree = MakePropertyTree(draggedSplit, "lscDraggedTree");
  auto* leaderCat = AddCategoryRow(draggedTree, QStringLiteral("Leader"), dark);

  auto* arrowSizeSpin = new SelectAllDoubleSpinBox(draggedTree);
  arrowSizeSpin->setRange(0.01, 2.0);
  arrowSizeSpin->setDecimals(4);
  arrowSizeSpin->setSingleStep(0.01);
  arrowSizeSpin->setSuffix(QStringLiteral("\""));
  arrowSizeSpin->setValue(static_cast<double>(working.leaderArrowSizeInches));
  arrowSizeSpin->setEnabled(!readOnly);
  AddPropRow(leaderCat, QStringLiteral("Arrow Head Size"), arrowSizeSpin);

  auto* leaderVisCombo = new QComboBox(draggedTree);
  leaderVisCombo->addItems({QStringLiteral("True"), QStringLiteral("False")});
  leaderVisCombo->setCurrentIndex(working.leaderVisible ? 0 : 1);
  leaderVisCombo->setEnabled(!readOnly);
  AddPropRow(leaderCat, QStringLiteral("Visibility"), leaderVisCombo);

  auto* leaderColorBtn = new QPushButton(draggedTree);
  leaderColorBtn->setObjectName(QStringLiteral("lscColorBtn"));
  leaderColorBtn->setEnabled(!readOnly);
  UpdateColorButton(leaderColorBtn, working.leaderColor);
  AddPropRow(leaderCat, QStringLiteral("Color"), leaderColorBtn);

  auto* draggedCompCat = AddCategoryRow(draggedTree, QStringLiteral("Dragged State Components"), dark);
  auto* draggedBorderCombo = new QComboBox(draggedTree);
  draggedBorderCombo->addItems({QStringLiteral("True"), QStringLiteral("False")});
  draggedBorderCombo->setCurrentIndex(working.draggedBorderVisible ? 0 : 1);
  draggedBorderCombo->setEnabled(!readOnly);
  AddPropRow(draggedCompCat, QStringLiteral("Border Visibility"), draggedBorderCombo);

  auto* draggedHeightSpin = new SelectAllDoubleSpinBox(draggedTree);
  draggedHeightSpin->setRange(0.01, 5.0);
  draggedHeightSpin->setDecimals(4);
  draggedHeightSpin->setSingleStep(0.01);
  draggedHeightSpin->setSuffix(QStringLiteral("\""));
  draggedHeightSpin->setValue(static_cast<double>(working.draggedTextHeightInches));
  draggedHeightSpin->setEnabled(!readOnly);
  AddPropRow(draggedCompCat, QStringLiteral("Text Height"), draggedHeightSpin);

  PreviewCardHandles draggedPreview{};
  draggedSplit->addWidget(draggedTree);
  draggedSplit->addWidget(BuildPreviewCard(draggedSplit, QStringLiteral("Dragged State"), sharedCamera, draggedPreview));
  draggedSplit->setSizes({480, 420});
  auto* draggedBox = new QVBoxLayout(draggedPage);
  draggedBox->setContentsMargins(12, 12, 12, 12);
  draggedBox->addWidget(draggedSplit, 1);
  tabs->addTab(draggedPage, QStringLiteral("Dragged State"));

  // --- Tab 5: Summary ---
  auto* summaryPage = new QWidget(&dialog);
  auto* summaryLayout = new QVBoxLayout(summaryPage);
  summaryLayout->setContentsMargins(12, 12, 12, 12);
  auto* summaryTree = MakePropertyTree(summaryPage, "lscSummaryTree");
  summaryTree->setColumnWidth(0, 240);
  summaryLayout->addWidget(summaryTree, 1);
  tabs->addTab(summaryPage, QStringLiteral("Summary"));

  // --- Footer divider + buttons: OK | Cancel | Apply ---
  auto* footerDivider = new QFrame(&dialog);
  footerDivider->setObjectName(QStringLiteral("lscDivider"));
  root->addWidget(footerDivider);

  auto* buttons = new QHBoxLayout;
  buttons->setContentsMargins(2, 2, 2, 0);
  buttons->setSpacing(8);
  auto* footerHint = new QLabel(
      readOnly ? QStringLiteral("Drawing is read-only — style changes cannot be saved.")
               : QStringLiteral("Applies live to all survey points using this label style."),
      &dialog);
  footerHint->setObjectName(QStringLiteral("lscFooterHint"));
  buttons->addWidget(footerHint);
  buttons->addStretch(1);

  auto* okBtn = new QPushButton(QStringLiteral("OK"), &dialog);
  okBtn->setObjectName(QStringLiteral("lscOkButton"));
  okBtn->setDefault(true);
  auto* cancelBtn = new QPushButton(QStringLiteral("Cancel"), &dialog);
  cancelBtn->setObjectName(QStringLiteral("lscCancelButton"));
  auto* applyBtn = new QPushButton(QStringLiteral("Apply"), &dialog);
  applyBtn->setObjectName(QStringLiteral("lscApplyButton"));
  if (readOnly) {
    okBtn->setEnabled(false);
    applyBtn->setEnabled(false);
  }
  buttons->addWidget(okBtn);
  buttons->addWidget(cancelBtn);
  buttons->addWidget(applyBtn);
  root->addLayout(buttons);

  auto refreshPreviews = [&]() {
    generalPreview.canvas->SetStyle(working, state.surveyPointDisplayPrecision, false, -1, state);
    UpdatePreviewMeta(generalPreview.meta, working);
    layoutPreview.canvas->SetStyle(working, state.surveyPointDisplayPrecision, false, activeComponent, state);
    UpdatePreviewMeta(layoutPreview.meta, working);
    draggedPreview.canvas->SetStyle(working, state.surveyPointDisplayPrecision, true, -1, state);
    UpdatePreviewMeta(draggedPreview.meta, working);
  };

  auto refreshSummary = [&]() {
    summaryTree->clear();
    auto addSummaryRow = [&](QTreeWidgetItem* parentItem, const QString& prop, const QString& val) {
      auto* row = new QTreeWidgetItem(parentItem, {prop, val});
      row->setFlags(Qt::ItemIsEnabled);
      row->setSizeHint(0, QSize(0, 27));
      row->setSizeHint(1, QSize(0, 27));
      row->setForeground(1, dark ? QColor(200, 212, 224) : QColor(42, 52, 64));
    };
    auto* infoCat = AddCategoryRow(summaryTree, QStringLiteral("Information"), dark);
    addSummaryRow(infoCat, QStringLiteral("Name"), Utf8(working.name));
    addSummaryRow(infoCat, QStringLiteral("Description"),
                  working.description.empty() ? QStringLiteral("—") : Utf8(working.description));
    addSummaryRow(infoCat, QStringLiteral("Created by"), Utf8(working.createdBy));
    addSummaryRow(infoCat, QStringLiteral("Last modified by"),
                  working.lastModifiedBy.empty() ? QStringLiteral("—") : Utf8(working.lastModifiedBy));

    auto* genCat = AddCategoryRow(summaryTree, QStringLiteral("General"), dark);
    addSummaryRow(genCat, QStringLiteral("Text Style"), Utf8(working.fontFamily.empty() ? "Standard" : working.fontFamily));
    addSummaryRow(genCat, QStringLiteral("Label Visibility"), BoolLabel(working.visible));
    addSummaryRow(genCat, QStringLiteral("Layer"), Utf8(working.layer));
    addSummaryRow(genCat, QStringLiteral("Orientation Reference"), Utf8(working.orientationReference));
    addSummaryRow(genCat, QStringLiteral("Plan Readable"), BoolLabel(working.planReadable));

    for (const auto& comp : working.components) {
      auto* cCat = AddCategoryRow(summaryTree, QStringLiteral("Component  •  ") + Utf8(comp.name), dark);
      addSummaryRow(cCat, QStringLiteral("Visibility"), BoolLabel(comp.visible));
      addSummaryRow(cCat, QStringLiteral("Contents"), Utf8(comp.contents));
      addSummaryRow(cCat, QStringLiteral("Text Height"), QString::number(comp.textHeightPlottedInches, 'f', 4) + QStringLiteral("\""));
      addSummaryRow(cCat, QStringLiteral("Rotation Angle"), QString::number(comp.rotationDeg, 'f', 4) + QStringLiteral(" (d)"));
      addSummaryRow(cCat, QStringLiteral("Color"), QString::fromUtf8(NormalizeColorDisplay(comp.color).c_str()));
      addSummaryRow(cCat, QStringLiteral("Border Visibility"), BoolLabel(comp.borderVisible));
    }

    auto* dragCat = AddCategoryRow(summaryTree, QStringLiteral("Dragged State"), dark);
    addSummaryRow(dragCat, QStringLiteral("Leader Visibility"), BoolLabel(working.leaderVisible));
    addSummaryRow(dragCat, QStringLiteral("Leader Arrow Size"), QString::number(working.leaderArrowSizeInches, 'f', 4) + QStringLiteral("\""));
    addSummaryRow(dragCat, QStringLiteral("Dragged Text Height"), QString::number(working.draggedTextHeightInches, 'f', 4) + QStringLiteral("\""));
    addSummaryRow(dragCat, QStringLiteral("Dragged Border Visibility"), BoolLabel(working.draggedBorderVisible));
  };

  auto validateName = [&]() -> bool {
    const QString trimmed = nameEdit->text().trimmed();
    QString err;
    if (trimmed.isEmpty()) {
      err = QStringLiteral("Enter a name for the label style.");
    } else if (trimmed.compare(QStringLiteral("<none>"), Qt::CaseInsensitive) == 0) {
      err = QStringLiteral("\"<none>\" is reserved.");
    } else {
      const std::string candidate = StdUtf8(trimmed);
      for (const auto& existing : state.drawing.surveyPointLabelStyles) {
        if (committedAsNew && existing.name == committedName) continue;
        if (existing.name == candidate) {
          err = QStringLiteral("A point label style named \"") + trimmed + QStringLiteral("\" already exists.");
          break;
        }
      }
    }
    validationLabel->setText(err);
    validationLabel->setVisible(!err.isEmpty());
    okBtn->setEnabled(!readOnly && err.isEmpty());
    applyBtn->setEnabled(!readOnly && err.isEmpty());
    return err.isEmpty();
  };

  auto refreshComponentControls = [&]() {
    const QSignalBlocker blockCombo(compCombo);
    compCombo->clear();
    for (const auto& c : working.components) compCombo->addItem(Utf8(c.name));
    if (working.components.empty()) {
      activeComponent = -1;
    } else {
      activeComponent = std::clamp(activeComponent, 0, static_cast<int>(working.components.size()) - 1);
      compCombo->setCurrentIndex(activeComponent);
    }

    const bool hasComp = activeComponent >= 0 && activeComponent < static_cast<int>(working.components.size());
    copyCompBtn->setEnabled(!readOnly && hasComp);
    delCompBtn->setEnabled(working.components.size() > 1 && !readOnly && hasComp);
    upCompBtn->setEnabled(!readOnly && hasComp && activeComponent > 0);
    downCompBtn->setEnabled(!readOnly && hasComp && activeComponent + 1 < static_cast<int>(working.components.size()));
    layoutTree->setEnabled(hasComp);

    if (!hasComp) {
      refreshPreviews();
      return;
    }

    const SurveyPointLabelComponent& comp = working.components[static_cast<std::size_t>(activeComponent)];
    const QSignalBlocker b1(compNameEdit), b2(compVisCombo), b3(compAnchorCompCombo), b4(compAnchorPtCombo),
        b5(compContentsEdit), b6(compHeightSpin), b7(compRotSpin), b8(compAttachCombo),
        b9(compXOffSpin), b10(compYOffSpin), b11(compBorderVisCombo), b12(compMaskCombo), b13(compGapSpin);

    compNameEdit->setText(Utf8(comp.name));
    compNameEdit->setCursorPosition(0);
    compVisCombo->setCurrentIndex(comp.visible ? 0 : 1);
    compAnchorCompCombo->clear();
    compAnchorCompCombo->addItem(QStringLiteral("<Feature>"));
    for (int i = 0; i < static_cast<int>(working.components.size()); ++i) {
      if (i == activeComponent) continue;
      compAnchorCompCombo->addItem(Utf8(working.components[static_cast<std::size_t>(i)].name));
    }
    SetComboByTextInsensitive(compAnchorCompCombo, comp.anchorComponent.empty() ? "<Feature>" : comp.anchorComponent);
    SetComboByTextInsensitive(compAnchorPtCombo, comp.anchorPoint);
    compContentsEdit->setText(Utf8(comp.contents));
    compContentsEdit->setCursorPosition(0);
    compContentsEdit->setToolTip(Utf8(comp.contents));
    compHeightSpin->setValue(static_cast<double>(comp.textHeightPlottedInches > 0.f ? comp.textHeightPlottedInches : 0.10f));
    compRotSpin->setValue(static_cast<double>(comp.rotationDeg));
    SetComboByTextInsensitive(compAttachCombo, comp.attachment);
    compXOffSpin->setValue(static_cast<double>(comp.xOffsetInches));
    compYOffSpin->setValue(static_cast<double>(comp.yOffsetInches));
    UpdateColorButton(compColorBtn, comp.color);
    compBorderVisCombo->setCurrentIndex(comp.borderVisible ? 0 : 1);
    compMaskCombo->setCurrentIndex(comp.backgroundMask ? 0 : 1);
    compGapSpin->setValue(static_cast<double>(comp.borderGapInches));
    refreshPreviews();
  };

  auto currentComp = [&]() -> SurveyPointLabelComponent* {
    if (activeComponent < 0 || activeComponent >= static_cast<int>(working.components.size())) return nullptr;
    return &working.components[static_cast<std::size_t>(activeComponent)];
  };

  // --- Wire Information signals ---
  QObject::connect(nameEdit, &QLineEdit::textChanged, &dialog, [&](const QString& text) {
    working.name = StdUtf8(text.trimmed());
    dialog.setWindowTitle(QStringLiteral("Label Style Composer - ") + text.trimmed());
    validateName();
  });
  QObject::connect(descEdit, &QPlainTextEdit::textChanged, &dialog, [&]() {
    working.description = StdUtf8(descEdit->toPlainText());
  });
  QObject::connect(createdByEdit, &QLineEdit::textChanged, &dialog, [&](const QString& text) {
    working.createdBy = StdUtf8(text);
  });
  QObject::connect(modifiedByEdit, &QLineEdit::textChanged, &dialog, [&](const QString& text) {
    working.lastModifiedBy = StdUtf8(text);
  });

  // --- Wire General signals ---
  QObject::connect(textStyleCombo, &QComboBox::currentTextChanged, &dialog, [&](const QString& text) {
    working.fontFamily = StdUtf8(text.trimmed());
    refreshPreviews();
  });
  QObject::connect(labelVisCombo, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, [&](int idx) {
    working.visible = (idx == 0);
    refreshPreviews();
  });
  QObject::connect(layerCombo, &QComboBox::currentTextChanged, &dialog, [&](const QString& text) {
    working.layer = StdUtf8(text.trimmed());
    refreshPreviews();
  });
  QObject::connect(orientCombo, &QComboBox::currentTextChanged, &dialog, [&](const QString& text) {
    working.orientationReference = StdUtf8(text);
    refreshPreviews();
  });
  QObject::connect(planReadableCombo, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, [&](int idx) {
    working.planReadable = (idx == 0);
    refreshPreviews();
  });

  // --- Wire Layout signals ---
  QObject::connect(compCombo, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, [&](int idx) {
    activeComponent = idx;
    refreshComponentControls();
  });
  QObject::connect(addCompBtn, &QToolButton::clicked, &dialog, [&]() {
    SurveyPointLabelComponent comp;
    comp.name = UniqueComponentName(working.components, "Text");
    comp.contents = "<[Full Description(CP)]>";
    comp.textHeightPlottedInches = working.textHeightPlottedInches > 0.f ? working.textHeightPlottedInches : 0.10f;
    comp.color = "ByBlock";
    if (!working.components.empty()) {
      comp.anchorComponent = working.components.back().name;
      comp.anchorPoint = "Bottom Left";
      comp.attachment = "Top Left";
      comp.xOffsetInches = 0.0f;
      comp.yOffsetInches = -0.02f;
    } else {
      comp.anchorComponent = "<Feature>";
      comp.anchorPoint = "Middle Right";
      comp.attachment = "Middle Left";
      comp.xOffsetInches = 0.05f;
      comp.yOffsetInches = 0.0f;
    }
    working.components.push_back(std::move(comp));
    activeComponent = static_cast<int>(working.components.size()) - 1;
    refreshComponentControls();
  });
  QObject::connect(copyCompBtn, &QToolButton::clicked, &dialog, [&]() {
    if (auto* cur = currentComp()) {
      SurveyPointLabelComponent copy = *cur;
      copy.name = UniqueComponentName(working.components, cur->name);
      working.components.push_back(std::move(copy));
      activeComponent = static_cast<int>(working.components.size()) - 1;
      refreshComponentControls();
    }
  });
  QObject::connect(delCompBtn, &QToolButton::clicked, &dialog, [&]() {
    if (activeComponent < 0 || activeComponent >= static_cast<int>(working.components.size())) return;
    if (working.components.size() <= 1) return;
    working.components.erase(working.components.begin() + activeComponent);
    if (activeComponent >= static_cast<int>(working.components.size()))
      activeComponent = static_cast<int>(working.components.size()) - 1;
    refreshComponentControls();
  });
  QObject::connect(upCompBtn, &QToolButton::clicked, &dialog, [&]() {
    if (activeComponent <= 0 || activeComponent >= static_cast<int>(working.components.size())) return;
    std::swap(working.components[static_cast<std::size_t>(activeComponent)],
              working.components[static_cast<std::size_t>(activeComponent - 1)]);
    --activeComponent;
    refreshComponentControls();
  });
  QObject::connect(downCompBtn, &QToolButton::clicked, &dialog, [&]() {
    if (activeComponent < 0 || activeComponent + 1 >= static_cast<int>(working.components.size())) return;
    std::swap(working.components[static_cast<std::size_t>(activeComponent)],
              working.components[static_cast<std::size_t>(activeComponent + 1)]);
    ++activeComponent;
    refreshComponentControls();
  });
  QObject::connect(compNameEdit, &QLineEdit::textChanged, &dialog, [&](const QString& text) {
    if (auto* cur = currentComp()) {
      const std::string oldName = cur->name;
      const std::string newName = StdUtf8(text);
      cur->name = newName;
      if (!oldName.empty() && oldName != newName) {
        for (auto& other : working.components)
          if (other.anchorComponent == oldName) other.anchorComponent = newName;
      }
      const QSignalBlocker block(compCombo);
      compCombo->setItemText(activeComponent, text);
    }
  });
  QObject::connect(compVisCombo, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, [&](int idx) {
    if (auto* cur = currentComp()) {
      cur->visible = (idx == 0);
      refreshPreviews();
    }
  });
  QObject::connect(compAnchorCompCombo, &QComboBox::currentTextChanged, &dialog, [&](const QString& text) {
    if (auto* cur = currentComp()) {
      cur->anchorComponent = StdUtf8(text);
      refreshPreviews();
    }
  });
  QObject::connect(compAnchorPtCombo, &QComboBox::currentTextChanged, &dialog, [&](const QString& text) {
    if (auto* cur = currentComp()) {
      cur->anchorPoint = StdUtf8(text);
      refreshPreviews();
    }
  });
  QObject::connect(compContentsEdit, &QLineEdit::textChanged, &dialog, [&](const QString& text) {
    if (auto* cur = currentComp()) {
      cur->contents = StdUtf8(text);
      compContentsEdit->setToolTip(text);
      refreshPreviews();
    }
  });
  QObject::connect(compContentsBtn, &QToolButton::clicked, &dialog, [&]() {
    if (auto* cur = currentComp()) {
      QString text = Utf8(cur->contents);
      if (RunTextComponentEditor(&dialog, &text, state.surveyPointDisplayPrecision)) {
        cur->contents = StdUtf8(text);
        const QSignalBlocker block(compContentsEdit);
        compContentsEdit->setText(text);
        compContentsEdit->setCursorPosition(0);
        compContentsEdit->setToolTip(text);
        refreshPreviews();
      }
    }
  });
  QObject::connect(compHeightSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), &dialog, [&](double val) {
    if (auto* cur = currentComp()) {
      cur->textHeightPlottedInches = static_cast<float>(val);
      refreshPreviews();
    }
  });
  QObject::connect(compRotSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), &dialog, [&](double val) {
    if (auto* cur = currentComp()) {
      cur->rotationDeg = static_cast<float>(val);
      refreshPreviews();
    }
  });
  QObject::connect(compAttachCombo, &QComboBox::currentTextChanged, &dialog, [&](const QString& text) {
    if (auto* cur = currentComp()) {
      cur->attachment = StdUtf8(text);
      refreshPreviews();
    }
  });
  QObject::connect(compXOffSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), &dialog, [&](double val) {
    if (auto* cur = currentComp()) {
      cur->xOffsetInches = static_cast<float>(val);
      refreshPreviews();
    }
  });
  QObject::connect(compYOffSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), &dialog, [&](double val) {
    if (auto* cur = currentComp()) {
      cur->yOffsetInches = static_cast<float>(val);
      refreshPreviews();
    }
  });
  QObject::connect(compColorBtn, &QPushButton::clicked, &dialog, [&]() {
    if (auto* cur = currentComp()) {
      std::string storage = cur->color.empty() ? "ByBlock" : cur->color;
      if (EditorWindow::PickCadColor(&dialog, QStringLiteral("Select Component Color"), &storage, true)) {
        cur->color = storage;
        UpdateColorButton(compColorBtn, cur->color);
        refreshPreviews();
      }
    }
  });
  QObject::connect(compBorderVisCombo, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, [&](int idx) {
    if (auto* cur = currentComp()) {
      cur->borderVisible = (idx == 0);
      refreshPreviews();
    }
  });
  QObject::connect(compMaskCombo, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, [&](int idx) {
    if (auto* cur = currentComp()) {
      cur->backgroundMask = (idx == 0);
      refreshPreviews();
    }
  });
  QObject::connect(compGapSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), &dialog, [&](double val) {
    if (auto* cur = currentComp()) {
      cur->borderGapInches = static_cast<float>(val);
      refreshPreviews();
    }
  });

  // --- Wire Dragged State signals ---
  QObject::connect(arrowSizeSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), &dialog, [&](double val) {
    working.leaderArrowSizeInches = static_cast<float>(val);
    refreshPreviews();
  });
  QObject::connect(leaderVisCombo, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, [&](int idx) {
    working.leaderVisible = (idx == 0);
    refreshPreviews();
  });
  QObject::connect(leaderColorBtn, &QPushButton::clicked, &dialog, [&]() {
    std::string storage = working.leaderColor.empty() ? "ByBlock" : working.leaderColor;
    if (EditorWindow::PickCadColor(&dialog, QStringLiteral("Select Leader Color"), &storage, true)) {
      working.leaderColor = storage;
      UpdateColorButton(leaderColorBtn, working.leaderColor);
      refreshPreviews();
    }
  });
  QObject::connect(draggedBorderCombo, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, [&](int idx) {
    working.draggedBorderVisible = (idx == 0);
    refreshPreviews();
  });
  QObject::connect(draggedHeightSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), &dialog, [&](double val) {
    working.draggedTextHeightInches = static_cast<float>(val);
    refreshPreviews();
  });

  QObject::connect(tabs, &QTabWidget::currentChanged, &dialog, [&](int index) {
    if (index == 4) refreshSummary();
    refreshPreviews();
  });

  // --- Apply / Commit ---
  auto applyToDrawing = [&]() -> bool {
    if (readOnly || !validateName()) return false;
    working.name = StdUtf8(nameEdit->text().trimmed());
    working.civilTextContents.clear();
    float firstHeight = working.textHeightPlottedInches > 0.f ? working.textHeightPlottedInches : 0.10f;
    bool gotHeight = false;
    for (const auto& comp : working.components) {
      if (comp.visible && !comp.contents.empty()) {
        working.civilTextContents.push_back(comp.contents);
        if (!gotHeight && comp.textHeightPlottedInches > 0.f) {
          firstHeight = comp.textHeightPlottedInches;
          gotHeight = true;
        }
      }
    }
    working.textHeightPlottedInches = firstHeight;

    PushUndoSnapshot(state, committedAsNew ? "Edit point label style" : "Create point label style");
    if (committedAsNew) {
      auto it = std::find_if(state.drawing.surveyPointLabelStyles.begin(),
                             state.drawing.surveyPointLabelStyles.end(),
                             [&](const SurveyPointLabelStyleDefinition& s) { return s.name == committedName; });
      if (it != state.drawing.surveyPointLabelStyles.end())
        *it = working;
      else
        state.drawing.surveyPointLabelStyles.push_back(working);
    } else {
      state.drawing.surveyPointLabelStyles.push_back(working);
      committedAsNew = true;
    }

    const std::string oldName = committedName;
    const std::string newName = working.name;
    committedName = newName;

    if (!oldName.empty() && oldName != newName) {
      for (auto& pt : state.drawing.surveyPoints)
        if (pt.labelStyleName == oldName) pt.labelStyleName = newName;
      for (auto& group : state.drawing.pointGroups)
        if (group.labelStyleName == oldName) group.labelStyleName = newName;
    }

    for (std::size_t i = 0; i < state.drawing.surveyPoints.size(); ++i) {
      SurveyPoint& pt = state.drawing.surveyPoints[i];
      const bool usesStyle =
          pt.labelStyleName == newName || (pt.labelStyleName.empty() && newName == "Standard");
      if (!usesStyle) continue;
      pt.labelStyle = ResolveSurveyPointLabelStyle(pt, state.drawing.surveyPointStyles,
                                                   state.drawing.surveyPointLabelStyles);
      EnsureSurveyPointLabelMtext(state, i, nullptr);
      const bool isSelected =
          std::find(state.selectedSurveyPointIndices.begin(), state.selectedSurveyPointIndices.end(),
                    static_cast<int>(i)) != state.selectedSurveyPointIndices.end();
      if (isSelected && pt.labelStyle != SurveyPointLabelStyle::None)
        SyncSurveyPointLinkedMtextSelection(state, static_cast<int>(i));
    }

    BumpCadGpuCache(state);
    if (onApplied) onApplied();
    return true;
  };

  QObject::connect(applyBtn, &QPushButton::clicked, &dialog, [&]() { (void)applyToDrawing(); });
  QObject::connect(okBtn, &QPushButton::clicked, &dialog, [&]() {
    if (applyToDrawing()) dialog.accept();
  });
  QObject::connect(cancelBtn, &QPushButton::clicked, &dialog, &QDialog::reject);

  tabs->setCurrentIndex(isNewStyle ? 0 : 2);
  refreshComponentControls();
  validateName();

  return dialog.exec() == QDialog::Accepted;
}

}  // namespace

void EditorWindow::EditPointLabelStyle(const QString& styleName) {
  if (findChild<QDialog*>("pointLabelStyleComposer")) return;
  const std::string target = StdUtf8(styleName);
  const auto it = std::find_if(m_State.drawing.surveyPointLabelStyles.begin(),
                               m_State.drawing.surveyPointLabelStyles.end(),
                               [&](const SurveyPointLabelStyleDefinition& s) { return s.name == target; });
  if (it == m_State.drawing.surveyPointLabelStyles.end()) return;

  const bool outerModal = m_ModalOpen;
  m_ModalOpen = true;
  struct RestoreModal {
    bool& flag;
    bool prev;
    ~RestoreModal() { flag = prev; }
  } restore{m_ModalOpen, outerModal};

  RunPointLabelStyleComposerDialog(this, m_State, *it, it->name, /*isNewStyle=*/false,
                                   ActiveDrawingReadOnly(), [this] { Refresh(); });
}

void EditorWindow::CopyPointLabelStyle(const QString& styleName) {
  if (ActiveDrawingReadOnly() || findChild<QDialog*>("pointLabelStyleComposer")) return;
  const std::string target = StdUtf8(styleName);
  const auto it = std::find_if(m_State.drawing.surveyPointLabelStyles.begin(),
                               m_State.drawing.surveyPointLabelStyles.end(),
                               [&](const SurveyPointLabelStyleDefinition& s) { return s.name == target; });
  if (it == m_State.drawing.surveyPointLabelStyles.end()) return;

  SurveyPointLabelStyleDefinition copy = *it;
  copy.name = UniqueLabelStyleName(m_State.drawing.surveyPointLabelStyles, it->name + " (Copy)");

  const bool outerModal = m_ModalOpen;
  m_ModalOpen = true;
  struct RestoreModal {
    bool& flag;
    bool prev;
    ~RestoreModal() { flag = prev; }
  } restore{m_ModalOpen, outerModal};

  RunPointLabelStyleComposerDialog(this, m_State, std::move(copy), /*originalName=*/"",
                                   /*isNewStyle=*/true, /*readOnly=*/false, [this] { Refresh(); });
}

void EditorWindow::CreatePointLabelStyle() {
  if (ActiveDrawingReadOnly() || findChild<QDialog*>("pointLabelStyleComposer")) return;
  SurveyPointLabelStyleDefinition created;
  created.name = UniqueLabelStyleName(m_State.drawing.surveyPointLabelStyles, "New Point Label Style");
  created.visible = true;
  created.textHeightPlottedInches = 0.10f;
  created.layer = "0";
  created.components = MaterializeSurveyPointLabelComponents(created);

  const bool outerModal = m_ModalOpen;
  m_ModalOpen = true;
  struct RestoreModal {
    bool& flag;
    bool prev;
    ~RestoreModal() { flag = prev; }
  } restore{m_ModalOpen, outerModal};

  RunPointLabelStyleComposerDialog(this, m_State, std::move(created), /*originalName=*/"",
                                   /*isNewStyle=*/true, /*readOnly=*/false, [this] { Refresh(); });
}

void EditorWindow::DeletePointLabelStyle(const QString& styleName) {
  if (ActiveDrawingReadOnly()) return;
  const std::string target = StdUtf8(styleName);
  if (m_State.drawing.surveyPointLabelStyles.size() <= 1) return;
  const auto it = std::find_if(m_State.drawing.surveyPointLabelStyles.begin(),
                               m_State.drawing.surveyPointLabelStyles.end(),
                               [&](const SurveyPointLabelStyleDefinition& s) { return s.name == target; });
  if (it == m_State.drawing.surveyPointLabelStyles.end()) return;

  int referencingPoints = 0;
  for (const auto& pt : m_State.drawing.surveyPoints)
    if (pt.labelStyleName == target) ++referencingPoints;

  std::string fallback = "<none>";
  for (const auto& s : m_State.drawing.surveyPointLabelStyles) {
    if (s.name != target && s.name == "Standard") {
      fallback = s.name;
      break;
    }
  }
  if (fallback == "<none>") {
    for (const auto& s : m_State.drawing.surveyPointLabelStyles) {
      if (s.name != target) {
        fallback = s.name;
        break;
      }
    }
  }

  const QString prompt = referencingPoints > 0
      ? QStringLiteral("Delete point label style \"%1\"? %2 survey point(s) using it will switch to \"%3\".")
            .arg(styleName)
            .arg(referencingPoints)
            .arg(Utf8(fallback))
      : QStringLiteral("Delete point label style \"%1\"?").arg(styleName);
  if (QMessageBox::question(this, QStringLiteral("Delete Point Label Style"), prompt,
                            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
    return;

  PushUndoSnapshot(m_State, "Delete point label style");
  m_State.drawing.surveyPointLabelStyles.erase(it);
  for (std::size_t i = 0; i < m_State.drawing.surveyPoints.size(); ++i) {
    SurveyPoint& pt = m_State.drawing.surveyPoints[i];
    if (pt.labelStyleName != target) continue;
    pt.labelStyleName = fallback;
    pt.labelStyle = ResolveSurveyPointLabelStyle(pt, m_State.drawing.surveyPointStyles,
                                                 m_State.drawing.surveyPointLabelStyles);
    EnsureSurveyPointLabelMtext(m_State, i, nullptr);
  }
  for (auto& group : m_State.drawing.pointGroups)
    if (group.labelStyleName == target) group.labelStyleName = fallback;
  BumpCadGpuCache(m_State);
  Refresh();
}

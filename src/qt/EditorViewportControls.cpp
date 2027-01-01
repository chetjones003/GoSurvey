// The controls in the drawing's top-left corner (issue #1624): which space is shown, the view, the projection
// and the visual style. Each names what is in force and opens a menu to change it, without disturbing a
// running command.

#include "EditorViewport.hpp"
#include "EditorWindow.hpp"
#include <GoSurvey/Qt/PropertiesSection.hpp>
#include "QtTheme.hpp"
#include "StylePreview.hpp"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>

namespace {

struct NamedOrientation {
  const char* name;
  double azimuth, elevation;
};

constexpr std::array<NamedOrientation, 10> kOrientations{{{"Top", 0.0, 90.0},
                                                          {"Bottom", 0.0, -90.0},
                                                          {"Left", 270.0, 0.0},
                                                          {"Right", 90.0, 0.0},
                                                          {"Front", 0.0, 0.0},
                                                          {"Back", 180.0, 0.0},
                                                          {"SW Isometric", 45.0, 35.264},
                                                          {"SE Isometric", 315.0, 35.264},
                                                          {"NE Isometric", 135.0, 35.264},
                                                          {"NW Isometric", 225.0, 35.264}}};

int CurrentOrientation(const AppCommandState& state) {
  for (std::size_t i = 0; i < kOrientations.size(); ++i) {
    const double turn = std::fabs(std::remainder(state.viewportAzimuthDeg - kOrientations[i].azimuth, 360.f));
    if (turn < 0.05f && std::fabs(state.viewportElevationDeg - kOrientations[i].elevation) < 0.05f &&
        std::fabs(state.viewportRollDeg) < 0.05f)
      return static_cast<int>(i);
  }
  return -1;
}

}  // namespace

void EditorViewport::BuildViewControls() {
  m_ViewControls = new QWidget(this);
  m_ViewControls->setObjectName("viewportControls");
  m_ViewControls->setCursor(Qt::ArrowCursor);
  auto* row = new QHBoxLayout(m_ViewControls);
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(2);
  m_ViewControls->setStyleSheet(
      // Drawn over the model background, which is dark in both appearances.
      QtApplyTheme("QToolButton { color:@n15@; background:transparent; border:1px solid transparent; border-radius:5px; padding:1px 5px; }"
                   "QToolButton:hover, QToolButton:pressed { color:@n20@; background:@n5@; border-color:@n7@; }"
                   "QToolButton::menu-indicator { image:none; }", true));
  const auto add = [&](const char* objectName, const char* tip) {
    auto* button = new QToolButton(m_ViewControls);
    button->setObjectName(objectName);
    button->setToolTip(tip);
    button->setFocusPolicy(Qt::NoFocus);
    button->setPopupMode(QToolButton::InstantPopup);
    button->setMenu(new QMenu(button));
    row->addWidget(button);
    return button;
  };
  const auto choice = [this](QMenu* menu, const QString& text, bool current, std::function<void()> apply) {
    QAction* action = menu->addAction(text);
    action->setCheckable(true);
    action->setChecked(current);
    connect(action, &QAction::triggered, this, [this, apply = std::move(apply)] {
      apply();
      setFocus();
      if (changed) changed();
      update();
    });
  };
  auto* space = add("viewportSpace", "Model space or a layout");
  connect(space->menu(), &QMenu::aboutToShow, this, [this, space, choice] {
    space->menu()->clear();
    choice(space->menu(), "Model", m_State.activeSpaceIndex == kModelSpaceIndex, [this] { SetActiveSpace(m_State, kModelSpaceIndex); });
    for (std::size_t i = 0; i < m_State.drawing.paperLayouts.size(); ++i)
      choice(space->menu(), QString::fromStdString(m_State.drawing.paperLayouts[i].name),
             m_State.activeSpaceIndex == static_cast<int>(i), [this, i] { SetActiveSpace(m_State, static_cast<int>(i)); });
  });
  auto* view = add("viewportView", "View");
  connect(view->menu(), &QMenu::aboutToShow, this, [this, view, choice] {
    view->menu()->clear();
    const int current = CurrentOrientation(m_State);
    for (std::size_t i = 0; i < kOrientations.size(); ++i) {
      if (i == 6) view->menu()->addSeparator();
      choice(view->menu(), kOrientations[i].name, current == static_cast<int>(i),
             [this, i] { AnimateToOrientation(static_cast<float>(kOrientations[i].azimuth), static_cast<float>(kOrientations[i].elevation)); });
    }
    if (m_State.drawing.namedViews.empty()) return;
    view->menu()->addSeparator();
    for (std::size_t i = 0; i < m_State.drawing.namedViews.size(); ++i)
      choice(view->menu(), QString::fromStdString(m_State.drawing.namedViews[i].name), false, [this, i] {
        if (i < m_State.drawing.namedViews.size()) RestoreNamedView(m_State, m_State.drawing.namedViews[i], m_Log);
      });
  });
  auto* projection = add("viewportProjection", "Projection");
  connect(projection->menu(), &QMenu::aboutToShow, this, [this, projection, choice] {
    projection->menu()->clear();
    const bool perspective = CadViewCamera(m_State).projection == Camera::Projection::Perspective;
    choice(projection->menu(), "Orthographic", !perspective, [this] { ApplyProjectionValue(m_State, "OFF", m_Log); });
    choice(projection->menu(), "Perspective", perspective, [this] { ApplyProjectionValue(m_State, "ON", m_Log); });
  });
  auto* style = add("viewportStyle", "Visual style");
  connect(style->menu(), &QMenu::aboutToShow, this, [this, style, choice] {
    style->menu()->clear();
    for (const VisualStyle s : {VisualStyle::Wireframe2D, VisualStyle::Hidden, VisualStyle::Shaded})
      choice(style->menu(), VisualStyleName(s), EffectiveVisualStyle(m_State) == s,
             [this, s] { ApplyVisualStyleValue(m_State, std::to_string(static_cast<int>(s)), m_Log); });
  });
  m_ViewControls->move(10, 8);
}

void EditorViewport::SyncViewControls() {
  if (m_ViewControls == nullptr) return;
  const bool sheet = m_State.activeSpaceIndex >= 0 &&
      m_State.activeSpaceIndex < static_cast<int>(m_State.drawing.paperLayouts.size());
  const bool floating = sheet && InFloatingModelSpace(m_State);
  const int orientation = CurrentOrientation(m_State);
  const std::array<std::pair<const char*, QString>, 4> labels{{
      {"viewportSpace", !sheet ? QStringLiteral("Model")
           : QString::fromStdString(m_State.drawing.paperLayouts[static_cast<std::size_t>(m_State.activeSpaceIndex)].name) +
                 (floating ? QStringLiteral(" (viewport)") : QString())},
      {"viewportView", orientation >= 0 ? QString(kOrientations[static_cast<std::size_t>(orientation)].name) : QStringLiteral("Custom View")},
      {"viewportProjection", CadViewCamera(m_State).projection == Camera::Projection::Perspective ? QStringLiteral("Perspective")
                                                                                                  : QStringLiteral("Orthographic")},
      {"viewportStyle", QString(VisualStyleName(EffectiveVisualStyle(m_State)))}}};
  bool resized = false;
  for (const auto& [name, text] : labels) {
    auto* button = m_ViewControls->findChild<QToolButton*>(name);
    const QString label = "[" + text + "]";
    // A sheet is flat: its view and projection are the sheet's own.
    const bool shown = !sheet || floating || QLatin1String(name) == QLatin1String("viewportSpace") ||
                       QLatin1String(name) == QLatin1String("viewportStyle");
    if (button->text() == label && button->isVisibleTo(m_ViewControls) == shown) continue;
    button->setText(label);
    button->setVisible(shown);
    resized = true;
  }
  if (resized) m_ViewControls->adjustSize();
}

bool EditorWindow::FillViewportProperties(QWidget* body, QVBoxLayout* root) {
  if (m_State.activeSpaceIndex < 0 || m_State.activeSpaceIndex >= static_cast<int>(m_State.drawing.paperLayouts.size()))
    return false;
  const int layoutIndex = m_State.activeSpaceIndex;
  const auto& all = m_State.drawing.paperLayouts[static_cast<std::size_t>(layoutIndex)].viewports;
  std::vector<int> chosen;
  if (m_State.floatingViewportIndex >= 0) chosen.push_back(m_State.floatingViewportIndex);
  else chosen = m_State.selectedViewports;
  chosen.erase(std::remove_if(chosen.begin(), chosen.end(),
                              [&](int i) { return i < 0 || i >= static_cast<int>(all.size()); }), chosen.end());
  if (chosen.empty()) return false;
  const Viewport first = all[static_cast<std::size_t>(chosen.front())];
  const bool editable = !ActiveDrawingReadOnly();

  SetPropertiesSummary(body, "viewport-rect", chosen.size() == 1 ? "Viewport" : "Viewports",
                       chosen.size() == 1 ? QString("1 viewport selected") : QString("%1 viewports selected").arg(chosen.size()));
  auto* form = new QFormLayout;
  form->setContentsMargins(0, 0, 0, 0);
  form->setVerticalSpacing(5);
  form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  AddPropertiesSection(body, root, "Viewport", "propertiesViewport", "viewport-rect")->addLayout(form);
  const auto addRow = [body, form](const char* label, QWidget* field) {
    auto* caption = new QLabel(label, body);
    caption->setObjectName("propertiesRowLabel");
    form->addRow(caption, field);
  };

  // One undo step for every viewport it changes; the panel is rebuilt after the field's own signal.
  const auto apply = [this, layoutIndex, chosen](const char* what, std::function<void(Viewport&)> set) {
    if (layoutIndex >= static_cast<int>(m_State.drawing.paperLayouts.size())) return;
    PushUndoSnapshot(m_State, what);
    auto& viewports = m_State.drawing.paperLayouts[static_cast<std::size_t>(layoutIndex)].viewports;
    for (int i : chosen)
      if (i < static_cast<int>(viewports.size())) set(viewports[static_cast<std::size_t>(i)]);
    BumpCadGpuCache(m_State);
    QTimer::singleShot(0, this, [this] { Refresh(); });
  };
  const auto combo = [&](const char* label, const char* objectName, const QStringList& items, int current,
                         std::function<void(int)> picked) {
    auto* box = new ElidedComboBox(body);
    box->setObjectName(objectName);
    box->setMaxVisibleItems(10);
    box->setStyleSheet(PopupComboStyleSheet());
    box->addItems(items);
    box->setCurrentIndex(current);
    box->setEnabled(editable);
    addRow(label, box);
    connect(box, &QComboBox::activated, box, std::move(picked));
  };
  const auto number = [&](const char* label, const char* objectName, double value, bool enabled, const char* what,
                          double least, std::function<void(Viewport&, double)> set) {
    auto* edit = new QLineEdit(QString::number(value, 'g', 10), body);
    edit->setObjectName(objectName);
    edit->setAlignment(Qt::AlignRight);
    edit->setEnabled(enabled && editable);
    addRow(label, edit);
    const QString shown = edit->text();
    connect(edit, &QLineEdit::editingFinished, edit, [this, edit, shown, what, least, set, apply] {
      if (edit->text().trimmed() == shown) return;
      bool ok = false;
      const double v = edit->text().trimmed().toDouble(&ok);
      if (!ok || !std::isfinite(v) || v < least) {
        m_Log.push_back("PROPERTIES - enter a number" + std::string(least > 0.0 ? " above zero." : "."));
        edit->setText(shown);
        return;
      }
      apply(what, [set, v](Viewport& vp) { set(vp, v); });
    });
  };
  const auto check = [&](const char* label, const char* objectName, bool on, const char* what, bool Viewport::*field) {
    auto* box = new QCheckBox(body);
    box->setObjectName(objectName);
    box->setChecked(on);
    box->setEnabled(editable);
    addRow(label, box);
    connect(box, &QCheckBox::clicked, box, [apply, what, field](bool checked) {
      apply(what, [field, checked](Viewport& vp) { vp.*field = checked; });
    });
  };

  QStringList layers;
  for (const auto& layer : m_State.drawing.drawingLayerTable) layers.append(QString::fromUtf8(layer.name.c_str()));
  combo("Layer", "propViewportLayer", layers, static_cast<int>(layers.indexOf(QString::fromUtf8(first.layer.c_str()))), [apply, layers](int i) {
    apply("Viewport layer", [name = layers.at(i).toUtf8().toStdString()](Viewport& vp) { vp.layer = name; });
  });
  check("On", "propViewportOn", first.on, "Viewport on/off", &Viewport::on);
  check("Display locked", "propViewportLocked", first.locked, "Viewport lock", &Viewport::locked);
  QStringList scales{"Custom"};
  std::vector<double> units{0.0};
  int scaleIndex = 0;
  for (const auto& scale : m_State.drawing.annotationScales) {
    const double unitsPerInch = scale.drawingUnits / std::max(scale.paperUnits, 1.0e-6);
    if (std::fabs(unitsPerInch - first.scaleModelPerPaperIn) <= 1e-4 * unitsPerInch) scaleIndex = static_cast<int>(scales.size());
    scales.append(QString::fromUtf8(CadAnnotationScaleStatusLabel(scale).c_str()));
    units.push_back(unitsPerInch);
  }
  combo("Standard scale", "propViewportScale", scales, scaleIndex, [apply, units](int i) {
    if (i <= 0) return;
    apply("Viewport scale", [u = units[static_cast<std::size_t>(i)]](Viewport& vp) {
      if (!vp.locked) vp.scaleModelPerPaperIn = u;
    });
  });
  number("Units per inch", "propViewportCustomScale", first.scaleModelPerPaperIn, !first.locked, "Viewport scale", 1e-6,
         [](Viewport& vp, double v) { if (!vp.locked) vp.scaleModelPerPaperIn = v; });
  combo("Visual style", "propViewportStyle", {"2D Wireframe", "Hidden", "Shaded"}, static_cast<int>(first.visualStyle), [apply](int i) {
    apply("Viewport visual style", [i](Viewport& vp) { vp.visualStyle = static_cast<VisualStyle>(i); });
  });
  check("No plot", "propViewportHidePlot", first.hidePlot, "Viewport plot", &Viewport::hidePlot);
  const bool one = chosen.size() == 1;
  const bool rectangular = first.clipBoundary.empty();  // a clipped viewport's shape is its boundary
  number("Center X (in)", "propViewportX", first.paperXIn + 0.5 * first.paperWIn, one && rectangular, "Move viewport", -1e9,
         [](Viewport& vp, double v) { vp.paperXIn = v - 0.5 * vp.paperWIn; });
  number("Center Y (in)", "propViewportY", first.paperYIn + 0.5 * first.paperHIn, one && rectangular, "Move viewport", -1e9,
         [](Viewport& vp, double v) { vp.paperYIn = v - 0.5 * vp.paperHIn; });
  number("Width (in)", "propViewportW", first.paperWIn, one && rectangular, "Resize viewport", 0.1,
         [](Viewport& vp, double v) { vp.paperXIn += 0.5 * (vp.paperWIn - static_cast<double>(v)); vp.paperWIn = v; });
  number("Height (in)", "propViewportH", first.paperHIn, one && rectangular, "Resize viewport", 0.1,
         [](Viewport& vp, double v) { vp.paperYIn += 0.5 * (vp.paperHIn - static_cast<double>(v)); vp.paperHIn = v; });
  return true;
}

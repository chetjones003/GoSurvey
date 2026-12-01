// The controls in the drawing's top-left corner (issue #1624): which space is shown, the view, the projection
// and the visual style. Each names what is in force and opens a menu to change it, without disturbing a
// running command.

#include "EditorViewport.hpp"

#include <QAction>
#include <QActionGroup>
#include <QHBoxLayout>
#include <QMenu>
#include <QToolButton>

#include <array>
#include <cmath>

namespace {

struct NamedOrientation {
  const char* name;
  float azimuth, elevation;
};

constexpr std::array<NamedOrientation, 10> kOrientations{{{"Top", 0.f, 90.f},
                                                          {"Bottom", 0.f, -90.f},
                                                          {"Left", 270.f, 0.f},
                                                          {"Right", 90.f, 0.f},
                                                          {"Front", 0.f, 0.f},
                                                          {"Back", 180.f, 0.f},
                                                          {"SW Isometric", 45.f, 35.264f},
                                                          {"SE Isometric", 315.f, 35.264f},
                                                          {"NE Isometric", 135.f, 35.264f},
                                                          {"NW Isometric", 225.f, 35.264f}}};

int CurrentOrientation(const AppCommandState& state) {
  for (std::size_t i = 0; i < kOrientations.size(); ++i) {
    const float turn = std::fabs(std::remainder(state.viewportAzimuthDeg - kOrientations[i].azimuth, 360.f));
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
      "QToolButton { color:#bcc6d3; background:transparent; border:1px solid transparent; border-radius:3px; padding:1px 5px; }"
      "QToolButton:hover, QToolButton:pressed { color:#ffffff; background:#2b3238; border-color:#4a545b; }"
      "QToolButton::menu-indicator { image:none; }");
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
             [this, i] { AnimateToOrientation(kOrientations[i].azimuth, kOrientations[i].elevation); });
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

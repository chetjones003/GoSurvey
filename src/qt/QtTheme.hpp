#pragma once
// The Qt chrome theme: every colour the Dark (Graphite) and Classic Light appearances use comes from this file, so
// retheming means editing the tables below (#1820).
//
// - Neutral scale: 20 graphite steps per appearance, evenly spaced in perceived (OKLab) lightness. Step 1 is the
//   deepest background (near-black in Dark, white in Light); step 20 is the strongest text (white in Dark, near-black
//   in Light). Backgrounds sit at the low steps, borders in the middle and text at the high steps.
// - Accent: REQ-436 / D-2026-10-21-f, the topo-line amber (hue ~30 degrees, the colour of the amber contours in
//   TopographicArtwork.hpp). Dark and Light share the hue and differ in lightness so text and controls stay readable.
//   Secondary emphasis is a calm neutral and warnings keep their own gold; neither is the primary accent.
//
// Code asks for a neutral with QtNeutral(dark, step) or, when the two appearances use different steps,
// QtNeutral(dark, darkStep, lightStep). Stylesheets use `@n5@` / `@n5/3@` and accent `@token@`s, resolved by
// QtApplyTheme. Status and data colours (success/error indicators, icon tints) are not part of the theme.
#include <QColor>
#include <QCoreApplication>
#include <QtGlobal>
#include <QRegularExpression>
#include <QString>

constexpr int kQtNeutralSteps = 20;

inline QColor QtDefaultModelBackground(bool light) {
  return light ? QColor(Qt::black) : QColor(32, 36, 40);
}

/// Step `step` (1..20) of the neutral scale.
inline const char* QtNeutral(bool dark, int step) {
  static const char* const kDark[kQtNeutralSteps] = {
      "#1b2025", "#222930", "#29323a", "#323c46", "#3b4752", "#465460", "#51606d", "#5e6c77", "#6a7885", "#768591",
      "#82919c", "#8e9da9", "#99a9b6", "#a6b5c1", "#b5c1cb", "#c4cdd3", "#cfdae2", "#dee6ed", "#edf3f8", "#ffffff"};
  static const char* const kLight[kQtNeutralSteps] = {
      "#ffffff", "#eff2f5", "#dfe5eb", "#cfd8e1", "#c1cad5", "#b3bec8", "#a4b1be", "#97a4b2", "#8c97a2", "#7f8b98",
      "#757f88", "#667380", "#5d6771", "#4e5c69", "#44515d", "#384652", "#2f3b45", "#25303b", "#1e262e", "#141c24"};
  Q_ASSERT(step >= 1 && step <= kQtNeutralSteps);
  const int index = step < 1 ? 0 : step > kQtNeutralSteps ? kQtNeutralSteps - 1 : step - 1;
  return dark ? kDark[index] : kLight[index];
}

/// The neutral at `darkStep` in Dark and `lightStep` in Light.
inline const char* QtNeutral(bool dark, int darkStep, int lightStep) {
  return QtNeutral(dark, dark ? darkStep : lightStep);
}

struct QtAccent {
  const char* strong;     // focus lines, indicators, selected-tab bars, accent text on the surface
  const char* fill;       // filled primary controls (white text)
  const char* fillHover;  // the same control under the pointer (white text)
  const char* fillPressed;  // the same control while pressed (white text)
  const char* tint;       // pressed / checked background
  const char* hoverTint;  // hover background (Light only; Dark hover stays graphite)
  const char* edge;       // hover and selected-item border
  const char* link;       // link / accent text
  const char* linkHover;
  const char* quiet;      // secondary emphasis: calm neutral
  const char* warn;       // warning text, distinct from the primary accent
  const char* selection;       // selected row / item / menu entry background
  const char* selectionHover;  // a selected item under the pointer
  const char* onTint;          // text on a tint or selection
};

inline const QtAccent& QtAccentFor(bool dark) {
  static const QtAccent kDark{"#f29b44", "#a95a08", "#b5600a", "#8e4b06", "#734d1d", "#455158", "#8a6238",
                              "#f5b06a", "#ffd0a0", "#a2b3be", "#f2d04c", "#624422", "#745027", "#ffe5c4"};
  static const QtAccent kLight{"#9d5407", "#a95a08", "#8f4c06", "#7d4205", "#f5d5ae", "#fbebd7", "#d9a468",
                               "#9d5407", "#7a4204", "#4f5963", "#7a5800", "#f8e5cd", "#f4dcbe", "#7c4205"};
  return dark ? kDark : kLight;
}

/// Resolves theme tokens in a stylesheet so literal CSS blocks stay readable: the accent tokens `@strong@`, `@fill@`,
/// `@fillHover@`, `@fillPressed@`, `@tint@`, `@hoverTint@`, `@edge@`, `@link@`, `@linkHover@`, `@quiet@`, `@warn@`, `@selection@`,
/// `@selectionHover@` and `@onTint@`, and the neutral tokens `@n<step>@` and `@n<darkStep>/<lightStep>@`.
inline QString QtApplyTheme(QString qss, bool dark) {
  const QtAccent& a = QtAccentFor(dark);
  qss.replace("@strong@", a.strong).replace("@fillHover@", a.fillHover).replace("@fillPressed@", a.fillPressed)
      .replace("@fill@", a.fill)
      .replace("@tint@", a.tint).replace("@hoverTint@", a.hoverTint).replace("@edge@", a.edge)
      .replace("@linkHover@", a.linkHover).replace("@link@", a.link).replace("@quiet@", a.quiet)
      .replace("@warn@", a.warn).replace("@selectionHover@", a.selectionHover)
      .replace("@selection@", a.selection).replace("@onTint@", a.onTint);
  static const QRegularExpression neutral(QStringLiteral(R"(@n(\d+)(?:/(\d+))?@)"));
  QString out;
  out.reserve(qss.size());
  qsizetype last = 0;
  for (auto it = neutral.globalMatch(qss); it.hasNext();) {
    const QRegularExpressionMatch m = it.next();
    const int darkStep = m.captured(1).toInt();
    const int lightStep = m.hasCaptured(2) ? m.captured(2).toInt() : darkStep;
    out += QStringView(qss).mid(last, m.capturedStart() - last);
    out += QLatin1String(QtNeutral(dark, darkStep, lightStep));
    last = m.capturedEnd();
  }
  out += QStringView(qss).mid(last);
  return out;
}

inline QString QtInputSubcontrolStyle(bool dark) {
  const QString icons = QCoreApplication::applicationDirPath() + "/resources/icons/";
  const QString divider = QtNeutral(dark, 6, 4);
  const QString appearance = dark ? "dark" : "light";
  return QString(R"(
    QSpinBox::up-button, QDoubleSpinBox::up-button { subcontrol-origin:border; subcontrol-position:top right; width:18px; height:11px; border-left:1px solid %1; border-bottom:1px solid %1; background:transparent; }
    QSpinBox::down-button, QDoubleSpinBox::down-button { subcontrol-origin:border; subcontrol-position:bottom right; width:18px; height:11px; border-left:1px solid %1; background:transparent; }
    QSpinBox::up-arrow, QDoubleSpinBox::up-arrow { width:9px; height:9px; image:url(%2spin_up_%3.svg); }
    QSpinBox::down-arrow, QDoubleSpinBox::down-arrow { width:9px; height:9px; image:url(%2spin_down_%3.svg); }
    QComboBox::drop-down { subcontrol-origin:padding; subcontrol-position:top right; width:20px; border:0; background:transparent; }
    QComboBox::down-arrow { width:9px; height:9px; image:url(%2spin_down_%3.svg); }
    QMenu::right-arrow { width:10px; height:10px; right:8px; image:url(%2menu_arrow_%3.svg); }
  )").arg(divider, icons, appearance);
}

inline QString QtCheckBoxIndicatorStyle(bool dark) {
  const QString checkmark = QCoreApplication::applicationDirPath() + "/resources/icons/checkmark_white.svg";
  const QString edge = QtNeutral(dark, 10, 9);
  const QString surface = QtNeutral(dark, 2, 1);
  return QString("QCheckBox::indicator { width:14px; height:14px; border:1px solid %1; border-radius:3px; background:%2; }\n"
                 "QCheckBox::indicator:checked { background:%3; border-color:%4; image:url(%5); }")
      .arg(edge, surface, QtAccentFor(dark).fill, QtAccentFor(dark).strong, checkmark);
}

inline QString QtTabCloseButtonStyle(bool dark) {
  const QString icons = QCoreApplication::applicationDirPath() + "/resources/icons/";
  return QString("#drawingTabs::close-button { image:url(%1tab_close_%2.svg); width:14px; height:14px; }\n"
                 "#drawingTabs::close-button:hover { image:url(%1tab_close_hover.svg); }")
      .arg(icons, dark ? "dark" : "light");
}

inline QString QtPropertiesSectionHeadingStyle(bool dark) {
  return QtApplyTheme("background:@n4/2@; color:@n19@; font-size:11px; font-weight:600; border-left:2.5px solid @strong@; border-bottom:1px solid @n5/3@; padding:5px 9px; border-top-left-radius:5px; border-top-right-radius:5px;", dark);
}

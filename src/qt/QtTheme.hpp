#pragma once
// The Qt chrome theme: every colour the Dark (Graphite) and Classic Light appearances use comes from this file, so
// retheming means editing the tables below (#1820).
//
// - Neutral scale: 20 near-neutral grey steps with a slight blue cast per appearance, in even perceived (OKLab) lightness order. Step 1 is the
//   deepest background (near-black in Dark, pale blue-grey in Light); step 20 is the strongest text (white in Dark, near-black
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
#include <QStyle>
#include <QWidget>

constexpr int kQtNeutralSteps = 20;

inline QColor QtDefaultModelBackground() {
  return QColor(0x14, 0x17, 0x1c);
}

/// Step `step` (1..20) of the neutral scale.
inline const char* QtNeutral(bool dark, int step) {
  static const char* const kDark[kQtNeutralSteps] = {
      "#13161b", "#191c22", "#1f2329", "#272b32", "#30353d", "#3c4149", "#4a4f58", "#595e68", "#696f79", "#787e88",
      "#868c96", "#939aa4", "#a0a7b1", "#aeb4be", "#bbc1cb", "#c7cdd6", "#d4d9e2", "#e0e5ed", "#eef2f8", "#ffffff"};
  static const char* const kLight[kQtNeutralSteps] = {
      "#eff2f7", "#e5e9ef", "#d9dee5", "#cdd2da", "#bdc3cc", "#afb5bf", "#a2a8b2", "#959ba5", "#888e98", "#7a808a",
      "#6d737c", "#60666f", "#555b64", "#4c525b", "#424851", "#3d434b", "#333840", "#292d35", "#20242b", "#171a20"};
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
  static const QtAccent kDark{"#f29b44", "#a95a08", "#b5600a", "#8e4b06", "#5e411c", "#4c4f56", "#8a6238",
                              "#f5b06a", "#ffd0a0", "#adb0b8", "#f2d04c", "#523a20", "#634622", "#ffe5c4"};
  static const QtAccent kLight{"#9d5407", "#a95a08", "#8f4c06", "#7d4205", "#f5d5ae", "#fbebd7", "#d9a468",
                               "#9d5407", "#7a4204", "#55585f", "#7a5800", "#f8e5cd", "#f4dcbe", "#7c4205"};
  return dark ? kDark : kLight;
}

/// A scrollbar thumb: see-through, so it sits on any surface.
inline const char* QtScrollThumb(bool dark, bool hover) {
  if (dark) return hover ? "rgba(174,180,190,155)" : "rgba(134,140,150,88)";
  return hover ? "rgba(85,91,100,150)" : "rgba(109,115,124,88)";
}

/// Resolves theme tokens in a stylesheet so literal CSS blocks stay readable: the accent tokens `@strong@`, `@fill@`,
/// `@fillHover@`, `@fillPressed@`, `@tint@`, `@hoverTint@`, `@edge@`, `@link@`, `@linkHover@`, `@quiet@`, `@warn@`, `@selection@`,
/// `@selectionHover@` and `@onTint@`, the scrollbar thumb `@scroll@` and `@scrollHover@`, and the neutral tokens `@n<step>@` and `@n<darkStep>/<lightStep>@`.
inline QString QtApplyTheme(QString qss, bool dark) {
  const QtAccent& a = QtAccentFor(dark);
  qss.replace("@strong@", a.strong).replace("@fillHover@", a.fillHover).replace("@fillPressed@", a.fillPressed)
      .replace("@fill@", a.fill)
      .replace("@tint@", a.tint).replace("@hoverTint@", a.hoverTint).replace("@edge@", a.edge)
      .replace("@linkHover@", a.linkHover).replace("@link@", a.link).replace("@quiet@", a.quiet)
      .replace("@warn@", a.warn).replace("@selectionHover@", a.selectionHover)
      .replace("@selection@", a.selection).replace("@onTint@", a.onTint)
      .replace("@scrollHover@", QtScrollThumb(dark, true)).replace("@scroll@", QtScrollThumb(dark, false));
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

/// The raised card used by the ribbon panels, Properties sections, group boxes and dialog cards, so they all match.
inline QString QtCardRules(bool dark) {
  return QtApplyTheme(QStringLiteral("background:qlineargradient(x1:0,y1:0,x2:0,y2:1,stop:0 @n5/1@,stop:1 @n4/1@); "
                                     "border:1px solid @n6/4@; border-top-color:@n7/4@; border-radius:6px;"), dark);
}

/// The text colour of the X, Y or Z axis.
inline const char* QtAxisInk(char axis, bool dark) {
  return axis == 'X' ? (dark ? "#ff9c94" : "#a8322c") : axis == 'Y' ? (dark ? "#8fdba9" : "#1f7440") : (dark ? "#93c6fa" : "#1c60a8");
}

/// The X, Y or Z badge joined to the left end of a coordinate field, in the axis colour.
inline QString QtAxisBadgeRules(char axis, bool dark) {
  const char* tint = axis == 'X' ? "240,115,110" : axis == 'Y' ? "108,201,138" : "98,174,245";
  return QString("background:rgba(%1,%2); color:%3; border:1px solid %4; border-right:0; "
                 "border-top-left-radius:5px; border-bottom-left-radius:5px; font-size:10px; font-weight:700;")
      .arg(tint, dark ? "0.20" : "0.16", QtAxisInk(axis, dark), QtNeutral(dark, 6, 4));
}

/// Text that reports an error.
inline const char* QtErrorText(bool dark) { return dark ? "#ff8a80" : "#b42318"; }

/// Gives a label a status colour from the theme ("secondary", "warning", "error" or "good"; "" for plain text). The colours
/// are rules in the application stylesheet, so the label follows a change of appearance.
inline void QtSetTone(QWidget* label, const char* tone) {
  if (label->property("tone").toString() == QLatin1String(tone)) return;
  label->setProperty("tone", QString::fromLatin1(tone));
  label->style()->unpolish(label);
  label->style()->polish(label);
}

inline QString QtInputSubcontrolStyle(bool dark) {
  const QString icons = QCoreApplication::applicationDirPath() + "/resources/icons/";
  const QString divider = QtNeutral(dark, 6, 4);
  const QString hoverBg = QtNeutral(dark, 5, 3);
  const QString pressBg = QString::fromLatin1(QtAccentFor(dark).selection);
  const QString appearance = dark ? "dark" : "light";
  return QString(R"(
    QSpinBox::up-button, QDoubleSpinBox::up-button {
      subcontrol-origin:border; subcontrol-position:top right; width:20px;
      border-left:1px solid %1; border-bottom:1px solid %1; border-top-right-radius:5px;
      background:transparent;
    }
    QSpinBox::down-button, QDoubleSpinBox::down-button {
      subcontrol-origin:border; subcontrol-position:bottom right; width:20px;
      border-left:1px solid %1; border-bottom-right-radius:5px;
      background:transparent;
    }
    QSpinBox::up-button:hover, QDoubleSpinBox::up-button:hover,
    QSpinBox::down-button:hover, QDoubleSpinBox::down-button:hover { background:%4; }
    QSpinBox::up-button:pressed, QDoubleSpinBox::up-button:pressed,
    QSpinBox::down-button:pressed, QDoubleSpinBox::down-button:pressed { background:%5; }
    QSpinBox::up-button:disabled, QDoubleSpinBox::up-button:disabled,
    QSpinBox::down-button:disabled, QDoubleSpinBox::down-button:disabled { background:transparent; }
    QSpinBox::up-arrow, QDoubleSpinBox::up-arrow { width:9px; height:9px; image:url(%2spin_up_%3.svg); }
    QSpinBox::down-arrow, QDoubleSpinBox::down-arrow { width:9px; height:9px; image:url(%2spin_down_%3.svg); }
    QComboBox::drop-down { subcontrol-origin:border; subcontrol-position:top right; width:22px; border:0; background:transparent; }
    QComboBox::down-arrow { width:9px; height:9px; image:url(%2spin_down_%3.svg); }
    QMenu::right-arrow { width:10px; height:10px; right:8px; image:url(%2menu_arrow_%3.svg); }
  )").arg(divider, icons, appearance, hoverBg, pressBg);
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

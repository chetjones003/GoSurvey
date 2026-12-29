#pragma once
#include <QProxyStyle>

// The app-wide compact metrics: Fusion with tighter layout margins, spacing and title bars, so every window
// inherits them without setting its own. Padding of styled controls is in QtAppearance.cpp's stylesheets.
class CompactStyle final : public QProxyStyle {
public:
  CompactStyle();
  int pixelMetric(PixelMetric metric, const QStyleOption* option, const QWidget* widget) const override;
};

/// Installs the app-wide input wheel guard and spinbox editing polish once per application:
/// - Mouse wheel and trackpad scrolling over QAbstractSpinBox, QComboBox (when closed), QSlider, and QDial
///   never mutates the field value (whether focused or unfocused) and forwards smoothly to the nearest
///   enclosing scroll area.
/// - Spinboxes clamp cleanly to the nearest valid value, keep the caret out of trailing suffixes on click,
///   and select the full numeric value on double-click (even across decimal points).
void InstallWheelNeedsFocus();

/// Polishes menus and QComboBox dropdown popups across the application with clean translucent rounded corners,
/// per-pixel scrolling, and QStyledItemDelegate item rendering so QSS hover/selection pills apply everywhere.
void InstallPopupPolish();

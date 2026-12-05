#pragma once
#include <QProxyStyle>

// The app-wide compact metrics: Fusion with tighter layout margins, spacing and title bars, so every window
// inherits them without setting its own. Padding of styled controls is in QtAppearance.cpp's stylesheets.
class CompactStyle final : public QProxyStyle {
public:
  CompactStyle();
  int pixelMetric(PixelMetric metric, const QStyleOption* option, const QWidget* widget) const override;
};

/// Keeps every dialog and tool window inside its screen's work area when it opens: a size or minimum size
/// meant for a large monitor must not push its buttons off a small one. Installs once per application.
void InstallWindowScreenFit();

/// For a page of fields that scrolls, marked with the property "wheelNeedsFocus": the wheel passes over a field on to
/// the page unless the user has chosen that field, so scrolling never changes a value. Installs once per application.
void InstallWheelNeedsFocus();

/// Polishes menus and QComboBox dropdown popups across the application with clean translucent rounded corners,
/// per-pixel scrolling, and QStyledItemDelegate item rendering so QSS hover/selection pills apply everywhere.
void InstallPopupPolish();

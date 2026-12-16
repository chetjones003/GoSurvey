#pragma once
#include <QProxyStyle>

// The app-wide compact metrics: Fusion with tighter layout margins, spacing and title bars, so every window
// inherits them without setting its own. Padding of styled controls is in QtAppearance.cpp's stylesheets.
class CompactStyle final : public QProxyStyle {
public:
  CompactStyle();
  int pixelMetric(PixelMetric metric, const QStyleOption* option, const QWidget* widget) const override;
};

/// Places every dialog and tool window when it first opens: centred on the work area of the screen the user is
/// working on, or 10% in from its top-left corner for windows marked with OpenAsStyleEditor
/// (GoSurvey/Qt/WindowPlacement.hpp). A window its own code placed before showing it keeps that place, and a window
/// shown again stays where it was. Every window is also kept inside the work area: a size or minimum size meant for a
/// large monitor must not push its buttons off a small one. Installs once per application.
void InstallWindowScreenFit();

/// For a page of fields that scrolls, marked with the property "wheelNeedsFocus": the wheel passes over a field on to
/// the page unless the user has chosen that field, so scrolling never changes a value. Installs once per application.
void InstallWheelNeedsFocus();

/// Polishes menus and QComboBox dropdown popups across the application with clean translucent rounded corners,
/// per-pixel scrolling, and QStyledItemDelegate item rendering so QSS hover/selection pills apply everywhere.
void InstallPopupPolish();

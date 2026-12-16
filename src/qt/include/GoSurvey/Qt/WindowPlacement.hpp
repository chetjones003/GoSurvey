#pragma once

class QWidget;

/// Places every dialog and secondary main window when it first opens, on the work area of the screen the user is
/// working on: centred, or with its top-left corner 10% in from the work area's top-left if marked with
/// OpenNearTopLeft. A window its own code placed before showing it (a remembered position) keeps that place, and a
/// window shown again stays where it was. Every window is also kept inside its screen's work area: a size meant for a
/// large monitor must not push its buttons off a small one. Installs once per application.
void InstallWindowPlacement();

/// Marks a window to open near the top-left of the screen (style editors and Create Points), so it sits clear of the
/// drawing's centre. Call before the window is first shown.
void OpenNearTopLeft(QWidget& window);

/// Moves a window to where it opens: centred on its owner's screen, or near the top-left if marked with
/// OpenNearTopLeft. For a window that places itself, or one that changes size after it opened.
void MoveToOpeningPlace(QWidget& window);

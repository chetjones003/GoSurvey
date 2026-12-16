#pragma once

class QWidget;

/// Marks a style editor (or Create Points) to open with its top-left corner 10% in from the top-left of the screen's
/// work area; every other dialog opens centred on it (InstallWindowScreenFit). Call before the window is first shown.
void OpenAsStyleEditor(QWidget& window);

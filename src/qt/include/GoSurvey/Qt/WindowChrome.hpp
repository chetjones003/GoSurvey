#pragma once
#include <QtTypes>

class QHBoxLayout;
class QWidget;

QWidget* CreateWindowTitleBar(QWidget& window);
bool HasSecondaryWindowChrome(const QWidget& window);
void AddWindowCaptionButtons(QWidget& window, QHBoxLayout& row, bool minimize, bool maximize, bool close);
bool HandleWindowFrameEvent(QWidget& window, void* message, qintptr* result);
void InstallWindowChrome();

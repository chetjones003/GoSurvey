#pragma once

#include <functional>

class QMainWindow;
class EditorViewport;
struct AppCommandState;

void ShowScannerSetups(QMainWindow& window, AppCommandState& state, EditorViewport& viewport,
                       std::function<void()> refresh);
void SyncScannerSetups(QMainWindow& window);

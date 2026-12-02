#pragma once

#include <QtGlobal>

#include <filesystem>
#include <functional>

class QMainWindow;
class QPainter;
class QRectF;
struct AppCommandState;

/// The pictures a layer's states are shown by, here and in the ribbon's layer list.
enum class LayerGlyph { On, Frozen, Locked, Plot };
/// Draw \p glyph in the 16 x 16 \p cell for its state \p set (on, frozen, locked, plotted).
void PaintLayerGlyph(QPainter& painter, const QRectF& cell, LayerGlyph glyph, bool set);

/// Show the Layer Properties Manager (REQ-451, issue #1624): a panel that floats or docks and stays open while
/// the drawing is worked on. \p readOnly says whether the active drawing can be changed; \p refresh repaints the
/// editor after it has been.
void ShowLayerManager(QMainWindow* window, AppCommandState& state, std::function<bool()> readOnly,
                      std::function<void()> refresh);
/// Bring an open Layer Properties Manager up to date with the drawing. Called on every editor refresh.
void RefreshLayerManager(QMainWindow* window);
/// Draw linetypes with \p state's drawing's own table, then the .lin file \p library (read once). Returns whether that changed
/// what any linetype looks like.
bool SyncQtLinetypes(const AppCommandState& state, const std::filesystem::path& library);

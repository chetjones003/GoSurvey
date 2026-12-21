#pragma once

#include <QIcon>
#include <QString>

/// Returns a vector-backed QIcon that renders `svgPath` via QSvgRenderer at any DPI (100%, 150%, 200%+)
/// and tints monochrome `currentColor` strokes to the active QtTheme foreground, amber for active/on state,
/// and muted neutral when disabled. Returns a null QIcon if `svgPath` cannot be read.
QIcon MakeSvgIcon(const QString& svgPath);

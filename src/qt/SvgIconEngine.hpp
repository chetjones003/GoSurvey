#pragma once

#include <QIcon>
#include <QString>

enum class SvgIconTint { Foreground, Accent };

/// Returns a vector-backed QIcon that renders `svgPath` via QSvgRenderer at any DPI (100%, 150%, 200%+)
/// and tints monochrome `currentColor` strokes with the active theme. Selected and on icons use
/// the accent colour, and disabled icons use a muted neutral. Returns a null QIcon if `svgPath` cannot be read.
QIcon MakeSvgIcon(const QString& svgPath, SvgIconTint tint = SvgIconTint::Foreground);

/// The same artwork for the ribbon, in two tones: the SVG's `var(--accent, currentColor)` parts take the colour of the
/// icon's tool family (survey, terrain, drawing, modify, annotate or remove). Drawn at kSvgIconPlateSize or larger, it
/// sits on a rounded plate of that colour.
QIcon MakeRibbonSvgIcon(const QString& svgPath);
constexpr int kSvgIconPlateSize = 28;

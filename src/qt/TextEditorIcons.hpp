#pragma once
// Icons for the text editor's tools (issue #1624), drawn rather than shipped so they follow the theme's ink.

#include <QColor>
#include <QIcon>
#include <QString>

/// The icon of text-editor tool \p id (bold, alignLeft, undo, symbol, ...), \p size pixels square, in \p ink with
/// \p accent for highlights. An unknown id gives a null icon.
QIcon TextEditorIcon(const QString& id, const QColor& ink, const QColor& accent, int size = 16);

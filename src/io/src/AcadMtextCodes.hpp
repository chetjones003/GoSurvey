#pragma once

#include <string>

/// Decode AutoCAD TEXT percent escapes. Underlining is stored separately from the text.
std::string AcadTextPercentCodesToPlain(const std::string& in);

// AutoCAD MTEXT inline codes (\P, \L, \f…;, { }, %%d, …) on the way in and out of DXF and DWG files.
// GoSurvey keeps MTEXT as its own rich wire ([[b]], [[font:…]]; see MtextRichFormat.hpp) with real
// line breaks, so files are converted at the boundary. Field codes (%<…>%) pass through untouched.

/// AutoCAD MTEXT contents to the GoSurvey rich wire. Keeps \P, and a dimension text's \X, as a line break, \~ as a space, the
/// \\ \{ \} escapes, \U+XXXX characters, \L/\l underline and \f font, bold and italic, \O overline, \K
/// strikethrough, \C and \c colour, \H height (an absolute one as a factor of \p objectHeight), \W width,
/// \Q oblique, \T tracking and a paragraph's \pxq alignment; reads \S as a superscript ("top^"), a subscript
/// ("^bottom") or a stack. Drops the other codes and { } grouping. A field (%<…>%) is copied as it is.
std::string AcadMtextToRichWire(const std::string& in, double objectHeight = 0.0);

/// The GoSurvey rich wire to AutoCAD MTEXT contents, keeping its formatting as AutoCAD codes (issue #1624).
/// \p baseFont names the font a bold or italic run is set in when it names none of its own.
std::string AcadMtextWireFromRich(const std::string& wire, const std::string& baseFont, double objectHeight);

/// Plain text (line breaks as '\n') to AutoCAD MTEXT contents: '\n' becomes \P, a backslash or brace
/// is escaped so AutoCAD shows it literally, and '\r' is dropped. A field (%<…>%) is copied as it is.
std::string AcadMtextWireFromPlain(const std::string& plain);

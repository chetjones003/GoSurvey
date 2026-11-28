#pragma once

#include <string>

// AutoCAD MTEXT inline codes (\P, \L, \f…;, { }, %%d, …) on the way in and out of DXF and DWG files.
// GoSurvey keeps MTEXT as its own rich wire ([[b]], [[font:…]]; see MtextRichFormat.hpp) with real
// line breaks, so files are converted at the boundary. Field codes (%<…>%) pass through untouched.

/// AutoCAD MTEXT contents to the GoSurvey rich wire. Keeps \P as a line break, \~ as a space, the
/// \\ \{ \} escapes, \U+XXXX characters, \L/\l underline and \f font, bold and italic; reads a \S stack
/// as "top/bottom"; drops the other codes and { } grouping. A field (%<…>%) is copied as it is.
std::string AcadMtextToRichWire(const std::string& in);

/// Plain text (line breaks as '\n') to AutoCAD MTEXT contents: '\n' becomes \P, a backslash or brace
/// is escaped so AutoCAD shows it literally, and '\r' is dropped. A field (%<…>%) is copied as it is.
std::string AcadMtextWireFromPlain(const std::string& plain);

#pragma once

#include <string>

// Pure font-name classification shared by overlay, plot, and MTEXT layout. Header-only so the
// SHX-vs-TTF decision is unit-testable without UI or the SHX file loader (PlotFont.hpp precedent).
namespace cadfont {

inline std::string LowerAscii(std::string s) {
  for (char& c : s)
    if (c >= 'A' && c <= 'Z')
      c = static_cast<char>(c - 'A' + 'a');
  return s;
}

/// True when \p name refers to an AutoCAD stroke font (".shx" suffix, any case).
inline bool IsShxFontName(const std::string& name) {
  if (name.size() < 4)
    return false;
  const std::string ext = LowerAscii(name.substr(name.size() - 4));
  return ext == ".shx";
}

/// SHX rendering here covers the drawing's byte-coded stroke glyphs. Any UTF-8 multibyte character
/// (including the text editor's symbols) needs a TrueType font with Unicode coverage.
inline bool ContainsUtf8Multibyte(const std::string& text) {
  for (const unsigned char byte : text)
    if (byte >= 0x80) return true;
  return false;
}

/// Stroke-render ASCII with an SHX family; use TrueType for Unicode text the SHX path cannot supply.
inline bool PreferShxStrokes(const std::string& fontFamily, const std::string& text) {
  return IsShxFontName(fontFamily) && !ContainsUtf8Multibyte(text);
}

}  // namespace cadfont

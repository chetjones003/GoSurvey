#pragma once

#include <filesystem>
#include <string>
#include <vector>

// SHX stroke-font geometry (ADR-012 follow-up; relocated to a shared lower layer per ADR-022 so both UI
// and IO/plot can use it). AutoCAD .shx fonts (romans, txt, simplex, …) are compiled vector "shape" fonts
// with no TrueType equivalent; we parse the real .shx files and produce each glyph as line strokes, the
// way AutoCAD renders them. This header is PURE geometry — no UI or rendering; the UI draw adapter
// uses GoSurvey's bundled font files.
namespace Shx {

/// Plain 2-D point in font units — no UI dependency (this module sits below UI).
struct Vec2 {
  float x = 0.f;
  float y = 0.f;
};

/// A parsed glyph: stroke polylines in font units (+x right, +y up, baseline at y=0) plus advance width.
struct Glyph {
  std::vector<std::vector<Vec2>> strokes;
  float advance = 0.f;
};

class Font {
 public:
  bool LoadFromFile(const std::filesystem::path& path);
  bool valid() const { return loaded_; }
  /// Cap height in font units (the height a capital letter occupies); used to scale to a text height.
  float capHeight() const { return capHeight_ > 0.f ? capHeight_ : 1.f; }
  /// Get (lazily building) the glyph for a character code, or nullptr if undefined.
  const Glyph* glyph(unsigned code);

 private:
  bool buildGlyph(unsigned code, Glyph* out);

  bool loaded_ = false;
  float capHeight_ = 21.f;
  // code → raw shape bytecode (name already stripped).
  std::vector<std::pair<unsigned, std::vector<unsigned char>>> defs_;
  std::vector<std::pair<unsigned, Glyph>> cache_;
};

/// Resolve a DXF font name (e.g. "romans.shx", "romans", "txt") to a parsed SHX font, searching the
/// bundled font directory. Returns nullptr if the file isn't found. Cached.
Font* Resolve(const std::string& fontName);

/// Set the installed font directory before the first lookup.
void SetBundledFontDirectory(std::filesystem::path directory);

/// Width of \p text in pixels at the given pixel cap-height, using \p font's advances.
float MeasureWidthPx(Font& font, const std::string& text, float capPx);

/// Glyph ink extent at a chosen cap height; excludes side bearings/advance whitespace.
/// Civil table auto-fit measures visible strokes, including descenders, plus cell margins.
Vec2 MeasureInkExtent(Font& font, const std::string& text, float capHeight);

}  // namespace Shx

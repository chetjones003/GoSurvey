#pragma once

#include <GoSurvey/Core/ShxFont.hpp>

#include <functional>
#include <string>
#include <vector>

// Text in stroke (SHX) fonts, laid out without a UI so the screen and the PDF plot place the same glyphs,
// line breaks, lists and underlines.
namespace mtextstroke {

/// \p font's glyph for \p code, or for a CAD symbol it lacks the bundled stroke font's, with \p scale adjusted to
/// match its height. nullptr when neither has one.
const Shx::Glyph* StrokeGlyph(Shx::Font& font, unsigned code, double& scale);

/// The byte length of the UTF-8 character \p first starts, and the character of \p count bytes at \p at.
size_t Utf8Length(unsigned char first);
unsigned Utf8Codepoint(const std::string& text, size_t at, size_t count);

/// The advance of a character that no stroke font has, at a cap height, in the outline font it is drawn in.
using FallbackAdvance = std::function<double(char32_t code, double capHeight)>;

/// SHX MTEXT laid out run by run (issue #1624): each run keeps its height, width, oblique and tracking factors,
/// superscript and subscript, its colour and its underline, overline and strikethrough; a stack is drawn as a
/// fraction; paragraphs keep their own alignment and list. Positions start at the frame's top-left, y down, in
/// the same units as the text height it was laid out at.
struct StrokeItem {
  unsigned code = 0;  // looked up when drawn: the font's glyph cache moves its glyphs as it grows
  double x = 0, y = 0, sx = 1, sy = 1, shear = 0;  // glyph origin on the baseline, and its scales
  int run = -1;
};
struct StrokeDeco {
  double x0, x1, y;
  int run;
};
struct StrokeBar {
  double x0, y0, x1, y1;
};
struct StrokeLayout {
  std::vector<StrokeItem> items;
  std::vector<StrokeDeco> decos;
  std::vector<StrokeBar> bars;  // stack bars and bullets
  double height = 0;         // from the top line's capitals to the last baseline
};

/// \p wire laid out at text height \p height, wrapped at \p boxWidth (0 = no wrapping).
StrokeLayout LayoutStrokeMtext(Shx::Font& font, double height, const std::string& wire, double boxWidth, int attach,
                               double objectObliqueDeg, const FallbackAdvance& fallback, double baselineSpacing = 1.4);

}  // namespace mtextstroke

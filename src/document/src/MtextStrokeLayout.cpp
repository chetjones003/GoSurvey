#include "GoSurvey/Document/MtextStrokeLayout.hpp"

#include "GoSurvey/Document/MtextRichSpans.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace mtextstroke {

namespace {

std::u32string Codepoints(const std::string& text) {
  std::u32string out;
  for (std::size_t at = 0; at < text.size();) {
    const std::size_t count = std::min(Utf8Length(static_cast<unsigned char>(text[at])), text.size() - at);
    out += static_cast<char32_t>(Utf8Codepoint(text, at, count));
    at += count;
  }
  return out;
}

}  // namespace

const Shx::Glyph* StrokeGlyph(Shx::Font& font, unsigned code, double& scale) {
  if (const auto* glyph = font.glyph(code)) return glyph;
  if (code < 128) return nullptr;
  auto* fallback = Shx::Resolve("simplex.shx");
  if (!fallback || fallback == &font) return nullptr;
  const auto* glyph = fallback->glyph(code);
  if (glyph) scale *= font.capHeight() / fallback->capHeight();
  return glyph;
}

size_t Utf8Length(unsigned char first) {
  if ((first & 0xE0) == 0xC0) return 2;
  if ((first & 0xF0) == 0xE0) return 3;
  if ((first & 0xF8) == 0xF0) return 4;
  return 1;
}

unsigned Utf8Codepoint(const std::string& text, size_t at, size_t count) {
  const auto byte = [&](size_t i) { return static_cast<unsigned char>(text[at + i]); };
  if (count == 1) return byte(0);
  if (count == 2) return ((byte(0) & 0x1Fu) << 6) | (byte(1) & 0x3Fu);
  if (count == 3) return ((byte(0) & 0x0Fu) << 12) | ((byte(1) & 0x3Fu) << 6) | (byte(2) & 0x3Fu);
  return ((byte(0) & 0x07u) << 18) | ((byte(1) & 0x3Fu) << 12) | ((byte(2) & 0x3Fu) << 6) | (byte(3) & 0x3Fu);
}

StrokeLayout LayoutStrokeMtext(Shx::Font& font, double height, const std::string& wire, double boxWidth, int attach,
                               double objectObliqueDeg, const FallbackAdvance& fallback, double baselineSpacing) {
  std::vector<MtextRichSpan> spans;
  MtextRichBuildSpans(wire, &spans);
  const double unit = height / font.capHeight();
  struct Piece {  // one character, or a whole stack
    unsigned code = 0;
    std::string top, bottom;
    char bar = 0;
    double advance = 0, scale = 1, shift = 0, sx = 1, shear = 0;
    double blank = 0;  // the part of the advance after the ink, which may hang past the box
    int run = -1;
    bool space = false;
  };
  struct Para {
    std::vector<Piece> pieces;
    char align = 0;
    std::string list;
    int listDepth = 0;
  };
  std::vector<Para> paras(1);
  const auto glyphWidth = [&](char32_t code, double scale) {
    double glyphScale = unit * scale;
    if (const auto* glyph = StrokeGlyph(font, code, glyphScale)) return glyph->advance * glyphScale;
    return fallback(code, height * scale);
  };
  const auto stackWidth = [&](const std::string& s, double scale) {
    double w = 0;
    for (const char32_t c : Codepoints(s)) w += glyphWidth(c, scale);
    return w;
  };
  for (std::size_t r = 0; r < spans.size(); ++r) {
    const MtextRichSpan& span = spans[r];
    std::string text = wire.substr(span.rawBegin, span.rawEnd - span.rawBegin);
    if (span.caps) MtextRichApplyCapsAscii(&text);
    if (paras.back().pieces.empty()) {
      paras.back().align = span.paraAlign;
      paras.back().list = span.paraList;
      paras.back().listDepth = span.paraListDepth;
    }
    const double scale = span.heightFactor * (span.superscript || span.subscript ? 0.7 : 1.0);
    const double shift = span.superscript ? -0.5 * height * span.heightFactor : span.subscript ? 0.25 * height * span.heightFactor : 0.0;
    const double shear = std::tan((objectObliqueDeg + span.obliqueDeg) * 3.14159265358979323846 / 180.0);
    if (span.stack) {
      const std::size_t at = text.find_first_of("/#^");
      Piece p;
      p.top = at == std::string::npos ? text : text.substr(0, at);
      p.bottom = at == std::string::npos ? std::string() : text.substr(at + 1);
      p.bar = at == std::string::npos ? 0 : text[at];
      p.scale = span.heightFactor;  // the run's own height, as AutoCAD: a smaller fraction says so with \\H
      p.advance = std::max(stackWidth(p.top, p.scale), stackWidth(p.bottom, p.scale)) * span.widthFactor + height * 0.1;
      p.sx = span.widthFactor;
      p.run = static_cast<int>(r);
      paras.back().pieces.push_back(p);
      continue;
    }
    for (const char32_t c : Codepoints(text)) {
      if (c == '\n') {
        paras.emplace_back();
        continue;
      }
      Piece p;
      p.code = c == '\t' ? ' ' : c;
      p.space = c == ' ' || c == '\t';
      p.scale = scale;
      p.shift = shift;
      p.sx = span.widthFactor;
      p.shear = shear;
      p.run = static_cast<int>(r);
      p.advance = glyphWidth(p.code, scale) * span.widthFactor * span.tracking * (c == '\t' ? 4 : 1);
      double glyphScale = unit * scale;
      if (const auto* glyph = StrokeGlyph(font, p.code, glyphScale); glyph && !glyph->strokes.empty()) {
        double ink = 0;
        for (const auto& stroke : glyph->strokes)
          for (const auto& at : stroke) ink = std::max(ink, static_cast<double>(at.x));
        p.blank = std::max(0.0, p.advance - ink * glyphScale * span.widthFactor);
      }
      paras.back().pieces.push_back(p);
    }
  }

  StrokeLayout out;
  const double pitch = height * baselineSpacing;
  const int column = (std::clamp(attach, 1, 9) - 1) % 3;
  double baseline = height;
  bool firstLine = true;
  std::vector<std::pair<std::string, int>> numbering;
  for (const Para& para : paras) {
    numbering.resize(para.list.empty() ? 0 : para.listDepth + 1);
    int number = 0;
    if (!numbering.empty()) {
      auto& [kind, count] = numbering.back();
      if (kind != para.list) { kind = para.list; count = 0; }
      number = ++count;
    }
    const double listOffset = height * (1.0 + 3.0 * para.listDepth);  // AutoCAD's own: the marker at 1, the text at 4
    const double indent = para.list.empty() ? 0.0 : listOffset + height * 3.0;
    // Words: runs of non-space pieces with the spaces after them.
    struct Word { std::size_t begin, end; double width, trailing; };
    std::vector<Word> words;
    for (std::size_t i = 0; i < para.pieces.size();) {
      Word w{i, i, 0, 0};
      while (w.end < para.pieces.size() && !para.pieces[w.end].space) w.width += para.pieces[w.end++].advance;
      std::size_t next = w.end;
      while (next < para.pieces.size() && para.pieces[next].space) w.trailing += para.pieces[next++].advance;
      words.push_back(w);
      i = next;
    }
    if (words.empty()) words.push_back(Word{0, 0, 0, 0});
    std::vector<std::pair<std::size_t, std::size_t>> lines;  // word ranges
    for (std::size_t w = 0; w < words.size();) {
      std::size_t end = w;
      double width = 0;
      while (end < words.size()) {
        const double add = (end > w ? words[end - 1].trailing : 0) + words[end].width;
        const double blank = words[end].end > words[end].begin ? para.pieces[words[end].end - 1].blank : 0.0;
        if (end > w && boxWidth > 0 && indent + width + add - blank > boxWidth + 1.0e-6 * height) break;
        width += add;
        ++end;
      }
      lines.emplace_back(w, end);
      w = end;
    }
    char align = para.align;
    if (align == 0) align = column == 1 ? 'c' : column == 2 ? 'r' : 'l';
    for (std::size_t li = 0; li < lines.size(); ++li) {
      if (!firstLine) baseline += pitch;
      firstLine = false;
      const auto [wb, we] = lines[li];
      double width = 0;
      std::size_t gaps = 0, glyphs = 0;
      for (std::size_t w = wb; w < we; ++w) {
        width += words[w].width + (w + 1 < we ? words[w].trailing : 0);
        gaps += w + 1 < we ? 1 : 0;
        glyphs += words[w].end - words[w].begin;
      }
      const double room = boxWidth > 0 ? boxWidth - indent - width : 0;
      const bool last = li + 1 == lines.size();
      double x = indent, wordGap = 0, charGap = 0;
      if (align == 'c') x += room * 0.5;
      else if (align == 'r') x += room;
      else if (align == 'j' && !last && gaps > 0 && room > 0) wordGap = room / gaps;
      else if (align == 'd' && glyphs > 1 && room > 0) charGap = room / static_cast<double>(glyphs - 1);
      if (li == 0 && !para.list.empty()) {  // the bullet or number, in the indent
        if (para.list == "bullet") {
          const double r = height * 0.15, cx = listOffset + height * 0.5, cy = baseline - height * 0.45;
          for (int k = 0; k < 8; ++k)
            out.bars.push_back(StrokeBar{cx + r * std::cos(k * 0.785398), cy + r * std::sin(k * 0.785398),
                                  cx + r * std::cos((k + 1) * 0.785398), cy + r * std::sin((k + 1) * 0.785398)});
        } else {
          std::string label = para.list == "number" ? std::to_string(number)
                              : std::string(1, static_cast<char>((para.list == "lower" ? 'a' : 'A') + (number - 1) % 26));
          label += '.';
          double lx = listOffset;
          for (unsigned char c : label)
            if (const auto* g = font.glyph(c)) {
              out.items.push_back(StrokeItem{c, lx, baseline, unit, unit, 0, -1});
              lx += g->advance * unit;
            }
        }
      }
      for (std::size_t w = wb; w < we; ++w) {
        const std::size_t stop = w + 1 < we ? words[w + 1].begin : words[w].end;
        for (std::size_t i = words[w].begin; i < stop; ++i) {
          const Piece& p = para.pieces[i];
          if (!p.top.empty() || !p.bottom.empty()) {  // a stack: top over bottom, around the line's middle
            const double mid = baseline - height * 0.5, h = height * p.scale;
            const double topWidth = stackWidth(p.top, p.scale) * p.sx, bottomWidth = stackWidth(p.bottom, p.scale) * p.sx;
            double tx = x + (p.advance - topWidth) * 0.5, bx = x + (p.advance - bottomWidth) * 0.5;
            for (const char32_t c : Codepoints(p.top)) {
              out.items.push_back(StrokeItem{c, tx, mid - h * 0.25, unit * p.scale * p.sx, unit * p.scale, 0, p.run});
              tx += glyphWidth(c, p.scale) * p.sx;
            }
            for (const char32_t c : Codepoints(p.bottom)) {
              out.items.push_back(StrokeItem{c, bx, mid + h * 1.15, unit * p.scale * p.sx, unit * p.scale, 0, p.run});
              bx += glyphWidth(c, p.scale) * p.sx;
            }
            if (p.bar == '/') out.bars.push_back(StrokeBar{x, mid, x + p.advance - height * 0.1, mid});
            if (p.bar == '#')
              out.bars.push_back(StrokeBar{x, mid + h * 1.15, x + p.advance - height * 0.1, mid - h * 0.85});
          } else if (!p.space) {
            out.items.push_back(StrokeItem{p.code, x, baseline + p.shift, unit * p.scale * p.sx, unit * p.scale, p.shear, p.run});
          }
          const double advance = p.advance + (p.space ? wordGap / std::max<std::size_t>(1, stop - words[w].end) : 0) +
                                 (p.space ? 0 : charGap);
          out.decos.push_back(StrokeDeco{x, x + advance, baseline, p.run});
          x += advance;
        }
      }
    }
  }
  out.height = baseline;
  return out;
}

}  // namespace mtextstroke

#include "AcadMtextCodes.hpp"

#include "DxfColors.hpp"
#include "GoSurvey/Document/MtextRichSpans.hpp"

#include <cctype>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

/// End (one past ">%") of the field that starts at \p begin ("%<"), allowing nested fields; npos when
/// the field is not closed.
std::size_t FieldEnd(const std::string& s, std::size_t begin) {
  int depth = 0;
  for (std::size_t i = begin; i + 1 < s.size(); ++i) {
    if (s[i] == '%' && s[i + 1] == '<') { ++depth; ++i; }
    else if (s[i] == '>' && s[i + 1] == '%') { if (--depth == 0) return i + 2; ++i; }
  }
  return std::string::npos;
}

/// Value of the \p count hex digits at \p begin, or -1.
long HexValue(const std::string& s, std::size_t begin, std::size_t count) {
  if (begin + count > s.size()) return -1;
  long value = 0;
  for (std::size_t i = begin; i < begin + count; ++i) {
    const int c = std::tolower(static_cast<unsigned char>(s[i]));
    if (!std::isxdigit(c)) return -1;
    value = value * 16 + (std::isdigit(c) ? c - '0' : c - 'a' + 10);
  }
  return value;
}

void AppendUtf8(std::string* out, unsigned long cp) {
  if (cp < 0x80) { out->push_back(static_cast<char>(cp)); return; }
  if (cp < 0x800) {
    out->push_back(static_cast<char>(0xC0 | (cp >> 6)));
  } else {
    if (cp < 0x10000) {
      out->push_back(static_cast<char>(0xE0 | (cp >> 12)));
    } else {
      out->push_back(static_cast<char>(0xF0 | (cp >> 18)));
      out->push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
    }
    out->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
  }
  out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
}

}  // namespace

// Convert AutoCAD TEXT/MTEXT "%%" control codes to plain text: %%d→°, %%p→±, %%c→Ø,
// %%%→%, and underline/overline/strike toggles (%%u %%o %%k) are dropped. %%nnn → ASCII char.
std::string AcadTextPercentCodesToPlain(const std::string& in) {
  std::string out;
  out.reserve(in.size());
  for (size_t i = 0; i < in.size();) {
    if (in[i] == '%' && i + 2 < in.size() && in[i + 1] == '%') {
      const char code = static_cast<char>(std::tolower(static_cast<unsigned char>(in[i + 2])));
      switch (code) {
        case 'd': out += "\xC2\xB0"; i += 3; continue;  // degree °
        case 'p': out += "\xC2\xB1"; i += 3; continue;  // plus/minus ±
        case 'c': out += "\xC3\x98"; i += 3; continue;  // diameter Ø
        case '%': out += "%";        i += 3; continue;
        case 'u': case 'o': case 'k': i += 3; continue; // underline/overline/strike toggles
        default: break;
      }
      // %%nnn numeric ASCII code (up to 3 digits)
      if (std::isdigit(static_cast<unsigned char>(in[i + 2]))) {
        int val = 0, n = 0;
        size_t k = i + 2;
        while (k < in.size() && n < 3 && std::isdigit(static_cast<unsigned char>(in[k]))) {
          val = val * 10 + (in[k] - '0');
          ++k;
          ++n;
        }
        if (val > 0 && val < 256)
          out.push_back(static_cast<char>(val));
        i = k;
        continue;
      }
    }
    out.push_back(in[i]);
    ++i;
  }
  return out;
}

std::string AcadMtextToRichWire(const std::string& in, double objectHeight) {
  struct State {
    std::string font;
    bool b = false, i = false, u = false, o = false, k = false;
    bool hasColor = false;
    uint32_t color = 0;
    double h = 1, w = 1, q = 0, t = 1;
    bool operator!=(const State& x) const {
      return font != x.font || b != x.b || i != x.i || u != x.u || o != x.o || k != x.k || hasColor != x.hasColor ||
             color != x.color || h != x.h || w != x.w || q != x.q || t != x.t;
    }
  };
  const auto number = [](double v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%g", v);
    return std::string(buf);
  };
  State cur;
  std::vector<State> scope;
  std::string out;
  bool haveOpen = false;
  State open;
  std::size_t paraStart = 0;
  bool paraTagged = false;
  bool atParagraphStart = true;
  int listDepth = 0;
  auto closeTags = [&]() {
    if (!haveOpen) return;
    if (open.k) out += "[[/s]]";
    if (open.o) out += "[[/o]]";
    if (open.u) out += "[[/u]]";
    if (open.i) out += "[[/i]]";
    if (open.b) out += "[[/b]]";
    if (open.hasColor) out += "[[/color]]";
    if (!open.font.empty()) out += "[[/font]]";
    if (open.t != 1) out += "[[/t]]";
    if (open.q != 0) out += "[[/q]]";
    if (open.w != 1) out += "[[/w]]";
    if (open.h != 1) out += "[[/h]]";
    haveOpen = false;
  };
  auto openTags = [&]() {
    if (haveOpen) return;
    if (cur.h != 1) out += "[[h:" + number(cur.h) + "]]";
    if (cur.w != 1) out += "[[w:" + number(cur.w) + "]]";
    if (cur.q != 0) out += "[[q:" + number(cur.q) + "]]";
    if (cur.t != 1) out += "[[t:" + number(cur.t) + "]]";
    if (!cur.font.empty()) out += "[[font:" + cur.font + "]]";
    if (cur.hasColor) {
      char buf[20];
      std::snprintf(buf, sizeof(buf), "[[color:%06X]]", static_cast<unsigned>(cur.color & 0xFFFFFFu));
      out += buf;
    }
    if (cur.b) out += "[[b]]";
    if (cur.i) out += "[[i]]";
    if (cur.u) out += "[[u]]";
    if (cur.o) out += "[[o]]";
    if (cur.k) out += "[[s]]";
    open = cur;
    haveOpen = true;
  };
  auto sync = [&]() {
    if (haveOpen && open != cur) closeTags();
    openTags();
  };
  auto emit = [&](char ch) {
    sync();
    out.push_back(ch);
    if (ch == '\n') {
      closeTags();  // a paragraph's tags start fresh after its line break
      paraStart = out.size();
      paraTagged = false;
      atParagraphStart = true;
    } else atParagraphStart = false;
  };
  // The value of a code ending in ';' starting at \p k, and where it ends.
  const auto codeValue = [&](std::size_t k, std::size_t* end) {
    std::string v;
    while (k < in.size() && in[k] != ';') v.push_back(in[k++]);
    *end = k < in.size() ? k + 1 : k;
    return v;
  };
  const auto factor = [](const std::string& v, double current, double object, bool* ok) {
    const bool relative = !v.empty() && (v.back() == 'x' || v.back() == 'X');
    char* stop = nullptr;
    const std::string digits = relative ? v.substr(0, v.size() - 1) : v;
    const double value = std::strtod(digits.c_str(), &stop);
    *ok = stop != digits.c_str() && value > 0 && value < 1e6;
    if (!*ok) return current;
    if (relative) return current * value;
    return object > 0 ? value / object : current;
  };

  for (std::size_t i = 0; i < in.size();) {
    const char c = in[i];
    // AutoCAD stores list items as paragraph indentation followed by a marker and tab.
    // Convert that presentation into the editor's semantic list tag and omit the marker.
    if (atParagraphStart && i < in.size()) {
      std::size_t markerEnd = i;
      std::string listKind;
      const auto tabLength = [&](std::size_t position) -> std::size_t {
        if (in.compare(position, 2, "^I") == 0) return 2;
        if (position < in.size() && in[position] == '\t') return 1;
        return 0;
      };
      const auto marker = [&](std::size_t size, const char* kind) {
        const auto tab = tabLength(i + size);
        if (!tab) return;
        listKind = kind;
        markerEnd = i + size + tab;
      };
      if (in.compare(i, 7, "\\U+2022") == 0) marker(7, "bullet");
      else if (in.compare(i, 3, "\xE2\x80\xA2") == 0) marker(3, "bullet");
      else if (in[i] == '*') marker(1, "bullet");
      else {
        std::size_t p = i;
        while (p < in.size() && in[p] >= '0' && in[p] <= '9') ++p;
        if (p > i && p < in.size() && in[p] == '.') marker(p - i + 1, "number");
        else if (i + 1 < in.size() && in[i + 1] == '.') {
          if (in[i] >= 'a' && in[i] <= 'z') marker(2, "lower");
          if (in[i] >= 'A' && in[i] <= 'Z') marker(2, "upper");
        }
      }
      if (!listKind.empty()) {
        out += "[[li:" + listKind + ":" + std::to_string(listDepth) + "]]";
        i = markerEnd;
        atParagraphStart = false;
        continue;
      }
    }
    if (c == '%' && i + 1 < in.size() && in[i + 1] == '<') {
      const std::size_t end = FieldEnd(in, i);
      if (end != std::string::npos) {  // a field is evaluated later; its own backslash codes stay as they are
        sync();
        out.append(in, i, end - i);
        i = end;
        continue;
      }
    }
    if (c == '\\' && i + 1 < in.size()) {
      const char n = in[i + 1];
      std::size_t end = 0;
      switch (n) {
        // \X splits a dimension's text into the part above its line and the part below; shown as a line break.
        case 'P': case 'n': case 'X': emit('\n'); listDepth = 0; i += 2; continue;
        case '~': emit(' ');  i += 2; continue;
        case '\\': emit('\\'); i += 2; continue;
        case '{': emit('{'); i += 2; continue;
        case '}': emit('}'); i += 2; continue;
        case 'L': cur.u = true;  i += 2; continue;
        case 'l': cur.u = false; i += 2; continue;
        case 'O': cur.o = true;  i += 2; continue;
        case 'o': cur.o = false; i += 2; continue;
        case 'K': cur.k = true;  i += 2; continue;
        case 'k': cur.k = false; i += 2; continue;
        case 'f': case 'F': {
          // \f FontName | b0/1 | i0/1 | c.. | p.. ;  — set current font + bold/italic.
          std::size_t k = i + 2;
          std::string name;
          while (k < in.size() && in[k] != '|' && in[k] != ';') name.push_back(in[k++]);
          while (k < in.size() && in[k] != ';') {
            if (in[k] == '|' && k + 1 < in.size()) {
              const char f = in[k + 1];
              if (f == 'b') cur.b = (k + 2 < in.size() && in[k + 2] != '0');
              else if (f == 'i') cur.i = (k + 2 < in.size() && in[k + 2] != '0');
            }
            ++k;
          }
          if (!name.empty()) cur.font = name;
          i = (k < in.size()) ? k + 1 : k;  // skip ';'
          continue;
        }
        case 'H': case 'W': case 'Q': case 'T': {
          const std::string v = codeValue(i + 2, &end);
          bool ok = false;
          if (n == 'H') cur.h = factor(v, cur.h, objectHeight, &ok);
          if (n == 'W') cur.w = factor(v, cur.w, 1.0, &ok);
          if (n == 'T') cur.t = factor(v, cur.t, 1.0, &ok);
          if (n == 'Q') {
            char* stop = nullptr;
            const double deg = std::strtod(v.c_str(), &stop);
            if (stop != v.c_str() && deg > -85 && deg < 85) cur.q = deg;
          }
          i = end;
          continue;
        }
        case 'C': {  // an index colour
          const int aci = std::atoi(codeValue(i + 2, &end).c_str());
          cur.hasColor = aci >= 1 && aci <= 255;
          if (cur.hasColor) cur.color = DxfRgbPackedFromAci(aci);
          i = end;
          continue;
        }
        case 'c': {  // AutoCAD MTEXT true colour: 24-bit BGR integer (R | G<<8 | B<<16)
          const std::string v = codeValue(i + 2, &end);
          char* stop = nullptr;
          const long bgr = std::strtol(v.c_str(), &stop, 10);
          if (stop != v.c_str() && bgr >= 0 && bgr <= 0xFFFFFFL) {
            const uint32_t u = static_cast<uint32_t>(bgr);
            cur.hasColor = true;
            cur.color = ((u & 0xFFu) << 16) | (u & 0xFF00u) | ((u >> 16) & 0xFFu);
          }
          i = end;
          continue;
        }
        case 'p': {  // paragraph alignment and AutoCAD's list indentation
          const std::string v = codeValue(i + 2, &end);
          const std::size_t q = v.find('q');
          if (q != std::string::npos && q + 1 < v.size() && !paraTagged) {
            const char a = v[q + 1];
            if (a == 'l' || a == 'c' || a == 'r' || a == 'j' || a == 'd') {
              out.insert(paraStart, std::string("[[pa:") + a + "]]");
              paraTagged = true;
            }
          }
          listDepth = 0;
          const std::size_t indent = v.find('i');
          if (indent != std::string::npos && indent + 1 < v.size()) {
            char* stop = nullptr;
            const long amount = std::strtol(v.c_str() + indent + 1, &stop, 10);
            if (stop != v.c_str() + indent + 1 && amount < 0)
              listDepth = std::clamp(static_cast<int>((-amount / 3) - 1), 0, 8);
          }
          i = end;
          continue;
        }
        case 'S': {
          // \S top^bottom;  \S top/bottom;  \S top#bottom;  — a stack. "top^" is a superscript, "^bottom" a subscript.
          std::size_t k = i + 2;
          std::string top, bottom;
          char bar = 0;
          while (k < in.size() && in[k] != ';') {
            if (in[k] == '\\' && k + 1 < in.size() && in[k + 1] != ';') { (bar ? bottom : top).push_back(in[k + 1]); k += 2; continue; }
            if (!bar && (in[k] == '^' || in[k] == '/' || in[k] == '#')) bar = in[k];
            else (bar ? bottom : top).push_back(in[k]);
            ++k;
          }
          i = (k < in.size()) ? k + 1 : k;
          sync();
          if (bar == '^' && bottom.empty()) out += "[[sup]]" + top + "[[/sup]]";
          else if (bar == '^' && top.empty()) out += "[[sub]]" + bottom + "[[/sub]]";
          else if (bar) out += "[[stack]]" + top + bar + bottom + "[[/stack]]";
          else out += top;
          continue;
        }
        case 'A': {
          codeValue(i + 2, &end);
          i = end;
          continue;
        }
        case 'U':  // \U+XXXX: a Unicode character
          if (i + 2 < in.size() && in[i + 2] == '+') {
            if (long cp = HexValue(in, i + 3, 4); cp >= 0) {
              i += 7;
              if (cp >= 0xD800 && cp <= 0xDBFF) {
                const long low = in.compare(i, 3, "\\U+") == 0 ? HexValue(in, i + 3, 4) : -1;
                if (low >= 0xDC00 && low <= 0xDFFF) {
                  cp = 0x10000 + (cp - 0xD800) * 0x400 + (low - 0xDC00);
                  i += 7;
                } else {
                  cp = 0xFFFD;
                }
              } else if (cp == 0 || (cp >= 0xDC00 && cp <= 0xDFFF)) {
                cp = 0xFFFD;
              }
              sync();
              AppendUtf8(&out, static_cast<unsigned long>(cp));
              continue;
            }
          }
          emit(n); i += 2; continue;
        case 'M':  // \M+nXXXX: a double-byte character in a legacy code page, not representable here
          if (i + 2 < in.size() && in[i + 2] == '+' && HexValue(in, i + 4, 4) >= 0) {
            emit('?');
            i += 8;
            continue;
          }
          emit(n); i += 2; continue;
        default: emit(n); i += 2; continue;
      }
    }
    if (c == '{') { scope.push_back(cur); ++i; continue; }
    if (c == '}') { if (!scope.empty()) { cur = scope.back(); scope.pop_back(); } ++i; continue; }
    if (c == '%' && i + 2 < in.size() && in[i + 1] == '%') {
      const char code = static_cast<char>(std::tolower(static_cast<unsigned char>(in[i + 2])));
      if (code == 'u') { cur.u = !cur.u; i += 3; continue; }
      if (code == 'o') { cur.o = !cur.o; i += 3; continue; }
      if (code == 'k') { cur.k = !cur.k; i += 3; continue; }
      if (code == 'd') { sync(); out += "\xC2\xB0"; i += 3; continue; }
      if (code == 'p') { sync(); out += "\xC2\xB1"; i += 3; continue; }
      if (code == 'c') { sync(); out += "\xC3\x98"; i += 3; continue; }
      if (code == '%') { emit('%'); i += 3; continue; }
    }
    emit(c);
    ++i;
  }
  closeTags();
  return out;
}

std::string AcadMtextWireFromRich(const std::string& wire, const std::string& baseFont, double objectHeight) {
  (void)objectHeight;
  std::vector<MtextRichSpan> spans;
  MtextRichBuildSpans(wire, &spans);
  const auto number = [](double v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%g", v);
    return std::string(buf);
  };
  std::string out;
  bool paragraphStart = true;
  std::vector<std::pair<std::string, int>> numbering;
  for (const MtextRichSpan& span : spans) {
    std::string text = wire.substr(span.rawBegin, span.rawEnd - span.rawBegin);
    if (span.caps) MtextRichApplyCapsAscii(&text);  // AutoCAD has no caps code: the text is written in capitals
    if (paragraphStart) {
      numbering.resize(span.paraList.empty() ? 0 : span.paraListDepth + 1);
      if (span.paraAlign != 0) out += std::string("\\pxq") + span.paraAlign + ";";
      if (!span.paraList.empty()) {  // AutoCAD's list: a hanging indent, the marker and a tab
        auto& [kind, count] = numbering.back();
        if (kind != span.paraList) { kind = span.paraList; count = 0; }
        const int listNumber = ++count;
        const int indent = (span.paraListDepth + 1) * 3;
        out += "\\pxi-" + std::to_string(indent) + ",l" + std::to_string(indent) + ",t" +
               std::to_string(indent) + ";";
        if (span.paraList == "bullet") out += "\\U+2022";
        else if (span.paraList == "number") out += std::to_string(listNumber) + ".";
        else out += std::string(1, static_cast<char>((span.paraList == "lower" ? 'a' : 'A') + (listNumber - 1) % 26)) + ".";
        out += "^I";
      }
    }
    paragraphStart = !text.empty() && text.back() == '\n';
    std::string codes;
    if (!span.font.empty() || span.bold || span.italic)
      codes += "\\f" + (span.font.empty() ? baseFont : span.font) + "|b" + (span.bold ? "1" : "0") + "|i" +
               (span.italic ? "1" : "0") + ";";
    if (span.hasColor) {
      const uint32_t rgb = span.color & 0xFFFFFFu;
      const uint32_t bgr = ((rgb & 0xFFu) << 16) | (rgb & 0xFF00u) | ((rgb >> 16) & 0xFFu);
      codes += "\\c" + std::to_string(bgr) + ";";
    }
    if (span.heightFactor != 1.f) codes += "\\H" + number(span.heightFactor) + "x;";
    if (span.widthFactor != 1.f) codes += "\\W" + number(span.widthFactor) + ";";
    if (span.obliqueDeg != 0.f) codes += "\\Q" + number(span.obliqueDeg) + ";";
    if (span.tracking != 1.f) codes += "\\T" + number(span.tracking) + ";";
    if (span.underline) codes += "\\L";
    if (span.overline) codes += "\\O";
    if (span.strike) codes += "\\K";
    // The text, escaped, with line breaks as \P and fields copied as they are.
    std::string body;
    for (std::size_t i = 0; i < text.size();) {
      const char c = text[i];
      if (c == '%' && i + 1 < text.size() && text[i + 1] == '<') {
        const std::size_t end = FieldEnd(text, i);
        if (end != std::string::npos) {
          body.append(text, i, end - i);
          i = end;
          continue;
        }
      }
      if (c == '\n') body += "\\P";
      else if (c == '\\' || c == '{' || c == '}') { body += '\\'; body += c; }
      else if (span.stack || span.superscript || span.subscript) {
        if (c == ';') body += "\\;";
        else body += c;
      } else if (c != '\r') body += c;
      ++i;
    }
    if (span.stack || span.superscript || span.subscript) {
      std::string trailingBreaks;
      while (body.size() >= 2 && body.compare(body.size() - 2, 2, "\\P") == 0) {
        trailingBreaks += "\\P";
        body.resize(body.size() - 2);
      }
      if (span.stack) {
        const std::size_t at = body.find_first_of("/#^");
        body = "\\S" + (at == std::string::npos ? body + "/" : body) + ";";
      } else if (span.superscript) {
        body = "\\S" + body + "^;";
      } else {
        body = "\\S^" + body + ";";
      }
      body += trailingBreaks;
    }
    if (codes.empty()) out += body;
    else out += "{" + codes + body + "}";
  }
  return out;
}

std::string AcadMtextWireFromPlain(const std::string& plain) {
  std::string wire;
  wire.reserve(plain.size());
  for (std::size_t i = 0; i < plain.size();) {
    const char c = plain[i];
    if (c == '%' && i + 1 < plain.size() && plain[i + 1] == '<') {
      const std::size_t end = FieldEnd(plain, i);
      if (end != std::string::npos) {
        wire.append(plain, i, end - i);
        i = end;
        continue;
      }
    }
    if (c == '\n') wire += "\\P";
    else if (c == '\\' || c == '{' || c == '}') { wire += '\\'; wire += c; }
    else if (c != '\r') wire += c;
    ++i;
  }
  return wire;
}

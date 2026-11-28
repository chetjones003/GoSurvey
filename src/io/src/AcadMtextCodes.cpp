#include "AcadMtextCodes.hpp"

#include <cctype>
#include <cstddef>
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

std::string AcadMtextToRichWire(const std::string& in) {
  struct State { std::string font; bool b = false, i = false, u = false; };
  State cur;
  std::vector<State> scope;
  std::string out;
  bool haveOpen = false;
  State open;
  auto closeTags = [&]() {
    if (!haveOpen) return;
    if (open.u) out += "[[/u]]";
    if (open.i) out += "[[/i]]";
    if (open.b) out += "[[/b]]";
    if (!open.font.empty()) out += "[[/font]]";
    haveOpen = false;
  };
  auto openTags = [&]() {
    if (haveOpen) return;
    if (!cur.font.empty()) out += "[[font:" + cur.font + "]]";
    if (cur.b) out += "[[b]]";
    if (cur.i) out += "[[i]]";
    if (cur.u) out += "[[u]]";
    open = cur;
    haveOpen = true;
  };
  auto sync = [&]() {
    if (haveOpen && (open.font != cur.font || open.b != cur.b || open.i != cur.i || open.u != cur.u))
      closeTags();
    openTags();
  };
  auto emit = [&](char ch) { sync(); out.push_back(ch); };

  for (std::size_t i = 0; i < in.size();) {
    const char c = in[i];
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
      switch (n) {
        case 'P': case 'n': emit('\n'); i += 2; continue;
        case '~': emit(' ');  i += 2; continue;
        case '\\': emit('\\'); i += 2; continue;
        case '{': emit('{'); i += 2; continue;
        case '}': emit('}'); i += 2; continue;
        case 'L': cur.u = true;  i += 2; continue;
        case 'l': cur.u = false; i += 2; continue;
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
        case 'S': {
          // \S top^bottom;  \S top/bottom;  \S top#bottom;  — a stacked fraction, read as top/bottom.
          std::size_t k = i + 2;
          while (k < in.size() && in[k] != ';') {
            const char s = in[k] == '^' || in[k] == '#' ? '/' : in[k];
            if (s == '\\' && k + 1 < in.size() && in[k + 1] != ';') { emit(in[k + 1]); k += 2; continue; }
            emit(s);
            ++k;
          }
          i = (k < in.size()) ? k + 1 : k;
          continue;
        }
        case 'C': case 'c': case 'H': case 'W': case 'Q': case 'T': case 'A': case 'p': {
          i += 2;
          while (i < in.size() && in[i] != ';') ++i;
          if (i < in.size()) ++i;
          continue;
        }
        case 'O': case 'o': case 'K': case 'k': i += 2; continue;  // overline/strike — unsupported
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
      if (code == 'o' || code == 'k') { i += 3; continue; }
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

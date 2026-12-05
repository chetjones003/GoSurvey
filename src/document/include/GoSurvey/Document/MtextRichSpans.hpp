#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

// The MTEXT rich-wire parser (ADR-023), split out of MtextRichFormat so it is **pure** — no UI, no
// fonts — and can be unit-tested and shared. Everything that needs a draw list or font metrics stays in
// MtextRichFormat.cpp / RichTextEdit.cpp.
//
// Wire format (ASCII control tags only; UTF-8 user text between them):
//   [[b]] [[/b]]  [[i]] [[/i]]  [[u]] [[/u]]  [[caps]] [[/caps]]
//   [[color:RRGGBB]] [[/color]]   — 6 hex digits
//   [[font:Family]] [[/font]]
// Issue #1624 adds AutoCAD's other run formats, each a pair:
//   [[o]] overline  [[s]] strikethrough  [[sup]] superscript  [[sub]] subscript  [[stack]]a/b[[/stack]]
//   [[h:F]] height factor of the object's height  [[q:D]] oblique degrees  [[t:F]] tracking  [[w:F]] width factor
// and two paragraph tags, written at the start of a paragraph and lasting to its line break:
//   [[pa:X]] alignment, X one of l c r j d    [[li:X]] list, X one of bullet number lower upper

/// One run of user text, with **where it came from**. \c rawBegin/rawEnd are byte offsets into the wire
/// bounding this span's text; the tags that produced its styling lie outside that range. The WYSIWYG
/// editor needs this to map a caret between two visible characters back to a byte position it can insert
/// at. The run-based draw/measure paths are built on the same parse, so there is exactly one parser.
struct MtextRichSpan {
  size_t rawBegin = 0;
  size_t rawEnd = 0;  ///< one past the last byte
  bool bold = false;
  bool italic = false;
  bool underline = false;
  bool caps = false;   ///< ASCII is upper-cased at draw time; the wire keeps the user's own casing
  bool hasColor = false;
  uint32_t color = 0;  ///< 0xRRGGBB, valid only when \c hasColor
  std::string font;    ///< per-run typeface override; empty = the base font
  bool overline = false;
  bool strike = false;
  bool superscript = false;
  bool subscript = false;
  bool stack = false;          ///< the text is "top/bottom", "top#bottom" or "top^bottom", drawn stacked
  float heightFactor = 1.f;    ///< of the object's text height
  float obliqueDeg = 0.f;
  float tracking = 1.f;        ///< letter spacing factor
  float widthFactor = 1.f;
  char paraAlign = 0;          ///< paragraph alignment: 0 = the object's, or one of l c r j d
  std::string paraList;        ///< paragraph list: empty, bullet, number, lower or upper
  int paraListDepth = 0;       ///< zero-based nesting level
};

namespace mtextspans_detail {

inline bool Starts(const std::string& s, size_t i, const char* tag) {
  const size_t n = std::strlen(tag);
  return i + n <= s.size() && std::memcmp(s.data() + i, tag, n) == 0;
}

/// Try to parse `[[color:RRGGBB]]` at \p i. On success sets \p outEnd past the tag and \p outRgb.
inline bool TryParseColorOpen(const std::string& s, size_t i, size_t* outEnd, uint32_t* outRgb) {
  if (i + 16 > s.size() || !Starts(s, i, "[[color:"))
    return false;
  const size_t hexStart = i + 8;
  if (hexStart + 8 > s.size() || s[hexStart + 6] != ']' || s[hexStart + 7] != ']')
    return false;
  uint32_t rgb = 0;
  for (int k = 0; k < 6; ++k) {
    const char c = s[hexStart + static_cast<size_t>(k)];
    uint32_t nibble;
    if (c >= '0' && c <= '9')      nibble = static_cast<uint32_t>(c - '0');
    else if (c >= 'a' && c <= 'f') nibble = static_cast<uint32_t>(c - 'a' + 10);
    else if (c >= 'A' && c <= 'F') nibble = static_cast<uint32_t>(c - 'A' + 10);
    else return false;
    rgb = (rgb << 4) | nibble;
  }
  *outEnd = hexStart + 8;
  *outRgb = rgb;
  return true;
}

/// Nesting depth of each toggle, plus the colour/font stacks (innermost wins).
struct StyleDepth {
  int b = 0, i = 0, u = 0, c = 0, o = 0, s = 0, sup = 0, sub = 0, stack = 0;
  std::vector<uint32_t> colorStack;
  std::vector<std::string> fontStack;
  std::vector<float> hStack, qStack, tStack, wStack;
  char paraAlign = 0;
  std::string paraList;
  int paraListDepth = 0;
};

/// `[[<name>:<number>]]` at \p i: the number, and \p outEnd past the tag.
inline bool TryParseNumberTag(const std::string& s, size_t i, const char* name, size_t* outEnd, float* out) {
  const std::string open = std::string("[[") + name + ":";
  if (!Starts(s, i, open.c_str()))
    return false;
  const size_t start = i + open.size(), close = s.find("]]", start);
  if (close == std::string::npos || close == start || close - start > 24)
    return false;
  const std::string number = s.substr(start, close - start);
  char* end = nullptr;
  const double v = std::strtod(number.c_str(), &end);
  if (end != number.c_str() + number.size() || !(v == v) || v > 1e6 || v < -1e6)
    return false;
  *out = static_cast<float>(v);
  *outEnd = close + 2;
  return true;
}

/// `[[<name>:<word>]]` at \p i, the word one of \p words.
inline bool TryParseWordTag(const std::string& s, size_t i, const char* name, std::initializer_list<const char*> words,
                            size_t* outEnd, std::string* out) {
  const std::string open = std::string("[[") + name + ":";
  if (!Starts(s, i, open.c_str()))
    return false;
  const size_t start = i + open.size(), close = s.find("]]", start);
  if (close == std::string::npos)
    return false;
  const std::string word = s.substr(start, close - start);
  for (const char* w : words)
    if (word == w) {
      *out = word;
      *outEnd = close + 2;
      return true;
    }
  return false;
}

}  // namespace mtextspans_detail

/// Upper-case ASCII in place (what a `[[caps]]` run displays as). Non-ASCII bytes are left alone.
inline void MtextRichApplyCapsAscii(std::string* t) {
  for (char& ch : *t)
    if (ch >= 'a' && ch <= 'z')
      ch = static_cast<char>(ch - 'a' + 'A');
}

/// Parse \p wire into text spans carrying their byte ranges and resolved styling. Unrecognised or
/// unterminated `[[…]]` sequences are treated as literal text (never dropped), so the spans' ranges
/// cover every byte of user text with no gaps and no overlap.
inline void MtextRichBuildSpans(const std::string& wire, std::vector<MtextRichSpan>* out) {
  using namespace mtextspans_detail;
  out->clear();
  StyleDepth st;
  size_t accBegin = 0;  // byte offset where the span being accumulated started
  size_t accLen = 0;    // its length so far (bytes are contiguous between flushes)
  auto flush = [&]() {
    if (accLen == 0)
      return;
    MtextRichSpan s;
    s.rawBegin = accBegin;
    s.rawEnd = accBegin + accLen;
    s.bold = st.b > 0;
    s.italic = st.i > 0;
    s.underline = st.u > 0;
    s.caps = st.c > 0;
    if (!st.colorStack.empty()) {
      s.hasColor = true;
      s.color = st.colorStack.back();
    }
    if (!st.fontStack.empty())
      s.font = st.fontStack.back();
    s.overline = st.o > 0;
    s.strike = st.s > 0;
    s.superscript = st.sup > 0;
    s.subscript = st.sub > 0;
    s.stack = st.stack > 0;
    if (!st.hStack.empty()) s.heightFactor = st.hStack.back();
    if (!st.qStack.empty()) s.obliqueDeg = st.qStack.back();
    if (!st.tStack.empty()) s.tracking = st.tStack.back();
    if (!st.wStack.empty()) s.widthFactor = st.wStack.back();
    s.paraAlign = st.paraAlign;
    s.paraList = st.paraList;
    s.paraListDepth = st.paraListDepth;
    out->push_back(std::move(s));
    accLen = 0;
  };
  auto take = [&](size_t at) {
    if (accLen == 0)
      accBegin = at;
    ++accLen;
  };

  for (size_t i = 0; i < wire.size();) {
    if (wire[i] == '[' && i + 1 < wire.size() && wire[i + 1] == '[') {
      bool hit = false;
      if (Starts(wire, i, "[[b]]"))          { flush(); ++st.b; i += 5; hit = true; }
      else if (Starts(wire, i, "[[/b]]"))    { flush(); st.b = std::max(0, st.b - 1); i += 6; hit = true; }
      else if (Starts(wire, i, "[[i]]"))     { flush(); ++st.i; i += 5; hit = true; }
      else if (Starts(wire, i, "[[/i]]"))    { flush(); st.i = std::max(0, st.i - 1); i += 6; hit = true; }
      else if (Starts(wire, i, "[[u]]"))     { flush(); ++st.u; i += 5; hit = true; }
      else if (Starts(wire, i, "[[/u]]"))    { flush(); st.u = std::max(0, st.u - 1); i += 6; hit = true; }
      else if (Starts(wire, i, "[[caps]]"))  { flush(); ++st.c; i += 8; hit = true; }
      else if (Starts(wire, i, "[[o]]"))     { flush(); ++st.o; i += 5; hit = true; }
      else if (Starts(wire, i, "[[/o]]"))    { flush(); st.o = std::max(0, st.o - 1); i += 6; hit = true; }
      else if (Starts(wire, i, "[[s]]"))     { flush(); ++st.s; i += 5; hit = true; }
      else if (Starts(wire, i, "[[/s]]"))    { flush(); st.s = std::max(0, st.s - 1); i += 6; hit = true; }
      else if (Starts(wire, i, "[[sup]]"))   { flush(); ++st.sup; i += 7; hit = true; }
      else if (Starts(wire, i, "[[/sup]]"))  { flush(); st.sup = std::max(0, st.sup - 1); i += 8; hit = true; }
      else if (Starts(wire, i, "[[sub]]"))   { flush(); ++st.sub; i += 7; hit = true; }
      else if (Starts(wire, i, "[[/sub]]"))  { flush(); st.sub = std::max(0, st.sub - 1); i += 8; hit = true; }
      else if (Starts(wire, i, "[[stack]]")) { flush(); ++st.stack; i += 9; hit = true; }
      else if (Starts(wire, i, "[[/stack]]")) { flush(); st.stack = std::max(0, st.stack - 1); i += 10; hit = true; }
      else if (Starts(wire, i, "[[/h]]"))    { flush(); if (!st.hStack.empty()) st.hStack.pop_back(); i += 6; hit = true; }
      else if (Starts(wire, i, "[[/q]]"))    { flush(); if (!st.qStack.empty()) st.qStack.pop_back(); i += 6; hit = true; }
      else if (Starts(wire, i, "[[/t]]"))    { flush(); if (!st.tStack.empty()) st.tStack.pop_back(); i += 6; hit = true; }
      else if (Starts(wire, i, "[[/w]]"))    { flush(); if (!st.wStack.empty()) st.wStack.pop_back(); i += 6; hit = true; }
      else if (Starts(wire, i, "[[/caps]]")) { flush(); st.c = std::max(0, st.c - 1); i += 9; hit = true; }
      else if (Starts(wire, i, "[[/color]]")) {
        flush();
        if (!st.colorStack.empty())
          st.colorStack.pop_back();
        i += 10;
        hit = true;
      } else if (Starts(wire, i, "[[/font]]")) {
        flush();
        if (!st.fontStack.empty())
          st.fontStack.pop_back();
        i += 9;
        hit = true;
      } else if (Starts(wire, i, "[[font:")) {
        const size_t nameStart = i + 7;
        const size_t close = wire.find("]]", nameStart);
        if (close != std::string::npos) {
          flush();
          st.fontStack.push_back(wire.substr(nameStart, close - nameStart));
          i = close + 2;
          hit = true;
        }
      } else {
        size_t afterTag = 0;
        uint32_t rgb = 0;
        float number = 0.f;
        std::string word;
        if (TryParseColorOpen(wire, i, &afterTag, &rgb)) {
          flush();
          st.colorStack.push_back(rgb);
          i = afterTag;
          hit = true;
        } else if (TryParseNumberTag(wire, i, "h", &afterTag, &number) && number > 0.f) {
          flush(); st.hStack.push_back(number); i = afterTag; hit = true;
        } else if (TryParseNumberTag(wire, i, "q", &afterTag, &number) && number > -85.f && number < 85.f) {
          flush(); st.qStack.push_back(number); i = afterTag; hit = true;
        } else if (TryParseNumberTag(wire, i, "t", &afterTag, &number) && number > 0.f) {
          flush(); st.tStack.push_back(number); i = afterTag; hit = true;
        } else if (TryParseNumberTag(wire, i, "w", &afterTag, &number) && number > 0.f) {
          flush(); st.wStack.push_back(number); i = afterTag; hit = true;
        } else if (TryParseWordTag(wire, i, "pa", {"l", "c", "r", "j", "d"}, &afterTag, &word)) {
          flush(); st.paraAlign = word[0]; i = afterTag; hit = true;
        } else if (Starts(wire, i, "[[li:")) {
          const size_t start = i + 5, close = wire.find("]]", start);
          if (close != std::string::npos) {
            const std::string value = wire.substr(start, close - start);
            const size_t colon = value.find(':');
            const std::string kind = value.substr(0, colon);
            const std::string depth = colon == std::string::npos ? "0" : value.substr(colon + 1);
            char* end = nullptr;
            const long level = std::strtol(depth.c_str(), &end, 10);
            if ((kind == "bullet" || kind == "number" || kind == "lower" || kind == "upper") &&
                end == depth.c_str() + depth.size() && level >= 0 && level <= 8) {
              flush(); st.paraList = kind; st.paraListDepth = static_cast<int>(level); i = close + 2; hit = true;
            }
          }
        }
      }
      if (!hit) {
        take(i);  // an unrecognised "[[" is literal text, never dropped
        ++i;
      }
    } else if (wire[i] == '\n' && (st.paraAlign != 0 || !st.paraList.empty())) {
      take(i);  // the line break ends its paragraph's alignment and list
      ++i;
      flush();
      st.paraAlign = 0;
      st.paraList.clear();
      st.paraListDepth = 0;
    } else {
      take(i);
      ++i;
    }
  }
  flush();
}

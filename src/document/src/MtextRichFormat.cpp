#include "GoSurvey/Document/MtextRichFormat.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

struct RichRun : MtextRichSpan {
  std::string text;
  bool hasColorOverride = false;
  uint32_t colorOverride = 0; // 0xRRGGBB
};


inline void ApplyCapsAscii(std::string* t) { MtextRichApplyCapsAscii(t); }

void BuildRuns(const std::string& wire, std::vector<RichRun>* outRuns) {
  // One parser (ADR-023): runs are the spans plus their text, so the editor and the draw/measure paths
  // can never disagree about where a tag begins.
  std::vector<MtextRichSpan> spans;
  MtextRichBuildSpans(wire, &spans);
  outRuns->clear();
  outRuns->reserve(spans.size());
  for (const MtextRichSpan& s : spans) {
    RichRun r;
    static_cast<MtextRichSpan&>(r) = s;
    r.text = wire.substr(s.rawBegin, s.rawEnd - s.rawBegin);
    r.hasColorOverride = s.hasColor;
    r.colorOverride = s.color;
    outRuns->push_back(std::move(r));
  }
}


std::string Number(double v) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%g", v);
  return buf;
}

void SerializeRuns(const std::vector<RichRun>& runs, std::string* out) {
  out->clear();
  bool paragraphStart = true;
  for (const RichRun& r : runs) {
    if (paragraphStart) {
      if (r.paraAlign != 0)
        *out += std::string("[[pa:") + r.paraAlign + "]]";
      if (!r.paraList.empty())
        *out += "[[li:" + r.paraList + ":" + std::to_string(r.paraListDepth) + "]]";
    }
    paragraphStart = !r.text.empty() && r.text.back() == 0x0A;  // after a line break
    const bool h = r.heightFactor != 1.f, q = r.obliqueDeg != 0.f, t = r.tracking != 1.f, w = r.widthFactor != 1.f;
    if (h) *out += "[[h:" + Number(r.heightFactor) + "]]";
    if (w) *out += "[[w:" + Number(r.widthFactor) + "]]";
    if (q) *out += "[[q:" + Number(r.obliqueDeg) + "]]";
    if (t) *out += "[[t:" + Number(r.tracking) + "]]";
    if (r.overline) *out += "[[o]]";
    if (r.strike) *out += "[[s]]";
    if (r.superscript) *out += "[[sup]]";
    if (r.subscript) *out += "[[sub]]";
    if (r.stack) *out += "[[stack]]";
    if (!r.font.empty())
      *out += "[[font:" + r.font + "]]";
    if (r.hasColorOverride) {
      char buf[20];
      std::snprintf(buf, sizeof(buf), "[[color:%06X]]", r.colorOverride);
      *out += buf;
    }
    if (r.bold)    *out += "[[b]]";
    if (r.italic)  *out += "[[i]]";
    if (r.underline) *out += "[[u]]";
    if (r.caps)    *out += "[[caps]]";
    *out += r.text;
    if (r.caps)    *out += "[[/caps]]";
    if (r.underline) *out += "[[/u]]";
    if (r.italic)  *out += "[[/i]]";
    if (r.bold)    *out += "[[/b]]";
    if (r.hasColorOverride)
      *out += "[[/color]]";
    if (!r.font.empty())
      *out += "[[/font]]";
    if (r.stack) *out += "[[/stack]]";
    if (r.subscript) *out += "[[/sub]]";
    if (r.superscript) *out += "[[/sup]]";
    if (r.strike) *out += "[[/s]]";
    if (r.overline) *out += "[[/o]]";
    if (t) *out += "[[/t]]";
    if (q) *out += "[[/q]]";
    if (w) *out += "[[/w]]";
    if (h) *out += "[[/h]]";
  }
}

} // namespace

std::string MtextRichNormalize(const std::string& wire) {
  std::vector<RichRun> runs;
  BuildRuns(wire, &runs);
  std::string o;
  SerializeRuns(runs, &o);
  return o;
}

std::string MtextRichUnstack(const std::string& wire) {
  const std::string open = "[[stack]]", close = "[[/stack]]";
  if (wire.find(open) == std::string::npos) return wire;
  std::string out;
  char last = 0;  // the last character shown, looking past tags
  for (std::size_t i = 0; i < wire.size();) {
    if (wire.compare(i, open.size(), open) == 0) {
      if (last >= '0' && last <= '9') out += ' ';
      i += open.size();
    } else if (wire.compare(i, close.size(), close) == 0) {
      i += close.size();
    } else if (const std::size_t end = wire.compare(i, 2, "[[") == 0 ? wire.find("]]", i) : std::string::npos;
               end != std::string::npos) {
      out.append(wire, i, end + 2 - i);
      i = end + 2;
    } else {
      last = wire[i];
      out += wire[i++];
    }
  }
  return out;
}

std::string MtextRichFlattenToPlain(const std::string& wire) {
  std::vector<RichRun> runs;
  BuildRuns(MtextRichUnstack(wire), &runs);
  std::string o;
  for (const RichRun& r : runs) {
    std::string t = r.text;
    if (r.caps)
      ApplyCapsAscii(&t);
    o += t;
  }
  return o;
}

std::string MtextRichColorTag(uint8_t r, uint8_t g, uint8_t b) {
  char buf[20];
  std::snprintf(buf, sizeof(buf), "[[color:%02X%02X%02X]]",
                static_cast<unsigned>(r), static_cast<unsigned>(g), static_cast<unsigned>(b));
  return buf;
}

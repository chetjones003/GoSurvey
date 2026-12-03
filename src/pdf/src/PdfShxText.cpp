#include "PdfShxText.hpp"

#include "GoSurvey/Core/ShxFont.hpp"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdint>
#include <map>
#include <unordered_map>

namespace pdfview {
namespace {

struct GlyphInk {
  std::vector<DimSeg> strokes;
  float left = 0, bottom = 0, right = 0, top = 0;
  float width() const { return right - left; }
  float height() const { return top - bottom; }
};

void AddStroke(GlyphInk& ink, const DimSeg& s) {
  if (ink.strokes.empty()) {
    ink.left = ink.right = s.x0;
    ink.bottom = ink.top = s.y0;
  }
  ink.left = std::min({ink.left, s.x0, s.x1});
  ink.right = std::max({ink.right, s.x0, s.x1});
  ink.bottom = std::min({ink.bottom, s.y0, s.y1});
  ink.top = std::max({ink.top, s.y0, s.y1});
  ink.strokes.push_back(s);
}

struct Template {
  char letter;
  GlyphInk ink;
  float cap;
  float advance;
};

struct GlyphLibrary {
  std::unordered_multimap<size_t, Template> shapes;
  float spacePerCap = 1;
};

GlyphLibrary ReadFont(const std::filesystem::path& path) {
  GlyphLibrary shapes;
  Shx::Font font;
  if (!font.LoadFromFile(path))
    return shapes;
  if (const auto* space = font.glyph(' '))
    shapes.spacePerCap = space->advance / font.capHeight();
  for (unsigned code = 33; code <= 126; ++code) {
    const auto* glyph = font.glyph(code);
    if (!glyph)
      continue;
    GlyphInk ink;
    for (const auto& stroke : glyph->strokes) {
      for (size_t i = 1; i < stroke.size(); ++i) {
        const auto& a = stroke[i - 1];
        const auto& b = stroke[i];
        if (a.x != b.x || a.y != b.y)
          AddStroke(ink, {a.x, a.y, b.x, b.y});
      }
    }
    const size_t count = ink.strokes.size();
    if (count)
      shapes.shapes.emplace(count, Template{static_cast<char>(code), std::move(ink), font.capHeight(), glyph->advance});
  }
  return shapes;
}

// PDF paths may change pen direction or split the strokes in a glyph across path objects.
// Join strokes sharing a plotted vertex before comparing them with the font.
std::vector<GlyphInk> ClusterStrokes(const std::vector<DimSeg>& strokes) {
  std::map<std::pair<float, float>, size_t> vertices;
  std::vector<size_t> parents(strokes.size());
  const auto root = [&](size_t i) {
    while (parents[i] != i) {
      parents[i] = parents[parents[i]];
      i = parents[i];
    }
    return i;
  };
  for (size_t i = 0; i < strokes.size(); ++i) {
    parents[i] = i;
    const auto& s = strokes[i];
    for (const auto& p : {std::pair{s.x0, s.y0}, std::pair{s.x1, s.y1}}) {
      const auto [v, inserted] = vertices.emplace(p, i);
      if (!inserted)
        parents[root(i)] = root(v->second);
    }
  }
  std::vector<GlyphInk> clusters;
  std::unordered_map<size_t, size_t> indices;
  for (size_t i = 0; i < strokes.size(); ++i) {
    const auto [entry, inserted] = indices.emplace(root(i), clusters.size());
    if (inserted)
      clusters.emplace_back();
    AddStroke(clusters[entry->second], strokes[i]);
  }
  return clusters;
}

struct Match {
  char letter = '?';
  float cap = 0;
  float baseline = 0;
  float origin = 0;
  float advance = 0;
};

float ShapeError(const GlyphInk& ink, const GlyphInk& model, float scale) {
  float error = 0;
  // A one-to-one assignment prevents a repeated stroke from hiding a missing one.
  if (ink.strokes.size() > 64)
    return 1;
  uint64_t used = 0;
  for (const auto& s : model.strokes) {
    const float ax = (s.x0 - model.left) * scale, ay = (s.y0 - model.bottom) * scale;
    const float bx = (s.x1 - model.left) * scale, by = (s.y1 - model.bottom) * scale;
    const auto distance = [&](float x, float y, float u, float v) {
      return std::max(std::abs(x - ink.left - u), std::abs(y - ink.bottom - v));
    };
    size_t bestIndex = 0;
    float best = 1e30f;
    for (size_t i = 0; i < ink.strokes.size(); ++i) {
      if (used & (uint64_t{1} << i))
        continue;
      const auto& t = ink.strokes[i];
      const float d = std::min(std::max(distance(t.x0, t.y0, ax, ay), distance(t.x1, t.y1, bx, by)),
                               std::max(distance(t.x1, t.y1, ax, ay), distance(t.x0, t.y0, bx, by)));
      if (d < best) {
        best = d;
        bestIndex = i;
      }
    }
    used |= uint64_t{1} << bestIndex;
    error = std::max(error, best);
  }
  return error;
}

Match ReadGlyph(const GlyphInk& ink, const GlyphLibrary& shapes, float cap = 0, float baseline = 0) {
  Match best;
  bool ambiguous = false;
  bool onlyVerticalStems = true;
  Match capitalI;
  const auto [begin, end] = shapes.shapes.equal_range(ink.strokes.size());
  for (auto it = begin; it != end; ++it) {
    const auto& model = it->second;
    const float extent = std::max(model.ink.width(), model.ink.height());
    const float scale = cap > 0 ? cap / model.cap : std::max(ink.width(), ink.height()) / extent;
    const float candidateCap = model.cap * scale;
    const float candidateBaseline = ink.bottom - model.ink.bottom * scale;
    if (candidateCap < 1 || candidateCap > 144)
      continue;
    const float tolerance = std::max(0.018f * candidateCap, 0.045f);
    if (std::abs(ink.width() - model.ink.width() * scale) > tolerance ||
        std::abs(ink.height() - model.ink.height() * scale) > tolerance ||
        (cap > 0 && std::abs(candidateBaseline - baseline) > tolerance))
      continue;
    const float error = ShapeError(ink, model.ink, scale) / tolerance;
    if (error > 1)
      continue;
    const Match candidate{model.letter, candidateCap, candidateBaseline,
                          ink.left - model.ink.left * scale, model.advance * scale};
    onlyVerticalStems &= model.letter == 'I' || model.letter == 'l' || model.letter == '|';
    if (model.letter == 'I')
      capitalI = candidate;
    if (best.letter == '?') {
      best = candidate;
    } else if (std::toupper(best.letter) != std::toupper(model.letter)) {
      ambiguous = true;
    } else if (model.letter < best.letter) {
      best = candidate;
    }
  }
  // Some single-stroke SHX glyphs for capital I, lowercase l and a pipe
  // are identical. Coordinate headers use the capital form.
  if (ambiguous && onlyVerticalStems && capitalI.letter == 'I')
    return capitalI;
  if (ambiguous)
    best.letter = '?';
  return best;
}

struct Baseline {
  float y, cap;
  size_t anchors = 0;
  std::vector<size_t> glyphs;
};

std::vector<DimText> ReadWithFont(const std::vector<GlyphInk>& clusters, const GlyphLibrary& shapes) {
  std::vector<Baseline> lines;
  std::map<float, std::vector<size_t>> baselineIndex;
  for (const auto& ink : clusters) {
    // Full-height glyphs seed the baseline. Small marks (in particular decimal points)
    // are identified only at the font size and baseline established by their neighbours.
    if (ink.height() < 1 || ink.strokes.size() < 2)
      continue;
    const Match m = ReadGlyph(ink, shapes);
    if (m.letter == '?' || ink.height() < m.cap * 0.8f)
      continue;
    const float tolerance = std::max(m.cap * 0.035f, 0.06f);
    bool found = false;
    for (auto it = baselineIndex.lower_bound(m.baseline - tolerance);
         it != baselineIndex.end() && it->first <= m.baseline + tolerance && !found; ++it) {
      for (size_t index : it->second) {
        auto& line = lines[index];
        if (std::abs(m.cap - line.cap) <= std::max(line.cap * 0.04f, 0.08f)) {
          ++line.anchors;
          found = true;
          break;
        }
      }
    }
    if (!found) {
      baselineIndex[m.baseline].push_back(lines.size());
      lines.push_back({m.baseline, m.cap, 1, {}});
    }
  }
  if (std::none_of(lines.begin(), lines.end(), [](const Baseline& line) { return line.anchors >= 2; }))
    return {};
  std::multimap<float, size_t> glyphsByBottom;
  for (size_t i = 0; i < clusters.size(); ++i)
    glyphsByBottom.emplace(clusters[i].bottom, i);

  std::vector<DimText> runs;
  for (auto& line : lines) {
    if (line.anchors < 2)
      continue;
    for (auto it = glyphsByBottom.lower_bound(line.y - line.cap * 0.4f);
         it != glyphsByBottom.end() && it->first <= line.y + line.cap * 1.45f; ++it) {
      const auto& glyph = clusters[it->second];
      if (glyph.top <= line.y + line.cap * 1.45f && glyph.width() < line.cap * 1.5f)
        line.glyphs.push_back(it->second);
    }
    std::sort(line.glyphs.begin(), line.glyphs.end(), [&](size_t a, size_t b) {
      return clusters[a].left < clusters[b].left;
    });
    DimText run;
    Match previous;
    size_t previousIndex = 0;
    const auto flush = [&] {
      if (!run.text.empty())
        runs.push_back(std::move(run));
      run = {};
    };
    for (size_t i = 0; i < line.glyphs.size(); ++i) {
      size_t index = line.glyphs[i];
      GlyphInk ink = clusters[index];
      // AutoCAD can emit each pen stroke of H, T and the colon as a separate path.
      // In upright SHX text their projections overlap within one glyph.
      while (i + 1 < line.glyphs.size()) {
        const size_t nextIndex = line.glyphs[i + 1];
        const auto& next = clusters[nextIndex];
        if (next.left > ink.right)
          break;
        for (const auto& stroke : next.strokes)
          AddStroke(ink, stroke);
        index = std::min(index, nextIndex);
        ++i;
      }
      const Match match = ReadGlyph(ink, shapes, line.cap, line.y);
      const float gap = ink.left - run.x1;
      const bool knownSpacing = previous.letter != '?' && match.letter != '?';
      const float spacing = match.origin - previous.origin - previous.advance;
      const float tolerance = std::max(line.cap * 0.09f, 0.16f);
      const bool adjoining = knownSpacing && std::abs(spacing) <= tolerance;
      const bool wordSpace = knownSpacing && std::abs(spacing - line.cap * shapes.spacePerCap) <= tolerance;
      if (!run.text.empty() && gap > line.cap * 0.9f && !adjoining && !wordSpace)
        flush();
      if (run.text.empty()) {
        run.x0 = ink.left;
        run.x1 = ink.right;
        run.y0 = line.y;
        run.y1 = line.y + line.cap;
      } else {
        if (wordSpace)
          run.text += ' ';
        // AutoCAD emits glyphs in character order. Reject reversed or reordered
        // numbers even when every individual glyph happens to be symmetric.
        if (index < previousIndex)
          run.confidence = 0;
        if (knownSpacing && !adjoining && !wordSpace)
          run.confidence = 0;
        run.x1 = std::max(run.x1, ink.right);
      }
      previous = match;
      previousIndex = index;
      run.text += match.letter;
      if (match.letter == '?')
        run.confidence = 0;
    }
    flush();
  }
  return runs;
}

} // namespace

ExtractResult ExtractShxStrokes(const std::vector<DimSeg>& segments, const ObjBox& region,
                                const std::filesystem::path& fonts) {
  // Bound work on dense line drawings and malformed pages.
  if (segments.empty() || segments.size() > kMaxShxStrokes)
    return {};
  const auto clusters = ClusterStrokes(segments);
  const auto read = [&](const std::filesystem::path& path) {
    return ExtractCoordinates(ReadWithFont(clusters, ReadFont(path)), region.x0, region.y0, region.x1, region.y1);
  };
  auto best = read(fonts / "romans.shx");
  if (best.status == ExtractStatus::Ok)
    return best;

  std::error_code ec;
  for (auto it = std::filesystem::directory_iterator(fonts, ec);
       !ec && it != std::filesystem::directory_iterator(); it.increment(ec)) {
    if (it->path().extension() != ".shx" || it->path().filename() == "romans.shx")
      continue;
    auto result = read(it->path());
    if (result.status != ExtractStatus::Ok)
      continue;
    if (best.candidates.empty()) {
      best = std::move(result);
    } else if (!result.candidates.empty()) {
      const auto samePoint = [](const CoordCandidate& a, const CoordCandidate& b) {
        return a.northing == b.northing && a.easting == b.easting && a.pointNumber == b.pointNumber &&
               a.elevation == b.elevation && a.description == b.description;
      };
      if (!std::equal(best.candidates.begin(), best.candidates.end(),
                      result.candidates.begin(), result.candidates.end(), samePoint))
        return {}; // Different fonts allow different readings of the same strokes.
    }
  }
  return best;
}

} // namespace pdfview

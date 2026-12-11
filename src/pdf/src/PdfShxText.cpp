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
  bool requireDirected = false;
  bool orientationAmbiguous = false;
};

struct GlyphLibrary {
  std::unordered_multimap<size_t, Template> shapes;
  float spacePerCap = 1;
};

float ShapeError(const GlyphInk& ink, const GlyphInk& model, float scale, bool directed) {
  float error = 0;
  // A one-to-one assignment prevents a repeated stroke from hiding a missing one.
  if (ink.strokes.size() > 64)
    return 1e30f;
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
      float d = std::max(distance(t.x0, t.y0, ax, ay), distance(t.x1, t.y1, bx, by));
      if (!directed)
        d = std::min(d, std::max(distance(t.x1, t.y1, ax, ay), distance(t.x0, t.y0, bx, by)));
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

GlyphInk TransformInk(const GlyphInk& ink, float sx, float sy, bool swapXY) {
  GlyphInk transformed;
  transformed.strokes.reserve(ink.strokes.size());
  for (const auto& s : ink.strokes) {
    const float x0 = swapXY ? s.y0 : s.x0, y0 = swapXY ? s.x0 : s.y0;
    const float x1 = swapXY ? s.y1 : s.x1, y1 = swapXY ? s.x1 : s.y1;
    AddStroke(transformed, {x0 * sx, y0 * sy, x1 * sx, y1 * sy});
  }
  return transformed;
}

GlyphLibrary ReadFont(const std::filesystem::path& path) {
  GlyphLibrary shapes;
  Shx::Font font;
  if (!font.LoadFromFile(path))
    return shapes;
  if (const auto* space = font.glyph(' '))
    shapes.spacePerCap = space->advance / font.capHeight();
  std::vector<Template> templates;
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
    if (!ink.strokes.empty())
      templates.push_back(Template{static_cast<char>(code), std::move(ink), font.capHeight(), glyph->advance});
  }
  // A rotated or mirrored digit (such as 180-degree rotated 6 vs 9) can share
  // an undirected outline with another glyph. Require directed pen-stroke
  // matching whenever an orthogonal transform creates a collision, and mark
  // collisions that survive even directed matching as orientation-ambiguous.
  constexpr struct {
    float sx, sy;
    bool swapXY;
  } kTransforms[] = {{-1.f, -1.f, false}, {-1.f, 1.f, false}, {1.f, -1.f, false}, {-1.f, 1.f, true}, {1.f, -1.f, true}};
  for (auto& target : templates) {
    if (!std::isdigit(static_cast<unsigned char>(target.letter)))
      continue;
    const float targetExtent = std::max(target.ink.width(), target.ink.height());
    if (targetExtent <= 0.f)
      continue;
    for (const auto& other : templates) {
      if (other.letter == target.letter || other.ink.strokes.size() != target.ink.strokes.size())
        continue;
      for (const auto& xf : kTransforms) {
        const GlyphInk transformed = TransformInk(other.ink, xf.sx, xf.sy, xf.swapXY);
        const float transformedExtent = std::max(transformed.width(), transformed.height());
        if (transformedExtent <= 0.f)
          continue;
        const float scale = transformedExtent / targetExtent;
        const float tolerance = std::max(0.018f * target.cap * scale, 0.045f);
        if (std::abs(transformed.width() - target.ink.width() * scale) > tolerance ||
            std::abs(transformed.height() - target.ink.height() * scale) > tolerance)
          continue;
        if (ShapeError(transformed, target.ink, scale, false) <= tolerance) {
          target.requireDirected = true;
          if (ShapeError(transformed, target.ink, scale, true) <= tolerance)
            target.orientationAmbiguous = true;
        }
      }
    }
  }
  for (auto& model : templates) {
    const size_t count = model.ink.strokes.size();
    shapes.shapes.emplace(count, std::move(model));
  }
  return shapes;
}

bool CanMergeComponents(const GlyphInk& a, const GlyphInk& b) {
  if (a.left > b.right || b.left > a.right || a.bottom > b.top || b.bottom > a.top)
    return false;
  // Do not swallow glyphs into a surrounding table/callout frame or a long rule.
  const float extentA = std::max(a.width(), a.height());
  const float extentB = std::max(b.width(), b.height());
  if (std::max(extentA, extentB) > 200.f)
    return false;
  const bool aEnclosesB = a.left < b.left && a.right > b.right && a.bottom < b.bottom && a.top > b.top;
  const bool bEnclosesA = b.left < a.left && b.right > a.right && b.bottom < a.bottom && b.top > a.top;
  if ((aEnclosesB && extentA > extentB * 2.5f) || (bEnclosesA && extentB > extentA * 2.5f))
    return false;
  return true;
}

// PDF paths may change pen direction or split the strokes in a glyph across path objects.
// Join strokes sharing a plotted vertex before comparing them with the font.
std::vector<GlyphInk> ClusterStrokes(const std::vector<DimSeg>& strokes, const std::function<bool()>& cancel) {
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
    if ((i & 255) == 0 && cancel && cancel())
      return {};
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
    if ((i & 255) == 0 && cancel && cancel())
      return {};
    const auto [entry, inserted] = indices.emplace(root(i), clusters.size());
    if (inserted)
      clusters.emplace_back();
    AddStroke(clusters[entry->second], strokes[i]);
  }
  // Disconnected components of a plotted glyph are normally consecutive in
  // paint order. Stack-merge overlapping components so 2- and 3-part glyphs
  // (such as disconnected 4, H, A, E) are assembled before seeding baselines.
  std::vector<GlyphInk> assembled;
  for (auto& ink : clusters) {
    if (cancel && cancel())
      return {};
    assembled.push_back(std::move(ink));
    while (assembled.size() >= 2 &&
           CanMergeComponents(assembled[assembled.size() - 2], assembled.back())) {
      auto tail = std::move(assembled.back());
      assembled.pop_back();
      for (const auto& stroke : tail.strokes)
        AddStroke(assembled.back(), stroke);
    }
  }
  return assembled;
}

struct Match {
  char letter = '?';
  float cap = 0;
  float baseline = 0;
  float origin = 0;
  float advance = 0;
};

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
    const float error = ShapeError(ink, model.ink, scale, model.requireDirected) / tolerance;
    if (error > 1)
      continue;
    if (model.orientationAmbiguous) {
      ambiguous = true;
      continue;
    }
    const Match candidate{model.letter, candidateCap, candidateBaseline,
                          ink.left - model.ink.left * scale, model.advance * scale};
    onlyVerticalStems &= model.letter == 'I' || model.letter == 'l' || model.letter == '|';
    if (model.letter == 'I')
      capitalI = candidate;
    if (best.letter == '?') {
      best = candidate;
    } else if (std::toupper(static_cast<unsigned char>(best.letter)) !=
               std::toupper(static_cast<unsigned char>(model.letter))) {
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

std::vector<DimText> ReadWithFont(const std::vector<GlyphInk>& clusters, const GlyphLibrary& shapes,
                                  const std::function<bool()>& cancel) {
  std::vector<Baseline> lines;
  std::map<float, std::vector<size_t>> baselineIndex;
  std::vector<size_t> anchorClusters;
  for (size_t i = 0; i < clusters.size(); ++i) {
    if ((i & 255) == 0 && cancel && cancel())
      return {};
    const auto& ink = clusters[i];
    // Full-height glyphs seed the baseline. Small marks (in particular decimal points)
    // are identified only at the font size and baseline established by their neighbours.
    if (ink.height() < 1 || ink.strokes.size() < 2)
      continue;
    const Match m = ReadGlyph(ink, shapes);
    if (m.letter == '?' || ink.height() < m.cap * 0.8f)
      continue;
    anchorClusters.push_back(i);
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

  const auto isRuleOrFrame = [&](const GlyphInk& glyph, float cap) {
    // Long horizontal or vertical table dividers do not belong to any glyph.
    if (glyph.strokes.size() == 1 &&
        ((glyph.height() < cap * 0.05f && glyph.width() > cap * 2.f) ||
         (glyph.width() < cap * 0.05f && glyph.height() > cap * 2.f)))
      return true;
    // A table border or cell box encloses full-height glyphs on all four sides.
    if (glyph.width() > cap * 2.f && glyph.height() > cap * 1.5f) {
      for (size_t anchorIndex : anchorClusters) {
        const auto& a = clusters[anchorIndex];
        if (glyph.left < a.left && glyph.right > a.right && glyph.bottom < a.bottom && glyph.top > a.top)
          return true;
      }
    }
    return false;
  };

  // Assign each piece of ink to its closest established baseline. Keep
  // unusually sized or displaced glyphs near that row so they can invalidate
  // a cell instead of disappearing and leaving a valid-looking substring.
  std::multimap<float, size_t> established;
  for (size_t i = 0; i < lines.size(); ++i) {
    if (lines[i].anchors >= 2)
      established.emplace(lines[i].y, i);
  }
  std::vector<bool> assigned(clusters.size(), false);
  for (size_t i = 0; i < clusters.size(); ++i) {
    if ((i & 255) == 0 && cancel && cancel())
      return {};
    const auto& glyph = clusters[i];
    size_t closest = lines.size();
    float best = 1e30f;
    for (auto it = established.lower_bound(glyph.bottom - 224.f);
         it != established.end() && it->first <= glyph.top + 94.f; ++it) {
      const auto& line = lines[it->second];
      if (glyph.top < line.y - line.cap * 0.65f || glyph.bottom > line.y + line.cap * 1.55f)
        continue;
      if (isRuleOrFrame(glyph, line.cap))
        continue;
      const float distance =
          std::min(std::abs(glyph.bottom - line.y), std::abs(glyph.top - (line.y + line.cap))) / line.cap;
      if (distance < best) {
        best = distance;
        closest = it->second;
      }
    }
    if (closest < lines.size()) {
      lines[closest].glyphs.push_back(i);
      assigned[i] = true;
    }
  }

  std::vector<DimText> runs;
  for (auto& line : lines) {
    if (cancel && cancel())
      return {};
    if (line.anchors < 2)
      continue;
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
      const float maxGap = knownSpacing ? line.cap * 0.9f : line.cap * 1.25f;
      if (!run.text.empty() && gap > maxGap && !adjoining && !wordSpace)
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

  // Retain rows whose glyphs are all unreadable (such as rotated, oblique or
  // distorted coordinate rows) as uncertain runs so table extraction reports
  // them under Skipped table rows instead of silently omitting the row.
  std::vector<Baseline> unreadableLines;
  std::map<float, std::vector<size_t>> unreadableIndex;
  for (size_t i = 0; i < clusters.size(); ++i) {
    if ((i & 255) == 0 && cancel && cancel())
      return {};
    if (assigned[i])
      continue;
    const auto& glyph = clusters[i];
    auto it = established.lower_bound(glyph.bottom);
    float nearestCap = 0.f;
    if (it == established.end()) {
      nearestCap = lines[std::prev(it)->second].cap;
    } else if (it == established.begin()) {
      nearestCap = lines[it->second].cap;
    } else {
      const auto prev = std::prev(it);
      nearestCap = (glyph.bottom - prev->first) <= (it->first - glyph.bottom)
                       ? lines[prev->second].cap
                       : lines[it->second].cap;
    }
    if (isRuleOrFrame(glyph, nearestCap))
      continue;
    if (glyph.height() < nearestCap * 0.35f || glyph.height() > nearestCap * 3.f ||
        glyph.width() > nearestCap * 3.f)
      continue;
    const float tolerance = std::max(nearestCap * 0.2f, 0.25f);
    bool placed = false;
    for (auto ui = unreadableIndex.lower_bound(glyph.bottom - tolerance);
         ui != unreadableIndex.end() && ui->first <= glyph.bottom + tolerance && !placed; ++ui) {
      for (size_t lineIndex : ui->second) {
        if (std::abs(nearestCap - unreadableLines[lineIndex].cap) <= std::max(nearestCap * 0.1f, 0.2f)) {
          unreadableLines[lineIndex].glyphs.push_back(i);
          placed = true;
          break;
        }
      }
    }
    if (!placed) {
      unreadableIndex[glyph.bottom].push_back(unreadableLines.size());
      unreadableLines.push_back({glyph.bottom, nearestCap, 0, {i}});
    }
  }
  for (auto& line : unreadableLines) {
    if (line.glyphs.size() < 2)
      continue;
    std::sort(line.glyphs.begin(), line.glyphs.end(), [&](size_t a, size_t b) {
      return clusters[a].left < clusters[b].left;
    });
    DimText run;
    const auto flush = [&] {
      if (!run.text.empty()) {
        run.confidence = 0;
        runs.push_back(std::move(run));
      }
      run = {};
    };
    for (size_t idx : line.glyphs) {
      const auto& ink = clusters[idx];
      if (!run.text.empty() && ink.left - run.x1 > line.cap * 1.25f)
        flush();
      if (run.text.empty()) {
        run.x0 = ink.left;
        run.x1 = ink.right;
        run.y0 = line.y;
        run.y1 = line.y + line.cap;
      } else {
        run.x1 = std::max(run.x1, ink.right);
      }
      run.text += '?';
    }
    flush();
  }
  return runs;
}

} // namespace

ExtractResult ExtractShxStrokes(const std::vector<DimSeg>& segments, const ObjBox& region,
                                const std::filesystem::path& fonts, const std::function<bool()>& cancel) {
  // Bound work on dense line drawings and malformed pages.
  if (segments.empty() || segments.size() > kMaxShxStrokes)
    return {};
  const auto clusters = ClusterStrokes(segments, cancel);
  const auto read = [&](const std::filesystem::path& path) {
    if (cancel && cancel())
      return ExtractResult{};
    return ExtractCoordinates(ReadWithFont(clusters, ReadFont(path), cancel), region.x0, region.y0, region.x1, region.y1);
  };
  auto best = read(fonts / "romans.shx");
  if (best.status == ExtractStatus::Ok)
    return best;

  std::error_code ec;
  for (auto it = std::filesystem::directory_iterator(fonts, ec);
       !ec && it != std::filesystem::directory_iterator() && !(cancel && cancel()); it.increment(ec)) {
    if (it->path().extension() != ".shx" || it->path().filename() == "romans.shx")
      continue;
    auto result = read(it->path());
    if (result.status != ExtractStatus::Ok) {
      if (best.status == ExtractStatus::NoText && result.status == ExtractStatus::Unparsed)
        best = std::move(result);
      continue;
    }
    if (best.candidates.empty()) {
      best = std::move(result);
    } else if (!result.candidates.empty()) {
      const auto samePoint = [](const CoordCandidate& a, const CoordCandidate& b) {
        return a.northing == b.northing && a.easting == b.easting && a.pointNumber == b.pointNumber &&
               a.elevation == b.elevation && a.description == b.description;
      };
      if (!std::equal(best.candidates.begin(), best.candidates.end(),
                      result.candidates.begin(), result.candidates.end(), samePoint))
        return {ExtractStatus::Unparsed}; // Different fonts allow different readings of the same strokes.
    }
  }
  return best;
}

} // namespace pdfview

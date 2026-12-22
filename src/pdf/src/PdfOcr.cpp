#include "PdfOcr.hpp"

#include "GoSurvey/Core/OcrFontRaster.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cctype>
#include <map>
#include <mutex>


namespace pdfview {
namespace {

struct Box {
  int l, t, r, b; // Exclusive right and bottom.
  bool colon = false;
  bool colonCertain = false;
  int rowBottom = 0;
  int Width() const { return r - l; }
  int Height() const { return b - t; }
};

constexpr int kCells = 12;
using Feature = std::array<float, kCells * kCells>;

Feature Describe(const uint8_t* ink, int stride, Box box) {
  Feature result{};
  for (int y = 0; y < kCells; ++y) {
    const int y0 = box.t + y * box.Height() / kCells;
    const int y1 = std::max(y0 + 1, box.t + (y + 1) * box.Height() / kCells);
    for (int x = 0; x < kCells; ++x) {
      const int x0 = box.l + x * box.Width() / kCells;
      const int x1 = std::max(x0 + 1, box.l + (x + 1) * box.Width() / kCells);
      int count = 0;
      for (int yy = y0; yy < y1; ++yy)
        for (int xx = x0; xx < x1; ++xx)
          count += ink[static_cast<size_t>(yy) * stride + xx];
      result[y * kCells + x] = static_cast<float>(count) / ((y1 - y0) * (x1 - x0));
    }
  }
  return result;
}

struct Template {
  unsigned char symbol;
  bool handwriting;
  float aspect;
  Feature feature;
};

std::vector<Template> MakeTemplates(const std::filesystem::path& fonts,
                                    const std::function<bool()>& cancel, OcrFontRaster rasterize) {
  std::vector<Template> templates;
  rasterize(fonts, cancel, [&](unsigned char symbol, bool handwriting, const uint8_t* mask) {
    constexpr int side = kOcrFontRasterSide;
    Box box{side, side, 0, 0};
    for (int y = 0; y < side; ++y) {
      for (int x = 0; x < side; ++x) {
        const int i = y * side + x;
        if (mask[i]) {
          box.l = std::min(box.l, x);
          box.t = std::min(box.t, y);
          box.r = std::max(box.r, x + 1);
          box.b = std::max(box.b, y + 1);
        }
      }
    }
    if (box.Width() > 0 && box.Height() > 0)
      templates.push_back({symbol, handwriting, static_cast<float>(box.Width()) / box.Height(),
                           Describe(mask, side, box)});
  });
  return templates;
}

std::shared_ptr<const std::vector<Template>> LocalTemplates(const std::filesystem::path& fonts,
                                                            const std::function<bool()>& cancel, OcrFontRaster rasterize) {
  static std::mutex mutex;
  using FontCache = std::map<std::filesystem::path, std::shared_ptr<const std::vector<Template>>>;
  static std::map<OcrFontRaster, FontCache> cache;
  {
    std::lock_guard<std::mutex> lock(mutex);
    const auto provider = cache.find(rasterize);
    if (provider != cache.end()) {
      const auto entry = provider->second.find(fonts);
      if (entry != provider->second.end())
        return entry->second;
    }
  }
  auto templates = std::make_shared<const std::vector<Template>>(MakeTemplates(fonts, cancel, rasterize));
  if (cancel())
    return {};
  std::lock_guard<std::mutex> lock(mutex);
  return cache[rasterize].emplace(fonts, std::move(templates)).first->second;
}

char ReadGlyph(const uint8_t* ink, int stride, Box box, int cap, int baseline, bool& certain,
               const std::vector<Template>& templates,
               bool numeric = false, bool heading = false) {
  if (box.colon) {
    certain = box.colonCertain;
    return ':';
  }
  const int minDot = std::max(3, cap / 11);
  const int aboveBaseline = baseline - box.b;
  const auto dense = [&] {
    int count = 0;
    for (int y = box.t; y < box.b; ++y)
      for (int x = box.l; x < box.r; ++x)
        count += ink[static_cast<size_t>(y) * stride + x];
    return count * 4 >= box.Width() * box.Height() * 3;
  };
  const bool decimalMark = box.Height() <= cap / 3 && box.Width() <= cap / 3 &&
                           aboveBaseline < cap / 6;
  if (box.Height() <= cap / 3 && box.Width() >= 2 * box.Height()) {
    certain = box.Height() >= 2 && box.Width() >= cap / 5 && box.Width() <= cap * 2 / 3 &&
              aboveBaseline >= cap / 5 && aboveBaseline <= cap * 3 / 5 && dense();
    return '-';
  }

  const auto feature = Describe(ink, stride, box);
  const float aspect = static_cast<float>(box.Width()) / box.Height();
  std::array<float, 256> scores;
  scores.fill(1.f);
  float handwrittenScore = 1.f;
  for (const auto& glyph : templates) {
    if (decimalMark && (glyph.handwriting || (glyph.symbol != '.' && glyph.symbol != ',')))
      continue;
    if ((numeric && (glyph.symbol == 'O' || glyph.symbol == 'I')) ||
        (heading && (glyph.symbol == '0' || glyph.symbol == '1')))
      continue;
    if (!std::isalnum(static_cast<unsigned char>(glyph.symbol)) && box.Height() >= cap * 2 / 3 &&
        glyph.symbol != '/' && glyph.symbol != '#' && glyph.symbol != '(' && glyph.symbol != ')')
      continue;
    float distance = 0;
    for (size_t i = 0; i < feature.size(); ++i)
      distance += std::abs(feature[i] - glyph.feature[i]);
    distance = distance / feature.size() + 0.18f * std::abs(std::log(aspect / glyph.aspect));
    if (glyph.handwriting) {
      handwrittenScore = std::min(handwrittenScore, distance);
      continue;
    }
    auto& score = scores[static_cast<unsigned char>(glyph.symbol)];
    score = std::min(score, distance);
  }
  const auto winner = std::min_element(scores.begin(), scores.end());
  const auto symbol = static_cast<char>(winner - scores.begin());
  const float best = *winner;
  *winner = 1.f;
  const float runnerUp = *std::min_element(scores.begin(), scores.end());
  certain = best <= (heading ? 0.27f : 0.24f) && runnerUp - best >= 0.022f &&
            best <= handwrittenScore + 0.045f;
  if (decimalMark) {
    // A comma's descender must never be rounded up to a decimal point.
    certain = certain && box.Width() >= minDot && box.Height() >= minDot &&
              (symbol == '.' ? aboveBaseline >= -std::max(1, cap / 20) && aboveBaseline <= std::max(2, cap / 10) && dense()
                             : aboveBaseline < 0 && aboveBaseline >= -cap / 5);
  }
  return best < 1.f ? symbol : '?';
}

std::vector<uint8_t> Threshold(const Bitmap& bitmap, const std::function<bool()>& cancel) {
  const int w = bitmap.w, h = bitmap.h;
  constexpr int tile = 64;
  const int across = (w + tile - 1) / tile, down = (h + tile - 1) / tile;
  std::vector<uint8_t> gray(static_cast<size_t>(w) * h);
  std::vector<uint8_t> lit(static_cast<size_t>(across) * down, 0);
  for (int y = 0; y < h; ++y) {
    if (cancel())
      return {};
    for (int x = 0; x < w; ++x) {
      const size_t i = static_cast<size_t>(y) * w + x;
      const auto* pixel = bitmap.bgra.data() + i * 4;
      gray[i] = static_cast<uint8_t>((pixel[0] + 2 * pixel[1] + pixel[2]) / 4);
      auto& peak = lit[static_cast<size_t>(y / tile) * across + x / tile];
      peak = std::max(peak, gray[i]);
    }
  }
  for (int y = 0; y < h; ++y) {
    if (cancel())
      return {};
    for (int x = 0; x < w; ++x) {
      auto& pixel = gray[static_cast<size_t>(y) * w + x];
      pixel = static_cast<int>(pixel) * 5 < 3 * lit[static_cast<size_t>(y / tile) * across + x / tile];
    }
  }
  return gray;
}

void JoinColonDots(std::vector<Box>& boxes, int cap) {
  const int dotLimit = std::max(3, cap / 4);
  std::sort(boxes.begin(), boxes.end(), [](Box a, Box b) { return a.l < b.l; });
  for (auto first = boxes.begin(); first != boxes.end(); ++first) {
    if (first->Width() <= 0 || first->Width() > dotLimit || first->Height() > dotLimit)
      continue;
    for (auto second = first + 1; second != boxes.end() && second->l < first->r; ++second) {
      if (second->Width() <= 0 || second->Width() > dotLimit || second->Height() > dotLimit)
        continue;
      const int gap = std::max(first->t, second->t) - std::min(first->b, second->b);
      if (gap < cap / 4 || gap > cap / 2)
        continue;
      const auto credibleDot = [cap](Box dot) {
        const int minimum = std::max(3, cap / 11);
        return dot.Width() >= minimum && dot.Height() >= minimum &&
               dot.Width() * 2 >= dot.Height() && dot.Height() * 2 >= dot.Width();
      };
      first->colonCertain = credibleDot(*first) && credibleDot(*second);
      first->r = std::max(first->r, second->r);
      first->t = std::min(first->t, second->t);
      first->b = std::max(first->b, second->b);
      first->colon = true;
      second->r = second->l;
      break;
    }
  }
  boxes.erase(std::remove_if(boxes.begin(), boxes.end(), [](Box b) { return b.Width() == 0; }), boxes.end());
}

// Optimize the horizontal projection of glyph baselines.
void RemoveRules(std::vector<uint8_t>& ink, int w, int h, int minimum,
                 const std::function<bool()>& cancel) {
  // Mark first so a rule intersection does not break the run in the other axis.
  const auto mark = [&](int lines, int length, int lineStride, int step) {
    for (int line = 0; line < lines && !cancel(); ++line) {
      const int start = line * lineStride;
      for (int pos = 0; pos < length;) {
        if (!ink[start + pos * step]) {
          ++pos;
          continue;
        }
        const int first = pos;
        while (pos < length && ink[start + pos * step])
          ++pos;
        if (pos - first >= minimum)
          for (int i = first; i < pos; ++i)
            ink[start + i * step] = 2;
      }
    }
  };
  mark(h, w, w, 1);
  mark(w, h, 1, w);
  // Rasterized rules can have small gaps where the original line is thinner
  // than a source pixel. Detect these using page-spanning ink projections.
  std::vector<int> columnInk(static_cast<size_t>(w), 0);
  std::vector<int> rowInk(static_cast<size_t>(h), 0);
  for (int y = 0; y < h && !cancel(); ++y) {
    for (int x = 0; x < w; ++x) {
      if (ink[static_cast<size_t>(y) * w + x]) {
        ++rowInk[y];
        ++columnInk[x];
      }
    }
  }
  std::vector<bool> columnBands(static_cast<size_t>(w));
  for (int x = 2; x + 2 < w && h >= minimum && !cancel(); ++x) {
    if (columnInk[x] < h / 6)
      continue;
    int occupied = 0;
    for (int y = 0; y < h; ++y) {
      const auto* band = ink.data() + static_cast<size_t>(y) * w + x - 2;
      occupied += band[0] || band[1] || band[2] || band[3] || band[4];
    }
    if (occupied >= h * 4 / 5)
      columnBands[x] = true;
  }
  for (int y = 0; y < h && !cancel(); ++y) {
    auto* row = ink.data() + static_cast<size_t>(y) * w;
    if (rowInk[y] >= std::max(minimum, w * 2 / 3)) {
      std::fill_n(row, w, uint8_t{0});
    } else {
      for (int x = 0; x < w; ++x)
        if (columnBands[x] || columnInk[x] >= std::max(minimum, h * 2 / 3))
          row[x] = 0;
    }
  }
  for (int y = 0; y < h && !cancel(); ++y) {
    auto first = ink.begin() + static_cast<size_t>(y) * w;
    std::replace(first, first + w, uint8_t{2}, uint8_t{0});
  }
}

std::vector<Box> Components(std::vector<uint8_t>& ink, int w, int h, int ruleLength,
                           const std::function<bool()>& cancel) {
  std::vector<Box> boxes;
  std::vector<int> queue;
  for (int y = 0; y < h; ++y) {
    if (cancel())
      return {};
    for (int x = 0; x < w; ++x) {
      const int start = y * w + x;
      if (ink[start] != 1)
        continue;
      Box box{x, y, x + 1, y + 1};
      queue.clear();
      queue.push_back(start);
      ink[start] = 2;
      for (size_t i = 0; i < queue.size(); ++i) {
        if ((i & 8191) == 0 && cancel())
          return {};
        const int cx = queue[i] % w, cy = queue[i] / w;
        box.l = std::min(box.l, cx);
        box.t = std::min(box.t, cy);
        box.r = std::max(box.r, cx + 1);
        box.b = std::max(box.b, cy + 1);
        for (int yy = std::max(0, cy - 1); yy < std::min(h, cy + 2); ++yy) {
          for (int xx = std::max(0, cx - 1); xx < std::min(w, cx + 2); ++xx) {
            const int next = yy * w + xx;
            if (ink[next] == 1) {
              ink[next] = 2;
              queue.push_back(next);
            }
          }
        }
      }
      // A short thin stroke can be a minus sign, even at one pixel thick.
      // Keep it as evidence so an unreadable sign cannot disappear from a value.
      const bool shortMark = box.Width() < ruleLength && box.Height() < ruleLength;
      const bool glyph = shortMark ||
                         (box.Width() <= 14 * box.Height() && box.Height() <= 12 * box.Width());
      if (glyph)
        boxes.push_back(box);
      else
        for (int pixel : queue)
          ink[pixel] = 0;
    }
  }
  for (auto& pixel : ink)
    pixel = pixel != 0;
  return boxes;
}

double EstimateSlope(const std::vector<Box>& boxes, int w, int h, int cap,
                     const std::function<bool()>& cancel) {
  const int pad = w / 6 + 3;
  std::vector<int> projection(static_cast<size_t>(h) + 2 * pad);
  double bestScore = -1, slope = 0;
  for (int step = -32; step <= 32 && !cancel(); ++step) {
    const double trial = std::tan(step * 0.25 * 0.0174532925199433);
    std::fill(projection.begin(), projection.end(), 0);
    for (const Box& box : boxes) {
      if (box.Height() * 4 < cap * 3 || box.Height() > cap * 2)
        continue;
      const int baseline = box.b - static_cast<int>(std::lround(trial * box.l)) + pad;
      ++projection[baseline];
    }
    long long score = 0;
    for (size_t i = 1; i < projection.size(); ++i)
      score += static_cast<long long>(projection[i]) * (projection[i] + projection[i - 1]);
    if (score > bestScore || (score == bestScore && std::abs(trial) < std::abs(slope))) {
      bestScore = static_cast<double>(score);
      slope = trial;
    }
  }
  if (std::abs(slope) >= std::tan(4.75 * 0.0174532925199433) &&
      std::abs(slope) <= std::tan(5.25 * 0.0174532925199433)) {
    // Refine against the unrounded component baselines near the cutoff.
    std::vector<std::pair<double, const Box*>> baselines;
    for (const auto& box : boxes) {
      if (box.Height() * 4 >= cap * 3 && box.Height() <= cap * 2)
        baselines.emplace_back(box.b - slope * box.l, &box);
    }
    std::sort(baselines.begin(), baselines.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    double covariance = 0, variance = 0;
    for (auto first = baselines.begin(); first != baselines.end() && !cancel();) {
      const auto end = std::find_if(first, baselines.end(), [&](const auto& point) {
        return point.first - first->first > std::max(3., cap * 0.22);
      });
      double sx = 0, sy = 0, sxx = 0, sxy = 0;
      for (auto point = first; point != end; ++point) {
        const double x = point->second->l, y = point->second->b;
        sx += x;
        sy += y;
        sxx += x * x;
        sxy += x * y;
      }
      const double n = static_cast<double>(end - first);
      covariance += sxy - sx * sy / n;
      variance += sxx - sx * sx / n;
      first = end;
    }
    if (variance > 0)
      slope = covariance / variance;
  }
  return slope;
}

} // namespace

OcrReading RecognizePdfOcr(const Bitmap& bitmap, const ObjBox& region, const ObjBox& selection,
                                     const std::filesystem::path& fonts, const std::function<bool()>& cancel,
                           OcrFontRaster rasterize) {
  const auto cancelled = [&] { return cancel && cancel(); };
  const int w = bitmap.w, h = bitmap.h;
  if (w <= 0 || h <= 0 || region.x1 <= region.x0 || region.y1 <= region.y0 || bitmap.partial ||
      static_cast<size_t>(w) * h * 4 != bitmap.bgra.size() || cancelled())
    return {};
  auto ink = Threshold(bitmap, cancelled);
  if (ink.empty())
    return {};
  const int ruleLength = std::max(40, static_cast<int>(17 * w / (region.x1 - region.x0)));
  RemoveRules(ink, w, h, ruleLength, cancelled);
  auto boxes = Components(ink, w, h, ruleLength, cancelled);
  if (boxes.size() < 6 || boxes.size() > 12000 || cancelled())
    return {};
  std::vector<int> heights;
  for (const Box& box : boxes)
    if (box.Height() >= 8)
      heights.push_back(box.Height());
  if (heights.empty())
    return {};
  auto middle = heights.begin() + heights.size() / 2;
  std::nth_element(heights.begin(), middle, heights.end());
  const int cap = *middle;
  const double slope = EstimateSlope(boxes, w, h, cap, cancelled);
  if (cancelled() || std::abs(slope) > std::tan(5.04 * 0.0174532925199433))
    return {};

  // Baselines measured on the raster carry subpixel uncertainty near 5 degrees.
  const double limit = std::tan(5.0 * 0.0174532925199433);
  const double angle = std::abs(slope) > 0.002 ? std::clamp(slope, -limit, limit) : 0;
  const double cosine = 1. / std::sqrt(1. + angle * angle);
  const double sine = angle * cosine;
  // Use whole pixels of padding on each side to avoid shifting the
  // original sampling grid when the rotated extent rounds to an odd count.
  const auto padding = [](double rotatedSize, int originalSize) {
    return static_cast<int>(std::ceil(std::max(0., (rotatedSize - originalSize) / 2.)));
  };
  const int offsetX = padding(w * cosine + h * std::abs(sine), w);
  const int offsetY = padding(h * cosine + w * std::abs(sine), h);
  const int deskewWidth = w + 2 * offsetX, deskewHeight = h + 2 * offsetY;
  if (angle != 0) {
    const auto pixels = static_cast<size_t>(deskewWidth) * deskewHeight;
    if (pixels > 50000000)
      return {};
    std::vector<uint8_t> straight(pixels);
    for (int y = 0; y < deskewHeight; ++y) {
      if (cancelled())
        return {};
      for (int x = 0; x < deskewWidth; ++x) {
        const double dx = x - deskewWidth / 2., dy = y - deskewHeight / 2.;
        const int sx = static_cast<int>(std::lround(w / 2. + cosine * dx - sine * dy));
        const int sy = static_cast<int>(std::lround(h / 2. + sine * dx + cosine * dy));
        if (sx >= 0 && sx < w && sy >= 0 && sy < h)
          straight[static_cast<size_t>(y) * deskewWidth + x] = ink[static_cast<size_t>(sy) * w + sx];
      }
    }
    ink = std::move(straight);
    RemoveRules(ink, deskewWidth, deskewHeight, ruleLength, cancelled);
    boxes = Components(ink, deskewWidth, deskewHeight, ruleLength, cancelled);
  }

  JoinColonDots(boxes, cap);
  std::vector<int> anchors;
  for (const auto& box : boxes)
    if (box.Height() >= cap * 2 / 3)
      anchors.push_back(box.b);
  std::sort(anchors.begin(), anchors.end());
  for (auto& box : boxes) {
    if (box.Height() >= cap * 2 / 3)
      continue;
    const auto anchor = std::lower_bound(anchors.begin(), anchors.end(), box.b - std::max(2, cap / 12));
    if (anchor != anchors.end() && *anchor <= box.b + cap * 3 / 4)
      box.rowBottom = *anchor;
  }
  const auto baseline = [](Box b) { return b.rowBottom ? b.rowBottom : b.b; };
  std::sort(boxes.begin(), boxes.end(), [&](Box a, Box b) { return baseline(a) < baseline(b); });
  const auto templates = LocalTemplates(fonts, cancelled, rasterize);
  if (!templates || templates->empty())
    return {};
  std::vector<DimText> result;
  const float sx = (region.x1 - region.x0) / w, sy = (region.y1 - region.y0) / h;
  const auto sourceBounds = [&](const Box& box) {
    ObjBox bounds{region.x1, region.y1, region.x0, region.y0};
    for (int x : {box.l, box.r}) {
      for (int y : {box.t, box.b}) {
        const double dx = x - deskewWidth / 2., dy = y - deskewHeight / 2.;
        const float px = region.x0 + sx * static_cast<float>(w / 2. + cosine * dx - sine * dy);
        const float py = region.y1 - sy * static_cast<float>(h / 2. + sine * dx + cosine * dy);
        bounds = {std::min(bounds.x0, px), std::min(bounds.y0, py),
                  std::max(bounds.x1, px), std::max(bounds.y1, py)};
      }
    }
    return bounds;
  };
  for (auto first = boxes.begin(); first != boxes.end();) {
    if (cancelled())
      return {};
    const double rowBaseline = baseline(*first);
    auto end = std::find_if(first, boxes.end(), [&](Box b) {
      return baseline(b) - rowBaseline > std::max(3., cap * 0.32);
    });
    std::sort(first, end, [](Box a, Box b) { return a.l < b.l; });
    for (auto word = first; word != end;) {
      auto next = word + 1;
      Box bounds = *word;
      std::string text;
      bool confident = true;
      for (auto glyph = word;; ++glyph) {
        bool certain = true;
        text.push_back(ReadGlyph(ink.data(), deskewWidth, *glyph, cap, baseline(*glyph), certain, *templates));
        confident = confident && certain;
        bounds.r = std::max(bounds.r, glyph->r);
        bounds.t = std::min(bounds.t, glyph->t);
        bounds.b = std::max(bounds.b, glyph->b);
        next = glyph + 1;
        if (next == end || next->l - bounds.r > cap * 0.58)
          break;
      }
      if (!confident) {
        const auto digits = std::count_if(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; });
        const bool numeric = digits >= 2 && static_cast<size_t>(digits) * 2 >= text.size();
        const bool heading = !numeric && text.size() >= 2 &&
                             text.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ01") == std::string::npos;
        if (numeric || heading) {
          confident = true;
          text.clear();
          for (auto glyph = word; glyph != next; ++glyph) {
            bool certain = true;
            text.push_back(ReadGlyph(ink.data(), deskewWidth, *glyph, cap, baseline(*glyph), certain, *templates, numeric, heading));
            confident = confident && certain;
          }
        }
      }
      int minHeight = deskewHeight, maxHeight = 0, minBaseline = deskewHeight, maxBaseline = 0;
      int digitCount = 0;
      for (auto glyph = word; glyph != next; ++glyph) {
        const char symbol = text[static_cast<size_t>(glyph - word)];
        if (symbol < '0' || symbol > '9')
          continue;
        ++digitCount;
        minHeight = std::min(minHeight, glyph->Height());
        maxHeight = std::max(maxHeight, glyph->Height());
        minBaseline = std::min(minBaseline, glyph->b);
        maxBaseline = std::max(maxBaseline, glyph->b);
      }
      // Printed coordinate fields use consistent digit sizes and a common
      // baseline. Reject irregular fields even if each glyph has a close match.
      if (digitCount >= 3 && (maxHeight - minHeight > std::max(3, cap / 5) ||
                             maxBaseline - minBaseline > std::max(3, cap / 7)))
        confident = false;
      const auto source = sourceBounds(bounds);
      if (source.x1 <= selection.x0 || source.x0 >= selection.x1 ||
          source.y1 <= selection.y0 || source.y0 >= selection.y1) {
        word = next;
        continue;
      }
      confident = confident && source.x0 >= selection.x0 && source.x1 <= selection.x1 &&
                  source.y0 >= selection.y0 && source.y1 <= selection.y1;
      for (auto degree = text.find(static_cast<char>(0xb0)); degree != std::string::npos;
           degree = text.find(static_cast<char>(0xb0), degree + 2))
        text.replace(degree, 1, "\xC2\xB0");
      const float centerY = region.y1 - sy * static_cast<float>(rowBaseline - offsetY - cap / 2.);
      result.push_back({std::move(text), region.x0 + sx * static_cast<float>(bounds.l - offsetX), centerY - sy * cap / 2,
                        region.x0 + sx * static_cast<float>(bounds.r - offsetX), centerY + sy * cap / 2, confident ? 1.f : 0.f});
      word = next;
    }
    first = end;
  }
  return {std::move(result), angle};
}

} // namespace pdfview

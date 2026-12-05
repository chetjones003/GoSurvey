#include "PdfOcr.hpp"

#include "GoSurvey/Core/ShxFont.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cctype>
#include <map>
#include <mutex>
#include <string_view>

#ifdef _WIN32
#include <windows.h>
#endif

namespace pdfview {
namespace {

struct Box {
  int l, t, r, b; // Exclusive right and bottom.
  bool colon = false;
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
  char symbol;
  bool handwriting;
  float aspect;
  Feature feature;
};

std::vector<Template> MakeTemplates(const std::filesystem::path& fonts,
                                    const std::function<bool()>& cancel) {
  std::vector<Template> templates;
#ifdef _WIN32
  constexpr int side = 80;
  BITMAPINFO info{};
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = side;
  info.bmiHeader.biHeight = -side;
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  auto dc = CreateCompatibleDC(nullptr);
  if (!dc)
    return templates;
  void* pixels = nullptr;
  auto dib = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
  if (!dib) {
    DeleteDC(dc);
    return templates;
  }
  auto original = SelectObject(dc, dib);
  SetBkMode(dc, TRANSPARENT);
  SetTextColor(dc, RGB(0, 0, 0));
  std::array<uint8_t, side * side> mask{};
  const auto addTemplate = [&](char symbol, bool handwriting) {
    const auto* bgra = static_cast<const uint8_t*>(pixels);
    Box box{side, side, 0, 0};
    for (int y = 0; y < side; ++y) {
      for (int x = 0; x < side; ++x) {
        const int i = y * side + x;
        mask[i] = bgra[i * 4] < 128;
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
                           Describe(mask.data(), side, box)});
  };
  constexpr std::string_view symbols("0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ.,-:'\"#/()+");
  constexpr struct { const wchar_t* name; bool handwriting; } faces[] = {
    {L"Arial", false}, {L"Courier New", false}, {L"Bahnschrift", false}, {L"Segoe UI", false},
    {L"Segoe Print", true}, {L"Segoe Script", true}, {L"Ink Free", true},
  };
  for (const auto& face : faces) {
    for (const auto& style : {std::pair<int, int>{48, FW_NORMAL}, {48, FW_BOLD}, {32, FW_NORMAL}}) {
      if (cancel())
        break;
      auto font = CreateFontW(-style.first, 0, 0, 0, style.second, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, NONANTIALIASED_QUALITY,
                              DEFAULT_PITCH, face.name);
      if (!font)
        continue;
      auto previous = SelectObject(dc, font);
      wchar_t actualFace[LF_FACESIZE]{};
      GetTextFaceW(dc, LF_FACESIZE, actualFace);
      if (_wcsicmp(actualFace, face.name) != 0) {
        SelectObject(dc, previous);
        DeleteObject(font);
        continue;
      }
      for (char symbol : symbols) {
        if (cancel())
          break;
        PatBlt(dc, 0, 0, side, side, WHITENESS);
        const wchar_t glyph = static_cast<wchar_t>(symbol);
        TextOutW(dc, 8, 4, &glyph, 1);
        GdiFlush();
        addTemplate(symbol, face.handwriting);
      }
      SelectObject(dc, previous);
      DeleteObject(font);
    }
  }
  if (!fonts.empty()) {
    for (const char* name : {"romans.shx", "simplex.shx"}) {
      if (cancel())
        break;
      Shx::Font font;
      if (!font.LoadFromFile(fonts / name) || font.capHeight() <= 0)
        continue;
      const float scale = 44.f / font.capHeight();
      for (int weight : {3, 5}) {
        auto pen = CreatePen(PS_SOLID, weight, RGB(0, 0, 0));
        if (!pen)
          continue;
        auto oldPen = SelectObject(dc, pen);
        for (char symbol : symbols) {
          if (cancel())
            break;
          const auto* glyph = font.glyph(static_cast<unsigned char>(symbol));
          if (!glyph)
            continue;
          PatBlt(dc, 0, 0, side, side, WHITENESS);
          for (const auto& stroke : glyph->strokes) {
            if (stroke.size() < 2)
              continue;
            MoveToEx(dc, 12 + std::lround(stroke.front().x * scale),
                     59 - std::lround(stroke.front().y * scale), nullptr);
            for (size_t i = 1; i < stroke.size(); ++i)
              LineTo(dc, 12 + std::lround(stroke[i].x * scale), 59 - std::lround(stroke[i].y * scale));
          }
          GdiFlush();
          addTemplate(symbol, false);
        }
        SelectObject(dc, oldPen);
        DeleteObject(pen);
      }
    }
  }
  SelectObject(dc, original);
  DeleteObject(dib);
  DeleteDC(dc);
#endif
  return templates;
}

std::shared_ptr<const std::vector<Template>> LocalTemplates(const std::filesystem::path& fonts,
                                                            const std::function<bool()>& cancel) {
  static std::mutex mutex;
  static std::map<std::filesystem::path, std::shared_ptr<const std::vector<Template>>> cache;
  {
    std::lock_guard<std::mutex> lock(mutex);
    const auto entry = cache.find(fonts);
    if (entry != cache.end())
      return entry->second;
  }
  auto templates = std::make_shared<const std::vector<Template>>(MakeTemplates(fonts, cancel));
  if (cancel())
    return {};
  std::lock_guard<std::mutex> lock(mutex);
  return cache.emplace(fonts, std::move(templates)).first->second;
}

char ReadGlyph(const uint8_t* ink, int stride, Box box, int cap, bool& certain,
               const std::vector<Template>& templates,
               bool numeric = false, bool heading = false) {
  if (box.colon)
    return ':';
  if (box.Height() <= cap / 3 && box.Width() <= cap / 3) {
    // Distinguish a compact decimal mark from the downstroke of a comma.
    if (box.Width() * 3 >= box.Height() * 2)
      return '.';
    return ',';
  }
  if (box.Height() <= cap / 3 && box.Width() >= 2 * box.Height())
    return '-';

  const auto feature = Describe(ink, stride, box);
  const float aspect = static_cast<float>(box.Width()) / box.Height();
  std::array<float, 128> scores;
  scores.fill(1.f);
  float handwrittenScore = 1.f;
  for (const auto& glyph : templates) {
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

std::vector<Box> Components(std::vector<uint8_t>& ink, int w, int h,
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
      const bool glyph = queue.size() >= 5 && box.Width() >= 2 && box.Height() >= 2 &&
                         box.Width() <= 4 * box.Height() && box.Height() <= 12 * box.Width();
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
  return slope;
}

} // namespace

OcrReading RecognizePdfOcr(const Bitmap& bitmap, const ObjBox& region,
                                     const std::filesystem::path& fonts, const std::function<bool()>& cancel) {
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
  auto boxes = Components(ink, w, h, cancelled);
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
  if (cancelled() || std::abs(slope) > std::tan(5.0 * 0.0174532925199433) + 1e-9)
    return {};

  if (std::abs(slope) > 0.002) {
    std::vector<uint8_t> straight(ink.size());
    const double cosine = 1. / std::sqrt(1. + slope * slope);
    const double sine = slope * cosine;
    for (int y = 0; y < h; ++y) {
      if (cancelled())
        return {};
      for (int x = 0; x < w; ++x) {
        const double dx = x - w / 2., dy = y - h / 2.;
        const int sx = static_cast<int>(std::lround(w / 2. + cosine * dx - sine * dy));
        const int sy = static_cast<int>(std::lround(h / 2. + sine * dx + cosine * dy));
        if (sx >= 0 && sx < w && sy >= 0 && sy < h)
          straight[static_cast<size_t>(y) * w + x] = ink[static_cast<size_t>(sy) * w + sx];
      }
    }
    ink = std::move(straight);
    RemoveRules(ink, w, h, ruleLength, cancelled);
    boxes = Components(ink, w, h, cancelled);
  }

  JoinColonDots(boxes, cap);
  const auto baseline = [](Box b) { return b.b; };
  std::sort(boxes.begin(), boxes.end(), [&](Box a, Box b) { return baseline(a) < baseline(b); });
  const auto templates = LocalTemplates(fonts, cancelled);
  if (!templates || templates->empty())
    return {};
  std::vector<DimText> result;
  const float sx = (region.x1 - region.x0) / w, sy = (region.y1 - region.y0) / h;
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
        text.push_back(ReadGlyph(ink.data(), w, *glyph, cap, certain, *templates));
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
            text.push_back(ReadGlyph(ink.data(), w, *glyph, cap, certain, *templates, numeric, heading));
            confident = confident && certain;
          }
        }
      }
      int minHeight = h, maxHeight = 0, minBaseline = h, maxBaseline = 0;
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
      const float centerY = region.y1 - sy * static_cast<float>(rowBaseline - cap / 2.);
      result.push_back({std::move(text), region.x0 + sx * bounds.l, centerY - sy * cap / 2,
                        region.x0 + sx * bounds.r, centerY + sy * cap / 2, confident ? 1.f : 0.f});
      word = next;
    }
    first = end;
  }
  return {std::move(result), slope};
}

} // namespace pdfview

#include "GoSurvey/Core/OcrFontRaster.hpp"

#ifdef _WIN32
#include "GoSurvey/Core/ShxFont.hpp"

#include <array>
#include <cmath>
#include <string_view>
#include <windows.h>
#endif

namespace pdfview {

void RasterizeOcrFonts(const std::filesystem::path& fonts, const std::function<bool()>& cancel,
                       const OcrGlyphSink& emit) {
#ifdef _WIN32
  constexpr int side = kOcrFontRasterSide;
  BITMAPINFO info{};
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = side;
  info.bmiHeader.biHeight = -side;
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  auto dc = CreateCompatibleDC(nullptr);
  if (!dc)
    return;
  void* pixels = nullptr;
  auto dib = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
  if (!dib) {
    DeleteDC(dc);
    return;
  }
  auto original = SelectObject(dc, dib);
  SetBkMode(dc, TRANSPARENT);
  SetTextColor(dc, RGB(0, 0, 0));
  std::array<uint8_t, side * side> mask{};
  const auto addTemplate = [&](unsigned char symbol, bool handwriting) {
    const auto* bgra = static_cast<const uint8_t*>(pixels);
    for (size_t i = 0; i < mask.size(); ++i)
      mask[i] = bgra[i * 4] < 128;
    emit(symbol, handwriting, mask.data());
  };
  constexpr std::string_view symbols("0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ\xB0.,-:'\"#/()+");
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
      for (unsigned char symbol : symbols) {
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
        for (unsigned char symbol : symbols) {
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
#else
  static_cast<void>(fonts);
  static_cast<void>(cancel);
  static_cast<void>(emit);
#endif
}

} // namespace pdfview

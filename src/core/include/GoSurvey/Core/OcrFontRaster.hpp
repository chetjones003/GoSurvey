#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>

namespace pdfview {

inline constexpr int kOcrFontRasterSide = 80;
// The callback consumes the raster before the backend reuses its buffer.
using OcrGlyphSink = std::function<void(unsigned char, bool, const uint8_t*)>;
using OcrFontRaster = void (*)(const std::filesystem::path&, const std::function<bool()>&, const OcrGlyphSink&);

void RasterizeOcrFonts(const std::filesystem::path& fonts, const std::function<bool()>& cancel,
                       const OcrGlyphSink& emit);

} // namespace pdfview

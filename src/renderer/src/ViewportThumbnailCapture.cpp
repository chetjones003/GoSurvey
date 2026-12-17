#include <GoSurvey/Renderer/ViewportRenderer.hpp>

#include <GL/glew.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <vector>

bool ViewportRenderer::CaptureThumbnailBmp(const char* pathUtf8, int maxDim, const RenderTuning& tuning) const {
  if (!pathUtf8 || !pathUtf8[0] || fbo_ == 0 || viewW_ < 4 || viewH_ < 4 || maxDim < 8)
    return false;

  const int srcW = viewW_;
  const int srcH = viewH_;
  std::vector<unsigned char> src(static_cast<size_t>(srcW) * static_cast<size_t>(srcH) * 4u);
  glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo_);
  glReadBuffer(GL_COLOR_ATTACHMENT0);
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glReadPixels(0, 0, srcW, srcH, GL_RGBA, GL_UNSIGNED_BYTE, src.data());
  glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);

  // Target size: preserve aspect, longer side == maxDim (never upscale).
  double scale = static_cast<double>(maxDim) / std::max(srcW, srcH);
  if (scale > 1.0)
    scale = 1.0;
  const int dstW = std::max(1, static_cast<int>(srcW * scale));
  const int dstH = std::max(1, static_cast<int>(srcH * scale));

  // Bottom-up 24-bit BGR rows, DWORD-aligned — the exact layout a Windows BMP stores, and the same
  // bottom-up order glReadPixels already returns, so no vertical flip is needed.
  const int rowB = (dstW * 3 + 3) & ~3;
  std::vector<unsigned char> bmp(static_cast<size_t>(rowB) * static_cast<size_t>(dstH), 0);
  const auto toByte = [](float channel) {
    return static_cast<unsigned char>(std::lround(255.f * std::clamp(channel, 0.f, 1.f)));
  };
  const unsigned char background[] = {toByte(tuning.bgR), toByte(tuning.bgG), toByte(tuning.bgB)};
  for (int dy = 0; dy < dstH; ++dy) {
    const int yBegin = dy * srcH / dstH;
    const int yEnd = (dy + 1) * srcH / dstH;
    unsigned char* dstRow = bmp.data() + static_cast<size_t>(dy) * rowB;
    for (int dx = 0; dx < dstW; ++dx) {
      const int xBegin = dx * srcW / dstW;
      const int xEnd = (dx + 1) * srcW / dstW;
      const int sampleCount = (yEnd - yBegin) * (xEnd - xBegin);
      int bgr[3]{};
      const unsigned char* peak = background;
      int peakContrast = 0;
      // Include the entire source area so lines between sample centers still
      // contribute to the thumbnail.
      for (int y = yBegin; y < yEnd; ++y) {
        for (int x = xBegin; x < xEnd; ++x) {
          const unsigned char* pixel = src.data() + (static_cast<size_t>(y) * srcW + x) * 4u;
          const int contrast = std::max({std::abs(pixel[0] - background[0]),
                                         std::abs(pixel[1] - background[1]),
                                         std::abs(pixel[2] - background[2])});
          if (contrast > peakContrast) {
            peak = pixel;
            peakContrast = contrast;
          }
          bgr[0] += pixel[2];
          bgr[1] += pixel[1];
          bgr[2] += pixel[0];
        }
      }
      const int averageContrast = std::max({std::abs(bgr[0] / sampleCount - background[2]),
                                            std::abs(bgr[1] / sampleCount - background[1]),
                                            std::abs(bgr[2] / sampleCount - background[0])});
      const int strokeContrast = peakContrast >= 64 ? std::max(24, peakContrast / 8) : 0;
      for (int channel = 0; channel < 3; ++channel) {
        int value = (bgr[channel] + sampleCount / 2) / sampleCount;
        // Keep high-contrast strokes visible when they cover only a sliver
        // of a thumbnail pixel. Low-contrast grid lines keep their average.
        if (averageContrast < strokeContrast) {
          const int clear = background[2 - channel];
          value = clear + (peak[2 - channel] - clear) * strokeContrast / peakContrast;
        }
        dstRow[dx * 3 + channel] = static_cast<unsigned char>(value);
      }
    }
  }

  std::FILE* f = nullptr;
#if defined(_WIN32)
  if (_wfopen_s(&f, std::filesystem::u8path(pathUtf8).c_str(), L"wb") != 0)
    f = nullptr;
#else
  f = std::fopen(pathUtf8, "wb");
#endif
  if (!f)
    return false;

  const unsigned int dataSz = static_cast<unsigned int>(bmp.size());
  const unsigned int fileSz = 54u + dataSz;
  unsigned char hdr[54] = {};
  hdr[0] = 'B';
  hdr[1] = 'M';
  std::memcpy(&hdr[2], &fileSz, 4);
  hdr[10] = 54;
  hdr[14] = 40;
  const int w = dstW, h = dstH;
  std::memcpy(&hdr[18], &w, 4);
  std::memcpy(&hdr[22], &h, 4);
  hdr[26] = 1;
  hdr[28] = 24;
  std::memcpy(&hdr[34], &dataSz, 4);
  const bool ok = std::fwrite(hdr, 1, 54, f) == 54 &&
                  std::fwrite(bmp.data(), 1, bmp.size(), f) == bmp.size();
  std::fclose(f);
  return ok;
}

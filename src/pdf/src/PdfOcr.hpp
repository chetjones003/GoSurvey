#pragma once

#include "GoSurvey/Pdf/PdfDocument.hpp"
#include "GoSurvey/Pdf/PdfDimAudit.hpp"

namespace pdfview {

struct OcrReading {
  std::vector<DimText> texts;
  double slope = 0;
};

/// Recognize conservative printed text in a rendered page region. Coordinates in
/// the region and returned boxes use page points with a bottom-up origin.
OcrReading RecognizePdfOcr(const Bitmap& bitmap, const ObjBox& region, const ObjBox& selection,
                           const std::filesystem::path& fonts, const std::function<bool()>& cancel,
                           OcrFontRaster rasterize);

} // namespace pdfview

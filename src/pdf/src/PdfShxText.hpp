#pragma once

#include "GoSurvey/Pdf/PdfDocument.hpp"

#include <cstddef>
#include <filesystem>

namespace pdfview {

inline constexpr std::size_t kMaxShxStrokes = 30000;

ExtractResult ExtractShxStrokes(const std::vector<DimSeg>& segments, const ObjBox& region,
                                const std::filesystem::path& fonts, const std::function<bool()>& cancel = {});

} // namespace pdfview

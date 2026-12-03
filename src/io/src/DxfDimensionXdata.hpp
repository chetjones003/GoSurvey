#pragma once

#include "GsAnnotationJson.hpp"

#include <string>
#include <unordered_map>
#include <utility>

namespace dxf_dimension {

inline CadAnnotation InDrawingFrame(CadAnnotation annotation, double dx, double dy) {
  const ray3d::Vec3 delta{dx, dy, 0.0};
  const auto axes = CadAnnotationPlaneAxes(annotation);
  CadAnnotationShiftInPlane(annotation, ray3d::Dot(delta, axes.xAxis), ray3d::Dot(delta, axes.yAxis),
                            ray3d::Dot(delta, axes.zAxis));
  return annotation;
}

inline constexpr char kMarker[] = "GOSURVEY_DIMENSION_V1";

struct Definition {
  CadAnnotation annotation;
  double originX;
  double originY;
};

template <typename EmitPair>
void WriteDefinition(const CadAnnotation& annotation, double originX, double originY, const EmitPair& emit) {
  nlohmann::json data;
  CadAnnotationToJson(annotation, data);
  data["originX"] = originX;
  data["originY"] = originY;
  std::string payload;
  for (const char c : data.dump(-1, ' ', true, nlohmann::json::error_handler_t::replace)) {
    // The DXF tokenizer trims values, including spaces at the ends of chunks.
    if (c == ' ')
      payload += R"(\u0020)";
    else
      payload += c;
  }
  // DXF group 1000 has a 255-byte limit. Leave room for readers that include the terminator.
  constexpr size_t chunkSize = 250;
  if (payload.size() > 12000)
    return;
  emit(1001, "GOSURVEY");
  emit(1000, kMarker);
  for (size_t i = 0; i < payload.size(); i += chunkSize)
    emit(1000, payload.substr(i, chunkSize));
}

template <typename Pairs>
std::string ReadData(const Pairs& pairs, size_t start, size_t end) {
  for (size_t i = start; i + 1 < end; ++i) {
    if (pairs[i].code != 1001 || pairs[i].value != "GOSURVEY" ||
        pairs[i + 1].code != 1000 || pairs[i + 1].value != kMarker)
      continue;
    std::string payload;
    for (i += 2; i < end && pairs[i].code == 1000; ++i) {
      if (payload.size() + pairs[i].value.size() > 12000)
        return {};
      payload += pairs[i].value;
    }
    return payload;
  }
  return {};
}

template <typename Pairs, typename PaperSpacePredicate>
std::unordered_map<std::string, Definition> ReadDefinitions(const Pairs& pairs, size_t begin, size_t end,
                                                            PaperSpacePredicate isPaperSpace) {
  std::unordered_map<std::string, Definition> definitions;
  for (size_t start = begin; start < end;) {
    size_t next = start + 1;
    while (next < end && pairs[next].code != 0)
      ++next;
    if (pairs[start].code == 0 && pairs[start].value == "TEXT" &&
        !isPaperSpace(pairs, start + 1, next)) {
      const std::string payload = ReadData(pairs, start + 1, next);
      if (!payload.empty()) {
        try {
          const auto data = nlohmann::json::parse(payload);
          CadAnnotation annotation = CadAnnotationFromJson(data);
          if (annotation.kind == CadAnnotation::Kind::DimAngular || annotation.kind == CadAnnotation::Kind::DimAligned ||
              annotation.kind == CadAnnotation::Kind::DimLinear) {
            for (size_t i = start + 1; i < next; ++i) {
              if (pairs[i].code != 5)
                continue;
              definitions.emplace(pairs[i].value, Definition{std::move(annotation),
                                                            data.at("originX").get<double>(),
                                                            data.at("originY").get<double>()});
              break;
            }
          }
        } catch (const nlohmann::json::exception&) {
          // Keep the ordinary LINE and TEXT entities when the definition cannot be decoded.
        }
      }
    }
    start = next;
  }
  return definitions;
}

}  // namespace dxf_dimension

#include "LibreDwgCivil.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace libredwgcivil {
namespace {

bool ReadU32(const unsigned char* bytes, std::size_t size, std::size_t offset, uint32_t* value) {
  if (bytes == nullptr || value == nullptr || offset > size || size - offset < 4)
    return false;
  *value = static_cast<uint32_t>(bytes[offset]) |
           (static_cast<uint32_t>(bytes[offset + 1]) << 8) |
           (static_cast<uint32_t>(bytes[offset + 2]) << 16) |
           (static_cast<uint32_t>(bytes[offset + 3]) << 24);
  return true;
}

bool ReadDouble(const unsigned char* bytes, std::size_t size, std::size_t offset, double* value) {
  if (bytes == nullptr || value == nullptr || offset > size || size - offset < sizeof(double))
    return false;
  std::memcpy(value, bytes + offset, sizeof(*value));
  return std::isfinite(*value);
}

bool ReadBits(const unsigned char* bytes, std::size_t bitCount, std::size_t offset,
              unsigned bitLength, uint32_t* value) {
  if (bytes == nullptr || value == nullptr || offset > bitCount ||
      bitLength > bitCount - offset || bitLength > 32)
    return false;
  uint32_t result = 0;
  for (unsigned bit = 0; bit < bitLength; ++bit) {
    const std::size_t sourceBit = offset + bit;
    result = (result << 1) | ((bytes[sourceBit / 8] >> (7 - sourceBit % 8)) & 1u);
  }
  *value = result;
  return true;
}

class Cursor {
 public:
  Cursor(const unsigned char* bytes, std::size_t count, std::size_t start = 0)
      : position(start), bytes_(bytes), count_(count) {}
  bool Read(unsigned length, uint32_t* value) {
    if (!ReadBits(bytes_, count_, position, length, value)) return false;
    position += length;
    return true;
  }
  bool Short(uint32_t* value) { return Integer(2, true, value); }
  bool Long(uint32_t* value) { return Integer(4, false, value); }
  bool Double(double* value) {
    uint32_t code = 0;
    if (!Read(2, &code)) return false;
    if (code == 1 || code == 2) { *value = code == 1 ? 1.0 : 0.0; return true; }
    if (code != 0) return false;
    uint64_t encoded = 0;
    for (unsigned i = 0; i < 8; ++i) {
      uint32_t octet = 0;
      if (!Read(8, &octet)) return false;
      encoded |= static_cast<uint64_t>(octet) << (i * 8);
    }
    std::memcpy(value, &encoded, sizeof(encoded));
    return std::isfinite(*value);
  }
  bool Text(std::u16string* value) {
    uint32_t length = 0;
    if (!Short(&length) || position > count_ || length > (count_ - position) / 16) return false;
    value->clear();
    value->reserve(length);
    for (uint32_t i = 0; i < length; ++i) {
      uint32_t low = 0, high = 0;
      if (!Read(8, &low) || !Read(8, &high)) return false;
      const auto character = static_cast<char16_t>(low | (high << 8));
      if (character == 0) return false;
      value->push_back(character);
    }
    // Reject malformed UTF-16 rather than silently replacing a drawing-owned style name.
    for (std::size_t i = 0; i < value->size(); ++i) {
      const char16_t character = (*value)[i];
      if (character >= 0xdc00 && character <= 0xdfff) return false;
      if (character >= 0xd800 && character <= 0xdbff) {
        if (++i == value->size() || (*value)[i] < 0xdc00 || (*value)[i] > 0xdfff) return false;
      }
    }
    return true;
  }
  std::size_t position;
 private:
  bool Integer(unsigned octets, bool shortValue, uint32_t* value) {
    uint32_t code = 0;
    if (!Read(2, &code)) return false;
    if (code == 2) { *value = 0; return true; }
    if (code == 1) return Read(8, value);
    if (code == 3) { *value = 256; return shortValue; }
    *value = 0;
    for (unsigned i = 0; i < octets; ++i) {
      uint32_t octet = 0;
      if (!Read(8, &octet)) return false;
      *value |= octet << (i * 8);
    }
    return true;
  }
  const unsigned char* bytes_;
  std::size_t count_;
};

}  // namespace

std::optional<FeatureLineText> DecodeFeatureLineText(const unsigned char* bytes,
    std::size_t bitCount, std::size_t stringStart, std::size_t stringBitCount) {
  uint32_t signature = 0;
  if (bytes == nullptr || stringStart > bitCount || stringBitCount > bitCount - stringStart ||
      !ReadBits(bytes, stringStart, 0, 32, &signature) || signature != 0x54254150)
    return std::nullopt;
  const auto end = stringStart + stringBitCount;
  Cursor strings(bytes, end, stringStart);
  std::u16string type, reserved;
  FeatureLineText result;
  if (!strings.Text(&type) || type != u"AeccImpFeatureLine") return std::nullopt;
  if (strings.position == end) return result;
  if (!strings.Text(&reserved) || !reserved.empty()) return std::nullopt;
  if (strings.position == end) return result;
  if (!strings.Text(&result.description) || !strings.Text(&result.name) ||
      strings.position != end)
    return std::nullopt;
  return result;
}

namespace {

bool ReadLittleDouble(const unsigned char* bytes, std::size_t bitCount, std::size_t offset, double* value);

constexpr uint32_t kOpenFeatureTopology = 0x0c000040;
constexpr uint32_t kClosedFeatureTopology = 0x0c400040;
constexpr double kMaxFeatureCoordinate = 1.e10;

class CivilBitWriter {
 public:
  void Bits(unsigned width, uint32_t value) {
    while (width != 0) {
      --width;
      const auto offset = output.bitCount++ % 8;
      if (offset == 0) output.bytes.push_back(0);
      output.bytes.back() |= static_cast<unsigned char>(((value >> width) & 1u) << (7 - offset));
    }
  }

  void Short(uint32_t value) {
    if (value == 0) {
      Bits(2, 2);
    } else if (value < 256) {
      Bits(2, 1);
      Bits(8, value);
    } else if (value == 256) {
      Bits(2, 3);
    } else {
      Bits(2, 0);
      Bits(8, value & 0xffu);
      Bits(8, value >> 8);
    }
  }

  void Double(double value) {
    if (value == 0.0 || value == 1.0) {
      Bits(2, value == 0.0 ? 2 : 1);
    } else {
      Bits(2, 0);
      RawDouble(value);
    }
  }

  void RawDouble(double value) {
    uint64_t encoded = 0;
    std::memcpy(&encoded, &value, sizeof(encoded));
    for (unsigned i = 0; i < 64; i += 8)
      Bits(8, static_cast<uint32_t>((encoded >> i) & 0xffu));
  }

  void RawLong(uint32_t value) {
    for (unsigned i = 0; i < 32; i += 8)
      Bits(8, (value >> i) & 0xffu);
  }

  void Long(uint32_t value) {
    if (value < 256) {
      Short(value);
    } else {
      Bits(2, 0);
      RawLong(value);
    }
  }

  CivilGeometryBits output;
};

bool FeatureBits(Cursor& cursor, unsigned width, uint32_t expected) {
  uint32_t bits = 0;
  return cursor.Read(width, &bits) && bits == expected;
}

struct FeatureSegment {
  uint32_t start = 0;
  std::vector<std::pair<uint32_t, double>> elevationPoints;
  double bulge = 0.0;
  bool last = false;
};

bool ReadFeatureSegment(Cursor& data, bool closed, bool siteGraph, FeatureSegment& segment) {
  const auto begin = data.position;
  uint32_t code = 0;
  if (!data.Read(2, &code)) return false;
  if (code == 2) {
    uint32_t flags = 0;
    if (!data.Short(&flags)) return false;
    segment.last = flags == (closed ? 34u : 2u);
    if (flags != 50 && !segment.last) return false;
  } else if (code == 1) {
    data.position = begin;
    uint32_t arc = 0;
    if (!data.Read(32, &arc) || !FeatureBits(data, 12, 0xf01)) return false;
    segment.last = arc == (closed ? 0x40422000u : 0x40402000u);
    if (arc != 0x40432000 && !segment.last) return false;
  } else {
    return false;
  }
  uint32_t mode = 0, flags = 0;
  if (!(siteGraph ? data.Long(&segment.start) : data.Short(&segment.start)) ||
      !data.Short(&mode) || mode != (closed ? 2u : 1u) ||
      !data.Short(&flags) || flags != 1)
    return false;
  if (code == 1 && (!data.Double(&segment.bulge) ||
                    segment.bulge == 0.0 || !FeatureBits(data, 2, 2)))
    return false;

  // An intermediate elevation point is an actual vertex in the point table. The segment
  // record supplies its ID, while the other fields described here are the observed flags.
  const uint32_t extensionTag = code == 1 ? 0x40430044 : 0x83004400;
  while (true) {
    const auto extension = data.position;
    if (!FeatureBits(data, 32, extensionTag)) {
      data.position = extension;
      return true;
    }
    uint32_t id = 0;
    double bulge = 0.0;
    if ((code == 1 ? !FeatureBits(data, 12, 0xf01) : !FeatureBits(data, 4, 0)) ||
        !data.Short(&id) || id == 0 || !data.Short(&mode) || mode != 1 ||
        !data.Short(&flags) || flags != 1)
      return false;
    if (code == 1 && (!data.Double(&bulge) || bulge == 0.0 || !FeatureBits(data, 2, 2)))
      return false;
    segment.elevationPoints.emplace_back(id, bulge);
  }
}

std::optional<FeatureLineRecord> ReadFeatureLineGeometryAt(const unsigned char* bytes,
    std::size_t count, std::size_t start, bool hasRelativeSurface, bool siteGraph) {
  Cursor data(bytes, count, start);
  uint32_t nextId = 0, vertexCount = 0, id = 0;
  const auto readId = [&](uint32_t* value) { return siteGraph ? data.Long(value) : data.Short(value); };
  if (!readId(&nextId) || !data.Short(&vertexCount) || vertexCount < 2 ||
      vertexCount >= nextId || !readId(&id) || (!siteGraph && id != 1))
    return std::nullopt;

  std::unordered_map<uint32_t, FeatureLineVertex> vertices;
  for (uint32_t i = 0; i < vertexCount; ++i) {
    FeatureLineVertex vertex;
    uint32_t flags = 0;
    if (id == 0 || id >= nextId || !data.Double(&vertex.point.x) ||
        !data.Double(&vertex.point.y) || !data.Double(&vertex.point.z) ||
        std::fabs(vertex.point.x) > kMaxFeatureCoordinate || std::fabs(vertex.point.y) > kMaxFeatureCoordinate ||
        std::fabs(vertex.point.z) > kMaxFeatureCoordinate || !data.Read(3, &flags))
      return std::nullopt;
    if (hasRelativeSurface) {
      double offset = 0.0;
      if ((flags != 0 && flags != 4) || !ReadLittleDouble(bytes, count, data.position, &offset))
        return std::nullopt;
      if (flags == 4) vertex.relativeElevation = offset;
      data.position += 64;
    } else if (flags != 2) {
      return std::nullopt;
    }
    if (!vertices.emplace(id, vertex).second || !readId(&id)) return std::nullopt;
  }

  FeatureLineRecord result;
  uint32_t topology = 0, repeatedCount = 0;
  constexpr uint32_t kSingleLineSiteTopology = 0x0c020040;
  if (id != 0 || !FeatureBits(data, 32, siteGraph ? 0x42901909 : 0x40901901) ||
      !data.Read(32, &topology) ||
      (siteGraph ? topology != kSingleLineSiteTopology
                 : (topology != kOpenFeatureTopology && topology != kClosedFeatureTopology)) ||
      !FeatureBits(data, 2, 0) ||
      !data.Short(&repeatedCount) || repeatedCount != vertexCount || !FeatureBits(data, 2, 2))
    return std::nullopt;
  result.closed = topology == kClosedFeatureTopology;

  std::vector<FeatureSegment> segments;
  do {
    FeatureSegment segment;
    if (segments.size() >= vertexCount || !ReadFeatureSegment(data, result.closed, siteGraph, segment))
      return std::nullopt;
    segments.push_back(std::move(segment));
  } while (!segments.back().last);
  if (result.closed && segments.size() < 2) return std::nullopt;

  const auto append = [&](uint32_t key, double bulge, bool elevationPoint) {
    const auto vertex = vertices.find(key);
    if (vertex == vertices.end()) return false;
    auto value = vertex->second;
    value.elevationPoint = elevationPoint;
    value.bulge = bulge;
    result.vertices.push_back(value);
    vertices.erase(vertex);
    return true;
  };
  for (const auto& segment : segments) {
    if (!append(segment.start, segment.bulge, false)) return std::nullopt;
    for (const auto& [key, bulge] : segment.elevationPoints)
      if (!append(key, bulge, true)) return std::nullopt;
  }
  if (!result.closed) {
    if (vertices.size() != 1) return std::nullopt;
    uint32_t endId = vertices.begin()->first;
    if (siteGraph && (!FeatureBits(data, 10, 0x102) || !FeatureBits(data, 10, 0x10a) ||
                      !data.Long(&endId))) return std::nullopt;
    if (!append(endId, 0.0, false)) return std::nullopt;
  }
  if (!vertices.empty() || result.vertices.size() != vertexCount) return std::nullopt;
  return result;
}

}  // namespace

std::optional<CivilGeometryBits> EncodeFeatureLineTopology(const FeatureLineRecord& record,
                                                          bool hasRelativeSurface) {
  const auto count = record.vertices.size();
  if (count < 2 || count >= std::numeric_limits<uint16_t>::max() ||
      record.vertices.front().elevationPoint ||
      (!record.closed && (record.vertices.back().elevationPoint || record.vertices.back().bulge != 0.0)))
    return std::nullopt;

  CivilBitWriter data;
  data.Bits(32, 0x60040002);
  data.Bits(6, 0);
  data.Short(static_cast<uint32_t>(count + 1));
  data.Short(static_cast<uint32_t>(count));
  for (std::size_t i = 0; i < count; ++i) {
    const auto& vertex = record.vertices[i];
    if (!std::isfinite(vertex.point.x) || std::fabs(vertex.point.x) > kMaxFeatureCoordinate ||
        !std::isfinite(vertex.point.y) || std::fabs(vertex.point.y) > kMaxFeatureCoordinate ||
        !std::isfinite(vertex.point.z) || std::fabs(vertex.point.z) > kMaxFeatureCoordinate ||
        !std::isfinite(vertex.bulge) ||
        (vertex.relativeElevation && (!hasRelativeSurface || !std::isfinite(*vertex.relativeElevation))))
      return std::nullopt;
    data.Short(static_cast<uint32_t>(i + 1));
    data.Double(vertex.point.x);
    data.Double(vertex.point.y);
    data.Double(vertex.point.z);
    data.Bits(3, hasRelativeSurface ? (vertex.relativeElevation ? 4 : 0) : 2);
    if (hasRelativeSurface) data.RawDouble(vertex.relativeElevation.value_or(0.0));
  }
  data.Short(0);
  data.Bits(32, 0x40901901);
  data.Bits(32, record.closed ? kClosedFeatureTopology : kOpenFeatureTopology);
  data.Bits(2, 0);
  data.Short(static_cast<uint32_t>(count));
  data.Bits(2, 2);

  const std::size_t end = record.closed ? count : count - 1;
  std::size_t segmentCount = 0;
  for (std::size_t i = 0; i < end;) {
    ++segmentCount;
    std::size_t next = i + 1;
    while (next < end && record.vertices[next].elevationPoint) ++next;
    const bool last = next == end;
    const bool arc = record.vertices[i].bulge != 0.0;
    if (arc) {
      data.Bits(32, last ? (record.closed ? 0x40422000u : 0x40402000u) : 0x40432000u);
      data.Bits(12, 0xf01);
    } else {
      data.Bits(2, 2);
      data.Short(last ? (record.closed ? 34 : 2) : 50);
    }
    data.Short(static_cast<uint32_t>(i + 1));
    data.Short(record.closed ? 2 : 1);
    data.Short(1);
    if (arc) {
      data.Double(record.vertices[i].bulge);
      data.Bits(2, 2);
    }
    for (++i; i < next; ++i) {
      const double bulge = record.vertices[i].bulge;
      if (arc != (bulge != 0.0)) return std::nullopt;
      data.Bits(32, arc ? 0x40430044u : 0x83004400u);
      data.Bits(arc ? 12 : 4, arc ? 0xf01 : 0);
      data.Short(static_cast<uint32_t>(i + 1));
      data.Short(1);
      data.Short(1);
      if (arc) {
        data.Double(bulge);
        data.Bits(2, 2);
      }
    }
  }
  if (record.closed && segmentCount < 2) return std::nullopt;
  return std::move(data.output);
}

std::optional<FeatureLineRecord> DecodeFeatureLineGeometry(const unsigned char* bytes,
    std::size_t dataBitCount, bool hasRelativeSurface, bool siteGraph) {
  // Civil 3D stores standalone and site feature-line graphs in referenced AECC_FEATURE_STYLE records.
  // Its topology header follows a variable-length list of elevation overrides.
  uint32_t prefix = 0;
  if (!ReadBits(bytes, dataBitCount, 0, 16, &prefix) || prefix != 0x2f81)
    return std::nullopt;
  std::optional<FeatureLineRecord> result;
  for (std::size_t offset = 12; offset + 38 <= dataBitCount; ++offset) {
    uint32_t marker = 0, trailer = 0;
    if (!ReadBits(bytes, dataBitCount, offset, 32, &marker) || marker != 0x60040002 ||
        !ReadBits(bytes, dataBitCount, offset + 32, 6, &trailer) || trailer != 0)
      continue;
    auto record = ReadFeatureLineGeometryAt(bytes, dataBitCount, offset + 38, hasRelativeSurface, siteGraph);
    if (!record) continue;
    if (result) return std::nullopt;
    result = std::move(record);
  }
  return result;
}

std::optional<PointStyleRecord> DecodePointStyle(const unsigned char* bytes, std::size_t bitCount,
                                               std::size_t stringStart, std::size_t stringBitCount) {
  if (bytes == nullptr || stringStart > bitCount || stringBitCount > bitCount - stringStart)
    return std::nullopt;
  Cursor data(bytes, stringStart);
  uint32_t version = 0, nameToken = 0;
  if (!data.Short(&version) || version != 1214 || !data.Long(&nameToken)) return std::nullopt;
  PointStyleRecord result;
  if (nameToken == 30) {
    result.name = u"Standard";  // Revision 1214's predefined Standard style-name token.
  } else if ((nameToken & 0x80000000u) != 0) {
    Cursor strings(bytes, stringStart + stringBitCount, stringStart);
    if (!strings.Text(&result.name) || result.name.empty()) return std::nullopt;
  } else {
    return std::nullopt;
  }
  // The six display components in this revision carry this repeated main-stream header. Locate
  // only bounded records in the main stream, require the known common-style prefix and exactly
  // six components, then validate each typed field and the complete geometry suffix. This also
  // rejects the collection object, which shares AECC_POINT_STYLE with its leaf style records.
  constexpr uint32_t componentHeader = 0x54150950;
  if (data.position > stringStart || stringStart - data.position < 336) return std::nullopt;
  const std::size_t firstComponent = data.position + 336;
  std::array<std::size_t, 6> components{};
  std::size_t count = 0;
  for (std::size_t bit = firstComponent - 32; bit <= stringStart && stringStart - bit >= 32; ++bit) {
    uint32_t header = 0;
    if (!ReadBits(bytes, stringStart, bit, 32, &header)) return std::nullopt;
    if (header != componentHeader) continue;
    if (count == components.size()) return std::nullopt;
    components[count++] = bit + 32;
  }
  if (count != components.size() || components.front() != firstComponent) return std::nullopt;
  for (std::size_t i = 0; i < components.size(); ++i) {
    data.position = components[i];
    uint32_t visible = 0, index = 0, flags = 0, weight = 0;
    auto& component = result.components[i];
    if (!data.Read(1, &visible) || !data.Short(&index) || index != 0 ||
        !data.Long(&component.color) || (component.color >> 24) < 0xc0 ||
        (component.color >> 24) > 0xc8 || !data.Read(8, &flags) || flags != 0 ||
        !data.Short(&weight) || !data.Double(&component.linetypeScale) ||
        component.linetypeScale <= 0.0)
      return std::nullopt;
    component.visible = visible != 0;
    component.lineweight = static_cast<int16_t>(static_cast<uint16_t>(weight));
    if (i + 1 < components.size() && data.position > components[i + 1] - 32)
      return std::nullopt;
  }
  if (data.position > stringStart || stringStart - data.position < 54) return std::nullopt;
  data.position += 54;
  uint32_t reserved = 0, marker = 0;
  if (!data.Short(&reserved) || reserved != 0 || !data.Short(&marker) ||
      (marker & ~0x7fu) != 0 || (marker & 0x1fu) > 4 ||
      !data.Double(&result.rotation) || !data.Double(&result.size) || result.size <= 0.0 ||
      !data.Read(8, &result.sizeType) || result.sizeType > 3 ||
      !data.Read(8, &result.markerType) || result.markerType > 2)
    return std::nullopt;
  result.customMarker = marker & 0x1fu;
  result.markerOverlay = marker >> 5;
  for (double& scale : result.fixedScale)
    if (!data.Double(&scale)) return std::nullopt;
  if (!data.Read(8, &reserved) || reserved != 9 ||
      !data.Short(&result.orientation) || result.orientation > 2 ||
      !data.Read(8, &result.display3dType) || result.display3dType > 2 ||
      !data.Double(&result.elevation) || !data.Double(&result.scaleFactor) ||
      result.scaleFactor <= 0.0 || data.position != stringStart)
    return std::nullopt;
  return result;
}

std::optional<std::vector<uint64_t>> DecodeHandles(const unsigned char* bytes, std::size_t bitCount,
    std::size_t start, std::size_t count, uint64_t objectHandle) {
  if (bytes == nullptr || start > bitCount || count > (bitCount - start) / 8) return std::nullopt;
  Cursor data(bytes, bitCount, start);
  std::vector<uint64_t> handles;
  handles.reserve(count);
  for (std::size_t i = 0; i < count; ++i) {
    uint32_t code = 0, size = 0;
    if (!data.Read(4, &code) || !data.Read(4, &size) || size > 8) return std::nullopt;
    uint64_t value = 0;
    for (uint32_t j = 0; j < size; ++j) {
      uint32_t octet = 0;
      if (!data.Read(8, &octet)) return std::nullopt;
      value = (value << 8) | octet;
    }
    if (code == 6) value = 1;
    if (code == 8) value = 1;
    if (code == 6 || code == 10) {
      if (value > (std::numeric_limits<uint64_t>::max)() - objectHandle) return std::nullopt;
      value += objectHandle;
    } else if (code == 8 || code == 12) {
      if (value > objectHandle) return std::nullopt;
      value = objectHandle - value;
    } else if (code > 5) {
      return std::nullopt;
    }
    handles.push_back(value);
  }
  return handles;
}

double NormalizeCivilElevation(double z) {
  return (!std::isfinite(z) || std::fabs(z) >= 1.0e19) ? 0.0 : z;
}

SurveyPointLabelStyle CivilLabelContentsToSurveyLabelStyle(
    const std::vector<std::string>& civilTextContents) {
  return SurveyPointLabelStyleFromCivilContents(civilTextContents);
}

static std::optional<std::vector<PointLocation>> DecodePointNodeLocationsImpl(
    const unsigned char* bytes, std::size_t bitCount, std::size_t* end) {
  // Civil 3D's AECC_POINT_NODE begins with a 35-bit revision prefix (BS 1214 + revision bits),
  // followed by the BL point count. Each point record is: BL coordinate flag (1), three BD
  // coordinates (X, Y, Z; unset elevation uses -1e20), BL point number, and a BS flags word
  // (bit 0x0010 = locked, bit 0x0020 = label visible).
  uint32_t signature = 0, revision = 0;
  if (!ReadBits(bytes, bitCount, 0, 16, &signature) || signature != 0x2f81 ||
      !ReadBits(bytes, bitCount, 16, 19, &revision) || revision != 0x9152)
    return std::nullopt;
  Cursor data(bytes, bitCount, 35);
  uint32_t count = 0;
  if (!data.Long(&count) || count > (bitCount - data.position) / 20)
    return std::nullopt;
  std::vector<PointLocation> points;
  points.reserve(count);
  std::unordered_set<int> identities;
  for (uint32_t i = 0; i < count; ++i) {
    uint32_t flag = 0, number = 0, pointFlags = 0;
    PointLocation point;
    if (!data.Long(&flag) || flag != 1 || !data.Double(&point.location.x) ||
        !data.Double(&point.location.y) || !data.Double(&point.location.z) ||
        !data.Long(&number) || number == 0 ||
        number > static_cast<uint32_t>((std::numeric_limits<int>::max)()) ||
        !data.Short(&pointFlags))
      return std::nullopt;
    point.location.z = NormalizeCivilElevation(point.location.z);
    point.number = static_cast<int>(number);
    point.labelVisible = (pointFlags & 0x0020u) != 0;
    if (!identities.insert(point.number).second) return std::nullopt;
    points.push_back(point);
  }
  if (end != nullptr) *end = data.position;
  return points;
}

std::optional<CivilGeometryBits> EncodePointNodeLocations(const std::vector<PointLocation>& points) {
  if (points.size() > UINT32_MAX) return std::nullopt;
  CivilBitWriter data;
  data.Bits(16, 0x2f81);
  data.Bits(19, 0x9152);
  data.Long(static_cast<uint32_t>(points.size()));
  std::unordered_set<int> numbers;
  for (const auto& point : points) {
    if (point.number <= 0 || !numbers.insert(point.number).second ||
        !std::isfinite(point.location.x) || !std::isfinite(point.location.y) ||
        !std::isfinite(point.location.z) || std::fabs(point.location.z) >= 1.e19)
      return std::nullopt;
    data.Long(1);
    data.Double(point.location.x);
    data.Double(point.location.y);
    data.Double(point.location.z);
    data.Long(static_cast<uint32_t>(point.number));
    data.Short(point.labelVisible ? 0x20 : 0);
  }
  return std::move(data.output);
}

std::optional<std::vector<PointLocation>> DecodePointNodeLocations(
    const unsigned char* bytes, std::size_t bitCount) {
  return DecodePointNodeLocationsImpl(bytes, bitCount, nullptr);
}

std::optional<std::vector<std::pair<int, uint64_t>>> DecodePointNodeMarkerStyles(
    const unsigned char* bytes, std::size_t bitCount, std::size_t handleStart,
    std::size_t commonHandles, uint64_t objectHandle) {
  std::size_t position = 0;
  const auto points = DecodePointNodeLocationsImpl(bytes, bitCount, &position);
  if (!points.has_value() || handleStart > bitCount || position > handleStart) return std::nullopt;
  Cursor data(bytes, handleStart, position);
  uint32_t count = 0;
  if (!data.Long(&count) || count > points->size()) return std::nullopt;
  std::unordered_set<int> identities;
  for (const auto& point : *points) identities.insert(point.number);
  std::vector<int> numbers;
  numbers.reserve(count);
  for (uint32_t i = 0; i < count; ++i) {
    uint32_t number = 0;
    if (!data.Long(&number) || number > static_cast<uint32_t>((std::numeric_limits<int>::max)()) ||
        identities.erase(static_cast<int>(number)) != 1) return std::nullopt;
    numbers.push_back(static_cast<int>(number));
  }
  if (count > (std::numeric_limits<std::size_t>::max)() - commonHandles) return std::nullopt;
  const auto handles = DecodeHandles(bytes, bitCount, handleStart, commonHandles + count, objectHandle);
  if (!handles.has_value()) return std::nullopt;
  std::vector<std::pair<int, uint64_t>> styles;
  styles.reserve(count);
  for (std::size_t i = 0; i < numbers.size(); ++i)
    styles.emplace_back(numbers[i], (*handles)[commonHandles + i]);
  return styles;
}

std::optional<std::vector<std::pair<int, uint64_t>>> DecodePointNodeLabelStyles(
    const unsigned char* bytes, std::size_t bitCount, std::size_t handleStart,
    std::size_t commonHandles, uint64_t objectHandle) {
  std::size_t position = 0;
  const auto points = DecodePointNodeLocationsImpl(bytes, bitCount, &position);
  if (!points.has_value() || handleStart > bitCount || position > handleStart) return std::nullopt;
  Cursor data(bytes, handleStart, position);
  std::unordered_set<int> owned;
  for (const auto& point : *points) owned.insert(point.number);

  uint32_t markerCount = 0;
  if (!data.Long(&markerCount) || markerCount > points->size()) return std::nullopt;
  for (uint32_t i = 0; i < markerCount; ++i) {
    uint32_t number = 0;
    if (!data.Long(&number) || number > static_cast<uint32_t>((std::numeric_limits<int>::max)()) ||
        owned.count(static_cast<int>(number)) != 1)
      return std::nullopt;
  }

  uint32_t labelCount = 0;
  if (!data.Long(&labelCount) || labelCount > points->size()) return std::nullopt;
  std::unordered_set<int> labelIdentities = owned;
  std::vector<int> labelNumbers;
  labelNumbers.reserve(labelCount);
  for (uint32_t i = 0; i < labelCount; ++i) {
    uint32_t number = 0;
    if (!data.Long(&number) || number > static_cast<uint32_t>((std::numeric_limits<int>::max)()) ||
        labelIdentities.erase(static_cast<int>(number)) != 1)
      return std::nullopt;
    labelNumbers.push_back(static_cast<int>(number));
  }
  if (markerCount > (std::numeric_limits<std::size_t>::max)() - commonHandles ||
      labelCount > (std::numeric_limits<std::size_t>::max)() - (commonHandles + markerCount))
    return std::nullopt;
  const std::size_t totalHandles = commonHandles + markerCount + labelCount;
  const auto handles = DecodeHandles(bytes, bitCount, handleStart, totalHandles, objectHandle);
  if (!handles.has_value()) return std::nullopt;
  std::vector<std::pair<int, uint64_t>> styles;
  styles.reserve(labelCount);
  for (std::size_t i = 0; i < labelNumbers.size(); ++i)
    styles.emplace_back(labelNumbers[i], (*handles)[commonHandles + markerCount + i]);
  return styles;
}

std::optional<CadPoint> DecodeCogoPointProxyCenter(const unsigned char* preview,
                                                   std::size_t previewSize) {
  // Civil 3D writes this preview as a versioned proxy-graphics stream. The first eight bytes
  // contain its total byte count and chunk count (8 is also accepted for earlier validated
  // drawings). Opcode 6 is a 3D polyline containing an RL vertex count and packed 3RD coordinates.
  if (preview == nullptr || previewSize < 16)
    return std::nullopt;

  uint32_t declaredSize = 0;
  uint32_t declaredChunks = 0;
  if (!ReadU32(preview, previewSize, 0, &declaredSize) ||
      !ReadU32(preview, previewSize, 4, &declaredChunks) || declaredSize != previewSize)
    return std::nullopt;

  CadPoint center{};
  double minimum[3] = {std::numeric_limits<double>::infinity(),
                       std::numeric_limits<double>::infinity(),
                       std::numeric_limits<double>::infinity()};
  double maximum[3] = {-std::numeric_limits<double>::infinity(),
                       -std::numeric_limits<double>::infinity(),
                       -std::numeric_limits<double>::infinity()};
  std::size_t vertexCount = 0;
  uint32_t chunks = 0;

  for (std::size_t offset = 8; offset < previewSize; ++chunks) {
    uint32_t chunkSize = 0;
    uint32_t opcode = 0;
    if (previewSize - offset < 8 || !ReadU32(preview, previewSize, offset, &chunkSize) ||
        !ReadU32(preview, previewSize, offset + 4, &opcode) || chunkSize < 8 ||
        chunkSize > previewSize - offset)
      return std::nullopt;

    if (opcode == 6) {
      uint32_t count = 0;
      if (chunkSize < 12 || !ReadU32(preview, previewSize, offset + 8, &count) ||
          count > (chunkSize - 12) / (3 * sizeof(double)))
        return std::nullopt;
      for (uint32_t vertex = 0; vertex < count; ++vertex) {
        for (unsigned axis = 0; axis < 3; ++axis) {
          double coordinate = 0.0;
          const std::size_t position = offset + 12 +
                                       (static_cast<std::size_t>(vertex) * 3 + axis) * sizeof(double);
          if (!ReadDouble(preview, previewSize, position, &coordinate))
            return std::nullopt;
          minimum[axis] = (std::min)(minimum[axis], coordinate);
          maximum[axis] = (std::max)(maximum[axis], coordinate);
        }
        ++vertexCount;
      }
    }
    offset += chunkSize;
  }

  if (declaredChunks != 8 && declaredChunks != chunks)
    return std::nullopt;
  if (vertexCount == 0 || !std::isfinite(minimum[0]) || !std::isfinite(minimum[1]) ||
      !std::isfinite(minimum[2]) || !std::isfinite(maximum[0]) || !std::isfinite(maximum[1]) ||
      !std::isfinite(maximum[2]))
    return std::nullopt;

  center.x = minimum[0] + (maximum[0] - minimum[0]) * 0.5;
  center.y = minimum[1] + (maximum[1] - minimum[1]) * 0.5;
  center.z = NormalizeCivilElevation(minimum[2] + (maximum[2] - minimum[2]) * 0.5);
  return center;
}

std::optional<CivilGeometryBits> EncodeCogoPointNumber(int number) {
  if (number <= 0) return std::nullopt;
  CivilBitWriter data;
  data.Long(static_cast<uint32_t>(number));
  return std::move(data.output);
}

std::optional<int> DecodeCogoPointNumber(const unsigned char* unknownBits,
                                         std::size_t unknownBitCount) {
  uint32_t signature = 0;
  uint32_t code = 0;
  if (!ReadBits(unknownBits, unknownBitCount, 0, 16, &signature) || signature != 0x2f81 ||
      !ReadBits(unknownBits, unknownBitCount, 18, 2, &code))
    return std::nullopt;

  uint32_t number = 0;
  if (code == 0) {
    uint32_t serialized = 0;
    if (!ReadBits(unknownBits, unknownBitCount, 20, 32, &serialized))
      return std::nullopt;
    // DWG's RL is byte-little-endian even though its containing bit stream is read MSB first.
    number = ((serialized & 0x000000ffu) << 24) | ((serialized & 0x0000ff00u) << 8) |
             ((serialized & 0x00ff0000u) >> 8) | ((serialized & 0xff000000u) >> 24);
  } else if (code == 1) {
    if (!ReadBits(unknownBits, unknownBitCount, 20, 8, &number))
      return std::nullopt;
  } else if (code == 2) {
    number = 0;
  } else {
    return std::nullopt;
  }

  if (number == 0 || number > static_cast<uint32_t>((std::numeric_limits<int>::max)()))
    return std::nullopt;
  return static_cast<int>(number);
}

std::optional<std::vector<std::vector<CadPoint>>> DecodeProxyGraphicPolylines(
    const unsigned char* preview, std::size_t previewSize) {
  // The stream is the same versioned vector format used by the COGO marker preview. Chunk sizes
  // make unknown graphics operations safely skippable while preserving the polyline vertices that
  // GoSurvey can display without the Civil 3D runtime.
  if (preview == nullptr || previewSize < 8)
    return std::nullopt;

  // The second header word is the number of chunks that follow (every preview in the supplied
  // drawings agrees); 8 is also accepted, as the first drawings' previews were validated against it.
  uint32_t declaredSize = 0;
  uint32_t declaredChunks = 0;
  if (!ReadU32(preview, previewSize, 0, &declaredSize) ||
      !ReadU32(preview, previewSize, 4, &declaredChunks) || declaredSize != previewSize)
    return std::nullopt;

  std::vector<std::vector<CadPoint>> polylines;
  uint32_t chunks = 0;
  for (std::size_t offset = 8; offset < previewSize; ++chunks) {
    uint32_t chunkSize = 0;
    uint32_t opcode = 0;
    if (previewSize - offset < 8 || !ReadU32(preview, previewSize, offset, &chunkSize) ||
        !ReadU32(preview, previewSize, offset + 4, &opcode) || chunkSize < 8 ||
        chunkSize > previewSize - offset)
      return std::nullopt;

    if (opcode == 6) {
      uint32_t count = 0;
      if (chunkSize < 12 || !ReadU32(preview, previewSize, offset + 8, &count) ||
          count > (chunkSize - 12) / (3 * sizeof(double)))
        return std::nullopt;
      std::vector<CadPoint> vertices;
      vertices.reserve(count);
      for (uint32_t vertex = 0; vertex < count; ++vertex) {
        CadPoint point{};
        double* axes[] = {&point.x, &point.y, &point.z};
        for (unsigned axis = 0; axis < 3; ++axis) {
          const std::size_t position = offset + 12 +
              (static_cast<std::size_t>(vertex) * 3 + axis) * sizeof(double);
          if (!ReadDouble(preview, previewSize, position, axes[axis]))
            return std::nullopt;
        }
        vertices.push_back(point);
      }
      if (vertices.size() >= 2)
        polylines.push_back(std::move(vertices));
    }
    offset += chunkSize;
  }
  if (declaredChunks != 8 && declaredChunks != chunks) return std::nullopt;
  return polylines;
}

namespace {

// The payload starts with a 16-bit signature followed by the 19-bit object revision.
// Revisions using the same table layout are checked by ReadTinTables.
constexpr uint32_t kTinSignature = 0x5430;
// Each vertex is 3 doubles (192 bits) plus a 64-bit separator; the first four are the surface's
// superstructure corners. After the last vertex's coordinates come a compact triangle count and
// the triangle records. A triangle record is eight 32-bit words: three vertex indices, three
// neighbour triangle indices (0xffffffff = none), a flag word and 0xffffffff.
constexpr std::size_t kTinRecordBits = 256;
constexpr std::size_t kTinCoordinateBits = 192;
constexpr std::size_t kTinMinVertices = 7;  // four corners and at least one triangle's worth of points
// Bit 0 hides a triangle (superstructure or outside the boundaries). The other defined bits
// (0x38) are edge attributes that do not affect display.
constexpr uint32_t kTinKnownFlags = 0x39;
constexpr uint32_t kTinHiddenFlag = 0x01;
constexpr uint32_t kTinNone = 0xffffffffu;
// The name's compact length follows the triangle table by a fixed 29-bit run of counters.
constexpr std::size_t kTinNameOffset = 29;

bool ReadOctet(const unsigned char* bytes, std::size_t bitCount, std::size_t offset, uint32_t* value) {
  if (offset > bitCount || bitCount - offset < 8) return false;
  const std::size_t index = offset / 8;
  const unsigned shift = static_cast<unsigned>(offset % 8);
  uint32_t window = static_cast<uint32_t>(bytes[index]) << 8;
  if (shift != 0) window |= bytes[index + 1];
  *value = (window >> (8 - shift)) & 0xffu;
  return true;
}

bool ReadLittleU32(const unsigned char* bytes, std::size_t bitCount, std::size_t offset, uint32_t* value) {
  *value = 0;
  for (unsigned i = 0; i < 4; ++i) {
    uint32_t octet = 0;
    if (!ReadOctet(bytes, bitCount, offset + i * 8, &octet)) return false;
    *value |= octet << (i * 8);
  }
  return true;
}

bool ReadLittleDouble(const unsigned char* bytes, std::size_t bitCount, std::size_t offset, double* value) {
  uint64_t encoded = 0;
  for (unsigned i = 0; i < 8; ++i) {
    uint32_t octet = 0;
    if (!ReadOctet(bytes, bitCount, offset + i * 8, &octet)) return false;
    encoded |= static_cast<uint64_t>(octet) << (i * 8);
  }
  std::memcpy(value, &encoded, sizeof(encoded));
  return std::isfinite(*value);
}

// A survey coordinate is zero or at a magnitude that is neither denormal garbage nor astronomical;
// misaligned reads of the surrounding integer data almost never satisfy this for three doubles.
bool PlausibleCoordinate(double value) {
  const double magnitude = std::fabs(value);
  return value == 0.0 || (magnitude >= 1.e-6 && magnitude <= 1.e10);
}

bool PlausibleVertexAt(const unsigned char* bytes, std::size_t bitCount, std::size_t offset) {
  for (unsigned axis = 0; axis < 3; ++axis) {
    double value = 0.0;
    if (!ReadLittleDouble(bytes, bitCount, offset + axis * 64, &value))
      return false;
    // A difference surface can have residual elevations close to zero after subtraction.
    if (axis == 2) {
      if (std::fabs(value) > 1.e10) return false;
    } else if (!PlausibleCoordinate(value)) {
      return false;
    }
  }
  return true;
}

std::u16string ReadTinMetadataName(const unsigned char* bytes, std::size_t bitCount, std::size_t tableEnd) {
  // In the metadata after the edit records, the name and description precede a compact zero,
  // two bytes of flags, and a 13-bit tag. Edit records can contain their own text fields.
  constexpr uint32_t kMetadataTailTag = 0x1330;
  std::u16string name;
  for (std::size_t start = tableEnd; start < bitCount; ++start) {
    Cursor probe(bytes, bitCount, start);
    uint32_t nameLength = 0;
    if (!probe.Short(&nameLength) || nameLength == 0 || nameLength > (bitCount - probe.position) / 16)
      continue;
    probe.position += nameLength * 16;
    uint32_t descriptionLength = 0;
    if (!probe.Short(&descriptionLength) || descriptionLength > (bitCount - probe.position) / 16)
      continue;
    probe.position += descriptionLength * 16;
    uint32_t marker = 0, flags = 0, tag = 0;
    if (!probe.Read(2, &marker) || marker != 2 || !probe.Read(16, &flags) ||
        !probe.Read(13, &tag) || tag != kMetadataTailTag)
      continue;
    Cursor metadata(bytes, bitCount, start);
    std::u16string candidate, description;
    if (metadata.Text(&candidate) && metadata.Text(&description) &&
        std::none_of(candidate.begin(), candidate.end(), [](char16_t ch) { return ch < u' '; }))
      name = std::move(candidate);
  }
  return name;
}

std::optional<TinSurfaceRecord> ReadTinTables(const unsigned char* bytes, std::size_t bitCount,
                                              std::size_t firstVertex, std::size_t vertexCount,
                                              TinSurfaceIdentity* identity, std::size_t* metadataStart) {
  Cursor header(bytes, bitCount, firstVertex + (vertexCount - 1) * kTinRecordBits + kTinCoordinateBits);
  uint32_t triangleCount = 0;
  if (!header.Long(&triangleCount) || triangleCount == 0 || triangleCount > 2 * vertexCount ||
      header.position > bitCount || (bitCount - header.position) / kTinRecordBits < triangleCount)
    return std::nullopt;
  const std::size_t tableStart = header.position;
  const std::size_t tableEnd = tableStart + static_cast<std::size_t>(triangleCount) * kTinRecordBits;
  if (metadataStart) *metadataStart = std::min(*metadataStart, tableEnd);

  std::vector<double> allVertices(vertexCount * 3);
  for (std::size_t i = 0; i < vertexCount; ++i)
    for (unsigned axis = 0; axis < 3; ++axis)
      if (!ReadLittleDouble(bytes, bitCount, firstVertex + i * kTinRecordBits + axis * 64,
                            &allVertices[i * 3 + axis]))
        return std::nullopt;

  struct Triangle { uint32_t vertex[3]; bool hidden; };
  std::vector<Triangle> triangles(triangleCount);
  for (uint32_t t = 0; t < triangleCount; ++t) {
    uint32_t word[8] = {};
    for (unsigned i = 0; i < 8; ++i)
      if (!ReadLittleU32(bytes, bitCount, tableStart + t * kTinRecordBits + i * 32, &word[i]))
        return std::nullopt;
    for (unsigned i = 0; i < 3; ++i) {
      if (word[i] >= vertexCount) return std::nullopt;
      if (word[3 + i] != kTinNone && word[3 + i] >= triangleCount) return std::nullopt;
    }
    if (word[0] == word[1] || word[1] == word[2] || word[0] == word[2] ||
        (word[6] & ~kTinKnownFlags) != 0 || word[7] != kTinNone)
      return std::nullopt;
    triangles[t] = {{word[0], word[1], word[2]}, (word[6] & kTinHiddenFlag) != 0};
  }

  TinSurfaceRecord result;
  result.name = ReadTinMetadataName(bytes, bitCount, tableEnd);
  if (result.name.empty()) {
    Cursor name(bytes, bitCount, tableEnd + kTinNameOffset);
    if (!name.Text(&result.name)) result.name.clear();
  }
  if (identity && !result.name.empty()) identity->name = result.name;

  // Keep only the vertices a visible triangle uses, in source order.
  std::vector<uint32_t> remap(vertexCount, kTinNone);
  for (const Triangle& triangle : triangles) {
    if (triangle.hidden) { ++result.hiddenTriangles; continue; }
    for (unsigned i = 0; i < 3; ++i) remap[triangle.vertex[i]] = 0;
  }
  uint32_t next = 0;
  for (std::size_t i = 0; i < vertexCount; ++i) {
    if (remap[i] == kTinNone) continue;
    remap[i] = next++;
    result.vertsXyz.insert(result.vertsXyz.end(), allVertices.begin() + static_cast<std::ptrdiff_t>(i * 3),
                           allVertices.begin() + static_cast<std::ptrdiff_t>(i * 3 + 3));
  }
  if (next == 0) return std::nullopt;
  for (const Triangle& triangle : triangles) {
    if (triangle.hidden) continue;
    for (unsigned i = 0; i < 3; ++i) result.indices.push_back(remap[triangle.vertex[i]]);
  }

  return result;
}

// Component records share the point style's repeated main-stream header. A surface style carries
// 25 of them; the first twelve are the plan components in the Civil API's display-type order.
constexpr uint32_t kStyleComponentHeader = 0x54150950;
constexpr std::size_t kStyleComponentCount = 25;
// Every contour value in a surface style is preceded by the tag 0x460102. Ten tagged values appear
// in a fixed order: depression interval, a pair holding the minor interval and the base elevation
// interval, two 100s, a 1, the depression tick length, a 0, the major interval and a 0 (verified
// against nine styles). Styles written by Civil 3D's copy command store that pair as (minor, base);
// the original styles store (base, minor). A base interval of 0 is the only case seen, so the minor
// interval is the one non-zero member of the pair, and a pair with two non-zero members is refused.
constexpr std::size_t kStyleValueCount = 10;
constexpr std::size_t kStyleIntervalPairIndex = 1;
constexpr std::size_t kStyleMajorIndex = 8;
// The same tag family (0x4601TT) introduces every field; TT is the field's type. The smoothing
// factor is the first type-1 (compact short) value, and the smoothing flag is the bit 7 after the
// end of the fifth of the seven type-3 tags (verified on 22 styles and variants in both layouts).
constexpr uint32_t kStyleTagFamily = 0x4601;
constexpr uint32_t kStyleShortType = 1, kStyleValueType = 2, kStyleGroupType = 3;
constexpr std::size_t kStyleGroupCount = 7, kStyleSmoothGroup = 4, kStyleSmoothFlagOffset = 7;

}  // namespace

std::optional<double> DecodeDrawingScale(const unsigned char* bytes, std::size_t bitCount) {
  uint32_t signature = 0;
  double scale = 0;
  if (!ReadBits(bytes, bitCount, 0, 32, &signature) || signature != 0x5434d150 ||
      !ReadLittleDouble(bytes, bitCount, 131, &scale) || scale <= 0 || scale > 1.e9)
    return std::nullopt;
  return scale;
}

std::optional<PointTableRecord> DecodePointTable(const unsigned char* bytes, std::size_t bitCount,
                                               std::size_t stringStart) {
  constexpr std::size_t kMatricesBits = 2 * 16 * 64, kFooterBits = 19;
  uint32_t signature = 0, footer = 0, rowTag = 0;
  if (bytes == nullptr || stringStart > bitCount || stringStart < kMatricesBits + kFooterBits + 130 ||
      !ReadBits(bytes, bitCount, 0, 32, &signature) || signature != 0x54254150 ||
      !ReadBits(bytes, bitCount, stringStart - kFooterBits, 19, &footer) ||
      footer != 0b0001011111000000100u) return std::nullopt;
  const std::size_t matrices = stringStart - kMatricesBits - kFooterBits;
  const std::size_t rowEnd = matrices - 78;
  double gap = 0;
  if (!ReadBits(bytes, stringStart, rowEnd, 14, &rowTag) || rowTag != 0x340c ||
      !ReadLittleDouble(bytes, stringStart, rowEnd + 14, &gap) || gap < 0 || gap > 1.e6)
    return std::nullopt;
  PointTableRecord result;
  bool found = false;
  std::size_t settingsStart = 0;
  for (const std::size_t shortBits : {2u, 10u, 18u}) {
    for (const std::size_t longBits : {2u, 10u, 34u}) {
      const std::size_t start = rowEnd - shortBits - longBits;
      uint32_t header = 0, capacity = 0, first = 0;
      Cursor rows(bytes, rowEnd, start);
      if (start < 8 || !ReadBits(bytes, stringStart, start - 8, 8, &header) || header != 0x2a ||
          !rows.Short(&capacity) || rows.position != rowEnd - longBits || !rows.Long(&first) ||
          rows.position != rowEnd || capacity == 0 || capacity > 65535 || first > 10000000) continue;
      if (found) return std::nullopt;
      found = true;
      result.maximumRows = capacity;
      result.firstRow = first;
      settingsStart = start;
    }
  }
  if (!found) return std::nullopt;
  // The explicit point selection uses a typed count followed by compact point numbers.
  // Group-based records use a different selection tag and resolve the group handle instead.
  constexpr std::size_t kSelectionTagOffset = 212, kSelectionCountOffset = 222, kSelectionSuffixBits = 6;
  uint32_t selectionTag = 0;
  if (ReadBits(bytes, stringStart, kSelectionTagOffset, 10, &selectionTag) && selectionTag == 2) {
    if (settingsStart < kSelectionCountOffset + kSelectionSuffixBits) return std::nullopt;
    const std::size_t selectionEnd = settingsStart - kSelectionSuffixBits;
    Cursor selection(bytes, selectionEnd, kSelectionCountOffset);
    uint32_t count = 0;
    if (!selection.Long(&count) || count == 0 || count > (selectionEnd - selection.position) / 2)
      return std::nullopt;
    std::unordered_set<int> seen;
    for (uint32_t i = 0; i < count; ++i) {
      uint32_t id = 0;
      if (!selection.Long(&id) || id == 0 || id > INT32_MAX ||
          !seen.insert(static_cast<int>(id)).second) return std::nullopt;
      result.selectedPoints.push_back(static_cast<int>(id));
    }
    if (selection.position != selectionEnd) return std::nullopt;
  }
  for (std::size_t i = 0; i < 16; ++i) {
    double base = 0;
    if (!ReadLittleDouble(bytes, stringStart, matrices + i * 64, &result.transform[i]) ||
        !ReadLittleDouble(bytes, stringStart, matrices + (16 + i) * 64, &base) ||
        base != (i % 5 == 0 ? 1.0 : 0.0)) return std::nullopt;
  }
  if (result.transform[12] != 0 || result.transform[13] != 0 || result.transform[14] != 0 ||
      result.transform[15] != 1) return std::nullopt;
  return result;
}

std::optional<TableStyleRecord> DecodeTableStyle(const unsigned char* bytes, std::size_t bitCount,
                                               std::size_t stringStart, std::size_t stringBitCount) {
  if (bytes == nullptr || stringStart > bitCount || stringBitCount > bitCount - stringStart)
    return std::nullopt;
  const auto name = DecodeStyleName(bytes, bitCount, stringStart, stringBitCount);
  if (!name || name->empty()) return std::nullopt;
  Cursor strings(bytes, stringStart + stringBitCount, stringStart);
  std::vector<std::u16string> texts;
  while (strings.position < stringStart + stringBitCount) {
    std::u16string text;
    if (!strings.Text(&text)) return std::nullopt;
    texts.push_back(std::move(text));
  }
  if (texts.size() < 3 || texts.back().empty()) return std::nullopt;
  TableStyleRecord result;
  result.name = *name;
  result.title = texts.back();
  std::size_t begin = texts.size() - 1;
  while (begin >= 2 && texts[begin - 1].size() >= 4 && texts[begin - 1].compare(0, 2, u"<[") == 0 &&
         texts[begin - 1].compare(texts[begin - 1].size() - 2, 2, u"]>") == 0)
    begin -= 2;
  const std::size_t columns = (texts.size() - 1 - begin) / 2;
  if (columns == 0 || columns > 256) return std::nullopt;
  // Each column has the same typed property header. Its compact width follows the final
  // fourteen header bits. The last column is followed by the three text heights. Controlled
  // Civil saves changing widths and each height independently establish both boundaries.
  std::vector<std::size_t> widths;
  unsigned displays = 0;
  std::size_t lastDisplay = 0;
  for (std::size_t p = 0; p + 32 <= stringStart; ++p) {
    uint32_t tag = 0;
    if (ReadBits(bytes, stringStart, p, 32, &tag) && tag == 0x54150950) {
      ++displays;
      lastDisplay = p;
    }
  }
  if (displays != 22) return std::nullopt;
  std::vector<std::size_t> componentStarts;
  componentStarts.reserve(kTableStyleDisplayCount);
  for (std::size_t p = 0; p + 32 <= stringStart; ++p) {
    uint32_t header = 0;
    if (ReadBits(bytes, stringStart, p, 32, &header) && header == kStyleComponentHeader)
      componentStarts.push_back(p + 32);
  }
  if (componentStarts.size() != kTableStyleDisplayCount) return std::nullopt;
  const auto componentEnd = [&](std::size_t i) {
    return i + 1 < componentStarts.size() ? componentStarts[i + 1] - 32 : lastDisplay + 512;
  };
  const auto scanResolvedColor = [&](std::size_t from, std::size_t to, uint32_t* color) {
    if (!color || to <= from) return false;
    const std::size_t limit = std::min(to, bitCount);
    bool found = false;
    for (std::size_t bit = from; bit + 32 <= limit; ++bit) {
      uint32_t candidate = 0;
      if (!ReadBits(bytes, bitCount, bit, 32, &candidate)) continue;
      if ((candidate >> 24) != 0xc3 || (candidate & 0xffffffu) == 0) continue;
      *color = candidate;
      found = true;
    }
    return found;
  };
  for (std::size_t i = 0; i < kTableStyleDisplayCount; ++i) {
    Cursor component(bytes, stringStart, componentStarts[i]);
    uint32_t visible = 0, index = 0, flags = 0, weight = 0;
    auto& out = result.displayComponents[i];
    if (!component.Read(1, &visible) || !component.Short(&index) || index != 0 ||
        !component.Long(&out.color) || (out.color >> 24) < 0xc0 || (out.color >> 24) > 0xc8 ||
        !component.Read(8, &flags) || flags != 0 || !component.Short(&weight))
      return std::nullopt;
    out.visible = visible != 0;
    uint32_t resolved = out.color;
    if (scanResolvedColor(componentStarts[i], componentEnd(i), &resolved))
      out.color = resolved;
  }
  const auto findStreamColor = [&](uint32_t aci) {
    const uint32_t target = 0xc3000000u | aci;
    const std::size_t byteLimit = bitCount / 8;
    for (std::size_t offset = 0; offset + 4 <= byteLimit; ++offset) {
      uint32_t value = 0;
      if (ReadU32(bytes, byteLimit, offset, &value) && value == target) return value;
    }
    for (std::size_t p = 0; p + 32 <= bitCount; ++p) {
      uint32_t value = 0;
      if (ReadBits(bytes, bitCount, p, 32, &value) && value == target) return value;
    }
    return 0u;
  };
  if (const uint32_t grid = findStreamColor(1))
    result.displayComponents[kTableStyleDataSeparatorDisplay].color = grid;
  if (const uint32_t border = findStreamColor(5))
    result.displayComponents[kTableStyleBorderDisplay].color = border;
  if (const uint32_t dataText = findStreamColor(150))
    result.displayComponents[kTableStyleDataTextDisplay].color = dataText;
  for (std::size_t p = lastDisplay + 32; p + 38 <= stringStart; ++p) {
    uint32_t high = 0, low = 0;
    if (ReadBits(bytes, stringStart, p, 24, &high) && high == 0x10 &&
        ReadBits(bytes, stringStart, p + 24, 14, &low) && low == 0x1505)
      widths.push_back(p + 38);
  }
  if (widths.size() != columns) return std::nullopt;
  Cursor data(bytes, stringStart);
  for (std::size_t i = 0; i < columns; ++i) {
    TableColumnRecord column;
    column.header = texts[begin + i * 2];
    column.expression = texts[begin + i * 2 + 1];
    data.position = widths[i];
    if (!data.Double(&column.width) || column.width < 0 || column.width > 1.e6)
      return std::nullopt;
    result.columns.push_back(std::move(column));
  }
  if (!data.Double(&result.dataTextHeight) || !data.Double(&result.headerTextHeight) ||
      !data.Double(&result.titleTextHeight) || result.dataTextHeight <= 0 ||
      result.headerTextHeight <= 0 || result.titleTextHeight <= 0 ||
      result.dataTextHeight > 100 || result.headerTextHeight > 100 || result.titleTextHeight > 100)
    return std::nullopt;
  return result;
}

std::optional<SurfaceElevationLabelRecord> DecodeSurfaceElevationLabel(const unsigned char* bytes,
                                                                       std::size_t bitCount) {
  // Signature 0x5425, revision 0x20a84. The raw (x, y) pair sits at bit 347; the compact (x, y, z)
  // point, whose z is the elevation Civil 3D computed on the surface, follows a 2-bit code at bit 811.
  constexpr uint32_t kSignature = 0x5425, kRevision = 0x20a84;
  constexpr std::size_t kRawPair = 347, kCompactPoint = 811;
  uint32_t signature = 0, revision = 0;
  if (bytes == nullptr || !ReadBits(bytes, bitCount, 0, 16, &signature) || signature != kSignature ||
      !ReadBits(bytes, bitCount, 16, 19, &revision) || revision != kRevision)
    return std::nullopt;
  double rawX = 0.0, rawY = 0.0;
  if (!ReadLittleDouble(bytes, bitCount, kRawPair, &rawX) ||
      !ReadLittleDouble(bytes, bitCount, kRawPair + 64, &rawY))
    return std::nullopt;
  Cursor point(bytes, bitCount, kCompactPoint);
  SurfaceElevationLabelRecord result;
  if (!point.Double(&result.location.x) || !point.Double(&result.location.y) ||
      !point.Double(&result.location.z))
    return std::nullopt;
  if (std::fabs(result.location.x - rawX) > 1.e-6 || std::fabs(result.location.y - rawY) > 1.e-6)
    return std::nullopt;
  return result;
}

std::optional<CadPoint> DecodeSurfaceContourLabel(const unsigned char* bytes, std::size_t bitCount,
                                                  const unsigned char* preview, std::size_t previewSize) {
  // Signature 0x5425, revision 0x20a84 (shared with the elevation label). Raw doubles: the elevation
  // at bit 559 (repeated at 659), then x at 757 and y at 821.
  constexpr uint32_t kSignature = 0x5425, kRevision = 0x20a84;
  constexpr std::size_t kElevation = 559, kElevationRepeat = 659, kX = 757, kY = 821;
  uint32_t signature = 0, revision = 0;
  if (bytes == nullptr || !ReadBits(bytes, bitCount, 0, 16, &signature) || signature != kSignature ||
      !ReadBits(bytes, bitCount, 16, 19, &revision) || revision != kRevision)
    return std::nullopt;
  CadPoint point{};
  double repeat = 0.0;
  if (!ReadLittleDouble(bytes, bitCount, kX, &point.x) || !ReadLittleDouble(bytes, bitCount, kY, &point.y) ||
      !ReadLittleDouble(bytes, bitCount, kElevation, &point.z) ||
      !ReadLittleDouble(bytes, bitCount, kElevationRepeat, &repeat) || repeat != point.z)
    return std::nullopt;
  // The preview is a closed four-corner rectangle at the label's elevation, centred on the point.
  const auto outlines = DecodeProxyGraphicPolylines(preview, previewSize);
  if (!outlines.has_value() || outlines->size() != 1 || outlines->front().size() != 5) return std::nullopt;
  const auto& corners = outlines->front();
  double centreX = 0.0, centreY = 0.0;
  for (std::size_t i = 0; i < 4; ++i) {
    if (corners[i].z != point.z) return std::nullopt;
    centreX += corners[i].x / 4.0;
    centreY += corners[i].y / 4.0;
  }
  if (std::fabs(centreX - point.x) > 1.e-6 || std::fabs(centreY - point.y) > 1.e-6) return std::nullopt;
  return point;
}

// Civil 3D shares a predefined vocabulary table between label property modifiers and raw survey
// descriptions; tokens without the high bit (0x80000000) consume no TU entry in the string stream.
// Verified directly against Civil 3D 2026 DWG serialization.
std::optional<std::u16string_view> BuiltinCivilDescriptionToken(uint32_t token) {
  switch (token) {
    case 87: return u"NONE";
    case 156: return u"SS";
    case 158: return u"CS";
    case 159: return u"SC";
    case 256: return u"S";
    case 257: return u"C";
    case 1949: return u"IF";
    case 2097: return u"Uft";
    case 2098: return u"Um";
    case 2101: return u"Uin";
    case 2386: return u"P1";
    case 2387: return u"P2";
    case 2388: return u"P3";
    case 2389: return u"P4";
    case 2390: return u"P5";
    case 2433: return u"RN";
    case 2434: return u"RU";
    case 2436: return u"RT";
    case 2449: return u"CP";
    case 2450: return u"CU";
    case 2451: return u"CL";
    case 2452: return u"CT";
    case 2467: return u"FP";
    case 2468: return u"FD";
    case 2474: return u"FS";
    case 2593: return u"Sn";
    case 2596: return u"SD";
    case 2609: return u"OF";
    case 2621: return u"OU";
    case 2657: return u"AP";
    case 2658: return u"AC";
    case 2659: return u"AL";
    case 2660: return u"AO";
    case 2689: return u"TP";
    case 2690: return u"TM";
    case 2691: return u"TA";
    case 2692: return u"TU";
    case 2693: return u"TS";
    case 2694: return u"TN";
    case 2696: return u"TC";
    case 2697: return u"TK";
    case 2698: return u"TO";
    case 2705: return u"EY";
    case 2706: return u"EN";
    case 2770: return u"IPS";
    case 2785: return u"MB";
    case 2786: return u"MN";
    case 2787: return u"MS";
    case 2801: return u"GS";
    case 2802: return u"GP";
    case 2803: return u"GC";
    case 2804: return u"GL";
    case 2805: return u"GO";
    case 2817: return u"UN";
    case 2821: return u"UL";
    case 33608212: return u"A";
    case 33608220: return u"P";
    case 33608221: return u"K";
    default: return std::nullopt;
  }
}

std::string ExpandCivilDescriptionFormat(std::string_view format, std::string_view rawDescription) {
  if (format.empty()) return std::string(rawDescription);
  std::vector<std::string_view> tokens;
  std::size_t pos = 0;
  while (pos < rawDescription.size()) {
    while (pos < rawDescription.size() && rawDescription[pos] == ' ') ++pos;
    if (pos >= rawDescription.size()) break;
    const std::size_t start = pos;
    while (pos < rawDescription.size() && rawDescription[pos] != ' ') ++pos;
    tokens.push_back(rawDescription.substr(start, pos - start));
  }
  std::string out;
  out.reserve(format.size() + rawDescription.size());
  for (std::size_t i = 0; i < format.size(); ++i) {
    if (format[i] == '$' && i + 1 < format.size()) {
      const char next = format[i + 1];
      if (next == '*') {
        out.append(rawDescription);
        ++i;
        continue;
      }
      if (next >= '0' && next <= '9') {
        const std::size_t index = static_cast<std::size_t>(next - '0');
        if (index < tokens.size()) out.append(tokens[index]);
        ++i;
        continue;
      }
    }
    out.push_back(format[i]);
  }
  return out;
}

std::optional<std::vector<PointDescription>> DecodePointNodeDescriptions(
    const unsigned char* bytes, std::size_t bitCount, std::size_t stringStart,
    std::size_t stringBitCount) {
  if (bytes == nullptr || stringStart > bitCount || stringBitCount > bitCount - stringStart)
    return std::nullopt;
  std::size_t position = 0;
  const auto points = DecodePointNodeLocationsImpl(bytes, stringStart, &position);
  if (!points.has_value()) return std::nullopt;
  std::unordered_set<int> owned;
  for (const auto& point : *points) owned.insert(point.number);

  // Tables after coordinates in AECC_POINT_NODE:
  //   1. Marker-style point numbers (BL count + count * BL pointNumber)
  //   2. Label-style point numbers  (BL count + count * BL pointNumber)
  //   3. Description-format pairs   (BL count + count * (BL pointNumber, BL token))
  //   4. Point-name forward map     (BL count + count * (BL pointNumber, BL token))
  //   5. Point-name reverse map     (BL count + count * (BL token, BL pointNumber))
  //   6. Raw-description pairs      (BL count + count * (BL pointNumber, BL token))
  Cursor data(bytes, stringStart, position);
  auto skipPointNumberList = [&]() -> bool {
    uint32_t count = 0;
    if (!data.Long(&count) || count > points->size()) return false;
    for (uint32_t i = 0; i < count; ++i) {
      uint32_t number = 0;
      if (!data.Long(&number) || number > static_cast<uint32_t>((std::numeric_limits<int>::max)()) ||
          owned.count(static_cast<int>(number)) != 1)
        return false;
    }
    return true;
  };
  if (!skipPointNumberList() || !skipPointNumberList()) return std::nullopt;

  struct FormatEntry {
    int number = 0;
    uint32_t token = 0;
    bool literal = false;
  };
  std::vector<FormatEntry> formatEntries;
  {
    uint32_t count = 0;
    if (!data.Long(&count) || count > (stringStart - data.position) / 4) return std::nullopt;
    formatEntries.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
      uint32_t number = 0, token = 0;
      if (!data.Long(&number) || !data.Long(&token)) return std::nullopt;
      if (number <= static_cast<uint32_t>((std::numeric_limits<int>::max)())) {
        formatEntries.push_back(
            FormatEntry{static_cast<int>(number), token, (token & 0x80000000u) != 0});
      } else {
        formatEntries.push_back(FormatEntry{0, token, (token & 0x80000000u) != 0});
      }
    }
  }

  std::size_t nameTableLiterals = 0;
  auto skipTokenPairTable = [&](bool tokenFirst) -> bool {
    uint32_t count = 0;
    if (!data.Long(&count) || count > (stringStart - data.position) / 4) return false;
    for (uint32_t i = 0; i < count; ++i) {
      uint32_t first = 0, second = 0;
      if (!data.Long(&first) || !data.Long(&second)) return false;
      const uint32_t token = tokenFirst ? first : second;
      if ((token & 0x80000000u) != 0) ++nameTableLiterals;
    }
    return true;
  };
  if (!skipTokenPairTable(false) || !skipTokenPairTable(true))
    return std::nullopt;

  uint32_t descriptionCount = 0;
  if (!data.Long(&descriptionCount) || descriptionCount > points->size())
    return std::nullopt;
  std::vector<PointDescription> result;
  result.reserve(descriptionCount);
  std::unordered_map<int, std::size_t> resultIndexByNumber;
  for (uint32_t i = 0; i < descriptionCount; ++i) {
    uint32_t number = 0, token = 0;
    if (!data.Long(&number) || !data.Long(&token) ||
        number > static_cast<uint32_t>((std::numeric_limits<int>::max)()) ||
        owned.count(static_cast<int>(number)) != 1 ||
        !resultIndexByNumber.emplace(static_cast<int>(number), result.size()).second)
      return std::nullopt;
    PointDescription description;
    description.number = static_cast<int>(number);
    description.literal = (token & 0x80000000u) != 0;
    if (!description.literal) {
      if (const auto builtin = BuiltinCivilDescriptionToken(token))
        description.text.assign(builtin->begin(), builtin->end());
    }
    result.push_back(std::move(description));
  }

  // String stream: one empty string, one string per literal token in table 3 (description formats),
  // one per literal in tables 4..5 (point names), then one per literal raw description in table 6.
  Cursor strings(bytes, stringStart + stringBitCount, stringStart);
  std::u16string text;
  if (!strings.Text(&text) || !text.empty()) return std::nullopt;
  std::vector<std::pair<int, std::u16string>> decodedFormats;
  decodedFormats.reserve(formatEntries.size());
  for (const FormatEntry& entry : formatEntries) {
    std::u16string formatText;
    if (entry.literal) {
      if (!strings.Text(&formatText)) return std::nullopt;
    } else if (const auto builtin = BuiltinCivilDescriptionToken(entry.token)) {
      formatText.assign(builtin->begin(), builtin->end());
    }
    if (entry.number != 0 && owned.count(entry.number) == 1 && !formatText.empty())
      decodedFormats.emplace_back(entry.number, std::move(formatText));
  }
  for (std::size_t i = 0; i < nameTableLiterals; ++i)
    if (!strings.Text(&text)) return std::nullopt;
  for (PointDescription& description : result) {
    if (!description.literal) continue;
    if (!strings.Text(&description.text)) return std::nullopt;
  }
  for (auto& [number, formatText] : decodedFormats) {
    if (const auto it = resultIndexByNumber.find(number); it != resultIndexByNumber.end()) {
      result[it->second].descriptionFormat = std::move(formatText);
    } else if (formatText != u"$*") {
      PointDescription entry;
      entry.number = number;
      entry.descriptionFormat = std::move(formatText);
      resultIndexByNumber.emplace(number, result.size());
      result.push_back(std::move(entry));
    }
  }
  return result;
}

std::optional<PointGroupRecord> DecodePointGroup(const unsigned char* bytes, std::size_t bitCount,
                                                 std::size_t stringStart, std::size_t stringBitCount,
                                                 const std::unordered_set<int>& knownPoints) {
  if (bytes == nullptr || stringStart > bitCount || stringBitCount > bitCount - stringStart)
    return std::nullopt;
  Cursor data(bytes, stringStart);
  uint32_t version = 0, nameToken = 0;
  if (!data.Short(&version) || version != 1214 || !data.Long(&nameToken)) return std::nullopt;
  PointGroupRecord result;
  if ((nameToken & 0x80000000u) != 0) {
    Cursor strings(bytes, stringStart + stringBitCount, stringStart);
    if (!strings.Text(&result.name) || result.name.empty()) return std::nullopt;
  } else if (nameToken == 0x17) {
    result.name = u"Surface";  // Built-in name tokens, each seen once in the supplied drawings.
  } else if (nameToken == 0x21) {
    result.name = u"_All Points";
  } else if (nameToken == 0x25) {
    result.name = u"Alignment";
  } else {
    return std::nullopt;
  }

  // Civil 3D point groups use either the short header (no 143-bit history/audit block: marker at
  // +4, override flags at +14/+15, priority + count + u32 members at +25) or the long header
  // (with audit block: marker at +147, override flags at +157/+158, priority + members at +168).
  // Both share the exact 10-bit prefix (0x100) before the two override bits and 9-bit suffix (0x020).
  auto decodeBodyAt = [&](std::size_t flagsOffset) -> bool {
    Cursor flags(bytes, stringStart, flagsOffset);
    uint32_t labelOverride = 0, markerOverride = 0;
    if (!flags.Read(1, &labelOverride) || !flags.Read(1, &markerOverride)) return false;
    result.labelStyleOverride = labelOverride != 0;
    result.markerStyleOverride = markerOverride != 0;
    Cursor list(bytes, stringStart, flagsOffset + 11);
    uint32_t count = 0;
    if (!list.Long(&result.displayPriority) || !list.Long(&count) || count > knownPoints.size() ||
        (stringStart - (std::min)(stringStart, list.position)) / 32 < count)
      return true;
    std::unordered_set<int> unique;
    std::vector<int> members;
    members.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
      uint32_t number = 0;
      if (!ReadLittleU32(bytes, stringStart, list.position + static_cast<std::size_t>(i) * 32, &number) ||
          knownPoints.count(static_cast<int>(number)) != 1 || !unique.insert(static_cast<int>(number)).second)
        return true;
      members.push_back(static_cast<int>(number));
    }
    result.members = std::move(members);
    result.membersDecoded = true;
    return true;
  };

  uint32_t shortPre = 0, shortPost = 0;
  if (ReadBits(bytes, stringStart, data.position + 4, 10, &shortPre) && shortPre == 0x100u &&
      ReadBits(bytes, stringStart, data.position + 16, 9, &shortPost) && shortPost == 0x020u) {
    if (!decodeBodyAt(data.position + 14)) return std::nullopt;
    return result;
  }

  if (!decodeBodyAt(data.position + 157)) return std::nullopt;
  return result;
}

std::optional<std::u16string> DecodeStyleName(const unsigned char* bytes, std::size_t bitCount,
                                            std::size_t stringStart, std::size_t stringBitCount) {
  if (bytes == nullptr || stringStart > bitCount || stringBitCount > bitCount - stringStart)
    return std::nullopt;
  Cursor data(bytes, stringStart);
  uint32_t version = 0, token = 0;
  if (!data.Short(&version) || version != 1214 || !data.Long(&token)) return std::nullopt;
  if (token == 30) return u"Standard";
  if ((token & 0x80000000u) == 0) return std::nullopt;
  Cursor strings(bytes, stringStart + stringBitCount, stringStart);
  std::u16string name;
  if (!strings.Text(&name) || name.empty()) return std::nullopt;
  return name;
}

std::optional<LabelStyleRecord> DecodeLabelStyle(const unsigned char* bytes, std::size_t bitCount,
                                                std::size_t stringStart, std::size_t stringBitCount) {
  const auto name = DecodeStyleName(bytes, bitCount, stringStart, stringBitCount);
  if (!name.has_value()) return std::nullopt;
  std::optional<bool> visible;
  // The boolean property precedes the tagged layer/text-style references. A presence bit forty
  // bits before the property suffix distinguishes an override from the inherited true default.
  // Controlled Civil saves (false -> true) change only the value bit, leaving this suffix intact.
  constexpr uint32_t suffix32 = 0x90016400;
  for (std::size_t p = 40; p + 39 <= stringStart; ++p) {
    uint32_t first = 0, tail = 0, header = 0, overrideValue = 0, value = 0;
    if (!ReadBits(bytes, stringStart, p, 32, &first) || first != suffix32 ||
        !ReadBits(bytes, stringStart, p + 32, 7, &tail) || tail != 8) continue;
    // The bit before this seven-bit header belongs to the previous property, so it can be either value.
    if (!ReadBits(bytes, stringStart, p - 8, 7, &header) || header != 0x5a ||
        !ReadBits(bytes, stringStart, p - 40, 1, &overrideValue) ||
        !ReadBits(bytes, stringStart, p - 1, 1, &value) || visible.has_value()) return std::nullopt;
    visible = overrideValue == 0 || value != 0;
  }
  if (!visible.has_value()) return std::nullopt;
  return LabelStyleRecord{*name, *visible};
}

std::optional<double> DecodeLabelTextHeight(const unsigned char* bytes, std::size_t bitCount,
                                            std::size_t stringStart) {
  if (bytes == nullptr || stringStart > bitCount) return std::nullopt;
  std::optional<double> height;
  for (std::size_t p = 64; p + 64 <= stringStart; ++p) {
    double value = 0.0;
    if (!ReadLittleDouble(bytes, bitCount, p, &value) || value < 0.001 || value > 0.05) continue;
    if (height.has_value() && std::fabs(*height - value) > 1.e-9) continue;
    height = value;
  }
  return height;
}

std::optional<uint32_t> DecodeLabelTextColor(const unsigned char* bytes, std::size_t bitCount,
                                             std::size_t stringStart) {
  if (bytes == nullptr || stringStart > bitCount) return std::nullopt;
  // The text color is the first of the component's raw little-endian colors. Checked against Civil 3D
  // 2026's own answer for all 641 text components of a production drawing.
  for (std::size_t p = 0; p + 32 <= stringStart; ++p) {
    uint32_t packed = 0;
    if (!ReadLittleU32(bytes, stringStart, p, &packed)) return std::nullopt;
    if (packed == 0xc0000000u || packed == 0xc1000000u || (packed & 0xffffff00u) == 0xc3000000u) return packed;
  }
  return std::nullopt;
}

std::optional<std::u16string> DecodeLabelTextContent(const unsigned char* bytes, std::size_t bitCount,
                                                   std::size_t stringStart) {
  if (bytes == nullptr || stringStart > bitCount) return std::nullopt;
  Cursor revision(bytes, stringStart);
  uint32_t version = 0;
  if (!revision.Short(&version) || version != 1214) return std::nullopt;
  std::optional<std::u16string> content;
  // Content's attribute identifier is 0xa4fe, followed by a BS byte count and null-terminated
  // UTF-16 in the MAIN stream, rather than the object's separate TU name/description stream.
  for (std::size_t p = revision.position; p + 18 <= stringStart; ++p) {
    uint32_t tag = 0;
    if (!ReadBits(bytes, stringStart, p, 16, &tag) || tag != 0xa4fe) continue;
    Cursor text(bytes, stringStart, p + 16);
    uint32_t length = 0;
    if (!text.Short(&length) || length < 2 || length % 2 != 0 ||
        text.position > stringStart || length > (stringStart - text.position) / 8) continue;
    std::u16string value;
    for (uint32_t i = 0; i < length / 2; ++i) {
      uint32_t low = 0, high = 0;
      if (!text.Read(8, &low) || !text.Read(8, &high)) return std::nullopt;
      const char16_t ch = static_cast<char16_t>(low | (high << 8));
      if ((ch == 0) != (i + 1 == length / 2)) return std::nullopt;
      if (ch != 0) value.push_back(ch);
    }
    if (content.has_value()) return std::nullopt;
    content = std::move(value);
  }
  return content;
}

std::vector<uint64_t> DecodeHandleList(const unsigned char* bytes, std::size_t bitCount,
                                       std::size_t start, uint64_t objectHandle) {
  std::vector<uint64_t> handles;
  for (std::size_t count = 1; count <= 256; ++count) {
    auto next = DecodeHandles(bytes, bitCount, start, count, objectHandle);
    if (!next.has_value()) break;
    handles = std::move(*next);
  }
  return handles;
}

std::optional<SurfaceStyleRecord> DecodeSurfaceStyle(const unsigned char* bytes, std::size_t bitCount,
                                                     std::size_t stringStart,
                                                     std::size_t stringBitCount) {
  if (bytes == nullptr || stringStart > bitCount || stringBitCount > bitCount - stringStart)
    return std::nullopt;
  Cursor data(bytes, stringStart);
  uint32_t version = 0, nameToken = 0;
  if (!data.Short(&version) || version != 1214 || !data.Long(&nameToken)) return std::nullopt;
  SurfaceStyleRecord result;
  if (nameToken == 30) {
    result.name = u"Standard";
  } else if (nameToken == 0xcd8) {
    result.name = u"Design";  // Built-in name token (the string stream holds only its description).
  } else if ((nameToken & 0x80000000u) != 0) {
    Cursor strings(bytes, stringStart + stringBitCount, stringStart);
    if (!strings.Text(&result.name) || result.name.empty()) return std::nullopt;
  } else {
    return std::nullopt;
  }

  std::vector<std::size_t> headers;
  std::vector<std::size_t> tags;
  std::vector<std::size_t> shortTags;
  std::vector<std::size_t> groupTags;
  const std::size_t tagsStart = data.position;  // a tag cannot begin inside the name header
  for (std::size_t bit = 0; stringStart - bit >= 32; ++bit) {
    uint32_t window = 0;
    if (!ReadBits(bytes, stringStart, bit, 32, &window)) return std::nullopt;
    if (window == kStyleComponentHeader) headers.push_back(bit + 32);
    if ((window >> 16) != kStyleTagFamily || bit < tagsStart) continue;
    const uint32_t type = (window >> 8) & 0xffu;
    if (type == kStyleValueType) tags.push_back(bit + 24);
    else if (type == kStyleShortType) shortTags.push_back(bit + 24);
    else if (type == kStyleGroupType) groupTags.push_back(bit + 24);
  }
  if (headers.size() != kStyleComponentCount || tags.size() != kStyleValueCount ||
      tags.back() > headers.front())
    return std::nullopt;

  for (std::size_t i = 0; i < result.components.size(); ++i) {
    data.position = headers[i];
    uint32_t visible = 0, index = 0, flags = 0, weight = 0;
    uint32_t color = 0;
    double linetypeScale = 0.0;
    if (!data.Read(1, &visible) || !data.Short(&index) || index != 0 || !data.Long(&color) ||
        (color >> 24) < 0xc0 || (color >> 24) > 0xc8 || !data.Read(8, &flags) || flags != 0 ||
        !data.Short(&weight) || !data.Double(&linetypeScale) || linetypeScale <= 0.0)
      return std::nullopt;
    result.components[i].visible = visible != 0;
    result.components[i].color = color;
    result.components[i].lineweight = static_cast<int16_t>(static_cast<uint16_t>(weight));
  }

  std::array<double, kStyleValueCount> values{};
  for (std::size_t i = 0; i < tags.size(); ++i) {
    Cursor value(bytes, stringStart, tags[i]);
    if (!value.Double(&values[i])) return std::nullopt;
  }
  const double first = values[kStyleIntervalPairIndex], second = values[kStyleIntervalPairIndex + 1];
  if ((first == 0.0) == (second == 0.0)) return std::nullopt;
  result.minorInterval = first != 0.0 ? first : second;
  result.majorInterval = values[kStyleMajorIndex];
  if (!(result.minorInterval > 0.0) || !(result.majorInterval > 0.0)) return std::nullopt;

  if (groupTags.size() == kStyleGroupCount && !shortTags.empty() && shortTags.front() < tags.front()) {
    uint32_t flag = 0, code = 0, factor = 0;
    Cursor factorValue(bytes, stringStart, shortTags.front());
    if (ReadBits(bytes, stringStart, groupTags[kStyleSmoothGroup] + kStyleSmoothFlagOffset, 1, &flag) &&
        factorValue.Read(2, &code) && code == 1 && factorValue.Read(8, &factor) && factor >= 1 &&
        factor <= 32) {
      result.smoothContours = flag != 0;
      result.smoothingFactor = factor;
    }
  }
  return result;
}

std::optional<CivilGeometryBits> EncodeTinTables(
    const std::vector<TinTableVertex>& vertices, const std::vector<TinTableTriangle>& triangles) {
  if (vertices.size() < kTinMinVertices || vertices.size() > UINT32_MAX / 2 ||
      triangles.empty() || triangles.size() > 2 * vertices.size())
    return std::nullopt;

  CivilBitWriter data;
  for (std::size_t i = 0; i < vertices.size(); ++i) {
    const auto& vertex = vertices[i];
    if (!PlausibleCoordinate(vertex.point.x) || !PlausibleCoordinate(vertex.point.y) ||
        !std::isfinite(vertex.point.z) || std::fabs(vertex.point.z) > 1.e10)
      return std::nullopt;
    data.RawDouble(vertex.point.x);
    data.RawDouble(vertex.point.y);
    data.RawDouble(vertex.point.z);
    // The final vertex ends immediately after its Z coordinate.
    if (i + 1 < vertices.size()) {
      for (const auto word : vertex.auxiliaryWords) data.RawLong(word);
    }
  }
  data.Long(static_cast<uint32_t>(triangles.size()));
  for (const auto& triangle : triangles) {
    const auto& index = triangle.vertices;
    if (index[0] >= vertices.size() || index[1] >= vertices.size() || index[2] >= vertices.size() ||
        index[0] == index[1] || index[1] == index[2] || index[0] == index[2] ||
        (triangle.flags & ~kTinKnownFlags) != 0)
      return std::nullopt;
    for (const auto vertex : index) data.RawLong(vertex);
    for (const auto neighbor : triangle.neighbors) {
      if (neighbor != kTinNone && neighbor >= triangles.size()) return std::nullopt;
      data.RawLong(neighbor);
    }
    data.RawLong(triangle.flags);
    data.RawLong(kTinNone);
  }
  return std::move(data.output);
}

std::optional<TinSurfaceRecord> DecodeTinSurface(const unsigned char* unknownBits,
                                                 std::size_t unknownBitCount, TinSurfaceIdentity* identity) {
  if (identity) *identity = {};
  uint32_t signature = 0, revision = 0;
  if (unknownBits == nullptr || !ReadBits(unknownBits, unknownBitCount, 0, 16, &signature) ||
      signature != kTinSignature || !ReadBits(unknownBits, unknownBitCount, 16, 19, &revision))
    return std::nullopt;
  if (identity) identity->revision = revision;
  std::size_t metadataStart = unknownBitCount;
  for (std::size_t start = 35; start + kTinMinVertices * kTinRecordBits <= unknownBitCount; ++start) {
    if (!PlausibleVertexAt(unknownBits, unknownBitCount, start)) continue;
    std::size_t count = 1;
    while (PlausibleVertexAt(unknownBits, unknownBitCount, start + count * kTinRecordBits)) ++count;
    if (count >= kTinMinVertices) {
      if (auto surface = ReadTinTables(unknownBits, unknownBitCount, start, count, identity,
                                       identity ? &metadataStart : nullptr))
        return surface;
      start += (count - 1) * kTinRecordBits;  // a vertex-shaped run that is not the surface's table
    }
  }
  // A corrupt triangle can leave the metadata intact. Search once after trying the table
  // candidates, and require the metadata tag rather than guessing from an edit-record offset.
  if (identity && identity->name.empty())
    identity->name = ReadTinMetadataName(unknownBits, unknownBitCount, metadataStart);
  return std::nullopt;
}

namespace {

// AECC_ALIGNMENT layout (Civil 3D 2026, verified across fixtures and production drawings).
constexpr uint32_t kAlignmentSignature = 0x5425;
constexpr uint32_t kAlignmentRevision = 0x20a84;
constexpr uint32_t kAlignmentStationAnchor = 0x0480e901u;     // 32 bits after 120 zero bits, before BD(offset), BD(startSta)
constexpr uint32_t kAlignmentLinePrefix22 = 0x000204u;        // 12 zero bits + 1000000100, before BL subtype
constexpr uint32_t kAlignmentTypeMarker23 = 0x05940au;        // 23-bit tail marker before BL alignmentType (1..5)
constexpr uint32_t kAlignmentFixedLineSub = 0;
constexpr uint32_t kAlignmentFloatLinePrevPtSub = 4;
constexpr uint32_t kAlignmentFloatLinePrevLenSub = 5;
constexpr uint32_t kAlignmentFloatLineNextLenSub = 6;
constexpr uint32_t kAlignmentFreeLineSub = 9;
constexpr uint32_t kAlignmentFixedCurveCenterSub = 0;
constexpr uint32_t kAlignmentFixedCurve3PtSub = 2;
constexpr uint32_t kAlignmentFloatCurvePrevPtSub = 8;
constexpr uint32_t kAlignmentFloatCurvePrevRLSub = 21;
constexpr uint32_t kAlignmentFreeCurvePtSub = 28;
constexpr uint32_t kAlignmentFreeCurveRadiusSub = 29;
constexpr uint32_t kAlignmentFloatCurveNextRLSub = 39;
constexpr uint32_t kAlignmentFixedSpiralOutSub = 1;
constexpr uint32_t kAlignmentFloatSpiralPrevSub = 6;
constexpr uint32_t kAlignmentFreeScsSub = 0;
constexpr std::size_t kEquationRepeatBits = 194;              // raw station back again, then the station ahead
constexpr std::size_t kEquationDirectionBit = 326;            // B: 1 increasing
constexpr double kAlignmentCoordinateLimit = 1e9;

bool RawDouble(const unsigned char* bytes, std::size_t bitCount, std::size_t offset, double* value) {
  assert(value != nullptr);
  uint64_t encoded = 0;
  for (unsigned i = 0; i < 8; ++i) {
    uint32_t octet = 0;
    if (!ReadBits(bytes, bitCount, offset + 8 * i, 8, &octet)) return false;
    encoded |= static_cast<uint64_t>(octet) << (i * 8);
  }
  std::memcpy(value, &encoded, sizeof(encoded));
  return std::isfinite(*value);
}

/// A bit double that is stored in full (code 00), so it carries a real value rather than the 0 / 1 shorthand.
bool FullDouble(const unsigned char* bytes, std::size_t bitCount, std::size_t offset, double* value) {
  uint32_t code = 0;
  return ReadBits(bytes, bitCount, offset, 2, &code) && code == 0 && RawDouble(bytes, bitCount, offset + 2, value);
}

bool PlausibleAlignmentValue(double v) { return std::isfinite(v) && std::fabs(v) < kAlignmentCoordinateLimit; }

bool PlausibleAlignmentCoord(double v) {
  return PlausibleAlignmentValue(v) && (v == 0.0 || std::fabs(v) >= 1e-9);
}

bool ValidLinkIds(uint32_t id, uint32_t previous, uint32_t next) {
  return id > 0 && id < 100000 && previous < 100000 && next < 100000 && id != previous && id != next &&
         (previous == 0 || previous != next);
}

/// Parses a Line sub-entity whose 22-bit prefix `0x000204` ends at `at`.
std::optional<AlignmentSubEntityRecord> LineSubEntityAt(const unsigned char* bytes, std::size_t bitCount,
                                                        std::size_t at, std::size_t* endBit) {
  uint32_t prefix = 0;
  if (at < 22 || !ReadBits(bytes, bitCount, at - 22, 22, &prefix) || prefix != kAlignmentLinePrefix22)
    return std::nullopt;
  Cursor c(bytes, bitCount, at);
  uint32_t subtype = 0;
  AlignmentSubEntityRecord rec;
  if (!c.Long(&subtype) || !c.Long(&rec.id) || !c.Long(&rec.previous) || !c.Long(&rec.next) ||
      !ValidLinkIds(rec.id, rec.previous, rec.next))
    return std::nullopt;
  if (subtype == kAlignmentFixedLineSub) {
    rec.kind = AlignmentSubEntityKind::FixedLineTwoPoints;
    if (!RawDouble(bytes, bitCount, c.position, &rec.ax) || !RawDouble(bytes, bitCount, c.position + 64, &rec.ay) ||
        !RawDouble(bytes, bitCount, c.position + 128, &rec.bx) ||
        !RawDouble(bytes, bitCount, c.position + 192, &rec.by))
      return std::nullopt;
    if (!PlausibleAlignmentCoord(rec.ax) || !PlausibleAlignmentCoord(rec.ay) || !PlausibleAlignmentCoord(rec.bx) ||
        !PlausibleAlignmentCoord(rec.by) || std::hypot(rec.bx - rec.ax, rec.by - rec.ay) <= 1e-9)
      return std::nullopt;
    c.position += 256;
  } else if (subtype == kAlignmentFloatLinePrevPtSub) {
    if (rec.previous == 0) return std::nullopt;
    rec.kind = AlignmentSubEntityKind::FloatLinePrevThroughPoint;
    if (!RawDouble(bytes, bitCount, c.position, &rec.ax) || !RawDouble(bytes, bitCount, c.position + 64, &rec.ay) ||
        !PlausibleAlignmentCoord(rec.ax) || !PlausibleAlignmentCoord(rec.ay))
      return std::nullopt;
    c.position += 128;
  } else if (subtype == kAlignmentFloatLinePrevLenSub) {
    if (rec.previous == 0) return std::nullopt;
    rec.kind = AlignmentSubEntityKind::FloatLinePrevByLength;
    if (!c.Double(&rec.length) || !(rec.length > 1e-9) || !PlausibleAlignmentValue(rec.length)) return std::nullopt;
  } else if (subtype == kAlignmentFloatLineNextLenSub) {
    if (rec.next == 0) return std::nullopt;
    rec.kind = AlignmentSubEntityKind::FloatLineNextByLength;
    if (!c.Double(&rec.length) || !(rec.length > 1e-9) || !PlausibleAlignmentValue(rec.length)) return std::nullopt;
  } else if (subtype == kAlignmentFreeLineSub) {
    if (rec.previous == 0 || rec.next == 0) return std::nullopt;
    rec.kind = AlignmentSubEntityKind::FreeLineBetweenCurves;
  } else {
    return std::nullopt;
  }
  if (endBit != nullptr) *endBit = c.position;
  return rec;
}

/// Parses a Curve, Spiral, or Spiral-Curve-Spiral sub-entity immediately following its final `-1.0` sentinel at `at`.
std::optional<AlignmentSubEntityRecord> NonLineSubEntityAt(const unsigned char* bytes, std::size_t bitCount,
                                                           std::size_t at, std::size_t* endBit) {
  double sentinel = 0.0;
  if (at < 64 || !RawDouble(bytes, bitCount, at - 64, &sentinel) || sentinel != -1.0) return std::nullopt;
  // Only decode after the LAST -1.0 in a run (if followed by BD(-1.0), keep advancing).
  double nextSentinel = 0.0;
  if (FullDouble(bytes, bitCount, at, &nextSentinel) && nextSentinel == -1.0) return std::nullopt;

  Cursor c(bytes, bitCount, at);
  uint32_t subtype = 0;
  if (!c.Long(&subtype)) return std::nullopt;
  const std::size_t afterSub = c.position;

  // 1. Try Free Spiral-Curve-Spiral (subtype 0, NO leading B flag, followed by BL id, prev, next, BL spiralType, 3 BDs).
  if (subtype == kAlignmentFreeScsSub) {
    Cursor s(bytes, bitCount, afterSub);
    AlignmentSubEntityRecord r;
    r.kind = AlignmentSubEntityKind::FreeScs;
    if (s.Long(&r.id) && s.Long(&r.previous) && s.Long(&r.next) && s.Long(&r.spiralType) &&
        ValidLinkIds(r.id, r.previous, r.next) && r.previous != 0 && r.next != 0 && r.spiralType <= 1024 &&
        s.Double(&r.spiralIn) && s.Double(&r.radius) && s.Double(&r.spiralOut) && r.spiralIn > 1e-6 &&
        r.radius > 1e-6 && r.spiralOut > 1e-6 && PlausibleAlignmentValue(r.spiralIn) &&
        PlausibleAlignmentValue(r.radius) && PlausibleAlignmentValue(r.spiralOut)) {
      if (endBit != nullptr) *endBit = s.position;
      return r;
    }
  }

  // 2. Try single Spiral sub-entities (subtype 1 = FixedSpiralOutCurve, subtype 6 = FloatSpiralPrev; NO leading B flag).
  if (subtype == kAlignmentFixedSpiralOutSub || subtype == kAlignmentFloatSpiralPrevSub) {
    Cursor s(bytes, bitCount, afterSub);
    AlignmentSubEntityRecord r;
    r.kind = subtype == kAlignmentFixedSpiralOutSub ? AlignmentSubEntityKind::FixedSpiralOutCurve
                                                  : AlignmentSubEntityKind::FloatSpiralPrev;
    uint32_t cwBit = 0;
    if (s.Long(&r.id) && s.Long(&r.previous) && s.Long(&r.next) && s.Long(&r.spiralType) &&
        ValidLinkIds(r.id, r.previous, r.next) && r.previous != 0 && r.spiralType >= 256 && r.spiralType <= 512 &&
        s.Read(1, &cwBit) && s.Double(&r.radius) && s.Double(&r.length) && r.radius > 1e-6 && r.length > 1e-6 &&
        PlausibleAlignmentValue(r.radius) && PlausibleAlignmentValue(r.length)) {
      r.clockwise = cwBit != 0;
      if (endBit != nullptr) *endBit = s.position;
      return r;
    }
  }

  // 3. Curve sub-entities: all begin with B flag == 0, BL id, BL prev, BL next.
  Cursor a(bytes, bitCount, afterSub);
  uint32_t flag = 1;
  AlignmentSubEntityRecord r;
  if (!a.Read(1, &flag) || flag != 0 || !a.Long(&r.id) || !a.Long(&r.previous) || !a.Long(&r.next) ||
      !ValidLinkIds(r.id, r.previous, r.next))
    return std::nullopt;

  if (subtype == kAlignmentFreeCurveRadiusSub) {
    if (r.previous == 0 || r.next == 0) return std::nullopt;
    r.kind = AlignmentSubEntityKind::FreeCurveRadius;
    if (!a.Double(&r.radius) || !(r.radius > 1e-6) || !PlausibleAlignmentValue(r.radius)) return std::nullopt;
  } else if (subtype == kAlignmentFreeCurvePtSub) {
    if (r.previous == 0 || r.next == 0) return std::nullopt;
    r.kind = AlignmentSubEntityKind::FreeCurveThroughPoint;
    if (!RawDouble(bytes, bitCount, a.position, &r.ax) || !RawDouble(bytes, bitCount, a.position + 64, &r.ay) ||
        !PlausibleAlignmentCoord(r.ax) || !PlausibleAlignmentCoord(r.ay))
      return std::nullopt;
    a.position += 128;
  } else if (subtype == kAlignmentFixedCurve3PtSub) {
    r.kind = AlignmentSubEntityKind::FixedCurveThreePoints;
    if (!RawDouble(bytes, bitCount, a.position, &r.ax) || !RawDouble(bytes, bitCount, a.position + 64, &r.ay) ||
        !RawDouble(bytes, bitCount, a.position + 128, &r.bx) ||
        !RawDouble(bytes, bitCount, a.position + 192, &r.by) ||
        !RawDouble(bytes, bitCount, a.position + 256, &r.cx) ||
        !RawDouble(bytes, bitCount, a.position + 320, &r.cy))
      return std::nullopt;
    if (!PlausibleAlignmentCoord(r.ax) || !PlausibleAlignmentCoord(r.ay) || !PlausibleAlignmentCoord(r.bx) ||
        !PlausibleAlignmentCoord(r.by) || !PlausibleAlignmentCoord(r.cx) || !PlausibleAlignmentCoord(r.cy))
      return std::nullopt;
    // Reject degenerate / collinear triples.
    const double area2 = (r.bx - r.ax) * (r.cy - r.ay) - (r.by - r.ay) * (r.cx - r.ax);
    if (!(std::fabs(area2) > 1e-9)) return std::nullopt;
    a.position += 384;
  } else if (subtype == kAlignmentFixedCurveCenterSub) {
    r.kind = AlignmentSubEntityKind::FixedCurveCenterRadius;
    uint32_t cwBit = 0;
    if (!RawDouble(bytes, bitCount, a.position, &r.cx) || !RawDouble(bytes, bitCount, a.position + 64, &r.cy) ||
        !PlausibleAlignmentCoord(r.cx) || !PlausibleAlignmentCoord(r.cy))
      return std::nullopt;
    a.position += 128;
    if (!a.Double(&r.radius) || !(r.radius > 1e-6) || !PlausibleAlignmentValue(r.radius) || !a.Read(1, &cwBit))
      return std::nullopt;
    r.clockwise = cwBit != 0;
  } else if (subtype == kAlignmentFloatCurvePrevPtSub) {
    if (r.previous == 0) return std::nullopt;
    r.kind = AlignmentSubEntityKind::FloatCurvePrevThroughPoint;
    if (!RawDouble(bytes, bitCount, a.position, &r.ax) || !RawDouble(bytes, bitCount, a.position + 64, &r.ay) ||
        !PlausibleAlignmentCoord(r.ax) || !PlausibleAlignmentCoord(r.ay))
      return std::nullopt;
    a.position += 128;
  } else if (subtype == kAlignmentFloatCurvePrevRLSub || subtype == kAlignmentFloatCurveNextRLSub) {
    if (subtype == kAlignmentFloatCurvePrevRLSub && r.previous == 0) return std::nullopt;
    if (subtype == kAlignmentFloatCurveNextRLSub && r.next == 0) return std::nullopt;
    r.kind = subtype == kAlignmentFloatCurvePrevRLSub ? AlignmentSubEntityKind::FloatCurvePrevRadiusLength
                                                      : AlignmentSubEntityKind::FloatCurveNextRadiusLength;
    uint32_t cwBit = 0;
    if (!a.Double(&r.radius) || !a.Double(&r.length) || !a.Read(1, &cwBit) || !(r.radius > 1e-6) ||
        !(r.length > 1e-6) || !PlausibleAlignmentValue(r.radius) || !PlausibleAlignmentValue(r.length))
      return std::nullopt;
    r.clockwise = cwBit != 0;
  } else {
    return std::nullopt;
  }
  if (endBit != nullptr) *endBit = a.position;
  return r;
}

std::optional<AlignmentEquationRecord> EquationAt(const unsigned char* bytes, std::size_t bitCount, std::size_t at) {
  double raw = 0.0, again = 0.0;
  AlignmentEquationRecord e;
  uint32_t direction = 0;
  if (!FullDouble(bytes, bitCount, at, &raw) || !FullDouble(bytes, bitCount, at + kEquationRepeatBits, &again) ||
      raw != again || !FullDouble(bytes, bitCount, at + kEquationRepeatBits + 66, &e.stationAhead) ||
      !ReadBits(bytes, bitCount, at + kEquationDirectionBit, 1, &direction))
    return std::nullopt;
  auto station = [](double v) { return PlausibleAlignmentValue(v) && (v == 0.0 || std::fabs(v) >= 1e-6); };
  if (!station(raw) || !station(e.stationAhead)) return std::nullopt;
  uint32_t word = 0, any = 0;
  for (std::size_t k = 0; k < 4; ++k) {
    if (!ReadBits(bytes, bitCount, at + 66 + 32 * k, 32, &word)) return std::nullopt;
    any |= word;
  }
  if (any == 0) return std::nullopt;
  e.rawStationBack = raw;
  e.increasing = direction != 0;
  return e;
}

/// Decodes the Civil 3D design speed table: BL count, then `count` entries of (BL 1..count, BD station, BD speed, 128b GUID).
std::vector<AlignmentDesignSpeedRecord> ScanDesignSpeeds(const unsigned char* bytes, std::size_t dataEnd,
                                                         std::size_t scanFrom) {
  auto validStation = [](double v) { return PlausibleAlignmentValue(v) && (v == 0.0 || std::fabs(v) >= 1e-6); };
  auto validSpeed = [](double v) { return std::isfinite(v) && v >= 1.0 && v <= 500.0; };
  for (std::size_t at = scanFrom; at + 160 <= dataEnd; ++at) {
    Cursor c(bytes, dataEnd, at);
    uint32_t count = 0;
    if (!c.Long(&count) || count == 0 || count > 64) continue;
    std::vector<AlignmentDesignSpeedRecord> speeds;
    speeds.reserve(count);
    bool ok = true;
    for (uint32_t idx = 1; idx <= count; ++idx) {
      uint32_t entryId = 0;
      double sta = 0.0, spd = 0.0;
      if (!c.Long(&entryId) || entryId != idx) {
        ok = false;
        break;
      }
      // Require full doubles (not 0/1 shorthand) for speed, and finite plausible station; station may be 0.0 shorthand.
      if (!c.Double(&sta) || !validStation(sta)) {
        ok = false;
        break;
      }
      if (!FullDouble(bytes, dataEnd, c.position, &spd) || !validSpeed(spd)) {
        ok = false;
        break;
      }
      c.position += 66;
      // Validate non-zero 128-bit GUID after every entry.
      uint32_t word = 0, any = 0;
      for (int k = 0; k < 4; ++k) {
        if (!c.Read(32, &word)) {
          ok = false;
          break;
        }
        any |= word;
      }
      if (!ok || any == 0) {
        ok = false;
        break;
      }
      if (!speeds.empty() && !(sta > speeds.back().rawStation - 1e-9)) {
        ok = false;
        break;
      }
      speeds.push_back({sta, spd});
    }
    if (ok && !speeds.empty()) return speeds;
  }
  return {};
}

}  // namespace

std::optional<CivilGeometryBits> EncodeAlignmentSubEntity(const AlignmentSubEntityRecord& entity) {
  using Kind = AlignmentSubEntityKind;
  const Kind kind = entity.kind;
  uint32_t subtype = 0;
  bool line = false;
  bool curve = false;
  switch (kind) {
    case Kind::FixedLineTwoPoints: subtype = kAlignmentFixedLineSub; line = true; break;
    case Kind::FloatLinePrevThroughPoint: subtype = kAlignmentFloatLinePrevPtSub; line = true; break;
    case Kind::FloatLinePrevByLength: subtype = kAlignmentFloatLinePrevLenSub; line = true; break;
    case Kind::FloatLineNextByLength: subtype = kAlignmentFloatLineNextLenSub; line = true; break;
    case Kind::FreeLineBetweenCurves: subtype = kAlignmentFreeLineSub; line = true; break;
    case Kind::FixedCurveCenterRadius: subtype = kAlignmentFixedCurveCenterSub; curve = true; break;
    case Kind::FixedCurveThreePoints: subtype = kAlignmentFixedCurve3PtSub; curve = true; break;
    case Kind::FloatCurvePrevThroughPoint: subtype = kAlignmentFloatCurvePrevPtSub; curve = true; break;
    case Kind::FloatCurvePrevRadiusLength: subtype = kAlignmentFloatCurvePrevRLSub; curve = true; break;
    case Kind::FloatCurveNextRadiusLength: subtype = kAlignmentFloatCurveNextRLSub; curve = true; break;
    case Kind::FreeCurveThroughPoint: subtype = kAlignmentFreeCurvePtSub; curve = true; break;
    case Kind::FreeCurveRadius: subtype = kAlignmentFreeCurveRadiusSub; curve = true; break;
    case Kind::FixedSpiralOutCurve: subtype = kAlignmentFixedSpiralOutSub; break;
    case Kind::FloatSpiralPrev: subtype = kAlignmentFloatSpiralPrevSub; break;
    case Kind::FreeScs: subtype = kAlignmentFreeScsSub; break;
    default: return std::nullopt;
  }

  CivilBitWriter data;
  if (line) {
    data.Bits(22, kAlignmentLinePrefix22);
  } else {
    data.Double(-1.0);
  }
  const std::size_t firstField = data.output.bitCount;
  data.Long(subtype);
  if (curve) data.Bits(1, 0);
  data.Long(entity.id);
  data.Long(entity.previous);
  data.Long(entity.next);
  switch (kind) {
    case Kind::FixedLineTwoPoints:
    case Kind::FloatLinePrevThroughPoint:
    case Kind::FixedCurveThreePoints:
    case Kind::FloatCurvePrevThroughPoint:
    case Kind::FreeCurveThroughPoint:
      data.RawDouble(entity.ax);
      data.RawDouble(entity.ay);
      if (kind == Kind::FixedLineTwoPoints || kind == Kind::FixedCurveThreePoints) {
        data.RawDouble(entity.bx);
        data.RawDouble(entity.by);
      }
      if (kind == Kind::FixedCurveThreePoints) {
        data.RawDouble(entity.cx);
        data.RawDouble(entity.cy);
      }
      break;
    case Kind::FloatLinePrevByLength:
    case Kind::FloatLineNextByLength:
      data.Double(entity.length);
      break;
    case Kind::FreeLineBetweenCurves:
      break;
    case Kind::FixedCurveCenterRadius:
      data.RawDouble(entity.cx);
      data.RawDouble(entity.cy);
      data.Double(entity.radius);
      data.Bits(1, entity.clockwise);
      break;
    case Kind::FloatCurvePrevRadiusLength:
    case Kind::FloatCurveNextRadiusLength:
      data.Double(entity.radius);
      data.Double(entity.length);
      data.Bits(1, entity.clockwise);
      break;
    case Kind::FreeCurveRadius:
      data.Double(entity.radius);
      break;
    case Kind::FixedSpiralOutCurve:
    case Kind::FloatSpiralPrev:
      data.Long(entity.spiralType);
      data.Bits(1, entity.clockwise);
      data.Double(entity.radius);
      data.Double(entity.length);
      break;
    case Kind::FreeScs:
      data.Long(entity.spiralType);
      data.Double(entity.spiralIn);
      data.Double(entity.radius);
      data.Double(entity.spiralOut);
      break;
  }

  std::size_t end = 0;
  const auto decoder = line ? LineSubEntityAt : NonLineSubEntityAt;
  const auto decoded = decoder(data.output.bytes.data(), data.output.bitCount, firstField, &end);
  if (!decoded || decoded->kind != kind || end != data.output.bitCount)
    return std::nullopt;
  return std::move(data.output);
}

std::optional<AlignmentRecord> DecodeAlignment(const unsigned char* bytes, std::size_t bitCount,
                                               std::size_t stringStart, std::size_t stringBitCount) {
  assert(bytes != nullptr || bitCount == 0);
  assert(stringStart <= bitCount || stringBitCount == 0);
  uint32_t signature = 0, revision = 0;
  if (bytes == nullptr || bitCount < 354 + 66 || !ReadBits(bytes, bitCount, 0, 16, &signature) ||
      signature != kAlignmentSignature || !ReadBits(bytes, bitCount, 16, 19, &revision) ||
      revision != kAlignmentRevision)
    return std::nullopt;

  const std::size_t dataEnd = std::min(bitCount, stringStart);

  // Locate the 32-bit station anchor (0x0480e901 or Civil 3D 2026's 0x02036901) preceded by at least 120 zero bits.
  constexpr uint32_t kAlignmentStationAnchor2026 = 0x02036901u;
  std::size_t anchorBit = 0;
  const std::size_t anchorLimit = dataEnd;
  for (std::size_t p = 120; p + 34 <= anchorLimit; ++p) {
    uint32_t w = 0;
    if (!ReadBits(bytes, dataEnd, p, 32, &w) ||
        (w != kAlignmentStationAnchor && w != kAlignmentStationAnchor2026))
      continue;
    bool zeros = true;
    for (std::size_t k = 0; k < 120; k += 24) {
      uint32_t z = 1;
      if (!ReadBits(bytes, dataEnd, p - 120 + k, 24, &z) || z != 0) {
        zeros = false;
        break;
      }
    }
    if (zeros) {
      anchorBit = p;
      break;
    }
  }

  AlignmentRecord record;
  uint32_t hasAuditBit = 0;
  (void)ReadBits(bytes, dataEnd, 79, 1, &hasAuditBit);
  std::size_t auditCount = hasAuditBit != 0 ? 1u : 0u;
  if (anchorBit >= 320 && (anchorBit - 320) % 176 == 0) auditCount = (anchorBit - 320) / 176;

  if (stringStart <= bitCount && stringBitCount <= bitCount - stringStart) {
    Cursor strings(bytes, stringStart + stringBitCount, stringStart);
    std::vector<std::u16string> texts;
    while (strings.position < stringStart + stringBitCount && texts.size() < 16) {
      std::u16string text;
      if (!strings.Text(&text)) break;
      texts.push_back(std::move(text));
    }
    if (!texts.empty() && texts[0] == u"AeccImpAlignment") {
      if (texts.size() > 2) record.description = texts[2];
      const std::size_t nameIdx = 3 + auditCount;
      if (nameIdx < texts.size() && !texts[nameIdx].empty()) {
        record.name = texts[nameIdx];
      } else {
        for (std::size_t k = texts.size(); k > 2; --k) {
          if (!texts[k - 1].empty()) {
            record.name = texts[k - 1];
            break;
          }
        }
      }
    }
  }

  std::size_t entityScanStart = 354;
  if (anchorBit > 0) {
    Cursor stationCursor(bytes, dataEnd, anchorBit + 32);
    double refOffset = 0.0, station = 0.0;
    if (stationCursor.Double(&refOffset) && stationCursor.Double(&station) && PlausibleAlignmentValue(station)) {
      record.startingStation = station;
      entityScanStart = stationCursor.position;
    }
  }

  std::unordered_set<uint32_t> seenIds;
  std::size_t lastRecordEnd = entityScanStart;
  for (std::size_t at = entityScanStart; at < dataEnd; ++at) {
    std::size_t endBit = at;
    std::optional<AlignmentSubEntityRecord> sub;
    if (auto line = LineSubEntityAt(bytes, dataEnd, at, &endBit)) {
      sub = std::move(line);
    } else if (auto other = NonLineSubEntityAt(bytes, dataEnd, at, &endBit)) {
      sub = std::move(other);
    }
    if (!sub || !seenIds.insert(sub->id).second) continue;

    if (sub->kind == AlignmentSubEntityKind::FixedLineTwoPoints) {
      record.tangents.push_back({sub->id, sub->previous, sub->next, sub->ax, sub->ay, sub->bx, sub->by});
    } else if (sub->kind == AlignmentSubEntityKind::FreeCurveRadius) {
      record.corners.push_back({sub->id, sub->previous, sub->next, sub->radius, 0.0, 0.0});
    } else if (sub->kind == AlignmentSubEntityKind::FreeScs) {
      record.corners.push_back({sub->id, sub->previous, sub->next, sub->radius, sub->spiralIn, sub->spiralOut});
    }
    record.subEntities.push_back(*sub);
    lastRecordEnd = endBit;
    if (endBit > at) at = endBit - 1;
  }

  if (record.subEntities.empty()) return std::nullopt;

  // Decode AlignmentType (1..5) from the tail trailer marker.
  const std::size_t tailStart = dataEnd > 180 ? dataEnd - 180 : lastRecordEnd;
  for (std::size_t p = tailStart; p + 33 <= dataEnd; ++p) {
    uint32_t marker = 0;
    if (!ReadBits(bytes, dataEnd, p, 23, &marker) || marker != kAlignmentTypeMarker23) continue;
    Cursor tc(bytes, dataEnd, p + 23);
    uint32_t alType = 0;
    if (tc.Long(&alType) && alType >= 1 && alType <= 5) {
      record.alignmentType = alType;
      break;
    }
  }

  // The equation list and design speeds follow the sub-entities.
  for (std::size_t at = lastRecordEnd; at < dataEnd; ++at) {
    if (auto e = EquationAt(bytes, dataEnd, at)) {
      record.equations.push_back(*e);
      at += kEquationDirectionBit;
    }
  }
  record.designSpeeds = ScanDesignSpeeds(bytes, dataEnd, lastRecordEnd);
  return record;
}

std::optional<AlignmentStyleRecord> DecodeAlignmentStyle(const unsigned char* bytes, std::size_t bitCount,
                                                         std::size_t stringStart, std::size_t stringBitCount) {
  if (bytes == nullptr || stringStart > bitCount || stringBitCount > bitCount - stringStart) return std::nullopt;
  const auto name = DecodeStyleName(bytes, bitCount, stringStart, stringBitCount);
  if (!name || name->empty()) return std::nullopt;

  std::vector<std::size_t> headers;
  for (std::size_t p = 0; p + 32 <= stringStart; ++p) {
    uint32_t tag = 0;
    if (ReadBits(bytes, stringStart, p, 32, &tag) && tag == 0x54150950u) headers.push_back(p + 32);
  }
  if (headers.size() < kAlignmentStylePlanComponentCount) return std::nullopt;

  AlignmentStyleRecord result;
  result.name = *name;
  for (std::size_t i = 0; i < kAlignmentStylePlanComponentCount; ++i) {
    Cursor c(bytes, stringStart, headers[i]);
    uint32_t visible = 0, index = 0, color = 0, flags = 0, weight = 0;
    double ltScale = 0.0;
    if (!c.Read(1, &visible) || !c.Short(&index) || index != 0 || !c.Long(&color) ||
        (color >> 24) < 0xc0 || (color >> 24) > 0xc8 || !c.Read(8, &flags) || flags != 0 ||
        !c.Short(&weight) || !c.Double(&ltScale) || ltScale <= 0.0)
      return std::nullopt;
    result.components[i].visible = visible != 0;
    result.components[i].color = color;
    result.components[i].lineweight = static_cast<int16_t>(static_cast<uint16_t>(weight));
  }
  return result;
}

std::optional<AlignmentStationLabelGroupRecord> DecodeAlignmentStationLabelGroup(
    const unsigned char* bytes, std::size_t bitCount, std::size_t stringStart, std::size_t stringBitCount) {
  uint32_t signature = 0, revision = 0;
  if (bytes == nullptr || stringStart > bitCount || stringBitCount > bitCount - stringStart ||
      !ReadBits(bytes, bitCount, 0, 16, &signature) || signature != kAlignmentSignature ||
      !ReadBits(bytes, bitCount, 16, 19, &revision) || revision != kAlignmentRevision)
    return std::nullopt;
  Cursor strings(bytes, stringStart + stringBitCount, stringStart);
  std::u16string clsName;
  if (!strings.Text(&clsName) || clsName != u"AeccImpAlignmentStationLabeling") return std::nullopt;

  constexpr std::size_t kIncBit1 = 389;
  constexpr std::size_t kIncBit2 = 824;
  double inc1 = 0.0, inc2 = 0.0;
  Cursor c1(bytes, stringStart, kIncBit1);
  Cursor c2(bytes, stringStart, kIncBit2);
  if (!c1.Double(&inc1) || !c2.Double(&inc2) || !(inc1 > 0.0) || !(inc1 <= 1e6) ||
      std::fabs(inc1 - inc2) > 1e-6)
    return std::nullopt;
  return AlignmentStationLabelGroupRecord{inc1};
}

std::optional<StationOffsetLabelRecord> DecodeStationOffsetLabel(const unsigned char* unknownBits,
                                                                 std::size_t unknownBitCount) {
  constexpr std::size_t kRawAnchorBit = 347;
  constexpr std::size_t kDragOffsetBit = 640;
  constexpr std::size_t kGapAfterDragBits = 207;
  uint32_t signature = 0, revision = 0;
  if (unknownBits == nullptr || unknownBitCount < kDragOffsetBit + 4 + kGapAfterDragBits + 4 ||
      !ReadBits(unknownBits, unknownBitCount, 0, 16, &signature) || signature != kAlignmentSignature ||
      !ReadBits(unknownBits, unknownBitCount, 16, 19, &revision) || revision != kAlignmentRevision)
    return std::nullopt;

  double rawX = 0.0, rawY = 0.0;
  if (!ReadLittleDouble(unknownBits, unknownBitCount, kRawAnchorBit, &rawX) ||
      !ReadLittleDouble(unknownBits, unknownBitCount, kRawAnchorBit + 64, &rawY) ||
      !PlausibleAlignmentValue(rawX) || !PlausibleAlignmentValue(rawY))
    return std::nullopt;

  Cursor c(unknownBits, unknownBitCount, kDragOffsetBit);
  double dragX = 0.0, dragY = 0.0;
  if (!c.Double(&dragX) || !c.Double(&dragY) || !PlausibleAlignmentValue(dragX) || !PlausibleAlignmentValue(dragY))
    return std::nullopt;

  c.position += kGapAfterDragBits;
  double dupX = 0.0, dupY = 0.0;
  if (!c.Double(&dupX) || !c.Double(&dupY) || std::fabs(dupX - rawX) > 1e-6 || std::fabs(dupY - rawY) > 1e-6)
    return std::nullopt;

  StationOffsetLabelRecord out;
  out.anchor = {rawX, rawY, 0.0};
  out.dragOffset = {dragX, dragY, 0.0};
  out.dragged = std::hypot(dragX, dragY) > 1e-6;
  return out;
}

}  // namespace libredwgcivil

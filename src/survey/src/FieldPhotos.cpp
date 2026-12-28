#include <GoSurvey/Survey/FieldPhotos.hpp>

#include <GoSurvey/Survey/CoordinateSystems.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <utility>

namespace GoSurvey::Survey {

namespace {

constexpr std::uint32_t kMaxIfdEntries = 256;

std::string UpperAscii(std::string_view s) {
  std::string out;
  out.reserve(s.size());
  for (unsigned char c : s) out.push_back(static_cast<char>(std::toupper(c)));
  return out;
}

bool ReadU16(const std::uint8_t* base, std::size_t len, std::size_t off, bool le, std::uint16_t* out) {
  if (off > len || len - off < 2) return false;
  const std::uint16_t b0 = base[off];
  const std::uint16_t b1 = base[off + 1];
  *out = le ? static_cast<std::uint16_t>(b0 | (b1 << 8)) : static_cast<std::uint16_t>((b0 << 8) | b1);
  return true;
}

bool ReadU32(const std::uint8_t* base, std::size_t len, std::size_t off, bool le, std::uint32_t* out) {
  if (off > len || len - off < 4) return false;
  const std::uint32_t b0 = base[off];
  const std::uint32_t b1 = base[off + 1];
  const std::uint32_t b2 = base[off + 2];
  const std::uint32_t b3 = base[off + 3];
  *out = le ? (b0 | (b1 << 8) | (b2 << 16) | (b3 << 24)) : ((b0 << 24) | (b1 << 16) | (b2 << 8) | b3);
  return true;
}

bool ReadRational(const std::uint8_t* base, std::size_t len, std::size_t off, bool le, bool isSigned, double* out) {
  std::uint32_t numU = 0, denU = 0;
  if (!ReadU32(base, len, off, le, &numU) || !ReadU32(base, len, off + 4, le, &denU)) return false;
  if (isSigned) {
    const auto num = static_cast<std::int32_t>(numU);
    const auto den = static_cast<std::int32_t>(denU);
    if (den == 0) return false;
    *out = static_cast<double>(num) / static_cast<double>(den);
  } else {
    if (denU == 0) return false;
    *out = static_cast<double>(numU) / static_cast<double>(denU);
  }
  return std::isfinite(*out);
}

std::string ReadAsciiTag(const std::uint8_t* tiff, std::size_t tiffLen, std::size_t entryOff,
                         std::uint32_t count, bool le) {
  if (count == 0 || count > 256) return {};
  std::size_t dataOff = entryOff + 8;
  if (count > 4) {
    std::uint32_t ptr = 0;
    if (!ReadU32(tiff, tiffLen, entryOff + 8, le, &ptr)) return {};
    dataOff = ptr;
  }
  if (dataOff >= tiffLen) return {};
  const std::size_t avail = std::min<std::size_t>(count, tiffLen - dataOff);
  std::string s(reinterpret_cast<const char*>(tiff + dataOff), avail);
  while (!s.empty() && (s.back() == '\0' || s.back() == ' ' || s.back() == '\r' || s.back() == '\n')) s.pop_back();
  std::size_t lead = 0;
  while (lead < s.size() && (s[lead] == ' ' || s[lead] == '\t')) ++lead;
  if (lead > 0) s.erase(0, lead);
  return s;
}

std::string NormalizeExifDateTime(std::string_view raw) {
  // Standard EXIF format: "YYYY:MM:DD HH:MM:SS"
  if (raw.size() >= 19 && raw[4] == ':' && raw[7] == ':' && raw[10] == ' ' && raw[13] == ':' && raw[16] == ':') {
    std::string out(raw.substr(0, 19));
    out[4] = '-';
    out[7] = '-';
    return out;
  }
  if (raw.size() >= 10 && raw[4] == ':' && raw[7] == ':') {
    std::string out(raw.substr(0, 10));
    out[4] = '-';
    out[7] = '-';
    return out;
  }
  return std::string(raw);
}

bool ReadGpsDms(const std::uint8_t* tiff, std::size_t tiffLen, std::size_t entryOff,
                std::uint16_t type, std::uint32_t count, bool le, double* outDeg) {
  if ((type != 5 && type != 10) || count < 3) return false;
  std::uint32_t ptr = 0;
  if (!ReadU32(tiff, tiffLen, entryOff + 8, le, &ptr)) return false;
  double d = 0.0, m = 0.0, s = 0.0;
  const bool isSigned = (type == 10);
  if (!ReadRational(tiff, tiffLen, ptr, le, isSigned, &d) ||
      !ReadRational(tiff, tiffLen, ptr + 8, le, isSigned, &m) ||
      !ReadRational(tiff, tiffLen, ptr + 16, le, isSigned, &s)) {
    return false;
  }
  const double deg = std::fabs(d) + std::fabs(m) / 60.0 + std::fabs(s) / 3600.0;
  if (!std::isfinite(deg)) return false;
  *outDeg = (d < 0.0) ? -deg : deg;
  return true;
}

void ParseTiffExif(const std::uint8_t* tiff, std::size_t tiffLen, ExifMetadata* out) {
  if (!tiff || tiffLen < 8 || !out) return;
  bool le = false;
  if (tiff[0] == 'I' && tiff[1] == 'I') le = true;
  else if (tiff[0] == 'M' && tiff[1] == 'M') le = false;
  else return;

  std::uint16_t magic = 0;
  std::uint32_t ifd0Off = 0;
  if (!ReadU16(tiff, tiffLen, 2, le, &magic) || magic != 42) return;
  if (!ReadU32(tiff, tiffLen, 4, le, &ifd0Off) || ifd0Off >= tiffLen) return;

  out->hasExif = true;

  std::uint32_t exifIfdOff = 0;
  std::uint32_t gpsIfdOff = 0;
  std::string ifd0DateTime;

  auto walkIfd = [&](std::size_t off, auto&& onEntry) {
    std::uint16_t nEntries = 0;
    if (!ReadU16(tiff, tiffLen, off, le, &nEntries)) return;
    const std::uint32_t limit = std::min<std::uint32_t>(nEntries, kMaxIfdEntries);
    for (std::uint32_t i = 0; i < limit; ++i) {
      const std::size_t eOff = off + 2 + static_cast<std::size_t>(i) * 12;
      if (eOff + 12 > tiffLen) break;
      std::uint16_t tag = 0, type = 0;
      std::uint32_t count = 0;
      if (!ReadU16(tiff, tiffLen, eOff, le, &tag) || !ReadU16(tiff, tiffLen, eOff + 2, le, &type) ||
          !ReadU32(tiff, tiffLen, eOff + 4, le, &count)) {
        break;
      }
      onEntry(tag, type, count, eOff);
    }
  };

  walkIfd(ifd0Off, [&](std::uint16_t tag, std::uint16_t type, std::uint32_t count, std::size_t eOff) {
    if (tag == 0x0110 && type == 2) {
      out->cameraModel = ReadAsciiTag(tiff, tiffLen, eOff, count, le);
    } else if (tag == 0x0112 && type == 3 && count >= 1) {
      std::uint16_t orient = 1;
      if (ReadU16(tiff, tiffLen, eOff + 8, le, &orient) && orient >= 1 && orient <= 8) {
        out->orientation = static_cast<int>(orient);
      }
    } else if (tag == 0x0132 && type == 2) {
      ifd0DateTime = NormalizeExifDateTime(ReadAsciiTag(tiff, tiffLen, eOff, count, le));
    } else if (tag == 0x8769 && (type == 4 || type == 3)) {
      std::uint32_t v = 0;
      if (type == 4 && ReadU32(tiff, tiffLen, eOff + 8, le, &v)) exifIfdOff = v;
    } else if (tag == 0x8825 && (type == 4 || type == 3)) {
      std::uint32_t v = 0;
      if (type == 4 && ReadU32(tiff, tiffLen, eOff + 8, le, &v)) gpsIfdOff = v;
    }
  });

  if (exifIfdOff > 0 && exifIfdOff < tiffLen) {
    std::string dtOrig, dtDig;
    walkIfd(exifIfdOff, [&](std::uint16_t tag, std::uint16_t type, std::uint32_t count, std::size_t eOff) {
      if (tag == 0x9003 && type == 2) {
        dtOrig = NormalizeExifDateTime(ReadAsciiTag(tiff, tiffLen, eOff, count, le));
      } else if (tag == 0x9004 && type == 2) {
        dtDig = NormalizeExifDateTime(ReadAsciiTag(tiff, tiffLen, eOff, count, le));
      }
    });
    if (!dtOrig.empty()) out->dateTimeOriginal = std::move(dtOrig);
    else if (!dtDig.empty()) out->dateTimeOriginal = std::move(dtDig);
  }
  if (out->dateTimeOriginal.empty() && !ifd0DateTime.empty()) {
    out->dateTimeOriginal = std::move(ifd0DateTime);
  }

  if (gpsIfdOff > 0 && gpsIfdOff < tiffLen) {
    char latRef = 'N';
    char lonRef = 'E';
    bool haveLat = false, haveLon = false;
    double lat = 0.0, lon = 0.0;
    int altRef = 0;
    bool haveAlt = false;
    double alt = 0.0;

    walkIfd(gpsIfdOff, [&](std::uint16_t tag, std::uint16_t type, std::uint32_t count, std::size_t eOff) {
      if (tag == 0x0001 && type == 2) {
        const std::string s = UpperAscii(ReadAsciiTag(tiff, tiffLen, eOff, count, le));
        if (!s.empty() && (s[0] == 'N' || s[0] == 'S')) latRef = s[0];
      } else if (tag == 0x0002) {
        haveLat = ReadGpsDms(tiff, tiffLen, eOff, type, count, le, &lat);
      } else if (tag == 0x0003 && type == 2) {
        const std::string s = UpperAscii(ReadAsciiTag(tiff, tiffLen, eOff, count, le));
        if (!s.empty() && (s[0] == 'E' || s[0] == 'W')) lonRef = s[0];
      } else if (tag == 0x0004) {
        haveLon = ReadGpsDms(tiff, tiffLen, eOff, type, count, le, &lon);
      } else if (tag == 0x0005 && (type == 1 || type == 3) && count >= 1) {
        altRef = tiff[eOff + 8];
      } else if (tag == 0x0006 && (type == 5 || type == 10) && count >= 1) {
        std::uint32_t ptr = 0;
        if (ReadU32(tiff, tiffLen, eOff + 8, le, &ptr)) {
          haveAlt = ReadRational(tiff, tiffLen, ptr, le, type == 10, &alt);
        }
      }
    });

    if (haveLat && haveLon) {
      if (latRef == 'S' && lat > 0.0) lat = -lat;
      if (lonRef == 'W' && lon > 0.0) lon = -lon;
      if (std::fabs(lat) <= 90.0 && std::fabs(lon) <= 180.0) {
        out->hasGps = true;
        out->latitudeDeg = lat;
        out->longitudeDeg = lon;
        if (haveAlt && std::isfinite(alt)) {
          out->hasAltitude = true;
          out->altitudeMeters = (altRef == 1 && alt > 0.0) ? -alt : alt;
        }
      }
    }
  }
}

bool ParsePositiveInt(std::string_view s, int* out) {
  if (s.empty()) return false;
  for (unsigned char c : s) {
    if (!std::isdigit(c)) return false;
  }
  while (s.size() > 1 && s.front() == '0') s.remove_prefix(1);
  int val = 0;
  const auto res = std::from_chars(s.data(), s.data() + s.size(), val);
  if (res.ec != std::errc{} || res.ptr != s.data() + s.size() || val <= 0) return false;
  *out = val;
  return true;
}

bool ParseIsoTimestampSeconds(std::string_view s, std::int64_t* outSec) {
  // Accepts "YYYY-MM-DD HH:MM:SS" or "YYYY-MM-DDTHH:MM:SS" (or YYYY:MM:DD HH:MM:SS).
  if (s.size() < 19) return false;
  auto dig = [&](std::size_t off, std::size_t len, int* dst) -> bool {
    int v = 0;
    const auto res = std::from_chars(s.data() + off, s.data() + off + len, v);
    if (res.ec != std::errc{} || res.ptr != s.data() + off + len) return false;
    *dst = v;
    return true;
  };
  int Y = 0, M = 0, D = 0, h = 0, m = 0, sec = 0;
  if (!dig(0, 4, &Y) || !dig(5, 2, &M) || !dig(8, 2, &D) || !dig(11, 2, &h) || !dig(14, 2, &m) || !dig(17, 2, &sec))
    return false;
  if (M < 1 || M > 12 || D < 1 || D > 31 || h < 0 || h > 23 || m < 0 || m > 59 || sec < 0 || sec > 60) return false;
  // Civil days from 1970-01-01 (Howard Hinnant's exact civil-to-days algorithm, UTC-agnostic for diffs).
  const std::int64_t y = static_cast<std::int64_t>(Y) - (M <= 2 ? 1 : 0);
  const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
  const std::int64_t yoe = y - era * 400;
  const std::int64_t doy = (153 * (M + (M > 2 ? -3 : 9)) + 2) / 5 + D - 1;
  const std::int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  const std::int64_t days = era * 146097 + doe - 719468;
  *outSec = days * 86400 + static_cast<std::int64_t>(h) * 3600 + static_cast<std::int64_t>(m) * 60 + sec;
  return true;
}

bool IsCameraGenericPrefix(std::string_view upper) {
  static constexpr std::string_view kCam[] = {
      "IMG", "DSC", "DSCN", "DSCF", "DCIM", "PXL", "MVIMG", "VID", "PHOTO", "PIC",
      "DJI", "GOPR", "GP", "SAM", "WP", "CIMG", "MVI", "MOV", "CAPTURE", "SCREENSHOT",
  };
  for (std::string_view p : kCam) {
    if (upper == p) return true;
  }
  return false;
}

bool IsSurveyPointPrefix(std::string_view upper) {
  static constexpr std::string_view kPref[] = {"POINT", "PNT", "PT", "STA", "SHOT", "PID", "ID", "P", "S"};
  for (std::string_view p : kPref) {
    if (upper == p) return true;
  }
  return false;
}

bool TryStripSurveyPrefixNumber(std::string_view upper, int* outId) {
  // Handle "#214"
  if (upper.size() >= 2 && upper[0] == '#') {
    return ParsePositiveInt(upper.substr(1), outId);
  }
  static constexpr std::string_view kPref[] = {"POINT", "PNT", "PT", "STA", "SHOT", "PID", "ID", "P"};
  for (std::string_view p : kPref) {
    if (upper.size() > p.size() && upper.substr(0, p.size()) == p) {
      const std::string_view rest = upper.substr(p.size());
      if (ParsePositiveInt(rest, outId)) return true;
    }
  }
  return false;
}

std::string FormatDistanceCompact(double d) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.1f", d);
  return std::string(buf);
}

}  // namespace

ExifMetadata ParseExifFromBytes(const std::uint8_t* data, std::size_t size) {
  ExifMetadata out;
  if (!data || size < 8) return out;

  // 1. Raw TIFF header directly.
  if ((data[0] == 'I' && data[1] == 'I' && data[2] == 42 && data[3] == 0) ||
      (data[0] == 'M' && data[1] == 'M' && data[2] == 0 && data[3] == 42)) {
    ParseTiffExif(data, size, &out);
    return out;
  }

  // 2. JPEG container (FF D8 ... APP1 FF E1 "Exif\0\0" ...).
  if (data[0] == 0xFF && data[1] == 0xD8) {
    std::size_t pos = 2;
    int segmentGuard = 0;
    while (pos + 2 <= size && segmentGuard++ < 1024) {
      if (data[pos] != 0xFF) break;
      while (pos < size && data[pos] == 0xFF) ++pos;
      if (pos >= size) break;
      const std::uint8_t marker = data[pos++];
      if (marker == 0xD9 || marker == 0xDA) break;  // EOI or SOS (compressed image stream)
      if (marker == 0x00 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) continue;
      if (pos + 2 > size) break;
      const std::size_t segLen = (static_cast<std::size_t>(data[pos]) << 8) | data[pos + 1];
      if (segLen < 2 || pos + segLen > size) break;
      if (marker == 0xE1 && segLen >= 8) {
        const std::uint8_t* payload = data + pos + 2;
        const std::size_t payloadLen = segLen - 2;
        if (payloadLen >= 14 && std::memcmp(payload, "Exif\0\0", 6) == 0) {
          ParseTiffExif(payload + 6, payloadLen - 6, &out);
          if (out.hasGps || !out.dateTimeOriginal.empty()) return out;
        }
      }
      pos += segLen;
    }
    return out;
  }

  // 3. PNG container (\x89PNG\r\n\x1a\n ... eXIf chunk).
  static constexpr std::uint8_t kPngSig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
  if (size >= 16 && std::memcmp(data, kPngSig, 8) == 0) {
    std::size_t pos = 8;
    int chunkGuard = 0;
    while (pos + 12 <= size && chunkGuard++ < 1024) {
      std::uint32_t chunkLen = 0;
      if (!ReadU32(data, size, pos, /*le=*/false, &chunkLen)) break;
      const std::size_t dataStart = pos + 8;
      if (chunkLen > size || dataStart > size - chunkLen) break;
      if (std::memcmp(data + pos + 4, "eXIf", 4) == 0) {
        ParseTiffExif(data + dataStart, chunkLen, &out);
        return out;
      }
      if (std::memcmp(data + pos + 4, "IEND", 4) == 0) break;
      if (size - dataStart < static_cast<std::size_t>(chunkLen) + 4) break;
      pos = dataStart + chunkLen + 4;
    }
  }

  return out;
}

bool IsSupportedPhotoExtension(std::string_view fileName) {
  const std::size_t dot = fileName.find_last_of('.');
  if (dot == std::string_view::npos) return false;
  const std::string ext = UpperAscii(fileName.substr(dot));
  return ext == ".JPG" || ext == ".JPEG" || ext == ".PNG" || ext == ".WEBP" || ext == ".BMP" ||
         ext == ".TIF" || ext == ".TIFF";
}

std::optional<int> ExtractPointIdFromPhotoFilename(std::string_view fileName,
                                                   const std::unordered_set<int>& knownPointIds,
                                                   int* outUnmatchedHint) {
  if (outUnmatchedHint) *outUnmatchedHint = 0;
  // Strip any directory prefix and file extension.
  const std::size_t slash = fileName.find_last_of("/\\");
  std::string_view stem = (slash == std::string_view::npos) ? fileName : fileName.substr(slash + 1);
  const std::size_t dot = stem.find_last_of('.');
  if (dot != std::string_view::npos) stem = stem.substr(0, dot);
  if (stem.empty()) return std::nullopt;

  // Tokenize on common delimiters.
  std::vector<std::string> tokens;
  std::size_t i = 0;
  while (i < stem.size()) {
    while (i < stem.size() && (stem[i] == '_' || stem[i] == '-' || stem[i] == ' ' || stem[i] == '.' ||
                               stem[i] == '(' || stem[i] == ')' || stem[i] == '[' || stem[i] == ']')) {
      ++i;
    }
    if (i >= stem.size()) break;
    const std::size_t start = i;
    while (i < stem.size() && stem[i] != '_' && stem[i] != '-' && stem[i] != ' ' && stem[i] != '.' &&
           stem[i] != '(' && stem[i] != ')' && stem[i] != '[' && stem[i] != ']') {
      ++i;
    }
    tokens.push_back(UpperAscii(stem.substr(start, i - start)));
  }
  if (tokens.empty()) return std::nullopt;

  int firstHint = 0;
  auto recordHint = [&](int id) {
    if (firstHint == 0 && id > 0) firstHint = id;
  };

  // Pass 1: explicit surveying prefix ("PT214", "PT_214", "P-214", "POINT_214", "#214") anywhere in name.
  bool sawExplicitPointToken = false;
  for (std::size_t t = 0; t < tokens.size(); ++t) {
    int id = 0;
    if (TryStripSurveyPrefixNumber(tokens[t], &id)) {
      sawExplicitPointToken = true;
      if (knownPointIds.count(id) != 0) return id;
      recordHint(id);
    }
    if (IsSurveyPointPrefix(tokens[t]) && t + 1 < tokens.size() && ParsePositiveInt(tokens[t + 1], &id)) {
      sawExplicitPointToken = true;
      if (knownPointIds.count(id) != 0) return id;
      recordHint(id);
    }
  }
  // If the filename explicitly named a point (e.g. "PT214_2.jpg") and that point isn't in the drawing,
  // never fall through and reinterpret the photo sequence suffix ("2") as a different point ID.
  if (sawExplicitPointToken) {
    if (outUnmatchedHint) *outUnmatchedHint = firstHint;
    return std::nullopt;
  }

  // Reject standard camera-generated sequence names without an explicit PT/POINT tag
  // (e.g. "IMG_0001.jpg", "DSC_0012.jpg", "PXL_20261228_143022.jpg") so they fall through to EXIF GPS.
  if (IsCameraGenericPrefix(tokens[0])) {
    if (outUnmatchedHint) *outUnmatchedHint = firstHint;
    return std::nullopt;
  }
  // Also reject glued camera prefixes like "DSC0012", "IMG0014", "GOPR0010".
  {
    std::size_t alphaLen = 0;
    while (alphaLen < tokens[0].size() && std::isalpha(static_cast<unsigned char>(tokens[0][alphaLen]))) ++alphaLen;
    if (alphaLen >= 2 && alphaLen < tokens[0].size() &&
        IsCameraGenericPrefix(std::string_view(tokens[0]).substr(0, alphaLen))) {
      if (outUnmatchedHint) *outUnmatchedHint = firstHint;
      return std::nullopt;
    }
  }

  auto isDateToken = [](std::string_view tok) -> bool {
    int id = 0;
    return tok.size() == 8 && ParsePositiveInt(tok, &id) && id >= 19000101 && id <= 21991231;
  };
  auto isTimeToken = [](std::string_view tok) -> bool {
    int id = 0;
    if (tok.size() != 6 || !ParsePositiveInt(tok, &id)) return false;
    const int hh = id / 10000;
    const int mm = (id / 100) % 100;
    const int ss = id % 100;
    return hh <= 23 && mm <= 59 && ss <= 59;
  };

  // Pass 2: leading pure numeric token ("214.jpg", "214_2.jpg", "214-MH.jpg", "0214.jpg").
  {
    int id = 0;
    if (ParsePositiveInt(tokens[0], &id)) {
      const bool looksLikeDate = isDateToken(tokens[0]);
      if (knownPointIds.count(id) != 0) return id;
      if (!looksLikeDate) {
        // Leading point number not present in drawing: do not reinterpret trailing sequence suffix ("214_2.jpg" -> 2).
        recordHint(id);
        if (outUnmatchedHint) *outUnmatchedHint = firstHint;
        return std::nullopt;
      }
    }
  }

  // Pass 3: trailing/secondary pure numeric token after a feature label (e.g. "MH_214.jpg", "MH_123456.jpg").
  // Only skip a 6-digit HHMMSS token when immediately preceded by a YYYYMMDD date token.
  for (std::size_t t = 1; t < tokens.size(); ++t) {
    int id = 0;
    if (ParsePositiveInt(tokens[t], &id)) {
      const bool looksLikeDate = isDateToken(tokens[t]);
      const bool looksLikeTimestampTime = isDateToken(tokens[t - 1]) && isTimeToken(tokens[t]);
      if (!looksLikeDate && !looksLikeTimestampTime && knownPointIds.count(id) != 0) return id;
    }
  }

  if (outUnmatchedHint) *outUnmatchedHint = firstHint;
  return std::nullopt;
}

PhotoMatchReport MatchFieldPhotos(const std::vector<PhotoCandidateInput>& inputs,
                                  const std::vector<SurveyPoint>& points,
                                  const PhotoMatchOptions& opts) {
  PhotoMatchReport report;

  std::unordered_set<int> knownIds;
  knownIds.reserve(points.size());
  for (const SurveyPoint& p : points) {
    if (p.id > 0) knownIds.insert(p.id);
  }

  geo::Wgs84GridConverter converter;
  if (opts.wgs84ToLocal) {
    report.crsAvailable = true;
  } else if (!opts.coordinateSystemCode.empty()) {
    std::string crsErr;
    if (converter.Open(opts.coordinateSystemCode, &crsErr)) {
      report.crsAvailable = true;
    } else {
      report.crsError = crsErr;
    }
  }

  const double maxDist = (std::isfinite(opts.maxGpsDistance) && opts.maxGpsDistance > 0.0) ? opts.maxGpsDistance : 25.0;
  const double ambRatio = (std::isfinite(opts.ambiguityRatio) && opts.ambiguityRatio >= 1.0) ? opts.ambiguityRatio : 1.35;
  const double ambDelta = (std::isfinite(opts.ambiguityMinDelta) && opts.ambiguityMinDelta >= 0.0) ? opts.ambiguityMinDelta : 3.0;

  report.entries.reserve(inputs.size());
  for (const PhotoCandidateInput& in : inputs) {
    PhotoMatchEntry entry;
    entry.input = in;

    // 1. Filename match always takes priority.
    int unmatchedHint = 0;
    if (const auto byName = ExtractPointIdFromPhotoFilename(in.fileName, knownIds, &unmatchedHint)) {
      entry.status = PhotoMatchStatus::Matched;
      entry.source = PhotoMatchSource::Filename;
      entry.matchedPointId = *byName;
      entry.matchedDistance = 0.0;
      entry.reason = "Filename matched Pt " + std::to_string(*byName);
      ++report.matchedCount;
      report.entries.push_back(std::move(entry));
      continue;
    }

    // 2. EXIF GPS proximity match (requires active drawing coordinate system).
    if (in.exif.hasGps) {
      if (!report.crsAvailable) {
        entry.status = PhotoMatchStatus::Unmatched;
        report.skippedGpsForMissingCrs = true;
        entry.reason = opts.coordinateSystemCode.empty()
                           ? "EXIF GPS found, but no coordinate system is set on this drawing — set CRS or assign manually"
                           : ("EXIF GPS found, but CRS '" + opts.coordinateSystemCode + "' could not convert GPS: " +
                              report.crsError);
        ++report.unmatchedCount;
        report.entries.push_back(std::move(entry));
        continue;
      }

      double localX = 0.0, localY = 0.0;
      bool projectedOk = false;
      if (opts.wgs84ToLocal) {
        projectedOk = opts.wgs84ToLocal(in.exif.longitudeDeg, in.exif.latitudeDeg, &localX, &localY) &&
                      std::isfinite(localX) && std::isfinite(localY);
      } else {
        const geo::GeoResult grid = converter.ToGrid(in.exif.longitudeDeg, in.exif.latitudeDeg);
        if (grid.ok && std::isfinite(grid.x) && std::isfinite(grid.y)) {
          localX = grid.x - opts.worldOriginX;
          localY = grid.y - opts.worldOriginY;
          projectedOk = true;
        }
      }
      if (!projectedOk) {
        entry.status = PhotoMatchStatus::Unmatched;
        entry.reason = "EXIF GPS coordinate is outside the drawing coordinate system domain";
        ++report.unmatchedCount;
        report.entries.push_back(std::move(entry));
        continue;
      }

      std::vector<PhotoMatchCandidate> allCands;
      allCands.reserve(points.size());
      for (const SurveyPoint& p : points) {
        const double d = std::hypot(p.easting - localX, p.northing - localY);
        if (std::isfinite(d)) allCands.push_back({p.id, d});
      }
      std::sort(allCands.begin(), allCands.end(), [](const PhotoMatchCandidate& a, const PhotoMatchCandidate& b) {
        if (a.distance != b.distance) return a.distance < b.distance;
        return a.pointId < b.pointId;
      });

      const std::size_t keep = std::min<std::size_t>(allCands.size(), 5);
      entry.candidates.assign(allCands.begin(), allCands.begin() + static_cast<std::ptrdiff_t>(keep));

      std::vector<PhotoMatchCandidate> within;
      for (const PhotoMatchCandidate& c : entry.candidates) {
        if (c.distance <= maxDist) within.push_back(c);
      }

      if (within.empty()) {
        entry.status = PhotoMatchStatus::Unmatched;
        if (!entry.candidates.empty()) {
          entry.reason = "Nearest shot is Pt " + std::to_string(entry.candidates[0].pointId) + " (" +
                         FormatDistanceCompact(entry.candidates[0].distance) + " away, outside " +
                         FormatDistanceCompact(maxDist) + " radius)";
        } else {
          entry.reason = "No survey points in drawing";
        }
        ++report.unmatchedCount;
      } else if (within.size() >= 2 &&
                 (within[1].distance <= within[0].distance * ambRatio ||
                  (within[1].distance - within[0].distance) <= ambDelta)) {
        // Attempt temporal tie-break when both photo EXIF DateTimeOriginal and shot timestamps exist.
        bool brokenByTime = false;
        std::int64_t photoSec = 0;
        const double maxDt = (std::isfinite(opts.maxTimestampTieBreakSec) && opts.maxTimestampTieBreakSec > 0.0)
                                 ? opts.maxTimestampTieBreakSec
                                 : 1800.0;
        if (!opts.pointTimestampsIso.empty() && ParseIsoTimestampSeconds(in.exif.dateTimeOriginal, &photoSec)) {
          struct TimedCand {
            PhotoMatchCandidate cand;
            std::int64_t absDt = 0;
          };
          std::vector<TimedCand> timed;
          for (const PhotoMatchCandidate& c : within) {
            const auto tit = opts.pointTimestampsIso.find(c.pointId);
            std::int64_t ptSec = 0;
            if (tit != opts.pointTimestampsIso.end() && ParseIsoTimestampSeconds(tit->second, &ptSec)) {
              timed.push_back({c, std::llabs(photoSec - ptSec)});
            }
          }
          if (timed.size() == within.size()) {
            std::sort(timed.begin(), timed.end(), [](const TimedCand& a, const TimedCand& b) {
              if (a.absDt != b.absDt) return a.absDt < b.absDt;
              return a.cand.distance < b.cand.distance;
            });
            const double bestDt = static_cast<double>(timed[0].absDt);
            const double secondDt = static_cast<double>(timed[1].absDt);
            if (bestDt <= maxDt && secondDt >= bestDt * 2.0 + 30.0) {
              entry.status = PhotoMatchStatus::Matched;
              entry.source = PhotoMatchSource::ExifGps;
              entry.matchedPointId = timed[0].cand.pointId;
              entry.matchedDistance = timed[0].cand.distance;
              entry.reason = "EXIF GPS + timestamp matched Pt " + std::to_string(timed[0].cand.pointId) + " (" +
                             FormatDistanceCompact(timed[0].cand.distance) + " away, " +
                             std::to_string(timed[0].absDt) + "s)";
              ++report.matchedCount;
              brokenByTime = true;
            }
          }
        }
        if (!brokenByTime) {
          entry.status = PhotoMatchStatus::Ambiguous;
          entry.source = PhotoMatchSource::ExifGps;
          entry.matchedPointId = within[0].pointId;
          entry.matchedDistance = within[0].distance;
          entry.reason = "Close GPS tie between Pt " + std::to_string(within[0].pointId) + " (" +
                         FormatDistanceCompact(within[0].distance) + ") and Pt " + std::to_string(within[1].pointId) +
                         " (" + FormatDistanceCompact(within[1].distance) + ")";
          ++report.ambiguousCount;
        }
      } else {
        entry.status = PhotoMatchStatus::Matched;
        entry.source = PhotoMatchSource::ExifGps;
        entry.matchedPointId = within[0].pointId;
        entry.matchedDistance = within[0].distance;
        entry.reason = "EXIF GPS matched Pt " + std::to_string(within[0].pointId) + " (" +
                       FormatDistanceCompact(within[0].distance) + " away)";
        ++report.matchedCount;
      }
      report.entries.push_back(std::move(entry));
      continue;
    }

    // 3. Unmatched (neither filename nor EXIF GPS).
    entry.status = PhotoMatchStatus::Unmatched;
    if (unmatchedHint > 0) {
      entry.reason = "Filename references Pt " + std::to_string(unmatchedHint) +
                     " (not in drawing) and photo has no EXIF GPS";
    } else {
      entry.reason = "No point number in filename and no EXIF GPS data";
    }
    ++report.unmatchedCount;
    report.entries.push_back(std::move(entry));
  }

  return report;
}

std::string ComputePhotoContentHash(const std::uint8_t* data, std::size_t size) {
  std::uint64_t h = 14695981039346656037ull;
  if (data) {
    for (std::size_t i = 0; i < size; ++i) {
      h ^= static_cast<std::uint64_t>(data[i]);
      h *= 1099511628211ull;
    }
  }
  char buf[40];
  std::snprintf(buf, sizeof(buf), "%016llx-%zu", static_cast<unsigned long long>(h), size);
  return std::string(buf);
}

}  // namespace GoSurvey::Survey

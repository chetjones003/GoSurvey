#include <GoSurvey/Survey/FieldUtilityNetwork.hpp>
#include <GoSurvey/Survey/FieldToFinish.hpp>
#include "FieldUtilityNetworkInternal.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace GoSurvey::Survey::f2f {

namespace {

constexpr double kUtilPi = 3.14159265358979323846;

constexpr bool IsUtilSpaceOrEq(char c) noexcept {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '=' || c == ',' || c == ';';
}

constexpr bool IsUtilDigit(char c) noexcept {
  return c >= '0' && c <= '9';
}

std::string FmtUtilNum(double v, int decimals = 2) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.*f", decimals, v);
  return buf;
}

bool ParseUtilDouble(std::string_view tok, double* out) {
  if (tok.empty()) return false;
  std::size_t pos = 0;
  if (tok[pos] == '+' || tok[pos] == '-') ++pos;
  bool anyDigit = false;
  bool seenDot = false;
  while (pos < tok.size()) {
    const char c = tok[pos];
    if (IsUtilDigit(c)) {
      anyDigit = true;
    } else if (c == '.' && !seenDot) {
      seenDot = true;
    } else {
      return false;
    }
    ++pos;
  }
  if (!anyDigit) return false;
  const std::string_view slice = (tok.front() == '+') ? tok.substr(1) : tok;
  double v = 0.0;
  const auto res = std::from_chars(slice.data(), slice.data() + slice.size(), v);
  if (res.ec != std::errc{} || res.ptr != slice.data() + slice.size() || !std::isfinite(v)) return false;
  *out = v;
  return true;
}

bool ParseUtilPositiveInt(std::string_view tok, int* out) {
  if (tok.empty()) return false;
  // Allow optional "PT" / "#" prefix (e.g. "TO PT102" or "TO #102").
  if (tok.size() > 2 && (tok[0] == 'P' || tok[0] == 'p') && (tok[1] == 'T' || tok[1] == 't')) {
    tok.remove_prefix(2);
  } else if (tok.front() == '#') {
    tok.remove_prefix(1);
  }
  if (tok.empty()) return false;
  int v = 0;
  const auto res = std::from_chars(tok.data(), tok.data() + tok.size(), v);
  if (res.ec != std::errc{} || res.ptr != tok.data() + tok.size() || v <= 0) return false;
  *out = v;
  return true;
}

std::string CanonicalCompassDir(std::string_view upper) {
  if (upper == "N" || upper == "NORTH") return "N";
  if (upper == "S" || upper == "SOUTH") return "S";
  if (upper == "E" || upper == "EAST") return "E";
  if (upper == "W" || upper == "WEST") return "W";
  if (upper == "NE" || upper == "NORTHEAST") return "NE";
  if (upper == "NW" || upper == "NORTHWEST") return "NW";
  if (upper == "SE" || upper == "SOUTHEAST") return "SE";
  if (upper == "SW" || upper == "SOUTHWEST") return "SW";
  return {};
}

bool IsKnownPipeMaterial(std::string_view upper) {
  static constexpr std::string_view kMaterials[] = {
      "RCP", "PVC", "CMP", "HDPE", "DIP", "VCP", "CPP", "AC",   "CI",    "DI",
      "PEP", "ABS", "STL", "STEEL", "CONC", "CLAY", "BRICK", "FRP", "SDR35", "SDR26", "C900",
  };
  for (std::string_view m : kMaterials) {
    if (upper == m) return true;
  }
  return false;
}

/// Parses a combined size+material token like "18RCP", "12\"PVC", "24INRCP", "15HDPE".
bool ParseCombinedSizeMaterial(std::string_view upper, double* outSize, std::string* outMaterial) {
  std::size_t numEnd = 0;
  bool seenDot = false;
  while (numEnd < upper.size()) {
    const char c = upper[numEnd];
    if (IsUtilDigit(c)) {
      ++numEnd;
    } else if (c == '.' && !seenDot && numEnd > 0) {
      seenDot = true;
      ++numEnd;
    } else {
      break;
    }
  }
  if (numEnd == 0 || numEnd == upper.size()) return false;
  double sz = 0.0;
  if (!ParseUtilDouble(upper.substr(0, numEnd), &sz) || !(sz > 0.0 && sz <= 240.0)) return false;

  std::string_view rest = upper.substr(numEnd);
  if (!rest.empty() && rest.front() == '"') {
    rest.remove_prefix(1);
  } else if (rest.size() > 2 && rest.substr(0, 2) == "IN") {
    const std::string_view afterIn = rest.substr(2);
    if (IsKnownPipeMaterial(afterIn)) rest = afterIn;
  }
  if (!IsKnownPipeMaterial(rest)) return false;
  *outSize = sz;
  *outMaterial = std::string(rest);
  return true;
}

/// Parses a size token like "18", "18\"", or "18IN".
bool ParseSizeInchesToken(std::string_view upper, double* outSize) {
  if (upper.empty()) return false;
  if (upper.back() == '"') {
    upper.remove_suffix(1);
  } else if (upper.size() > 2 && upper.substr(upper.size() - 2) == "IN") {
    upper.remove_suffix(2);
  }
  double sz = 0.0;
  if (!ParseUtilDouble(upper, &sz) || !(sz > 0.0 && sz <= 240.0)) return false;
  *outSize = sz;
  return true;
}

/// Parses a number with an optional glued compass suffix, e.g. "804.2", "804.2N", "804.2SW".
bool ParseNumberWithOptionalDir(std::string_view upper, double* outVal, std::string* outDir) {
  if (ParseUtilDouble(upper, outVal)) {
    outDir->clear();
    return true;
  }
  for (std::size_t suffixLen : {std::size_t{2}, std::size_t{1}}) {
    if (upper.size() <= suffixLen) continue;
    const std::string dir = CanonicalCompassDir(upper.substr(upper.size() - suffixLen));
    if (dir.empty()) continue;
    if (ParseUtilDouble(upper.substr(0, upper.size() - suffixLen), outVal)) {
      *outDir = dir;
      return true;
    }
  }
  return false;
}

/// Classifies an invert/dip keyword token:
///   INV, INVERT, IE, INV1..INV9, INVN/INVS/INVNE/... -> isInvert = true, isDip = false
///   DIP, DIP1..DIP9, DIPN/DIPS/DIPNE/...             -> isInvert = true, isDip = true
bool ClassifyInvertKeyword(std::string_view upper, bool* isDip, std::string* embeddedDir, int* explicitSlot) {
  *isDip = false;
  embeddedDir->clear();
  *explicitSlot = -1;

  auto parseSuffix = [&](std::string_view suf) -> bool {
    if (suf.empty()) return true;
    const std::string dir = CanonicalCompassDir(suf);
    if (!dir.empty()) {
      *embeddedDir = dir;
      return true;
    }
    int slot = 0;
    if (ParseUtilPositiveInt(suf, &slot) && slot >= 1 && slot <= 20) {
      *explicitSlot = slot;
      return true;
    }
    return false;
  };

  if (upper == "INVERT" || upper == "IE") return true;
  if (upper.size() >= 3 && upper.substr(0, 3) == "INV") {
    return parseSuffix(upper.substr(3));
  }
  if (upper.size() >= 3 && upper.substr(0, 3) == "DIP") {
    // Plain "DIP" by itself with a numeric value following is measure-down; "DIP" as material is handled only after a
    // pipe size token (e.g. "8DIP" or "8 DIP").
    if (parseSuffix(upper.substr(3))) {
      *isDip = true;
      return true;
    }
  }
  return false;
}

bool MatchesNumberedKeyword(std::string_view upper, std::string_view prefix, int* outSlot) {
  *outSlot = -1;
  if (upper == prefix) return true;
  if (upper.size() > prefix.size() && upper.substr(0, prefix.size()) == prefix) {
    int slot = 0;
    if (ParseUtilPositiveInt(upper.substr(prefix.size()), &slot) && slot >= 1 && slot <= 20) {
      *outSlot = slot;
      return true;
    }
  }
  return false;
}

std::string FormatSizeMaterial(double sizeInches, std::string_view material) {
  std::string out;
  if (std::isfinite(sizeInches) && sizeInches > 0.0 && sizeInches <= 240.0) {
    const double rounded = std::round(sizeInches);
    if (std::fabs(sizeInches - rounded) < 1e-6) {
      out = std::to_string(static_cast<int>(rounded)) + "\"";
    } else {
      out = FmtUtilNum(sizeInches, 1) + "\"";
    }
  }
  if (!material.empty()) {
    if (!out.empty()) out.push_back(' ');
    out.append(material);
  }
  return out;
}

}  // namespace

double CompassDirectionAzimuthDeg(std::string_view dir) {
  const std::string c = CanonicalCompassDir(UpperAscii(dir));
  if (c == "N") return 0.0;
  if (c == "NE") return 45.0;
  if (c == "E") return 90.0;
  if (c == "SE") return 135.0;
  if (c == "S") return 180.0;
  if (c == "SW") return 225.0;
  if (c == "W") return 270.0;
  if (c == "NW") return 315.0;
  return -1.0;
}

ParsedUtilityAttributes ParseUtilityStructureAttributes(std::string_view notes, double shotElevation) {
  ParsedUtilityAttributes out;
  out.rimElevation = shotElevation;
  if (notes.empty()) return out;

  // Tokenize on whitespace and '=' / ',' / ';' so both "INV N 804.2" and "INVN=804.2" parse identically.
  std::vector<std::string_view> rawToks;
  std::size_t pos = 0;
  while (pos < notes.size()) {
    while (pos < notes.size() && IsUtilSpaceOrEq(notes[pos])) ++pos;
    if (pos >= notes.size()) break;
    const std::size_t start = pos;
    while (pos < notes.size() && !IsUtilSpaceOrEq(notes[pos])) ++pos;
    rawToks.push_back(notes.substr(start, pos - start));
  }
  if (rawToks.empty()) return out;

  std::vector<std::string> upperToks;
  upperToks.reserve(rawToks.size());
  for (std::string_view t : rawToks) upperToks.push_back(UpperAscii(t));

  // Track slot-index -> inverts vector index and pending explicit-slot attributes so out-of-order
  // DIR1/SIZE1/MAT1 never overwrite another slot or get silently dropped before INV1 appears.
  struct PendingSlotAttr {
    std::string direction;
    double sizeInches = 0.0;
    std::string material;
  };
  std::vector<int> slotByInvertIndex;
  std::map<int, PendingSlotAttr> pendingBySlot;
  auto findExplicitSlotInvert = [&](int slot) -> UtilityInvert* {
    if (slot <= 0) return out.inverts.empty() ? nullptr : &out.inverts.back();
    for (std::size_t idx = 0; idx < slotByInvertIndex.size(); ++idx) {
      if (slotByInvertIndex[idx] == slot) return &out.inverts[idx];
    }
    return nullptr;
  };
  auto applyPendingToInvert = [](UtilityInvert& inv, const PendingSlotAttr& p) {
    if (!p.direction.empty() && inv.direction.empty()) inv.direction = p.direction;
    if (p.sizeInches > 0.0 && inv.sizeInches <= 0.0) inv.sizeInches = p.sizeInches;
    if (!p.material.empty() && inv.material.empty()) inv.material = p.material;
  };

  for (std::size_t i = 0; i < upperToks.size(); ++i) {
    const std::string& u = upperToks[i];

    // RIM <elev>
    if (u == "RIM" && i + 1 < upperToks.size()) {
      double rim = 0.0;
      if (ParseUtilDouble(upperToks[i + 1], &rim)) {
        out.hasExplicitRim = true;
        out.rimElevation = rim;
        out.hasAnyUtilityTag = true;
        ++i;
        continue;
      }
    }

    // NAME / ID <label> (never promotes a non-utility code by itself; only labels a structure shot)
    if ((u == "NAME" || u == "ID" || u == "STRUCT") && i + 1 < rawToks.size()) {
      out.customName = std::string(rawToks[i + 1]);
      ++i;
      continue;
    }

    // TO <pt#>
    if (u == "TO" && i + 1 < upperToks.size()) {
      int targetId = 0;
      if (ParseUtilPositiveInt(upperToks[i + 1], &targetId)) {
        out.hasAnyUtilityTag = true;
        if (std::find(out.explicitTargetPointIds.begin(), out.explicitTargetPointIds.end(), targetId) ==
            out.explicitTargetPointIds.end()) {
          out.explicitTargetPointIds.push_back(targetId);
        }
        if (!out.inverts.empty() && out.inverts.back().targetPointId == 0) {
          out.inverts.back().targetPointId = targetId;
        }
        ++i;
        continue;
      }
    }

    // DIR / DIR1..N <compass>
    int slot = -1;
    if (MatchesNumberedKeyword(u, "DIR", &slot) && i + 1 < upperToks.size()) {
      const std::string dir = CanonicalCompassDir(upperToks[i + 1]);
      if (!dir.empty()) {
        if (slot > 0) {
          if (UtilityInvert* inv = findExplicitSlotInvert(slot)) {
            inv->direction = dir;
          } else {
            pendingBySlot[slot].direction = dir;
          }
          out.hasAnyUtilityTag = true;
        } else if (UtilityInvert* inv = findExplicitSlotInvert(slot)) {
          inv->direction = dir;
          out.hasAnyUtilityTag = true;
        }
        ++i;
        continue;
      }
    }

    // SIZE / SZ / DIA (+ optional slot) <inches>
    if ((MatchesNumberedKeyword(u, "SIZE", &slot) || MatchesNumberedKeyword(u, "SZ", &slot) ||
         MatchesNumberedKeyword(u, "DIA", &slot)) &&
        i + 1 < upperToks.size()) {
      double sz = 0.0;
      if (ParseSizeInchesToken(upperToks[i + 1], &sz)) {
        out.hasAnyUtilityTag = true;
        if (slot > 0) {
          if (UtilityInvert* inv = findExplicitSlotInvert(slot)) {
            inv->sizeInches = sz;
          } else {
            pendingBySlot[slot].sizeInches = sz;
          }
        } else {
          const bool allInvertsUnsized =
              out.inverts.size() > 1 &&
              std::all_of(out.inverts.begin(), out.inverts.end(),
                          [](const UtilityInvert& v) { return v.sizeInches <= 0.0; });
          if (out.inverts.empty() || allInvertsUnsized) {
            out.defaultSizeInches = sz;
          } else if (UtilityInvert* inv = findExplicitSlotInvert(slot)) {
            inv->sizeInches = sz;
          } else {
            out.defaultSizeInches = sz;
          }
        }
        ++i;
        continue;
      }
    }

    // MAT / MATERIAL (+ optional slot) <material>
    if ((MatchesNumberedKeyword(u, "MAT", &slot) || MatchesNumberedKeyword(u, "MATERIAL", &slot)) &&
        i + 1 < upperToks.size()) {
      out.hasAnyUtilityTag = true;
      if (slot > 0) {
        if (UtilityInvert* inv = findExplicitSlotInvert(slot)) {
          inv->material = upperToks[i + 1];
        } else {
          pendingBySlot[slot].material = upperToks[i + 1];
        }
      } else {
        const bool allInvertsUnmatted =
            out.inverts.size() > 1 &&
            std::all_of(out.inverts.begin(), out.inverts.end(),
                        [](const UtilityInvert& v) { return v.material.empty(); });
        if (out.inverts.empty() || allInvertsUnmatted) {
          out.defaultMaterial = upperToks[i + 1];
        } else if (UtilityInvert* inv = findExplicitSlotInvert(slot)) {
          inv->material = upperToks[i + 1];
        } else {
          out.defaultMaterial = upperToks[i + 1];
        }
      }
      ++i;
      continue;
    }

    // INV / DIP
    bool isDip = false;
    std::string embeddedDir;
    int invSlot = -1;
    if (ClassifyInvertKeyword(u, &isDip, &embeddedDir, &invSlot)) {
      std::size_t next = i + 1;
      std::string dir = embeddedDir;
      if (dir.empty() && next < upperToks.size()) {
        const std::string maybeDir = CanonicalCompassDir(upperToks[next]);
        if (!maybeDir.empty()) {
          dir = maybeDir;
          ++next;
        }
      }
      double val = 0.0;
      std::string suffixDir;
      if (next < upperToks.size() && ParseNumberWithOptionalDir(upperToks[next], &val, &suffixDir)) {
        if (dir.empty() && !suffixDir.empty()) dir = suffixDir;
        ++next;
        // Optional trailing compass direction right after elevation (e.g. "INV1 804.2 N").
        if (dir.empty() && next < upperToks.size()) {
          const std::string trailingDir = CanonicalCompassDir(upperToks[next]);
          if (!trailingDir.empty()) {
            dir = trailingDir;
            ++next;
          }
        }
        UtilityInvert inv;
        inv.isMeasureDown = isDip;
        if (isDip) {
          inv.measureDown = val;
        } else {
          inv.elevation = val;
        }
        inv.direction = dir;
        if (invSlot > 0) {
          if (const auto pit = pendingBySlot.find(invSlot); pit != pendingBySlot.end()) {
            applyPendingToInvert(inv, pit->second);
            pendingBySlot.erase(pit);
          }
        }
        out.inverts.push_back(std::move(inv));
        slotByInvertIndex.push_back(invSlot);
        out.hasAnyUtilityTag = true;
        i = next - 1;
        continue;
      }
    }

    // Combined size+material shorthand: e.g. "18RCP", "12PVC", "24\"CMP"
    double combSize = 0.0;
    std::string combMat;
    if (ParseCombinedSizeMaterial(u, &combSize, &combMat)) {
      out.hasAnyUtilityTag = true;
      if (!out.inverts.empty() && out.inverts.back().sizeInches <= 0.0 && out.inverts.back().material.empty()) {
        out.inverts.back().sizeInches = combSize;
        out.inverts.back().material = combMat;
      } else if (out.defaultSizeInches <= 0.0 && out.defaultMaterial.empty()) {
        out.defaultSizeInches = combSize;
        out.defaultMaterial = combMat;
      }
      continue;
    }

    // Split size + material shorthand: e.g. "18 RCP", "12\" PVC"
    double splitSize = 0.0;
    if (i + 1 < upperToks.size() && ParseSizeInchesToken(u, &splitSize) && IsKnownPipeMaterial(upperToks[i + 1])) {
      out.hasAnyUtilityTag = true;
      if (!out.inverts.empty() && out.inverts.back().sizeInches <= 0.0 && out.inverts.back().material.empty()) {
        out.inverts.back().sizeInches = splitSize;
        out.inverts.back().material = upperToks[i + 1];
      } else if (out.defaultSizeInches <= 0.0 && out.defaultMaterial.empty()) {
        out.defaultSizeInches = splitSize;
        out.defaultMaterial = upperToks[i + 1];
      }
      ++i;
      continue;
    }
  }

  // Apply any remaining pending numbered slot attributes ONLY to an un-numbered invert at that 1-based position
  // (never overwrite an invert that carries a different explicit slot number).
  for (const auto& [slotNum, pend] : pendingBySlot) {
    const std::size_t posIdx = static_cast<std::size_t>(slotNum - 1);
    if (posIdx < out.inverts.size() && slotByInvertIndex[posIdx] <= 0) {
      applyPendingToInvert(out.inverts[posIdx], pend);
    }
  }

  // Resolve DIP measure-downs against the final effective rim elevation and inherit structure defaults.
  for (UtilityInvert& inv : out.inverts) {
    if (inv.isMeasureDown) {
      inv.elevation = out.rimElevation - inv.measureDown;
    }
    if (inv.sizeInches <= 0.0 && out.defaultSizeInches > 0.0) inv.sizeInches = out.defaultSizeInches;
    if (inv.material.empty() && !out.defaultMaterial.empty()) inv.material = out.defaultMaterial;
  }

  return out;
}

std::vector<UtilityStructureTableRow> BuildUtilityStructureTableRows(const UtilityNetwork& network, int linearDecimals,
                                                                     std::string_view unitSuffix) {
  std::vector<UtilityStructureTableRow> rows;
  rows.reserve(network.structures.size());
  const int dec = std::clamp(linearDecimals, 0, 4);

  for (const UtilityStructure& s : network.structures) {
    UtilityStructureTableRow row;
    row.structureName = s.name.empty() ? (s.code + "-" + std::to_string(s.pointId)) : s.name;
    row.pointIdText = std::to_string(s.pointId);
    row.rimText = FmtUtilNum(s.rimElevation, dec);
    row.depthText = s.hasDepth ? (FmtUtilNum(s.depth, dec) + std::string(unitSuffix)) : "—";

    // Format inverts list (one per line).
    if (s.inverts.empty()) {
      row.invertsText = "—";
    } else {
      for (std::size_t k = 0; k < s.inverts.size(); ++k) {
        if (k > 0) row.invertsText.push_back('\n');
        const UtilityInvert& inv = s.inverts[k];
        if (!inv.direction.empty()) {
          row.invertsText += inv.direction + ": ";
        } else if (s.inverts.size() > 1) {
          row.invertsText += "#" + std::to_string(k + 1) + ": ";
        }
        row.invertsText += FmtUtilNum(inv.elevation, dec);
        const std::string sm = FormatSizeMaterial(inv.sizeInches, inv.material);
        if (!sm.empty()) row.invertsText += " (" + sm + ")";
      }
    }

    // Format outgoing connected pipes with length & slope.
    std::string pipes;
    for (const UtilityPipe& p : network.pipes) {
      if (p.fromPointId != s.pointId) continue;
      if (!pipes.empty()) pipes.push_back('\n');
      pipes += "\xE2\x86\x92 " + p.toName + ": ";
      const std::string sm = FormatSizeMaterial(p.sizeInches, p.material);
      if (!sm.empty()) pipes += sm + " ";
      pipes += FmtUtilNum(p.length, 1) + std::string(unitSuffix);
      if (p.hasSlope) {
        pipes += " @ " + FmtUtilNum(p.slopePct, 2) + "%";
        if (p.reverseSlope) pipes += " (REV)";
      } else {
        pipes += " (no inv)";
      }
    }
    row.pipesText = pipes.empty() ? "—" : std::move(pipes);
    rows.push_back(std::move(row));
  }

  return rows;
}

std::string UtilitySymbolKey(int pointId, std::string_view code) {
  return "UTILSYM:" + std::to_string(pointId) + ":" + std::string(code);
}

std::string UtilityPipeKey(int fromPointId, int toPointId) {
  return "UTILPIPE:" + std::to_string(fromPointId) + "-" + std::to_string(toPointId);
}

std::string UtilityArrowKey(int fromPointId, int toPointId) {
  return "UTILARROW:" + std::to_string(fromPointId) + "-" + std::to_string(toPointId);
}

std::string UtilityLabelKey(int fromPointId, int toPointId) {
  return "UTILLBL:" + std::to_string(fromPointId) + "-" + std::to_string(toPointId);
}

bool IsUtilityPipeAuxKeyOf(std::string_view key, std::string_view pipeKey) {
  constexpr std::string_view kPipe = "UTILPIPE:";
  constexpr std::string_view kArrow = "UTILARROW:";
  constexpr std::string_view kLabel = "UTILLBL:";
  if (pipeKey.size() <= kPipe.size() || pipeKey.substr(0, kPipe.size()) != kPipe) return false;
  const std::string_view suffix = pipeKey.substr(kPipe.size());
  if (key.size() == kArrow.size() + suffix.size() && key.substr(0, kArrow.size()) == kArrow &&
      key.substr(kArrow.size()) == suffix) {
    return true;
  }
  if (key.size() == kLabel.size() + suffix.size() && key.substr(0, kLabel.size()) == kLabel &&
      key.substr(kLabel.size()) == suffix) {
    return true;
  }
  return false;
}

namespace detail {

namespace {

double AzimuthDeg(double fromX, double fromY, double toX, double toY) {
  double deg = std::atan2(toX - fromX, toY - fromY) * (180.0 / kUtilPi);
  if (deg < 0.0) deg += 360.0;
  return deg;
}

double AzimuthDiffDeg(double a, double b) {
  double d = std::fmod(a - b + 540.0, 360.0) - 180.0;
  return std::fabs(d);
}

std::string DefaultPipeLayerFor(const UtilityStructure& a, const UtilityStructure& b, std::string_view hintLayer,
                                std::string_view hintCode) {
  if (!hintLayer.empty() && hintLayer != "0") return std::string(hintLayer);
  const auto hasPrefix = [](std::string_view s, std::string_view p) {
    return s.size() >= p.size() && s.substr(0, p.size()) == p;
  };
  if (hintCode == "SAN" || hintCode == "SS" || hintCode == "SSMH" || hintCode == "SEWER" ||
      hasPrefix(a.layer, "V-SSWR") || hasPrefix(b.layer, "V-SSWR")) {
    return "V-SSWR-PIPE";
  }
  if (a.code == "CB" || b.code == "CB" || hintCode == "STM" || hintCode == "SD" || hintCode == "STORM" ||
      hasPrefix(a.layer, "V-STRM") || hasPrefix(b.layer, "V-STRM")) {
    return "V-STRM-PIPE";
  }
  return !a.layer.empty() ? a.layer : "V-STRM-PIPE";
}

}  // namespace

bool IsUtilityPipeLineCode(std::string_view upperCode) {
  static constexpr std::string_view kPipeCodes[] = {
      "STM", "SAN", "STORM", "SEWER", "SS", "SD", "PIPE", "CULV", "DRAIN", "STMPIPE", "SANPIPE",
  };
  for (std::string_view c : kPipeCodes) {
    if (upperCode == c) return true;
  }
  return false;
}

UtilityNetwork BuildUtilityNetwork(const std::vector<UtilityShotInput>& structureShots,
                                   const std::vector<GeneratedString>& allStrings,
                                   const std::vector<ManualUtilityPipeLink>& manualPipeLinks,
                                   std::vector<char>* outConsumedStringIndices) {
  UtilityNetwork net;
  if (outConsumedStringIndices) outConsumedStringIndices->assign(allStrings.size(), 0);
  if (structureShots.empty()) return net;

  // Deduplicate structures by pointId (preserving ascending pointId order).
  std::unordered_map<int, std::size_t> structIdxById;
  std::unordered_map<int, const UtilityShotInput*> shotById;
  net.structures.reserve(structureShots.size());

  for (const UtilityShotInput& in : structureShots) {
    if (in.pointId <= 0 || structIdxById.count(in.pointId) != 0) continue;
    UtilityStructure s;
    s.pointId = in.pointId;
    s.code = in.code;
    s.stringNumber = in.stringNumber;
    s.name = in.attrs.customName.empty() ? (in.code + "-" + std::to_string(in.pointId)) : in.attrs.customName;
    s.layer = in.layer.empty() ? "0" : in.layer;
    s.color = in.color.empty() ? "ByLayer" : in.color;
    s.blockName = in.blockName;
    s.x = in.x;
    s.y = in.y;
    s.rimElevation = in.attrs.rimElevation;
    s.hasExplicitRim = in.attrs.hasExplicitRim;
    s.inverts = in.attrs.inverts;

    // Structure depth = rim minus lowest invert (only when at least one invert lies at/below rim).
    bool foundValid = false;
    double lowestInv = 0.0;
    for (const UtilityInvert& inv : s.inverts) {
      if (inv.elevation <= s.rimElevation + 1e-6) {
        if (!foundValid || inv.elevation < lowestInv) {
          lowestInv = inv.elevation;
          foundValid = true;
        }
      }
    }
    if (foundValid) {
      s.hasDepth = true;
      s.depth = std::max(0.0, s.rimElevation - lowestInv);
    }

    structIdxById.emplace(s.pointId, net.structures.size());
    shotById.emplace(s.pointId, &in);
    net.structures.push_back(std::move(s));
  }

  // Track which inverts have already been claimed by a pipe so directionless multi-invert manholes distribute cleanly.
  std::vector<std::vector<char>> invertUsed(net.structures.size());
  for (std::size_t i = 0; i < net.structures.size(); ++i) {
    invertUsed[i].assign(net.structures[i].inverts.size(), 0);
  }

  std::set<std::pair<int, int>> seenPairs;

  auto pickInvert = [&](std::size_t sIdx, int otherPointId, double azToOther, bool isStartEnd,
                        double* outElev, double* outSize, std::string* outMat) -> bool {
    const UtilityStructure& s = net.structures[sIdx];
    if (s.inverts.empty()) return false;

    std::size_t chosen = s.inverts.size();
    const auto reservedForOther = [&](std::size_t k) {
      return s.inverts[k].targetPointId > 0 && s.inverts[k].targetPointId != otherPointId;
    };

    // 1. Exact TO <otherPointId> match on an invert.
    for (std::size_t k = 0; k < s.inverts.size(); ++k) {
      if (s.inverts[k].targetPointId == otherPointId) {
        chosen = k;
        break;
      }
    }

    // 2. Best compass-direction match within 67.5 deg of pipe azimuth (preferring unused inverts on near ties).
    if (chosen == s.inverts.size()) {
      double bestScore = 1e9;
      for (std::size_t k = 0; k < s.inverts.size(); ++k) {
        if (reservedForOther(k)) continue;
        const double invAz = CompassDirectionAzimuthDeg(s.inverts[k].direction);
        if (invAz < 0.0) continue;
        const double diff = AzimuthDiffDeg(invAz, azToOther);
        if (diff > 67.5) continue;
        const double score = diff + (invertUsed[sIdx][k] ? 5.0 : 0.0);
        if (score < bestScore) {
          bestScore = score;
          chosen = k;
        }
      }
    }

    // 3. Fallback to directionless inverts (preferring unused: lowest for outgoing start, highest for incoming end).
    if (chosen == s.inverts.size()) {
      for (int pass = 0; pass < 2 && chosen == s.inverts.size(); ++pass) {
        const bool requireUnused = (pass == 0);
        for (std::size_t k = 0; k < s.inverts.size(); ++k) {
          if (reservedForOther(k)) continue;
          if (!s.inverts[k].direction.empty() && s.inverts.size() > 1) continue;
          if (requireUnused && invertUsed[sIdx][k]) continue;
          if (chosen == s.inverts.size() ||
              (isStartEnd ? (s.inverts[k].elevation < s.inverts[chosen].elevation)
                          : (s.inverts[k].elevation > s.inverts[chosen].elevation))) {
            chosen = k;
          }
        }
      }
    }

    // 4. Sole-invert fallback when a structure has only 1 invert even if its compass label was slightly off.
    if (chosen == s.inverts.size() && s.inverts.size() == 1 && !reservedForOther(0)) {
      chosen = 0;
    }

    if (chosen >= s.inverts.size()) return false;
    invertUsed[sIdx][chosen] = 1;
    const UtilityInvert& inv = s.inverts[chosen];
    *outElev = inv.elevation;
    if (*outSize <= 0.0 && inv.sizeInches > 0.0) *outSize = inv.sizeInches;
    if (outMat->empty() && !inv.material.empty()) *outMat = inv.material;
    return true;
  };

  auto addPipe = [&](int fromId, int toId, double sizeOverride, std::string_view matOverride,
                     std::string_view hintLayer, std::string_view hintColor, std::string_view hintCode,
                     bool manualLink) -> bool {
    if (fromId <= 0 || toId <= 0 || fromId == toId) return false;
    const auto itA = structIdxById.find(fromId);
    const auto itB = structIdxById.find(toId);
    if (itA == structIdxById.end() || itB == structIdxById.end()) return false;
    const std::pair<int, int> pairKey{std::min(fromId, toId), std::max(fromId, toId)};
    if (!seenPairs.insert(pairKey).second) return false;

    const std::size_t idxA = itA->second;
    const std::size_t idxB = itB->second;
    const UtilityStructure& a = net.structures[idxA];
    const UtilityStructure& b = net.structures[idxB];

    UtilityPipe pipe;
    pipe.pipeKey = UtilityPipeKey(fromId, toId);
    pipe.fromPointId = fromId;
    pipe.toPointId = toId;
    pipe.fromName = a.name;
    pipe.toName = b.name;
    pipe.layer = DefaultPipeLayerFor(a, b, hintLayer, hintCode);
    pipe.color = (!hintColor.empty() && hintColor != "ByLayer") ? std::string(hintColor) : a.color;
    pipe.fromX = a.x;
    pipe.fromY = a.y;
    pipe.toX = b.x;
    pipe.toY = b.y;
    pipe.length = std::hypot(b.x - a.x, b.y - a.y);
    pipe.manualLink = manualLink;
    pipe.sizeInches = (std::isfinite(sizeOverride) && sizeOverride > 0.0 && sizeOverride <= 240.0) ? sizeOverride : 0.0;
    pipe.material = std::string(matOverride);

    const double azAB = AzimuthDeg(a.x, a.y, b.x, b.y);
    const double azBA = std::fmod(azAB + 180.0, 360.0);

    pipe.hasStartInvert = pickInvert(idxA, toId, azAB, /*isStartEnd=*/true, &pipe.startInvert, &pipe.sizeInches,
                                     &pipe.material);
    if (!pipe.hasStartInvert) pipe.startInvert = a.rimElevation;
    pipe.hasEndInvert = pickInvert(idxB, fromId, azBA, /*isStartEnd=*/false, &pipe.endInvert, &pipe.sizeInches,
                                   &pipe.material);
    if (!pipe.hasEndInvert) pipe.endInvert = b.rimElevation;

    // Fallback to structure default size/material if still unset.
    if (const auto sIt = shotById.find(fromId); sIt != shotById.end() && sIt->second) {
      if (pipe.sizeInches <= 0.0 && sIt->second->attrs.defaultSizeInches > 0.0) {
        pipe.sizeInches = sIt->second->attrs.defaultSizeInches;
      }
      if (pipe.material.empty() && !sIt->second->attrs.defaultMaterial.empty()) {
        pipe.material = sIt->second->attrs.defaultMaterial;
      }
    }
    if (const auto sIt = shotById.find(toId); sIt != shotById.end() && sIt->second) {
      if (pipe.sizeInches <= 0.0 && sIt->second->attrs.defaultSizeInches > 0.0) {
        pipe.sizeInches = sIt->second->attrs.defaultSizeInches;
      }
      if (pipe.material.empty() && !sIt->second->attrs.defaultMaterial.empty()) {
        pipe.material = sIt->second->attrs.defaultMaterial;
      }
    }

    if (pipe.hasStartInvert && pipe.hasEndInvert && pipe.length > 1e-6) {
      const double drop = pipe.startInvert - pipe.endInvert;
      pipe.slopePct = (drop / pipe.length) * 100.0;
      pipe.hasSlope = true;
      if (drop < -1e-6) {
        pipe.reverseSlope = true;
      } else if (std::fabs(drop) <= 1e-6) {
        pipe.flatSlope = true;
      }
    }

    net.pipes.push_back(std::move(pipe));
    return true;
  };

  // Priority 1: User-picked manual pipe links (F2FCONNECTPIPE).
  for (const ManualUtilityPipeLink& link : manualPipeLinks) {
    addPipe(link.fromPointId, link.toPointId, link.sizeInches, link.material, "", "", "", /*manualLink=*/true);
  }

  // Priority 2: Explicit "TO <pt#>" attributes on structure shots.
  for (const UtilityShotInput& in : structureShots) {
    for (int targetId : in.attrs.explicitTargetPointIds) {
      addPipe(in.pointId, targetId, 0.0, "", "", "", "", /*manualLink=*/false);
    }
  }

  // Priority 3: Utility line strings (e.g. "MH / STM1" -> "CB / STM1").
  for (std::size_t si = 0; si < allStrings.size(); ++si) {
    const GeneratedString& gs = allStrings[si];
    if (!IsUtilityPipeLineCode(gs.code) || gs.vertexCount() < 2) continue;
    bool allConnectedAsPipes = true;
    const std::size_t segCount = gs.closed ? gs.vertexCount() : (gs.vertexCount() - 1);
    for (std::size_t k = 0; k < segCount; ++k) {
      const int idA = gs.pointIds[k];
      const int idB = gs.pointIds[(k + 1) % gs.vertexCount()];
      if (structIdxById.count(idA) == 0 || structIdxById.count(idB) == 0) {
        allConnectedAsPipes = false;
        continue;
      }
      addPipe(idA, idB, 0.0, "", gs.layer, gs.color, gs.code, /*manualLink=*/false);
    }
    if (allConnectedAsPipes && outConsumedStringIndices) {
      (*outConsumedStringIndices)[si] = 1;
    }
  }

  // Priority 4: Numbered structure runs (e.g. "MH1" -> "MH1" -> "MH1", respecting BEG/END/CLO).
  std::unordered_map<std::string, int> activeLastId;
  std::unordered_map<std::string, int> activeFirstId;
  for (const UtilityShotInput& in : structureShots) {
    if (in.stringNumber.empty()) continue;
    const std::string runKey = in.code + ":" + in.stringNumber;
    if (in.explicitBegin || activeLastId.count(runKey) == 0) {
      activeFirstId[runKey] = in.pointId;
      activeLastId[runKey] = in.pointId;
    } else {
      addPipe(activeLastId[runKey], in.pointId, 0.0, "", "", "", "", /*manualLink=*/false);
      activeLastId[runKey] = in.pointId;
    }
    if (in.explicitClose) {
      if (activeFirstId[runKey] != in.pointId) {
        addPipe(in.pointId, activeFirstId[runKey], 0.0, "", "", "", "", /*manualLink=*/false);
      }
      activeLastId.erase(runKey);
      activeFirstId.erase(runKey);
    } else if (in.explicitEnd) {
      activeLastId.erase(runKey);
      activeFirstId.erase(runKey);
    }
  }

  return net;
}

}  // namespace detail

}  // namespace GoSurvey::Survey::f2f

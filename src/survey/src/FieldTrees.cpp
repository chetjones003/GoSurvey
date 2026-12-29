#include <GoSurvey/Survey/FieldTrees.hpp>
#include <GoSurvey/Survey/FieldToFinish.hpp>
#include "FieldTreesInternal.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace GoSurvey::Survey::f2f {

namespace {

constexpr double kTreeMaxDbh = 600.0;       // Max single-stem DBH (inches or cm)
constexpr double kTreeMaxCanopy = 5000.0;   // Max canopy radius in drawing units
constexpr double kTreeMaxRatio = 20.0;      // Max canopy-radius-to-DBH multiplier

constexpr bool IsTreeSep(char c) noexcept {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == ',' || c == ';';
}

constexpr bool IsTreeDigit(char c) noexcept {
  return c >= '0' && c <= '9';
}

std::string FmtTreeNum(double v, int decimals = 1) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.*f", decimals, v);
  return buf;
}

std::string FormatCompactDia(double d) {
  if (!std::isfinite(d) || d <= 0.0 || d > kTreeMaxDbh * 10.0) return {};
  const double r = std::round(d);
  if (std::fabs(d - r) < 1e-6) {
    return std::to_string(static_cast<int>(r));
  }
  return FmtTreeNum(d, 1);
}

bool ParseTreePositiveDouble(std::string_view tok, double maxVal, double* out) {
  if (tok.empty()) return false;
  if (tok.front() == '+') tok.remove_prefix(1);
  if (tok.empty() || tok.front() == '-') return false;
  bool anyDigit = false;
  bool seenDot = false;
  for (char c : tok) {
    if (IsTreeDigit(c)) {
      anyDigit = true;
    } else if (c == '.' && !seenDot) {
      seenDot = true;
    } else {
      return false;
    }
  }
  if (!anyDigit) return false;
  double v = 0.0;
  const auto res = std::from_chars(tok.data(), tok.data() + tok.size(), v);
  if (res.ec != std::errc{} || res.ptr != tok.data() + tok.size() || !std::isfinite(v) || v <= 0.0 || v > maxVal) {
    return false;
  }
  *out = v;
  return true;
}

/// Strips optional length suffix (', FT, M) from a canopy radius value token.
bool ParseCanopyRadiusValue(std::string_view upper, double* outRadius) {
  if (upper.empty()) return false;
  if (upper.back() == '\'') {
    upper.remove_suffix(1);
  } else if (upper.size() > 2 && upper.substr(upper.size() - 2) == "FT") {
    upper.remove_suffix(2);
  } else if (upper.size() > 1 && upper.back() == 'M' && upper.size() >= 2 && IsTreeDigit(upper[upper.size() - 2])) {
    upper.remove_suffix(1);
  }
  return ParseTreePositiveDouble(upper, kTreeMaxCanopy, outRadius);
}

/// Parses a single trunk diameter piece like "18", "18\"", "18IN", "45CM".
/// Sets \p outUnit to 1 for explicit cm, -1 for explicit inches, 0 for bare number.
bool ParseSingleStemPiece(std::string_view upper, double* outDia, int* outUnit) {
  *outUnit = 0;
  if (upper.empty()) return false;
  if (upper.back() == '"') {
    upper.remove_suffix(1);
    *outUnit = -1;
  } else if (upper.size() > 2 && upper.substr(upper.size() - 2) == "IN") {
    upper.remove_suffix(2);
    *outUnit = -1;
  } else if (upper.size() > 2 && upper.substr(upper.size() - 2) == "CM") {
    upper.remove_suffix(2);
    *outUnit = 1;
  }
  return ParseTreePositiveDouble(upper, kTreeMaxDbh, outDia);
}

/// Parses a single or multi-trunk diameter token: "18", "18\"", "45CM", "12+10+8", "12\"+10\"", "12/10/8".
bool ParseTrunkDiameterToken(std::string_view upper, bool defaultMetric, std::vector<double>* outTrunks,
                             bool* outIsMetricCm) {
  if (upper.empty()) return false;
  std::vector<double> stems;
  std::vector<int> partUnits;  // 1 = cm, -1 = inches, 0 = bare/default
  bool hasIn = false;
  bool hasCm = false;

  std::size_t start = 0;
  while (start < upper.size()) {
    std::size_t sep = upper.find_first_of("+/", start);
    const std::string_view part =
        (sep == std::string_view::npos) ? upper.substr(start) : upper.substr(start, sep - start);
    double dia = 0.0;
    int partUnit = 0;
    if (!ParseSingleStemPiece(part, &dia, &partUnit)) return false;
    stems.push_back(dia);
    partUnits.push_back(partUnit);
    if (partUnit < 0) hasIn = true;
    else if (partUnit > 0) hasCm = true;
    if (sep == std::string_view::npos) break;
    start = sep + 1;
    if (start >= upper.size()) return false;  // Reject trailing '+' or '/'
  }
  if (stems.empty()) return false;

  const bool mixedExplicit = hasIn && hasCm;
  const bool targetMetric = mixedExplicit ? defaultMetric : (hasCm ? true : (hasIn ? false : defaultMetric));
  if (mixedExplicit) {
    for (std::size_t i = 0; i < stems.size(); ++i) {
      const bool srcMetric = (partUnits[i] != 0) ? (partUnits[i] > 0) : defaultMetric;
      if (srcMetric && !targetMetric) stems[i] /= 2.54;
      else if (!srcMetric && targetMetric) stems[i] *= 2.54;
      if (!std::isfinite(stems[i]) || stems[i] <= 0.0 || stems[i] > kTreeMaxDbh) return false;
    }
  }

  *outTrunks = std::move(stems);
  *outIsMetricCm = targetMetric;
  return true;
}

/// Parses compact glued canopy tokens: "D20", "DRIP20", "CAN20", "C20", "CR20".
bool ParseGluedCanopyToken(std::string_view upper, double* outRadius) {
  static constexpr std::string_view kPrefixes[] = {"DRIPLINE", "CANOPY", "CROWN", "DRIP", "CAN", "CR", "D", "C"};
  for (std::string_view p : kPrefixes) {
    if (upper.size() > p.size() && upper.substr(0, p.size()) == p && IsTreeDigit(upper[p.size()])) {
      if (ParseCanopyRadiusValue(upper.substr(p.size()), outRadius)) return true;
    }
  }
  return false;
}

bool IsCanopyKeyword(std::string_view upper) {
  return upper == "DRIP" || upper == "DRIPLINE" || upper == "CAN" || upper == "CANOPY" || upper == "CROWN" ||
         upper == "CR" || upper == "RAD";
}

bool IsDbhKeyword(std::string_view upper) {
  return upper == "DBH" || upper == "DIA" || upper == "DIAM" || upper == "SIZE" || upper == "TRUNK";
}

std::string MatchConditionKeyword(std::string_view upper) {
  if (upper == "GOOD" || upper == "GD") return "Good";
  if (upper == "FAIR") return "Fair";
  if (upper == "POOR") return "Poor";
  if (upper == "DEAD" || upper == "SNAG") return "Dead";
  if (upper == "DYING" || upper == "DECLINING") return "Declining";
  if (upper == "PROTECTED" || upper == "PROT") return "Protected";
  if (upper == "HERITAGE" || upper == "HER") return "Heritage";
  if (upper == "REMOVE" || upper == "REM") return "Remove";
  return {};
}

std::string TitleCaseWord(std::string_view raw) {
  std::string out(raw);
  bool newWord = true;
  for (char& c : out) {
    const unsigned char uc = static_cast<unsigned char>(c);
    if (std::isalpha(uc)) {
      c = newWord ? static_cast<char>(std::toupper(uc)) : static_cast<char>(std::tolower(uc));
      newWord = false;
    } else {
      newWord = (c == ' ' || c == '-' || c == '/');
    }
  }
  return out;
}

const TreeSpeciesEntry* LookupSpecies(std::string_view text, const std::vector<TreeSpeciesEntry>& table) {
  for (const TreeSpeciesEntry& e : table) {
    if (CodeEqualsIgnoreCase(e.code, text) || CodeEqualsIgnoreCase(e.fullName, text)) {
      return &e;
    }
  }
  return nullptr;
}

}  // namespace

std::vector<TreeSpeciesEntry> DefaultTreeSpecies() {
  return {
      // Deciduous
      {"OAK", "Oak", false},
      {"LO", "Live Oak", false},
      {"WO", "White Oak", false},
      {"RO", "Red Oak", false},
      {"PO", "Post Oak", false},
      {"BO", "Bur Oak", false},
      {"SO", "Shumard Oak", false},
      {"MAP", "Maple", false},
      {"MP", "Maple", false},
      {"PEC", "Pecan", false},
      {"PC", "Pecan", false},
      {"ELM", "Elm", false},
      {"EL", "Elm", false},
      {"ASH", "Ash", false},
      {"BIR", "Birch", false},
      {"SYC", "Sycamore", false},
      {"WAL", "Walnut", false},
      {"WIL", "Willow", false},
      {"WL", "Willow", false},
      {"MAG", "Magnolia", false},
      {"HACK", "Hackberry", false},
      {"SG", "Sweetgum", false},
      {"GUM", "Sweetgum", false},
      {"CM", "Crape Myrtle", false},
      {"PALM", "Palm", false},
      {"CTW", "Cottonwood", false},
      {"MESQ", "Mesquite", false},
      {"CH", "Cherry", false},
      {"HICK", "Hickory", false},
      {"DOG", "Dogwood", false},
      // Conifers / evergreens
      {"PN", "Pine", true},
      {"PINE", "Pine", true},
      {"PON", "Ponderosa Pine", true},
      {"LOB", "Loblolly Pine", true},
      {"SYP", "Southern Yellow Pine", true},
      {"CD", "Cedar", true},
      {"CED", "Cedar", true},
      {"CY", "Cypress", true},
      {"CYP", "Cypress", true},
      {"SPR", "Spruce", true},
      {"FIR", "Fir", true},
      {"HEM", "Hemlock", true},
      {"JUN", "Juniper", true},
      {"RW", "Redwood", true},
  };
}

ParsedTreeAttributes ParseTreeAttributes(std::string_view notes, const std::vector<TreeSpeciesEntry>& speciesTable,
                                         bool defaultMetric) {
  ParsedTreeAttributes out;
  out.isMetricCm = defaultMetric;
  if (notes.empty()) return out;

  std::vector<std::string_view> rawToks;
  std::size_t pos = 0;
  while (pos < notes.size()) {
    while (pos < notes.size() && IsTreeSep(notes[pos])) ++pos;
    if (pos >= notes.size()) break;
    const std::size_t start = pos;
    while (pos < notes.size() && !IsTreeSep(notes[pos])) ++pos;
    rawToks.push_back(notes.substr(start, pos - start));
  }
  if (rawToks.empty()) return out;

  std::vector<std::string> upperToks;
  upperToks.reserve(rawToks.size());
  for (std::string_view t : rawToks) upperToks.push_back(UpperAscii(t));

  std::vector<std::string_view> speciesTokens;

  for (std::size_t i = 0; i < upperToks.size(); ++i) {
    const std::string& u = upperToks[i];

    // Explicit DBH keyword: "DBH 18", "DBH 12+10"
    if (IsDbhKeyword(u) && i + 1 < upperToks.size()) {
      std::vector<double> stems;
      bool metricCm = defaultMetric;
      if (ParseTrunkDiameterToken(upperToks[i + 1], defaultMetric, &stems, &metricCm)) {
        out.trunks = std::move(stems);
        out.isMetricCm = metricCm;
        out.hasDbh = true;
        ++i;
        continue;
      }
    }

    // Explicit canopy/dripline keyword: "DRIP 20", "CAN 18", "CANOPY 25'"
    if (IsCanopyKeyword(u) && i + 1 < upperToks.size()) {
      double rad = 0.0;
      if (ParseCanopyRadiusValue(upperToks[i + 1], &rad)) {
        out.canopyRadius = rad;
        out.hasExplicitCanopy = true;
        ++i;
        continue;
      }
    }

    // Compact glued canopy token: "D20", "DRIP20", "CAN20", "C20"
    double gluedRad = 0.0;
    if (!out.hasExplicitCanopy && ParseGluedCanopyToken(u, &gluedRad)) {
      out.canopyRadius = gluedRad;
      out.hasExplicitCanopy = true;
      continue;
    }

    // A height, as POINTCLOUDPOLE writes it: "HT25.1". It stays in the description, and is no part of the species.
    double height = 0.0;
    if (u.rfind("HT", 0) == 0 && ParseTreePositiveDouble(std::string_view(u).substr(2), kTreeMaxCanopy, &height)) continue;

    // Explicit condition keyword: "COND GOOD", "CONDITION DEAD"
    if ((u == "COND" || u == "CONDITION") && i + 1 < rawToks.size()) {
      const std::string matched = MatchConditionKeyword(upperToks[i + 1]);
      out.condition = matched.empty() ? TitleCaseWord(rawToks[i + 1]) : matched;
      ++i;
      continue;
    }

    // Standalone condition tag: "GOOD", "FAIR", "POOR", "DEAD", "SNAG", "PROTECTED", "HERITAGE"
    if (out.condition.empty()) {
      const std::string cond = MatchConditionKeyword(u);
      if (!cond.empty()) {
        out.condition = cond;
        continue;
      }
    }

    // Bare or suffixed trunk diameter / multi-trunk token: "18", "18\"", "45CM", "12+10+8", "12/10"
    if (!out.hasDbh) {
      std::vector<double> stems;
      bool metricCm = defaultMetric;
      if (ParseTrunkDiameterToken(u, defaultMetric, &stems, &metricCm)) {
        // Optional trailing unit word: "18 IN" or "45 CM"
        if (i + 1 < upperToks.size()) {
          if (upperToks[i + 1] == "CM") {
            metricCm = true;
            ++i;
          } else if (upperToks[i + 1] == "IN" || upperToks[i + 1] == "INCHES") {
            metricCm = false;
            ++i;
          }
        }
        out.trunks = std::move(stems);
        out.isMetricCm = metricCm;
        out.hasDbh = true;
        continue;
      }
    }

    // Everything else contributes to the species name (order-independent).
    speciesTokens.push_back(rawToks[i]);
  }

  // Compute ISA equivalent DBH: sqrt(sum d_i^2) for multi-trunk, or trunks[0] for single trunk.
  if (out.hasDbh && !out.trunks.empty()) {
    if (out.trunks.size() == 1) {
      out.effectiveDbh = out.trunks[0];
    } else {
      double sumSq = 0.0;
      for (double d : out.trunks) sumSq += d * d;
      out.effectiveDbh = std::sqrt(sumSq);
    }
  }

  // Resolve species against the user-editable table (or built-in defaults if empty); unknown passes through unchanged.
  if (!speciesTokens.empty()) {
    std::string joined;
    for (std::size_t k = 0; k < speciesTokens.size(); ++k) {
      if (k > 0) joined.push_back(' ');
      joined.append(speciesTokens[k]);
    }
    const std::vector<TreeSpeciesEntry> fallback = speciesTable.empty() ? DefaultTreeSpecies() : std::vector<TreeSpeciesEntry>{};
    const std::vector<TreeSpeciesEntry>& table = speciesTable.empty() ? fallback : speciesTable;

    if (const TreeSpeciesEntry* exact = LookupSpecies(joined, table)) {
      out.speciesCode = UpperAscii(exact->code);
      out.speciesName = exact->fullName;
      out.conifer = exact->conifer;
    } else if (speciesTokens.size() > 1) {
      if (const TreeSpeciesEntry* head = LookupSpecies(speciesTokens[0], table)) {
        out.speciesCode = UpperAscii(head->code);
        out.speciesName = head->fullName;
        for (std::size_t k = 1; k < speciesTokens.size(); ++k) {
          out.speciesName.push_back(' ');
          out.speciesName.append(speciesTokens[k]);
        }
        out.conifer = head->conifer;
      } else {
        out.speciesName = joined;
      }
    } else {
      out.speciesName = joined;
    }
  }

  return out;
}

std::string FormatTreeDbhText(const GeneratedTree& tree, bool includeEquivalent) {
  if (!tree.hasDbh || tree.trunks.empty()) return {};
  const char* unit = tree.isMetricCm ? " cm" : "\"";
  std::string out;
  if (tree.trunks.size() == 1) {
    out = FormatCompactDia(tree.trunks[0]) + unit;
    return out;
  }
  for (std::size_t i = 0; i < tree.trunks.size(); ++i) {
    if (i > 0) out.push_back('+');
    out += FormatCompactDia(tree.trunks[i]);
    if (!tree.isMetricCm) out.push_back('"');
  }
  if (tree.isMetricCm) out += " cm";
  if (includeEquivalent && tree.effectiveDbh > 0.0) {
    out += " (" + FmtTreeNum(tree.effectiveDbh, 1) + unit + " eq)";
  }
  return out;
}

std::vector<TreeTableRow> BuildTreeTableRows(const std::vector<GeneratedTree>& trees, int linearDecimals,
                                             std::string_view unitSuffix) {
  std::vector<TreeTableRow> rows;
  rows.reserve(trees.size());
  const int dec = std::clamp(linearDecimals, 0, 3);

  for (const GeneratedTree& t : trees) {
    TreeTableRow row;
    row.pointIdText = std::to_string(t.pointId);
    row.speciesText = t.speciesName.empty() ? "Tree" : t.speciesName;
    row.dbhText = t.hasDbh ? FormatTreeDbhText(t, /*includeEquivalent=*/true) : "—";
    if (t.hasCanopy && t.canopyRadius > 1e-6) {
      row.canopyText = FmtTreeNum(t.canopyRadius, dec) + std::string(unitSuffix) + " rad";
    } else {
      row.canopyText = "—";
    }
    row.conditionText = t.condition.empty() ? "—" : t.condition;
    rows.push_back(std::move(row));
  }
  return rows;
}

std::string TreeSymbolKey(int pointId, std::string_view code) {
  return "TREESYM:" + std::to_string(pointId) + ":" + std::string(code);
}

std::string TreeCanopyKey(int pointId, std::string_view code) {
  return "TREECAN:" + std::to_string(pointId) + ":" + std::string(code);
}

std::string TreeLabelKey(int pointId, std::string_view code) {
  return "TREELBL:" + std::to_string(pointId) + ":" + std::string(code);
}

bool IsTreeAuxKeyOf(std::string_view key, std::string_view symbolKey) {
  constexpr std::string_view kTreeSym = "TREESYM:";
  constexpr std::string_view kSym = "SYM:";
  constexpr std::string_view kCan = "TREECAN:";
  constexpr std::string_view kLbl = "TREELBL:";

  std::string_view suffix;
  if (symbolKey.size() > kTreeSym.size() && symbolKey.substr(0, kTreeSym.size()) == kTreeSym) {
    suffix = symbolKey.substr(kTreeSym.size());
  } else if (symbolKey.size() > kSym.size() && symbolKey.substr(0, kSym.size()) == kSym) {
    suffix = symbolKey.substr(kSym.size());
  } else {
    return false;
  }
  if (key.size() == kCan.size() + suffix.size() && key.substr(0, kCan.size()) == kCan &&
      key.substr(kCan.size()) == suffix) {
    return true;
  }
  if (key.size() == kLbl.size() + suffix.size() && key.substr(0, kLbl.size()) == kLbl &&
      key.substr(kLbl.size()) == suffix) {
    return true;
  }
  return false;
}

namespace detail {

GeneratedTree BuildGeneratedTree(const TreeShotInput& in, double canopyRatio, const TreeOptions& options) {
  GeneratedTree t;
  t.pointId = in.pointId;
  t.code = in.code;
  t.layer = in.layer.empty() ? "0" : in.layer;
  t.color = in.color.empty() ? "ByLayer" : in.color;
  t.blockName = in.blockName;
  t.blockScale = (std::isfinite(in.blockScale) && in.blockScale > 0.0) ? in.blockScale : 1.0;
  t.x = in.x;
  t.y = in.y;
  t.z = in.connect3d ? in.z : 0.0;
  t.connect3d = in.connect3d;
  t.trunks = in.attrs.trunks;
  t.effectiveDbh = in.attrs.effectiveDbh;
  t.hasDbh = in.attrs.hasDbh;
  t.isMetricCm = in.attrs.isMetricCm;
  t.speciesCode = in.attrs.speciesCode;
  t.speciesName = in.attrs.speciesName;
  t.conifer = in.attrs.conifer;
  t.condition = in.attrs.condition;

  const double mpu = (std::isfinite(options.metersPerUnit) && options.metersPerUnit > 1e-9) ? options.metersPerUnit : 0.3048;
  const double ratio = (std::isfinite(canopyRatio) && canopyRatio >= 0.0 && canopyRatio <= kTreeMaxRatio) ? canopyRatio : 1.0;

  // Compute physical trunk diameter in drawing units (for true-to-scale auto symbols and ratio-based canopies).
  double trunkDiaDrawing = 0.0;
  if (t.hasDbh && t.effectiveDbh > 0.0) {
    const double trunkMeters = t.isMetricCm ? (t.effectiveDbh * 0.01) : (t.effectiveDbh * 0.0254);
    trunkDiaDrawing = trunkMeters / mpu;
  }

  // Symbol scale:
  //   - Custom blockName: proportional to DBH normalized at 12" (or 30 cm) * blockScale (so 12" = 1.0x, 24" = 2.0x).
  //   - Auto F2F_TREE / F2F_TREE_CONIFER (unit trunk diameter = 1.0 in block coords): scaled to exact trunkDiaDrawing
  //     (falling back to 1.0 ft equivalent when no DBH was recorded).
  if (!t.blockName.empty()) {
    const double dbhFactor = t.hasDbh ? (t.isMetricCm ? (t.effectiveDbh / 30.0) : (t.effectiveDbh / 12.0)) : 1.0;
    t.symbolScale = std::clamp(dbhFactor * t.blockScale, 0.1, 100.0);
  } else {
    const double baseTrunk = (trunkDiaDrawing > 1e-6) ? trunkDiaDrawing : (0.3048 / mpu);
    t.symbolScale = std::max(baseTrunk * t.blockScale, 1e-3);
  }

  // Canopy / dripline radius: explicit attribute first, else ratio fallback (1 ft radius per 1" DBH = 12 * trunkDia).
  if (in.attrs.hasExplicitCanopy && in.attrs.canopyRadius > 1e-6) {
    t.canopyRadius = in.attrs.canopyRadius;
    t.hasCanopy = true;
    t.canopyFromAttribute = true;
  } else if (ratio > 1e-9 && trunkDiaDrawing > 1e-6) {
    t.canopyRadius = trunkDiaDrawing * 12.0 * ratio;
    t.hasCanopy = true;
    t.canopyFromAttribute = false;
  }

  // Format CAD MTEXT label: e.g. "18\" Live Oak", "12\"+10\" Oak (Dead)", "Tree".
  std::string lbl;
  if (t.hasDbh) {
    lbl = FormatTreeDbhText(t, /*includeEquivalent=*/false);
  }
  if (!t.speciesName.empty()) {
    if (!lbl.empty()) lbl.push_back(' ');
    lbl += t.speciesName;
  } else if (lbl.empty()) {
    lbl = "Tree";
  }
  if (!t.condition.empty()) {
    lbl += " (" + t.condition + ")";
  }
  t.labelText = std::move(lbl);

  return t;
}

}  // namespace detail

}  // namespace GoSurvey::Survey::f2f

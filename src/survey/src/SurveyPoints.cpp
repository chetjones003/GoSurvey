#include "GoSurvey/Survey/SurveyPointRecords.hpp"

#include <GoSurvey/Core/NumFormat.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>

double SurveyPointCrossHalfWorldFromPaper(float crossSpanPlottedInches, float modelUnitsPerPlottedInch) {
  const double mup = std::max(modelUnitsPerPlottedInch, 1.e-6f);
  const double span = std::max(crossSpanPlottedInches, 1.e-6f);
  return 0.5 * span * mup;
}

double SurveyPointMarkerHalfWorld(const SurveyPointStyleDefinition* style, float defaultSpanPlottedInches,
                                  float modelUnitsPerPlottedInch, float orthoHalfHeight) {
  if (style == nullptr || !style->hasExplicitMarkerGeometry)
    return SurveyPointCrossHalfWorldFromPaper(defaultSpanPlottedInches, modelUnitsPerPlottedInch);
  double half = SurveyPointCrossHalfWorldFromPaper(style->crossSpanPlottedInches, modelUnitsPerPlottedInch);
  if (style->markerSizeType == 1u)
    half = std::max(orthoHalfHeight, 1.e-6f) * style->markerSize * .01;
  else if (style->markerSizeType == 2u)
    half = style->markerSize * .5;
  return std::isfinite(half) ? std::max(half, 0.0) : 0.0;
}

void AppendSurveyPointCrossVertices(double easting, double northing, double elevationZ, double halfExtentWorld,
                                    std::vector<float>* outLines, const MarkerBillboardBasis& basis) {
  if (!outLines || halfExtentWorld <= 0.0)
    return;
  const double s = halfExtentWorld;
  // Offsets are in the marker's own plane (u across, v up), mapped into world through the basis.
  // With the default basis this reduces to the previous world-XY arithmetic exactly. The point
  // coordinates stay double through the offset math; only the final GPU-buffer push narrows to
  // float, matching the single narrowing point established in Phase D (ADR-054 (b)).
  auto emit = [&](double u, double v) {
    outLines->push_back(static_cast<float>(easting + static_cast<double>(basis.rightX * u + basis.upX * v)));
    outLines->push_back(static_cast<float>(northing + static_cast<double>(basis.rightY * u + basis.upY * v)));
    outLines->push_back(static_cast<float>(elevationZ + static_cast<double>(basis.rightZ * u + basis.upZ * v)));
  };
  emit(-s, -s);
  emit(s, s);
  emit(-s, s);
  emit(s, -s);
}

void AppendAllSurveyPointMarkers(double crossHalfWorld, const std::vector<SurveyPoint>& pts,
                                 std::vector<float>* outLines, const MarkerBillboardBasis& basis) {
  if (!outLines || pts.empty())
    return;
  // The point's OWN elevation (REQ-057/058). This used to be `0.055f + elevation * 1e-6f` — a
  // draw-ORDER bias from the flat renderer, with a microscopic elevation term to keep coincident
  // markers stably ordered. Depth testing is off, so Z never ordered anything (draw order does);
  // once the view could tilt, that constant simply pinned every marker to the datum while its own
  // snap, hover ring and ID label had moved to the real elevation.
  const double h = std::max(crossHalfWorld, 1.0e-8);
  for (const auto& p : pts)
    AppendSurveyPointCrossVertices(p.easting, p.northing, p.elevation, h, outLines, basis);
}

namespace {

void ReplaceAll(std::string* s, const std::string& from, const std::string& to) {
  if (from.empty())
    return;
  size_t pos = 0;
  while ((pos = s->find(from, pos)) != std::string::npos) {
    s->replace(pos, from.size(), to);
    pos += to.size();
  }
}

} // namespace

std::string FormatSurveyPointLabelPlain(const SurveyPoint& p, SurveyPointLabelStyle style,
                                       const SurveyLabelStyleTemplates& templates, int precision,
                                       double worldOriginX, double worldOriginY) {
  if (style == SurveyPointLabelStyle::None)
    return {};
  const std::string* tpl = &templates.numberDesc;
  switch (style) {
  case SurveyPointLabelStyle::NumberDesc:
    tpl = &templates.numberDesc;
    break;
  case SurveyPointLabelStyle::NumberOnly:
    tpl = &templates.numberOnly;
    break;
  case SurveyPointLabelStyle::DescOnly:
    tpl = &templates.descOnly;
    break;
  case SurveyPointLabelStyle::NumberElev:
    tpl = &templates.numberElev;
    break;
  case SurveyPointLabelStyle::NumberElevDesc:
    tpl = &templates.numberElevDesc;
    break;
  case SurveyPointLabelStyle::NumberNorthEast:
    tpl = &templates.numberNorthEast;
    break;
  case SurveyPointLabelStyle::NorthEast:
    tpl = &templates.northEast;
    break;
  case SurveyPointLabelStyle::NumberNorthEastElev:
    tpl = &templates.numberNorthEastElev;
    break;
  case SurveyPointLabelStyle::ElevOnly:
    tpl = &templates.elevOnly;
    break;
  case SurveyPointLabelStyle::ElevDesc:
    tpl = &templates.elevDesc;
    break;
  default:
    tpl = &templates.numberDesc;
    break;
  }
  std::string out = *tpl;
  ReplaceAll(&out, "{id}", std::to_string(p.id));
  ReplaceAll(&out, "{desc}", p.description);
  ReplaceAll(&out, "{rawdesc}", p.rawDescription.empty() ? p.description : p.rawDescription);
  ReplaceAll(&out, "{elev}", FormatLinear(static_cast<double>(p.elevation), precision));
  ReplaceAll(&out, "{north}", FormatLinear(static_cast<double>(p.northing) + worldOriginY, precision));
  ReplaceAll(&out, "{east}", FormatLinear(static_cast<double>(p.easting) + worldOriginX, precision));
  return out;
}

std::string HumanizeCivilLabelExpression(const std::string& raw) {
  static const std::pair<const char*, const char*> kMap[] = {
      {"16797697", "Point Number"},
      {"33574914", "Point Elevation"},
      {"67129348", "Full Description"},
      {"67129347", "Raw Description"},
      {"33574917", "Northing"},
      {"33574918", "Easting"},
      {"2097", "Uft"},
      {"2098", "Um"},
      {"2101", "Uin"},
      {"2385", "P0"},
      {"2386", "P1"},
      {"2387", "P2"},
      {"2388", "P3"},
      {"2389", "P4"},
      {"2390", "P5"},
      {"2391", "P6"},
      {"2433", "RN"},
      {"2593", "Sn"},
      {"2609", "OF"},
      {"2657", "AP"},
      {"2449", "CP"},
      {"2450", "CU"},
      {"2451", "CL"},
  };
  std::string out = raw;
  for (std::size_t start = 0; (start = out.find("<[", start)) != std::string::npos;) {
    const auto end = out.find("]>", start + 2);
    if (end == std::string::npos) break;
    const std::string code = out.substr(start + 2, end - start - 2);
    std::string decoded;
    for (std::size_t pos = 0; pos < code.size();) {
      const auto delimiter = code.find_first_of("(|)", pos);
      const auto token = code.substr(pos, delimiter - pos);
      const auto match = std::find_if(std::begin(kMap), std::end(kMap), [&](const auto& entry) {
        return token == entry.first;
      });
      decoded += match == std::end(kMap) ? token : match->second;
      if (delimiter == std::string::npos) break;
      decoded += code[delimiter];
      pos = delimiter + 1;
    }
    out.replace(start + 2, code.size(), decoded);
    start += decoded.size() + 4;
  }
  ReplaceAll(&out, "\\\\P", "\\P");
  return out;
}

namespace {

void AssignDefaultComponentLayout(std::vector<SurveyPointLabelComponent>& comps) {
  if (comps.empty()) return;
  if (comps.size() == 1) {
    comps[0].anchorComponent = "<Feature>";
    comps[0].anchorPoint = "Middle Right";
    comps[0].attachment = "Middle Left";
    comps[0].xOffsetInches = 0.05;
    comps[0].yOffsetInches = 0.0;
    return;
  }
  if (comps.size() == 2) {
    comps[0].anchorComponent = "<Feature>";
    comps[0].anchorPoint = "Middle Right";
    comps[0].attachment = "Bottom Left";
    comps[0].xOffsetInches = 0.05;
    comps[0].yOffsetInches = 0.012;

    comps[1].anchorComponent = comps[0].name;
    comps[1].anchorPoint = "Bottom Left";
    comps[1].attachment = "Top Left";
    comps[1].xOffsetInches = 0.0;
    comps[1].yOffsetInches = -0.024;
    return;
  }
  // 3+ components: middle component anchors to <Feature>, top anchors above it, bottom anchors below it.
  comps[1].anchorComponent = "<Feature>";
  comps[1].anchorPoint = "Middle Right";
  comps[1].attachment = "Middle Left";
  comps[1].xOffsetInches = 0.05;
  comps[1].yOffsetInches = 0.0;

  comps[0].anchorComponent = comps[1].name;
  comps[0].anchorPoint = "Top Left";
  comps[0].attachment = "Bottom Left";
  comps[0].xOffsetInches = 0.0;
  comps[0].yOffsetInches = 0.02;

  comps[2].anchorComponent = comps[1].name;
  comps[2].anchorPoint = "Bottom Left";
  comps[2].attachment = "Top Left";
  comps[2].xOffsetInches = 0.0;
  comps[2].yOffsetInches = -0.02;

  for (std::size_t i = 3; i < comps.size(); ++i) {
    comps[i].anchorComponent = comps[i - 1].name;
    comps[i].anchorPoint = "Bottom Left";
    comps[i].attachment = "Top Left";
    comps[i].xOffsetInches = 0.0;
    comps[i].yOffsetInches = -0.02;
  }
}

void AnchorCoordsOnBox(double minX, double minY, double maxX, double maxY, const std::string& anchor,
                       double* outX, double* outY) {
  std::string lower = anchor;
  for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  double x = maxX;
  if (lower.find("left") != std::string::npos)
    x = minX;
  else if (lower.find("center") != std::string::npos || lower.find("centre") != std::string::npos)
    x = 0.5 * (minX + maxX);
  else if (lower.find("right") != std::string::npos)
    x = maxX;

  double y = 0.5 * (minY + maxY);
  if (lower.find("top") != std::string::npos)
    y = maxY;
  else if (lower.find("bottom") != std::string::npos)
    y = minY;
  else if (lower.find("middle") != std::string::npos)
    y = 0.5 * (minY + maxY);

  *outX = x;
  *outY = y;
}

void PlaceBoxAtAttachment(double attachX, double attachY, double width, double height,
                          const std::string& attachment, double* minX, double* minY, double* maxX,
                          double* maxY) {
  std::string lower = attachment;
  for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

  if (lower.find("right") != std::string::npos) {
    *minX = attachX - width;
    *maxX = attachX;
  } else if (lower.find("center") != std::string::npos || lower.find("centre") != std::string::npos) {
    *minX = attachX - 0.5 * width;
    *maxX = attachX + 0.5 * width;
  } else {
    *minX = attachX;
    *maxX = attachX + width;
  }

  if (lower.find("top") != std::string::npos) {
    *minY = attachY - height;
    *maxY = attachY;
  } else if (lower.find("bottom") != std::string::npos) {
    *minY = attachY;
    *maxY = attachY + height;
  } else {
    *minY = attachY - 0.5 * height;
    *maxY = attachY + 0.5 * height;
  }
}

void DefaultMeasureLabelIn(const std::string& text, double heightIn, double* outW, double* outH) {
  const double h = std::max(static_cast<double>(heightIn), 0.02);
  std::size_t lines = 1;
  std::size_t maxLineChars = 0;
  std::size_t curChars = 0;
  for (char c : text) {
    if (c == '\n') {
      maxLineChars = std::max(maxLineChars, curChars);
      curChars = 0;
      ++lines;
    } else {
      ++curChars;
    }
  }
  maxLineChars = std::max(maxLineChars, curChars);
  *outW = std::max(static_cast<double>(maxLineChars) * h * 0.62, h * 0.5);
  *outH = static_cast<double>(lines) * h * 1.22;
}

}  // namespace

std::vector<SurveyPointLabelComponent> MaterializeSurveyPointLabelComponents(
    const SurveyPointLabelStyleDefinition& style) {
  if (!style.components.empty())
    return style.components;
  std::vector<SurveyPointLabelComponent> result;
  if (!style.civilTextContents.empty()) {
    auto rankOf = [](const std::string& expr) -> int {
      const bool hasNum = expr.find("Point Number") != std::string::npos || expr.find("16797697") != std::string::npos;
      const bool hasNE = expr.find("Northing") != std::string::npos || expr.find("Easting") != std::string::npos ||
                         expr.find("33574917") != std::string::npos || expr.find("33574918") != std::string::npos;
      const bool hasElev = expr.find("Point Elevation") != std::string::npos || expr.find("33574914") != std::string::npos;
      const bool hasDesc = expr.find("Description") != std::string::npos || expr.find("67129348") != std::string::npos ||
                           expr.find("67129347") != std::string::npos;
      if (hasNum && !hasElev && !hasDesc) return 0;
      if (hasNE) return 1;
      if (hasElev && !hasDesc) return 2;
      if (hasDesc) return 3;
      return 4;
    };
    struct RankedComp {
      int rank = 4;
      std::size_t order = 0;
      SurveyPointLabelComponent comp;
    };
    std::vector<RankedComp> ranked;
    ranked.reserve(style.civilTextContents.size());
    int idx = 1;
    for (const std::string& raw : style.civilTextContents) {
      SurveyPointLabelComponent comp;
      comp.contents = HumanizeCivilLabelExpression(raw);
      if (comp.contents.find("Point Number") != std::string::npos &&
          comp.contents.find("Point Elevation") == std::string::npos &&
          comp.contents.find("Description") == std::string::npos)
        comp.name = "Point Number";
      else if (comp.contents.find("Point Elevation") != std::string::npos &&
               comp.contents.find("Point Number") == std::string::npos &&
               comp.contents.find("Description") == std::string::npos)
        comp.name = "Point Elev";
      else if (comp.contents.find("Description") != std::string::npos &&
               comp.contents.find("Point Number") == std::string::npos &&
               comp.contents.find("Point Elevation") == std::string::npos)
        comp.name = "Point Description";
      else if (comp.contents.find("Northing") != std::string::npos ||
               comp.contents.find("Easting") != std::string::npos)
        comp.name = "Northing and Easting";
      else
        comp.name = "Text." + std::to_string(idx);
      comp.textHeightPlottedInches = style.textHeightPlottedInches > 0.f ? style.textHeightPlottedInches : 0.10f;
      comp.color = style.color.empty() ? "ByBlock" : style.color;
      ranked.push_back(RankedComp{rankOf(comp.contents), static_cast<std::size_t>(idx - 1), std::move(comp)});
      ++idx;
    }
    std::stable_sort(ranked.begin(), ranked.end(), [](const RankedComp& a, const RankedComp& b) {
      return a.rank < b.rank;
    });
    result.reserve(ranked.size());
    for (auto& item : ranked) result.push_back(std::move(item.comp));
    AssignDefaultComponentLayout(result);
    return result;
  }
  SurveyPointLabelComponent legacy;
  legacy.name = "Point label";
  legacy.contents = "{pointLabel}";
  legacy.textHeightPlottedInches = style.textHeightPlottedInches > 0.f ? style.textHeightPlottedInches : 0.10f;
  legacy.color = style.color.empty() ? "ByBlock" : style.color;
  result.push_back(std::move(legacy));
  AssignDefaultComponentLayout(result);
  return result;
}

namespace {

int ParseCivilPrecision(const std::string& token, int fallback) {
  for (std::size_t i = 0; i + 1 < token.size(); ++i) {
    if (token[i] == 'P' && token[i + 1] >= '0' && token[i + 1] <= '8') {
      const bool boundaryBefore = (i == 0 || token[i - 1] == '(' || token[i - 1] == '|');
      const bool boundaryAfter = (i + 2 == token.size() || token[i + 2] == ')' || token[i + 2] == '|');
      if (boundaryBefore && boundaryAfter)
        return token[i + 1] - '0';
    }
  }
  return fallback;
}

std::string ApplyCaseModifier(const std::string& text, const std::string& token) {
  if (token.find("|CU") != std::string::npos || token.find("(CU") != std::string::npos) {
    std::string out = text;
    for (char& c : out) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return out;
  }
  if (token.find("|CL") != std::string::npos || token.find("(CL") != std::string::npos) {
    std::string out = text;
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
  }
  return text;
}

}  // namespace

std::string FormatSurveyPointLabelExpression(const SurveyPoint& p, const std::string& expr,
                                             int defaultPrecision, double worldOriginX,
                                             double worldOriginY, const SurveyPointLabelFormat& format) {
  if (expr == "{pointLabel}") {
    const SurveyLabelStyleTemplates defaults;
    return FormatSurveyPointLabelPlain(p, p.labelStyle, format.legacyTemplates ? *format.legacyTemplates : defaults,
                                       defaultPrecision, worldOriginX, worldOriginY);
  }
  std::string s = HumanizeCivilLabelExpression(expr);
  std::string out;
  out.reserve(s.size() + 32);
  for (std::size_t i = 0; i < s.size();) {
    if (i + 1 < s.size() && s[i] == '<' && s[i + 1] == '[') {
      const std::size_t close = s.find("]>", i + 2);
      if (close != std::string::npos) {
        const std::string tok = s.substr(i + 2, close - (i + 2));
        const int prec = ParseCivilPrecision(tok, defaultPrecision);
        const auto length = [&](double value) {
          double target = 0.0;
          if (tok.find("Um") != std::string::npos) target = 1.0;
          else if (tok.find("Uft") != std::string::npos) target = format.metersPerFoot;
          else if (tok.find("Uin") != std::string::npos) target = format.metersPerFoot / 12.0;
          if (format.metersPerDrawingUnit > 0.0 && target > 0.0)
            value *= format.metersPerDrawingUnit / target;
          return FormatLinear(value, prec);
        };
        if (tok.rfind("Point Number", 0) == 0) {
          out.append(std::to_string(p.id));
        } else if (tok.rfind("Point Elevation", 0) == 0) {
          out.append(length(p.elevation));
        } else if (tok.rfind("Full Description", 0) == 0) {
          out.append(ApplyCaseModifier(p.description, tok));
        } else if (tok.rfind("Raw Description", 0) == 0) {
          const std::string& raw = p.rawDescription.empty() ? p.description : p.rawDescription;
          out.append(ApplyCaseModifier(raw, tok));
        } else if (tok.rfind("Northing", 0) == 0) {
          out.append(length(p.northing + worldOriginY));
        } else if (tok.rfind("Easting", 0) == 0) {
          out.append(length(p.easting + worldOriginX));
        }
        i = close + 2;
        continue;
      }
    }
    if (i + 1 < s.size() && s[i] == '\\' && (s[i + 1] == 'P' || s[i + 1] == 'p')) {
      out.push_back('\n');
      i += 2;
      continue;
    }
    out.push_back(s[i]);
    ++i;
  }
  ReplaceAll(&out, "{id}", std::to_string(p.id));
  ReplaceAll(&out, "{desc}", p.description);
  ReplaceAll(&out, "{rawdesc}", p.rawDescription.empty() ? p.description : p.rawDescription);
  ReplaceAll(&out, "{elev}", FormatLinear(static_cast<double>(p.elevation), defaultPrecision));
  ReplaceAll(&out, "{north}", FormatLinear(static_cast<double>(p.northing) + worldOriginY, defaultPrecision));
  ReplaceAll(&out, "{east}", FormatLinear(static_cast<double>(p.easting) + worldOriginX, defaultPrecision));
  return out;
}

std::string FormatSurveyPointWithLabelStyle(const SurveyPoint& p,
                                            const SurveyPointLabelStyleDefinition& style,
                                            int defaultPrecision, double worldOriginX,
                                            double worldOriginY, const SurveyPointLabelFormat& format) {
  if (!style.visible) return {};
  std::string combined;
  auto appendPart = [&](const std::string& part) {
    if (part.empty()) return;
    if (!combined.empty()) combined.push_back('\n');
    combined.append(part);
  };
  const std::vector<SurveyPointLabelComponent> materialized =
      style.components.empty() ? MaterializeSurveyPointLabelComponents(style) : style.components;
  for (const SurveyPointLabelComponent& comp : materialized) {
    if (!comp.visible || comp.contents.empty()) continue;
    appendPart(FormatSurveyPointLabelExpression(p, comp.contents, defaultPrecision, worldOriginX, worldOriginY, format));
  }
  return combined;
}

std::optional<SurveyPointLabelLeader> ShapeSurveyPointLabelLeader(
    std::array<double, 2> a, std::array<double, 2> b, std::array<double, 2> tip, double arrowHalfWidth, double unit) {
  const double x0 = std::min(a[0], b[0]), x1 = std::max(a[0], b[0]);
  const double y0 = std::min(a[1], b[1]), y1 = std::max(a[1], b[1]);
  if (tip[0] >= x0 && tip[0] <= x1 && tip[1] >= y0 && tip[1] <= y1) return std::nullopt;
  const double side = tip[0] < (x0 + x1) * .5 ? -1.0 : 1.0;
  const std::array<double, 2> start{side < 0 ? x0 : x1, (y0 + y1) * .5};
  const double distance = std::hypot(tip[0] - start[0], tip[1] - start[1]);
  if (!std::isfinite(distance) || distance <= unit) return std::nullopt;
  const double landing = std::min(std::max(4.0 * unit, arrowHalfWidth * 1.6), distance * .25);
  const std::array<double, 2> elbow{start[0] + side * landing, start[1]};
  const double stem = std::hypot(tip[0] - elbow[0], tip[1] - elbow[1]);
  const double ux = (tip[0] - elbow[0]) / stem, uy = (tip[1] - elbow[1]) / stem;
  const double length = std::min(arrowHalfWidth * 2.36, stem);
  const double baseX = tip[0] - ux * length, baseY = tip[1] - uy * length;
  return SurveyPointLabelLeader{start, elbow, tip,
                                {baseX - uy * arrowHalfWidth, baseY + ux * arrowHalfWidth},
                                {baseX + uy * arrowHalfWidth, baseY - ux * arrowHalfWidth}};
}

std::vector<SurveyPointLabelPlacedPart> LayoutSurveyPointLabelComponents(
    const SurveyPoint& p, const SurveyPointLabelStyleDefinition& style, double markerHalfInches,
    int defaultPrecision, double worldOriginX, double worldOriginY,
    const SurveyPointLabelMeasureFn& measureText, bool draggedMode,
    const SurveyPointLabelFormat& format) {
  if (!style.visible) return {};
  const std::vector<SurveyPointLabelComponent> comps =
      style.components.empty() ? MaterializeSurveyPointLabelComponents(style) : style.components;
  if (comps.empty()) return {};

  struct Entry {
    bool active = false;
    std::string text;
    double w = 0.0;
    double h = 0.0;
    double heightIn = 0.10;
    int state = 0;  // 0=unvisited, 1=visiting, 2=done
    SurveyPointLabelPlacedPart placed;
  };
  std::vector<Entry> entries(comps.size());
  for (std::size_t i = 0; i < comps.size(); ++i) {
    const SurveyPointLabelComponent& comp = comps[i];
    if (!comp.visible || comp.contents.empty()) continue;
    std::string evaluated =
        FormatSurveyPointLabelExpression(p, comp.contents, defaultPrecision, worldOriginX, worldOriginY, format);
    if (evaluated.empty()) continue;
    const double hIn = draggedMode && style.draggedTextHeightInches > 0.0
                          ? style.draggedTextHeightInches
                          : (comp.textHeightPlottedInches > 0.f ? comp.textHeightPlottedInches
                             : (style.textHeightPlottedInches > 0.f ? style.textHeightPlottedInches : 0.10f));
    double w = 0.0, h = 0.0;
    if (measureText)
      measureText(evaluated, hIn, &w, &h);
    else
      DefaultMeasureLabelIn(evaluated, hIn, &w, &h);
    entries[i].active = true;
    entries[i].text = std::move(evaluated);
    entries[i].w = std::max(w, 0.01);
    entries[i].h = std::max(h, 0.01);
    entries[i].heightIn = hIn;
  }

  const double mHalf = std::max(markerHalfInches, 0.0);
  auto equalsCI = [](const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t k = 0; k < a.size(); ++k)
      if (std::tolower(static_cast<unsigned char>(a[k])) != std::tolower(static_cast<unsigned char>(b[k])))
        return false;
    return true;
  };

  std::function<void(std::size_t)> resolve = [&](std::size_t idx) {
    Entry& e = entries[idx];
    if (!e.active || e.state == 2) return;
    e.state = 1;
    const SurveyPointLabelComponent& comp = comps[idx];

    double refMinX = -mHalf, refMinY = -mHalf, refMaxX = mHalf, refMaxY = mHalf;
    if (!comp.anchorComponent.empty() && !equalsCI(comp.anchorComponent, "<Feature>")) {
      for (std::size_t j = 0; j < comps.size(); ++j) {
        if (j == idx || !entries[j].active) continue;
        if (equalsCI(comps[j].name, comp.anchorComponent) && entries[j].state != 1) {
          resolve(j);
          refMinX = entries[j].placed.minX;
          refMinY = entries[j].placed.minY;
          refMaxX = entries[j].placed.maxX;
          refMaxY = entries[j].placed.maxY;
          break;
        }
      }
    }

    double ax = 0.0, ay = 0.0;
    AnchorCoordsOnBox(refMinX, refMinY, refMaxX, refMaxY, comp.anchorPoint, &ax, &ay);
    const double attachX = ax + static_cast<double>(comp.xOffsetInches);
    const double attachY = ay + static_cast<double>(comp.yOffsetInches);

    double minX = 0.0, minY = 0.0, maxX = 0.0, maxY = 0.0;
    PlaceBoxAtAttachment(attachX, attachY, e.w, e.h, comp.attachment, &minX, &minY, &maxX, &maxY);

    SurveyPointLabelPlacedPart part;
    part.componentIndex = static_cast<int>(idx);
    part.text = e.text;
    part.left = minX;
    part.top = maxY;
    double rotation = comp.rotationDeg;
    const double displayAngle = std::remainder(rotation + format.orientationDegrees, 360.0);
    if (style.planReadable && std::abs(displayAngle) > 90.0) rotation += 180.0;
    const double radians = rotation * 3.14159265358979323846 / 180.0;
    const double cosine = std::cos(radians), sine = std::sin(radians);
    part.minX = part.maxX = attachX + (minX - attachX) * cosine - (minY - attachY) * sine;
    part.minY = part.maxY = attachY + (minX - attachX) * sine + (minY - attachY) * cosine;
    for (double x : {minX, maxX}) {
      for (double y : {minY, maxY}) {
        const double rx = attachX + (x - attachX) * cosine - (y - attachY) * sine;
        const double ry = attachY + (x - attachX) * sine + (y - attachY) * cosine;
        part.minX = std::min(part.minX, rx);
        part.maxX = std::max(part.maxX, rx);
        part.minY = std::min(part.minY, ry);
        part.maxY = std::max(part.maxY, ry);
      }
    }
    part.attachX = attachX;
    part.attachY = attachY;
    part.width = e.w;
    part.height = e.h;
    part.textHeightIn = e.heightIn;
    part.rotationDeg = rotation;
    part.color = !comp.color.empty() ? comp.color : style.color;
    part.borderVisible = comp.borderVisible || (draggedMode && style.draggedBorderVisible);
    part.backgroundMask = comp.backgroundMask;
    part.borderGapIn = comp.borderGapInches;
    e.placed = std::move(part);
    e.state = 2;
  };

  std::vector<SurveyPointLabelPlacedPart> result;
  result.reserve(comps.size());
  for (std::size_t i = 0; i < comps.size(); ++i) {
    if (!entries[i].active) continue;
    resolve(i);
    result.push_back(entries[i].placed);
  }
  return result;
}

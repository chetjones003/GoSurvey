#pragma once

#include <algorithm>
#include <string>
#include <vector>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <numeric>

#include "CadEntities.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include "GoSurvey/Document/styleproperty.hpp"
#include <GoSurvey/Document/DimensionStyle.hpp>

// Centralized dimension style (issue #99) — one style object used by DIMALIGNED, DIMLINEAR and
// DIMANGULAR.  Pure value type, dependency-free so it is unit-testable and can be stored on
// AppCommandState without pulling in UI/GL.  Mirrors TextStyle/SurfaceStyle in shape but is a
// SINGLE active style (not a named table) for the first implementation — the requirement's
// "preferred behavior" allows new dims to use the active style and existing dims to update
// automatically, which is exactly what a single active style gives.  Per-dimension snapshots are
// a follow-up and would be added as a DimensionStyle field on CadAnnotation.

namespace DimensionStyles {

/// The colors a dimension is drawn in: its own where it sets them, else its style's.
struct DimensionColors {
  const std::string& text;
  const std::string& dimLine;
  const std::string& extLine;
  const std::string& arrow;
};
inline DimensionColors ColorsOf(const CadAnnotation& a, const DimensionStyle& sty) {
  const auto pick = [](const std::string& own, const std::string& style) -> const std::string& {
    return own.empty() ? style : own;
  };
  const CadDimOverrides& own = a.dimOverrides;
  return {pick(own.textColor, sty.textColor), pick(own.dimLineColor, sty.dimLineColor),
          pick(own.extLineColor, sty.extLineColor), pick(own.dimLineColor, sty.arrowColor)};
}

/// Copy the active style's text face and plotted height onto a dimension annotation (DIMSTY Apply).
inline void BakeTextOntoDimension(CadAnnotation& a, const DimensionStyle& sty) {
  if (a.kind != CadAnnotation::Kind::DimAligned && a.kind != CadAnnotation::Kind::DimLinear &&
      a.kind != CadAnnotation::Kind::DimAngular)
    return;
  a.fontFamily = sty.textFont;
  a.plottedHeightInches = std::max(sty.textSizeInches, 1.0e-6);
}

/// A count of 1/\p denominator parts as a whole number and a reduced fraction: 47 quarters is "11 3/4".
inline std::string FormatFraction(long long parts, long long denominator) {
  const std::string sign = parts < 0 ? "-" : "";
  parts = parts < 0 ? -parts : parts;
  const long long whole = parts / denominator;
  const long long rest = parts % denominator;
  if (rest == 0) return sign + std::to_string(whole);
  const long long common = std::gcd(rest, denominator);
  const std::string fraction = std::to_string(rest / common) + "/" + std::to_string(denominator / common);
  return sign + (whole > 0 ? std::to_string(whole) + " " + fraction : fraction);
}

// Format a linear measurement according to the style's units (scale + precision + format).
// Architectural and Engineering read a unit as an inch, as AutoCAD does: a drawing in feet needs a scale of 12.
// Architectural and Fractional read the precision as AutoCAD's DIMDEC does: the smallest fraction is 1/2^precision.
// \p zeros names the style's zero suppression ("zero" or "altZero"): 0 feet and 0 inches go unless it says otherwise,
// and an inch fraction always keeps its 0 after a foot: 1'-0 3/4".
inline std::string FormatLinearDimBase(double measured, const DimensionStyle& sty, const std::string& zeros = "zero") {
  const bool dropFeet = StyleFlag(sty.props, zeros + "Feet", true), dropInches = StyleFlag(sty.props, zeros + "Inches", true);
  const double scaled = measured * sty.unitScale;
  const int prec = std::clamp(sty.unitPrecision, 0, 8);
  char buf[96];
  std::string core;
  switch (sty.unitFormat) {
  case DimUnitFormat::Architectural: {
    // Rounded in fractions of an inch first, so 71.999 in reads 6'-0" and never 5'-12".
    const long long denominator = 1LL << prec;
    const long long parts = std::llround(DisplayRounded(scaled * static_cast<double>(denominator), 0));
    const long long size = std::llabs(parts), foot = 12 * denominator, inches = size % foot;
    if (size < foot && dropFeet) {
      core = FormatFraction(parts, denominator) + "\"";
      break;
    }
    core = (parts < 0 ? "-" : "") + std::to_string(size / foot) + "'";
    if (inches != 0 || !dropInches)
      core += "-" + std::string(inches > 0 && inches < denominator ? "0 " : "") + FormatFraction(inches, denominator) + "\"";
    break;
  }
  case DimUnitFormat::Engineering: {
    // Rounded in inches first, so 71.999 in reads 6'-0.00" and never 5'-12.00".
    const double units = std::pow(10.0, prec);
    const double total = std::floor(DisplayRounded(scaled * units, 0) + 0.5);
    const int feet = static_cast<int>(std::floor(total / (12.0 * units)));
    const double inches = (total - feet * 12.0 * units) / units;
    if (feet == 0 && dropFeet)
      std::snprintf(buf, sizeof(buf), "%.*f\"", prec, inches);
    else if (inches == 0.0 && dropInches)
      std::snprintf(buf, sizeof(buf), "%d'", feet);
    else
      std::snprintf(buf, sizeof(buf), "%d'-%.*f\"", feet, prec, inches);
    core = buf;
    break;
  }
  case DimUnitFormat::Fractional: {
    const long long denominator = 1LL << prec;
    core = FormatFraction(std::llround(DisplayRounded(scaled * static_cast<double>(denominator), 0)), denominator);
    break;
  }
  default:
    std::snprintf(buf, sizeof(buf), "%.*f", prec, DisplayRounded(scaled, prec));
    core = buf;
    break;
  }
  if (sty.unitSuffix.empty())
    return core;
  const std::size_t placeholder = sty.unitSuffix.find("<>");
  if (placeholder != std::string::npos) {
    std::string out = sty.unitSuffix;
    out.replace(placeholder, 2, core);
    return out;
  }
  return core + sty.unitSuffix;
}

inline bool IsFeetInches(DimUnitFormat format) {
  return format == DimUnitFormat::Architectural || format == DimUnitFormat::Engineering;
}

/// \p text, a dimension's own text, with \p number where it says <>; \p number alone when it has none.
inline std::string DimLabelText(std::string text, const std::string& number) {
  if (text.empty()) return number;
  if (const auto at = text.find("<>"); at != std::string::npos) text.replace(at, 2, number);
  return text;
}

inline std::string FormatLinearDim(double measured, const DimensionStyle& sty) {
  DimensionStyle primary = sty;
  primary.unitSuffix.clear();
  const double exact = measured;  // alternate units are worked from this, not from a rounded length, as in AutoCAD
  const double roundOff = StyleNumber(sty.props, "roundOff", 0);
  if (roundOff > 0 && primary.unitScale != 0)
    measured = std::round(DisplayRounded(measured * primary.unitScale / roundOff, 0)) * roundOff / primary.unitScale;
  auto suppress = [&](std::string value, const std::string& prefix) {
    if (StyleFlag(sty.props, prefix + "Trailing") && value.find('.') != std::string::npos) {
      while (!value.empty() && value.back() == '0') value.pop_back();
      if (!value.empty() && value.back() == '.') value.pop_back();
    }
    if (StyleFlag(sty.props, prefix + "Leading")) {
      if (value.rfind("0.", 0) == 0) value.erase(0, 1);
      else if (value.rfind("-0.", 0) == 0) value.erase(1, 1);
    }
    return value;
  };
  std::string number = suppress(FormatLinearDimBase(measured, primary), "zero");
  const std::string separator = StyleProperty(sty.props, "decimalSeparator");
  if (separator.find("Comma") != std::string::npos) std::replace(number.begin(), number.end(), '.', ',');
  else if (separator.find("Space") != std::string::npos) std::replace(number.begin(), number.end(), '.', ' ');
  const std::string prefix = StyleProperty(sty.props, "prefix");
  std::string result = prefix + number;
  if (const auto at = sty.unitSuffix.find("<>"); at != std::string::npos) {
    result = sty.unitSuffix;
    result.replace(at, 2, prefix + number);
  } else result += sty.unitSuffix;
  if (StyleFlag(sty.props, "altEnabled")) {
    DimensionStyle alternate = primary;
    alternate.unitScale *= StyleNumber(sty.props, "altMultiplier", 25.4);
    const auto precision = StyleProperty(sty.props, "altPrecision", "0.00");
    const auto point = precision.find('.');
    alternate.unitPrecision = point == std::string::npos ? 0 : static_cast<int>(precision.size() - point - 1);
    const auto format = StyleProperty(sty.props, "altFormat", "Decimal");
    for (int i = 0; i <= static_cast<int>(DimUnitFormat::Fractional); ++i)
      if (format == DimUnitFormatName(static_cast<DimUnitFormat>(i))) alternate.unitFormat = static_cast<DimUnitFormat>(i);
    const double interval = StyleNumber(sty.props, "altRound", 0);
    const double alternateMeasured = interval > 0 && alternate.unitScale != 0 ?
        std::round(DisplayRounded(exact * alternate.unitScale / interval, 0)) * interval / alternate.unitScale : exact;
    const std::string value = suppress(FormatLinearDimBase(alternateMeasured, alternate, "altZero"), "altZero");
    result += (StyleProperty(sty.props, "altPlacement") == "Below primary value" ? "\n[" : " [") +
        StyleProperty(sty.props, "altPrefix") + value + StyleProperty(sty.props, "altSuffix") + "]";
  }
  const auto method = StyleProperty(sty.props, "tolMethod", "None");
  if (method == "Symmetrical" || method == "Deviation" || method == "Limits") {
    const auto precision = StyleProperty(sty.props, "tolPrecision", "0.0");
    const auto point = precision.find('.');
    const int decimals = point == std::string::npos ? 0 : std::clamp(static_cast<int>(precision.size() - point - 1), 0, 8);
    const double upper = StyleNumber(sty.props, "tolUpper", 0), lower = StyleNumber(sty.props, "tolLower", 0);
    const double above = DisplayRounded(upper, decimals), below = DisplayRounded(lower, decimals);
    char tolerance[128] = "";
    if (method == "Symmetrical") std::snprintf(tolerance, sizeof(tolerance), " \xc2\xb1%.*f", decimals, above);
    else if (method == "Deviation") std::snprintf(tolerance, sizeof(tolerance), " +%.*f/-%.*f", decimals, above, decimals, below);
    if (method == "Limits") {
      DimensionStyle limit = primary;
      limit.unitScale = 1.0;
      limit.unitPrecision = decimals;
      const double length = measured * sty.unitScale;
      result = prefix + FormatLinearDimBase(length + upper, limit) + "\n" + FormatLinearDimBase(length - lower, limit) + sty.unitSuffix;
    } else {
      result += tolerance;
    }
  }
  return result;
}

} // namespace DimensionStyles

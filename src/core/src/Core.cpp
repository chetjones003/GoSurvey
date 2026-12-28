#include "CorePrivate.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

#include <GoSurvey/Core/AngleFormat.hpp>
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>

namespace GoSurvey::Core::detail {

int ClampDisplayPrecision(int precision) { return std::clamp(precision, 0, 12); }

double NormalizeAngle360(double degrees) {
  degrees = std::fmod(degrees, 360.0);
  if (degrees < 0.0) degrees += 360.0;
  return degrees;
}

std::string BuildFloatFormat(int decimalPlaces) {
  char format[8];
  std::snprintf(format, sizeof(format), "%%.%df", decimalPlaces);
  return format;
}

}  // namespace GoSurvey::Core::detail

int DisplayPrecisionClamp(int precision) {
  return GoSurvey::Core::detail::ClampDisplayPrecision(precision);
}

std::string DisplayFloatFmt(int precision) {
  return GoSurvey::Core::detail::BuildFloatFormat(DisplayPrecisionClamp(precision));
}

double DisplayRounded(double value, int precision) {
  const double step = std::pow(10.0, -DisplayPrecisionClamp(precision));
  const double nudged = value + std::copysign(std::min(1e-8, 0.01 * step), value);
  return std::fabs(nudged) < 0.5 * step ? 0.0 : nudged;
}

void PrintedDecimals(const char* fmt, int* decimals, std::size_t count) {
  std::fill(decimals, decimals + count, -1);
  std::size_t arg = 0;
  for (const char* p = fmt; *p && arg < count; ++p) {
    if (*p != '%') continue;
    if (*++p == '%') continue;
    p += std::strspn(p, "-+ #0123456789");
    if (*p == '*') {
      ++arg;
      ++p;
    }
    int places = -1;
    if (*p == '.') {
      ++p;
      if (*p == '*') {  // decimals passed as an argument: the caller rounds
        ++arg;
        ++p;
      } else {
        places = 0;
        for (; std::isdigit(static_cast<unsigned char>(*p)); ++p) places = places * 10 + (*p - '0');
      }
    }
    p += std::strspn(p, "hlLqjzt");
    if (!*p) return;
    // Past 8 decimals the nudge would be as large as the digits asked for.
    if (arg < count) decimals[arg++] = *p == 'f' && places <= 8 ? places : -1;
  }
}

std::string FormatLinear(double value, int precision) {
  char buffer[64];
  std::snprintf(buffer, sizeof(buffer), DisplayFloatFmt(precision).c_str(),
                DisplayRounded(value, precision));
  return buffer;
}

std::string FormatVolumeYd3(double volumeFt3, int precision) {
  return FormatLinear(volumeFt3 / kCubicFeetPerCubicYard, precision) + " yd3";
}

double VolumeInCountedUnit(double cubicUnits, int insUnits) {
  return cubicUnits / (insUnits == 6 ? 1.0 : insUnits == 4 ? 1.0e9 : insUnits == 1 ? 46656.0 : kCubicFeetPerCubicYard);
}

std::string FormatVolume(double cubicUnits, int insUnits, int precision) {
  return FormatLinear(VolumeInCountedUnit(cubicUnits, insUnits), precision) + " " + VolumeUnitLabel(insUnits);
}

const char* VolumeUnitLabel(int insUnits) { return insUnits == 6 || insUnits == 4 ? "m3" : "yd3"; }

const char* AreaUnitLabel(int insUnits) {
  return insUnits == 6 ? "m2" : insUnits == 4 ? "mm2" : insUnits == 1 ? "in2" : "ft2";
}

namespace anglefmt_detail {

double Normalize360(double degrees) {
  return GoSurvey::Core::detail::NormalizeAngle360(degrees);
}

std::string FormatDms(double degrees, int secDecimals, bool wrap360) {
  secDecimals = std::clamp(secDecimals, 0, 6);
  if (wrap360) degrees = Normalize360(degrees);
  // Whole units of the last shown place, so seconds carry into minutes and degrees and never print as 60.
  const double perSecond = std::pow(10.0, secDecimals);
  double units = std::floor(DisplayRounded(degrees * 3600.0 * perSecond, 0) + 0.5);
  if (wrap360 && units >= 360.0 * 3600.0 * perSecond) units -= 360.0 * 3600.0 * perSecond;
  const int integerDegrees = static_cast<int>(std::floor(units / (3600.0 * perSecond)));
  units -= integerDegrees * 3600.0 * perSecond;
  const int integerMinutes = static_cast<int>(std::floor(units / (60.0 * perSecond)));
  const double seconds = (units - integerMinutes * 60.0 * perSecond) / perSecond;
  char format[24];
  const int secondsWidth = secDecimals == 0 ? 2 : secDecimals + 3;
  std::snprintf(format, sizeof(format), "%%d\xc2\xb0%%02d'%%0%d.%df\"", secondsWidth, secDecimals);
  char buffer[64];
  std::snprintf(buffer, sizeof(buffer), format, integerDegrees, integerMinutes, seconds);
  return buffer;
}

std::string FormatDecimalDeg(double degrees, int decimals) {
  decimals = std::clamp(decimals, 0, 8);
  const std::string format = GoSurvey::Core::detail::BuildFloatFormat(decimals);
  char buffer[48];
  std::snprintf(buffer, sizeof(buffer), format.c_str(), DisplayRounded(degrees, decimals));
  return std::string(buffer) + "\xc2\xb0";
}

}  // namespace anglefmt_detail

std::string FormatBearing(double canonicalCwNorthDeg, const AngleDisplaySettings& settings) {
  double bearing = anglefmt_detail::Normalize360(canonicalCwNorthDeg);
  // A course along an axis reads as that axis however its angle was computed: 359.9999999999 is north.
  if (const double quarter = std::round(bearing / 90.0) * 90.0; std::fabs(bearing - quarter) < 1e-9)
    bearing = quarter >= 360.0 ? 0.0 : quarter;
  if (settings.type == AngleDisplayType::Surveyor) {
    if (bearing <= 90.0) return "N " + anglefmt_detail::FormatDms(bearing, settings.precision, false) + " E";
    if (bearing <= 180.0) return "S " + anglefmt_detail::FormatDms(180.0 - bearing, settings.precision, false) + " E";
    if (bearing <= 270.0) return "S " + anglefmt_detail::FormatDms(bearing - 180.0, settings.precision, false) + " W";
    return "N " + anglefmt_detail::FormatDms(360.0 - bearing, settings.precision, false) + " W";
  }
  const double measured = anglefmt_detail::Normalize360(
      settings.clockwise ? (bearing - settings.baseDeg) : (settings.baseDeg - bearing));
  if (settings.type == AngleDisplayType::DecimalDegrees) {
    const int decimals = std::clamp(settings.precision, 0, 8);
    const bool fullTurn = DisplayRounded(measured, decimals) >= 360.0 - 0.5 * std::pow(10.0, -decimals);
    return anglefmt_detail::FormatDecimalDeg(fullTurn ? 0.0 : measured, decimals);  // never "360.0000"
  }
  return anglefmt_detail::FormatDms(measured, settings.precision, true);
}

std::string FormatSweptAngle(double angleDeg, const AngleDisplaySettings& settings) {
  double angle = std::fabs(angleDeg);
  angle = std::fmod(angle, 360.0);
  return FormatCurveAngle(angle > 180.0 ? 360.0 - angle : angle, settings);
}

std::string FormatCurveAngle(double angleDeg, const AngleDisplaySettings& settings) {
  const double angle = std::fabs(angleDeg);
  if (settings.type == AngleDisplayType::DecimalDegrees)
    return anglefmt_detail::FormatDecimalDeg(angle, settings.precision);
  return anglefmt_detail::FormatDms(angle, settings.precision, false);
}

namespace StringUtil {

std::string trimCopy(std::string_view value) {
  size_t begin = 0;
  while (begin < value.size() && std::isspace(static_cast<unsigned char>(value[begin]))) ++begin;
  size_t end = value.size();
  while (end > begin && std::isspace(static_cast<unsigned char>(value[end - 1]))) --end;
  return std::string(value.substr(begin, end - begin));
}

std::vector<std::string> splitCommaFields(std::string_view s) {
  std::vector<std::string> out;
  size_t start = 0;
  for (;;) {
    const size_t first = s.find_first_not_of(" \t", start);
    if (first != std::string_view::npos && s[first] == '"') {
      std::string field;
      size_t i = first + 1;
      for (; i < s.size() && (s[i] != '"' || (i + 1 < s.size() && s[i + 1] == '"')); ++i) {
        if (s[i] == '"') ++i;
        field += s[i];
      }
      const size_t after = i < s.size() ? s.find_first_not_of(" \t", i + 1) : i;
      // Only a whole field in quotes is quoted: 6" main keeps its inch mark.
      if (i < s.size() && (after == std::string_view::npos || s[after] == ',')) {
        out.push_back(field);
        if (after == std::string_view::npos) return out;
        start = after + 1;
        continue;
      }
    }
    const size_t comma = s.find(',', start);
    out.push_back(trimCopy(s.substr(start, comma == std::string_view::npos ? comma : comma - start)));
    if (comma == std::string_view::npos) return out;
    start = comma + 1;
  }
}

std::string commaField(std::string_view name) {
  if (name.find(',') == std::string_view::npos && (name.empty() || name.front() != '"')) return std::string(name);
  std::string out = "\"";
  for (const char c : name) out += c == '"' ? std::string("\"\"") : std::string(1, c);
  return out + '"';
}

std::string toLowerAsciiCopy(std::string_view value) {
  std::string result(value);
  for (char& character : result)
    character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
  return result;
}

}  // namespace StringUtil

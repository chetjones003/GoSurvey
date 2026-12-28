#pragma once

#include <array>
#include <cstddef>
#include <cstdio>
#include <string>
#include <tuple>
#include <type_traits>

/// Centralized display formatting for user-facing coordinate/length readouts.
/// Pure and UI/GL-free (ADR-002) so it is unit-testable in the Domain test
/// target. These functions control only how many decimals the *user sees* —
/// stored values keep full precision. Non-survey readouts use
/// AppCommandState::displayLinearPrecision; survey readouts use
/// AppCommandState::surveyPointDisplayPrecision.

/// Clamp a requested decimal count to a sane printable range.
[[nodiscard]] int DisplayPrecisionClamp(int precision);

/// Build a printf float token (e.g. "%.4f") for the given decimal precision.
[[nodiscard]] std::string DisplayFloatFmt(int precision);

/// \p value ready to print at \p precision decimals. A hand-worked 23.245 can be held as 23.24499999999989,
/// which printf rounds to 23.24: values within 1e-8 of an exact half round away from zero, as by hand,
/// whichever way the number was computed. Never returns a value that prints as "-0.00".
[[nodiscard]] double DisplayRounded(double value, int precision);

/// Format one linear/coordinate value at the given display precision. Survey coordinates and elevations use this
/// too, so their halves round up, unlike Civil 3D's point tables: a decision of the owner, docs/adr/0022-survey-coordinates-round-halves-up.md.
[[nodiscard]] std::string FormatLinear(double value, int precision);

/// The decimals printf format \p fmt gives each of its \p count arguments ("%.3f" is 3), or -1 for one that is not a
/// plain fixed-decimal number.
void PrintedDecimals(const char* fmt, int* decimals, std::size_t count);

/// snprintf for measurements: every "%.Nf" value goes through \ref DisplayRounded first, so a sentence says 100.063 for
/// 100.0625 just as a panel does.
template <class... Args>
int PrintRounded(char* buf, std::size_t size, const char* fmt, Args... args) {
  std::array<int, sizeof...(Args)> decimals{};
  PrintedDecimals(fmt, decimals.data(), decimals.size());
  std::size_t next = 0;
  const auto ready = [&](auto value) {
    const int places = decimals[next++];
    if constexpr (std::is_floating_point_v<decltype(value)>)
      return places < 0 ? static_cast<double>(value) : DisplayRounded(static_cast<double>(value), places);
    else
      return value;
  };
  const std::tuple<decltype(ready(args))...> shown{ready(args)...};  // braces: in the order of the arguments
  return std::apply([&](const auto&... value) { return std::snprintf(buf, size, fmt, value...); }, shown);
}

/// Earthwork display unit (REQ-073): 1 yd³ = 27 ft³. Compute stays in cubic feet.
inline constexpr double kCubicFeetPerCubicYard = 27.0;

[[nodiscard]] std::string FormatVolumeYd3(double volumeFt3, int precision);

/// \p cubicUnits of a drawing whose unit is the INSUNITS code \p insUnits, in the unit earthwork is counted in there:
/// cubic metres in a metric drawing, cubic yards in any other (issue #1908).
[[nodiscard]] std::string FormatVolume(double cubicUnits, int insUnits, int precision);
/// The number \ref FormatVolume writes, before rounding.
[[nodiscard]] double VolumeInCountedUnit(double cubicUnits, int insUnits);
/// "yd3" or "m3", as \ref FormatVolume uses.
[[nodiscard]] const char* VolumeUnitLabel(int insUnits);
/// A drawing's own square unit: "ft2", "m2", "in2" or "mm2".
[[nodiscard]] const char* AreaUnitLabel(int insUnits);

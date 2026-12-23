#pragma once

#include <string>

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

/// Format one linear/coordinate value at the given display precision.
[[nodiscard]] std::string FormatLinear(double value, int precision);

/// Earthwork display unit (REQ-073): 1 yd³ = 27 ft³. Compute stays in cubic feet.
inline constexpr double kCubicFeetPerCubicYard = 27.0;

[[nodiscard]] std::string FormatVolumeYd3(double volumeFt3, int precision);

/// \p cubicUnits of a drawing whose unit is the INSUNITS code \p insUnits, in the unit earthwork is counted in there:
/// cubic metres in a metric drawing, cubic yards in any other (issue #1908).
[[nodiscard]] std::string FormatVolume(double cubicUnits, int insUnits, int precision);
/// "yd3" or "m3", as \ref FormatVolume uses.
[[nodiscard]] const char* VolumeUnitLabel(int insUnits);
/// A drawing's own square unit: "ft2", "m2", "in2" or "mm2".
[[nodiscard]] const char* AreaUnitLabel(int insUnits);

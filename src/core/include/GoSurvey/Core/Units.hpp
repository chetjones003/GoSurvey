#pragma once

#include <string_view>

namespace GoSurvey::Core {

/// Meters represented by a DWG INSUNITS code, using the selected foot definition for feet.
/// Unknown or unitless codes return zero.
[[nodiscard]] double MetersPerInsUnit(int insUnits, bool usSurveyFoot);

/// Parse a typed linear measurement into drawing units.
///
/// Accepts plain decimals/scientific numbers (`5.5`, `-12`, `.5`), fractions and mixed numbers
/// (`1/2`, `8 1/2`, `8-1/2`), and feet/inches variations (`5'8"`, `5' 8"`, `5'-8"`, `5' 8 1/2"`,
/// `5'-8-1/2"`, `5'8`, `5'`, `5.5'`, `8"`, `8 1/2"`, `250 ft`, `8 in`, plus negative forms and
/// typographic prime/quote/dash marks).
///
/// Explicit feet/inches convert into \p insUnits (1=Inches, 2=Feet, 4=Millimeters, 6=Meters;
/// 0/unknown defaults to Feet). Plain numbers and unitless fractions are already in drawing units.
/// Returns false without modifying \p outValue on malformed or non-finite input.
[[nodiscard]] bool ParseLinearMeasurement(std::string_view raw, double* outValue,
                                          int insUnits = 2, bool usSurveyFoot = false);

}  // namespace GoSurvey::Core

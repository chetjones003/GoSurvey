#pragma once

#include <GoSurvey/Geometry/brep.hpp>
#include <GoSurvey/Math/ray3d.hpp>
#include <GoSurvey/Math/ucs.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

/// The rolled steel shapes that are drawn as solids: those of the AISC tables (issue #1953), and European HE and IPE (issue
/// #1988). Fillets and the slope of S and C flanges are left out.
enum class SteelFamily : std::uint8_t { WideFlange, Channel, Angle, Tube };
/// Whose tables. Some sizes of one are a tenth of an inch from a size of the other, so they are kept apart.
enum class SteelStandard : std::uint8_t { Aisc, European };

struct StandardSteelShape {
  std::string name;  ///< such as `W12x26`, `HSS6x4x1/4` or `HEB200`
  SteelFamily family = SteelFamily::WideFlange;
  double depth = 0.0;   ///< in feet, as all of these
  double width = 0.0;   ///< of the flanges; an angle's other leg
  double web = 0.0;     ///< thickness; an angle's or tube's wall
  double flange = 0.0;  ///< thickness
};

[[nodiscard]] const std::vector<StandardSteelShape>& StandardSteelShapes(SteelStandard standard);
/// The shape of \p standard called \p name (any case), or nullptr.
[[nodiscard]] const StandardSteelShape* FindStandardSteelShape(std::string_view name, SteelStandard standard);

/// The corners of its outside in order, counter-clockwise, in x and y about the middle of its width and depth; z is 0. The
/// depth is along y. A channel's web is on the left, and an angle's legs meet at the lower left.
[[nodiscard]] std::vector<ray3d::Vec3> SteelOutline(const StandardSteelShape& shape);

/// A member of \p shape that starts at the origin of \p frame and is \p length long along its Z. Tube is hollow.
[[nodiscard]] bool MakeSteelMember(const StandardSteelShape& shape, const ucs::Ucs& frame, double length, brep::Solid* out,
                                   brep::Problem* outWhy);

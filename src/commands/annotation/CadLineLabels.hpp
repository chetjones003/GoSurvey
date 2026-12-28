#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct AppCommandState;

/// Line labels (issue #1816): Civil 3D's Add Labels ▸ Line and Curve ▸ Single Segment. A label is an
/// MTEXT linked to its LINE or polyline segment by the line's stable id (CadAnnotation::lineLabel),
/// so it follows the line: \ref RefreshLineLabels rewrites its text and position whenever the drawing
/// changes and erases it when the line is gone.

/// The line label styles, numbered from 1 in the order Civil 3D lists them (0 = not a line label).
enum class LineLabelStyle : std::uint8_t {
  BearingAndDistance = 1,
  BearingOnly,
  BearingOverDistance,
  DistanceOnly,
  GeodeticAzimuthOverDistance,
  GeodeticBearingOverDistance,
  GradeOnly,
  GradeOverDistance,
  GridAzimuthOverDistance,
  GridBearingOverDistance,
  SlopeOnly,
  SlopeOverDistance,
};
inline constexpr int kLineLabelStyleCount = 12;

/// "Bearing over Distance" and so on, for style 1..kLineLabelStyleCount; "" otherwise.
[[nodiscard]] const char* LineLabelStyleName(int style);
/// The style named \p name (case and spaces ignored) or numbered \p name; 0 when there is none.
[[nodiscard]] int FindLineLabelStyle(const std::string& name);

/// A length as labels show it, to \p decimals: with a foot mark, or its unit's abbreviation.
[[nodiscard]] std::string LineLabelDistanceText(const AppCommandState& st, double length, int decimals);

/// The label text of style \p style for the segment from \p a to \p b (LOCAL x, y, z). Two lines,
/// split by '\n', for the "over" styles.
[[nodiscard]] std::string LineLabelText(const AppCommandState& st, int style, const double a[3], const double b[3]);

/// Labels the LINE or straight polyline segment nearest the LOCAL point (x, y) with \p style. False,
/// with the reason in \p log, when there is nothing to label there.
bool AddLineLabelAt(AppCommandState& st, double localX, double localY, int style, std::vector<std::string>& log);

/// Keeps every line label on its line: text, position and angle follow the segment, a label moved
/// along its line keeps its new place, and a label whose line or segment is gone is erased. Call it
/// before saving, so the file holds what the drawing shows.
void RefreshLineLabels(AppCommandState& st);
/// The same, from the paint loop: does nothing when \p renderRevision has not changed since the last call.
void RefreshLineLabels(AppCommandState& st, std::uint64_t renderRevision);

/// ADDLINELABELS [<style>]: pick lines to label until Enter or ESC.
void RunAddLineLabels(AppCommandState& st, const std::string& args, std::vector<std::string>& log);

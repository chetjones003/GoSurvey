#include "DwgIo.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace {

struct LossName {
  std::string_view label;  ///< A class name without its AECC_, AEC_ or AECS_ prefix, or a whole other label.
  std::string_view name;
};

constexpr std::string_view kOther = "styles, settings and other Civil 3D data";
constexpr std::string_view kPipes = "pipes, fittings and structures";
constexpr std::string_view kTables = "Civil 3D tables";
constexpr std::string_view kLabels = "Civil 3D labels";

constexpr std::array<LossName, 19> kCivilNames{{
    {"COGO_POINT", "survey points (COGO points)"},
    {"POINT_PG", "point groups"},
    {"FEATURE_LINE", "feature lines"},
    {"PARCEL", "parcels"},
    {"GRADING", "gradings"},
    {"CORRIDOR", "corridors"},
    {"ALIGNMENT", "alignments"},
    {"PROFILE", "profiles"},
    {"VALIGNMENT", "profiles"},
    {"PROFILE_VIEW", "profile views"},
    {"SAMPLE_LINE", "sample lines"},
    {"SECTION", "sections"},
    {"SECTION_VIEW", "section views"},
    {"PIPE", kPipes},
    {"PRESSURE_PIPE", kPipes},
    {"FITTING", kPipes},
    {"APPURTENANCE", kPipes},
    {"STRUCTURE", kPipes},
    {"CATCHMENT_AREA", "catchments"},
}};

/// Families with many classes, by the end of the class name.
constexpr std::array<LossName, 5> kCivilFamilies{{
    {"_LABEL", kLabels},
    {"_LABEL_GROUP", kLabels},
    {"_LABELING", kLabels},
    {"_TABLE", kTables},
    {"_SURFACE", "surfaces"},
}};

constexpr std::array<LossName, 3> kTableNames{{
    {"ACAD_TABLE", "AutoCAD tables"},
    {"ACAD_TABLE (saved as grid and text)", "AutoCAD tables (saved as lines and text)"},
    {"ACAD_TABLE cell formatting or rich content", "AutoCAD tables with cell formatting that can change"},
}};

template <std::size_t N>
std::string_view NameIn(const std::array<LossName, N>& names, std::string_view label) {
  const auto found = std::find_if(names.begin(), names.end(), [label](const LossName& row) { return row.label == label; });
  return found == names.end() ? std::string_view{} : found->name;
}

std::string_view CivilName(std::string_view className) {
  if (className.rfind("DISP", 0) == 0)  // how a kind of object is displayed, not an object of that kind
    return kOther;
  if (const std::string_view name = NameIn(kCivilNames, className); !name.empty())
    return name;
  for (const LossName& family : kCivilFamilies)
    if (className.size() > family.label.size() &&
        className.substr(className.size() - family.label.size()) == family.label)
      return family.name;
  return kOther;
}

std::string_view PlainName(std::string_view label) {
  for (const std::string_view prefix : {"AECC_", "AECS_", "AEC_"})
    if (label.rfind(prefix, 0) == 0)
      return CivilName(label.substr(prefix.size()));
  const std::string_view table = NameIn(kTableNames, label);
  return table.empty() ? label : table;
}

}  // namespace

std::vector<DwgExportLoss> DescribeDwgExportLosses(const std::vector<DwgExportLoss>& losses) {
  std::vector<DwgExportLoss> out;
  for (const DwgExportLoss& loss : losses) {
    const std::string_view name = PlainName(loss.label);
    const auto same = std::find_if(out.begin(), out.end(), [name](const DwgExportLoss& row) { return row.label == name; });
    if (same == out.end())
      out.push_back({std::string(name), loss.count});
    else
      same->count += loss.count;
  }
  std::stable_partition(out.begin(), out.end(), [](const DwgExportLoss& row) { return row.label != kOther; });
  return out;
}

std::string DwgLossText(const std::vector<DwgExportLoss>& losses, const char* separator) {
  std::string text;
  for (const DwgExportLoss& loss : losses)
    text += (text.empty() ? "" : separator) + std::to_string(loss.count) + " " + loss.label;
  return text;
}

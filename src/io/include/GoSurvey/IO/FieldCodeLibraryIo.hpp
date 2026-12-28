#pragma once

// Pure JSON persistence for Field-to-Finish code libraries (issue #1860):
// drawing payload, project .gsproj settingsJson, and user default file (`gosurvey-field-codes.json`).
// Takes explicit paths so callers supply OS locations and tests drive it against temp folders.

#include <GoSurvey/Survey/FieldToFinish.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace f2fio {

/// "Off", "Hard" or "Soft": how an \ref GoSurvey::Survey::f2f::ArcFit is written to files.
[[nodiscard]] const char* ArcFitName(GoSurvey::Survey::f2f::ArcFit fit);
/// Reads \ref ArcFitName back, case and spaces ignored; anything else is Off.
[[nodiscard]] GoSurvey::Survey::f2f::ArcFit ArcFitFromName(std::string_view name);

enum class CodeLibraryImportFormat {
  Auto = 0,
  GoSurveyJson,
  GoSurveyXlsx,
  CarlsonFld,
  Civil3dFigurePrefixXml,
  Civil3dLineworkXml,
  Civil3dDescKeyXml,
  Civil3dDescKeyCsv,
};

struct CodeLibraryImportResult {
  GoSurvey::Survey::f2f::FieldCodeLibrary library;
  std::string detectedFormat;
  std::size_t importedCount = 0;
  std::size_t skippedCount = 0;
  std::vector<std::string> warnings;
};

/// Imports a Field-to-Finish code library from Excel `.xlsx`, Carlson `.fld`, Civil 3D `.fdb_x` / `.f2f_x` /
/// Description Key XML or CSV, GoSurvey CSV, or GoSurvey `.json`.
[[nodiscard]] bool ImportCodeLibraryFile(const std::filesystem::path& file, CodeLibraryImportResult* out,
                                         std::string* err = nullptr,
                                         CodeLibraryImportFormat format = CodeLibraryImportFormat::Auto);

/// Exports a FieldCodeLibrary to a multi-sheet Excel `.xlsx` workbook (`Field Codes` + `Instructions`)
/// compatible with Microsoft Excel and Google Sheets.
[[nodiscard]] bool ExportLibraryToXlsxFile(const std::filesystem::path& file,
                                           const GoSurvey::Survey::f2f::FieldCodeLibrary& lib,
                                           std::string* err = nullptr);

/// Exports a FieldCodeLibrary to a UTF-8 CSV template (`Code,Kind,Layer,...`) ready for Google Sheets or Excel.
[[nodiscard]] bool ExportLibraryToCsvFile(const std::filesystem::path& file,
                                          const GoSurvey::Survey::f2f::FieldCodeLibrary& lib,
                                          std::string* err = nullptr);

/// Pure text variant of ImportCodeLibraryFile for unit tests and in-memory buffers.
[[nodiscard]] bool ImportCodeLibraryText(std::string_view text, std::string_view filenameHint,
                                         CodeLibraryImportResult* out, std::string* err = nullptr,
                                         CodeLibraryImportFormat format = CodeLibraryImportFormat::Auto);

/// Merges \p src entries into \p dst (updating existing entries matched case-insensitively by code,
/// appending new ones). Returns the total number of entries added or updated.
std::size_t MergeFieldCodeLibraries(GoSurvey::Survey::f2f::FieldCodeLibrary& dst,
                                    const GoSurvey::Survey::f2f::FieldCodeLibrary& src);

/// Serializes a FieldCodeLibrary to compact JSON text.
[[nodiscard]] std::string LibraryToJsonString(const GoSurvey::Survey::f2f::FieldCodeLibrary& lib);

/// Parses a FieldCodeLibrary from JSON text. Returns false with \p err on malformed JSON.
[[nodiscard]] bool LibraryFromJsonString(const std::string& jsonText,
                                         GoSurvey::Survey::f2f::FieldCodeLibrary* out,
                                         std::string* err = nullptr);

/// Reads a standalone code-library JSON file (e.g. `gosurvey-field-codes.json`).
[[nodiscard]] bool LoadLibraryFile(const std::filesystem::path& file,
                                   GoSurvey::Survey::f2f::FieldCodeLibrary* out,
                                   std::string* err = nullptr);

/// Atomic write of a standalone code-library JSON file.
[[nodiscard]] bool SaveLibraryFile(const std::filesystem::path& file,
                                   const GoSurvey::Survey::f2f::FieldCodeLibrary& lib,
                                   std::string* err = nullptr);

/// Reads the optional "fieldToFinishLibrary" object from a `.gsproj` `settingsJson` string.
[[nodiscard]] std::optional<GoSurvey::Survey::f2f::FieldCodeLibrary> ReadProjectLibrary(
    const std::string& projectSettingsJson);

/// Writes or replaces "fieldToFinishLibrary" inside a `.gsproj` `settingsJson` string,
/// preserving all other keys verbatim.
[[nodiscard]] std::string WriteProjectLibrary(const std::string& existingProjectSettingsJson,
                                              const GoSurvey::Survey::f2f::FieldCodeLibrary& lib);

/// Seeds a new drawing's code library using the agreed layering:
/// Project `.gsproj` library (if present) -> User default file (if present) -> Built-in DefaultFieldCodeLibrary().
[[nodiscard]] GoSurvey::Survey::f2f::FieldCodeLibrary SeedLibraryForNewDrawing(
    const std::string& projectSettingsJson, const std::filesystem::path& userDefaultFile);

}  // namespace f2fio

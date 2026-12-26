#pragma once

// Pure JSON persistence for Field-to-Finish code libraries (issue #1860):
// drawing payload, project .gsproj settingsJson, and user default file (`gosurvey-field-codes.json`).
// Takes explicit paths so callers supply OS locations and tests drive it against temp folders.

#include <GoSurvey/Survey/FieldToFinish.hpp>

#include <filesystem>
#include <optional>
#include <string>

namespace f2fio {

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

#pragma once

#include <GoSurvey/Survey/RawObservations.hpp>

#include <filesystem>
#include <string>

namespace GoSurvey::IO::rawobs {

/// Parses a Carlson SurvCE/SurvPC / TDS `.rw5` raw data file into a full drawing-owned
/// \ref GoSurvey::Survey::rawobs::RawObservationBook (issue #1861).
///
/// Supports both pure radial topo RW5 files (`OC` + `BK` + `LS` + `SS`) and multi-setup
/// traverse + sideshot files (`TR`, `FD`/`FR`, `BD`/`BR`, `SP`, `GS`), converting all
/// linear quantities into \p targetMetersPerUnit (the drawing's INSUNITS).
[[nodiscard]] bool ImportRw5RawObservationsFile(const std::filesystem::path& path,
                                                double targetMetersPerUnit,
                                                GoSurvey::Survey::rawobs::RawObservationBook* outBook,
                                                std::string* outError = nullptr);

/// Parses RW5 text directly from memory (useful for unit tests and previews).
[[nodiscard]] bool ImportRw5RawObservationsText(const std::string& rw5Text,
                                                const std::string& sourceFileName,
                                                double targetMetersPerUnit,
                                                GoSurvey::Survey::rawobs::RawObservationBook* outBook,
                                                std::string* outError = nullptr);

}  // namespace GoSurvey::IO::rawobs

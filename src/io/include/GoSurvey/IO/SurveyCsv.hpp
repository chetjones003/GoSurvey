#pragma once
// Public IO seam for survey CSV point file import/export and linked point-file reading.

#include <optional>
#include <string>
#include <vector>

struct AppCommandState;
struct SurveyPoint;

enum class SurveyCsvLayout {
  PENZD_PN, ///< P,N,E,Z,D
  PENZD_PE, ///< P,E,N,Z,D
  NEZ,
  ENZ,
};

SurveyCsvLayout SurveyCsvLayoutFromUiIndex(int idx);
void SurveyCsvRefreshImportPreview(AppCommandState& st);
bool SurveyCsvImportFile(AppCommandState& st, std::vector<std::string>& log,
                         std::optional<bool> autoF2fOverride = std::nullopt);

struct SurveyFilePoint {
  double easting = 0.0;
  double northing = 0.0;
  double  elevation = 0.0;
};

/// Reads a point file as survey points in WORLD coordinates, with no drawing (#1931). A row that cannot be read is
/// skipped and counted. Files without point numbers are numbered from 1.
bool SurveyCsvReadPoints(const char* pathUtf8, SurveyCsvLayout layout, bool skipFirstRow,
                         std::vector<SurveyPoint>* out, int* skippedOut, std::string* errorOut);

/// A first guess at how a point file is laid out, from its header or its first row. Northing before easting
/// unless the header says otherwise, so show the user what was assumed.
void SurveyCsvGuessLayout(const char* pathUtf8, SurveyCsvLayout* layout, bool* hasHeader);

bool SurveyCsvReadPointsOnly(const char* pathUtf8, SurveyCsvLayout layout, bool skipFirstRow,
                             std::vector<SurveyFilePoint>* out, int* skippedOut, std::string* errorOut);
/// Writes survey points in WORLD coordinates to a point file, with no drawing (#1931).
bool SurveyCsvWritePoints(const char* pathUtf8, SurveyCsvLayout layout, bool writeHeader,
                          const std::vector<SurveyPoint>& worldPoints, std::string* errorOut);

bool SurveyCsvExportFile(AppCommandState& st, std::vector<std::string>& log);

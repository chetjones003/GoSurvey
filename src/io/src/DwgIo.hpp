#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <vector>

struct AppCommandState;

// DWG interchange via GNU LibreDWG (REQ-170 / ADR-041). File Import/Export does not use ODA
// File Converter or AutoCAD for read/write. Save targets R2000 through R2018 (user picks at
// export; D-2026-10-01-f). R2007 is omitted (separate container; features exist in R2010+).
// FindDwgConverter remains for 3D solid tessellation only (not File DWG).

/// DWG save format the user chose in the Export DWG dialog (issue #600, extended R2018).
enum class DwgSaveVersion {
  R2000 = 0,
  R2004 = 1,
  R2010 = 2,
  R2013 = 3,
  R2018 = 4,
};

/// True when save uses R2004+ entity colour/transparency encoding (truecolor ENC, etc.).
bool DwgSaveVersionUsesR2004Features(DwgSaveVersion version);

/// True when GEODATA should use the R2010+ class layout (version 2 fields).
bool DwgSaveVersionUsesR2010Geodata(DwgSaveVersion version);

/// One row in the Export DWG version list (selectable or "coming later").
struct DwgExportFormatRow {
  const char* displayName;  ///< e.g. "AutoCAD 2004"
  const char* acTag;        ///< six-char magic, e.g. "AC1018"
  DwgSaveVersion version;   ///< meaningful only when \c selectable
  bool selectable;
};

/// Menu order for the export dialog; non-selectable rows are shown disabled.
const DwgExportFormatRow* DwgExportFormatRows(size_t* outCount);

const char* DwgSaveVersionAcTag(DwgSaveVersion version);
const char* DwgSaveVersionDisplayName(DwgSaveVersion version);

enum class DwgConverterKind {
  None = 0,
  OdaFileConverter,
  AutoCadCore,
};

struct DwgConverter {
  DwgConverterKind kind = DwgConverterKind::None;
  std::string exePath;
  std::string displayName;
  bool available() const { return kind != DwgConverterKind::None; }
};

const DwgConverter& FindDwgConverter(bool forceRescan = false);
std::string DwgVersionNameFromTag(const std::string& tag6);
std::string DwgVersionName(const char* pathUtf8);

bool ImportDwgFile(AppCommandState& st, const char* pathUtf8, std::vector<std::string>& log,
                   bool* hasPdfPlacements = nullptr);
bool ExportDwgFile(const AppCommandState& st, const char* pathUtf8, std::vector<std::string>& log);

/// Append the GoSurvey JSON trailer to an on-disk DWG (LibreDWG bytes only). Used by ExportDwgFile;
/// exposed for regression tests of the locked-file retry path (issue #167).
bool AppendGoSurveyPayloadToDwgFile(const char* pathUtf8, const AppCommandState& st,
                                    std::vector<std::string>& log);

/// REQ-175: Open/Save a DWG or ASCII DXF drawing path. `.dwg` carries the payload when present. Legacy standalone
/// `.gs` paths are rejected because issue #264 retired that file format. The payload JSON remains
/// internal to the DWG trailer and template serializer.
bool OpenDrawingDocument(AppCommandState& st, const char* pathUtf8, std::vector<std::string>& log,
                         bool* hasPdfPlacements = nullptr);
inline constexpr char kBeditDrawingSaveRefusal[] =
    "BEDIT is active: the temporary editor model replaced the drawing model. Run BCLOSE to return to the drawing before saving.";
/// Issue #1193: the one guard every drawing Save / Save As route asks before it persists anything.
/// Null when the active model is the user's drawing; otherwise the refusal to show, naming the mode
/// whose model-store swap replaced the drawing and how to return to it.
const char* DrawingSaveRefusal(const AppCommandState& st);
/// Overwriting a DWG with unsupported source objects requires confirmation from the caller.
bool SaveDrawingDocument(const AppCommandState& st, const char* pathUtf8, std::vector<std::string>& log,
                         bool confirmedDwgLoss = false);
/// A copy of every AppCommandState field the DWG writer reads, for SaveDrawingDocument on a worker
/// thread while the user keeps editing. A field the writer starts reading must be copied here too.
std::shared_ptr<const AppCommandState> CaptureDwgSaveInput(const AppCommandState& st, DwgSaveVersion version);

/// REQ-378 (#696 P5): copies the DWG at \p srcUtf8 to \p dstUtf8 byte for byte, except that its
/// GoSurvey trailer (if any) is replaced by one built from \p st. The source is only read. Written
/// beside the target and renamed, so a failure leaves no partial file.
bool CopyDwgWithGoSurveyPayload(const char* srcUtf8, const char* dstUtf8, const AppCommandState& st,
                                std::vector<std::string>& log);

/// Trailer JSON for SAMEFILE (ADR-044 (e)). Empty if this is not a GoSurvey DWG.
bool TryGoSurveyDwgPayloadFromBytes(std::string_view fileBytes, std::string& jsonOut);
/// True when the DWG at \p pathUtf8 ends with a GoSurvey trailer, so GoSurvey wrote it. Reads only the footer.
bool DwgFileHasGoSurveyPayload(const char* pathUtf8);

/// One entity class (or degradation) that DWG save will drop or alter, with how many objects it
/// affects (REQ-170 / REQ-201, issue #614). \c label reads naturally after "drops" / "will alter",
/// e.g. "12 survey points" or "40 colours (rounded to the nearest AutoCAD index colour)".
struct DwgExportLoss {
  std::string label;
  int count = 0;
};

/// Scans the drawing and reports exactly what \ref ExportLibreCadFile (DWG only — `asDxf=false`)
/// will drop or degrade, computed from what the drawing actually contains rather than a fixed
/// list. Empty when nothing is lost. The "Export DWG" warning dialog and the save log both render
/// from this one list, so they cannot disagree, and a loss disappears from both the moment the
/// gap it names is fixed.
std::vector<DwgExportLoss> ComputeDwgExportLosses(const AppCommandState& st);
std::vector<DwgExportLoss> ComputeDwgExportLosses(const AppCommandState& st, DwgSaveVersion version);

/// Reports unsupported source objects and source object data lost in the requested output version.
std::vector<DwgExportLoss> ComputeDwgSourceExportLosses(const AppCommandState& st, DwgSaveVersion version);

/// \p losses for a person to read: Civil 3D and Architecture class names become plain names ("feature lines"), one line
/// each, with styles and unnamed data last. Every other label is kept.
std::vector<DwgExportLoss> DescribeDwgExportLosses(const std::vector<DwgExportLoss>& losses);

/// "4 feature lines, 1 surfaces": each count and label, with \p separator between them.
std::string DwgLossText(const std::vector<DwgExportLoss>& losses, const char* separator);

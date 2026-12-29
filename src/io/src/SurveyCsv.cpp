#include "SurveyCsv.hpp"
#include <GoSurvey/Core/NumFormat.hpp>

#include "CadCommands.hpp"
#include "CadCoordinateFrame.hpp"
#include "SurveyCsvValidate.hpp"
#include "GoSurvey/Survey/FieldReplay.hpp"
#include "GoSurvey/Survey/SurveyPointRecords.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <limits>
#include <stdexcept>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <system_error>
#include <unordered_set>

#include <filesystem>

namespace fs = std::filesystem;

namespace {

std::string Trim(std::string s) {
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())))
    s.erase(s.begin());
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))
    s.pop_back();
  return s;
}

std::vector<std::string> SplitCsvLine(const std::string& line) {
  std::vector<std::string> out;
  std::string cur;
  bool inQuotes = false;
  for (size_t i = 0; i < line.size(); ++i) {
    const char c = line[i];
    if (inQuotes) {
      if (c == '"') {
        if (i + 1 < line.size() && line[i + 1] == '"') {
          cur.push_back('"');
          ++i;
        } else {
          inQuotes = false;
        }
      } else {
        cur.push_back(c);
      }
    } else {
      if (c == '"')
        inQuotes = true;
      else if (c == ',') {
        out.push_back(cur);
        cur.clear();
      } else {
        cur.push_back(c);
      }
    }
  }
  out.push_back(cur);
  return out;
}

bool ParseIntStrict(const std::string& cell, int* out) {
  const std::string t = Trim(cell);
  if (t.empty())
    return false;
  char* end = nullptr;
  errno = 0;
  const long v = std::strtol(t.c_str(), &end, 10);
  if (errno == ERANGE || v < std::numeric_limits<int>::min() || v > std::numeric_limits<int>::max()) return false;
  if (!end || end != t.c_str() + static_cast<std::ptrdiff_t>(t.size()))
    return false;
  *out = static_cast<int>(v);
  return true;
}

bool ParseDoubleStrict(const std::string& cell, double* out) {
  const std::string t = Trim(cell);
  if (t.empty())
    return false;
  char* end = nullptr;
  const double v = std::strtod(t.c_str(), &end);
  if (!end || end != t.c_str() + static_cast<std::ptrdiff_t>(t.size()))
    return false;
  if (!std::isfinite(v))
    return false;
  *out = v;
  return true;
}

int MaxSurveyPointId(const std::vector<SurveyPoint>& pts) {
  int m = 0;
  for (const auto& p : pts)
    m = std::max(m, p.id);
  return m;
}

bool LayoutHasPointId(SurveyCsvLayout layout) {
  return layout == SurveyCsvLayout::PENZD_PN || layout == SurveyCsvLayout::PENZD_PE;
}

std::string CsvEscapeField(const std::string& s) {
  bool need = false;
  for (char c : s) {
    if (c == ',' || c == '"' || c == '\n' || c == '\r') {
      need = true;
      break;
    }
  }
  if (!need)
    return s;
  std::string o = "\"";
  for (char c : s) {
    if (c == '"')
      o += "\"\"";
    else
      o += c;
  }
  o += '"';
  return o;
}

bool OpenInput(const char* path, std::ifstream* out) {
  out->open(fs::u8path(std::string(path)), std::ios::binary);
  if (!*out) return false;
  char prefix[3]{};
  out->read(prefix, 3);
  const bool bom = out->gcount() == 3 && static_cast<unsigned char>(prefix[0]) == 0xef &&
      static_cast<unsigned char>(prefix[1]) == 0xbb && static_cast<unsigned char>(prefix[2]) == 0xbf;
  out->clear(); out->seekg(bom ? 3 : 0);
  return static_cast<bool>(*out);
}

bool IsUtf8(const std::string& s) {
  for (size_t i = 0; i < s.size();) {
    const auto c = static_cast<unsigned char>(s[i]);
    const size_t n = c < 0x80 ? 1 : c >= 0xc2 && c < 0xe0 ? 2 : (c & 0xf0) == 0xe0 ? 3 : c >= 0xf0 && c < 0xf5 ? 4 : 0;
    if (n == 0 || i + n > s.size())
      return false;
    unsigned code = n == 1 ? c : c & (0xffu >> (n + 1));
    for (size_t k = 1; k < n; ++k) {
      const auto next = static_cast<unsigned char>(s[i + k]);
      if ((next & 0xc0) != 0x80)
        return false;
      code = (code << 6) | (next & 0x3fu);
    }
    if ((n == 3 && (code < 0x800 || (code >= 0xd800 && code < 0xe000))) || (n == 4 && (code < 0x10000 || code > 0x10ffff)))
      return false;
    i += n;
  }
  return true;
}

/// Reads one line as UTF-8. Data collectors often write descriptions in Windows-1252 instead, and text that is
/// not UTF-8 cannot be saved in a project.
bool NextLine(std::istream& in, std::string* line) {
  if (!std::getline(in, *line))
    return false;
  if (IsUtf8(*line))
    return true;
  // What 0x80-0x9f stand for in Windows-1252; the five it leaves undefined become a question mark.
  static constexpr unsigned kHigh[32] = {0x20ac, '?',    0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021, 0x02c6, 0x2030, 0x0160,
                                         0x2039, 0x0152, '?',    0x017d, '?',    '?',    0x2018, 0x2019, 0x201c, 0x201d, 0x2022,
                                         0x2013, 0x2014, 0x02dc, 0x2122, 0x0161, 0x203a, 0x0153, '?',    0x017e, 0x0178};
  std::string out;
  out.reserve(line->size() + 8);
  for (const char ch : *line) {
    const auto c = static_cast<unsigned char>(ch);
    const unsigned code = c >= 0x80 && c < 0xa0 ? kHigh[c - 0x80] : c;
    if (code < 0x80) {
      out += static_cast<char>(code);
    } else if (code < 0x800) {
      out += static_cast<char>(0xc0 | (code >> 6));
      out += static_cast<char>(0x80 | (code & 0x3f));
    } else {
      out += static_cast<char>(0xe0 | (code >> 12));
      out += static_cast<char>(0x80 | ((code >> 6) & 0x3f));
      out += static_cast<char>(0x80 | (code & 0x3f));
    }
  }
  *line = std::move(out);
  return true;
}

void SplitLines(const std::string& blob, std::vector<std::string>* lines) {
  lines->clear();
  std::string cur;
  for (unsigned char uc : blob) {
    const char c = static_cast<char>(uc);
    if (c == '\r')
      continue;
    if (c == '\n') {
      lines->push_back(cur);
      cur.clear();
    } else {
      cur.push_back(c);
    }
  }
  lines->push_back(cur);
}

bool ReadFileContents(const char* path, std::string* blob, std::vector<std::string>* log) {
  std::ifstream f;
  if (!OpenInput(path, &f)) {
    if (log)
      log->push_back(std::string("Could not open file: ") + path);
    return false;
  }
  std::string content((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  if (f.bad()) return false;
  *blob = std::move(content);
  return true;
}

struct ParseOutcome {
  bool ok = false;
  std::string err;
  SurveyPoint pt{};
  // World-space coordinates as read from the file, in full double precision. Survey points are stored
  // in *local* space (world − worldDocumentOrigin), so the importer converts these before storing.
  double worldE = 0.0;
  double worldN = 0.0;
};

struct CsvTimeColumns {
  int timestampCol = -1;
  int dateCol = -1;
  int timeCol = -1;
};

CsvTimeColumns DetectCsvTimeColumns(const std::vector<std::string>& headerCells, SurveyCsvLayout layout) {
  CsvTimeColumns cols;
  // Scan immediately after mandatory coordinate fields (P,N,E -> 3; N,E -> 2) so files without
  // an optional description column (e.g. P,N,E,Z,Timestamp) are detected cleanly.
  const std::size_t startCol = LayoutHasPointId(layout) ? 3u : 2u;
  for (std::size_t i = startCol; i < headerCells.size(); ++i) {
    std::string h = Trim(headerCells[i]);
    std::transform(h.begin(), h.end(), h.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (h == "timestamp" || h == "datetime" || h == "date_time" || h == "date/time" ||
        h == "captured" || h == "captured_at" || h == "collected" || h == "collected_at" ||
        h == "utc" || h == "local_time") {
      if (cols.timestampCol < 0) cols.timestampCol = static_cast<int>(i);
    } else if (h == "date" || h == "shot_date") {
      if (cols.dateCol < 0) cols.dateCol = static_cast<int>(i);
    } else if (h == "time" || h == "shot_time") {
      if (cols.timeCol < 0) cols.timeCol = static_cast<int>(i);
    }
  }
  return cols;
}

std::string ExtractCsvRowTimestampIso(const std::vector<std::string>& cells, SurveyCsvLayout layout,
                                      const CsvTimeColumns& cols, bool* usedDescSlotOut = nullptr) {
  if (usedDescSlotOut) *usedDescSlotOut = false;
  const int descCol = LayoutHasPointId(layout) ? 4 : -1;
  std::string iso;
  if (cols.timestampCol >= 0 && static_cast<std::size_t>(cols.timestampCol) < cells.size()) {
    if (GoSurvey::Survey::ParseFieldTimestampIso(cells[static_cast<std::size_t>(cols.timestampCol)], {}, &iso)) {
      if (usedDescSlotOut && cols.timestampCol == descCol) *usedDescSlotOut = true;
      return iso;
    }
  }
  if (cols.dateCol >= 0 && cols.timeCol >= 0 &&
      static_cast<std::size_t>(cols.dateCol) < cells.size() &&
      static_cast<std::size_t>(cols.timeCol) < cells.size()) {
    std::string ymd;
    if (GoSurvey::Survey::ExtractFieldDateYmd(cells[static_cast<std::size_t>(cols.dateCol)], &ymd) &&
        GoSurvey::Survey::ParseFieldTimestampIso(cells[static_cast<std::size_t>(cols.timeCol)], ymd, &iso)) {
      if (usedDescSlotOut && (cols.dateCol == descCol || cols.timeCol == descCol)) *usedDescSlotOut = true;
      return iso;
    }
  }
  if (cols.timeCol >= 0 && static_cast<std::size_t>(cols.timeCol) < cells.size()) {
    if (GoSurvey::Survey::ParseFieldTimestampIso(cells[static_cast<std::size_t>(cols.timeCol)], {}, &iso)) {
      if (usedDescSlotOut && cols.timeCol == descCol) *usedDescSlotOut = true;
      return iso;
    }
  }
  // Auto-detect an unlabelled trailing full date+time column (starting at col 4 for PENZD if desc is omitted,
  // or col 3 for NEZ/ENZ).
  const std::size_t startCol = LayoutHasPointId(layout) ? 4u : 3u;
  for (std::size_t i = startCol; i < cells.size(); ++i) {
    if (GoSurvey::Survey::ParseFieldTimestampIso(cells[i], {}, &iso)) {
      if (usedDescSlotOut && static_cast<int>(i) == descCol) *usedDescSlotOut = true;
      return iso;
    }
  }
  return {};
}

ParseOutcome ParseDataRow(const std::vector<std::string>& cells, SurveyCsvLayout layout, bool hasIdColumn,
                          int* autoIdCounter, const CsvTimeColumns* timeCols = nullptr) {
  ParseOutcome o;
  // REQ-041: elevation (Z) and the trailing description are optional. The required
  // minimum is the ID (if present) plus the two horizontal coordinates: P,N,E for the
  // PENZD layouts, N,E (or E,N) for NEZ/ENZ. A missing Z defaults to 0; a missing
  // description is empty. A Z that *is* present but unparseable is still an error.
  const size_t need = hasIdColumn ? 3 : 2;
  if (cells.size() < need) {
    o.err = "too few columns (need " + std::to_string(need) + ", got " + std::to_string(cells.size()) + ")";
    return o;
  }

  double n = 0.0;
  double e = 0.0;
  double z = 0.0;
  std::string desc;

  if (layout == SurveyCsvLayout::PENZD_PN) {
    if (!ParseIntStrict(cells[0], &o.pt.id)) {
      o.err = "P (ID) is not a valid integer";
      return o;
    }
    if (!ParseDoubleStrict(cells[1], &n)) {
      o.err = "N (northing) is not a valid number";
      return o;
    }
    if (!ParseDoubleStrict(cells[2], &e)) {
      o.err = "E (easting) is not a valid number";
      return o;
    }
    if (cells.size() > 3 && !Trim(cells[3]).empty() && !ParseDoubleStrict(cells[3], &z)) {
      o.err = "Z is not a valid number";
      return o;
    } // else z stays 0 — no elevation provided defaults to 0
    desc = cells.size() > 4 ? Trim(cells[4]) : std::string();
  } else if (layout == SurveyCsvLayout::PENZD_PE) {
    if (!ParseIntStrict(cells[0], &o.pt.id)) {
      o.err = "P (ID) is not a valid integer";
      return o;
    }
    if (!ParseDoubleStrict(cells[1], &e)) {
      o.err = "E (easting) is not a valid number";
      return o;
    }
    if (!ParseDoubleStrict(cells[2], &n)) {
      o.err = "N (northing) is not a valid number";
      return o;
    }
    if (cells.size() > 3 && !Trim(cells[3]).empty() && !ParseDoubleStrict(cells[3], &z)) {
      o.err = "Z is not a valid number";
      return o;
    } // else z stays 0 — no elevation provided defaults to 0
    desc = cells.size() > 4 ? Trim(cells[4]) : std::string();
  } else if (layout == SurveyCsvLayout::NEZ) {
    if (!autoIdCounter) {
      o.err = "internal: missing auto ID";
      return o;
    }
    if (*autoIdCounter == std::numeric_limits<int>::max()) { o.err = "Point numbers exhausted"; return o; }
    o.pt.id = (*autoIdCounter)++;
    if (!ParseDoubleStrict(cells[0], &n)) {
      o.err = "N (northing) is not a valid number";
      return o;
    }
    if (!ParseDoubleStrict(cells[1], &e)) {
      o.err = "E (easting) is not a valid number";
      return o;
    }
    if (cells.size() > 2 && !Trim(cells[2]).empty() && !ParseDoubleStrict(cells[2], &z)) {
      o.err = "Z is not a valid number";
      return o;
    } // else z stays 0 — no elevation provided defaults to 0
  } else if (layout == SurveyCsvLayout::ENZ) {
    if (!autoIdCounter) {
      o.err = "internal: missing auto ID";
      return o;
    }
    if (*autoIdCounter == std::numeric_limits<int>::max()) { o.err = "Point numbers exhausted"; return o; }
    o.pt.id = (*autoIdCounter)++;
    if (!ParseDoubleStrict(cells[0], &e)) {
      o.err = "E (easting) is not a valid number";
      return o;
    }
    if (!ParseDoubleStrict(cells[1], &n)) {
      o.err = "N (northing) is not a valid number";
      return o;
    }
    if (cells.size() > 2 && !Trim(cells[2]).empty() && !ParseDoubleStrict(cells[2], &z)) {
      o.err = "Z is not a valid number";
      return o;
    } // else z stays 0 — no elevation provided defaults to 0
  } else {
    o.err = "unknown layout";
    return o;
  }

  o.worldE = e;
  o.worldN = n;
  // pt.easting/northing are local-space; the importer fills them from worldE/worldN minus the
  // document origin. Seed with the world values so callers that don't convert still see coordinates.
  o.pt.easting = e;
  o.pt.northing = n;
  o.pt.elevation = z;
  o.pt.description = desc;
  // A CSV's description column IS the code the crew entered, so it is the raw description too
  // (REQ-066). Both are seeded here and diverge later, when the office edits `description` — which
  // is the whole point of keeping the raw one.
  o.pt.rawDescription = desc;
  o.pt.layer = "0";
  {
    const CsvTimeColumns defaultCols;
    bool usedDescSlot = false;
    o.pt.capturedAtIso = ExtractCsvRowTimestampIso(cells, layout, timeCols ? *timeCols : defaultCols, &usedDescSlot);
    if (usedDescSlot) {
      o.pt.description.clear();
      o.pt.rawDescription.clear();
    }
  }
  o.ok = true;
  return o;
}

void AppendSurveyExportCoord(std::ostringstream& oss, double v) {
  oss << std::fixed << std::setprecision(4) << DisplayRounded(v, 4);
}

std::string HeaderLine(SurveyCsvLayout layout) {
  switch (layout) {
  case SurveyCsvLayout::PENZD_PN:
    return "P,N,E,Z,D";
  case SurveyCsvLayout::PENZD_PE:
    return "P,E,N,Z,D";
  case SurveyCsvLayout::NEZ:
    return "N,E,Z";
  case SurveyCsvLayout::ENZ:
    return "E,N,Z";
  }
  return {};
}

std::string BuildExportCsvBody(const std::vector<SurveyPoint>& points, double originX, double originY, SurveyCsvLayout layout, bool writeHeader) {
  std::ostringstream oss;
  if (writeHeader)
    oss << HeaderLine(layout) << '\n';
  for (const auto& p : points) {
    const std::string d = CsvEscapeField(p.description);
    const double e = static_cast<double>(p.easting) + originX;
    const double n = static_cast<double>(p.northing) + originY;
    const double z = static_cast<double>(p.elevation);
    switch (layout) {
    case SurveyCsvLayout::PENZD_PN:
      oss << p.id << ',';
      AppendSurveyExportCoord(oss, n);
      oss << ',';
      AppendSurveyExportCoord(oss, e);
      oss << ',';
      AppendSurveyExportCoord(oss, z);
      oss << ',' << d << '\n';
      break;
    case SurveyCsvLayout::PENZD_PE:
      oss << p.id << ',';
      AppendSurveyExportCoord(oss, e);
      oss << ',';
      AppendSurveyExportCoord(oss, n);
      oss << ',';
      AppendSurveyExportCoord(oss, z);
      oss << ',' << d << '\n';
      break;
    case SurveyCsvLayout::NEZ:
      AppendSurveyExportCoord(oss, n);
      oss << ',';
      AppendSurveyExportCoord(oss, e);
      oss << ',';
      AppendSurveyExportCoord(oss, z);
      oss << '\n';
      break;
    case SurveyCsvLayout::ENZ:
      AppendSurveyExportCoord(oss, e);
      oss << ',';
      AppendSurveyExportCoord(oss, n);
      oss << ',';
      AppendSurveyExportCoord(oss, z);
      oss << '\n';
      break;
    }
  }
  return oss.str();
}

} // namespace

SurveyCsvLayout SurveyCsvLayoutFromUiIndex(int idx) {
  switch (idx) {
  default:
  case 0:
    return SurveyCsvLayout::PENZD_PN;
  case 1:
    return SurveyCsvLayout::PENZD_PE;
  case 2:
    return SurveyCsvLayout::NEZ;
  case 3:
    return SurveyCsvLayout::ENZ;
  }
}

void SurveyCsvRefreshImportPreview(AppCommandState& st) {
  st.surveyImportPreviewText.clear();
  st.surveyImportPreviewValidation.clear();
  st.surveyImportFileBlocked = true; // assume blocked until a valid, importable file proves otherwise
  st.surveyImportValidRowCount = 0;
  st.surveyImportBadRowCount = 0;
  // REQ-041 rev 3: reaching a refresh means the user changed something, so a previous import's
  // outcome is no longer what the panel is describing. This is the only place the flag is cleared.
  st.surveyImportJustImported = false;

  if (!st.surveyImportCsvPath[0]) {
    // REQ-083: .csv and .txt are the same format, so the prompt names both.
    st.surveyImportPreviewValidation = "Pick a CSV or TXT point file to preview.";
    st.surveyImportPreviewDirty = false;
    return;
  }

  // REQ-041: classify the file before any import so the user gets a specific reason.
  const fs::path path = fs::u8path(std::string(st.surveyImportCsvPath));
  std::error_code ec;
  const bool exists = fs::exists(path, ec) && !ec && fs::is_regular_file(path, ec);
  bool empty = false;
  if (exists) {
    const auto sz = fs::file_size(path, ec);
    empty = !ec && sz == 0;
  }
  bool canOpen = false;
  if (exists && !empty) {
    std::ifstream probe;
    canOpen = OpenInput(st.surveyImportCsvPath, &probe);
  }
  const survey_csv::FileState fstate = survey_csv::ClassifyFileState(exists, empty, canOpen);
  if (fstate != survey_csv::FileState::Ok) {
    st.surveyImportPreviewValidation = std::string("Cannot import — ") + survey_csv::FileStateMessage(fstate);
    st.surveyImportPreviewDirty = false;
    return;
  }

  std::string blob;
  if (!ReadFileContents(st.surveyImportCsvPath, &blob, nullptr)) {
    // The probe opened the file but the read failed — treat as a file-level block.
    st.surveyImportPreviewValidation =
        std::string("Cannot import — ") + survey_csv::FileStateMessage(survey_csv::FileState::CannotOpen);
    st.surveyImportPreviewDirty = false;
    return;
  }

  std::vector<std::string> lines;
  SplitLines(blob, &lines);

  const SurveyCsvLayout layout = SurveyCsvLayoutFromUiIndex(st.surveyImportCsvLayoutIdx);
  const bool hasId = LayoutHasPointId(layout);
  size_t startRow = 0;
  if (st.surveyImportCsvSkipFirstRow && !lines.empty())
    startRow = 1;

  int previewAuto = (MaxSurveyPointId(st.drawing.surveyPoints) == std::numeric_limits<int>::max() ? std::numeric_limits<int>::max() : MaxSurveyPointId(st.drawing.surveyPoints) + 1);
  previewAuto = std::max(previewAuto, st.drawing.createPointsNextId);

  int parsedOk = 0;
  int parseFail = 0;
  std::vector<std::string> problems;
  std::vector<survey_csv::RowId> rowsWithId; // parsed rows carrying an explicit ID, in source order
  constexpr int kMaxProblems = 24;

  for (size_t li = startRow; li < lines.size(); ++li) {
    if (Trim(lines[li]).empty())
      continue;
    std::vector<std::string> cells = SplitCsvLine(lines[li]);
    int autoCounter = previewAuto;
    ParseOutcome pr = ParseDataRow(cells, layout, hasId, hasId ? nullptr : &autoCounter);
    if (!pr.ok) {
      ++parseFail;
      if (static_cast<int>(problems.size()) < kMaxProblems)
        problems.push_back("Line " + std::to_string(li + 1) + ": " + pr.err);
    } else {
      ++parsedOk;
      if (hasId)
        rowsWithId.push_back({pr.pt.id, li + 1});
      else
        previewAuto = autoCounter;
    }
  }

  // REQ-041: flag duplicate IDs — within the file and against existing session points —
  // mirroring the importer's skip rules so the valid/skip counts are accurate.
  std::unordered_set<int> sessionIds;
  if (hasId) {
    sessionIds.reserve(st.drawing.surveyPoints.size());
    for (const auto& p : st.drawing.surveyPoints)
      sessionIds.insert(p.id);
  }
  const survey_csv::DuplicateScan dup = survey_csv::ScanDuplicateIds(rowsWithId, sessionIds);
  for (const auto& m : dup.messages) {
    if (static_cast<int>(problems.size()) < kMaxProblems)
      problems.push_back(m);
  }

  const int duplicateBad = static_cast<int>(dup.badLines.size());
  const int okRows = parsedOk - duplicateBad; // rows that would actually import
  const int badRows = parseFail + duplicateBad;
  st.surveyImportValidRowCount = okRows;
  st.surveyImportBadRowCount = badRows;

  std::ostringstream summ;
  // REQ-041: overall status first. Zero importable rows is a file-level block.
  if (okRows <= 0) {
    st.surveyImportFileBlocked = true;
    summ << "Cannot import — no valid data rows.\n";
  } else {
    st.surveyImportFileBlocked = false;
    summ << "Ready to import — " << okRows << " point(s)";
    if (badRows > 0)
      summ << " (" << badRows << " row(s) will be skipped)";
    summ << ".\n";
  }
  summ << "Layout: " << HeaderLine(layout) << (hasId ? " (with point IDs)" : " (IDs assigned on import)") << '\n';
  summ << "Non-empty data rows scanned: " << (parsedOk + parseFail) << " — OK: " << okRows << ", problems: " << badRows
       << '\n';
  for (const auto& p : problems)
    summ << p << '\n';
  if (badRows > static_cast<int>(problems.size()))
    summ << "(Additional problem lines omitted from this list.)\n";

  const int kShowLines = 48;
  std::ostringstream raw;
  const int totalShow = std::min(static_cast<int>(lines.size()), kShowLines);
  for (int i = 0; i < totalShow; ++i) {
    raw << lines[static_cast<size_t>(i)];
    raw << '\n';
  }
  if (static_cast<int>(lines.size()) > totalShow)
    raw << "… (" << (lines.size() - static_cast<size_t>(totalShow)) << " more lines)\n";

  st.surveyImportPreviewText = raw.str();
  st.surveyImportPreviewValidation = summ.str();
  st.surveyImportPreviewDirty = false;
}

bool SurveyCsvReadPoints(const char* pathUtf8, SurveyCsvLayout layout, bool skipFirstRow,
                         std::vector<SurveyPoint>* out, int* skippedOut, std::string* errorOut) {
  if (out)
    out->clear();
  if (skippedOut)
    *skippedOut = 0;
  if (errorOut)
    errorOut->clear();
  if (!out || !pathUtf8 || !pathUtf8[0]) {
    if (errorOut)
      *errorOut = "no file path";
    return false;
  }

  std::ifstream f;
  if (!OpenInput(pathUtf8, &f)) {
    if (errorOut)
      *errorOut = "could not open the file";
    return false;
  }

  const bool hasId = LayoutHasPointId(layout);
  int autoId = 1;
  int shotOrder = 0;
  CsvTimeColumns timeCols;
  std::string line;
  size_t lineNo = 0;

  while (NextLine(f, &line)) {
    ++lineNo;
    if (skipFirstRow && lineNo == 1) {
      timeCols = DetectCsvTimeColumns(SplitCsvLine(line), layout);
      continue;
    }
    if (Trim(line).empty())
      continue;
    std::vector<std::string> cells = SplitCsvLine(line);
    int counter = autoId;
    ParseOutcome pr = ParseDataRow(cells, layout, hasId, hasId ? nullptr : &counter, &timeCols);
    if (!pr.ok) {
      if (skippedOut)
        ++*skippedOut;
      continue;  // same tolerance as the importer: a bad row is skipped and counted, not fatal
    }
    if (!hasId)
      autoId = counter;
    if (shotOrder < std::numeric_limits<int>::max()) ++shotOrder;
    pr.pt.shotOrder = shotOrder;
    out->push_back(std::move(pr.pt));  // seeded with the world coordinates, in double
  }
  if (f.bad()) {
    out->clear();
    if (errorOut)
      *errorOut = "the file could not be read to its end";
    return false;
  }
  return true;
}

void SurveyCsvGuessLayout(const char* pathUtf8, SurveyCsvLayout* layout, bool* hasHeader) {
  *layout = SurveyCsvLayout::PENZD_PN;
  *hasHeader = false;
  std::ifstream f;
  if (!pathUtf8 || !pathUtf8[0] || !OpenInput(pathUtf8, &f))
    return;
  std::string line;
  for (size_t lineNo = 1; NextLine(f, &line); ++lineNo) {
    if (Trim(line).empty())
      continue;
    const std::vector<std::string> cells = SplitCsvLine(line);
    double number = 0.0;
    // A heading or title has no numbers; a description in a data row is only ever one of several columns.
    if (std::none_of(cells.begin(), cells.end(), [&](const std::string& c) { return ParseDoubleStrict(c, &number); })) {
      *hasHeader = *hasHeader || lineNo == 1;
      const auto columnOf = [&cells](char letter, char axis) {
        for (size_t i = 0; i < cells.size(); ++i) {
          std::string c = Trim(cells[i]);
          std::transform(c.begin(), c.end(), c.begin(), [](unsigned char x) { return static_cast<char>(std::tolower(x)); });
          const std::string word = letter == 'n' ? "north" : "east";
          if (c == std::string(1, letter) || c == std::string(1, axis) || c.rfind(word, 0) == 0)
            return static_cast<int>(i);
        }
        return -1;
      };
      const int north = columnOf('n', 'y'), east = columnOf('e', 'x');
      if (north < 0 || east < 0)
        continue;  // a title, or headings that do not say; the first row of numbers decides
      if (std::min(north, east) > 0)
        *layout = east < north ? SurveyCsvLayout::PENZD_PE : SurveyCsvLayout::PENZD_PN;
      else
        *layout = east < north ? SurveyCsvLayout::ENZ : SurveyCsvLayout::NEZ;
      return;
    }
    size_t numbers = 0;
    double value[3] = {};
    while (numbers < cells.size() && ParseDoubleStrict(cells[numbers], &number)) {
      if (numbers < 3)
        value[numbers] = number;
      ++numbers;
    }
    int id = 0;
    const bool whole = ParseIntStrict(cells[0], &id);
    // Three numbers can be P,N,E or N,E,Z: a point number is smaller than an easting, a northing larger than an elevation.
    const bool numbered = whole && (numbers > 3 || (numbers == 3 && std::abs(value[2]) > std::abs(value[0])));
    *layout = numbered ? SurveyCsvLayout::PENZD_PN : SurveyCsvLayout::NEZ;
    return;
  }
}

bool SurveyCsvReadPointsOnly(const char* pathUtf8, SurveyCsvLayout layout, bool skipFirstRow,
                             std::vector<SurveyFilePoint>* out, int* skippedOut, std::string* errorOut) {
  std::vector<SurveyPoint> points;
  if (out)
    out->clear();
  if (!SurveyCsvReadPoints(pathUtf8, layout, skipFirstRow, out ? &points : nullptr, skippedOut, errorOut))
    return false;
  out->reserve(points.size());
  for (const SurveyPoint& p : points)
    out->push_back({p.easting, p.northing, p.elevation});
  return true;
}

bool SurveyCsvImportFile(AppCommandState& st, std::vector<std::string>& log,
                         std::optional<bool> autoF2fOverride) {
  if (st.blockEditActive) {  // ADR-043: survey tools are unavailable in a block-edit session
    log.push_back("IMPORTPOINTS — close the block editor first (BCLOSE).");
    return false;
  }
  if (st.activeDrawingIdx > 0 && st.activeDrawingIdx < static_cast<int>(st.drawingTabs.size())) {
    const auto uid = st.drawingTabs[st.activeDrawingIdx].projectUid;
    for (const auto& project : st.openProjects) if (project.uid == uid && project.readOnly) {
      log.push_back("IMPORTPOINTS: project is read-only."); return false;
    }
  }
  if (!st.surveyImportCsvPath[0]) {
    log.push_back("IMPORTPOINTS — no file path.");
    return false;
  }

  std::ifstream f;
  if (!OpenInput(st.surveyImportCsvPath, &f)) {
    log.push_back(std::string("IMPORTPOINTS — could not open ") + st.surveyImportCsvPath);
    return false;
  }

  const SurveyCsvLayout layout = SurveyCsvLayoutFromUiIndex(st.surveyImportCsvLayoutIdx);
  const bool hasId = LayoutHasPointId(layout);
  int autoId = (MaxSurveyPointId(st.drawing.surveyPoints) == std::numeric_limits<int>::max() ? std::numeric_limits<int>::max() : MaxSurveyPointId(st.drawing.surveyPoints) + 1);
  autoId = std::max(autoId, st.drawing.createPointsNextId);

  std::string line;
  size_t lineNo = 0;
  int imported = 0;
  int skipped = 0;
  int shotOrder = 0;
  for (const auto& pt : st.drawing.surveyPoints) shotOrder = std::max(shotOrder, pt.shotOrder);
  if (shotOrder > std::numeric_limits<int>::max() - 1000000) {
    shotOrder = 0;
    for (auto& pt : st.drawing.surveyPoints) {
      if (pt.shotOrder > 0) pt.shotOrder = ++shotOrder;
    }
  }
  CsvTimeColumns timeCols;
  std::vector<SurveyPoint> pending;
  std::unordered_set<int> used;
  for (const auto& point : st.drawing.surveyPoints) used.insert(point.id);

  while (NextLine(f, &line)) {
    ++lineNo;
    if (st.surveyImportCsvSkipFirstRow && lineNo == 1) {
      timeCols = DetectCsvTimeColumns(SplitCsvLine(line), layout);
      continue;
    }
    if (Trim(line).empty())
      continue;

    std::vector<std::string> cells = SplitCsvLine(line);
    int counter = autoId;
    ParseOutcome pr = ParseDataRow(cells, layout, hasId, hasId ? nullptr : &counter, &timeCols);
    if (!pr.ok) {
      log.push_back("IMPORTPOINTS line " + std::to_string(lineNo) + ": " + pr.err + " — skipped.");
      ++skipped;
      continue;
    }

    if (!used.insert(pr.pt.id).second) {
      log.push_back("IMPORTPOINTS line " + std::to_string(lineNo) + ": duplicate ID " + std::to_string(pr.pt.id) +
                    " — skipped.");
      ++skipped;
      continue;
    }

    // CSV coordinates are world-space; survey points are stored local (world − document origin). Convert
    // in double precision so points land exactly on existing geometry (e.g. an imported DXF's endpoints).
    pr.pt.easting = pr.worldE - st.drawing.worldDocumentOriginX;
    pr.pt.northing = pr.worldN - st.drawing.worldDocumentOriginY;
    if (!std::isfinite(pr.pt.easting) || !std::isfinite(pr.pt.northing)) { ++skipped; continue; }
    if (shotOrder < std::numeric_limits<int>::max()) ++shotOrder;
    pr.pt.shotOrder = shotOrder;
    pending.push_back(std::move(pr.pt));
    ++imported;
    if (!hasId)
      autoId = counter;
  }

  if (f.bad()) { log.push_back("IMPORTPOINTS: read failed; drawing unchanged."); return false; }
  if (!pending.empty()) {
    PushUndoSnapshot(st, "Import survey points");
    if (autoF2fOverride.has_value()) {
      st.drawing.fieldToFinish.autoRebuild = *autoF2fOverride;
    }
    for (auto& point : pending) {
      point.layer = EnsureObjectLayer(st, ObjectLayerKind::SurveyPoint, {});
      st.drawing.surveyPoints.push_back(std::move(point));
      EnsureSurveyPointLabelMtext(st, st.drawing.surveyPoints.size() - 1, &log);
    }
  }
  st.drawing.createPointsNextId = std::max(st.drawing.createPointsNextId, autoId);
  st.selectedSurveyPointIndices.clear();
  if (imported > 0) {
    CadCoord::MaybeRebaseLargeCoordinates(st, &log);
    RebuildFieldToFinish(st, &log);
  }
  log.push_back("IMPORTPOINTS — imported " + std::to_string(imported) + " point(s); skipped " +
                std::to_string(skipped) + " row(s).");

  // REQ-041 rev 3 (BUG-014): do NOT mark the preview dirty here. Re-validating now would scan this
  // same file against a session that contains the points this import just created, so every row
  // would collide with itself and a successful import would render as "Cannot import — no valid
  // data rows". Report the outcome instead and leave it standing; the next user change to the
  // path, layout or header setting marks the preview dirty and resumes normal validation.
  st.surveyImportPreviewValidation = survey_csv::ImportOutcomeSummary(imported, skipped);
  st.surveyImportFileBlocked = true; // the rows are in the drawing; importing them again is refused
  st.surveyImportValidRowCount = 0;
  st.surveyImportBadRowCount = 0;
  st.surveyImportJustImported = true;
  st.surveyImportPreviewDirty = false;
  return imported > 0 || skipped > 0;
}

namespace {

/// Writes \p body through a temporary file beside \p destination, so a failure leaves what was there. Throws.
void WritePointFile(const fs::path& destination, const std::string& body, const std::vector<SurveyPoint>& points,
                    double originX, double originY) {
  for (const auto& point : points) {
    if (!std::isfinite(point.easting + originX) || !std::isfinite(point.northing + originY) || !std::isfinite(point.elevation))
      throw std::runtime_error("Non-finite point coordinate.");
  }
  static std::atomic<unsigned long long> sequence{0};
  fs::path temporary = destination;
  temporary += ".tmp-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" + std::to_string(sequence++);
  try {
    std::ofstream f(temporary, std::ios::binary | std::ios::trunc);
    f.write(body.data(), static_cast<std::streamsize>(body.size()));
    f.flush();
    if (!f) throw std::runtime_error("Point file write failed.");
    f.close();
    if (!f) throw std::runtime_error("Point file close failed.");
    fs::rename(temporary, destination);
  } catch (const std::exception&) {
    std::error_code ignored;
    fs::remove(temporary, ignored);
    throw;
  }
}

}  // namespace

bool SurveyCsvWritePoints(const char* pathUtf8, SurveyCsvLayout layout, bool writeHeader,
                          const std::vector<SurveyPoint>& worldPoints, std::string* errorOut) {
  try {
    WritePointFile(fs::u8path(pathUtf8), BuildExportCsvBody(worldPoints, 0.0, 0.0, layout, writeHeader), worldPoints, 0.0, 0.0);
  } catch (const std::exception& error) {
    if (errorOut) *errorOut = error.what();
    return false;
  }
  return true;
}

bool SurveyCsvExportFile(AppCommandState& st, std::vector<std::string>& log) {
  if (!st.surveyExportCsvPath[0]) {
    log.push_back("EXPORTPOINTS — no file path.");
    return false;
  }

  const SurveyCsvLayout layout = SurveyCsvLayoutFromUiIndex(st.surveyExportCsvLayoutIdx);
  const std::string body = BuildExportCsvBody(st.drawing.surveyPoints, st.drawing.worldDocumentOriginX,
                                              st.drawing.worldDocumentOriginY, layout, st.surveyExportCsvWriteHeader);

  try {
    WritePointFile(fs::u8path(st.surveyExportCsvPath), body, st.drawing.surveyPoints, st.drawing.worldDocumentOriginX,
                   st.drawing.worldDocumentOriginY);
  } catch (const std::exception& error) {
    log.push_back(std::string("EXPORTPOINTS: ") + error.what());
    return false;
  }

  log.push_back(std::string("EXPORTPOINTS — wrote ") + std::to_string(st.drawing.surveyPoints.size()) + " point(s) to " +
                st.surveyExportCsvPath);

  std::string tabTitle = st.surveyExportCsvPath;
  const size_t slash = tabTitle.find_last_of("/\\");
  if (slash != std::string::npos && slash + 1 < tabTitle.size())
    tabTitle = tabTitle.substr(slash + 1);

  st.surveyReportTabs.push_back({tabTitle, body});
  st.surveyReportSelectedTab = static_cast<int>(st.surveyReportTabs.size()) - 1;
  st.surveyReportSelectLatestPending = true;

  return true;
}

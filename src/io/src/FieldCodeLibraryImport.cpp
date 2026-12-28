#include <GoSurvey/IO/FieldCodeLibraryIo.hpp>

#pragma warning(push)
#pragma warning(disable : 4244)
#include <OpenXLSX.hpp>
#pragma warning(pop)

#include <pugixml.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <exception>
#include <fstream>
#include <sstream>
#include <unordered_map>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace f2f = GoSurvey::Survey::f2f;

namespace f2fio {

namespace {

constexpr bool IsAsciiSpace(char c) noexcept {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

constexpr char FoldAsciiLower(char c) noexcept {
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

std::string Trim(std::string_view s) {
  while (!s.empty() && IsAsciiSpace(s.front())) s.remove_prefix(1);
  while (!s.empty() && IsAsciiSpace(s.back())) s.remove_suffix(1);
  return std::string(s);
}

std::string LowerAscii(std::string_view s) {
  std::string out;
  out.reserve(s.size());
  for (char ch : s) out.push_back(FoldAsciiLower(ch));
  return out;
}

std::string CleanImportedCode(std::string_view raw) {
  std::string s = Trim(raw);
  // Strip Civil 3D / Carlson trailing wildcard characters (e.g. "EP*", "TREE$*") and surrounding quotes.
  while (!s.empty() && (s.front() == '"' || s.front() == '\'')) s.erase(s.begin());
  while (!s.empty() && (s.back() == '"' || s.back() == '\'' || s.back() == '*')) s.pop_back();
  return f2f::UpperAscii(Trim(s));
}

std::string CleanCivilFormatDescription(std::string_view raw) {
  std::string s = Trim(raw);
  if (s == "$*" || s == "$0") return {};
  // Strip trailing " $*" / " $1" token placeholders commonly used in Civil 3D description keys.
  for (const char* suffix : {" $*", " $1", " $2", " $0"}) {
    const std::string_view suf(suffix);
    if (s.size() >= suf.size() && s.compare(s.size() - suf.size(), suf.size(), suf) == 0) {
      s.resize(s.size() - suf.size());
    }
  }
  return Trim(s);
}

bool ParseBoolFlag(std::string_view raw, bool defaultVal = false) {
  const std::string l = LowerAscii(Trim(raw));
  if (l.empty()) return defaultVal;
  if (l == "1" || l == "y" || l == "yes" || l == "true" || l == "on" || l == "t") return true;
  if (l == "0" || l == "n" || l == "no" || l == "false" || l == "off" || l == "f") return false;
  return defaultVal;
}

void ApplyCarlsonEntityType(std::string_view rawType, f2f::FieldCodeEntry& e) {
  const std::string l = LowerAscii(Trim(rawType));
  if (l.empty()) return;
  if (l == "0" || l.find("point") != std::string::npos || l == "none" || l == "pt") {
    e.kind = f2f::FeatureKind::Point;
    return;
  }
  if (l == "1" || (l.find("2d") != std::string::npos && l.find("3d") == std::string::npos)) {
    e.kind = f2f::FeatureKind::Line;
    e.connect3d = false;
    return;
  }
  if (l == "2" || l == "3" || l.find("3d") != std::string::npos || l.find("poly") != std::string::npos ||
      l.find("line") != std::string::npos || l == "l") {
    e.kind = f2f::FeatureKind::Line;
    e.connect3d = true;
  }
}

std::vector<std::string> SplitDelimitedLine(std::string_view line, char delim) {
  std::vector<std::string> fields;
  std::string cur;
  bool inQuotes = false;
  for (std::size_t i = 0; i < line.size(); ++i) {
    const char ch = line[i];
    if (ch == '"') {
      if (inQuotes && i + 1 < line.size() && line[i + 1] == '"') {
        cur.push_back('"');
        ++i;
      } else {
        inQuotes = !inQuotes;
      }
    } else if (ch == delim && !inQuotes) {
      fields.push_back(Trim(cur));
      cur.clear();
    } else {
      cur.push_back(ch);
    }
  }
  fields.push_back(Trim(cur));
  return fields;
}

char DetectDelimiter(std::string_view sampleLine) {
  std::size_t pipes = 0, tabs = 0, commas = 0;
  bool inQuotes = false;
  for (char ch : sampleLine) {
    if (ch == '"') inQuotes = !inQuotes;
    if (inQuotes) continue;
    if (ch == '|') ++pipes;
    else if (ch == '\t') ++tabs;
    else if (ch == ',') ++commas;
  }
  if (pipes >= commas && pipes >= tabs && pipes > 0) return '|';
  if (tabs >= commas && tabs > 0) return '\t';
  return ',';
}

std::string StripUtf8Bom(std::string_view s) {
  if (s.size() >= 3 && static_cast<unsigned char>(s[0]) == 0xEF && static_cast<unsigned char>(s[1]) == 0xBB &&
      static_cast<unsigned char>(s[2]) == 0xBF) {
    s.remove_prefix(3);
  }
  return std::string(s);
}

std::string AttrOrChild(const pugi::xml_node& node, std::initializer_list<const char*> names) {
  for (const char* name : names) {
    if (const auto a = node.attribute(name); !a.empty()) return Trim(a.as_string());
    if (const auto c = node.child(name); !c.empty()) return Trim(c.text().as_string());
  }
  // Case-insensitive attribute/child fallback for vendor XML variations.
  for (const char* name : names) {
    const std::string want = LowerAscii(name);
    for (const auto& a : node.attributes()) {
      if (LowerAscii(a.name()) == want) return Trim(a.as_string());
    }
    for (const auto& c : node.children()) {
      if (LowerAscii(c.name()) == want) return Trim(c.text().as_string());
    }
  }
  return {};
}

bool ImportXmlLibrary(const std::string& cleanText, CodeLibraryImportResult* out, std::string* err) {
  pugi::xml_document doc;
  const pugi::xml_parse_result parseRes = doc.load_string(cleanText.c_str());
  if (!parseRes) {
    if (err) *err = std::string("Invalid XML file: ") + parseRes.description();
    return false;
  }

  std::vector<pugi::xml_node> figurePrefixes;
  std::vector<pugi::xml_node> descKeys;
  pugi::xml_node lineworkSet;

  // Walk XML tree recursively to locate FigurePrefix, DescriptionKey, or LineworkCodeSet nodes.
  std::vector<pugi::xml_node> stack;
  stack.push_back(doc.document_element());
  while (!stack.empty()) {
    pugi::xml_node cur = stack.back();
    stack.pop_back();
    if (!cur) continue;
    const std::string lname = LowerAscii(cur.name());
    if (lname == "figureprefix") {
      figurePrefixes.push_back(cur);
    } else if (lname == "descriptionkey" || lname == "desckey") {
      descKeys.push_back(cur);
    } else if (lname == "lineworkcodeset" || lname == "fieldcodeset") {
      lineworkSet = cur;
    }
    for (pugi::xml_node child = cur.last_child(); child; child = child.previous_sibling()) {
      if (child.type() == pugi::node_element) stack.push_back(child);
    }
  }

  if (!figurePrefixes.empty()) {
    out->detectedFormat = "Civil 3D Figure Prefix Database (XML)";
    out->library.name = "Civil 3D Figure Prefixes";
    for (const pugi::xml_node& fp : figurePrefixes) {
      const std::string code = CleanImportedCode(AttrOrChild(fp, {"Name", "Prefix", "Code"}));
      if (code.empty()) {
        ++out->skippedCount;
        continue;
      }
      f2f::FieldCodeEntry e;
      e.code = code;
      e.kind = f2f::FeatureKind::Line;
      e.connect3d = true;
      e.layer = AttrOrChild(fp, {"Layer", "LayerName"});
      if (e.layer.empty()) e.layer = "0";
      e.breakline = ParseBoolFlag(AttrOrChild(fp, {"Breakline", "IsBreakline"}), false);
      e.fullDescription = AttrOrChild(fp, {"Description", "Style"});
      out->library.entries.push_back(std::move(e));
      ++out->importedCount;
    }
    return true;
  }

  if (!descKeys.empty()) {
    out->detectedFormat = "Civil 3D Description Key Set (XML)";
    out->library.name = "Civil 3D Description Keys";
    for (const pugi::xml_node& dk : descKeys) {
      const std::string code = CleanImportedCode(AttrOrChild(dk, {"Code", "Name", "RawDescription"}));
      if (code.empty()) {
        ++out->skippedCount;
        continue;
      }
      f2f::FieldCodeEntry e;
      e.code = code;
      e.kind = f2f::FeatureKind::Point;
      e.connect3d = true;
      e.layer = AttrOrChild(dk, {"Layer", "LayerName"});
      if (e.layer.empty()) e.layer = "0";
      e.fullDescription = CleanCivilFormatDescription(AttrOrChild(dk, {"Format", "FullDescription", "Description"}));
      e.pointStyleName = AttrOrChild(dk, {"PointStyle", "Style"});
      e.blockName = AttrOrChild(dk, {"Block", "BlockName", "Symbol"});
      const std::string scaleStr = AttrOrChild(dk, {"Scale", "FixedScaleFactor", "BlockScale"});
      if (!scaleStr.empty()) {
        try {
          const double sc = std::stod(scaleStr);
          if (std::isfinite(sc) && sc > 0.0) e.blockScale = sc;
        } catch (...) {
        }
      }
      out->library.entries.push_back(std::move(e));
      ++out->importedCount;
    }
    return true;
  }

  if (lineworkSet) {
    out->detectedFormat = "Civil 3D Linework Code Set (.f2f_x)";
    const std::string setName = AttrOrChild(lineworkSet, {"Name", "Title"});
    out->library.name = setName.empty() ? "Civil 3D Linework Code Set" : setName;
    // Record the imported control-code vocabulary as informative warnings (GoSurvey natively supports
    // BEG/B, END/E, CLO/CLS/C, PC, PT in both prefix and suffix positions).
    const std::string beg = AttrOrChild(lineworkSet, {"Begin", "BeginFeature"});
    const std::string end = AttrOrChild(lineworkSet, {"End", "EndFeature"});
    const std::string clo = AttrOrChild(lineworkSet, {"Close", "CloseFigure"});
    const std::string pc = AttrOrChild(lineworkSet, {"BeginCurve", "StartCurve"});
    const std::string pt = AttrOrChild(lineworkSet, {"EndCurve", "StopCurve"});
    std::string summary = "Civil 3D Linework Code Set loaded";
    if (!beg.empty() || !end.empty() || !clo.empty() || !pc.empty() || !pt.empty()) {
      summary += " (codes:";
      if (!beg.empty()) summary += " Begin=" + beg;
      if (!end.empty()) summary += " End=" + end;
      if (!clo.empty()) summary += " Close=" + clo;
      if (!pc.empty()) summary += " PC=" + pc;
      if (!pt.empty()) summary += " PT=" + pt;
      summary += ")";
    }
    out->warnings.push_back(std::move(summary));
    // Seed with GoSurvey's default feature entries so importing a standalone .f2f_x remains actionable.
    out->library.entries = f2f::DefaultFieldCodeLibrary().entries;
    out->importedCount = out->library.entries.size();
    return true;
  }

  if (err) *err = "XML file does not contain Civil 3D FigurePrefix, DescriptionKey, or LineworkCodeSet elements.";
  return false;
}

bool LooksLikeCarlsonKeyValue(const std::vector<std::string>& lines) {
  int kvHits = 0;
  for (const std::string& l : lines) {
    const std::string t = Trim(l);
    if (t.empty() || t[0] == '#' || t[0] == ';') continue;
    const std::string u = f2f::UpperAscii(t);
    if (u.rfind("CODE=", 0) == 0 || u.rfind("DESC=", 0) == 0 || u.rfind("LAYER=", 0) == 0 ||
        (t.front() == '[' && t.back() == ']')) {
      ++kvHits;
    }
  }
  return kvHits >= 2;
}

bool ImportCarlsonKeyValueFld(const std::vector<std::string>& lines, CodeLibraryImportResult* out) {
  out->detectedFormat = "Carlson Field-to-Finish (.fld)";
  out->library.name = "Carlson Field-to-Finish";

  bool haveCur = false;
  f2f::FieldCodeEntry cur;
  auto flushCur = [&] {
    if (!haveCur) return;
    if (!cur.code.empty()) {
      if (cur.layer.empty()) cur.layer = "0";
      out->library.entries.push_back(cur);
      ++out->importedCount;
    } else {
      ++out->skippedCount;
    }
    cur = {};
    haveCur = false;
  };

  for (const std::string& rawLine : lines) {
    const std::string line = Trim(rawLine);
    if (line.empty() || line[0] == '#' || line[0] == ';') continue;
    if (line.front() == '[' && line.back() == ']' && line.size() > 2) {
      flushCur();
      cur.code = CleanImportedCode(line.substr(1, line.size() - 2));
      haveCur = true;
      continue;
    }
    const std::size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    const std::string key = f2f::UpperAscii(Trim(line.substr(0, eq)));
    const std::string val = Trim(line.substr(eq + 1));

    if (key == "CODE" || key == "NAME") {
      if (haveCur && !cur.code.empty()) flushCur();
      cur.code = CleanImportedCode(val);
      haveCur = true;
    } else if (haveCur) {
      if (key == "DESC" || key == "DESCRIPTION" || key == "FULLDESC") {
        cur.fullDescription = val;
      } else if (key == "LAYER" || key == "MAINLAYER") {
        cur.layer = val;
      } else if (key == "TYPE" || key == "ENTITY" || key == "ENTITYTYPE" || key == "LINEWORK" || key == "POLYLINE") {
        ApplyCarlsonEntityType(val, cur);
      } else if (key == "SYMBOL" || key == "BLOCK" || key == "SYMBOLNAME") {
        if (LowerAscii(val) != "none" && val != "0") cur.blockName = val;
      } else if (key == "LINETYPE" || key == "LTYPE") {
        if (!val.empty()) cur.linetype = val;
      } else if (key == "COLOR" || key == "COLOUR") {
        if (!val.empty()) cur.color = val;
      } else if (key == "BREAKLINE" || key == "DTM" || key == "SURFACE" || key == "TIN") {
        cur.breakline = ParseBoolFlag(val, false);
      } else if (key == "POINTSTYLE" || key == "STYLE") {
        cur.pointStyleName = val;
      } else if (key == "SCALE" || key == "SYM_SCALE" || key == "BLOCKSCALE") {
        try {
          const double sc = std::stod(val);
          if (std::isfinite(sc) && sc > 0.0) cur.blockScale = sc;
        } catch (...) {
        }
      }
    }
  }
  flushCur();
  return out->importedCount > 0;
}

bool ImportTableRows(const std::vector<std::vector<std::string>>& rows, bool carlsonHint,
                     const char* overrideFormat, const char* overrideName, CodeLibraryImportResult* out,
                     std::string* err) {
  if (rows.empty()) {
    if (err) *err = "Code library file is empty.";
    return false;
  }

  const std::vector<std::string>& firstRow = rows.front();

  int colCode = -1, colDesc = -1, colLayer = -1, colType = -1, colSymbol = -1;
  int colLinetype = -1, colColor = -1, colBreakline = -1, col3d = -1, colPointStyle = -1, colScale = -1, colArcFit = -1,
      colSquareCorners = -1, colUtilityStructure = -1, colTreeFeature = -1;

  // Detect header row by matching common GoSurvey / Carlson / Civil 3D column titles.
  int headerHits = 0;
  for (int i = 0; i < static_cast<int>(firstRow.size()); ++i) {
    const std::string h = LowerAscii(Trim(firstRow[static_cast<std::size_t>(i)]));
    if (h == "code" || h == "field code" || h == "raw description" || h == "prefix") {
      colCode = i;
      ++headerHits;
    } else if (h == "description" || h == "desc" || h == "full description" || h == "format") {
      colDesc = i;
      ++headerHits;
    } else if (h == "layer" || h == "layer name" || h == "main layer") {
      colLayer = i;
      ++headerHits;
    } else if (h == "type" || h == "entity type" || h == "entity" || h == "linework" || h == "kind") {
      colType = i;
      ++headerHits;
    } else if (h == "symbol" || h == "block" || h == "block name" || h == "block symbol") {
      colSymbol = i;
      ++headerHits;
    } else if (h == "linetype" || h == "ltype") {
      colLinetype = i;
      ++headerHits;
    } else if (h == "color" || h == "colour") {
      colColor = i;
      ++headerHits;
    } else if (h == "breakline" || h == "dtm" || h == "surface" || h == "is breakline") {
      colBreakline = i;
      ++headerHits;
    } else if (h == "3d" || h == "connect 3d" || h == "connect3d" || h == "3d polyline") {
      col3d = i;
      ++headerHits;
    } else if (h == "point style" || h == "style") {
      colPointStyle = i;
      ++headerHits;
    } else if (h == "scale" || h == "block scale" || h == "symbol scale" || h == "fixed scale factor") {
      colScale = i;
      ++headerHits;
    } else if (h == "auto arc" || h == "arc fit") {
      colArcFit = i;
      ++headerHits;
    } else if (h == "square corners" || h == "square" || h == "square buildings") {
      colSquareCorners = i;
      ++headerHits;
    } else if (h == "utility structure" || h == "structure" || h == "utility") {
      colUtilityStructure = i;
      ++headerHits;
    } else if (h == "tree" || h == "tree feature" || h == "tree symbol") {
      colTreeFeature = i;
      ++headerHits;
    }
  }

  const bool hasHeader = headerHits >= 2 && colCode >= 0;
  if (!hasHeader) {
    // Positional fallback: Carlson standard (Code, Description, Layer, Type, Symbol, Linetype, Color, Breakline).
    colCode = 0;
    colDesc = 1;
    colLayer = 2;
    colType = 3;
    colSymbol = 4;
    colLinetype = 5;
    colColor = 6;
    colBreakline = 7;
  }

  const bool isCivilDescKeys = !carlsonHint && (colPointStyle >= 0 && colType < 0);
  out->detectedFormat =
      overrideFormat ? std::string(overrideFormat)
                     : (carlsonHint ? "Carlson Field-to-Finish (.fld)"
                                    : (isCivilDescKeys ? "Civil 3D Description Key Set (CSV)"
                                                       : "Delimited Code Library (CSV)"));
  out->library.name = overrideName ? std::string(overrideName)
                                   : (carlsonHint ? "Carlson Field-to-Finish"
                                                  : (isCivilDescKeys ? "Civil 3D Description Keys"
                                                                     : "Imported Code Library"));

  const std::size_t startRow = hasHeader ? 1 : 0;
  for (std::size_t r = startRow; r < rows.size(); ++r) {
    const std::vector<std::string>& row = rows[r];
    auto fieldAt = [&](int idx) -> std::string {
      if (idx < 0 || static_cast<std::size_t>(idx) >= row.size()) return {};
      return Trim(row[static_cast<std::size_t>(idx)]);
    };

    const std::string code = CleanImportedCode(fieldAt(colCode));
    if (code.empty()) {
      ++out->skippedCount;
      continue;
    }

    f2f::FieldCodeEntry e;
    e.code = code;
    e.kind = f2f::FeatureKind::Point;
    e.fullDescription = CleanCivilFormatDescription(fieldAt(colDesc));
    e.layer = fieldAt(colLayer);
    if (e.layer.empty()) e.layer = "0";
    if (colType >= 0) ApplyCarlsonEntityType(fieldAt(colType), e);
    const std::string sym = fieldAt(colSymbol);
    if (!sym.empty() && LowerAscii(sym) != "none" && sym != "0") e.blockName = sym;
    const std::string lt = fieldAt(colLinetype);
    if (!lt.empty()) e.linetype = lt;
    const std::string col = fieldAt(colColor);
    if (!col.empty()) e.color = col;
    if (colBreakline >= 0) e.breakline = ParseBoolFlag(fieldAt(colBreakline), false);
    if (col3d >= 0) e.connect3d = ParseBoolFlag(fieldAt(col3d), true);
    if (colArcFit >= 0) e.arcFit = ArcFitFromName(fieldAt(colArcFit));
    if (colSquareCorners >= 0) e.squareCorners = ParseBoolFlag(fieldAt(colSquareCorners), false);
    if (colUtilityStructure >= 0) e.utilityStructure = ParseBoolFlag(fieldAt(colUtilityStructure), false);
    if (colTreeFeature >= 0) e.treeFeature = ParseBoolFlag(fieldAt(colTreeFeature), false);
    if (e.breakline && colType < 0) e.kind = f2f::FeatureKind::Line;
    if (colPointStyle >= 0) {
      const std::string ps = fieldAt(colPointStyle);
      if (!ps.empty() && LowerAscii(ps) != "<default>") e.pointStyleName = ps;
    }
    if (colScale >= 0) {
      const std::string scStr = fieldAt(colScale);
      if (!scStr.empty()) {
        try {
          const double sc = std::stod(scStr);
          if (std::isfinite(sc) && sc > 0.0) e.blockScale = sc;
        } catch (...) {
        }
      }
    }
    out->library.entries.push_back(std::move(e));
    ++out->importedCount;
  }

  if (out->importedCount == 0) {
    if (err) *err = "No valid field codes found in file.";
    return false;
  }
  return true;
}

bool ImportDelimitedTable(const std::vector<std::string>& lines, bool carlsonHint, CodeLibraryImportResult* out,
                          std::string* err) {
  std::vector<std::string> dataLines;
  for (const std::string& rawLine : lines) {
    const std::string t = Trim(rawLine);
    if (t.empty() || t[0] == '#' || t[0] == ';') continue;
    dataLines.push_back(t);
  }
  if (dataLines.empty()) {
    if (err) *err = "Code library file is empty.";
    return false;
  }

  const char delim = DetectDelimiter(dataLines.front());
  std::vector<std::vector<std::string>> rows;
  rows.reserve(dataLines.size());
  for (const std::string& l : dataLines) {
    rows.push_back(SplitDelimitedLine(l, delim));
  }
  return ImportTableRows(rows, carlsonHint, nullptr, nullptr, out, err);
}

std::string XlCellToString(const OpenXLSX::XLCellValue& v) {
  switch (v.type()) {
    case OpenXLSX::XLValueType::Empty:
      return {};
    case OpenXLSX::XLValueType::Boolean:
      return v.get<bool>() ? "Yes" : "No";
    case OpenXLSX::XLValueType::Integer:
      return std::to_string(v.get<int64_t>());
    case OpenXLSX::XLValueType::Float: {
      char buf[64];
      const auto res = std::to_chars(buf, buf + sizeof(buf), v.get<double>());
      return std::string(buf, res.ptr);
    }
    case OpenXLSX::XLValueType::Error:
      return {};
    default:
      return v.get<std::string>();
  }
}

bool ImportXlsxFile(const std::filesystem::path& file, CodeLibraryImportResult* out, std::string* err) {
  try {
    OpenXLSX::XLDocument doc;
    doc.open(file.u8string());
    const std::vector<std::string> sheetNames = doc.workbook().worksheetNames();
    if (sheetNames.empty()) {
      doc.close();
      if (err) *err = "Excel workbook contains no worksheets.";
      return false;
    }

    // Prefer a sheet named "Field Codes" (case-insensitive); otherwise fall back to the first worksheet.
    std::string chosenSheet = sheetNames.front();
    for (const std::string& name : sheetNames) {
      if (LowerAscii(Trim(name)) == "field codes") {
        chosenSheet = name;
        break;
      }
    }

    OpenXLSX::XLWorksheet wks = doc.workbook().worksheet(chosenSheet);
    const std::uint32_t rowCount = wks.rowCount();
    const std::uint16_t colCount = wks.columnCount();

    std::vector<std::vector<std::string>> rows;
    rows.reserve(rowCount);
    for (std::uint32_t r = 1; r <= rowCount; ++r) {
      std::vector<std::string> row;
      row.reserve(colCount);
      bool anyNonEmpty = false;
      for (std::uint16_t c = 1; c <= colCount; ++c) {
        std::string text = Trim(XlCellToString(wks.cell(r, c).value()));
        if (!text.empty()) anyNonEmpty = true;
        row.push_back(std::move(text));
      }
      if (anyNonEmpty) rows.push_back(std::move(row));
    }
    doc.close();

    const std::string stem = file.stem().u8string();
    return ImportTableRows(rows, /*carlsonHint=*/false, "Excel / Google Sheets Workbook (.xlsx)",
                           stem.empty() ? "Imported Excel Library" : stem.c_str(), out, err);
  } catch (const std::exception& ex) {
    if (err) *err = std::string("Could not read Excel workbook: ") + ex.what();
    return false;
  }
}

std::string CsvEscape(const std::string& s) {
  if (s.find_first_of(",\"\r\n") == std::string::npos) return s;
  std::string out = "\"";
  for (char ch : s) {
    if (ch == '"') out.push_back('"');
    out.push_back(ch);
  }
  out.push_back('"');
  return out;
}

bool AtomicReplaceFile(const std::filesystem::path& tmp, const std::filesystem::path& dst, std::string* err) {
#if defined(_WIN32)
  if (MoveFileExW(tmp.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) == 0) {
    std::error_code ec;
    std::filesystem::remove(tmp, ec);
    if (err) *err = "Could not replace destination file.";
    return false;
  }
#else
  std::error_code ec;
  std::filesystem::rename(tmp, dst, ec);
  if (ec) {
    std::error_code rmEc;
    std::filesystem::remove(tmp, rmEc);
    if (err) *err = "Could not replace destination file.";
    return false;
  }
#endif
  return true;
}

}  // namespace

bool ImportCodeLibraryText(std::string_view text, std::string_view filenameHint, CodeLibraryImportResult* out,
                           std::string* err, CodeLibraryImportFormat format) {
  if (!out) return false;
  *out = {};
  const std::string clean = StripUtf8Bom(text);
  const std::string trimmed = Trim(clean);
  if (trimmed.empty()) {
    if (err) *err = "Code library file is empty.";
    return false;
  }

  const std::string lowerHint = LowerAscii(filenameHint);
  const bool extJson = lowerHint.size() >= 5 && lowerHint.compare(lowerHint.size() - 5, 5, ".json") == 0;
  const bool extFld = lowerHint.size() >= 4 && lowerHint.compare(lowerHint.size() - 4, 4, ".fld") == 0;
  const bool extXml = (lowerHint.size() >= 4 && lowerHint.compare(lowerHint.size() - 4, 4, ".xml") == 0) ||
                      (lowerHint.size() >= 6 && lowerHint.compare(lowerHint.size() - 6, 6, ".fdb_x") == 0) ||
                      (lowerHint.size() >= 6 && lowerHint.compare(lowerHint.size() - 6, 6, ".f2f_x") == 0);

  if (format == CodeLibraryImportFormat::GoSurveyJson ||
      (format == CodeLibraryImportFormat::Auto && (extJson || trimmed.front() == '{'))) {
    f2f::FieldCodeLibrary lib;
    if (!LibraryFromJsonString(clean, &lib, err)) return false;
    out->detectedFormat = "GoSurvey Code Library (JSON)";
    out->importedCount = lib.entries.size();
    out->library = std::move(lib);
    return true;
  }

  if (format == CodeLibraryImportFormat::Civil3dFigurePrefixXml ||
      format == CodeLibraryImportFormat::Civil3dLineworkXml ||
      format == CodeLibraryImportFormat::Civil3dDescKeyXml ||
      (format == CodeLibraryImportFormat::Auto && (extXml || trimmed.front() == '<'))) {
    return ImportXmlLibrary(clean, out, err);
  }

  std::vector<std::string> lines;
  std::istringstream ss(clean);
  std::string line;
  while (std::getline(ss, line)) lines.push_back(std::move(line));

  if (format == CodeLibraryImportFormat::CarlsonFld || (format == CodeLibraryImportFormat::Auto && extFld)) {
    if (LooksLikeCarlsonKeyValue(lines)) {
      if (ImportCarlsonKeyValueFld(lines, out)) return true;
    }
    return ImportDelimitedTable(lines, /*carlsonHint=*/true, out, err);
  }

  if (LooksLikeCarlsonKeyValue(lines)) {
    if (ImportCarlsonKeyValueFld(lines, out)) return true;
  }
  return ImportDelimitedTable(lines, /*carlsonHint=*/false, out, err);
}

bool ImportCodeLibraryFile(const std::filesystem::path& file, CodeLibraryImportResult* out, std::string* err,
                           CodeLibraryImportFormat format) {
  if (!out) return false;
  *out = {};
  if (file.empty()) {
    if (err) *err = "No code library path provided.";
    return false;
  }
  const std::string ext = LowerAscii(file.extension().u8string());
  if (format == CodeLibraryImportFormat::GoSurveyXlsx ||
      (format == CodeLibraryImportFormat::Auto && ext == ".xlsx")) {
    return ImportXlsxFile(file, out, err);
  }
  std::ifstream in(file, std::ios::binary);
  if (!in) {
    if (err) *err = "Could not open code library file.";
    return false;
  }
  std::ostringstream ss;
  ss << in.rdbuf();
  if (in.bad()) {
    if (err) *err = "Failed reading code library file.";
    return false;
  }
  return ImportCodeLibraryText(ss.str(), file.filename().u8string(), out, err, format);
}

bool ExportLibraryToXlsxFile(const std::filesystem::path& file, const f2f::FieldCodeLibrary& lib, std::string* err) {
  if (file.empty()) {
    if (err) *err = "No destination path provided.";
    return false;
  }
  std::error_code ec;
  if (file.has_parent_path()) std::filesystem::create_directories(file.parent_path(), ec);
  std::filesystem::path tmp = file;
  tmp += ".tmp.xlsx";
  try {
    OpenXLSX::XLDocument doc;
    doc.create(tmp.u8string(), true);
    auto wb = doc.workbook();
    OpenXLSX::XLWorksheet wks = wb.worksheet("Sheet1");
    wks.setName("Field Codes");

    const char* headers[] = {"Code",      "Kind",        "Layer",        "Color",      "Linetype",
                             "Full Description", "Breakline", "3D", "Point Style", "Block Symbol",
                             "Block Scale", "Auto Arc", "Square Corners", "Utility Structure", "Tree"};
    for (std::uint16_t c = 0; c < 15; ++c) {
      wks.cell(1, static_cast<std::uint16_t>(c + 1)).value() = std::string(headers[c]);
    }
    std::uint32_t row = 2;
    for (const f2f::FieldCodeEntry& e : lib.entries) {
      if (e.code.empty()) continue;
      wks.cell(row, 1).value() = e.code;
      wks.cell(row, 2).value() = (e.kind == f2f::FeatureKind::Line) ? std::string("Line") : std::string("Point");
      wks.cell(row, 3).value() = e.layer.empty() ? std::string("0") : e.layer;
      wks.cell(row, 4).value() = e.color.empty() ? std::string("ByLayer") : e.color;
      wks.cell(row, 5).value() = e.linetype.empty() ? std::string("ByLayer") : e.linetype;
      wks.cell(row, 6).value() = e.fullDescription;
      wks.cell(row, 7).value() = e.breakline ? std::string("Yes") : std::string("No");
      wks.cell(row, 8).value() = e.connect3d ? std::string("Yes") : std::string("No");
      wks.cell(row, 9).value() = e.pointStyleName;
      wks.cell(row, 10).value() = e.blockName;
      wks.cell(row, 11).value() = (std::isfinite(e.blockScale) && e.blockScale > 0.0) ? e.blockScale : 1.0;
      wks.cell(row, 12).value() = std::string(ArcFitName(e.arcFit));
      wks.cell(row, 13).value() = e.squareCorners ? std::string("Yes") : std::string("No");
      wks.cell(row, 14).value() = e.utilityStructure ? std::string("Yes") : std::string("No");
      wks.cell(row, 15).value() = e.treeFeature ? std::string("Yes") : std::string("No");
      ++row;
    }

    wb.addWorksheet("Instructions");
    OpenXLSX::XLWorksheet info = wb.worksheet("Instructions");
    info.cell(1, 1).value() = std::string("GoSurvey Field-to-Finish Template Set: ") + lib.name;
    info.cell(3, 1).value() =
        std::string("Edit the 'Field Codes' tab in Microsoft Excel or Google Sheets (File -> Import -> Upload).");
    info.cell(4, 1).value() =
        std::string("Import this .xlsx file (or a downloaded .csv) back into GoSurvey via F2FLIBRARY or F2FTEMPLATE.");
    info.cell(6, 1).value() =
        std::string("Control codes: BEG/B (begin), END/E (end), CLO/CLS/C (close), PC (begin arc), PT (end arc), RECT [L|R] [width] (rectangle).");

    doc.save();
    doc.close();
  } catch (const std::exception& ex) {
    std::error_code rmEc;
    std::filesystem::remove(tmp, rmEc);
    if (err) *err = std::string("Could not write Excel workbook: ") + ex.what();
    return false;
  }
  return AtomicReplaceFile(tmp, file, err);
}

bool ExportLibraryToCsvFile(const std::filesystem::path& file, const f2f::FieldCodeLibrary& lib, std::string* err) {
  if (file.empty()) {
    if (err) *err = "No destination path provided.";
    return false;
  }
  std::error_code ec;
  if (file.has_parent_path()) std::filesystem::create_directories(file.parent_path(), ec);
  std::filesystem::path tmp = file;
  tmp += ".tmp";
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (!out) {
      if (err) *err = "Could not create temporary CSV template file.";
      return false;
    }
    out << "Code,Kind,Layer,Color,Linetype,Full Description,Breakline,3D,Point Style,Block Symbol,Block Scale,Auto Arc,Square Corners,Utility Structure,Tree\r\n";
    for (const f2f::FieldCodeEntry& e : lib.entries) {
      if (e.code.empty()) continue;
      char scBuf[64];
      const double sc = (std::isfinite(e.blockScale) && e.blockScale > 0.0) ? e.blockScale : 1.0;
      const auto scRes = std::to_chars(scBuf, scBuf + sizeof(scBuf), sc);
      out << CsvEscape(e.code) << ',' << (e.kind == f2f::FeatureKind::Line ? "Line" : "Point") << ','
          << CsvEscape(e.layer.empty() ? "0" : e.layer) << ','
          << CsvEscape(e.color.empty() ? "ByLayer" : e.color) << ','
          << CsvEscape(e.linetype.empty() ? "ByLayer" : e.linetype) << ',' << CsvEscape(e.fullDescription) << ','
          << (e.breakline ? "Yes" : "No") << ',' << (e.connect3d ? "Yes" : "No") << ','
          << CsvEscape(e.pointStyleName) << ',' << CsvEscape(e.blockName) << ','
          << std::string_view(scBuf, static_cast<std::size_t>(scRes.ptr - scBuf)) << ',' << ArcFitName(e.arcFit)
          << ',' << (e.squareCorners ? "Yes" : "No") << ',' << (e.utilityStructure ? "Yes" : "No") << ','
          << (e.treeFeature ? "Yes" : "No") << "\r\n";
    }
    out.flush();
    if (!out.good()) {
      if (err) *err = "Failed writing CSV template file.";
      return false;
    }
  }
  return AtomicReplaceFile(tmp, file, err);
}

std::size_t MergeFieldCodeLibraries(f2f::FieldCodeLibrary& dst, const f2f::FieldCodeLibrary& src) {
  std::size_t touched = 0;
  for (const f2f::FieldCodeEntry& incoming : src.entries) {
    if (incoming.code.empty()) continue;
    bool updated = false;
    for (f2f::FieldCodeEntry& existing : dst.entries) {
      if (f2f::CodeEqualsIgnoreCase(existing.code, incoming.code)) {
        existing = incoming;
        updated = true;
        break;
      }
    }
    if (!updated) dst.entries.push_back(incoming);
    ++touched;
  }
  for (const f2f::TreeSpeciesEntry& sp : src.treeSpecies) {
    if (sp.code.empty() || sp.fullName.empty()) continue;
    bool updated = false;
    for (f2f::TreeSpeciesEntry& ex : dst.treeSpecies) {
      if (f2f::CodeEqualsIgnoreCase(ex.code, sp.code)) {
        ex = sp;
        updated = true;
        break;
      }
    }
    if (!updated) dst.treeSpecies.push_back(sp);
  }
  for (const f2f::FieldCodeAlias& alias : src.aliases) {
    if (!alias.fromCode.empty() && !alias.toCode.empty()) {
      dst.SetAlias(alias.fromCode, alias.toCode);
    }
  }
  return touched;
}

}  // namespace f2fio

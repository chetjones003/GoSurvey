#include "CadCommandsInternal.hpp"
#include "surface/CadSurfaceInternal.hpp"

#include <fstream>

#include <GoSurvey/UI/FileDialogs.hpp>

namespace {
CadTable VolumeTable(AppCommandState& st) {
  CadTable tbl;
  tbl.cols = 2;
  tbl.cells = {"Item", "Value"};
  if (st.hasLastVolumeResult)
    AppendVolumeTableItemValue(st, st.lastVolumeResult, &tbl.cells);
  for (const auto& row : st.volumeDashboard.rows) {
    if (!row.hasResult)
      continue;
    tbl.cells.push_back(row.label.empty() ? std::string("Row") : row.label);
    tbl.cells.push_back(FormatVolume(row.result.netFt3, st.drawing.drawingInsUnits, st.displayLinearPrecision));
  }
  if (const TextStyle* ts = ActiveTextStyle(st))
    tbl.fontFamily = ts->fontFamily;
  tbl.plottedHeightInches = st.drawing.defaultPlottedTextHeightInches;
  CadTableFitToContent(&tbl, st.drawing.modelUnitsPerPlottedInch);
  tbl.cellAlignments.assign(tbl.cells.size(), kCadTableMiddleCenter);
  tbl.insZ = CadCommitElevation(st);
  return tbl;
}

void AddVolumeTable(AppCommandState& st, CadTable tbl, std::vector<std::string>& log) {
  if (RefuseReadOnlyProject(st, "VOLTABLE", log)) return;
  PushUndoSnapshot(st, "VOLTABLE");
  st.drawing.cadTables.push_back(std::move(tbl));
  AppendNewObjectAttrs(st, st.drawing.cadTableAttrs, st.drawing.cadTables.size(), ObjectLayerKind::Table, {});  // REQ-361
  EnsureAttrCounts(st);
  BumpCadGpuCache(st);
  log.push_back("VOLREPORT TABLE — TABLE inserted.");
}
}  // namespace

void InsertVolumeTable(AppCommandState& st, double x, double y, std::vector<std::string>& log) {
  CadTable tbl = VolumeTable(st);
  tbl.insX = x;
  tbl.insY = y;
  AddVolumeTable(st, std::move(tbl), log);
}

void RunVolReport(AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
  const std::string verb = StringUtil::toLowerAsciiCopy(StringUtil::trimCopy(args));
  const bool pick = verb == "table pick", wantTable = verb == "table" || pick;
  if (!wantTable && !verb.empty()) {
    log.push_back("VOLREPORT — usage: VOLREPORT [TABLE [PICK]] | VOLTABLE [PICK]. PICK asks where the table goes.");
    return;
  }
  if (RefuseReadOnlyProject(st, wantTable ? "VOLTABLE" : "VOLREPORT", log)) return;
  // The newest result, whether VOLUMES or the dashboard worked it out, so the text and the table agree.
  const std::string& text = st.lastVolumeReportText;
  const SurfaceVolumeResult* numbers = st.hasLastVolumeResult ? &st.lastVolumeResult : nullptr;
  if (!numbers && st.volumeDashboard.rows.empty()) {
    log.push_back(wantTable ? "VOLREPORT TABLE — no volume result to insert."
                            : "VOLREPORT — no volume result to insert.");
    return;
  }
  if (pick) {
    StartSurfacePickCommand(st, {}, stepengine::SurfacePickMode::VolumeTable, {}, log);
    return;
  }
  if (wantTable) {
    CadTable tbl = VolumeTable(st);
    tbl.insY = tbl.height;
    AddVolumeTable(st, std::move(tbl), log);
    return;
  }
  PushUndoSnapshot(st, "VOLREPORT");
  CadAnnotation ann;
  ann.kind = CadAnnotation::Kind::Mtext;
  ann.boxMinX = 0.0;
  ann.boxMinY = 0.0;
  ann.boxMaxX = 40.0;
  ann.boxMaxY = 12.0;
  ann.insX = 0.0;
  ann.insY = 0.0;
  ann.text = text;
  ann.plottedHeightInches = st.drawing.defaultPlottedTextHeightInches;
  ann.insZ = CadCommitElevation(st);
  StampActiveTextStyleOnNewText(st, ann);
  st.drawing.cadAnnotations.push_back(std::move(ann));
  EnsureAttrCounts(st);
  BumpCadGpuCache(st);
  log.push_back("VOLREPORT — MTEXT inserted.");
}

void RunVolCsv(AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
  std::string path = StringUtil::trimCopy(args);
  if (path.empty()) {
    char buf[1024] = {};
    if (!BrowseSaveFileCsvUtf8(buf, sizeof(buf), "volumes.csv") || buf[0] == '\0') {
      log.push_back("VOLCSV — cancelled.");
      return;
    }
    path = buf;
  }
  if (st.volumeDashboard.rows.empty() && !st.hasLastVolumeResult) {
    log.push_back("VOLCSV — no volume result to export.");
    return;
  }
  std::ofstream f(path);
  if (!f) {
    log.push_back("VOLCSV — could not write \"" + path + "\".");
    return;
  }
  const int p = st.displayLinearPrecision;
  const int units = st.drawing.drawingInsUnits;
  const std::string cubic = VolumeUnitLabel(units), square = AreaUnitLabel(units);
  f << "label,base,comparison,cut_" << cubic << ",fill_" << cubic << ",net_" << cubic << ",cut_area_" << square
    << ",fill_area_" << square << ",common_area_" << square << "\n";
  // The unit is in the heading, so a cell holds the bare number and a spreadsheet can add it up.
  const auto number = [&](double v) { return FormatLinear(VolumeInCountedUnit(v, units), p); };
  auto emit = [&](const std::string& label, const std::string& base, const std::string& comparison,
                  const SurfaceVolumeResult& r) {
    f << '"' << label << '"' << ',' << '"' << base << '"' << ',' << '"' << comparison << '"' << ','
      << number(r.cutFt3) << ',' << number(r.fillFt3) << ',' << number(r.netFt3)
      << ',' << FormatLinear(r.cutAreaFt2, p) << ',' << FormatLinear(r.fillAreaFt2, p) << ','
      << FormatLinear(r.commonAreaFt2, p) << '\n';
  };
  for (const auto& row : st.volumeDashboard.rows) {
    if (row.hasResult)
      emit(row.label.empty() ? "row" : row.label, SurfaceNameForId(st, row.baseSurfaceId),
           SurfaceNameForId(st, row.comparisonSurfaceId), row.result);
  }
  if (st.hasLastVolumeResult)  // under the names it was worked out for, not whatever the dashboard shows now
    emit(st.lastVolumeIsLive ? "live" : "volumes", st.lastVolumeBaseName, st.lastVolumeComparisonName,
         st.lastVolumeResult);
  log.push_back("VOLCSV — wrote \"" + path + "\".");
}

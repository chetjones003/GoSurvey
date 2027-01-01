#include "CadSurfaceEdit.hpp"

#include <GoSurvey/Core/StringUtil.hpp>
#include "SurfaceStyle.hpp"
#include "alignment/CadAlignmentCommands.hpp"  // ActiveProjectPointsReadOnly
#include <GoSurvey/Terrain/surfaceanalysis.hpp>
#include <GoSurvey/Terrain/surfacestats.hpp>

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <utility>

namespace surfedit {
namespace {

const char* kBandPalette[] = {"#3148F5", "#31A2F5", "#31F5C8", "#7CF531", "#F5E631", "#F5A031", "#F53131",
                              "#C831F5"};

bool ValidIndex(const AppCommandState& cmd, int si) {
  return si >= 0 && si < static_cast<int>(cmd.drawing.cadSurfaces.size());
}

/// Whether the definition of surface \p si may be changed. Says why not in \p log, if there is one.
bool DefinitionEditable(const AppCommandState& cmd, int si, std::vector<std::string>* log) {
  if (!ValidIndex(cmd, si))
    return false;
  const CadSurface& s = cmd.drawing.cadSurfaces[static_cast<size_t>(si)];
  const bool project = ActiveProjectPointsReadOnly(cmd);
  if (log && (project || s.dataShortcutReadOnly))
    log->push_back(project ? "The project is read-only; nothing was changed." : "Surface reference \"" + s.name + "\" is read-only.");
  return !project && !s.dataShortcutReadOnly;
}

void SubmitLine(AppCommandState& cmd, std::vector<std::string>& log, const std::string& line) {
  std::vector<char> buf(line.begin(), line.end());
  buf.push_back('\0');
  ProcessCommandLineSubmit(buf.data(), static_cast<int>(buf.size()), cmd, log);
}

/// Why \p name cannot be surface \p si's name, or empty when it can. Logged by the callers.
std::string NameRefusal(const AppCommandState& cmd, int si, const std::string& name) {
  const CadSurface& s = cmd.drawing.cadSurfaces[static_cast<size_t>(si)];
  if (name.empty())
    return "Surface name cannot be empty \xe2\x80\x94 keeping \"" + s.name + "\".";
  const int clash = FindSurfaceIndex(cmd, name);
  if (clash >= 0 && clash != si)
    return "A surface named \"" + name + "\" already exists \xe2\x80\x94 rename refused.";
  return {};
}

template <typename T>
bool MoveInVector(std::vector<T>& v, size_t i, int delta) {
  const long long j = static_cast<long long>(i) + delta;
  if (i >= v.size() || j < 0 || j >= static_cast<long long>(v.size()))
    return false;
  std::swap(v[i], v[static_cast<size_t>(j)]);
  return true;
}

bool MoveAddedPointTriple(std::vector<double>& v, size_t i, int delta) {
  if (v.size() % 3u != 0u)
    return false;
  const size_t n = v.size() / 3;
  const long long j = static_cast<long long>(i) + delta;
  if (i >= n || j < 0 || j >= static_cast<long long>(n))
    return false;
  for (size_t k = 0; k < 3; ++k)
    std::swap(v[i * 3 + k], v[static_cast<size_t>(j) * 3 + k]);
  return true;
}

/// The created surface carries the dialog's description, style and layer. It was created on its
/// Object Layers layer (REQ-361); a layer picked in the dialog (always one of the drawing's own)
/// replaces it. The unpicked default is left to the creator, which also falls back to the row's layer
/// when the name cannot be part of a layer name.
void ApplyCreatedFields(AppCommandState& cmd, const CreateRequest& req) {
  assert(!req.name.empty());
  const int ni = FindSurfaceIndex(cmd, req.name);
  assert(ni >= 0);
  if (ni < 0)
    return;
  CadSurface& s = cmd.drawing.cadSurfaces[static_cast<size_t>(ni)];
  s.description = req.description;
  s.styleName = req.styleName;
  const std::string chosen = StringUtil::trimCopy(req.layer);
  if (static_cast<size_t>(ni) < cmd.drawing.cadSurfaceAttrs.size() && !chosen.empty() &&
      chosen != ResolveObjectLayer(cmd.drawing.drawingSettings, ObjectLayerKind::Surface, req.name) &&
      !cmd.drawing.drawingSettings.ObjectLayer(ObjectLayerKind::Surface).locked)
    cmd.drawing.cadSurfaceAttrs[static_cast<size_t>(ni)].layer = EnsureDrawingLayer(cmd, chosen);
}

}  // namespace

std::string NextSurfaceName(const AppCommandState& cmd) {
  std::string base = "Surface";
  if (FindSurfaceIndex(cmd, base) < 0)
    return base;
  for (int n = 2; n < 10000; ++n) {
    const std::string candidate = base + " (" + std::to_string(n) + ")";
    if (FindSurfaceIndex(cmd, candidate) < 0)
      return candidate;
  }
  return base;
}

bool ElevationRange(const CadSurface& s, double* lo, double* hi) {
  if (!s.tin)
    return false;
  const SurfaceStats stats = ComputeSurfaceStats(s.tin->vertsXyz, s.tin->indices);
  *lo = stats.minZ;
  *hi = stats.maxZ;
  return stats.built;
}

namespace {

/// The style of surface \p si, copied first when other surfaces share it. A surface that names no style draws with
/// Standard, so that is the one it owns.
SurfaceStyle& OwnStyle(AppCommandState& cmd, int si, std::vector<std::string>& log) {
  DetachSurfaceStyleIfShared(cmd, static_cast<size_t>(si), &log);
  auto& styles = cmd.drawing.surfaceStyles;
  SurfaceStyle* named = SurfaceStyles::Find(styles, cmd.drawing.cadSurfaces[static_cast<size_t>(si)].styleName);
  return named ? *named : SurfaceStyles::EnsureStandard(styles);
}

std::vector<double> SortedAnalysisValues(const CadTin& tin, SurfaceAnalysisMode mode) {
  std::vector<double> values;
  const auto& v = tin.vertsXyz;
  for (size_t i = 0; i + 2 < tin.indices.size(); i += 3) {
    const size_t a = tin.indices[i] * size_t{3}, b = tin.indices[i + 1] * size_t{3}, c = tin.indices[i + 2] * size_t{3};
    const AnalysisTriangle t{v[a], v[a + 1], v[a + 2], v[b], v[b + 1], v[b + 2], v[c], v[c + 1], v[c + 2]};
    double value = 0.0;
    if (TriangleAnalysisValue(t, mode, &value))
      values.push_back(value);
  }
  std::sort(values.begin(), values.end());
  return values;
}

/// Bounds that put about the same number of values in each range. Slopes need this: a few curb and wall triangles are so
/// steep that equal steps would leave all the rest of the ground in the first range.
std::vector<double> EqualCountBounds(const std::vector<double>& sorted, int count) {
  std::vector<double> bounds;
  for (int i = 1; i <= count && !sorted.empty(); ++i) {
    const double bound = sorted[(sorted.size() * static_cast<size_t>(i) - 1) / static_cast<size_t>(count)];
    if (bounds.empty() || bound > bounds.back())
      bounds.push_back(bound);
  }
  return bounds;
}

}  // namespace

std::string CreateSurface(AppCommandState& cmd, const CreateRequest& req, std::vector<std::string>& log) {
  if (req.name.empty())
    return "A surface needs a name.";
  if (FindSurfaceIndex(cmd, req.name) >= 0)
    return "A surface named \"" + req.name + "\" already exists.";
  const auto lastLog = [&](const char* fallback) { return log.empty() ? std::string(fallback) : log.back(); };

  switch (req.kind) {
  case CreateKind::TinVolume:
  case CreateKind::GridVolume: {
    if (req.volumeBase.empty() || req.volumeComparison.empty())
      return "Pick a base surface and a comparison surface.";
    if (req.volumeBase == req.volumeComparison)
      return "Base and comparison must be different surfaces.";
    if (req.kind == CreateKind::TinVolume) {
      PushUndoSnapshot(cmd, "Create volume surface");
      if (CreateSurfaceFromVolumeParents(cmd, req.name, req.volumeBase, req.volumeComparison, log) < 0)
        return lastLog("Could not create the volume surface.");
    } else {
      SubmitLine(cmd, log, "SURFACECREATEVOLGRID " + req.name + ", " + req.volumeBase + ", " + req.volumeComparison);
      if (FindSurfaceIndex(cmd, req.name) < 0)
        return lastLog("Could not create the grid volume surface.");
    }
    break;
  }
  case CreateKind::Grid: {
    if (req.gridSpacingX <= 0.0 || req.gridSpacingY <= 0.0)
      return "Grid spacing must be positive.";
    char grid[160];
    std::snprintf(grid, sizeof(grid), ", %.17g, %.17g, %.17g, %.17g, %d, %d", req.gridOriginX, req.gridOriginY,
                  req.gridSpacingX, req.gridSpacingY, req.gridCols, req.gridRows);
    SubmitLine(cmd, log, "SURFACECREATEGRID " + req.name + grid);
    if (FindSurfaceIndex(cmd, req.name) < 0)
      return lastLog("Could not create the grid surface.");
    break;
  }
  case CreateKind::Corridor: {
    SubmitLine(cmd, log, "SURFACECREATECORR " + req.name);
    if (FindSurfaceIndex(cmd, req.name) < 0)
      return lastLog("Could not create the corridor surface.");
    break;
  }
  case CreateKind::Tin:
  default: {
    PushUndoSnapshot(cmd, "Create surface");
    if (CreateSurfaceFromPointGroups(cmd, req.name, {}, log) < 0)
      return lastLog("Could not create the surface.");
    break;
  }
  }
  ApplyCreatedFields(cmd, req);
  return {};
}

bool ApplySurfaceInfo(AppCommandState& cmd, int si, const std::string& name, const std::string& description,
                      const std::string& styleName, std::vector<std::string>& log) {
  if (!ValidIndex(cmd, si))
    return false;
  const std::string why = NameRefusal(cmd, si, name);
  if (!why.empty()) {
    log.push_back(why);
    return false;
  }
  CadSurface& s = cmd.drawing.cadSurfaces[static_cast<size_t>(si)];
  PushUndoSnapshot(cmd, "Surface properties");
  s.name = name;
  s.description = description;
  s.styleName = styleName;
  BumpCadGpuCache(cmd);
  return true;
}

bool RenameSurface(AppCommandState& cmd, int si, const std::string& newName, std::vector<std::string>& log) {
  if (!ValidIndex(cmd, si))
    return false;
  const std::string why = NameRefusal(cmd, si, newName);
  if (!why.empty()) {
    log.push_back(why);
    return false;
  }
  CadSurface& s = cmd.drawing.cadSurfaces[static_cast<size_t>(si)];
  PushUndoSnapshot(cmd, "Rename surface");
  log.push_back("Renamed surface \"" + s.name + "\" to \"" + newName + "\".");
  s.name = newName;
  BumpCadGpuCache(cmd);
  return true;
}

void AssignSurfaceStyle(AppCommandState& cmd, int si, const std::string& styleName, std::vector<std::string>& log) {
  if (!ValidIndex(cmd, si))
    return;
  CadSurface& s = cmd.drawing.cadSurfaces[static_cast<size_t>(si)];
  PushUndoSnapshot(cmd, "Surface style");
  s.styleName = styleName;
  BumpCadGpuCache(cmd);
  log.push_back("Surface \"" + s.name + "\" now uses style \"" + styleName + "\".");
}

void RebuildSurface(AppCommandState& cmd, int si, std::vector<std::string>& log) {
  if (!ValidIndex(cmd, si))
    return;
  RunSurfaceRebuild(cmd, cmd.drawing.cadSurfaces[static_cast<size_t>(si)].name, log);
}

void DeleteSurface(AppCommandState& cmd, int si, std::vector<std::string>& log) {
  if (!ValidIndex(cmd, si))
    return;
  PushUndoSnapshot(cmd, "Delete surface");  // undoable in one step (REQ-068)
  log.push_back("Deleted surface \"" + cmd.drawing.cadSurfaces[static_cast<size_t>(si)].name + "\".");
  EraseSurfaceAtIndex(cmd, static_cast<size_t>(si));
}

int CreateFromPointGroups(AppCommandState& cmd, const std::string& name, const std::vector<std::string>& groups,
                          std::vector<std::string>& log) {
  PushUndoSnapshot(cmd, "Create surface");
  return CreateSurfaceFromPointGroups(cmd, name, groups, log);
}

int CreateVolumeFromParents(AppCommandState& cmd, const std::string& name, const std::string& baseName,
                            const std::string& comparisonName, std::vector<std::string>& log) {
  PushUndoSnapshot(cmd, "Create volume surface");
  return CreateSurfaceFromVolumeParents(cmd, name, baseName, comparisonName, log);
}

bool RemoveDefinitionItem(AppCommandState& cmd, int si, DefinitionKind kind, size_t index,
                          std::vector<std::string>& log) {
  if (!DefinitionEditable(cmd, si, &log))
    return false;
  CadSurface& s = cmd.drawing.cadSurfaces[static_cast<size_t>(si)];
  const char* what = "point group";
  switch (kind) {
  case DefinitionKind::PointGroup:
    if (index >= s.sourcePointGroups.size())
      return false;
    PushUndoSnapshot(cmd, "Remove point group from surface");
    s.sourcePointGroups.erase(s.sourcePointGroups.begin() + static_cast<std::ptrdiff_t>(index));
    break;
  case DefinitionKind::Breakline:
    if (index >= s.breaklines.size())
      return false;
    what = "breakline";
    PushUndoSnapshot(cmd, "Remove surface breakline");
    s.breaklines.erase(s.breaklines.begin() + static_cast<std::ptrdiff_t>(index));
    break;
  case DefinitionKind::Boundary:
    if (index >= s.boundaries.size())
      return false;
    what = "boundary";
    PushUndoSnapshot(cmd, "Remove surface boundary");
    s.boundaries.erase(s.boundaries.begin() + static_cast<std::ptrdiff_t>(index));
    break;
  case DefinitionKind::PointFile:
    if (index >= s.sourcePointFiles.size())
      return false;
    what = "point file link";
    PushUndoSnapshot(cmd, "Unlink surface point file");
    s.sourcePointFiles.erase(s.sourcePointFiles.begin() + static_cast<std::ptrdiff_t>(index));
    break;
  case DefinitionKind::Scan:
    if (!s.scan.linked())
      return false;
    what = "point cloud link";
    PushUndoSnapshot(cmd, "Unlink surface from its point cloud");
    s.scan = {};
    break;
  }
  log.push_back("Surface \"" + s.name + "\": removed " + what + " " + std::to_string(index + 1) +
                " from the definition.");
  BumpCadGpuCache(cmd);  // the dynamic rebuild picks this up next frame (REQ-069)
  return true;
}

bool MoveDefinitionItem(AppCommandState& cmd, int si, DefinitionKind kind, size_t index, int delta,
                        std::vector<std::string>& log) {
  if (!DefinitionEditable(cmd, si, &log) || delta == 0)
    return false;
  CadSurface& s = cmd.drawing.cadSurfaces[static_cast<size_t>(si)];
  const long long j = static_cast<long long>(index) + delta;
  if (kind == DefinitionKind::Breakline) {
    if (index >= s.breaklines.size() || j < 0 || j >= static_cast<long long>(s.breaklines.size()))
      return false;
    PushUndoSnapshot(cmd, "Reorder surface breaklines");
    MoveInVector(s.breaklines, index, delta);
  } else if (kind == DefinitionKind::Boundary) {
    if (index >= s.boundaries.size() || j < 0 || j >= static_cast<long long>(s.boundaries.size()))
      return false;
    PushUndoSnapshot(cmd, "Reorder surface boundaries");
    MoveInVector(s.boundaries, index, delta);
  } else {
    return false;
  }
  BumpCadGpuCache(cmd);
  log.push_back("Surface \"" + s.name + "\": reordered the definition.");
  return true;
}

bool AddPointGroup(AppCommandState& cmd, int si, const std::string& groupName, std::vector<std::string>& log) {
  if (!DefinitionEditable(cmd, si, &log))
    return false;
  CadSurface& s = cmd.drawing.cadSurfaces[static_cast<size_t>(si)];
  if (std::find(s.sourcePointGroups.begin(), s.sourcePointGroups.end(), groupName) != s.sourcePointGroups.end())
    return false;
  PushUndoSnapshot(cmd, "Add point group to surface");
  s.sourcePointGroups.push_back(groupName);
  BumpCadGpuCache(cmd);
  log.push_back("Surface \"" + s.name + "\": added point group \"" + groupName + "\".");
  return true;
}

void AddPointFile(AppCommandState& cmd, int si, const std::string& path, const std::string& layoutName,
                  bool firstRowIsHeader, std::vector<std::string>& log) {
  if (!DefinitionEditable(cmd, si, &log))
    return;
  // Straight through the command line, so the window and SURFACEADDFILE cannot disagree about what
  // linking means — including refusing a path that cannot be read, and the undo snapshot.
  std::string line = "SURFACEADDFILE " + cmd.drawing.cadSurfaces[static_cast<size_t>(si)].name + ", " + path + ", " + layoutName;
  if (firstRowIsHeader)
    line += ", HEADER";
  SubmitLine(cmd, log, line);
}

void ImportPointFile(AppCommandState& cmd, int si, size_t fileIndex, std::vector<std::string>& log) {
  if (!DefinitionEditable(cmd, si, &log))
    return;
  // REQ-086's break-the-link, routed through the command so the window and SURFACEIMPORTFILE share
  // one definition of what it does — including refusing to drop the link when nothing imported.
  SubmitLine(cmd, log,
             "SURFACEIMPORTFILE " + cmd.drawing.cadSurfaces[static_cast<size_t>(si)].name + ", " + std::to_string(fileIndex + 1));
}

std::vector<DefinitionRow> DefinitionRows(const CadSurface& s) {
  using Kind = DefinitionRow::Kind;
  std::vector<DefinitionRow> rows;
  rows.reserve(s.sourcePointGroups.size() + s.sourcePointFiles.size() + s.breaklines.size() + s.contourSources.size() +
               s.boundaries.size() + s.swappedEdgePicks.size() + s.addedPointXyz.size() / 3 + s.deletedPointPicks.size());
  const auto numbered = [](const std::string& text, size_t i) { return text.empty() ? "#" + std::to_string(i + 1) : text; };
  for (size_t i = 0; i < s.sourcePointGroups.size(); ++i)
    rows.push_back({"Point Group", s.sourcePointGroups[i], Kind::PointGroup, i});
  for (size_t i = 0; i < s.sourcePointFiles.size(); ++i)
    rows.push_back({"Point File", s.sourcePointFiles[i].path, Kind::PointFile, i});
  if (s.scan.linked())
    rows.push_back({"Point Cloud", std::to_string(s.scan.cloudIds.size()) + " linked", Kind::Scan, 0});
  for (size_t i = 0; i < s.breaklines.size(); ++i)
    rows.push_back({"Breakline", numbered(s.breaklines[i].description, i), Kind::Breakline, i});
  for (size_t i = 0; i < s.contourSources.size(); ++i)
    rows.push_back({"Contour", numbered(s.contourSources[i].description, i), Kind::Contour, i});
  for (size_t i = 0; i < s.boundaries.size(); ++i)
    rows.push_back({s.boundaries[i].kind == CadBoundaryKind::Mask ? "Mask" : "Boundary",
                    numbered(s.boundaries[i].name, i), Kind::Boundary, i});
  for (size_t i = 0; i < s.swappedEdgePicks.size(); ++i)
    rows.push_back({"Edit", "Edge swap #" + std::to_string(i + 1), Kind::EdgeSwap, i});
  for (size_t i = 0; i < s.addedPointXyz.size() / 3; ++i)
    rows.push_back({"Edit", "Added point #" + std::to_string(i + 1), Kind::AddedPoint, i});
  for (size_t i = 0; i < s.deletedPointPicks.size(); ++i)
    rows.push_back({"Edit", "Deleted point #" + std::to_string(i + 1), Kind::DeletedPoint, i});
  return rows;
}

bool CanMoveDefinitionRow(const std::vector<DefinitionRow>& rows, int sel, int delta) {
  if (rows.empty() || sel < 0 || sel >= static_cast<int>(rows.size()))
    return false;
  const int j = sel + delta;
  if (j < 0 || j >= static_cast<int>(rows.size()))
    return false;
  return rows[static_cast<size_t>(sel)].kind == rows[static_cast<size_t>(j)].kind;
}

bool MoveDefinitionRow(AppCommandState& cmd, int si, const std::vector<DefinitionRow>& rows, int sel, int delta) {
  if (!DefinitionEditable(cmd, si, nullptr) || !CanMoveDefinitionRow(rows, sel, delta))
    return false;
  CadSurface& s = cmd.drawing.cadSurfaces[static_cast<size_t>(si)];
  const DefinitionRow& r = rows[static_cast<size_t>(sel)];
  PushUndoSnapshot(cmd, "Reorder surface definition");
  using Kind = DefinitionRow::Kind;
  switch (r.kind) {
  case Kind::PointGroup: MoveInVector(s.sourcePointGroups, r.index, delta); break;
  case Kind::PointFile: MoveInVector(s.sourcePointFiles, r.index, delta); break;
  case Kind::Breakline: MoveInVector(s.breaklines, r.index, delta); break;
  case Kind::Contour: MoveInVector(s.contourSources, r.index, delta); break;
  case Kind::Boundary: MoveInVector(s.boundaries, r.index, delta); break;
  case Kind::EdgeSwap: MoveInVector(s.swappedEdgePicks, r.index, delta); break;
  case Kind::AddedPoint: MoveAddedPointTriple(s.addedPointXyz, r.index, delta); break;
  case Kind::DeletedPoint: MoveInVector(s.deletedPointPicks, r.index, delta); break;
  case Kind::Scan: break;  // there is one row of them
  }
  BumpCadGpuCache(cmd);
  return true;
}

void SetAnalysisMode(AppCommandState& cmd, int si, SurfaceAnalysisMode mode, std::vector<std::string>& log) {
  if (!ValidIndex(cmd, si))
    return;
  PushUndoSnapshot(cmd, "Surface analysis");  // before the style is copied, so one undo takes the copy back too
  SurfaceStyle& st = OwnStyle(cmd, si, log);
  st.analysisMode = mode;
  BumpCadGpuCache(cmd);
}

void RunAnalysisBands(AppCommandState& cmd, int si, int count, std::vector<std::string>& log) {
  if (!ValidIndex(cmd, si) || count < 1)
    return;
  const CadSurface& surface = cmd.drawing.cadSurfaces[static_cast<size_t>(si)];
  double lo = 0.0, hi = 0.0;
  if (!ElevationRange(surface, &lo, &hi))
    return;
  const int n = std::min(count, 64);
  PushUndoSnapshot(cmd, "Surface analysis ranges");
  SurfaceStyle& st = OwnStyle(cmd, si, log);
  const SurfaceAnalysisMode mode = st.analysisMode == SurfaceAnalysisMode::None ? SurfaceAnalysisMode::Elevation : st.analysisMode;
  st.analysisMode = mode;
  st.bands.clear();

  // Volume surfaces default to rounded cut/fill intervals anchored strictly at 0.0 with graduated
  // pastel-to-deep red (cut) and green (fill) fills matching standard earthwork exhibits.
  if (surface.isVolumeSurface() && mode == SurfaceAnalysisMode::Elevation) {
    const double cutMax = std::max(0.0, -lo);
    const double fillMax = std::max(0.0, hi);
    const double maxTotal = cutMax + fillMax;
    static constexpr double kSteps[] = {0.25, 0.5, 1.0, 2.0, 5.0, 10.0, 20.0, 50.0, 100.0};
    double step = maxTotal < 1.5 ? 0.5 : 1.0;
    const int targetMaxBands = std::max(n, 2);
    for (double candidate : kSteps) {
      if (candidate < step) continue;
      const int cBands = cutMax > 1.0e-6 ? std::max(1, static_cast<int>(std::ceil(cutMax / candidate))) : 0;
      const int fBands = fillMax > 1.0e-6 ? std::max(1, static_cast<int>(std::ceil(fillMax / candidate))) : 0;
      step = candidate;
      if (cBands + fBands <= targetMaxBands) break;
    }
    while ((cutMax > 1.0e-6 ? std::ceil(cutMax / step) : 0.0) +
               (fillMax > 1.0e-6 ? std::ceil(fillMax / step) : 0.0) >
           static_cast<double>(targetMaxBands)) {
      step *= 2.0;
    }
    const int nCut = cutMax > 1.0e-6 ? std::max(1, static_cast<int>(std::ceil(cutMax / step))) : 0;
    const int nFill = fillMax > 1.0e-6 ? std::max(1, static_cast<int>(std::ceil(fillMax / step))) : 0;
    auto hexLerp = [](int r0, int g0, int b0, int r1, int g1, int b1, double t) {
      const double u = std::clamp(t, 0.0, 1.0);
      const int r = static_cast<int>(std::lround(r0 + (r1 - r0) * u));
      const int g = static_cast<int>(std::lround(g0 + (g1 - g0) * u));
      const int b = static_cast<int>(std::lround(b0 + (b1 - b0) * u));
      char buf[16];
      std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", r, g, b);
      return std::string(buf);
    };
    // Cut bands: deepest cut (-(nCut-1)*step) up to 0.0, deepest crimson -> soft pink near zero.
    for (int i = nCut - 1; i >= 0; --i) {
      const double upper = i == 0 ? 0.0 : -static_cast<double>(i) * step;
      const double depthT = nCut <= 1 ? 0.35 : static_cast<double>(i) / static_cast<double>(nCut - 1);
      st.bands.push_back({upper, hexLerp(0xF7, 0xC6, 0xC6, 0xD6, 0x45, 0x45, depthT)});
    }
    // Fill bands: +step up to +nFill*step, soft mint near zero -> rich emerald at deepest fill.
    for (int i = 1; i <= nFill; ++i) {
      const double upper = static_cast<double>(i) * step;
      const double depthT = nFill <= 1 ? 0.35 : static_cast<double>(i - 1) / static_cast<double>(nFill - 1);
      st.bands.push_back({upper, hexLerp(0xC2, 0xEB, 0xC2, 0x3A, 0xA3, 0x4E, depthT)});
    }
    if (st.bands.empty())
      st.bands.push_back({0.0, "#D1D5DB"});
    BumpCadGpuCache(cmd);
    return;
  }

  std::vector<double> bounds;
  if (mode == SurfaceAnalysisMode::Slope || mode == SurfaceAnalysisMode::SlopeAngle) {
    bounds = EqualCountBounds(SortedAnalysisValues(*surface.tin, mode), n);
  } else {
    if (mode == SurfaceAnalysisMode::Direction) {
      lo = 0.0;
      hi = 360.0;
    } else if (hi <= lo) {
      hi = lo + 1.0;
    }
    for (int i = 1; i <= n; ++i)
      bounds.push_back(lo + (hi - lo) * (static_cast<double>(i) / static_cast<double>(n)));
  }
  for (size_t i = 0; i < bounds.size(); ++i)
    st.bands.push_back({bounds[i], kBandPalette[i % 8]});
  BumpCadGpuCache(cmd);
}

std::string TrimStyleName(const std::string& s) {
  size_t b = 0, e = s.size();
  while (b < e && (s[b] == ' ' || s[b] == '\t')) ++b;
  while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t')) --e;
  return s.substr(b, e - b);
}

bool RenameStyle(AppCommandState& cmd, size_t idx, const std::string& newName, std::vector<std::string>& log,
                 bool recordUndo) {
  if (idx >= cmd.drawing.surfaceStyles.size())
    return false;
  SurfaceStyle& s = cmd.drawing.surfaceStyles[idx];
  const std::string nm = TrimStyleName(newName);
  if (s.name == SurfaceStyles::kStandardName)
    return false;
  if (nm.empty()) {
    log.push_back("A surface style name cannot be empty \xe2\x80\x94 keeping \"" + s.name + "\".");
    return false;
  }
  if (SurfaceStyles::Find(cmd.drawing.surfaceStyles, nm) && nm != s.name) {
    log.push_back("A surface style named \"" + nm + "\" already exists \xe2\x80\x94 rename refused.");
    return false;
  }
  if (recordUndo)
    PushUndoSnapshot(cmd, "Rename surface style");
  // Every surface referencing the old name is re-pointed, so a rename does not silently orphan them
  // into the Standard fallback.
  for (CadSurface& surf : cmd.drawing.cadSurfaces)
    if (surf.styleName == s.name)
      surf.styleName = nm;
  log.push_back("Renamed surface style \"" + s.name + "\" to \"" + nm + "\".");
  s.name = nm;
  BumpCadGpuCache(cmd);
  return true;
}

bool AddStyle(AppCommandState& cmd, size_t copyFrom, const std::string& name, std::vector<std::string>& log,
              bool recordUndo) {
  const std::string nm = TrimStyleName(name);
  if (copyFrom >= cmd.drawing.surfaceStyles.size() || nm.empty() || SurfaceStyles::Find(cmd.drawing.surfaceStyles, nm) != nullptr)
    return false;
  if (recordUndo)
    PushUndoSnapshot(cmd, "Add surface style");
  SurfaceStyle ns = cmd.drawing.surfaceStyles[copyFrom];
  ns.name = nm;
  cmd.drawing.surfaceStyles.push_back(ns);
  log.push_back("Surface style added: " + nm);
  BumpCadGpuCache(cmd);
  return true;
}

bool DeleteStyle(AppCommandState& cmd, size_t idx, std::vector<std::string>& log, bool recordUndo) {
  if (idx >= cmd.drawing.surfaceStyles.size() || cmd.drawing.surfaceStyles[idx].name == SurfaceStyles::kStandardName)
    return false;
  if (recordUndo)
    PushUndoSnapshot(cmd, "Delete surface style");
  const std::string nm = cmd.drawing.surfaceStyles[idx].name;
  const int used = SurfaceStyles::CountSurfacesResolvingTo(cmd.drawing.cadSurfaces, cmd.drawing.surfaceStyles, nm);
  cmd.drawing.surfaceStyles.erase(cmd.drawing.surfaceStyles.begin() + static_cast<std::ptrdiff_t>(idx));
  // Surfaces keep their styleName on purpose (REQ-070): they fall back to Standard for now, and
  // re-creating a style with that name adopts them back rather than leaving the reference rewritten.
  log.push_back("Surface style deleted: " + nm +
                (used > 0 ? ". " + std::to_string(used) + " surface(s) using it now draw with \"Standard\"."
                          : std::string()));
  BumpCadGpuCache(cmd);
  return true;
}

void SetStyleIntervals(AppCommandState& cmd, size_t idx, double minorFt, double majorFt, bool recordUndo) {
  if (idx >= cmd.drawing.surfaceStyles.size())
    return;
  if (recordUndo)
    PushUndoSnapshot(cmd, "Surface style interval");
  cmd.drawing.surfaceStyles[idx].minorIntervalFt = minorFt;
  cmd.drawing.surfaceStyles[idx].majorIntervalFt = majorFt;
  BumpCadGpuCache(cmd);
}

}  // namespace surfedit

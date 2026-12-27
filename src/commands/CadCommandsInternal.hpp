// CadCommandsInternal.hpp — command-layer helpers shared BETWEEN the translation
// units that CadCommands.cpp was split into (TASK-150 Phase 2, GitHub issue #142).
//
// These are NOT public product API. They are declared here — rather than being
// file-local statics of CadCommands.cpp — only so a cohesive command slice living
// in its own .cpp (CadCommands_Ucs.cpp, …) can call them. Everything here is
// defined once, in CadCommands.cpp.
//
// If a helper is needed by exactly one slice and nothing else, prefer moving it
// into that slice instead of adding it here.

#pragma once

#include <cassert>
#include <cstdio>
#include <vector>

#include "CadEntities.hpp"  // EntityAttributes
#include "CadCommands.hpp"  // complete AppCommandState and the ParseStoragePointZ declaration
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>
#include <GoSurvey/Core/Units.hpp>

[[nodiscard]] inline bool CadUsSurveyFoot(const AppCommandState& st) {
  return st.drawing.drawingSettings.footDefinition == DrawingSettings::FootDefinition::UsSurvey;
}

[[nodiscard]] inline bool CadParseLinear(const AppCommandState& st, std::string_view raw, double* out) {
  return GoSurvey::Core::ParseLinearMeasurement(raw, out, st.drawing.drawingInsUnits, CadUsSurveyFoot(st));
}

/// A duplicate is a NEW entity, so it takes the source's layer, colour and linetype but NOT its id.
/// Zero is the "unassigned" marker `MakeNewEntityAttrs` already uses; `EnsureEntityIds` sweeps on the
/// next `BumpCadGpuCache` and hands out a fresh one. Copying the id across instead — which both
/// duplicate paths did until 2026-08-20 — leaves two entities claiming one identity, and every
/// id-keyed lookup then resolves to whichever the sweep reaches first. A surface tracking a
/// breakline by id (REQ-069) would silently follow the wrong line. REQ-076; TASK-079 BUG-1.
static inline EntityAttributes DuplicatedEntityAttrs(EntityAttributes a) {
  a.id = 0;
  return a;
}

namespace {

/// Resolve the typed base point into STORAGE coordinates: local X/Y, absolute Z.
///
/// `X,Y` are read in the active UCS like every other coordinate in the program (REQ-154). An
/// optional third component is checked here (field count, a number) before the shared parser sees
/// it, because that parser silently ignores anything past two numbers.
///
/// \p zInUcs reads the whole `x,y,z` through the shared UCS-aware parser, as LINE reads it: on a
/// tilted UCS the typed Z is a distance along the UCS Z axis; on a level frame (World, ELEV, a UCS
/// only moved or turned in plan) it is the absolute elevation — ELEV is only the default for a point
/// typed without a Z (#1797). The pipe commands and every solid command pass it: their 3D points
/// must follow a tilted UCS (#1797: a CYLINDER under `UCS X -90` had its axis along world +Y but its
/// base offset along world Z). Without it (REVCLOUD, which keeps only X and Y) the typed Z is always
/// a world elevation.
///
/// \p relativeBase (storage coordinates) additionally accepts `@dx,dy[,dz]` measured from it, along
/// the active UCS's axes — PIPERUN's next point from its last vertex (REQ-354). Without one, `@` is
/// refused by name: there is nothing for it to be relative to.
bool ParseSolidBasePoint(AppCommandState& st, const std::string& raw, ray3d::Vec3* out,
                         std::vector<std::string>& log, const char* verbUpper,
                         const ray3d::Vec3* relativeBase = nullptr, bool zInUcs = false) {
  const std::string trimmed = StringUtil::trimCopy(raw);
  if (!trimmed.empty() && trimmed[0] == '@') {
    if (!relativeBase) {
      log.push_back(std::string(verbUpper) + " — a relative point (@) needs a previous point. Use X,Y or X,Y,Z.");
      return false;
    }
    const std::string body = StringUtil::trimCopy(trimmed.substr(1));
    const size_t c1 = body.find(',');
    const size_t c2 = (c1 == std::string::npos) ? std::string::npos : body.find(',', c1 + 1);
    if (c2 != std::string::npos && body.find(',', c2 + 1) != std::string::npos) {
      log.push_back(std::string(verbUpper) + " — too many coordinates: @dx,dy or @dx,dy,dz.");
      return false;
    }
    double d[3] = {0.0, 0.0, 0.0};
    const std::string parts[3] = {
        body.substr(0, c1),
        c1 == std::string::npos ? std::string() : body.substr(c1 + 1, c2 == std::string::npos ? std::string::npos
                                                                                              : c2 - c1 - 1),
        c2 == std::string::npos ? std::string("0") : body.substr(c2 + 1)};
    for (int i = 0; i < 3; ++i) {
      const std::string s = StringUtil::trimCopy(parts[i]);
      if (!CadParseLinear(st, s, &d[i])) {
        log.push_back(std::string(verbUpper) + " — could not read the relative point. Use @dx,dy or @dx,dy,dz.");
        return false;
      }
    }
    // Along the UCS axes, as every other `@` in the program is (REQ-154); a vector, so the storage
    // frame's translation does not enter.
    const ray3d::Vec3 delta = ucs::UcsVectorToWorld(st.activeUcs, {d[0], d[1], d[2]});
    *out = ray3d::Add(*relativeBase, delta);
    return std::isfinite(out->x) && std::isfinite(out->y) && std::isfinite(out->z);
  }
  std::string xy = trimmed;
  bool haveZ = false;
  double typedZ = 0.0;

  const size_t c1 = trimmed.find(',');
  const size_t c2 = (c1 == std::string::npos) ? std::string::npos : trimmed.find(',', c1 + 1);
  if (c2 != std::string::npos) {
    // Strict about the field count, because the shared 2D parser is not: it reads two numbers and
    // ignores the rest, so `1,2,3,4` would otherwise land silently at (1,2).
    if (trimmed.find(',', c2 + 1) != std::string::npos) {
      log.push_back(std::string(verbUpper) + " — too many coordinates: X,Y or X,Y,Z.");
      return false;
    }
    const std::string zText = StringUtil::trimCopy(trimmed.substr(c2 + 1));
    double zv = 0.0;
    if (!CadParseLinear(st, zText, &zv)) {
      log.push_back(std::string(verbUpper) + " — elevation must be a number: X,Y,Z.");
      return false;
    }
    typedZ = zv;
    haveZ = true;
    xy = trimmed.substr(0, c2);
  }

  // Read in the UCS, the whole point goes to the UCS-aware parser — after the checks above, so a
  // tilted UCS reports a mistyped point the same way the World UCS does.
  const bool wholeInUcs = zInUcs && !ucs::IsWorld(st.activeUcs);
  double lx = 0.0;
  double ly = 0.0;
  double worldZ = 0.0;
  if (!ParseStoragePointZ(st, wholeInUcs ? trimmed : xy, &lx, &ly, &worldZ, /*allowRelative=*/false, 0.0, 0.0)) {
    log.push_back(std::string(verbUpper) + " — could not read the base point. Use X,Y or X,Y,Z.");
    return false;
  }
  if (wholeInUcs && haveZ) {
    // The caller takes this point's Z from *out. Left published, the typed Z would become the work
    // plane for whatever reads CadWorkPlaneElevation next — a click, a preview — until the GUI
    // re-publishes the cursor (and never, headless).
    st.resolvedPointZValid = false;
    st.resolvedPointZTyped = false;
  }
  out->x = static_cast<double>(lx);
  out->y = static_cast<double>(ly);
  out->z = (haveZ && !wholeInUcs) ? typedZ : worldZ;
  if (!std::isfinite(out->x) || !std::isfinite(out->y) || !std::isfinite(out->z)) {
    log.push_back(std::string(verbUpper) + " — that point is out of range. Use X,Y or X,Y,Z.");
    return false;
  }
  return true;
}

} // namespace

struct AppCommandState;

/// Fresh entity attributes for newly-drawn geometry: current layer, everything
/// else ByLayer / default.
EntityAttributes MakeNewEntityAttrs(const AppCommandState& st);

/// REQ-044: new TEXT / MTEXT adopts the active text style (also a Position Marker's label, REQ-359).
void StampActiveTextStyleOnNewText(AppCommandState& st, CadAnnotation& a);

// --- Draft-state resets (defined together as a cluster in CadCommands.cpp) ---
/// Resets every in-progress draft/prompt tool. Call on command start, cancel, or
/// clear-geometry so no half-collected state leaks into the next command.
void ResetAllCadDraftTools(AppCommandState& st);
void WriteUndoHistoryLogLine(const std::string& msg);

static inline void CommitSurfSwapEdgeLocal(AppCommandState& st, CadSurface& s, double x, double y,
                                    std::vector<std::string>& log) {
  if (s.dataShortcutReadOnly) {
    log.push_back("SURFSWAPEDGE — surface reference \"" + s.name + "\" is read-only.");
    return;
  }
  if (!s.tin || s.tin->indices.size() < 6) {
    log.push_back("SURFSWAPEDGE — \"" + s.name + "\" is not a built TIN.");
    return;
  }
  auto trial = std::make_shared<CadTin>(*s.tin);
  if (!TinSwapInteriorEdgeNear(trial->vertsXyz, trial->indices, x, y)) {
    log.push_back("SURFSWAPEDGE — pick is not on an interior edge.");
    return;
  }
  PushUndoSnapshot(st, "Swap TIN edge");
  s.swappedEdgePicks.emplace_back(x, y);
  s.tin = std::move(trial);
  BumpCadGpuCache(st);
  log.push_back("SURFSWAPEDGE — swapped an interior edge on \"" + s.name + "\".");
}

static bool SurfaceRefusesPointEdits(const CadSurface& s, const char* cmd, std::vector<std::string>& log) {
  assert(cmd != nullptr);
  assert(cmd[0] != '\0');
  if (s.dataShortcutReadOnly) {
    log.push_back(std::string(cmd) + " — surface reference \"" + s.name + "\" is read-only.");
    return true;
  }
  if (s.kind == SurfaceKind::Tin && !s.isVolumeSurface())
    return false;
  log.push_back(std::string(cmd) + " — \"" + s.name + "\" is not a TIN surface.");
  return true;
}

// A TIN imported from a Civil 3D DWG is a fixed triangulation with no definition (no point groups, files, added
// points, breaklines, contours, boundaries or corridor). Point edits would be rebuilt from the edits alone and
// replace the imported triangulation, so they are refused rather than silently losing it.
static bool SurfaceIsImportedFixedTin(const CadSurface& s) {
  return s.importedFixedTin && s.tin && !s.isVolumeSurface() && s.sourcePointGroups.empty() && s.sourcePointFiles.empty() &&
         s.addedPointXyz.empty() && s.breaklines.empty() && s.contourSources.empty() && s.boundaries.empty() &&
         s.movedPoints.empty() && s.corridorFeatureLines.empty();
}

static bool RefusesImportedTinPointEdit(const CadSurface& s, const char* command, std::vector<std::string>& log) {
  if (!SurfaceIsImportedFixedTin(s)) return false;
  log.push_back(std::string(command) + " — \"" + s.name + "\" is an imported fixed triangulation with no definition; "
                "point edits would rebuild it from the edits alone and discard the imported surface. Edit the surface in "
                "Civil 3D, or build a new surface from points.");
  return true;
}

static inline void CommitSurfAddPointLocal(AppCommandState& st, CadSurface& s, double x, double y, double z,
                                    std::vector<std::string>& log) {
  if (SurfaceRefusesPointEdits(s, "SURFACEADDPOINT", log))
    return;
  if (RefusesImportedTinPointEdit(s, "SURFACEADDPOINT", log))
    return;
  if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) {
    log.push_back("SURFACEADDPOINT — x, y, and z must be finite numbers.");
    return;
  }
  PushUndoSnapshot(st, "Add surface point");
  s.addedPointXyz.push_back(x);
  s.addedPointXyz.push_back(y);
  s.addedPointXyz.push_back(z);
  BumpCadGpuCache(st);
  log.push_back("SURFACEADDPOINT — added a definition point on \"" + s.name + "\".");
}

static inline void CommitSurfDelPointLocal(AppCommandState& st, CadSurface& s, double x, double y,
                                    std::vector<std::string>& log) {
  if (SurfaceRefusesPointEdits(s, "SURFACEDELPOINT", log))
    return;
  if (RefusesImportedTinPointEdit(s, "SURFACEDELPOINT", log))
    return;
  if (!std::isfinite(x) || !std::isfinite(y)) {
    log.push_back("SURFACEDELPOINT — x and y must be finite numbers.");
    return;
  }
  const bool hasInputs = !s.sourcePointGroups.empty() || !s.sourcePointFiles.empty() || !s.addedPointXyz.empty();
  if (!hasInputs) {
    log.push_back("SURFACEDELPOINT — \"" + s.name + "\" has no definition points to delete.");
    return;
  }
  PushUndoSnapshot(st, "Delete surface point");
  s.deletedPointPicks.emplace_back(x, y);
  BumpCadGpuCache(st);
  log.push_back("SURFACEDELPOINT — recorded a point-delete edit on \"" + s.name + "\".");
}

static inline void CommitSurfMovePointLocal(AppCommandState& st, CadSurface& s, double x1, double y1, double x2, double y2,
                                     double z2, std::vector<std::string>& log) {
  if (SurfaceRefusesPointEdits(s, "SURFACEMOVEPOINT", log))
    return;
  if (RefusesImportedTinPointEdit(s, "SURFACEMOVEPOINT", log))
    return;
  if (!std::isfinite(x1) || !std::isfinite(y1) || !std::isfinite(x2) || !std::isfinite(y2) || !std::isfinite(z2)) {
    log.push_back("SURFACEMOVEPOINT — coordinates must be finite numbers.");
    return;
  }
  PushUndoSnapshot(st, "Move surface point");
  CadSurface::MovedPoint m;
  m.fromX = x1;
  m.fromY = y1;
  m.toX = x2;
  m.toY = y2;
  m.toZ = z2;
  s.movedPoints.push_back(m);
  BumpCadGpuCache(st);
  log.push_back("SURFACEMOVEPOINT — recorded a point-move edit on \"" + s.name + "\".");
}

static inline void CommitSurfDelLineLocal(AppCommandState& st, CadSurface& s, double x, double y,
                                   std::vector<std::string>& log) {
  if (SurfaceRefusesPointEdits(s, "SURFDELLINE", log))
    return;
  if (!s.tin || s.tin->indices.size() < 6) {
    log.push_back("SURFDELLINE — \"" + s.name + "\" is not a built TIN.");
    return;
  }
  auto probe = s.tin->indices;
  if (!TinDeleteInteriorEdgeNear(probe, s.tin->vertsXyz, x, y)) {
    log.push_back("SURFDELLINE — no interior edge within 1 ft of the pick.");
    return;
  }
  PushUndoSnapshot(st, "Delete TIN line");
  s.deletedEdgePicks.emplace_back(x, y);
  BumpCadGpuCache(st);
  log.push_back("SURFDELLINE — recorded an edge-delete edit on \"" + s.name + "\".");
}
void RunSurfSwapEdge(AppCommandState& st, const std::string& args, std::vector<std::string>& log);
void RunSurfMovePoint(AppCommandState& st, const std::string& args, std::vector<std::string>& log);
void RunSurfDelLine(AppCommandState& st, const std::string& args, std::vector<std::string>& log);
void RunSurfAddPoint(AppCommandState& st, const std::string& args, std::vector<std::string>& log);
void RunSurfDelPoint(AppCommandState& st, const std::string& args, std::vector<std::string>& log);
/// The volume results as a table whose top left corner is at drawing-local \p x, \p y.
void InsertVolumeTable(AppCommandState& st, double x, double y, std::vector<std::string>& log);
void RunVolReport(AppCommandState& st, const std::string& args, std::vector<std::string>& log);
void RunVolCsv(AppCommandState& st, const std::string& args, std::vector<std::string>& log);
void RunWatershed(AppCommandState& st, const std::string& args, std::vector<std::string>& log);
void RunWaterDropAt(AppCommandState& st, size_t si, double x, double y, std::vector<std::string>& log);
void RunCatchmentAt(AppCommandState& st, size_t si, double x, double y, std::vector<std::string>& log);
void RunWaterDropCommand(AppCommandState& st, const std::string& args, std::vector<std::string>& log);
void RunCatchmentCommand(AppCommandState& st, const std::string& args, std::vector<std::string>& log);

namespace {

/// Splits `a, b, c` into trimmed fields.
///
/// Commas rather than spaces because surface names and point-group names routinely contain them
/// ("Existing Ground", "Ground + Curb") — the same problem DESIGNATEBOUNDARY solves by reading its
/// kind off the END of the line, which does not generalise to a variable-length group list. Empty
/// fields are kept rather than skipped so the caller can reject them by name instead of silently
/// building from a shorter list than the user typed.
std::vector<std::string> SplitCommaFields(const std::string& s) {
  std::vector<std::string> out;
  size_t start = 0;
  for (;;) {
    const size_t comma = s.find(',', start);
    const size_t len = (comma == std::string::npos) ? std::string::npos : comma - start;
    out.push_back(StringUtil::trimCopy(s.substr(start, len)));
    if (comma == std::string::npos)
      break;
    start = comma + 1;
  }
  return out;
}

} // namespace

namespace {
[[nodiscard]] std::string SurfaceNameForId(const AppCommandState& st, std::uint64_t id) {
  const int ix = FindSurfaceIndexById(st, id);
  if (ix < 0)
    return {};
  return st.drawing.cadSurfaces[static_cast<size_t>(ix)].name;
}

/// "cut 1.00 yd3, fill 2.00 yd3, net 1.00 yd3, cut area 30.00 ft2, ..." in the drawing's units.
std::string VolumeSummary(const AppCommandState& st, const SurfaceVolumeResult& r) {
  const auto volume = [&st](double v) { return FormatVolume(v, st.drawing.drawingInsUnits, st.displayLinearPrecision); };
  const auto area = [&st](double a) { return FormatLinear(a, st.displayLinearPrecision) + " " + AreaUnitLabel(st.drawing.drawingInsUnits); };
  return "cut " + volume(r.cutFt3) + ", fill " + volume(r.fillFt3) + ", net " + volume(r.netFt3) + ", cut area " +
         area(r.cutAreaFt2) + ", fill area " + area(r.fillAreaFt2) + ", common area " + area(r.commonAreaFt2) + ".";
}

void RememberVolumeResult(AppCommandState& st, const SurfaceVolumeResult& r, const std::string& baseName,
                          const std::string& comparisonName, std::uint64_t clipEntityId, bool live) {
  st.hasLastVolumeResult = true;
  st.lastVolumeResult = r;
  st.lastVolumeBaseName = baseName;
  st.lastVolumeComparisonName = comparisonName;
  st.lastVolumeClipEntityId = clipEntityId;
  st.lastVolumeIsLive = live;
  st.lastVolumeReportText = "Volume report: " + VolumeSummary(st, r);
}

void AppendVolumeTableItemValue(const AppCommandState& st, const SurfaceVolumeResult& r, std::vector<std::string>* cells) {
  if (!cells)
    return;
  const int p = st.displayLinearPrecision, units = st.drawing.drawingInsUnits;
  const std::string square = std::string(" ") + AreaUnitLabel(units);
  cells->insert(cells->end(),
                {"Cut", FormatVolume(r.cutFt3, units, p), "Fill", FormatVolume(r.fillFt3, units, p), "Net",
                 FormatVolume(r.netFt3, units, p), "Cut area", FormatLinear(r.cutAreaFt2, p) + square, "Fill area",
                 FormatLinear(r.fillAreaFt2, p) + square, "Common area", FormatLinear(r.commonAreaFt2, p) + square});
}

} // namespace

namespace {

int AppendXyzPathAsPolyline(AppCommandState& st, const std::vector<double>& xyz, bool closed) {
  const int n = static_cast<int>(xyz.size() / 3);
  if (n < 2)
    return 0;
  if (st.drawing.userPolylineOffsets.empty())
    st.drawing.userPolylineOffsets.push_back(0);
  const int baseVert = st.drawing.userPolylineOffsets.back();
  for (int v = 0; v < n; ++v) {
    st.drawing.pushVertex(CadPolyVertex{xyz[static_cast<size_t>(v) * 3 + 0], xyz[static_cast<size_t>(v) * 3 + 1], xyz[static_cast<size_t>(v) * 3 + 2]});
  }
  st.drawing.userPolylineOffsets.push_back(baseVert + n);
  st.drawing.userPolylineClosed.push_back(closed ? 1u : 0u);
  st.drawing.userPolylineAttrs.push_back(MakeNewEntityAttrs(st));  // current layer and colour (REQ-356)
  return 1;
}

} // namespace


namespace {

/// The arc a polyline's vertex \p vi carries on its way from \p p0 to \p p1, turning about the vertex's
/// own normal. \p isArc is false for a straight segment. Returns false when the stored arc cannot be
/// real: one held flat whose ends stand at different heights.
bool PolylineArcEdge(const DrawingContent& d, size_t vi, const ray3d::Vec3& p0, const ray3d::Vec3& p1, bool* isArc,
                     ray3d::Vec3* centre, ray3d::Vec3* normal, double* sweep) {
  *isArc = false;
  const double bulge = vi < d.userPolylineVertsBulge.size() ? d.userPolylineVertsBulge[vi] : 0.0;
  if (bulge == 0.0)
    return true;
  *normal = {0.0, 0.0, 1.0};
  if (vi * 3 + 2 < d.userPolylineVertsNormal.size())
    *normal = {d.userPolylineVertsNormal[vi * 3], d.userPolylineVertsNormal[vi * 3 + 1],
               d.userPolylineVertsNormal[vi * 3 + 2]};
  if (IsFlatNormal(normal->x, normal->y, normal->z)) {
    if (std::fabs(p0.z - p1.z) > 1e-6)
      return false;
    *normal = {0.0, 0.0, 1.0};
    const BulgeArcSpan span = BulgeArc(0.0, 0.0, p1.x - p0.x, p1.y - p0.y, bulge);
    *isArc = span.valid;
    *centre = {p0.x + span.cx, p0.y + span.cy, p0.z};
    *sweep = span.sweep;
    return true;
  }
  ucs::Ucs plane;
  if (!ucs::FromNormal(p0, *normal, &plane))
    return false;
  *normal = plane.zAxis;
  const ucs::Point2D end = ucs::WorldToPlane(plane, p1);
  const BulgeArcSpan span = BulgeArc(0.0, 0.0, end.x, end.y, bulge);
  *isArc = span.valid;
  *centre = ucs::PlaneToWorld(plane, ucs::Point2D{span.cx, span.cy});
  *sweep = span.sweep;
  return true;
}

/// Build a `brep::Profile` (storage coordinates — ADR-025 D2) from one selected entity, or return
/// false if it is not an eligible profile: a **closed polyline**, whose arcs stay arcs, or a
/// **circle**. Multi-loop regions are later work.
bool ExtrudeProfileFromSelection(const AppCommandState& st, const SelectedEntity& sel,
                                 brep::Profile* out) {
  constexpr double kPiLocal = 3.14159265358979323846;

  if (sel.type == SelectedEntity::Type::Polyline) {
    const size_t pi = static_cast<size_t>(sel.index);
    if (pi + 1 >= st.drawing.userPolylineOffsets.size())
      return false;
    const bool closed = pi < st.drawing.userPolylineClosed.size() && st.drawing.userPolylineClosed[pi] != 0;
    if (!closed)
      return false;
    const int vB = st.drawing.userPolylineOffsets[pi];
    const int vE = st.drawing.userPolylineOffsets[pi + 1];
    std::vector<ray3d::Vec3> pts;
    for (int v = vB; v < vE; ++v) {
      const size_t b = static_cast<size_t>(v);
      if (b >= st.drawing.vertexCount())
        return false;
      pts.push_back({static_cast<double>(st.drawing.vertex(b).x),
                     static_cast<double>(st.drawing.vertex(b).y),
                     static_cast<double>(st.drawing.vertex(b).z)});
    }
    // A closed polyline may or may not repeat its first vertex at the end.
    if (pts.size() >= 2 && ray3d::Length(ray3d::Sub(pts.front(), pts.back())) < 1e-7)
      pts.pop_back();
    if (pts.size() < 2)
      return false;
    std::vector<brep::ProfileEdge> edges(pts.size());
    std::vector<ray3d::Vec3> arcNormals(pts.size());
    int firstArc = -1;
    for (size_t i = 0; i < pts.size(); ++i) {
      if (!PolylineArcEdge(st.drawing, static_cast<size_t>(vB) + i, pts[i], pts[(i + 1) % pts.size()], &edges[i].arc,
                           &edges[i].centre, &arcNormals[i], &edges[i].sweep))
        return false;
      if (edges[i].arc && firstArc < 0)
        firstArc = static_cast<int>(i);
    }

    // Fit the profile plane by Newell's method — robust for a non-planar-ish ring, and it gives the
    // area-weighted normal. Orient it "up" for a roughly-horizontal profile so `EXTRUDE 10` rises.
    ray3d::Vec3 nrm{0, 0, 0};
    ray3d::Vec3 centroid{0, 0, 0};
    for (size_t i = 0; i < pts.size(); ++i) {
      const ray3d::Vec3& a = pts[i];
      const ray3d::Vec3& b = pts[(i + 1) % pts.size()];
      nrm.x += (a.y - b.y) * (a.z + b.z);
      nrm.y += (a.z - b.z) * (a.x + b.x);
      nrm.z += (a.x - b.x) * (a.y + b.y);
      centroid = ray3d::Add(centroid, a);
    }
    if (firstArc >= 0)
      nrm = arcNormals[static_cast<size_t>(firstArc)];  // the corners alone may be in line, as two half circles are
    if (ray3d::Length(nrm) < 1e-12)
      return false;  // collinear / degenerate
    nrm = ray3d::Normalize(nrm);
    if (nrm.z < 0.0)
      nrm = ray3d::Scale(nrm, -1.0);
    centroid = ray3d::Scale(centroid, 1.0 / static_cast<double>(pts.size()));

    ucs::Ucs plane;
    if (!ucs::FromNormal(centroid, nrm, &plane))
      return false;
    for (size_t i = 0; i < edges.size(); ++i) {
      const double facing = edges[i].arc ? ray3d::Dot(arcNormals[i], plane.zAxis) : 1.0;
      if (std::fabs(facing) < 1.0 - 1e-9)
        return false;  // an arc leaning out of the outline's plane
      if (facing < 0.0)
        edges[i].sweep = -edges[i].sweep;
    }
    out->plane = plane;
    out->vertices = std::move(pts);
    out->edges = std::move(edges);
    return true;
  }

  if (sel.type == SelectedEntity::Type::Circle) {
    const size_t ci = static_cast<size_t>(sel.index);
    if (ci >= st.drawing.circleCount())
      return false;
    const CadCircleRecord cc = st.drawing.circle(ci);
    const double cx = cc.cx;
    const double cy = cc.cy;
    const double cz = cc.cz;
    const double r = cc.r;
    if (!(r > 0.0))
      return false;
    ray3d::Vec3 nrm{0, 0, 1};
    if (ci * 3 + 2 < st.drawing.userCircleNormals.size()) {
      const ray3d::Vec3 cand{static_cast<double>(st.drawing.userCircleNormals[ci * 3 + 0]),
                             static_cast<double>(st.drawing.userCircleNormals[ci * 3 + 1]),
                             static_cast<double>(st.drawing.userCircleNormals[ci * 3 + 2])};
      if (ray3d::Length(cand) > 1e-9)
        nrm = ray3d::Normalize(cand);
    }
    ucs::Ucs plane;
    if (!ucs::FromNormal(ray3d::Vec3{cx, cy, cz}, nrm, &plane))
      return false;
    out->plane = plane;
    out->vertices = {ucs::UcsToWorld(plane, ray3d::Vec3{r, 0.0, 0.0}),
                     ucs::UcsToWorld(plane, ray3d::Vec3{-r, 0.0, 0.0})};
    brep::ProfileEdge e;
    e.arc = true;
    e.centre = ray3d::Vec3{cx, cy, cz};
    e.sweep = kPiLocal;
    out->edges = {e, e};
    return true;
  }

  return false;
}

}  // namespace

namespace {

/// Gather every eligible profile from the current selection. Returns the eligible count; \p skipped
/// is how many selected objects were not a closed polyline or circle.
int GatherExtrudeProfiles(const AppCommandState& st, std::vector<brep::Profile>* out, int* skipped) {
  out->clear();
  int skip = 0;
  for (const SelectedEntity& sel : st.selection) {
    brep::Profile p;
    if (ExtrudeProfileFromSelection(st, sel, &p))
      out->push_back(std::move(p));
    else
      ++skip;
  }
  if (skipped)
    *skipped = skip;
  return static_cast<int>(out->size());
}

} // namespace

std::string SolidCreatedMessage(brep::PrimitiveKind kind, const brep::MassProperties& mp);
std::string SolidVerbUpper(brep::PrimitiveKind kind);
std::string SectionClipReport(const AppCommandState& st);
bool ApplySectionClipValue(AppCommandState& st, const std::string& raw, std::vector<std::string>& log);
void StartSectionClipCommand(AppCommandState& st, std::vector<std::string>& log);
#include "CadCoordinateFrame.hpp"
#include <set>

bool ParseTwoDoubles(std::string s, double* x, double* y, int insUnits = 2, bool usSurveyFoot = false);
bool ParseOneFloat(const std::string& s, double* v, int insUnits = 2, bool usSurveyFoot = false);
bool ParseAngleDegreesInternal(const std::string& raw, double* degreesOut);
void ExecuteGradingGroupCommand(AppCommandState& st, const std::string& args, std::vector<std::string>& log);
void ExecuteGradingInfillCommand(AppCommandState& st, const std::string& name, std::vector<std::string>& log);
/// Issue #813: `GRADINGOPTIMIZE <ground>, <grading group>[, <target net yd3>][, Preview]`. Raises or lowers every
/// member of the group by one offset, as one undo step, so cut and fill balance or reach the target.
void ExecuteGradingOptimizeCommand(AppCommandState& st, const std::string& args, std::vector<std::string>& log);
/// Issue #1783: GRADINGRULE lists, adds, removes and sets the strength of a grading group's rules.
void ExecuteGradingRuleCommand(AppCommandState& st, const std::string& args, std::vector<std::string>& log);
/// Issue #1783: DRAIN places, edits, lists and removes drains (see CadDrain).
void ExecuteDrainCommand(AppCommandState& st, const std::string& args, std::vector<std::string>& log);
/// The whole of \p text, less surrounding spaces, as one finite number (no trailing characters), or false.
bool ParseFiniteNumber(const std::string& text, double* out);
/// Exactly \p count finite numbers separated by spaces, into \p out, or false.
bool ParseFiniteNumbers(const std::string& text, size_t count, double* out);
void HandleGradingPick(AppCommandState& st, double wx, double wy, std::vector<std::string>& log);
void RunPointCloudImportWorker(AppCommandState::PointCloudImportAsync* job);
void CollectSelectedPointCloudsForExport(AppCommandState& st, std::set<int>& resolved, std::vector<double>& xyz, std::vector<float>& colors, std::vector<float>& intensity, std::int64_t& totalCount);
const char* PointCloudExportCommandName(PointCloudExportFormat format);
bool ApplyCrosshair3dValue(AppCommandState& st, const std::string& raw, std::vector<std::string>& log);
const char* ProjectionName(Camera::Projection p);
void CommitCircle(AppCommandState& st, double cx, double cy, double cz, double r, double nx, double ny, double nz, std::vector<std::string>& log);
void ExecuteCenterMarkFromSelection(AppCommandState& st, std::vector<std::string>& log);
void ExecuteCenterlineFromSelection(AppCommandState& st, std::vector<std::string>& log);
bool HandleCircleTextInput(const std::string& lineIn, AppCommandState& st, std::vector<std::string>& log);
void SampleEllipseWorld(std::vector<ray3d::Vec3>& out, const CadEllipse& e, int segments);
void ComputeSelectionFromRect(AppCommandState& st, double xa, double ya, double za, double xb, double yb, double zb, bool subtract, bool windowMode, bool includeSurveyPoints = false, const Camera* cam = nullptr, double vpW = 0.0, double vpH = 0.0,
                              const std::vector<ray3d::Vec3>* lasso = nullptr);  // three points or more replace the rectangle
namespace CadCmdGeom {
double DistSqPointSegment(double px, double py, double ax, double ay, double bx, double by);
double MinDistSqSegSeg(double ax, double ay, double bx, double by, double cx, double cy, double dx, double dy);
} // namespace CadCmdGeom
bool HandleArrayText(AppCommandState& st, const std::string& lineIn, std::vector<std::string>& log);
bool HandleLengthenText(AppCommandState& st, const std::string& lineIn, std::vector<std::string>& log);
void FinishMirrorTransform(AppCommandState& st, double x0, double y0, double z0, double x1, double y1, double z1,
                           bool eraseSource, std::vector<std::string>& log);

using PaperRef = PaperEntityRef;

static inline void ResetPaperModifyDrafts(AppCommandState& st) {
  st.paperLengthenPhase = st.paperExtendPhase = st.paperBreakPhase = st.paperStretchPhase = 0;
  st.paperExtendBoundaries.clear();
  st.paperBreakEntity = PaperEntityRef{};
  st.paperFilletPhase = st.paperChamferPhase = 0;
  st.paperFilletFirstEntity = PaperEntityRef{}; st.paperFilletFirstPolySeg = -1;
  st.paperChamferFirstEntity = PaperEntityRef{}; st.paperChamferFirstPolySeg = -1;
  st.paperFilletAwaitingRadius = st.paperFilletAwaitingTrim = false;
  st.paperChamferAwaitingFirstValue = st.paperChamferAwaitingSecondDist = false;
  st.paperChamferAwaitingAngle = st.paperChamferAwaitingTrim = false;
}

static inline bool RayAtElevation(const ray3d::Ray& ray, double z, double* x, double* y) {
  if (std::fabs(ray.dir.z) < 1e-12)
    return false;
  const double t = (z - ray.origin.z) / ray.dir.z;
  *x = ray.origin.x + t * ray.dir.x;
  *y = ray.origin.y + t * ray.dir.y;
  return true;
}

static bool PeelTypedElevation(const std::string& raw, std::string* outXy, double* outZ, bool* outHasZ,
                               const char* verbUpper, std::vector<std::string>& log,
                               int insUnits = 2, bool usSurveyFoot = false) {
  const std::string trimmed = StringUtil::trimCopy(raw);
  *outXy = trimmed;
  *outZ = 0.0;
  *outHasZ = false;
  const size_t c1 = trimmed.find(',');
  const size_t c2 = (c1 == std::string::npos) ? std::string::npos : trimmed.find(',', c1 + 1);
  if (c2 == std::string::npos)
    return true;
  if (trimmed.find(',', c2 + 1) != std::string::npos) {
    log.push_back(std::string(verbUpper) + " - too many coordinates: X,Y or X,Y,Z.");
    return false;
  }
  const std::string zText = StringUtil::trimCopy(trimmed.substr(c2 + 1));
  double zv = 0.0;
  if (!GoSurvey::Core::ParseLinearMeasurement(zText, &zv, insUnits, usSurveyFoot)) {
    log.push_back(std::string(verbUpper) + " - elevation must be a number: X,Y,Z.");
    return false;
  }
  *outZ = zv;
  *outHasZ = true;
  *outXy = trimmed.substr(0, c2);
  return true;
}

/// REQ-329 increment 1 (GitHub issue #402): resolve a typed MOVE/COPY point to storage X/Y plus a
/// world Z, honouring the active UCS.
///
/// Under the World UCS — and any in-plan survey drawing (\c CadWorkPlaneIsWorldXy) — this is exactly
/// the pre-REQ-329 path: \c ParseStoragePoint for the X/Y pair (which already applies an in-plan UCS
/// rotation) and the peeled elevation as a world Z, relative or absolute exactly as REQ-322 defined
/// it. Under a rotated/tilted UCS the whole `(x, y, z)` — relative `@dx,dy,dz` or absolute `x,y,z` —
/// is interpreted in the active UCS axes, matching how ARRAY (#400) and the draw commands read a
/// typed point.
///
/// \p outConsumed distinguishes the two failure modes \c HandleModifyText already had: a bad
/// elevation field is reported and the phase holds (\p outConsumed true); an unparseable point is
/// left for the caller's "unknown command" fallthrough (\p outConsumed false).
static inline bool ResolveTypedModifyPoint(AppCommandState& st, const std::string& raw, bool allowRelative,
                                    double baseLocalX, double baseLocalY, double baseWorldZ,
                                    const char* verbUpper, double* outLocalX, double* outLocalY,
                                    double* outWorldZ, bool* outConsumed, std::vector<std::string>& log) {
  *outConsumed = false;
  std::string xy;
  double z = 0.0;
  bool hasZ = false;
  if (!PeelTypedElevation(raw, &xy, &z, &hasZ, verbUpper, log, st.drawing.drawingInsUnits, CadUsSurveyFoot(st))) {
    *outConsumed = true;  // reported by name; stay in the phase
    return false;
  }
  const bool relative = !xy.empty() && xy[0] == '@';

  if (CadWorkPlaneIsWorldXy(st)) {
    double px = 0.0;
    double py = 0.0;
    if (!ParseStoragePoint(st, xy, &px, &py, allowRelative, baseLocalX, baseLocalY))
      return false;
    *outLocalX = px;
    *outLocalY = py;
    // A relative destination states its own Z offset from the base; an absolute one states a Z, and
    // with no explicit Z that is 0 — the caller then computes `dz = outWorldZ - baseWorldZ`, which
    // keeps the historical "difference of the two elevations" semantics (req322-move-3d.txt).
    *outWorldZ = relative ? baseWorldZ + z : z;
    return true;
  }

  double a = 0.0;
  double b = 0.0;
  bool rel = false;
  if (!ParsePointComponents(xy, &a, &b, &rel, allowRelative, st.drawing.drawingInsUnits, CadUsSurveyFoot(st))) {
    // Bearing / distance<angle typed forms are not decomposed here — they fall back to the flat
    // in-plane parser (2D, no elevation change). A stated increment-1 limitation: explicit numeric
    // coordinates get the full 3D UCS treatment, the surveyor's bearing entry keeps working in the
    // work plane as it does today.
    double px = 0.0;
    double py = 0.0;
    if (!ParseStoragePoint(st, xy, &px, &py, allowRelative, baseLocalX, baseLocalY))
      return false;
    *outLocalX = px;
    *outLocalY = py;
    *outWorldZ = baseWorldZ;
    return true;
  }

  // `st.activeUcs` is the TRUE-WORLD frame (see CadActiveUcsStorage's contract note), and both
  // `CadCoord::WorldFromLocal` below and `CadCoord::LocalFromWorld` further down work in true world —
  // so the UCS transform here must too, exactly as `ParseStoragePointZ`'s own UCS branch does. Using
  // the storage-origin frame would subtract the document origin twice once a drawing has been
  // rebased.
  ray3d::Vec3 world;
  if (rel) {
    double bwx = 0.0;
    double bwy = 0.0;
    CadCoord::WorldFromLocal(st, baseLocalX, baseLocalY, &bwx, &bwy);
    world = ray3d::Add({bwx, bwy, static_cast<double>(baseWorldZ)},
                       ucs::UcsVectorToWorld(st.activeUcs, {a, b, static_cast<double>(z)}));
  } else {
    world = ucs::UcsToWorld(st.activeUcs, {a, b, static_cast<double>(z)});
  }
  if (!std::isfinite(world.x) || !std::isfinite(world.y) || !std::isfinite(world.z))
    return false;
  CadCoord::LocalFromWorld(st, world.x, world.y, outLocalX, outLocalY);
  if (!std::isfinite(*outLocalX) || !std::isfinite(*outLocalY))
    return false;
  *outWorldZ = world.z;
  st.resolvedPointZValid = true;
  st.resolvedPointZ = world.z;
  return true;
}

static inline double PickDistSqPointSegmentD(double px, double py, double ax, double ay, double bx, double by) {
  const double vx = bx - ax;
  const double vy = by - ay;
  const double len2 = vx * vx + vy * vy;
  if (len2 < 1e-24) {
    const double dx = px - ax;
    const double dy = py - ay;
    return dx * dx + dy * dy;
  }
  const double t = std::clamp(((px - ax) * vx + (py - ay) * vy) / len2, 0.0, 1.0);
  const double qx = ax + t * vx;
  const double qy = ay + t * vy;
  const double dx = px - qx;
  const double dy = py - qy;
  return dx * dx + dy * dy;
}

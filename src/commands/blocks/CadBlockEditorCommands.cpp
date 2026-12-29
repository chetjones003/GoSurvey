#include "CadBlocks.hpp"
#include "blocks/CadBlocksInternal.hpp"
#include "clipboard/CadClipboardCommands.hpp"
#include "blocks/CadBlockCreateInternal.hpp"
#include "connect/CadBlockConnectInternal.hpp"
#include "CadCommands.hpp"
#include <GoSurvey/Document/EntityKindOps.hpp>
#include "engine/CommandRegistry.hpp"
#include "ProjectWarnings.hpp"
#include <GoSurvey/Core/StringUtil.hpp>
#include <GoSurvey/Renderer/CadSolidDisplay.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cassert>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace {

std::vector<std::string> BlockVisibilityForEditedEntities(
    const std::vector<EntityAttributes>& edited, const std::vector<EntityAttributes>& original,
    const std::vector<std::string>& visibility, size_t count) {
  std::unordered_map<std::uint64_t, std::string_view> visibilityById;
  for (size_t i = 0; i < original.size() && i < visibility.size(); ++i) {
    if (original[i].id != 0 && !visibility[i].empty())
      visibilityById.emplace(original[i].id, visibility[i]);
  }
  std::vector<std::string> result(count);
  for (size_t i = 0; i < count && i < edited.size(); ++i) {
    if (const auto it = visibilityById.find(edited[i].id); it != visibilityById.end())
      result[i] = it->second;
  }
  return result;
}

void HarvestDrawingPrimitivesIntoContent(const AppCommandState& st, CadBlockContent* c) {
  assert(c != nullptr);
  c->lineVis = BlockVisibilityForEditedEntities(st.drawing.userLineAttrs, c->userLineAttrs,
                                               c->lineVis, st.drawing.lineCount());
  c->circleVis = BlockVisibilityForEditedEntities(st.drawing.userCircleAttrs, c->userCircleAttrs,
                                                 c->circleVis, st.drawing.circleCount());
  for (size_t i = 0; i < c->lineVis.size() && i < st.drawing.userLineAttrs.size(); ++i) {
    if (const auto it = st.blockEditAddedLineVis.find(st.drawing.userLineAttrs[i].id);
        it != st.blockEditAddedLineVis.end())
      c->lineVis[i] = it->second;
  }
  // Same entity store copy as CadBlockCaptureDrawing, then the attribute arrays are padded.
  static_cast<CadEntityStore&>(*c) = static_cast<const CadEntityStore&>(st.drawing);
  c->userLineAttrs.resize(st.drawing.lineCount());
  c->userCircleAttrs.resize(st.drawing.circleCount());
  EnsureCircleNormals(c->userCircleNormals, st.drawing.circleCount());
  c->userArcAttrs.resize(st.drawing.userArcs.size());
  c->userEllAttrs.resize(st.drawing.userEllipses.size());
  c->cadAnnotationAttrs.resize(st.drawing.cadAnnotations.size());
  c->cadMeshAttrs.resize(st.drawing.cadMeshes.size());
  c->cadSolidAttrs.resize(st.drawing.cadSolids.size());
  c->cadFilledRegions = st.drawing.cadFilledRegions;
  c->cadFilledRegionAttrs = st.drawing.cadFilledRegionAttrs;
  c->cadFilledRegionAttrs.resize(c->cadFilledRegions.size());
}

bool BlockEditorHasUnsavedEdits(const AppCommandState& st) {
  return st.blockEditActive &&
         (st.blockEditorDirty || st.cadGpuRevision != st.blockEditCleanRevision);
}

void CloseBlockTest(AppCommandState& st, std::vector<std::string>& log) {
  CancelActiveCommand(st, log);
  auto session = std::move(*st.blockTest);
  CadRestoreGeometrySnapshot(st, session.editor);
  auto& doc = st.documents[static_cast<size_t>(st.activeDrawingIdx)];
  doc.undoStack = std::move(session.undo);
  doc.redoStack = std::move(session.redo);
  ClearCadSelection(st);
  st.selection = std::move(session.selection);
  st.hiddenEntityIds = std::move(session.hiddenEntities);
  st.nextEntityId = session.nextEntityId;
  st.viewportPanX = session.panX;
  st.viewportPanY = session.panY;
  st.viewportPanZ = session.panZ;
  st.viewportZoom = session.zoom;
  st.viewportAzimuthDeg = session.azimuth;
  st.viewportElevationDeg = session.elevation;
  st.viewportRollDeg = session.roll;
  st.viewportFovDeg = session.fov;
  st.viewportProjection = session.projection;
  st.pendingZoomExtents = session.pendingZoom;
  st.blockAuthoringPaletteOpen = session.paletteOpen;
  st.showConnectionModesWindow = session.connectionModesOpen;
  st.blockEditCloseAsked = false;
  st.blockTest.reset();
  BumpCadGpuCache(st);
  if (session.editorWasClean) {
    st.blockEditCleanRevision = st.cadGpuRevision;
    st.blockEditorDirty = false;
  }
}

void StartBlockTest(AppCommandState& st, std::vector<std::string>& log) {
  if (!st.blockEditActive || st.blockEditorName.empty()) {
    log.push_back("BTESTBLOCK — open a block with BEDIT first.");
    return;
  }
  if (st.blockTest)
    CloseBlockTest(st, log);
  const int index = CadBlockFindDef(st.drawing.blockDefs, st.blockEditorName);
  if (index < 0 || st.activeDrawingIdx < 0 ||
      static_cast<size_t>(st.activeDrawingIdx) >= st.documents.size()) {
    log.push_back("BTESTBLOCK — the block being edited is unavailable.");
    return;
  }

  DrawingGeometrySnapshot preview;
  preview.content.blockDefs = st.drawing.blockDefs;
  auto& definition = preview.content.blockDefs[static_cast<size_t>(index)];
  HarvestDrawingPrimitivesIntoContent(st, &definition.content);
  const auto& content = definition.content;
  if (content.lineCount() == 0 && content.circleCount() == 0 &&
      content.userArcs.empty() && content.userEllipses.empty() &&
      content.userPolylineOffsets.size() < 2 && content.cadAnnotations.empty() &&
      content.cadMeshes.empty() && content.cadSolids.empty() && content.cadFilledRegions.empty() &&
      content.nested.empty() && definition.attrDefs.empty()) {
    log.push_back("BTESTBLOCK — the block has no objects to test.");
    return;
  }

  preview.content.drawingLayerTable = st.drawing.drawingLayerTable;
  preview.content.textStyles = st.drawing.textStyles;
  preview.content.dimensionStyles = st.drawing.dimensionStyles;
  preview.content.multileaderStyles = st.drawing.multileaderStyles;
  preview.content.drawingInsUnits = st.drawing.drawingInsUnits;
  preview.content.modelUnitsPerPlottedInch = st.drawing.modelUnitsPerPlottedInch;
  CadBlockRef reference;
  reference.defName = definition.name;
  for (const auto& attr : definition.attrDefs)
    CadBlockAttrSet(&reference, attr.tag, attr.defaultValue);
  if (!definition.visibilityStates.empty())
    reference.visState = definition.visibilityStates.front();
  preview.content.cadBlockRefs.push_back(std::move(reference));
  preview.content.cadBlockRefAttrs.emplace_back();
  preview.content.cadBlockRefAttrs.back().layer = "0";

  CancelActiveCommand(st, log);
  auto& doc = st.documents[static_cast<size_t>(st.activeDrawingIdx)];
  st.blockTest.emplace(AppCommandState::BlockTestSession{
      CadCaptureGeometrySnapshot(st, "Test Block"), {}, {}, st.selection, st.hiddenEntityIds,
      st.nextEntityId,
      st.viewportPanX, st.viewportPanY, st.viewportPanZ, st.viewportZoom, st.viewportAzimuthDeg,
      st.viewportElevationDeg, st.viewportRollDeg, st.viewportFovDeg, st.viewportProjection,
      st.pendingZoomExtents, st.blockAuthoringPaletteOpen, st.showConnectionModesWindow,
      !BlockEditorHasUnsavedEdits(st)});
  st.blockTest->undo.swap(doc.undoStack);
  st.blockTest->redo.swap(doc.redoStack);
  CadRestoreGeometrySnapshot(st, preview);
  ClearCadSelection(st);
  st.hiddenEntityIds.clear();
  st.blockAuthoringPaletteOpen = false;
  st.showConnectionModesWindow = false;
  st.blockEditCloseAsked = false;
  st.pendingZoomExtents = true;
  BumpCadGpuCache(st);
  EnsureEntityIds(st);
  log.push_back("BTESTBLOCK — testing \"" + st.blockEditorName + "\". BCLOSE returns to the block editor.");
}

CadBlockParamKind ParseParamKind(const std::string& s) {
  const std::string l = StringUtil::toLowerAsciiCopy(s);
  if (l == "polar")
    return CadBlockParamKind::Polar;
  if (l == "rotation" || l == "rotate")
    return CadBlockParamKind::Rotation;
  if (l == "flip")
    return CadBlockParamKind::Flip;
  if (l == "visibility" || l == "vis")
    return CadBlockParamKind::Visibility;
  if (l == "move")
    return CadBlockParamKind::Move;
  if (l == "lookup")
    return CadBlockParamKind::Lookup;
  return CadBlockParamKind::Linear;
}

CadBlockActionKind ParseActionKind(const std::string& s) {
  const std::string l = StringUtil::toLowerAsciiCopy(s);
  if (l == "move")
    return CadBlockActionKind::Move;
  if (l == "rotate")
    return CadBlockActionKind::Rotate;
  if (l == "scale")
    return CadBlockActionKind::Scale;
  if (l == "flip")
    return CadBlockActionKind::Flip;
  if (l == "visibility" || l == "vis")
    return CadBlockActionKind::Visibility;
  return CadBlockActionKind::Stretch;
}

void RenameBlockRefs(std::vector<CadBlockRef>& refs, std::string_view oldName, const std::string& newName) {
  for (CadBlockRef& r : refs) {
    if (CadBlockEqCi(r.defName, oldName))
      r.defName = newName;
    if (!r.dynamicCanonicalName.empty() && CadBlockEqCi(r.dynamicCanonicalName, oldName))
      r.dynamicCanonicalName = newName;
  }
}

void RenameBlockNestedRefs(std::vector<CadBlockNested>& nested, std::string_view oldName,
                           const std::string& newName) {
  for (CadBlockNested& n : nested) {
    if (CadBlockEqCi(n.defName, oldName))
      n.defName = newName;
  }
}

void RenameMultileaderStyleBlock(MultileaderStyle& style, std::string_view oldName, const std::string& newName) {
  const auto it = style.props.find("blockName");
  if (it != style.props.end() && !it->second.empty() && CadBlockEqCi(it->second, oldName))
    it->second = newName;
}

void RenameBlockInDrawingContent(DrawingContent& content, std::string_view oldName, const std::string& newName) {
  for (CadBlockDefinition& d : content.blockDefs) {
    if (CadBlockEqCi(d.name, oldName))
      d.name = newName;
    RenameBlockNestedRefs(d.content.nested, oldName, newName);
  }
  RenameBlockRefs(content.cadBlockRefs, oldName, newName);
  for (PaperLayout& layout : content.paperLayouts)
    RenameBlockRefs(layout.paperBlockRefs, oldName, newName);
  for (SurveyPointStyleDefinition& style : content.surveyPointStyles) {
    if (!style.markerBlockName.empty() && CadBlockEqCi(style.markerBlockName, oldName))
      style.markerBlockName = newName;
  }
  for (MultileaderStyle& style : content.multileaderStyles)
    RenameMultileaderStyleBlock(style, oldName, newName);
  RenameMultileaderStyleBlock(content.activeMultileaderStyle, oldName, newName);
}

} // namespace

int PickCadBlockRefAt(double wx, double wy, const AppCommandState& st, float orthoHalfHeightWorld) {
  const double tol = std::max(orthoHalfHeightWorld * 0.02f, 1.e-4f);
  int best = -1;
  double bestD = 1.0e30;
  for (int i = 0; i < static_cast<int>(st.drawing.cadBlockRefs.size()); ++i) {
    if (CadBlockHitWorld(st.drawing.blockDefs, st.drawing.cadBlockRefs[static_cast<size_t>(i)], wx, wy, tol)) {
      const double dx = wx - st.drawing.cadBlockRefs[static_cast<size_t>(i)].xf.x;
      const double dy = wy - st.drawing.cadBlockRefs[static_cast<size_t>(i)].xf.y;
      const double d = dx * dx + dy * dy;
      if (d < bestD) {
        bestD = d;
        best = i;
      }
    }
  }
  return best;
}

/// The point typed in one line as separate X, Y and, when \p z is given, Z: read as any typed point is, in the UCS and
/// the drawing's coordinates. Without a Z it is at 0, or on the plane of a UCS that is set.
static bool TypedBlockPoint(AppCommandState& st, const std::string& x, const std::string& y, const std::string* z, double* px,
                            double* py, double* pz) {
  double number = 0.0;
  if (!TryParseF(x, number) || !TryParseF(y, number) || (z && !TryParseF(*z, number)))
    return false;
  double at[3] = {};
  const bool ok = ParseStoragePointZ(st, x + "," + y + (z ? "," + *z : std::string()), &at[0], &at[1], &at[2], false, 0.0, 0.0);
  st.resolvedPointZValid = false;  // the elevation is this command's own, not the next point's
  st.resolvedPointZTyped = false;
  if (!ok)
    return false;
  *px = at[0];
  *py = at[1];
  *pz = z || !ucs::IsWorld(st.activeUcs) ? at[2] : 0.0;
  return true;
}

/// Turns, scales or mirrors the selected inserts as ROTATE, SCALE and MIRROR do.
static void TransformSelectedInserts(AppCommandState& st, const GoSurvey::Document::SimilarityTransform& xf) {
  for (const SelectedEntity& e : st.selection)
    if (e.type == SelectedEntity::Type::BlockRef && e.index >= 0 && static_cast<size_t>(e.index) < st.drawing.cadBlockRefs.size())
      GoSurvey::Document::TransformEntity(st.drawing, EntityRef{EntityKind::BlockRef, e.index}, xf);
}

bool CadBlocksTryIdleCommand(AppCommandState& st, const std::string& plotTok, std::istream& args,
                             std::vector<std::string>& log) {
  const std::string tok = StringUtil::toLowerAsciiCopy(plotTok);

  if (tok == "btestblock") {
    StartBlockTest(st, log);
    return true;
  }
  if (st.blockTest) {
    if (tok == "bclose") {
      CloseBlockTest(st, log);
      log.push_back("BCLOSE — test block closed; back in the block editor.");
      return true;
    }
    if (tok == "bedit" || tok == "bsave" || tok == "bsaveas" || tok == "bparam" ||
        tok == "baction" || tok == "bvisibility" || tok == "attdef" || tok == "beditadd" ||
        tok == "bconnect" || tok == "bconnectedit" || tok == "bconnectmode" || tok == "blockfitting" ||
        tok == "blockrename") {
      log.push_back(plotTok + " — close the test block first (BCLOSE).");
      return true;
    }
  }

  if (tok == "block" || tok == "-block") {
    const std::vector<std::string> f = SplitCommaRest(args);
    if (f.size() < 3 || f.size() > 5) {
      log.push_back("BLOCK — usage: BLOCK <name>, <baseX>, <baseY>[, RETAIN|DELETE|CONVERT][, <baseZ>].");
      return true;
    }
    if (st.selection.empty()) {
      log.push_back("BLOCK — select geometry first, then run BLOCK.");
      return true;
    }
    if (CadBlockFindDef(st.drawing.blockDefs, f[0]) >= 0) {
      log.push_back("BLOCK — name \"" + f[0] + "\" is already used.");
      return true;
    }
    double bx = 0.0, by = 0.0, bz = 0.0;
    if (!TypedBlockPoint(st, f[1], f[2], f.size() == 5 ? &f[4] : nullptr, &bx, &by, &bz)) {
      log.push_back("BLOCK — base point must be numbers.");
      return true;
    }
    std::string mode = "convert";
    if (f.size() >= 4 && !f[3].empty())
      mode = StringUtil::toLowerAsciiCopy(f[3]);
    if (mode != "convert" && mode != "delete" && mode != "retain") {
      log.push_back("BLOCK — unknown mode \"" + f[3] + "\"; use RETAIN, DELETE or CONVERT.");
      return true;
    }
    PushUndoSnapshot(st, "Block");
    CadBlockDefinition def;
    def.name = f[0];
    def.units = CadDrawingInsUnitsName(st.drawing.drawingInsUnits);
    CaptureSelectionInto(st, &def.content, bx, by, bz, &log, "BLOCK");
    for (const CadBlockNested& n : def.content.nested) {
      if (CadBlockWouldCycle(st.drawing.blockDefs, def.name, n.defName)) {
        log.push_back("BLOCK — refused: nested block would create a circular reference.");
        return true;
      }
    }
    st.drawing.blockDefs.push_back(std::move(def));
    if (mode == "delete" || mode == "convert")
      EraseSelectedSources(st);
    st.selection.clear();
    if (mode == "convert") {
      CadBlockRef r;
      r.defName = f[0];
      r.xf.x = bx;
      r.xf.y = by;
      r.xf.z = bz;
      st.drawing.cadBlockRefs.push_back(std::move(r));
      st.drawing.cadBlockRefAttrs.push_back(NewBlockAttr(st));
      st.selection.push_back(
          {SelectedEntity::Type::BlockRef, static_cast<int>(st.drawing.cadBlockRefs.size()) - 1});
    }
    NoteRecent(st, f[0]);
    BumpCadGpuCache(st);
    log.push_back("BLOCK — created \"" + f[0] + "\".");
    return true;
  }

  if (tok == "insert") {
    const std::vector<std::string> f = SplitCommaRest(args);
    if (f.size() < 2) {
      StartInsertBlockCommand(st, log);
      return true;
    }
    if (f.size() < 3 || f.size() == 4 || f.size() > 8) {
      log.push_back("INSERT — usage: INSERT <name>, <x>, <y>[, <sx>, <sy>[, <rotation>[, <sz>[, <z>]]]].");
      return true;
    }
    CadBlockXform xf;
    double rotationDeg = 0.0;
    if (!TypedBlockPoint(st, f[1], f[2], f.size() == 8 ? &f[7] : nullptr, &xf.x, &xf.y, &xf.z) ||
        (f.size() >= 5 && (!TryParseF(f[3], xf.sx) || !TryParseF(f[4], xf.sy))) ||
        (f.size() >= 6 && !TryParseF(f[5], rotationDeg)) ||
        (f.size() >= 7 && !TryParseF(f[6], xf.sz))) {
      log.push_back("INSERT — coordinates and scales must be numbers.");
      return true;
    }
    if (f.size() >= 6)
      xf.rotZ = InsertRotZFromCwNorthDeg(rotationDeg);
    std::snprintf(st.insertBlockName, sizeof(st.insertBlockName), "%s", f[0].c_str());
    st.insertBlockExplode = false;
    if (CadBlockPlaceInsert(st, f[0], xf, false, log))
      CadBlocksAfterPlace(st, log);
    return true;
  }

  if (tok == "explode") {
    int n = 0;
    PushUndoSnapshot(st, "Explode");
    std::vector<int> idx;
    for (const SelectedEntity& e : st.selection) {
      if (e.type == SelectedEntity::Type::BlockRef)
        idx.push_back(e.index);
    }
    std::sort(idx.begin(), idx.end());
    idx.erase(std::unique(idx.begin(), idx.end()), idx.end());
    for (int i = static_cast<int>(idx.size()) - 1; i >= 0; --i) {
      const int k = idx[static_cast<size_t>(i)];
      if (k < 0 || static_cast<size_t>(k) >= st.drawing.cadBlockRefs.size())
        continue;
      EntityAttributes a = NewBlockAttr(st);
      if (static_cast<size_t>(k) < st.drawing.cadBlockRefAttrs.size())
        a = st.drawing.cadBlockRefAttrs[static_cast<size_t>(k)];
      ExplodeRef(st, st.drawing.cadBlockRefs[static_cast<size_t>(k)], a);
      st.drawing.cadBlockRefs.erase(st.drawing.cadBlockRefs.begin() + k);
      if (static_cast<size_t>(k) < st.drawing.cadBlockRefAttrs.size())
        st.drawing.cadBlockRefAttrs.erase(st.drawing.cadBlockRefAttrs.begin() + k);
      ++n;
    }
    // REQ-103 step 8 / issue #390: a Polyline (2D, 3DPOLY, or a rectangle — a 4-vertex polyline per
    // REQ-053) explodes into one LINE/ARC per segment; other selected kinds are reported (REQ-201).
    const int nPoly = ExplodeSelectedPolylines(st, log);
    st.selection.clear();
    EnsureEntityIds(st);
    BumpCadGpuCache(st);
    if (n == 0 && nPoly == 0) {
      log.push_back("EXPLODE — nothing to explode: select a block reference or a polyline.");
    } else {
      std::string msg = "EXPLODE —";
      if (n > 0)
        msg += " " + std::to_string(n) + " block reference(s)";
      if (n > 0 && nPoly > 0)
        msg += ",";
      if (nPoly > 0)
        msg += " " + std::to_string(nPoly) + " polyline(s)";
      msg += ".";
      log.push_back(msg);
    }
    return true;
  }

  if (tok == "bedit") {
    const std::vector<std::string> f = SplitCommaRest(args);
    if (f.empty()) {
      CadBlocksOpenEditPicker(st, log);
      return true;
    }
    CadBlocksEnterNamedEditor(st, f[0], log);
    return true;
  }

  if (tok == "bsave") {
    if (st.blockEditorName.empty()) {
      log.push_back("BSAVE — no block editor is open.");
      return true;
    }
    const int di = CadBlockFindDef(st.drawing.blockDefs, st.blockEditorName);
    if (di >= 0) {
      if (st.blockEditActive)  // ADR-043: fold the model arrays back into the definition
        HarvestDrawingPrimitivesIntoContent(st, &st.drawing.blockDefs[static_cast<size_t>(di)].content);
      st.blockEditorSnapshot = st.drawing.blockDefs[static_cast<size_t>(di)];
    }
    st.blockEditorDirty = false;
    BumpCadGpuCache(st);
    st.blockEditCleanRevision = st.cadGpuRevision;
    // REQ-350 / ADR-062 — this definition's geometry just changed, so any cached Pipe Fittings
    // thumbnail of it now shows the part as it WAS. Marked for re-render; the UI's service pass is what
    // actually drops it, because the renderer is not this layer's to call.
    if (std::find(st.pipeFittingThumbStale.begin(), st.pipeFittingThumbStale.end(), st.blockEditorName) ==
        st.pipeFittingThumbStale.end())
      st.pipeFittingThumbStale.push_back(st.blockEditorName);
    log.push_back("BSAVE — saved \"" + st.blockEditorName + "\". All references update.");
    return true;
  }

  if (tok == "bclose") {
    const std::vector<std::string> f = SplitCommaRest(args);
    if (st.blockEditorName.empty()) {
      log.push_back("BCLOSE — no block editor is open.");
      return true;
    }
    const std::string f0 = f.empty() ? std::string() : StringUtil::toLowerAsciiCopy(f[0]);
    if (f0 == "cancel") {
      st.blockEditCloseAsked = false;
      log.push_back("BCLOSE — canceled; still editing \"" + st.blockEditorName + "\".");
      return true;
    }
    const bool discard = f0 == "discard";
    const bool saveArg = f0 == "save";
    const bool dirty = BlockEditorHasUnsavedEdits(st);
    if (dirty && !discard && !saveArg) {
      st.blockEditCloseAsked = true;  // CadUi raises the Save / Don't Save / Cancel modal
      log.push_back("BCLOSE — unsaved changes to \"" + st.blockEditorName +
                    "\"; choose Save, Don't Save, or Cancel.");
      return true;
    }
    st.blockEditCloseAsked = false;
    const int di = CadBlockFindDef(st.drawing.blockDefs, st.blockEditorName);
    if (discard) {
      if (di >= 0 && CadBlockEqCi(st.blockEditorSnapshot.name, st.blockEditorName))
        st.drawing.blockDefs[static_cast<size_t>(di)] = st.blockEditorSnapshot;
      log.push_back("BCLOSE — discarded edits to \"" + st.blockEditorName + "\".");
    } else {
      if (di >= 0 && st.blockEditActive)
        HarvestDrawingPrimitivesIntoContent(st, &st.drawing.blockDefs[static_cast<size_t>(di)].content);
      log.push_back("BCLOSE — closed \"" + st.blockEditorName + "\".");
    }
    if (st.blockEditActive) {
      // The stash captured blockDefs at enter time; keep the definitions as this session left them
      // and take model geometry, INSERT references and everything else back from the stash.
      std::vector<CadBlockDefinition> editedDefs = std::move(st.drawing.blockDefs);
      CadRestoreGeometrySnapshot(st, st.blockEditModelStash);
      st.drawing.blockDefs = std::move(editedDefs);
      st.blockEditModelStash = DrawingGeometrySnapshot{};
      st.viewportPanX = st.blockEditCamPanX;
      st.viewportPanY = st.blockEditCamPanY;
      st.viewportPanZ = st.blockEditCamPanZ;
      st.viewportZoom = st.blockEditCamZoom;
      st.viewportAzimuthDeg = st.blockEditCamAz;
      st.viewportElevationDeg = st.blockEditCamEl;
      st.viewportRollDeg = st.blockEditCamRoll;  // #153
      CadTruncateActiveUndoStack(st, st.blockEditUndoMark);  // drop session block-geometry snapshots
      st.blockEditActive = false;
    }
    ClearCadSelection(st);
    st.blockEditorName.clear();
    st.blockEditorSnapshot = CadBlockDefinition{};
    st.blockEditorDirty = false;
    st.blockAuthoringPaletteOpen = false;
    BumpCadGpuCache(st);
    return true;
  }

  if (tok == "bsaveas") {
    const std::vector<std::string> f = SplitCommaRest(args);
    if (st.blockEditorName.empty() || f.empty() || f[0].empty()) {
      log.push_back("BSAVEAS — usage: BSAVEAS <newname> (while BEDIT is open).");
      return true;
    }
    if (CadBlockFindDef(st.drawing.blockDefs, f[0]) >= 0) {
      log.push_back("BSAVEAS — name \"" + f[0] + "\" is already used.");
      return true;
    }
    const int di = CadBlockFindDef(st.drawing.blockDefs, st.blockEditorName);
    if (di < 0) {
      log.push_back("BSAVEAS — editor block missing.");
      return true;
    }
    PushUndoSnapshot(st, "Bsaveas");
    CadBlockDefinition copy = st.drawing.blockDefs[static_cast<size_t>(di)];
    if (st.blockEditActive)  // ADR-043: fold the model arrays into the saved copy
      HarvestDrawingPrimitivesIntoContent(st, &copy.content);
    copy.name = f[0];
    copy.id = 0;
    if (CadBlockEqCi(st.blockEditorSnapshot.name, st.blockEditorName))
      st.drawing.blockDefs[static_cast<size_t>(di)] = st.blockEditorSnapshot;
    st.drawing.blockDefs.push_back(std::move(copy));
    st.blockEditorName = f[0];
    st.blockEditorSnapshot = st.drawing.blockDefs.back();
    st.blockEditorDirty = false;
    st.blockEditCloseAsked = false;
    BumpCadGpuCache(st);
    st.blockEditCleanRevision = st.cadGpuRevision;
    log.push_back("BSAVEAS — copied to \"" + f[0] + "\".");
    return true;
  }

  if (tok == "blockredef" || tok == "redefine") {
    const std::vector<std::string> f = SplitCommaRest(args);
    if (f.size() < 3) {
      log.push_back("BLOCKREDEF — usage: BLOCKREDEF <name>, <baseX>, <baseY>[, <baseZ>].");
      return true;
    }
    const int di = CadBlockFindDef(st.drawing.blockDefs, f[0]);
    if (di < 0) {
      log.push_back("BLOCKREDEF — no block named \"" + f[0] + "\".");
      return true;
    }
    double bx = 0.0, by = 0.0, bz = 0.0;
    if (!TypedBlockPoint(st, f[1], f[2], f.size() >= 4 ? &f[3] : nullptr, &bx, &by, &bz)) {
      log.push_back("BLOCKREDEF — base point must be numbers.");
      return true;
    }
    CadBlockContent c;
    CaptureSelectionInto(st, &c, bx, by, bz, &log, "BLOCKREDEF");
    for (const CadBlockNested& nested : c.nested) {
      if (CadBlockWouldCycle(st.drawing.blockDefs, f[0], nested.defName)) {
        log.push_back("BLOCKREDEF — refused: nested block would create a circular reference.");
        return true;
      }
    }
    PushUndoSnapshot(st, "Blockredef");
    st.drawing.blockDefs[static_cast<size_t>(di)].content = std::move(c);
    st.drawing.blockDefs[static_cast<size_t>(di)].baseX = 0.0;
    st.drawing.blockDefs[static_cast<size_t>(di)].baseY = 0.0;
    st.drawing.blockDefs[static_cast<size_t>(di)].baseZ = 0.0;
    BumpCadGpuCache(st);
    log.push_back("BLOCKREDEF — updated \"" + f[0] + "\". References keep their transforms.");
    return true;
  }

  if (tok == "attdef") {
    if (st.blockEditorName.empty()) {
      log.push_back("ATTDEF — open a block with BEDIT first.");
      return true;
    }
    const std::vector<std::string> f = SplitCommaRest(args);
    if (f.size() < 3) {
      log.push_back("ATTDEF — usage: ATTDEF <tag>, <prompt>, <default>[, <x>, <y>].");
      return true;
    }
    const int di = CadBlockFindDef(st.drawing.blockDefs, st.blockEditorName);
    if (di < 0)
      return true;
    CadBlockAttrDef d;
    d.tag = f[0];
    d.prompt = f[1];
    d.defaultValue = f[2];
    if (f.size() >= 5) {
      if (!TryParseF(f[3], d.localX) || !TryParseF(f[4], d.localY)) {
        log.push_back("ATTDEF — x and y must be numbers.");
        return true;
      }
    }
    PushUndoSnapshot(st, "ATTDEF");
    st.drawing.blockDefs[static_cast<size_t>(di)].attrDefs.push_back(std::move(d));
    st.blockEditorDirty = true;
    BumpCadGpuCache(st);
    log.push_back("ATTDEF — tag " + f[0] + ".");
    return true;
  }

  if (tok == "bconnect") {
    // Prompted, one-value-at-a-time wizard (issue #496) — see BConnectStart/-SubmitLine below.
    const std::vector<std::string> f = SplitCommaRest(args);
    BConnectStart(st, f.empty() ? std::string() : f[0], log);
    return true;
  }

  if (tok == "bconnectedit") {
    // Prompted wizard (issue #496) — see BConnectEditStart/-SubmitLine below.
    const std::vector<std::string> f = SplitCommaRest(args);
    BConnectEditStart(st, f.empty() ? std::string() : f[0], log);
    return true;
  }

  if (tok == "bconnectmode") {
    // Prompted, one-value-at-a-time wizard (issue #496) — see BConnectModeStart/-SubmitLine below.
    const std::vector<std::string> f = SplitCommaRest(args);
    BConnectModeStart(st, f.empty() ? std::string() : f[0], log);
    return true;
  }

  if (tok == "blockfitting") {
    // Prompted wizard (issue #496) — see BlockFittingStart/-SubmitLine below.
    BlockFittingStart(st, log);
    return true;
  }

  if (tok == "attedit") {
    const std::vector<std::string> f = SplitCommaRest(args);
    if (f.size() < 2) {
      log.push_back("ATTEDIT — usage: ATTEDIT <tag>, <value> (with block references selected).");
      return true;
    }
    PushUndoSnapshot(st, "Attedit");
    int n = 0;
    for (const SelectedEntity& e : st.selection) {
      if (e.type != SelectedEntity::Type::BlockRef)
        continue;
      if (e.index < 0 || static_cast<size_t>(e.index) >= st.drawing.cadBlockRefs.size())
        continue;
      CadBlockAttrSet(&st.drawing.cadBlockRefs[static_cast<size_t>(e.index)], f[0], f[1]);
      ++n;
    }
    log.push_back("ATTEDIT — " + std::to_string(n) + " reference(s).");
    return true;
  }

  if (tok == "attsync") {
    PushUndoSnapshot(st, "Attsync");
    int n = 0;
    for (CadBlockRef& r : st.drawing.cadBlockRefs) {
      const int di = CadBlockFindDef(st.drawing.blockDefs, r.defName);
      if (di < 0)
        continue;
      const CadBlockDefinition& def = st.drawing.blockDefs[static_cast<size_t>(di)];
      for (const CadBlockAttrDef& ad : def.attrDefs) {
        bool have = false;
        for (const CadBlockAttrValue& v : r.attributes) {
          if (CadBlockEqCi(v.tag, ad.tag))
            have = true;
        }
        if (!have) {
          CadBlockAttrSet(&r, ad.tag, ad.defaultValue);
          ++n;
        }
      }
    }
    log.push_back("ATTSYNC — filled " + std::to_string(n) + " missing attribute(s) from definitions.");
    return true;
  }

  if (tok == "attext") {
    const std::vector<std::string> f = SplitCommaRest(args);
    std::ostringstream oss;
    oss << "ATTEXT";
    for (const CadBlockRef& r : st.drawing.cadBlockRefs) {
      const int di = CadBlockFindDef(st.drawing.blockDefs, r.defName);
      if (di < 0)
        continue;
      const CadBlockDefinition& def = st.drawing.blockDefs[static_cast<size_t>(di)];
      oss << "\n" << r.defName;
      for (const CadBlockAttrDef& ad : def.attrDefs)
        oss << "," << ad.tag << "=" << CadBlockAttrGet(r, def, ad.tag);
    }
    log.push_back(oss.str());
    if (!f.empty()) {
      std::ofstream out(f[0]);
      if (out)
        out << oss.str();
    }
    return true;
  }

  if (tok == "blocklist") {
    if (st.drawing.blockDefs.empty()) {
      log.push_back("BLOCKLIST — (none).");
      return true;
    }
    for (const CadBlockDefinition& d : st.drawing.blockDefs) {
      const int refs = CadBlockCountRefs(st.drawing.cadBlockRefs, d.name);
      log.push_back("BLOCKLIST — " + d.name + " refs=" + std::to_string(refs) +
                    " nested=" + std::to_string(d.content.nested.size()) +
                    " attrs=" + std::to_string(d.attrDefs.size()) +
                    (d.parameters.empty() ? " dynamic=no" : " dynamic=yes") +
                    " vis=" + std::to_string(d.visibilityStates.size()));
    }
    return true;
  }

  if (tok == "blockstats") {
    const std::vector<std::string> f = SplitCommaRest(args);
    std::string name = f.empty() ? std::string() : f[0];
    if (name.empty() && !st.selection.empty() && st.selection[0].type == SelectedEntity::Type::BlockRef) {
      const int k = st.selection[0].index;
      if (k >= 0 && static_cast<size_t>(k) < st.drawing.cadBlockRefs.size())
        name = st.drawing.cadBlockRefs[static_cast<size_t>(k)].defName;
    }
    const int di = CadBlockFindDef(st.drawing.blockDefs, name);
    if (di < 0) {
      log.push_back("BLOCKSTATS — name a definition or select a reference.");
      return true;
    }
    const CadBlockDefinition& d = st.drawing.blockDefs[static_cast<size_t>(di)];
    log.push_back("Definition: " + d.name);
    log.push_back("References: " + std::to_string(CadBlockCountRefs(st.drawing.cadBlockRefs, d.name)));
    log.push_back("Attributes: " + std::to_string(d.attrDefs.size()));
    log.push_back("Nested Blocks: " + std::to_string(d.content.nested.size()));
    log.push_back(std::string("Dynamic: ") + (d.parameters.empty() ? "No" : "Yes"));
    log.push_back("Visibility States: " + std::to_string(d.visibilityStates.size()));
    return true;
  }

  if (tok == "purge" || tok == "-purge") {
    // During BEDIT, the model references are stashed and the open definition may have no inserts.
    if (st.blockEditActive) {
      log.push_back("PURGE — BEDIT is active. Close the block editor before purging.");
      return true;
    }
    const std::vector<std::string> f = SplitCommaRest(args);
    PushUndoSnapshot(st, "Purge");
    int n = 0;
    for (int i = static_cast<int>(st.drawing.blockDefs.size()) - 1; i >= 0; --i) {
      const std::string& nm = st.drawing.blockDefs[static_cast<size_t>(i)].name;
      if (CadBlockCountRefs(st.drawing.cadBlockRefs, nm) > 0 || CadBlockDefUsedBy(st.drawing.blockDefs, nm))
        continue;
      if (std::any_of(st.drawing.paperLayouts.begin(), st.drawing.paperLayouts.end(),
                      [&nm](const PaperLayout& layout) {
                        return CadBlockCountRefs(layout.paperBlockRefs, nm) > 0;
                      }))
        continue;
      if (!f.empty() && !CadBlockEqCi(f[0], "blocks") && !CadBlockEqCi(f[0], nm) &&
          !CadBlockEqCi(f[0], "*"))
        continue;
      st.drawing.blockDefs.erase(st.drawing.blockDefs.begin() + i);
      ++n;
    }
    log.push_back("PURGE — removed " + std::to_string(n) + " unused block definition(s).");
    return true;
  }

  if (tok == "blockrename") {
    const std::vector<std::string> f = SplitCommaRest(args);
    if (f.size() != 2 || f[0].empty() || f[1].empty()) {
      log.push_back("BLOCKRENAME — usage: BLOCKRENAME <old>, <new>.");
      return true;
    }
    const int di = CadBlockFindDef(st.drawing.blockDefs, f[0]);
    if (di < 0) {
      log.push_back("BLOCKRENAME — no block named \"" + f[0] + "\".");
      return true;
    }
    if (CadBlockFindDef(st.drawing.blockDefs, f[1]) >= 0) {
      log.push_back("BLOCKRENAME — \"" + f[1] + "\" is already used.");
      return true;
    }
    const std::string old = st.drawing.blockDefs[static_cast<size_t>(di)].name;
    const std::string& newName = f[1];
    const bool editorWasClean = st.blockEditActive && !BlockEditorHasUnsavedEdits(st);
    if (!st.blockEditActive) {
      PushUndoSnapshot(st, "Blockrename");
      if (st.activeDrawingIdx >= 0 && static_cast<size_t>(st.activeDrawingIdx) < st.documents.size()) {
        auto& doc = st.documents[static_cast<size_t>(st.activeDrawingIdx)];
        if (!doc.undoStack.empty())
          doc.undoStack.back().blockSessionRenames.push_back({old, newName});
      }
    }
    RenameBlockInDrawingContent(st.drawing, old, newName);
    if (st.blockEditActive) {
      RenameBlockInDrawingContent(st.blockEditModelStash.content, old, newName);
      if (st.activeDrawingIdx >= 0 && static_cast<size_t>(st.activeDrawingIdx) < st.documents.size()) {
        auto& doc = st.documents[static_cast<size_t>(st.activeDrawingIdx)];
        if (st.blockEditUndoMark > 0 && st.blockEditUndoMark <= doc.undoStack.size() &&
            doc.undoStack[st.blockEditUndoMark - 1].description == "Bedit")
          doc.undoStack[st.blockEditUndoMark - 1].blockSessionRenames.push_back({old, newName});
        for (size_t i = st.blockEditUndoMark; i < doc.undoStack.size(); ++i)
          RenameBlockInDrawingContent(doc.undoStack[i].content, old, newName);
        for (DrawingGeometrySnapshot& snap : doc.redoStack)
          RenameBlockInDrawingContent(snap.content, old, newName);
      }
    }
    if (!st.blockEditorName.empty() && CadBlockEqCi(st.blockEditorName, old))
      st.blockEditorName = newName;
    if (!st.blockEditorSnapshot.name.empty() && CadBlockEqCi(st.blockEditorSnapshot.name, old))
      st.blockEditorSnapshot.name = newName;
    RenameBlockNestedRefs(st.blockEditorSnapshot.content.nested, old, newName);
    CadRenameBlockSessionFields(st, old, newName);
    BumpCadGpuCache(st);
    if (editorWasClean)
      st.blockEditCleanRevision = st.cadGpuRevision;
    log.push_back("BLOCKRENAME — " + old + " -> " + newName + ".");
    return true;
  }

  if (tok == "bparam") {
    if (st.blockEditorName.empty()) {
      log.push_back("BPARAM — open a block with BEDIT first.");
      return true;
    }
    const std::vector<std::string> f = SplitCommaRest(args);
    if (f.size() < 2) {
      log.push_back("BPARAM — usage: BPARAM <name>, <kind>[, <value>].");
      return true;
    }
    const int di = CadBlockFindDef(st.drawing.blockDefs, st.blockEditorName);
    if (di < 0)
      return true;
    CadBlockParameter p;
    p.name = f[0];
    p.kind = ParseParamKind(f[1]);
    if (f.size() >= 3 && !TryParseF(f[2], p.value)) {
      log.push_back("BPARAM — value must be a number.");
      return true;
    }
    PushUndoSnapshot(st, "Block parameter");
    st.drawing.blockDefs[static_cast<size_t>(di)].parameters.push_back(std::move(p));
    st.blockEditorDirty = true;
    BumpCadGpuCache(st);
    log.push_back("BPARAM — added " + f[0] + ".");
    return true;
  }

  if (tok == "baction") {
    if (st.blockEditorName.empty()) {
      log.push_back("BACTION — open a block with BEDIT first.");
      return true;
    }
    const std::vector<std::string> f = SplitCommaRest(args);
    if (f.size() < 2) {
      log.push_back("BACTION — usage: BACTION <kind>, <param>[, ox, oy, dx, dy, thresh].");
      return true;
    }
    const int di = CadBlockFindDef(st.drawing.blockDefs, st.blockEditorName);
    if (di < 0)
      return true;
    CadBlockAction a;
    a.kind = ParseActionKind(f[0]);
    a.paramName = f[1];
    if (f.size() >= 7) {
      if (!TryParseF(f[2], a.originX) || !TryParseF(f[3], a.originY) ||
          !TryParseF(f[4], a.dirX) || !TryParseF(f[5], a.dirY) ||
          !TryParseF(f[6], a.threshold)) {
        log.push_back("BACTION — ox, oy, dx, dy and thresh must be numbers.");
        return true;
      }
    }
    PushUndoSnapshot(st, "Block action");
    st.drawing.blockDefs[static_cast<size_t>(di)].actions.push_back(std::move(a));
    st.blockEditorDirty = true;
    BumpCadGpuCache(st);
    log.push_back("BACTION — bound to " + f[1] + ".");
    return true;
  }

  if (tok == "bvisibility") {
    if (st.blockEditorName.empty()) {
      log.push_back("BVISIBILITY — open a block with BEDIT first.");
      return true;
    }
    const std::vector<std::string> f = SplitCommaRest(args);
    if (f.empty()) {
      log.push_back("BVISIBILITY — usage: BVISIBILITY <state>.");
      return true;
    }
    const int di = CadBlockFindDef(st.drawing.blockDefs, st.blockEditorName);
    if (di < 0)
      return true;
    PushUndoSnapshot(st, "Block visibility state");
    st.drawing.blockDefs[static_cast<size_t>(di)].visibilityStates.push_back(f[0]);
    st.blockEditorDirty = true;
    BumpCadGpuCache(st);
    log.push_back("BVISIBILITY — state " + f[0] + ".");
    return true;
  }

  if (tok == "bsetvis") {
    const std::vector<std::string> f = SplitCommaRest(args);
    if (f.empty()) {
      log.push_back("BSETVIS — usage: BSETVIS <state> (selected references).");
      return true;
    }
    bool changed = false;
    for (const SelectedEntity& e : st.selection) {
      if (e.type != SelectedEntity::Type::BlockRef || e.index < 0 ||
          static_cast<size_t>(e.index) >= st.drawing.cadBlockRefs.size())
        continue;
      CadBlockRef& ref = st.drawing.cadBlockRefs[static_cast<size_t>(e.index)];
      if (ref.visState == f[0])
        continue;
      if (!changed)
        PushUndoSnapshot(st, "BSETVIS");
      ref.visState = f[0];
      changed = true;
    }
    if (changed)
      BumpCadGpuCache(st);
    log.push_back("BSETVIS — " + f[0] + ".");
    return true;
  }

  if (tok == "bsetparam") {
    const std::vector<std::string> f = SplitCommaRest(args);
    if (f.size() < 2) {
      log.push_back("BSETPARAM — usage: BSETPARAM <name>, <value> (selected references).");
      return true;
    }
    double v = 0.0;
    if (!TryParseF(f[1], v)) {
      log.push_back("BSETPARAM — value must be a number.");
      return true;
    }
    bool changed = false;
    for (const SelectedEntity& e : st.selection) {
      if (e.type != SelectedEntity::Type::BlockRef || e.index < 0 ||
          static_cast<size_t>(e.index) >= st.drawing.cadBlockRefs.size())
        continue;
      CadBlockRef& ref = st.drawing.cadBlockRefs[static_cast<size_t>(e.index)];
      const auto param = std::find_if(ref.paramState.begin(), ref.paramState.end(),
                                     [&](const CadBlockParameter& p) { return CadBlockEqCi(p.name, f[0]); });
      if (param != ref.paramState.end() && param->value == v)
        continue;
      if (!changed)
        PushUndoSnapshot(st, "BSETPARAM");
      CadBlockParamSet(&ref, f[0], v);
      changed = true;
    }
    if (changed)
      BumpCadGpuCache(st);
    log.push_back("BSETPARAM — " + f[0] + "=" + f[1] + ".");
    return true;
  }

  if (tok == "beditadd") {
    if (st.blockEditorName.empty()) {
      log.push_back("BEDITADD — open a block with BEDIT first.");
      return true;
    }
    const std::vector<std::string> f = SplitCommaRest(args);
    if (f.size() < 5 || StringUtil::toLowerAsciiCopy(f[0]) != "line") {
      log.push_back("BEDITADD — usage: BEDITADD LINE, x1, y1, x2, y2[, visState].");
      return true;
    }
    const int di = CadBlockFindDef(st.drawing.blockDefs, st.blockEditorName);
    if (di < 0)
      return true;
    double x1 = 0.0, y1 = 0.0, x2 = 0.0, y2 = 0.0;
    if (!TryParseF(f[1], x1) || !TryParseF(f[2], y1) || !TryParseF(f[3], x2) ||
        !TryParseF(f[4], y2)) {
      log.push_back("BEDITADD — x1, y1, x2, y2 must be numbers.");
      return true;
    }
    const std::string visState = f.size() >= 6 ? f[5] : std::string();
    PushUndoSnapshot(st, "BEDITADD");
    if (st.blockEditActive) {
      // ADR-043: an active session keeps the geometry in the model arrays; add there so it survives
      // the harvest on Save (and shows in the isolated view like any other draw).
      st.drawing.pushLine(CadLineRecord{x1, y1, 0.0, x2, y2, 0.0});
      EntityAttributes attrs{};
      if (!visState.empty()) {
        // The harvest matches visibility by entity id, so the line needs its id now.
        EnsureEntityIds(st);
        attrs.id = AllocEntityId(st);
        st.blockEditAddedLineVis.insert_or_assign(attrs.id, visState);
      }
      st.drawing.userLineAttrs.push_back(std::move(attrs));
    } else {
      CadBlockContent& c = st.drawing.blockDefs[static_cast<size_t>(di)].content;
      c.pushLine(CadLineRecord{x1, y1, 0.0, x2, y2, 0.0});
      // Older definitions can have fewer attributes or tags than lines; resize so the new entries land
      // on the line just added.
      c.userLineAttrs.resize(c.lineCount());
      c.userLineAttrs.back() = EntityAttributes{};
      c.lineVis.resize(c.lineCount());
      c.lineVis.back() = visState;
    }
    st.blockEditorDirty = true;
    BumpCadGpuCache(st);
    log.push_back("BEDITADD — line added in local coordinates.");
    return true;
  }

  if (tok == "blocknest") {
    const std::vector<std::string> f = SplitCommaRest(args);
    if (f.size() < 2) {
      log.push_back("BLOCKNEST — usage: BLOCKNEST <host>, <child>.");
      return true;
    }
    const int hi = CadBlockFindDef(st.drawing.blockDefs, f[0]);
    const int ci = CadBlockFindDef(st.drawing.blockDefs, f[1]);
    if (hi < 0 || ci < 0) {
      log.push_back("BLOCKNEST — both names must exist.");
      return true;
    }
    if (CadBlockWouldCycle(st.drawing.blockDefs, f[0], f[1])) {
      log.push_back("BLOCKNEST — refused circular reference.");
      return true;
    }
    CadBlockNested n;
    n.defName = st.drawing.blockDefs[static_cast<size_t>(ci)].name;
    const bool editingThisBlock =
        st.blockEditActive && CadBlockEqCi(st.drawing.blockDefs[static_cast<size_t>(hi)].name, st.blockEditorName);
    const bool preserveClean =
        st.blockEditActive && !editingThisBlock && !BlockEditorHasUnsavedEdits(st);
    PushUndoSnapshot(st, "BLOCKNEST");
    st.drawing.blockDefs[static_cast<size_t>(hi)].content.nested.push_back(std::move(n));
    if (editingThisBlock)
      st.blockEditorDirty = true;
    BumpCadGpuCache(st);
    if (preserveClean)
      st.blockEditCleanRevision = st.cadGpuRevision;
    log.push_back("BLOCKNEST — " + f[1] + " inside " + f[0] + ".");
    return true;
  }

  if (tok == "insunits") {
    const std::vector<std::string> f = SplitCommaRest(args);
    if (f.empty()) {
      log.push_back("INSUNITS — " + CadDrawingInsUnitsName(st.drawing.drawingInsUnits) + ".");
      return true;
    }
    const int code = CadDrawingInsUnitsCode(f[0]);
    if (code != st.drawing.drawingInsUnits) {
      PushUndoSnapshot(st, "INSUNITS");  // the drawing unit is undoable (REQ-357)
      st.drawing.drawingInsUnits = code;
      BumpCadGpuCache(st);
    }
    log.push_back("INSUNITS — drawing units " + CadDrawingInsUnitsName(st.drawing.drawingInsUnits) + ".");
    return true;
  }

  if (tok == "blockunits") {
    const std::vector<std::string> f = SplitCommaRest(args);
    if (f.size() < 2) {
      log.push_back("BLOCKUNITS — usage: BLOCKUNITS <name>, <units>.");
      return true;
    }
    const int di = CadBlockFindDef(st.drawing.blockDefs, f[0]);
    if (di < 0) {
      log.push_back("BLOCKUNITS — no block named \"" + f[0] + "\".");
      return true;
    }
    CadBlockDefinition& def = st.drawing.blockDefs[static_cast<size_t>(di)];
    if (def.units != f[1]) {
      const bool editingThisBlock =
          st.blockEditActive && CadBlockEqCi(def.name, st.blockEditorName);
      const bool preserveClean =
          st.blockEditActive && !editingThisBlock && !BlockEditorHasUnsavedEdits(st);
      PushUndoSnapshot(st, "BLOCKUNITS");
      def.units = f[1];
      if (editingThisBlock)
        st.blockEditorDirty = true;
      BumpCadGpuCache(st);
      if (preserveClean)
        st.blockEditCleanRevision = st.cadGpuRevision;
    }
    log.push_back("BLOCKUNITS — " + f[0] + " is " + f[1] + ".");
    return true;
  }

  if (tok == "blocksearch") {
    const std::vector<std::string> f = SplitCommaRest(args);
    const std::string q = f.empty() ? st.blockLibraryFilter : f[0];
    st.blockLibraryFilter = q;
    int n = 0;
    for (const CadBlockDefinition& d : st.drawing.blockDefs) {
      if (q.empty() || StringUtil::toLowerAsciiCopy(d.name).find(StringUtil::toLowerAsciiCopy(q)) !=
                           std::string::npos) {
        log.push_back("BLOCKSEARCH — " + d.name);
        ++n;
      }
    }
    if (n == 0)
      log.push_back("BLOCKSEARCH — no matches.");
    return true;
  }

  if (tok == "blockfav") {
    const std::vector<std::string> f = SplitCommaRest(args);
    if (f.empty()) {
      for (const std::string& n : st.blockFavorites)
        log.push_back("BLOCKFAV — " + n);
      if (st.blockFavorites.empty())
        log.push_back("BLOCKFAV — (none).");
      return true;
    }
    st.blockFavorites.erase(std::remove_if(st.blockFavorites.begin(), st.blockFavorites.end(),
                                           [&](const std::string& n) { return CadBlockEqCi(n, f[0]); }),
                            st.blockFavorites.end());
    st.blockFavorites.push_back(f[0]);
    log.push_back("BLOCKFAV — added " + f[0] + ".");
    return true;
  }

  if (tok == "blockrecent") {
    for (const std::string& n : st.blockRecent)
      log.push_back("BLOCKRECENT — " + n);
    if (st.blockRecent.empty())
      log.push_back("BLOCKRECENT — (none).");
    return true;
  }

  if (tok == "blocklib" || tok == "blockbrowser") {
    log.push_back("BLOCKLIB — drawing library:");
    for (const CadBlockDefinition& d : st.drawing.blockDefs) {
      double mnX = 0, mnY = 0, mxX = 0, mxY = 0;
      CadBlockRef preview;
      preview.defName = d.name;
      CadBlockWorldAabb(st.drawing.blockDefs, preview, &mnX, &mnY, &mxX, &mxY);
      log.push_back("  " + d.name + " preview " + std::to_string(mxX - mnX) + " x " +
                    std::to_string(mxY - mnY));
    }
    return true;
  }

  if (tok == "wblock") {
    // issue #284: WBLOCK writes a single block definition out to its own .dwg, using the same
    // ADR-044 JSON trailer mechanism as whole-drawing save. The trailer's blockDefs array holds
    // just this one definition; BLOCKIMPORT reading it back finds scratch.blockDefs already
    // populated (see ImportCadBlocksFromPathImpl) and merges it directly — no drawing-capture needed.
    // Both arguments given: write straight out, the way scripts and the two `[issue284][wblock]`
    // tests drive it. Bare `WBLOCK` used to answer with a usage line; at the user's request
    // (2026-09-23) it now opens the save dialog, which is what AutoCAD's own WBLOCK does.
    const std::vector<std::string> f = SplitCommaRest(args);
    if (f.size() < 2) {
      StartWblockDialog(st, log);
      return true;
    }
    CadBlocksWriteBlockToFile(st, f[0], f[1].c_str(), log);
    return true;
  }

  if (tok == "pipecatalog" || tok == "pcat" || tok == "pipepalette") {
    if (const stepengine::CommandDef* def = stepengine::CommandRegistry::Instance().FindAny(tok);
        def && def->execute) {
      std::string rest;
      std::getline(args, rest);
      def->execute(st, StringUtil::trimCopy(rest), log);
      return true;
    }
  }

  if (tok == "libexport") {
    // Fittings library export workflow (issue #486 increment A3). Writes the definition as a
    // .dwg (same ADR-044 trailer WBLOCK uses, so partType/pressureClass/partNumber and every
    // connection's role/engagementLength/compatibilityTag already round-trip — see #488) plus a
    // small .json sidecar summarizing that same metadata, so a future library browser (A5) can
    // filter by size/class/type without opening the DWG. The DWG trailer stays authoritative;
    // the sidecar is a convenience index only.
    const std::vector<std::string> f = SplitCommaRest(args);
    if (f.empty()) {
      log.push_back("LIBEXPORT — usage: LIBEXPORT <name>[, <path.dwg>].");
      return true;
    }
    const int di = CadBlockFindDef(st.drawing.blockDefs, f[0]);
    if (di < 0) {
      log.push_back("LIBEXPORT — no block named \"" + f[0] + "\".");
      return true;
    }
    const CadBlockDefinition& def = st.drawing.blockDefs[static_cast<size_t>(di)];
    if (def.partType == CadPipePartType::None) {
      log.push_back("LIBEXPORT — \"" + f[0] + "\" has no fitting metadata; tag it with BLOCKFITTING first.");
      return true;
    }
    namespace fs = std::filesystem;
    fs::path dwgPath;
    if (f.size() >= 2 && !f[1].empty()) {
      dwgPath = fs::u8path(f[1]);
    } else {
      const fs::path dir = CadFittingLibraryExportDir();
      if (dir.empty()) {
        log.push_back("LIBEXPORT — could not determine the user library directory; pass an explicit path.");
        return true;
      }
      std::error_code mkEc;
      fs::create_directories(dir, mkEc);
      dwgPath = dir / (def.name + ".dwg");
    }
    AppCommandState tmp;
    tmp.drawing.modelUnitsPerPlottedInch = st.drawing.modelUnitsPerPlottedInch;  // its text heights are at this scale
    std::vector<size_t> pending{static_cast<size_t>(di)};
    std::vector<bool> queued(st.drawing.blockDefs.size(), false);
    queued[pending.front()] = true;
    for (size_t i = 0; i < pending.size(); ++i) {
      const CadBlockDefinition& current = st.drawing.blockDefs[pending[i]];
      tmp.drawing.blockDefs.push_back(current);
      for (const CadBlockNested& nested : current.content.nested) {
        const int nestedIndex = CadBlockFindDef(st.drawing.blockDefs, nested.defName);
        if (nestedIndex < 0) {
          log.push_back("LIBEXPORT — block \"" + current.name + "\" references missing block \"" + nested.defName + "\".");
          return true;
        }
        const size_t index = static_cast<size_t>(nestedIndex);
        if (!queued[index]) {
          queued[index] = true;
          pending.push_back(index);
        }
      }
    }
    if (!ExportDwgFile(tmp, dwgPath.u8string().c_str(), log)) {
      log.push_back("LIBEXPORT — could not write " + dwgPath.u8string() + ".");
      return true;
    }
    fs::path sidecar = dwgPath;
    sidecar.replace_extension(".json");
    std::ofstream out(sidecar, std::ios::binary);
    if (out) {
      nlohmann::json j;
      j["name"] = def.name;
      j["partType"] = std::string(CadPipePartTypeTag(def.partType));
      j["nominalSize"] = def.nominalSize;
      if (def.pressureClass != CadPipePressureClass::None)
        j["pressureClass"] = std::string(CadPipePressureClassTag(def.pressureClass));
      if (!def.partNumber.empty())
        j["partNumber"] = def.partNumber;
      nlohmann::json conns = nlohmann::json::array();
      for (const CadBlockConnection& c : def.connections) {
        nlohmann::json cj;
        cj["name"] = c.name;
        cj["role"] = std::string(CadBlockConnectionRoleTag(c.role));
        cj["nominalSize"] = c.nominalSize;
        conns.push_back(std::move(cj));
      }
      j["connections"] = std::move(conns);
      out << j.dump(2);
    } else {
      log.push_back("LIBEXPORT — wrote the DWG but could not write the metadata sidecar " + sidecar.u8string() + ".");
    }
    log.push_back("LIBEXPORT — wrote \"" + def.name + "\" to " + dwgPath.u8string() + ".");
    return true;
  }

  if (tok == "blockimport") {
    const std::vector<std::string> f = SplitCommaRest(args);
    if (f.empty() || f[0].empty()) {
      CadBlocksImportWithPicker(st, log);
      return true;
    }
    PushUndoSnapshot(st, "Blockimport");
    ImportCadBlocksFromPath(st, f[0].c_str(), log);
    BumpCadGpuCache(st);
    return true;
  }

  if (tok == "bgrip") {
    log.push_back("BGRIP — stretch/move/rotate/flip grips follow BPARAM values on the selected INSERT.");
    return true;
  }

  if (tok == "makeblock") {
    const std::vector<std::string> f = SplitCommaRest(args);
    if (f.empty()) {
      log.push_back("MAKEBLOCK — usage: MAKEBLOCK <name>.");
      return true;
    }
    if (CadBlockFindDef(st.drawing.blockDefs, f[0]) >= 0) {
      log.push_back("MAKEBLOCK — name \"" + f[0] + "\" is already used.");
      return true;
    }
    PushUndoSnapshot(st, "Makeblock");
    CadBlockDefinition def;
    def.name = f[0];
    def.units = CadDrawingInsUnitsName(st.drawing.drawingInsUnits);
    st.drawing.blockDefs.push_back(std::move(def));
    log.push_back("MAKEBLOCK — created \"" + f[0] + "\".");
    return true;
  }

  if (tok == "mkline") {
    const std::vector<std::string> f = SplitCommaRest(args);
    if (f.size() != 4) {
      log.push_back("MKLINE — usage: MKLINE <x0>, <y0>, <x1>, <y1>.");
      return true;
    }
    double x0 = 0.0, y0 = 0.0, x1 = 0.0, y1 = 0.0;
    double z0 = 0.0, z1 = 0.0;
    if (!TypedBlockPoint(st, f[0], f[1], nullptr, &x0, &y0, &z0) || !TypedBlockPoint(st, f[2], f[3], nullptr, &x1, &y1, &z1)) {
      log.push_back("MKLINE — coordinates must be numbers.");
      return true;
    }
    PushUndoSnapshot(st, "Mkline");
    st.drawing.pushLine(CadLineRecord{x0, y0, z0, x1, y1, z1});
    st.drawing.userLineAttrs.push_back(NewBlockAttr(st));
    EnsureEntityIds(st);
    BumpCadGpuCache(st);
    log.push_back("MKLINE — added.");
    return true;
  }

  if (tok == "selline") {
    st.selection.clear();
    const int n = static_cast<int>(st.drawing.lineCount());
    if (n <= 0) {
      log.push_back("SELLINE — no lines.");
      return true;
    }
    st.selection.push_back({SelectedEntity::Type::LineSeg, n - 1});
    log.push_back("SELLINE — line " + std::to_string(n - 1) + ".");
    return true;
  }

  if (tok == "selblock") {
    st.selection.clear();
    if (st.drawing.cadBlockRefs.empty()) {
      log.push_back("SELBLOCK — no block references.");
      return true;
    }
    st.selection.push_back(
        {SelectedEntity::Type::BlockRef, static_cast<int>(st.drawing.cadBlockRefs.size()) - 1});
    log.push_back("SELBLOCK — insert " + std::to_string(st.drawing.cadBlockRefs.size() - 1) + ".");
    return true;
  }

  if (tok == "movesel") {
    const std::vector<std::string> f = SplitCommaRest(args);
    if (f.size() != 2) {
      log.push_back("MOVESEL — usage: MOVESEL <dx>, <dy>.");
      return true;
    }
    double dx = 0.0, dy = 0.0;
    if (!TryParseF(f[0], dx) || !TryParseF(f[1], dy)) {
      log.push_back("MOVESEL — offsets must be numbers.");
      return true;
    }
    PushUndoSnapshot(st, "Movesel");
    for (const SelectedEntity& e : st.selection) {
      if (e.type != SelectedEntity::Type::BlockRef)
        continue;
      if (e.index < 0 || static_cast<size_t>(e.index) >= st.drawing.cadBlockRefs.size())
        continue;
      CadBlockTranslate(&st.drawing.cadBlockRefs[static_cast<size_t>(e.index)], dx, dy, 0.0);
    }
    BumpCadGpuCache(st);
    log.push_back("MOVESEL — done.");
    return true;
  }

  if (tok == "copysel") {
    const std::vector<std::string> f = SplitCommaRest(args);
    if (f.size() != 2) {
      log.push_back("COPYSEL — usage: COPYSEL <dx>, <dy>.");
      return true;
    }
    double dx = 0.0, dy = 0.0;
    if (!TryParseF(f[0], dx) || !TryParseF(f[1], dy)) {
      log.push_back("COPYSEL — offsets must be numbers.");
      return true;
    }
    PushUndoSnapshot(st, "Copysel");
    int n = 0;
    std::vector<CadBlockRef> extra;
    std::vector<EntityAttributes> extraA;
    for (const SelectedEntity& e : st.selection) {
      if (e.type != SelectedEntity::Type::BlockRef)
        continue;
      if (e.index < 0 || static_cast<size_t>(e.index) >= st.drawing.cadBlockRefs.size())
        continue;
      CadBlockRef c = st.drawing.cadBlockRefs[static_cast<size_t>(e.index)];
      CadBlockTranslate(&c, dx, dy, 0.0);
      extra.push_back(std::move(c));
      EntityAttributes a = NewBlockAttr(st);
      if (static_cast<size_t>(e.index) < st.drawing.cadBlockRefAttrs.size())
        a = st.drawing.cadBlockRefAttrs[static_cast<size_t>(e.index)];
      a.id = 0;
      extraA.push_back(std::move(a));
      ++n;
    }
    st.drawing.cadBlockRefs.insert(st.drawing.cadBlockRefs.end(), extra.begin(), extra.end());
    st.drawing.cadBlockRefAttrs.insert(st.drawing.cadBlockRefAttrs.end(), extraA.begin(), extraA.end());
    EnsureEntityIds(st);
    BumpCadGpuCache(st);
    log.push_back("COPYSEL — " + std::to_string(n) + " reference(s).");
    return true;
  }

  if (tok == "rotatesel") {
    const std::vector<std::string> f = SplitCommaRest(args);
    if (f.size() != 3) {
      log.push_back("ROTATESEL — usage: ROTATESEL <baseX>, <baseY>, <deg>.");
      return true;
    }
    double bx = 0.0, by = 0.0, bz = 0.0, degrees = 0.0;
    if (!TypedBlockPoint(st, f[0], f[1], nullptr, &bx, &by, &bz) || !TryParseF(f[2], degrees)) {
      log.push_back("ROTATESEL — values must be numbers.");
      return true;
    }
    const double rad = degrees * 0.017453292519943296;
    PushUndoSnapshot(st, "Rotatesel");
    TransformSelectedInserts(st, GoSurvey::Document::SimilarityTransform::RotationZ(bx, by, rad));
    BumpCadGpuCache(st);
    log.push_back("ROTATESEL — done.");
    return true;
  }

  if (tok == "scalesel") {
    const std::vector<std::string> f = SplitCommaRest(args);
    if (f.size() != 3) {
      log.push_back("SCALESEL — usage: SCALESEL <baseX>, <baseY>, <factor>.");
      return true;
    }
    double bx = 0.0, by = 0.0, bz = 0.0, sc = 0.0;
    if (!TypedBlockPoint(st, f[0], f[1], nullptr, &bx, &by, &bz) || !TryParseF(f[2], sc)) {
      log.push_back("SCALESEL — values must be numbers.");
      return true;
    }
    PushUndoSnapshot(st, "Scalesel");
    TransformSelectedInserts(st, GoSurvey::Document::SimilarityTransform::UniformScale({bx, by, bz}, sc));
    BumpCadGpuCache(st);
    log.push_back("SCALESEL — done.");
    return true;
  }

  if (tok == "mirrorsel") {
    const std::vector<std::string> f = SplitCommaRest(args);
    if (f.size() != 4) {
      log.push_back("MIRRORSEL — usage: MIRRORSEL <x0>, <y0>, <x1>, <y1>.");
      return true;
    }
    double x0 = 0.0, y0 = 0.0, x1 = 0.0, y1 = 0.0;
    double z = 0.0;
    if (!TypedBlockPoint(st, f[0], f[1], nullptr, &x0, &y0, &z) || !TypedBlockPoint(st, f[2], f[3], nullptr, &x1, &y1, &z)) {
      log.push_back("MIRRORSEL — coordinates must be numbers.");
      return true;
    }
    PushUndoSnapshot(st, "Mirrorsel");
    TransformSelectedInserts(st, GoSurvey::Document::SimilarityTransform::ReflectionAcrossLineXY(x0, y0, x1, y1));
    BumpCadGpuCache(st);
    log.push_back("MIRRORSEL — done.");
    return true;
  }

  if (tok == "undo") {
    DoUndo(st, log);
    return true;
  }
  if (tok == "redo") {
    DoRedo(st, log);
    return true;
  }

  if (tok == "copyclip") {
    CopySelectionToClipboard(st, log);
    return true;
  }

  if (tok == "pasteblock") {
    const std::vector<std::string> f = SplitCommaRest(args);
    double dx = 0.0;
    double dy = 0.0;
    if (!f.empty() && (f.size() != 2 || !TryParseF(f[0], dx) || !TryParseF(f[1], dy))) {
      log.push_back("PASTEBLOCK — offsets must be numbers.");
      return true;
    }
    // Issue #805: Paste Special's menu runs this command from the ribbon, so it takes the same guards as
    // PASTE and PASTEORIG. A stale layout index refuses (as Cut does), and a coordinate-system mismatch refuses
    // before any change. A paper layout receives the references on its sheet, as PASTEORIG does.
    PaperLayout* paperTarget = ActivePaperGeometryTarget(st);
    if (paperTarget == nullptr && st.activeSpaceIndex != kModelSpaceIndex && !InFloatingModelSpace(st)) {
      log.push_back("PASTEBLOCK — the active layout is not available. Switch to model space first.");
      return true;
    }
    if (st.clipboard.content.cadBlockRefs.empty()) {
      log.push_back("PASTEBLOCK — clipboard has no block references.");
      return true;
    }
    const PasteCheck pc = CheckClipboardPaste(st);
    if (pc.verdict != PasteCheck::Verdict::Ok) {
      // This command has no warning dialog, so it cannot offer "Paste anyway" or Convert. The message says so.
      log.push_back(std::string("PASTEBLOCK — not pasted (") + (pc.verdict == PasteCheck::Verdict::Block ? "blocked" : "needs a check") +
                    "): " + pc.text +
                    " Paste (Ctrl+V) shows the warning, but it pastes the whole clipboard, not only block references.");
      return true;
    }
    auto defs = st.clipboard.content.blockDefs;
    auto refs = st.clipboard.content.cadBlockRefs;
    if (const std::string* missing = CadBlockPreparePaste(st.drawing.blockDefs, defs, refs)) {
      log.push_back("PASTEBLOCK — missing clipboard definition \"" + *missing + "\".");
      return true;
    }
    PushUndoSnapshot(st, "Pasteblock");
    AddClipboardLayers(st);
    for (CadBlockDefinition& def : defs)
      st.drawing.blockDefs.push_back(std::move(def));
    for (size_t i = 0; i < refs.size(); ++i) {
      CadBlockRef& r = refs[i];
      CadBlockTranslate(&r, dx, dy, 0.0);
      // REQ-076: a paste gets new entity ids, so the copied source's id is cleared on both sheet and model.
      EntityAttributes a = i < st.clipboard.content.cadBlockRefAttrs.size() ? st.clipboard.content.cadBlockRefAttrs[i]
                           : paperTarget != nullptr              ? EntityAttributes{}
                                                                 : NewBlockAttr(st);
      a.id = 0;
      if (paperTarget != nullptr) {
        paperTarget->paperBlockRefs.push_back(std::move(r));
        paperTarget->paperBlockRefAttrs.push_back(std::move(a));
        continue;
      }
      st.drawing.cadBlockRefs.push_back(std::move(r));
      st.drawing.cadBlockRefAttrs.push_back(std::move(a));
    }
    if (paperTarget == nullptr)
      EnsureEntityIds(st);
    BumpCadGpuCache(st);
    log.push_back("PASTEBLOCK — " + std::to_string(st.clipboard.content.cadBlockRefs.size()) + " reference(s).");
    return true;
  }

  if (tok == "blockmodel") {
    st.activeSpaceIndex = kModelSpaceIndex;
    log.push_back("BLOCKMODEL — model space.");
    return true;
  }
  if (tok == "blockpaper") {
    if (st.drawing.paperLayouts.empty())
      AddPaperLayout(st);
    if (st.drawing.paperLayouts.empty()) {
      log.push_back("BLOCKPAPER — no layouts.");
      return true;
    }
    st.activeSpaceIndex = 0;
    log.push_back("BLOCKPAPER — " + st.drawing.paperLayouts[0].name);
    return true;
  }

  return false;
}

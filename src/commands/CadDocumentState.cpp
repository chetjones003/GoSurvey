// Document snapshot, undo/redo, entity IDs, draft-tool reset, and shared command-state helpers.
// Extracted from CadCommands.cpp as part of ADR-0012 / Issue #1578.

#include "CadCommands.hpp"
#include "CadCommandsInternal.hpp"
#include "engine/StepEngine.hpp"
#include "TextStyle.hpp"
#include <GoSurvey/Core/StringUtil.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

void FillEmptyDrawingContentTables(DrawingContent& c) {
  if (c.textStyles.empty())
    c.textStyles = TextStyles::DefaultTextStyles();
  if (c.alignmentStyles.empty())
    c.alignmentStyles = AlignmentStyles::DefaultAlignmentStyles();
  if (c.tableStyles.empty())
    c.tableStyles = CadTableBuiltinStyles();
  if (c.surveyPointStyles.empty())
    c.surveyPointStyles = DefaultSurveyPointStyles();
  if (c.surveyPointLabelStyles.empty())
    c.surveyPointLabelStyles = DefaultSurveyPointLabelStyles();
  if (c.alignmentLabelSets.empty())
    c.alignmentLabelSets = AlignmentLabelSets::DefaultAlignmentLabelSets();
  if (c.alignmentLabelStyles.empty())
    c.alignmentLabelStyles = AlignmentLabelStyles::DefaultAlignmentLabelStyles();
  if (c.dimensionStyles.empty())
    c.dimensionStyles = DimensionStyles::DefaultStyles();
  if (c.multileaderStyles.empty())
    c.multileaderStyles = MultileaderStyles::DefaultStyles();
  const bool layerExists = std::any_of(c.drawingLayerTable.begin(), c.drawingLayerTable.end(),
                                       [&](const CadLayerRow& row) { return row.name == c.currentLayer; });
  if (!layerExists)
    c.currentLayer = "0";
  if (AlignmentStyles::Find(c.alignmentStyles, c.alignmentStyleCurrent) == nullptr)
    c.alignmentStyleCurrent = AlignmentStyles::kStandardName;
  if (TextStyles::Find(c.textStyles, c.activeTextStyleName) == nullptr) {
    c.activeTextStyleName = TextStyles::kStandardName;
    if (const TextStyle* s = TextStyles::Find(c.textStyles, c.activeTextStyleName))
      c.defaultPlottedTextHeightInches = std::max(s->heightInches, 1.0e-6);
  }
}

DrawingGeometrySnapshot CaptureGeometrySnapshot(const AppCommandState& st, const std::string& description) {
  DrawingGeometrySnapshot snap;
  snap.content = static_cast<const DrawingContent&>(st.drawing);
  for (auto& att : snap.content.pdfAttachments)
    att.glTexId = 0;
  snap.sectionPlaneFrameValid = st.viewportSectionClipFrameValid;
  if (st.viewportSectionClipFrameValid) {
    snap.sectionPlaneActive = st.viewportSectionClip;
    snap.sectionPlaneFrame = st.viewportSectionClipFrame;
    snap.sectionPlaneOffset = st.viewportSectionClipOffset;
    snap.sectionPlaneFlip = st.viewportSectionClipFlip;
    snap.sectionPlaneExtent = st.viewportSectionClipExtent;
  }
  snap.description = description;
  return snap;
}

void RestoreGeometrySnapshot(AppCommandState& st, const DrawingGeometrySnapshot& snap) {
  const bool layoutCountChanged = st.drawing.paperLayouts.size() != snap.content.paperLayouts.size();
  if (layoutCountChanged && st.floatingViewportIndex >= 0) {
    std::vector<std::string> ignored;
    ExitFloatingModelSpace(st, ignored);
  }
  const double previousPlotScale = st.drawing.modelUnitsPerPlottedInch;
  st.drawing = snap.content;
  FillEmptyDrawingContentTables(st.drawing);
  st.pipeRunWorldSolidsSig = 0;
  st.mleaderStyleDraft = st.drawing.activeMultileaderStyle;
  st.selectedPaperEntities.clear();
  if (layoutCountChanged) {
    ClearViewportSelection(st);
    if (st.activeSpaceIndex >= static_cast<int>(st.drawing.paperLayouts.size()))
      st.activeSpaceIndex = kModelSpaceIndex;
    st.lastPaperLayoutIndex =
        std::clamp(st.lastPaperLayoutIndex, 0, std::max(0, static_cast<int>(st.drawing.paperLayouts.size()) - 1));
  }
  if (snap.sectionPlaneFrameValid) {
    st.viewportSectionClip = snap.sectionPlaneActive;
    st.viewportSectionClipFrameValid = true;
    st.viewportSectionClipFrame = snap.sectionPlaneFrame;
    st.viewportSectionClipOffset = snap.sectionPlaneOffset;
    st.viewportSectionClipFlip = snap.sectionPlaneFlip;
    st.viewportSectionClipExtent = snap.sectionPlaneExtent;
  } else if (st.viewportSectionClipFrameValid) {
    st.viewportSectionClip = false;
    st.viewportSectionClipFrameValid = false;
    st.viewportSectionClipFrame = ucs::Ucs{};
    st.viewportSectionClipOffset = 0.0;
    st.viewportSectionClipFlip = false;
    st.viewportSectionClipExtent = SectionPlaneExtent{};
  }
  st.sectionPlaneSelected = false;
  st.sectionPlaneGripDrag = static_cast<int>(SectionPlaneGrip::None);
  st.sectionPlaneGripHover = static_cast<int>(SectionPlaneGrip::None);
  if (st.drawing.modelUnitsPerPlottedInch != previousPlotScale)
    SetDrawingPlotScale(st, st.drawing.modelUnitsPerPlottedInch);
}

const EntityKind kEntityKindsInSweepOrder[] = {
    EntityKind::Line,           EntityKind::Circle,         EntityKind::Arc,       EntityKind::Ellipse,
    EntityKind::Polyline,       EntityKind::Annotation,     EntityKind::FilledRegion, EntityKind::Mesh,
    EntityKind::FeatureLine,    EntityKind::Surface,        EntityKind::Table,     EntityKind::BlockRef,
    EntityKind::Solid,          EntityKind::PointCloud,     EntityKind::PositionMarker,
    EntityKind::Multileader,    EntityKind::Spline,         EntityKind::Point,
    EntityKind::PipeRun};

template <typename StateT>
auto* AttrsForKind(StateT& st, EntityKind k) {
  switch (k) {
  case EntityKind::Line:           return &st.drawing.userLineAttrs;
  case EntityKind::Circle:         return &st.drawing.userCircleAttrs;
  case EntityKind::Arc:            return &st.drawing.userArcAttrs;
  case EntityKind::Ellipse:        return &st.drawing.userEllAttrs;
  case EntityKind::Polyline:       return &st.drawing.userPolylineAttrs;
  case EntityKind::Annotation:     return &st.drawing.cadAnnotationAttrs;
  case EntityKind::FilledRegion:   return &st.drawing.cadFilledRegionAttrs;
  case EntityKind::Mesh:           return &st.drawing.cadMeshAttrs;
  case EntityKind::FeatureLine:    return &st.drawing.featureLineAttrs;
  case EntityKind::Surface:        return &st.drawing.cadSurfaceAttrs;
  case EntityKind::Table:          return &st.drawing.cadTableAttrs;
  case EntityKind::BlockRef:       return &st.drawing.cadBlockRefAttrs;
  case EntityKind::Solid:          return &st.drawing.cadSolidAttrs;
  case EntityKind::PointCloud:     return &st.drawing.cadPointCloudAttrs;
  case EntityKind::PositionMarker: return &st.drawing.cadPositionMarkerAttrs;
  case EntityKind::Multileader:    return &st.drawing.cadMultileaderAttrs;
  case EntityKind::Spline:         return &st.drawing.cadSplineAttrs;
  case EntityKind::Point:          return &st.drawing.cadPointAttrs;
  case EntityKind::PipeRun:        return &st.drawing.cadPipeRunAttrs;
  }
  return &st.drawing.userLineAttrs;
}

void RenameBlockNameInList(std::vector<std::string>& names, std::string_view oldName, const std::string& newName) {
  bool replaced = false;
  for (std::string& entry : names) {
    if (CadBlockEqCi(entry, oldName)) {
      entry = newName;
      replaced = true;
    }
  }
  if (!replaced)
    return;
  std::vector<std::string> deduped;
  deduped.reserve(names.size());
  for (std::string& entry : names) {
    const bool seen = std::any_of(deduped.begin(), deduped.end(),
                                  [&](const std::string& existing) { return CadBlockEqCi(existing, entry); });
    if (!seen)
      deduped.push_back(std::move(entry));
  }
  names = std::move(deduped);
}

} // namespace

static std::uint32_t TabUid(const AppCommandState& cmd, int idx) {
  return idx > 0 && static_cast<size_t>(idx) < cmd.drawingTabs.size() ? cmd.drawingTabs[static_cast<size_t>(idx)].uid : 0u;
}

/// Surfaces are known by ids that start over in every drawing, so what was measured in one is not shown in another. The
/// surfaces compared and the results kept come back with their drawing.
static void RestoreSurfaceResults(AppCommandState& cmd, int idx) {
  cmd.volumeDashboard = {};
  if (const auto parked = cmd.parkedVolumeDashboards.find(TabUid(cmd, idx)); parked != cmd.parkedVolumeDashboards.end())
    static_cast<AppCommandState::VolumeComparison&>(cmd.volumeDashboard) = parked->second;
  cmd.hasLastVolumeResult = false;
  cmd.lastVolumeReportText.clear();
  cmd.quickProfile = {};
}

void SaveDocumentToSnapshot(AppCommandState& cmd, int idx) {
  if (idx < 0 || static_cast<size_t>(idx) >= cmd.documents.size()) return;
  DrawingDocument& doc = cmd.documents[static_cast<size_t>(idx)];
  doc.currentViewportZoomScaleIndex = cmd.currentViewportZoomScaleIndex;
  doc.currentAnnotationScaleIndex = cmd.currentAnnotationScaleIndex;
  doc.viewportPanX = cmd.viewportPanX;
  doc.viewportPanY = cmd.viewportPanY;
  doc.viewportZoom = cmd.viewportZoom;
  doc.viewportPanZ = cmd.viewportPanZ;
  // Inside a layout viewport the live direction is that viewport's; the model's own is parked.
  const bool floating = InFloatingModelSpace(cmd);
  doc.viewportAzimuthDeg = floating ? cmd.floatingStashAzimuthDeg : cmd.viewportAzimuthDeg;
  doc.viewportElevationDeg = floating ? cmd.floatingStashElevationDeg : cmd.viewportElevationDeg;
  doc.viewportRollDeg = floating ? cmd.floatingStashRollDeg : cmd.viewportRollDeg;
  doc.viewportProjection = floating ? cmd.floatingStashProjection : cmd.viewportProjection;
  doc.viewportFovDeg = floating ? cmd.floatingStashFovDeg : cmd.viewportFovDeg;
  doc.viewportSectionClip = cmd.viewportSectionClip;
  doc.viewportSectionClipOffset = cmd.viewportSectionClipOffset;
  doc.viewportSectionClipFlip = cmd.viewportSectionClipFlip;
  doc.viewportSectionClipFrameValid = cmd.viewportSectionClipFrameValid;
  doc.viewportSectionClipFrame = cmd.viewportSectionClipFrame;
  doc.viewportSectionClipExtent = cmd.viewportSectionClipExtent;
  doc.activeUcs = CadDrawingScopedUcs(cmd);
  doc.ucsPrevious = cmd.ucsPrevious;
  doc.viewPrevious = cmd.viewPrevious;
  doc.activeViewName = cmd.activeViewName;
  doc.pointCloudSlice = cmd.pointCloudDisplay.slice;
  doc.pointCloudComparison = cmd.pointCloudComparison;
  doc.pointCloudClashes = cmd.pointCloudClashes;
  doc.pointCloudUcsBeforeSlice = cmd.pointCloudUcsBeforeSlice;
  doc.ucsFollow = cmd.ucsFollow;
  doc.content = static_cast<const DrawingContent&>(cmd.drawing);
  doc.dwgImportedLights = cmd.dwgImportedLights;
  doc.dwgImportedSun = cmd.dwgImportedSun;
  doc.dwgImportedSunPresent = cmd.dwgImportedSunPresent;
  doc.dwgImportedLightList = cmd.dwgImportedLightList;
  doc.dwgImportedLightListPresent = cmd.dwgImportedLightListPresent;
  doc.dwgImportedLightListDictKey = cmd.dwgImportedLightListDictKey;
  doc.blockRecent = cmd.blockRecent;
  doc.blockFavorites = cmd.blockFavorites;
  doc.nextEntityId = cmd.nextEntityId;
  doc.selectedSurveyPointIndices = cmd.selectedSurveyPointIndices;
  doc.selection = cmd.selection;
  doc.hiddenEntityIds = cmd.hiddenEntityIds;
  if (cmd.floatingUcsSwapActive && cmd.floatingViewportLayout >= 0 &&
      static_cast<size_t>(cmd.floatingViewportLayout) < doc.content.paperLayouts.size()) {
    PaperLayout& dl = doc.content.paperLayouts[static_cast<size_t>(cmd.floatingViewportLayout)];
    if (cmd.floatingViewportIndex >= 0 &&
        static_cast<size_t>(cmd.floatingViewportIndex) < dl.viewports.size())
      dl.viewports[static_cast<size_t>(cmd.floatingViewportIndex)].activeUcs = cmd.activeUcs;
  }
  doc.activeSpaceIndex = cmd.activeSpaceIndex;
  doc.cadGpuRevision = cmd.cadGpuRevision;
  doc.savedRevision = cmd.activeDocSavedRevision;
  doc.filePath = cmd.activeDocFilePath;
  cmd.parkedVolumeDashboards[TabUid(cmd, idx)] = cmd.volumeDashboard;
}

void RestoreDocumentFromSnapshot(AppCommandState& cmd, int idx) {
  if (idx < 0 || static_cast<size_t>(idx) >= cmd.documents.size()) return;
  RestoreSurfaceResults(cmd, idx);
  CancelScanJobs(cmd);
  const DrawingDocument& doc = cmd.documents[static_cast<size_t>(idx)];
  cmd.currentViewportZoomScaleIndex = doc.currentViewportZoomScaleIndex;
  cmd.currentAnnotationScaleIndex = doc.currentAnnotationScaleIndex;
  cmd.viewportPanX = doc.viewportPanX;
  cmd.viewportPanY = doc.viewportPanY;
  cmd.viewportZoom = doc.viewportZoom;
  cmd.viewportPanZ = doc.viewportPanZ;
  cmd.viewportAzimuthDeg = doc.viewportAzimuthDeg;
  cmd.viewportElevationDeg = doc.viewportElevationDeg;
  cmd.viewportRollDeg = doc.viewportRollDeg;
  cmd.viewportProjection = doc.viewportProjection;
  cmd.viewportFovDeg = doc.viewportFovDeg;
  cmd.viewportSectionClip = doc.viewportSectionClip;
  cmd.viewportSectionClipOffset = doc.viewportSectionClipOffset;
  cmd.viewportSectionClipFlip = doc.viewportSectionClipFlip;
  cmd.viewportSectionClipFrameValid = doc.viewportSectionClipFrameValid;
  cmd.viewportSectionClipFrame = doc.viewportSectionClipFrame;
  cmd.viewportSectionClipExtent = doc.viewportSectionClipExtent;
  cmd.viewAnimActive = false;
  cmd.activeUcs = doc.activeUcs;
  cmd.ucsPrevious = doc.ucsPrevious;
  cmd.viewPrevious = doc.viewPrevious;
  ++cmd.viewHistoryMutationSerial;
  cmd.activeViewName = doc.activeViewName;
  cmd.pointCloudDisplay.slice = doc.pointCloudSlice;
  cmd.pointCloudUcsBeforeSlice = doc.pointCloudUcsBeforeSlice;
  cmd.ucsFollow = doc.ucsFollow;
  cmd.drawing = doc.content;
  FillEmptyDrawingContentTables(cmd.drawing);
  ResumePointCloudCompare(cmd, doc.pointCloudComparison, doc.pointCloudClashes);
  cmd.dwgImportedLights = doc.dwgImportedLights;
  cmd.dwgImportedSun = doc.dwgImportedSun;
  cmd.dwgImportedSunPresent = doc.dwgImportedSunPresent;
  cmd.dwgImportedLightList = doc.dwgImportedLightList;
  cmd.dwgImportedLightListPresent = doc.dwgImportedLightListPresent;
  cmd.dwgImportedLightListDictKey = doc.dwgImportedLightListDictKey;
  cmd.blockRecent = doc.blockRecent;
  cmd.blockFavorites = doc.blockFavorites;
  cmd.nextEntityId = doc.nextEntityId;
  cmd.entityIdSweepRevision = kEntityIdSweepNever;
  cmd.offsetPickTolGeomRevision = kEntityIdSweepNever;
  cmd.pipeRunWorldSolids.clear();
  cmd.pipeRunWorldSolidAttrs.clear();
  cmd.pipeRunWorldSolidOwnerIndex.clear();
  cmd.pipeRunWorldSolidsSig = 0;
  cmd.selectedSurveyPointIndices = doc.selectedSurveyPointIndices;
  cmd.mleaderStyleDraft = cmd.drawing.activeMultileaderStyle;
  cmd.selection = doc.selection;
  cmd.hiddenEntityIds = doc.hiddenEntityIds;
  cmd.activeSpaceIndex = doc.activeSpaceIndex;
  cmd.lastPaperLayoutIndex = doc.activeSpaceIndex >= 0 ? doc.activeSpaceIndex : 0;
  cmd.selectedViewports.clear();
  cmd.selectedViewportIndex = -1;
  cmd.selectedViewportLayout = -1;
  cmd.paperGripCorner = -2;
  cmd.paperMovePhase = 0;
  cmd.paperScalePhase = 0;
  cmd.paperSelBoxActive = false;
  cmd.floatingViewportLayout = -1;
  cmd.floatingViewportIndex = -1;
  cmd.floatingUcsSwapActive = false;
  cmd.modelViewSaved = false;
  cmd.cadGpuRevision = doc.cadGpuRevision;
  cmd.activeDocSavedRevision = doc.savedRevision;
  cmd.activeDocFilePath = doc.filePath;
  stepengine::ResetActiveSession(cmd);
  cmd.active = AppCommandState::Kind::None;
  MigrateLegacyAnnotationTables(cmd);
}

DrawingGeometrySnapshot CadCaptureGeometrySnapshot(const AppCommandState& st, const std::string& description) {
  return CaptureGeometrySnapshot(st, description);
}

void CadRestoreGeometrySnapshot(AppCommandState& st, const DrawingGeometrySnapshot& snap) {
  RestoreGeometrySnapshot(st, snap);
}

void CadRenameBlockSessionFields(AppCommandState& st, std::string_view oldName, const std::string& newName) {
  if (const auto it = st.mleaderStyleDraft.props.find("blockName");
      it != st.mleaderStyleDraft.props.end() && !it->second.empty() && CadBlockEqCi(it->second, oldName))
    it->second = newName;
  RenameBlockNameInList(st.blockRecent, oldName, newName);
  RenameBlockNameInList(st.blockFavorites, oldName, newName);
  RenameBlockNameInList(st.pipeFittingThumbStale, oldName, newName);
  if (CadBlockEqCi(st.insertBlockName, oldName))
    std::snprintf(st.insertBlockName, sizeof(st.insertBlockName), "%s", newName.c_str());
  if (CadBlockEqCi(st.blockEditPickerName, oldName))
    std::snprintf(st.blockEditPickerName, sizeof(st.blockEditPickerName), "%s", newName.c_str());
  if (CadBlockEqCi(st.wblockName, oldName))
    std::snprintf(st.wblockName, sizeof(st.wblockName), "%s", newName.c_str());
}

std::size_t CadActiveUndoStackSize(const AppCommandState& st) {
  const int idx = st.activeDrawingIdx;
  if (idx < 0 || static_cast<std::size_t>(idx) >= st.documents.size())
    return 0;
  return st.documents[static_cast<std::size_t>(idx)].undoStack.size();
}

void CadTruncateActiveUndoStack(AppCommandState& st, std::size_t n) {
  const int idx = st.activeDrawingIdx;
  if (idx < 0 || static_cast<std::size_t>(idx) >= st.documents.size())
    return;
  auto& doc = st.documents[static_cast<std::size_t>(idx)];
  if (n < doc.undoStack.size())
    doc.undoStack.resize(n);
  doc.redoStack.clear();
}

void EnsureEntityIds(AppCommandState& st) {
  for (const CadRasterImage& image : st.drawing.cadRasterImages)
    if (image.id >= st.nextEntityId && image.id != std::numeric_limits<std::uint64_t>::max())
      st.nextEntityId = image.id + 1;
  if (st.entityIdSweepRevision == st.cadGpuRevision)
    return;
  st.entityIdSweepRevision = st.cadGpuRevision;

  std::vector<std::vector<EntityAttributes>*> arrays;
  arrays.reserve(std::size(kEntityKindsInSweepOrder));
  for (EntityKind k : kEntityKindsInSweepOrder)
    arrays.push_back(AttrsForKind(st, k));
  st.nextEntityId = AssignMissingEntityIds(arrays, st.nextEntityId);
}

std::uint64_t AllocEntityId(AppCommandState& st) { return st.nextEntityId++; }

EntityRef FindEntityById(const AppCommandState& st, std::uint64_t id) {
  for (EntityKind k : kEntityKindsInSweepOrder) {
    const int ix = FindEntityIndexById(*AttrsForKind(st, k), id);
    if (ix >= 0)
      return {k, ix};
  }
  return {};
}

void PushUndoSnapshot(AppCommandState& st, const std::string& description) {
  const int idx = st.activeDrawingIdx;
  if (idx < 0 || static_cast<size_t>(idx) >= st.documents.size())
    return;
  EnsureEntityIds(st);
  auto& doc = st.documents[static_cast<size_t>(idx)];
  doc.undoStack.push_back(CaptureGeometrySnapshot(st, description));
  doc.redoStack.clear();
  if (st.undoHistoryMaxSize > 0) {
    while (static_cast<int>(doc.undoStack.size()) > st.undoHistoryMaxSize)
      doc.undoStack.erase(doc.undoStack.begin());
  }
}

bool CanUndo(const AppCommandState& st) {
  const int idx = st.activeDrawingIdx;
  if (idx < 0 || static_cast<size_t>(idx) >= st.documents.size())
    return false;
  return !st.documents[static_cast<size_t>(idx)].undoStack.empty();
}

bool CanRedo(const AppCommandState& st) {
  const int idx = st.activeDrawingIdx;
  if (idx < 0 || static_cast<size_t>(idx) >= st.documents.size())
    return false;
  return !st.documents[static_cast<size_t>(idx)].redoStack.empty();
}

bool DoUndo(AppCommandState& st, std::vector<std::string>& log) {
  const int idx = st.activeDrawingIdx;
  if (idx < 0 || static_cast<size_t>(idx) >= st.documents.size())
    return false;
  auto& doc = st.documents[static_cast<size_t>(idx)];
  if (doc.undoStack.empty()) {
    log.push_back("Nothing to undo.");
    return false;
  }
  DrawingGeometrySnapshot current = CaptureGeometrySnapshot(st, "");
  const std::vector<GoSurvey::Survey::f2f::FieldCodeAlias> aliasesBefore =
      st.drawing.fieldToFinish.library.aliases;
  const DrawingGeometrySnapshot& frame = doc.undoStack.back();
  const std::string desc = frame.description;
  RestoreGeometrySnapshot(st, frame);
  if (st.drawing.fieldToFinish.library.aliases != aliasesBefore) {
    if (!st.pendingF2fAliasSync) {
      st.pendingF2fAliasesBefore = aliasesBefore;
      st.pendingF2fAliasSync = true;
    }
  }
  for (auto it = frame.blockSessionRenames.rbegin(); it != frame.blockSessionRenames.rend(); ++it) {
    CadRenameBlockSessionFields(st, it->toName, it->fromName);
    current.blockSessionRenames.push_back({it->toName, it->fromName});
  }
  doc.redoStack.push_back(std::move(current));
  doc.undoStack.pop_back();
  BumpCadGpuCache(st);
  stepengine::ResetActiveSession(st);
  st.active = AppCommandState::Kind::None;
  st.selection.clear();
  st.selectedSurveyPointIndices.clear();
  log.push_back("UNDO" + (desc.empty() ? "." : ": " + desc));
  WriteUndoHistoryLogLine("UNDO: " + desc);
  return true;
}

bool DoRedo(AppCommandState& st, std::vector<std::string>& log) {
  const int idx = st.activeDrawingIdx;
  if (idx < 0 || static_cast<size_t>(idx) >= st.documents.size())
    return false;
  auto& doc = st.documents[static_cast<size_t>(idx)];
  if (doc.redoStack.empty()) {
    log.push_back("Nothing to redo.");
    return false;
  }
  DrawingGeometrySnapshot current = CaptureGeometrySnapshot(st, "");
  const std::vector<GoSurvey::Survey::f2f::FieldCodeAlias> aliasesBefore =
      st.drawing.fieldToFinish.library.aliases;
  const DrawingGeometrySnapshot& frame = doc.redoStack.back();
  const std::string desc = frame.description;
  RestoreGeometrySnapshot(st, frame);
  if (st.drawing.fieldToFinish.library.aliases != aliasesBefore) {
    if (!st.pendingF2fAliasSync) {
      st.pendingF2fAliasesBefore = aliasesBefore;
      st.pendingF2fAliasSync = true;
    }
  }
  for (auto it = frame.blockSessionRenames.rbegin(); it != frame.blockSessionRenames.rend(); ++it) {
    CadRenameBlockSessionFields(st, it->toName, it->fromName);
    current.blockSessionRenames.push_back({it->toName, it->fromName});
  }
  doc.undoStack.push_back(std::move(current));
  doc.redoStack.pop_back();
  BumpCadGpuCache(st);
  stepengine::ResetActiveSession(st);
  st.active = AppCommandState::Kind::None;
  st.selection.clear();
  st.selectedSurveyPointIndices.clear();
  log.push_back("REDO" + (desc.empty() ? "." : ": " + desc));
  WriteUndoHistoryLogLine("REDO: " + desc);
  return true;
}

void ResetAllCadDraftTools(AppCommandState& st) {
  stepengine::ResetActiveSession(st);
  st.sectionPlaneGripDrag = static_cast<int>(SectionPlaneGrip::None);
  st.sectionPlaneGripHover = static_cast<int>(SectionPlaneGrip::None);
  st.resolvedPointZValid = false;
  st.resolvedPointZ = 0.0;
  st.resolvedPointZTyped = false;
  st.polylineTypedZValid = false;
  st.polylineTypedZRelative = false;
  st.polylineTypedZ = 0.0;
  CloseMtextRichEditorUi(st);
  ClearDimGripInteraction(st);
  AbortMtextGripInteraction(st);
  st.blockCreateDialogOpen = false;
  st.blockCreateAwaitingBasePoint = false;
  st.wblockDialogOpen = false;
}

EntityAttributes MakeNewEntityAttrs(const AppCommandState& st) {
  EntityAttributes a;
  a.layer = st.drawing.currentLayer.empty() ? std::string("0") : st.drawing.currentLayer;
  a.color = st.drawing.currentColor.empty() ? std::string("ByLayer") : st.drawing.currentColor;
  a.linetype = "ByLayer";
  a.lineweightMm = -1.f;
  a.transparency = -1.f;
  return a;
}

/// True when nothing but a foot, degree or percent sign is left after a number. Anything else means the number was cut
/// short (5'6" is not 5, and 30,40 is a point), so the caller must refuse the text.
static bool OnlyAUnitIsLeft(std::istringstream& iss) {
  std::string rest;
  iss.clear();
  iss >> rest;
  const std::string unit = StringUtil::toLowerAsciiCopy(rest);
  iss.clear();
  std::string more;
  return (unit.empty() || unit == "'" || unit == "ft" || unit == "%" || unit == "\xC2\xB0") && !(iss >> more);
}

bool ParseTwoDoubles(std::string s, double* x, double* y, int insUnits, bool usSurveyFoot) {
  if (!x || !y)
    return false;
  const std::string trimmed = StringUtil::trimCopy(s);
  if (trimmed.empty())
    return false;
  if (trimmed.find(',') != std::string::npos) {
    const std::size_t c1 = trimmed.find(',');
    const std::size_t c2 = trimmed.find(',', c1 + 1);
    if (c2 != std::string::npos && trimmed.find(',', c2 + 1) != std::string::npos)
      return false;
    const std::string p0 = trimmed.substr(0, c1);
    const std::string p1 = c2 == std::string::npos ? trimmed.substr(c1 + 1) : trimmed.substr(c1 + 1, c2 - c1 - 1);
    double vx = 0.0;
    double vy = 0.0;
    if (!GoSurvey::Core::ParseLinearMeasurement(p0, &vx, insUnits, usSurveyFoot) ||
        !GoSurvey::Core::ParseLinearMeasurement(p1, &vy, insUnits, usSurveyFoot))
      return false;
    if (c2 != std::string::npos) {
      double vz = 0.0;
      if (!GoSurvey::Core::ParseLinearMeasurement(trimmed.substr(c2 + 1), &vz, insUnits, usSurveyFoot))
        return false;
    }
    *x = vx;
    *y = vy;
    return true;
  }

  // Without a comma, a single linear measurement containing internal spaces (such as `5' 8"`,
  // `5' 8 1/2"`, or `8 1/2`) is one distance, not a space-separated 2D coordinate pair.
  double singleVal = 0.0;
  if (GoSurvey::Core::ParseLinearMeasurement(trimmed, &singleVal, insUnits, usSurveyFoot))
    return false;

  std::istringstream iss(trimmed);
  std::vector<std::string> tokens;
  std::string tok;
  while (iss >> tok) {
    tokens.push_back(tok);
    if (tokens.size() > 3)
      return false;
  }
  if (tokens.size() < 2)
    return false;
  double vx = 0.0;
  double vy = 0.0;
  if (!GoSurvey::Core::ParseLinearMeasurement(tokens[0], &vx, insUnits, usSurveyFoot) ||
      !GoSurvey::Core::ParseLinearMeasurement(tokens[1], &vy, insUnits, usSurveyFoot))
    return false;
  if (tokens.size() == 3) {
    double vz = 0.0;
    const std::string low = StringUtil::toLowerAsciiCopy(tokens[2]);
    const bool isUnit = (low == "'" || low == "ft" || low == "%" || low == "\xC2\xB0");
    if (!isUnit && !GoSurvey::Core::ParseLinearMeasurement(tokens[2], &vz, insUnits, usSurveyFoot))
      return false;
  }
  *x = vx;
  *y = vy;
  return true;
}

/// The whole of \p s as one number (decimal, fraction, or feet-and-inches; plus bare `%` / `°`).
bool ParseOneFloat(const std::string& s, double* v, int insUnits, bool usSurveyFoot) {
  if (!v)
    return false;
  double parsed = 0.0;
  if (GoSurvey::Core::ParseLinearMeasurement(s, &parsed, insUnits, usSurveyFoot)) {
    if (!(std::fabs(parsed) <= std::numeric_limits<float>::max()))
      return false;
    *v = parsed;
    return true;
  }
  std::istringstream iss(StringUtil::trimCopy(s));
  // Refuses a number no viewport buffer can hold, as reading it into a float used to.
  return static_cast<bool>(iss >> *v) && std::fabs(*v) <= std::numeric_limits<float>::max() && OnlyAUnitIsLeft(iss);
}

bool ActiveProjectPointsReadOnly(const AppCommandState& st) {
  const int tab = st.activeDrawingIdx;
  if (tab <= 0 || tab >= static_cast<int>(st.drawingTabs.size())) return false;
  const auto& drawing = st.drawingTabs[static_cast<size_t>(tab)];
  if (drawing.projectUid == 0 ||
      drawing.pointsMode == AppCommandState::DrawingTab::PointsMode::Detached)
    return false;
  for (const auto& project : st.openProjects)
    if (project.uid == drawing.projectUid) return project.readOnly;
  return false;
}

void StartTraverseEditorCommand(AppCommandState& st, std::vector<std::string>& log) {
  st.showTraverseEditorWindow = true;
  log.push_back("LSAEDITOR — LSA Editor opened.");
}

void StartOptionsCommand(AppCommandState& st, std::vector<std::string>& log) {
  st.showSettingsWindow = true;
  log.push_back("OPTIONS — settings dialog opened.");
}

void ClearCadGeometry(AppCommandState& st) {
  st.drawing.clearCadGeometry();
  st.activeUcs = ucs::Ucs{};
  st.pointCloudDisplay.slice = {};
  EndPointCloudCompare(st);
  st.ucsPrevious.clear();
  st.viewPrevious.clear();
  ++st.viewHistoryMutationSerial;
  st.ucsFollow = false;
  st.activeViewName.clear();
  st.nextEntityId = 1;
  st.entityIdSweepRevision = kEntityIdSweepNever;
  st.offsetPickTolGeomRevision = kEntityIdSweepNever;
  st.currentAnnotationScaleIndex = -1;
  st.currentViewportZoomScaleIndex = -1;
  st.dwgImportedLights.clear();
  st.dwgImportedSunPresent = false;
  st.dwgImportedLightList = {};
  st.dwgImportedLightListPresent = false;
  st.dwgImportedLightListDictKey.clear();
  st.solidDisplayCache.clear();
  st.solidDisplayIndex.clear();
  st.solidDisplayGeometry.solids.clear();
  st.surfaceDisplayCache.clear();
  st.surfaceWatershedCache.clear();
  st.surfaceDisplayGeometry.lines.clear();
  st.surfaceDisplayGeometry.bandTriangles.clear();
  st.waterDropPreviewLines.clear();
  st.surfaceRebuildAsync.clear();
  st.blockRefWorldSolids.clear();
  st.blockRefWorldSolidAttrs.clear();
  st.blockRefWorldSolidCache.clear();
  st.blockRefDefSolidsHeld.clear();
  st.blockRefWorldSolidsSig = 0;
  st.pipeRunWorldSolids.clear();
  st.pipeRunWorldSolidAttrs.clear();
  st.pipeRunWorldSolidOwnerIndex.clear();
  st.pipeRunWorldSolidsSig = 0;
  st.blockEditorName.clear();
  st.blockEditorSnapshot = CadBlockDefinition{};
  st.blockEditorDirty = false;
  st.blockEditCloseAsked = false;
  st.importedDxfAttrDefs.clear();
  ClearPendingOneShotObjectSnap(st);
  ClearCadSelection(st);
  st.hiddenEntityIds.clear();
  BumpCadGpuCache(st);
}

void ClearPendingOneShotObjectSnap(AppCommandState& st) {
  st.objectSnapKindOverrideValid = false;
}

void ResetCadToolStateToIdle(AppCommandState& st) {
  CancelTableCellEditor(st);
  ClearPendingOneShotObjectSnap(st);
  st.active = AppCommandState::Kind::None;
  ResetSegmentAngleLock(st);
  ResetAllCadDraftTools(st);
  st.selBoxWaitingSecond = false;
  st.copySurveyDupModalOpen = false;
  st.copySurveyDupModalOpenRequested = false;
  AbortMtextGripInteraction(st);
}

void ClearSelection(AppCommandState& st) {
  ClearCadSelection(st);
  st.selectedSurveyPointIndices.clear();
}

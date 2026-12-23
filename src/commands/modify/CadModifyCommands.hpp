void StartMoveCommand(AppCommandState& st, std::vector<std::string>& log);
void StartCopyCommand(AppCommandState& st, std::vector<std::string>& log);
void StartRotateCommand(AppCommandState& st, std::vector<std::string>& log);
void StartScaleCommand(AppCommandState& st, std::vector<std::string>& log);
void StartMirrorCommand(AppCommandState& st, std::vector<std::string>& log);
void StartArrayCommand(AppCommandState& st, std::vector<std::string>& log);
void StartLengthenCommand(AppCommandState& st, std::vector<std::string>& log);
/// Model-space + floating-model-space viewport-pick handler for LENGTHEN. Non-static (unlike most
/// of its cluster) purely so SubmitViewportPickImpl — inside an anonymous namespace that spans
/// this function's definition — can see it via this header; not intended for cross-TU use.
void HandleLengthenViewportPick(AppCommandState& st, double wx, double wy, std::vector<std::string>& log);
void StartExtendCommand(AppCommandState& st, std::vector<std::string>& log);
/// Model-space + floating-model-space viewport-pick handler for EXTEND. Non-static (unlike most of
/// its cluster) for the same anonymous-namespace/global-scope reason `HandleLengthenViewportPick`
/// is — `SubmitViewportPickImpl` needs to see it via this header.
void HandleExtendViewportPick(AppCommandState& st, double wx, double wy, std::vector<std::string>& log);
void StartBreakCommand(AppCommandState& st, std::vector<std::string>& log);
/// Model-space + floating-model-space viewport-pick handler for BREAK. Non-static for the same
/// anonymous-namespace/global-scope reason `HandleLengthenViewportPick`/`HandleExtendViewportPick`
/// are — `SubmitViewportPickImpl` needs to see it via this header.
void HandleBreakViewportPick(AppCommandState& st, double wx, double wy, std::vector<std::string>& log);
/// REQ-103 step 5. Model-space branch always forces a fresh box-select (\c ModifyPhase::PickSelection),
/// even if \c st.selection is already non-empty, since STRETCH's box rectangle must be captured
/// together with the selection (unlike MOVE/COPY/ROTATE/SCALE, which happily reuse a pre-existing
/// selection). Paper-space branch instead requires \c st.selectedPaperEntities already non-empty —
/// see \c paperStretchPhase's comment for why paper space follows the opposite convention.
void StartStretchCommand(AppCommandState& st, std::vector<std::string>& log);
void StartFilletCommand(AppCommandState& st, std::vector<std::string>& log);
/// Model-space + floating-model-space viewport-pick handler for FILLET. Non-static for the same
/// anonymous-namespace/global-scope reason `HandleLengthenViewportPick`/`HandleExtendViewportPick`/
/// `HandleBreakViewportPick` are — `SubmitViewportPickImpl` needs to see it via this header.
void HandleFilletViewportPick(AppCommandState& st, double wx, double wy, std::vector<std::string>& log,
                              const ray3d::Ray* pickRay = nullptr);
/// Typed command-line handling for FILLET's R(adius)/T(rim) sub-commands (REQ-103 step 6a) — the
/// mode-letter shape LENGTHEN's own `HandleLengthenText` established, simplified: FILLET has no
/// pending-pick-awaiting-a-value latch, since R/T only ever change a persisted setting, never
/// apply to an already-picked object.
/// **The return value means "was this input UNDERSTOOD", not "did the command advance"**, and the
/// distinction is load-bearing: the one and only thing the caller does with it is decide whether to
/// append `ReportUnparsedCommandInput`'s trailer. So a value the kernel REFUSED returns **true** —
/// it was understood, it was declined by name, and the prompt is still up — while a stray token
/// returns **false**, which is what earns the genuinely useful "FILLET is still running, so
/// \"circle\" was read as input to it; press Esc" hint.
///
/// Conflating the two is what TASK-224 fixed: a refused radius used to be followed by "Could not
/// parse FILLET input", which contradicted the refusal printed one line above it.
bool HandleFilletText(AppCommandState& st, const std::string& lineIn, std::vector<std::string>& log);
void StartChamferCommand(AppCommandState& st, std::vector<std::string>& log);
/// Model-space + floating-model-space viewport-pick handler for CHAMFER. Non-static for the same
/// anonymous-namespace/global-scope reason `HandleFilletViewportPick` is.
void HandleChamferViewportPick(AppCommandState& st, double wx, double wy, std::vector<std::string>& log);
/// Typed command-line handling for CHAMFER's D(istance)/A(ngle)/T(rim) sub-commands (REQ-103 step
/// 6b) — same shape as `HandleFilletText`, **including what its return value means**: true when the
/// input was understood (a refused distance included), false only when it was not.
bool HandleChamferText(AppCommandState& st, const std::string& lineIn, std::vector<std::string>& log);
void StartDeleteCommand(AppCommandState& st, std::vector<std::string>& log);
void StartJoinCommand(AppCommandState& st, std::vector<std::string>& log);
/// QUICKSELECT's filter itself (issue 05). Lives here rather than in the UI layer so it is
/// reachable from a headless transcript and from a unit test; the panel is a form that calls it.
void ExecuteQuickSelect(AppCommandState& cmd, std::vector<std::string>& log);
void StartQuickSelectCommand(AppCommandState& st, std::vector<std::string>& log);
void StartTrimCommand(AppCommandState& st, std::vector<std::string>& log);
void StartOffsetCommand(AppCommandState& st, std::vector<std::string>& log);
/// Re-invokes \c st.lastCommand (no-op if \c Kind::None).
void RepeatLastCommand(AppCommandState& st, std::vector<std::string>& log);

/// Removes selected entities from the drawing and clears selection. No-op if selection empty.
void EraseCadAnnotationAtIndex(AppCommandState& st, size_t annIndex);
/// Removes feature line \p fi with its vertices, flags and attributes; later lines move down one slot.
void EraseFeatureLineByIndex(AppCommandState& st, int fi);
void DeleteSelectedSurveyPoints(AppCommandState& st, std::vector<std::string>& log);
void SyncSurveyPointLinkedMtextSelection(AppCommandState& st, int surveyPointIndex);
void ApplyLinkedSurveyForAnnotationPick(AppCommandState& st, int annIndex, bool keyShift);
void ExecuteDeleteSelection(AppCommandState& st, std::vector<std::string>& log);
/// Join selected lines / polylines at coincident endpoints into polylines (window-select like DELETE).
void ExecuteJoinSelection(AppCommandState& st, std::vector<std::string>& log);
/// EXPLODE (REQ-103 step 8 / issue #390): decompose every selected Polyline into one LINE per straight
/// segment and one ARC per bulge segment (flat or tilted), preserving per-vertex Z and the polyline's
/// attributes; report other non-block selected kinds (REQ-201). Returns the polyline count exploded.
/// The caller owns the undo snapshot, the id sweep and the GPU-cache bump.
int ExplodeSelectedPolylines(AppCommandState& st, std::vector<std::string>& log);
/// OVERKILL — remove zero-length segments, exact duplicates, collinear overlapping/contiguous lines
/// (merged into one), duplicate circles/arcs, and arcs whose circle matches an existing full circle.
/// Operates on the entire drawing immediately; no selection required.
void ExecuteOverkill(AppCommandState& st, std::vector<std::string>& log);
/// TRIM — pick cutting edges, Enter, trim clicks; or \p L then two points: draws the segment to trim (nearest edge),
/// trims once at nearest crossing (fence disambiguates), then TRIM ends.
bool SubmitTrimViewportPick(AppCommandState& st, double wx, double wy, double tolWorld, std::vector<std::string>& log,
                            const ray3d::Ray* pickRay = nullptr, bool extend = false);
/// What a click (or an open fence) in TRIM would remove at (x, y), as line segments.
void CadTrimAppendQuickPreview(const AppCommandState& st, double x, double y, const ray3d::Ray* ray,
                               std::vector<float>* out);
/// EXTEND the object at (wx, wy) to the nearest visible object, at the end nearest the pick.
void CadExtendEntityAt(AppCommandState& st, double wx, double wy, std::vector<std::string>& log);
/// Preview for TRIM \p L rubber phase; pass the drawn segment midpoint as \p pickPreview (same side rule as commit).
void CadTrimAppendCutLineRemovedPreview(const AppCommandState& st, double fenceP1x, double fenceP1y, double fenceP2x,
                                        double fenceP2y, double pickPreviewX, double pickPreviewY,
                                        std::vector<float>* previewLinesOut);
/// issue #399 increment 4: the orbited-view / non-world-UCS counterpart. Given the drawn trim
/// segment in true 3D (\p f0 -> \p f1, real elevations), appends the portion the commit would remove
/// as one XYZ line segment — resolved by the same 3D solve the commit uses (\ref Try3DDrawnLineTrim),
/// so the dashed hint lands on the geometry, not the datum. No-op when there is no trim to make.
void CadTrimAppendCutLineRemovedPreview3D(const AppCommandState& st, const ray3d::Vec3& f0, const ray3d::Vec3& f1,
                                          std::vector<float>* previewLinesOut);

/// World pick tolerance for OFFSET entity selection (geometry scale + screen aperture).
[[nodiscard]] double CadOffsetEntityPickTolWorld(const AppCommandState& st);
/// Tight world pick tolerance for the idle hover highlight: fixed small pixel aperture so the cursor must
/// visually touch the stroke at any zoom level.
[[nodiscard]] double CadHoverEntityPickTolWorld(const AppCommandState& st);
/// Live offset preview from cursor (through mode or typed distance + side); clears vectors first.
void CadOffsetAppendLivePreview(const AppCommandState& cmd, double cursorWx, double cursorWy,
                                std::vector<float>* previewLines, std::vector<float>* previewCircles);

/// Translate the whole selection by (\p dx, \p dy, \p dz) in WCS (REQ-322). Surfaces are dropped by
/// name (REQ-201); solids move through `brep::Translate`. The caller owns the undo snapshot.
///
/// Declared here — it had been a definition private to `CadCommands.cpp` — because REQ-060's
/// acceptance is that a gizmo drag and the typed command agree, and the only way to make that a
/// property rather than a hope is for both to call this. A test that asserts the agreement has to be
/// able to name it too.
void ApplyTranslationToSelection(AppCommandState& st, double dx, double dy, double dz,
                                 std::vector<std::string>& log);

/// Rotate the whole selection by \p rad about the axis through (\p bx, \p by, \p bz) parallel to the
/// ACTIVE UCS Z — the complete typed-ROTATE transform, dispatch included (REQ-329 increment 2,
/// REQ-332 increment 2). The caller owns the undo snapshot.
///
/// Declared here for REQ-060's reason: a gizmo drag and the typed command must agree, so both call
/// this. It builds one rotation about the UCS Z axis and hands it to `TransformSelection`, the path
/// every transform command shares (ADR-0011 / issue #1577).
void ApplyRotationAboutUcsZ(AppCommandState& st, double bx, double by, double bz, double rad,
                            std::vector<std::string>& log);

/// Rotate the whole selection in place by \p rad about the line through \p axisPoint along
/// \p axisUnit — the rotate gizmo's X and Y rings (D-2026-09-28-b). The same in-place 3D turn typed
/// ROTATE uses under a tilted UCS, with the same refusals. The caller owns the undo snapshot.
void ApplyRotationAboutAxis(AppCommandState& st, const ray3d::Vec3& axisPoint,
                            const ray3d::Vec3& axisUnit, double rad, std::vector<std::string>& log);

/// Scale the whole selection uniformly by \p sc about (\p bx, \p by, \p bz) — the complete typed
/// SCALE transform (REQ-329 increment 3, REQ-332 increment 2). The caller owns the undo snapshot.
///
/// Uniform in X, Y and Z about the base point, as AutoCAD's SCALE is (issue #1577). Declared for the
/// same reason as \ref ApplyRotationAboutUcsZ: the scale gizmo calls it too.
void ApplyUniformScaleAboutBase(AppCommandState& st, double bx, double by, double bz, double sc,
                                std::vector<std::string>& log);

// --- The transform preview (ADR-0011 / issue #1700 phase 3) -------------------------------------
//
// The preview is the commit applied to a scratch copy. The active command says which transform(s)
// a pick at the cursor would commit, the selection is copied into a scratch store, and the same
// Document operation the commit runs (`TransformEntity`) transforms the copies. The viewport then
// draws the scratch store as a wireframe, so the ghost cannot disagree with the result.

/// The transform(s) a pick would commit: one for MOVE, COPY, PASTE, ROTATE, SCALE and MIRROR, one per
/// copy for ARRAY. \p op is the operation the commit checks kinds against.
struct CadTransformPreviewPlan {
  GoSurvey::Document::EntityOp op = GoSurvey::Document::EntityOp::Move;
  std::vector<GoSurvey::Document::SimilarityTransform> instances;
  bool fromClipboard = false;  ///< PASTE: the clipboard's content, not the selection
};

/// The plan for the active MOVE/COPY, PASTE, ARRAY, SCALE, MIRROR or ROTATE step if the cursor at
/// (\p curX, \p curY) were picked. False when no such step is waiting for that pick.
bool CadActiveTransformPreviewPlan(const AppCommandState& cmd, double curX, double curY, CadTransformPreviewPlan* plan);

/// The plan for an armed gizmo drag (the same transform `CommitGizmoDrag` applies). False when no
/// whole-object drag is armed, or it would change nothing.
bool CadGizmoDragPreviewPlan(const AppCommandState& cmd, CadTransformPreviewPlan* plan);

/// The selection transformed by a plan, in a scratch store.
struct CadTransformPreviewScratch {
  /// One transformed copy per selected entity per plan instance. Survey points, PDF underlays and
  /// surfaces are not copied; the editor draws a PDF ghost from \ref CadTransformPdfUnderlayPlacement.
  DrawingContent drawing;
  /// The copies, as handles into \ref drawing.
  std::vector<SelectedEntity> entities;
  /// Solids, pipe runs and meshes: a handle into \ref source and the transform to draw its existing
  /// display tessellation with.
  struct CachedDisplay {
    SelectedEntity entity;
    GoSurvey::Document::SimilarityTransform xf;
  };
  std::vector<CachedDisplay> cached;
  /// Where the copies came from (the drawing, or the clipboard for PASTE): block definitions and the
  /// cached handles resolve against it.
  const DrawingContent* source = nullptr;
};

/// Copy what the commit would transform into \p out and transform it with the commit's operations.
/// Kinds the commit refuses for an instance are left out of that instance. \p only restricts the
/// copy to one selection type (the editor's text overlay wants annotations only).
void BuildCadTransformPreviewScratch(const AppCommandState& cmd, const CadTransformPreviewPlan& plan,
                                     CadTransformPreviewScratch* out,
                                     std::optional<SelectedEntity::Type> only = std::nullopt);

/// The active STRETCH's result if the cursor at (\p curX, \p curY) were picked as the destination:
/// the selection copied into \p out and stretched by the commit's own window and per-kind STRETCH
/// (issue #1700 phase 4). False when no STRETCH is waiting for its destination. Copies the kinds the
/// wireframe draws; PDF underlays and survey points are not copied.
bool BuildCadStretchPreviewScratch(const AppCommandState& cmd, double curX, double curY,
                                   CadTransformPreviewScratch* out);

/// True when the commit would transform a selected entry of type \p type by \p xf under \p op.
bool CadSelectionTakesTransform(SelectedEntity::Type type, GoSurvey::Document::EntityOp op,
                                const GoSurvey::Document::SimilarityTransform& xf);

/// The placement the commit gives a PDF underlay under \p xf (insertion, rotation, scale).
void CadTransformPdfUnderlayPlacement(PdfAttachment& att, const GoSurvey::Document::SimilarityTransform& xf);

// --- Paper space (REQ-025) ---
/// Append a new paper layout with a unique default name; returns its index.
int  AddPaperLayout(AppCommandState& cmd);
/// Delete the layout at \p idx, fixing up the active space.
void DeletePaperLayout(AppCommandState& cmd, int idx);
/// Set the active space: kModelSpaceIndex for model, else a paper-layout index (clamped).
void SetActiveSpace(AppCommandState& cmd, int spaceIndex);
/// Toggle between model space and the last/first paper layout (creating one if none exist).
void ToggleModelPaperSpace(AppCommandState& cmd);
/// Append a default viewport (centered on the model) to layout \p layoutIdx; returns its index (REQ-027).
int  AddViewport(AppCommandState& cmd, int layoutIdx);
/// Append a viewport with an explicit paper-inch rect (corners may be unordered); returns its index.
int  AddViewportRect(AppCommandState& cmd, int layoutIdx, double x0In, double y0In, double x1In, double y1In);
/// Delete viewport \p vpIdx from layout \p layoutIdx, fixing up the selection.
void DeleteViewport(AppCommandState& cmd, int layoutIdx, int vpIdx);
/// Start the rectangular-viewport command (REQ-033); requires an active paper layout.
void StartPaperRectViewportCommand(AppCommandState& cmd, std::vector<std::string>& log);

// --- Paper-space viewport selection / edit (REQ-035) ---
bool IsViewportSelected(const AppCommandState& cmd, int vi);
/// Select viewport \p vi in the active layout; \p additive toggles it within the current selection.
void SelectViewport(AppCommandState& cmd, int vi, bool additive);
void ClearViewportSelection(AppCommandState& cmd);
/// Delete all selected viewports in the active layout.
void DeleteSelectedViewports(AppCommandState& cmd, std::vector<std::string>& log);
/// Move (or, if \p copy, duplicate) the selected viewports by a paper-inch delta.
void TranslateSelectedViewports(AppCommandState& cmd, double dxIn, double dyIn, bool copy,
                                std::vector<std::string>& log);
/// Begin a two-click MOVE/COPY of the selected viewports (paper-inch base → destination).
void StartPaperMoveCopyViewports(AppCommandState& cmd, bool copy, std::vector<std::string>& log);
// REQ-307 (GitHub #106): Enter acting on the paper-space MOVE/COPY/DELETE selection step. See the
// definitions in CadCommands.cpp for why these are free functions rather than inline logic.
void ProcessPaperMoveWaitingSelectionEnter(AppCommandState& st, std::vector<std::string>& log);
void ProcessPaperDeleteWaitingSelectionEnter(AppCommandState& st, std::vector<std::string>& log);

// --- Per-viewport layer freeze (REQ-028) ---
/// Toggle the frozen state of a layer in a viewport.
void ToggleFrozenLayerInViewport(Viewport& vp, const std::string& layerName);
/// Check if a layer is frozen in a viewport.
bool IsLayerFrozenInViewport(const Viewport& vp, const std::string& layerName);

// --- Per-viewport layer overrides UI/commands (REQ-046) ---
/// The "current viewport" the Layer Manager VP columns and VPFREEZE/VPTHAW act on: the floating
/// viewport if inside one (REQ-036), else the single selected viewport in the active paper layout,
/// else nullptr (no current viewport → VP controls disabled).
Viewport* CurrentViewport(AppCommandState& st);
/// The visual style the user is working in: the current viewport's own (\ref CurrentViewport), else model space's.
VisualStyle EffectiveVisualStyle(const AppCommandState& st);
/// Begin VPFREEZE / VPTHAW: pick entities in the current (floating) viewport to freeze/thaw their layers.
void StartVpFreezeCommand(AppCommandState& st, std::vector<std::string>& log);
void StartVpThawCommand(AppCommandState& st, std::vector<std::string>& log);

// --- Floating model space (REQ-036) ---
bool InFloatingModelSpace(const AppCommandState& cmd);
/// The viewport being edited in place, or null.
const Viewport* CadFloatingViewport(const AppCommandState& cmd);
Viewport* CadFloatingViewport(AppCommandState& cmd);
/// Write the live view direction back to the viewport being edited, or, when its display is locked, put the
/// viewport's direction back in the live fields. Called once a frame.
void CadSyncFloatingView(AppCommandState& cmd);

/// REQ-036: grab the nearest grip of a selected entity within \p tolWorld of (lx,ly) in LOCAL model coords;
/// arms the grip drag and stores originals (for the floating viewport, where the screen-space grab cannot be
/// used through the viewport transform). Returns true if a grip was grabbed. Grips of objects on locked layers
/// are skipped (issue #1805); when one was the nearest and nothing else was grabbed, \p log says why.
bool TryBeginEntityGripAtLocal(AppCommandState& cmd, double lx, double ly, double tolWorld,
                               std::vector<std::string>* log = nullptr);

/// REQ-037 / ADR-009: the active layout's paper-space geometry store a draw/edit command writes to,
/// or nullptr when the command targets model space (model space active, or floating model space).
PaperLayout* ActivePaperGeometryTarget(AppCommandState& st);
const PaperLayout* ActivePaperGeometryTarget(const AppCommandState& st);

// Native paper-space geometry selection + edit (REQ-037). Indices are into the ACTIVE layout's stores.
void ClearPaperEntitySelection(AppCommandState& st);
/// Moves everything a model-space reader put into \p scratch (read with origin 0 and 1 unit per plotted
/// inch, so every number is already in paper inches) into \p L's own stores (issue #768, REQ-113). Shared
/// by the DWG and DXF readers. Paper POINT and SPLINE come through the same scratch (REQ-456).
void AppendScratchToPaperLayout(PaperLayout& L, const AppCommandState& scratch);

/// The attributes of paper object \p r, or nullptr when it has none.
const EntityAttributes* PaperEntityAttrs(const PaperLayout& L, PaperEntityRef r);
EntityAttributes* PaperEntityAttrs(PaperLayout& L, PaperEntityRef r);
/// The editable text of a sheet TEXT or MTEXT, or a multileader's label; nullptr for every other object.
CadAnnotation* PaperEntityText(PaperLayout& L, PaperEntityRef r);
/// True unless layer \p name ("0" when empty) is off or frozen.
bool SheetLayerShown(const AppCommandState& st, const std::string& name);
/// False when paper object \p r is on a layer that is off or frozen, so nothing is drawn to pick.
bool PaperEntityLayerShown(const AppCommandState& st, const PaperLayout& L, PaperEntityRef r);
/// Click on the open sheet (paper inches): selects the topmost shown object, or adds/removes it with
/// \p additive. An additive click on empty sheet keeps the selection; a plain one clears it.
/// Returns true when an object was hit.
bool ClickPaperEntity(AppCommandState& st, double x, double y, double tolIn, bool additive);

/// Topmost paper entity (text over line) within \p tolIn of (x,y) in paper inches; false if none.
bool PickPaperEntityAt(const PaperLayout& L, double x, double y, double tolIn, PaperEntityRef* out,
                       const std::vector<CadBlockDefinition>* blockDefs = nullptr,
                       const std::function<bool(PaperEntityRef)>& accept = {});
void TogglePaperEntitySelection(AppCommandState& st, PaperEntityRef ref, bool additive);
void DeleteSelectedPaperEntities(AppCommandState& st, std::vector<std::string>& log);
void TranslateSelectedPaperEntities(AppCommandState& st, double dxIn, double dyIn, bool copy,
                                    std::vector<std::string>& log, bool pushUndo = true);
/// #764 - paper-space SCALE: uniform scale of the selected paper entities about a point (paper inches).
void ScaleSelectedPaperEntities(AppCommandState& st, double baseX, double baseY, double factor,
                                std::vector<std::string>& log);
/// Destination step of paper MOVE/COPY (click or typed): applies the (dx, dy) displacement in paper
/// inches to the selected paper entities and viewports, then ends the gesture.
void FinishPaperMoveCopy(AppCommandState& st, double dxIn, double dyIn, std::vector<std::string>& log);
/// Second-point step of paper MIRROR (click or typed). Refuses a zero-length mirror line.
void FinishPaperMirror(AppCommandState& st, double x2In, double y2In, std::vector<std::string>& log);
void RotateSelectedPaperEntities(AppCommandState& st, double baseX, double baseY, double angRad,
                                 std::vector<std::string>& log, bool pushUndo = true);
/// REQ-103 MIRROR, pure-paper-space path. Always duplicates and keeps the source (see the
/// definition's comment for why there is no erase-source toggle here).
void MirrorSelectedPaperEntities(AppCommandState& st, double x0In, double y0In, double x1In, double y1In,
                                 std::vector<std::string>& log);
/// REQ-103 LENGTHEN, pure-paper-space path. Single pick, single apply (no erase/duplicate step) —
/// see the definition's comment for the mode/value simplification.
bool ApplyLengthenToPaperEntity(AppCommandState& st, const PaperEntityRef& ref, double pickXIn, double pickYIn,
                                std::vector<std::string>& log);
/// REQ-103 EXTEND, pure-paper-space path — unlike LENGTHEN's, needs no typed value, so it is built
/// (not simplified away) as a real two-phase pick flow; see `paperExtendPhase`'s comment.
bool ApplyExtendToPaperEntity(AppCommandState& st, const PaperEntityRef& ref, double pickXIn, double pickYIn,
                              std::vector<std::string>& log);
/// REQ-103 BREAK, pure-paper-space path — a pure two-phase click flow like paper EXTEND, needing no
/// typed value; see `paperBreakPhase`'s comment. `p1` is the already-resolved first break point
/// (from the entity-selecting pick); this call resolves the second point at (pickXIn,pickYIn) itself.
bool ApplyBreakToPaperEntity(AppCommandState& st, const PaperEntityRef& ref, const BreakPoint& p1,
                             double pickXIn, double pickYIn, std::vector<std::string>& log);
/// REQ-103 STRETCH on the active sheet: each selected object goes through Document's per-kind STRETCH
/// with the selection's crossing box as the window (the same AutoCAD rules as model space, every
/// kind included); with no box the objects move whole.
void ApplyStretchToPaperSelection(AppCommandState& st, double dxIn, double dyIn,
                                  std::vector<std::string>& log);
/// REQ-103 FILLET, pure-paper-space path (step 6a) — full parity with model space, a two-phase
/// click flow like paper EXTEND/BREAK needing no typed value at the pick itself (radius/trim mode
/// come from the model-space command line, the same way paper LENGTHEN reuses model-set values).
/// \p first is the entity+segment latched by the first click (\c st.paperFilletFirstEntity et al.);
/// \p second is the entity+segment resolved at the second click. Same Case A (same polyline,
/// adjacent segments) / Case B (two different curves, or a polyline's own end segment) split as the
/// model-space path, including the parallel-lines-semicircle special case.
bool ApplyFilletToPaperEntities(AppCommandState& st, const PaperEntityRef& first, int firstPolySeg,
                                double firstPickX, double firstPickY, const PaperEntityRef& second,
                                int secondPolySeg, double pickX, double pickY, std::vector<std::string>& log);
/// Paper-space equivalent of the model-space `FilletEligibility` (CadCommands.cpp) — is `ref`
/// (picked at pickX,pickY) an eligible FILLET curve, and if it's a Polyline, which edge (0-based)?
/// Declared here (not just in the .cpp) so CadUi.cpp's paper click block can resolve BOTH picks the
/// same way it already calls `PickPaperEntityAt`.
bool PaperFilletEligibility(const PaperLayout& L, const PaperEntityRef& ref, double pickX, double pickY,
                            int* outPolySeg, std::vector<std::string>& log);
/// REQ-103 CHAMFER, pure-paper-space path (step 6b) — same shape as `ApplyFilletToPaperEntities`.
bool ApplyChamferToPaperEntities(AppCommandState& st, const PaperEntityRef& first, int firstPolySeg,
                                 double firstPickX, double firstPickY, const PaperEntityRef& second,
                                 int secondPolySeg, double pickX, double pickY, std::vector<std::string>& log);
/// Paper-space equivalent of the model-space `ChamferEligibility` (CadCommands.cpp) — same shape as
/// `PaperFilletEligibility`, minus the Arc case (CHAMFER has none).
bool PaperChamferEligibility(const PaperLayout& L, const PaperEntityRef& ref, double pickX, double pickY,
                             int* outPolySeg, std::vector<std::string>& log);
/// Projects (px,py) onto model-space entity \p e, filling \p out — "the closest point ON this
/// entity", which \c PickClosestCadEntity does not answer (it names the entity and a distance).
/// BREAK's second pick commits this point, and BREAK's live preview must resolve the cursor
/// through the very same call or it previews a span other than the one about to be removed
/// (TASK-101). Declared here for the same reason \c ClosestPointOnPaperEntity below is.
bool ClosestPointOnEntity(const AppCommandState& st, const SelectedEntity& e, double px, double py,
                          BreakPoint* out);
/// The part of polyline `index` that BREAK between `p1` and `p2` takes away, arcs sampled, for the live preview.
[[nodiscard]] std::vector<ray3d::Vec3> BreakRemovedPolylinePath(const AppCommandState& st, int index, const BreakPoint& p1,
                                                                const BreakPoint& p2);
/// Paper-space equivalent of \c ClosestPointOnEntity (CadCommands.cpp) — projects (px,py) onto
/// paper entity \p ref, filling \p out. Declared here (not just in the .cpp) so CadUi.cpp's paper
/// click block can resolve BREAK's first point the same way it already calls \c PickPaperEntityAt.
bool ClosestPointOnPaperEntity(const PaperLayout& L, const PaperEntityRef& ref, double px, double py,
                               BreakPoint* out);
/// Enter floating model space for viewport \p vpIdx of layout \p layoutIdx (edit the model through it).
void EnterFloatingModelSpace(AppCommandState& cmd, int layoutIdx, int vpIdx, std::vector<std::string>& log);
/// Save the floating view back to the viewport and return to paper space.
void ExitFloatingModelSpace(AppCommandState& cmd, std::vector<std::string>& log);

// --- Page setups (named, drawing-wide) ---
/// Ensure a built-in "Standard" page setup exists in cmd.drawing.savedPageSetups.
void EnsureStandardPageSetup(AppCommandState& cmd);
/// Copy a PageSetup's paper-size/orientation/plot fields into a layout (Set Current).
void ApplyPageSetupToLayout(PaperLayout& layout, const PageSetup& ps);
/// Snapshot a layout's current paper/plot fields into a PageSetup (for New "start with *layout*").
PageSetup PageSetupFromLayout(const PaperLayout& layout, const std::string& name);
/// Reorder/copy a layout to before \p beforeIdx (== size → move to end); copy clones it. Move-or-Copy.
void MoveOrCopyLayout(AppCommandState& cmd, int layoutIdx, int beforeIdx, bool makeCopy, std::vector<std::string>& log);
/// Duplicate a layout at the end, leaving the previously active layout selected. Returns the copy index or -1.
int CopyPaperLayout(AppCommandState& cmd, int layoutIdx, const std::string& requestedName,
                    std::vector<std::string>& log);

// --- LAYOUT / VPSCALE / PAGESETUP (REQ-025/026/027, issue #751/#753 V3) ----------------------------
/// One-shot text dispatch for LAYOUT's NEW/RENAME/DELETE subverbs — the typed equivalent of the
/// layout tab bar's add/rename/delete (REQ-025). \p args is everything typed after "LAYOUT".
void HandleLayoutCommand(const std::string& args, AppCommandState& st, std::vector<std::string>& log);
/// Sets `CurrentViewport(st)`'s scale from a typed "1:N" ratio or a bare model-units-per-inch
/// number; a blank \p args reports the current viewport's scale instead.
void HandleVpscaleCommand(const std::string& args, AppCommandState& st, std::vector<std::string>& log);
/// Apply one drawing-owned named annotation scale to every selected paper viewport in the active
/// layout. Unlike VPSCALE, this does not target a floating viewport or parse a free-form ratio.
void HandleVpMatchScaleCommand(const std::string& args, AppCommandState& st, std::vector<std::string>& log);
/// Opens the Page Setup Manager dialog for the active layout (refuses in model space).
void StartPageSetupCommand(AppCommandState& st, std::vector<std::string>& log);

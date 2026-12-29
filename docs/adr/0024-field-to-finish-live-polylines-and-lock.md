# 0024. Field-to-Finish generates edit-locked 3D polylines from point raw codes

- Status: Accepted
- Date: 2026-12-26

## Context

Field-to-Finish (#1860) makes the drawing a live result of survey point codes: fixing a mis-coded shot rebuilds its linework and downstream surface without hand-redrawing. Two hard-to-reverse data-model choices govern how linework stays live without breaking CAD interop or silently clobbering manual drafting:

1. Whether generated linework is a new entity type or ordinary CAD polylines/blocks with provenance.
2. What happens when a user attempts to move, stretch, trim, or delete generated linework directly.

## Decision

1. **Ordinary 3D polylines and block INSERTs with provenance.** Generated linework is stored as ordinary `CadPolyline` entities (preserving every surveyed shot as a vertex, with exact XY sub-arc bulges for `PC`..`PT` circular arcs so surveyed elevations stay intact for 3D breaklines) and optional `CadBlockRef` symbols. Each managed entity carries a deterministic `EntityAttributes::fieldToFinishKey` anchored to persistent point IDs (e.g. `EP:1@101`, `SYM:104:MH`), preserving stable `EntityAttributes::id` across rebuilds so surface breaklines and line labels remain linked.
2. **Driven by `SurveyPoint::rawDescription`.** Editing a point's raw code in Properties, the Point Table, or the Field Review panel rebuilds affected strings in one atomic `PushUndoSnapshot` step and syncs through `ProjectPointDb`. Code entries optionally expand `SurveyPoint::description` unless the user has manually customized it.
3. **Locked until explicitly detached.** Entities with a non-empty `fieldToFinishKey` refuse direct geometry edits (grips, `MOVE`, `ROTATE`, `SCALE`, `STRETCH`, `MIRROR`-erase, `TRIM`, `ERASE`) and direct the user to edit the point codes or run `F2FDETACH`. Detaching clears `fieldToFinishKey` and records the key in `DrawingContent::fieldToFinish.detachedKeys` so rebuilds leave the drafted geometry alone until `F2FRELINK`.
4. **Embedded library with layered seeding.** The active `FieldCodeLibrary` lives in `DrawingContent` (self-contained and undoable) and seeds new drawings from Project (`.gsproj`) → User default (`gosurvey-field-codes.json`) → built-in defaults.

## Consequences

- Generated linework immediately works with snaps, DWG/DXF export, rendering, and breaklines with no parallel entity store.
- Live linework and drafted edits cannot silently conflict: either the points own the line, or the user explicitly detaches it.
- Copying (`COPY`) a managed entity clears `fieldToFinishKey` on the duplicate so copies behave as ordinary drafted geometry.

## Amendment: arcs without PC/PT codes (#1864, 2026-12-28)

- A line code may also turn shots that lie on a circle into arcs without `PC`..`PT`. These are the same polyline bulges; the fit is not stored, only repeated on each rebuild. `PC`..`PT` always wins.
- Each such arc may carry a managed MTEXT label, keyed `CURVE <string key> <first shot>-<last shot>`. It is locked and detached like the linework.
- A user's choice to keep shots straight is stored by code, string number and point IDs, not by geometry, so it survives rebuilds, renumbering and the loss of a shot.

## Amendment: building squaring and `RECT` shape codes (#1865, 2026-12-28)

- A line code with `squareCorners` enabled (default on for `BLDG`) adjusts near-90° corners to exact 90° on the generated polyline via a global orthogonal least-squares fit, leaving raw `SurveyPoint` coordinates untouched. Corners in the out-of-tolerance band or exceeding the max corner move cap are flagged in Field Review rather than forced.
- A user's choice to keep a building unsquared (`UnsquaredBuilding`) is stored by code, string number and point IDs, mirroring `StraightSpan` so it survives rebuilds, renumbering and the loss of a shot.
- The `RECT` control code builds a closed 4-corner rectangle from 2 shots plus a width (right/left of travel) or 3 shots on any line code; synthetic corners carry `pointId = 0` on `GeneratedString` and never create synthetic `SurveyPoint` records.

## Amendment: utility structures, gravity pipes, and structure tables (#1866, 2026-12-28)

- Survey owns the gravity utility network model (`UtilityStructure`, `UtilityPipe`, `UtilityNetwork`), rim/invert/dip attribute parser, compass-bearing invert matching, slope/invert QA checks, and table row formatter (`FieldUtilityNetwork.hpp/.cpp`).
- Commands materializes managed, edit-locked ADR-0024 CAD entities independent of ASME industrial `CadPipeRun`: auto-created structure block symbols (`UTILSYM:...`), 3D invert-to-invert pipe polylines (`UTILPIPE:...`), downhill flow arrows (`UTILARROW:...`), pipe labels (`UTILLBL:...`), and live-refreshing model-space `CadTable` structure tables (`CadTable::utilityStructureTable`, placed via `F2FSTRUCTTABLE`).
- Manual structure-to-structure links created via `F2FCONNECTPIPE` are stored non-destructively in `DrawingContent::fieldToFinish.utilityPipeLinks` so they survive rebuilds, undo/redo, and point renumbering without mutating `SurveyPoint::rawDescription`.

## Amendment: attribute-driven trees, canopies, and tree tables (#1867, 2026-12-28)

- Survey owns the tree attribute parser, editable species abbreviation table (`FieldCodeLibrary::treeSpecies`, `treeCanopyRatio`), ISA multi-trunk equivalent DBH calculation ($\sqrt{\sum d_i^2}$), and table row formatter (`FieldTrees.hpp/.cpp`).
- Commands materializes managed, edit-locked ADR-0024 CAD entities: DBH-scaled tree block symbols (`TREESYM:...` for auto-created `F2F_TREE` / `F2F_TREE_CONIFER`, or scaled custom `blockName`), dashed canopy/dripline `CadCircle` entities (`TREECAN:...`), upright tree MTEXT labels (`TREELBL:...`), and live-refreshing model-space `CadTable` tree inventory tables (`CadTable::treeTable`, placed via `F2FTREETABLE`). Detaching a tree symbol via `F2FDETACH` frees its canopy circle and label together.

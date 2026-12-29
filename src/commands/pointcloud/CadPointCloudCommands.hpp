/// REQ-171/172, ADR-060 — starts a background `.gscloud` build + preview-sample read for the
/// E57/PTS/PTX/LAS/LAZ point cloud at \p path (format decided from the extension — see
/// `PointCloudImportAsync::SourceFormat`). Refuses (logs why, returns false) if an import is
/// already in flight. Call once from the single `POINTCLOUDATTACH` command handler (the sole
/// import entry point for every point-cloud format); \ref TickPointCloudImport reaps the result.
bool StartPointCloudImportAsync(AppCommandState& st, const std::string& path,
                                std::vector<std::string>& log);

/// Call once per frame (main.cpp, beside \ref TickSurfaceRebuilds). Reaps a completed point-cloud
/// import — on success, commits the resulting `CadPointCloud` into `st.drawing.cadPointClouds` (undo
/// snapshot, entity id, GPU-cache bump) exactly as the old synchronous `ImportPointCloudE57` did;
/// on failure or cancellation, logs the reason and commits nothing. A no-op while no import is in
/// flight or the in-flight one has not finished yet.
void TickPointCloudImport(AppCommandState& st, std::vector<std::string>& log);

/// What a progress display shows for an in-flight import (REQ-172,
/// ADR-060): the build's three real phases weighted by rough cost, and an ETA recomputed at most
/// once a second.
struct PointCloudImportProgress {
  /// "Reading scan..." / "Building spatial index..." / "Sampling preview...".
  const char* phase = "Reading scan...";
  /// 0..1, or negative when the point total is unknown (indeterminate bar).
  float fraction = -1.f;
  /// "estimating..." or "~2m 30s remaining"; empty when the total is unknown.
  std::string eta;
};
PointCloudImportProgress UpdatePointCloudImportProgress(AppCommandState::PointCloudImportAsync& job);

/// Which writer an export uses. REQ-172 delivers export for PTS, PTX, LAS and LAZ; E57 is
/// import-only (no writer exists).
enum class PointCloudExportFormat : std::uint8_t { Pts, Ptx, Las, Laz };

/// What `EXPORTPTS` / `EXPORTPTX` / `EXPORTLAS` / `EXPORTLAZ` will write: the selected point
/// clouds, or every cloud in the drawing when none is selected (REQ-172).
struct PointCloudExportPlan {
  int cloudCount = 0;
  /// True when at least one cloud is selected, false when the export covers every cloud.
  bool fromSelection = false;
  /// Sum of the clouds' full point counts (not their bounded preview samples), without hidden points.
  std::int64_t pointCount = 0;
  /// Suggested file name: the cloud's own stem for one cloud, `pointclouds.<ext>` for several.
  std::string defaultFileName;
};
/// About how many points of the scan the cloud shows: all of them, or a share worked out from the preview when it has a
/// view (issue #1953).
[[nodiscard]] std::int64_t PointCloudShownCount(const CadPointCloud& pc);
/// The clouds the Point Cloud tab's commands work on: the selected ones, or every visible one when none is selected.
[[nodiscard]] std::vector<std::shared_ptr<const CadPointCloud>> PointCloudsWorkedOn(const AppCommandState& st);

/// The Point Cloud tab's Classes window: how much of \ref PointCloudsWorkedOn each class makes up, and which are hidden.
struct PointCloudClassUse {
  std::array<double, 256> share{};  ///< of the points no clip hides, 0 to 1, worked out from the preview
  std::bitset<256> hidden;          ///< hidden in every one of them
  bool anyHidden = false;           ///< a class is hidden in one of them
  bool unread = false;              ///< one is a LAS or LAZ scan indexed before GoSurvey read classes
  int cloudCount = 0;
};
[[nodiscard]] PointCloudClassUse PointCloudClassesInUse(const AppCommandState& st);
[[nodiscard]] PointCloudClassUse PointCloudClassesIn(const std::vector<std::shared_ptr<const CadPointCloud>>& clouds);

/// Which of \ref PointCloudsWorkedOn have ground points, class 2.
struct PointCloudGroundUse {
  double share = 0.0;  ///< of all their points no clip hides, 0 to 1
  std::vector<std::shared_ptr<const CadPointCloud>> without;  ///< the ones with none
};
[[nodiscard]] PointCloudGroundUse PointCloudGroundInUse(const AppCommandState& st);

/// Feet in one drawing unit. Lengths a command remembers for the session are in feet: the next drawing may have other units.
[[nodiscard]] double FeetPerUnit(const AppCommandState& st);
/// \p feet in drawing units, to two figures: 60 feet is 18 in a drawing in meters. For the defaults of lengths.
[[nodiscard]] double RoundLengthFromFeet(const AppCommandState& st, double feet);
/// What POINTCLOUDGROUND uses when it is given nothing: what it used last, or the defaults for the drawing's units.
[[nodiscard]] pointcloud::GroundSettings PointCloudGroundSettings(const AppCommandState& st);

/// The spacing POINTCLOUDGRID used last, or the default.
[[nodiscard]] double PointCloudGridSpacing(const AppCommandState& st);

/// Reaps a finished POINTCLOUDSTRAY or POINTCLOUDGROUND run: one undo step, or a logged reason. True when it found ground,
/// which the user is then to check. Call every service tick.
bool TickPointCloudClassify(AppCommandState& st, std::vector<std::string>& log);

/// What POINTCLOUDSURFACE uses when it is given only a name. No clouds or points.
[[nodiscard]] CadSurfaceScan PointCloudSurfaceSettings(const AppCommandState& st);
/// Tells what the clouds of \p scan show the surface from anything else they could show. 0 when one is gone.
[[nodiscard]] std::uint64_t SurfaceScanFingerprint(const AppCommandState& st, const CadSurfaceScan& scan);
/// The clouds \p surface was made from show something else than when it read them, or one is gone.
[[nodiscard]] bool SurfaceScanChanged(const AppCommandState& st, const CadSurface& surface);
/// The scan is being read again for the surface with entity id \p surfaceId.
[[nodiscard]] bool SurfaceScanBeingRead(const AppCommandState& st, std::uint64_t surfaceId);
/// Starts reading the scans again of the ones of \p surfaces whose scan has changed: \ref SurfaceScanBeingRead then tells
/// which. They are rebuilt when it is done. A surface whose clouds are gone keeps its points. False when nothing was
/// started.
bool RereadChangedSurfaceScans(AppCommandState& st, const std::vector<std::size_t>& surfaces, std::vector<std::string>& log);
/// Reports surfaces whose scan has changed, and makes or rebuilds the surfaces whose scans have been read. Call every
/// service tick.
void TickPointCloudSurfaces(AppCommandState& st, std::vector<std::string>& log);
/// Stops the scans being read for a command. For when another drawing comes to the front: entity ids are only unique
/// within one, so what was found could land on the wrong object.
void CancelScanJobs(AppCommandState& st);
/// Adds the survey points of a finished POINTCLOUDGRID run. Call every service tick.
void TickPointCloudGrid(AppCommandState& st, std::vector<std::string>& log);

/// A command that takes a shape from the scan where it is clicked: a pipe, a flange, a face, an edge, steel or a tank. This is
/// what its window and prompts say.
struct ScanShapeTool {
  std::string verb;
  std::string title;    ///< of its window
  std::string click;    ///< what to click, such as `click a scanned pipe`
  std::string explain;  ///< more of that, a sentence; can be empty
  std::string working;  ///< what it says while it looks
};
/// A setting for how what was found is drawn. The user types \p word and one of \p choices, or the choice alone when \p word
/// is empty.
struct ScanShapeOption {
  std::string word, label, tip;
  std::vector<std::string> choices;  ///< as shown; any case can be typed. `ON` and `OFF` make a switch
  std::string value;                 ///< the choice now; can be empty while nothing was found
  bool afterFound = false;           ///< only means something once a shape was found
  bool free = false;                 ///< any other word will do as well
  bool looksAgain = false;           ///< a change can find something else, so the scan is looked at again
};
[[nodiscard]] inline bool IsSwitch(const ScanShapeOption& o) { return o.choices.size() == 2 && o.choices[0] == "ON" && o.choices[1] == "OFF"; }
/// The switch every one of them has: drawn as scanned, or put right where it is nearly right.
struct ScanShapeSquare {
  std::string label = "Square up, within";
  std::string tip = "Off: drawn exactly as scanned.\nOn: what is this close to level, plumb or 45 degrees is drawn as if it were, at standard sizes.\n"
                    "What is farther off stays as scanned. The report counts by it as well.";
  bool on = false;
  double tolerance = 3.0, most = 20.0;
  bool inFeet = false;  ///< not degrees
};
/// What was found, before it is placed.
struct ScanShapeReview {
  struct Row {
    std::string what, found;
  };
  std::string title;
  std::vector<Row> report;  ///< how it compares with the scan, and with level, plumb and standard sizes
  std::vector<std::vector<std::string>> table;  ///< numbers to copy, such as volumes; the first line has the headings
  std::string why;          ///< why it cannot be placed, or empty
  unsigned revision = 0;    ///< another one for each change
};
/// Null while no such command runs. The others are then empty too.
[[nodiscard]] const ScanShapeTool* ScanShapeToolRunning(const AppCommandState& st);
[[nodiscard]] std::vector<ScanShapeOption> ScanShapeOptions(const AppCommandState& st);
[[nodiscard]] ScanShapeSquare ScanShapeSquareUp(const AppCommandState& st);
/// Null while there is none.
[[nodiscard]] const ScanShapeReview* ScanShapeInReview(const AppCommandState& st);
/// The outline of the shape in review, x,y,z of two points a segment.
[[nodiscard]] const std::vector<double>* ScanShapePreview(const AppCommandState& st);
/// Takes what was found in the scan to the command that asked. Call every service tick.
void TickScanShape(AppCommandState& st, std::vector<std::string>& log);

/// The thickness a new slice gets: the last used, or the default.
[[nodiscard]] double PointCloudSliceThickness(const AppCommandState& st);
/// How far the visible clouds reach along the slice's Z, from where it was made.
[[nodiscard]] pointcloud::Reach PointCloudSliceReach(const AppCommandState& st);
/// Puts the slice \p offset from where it was made, and the drawing plane with it. For a slider: nothing is logged.
void MovePointCloudSlice(AppCommandState& st, double offset);
void SetPointCloudSliceThickness(AppCommandState& st, double thickness);

/// Reads the preview of every cloud marked `sampleStale` again in the background, and swaps it in when done. The user did
/// not ask for it and what the drawing shows of the scan stays the same, so it is no undo step. Call every service tick.
void TickPointCloudRefresh(AppCommandState& st, std::vector<std::string>& log);

/// What POINTCLOUDCLIP and POINTCLOUDCLASS rubber-band with the cursor as the next pick, two points a segment. Empty
/// while neither is active.
[[nodiscard]] std::vector<ray3d::Vec3> PointCloudRegionPreview(const AppCommandState& st, const ray3d::Vec3& cursor);

PointCloudExportPlan PlanPointCloudExport(const AppCommandState& st, PointCloudExportFormat format);

/// Writes the planned point clouds to \p pathUtf8 in \p format, logging the outcome in the same
/// words as the typed commands. Returns false (drawing and file untouched on a refusal) if there
/// is nothing to export or the writer fails. Not a drawing edit, so there is nothing to undo.
bool ExportPointCloudsToFile(AppCommandState& st, PointCloudExportFormat format,
                             const std::string& pathUtf8, std::vector<std::string>& log);

/// EXTRACTCENTERLINE (REQ-347): re-evaluates the hover's cylinder-axis fit against every visible
/// point cloud's bounded preview sample under \p ray, writing the result into the active
/// \c stepengine::ExtractCenterlineSession (or clearing it when no acceptable fit is found —
/// too few nearby points, or the residual gate rejects the neighborhood). \p ray must be the same
/// ray the viewport's own hover/click seam already computed (REQ-058), exactly like every other
/// hover-driven command in this file.
void StartExtractCenterlineCommand(AppCommandState& st, std::vector<std::string>& log);
void UpdateExtractCenterlineHover(AppCommandState& st, const ray3d::Ray& ray);
/// Commits the hover's current fit (if valid) as a LINE entity, one undo step. Logs and leaves the
/// command running, with no entity created, when the hover has no valid fit — the same "miss, try
/// again" shape HATCH's own click handler uses.
void SubmitExtractCenterlineViewportPick(AppCommandState& st, std::vector<std::string>& log);

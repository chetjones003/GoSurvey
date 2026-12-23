/// RECT (REQ-053): two opposite corners create a rectangle square to the active UCS.
void StartRectCommand(AppCommandState& st, std::vector<std::string>& log);
/// Store the rectangle spanned by the two corners as a 4-vertex closed polyline, ending the command.
/// Degenerate corners (zero width or height) are rejected and the command restarts at the first corner.
void CommitRectangle(AppCommandState& st, double x1, double y1, double x2, double y2, std::vector<std::string>& log);
void StartTextCommand(AppCommandState& st, std::vector<std::string>& log);
void StartMtextCommand(AppCommandState& st, std::vector<std::string>& log);
void OpenMtextRichEditorForPlacement(AppCommandState& st, std::vector<std::string>* log);
void OpenMtextRichEditorForAnnotation(AppCommandState& st, int annIndex, std::vector<std::string>* log);
void OpenPaperTextEditor(AppCommandState& st, int layoutIndex, int textIndex, std::vector<std::string>* log);
void CommitMtextRichEditor(AppCommandState& st, std::vector<std::string>& log);
void CancelMtextRichEditor(AppCommandState& st, std::vector<std::string>* log);
void StartDimAlignedCommand(AppCommandState& st, std::vector<std::string>& log);
void StartDimLinearCommand(AppCommandState& st, std::vector<std::string>& log);
void StartDimAngularCommand(AppCommandState& st, std::vector<std::string>& log);
void StartDimStyleCommand(AppCommandState& st, std::vector<std::string>& log);
void StartMleaderStyleCommand(AppCommandState& st, std::vector<std::string>& log);
void StartIdPointCommand(AppCommandState& st, std::vector<std::string>& log);

/// True if (x,y) is inside the filled region: inside its outer loop (0) and outside every hole loop (REQ-042).
bool CadFilledRegionContainsPoint(const CadFilledRegion& fr, double x, double y);
/// HATCH command (REQ-043): begin picking an internal point.
void StartHatchCommand(AppCommandState& st, std::vector<std::string>& log);
/// Trace the smallest closed boundary enclosing (wx,wy) from the visible model geometry, with the islands
/// inside it as holes, into a region carrying the live HATCH pattern. False when nothing encloses the point.
bool CadHatchTraceAt(const AppCommandState& st, double wx, double wy, CadFilledRegion* out);
/// Keep the running HATCH session's hover preview up to date with the cursor.
void CadHatchUpdateHover(AppCommandState& st, double wx, double wy);
/// Place \p region with the live HATCH layer, colour and transparency, as one undo step; selects it.
/// Returns false if the region is degenerate.
bool CadHatchCommitRegion(AppCommandState& st, CadFilledRegion region, std::vector<std::string>& log);
/// Index of the smallest-area filled region containing (wx,wy), or -1. Lowest pick priority (fills sit under
/// linework) — the click handler calls this only after geometry/annotation picks miss (REQ-042).
/// \param ray As \ref PickCadAnnotationAt: when non-null, each region is tested where the ray meets
///        its own plane (the elevation of its first vertex) — issue #564 §2.
int PickFilledRegionAt(const AppCommandState& st, double wx, double wy, const ray3d::Ray* ray = nullptr);

/// Parse a .pat file's text into \ref AppCommandState::hatchPatternLibrary. A changed library invalidates
/// every cached pattern; the same text again changes nothing.
void SetHatchPatternLibrary(AppCommandState& st, const std::string& patSource);

/// The lines of \p region's pattern, x0,y0,z0,x1,y1,z1 each, in the region's own plane. False when the library has no
/// such pattern.
bool BuildHatchPatternLines(const std::vector<hatchpat::Def>& library, const CadFilledRegion& region,
                            std::vector<double>* out);

/// The same lines, built once and kept, for a painter that draws the region every frame.
const std::vector<double>& CachedHatchPatternLines(AppCommandState& st, const CadFilledRegion& region);

/// Bring \ref AppCommandState::hatchDisplayGeometry up to date with the drawing's filled regions. Called
/// once a frame with the viewport's render revision; with the same revision it returns at once. Otherwise
/// only a region whose boundary or pattern settings changed has its pattern re-clipped, so editing one
/// hatch never rebuilds the others.
void RefreshHatchDisplayGeometry(AppCommandState& st, std::uint64_t renderRevision);

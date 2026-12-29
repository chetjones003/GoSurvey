#pragma once

// REQ-379 (issue #696 P6) — tracked files at the drawing level: the copy-or-link question when a point
// cloud or PDF is attached in a project drawing, recording what a saved drawing holds, putting it back
// when the drawing opens, and the Project Health numbers for the open tabs.
//
// The file rules themselves (where a copy goes, what is recorded, what is missing) are the pure
// io/ProjectFiles; this is the glue that reads and writes AppCommandState. No window here.

#include "GoSurvey/IO/ContentsPagePdf.hpp"
#include "CadCommands.hpp"
#include "GoSurvey/IO/ProjectTurnover.hpp"
#include "io/src/ProjectFiles.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

/// Clause 1. When the ACTIVE tab is a writable project drawing and \p path lies outside the project
/// folder, queues the Copy / Link / Cancel question (`st.projectAttachPrompt`) and returns true: the
/// caller must stop and wait for the answer. False (nothing queued) for a standalone drawing, a
/// read-only project, a file already inside the project, or an unreadable file — the caller carries on
/// exactly as it did before projects existed.
bool RequestProjectAttach(AppCommandState& st, AppCommandState::ProjectAttachPrompt::Kind kind,
                          const std::string& path, std::vector<std::string>& log);

/// The user's answer. Copy puts the file in the project's folder for its kind (reusing an identical
/// earlier copy); Link keeps it where it is and says it will not travel. On success \p finalPath is the
/// file to attach and true is returned; on failure (REQ-201 in \p log) false, and nothing is attached.
bool ResolveProjectAttach(AppCommandState& st, bool copy, std::vector<std::string>& log, std::string* finalPath);

/// The three answers to the Copy / Link / Cancel question.
enum class AttachAnswer { Copy, Link, Cancel };

/// Carries out the user's answer for every frontend: resolves the pending prompt, then goes on with the
/// attach that asked (a point cloud import starts, an Add-PDF file becomes tracked). For a PDF placement
/// \p pdfPath receives the file to attach and the caller starts the placement. False when the attach did
/// not go ahead (cancelled, or failed with the reason in \p log); nothing is attached then.
bool CompleteProjectAttach(AppCommandState& st, AttachAnswer answer, std::vector<std::string>& log,
                           std::string* pdfPath);

/// REQ-379 clause 5: Add PDF to project. A PDF already inside the project is tracked at once; one outside
/// raises the copy/link prompt (kind PdfTrack) and is tracked by TrackProjectFile once answered.
/// Returns true when a prompt was raised or the file was tracked.
bool AddPdfToProject(AppCommandState& st, const std::string& path, std::vector<std::string>& log);

/// REQ-379 clause 6: Refresh. Looks for new files in the active drawing's project and, if there are any,
/// raises projectRefreshPrompt (nothing is tracked until the user answers). Logs what it found.
bool RefreshProjectFiles(AppCommandState& st, std::vector<std::string>& log);

/// Tracks the project-relative \p rels in project \p uid (one save). Returns how many were newly tracked.
int TrackProjectFiles(AppCommandState& st, std::uint32_t uid, const std::vector<std::string>& rels,
                      std::vector<std::string>& log);

/// Tracks \p path in project \p uid (no drawing) and saves the .gsproj. False when nothing changed.
bool TrackProjectFile(AppCommandState& st, std::uint32_t uid, const std::string& path, std::vector<std::string>& log);

/// Clause 2. Called after the drawing of tab \p tabIdx was saved to \p savedPath. Records its saved
/// content in the project file (point clouds, PDFs
/// and their placements). A no-op for a standalone drawing, a read-only project, or a drawing saved
/// outside the project folder.
void SyncProjectFilesOnSave(AppCommandState& st, int tabIdx, const std::string& savedPath,
                            const DrawingContent& content, std::vector<std::string>& log);

/// Clause 2. Called once on the ACTIVE tab right after \p drawingPath was opened into project
/// \p projectUid: points each point cloud at the file the project tracks for it, re-places the PDFs
/// recorded for the drawing, and reports (REQ-201) any tracked file that is missing. The drawing opens
/// either way. Nothing is marked as changed.
void ApplyProjectFilesOnOpen(AppCommandState& st, std::uint32_t projectUid, const std::string& drawingPath,
                             std::vector<std::string>& log, bool hasPdfPlacements = false);

/// Clause 4. The project's health, including the open drawings with unsaved changes.
projfiles::Health ProjectHealthFor(const AppCommandState& st, std::uint32_t projectUid);

/// Clause 4. "Copy links into the project" for project \p projectUid, then saves the .gsproj. Returns
/// how many links became in-project; failures are in \p log. False when the project cannot be written.
bool CopyProjectLinksIn(AppCommandState& st, std::uint32_t projectUid, std::vector<std::string>& log,
                        size_t* converted);

/// The second half of CopyProjectLinksIn, for a caller that runs projfiles::CopyLinksIn itself, on \p copied (its
/// own copy of the project) and off the main thread: records \p result, saves the .gsproj and repoints the open
/// drawings. False, with the project as it was, when it cannot be saved.
bool KeepCopiedLinks(AppCommandState& st, std::uint32_t projectUid, const gsproj::Project& copied,
                     const projfiles::CopyLinksResult& result, std::vector<std::string>& log);

/// #1931. Puts \p pickedPath in the place of the missing tracked file \p itemPath (projfiles::RestoreMissing),
/// saves the project and repoints open drawings. False, with the reason in \p log, when nothing changed.
bool RestoreMissingProjectFile(AppCommandState& st, std::uint32_t projectUid, const std::string& itemPath,
                               const std::string& pickedPath, std::vector<std::string>& log);

/// #1931. Takes the missing file \p itemPath off the project's list and saves the project.
bool ForgetMissingProjectFile(AppCommandState& st, std::uint32_t projectUid, const std::string& itemPath,
                              std::vector<std::string>& log);

// ---- Turnovers (#1931, #1883; ProjectTurnoverFlow.cpp) --------------------------------------------
// The list of what a project can hand over, and the package itself: sheets plotted to PDF, drawings, survey
// points and a contents list. projturn::Deliver writes the package and its record, so a failure at any point
// leaves the project as it was.

/// The column orders a point file can have, in the order SurveyCsvLayoutFromUiIndex counts them.
struct PointOrder {
  const char* brief;
  const char* columns;
};
inline constexpr std::array<PointOrder, 4> kPointOrders = {{
    {"P, N, E, Z, D", "Point, Northing, Easting, Elevation, Description"},
    {"P, E, N, Z, D", "Point, Easting, Northing, Elevation, Description"},
    {"N, E, Z", "Northing, Easting, Elevation"},
    {"E, N, Z", "Easting, Northing, Elevation"},
}};

/// One thing the user can put in a turnover.
struct TurnoverRow {
  enum class Kind : std::uint8_t {
    Sheets,   ///< a drawing's layouts, plotted to one PDF
    Drawing,  ///< the DWG as it was last saved
    Points,   ///< the project's shared points, as a point file
    File,     ///< any other file the project lists
    Extra,    ///< a file from anywhere, added for this turnover only
  };
  Kind           kind = Kind::File;
  std::string    path;      ///< as the project lists it; absolute for Extra
  std::string    itemKind;  ///< in-project or a link
  std::string    name;      ///< for the list
  bool           include = false;
  bool           read = true;    ///< false until ReadTurnoverSheets has looked for sheets
  std::string    problem;        ///< why it cannot be handed over; empty when it can
  std::string    note;           ///< something to know about it
  std::uintmax_t sizeBytes = 0;
  std::size_t    points = 0;
  std::vector<std::string> sheets;   ///< layouts with something on them
  std::vector<char>        sheetOn;  ///< parallel to sheets
  std::vector<std::string> uses;     ///< files the drawing shows, as the project lists them
  std::string    absolute;  ///< on disk now
  std::string    zoneCode;  ///< Sheets, once read: the coordinate system saved in the drawing
  bool           localToGrid = false;  ///< Sheets, once read: drawn in local coordinates, with a conversion to grid

  bool Included() const;
};

/// What project \p projectUid can hand over: sheets, drawings, points, other files, in that order. Quick: no
/// drawing is opened, so the sheets are not known yet.
std::vector<TurnoverRow> ListTurnover(const AppCommandState& st, std::uint32_t projectUid);

/// A file from outside the project's list, for this turnover only.
TurnoverRow ExtraTurnoverRow(const std::string& path);

/// Opens the drawing of a Sheets row in a private copy and lists its sheets.
void ReadTurnoverSheets(const AppCommandState& st, std::uint32_t projectUid, TurnoverRow* row,
                        std::vector<std::string>& log);

struct TurnoverRequest {
  std::string              recipient;
  std::string              packageName;  ///< without ".zip"
  std::string              preset;
  std::string              preparedBy;  ///< who sends it, for the contents page; may be empty
  contentspdf::Image       logo;
  int                      pointLayout = 0;  ///< SurveyCsvLayoutFromUiIndex
  std::string              dateText;         ///< today, as the contents list says it
  std::int64_t             nowUnix = 0;
  std::vector<TurnoverRow> rows;
};

/// What a package is called after: the project's name and job number, made safe for a file name, and a date
/// as YYYY-MM-DD.
struct TurnoverNaming {
  std::string project, job, date;
};

/// Names the next package the way \p earlier (a package's name without ".zip") was named: the project, job
/// number and date in it become the new ones, and a "(2)" at its end goes. Empty when \p earlier says nothing
/// of its project, so it is no pattern for another one.
std::string TurnoverNameLike(const std::string& earlier, const TurnoverNaming& from, const TurnoverNaming& to);

/// Makes the package and its record. False, with \p err saying why and nothing left behind, when it cannot.
/// Open drawings are not touched; a drawing goes in as it was last saved. \p progress is told what is being
/// worked on.
bool CreateTurnover(AppCommandState& st, std::uint32_t projectUid, const TurnoverRequest& request,
                    const std::function<void(const std::string&)>& progress, projturn::Record* out,
                    std::string* err, std::vector<std::string>& log);

/// REQ-514: register an active project surface as an authoritative project data shortcut.
bool CreateSurfaceDataShortcut(AppCommandState& st, size_t surfaceIndex, std::vector<std::string>& log);
/// REQ-514: create a local read-only surface reference from a registered source drawing/surface ID.
bool CreateSurfaceReference(AppCommandState& st, const std::string& sourceDrawingRel,
                            std::uint64_t sourceSurfaceId,
                            const std::string& referenceName, std::vector<std::string>& log);
/// REQ-514: refresh saved references after a project drawing opens; missing sources retain last-good data.
void RefreshProjectSurfaceReferences(AppCommandState& st, std::uint32_t projectUid,
                                     std::vector<std::string>& log);

#pragma once

// REQ-378 (issue #696 P5) — Add Drawing to Project, without a window.
//
// Three steps, so the dialog can sit between them and a cancel at any point changes nothing:
//   1. PrepareAddDrawing  — reads the chosen DWG into a private copy of the app state and works out the
//                           preview (counts, mismatch, overrides). Reads only; nothing is written.
//   2. ChooseAddConvert   — (optional) converts that private copy to the project's coordinate system
//                           and units. Still nothing is written.
//   3. CommitAddDrawing   — writes the copy into the project's Drawings folder and its points into the
//                           database. The user's original is never opened for writing.

#include "CadCommands.hpp"
#include "ProjectSettings.hpp"
#include <GoSurvey/Survey/DrawingConversion.hpp>
#include "io/src/ProjectAddDrawing.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

struct AddDrawingPlan {
  std::uint32_t projectUid = 0;
  std::string   projectName;
  std::string   sourcePath;  ///< the drawing the user picked (UTF-8); never written
  /// Non-empty = the add cannot go ahead at all (unreadable drawing, read-only project, ...). REQ-201 text.
  std::string error;

  /// The drawing, loaded into a private state. Converted in place by ChooseAddConvert.
  std::unique_ptr<AppCommandState> drawing;

  std::vector<SurveyPoint> pointsWorld;  ///< its points, world coordinates, in the project's frame
  projadd::Summary         summary;

  // Mismatch (clause 5)
  geo::ConversionPlan      conversion;  ///< what differs; ok/error say whether Convert is possible
  std::vector<std::string> blockers;    ///< kinds of object Convert cannot move
  bool                     converted = false;

  /// Settings (REQ-375 names) where the drawing differs from the project's defaults: they become overrides.
  std::vector<std::string> overrides;

  /// Clause 2: the user's choice per conflicting number. A conflict with no entry is skipped.
  std::map<int, projadd::Choice> choices;

  /// True while a coordinate-system or unit mismatch stands between the drawing and the project.
  bool Blocked() const { return conversion.Needed() && !converted; }
  /// True when Convert can be offered (the transform is within tolerance and nothing stops it).
  bool CanConvert() const { return conversion.Needed() && !converted && conversion.ok && blockers.empty(); }
  /// What a converted copy leaves out ("4 feature lines, 1 surfaces"); empty when nothing. An unconverted copy keeps all.
  std::string ConversionLosses() const;
};

/// The two halves of step 1, for a caller that shows a drawing before its project exists (a new project,
/// below): read it once, then check it again each time the project's settings change.
bool LoadAddDrawing(const std::string& dwgPath, AddDrawingPlan* out, std::vector<std::string>& log);
bool CheckAddDrawing(const AppCommandState& st, std::uint32_t projectUid, AddDrawingPlan* plan);

/// Step 1. Never throws; a failure is in \p out->error.
void PrepareAddDrawing(const AppCommandState& st, std::uint32_t projectUid, const std::string& dwgPath,
                       AddDrawingPlan* out, std::vector<std::string>& log);

/// Step 2. Converts the plan's private copy to the project's coordinate system and units and refreshes
/// the preview. False (with \p plan.error untouched and a REQ-201 line in \p log) when it cannot.
bool ChooseAddConvert(const AppCommandState& st, AddDrawingPlan* plan, std::vector<std::string>& log);

/// What a commit did, for the dialog / log and the caller that opens the new tab.
struct AddDrawingResult {
  std::string        destPath;  ///< absolute path of the copy in the project (UTF-8)
  std::string        destRel;   ///< project-relative, e.g. "Drawings/EG.dwg"
  projadd::Outcome   outcome;
};

/// Step 3. Fails (false, reason in \p log, nothing changed) when the project is read-only or its
/// database is unavailable, the plan is still blocked, or the copy cannot be written. \p now is the
/// caller's monotonic clock in seconds (the database's debounced save).
bool CommitAddDrawing(AppCommandState& st, AddDrawingPlan& plan, double now, AddDrawingResult* out,
                      std::vector<std::string>& log);

// ---- A new project with the files the user already has (#1931, ProjectCreate.cpp) ----------------

/// One file on the New Project form.
struct NewProjectFile {
  enum class Kind : std::uint8_t { Drawing, Points, Pdf, PointCloud, Unsupported };
  enum class State : std::uint8_t {
    Ready,    ///< comes in as it is
    Changed,  ///< comes in, but not exactly as it is: the note says what differs
    Blocked,  ///< cannot come in; the note says why
  };
  std::string    path;  ///< UTF-8, absolute; only ever read
  Kind           kind = Kind::Unsupported;
  bool           include = true;
  State          state = State::Ready;
  std::string    note;  ///< one line for the user, set by CheckNewProjectFiles
  std::string    error;  ///< why it could not be read at all
  std::uintmax_t sizeBytes = 0;

  /// Points: which column is which (SurveyCsvLayoutFromUiIndex) and whether the first row is a heading.
  int                      pointLayout = 0;
  bool                     pointHeader = false;
  std::vector<SurveyPoint> points;  ///< world coordinates
  int                      badRows = 0;

  /// Drawings: loaded once, with the coordinate system and units it was drawn in.
  std::unique_ptr<AddDrawingPlan> drawing;
  std::string                     zoneCode;
  int                             insUnits = 0;
  bool                            usSurveyFoot = true;

  bool Blocks() const { return include && state == State::Blocked; }
};

/// Reads \p path for the form. A file that cannot be used comes back Blocked, never dropped.
NewProjectFile ReadNewProjectFile(const std::string& path, std::vector<std::string>& log);

/// Reads a point file again after its pointLayout or pointHeader was changed.
void ReadNewProjectPoints(NewProjectFile* file);

/// Sets every file's state and note for a project with these settings. The files are checked in order, as
/// they will be brought in: a point number an earlier file already uses gets a new number.
void CheckNewProjectFiles(const ProjectSettings& settings, std::vector<NewProjectFile>* files);

struct NewProjectRequest {
  std::string             parentFolder;  ///< UTF-8; the project gets its own folder in it
  std::string             name;
  gsproj::ProjectDetails  details;
  ProjectSettings         settings;
  std::string             settingsJson = "{}";  ///< the earlier project's settings text; members this version does not know are kept
};

/// Creates the project and copies the included files into it. All or nothing: on failure everything this call
/// wrote is removed, files that were already in the folder are left alone, \p err says why, and the files are
/// ready for another try. The originals are only read. \p progress (may be null) is told each file's index
/// before it is brought in. \p now is the caller's monotonic clock.
bool CreateNewProject(const NewProjectRequest& request, std::vector<NewProjectFile>* files, double now,
                      const std::function<void(std::size_t)>& progress, std::string* projectFile, std::string* err,
                      std::vector<std::string>& log);

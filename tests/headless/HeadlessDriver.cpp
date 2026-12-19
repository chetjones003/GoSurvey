// gosurvey_headless — the REQ-203 transcript driver.
//
// Executes transcripts through the same command entry points as the Qt editor. It creates no
// editor window; Qt's offscreen text layout supplies the annotation measurements used by the app.
// The grammar is documented in docs/fuzz-harness.md §2.

#include "CadCommands.hpp"
#include "QtText.hpp"
#include "viewport/CadRubberPreview.hpp"
#include "CadBlocks.hpp"
// CadCoord::WorldFromLocal, for EXPECT LINEXYZ (REQ-154) and EXPECT VERTEX / EXPECT ELEVATION
#include "CadCoordinateFrame.hpp"
#include "CadDynInput.hpp"
#include "DxfIo.hpp"
#include "DwgIo.hpp"
#include "GsIo.hpp"
#include "GsAnnotationJson.hpp"
#include "HeadlessFileDialogs.hpp"
#include "SurveyCsv.hpp"
#include "GoSurvey/Survey/SurveyPointRecords.hpp"
#include "TransformPreview.hpp"
#include "viewport/CadSnap.hpp"  // WorldToleranceFromPixels, for the GIZMO verb's screen-derived aperture
#include "ViewportPickPolicy.hpp"
#include "DocumentDiagnostics.hpp"


#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <algorithm>
#include <QGuiApplication>
#include <QCoreApplication>
#include <array>
#include <tuple>
#include <fstream>
#include <set>
#include <sstream>
#include <utility>
#include <string>
#include <vector>

namespace {

// ---------------------------------------------------------------------------
// Small text helpers. Deliberately local: a transcript is a test fixture, not a file format
// (docs/fuzz-harness.md §2), so its parsing has no business growing a shared utility.
// ---------------------------------------------------------------------------

std::string Trim(const std::string& s) {
  size_t b = 0;
  size_t e = s.size();
  while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r'))
    ++b;
  while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r'))
    --e;
  return s.substr(b, e - b);
}

std::string UpperAscii(std::string s) {
  for (char& c : s)
    if (c >= 'a' && c <= 'z')
      c = static_cast<char>(c - 'a' + 'A');
  return s;
}

/// Split off the first whitespace-delimited word, returning it and leaving the remainder in \p rest.
std::string FirstWord(const std::string& line, std::string* rest) {
  const size_t sp = line.find_first_of(" \t");
  if (sp == std::string::npos) {
    *rest = std::string();
    return line;
  }
  *rest = Trim(line.substr(sp + 1));
  return line.substr(0, sp);
}

/// `userPolylineOffsets` is CSR: polyline i spans [offsets[i], offsets[i+1]), so N polylines need
/// N+1 offsets. Counting the array directly is off by one — see docinvariants.cpp for the same note.
size_t PolylineCountOf(const AppCommandState& st) {
  return st.drawing.userPolylineOffsets.empty() ? 0 : st.drawing.userPolylineOffsets.size() - 1;
}

/// Escape a string for a JSON scalar. Small on purpose — the driver emits JSON, it does not parse it.
std::string JsonEscape(const std::string& s) {
  std::string o;
  o.reserve(s.size() + 8);
  for (char c : s) {
    switch (c) {
    case '"':  o += "\\\""; break;
    case '\\': o += "\\\\"; break;
    case '\n': o += "\\n";  break;
    case '\r': o += "\\r";  break;
    case '\t': o += "\\t";  break;
    default:
      if (static_cast<unsigned char>(c) < 0x20) {
        char buf[8];
        std::snprintf(buf, sizeof buf, "\\u%04x", c);
        o += buf;
      } else {
        o += c;
      }
    }
  }
  return o;
}

// ---------------------------------------------------------------------------
// Run state
// ---------------------------------------------------------------------------

struct Failure {
  std::string reason;   ///< "invariant" | "expect" | "parse" | "io"
  std::string detail;
  int stepIndex = -1;   ///< 0-based index of the executed step
  int sourceLine = -1;  ///< 1-based line in the transcript
};

struct Run {
  AppCommandState st;
  std::vector<std::string> log;
  std::filesystem::path outDir;
  int stepIndex = 0;
  bool checkEveryStep = true;
  std::vector<Failure> failures;

  /// Log length before the most recent CMD, so `EXPECT NOLOG` can ask what THAT command did and
  /// did not say. A whole-log search would be useless for it: a transcript that legitimately
  /// provokes a message once could never then assert its absence anywhere later, and NEW does not
  /// reset the log (nothing does).
  size_t logMarkBeforeLastCmd = 0;

  /// Log length before the current step, so a step's own output can be isolated (REQ-201 checks).
  size_t logMarkBeforeStep = 0;

  /// How many DISTINCT triangulations surface 0 has had, counted by watching its `shared_ptr` across
  /// frames (`EXPECT SURFACETINGEN`). A rebuild replaces the pointer wholesale (ADR-028 (a)), so a
  /// change here means a retriangulation happened and an unchanged value means one did not — which
  /// is REQ-070's "without rebuilding the triangulation", stated as something a transcript can fail.
  int surfaceTinGeneration = 0;
  /// Last HOVER position, so EXPECT PREVIEWBOUNDS can rebuild the rubber the viewport would draw.
  double hoverX = 0.0;
  double hoverY = 0.0;
  std::weak_ptr<const CadTin> lastSurfaceTin;
  bool sawSurfaceTin = false;

  /// The point prompt's dynamic input (REQ-354): the same model the viewport's boxes draw from.
  /// Fresh for each prompt — `dynLogMark` is the log length when it was last touched, so any
  /// command output in between (a point landing, ESC) starts the next DYN on new boxes.
  dyninput::Group dyn;
  bool dynActive = false;
  size_t dynLogMark = 0;
};

/// Bring the transcript's dynamic-input model up to the active prompt: new boxes when this is a new
/// prompt (anything was logged since the last DYN, or the opening layout changed), the current Z
/// visibility either way. False when the prompt has no point field group.
bool SyncDynInput(Run& run) {
  const CadDynInputPrompt dp = CadDynInputPromptFor(run.st);
  if (!dp.pointEntry || dp.ucsPolar)
    return false;
  if (!run.dynActive || run.dynLogMark != run.log.size() || dp.initialMode != run.dyn.initial) {
    dyninput::Reset(run.dyn, dp.initialMode, dp.showZ);
    run.dynActive = true;
    run.dynLogMark = run.log.size();
  }
  run.dyn.showZ = dp.showZ;
  return true;
}

/// Expand %OUT% to the run's temp directory. Transcripts must never write into the source tree
/// (CON-07 / REQ-200), and a fuzz run writes a lot of files.
std::string ExpandVars(const Run& run, const std::string& s) {
  // %OUT%  — this run's scratch directory.
  // %DATA% — the repository's `samples/` directory, so a transcript can name a fixture file
  //          without hard-coding whoever's checkout it was written in.
  const std::pair<const char*, std::string> vars[] = {
      {"%OUT%", run.outDir.string()},
      {"%DATA%", std::string(GOSURVEY_SAMPLES_DIR)},
  };
  std::string o = s;
  for (const auto& v : vars) {
    const std::string token = v.first;
    for (size_t p = o.find(token); p != std::string::npos; p = o.find(token, p)) {
      o.replace(p, token.size(), v.second);
      p += v.second.size();
    }
  }
  return o;
}

void Fail(Run& run, const char* reason, std::string detail, int sourceLine) {
  run.failures.push_back(Failure{reason, std::move(detail), run.stepIndex, sourceLine});
}

/// A signature that identifies WHICH DEFECT this is, stable across minimization.
///
/// Deliberately excludes the step index, the source line, and the numbers inside the detail string:
/// every one of those changes when a line is removed, and a signature that changes under
/// minimization makes the minimizer chase its own tail — each shrink looks like a different bug, so
/// nothing is ever removed. What remains is the failure class plus, for an invariant, its stable id.
std::string FailureSignature(const Run& run) {
  if (run.failures.empty())
    return "pass";
  const Failure& f = run.failures.front();

  // Details are written as "<kind>: <specifics>" — an invariant id, or the EXPECT check that fired.
  // Keep the kind, drop the specifics: the kind identifies the defect and survives minimization,
  // while the specifics carry indices and byte offsets that shift as lines are removed.
  //
  // The reason alone is too coarse to deduplicate on. Every EXPECT failure would share the
  // signature "expect", so two unrelated defects found in one run would look like one, and the
  // second would be silently discarded as a duplicate — a fuzzer losing findings without saying so.
  const size_t colon = f.detail.find(':');
  if (colon != std::string::npos && colon > 0)
    return f.reason + "|" + f.detail.substr(0, colon);
  return f.reason;
}

/// Run the invariant set and record every violation as a failure.
void CheckInvariants(Run& run, int sourceLine) {
  std::vector<InvariantViolation> v;
  CheckDocumentInvariants(CaptureDocumentDiagnosticSnapshot(run.st), &v);
  for (const InvariantViolation& iv : v)
    Fail(run, "invariant", std::string(iv.name) + ": " + iv.detail, sourceLine);
}

/// What the application's frame loop does to the document between user actions, minus the drawing.
/// EnsureEntityIds is the load-bearing part: main.cpp calls it every frame (main.cpp:518) before
/// anything can save or reference an entity, so a driver that skipped it would present every
/// freshly created entity as id-less and diverge from the GUI on the first save.
void TickFrame(Run& run) {
  EnsureEntityIds(run.st);
  // The surface display-geometry cache (ADR-036 (e)), in the same order main.cpp's frame loop runs
  // it: after ids, because it is keyed on them. TickSurfaceRebuilds is deliberately NOT called here —
  // see the req069 transcript's header on why this driver uses the synchronous SURFACEREBUILD.
  RefreshSurfaceDisplayGeometry(run.st);
  // The solid tessellation cache (REQ-313), in main.cpp's own order — right after the surface
  // refresh. Running it here is what lets a transcript assert the CACHE rather than only the
  // document: "tessellation is cached" and "a solid is drawn" are claims about this call's output,
  // and without it the driver would only ever see solids that exist and never solids that draw.
  RefreshSolidDisplayGeometry(run.st);

  // Watch surface 0's triangulation identity, for EXPECT SURFACETINGEN. Compared with
  // `owner_before`-free pointer equality against a locked weak_ptr rather than by holding a
  // shared_ptr: keeping one alive here would pin a superseded triangulation for the whole run and
  // change the very lifetime the assertion is about.
  const std::shared_ptr<const CadTin> tin =
      run.st.drawing.cadSurfaces.empty() ? nullptr : run.st.drawing.cadSurfaces[0].tin;
  if (!run.sawSurfaceTin || run.lastSurfaceTin.lock() != tin) {
    if (tin || run.sawSurfaceTin)
      ++run.surfaceTinGeneration;
    run.lastSurfaceTin = tin;
    run.sawSurfaceTin = true;
  }
}

/// Segment count of one of surface 0's cached display buffers (REQ-070 / ADR-036 (e)).
///
/// Reached through the surface's stable id, exactly as the drawing code does, so a transcript that
/// erases a surface and asserts what the surviving one draws is testing the real lookup rather than
/// an array position that happens to line up.
size_t SurfaceCacheSegs(const AppCommandState& st,
                        std::vector<float> AppCommandState::SurfaceDisplayCacheEntry::*member) {
  if (st.drawing.cadSurfaces.empty() || st.drawing.cadSurfaceAttrs.empty())
    return 0;
  const std::uint64_t id = st.drawing.cadSurfaceAttrs[0].id;
  if (id == 0)
    return 0;
  for (const auto& e : st.surfaceDisplayCache)
    if (e.surfaceId == id)
      return (e.*member).size() / 6;
  return 0;
}

/// Total REQ-072 band-fill triangles across every bucket of surface 0's cache entry (its per-band
/// buffers plus the "unbanded" overflow bucket — `bandTriangleBuffers`, `CadCommands.hpp`). One count
/// across all buckets, because EXPECT is asking "how much banded geometry exists", not which band it
/// landed in — the per-band split is what the Analysis tab's colours are for, not this driver.
size_t SurfaceCacheBandTriCount(const AppCommandState& st) {
  if (st.drawing.cadSurfaces.empty() || st.drawing.cadSurfaceAttrs.empty())
    return 0;
  const std::uint64_t id = st.drawing.cadSurfaceAttrs[0].id;
  if (id == 0)
    return 0;
  for (const auto& e : st.surfaceDisplayCache)
    if (e.surfaceId == id) {
      size_t floats = 0;
      for (const auto& buf : e.bandTriangleBuffers)
        floats += buf.size();
      return floats / 9;
    }
  return 0;
}

/// Total REQ-072 slope-arrow line segments across every bucket of surface 0's cache entry
/// (`arrowLineBuffers`) — shaft plus both head barbs count as three segments per arrow
/// (`BuildSurfaceAnalysisGeometry`, `CadCommands.cpp`).
size_t SurfaceCacheArrowSegCount(const AppCommandState& st) {
  if (st.drawing.cadSurfaces.empty() || st.drawing.cadSurfaceAttrs.empty())
    return 0;
  const std::uint64_t id = st.drawing.cadSurfaceAttrs[0].id;
  if (id == 0)
    return 0;
  for (const auto& e : st.surfaceDisplayCache)
    if (e.surfaceId == id) {
      size_t floats = 0;
      for (const auto& buf : e.arrowLineBuffers)
        floats += buf.size();
      return floats / 6;
    }
  return 0;
}

/// Do the drawing's polylines carry EXACTLY the segments the surface display cache is showing as
/// contours? (REQ-071's first acceptance condition, ADR-036 (f).)
///
/// This is the assertion the whole extraction rests on: "extraction produces polylines at exactly the
/// displayed contour elevations". It is checked by comparing the two things the requirement says must
/// be equal — the cache's own contour buffers and the polylines EXTRACT created — rather than by
/// re-deriving an expectation, which would only prove the test agrees with itself.
///
/// Both sides are reduced to a sorted multiset of segments, so traversal order and which contour a
/// segment came from are deliberately not part of the comparison; only the geometry is. Equality is
/// EXACT, not toleranced: both sides are float copies of the same doubles out of one pure function,
/// so anything other than bit equality means they did not come from the same generation.
///
/// **Assumes every polyline in the drawing came from EXTRACT** — true in the transcript that uses it,
/// which starts from a drawing with none.
bool ExtractedContoursMatchDisplay(const AppCommandState& st) {
  using Seg = std::array<float, 6>;
  const auto canon = [](float ax, float ay, float az, float bx, float by, float bz) {
    // Endpoint order is not meaningful — one side may walk a contour the other way — so each segment
    // is stored with its lexicographically smaller end first.
    const bool swap = std::tie(bx, by, bz) < std::tie(ax, ay, az);
    return swap ? Seg{bx, by, bz, ax, ay, az} : Seg{ax, ay, az, bx, by, bz};
  };

  std::vector<Seg> shown;
  for (const auto& e : st.surfaceDisplayCache) {
    for (const std::vector<float>* buf : {&e.minorContours, &e.majorContours}) {
      for (size_t i = 0; i + 5 < buf->size(); i += 6)
        shown.push_back(canon((*buf)[i], (*buf)[i + 1], (*buf)[i + 2], (*buf)[i + 3], (*buf)[i + 4],
                              (*buf)[i + 5]));
    }
  }

  std::vector<Seg> baked;
  const size_t plCount = PolylineCountOf(st);
  for (size_t p = 0; p < plCount; ++p) {
    const int b = st.drawing.userPolylineOffsets[p];
    const int e = st.drawing.userPolylineOffsets[p + 1];
    const auto vx = [&](int v, int c) {
      return static_cast<float>(st.drawing.userPolylineVerts[static_cast<size_t>(v) * 3 + c]);
    };
    for (int v = b; v + 1 < e; ++v)
      baked.push_back(canon(vx(v, 0), vx(v, 1), vx(v, 2), vx(v + 1, 0), vx(v + 1, 1), vx(v + 1, 2)));
    // A closed polyline's closing segment is implied, exactly as the display buffer's is.
    if (e - b > 2 && p < st.drawing.userPolylineClosed.size() && st.drawing.userPolylineClosed[p])
      baked.push_back(canon(vx(e - 1, 0), vx(e - 1, 1), vx(e - 1, 2), vx(b, 0), vx(b, 1), vx(b, 2)));
  }

  if (shown.empty() || shown.size() != baked.size())
    return false;
  std::sort(shown.begin(), shown.end());
  std::sort(baked.begin(), baked.end());
  return shown == baked;
}

/// True when a point file's first row is a header (`P,N,E,Z,D`) rather than data.
///
/// Decided by the first cell alone: a point number is always a number, and a header's first column
/// never is. That is the whole rule — a point file has no format marker to consult.
bool FirstRowLooksLikeHeader(const std::string& path) {
  std::ifstream f(path);
  std::string line;
  if (!f || !std::getline(f, line))
    return false;
  const std::string cell = Trim(line.substr(0, line.find_first_of(",; \t")));
  if (cell.empty())
    return false;
  const char c = cell[0];
  return !(c == '-' || c == '+' || c == '.' || (c >= '0' && c <= '9'));
}

// ---------------------------------------------------------------------------
// Step execution
// ---------------------------------------------------------------------------

bool ExecuteStep(Run& run, const std::string& raw, int sourceLine) {
  std::string rest;
  const std::string verbRaw = FirstWord(raw, &rest);
  const std::string verb = UpperAscii(verbRaw);

  run.logMarkBeforeStep = run.log.size();

  if (verb == "NEW") {
    run.st = AppCommandState{};
    run.st.measureAnnotationText = MeasureQtText;
    LoadBundledBlockLibrary(run.st, run.log);
    run.log.push_back("[driver] NEW");
  } else if (verb == "SPACE") {
    // SPACE PAPER | SPACE MODEL — switch the active space, so a transcript can exercise the
    // paper-space half of a command (REQ-037 / REQ-039).
    //
    // This is the ONE thing a transcript could not previously reach. Switching layouts is UI-only
    // in the shipped app — the layout tab (`CadUi.cpp`) and the MODEL/PAPER status button are its
    // only callers, and there is no command-line verb for it — so every paper-space acceptance
    // condition was manual-test-only. `SetActiveSpace` is the same entry point those buttons call,
    // so this reaches paper space the way the GUI does rather than by setting the field directly.
    //
    // PAPER creates a layout on first use, mirroring ToggleModelPaperSpace's own "create one on
    // first switch so PAPER has somewhere to go".
    const std::string which = UpperAscii(Trim(rest));
    if (which == "PAPER") {
      if (run.st.drawing.paperLayouts.empty())
        AddPaperLayout(run.st);
      SetActiveSpace(run.st, 0);
      run.log.push_back("[driver] SPACE PAPER");
    } else if (which == "MODEL") {
      SetActiveSpace(run.st, kModelSpaceIndex);
      run.log.push_back("[driver] SPACE MODEL");
    } else {
      Fail(run, "parse", "SPACE expects PAPER or MODEL, got: " + rest, sourceLine);
      return false;
    }
  } else if (verb == "OPEN") {
    const std::string path = ExpandVars(run, rest);
    if (!OpenDrawingDocument(run.st, path.c_str(), run.log)) {
      Fail(run, "io", "OPEN failed: " + path, sourceLine);
      return false;
    }
  } else if (verb == "SAVEAS" && rest.rfind("REFUSED ", 0) == 0) {
    // SAVEAS REFUSED <path> (#1193): the save must be refused and leave <path> exactly as it was —
    // absent stays absent, existing bytes stay byte for byte. The run continues, so a transcript can
    // go on to assert the refusal message and that saving works again once the mode is left.
    const std::string path = ExpandVars(run, rest.substr(8));
    auto snapshot = [&path](bool& exists) {
      std::ifstream f(path, std::ios::binary);
      exists = static_cast<bool>(f);
      return exists ? std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>())
                    : std::string();
    };
    bool existedBefore = false;
    const std::string before = snapshot(existedBefore);
    if (SaveDrawingDocument(run.st, path.c_str(), run.log)) {
      Fail(run, "expect", "SAVEAS REFUSED: the save succeeded: " + path, sourceLine);
      return false;
    }
    // Refused for the right reason: the drawing-save guard, not a bad path or a writer error.
    const char* refusal = DrawingSaveRefusal(run.st);
    if (refusal == nullptr || run.log.empty() || run.log.back() != refusal) {
      Fail(run, "expect", "SAVEAS REFUSED: the save failed, but not with the drawing-save refusal: " + path,
           sourceLine);
      return false;
    }
    bool existsAfter = false;
    const std::string after = snapshot(existsAfter);
    if (existsAfter != existedBefore || after != before) {
      Fail(run, "expect", "SAVEAS REFUSED: the refused save changed " + path, sourceLine);
      return false;
    }
  } else if (verb == "SAVEAS") {
    const std::string path = ExpandVars(run, rest);
    if (!SaveDrawingDocument(run.st, path.c_str(), run.log)) {
      Fail(run, "io", "SAVEAS failed: " + path, sourceLine);
      return false;
    }
  } else if (verb == "EXPORT" || verb == "IMPORT") {
    // EXPORT <FORMAT> <path> / IMPORT <FORMAT> <path> — the interchange formats, as distinct from
    // OPEN/SAVEAS which are the drawing's own DWG file with embedded GoSurvey payload. Two words rather than an `EXPORTDXF` verb so
    // the parser-fuzzing stage can add GLTF and STL without inventing a verb each
    // (docs/fuzz-harness.md §8 stage 6).
    //
    // These are what make REQ-204's `dxf-export-stable` oracle expressible in a transcript, and
    // therefore reachable by the minimizer, which is the property that decides whether a finding
    // arrives as a reproducer or as a seed number.
    std::string pathRaw;
    const std::string fmt = UpperAscii(FirstWord(rest, &pathRaw));
    const std::string path = ExpandVars(run, Trim(pathRaw));
    if (path.empty()) {
      Fail(run, "parse", verb + " " + fmt + " needs a path", sourceLine);
      return false;
    }
    if (fmt == "POINTS") {
      // IMPORT POINTS <path> — a survey point file (REQ-041 / REQ-083), which is how survey label
      // geometry actually comes into a drawing.
      //
      // This is the one place the driver does NOT go through the command line, and the reason is
      // that there is no command line to go through: IMPORTPOINTS only raises the import window,
      // and the GUI's Import button is what fills these three fields and calls the importer. The
      // driver sets exactly those fields and calls exactly that function, so the path under test is
      // still the user's path — the window is a form, not logic.
      // EXPORT POINTS drives the real SurveyCsvExportFile the same way the Export points panel
      // does: set the fields its widgets bind to, then call it. DrawExportPointsPanel is the same
      // shape as the import one — a path box, a column-order combo, a header checkbox and a button
      // whose whole body is this call — so the argument above applies unchanged, and refusing only
      // this direction made the CSV round trip inexpressible as a transcript.
      //
      // surveyExportCsvWriteHeader keeps its AppCommandState default deliberately, so a transcript
      // exercises the file a user actually gets rather than a driver-only variant.
      if (verb == "EXPORT") {
        std::snprintf(run.st.surveyExportCsvPath, sizeof run.st.surveyExportCsvPath, "%s", path.c_str());
        run.st.surveyExportCsvLayoutIdx = 0;  // P,N,E,Z,D — the panel default
        if (!SurveyCsvExportFile(run.st, run.log)) {
          Fail(run, "io", "EXPORT POINTS failed: " + path, sourceLine);
          return false;
        }
      } else {
        std::snprintf(run.st.surveyImportCsvPath, sizeof run.st.surveyImportCsvPath, "%s", path.c_str());
        run.st.surveyImportCsvLayoutIdx = 0;  // P,N,E,Z,D — the layout every samples/ point file uses
        // Skip a header row if there is one. The importer would otherwise reject it as an unparsable
        // row and say so, which is correct behavior but reads as a failure in a transcript log.
        run.st.surveyImportCsvSkipFirstRow = FirstRowLooksLikeHeader(path);
        if (!SurveyCsvImportFile(run.st, run.log)) {
          Fail(run, "io", "IMPORT POINTS failed: " + path, sourceLine);
          return false;
        }
      }
    } else if (fmt == "DXF") {
      const bool ok = (verb == "EXPORT") ? ExportDxfFile(run.st, path.c_str(), run.log)
                                         : ImportDxfFile(run.st, path.c_str(), run.log);
      if (!ok) {
        Fail(run, "io", verb + " " + fmt + " failed: " + path, sourceLine);
        return false;
      }
    } else {
      Fail(run, "parse", verb + ": unsupported format " + fmt + " (expected DXF or POINTS)",
           sourceLine);
      return false;
    }
  } else if (verb == "DIALOG") {
    std::string arg;
    const std::string kind = UpperAscii(FirstWord(rest, &arg));
    if (kind == "CANCEL") {
      headless::QueueDialogCancel();
    } else if (kind == "OPEN" || kind == "SAVE") {
      headless::QueueDialogAnswer(ExpandVars(run, arg));
    } else {
      Fail(run, "parse", "DIALOG expects OPEN <path> | SAVE <path> | CANCEL, got: " + rest,
           sourceLine);
      return false;
    }
  } else if (verb == "CMD") {
    run.logMarkBeforeLastCmd = run.log.size();
    // `CMD` with no argument is a bare Enter, which is how half the commands terminate — an empty
    // argument is meaningful here, never a no-op.
    char buf[1024];
    const std::string text = ExpandVars(run, rest);
    if (text.size() + 1 > sizeof buf) {
      Fail(run, "parse", "CMD argument longer than the command buffer", sourceLine);
      return false;
    }
    std::memcpy(buf, text.c_str(), text.size() + 1);
    ProcessCommandLineSubmit(buf, static_cast<int>(sizeof buf), run.st, run.log);
    // A command may raise `pendingZoomExtents`, which the app consumes on its NEXT FRAME. The
    // driver has no frames, so consume it here — otherwise a transcript would assert against a flag
    // that never got acted on, which looks like a pass and proves nothing.
    //
    // Zero framebuffer size is honest, not a fudge: `ProcessPendingViewportZoom` early-returns on it
    // for every case whose camera is the WINDOW's (TASK-113 DEBT-1, still open). The REQ-123
    // floating-viewport case runs above that guard because its aspect is the viewport's rect on the
    // sheet, so it needs no framebuffer — which is exactly why it is the one zoom behaviour a
    // transcript can drive end to end.
    ProcessPendingViewportZoom(run.st, nullptr, nullptr, nullptr, 0, 0, 1.f, run.log);
  } else if (verb == "DYN" || verb == "DYNKEY") {
    // DYN <text>                  — type into the point prompt's dynamic input (REQ-354)
    // DYNKEY TAB | BACKSPACE | ENTER
    //
    // GitHub issue #564 section 5 asks for "headless transcript coverage for each mode's parse, so
    // the field labelling and the parse cannot drift apart". These drive the dyninput model the
    // viewport draws its boxes from — keystroke for keystroke — and ENTER submits the text that
    // model composes through the ordinary command line, so `EXPECT DYNLABELS` and the geometry
    // assertions that follow are checking one thing. The live cursor is the last HOVER.
    if (!SyncDynInput(run)) {
      Fail(run, "state", verb + ": the active prompt has no point dynamic input", sourceLine);
      return false;
    }
    const auto takeFocus = [&run]() {
      if (run.dyn.requestFocus >= 0) {
        run.dyn.focus = run.dyn.requestFocus;
        run.dyn.requestFocus = -1;
      }
    };
    if (verb == "DYN") {
      dyninput::TypeText(run.dyn, ExpandVars(run, rest));
    } else {
      const std::string key = UpperAscii(Trim(rest));
      if (key == "TAB") {
        run.dyn.focus = (run.dyn.focus + 1) % dyninput::FieldCount(run.dyn);
      } else if (key == "BACKSPACE") {
        dyninput::Field& f = run.dyn.f[static_cast<size_t>(run.dyn.focus)];
        if (!f.locked) {
          dyninput::BackspaceAtEmpty(run.dyn, run.dyn.focus);
        } else {
          std::string shorter = f.text;
          shorter.pop_back();
          dyninput::EditText(run.dyn, run.dyn.focus, shorter);
        }
      } else if (key == "ENTER") {
        const CadDynInputPrompt dp = CadDynInputPromptFor(run.st);
        double cwx = 0.0, cwy = 0.0;
        CadCoord::WorldFromLocal(run.st, static_cast<float>(run.hoverX), static_cast<float>(run.hoverY), &cwx, &cwy);
        const double cwz = ucs::WorkPlaneZAt(CadActiveWorkPlane(run.st), run.hoverX, run.hoverY);
        const dyninput::Live live = CadDynInputLive(run.st, dp, run.dyn.mode, cwx, cwy, cwz);
        const std::string text = dyninput::Compose(run.dyn, live, dp.directDistance);
        run.dynActive = false;
        run.logMarkBeforeLastCmd = run.log.size();
        char buf[1024];
        std::snprintf(buf, sizeof buf, "%s", text.c_str());
        ProcessCommandLineSubmit(buf, static_cast<int>(sizeof buf), run.st, run.log);
        return true;
      } else {
        Fail(run, "parse", "DYNKEY expects TAB, BACKSPACE or ENTER, got: " + rest, sourceLine);
        return false;
      }
    }
    takeFocus();
    run.dynLogMark = run.log.size();
  } else if (verb == "PICK") {
    std::istringstream is(rest);
    // Double, as SubmitViewportPick takes them: a float pick near a typed point lands ~1e-6 off it
    // and only agreed with float-rounded drafting by accident (issue #1809).
    double x = 0.0;
    double y = 0.0;
    if (!(is >> x >> y)) {
      Fail(run, "parse", "PICK expects two world coordinates, got: " + rest, sourceLine);
      return false;
    }
    // The two optional flags are SubmitViewportPick's own parameters, named after what they do
    // rather than after the keys that happen to produce them in the GUI — a transcript saying
    // "SHIFT" would be asserting a key binding, which is not what the driver controls.
    std::string mod;
    bool windowSelectionSubtract = false;
    bool fenceLeftToRightWindowMode = false;
    while (is >> mod) {
      const std::string m = UpperAscii(mod);
      if (m == "SUBTRACT")
        windowSelectionSubtract = true;
      else if (m == "CROSSING")
        fenceLeftToRightWindowMode = true;
      else {
        Fail(run, "parse", "PICK: unknown modifier " + mod + " (expected SUBTRACT or CROSSING)",
             sourceLine);
        return false;
      }
    }
    SubmitViewportPick(run.st, x, y, run.log, windowSelectionSubtract, fenceLeftToRightWindowMode);
  } else if (verb == "CLICK" || verb == "CLICKUCS") {
    // CLICK <x> <y> [SUBTRACT] [CROSSING] — a viewport click routed the way the GUI routes it.
    //
    // TASK-099. PICK above hands its coordinates straight to SubmitViewportPick, which skips the
    // one layer that decides whether a click reaches the command at all. That layer used to be an
    // inline whitelist in src/ui/CadUi.cpp, and a command missing from it silently discarded every
    // click — RECT, then FEATURELINE, then all five of REQ-103's MIRROR/LENGTHEN/EXTEND/BREAK/
    // STRETCH shipped that way, with green PICK-based transcripts the whole time.
    //
    // CLICK asks ViewportClickRouteFor the same question DrawDrawingViewport asks, then acts on the
    // answer. A command the UI does not route now fails its transcript instead of quietly passing.
    std::istringstream is(rest);
    float x = 0.f;
    float y = 0.f;
    if (!(is >> x >> y)) {
      Fail(run, "parse", "CLICK expects two world coordinates, got: " + rest, sourceLine);
      return false;
    }
    // An optional third coordinate: see the solid-pick note below for what it is for.
    float clickZ = 0.f;
    bool clickHasZ = false;
    {
      const std::streampos save = is.tellg();
      if (is >> clickZ) {
        clickHasZ = true;
      } else {
        is.clear();
        if (save != std::streampos(-1))
          is.seekg(save);
      }
    }
    if (verb == "CLICKUCS") {
      // CLICKUCS <u> <v> - a viewport click at (u, v) in the ACTIVE UCS XY plane (REQ-312).
      //
      // CLICK and PICK hand storage coordinates straight through, which cannot express a click on
      // a TILTED work plane at all: the GUI resolves one by intersecting the cursor ray with that
      // plane and publishing the hit point's own Z (AppCommandState::resolvedPointZ), and a pair
      // of storage X/Y carries none of that. On a VERTICAL work plane it is not even well posed:
      // two points on a wall share an (x, y) and differ only in height. So this states the pick
      // where the user actually made it, in the plane being drawn on. Under the WCS it is CLICK.
      const ray3d::Vec3 world =
          ucs::UcsToWorld(run.st.activeUcs, {static_cast<double>(x), static_cast<double>(y), 0.0});
      CadCoord::LocalFromWorld(run.st, world.x, world.y, &x, &y);
      run.st.resolvedPointZValid = true;
      run.st.resolvedPointZ = static_cast<float>(world.z);
    }
    std::string mod;
    bool windowSelectionSubtract = false;
    bool fenceLeftToRightWindowMode = false;
    while (is >> mod) {
      const std::string m = UpperAscii(mod);
      if (m == "SUBTRACT")
        windowSelectionSubtract = true;
      else if (m == "CROSSING")
        fenceLeftToRightWindowMode = true;
      else {
        Fail(run, "parse", "CLICK: unknown modifier " + mod + " (expected SUBTRACT or CROSSING)",
             sourceLine);
        return false;
      }
    }
    switch (ViewportClickRouteFor(run.st)) {
    case ViewportClickRoute::RawEntityPick:
    case ViewportClickRoute::SnappedPointPick:
      // The GUI's raw-vs-snapped distinction is an OSNAP adjustment, and a transcript has no
      // OSNAP — both land on the coordinates the transcript named. What CLICK is testing here is
      // that the command is routed AT ALL.
      //
      // A prompted solid command reads the cursor through `CadResolveSolidPick` rather than from the
      // click coordinates directly — a radius is a distance, a height is a closest approach — so the
      // same resolution the viewport performs each frame is performed here first. Doing it in the
      // driver rather than duplicating the arithmetic in a verb is the point: a test that resolved
      // the pick its own way would be a test of its own arithmetic.
      if (run.st.active == AppCommandState::Kind::Solid) {
        double z = ucs::WorkPlaneZAt(CadActiveWorkPlane(run.st), static_cast<double>(x),
                                     static_cast<double>(y));
        // An explicit third coordinate aims the ray at a point OFF the work plane, which is the only
        // way a transcript can say "point at the spot 25 feet up the axis". A height is the closest
        // approach between the cursor ray and that axis, so aiming at a plan XY resolves to whatever
        // height that sight line happens to cross — geometrically right, and impossible to write an
        // expectation for.
        if (clickHasZ)
          z = static_cast<double>(clickZ);
        const ray3d::Ray* rayPtr = nullptr;
        ray3d::Ray camRay;
        if (!CadViewIsPlan(run.st) && run.st.uiViewportWidthPx > 0.f) {
          // Off plan view a height IS pickable, and it needs the ray the camera would cast. Aimed
          // at the cursor point itself, which is what the viewport's own ray does.
          const Camera cam = CadViewCamera(run.st);
          float sx = 0.f, sy = 0.f;
          cam.WorldToScreen(static_cast<double>(x), static_cast<double>(y), z, run.st.uiViewportWidthPx,
                            run.st.uiViewportHeightPx, &sx, &sy);
          camRay = cam.ScreenRay(sx, sy, run.st.uiViewportWidthPx, run.st.uiViewportHeightPx);
          rayPtr = &camRay;
        }
        CadResolveSolidPick(run.st, ray3d::Vec3{static_cast<double>(x), static_cast<double>(y), z}, rayPtr);
        SubmitViewportPick(run.st, x, y, run.log);
      } else if (ViewportClickRouteFor(run.st) == ViewportClickRoute::RawEntityPick && clickHasZ &&
                !CadViewIsPlan(run.st) && run.st.uiViewportWidthPx > 0.f) {
        // issue #373 follow-up: an explicit third coordinate on a RawEntityPick CLICK (FILLET,
        // OFFSET, LENGTHEN, EXTEND, BREAK, ...) is the one way a transcript can name a point OFF
        // the current work plane and still exercise the same camera-ray hit-test the real viewport
        // performs for an orbited/ortho non-plan view — mirrors the CadResolveSolidPick ray build
        // just above, aimed at (x, y, clickZ) instead of the work plane's own Z.
        const Camera cam = CadViewCamera(run.st);
        float sx = 0.f, sy = 0.f;
        cam.WorldToScreen(static_cast<double>(x), static_cast<double>(y), static_cast<double>(clickZ),
                          run.st.uiViewportWidthPx, run.st.uiViewportHeightPx, &sx, &sy);
        const ray3d::Ray camRay = cam.ScreenRay(sx, sy, run.st.uiViewportWidthPx, run.st.uiViewportHeightPx);
        SubmitViewportPick(run.st, x, y, run.log, false, false, &camRay);
      } else {
        SubmitViewportPick(run.st, x, y, run.log);
      }
      break;
    // REQ-342 — SECTIONPLANE's face pick. Needs its own case here for the reason this whole verb
    // exists: a route with no case falls out of the switch doing nothing, and MSVC's /W4 does not
    // include the unhandled-enumerator warning, so the transcript would pass while the command did
    // nothing at all.
    //
    // The third coordinate is not optional in practice. A face is a 3D thing: aiming at a plan
    // (x, y) sends the ray down through the solid and takes whichever face it meets first, which
    // for a box viewed from above is always the top. `CLICK x y z` aims at the actual point, so a
    // transcript can say "the north face" and mean it.
    case ViewportClickRoute::SubObjectFacePick: {
      const double aimZ = clickHasZ ? static_cast<double>(clickZ)
                                    : ucs::WorkPlaneZAt(CadActiveWorkPlane(run.st),
                                                        static_cast<double>(x), static_cast<double>(y));
      // A projection needs a viewport size, and a transcript has no window — the same definite one
      // SUBOBJECT and VIEWANGLES use, so the ray is the CAMERA's own rather than a synthetic
      // axis-aligned one no viewport would ever cast.
      if (run.st.uiViewportWidthPx <= 0.f || run.st.uiViewportHeightPx <= 0.f) {
        run.st.uiViewportWidthPx = 1200.f;
        run.st.uiViewportHeightPx = 700.f;
      }
      const Camera cam = CadViewCamera(run.st);
      float sx = 0.f, sy = 0.f;
      cam.WorldToScreen(static_cast<double>(x), static_cast<double>(y), aimZ,
                        run.st.uiViewportWidthPx, run.st.uiViewportHeightPx, &sx, &sy);
      const ray3d::Ray faceRay = cam.ScreenRay(sx, sy, run.st.uiViewportWidthPx, run.st.uiViewportHeightPx);
      solidpick::Tolerance faceTol;
      faceTol.vertex = static_cast<double>(CadOffsetEntityPickTolWorld(run.st));
      faceTol.edge = faceTol.vertex;
      (void)SubmitSectionPlaneFacePick(run.st, faceRay, faceTol, run.log);
      break;
    }
    case ViewportClickRoute::SelectionBox:
    case ViewportClickRoute::IdleSelection:
    case ViewportClickRoute::SelectionAccumulate:
      // Arm the first corner or close the box, exactly as the viewport does. The anchor fields are
      // written directly for the same reason BOX writes them: BeginSelectionBoxCorner also takes
      // screen coordinates, and a transcript has no screen.
      //
      // SelectionAccumulate's OTHER behavior — a click that lands on an entity toggles just that
      // one entity instead of arming a box corner — is screen-space picking (PickClosestCadEntity
      // et al., driven by pixel coordinates CadUi.cpp derives from the real viewport) with no
      // headless equivalent, the same reason idle click-select has none either (see
      // ViewportClickRoute::IdleSelection above). CLICK here always behaves like a fence corner;
      // covering entity click-select needs a manual GUI pass.
      if (!run.st.selBoxWaitingSecond) {
        run.st.selBoxWaitingSecond = true;
        run.st.selBoxAnchorX = x;
        run.st.selBoxAnchorY = y;
        // CLICKUCS resolved a point on a (possibly tilted) work plane and published its Z through
        // resolvedPointZ; carry it so a STRETCH crossing box drawn on that plane can be projected
        // back onto it (REQ-329 increment 4). Plain CLICK leaves resolvedPointZ untouched, so this
        // is a no-op (Z 0) there — matching the pre-existing behaviour.
        if (verb == "CLICKUCS")
          run.st.selBoxAnchorZ = run.st.resolvedPointZ;
      } else {
        if (verb == "CLICKUCS")
          run.st.uiCursorWorldZ = run.st.resolvedPointZ;
        SubmitViewportPick(run.st, x, y, run.log, windowSelectionSubtract, fenceLeftToRightWindowMode);
      }
      break;
    case ViewportClickRoute::TrimPick:
      // Same fixed world tolerance TRIMPICK uses, and for the same reason (no viewport height to
      // derive one from). CLICK subsumes TRIMPICK; TRIMPICK stays for the transcripts using it.
      SubmitTrimViewportPick(run.st, x, y, 1.f, run.log);
      break;
    case ViewportClickRoute::HatchPick:
      // HATCH (REQ-043): route through HatchSession::onViewportPick so trace, commit, and session
      // teardown stay identical across Qt and headless runs.
      SubmitViewportPick(run.st, x, y, run.log);
      break;
    case ViewportClickRoute::PdfAttachInsertPoint:
      // PDFATTACH's insertion point is a plain coordinate, handed to the same entry point the GUI
      // uses. No snapping is applied here for the same reason PICK applies none: a transcript has no
      // viewport from which to derive a screen-space tolerance.
      SubmitPdfAttachInsertPoint(run.st, static_cast<float>(x), static_cast<float>(y), run.log);
      break;
    case ViewportClickRoute::InsertBlockPick:
      SubmitInsertBlockPick(run.st, x, y, clickHasZ ? clickZ : 0.f, run.log);
      break;
    // 3DMOVE / 3DROTATE / 3DSCALE past their selection step (GitHub issue #564): the click goes to
    // `SubmitGizmoClick` along the camera's ray at (x, y, z), as the viewport sends it. GIZMO
    // GRAB/DROP say which gesture they mean; CLICK proves the route reaches the gizmo at all.
    case ViewportClickRoute::GizmoHandlePick: {
      if (run.st.uiViewportWidthPx <= 0.f || run.st.uiViewportHeightPx <= 0.f) {
        run.st.uiViewportWidthPx = 1200.f;
        run.st.uiViewportHeightPx = 700.f;
      }
      const Camera gCam = CadViewCamera(run.st);
      float gsx = 0.f, gsy = 0.f;
      gCam.WorldToScreen(static_cast<double>(x), static_cast<double>(y),
                         static_cast<double>(clickHasZ ? clickZ : 0.f), run.st.uiViewportWidthPx,
                         run.st.uiViewportHeightPx, &gsx, &gsy);
      const ray3d::Ray gRay =
          gCam.ScreenRay(gsx, gsy, run.st.uiViewportWidthPx, run.st.uiViewportHeightPx);
      const double gTol = static_cast<double>(CadSnap::WorldToleranceFromPixels(
          run.st.uiViewportHeightPx, (1.f / std::max(run.st.viewportZoom, 1.e-9f)) * 50.f,
          kGizmoHandleGrabPx));
      if (!SubmitGizmoClick(run.st, gRay, gTol, run.log))
        run.log.push_back(CadGizmoCommandPromptText(run.st));
      break;
    }
    case ViewportClickRoute::Ignore:
      // The whole point of this verb: a command the UI does not route is a failure, not a no-op.
      Fail(run, "state",
           std::string("CLICK: the active command (") +
               AppCommandState::KindName(run.st.active) +
               ") takes no model-space viewport click in its current phase — the click would be "
               "discarded, which is the bug this verb exists to catch",
           sourceLine);
      return false;
    }
  } else if (verb == "SELECTCLICK") {
    // SELECTCLICK <x> <y> <z> [SHIFT] — one click during a command's object-selection step, aimed at
    // the world point (x, y, z), sent the way the viewport sends it (issue #1796).
    //
    // CLICK treats every SelectionAccumulate click as a fence corner, so it cannot show whether a
    // click on an object takes the object or opens a box. This one calls the viewport's own
    // `SubmitViewportSelectionAccumulateClick` with the camera's ray, the cursor on the work plane and
    // the screen-derived tolerances a 1200 x 700 viewport gives.
    std::istringstream is(rest);
    float cx = 0.f, cy = 0.f, cz = 0.f;
    if (!(is >> cx >> cy >> cz)) {
      Fail(run, "parse", "SELECTCLICK expects <x> <y> <z> [SHIFT], got: " + rest, sourceLine);
      return false;
    }
    bool shift = false;
    std::string mod;
    while (is >> mod) {
      if (UpperAscii(mod) == "SHIFT") {
        shift = true;
      } else {
        Fail(run, "parse", "SELECTCLICK: unknown modifier " + mod + " (expected SHIFT)", sourceLine);
        return false;
      }
    }
    if (ViewportClickRouteFor(run.st) != ViewportClickRoute::SelectionAccumulate) {
      Fail(run, "state", "SELECTCLICK: the active step does not select objects", sourceLine);
      return false;
    }
    if (run.st.uiViewportWidthPx <= 0.f || run.st.uiViewportHeightPx <= 0.f) {
      run.st.uiViewportWidthPx = 1200.f;
      run.st.uiViewportHeightPx = 700.f;
    }
    const Camera cam = CadViewCamera(run.st);
    // What the viewport publishes each frame, and every command-side pick tolerance reads.
    run.st.viewportLastSurveyLayoutOrthoHalfH = cam.orthoHalfH;
    run.st.viewportLastSurveyLayoutHeightPx = run.st.uiViewportHeightPx;
    float sx = 0.f, sy = 0.f;
    cam.WorldToScreen(static_cast<double>(cx), static_cast<double>(cy), static_cast<double>(cz),
                      run.st.uiViewportWidthPx, run.st.uiViewportHeightPx, &sx, &sy);
    const ray3d::Ray ray = cam.ScreenRay(sx, sy, run.st.uiViewportWidthPx, run.st.uiViewportHeightPx);
    ray3d::Vec3 cursor{static_cast<double>(cx), static_cast<double>(cy), 0.0};
    if (!CadViewIsPlan(run.st) && !ray3d::RayPlaneIntersect(ray, CadActiveWorkPlane(run.st), &cursor)) {
      Fail(run, "state", "SELECTCLICK: the cursor ray misses the work plane", sourceLine);
      return false;
    }
    run.st.uiCursorWorldZ = static_cast<float>(cursor.z);
    const bool plan = CadViewIsPlan(run.st);
    if (!SubmitViewportSelectionAccumulateClick(run.st, cursor.x, cursor.y, sx, sy, shift, false,
                                                plan ? nullptr : &ray, run.st.uiViewportWidthPx,
                                                run.st.uiViewportHeightPx, cam.orthoHalfH, run.log))
      run.log.push_back("SELECTCLICK — nothing under the cursor; a box corner is armed.");
  } else if (verb == "SUBOBJECT") {
    // SUBOBJECT <x> <y> <z> [SHIFT] — one Ctrl+click on a solid's face, edge or vertex (REQ-318
    // increment 2, issue #148).
    //
    // Its own verb rather than a modifier on CLICK, because the two ask different questions. CLICK
    // routes through `ViewportClickRouteFor` to prove a command receives clicks at all; this drives
    // a SELECTION, which that router deliberately has nothing to say about — and idle click-select
    // has no headless equivalent at all (see CLICK's own note), which is exactly why the sub-object
    // click's meaning was moved OUT of `CadUi.cpp` into `SubmitSubObjectPick` before this verb was
    // written. The verb calls that shared function; it does not re-implement the rule.
    //
    // A full XYZ, not a plan XY: the target is a point on a solid's surface in three dimensions, and
    // naming it in plan alone cannot distinguish the top face of a box from the bottom one directly
    // beneath it. The ray is then the one the CAMERA would cast at that point — built exactly as
    // CLICK builds one for a prompted solid — so what is tested is the pick the user gets, not a
    // synthetic axis-aligned ray no viewport would ever produce.
    std::istringstream is(rest);
    float sx = 0.f, sy = 0.f, sz = 0.f;
    if (!(is >> sx >> sy >> sz)) {
      Fail(run, "parse",
           "SUBOBJECT expects <x> <y> <z> [<vertexTol> <edgeTol>] [SHIFT], got: " + rest, sourceLine);
      return false;
    }
    // Optional explicit tolerances, and the reason they are worth a verb argument: in the GUI these
    // are screen-derived (REQ-318 item 5) from the cursor aperture and the viewport's height in
    // pixels — neither of which a transcript has. Left to the default they come out around 3 units
    // on a 20 x 10 x 8 box, which swallows the whole precedence rule: a click in the MIDDLE of a
    // face lands within 3 units of that face's edge and the edge wins, so every assertion would be
    // about the default's size rather than about the pick. Stating them makes each case say what
    // geometry it is actually distinguishing, and makes REQ-318's "a zero tolerance means that kind
    // is never reported" expressible here as well as in the unit tests.
    bool haveTol = false;
    float tolV = 0.f, tolE = 0.f;
    {
      const std::streampos save = is.tellg();
      if (is >> tolV >> tolE) {
        haveTol = true;
      } else {
        is.clear();
        if (save != std::streampos(-1))
          is.seekg(save);
      }
    }
    bool toggle = false;
    std::string mod;
    while (is >> mod) {
      if (UpperAscii(mod) == "SHIFT") {
        toggle = true;
      } else {
        Fail(run, "parse", "SUBOBJECT: unknown modifier " + mod + " (expected SHIFT)", sourceLine);
        return false;
      }
    }
    // A projection needs a viewport size; a transcript has no window, so give it the same definite
    // one VIEWANGLES does.
    if (run.st.uiViewportWidthPx <= 0.f || run.st.uiViewportHeightPx <= 0.f) {
      run.st.uiViewportWidthPx = 1200.f;
      run.st.uiViewportHeightPx = 700.f;
    }
    const Camera subCam = CadViewCamera(run.st);
    float ssx = 0.f, ssy = 0.f;
    subCam.WorldToScreen(static_cast<double>(sx), static_cast<double>(sy), static_cast<double>(sz),
                         run.st.uiViewportWidthPx, run.st.uiViewportHeightPx, &ssx, &ssy);
    const ray3d::Ray subRay =
        subCam.ScreenRay(ssx, ssy, run.st.uiViewportWidthPx, run.st.uiViewportHeightPx);
    solidpick::Tolerance subTol;
    if (haveTol) {
      subTol.vertex = static_cast<double>(tolV);
      subTol.edge = static_cast<double>(tolE);
    } else {
      // No explicit budget: the same function the GUI calls, so an unstated transcript still gets
      // the product's own answer rather than a number invented here.
      subTol.vertex = static_cast<double>(CadOffsetEntityPickTolWorld(run.st));
      subTol.edge = subTol.vertex;
    }
    SubmitSubObjectPick(run.st, subRay, subTol, toggle, run.log);
  } else if (verb == "GIZMO") {
    // GIZMO GRAB <x> <y> <z>  |  GIZMO DROP <x> <y> <z>  |  GIZMO CANCEL
    //
    // The translate gizmo (REQ-060, issue #148 slice 4b), driven the way a mouse drives it: each
    // form casts the ray the CAMERA would cast at the named world point and hands it to
    // `SubmitGizmoClick`, exactly as SUBOBJECT does a few verbs up.
    //
    // **A ray, not a distance, and that is the whole point of the verb.** REQ-060's second
    // acceptance bullet is that "a gizmo drag and the equivalent typed command produce coordinates
    // agreeing within REQ-101". A verb that handed the command layer a ready-made offset would
    // assert that two ways of calling one function agree, which is not a fact about the product. By
    // aiming at a point and letting the skew-line solve decide the distance, what is asserted is the
    // pick, the projection and the transform together — the same three the user's drag goes through.
    //
    // GRAB fails loudly when no handle is under the ray: a transcript whose grab silently missed
    // would then assert that a move did not happen, which is exactly what a broken gizmo does.
    std::istringstream is(rest);
    std::string what;
    if (!(is >> what)) {
      Fail(run, "parse", "GIZMO expects GRAB <x> <y> <z>, DROP <x> <y> <z> or CANCEL", sourceLine);
      return false;
    }
    what = UpperAscii(what);
    if (what == "CANCEL") {
      CancelGizmoDrag(run.st);
      return true;
    }
    if (what != "GRAB" && what != "DROP") {
      Fail(run, "parse", "GIZMO: unknown form " + what + " (expected GRAB, DROP or CANCEL)", sourceLine);
      return false;
    }
    float gx = 0.f, gy = 0.f, gz = 0.f;
    if (!(is >> gx >> gy >> gz)) {
      Fail(run, "parse", "GIZMO " + what + " expects <x> <y> <z>, got: " + rest, sourceLine);
      return false;
    }
    // A projection needs a viewport size; a transcript has no window, so give it the same definite
    // one VIEWANGLES and SUBOBJECT do. It also fixes the handle length and the grab aperture, both
    // of which are screen-derived — so a transcript's gizmo is the same size as the user's.
    if (run.st.uiViewportWidthPx <= 0.f || run.st.uiViewportHeightPx <= 0.f) {
      run.st.uiViewportWidthPx = 1200.f;
      run.st.uiViewportHeightPx = 700.f;
    }
    const Camera gizCam = CadViewCamera(run.st);
    float gsx = 0.f, gsy = 0.f;
    gizCam.WorldToScreen(static_cast<double>(gx), static_cast<double>(gy), static_cast<double>(gz),
                         run.st.uiViewportWidthPx, run.st.uiViewportHeightPx, &gsx, &gsy);
    const ray3d::Ray gizRay =
        gizCam.ScreenRay(gsx, gsy, run.st.uiViewportWidthPx, run.st.uiViewportHeightPx);
    const double gizTol = static_cast<double>(CadSnap::WorldToleranceFromPixels(
        run.st.uiViewportHeightPx,
        (1.f / std::max(run.st.viewportZoom, 1.e-9f)) * 50.f, kGizmoHandleGrabPx));
    if (what == "GRAB" && run.st.gizmoDragActive) {
      Fail(run, "state", "GIZMO GRAB while a drag is already armed - DROP or CANCEL it first",
           sourceLine);
      return false;
    }
    if (what == "DROP" && !run.st.gizmoDragActive) {
      Fail(run, "state", "GIZMO DROP with no armed drag - GRAB a handle first", sourceLine);
      return false;
    }
    if (!SubmitGizmoClick(run.st, gizRay, gizTol, run.log)) {
      Fail(run, "pick",
           "GIZMO GRAB found no handle under (" + std::to_string(gx) + ", " + std::to_string(gy) +
               ", " + std::to_string(gz) + ") - is anything selected, and is the point on a handle?",
           sourceLine);
      return false;
    }
  } else if (verb == "BOX") {
    // BOX <x0> <y0> <x1> <y1> [WINDOW] [SUBTRACT] — a box selection from two world corners.
    //
    // PICK alone cannot express one: the FIRST corner is armed by the viewport's mouse handler
    // (BeginSelectionBoxCorner), not by SubmitViewportPick, so a transcript that picked twice
    // would arm nothing and then close a box that was never opened. Arming here writes the two
    // public draft fields the viewport writes and hands the second corner to the same
    // SubmitViewportPick the GUI calls — the selection itself still runs through product code.
    //
    // Default is CROSSING (touching selects), which is what the drag direction decides in the GUI.
    std::istringstream is(rest);
    float x0 = 0.f, y0 = 0.f, x1 = 0.f, y1 = 0.f;
    if (!(is >> x0 >> y0 >> x1 >> y1)) {
      Fail(run, "parse", "BOX expects four world coordinates, got: " + rest, sourceLine);
      return false;
    }
    std::string mod;
    bool subtract = false;
    bool windowMode = false;
    while (is >> mod) {
      const std::string m = UpperAscii(mod);
      if (m == "SUBTRACT")
        subtract = true;
      else if (m == "WINDOW")
        windowMode = true;
      else {
        Fail(run, "parse", "BOX: unknown modifier " + mod + " (expected WINDOW or SUBTRACT)", sourceLine);
        return false;
      }
    }
    run.st.selBoxWaitingSecond = true;
    run.st.selBoxAnchorX = x0;
    run.st.selBoxAnchorY = y0;
    // Each corner's ELEVATION, solved on the active work plane the way the viewport's own plan-view
    // branch does. Without these both corners default to Z = 0, and the fence is then projected from
    // a plane the drag never happened on — which is the defect this verb exists to be able to catch,
    // so leaving them at zero would build the bug into the test.
    {
      const ray3d::Plane wp = CadActiveWorkPlane(run.st);
      auto planeZ = [&](float x, float y) {
        return static_cast<float>(
            ucs::WorkPlaneZAt(wp, static_cast<double>(x), static_cast<double>(y)));
      };
      run.st.selBoxAnchorZ = planeZ(x0, y0);
      run.st.uiCursorWorldZ = planeZ(x1, y1);
    }
    SubmitViewportPick(run.st, x1, y1, run.log, subtract, windowMode);
  } else if (verb == "TRIMPICK") {
    // TRIMPICK <x> <y> — one object pick while TRIM is active.
    //
    // PICK cannot express this. TRIM is the one pick-driven command whose clicks do NOT go through
    // SubmitViewportPick: src/ui/CadUi.cpp routes them straight to SubmitTrimViewportPick and never
    // reaches the shared path, so a transcript using PICK during TRIM silently does nothing at all.
    // Every other pick-driven command — OFFSET included — is reachable with PICK.
    //
    // That asymmetry is a REQ-203 gap in TRIM itself, not something this verb fixes: TRIM's whole
    // behaviour, for every entity type, is undrivable without it. Rerouting the input belongs in a
    // task that owns TRIM. Until then this verb hands the click to the same entry point the GUI
    // calls, exactly as BOX above arms the selection-box fields the viewport would arm.
    std::istringstream is(rest);
    float x = 0.f;
    float y = 0.f;
    if (!(is >> x >> y)) {
      Fail(run, "parse", "TRIMPICK expects two world coordinates, got: " + rest, sourceLine);
      return false;
    }
    if (run.st.active != AppCommandState::Kind::Trim) {
      Fail(run, "state", "TRIMPICK requires TRIM to be the active command", sourceLine);
      return false;
    }
    // The GUI derives this from the viewport height and the snap aperture; a transcript has no
    // viewport, so it uses a fixed world tolerance. Picks in transcripts are placed ON the object.
    SubmitTrimViewportPick(run.st, x, y, 1.f, run.log);
  } else if (verb == "CLIPCOPY") {
    // CLIPCOPY — copy the current selection to the clipboard.
    //
    // There is no COPYCLIP command-line verb: the clipboard is bound to Ctrl+C in main.cpp and
    // CadUi.cpp and reachable no other way, so a transcript cannot get at it through
    // ProcessCommandLineSubmit. This hands the selection to the same CopySelectionToClipboard the
    // key binding calls, exactly as BOX above arms the selection-box fields the viewport would arm
    // and TRIMPICK hands a click to the entry point the GUI routes TRIM's clicks to.
    //
    // Like TRIMPICK's, this is a REQ-203 gap in the clipboard's own input routing rather than
    // something this verb repairs — the whole of copy/paste is undrivable without it.
    CopySelectionToClipboard(run.st, run.log);
  } else if (verb == "ESC") {
    CancelActiveCommand(run.st, run.log);
  } else if (verb == "UNDO") {
    DoUndo(run.st, run.log);
  } else if (verb == "REDO") {
    DoRedo(run.st, run.log);
  } else if (verb == "LAYOUT") {
    // LAYOUT NEW | LAYOUT MODEL — switch the active space (REQ-037/ADR-009). Like CLIPCOPY above,
    // this is a REQ-203 gap: AddPaperLayout/SetActiveSpace are bound to the layout tab bar in
    // CadUi.cpp and reachable no other way, so a transcript could not otherwise put a paper layout
    // in play to exercise the paper-space commit path (issue #84).
    const std::string arg = UpperAscii(Trim(rest));
    if (arg == "MODEL") {
      SetActiveSpace(run.st, kModelSpaceIndex);
    } else if (arg == "NEW" || arg.empty()) {
      const int idx = AddPaperLayout(run.st);
      SetActiveSpace(run.st, idx);
    } else {
      Fail(run, "parse", "LAYOUT expects NEW or MODEL, got: " + rest, sourceLine);
      return false;
    }
  } else if (verb == "VIEWPORT") {
    // VIEWPORT <x0In> <y0In> <x1In> <y1In> — create a paper-space viewport on the active layout.
    //
    // A REQ-203 gap of the same shape as LAYOUT and CLIPCOPY above: RECTVP is driven by two clicks
    // in the PAPER click block, which `ViewportClickRouteFor` deliberately routes to `Ignore` (it is
    // model-space routing), so CLICK cannot reach it. `AddViewportRect` is the same entry point the
    // UI's second click calls.
    if (run.st.activeSpaceIndex < 0 ||
        static_cast<size_t>(run.st.activeSpaceIndex) >= run.st.drawing.paperLayouts.size()) {
      Fail(run, "state", "VIEWPORT needs a paper layout active — use SPACE PAPER or LAYOUT NEW first",
           sourceLine);
      return false;
    }
    std::istringstream is(rest);
    float x0 = 0.f, y0 = 0.f, x1 = 0.f, y1 = 0.f;
    if (!(is >> x0 >> y0 >> x1 >> y1)) {
      Fail(run, "parse", "VIEWPORT expects four paper-inch coordinates, got: " + rest, sourceLine);
      return false;
    }
    const int vpIx = AddViewportRect(run.st, run.st.activeSpaceIndex, x0, y0, x1, y1);
    if (vpIx < 0) {
      Fail(run, "state", "VIEWPORT: the rectangle was rejected (degenerate?)", sourceLine);
      return false;
    }
    run.st.selectedViewportIndex = vpIx;  // MSPACE acts on the SELECTED viewport
    run.log.push_back("[driver] VIEWPORT " + std::to_string(vpIx));
  } else if (verb == "CLAYER") {
    // CLAYER <name> — set the current layer, creating it if new. The Layer manager is a DIALOG
    // (`LAYER` opens it), so there is no typed route to this and a transcript could not otherwise put
    // geometry on a named layer — which REQ-123's per-viewport freeze test needs.
    const std::string name = Trim(rest);
    if (name.empty()) {
      Fail(run, "parse", "CLAYER expects a layer name", sourceLine);
      return false;
    }
    run.st.drawing.currentLayer = name;
    // Registers the name in the drawing's layer table, exactly as the Layer manager's OK does.
    SyncDrawingLayerTableWithGeometry(run.st);
  } else if (verb == "VIEWANGLES") {
    // VIEWANGLES <azimuthDeg> <elevationDeg> — orbit the model view.
    //
    // Here for the same reason CLAYER and LAYERSTATE are: the only routes to these in the product
    // are the ViewCube and a mouse drag, so without this verb NO transcript can exercise anything
    // that only happens once the view is orbited — and that is a whole class of behaviour, because
    // picking, snapping and box-selection all switch from the plan-view XY path to a camera
    // PROJECTION there (REQ-058). A defect that only appears off plan view had no failing test
    // available to it, which is exactly how the Z = 0 fence projection survived.
    std::istringstream is(rest);
    float az = 0.f;
    float el = 90.f;
    if (!(is >> az >> el)) {
      Fail(run, "parse", "VIEWANGLES expects <azimuthDeg> <elevationDeg>", sourceLine);
      return false;
    }
    run.st.viewportAzimuthDeg = az;
    run.st.viewportElevationDeg = el;
    // The projection needs a viewport size; a transcript has no window, so give it a definite one.
    if (run.st.uiViewportWidthPx <= 0.f || run.st.uiViewportHeightPx <= 0.f) {
      run.st.uiViewportWidthPx = 1200.f;
      run.st.uiViewportHeightPx = 700.f;
    }
  } else if (verb == "ORTHO") {
    // ORTHO ON|OFF — the F8 toggle. The status bar and F8 are the only routes to it; there is no
    // typed command, so without this no transcript could draw with ORTHO on.
    const std::string state = UpperAscii(Trim(rest));
    if (state != "ON" && state != "OFF") {
      Fail(run, "parse", "ORTHO expects ON or OFF", sourceLine);
      return false;
    }
    run.st.orthoMode = state == "ON";
  } else if (verb == "LAYERSTATE") {
    // LAYERSTATE <name> ON|OFF|FREEZE|THAW — flip a layer's visibility, exactly as the Layer
    // manager's checkboxes do.
    //
    // Here for the same reason CLAYER is: the Layer manager is a DIALOG, so there is no typed route
    // to this, and without it a transcript cannot state the rule every entity kind is held to —
    // that what is invisible is also unclickable (REQ-084 (d)). A visibility filter that silently
    // stopped working would otherwise have no failing test available to it.
    std::string stateRaw;
    const std::string name = Trim(FirstWord(rest, &stateRaw));
    std::string stateArgRaw;
    const std::string state = UpperAscii(Trim(FirstWord(Trim(stateRaw), &stateArgRaw)));
    if (name.empty() || state.empty()) {
      Fail(run, "parse", "LAYERSTATE expects <name> ON|OFF|FREEZE|THAW|COLOR <name>", sourceLine);
      return false;
    }
    CadLayerRow* row = nullptr;
    for (CadLayerRow& r : run.st.drawing.drawingLayerTable) {
      if (UpperAscii(r.name) == UpperAscii(name)) {
        row = &r;
        break;
      }
    }
    if (!row) {
      Fail(run, "state", "LAYERSTATE: no layer named " + name, sourceLine);
      return false;
    }
    if (state == "ON")
      row->on = true;
    else if (state == "OFF")
      row->on = false;
    else if (state == "FREEZE")
      row->frozen = true;
    else if (state == "THAW")
      row->frozen = false;
    else if (state == "COLOR") {
      // LAYERSTATE <name> COLOR <colorname> — the Layer manager's swatch. Here so a transcript can
      // give two layers different resolved colours, which is what GitHub #194's draw-batch
      // coalescing splits on (same colour/lineweight merges, a colour difference does not).
      const std::string colorName = Trim(stateArgRaw);
      if (colorName.empty()) {
        Fail(run, "parse", "LAYERSTATE ... COLOR expects a colour name", sourceLine);
        return false;
      }
      row->color = colorName;
    } else {
      Fail(run, "parse", "LAYERSTATE: unknown state " + state + " (ON|OFF|FREEZE|THAW|COLOR)", sourceLine);
      return false;
    }
  } else if (verb == "HOVER") {
    // HOVER <x> <y> [z] — move the cursor without clicking, so the live preview can be asserted.
    //
    // The preview is the whole point of the feature and it is the half a CLICK cannot show: by the
    // time a click has landed the value is committed and the rubber is gone. This resolves the pick
    // exactly as the viewport does each frame and stops there.
    std::istringstream is(rest);
    float hx = 0.f;
    float hy = 0.f;
    if (!(is >> hx >> hy)) {
      Fail(run, "parse", "HOVER expects <x> <y> [z]", sourceLine);
      return false;
    }
    float hz = 0.f;
    bool hasHz = false;
    if (is >> hz)
      hasHz = true;
    double hzWorld = ucs::WorkPlaneZAt(CadActiveWorkPlane(run.st), static_cast<double>(hx),
                                       static_cast<double>(hy));
    if (hasHz)
      hzWorld = static_cast<double>(hz);
    ray3d::Ray hray;
    const ray3d::Ray* hrayPtr = nullptr;
    if (!CadViewIsPlan(run.st) && run.st.uiViewportWidthPx > 0.f) {
      const Camera hcam = CadViewCamera(run.st);
      float hsx = 0.f, hsy = 0.f;
      hcam.WorldToScreen(static_cast<double>(hx), static_cast<double>(hy), hzWorld,
                         run.st.uiViewportWidthPx, run.st.uiViewportHeightPx, &hsx, &hsy);
      hray = hcam.ScreenRay(hsx, hsy, run.st.uiViewportWidthPx, run.st.uiViewportHeightPx);
      hrayPtr = &hray;
    }
    CadResolveSolidPick(run.st, ray3d::Vec3{static_cast<double>(hx), static_cast<double>(hy), hzWorld},
                        hrayPtr);
    run.hoverX = static_cast<double>(hx);
    run.hoverY = static_cast<double>(hy);
  } else if (verb == "VIEWANGLES") {
    // VIEWANGLES <azimuthDeg> <elevationDeg> — orbit the model view.
    //
    // Here for the same reason CLAYER and LAYERSTATE are: the only routes to this in the product are
    // the ViewCube and a mouse drag, so without it no transcript can exercise anything that only
    // happens once the view is orbited. For the solid commands that is not a nicety — a HEIGHT is
    // read off the cursor RAY, and in plan view there is no ray and no height to read.
    std::istringstream is(rest);
    float az = 0.f;
    float el = 90.f;
    if (!(is >> az >> el)) {
      Fail(run, "parse", "VIEWANGLES expects <azimuthDeg> <elevationDeg>", sourceLine);
      return false;
    }
    run.st.viewportAzimuthDeg = az;
    run.st.viewportElevationDeg = el;
    // The projection needs a viewport size; a transcript has no window, so give it a definite one.
    if (run.st.uiViewportWidthPx <= 0.f || run.st.uiViewportHeightPx <= 0.f) {
      run.st.uiViewportWidthPx = 1200.f;
      run.st.uiViewportHeightPx = 700.f;
    }
  } else if (verb == "UCSNAMED") {
    // UCSNAMED RESTORE|DELETE <name> — the View Manager's two named-UCS buttons.
    //
    // `UCS Named` saves and only saves; restoring and deleting a saved frame are the View Manager's,
    // because choosing among saved frames wants a list a command prompt cannot show. So there is no
    // typed route to them, exactly as CLAYER above has none, and this calls the same
    // RestoreNamedUcs / DeleteNamedUcs the dialog's buttons call rather than a second copy.
    std::string name;
    const std::string what = UpperAscii(FirstWord(rest, &name));
    name = Trim(name);
    if (name.empty() || (what != "RESTORE" && what != "DELETE")) {
      Fail(run, "parse", "UCSNAMED expects RESTORE <name> | DELETE <name>, got: " + rest, sourceLine);
      return false;
    }
    if (what == "RESTORE")
      RestoreNamedUcs(run.st, name, run.log);
    else
      DeleteNamedUcs(run.st, name, run.log);
  } else if (verb == "VPFREEZE") {
    // VPFREEZE <layer> — freeze a layer in the SELECTED viewport (REQ-028 / REQ-046).
    //
    // The VPFREEZE command picks ENTITIES inside a floating viewport and freezes their layers, and
    // `ViewportClickRouteFor` routes it to `Ignore` in model space by design, so CLICK cannot reach
    // it. This calls the same pure `FreezeLayerInViewport` the command ends up calling.
    if (run.st.activeSpaceIndex < 0 ||
        static_cast<size_t>(run.st.activeSpaceIndex) >= run.st.drawing.paperLayouts.size()) {
      Fail(run, "state", "VPFREEZE needs a paper layout active", sourceLine);
      return false;
    }
    const std::string name = Trim(rest);
    if (name.empty()) {
      Fail(run, "parse", "VPFREEZE expects a layer name", sourceLine);
      return false;
    }
    PaperLayout& FL = run.st.drawing.paperLayouts[static_cast<size_t>(run.st.activeSpaceIndex)];
    if (run.st.selectedViewportIndex < 0 ||
        static_cast<size_t>(run.st.selectedViewportIndex) >= FL.viewports.size()) {
      Fail(run, "state", "VPFREEZE: no viewport selected — use VIEWPORT or VPSELECT first", sourceLine);
      return false;
    }
    FreezeLayerInViewport(FL.viewports[static_cast<size_t>(run.st.selectedViewportIndex)], name);
  } else if (verb == "VPSELECT") {
    // VPSELECT <n> — choose which viewport MSPACE will enter. Selection is a click on the viewport
    // border in the UI, which has no headless equivalent; this is the field that click writes.
    // Needed for issue #100's "consistent when multiple viewports exist" condition.
    if (run.st.activeSpaceIndex < 0 ||
        static_cast<size_t>(run.st.activeSpaceIndex) >= run.st.drawing.paperLayouts.size()) {
      Fail(run, "state", "VPSELECT needs a paper layout active", sourceLine);
      return false;
    }
    std::istringstream is(rest);
    int n = -1;
    if (!(is >> n)) {
      Fail(run, "parse", "VPSELECT expects a viewport index, got: " + rest, sourceLine);
      return false;
    }
    const PaperLayout& L = run.st.drawing.paperLayouts[static_cast<size_t>(run.st.activeSpaceIndex)];
    if (n < 0 || static_cast<size_t>(n) >= L.viewports.size()) {
      Fail(run, "state", "VPSELECT: no viewport " + std::to_string(n) + " on this layout", sourceLine);
      return false;
    }
    run.st.selectedViewportIndex = n;
  } else if (verb == "DUMP") {
    // DUMP LABELS — every survey point's label box, in world units, beside the point it labels.
    //
    // Not an assertion. Label PLACEMENT is a relationship between two rectangles, and no
    // `EXPECT <count>` can express it while a `document JSON payload` diff shows it only as eight bare floats. This
    // prints the two numbers that decide whether the placement rule holds — the box's offset from
    // its point, and the box's size — so that a rule like "the anchor does not move when the text
    // gets longer" can be read straight off the log.
    std::string what = UpperAscii(Trim(rest));
    // DUMP BREAKSPAN <x> <y> — what BREAK's live preview says it would remove, with the cursor at
    // (x,y). REQ-103 step 4 / TASK-101.
    //
    // Unlike the two below, this one IS meant to be asserted on: the summary line carries the span's
    // endpoints and total length, all hand-computable, and `EXPECT LOG` can match them. The preview
    // answers "which half of this object is about to disappear", and on a closed entity that answer
    // flips with click order — so it is exactly the kind of thing that can be confidently wrong and
    // look completely plausible on screen.
    if (what.rfind("BREAKSPAN", 0) == 0) {
      std::istringstream is(Trim(rest).substr(std::string("BREAKSPAN").size()));
      float x = 0.f;
      float y = 0.f;
      if (!(is >> x >> y)) {
        Fail(run, "parse", "DUMP BREAKSPAN expects two world coordinates, got: " + rest, sourceLine);
        return false;
      }
      // Both halves of what main.cpp hands the renderer: the span and its two markers. Reported
      // separately so the span's length can be asserted against a hand-computed figure without the
      // markers' decoration in the total.
      std::vector<float> span;
      std::vector<float> markers;
      BuildBreakRemovalPreview(run.st, x, y, -1.f, &span, &markers);
      const size_t nSeg = span.size() / 6;
      double total = 0.0;
      for (size_t s = 0; s < nSeg; ++s) {
        const float* v = &span[s * 6];
        total += std::hypot(static_cast<double>(v[3] - v[0]), static_cast<double>(v[4] - v[1]));
      }
      char buf[256];
      if (nSeg == 0) {
        std::snprintf(buf, sizeof(buf), "[dump] breakspan: 0 segments (nothing removed)");
      } else {
        std::snprintf(buf, sizeof(buf),
                      "[dump] breakspan: %zu segments, from %.3f,%.3f to %.3f,%.3f, length %.3f", nSeg,
                      static_cast<double>(span[0]), static_cast<double>(span[1]),
                      static_cast<double>(span[(nSeg - 1) * 6 + 3]),
                      static_cast<double>(span[(nSeg - 1) * 6 + 4]), total);
      }
      run.log.push_back(buf);
      char buf2[192];
      std::snprintf(buf2, sizeof(buf2), "[dump] breakmarkers: %zu segments", markers.size() / 6);
      run.log.push_back(buf2);
      return true;
    }
    if (what != "LABELS" && what != "SURFACES") {
      Fail(run, "parse", "DUMP expects LABELS, SURFACES, or BREAKSPAN <x> <y>, got: " + rest, sourceLine);
      return false;
    }
    // DUMP SURFACES — every surface's style, its generated component sizes, and how many batches
    // the renderer would be handed (REQ-070 / ADR-036 (e)).
    //
    // Not an assertion either, and here for the same reason DUMP LABELS is: the counts a transcript
    // has to assert are properties of a FIXTURE — this triangulation at this interval — and reading
    // them out of the running program is how they get into a transcript as a stated fact rather than
    // as a number someone tuned until the test went green.
    if (what == "SURFACES") {
      run.log.push_back(
          "[dump] surface | style | tris | border | minor | major (segments) | bandtris | arrowsegs (REQ-072)");
      for (size_t si = 0; si < run.st.drawing.cadSurfaces.size(); ++si) {
        const CadSurface& s = run.st.drawing.cadSurfaces[si];
        const std::uint64_t id = si < run.st.drawing.cadSurfaceAttrs.size() ? run.st.drawing.cadSurfaceAttrs[si].id : 0;
        const auto it = std::find_if(
            run.st.surfaceDisplayCache.begin(), run.st.surfaceDisplayCache.end(),
            [&](const AppCommandState::SurfaceDisplayCacheEntry& e) { return e.surfaceId == id; });
        char buf[512];
        if (it == run.st.surfaceDisplayCache.end()) {
          std::snprintf(buf, sizeof buf, "[dump] %s | %s | (no cache entry)", s.name.c_str(),
                        s.styleName.empty() ? "(default)" : s.styleName.c_str());
        } else {
          size_t bandTris = 0;
          for (const auto& b : it->bandTriangleBuffers)
            bandTris += b.size() / 9;
          size_t arrowSegs = 0;
          for (const auto& b : it->arrowLineBuffers)
            arrowSegs += b.size() / 6;
          std::snprintf(buf, sizeof buf, "[dump] %s | %s | %zu | %zu | %zu | %zu | %zu | %zu", s.name.c_str(),
                        it->style.name.c_str(), it->triangleEdges.size() / 6,
                        it->borderEdges.size() / 6, it->minorContours.size() / 6,
                        it->majorContours.size() / 6, bandTris, arrowSegs);
        }
        run.log.push_back(buf);
      }
      run.log.push_back("[dump] batches handed to the renderer: " +
                        std::to_string(run.st.surfaceDisplayGeometry.lines.size()) +
                        ", band batches: " + std::to_string(run.st.surfaceDisplayGeometry.bandTriangles.size()) +
                        ", tin generations: " + std::to_string(run.surfaceTinGeneration));
      TickFrame(run);
      if (run.checkEveryStep)
        CheckInvariants(run, sourceLine);
      return run.failures.empty();
    }
    run.log.push_back("[dump] id | dx=left edge, dy=vertical centre, from point | box w,h | text");
    for (const SurveyPoint& p : run.st.drawing.surveyPoints) {
      const int aix = FindSurveyLabelAnnIndex(run.st, p);
      if (aix < 0) {
        run.log.push_back("[dump] " + std::to_string(p.id) + " | (no label)");
        continue;
      }
      const CadAnnotation& a = run.st.drawing.cadAnnotations[static_cast<size_t>(aix)];
      char buf[1024];
      std::snprintf(buf, sizeof buf,
                    "[dump] %d | dx=%+.4f dy=%+.4f | w=%.4f h=%.4f | \"%s\"", p.id,
                    static_cast<double>(a.boxMinX - p.easting),
                    static_cast<double>(0.5f * (a.boxMinY + a.boxMaxY) - p.northing),
                    static_cast<double>(a.boxMaxX - a.boxMinX),
                    static_cast<double>(a.boxMaxY - a.boxMinY), a.text.c_str());
      run.log.push_back(buf);
    }
  } else if (verb == "CHECK") {
    CheckInvariants(run, sourceLine);
  } else if (verb == "EXPECT") {
#include "HeadlessExpect.inl"
  } else {
    Fail(run, "parse", "unknown transcript verb: " + verbRaw, sourceLine);
    return false;
  }

  TickFrame(run);
  if (run.checkEveryStep)
    CheckInvariants(run, sourceLine);
  return run.failures.empty();
}

int Usage() {
  std::fprintf(stderr,
               "usage: gosurvey_headless run  <transcript> [--json <path>] [--out <dir>]\n"
               "                              [--sig <path>] [--check-at-end]\n"
               "       gosurvey_headless fuzz [--seed N | --seeds A..B] [--out <dir>]\n"
               "                              [--timeout-ms N] [--max-attempts N] [--keep-passing]\n");
  return 2;
}

int RunTranscriptMain(int argc, char** argv);

}  // namespace

// Defined in FuzzMain.cpp. Declared here rather than in a header because there is exactly one
// caller and one definition; a header for a single extern is ceremony, not structure.
int FuzzMain(int argc, char** argv, const char* exePath);

int main(int argc, char** argv) {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  qputenv("QT_QPA_PLATFORM_PLUGIN_PATH", QCoreApplication::applicationDirPath().toLocal8Bit() + "/qt-plugins/platforms");
  QGuiApplication qtApp(argc, argv);
  try {
    if (argc >= 2 && std::string(argv[1]) == "fuzz")
      return FuzzMain(argc, argv, argv[0]);
    if (argc >= 3 && std::string(argv[1]) == "run")
      return RunTranscriptMain(argc, argv);
    return Usage();
  } catch (const std::exception& e) {
    std::fprintf(stderr, "unhandled exception: %s\n", e.what());
    return 1;
  }
}

namespace {

int RunTranscriptMain(int argc, char** argv) {
  const std::string transcriptPath = argv[2];
  std::string jsonPath;
  std::string outDir;
  std::string sigPath;
  bool checkEveryStep = true;
  bool printLog = false;

  for (int i = 3; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--json" && i + 1 < argc)
      jsonPath = argv[++i];
    else if (a == "--out" && i + 1 < argc)
      outDir = argv[++i];
    else if (a == "--sig" && i + 1 < argc)
      sigPath = argv[++i];
    else if (a == "--print-log")
      printLog = true;  // authoring aid: DUMP output is otherwise only visible on a failure
    else if (a == "--check-at-end")
      checkEveryStep = false;
    else
      return Usage();
  }

  std::ifstream in(transcriptPath);
  if (!in) {
    std::fprintf(stderr, "cannot open transcript: %s\n", transcriptPath.c_str());
    return 2;
  }


  Run run;
  run.st.measureAnnotationText = MeasureQtText;
  run.checkEveryStep = checkEveryStep;
  run.outDir = outDir.empty()
                   ? (std::filesystem::temp_directory_path() / "gosurvey_headless")
                   : std::filesystem::path(outDir);
  std::error_code ec;
  std::filesystem::create_directories(run.outDir, ec);
  headless::ClearDialogAnswers();

  std::string line;
  int sourceLine = 0;
  bool aborted = false;
  while (std::getline(in, line)) {
    ++sourceLine;
    const std::string s = Trim(line);
    if (s.empty() || s[0] == '#')
      continue;
    if (!ExecuteStep(run, s, sourceLine)) {
      aborted = true;
      break;
    }
    ++run.stepIndex;
  }

  if (!aborted && !run.checkEveryStep)
    CheckInvariants(run, sourceLine);

  const size_t pending = headless::PendingDialogAnswers();

  // --- Report ---------------------------------------------------------------------------------
  const bool passed = run.failures.empty();
  if (!passed) {
    const Failure& f = run.failures.front();
    std::fprintf(stderr, "FAIL [%s] step %d (line %d): %s\n", f.reason.c_str(), f.stepIndex,
                 f.sourceLine, f.detail.c_str());
    if (run.failures.size() > 1)
      std::fprintf(stderr, "  (+%zu more)\n", run.failures.size() - 1);
  } else {
    std::fprintf(stdout, "PASS %d steps, %zu log lines\n", run.stepIndex, run.log.size());
  }
  // `--print-log` is an authoring aid, not part of any test's verdict: DUMP output and command
  // replies are otherwise only visible when a step fails, which is the wrong time to be reading the
  // numbers a new transcript needs to assert.
  if (printLog) {
    for (const std::string& l : run.log)
      std::fprintf(stdout, "%s\n", l.c_str());
  }
  if (pending != 0) {
    // Not a failure: the transcript queued an answer no command asked for. Worth saying, because it
    // means the transcript and the code disagree about whether a command opens a dialog.
    std::fprintf(stderr, "note: %zu queued dialog answer(s) were never consumed\n", pending);
  }

  // The signature file is how the fuzz parent tells "same defect" from "some other failure" while
  // minimizing. Written even on success ("pass") so a missing file always means the child died
  // before it could report — a crash, not a clean verdict.
  if (!sigPath.empty()) {
    std::ofstream sg(sigPath, std::ios::binary);
    if (sg)
      sg << FailureSignature(run) << "\n";
  }

  if (!jsonPath.empty()) {
    std::ofstream js(jsonPath, std::ios::binary);
    if (js) {
      js << "{\n  \"pass\": " << (passed ? "true" : "false") << ",\n";
      js << "  \"steps\": " << run.stepIndex << ",\n";
      js << "  \"transcript\": \"" << JsonEscape(transcriptPath) << "\",\n";
      js << "  \"pendingDialogAnswers\": " << pending << ",\n";
      js << "  \"entities\": {\n";
      js << "    \"lines\": " << run.st.drawing.userLinesFlat.size() / 6 << ",\n";
      js << "    \"circles\": " << run.st.drawing.userCirclesCxCyZR.size() / 4 << ",\n";
      js << "    \"polylines\": " << PolylineCountOf(run.st) << ",\n";
      js << "    \"arcs\": " << run.st.drawing.userArcs.size() << ",\n";
      js << "    \"ellipses\": " << run.st.drawing.userEllipses.size() << ",\n";
      js << "    \"annotations\": " << run.st.drawing.cadAnnotations.size() << ",\n";
      js << "    \"surveyPoints\": " << run.st.drawing.surveyPoints.size() << "\n";
      js << "  },\n";
      js << "  \"failures\": [\n";
      for (size_t i = 0; i < run.failures.size(); ++i) {
        const Failure& f = run.failures[i];
        js << "    {\"reason\": \"" << JsonEscape(f.reason) << "\", \"detail\": \""
           << JsonEscape(f.detail) << "\", \"step\": " << f.stepIndex
           << ", \"line\": " << f.sourceLine << "}";
        js << (i + 1 < run.failures.size() ? ",\n" : "\n");
      }
      js << "  ],\n";
      js << "  \"log\": [\n";
      for (size_t i = 0; i < run.log.size(); ++i) {
        js << "    \"" << JsonEscape(run.log[i]) << "\"";
        js << (i + 1 < run.log.size() ? ",\n" : "\n");
      }
      js << "  ]\n}\n";
    }
  }

  return passed ? 0 : 1;
}

}  // namespace

// Surface labels, legends, sight lines, volume tables and drapes placed with the mouse: each has to make what the typed
// coordinates make.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "CadCommands.hpp"
#include "CadSurfaceEdit.hpp"
#include "HandMathJob.hpp"
#include "SurveyPointActions.hpp"
#include "engine/StepEngine.hpp"
#include "surface/CadSurfaceInternal.hpp"

namespace {

using handmath::Job;

/// A plane falling 1 ft in 10 to the east, 100 ft square, far from zero so a mix-up of world and local shows.
Job Hillside() {
  static const int none[2] = {-1, -1};
  Job job({{2000000000, 1000000000, 110000}, {2000100000, 1000000000, 100000},
           {2000100000, 1000100000, 100000}, {2000000000, 1000100000, 110000}}, none);
  SurfaceStyle style;
  style.name = "Ground style";
  style.minorIntervalFt = 2.0;
  style.majorIntervalFt = 4.0;
  job.st.drawing.surfaceStyles.push_back(style);
  job.st.drawing.cadSurfaces[0].styleName = style.name;
  return job;
}

void Pick(Job& job, double x, double y) {
  stepengine::StepPickInput at;
  at.localX = x;
  at.localY = y;
  stepengine::SubmitViewportPick(job.st, at, job.log);
}

}  // namespace

TEST_CASE("Surface labels are placed with the mouse", "[surface][surfacepick]") {
  Job job = Hillside();
  SECTION("spot labels repeat until Esc") {
    job.Run("SURFLABEL Ground, SPOT");
    Pick(job, 20.0, 30.0);
    Pick(job, 40.0, 30.0);
    CancelActiveCommand(job.st, job.log);
    REQUIRE(job.st.drawing.cadAnnotations.size() == 2);
    CHECK(job.st.drawing.cadAnnotations[0].text.find("108") != std::string::npos);
    CHECK(job.st.drawing.cadAnnotations[1].text.find("106") != std::string::npos);
    CHECK(job.st.active == CadCommandKind::None);
  }
  SECTION("a slope label takes two clicks") {
    job.Run("SURFLABEL Ground, SLOPE");
    Pick(job, 10.0, 50.0);
    CHECK(job.st.drawing.cadAnnotations.empty());
    Pick(job, 60.0, 50.0);
    REQUIRE(job.st.drawing.cadAnnotations.size() == 1);
    CHECK(job.st.drawing.cadAnnotations[0].text.find("-10") != std::string::npos);
  }
  SECTION("a click beside a contour labels that contour, on it") {
    job.Run("SURFLABEL Ground, CONTOUR");  // 2 ft contours, so one every 20 ft east
    Pick(job, 43.0, 25.0);
    REQUIRE(job.st.drawing.cadAnnotations.size() == 1);
    CHECK(std::abs(job.st.drawing.cadAnnotations[0].insX - 40.0) < 1e-6);
    CHECK(job.st.drawing.cadAnnotations[0].surfaceLabelValues == std::vector<double>{106.0});
  }
  SECTION("a surface that names no style is labelled by the Standard contours it is drawn with") {
    SurfaceStyle standard;
    standard.name = SurfaceStyles::kStandardName;
    standard.minorIntervalFt = 2.0;
    standard.majorIntervalFt = 4.0;
    job.st.drawing.surfaceStyles.push_back(standard);
    job.st.drawing.cadSurfaces[0].styleName.clear();
    job.Run("SURFLABEL Ground, CONTOUR");
    Pick(job, 43.0, 25.0);
    REQUIRE(job.st.drawing.cadAnnotations.size() == 1);
    CHECK(job.st.drawing.cadAnnotations[0].surfaceLabelValues == std::vector<double>{106.0});
  }
  SECTION("a line across the contours labels the major ones, every 4 ft, in one undo step") {
    job.Run("SURFLABEL Ground, CONTOUR, GUIDE");
    Pick(job, 5.0, 50.0);
    Pick(job, 95.0, 50.0);
    REQUIRE(job.st.drawing.cadAnnotations.size() == 2);  // 104 and 108; 100 is past the end of the line
    CancelActiveCommand(job.st, job.log);
    job.Run("UNDO");
    CHECK(job.st.drawing.cadAnnotations.empty());
  }
  SECTION("a click off the surface adds nothing and asks again") {
    job.Run("SURFLABEL Ground, SPOT");
    Pick(job, 500.0, 500.0);
    CHECK(job.st.drawing.cadAnnotations.empty());
    CHECK(job.st.active == CadCommandKind::SurfaceLabelPick);
  }
}

TEST_CASE("A line of sight is picked, with heights that default", "[surface][surfacepick]") {
  Job typed = Hillside(), picked = Hillside();
  typed.Run("SURFACEVISIBILITY Ground, LOS, 2000010, 1000050, 5.5, 2000090, 1000050, 0");
  picked.Run("SURFACEVISIBILITY Ground, LOS");
  Pick(picked, 10.0, 50.0);
  picked.Run("");
  Pick(picked, 90.0, 50.0);
  picked.Run("");
  REQUIRE(typed.st.drawing.userLinesFlat.size() == 6);
  CHECK(picked.st.drawing.userLinesFlat == typed.st.drawing.userLinesFlat);
  CHECK(picked.st.active == CadCommandKind::None);
}

TEST_CASE("A legend is not asked for when its analysis has not been run", "[surface][surfacepick]") {
  Job job = Hillside();
  const std::string said = job.Run("SURFACELEGEND Ground, SLOPE");
  CHECK(said.find("Run that analysis first") != std::string::npos);
  CHECK(job.st.active == CadCommandKind::None);
  job.Run("SURFACELEGEND Ground, CONTOUR");
  Pick(job, 120.0, 90.0);
  REQUIRE(job.st.drawing.cadTables.size() == 1);
  CHECK(std::abs(job.st.drawing.cadTables[0].insX - 120.0) < 1e-6);
}

TEST_CASE("Drape asks for its lines and links them", "[surface][surfacepick]") {
  Job job = Hillside();
  job.st.drawing.pushLine(CadLineRecord{10.0, 10.0, 0.0, 50.0, 10.0, 0.0});
  job.st.drawing.userLineAttrs.push_back({});
  job.st.selection = {{SelectedEntity::Type::Surface, 0}};
  StartDrapePickCommand(job.st, "Ground", job.log);
  CHECK(job.st.selection.empty());
  job.Run("");
  CHECK(job.st.active == CadCommandKind::DrapePick);  // nothing picked yet, so it still waits
  job.st.selection = {{SelectedEntity::Type::LineSeg, 0}};
  job.Run("");
  CHECK(job.st.active == CadCommandKind::None);
  CHECK(std::abs(job.st.drawing.userLinesFlat[2] - 109.0) < 1e-6);
  CHECK(std::abs(job.st.drawing.userLinesFlat[5] - 105.0) < 1e-6);
}

TEST_CASE("A volume table goes where it is clicked", "[surface][surfacepick]") {
  Job job = Hillside();
  CHECK(job.Run("VOLTABLE PICK").find("no volume result") != std::string::npos);
  CHECK(job.st.active == CadCommandKind::None);
  job.Run("VOLUMES Ground, Ground");
  job.Run("VOLTABLE PICK");
  Pick(job, 30.0, 40.0);
  REQUIRE(job.st.drawing.cadTables.size() == 1);
  CHECK(std::abs(job.st.drawing.cadTables[0].insX - 30.0) < 1e-6);
  CHECK(std::abs(job.st.drawing.cadTables[0].insY - 40.0) < 1e-6);
}

TEST_CASE("VOLTABLE refuses a word it does not know", "[surface][surfacepick]") {
  Job job = Hillside();
  job.Run("VOLUMES Ground, Ground");
  CHECK(job.Run("VOLTABLE HERE").find("usage") != std::string::npos);
  CHECK(job.st.drawing.cadTables.empty());
  CHECK(job.st.drawing.cadAnnotations.empty());
}

TEST_CASE("Picked labels and drapes work on a surface with a comma in its name", "[surface][surfacepick]") {
  Job job = Hillside();
  job.st.drawing.cadSurfaces[0].name = "Pond, North";
  job.Run("SURFLABEL \"Pond, North\", SPOT");
  Pick(job, 20.0, 30.0);
  CancelActiveCommand(job.st, job.log);
  REQUIRE(job.st.drawing.cadAnnotations.size() == 1);
  job.st.drawing.pushLine(CadLineRecord{10.0, 10.0, 0.0, 50.0, 10.0, 0.0});
  job.st.drawing.userLineAttrs.push_back({});
  StartDrapePickCommand(job.st, "Pond, North", job.log);
  job.st.selection = {{SelectedEntity::Type::LineSeg, 0}};
  job.Run("");
  CHECK(std::abs(job.st.drawing.userLinesFlat[2] - 109.0) < 1e-6);
}

TEST_CASE("Nothing is labelled, draped or tabled in a read-only project", "[surface][surfacepick]") {
  Job job = Hillside();
  job.Run("VOLUMES Ground, Ground");
  AppCommandState::ProjectSession session;
  session.uid = 7;
  session.readOnly = true;
  job.st.openProjects.push_back(std::move(session));
  job.st.activeDrawingIdx = 1;
  job.st.drawingTabs[1].projectUid = 7;
  StartDrapePickCommand(job.st, "Ground", job.log);
  CHECK(job.st.active == CadCommandKind::None);
  for (const char* line : {"SURFLABEL Ground, SPOT", "SURFLABEL Ground, SPOT, 2000010, 1000050", "SURFACELEGEND Ground, CONTOUR",
                           "VOLTABLE", "VOLTABLE PICK", "VOLREPORT", "DRAPE Ground"}) {
    INFO(line);
    CHECK(job.Run(line).find("read-only") != std::string::npos);
    CHECK(job.st.active == CadCommandKind::None);
  }
  CHECK(job.st.drawing.cadAnnotations.empty());
  CHECK(job.st.drawing.cadTables.empty());
}

TEST_CASE("One undo takes back an analysis and the style copied for it", "[surface]") {
  Job job = Hillside();
  job.st.drawing.cadSurfaces.push_back(job.st.drawing.cadSurfaces[0]);  // shares "Ground style"
  job.st.drawing.cadSurfaces[1].name = "Copy";
  job.st.drawing.cadSurfaceAttrs.push_back({});
  const size_t styles = job.st.drawing.surfaceStyles.size();
  surfedit::RunAnalysisBands(job.st, 0, 4, job.log);
  REQUIRE(job.st.drawing.cadSurfaces[0].styleName != "Ground style");
  job.Run("UNDO");
  CHECK(job.st.drawing.cadSurfaces[0].styleName == "Ground style");
  CHECK(job.st.drawing.surfaceStyles.size() <= styles + 1);  // Standard may have been added before
}

TEST_CASE("A volume comparison waits when its limit is gone, and stays with its drawing", "[surface][volumes]") {
  Job job = Hillside();
  auto& st = job.st;
  auto& d = st.drawing;
  d.userPolylineOffsets = {0, 4};
  for (const auto& [x, y] : {std::pair{10.0, 10.0}, {20.0, 10.0}, {20.0, 20.0}, {10.0, 20.0}}) d.pushVertex({x, y, 0.0});
  d.userPolylineClosed = {1};
  d.userPolylineAttrs = {{}};
  d.userPolylineAttrs[0].id = 904;
  job.Run("VOLDASH PICK Ground, Ground");
  job.Run("VOLDASH CLIP 904");
  d.cadSurfaces[0].builtAtRevision = st.cadGpuRevision;
  CHECK(VolumeDashboardReady(st, 900, 900, nullptr));
  job.Run("VOLDASH RECOMPUTE");
  job.Run("VOLDASH ADD Kept");
  job.Run("VOLDASH ADD Other");
  job.Run("VOLDASH REMOVE 3");
  CHECK(st.volumeDashboard.rows.size() == 2);
  job.Run("VOLDASH REMOVE 2");
  REQUIRE(st.volumeDashboard.rows.size() == 1);
  CHECK(st.volumeDashboard.rows[0].label == "Kept");
  d.userPolylineClosed = {0};
  std::string why;
  CHECK_FALSE(VolumeDashboardReady(st, 900, 900, &why));
  CHECK_FALSE(why.empty());

  st.documents.resize(3);
  st.drawingTabs.push_back({"Drawing 2", 2u});
  SaveDocumentToSnapshot(st, 1);
  RestoreDocumentFromSnapshot(st, 2);
  CHECK(st.volumeDashboard.baseSurfaceId == 0);
  CHECK(st.volumeDashboard.rows.empty());
  CHECK_FALSE(st.hasLastVolumeResult);
  SaveDocumentToSnapshot(st, 2);
  RestoreDocumentFromSnapshot(st, 1);
  CHECK(st.volumeDashboard.baseSurfaceId == 900);
  CHECK(st.volumeDashboard.rows.size() == 1);
}

TEST_CASE("Automatic surface spots label a known peak and pit", "[surface][autospot]") {
  Job job = Hillside();
  auto tin = std::make_shared<CadTin>();
  tin->vertsXyz = {0, 0, 10, 10, 0, 0, 5, 5, 5, 5, -5, 5};
  tin->indices = {0, 2, 3, 1, 3, 2};
  job.st.drawing.cadSurfaces[0].tin = tin;
  job.Run("SURFLABEL Ground, AUTO, 1, 2, 5, HIGH+LOW");
  const auto& labels = job.st.drawing.cadAnnotations;
  REQUIRE(labels.size() == 2);
  CHECK(labels[0].text.find("10") != std::string::npos);
  CHECK(labels[1].insX == 10);
  job.Run("SURFLABEL Ground, AUTO, 1, 2, 11, HIGH+LOW");
  REQUIRE(labels.size() == 1);
  job.Run("SURFLABEL Ground, AUTO, OFF");
  CHECK(labels.empty());
}

TEST_CASE("Automatic grade-break spots follow the rebuilt breakline", "[surface][autospot]") {
  static const int none[2] = {-1, -1};
  Job job({{2000000000, 1000000000, 100000}, {2000010000, 1000000000, 100000},
           {2000020000, 1000000000, 102000}, {2000000000, 1000010000, 100000},
           {2000020000, 1000010000, 102000}}, none);
  auto& drawing = job.st.drawing;
  drawing.userPolylineOffsets = {0, 3};
  drawing.pushVertex(CadPolyVertex{0, 0, 100});
  drawing.pushVertex(CadPolyVertex{10, 0, 100});
  drawing.pushVertex(CadPolyVertex{20, 0, 102});
  EntityAttributes attrs;
  attrs.id = 701;
  drawing.userPolylineAttrs.push_back(attrs);
  CadSurfaceBreakline source;
  source.entityId = attrs.id;
  drawing.cadSurfaces[0].breaklines.push_back(source);

  job.Run("SURFLABEL Ground, AUTO, 0, 5, 0, BREAK");
  REQUIRE(drawing.cadAnnotations.size() == 1);
  CHECK(drawing.cadAnnotations.front().insX == 10);
  CHECK(handmath::After(drawing.cadAnnotations.front().text, "Elev ") == 100);

  job.Run("SURFLABEL Ground, AUTO, 0, 25, 0, BREAK");
  CHECK(drawing.cadAnnotations.empty());
  job.Run("SURFLABEL Ground, AUTO, 0, 5, 0, BREAK");
  drawing.cadSurfaces[0].breaklines.clear();
  job.Run("SURFACEREBUILD");
  CHECK(drawing.cadAnnotations.empty());
}

TEST_CASE("Automatic spots skip visible shot elevations with a document origin", "[surface][autospot]") {
  Job job = Hillside();
  auto& drawing = job.st.drawing;
  auto tin = std::make_shared<CadTin>();
  tin->vertsXyz = {0, 0, 10, 10, 0, 0, 5, 5, 5, 5, -5, 5};
  tin->indices = {0, 2, 3, 1, 3, 2};
  drawing.cadSurfaces[0].tin = tin;
  SurveyPoint point;
  point.id = 44;
  point.elevation = 10;
  point.labelStyle = SurveyPointLabelStyle::ElevOnly;
  drawing.surveyPoints.push_back(point);
  EnsureSurveyPointLabelMtext(job.st, 0, nullptr);
  REQUIRE(drawing.cadAnnotations.size() == 1);

  job.Run("SURFLABEL Ground, AUTO, 1, 2, 0, HIGH");
  CHECK(drawing.cadAnnotations.size() == 1);

  drawing.surveyPoints[0].labelStyle = SurveyPointLabelStyle::NumberOnly;
  EnsureSurveyPointLabelMtext(job.st, 0, nullptr);
  job.Run("SURFLABEL Ground, AUTO");
  REQUIRE(drawing.cadAnnotations.size() == 2);
  CHECK(handmath::After(drawing.cadAnnotations.back().text, "Elev ") == 10);
  CHECK(drawing.cadAnnotationAttrs.back().id != 0);
}

TEST_CASE("Spot spacing compares nearby northings even across spacing cells", "[surface][autospot]") {
  Job job = Hillside();
  auto tin = std::make_shared<CadTin>();
  for (const double y : {-11.0, -9.0, 30.0}) {
    const auto first = static_cast<std::uint32_t>(tin->vertsXyz.size() / 3);
    tin->vertsXyz.insert(tin->vertsXyz.end(), {0, y, 10, -1, y + 0.25, 0, 1, y + 0.25, 0});
    tin->indices.insert(tin->indices.end(), {first, first + 2, first + 1});
  }
  job.st.drawing.cadSurfaces[0].tin = tin;
  job.Run("SURFLABEL Ground, AUTO, 1, 2, 10, HIGH");
  const auto& labels = job.st.drawing.cadAnnotations;
  REQUIRE(labels.size() == 2);
  CHECK(labels[0].insY == -11);
  CHECK(labels[1].insY == 30);
}

TEST_CASE("Saved surface profile views draw station/elevation axes and share a common datum", "[surface][profile][issue2018]") {
  Job job = Hillside();
  job.Run("SURFACECREATE Design");
  job.Run("SURFACEADDPOINT Design, 2000000, 1000000, 104");
  job.Run("SURFACEADDPOINT Design, 2000100, 1000000, 104");
  job.Run("SURFACEADDPOINT Design, 2000100, 1000100, 104");
  job.Run("SURFACEADDPOINT Design, 2000000, 1000100, 104");
  job.Run("SURFACEREBUILD Design");
  job.st.drawing.pushLine(CadLineRecord{0.0, 50.0, 0.0, 100.0, 50.0, 0.0});
  EntityAttributes attrs;
  attrs.id = 700;
  job.st.drawing.userLineAttrs.push_back(attrs);
  job.st.selection = {{SelectedEntity::Type::LineSeg, 0}};
  INFO(job.Run("CREATEALIGNMENTFROMOBJECTS SecA"));
  REQUIRE(job.st.drawing.alignments.size() == 1);

  job.Run("CREATEPROFILEFROMSURFACE Ground, SecA, EG-A, 10, 2000500, 1000500, 1, 5");
  job.Run("CREATEPROFILEFROMSURFACE Design, SecA, FG-A, 10, 2000500, 1000500, 1, 5");
  REQUIRE(job.st.drawing.surfaceProfiles.size() == 2);

  int stationZeros = 0;
  bool sawStationHundred = false;
  bool sawElevationTick = false;
  bool sawTitle = false;
  for (const CadAnnotation& ann : job.st.drawing.cadAnnotations) {
    if (ann.text == "0+00") ++stationZeros;
    if (ann.text == "1+00") sawStationHundred = true;
    if (!ann.text.empty() && ann.text.back() == '\'') sawElevationTick = true;
    if (ann.text.find("SecA") != std::string::npos) sawTitle = true;
  }
  CHECK(stationZeros == 1);
  CHECK(sawStationHundred);
  CHECK(sawElevationTick);
  CHECK(sawTitle);

  const size_t annCountBeforeMove = job.st.drawing.cadAnnotations.size();
  job.Run("PROFILEVIEW EG-A, 2000600, 1000500, 1, 5");
  // Moving EG-A out of a shared frame transfers grid ownership back to FG-A so BOTH frames now have station 0+00 axes.
  int stationZerosAfterMove = 0;
  for (const CadAnnotation& ann : job.st.drawing.cadAnnotations) {
    if (ann.text == "0+00") ++stationZerosAfterMove;
  }
  CHECK(job.st.drawing.cadAnnotations.size() > annCountBeforeMove);
  CHECK(stationZerosAfterMove == 2);

  // Metric drawings label profile elevations in metres rather than hard-coding feet.
  job.st.drawing.drawingInsUnits = 6;  // meters
  job.Run("PROFILEVIEW EG-A, 2000600, 1000500, 1, 5");
  bool sawMetricElevation = false;
  for (const CadAnnotation& ann : job.st.drawing.cadAnnotations) {
    if (ann.text.size() >= 2 && ann.text.substr(ann.text.size() - 2) == " m") sawMetricElevation = true;
  }
  CHECK(sawMetricElevation);
}

TEST_CASE("Volume surface analysis builds rounded cut/fill red-green bands and grid spot labels", "[surface][volume][issue2018]") {
  Job job = Hillside();
  job.Run("SURFACECREATE Design");
  job.Run("SURFACEADDPOINT Design, 2000000, 1000000, 105");
  job.Run("SURFACEADDPOINT Design, 2000100, 1000000, 105");
  job.Run("SURFACEADDPOINT Design, 2000100, 1000100, 105");
  job.Run("SURFACEADDPOINT Design, 2000000, 1000100, 105");
  job.Run("SURFACEREBUILD Design");
  job.Run("VOLUMESURFACE CutFill, Ground, Design");
  REQUIRE(job.st.drawing.cadSurfaces.size() == 3);
  REQUIRE(job.st.drawing.cadSurfaces[2].isVolumeSurface());

  surfedit::RunAnalysisBands(job.st, 2, 12, job.log);
  const SurfaceStyle* style = SurfaceStyles::Resolve(job.st.drawing.surfaceStyles, job.st.drawing.cadSurfaces[2].styleName);
  REQUIRE(style != nullptr);
  CHECK(style->analysisMode == SurfaceAnalysisMode::Elevation);
  REQUIRE(style->bands.size() >= 2);
  bool hasZeroBoundary = false;
  bool hasCutBand = false;
  bool hasFillBand = false;
  for (const SurfaceBand& b : style->bands) {
    CHECK(b.color.size() == 7);
    CHECK(b.color[0] == '#');
    if (std::abs(b.upperBound) < 1.0e-9) hasZeroBoundary = true;
    if (b.upperBound <= 0.0) hasCutBand = true;
    if (b.upperBound > 0.0) hasFillBand = true;
  }
  CHECK(hasZeroBoundary);
  CHECK(hasCutBand);
  CHECK(hasFillBand);

  RefreshSurfaceDisplayGeometry(job.st);
  const auto it = std::find_if(job.st.surfaceDisplayCache.begin(), job.st.surfaceDisplayCache.end(),
                               [&](const auto& e) { return e.surfaceId == job.st.drawing.cadSurfaceAttrs[2].id; });
  REQUIRE(it != job.st.surfaceDisplayCache.end());
  REQUIRE(it->bandTriangleBuffers.size() == style->bands.size() + 1);
  int nonEmptyBuckets = 0;
  for (size_t band = 0; band < it->bandTriangleBuffers.size(); ++band) {
    const auto& vertices = it->bandTriangleBuffers[band];
    if (vertices.empty()) continue;
    ++nonEmptyBuckets;
    REQUIRE(vertices.size() % 9 == 0);
    for (size_t z = 2; z < vertices.size(); z += 3) {
      if (band > 0) CHECK(vertices[z] >= style->bands[band - 1].upperBound - 1.0e-5);
      if (band < style->bands.size()) CHECK(vertices[z] <= style->bands[band].upperBound + 1.0e-5);
    }
  }
  CHECK(nonEmptyBuckets >= 2);

  job.Run("SURFLABEL CutFill, GRID, 25, 25, 0");
  int cutLabels = 0, fillLabels = 0;
  for (size_t i = 0; i < job.st.drawing.cadAnnotations.size(); ++i) {
    const auto& ann = job.st.drawing.cadAnnotations[i];
    if (ann.surfaceLabelKind != kGridSpotLabelKind) continue;
    if (job.st.drawing.cadAnnotationAttrs[i].color == "#991B1B") ++cutLabels;
    if (job.st.drawing.cadAnnotationAttrs[i].color == "#166534") ++fillLabels;
  }
  CHECK(cutLabels > 0);
  CHECK(fillLabels > 0);

  // Sub-ULP grid spacing outside the surface must terminate immediately instead of looping forever.
  job.Run("SURFLABEL CutFill, GRID, 2000500, 1000500, 2000500, 1000500, 1e-20, 1e-20, 0");
  CHECK(job.log.back().find("no grid intersections") != std::string::npos);

  // Extreme elevation ranges still obey the requested band cap.
  job.Run("SURFACECREATE DeepCut");
  job.Run("SURFACEADDPOINT DeepCut, 2000000, 1000000, -10000");
  job.Run("SURFACEADDPOINT DeepCut, 2000100, 1000000, 10000");
  job.Run("SURFACEADDPOINT DeepCut, 2000100, 1000100, 10000");
  job.Run("SURFACEADDPOINT DeepCut, 2000000, 1000100, -10000");
  job.Run("SURFACEREBUILD DeepCut");
  job.Run("VOLUMESURFACE ExtremeVol, Ground, DeepCut");
  surfedit::RunAnalysisBands(job.st, static_cast<int>(job.st.drawing.cadSurfaces.size()) - 1, 12, job.log);
  const SurfaceStyle* extremeStyle = SurfaceStyles::Resolve(
      job.st.drawing.surfaceStyles, job.st.drawing.cadSurfaces.back().styleName);
  REQUIRE(extremeStyle != nullptr);
  CHECK(extremeStyle->bands.size() <= 12);
}

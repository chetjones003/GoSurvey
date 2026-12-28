// Ground, surfaces and survey points from a scan (issue #1953): the surface follows the scan only when asked to, keeps its
// points without it, and every survey point is a point of the scan.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "CadCommands.hpp"
#include "CadCoordinateFrame.hpp"
#include "CadSurfaceEdit.hpp"
#include "GsIoTestSupport.hpp"
#include "PointCloud/ScanDrawing.hpp"

using Catch::Approx;

namespace {

double Ground(double x, double y) { return 100.0 + 0.05 * x + 2.0 * std::sin(x / 20.0) * std::cos(y / 25.0); }

/// A site 120 ft square, points a foot apart: ground, and a flat roof 12 ft up over x and y 40 to 70. No classes.
pointcloud::PointSet Site() {
  pointcloud::PointSet p;
  for (int x = 0; x < 120; ++x)
    for (int y = 0; y < 120; ++y) {
      const double px = x + 0.25, py = y + 0.25;
      const bool roof = px > 40 && px < 70 && py > 40 && py < 70;
      p.xyz.insert(p.xyz.end(), {px, py, roof ? 116.0 : Ground(px, py)});
    }
  return p;
}

struct Drawing : ScanDrawing {
  explicit Drawing(const char* name) : ScanDrawing(name, Site()) {}
  Drawing(const char* name, const pointcloud::PointSet& points) : ScanDrawing(name, points) {}

  template <class Tick, class Running>
  void wait(Tick tick, Running running) {
    for (int i = 0; i < 2000 && running(); ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      tick();
    }
    REQUIRE_FALSE(running());
  }
  void findGround(const std::string& line = "POINTCLOUDGROUND") {
    type(line);
    wait([this] { TickPointCloudClassify(st, log); }, [this] { return static_cast<bool>(st.pointCloudClassifyAsync); });
  }
  void readSurfaces() {
    wait([this] { TickPointCloudSurfaces(st, log); }, [this] { return static_cast<bool>(st.pointCloudSurfaceAsync); });
  }
  void surfaceFrom(const std::string& line) {
    type(line);
    REQUIRE(st.pointCloudSurfaceAsync);
    readSurfaces();
  }
  void grid(const std::string& line) {
    type(line);
    REQUIRE(st.pointCloudGridAsync);
    wait([this] { TickPointCloudGrid(st, log); }, [this] { return static_cast<bool>(st.pointCloudGridAsync); });
  }
  /// Lets background rebuilds land.
  void settle() {
    EnsureEntityIds(st);  // as the editor does every tick
    TickSurfaceRebuilds(st, log);
    wait([this] { TickSurfaceRebuilds(st, log); }, [this] { return !st.surfaceRebuildAsync.empty(); });
  }
  const CadSurface& surface() const { return st.drawing.cadSurfaces.front(); }
  double at(double x, double y) const {
    double z = -1.0;
    REQUIRE(SurfaceSnapElevation(st, x, y, &z));
    return z;
  }
};

}  // namespace

TEST_CASE("POINTCLOUDGROUND gives the ground class 2 and leaves the roof", "[pointcloud][ground]") {
  Drawing d("gosurvey_ground.las");
  d.findGround();
  const CadPointCloud& pc = d.cloud();
  REQUIRE(pc.classes.size() == 120u * 120u);
  int wrong = 0;
  for (std::size_t i = 0; i < pc.classes.size(); ++i)
    wrong += (pc.classes[i] == 2) != (pc.pointsXyz[i * 3 + 2] < 115.0) ? 1 : 0;
  CHECK(wrong < 40);
  CHECK(d.st.pointCloudDisplay.colorScheme == PointCloudColorScheme::Classification);

  // The scan itself gives the same.
  const pointcloud::PointSet all = d.scan.read(*pc.view);
  CHECK(std::count(all.classes.begin(), all.classes.end(), 2) == std::count(pc.classes.begin(), pc.classes.end(), 2));

  // It is there now, so it is used, unless it is asked for again.
  d.type("POINTCLOUDGROUND");
  CHECK_FALSE(d.st.pointCloudClassifyAsync);
  CHECK(d.logged("used as it is"));
  d.type("UNDO");
  CHECK_FALSE(d.cloud().view);
}

TEST_CASE("POINTCLOUDGROUND refuses settings it cannot use", "[pointcloud][ground]") {
  Drawing d("gosurvey_ground_bad.las");
  for (const char* line : {"POINTCLOUDGROUND 0", "POINTCLOUDGROUND 60 -5", "POINTCLOUDGROUND 60 20 0.5 9", "POINTCLOUDGROUND wide"}) {
    INFO(line);
    d.type(line);
    CHECK_FALSE(d.st.pointCloudClassifyAsync);
  }
}

TEST_CASE("Lengths default to round ones in the drawing's units", "[pointcloud][ground]") {
  AppCommandState st;
  st.drawing.drawingInsUnits = 2;
  CHECK(PointCloudGroundSettings(st).objectSize == Approx(60.0));
  CHECK(PointCloudGroundSettings(st).height == Approx(0.5));
  st.drawing.drawingInsUnits = 6;
  CHECK(PointCloudGroundSettings(st).objectSize == Approx(18.0));
  CHECK(PointCloudGroundSettings(st).height == Approx(0.15));
}

TEST_CASE("Lengths used last are the same lengths in a drawing with other units", "[pointcloud][ground]") {
  Drawing d("gosurvey_units.las");
  d.st.drawing.drawingInsUnits = 2;
  d.findGround("POINTCLOUDGROUND 40 25 1");
  d.surfaceFrom("POINTCLOUDSURFACE EG, WITHIN 0.5");
  d.grid("POINTCLOUDGRID 50");
  d.st.drawing.drawingInsUnits = 6;
  CHECK(PointCloudGroundSettings(d.st).objectSize == Approx(12.192).margin(1e-3));
  CHECK(PointCloudGroundSettings(d.st).slope == Approx(0.25));
  CHECK(PointCloudGroundSettings(d.st).height == Approx(0.3048).margin(1e-4));
  CHECK(PointCloudSurfaceSettings(d.st).tolerance == Approx(0.1524).margin(1e-4));
  CHECK(PointCloudGridSpacing(d.st) == Approx(15.24).margin(1e-3));
}

TEST_CASE("POINTCLOUDGROUND leaves a scan that has its ground alone while it does the other", "[pointcloud][ground]") {
  Drawing d("gosurvey_ground_mixed.las");
  ScanDrawing classed("gosurvey_ground_classed.las");
  d.st.drawing.cadPointClouds.push_back(classed.st.drawing.cadPointClouds.front());
  EntityAttributes attr;
  attr.id = 78;
  d.st.drawing.cadPointCloudAttrs.push_back(attr);
  d.findGround();
  CHECK(d.logged("1 of the scans have their ground already"));
  CHECK(d.cloud().view);
  CHECK(d.st.drawing.cadPointClouds.back() == classed.st.drawing.cadPointClouds.front());
  CHECK(PointCloudGroundInUse(d.st).without.empty());
}

TEST_CASE("POINTCLOUDSURFACE builds within the tolerance, under a building and all", "[pointcloud][surface]") {
  Drawing d("gosurvey_surface.las");
  d.surfaceFrom("POINTCLOUDSURFACE EG");
  CHECK(d.st.drawing.cadSurfaces.empty());
  CHECK(d.logged("Find the ground first"));

  d.findGround();
  d.surfaceFrom("POINTCLOUDSURFACE EG, WITHIN 0.05");
  REQUIRE(d.st.drawing.cadSurfaces.size() == 1);
  REQUIRE(d.surface().tin);
  CHECK(d.surface().vertexCount() < 120 * 120 / 4);
  for (const auto& [x, y] : {std::pair{20.0, 30.0}, {90.5, 100.0}, {110.0, 15.0}})
    CHECK(d.at(x, y) == Approx(Ground(x, y)).margin(0.07));
  CHECK(d.at(55.0, 55.0) < 110.0);  // bridged, not over the roof
  CHECK(d.logged("from the surface on average"));

  d.type("UNDO");
  CHECK(d.st.drawing.cadSurfaces.empty());
}

TEST_CASE("Even spacing widens to stay within the most points", "[pointcloud][surface]") {
  Drawing d("gosurvey_surface_even.las");
  d.surfaceFrom("POINTCLOUDSURFACE All, ALL, EVERY 10");
  CHECK(d.surface().vertexCount() == 144);
  CHECK(d.at(55.0, 55.0) > 115.0);  // every point, so the roof
  d.surfaceFrom("POINTCLOUDSURFACE All, EVERY 2, MAX 500");
  CHECK(d.st.drawing.cadSurfaces.size() == 1);  // the same surface, read again
  CHECK(d.surface().vertexCount() <= 500);
  CHECK(d.surface().vertexCount() > 300);
  CHECK(d.logged("instead of 2"));
}

TEST_CASE("POINTCLOUDSURFACE refuses what it cannot do", "[pointcloud][surface]") {
  Drawing d("gosurvey_surface_bad.las");
  d.type("SURFACECREATE Taken");
  for (const char* line : {"POINTCLOUDSURFACE", "POINTCLOUDSURFACE Taken", "POINTCLOUDSURFACE A, WITHIN 0", "POINTCLOUDSURFACE A, MAX 5",
                           "POINTCLOUDSURFACE A, NEARLY"}) {
    INFO(line);
    d.type(line);
    CHECK_FALSE(d.st.pointCloudSurfaceAsync);
  }
}

TEST_CASE("A surface waits for a rebuild when its scan changes", "[pointcloud][surface]") {
  Drawing d("gosurvey_surface_link.las");
  d.findGround();
  d.surfaceFrom("POINTCLOUDSURFACE EG");
  d.settle();
  CHECK(SurfaceRebuildStateOf(d.st, 0) == SurfaceState::Current);
  const auto tin = d.surface().tin;

  // Something else in the drawing, or a class it does not use, is nothing to it.
  d.type("LINE");
  d.type("0,0");
  d.type("5,5");
  CancelActiveCommand(d.st, d.log);
  REQUIRE(d.st.drawing.userLinesFlat.size() == 6);
  d.type("POINTCLOUDCLASSES HIDE 1");
  d.settle();
  CHECK(d.surface().tin == tin);
  CHECK(SurfaceRebuildStateOf(d.st, 0) == SurfaceState::Current);

  d.type("POINTCLOUDCLIP RECTANGLE INSIDE");
  d.type("0,0");
  d.type("60,60");
  REQUIRE(d.cloud().view->clips.size() == 1);
  TickPointCloudSurfaces(d.st, d.log);
  d.settle();
  CHECK(SurfaceRebuildStateOf(d.st, 0) == SurfaceState::ScanChanged);
  CHECK(d.logged("is out of date"));
  CHECK(d.surface().tin == tin);

  d.type("SURFACEREBUILD EG");
  CHECK(SurfaceRebuildStateOf(d.st, 0) == SurfaceState::Rebuilding);
  d.readSurfaces();
  d.settle();
  CHECK(SurfaceRebuildStateOf(d.st, 0) == SurfaceState::Current);
  double z = 0.0;
  CHECK_FALSE(SurfaceSnapElevation(d.st, 90.0, 90.0, &z));
  CHECK(SurfaceSnapElevation(d.st, 20.0, 20.0, &z));

  // Undo takes the rebuild back, and with it the state.
  d.type("UNDO");
  d.settle();
  CHECK(SurfaceRebuildStateOf(d.st, 0) == SurfaceState::ScanChanged);
  CHECK(SurfaceSnapElevation(d.st, 90.0, 90.0, &z));
}

TEST_CASE("Hiding a class the surface does not use is nothing to it, though nothing was hidden before", "[pointcloud][surface]") {
  Drawing d("gosurvey_surface_classed.las", ScanFixture::Block(true));
  REQUIRE_FALSE(d.cloud().view);
  d.surfaceFrom("POINTCLOUDSURFACE EG");
  d.settle();
  d.type("POINTCLOUDCLASSES HIDE 5");
  REQUIRE(d.cloud().view);
  d.settle();
  CHECK(SurfaceRebuildStateOf(d.st, 0) == SurfaceState::Current);
  d.type("POINTCLOUDCLASSES HIDE 2");
  d.settle();
  CHECK(SurfaceRebuildStateOf(d.st, 0) == SurfaceState::ScanChanged);
}

TEST_CASE("Rebuilding every surface is one step to undo", "[pointcloud][surface]") {
  Drawing d("gosurvey_surface_all.las");
  d.surfaceFrom("POINTCLOUDSURFACE A, ALL");
  d.type("SURFACECREATE Other");  // has no scan to wait for
  d.settle();
  d.type("POINTCLOUDCLIP RECTANGLE INSIDE");
  d.type("0,0");
  d.type("60,60");
  const std::size_t steps = CadActiveUndoStackSize(d.st);
  d.type("SURFACEREBUILD");
  CHECK(CadActiveUndoStackSize(d.st) == steps);
  d.readSurfaces();
  CHECK(CadActiveUndoStackSize(d.st) == steps + 1);
  d.settle();
  CHECK(SurfaceRebuildStateOf(d.st, 0) == SurfaceState::Current);
}

TEST_CASE("A scan replaced by one with as many points marks its surface", "[pointcloud][surface]") {
  Drawing d("gosurvey_surface_replaced.las");
  d.surfaceFrom("POINTCLOUDSURFACE A, ALL");
  d.settle();
  const std::string saved = SerializeGoSurveyJson(d.st);
  auto replaced = std::make_shared<CadPointCloud>(d.cloud());
  ++replaced->scanVersion;
  d.st.drawing.cadPointClouds.front() = replaced;
  d.settle();
  CHECK(SurfaceRebuildStateOf(d.st, 0) == SurfaceState::ScanChanged);

  // Also when it was replaced while the drawing was closed.
  std::filesystem::remove(d.scan.cache);
  AppCommandState without;
  std::vector<std::string> log;
  REQUIRE(LoadGoSurveyFromJsonUtf8(without, saved, log));
  CHECK_FALSE(SurfaceScanChanged(without, without.drawing.cadSurfaces.front()));  // a scan that is not there has not changed
  pointcloud::PointSet higher = Site();
  higher.xyz[2] += 5.0;
  d.scan.build(higher, "another scan");
  AppCommandState with;
  REQUIRE(LoadGoSurveyFromJsonUtf8(with, saved, log));
  CHECK(SurfaceScanChanged(with, with.drawing.cadSurfaces.front()));
  CHECK(with.drawing.cadPointClouds.front()->sampleStale);
}

TEST_CASE("A read-only surface or project keeps its link to the scan", "[pointcloud][surface]") {
  Drawing d("gosurvey_surface_readonly.las");
  d.surfaceFrom("POINTCLOUDSURFACE A, ALL");
  d.settle();
  const std::size_t steps = CadActiveUndoStackSize(d.st);
  d.st.drawing.cadSurfaces.front().dataShortcutReadOnly = true;
  CHECK_FALSE(surfedit::RemoveDefinitionItem(d.st, 0, surfedit::DefinitionKind::Scan, 0, d.log));
  d.type("POINTCLOUDSURFACE A, EVERY 10");
  CHECK_FALSE(d.st.pointCloudSurfaceAsync);
  CHECK(d.logged("read-only"));
  CHECK(d.surface().scan.linked());
  CHECK(CadActiveUndoStackSize(d.st) == steps);
  d.st.drawing.cadSurfaces.front().dataShortcutReadOnly = false;
  CHECK(surfedit::RemoveDefinitionItem(d.st, 0, surfedit::DefinitionKind::Scan, 0, d.log));
  CHECK_FALSE(d.surface().scan.linked());
}

TEST_CASE("The document origin may move while a scan is read", "[pointcloud][surface]") {
  Drawing d("gosurvey_surface_moved.las");
  d.type("POINTCLOUDSURFACE A, ALL, WITHIN 0.05");
  REQUIRE(d.st.pointCloudSurfaceAsync);
  CadCoord::ApplyDocumentOriginRebase(d.st, 5000.0, -3000.0, nullptr);
  d.readSurfaces();
  REQUIRE(d.st.drawing.cadSurfaces.size() == 1);
  d.settle();
  CHECK(SurfaceRebuildStateOf(d.st, 0) == SurfaceState::Current);
  CHECK(d.at(20.0 - 5000.0, 30.0 + 3000.0) == Approx(Ground(20.0, 30.0)).margin(0.07));
}

TEST_CASE("Another drawing coming to the front stops the scans being read", "[pointcloud][surface]") {
  Drawing d("gosurvey_surface_tab.las");
  d.st.documents.resize(1);
  SaveDocumentToSnapshot(d.st, 0);
  d.type("POINTCLOUDSURFACE A, ALL");
  REQUIRE(d.st.pointCloudSurfaceAsync);
  RestoreDocumentFromSnapshot(d.st, 0);
  REQUIRE(d.st.pointCloudSurfaceAsync);
  CHECK(d.st.pointCloudSurfaceAsync->cancelRequested);
  d.readSurfaces();
  CHECK(d.st.drawing.cadSurfaces.empty());
}

TEST_CASE("A surface name in quotes may have a comma", "[pointcloud][surface]") {
  Drawing d("gosurvey_surface_comma.las");
  d.surfaceFrom("POINTCLOUDSURFACE \"EG, north\", ALL");
  REQUIRE(d.st.drawing.cadSurfaces.size() == 1);
  CHECK(d.surface().name == "EG, north");
}

TEST_CASE("A surface outlives its scan, a save and a moved origin", "[pointcloud][surface]") {
  Drawing d("gosurvey_surface_save.las");
  d.findGround();
  d.surfaceFrom("POINTCLOUDSURFACE EG");
  d.settle();
  const int vertices = d.surface().vertexCount();

  AppCommandState back;
  std::vector<std::string> log;
  REQUIRE(LoadGoSurveyFromJsonUtf8(back, SerializeGoSurveyJson(d.st), log));
  REQUIRE(back.drawing.cadSurfaces.size() == 1);
  CHECK(*back.drawing.cadSurfaces.front().scan.points == *d.surface().scan.points);
  CHECK_FALSE(SurfaceScanChanged(back, back.drawing.cadSurfaces.front()));

  CadCoord::ApplyDocumentOriginRebase(d.st, 5000.0, -3000.0, nullptr);
  CHECK_FALSE(SurfaceScanChanged(d.st, d.surface()));
  BumpCadGpuCache(d.st);
  d.settle();
  CHECK(d.at(20.0 - 5000.0, 30.0 + 3000.0) == Approx(Ground(20.0, 30.0)).margin(0.15));

  d.st.drawing.cadPointClouds.clear();
  d.st.drawing.cadPointCloudAttrs.clear();
  BumpCadGpuCache(d.st);
  d.type("SURFACEREBUILD EG");
  CHECK_FALSE(d.st.pointCloudSurfaceAsync);
  CHECK(d.logged("keeps the points it has"));
  CHECK(d.surface().vertexCount() == vertices);
}

TEST_CASE("Cancelling the read of a scan leaves the drawing alone", "[pointcloud][surface]") {
  Drawing d("gosurvey_surface_cancel.las");
  d.type("POINTCLOUDSURFACE A, ALL");
  REQUIRE(d.st.pointCloudSurfaceAsync);
  d.st.pointCloudSurfaceAsync->cancelRequested = true;
  d.readSurfaces();
  CHECK(d.st.drawing.cadSurfaces.empty());
  d.type("POINTCLOUDGRID 20");
  REQUIRE(d.st.pointCloudGridAsync);
  d.st.pointCloudGridAsync->cancelRequested = true;
  d.wait([&] { TickPointCloudGrid(d.st, d.log); }, [&] { return static_cast<bool>(d.st.pointCloudGridAsync); });
  CHECK(d.st.drawing.surveyPoints.empty());
}

TEST_CASE("POINTCLOUDGRID places numbered points of the scan itself", "[pointcloud][points]") {
  Drawing d("gosurvey_grid.las");
  d.findGround();
  d.st.drawing.createPointsNextId = 101;
  SurveyPoint taken;
  taken.id = 103;
  d.st.drawing.surveyPoints.push_back(taken);
  d.grid("POINTCLOUDGRID 20 EG SHOT");
  const auto& points = d.st.drawing.surveyPoints;
  // Crossings at 0 to 120 each way, less the ones on the roof: 40 to 60 each way is in it, and its edge.
  CHECK(points.size() > 40u);
  CHECK(points.size() <= 50u);
  std::set<int> ids;
  for (std::size_t i = 1; i < points.size(); ++i) {
    const SurveyPoint& p = points[i];
    ids.insert(p.id);
    CHECK(p.rawDescription == "EG SHOT");
    CHECK(p.elevation == Approx(Ground(p.easting, p.northing)).margin(1e-6));
    CHECK(std::hypot(p.easting - std::round(p.easting / 20) * 20, p.northing - std::round(p.northing / 20) * 20) <= 10.0);
  }
  CHECK(ids.size() == points.size() - 1);
  CHECK(*ids.begin() == 101);
  CHECK(ids.count(103) == 0);
  CHECK(d.st.drawing.createPointsNextId == *ids.rbegin() + 1);
  d.type("UNDO");
  CHECK(d.st.drawing.surveyPoints.size() == 1);

  d.grid("POINTCLOUDGRID 2 ALL");
  CHECK(d.st.drawing.surveyPoints.size() > 1000u);
}

TEST_CASE("POINTCLOUDGRID minds a changed scan, not a changed preview", "[pointcloud][points]") {
  Drawing d("gosurvey_grid_preview.las");
  d.st.drawing.createPointsNextId = 7;
  d.st.drawing.createPointsOpts.sequentialNumbering = false;
  const auto finish = [&] {
    d.wait([&] { TickPointCloudGrid(d.st, d.log); }, [&] { return static_cast<bool>(d.st.pointCloudGridAsync); });
  };
  d.type("POINTCLOUDGRID 20 ALL");
  REQUIRE(d.st.pointCloudGridAsync);
  auto moved = std::make_shared<CadPointCloud>(d.cloud());
  moved->placement.origin[0] += 1.0;
  const auto before = d.st.drawing.cadPointClouds.front();
  d.st.drawing.cadPointClouds.front() = moved;
  finish();
  CHECK(d.st.drawing.surveyPoints.empty());

  d.st.drawing.cadPointClouds.front() = before;
  d.type("POINTCLOUDGRID 20 ALL");
  d.st.drawing.cadPointClouds.front() = std::make_shared<CadPointCloud>(d.cloud());
  finish();
  CHECK_FALSE(d.st.drawing.surveyPoints.empty());
  CHECK(d.st.drawing.createPointsNextId == 7);  // numbers are not taken in turn
}

TEST_CASE("POINTCLOUDGRID refuses what would swamp the drawing", "[pointcloud][points]") {
  Drawing d("gosurvey_grid_bad.las");
  for (const char* line : {"POINTCLOUDGRID", "POINTCLOUDGRID 0", "POINTCLOUDGRID EG"}) {
    INFO(line);
    d.type(line);
    CHECK_FALSE(d.st.pointCloudGridAsync);
  }
  d.grid("POINTCLOUDGRID 0.001");
  CHECK(d.logged("too small"));
  d.grid("POINTCLOUDGRID 5 GROUND");
  CHECK(d.logged("no ground points"));
  CHECK(d.st.drawing.surveyPoints.empty());
}

TEST_CASE("POINTCLOUDPOINT takes the scan point clicked, with a code", "[pointcloud][points]") {
  Drawing d("gosurvey_point.las");
  d.st.viewportLastSurveyLayoutHeightPx = 800;
  d.st.viewportLastSurveyLayoutOrthoHalfH = 10.f;
  d.type("POINTCLOUDPOINT EP");
  REQUIRE(d.st.active == CadCommandKind::PointCloudPoint);
  const auto click = [&](double x, double y) {
    const ray3d::Ray ray{{x, y, 500.0}, {0.0, 0.0, -1.0}};
    SubmitViewportPick(d.st, x, y, d.log, false, false, &ray);
  };
  click(20.25, 30.25);
  click(400.0, 400.0);
  CHECK(d.logged("no scan point there"));
  d.type("ROOF");
  click(50.25, 50.25);
  d.type("");
  CHECK(d.st.active == CadCommandKind::None);
  const auto& points = d.st.drawing.surveyPoints;
  REQUIRE(points.size() == 2);
  CHECK(points[0].elevation == Approx(Ground(20.25, 30.25)));
  CHECK(points[0].rawDescription == "EP");
  CHECK(points[1].elevation == Approx(116.0));
  CHECK(points[1].rawDescription == "ROOF");
}

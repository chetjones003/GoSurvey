// POINTCLOUDCOMPARE and POINTCLOUDCLASH (issue #1953): the distances are right, hidden points do not count, and what is shown
// follows the drawing.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>

#include "PointCloud/ScanDrawing.hpp"
#include "pointcloud/CadPointCloudCompare.hpp"

using Catch::Approx;
using Kind = ScanClashes::Kind;
using ray3d::Vec3;

namespace {

/// A floor 40 ft square at z 10, points half a foot apart. It is 0.3 high over x 30 to 35, and there is a spot 0.5 low.
pointcloud::PointSet Floor() {
  pointcloud::PointSet p;
  for (int x = 0; x < 80; ++x)
    for (int y = 0; y < 80; ++y) {
      const double px = 0.25 + 0.5 * x, py = 0.25 + 0.5 * y;
      const double z = px > 30.0 && px < 35.0 ? 10.3 : x == 10 && y == 20 ? 9.5 : 10.0;
      p.xyz.insert(p.xyz.end(), {px, py, z});
      p.classes.push_back(px < 5.0 ? 7 : 2);
    }
  return p;
}

struct Drawing : ScanDrawing {
  explicit Drawing(const char* name) : ScanDrawing(name, Floor()) {}

  /// A level surface over x 0 to 38, so the scan reaches past its edge.
  void addSurface(const std::string& name, double z) {
    CadSurface s;
    s.name = name;
    auto tin = std::make_shared<CadTin>();
    tin->vertsXyz = {0, 0, z, 38, 0, z, 38, 40, z, 0, 40, z};
    tin->indices = {0, 1, 2, 0, 2, 3};
    s.tin = tin;
    st.drawing.cadSurfaces.push_back(s);
    st.drawing.cadSurfaceAttrs.emplace_back();
    BumpCadGpuCache(st);
    EnsureEntityIds(st);
  }
  void addCylinder(const Vec3& base, double radius, double height) {
    brep::Solid solid;
    brep::Problem why = brep::Problem::Ok;
    ucs::Ucs frame;
    frame.origin = base;
    REQUIRE(brep::MakeCylinder(frame, radius, height, &solid, &why));
    st.drawing.cadSolids.push_back(std::make_shared<const brep::Solid>(solid));
    st.drawing.cadSolidAttrs.emplace_back();
    BumpCadGpuCache(st);
  }
  void tick() { TickPointCloudCompare(st, log); }
  void run(const std::string& line) {
    type(line);
    INFO(log.back());
    REQUIRE(st.pointCloudCompareAsync);
    for (int i = 0; i < 4000 && st.pointCloudCompareAsync; ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      tick();
    }
    REQUIRE_FALSE(st.pointCloudCompareAsync);
  }
  /// The preview's deviation at a place, in feet; 99 for one that was not compared.
  double shownAt(double x, double y) const {
    const ScanDeviations::Cloud* c = st.pointCloudDisplay.deviations->of(st.drawing.cadPointClouds.front());
    REQUIRE(c);
    for (std::size_t i = 0; i < cloud().pointsXyz.size() / 3; ++i)
      if (cloud().pointsXyz[i * 3] == x && cloud().pointsXyz[i * 3 + 1] == y) {
        const pointcloud::Deviation d = (*c->preview)[i];
        return d == pointcloud::kNotCompared ? 99.0 : pointcloud::ToDistance(d, st.pointCloudDisplay.deviations->farthest);
      }
    FAIL("no such point");
    return 0.0;
  }
  std::string row(const std::string& what) const {
    for (const auto& [name, value] : ScanComparisonReport(st, *st.pointCloudComparison))
      if (name == what)
        return value;
    return {};
  }
};

}  // namespace

TEST_CASE("POINTCLOUDCOMPARE measures a scan above and below a surface", "[pointcloud][compare]") {
  Drawing d("pc-compare.las");
  d.addSurface("Design Floor", 10.0);
  const std::uint32_t revision = d.st.cadGpuRevision;
  d.run("POINTCLOUDCOMPARE SURFACE Design Floor, TOLERANCE 0.1");
  REQUIRE(d.st.pointCloudComparison);
  const pointcloud::DeviationSummary& s = d.st.pointCloudComparison->summary;
  CHECK(s.compared() == 76 * 80);
  CHECK(s.notCompared() == 4 * 80);  // past the edge of the surface
  CHECK(s.highest()->distance == Approx(0.3));
  CHECK(s.lowest()->distance == Approx(-0.5));
  CHECK(s.lowest()->at.x == Approx(5.25));
  CHECK(s.inBands(0.1)[3] == 66 * 80 - 1);
  CHECK(d.shownAt(32.25, 0.25) == Approx(0.3).margin(0.001));
  CHECK(d.shownAt(5.25, 10.25) == Approx(-0.5).margin(0.001));
  CHECK(d.shownAt(39.25, 0.25) == 99.0);
  CHECK(d.st.pointCloudDisplay.colorScheme == PointCloudColorScheme::Comparison);
  CHECK(d.row("Farthest below").find("0.5") == 0);
  CHECK(d.st.cadGpuRevision == revision);  // it only looks

  d.type("POINTCLOUDCOMPARE TOLERANCE 0.4");  // no new pass
  CHECK_FALSE(d.st.pointCloudCompareAsync);
  CHECK(d.st.pointCloudDisplay.deviationTolerance == 0.4);
  CHECK(s.inBands(0.4)[3] == 76 * 80 - 1);

  d.type("POINTCLOUDCOMPARE LOWEST");
  CHECK(d.st.viewportPanX == Approx(5.25));
  CHECK_FALSE(d.st.pointCloudMark.empty());

  const std::string file = d.st.pointCloudDisplay.deviations->clouds.front().file->path;
  CHECK(std::filesystem::exists(std::filesystem::u8path(file)));
  d.type("POINTCLOUDCOMPARE OFF");
  CHECK_FALSE(d.st.pointCloudComparison);
  CHECK(d.st.pointCloudMark.empty());
  CHECK(d.st.pointCloudDisplay.colorScheme == PointCloudColorScheme::Rgb);
  CHECK_FALSE(std::filesystem::exists(std::filesystem::u8path(file)));
}

TEST_CASE("A comparison leaves hidden points out and stays on the scan when it is clipped", "[pointcloud][compare]") {
  Drawing d("pc-compare-hidden.las");
  d.addSurface("EG", 10.0);
  d.type("POINTCLOUDCLASSES HIDE 7");
  d.run("POINTCLOUDCOMPARE");
  CHECK(d.st.pointCloudComparison->summary.compared() == 66 * 80);
  d.type("POINTCLOUDCLIP RECTANGLE INSIDE");
  d.type("20,5");
  d.type("37,30");
  REQUIRE(d.cloud().view);
  REQUIRE(d.cloud().view->clips.size() == 1);
  d.tick();
  CHECK(d.shownAt(32.25, 10.25) == Approx(0.3).margin(0.001));
  CHECK(d.st.pointCloudComparison->changed);  // the report still has the points that are clipped away
  d.type("POINTCLOUDUNCLIP ALL");
  d.type("POINTCLOUDCLASSES SHOW ALL");
  d.tick();
  CHECK(d.shownAt(5.25, 10.25) == Approx(-0.5).margin(0.001));
  CHECK(d.shownAt(0.25, 0.25) == 99.0);  // it was hidden when the scan was compared

  // Built again, the surface is not the one that was compared.
  d.run("POINTCLOUDCOMPARE");
  CHECK_FALSE(d.st.pointCloudComparison->changed);
  d.st.drawing.cadSurfaces.front().tin = std::make_shared<CadTin>(*d.st.drawing.cadSurfaces.front().tin);
  BumpCadGpuCache(d.st);
  d.tick();
  CHECK(d.st.pointCloudComparison->changed);
}

TEST_CASE("POINTCLOUDCOMPARE measures to solids from outside and inside", "[pointcloud][compare]") {
  Drawing d("pc-compare-solid.las");
  d.addCylinder({20.25, 20.25, 5.0}, 2.0, 10.0);
  d.run("POINTCLOUDCOMPARE OBJECTS, WITHIN 3");
  const auto& s = d.st.pointCloudComparison->summary;
  CHECK(s.lowest()->distance == Approx(-2.0).margin(0.01));  // the point on its axis
  CHECK(s.lowest()->at.x == Approx(20.25));
  CHECK(d.shownAt(23.25, 20.25) == Approx(1.0).margin(0.01));
  CHECK(d.shownAt(1.25, 1.25) == 99.0);
}

TEST_CASE("A scan that was turned and moved is measured where it is, in the preview as in the cache", "[pointcloud][compare]") {
  Drawing d("pc-compare-moved.las");
  auto moved = std::make_shared<CadPointCloud>(d.cloud());
  moved->placement.origin[0] = 40.0;  // a quarter turn, then moved, and 0.1 up
  moved->placement.origin[2] = 0.1;
  moved->placement.xAxis[0] = moved->placement.yAxis[1] = 0.0;
  moved->placement.xAxis[1] = 1.0;
  moved->placement.yAxis[0] = -1.0;
  for (std::size_t i = 0; i < moved->pointsXyz.size(); i += 3) {
    double p[3];
    moved->placement.toDrawing(moved->pointsXyz[i], moved->pointsXyz[i + 1], moved->pointsXyz[i + 2], p);
    std::copy(p, p + 3, &moved->pointsXyz[i]);
  }
  d.st.drawing.cadPointClouds.front() = moved;
  d.addSurface("EG", 10.0);
  d.run("POINTCLOUDCOMPARE");
  const auto& s = d.st.pointCloudComparison->summary;
  CHECK(s.highest()->distance == Approx(0.4));
  CHECK(s.lowest()->distance == Approx(-0.4));
  CHECK(s.lowest()->at.x == Approx(29.75));  // it was at 5.25, 10.25
  CHECK(s.lowest()->at.y == Approx(5.25));
  std::int64_t compared = 0;
  std::array<std::int64_t, pointcloud::kDeviationBands> shown{};
  for (const pointcloud::Deviation off : *d.st.pointCloudDisplay.deviations->clouds.front().preview)
    if (off != pointcloud::kNotCompared) {
      ++compared;
      ++shown[pointcloud::DeviationBandOf(pointcloud::ToDistance(off, s.farthest()), 0.2)];
    }
  CHECK(compared == s.compared());  // the preview of so small a scan is all of it
  CHECK(shown == s.inBands(0.2));
}

TEST_CASE("A comparison comes back with its drawing", "[pointcloud][compare]") {
  Drawing d("pc-compare-tabs.las");
  d.addSurface("Pond,North", 10.0);
  CadPipeRun run;
  run.nominalSize = "4in";
  run.vertsXyz = {8.0, 5.0, 12.0, 28.0, 5.0, 12.0};
  d.st.drawing.cadPipeRuns.push_back(run);
  d.st.drawing.cadPipeRunAttrs.emplace_back();
  BumpCadGpuCache(d.st);
  d.run("POINTCLOUDCOMPARE \"SURFACE Pond,North\"");
  d.run("POINTCLOUDCLASH");
  d.st.documents.resize(2);
  SaveDocumentToSnapshot(d.st, 0);
  RestoreDocumentFromSnapshot(d.st, 1);
  d.tick();
  CHECK_FALSE(d.st.pointCloudComparison);
  CHECK_FALSE(d.st.pointCloudClashes);
  CHECK(d.st.pointCloudDisplay.colorScheme == PointCloudColorScheme::Rgb);
  RestoreDocumentFromSnapshot(d.st, 0);
  d.tick();
  REQUIRE(d.st.pointCloudComparison);
  REQUIRE(d.st.pointCloudClashes);
  CHECK(d.shownAt(32.25, 0.25) == Approx(0.3).margin(0.001));
  CHECK_FALSE(d.st.pointCloudComparison->changed);
  CHECK_FALSE(d.st.pointCloudClashes->changed);  // though the solids of the pipe were made again
}

TEST_CASE("POINTCLOUDCOMPARE says what is missing", "[pointcloud][compare]") {
  Drawing d("pc-compare-refuse.las");
  const auto refused = [&](const std::string& line, const std::string& why) {
    INFO(line);
    d.type(line);
    CHECK_FALSE(d.st.pointCloudCompareAsync);
    CHECK(d.log.back().find(why) != std::string::npos);
  };
  refused("POINTCLOUDCOMPARE", "no surface, solid or pipe");
  refused("POINTCLOUDCOMPARE OBJECTS", "no visible solid");
  refused("POINTCLOUDCOMPARE HIGHEST", "compare a scan first");
  d.addSurface("A", 10.0);
  d.addSurface("B", 11.0);
  refused("POINTCLOUDCOMPARE", "several surfaces");
  refused("POINTCLOUDCOMPARE SURFACE C", "no surface named \"C\"");
  refused("POINTCLOUDCOMPARE SURFACE A, TOLERANCE 3", "more than the tolerance");
  refused("POINTCLOUDCOMPARE SURFACE A, TOLERANCE -1", "use POINTCLOUDCOMPARE");
  refused("POINTCLOUDCOMPARE SURFACE A, WITHIN", "use POINTCLOUDCOMPARE");
  d.addCylinder({20, 20, 5}, 1, 1);
  refused("POINTCLOUDCOMPARE", "say what to compare");
  d.addSurface("Far", 500.0);
  d.run("POINTCLOUDCOMPARE SURFACE Far");
  CHECK_FALSE(d.st.pointCloudComparison);
  CHECK(d.log.back().find("no scan point is within") != std::string::npos);
}

TEST_CASE("POINTCLOUDCLASH finds what runs into the scan, what is close and the closest gap", "[pointcloud][clash]") {
  Drawing d("pc-clash.las");
  d.addCylinder({10.25, 10.25, 14.0}, 1.0, 5.0);     // 4 ft over the floor
  d.addCylinder({20.25, 20.25, 9.0}, 1.0, 5.0);      // through it
  d.addCylinder({15.25, 30.25, 10.15}, 1.0, 5.0);    // 0.15 over it
  d.addCylinder({10.25, 30.25, 9.97}, 1.0, 5.0);     // 0.03 into it: within the overlap that is let be
  d.addCylinder({300.0, 300.0, 9.0}, 1.0, 5.0);      // nowhere near
  d.run("POINTCLOUDCLASH");
  REQUIRE(d.st.pointCloudClashes);
  const ScanClashes& c = *d.st.pointCloudClashes;
  REQUIRE(c.rows.size() == 5);
  CHECK(c.rows[0].object == 1);
  CHECK(c.rows[0].kind == Kind::Clash);
  CHECK(c.rows[0].gap == Approx(-1.0).margin(0.01));  // on its axis, a foot from the side and the end
  CHECK(c.rows[0].inside > 5);
  CHECK(c.rows[1].object == 3);
  CHECK(c.rows[1].kind == Kind::TooClose);
  CHECK(c.rows[1].gap == Approx(-0.03));
  CHECK(c.rows[2].object == 2);
  CHECK(c.rows[2].kind == Kind::TooClose);
  CHECK(c.rows[2].gap == Approx(0.15));
  CHECK(c.rows[3].object == 0);
  CHECK(c.rows[3].kind == Kind::Clear);
  CHECK(c.rows[3].gap == Approx(4.0));
  CHECK(c.rows[4].kind == Kind::NothingNear);

  d.type("POINTCLOUDCLASH SHOW 3");
  CHECK(c.shown == 2);
  CHECK(d.st.viewportPanX == Approx(15.25).margin(1.0));
  d.type("POINTCLOUDCLASH SHOW 6");
  CHECK(d.logged("1 to 5"));

  d.type("POINTCLOUDCLASH DRAW");
  CHECK(d.st.drawing.userLineAttrs.size() == 3);
  d.tick();
  CHECK_FALSE(c.changed);  // the lines are nothing to do with it
  DoUndo(d.st, d.log);
  CHECK(d.st.drawing.userLineAttrs.empty());

  d.st.drawing.cadSolids.erase(d.st.drawing.cadSolids.begin());
  d.st.drawing.cadSolidAttrs.erase(d.st.drawing.cadSolidAttrs.begin());
  BumpCadGpuCache(d.st);
  d.tick();
  CHECK(d.st.pointCloudClashes->changed);
  d.type("POINTCLOUDCLASH DRAW");
  CHECK(d.logged("changed since"));
  CHECK(d.st.drawing.userLineAttrs.empty());
}

TEST_CASE("POINTCLOUDCLASH checks the selected objects and leaves hidden points out", "[pointcloud][clash]") {
  Drawing d("pc-clash-selected.las");
  d.addCylinder({2.25, 20.25, 9.0}, 1.0, 5.0);
  d.addCylinder({20.25, 20.25, 9.0}, 1.0, 5.0);
  d.st.selection.push_back({SelectedEntity::Type::Solid, 0});
  d.run("PCCLASH CLEARANCE 0.5");
  REQUIRE(d.st.pointCloudClashes->rows.size() == 1);
  CHECK(d.st.pointCloudClashes->rows[0].kind == Kind::Clash);
  d.st.selection.clear();
  d.type("POINTCLOUDCLASSES HIDE 7");
  d.st.selection.push_back({SelectedEntity::Type::Solid, 0});
  d.run("PCCLASH");
  CHECK(d.st.pointCloudClashes->clearance == Approx(0.5));  // as used last
  CHECK(d.st.pointCloudClashes->rows[0].kind == Kind::Clear);
  CHECK(d.st.pointCloudClashes->rows[0].gap == Approx(2.0).margin(0.01));
}

TEST_CASE("The bore of a pipe is inside it for a scan", "[pointcloud][clash]") {
  Drawing d("pc-clash-pipe.las");
  CadPipeRun run;
  run.nominalSize = "8in";
  run.vertsXyz = {8.0, 12.25, 10.0, 28.0, 12.25, 10.0};
  d.st.drawing.cadPipeRuns.push_back(run);
  d.st.drawing.cadPipeRunAttrs.emplace_back();
  BumpCadGpuCache(d.st);
  d.run("POINTCLOUDCLASH");
  const ScanClashes& c = *d.st.pointCloudClashes;
  REQUIRE(c.rows.size() == 1);
  CHECK(c.design.objects[0].name == "Pipe 8in");
  CHECK(c.rows[0].kind == Kind::Clash);
  CHECK(c.rows[0].gap == Approx(-8.625 / 24.0).margin(0.005));  // the floor goes through its axis
  CHECK_FALSE(c.changed);
}

TEST_CASE("Several pipes are told apart when the clash list is checked for changes", "[pointcloud][clash]") {
  Drawing d("pc-clash-pipes.las");
  for (const double y : {5.0, 12.25, 20.0}) {
    CadPipeRun run;
    run.nominalSize = "4in";
    run.vertsXyz = {8.0, y, 12.0, 28.0, y, 12.0};
    d.st.drawing.cadPipeRuns.push_back(run);
    d.st.drawing.cadPipeRunAttrs.emplace_back();
  }
  BumpCadGpuCache(d.st);
  d.run("POINTCLOUDCLASH");
  REQUIRE(d.st.pointCloudClashes->rows.size() == 3);
  CHECK_FALSE(d.st.pointCloudClashes->changed);
  d.st.drawing.cadPipeRuns[1].vertsXyz[2] = 13.0;
  BumpCadGpuCache(d.st);
  d.tick();
  CHECK(d.st.pointCloudClashes->changed);
}

TEST_CASE("A pipe that ends at the scan touches it and does not clash", "[pointcloud][clash]") {
  Drawing d("pc-clash-pipe-end.las");
  CadPipeRun run;
  run.nominalSize = "8in";
  run.vertsXyz = {20.25, 20.25, 9.98, 20.25, 20.25, 18.0};  // 0.02 into the floor, with a scan point in the middle of its end
  d.st.drawing.cadPipeRuns.push_back(run);
  d.st.drawing.cadPipeRunAttrs.emplace_back();
  BumpCadGpuCache(d.st);
  d.run("POINTCLOUDCLASH");
  CHECK(d.st.pointCloudClashes->rows[0].kind == Kind::TooClose);
  CHECK(d.st.pointCloudClashes->rows[0].gap == Approx(-0.02).margin(0.001));
}

TEST_CASE("Nothing is inside a mesh that does not close, and an object without a shape is not called clear", "[pointcloud][clash]") {
  Drawing d("pc-clash-mesh.las");
  for (const bool shape : {true, false}) {
    auto mesh = std::make_shared<CadMesh>();
    mesh->sourceName = shape ? "Sheet" : "Empty";
    if (shape) {
      mesh->vertsXyz = {10, 10, 12, 20, 10, 12, 20, 20, 12};
      mesh->indices = {0, 1, 2};  // it faces up, so the floor is behind it
    }
    d.st.drawing.cadMeshes.push_back(mesh);
    d.st.drawing.cadMeshAttrs.emplace_back();
  }
  BumpCadGpuCache(d.st);
  d.run("POINTCLOUDCLASH");
  const ScanClashes& c = *d.st.pointCloudClashes;
  REQUIRE(c.rows.size() == 2);
  CHECK(c.design.objects[c.rows[0].object].name == "Empty");
  CHECK(c.rows[0].kind == Kind::NotChecked);
  CHECK(c.rows[1].kind == Kind::Clear);
  CHECK(c.rows[1].gap == Approx(2.0));
  CHECK(d.logged("not checked"));

  CHECK_FALSE(c.changed);
  d.addCylinder({20.25, 20.25, 9.0}, 1.0, 5.0);  // everything that is shown was checked, and this was not
  d.tick();
  CHECK(d.st.pointCloudClashes->changed);
}

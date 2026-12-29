// POINTCLOUDSTEEL, POINTCLOUDTANK, POINTCLOUDFACE and POINTCLOUDEDGE (issue #1953): what is placed is what was scanned unless
// squared up, in one undo step.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include <GoSurvey/Document/StandardSteelShapes.hpp>

#include "PointCloud/ShapeDrawing.hpp"
#include "PointCloud/ShapeScan.hpp"

namespace {

using Catch::Approx;
using ray3d::Add;
using ray3d::Cross;
using ray3d::Dot;
using ray3d::Normalize;
using ray3d::Scale;
using ray3d::Sub;
using ray3d::Vec3;

constexpr double kPi = 3.14159265358979323846;

/// The lowest and highest corner of a solid.
std::pair<Vec3, Vec3> Box(const brep::Solid& solid) {
  std::vector<double> edges;
  brep::Problem why = brep::Problem::Ok;
  REQUIRE(brep::TessellateEdges(solid, 0.01, &edges, &why));
  Vec3 low{1e300, 1e300, 1e300}, high{-1e300, -1e300, -1e300};
  for (std::size_t i = 0; i + 2 < edges.size(); i += 3) {
    low = {std::min(low.x, edges[i]), std::min(low.y, edges[i + 1]), std::min(low.z, edges[i + 2])};
    high = {std::max(high.x, edges[i]), std::max(high.y, edges[i + 1]), std::max(high.z, edges[i + 2])};
  }
  return {low, high};
}

std::vector<Vec3> Polyline(const AppCommandState& st, std::size_t i) {
  std::vector<Vec3> out;
  const auto& d = st.drawing;
  for (int v = d.userPolylineOffsets[i]; v < d.userPolylineOffsets[i + 1]; ++v)
    out.push_back({d.userPolylineVerts[v * 3], d.userPolylineVerts[v * 3 + 1], d.userPolylineVerts[v * 3 + 2]});
  return out;
}

/// The front and side of a column, 0.5 degrees off plumb, on a floor.
ShapeScan Column(const char* name = "W12x26", SteelStandard standard = SteelStandard::Aisc) {
  ShapeScan scan;
  scan.noise = std::normal_distribution<double>(0.0, 0.003);
  const StandardSteelShape* shape = FindStandardSteelShape(name, standard);
  REQUIRE(shape);
  const Vec3 from{10, 20, 0}, along{0.1, 0, 12}, z = Normalize(along), x = Normalize(Cross({0, 1, 0}, z)), y = Cross(z, x);
  const auto outline = SteelOutline(*shape);
  for (std::size_t i = 0; i < outline.size(); ++i) {
    const auto at = [&](const Vec3& c) { return Add(from, Add(Scale(x, c.x), Scale(y, c.y))); };
    const Vec3 a = at(outline[i]), side = Sub(at(outline[(i + 1) % outline.size()]), a);
    if (Dot(Cross(side, z), {0.6, -1, 0.2}) > 0.05 * ray3d::Length(side))
      scan.sheet(a, side, along, 0.012);
  }
  scan.sheet({8, 18, 0}, {4, 0, 0}, {0, 4, 0}, 0.05);
  return scan;
}

/// A tank 12 across and 10 high, 0.6 degrees off plumb, with a flat roof.
ShapeScan Tank() {
  ShapeScan scan;
  const Vec3 axis = Normalize(Vec3{0.1, 0, 10}), u = Normalize(Cross({0, 1, 0}, axis)), v = Cross(axis, u);
  const auto at = [&](double t, double r, double a) { return Add({5, 5, 1}, Add(Scale(axis, t), Add(Scale(u, r * std::cos(a)), Scale(v, r * std::sin(a))))); };
  for (double t = 0.03; t < 10.0; t += 0.06)
    for (double a = 0.0; a < 2.0 * kPi; a += 0.01)
      scan.add(at(t, 6.0 + scan.noise(scan.rng), a));
  for (double r = 0.05; r < 6.0; r += 0.06)
    for (double a = 0.0; a < 2.0 * kPi; a += 0.06 / r)
      scan.add(at(10.0 + scan.noise(scan.rng), r, a));
  return scan;
}

}  // namespace

TEST_CASE("Steel is placed as scanned, or plumb when squared up", "[pointcloud][pointcloudshape][issue1953]") {
  ShapeDrawing d("pc-steel.las", Column().xyz);
  d.type("PCSTEEL");
  d.type("TYPE C");  // would be forgotten at the click
  CHECK(d.logged("TYPE is for what was found"));
  d.find({10.0, 19.5, 5.0});
  INFO(d.log[d.log.size() - 2]);
  CHECK(d.st.drawing.cadSolids.empty());
  CHECK(d.option("SIZE").find("W12") == 0);
  CHECK(d.row("Plumb").find("0.4") == 0);
  CHECK_FALSE(d.row("Off the scan").empty());
  CHECK(d.row("Depth").find("only one side") != std::string::npos);  // not the inside of the far flange
  CHECK(d.row("Width").find("only one side") != std::string::npos);
  CHECK_FALSE(ScanShapePreview(d.st)->empty());

  // Another size, of another type, and no size at all.
  const unsigned before = ScanShapeInReview(d.st)->revision;
  for (const char* wrong : {"SIZE W12x27", "SIZE", "TYPE Z", "HEADS FLAT"}) {
    INFO(wrong);
    d.log.clear();
    d.type(wrong);
    CHECK(d.logged("use SQUARE or SCANNED"));
  }
  CHECK(ScanShapeInReview(d.st)->revision == before);
  d.type("SIZE w12x26");
  CHECK(d.option("SIZE") == "W12x26");

  d.type("");
  REQUIRE(d.st.drawing.cadSolids.size() == 1);
  const auto [low, high] = Box(*d.st.drawing.cadSolids.front());
  CHECK(low.z == Approx(0.0).margin(0.06));
  CHECK(high.z == Approx(12.0).margin(0.06));
  CHECK(high.y - low.y == Approx(12.2 / 12.0).margin(0.02));
  CHECK(high.x - low.x == Approx(6.49 / 12.0 + 0.1).margin(0.03));

  d.type("SQUARE");
  d.find({10.0, 19.5, 5.0});
  d.type("SIZE W12x26");
  d.type("");
  REQUIRE(d.st.drawing.cadSolids.size() == 2);
  const auto [low2, high2] = Box(*d.st.drawing.cadSolids.back());
  CHECK(high2.x - low2.x == Approx(6.49 / 12.0).margin(0.01));
  d.type("");
  CHECK(d.st.active == CadCommandKind::None);
  REQUIRE(DoUndo(d.st, d.log));
  CHECK(d.st.drawing.cadSolids.size() == 1);
  CHECK(d.st.drawing.cadSolidAttrs.size() == 1);
}

TEST_CASE("European steel is found in the European tables only", "[pointcloud][pointcloudshape][issue1988]") {
  ShapeDrawing d("pc-steel-eu.las", Column("HEB200", SteelStandard::European).xyz);
  const Vec3 face{10.0, 19.7, 5.0};
  d.type("PCSTEEL");
  CHECK(d.option("TABLES") == "AISC");
  d.type("TABLES METRIC");
  CHECK(d.logged("TABLES AISC|EUROPEAN"));
  d.click(face);
  d.wait();
  CHECK(d.option("SIZE").find("HE") == std::string::npos);

  // Another look at the same place, without a click.
  d.type("TABLES EUROPEAN");
  REQUIRE(d.st.pointCloudShapeAsync);
  d.wait();
  INFO(d.log[d.log.size() - 2]);
  REQUIRE(ScanShapeInReview(d.st));
  CHECK(d.option("SIZE") == "HEB200");
  CHECK(d.row("Depth").find("200.0 mm") == 0);
  const unsigned before = ScanShapeInReview(d.st)->revision;
  for (const char* wrong : {"SIZE W8x31", "TYPE W"})
    d.type(wrong);
  CHECK(ScanShapeInReview(d.st)->revision == before);
  d.type("TABLES EUROPEAN");  // as it is: nothing to look for
  CHECK_FALSE(d.st.pointCloudShapeAsync);
  d.type("TYPE HEA");
  CHECK(d.option("SIZE").find("HEA") == 0);
  d.type("SIZE HEB200");
  d.type("");
  REQUIRE(d.st.drawing.cadSolids.size() == 1);
  const auto [low, high] = Box(*d.st.drawing.cadSolids.front());
  CHECK(high.y - low.y == Approx(200.0 / 304.8).margin(0.02));

  // Changed while it looks: it starts over by itself.
  d.click(face);
  REQUIRE(d.st.pointCloudShapeAsync);
  d.type("TABLES AISC");
  d.type("TABLES EUROPEAN");
  d.wait();
  REQUIRE(ScanShapeInReview(d.st));
  CHECK(d.option("SIZE") == "HEB200");

  // And while another command reads the scan: when that is done.
  d.st.pointCloudGridAsync = std::make_unique<AppCommandState::PointCloudGridAsync>();
  d.type("TABLES AISC");
  TickScanShape(d.st, d.log);
  CHECK_FALSE(d.st.pointCloudShapeAsync);
  CHECK_FALSE(ScanShapeInReview(d.st));
  d.st.pointCloudGridAsync.reset();
  TickScanShape(d.st, d.log);
  CHECK(d.st.pointCloudShapeAsync);
  d.type("");  // ends the command
  CHECK(d.st.active == CadCommandKind::None);
  d.wait();
}

TEST_CASE("Steel that one table does not have is found in the other without a click", "[pointcloud][pointcloudshape][issue1988]") {
  ShapeScan scan;
  scan.sheet({0, 0, 0}, {0.5, 0, 0}, {0, 0, 8}, 0.015);  // the outside of an angle, or two sides of a tube
  scan.sheet({0, 0, 0}, {0, 0.5, 0}, {0, 0, 8}, 0.015);
  ShapeDrawing d("pc-angle.las", scan.xyz);
  d.type("PCSTEEL");
  d.type("TABLES EUROPEAN");
  d.click({0.25, 0.0, 4.0}, {-1.0, -1.0, 0.5});
  d.wait();
  INFO(d.log.back());
  CHECK_FALSE(ScanShapeInReview(d.st));
  CHECK(d.logged("TABLES AISC"));
  d.type("TABLES AISC");
  REQUIRE(d.st.pointCloudShapeAsync);
  d.wait();
  REQUIRE(ScanShapeInReview(d.st));
  CHECK(d.option("SIZE").find("6x6") != std::string::npos);
}

TEST_CASE("Tube is measured across, and its wall is said to be unseen", "[pointcloud][pointcloudshape][issue1953]") {
  ShapeScan scan;
  for (const double side : {-1.0, 1.0}) {
    scan.sheet({0, 0.25 * side, 0}, {0.5, 0, 0}, {0, 0, 8}, 0.015);
    scan.sheet({0.25 + 0.25 * side, -0.25, 0}, {0, 0.5, 0}, {0, 0, 8}, 0.015);
  }
  ShapeDrawing d("pc-tube.las", scan.xyz);
  d.type("PCSTEEL");
  d.find({0.25, -0.25, 4});
  INFO(d.log[d.log.size() - 2]);
  CHECK(d.option("SIZE") == "HSS6x6x1/4");
  CHECK(d.row("Depth").find("6.0") == 0);
  CHECK(d.row("Depth").find("measured") != std::string::npos);
  CHECK(d.row("Wall").find("cannot be seen") != std::string::npos);
  d.type("TYPE C");
  if (!ScanShapeInReview(d.st)->why.empty()) {
    d.type("");
    CHECK(d.logged("nothing was placed"));
    CHECK(d.st.drawing.cadSolids.empty());
  }
}

TEST_CASE("A tank is placed with its lean, and its volume is told by height", "[pointcloud][pointcloudshape][issue1953]") {
  ShapeDrawing d("pc-tank.las", Tank().xyz);
  d.type("POINTCLOUDTANK");
  d.type("INTERVAL 2.5");
  d.find({5.0, -1.0, 6.0});
  INFO(d.log[d.log.size() - 2]);
  CHECK(d.row("Diameter").find("12.0") == 0);
  CHECK(d.row("Lean").find("azimuth 90") != std::string::npos);
  CHECK(d.row("Seen").find("100%") == 0);
  CHECK(d.row("Top").find("flat, 0.0") == 0);
  CHECK(d.row("Bottom").find("not seen") != std::string::npos);
  const auto& table = ScanShapeInReview(d.st)->table;
  REQUIRE(table.size() >= 6);
  CHECK(table[1][0].find("0.00") == 0);
  CHECK(table[3][0] == "5.00");
  const double full = kPi * 36.0 * 10.0;
  CHECK(std::stod(table.back()[2]) == Approx(full).epsilon(0.01));
  CHECK(std::stod(table.back()[3]) == Approx(full * 7.480519).epsilon(0.01));
  d.type("");
  REQUIRE(d.st.drawing.cadSolids.size() == 1);
  CHECK(brep::IsValid(*d.st.drawing.cadSolids.front()));

  // Squared up it is plumb and a whole inch across, and an end that cannot be seen can be chosen.
  d.find({5.0, -1.0, 6.0});
  d.type("SQUARE");
  for (const auto& [head, top] : std::vector<std::pair<const char*, double>>{{"FLAT", 0.0}, {"CONE", 6.0 / 16.0}, {"2:1", 3.0}, {"HEMI", 6.0}}) {
    INFO(head);
    d.type(std::string("END2 ") + head);
    CHECK(ScanShapeInReview(d.st)->why.empty());
    d.type("");
    const auto [low, high] = Box(*d.st.drawing.cadSolids.back());
    CHECK(brep::IsValid(*d.st.drawing.cadSolids.back()));
    CHECK(high.z - low.z == Approx(10.0 + top).margin(0.1));
    CHECK(high.x - low.x == Approx(12.0).margin(0.01));
    d.find({5.0, -1.0, 6.0});
  }
}

TEST_CASE("Faces are outlined, and a line is drawn where they meet", "[pointcloud][pointcloudshape][issue1953]") {
  ShapeScan scan;
  scan.sheet({0, 0, 0}, {10, 0, 0}, {0, 8, 0}, 0.05);
  scan.sheet({0, 8, 0}, {10, 0, 0}, {0, 0, 6}, 0.05);
  ShapeDrawing d("pc-face.las", scan.xyz);
  auto& drawing = d.st.drawing;
  d.type("PCFACE");
  d.find({5, 3, 0});
  INFO(d.log[d.log.size() - 2]);
  CHECK(d.row("Level").find("0.0") == 0);
  CHECK(d.row("Meets").empty());
  d.type("");
  REQUIRE(drawing.userPolylineClosed.size() == 1);
  CHECK(drawing.userPolylineClosed.front() == 1u);
  CHECK(Polyline(d.st, 0).size() == 4);
  for (const Vec3& p : Polyline(d.st, 0))
    CHECK(std::fabs(p.z) < 0.02);

  d.find({5, 8, 3});
  INFO(d.log[d.log.size() - 2]);
  CHECK(d.row("Plumb").find("0.0") == 0);
  CHECK(d.row("Meets").find("1 face along") == 0);
  d.type("OUTLINE OFF");
  d.type("");
  CHECK(drawing.userPolylineClosed.size() == 1);
  REQUIRE(drawing.userLinesFlat.size() == 6);
  CHECK(std::fabs(drawing.userLinesFlat[3] - drawing.userLinesFlat[0]) == Approx(10.0).margin(0.2));
  CHECK(drawing.userLinesFlat[1] == Approx(8.0).margin(0.02));
  CHECK(drawing.userLinesFlat[2] == Approx(0.0).margin(0.02));
  REQUIRE(DoUndo(d.st, d.log));
  CHECK(drawing.userLinesFlat.empty());
  CHECK(drawing.userPolylineClosed.size() == 1);

  // One whose outline was undone is not met any more, and one that was not drawn at all is.
  REQUIRE(DoUndo(d.st, d.log));
  CHECK(drawing.userPolylineClosed.empty());
  d.type("PCFACE");
  d.log.clear();
  d.find({5, 3, 0});
  d.type("");
  CHECK(d.logged("nothing was drawn"));
  d.find({5, 8, 3});
  CHECK(d.row("Meets").find("1 face along") == 0);
}

TEST_CASE("A face is met only while what was drawn of it is there", "[pointcloud][pointcloudshape][issue1953]") {
  ShapeScan scan;
  scan.sheet({0, 0, 0}, {10, 0, 0}, {0, 8, 0}, 0.05);
  scan.sheet({0, 8, 0}, {10, 0, 0}, {0, 0, 6}, 0.05);
  scan.sheet({0, 0, 0}, {0, 8, 0}, {0, 0, 6}, 0.05);
  ShapeDrawing d("pc-face-gone.las", scan.xyz);
  auto& drawing = d.st.drawing;
  d.type("PCFACE");
  d.find({5, 3, 0});
  d.type("");
  // The floor is turned about its first corner while the wall is looked at.
  d.find({5, 8, 3});
  CHECK(d.row("Meets").find("1 face along") == 0);
  for (std::size_t i = 3; i < drawing.userPolylineVerts.size(); i += 3)
    drawing.userPolylineVerts[i + 1] += 1.0;
  d.type("");
  CHECK(drawing.userPolylineClosed.size() == 2);
  CHECK(drawing.userLinesFlat.empty());

  // Of the floor only its line with the wall is drawn, and then that is moved.
  d.find({5, 3, 0});
  d.type("OUTLINE OFF");
  d.type("");
  REQUIRE(drawing.userLinesFlat.size() == 6);
  d.find({0, 4, 3}, {1.0, -0.2, 0.3});
  CHECK(d.row("Meets").find("2 faces along 1") == 0);  // 8 and 6 feet
  drawing.userLinesFlat[2] += 1.0;
  d.type("");
  CHECK(drawing.userLinesFlat.size() == 12);  // with the wall only
  CHECK(std::fabs(drawing.userLinesFlat[11] - drawing.userLinesFlat[8]) == Approx(6.0).margin(0.2));
}

TEST_CASE("What was found is not placed once its points are hidden or moved", "[pointcloud][pointcloudshape][issue1953]") {
  ShapeScan scan;
  scan.sheet({0, 0, 0}, {10, 0, 0}, {0, 8, 0}, 0.05);
  ShapeDrawing d("pc-face-stale.las", scan.xyz);
  d.type("PCFACE");
  for (const bool moved : {false, true}) {
    INFO(moved);
    d.find({5, 3, 0});
    auto cloud = std::make_shared<CadPointCloud>(*d.st.drawing.cadPointClouds.front());
    const auto was = d.st.drawing.cadPointClouds.front();
    if (moved) {
      cloud->placement.origin[0] += 5.0;
    } else {
      auto view = std::make_shared<pointcloud::ScanView>();
      view->hiddenClasses.set(0);
      cloud->view = std::move(view);
    }
    d.st.drawing.cadPointClouds.front() = cloud;
    d.log.clear();
    d.type("");
    CHECK(d.logged("changed meanwhile"));
    CHECK(d.st.drawing.userPolylineClosed.empty());
    CHECK_FALSE(ScanShapeInReview(d.st));
    d.st.drawing.cadPointClouds.front() = was;
  }
  d.find({5, 3, 0});
  d.type("");
  CHECK(d.st.drawing.userPolylineClosed.size() == 1);
}

TEST_CASE("The top and the flow line of a curb are drawn, or one of them", "[pointcloud][pointcloudshape][issue1953]") {
  ShapeScan scan;
  scan.sheet({0, 0, 0}, {30, 0, 0}, {0, 4, 0}, 0.05);
  scan.sheet({0, 4, 0}, {30, 0, 0}, {0, 0, 0.5}, 0.05);
  scan.sheet({0, 4, 0.5}, {30, 0, 0}, {0, 4, 0}, 0.05);
  ShapeDrawing d("pc-edge.las", scan.xyz);
  const auto& closed = d.st.drawing.userPolylineClosed;
  d.type("PCEDGE");
  d.find({15, 4, 0.25});
  INFO(d.log[d.log.size() - 2]);
  CHECK(d.row("Height").find("0.5") == 0);
  d.type("");
  REQUIRE(closed.size() == 2);
  CHECK(closed.front() == 0u);
  CHECK(Polyline(d.st, 0).front().z == Approx(0.5).margin(0.03));
  CHECK(Polyline(d.st, 1).front().z == Approx(0.0).margin(0.03));
  d.type("LINES BOTTOM");
  d.type("SQUARE");
  d.type("TOLERANCE 0.2");
  CHECK_FALSE(d.st.pointCloudSquareUp);  // straightening is a switch of its own
  d.find({15, 4, 0.25});
  d.type("");
  REQUIRE(closed.size() == 3);
  CHECK(Polyline(d.st, 2).size() == 2);
  d.type("");
  REQUIRE(DoUndo(d.st, d.log));
  CHECK(closed.size() == 2);
}

TEST_CASE("What is not there is not found", "[pointcloud][pointcloudshape][issue1953]") {
  ShapeScan scan;
  scan.sheet({0, 0, 0}, {12, 0, 0}, {0, 12, 0}, 0.06);
  ShapeDrawing d("pc-shape-none.las", scan.xyz);
  for (const char* verb : {"POINTCLOUDSTEEL", "POINTCLOUDTANK", "POINTCLOUDEDGE"}) {
    INFO(verb);
    d.log.clear();
    d.type(verb);
    d.click({6, 6, 0});
    d.wait();
    CHECK(d.logged("found there"));
    CHECK_FALSE(ScanShapeInReview(d.st));
    stepengine::CancelActiveSession(d.st, d.log);
  }
  d.st.drawing.drawingInsUnits = 6;
  for (const char* verb : {"POINTCLOUDSTEEL", "POINTCLOUDTANK", "POINTCLOUDFACE", "POINTCLOUDEDGE"}) {
    d.log.clear();
    d.type(verb);
    CHECK(d.logged("works in feet"));
    CHECK(d.st.active == CadCommandKind::None);
  }
}

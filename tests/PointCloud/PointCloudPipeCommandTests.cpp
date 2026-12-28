// POINTCLOUDPIPE and POINTCLOUDFLANGE (issue #1953): what is placed is what was scanned unless squared up, and nothing is
// placed from a scan that is hidden, changed or not allowed.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string>
#include <thread>
#include <vector>

#include "GoSurvey/Document/cadpiperun.hpp"
#include "PointCloud/PipeScan.hpp"
#include "PointCloud/ScanDrawing.hpp"

using Catch::Approx;
using ray3d::Vec3;

namespace {

constexpr double kFourInch = 4.5 / 24.0;  // radius, feet

/// A 4" pipe 0.6 degrees off level that rises 0.6 degrees off plumb, with a pair of class 150 flanges on its first straight
/// and one flange with nothing on it at the end.
const std::vector<Vec3> kRoute{{0, 0, 5}, {12, 0, 5.12}, {12.09, 0, 13.12}};

pointcloud::PointSet Points(const PipeScan& scan) {
  pointcloud::PointSet p;
  p.xyz = scan.xyz;
  p.intensity.assign(scan.xyz.size() / 3, 1.0f);
  return p;
}

PipeScan Plant() {
  PipeScan scan;
  scan.pipe(kRoute, kFourInch, 0.5);
  scan.collar({5.9, 0, 5.059}, {6.1, 0, 5.061}, kFourInch, 0.375);
  scan.collar({12.0889, 0, 13.02}, {12.09, 0, 13.12}, kFourInch, 0.375);
  return scan;
}

struct PipeDrawing : ScanDrawing {
  PipeScan scanned;
  explicit PipeDrawing(const char* name) : PipeDrawing(name, Plant()) {}
  PipeDrawing(const char* name, const PipeScan& s) : ScanDrawing(name, Points(s)), scanned(s) {
    // Zoomed in: 20 ft of the drawing on 1000 pixels.
    st.viewportLastSurveyLayoutHeightPx = 1000.0f;
    st.viewportLastSurveyLayoutOrthoHalfH = 10.0f;
  }

  /// Clicks the scan point nearest \p to, seen from in front.
  void click(const Vec3& to) {
    const Vec3 at = scanned.nearest(to), back = ray3d::Normalize(Vec3{0.0, -1.0, 0.5});
    const ray3d::Ray ray{ray3d::Add(at, ray3d::Scale(back, 50.0)), ray3d::Scale(back, -1.0)};
    SubmitViewportPick(st, at.x, at.y, log, false, false, &ray);
  }
  void wait() {
    for (int i = 0; i < 6000 && st.pointCloudPipeAsync; ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      TickPointCloudPipe(st, log);
    }
    REQUIRE_FALSE(st.pointCloudPipeAsync);
  }
  void find(const Vec3& to) {
    click(to);
    REQUIRE(st.pointCloudPipeAsync);
    wait();
    INFO(log.back());
    REQUIRE(PointCloudPipeInReview(st));
  }
  std::string row(const std::string& what) const {
    for (const ScannedPipeReview::Row& r : PointCloudPipeInReview(st)->report)
      if (r.what == what)
        return r.found;
    return {};
  }
  const std::vector<CadPipeRun>& pipes() const { return st.drawing.cadPipeRuns; }
  const std::vector<CadBlockRef>& parts() const { return st.drawing.cadBlockRefs; }
};

Vec3 Corner(const CadPipeRun& run, std::size_t i) {
  return {run.vertsXyz[i * 3], run.vertsXyz[i * 3 + 1], run.vertsXyz[i * 3 + 2]};
}

const Vec3 kOnFirstLeg{3.0, -0.1, 5.2};

}  // namespace

TEST_CASE("A pipe is placed as it was scanned, in one undo step", "[pointcloud][pointcloudpipe]") {
  PipeDrawing d("pc-pipe-asis.las");
  d.type("PCPIPE");
  d.type("FLANGES OFF");
  d.find(kOnFirstLeg);
  INFO(d.log[d.log.size() - 2]);
  CHECK(d.pipes().empty());  // only looked at so far
  REQUIRE(PointCloudPipePreview(d.st));
  CHECK_FALSE(PointCloudPipePreview(d.st)->empty());
  CHECK(PointCloudPipeInReview(d.st)->nominalSize == "4in");
  CHECK_FALSE(d.row("Off the scan").empty());
  CHECK(d.row("Level").find("1 straight, 0.5") == 0);
  CHECK(d.row("Plumb").find("1 straight, 0.6") == 0);
  d.type("");
  REQUIRE(d.pipes().size() == 1);
  const CadPipeRun& run = d.pipes().front();
  CHECK(run.exactBends);
  CHECK(run.nominalSize == "4in");
  CHECK(run.measuredOdIn == Approx(4.5).margin(0.08));
  CHECK(run.bendRadiusFt == Approx(0.5).margin(0.06));
  REQUIRE(run.vertsXyz.size() == 9);
  std::vector<Vec3> want = kRoute;
  if (ray3d::Length(ray3d::Sub(Corner(run, 0), want.front())) > 1.0)
    std::reverse(want.begin(), want.end());
  for (std::size_t i = 0; i < 3; ++i)
    CHECK(ray3d::Length(ray3d::Sub(Corner(run, i), want[i])) < 0.05);
  CHECK(d.st.drawing.cadPipeRunAttrs.size() == 1);
  CHECK_FALSE(PointCloudPipeInReview(d.st));
  CHECK(d.st.active == CadCommandKind::PointCloudPipe);  // ready for the next
  d.type("");
  CHECK(d.st.active == CadCommandKind::None);
  REQUIRE(DoUndo(d.st, d.log));
  CHECK(d.pipes().empty());
}

TEST_CASE("Squared up, a pipe is level, plumb and of standard size", "[pointcloud][pointcloudpipe]") {
  PipeDrawing d("pc-pipe-square.las");
  d.type("POINTCLOUDPIPE");
  d.type("SQUARE");
  d.type("FLANGES OFF");
  d.find(kOnFirstLeg);
  d.type("");
  // Its bend is an elbow of the library, with a straight welded to either end.
  REQUIRE(d.pipes().size() == 2);
  REQUIRE(d.parts().size() == 1);
  CHECK(d.parts().front().defName == "4in_ELBOW_90_LR");
  int level = 0, plumb = 0;
  for (const CadPipeRun& run : d.pipes()) {
    REQUIRE(run.vertsXyz.size() == 6);
    const Vec3 way = ray3d::Normalize(ray3d::Sub(Corner(run, 1), Corner(run, 0)));
    level += std::fabs(way.z) < 1e-9;
    plumb += std::fabs(way.z) > 1.0 - 1e-12;
    CHECK(run.measuredOdIn == 0.0);
    CHECK(run.bendRadiusFt == 0.0);
  }
  CHECK(level == 1);
  CHECK(plumb == 1);

  // Out of tolerance, it stays as it is and says so.
  d.type("TOLERANCE 0.2");
  d.find(kOnFirstLeg);
  CHECK(d.row("Kept sloping").find("2 straights, up to") == 0);
  CHECK(d.row("Level").empty());

  // In one undo step with the pipe, and not in a pipe drawn as scanned.
  d.type("TOLERANCE 2");
  CHECK(d.row("Elbows") == "1 long radius, butt weld");
  d.type("SCANNED");
  CHECK(d.row("Elbows").empty());
  d.type("");
  CHECK(d.pipes().size() == 3);
  CHECK(d.parts().size() == 1);
  d.type("");
  REQUIRE(DoUndo(d.st, d.log));
  REQUIRE(DoUndo(d.st, d.log));
  CHECK(d.pipes().empty());
  CHECK(d.parts().empty());
}

TEST_CASE("A squared-up pipe of no standard diameter keeps its bends as pipe", "[pointcloud][pointcloudpipe]") {
  PipeScan scan;
  scan.pipe({{0, 0, 5}, {12, 0, 5}, {12, 0, 13}}, 5.0 / 24.0, 0.6);  // halfway between 4" and 5"
  PipeDrawing d("pc-pipe-odd-size.las", scan);
  d.type("POINTCLOUDPIPE");
  d.type("SQUARE");
  d.find({3.0, -0.1, 5.2});
  CHECK(d.row("Elbows").empty());
  CHECK(d.row("Left as bent pipe") == "all bends, as the pipe is not of standard diameter");
  d.type("");
  CHECK(d.pipes().size() == 1);
  CHECK(d.parts().empty());
}

TEST_CASE("A bend between two sloping straights that no elbow fits is reported", "[pointcloud][pointcloudpipe]") {
  PipeScan scan;
  scan.pipe({{0, 0, 5}, {8, 0, 4.3}, {8, 8, 3.6}}, kFourInch, 0.5);  // 5 degrees down, and turns 89.56
  PipeDrawing d("pc-pipe-sloped-bend.las", scan);
  d.type("POINTCLOUDPIPE");
  d.type("SQUARE");
  d.find({3.0, -0.1, 4.95});
  CHECK(d.row("Elbows").empty());
  CHECK(d.row("Left as bent pipe") == "1 bend not exactly 45 or 90 degrees");
}

TEST_CASE("The flanges on a pipe come with it and take the pipe's place", "[pointcloud][pointcloudpipe]") {
  PipeDrawing d("pc-pipe-flanges.las");
  d.type("POINTCLOUDPIPE");
  d.find(kOnFirstLeg);
  INFO(d.log[d.log.size() - 2]);
  CHECK(PointCloudPipeInReview(d.st)->pressureClass == CadPipePressureClass::CS150);
  d.type("");
  CHECK(d.pipes().size() == 2);
  REQUIRE(d.parts().size() == 3);
  double pipe = 0.0;
  for (const CadPipeRun& run : d.pipes()) {
    CHECK(run.pressureClassTag == "CS150");
    double length = 0.0;
    REQUIRE(CadPipeRunLength(run, &length));
    pipe += length;
  }
  CadPipeRun whole;
  whole.exactBends = true;
  whole.nominalSize = "4in";
  for (const Vec3& p : kRoute)
    whole.vertsXyz.insert(whole.vertsXyz.end(), {p.x, p.y, p.z});
  double length = 0.0;
  REQUIRE(CadPipeRunLength(whole, &length));
  CHECK(pipe == Approx(length - 3 * 3.0 / 12.0).margin(0.08));  // a 4" class 150 weld neck is 3" long
  d.type("");
  REQUIRE(DoUndo(d.st, d.log));
  CHECK(d.pipes().empty());
  CHECK(d.parts().empty());

  // The width of these is another class's only when told so.
  d.type("POINTCLOUDPIPE");
  d.find(kOnFirstLeg);
  d.type("CLASS 300");
  CHECK(PointCloudPipeInReview(d.st)->pressureClass == CadPipePressureClass::CS300);
  d.type("SIZE 24in");
  CHECK(PointCloudPipeInReview(d.st)->nominalSize == "24in");
  d.type("SIZE AUTO");
  CHECK(PointCloudPipeInReview(d.st)->nominalSize == "4in");
  const unsigned before = PointCloudPipeInReview(d.st)->revision;
  for (const char* wrong : {"SIZE 5.3in", "SIZE 4 1/2", "SQUARE 2 3", "TOLERANCE 0", "TOLERANCE 21", "TOLERANCE nan", "CLASS 600", "FLANGES maybe", "NOZZLE"}) {
    INFO(wrong);
    d.log.clear();
    d.type(wrong);
    CHECK(d.logged("use SQUARE or SCANNED"));
  }
  CHECK(PointCloudPipeInReview(d.st)->revision == before);
}

TEST_CASE("A clamp is not made a flange by choosing a class", "[pointcloud][pointcloudpipe]") {
  PipeScan scan;
  scan.pipe({{0, 0, 5}, {12, 0, 5}}, kFourInch, 0.5);
  scan.collar({4, 0, 5}, {4.2, 0, 5}, kFourInch, 0.27);
  PipeDrawing d("pc-pipe-clamp.las", scan);
  d.type("POINTCLOUDPIPE");
  d.find({2.0, -0.1, 5.2});
  CHECK(d.row("Left out") == "1 collar as wide as no standard flange");
  d.type("CLASS 300");
  CHECK(d.row("Left out") == "1 collar as wide as no standard flange");
  // Squared up, a size that was chosen is drawn, however far it is from the one measured.
  d.type("CLASS AUTO");
  d.type("SQUARE");
  d.type("SIZE 6in");
  d.type("");
  REQUIRE(d.pipes().size() == 1);
  CHECK(d.pipes().front().measuredOdIn == 0.0);
  CHECK(d.pipes().front().nominalSize == "6in");
}

TEST_CASE("A flange or a nozzle is put on its scanned face, facing away from the pipe clicked", "[pointcloud][pointcloudpipe]") {
  PipeDrawing d("pc-flange.las");
  d.type("POINTCLOUDFLANGE NOZZLE");
  d.find({5.0, -0.1, 5.2});
  INFO(d.log[d.log.size() - 2]);
  CHECK(d.row("Joint").find("two flanges") == 0);
  d.type("FLANGE");
  d.type("");
  REQUIRE(d.parts().size() == 1);
  CHECK(d.parts().front().defName == "4in_FLANGE_WN_CS150");
  // Its origin is where the pipe is welded on, a flange's length back from the face.
  CHECK(d.parts().front().xf.x == Approx(6.0 - 0.25).margin(0.04));
  CHECK(d.pipes().empty());

  // The other of the two, clicked on its rim.
  d.find({6.08, -0.2, 5.4});
  d.type("");
  REQUIRE(d.parts().size() == 2);
  CHECK(d.parts().back().xf.x == Approx(6.0 + 0.25).margin(0.04));

  // The open one, from the riser below it.
  d.type("NOZZLE");
  d.find({12.0, -0.1, 11.8});
  CHECK(d.row("Joint").find("one flange") == 0);
  d.type("");
  REQUIRE(d.parts().size() == 3);
  CHECK(d.parts().back().defName.find("NOZZLE") != std::string::npos);
  CHECK(d.parts().back().xf.z < 13.0);

  // Clicked on its open face instead, it is the same one.
  d.find({12.2, -0.1, 13.1});
  CHECK(d.row("Joint").find("one flange") == 0);
  d.type("");
  REQUIRE(d.parts().size() == 4);
  CHECK(d.parts().back().xf.z == Approx(d.parts()[2].xf.z).margin(0.02));

  // Pipe with no flange close by.
  d.click({1.0, -0.1, 5.2});
  d.wait();
  CHECK(d.logged("but no flange within"));
  CHECK_FALSE(PointCloudPipeInReview(d.st));
}

TEST_CASE("Pipe is not read from a scan that cannot be used", "[pointcloud][pointcloudpipe]") {
  PipeDrawing d("pc-pipe-guards.las");
  const auto refused = [&](const char* why) {
    d.log.clear();
    d.type("POINTCLOUDPIPE");
    CHECK(d.logged(why));
    CHECK(d.st.active == CadCommandKind::None);
  };
  SECTION("in meters") {
    d.st.drawing.drawingInsUnits = 6;
    refused("pipe is drawn in feet");
  }
  SECTION("hidden") {
    d.st.hiddenEntityIds = {ScanDrawing::kCloudId};
    refused("no visible point cloud");
  }
  SECTION("in a read-only project") {
    AppCommandState::ProjectSession session;
    session.uid = 7;
    session.readOnly = true;
    d.st.openProjects.push_back(std::move(session));
    d.st.drawingTabs.resize(2);
    d.st.activeDrawingIdx = 1;
    d.st.drawingTabs[1].projectUid = 7;
    refused("read-only");
  }
  SECTION("on a sheet") {
    d.st.activeSpaceIndex = 0;
    refused("model space");
  }
  SECTION("no longer in feet when it is placed") {
    d.type("POINTCLOUDPIPE");
    d.find(kOnFirstLeg);
    d.st.drawing.drawingInsUnits = 6;
    d.type("");
    CHECK(d.pipes().empty());
  }
  SECTION("away from any point") {
    d.type("POINTCLOUDPIPE");
    const ray3d::Ray ray{{500, 500, 100}, {0, 0, -1}};
    SubmitViewportPick(d.st, 500, 500, d.log, false, false, &ray);
    CHECK(d.logged("no scan point there"));
    CHECK_FALSE(d.st.pointCloudPipeAsync);
  }
  SECTION("changed while it was followed") {
    d.type("POINTCLOUDPIPE");
    d.click(kOnFirstLeg);
    REQUIRE(d.st.pointCloudPipeAsync);
    auto moved = std::make_shared<CadPointCloud>(d.cloud());
    moved->placement.origin[0] = 1.0;
    d.st.drawing.cadPointClouds.front() = moved;
    d.wait();
    CHECK(d.logged("was changed meanwhile"));
    CHECK_FALSE(PointCloudPipeInReview(d.st));
  }
  SECTION("hidden while it was followed") {
    d.type("POINTCLOUDPIPE");
    d.click(kOnFirstLeg);
    REQUIRE(d.st.pointCloudPipeAsync);
    d.st.hiddenEntityIds = {ScanDrawing::kCloudId};
    d.wait();
    CHECK(d.logged("was changed meanwhile"));
    CHECK_FALSE(PointCloudPipeInReview(d.st));
  }
  SECTION("and stops when the command does") {
    d.type("POINTCLOUDPIPE");
    d.click(kOnFirstLeg);
    REQUIRE(d.st.pointCloudPipeAsync);
    stepengine::CancelActiveSession(d.st, d.log);
    d.wait();
    CHECK(d.st.active == CadCommandKind::None);
    CHECK(d.pipes().empty());
  }
}

TEST_CASE("Extraction fits the whole pipe, also while a slice shows a strip of it", "[pointcloud][pointcloudslice]") {
  PipeDrawing d("pc-slice-extract.las");
  d.type("EXTRACTCENTERLINE");
  const ray3d::Ray ray{{3.0, 0.0, 50.0}, {0.0, 0.0, -1.0}};
  const auto radius = [&] {
    UpdateExtractCenterlineHover(d.st, ray);
    const auto* session = d.st.sessionAs<stepengine::ExtractCenterlineSession>();
    REQUIRE(session);
    INFO(session->hoverDiag);
    REQUIRE(session->hoverValid);
    return session->radius;
  };
  CHECK(radius() == Approx(kFourInch).margin(0.01));
  CancelActiveCommand(d.st, d.log);
  d.type("POINTCLOUDSLICE THICKNESS 0.05");
  d.type("POINTCLOUDSLICE LEVEL");
  d.type("5.19");
  REQUIRE(d.st.pointCloudDisplay.slice.on);
  d.type("EXTRACTCENTERLINE");
  CHECK(radius() == Approx(kFourInch).margin(0.01));
}

TEST_CASE("Points hidden by a crop are no part of a pipe", "[pointcloud][pointcloudpipe]") {
  PipeDrawing d("pc-pipe-crop.las");
  d.type("POINTCLOUDCLIP RECTANGLE INSIDE");
  d.type("-1,-1");
  d.type("9,1");
  d.type("POINTCLOUDPIPE");
  d.find(kOnFirstLeg);
  d.type("");
  REQUIRE_FALSE(d.pipes().empty());
  for (const CadPipeRun& run : d.pipes())
    for (std::size_t i = 0; i < run.vertsXyz.size(); i += 3)
      CHECK(run.vertsXyz[i] < 9.1);
}

// POINTCLOUDPOLE and POINTCLOUDFIT (issue #1953): what they put in the drawing, the residuals they report, and that a scan moves
// as one undo step while its file stays as it was.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <string>
#include <vector>

#include "engine/StepEngine.hpp"
#include "PointCloud/PoleScan.hpp"
#include "PointCloud/ShapeDrawing.hpp"

namespace {

using Catch::Approx;
using ray3d::Add;
using ray3d::Length;
using ray3d::Sub;
using ray3d::Vec3;

/// Ground, two walls that meet and one across, with other points for each \p seed, turned by \p degrees about the origin and shifted.
std::vector<double> Site(unsigned seed, double degrees = 0.0, const Vec3& shift = {}) {
  ShapeScan s;
  s.rng.seed(seed);
  s.sheet({0, 0, 0}, {24, 0, 0.3}, {0, 20, 0}, 0.12);
  s.sheet({4, 8, 0}, {10, 0, 0}, {0, 0, 8}, 0.1);
  s.sheet({4, 8, 0}, {0, 8, 0}, {0, 0, 8}, 0.1);
  s.sheet({17, 4, 0}, {4, 4, 0}, {0, 0, 6}, 0.1);
  for (std::size_t i = 0; i < s.xyz.size(); i += 3) {
    const Vec3 p = Add(ray3d::RotatePointAboutAxis({s.xyz[i], s.xyz[i + 1], s.xyz[i + 2]}, {}, {0, 0, 1}, degrees * 3.14159265358979323846 / 180.0), shift);
    s.xyz[i] = p.x, s.xyz[i + 1] = p.y, s.xyz[i + 2] = p.z;
  }
  return s.xyz;
}

Vec3 At(const std::vector<double>& xyz, std::size_t i) { return {xyz[i * 3], xyz[i * 3 + 1], xyz[i * 3 + 2]}; }

struct FitDrawing : ShapeDrawing {
  using ShapeDrawing::ShapeDrawing;

  /// Clicks a place on the scan that is near \p at, and gives it.
  Vec3 place(Vec3 at) {
    // A click takes the point nearest the eye round the cursor, so go on until it is the one clicked.
    for (int i = 0; i < 20; ++i) {
      const std::size_t pairs = ScanFitInReview(st)->pairs.size();
      click(at, {0.0, 0.0, 1.0});
      INFO(log.back());
      REQUIRE(ScanFitInReview(st)->waiting);
      type("1,2,3");
      REQUIRE(ScanFitInReview(st)->pairs.size() == pairs + 1);
      const Vec3 hit = ScanFitInReview(st)->pairs.back().from;
      type("REMOVE " + std::to_string(pairs + 1));
      if (Length(Sub(hit, at)) == 0.0)
        break;
      at = hit;
    }
    click(at, {0.0, 0.0, 1.0});
    return at;
  }
  void survey(int id, const Vec3& at) {
    SurveyPoint p;
    p.id = id;
    p.easting = at.x;
    p.northing = at.y;
    p.elevation = at.z;
    st.drawing.surveyPoints.push_back(p);
  }
  void waitForScans() {
    REQUIRE(st.pointCloudFitAsync);
    for (int i = 0; i < 12000 && st.pointCloudFitAsync; ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      TickPointCloudFit(st, log);
    }
    REQUIRE_FALSE(st.pointCloudFitAsync);
  }
  std::string found(const std::string& what) const {
    for (const ScanFitReview::Row& r : ScanFitInReview(st)->report)
      if (r.what == what)
        return r.found;
    return {};
  }
};

}  // namespace

TEST_CASE("A tree gets a trunk, a circle for its leaves and a survey point", "[pointcloud][pointcloudpole][issue1953]") {
  PoleScan scan;
  scan.sheet({-14, -14, 10}, {28, 0, 0}, {0, 28, 0}, 0.25);
  scan.shaft({0, 0, 10}, {0, 0, 20}, 0.6, 0.5, 2.0, 0.1);
  scan.leaves({0, 0, 26}, 11.0, 9.0, 40'000);
  ShapeDrawing d("pc-tree.las", scan.xyz);
  d.type("PCPOLE");
  d.find({0.0, -0.6, 14.0});
  CHECK(ScanShapeInReview(d.st)->title.rfind("a tree", 0) == 0);
  CHECK(d.option("CODE") == "TREE");
  d.type("CODE oak");
  d.type("");
  CHECK(d.st.drawing.cadSolids.size() == 1);
  REQUIRE(d.st.drawing.surveyPoints.size() == 1);
  const SurveyPoint& p = d.st.drawing.surveyPoints.front();
  CHECK(p.elevation == Approx(10.0).margin(0.05));
  CHECK(p.description.rfind("OAK 1", 0) == 0);
  CHECK(p.description.find("IN D1") != std::string::npos);
  CHECK(p.description.find(" HT2") != std::string::npos);
  CHECK(d.st.drawing.userCircleAttrs.size() == 1);
  CHECK(d.logged("with survey point number 1"));
  REQUIRE(DoUndo(d.st, d.log));
  CHECK(d.st.drawing.surveyPoints.empty());
  CHECK(d.st.drawing.cadSolids.empty());

  // Field to Finish draws the leaves of a TREE point itself.
  REQUIRE(d.st.drawing.fieldToFinish.autoRebuild);
  d.type("PCPOLE");
  d.find({0.0, -0.6, 14.0});
  d.type("CODE TREE");
  const std::size_t circles = d.st.drawing.userCircleAttrs.size();
  d.type("");
  std::size_t own = 0;
  for (std::size_t i = circles; i < d.st.drawing.userCircleAttrs.size(); ++i)
    own += d.st.drawing.userCircleAttrs[i].fieldToFinishKey.empty();
  CHECK(own == 0);
  REQUIRE(DoUndo(d.st, d.log));
  stepengine::CancelActiveSession(d.st, d.log);

  // In plan the viewport gives a click no line of sight: it is straight down.
  d.type("PCPOLE");
  SubmitViewportPick(d.st, 0.0, -0.6, d.log, false, false, nullptr);
  REQUIRE(d.st.pointCloudShapeAsync);
  d.wait();
  stepengine::CancelActiveSession(d.st, d.log);

  // With neither switch there is nothing to place.
  d.type("PCPOLE");
  d.find({0.0, -0.6, 14.0});
  d.type("KIND POLE");
  CHECK(d.option("CODE") == "POLE");
  d.type("SOLID OFF");
  CHECK(ScanShapeInReview(d.st)->why.empty());
  d.type("POINT OFF");
  CHECK_FALSE(ScanShapeInReview(d.st)->why.empty());
}

TEST_CASE("A scan is moved onto control points, with residuals and one undo", "[pointcloud][pointcloudfit][issue1953]") {
  FitDrawing d("pc-control.las", Site(1));
  const std::string source = d.cloud().sourcePath, cache = d.cloud().cloudCachePath;
  d.type("PCFIT");
  REQUIRE(ScanFitInReview(d.st));
  CHECK_FALSE(ScanFitInReview(d.st)->ready);

  const auto moved = [](const Vec3& p) { return Vec3{100.0 - p.y, 50.0 + p.x, p.z + 7.0}; };  // a quarter turn left
  const Vec3 a = d.place({1, 1, 0});
  d.survey(101, moved(a));
  d.type("999");
  CHECK(d.logged("no survey point 999"));
  d.type("5,6");
  CHECK(d.logged("with its elevation"));
  CHECK(ScanFitInReview(d.st)->pairs.empty());
  d.type("101");
  REQUIRE(ScanFitInReview(d.st)->pairs.size() == 1);
  CHECK(ScanFitInReview(d.st)->pairs[0].name == "point 101");
  CHECK_FALSE(d.found("Note").empty());

  const Vec3 b = d.place({22, 1, 0});
  d.survey(102, moved(b));
  d.type("102");
  CHECK(d.found("Turns") == "90.0000 degrees counterclockwise");
  // The third is wrong by half a foot: it only checks.
  const Vec3 c = d.place({22, 18, 0});
  d.survey(103, Add(moved(c), {0, 0, 0.5}));
  d.type("103");
  CHECK(Length(ScanFitInReview(d.st)->off[0]) > 0.05);
  d.type("CHECK 3");
  CHECK(Length(ScanFitInReview(d.st)->off[0]) < 1e-6);
  CHECK(ScanFitInReview(d.st)->off[2].z == Approx(-0.5).margin(1e-6));
  CHECK(d.found("Pairs to check").find("at pair 3") != std::string::npos);
  d.type("CHECK 4");
  CHECK(d.logged("1 to 3"));
  CHECK_FALSE(ScanFitPreview(d.st).empty());

  const std::vector<double> before = d.cloud().pointsXyz;
  d.type("");
  CHECK_FALSE(ScanFitInReview(d.st));
  CHECK(ScanFitPreview(d.st).empty());
  for (const std::size_t i : {std::size_t{0}, before.size() / 6, before.size() / 3 - 1})
    CHECK(Length(Sub(At(d.cloud().pointsXyz, i), moved(At(before, i)))) < 1e-6);
  CHECK(d.logged("Pair 3, point 103, only checked: off 0.0000 east, 0.0000 north, -0.5000 up"));
  CHECK(d.cloud().sourcePath == source);
  CHECK(d.cloud().cloudCachePath == cache);
  REQUIRE(DoUndo(d.st, d.log));
  CHECK(d.cloud().pointsXyz == before);
}

TEST_CASE("A scan is laid on the other one", "[pointcloud][pointcloudfit][issue1953]") {
  FitDrawing d("pc-moving.las", Site(1, 1.5, {0.8, -0.6, 0.4}));
  ScanDrawing other("pc-fixed.las", [] {
    pointcloud::PointSet p;
    p.xyz = Site(2);
    p.intensity.assign(p.xyz.size() / 3, 1.0f);
    return p;
  }());

  d.type("PCFIT");
  d.type("SCANS");
  CHECK(d.logged("no other scan is shown"));
  d.st.drawing.cadPointClouds.push_back(other.st.drawing.cadPointClouds.front());
  EntityAttributes attr;
  attr.id = 78;
  d.st.drawing.cadPointCloudAttrs.push_back(attr);
  CancelActiveCommand(d.st, d.log);

  // With two in view it has to be told which one moves.
  d.type("PCFIT");
  d.type("SCANS");
  CHECK(d.logged("which scan is to move?"));
  CancelActiveCommand(d.st, d.log);
  d.st.selection.push_back({SelectedEntity::Type::PointCloud, 0});
  d.type("PCFIT");
  d.type("SCANS");
  d.waitForScans();
  INFO(d.log.back());
  REQUIRE(ScanFitInReview(d.st)->ready);
  CHECK(d.found("Not held").empty());
  const std::vector<double> before = d.cloud().pointsXyz;
  d.type("");
  // The corner where the walls meet is back where it was.
  const Vec3 corner = Add(ray3d::RotatePointAboutAxis({4, 8, 0}, {}, {0, 0, 1}, 1.5 * 3.14159265358979323846 / 180.0), {0.8, -0.6, 0.4});
  double q[3];
  d.cloud().placement.toDrawing(corner.x, corner.y, corner.z, q);
  CHECK(Length(Sub({q[0], q[1], q[2]}, {4, 8, 0})) < 0.02);
  CHECK(d.st.drawing.cadPointClouds[1] == other.st.drawing.cadPointClouds.front());
  REQUIRE(DoUndo(d.st, d.log));
  CHECK(d.cloud().pointsXyz == before);
}

TEST_CASE("Nothing moves without a fit, on a locked layer, or when it is cancelled", "[pointcloud][pointcloudfit][issue1953]") {
  FitDrawing d("pc-nofit.las", Site(1));
  const auto cloud = d.st.drawing.cadPointClouds.front();
  d.type("PCFIT");
  d.type("");
  CHECK_FALSE(ScanFitInReview(d.st));
  CHECK(d.logged("the scan was not moved"));
  d.type("PCFIT");
  (void)d.place({1, 1, 0});
  d.type("");  // drops the place only
  REQUIRE(ScanFitInReview(d.st));
  CHECK_FALSE(ScanFitInReview(d.st)->waiting);
  // Pairs from before the scan was put elsewhere are not used.
  (void)d.place({1, 1, 0});
  d.type("1,2,3");
  REQUIRE(ScanFitInReview(d.st)->ready);
  auto elsewhere = std::make_shared<CadPointCloud>(*cloud);
  elsewhere->placement.origin[0] += 5.0;
  d.st.drawing.cadPointClouds.front() = elsewhere;
  d.type("");
  REQUIRE(ScanFitInReview(d.st));
  CHECK(ScanFitInReview(d.st)->pairs.empty());
  CHECK(d.st.drawing.cadPointClouds.front() == elsewhere);
  d.st.drawing.cadPointClouds.front() = cloud;
  CancelActiveCommand(d.st, d.log);
  CHECK(d.st.drawing.cadPointClouds.front() == cloud);

  CadLayerRow locked;
  locked.name = "SCANS";
  locked.locked = true;
  d.st.drawing.drawingLayerTable.push_back(locked);
  d.st.drawing.cadPointCloudAttrs.front().layer = "SCANS";
  d.type("PCFIT");
  CHECK_FALSE(ScanFitInReview(d.st));
}

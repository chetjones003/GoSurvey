// POINTCLOUDSLICE (issue #1953): only what is in the slice can be clicked, the drawing plane goes with it, and nothing of
// the scan or the drawing changes.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "CadCoordinateFrame.hpp"
#include "CadSnap.hpp"
#include "PointCloud/ScanDrawing.hpp"

using Catch::Approx;
using ray3d::Vec3;

namespace {

struct Drawing : ScanDrawing {
  explicit Drawing(const char* name) : ScanDrawing(name) {
    st.viewportLastSurveyLayoutHeightPx = 1000.0f;
    st.viewportLastSurveyLayoutOrthoHalfH = 10.0f;
  }
  const pointcloud::Slice& slice() const { return st.pointCloudDisplay.slice; }
  /// The height of the survey point POINTCLOUDPOINT makes when the scan is clicked from above at x, y.
  double clicked(double x, double y) {
    type("POINTCLOUDPOINT");
    const std::size_t had = st.drawing.surveyPoints.size();
    const ray3d::Ray ray{{x, y, 100.0}, {0.0, 0.0, -1.0}};
    SubmitViewportPick(st, x, y, log, false, false, &ray);
    CancelActiveCommand(st, log);
    return st.drawing.surveyPoints.size() > had ? st.drawing.surveyPoints.back().elevation : -999.0;
  }
};

}  // namespace

TEST_CASE("A level slice shows and gives only its own points, and is drawn on", "[pointcloud][pointcloudslice]") {
  Drawing d("pc-slice-level.las");
  CHECK(d.clicked(20.25, 20.25) == Approx(19.25));  // the top of the block
  d.type("POINTCLOUDSLICE THICKNESS 1");
  d.type("PCSLICE LEVEL");
  d.type("50");  // above the scan
  CHECK_FALSE(d.slice().on);
  CHECK(d.logged("0.2500 to 19.2500 in elevation"));
  d.type("5.25");
  CHECK(d.st.active == CadCommandKind::None);
  REQUIRE(d.slice().on);
  CHECK(d.st.activeUcs.origin.z == Approx(5.25));
  CHECK(d.clicked(20.25, 20.25) == Approx(5.25));

  // The snap finds the same, though the points above are nearer the eye.
  d.st.objectSnapEnabled = true;
  d.st.objectSnapPointCloud = true;
  const ray3d::Ray slanted{{30.25, 30.25 - 50.0, 5.25 + 50.0}, ray3d::Normalize({0.0, 1.0, -1.0})};
  CadSnap::Hit hit = CadSnap::FindBest(30.25, 30.25, d.st, true, 0.3, {}, &slanted);
  REQUIRE(hit.kind == CadSnap::Kind::PointCloud);
  CHECK(hit.z == Approx(5.25));

  MovePointCloudSlice(d.st, 3.0);
  CHECK(d.st.activeUcs.origin.z == Approx(8.25));
  CHECK(d.clicked(20.25, 20.25) == Approx(8.25));
  const pointcloud::Reach reach = PointCloudSliceReach(d.st);
  CHECK(reach.low == Approx(-5.0));
  CHECK(reach.high == Approx(14.0));

  // Another UCS chosen meanwhile stays.
  d.type("POINTCLOUDSLICE OFF");
  CHECK_FALSE(d.slice().on);
  CHECK(ucs::IsWorld(d.st.activeUcs));
  CHECK(d.clicked(20.25, 20.25) == Approx(19.25));
  CHECK(d.cloud().pointCount() == ScanFixture::kCount);
}

TEST_CASE("A vertical slice stands on the line clicked", "[pointcloud][pointcloudslice]") {
  Drawing d("pc-slice-vertical.las");
  d.type("POINTCLOUDSLICE VERTICAL");
  d.type("10.25,5.25");
  d.type("10.25,5.25");  // no line
  CHECK_FALSE(d.slice().on);
  d.type("10.25,25.25");
  REQUIRE(d.slice().on);
  CHECK(d.slice().thickness == Approx(0.5));
  CHECK(d.st.activeUcs.xAxis.y == Approx(1.0));
  CHECK(d.st.activeUcs.yAxis.z == Approx(1.0));
  CHECK(d.slice().shows({10.25, 40.0, 3.0}));
  CHECK_FALSE(d.slice().shows({10.75, 40.0, 3.0}));

  d.st.activeUcs = ucs::Ucs{};
  d.st.activeUcs.origin = {1.0, 2.0, 3.0};
  d.type("POINTCLOUDSLICE MOVE 2");
  CHECK(d.st.activeUcs.origin.x == 1.0);  // no longer the slice's
  d.type("POINTCLOUDSLICE OFF");
  CHECK(d.st.activeUcs.origin.x == 1.0);
}

TEST_CASE("The drawing plane is on the slice in a drawing far from the world's origin", "[pointcloud][pointcloudslice]") {
  Drawing d("pc-slice-origin.las");
  d.st.drawing.worldDocumentOriginX = 2000000.0;
  d.st.drawing.worldDocumentOriginY = 500000.0;
  d.st.activeUcs.origin = {2000003.0, 500004.0, 1.0};
  const ucs::Ucs mine = d.st.activeUcs;
  d.type("UCS W");
  d.type("POINTCLOUDSLICE VERTICAL");
  d.type("2000010.25,500005.25");
  d.type("2000010.25,500025.25");
  REQUIRE(d.slice().on);
  CHECK(d.slice().shows({10.25, 40.0, 3.0}));
  CHECK(d.st.activeUcs.origin.x == Approx(2000010.25));
  CHECK(CadActiveUcsStorage(d.st).origin.y == Approx(5.25));
  MovePointCloudSlice(d.st, 2.0);
  CHECK(std::fabs(ucs::SignedDistanceToPlane(d.slice().plane(), CadActiveUcsStorage(d.st).origin)) < 1e-6);
  // It stays where it is on the scan when the drawing's origin moves.
  const double x = d.slice().frame.origin.x;
  CadCoord::ApplyDocumentOriginRebase(d.st, 2000100.0, 500000.0, nullptr);
  CHECK(d.slice().frame.origin.x == Approx(x - 100.0));
  CHECK(CadUcsIsOnSlice(d.st, d.st.activeUcs));
  // Neither the slice nor its UCS is saved.
  CHECK(ucs::IsWorld(CadUcsToSave(d.st)));
  d.type("POINTCLOUDSLICE OFF");
  CHECK(ucs::IsWorld(d.st.activeUcs));

  d.st.activeUcs = mine;
  d.type("POINTCLOUDSLICE UCS");
  REQUIRE(d.slice().on);
  CHECK(ucs::FramesMatch(d.st.activeUcs, mine));
}

TEST_CASE("A slice does not make the drawing need saving", "[pointcloud][pointcloudslice]") {
  Drawing d("pc-slice-clean.las");
  d.type("POINTCLOUDSLICE LEVEL");
  d.type("5.25");
  REQUIRE(d.slice().on);
  const auto revision = d.st.cadGpuRevision;
  MovePointCloudSlice(d.st, 1.0);
  SetPointCloudSliceThickness(d.st, 1.0);
  CHECK(d.st.cadGpuRevision == revision);
}

TEST_CASE("A slice is refused what it cannot do", "[pointcloud][pointcloudslice]") {
  Drawing d("pc-slice-bad.las");
  for (const char* line : {"POINTCLOUDSLICE MOVE 2", "POINTCLOUDSLICE OFF", "POINTCLOUDSLICE THICKNESS 0", "POINTCLOUDSLICE THICKNESS nan",
                           "POINTCLOUDSLICE ACROSS", "POINTCLOUDSLICE UCS 3"}) {
    INFO(line);
    const std::size_t lines = d.log.size();
    d.type(line);
    CHECK(d.log.size() > lines);
    CHECK_FALSE(d.slice().on);
    CHECK(d.st.active == CadCommandKind::None);
  }
  d.st.hiddenEntityIds = {ScanDrawing::kCloudId};
  d.type("POINTCLOUDSLICE UCS");
  CHECK_FALSE(d.slice().on);
}

TEST_CASE("The leaves of a slice are not crowded out by nearer ones", "[pointcloud][pointcloudslice]") {
  Drawing d("pc-slice-leaves.las");
  pointcloud::Slice slice;
  slice.on = true;
  slice.frame.origin.z = 1.0;
  slice.thickness = 0.5;
  const double focus[3] = {30, 30, 100}, down[3] = {0, 0, -1};
  const auto leaves = pointcloud::SelectLeavesInSlice(d.cloud().octree, {}, slice, focus, down, 100.0, 1000);
  REQUIRE_FALSE(leaves.empty());
  const auto all = pointcloud::SelectLeavesInSlice(d.cloud().octree, {}, {}, focus, down, 100.0, 1000);
  CHECK(leaves.size() < all.size());
  CHECK(pointcloud::SelectLeavesInSlice(d.cloud().octree, {}, slice, focus, down, 100.0, 1).size() == 1);
  // Moved up with the cloud it is another layer of leaves, or none.
  pointcloud::Placement up;
  up.origin[2] = 500.0;
  CHECK(pointcloud::SelectLeavesInSlice(d.cloud().octree, up, slice, focus, down, 100.0, 1000).empty());
}

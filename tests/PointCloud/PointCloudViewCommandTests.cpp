// The commands that decide which points of a scan the drawing has (issue #1953): each change is one undo step, moves
// with the cloud, survives a save, and reaches export. The scan's cache is never written.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "CadCommands.hpp"
#include "GsIoTestSupport.hpp"
#include "PointCloud/ScanFixture.hpp"
#include "io/src/CadPointCloudLas.hpp"
#include "pointcloud/CadPointCloudView.hpp"

using Catch::Approx;

namespace {

struct Drawing {
  ScanFixture scan;
  AppCommandState st;
  std::vector<std::string> log;

  explicit Drawing(const char* name) : scan(name) {
    auto cloud = std::make_shared<CadPointCloud>();
    const pointcloudcache::OpenResult opened = pointcloudcache::Open(scan.cache.string());
    pointcloud::PointSet all = scan.read({});
    cloud->sourcePath = scan.source.string();
    cloud->cloudCachePath = scan.cache.string();
    cloud->octree = opened.cache.octree;
    cloud->totalPointCount = opened.cache.totalPointCount;
    cloud->pointsXyz = all.xyz;
    cloud->intensity = all.intensity;
    cloud->classes = cloud->sourceClasses = all.classes;
    st.drawing.cadPointClouds.push_back(cloud);
    EntityAttributes attr;
    attr.id = 77;
    st.drawing.cadPointCloudAttrs.push_back(attr);
  }

  void type(const std::string& line) {
    char buf[256]{};
    std::memcpy(buf, line.c_str(), line.size());
    ProcessCommandLineSubmit(buf, static_cast<int>(sizeof(buf)), st, log);
  }
  const CadPointCloud& cloud() const { return *st.drawing.cadPointClouds.front(); }
  /// What a reader of the full scan gets.
  std::size_t scanCount() const { return cloud().view ? scan.read(*cloud().view).count() : scan.read({}).count(); }
};

constexpr std::size_t kAll = static_cast<std::size_t>(ScanFixture::kCount);

}  // namespace

TEST_CASE("POINTCLOUDCLIP keeps the inside, stacks, undoes and unclips", "[pointcloud][scanview]") {
  Drawing d("gosurvey_viewcmd_clip.las");
  d.type("POINTCLOUDCLIP RECTANGLE INSIDE");
  REQUIRE(d.st.active == CadCommandKind::PointCloudClip);
  d.type("10,10");
  d.type("30,20");
  CHECK(d.st.active == CadCommandKind::None);
  CHECK(d.cloud().pointCount() == 20 * 10 * 20);
  CHECK(d.cloud().hiddenPreview.count() == kAll - 4000u);
  CHECK(d.cloud().classes.size() == 4000u);
  CHECK(d.scanCount() == 4000u);
  CHECK(PointCloudShownCount(d.cloud()) == 4000);

  d.type("POINTCLOUDCLIP BOX OUTSIDE");
  d.type("12,12");
  d.type("14,14");
  d.type("5,10");  // bottom, top
  CHECK(d.scanCount() == 4000u - 20u);
  CHECK(d.cloud().pointCount() == 4000 - 20);

  d.type("POINTCLOUDUNCLIP LAST");
  CHECK(d.scanCount() == 4000u);
  REQUIRE(DoUndo(d.st, d.log));
  CHECK(d.scanCount() == 4000u - 20u);
  d.type("POINTCLOUDUNCLIP");
  CHECK_FALSE(d.cloud().view);
  CHECK(d.cloud().pointCount() == ScanFixture::kCount);
  CHECK(d.cloud().hiddenPreview.xyz.empty());
}

TEST_CASE("POINTCLOUDCLIP by polygon, and a clip that would leave nothing", "[pointcloud][scanview]") {
  Drawing d("gosurvey_viewcmd_poly.las");
  d.type("POINTCLOUDCLIP POLYGON INSIDE");
  for (const char* corner : {"0,0", "20,0", "50,50", "UNDO", "0,20"})
    d.type(corner);
  d.type("");
  CHECK(d.st.active == CadCommandKind::None);
  CHECK(d.scanCount() == 210u * 20u);  // the points under the diagonal

  const std::shared_ptr<const CadPointCloud> before = d.st.drawing.cadPointClouds.front();
  d.type("POINTCLOUDCLIP RECTANGLE INSIDE");
  d.type("500,500");
  d.type("600,600");
  CHECK(d.st.drawing.cadPointClouds.front() == before);
  CHECK(d.log.back().find("no points") != std::string::npos);
}

TEST_CASE("A clip follows a moved and scaled cloud", "[pointcloud][scanview]") {
  Drawing d("gosurvey_viewcmd_moved.las");
  auto placed = std::make_shared<CadPointCloud>(d.cloud());
  placed->placement.origin[0] = 1000.0;
  placed->placement.xAxis[0] = placed->placement.yAxis[1] = placed->placement.zAxis[2] = 2.0;
  placed->placement.mapToDrawing(placed->pointsXyz);
  d.st.drawing.cadPointClouds.front() = placed;
  d.type("POINTCLOUDCLIP BOX INSIDE");
  d.type("1020,20");
  d.type("1060,40");
  d.type("0,10");
  REQUIRE(d.cloud().view);
  CHECK(d.scanCount() == 20u * 10u * 5u);
  CHECK(d.cloud().pointCount() == 20 * 10 * 5);
  for (std::size_t i = 0; i < d.cloud().pointsXyz.size(); i += 3)
    if (d.cloud().pointsXyz[i] < 1020.0 || d.cloud().pointsXyz[i] > 1060.0)
      FAIL("a kept point is outside the clip");
}

TEST_CASE("Classes are painted, hidden, and shown again", "[pointcloud][scanview]") {
  Drawing d("gosurvey_viewcmd_class.las");
  CHECK(PointCloudClassesInUse(d.st).share[2] == Approx(3600.0 / kAll));
  d.type("POINTCLOUDCLASSES HIDE 5");
  CHECK(d.scanCount() == 3600u);
  d.type("POINTCLOUDCLASS Building RECTANGLE");
  d.type("0,0");
  d.type("10,10");
  CHECK(d.st.active == CadCommandKind::PointCloudClass);  // carries on
  d.type("");
  CHECK(d.st.active == CadCommandKind::None);
  d.type("POINTCLOUDCLASSES ONLY building");
  CHECK(d.scanCount() == 100u);
  const PointCloudClassUse use = PointCloudClassesInUse(d.st);
  CHECK(use.hidden[5]);
  CHECK_FALSE(use.hidden[6]);
  CHECK(use.share[5] == Approx((kAll - 3600.0) / kAll));  // hidden, still counted
  d.type("POINTCLOUDCLASSES SHOW ALL");
  CHECK(d.scanCount() == kAll);

  d.type("POINTCLOUDCLASSES HIDE 300");
  CHECK(d.log.back().find("use POINTCLOUDCLASSES") != std::string::npos);
}

TEST_CASE("POINTCLOUDTHIN thins and brings every point back", "[pointcloud][scanview]") {
  Drawing d("gosurvey_viewcmd_thin.las");
  d.type("POINTCLOUDTHIN 10");
  CHECK(d.scanCount() < kAll / 100u);
  CHECK(d.cloud().pointCount() == 6 * 6 * 2);
  d.type("POINTCLOUDTHIN OFF");
  CHECK_FALSE(d.cloud().view);
  CHECK(d.cloud().pointCount() == ScanFixture::kCount);
  d.type("POINTCLOUDTHIN -1");
  CHECK_FALSE(d.cloud().view);
}

TEST_CASE("POINTCLOUDSTRAY hides points with too few others near them", "[pointcloud][scanview]") {
  Drawing d("gosurvey_viewcmd_stray.las");
  // Cubes 1.5 wide: a corner of the block has 27 points near it, the rest more.
  d.type("POINTCLOUDSTRAY 1.5 30");
  REQUIRE(d.st.pointCloudStrayAsync);
  for (int i = 0; i < 1000 && d.st.pointCloudStrayAsync; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    TickPointCloudStray(d.st, d.log);
  }
  REQUIRE_FALSE(d.st.pointCloudStrayAsync);
  INFO(d.log.back());
  REQUIRE(d.cloud().view);
  CHECK(d.cloud().view->hiddenClasses[pointcloud::kClassNoise]);
  const std::size_t shown = d.scanCount();
  CHECK(shown < kAll);
  CHECK(shown > kAll / 2);
  CHECK(static_cast<std::size_t>(d.cloud().pointCount()) == shown);  // the preview agrees with the scan
  d.type("POINTCLOUDCLASSES SHOW ALL");
  CHECK(d.scanCount() == kAll);
}

TEST_CASE("A cloud on a locked layer is left alone", "[pointcloud][scanview]") {
  Drawing d("gosurvey_viewcmd_locked.las");
  CadLayerRow layer;
  layer.name = "SCAN";
  layer.locked = true;
  d.st.drawing.drawingLayerTable.push_back(layer);
  d.st.drawing.cadPointCloudAttrs.front().layer = "SCAN";
  d.type("POINTCLOUDTHIN 10");
  CHECK_FALSE(d.cloud().view);
  CHECK(d.log.back().find("locked") != std::string::npos);
}

TEST_CASE("Clips, classes and thinning survive a save, and reach export", "[pointcloud][scanview]") {
  Drawing d("gosurvey_viewcmd_save.las");
  d.type("POINTCLOUDCLASS 6 BOX");
  d.type("0,0");
  d.type("10,10");
  d.type("0,5");
  d.type("");
  d.type("POINTCLOUDCLIP RECTANGLE INSIDE");
  d.type("0,0");
  d.type("20,20");
  d.type("POINTCLOUDCLASSES HIDE 2");
  const std::size_t shown = d.scanCount();
  REQUIRE(shown == 20u * 20u * 20u - 300u);  // ground outside the painted box

  AppCommandState back;
  std::vector<std::string> log;
  REQUIRE(LoadGoSurveyFromJsonUtf8(back, SerializeGoSurveyJson(d.st), log));
  REQUIRE(back.drawing.cadPointClouds.size() == 1);
  const CadPointCloud& loaded = *back.drawing.cadPointClouds.front();
  REQUIRE(loaded.view);
  CHECK(d.scan.read(*loaded.view).count() == shown);
  CHECK(loaded.pointsXyz == d.cloud().pointsXyz);
  CHECK(loaded.classes == d.cloud().classes);
  CHECK(loaded.sourceClasses == d.cloud().sourceClasses);
  CHECK(loaded.hiddenPreview.xyz == d.cloud().hiddenPreview.xyz);

  const std::string out = d.scan.source.string() + ".out.las";  // removed with the fixture
  REQUIRE(ExportPointCloudsToFile(d.st, PointCloudExportFormat::Las, out, d.log));
  const auto las = pointcloud_las::ReadLasFile(out);
  CHECK(las.pointsXyz.size() / 3 == shown);
  CHECK(std::count(las.classes.begin(), las.classes.end(), std::uint8_t{6}) == 500);
}

TEST_CASE("A malformed clip is refused on load, not half used", "[pointcloud][scanview]") {
  Drawing d("gosurvey_viewcmd_bad.las");
  d.type("POINTCLOUDCLIP RECTANGLE INSIDE");
  d.type("0,0");
  d.type("20,20");
  std::string json = SerializeGoSurveyJson(d.st);
  const std::size_t at = json.find("\"outline\"");
  REQUIRE(at != std::string::npos);
  json.replace(at, 9, "\"outlinx\"");
  AppCommandState back;
  std::vector<std::string> log;
  REQUIRE(LoadGoSurveyFromJsonUtf8(back, json, log));
  CHECK(back.drawing.cadPointClouds.empty());
}

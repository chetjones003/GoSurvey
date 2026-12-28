// The commands that decide which points of a scan the drawing has (issue #1953): each change is one undo step, moves
// with the cloud, survives a save, and reaches export. The scan's cache is never written.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <memory>
#include <set>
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

/// Lets the previews that are out of date be read again.
void Refresh(AppCommandState& st, std::vector<std::string>& log) {
  TickPointCloudRefresh(st, log);
  for (int i = 0; i < 1000 && st.pointCloudRefreshAsync; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    TickPointCloudRefresh(st, log);
  }
  REQUIRE_FALSE(st.pointCloudRefreshAsync);
  for (const auto& pc : st.drawing.cadPointClouds)
    CHECK_FALSE(pc->sampleStale);
}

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
  /// Keeps one point in \p every of the preview, as for a scan far larger than its preview.
  void sparse(std::size_t every) {
    auto pc = std::make_shared<CadPointCloud>(cloud());
    const pointcloud::PointSet all{pc->pointsXyz, {}, pc->intensity, pc->classes};
    pointcloud::PointSet few;
    for (std::size_t i = 0; i < all.count(); i += every)
      few.append(all, i);
    pc->pointsXyz = few.xyz;
    pc->intensity = few.intensity;
    pc->classes = pc->sourceClasses = few.classes;
    st.drawing.cadPointClouds.front() = pc;
  }
  void findStrayPoints(const std::string& line) {
    type(line);
    REQUIRE(st.pointCloudStrayAsync);
    for (int i = 0; i < 1000 && st.pointCloudStrayAsync; ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
      TickPointCloudStray(st, log);
    }
    REQUIRE_FALSE(st.pointCloudStrayAsync);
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
  CHECK(d.cloud().pointCount() == 7 * 7 * 3);
  d.type("POINTCLOUDTHIN OFF");
  CHECK_FALSE(d.cloud().view);
  CHECK(d.cloud().pointCount() == ScanFixture::kCount);
  d.type("POINTCLOUDTHIN -1");
  CHECK_FALSE(d.cloud().view);
}

TEST_CASE("POINTCLOUDSTRAY hides points with too few others near them", "[pointcloud][scanview]") {
  Drawing d("gosurvey_viewcmd_stray.las");
  // Cubes 1.5 wide: a corner of the block has 27 points near it, the rest more.
  d.findStrayPoints("POINTCLOUDSTRAY 1.5 30");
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

TEST_CASE("Counts after thinning come from the scan, not the sparse preview", "[pointcloud][scanview]") {
  Drawing d("gosurvey_viewcmd_thincount.las");
  d.sparse(700);  // so far apart that thinning drops next to none of them
  d.type("POINTCLOUDTHIN 2");
  const double kept = static_cast<double>(d.scanCount());
  REQUIRE(kept < kAll / 5.0);
  CHECK(static_cast<double>(PointCloudShownCount(d.cloud())) == Approx(kept).epsilon(0.02));
  // Every so-many-th point is no sample thinning can agree on: it is taken again.
  CHECK(d.cloud().sampleStale);
  Refresh(d.st, d.log);
  CHECK(d.cloud().prioritySample);
  const pointcloud::PointSet scan = d.scan.read(*d.cloud().view);
  std::set<std::array<double, 3>> left;
  for (std::size_t i = 0; i < scan.count(); ++i)
    left.insert({scan.xyz[i * 3], scan.xyz[i * 3 + 1], scan.xyz[i * 3 + 2]});
  const std::vector<double>& p = d.cloud().pointsXyz;
  std::size_t strangers = 0;
  for (std::size_t i = 0; i < p.size(); i += 3)
    strangers += left.count({p[i], p[i + 1], p[i + 2]}) == 0 ? 1 : 0;
  CHECK(strangers == 0u);
  d.type("POINTCLOUDTHIN 0.0001");
  CHECK(d.log.back().find("0.001 or more") != std::string::npos);
}

TEST_CASE("A view the preview has nothing of is filled from the scan", "[pointcloud][scanview]") {
  Drawing d("gosurvey_viewcmd_narrow.las");
  d.sparse(7000);
  const std::vector<double> sample = d.cloud().pointsXyz;
  d.type("POINTCLOUDCLIP BOX INSIDE");
  d.type("30,30");
  d.type("32,32");
  d.type("5,7");
  REQUIRE(d.cloud().view);
  CHECK(d.cloud().previewFromLeaves);
  CHECK(d.scanCount() == 8u);
  CHECK(d.cloud().pointCount() == 8);
  CHECK(d.cloud().hiddenPreview.xyz == sample);

  AppCommandState back;
  std::vector<std::string> log;
  REQUIRE(LoadGoSurveyFromJsonUtf8(back, SerializeGoSurveyJson(d.st), log));
  CHECK(back.drawing.cadPointClouds.front()->previewFromLeaves);

  d.type("POINTCLOUDUNCLIP");
  CHECK(d.cloud().pointsXyz == sample);
  CHECK_FALSE(d.cloud().previewFromLeaves);
}

TEST_CASE("Every class can be hidden, and shown again", "[pointcloud][scanview]") {
  Drawing d("gosurvey_viewcmd_allhidden.las");
  d.type("POINTCLOUDCLASSES ONLY 9");  // it has none
  REQUIRE(d.cloud().view);
  CHECK(d.cloud().pointCount() == 0);
  CHECK_FALSE(d.cloud().sampleStale);  // small enough to be sure
  CHECK(PointCloudShownCount(d.cloud()) == 0);
  CHECK(d.scanCount() == 0u);
  const PointCloudClassUse use = PointCloudClassesInUse(d.st);
  CHECK(use.share[2] == Approx(0.05));
  CHECK(use.share[5] == Approx(0.95));

  AppCommandState back;
  std::vector<std::string> log;
  REQUIRE(LoadGoSurveyFromJsonUtf8(back, SerializeGoSurveyJson(d.st), log));
  REQUIRE(back.drawing.cadPointClouds.size() == 1);
  CHECK(back.drawing.cadPointClouds.front()->hiddenPreview.count() == kAll);

  d.type("POINTCLOUDCLASSES SHOW 2");
  CHECK(d.scanCount() == 3600u);
  d.type("POINTCLOUDCLASSES SHOW ALL");
  CHECK(d.cloud().pointCount() == ScanFixture::kCount);
}

TEST_CASE("A cloud locked while a region is drawn is left alone", "[pointcloud][scanview]") {
  Drawing d("gosurvey_viewcmd_lockedlater.las");
  CadLayerRow layer;
  layer.name = "SCAN";
  d.st.drawing.drawingLayerTable.push_back(layer);
  d.st.drawing.cadPointCloudAttrs.front().layer = "SCAN";
  d.type("POINTCLOUDCLASS 6 RECTANGLE");
  d.type("0,0");
  d.st.drawing.drawingLayerTable.back().locked = true;
  d.type("10,10");
  d.type("");
  CHECK_FALSE(d.cloud().view);
  d.st.drawing.drawingLayerTable.back().locked = false;
  d.type("POINTCLOUDSTRAY 1.5 30");
  REQUIRE(d.st.pointCloudStrayAsync);
  d.st.drawing.drawingLayerTable.back().locked = true;
  for (int i = 0; i < 1000 && d.st.pointCloudStrayAsync; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    TickPointCloudStray(d.st, d.log);
  }
  CHECK_FALSE(d.cloud().view);
  CHECK(d.log.back().find("locked") != std::string::npos);
  CHECK(std::none_of(std::filesystem::directory_iterator(d.scan.source.parent_path()), std::filesystem::directory_iterator(),
                     [&](const auto& e) {
                       return e.path().extension() == ".gsclass" &&
                              e.path().filename().string().rfind(d.scan.source.filename().string(), 0) == 0;
                     }));
}

TEST_CASE("A hidden class the preview has none of can be found again", "[pointcloud][scanview]") {
  Drawing d("gosurvey_viewcmd_rare.las");
  d.type("POINTCLOUDCLASSES HIDE 9");
  const PointCloudClassUse use = PointCloudClassesInUse(d.st);
  CHECK(use.anyHidden);
  CHECK(use.hidden[9]);
  CHECK(use.share[9] == 0.0);
}

TEST_CASE("A box takes its heights from clicks on the scan", "[pointcloud][scanview]") {
  Drawing d("gosurvey_viewcmd_heights.las");
  d.st.viewportLastSurveyLayoutHeightPx = 800;
  d.st.viewportLastSurveyLayoutOrthoHalfH = 10.f;
  d.type("POINTCLOUDCLIP BOX INSIDE");
  d.type("0,0");
  d.type("10,10");
  const auto click = [&](const ray3d::Ray& ray) { SubmitViewportPick(d.st, ray.origin.x, ray.origin.y, d.log, false, false, &ray); };
  click({{-50.0, 500.0, 5.25}, {1.0, 0.0, 0.0}});  // beside the scan
  CHECK(d.log.back().find("no scan point") != std::string::npos);
  click({{-50.0, 12.25, 5.25}, {1.0, 0.0, 0.0}});
  click({{12.25, 12.25, 90.0}, {0.0, 0.0, -1.0}});  // the top of the scan is nearest the eye
  CHECK(d.st.active == CadCommandKind::None);
  REQUIRE(d.cloud().view);
  CHECK(d.cloud().view->clips.front().region.minN == Approx(5.25));
  CHECK(d.cloud().view->clips.front().region.maxN == Approx(19.25));
}

TEST_CASE("Painted classes outlive a lost class file", "[pointcloud][scanview]") {
  Drawing d("gosurvey_viewcmd_lost.las");
  d.type("POINTCLOUDCLASS 6 RECTANGLE");
  d.type("0,0");
  d.type("10,10");
  d.type("");
  d.findStrayPoints("POINTCLOUDSTRAY 1.5 30");
  REQUIRE(d.cloud().view);
  REQUIRE_FALSE(d.cloud().view->classLayer.empty());
  CHECK(d.cloud().view->classEdits.empty());
  std::filesystem::remove(pointcloudcache::ClassFilePath(d.scan.cache.string(), d.cloud().view->classLayer));

  AppCommandState back;
  std::vector<std::string> log;
  REQUIRE(LoadGoSurveyFromJsonUtf8(back, SerializeGoSurveyJson(d.st), log));
  CHECK(std::any_of(log.begin(), log.end(), [](const std::string& l) { return l.find("is missing") != std::string::npos; }));
  const pointcloud::PointSet all = d.scan.read(*back.drawing.cadPointClouds.front()->view);
  CHECK(std::count(all.classes.begin(), all.classes.end(), std::uint8_t{6}) == 10 * 10 * 20);
  // The preview still has the lost file's classes until it is read again.
  REQUIRE(back.drawing.cadPointClouds.front()->sampleStale);
  Refresh(back, log);
  const CadPointCloud& mended = *back.drawing.cadPointClouds.front();
  CHECK(mended.pointsXyz == all.xyz);
  CHECK(mended.classes == all.classes);
  CHECK(mended.view->classLayer.empty());

  // Lost while the drawing is open, found out by the next change.
  d.type("POINTCLOUDCLASSES SHOW ALL");
  CHECK(d.cloud().sampleStale);
  Refresh(d.st, d.log);
  CHECK(d.cloud().classes == d.scan.read(*d.cloud().view).classes);
}

TEST_CASE("Attaching a scan again gives an older attachment its classes", "[pointcloud][scanview]") {
  ScanFixture files("gosurvey_viewcmd_again.las");  // removes the files when done
  std::vector<double> xyz;
  std::vector<std::uint8_t> classes;
  for (int i = 0; i < 200; ++i) {
    xyz.insert(xyz.end(), {i * 1.0, i % 7 * 1.0, 0.5});
    classes.push_back(i < 50 ? 2 : 5);
  }
  REQUIRE(pointcloud_las::WriteLasFile(files.source.string(), xyz, {}, {}, classes).ok);
  AppCommandState st;
  std::vector<std::string> log;
  const auto attach = [&] {
    REQUIRE(StartPointCloudImportAsync(st, files.source.string(), log));
    for (int i = 0; i < 1000 && st.pointCloudImportAsync; ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
      TickPointCloudImport(st, log);
    }
    REQUIRE_FALSE(st.pointCloudImportAsync);
  };
  attach();
  // As a drawing from before scans had classes, with one of them hidden since.
  auto old = std::make_shared<CadPointCloud>(*st.drawing.cadPointClouds.front());
  old->classes.clear();
  old->sourceClasses.clear();
  auto view = std::make_shared<pointcloud::ScanView>();
  view->hiddenClasses.set(2);
  old->view = view;
  old->placement.origin[0] = 100.0;
  st.drawing.cadPointClouds.front() = old;
  CHECK(PointCloudClassesInUse(st).unread);
  const bool rebuilt = GENERATE(true, false);  // false: another drawing has brought the cache up to date already
  if (rebuilt)
    std::filesystem::remove(files.cache);
  attach();
  Refresh(st, log);
  REQUIRE(st.drawing.cadPointClouds.size() == 2);
  const CadPointCloud& first = *st.drawing.cadPointClouds.front();
  CHECK(first.pointCount() == 150);
  CHECK(first.pointsXyz.front() >= 150.0);  // still where it was moved to
  CHECK(st.drawing.cadPointClouds.back()->pointCount() == 200);
  CHECK_FALSE(PointCloudClassesInUse(st).unread);
  REQUIRE(DoUndo(st, log));
  REQUIRE(st.drawing.cadPointClouds.size() == 1);
  CHECK(st.drawing.cadPointClouds.front() == old);

  // On a locked layer it is read again only when it has to be.
  CadLayerRow layer;
  layer.name = "SCAN";
  layer.locked = true;
  st.drawing.drawingLayerTable.push_back(layer);
  st.drawing.cadPointCloudAttrs.front().layer = "SCAN";
  attach();
  CHECK(st.drawing.cadPointClouds.front() == old);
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

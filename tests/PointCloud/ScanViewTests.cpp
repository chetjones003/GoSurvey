// Clips, classes and thinning of a scan (issue #1953): what a reader of the cache is given, and what stays untouched.

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "GoSurvey/PointCloud/StrayPoints.hpp"
#include "PointCloud/ScanFixture.hpp"

namespace {

using pointcloud::Clip;
using pointcloud::PointSet;
using pointcloud::Region;
using pointcloud::ScanView;

Region Box(double x0, double y0, double x1, double y1, double z0 = -std::numeric_limits<double>::infinity(),
           double z1 = std::numeric_limits<double>::infinity()) {
  Region r;
  r.outline = {x0, y0, x1, y0, x1, y1, x0, y1};
  r.minN = z0;
  r.maxN = z1;
  return r;
}

std::size_t CountOf(const PointSet& p, std::uint8_t cls) {
  std::size_t n = 0;
  for (const std::uint8_t c : p.classes)
    n += c == cls ? 1 : 0;
  return n;
}

}  // namespace

TEST_CASE("Region: contains and overlap agree for a turned prism", "[pointcloud][scanview]") {
  Region r = Box(0.0, 0.0, 10.0, 4.0, 1.0, 3.0);
  // Laid on its side: u along Y, v along Z, the prism running along X.
  r.origin = {100.0, 200.0, 300.0};
  r.uAxis = {0.0, 1.0, 0.0};
  r.vAxis = {0.0, 0.0, 1.0};
  r.nAxis = {1.0, 0.0, 0.0};
  REQUIRE(r.valid());
  CHECK(r.contains(102.0, 205.0, 302.0));
  CHECK_FALSE(r.contains(100.5, 205.0, 302.0));  // short of its near end
  CHECK_FALSE(r.contains(102.0, 205.0, 305.0));  // above the outline

  CHECK(r.overlap({101.5, 202.0, 301.0, 102.5, 203.0, 302.0}) == Region::Overlap::Whole);
  CHECK(r.overlap({99.0, 202.0, 301.0, 102.5, 203.0, 302.0}) == Region::Overlap::Partial);
  CHECK(r.overlap({101.5, 220.0, 301.0, 102.5, 230.0, 302.0}) == Region::Overlap::None);
  CHECK(r.overlap({0.0, 0.0, 0.0, 1000.0, 1000.0, 1000.0}) == Region::Overlap::Partial);  // region inside the box
}

TEST_CASE("Region: a bad one is refused", "[pointcloud][scanview]") {
  Region r = Box(0.0, 0.0, 1.0, 1.0);
  CHECK(r.valid());
  r.outline.pop_back();
  CHECK_FALSE(r.valid());
  r = Box(0.0, 0.0, 1.0, 1.0, 5.0, 5.0);
  CHECK_FALSE(r.valid());
  r = Box(0.0, 0.0, 1.0, 1.0);
  r.nAxis = {0.0, 0.0, 2.0};
  CHECK_FALSE(r.valid());
  r.nAxis = {0.0, 0.0, std::numeric_limits<double>::quiet_NaN()};
  CHECK_FALSE(r.valid());
}

TEST_CASE("Clips: inside, outside and stacked, read through the cache", "[pointcloud][scanview]") {
  const ScanFixture scan("gosurvey_scanview_clip.las");
  ScanView view;
  CHECK(scan.read(view).count() == static_cast<std::size_t>(ScanFixture::kCount));

  view.clips.push_back({Box(10.0, 10.0, 30.0, 20.0), true});
  PointSet p = scan.read(view);
  CHECK(p.count() == 20u * 10u * 20u);
  CHECK(p.intensity.size() == p.count());
  CHECK(p.classes.size() == p.count());

  view.clips.push_back({Box(12.0, 12.0, 14.0, 14.0, 5.0, 10.0), false});  // a hole in what is left
  CHECK(scan.read(view).count() == 20u * 10u * 20u - 2u * 2u * 5u);

  view.clips.pop_back();
  view.clips.pop_back();
  CHECK(scan.read(view).count() == static_cast<std::size_t>(ScanFixture::kCount));  // the scan was never changed
}

TEST_CASE("Clips: the octree drops what cannot be seen and keeps its numbering", "[pointcloud][scanview]") {
  const ScanFixture scan("gosurvey_scanview_tree.las");
  const pointcloudcache::OpenResult whole = pointcloudcache::Open(scan.cache.string());
  REQUIRE(whole.ok);
  auto view = std::make_shared<ScanView>();
  view->clips.push_back({Box(0.0, 0.0, 5.0, 5.0), true});
  const pointcloudcache::OpenResult cut = pointcloudcache::Open(scan.cache.string(), view);
  REQUIRE(cut.ok);
  REQUIRE(cut.cache.octree.nodes.size() == whole.cache.octree.nodes.size());
  std::int64_t before = 0, after = 0;
  for (std::size_t i = 0; i < whole.cache.octree.nodes.size(); ++i) {
    if (whole.cache.octree.nodes[i].isLeaf())
      before += whole.cache.octree.nodes[i].pointCount;
    if (cut.cache.octree.nodes[i].isLeaf())
      after += cut.cache.octree.nodes[i].pointCount;
  }
  CHECK(before == ScanFixture::kCount);
  CHECK(after < before);
  CHECK(after >= 5 * 5 * 20);
}

TEST_CASE("Classes: read from the scan, hidden, and painted by hand", "[pointcloud][scanview]") {
  const ScanFixture scan("gosurvey_scanview_class.las");
  ScanView view;
  view.hiddenClasses.set(5);
  PointSet p = scan.read(view);
  CHECK(p.count() == 3600u);
  CHECK(CountOf(p, 2) == 3600u);

  // Painted while class 5 is hidden: only the ground points under the region change.
  view.classEdits.push_back({Box(0.0, 0.0, 10.0, 10.0), 9, view.clips, view.hiddenClasses});
  view.hiddenClasses.reset();
  p = scan.read(view);
  CHECK(p.count() == static_cast<std::size_t>(ScanFixture::kCount));
  CHECK(CountOf(p, 9) == 100u);
  CHECK(CountOf(p, 2) == 3500u);
  CHECK(CountOf(p, 5) == static_cast<std::size_t>(ScanFixture::kCount) - 3600u);
}

TEST_CASE("Classes: a scan without any still takes painted ones", "[pointcloud][scanview]") {
  const ScanFixture scan("gosurvey_scanview_plain.e57", false);
  ScanView view;
  CHECK(scan.read(view).classes.empty());
  view.classEdits.push_back({Box(0.0, 0.0, 10.0, 10.0), 6, {}, {}});
  const PointSet p = scan.read(view);
  REQUIRE(p.classes.size() == p.count());
  CHECK(CountOf(p, 6) == 100u * 20u);
}

TEST_CASE("Class file: used in place of the scan's classes, ignored when it is not this scan's", "[pointcloud][scanview]") {
  const ScanFixture scan("gosurvey_scanview_layer.las");
  const pointcloudcache::OpenResult opened = pointcloudcache::Open(scan.cache.string());
  REQUIRE(opened.ok);
  REQUIRE(pointcloudcache::WriteClassFile(opened.cache, "a", [](PointSet* leaf) {
    for (std::size_t p = 0; p < leaf->count(); ++p)
      if (leaf->xyz[p * 3] < 7.0)
        leaf->classes[p] = 7;
    return true;
  }));
  ScanView view;
  view.classLayer = "a";
  PointSet p = scan.read(view);
  CHECK(CountOf(p, 7) == 7u * 60u * 20u);
  for (std::size_t i = 0; i < p.count(); ++i)
    if ((p.xyz[i * 3] < 7.0) != (p.classes[i] == 7))
      FAIL("a class landed on another point");

  CHECK_FALSE(pointcloudcache::WriteClassFile(opened.cache, "b", [](PointSet*) { return false; }));  // stopped
  CHECK_FALSE(std::filesystem::exists(pointcloudcache::ClassFilePath(scan.cache.string(), "b")));
  view.classLayer = "b";
  CHECK(CountOf(scan.read(view), 7) == 0u);  // missing: the scan's own classes
}

TEST_CASE("Thinning: at most one point to a cube in each leaf, and every channel follows", "[pointcloud][scanview]") {
  const ScanFixture scan("gosurvey_scanview_thin.las");
  ScanView view;
  view.spacing = 10.0;
  const PointSet p = scan.read(view);
  CHECK(p.count() >= 6u * 6u * 2u);  // one for each cube
  CHECK(p.count() < 6u * 6u * 2u * 8u);
  CHECK(p.intensity.size() == p.count());
  CHECK(p.classes.size() == p.count());
  for (std::size_t i = 0; i < p.count(); ++i)
    if (p.intensity[i] != static_cast<float>(p.xyz[i * 3] - 0.25))
      FAIL("a channel lost its point");
}

TEST_CASE("Thinning a sample leaves only points that thinning the scan leaves", "[pointcloud][scanview]") {
  PointSet all;
  for (int i = 0; i < 20000; ++i)  // on round numbers, as scans often are
    all.xyz.insert(all.xyz.end(), {(i * 7919 % 1000) * 0.01, (i * 104729 % 1000) * 0.01, (i * 31 % 50) * 0.01});
  PointSet sample;
  for (std::size_t i = 0; i < all.count(); ++i)
    if (pointcloud::InSample(all.xyz[i * 3], all.xyz[i * 3 + 1], all.xyz[i * 3 + 2], 20))
      sample.append(all, i);
  CHECK(sample.count() > 700u);
  CHECK(sample.count() < 1300u);

  ScanView view;
  view.spacing = 0.5;
  const pointcloud::Bounds box{0.0, 0.0, 0.0, 10.0, 10.0, 1.0};
  const std::size_t sampled = sample.count();
  view.apply(box, &all);
  view.apply(box, &sample);
  REQUIRE(sample.count() > 0u);
  REQUIRE(sample.count() < sampled);
  std::set<std::array<double, 3>> kept;
  for (std::size_t i = 0; i < all.count(); ++i)
    kept.insert({all.xyz[i * 3], all.xyz[i * 3 + 1], all.xyz[i * 3 + 2]});
  std::size_t strangers = 0;
  for (std::size_t i = 0; i < sample.count(); ++i)
    strangers += kept.count({sample.xyz[i * 3], sample.xyz[i * 3 + 1], sample.xyz[i * 3 + 2]}) == 0 ? 1 : 0;
  CHECK(strangers == 0u);
}

TEST_CASE("Stray points: found alone, not inside the scan nor in a dense cluster", "[pointcloud][scanview]") {
  const pointcloud::Bounds box{0.0, 0.0, 0.0, 100.0, 100.0, 100.0};
  std::vector<double> xyz;
  for (int i = 0; i < 40; ++i)
    for (int j = 0; j < 40; ++j)
      xyz.insert(xyz.end(), {i * 0.1, j * 0.1, 0.0});
  xyz.insert(xyz.end(), {100.0, 100.0, 100.0, 50.0, 50.0, 50.0, 50.1, 50.0, 50.0});

  pointcloud::StrayFinder finder(box, 0.5, false);
  for (std::size_t i = 0; i < xyz.size(); i += 3)
    REQUIRE(finder.add(xyz[i], xyz[i + 1], xyz[i + 2]));
  std::vector<std::size_t> stray;
  for (std::size_t i = 0; i < xyz.size(); i += 3)
    if (finder.isStray(xyz[i], xyz[i + 1], xyz[i + 2], 10))
      stray.push_back(i / 3);
  CHECK(stray == std::vector<std::size_t>{1600, 1601, 1602});
  CHECK(finder.isStray(50.0, 50.0, 50.0, 2));        // one other near it
  CHECK_FALSE(finder.isStray(50.0, 50.0, 50.0, 1));
}

TEST_CASE("Stray points: a distance far too small is refused, or widened when it may be", "[pointcloud][scanview]") {
  const pointcloud::Bounds box{0.0, 0.0, 0.0, 1.0e6, 1.0e6, 1.0e6};
  pointcloud::StrayFinder fixed(box, 0.001, false);
  CHECK_FALSE(fixed.add(1.0, 1.0, 1.0));
  pointcloud::StrayFinder widened(box, 0.001, true);
  REQUIRE(widened.add(0.0, 0.0, 0.0));
  REQUIRE(widened.add(1.0e6, 1.0e6, 1.0e6));
  CHECK(widened.distance() > 0.001);
  CHECK(widened.isStray(0.0, 0.0, 0.0, 1));
}

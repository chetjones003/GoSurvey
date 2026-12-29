// How far scan points are from what they are compared with, as it is kept, colored and summed up (issue #1953).

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <filesystem>
#include <memory>

#include "GoSurvey/PointCloud/Deviation.hpp"
#include "PointCloud/ScanFixture.hpp"

using Catch::Approx;
using pointcloud::DeviationSummary;

TEST_CASE("A deviation keeps a distance and its side", "[pointcloud][compare]") {
  for (const double d : {0.0, 0.01, -0.01, 1.234, -1.999, 2.0, -2.0})
    CHECK(pointcloud::ToDistance(pointcloud::ToDeviation(d, 2.0), 2.0) == Approx(d).margin(0.0001));
  CHECK(pointcloud::ToDeviation(-5.0, 2.0) != pointcloud::kNotCompared);
  CHECK(pointcloud::ToDistance(pointcloud::ToDeviation(-5.0, 2.0), 2.0) == -2.0);
}

TEST_CASE("The color says which side of the tolerance a point is on", "[pointcloud][compare]") {
  const auto bands = pointcloud::DeviationBands(0.1);
  for (std::size_t i = 0; i < bands.size(); ++i) {
    const double middle = std::isinf(bands[i].low) ? bands[i].high - 0.1 : std::isinf(bands[i].high) ? bands[i].low + 0.1
                                                                                                    : 0.5 * (bands[i].low + bands[i].high);
    CHECK(pointcloud::DeviationBandOf(middle, 0.1) == i);
    CHECK(pointcloud::DeviationColor(pointcloud::ToDeviation(middle, 2.0), 2.0, 0.1) == bands[i].color);
  }
  CHECK(pointcloud::DeviationBandOf(0.1, 0.1) == 3);
  CHECK(pointcloud::DeviationBandOf(-0.1, 0.1) == 3);
  CHECK(pointcloud::DeviationColor(pointcloud::kNotCompared, 2.0, 0.1) == pointcloud::kNotComparedColor);
}

TEST_CASE("A summary answers for any tolerance", "[pointcloud][compare]") {
  DeviationSummary s(2.0);
  CHECK(s.average() == 0.0);
  CHECK(s.within(0.95) == 0.0);
  CHECK_FALSE(s.highest());
  for (int i = 1; i <= 100; ++i)
    s.add(0.01 * i, {static_cast<double>(i), 0, 0});  // 0.01 to 1.00 above
  s.add(-0.5, {-1, 0, 0});
  s.addNotCompared();
  CHECK(s.compared() == 101);
  CHECK(s.notCompared() == 1);
  CHECK(s.average() == Approx((50.5 - 0.5) / 101));
  CHECK(s.averageOff() == Approx((50.5 + 0.5) / 101));
  CHECK(s.highest()->distance == 1.0);
  CHECK(s.highest()->at.x == 100.0);
  CHECK(s.lowest()->distance == -0.5);
  CHECK(s.inBands(0.255)[3] == 25);
  CHECK(s.inBands(0.255)[2] == 1);
  CHECK(s.inBands(5.0)[3] == 101);
  CHECK(s.within(0.5) == Approx(0.5).margin(0.011));
  CHECK(s.within(1.0) == Approx(1.0).margin(0.0001));
}

TEST_CASE("Leaves give their points the deviations of a file, also behind a clip", "[pointcloud][compare]") {
  const ScanFixture scan("gosurvey_deviation.las");
  const std::string path = scan.source.string() + ".deviations";
  auto opened = pointcloudcache::Open(scan.cache.string());
  REQUIRE(opened.ok);
  // Each point's own height and place, to know it by.
  const auto mine = [](const double* p) { return pointcloud::ToDeviation(p[2] + 0.01 * p[0], 100.0); };
  pointcloud::ScanView shown;
  shown.hiddenClasses.set(2);
  auto file = std::make_shared<const pointcloudcache::DeviationFile>(path);
  std::string error;
  REQUIRE(pointcloudcache::WriteDeviationFile(opened.cache, *file, shown, [&](pointcloud::PointSet* leaf) {
    for (std::size_t i = 0; i < leaf->count(); ++i)
      if (leaf->classes[i] != 2)
        leaf->deviations[i] = mine(&leaf->xyz[i * 3]);
    return true;
  }, &error));
  pointcloud::ScanView view;
  pointcloud::Clip clip;
  clip.region.outline = {10, 10, 30, 10, 30, 40, 10, 40};
  view.clips.push_back(clip);
  auto clipped = pointcloudcache::Open(scan.cache.string(), std::make_shared<const pointcloud::ScanView>(view));
  REQUIRE(clipped.ok);
  clipped.cache.deviations = std::move(file);
  pointcloud::PointSet leaf;
  std::size_t count = 0, wrong = 0;
  for (std::size_t n = 0; n < clipped.cache.octree.nodes.size(); ++n) {
    if (!clipped.cache.octree.nodes[n].isLeaf() || clipped.cache.octree.nodes[n].pointCount == 0)
      continue;
    REQUIRE(pointcloudcache::ReadLeaf(clipped.cache, static_cast<int>(n), &leaf));
    REQUIRE(leaf.deviations.size() == leaf.count());
    for (std::size_t i = 0; i < leaf.count(); ++i, ++count)
      wrong += leaf.deviations[i] != (leaf.classes[i] == 2 ? pointcloud::kNotCompared : mine(&leaf.xyz[i * 3]));
  }
  CHECK(count == 20u * 30u * 20u);
  CHECK(wrong == 0);

  // The file goes with the last that uses it, and points are read without it.
  auto copy = clipped.cache;
  clipped.cache.deviations.reset();
  CHECK(std::filesystem::exists(path));
  copy.deviations.reset();
  CHECK_FALSE(std::filesystem::exists(path));
  copy.deviations = std::make_shared<const pointcloudcache::DeviationFile>(path);
  std::size_t first = 0;
  while (!copy.octree.nodes[first].isLeaf() || copy.octree.nodes[first].pointCount == 0)
    ++first;
  REQUIRE(pointcloudcache::ReadLeaf(copy, static_cast<int>(first), &leaf));
  CHECK(leaf.deviations.empty());

  // A stopped run is no error, and leaves nothing behind. A cache or a folder that is not there is one.
  file = std::make_shared<const pointcloudcache::DeviationFile>(path);
  CHECK_FALSE(pointcloudcache::WriteDeviationFile(opened.cache, *file, {}, [](pointcloud::PointSet*) { return false; }, &error));
  CHECK(error.empty());
  file.reset();
  CHECK_FALSE(std::filesystem::exists(path));
  const auto all = [](pointcloud::PointSet*) { return true; };
  const pointcloudcache::DeviationFile nowhere(path + "/no/such/folder");
  CHECK_FALSE(pointcloudcache::WriteDeviationFile(opened.cache, nowhere, {}, all, &error));
  CHECK(error.find("temporary folder") != std::string::npos);
  opened.cache.cachePath += ".gone";
  const pointcloudcache::DeviationFile unused(path);
  CHECK_FALSE(pointcloudcache::WriteDeviationFile(opened.cache, unused, {}, all, &error));
  CHECK(error.find("cache could not be read") != std::string::npos);
}

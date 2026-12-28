#pragma once

// A small scan with its cache, for tests of what is read back from one (issue #1953).

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "GoSurvey/PointCloud/CacheStorage.hpp"

/// 60 x 60 x 20 points on whole feet, moved by a quarter so none lies on a boundary: enough to split the octree.
/// Class 2 below z 1, class 5 above.
struct ScanFixture {
  static constexpr int kNx = 60, kNy = 60, kNz = 20, kCount = kNx * kNy * kNz;
  std::filesystem::path source, cache;

  /// The points of the block described above.
  static pointcloud::PointSet Block(bool classes) {
    pointcloud::PointSet p;
    for (int z = 0; z < kNz; ++z)
      for (int y = 0; y < kNy; ++y)
        for (int x = 0; x < kNx; ++x) {
          p.xyz.insert(p.xyz.end(), {x + 0.25, y + 0.25, z + 0.25});
          p.intensity.push_back(static_cast<float>(x));
          if (classes)
            p.classes.push_back(z < 1 ? 2 : 5);
        }
    return p;
  }

  explicit ScanFixture(const char* name, bool classes = true) : ScanFixture(name, Block(classes)) {}
  ScanFixture(const char* name, const pointcloud::PointSet& points)
      : source(std::filesystem::temp_directory_path() / name), cache(source.string() + ".gscloud") {
    build(points, "scan");
  }
  /// Writes the cache, for a source file with \p text in it.
  void build(const pointcloud::PointSet& points, const char* text) {
    std::ofstream(source) << text;
    std::vector<std::string> log;
    std::string err;
    const bool ok = pointcloudcache::BuildFromStreamedSource(
        source.string(), cache.string(), log, &err, nullptr, nullptr, nullptr,
        [&points](const std::string&, std::int64_t, const pointcloud::StreamedChunkCallback& onChunk, std::string*) {
          return onChunk({points.xyz, points.colorsRgb, points.intensity, points.classes});
        },
        "no points");
    INFO(err);
    REQUIRE(ok);
  }
  ~ScanFixture() {
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(source.parent_path(), ec))
      if (e.path().filename().string().rfind(source.filename().string(), 0) == 0)
        std::filesystem::remove(e.path(), ec);
  }

  /// Every point a reader gets through \p view.
  pointcloud::PointSet read(const pointcloud::ScanView& view) const {
    const pointcloudcache::OpenResult opened =
        pointcloudcache::Open(cache.string(), std::make_shared<const pointcloud::ScanView>(view));
    REQUIRE(opened.ok);
    pointcloud::PointSet all, leaf;
    for (int i = 0; i < static_cast<int>(opened.cache.octree.nodes.size()); ++i) {
      if (!opened.cache.octree.nodes[static_cast<std::size_t>(i)].isLeaf())
        continue;
      REQUIRE(pointcloudcache::ReadLeaf(opened.cache, i, &leaf));
      for (std::size_t p = 0; p < leaf.count(); ++p)
        all.append(leaf, p);
    }
    return all;
  }
};

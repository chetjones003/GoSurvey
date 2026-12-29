#pragma once

// A drawing with one small scan attached, for tests of the point cloud commands (issue #1953).

#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "CadCommands.hpp"
#include "PointCloud/ScanFixture.hpp"

struct ScanDrawing {
  static constexpr std::uint64_t kCloudId = 77;
  ScanFixture scan;
  AppCommandState st;
  std::vector<std::string> log;

  explicit ScanDrawing(const char* name) : ScanDrawing(name, ScanFixture::Block(true)) {}
  ScanDrawing(const char* name, const pointcloud::PointSet& points) : scan(name, points) {
    auto cloud = std::make_shared<CadPointCloud>();
    const pointcloudcache::OpenResult opened = pointcloudcache::Open(scan.cache.string());
    pointcloud::PointSet all = scan.read({});
    cloud->sourcePath = scan.source.string();
    cloud->cloudCachePath = scan.cache.string();
    cloud->octree = opened.cache.octree;
    cloud->totalPointCount = opened.cache.totalPointCount;
    cloud->scanVersion = pointcloudcache::ScanVersion(opened.cache);
    cloud->pointsXyz = all.xyz;
    cloud->intensity = all.intensity;
    cloud->classes = cloud->sourceClasses = all.classes;
    st.drawing.cadPointClouds.push_back(cloud);
    EntityAttributes attr;
    attr.id = kCloudId;
    st.drawing.cadPointCloudAttrs.push_back(attr);
  }

  void type(const std::string& line) {
    char buf[256]{};
    std::memcpy(buf, line.c_str(), line.size());
    ProcessCommandLineSubmit(buf, static_cast<int>(sizeof(buf)), st, log);
  }
  const CadPointCloud& cloud() const { return *st.drawing.cadPointClouds.front(); }
  [[nodiscard]] bool logged(const std::string& text) const {
    for (const std::string& line : log)
      if (line.find(text) != std::string::npos)
        return true;
    return false;
  }
};

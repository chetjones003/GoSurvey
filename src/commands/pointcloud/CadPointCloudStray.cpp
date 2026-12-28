#include "pointcloud/CadPointCloudStray.hpp"

#include "CadCommandsInternal.hpp"
#include "GoSurvey/PointCloud/StrayPoints.hpp"
#include "pointcloud/CadPointCloudTargets.hpp"
#include "pointcloud/CadPointCloudView.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>

#include <cstdio>
#include <filesystem>
#include <memory>
#include <random>
#include <sstream>
#include <thread>
#include <utility>

using namespace pointcloudcmd;
using pointcloud::ScanView;

namespace {

using StrayRun = AppCommandState::PointCloudStrayAsync;

std::filesystem::path ClassFileOf(const StrayRun::Target& t) {
  return std::filesystem::u8path(pointcloudcache::ClassFilePath(t.cloud->cloudCachePath, t.layer));
}

void DiscardClassFile(const StrayRun::Target& t) {
  std::error_code ec;
  if (!t.layer.empty())
    std::filesystem::remove(ClassFileOf(t), ec);
}

/// A name for a new class file. Unlike any other, in this folder or a project the scan is copied to: undo, or another
/// drawing, may still need an older one.
std::string NewClassLayer() {
  std::random_device random;
  char name[32];
  std::snprintf(name, sizeof(name), "classes-%08x%08x", random(), random());
  return name;
}

/// Works out one cloud's stray points and writes its class file. Runs on the worker.
void FindStrayPoints(StrayRun* run, StrayRun::Target* target) {
  const CadPointCloud& pc = *target->cloud;
  const ScanView view = pc.view ? *pc.view : ScanView{};
  const auto stopped = [&] { return run->cancelRequested.load(std::memory_order_acquire); };

  // Classes as they stand, with nothing hidden: the file has to cover every point.
  auto classesOnly = std::make_shared<ScanView>();
  classesOnly->classEdits = view.classEdits;
  classesOnly->classLayer = view.classLayer;
  classesOnly->layerEdits = view.layerEdits;
  const pointcloudcache::OpenResult opened = pointcloudcache::Open(pc.cloudCachePath, classesOnly);
  if (!opened.ok || opened.cache.octree.nodes.empty()) {
    target->error = "the scan's cache could not be opened (" + opened.errorMessage + ").";
    return;
  }
  target->classesLost = !opened.cache.lostClassFile.empty();
  const pointcloudcache::OpenCache& cache = opened.cache;
  const double scale = pc.placement.scale();
  const bool automatic = !(run->distance > 0.0);
  const double distance = automatic ? 10.0 * pointcloud::EstimateSpacing(cache.octree) : run->distance / scale;
  if (!(distance > 0.0)) {
    target->error = "the scan is too small to work a distance out; give one.";
    return;
  }

  // A hidden class counts for nothing. A point outside a clip still counts as a neighbour: the clip's edge is not the
  // edge of what was scanned.
  std::bitset<256> ignored = view.hiddenClasses;
  ignored.set(pointcloud::kClassNoise);
  pointcloud::StrayFinder finder(cache.octree.nodes[0].bounds, distance, automatic);
  pointcloud::PointSet leaf;
  for (std::size_t i = 0; i < cache.octree.nodes.size(); ++i) {
    if (!cache.octree.nodes[i].isLeaf() || cache.octree.nodes[i].pointCount == 0)
      continue;
    if (stopped())
      return;
    if (!pointcloudcache::ReadLeaf(cache, static_cast<int>(i), &leaf)) {
      target->error = "the scan's cache could not be read.";
      return;
    }
    leaf.classes.resize(leaf.count());
    for (std::size_t p = 0; p < leaf.count(); ++p)
      if (!ignored[leaf.classes[p]] && !finder.add(leaf.xyz[p * 3], leaf.xyz[p * 3 + 1], leaf.xyz[p * 3 + 2])) {
        target->error = "that distance is too small for a scan of this size; use a larger one.";
        return;
      }
    run->pointsRead.fetch_add(static_cast<std::int64_t>(leaf.count()), std::memory_order_relaxed);
  }
  target->distance = finder.distance() * scale;

  const auto classify = [&](const double* p, std::uint8_t* cls) {
    if (ignored[*cls] || !view.shows(p[0], p[1], p[2], *cls) || !finder.isStray(p[0], p[1], p[2], run->neighbours))
      return false;
    *cls = pointcloud::kClassNoise;
    return true;
  };
  const std::string layer = NewClassLayer();
  const bool wrote = pointcloudcache::WriteClassFile(cache, layer, [&](pointcloud::PointSet* points) {
    for (std::size_t p = 0; p < points->count(); ++p)
      target->strayCount += classify(&points->xyz[p * 3], &points->classes[p]) ? 1 : 0;
    run->pointsRead.fetch_add(static_cast<std::int64_t>(points->count()), std::memory_order_relaxed);
    return !stopped();
  });
  if (!wrote) {
    if (!stopped())
      target->error = "the file for the classes could not be written beside the scan.";
    return;
  }

  // The same for the preview the drawing keeps, whose classes are still the ones from before the edits.
  const auto classifyPreview = [&](std::vector<double> xyz, std::vector<std::uint8_t> classes) {
    MapToCache(pc.placement, &xyz);
    classes.resize(xyz.size() / 3);
    for (std::size_t p = 0; p < classes.size(); ++p) {
      const double* at = &xyz[p * 3];
      classes[p] = view.classOf(at[0], at[1], at[2], classes[p]);
      (void)classify(at, &classes[p]);
    }
    return classes;
  };
  target->previewClasses = classifyPreview(pc.pointsXyz, pc.sourceClasses);
  target->hiddenPreviewClasses = classifyPreview(pc.hiddenPreview.xyz, pc.hiddenPreview.classes);
  target->layer = layer;
}

}  // namespace

void RunPointCloudStray(AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
  double distance = st.pointCloudStrayDistance, neighbours = st.pointCloudStrayNeighbours;
  std::istringstream in(args);
  std::string first, second, extra;
  in >> first >> second >> extra;
  const bool automatic = StringUtil::toLowerAsciiCopy(first) == "auto";
  if (automatic)
    distance = 0.0;
  if ((!first.empty() && !automatic && (!ParseFiniteNumber(first, &distance) || distance < 0.0)) ||
      (!second.empty() && (!ParseFiniteNumber(second, &neighbours) || neighbours < 1.0 || neighbours > 1000.0)) || !extra.empty()) {
    log.push_back("POINTCLOUDSTRAY - use POINTCLOUDSTRAY [<distance>|AUTO] [<neighbours, 1 to 1000>].");
    return;
  }
  auto run = std::make_unique<StrayRun>();
  for (const std::uint64_t id : StartOn(st, "POINTCLOUDSTRAY", log)) {
    StrayRun::Target t;
    t.entityId = id;
    t.cloud = st.drawing.cadPointClouds[static_cast<std::size_t>(IndexOfCloud(st, id))];
    if (!t.cloud->hasOutOfCoreCache()) {
      log.push_back("POINTCLOUDSTRAY - a cloud without its .gscloud cache was skipped; attach the scan again.");
      continue;
    }
    run->pointsToRead += 2 * t.cloud->totalPointCount;  // once to count, once to decide
    run->targets.push_back(std::move(t));
  }
  if (run->targets.empty())
    return;
  st.pointCloudStrayDistance = run->distance = distance;
  st.pointCloudStrayNeighbours = run->neighbours = static_cast<int>(neighbours);
  run->thread = std::thread([job = run.get()] {
    for (StrayRun::Target& target : job->targets)
      FindStrayPoints(job, &target);
    job->done.store(true, std::memory_order_release);
  });
  st.pointCloudStrayAsync = std::move(run);
  log.push_back("POINTCLOUDSTRAY - looking for stray points...");
}

void TickPointCloudStray(AppCommandState& st, std::vector<std::string>& log) {
  if (!st.pointCloudStrayAsync || !st.pointCloudStrayAsync->done.load(std::memory_order_acquire))
    return;
  const std::unique_ptr<StrayRun> run = std::move(st.pointCloudStrayAsync);
  run->thread.join();
  if (run->cancelRequested.load(std::memory_order_acquire)) {
    for (const StrayRun::Target& t : run->targets)
      DiscardClassFile(t);
    log.push_back("POINTCLOUDSTRAY - cancelled; nothing was changed.");
    return;
  }

  std::vector<std::pair<std::size_t, std::shared_ptr<const CadPointCloud>>> changed;
  for (const StrayRun::Target& t : run->targets) {
    std::string why = t.error;
    const int index = IndexOfCloud(st, t.entityId);
    const CadPointCloud* now = index >= 0 ? st.drawing.cadPointClouds[static_cast<std::size_t>(index)].get() : nullptr;
    // A cloud moved meanwhile keeps its view and the order of its preview; anything else that changed it does not.
    if (why.empty() && (!now || now->view != t.cloud->view || now->cloudCachePath != t.cloud->cloudCachePath ||
                        now->pointsXyz.size() != t.cloud->pointsXyz.size()))
      why = "the point cloud was changed meanwhile; run it again.";
    if (why.empty() && Changeable(st, "POINTCLOUDSTRAY", {t.entityId}, log).empty()) {
      DiscardClassFile(t);
      continue;
    }
    if (why.empty() && t.strayCount == 0)
      why = "no stray points found.";
    if (why.empty()) {
      CadPointCloud classed = *now;
      classed.sourceClasses = t.previewClasses;
      classed.hiddenPreview.classes = t.hiddenPreviewClasses;
      classed.sampleStale = classed.sampleStale || t.classesLost;
      ScanView view = now->view ? *now->view : ScanView{};
      view.layerEdits.insert(view.layerEdits.end(), view.classEdits.begin(), view.classEdits.end());
      view.classEdits.clear();  // the file has them in it
      view.classLayer = t.layer;
      view.hiddenClasses.set(pointcloud::kClassNoise);
      if (std::shared_ptr<const CadPointCloud> next = PointCloudWithView(classed, std::move(view), &why)) {
        changed.emplace_back(static_cast<std::size_t>(index), std::move(next));
        log.push_back("POINTCLOUDSTRAY - hid " + std::to_string(t.strayCount) + " stray points (fewer than " +
                      std::to_string(run->neighbours) + " others within about " +
                      FormatLinear(t.distance, st.displayLinearPrecision) +
                      "). They are class 7, Noise: show that class to get them back.");
        continue;
      }
    }
    DiscardClassFile(t);
    log.push_back("POINTCLOUDSTRAY - " + why);
  }
  if (changed.empty())
    return;
  PushUndoSnapshot(st, "Hide stray points");
  for (auto& [index, next] : changed)
    st.drawing.cadPointClouds[index] = std::move(next);
  BumpCadGpuCache(st);
}

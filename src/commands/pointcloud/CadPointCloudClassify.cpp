#include "pointcloud/CadPointCloudClassify.hpp"

#include "CadCommandsInternal.hpp"
#include "GoSurvey/PointCloud/StrayPoints.hpp"
#include "pointcloud/CadPointCloudTargets.hpp"
#include "pointcloud/CadPointCloudView.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>

#include <cstdio>
#include <filesystem>
#include <functional>
#include <memory>
#include <random>
#include <sstream>
#include <thread>
#include <utility>

using namespace pointcloudcmd;
using pointcloud::ScanView;

namespace {

using ClassifyRun = AppCommandState::PointCloudClassifyAsync;
/// Changes the class of a point, given in cache coordinates. True for a point the run was looking for.
using Classifier = std::function<bool(const double* p, std::uint8_t* cls)>;

const char* VerbOf(const ClassifyRun& run) {
  return run.kind == ClassifyRun::Kind::Stray ? "POINTCLOUDSTRAY" : "POINTCLOUDGROUND";
}

std::filesystem::path ClassFileOf(const ClassifyRun::Target& t) {
  return std::filesystem::u8path(pointcloudcache::ClassFilePath(t.cloud->cloudCachePath, t.layer));
}

void DiscardClassFile(const ClassifyRun::Target& t) {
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

/// A hidden class counts for nothing, and neither does noise.
std::bitset<256> IgnoredClasses(const ScanView& view) {
  std::bitset<256> ignored = view.hiddenClasses;
  ignored.set(pointcloud::kClassNoise);
  return ignored;
}

/// Counts what is around every point. Empty when the target has an error or the run was stopped.
Classifier StrayClassifier(ClassifyRun* run, ClassifyRun::Target* target, const pointcloudcache::OpenCache& cache,
                           const ScanView& view) {
  const double scale = target->cloud->placement.scale();
  const bool automatic = !(run->distance > 0.0);
  const double distance = automatic ? 10.0 * pointcloud::EstimateSpacing(cache.octree) : run->distance / scale;
  if (!(distance > 0.0)) {
    target->error = "the scan is too small to work a distance out; give one.";
    return {};
  }
  // A point outside a clip still counts as a neighbour: the clip's edge is not the edge of what was scanned.
  const std::bitset<256> ignored = IgnoredClasses(view);
  auto finder = std::make_shared<pointcloud::StrayFinder>(cache.octree.nodes[0].bounds, distance, automatic);
  const bool read = ReadScan(cache, run, &target->error, [&](const pointcloud::PointSet& leaf) {
    for (std::size_t p = 0; p < leaf.count(); ++p)
      if (!ignored[ClassAt(leaf, p)] && !finder->add(leaf.xyz[p * 3], leaf.xyz[p * 3 + 1], leaf.xyz[p * 3 + 2])) {
        target->error = "that distance is too small for a scan of this size; use a larger one.";
        return false;
      }
    return true;
  });
  if (!read)
    return {};
  target->distance = finder->distance() * scale;
  return [finder, ignored, view, neighbours = run->neighbours](const double* p, std::uint8_t* cls) {
    if (ignored[*cls] || !view.shows(p[0], p[1], p[2], *cls) || !finder->isStray(p[0], p[1], p[2], neighbours))
      return false;
    *cls = pointcloud::kClassNoise;
    return true;
  };
}

/// Works the ground out from every point shown. Empty when the target has an error or the run was stopped.
Classifier GroundClassifier(ClassifyRun* run, ClassifyRun::Target* target, const pointcloudcache::OpenCache& cache,
                            const ScanView& view) {
  const CadPointCloud& pc = *target->cloud;
  const PlanExtent extent = ShownPlanExtent({target->cloud});
  const std::bitset<256> ignored = IgnoredClasses(view);
  auto finder = std::make_shared<pointcloud::GroundFinder>(
      extent.minX, extent.minY, extent.maxX, extent.maxY,
      pointcloud::EstimateSpacing(cache.octree) * pc.placement.scale(), run->ground);
  const bool read = ReadScan(cache, run, &target->error, [&](const pointcloud::PointSet& leaf) {
    for (std::size_t i = 0; i < leaf.count(); ++i) {
      const double* p = &leaf.xyz[i * 3];
      const std::uint8_t cls = ClassAt(leaf, i);
      if (ignored[cls] || !view.shows(p[0], p[1], p[2], cls))
        continue;
      double at[3];
      pc.placement.toDrawing(p[0], p[1], p[2], at);
      finder->add(at[0], at[1], at[2]);
    }
    return true;
  });
  if (!read)
    return {};
  if (!finder->finish([run] { return run->stopped(); })) {
    target->error = "none of the points shown look like ground. Try a larger object size, slope or height.";
    return {};
  }
  return [finder, ignored, view, place = pc.placement](const double* p, std::uint8_t* cls) {
    if (ignored[*cls] || !view.shows(p[0], p[1], p[2], *cls))
      return false;
    double at[3];
    place.toDrawing(p[0], p[1], p[2], at);
    if (finder->isGround(at[0], at[1], at[2])) {
      *cls = pointcloud::kClassGround;
      return true;
    }
    if (*cls == pointcloud::kClassGround)
      *cls = pointcloud::kClassUnclassified;
    return false;
  };
}

/// Works the classes of one cloud out and writes its class file. Runs on the worker.
void ClassifyScan(ClassifyRun* run, ClassifyRun::Target* target) {
  const CadPointCloud& pc = *target->cloud;
  const ScanView view = pc.view ? *pc.view : ScanView{};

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
  const Classifier classify = run->kind == ClassifyRun::Kind::Stray
                                  ? StrayClassifier(run, target, opened.cache, view)
                                  : GroundClassifier(run, target, opened.cache, view);
  if (!classify)
    return;

  const std::string layer = NewClassLayer();
  const bool wrote = pointcloudcache::WriteClassFile(opened.cache, layer, [&](pointcloud::PointSet* points) {
    for (std::size_t p = 0; p < points->count(); ++p)
      target->foundCount += classify(&points->xyz[p * 3], &points->classes[p]) ? 1 : 0;
    run->pointsRead.fetch_add(static_cast<std::int64_t>(points->count()), std::memory_order_relaxed);
    return !run->stopped();
  });
  if (!wrote) {
    if (!run->stopped())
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

/// Starts \p run on the clouds the tab works on, without those in \p skip. False after a logged refusal.
bool Start(AppCommandState& st, std::unique_ptr<ClassifyRun> run, std::vector<std::string>& log,
           const std::vector<std::shared_ptr<const CadPointCloud>>& skip = {}) {
  const std::string verb = VerbOf(*run);
  for (const std::uint64_t id : StartOn(st, verb.c_str(), log)) {
    ClassifyRun::Target t;
    t.entityId = id;
    t.cloud = st.drawing.cadPointClouds[static_cast<std::size_t>(IndexOfCloud(st, id))];
    if (std::find(skip.begin(), skip.end(), t.cloud) != skip.end())
      continue;
    if (!t.cloud->hasOutOfCoreCache()) {
      log.push_back(verb + " - a cloud without its .gscloud cache was skipped; attach the scan again.");
      continue;
    }
    run->pointsToRead += 2 * t.cloud->totalPointCount;  // once to learn from, once to decide
    run->targets.push_back(std::move(t));
  }
  if (run->targets.empty())
    return false;
  run->thread = std::thread([job = run.get()] {
    for (ClassifyRun::Target& target : job->targets)
      ClassifyScan(job, &target);
    job->done.store(true, std::memory_order_release);
  });
  st.pointCloudClassifyAsync = std::move(run);
  return true;
}

std::string FoundText(const AppCommandState& st, const ClassifyRun& run, const ClassifyRun::Target& t) {
  const std::string count = std::to_string(t.foundCount);
  if (run.kind == ClassifyRun::Kind::Ground)
    return "gave " + count + " points class 2, Ground. Check them by color, and correct any with POINTCLOUDCLASS.";
  return "hid " + count + " stray points (fewer than " + std::to_string(run.neighbours) + " others within about " +
         FormatLinear(t.distance, st.displayLinearPrecision) +
         "). They are class 7, Noise: show that class to get them back.";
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
  auto run = std::make_unique<ClassifyRun>();
  run->kind = ClassifyRun::Kind::Stray;
  run->distance = distance;
  run->neighbours = static_cast<int>(neighbours);
  if (!Start(st, std::move(run), log))
    return;
  st.pointCloudStrayDistance = distance;
  st.pointCloudStrayNeighbours = static_cast<int>(neighbours);
  log.push_back("POINTCLOUDSTRAY - looking for stray points...");
}

void RunPointCloudGround(AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
  pointcloud::GroundSettings settings = PointCloudGroundSettings(st);
  double percent = settings.slope * 100.0;
  double* const values[] = {&settings.objectSize, &percent, &settings.height};
  std::size_t given = 0;
  bool redo = false, ok = true;
  std::istringstream in(args);
  for (std::string word; in >> word;) {
    if (StringUtil::toLowerAsciiCopy(word) == "redo")
      redo = true;
    else if (given < std::size(values) && ParseFiniteNumber(word, values[given]) && *values[given] > 0.0)
      ++given;
    else
      ok = false;
  }
  if (!ok) {
    log.push_back("POINTCLOUDGROUND - use POINTCLOUDGROUND [<widest object> [<steepest ground, percent> [<height>]]] [REDO].");
    return;
  }
  settings.slope = percent / 100.0;
  std::vector<std::shared_ptr<const CadPointCloud>> keep;  // the scans whose ground is used as it is
  if (!redo) {
    const PointCloudGroundUse ground = PointCloudGroundInUse(st);
    for (const auto& cloud : PointCloudsWorkedOn(st))
      if (std::find(ground.without.begin(), ground.without.end(), cloud) == ground.without.end())
        keep.push_back(cloud);
    if (!keep.empty()) {
      st.pointCloudDisplay.colorScheme = PointCloudColorScheme::Classification;
      char share[32];
      std::snprintf(share, sizeof(share), "%.1f", ground.share * 100.0);
      log.push_back("POINTCLOUDGROUND - " +
                    (ground.without.empty() ? std::string("the scan has its ground already")
                                            : std::to_string(keep.size()) + " of the scans have their ground already") +
                    " (class 2, about " + share + " percent of the points), so it is used as it is. POINTCLOUDGROUND REDO " +
                    "finds it again.");
    }
    if (!keep.empty() && ground.without.empty())
      return;
  }
  auto run = std::make_unique<ClassifyRun>();
  run->kind = ClassifyRun::Kind::Ground;
  run->ground = settings;
  if (!Start(st, std::move(run), log, keep))
    return;
  st.pointCloudGroundFeet = {settings.objectSize * FeetPerUnit(st), settings.slope, settings.height * FeetPerUnit(st)};
  log.push_back("POINTCLOUDGROUND - looking for the ground...");
}

bool TickPointCloudClassify(AppCommandState& st, std::vector<std::string>& log) {
  if (!st.pointCloudClassifyAsync || !st.pointCloudClassifyAsync->done.load(std::memory_order_acquire))
    return false;
  const std::unique_ptr<ClassifyRun> run = std::move(st.pointCloudClassifyAsync);
  run->thread.join();
  const std::string verb = VerbOf(*run);
  const bool stray = run->kind == ClassifyRun::Kind::Stray;
  if (run->stopped()) {
    for (const ClassifyRun::Target& t : run->targets)
      DiscardClassFile(t);
    log.push_back(verb + " - cancelled; nothing was changed.");
    return false;
  }

  std::vector<std::pair<std::size_t, std::shared_ptr<const CadPointCloud>>> changed;
  for (const ClassifyRun::Target& t : run->targets) {
    std::string why = t.error;
    const int index = IndexOfCloud(st, t.entityId);
    const CadPointCloud* now = index >= 0 ? st.drawing.cadPointClouds[static_cast<std::size_t>(index)].get() : nullptr;
    // A cloud moved meanwhile keeps its view and the order of its preview; anything else that changed it does not.
    if (why.empty() && (!now || now->view != t.cloud->view || now->cloudCachePath != t.cloud->cloudCachePath ||
                        now->pointsXyz.size() != t.cloud->pointsXyz.size()))
      why = "the point cloud was changed meanwhile; run it again.";
    if (why.empty() && Changeable(st, verb.c_str(), {t.entityId}, log).empty()) {
      DiscardClassFile(t);
      continue;
    }
    if (why.empty() && t.foundCount == 0)
      why = stray ? "no stray points found." : "no ground found. Try a larger slope or height.";
    if (why.empty()) {
      CadPointCloud classed = *now;
      classed.sourceClasses = t.previewClasses;
      classed.hiddenPreview.classes = t.hiddenPreviewClasses;
      classed.sampleStale = classed.sampleStale || t.classesLost;
      ScanView view = now->view ? *now->view : ScanView{};
      view.layerEdits.insert(view.layerEdits.end(), view.classEdits.begin(), view.classEdits.end());
      view.classEdits.clear();  // the file has them in it
      view.classLayer = t.layer;
      if (stray)
        view.hiddenClasses.set(pointcloud::kClassNoise);
      if (std::shared_ptr<const CadPointCloud> next = PointCloudWithView(classed, std::move(view), &why)) {
        changed.emplace_back(static_cast<std::size_t>(index), std::move(next));
        log.push_back(verb + " - " + FoundText(st, *run, t));
        continue;
      }
    }
    DiscardClassFile(t);
    log.push_back(verb + " - " + why);
  }
  if (changed.empty())
    return false;
  PushUndoSnapshot(st, stray ? "Hide stray points" : "Find ground");
  for (auto& [index, next] : changed)
    st.drawing.cadPointClouds[index] = std::move(next);
  if (!stray)
    st.pointCloudDisplay.colorScheme = PointCloudColorScheme::Classification;
  BumpCadGpuCache(st);
  return !stray;
}

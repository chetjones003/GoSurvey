#include "pointcloud/CadPointCloudSurface.hpp"

#include "CadCommandsInternal.hpp"
#include "CadCoordinateFrame.hpp"
#include "ContentHash.hpp"
#include "GoSurvey/PointCloud/StrayPoints.hpp"
#include "GoSurvey/Terrain/tinthin.hpp"
#include "alignment/CadAlignmentCommands.hpp"  // ActiveProjectPointsReadOnly
#include "pointcloud/CadPointCloudTargets.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>
#include <memory>
#include <sstream>
#include <thread>
#include <utility>

using namespace pointcloudcmd;

namespace {

using SurfaceRun = AppCommandState::PointCloudSurfaceAsync;
constexpr const char* kVerb = "POINTCLOUDSURFACE";

/// The most cells the scan is averaged over before it is thinned to a tolerance.
constexpr double kMaxThinningCells = 1'000'000.0;
/// About how many points of the scan the finished surface is checked against.
constexpr std::int64_t kCheckPoints = 300'000;

void HashRegion(ContentHash* hash, const pointcloud::Region& r) {
  for (const auto* v : {&r.origin, &r.uAxis, &r.vAxis, &r.nAxis})
    for (const double d : *v)
      hash->add(d);
  hash->add(r.outline).add(r.minN).add(r.maxN);
}

void HashClips(ContentHash* hash, const std::vector<pointcloud::Clip>& clips) {
  hash->add(clips.size());
  for (const pointcloud::Clip& clip : clips) {
    HashRegion(hash, clip.region);
    hash->add(clip.keepInside);
  }
}

void HashClasses(ContentHash* hash, const std::bitset<256>& classes) {
  for (std::size_t c = 0; c < classes.size(); ++c)
    if (classes[c])
      hash->add(c);
  hash->add(classes.size());
}

/// What a surface reads of \p pc. A class that has no part in it may be hidden and shown without a word.
void HashCloud(ContentHash* hash, const CadPointCloud& pc, bool groundOnly) {
  hash->add(std::filesystem::u8path(pc.sourcePath).filename().u8string()).add(pc.totalPointCount).add(pc.scanVersion);
  for (const auto* v : {&pc.placement.origin, &pc.placement.xAxis, &pc.placement.yAxis, &pc.placement.zAxis})
    for (const double d : *v)
      hash->add(d);
  // No view is the same as one that hides nothing, and hashes the same.
  static const pointcloud::ScanView kWhole;
  const pointcloud::ScanView& view = pc.view ? *pc.view : kWhole;
  HashClips(hash, view.clips);
  hash->add(view.spacing);
  if (groundOnly)
    hash->add(static_cast<bool>(view.hiddenClasses[pointcloud::kClassGround]));
  else
    HashClasses(hash, view.hiddenClasses);
  if (!groundOnly && view.hiddenClasses.none())
    return;
  hash->add(view.classLayer).add(view.classEdits.size());
  for (const pointcloud::ClassEdit& edit : view.classEdits) {
    HashRegion(hash, edit.region);
    HashClips(hash, edit.clips);
    hash->add(edit.toClass);
    HashClasses(hash, edit.hiddenClasses);
  }
}

std::vector<std::shared_ptr<const CadPointCloud>> CloudsOf(const AppCommandState& st, const CadSurfaceScan& scan) {
  std::vector<std::shared_ptr<const CadPointCloud>> clouds;
  for (const std::uint64_t id : scan.cloudIds)
    if (const int index = IndexOfCloud(st, id); index >= 0)
      clouds.push_back(st.drawing.cadPointClouds[static_cast<std::size_t>(index)]);
  return clouds;
}

/// The clouds of \p scan, or empty when one is gone or has no cache to read. Logs why.
std::vector<std::shared_ptr<const CadPointCloud>> ReadableClouds(const AppCommandState& st, const CadSurfaceScan& scan,
                                                                 std::vector<std::string>& log) {
  std::vector<std::shared_ptr<const CadPointCloud>> clouds = CloudsOf(st, scan);
  std::string why;
  if (clouds.size() < scan.cloudIds.size())
    why = "a point cloud it was made from is no longer in the drawing";
  else if (std::any_of(clouds.begin(), clouds.end(), [](const auto& pc) { return !pc->hasOutOfCoreCache(); }))
    why = "a point cloud has no .gscloud cache; attach the scan again";
  if (why.empty())
    return clouds;
  log.push_back(std::string(kVerb) + " - " + why + ".");
  return {};
}

struct OpenScan {
  pointcloudcache::OpenCache cache;
  pointcloud::Placement placement;
};

/// \ref ReadScanPoints of every one of \p scans.
template <class Use>
bool ForEachPoint(SurfaceRun* run, const std::vector<OpenScan>& scans, bool groundOnly, std::string* error, Use use) {
  return std::all_of(scans.begin(), scans.end(), [&](const OpenScan& scan) {
    return ReadScanPoints(scan.cache, scan.placement, groundOnly, run, error, use);
  });
}

/// Reads and thins the points for one surface. Runs on the worker.
void ReadSurfacePoints(SurfaceRun* run, SurfaceRun::Target* target, int precision) {
  CadSurfaceScan& scan = target->scan;
  std::vector<OpenScan> scans;
  const PlanExtent extent = ShownPlanExtent(target->clouds);
  double spacing = 0.0;
  std::int64_t total = 0;
  for (const auto& pc : target->clouds) {
    OpenScan open{{}, pc->placement};
    if (!OpenShown(*pc, &open.cache, &target->error))
      return;
    spacing = std::max(spacing, pointcloud::EstimateSpacing(open.cache.octree) * pc->placement.scale());
    total += pc->totalPointCount;
    scans.push_back(std::move(open));
  }

  const bool even = scan.thin == CadSurfaceScan::Thin::EvenSpacing;
  const double area = (extent.maxX - extent.minX) * (extent.maxY - extent.minY);
  double cell = std::max(even ? scan.spacing : std::max(spacing, std::sqrt(area / kMaxThinningCells)), 2.0 * kTinPlanEpsilon);
  std::unique_ptr<PlanGridSampler> grid;
  std::int64_t used = 0;
  for (;;) {
    grid = std::make_unique<PlanGridSampler>(extent.minX, extent.minY, extent.maxX, extent.maxY, cell);
    used = 0;
    if (!ForEachPoint(run, scans, scan.groundOnly, &target->error,
                      [&](const double* at, const double*) {
                        grid->measure(at[0], at[1], at[2]);
                        ++used;
                      }))
      return;
    const std::size_t filled = grid->filledCells();
    if (!even || filled <= scan.maxPoints)
      break;
    // Too many: wider cells, by a little more than it takes.
    cell = grid->cell() * 1.02 * std::sqrt(static_cast<double>(filled) / static_cast<double>(scan.maxPoints));
    run->pointsToRead += total;
  }
  std::vector<TinInputPoint> checks;
  const std::int64_t every = std::max<std::int64_t>(1, used / kCheckPoints);
  if (!ForEachPoint(run, scans, scan.groundOnly, &target->error, [&](const double* at, const double* p) {
        grid->pick(at[0], at[1], at[2]);
        if (pointcloud::InSample(p[0], p[1], p[2], every))
          checks.push_back({at[0], at[1], at[2]});
      }))
    return;
  std::vector<TinInputPoint> points = grid->points();
  if (points.size() < 3) {
    target->error = scan.groundOnly ? "the scan shows no ground points. Find the ground first, or use all points."
                                    : "the scan shows too few points for a surface.";
    return;
  }

  std::string note;
  if (even) {
    if (grid->cell() > scan.spacing * 1.001)
      note = " Points are " + FormatLinear(grid->cell(), precision) + " apart instead of " +
             FormatLinear(scan.spacing, precision) + ", to stay within the most points allowed.";
  } else {
    TinThinResult thin = ThinForTin(points, scan.tolerance, scan.maxPoints, [run] { return run->stopped(); });
    points = std::move(thin.points);
    if (thin.hitMaxPoints && thin.worst > scan.tolerance)
      note = " It stopped at the most points allowed, before every point was within " +
             FormatLinear(scan.tolerance, precision) + "; the farthest is " + FormatLinear(thin.worst, precision) + " off.";
    else if (thin.hitMaxPoints)
      note = " It stopped at the most points allowed, before the surface reached the whole edge of the scan.";
  }
  if (run->stopped())
    return;
  const TinFitReport fit = TinFitOf(points, checks, [run] { return run->stopped(); });
  target->report = std::to_string(points.size()) + " of " + std::to_string(used) +
                   (scan.groundOnly ? " ground points" : " points") + " used. " +
                   (fit.count == 0 ? std::string("How far the scan is from the surface could not be checked.")
                                   : "The scan is " + FormatLinear(fit.average, precision) + " from the surface on average, " +
                                         FormatLinear(fit.worst, precision) + " at worst.") +
                   note;
  auto xyz = std::make_shared<std::vector<double>>();
  xyz->reserve(points.size() * 3);
  for (const TinInputPoint& p : points)
    xyz->insert(xyz->end(), {p.x, p.y, p.z});
  scan.points = std::move(xyz);
}

/// Hands \p targets to the worker.
void StartReading(AppCommandState& st, std::vector<SurfaceRun::Target> targets) {
  auto run = std::make_unique<SurfaceRun>();
  run->originX = st.drawing.worldDocumentOriginX;
  run->originY = st.drawing.worldDocumentOriginY;
  for (SurfaceRun::Target& t : targets) {
    t.scan.readFrom = SurfaceScanFingerprint(st, t.scan);
    for (const auto& pc : t.clouds)
      run->pointsToRead += 2 * pc->totalPointCount;  // once to measure, once to pick
  }
  run->targets = std::move(targets);
  run->thread = std::thread([job = run.get(), precision = st.displayLinearPrecision] {
    for (SurfaceRun::Target& target : job->targets)
      if (!job->stopped())
        ReadSurfacePoints(job, &target, precision);
    job->done.store(true, std::memory_order_release);
  });
  st.pointCloudSurfaceAsync = std::move(run);
}

bool ReadyToRead(const AppCommandState& st, std::vector<std::string>& log) {
  if (ActiveProjectPointsReadOnly(st))
    log.push_back(std::string(kVerb) + " - the project is read-only; nothing was changed.");
  else
    return NoScanJobRunning(st, kVerb, log);
  return false;
}

/// "WITHIN 0.1" and the like, one of them to each comma.
bool ParseOption(const std::string& text, CadSurfaceScan* scan) {
  std::istringstream in(StringUtil::toLowerAsciiCopy(text));
  std::string word, number, extra;
  in >> word >> number >> extra;
  if (!extra.empty())
    return false;
  if (number.empty()) {
    scan->groundOnly = word != "all";
    return word == "ground" || word == "all";
  }
  double value = 0.0;
  if (!ParseFiniteNumber(number, &value) || !(value > 0.0))
    return false;
  if (word == "within") {
    scan->thin = CadSurfaceScan::Thin::Tolerance;
    scan->tolerance = value;
  } else if (word == "every") {
    scan->thin = CadSurfaceScan::Thin::EvenSpacing;
    scan->spacing = value;
  } else if (word == "max" && value >= CadSurfaceScan::kFewestMaxPoints && value <= CadSurfaceScan::kMostMaxPoints) {
    scan->maxPoints = static_cast<std::uint32_t>(value);
  } else {
    return false;
  }
  return true;
}

}  // namespace

std::uint64_t SurfaceScanFingerprint(const AppCommandState& st, const CadSurfaceScan& scan) {
  const std::vector<std::shared_ptr<const CadPointCloud>> clouds = CloudsOf(st, scan);
  if (clouds.empty() || clouds.size() < scan.cloudIds.size())
    return 0;
  ContentHash hash;
  for (const auto& pc : clouds)
    HashCloud(&hash, *pc, scan.groundOnly);
  return hash.value();
}

bool SurfaceScanChanged(const AppCommandState& st, const CadSurface& surface) {
  return surface.scan.linked() && SurfaceScanFingerprint(st, surface.scan) != surface.scan.readFrom;
}

bool SurfaceScanBeingRead(const AppCommandState& st, std::uint64_t surfaceId) {
  if (!st.pointCloudSurfaceAsync || surfaceId == 0)
    return false;
  const auto& targets = st.pointCloudSurfaceAsync->targets;
  return std::any_of(targets.begin(), targets.end(), [&](const auto& t) { return t.surfaceId == surfaceId; });
}

CadSurfaceScan PointCloudSurfaceSettings(const AppCommandState& st) {
  CadSurfaceScan scan = st.pointCloudSurfaceFeet;
  scan.tolerance = scan.tolerance > 0.0 ? scan.tolerance / FeetPerUnit(st) : RoundLengthFromFeet(st, 0.1);
  scan.spacing = scan.spacing > 0.0 ? scan.spacing / FeetPerUnit(st) : RoundLengthFromFeet(st, 5.0);
  return scan;
}

bool RereadChangedSurfaceScans(AppCommandState& st, const std::vector<std::size_t>& surfaces, std::vector<std::string>& log) {
  std::vector<std::size_t> changed;
  for (const std::size_t i : surfaces)
    if (!st.drawing.cadSurfaces[i].dataShortcutReadOnly && SurfaceScanChanged(st, st.drawing.cadSurfaces[i]))
      changed.push_back(i);
  if (changed.empty() || !ReadyToRead(st, log))
    return false;
  EnsureEntityIds(st);
  std::vector<SurfaceRun::Target> targets;
  for (const std::size_t i : changed) {
    const CadSurface& surface = st.drawing.cadSurfaces[i];
    SurfaceRun::Target t{st.drawing.cadSurfaceAttrs[i].id, surface.name, surface.scan, ReadableClouds(st, surface.scan, log), {}, {}};
    if (t.clouds.empty())
      log.push_back("Surface \"" + surface.name + "\" keeps the points it has.");
    else
      targets.push_back(std::move(t));
  }
  if (targets.empty())
    return false;
  log.push_back(std::string(kVerb) + " - reading the scan again...");
  StartReading(st, std::move(targets));
  return true;
}

void RunPointCloudSurface(AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
  const std::vector<std::string> parts = StringUtil::splitCommaFields(args);
  SurfaceRun::Target t;
  t.name = parts.empty() ? std::string() : parts.front();
  const int existing = t.name.empty() ? -1 : FindSurfaceIndex(st, t.name);
  const bool linked = existing >= 0 && st.drawing.cadSurfaces[static_cast<std::size_t>(existing)].scan.linked();
  t.scan = linked ? st.drawing.cadSurfaces[static_cast<std::size_t>(existing)].scan : PointCloudSurfaceSettings(st);
  bool ok = !t.name.empty();
  for (std::size_t i = 1; i < parts.size(); ++i)
    ok = ok && ParseOption(parts[i], &t.scan);
  if (!ok) {
    log.push_back(std::string(kVerb) + " - use " + kVerb + " <name>[, GROUND|ALL][, WITHIN <height>|EVERY <spacing>][, MAX <" +
                  std::to_string(CadSurfaceScan::kFewestMaxPoints) + " to " + std::to_string(CadSurfaceScan::kMostMaxPoints) +
                  " points>].");
    return;
  }
  if (existing >= 0 && !linked) {
    log.push_back(std::string(kVerb) + " - a surface named \"" + t.name + "\" already exists.");
    return;
  }
  if (linked && st.drawing.cadSurfaces[static_cast<std::size_t>(existing)].dataShortcutReadOnly) {
    log.push_back(std::string(kVerb) + " - surface reference \"" + t.name + "\" is read-only.");
    return;
  }
  if (!ReadyToRead(st, log))
    return;
  EnsureEntityIds(st);
  if (linked) {
    t.surfaceId = st.drawing.cadSurfaceAttrs[static_cast<std::size_t>(existing)].id;
  } else {
    t.scan.cloudIds = TargetClouds(st);
    if (t.scan.cloudIds.empty()) {
      log.push_back(std::string(kVerb) + " - there is no visible point cloud in this drawing.");
      return;
    }
  }
  t.clouds = ReadableClouds(st, t.scan, log);
  if (t.clouds.empty())
    return;
  st.pointCloudSurfaceFeet = t.scan;
  st.pointCloudSurfaceFeet.cloudIds.clear();
  st.pointCloudSurfaceFeet.points.reset();
  st.pointCloudSurfaceFeet.tolerance *= FeetPerUnit(st);
  st.pointCloudSurfaceFeet.spacing *= FeetPerUnit(st);
  log.push_back(std::string(kVerb) + " - reading the scan for surface \"" + t.name + "\"...");
  std::vector<SurfaceRun::Target> targets;
  targets.push_back(std::move(t));
  StartReading(st, std::move(targets));
}

void CancelScanJobs(AppCommandState& st) {
  const auto cancel = [](const auto& job) {
    if (job)
      job->cancelRequested.store(true, std::memory_order_release);
  };
  cancel(st.pointCloudClassifyAsync);
  cancel(st.pointCloudSurfaceAsync);
  cancel(st.pointCloudGridAsync);
  cancel(st.pointCloudShapeAsync);
  cancel(st.pointCloudCompareAsync);
  cancel(st.pointCloudFitAsync);
}

void TickPointCloudSurfaces(AppCommandState& st, std::vector<std::string>& log) {
  for (CadSurface& surface : st.drawing.cadSurfaces) {
    const bool changed = SurfaceScanChanged(st, surface);
    if (changed && !surface.scan.changeReported)
      log.push_back("Surface \"" + surface.name + "\" is out of date: " +
                    (SurfaceScanFingerprint(st, surface.scan) == 0 ? "a point cloud it was made from is gone."
                                                                   : "its point cloud changed. Rebuild it to read the scan again."));
    surface.scan.changeReported = changed;
  }

  if (!st.pointCloudSurfaceAsync || !st.pointCloudSurfaceAsync->done.load(std::memory_order_acquire))
    return;
  const std::unique_ptr<SurfaceRun> run = std::move(st.pointCloudSurfaceAsync);
  run->thread.join();
  if (run->stopped()) {
    log.push_back(std::string(kVerb) + " - cancelled; nothing was changed.");
    return;
  }
  if (ActiveProjectPointsReadOnly(st)) {
    log.push_back(std::string(kVerb) + " - the project is read-only; nothing was changed.");
    return;
  }
  // One step to undo, whatever is rebuilt. The revision goes up before, so that what is built is up to date, as in
  // AddSurface.
  bool begun = false;
  const auto begin = [&](const char* step) {
    if (begun)
      return;
    begun = true;
    PushUndoSnapshot(st, step);
    BumpCadGpuCache(st);
  };
  for (SurfaceRun::Target& t : run->targets) {
    const int index = t.surfaceId != 0 ? FindSurfaceIndexById(st, t.surfaceId) : FindSurfaceIndex(st, t.name);
    std::string why = t.error;
    // A scan clipped or moved meanwhile gives a surface that is marked out of date.
    if (why.empty() && (CloudsOf(st, t.scan).size() < t.scan.cloudIds.size() || (t.surfaceId != 0 && index < 0)))
      why = "it, or a point cloud it is made from, was deleted meanwhile.";
    if (why.empty() && t.surfaceId == 0 && index >= 0)
      why = "a surface named \"" + t.name + "\" was made meanwhile.";
    if (!why.empty()) {
      log.push_back(std::string(kVerb) + " - \"" + t.name + "\": " + why);
      continue;
    }
    // The document origin may have moved while the scan was read.
    const double dx = run->originX - st.drawing.worldDocumentOriginX, dy = run->originY - st.drawing.worldDocumentOriginY;
    if (dx != 0.0 || dy != 0.0)
      t.scan.points = ShiftedInPlan(t.scan.points, dx, dy);
    begin(t.surfaceId == 0 ? "Surface from a point cloud" : run->rebuildToo.empty() ? "Rebuild surface" : "Rebuild surfaces");
    if (t.surfaceId == 0) {
      CadSurface surface;
      surface.name = t.name;
      surface.scan = std::move(t.scan);
      (void)AddSurface(st, std::move(surface), log);
    } else {
      st.drawing.cadSurfaces[static_cast<std::size_t>(index)].scan = std::move(t.scan);
      RebuildSurfaceFromSources(st, static_cast<std::size_t>(index), log);
    }
    log.push_back(std::string(kVerb) + " - \"" + t.name + "\": " + t.report);
  }
  for (const std::uint64_t id : run->rebuildToo)
    if (const int index = FindSurfaceIndexById(st, id); index >= 0) {
      begin("Rebuild surfaces");
      RebuildSurfaceFromSources(st, static_cast<std::size_t>(index), log);
    }
}

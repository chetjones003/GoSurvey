#include "CadCommandsInternal.hpp"
#include "CadCoordinateFrame.hpp"
#include "GoSurvey/PointCloud/Octree.hpp"
#include "GoSurvey/PointCloud/CylinderFit.hpp"
#include "GoSurvey/PointCloud/PipeTrace.hpp"
#include <GoSurvey/IO/PointCloudCacheImport.hpp>
#include <GoSurvey/IO/PointCloudFormats.hpp>
#include <GoSurvey/IO/ModelImport.hpp>
#include "DwgMeshConvert.hpp"
#include "DwgIo.hpp"
#include "pointcloud/CadPointCloudTargets.hpp"
#include "pointcloud/CadPointCloudView.hpp"
#include <GoSurvey/UI/FileDialogs.hpp>
#include <algorithm>
#include <array>
#include <cassert>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace pointcloudcmd {

void ReadSample(const pointcloudcache::OpenCache& cache, std::int64_t previewCap, pointcloud::PointSet* out,
                std::atomic<std::int64_t>* leavesReadOut, std::atomic<std::int64_t>* totalLeavesOut,
                const std::atomic<bool>* cancel) {
  const std::int64_t every = cache.totalPointCount / std::max<std::int64_t>(1, previewCap);
  if (totalLeavesOut) {
    std::int64_t leafCount = 0;
    for (const auto& n : cache.octree.nodes)
      if (n.isLeaf()) ++leafCount;
    totalLeavesOut->store(leafCount, std::memory_order_relaxed);
  }
  pointcloud::PointSet leaf;
  for (int i = 0; i < static_cast<int>(cache.octree.nodes.size()); ++i) {
    if (!cache.octree.nodes[static_cast<size_t>(i)].isLeaf()) continue;
    if (cancel && cancel->load(std::memory_order_acquire)) return;
    if (pointcloudcache::ReadLeaf(cache, i, &leaf))
      for (std::size_t p = 0; p < leaf.count(); ++p)
        if (pointcloud::InSample(leaf.xyz[p * 3], leaf.xyz[p * 3 + 1], leaf.xyz[p * 3 + 2], every))
          out->append(leaf, p);
    if (leavesReadOut) leavesReadOut->fetch_add(1, std::memory_order_relaxed);
  }
}

}  // namespace pointcloudcmd

/// The background half of `StartPointCloudImportAsync` (REQ-172 / ADR-060, D-2026-09-17-d — E57
/// delivered first). Touches ONLY `*job`'s own fields plus the read-only source/cache paths —
/// never `AppCommandState` — so it is safe to run on a worker thread while the main thread keeps
/// using `st` for everything else (architecture §8's one-shot-worker contract).
void RunPointCloudImportWorker(AppCommandState::PointCloudImportAsync* job) {
  std::string errorMessage;
  bool built = true;
  using SourceFormat = AppCommandState::PointCloudImportAsync::SourceFormat;
  bool reuse = pointcloudcache::MatchesSource(job->cachePath, job->sourcePath);
  if (reuse && (job->format == SourceFormat::Las || job->format == SourceFormat::Laz))
    reuse = pointcloudcache::Open(job->cachePath).cache.hasClasses;  // built before caches kept classes
  if (job->format == SourceFormat::E57) {
    const pointcloud_e57::Setups setups = pointcloud_e57::ReadSetups(job->sourcePath);
    job->stands = setups.first;
    if (reuse && setups.apart)
      reuse = pointcloudcache::Open(job->cachePath).cache.scansPlaced;  // built when they were left on top of each other
  }
  if (!reuse) {
    job->cacheRebuilt = true;
    std::vector<std::string> buildLog;  // human-readable lines; not surfaced yet (numeric progress
                                        // is what the UI polls) but kept for a future log dump.
    if (job->format == SourceFormat::Pts) {
      built = pointcloudcache_io::BuildFromPts(job->sourcePath, job->cachePath, buildLog,
                                            &errorMessage, &job->pointsStreamed,
                                            &job->pointsFinalized, &job->cancelRequested);
    } else if (job->format == SourceFormat::Ptx) {
      built = pointcloudcache_io::BuildFromPtx(job->sourcePath, job->cachePath, buildLog,
                                            &errorMessage, &job->pointsStreamed,
                                            &job->pointsFinalized, &job->cancelRequested);
    } else if (job->format == SourceFormat::Las) {
      built = pointcloudcache_io::BuildFromLas(job->sourcePath, job->cachePath, buildLog,
                                            &errorMessage, &job->pointsStreamed,
                                            &job->pointsFinalized, &job->cancelRequested);
    } else if (job->format == SourceFormat::Laz) {
      built = pointcloudcache_io::BuildFromLaz(job->sourcePath, job->cachePath, buildLog,
                                            &errorMessage, &job->pointsStreamed,
                                            &job->pointsFinalized, &job->cancelRequested);
    } else {
      built = pointcloudcache_io::BuildFromE57(job->sourcePath, job->cachePath, buildLog,
                                            &errorMessage, &job->pointsStreamed,
                                            &job->pointsFinalized, &job->cancelRequested);
    }
  }
  if (!built) {
    job->ok = false;
    job->errorMessage = errorMessage.empty() ? "point-cloud cache build failed" : errorMessage;
    job->done.store(true, std::memory_order_release);
    return;
  }

  const pointcloudcache::OpenResult opened = pointcloudcache::Open(job->cachePath);
  if (!opened.ok) {
    job->ok = false;
    job->errorMessage = opened.errorMessage;
    job->done.store(true, std::memory_order_release);
    return;
  }

  job->octree = opened.cache.octree;
  job->totalPointCount = opened.cache.totalPointCount;
  job->scanVersion = pointcloudcache::ScanVersion(opened.cache);
  pointcloudcmd::ReadSample(opened.cache, pointcloudcmd::kPreviewCap, &job->preview, &job->previewLeavesRead,
                            &job->previewTotalLeaves);
  job->ok = !job->preview.xyz.empty();
  if (!job->ok) job->errorMessage = "internal error: preview sample came back empty";
  job->done.store(true, std::memory_order_release);
}


namespace {

/// Puts a scan just read where its file says it stands: in the units of the drawing, about the drawing's own origin.
/// \p first: there is nothing else in the drawing yet.
void PlaceNewCloud(AppCommandState& st, const AppCommandState::PointCloudImportAsync& job, bool first, CadPointCloud* cloud,
                   std::vector<std::string>& log) {
  pointcloud::Placement& placed = cloud->placement;
  placed = job.stands;
  if (job.format == AppCommandState::PointCloudImportAsync::SourceFormat::E57) {
    const double scale = 1.0 / (FeetPerUnit(st) * GoSurvey::Core::MetersPerInsUnit(2, CadUsSurveyFoot(st)));
    for (double* part : {placed.origin, placed.xAxis, placed.yAxis, placed.zAxis})
      for (int i = 0; i < 3; ++i)
        part[i] *= scale;
    if (std::fabs(scale - 1.0) > 1e-9) {
      char msg[160];
      std::snprintf(msg, sizeof(msg), "E57 scans are in meters; this one was scaled by %.9g to the units of the drawing.", scale);
      log.push_back(msg);
    }
  }
  placed.origin[0] -= st.drawing.worldDocumentOriginX;
  placed.origin[1] -= st.drawing.worldDocumentOriginY;
  placed.mapToDrawing(cloud->pointsXyz);

  // The first thing in a drawing decides where its numbers are kept small, as the first typed point does.
  if (!first || st.drawing.worldDocumentOriginX != 0.0 || st.drawing.worldDocumentOriginY != 0.0)
    return;
  double low[2], high[2];
  for (std::size_t i = 0; i + 2 < cloud->pointsXyz.size(); i += 3)
    for (std::size_t k = 0; k < 2; ++k) {
      const double v = cloud->pointsXyz[i + k];
      low[k] = i == 0 ? v : std::min(low[k], v);
      high[k] = i == 0 ? v : std::max(high[k], v);
    }
  const double middle[2] = {std::round(0.5 * (low[0] + high[0])), std::round(0.5 * (low[1] + high[1]))};
  const double farthest = std::max(std::fabs(middle[0]), std::fabs(middle[1]));
  if (!(farthest >= CadCoord::kLargeCoordinateRebaseThreshold) || farthest > CadCoord::kMaxEstablishableOriginMagnitude)
    return;
  CadCoord::ApplyDocumentOriginRebase(st, middle[0], middle[1], &log);
  for (std::size_t k = 0; k < 2; ++k)
    placed.origin[k] -= middle[k];
  for (std::size_t i = 0; i + 2 < cloud->pointsXyz.size(); i += 3)
    for (std::size_t k = 0; k < 2; ++k)
      cloud->pointsXyz[i + k] -= middle[k];
}

}  // namespace

void TickPointCloudImport(AppCommandState& st, std::vector<std::string>& log) {
  if (!st.pointCloudImportAsync) return;
  AppCommandState::PointCloudImportAsync& job = *st.pointCloudImportAsync;
  if (!job.done.load(std::memory_order_acquire)) return;
  job.thread.join();

  if (!job.ok) {
    log.push_back("POINTCLOUDATTACH — " + job.errorMessage);
    st.pointCloudImportAsync.reset();
    if (st.bench.pointCloudImportPending)
      InstallPointCloudBenchScene(st, log);  // no cloud landed — restores the bench-cleared stores
    return;
  }

  auto cloud = std::make_shared<CadPointCloud>();
  cloud->sourcePath = job.sourcePath;
  cloud->cloudCachePath = job.cachePath;
  cloud->octree = std::move(job.octree);
  cloud->totalPointCount = job.totalPointCount;
  cloud->scanVersion = job.scanVersion;
  cloud->pointsXyz = std::move(job.preview.xyz);
  cloud->colorsRgb = std::move(job.preview.colorsRgb);
  cloud->intensity = std::move(job.preview.intensity);
  cloud->classes = job.preview.classes;
  cloud->sourceClasses = std::move(job.preview.classes);
  cloud->prioritySample = true;
  double extent[4] = {};
  const bool first = !ComputeWorldExtents(st, &extent[0], &extent[1], &extent[2], &extent[3]);
  PlaceNewCloud(st, job, first, cloud.get(), log);

  PushUndoSnapshot(st, "Import point cloud");
  if (job.cacheRebuilt)
    st.pointCloudOpenCaches.clear();
  for (std::size_t i = 0; i < st.drawing.cadPointClouds.size(); ++i) {
    auto& other = st.drawing.cadPointClouds[i];
    if (!other || other->cloudCachePath != job.cachePath)
      continue;
    // Another attachment of the same scan. What it kept of a cache that has been replaced no longer fits, so it has to be
    // read again even on a locked layer; one that only lacks the classes read since is left as it is there.
    const bool lacksClasses =
        !cloud->sourceClasses.empty() && other->sourceClasses.empty() && other->hiddenPreview.classes.empty();
    if (!job.cacheRebuilt && (!lacksClasses || pointcloudcmd::LockedLayerOf(st, i)))
      continue;
    auto stale = std::make_shared<CadPointCloud>(*other);
    stale->sampleStale = true;
    stale->totalPointCount = cloud->totalPointCount;
    stale->scanVersion = cloud->scanVersion;
    other = std::move(stale);
  }

  st.drawing.cadPointClouds.push_back(cloud);
  st.drawing.cadPointCloudAttrs.push_back(MakeNewEntityAttrs(st));
  BumpCadGpuCache(st);
  if (first && !st.bench.pointCloudImportPending)
    RequestZoomExtents(st);  // it can stand anywhere on the earth

  char msg[384];
  std::snprintf(msg, sizeof(msg),
                "Imported %s — %lld points (out-of-core; %lld in preview sample).",
                std::filesystem::u8path(job.sourcePath).filename().u8string().c_str(),
                static_cast<long long>(cloud->totalPointCount),
                static_cast<long long>(cloud->pointCount()));
  log.push_back(msg);
  st.pointCloudImportAsync.reset();
  if (st.bench.pointCloudImportPending)
    InstallPointCloudBenchScene(st, log);  // BENCH POINTCLOUD was waiting on this import
}

namespace {
/// "~2m 30s remaining" / "~45s remaining" — never a negative or absurd figure: `seconds` is
/// clamped to a sane cap so an early, noisy fraction estimate (e.g. the first tick of phase 2,
/// before enough points have finalized to trust the extrapolation) does not print "~11 hours."
std::string FormatEtaRemaining(double seconds) {
  if (!(seconds > 0.0)) return "estimating...";
  seconds = std::min(seconds, 24.0 * 3600.0);
  const int totalSec = static_cast<int>(seconds);
  if (totalSec < 60) return "~" + std::to_string(totalSec) + "s remaining";
  const int mins = totalSec / 60;
  const int secs = totalSec % 60;
  return "~" + std::to_string(mins) + "m " + std::to_string(secs) + "s remaining";
}
}  // namespace

PointCloudImportProgress UpdatePointCloudImportProgress(AppCommandState::PointCloudImportAsync& job) {
  const std::int64_t total = job.totalPointsEstimate;
  const std::int64_t streamed = job.pointsStreamed.load(std::memory_order_relaxed);
  const std::int64_t finalized = job.pointsFinalized.load(std::memory_order_relaxed);
  const std::int64_t leavesRead = job.previewLeavesRead.load(std::memory_order_relaxed);
  const std::int64_t totalLeaves = job.previewTotalLeaves.load(std::memory_order_relaxed);

  // Three real phases, in strict sequence (see pointcloudcache_io::BuildFromE57 and
  // RunPointCloudImportWorker): streaming completes fully before the recursive octree split
  // starts, which completes fully before the preview sample is read back. Phase 3 was invisible
  // before this fix — it re-reads the WHOLE cache off disk to subsample it, a real full pass with
  // no progress signal at all, which is exactly what read as "stuck at 100%" (TASK-270 log): the
  // bar itself was reporting phase 1+2 as 100% while the worker kept working on phase 3.
  PointCloudImportProgress progress;
  const bool phase1Done = total > 0 && streamed >= total;
  const bool phase2Done = phase1Done && finalized >= total;
  if (phase2Done) progress.phase = "Sampling preview...";
  else if (phase1Done) progress.phase = "Building spatial index...";

  // Weighted by rough relative cost, not by point count: phase 2 re-reads/re-writes the dataset
  // across several octree levels (the slowest part), phase 3 is one more full read-back.
  if (total > 0) {
    const float p1 = std::min(1.f, static_cast<float>(streamed) / static_cast<float>(total));
    const float p2 = std::min(1.f, static_cast<float>(finalized) / static_cast<float>(total));
    const float p3 = totalLeaves > 0
                         ? std::min(1.f, static_cast<float>(leavesRead) / static_cast<float>(totalLeaves))
                         : 0.f;
    progress.fraction = 0.35f * p1 + 0.45f * p2 + 0.20f * p3;
  }

  // Recomputed at most once a second — every-frame recomputation made the countdown jitter rather
  // than tick like a clock, which is what a reader expects from a "time remaining" line.
  const auto now = std::chrono::steady_clock::now();
  if (total > 0 && std::chrono::duration<double>(now - job.lastEtaUpdate).count() >= 1.0) {
    const double elapsed = std::chrono::duration<double>(now - job.startTime).count();
    // Only trust the extrapolation once there is real progress to extrapolate FROM — an ETA
    // computed from the first half-percent of a multi-hour build is noise, not information.
    job.cachedEtaText = progress.fraction > 0.005f
                            ? FormatEtaRemaining(elapsed * (1.0 - progress.fraction) / progress.fraction)
                            : "estimating...";
    job.lastEtaUpdate = now;
  }
  if (total > 0) progress.eta = job.cachedEtaText;
  return progress;
}

/// The clouds an export covers: the selected ones, or every cloud in the drawing when none is
/// selected (REQ-172: "Export writes the selected cloud(s) (or all, when none selected)").
std::set<int> ResolvePointCloudsForExport(const AppCommandState& st) {
  std::set<int> resolved;
  for (const auto& e : st.selection) {
    if (e.type == SelectedEntity::Type::PointCloud && e.index >= 0 &&
        static_cast<size_t>(e.index) < st.drawing.cadPointClouds.size())
      resolved.insert(e.index);
  }
  if (resolved.empty()) {
    for (int i = 0; i < static_cast<int>(st.drawing.cadPointClouds.size()); ++i) resolved.insert(i);
  }
  return resolved;
}

/// Every point of the clouds in \p resolved, in world coordinates and merged into one set: each cloud's whole `.gscloud` cache as its view shows
/// it, or its in-memory preview when it has none. A channel any cloud has is carried, zero-filled for the others.
static pointcloud::PointSet CollectPointCloudsForExport(const AppCommandState& st, const std::set<int>& resolved) {
  pointcloud::PointSet all;
  for (int idx : resolved) {
    const CadPointCloud& cloud = *st.drawing.cadPointClouds[static_cast<size_t>(idx)];
    pointcloud::PointSet own;
    if (cloud.hasOutOfCoreCache()) {
      const pointcloudcache::OpenResult opened = pointcloudcache::Open(cloud.cloudCachePath, cloud.view);
      if (opened.ok) {
        pointcloudcmd::ReadSample(opened.cache, opened.cache.totalPointCount, &own);  // a cap of everything: every point
        cloud.placement.mapToDrawing(own.xyz);  // where the cloud is placed (issue #1700)
      }
    }
    if (own.xyz.empty())
      own = {cloud.pointsXyz, cloud.colorsRgb, cloud.intensity, cloud.classes};

    if (all.count() == 0) {  // a whole scan is too much to hold twice
      all = std::move(own);
      continue;
    }
    const std::size_t before = all.count(), after = before + own.count();
    const auto merge = [&](auto& to, const auto& from, std::size_t perPoint) {
      if (to.empty() && from.empty())
        return;
      to.resize(before * perPoint);
      to.insert(to.end(), from.begin(), from.end());
      to.resize(after * perPoint);
    };
    merge(all.colorsRgb, own.colorsRgb, 3);
    merge(all.intensity, own.intensity, 1);
    merge(all.classes, own.classes, 1);
    all.xyz.insert(all.xyz.end(), own.xyz.begin(), own.xyz.end());
  }
  for (std::size_t i = 0; i + 2 < all.xyz.size(); i += 3) {
    all.xyz[i] += st.drawing.worldDocumentOriginX;
    all.xyz[i + 1] += st.drawing.worldDocumentOriginY;
  }
  return all;
}

const char* PointCloudExportCommandName(PointCloudExportFormat format) {
  switch (format) {
    case PointCloudExportFormat::Pts: return "EXPORTPTS";
    case PointCloudExportFormat::Ptx: return "EXPORTPTX";
    case PointCloudExportFormat::Las: return "EXPORTLAS";
    case PointCloudExportFormat::Laz: return "EXPORTLAZ";
  }
  return "EXPORTPTS";
}


PointCloudExportPlan PlanPointCloudExport(const AppCommandState& st, PointCloudExportFormat format) {
  PointCloudExportPlan plan;
  const std::set<int> resolved = ResolvePointCloudsForExport(st);
  plan.cloudCount = static_cast<int>(resolved.size());
  plan.fromSelection = false;
  for (const auto& e : st.selection)
    if (e.type == SelectedEntity::Type::PointCloud && e.index >= 0 &&
        static_cast<size_t>(e.index) < st.drawing.cadPointClouds.size())
      plan.fromSelection = true;
  for (int idx : resolved) {
    const auto& cloud = st.drawing.cadPointClouds[static_cast<size_t>(idx)];
    plan.pointCount += PointCloudShownCount(*cloud);
  }
  const char* ext = format == PointCloudExportFormat::Pts ? ".pts"
                  : format == PointCloudExportFormat::Ptx ? ".ptx"
                  : format == PointCloudExportFormat::Las ? ".las" : ".laz";
  plan.defaultFileName =
      resolved.size() == 1
          ? std::filesystem::u8path(st.drawing.cadPointClouds[static_cast<size_t>(*resolved.begin())]->sourcePath)
                    .stem().u8string() + ext
          : std::string("pointclouds") + ext;
  return plan;
}

/// REQ-172 export (PTS issue #825 increment 1, PTX 2, LAS 3, LAZ 4) — the one writer behind
/// `EXPORTPTS` / `EXPORTPTX` / `EXPORTLAS` / `EXPORTLAZ` and the Qt export dialog, which differ
/// only in how \p pathUtf8 is chosen. See \ref ResolvePointCloudsForExport for cloud
/// resolution; the merged points are written to ONE file.
///
/// **Documented choice, not a spec requirement either way**: multiple resolved clouds are
/// concatenated into a single file rather than written one-file-per-cloud (PTX: into one scan
/// block with an identity setup transform — `WritePtxFile`'s documented choice). These formats
/// have no per-cloud structure beyond a flat point list, and REQ-172's acceptance text only
/// exercises the single-cloud case.

bool PointCloudVisible(const AppCommandState& st, size_t index) {
  if (index >= st.drawing.cadPointClouds.size())
    return false;
  if (!st.drawing.cadPointClouds[index])
    return false;
  if (index >= st.drawing.cadPointCloudAttrs.size())
    return true;  // attrs are length-locked to cadPointClouds; short array means defaults, not hidden
  const EntityAttributes& a = st.drawing.cadPointCloudAttrs[index];
  // REQ-084 (d): an isolated-out cloud is invisible, so it must not be drawn OR answer a click.
  if (CadEntityIdHidden(&st.hiddenEntityIds, a.id))
    return false;
  const CadLayerRow* lr = FindDrawingLayerRowCi(st, a.layer);
  return !(lr && (!lr->on || lr->frozen));
}

void StartExtractCenterlineCommand(AppCommandState& st, std::vector<std::string>& log) {
  stepengine::BeginSession(st, std::make_unique<stepengine::ExtractCenterlineSession>(), /*recordAsLastCommand=*/true);
  st.pointCloudOpenCaches.clear();
  log.push_back("EXTRACTCENTERLINE — hover a scanned pipe/pole/column and click to place its "
                "centerline (Esc to cancel).");
}

const pointcloudcache::OpenCache* GetOrOpenPointCloudCache(AppCommandState& st, int cloudIdx) {
  const CadPointCloud& pc = *st.drawing.cadPointClouds[static_cast<size_t>(cloudIdx)];
  for (const auto& entry : st.pointCloudOpenCaches)
    if (entry.cloudIndex == cloudIdx && entry.cachePath == pc.cloudCachePath && entry.view == pc.view)
      return entry.ok ? &entry.cache : nullptr;
  // No entry, or the cloud at this index was re-imported/replaced since the last open (a
  // different `cloudCachePath`), or shows other points (`view`) — drop any stale entry for this index and open fresh.
  st.pointCloudOpenCaches.erase(
      std::remove_if(st.pointCloudOpenCaches.begin(), st.pointCloudOpenCaches.end(),
                     [&](const auto& e) { return e.cloudIndex == cloudIdx; }),
      st.pointCloudOpenCaches.end());
  AppCommandState::PointCloudOpenCacheEntry entry;
  entry.cloudIndex = cloudIdx;
  entry.cachePath = pc.cloudCachePath;
  entry.view = pc.view;
  const pointcloudcache::OpenResult opened = pointcloudcache::Open(pc.cloudCachePath, pc.view);
  entry.ok = opened.ok;
  if (opened.ok)
    entry.cache = opened.cache;
  st.pointCloudOpenCaches.push_back(std::move(entry));
  return st.pointCloudOpenCaches.back().ok ? &st.pointCloudOpenCaches.back().cache : nullptr;
}

// Reads every point within `radius` of (cx,cy,cz) from `cache`'s leaves near that point (ADR-060) —
// real scan density, not the bounded REQ-171 preview sample.
static void ReadExtractCenterlineNeighborhood(const pointcloudcache::OpenCache& cache,
                                              const pointcloud::Placement& place, double cx,
                                              double cy, double cz, double radius,
                                              std::vector<double>& outNeighborhood) {
  // The octree is in cache coordinates: the probe sphere goes into them through the placement
  // (issue #1700), and every point read comes back out to the drawing.
  double q[3] = {cx, cy, cz};
  double qRadius = radius;
  if (!place.isIdentity()) {
    if (!place.toCache(cx, cy, cz, q) || !(place.scale() > 0.0))
      return;
    qRadius = radius / place.scale();
  }
  const std::vector<std::int32_t> leaves =
      pointcloud::QueryLeavesNearPoint(cache.octree, q[0], q[1], q[2], qRadius);
  const double r2 = radius * radius;
  std::vector<double> leafXyz;
  std::vector<float> leafColors, leafIntensity;
  for (std::int32_t leafIdx : leaves) {
    leafXyz.clear();
    leafColors.clear();
    leafIntensity.clear();
    if (!pointcloudcache::ReadLeafPoints(cache, leafIdx, leafXyz, leafColors, leafIntensity))
      continue;
    place.mapToDrawing(leafXyz);
    for (size_t i = 0; i + 2 < leafXyz.size(); i += 3) {
      const double dx = leafXyz[i] - cx, dy = leafXyz[i + 1] - cy, dz = leafXyz[i + 2] - cz;
      if (dx * dx + dy * dy + dz * dz <= r2) {
        outNeighborhood.push_back(leafXyz[i]);
        outNeighborhood.push_back(leafXyz[i + 1]);
        outNeighborhood.push_back(leafXyz[i + 2]);
      }
    }
  }
}

/// Gives \p use every visible scan point in the leaves nearest \p ray 's line, those within \p radius of it among
/// them, at the scan's full density; a cloud without a cache gives its preview. This is for what the cursor is on, so only
/// a slice's own points while there is one; what is then fitted is read without it. False when a cache failed to open.
static bool ForEachScanPointNear(AppCommandState& st, const ray3d::Ray& ray, double radius,
                                 const std::function<void(int cloud, const ray3d::Vec3&)>& use,
                                 const std::function<bool(int cloud)>& reads = nullptr) {
  constexpr int kMaxLeaves = 24;
  const pointcloud::Slice& slice = st.pointCloudDisplay.slice;
  bool allOpened = true;
  for (size_t pci = 0; pci < st.drawing.cadPointClouds.size(); ++pci) {
    const std::shared_ptr<const CadPointCloud> pc = st.drawing.cadPointClouds[pci];
    const int cloud = static_cast<int>(pci);
    if (!pc || !PointCloudVisible(st, pci) || (reads && !reads(cloud)))
      continue;
    const auto useAll = [&](const std::vector<double>& xyz) {
      for (size_t i = 0; i + 2 < xyz.size(); i += 3)
        if (const ray3d::Vec3 p{xyz[i], xyz[i + 1], xyz[i + 2]}; slice.shows(p))
          use(cloud, p);
    };
    const pointcloudcache::OpenCache* cache = pc->hasOutOfCoreCache() ? GetOrOpenPointCloudCache(st, cloud) : nullptr;
    if (!cache) {
      allOpened = allOpened && !pc->hasOutOfCoreCache();
      useAll(pc->pointsXyz);
      continue;
    }
    // Asked in cache coordinates, through the cloud's placement (issue #1700).
    double o[3] = {ray.origin.x, ray.origin.y, ray.origin.z};
    double d[3] = {ray.dir.x, ray.dir.y, ray.dir.z};
    double cacheRadius = radius, co[3], cd[3];
    if (!pc->placement.isIdentity() && pc->placement.scale() > 0.0 &&
        pc->placement.toCache(o[0], o[1], o[2], co) && pc->placement.directionToCache(d[0], d[1], d[2], cd)) {
      const double length = std::sqrt(cd[0] * cd[0] + cd[1] * cd[1] + cd[2] * cd[2]);
      for (int k = 0; k < 3; ++k) {
        o[k] = co[k];
        d[k] = length > 0.0 ? cd[k] / length : cd[k];
      }
      cacheRadius = radius / pc->placement.scale();
    }
    std::vector<double> xyz;
    std::vector<float> colors, intensity;
    for (const pointcloud::CylinderLodLeaf& leaf : pointcloud::SelectLeavesInSlice(
             cache->octree, pc->placement, slice, o, d, cacheRadius, kMaxLeaves)) {
      if (!pointcloudcache::ReadLeafPoints(*cache, leaf.leafNodeIndex, xyz, colors, intensity))
        continue;
      pc->placement.mapToDrawing(xyz);
      useAll(xyz);
    }
  }
  return allOpened;
}

ray3d::Ray pointcloudcmd::SightOf(const stepengine::StepPickInput& pick) {
  constexpr double kAboveAll = 1.0e6;
  return pick.pickRay && pick.pickRay->valid() ? *pick.pickRay : ray3d::Ray{{pick.localX, pick.localY, kAboveAll}, {0.0, 0.0, -1.0}};
}

bool pointcloudcmd::ScanPointUnder(AppCommandState& st, const ray3d::Ray& ray, ray3d::Vec3* at, int* cloud,
                                     const std::function<bool(int cloud)>& reads, bool measured) {
  if (!ray.valid())
    return false;
  const double within = CadHoverEntityPickTolWorld(st);
  struct Under {
    double along, off;
    ray3d::Vec3 at;
    int cloud;
  };
  std::vector<Under> under;
  double nearest = std::numeric_limits<double>::infinity();
  (void)ForEachScanPointNear(st, ray, within, [&](int i, const ray3d::Vec3& p) {
    if (const double off = ray3d::RayPointDistance(ray, p); off <= within) {
      under.push_back({ray3d::Dot(ray3d::Sub(p, ray.origin), ray.dir), off, p, i});
      nearest = std::min(nearest, under.back().along);
    }
  }, reads);
  // Of what is in front, sloping away from the eye or not, the one the cursor is on.
  const double inFront = measured ? 3.0 * within : 0.0;
  const Under* best = nullptr;
  for (const Under& u : under)
    if (u.along <= nearest + inFront && (!best || u.off < best->off))
      best = &u;
  if (!best)
    return false;
  *at = best->at;
  if (cloud)
    *cloud = best->cloud;
  return true;
}

int pointcloudcmd::ScanWithPointAt(AppCommandState& st, const ray3d::Vec3& place) {
  constexpr double kSame = 1e-6;
  for (std::size_t i = 0; i < st.drawing.cadPointClouds.size(); ++i) {
    const std::shared_ptr<const CadPointCloud> pc = st.drawing.cadPointClouds[i];
    if (!pc || !PointCloudVisible(st, i))
      continue;
    std::vector<double> there;
    if (const pointcloudcache::OpenCache* cache = pc->hasOutOfCoreCache() ? GetOrOpenPointCloudCache(st, static_cast<int>(i)) : nullptr) {
      ReadExtractCenterlineNeighborhood(*cache, pc->placement, place.x, place.y, place.z, kSame, there);
    } else {
      for (std::size_t k = 0; there.empty() && k + 2 < pc->pointsXyz.size(); k += 3)
        if (const ray3d::Vec3 p{pc->pointsXyz[k], pc->pointsXyz[k + 1], pc->pointsXyz[k + 2]}; ray3d::Length(ray3d::Sub(p, place)) <= kSame)
          there = {p.x, p.y, p.z};
    }
    if (!there.empty())
      return static_cast<int>(i);
  }
  return -1;
}

void UpdateExtractCenterlineHover(AppCommandState& st, const ray3d::Ray& ray) {
  auto* sess = st.sessionAs<stepengine::ExtractCenterlineSession>();
  if (!sess)
    return;
  sess->hoverValid = false;
  if (!ray.valid()) {
    sess->hoverDiag = "invalid pick ray";
    return;
  }

  // Search radius for BOTH steps below: locating a real point near the cursor at all, and then the
  // fit neighborhood around it. One radius for both is deliberate — step 1 only has to land
  // anywhere on the same pipe for step 2's neighborhood (centred on step 1's own answer) to still
  // cover real cylinder surface. Ribbon-exposed (Point Cloud tab, "Centerline" section).
  const double radius = std::max(0.05, st.extractCenterlineSearchRadiusFt);
  const double r2 = radius * radius;
  const cylinderfit::FitParams fitParams{12, std::max(0.01, st.extractCenterlineMaxResidualRatio)};

  // 1. The REAL point under the cursor nearest the eye, or without one the nearest to the ray,
  // across every visible point cloud. A multi-hundred-million-
  // point scan's bounded REQ-171 preview sample is field-tested too sparse for this on its own — a
  // 188M-point scan strided to a 2M preview left the nearest PREVIEW point routinely many feet from
  // the ray even sitting squarely on a visible pipe, failing the pixel-derived hover tolerance
  // outright. So a cloud with an out-of-core cache (ADR-060) is searched at real density instead:
  // `SelectLodLeavesInCylinder` gives the leaves actually near the ray's LINE (not just one probe
  // point), the same primitive the renderer's own camera-proximity LOD pass uses, at a MUCH smaller
  // leaf cap here (this is a single-command hover query, not a whole-viewport redraw). Only a
  // cache-less cloud falls back to the thin preview sample.
  int bestCloud = -1;
  double bestD2 = 1e300;
  double bestX = 0, bestY = 0, bestZ = 0;
  bool anyCacheOpenFailed = false;
  if (ray3d::Vec3 front; pointcloudcmd::ScanPointUnder(st, ray, &front, &bestCloud)) {
    std::tie(bestX, bestY, bestZ, bestD2) = std::make_tuple(front.x, front.y, front.z, 0.0);
  } else {
    anyCacheOpenFailed = !ForEachScanPointNear(st, ray, radius, [&](int cloud, const ray3d::Vec3& p) {
      const double d = ray3d::RayPointDistance(ray, p);
      if (d * d < bestD2) {
        bestD2 = d * d;
        bestCloud = cloud;
        bestX = p.x;
        bestY = p.y;
        bestZ = p.z;
      }
    });
  }
  if (bestCloud < 0) {
    sess->hoverDiag =
        anyCacheOpenFailed ? "no visible point cloud (its out-of-core cache failed to open)"
                           : "no visible point cloud";
    return;
  }
  const double tol = CadHoverEntityPickTolWorld(st);
  const double gate = std::max(tol, radius);
  if (bestD2 > gate * gate) {
    // nothing close enough to the cursor to be "hovering a cloud" at all
    sess->hoverDiag = "nearest scan point is " + std::to_string(std::sqrt(bestD2)) +
                      " ft from the cursor ray (need <= " + std::to_string(gate) + " ft)" +
                      (anyCacheOpenFailed ? " [a cloud's out-of-core cache failed to open]"
                                          : "");
    return;
  }

  const double cx = bestX, cy = bestY, cz = bestZ;

  // 2. The fit neighborhood around that point, at the same real density when the cache is open —
  // re-read only when the hover has moved past a fraction of the radius since the last read
  // (reusing the last neighborhood otherwise), so a nearly-still cursor does not re-hit disk every
  // frame; this stays nowhere near the renderer's own much larger per-frame LOD reselect cost.
  const pointcloudcache::OpenCache* cache = GetOrOpenPointCloudCache(st, bestCloud);
  const double moveHysteresis = radius * 0.3;
  const bool reuseLast =
      cache && sess->lastQueryValid && sess->lastQueryCloudIndex == bestCloud &&
      (cx - sess->lastQueryX) * (cx - sess->lastQueryX) +
              (cy - sess->lastQueryY) * (cy - sess->lastQueryY) +
              (cz - sess->lastQueryZ) * (cz - sess->lastQueryZ) <=
          moveHysteresis * moveHysteresis;

  std::vector<double> neighborhood;
  if (reuseLast) {
    neighborhood = sess->lastNeighborhood;
  } else {
    if (cache)
      ReadExtractCenterlineNeighborhood(*cache, st.drawing.cadPointClouds[static_cast<size_t>(bestCloud)]->placement,
                                        cx, cy, cz, radius, neighborhood);
    if (neighborhood.empty()) {
      // No cache, or no cached leaves fell in range — fall back to the bounded preview sample.
      const std::vector<double>& P = st.drawing.cadPointClouds[static_cast<size_t>(bestCloud)]->pointsXyz;
      for (size_t i = 0; i + 2 < P.size(); i += 3) {
        const double dx = P[i] - cx, dy = P[i + 1] - cy, dz = P[i + 2] - cz;
        if (dx * dx + dy * dy + dz * dz <= r2) {
          neighborhood.push_back(P[i]);
          neighborhood.push_back(P[i + 1]);
          neighborhood.push_back(P[i + 2]);
        }
      }
    }
    if (cache) {
      sess->lastQueryValid = true;
      sess->lastQueryCloudIndex = bestCloud;
      sess->lastQueryX = cx;
      sess->lastQueryY = cy;
      sess->lastQueryZ = cz;
      sess->lastNeighborhood = neighborhood;
    }
  }

  // The pipe the cursor is on, whatever else is near it. Where the points are too sparse for that, one fit to all of them.
  if (const pipetrace::Piece piece = pipetrace::PieceOfPipe({cx, cy, cz}, radius, neighborhood);
      piece.ok && piece.noise <= fitParams.maxResidualToRadiusRatio * piece.radius) {
    sess->hoverValid = true;
    std::tie(sess->p0X, sess->p0Y, sess->p0Z) = std::tie(piece.from.x, piece.from.y, piece.from.z);
    std::tie(sess->p1X, sess->p1Y, sess->p1Z) = std::tie(piece.to.x, piece.to.y, piece.to.z);
    sess->radius = piece.radius;
    return;
  }

  constexpr std::size_t kSparse = 3000;
  const std::size_t n = neighborhood.size() / 3;
  const cylinderfit::FitResult fit =
      n <= kSparse ? cylinderfit::FitCylinderAxisLeastSquares(neighborhood, fitParams) : cylinderfit::FitResult{};
  if (!fit.ok) {
    sess->hoverDiag =
        n < 12 ? "only " + std::to_string(n) + " points in the neighborhood (need at least 12)"
               : std::to_string(n) + " points nearby, but they don't fit a cylinder closely enough";
    return;  // too few points, or not cylindrical enough (REQ-347: no misleading preview)
  }

  sess->hoverValid = true;
  sess->p0X = fit.p0X;
  sess->p0Y = fit.p0Y;
  sess->p0Z = fit.p0Z;
  sess->p1X = fit.p1X;
  sess->p1Y = fit.p1Y;
  sess->p1Z = fit.p1Z;
  sess->radius = fit.radius;
}

void SubmitExtractCenterlineViewportPick(AppCommandState& st, std::vector<std::string>& log) {
  const auto* sess = st.sessionAs<stepengine::ExtractCenterlineSession>();
  if (!sess || !sess->hoverValid) {
    const std::string diag = sess ? sess->hoverDiag : std::string("not hovering yet");
    log.push_back("EXTRACTCENTERLINE — no cylinder found there (" + diag +
                  "); hover a scanned pipe/pole/column and click (Esc to cancel).");
    return;
  }
  PushUndoSnapshot(st, "Extract Centerline");
  st.drawing.pushLine(CadLineRecord{sess->p0X, sess->p0Y, sess->p0Z, sess->p1X, sess->p1Y, sess->p1Z});
  st.drawing.userLineAttrs.push_back(MakeNewEntityAttrs(st));
  BumpCadGpuCache(st);
  log.push_back("EXTRACTCENTERLINE — centerline placed. The fitted pipe is " +
                FormatLinear(2.0 * sess->radius, st.displayLinearPrecision) + " across.");
}

bool ImportGltfModel(AppCommandState& st, const std::string& path, double unitScale, double insX, double insY,
                     double insZ, std::vector<std::string>& log) {
  modelimport::Options opt;
  opt.unitScale = unitScale;
  opt.insertX = insX;
  opt.insertY = insY;
  opt.insertZ = insZ;

  std::string ext = std::filesystem::u8path(path).extension().u8string();
  ext = StringUtil::toLowerAsciiCopy(ext);

  modelimport::Result r;
  if (ext == ".dwg") {
    std::string whyNot;
    if (!dwgmesh::ConversionAvailable(&whyNot)) {
      log.push_back("Cannot import a DWG model — " + whyNot);
      return false;
    }
    log.push_back("Converting the DWG's 3D solids via " + FindDwgConverter().displayName +
                  " — this can take a few minutes on a large model.");
    const dwgmesh::ConvertResult cr = dwgmesh::ConvertDwgToMesh(path, opt);
    if (!cr.ok) {
      log.push_back("Model import failed — " + cr.error);
      return false;
    }
    r = cr.model;
  } else if (ext == ".stl") {
    r = stl::ImportStlFile(path, opt);
  } else {
    r = gltf::ImportGltfFile(path, opt);
  }

  if (!r.ok) {
    log.push_back("Model import failed — " + r.error);
    return false;
  }

  auto mesh = std::make_shared<CadMesh>();
  mesh->vertsXyz = r.vertsXyz;
  mesh->normalsXyz = r.normalsXyz;
  mesh->indices = r.indices;
  mesh->sourceName = std::filesystem::u8path(path).filename().u8string();
  mesh->parts.reserve(r.parts.size());
  for (const modelimport::Part& p : r.parts) {
    CadMeshPart cp;
    cp.name = p.name;
    cp.indexBegin = p.indexBegin;
    cp.indexCount = p.indexCount;
    cp.r = p.r;
    cp.g = p.g;
    cp.b = p.b;
    mesh->parts.push_back(std::move(cp));
  }

  PushUndoSnapshot(st, "Import model");
  st.drawing.cadMeshes.push_back(std::move(mesh));
  st.drawing.cadMeshAttrs.push_back(MakeNewEntityAttrs(st));
  BumpCadGpuCache(st);

  char msg[320];
  std::snprintf(msg, sizeof(msg), "Imported %s — %d triangles, %d parts, scale %.6g.",
                st.drawing.cadMeshes.back()->sourceName.c_str(), r.triangleCount(),
                static_cast<int>(r.parts.size()), unitScale);
  log.push_back(msg);
  if (!r.skipped.empty()) {
    std::string s = "Not imported (geometry only): ";
    for (size_t i = 0; i < r.skipped.size(); ++i)
      s += (i ? ", " : "") + r.skipped[i];
    log.push_back(s + ".");
  }
  return true;
}

bool StartPointCloudImportAsync(AppCommandState& st, const std::string& path,
                                std::vector<std::string>& log) {
  if (st.pointCloudImportAsync && !st.pointCloudImportAsync->done.load(std::memory_order_acquire)) {
    log.push_back("POINTCLOUDATTACH — an import is already in progress; wait for it to finish.");
    return false;
  }
  st.pointCloudImportAsync.reset();

  auto job = std::make_unique<AppCommandState::PointCloudImportAsync>();
  job->sourcePath = path;
  job->cachePath = path + ".gscloud";
  using Format = AppCommandState::PointCloudImportAsync::SourceFormat;
  const std::string ext =
      StringUtil::toLowerAsciiCopy(std::filesystem::path(path).extension().string());
  job->format = (ext == ".pts") ? Format::Pts
              : (ext == ".ptx") ? Format::Ptx
              : (ext == ".las") ? Format::Las
              : (ext == ".laz") ? Format::Laz
                                 : Format::E57;
  job->totalPointsEstimate = (job->format == Format::Pts)
                                 ? pointcloud_pts::QuickPointCountEstimate(path)
                             : (job->format == Format::Ptx)
                                 ? pointcloud_ptx::QuickPointCountEstimate(path)
                             : (job->format == Format::Las)
                                 ? pointcloud_las::QuickPointCountEstimate(path)
                             : (job->format == Format::Laz)
                                 ? pointcloud_laz::QuickPointCountEstimate(path)
                                 : pointcloud_e57::QuickPointCountEstimate(path);
  job->startTime = std::chrono::steady_clock::now();

  AppCommandState::PointCloudImportAsync* jobPtr = job.get();
  job->thread = std::thread(RunPointCloudImportWorker, jobPtr);
  st.pointCloudImportAsync = std::move(job);

  log.push_back("POINTCLOUDATTACH — importing " +
                std::filesystem::u8path(path).filename().u8string() + "...");
  return true;
}

bool ExportPointCloudsToFile(AppCommandState& st, PointCloudExportFormat format,
                             const std::string& pathUtf8, std::vector<std::string>& log) {
  const std::string name = PointCloudExportCommandName(format);
  if (st.drawing.cadPointClouds.empty()) {
    log.push_back(name + " — the drawing has no point clouds.");
    return false;
  }

  const std::set<int> resolved = ResolvePointCloudsForExport(st);
  const pointcloud::PointSet points = CollectPointCloudsForExport(st, resolved);
  const auto& [xyz, colors, intensity, classes, deviations] = points;

  if (xyz.empty()) {
    log.push_back(name + " — the selected point cloud(s) have no points to export.");
    return false;
  }

  std::string error;
  bool ok = false;
  switch (format) {
    case PointCloudExportFormat::Pts: {
      const auto wr = pointcloud_pts::WritePtsFile(pathUtf8, xyz, colors, intensity);
      ok = wr.ok; error = wr.errorMessage; break;
    }
    case PointCloudExportFormat::Ptx: {
      const auto wr = pointcloud_ptx::WritePtxFile(pathUtf8, xyz, colors, intensity);
      ok = wr.ok; error = wr.errorMessage; break;
    }
    case PointCloudExportFormat::Las: {
      const auto wr = pointcloud_las::WriteLasFile(pathUtf8, xyz, colors, intensity, classes);
      ok = wr.ok; error = wr.errorMessage; break;
    }
    case PointCloudExportFormat::Laz: {
      const auto wr = pointcloud_laz::WriteLazFile(pathUtf8, xyz, colors, intensity, classes);
      ok = wr.ok; error = wr.errorMessage; break;
    }
  }
  if (!ok) {
    log.push_back(name + " — " + error);
    return false;
  }
  char msg[384];
  std::snprintf(msg, sizeof(msg), " — wrote %lld point(s) from %zu cloud(s) to %s.",
                static_cast<long long>(points.count()), resolved.size(),
                std::filesystem::u8path(pathUtf8).filename().u8string().c_str());
  log.push_back(name + msg);
  const bool isLas = format == PointCloudExportFormat::Las || format == PointCloudExportFormat::Laz;
  if (const auto lost = std::count_if(classes.begin(), classes.end(), [](std::uint8_t c) { return c > pointcloud::kMaxLasClass; });
      isLas && lost > 0)
    log.push_back(name + " - " + std::to_string(lost) +
                  " point(s) have a class above 31, which this kind of file cannot hold; they were written as 1, "
                  "Unclassified.");
  return true;
}

void ExportSelectedPointClouds(AppCommandState& st, PointCloudExportFormat format,
                               std::vector<std::string>& log) {
  const std::string name = PointCloudExportCommandName(format);
  if (st.drawing.cadPointClouds.empty()) {
    log.push_back(name + " — the drawing has no point clouds.");
    return;
  }
  const PointCloudExportPlan plan = PlanPointCloudExport(st, format);
  if (plan.pointCount <= 0) {
    log.push_back(name + " — the selected point cloud(s) have no points to export.");
    return;
  }
  const std::string& defaultName = plan.defaultFileName;
  char buf[1024]{};
  const bool picked = format == PointCloudExportFormat::Pts ? BrowseSaveFilePtsUtf8(buf, sizeof(buf), defaultName.c_str())
                    : format == PointCloudExportFormat::Ptx ? BrowseSaveFilePtxUtf8(buf, sizeof(buf), defaultName.c_str())
                    : format == PointCloudExportFormat::Las ? BrowseSaveFileLasUtf8(buf, sizeof(buf), defaultName.c_str())
                                                            : BrowseSaveFileLazUtf8(buf, sizeof(buf), defaultName.c_str());
  if (!picked) {
    log.push_back(name + " — cancelled.");
    return;
  }
  ExportPointCloudsToFile(st, format, buf, log);
}

#include "pointcloud/CadPointCloudCompare.hpp"

#include "CadCommandsInternal.hpp"
#include "pointcloud/CadPointCloudTargets.hpp"
#include "pointcloud/CadScanChecks.hpp"
#include "pointcloud/CadScanShapes.hpp"
#include "GoSurvey/PointCloud/ParallelFor.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>
#include <GoSurvey/Geometry/TriangleTree.hpp>
#include <GoSurvey/Terrain/surfacequery.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <optional>
#include <random>
#include <sstream>
#include <thread>

using namespace pointcloudcmd;
using namespace scanchecks;
using pointcloud::Deviation;
using ray3d::Vec3;
using scanshape::Text;

namespace {

constexpr const char* kCompareVerb = "POINTCLOUDCOMPARE";
using CompareRun = AppCommandState::PointCloudCompareAsync;
/// How far a place of the drawing is from what the scan is compared with; nothing when that is not near enough.
using Measure = std::function<std::optional<double>(const Vec3& at)>;

/// A file of its own in the temporary folder. What a run left there when the program was stopped is cleared away.
std::string NewDeviationPath() {
  namespace fs = std::filesystem;
  constexpr const char* kPrefix = "gosurvey-compare-";
  std::error_code ec;
  const fs::path folder = fs::temp_directory_path(ec);
  const auto old = fs::file_time_type::clock::now() - std::chrono::hours(72);
  for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code each;
    if (it->path().filename().u8string().rfind(kPrefix, 0) == 0 && it->last_write_time(each) < old && !each)
      fs::remove(it->path(), each);
  }
  std::random_device random;
  char name[48];
  std::snprintf(name, sizeof(name), "%s%08x%08x.tmp", kPrefix, random(), random());
  return (folder / name).u8string();
}

Measure SurfaceMeasure(const std::shared_ptr<const CadTin>& tin, double farthest) {
  auto query = std::make_shared<const TinSurfaceQuery>(tin->vertsXyz, tin->indices);
  return [tin, query, farthest](const Vec3& at) -> std::optional<double> {
    double z = 0.0;
    if (!query->elevationAt(at.x, at.y, &z) || std::fabs(at.z - z) > farthest)
      return std::nullopt;
    return at.z - z;
  };
}

/// Empty with the error set when something of the design cannot be measured to: what is near it would be far off the rest.
Measure DesignMeasure(const ScanDesign& design, double farthest, std::string* error) {
  std::vector<double> verts;
  std::vector<std::uint32_t> indices;
  for (const ScanDesignObject& object : design.objects)
    if (!AddDesignTriangles(object, design.chord, &verts, &indices)) {
      *error = "the shape of " + object.name + " could not be worked out. Select the other objects, and compare with those.";
      return {};
    }
  auto tree = std::make_shared<const geometry::TriangleTree>(verts, indices);
  return [tree, farthest](const Vec3& at) -> std::optional<double> {
    const auto nearest = tree->nearest(at, farthest);
    return nearest ? std::optional<double>(nearest->distance) : std::nullopt;
  };
}

/// The number of a preview point, by where it is in the drawing.
std::uint64_t PlaceNumber(const CadPointCloud& pc, std::size_t point) {
  const double* p = &pc.pointsXyz[point * 3];
  return pointcloud::PointPriority(p[0], p[1], p[2]);
}

/// Measures the points of one cloud into its deviation file, and its preview. Runs on the worker.
bool CompareCloud(CompareRun* run, const std::shared_ptr<const CadPointCloud>& pc, const pointcloudcache::OpenCache& cache,
                  const Measure& measure, pointcloud::DeviationSummary& summary, ScanDeviations* deviations) {
  const pointcloud::ScanView view = pc->view ? *pc->view : pointcloud::ScanView{};
  const auto file = std::make_shared<const pointcloudcache::DeviationFile>(NewDeviationPath());
  std::vector<std::optional<double>> off;
  const bool wrote = pointcloudcache::WriteDeviationFile(cache, *file, view, [&](pointcloud::PointSet* leaf) {
    off.assign(leaf->count(), std::nullopt);
    std::vector<unsigned char> shown(leaf->count());
    std::vector<Vec3> at(leaf->count());
    ParallelFor(leaf->count(), 512, [&](std::size_t i) {
      const double* p = &leaf->xyz[i * 3];
      shown[i] = view.shows(p[0], p[1], p[2], ClassAt(*leaf, i)) ? 1 : 0;
      if (!shown[i])
        return;
      double q[3];
      pc->placement.toDrawing(p[0], p[1], p[2], q);
      at[i] = {q[0], q[1], q[2]};
      off[i] = measure(at[i]);
    });
    for (std::size_t i = 0; i < leaf->count(); ++i) {
      if (off[i]) {
        leaf->deviations[i] = pointcloud::ToDeviation(*off[i], summary.farthest());
        summary.add(*off[i], at[i]);
      } else if (shown[i]) {
        summary.addNotCompared();
      }
    }
    run->pointsRead.fetch_add(static_cast<std::int64_t>(leaf->count()), std::memory_order_relaxed);
    return !run->stopped();
  }, &run->error);
  if (!wrote)
    return false;
  auto preview = std::make_shared<std::vector<Deviation>>(pc->pointsXyz.size() / 3, pointcloud::kNotCompared);
  ParallelFor(preview->size(), 512, [&](std::size_t i) {
    if (const std::optional<double> d = measure(scanshape::PointAt(pc->pointsXyz, i)))
      (*preview)[i] = pointcloud::ToDeviation(*d, summary.farthest());
  });
  auto byPlace = std::make_shared<std::vector<std::pair<std::uint64_t, Deviation>>>(preview->size());
  ParallelFor(preview->size(), 4096, [&](std::size_t i) { (*byPlace)[i] = {PlaceNumber(*pc, i), (*preview)[i]}; });
  std::sort(byPlace->begin(), byPlace->end());
  deviations->clouds.push_back({pc, file, std::move(preview), std::move(byPlace)});
  return true;
}

void CompareScans(CompareRun* run, ScanComparison& c) {
  const Measure measure =
      c.surface ? SurfaceMeasure(c.surface, c.summary.farthest()) : DesignMeasure(c.design, c.summary.farthest(), &run->error);
  if (!measure)
    return;
  const std::vector<OpenScan> scans = OpenEveryPoint(run);
  auto deviations = std::make_shared<ScanDeviations>();
  deviations->farthest = c.summary.farthest();
  for (const OpenScan& scan : scans)
    if (!CompareCloud(run, scan.cloud, scan.cache, measure, c.summary, deviations.get()))
      return;
  if (run->error.empty() && c.summary.compared() == 0)
    run->error = "no scan point is within " + FormatLinear(c.summary.farthest(), run->precision) + " of " + c.against() +
                 ". Try a larger distance.";
  c.deviations = std::move(deviations);
}

/// The deviations of the preview of \p now, a cloud with the same scan in the same place as \p was: by where its points are.
std::shared_ptr<const std::vector<Deviation>> PreviewDeviations(const ScanDeviations::Cloud& was, const CadPointCloud& now) {
  auto preview = std::make_shared<std::vector<Deviation>>(now.pointsXyz.size() / 3, pointcloud::kNotCompared);
  ParallelFor(preview->size(), 4096, [&](std::size_t i) {
    const std::uint64_t place = PlaceNumber(now, i);
    const auto at = std::lower_bound(was.byPlace->begin(), was.byPlace->end(), place,
                                     [](const auto& entry, std::uint64_t wanted) { return entry.first < wanted; });
    if (at != was.byPlace->end() && at->first == place)
      (*preview)[i] = at->second;
  });
  return preview;
}

/// Keeps the colors on the clouds of the drawing after a clip, a class or an undo gave them another payload.
void FollowClouds(AppCommandState& st, const ScanDeviations& compared) {
  std::shared_ptr<const ScanDeviations>& shown = st.pointCloudDisplay.deviations;
  std::vector<std::pair<const ScanDeviations::Cloud*, std::shared_ptr<const CadPointCloud>>> now;
  for (const auto& was : compared.clouds) {
    std::shared_ptr<const CadPointCloud> best;  // a scan can be in one place twice, clipped in two ways
    for (const auto& pc : st.drawing.cadPointClouds)
      if (pc == was.cloud)
        best = pc;
      else if (!best && pc && pc->cloudCachePath == was.cloud->cloudCachePath && pc->placement == was.cloud->placement &&
               std::none_of(compared.clouds.begin(), compared.clouds.end(), [&](const auto& c) { return c.cloud == pc; }) &&
               std::none_of(now.begin(), now.end(), [&](const auto& n) { return n.second == pc; }))
        best = pc;
    if (best)
      now.emplace_back(&was, best);
  }
  const bool same = shown && shown->clouds.size() == now.size() &&
                    std::all_of(now.begin(), now.end(), [&](const auto& n) { return shown->of(n.second) != nullptr; });
  if (!same) {
    auto next = std::make_shared<ScanDeviations>();
    next->farthest = compared.farthest;
    for (const auto& [was, pc] : now) {
      if (const ScanDeviations::Cloud* kept = shown ? shown->of(pc) : nullptr)
        next->clouds.push_back(*kept);
      else
        next->clouds.push_back({pc, was->file, pc == was->cloud ? was->preview : PreviewDeviations(*was, *pc), was->byPlace});
    }
    shown = std::move(next);
  }
}

bool SurfaceUnchanged(const AppCommandState& st, const ScanComparison& c) {
  if (!c.surface)
    return true;
  const int index = FindSurfaceIndexById(st, c.surfaceId);
  return index >= 0 && st.drawing.cadSurfaces[static_cast<std::size_t>(index)].tin == c.surface;
}

/// The surface that is selected, or else the only visible one; -1 for none, -2 for several.
int SurfaceMeant(const AppCommandState& st) {
  std::vector<int> meant;
  for (const SelectedEntity& e : st.selection)
    if (e.type == SelectedEntity::Type::Surface)
      meant.push_back(e.index);
  if (meant.empty())
    for (std::size_t i = 0; i < st.drawing.cadSurfaces.size(); ++i)
      if (SurfaceVisible(st, i))
        meant.push_back(static_cast<int>(i));
  return meant.empty() ? -1 : meant.size() > 1 ? -2 : meant.front();
}

struct CompareRequest {
  enum class Target : unsigned char { NotSaid, Surface, Objects };
  Target target = Target::NotSaid;
  std::string surface;
  double tolerance = 0.0, within = 0.0;  ///< 0 when not given
};

bool ParseCompare(const std::string& args, CompareRequest* request) {
  if (StringUtil::trimCopy(args).empty())
    return true;
  for (const std::string& field : StringUtil::splitCommaFields(args)) {
    const std::string text = StringUtil::trimCopy(field);
    const std::size_t space = text.find(' ');
    const std::string word = StringUtil::toLowerAsciiCopy(text.substr(0, space));
    const std::string rest = space == std::string::npos ? std::string() : StringUtil::trimCopy(text.substr(space));
    double value = 0.0;
    if (word == "surface" && request->target == CompareRequest::Target::NotSaid) {
      request->target = CompareRequest::Target::Surface;
      request->surface = rest;
    } else if (word == "objects" && rest.empty() && request->target == CompareRequest::Target::NotSaid) {
      request->target = CompareRequest::Target::Objects;
    } else if ((word == "tolerance" || word == "within") && ParseFiniteNumber(rest, &value) && value > 0.0) {
      (word == "within" ? request->within : request->tolerance) = value;
    } else {
      return false;
    }
  }
  return true;
}

/// Sets what the scan is compared with. Logs why when that cannot be told.
bool SetTarget(AppCommandState& st, const CompareRequest& request, ScanComparison* c, std::vector<std::string>& log) {
  using Target = CompareRequest::Target;
  const auto refuse = [&](const std::string& why) {
    log.push_back(std::string(kCompareVerb) + " - " + why);
    return false;
  };
  Target target = request.target;
  int surface = request.surface.empty() ? SurfaceMeant(st) : FindSurfaceIndex(st, request.surface);
  if (target != Target::Surface)
    c->design = ScanDesignShown(st);
  if (target == Target::NotSaid) {
    const bool surfaceSelected = std::any_of(st.selection.begin(), st.selection.end(),
                                             [](const SelectedEntity& e) { return e.type == SelectedEntity::Type::Surface; });
    if (!surfaceSelected && surface != -1 && !c->design.objects.empty())
      return refuse("say what to compare the scan with: SURFACE <name>, or OBJECTS for the solids and pipes.");
    target = c->design.objects.empty() || surfaceSelected ? Target::Surface : Target::Objects;
  }
  if (target == Target::Objects)
    return !c->design.objects.empty() || refuse("there is no visible solid, pipe, block with solids or mesh to compare with.");
  c->design = {};
  if (surface == -2)
    return refuse("there are several surfaces; select one, or give its name.");
  if (surface < 0)
    return refuse(!request.surface.empty() ? "there is no surface named \"" + request.surface + "\"."
                  : request.target == Target::Surface ? "there is no visible surface to compare with."
                                                      : "there is no surface, solid or pipe to compare with.");
  const CadSurface& s = st.drawing.cadSurfaces[static_cast<std::size_t>(surface)];
  if (!s.tin || s.tin->indices.empty())
    return refuse("surface \"" + s.name + "\" has no triangles; build it first.");
  c->surfaceId = st.drawing.cadSurfaceAttrs[static_cast<std::size_t>(surface)].id;
  c->surfaceName = s.name;
  c->surface = s.tin;
  return true;
}

void ShowWorst(AppCommandState& st, bool highest, std::vector<std::string>& log) {
  if (!st.pointCloudComparison) {
    log.push_back(std::string(kCompareVerb) + " - compare a scan first.");
    return;
  }
  const ScanComparison& c = *st.pointCloudComparison;
  const std::optional<pointcloud::DeviationSummary::Worst>& worst = highest ? c.summary.highest() : c.summary.lowest();
  if (!worst) {
    log.push_back(std::string(kCompareVerb) + " - no scan point is " + (highest ? c.overWord() : c.underWord()) + ".");
    return;
  }
  MarkPlace(st, worst->at, worst->at, std::fabs(worst->distance), log);
  log.push_back(std::string(kCompareVerb) + " - " + FormatLinear(std::fabs(worst->distance), st.displayLinearPrecision) + " " +
                (highest ? c.overWord() : c.underWord()) + ", at " + ScanPlaceText(st, worst->at) + ".");
}

void EndComparison(AppCommandState& st) {
  st.pointCloudComparison.reset();
  st.pointCloudDisplay.deviations.reset();
  if (st.pointCloudDisplay.colorScheme == PointCloudColorScheme::Comparison)
    st.pointCloudDisplay.colorScheme = st.pointCloudColorsBeforeComparison;
}

std::string Percent(std::int64_t part, std::int64_t whole) {
  return Text("%.1f percent", whole > 0 ? 100.0 * static_cast<double>(part) / static_cast<double>(whole) : 0.0);
}

/// How many points are below, within and above the tolerance.
std::array<std::int64_t, 3> Split(const ScanComparison& c, double tolerance) {
  std::array<std::int64_t, 3> in{};
  const auto bands = c.summary.inBands(tolerance);
  for (std::size_t i = 0; i < bands.size(); ++i)
    in[i < bands.size() / 2 ? 0 : i > bands.size() / 2 ? 2 : 1] += bands[i];
  return in;
}

/// Colors the scans by \p c.
void ShowComparison(AppCommandState& st, const std::shared_ptr<ScanComparison>& c) {
  if (st.pointCloudDisplay.colorScheme != PointCloudColorScheme::Comparison)
    st.pointCloudColorsBeforeComparison = st.pointCloudDisplay.colorScheme;
  st.pointCloudDisplay.colorScheme = PointCloudColorScheme::Comparison;
  st.pointCloudDisplay.deviationTolerance = PointCloudCompareTolerance(st);
  st.pointCloudDisplay.deviations = c->deviations;
  st.pointCloudComparison = c;
}

void TakeComparison(AppCommandState& st, const std::shared_ptr<ScanComparison>& c, std::vector<std::string>& log) {
  ShowComparison(st, c);
  const double tolerance = PointCloudCompareTolerance(st);
  log.push_back(std::string(kCompareVerb) + " - " + Percent(Split(*c, tolerance)[1], c->summary.compared()) + " of " +
                std::to_string(c->summary.compared()) + " points are within " + FormatLinear(tolerance, st.displayLinearPrecision) +
                " of " + c->against() + ". The scan is colored by how far off it is.");
}

}  // namespace

namespace scanchecks {

std::vector<OpenScan> OpenEveryPoint(CompareRun* run) {
  std::vector<OpenScan> scans;
  for (const auto& pc : run->check->clouds) {
    // Classes as the drawing has them, with nothing hidden.
    auto classesOnly = std::make_shared<pointcloud::ScanView>();
    if (pc->view) {
      classesOnly->classEdits = pc->view->classEdits;
      classesOnly->classLayer = pc->view->classLayer;
      classesOnly->layerEdits = pc->view->layerEdits;
    }
    CadPointCloud whole;
    whole.cloudCachePath = pc->cloudCachePath;
    whole.view = std::move(classesOnly);
    OpenScan scan{pc, {}};
    if (!OpenShown(whole, &scan.cache, &run->error))
      return {};
    std::int64_t points = 0;
    for (const pointcloud::Node& node : scan.cache.octree.nodes)
      if (node.isLeaf() && !(pc->view && pc->view->hides(node.bounds)))
        points += node.pointCount;
    run->pointsToRead.fetch_add(points, std::memory_order_relaxed);
    scans.push_back(std::move(scan));
  }
  return scans;
}

bool StartCheck(AppCommandState& st, const char* verb, std::shared_ptr<ScanCheck> check, std::function<void(CompareRun*)> work,
                std::function<void(AppCommandState&, std::vector<std::string>&)> take, std::vector<std::string>& log) {
  for (const auto& pc : PointCloudsWorkedOn(st)) {
    if (pc->hasOutOfCoreCache())
      check->clouds.push_back(pc);
    else
      log.push_back(std::string(verb) + " - a cloud without its .gscloud cache was left out; attach the scan again.");
  }
  if (check->clouds.empty()) {
    log.push_back(std::string(verb) + " - there is no visible point cloud in this drawing.");
    return false;
  }
  check->everyCloud = std::none_of(st.selection.begin(), st.selection.end(),
                                   [](const SelectedEntity& e) { return e.type == SelectedEntity::Type::PointCloud; });
  auto run = std::make_unique<CompareRun>();
  run->verb = verb;
  run->check = std::move(check);
  run->take = std::move(take);
  run->precision = st.displayLinearPrecision;
  run->thread = std::thread([job = run.get(), work = std::move(work)] {
    try {
      work(job);
    } catch (const std::exception&) {  // out of memory
      job->error = "there is not enough memory for that much of the scan. Clip it first.";
    }
    job->done.store(true, std::memory_order_release);
  });
  st.pointCloudCompareAsync = std::move(run);
  return true;
}

bool CheckedStill(AppCommandState& st, const ScanCheck& check) {
  if (!StillShown(st, check.clouds) || !ScanDesignUnchanged(st, check.design))
    return false;
  for (std::size_t i = 0; check.everyCloud && i < st.drawing.cadPointClouds.size(); ++i) {
    const auto& pc = st.drawing.cadPointClouds[i];
    if (pc && pc->hasOutOfCoreCache() && PointCloudVisible(st, i) &&
        std::none_of(check.clouds.begin(), check.clouds.end(), [&](const auto& was) {
          return was->cloudCachePath == pc->cloudCachePath && was->view == pc->view && was->placement == pc->placement;
        }))
      return false;
  }
  return true;
}

void MarkPlace(AppCommandState& st, const Vec3& from, const Vec3& to, double size, std::vector<std::string>& log) {
  const Vec3 middle = ray3d::Scale(ray3d::Add(from, to), 0.5);
  const double height = std::max(20.0 * size, 8.0 / FeetPerUnit(st));
  (void)ApplyZoomCenter(st, middle, height, false, true, log);
  st.pointCloudMark = {from.x, from.y, from.z, to.x, to.y, to.z};
  const double arm = height / 16.0;
  for (const Vec3& way : {Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}})
    for (const double side : {-1.0, 1.0}) {
      // Open in the middle, so it does not hide what it marks.
      const Vec3 a = ray3d::Add(middle, ray3d::Scale(way, side * (0.5 * size + 0.4 * arm)));
      const Vec3 b = ray3d::Add(middle, ray3d::Scale(way, side * (0.5 * size + 1.4 * arm)));
      st.pointCloudMark.insert(st.pointCloudMark.end(), {a.x, a.y, a.z, b.x, b.y, b.z});
    }
}

double UsedOr(const AppCommandState& st, double usedFeet, double defaultFeet) {
  return usedFeet > 0.0 ? usedFeet / FeetPerUnit(st) : RoundLengthFromFeet(st, defaultFeet);
}

}  // namespace scanchecks

double PointCloudCompareTolerance(const AppCommandState& st) { return UsedOr(st, st.pointCloudCompareToleranceFeet, 0.1); }
double PointCloudCompareWithin(const AppCommandState& st) { return UsedOr(st, st.pointCloudCompareWithinFeet, 2.0); }

std::string ScanPlaceText(const AppCommandState& st, const Vec3& at) {
  const auto text = [&](double v) { return FormatLinear(v, st.displayLinearPrecision); };
  return text(at.x + st.drawing.worldDocumentOriginX) + ", " + text(at.y + st.drawing.worldDocumentOriginY) + ", " + text(at.z);
}

std::vector<std::pair<std::string, std::string>> ScanComparisonReport(const AppCommandState& st, const ScanComparison& c) {
  const auto length = [&](double v) { return FormatLinear(v, st.displayLinearPrecision); };
  const auto side = [&](double v) { return length(std::fabs(v)) + " " + (v < 0.0 ? c.underWord() : c.overWord()); };
  const auto worst = [&](const std::optional<pointcloud::DeviationSummary::Worst>& w) {
    return w ? side(w->distance) + ", at " + ScanPlaceText(st, w->at) : std::string("none");
  };
  const pointcloud::DeviationSummary& s = c.summary;
  const double tolerance = PointCloudCompareTolerance(st);
  const std::array<std::int64_t, 3> split = Split(c, tolerance);
  const auto part = [&](std::int64_t n) { return Percent(n, s.compared()) + " (" + std::to_string(n) + " points)"; };
  return {{"Compared with", c.against()},
          {"Points compared", std::to_string(s.compared())},
          {"Not compared", std::to_string(s.notCompared()) + " points, farther than " + length(s.farthest()) +
                               (c.surface ? " from the surface or off its edge" : " from the objects")},
          {"Within " + length(tolerance), part(split[1])},
          {std::string("More ") + c.overWord(), part(split[2])},
          {std::string("More ") + c.underWord(), part(split[0])},
          {"Average", side(s.average())},
          {"Average off", length(s.averageOff())},
          {"Root mean square", length(s.rootMeanSquare())},
          {"95 percent within", length(s.within(0.95))},
          {std::string("Farthest ") + c.overWord(), worst(s.highest())},
          {std::string("Farthest ") + c.underWord(), worst(s.lowest())}};
}

void EndPointCloudCompare(AppCommandState& st) {
  EndComparison(st);
  st.pointCloudClashes.reset();
  st.pointCloudMark.clear();
}

void ResumePointCloudCompare(AppCommandState& st, std::shared_ptr<ScanComparison> comparison, std::shared_ptr<ScanClashes> clashes) {
  EndPointCloudCompare(st);
  if (comparison)
    ShowComparison(st, comparison);
  st.pointCloudClashes = std::move(clashes);
  st.pointCloudChecksRevision.reset();
}

void TickPointCloudCompare(AppCommandState& st, std::vector<std::string>& log) {
  if (st.pointCloudCompareAsync && st.pointCloudCompareAsync->done.load(std::memory_order_acquire)) {
    const std::unique_ptr<CompareRun> run = std::move(st.pointCloudCompareAsync);
    run->thread.join();
    if (run->stopped()) {
      log.push_back(std::string(run->verb) + " - cancelled.");
    } else if (!run->error.empty()) {
      log.push_back(std::string(run->verb) + " - " + run->error);
    } else {
      st.pointCloudMark.clear();
      run->take(st, log);
      st.pointCloudChecksRevision.reset();
    }
  }
  const bool drawingChanged = st.pointCloudChecksRevision != st.cadGpuRevision;
  st.pointCloudChecksRevision = st.cadGpuRevision;
  if (const auto& c = st.pointCloudComparison) {
    FollowClouds(st, *c->deviations);
    if (drawingChanged)
      c->changed = !SurfaceUnchanged(st, *c) || !CheckedStill(st, *c);
  }
  if (const auto& c = st.pointCloudClashes; c && drawingChanged)
    c->changed = !CheckedStill(st, *c);
}

void RunPointCloudCompare(AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
  const std::string word = StringUtil::toLowerAsciiCopy(StringUtil::trimCopy(args));
  if (word == "off") {
    log.push_back(std::string(kCompareVerb) + (st.pointCloudComparison ? " - the comparison is off." : " - there is no comparison."));
    EndComparison(st);
    st.pointCloudMark.clear();
    return;
  }
  if (word == "highest" || word == "lowest") {
    ShowWorst(st, word == "highest", log);
    return;
  }
  CompareRequest request;
  if (!ParseCompare(args, &request)) {
    log.push_back(std::string(kCompareVerb) + " - use " + kCompareVerb +
                  " [SURFACE <name>|OBJECTS][, TOLERANCE <distance>][, WITHIN <farthest distance>], or HIGHEST, LOWEST or OFF.");
    return;
  }
  const double tolerance = request.tolerance > 0.0 ? request.tolerance : PointCloudCompareTolerance(st);
  const double within = request.within > 0.0 ? request.within : PointCloudCompareWithin(st);
  const bool newColorsOnly = st.pointCloudComparison && request.tolerance > 0.0 && !(request.within > 0.0) &&
                             request.target == CompareRequest::Target::NotSaid;
  if (!newColorsOnly && !(within > tolerance)) {
    log.push_back(std::string(kCompareVerb) + " - the farthest distance has to be more than the tolerance.");
    return;
  }
  if (newColorsOnly) {
    st.pointCloudCompareToleranceFeet = tolerance * FeetPerUnit(st);
    st.pointCloudDisplay.deviationTolerance = tolerance;
    log.push_back(std::string(kCompareVerb) + " - " +
                  Percent(Split(*st.pointCloudComparison, tolerance)[1], st.pointCloudComparison->summary.compared()) +
                  " of the points are within " + FormatLinear(tolerance, st.displayLinearPrecision) + ".");
    return;
  }
  if (!NoScanJobRunning(st, kCompareVerb, log))
    return;
  const auto c = std::make_shared<ScanComparison>();
  c->working = "Comparing the Scan";
  c->summary = pointcloud::DeviationSummary(within);
  if (!SetTarget(st, request, c.get(), log))
    return;
  const std::string against = c->against();
  if (!StartCheck(st, kCompareVerb, c, [c](CompareRun* run) { CompareScans(run, *c); },
                  [c](AppCommandState& now, std::vector<std::string>& to) { TakeComparison(now, c, to); }, log))
    return;
  if (request.tolerance > 0.0)
    st.pointCloudCompareToleranceFeet = tolerance * FeetPerUnit(st);
  if (request.within > 0.0)
    st.pointCloudCompareWithinFeet = within * FeetPerUnit(st);
  log.push_back(std::string(kCompareVerb) + " - comparing the scan with " + against + "...");
}

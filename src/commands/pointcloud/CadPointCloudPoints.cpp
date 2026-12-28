#include "pointcloud/CadPointCloudPoints.hpp"

#include "CadCommandsInternal.hpp"
#include "SurveyPointActions.hpp"
#include "alignment/CadAlignmentCommands.hpp"  // ActiveProjectPointsReadOnly
#include "engine/StepEngine.hpp"
#include "pointcloud/CadPointCloudTargets.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <sstream>
#include <thread>
#include <utility>

using namespace pointcloudcmd;

namespace {

using GridRun = AppCommandState::PointCloudGridAsync;

/// The most points one grid makes. Each has a label, and a drawing with many more is of no use to anyone.
constexpr std::size_t kMaxGridPoints = 20'000;
/// The most crossings looked at, over open ground and all.
constexpr double kMaxGridCrossings = 4'000'000.0;

/// Finds the scan point nearest each crossing of the grid, no more than half a spacing from it. Runs on the worker.
void ReadGrid(GridRun* run) {
  const PlanExtent extent = ShownPlanExtent(run->clouds);
  // Crossings are numbered from the world's whole spacings.
  const double s = run->spacing;
  const double firstCol = std::floor((extent.minX + run->originX) / s), firstRow = std::floor((extent.minY + run->originY) / s);
  const double cols = std::ceil((extent.maxX + run->originX) / s) - firstCol + 1.0;
  const double rows = std::ceil((extent.maxY + run->originY) / s) - firstRow + 1.0;
  if (!(cols * rows <= kMaxGridCrossings)) {
    run->error = "that spacing is too small for a scan of this size; use a larger one.";
    return;
  }
  struct Nearest {
    double x = 0.0, y = 0.0, z = 0.0;
    double away = std::numeric_limits<double>::infinity();
  };
  std::vector<Nearest> grid(static_cast<std::size_t>(cols * rows));
  for (const auto& pc : run->clouds) {
    pointcloudcache::OpenCache cache;
    if (!OpenShown(*pc, &cache, &run->error))
      return;
    const bool read = ReadScan(cache, run, &run->error, [&](const pointcloud::PointSet& leaf) {
      for (std::size_t i = 0; i < leaf.count(); ++i) {
        if (run->groundOnly && ClassAt(leaf, i) != pointcloud::kClassGround)
          continue;
        double at[3];
        pc->placement.toDrawing(leaf.xyz[i * 3], leaf.xyz[i * 3 + 1], leaf.xyz[i * 3 + 2], at);
        const double u = (at[0] + run->originX) / s - firstCol, v = (at[1] + run->originY) / s - firstRow;
        const double col = std::floor(u + 0.5), row = std::floor(v + 0.5);
        if (col < 0.0 || row < 0.0 || col >= cols || row >= rows)
          continue;
        const double away = std::hypot(u - col, v - row) * s;
        Nearest& nearest = grid[static_cast<std::size_t>(row * cols + col)];
        if (away <= 0.5 * s && away < nearest.away)
          nearest = {at[0], at[1], at[2], away};
      }
      return true;
    });
    if (!read)
      return;
  }
  double sum = 0.0;
  for (const Nearest& n : grid)
    if (std::isfinite(n.away)) {
      run->points.insert(run->points.end(), {n.x, n.y, n.z});
      sum += n.away;
      run->worstOff = std::max(run->worstOff, n.away);
    }
  const std::size_t count = run->points.size() / 3;
  if (count == 0)
    run->error = run->groundOnly ? "the scan shows no ground points. Find the ground first, or use all points."
                                 : "no scan point is near a crossing of the grid.";
  else if (count > kMaxGridPoints)
    run->error = "that would be " + std::to_string(count) + " points; the most is " + std::to_string(kMaxGridPoints) +
                 ". Use a larger spacing.";
  else
    run->averageOff = sum / static_cast<double>(count);
}

bool MayAddPoints(const AppCommandState& st, const char* verb, std::vector<std::string>& log) {
  if (ActiveProjectPointsReadOnly(st))
    log.push_back(std::string(verb) + " - the project is read-only; nothing was changed.");
  else if (TargetClouds(st).empty())
    log.push_back(std::string(verb) + " - there is no visible point cloud in this drawing.");
  else
    return true;
  return false;
}

/// The code new survey points get. A full stop stands for none.
void SetPointCode(AppCommandState& st, const std::string& code) {
  st.drawing.createPointsOpts.defaultDescription = code == "." ? std::string() : code;
}

}  // namespace

void RunPointCloudGrid(AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
  auto run = std::make_unique<GridRun>();
  std::istringstream in(args);
  std::string spacing;
  in >> spacing;
  if (!ParseFiniteNumber(spacing, &run->spacing) || !(run->spacing > 0.0)) {
    log.push_back("POINTCLOUDGRID - use POINTCLOUDGRID <spacing> [GROUND|ALL] [<code>].");
    return;
  }
  std::string rest;
  std::getline(in, rest);
  rest = StringUtil::trimCopy(rest);
  const std::string word = StringUtil::toLowerAsciiCopy(rest.substr(0, rest.find(' ')));
  run->groundOnly = PointCloudClassesInUse(st).share[pointcloud::kClassGround] > 0.0;
  if (word == "ground" || word == "all") {
    run->groundOnly = word == "ground";
    rest = StringUtil::trimCopy(rest.substr(word.size()));
  }
  run->description = rest;
  if (!MayAddPoints(st, "POINTCLOUDGRID", log))
    return;
  if (st.pointCloudGridAsync || st.pointCloudClassifyAsync) {
    log.push_back("POINTCLOUDGRID - wait for the scan being read to finish, or cancel it.");
    return;
  }
  for (const auto& pc : PointCloudsWorkedOn(st)) {
    if (!pc->hasOutOfCoreCache()) {
      log.push_back("POINTCLOUDGRID - a cloud without its .gscloud cache was skipped; attach the scan again.");
      continue;
    }
    run->clouds.push_back(pc);
    run->pointsToRead += pc->totalPointCount;
  }
  if (run->clouds.empty())
    return;
  run->originX = st.drawing.worldDocumentOriginX;
  run->originY = st.drawing.worldDocumentOriginY;
  st.pointCloudGridSpacing = run->spacing;
  log.push_back(std::string("POINTCLOUDGRID - reading the ") + (run->groundOnly ? "ground points" : "points") + " of the scan...");
  run->thread = std::thread([job = run.get()] {
    ReadGrid(job);
    job->done.store(true, std::memory_order_release);
  });
  st.pointCloudGridAsync = std::move(run);
}

void TickPointCloudGrid(AppCommandState& st, std::vector<std::string>& log) {
  if (!st.pointCloudGridAsync || !st.pointCloudGridAsync->done.load(std::memory_order_acquire))
    return;
  const std::unique_ptr<GridRun> run = std::move(st.pointCloudGridAsync);
  run->thread.join();
  std::string why = run->error;
  const auto& clouds = st.drawing.cadPointClouds;
  if (run->stopped())
    why = "cancelled; no points were added.";
  else if (why.empty() && ActiveProjectPointsReadOnly(st))
    why = "the project is read-only; nothing was changed.";
  else if (why.empty() && (run->originX != st.drawing.worldDocumentOriginX || run->originY != st.drawing.worldDocumentOriginY ||
                           !std::all_of(run->clouds.begin(), run->clouds.end(), [&](const auto& pc) {
                             return std::find(clouds.begin(), clouds.end(), pc) != clouds.end();
                           })))
    why = "the point cloud was changed meanwhile; run it again.";
  if (!why.empty()) {
    log.push_back("POINTCLOUDGRID - " + why);
    return;
  }
  PushUndoSnapshot(st, "Survey points from a point cloud");
  const std::string numbers = PlaceNewSurveyPoints(st, run->points, run->description);
  BumpCadGpuCache(st);
  log.push_back("POINTCLOUDGRID - added " + std::to_string(run->points.size() / 3) + " survey points, " + numbers +
                ", each a point of the scan. They are " + FormatLinear(run->averageOff, st.displayLinearPrecision) +
                " from the grid's crossings on average, " + FormatLinear(run->worstOff, st.displayLinearPrecision) + " at most.");
}

void RunPointCloudPoint(AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
  if (st.activeSpaceIndex != kModelSpaceIndex) {
    log.push_back("POINTCLOUDPOINT - switch to model space first.");
    return;
  }
  if (!MayAddPoints(st, "POINTCLOUDPOINT", log))
    return;
  if (st.active != CadCommandKind::None)
    stepengine::CancelActiveSession(st, log);
  if (const std::string code = StringUtil::trimCopy(args); !code.empty())
    SetPointCode(st, code);
  auto session = std::make_unique<stepengine::PointCloudPointSession>();
  const std::string prompt = session->currentStep(st).prompt;
  stepengine::BeginSession(st, std::move(session), true);
  log.push_back(prompt);
}

namespace stepengine {

StepDescriptor PointCloudPointSession::currentStep(const AppCommandState& st) const {
  const std::string& code = st.drawing.createPointsOpts.defaultDescription;
  return StepDescriptor::Custom("POINTCLOUDPOINT - click scan points; type a code to change it <" +
                                   (code.empty() ? std::string("none") : code) + ">, a full stop for none, or Enter to finish:",
                                StepClickRoute::SnappedPointPick, BlankEnterPolicy::Finish);
}

StepSubmitResult PointCloudPointSession::onText(AppCommandState& st, const std::string& trimmedLine,
                                                std::vector<std::string>& log) {
  SetPointCode(st, trimmedLine);
  log.push_back(currentStep(st).prompt);
  return StepSubmitResult::Handled;
}

StepSubmitResult PointCloudPointSession::onBlankEnter(AppCommandState& st, std::vector<std::string>& log) {
  onCancel(st, log);
  return StepSubmitResult::Finished;
}

void PointCloudPointSession::onViewportPick(AppCommandState& st, const StepPickInput& pick, std::vector<std::string>& log) {
  if (!MayAddPoints(st, "POINTCLOUDPOINT", log))
    return;
  ray3d::Vec3 at;
  if (!pick.pickRay || !ScanPointUnder(st, *pick.pickRay, &at)) {
    log.push_back("POINTCLOUDPOINT - there is no scan point there.");
    return;
  }
  if (TryPlaceSurveyPoint(st, at.x, at.y, at.z, log)) {
    ++placed_;
    BumpCadGpuCache(st);
  }
}

void PointCloudPointSession::onCancel(AppCommandState&, std::vector<std::string>& log) {
  log.push_back("POINTCLOUDPOINT - " + std::to_string(placed_) + " survey points placed.");
}

}  // namespace stepengine

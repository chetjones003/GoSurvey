#include "pointcloud/CadPointCloudSlice.hpp"

#include "CadCommandsInternal.hpp"
#include "engine/StepEngine.hpp"
#include "pointcloud/CadPointCloudTargets.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <sstream>

using namespace pointcloudcmd;
using ray3d::Vec3;

namespace {

bool MaySlice(const AppCommandState& st, std::vector<std::string>& log) {
  if (st.activeSpaceIndex != kModelSpaceIndex)
    log.push_back("POINTCLOUDSLICE - switch to model space first.");
  else if (TargetClouds(st).empty())
    log.push_back("POINTCLOUDSLICE - there is no visible point cloud in this drawing.");
  else
    return true;
  return false;
}

/// How far the visible clouds reach along the Z of \p frame.
pointcloud::Reach ReachOfClouds(const AppCommandState& st, const ucs::Ucs& frame) {
  pointcloud::Reach all{std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity()};
  for (std::size_t i = 0; i < st.drawing.cadPointClouds.size(); ++i) {
    const auto& pc = st.drawing.cadPointClouds[i];
    if (!PointCloudVisible(st, i) || pc->octree.nodes.empty())
      continue;
    const pointcloud::Reach reach = pointcloud::ReachAlong(frame, pc->octree.nodes.front().bounds, pc->placement);
    all.low = std::min(all.low, reach.low);
    all.high = std::max(all.high, reach.high);
  }
  return all.low <= all.high ? all : pointcloud::Reach{};
}

/// \p frame is in drawing coordinates. False, after saying why, where the scan does not reach.
bool ShowSlice(AppCommandState& st, const ucs::Ucs& frame, std::vector<std::string>& log) {
  pointcloud::Slice& slice = st.pointCloudDisplay.slice;
  if (const pointcloud::Reach reach = ReachOfClouds(st, frame);
      reach.low > 0.5 * PointCloudSliceThickness(st) || reach.high < -0.5 * PointCloudSliceThickness(st)) {
    const auto at = [&](double offset) { return FormatLinear(offset + (ucs::IsLevel(frame) ? frame.origin.z : 0.0), st.displayLinearPrecision); };
    log.push_back("POINTCLOUDSLICE - the scan is not there. It goes from " + at(reach.low) + " to " + at(reach.high) +
                  (ucs::IsLevel(frame) ? " in elevation." : " in front of that plane."));
    return false;
  }
  if (!CadUcsIsOnSlice(st, st.activeUcs))
    st.pointCloudUcsBeforeSlice = st.activeUcs;
  slice = {true, frame, 0.0, PointCloudSliceThickness(st)};
  SetActiveUcs(st, CadSliceUcs(st), log, true);
  ApplyPlanViewOf(st, CadSliceUcs(st), log);
  log.push_back("POINTCLOUDSLICE - only the scan points in a slice " + FormatLinear(slice.thickness, st.displayLinearPrecision) +
                " thick are shown, and new objects are drawn on it. POINTCLOUDSLICE OFF ends it.");
  return true;
}

void EndSlice(AppCommandState& st, std::vector<std::string>& log) {
  pointcloud::Slice& slice = st.pointCloudDisplay.slice;
  if (!slice.on) {
    log.push_back("POINTCLOUDSLICE - there is no slice.");
    return;
  }
  const bool onIt = CadUcsIsOnSlice(st, st.activeUcs);
  slice = {};
  if (onIt)
    SetActiveUcs(st, st.pointCloudUcsBeforeSlice, log, true);
  log.push_back("POINTCLOUDSLICE - the whole scan is shown again.");
}

}  // namespace

double PointCloudSliceThickness(const AppCommandState& st) {
  return st.pointCloudSliceThicknessFeet > 0.0 ? st.pointCloudSliceThicknessFeet / FeetPerUnit(st) : RoundLengthFromFeet(st, 0.5);
}

pointcloud::Reach PointCloudSliceReach(const AppCommandState& st) { return ReachOfClouds(st, st.pointCloudDisplay.slice.frame); }

void MovePointCloudSlice(AppCommandState& st, double offset) {
  pointcloud::Slice& slice = st.pointCloudDisplay.slice;
  if (!slice.on || !std::isfinite(offset))
    return;
  const bool onIt = CadUcsIsOnSlice(st, st.activeUcs);
  slice.offset = offset;
  if (onIt)
    st.activeUcs = CadSliceUcs(st);
}

void SetPointCloudSliceThickness(AppCommandState& st, double thickness) {
  if (!(thickness > 0.0) || !std::isfinite(thickness))
    return;
  st.pointCloudSliceThicknessFeet = thickness * FeetPerUnit(st);
  if (st.pointCloudDisplay.slice.on)
    st.pointCloudDisplay.slice.thickness = thickness;
}

void RunPointCloudSlice(AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
  std::istringstream in(StringUtil::toLowerAsciiCopy(args));
  std::string word, value, more;
  in >> word >> value >> more;
  double number = 0.0;
  const bool given = ParseFiniteNumber(value, &number) && more.empty();
  if (word == "off" && value.empty()) {
    EndSlice(st, log);
  } else if (word == "thickness" && given && number > 0.0) {
    SetPointCloudSliceThickness(st, number);
    log.push_back("POINTCLOUDSLICE - slices are " + FormatLinear(number, st.displayLinearPrecision) + " thick.");
  } else if (word == "move" && given) {
    if (!st.pointCloudDisplay.slice.on) {
      log.push_back("POINTCLOUDSLICE - there is no slice to move; make one first.");
      return;
    }
    MovePointCloudSlice(st, number);
    log.push_back("POINTCLOUDSLICE - the slice is " + FormatLinear(number, st.displayLinearPrecision) + " from where it was made.");
  } else if (word == "ucs" && value.empty()) {
    if (MaySlice(st, log))
      (void)ShowSlice(st, CadActiveUcsStorage(st), log);
  } else if ((word.empty() || word == "level" || word == "vertical") && value.empty()) {
    if (!MaySlice(st, log))
      return;
    if (st.active != CadCommandKind::None)
      stepengine::CancelActiveSession(st, log);
    auto session = std::make_unique<stepengine::PointCloudSliceSession>(word == "vertical");
    const std::string prompt = session->currentStep(st).prompt;
    stepengine::BeginSession(st, std::move(session), true);
    log.push_back(prompt);
  } else {
    log.push_back("POINTCLOUDSLICE - use LEVEL, VERTICAL, UCS, MOVE <distance>, THICKNESS <thickness> or OFF.");
  }
}

namespace stepengine {

StepDescriptor PointCloudSliceSession::currentStep(const AppCommandState&) const {
  StepDynInputSpec dyn;
  if (first_) {
    dyn.haveBase = true;
    dyn.basePoint = *first_;
  }
  const char* prompt = !vertical_ ? "POINTCLOUDSLICE - click the scan at the height to slice at, or type an elevation:"
                       : !first_  ? "POINTCLOUDSLICE - first point of the line to slice along:"
                                  : "POINTCLOUDSLICE - second point:";
  return StepDescriptor::Point(prompt, dyn, BlankEnterPolicy::Custom);
}

bool PointCloudSliceSession::addPoint(AppCommandState& st, const Vec3& p, std::vector<std::string>& log) {
  ucs::Ucs frame;
  if (!vertical_) {
    frame.origin = p;
    return ShowSlice(st, frame, log);
  }
  if (!first_) {
    first_ = p;
    log.push_back(currentStep(st).prompt);
    return false;
  }
  // Seen from its front with the line running to the right, and up is up.
  const Vec3 along{p.x - first_->x, p.y - first_->y, 0.0};
  if (!ucs::FromBasis(*first_, along, {0.0, 0.0, 1.0}, &frame)) {
    log.push_back("POINTCLOUDSLICE - the two points are in one place seen from above; pick the second one again.");
    return false;
  }
  return ShowSlice(st, frame, log);
}

StepSubmitResult PointCloudSliceSession::onText(AppCommandState& st, const std::string& trimmedLine, std::vector<std::string>& log) {
  double x = 0.0, y = 0.0, z = 0.0;
  if (!vertical_ && ParseFiniteNumber(trimmedLine, &z)) {
    // On the scan, so the UCS icon is not somewhere else.
    const PlanExtent extent = ShownPlanExtent(PointCloudsWorkedOn(st));
    return addPoint(st, {0.5 * (extent.minX + extent.maxX), 0.5 * (extent.minY + extent.maxY), z}, log) ? StepSubmitResult::Finished
                                                                                                        : StepSubmitResult::Handled;
  }
  if (!ParseStoragePointZ(st, trimmedLine, &x, &y, &z, first_.has_value(), first_ ? first_->x : 0.0, first_ ? first_->y : 0.0,
                          first_ ? &first_->z : nullptr)) {
    log.push_back("POINTCLOUDSLICE - could not read that point. Pick it, or type X,Y or X,Y,Z.");
    return StepSubmitResult::Handled;
  }
  return addPoint(st, {x, y, z}, log) ? StepSubmitResult::Finished : StepSubmitResult::Handled;
}

StepSubmitResult PointCloudSliceSession::onBlankEnter(AppCommandState&, std::vector<std::string>& log) {
  log.push_back("POINTCLOUDSLICE - ended; no slice was made.");
  return StepSubmitResult::Finished;
}

void PointCloudSliceSession::onViewportPick(AppCommandState& st, const StepPickInput& pick, std::vector<std::string>& log) {
  Vec3 at{pick.localX, pick.localY, CadCommitElevation(st)};
  if (!vertical_ && !st.viewportSnapPickValid && !(pick.pickRay && ScanPointUnder(st, *pick.pickRay, &at))) {
    log.push_back("POINTCLOUDSLICE - there is no scan point there. Click the scan at the height you want, or type an elevation.");
    return;
  }
  if (addPoint(st, at, log))
    EndSession(st);
}

}  // namespace stepengine

#include "pointcloud/CadPointCloudPoles.hpp"

#include "CadCommandsInternal.hpp"
#include "SurveyPointActions.hpp"
#include "engine/StepEngine.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <sstream>

using namespace scanshape;
using pointcloud::PoleKind;
using pointcloud::ScannedPole;
using ray3d::Add;
using ray3d::Length;
using ray3d::Normalize;
using ray3d::Scale;
using ray3d::Sub;
using ray3d::Vec3;

namespace {

constexpr double kBreastHeight = 4.5;  ///< feet above the ground, where a trunk is measured

const std::vector<std::string> kPoleKinds{"Auto", "Pole", "Tree", "Sign"};  ///< after the first in the order of `PoleKind`

const char* NameOf(PoleKind kind) { return kind == PoleKind::Tree ? "tree" : kind == PoleKind::Sign ? "sign" : "pole"; }

/// Where the thickness is measured: at breast height, or halfway up something lower.
double MeasuredAt(const ScannedPole& pole) { return pole.foot.z + std::min(kBreastHeight, 0.5 * (pole.top.z - pole.foot.z)); }

/// Its shaft, as thick at every height as it was there.
CadSolidPtr ShaftOf(const ScannedPole& pole) {
  const Vec3 axis = Normalize(Sub(pole.top, pole.foot));
  const double length = Length(Sub(pole.top, pole.foot));
  std::vector<Vec3> outside{{0.0, 0.0, 0.0}, {pointcloud::RadiusAt(pole, pole.foot.z), 0.0, 0.0}};
  for (const pointcloud::PoleRing& r : pole.rings)
    if (const double along = (r.z - pole.foot.z) / axis.z; along > 0.05 && along < length - 0.05)
      outside.push_back({r.radius, along, 0.0});
  outside.push_back({pointcloud::RadiusAt(pole, pole.top.z), length, 0.0});
  outside.push_back({0.0, length, 0.0});
  return SolidRoundAxis(pole.foot, axis, outside);
}

/// Whether the survey point alone gets a circle for its leaves, so that there would be two.
bool FieldToFinishDraws(const AppCommandState& st, const std::string& code) {
  const auto& f2f = st.drawing.fieldToFinish;
  const auto* entry = f2f.library.Find(code);
  return st.pointCloudPolePoint && f2f.autoRebuild && entry && entry->treeFeature;
}

std::vector<Vec3> CornersOf(const pointcloud::SignPanel& panel) {
  const Vec3 along{-panel.normal.y * 0.5 * panel.width, panel.normal.x * 0.5 * panel.width, 0.0}, up{0.0, 0.0, 0.5 * panel.height};
  return {Sub(Sub(panel.middle, along), up), Sub(Add(panel.middle, along), up), Add(Add(panel.middle, along), up), Add(Sub(panel.middle, along), up)};
}

}  // namespace

void RunPointCloudPole(AppCommandState& st, const std::string&, std::vector<std::string>& log) {
  Start(st, std::make_unique<stepengine::PointCloudPoleSession>(), log);
}

namespace stepengine {

PointCloudPoleSession::PointCloudPoleSession()
    : ScanShapeSession({"POINTCLOUDPOLE", "Pole, Tree or Sign from Point Cloud", "click the shaft of a scanned pole, tree or sign post",
                        "Click the trunk or post itself, clear of leaves and signs.", "Following the shaft and what is on it"}) {}

std::vector<ScanShapeOption> PointCloudPoleSession::options(const AppCommandState& st) const {
  std::vector<std::string> codes{"POLE", "PP", "LP", "UP"};
  if (drawnKind() == PoleKind::Tree)
    codes = {"TREE", "TD", "TE"};
  else if (drawnKind() == PoleKind::Sign)
    codes = {"SIGN", "SN"};
  const auto onOff = [](bool on) { return std::string(on ? "ON" : "OFF"); };
  return {{"KIND", "It is a", "Auto: a tree when there are leaves round it, a sign when a plate is fixed to it, else a pole.", kPoleKinds,
           kPoleKinds[kind_ ? static_cast<std::size_t>(*kind_) + 1 : 0], true},
          {"SOLID", "Draw it", "The shaft as a solid, the reach of a tree's leaves as a circle on the ground, and a sign as its outline.",
           {"ON", "OFF"}, onOff(st.pointCloudPoleSolid)},
          {"POINT", "Survey point at its foot", "A numbered point on the ground, described with the code, the thickness and the height.",
           {"ON", "OFF"}, onOff(st.pointCloudPolePoint)},
          {"CODE", "Point code", "The first word of the point's description. Pick one, or write your own.", codes, pointCode(st), false, true}};
}

/// The code used last for what it is.
std::string PointCloudPoleSession::pointCode(const AppCommandState& st) const {
  const std::string& used = st.pointCloudPoleCodes[static_cast<std::size_t>(drawnKind())];
  return used.empty() ? Upper(NameOf(drawnKind())) : used;
}

bool PointCloudPoleSession::setOption(AppCommandState& st, const std::string& word, const std::string& value) {
  if (word == "solid") {
    st.pointCloudPoleSolid = value == "on";
  } else if (word == "point") {
    st.pointCloudPolePoint = value == "on";
  } else if (word == "code") {
    st.pointCloudPoleCodes[static_cast<std::size_t>(drawnKind())] = Upper(value);
  } else {
    const auto kind = std::find_if(kPoleKinds.begin(), kPoleKinds.end(), [&](const std::string& k) { return StringUtil::toLowerAsciiCopy(k) == value; });
    if (kind == kPoleKinds.end())
      return false;
    kind_.reset();
    if (kind != kPoleKinds.begin())
      kind_ = static_cast<PoleKind>(kind - kPoleKinds.begin() - 1);
  }
  return true;
}

ScanShapeSession::Finder PointCloudPoleSession::finder(const AppCommandState&) const {
  return [](const Vec3& at, const pointcloud::PointsNear& pointsNear) -> std::any { return pointcloud::FindPole(at, {}, pointsNear); };
}

std::string PointCloudPoleSession::take(const AppCommandState&, std::any found, const Vec3&) {
  auto pole = std::any_cast<ScannedPole>(std::move(found));
  if (!pole.ok)
    return "no pole, trunk or post was found there. Click the shaft where it is clear, not a sign or the leaves.";
  pole_ = std::move(pole);
  kind_.reset();
  return {};
}

/// As scanned, or plumb and a whole inch across at each end. A shaft gets thinner upwards, so that is kept.
ScannedPole PointCloudPoleSession::drawnPole(const AppCommandState& st) const {
  ScannedPole pole = pole_;
  const ScanShapeSquare squared = square(st);
  if (!squared.on)
    return pole;
  const Vec3 along = Sub(pole.top, pole.foot);
  if (std::atan2(std::hypot(along.x, along.y), along.z) * 180.0 / kPi <= squared.tolerance)
    pole.top = {pole.foot.x, pole.foot.y, pole.top.z};
  pole.rings = {{pole.foot.z, WholeInchRadius(pointcloud::RadiusAt(pole_, pole.foot.z)), 0.0},
                {pole.top.z, WholeInchRadius(pointcloud::RadiusAt(pole_, pole.top.z)), 0.0}};
  return pole;
}

double PointCloudPoleSession::highest(const ScannedPole& pole) const {
  if (drawnKind() == PoleKind::Tree)
    return std::max(pole.top.z, pole.crownTop);
  if (drawnKind() == PoleKind::Sign && pole.panel)
    return std::max(pole.top.z, pole.panel->middle.z + 0.5 * pole.panel->height);
  return pole.top.z;
}

void PointCloudPoleSession::addKindRows(const AppCommandState& st, const ScannedPole& drawn) {
  const auto feet = [&](double v) { return FormatLinear(v, st.displayLinearPrecision); };
  if (drawnKind() == PoleKind::Tree) {
    addRow("Trunk", feet(pole_.top.z - pole_.foot.z) + " seen, up to where the leaves hide it");
    addRow("Leaves", pole_.crownRadius > 0.0 ? feet(2.0 * pole_.crownRadius) + " across, the middle of all sides" : std::string("none were found"));
  }
  if (drawnKind() == PoleKind::Sign) {
    if (!drawn.panel) {
      addRow("Sign", "no plate was found on the post; only the post is drawn");
      return;
    }
    const int facing = TwoWayAzimuth(drawn.panel->normal);
    addRow("Sign", feet(drawn.panel->width) + " wide and " + feet(drawn.panel->height) + " high, its lower edge " +
                       feet(drawn.panel->middle.z - 0.5 * drawn.panel->height - drawn.foot.z) + " above the ground");
    addRow("Faces", "azimuth " + std::to_string(facing) + " or " + std::to_string(facing + 180));
  }
}

void PointCloudPoleSession::makeReview(const AppCommandState& st) {
  const auto feet = [&](double v) { return FormatLinear(v, st.displayLinearPrecision); };
  const ScannedPole drawn = drawnPole(st);
  const double height = highest(drawn) - drawn.foot.z, measuredAt = MeasuredAt(pole_);
  const double across = 2.0 * pointcloud::RadiusAt(drawn, measuredAt);
  review_.title = std::string("a ") + NameOf(drawnKind()) + " " + feet(across) + " across and " + feet(height) + " high";

  std::vector<double> off;
  for (std::size_t i = 0; i < pole_.points.size() / 3; ++i) {
    const Vec3 p = PointAt(pole_.points, i), on = pointcloud::AxisAt(drawn, p.z);
    off.push_back(std::fabs(std::hypot(p.x - on.x, p.y - on.y) - pointcloud::RadiusAt(drawn, p.z)));
  }
  addRow("Off the scan", OffTheScan(st, off));
  const double radius = pointcloud::RadiusAt(pole_, measuredAt);
  addRow(pole_.round ? "Diameter" : "Width", feet(2.0 * radius) + ", " + FormatLinear(24.0 * radius, 1) + " inches, " + feet(measuredAt - pole_.foot.z) + " above the ground" +
                                                 (pole_.round ? "" : ". It is thin or not round, so this is its widest side"));
  if (pole_.round) {
    const double whole = WholeInchRadius(radius), over = 2.0 * (radius - whole);
    addRow("Whole inch", FormatLinear(24.0 * whole, 0) + " inches is nearest; the shaft is " + feet(std::fabs(over)) + (over < 0.0 ? " thinner" : " thicker"));
  }
  if (pole_.round)
    addRow("Foot and top", feet(2.0 * pointcloud::RadiusAt(pole_, pole_.foot.z)) + " and " + feet(2.0 * pointcloud::RadiusAt(pole_, pole_.top.z)) + " across");
  addRow("Height", feet(height));
  addRow("Ground", pole_.groundSeen ? feet(pole_.foot.z) : "not seen; it starts at " + feet(pole_.foot.z) + ", as low as it was scanned");
  addRow("Top", feet(highest(drawn)));
  const Vec3 along = Sub(pole_.top, pole_.foot);
  review_.report.push_back(SlopeRow(along, square(st).tolerance));
  addRow("Lean", LeanText(along, st.displayLinearPrecision));
  double seen = 0.0;
  for (const pointcloud::PoleRing& r : pole_.rings)
    seen += r.seen / static_cast<double>(pole_.rings.size());
  if (pole_.round)
    addRow("Seen", Text("%.0f%% of the way round", 100.0 * seen));
  addKindRows(st, drawn);

  foot_ = drawn.foot;
  // Field to Finish reads the thickness and the radius of the leaves out of a tree's description.
  description_ = pointCode(st) + " " + FormatLinear(12.0 * across, square(st).on ? 0 : 1) + "IN";
  if (drawnKind() == PoleKind::Tree && drawn.crownRadius > 0.0)
    description_ += " D" + FormatLinear(drawn.crownRadius, 1);
  description_ += " HT" + FormatLinear(height, 1);
  if (st.pointCloudPolePoint)
    addRow("Survey point", description_);
  solid_.reset();
  crown_ = 0.0;
  panel_.clear();
  if (st.pointCloudPoleSolid) {
    solid_ = ShaftOf(drawn);
    if (!solid_)
      review_.why = "its solid could not be made";
    AddEdges(solid_, &preview_);
    if (drawnKind() == PoleKind::Tree && drawn.crownRadius > 0.0) {
      AddCircle(foot_, {0.0, 0.0, 1.0}, drawn.crownRadius, &preview_);
      if (!FieldToFinishDraws(st, pointCode(st)))
        crown_ = drawn.crownRadius;
    }
    if (drawnKind() == PoleKind::Sign && drawn.panel) {
      panel_ = CornersOf(*drawn.panel);
      AddLine(panel_, true, &preview_);
    }
  } else {
    AddLine({drawn.foot, {drawn.top.x, drawn.top.y, highest(drawn)}}, false, &preview_);
    AddCircle(foot_, {0.0, 0.0, 1.0}, 0.5 * across, &preview_);
    if (!st.pointCloudPolePoint)
      review_.why = "neither the drawing nor the survey point is on";
  }
}

bool PointCloudPoleSession::place(AppCommandState& st, std::string* note) {
  PushUndoSnapshot(st, "Pole, tree or sign from a point cloud");
  if (solid_)
    PlaceSolid(st, solid_);
  if (crown_ > 0.0) {
    st.drawing.pushCircle(CadCircleRecord{foot_.x, foot_.y, foot_.z, crown_});
    st.drawing.userCircleAttrs.push_back(MakeNewEntityAttrs(st));
  }
  if (!panel_.empty())
    PlacePolyline(st, panel_, true);
  if (st.pointCloudPolePoint) {
    const std::string number = PlaceNewSurveyPoints(st, {foot_.x, foot_.y, foot_.z}, description_);
    *note = "placed " + review_.title + ", with survey point " + number + ", " + description_;
  }
  BumpCadGpuCache(st);
  return true;
}

}  // namespace stepengine

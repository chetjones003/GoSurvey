#include "pointcloud/CadPointCloudTanks.hpp"

#include "CadCommandsInternal.hpp"
#include "GoSurvey/PointCloud/EdgeFinder.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>

#include <algorithm>
#include <cmath>
#include <memory>

using namespace scanshape;
using pointcloud::ScannedTank;
using pointcloud::TankEnd;
using pointcloud::TankHead;
using ray3d::Add;
using ray3d::Cross;
using ray3d::Dot;
using ray3d::Length;
using ray3d::Normalize;
using ray3d::Scale;
using ray3d::Sub;
using ray3d::Vec3;

namespace {

constexpr double kGallons = 1728.0 / 231.0;  ///< US, in a cubic foot
/// Straight bands a dished head is drawn with. The solid is this close to it: a hundredth of its radius.
constexpr int kHeadBands = 8;

/// What an end can be, in the order of `PointCloudTankSession::End`.
const std::vector<std::string> kEnds{"Auto", "Flat", "Cone", "2:1", "Hemi"};

double LengthOf(const ScannedTank& tank) { return Length(Sub(tank.to, tank.from)); }
Vec3 AxisOf(const ScannedTank& tank) { return Normalize(Sub(tank.to, tank.from)); }
bool Stands(const ScannedTank& tank) { return AxisOf(tank).z > 0.7; }

/// The radius of the tank a whole number of inches across that is nearest.
double WholeInch(double radius) { return std::max(1.0, std::floor(24.0 * radius + 0.5)) / 24.0; }

/// Turned round its axis: its shell as scanned at every height, and its heads.
CadSolidPtr SolidOf(const ScannedTank& tank) {
  // Its outside from the lower end to the upper: x is out from the axis, y along it.
  const double length = LengthOf(tank);
  std::vector<Vec3> shell{{pointcloud::RadiusAt(tank, 0.0), 0.0, 0.0}};
  for (const pointcloud::TankRing& r : tank.rings)
    if (r.along > 0.01 && r.along < length - 0.01)
      shell.push_back({r.radius, r.along, 0.0});
  shell.push_back({pointcloud::RadiusAt(tank, length), length, 0.0});
  constexpr double kFinest = 0.005;
  shell = pointcloud::SimplifyLine(shell, false, kFinest);
  const auto head = [&](std::size_t end) {  // from its middle to the shell
    const TankHead& h = tank.heads[end];
    const double edge = end == 0 ? 0.0 : length, out = end == 0 ? -1.0 : 1.0;
    std::vector<Vec3> line{{0.0, edge + out * h.depth, 0.0}};
    if (h.shape == TankEnd::Elliptical && h.depth > 0.0)
      for (int i = kHeadBands - 1; i > 0; --i) {
        const double beyond = h.depth * std::sin(0.5 * kPi * i / kHeadBands);
        line.push_back({pointcloud::RadiusAt(tank, edge + out * beyond), edge + out * beyond, 0.0});
      }
    return line;
  };
  std::vector<Vec3> outside = head(0);
  outside.insert(outside.end(), shell.begin(), shell.end());
  const std::vector<Vec3> top = head(1);
  outside.insert(outside.end(), top.rbegin(), top.rend());

  brep::Profile profile;
  const Vec3 axis = AxisOf(tank), side = Normalize(Cross(std::fabs(axis.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{0, 1, 0}, axis));
  profile.plane = {tank.from, side, axis, Cross(side, axis)};
  for (const Vec3& p : outside)
    profile.vertices.push_back(Add(tank.from, Add(Scale(side, p.x), Scale(axis, p.y))));
  profile.edges.resize(profile.vertices.size());
  brep::Solid solid;
  brep::Problem why = brep::Problem::Ok;
  if (!brep::Revolve(profile, tank.from, axis, 2.0 * kPi, &solid, &why))
    return nullptr;
  return std::make_shared<const brep::Solid>(std::move(solid));
}

}  // namespace

void RunPointCloudTank(AppCommandState& st, const std::string&, std::vector<std::string>& log) {
  Start(st, std::make_unique<stepengine::PointCloudTankSession>(), log);
}

namespace stepengine {

PointCloudTankSession::PointCloudTankSession()
    : ScanShapeSession({"POINTCLOUDTANK", "Tank from Point Cloud", "click the shell of a scanned tank or vessel",
                        "One that stands, lies or leans. A part of the way round is enough.", "Measuring the shell and its ends"}) {}

std::vector<ScanShapeOption> PointCloudTankSession::options(const AppCommandState& st) const {
  const std::string tip =
      "Auto: as scanned, and flat when it was not seen. The others are for an end the scanner could not see, or got wrong.\n"
      "2:1: a dished head half as deep as the radius. Hemi: half a ball. Cone: as deep as scanned, else a roof that rises 3/4 inch a foot.";
  return {{"END1", "Bottom, or end 1", tip, kEnds, kEnds[static_cast<std::size_t>(ends_[0])], true},
          {"END2", "Top, or end 2", tip, kEnds, kEnds[static_cast<std::size_t>(ends_[1])], true},
          {"INTERVAL", "Volume every", "The heights in the volume table, in feet.", {"0.1", "0.25", "0.5", "1", "2", "5"}, Text("%g", st.pointCloudTankInterval)}};
}

bool PointCloudTankSession::setOption(AppCommandState& st, const std::string& word, const std::string& value) {
  if (word == "interval") {
    double feet = 0.0;
    if (!ParseFiniteNumber(value, &feet) || feet < 0.1 || feet > 50.0)
      return false;
    st.pointCloudTankInterval = feet;
    return true;
  }
  const auto end = std::find_if(kEnds.begin(), kEnds.end(), [&](const std::string& e) { return StringUtil::toLowerAsciiCopy(e) == value; });
  if (end == kEnds.end())
    return false;
  ends_[word == "end1" ? 0 : 1] = static_cast<End>(end - kEnds.begin());
  return true;
}

ScanShapeSession::Finder PointCloudTankSession::finder(const AppCommandState&) const {
  return [](const Vec3& at, const pointcloud::PointsNear& pointsNear) -> std::any { return pointcloud::FindTank(at, {}, pointsNear); };
}

std::string PointCloudTankSession::take(const AppCommandState&, std::any found, const Vec3&) {
  auto tank = std::any_cast<ScannedTank>(std::move(found));
  if (!tank.ok)
    return "no tank or vessel was found there. Click a clear part of its shell, where at least a sixth of the way round was scanned.";
  tank_ = std::move(tank);
  ends_ = {};
  return {};
}

/// How the report calls the lower end, 0, and the other.
std::string PointCloudTankSession::nameOf(std::size_t end) const {
  if (Stands(tank_))
    return end == 0 ? "Bottom" : "Top";
  static const char* const kWinds[] = {"north", "northeast", "east", "southeast", "south", "southwest", "west", "northwest"};
  const Vec3 way = Scale(AxisOf(tank_), end == 0 ? -1.0 : 1.0);
  const int wind = static_cast<int>(std::lround(std::atan2(way.x, way.y) / (0.25 * kPi)) + 8) % 8;
  return "End " + std::to_string(end + 1) + ", " + kWinds[wind];
}

/// As scanned or squared up, with the ends that were chosen.
ScannedTank PointCloudTankSession::drawnTank(const AppCommandState& st) const {
  const ScanShapeSquare squared = square(st);
  ScannedTank tank = tank_;
  if (squared.on) {  // to a whole inch across
    tank = pointcloud::SquareTank(tank_, squared.tolerance, WholeInch(tank_.radius));
    for (TankHead& h : tank.heads)
      for (const double standard : {0.5 * tank.radius, tank.radius})
        if (h.shape == TankEnd::Elliptical && std::fabs(h.depth - standard) < 0.1 * standard)
          h.depth = standard;
  }
  for (std::size_t i = 0; i < 2; ++i) {
    TankHead& h = tank.heads[i];
    if (ends_[i] == End::Flat)
      h.shape = TankEnd::Flat, h.depth = 0.0;
    else if (ends_[i] == End::Cone)
      h.shape = TankEnd::Cone, h.depth = h.depth > 0.0 ? h.depth : tank.radius / 16.0;
    else if (ends_[i] != End::Auto)
      h.shape = TankEnd::Elliptical, h.depth = ends_[i] == End::Hemi ? tank.radius : 0.5 * tank.radius;
  }
  return tank;
}

void PointCloudTankSession::addShapeRows(const AppCommandState& st, const ScannedTank& drawn) {
  const auto feet = [&](double v) { return FormatLinear(v, st.displayLinearPrecision); };
  const double length = LengthOf(tank_);
  const Vec3 axis = AxisOf(tank_);
  std::vector<double> off;
  const Vec3 along = AxisOf(drawn);
  for (std::size_t i = 0; i + 2 < tank_.points.size(); i += 3) {
    const Vec3 d = Sub(PointAt(tank_.points, i / 3), drawn.from);
    const double t = Dot(d, along);
    off.push_back(std::fabs(Length(Sub(d, Scale(along, t))) - pointcloud::RadiusAt(drawn, std::clamp(t, 0.0, LengthOf(drawn)))));
  }
  addRow("Off the scan", OffTheScan(st, off));
  addRow("Diameter", feet(2.0 * tank_.radius) + " measured, " + feet(2.0 * WholeInch(tank_.radius)) + " to a whole inch");
  addRow(Stands(tank_) ? "Shell height" : "Shell length", feet(length));
  review_.report.push_back(SlopeRow(Sub(tank_.to, tank_.from), square(st).tolerance));
  if (Stands(tank_)) {
    const double over = length * std::hypot(axis.x, axis.y);
    double toward = std::atan2(axis.x, axis.y) * 180.0 / kPi;
    if (toward < 0.0)
      toward += 360.0;
    addRow("Lean", feet(over) + " over its height" + (over > 0.5 * std::pow(10.0, -st.displayLinearPrecision) ? Text(", toward azimuth %.0f", toward) : ""));
  }
  if (!tank_.rings.empty()) {
    const auto spread = [](const pointcloud::TankRing& r) { return r.most - r.least; };
    const auto worst = std::max_element(tank_.rings.begin(), tank_.rings.end(), [&](const auto& a, const auto& b) { return spread(a) < spread(b); });
    double seen = 0.0;
    for (const pointcloud::TankRing& r : tank_.rings)
      seen += r.seen / static_cast<double>(tank_.rings.size());
    addRow("Out of round", feet(spread(*worst)) + " between its least and greatest radius at worst, " + feet(worst->along) +
                               (Stands(tank_) ? " up the shell" : " along the shell"));
    addRow("Seen", Text("%.0f%% of the way round", 100.0 * seen));
  }
  for (const std::size_t end : {std::size_t{0}, std::size_t{1}}) {
    const TankHead &scanned = tank_.heads[end], &h = drawn.heads[end];
    std::string text = h.shape == TankEnd::Flat ? std::string("flat") : (h.shape == TankEnd::Cone ? "a cone " : "dished ") + feet(h.depth) + " deep";
    if (h.shape == TankEnd::Elliptical)
      text += "; 2:1 is " + feet(0.5 * drawn.radius);
    if (!scanned.seen)
      text += ends_[end] == End::Auto ? ", as it was not seen" : ", as chosen; it was not seen";
    else if (scanned.shape != h.shape || std::fabs(scanned.depth - h.depth) > 0.005)
      text += ", " + feet(scanned.depth) + " scanned";
    else
      text += ", " + feet(scanned.off) + " off the scan";
    addRow(nameOf(end), text);
  }
}

void PointCloudTankSession::addVolumes(const AppCommandState& st, const ScannedTank& drawn) {
  const auto reach = pointcloud::ReachOf(drawn);
  const pointcloud::TankVolume volumes(drawn);
  const double full = volumes.below(reach[1]);
  addRow("Volume", FormatLinear(full, 1) + " cubic feet, " + FormatLinear(kGallons * full, 0) + " gallons, by its outside; the wall is not taken off");
  const double interval = st.pointCloudTankInterval;
  review_.table.push_back({"Height", "Elevation", "Cubic feet", "Gallons"});
  const auto add = [&](double height, double volume) {
    review_.table.push_back({FormatLinear(height, 2), FormatLinear(reach[0] + height, 2), FormatLinear(volume, 1), FormatLinear(kGallons * volume, 0)});
  };
  const double height = reach[1] - reach[0];
  for (int i = 0; i * interval < height - 0.005; ++i)
    add(i * interval, volumes.below(reach[0] + i * interval));
  add(height, full);
}

void PointCloudTankSession::makeReview(const AppCommandState& st) {
  const ScannedTank drawn = drawnTank(st);
  const bool stands = Stands(drawn);
  review_.title = std::string(stands ? "a tank " : "a vessel ") + FormatLinear(2.0 * drawn.radius, st.displayLinearPrecision) + " across and " +
                  FormatLinear(LengthOf(drawn), st.displayLinearPrecision) + (stands ? " high" : " long");
  addShapeRows(st, drawn);
  addVolumes(st, drawn);
  solid_ = SolidOf(drawn);
  if (!solid_)
    review_.why = "its solid could not be made";
  AddEdges(solid_, &preview_);
}

bool PointCloudTankSession::place(AppCommandState& st, std::string*) {
  PushUndoSnapshot(st, "Tank from a point cloud");
  PlaceSolid(st, solid_);
  BumpCadGpuCache(st);
  return true;
}

}  // namespace stepengine

#include "pointcloud/CadPointCloudSteel.hpp"

#include "CadCommandsInternal.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>
#include <GoSurvey/Document/StandardSteelShapes.hpp>

#include <algorithm>
#include <cmath>
#include <memory>

using namespace scanshape;
using ray3d::Dot;
using ray3d::Length;
using ray3d::Normalize;
using ray3d::Scale;
using ray3d::Sub;
using ray3d::Vec3;

namespace {

/// The types a user can choose, in the order of `SteelFamily`.
const std::vector<std::string> kTypes{"W", "C", "L", "HSS"};

/// The standard shapes as the finder wants them, in the same order.
const std::vector<pointcloud::SteelSection>& Sections() {
  static const std::vector<pointcloud::SteelSection> all = [] {
    std::vector<pointcloud::SteelSection> out;
    for (const StandardSteelShape& s : StandardSteelShapes())
      out.push_back({SteelOutline(s), static_cast<int>(s.family)});
    return out;
  }();
  return all;
}
const StandardSteelShape& ShapeOf(const pointcloud::SteelFit& fit) { return StandardSteelShapes()[fit.shape]; }

bool SameOutside(const StandardSteelShape& a, const StandardSteelShape& b) {
  return a.family == b.family && a.depth == b.depth && a.width == b.width;
}

/// The wall of a tube cannot be seen. A quarter of an inch is taken, or what is made nearest to that.
const pointcloud::SteelFit& WithUsualWall(const std::vector<pointcloud::SteelFit>& fits, const pointcloud::SteelFit& fit) {
  if (ShapeOf(fit).family != SteelFamily::Tube)
    return fit;
  constexpr double kUsual = 0.25 / 12.0;
  const pointcloud::SteelFit* best = &fit;
  for (const pointcloud::SteelFit& f : fits)
    if (SameOutside(ShapeOf(f), ShapeOf(fit)) && std::fabs(ShapeOf(f).web - kUsual) < std::fabs(ShapeOf(*best).web - kUsual))
      best = &f;
  return *best;
}

std::string Inches(double feet) { return Text("%.2f in", 12.0 * feet); }

}  // namespace

void RunPointCloudSteel(AppCommandState& st, const std::string&, std::vector<std::string>& log) {
  Start(st, std::make_unique<stepengine::PointCloudSteelSession>(), log);
}

namespace stepengine {

PointCloudSteelSession::PointCloudSteelSession()
    : ScanShapeSession({"POINTCLOUDSTEEL", "Steel from Point Cloud", "click a scanned beam, column, brace, angle or tube",
                        "Its shape is looked up in the AISC tables, and it is followed to both ends.", "Looking for the shape and the ends"}) {}

std::vector<ScanShapeOption> PointCloudSteelSession::options(const AppCommandState&) const {
  ScanShapeOption type{"TYPE", "Type", "W: every I and H shape (W, M, S, HP). C: channels (C, MC). L: angles. HSS: square and rectangular tube.\nAuto takes the one that fits best.",
                       {"Auto"}, type_, true};
  type.choices.insert(type.choices.end(), kTypes.begin(), kTypes.end());
  ScanShapeOption size{"SIZE", "Size", "The sizes that fit, the best first, then the others of its type. Neighbours can differ by less than a scan shows, so check it against a tape or a drawing.",
                       {"Auto"}, drawnSize_, true};
  for (const pointcloud::SteelFit& f : steel_.fits)
    if ((type_ == "Auto" || kTypes[static_cast<std::size_t>(ShapeOf(f).family)] == type_))
      size.choices.push_back(ShapeOf(f).name);
  // Then the rest of its type, for when the drawings say so.
  if (const StandardSteelShape* drawn = drawnSize_.empty() ? nullptr : FindStandardSteelShape(drawnSize_))
    for (const StandardSteelShape& s : StandardSteelShapes())
      if (s.family == drawn->family && std::find(size.choices.begin(), size.choices.end(), s.name) == size.choices.end())
        size.choices.push_back(s.name);
  return {type, size};
}

bool PointCloudSteelSession::setOption(AppCommandState&, const std::string& word, const std::string& value) {
  if (word == "type") {
    const auto type = std::find_if(kTypes.begin(), kTypes.end(), [&](const std::string& t) { return StringUtil::toLowerAsciiCopy(t) == value; });
    if (type == kTypes.end() && value != "auto")
      return false;
    type_ = type == kTypes.end() ? "Auto" : *type;
    size_.clear();
    return true;
  }
  const StandardSteelShape* shape = value == "auto" ? nullptr : FindStandardSteelShape(value);
  if (!shape && value != "auto")
    return false;
  size_ = shape ? shape->name : std::string();
  return true;
}

ScanShapeSession::Finder PointCloudSteelSession::finder(const AppCommandState&) const {
  return [](const Vec3& at, const pointcloud::PointsNear& pointsNear) -> std::any { return pointcloud::FindSteel(at, Sections(), {}, pointsNear); };
}

std::string PointCloudSteelSession::take(const AppCommandState&, std::any found, const Vec3&) {
  auto steel = std::any_cast<pointcloud::ScannedSteel>(std::move(found));
  if (!steel.ok)
    return "no AISC steel shape that fits the scan was found there. Click a face of the member, away from its connections, where at least two of its sides were scanned and more than 2 feet of its length. "
           "Steel made to another standard, such as European HE and IPE, is not in the tables.";
  steel_ = std::move(steel);
  type_ = "Auto";
  size_.clear();
  return {};
}

std::optional<pointcloud::SteelFit> PointCloudSteelSession::chosenFit() const {
  if (!size_.empty()) {
    for (const pointcloud::SteelFit& f : steel_.fits)
      if (ShapeOf(f).name == size_)
        return f;
    const auto shape = static_cast<std::size_t>(FindStandardSteelShape(size_) - StandardSteelShapes().data());
    auto fit = pointcloud::FitSteelSection(steel_, Sections()[shape]);
    if (fit)
      fit->shape = shape;
    return fit;
  }
  for (const pointcloud::SteelFit& f : steel_.fits)
    if (type_ == "Auto" || kTypes[static_cast<std::size_t>(ShapeOf(f).family)] == type_)
      return WithUsualWall(steel_.fits, f);
  return std::nullopt;
}

/// Measured between two opposite sides of \p shape, when both were scanned.
void PointCloudSteelSession::addSizeRow(const char* what, double standard, bool acrossX, const pointcloud::SteelSection& shape,
                                        const pointcloud::SteelPlace& place) {
  std::vector<double> low, high;
  constexpr double kBeside = 0.03, kFromCorner = 0.01;
  for (std::size_t i = 0; i + 2 < steel_.points.size(); i += 3) {
    const Vec3 d = Sub(PointAt(steel_.points, i / 3), place.from);
    const Vec3 p{Dot(d, place.x), Dot(d, place.y), 0.0};
    // The side of the outline it is on. Others can be close to the outer ones, such as the inside of a flange.
    double off = kBeside, inside = 0.0;
    Vec3 on;
    bool outer = false;
    for (std::size_t k = 0; k < shape.outline.size(); ++k) {
      const Vec3 &from = shape.outline[k], &to = shape.outline[(k + 1) % shape.outline.size()];
      const Vec3 way = Normalize(Sub(to, from));
      const double along = Dot(Sub(p, from), way), length = Length(Sub(to, from));
      const double gap = Length(Sub(p, NearestOn(from, to, p)));
      if (gap >= off)
        continue;
      off = gap;
      on = from;
      inside = std::min(along, length - along);
      const double a = acrossX ? from.x : from.y, b = acrossX ? to.x : to.y;
      outer = std::fabs(a - b) < 1e-6 && std::fabs(std::fabs(a) - 0.5 * standard) < 1e-6;
    }
    if (!outer || inside < kFromCorner)  // at a corner it may be on either side
      continue;
    const bool isHigh = (acrossX ? on.x : on.y) > 0.0;
    (isHigh ? high : low).push_back(acrossX ? p.x : p.y);
  }
  constexpr std::size_t kEnough = 40;
  const auto middle = [](std::vector<double>& v) {
    std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(v.size() / 2), v.end());
    return v[v.size() / 2];
  };
  if (low.size() < kEnough || high.size() < kEnough)
    addRow(what, Inches(standard) + " for this size; only one side was scanned");
  else
    addRow(what, Inches(middle(high) - middle(low)) + " measured, " + Inches(standard) + " for this size");
}

void PointCloudSteelSession::makeReview(const AppCommandState& st) {
  solid_.reset();
  drawnSize_ = size_;
  const auto fit = chosenFit();
  if (!fit) {
    review_.title = "steel";
    review_.why = size_.empty() ? "no " + type_ + " shape fits what was scanned" : size_ + " does not fit what was scanned";
    return;
  }
  const StandardSteelShape& shape = ShapeOf(*fit);
  drawnSize_ = shape.name;
  const ScanShapeSquare squared = square(st);
  const pointcloud::SteelPlace scanned = pointcloud::PlaceOf(steel_, *fit);
  const pointcloud::SteelPlace drawn = squared.on ? pointcloud::SquareSteel(scanned, squared.tolerance) : scanned;
  const Vec3 along = Sub(drawn.to, drawn.from);
  const double length = Length(along);
  // An L, an M, an S, an H: said by their letters.
  review_.title = (std::string("LMSH").find(shape.name.front()) != std::string::npos ? "an " : "a ") + shape.name + " " + FormatLinear(length, st.displayLinearPrecision) + " long";

  std::vector<double> off;
  for (std::size_t i = 0; i + 2 < steel_.points.size(); i += 3)
    off.push_back(pointcloud::DistanceToSteel(Sections()[fit->shape], drawn, PointAt(steel_.points, i / 3)));
  addRow("Off the scan", OffTheScan(st, off));
  addSizeRow("Depth", shape.depth, false, Sections()[fit->shape], scanned);
  addSizeRow("Width", shape.width, true, Sections()[fit->shape], scanned);
  if (shape.family == SteelFamily::Tube)
    addRow("Wall", Inches(shape.web) + ". It cannot be seen from outside; choose the size if you know it");
  std::string others;
  int named = 0;
  for (const pointcloud::SteelFit& f : steel_.fits)
    if (f.shape != fit->shape && !SameOutside(ShapeOf(f), shape) && f.score > 0.93 * steel_.fits.front().score && named < 5) {
      others += (others.empty() ? "" : ", ") + ShapeOf(f).name;
      ++named;
    }
  if (!others.empty())
    addRow("Nearly as good", others);
  review_.report.push_back(SlopeRow(Sub(scanned.to, scanned.from), squared.tolerance));
  const Vec3 dir = Normalize(Sub(scanned.to, scanned.from));
  if (std::fabs(dir.z) < 0.999) {
    const Vec3 level = Normalize(ray3d::Cross({0, 0, 1}, dir));
    const double turn = std::atan2(Dot(scanned.x, ray3d::Cross(dir, level)), Dot(scanned.x, level)) * 180.0 / kPi;
    addRow("Turned", Text("%.2f degrees from upright", std::fabs(turn - 90.0 * std::round(turn / 90.0))));
  }
  addRow("Bow", FormatLinear(steel_.bow, st.displayLinearPrecision) + " at most, off a straight between its ends");

  brep::Solid solid;
  brep::Problem why = brep::Problem::Ok;
  const ucs::Ucs frame{drawn.from, drawn.x, drawn.y, Scale(along, 1.0 / length)};
  if (!MakeSteelMember(shape, frame, length, &solid, &why)) {
    review_.why = "its solid could not be made";
    return;
  }
  solid_ = std::make_shared<const brep::Solid>(std::move(solid));
  AddEdges(solid_, &preview_);
}

bool PointCloudSteelSession::place(AppCommandState& st, std::string*) {
  PushUndoSnapshot(st, "Steel from a point cloud");
  PlaceSolid(st, solid_);
  BumpCadGpuCache(st);
  return true;
}

}  // namespace stepengine

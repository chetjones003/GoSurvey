#include "pointcloud/CadPointCloudSteel.hpp"

#include "CadCommandsInternal.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>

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

/// What this command needs of a standard.
struct Tables {
  std::vector<std::string> types;  ///< a user can choose. Those of AISC are in the order of `SteelFamily`
  std::vector<pointcloud::SteelSection> sections;  ///< the shapes as the finder wants them, in the same order. Their kind is the type
};

/// All European shapes here are I and H shapes, and their names start with the type.
std::size_t TypeOf(SteelStandard standard, const std::vector<std::string>& types, const StandardSteelShape& shape) {
  if (standard == SteelStandard::Aisc)
    return static_cast<std::size_t>(shape.family);
  return static_cast<std::size_t>(std::find(types.begin(), types.end(), shape.name.substr(0, 3)) - types.begin());
}

const Tables& TablesOf(SteelStandard standard) {
  const auto make = [](SteelStandard of, std::vector<std::string> types) {
    Tables out{std::move(types), {}};
    for (const StandardSteelShape& s : StandardSteelShapes(of))
      out.sections.push_back({SteelOutline(s), static_cast<int>(TypeOf(of, out.types, s))});
    return out;
  };
  static const Tables aisc = make(SteelStandard::Aisc, {"W", "C", "L", "HSS"}), european = make(SteelStandard::European, {"IPE", "HEA", "HEB", "HEM"});
  return standard == SteelStandard::European ? european : aisc;
}

bool SameOutside(const StandardSteelShape& a, const StandardSteelShape& b) {
  return a.family == b.family && a.depth == b.depth && a.width == b.width;
}

}  // namespace

void RunPointCloudSteel(AppCommandState& st, const std::string&, std::vector<std::string>& log) {
  Start(st, std::make_unique<stepengine::PointCloudSteelSession>(st.pointCloudSteelEuropean ? SteelStandard::European : SteelStandard::Aisc), log);
}

namespace stepengine {

PointCloudSteelSession::PointCloudSteelSession(SteelStandard standard)
    : ScanShapeSession({"POINTCLOUDSTEEL", "Steel from Point Cloud", "click a scanned beam, column, brace, angle or tube",
                        "Its shape is looked up in the AISC or the European tables, and it is followed to both ends.", "Looking for the shape and the ends"}),
      standard_(standard) {}

const StandardSteelShape& PointCloudSteelSession::shapeOf(const pointcloud::SteelFit& fit) const { return StandardSteelShapes(standard_)[fit.shape]; }

bool PointCloudSteelSession::isType(const StandardSteelShape& shape) const {
  const std::vector<std::string>& types = TablesOf(standard_).types;
  return type_ == "Auto" || types[TypeOf(standard_, types, shape)] == type_;
}

/// The wall of a tube cannot be seen. A quarter of an inch is taken, or what is made nearest to that.
const pointcloud::SteelFit& PointCloudSteelSession::withUsualWall(const pointcloud::SteelFit& fit) const {
  if (shapeOf(fit).family != SteelFamily::Tube)
    return fit;
  constexpr double kUsual = 0.25 / 12.0;
  const pointcloud::SteelFit* best = &fit;
  for (const pointcloud::SteelFit& f : steel_.fits)
    if (SameOutside(shapeOf(f), shapeOf(fit)) && std::fabs(shapeOf(f).web - kUsual) < std::fabs(shapeOf(*best).web - kUsual))
      best = &f;
  return *best;
}

std::string PointCloudSteelSession::sizeText(double feet) const {
  return standard_ == SteelStandard::European ? Text("%.1f mm", 304.8 * feet) : Text("%.2f in", 12.0 * feet);
}

std::vector<ScanShapeOption> PointCloudSteelSession::options(const AppCommandState&) const {
  ScanShapeOption tables{"TABLES", "Tables", "AISC: American shapes, angles and tube.\nEuropean: HEA, HEB, HEM and IPE beams and columns.\nThey are not mixed, as some sizes of one are nearly those of the other. A change looks at the same member again.",
                         {"AISC", "European"}, standard_ == SteelStandard::European ? "European" : "AISC"};
  tables.looksAgain = true;
  const std::vector<std::string>& types = TablesOf(standard_).types;
  ScanShapeOption type{"TYPE", "Type", "W: every I and H shape (W, M, S, HP). C: channels (C, MC). L: angles. HSS: square and rectangular tube.\nIPE, HEA, HEB and HEM: the European ones.\nAuto takes the one that fits best.",
                       {"Auto"}, type_, true};
  type.choices.insert(type.choices.end(), types.begin(), types.end());
  ScanShapeOption size{"SIZE", "Size", "The sizes that fit, the best first, then the others of its type. Neighbours can differ by less than a scan shows, so check it against a tape or a drawing.",
                       {"Auto"}, drawnSize_, true};
  for (const pointcloud::SteelFit& f : steel_.fits)
    if (isType(shapeOf(f)))
      size.choices.push_back(shapeOf(f).name);
  // Then the rest of its type, for when the drawings say so.
  if (const StandardSteelShape* drawn = drawnSize_.empty() ? nullptr : FindStandardSteelShape(drawnSize_, standard_))
    for (const StandardSteelShape& s : StandardSteelShapes(standard_))
      if (TypeOf(standard_, types, s) == TypeOf(standard_, types, *drawn) && std::find(size.choices.begin(), size.choices.end(), s.name) == size.choices.end())
        size.choices.push_back(s.name);
  return {tables, type, size};
}

bool PointCloudSteelSession::setOption(AppCommandState& st, const std::string& word, const std::string& value) {
  if (word == "tables") {
    if (value != "aisc" && value != "european")
      return false;
    const bool european = value == "european";
    if (european != st.pointCloudSteelEuropean) {  // what was found has the numbers of the other tables
      steel_ = {};
      type_ = "Auto";
      size_.clear();
      drawnSize_.clear();
    }
    st.pointCloudSteelEuropean = european;
    standard_ = european ? SteelStandard::European : SteelStandard::Aisc;
    return true;
  }
  if (word == "type") {
    const std::vector<std::string>& types = TablesOf(standard_).types;
    const auto type = std::find_if(types.begin(), types.end(), [&](const std::string& t) { return StringUtil::toLowerAsciiCopy(t) == value; });
    if (type == types.end() && value != "auto")
      return false;
    type_ = type == types.end() ? "Auto" : *type;
    size_.clear();
    return true;
  }
  const StandardSteelShape* shape = value == "auto" ? nullptr : FindStandardSteelShape(value, standard_);
  if (!shape && value != "auto")
    return false;
  size_ = shape ? shape->name : std::string();
  return true;
}

ScanShapeSession::Finder PointCloudSteelSession::finder(const AppCommandState&) const {
  return [&sections = TablesOf(standard_).sections](const Vec3& at, const pointcloud::PointsNear& pointsNear) -> std::any {
    return pointcloud::FindSteel(at, sections, {}, pointsNear);
  };
}

std::string PointCloudSteelSession::take(const AppCommandState&, std::any found, const Vec3&) {
  auto steel = std::any_cast<pointcloud::ScannedSteel>(std::move(found));
  if (!steel.ok) {
    const bool european = standard_ == SteelStandard::European;
    return std::string("no ") + (european ? "European HE or IPE" : "AISC steel") +
           " shape that fits the scan was found there. Click a face of the member, away from its connections, where at least two of its sides were scanned and more than 2 feet of its length. " +
           (european ? "Channels, angles and tube are only in the American tables: TABLES AISC." : "For European HE and IPE shapes, use TABLES EUROPEAN.");
  }
  steel_ = std::move(steel);
  type_ = "Auto";
  size_.clear();
  return {};
}

std::optional<pointcloud::SteelFit> PointCloudSteelSession::chosenFit() const {
  if (!size_.empty()) {
    for (const pointcloud::SteelFit& f : steel_.fits)
      if (shapeOf(f).name == size_)
        return f;
    const auto shape = static_cast<std::size_t>(FindStandardSteelShape(size_, standard_) - StandardSteelShapes(standard_).data());
    auto fit = pointcloud::FitSteelSection(steel_, TablesOf(standard_).sections[shape]);
    if (fit)
      fit->shape = shape;
    return fit;
  }
  for (const pointcloud::SteelFit& f : steel_.fits)
    if (isType(shapeOf(f)))
      return withUsualWall(f);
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
    addRow(what, sizeText(standard) + " for this size; only one side was scanned");
  else
    addRow(what, sizeText(middle(high) - middle(low)) + " measured, " + sizeText(standard) + " for this size");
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
  const StandardSteelShape& shape = shapeOf(*fit);
  drawnSize_ = shape.name;
  const ScanShapeSquare squared = square(st);
  const pointcloud::SteelPlace scanned = pointcloud::PlaceOf(steel_, *fit);
  const pointcloud::SteelPlace drawn = squared.on ? pointcloud::SquareSteel(scanned, squared.tolerance) : scanned;
  const Vec3 along = Sub(drawn.to, drawn.from);
  const double length = Length(along);
  // An L, an M, an S, an H, an I: said by their letters.
  review_.title = (std::string("LMSHI").find(shape.name.front()) != std::string::npos ? "an " : "a ") + shape.name + " " + FormatLinear(length, st.displayLinearPrecision) + " long";

  std::vector<double> off;
  for (std::size_t i = 0; i + 2 < steel_.points.size(); i += 3)
    off.push_back(pointcloud::DistanceToSteel(TablesOf(standard_).sections[fit->shape], drawn, PointAt(steel_.points, i / 3)));
  addRow("Off the scan", OffTheScan(st, off));
  addSizeRow("Depth", shape.depth, false, TablesOf(standard_).sections[fit->shape], scanned);
  addSizeRow("Width", shape.width, true, TablesOf(standard_).sections[fit->shape], scanned);
  if (shape.family == SteelFamily::Tube)
    addRow("Wall", sizeText(shape.web) + ". It cannot be seen from outside; choose the size if you know it");
  std::string others;
  int named = 0;
  for (const pointcloud::SteelFit& f : steel_.fits)
    if (f.shape != fit->shape && !SameOutside(shapeOf(f), shape) && f.score > 0.93 * steel_.fits.front().score && named < 5) {
      others += (others.empty() ? "" : ", ") + shapeOf(f).name;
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

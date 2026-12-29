#include "pointcloud/CadPointCloudPipes.hpp"

#include "CadCommandsInternal.hpp"
#include "GoSurvey/Document/cadpiperun.hpp"
#include "GoSurvey/PointCloud/PipeSquare.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>
#include <GoSurvey/Document/StandardPipeParts.hpp>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <memory>
#include <numeric>
#include <utility>

using namespace scanshape;
using ray3d::Add;
using ray3d::Dot;
using ray3d::Length;
using ray3d::Normalize;
using ray3d::Scale;
using ray3d::Sub;
using ray3d::Vec3;

namespace {

/// How far each way a pipe is followed for the flange on it, in feet.
constexpr double kFlangeReach = 3.0;

/// The ones there are any of: "2 bends and 1 flange".
struct Count {
  int n;
  const char *one, *many;
};
std::string Listed(std::initializer_list<Count> counts) {
  std::string text;
  for (const Count& c : counts)
    if (c.n > 0)
      text += (text.empty() ? "" : " and ") + Counted(c.n, c.one, c.many);
  return text;
}

const CadPipeNpsEntry& NearestSize(double odIn) {
  return *std::min_element(std::begin(kCadPipeNpsTable), std::end(kCadPipeNpsTable),
                           [&](const CadPipeNpsEntry& a, const CadPipeNpsEntry& b) {
                             return std::fabs(a.odIn - odIn) < std::fabs(b.odIn - odIn);
                           });
}

double DistanceToPiece(const Vec3& p, const Vec3& a, const Vec3& b, const brep::SweepSegment& piece) {
  if (!piece.arc)
    return Length(Sub(p, NearestOn(a, b, p)));
  const Vec3 from = Sub(a, piece.centre), at = Sub(p, piece.centre);
  const double out = Dot(at, piece.normal), radius = Length(from);
  const Vec3 flat = Sub(at, Scale(piece.normal, out));
  const double turn = std::atan2(Dot(ray3d::Cross(from, flat), piece.normal), Dot(from, flat));
  if (turn >= 0.0 && turn <= piece.sweep)
    return std::hypot(Length(flat) - radius, out);
  return std::min(Length(Sub(p, a)), Length(Sub(p, b)));
}

/// How far each of \p points, x,y,z of the scan, is from \p drawn. Empty when it cannot be drawn.
std::vector<double> OffRun(const CadPipeRun& drawn, const std::vector<double>& points) {
  std::vector<double> off;
  brep::SweepPath path;
  double radius = 0.0;
  Vec3 start, end;
  if (!CadBuildPipeRunSweepPath(drawn, &path, &radius, &start, &end))
    return off;
  for (std::size_t i = 0; i + 2 < points.size(); i += 3) {
    const Vec3 p = PointAt(points, i / 3);
    double nearest = std::numeric_limits<double>::infinity();
    for (std::size_t k = 0; k < path.segments.size(); ++k)
      nearest = std::min(nearest, DistanceToPiece(p, path.points[k], path.points[k + 1], path.segments[k]));
    off.push_back(std::fabs(nearest - radius));
  }
  return off;
}

/// \p trace as it was scanned, not squared up.
CadPipeRun ScannedRun(const pipetrace::Trace& trace, const std::string& size) {
  CadPipeRun run;
  run.exactBends = true;
  run.nominalSize = size;
  run.measuredOdIn = 24.0 * trace.radius;
  if (trace.bendRadius > 0.0)
    run.bendRadiusFt = std::max(trace.bendRadius, 1.1 * trace.radius);
  for (const Vec3& p : trace.route)
    run.vertsXyz.insert(run.vertsXyz.end(), {p.x, p.y, p.z});
  return run;
}

}  // namespace

void RunPointCloudPipe(AppCommandState& st, const std::string&, std::vector<std::string>& log) {
  Start(st, std::make_unique<stepengine::PointCloudPipeSession>(false), log);
}

void RunPointCloudFlange(AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
  const std::string word = StringUtil::toLowerAsciiCopy(StringUtil::trimCopy(args));
  if (word == "flange" || word == "nozzle") {
    st.pointCloudFlangeNozzle = word == "nozzle";
  } else if (!word.empty()) {
    log.push_back("POINTCLOUDFLANGE - use POINTCLOUDFLANGE [FLANGE|NOZZLE].");
    return;
  }
  Start(st, std::make_unique<stepengine::PointCloudPipeSession>(true), log);
}

namespace stepengine {

PointCloudPipeSession::PointCloudPipeSession(bool part)
    : ScanShapeSession(part ? ScanShapeTool{"POINTCLOUDFLANGE", "Flange from Point Cloud", "click a scanned flange, or the pipe next to it", "",
                                            "Following the pipe"}
                            : ScanShapeTool{"POINTCLOUDPIPE", "Pipe from Point Cloud", "click a scanned pipe",
                                            "It is followed both ways, through its bends.", "Following the pipe"}),
      part_(part) {}

std::vector<ScanShapeOption> PointCloudPipeSession::options(const AppCommandState& st) const {
  std::vector<ScanShapeOption> all;
  if (part_)
    all.push_back({"", "Place a", "Flange: a weld-neck flange. Nozzle: the same with a length of neck, for the side of a tank or vessel.",
                   {"Flange", "Nozzle"}, st.pointCloudFlangeNozzle ? "Nozzle" : "Flange"});
  else
    all.push_back({"FLANGES", "Add the flanges on it", "Puts a standard weld-neck flange wherever the scan has one on the pipe.",
                   {"ON", "OFF"}, st.pointCloudPipeFlanges ? "ON" : "OFF"});
  ScanShapeOption size{"SIZE", "Size", "The standard size nearest to what was measured. Choose another one for insulated pipe.", {"Auto"}, nominalSize_, true};
  for (const CadPipeNpsEntry& entry : kCadPipeNpsTable)
    size.choices.push_back(CadPipeNpsLabel(entry.nps));
  all.push_back(std::move(size));
  all.push_back({"CLASS", "Flange class", "The pressure class of the flanges, by how wide they are. Choose another one if that is wrong.",
                 {"Auto", "150", "300"},
                 pressureClass_ == CadPipePressureClass::CS150 ? "150" : pressureClass_ == CadPipePressureClass::CS300 ? "300" : "", true});
  return all;
}

ScanShapeSquare PointCloudPipeSession::square(const AppCommandState& st) const {
  ScanShapeSquare s = ScanShapeSession::square(st);
  s.tip = "Off: drawn exactly as scanned.\nOn: straights this close to level or plumb, and bends this close to 45 or 90\n"
          "degrees, are drawn as if they were, at the standard size and with standard elbows. The rest stays as scanned.\n"
          "The report counts by it as well.";
  return s;
}

bool PointCloudPipeSession::setOption(AppCommandState& st, const std::string& word, const std::string& value) {
  if (word.empty()) {
    st.pointCloudFlangeNozzle = value == "nozzle";
  } else if (word == "flanges") {
    st.pointCloudPipeFlanges = value == "on";
  } else if (word == "size") {
    const CadPipeNpsEntry* size = value == "auto" ? nullptr : CadPipeNpsFind(value);
    if (!size && value != "auto")
      return false;
    size_ = size ? CadPipeNpsLabel(size->nps) : std::string();
  } else if (value == "auto" || value == "150" || value == "300") {
    class_ = value == "150" ? CadPipePressureClass::CS150 : value == "300" ? CadPipePressureClass::CS300 : CadPipePressureClass::None;
  } else {
    return false;
  }
  return true;
}

ScanShapeSession::Finder PointCloudPipeSession::finder(const AppCommandState&) const {
  pipetrace::Settings settings;
  // From half the smallest size to a little over the largest.
  settings.smallestRadius = 0.4 * std::begin(kCadPipeNpsTable)->odIn / 12.0;
  settings.largestRadius = 0.55 * std::prev(std::end(kCadPipeNpsTable))->odIn / 12.0;
  if (part_)
    settings.longest = kFlangeReach;
  return [settings](const Vec3& at, const pointcloud::PointsNear& pointsNear) -> std::any { return pipetrace::TracePipe(at, settings, pointsNear); };
}

std::string PointCloudPipeSession::take(const AppCommandState& st, std::any found, const Vec3& clicked) {
  auto trace = std::any_cast<pipetrace::Trace>(std::move(found));
  if (!trace.ok)
    return "no pipe was found there. Click a pipe of 1/2 to 24 inches that was scanned at least a third of the way round.";
  if (part_ && trace.collars.empty())
    return "there is a pipe there, but no flange within " + FormatLinear(kFlangeReach, st.displayLinearPrecision) + " of where you clicked.";
  // A cage or a bundle can pass for a pipe at every place along it, and still be none.
  if (const std::vector<double> off = OffRun(ScannedRun(trace, CadPipeNpsLabel(NearestSize(24.0 * trace.radius).nps)), trace.onPipe);
      std::accumulate(off.begin(), off.end(), 0.0) > 0.08 * trace.radius * static_cast<double>(off.size()))
    return "what is there is round, but too uneven for a pipe. Click a pipe where nothing else is close to it.";
  trace_ = std::move(trace);
  clicked_ = clicked;
  size_.clear();
  class_ = CadPipePressureClass::None;
  return {};
}

bool PointCloudPipeSession::place(AppCommandState& st, std::string* why) {
  return CadPipePlaceFittedRun(st, placed_, part_ ? "Flange from a point cloud" : "Pipe from a point cloud", why);
}

void PointCloudPipeSession::makeReview(const AppCommandState& st) {
  placed_ = {};
  pressureClass_ = CadPipePressureClass::None;
  const double measured = 24.0 * trace_.radius;  // inches across
  const CadPipeNpsEntry& size = size_.empty() ? NearestSize(measured) : *CadPipeNpsFind(size_);
  nominalSize_ = CadPipeNpsLabel(size.nps);
  if (part_)
    reviewPart(st);
  else
    reviewRun(st);
  addRow("Diameter", Text("%.2f in measured, %.2f in for %s pipe", measured, size.odIn, nominalSize_.c_str()));

  std::vector<CadSolidPtr> solids;
  for (const CadPipeRun& pipe : placed_.pipes)
    if (!CadBuildPipeRunSolids(pipe, &solids) && review_.why.empty())
      review_.why = "two bends are too close together to draw at this size";
  for (const CadPipeElbowSpot& elbow : placed_.elbows) {
    CadPipeRun bend;  // outlined as pipe bent the same way
    bend.exactBends = true;
    bend.nominalSize = nominalSize_;
    bend.bendRadiusFt = elbow.takeout / std::tan(0.5 * std::acos(std::clamp(Dot(elbow.in, elbow.out), -1.0, 1.0)));
    for (const Vec3& p : {Sub(elbow.corner, Scale(elbow.in, elbow.takeout)), elbow.corner, Add(elbow.corner, Scale(elbow.out, elbow.takeout))})
      bend.vertsXyz.insert(bend.vertsXyz.end(), {p.x, p.y, p.z});
    (void)CadBuildPipeRunSolids(bend, &solids);
  }
  for (const CadSolidPtr& solid : solids)
    AddEdges(solid, &preview_);
  for (const CadPipeFlangeSpot& spot : placed_.flanges) {
    const StandardFlangeSize flange = StandardFlange(nominalSize_, pressureClass_);
    AddCircle(spot.face, spot.facing, 0.5 * flange.diameter, &preview_);
    AddCircle(Sub(spot.face, Scale(spot.facing, spot.length)), spot.facing, 0.5 * size.odIn / 12.0, &preview_);
  }
}

/// The standard flange nearest to one of some width.
struct PointCloudPipeSession::FlangeFit {
  StandardFlangeSize size;
  CadPipePressureClass pressureClass = CadPipePressureClass::None;  ///< None: none is about that wide
};

PointCloudPipeSession::FlangeFit PointCloudPipeSession::fitFlange(double diameter) const {
  FlangeFit best;
  // A class that was chosen may be farther off; a clamp or a ring on a run still is no flange.
  double off = class_ == CadPipePressureClass::None ? 0.12 * diameter
               : part_                              ? std::numeric_limits<double>::infinity()
                                                    : 0.25 * diameter;
  for (const CadPipePressureClass c : {CadPipePressureClass::CS150, CadPipePressureClass::CS300}) {
    if (class_ != CadPipePressureClass::None && c != class_)
      continue;
    const StandardFlangeSize size = StandardFlange(nominalSize_, c);
    if (!size.flange.empty() && std::fabs(size.diameter - diameter) <= off) {
      off = std::fabs(size.diameter - diameter);
      best = {size, c};
    }
  }
  return best;
}

/// How far \p points, x,y,z of the scan, are from \p drawn.
void PointCloudPipeSession::addFitRow(const AppCommandState& st, const CadPipeRun& drawn, const std::vector<double>& points) {
  if (const std::vector<double> off = OffRun(drawn, points); !off.empty())
    addRow("Off the scan", OffTheScan(st, off));
}

/// The straight of \p route nearest \p p.
std::size_t NearestStraight(const std::vector<Vec3>& route, const Vec3& p) {
  std::size_t leg = 0;
  double nearest = std::numeric_limits<double>::infinity();
  for (std::size_t i = 0; i + 1 < route.size(); ++i)
    if (const double off = Length(Sub(p, NearestOn(route[i], route[i + 1], p))); off < nearest)
      nearest = off, leg = i;
  return leg;
}

/// The flanges for the collars on a run.
struct PointCloudPipeSession::FlangeSpots {
  std::vector<CadPipeFlangeSpot> spots;
  int noFit = 0, otherClass = 0;  ///< collars left out
};

/// Puts their faces on \p route, which is the run as it will be drawn. One at an end closes the pipe there.
PointCloudPipeSession::FlangeSpots PointCloudPipeSession::findFlanges(std::vector<Vec3>* route) {
  FlangeSpots found;
  for (const pipetrace::Collar& collar : trace_.collars) {
    const FlangeFit fit = fitFlange(2.0 * collar.radius);
    if (fit.pressureClass == CadPipePressureClass::None) {
      ++found.noFit;
      continue;
    }
    if (pressureClass_ != CadPipePressureClass::None && fit.pressureClass != pressureClass_) {
      ++found.otherClass;
      continue;
    }
    pressureClass_ = fit.pressureClass;
    const Vec3 axis = Normalize(Sub(collar.to, collar.from)), middle = Scale(Add(collar.from, collar.to), 0.5);
    const auto add = [&](const Vec3& face, const Vec3& facing) {
      found.spots.push_back({fit.size.flange, face, facing, fit.size.flangeLength});
    };
    const double nearEnd = 1.5 * trace_.radius + Length(Sub(collar.to, collar.from));
    bool atEnd = false;
    for (const bool last : {false, true}) {
      Vec3& tip = last ? route->back() : route->front();
      const Vec3 before = last ? (*route)[route->size() - 2] : (*route)[1], out = Normalize(Sub(tip, before));
      if (Length(Sub(middle, tip)) > nearEnd || std::fabs(Dot(axis, out)) < 0.99)
        continue;
      const Vec3 face = Dot(axis, out) > 0.0 ? collar.to : collar.from;
      tip = Add(before, Scale(out, Dot(Sub(face, before), out)));
      add(tip, out);
      atEnd = true;
    }
    if (!atEnd) {  // two of them, face to face
      const std::size_t leg = NearestStraight(*route, middle);
      const Vec3 way = Normalize(Sub((*route)[leg + 1], (*route)[leg]));
      const Vec3 face = Add((*route)[leg], Scale(way, Dot(Sub(middle, (*route)[leg]), way)));
      add(face, way);
      add(face, Scale(way, -1.0));
    }
  }
  return found;
}

void PointCloudPipeSession::reviewRun(const AppCommandState& st) {
  const double tolerance = st.pointCloudSquareTolerance;
  std::vector<Vec3> route = trace_.route;
  const bool squared = st.pointCloudSquareUp && pipesquare::SquareUp(trace_.route, tolerance, &route);

  FlangeSpots found;
  if (st.pointCloudPipeFlanges)
    found = findFlanges(&route);

  CadPipeRun run;
  run.exactBends = true;
  run.nominalSize = nominalSize_;
  run.pressureClassTag = std::string(CadPipePressureClassTag(pressureClass_));
  for (const Vec3& p : route)
    run.vertsXyz.insert(run.vertsXyz.end(), {p.x, p.y, p.z});
  double standard = 0.0;
  (void)CadPipeNominalOdFeet(run.nominalSize, &standard);
  const double measured = 2.0 * trace_.radius;
  // Squared up, it is standard pipe, unless it is so far off that it is something else, such as insulated. A size that was
  // chosen says what it is.
  const bool standardSize = st.pointCloudSquareUp && (!size_.empty() || std::fabs(measured - standard) <= 0.08 * standard);
  if (!standardSize)
    run.measuredOdIn = 12.0 * measured;
  // A 90's centre to end is its radius. Under 1", that is more than one and a half times the size.
  const double longRadius = StandardElbow(run.nominalSize, CadPipePartType::Elbow90).centreToEnd;
  if (st.pointCloudSquareUp)
    run.bendRadiusFt = longRadius;
  else if (trace_.bendRadius > 0.0)
    run.bendRadiusFt = std::max(trace_.bendRadius, 1.1 * trace_.radius);
  // Elbows turn exactly 45 or 90 degrees and have the standard diameter.
  const bool elbows = squared && standardSize;
  placed_ = CadPipeCutForFittings(run, found.spots, elbows);
  if (placed_.pipes.empty() && placed_.elbows.empty())
    review_.why = "the flanges leave no pipe between them; turn them off";

  const int elbowCount = static_cast<int>(placed_.elbows.size()), bends = static_cast<int>(route.size()) - 2 - elbowCount;
  const int flanges = static_cast<int>(placed_.flanges.size());
  double length = 0.0;
  (void)CadPipeRunLength(placed_.whole, &length);
  review_.title = "a " + run.nominalSize + " pipe " + FormatLinear(length, st.displayLinearPrecision) + " long";
  if (elbowCount + bends + flanges > 0)
    review_.title += ", with " + Listed({{elbowCount, "elbow", "elbows"}, {bends, "bend", "bends"}, {flanges, "flange", "flanges"}});
  addFitRow(st, placed_.whole, trace_.onPipe);
  const pipesquare::OffSquare off = pipesquare::MeasureOffSquare(trace_.route, tolerance);
  const auto worst = [&](const char* what, const pipesquare::OffSquare::Worst& w, const char* one, const char* many) {
    if (w.count > 0)
      addRow(what, Counted(w.count, one, many) + Text(", %.2f degrees off at worst", w.degrees));
  };
  worst("Level", off.level, "straight", "straights");
  worst("Plumb", off.plumb, "straight", "straights");
  worst("At 45 degrees", off.diagonal, "straight", "straights");
  worst("45 and 90", off.bends, "bend", "bends");
  if (off.sloped.count > 0)
    addRow("Kept sloping", Counted(off.sloped.count, "straight", "straights") + Text(", up to %.2f degrees from level or plumb", off.sloped.degrees));
  if (off.slight.count > 0)
    addRow("Nearly straight", Counted(off.slight.count, "joint turns", "joints turn") + Text(" a little, by %.2f degrees at most", off.slight.degrees));
  if (off.oddBends.count > 0)
    addRow("Kept as bent", Counted(off.oddBends.count, "bend", "bends") + Text(", up to %.2f degrees from 45 or 90", off.oddBends.degrees));
  if (st.pointCloudSquareUp && !squared)
    addRow("Square up", "not possible, as a straight is too short; the route is as scanned");
  if (trace_.bendRadius > 0.0)
    addRow("Bend radius", Text("%.1f in measured, %.1f in for a long-radius elbow", 12.0 * trace_.bendRadius,
                            12.0 * longRadius));
  if (elbowCount > 0)
    addRow("Elbows", std::to_string(elbowCount) + " long radius, butt weld");
  if (placed_.closedJoints > 0)
    addRow("Closed up", Counted(placed_.closedJoints, "joint", "joints") + " at an elbow, " +
                            FormatLinear(placed_.mostClosed, st.displayLinearPrecision) + " at most");
  if (elbows) {
    // Two straights that both slope can turn by a little more or less than the standard angle.
    const int unevenBends = pipesquare::MeasureOffSquare(route, tolerance).bends.count - elbowCount - placed_.bendsWithoutRoom;
    if (const std::string bent = Listed({{placed_.bendsWithoutRoom, "bend without room for an elbow", "bends without room for an elbow"},
                                         {unevenBends, "bend not exactly 45 or 90 degrees", "bends not exactly 45 or 90 degrees"}});
        !bent.empty())
      addRow("Left as bent pipe", bent);
  } else if (squared && off.bends.count > 0) {
    addRow("Left as bent pipe", "all bends, as the pipe is not of standard diameter");
  }
  if (flanges > 0)
    addRow("Flanges", std::to_string(flanges) + " of class " + (pressureClass_ == CadPipePressureClass::CS300 ? "300" : "150"));
  if (const std::string left = Listed({{found.noFit, "collar as wide as no standard flange", "collars as wide as no standard flange"},
                                       {found.otherClass, "flange of another class", "flanges of another class"},
                                       {placed_.flangesWithoutRoom, "flange without room", "flanges without room"}});
      !left.empty())
    addRow("Left out", left);
}

void PointCloudPipeSession::reviewPart(const AppCommandState& st) {
  // The one nearest the click. It belongs to the pipe on that side of it, or to the only pipe there is.
  const auto middleOf = [](const pipetrace::Collar& c) { return Scale(Add(c.from, c.to), 0.5); };
  const pipetrace::Collar collar = *std::min_element(trace_.collars.begin(), trace_.collars.end(), [&](const auto& a, const auto& b) {
    return Length(Sub(middleOf(a), clicked_)) < Length(Sub(middleOf(b), clicked_));
  });
  Vec3 back = collar.from, front = collar.to;
  const auto pipeBeyond = [&](const Vec3& face, const Vec3& other) {
    const Vec3 out = Normalize(Sub(face, other));
    return std::max(Dot(Sub(trace_.route.front(), face), out), Dot(Sub(trace_.route.back(), face), out)) > 1.5 * trace_.radius;
  };
  const bool clickedInFront = Dot(Sub(clicked_, middleOf(collar)), Sub(front, back)) > 0.0;
  if (pipeBeyond(front, back) && (clickedInFront || !pipeBeyond(back, front)))
    std::swap(back, front);
  Vec3 facing = Normalize(Sub(front, back));
  // With pipe beyond it there are two flanges, and the face is between them.
  const bool pair = pipeBeyond(front, back);
  const Vec3 face = pair ? middleOf(collar) : front;
  const std::vector<Vec3> scanned{Sub(face, facing), face};
  if (std::vector<Vec3> square; st.pointCloudSquareUp && pipesquare::SquareUp(scanned, st.pointCloudSquareTolerance, &square))
    facing = Normalize(Sub(square[1], square[0]));

  const FlangeFit fit = fitFlange(2.0 * collar.radius);
  const char* kind = st.pointCloudFlangeNozzle ? "nozzle" : "flange";
  review_.title = std::string("a ") + nominalSize_ + " " + kind;
  if (fit.pressureClass == CadPipePressureClass::None) {
    review_.why = "no standard " + nominalSize_ + " flange is about that wide; choose its size and class";
  } else {
    pressureClass_ = fit.pressureClass;
    review_.title += fit.pressureClass == CadPipePressureClass::CS150 ? ", class 150" : ", class 300";
    placed_.flanges.push_back(st.pointCloudFlangeNozzle ? CadPipeFlangeSpot{fit.size.nozzle, face, facing, fit.size.nozzleLength}
                                                        : CadPipeFlangeSpot{fit.size.flange, face, facing, fit.size.flangeLength});
  }
  addRow("Rim", Text("%.2f in across measured", 24.0 * collar.radius) +
                 (fit.size.flange.empty() ? std::string() : Text(", %.2f in for this class", 12.0 * fit.size.diameter)));
  if (st.pointCloudFlangeNozzle && !placed_.flanges.empty())
    addRow("Neck", Text("%.1f in from the face, as nozzles are made", 12.0 * fit.size.nozzleLength));
  addRow("Joint", pair ? "two flanges; this is the one clicked" : "one flange with nothing on its face");
  review_.report.push_back(SlopeRow(Sub(front, back), st.pointCloudSquareTolerance));
  // Against the straight it is on, along the way the part faces.
  const std::size_t leg = NearestStraight(trace_.route, face);
  const double toCorner = std::max(-Dot(Sub(trace_.route[leg], face), facing), -Dot(Sub(trace_.route[leg + 1], face), facing));
  const double length = std::clamp(toCorner - trace_.bendRadius, trace_.radius, 1.0);  // of the pipe looked at, in feet
  const Vec3 behind = Sub(face, Scale(facing, length));
  CadPipeRun neck;
  neck.exactBends = true;
  neck.nominalSize = nominalSize_;
  neck.measuredOdIn = 24.0 * trace_.radius;
  neck.vertsXyz = {behind.x, behind.y, behind.z, face.x, face.y, face.z};
  std::vector<double> beside;
  for (std::size_t i = 0; i + 2 < trace_.onPipe.size(); i += 3) {
    const Vec3 p = PointAt(trace_.onPipe, i / 3);
    const double back = -Dot(Sub(p, face), facing);
    if (back >= 0.0 && back <= length && Length(Sub(p, NearestOn(behind, face, p))) < 1.5 * trace_.radius)
      beside.insert(beside.end(), {p.x, p.y, p.z});
  }
  addFitRow(st, neck, beside);
}

}  // namespace stepengine

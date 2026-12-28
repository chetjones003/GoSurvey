#include "pointcloud/CadPointCloudPipes.hpp"

#include "CadCommandsInternal.hpp"
#include "GoSurvey/Document/cadpiperun.hpp"
#include "GoSurvey/PointCloud/PipeSquare.hpp"
#include "alignment/CadAlignmentCommands.hpp"  // ActiveProjectPointsReadOnly
#include "engine/StepEngine.hpp"
#include "pointcloud/CadPointCloudTargets.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>
#include <GoSurvey/Document/StandardPipeParts.hpp>

#include <algorithm>
#include <cmath>
#include <deque>
#include <initializer_list>
#include <limits>
#include <memory>
#include <sstream>
#include <thread>
#include <unordered_map>
#include <utility>

using namespace pointcloudcmd;
using ray3d::Add;
using ray3d::Dot;
using ray3d::Length;
using ray3d::Normalize;
using ray3d::Scale;
using ray3d::Sub;
using ray3d::Vec3;

namespace {

using PipeJob = AppCommandState::PointCloudPipeAsync;

/// How far each way a pipe is followed for the flange on it, in feet.
constexpr double kFlangeReach = 3.0;

template <class... Args>
std::string Text(const char* fmt, Args... args) {
  char buf[256];
  PrintRounded(buf, sizeof(buf), fmt, args...);
  return buf;
}

std::string Counted(int n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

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

/// The points of the scans near a place, over and over for places close together: the leaves read last are kept.
class ScanNear {
 public:
  explicit ScanNear(PipeJob* job) : job_(job) {}

  bool open() {
    for (const auto& pc : job_->clouds) {
      sources_.push_back({pc, {}});
      if (!OpenShown(*pc, &sources_.back().cache, &job_->error))
        return false;
    }
    return true;
  }

  bool operator()(const Vec3& centre, double radius, std::vector<double>* xyz) {
    for (std::size_t s = 0; s < sources_.size(); ++s) {
      if (job_->stopped())
        return false;
      const Source& source = sources_[s];
      const pointcloud::Placement& place = source.cloud->placement;
      double c[3] = {centre.x, centre.y, centre.z}, reach = radius;
      if (!place.isIdentity()) {
        if (!place.toCache(centre.x, centre.y, centre.z, c) || !(place.scale() > 0.0))
          continue;
        reach = radius / place.scale();
      }
      for (const std::int32_t leaf : pointcloud::QueryLeavesNearPoint(source.cache.octree, c[0], c[1], c[2], reach)) {
        const std::vector<double>* points = read(s, leaf);
        if (!points) {
          job_->error = "the scan's cache could not be read.";
          return false;
        }
        for (std::size_t i = 0; i + 2 < points->size(); i += 3) {
          const double* p = points->data() + i;
          const double dx = p[0] - centre.x, dy = p[1] - centre.y, dz = p[2] - centre.z;
          if (dx * dx + dy * dy + dz * dz <= radius * radius)
            xyz->insert(xyz->end(), p, p + 3);
        }
      }
    }
    return true;
  }

 private:
  struct Source {
    std::shared_ptr<const CadPointCloud> cloud;
    pointcloudcache::OpenCache cache;
  };
  static constexpr std::size_t kMostKept = 30'000'000;  ///< coordinates, 240 MB

  const std::vector<double>* read(std::size_t source, std::int32_t leaf) {
    const std::uint64_t key = (static_cast<std::uint64_t>(source) << 32) | static_cast<std::uint32_t>(leaf);
    if (const auto it = leaves_.find(key); it != leaves_.end())
      return &it->second;
    std::vector<double> xyz;
    std::vector<float> colors, intensity;
    if (!pointcloudcache::ReadLeafPoints(sources_[source].cache, leaf, xyz, colors, intensity))
      return nullptr;
    sources_[source].cloud->placement.mapToDrawing(xyz);
    job_->pointsRead += static_cast<std::int64_t>(xyz.size() / 3);
    kept_ += xyz.size();
    while (kept_ > kMostKept && !order_.empty()) {
      const auto oldest = leaves_.find(order_.front());
      kept_ -= oldest->second.size();
      leaves_.erase(oldest);
      order_.pop_front();
    }
    order_.push_back(key);
    return &(leaves_[key] = std::move(xyz));
  }

  PipeJob* job_;
  std::vector<Source> sources_;
  std::unordered_map<std::uint64_t, std::vector<double>> leaves_;
  std::deque<std::uint64_t> order_;  ///< of the leaves, oldest first
  std::size_t kept_ = 0;
};

const CadPipeNpsEntry& NearestSize(double odIn) {
  return *std::min_element(std::begin(kCadPipeNpsTable), std::end(kCadPipeNpsTable),
                           [&](const CadPipeNpsEntry& a, const CadPipeNpsEntry& b) {
                             return std::fabs(a.odIn - odIn) < std::fabs(b.odIn - odIn);
                           });
}

/// The place on the straight from \p a to \p b that is nearest \p p.
Vec3 NearestOn(const Vec3& a, const Vec3& b, const Vec3& p) {
  const Vec3 ab = Sub(b, a);
  return Add(a, Scale(ab, std::clamp(Dot(Sub(p, a), ab) / Dot(ab, ab), 0.0, 1.0)));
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

/// The outline of a solid, two points a segment.
void AddEdges(const CadSolidPtr& solid, std::vector<double>* out) {
  constexpr double kWithin = 0.01;
  std::vector<double> segments;
  brep::Problem why = brep::Problem::Ok;
  if (solid && brep::TessellateEdges(*solid, kWithin, &segments, &why))
    out->insert(out->end(), segments.begin(), segments.end());
}

void AddCircle(const Vec3& centre, const Vec3& axis, double radius, std::vector<double>* out) {
  constexpr int kSides = 32;
  const Vec3 u = Normalize(ray3d::Cross(std::fabs(axis.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0}, axis)), v = ray3d::Cross(axis, u);
  const auto at = [&](int side) {
    const double a = 2.0 * cadpiperun_detail::kPi * side / kSides;
    return Add(centre, Add(Scale(u, radius * std::cos(a)), Scale(v, radius * std::sin(a))));
  };
  for (int side = 0; side < kSides; ++side) {
    const Vec3 a = at(side), b = at(side + 1);
    out->insert(out->end(), {a.x, a.y, a.z, b.x, b.y, b.z});
  }
}

bool MayAddPipe(const AppCommandState& st, const char* verb, std::vector<std::string>& log) {
  const auto refuse = [&](const char* why) {
    log.push_back(std::string(verb) + " - " + why);
    return false;
  };
  if (st.activeSpaceIndex != kModelSpaceIndex)
    return refuse("switch to model space first.");
  if (ActiveProjectPointsReadOnly(st))
    return refuse("the project is read-only; nothing was changed.");
  if (std::fabs(FeetPerUnit(st) - 1.0) > 1e-3)
    return refuse("pipe is drawn in feet, and this drawing is not. Set its units to feet in Drawing Settings, and attach the scan in feet.");
  if (TargetClouds(st).empty())
    return refuse("there is no visible point cloud in this drawing.");
  return true;
}

void Start(AppCommandState& st, bool part, std::vector<std::string>& log) {
  if (!MayAddPipe(st, part ? "POINTCLOUDFLANGE" : "POINTCLOUDPIPE", log))
    return;
  if (st.active != CadCommandKind::None)
    stepengine::CancelActiveSession(st, log);
  auto session = std::make_unique<stepengine::PointCloudPipeSession>(part);
  const std::string prompt = session->currentStep(st).prompt;
  stepengine::BeginSession(st, std::move(session), true);
  log.push_back(prompt);
}

bool ReadYesNo(const std::string& word, bool* value) {
  if (word != "on" && word != "off")
    return false;
  *value = word == "on";
  return true;
}

}  // namespace

void RunPointCloudPipe(AppCommandState& st, const std::string&, std::vector<std::string>& log) { Start(st, false, log); }

void RunPointCloudFlange(AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
  const std::string word = StringUtil::toLowerAsciiCopy(StringUtil::trimCopy(args));
  if (word == "flange" || word == "nozzle") {
    st.pointCloudFlangeNozzle = word == "nozzle";
  } else if (!word.empty()) {
    log.push_back("POINTCLOUDFLANGE - use POINTCLOUDFLANGE [FLANGE|NOZZLE].");
    return;
  }
  Start(st, true, log);
}

const ScannedPipeReview* PointCloudPipeInReview(const AppCommandState& st) {
  const auto* session = st.sessionAs<stepengine::PointCloudPipeSession>();
  return session ? session->review() : nullptr;
}

const std::vector<double>* PointCloudPipePreview(const AppCommandState& st) {
  const auto* session = st.sessionAs<stepengine::PointCloudPipeSession>();
  return session ? session->preview() : nullptr;
}

void TickPointCloudPipe(AppCommandState& st, std::vector<std::string>& log) {
  if (!st.pointCloudPipeAsync || !st.pointCloudPipeAsync->done.load(std::memory_order_acquire))
    return;
  const std::unique_ptr<PipeJob> run = std::move(st.pointCloudPipeAsync);
  run->thread.join();
  auto* session = st.sessionAs<stepengine::PointCloudPipeSession>();
  if (!session)
    return;  // the command ended meanwhile
  std::string why = run->error;
  if (run->stopped())
    why = "cancelled.";
  else if (!StillShown(st, run->clouds))
    why = "the point cloud was changed meanwhile; click the pipe again.";
  else if (why.empty() && !run->trace.ok)
    why = "no pipe was found there. Click a pipe of 1/2 to 24 inches that was scanned at least a third of the way round.";
  if (!why.empty()) {
    log.push_back(std::string(session->verb()) + " - " + why);
    return;
  }
  session->found(st, std::move(run->trace), run->at, log);
}

namespace stepengine {

StepDescriptor PointCloudPipeSession::currentStep(const AppCommandState& st) const {
  std::string prompt = std::string(verb()) + " - ";
  if (st.pointCloudPipeAsync)
    prompt += "following the pipe...";
  else if (!trace_.ok)
    prompt += part_ ? "click a scanned flange, or the pipe next to it, or Enter to finish:"
                    : "click a scanned pipe, or Enter to finish:";
  else
    prompt += "Enter to place it, or click another [" + std::string(st.pointCloudPipeSquare ? "SCANNED" : "SQUARE") + "/TOLERANCE/SIZE/CLASS" +
              (part_ ? (st.pointCloudFlangeNozzle ? "/FLANGE" : "/NOZZLE") : (st.pointCloudPipeFlanges ? "/FLANGES OFF" : "/FLANGES ON")) + "]:";
  return StepDescriptor::Custom(prompt, StepClickRoute::SnappedPointPick, BlankEnterPolicy::Custom);
}

StepSubmitResult PointCloudPipeSession::onText(AppCommandState& st, const std::string& trimmedLine,
                                               std::vector<std::string>& log) {
  std::istringstream in(StringUtil::toLowerAsciiCopy(trimmedLine));
  std::string word, value, more;
  in >> word >> value >> more;
  double number = 0.0;
  if (!more.empty())
    word.clear();  // "SIZE 1 1/2" is not 1 inch
  if (word == "square" || word == "scanned") {
    st.pointCloudPipeSquare = word == "square";
  } else if (word == "tolerance" && ParseFiniteNumber(value, &number) && number > 0.0 && number <= 20.0) {
    st.pointCloudPipeTolerance = number;
  } else if (word == "flanges" && !part_ && ReadYesNo(value, &st.pointCloudPipeFlanges)) {
  } else if (part_ && (word == "flange" || word == "nozzle")) {
    st.pointCloudFlangeNozzle = word == "nozzle";
  } else if (word == "size" && value == "auto") {
    size_.clear();
  } else if (word == "size" && CadPipeNpsFind(value)) {
    size_ = CadPipeNpsLabel(CadPipeNpsFind(value)->nps);
  } else if (word == "class" && (value == "auto" || value == "150" || value == "300")) {
    class_ = value == "150" ? CadPipePressureClass::CS150 : value == "300" ? CadPipePressureClass::CS300 : CadPipePressureClass::None;
  } else {
    log.push_back(std::string(verb()) + " - use SQUARE or SCANNED, TOLERANCE <degrees, to 20>, SIZE <such as 4in>|AUTO, CLASS 150|300|AUTO, " +
                  (part_ ? "FLANGE or NOZZLE." : "FLANGES ON|OFF."));
    return StepSubmitResult::Handled;
  }
  if (trace_.ok) {
    makeReview(st);
    logReview(log);
  }
  log.push_back(currentStep(st).prompt);
  return StepSubmitResult::Handled;
}

StepSubmitResult PointCloudPipeSession::onBlankEnter(AppCommandState& st, std::vector<std::string>& log) {
  if (!trace_.ok) {
    onReset(st);
    return StepSubmitResult::Finished;
  }
  if (!MayAddPipe(st, verb(), log))
    return StepSubmitResult::Handled;
  std::string why = review_.why;
  if (!why.empty() || !CadPipePlaceFittedRun(st, placed_, part_ ? "Flange from a point cloud" : "Pipe from a point cloud", &why)) {
    log.push_back(std::string(verb()) + " - " + why + "; nothing was placed.");
    return StepSubmitResult::Handled;
  }
  log.push_back(std::string(verb()) + " - placed " + review_.title + ".");
  trace_ = {};
  log.push_back(currentStep(st).prompt);
  return StepSubmitResult::Handled;
}

void PointCloudPipeSession::onViewportPick(AppCommandState& st, const StepPickInput& pick, std::vector<std::string>& log) {
  if (!MayAddPipe(st, verb(), log) || !NoScanJobRunning(st, verb(), log))
    return;
  auto run = std::make_unique<PipeJob>();
  if (!pick.pickRay || !ScanPointUnder(st, *pick.pickRay, &run->at)) {
    log.push_back(std::string(verb()) + " - there is no scan point there.");
    return;
  }
  for (std::size_t i = 0; i < st.drawing.cadPointClouds.size(); ++i)
    if (const auto& pc = st.drawing.cadPointClouds[i]; pc && PointCloudVisible(st, i)) {
      if (pc->hasOutOfCoreCache())
        run->clouds.push_back(pc);
      else
        log.push_back(std::string(verb()) + " - a cloud without its .gscloud cache was left out; attach the scan again.");
    }
  if (run->clouds.empty())
    return;
  // From half the smallest size to a little over the largest.
  run->settings.smallestRadius = 0.4 * std::begin(kCadPipeNpsTable)->odIn / 12.0;
  run->settings.largestRadius = 0.55 * std::prev(std::end(kCadPipeNpsTable))->odIn / 12.0;
  if (part_)
    run->settings.longest = kFlangeReach;
  trace_ = {};
  log.push_back(std::string(verb()) + " - following the pipe...");
  run->thread = std::thread([job = run.get()] {
    ScanNear scan(job);
    if (scan.open())
      job->trace = pipetrace::TracePipe(job->at, job->settings, std::ref(scan));
    job->done.store(true, std::memory_order_release);
  });
  st.pointCloudPipeAsync = std::move(run);
}

void PointCloudPipeSession::onCancel(AppCommandState& st, std::vector<std::string>&) { onReset(st); }

void PointCloudPipeSession::onReset(AppCommandState& st) {
  trace_ = {};
  if (st.pointCloudPipeAsync)
    st.pointCloudPipeAsync->cancelRequested.store(true, std::memory_order_release);
}

void PointCloudPipeSession::found(AppCommandState& st, pipetrace::Trace trace, const ray3d::Vec3& clicked,
                                  std::vector<std::string>& log) {
  if (part_ && trace.collars.empty()) {
    log.push_back(std::string(verb()) + " - there is a pipe there, but no flange within " +
                  FormatLinear(kFlangeReach, st.displayLinearPrecision) + " of where you clicked.");
    return;
  }
  trace_ = std::move(trace);
  clicked_ = clicked;
  size_.clear();
  class_ = CadPipePressureClass::None;
  makeReview(st);
  logReview(log);
  log.push_back(currentStep(st).prompt);
}

void PointCloudPipeSession::logReview(std::vector<std::string>& log) const {
  std::string line = std::string(verb()) + " - found " + review_.title + ".";
  for (const ScannedPipeReview::Row& r : review_.report)
    line += " " + r.what + ": " + r.found + ".";
  log.push_back(line);
}

void PointCloudPipeSession::makeReview(const AppCommandState& st) {
  const unsigned revision = review_.revision + 1;
  review_ = {};
  review_.revision = revision;
  review_.part = part_;
  placed_ = {};
  preview_.clear();
  const double measured = 24.0 * trace_.radius;  // inches across
  const CadPipeNpsEntry& size = size_.empty() ? NearestSize(measured) : *CadPipeNpsFind(size_);
  review_.nominalSize = CadPipeNpsLabel(size.nps);
  if (part_)
    reviewPart(st);
  else
    reviewRun(st);
  addRow("Diameter", Text("%.2f in measured, %.2f in for %s pipe", measured, size.odIn, review_.nominalSize.c_str()));

  std::vector<CadSolidPtr> solids;
  for (const CadPipeRun& pipe : placed_.pipes)
    if (!CadBuildPipeRunSolids(pipe, &solids) && review_.why.empty())
      review_.why = "two bends are too close together to draw at this size";
  for (const CadPipeElbowSpot& elbow : placed_.elbows) {
    CadPipeRun bend;  // outlined as pipe bent the same way
    bend.exactBends = true;
    bend.nominalSize = review_.nominalSize;
    bend.bendRadiusFt = elbow.takeout / std::tan(0.5 * std::acos(std::clamp(Dot(elbow.in, elbow.out), -1.0, 1.0)));
    for (const Vec3& p : {Sub(elbow.corner, Scale(elbow.in, elbow.takeout)), elbow.corner, Add(elbow.corner, Scale(elbow.out, elbow.takeout))})
      bend.vertsXyz.insert(bend.vertsXyz.end(), {p.x, p.y, p.z});
    (void)CadBuildPipeRunSolids(bend, &solids);
  }
  for (const CadSolidPtr& solid : solids)
    AddEdges(solid, &preview_);
  for (const CadPipeFlangeSpot& spot : placed_.flanges) {
    const StandardFlangeSize flange = StandardFlange(review_.nominalSize, review_.pressureClass);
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
    const StandardFlangeSize size = StandardFlange(review_.nominalSize, c);
    if (!size.flange.empty() && std::fabs(size.diameter - diameter) <= off) {
      off = std::fabs(size.diameter - diameter);
      best = {size, c};
    }
  }
  return best;
}

/// How far \p points, x,y,z of the scan, are from \p drawn.
void PointCloudPipeSession::addFitRow(const AppCommandState& st, const CadPipeRun& drawn, const std::vector<double>& points) {
  brep::SweepPath path;
  double radius = 0.0;
  Vec3 start, end;
  if (!CadBuildPipeRunSweepPath(drawn, &path, &radius, &start, &end))
    return;
  double sum = 0.0, worst = 0.0;
  const std::size_t n = points.size() / 3;
  if (n == 0)
    return;
  for (std::size_t i = 0; i < n; ++i) {
    const Vec3 p{points[i * 3], points[i * 3 + 1], points[i * 3 + 2]};
    double nearest = std::numeric_limits<double>::infinity();
    for (std::size_t k = 0; k < path.segments.size(); ++k)
      nearest = std::min(nearest, DistanceToPiece(p, path.points[k], path.points[k + 1], path.segments[k]));
    const double off = std::fabs(nearest - radius);
    sum += off;
    worst = std::max(worst, off);
  }
  addRow("Off the scan", FormatLinear(sum / static_cast<double>(n), st.displayLinearPrecision) + " average, " +
                          FormatLinear(worst, st.displayLinearPrecision) + " worst, of " + std::to_string(n) + " points");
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
    if (review_.pressureClass != CadPipePressureClass::None && fit.pressureClass != review_.pressureClass) {
      ++found.otherClass;
      continue;
    }
    review_.pressureClass = fit.pressureClass;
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
  const double tolerance = st.pointCloudPipeTolerance;
  std::vector<Vec3> route = trace_.route;
  const bool squared = st.pointCloudPipeSquare && pipesquare::SquareUp(trace_.route, tolerance, &route);

  FlangeSpots found;
  if (st.pointCloudPipeFlanges)
    found = findFlanges(&route);

  CadPipeRun run;
  run.exactBends = true;
  run.nominalSize = review_.nominalSize;
  run.pressureClassTag = std::string(CadPipePressureClassTag(review_.pressureClass));
  for (const Vec3& p : route)
    run.vertsXyz.insert(run.vertsXyz.end(), {p.x, p.y, p.z});
  double standard = 0.0;
  (void)CadPipeNominalOdFeet(run.nominalSize, &standard);
  const double measured = 2.0 * trace_.radius;
  // Squared up, it is standard pipe, unless it is so far off that it is something else, such as insulated. A size that was
  // chosen says what it is.
  const bool standardSize = st.pointCloudPipeSquare && (!size_.empty() || std::fabs(measured - standard) <= 0.08 * standard);
  if (!standardSize)
    run.measuredOdIn = 12.0 * measured;
  // A 90's centre to end is its radius. Under 1", that is more than one and a half times the size.
  const double longRadius = StandardElbow(run.nominalSize, CadPipePartType::Elbow90).centreToEnd;
  if (st.pointCloudPipeSquare)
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
  if (off.oddBends.count > 0)
    addRow("Kept as bent", Counted(off.oddBends.count, "bend", "bends") + Text(", up to %.2f degrees from 45 or 90", off.oddBends.degrees));
  if (st.pointCloudPipeSquare && !squared)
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
    addRow("Flanges", std::to_string(flanges) + " of class " + (review_.pressureClass == CadPipePressureClass::CS300 ? "300" : "150"));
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
  const pipesquare::OffSquare off = pipesquare::MeasureOffSquare(scanned, st.pointCloudPipeTolerance);
  if (std::vector<Vec3> square; st.pointCloudPipeSquare && pipesquare::SquareUp(scanned, st.pointCloudPipeTolerance, &square))
    facing = Normalize(Sub(square[1], square[0]));

  const FlangeFit fit = fitFlange(2.0 * collar.radius);
  const char* kind = st.pointCloudFlangeNozzle ? "nozzle" : "flange";
  review_.title = std::string("a ") + review_.nominalSize + " " + kind;
  if (fit.pressureClass == CadPipePressureClass::None) {
    review_.why = "no standard " + review_.nominalSize + " flange is about that wide; choose its size and class";
  } else {
    review_.pressureClass = fit.pressureClass;
    review_.title += fit.pressureClass == CadPipePressureClass::CS150 ? ", class 150" : ", class 300";
    placed_.flanges.push_back(st.pointCloudFlangeNozzle ? CadPipeFlangeSpot{fit.size.nozzle, face, facing, fit.size.nozzleLength}
                                                        : CadPipeFlangeSpot{fit.size.flange, face, facing, fit.size.flangeLength});
  }
  addRow("Rim", Text("%.2f in across measured", 24.0 * collar.radius) +
                 (fit.size.flange.empty() ? std::string() : Text(", %.2f in for this class", 12.0 * fit.size.diameter)));
  if (st.pointCloudFlangeNozzle && !placed_.flanges.empty())
    addRow("Neck", Text("%.1f in from the face, as nozzles are made", 12.0 * fit.size.nozzleLength));
  addRow("Joint", pair ? "two flanges; this is the one clicked" : "one flange with nothing on its face");
  if (off.level.count > 0)
    addRow("Level", Text("%.2f degrees off", off.level.degrees));
  else if (off.plumb.count > 0)
    addRow("Plumb", Text("%.2f degrees off", off.plumb.degrees));
  else if (off.diagonal.count > 0)
    addRow("At 45 degrees", Text("%.2f degrees off", off.diagonal.degrees));
  else
    addRow("Kept sloping", Text("%.2f degrees from level or plumb", off.sloped.degrees));
  // Against the straight it is on, along the way the part faces.
  const std::size_t leg = NearestStraight(trace_.route, face);
  const double toCorner = std::max(-Dot(Sub(trace_.route[leg], face), facing), -Dot(Sub(trace_.route[leg + 1], face), facing));
  const double length = std::clamp(toCorner - trace_.bendRadius, trace_.radius, 1.0);  // of the pipe looked at, in feet
  const Vec3 behind = Sub(face, Scale(facing, length));
  CadPipeRun neck;
  neck.exactBends = true;
  neck.nominalSize = review_.nominalSize;
  neck.measuredOdIn = 24.0 * trace_.radius;
  neck.vertsXyz = {behind.x, behind.y, behind.z, face.x, face.y, face.z};
  std::vector<double> beside;
  for (std::size_t i = 0; i + 2 < trace_.onPipe.size(); i += 3) {
    const Vec3 p{trace_.onPipe[i], trace_.onPipe[i + 1], trace_.onPipe[i + 2]};
    const double back = -Dot(Sub(p, face), facing);
    if (back >= 0.0 && back <= length && Length(Sub(p, NearestOn(behind, face, p))) < 1.5 * trace_.radius)
      beside.insert(beside.end(), {p.x, p.y, p.z});
  }
  addFitRow(st, neck, beside);
}

}  // namespace stepengine

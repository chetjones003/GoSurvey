#include "pointcloud/CadScanShapes.hpp"

#include "CadCommandsInternal.hpp"
#include "GoSurvey/PointCloud/PipeSquare.hpp"
#include "alignment/CadAlignmentCommands.hpp"  // ActiveProjectPointsReadOnly
#include "engine/StepEngine.hpp"
#include "pointcloud/CadPointCloudTargets.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>

#include <algorithm>
#include <cmath>
#include <deque>
#include <exception>
#include <sstream>
#include <thread>
#include <unordered_map>

using namespace pointcloudcmd;
using scanshape::Upper;
using ray3d::Add;
using ray3d::Normalize;
using ray3d::Scale;
using ray3d::Sub;
using ray3d::Vec3;

namespace {

using ShapeJob = AppCommandState::PointCloudShapeAsync;

/// The points of the scans near a place, over and over for places close together: the leaves read last are kept.
class ScanNear {
 public:
  explicit ScanNear(ShapeJob* job) : job_(job) {}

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

  ShapeJob* job_;
  std::vector<Source> sources_;
  std::unordered_map<std::uint64_t, std::vector<double>> leaves_;
  std::deque<std::uint64_t> order_;  ///< of the leaves, oldest first
  std::size_t kept_ = 0;
};

std::string Lower(const std::string& s) { return StringUtil::toLowerAsciiCopy(s); }

/// \p sentence with a small first letter, to go on after the name of the command.
std::string GoingOn(const std::string& sentence) { return Lower(sentence.substr(0, 1)) + sentence.substr(1); }

/// The option as a prompt shows it, by what would change it.
std::string Offer(const ScanShapeOption& o) {
  if (IsSwitch(o))
    return o.word + (o.value == "ON" ? " OFF" : " ON");
  if (!o.word.empty())
    return o.word;
  std::string text;
  for (const std::string& c : o.choices)
    if (c != o.value)
      text += (text.empty() ? "" : "/") + Upper(c);
  return text;
}

/// The option as an error message explains it.
std::string Usage(const ScanShapeOption& o) {
  constexpr std::size_t kFew = 8;
  std::string text = o.word.empty() ? "" : o.word + " ";
  if (o.choices.empty())
    return text + "<...>";
  if (o.choices.size() > kFew)
    return text + "<such as " + o.choices[o.choices.size() / 3] + ">";
  for (std::size_t i = 0; i < o.choices.size(); ++i)
    text += (i > 0 ? "|" : "") + Upper(o.choices[i]);
  return text;
}

}  // namespace

namespace scanshape {

std::string Upper(std::string s) {
  for (char& c : s)
    if (c >= 'a' && c <= 'z')
      c = static_cast<char>(c - 'a' + 'A');
  return s;
}

int TwoWayAzimuth(const Vec3& way) { return static_cast<int>(std::floor(std::atan2(way.x, way.y) * 180.0 / kPi + 360.5)) % 180; }

double WholeInchRadius(double radius) { return std::max(1.0, std::floor(24.0 * radius + 0.5)) / 24.0; }

std::string LeanText(const Vec3& along, int precision) {
  const double over = std::hypot(along.x, along.y);
  double toward = std::atan2(along.x, along.y) * 180.0 / kPi;
  if (toward < 0.0)
    toward += 360.0;
  return FormatLinear(over, precision) + " over its height" + (over > 0.5 * std::pow(10.0, -precision) ? Text(", toward azimuth %.0f", toward) : "");
}

CadSolidPtr SolidRoundAxis(const Vec3& from, const Vec3& axis, const std::vector<Vec3>& outside) {
  brep::Profile profile;
  const Vec3 side = Normalize(ray3d::Cross(std::fabs(axis.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{0, 1, 0}, axis));
  profile.plane = {from, side, axis, ray3d::Cross(side, axis)};
  for (const Vec3& p : outside)
    profile.vertices.push_back(Add(from, Add(Scale(side, p.x), Scale(axis, p.y))));
  profile.edges.resize(profile.vertices.size());
  brep::Solid solid;
  brep::Problem why = brep::Problem::Ok;
  if (!brep::Revolve(profile, from, axis, 2.0 * kPi, &solid, &why))
    return nullptr;
  return std::make_shared<const brep::Solid>(std::move(solid));
}

bool MayDraw(const AppCommandState& st, const char* verb, std::vector<std::string>& log) {
  const char* const why = st.activeSpaceIndex != kModelSpaceIndex ? "switch to model space first."
                          : ActiveProjectPointsReadOnly(st)       ? "the project is read-only; nothing was changed."
                                                                  : nullptr;
  if (why)
    log.push_back(std::string(verb) + " - " + why);
  return !why;
}

bool MayAddShape(const AppCommandState& st, const char* verb, std::vector<std::string>& log) {
  const auto refuse = [&](const char* why) {
    log.push_back(std::string(verb) + " - " + why);
    return false;
  };
  if (!MayDraw(st, verb, log))
    return false;
  if (std::fabs(FeetPerUnit(st) - 1.0) > 1e-3)
    return refuse("this works in feet, and this drawing is not. Set its units to feet in Drawing Settings, and attach the scan in feet.");
  if (TargetClouds(st).empty())
    return refuse("there is no visible point cloud in this drawing.");
  return true;
}

void Start(AppCommandState& st, std::unique_ptr<stepengine::ScanShapeSession> session, std::vector<std::string>& log) {
  if (!MayAddShape(st, session->verb(), log))
    return;
  if (st.active != CadCommandKind::None)
    stepengine::CancelActiveSession(st, log);
  const std::string prompt = session->currentStep(st).prompt;
  stepengine::BeginSession(st, std::move(session), true);
  log.push_back(prompt);
}

void AddEdges(const CadSolidPtr& solid, std::vector<double>* out) {
  constexpr double kWithin = 0.01;
  std::vector<double> segments;
  brep::Problem why = brep::Problem::Ok;
  if (solid && brep::TessellateEdges(*solid, kWithin, &segments, &why))
    out->insert(out->end(), segments.begin(), segments.end());
}

Vec3 NearestOn(const Vec3& a, const Vec3& b, const Vec3& p) {
  const Vec3 ab = Sub(b, a);
  const double size = ray3d::Dot(ab, ab);
  return size > 0.0 ? Add(a, Scale(ab, std::clamp(ray3d::Dot(Sub(p, a), ab) / size, 0.0, 1.0))) : a;
}

void AddCircle(const Vec3& centre, const Vec3& axis, double radius, std::vector<double>* out) {
  constexpr int kSides = 48;
  const Vec3 u = Normalize(ray3d::Cross(std::fabs(axis.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0}, axis)), v = ray3d::Cross(axis, u);
  std::vector<Vec3> round;
  for (int side = 0; side < kSides; ++side) {
    const double a = 2.0 * kPi * side / kSides;
    round.push_back(Add(centre, Add(Scale(u, radius * std::cos(a)), Scale(v, radius * std::sin(a)))));
  }
  AddLine(round, true, out);
}

void AddLine(const std::vector<Vec3>& line, bool closed, std::vector<double>* out) {
  for (std::size_t i = 0; i + (closed ? 0 : 1) < line.size(); ++i) {
    const Vec3 &a = line[i], &b = line[(i + 1) % line.size()];
    out->insert(out->end(), {a.x, a.y, a.z, b.x, b.y, b.z});
  }
}

void PlaceSolid(AppCommandState& st, CadSolidPtr solid) {
  st.drawing.cadSolids.push_back(std::move(solid));
  st.drawing.cadSolidAttrs.push_back(MakeNewObjectAttrs(st, ObjectLayerKind::Solid, {}));
}

void PlacePolyline(AppCommandState& st, const std::vector<Vec3>& line, bool closed) {
  std::vector<double> xyz;
  for (const Vec3& p : line)
    xyz.insert(xyz.end(), {p.x, p.y, p.z});
  (void)AppendXyzPathAsPolyline(st, xyz, closed);
}

void PlaceLine(AppCommandState& st, const Vec3& from, const Vec3& to) {
  st.drawing.pushLine(CadLineRecord{from.x, from.y, from.z, to.x, to.y, to.z});
  st.drawing.userLineAttrs.push_back(MakeNewEntityAttrs(st));
}

std::string OffTheScan(const AppCommandState& st, const std::vector<double>& off, const char* of) {
  double sum = 0.0, worst = 0.0;
  for (const double o : off)
    sum += o, worst = std::max(worst, o);
  return FormatLinear(off.empty() ? 0.0 : sum / static_cast<double>(off.size()), st.displayLinearPrecision) + " average, " +
         FormatLinear(worst, st.displayLinearPrecision) + " worst, of " + std::to_string(off.size()) + " " + of;
}

ScanShapeReview::Row SlopeRow(const Vec3& along, double toleranceDegrees) {
  const pipesquare::OffSquare off = pipesquare::MeasureOffSquare({{}, along}, toleranceDegrees);
  if (off.level.count > 0)
    return {"Level", Text("%.2f degrees off", off.level.degrees)};
  if (off.plumb.count > 0)
    return {"Plumb", Text("%.2f degrees off", off.plumb.degrees)};
  if (off.diagonal.count > 0)
    return {"At 45 degrees", Text("%.2f degrees off", off.diagonal.degrees)};
  return {"Kept sloping", Text("%.2f degrees from level or plumb", off.sloped.degrees)};
}

}  // namespace scanshape

using namespace scanshape;

const ScanShapeTool* ScanShapeToolRunning(const AppCommandState& st) {
  const auto* session = st.sessionAs<stepengine::ScanShapeSession>();
  return session ? &session->tool() : nullptr;
}

std::vector<ScanShapeOption> ScanShapeOptions(const AppCommandState& st) {
  const auto* session = st.sessionAs<stepengine::ScanShapeSession>();
  return session ? session->options(st) : std::vector<ScanShapeOption>{};
}

ScanShapeSquare ScanShapeSquareUp(const AppCommandState& st) {
  const auto* session = st.sessionAs<stepengine::ScanShapeSession>();
  return session ? session->square(st) : ScanShapeSquare{};
}

const ScanShapeReview* ScanShapeInReview(const AppCommandState& st) {
  const auto* session = st.sessionAs<stepengine::ScanShapeSession>();
  return session ? session->review() : nullptr;
}

const std::vector<double>* ScanShapePreview(const AppCommandState& st) {
  const auto* session = st.sessionAs<stepengine::ScanShapeSession>();
  return session ? session->preview() : nullptr;
}

namespace {

/// Takes the result of the worker, when it is done, to the command that asked.
void TakeScanShape(AppCommandState& st, std::vector<std::string>& log) {
  if (!st.pointCloudShapeAsync || !st.pointCloudShapeAsync->done.load(std::memory_order_acquire))
    return;
  const std::unique_ptr<ShapeJob> run = std::move(st.pointCloudShapeAsync);
  run->thread.join();
  auto* session = st.sessionAs<stepengine::ScanShapeSession>();
  if (!session || run->stopped())
    return;  // the command it was for ended meanwhile, or wants something else
  std::string why = run->error;
  if (why.empty() && !StillShown(st, run->clouds))
    why = "the point cloud was changed meanwhile; click it again.";
  if (!why.empty()) {
    log.push_back(std::string(session->verb()) + " - " + why);
    return;
  }
  session->found(st, std::move(run->found), run->at, log);
}

}  // namespace

void TickScanShape(AppCommandState& st, std::vector<std::string>& log) {
  TakeScanShape(st, log);
  if (auto* session = st.sessionAs<stepengine::ScanShapeSession>())
    session->lookAgainIfDue(st, log);
}

namespace stepengine {

ScanShapeSquare ScanShapeSession::square(const AppCommandState& st) const {
  ScanShapeSquare s;
  s.on = st.pointCloudSquareUp;
  s.tolerance = st.pointCloudSquareTolerance;
  return s;
}

void ScanShapeSession::setSquare(AppCommandState& st, bool on, double tolerance) const {
  st.pointCloudSquareUp = on;
  st.pointCloudSquareTolerance = tolerance;
}

StepDescriptor ScanShapeSession::currentStep(const AppCommandState& st) const {
  std::string prompt = std::string(verb()) + " - ";
  if (st.pointCloudShapeAsync && !st.pointCloudShapeAsync->stopped()) {
    prompt += GoingOn(tool_.working) + "...";
  } else if (!has_) {
    prompt += tool_.click + ", or Enter to finish:";
  } else {
    prompt += std::string("Enter to place it, or click another [") + (square(st).on ? "SCANNED" : "SQUARE") + "/TOLERANCE";
    for (const ScanShapeOption& o : options(st))
      prompt += "/" + Offer(o);
    prompt += "]:";
  }
  return StepDescriptor::Custom(prompt, StepClickRoute::SnappedPointPick, BlankEnterPolicy::Custom);
}

StepSubmitResult ScanShapeSession::onText(AppCommandState& st, const std::string& trimmedLine, std::vector<std::string>& log) {
  std::istringstream in(Lower(trimmedLine));
  std::string word, value, more;
  in >> word >> value >> more;
  const ScanShapeSquare now = square(st);
  double number = 0.0;
  bool known = false, again = false;
  if (more.empty()) {  // "SIZE 1 1/2" is not 1 inch
    if ((word == "square" || word == "scanned") && value.empty()) {
      setSquare(st, word == "square", now.tolerance);
      known = true;
    } else if (word == "tolerance" && ParseFiniteNumber(value, &number) && number > 0.0 && number <= now.most) {
      setSquare(st, now.on, number);
      known = true;
    } else {
      for (const ScanShapeOption& o : options(st)) {
        if (o.word.empty()) {
          const bool mine = std::any_of(o.choices.begin(), o.choices.end(), [&](const std::string& c) { return Lower(c) == word; });
          known = mine && value.empty() && setOption(st, "", word);
        } else if (Lower(o.word) == word && o.afterFound && !has_) {
          log.push_back(std::string(verb()) + " - " + o.word + " is for what was found; " + tool_.click + " first.");
          return StepSubmitResult::Handled;
        } else if (Lower(o.word) == word) {
          known = !value.empty() && (!IsSwitch(o) || value == "on" || value == "off") && setOption(st, word, value);
        }
        if (known) {
          again = o.looksAgain && Lower(o.value) != value;
          break;
        }
      }
    }
  }
  if (!known) {
    std::string usage = std::string(verb()) + " - use SQUARE or SCANNED, TOLERANCE <" + (now.inFeet ? "feet" : "degrees") + ", to " +
                        Text("%g", now.most) + ">";
    for (const ScanShapeOption& o : options(st))
      usage += ", " + Usage(o);
    log.push_back(usage + ".");
    return StepSubmitResult::Handled;
  }
  if (again && !from_.empty()) {
    if (st.pointCloudShapeAsync)
      st.pointCloudShapeAsync->cancelRequested.store(true, std::memory_order_release);  // it looks for the wrong thing
    has_ = false;
    lookAgainDue_ = true;
    lookAgainIfDue(st, log);
    if (lookAgainDue_ && !st.pointCloudShapeAsync)
      log.push_back(std::string(verb()) + " - it is looked for again when the scan being read is done.");
    return StepSubmitResult::Handled;
  }
  if (has_)
    remake(st, log);
  log.push_back(currentStep(st).prompt);
  return StepSubmitResult::Handled;
}

StepSubmitResult ScanShapeSession::onBlankEnter(AppCommandState& st, std::vector<std::string>& log) {
  if (!has_) {
    onReset(st);
    return StepSubmitResult::Finished;
  }
  if (!MayAddShape(st, verb(), log))
    return StepSubmitResult::Handled;
  if (!StillShown(st, from_)) {  // clipped, hidden or moved since
    has_ = false;
    log.push_back(std::string(verb()) + " - the point cloud was changed meanwhile; nothing was placed. Click it again.");
    return StepSubmitResult::Handled;
  }
  std::string note = review_.why;
  if (!note.empty() || !place(st, &note)) {
    log.push_back(std::string(verb()) + " - " + note + "; nothing was placed.");
    return StepSubmitResult::Handled;
  }
  log.push_back(std::string(verb()) + " - " + (note.empty() ? "placed " + review_.title : note) + ".");
  has_ = false;
  from_.clear();
  log.push_back(currentStep(st).prompt);
  return StepSubmitResult::Handled;
}

void ScanShapeSession::onViewportPick(AppCommandState& st, const StepPickInput& pick, std::vector<std::string>& log) {
  if (!MayAddShape(st, verb(), log) || !NoScanJobRunning(st, verb(), log))
    return;
  Vec3 at;
  if (!ScanPointUnder(st, SightOf(pick), &at)) {
    log.push_back(std::string(verb()) + " - there is no scan point there.");
    return;
  }
  Clouds clouds;
  for (std::size_t i = 0; i < st.drawing.cadPointClouds.size(); ++i)
    if (const auto& pc = st.drawing.cadPointClouds[i]; pc && PointCloudVisible(st, i)) {
      if (pc->hasOutOfCoreCache())
        clouds.push_back(pc);
      else
        log.push_back(std::string(verb()) + " - a cloud without its .gscloud cache was left out; attach the scan again.");
    }
  if (!clouds.empty())
    look(st, at, std::move(clouds), log);
}

void ScanShapeSession::lookAgainIfDue(AppCommandState& st, std::vector<std::string>& log) {
  if (!lookAgainDue_ || ScanJobRunning(st))
    return;
  lookAgainDue_ = false;
  if (!StillShown(st, from_))
    log.push_back(std::string(verb()) + " - the point cloud was changed meanwhile; click it again.");
  else if (MayAddShape(st, verb(), log))
    look(st, clicked_, from_, log);
}

void ScanShapeSession::look(AppCommandState& st, const Vec3& at, Clouds clouds, std::vector<std::string>& log) {
  auto run = std::make_unique<ShapeJob>();
  run->at = clicked_ = at;
  run->clouds = from_ = std::move(clouds);
  has_ = lookAgainDue_ = false;
  log.push_back(std::string(verb()) + " - " + GoingOn(tool_.working) + "...");
  run->thread = std::thread([job = run.get(), find = finder(st)] {
    try {
      ScanNear scan(job);
      if (scan.open())
        job->found = find(job->at, std::ref(scan));
    } catch (const std::exception&) {  // out of memory
      job->error = "there is not enough memory for that much of the scan. Clip or thin it first.";
    }
    job->done.store(true, std::memory_order_release);
  });
  st.pointCloudShapeAsync = std::move(run);
}

void ScanShapeSession::onCancel(AppCommandState& st, std::vector<std::string>&) { onReset(st); }

void ScanShapeSession::onReset(AppCommandState& st) {
  has_ = lookAgainDue_ = false;
  if (st.pointCloudShapeAsync)
    st.pointCloudShapeAsync->cancelRequested.store(true, std::memory_order_release);
}

void ScanShapeSession::found(AppCommandState& st, std::any found, const Vec3& clicked, std::vector<std::string>& log) {
  if (const std::string why = take(st, std::move(found), clicked); !why.empty()) {
    log.push_back(std::string(verb()) + " - " + why);
    return;
  }
  has_ = true;
  remake(st, log);
  log.push_back(currentStep(st).prompt);
}

void ScanShapeSession::remake(const AppCommandState& st, std::vector<std::string>& log) {
  const unsigned revision = review_.revision + 1;
  review_ = {};
  review_.revision = revision;
  preview_.clear();
  makeReview(st);
  std::string line = std::string(verb()) + " - found " + review_.title + ".";
  for (const ScanShapeReview::Row& r : review_.report)
    line += " " + r.what + ": " + r.found + ".";
  log.push_back(line);
}

}  // namespace stepengine

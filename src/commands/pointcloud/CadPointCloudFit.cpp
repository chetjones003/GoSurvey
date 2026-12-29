#include "pointcloud/CadPointCloudFit.hpp"

#include "CadCommandsInternal.hpp"
#include "engine/StepEngine.hpp"
#include "pointcloud/CadPointCloudTargets.hpp"
#include "pointcloud/CadScanChecks.hpp"
#include "pointcloud/CadScanShapes.hpp"
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>
#include <GoSurvey/Document/EntityRef.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <sstream>
#include <thread>

using namespace pointcloudcmd;
using ray3d::Add;
using ray3d::Length;
using ray3d::Scale;
using ray3d::Sub;
using ray3d::Vec3;
using scanshape::Text;

namespace {

constexpr const char* kFitVerb = "POINTCLOUDFIT";
constexpr double kFitCubeFeet = 0.25;
constexpr double kEndless = std::numeric_limits<double>::infinity();
using FitRun = AppCommandState::PointCloudFitAsync;
using FitCloud = std::shared_ptr<const CadPointCloud>;

std::string ScanFileOf(const CadPointCloud& pc) { return std::filesystem::u8path(pc.sourcePath).filename().u8string(); }

double InDegrees(double radians) { return radians * 180.0 / scanshape::kPi; }

struct ScanBox {
  Vec3 low{kEndless, kEndless, kEndless}, high{-kEndless, -kEndless, -kEndless};
  void add(const Vec3& p) {
    low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
    high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
  }
  [[nodiscard]] bool has(const Vec3& p, double slack) const {
    return p.x >= low.x - slack && p.y >= low.y - slack && p.z >= low.z - slack && p.x <= high.x + slack && p.y <= high.y + slack &&
           p.z <= high.z + slack;
  }
};

/// The corners of the box the whole scan is in, in the drawing. Corner k is at the high end of x, y and z for bits 1, 2 and 4.
std::array<Vec3, 8> CornersOf(const CadPointCloud& pc) {
  ScanBox box;
  const bool cached = !pc.octree.nodes.empty();
  if (cached) {
    const pointcloud::Bounds& b = pc.octree.nodes.front().bounds;
    box.low = {b.minX, b.minY, b.minZ};
    box.high = {b.maxX, b.maxY, b.maxZ};
  } else {
    for (std::size_t i = 0; i < pc.pointsXyz.size() / 3; ++i)
      box.add(scanshape::PointAt(pc.pointsXyz, i));
  }
  std::array<Vec3, 8> corners;
  for (std::size_t k = 0; k < corners.size(); ++k) {
    double p[3] = {(k & 1) ? box.high.x : box.low.x, (k & 2) ? box.high.y : box.low.y, (k & 4) ? box.high.z : box.low.z};
    if (cached) {
      const double c[3] = {p[0], p[1], p[2]};
      pc.placement.toDrawing(c[0], c[1], c[2], p);
    }
    corners[k] = {p[0], p[1], p[2]};
  }
  return corners;
}

Vec3 MiddleOf(const CadPointCloud& pc) {
  const std::array<Vec3, 8> c = CornersOf(pc);
  return Scale(Add(c.front(), c.back()), 0.5);
}

/// Cuts the scans into cubes, only where they are over one another, and lays the first on the rest. Runs on the worker.
void LayOnScans(FitRun* run) {
  ScanBox moving, fixed;
  for (std::size_t i = 0; i < run->clouds.size(); ++i)
    for (const Vec3& p : CornersOf(*run->clouds[i])) {
      if (i == 0)
        moving.add(run->start.moved(p));
      else
        fixed.add(p);
    }
  const double reach = run->settings.reach;
  pointcloud::SurfaceCells movingCells(run->cube), fixedCells(run->cube);
  for (std::size_t i = 0; i < run->clouds.size(); ++i) {
    pointcloudcache::OpenCache cache;
    if (!OpenShown(*run->clouds[i], &cache, &run->error))
      return;
    const bool read = ReadScanPoints(cache, run->clouds[i]->placement, false, run, &run->error, [&](const double* at, const double*) {
      const Vec3 p{at[0], at[1], at[2]};
      if (i == 0 && fixed.has(run->start.moved(p), reach))
        movingCells.add(p);
      else if (i > 0 && moving.has(p, reach))
        fixedCells.add(p);
    });
    if (!read)
      return;
  }
  run->fit = pointcloud::FitScans(std::move(movingCells), std::move(fixedCells), run->start, run->settings,
                                  [run] { return run->stopped(); });
}

/// The ways a scan is not held, as in "moved sideways or turned".
std::string LooseText(const std::vector<pointcloud::ScanFit::Loose>& loose) {
  constexpr double kMostly = 0.7;
  std::vector<Vec3> sideways;
  bool up = false, turned = false, tipped = false;
  for (const pointcloud::ScanFit::Loose& l : loose) {
    if (Length(l.shift) > 0.0) {
      if (std::fabs(l.shift.z) > kMostly)
        up = true;
      else
        sideways.push_back(l.shift);
    } else if (std::fabs(l.turn.z) > kMostly) {
      turned = true;
    } else {
      tipped = true;
    }
  }
  std::vector<std::string> ways;
  if (sideways.size() == 1) {
    const int azimuth = static_cast<int>(std::floor(InDegrees(std::atan2(sideways[0].x, sideways[0].y)) + 360.5)) % 180;
    ways.push_back("moved along azimuth " + std::to_string(azimuth));
  } else if (!sideways.empty()) {
    ways.push_back("moved sideways");
  }
  if (up)
    ways.push_back("moved up or down");
  if (turned)
    ways.push_back("turned");
  if (tipped)
    ways.push_back("tipped");
  std::string text;
  for (std::size_t i = 0; i < ways.size(); ++i)
    text += (i == 0 ? "" : i + 1 == ways.size() ? " or " : ", ") + ways[i];
  return text;
}

/// "point 101" when a survey point is right there.
std::string PointNameAt(const AppCommandState& st, const Vec3& at) {
  constexpr double kSame = 1e-6;
  for (const SurveyPoint& p : st.drawing.surveyPoints)
    if (Length(Sub({p.easting, p.northing, p.elevation}, at)) < kSame)
      return "point " + std::to_string(p.id);
  return {};
}

}  // namespace

namespace stepengine {

class PointCloudFitSession final : public CommandSession {
 public:
  /// \p cloud is the entity id of the scan to move, 0 when the first click is to say.
  explicit PointCloudFitSession(std::uint64_t cloud) : cloud_(cloud) {}

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::PointCloudFit; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine, std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick, std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
  void onReset(AppCommandState& st) override;

  /// The worker is done with \p clouds.
  void found(AppCommandState& st, const pointcloud::ScanFit& fit, std::vector<FitCloud> clouds, std::vector<std::string>& log);
  /// Works out the move and the report again.
  void remake(const AppCommandState& st);

  [[nodiscard]] const ScanFitReview& review() const { return review_; }
  [[nodiscard]] std::vector<double> preview(const AppCommandState& st) const;

 private:
  /// The scan that will move, as the drawing has it now. Null when it is not known, or gone.
  [[nodiscard]] FitCloud cloud(const AppCommandState& st) const;
  /// What is under the cursor for the scan to go to: a snap, a survey point or another scan.
  [[nodiscard]] bool targetUnder(AppCommandState& st, const ray3d::Ray& ray, Vec3* at, std::string* name) const;
  /// Reads a point number or X,Y,Z. False after telling why.
  [[nodiscard]] bool parseTarget(AppCommandState& st, const std::string& text, Vec3* at, std::string* name,
                                 std::vector<std::string>& log) const;
  void addPair(AppCommandState& st, const Vec3& to, std::string name, std::vector<std::string>& log);
  /// USE, CHECK, REMOVE or SHOW, with the number of a pair.
  void changePair(AppCommandState& st, const std::string& word, const std::string& number, std::vector<std::string>& log);
  void startOnScans(AppCommandState& st, std::vector<std::string>& log);
  /// Drops the pairs and the fit when a scan they came from is not where it was, by an undo for instance. True after telling so.
  bool droppedAsStale(AppCommandState& st, std::vector<std::string>& log);
  [[nodiscard]] bool moveScan(AppCommandState& st, std::vector<std::string>& log);

  void addRow(std::string what, std::string found) { review_.report.push_back({std::move(what), std::move(found)}); }
  void addPairRows(const AppCommandState& st);
  void addScanRows(const AppCommandState& st);
  /// Works everything out again without what was found on the other scans, and tells.
  void changed(AppCommandState& st, std::vector<std::string>& log);
  void tell(const AppCommandState& st, std::vector<std::string>& log) const;

  std::uint64_t cloud_;
  std::optional<Vec3> place_;  ///< clicked on the scan, waiting for where it belongs
  std::optional<pointcloud::PairsFit> byPairs_;
  std::optional<pointcloud::ScanFit> byScans_;
  std::vector<FitCloud> clickedOn_;  ///< the scan the places were clicked on, as it was
  std::vector<FitCloud> from_;       ///< the scans \ref byScans_ came from, as they were
  pointcloud::RigidMove move_;
  ScanFitReview review_;
};

FitCloud PointCloudFitSession::cloud(const AppCommandState& st) const {
  const int index = cloud_ == 0 ? -1 : IndexOfCloud(st, cloud_);
  return index < 0 ? nullptr : st.drawing.cadPointClouds[static_cast<std::size_t>(index)];
}

StepDescriptor PointCloudFitSession::currentStep(const AppCommandState& st) const {
  std::string prompt = std::string(kFitVerb) + " - ";
  if (st.pointCloudFitAsync && !st.pointCloudFitAsync->stopped())
    prompt += "laying the scan on the others...";
  else if (place_)
    prompt += "click where that belongs: a survey point, a snap or another scan. Or type a point number or X,Y,Z:";
  else
    prompt += std::string(review_.ready ? "Enter to move the scan, or click" : "click") + " a place on the scan to move [SCANS/WITHIN/LEVEL " +
              (st.pointCloudFitLevel ? "OFF" : "ON") + (review_.pairs.empty() ? "" : "/CHECK/USE/REMOVE/SHOW") + "]:";
  return StepDescriptor::Custom(prompt, StepClickRoute::SnappedPointPick, BlankEnterPolicy::Custom);
}

bool PointCloudFitSession::parseTarget(AppCommandState& st, const std::string& text, Vec3* at, std::string* name,
                                       std::vector<std::string>& log) const {
  double number = 0.0;
  if (ParseFiniteNumber(text, &number)) {
    for (const SurveyPoint& p : st.drawing.surveyPoints)
      if (static_cast<double>(p.id) == number) {
        *at = {p.easting, p.northing, p.elevation};
        *name = "point " + std::to_string(p.id);
        return true;
      }
    log.push_back(std::string(kFitVerb) + " - there is no survey point " + text + " in this drawing.");
    return false;
  }
  if (std::count(text.begin(), text.end(), ',') == 2 && ParseStoragePointZ(st, text, &at->x, &at->y, &at->z, false, 0.0, 0.0))
    return true;
  log.push_back(std::string(kFitVerb) + " - type the number of a survey point, or X,Y,Z with its elevation.");
  return false;
}

bool PointCloudFitSession::targetUnder(AppCommandState& st, const ray3d::Ray& ray, Vec3* at, std::string* name) const {
  const int moving = IndexOfCloud(st, cloud_);
  // A snap without a kind has no height, and one on the scan itself is no place for it to go to.
  Vec3 own;
  const bool onOwn = ScanPointUnder(st, ray, &own, nullptr, [&](int i) { return i == moving; });
  constexpr double kSame = 1e-6;
  if (st.viewportSnapPickValid && st.viewportSnapPickKind >= 0) {
    const Vec3 snap{st.viewportSnapPickLocalX, st.viewportSnapPickLocalY, st.viewportSnapPickLocalZ};
    if (!onOwn || Length(Sub(snap, own)) > kSame) {
      *at = snap;
      *name = PointNameAt(st, snap);
      return true;
    }
  }
  const double within = CadHoverEntityPickTolWorld(st);
  double nearest = kEndless;
  for (const SurveyPoint& p : st.drawing.surveyPoints) {
    const Vec3 place{p.easting, p.northing, p.elevation};
    const double along = ray3d::Dot(Sub(place, ray.origin), ray.dir);
    if (along < nearest && ray3d::RayPointDistance(ray, place) <= within) {
      nearest = along;
      *at = place;
    }
  }
  if (std::isfinite(nearest)) {
    *name = PointNameAt(st, *at);
    return true;
  }
  int other = -1;
  if (!ScanPointUnder(st, ray, at, &other, [&](int i) { return i != moving; }))
    return false;
  *name = ScanFileOf(*st.drawing.cadPointClouds[static_cast<std::size_t>(other)]);
  return true;
}

void PointCloudFitSession::onViewportPick(AppCommandState& st, const StepPickInput& pick, std::vector<std::string>& log) {
  if (st.pointCloudFitAsync) {
    log.push_back(std::string(kFitVerb) + " - wait for the scans to be read, or cancel that.");
    return;
  }
  if (droppedAsStale(st, log))
    return;
  const ray3d::Ray sight = SightOf(pick);
  Vec3 at;
  if (place_) {
    std::string name;
    if (targetUnder(st, sight, &at, &name))
      addPair(st, at, std::move(name), log);
    else
      log.push_back(std::string(kFitVerb) + " - there is no survey point, snap or other scan there. You can type a point number or X,Y,Z.");
    return;
  }
  int index = -1;
  const int only = cloud_ == 0 ? -1 : IndexOfCloud(st, cloud_);
  if (!ScanPointUnder(st, sight, &at, &index, [&](int i) { return cloud_ == 0 || i == only; })) {
    log.push_back(std::string(kFitVerb) + " - there is no point of " + (cloud_ == 0 ? "a scan" : review_.scan) + " there.");
    return;
  }
  const std::uint64_t id = st.drawing.cadPointCloudAttrs[static_cast<std::size_t>(index)].id;
  if (Changeable(st, kFitVerb, {id}, log).empty())
    return;
  cloud_ = id;
  clickedOn_ = {cloud(st)};
  place_ = at;
  remake(st);
  log.push_back(currentStep(st).prompt);
}

void PointCloudFitSession::addPair(AppCommandState& st, const Vec3& to, std::string name, std::vector<std::string>& log) {
  ScanFitPair pair;
  pair.from = *place_;
  pair.to = to;
  pair.name = std::move(name);
  review_.pairs.push_back(std::move(pair));
  place_.reset();
  changed(st, log);
}

void PointCloudFitSession::changePair(AppCommandState& st, const std::string& word, const std::string& number,
                                      std::vector<std::string>& log) {
  double n = 0.0;
  const std::size_t count = review_.pairs.size();
  if (!ParseFiniteNumber(number, &n) || n != std::floor(n) || n < 1.0 || n > static_cast<double>(count)) {
    log.push_back(std::string(kFitVerb) + " - use " + scanshape::Upper(word) + " with the number of a pair" +
                  (count == 0 ? "; there are none yet." : ", 1 to " + std::to_string(count) + "."));
    return;
  }
  const std::size_t i = static_cast<std::size_t>(n) - 1;
  if (word == "show") {
    const Vec3 from = review_.pairs[i].from, to = review_.pairs[i].to;
    scanchecks::MarkPlace(st, from, to, Length(Sub(to, from)), log);
    review_.shown = static_cast<int>(i);
    ++review_.revision;
    return;
  }
  if (word == "remove")
    review_.pairs.erase(review_.pairs.begin() + static_cast<std::ptrdiff_t>(i));
  else
    review_.pairs[i].used = word == "use";
  st.pointCloudMark.clear();
  changed(st, log);
}

StepSubmitResult PointCloudFitSession::onText(AppCommandState& st, const std::string& trimmedLine, std::vector<std::string>& log) {
  if (st.pointCloudFitAsync) {
    log.push_back(std::string(kFitVerb) + " - wait for the scans to be read, or cancel that.");
    return StepSubmitResult::Handled;
  }
  std::istringstream in(StringUtil::toLowerAsciiCopy(trimmedLine));
  std::string word, value, more;
  in >> word >> value >> more;
  double number = 0.0;
  if (more.empty() && word == "scans" && value.empty()) {
    startOnScans(st, log);
  } else if (more.empty() && word == "level" && (value == "on" || value == "off")) {
    st.pointCloudFitLevel = value == "on";
    changed(st, log);
  } else if (more.empty() && word == "within" && ParseFiniteNumber(value, &number) && number > 0.0) {
    st.pointCloudFitReachFeet = number * FeetPerUnit(st);
    log.push_back(currentStep(st).prompt);
  } else if (more.empty() && (word == "use" || word == "check" || word == "remove" || word == "show")) {
    changePair(st, word, value, log);
  } else if (place_) {
    Vec3 at;
    std::string name;
    if (parseTarget(st, trimmedLine, &at, &name, log))
      addPair(st, at, std::move(name), log);
  } else {
    log.push_back(std::string(kFitVerb) +
                  " - click a place on the scan, or use SCANS, WITHIN <distance>, LEVEL ON|OFF, or CHECK, USE, REMOVE or SHOW <pair>.");
  }
  return StepSubmitResult::Handled;
}

StepSubmitResult PointCloudFitSession::onBlankEnter(AppCommandState& st, std::vector<std::string>& log) {
  if (st.pointCloudFitAsync) {
    log.push_back(std::string(kFitVerb) + " - wait for the scans to be read, or cancel that.");
    return StepSubmitResult::Handled;
  }
  if (place_) {  // not that place after all
    place_.reset();
    remake(st);
    log.push_back(currentStep(st).prompt);
    return StepSubmitResult::Handled;
  }
  if (!review_.ready) {
    onCancel(st, log);
    return StepSubmitResult::Finished;
  }
  return moveScan(st, log) ? StepSubmitResult::Finished : StepSubmitResult::Handled;
}

void PointCloudFitSession::onCancel(AppCommandState& st, std::vector<std::string>& log) {
  onReset(st);
  log.push_back(std::string(kFitVerb) + " - ended; the scan was not moved.");
}

void PointCloudFitSession::onReset(AppCommandState& st) {
  st.pointCloudMark.clear();
  if (st.pointCloudFitAsync)
    st.pointCloudFitAsync->cancelRequested.store(true, std::memory_order_release);
}

void PointCloudFitSession::startOnScans(AppCommandState& st, std::vector<std::string>& log) {
  const auto refuse = [&](const std::string& why) { log.push_back(std::string(kFitVerb) + " - " + why); };
  if (place_)
    return refuse("say first where the place you clicked belongs, or press Enter to drop it.");
  const FitCloud moving = cloud(st);
  if (!moving)
    return refuse("which scan is to move? Select it before you start, or click a place on it first.");
  if (Changeable(st, kFitVerb, {cloud_}, log).empty() || !NoScanJobRunning(st, kFitVerb, log) || droppedAsStale(st, log))
    return;
  if (!moving->hasOutOfCoreCache())
    return refuse("this scan has no .gscloud cache; attach it again.");
  auto run = std::make_unique<FitRun>();
  run->clouds.push_back(moving);
  for (std::size_t i = 0; i < st.drawing.cadPointClouds.size(); ++i) {
    const FitCloud& pc = st.drawing.cadPointClouds[i];
    if (pc != moving && PointCloudVisible(st, i) && pc->hasOutOfCoreCache())
      run->clouds.push_back(pc);
  }
  if (run->clouds.size() < 2)
    return refuse("no other scan is shown. Attach the one to fit to, or turn its layer on.");
  for (const FitCloud& pc : run->clouds)
    run->pointsToRead += PointCloudShownCount(*pc);
  if (byPairs_)
    run->start = byPairs_->move;
  else
    run->start.pivot = MiddleOf(*moving);
  run->settings.reach = PointCloudFitReach(st);
  run->settings.level = st.pointCloudFitLevel;
  run->cube = kFitCubeFeet / FeetPerUnit(st);
  log.push_back(std::string(kFitVerb) + " - reading the scans, to lay " + ScanFileOf(*moving) + " on " +
                (run->clouds.size() == 2 ? ScanFileOf(*run->clouds[1]) : std::to_string(run->clouds.size() - 1) + " other scans") + "...");
  run->thread = std::thread([job = run.get()] {
    try {
      LayOnScans(job);
    } catch (const std::exception&) {  // out of memory
      job->error = "there is not enough memory for that much of the scans. Clip them first.";
    }
    job->done.store(true, std::memory_order_release);
  });
  st.pointCloudFitAsync = std::move(run);
}

void PointCloudFitSession::found(AppCommandState& st, const pointcloud::ScanFit& fit, std::vector<FitCloud> clouds,
                                 std::vector<std::string>& log) {
  if (!fit.ok) {
    log.push_back(std::string(kFitVerb) + " - the scans share too few flat places within " +
                  FormatLinear(PointCloudFitReach(st), st.displayLinearPrecision) +
                  " of each other. Click the same three places on both first, or look farther with WITHIN.");
    return;
  }
  byScans_ = fit;
  from_ = std::move(clouds);
  remake(st);
  tell(st, log);
}

void PointCloudFitSession::changed(AppCommandState& st, std::vector<std::string>& log) {
  byScans_.reset();
  from_.clear();
  remake(st);
  tell(st, log);
}

void PointCloudFitSession::addPairRows(const AppCommandState& st) {
  const auto length = [&](double v) { return FormatLinear(v, st.displayLinearPrecision); };
  for (const bool used : {true, false}) {
    double squares = 0.0, worst = -1.0;
    std::size_t count = 0, worstAt = 0;
    for (std::size_t i = 0; i < review_.pairs.size(); ++i) {
      if (review_.pairs[i].used != used)
        continue;
      const double off = Length(review_.off[i]);
      squares += off * off;
      ++count;
      if (off > worst) {
        worst = off;
        worstAt = i;
      }
    }
    if (count > 0)
      addRow(used ? "Pairs used" : "Pairs to check",
             std::to_string(count) + ": off " + length(std::sqrt(squares / static_cast<double>(count))) + " root mean square, " + length(worst) +
                 " worst, at pair " + std::to_string(worstAt + 1));
  }
  if (!byPairs_ || byScans_)
    return;
  if (byPairs_->used == 1)
    addRow("Note", "one pair only shifts the scan, and leaves nothing to tell how good that is");
  else if (!byPairs_->turned)
    addRow("Note", "the pairs do not say how to turn the scan; they are above one another");
  else if (!st.pointCloudFitLevel && !byPairs_->tilted)
    addRow("Note", "it stays level: that takes three pairs that are not in one line");
  if (byPairs_->turned && byPairs_->scale)
    addRow("Size", Text("it would fit best %.6f times as large. Its size is not changed", *byPairs_->scale));
}

void PointCloudFitSession::addScanRows(const AppCommandState& st) {
  const auto length = [&](double v) { return FormatLinear(v, st.displayLinearPrecision); };
  addRow("Off the other scans", length(byScans_->average) + " average, " + length(byScans_->rootMeanSquare) +
                                    " root mean square, 95 percent within " + length(byScans_->within95));
  addRow("Laid on them", std::to_string(byScans_->pieces) + Text(" flat pieces, %.0f percent of those where the scans overlap", 100.0 * byScans_->shared));
  if (!byScans_->loose.empty())
    addRow("Not held", "the scans look the same when this one is " + LooseText(byScans_->loose) + ". Use pairs for that");
}

void PointCloudFitSession::remake(const AppCommandState& st) {
  ++review_.revision;
  review_.shown = -1;
  review_.report.clear();
  review_.off.clear();
  review_.waiting = place_.has_value();
  const FitCloud moving = cloud(st);
  review_.scan = moving ? ScanFileOf(*moving) : std::string();
  byPairs_ = pointcloud::FitPairs({review_.pairs.begin(), review_.pairs.end()}, st.pointCloudFitLevel);
  move_ = byScans_ ? byScans_->move : byPairs_ ? byPairs_->move : pointcloud::RigidMove{};
  review_.ready = moving && (byPairs_ || byScans_);
  for (const ScanFitPair& p : review_.pairs)
    review_.off.push_back(Sub(move_.moved(p.from), p.to));
  if (!review_.ready)
    return;
  if (byScans_)
    addScanRows(st);
  addPairRows(st);
  const auto length = [&](double v) { return FormatLinear(v, st.displayLinearPrecision); };
  const Vec3 middle = MiddleOf(*moving), by = Sub(move_.moved(middle), middle);
  addRow("Moves", length(by.x) + " east, " + length(by.y) + " north, " + length(by.z) + " up, at its middle");
  addRow("Turns", Text("%.4f degrees ", std::fabs(InDegrees(move_.planTurn()))) + (move_.planTurn() < 0.0 ? "clockwise" : "counterclockwise"));
  addRow("Tips", st.pointCloudFitLevel ? std::string("not at all; it stays level") : Text("%.4f degrees", InDegrees(move_.tilt())));
}

void PointCloudFitSession::tell(const AppCommandState& st, std::vector<std::string>& log) const {
  if (!review_.report.empty()) {
    std::string line = std::string(kFitVerb) + " - " + review_.scan + ".";
    for (const ScanFitReview::Row& r : review_.report)
      line += " " + r.what + ": " + r.found + ".";
    log.push_back(line);
  }
  log.push_back(currentStep(st).prompt);
}

bool PointCloudFitSession::droppedAsStale(AppCommandState& st, std::vector<std::string>& log) {
  if (StillShown(st, clickedOn_) && StillShown(st, from_))
    return false;
  log.push_back(std::string(kFitVerb) + " - a point cloud was changed meanwhile, so the fit was dropped. Start again.");
  clickedOn_.clear();
  place_.reset();
  review_.pairs.clear();
  changed(st, log);
  return true;
}

bool PointCloudFitSession::moveScan(AppCommandState& st, std::vector<std::string>& log) {
  if (!scanshape::MayDraw(st, kFitVerb, log) || Changeable(st, kFitVerb, {cloud_}, log).empty())
    return false;
  if (droppedAsStale(st, log))
    return false;
  using GoSurvey::Document::SimilarityTransform;
  const SimilarityTransform whole = SimilarityTransform::Compose(
      SimilarityTransform::Translation(move_.shift), SimilarityTransform::RotationAboutAxis(move_.pivot, move_.axis(), move_.angle()));
  if (!whole.valid()) {
    log.push_back(std::string(kFitVerb) + " - the scan cannot be moved like that; nothing was changed.");
    return false;
  }
  PushUndoSnapshot(st, "Fit a point cloud");
  FitCloud& moving = st.drawing.cadPointClouds[static_cast<std::size_t>(IndexOfCloud(st, cloud_))];
  moving = TransformedPointCloud(*moving, whole);
  BumpCadGpuCache(st);
  const auto length = [&](double v) { return FormatLinear(v, st.displayLinearPrecision); };
  for (std::size_t i = 0; i < review_.pairs.size(); ++i) {
    const ScanFitPair& p = review_.pairs[i];
    const Vec3& off = review_.off[i];
    log.push_back("  Pair " + std::to_string(i + 1) + (p.name.empty() ? "" : ", " + p.name) + (p.used ? "" : ", only checked") + ": off " +
                  length(off.x) + " east, " + length(off.y) + " north, " + length(off.z) + " up.");
  }
  log.push_back(std::string(kFitVerb) + " - moved " + review_.scan + ". The scan file is not changed.");
  st.pointCloudMark.clear();
  return true;
}

std::vector<double> PointCloudFitSession::preview(const AppCommandState& st) const {
  std::vector<double> lines;
  const double arm = 0.5 / FeetPerUnit(st);
  const auto cross = [&](const Vec3& at) {
    for (const Vec3& way : {Vec3{arm, 0, 0}, Vec3{0, arm, 0}, Vec3{0, 0, arm}})
      scanshape::AddLine({Sub(at, way), Add(at, way)}, false, &lines);
  };
  for (const ScanFitPair& p : review_.pairs) {
    cross(p.from);
    scanshape::AddLine({p.from, p.to}, false, &lines);
  }
  if (place_)
    cross(*place_);
  if (const FitCloud moving = review_.ready ? cloud(st) : nullptr) {
    const std::array<Vec3, 8> corners = CornersOf(*moving);
    for (std::size_t k = 0; k < corners.size(); ++k)
      for (const std::size_t bit : {1, 2, 4})
        if (!(k & bit))
          scanshape::AddLine({move_.moved(corners[k]), move_.moved(corners[k | bit])}, false, &lines);
  }
  return lines;
}

}  // namespace stepengine

using stepengine::PointCloudFitSession;

double PointCloudFitReach(const AppCommandState& st) { return scanchecks::UsedOr(st, st.pointCloudFitReachFeet, 3.0); }

const ScanFitReview* ScanFitInReview(const AppCommandState& st) {
  const auto* session = st.sessionAs<PointCloudFitSession>();
  return session ? &session->review() : nullptr;
}

std::vector<double> ScanFitPreview(const AppCommandState& st) {
  const auto* session = st.sessionAs<PointCloudFitSession>();
  return session ? session->preview(st) : std::vector<double>{};
}

void TickPointCloudFit(AppCommandState& st, std::vector<std::string>& log) {
  if (!st.pointCloudFitAsync || !st.pointCloudFitAsync->done.load(std::memory_order_acquire))
    return;
  const std::unique_ptr<FitRun> run = std::move(st.pointCloudFitAsync);
  run->thread.join();
  auto* session = st.sessionAs<PointCloudFitSession>();
  if (run->stopped())
    log.push_back(std::string(kFitVerb) + " - reading the scans was cancelled.");
  else if (!run->error.empty())
    log.push_back(std::string(kFitVerb) + " - " + run->error);
  else if (!StillShown(st, run->clouds))
    log.push_back(std::string(kFitVerb) + " - a point cloud was changed meanwhile. Fit it again.");
  else if (session)
    session->found(st, run->fit, std::move(run->clouds), log);
}

void RunPointCloudFit(AppCommandState& st, const std::string& /*args*/, std::vector<std::string>& log) {
  if (!scanshape::MayDraw(st, kFitVerb, log))
    return;
  const std::vector<std::uint64_t> ids = TargetClouds(st);
  if (ids.empty()) {
    log.push_back(std::string(kFitVerb) + " - there is no visible point cloud in this drawing.");
    return;
  }
  if (ids.size() == 1 && Changeable(st, kFitVerb, ids, log).empty())
    return;
  if (st.active != CadCommandKind::None)
    stepengine::CancelActiveSession(st, log);
  auto session = std::make_unique<PointCloudFitSession>(ids.size() == 1 ? ids.front() : 0);
  session->remake(st);
  log.push_back(session->currentStep(st).prompt);
  stepengine::BeginSession(st, std::move(session), true);
}

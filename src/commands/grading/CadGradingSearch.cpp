// Issue #1783 / ADR-0019: the multi-start search over each unit's own move.
//
// An answer is a shape (each unit's coefficients) plus the offset that meets the net target for that shape: the net
// target is a hard rule, so every shape gets its own one-dimensional solve along the units' raise. Answers then rank by
// how far they break Must rules, then Should rules, then total earthwork (cut + fill), then how little they change the
// drawn design. "Breaks them least" is fewest rules broken, then the least summed severity, which is each rule's
// excess over its unit's scale, so degrees, percent and feet weigh alike. From each start a pattern search tries each coefficient both ways, keeps the first better answer and
// halves its steps when none is; starts after the first are random but seeded, so a run repeats. A sweep's probes run
// side by side but are taken in order, so the answer is the one a one-by-one sweep would find. It stops at the time
// limit, on cancel, or once two starts in a row find nothing better.

#include "CadCommandsInternal.hpp"
#include "grading/CadGradingPlanInternal.hpp"

#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Terrain/gradingoptimize.hpp>
#include <GoSurvey/Terrain/surfacevolume.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <future>
#include <limits>
#include <random>
#include <string>
#include <vector>

namespace {

constexpr int kSearchPictureCells = 10000;  ///< the drain rule's raster during the search; the report re-judges finely
constexpr double kFirstStepFt = 0.5;        ///< a coefficient's first step moves its unit about this much
constexpr double kLastStepFt = 0.01;
constexpr int kMaxStarts = 8;
constexpr int kMaxEvaluations = 1200;  ///< a guard; the time limit is the real stop
constexpr size_t kLanes = 8;            ///< probes judged side by side; fixed so a run repeats on any machine
constexpr double kEarthworkTieFt3 = 0.01;  ///< earthwork closer than this ties, and the smaller move wins
constexpr double kDistinctFt = 0.05;       ///< answers closer than this (RMS) are the same answer

double Capped(double excess) { return std::isfinite(excess) ? std::min(excess, 1e6) : 1e6; }

/// The RMS difference between two sets of unit moves over every unit's vertices.
double RmsMove(const GradingOptimizationPlan& plan, const std::vector<std::array<double, 3>>& ma,
               const std::vector<std::array<double, 3>>& mb) {
  double sum = 0.0;
  size_t n = 0;
  for (size_t u = 0; u < plan.units.size(); ++u) {
    const auto& xy = plan.units[u].sampleXy;
    for (size_t v = 0; v + 1 < xy.size(); v += 2, ++n) {
      const double d = UnitDelta(plan, ma, u, xy[v], xy[v + 1]) - UnitDelta(plan, mb, u, xy[v], xy[v + 1]);
      sum += d * d;
    }
  }
  return n > 0 ? std::sqrt(sum / static_cast<double>(n)) : 0.0;
}

double RmsMove(const GradingOptimizationPlan& plan, const GradingMove& a, const GradingMove& b) {
  return RmsMove(plan, UnitMoves(plan, a), UnitMoves(plan, b));
}

bool Better(const GradingAnswer& a, const GradingAnswer& b) {
  if (a.mustBroken != b.mustBroken) return a.mustBroken < b.mustBroken;
  if (std::abs(a.mustSeverity - b.mustSeverity) > 1e-9) return a.mustSeverity < b.mustSeverity;
  if (a.shouldBroken != b.shouldBroken) return a.shouldBroken < b.shouldBroken;
  if (std::abs(a.shouldSeverity - b.shouldSeverity) > 1e-9) return a.shouldSeverity < b.shouldSeverity;
  const double ea = a.cutFt3 + a.fillFt3, eb = b.cutFt3 + b.fillFt3;
  if (std::abs(ea - eb) > kEarthworkTieFt3) return ea < eb;
  return a.changeFt < b.changeFt;
}

/// Judges \p move; \p known, when given, is its volume already measured, so it is not sampled again.
GradingAnswer Judge(const GradingOptimizationPlan& plan, const CadTin& ground, const GradingMove& move,
                    const SurfaceVolumeResult* known, double pondingMinDepthFt, int pictureCells, bool* ok,
                    std::string* why) {
  GradingAnswer answer;
  answer.move = move;
  MoveTrial trial;
  *ok = RunTrial(plan, move, &trial, why);
  if (!*ok) return answer;
  const SurfaceVolumeResult v = known ? *known : TrialVolumes(plan, ground, trial);
  answer.cutFt3 = v.cutFt3;
  answer.fillFt3 = v.fillFt3;
  answer.netFt3 = v.netFt3;
  answer.rules = JudgeGradingTrial(plan, trial, ground, pondingMinDepthFt, pictureCells);
  TallyGradingRules(&answer);
  // How far from the drawn design: a unit pinned by a Fixed rim has moved even at no shape and no offset.
  answer.changeFt =
      RmsMove(plan, UnitMoves(plan, move), std::vector<std::array<double, 3>>(plan.units.size(), {0.0, 0.0, 0.0}));
  return answer;
}

/// One shape tried: the net target met along the units' raise, then judged. It touches no shared state, so probes
/// run side by side.
struct Probe {
  bool ok = false, cancelled = false;
  GradingAnswer answer;
  std::string why;
};

Probe TryShape(const GradingOptimizationPlan& plan, const CadTin& ground, double targetNetFt3,
               const CadGradingOptimizeSettings& settings, const std::atomic<bool>* cancel,
               std::vector<double> shape) {
  Probe probe;
  const auto volumeAt = [&](double offset, SurfaceVolumeResult* volume) {
    MoveTrial trial;
    if (!RunTrial(plan, GradingMove{shape, offset}, &trial, &probe.why)) return false;
    *volume = TrialVolumes(plan, ground, trial);
    return true;
  };
  const auto solved =
      GoSurvey::Terrain::OptimizeGradingOffset(volumeAt, targetNetFt3, settings.toleranceFt3, cancel, {});
  if (!solved.succeeded) {
    if (probe.why.empty()) probe.why = solved.message;
    probe.cancelled = solved.cancelled;
    return probe;
  }
  probe.answer = Judge(plan, ground, GradingMove{std::move(shape), solved.elevationOffset}, &solved.volumes,
                       settings.pondingMinDepthFt, kSearchPictureCells, &probe.ok, &probe.why);
  return probe;
}

}  // namespace

bool GradingAnswerBetter(const GradingAnswer& a, const GradingAnswer& b) { return Better(a, b); }

GradingAnswer JudgeGradingAnswer(const GradingOptimizationPlan& plan, const CadTin& ground, const GradingMove& move,
                                 double pondingMinDepthFt, int pictureCells, bool* ok, std::string* why) {
  return Judge(plan, ground, move, nullptr, pondingMinDepthFt, pictureCells, ok, why);
}

GradingSearchResult SearchGradingGroup(const GradingOptimizationPlan& plan, const CadTin& ground, double targetNetFt3,
                                       const CadGradingOptimizeSettings& settings, const std::atomic<bool>* cancel,
                                       const std::function<void(const GradingAnswer&)>& onCandidate) {
  GradingSearchResult result;
  result.targetNetFt3 = targetNetFt3;
  const auto started = std::chrono::steady_clock::now();
  const auto timeLeft = [&] {
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    return seconds < settings.searchSeconds && !(cancel && cancel->load());
  };
  std::vector<GradingAnswer> seen;
  std::string lastWhy;
  // Keeps what a probe found, on this thread, in the order the probes were asked for.
  const auto record = [&](const Probe& probe) {
    if (probe.cancelled) result.cancelled = true;
    if (!probe.ok) {
      lastWhy = probe.why;
      return false;
    }
    seen.push_back(probe.answer);
    if (onCandidate) onCandidate(probe.answer);
    return true;
  };
  // Tries \p shapes kLanes at a time and moves \p current to the first that beats it, returning its index,
  // or shapes.size() when none does.
  const auto firstBetter = [&](const std::vector<std::vector<double>>& shapes, GradingAnswer* current) {
    for (size_t from = 0; from < shapes.size() && timeLeft(); from += kLanes) {
      const size_t room = static_cast<size_t>(std::max(0, kMaxEvaluations - result.evaluations));
      const size_t to = std::min({shapes.size(), from + kLanes, from + room});
      if (to <= from) break;
      std::vector<std::future<Probe>> running;
      for (size_t i = from; i < to; ++i)
        running.push_back(std::async(std::launch::async, TryShape, std::cref(plan), std::cref(ground), targetNetFt3,
                                     std::cref(settings), cancel, shapes[i]));
      result.evaluations += static_cast<int>(to - from);
      size_t found = shapes.size();
      for (size_t i = from; i < to; ++i) {
        Probe probe = running[i - from].get();
        if (record(probe) && found == shapes.size() && Better(probe.answer, *current)) {
          found = i;
          *current = std::move(probe.answer);
        }
      }
      if (found < shapes.size()) return found;
    }
    return shapes.size();
  };

  const size_t dims = plan.shapeSize;
  std::vector<double> first(dims), last(dims);
  {
    size_t at = 0;
    for (const auto& unit : plan.units)
      for (const double scale : unit.stepScale) {
        first[at] = kFirstStepFt * scale;
        last[at] = kLastStepFt * scale;
        ++at;
      }
  }
  GradingAnswer best;
  bool haveBest = false;
  // One unit that only shifts has nothing to search: its one coefficient is the raise itself.
  const bool searchShape = dims > 1;
  std::mt19937 rng(1783);
  std::uniform_real_distribution<double> unit(-2.0, 2.0);
  int quietStarts = 0;
  const int starts = searchShape ? std::min(kMaxStarts, 1 + 2 * static_cast<int>(dims)) : 1;
  for (int s = 0; s < starts && (s == 0 || timeLeft()) && result.evaluations < kMaxEvaluations; ++s) {
    ++result.starts;
    std::vector<double> shape(dims, 0.0);
    if (s > 0)
      for (size_t k = 0; k < dims; ++k) shape[k] = unit(rng) * first[k];
    ++result.evaluations;
    Probe opening = TryShape(plan, ground, targetNetFt3, settings, cancel, std::move(shape));
    if (!record(opening)) continue;
    GradingAnswer current = std::move(opening.answer);
    std::vector<double> step = first;
    while (searchShape && timeLeft() && result.evaluations < kMaxEvaluations) {
      // Every live coefficient, up then down, in order: the sweep takes the first that helps.
      std::vector<std::vector<double>> probes;
      for (size_t k = 0; k < dims; ++k) {
        if (step[k] < last[k]) continue;
        for (const double sign : {1.0, -1.0}) {
          std::vector<double> next = current.move.shape;
          next.resize(dims, 0.0);
          next[k] += sign * step[k];
          probes.push_back(std::move(next));
        }
      }
      if (probes.empty()) break;
      if (firstBetter(probes, &current) == probes.size())
        for (double& v : step) v *= 0.5;
    }
    if (!haveBest || Better(current, best)) {
      best = current;
      haveBest = true;
      quietStarts = 0;
    } else if (++quietStarts >= 2) {
      break;
    }
  }
  result.cancelled = result.cancelled || (cancel && cancel->load());
  if (!haveBest && settings.drainage && !result.cancelled) {
    bool ok = false;
    auto start = JudgeGradingAnswer(plan, ground, {}, settings.pondingMinDepthFt, kSearchPictureCells, &ok, &lastWhy);
    if (ok) {
      result.succeeded = true;
      result.answers.push_back(std::move(start));
      return result;
    }
  }
  if (!haveBest) {
    result.message = result.cancelled ? std::string("Stopped before any answer was found.")
                                      : (lastWhy.empty() ? std::string("No move reaches the target.") : lastWhy);
    if (!result.message.empty())
      result.message[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(result.message[0])));
    return result;
  }
  // The best three answers that differ from one another.
  std::stable_sort(seen.begin(), seen.end(), Better);
  for (const GradingAnswer& a : seen) {
    if (result.answers.size() >= 3) break;
    const bool distinct = std::none_of(result.answers.begin(), result.answers.end(), [&](const GradingAnswer& b) {
      return RmsMove(plan, a.move, b.move) < kDistinctFt;
    });
    if (distinct) result.answers.push_back(a);
  }
  result.succeeded = true;
  if (result.cancelled) result.message = "Stopped; this is the best answer so far.";
  return result;
}

bool GradingMoveIsShift(const GradingOptimizationPlan& plan, const GradingMove& move, double* dzFt) {
  if (plan.units.size() != 1) return false;
  const auto& unit = plan.units[0];
  const auto level = [](const std::array<double, 3>& m) { return m[1] == 0.0 && m[2] == 0.0; };
  if (unit.basis.size() > 1 || !std::all_of(unit.basis.begin(), unit.basis.end(), level) || !level(unit.particular))
    return false;
  *dzFt = UnitMoves(plan, move)[0][0];
  return true;
}

namespace {

/// "raise 0.9163 ft, tilted 1.20% falling toward 45 deg", or "stays at its height".
std::string DescribeUnitMove(const std::array<double, 3>& move, int precision) {
  const double dz = move[0], sx = move[1], sy = move[2];
  std::string text = std::abs(dz) < 0.5 * std::pow(10.0, -precision)
                         ? std::string("stays at its height")
                         : std::string(dz > 0.0 ? "raise " : "lower ") + FormatLinear(std::abs(dz), precision) + " ft";
  const double tilt = std::hypot(sx, sy) * 100.0;
  if (tilt >= 0.005) {
    text += ", tilted " + FormatLinear(tilt, 2) + "% falling toward " +
            FormatLinear(GoSurvey::Terrain::FallDirectionDeg(sx, sy), 0) + " deg";
  }
  return text;
}

}  // namespace

std::vector<std::string> DescribeGradingMove(const GradingOptimizationPlan& plan, const GradingMove& move,
                                             int precision) {
  std::vector<std::string> out;
  const auto moves = UnitMoves(plan, move);
  for (size_t u = 0; u < plan.units.size(); ++u)
    out.push_back("\"" + plan.units[u].name + "\": " + DescribeUnitMove(moves[u], precision));
  return out;
}

std::vector<std::string> DescribeGradingMemberMoves(const GradingOptimizationPlan& plan, const GradingMove& move,
                                                    int precision) {
  std::vector<std::string> out;
  const auto moves = UnitMoves(plan, move);
  for (size_t m = 0; m < plan.members.size(); ++m) {
    const int u = plan.unitOf[m];
    if (u >= 0) out.push_back(DescribeUnitMove(moves[static_cast<size_t>(u)], precision));
    else out.push_back(plan.members[m].mode == CadGradingGroupMember::Mode::Fixed ? "stays put: Fixed"
                                                                                 : "stays put: held");
  }
  return out;
}

void TallyGradingRules(GradingAnswer* answer) {
  answer->mustBroken = answer->shouldBroken = 0;
  answer->mustSeverity = answer->shouldSeverity = 0.0;
  for (const GradingRuleStatus& s : answer->rules) {
    if (s.met) continue;
    ++(s.must ? answer->mustBroken : answer->shouldBroken);
    (s.must ? answer->mustSeverity : answer->shouldSeverity) += Capped(s.severity);
  }
}

#include "GoSurvey/PointCloud/Deviation.hpp"

#include <algorithm>
#include <cmath>

namespace pointcloud {
namespace {

constexpr int kSteps = std::numeric_limits<Deviation>::max();

std::size_t Slot(Deviation d) { return static_cast<std::size_t>(static_cast<int>(d) + kSteps); }
Deviation AtSlot(std::size_t slot) { return static_cast<Deviation>(static_cast<int>(slot) - kSteps); }

}  // namespace

Deviation ToDeviation(double distance, double farthest) {
  return static_cast<Deviation>(std::lround(std::clamp(distance / farthest, -1.0, 1.0) * kSteps));
}

double ToDistance(Deviation deviation, double farthest) { return farthest * deviation / kSteps; }

std::array<DeviationBand, kDeviationBands> DeviationBands(double tolerance) {
  constexpr double kNoEnd = std::numeric_limits<double>::infinity();
  const double t = tolerance;
  return {{{{0.45f, 0.20f, 0.85f}, -kNoEnd, -4.0 * t},
           {{0.15f, 0.40f, 1.00f}, -4.0 * t, -2.0 * t},
           {{0.20f, 0.85f, 0.95f}, -2.0 * t, -t},
           {{0.25f, 0.80f, 0.30f}, -t, t},
           {{1.00f, 0.90f, 0.20f}, t, 2.0 * t},
           {{1.00f, 0.55f, 0.10f}, 2.0 * t, 4.0 * t},
           {{0.95f, 0.15f, 0.15f}, 4.0 * t, kNoEnd}}};
}

std::size_t DeviationBandOf(double distance, double tolerance) {
  constexpr std::size_t kMiddle = kDeviationBands / 2;
  const double off = std::fabs(distance);
  const std::size_t out = off <= tolerance ? 0 : off <= 2.0 * tolerance ? 1 : off <= 4.0 * tolerance ? 2 : 3;
  return distance < 0.0 ? kMiddle - out : kMiddle + out;
}

std::array<float, 3> DeviationColor(Deviation deviation, double farthest, double tolerance) {
  if (deviation == kNotCompared)
    return kNotComparedColor;
  static const std::array<DeviationBand, kDeviationBands> kColors = DeviationBands(1.0);
  return kColors[DeviationBandOf(ToDistance(deviation, farthest), tolerance)].color;
}

DeviationSummary::DeviationSummary(double farthest) : farthest_(farthest), counts_(2 * static_cast<std::size_t>(kSteps) + 1) {}

void DeviationSummary::add(double distance, const ray3d::Vec3& at) {
  ++compared_;
  sum_ += distance;
  sumOff_ += std::fabs(distance);
  sumSquares_ += distance * distance;
  ++counts_[Slot(ToDeviation(distance, farthest_))];
  if (distance > 0.0 && (!highest_ || distance > highest_->distance))
    highest_ = Worst{distance, at};
  if (distance < 0.0 && (!lowest_ || distance < lowest_->distance))
    lowest_ = Worst{distance, at};
}

double DeviationSummary::average() const { return compared_ > 0 ? sum_ / static_cast<double>(compared_) : 0.0; }
double DeviationSummary::averageOff() const { return compared_ > 0 ? sumOff_ / static_cast<double>(compared_) : 0.0; }
double DeviationSummary::rootMeanSquare() const {
  return compared_ > 0 ? std::sqrt(sumSquares_ / static_cast<double>(compared_)) : 0.0;
}

std::array<std::int64_t, kDeviationBands> DeviationSummary::inBands(double tolerance) const {
  // By the kept deviations, as the points are colored, so the counts are of what is seen.
  std::array<std::int64_t, kDeviationBands> in{};
  for (std::size_t i = 0; i < counts_.size(); ++i)
    if (counts_[i] > 0)
      in[DeviationBandOf(ToDistance(AtSlot(i), farthest_), tolerance)] += counts_[i];
  return in;
}

double DeviationSummary::within(double share) const {
  const double wanted = share * static_cast<double>(compared_);
  std::int64_t count = 0;
  for (int off = 0; off <= kSteps; ++off) {
    count += counts_[Slot(static_cast<Deviation>(off))];
    if (off > 0)
      count += counts_[Slot(static_cast<Deviation>(-off))];
    if (count > 0 && static_cast<double>(count) >= wanted)
      return ToDistance(static_cast<Deviation>(off), farthest_);
  }
  return 0.0;
}

}  // namespace pointcloud

#pragma once

#include <GoSurvey/Math/ray3d.hpp>

#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

namespace pointcloud {

/// How far a scan point is from what the scan is compared with, in two bytes: so many parts of the farthest distance that is
/// measured, above 0 in front or above and below 0 behind or below.
using Deviation = std::int16_t;
/// A point that was not compared: hidden, or with nothing near enough.
inline constexpr Deviation kNotCompared = std::numeric_limits<Deviation>::min();
/// \p distance is no more than \p farthest off.
[[nodiscard]] Deviation ToDeviation(double distance, double farthest);
[[nodiscard]] double ToDistance(Deviation deviation, double farthest);

/// One color of a comparison, for the distances from \ref low to \ref high.
struct DeviationBand {
  std::array<float, 3> color{};  ///< 0 to 1
  double low = 0.0, high = 0.0;
};
inline constexpr std::size_t kDeviationBands = 7;
/// The colors from the lowest distance to the highest. The middle one is what is within \p tolerance; past it a color
/// reaches to twice, four times and any more than the tolerance.
[[nodiscard]] std::array<DeviationBand, kDeviationBands> DeviationBands(double tolerance);
/// The one of \ref DeviationBands that \p distance is in.
[[nodiscard]] std::size_t DeviationBandOf(double distance, double tolerance);
/// The color of a scan point; grey for one that was not compared.
[[nodiscard]] std::array<float, 3> DeviationColor(Deviation deviation, double farthest, double tolerance);
inline constexpr std::array<float, 3> kNotComparedColor{0.35f, 0.35f, 0.35f};

/// Sums a comparison up. It keeps enough to be asked about any tolerance afterwards.
class DeviationSummary {
 public:
  struct Worst {
    double distance = 0.0;
    ray3d::Vec3 at;  ///< the scan point
  };

  explicit DeviationSummary(double farthest = 1.0);
  /// \p distance is of the scan point \p at. Points with nothing near enough go to \ref addNotCompared.
  void add(double distance, const ray3d::Vec3& at);
  void addNotCompared() { ++notCompared_; }

  [[nodiscard]] double farthest() const { return farthest_; }
  [[nodiscard]] std::int64_t compared() const { return compared_; }
  [[nodiscard]] std::int64_t notCompared() const { return notCompared_; }
  /// Of the distances with their signs, so what is high makes up for what is low.
  [[nodiscard]] double average() const;
  [[nodiscard]] double averageOff() const;      ///< of the distances without their signs
  [[nodiscard]] double rootMeanSquare() const;
  /// The points farthest above and below; none when no point is on that side.
  [[nodiscard]] const std::optional<Worst>& highest() const { return highest_; }
  [[nodiscard]] const std::optional<Worst>& lowest() const { return lowest_; }
  /// How many of the compared points are in each of \ref DeviationBands.
  [[nodiscard]] std::array<std::int64_t, kDeviationBands> inBands(double tolerance) const;
  /// The distance that \p share (0 to 1) of the compared points are within.
  [[nodiscard]] double within(double share) const;

 private:
  double farthest_;
  std::int64_t compared_ = 0, notCompared_ = 0;
  double sum_ = 0.0, sumOff_ = 0.0, sumSquares_ = 0.0;
  std::optional<Worst> highest_, lowest_;
  std::vector<std::int64_t> counts_;  ///< of points, by deviation
};

}  // namespace pointcloud

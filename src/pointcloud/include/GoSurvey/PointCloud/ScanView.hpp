#pragma once

#include <array>
#include <bitset>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include "GoSurvey/PointCloud/Deviation.hpp"
#include "GoSurvey/PointCloud/OctreeIndex.hpp"

/// What of a scan exists as far as the drawing is concerned (issue #1953): clips, classes and thinning. The scan and
/// its cache are never changed; a view is a short list of rules applied to every point read from the cache.
namespace pointcloud {

/// ASPRS classes GoSurvey itself assigns or names (LAS 1.4, table 17).
inline constexpr std::uint8_t kClassUnclassified = 1;
inline constexpr std::uint8_t kClassGround = 2;
inline constexpr std::uint8_t kClassNoise = 7;
/// The highest class the LAS and LAZ files GoSurvey writes can hold; \ref LasClass gives what a higher one becomes.
inline constexpr std::uint8_t kMaxLasClass = 31;
[[nodiscard]] constexpr std::uint8_t LasClass(std::uint8_t cls) {
  return cls <= kMaxLasClass ? cls : kClassUnclassified;
}
/// A number for a point that depends on where it is and nothing else, spread evenly over all 64-bit values. A sample is
/// the points with the lowest ones, and thinning keeps the lowest in each cube: so thinning a sample never leaves a
/// point that thinning the whole scan does not. \p x, \p y, \p z are cache coordinates.
[[nodiscard]] std::uint64_t PointPriority(double x, double y, double z);
/// Whether a sample of about one point in \p every has this one.
[[nodiscard]] bool InSample(double x, double y, double z, std::int64_t every);

/// The classes the LAS standard names: 0 to 18.
inline constexpr int kNamedClassCount = 19;
/// "Ground", or "Class 40" for one the standard leaves to the user.
[[nodiscard]] std::string ClassName(std::uint8_t cls);
/// The color a class is drawn in, 0 to 1.
[[nodiscard]] std::array<float, 3> ClassColor(std::uint8_t cls);

/// A prism: an outline in a plane, running along the plane's normal between two heights or without end. In cache
/// coordinates, so it moves with the cloud. A rectangle, a polygon and a 3D box are all one of these.
struct Region {
  std::array<double, 3> origin{0.0, 0.0, 0.0};
  std::array<double, 3> uAxis{1.0, 0.0, 0.0};  ///< the axes are of unit length and square to each other
  std::array<double, 3> vAxis{0.0, 1.0, 0.0};
  std::array<double, 3> nAxis{0.0, 0.0, 1.0};
  std::vector<double> outline;  ///< interleaved u,v; at least three corners, not closed
  double minN = -std::numeric_limits<double>::infinity();
  double maxN = std::numeric_limits<double>::infinity();

  [[nodiscard]] bool valid() const;
  [[nodiscard]] bool contains(double x, double y, double z) const;

  enum class Overlap : std::uint8_t { None, Partial, Whole };
  /// How much of \p box is inside. `Partial` may be answered for a box that is just outside or just inside.
  [[nodiscard]] Overlap overlap(const Bounds& box) const;
};

struct Clip {
  Region region;
  bool keepInside = true;
};

/// Points given another class by hand.
struct ClassEdit {
  Region region;
  std::uint8_t toClass = kClassUnclassified;
  /// What was hidden when it was painted: a point behind a clip or of a hidden class is not reclassified. One that
  /// only thinning left out is, or a painted area would come back speckled when the thinning is turned off.
  std::vector<Clip> clips;
  std::bitset<256> hiddenClasses;
};

/// The points of one leaf, or of a preview. Arrays run in parallel; all but the first may be empty.
struct PointSet {
  std::vector<double> xyz;
  std::vector<float> colorsRgb;
  std::vector<float> intensity;
  std::vector<std::uint8_t> classes;
  std::vector<Deviation> deviations;  ///< from what the scan is compared with

  [[nodiscard]] std::size_t count() const { return xyz.size() / 3; }
  /// Every channel is empty or has a value for each point.
  [[nodiscard]] bool consistent() const;
  void clear();
  void append(const PointSet& from, std::size_t index);
};

struct ScanView {
  std::vector<Clip> clips;            ///< a point must pass every one
  std::vector<ClassEdit> classEdits;  ///< in the order they were painted
  std::bitset<256> hiddenClasses;
  /// Thinning: one point is kept in each cube of this size, in cache units. 0 keeps every point; anything else is at
  /// least \ref kMinSpacing, or the cubes could not be counted.
  static constexpr double kMinSpacing = 1e-6;
  double spacing = 0.0;
  /// Names the class file beside the cache (see pointcloudcache::ClassFilePath) that holds classes a command worked
  /// out, used in place of the ones the scan came with. Empty: the scan's own.
  std::string classLayer;
  /// The regions painted before \ref classLayer was written, which has them in it already. Used only when its file is
  /// missing, so painting is not lost with it.
  std::vector<ClassEdit> layerEdits;

  /// True when it changes nothing.
  [[nodiscard]] bool empty() const;
  /// True when nothing in \p box can be seen.
  [[nodiscard]] bool hides(const Bounds& box) const;
  /// The class of a point that came with \p sourceClass, after the edits.
  [[nodiscard]] std::uint8_t classOf(double x, double y, double z, std::uint8_t sourceClass) const;
  [[nodiscard]] bool shows(double x, double y, double z, std::uint8_t effectiveClass) const;

  /// Brings \p points, all of them inside \p box, up to date: classes after the edits, hidden points removed, and the
  /// rest thinned. \p removed, when given, receives the removed points with the classes they came with, and
  /// \p keptSourceClasses the source classes of the kept ones.
  void apply(const Bounds& box, PointSet* points, PointSet* removed = nullptr,
             std::vector<std::uint8_t>* keptSourceClasses = nullptr) const;

  /// \p tree without the leaves that cannot be seen, so nothing spends its budget on them. Node numbers are kept.
  [[nodiscard]] Octree withoutHidden(Octree tree) const;
};

}  // namespace pointcloud

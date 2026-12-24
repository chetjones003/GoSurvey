#include <GoSurvey/Terrain/tinvolume.hpp>

#include <GoSurvey/Terrain/surfacevolume.hpp>

#include <cmath>
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

constexpr double kSameCornerFt = 1.0e-6;  // neighbouring pieces work out a shared corner to within rounding

/// Gives corners that several pieces share one vertex.
class CornerWeld {
 public:
  CornerWeld(TinBuildResult* tin, double originX, double originY) : tin_(tin), originX_(originX), originY_(originY) {}

  std::uint32_t Add(double x, double y, double z) {
    const std::int64_t i = static_cast<std::int64_t>(std::floor(x / kSameCornerFt - 0.5));
    const std::int64_t j = static_cast<std::int64_t>(std::floor(y / kSameCornerFt - 0.5));
    for (std::int64_t di = 0; di < 2; ++di)
      for (std::int64_t dj = 0; dj < 2; ++dj)
        if (const auto it = at_.find(Key(i + di, j + dj)); it != at_.end())
          return it->second;
    const auto index = static_cast<std::uint32_t>(tin_->vertsXyz.size() / 3);
    tin_->vertsXyz.insert(tin_->vertsXyz.end(), {x + originX_, y + originY_, z});
    at_.emplace(Key(static_cast<std::int64_t>(std::floor(x / kSameCornerFt)),
                    static_cast<std::int64_t>(std::floor(y / kSameCornerFt))),
                index);
    return index;
  }

 private:
  static std::pair<std::int64_t, std::int64_t> Key(std::int64_t i, std::int64_t j) { return {i, j}; }
  struct Hash {
    size_t operator()(const std::pair<std::int64_t, std::int64_t>& k) const {
      return std::hash<std::int64_t>{}(k.first * 1000003 ^ k.second);
    }
  };
  TinBuildResult* tin_;
  double originX_, originY_;
  std::unordered_map<std::pair<std::int64_t, std::int64_t>, std::uint32_t, Hash> at_;
};

}  // namespace

TinBuildResult BuildTinVolumeSurface(const std::vector<double>& baseVertsXyz,
                                     const std::vector<std::uint32_t>& baseIndices,
                                     const std::vector<double>& comparisonVertsXyz,
                                     const std::vector<std::uint32_t>& comparisonIndices,
                                     double originX, double originY) {
  TinBuildResult tin;
  CornerWeld weld(&tin, originX, originY);
  std::vector<std::uint32_t> ids;
  ForEachSurfaceOverlap(
      baseVertsXyz, baseIndices, comparisonVertsXyz, comparisonIndices, nullptr,
      [&](const std::vector<SurfaceOverlapPoint>& piece) {
        double area2 = 0.0;
        for (size_t i = 1; i + 1 < piece.size(); ++i)
          area2 += (piece[i].x - piece[0].x) * (piece[i + 1].y - piece[0].y) -
                   (piece[i].y - piece[0].y) * (piece[i + 1].x - piece[0].x);
        if (area2 < 1.0e-9)
          return;  // two triangles that only touch
        ids.clear();
        for (const SurfaceOverlapPoint& p : piece) {
          const std::uint32_t id = weld.Add(p.x, p.y, p.zComparison - p.zBase);
          if (ids.empty() || (ids.back() != id && ids.front() != id))
            ids.push_back(id);
        }
        for (size_t i = 1; i + 1 < ids.size(); ++i) {
          const double* a = &tin.vertsXyz[ids[0] * 3];
          const double* b = &tin.vertsXyz[ids[i] * 3];
          const double* c = &tin.vertsXyz[ids[i + 1] * 3];
          if ((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]) > 0.0)
            tin.indices.insert(tin.indices.end(), {ids[0], ids[i], ids[i + 1]});
        }
      });
  if (tin.indices.empty()) {
    TinBuildResult empty;
    empty.status = TinBuildStatus::TooFewPoints;
    empty.message = "The base and comparison surfaces have no common ground.";
    return empty;
  }
  tin.status = TinBuildStatus::Ok;
  return tin;
}

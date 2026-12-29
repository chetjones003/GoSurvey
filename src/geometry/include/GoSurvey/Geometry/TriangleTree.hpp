#pragma once

#include <GoSurvey/Math/ray3d.hpp>

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace geometry {

/// Makes triangles ready to tell inside from outside. When they close around a volume they are made to face out of it. When
/// they do not, they are a sheet without an inside: each is there twice, once facing each way.
void FaceOutward(const std::vector<double>& vertsXyz, std::vector<std::uint32_t>* indices);

/// Puts lids in place of the triangles that line holes: one over each of their openings, facing as the lining closes them.
void LidsForHoles(std::vector<double>* vertsXyz, std::vector<std::uint32_t>* lining);

/// Triangles in a tree of boxes, to find the nearest one to a place among a great many.
class TriangleTree {
 public:
  struct Box {
    std::array<double, 3> low{}, high{};

    [[nodiscard]] double distanceSquared(const ray3d::Vec3& p) const;
    /// How far apart two boxes are; 0 where they meet.
    [[nodiscard]] double distanceTo(const Box& other) const;
  };
  struct Nearest {
    /// Below 0 behind the triangle: inside, for the triangles of a closed solid that face out of it. Never below 0 for a
    /// sheet, see \ref FaceOutward.
    double distance = 0.0;
    ray3d::Vec3 at;  ///< on the triangle
  };

  TriangleTree() = default;
  /// \p indices are three to a triangle, counterclockwise seen from its front. Ones without an area, or that name a vertex
  /// that is not there, are left out.
  TriangleTree(const std::vector<double>& vertsXyz, const std::vector<std::uint32_t>& indices);

  [[nodiscard]] bool empty() const { return triangles_.empty(); }
  /// Around every triangle.
  [[nodiscard]] Box box() const { return nodes_.empty() ? Box{} : nodes_.front().box; }
  /// The place on the triangles nearest \p p, or nothing when that is farther than \p within.
  [[nodiscard]] std::optional<Nearest> nearest(const ray3d::Vec3& p, double within) const;

 private:
  struct Triangle {
    std::array<ray3d::Vec3, 3> corner;
    ray3d::Vec3 normal;  ///< of unit length
  };
  /// Its triangles are `first` to `first + count`; with a count of 0 it has two children, the next node and `first`.
  struct Node {
    Box box;
    std::uint32_t first = 0, count = 0;
  };
  void build(std::size_t first, std::size_t end);

  std::vector<Triangle> triangles_;
  std::vector<Node> nodes_;
};

}  // namespace geometry

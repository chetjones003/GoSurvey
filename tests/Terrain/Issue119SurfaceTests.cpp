#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <GoSurvey/Terrain/contourgen.hpp>
#include <GoSurvey/Terrain/gridsurface.hpp>
#include <GoSurvey/Terrain/surfacequery.hpp>
#include <GoSurvey/Terrain/surfacestats.hpp>
#include <GoSurvey/Terrain/tinbuild.hpp>

#include <limits>
#include <vector>

using Catch::Approx;

TEST_CASE("A grid is read from the triangles it is drawn with", "[req137][grid][issue1908]") {
  // One corner lifted 10: the contours, volumes and elevations all use the triangle below the diagonal.
  const double nan = std::numeric_limits<double>::quiet_NaN();
  TinBuildResult t;
  GridBuildDisplayTin(0.0, 0.0, 1.0, 1.0, 2, 2, {0.0, 10.0, 0.0, 0.0}, &t);
  double z = 0.0;
  REQUIRE(TinElevationAt(t.vertsXyz, t.indices, 0.5, 0.25, &z));
  CHECK(z == 2.5);
  // A node with no elevation takes its triangles with it.
  GridBuildDisplayTin(0.0, 0.0, 1.0, 1.0, 2, 2, {0.0, nan, 0.0, 0.0}, &t);
  CHECK(t.triangleCount() == 1);
  CHECK_FALSE(TinElevationAt(t.vertsXyz, t.indices, 0.75, 0.25, &z));
}

TEST_CASE("TIN ISurfaceQuery matches TinElevationAt", "[req137][query]") {
  std::vector<TinInputPoint> pts{{0, 0, 0.f}, {10, 0, 0.f}, {0, 10, 0.f}, {10, 10, 0.f}};
  const TinBuildResult t = BuildTin(pts);
  REQUIRE(t.ok());
  TinSurfaceQuery q(t.vertsXyz, t.indices);
  for (const auto& p : {std::pair<double, double>{2, 2}, {5, 1}, {8, 8}}) {
    double a = 0.0, b = 0.0;
    REQUIRE(TinElevationAt(t.vertsXyz, t.indices, p.first, p.second, &a));
    REQUIRE(q.elevationAt(p.first, p.second, &b));
    REQUIRE_THAT(a, Catch::Matchers::WithinAbs(b, 0.01));
  }
}

TEST_CASE("Due-east downhill reports aspect 90 and a slope angle", "[req138][aspect]") {
  // Z = -X: fall is due east.
  const std::vector<double> v{0.0, 0.0, 0.0, 10.0, 0.0, -10.0, 0.0, 10.0, 0.0};
  const std::vector<std::uint32_t> idx{0, 1, 2};
  TinSurfaceQuery q(v, idx);
  double asp = 0.0, ang = 0.0, z = 0.0;
  REQUIRE(q.elevationAt(2.0, 2.0, &z));
  REQUIRE(q.aspectDegAt(2.0, 2.0, &asp));
  REQUIRE(q.slopeAngleDegAt(2.0, 2.0, &ang));
  REQUIRE_THAT(asp, Catch::Matchers::WithinAbs(90.0, 1.0));
  REQUIRE(ang > 0.5);
}

TEST_CASE("Query miss does not invent a slope", "[req138][outside]") {
  const std::vector<double> v{0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0, 0.0};
  const std::vector<std::uint32_t> idx{0, 1, 2};
  TinSurfaceQuery q(v, idx);
  double pct = 0.0;
  REQUIRE_FALSE(q.slopePercentAt(50.0, 50.0, &pct));
}

TEST_CASE("Chaikin increases open contour vertex count", "[req138][smooth]") {
  ContourResult r;
  r.vertsXyz = {0.f, 0.f, 1.f, 10.f, 0.f, 1.f, 20.f, 0.f, 1.f};
  r.offsets = {0, 3};
  r.levels = {1.0};
  r.closed = {0};
  const int before = static_cast<int>(r.vertsXyz.size() / 3);
  SmoothContoursChaikin(&r, 1);
  REQUIRE(static_cast<int>(r.vertsXyz.size() / 3) > before);
}

TEST_CASE("Zero label spacing emits no labels", "[req138][labels]") {
  ContourResult r;
  r.vertsXyz = {0.f, 0.f, 1.f, 10.f, 0.f, 1.f};
  r.offsets = {0, 2};
  r.levels = {1.0};
  r.closed = {0};
  std::vector<ContourLabelPoint> labs;
  CollectContourLabels(r, 0.0, &labs);
  REQUIRE(labs.empty());
  CollectContourLabels(r, 5.0, &labs);
  REQUIRE_FALSE(labs.empty());
}

TEST_CASE("Interior edge swap changes two triangles", "[req139][swap]") {
  std::vector<double> verts{0, 0, 0, 10, 0, 0, 10, 10, 0, 0, 10, 0};
  std::vector<std::uint32_t> idx{0, 1, 2, 0, 2, 3};
  const auto a = idx;
  REQUIRE(TinSwapInteriorEdgeNear(verts, idx, 5.0, 5.0));
  REQUIRE(idx != a);
  REQUIRE(idx.size() == 6);
  std::vector<std::uint32_t> miss = a;
  REQUIRE_FALSE(TinSwapInteriorEdgeNear(verts, miss, 100.0, 100.0));
  REQUIRE(miss == a);
}

TEST_CASE("Interior edge swap is refused when the new diagonal is not inside the quad", "[req139][swap]") {
  std::vector<double> verts{0.0, 0.0, 0.0, 5.0, 0.0, 0.0, 1.0, 1.0, 0.0, 0.0, 5.0, 0.0};
  std::vector<std::uint32_t> idx{0, 1, 2, 0, 2, 3};
  const auto original = idx;
  REQUIRE_FALSE(TinSwapInteriorEdgeNear(verts, idx, 0.5, 0.5));
  REQUIRE(idx == original);
}

TEST_CASE("Deleting an interior edge removes both triangles", "[req150][tin]") {
  std::vector<double> verts{0, 0, 0, 10, 0, 0, 10, 10, 0, 0, 10, 0};
  std::vector<std::uint32_t> idx{0, 1, 2, 0, 2, 3};
  REQUIRE(TinDeleteInteriorEdgeNear(idx, verts, 5.0, 5.0));
  REQUIRE(idx.size() < 6);
  std::vector<std::uint32_t> miss{0, 1, 2, 0, 2, 3};
  REQUIRE_FALSE(TinDeleteInteriorEdgeNear(miss, verts, 100.0, 100.0));
  REQUIRE(miss.size() == 6);
}

TEST_CASE("One-triangle stats min area equals max area", "[req140][stats]") {
  const std::vector<double> verts{0.0, 0.0, 0.0, 10.0, 0.0, 0.0, 0.0, 10.0, 0.0};
  const std::vector<std::uint32_t> idx{0, 1, 2};
  const SurfaceStats s = ComputeSurfaceStats(verts, idx);
  REQUIRE(s.built);
  REQUIRE(s.triangles == 1);
  CHECK(s.minTriArea2d == Approx(s.maxTriArea2d));
  CHECK(s.minTriArea2d == Approx(50.0));
}

TEST_CASE("Grid volume with no overlapping finite nodes is refused", "[req137][gridvol]") {
  const std::vector<double> a{0.f, 0.f, 0.f, 0.f};
  const float n = std::numeric_limits<float>::quiet_NaN();
  const std::vector<double> b{n, n, n, n};
  std::vector<double> out;
  std::string why;
  REQUIRE_FALSE(GridVolumeSubtract(0, 0, 1, 1, 2, 2, a, b, &out, &why));
  REQUIRE(out.empty());
}

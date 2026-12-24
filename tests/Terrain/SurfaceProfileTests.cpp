#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <GoSurvey/Survey/AlignmentGroundModel.hpp>
#include <GoSurvey/Terrain/surfacequery.hpp>

#include <cmath>
#include <vector>

namespace {

std::vector<alignment::GroundPoint> Profile(const std::vector<double>& xyz, const std::vector<std::uint32_t>& faces,
                                            const alignment::Alignment& a, double interval) {
  const TinSurfaceQuery q(xyz, faces);
  std::vector<alignment::GroundPoint> samples;
  std::string err;
  REQUIRE(alignment::SampleGround(a, q, interval, 1000, &samples, &err));
  alignment::AddGroundBreaks(a, xyz, faces, [&q](double x, double y, double* z) { return q.elevationAt(x, y, z); }, &samples);
  return samples;
}

alignment::Alignment East(double x, double y, double length) {
  alignment::Alignment a;
  REQUIRE(a.AppendTangent({x, y}, alignment::kPi / 2.0, length));
  return a;
}

}  // namespace

TEST_CASE("A profile holds the ridge between two samples", "[req145][profile][issue1908]") {
  // A ridge along x = 3.7, 5 ft up; one sample a hundred feet would step over it.
  const std::vector<double> v{0, 0, 100, 3.7, 0, 105, 10, 0, 100, 10, 10, 100, 3.7, 10, 105, 0, 10, 100};
  const std::vector<std::uint32_t> f{0, 1, 4, 0, 4, 5, 1, 2, 3, 1, 3, 4};
  double high = 0.0;
  for (const auto& p : Profile(v, f, East(0.0, 2.0, 10.0), 100.0)) {
    REQUIRE(p.hasGround);
    if (p.ground > high) high = p.ground;
  }
  CHECK(high == Catch::Approx(105.0).epsilon(1e-13));
}

TEST_CASE("A profile off the surface has no ground, and a gap is not bridged", "[req145][profile][issue1908]") {
  const std::vector<double> v{0, 0, 1, 1, 0, 1, 0, 1, 1, 1.5, 0, 2, 3, 0, 2, 1.5, 1, 2};
  const std::vector<std::uint32_t> f{0, 1, 2, 3, 4, 5};
  for (const auto& p : Profile(v, f, East(50.0, 50.0, 10.0), 1.0)) CHECK_FALSE(p.hasGround);
  bool open = false;
  for (const auto& p : Profile(v, f, East(0.1, 0.1, 2.0), 100.0))
    if (p.point.x > 0.9 && p.point.x < 1.5) open = open || !p.hasGround;
  CHECK(open);
}

#include <GoSurvey/Geometry/brep.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <initializer_list>
#include <utility>
#include <vector>

namespace {

constexpr double pi = 3.14159265358979323846;

brep::Profile MeridionalProfile(std::initializer_list<ucs::Point2D> points) {
  brep::Profile profile;
  REQUIRE(ucs::FromNormal({}, {0, -1, 0}, &profile.plane));
  for (const auto& p : points)
    profile.vertices.push_back({p.x, 0, p.y});
  profile.edges.resize(profile.vertices.size());
  return profile;
}

void CheckVolume(const brep::Solid& solid, double volume, int euler) {
  REQUIRE(brep::Validate(solid) == brep::Problem::Ok);
  const auto mass = brep::ComputeMassProperties(solid);
  REQUIRE(mass.valid);
  REQUIRE(mass.volume == Catch::Approx(volume).epsilon(1e-8));
  // The B-rep diagnostic counts each face once. Every inner loop reduces its contribution by one.
  int characteristic = brep::EulerCharacteristic(solid);
  for (const auto& face : solid.faces)
    characteristic -= static_cast<int>(face.loops.size()) - 1;
  REQUIRE(characteristic == euler);
}

}  // namespace

TEST_CASE("REVOLVE builds the inner walls and shoulder of a stepped bore", "[stepped-bore]") {
  const auto profile = MeridionalProfile({{1, 0}, {6, 0}, {6, 4}, {5, 4}, {3.5, 10},
                                         {3, 10}, {3, 7}, {1, 7}});
  const double volume = pi * (144.0 + 2 * (25.0 + 17.5 + 12.25) - 7.0 - 27.0);
  double angle = 2 * pi;
  int euler = 0;
  SECTION("full turn") {}
  SECTION("negative quarter turn") {
    angle = -pi / 2;
    euler = 2;
  }
  brep::Solid flange;
  brep::Problem why;
  REQUIRE(brep::Revolve(profile, {}, {0, 0, 1}, angle, &flange, &why));
  CheckVolume(flange, volume * std::abs(angle) / (2 * pi), euler);
  brep::Tessellation mesh;
  REQUIRE(brep::Tessellate(flange, 0.01, &mesh, &why));
  REQUIRE(mesh.triangleCount() > 0);
}

TEST_CASE("SUBTRACT makes a socket and through-bore in either order", "[stepped-bore]") {
  // r6 rim for z[0,4], tapered r4 to r3.5 hub for z[4,10], and one r0.8 bolt hole in the rim.
  auto profile = MeridionalProfile({{0, 0}, {6, 0}, {6, 4}, {4, 4}, {3.5, 10}, {0, 10}});
  brep::Solid flange;
  brep::Problem why;
  bool recessed = false;
  bool throughFirst = false;
  bool throughCircle = true;
  SECTION("counterbore cylinder followed by a through-bore circle") {}
  SECTION("counterbore cylinder followed by a through-bore cylinder") { throughCircle = false; }
  SECTION("through-bore cylinder first") {
    throughFirst = true;
    throughCircle = false;
  }
  SECTION("through-bore circle first") { throughFirst = true; }
  SECTION("revolved recess first") {
    profile = MeridionalProfile({{0, 0}, {6, 0}, {6, 4}, {4, 4}, {3.5, 10},
                                 {3, 10}, {3, 7}, {0, 7}});
    recessed = true;
  }
  REQUIRE(brep::Revolve(profile, {}, {0, 0, 1}, 2 * pi, &flange, &why));
  brep::Solid socket;
  REQUIRE(brep::MakeCylinder(ucs::Ucs{{0, 0, 7}}, 3, 4, &socket, &why));
  brep::Solid through;
  REQUIRE(brep::MakeCylinder(ucs::Ucs{{0, 0, -1}}, 1, 12, &through, &why));
  const auto subtract = [&](const brep::Solid& cutter) {
    std::vector<brep::Solid> result;
    REQUIRE(brep::BooleanSubtract(flange, cutter, &result, &why));
    REQUIRE(result.size() == 1);
    flange = std::move(result.front());
  };
  brep::Solid bored;
  if (throughFirst && throughCircle) {
    REQUIRE(brep::SubtractCircleThrough(flange, {}, {0, 0, 1}, 1, &bored, &why));
    flange = std::move(bored);
  } else if (!recessed) {
    subtract(throughFirst ? through : socket);
  }
  REQUIRE(brep::SubtractCircleThrough(flange, {5, 0, 0}, {0, 0, 1}, 0.8, &bored, &why));
  flange = std::move(bored);
  if (throughFirst) {
    subtract(socket);
  } else if (throughCircle) {
    REQUIRE(brep::SubtractCircleThrough(flange, {}, {0, 0, 1}, 1, &bored, &why));
    flange = std::move(bored);
  } else {
    subtract(through);
  }
  // Remove the r3 socket for 3 units, r1 through-bore for the other 7, and the bolt hole.
  CheckVolume(flange, pi * (144.0 + 84.5 - 27.0 - 7.0 - 2.56), -2);

  // A wider cutter that breaks into the bolt hole would require trimming its walls.
  brep::Solid overlapping;
  REQUIRE(brep::MakeCylinder(ucs::Ucs{{0, 0, -1}}, 4.5, 3, &overlapping, &why));
  std::vector<brep::Solid> refused;
  REQUIRE_FALSE(brep::BooleanSubtract(flange, overlapping, &refused, &why));
  REQUIRE(refused.empty());
}

TEST_CASE("SUBTRACT through a revolved recess preserves its beveled mouth", "[stepped-bore]") {
  const auto profile = MeridionalProfile({{0, 0}, {6, 0}, {6, 10}, {4, 10},
                                         {3, 9}, {3, 7}, {0, 7}});
  brep::Solid flange, cutter;
  brep::Problem why;
  REQUIRE(brep::Revolve(profile, {}, {0, 0, 1}, 2 * pi, &flange, &why));
  REQUIRE(brep::MakeCylinder(ucs::Ucs{{0, 0, -1}}, 1, 12, &cutter, &why));
  std::vector<brep::Solid> result;
  REQUIRE(brep::BooleanSubtract(flange, cutter, &result, &why));
  REQUIRE(result.size() == 1);
  // Subtract the socket cylinder, the frustum at its mouth, and the narrow through-bore.
  CheckVolume(result.front(), pi * (360.0 - 18.0 - 37.0 / 3.0 - 7.0), 0);
}

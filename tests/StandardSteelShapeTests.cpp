// The steel shapes of the AISC tables as solids (issue #1953).

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <GoSurvey/Document/StandardSteelShapes.hpp>

#include <set>

namespace {

double OutlineArea(const StandardSteelShape& s) {
  const auto c = SteelOutline(s);
  double twice = 0.0;
  for (std::size_t i = 0; i < c.size(); ++i) {
    const auto& a = c[i];
    const auto& b = c[(i + 1) % c.size()];
    twice += a.x * b.y - a.y * b.x;
  }
  return 0.5 * twice;
}

}  // namespace

TEST_CASE("Steel shapes are the size their tables say", "[steel][issue1953]") {
  const StandardSteelShape* w = FindStandardSteelShape("w12X26");
  REQUIRE(w);
  CHECK(w->depth * 12.0 == Catch::Approx(12.2));
  CHECK(w->width * 12.0 == Catch::Approx(6.49));
  // 26 pounds a foot at 490 pounds a cubic foot; the fillets are left out.
  CHECK(OutlineArea(*w) * 490.0 == Catch::Approx(26.0).epsilon(0.05));
  CHECK_FALSE(FindStandardSteelShape("W12x27"));
  std::set<std::string> names;
  for (const StandardSteelShape& s : StandardSteelShapes()) {
    INFO(s.name);
    CHECK(names.insert(s.name).second);
    CHECK(OutlineArea(s) > 0.0);
    CHECK(2.0 * s.flange < s.depth);
    CHECK(s.web < s.width);
  }
}

TEST_CASE("Every kind of steel makes a valid solid", "[steel][issue1953]") {
  ucs::Ucs frame;
  frame.origin = {10, 20, 30};
  for (const char* name : {"W12x26", "C8x11.5", "L4x3x1/4", "HSS6x4x1/4"}) {
    INFO(name);
    const StandardSteelShape* shape = FindStandardSteelShape(name);
    REQUIRE(shape);
    brep::Solid solid;
    brep::Problem why;
    REQUIRE(MakeSteelMember(*shape, frame, 8.0, &solid, &why));
    CHECK(brep::IsValid(solid));
  }
}

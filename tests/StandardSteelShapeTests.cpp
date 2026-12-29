// The steel shapes of the AISC tables as solids (issue #1953), and the European ones (issue #1988).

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
  const StandardSteelShape* w = FindStandardSteelShape("w12X26", SteelStandard::Aisc);
  REQUIRE(w);
  CHECK(w->depth * 12.0 == Catch::Approx(12.2));
  CHECK(w->width * 12.0 == Catch::Approx(6.49));
  // 26 pounds a foot at 490 pounds a cubic foot; the fillets are left out.
  CHECK(OutlineArea(*w) * 490.0 == Catch::Approx(26.0).epsilon(0.05));
  CHECK_FALSE(FindStandardSteelShape("W12x27", SteelStandard::Aisc));
  std::set<std::string> names;
  for (const SteelStandard standard : {SteelStandard::Aisc, SteelStandard::European})
    for (const StandardSteelShape& s : StandardSteelShapes(standard)) {
      INFO(s.name);
      CHECK(names.insert(s.name).second);
      CHECK(OutlineArea(s) > 0.0);
      CHECK(2.0 * s.flange < s.depth);
      CHECK(s.web < s.width);
    }
}

TEST_CASE("European steel weighs what its tables say", "[steel][issue1988]") {
  struct Case {
    const char* name;
    double depth, width, kgPerMeter;
  };
  // The fillets are left out: more of a small shape.
  for (const Case& c : {Case{"IPE80", 80, 46, 6.0}, Case{"IPE300", 300, 150, 42.2}, Case{"hea200", 190, 200, 42.3}, Case{"HEB200", 200, 200, 61.3},
                        Case{"HEB1000", 1000, 300, 314.0}, Case{"HEM300", 340, 310, 237.9}}) {
    INFO(c.name);
    CHECK_FALSE(FindStandardSteelShape(c.name, SteelStandard::Aisc));  // not among the AISC ones
    const StandardSteelShape* s = FindStandardSteelShape(c.name, SteelStandard::European);
    REQUIRE(s);
    constexpr double kFoot = 304.8;
    CHECK(s->depth * kFoot == Catch::Approx(c.depth));
    CHECK(s->width * kFoot == Catch::Approx(c.width));
    CHECK(OutlineArea(*s) * 0.3048 * 0.3048 * 7850.0 == Catch::Approx(c.kgPerMeter).epsilon(0.06));
  }
  CHECK_FALSE(FindStandardSteelShape("W12x26", SteelStandard::European));
}

TEST_CASE("Every kind of steel makes a valid solid", "[steel][issue1953]") {
  ucs::Ucs frame;
  frame.origin = {10, 20, 30};
  for (const char* name : {"W12x26", "C8x11.5", "L4x3x1/4", "HSS6x4x1/4"}) {
    INFO(name);
    const StandardSteelShape* shape = FindStandardSteelShape(name, SteelStandard::Aisc);
    REQUIRE(shape);
    brep::Solid solid;
    brep::Problem why;
    REQUIRE(MakeSteelMember(*shape, frame, 8.0, &solid, &why));
    CHECK(brep::IsValid(solid));
  }
}

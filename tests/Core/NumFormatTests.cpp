// Regression tests for centralized display-precision formatting (NumFormat.hpp).
// Guards the single source of truth that unifies user-facing coordinate/length
// readouts; before this helper existed, each readout hard-coded its own decimal
// count (status bar 3, dimensions/properties 4, ID/INVERSE/survey 6), which is
// the bug this fix resolves. Pure compute — no UI/GL (ADR-002).

#include <catch2/catch_test_macros.hpp>

#include <GoSurvey/Core/NumFormat.hpp>

TEST_CASE("FloatFmt builds a printf token for the requested precision", "[numformat]") {
    REQUIRE(DisplayFloatFmt(0) == "%.0f");
    REQUIRE(DisplayFloatFmt(4) == "%.4f");
    REQUIRE(DisplayFloatFmt(6) == "%.6f");
}

TEST_CASE("FormatLinear rounds to the requested decimal places", "[numformat]") {
    // Same stored value renders at different precisions on demand — this is what
    // makes every readout honor one configurable setting.
    const double v = 1.23456789;
    REQUIRE(FormatLinear(v, 4) == "1.2346");
    REQUIRE(FormatLinear(v, 6) == "1.234568");
    REQUIRE(FormatLinear(v, 0) == "1");
    REQUIRE(FormatLinear(2.0, 4) == "2.0000");
}

TEST_CASE("Out-of-range precision is clamped, not crashed", "[numformat]") {
    REQUIRE(DisplayPrecisionClamp(-3) == 0);
    REQUIRE(DisplayPrecisionClamp(99) == 12);
    REQUIRE(FormatLinear(1.0, 99) == FormatLinear(1.0, 12));
}

TEST_CASE("Halves round as by hand, however the value was computed", "[numformat][issue1906]") {
    REQUIRE(FormatLinear(23.245, 2) == "23.25");
    REQUIRE(FormatLinear(23.244999999999891, 2) == "23.25");  // 1023.245 - 1000
    REQUIRE(FormatLinear(-23.245, 2) == "-23.25");
    REQUIRE(FormatLinear(23.2449, 2) == "23.24");
    REQUIRE(FormatLinear(0.5, 0) == "1");
    REQUIRE(FormatLinear(-0.00001, 4) == "0.0000");
    REQUIRE(FormatLinear(0.123456789012, 12) == "0.123456789012");
}

TEST_CASE("A printed sentence rounds halves as by hand", "[numformat][issue1908]") {
    char buf[200];
    PrintRounded(buf, sizeof(buf), "%s %zu at %.3f, 100%% of %8.2f and %-9.1f|%d %.12f %g", "PI", size_t{7}, 100.0625, 23.244999999999891, -0.04, 3,
                 0.125, 0.5);
    REQUIRE(std::string(buf) == "PI 7 at 100.063, 100% of    23.25 and 0.0      |3 0.125000000000 0.5");
    PrintRounded(buf, sizeof(buf), "%.*f %.2f %5d %.0f", 1, 0.25, 0.125, 12, 2.5);
    REQUIRE(std::string(buf) == "0.2 0.13    12 3");
    PrintRounded(buf, sizeof(buf), "nothing to round");
    REQUIRE(std::string(buf) == "nothing to round");
}

// Civil 3D prints these with halves to the even digit (.16, .92, .16); GoSurvey rounds halves up by decision.
TEST_CASE("Survey coordinates round halves up", "[numformat]") {
    CHECK(FormatLinear(2100512.165, 2) == "2100512.17");
    CHECK(FormatLinear(2100640.925, 2) == "2100640.93");
    CHECK(FormatLinear(2100770.165, 2) == "2100770.17");
    CHECK(FormatLinear(2100900.035, 2) == "2100900.04");
    CHECK(FormatLinear(2100512.1649, 2) == "2100512.16");
    CHECK(FormatLinear(24.645, 2) == "24.65");
}

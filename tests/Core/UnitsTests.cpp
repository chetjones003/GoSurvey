#include <GoSurvey/Core/Units.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using Catch::Approx;
using GoSurvey::Core::ParseLinearMeasurement;

TEST_CASE("INSUNITS convert to meters with the selected foot definition") {
  CHECK(GoSurvey::Core::MetersPerInsUnit(1, false) == Approx(0.0254));
  CHECK(GoSurvey::Core::MetersPerInsUnit(2, true) == Approx(1200.0 / 3937.0));
  CHECK(GoSurvey::Core::MetersPerInsUnit(2, false) == Approx(0.3048));
  CHECK(GoSurvey::Core::MetersPerInsUnit(4, false) == Approx(0.001));
  CHECK(GoSurvey::Core::MetersPerInsUnit(6, false) == Approx(1.0));
}

TEST_CASE("Unknown and unitless INSUNITS codes convert to zero meters") {
  CHECK(GoSurvey::Core::MetersPerInsUnit(0, false) == 0.0);
  CHECK(GoSurvey::Core::MetersPerInsUnit(3, false) == 0.0);
  CHECK(GoSurvey::Core::MetersPerInsUnit(1000, false) == 0.0);
}

TEST_CASE("ParseLinearMeasurement reads decimals, fractions, and feet-and-inches variations") {
  auto parse = [](const char* text, int insUnits = 2, bool usSurvey = false) {
    double v = -999.0;
    REQUIRE(ParseLinearMeasurement(text, &v, insUnits, usSurvey));
    return v;
  };

  // Decimals & scientific
  CHECK(parse("5.5") == Approx(5.5));
  CHECK(parse("  -5.5  ") == Approx(-5.5));
  CHECK(parse("+5.5") == Approx(5.5));
  CHECK(parse(".5") == Approx(0.5));
  CHECK(parse("5.") == Approx(5.0));
  CHECK(parse("1.5e2") == Approx(150.0));
  CHECK(parse("0") == Approx(0.0));

  // Unitless fractions & mixed numbers
  CHECK(parse("1/2") == Approx(0.5));
  CHECK(parse("3/4") == Approx(0.75));
  CHECK(parse("8 1/2") == Approx(8.5));
  CHECK(parse("8-1/2") == Approx(8.5));
  CHECK(parse("-8 1/2") == Approx(-8.5));
  CHECK(parse("-8-1/2") == Approx(-8.5));

  // Feet & inches variations (default drawing units = Feet)
  const double fiveEight = 5.0 + 8.0 / 12.0;
  const double fiveEightHalf = 5.0 + 8.5 / 12.0;
  CHECK(parse("5'8\"") == Approx(fiveEight));
  CHECK(parse("5' 8\"") == Approx(fiveEight));
  CHECK(parse("5'-8\"") == Approx(fiveEight));
  CHECK(parse("5' - 8\"") == Approx(fiveEight));
  CHECK(parse("5'8") == Approx(fiveEight));
  CHECK(parse("5' 8") == Approx(fiveEight));
  CHECK(parse("5'-8") == Approx(fiveEight));
  CHECK(parse("5' 8 1/2\"") == Approx(fiveEightHalf));
  CHECK(parse("5'-8 1/2\"") == Approx(fiveEightHalf));
  CHECK(parse("5'8 1/2\"") == Approx(fiveEightHalf));
  CHECK(parse("5'8-1/2\"") == Approx(fiveEightHalf));
  CHECK(parse("5'-8-1/2\"") == Approx(fiveEightHalf));
  CHECK(parse("5' 8-1/2\"") == Approx(fiveEightHalf));
  CHECK(parse("5' 8 1/2") == Approx(fiveEightHalf));
  CHECK(parse("5' 8.5\"") == Approx(fiveEightHalf));
  CHECK(parse("5' 1/2\"") == Approx(5.0 + 0.5 / 12.0));
  CHECK(parse("5'-0 3/4\"") == Approx(5.0 + 0.75 / 12.0));
  CHECK(parse("5'") == Approx(5.0));
  CHECK(parse("5.5'") == Approx(5.5));
  CHECK(parse("5 1/2'") == Approx(5.5));
  CHECK(parse("250 ft") == Approx(250.0));
  CHECK(parse("250ft") == Approx(250.0));
  CHECK(parse("8\"") == Approx(8.0 / 12.0));
  CHECK(parse("8 1/2\"") == Approx(8.5 / 12.0));
  CHECK(parse("8-1/2\"") == Approx(8.5 / 12.0));
  CHECK(parse("1/2\"") == Approx(0.5 / 12.0));
  CHECK(parse("6 in") == Approx(0.5));
  CHECK(parse("6in") == Approx(0.5));
  CHECK(parse("5' 8in") == Approx(fiveEight));

  // Negative feet & inches apply sign to the whole measurement
  CHECK(parse("-5'8\"") == Approx(-fiveEight));
  CHECK(parse("-5' 8 1/2\"") == Approx(-fiveEightHalf));
  CHECK(parse("-8 1/2\"") == Approx(-8.5 / 12.0));
  CHECK(parse("-0'0\"") == 0.0);

  // Unicode primes, quotes, and dashes
  CHECK(parse("5\xE2\x80\xB2" "8\xE2\x80\xB3") == Approx(fiveEight));
  CHECK(parse("5\xE2\x80\x99\xE2\x80\x93" "8 1/2\xE2\x80\x9D") == Approx(fiveEightHalf));

  // Drawing units conversion
  CHECK(parse("5'8\"", /*insUnits=*/1) == Approx(68.0));
  CHECK(parse("5' 8 1/2\"", /*insUnits=*/1) == Approx(68.5));
  CHECK(parse("8\"", /*insUnits=*/1) == Approx(8.0));
  CHECK(parse("5.5", /*insUnits=*/1) == Approx(5.5));  // unitless stays in drawing units
  CHECK(parse("1'", /*insUnits=*/6, false) == Approx(0.3048));
  CHECK(parse("1'", /*insUnits=*/4, false) == Approx(304.8));
  CHECK(parse("1'", /*insUnits=*/6, true) == Approx(1200.0 / 3937.0));
}

TEST_CASE("ParseLinearMeasurement rejects malformed and ambiguous inputs") {
  auto rejects = [](const char* text) {
    double v = 42.0;
    CHECK_FALSE(ParseLinearMeasurement(text, &v));
    CHECK(v == 42.0);
  };

  rejects("");
  rejects("   ");
  rejects("'");
  rejects("\"");
  rejects("5''");
  rejects("5'6'");
  rejects("5'-");
  rejects("5'-\"");
  rejects("5'\"");
  rejects("5'8\"\"");
  rejects("5'8\"x");
  rejects("5' --8\"");
  rejects("1/0");
  rejects("5' 8 1/0\"");
  rejects("5 6");
  rejects("30,40");
  rejects("2x");
  rejects("12..5");
  rejects("0x10");
  rejects("nan");
  rejects("inf");
  rejects("45-30");
  rejects("- 5");
  rejects("left");
  rejects("min");
}

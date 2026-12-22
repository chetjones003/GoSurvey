// Tests for configurable angle DISPLAY formatting (AngleFormat.hpp, REQ-021).
// The parity case is the regression guard: at default settings the new formatter
// formats zero-pad minutes and seconds (DMS, °/'/" symbols, 1-decimal seconds).
// Pure compute — no UI/GL (ADR-002).

#include <catch2/catch_test_macros.hpp>

#include <GoSurvey/Core/AngleFormat.hpp>

namespace {
const char* DEG = "\xc2\xb0";  // UTF-8 degree sign, as the app emits it
}

TEST_CASE("Default settings reproduce the pre-feature DMS bearing", "[angle][parity]") {
    AngleDisplaySettings def;  // DegMinSec, precision 1, clockwise, base north
    REQUIRE(FormatBearing(0.0, def)   == std::string("0") + DEG + "00'00.0\"");
    REQUIRE(FormatBearing(45.5, def)  == std::string("45") + DEG + "30'00.0\"");
    REQUIRE(FormatBearing(90.0, def)  == std::string("90") + DEG + "00'00.0\"");
    REQUIRE(FormatBearing(359.5, def) == std::string("359") + DEG + "30'00.0\"");
}

TEST_CASE("Decimal degrees honors precision", "[angle]") {
    AngleDisplaySettings s; s.type = AngleDisplayType::DecimalDegrees; s.precision = 4;
    REQUIRE(FormatBearing(45.1234567, s) == std::string("45.1235") + DEG);
    s.precision = 0;
    REQUIRE(FormatBearing(45.6, s) == std::string("46") + DEG);
}

TEST_CASE("Surveyor's units render the correct quadrant", "[angle]") {
    AngleDisplaySettings s; s.type = AngleDisplayType::Surveyor; s.precision = 0;
    REQUIRE(FormatBearing(45.0,  s) == std::string("N 45") + DEG + "00'00\" E");
    REQUIRE(FormatBearing(135.0, s) == std::string("S 45") + DEG + "00'00\" E");
    REQUIRE(FormatBearing(225.0, s) == std::string("S 45") + DEG + "00'00\" W");
    REQUIRE(FormatBearing(315.0, s) == std::string("N 45") + DEG + "00'00\" W");
}

TEST_CASE("Direction and base angle shift the displayed value", "[angle]") {
    AngleDisplaySettings s; s.type = AngleDisplayType::DecimalDegrees; s.precision = 2;
    // Base = East (90° CW from north), clockwise: a north-pointing bearing reads 270.
    s.baseDeg = 90.0; s.clockwise = true;
    REQUIRE(FormatBearing(90.0, s)  == std::string("0.00") + DEG);   // east is now 0
    REQUIRE(FormatBearing(0.0, s)   == std::string("270.00") + DEG); // north is 270 CW from east
    // Counter-clockwise from north base: east (90) reads 270.
    s.baseDeg = 0.0; s.clockwise = false;
    REQUIRE(FormatBearing(90.0, s)  == std::string("270.00") + DEG);
}

TEST_CASE("Swept angle folds to [0,180] and ignores quadrant", "[angle]") {
    AngleDisplaySettings s;  // DMS, precision 1
    REQUIRE(FormatSweptAngle(45.5, s) == std::string("45") + DEG + "30'00.0\"");
    REQUIRE(FormatSweptAngle(270.0, s) == std::string("90") + DEG + "00'00.0\"");
    s.type = AngleDisplayType::Surveyor;  // falls back to DMS for a swept angle
    REQUIRE(FormatSweptAngle(30.0, s) == std::string("30") + DEG + "00'00.0\"");
}

TEST_CASE("Angles carry instead of printing 60 seconds or 360 degrees", "[angleformat][issue1906]") {
    AngleDisplaySettings s;
    REQUIRE(FormatBearing(179.99999, s) == std::string("180") + DEG + "00'00.0\"");
    REQUIRE(FormatBearing(359.99999, s) == std::string("0") + DEG + "00'00.0\"");
    s.type = AngleDisplayType::DecimalDegrees;
    s.precision = 4;
    REQUIRE(FormatBearing(359.99999, s) == std::string("0.0000") + DEG);
    REQUIRE(FormatBearing(359.9999, s) == std::string("359.9999") + DEG);
    s.type = AngleDisplayType::Surveyor;
    s.precision = 0;
    REQUIRE(FormatBearing(359.99999999999, s) == FormatBearing(0.0, s));
    REQUIRE(FormatBearing(180.00000000001, s) == FormatBearing(180.0, s));
}

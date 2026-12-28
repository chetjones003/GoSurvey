#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <GoSurvey/Survey/SurveyCalc.hpp>
#include <GoSurvey/Survey/TransparentMath.hpp>

#include <cmath>

namespace st = survey::transparent;

TEST_CASE("TransparentMath: DD.MMSS and explicit DMS angle parsing", "[Survey][Transparent]") {
  double deg = 0.0;
  REQUIRE(st::ParseAngleDeg("45.3015", true, &deg));
  CHECK(deg == Catch::Approx(45.0 + 30.0 / 60.0 + 15.0 / 3600.0).margin(1e-9));

  REQUIRE(st::ParseAngleDeg("45.3", true, &deg));
  CHECK(deg == Catch::Approx(45.5).margin(1e-9));

  REQUIRE(st::ParseAngleDeg("45.3015", false, &deg));
  CHECK(deg == Catch::Approx(45.3015).margin(1e-9));

  REQUIRE(st::ParseAngleDeg("45d30'15\"", false, &deg));
  CHECK(deg == Catch::Approx(45.0 + 30.0 / 60.0 + 15.0 / 3600.0).margin(1e-9));

  REQUIRE(st::ParseAngleDeg("45d30'30\"", false, &deg));
  CHECK(deg == Catch::Approx(45.0 + 30.0 / 60.0 + 30.0 / 3600.0).margin(1e-9));

  REQUIRE(st::ParseAngleDeg("45-30-30", false, &deg));
  CHECK(deg == Catch::Approx(45.0 + 30.0 / 60.0 + 30.0 / 3600.0).margin(1e-9));

  REQUIRE(st::ParseAngleDeg("45-30", false, &deg));
  CHECK(deg == Catch::Approx(45.5).margin(1e-9));

  REQUIRE(st::ParseAngleDeg("-45-30-30", false, &deg));
  CHECK(deg == Catch::Approx(-(45.0 + 30.0 / 60.0 + 30.0 / 3600.0)).margin(1e-9));

  REQUIRE(st::ParseAngleDeg("45.3030", true, &deg));
  CHECK(deg == Catch::Approx(45.0 + 30.0 / 60.0 + 30.0 / 3600.0).margin(1e-9));

  REQUIRE(st::ParseAngleDeg("118°24′30″", false, &deg));
  CHECK(deg == Catch::Approx(118.0 + 24.0 / 60.0 + 30.0 / 3600.0).margin(1e-9));

  // Invalid minutes/seconds >= 60 or trailing dash rejected
  CHECK_FALSE(st::ParseAngleDeg("45.6500", true, &deg));
  CHECK_FALSE(st::ParseAngleDeg("45.3075", true, &deg));
  CHECK_FALSE(st::ParseAngleDeg("45-65-00", false, &deg));
  CHECK_FALSE(st::ParseAngleDeg("45-", false, &deg));
}

TEST_CASE("TransparentMath: quadrant bearings and one-shot bearing-distance", "[Survey][Transparent]") {
  double az = 0.0, dist = 0.0;
  int q = 0;

  REQUIRE(st::ParseBearing("N67.0015E", true, &az, &q));
  CHECK(q == 1);
  CHECK(az == Catch::Approx(67.0 + 15.0 / 3600.0).margin(1e-9));

  REQUIRE(st::ParseBearing("S 30d00'00\" E", true, &az, &q));
  CHECK(q == 2);
  CHECK(az == Catch::Approx(150.0).margin(1e-9));

  REQUIRE(st::ParseBearing("3 45", true, &az, &q));
  CHECK(q == 3);
  CHECK(az == Catch::Approx(225.0).margin(1e-9));

  REQUIRE(st::ParseBearing("NW 10.30", true, &az, &q));
  CHECK(q == 4);
  CHECK(az == Catch::Approx(349.5).margin(1e-9));

  REQUIRE(st::ParseBearingDistanceOneShot("N67.0015E 179.25", true, &az, &q, &dist));
  CHECK(q == 1);
  CHECK(az == Catch::Approx(67.0 + 15.0 / 3600.0).margin(1e-9));
  CHECK(dist == Catch::Approx(179.25).margin(1e-9));

  REQUIRE(st::ParseBearingDistanceOneShot("N45-30-30E 100", false, &az, &q, &dist));
  CHECK(q == 1);
  CHECK(az == Catch::Approx(45.0 + 30.0 / 60.0 + 30.0 / 3600.0).margin(1e-9));
  CHECK(dist == Catch::Approx(100.0).margin(1e-9));

  REQUIRE(st::ParseBearingDistanceOneShot("N45d30'30\"E 100", false, &az, &q, &dist));
  CHECK(q == 1);
  CHECK(az == Catch::Approx(45.0 + 30.0 / 60.0 + 30.0 / 3600.0).margin(1e-9));
  CHECK(dist == Catch::Approx(100.0).margin(1e-9));

  REQUIRE(st::ParseBearingDistanceOneShot("2 45.0000 100", true, &az, &q, &dist));
  CHECK(q == 2);
  CHECK(az == Catch::Approx(135.0).margin(1e-9));
  CHECK(dist == Catch::Approx(100.0).margin(1e-9));

  CHECK_FALSE(st::ParseBearing("N95.0000E", true, &az, &q));
  CHECK_FALSE(st::ParseBearingDistanceOneShot("N45E -10", true, &az, &q, &dist));
}

TEST_CASE("TransparentMath: turned angle ('AD/'SS) and deflection ('DD)", "[Survey][Transparent]") {
  // Occupied (100, 100), Backsight (0, 100) => BS Azimuth = 270 deg (due West)
  // Turned Right 90 deg => Foresight Azimuth = 0 deg (due North)
  st::Point2 tgt{};
  double fsAz = 0.0;
  REQUIRE(st::PointFromTurnedAngle({100.0, 100.0}, {0.0, 100.0}, 90.0, true, 50.0, &tgt, &fsAz));
  CHECK(fsAz == Catch::Approx(0.0).margin(1e-9));
  CHECK(tgt.x == Catch::Approx(100.0).margin(1e-9));
  CHECK(tgt.y == Catch::Approx(150.0).margin(1e-9));

  // Turned Left 90 deg from West => due South (180 deg)
  REQUIRE(st::PointFromTurnedAngle({100.0, 100.0}, {0.0, 100.0}, 90.0, false, 50.0, &tgt, &fsAz));
  CHECK(fsAz == Catch::Approx(180.0).margin(1e-9));
  CHECK(tgt.x == Catch::Approx(100.0).margin(1e-9));
  CHECK(tgt.y == Catch::Approx(50.0).margin(1e-9));

  // Deflection: incoming (0,0) -> (0,100) is North (0 deg). Deflect Right 90 => East (90 deg).
  REQUIRE(st::PointFromDeflection({0.0, 0.0}, {0.0, 100.0}, 90.0, true, 40.0, &tgt, &fsAz));
  CHECK(fsAz == Catch::Approx(90.0).margin(1e-9));
  CHECK(tgt.x == Catch::Approx(40.0).margin(1e-9));
  CHECK(tgt.y == Catch::Approx(100.0).margin(1e-9));
}

TEST_CASE("TransparentMath: COGO intersections ('BI, 'DI, 'BDX)", "[Survey][Transparent]") {
  // Bearing-Bearing: (0,0) due North (0) and (100,50) due West (270) => (0, 50)
  st::Point2 hit{};
  REQUIRE(st::IntersectBearingBearing({0.0, 0.0}, 0.0, {100.0, 50.0}, 270.0, &hit));
  CHECK(hit.x == Catch::Approx(0.0).margin(1e-9));
  CHECK(hit.y == Catch::Approx(50.0).margin(1e-9));

  // Parallel lines fail
  CHECK_FALSE(st::IntersectBearingBearing({0.0, 0.0}, 45.0, {10.0, 0.0}, 45.0, &hit));

  // Distance-Distance: circles at (0,0) r=5 and (6,0) r=5 => (3, 4) and (3, -4)
  st::Point2 s1{}, s2{};
  REQUIRE(st::IntersectDistanceDistance({0.0, 0.0}, 5.0, {6.0, 0.0}, 5.0, &s1, &s2) == 2);
  CHECK(s1.x == Catch::Approx(3.0).margin(1e-9));
  CHECK(std::fabs(s1.y) == Catch::Approx(4.0).margin(1e-9));
  CHECK(s2.x == Catch::Approx(3.0).margin(1e-9));
  CHECK(s2.y == Catch::Approx(-s1.y).margin(1e-9));

  // Bearing-Distance: ray from (0,0) due East (90) and circle at (10,0) r=3 => (7,0) and (13,0)
  REQUIRE(st::IntersectBearingDistance({0.0, 0.0}, 90.0, {10.0, 0.0}, 3.0, &s1, &s2) == 2);
  CHECK(s1.x == Catch::Approx(7.0).margin(1e-9));
  CHECK(s1.y == Catch::Approx(0.0).margin(1e-9));
  CHECK(s2.x == Catch::Approx(13.0).margin(1e-9));
  CHECK(s2.y == Catch::Approx(0.0).margin(1e-9));
}

TEST_CASE("TransparentMath: point ranges, stations, grades, and formatting", "[Survey][Transparent]") {
  std::vector<int> ids;
  REQUIRE(st::ParsePointNumberList("101-103, 110, 115-113", &ids));
  CHECK(ids == std::vector<int>{101, 102, 103, 110, 115, 114, 113});

  // Huge range rejected
  CHECK_FALSE(st::ParsePointNumberList("1-100000", &ids, 5000));

  double sta = 0.0;
  REQUIRE(st::ParseStation("12+50.25", &sta));
  CHECK(sta == Catch::Approx(1250.25).margin(1e-9));
  REQUIRE(st::ParseStation("-0+25.5", &sta));
  CHECK(sta == Catch::Approx(-25.5).margin(1e-9));
  CHECK(st::FormatStation(1250.25) == "12+50.25");

  double slope = 0.0;
  REQUIRE(st::ParseGradeOrSlope("2.5%", &slope));
  CHECK(slope == Catch::Approx(0.025).margin(1e-9));
  REQUIRE(st::ParseGradeOrSlope("-4:1", &slope));
  CHECK(slope == Catch::Approx(-0.25).margin(1e-9));

  CHECK(st::FormatBearingDms(67.0 + 15.0 / 3600.0) == "N 67°00′15″ E");
  CHECK(st::FormatBearingDms(150.0) == "S 30°00′00″ E");
}

TEST_CASE("TransparentMath: latitude and longitude with hemisphere letters", "[Survey][Transparent]") {
  namespace st = survey::transparent;
  double deg = 0.0;
  REQUIRE(st::ParseLatLonDeg("32d31'45\"N", true, &deg));
  CHECK(deg == Catch::Approx(32.0 + 31.0 / 60.0 + 45.0 / 3600.0).margin(1e-9));
  REQUIRE(st::ParseLatLonDeg(" 93-45-10 W", false, &deg));
  CHECK(deg == Catch::Approx(-(93.0 + 45.0 / 60.0 + 10.0 / 3600.0)).margin(1e-9));
  REQUIRE(st::ParseLatLonDeg("-93.7502", false, &deg));
  CHECK(deg == Catch::Approx(-93.7502).margin(1e-9));
  CHECK_FALSE(st::ParseLatLonDeg("32.5W", true, &deg));
  CHECK_FALSE(st::ParseLatLonDeg("-93.75W", false, &deg));
  CHECK_FALSE(st::ParseLatLonDeg("W", false, &deg));
}

TEST_CASE("SurveyCalc: expressions, trig, vectors, snap placeholders, and feet-inches", "[Survey][Transparent][Calc]") {
  namespace sc = survey::calc;

  sc::CalcValue v;
  REQUIRE(sc::EvaluateImmediate("sqrt(30^2 + 40^2)", &v));
  CHECK_FALSE(v.isPoint);
  CHECK(v.scalar == Catch::Approx(50.0).margin(1e-9));

  REQUIRE(sc::EvaluateImmediate("sin(30) * 100 + cos(60) * 100", &v));
  CHECK(v.scalar == Catch::Approx(100.0).margin(1e-9));

  // Snap placeholder plan: end + cen + int + [0, 1, 0]
  sc::CalcPlan plan;
  REQUIRE(sc::ParseExpression("end + cen + int + [0, 1, 0]", &plan));
  REQUIRE(plan.snapRequests.size() == 3);
  CHECK(plan.snapRequests[0].token == "END");
  CHECK(plan.snapRequests[1].token == "CEN");
  CHECK(plan.snapRequests[2].token == "INT");

  const std::vector<sc::Vec3> picks = {{10.0, 20.0, 1.0}, {30.0, 40.0, 2.0}, {50.0, 60.0, 3.0}};
  REQUIRE(sc::EvaluatePlan(plan, picks, &v));
  REQUIRE(v.isPoint);
  CHECK(v.point.x == Catch::Approx(90.0).margin(1e-9));
  CHECK(v.point.y == Catch::Approx(121.0).margin(1e-9));
  CHECK(v.point.z == Catch::Approx(6.0).margin(1e-9));

  // Midpoint & distance with snaps
  REQUIRE(sc::ParseExpression("dist(end, end) / 2", &plan));
  REQUIRE(plan.snapRequests.size() == 2);
  REQUIRE(sc::EvaluatePlan(plan, {{0.0, 0.0, 0.0}, {30.0, 40.0, 0.0}}, &v));
  CHECK_FALSE(v.isPoint);
  CHECK(v.scalar == Catch::Approx(25.0).margin(1e-9));

  // Feet-inches formatting & parsing
  CHECK(sc::FormatFeetInches(12.625, 16) == "12'-7 1/2\"");
  double ft = 0.0;
  REQUIRE(sc::ParseFeetInches("12'-7 1/2\"", &ft));
  CHECK(ft == Catch::Approx(12.625).margin(1e-9));

  // Degrees, minutes and seconds inside an expression: a turned angle added to an azimuth
  REQUIRE(sc::EvaluateImmediate("45d30'30\" + 12d15'45\"", &v));
  CHECK(v.scalar == Catch::Approx(57.0 + 46.0 / 60.0 + 15.0 / 3600.0).margin(1e-9));
  REQUIRE(sc::EvaluateImmediate("180d - 90d15'", &v));
  CHECK(v.scalar == Catch::Approx(89.75).margin(1e-9));
  CHECK_FALSE(sc::EvaluateImmediate("45dist", &v));

  // Feet and inches inside an expression
  const auto feet = [&](const char* text) {
    INFO(text);
    REQUIRE(sc::EvaluateImmediate(text, &v));
    return v.scalar;
  };
  CHECK(feet("(12'-7 1/2\") + 4.25") == Catch::Approx(16.875).margin(1e-9));
  CHECK(feet("12' 6\" * 2") == Catch::Approx(25.0).margin(1e-9));
  CHECK(feet("2'6 + 6\"") == Catch::Approx(3.0).margin(1e-9));
  CHECK(feet("1/2\" * 24") == Catch::Approx(1.0).margin(1e-9));
  CHECK(feet("-3' + 1'") == Catch::Approx(-2.0).margin(1e-9));
  CHECK(feet("12' - 7") == Catch::Approx(5.0).margin(1e-9));  // no inch mark: a subtraction
  CHECK(feet("7 1/2\"") == Catch::Approx(0.625).margin(1e-9));
  CHECK_FALSE(sc::EvaluateImmediate("7 1/2", &v));
}

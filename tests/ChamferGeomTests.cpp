// REQ-103 CHAMFER geometry (GoSurvey/Geometry/FilletChamfer.hpp), without the command layer. Expected values are worked by
// hand above each case; HandMathCornerTests.cpp checks the whole command against an outside answer key.
#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <GoSurvey/Geometry/FilletChamfer.hpp>

using Catch::Approx;

namespace {
FilletCurve Line(double ax, double ay, double bx, double by) {
  FilletCurve c;
  c.ax = ax, c.ay = ay, c.bx = bx, c.by = by;
  return c;
}
constexpr double kPi = 3.14159265358979323846;
}  // namespace

TEST_CASE("CHAMFER: each distance runs from the crossing toward its pick", "[chamfer][req103]") {
  // Lines crossing at (5,0): 3 toward +X and 2 toward -Y, then 3 toward -X.
  const FilletCurve a = Line(0, 0, 10, 0), b = Line(5, 8, 5, -8);
  FilletCorner c;
  REQUIRE(SolveChamfer(a, b, 3.0, 2.0, {8, 0}, {5, -4}, &c) == FilletFit::Ok);
  CHECK(c.cut[0].x == Approx(8.0));
  CHECK(c.cut[0].movesFirst);
  CHECK(c.cut[1].y == Approx(-2.0));
  REQUIRE(SolveChamfer(a, b, 3.0, 2.0, {2, 0}, {5, 4}, &c) == FilletFit::Ok);
  CHECK(c.cut[0].x == Approx(2.0));
  CHECK(c.cut[1].y == Approx(2.0));
  CHECK(SolveChamfer(a, b, 5.5, 2.0, {8, 0}, {5, 4}, &c) == FilletFit::TooLarge);
  CHECK(SolveChamfer(a, Line(0, 3, 10, 3), 1.0, 1.0, {8, 0}, {5, 3}, &c) == FilletFit::NoCorner);
}

TEST_CASE("CHAMFER: the angle is between line 1 and the chamfer", "[chamfer][req103]") {
  // Square corner, 3 back: at 45 degrees the second distance is 3, at 30 it is 3 tan 30 = sqrt 3 (as AutoCAD 2025 gives).
  const FilletCurve a = Line(-10, 0, 0, 0), b = Line(0, 0, 0, -10);
  double d = 0.0;
  REQUIRE(ChamferSecondDistance(a, b, 3.0, kPi / 4, {-5, 0}, {0, -5}, &d));
  CHECK(d == Approx(3.0).epsilon(1e-14));
  REQUIRE(ChamferSecondDistance(a, b, 3.0, kPi / 6, {-5, 0}, {0, -5}, &d));
  CHECK(d == Approx(std::sqrt(3.0)).epsilon(1e-14));
  // Where the pick lands along the line makes no difference.
  REQUIRE(ChamferSecondDistance(a, b, 3.0, kPi / 6, {-0.5, 0}, {0, -9}, &d));
  CHECK(d == Approx(std::sqrt(3.0)).epsilon(1e-14));
}

TEST_CASE("CHAMFER: an angle that never reaches line 2 is refused", "[chamfer][req103]") {
  double d = 0.0;
  const FilletCurve a = Line(-10, 0, 0, 0);
  CHECK_FALSE(ChamferSecondDistance(a, Line(0, 0, 0, -10), 3.0, kPi / 2, {-5, 0}, {0, -5}, &d));
  CHECK_FALSE(ChamferSecondDistance(a, Line(0, 5, 10, 5), 3.0, kPi / 4, {-5, 0}, {5, 5}, &d));
}

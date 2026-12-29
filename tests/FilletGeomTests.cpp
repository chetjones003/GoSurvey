// REQ-103 FILLET geometry (GoSurvey/Geometry/FilletChamfer.hpp), without the command layer. Expected values are worked by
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
FilletCurve Arc(double cx, double cy, double r, double start, double sweep) {
  FilletCurve c;
  c.isLine = false;
  c.cx = cx, c.cy = cy, c.r = r, c.startRad = start, c.sweepRad = sweep;
  return c;
}
constexpr double kPi = 3.14159265358979323846;
}  // namespace

TEST_CASE("FILLET: square corner, radius 3", "[fillet][req103]") {
  // Lines along -X and -Y from the origin: centre (-3,-3), tangent points (-3,0) and (0,-3), a clockwise quarter turn.
  FilletCorner c;
  REQUIRE(SolveFillet(Line(-10, 0, 0, 0), Line(0, 0, 0, -10), 3.0, {-5, 0}, {0, -5}, &c) == FilletFit::Ok);
  CHECK(c.cx == Approx(-3.0).margin(1e-12));
  CHECK(c.cy == Approx(-3.0).margin(1e-12));
  CHECK(c.cut[0].x == Approx(-3.0).margin(1e-12));
  CHECK_FALSE(c.cut[0].movesFirst);
  CHECK(c.cut[1].y == Approx(-3.0).margin(1e-12));
  CHECK(c.cut[1].movesFirst);
  CHECK(c.sweepRad == Approx(-0.5 * kPi).margin(1e-12));
}

TEST_CASE("FILLET: a radius past the middle of the lines still keeps their outer parts", "[fillet][req103]") {
  FilletCorner c;
  REQUIRE(SolveFillet(Line(-10, 0, 0, 0), Line(0, 0, 0, -10), 7.0, {-5, 0}, {0, -5}, &c) == FilletFit::Ok);
  CHECK(c.cut[0].x == Approx(-7.0).margin(1e-12));
  CHECK_FALSE(c.cut[0].movesFirst);
  CHECK(c.cut[1].movesFirst);
}

TEST_CASE("FILLET: radius too large for the lines is refused", "[fillet][req103]") {
  // Peak at (0,50), legs to (-8,20) and (8,20), about 31 long. Radius 20 needs 20 / tan(14.93 deg) = 75.
  const FilletCurve a = Line(0, 50, -8, 20), b = Line(0, 50, 8, 20);
  FilletCorner c;
  CHECK(SolveFillet(a, b, 20.0, {-4, 35}, {4, 35}, &c) == FilletFit::TooLarge);
  CHECK(SolveFillet(a, b, 5.0, {-4, 35}, {4, 35}, &c) == FilletFit::Ok);
}

TEST_CASE("FILLET: oblique lines touch the arc exactly", "[fillet][req103]") {
  const FilletCurve a = Line(-55.22260284423828, -7.619863510131836, -33.75779724121094, 38.023681640625);
  const FilletCurve b = Line(-32.806365966796875, 37.98614501953125, -17.294519424438477, -4.195207595825195);
  FilletCorner c;
  REQUIRE(SolveFillet(a, b, 0.5, {-44, 15}, {-25, 17}, &c) == FilletFit::Ok);
  for (int i = 0; i < 2; ++i) {
    const FilletCurve& line = i ? b : a;
    const FilletPoint u = FilletLineDirection(line);
    CHECK(std::hypot(c.cut[i].x - c.cx, c.cut[i].y - c.cy) == Approx(0.5).margin(1e-12));
    CHECK((c.cut[i].x - line.ax) * u.y - (c.cut[i].y - line.ay) * u.x == Approx(0.0).margin(1e-12));
    CHECK((c.cut[i].x - c.cx) * u.x + (c.cut[i].y - c.cy) * u.y == Approx(0.0).margin(1e-12));
  }
}

TEST_CASE("FILLET: radius 0 meets at the crossing", "[fillet][req103]") {
  FilletCorner c;
  REQUIRE(SolveFillet(Line(-10, 0, -2, 0), Line(0, -3, 0, -10), 0.0, {-5, 0}, {0, -5}, &c) == FilletFit::Ok);
  for (const FilletCut& cut : c.cut) {
    CHECK(cut.x == Approx(0.0).margin(1e-12));
    CHECK(cut.y == Approx(0.0).margin(1e-12));
  }
}

TEST_CASE("FILLET: a line and an arc, and two arcs, with the arc in the gap", "[fillet][req103]") {
  // Line y=10 over a circle of radius 4 at the origin: radius 3 fits the 6-foot gap exactly at (0,7).
  FilletCorner c;
  REQUIRE(SolveFillet(Line(-20, 10, 20, 10), Arc(0, 0, 4, 0, kPi), 3.0, {2, 10}, {1, 4}, &c) == FilletFit::Ok);
  CHECK(c.cx == Approx(0.0).margin(1e-6));
  CHECK(c.cy == Approx(7.0).margin(1e-9));
  CHECK(c.cut[1].y == Approx(4.0).margin(1e-9));
  // Circles of radius 3 at (0,10) and (0,0): radius 2 fits the 4-foot gap at (0,5).
  REQUIRE(SolveFillet(Arc(0, 10, 3, kPi, kPi), Arc(0, 0, 3, 0, kPi), 2.0, {1, 7}, {1, 3}, &c) == FilletFit::Ok);
  CHECK(c.cx == Approx(0.0).margin(1e-6));
  CHECK(c.cy == Approx(5.0).margin(1e-9));
  CHECK(c.cut[0].y == Approx(7.0).margin(1e-9));
}

TEST_CASE("FILLET: which lines count as parallel", "[fillet][req103]") {
  CHECK(FilletLinesAreParallel(Line(0, 0, 10, 0), Line(0, 5, 10, 5)));
  CHECK(FilletLinesAreParallel(Line(0, 0, 10, 0), Line(10, 5, 0, 5)));
  CHECK_FALSE(FilletLinesAreParallel(Line(0, 0, 10, 0), Line(0, 0, 0, 10)));
}

TEST_CASE("FILLET: parallel lines get a half circle that bulges away from them", "[fillet][req103]") {
  // Same as AutoCAD 2025 gives: line 1's picked end stays, line 2 is cut or run on to sit across from it.
  const FilletCurve a = Line(0, 0, 10, 0), b = Line(2, 3, 14, 3);
  FilletCorner c;
  REQUIRE(SolveParallelCap(a, b, {1, 0}, &c) == FilletFit::Ok);
  CHECK(c.cy == Approx(1.5));
  CHECK(c.r == Approx(1.5));
  CHECK(c.cut[1].x == Approx(0.0).margin(1e-12));
  CHECK(c.cut[1].movesFirst);
  CHECK(c.cx + c.r * std::cos(c.startRad + 0.5 * c.sweepRad) == Approx(-1.5));
  REQUIRE(SolveParallelCap(a, b, {9, 0}, &c) == FilletFit::Ok);
  CHECK(c.cut[1].x == Approx(10.0));
  CHECK_FALSE(c.cut[1].movesFirst);
  CHECK(c.cx + c.r * std::cos(c.startRad + 0.5 * c.sweepRad) == Approx(11.5));
  CHECK(SolveParallelCap(a, Line(20, 3, 30, 3), {9, 0}, &c) == FilletFit::TooLarge);
  CHECK(SolveParallelCap(a, Line(2, 0, 14, 0), {1, 0}, &c) == FilletFit::NoCorner);
}

TEST_CASE("FILLET: a pick just off a line's end is brought back onto the line", "[fillet][req103]") {
  // A line 10 long whose corner is 5 past its end. Picked at 16 it is still the drawn part, from 0 to 10, that is kept.
  const FilletCurve line = Line(0, 0, 10, 0);
  CHECK(FilletPickSense(line, {15, 0}, {16, 0}) == -1.0);
  CHECK(FilletPickSense(line, {-5, 0}, {-6, 0}) == 1.0);
  CHECK(FilletPickSense(line, {4, 0}, {3, 1}) == -1.0);
}

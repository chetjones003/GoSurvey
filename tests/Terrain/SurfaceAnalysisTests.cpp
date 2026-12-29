// REQ-072 / ADR-036 (g) — surface analysis: banding and slope arrows.
//
// Banding and arrows are read against a legend, which is what makes a wrong answer here quiet and
// expensive: a triangle painted one band off is not a crash, it is a grading plan that says the wrong
// thing about the ground. The three things that actually go wrong:
//
//   * the breakpoint rule — a value sitting exactly ON a band boundary, which REQ-072 requires to be
//     "defined and tested rather than left to float comparison" (Q2's half-open `[lo, hi)` rule),
//   * the flat triangle — which must produce NO direction rather than an arrow that happens to point
//     east, and whose flatness threshold is a grade a surveyor can argue with (ASSUMPTION-2),
//   * winding — the fall direction is a property of the ground, not of the order the corners were
//     listed in, and a normal taken the other way round silently reverses every arrow.
//
// Every expectation is HAND-COMPUTED from the geometry in its comment. Where a boundary is asserted
// exactly, the numbers are binary-exact fractions on purpose: a boundary test that passes because a
// division happened to round its way is not a boundary test.

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <vector>

#include <GoSurvey/Terrain/surfaceanalysis.hpp>
#include <GoSurvey/Terrain/surfacecoverage.hpp>

#include <cmath>

using Catch::Approx;

namespace {

/// Comfortably inside REQ-101's +/-0.01 ft; these are unit vectors and exact arithmetic besides.
constexpr double kEps = 1.0e-9;

/// A triangle on the plane z = x/2 — a constant 50% grade falling due west, whatever three corners
/// are picked off it. Used to prove every triangle of one plane gives the SAME answer.
AnalysisTriangle OnHalfSlope(double ax, double ay, double bx, double by, double cx, double cy) {
  return AnalysisTriangle{ax, ay, ax / 2.0, bx, by, bx / 2.0, cx, cy, cx / 2.0};
}

} // namespace

TEST_CASE("A triangle's representative elevation is its centroid", "[surface][req072][analysis]") {
  // ASSUMPTION-1: one value, one colour, no subdivision. (0+5+10)/3 = 5.
  const AnalysisTriangle t{0.0, 0.0, 0.0, 10.0, 0.0, 5.0, 0.0, 10.0, 10.0};
  CHECK(TriangleCentroidZ(t) == Approx(5.0));
}

TEST_CASE("Grade is reported as a percent, not a ratio or an angle", "[surface][req072][analysis]") {
  SECTION("1 in 10 is 10%") {
    // (0,0,0) (10,0,1) (0,10,0): one foot of rise over ten of run.
    const AnalysisTriangle t{0.0, 0.0, 0.0, 10.0, 0.0, 1.0, 0.0, 10.0, 0.0};
    CHECK(TrianglePlaneSlopePct(t) == Approx(10.0));
  }
  SECTION("45 degrees is 100%, which is the number a grading plan carries") {
    const AnalysisTriangle t{0.0, 0.0, 0.0, 10.0, 0.0, 10.0, 0.0, 10.0, 0.0};
    CHECK(TrianglePlaneSlopePct(t) == Approx(100.0));
  }
  SECTION("a level triangle is 0%") {
    const AnalysisTriangle t{0.0, 0.0, 5.0, 10.0, 0.0, 5.0, 0.0, 10.0, 5.0};
    CHECK(TrianglePlaneSlopePct(t) == Approx(0.0).margin(kEps));
  }
  SECTION("the steepest direction counts, not the axis-aligned one") {
    // The plane z = x + y. Its fall line runs diagonally, so the grade is sqrt(2) x 100%, NOT the
    // 100% that reading off either axis alone would give.
    const AnalysisTriangle t{0.0, 0.0, 0.0, 10.0, 0.0, 10.0, 0.0, 10.0, 10.0};
    CHECK(TrianglePlaneSlopePct(t) == Approx(141.4213562373));
  }
}

TEST_CASE("Every triangle of one tilted plane gives the same arrow", "[surface][req072][analysis]") {
  // REQ-072's acceptance verbatim: "on a planar tilted surface every arrow points the same direction,
  // and that direction matches the hand-computed downhill vector within REQ-101".
  //
  // A 2x1 grid on the plane z = x/2, cut into four triangles two different ways. The plane rises due
  // east at a constant 50%, so the fall line is due WEST — (-1, 0) — for every one of them, and the
  // grade is 50% for every one of them. A triangulation detail must not show up in the arrows.
  const AnalysisTriangle tris[4] = {
      OnHalfSlope(0.0, 0.0, 10.0, 0.0, 10.0, 10.0),   // lower-left quad, split one way
      OnHalfSlope(0.0, 0.0, 10.0, 10.0, 0.0, 10.0),
      OnHalfSlope(10.0, 0.0, 20.0, 0.0, 20.0, 10.0),  // upper-right quad, split the other way
      OnHalfSlope(10.0, 0.0, 20.0, 10.0, 10.0, 10.0),
  };

  for (int i = 0; i < 4; ++i) {
    INFO("triangle " << i);
    double dx = 0.0, dy = 0.0;
    REQUIRE(TriangleDownhillDirection(tris[i], kFlatGradePctDefault, &dx, &dy));
    CHECK(dx == Approx(-1.0).margin(kEps));
    CHECK(dy == Approx(0.0).margin(kEps));
    CHECK(TrianglePlaneSlopePct(tris[i]) == Approx(50.0));
  }
}

TEST_CASE("The fall direction does not depend on winding", "[surface][req072][analysis]") {
  // The same ground, corners listed both ways round. Taking the normal without accounting for this
  // reverses every arrow on half the triangulation — and a surface where half the arrows point
  // uphill still looks plausible at a glance, which is what makes it worth pinning.
  const AnalysisTriangle ccw{0.0, 0.0, 0.0, 10.0, 0.0, 1.0, 0.0, 10.0, 0.0};
  const AnalysisTriangle cw{0.0, 0.0, 0.0, 0.0, 10.0, 0.0, 10.0, 0.0, 1.0};

  double ax = 0.0, ay = 0.0, bx = 0.0, by = 0.0;
  REQUIRE(TriangleDownhillDirection(ccw, kFlatGradePctDefault, &ax, &ay));
  REQUIRE(TriangleDownhillDirection(cw, kFlatGradePctDefault, &bx, &by));

  CHECK(ax == Approx(-1.0).margin(kEps));  // rises east, so it falls west
  CHECK(ay == Approx(0.0).margin(kEps));
  CHECK(bx == Approx(ax).margin(kEps));
  CHECK(by == Approx(ay).margin(kEps));
  CHECK(TrianglePlaneSlopePct(cw) == Approx(TrianglePlaneSlopePct(ccw)));
}

TEST_CASE("A diagonal fall line is reported diagonally", "[surface][req072][analysis]") {
  // The plane z = x + y rises to the north-east, so it falls to the south-west: (-1,-1) normalised.
  const AnalysisTriangle t{0.0, 0.0, 0.0, 10.0, 0.0, 10.0, 0.0, 10.0, 10.0};
  double dx = 0.0, dy = 0.0;
  REQUIRE(TriangleDownhillDirection(t, kFlatGradePctDefault, &dx, &dy));
  CHECK(dx == Approx(-0.7071067811865).margin(1.0e-9));
  CHECK(dy == Approx(-0.7071067811865).margin(1.0e-9));
  CHECK(Approx(dx * dx + dy * dy) == 1.0);  // a UNIT vector, so the renderer scales arrows itself
}

TEST_CASE("A flat triangle has no direction, and says so", "[surface][req072][analysis]") {
  // REQ-072 verbatim: "a perfectly flat triangle produces no arrow direction and is drawn as flat
  // rather than as an arbitrary direction". Asserted on the RETURN, not on a zero-length vector — a
  // caller that reads (0,0) as a direction draws an arrow pointing due east across flat ground.
  const AnalysisTriangle flat{0.0, 0.0, 5.0, 10.0, 0.0, 5.0, 0.0, 10.0, 5.0};
  double dx = -99.0, dy = -99.0;
  CHECK_FALSE(TriangleDownhillDirection(flat, kFlatGradePctDefault, &dx, &dy));
  CHECK(dx == -99.0);  // outputs left untouched, so a caller cannot read a stale direction as new
  CHECK(dy == -99.0);
}

TEST_CASE("The flat threshold is a grade, and its boundary is defined",
          "[surface][req072][analysis]") {
  // ASSUMPTION-2. The threshold is expressed as a grade so it can be argued about in the units a
  // survey uses. The numbers here are binary-exact on purpose: a triangle of run 2 and rise 1 is
  // 100 x 1/2 = exactly 50%, and 1/2 and 50 are both exact in binary, so "exactly at the threshold"
  // means exactly at it — not within a rounding of it.
  const AnalysisTriangle fiftyPct{0.0, 0.0, 0.0, 2.0, 0.0, 1.0, 0.0, 2.0, 0.0};
  REQUIRE(TrianglePlaneSlopePct(fiftyPct) == 50.0);  // exact equality, deliberately

  double dx = 0.0, dy = 0.0;
  SECTION("exactly at the threshold is flat") {
    // The constant names the grade a drawing stops meaning to show a direction for, so the boundary
    // value falls on the flat side of it.
    CHECK_FALSE(TriangleDownhillDirection(fiftyPct, 50.0, &dx, &dy));
  }
  SECTION("just above the threshold gets an arrow") {
    CHECK(TriangleDownhillDirection(fiftyPct, 25.0, &dx, &dy));
    CHECK(dx == Approx(-1.0).margin(kEps));
  }
  SECTION("well below the threshold is flat") {
    CHECK_FALSE(TriangleDownhillDirection(fiftyPct, 75.0, &dx, &dy));
  }
  SECTION("a shallow grade survives the default threshold") {
    // 1 in 100 is 1%, ten times the 0.1% default: a real surveyed grade, and it must keep its arrow.
    const AnalysisTriangle onePct{0.0, 0.0, 0.0, 100.0, 0.0, 1.0, 0.0, 100.0, 0.0};
    CHECK(TriangleDownhillDirection(onePct, kFlatGradePctDefault, &dx, &dy));
  }
}

TEST_CASE("A triangle with no plane is refused rather than guessed at",
          "[surface][req072][analysis]") {
  double dx = 0.0, dy = 0.0;

  SECTION("three collinear corners") {
    // Zero area, so there is no plane and no grade. Drawn flat, never given a steepness.
    const AnalysisTriangle degenerate{0.0, 0.0, 0.0, 10.0, 0.0, 0.0, 20.0, 0.0, 0.0};
    CHECK(TrianglePlaneSlopePct(degenerate) == Approx(0.0).margin(kEps));
    CHECK_FALSE(TriangleDownhillDirection(degenerate, kFlatGradePctDefault, &dx, &dy));
  }
  SECTION("a vertical face") {
    // Defensive: a Delaunay TIN of distinct XY points cannot make one. Its grade is infinite, and it
    // has no XY direction to fall in, so there is no arrow to draw.
    const AnalysisTriangle vertical{0.0, 0.0, 0.0, 10.0, 0.0, 0.0, 0.0, 0.0, 10.0};
    CHECK(TrianglePlaneSlopePct(vertical) > 1.0e12);
    CHECK_FALSE(TriangleDownhillDirection(vertical, kFlatGradePctDefault, &dx, &dy));
  }
  SECTION("a null out is refused, not written through") {
    const AnalysisTriangle t{0.0, 0.0, 0.0, 10.0, 0.0, 5.0, 0.0, 10.0, 0.0};
    CHECK_FALSE(TriangleDownhillDirection(t, kFlatGradePctDefault, nullptr, &dy));
    CHECK_FALSE(TriangleDownhillDirection(t, kFlatGradePctDefault, &dx, nullptr));
  }
}

TEST_CASE("A value on a breakpoint falls in the band above it", "[surface][req072][analysis]") {
  // REQ-072 verbatim: "including at an exact breakpoint, where the band a value falls into is defined
  // and tested rather than left to float comparison". Q2's rule, stated once and asserted directly.
  //
  //   band 0 = (-inf, 100)   band 1 = [100, 110)   band 2 = [110, 120]
  //
  // Every bound here is exact in binary, so an assertion about the boundary is about the RULE.
  const std::vector<double> bounds{100.0, 110.0, 120.0};

  CHECK(AssignBand(95.0, bounds) == 0);
  CHECK(AssignBand(100.0, bounds) == 1);  // ON the breakpoint: the band ABOVE, not below
  CHECK(AssignBand(105.0, bounds) == 1);
  CHECK(AssignBand(110.0, bounds) == 2);  // and again at the next one
  CHECK(AssignBand(115.0, bounds) == 2);
}

TEST_CASE("The table's extremes both have a band", "[surface][req072][analysis]") {
  const std::vector<double> bounds{100.0, 110.0, 120.0};

  SECTION("the maximum has one, because the topmost band is closed at its top") {
    // A range table is built to SPAN the surface, so the surface's highest point sits exactly on the
    // last bound. Half-open all the way up would leave that one triangle unpainted, on every surface.
    CHECK(AssignBand(120.0, bounds) == 2);
  }
  SECTION("the lowest band is open at the bottom") {
    CHECK(AssignBand(-9999.0, bounds) == 0);
  }
  SECTION("above the top of the table is no band at all") {
    // Not clamped into band 2: a triangle above the table is not IN the table, and the caller draws
    // it unbanded rather than being told a colour that would misread against the legend.
    CHECK(AssignBand(120.001, bounds) == -1);
  }
}

TEST_CASE("A degenerate range table does not crash", "[surface][req072][analysis]") {
  SECTION("no bands at all") {
    CHECK(AssignBand(50.0, {}) == -1);
  }
  SECTION("a single band, which is therefore closed at its top") {
    const std::vector<double> one{100.0};
    CHECK(AssignBand(50.0, one) == 0);
    CHECK(AssignBand(100.0, one) == 0);
    CHECK(AssignBand(100.001, one) == -1);
  }
}

TEST_CASE("Banding by elevation and by slope use the same rule", "[surface][req072][analysis]") {
  // The two analysis modes differ only in which number they hand to AssignBand — the band rule
  // itself is one function in one place, which is what keeps the legend honest for both.
  const AnalysisTriangle t{0.0, 0.0, 0.0, 10.0, 0.0, 1.0, 0.0, 10.0, 0.0};  // centroid 1/3, grade 10%

  const std::vector<double> elevationBounds{0.25, 0.5, 1.0};
  CHECK(AssignBand(TriangleCentroidZ(t), elevationBounds) == 1);  // 0.3333 is in [0.25, 0.5)

  const std::vector<double> slopeBounds{5.0, 10.0, 15.0};
  CHECK(AssignBand(TrianglePlaneSlopePct(t), slopeBounds) == 2);  // exactly 10% -> the band above
}

TEST_CASE("Downhill aspect is azimuth from +Y toward +X", "[surface][req130][analysis]") {
  const AnalysisTriangle west{0.0, 0.0, 0.0, 10.0, 0.0, 5.0, 0.0, 10.0, 0.0};  // z = x/2, falls west
  double deg = -1.0;
  REQUIRE(TriangleDownhillAspectDeg(west, kFlatGradePctDefault, &deg));
  CHECK(deg == Approx(270.0).margin(1.0e-6));

  const AnalysisTriangle flat{0.0, 0.0, 5.0, 10.0, 0.0, 5.0, 0.0, 10.0, 5.0};
  double untouched = 42.0;
  CHECK_FALSE(TriangleDownhillAspectDeg(flat, kFlatGradePctDefault, &untouched));
  CHECK(untouched == 42.0);
}

TEST_CASE("Surface coverage map detects sparse regions, excludes hull, and merges boundaries (#1870)",
          "[surface][coverage][analysis]") {
  // 5x5 grid with dense 10 ft spacing around the perimeter & one quadrant, plus one known 60x60 ft
  // interior sparse region (X = {0,10,20,80,90}, Y = {0,10,20,80,90}).
  // Interior cells (i=1..2, j=1..2):
  //   (1,1): 10x10 (2 good tris, area=100, maxEdge=14.14)
  //   (2,1): 60x10 (2 skinny/marginal tris, area=600, maxEdge=60.83, aspect>3)
  //   (1,2): 10x60 (2 skinny/marginal tris, area=600, maxEdge=60.83, aspect>3)
  //   (2,2): 60x60 (2 poor tris, area=3600, maxEdge=84.85, circumradius=42.43)
  const double xs[5] = {0.0, 10.0, 20.0, 80.0, 90.0};
  const double ys[5] = {0.0, 10.0, 20.0, 80.0, 90.0};
  std::vector<double> verts;
  for (int j = 0; j < 5; ++j) {
    for (int i = 0; i < 5; ++i) {
      verts.push_back(xs[i]);
      verts.push_back(ys[j]);
      verts.push_back(100.0);
    }
  }
  std::vector<std::uint32_t> idx;
  auto v = [](int i, int j) -> std::uint32_t { return static_cast<std::uint32_t>(j * 5 + i); };
  for (int j = 0; j < 4; ++j) {
    for (int i = 0; i < 4; ++i) {
      idx.insert(idx.end(), {v(i, j), v(i + 1, j), v(i + 1, j + 1), v(i, j), v(i + 1, j + 1), v(i, j + 1)});
    }
  }

  // 1. MaxEdgeLength with outer hull excluded: 14 boundary-edge triangles excluded, 18 interior evaluated:
  //    8 good (10x10 halves, 400 sq ft), 8 marginal (60x10 / 10x60 halves, 2400 sq ft), 2 poor (60x60, 3600 sq ft).
  SurfaceCoverageSettings sEdge;
  sEdge.metric = SurfaceCoverageMetric::MaxEdgeLength;
  sEdge.goodThreshold = 30.0;
  sEdge.poorThreshold = 70.0;
  sEdge.excludeOuterHull = true;
  const SurfaceCoverageReport rEdge = EvaluateSurfaceCoverage(verts, idx, sEdge);
  CHECK(rEdge.totalTriangles == 32);
  CHECK(rEdge.excludedHullTriangles == 14);
  CHECK(rEdge.evaluatedTriangles == 18);
  CHECK(rEdge.goodTriangles == 8);
  CHECK(rEdge.marginalTriangles == 8);
  CHECK(rEdge.poorTriangles == 2);
  CHECK(rEdge.goodArea == Approx(400.0));
  CHECK(rEdge.marginalArea == Approx(2400.0));
  CHECK(rEdge.poorArea == Approx(3600.0));
  CHECK(rEdge.evaluatedArea == Approx(6400.0));
  CHECK(rEdge.poorAreaPercent == Approx(100.0 * 3600.0 / 6400.0).margin(1e-6));
  CHECK(rEdge.worstValue == Approx(std::hypot(60.0, 60.0)).margin(1e-6));
  CHECK(rEdge.poorRegionCount == 1);

  // Merged poor-area boundary is a single 4-vertex closed square matching the exact 3600 sq ft pocket.
  const auto loops = ExtractSurfaceCoveragePoorBoundaries(verts, idx, rEdge);
  REQUIRE(loops.size() == 1);
  CHECK(loops[0].size() == 4);
  double polyArea = 0.0;
  for (std::size_t k = 0; k < loops[0].size(); ++k) {
    const auto& a = loops[0][k];
    const auto& b = loops[0][(k + 1) % loops[0].size()];
    polyArea += a[0] * b[1] - b[0] * a[1];
  }
  CHECK(std::fabs(0.5 * polyArea) == Approx(3600.0));

  // 2. Including outer hull evaluates all 32 triangles and picks up the perimeter 60x10 cells too.
  SurfaceCoverageSettings sAll = sEdge;
  sAll.excludeOuterHull = false;
  const SurfaceCoverageReport rAll = EvaluateSurfaceCoverage(verts, idx, sAll);
  CHECK(rAll.excludedHullTriangles == 0);
  CHECK(rAll.evaluatedTriangles == 32);
  CHECK(rAll.totalArea == Approx(8100.0));

  // 3. Circumradius (distance to nearest shot) flags only the 60x60 pocket (radius = 42.43 ft > 35 ft).
  SurfaceCoverageSettings sDist;
  sDist.metric = SurfaceCoverageMetric::Circumradius;
  sDist.goodThreshold = 20.0;
  sDist.poorThreshold = 35.0;
  sDist.excludeOuterHull = true;
  const SurfaceCoverageReport rDist = EvaluateSurfaceCoverage(verts, idx, sDist);
  CHECK(rDist.poorTriangles == 2);
  CHECK(rDist.poorArea == Approx(3600.0));

  // 4. TriangleArea metric flags the two 1800 sq ft poor triangles.
  SurfaceCoverageSettings sArea;
  sArea.metric = SurfaceCoverageMetric::TriangleArea;
  sArea.goodThreshold = 200.0;
  sArea.poorThreshold = 1000.0;
  sArea.excludeOuterHull = true;
  const SurfaceCoverageReport rArea = EvaluateSurfaceCoverage(verts, idx, sArea);
  CHECK(rArea.poorTriangles == 2);
  CHECK(rArea.goodTriangles == 8);

  // 5. AspectRatio metric flags the eight thin 60x10 slivers while keeping square 10x10 and 60x60 triangles good.
  SurfaceCoverageSettings sAspect;
  sAspect.metric = SurfaceCoverageMetric::AspectRatio;
  sAspect.goodThreshold = 2.0;
  sAspect.poorThreshold = 3.0;
  sAspect.excludeOuterHull = true;
  const SurfaceCoverageReport rAspect = EvaluateSurfaceCoverage(verts, idx, sAspect);
  CHECK(rAspect.poorTriangles == 8);
  CHECK(rAspect.poorArea == Approx(2400.0));
  CHECK(rAspect.goodTriangles == 10);

  // 6. Metric vs Imperial default thresholds scale cleanly.
  double gFt = 0, pFt = 0, gM = 0, pM = 0;
  DefaultSurfaceCoverageThresholds(SurfaceCoverageMetric::MaxEdgeLength, 0.3048, &gFt, &pFt);
  DefaultSurfaceCoverageThresholds(SurfaceCoverageMetric::MaxEdgeLength, 1.0, &gM, &pM);
  CHECK(gFt == Approx(50.0));
  CHECK(pFt == Approx(100.0));
  CHECK(gM == Approx(15.0));
  CHECK(pM == Approx(30.0));

  // 7. Obtuse triangle nearest-vertex distance uses clipped Voronoi covering radius (~25.01, not 50).
  {
    const std::vector<double> ov = {0.0, 0.0, 0.0, 100.0, 0.0, 0.0, 50.0, 1.0, 0.0};
    const std::vector<std::uint32_t> oi = {0, 1, 2};
    SurfaceCoverageSettings sObtuse;
    sObtuse.metric = SurfaceCoverageMetric::Circumradius;
    sObtuse.goodThreshold = 30.0;
    sObtuse.poorThreshold = 40.0;
    sObtuse.excludeOuterHull = false;
    const SurfaceCoverageReport rObtuse = EvaluateSurfaceCoverage(ov, oi, sObtuse);
    CHECK(rObtuse.worstValue == Approx(25.01).margin(1e-4));
    CHECK(rObtuse.goodTriangles == 1);
    CHECK(rObtuse.poorTriangles == 0);
  }

  // 8. Aspect ratio is NOT artificially capped at 1000 (right triangle with legs 10000 and 1 has ratio > 5000).
  {
    const std::vector<double> sv = {0.0, 0.0, 0.0, 10000.0, 0.0, 0.0, 0.0, 1.0, 0.0};
    const std::vector<std::uint32_t> si = {0, 1, 2};
    SurfaceCoverageSettings sSliver;
    sSliver.metric = SurfaceCoverageMetric::AspectRatio;
    sSliver.goodThreshold = 1500.0;
    sSliver.poorThreshold = 2000.0;
    sSliver.excludeOuterHull = false;
    const SurfaceCoverageReport rSliver = EvaluateSurfaceCoverage(sv, si, sSliver);
    CHECK(rSliver.worstValue > 5000.0);
    CHECK(rSliver.poorTriangles == 1);
    CHECK(rSliver.goodTriangles == 0);
  }

  // 9. Internal hole / hide boundary edges are NOT excluded by excludeOuterHull (only CCW outer perimeter is).
  {
    // 5x5 uniform 10 ft grid (4x4 cells) with the center 2x2 cells removed to form an internal hole:
    //  - Outer perimeter has 14 triangles owning an outer-hull edge (excluded).
    //  - Center 2x2 hole (8 triangles removed) leaves 10 interior triangles bordering the hole (evaluated!).
    std::vector<double> hv;
    for (int j = 0; j < 5; ++j) {
      for (int i = 0; i < 5; ++i) {
        hv.push_back(i * 10.0);
        hv.push_back(j * 10.0);
        hv.push_back(100.0);
      }
    }
    std::vector<std::uint32_t> hi;
    auto hvid = [](int i, int j) -> std::uint32_t { return static_cast<std::uint32_t>(j * 5 + i); };
    for (int j = 0; j < 4; ++j) {
      for (int i = 0; i < 4; ++i) {
        if ((i == 1 || i == 2) && (j == 1 || j == 2)) continue;  // internal hide-boundary hole
        hi.insert(hi.end(), {hvid(i, j), hvid(i + 1, j), hvid(i + 1, j + 1),
                             hvid(i, j), hvid(i + 1, j + 1), hvid(i, j + 1)});
      }
    }
    SurfaceCoverageSettings sHole;
    sHole.metric = SurfaceCoverageMetric::MaxEdgeLength;
    sHole.goodThreshold = 20.0;
    sHole.poorThreshold = 40.0;
    sHole.excludeOuterHull = true;
    const SurfaceCoverageReport rHole = EvaluateSurfaceCoverage(hv, hi, sHole);
    CHECK(rHole.totalTriangles == 24);
    CHECK(rHole.excludedHullTriangles == 14);
    CHECK(rHole.evaluatedTriangles == 10);
    CHECK(rHole.goodTriangles == 10);
  }
}

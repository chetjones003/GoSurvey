// Regression tests for filled-region (solid hatch) geometry helpers (GoSurvey/Document/HatchGeom.hpp).
// These back REQ-042: clicking inside a hatch selects it (point-in-polygon, holes excluded),
// box-select uses the outer bounds, and MOVE translates every loop vertex. Pure compute — no
// UI/GL, so they run in the GoSurveyTests target without linking the command layer (ADR-002/016).

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <vector>

#include <GoSurvey/Document/HatchGeom.hpp>
#include <GoSurvey/Geometry/HatchBoundary.hpp>
#include "commands/HatchPat.hpp"
#include "commands/HatchPattern.hpp"

using hatchboundary::Seg;

namespace {

// A 10×10 outer square (0,0)-(10,10) with a 4×4 square hole (3,3)-(7,7).
CadFilledRegion SquareWithHole() {
  CadFilledRegion fr;
  fr.vertsXyz = {0, 0, 0, 10, 0, 0, 10, 10, 0, 0, 10, 0,   // outer loop (loop 0), x,y,z triplets
                 3, 3, 0, 7,  3, 0, 7,  7,  0, 3, 7,  0};  // hole loop  (loop 1)
  fr.loopStart = {0, 4};
  return fr;
}

}  // namespace

TEST_CASE("ContainsPoint: inside outer and outside holes", "[hatch]") {
  const CadFilledRegion fr = SquareWithHole();
  // Inside the solid ring (outer, not in the hole).
  REQUIRE(hatchgeom::ContainsPoint(fr, 1.0, 5.0));
  REQUIRE(hatchgeom::ContainsPoint(fr, 5.0, 1.0));
  // Inside the hole → NOT contained (REQ-042: clicking a hole does not select the fill).
  REQUIRE_FALSE(hatchgeom::ContainsPoint(fr, 5.0, 5.0));
  // Outside the outer boundary.
  REQUIRE_FALSE(hatchgeom::ContainsPoint(fr, 11.0, 5.0));
  REQUIRE_FALSE(hatchgeom::ContainsPoint(fr, -1.0, -1.0));
}

TEST_CASE("OuterAreaAbs ignores winding and holes", "[hatch]") {
  const CadFilledRegion fr = SquareWithHole();
  REQUIRE(hatchgeom::OuterAreaAbs(fr) == 100.0);  // outer loop area, hole not subtracted

  // Reverse the outer winding — area magnitude is unchanged.
  CadFilledRegion cw;
  cw.vertsXyz = {0, 0, 0, 0, 10, 0, 10, 10, 0, 10, 0, 0};
  cw.loopStart = {0};
  REQUIRE(hatchgeom::OuterAreaAbs(cw) == 100.0);
}

TEST_CASE("Smallest enclosing region wins on overlap (pick priority)", "[hatch]") {
  // The pick logic in PickFilledRegionAt prefers the smallest-area region that contains the point.
  std::vector<CadFilledRegion> regions;
  CadFilledRegion big;
  big.vertsXyz = {0, 0, 0, 20, 0, 0, 20, 20, 0, 0, 20, 0};
  big.loopStart = {0};
  CadFilledRegion small;
  small.vertsXyz = {5, 5, 0, 9, 5, 0, 9, 9, 0, 5, 9, 0};
  small.loopStart = {0};
  regions.push_back(big);
  regions.push_back(small);

  int best = -1;
  double bestArea = 0.0;
  for (size_t i = 0; i < regions.size(); ++i) {
    if (!hatchgeom::ContainsPoint(regions[i], 7.0, 7.0))
      continue;
    const double area = hatchgeom::OuterAreaAbs(regions[i]);
    if (best < 0 || area < bestArea) {
      best = static_cast<int>(i);
      bestArea = area;
    }
  }
  REQUIRE(best == 1);  // the small region, though both contain (7,7)
}

TEST_CASE("OuterBounds reports the outer-loop AABB", "[hatch]") {
  const CadFilledRegion fr = SquareWithHole();
  double mnX = 0, mnY = 0, mxX = 0, mxY = 0;
  REQUIRE(hatchgeom::OuterBounds(fr, &mnX, &mnY, &mxX, &mxY));
  REQUIRE(mnX == 0.f);
  REQUIRE(mnY == 0.f);
  REQUIRE(mxX == 10.f);
  REQUIRE(mxY == 10.f);

  CadFilledRegion degenerate;  // fewer than 3 verts → no bounds
  degenerate.vertsXyz = {1, 1, 0, 2, 2, 0};
  degenerate.loopStart = {0};
  REQUIRE_FALSE(hatchgeom::OuterBounds(degenerate, &mnX, &mnY, &mxX, &mxY));
}

TEST_CASE("Translate moves every loop vertex and preserves containment", "[hatch]") {
  CadFilledRegion fr = SquareWithHole();
  hatchgeom::Translate(fr, 100.f, -50.f);

  // Outer first vertex moved by the delta.
  REQUIRE(fr.vertsXyz[0] == 100.f);
  REQUIRE(fr.vertsXyz[1] == -50.f);
  // Hole vertex moved too (loop 1 starts at vertex index 4 → floats 12,13 at stride 3).
  REQUIRE(fr.vertsXyz[12] == 103.f);
  REQUIRE(fr.vertsXyz[13] == -47.f);
  // Z is untouched by a planar translate (ADR-025 D2 — elevation is not a pan offset).
  REQUIRE(fr.vertsXyz[2] == 0.f);
  REQUIRE(fr.vertsXyz[14] == 0.f);

  // A point that was inside the ring before is inside the translated ring at the shifted location.
  REQUIRE(hatchgeom::ContainsPoint(fr, 101.0, -45.0));
  REQUIRE_FALSE(hatchgeom::ContainsPoint(fr, 1.0, 5.0));  // old location no longer covered
}

TEST_CASE("Translate carries an explicit dz (REQ-320)", "[hatch]") {
  // The two-argument call above stays Z-untouched via the default; a 3D MOVE has to be able to
  // move a filled region's elevation like every other entity type REQ-320 names.
  CadFilledRegion fr = SquareWithHole();
  hatchgeom::Translate(fr, 100.f, -50.f, 25.f);
  REQUIRE(fr.vertsXyz[0] == 100.f);
  REQUIRE(fr.vertsXyz[1] == -50.f);
  REQUIRE(fr.vertsXyz[2] == 25.f);
  REQUIRE(fr.vertsXyz[14] == 25.f);  // the hole vertex's elevation moved too
}

namespace {

// Four line segments forming the rectangle (x0,y0)-(x1,y1).
std::vector<Seg> Rect(float x0, float y0, float x1, float y1) {
  return {{x0, y0, x1, y0}, {x1, y0, x1, y1}, {x1, y1, x0, y1}, {x0, y1, x0, y0}};
}

}  // namespace

TEST_CASE("Boundary trace: closed rectangle around the seed", "[hatch][boundary]") {
  const std::vector<Seg> segs = Rect(0, 0, 10, 10);
  std::vector<double> loop;
  REQUIRE(hatchboundary::TraceEnclosingLoop(segs, 5.0, 5.0, &loop));
  REQUIRE(loop.size() == 8);  // four corners
  REQUIRE(hatchboundary::detail::LoopContains(loop, 5.0, 5.0));
  REQUIRE(hatchboundary::detail::LoopAreaAbs(loop) == Catch::Approx(100.0));
}

TEST_CASE("Boundary trace: open boundary (gap) finds no region", "[hatch][boundary]") {
  // Rectangle missing its top edge — no closed loop encloses the seed (REQ-201: place nothing).
  std::vector<Seg> segs = {{0, 0, 10, 0}, {10, 0, 10, 10}, {0, 10, 0, 0}};
  std::vector<double> loop;
  REQUIRE_FALSE(hatchboundary::TraceEnclosingLoop(segs, 5.0, 5.0, &loop));
}

TEST_CASE("Boundary trace: seed outside all geometry finds nothing", "[hatch][boundary]") {
  const std::vector<Seg> segs = Rect(0, 0, 10, 10);
  std::vector<double> loop;
  REQUIRE_FALSE(hatchboundary::TraceEnclosingLoop(segs, 50.0, 50.0, &loop));
}

TEST_CASE("Boundary trace: nested squares pick the smallest enclosing loop", "[hatch][boundary]") {
  std::vector<Seg> segs = Rect(0, 0, 10, 10);
  const std::vector<Seg> inner = Rect(3, 3, 7, 7);
  segs.insert(segs.end(), inner.begin(), inner.end());

  // Seed inside the inner square → traces the inner square (area 16).
  std::vector<double> loop;
  REQUIRE(hatchboundary::TraceEnclosingLoop(segs, 5.0, 5.0, &loop));
  REQUIRE(hatchboundary::detail::LoopAreaAbs(loop) == Catch::Approx(16.0));

  // Seed between the squares → the inner square does not contain it, so the outer square wins (area 100).
  std::vector<double> loop2;
  REQUIRE(hatchboundary::TraceEnclosingLoop(segs, 1.0, 5.0, &loop2));
  REQUIRE(hatchboundary::detail::LoopAreaAbs(loop2) == Catch::Approx(100.0));
}

TEST_CASE("Boundary trace: drawn linework that crosses, overshoots and ends mid-line", "[hatch][boundary]") {
  // A 10 x 10 area whose sides overshoot the corners by 1, a divider that ends on the left and right sides
  // (T-junctions at y = 6), and a tick sticking into the lower part. None of it meets end to end.
  const std::vector<Seg> segs = {
      {-1, 0, 11, 0}, {10, -1, 10, 11}, {11, 10, -1, 10}, {0, 11, 0, -1},  // overshooting sides
      {0, 6, 10, 6},                                                       // divider, ends on both sides
      {5, 0, 5, 2},                                                        // tick off the bottom edge
  };
  std::vector<double> lower;
  REQUIRE(hatchboundary::TraceEnclosingLoop(segs, 2.0, 3.0, &lower));
  CHECK(hatchboundary::detail::LoopAreaAbs(lower) == Catch::Approx(60.0));
  std::vector<double> upper;
  REQUIRE(hatchboundary::TraceEnclosingLoop(segs, 2.0, 8.0, &upper));
  CHECK(hatchboundary::detail::LoopAreaAbs(upper) == Catch::Approx(40.0));
}

TEST_CASE("Boundary trace: a stack of long parallel lines beside the area", "[hatch][boundary]") {
  // Thousands of long horizontal lines (contours, survey lines) sweep along Y, where they are disjoint.
  std::vector<Seg> segs = Rect(0, 0, 10, 10);
  for (int i = 0; i < 4000; ++i) {
    const double y = 20.0 + i * 0.01;
    segs.push_back({-100000.0, y, 100000.0, y});
  }
  std::vector<double> loop;
  REQUIRE(hatchboundary::TraceEnclosingLoop(segs, 5.0, 5.0, &loop));
  CHECK(hatchboundary::detail::LoopAreaAbs(loop) == Catch::Approx(100.0));
}

namespace {
// A minimal ANSI31-like definition: one solid family at 45°, 3-unit perpendicular spacing.
hatchpat::Def Ansi31Def() {
  hatchpat::Def d;
  d.name = "ANSI31";
  hatchpat::Line ln;
  ln.angleDeg = 45.0;
  ln.dy = 3.0;
  d.lines.push_back(ln);
  return d;
}
}  // namespace

TEST_CASE("Pattern generation: solid region yields no segments", "[hatch][pattern]") {
  CadFilledRegion fr;
  fr.vertsXyz = {0, 0, 0, 10, 0, 0, 10, 10, 0, 0, 10, 0};
  fr.loopStart = {0};
  // default patternName empty → solid
  std::vector<double> segs;
  REQUIRE(hatchpattern::BuildSegments(fr, Ansi31Def(), &segs) == 0);
  REQUIRE(segs.empty());
}

TEST_CASE("Pattern generation: line family is clipped inside the region", "[hatch][pattern]") {
  CadFilledRegion fr;
  fr.vertsXyz = {0, 0, 0, 10, 0, 0, 10, 10, 0, 0, 10, 0};
  fr.loopStart = {0};
  fr.patternName = "ANSI31";  // single 45° family
  fr.patternScale = 1.f;
  std::vector<double> segs;
  const int n = hatchpattern::BuildSegments(fr, Ansi31Def(), &segs);
  REQUIRE(n > 0);
  REQUIRE(segs.size() == static_cast<size_t>(n) * 4);
  // Every emitted endpoint lies within the region bounds (clipped), with a small tolerance.
  for (size_t i = 0; i + 1 < segs.size(); i += 2) {
    REQUIRE(segs[i] >= -1e-3f);
    REQUIRE(segs[i] <= 10.f + 1e-3f);
    REQUIRE(segs[i + 1] >= -1e-3f);
    REQUIRE(segs[i + 1] <= 10.f + 1e-3f);
  }
  // Each emitted segment midpoint is inside the solid region (true for a convex square with no holes).
  for (size_t s = 0; s + 3 < segs.size(); s += 4) {
    const double mx = 0.5 * (segs[s] + segs[s + 2]);
    const double my = 0.5 * (segs[s + 1] + segs[s + 3]);
    REQUIRE(hatchgeom::ContainsPoint(fr, mx, my));
  }
}

TEST_CASE("Pattern generation: a hole carves gaps (midpoints avoid the hole)", "[hatch][pattern]") {
  CadFilledRegion fr;
  fr.vertsXyz = {0, 0, 0, 20, 0, 0, 20, 20, 0, 0,  20, 0,    // outer
                 7, 7, 0, 13, 7, 0, 13, 13, 0, 7,  13, 0};   // hole
  fr.loopStart = {0, 4};
  fr.patternName = "ANSI31";
  std::vector<double> segs;
  REQUIRE(hatchpattern::BuildSegments(fr, Ansi31Def(), &segs) > 0);
  // No emitted segment midpoint falls inside the hole (even-odd clipping respects islands).
  for (size_t s = 0; s + 3 < segs.size(); s += 4) {
    const double mx = 0.5 * (segs[s] + segs[s + 2]);
    const double my = 0.5 * (segs[s + 1] + segs[s + 3]);
    const bool inHole = (mx > 7.0 && mx < 13.0 && my > 7.0 && my < 13.0);
    REQUIRE_FALSE(inHole);
  }
}

TEST_CASE("Pattern generation: larger scale produces fewer lines", "[hatch][pattern]") {
  CadFilledRegion fr;
  fr.vertsXyz = {0, 0, 0, 40, 0, 0, 40, 40, 0, 0, 40, 0};
  fr.loopStart = {0};
  fr.patternName = "ANSI31";
  fr.patternScale = 1.f;
  std::vector<double> dense;
  const int nDense = hatchpattern::BuildSegments(fr, Ansi31Def(), &dense);
  fr.patternScale = 3.f;
  std::vector<double> sparse;
  const int nSparse = hatchpattern::BuildSegments(fr, Ansi31Def(), &sparse);
  REQUIRE(nSparse < nDense);
}

TEST_CASE("PAT parser: names, descriptions, family lines, dashes", "[hatch][patparse]") {
  const std::string text =
      ";; a comment\n"
      "*SOLID, Solid fill\n"
      "45, 0,0, 0,.125\n"
      "*ANSI31,ANSI Iron, Brick, Stone masonry\n"
      "45, 0, 0, 0, 3.175 \n"
      "*DASHED, dashed demo\n"
      "0, 0,0, 0,5, 6.35,-3.175\n";
  std::vector<hatchpat::Def> defs;
  REQUIRE(hatchpat::Parse(text, &defs) == 3);

  const hatchpat::Def* solid = hatchpat::Find(defs, "solid");  // case-insensitive
  REQUIRE(solid != nullptr);
  REQUIRE(solid->description == "Solid fill");
  REQUIRE(solid->lines.size() == 1);

  const hatchpat::Def* ansi = hatchpat::Find(defs, "ANSI31");
  REQUIRE(ansi != nullptr);
  REQUIRE(ansi->description == "ANSI Iron, Brick, Stone masonry");  // commas in description preserved
  REQUIRE(ansi->lines.size() == 1);
  REQUIRE(ansi->lines[0].angleDeg == Catch::Approx(45.0));
  REQUIRE(ansi->lines[0].dy == Catch::Approx(3.175));
  REQUIRE(ansi->lines[0].dashes.empty());

  const hatchpat::Def* dash = hatchpat::Find(defs, "DASHED");
  REQUIRE(dash != nullptr);
  REQUIRE(dash->lines[0].dashes.size() == 2);
  REQUIRE(dash->lines[0].dashes[0] == Catch::Approx(6.35));
  REQUIRE(dash->lines[0].dashes[1] == Catch::Approx(-3.175));
}

TEST_CASE("Pattern generation: a tilted hatch's pattern lies in its own plane", "[hatch][pattern][issue1700]") {
  // A 10x10 square standing in the plane x = 5 (normal +X).
  CadFilledRegion fr;
  fr.vertsXyz = {5, 0, 0, 5, 10, 0, 5, 10, 10, 5, 0, 10};
  fr.loopStart = {0};
  fr.patternName = "ANSI31";
  fr.nx = 1.f;
  fr.ny = 0.f;
  fr.nz = 0.f;
  std::vector<double> segs;
  const int n = hatchpattern::BuildSegmentsInPlane(fr, Ansi31Def(), &segs);
  REQUIRE(n > 0);
  REQUIRE(segs.size() == static_cast<size_t>(n) * 6);
  for (size_t i = 0; i + 2 < segs.size(); i += 3) {
    CHECK(segs[i] == Catch::Approx(5.0).margin(1e-9));  // on the plane
    CHECK(segs[i + 1] >= -1e-3);
    CHECK(segs[i + 1] <= 10.0 + 1e-3);
    CHECK(segs[i + 2] >= -1e-3);
    CHECK(segs[i + 2] <= 10.0 + 1e-3);
  }
  // The same square in plan yields as many segments: the pattern is the same, only its plane differs.
  CadFilledRegion flat;
  flat.vertsXyz = {0, 0, 0, 10, 0, 0, 10, 10, 0, 0, 10, 0};
  flat.loopStart = {0};
  flat.patternName = "ANSI31";
  std::vector<double> flatSegs;
  CHECK(hatchpattern::BuildSegmentsInPlane(flat, Ansi31Def(), &flatSegs) == n);
  for (size_t i = 2; i < flatSegs.size(); i += 3)
    CHECK(flatSegs[i] == 0.0);
}

TEST_CASE("Hatch plane helpers: angle range, pattern direction, boundary plane (issue #1700)", "[hatch][issue1700]") {
  CHECK(hatchgeom::WrapPatternAngleDeg(200.0) == Catch::Approx(-160.0));
  CHECK(hatchgeom::WrapPatternAngleDeg(180.0) == Catch::Approx(180.0));
  CHECK(hatchgeom::WrapPatternAngleDeg(-180.0) == Catch::Approx(180.0));
  CHECK(hatchgeom::WrapPatternAngleDeg(-75.0) == Catch::Approx(-75.0));
  CHECK(hatchgeom::StoredPatternAngleDeg(-180.0) == 180.f);
  CHECK(hatchgeom::StoredPatternAngleDeg(-179.999999999) == 180.f);  // a hair off -180 is the same direction
  CHECK(hatchgeom::StoredPatternAngleDeg(-179.5) == -179.5f);

  CadFilledRegion fr;  // a square standing in the plane x = 5
  fr.loopStart = {0};
  fr.vertsXyz = {5, 0, 0, 5, 10, 0, 5, 10, 10, 5, 0, 10};
  ray3d::Vec3 n{};
  REQUIRE(hatchgeom::BoundaryPlaneNormal(fr, &n));
  CHECK(n.x == Catch::Approx(1.0));
  CHECK(n.y == Catch::Approx(0.0).margin(1e-12));
  CHECK(n.z == Catch::Approx(0.0).margin(1e-12));

  fr.nx = 1.f;
  fr.ny = 0.f;
  fr.nz = 0.f;
  fr.patternAngleDeg = 90.f;  // OCS Y for normal +X is world +Z
  const ray3d::Vec3 d = hatchgeom::PatternDirection(fr);
  CHECK(d.x == Catch::Approx(0.0).margin(1e-9));
  CHECK(d.y == Catch::Approx(0.0).margin(1e-9));
  CHECK(d.z == Catch::Approx(1.0));

  CadFilledRegion draped = SquareWithHole();  // the outer loop, one corner lifted: no single plane
  draped.vertsXyz[8] = 3.0;
  CHECK_FALSE(hatchgeom::BoundaryPlaneNormal(draped, &n));
  CadFilledRegion tiltedHole;  // a vertical outer square on x = 5 with a hole whose corner is off the plane
  tiltedHole.loopStart = {0, 4};
  tiltedHole.vertsXyz = {5, 0, 0, 5, 10, 0, 5, 10, 10, 5, 0, 10, 5, 3, 3, 5, 7, 3, 6, 7, 7, 5, 3, 7};
  CHECK_FALSE(hatchgeom::BoundaryPlaneNormal(tiltedHole, &n));
  tiltedHole.vertsXyz[18] = 5;  // back on the plane
  CHECK(hatchgeom::BoundaryPlaneNormal(tiltedHole, &n));
  CadFilledRegion degenerate;
  degenerate.loopStart = {0};
  degenerate.vertsXyz = {0, 0, 0, 1, 1, 1, 2, 2, 2};
  CHECK_FALSE(hatchgeom::BoundaryPlaneNormal(degenerate, &n));
}

TEST_CASE("TraceIslands: outermost closed linework inside the boundary (issue #1624)", "[hatch][boundary]") {
  std::vector<hatchboundary::Seg> segs;
  const auto rect = [&](double x0, double y0, double x1, double y1) {
    segs.push_back({x0, y0, x1, y0});
    segs.push_back({x1, y0, x1, y1});
    segs.push_back({x1, y1, x0, y1});
    segs.push_back({x0, y1, x0, y0});
  };
  rect(0, 0, 20, 10);
  rect(2, 2, 8, 8);    // an island...
  rect(4, 4, 6, 6);    // ...with another inside it
  rect(12, 3, 16, 7);  // an island split in two by a divider
  segs.push_back({14, 3, 14, 7});
  rect(30, 0, 40, 10);          // outside
  segs.push_back({0, 9, 1, 9});  // a tick on the boundary

  std::vector<double> outer;
  REQUIRE(hatchboundary::TraceEnclosingLoop(segs, 10, 5, &outer));
  CHECK(hatchboundary::detail::LoopAreaAbs(outer) == Catch::Approx(200.0));
  const auto islands = hatchboundary::TraceIslands(segs, outer);
  REQUIRE(islands.size() == 2);
  CHECK(hatchboundary::detail::LoopAreaAbs(islands[0]) + hatchboundary::detail::LoopAreaAbs(islands[1]) ==
        Catch::Approx(52.0));

  REQUIRE(hatchboundary::TraceEnclosingLoop(segs, 3, 5, &outer));
  const auto nested = hatchboundary::TraceIslands(segs, outer);
  REQUIRE(nested.size() == 1);
  CHECK(hatchboundary::detail::LoopAreaAbs(nested[0]) == Catch::Approx(4.0));
}

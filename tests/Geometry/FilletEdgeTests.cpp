// REQ-323 (D-2026-09-05-c, ADR-046 amendment (j), GitHub issue #148 acceptance 5) — FILLET: round
// an edge with a rolling ball.
//
// **Every number here is a closed form, written before the implementation.** A fillet of radius `r`
// on a 90-degree edge of length `L` removes a prism of cross-section `r^2 (1 - pi/4)` and adds a
// quarter-cylinder of lateral area `(pi r / 2) L`, while each adjacent face loses a strip `r L` and
// each end face loses a quarter-disc `pi r^2 / 4`. Those are the acceptance numbers REQ-323 states,
// and they are what these cases compare against — not a tolerance, and not whatever the code
// happens to produce.
//
// The wedge case is the one that matters most: its dihedral is not 90 degrees, so a fillet that
// simply cut `r` off each face would pass the box and fail here. That is the difference between the
// rolling-ball model and an approximation of it.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <string>
#include <vector>

#include <GoSurvey/Geometry/brep.hpp>

#include "EdgeBlendFixtures.hpp"

using Catch::Approx;
using brep::Problem;

namespace {

/// What rounding a square edge takes off per foot of it, over r^2.
constexpr double kSquareEdge = 1.0 - kPi / 4.0;
/// The part two such cuts share where they meet at a square corner, over r^3: the integral over the
/// depth of the square of the cut's width there.
constexpr double kSquareCornerShared = 5.0 / 3.0 - kPi / 2.0;

/// What rounding the edge from \p a to \p b takes off, between faces with outward normals \p nA and \p nB and end
/// faces with normals \p endA and \p endB. In section the cut is the kite from the edge to the tangent points and
/// the centre, less the circle's sector. Its length falls off evenly with depth, so each of the two counts for its
/// area times the length at its centroid, which lies on the bisector.
double RoundedOff(const ray3d::Vec3& a, const ray3d::Vec3& b, ray3d::Vec3 nA, ray3d::Vec3 nB, const ray3d::Vec3& endA,
                  const ray3d::Vec3& endB, double r) {
  nA = ray3d::Normalize(nA), nB = ray3d::Normalize(nB);
  const ray3d::Vec3 along = ray3d::Normalize(ray3d::Sub(b, a));
  const ray3d::Vec3 inward = ray3d::Normalize(ray3d::Scale(ray3d::Add(nA, nB), -1.0));
  const double half = 0.5 * (kPi - std::acos(ray3d::Dot(nA, nB)));  // half the angle between the faces
  const double turn = 0.5 * kPi - half, setback = r / std::tan(half), centre = r / std::sin(half);
  const double length = ray3d::Length(ray3d::Sub(b, a));
  const auto lengthAt = [&](double depth) {
    return length + depth * (ray3d::Dot(endA, inward) / ray3d::Dot(endA, along) -
                             ray3d::Dot(endB, inward) / ray3d::Dot(endB, along));
  };
  return r * setback * lengthAt((setback * std::cos(half) + centre) / 3.0) -
         r * r * turn * lengthAt(centre - 2.0 * r * std::sin(turn) / (3.0 * turn));
}

}  // namespace

TEST_CASE("Fillet: a box edge, against the closed form", "[fillet][req323]") {
  // x in [-10,10], y in [-5,5], z in [0,8]. The top-back edge runs along X at y = 5, z = 8, so its
  // midpoint is (0,5,8) and its length is 20. The faces meeting it are the top (+Z) and back (+Y).
  const brep::Solid box = Box(20.0, 10.0, 8.0);
  const int ei = EdgeAt(box, {0.0, 5.0, 8.0});
  REQUIRE(ei >= 0);

  brep::Solid out;
  Problem why{};
  const bool okFillet = brep::FilletEdge(box, ei, 2.0, &out, &why);
  // (the acceptance number below was CORRECTED by this test - see the note on the area)
  REQUIRE(okFillet);
  REQUIRE(why == Problem::Ok);
  REQUIRE(brep::Validate(out) == Problem::Ok);

  // REQ-323's acceptance, to the last digit the closed forms give.
  //
  // **The AREA here corrected the requirement.** REQ-323 was first written with `800 + 18*pi`, on
  // the reasoning that each end face loses a quarter-disc where the fillet passes. It does not: the
  // end face is the cross-section plane, so what it loses is the same cross-section the removed
  // prism has, `r^2 (1 - pi/4)` — the sliver BETWEEN the square corner and the arc, not the disc
  // inside the arc. Confirmed face by face (160 + 120 + 160 + 200 + 2*79.141593 + 20*pi) before the
  // requirement was changed, so the number below is derived twice by hand and once by the code.
  //
  // Writing the acceptance as arithmetic BEFORE the implementation is what made that visible at all;
  // a test written afterwards would have recorded whatever came out.
  const brep::MassProperties mp = brep::ComputeMassProperties(out);
  REQUIRE(mp.valid);
  CHECK(mp.volume == Approx(1520.0 + 20.0 * kPi).epsilon(1e-12));
  CHECK(mp.surfaceArea == Approx(792.0 + 22.0 * kPi).epsilon(1e-12));

  // The topology delta of ADR-046 amendment (j): V+2, E+3, F+1, Euler unchanged.
  CHECK(out.vertices.size() == 10);
  CHECK(out.edges.size() == 15);
  CHECK(out.faces.size() == 7);
  CHECK(brep::EulerCharacteristic(out) == brep::EulerCharacteristic(box));

  // Exactly one cylindrical face, of the radius asked for. A fillet that built the right volume out
  // of the wrong surface kind would pass the numbers above and be wrong for everything after.
  int cyl = 0;
  for (const brep::Face& f : out.faces)
    if (f.surface.kind == brep::SurfaceKind::Cylinder) {
      ++cyl;
      CHECK(f.surface.radius == Approx(2.0));
      CHECK(f.surface.height == Approx(20.0));
      CHECK(f.uEnd - f.uStart == Approx(kPi * 0.5));  // 90-degree edge -> quarter cylinder
    }
  CHECK(cyl == 1);

  // The recipe is dropped: a filleted box is not the box its recipe describes (REQ-323 item 9).
  CHECK(out.recipe.kind == brep::PrimitiveKind::None);
}

TEST_CASE("Fillet: the setback follows the dihedral, not the radius", "[fillet][req323]") {
  // A WEDGE, and this is the case that separates the rolling-ball model from "cut r off each face".
  // `MakeWedge` is full height at x = -L/2 falling to zero at x = +L/2, so its ridge runs along Y at
  // (x = -L/2, z = h) between the back face and the slant.
  //
  // In the XZ cross-section the ridge's two edges leave it along (0,-1) and (L,-h)/|.|, so the
  // interior dihedral is acos(h / sqrt(L^2 + h^2)) — for 20 x 8 that is 68.199 degrees, not 90 —
  // and the setback is r / tan(theta/2), which is 1.4758 r rather than r.
  brep::Solid wedge;
  Problem why{};
  REQUIRE(brep::MakeWedge(World(), 20.0, 10.0, 8.0, &wedge, &why));

  const int ei = EdgeAt(wedge, {-10.0, 0.0, 8.0});
  REQUIRE(ei >= 0);
  brep::Solid out;
  REQUIRE(brep::FilletEdge(wedge, ei, 2.0, &out, &why));
  REQUIRE(brep::Validate(out) == Problem::Ok);
  CHECK(out.faces.size() == wedge.faces.size() + 1);

  const double theta = std::acos(8.0 / std::sqrt(20.0 * 20.0 + 8.0 * 8.0));
  const double setback = 2.0 / std::tan(0.5 * theta);
  // tan(theta/2) = (1 - cos theta) / sin theta, and with cos theta = h/sqrt(L^2+h^2) and
  // sin theta = L/sqrt(L^2+h^2) that is (sqrt(L^2+h^2) - h) / L. So the setback has its own closed
  // form, 2*L*r / (sqrt(L^2+h^2) - h), which for r = 2, L = 20, h = 8 is 40/(sqrt(464) - 8).
  //
  // Written as the formula rather than as a decimal: a hand-typed 2.9516 here was wrong by 0.0025
  // and this case caught it, which is the same lesson the box's area taught two functions up.
  const double setbackClosed = 40.0 / (std::sqrt(464.0) - 8.0);
  CHECK(setback == Approx(setbackClosed).epsilon(1e-12));
  CHECK(setback == Approx(2.9540659229).margin(1e-9));  // and emphatically not 2.0

  // The tangent line on the BACK face (x = -10, outward -X) sits `setback` below the old ridge, so
  // its z is 8 - setback. Found by looking for a vertex there rather than by index, because the
  // compaction pass renumbers.
  bool found = false;
  for (const brep::Vertex& v : out.vertices)
    if (std::fabs(v.p.x + 10.0) < 1e-9 && std::fabs(v.p.z - (8.0 - setback)) < 1e-6)
      found = true;
  CHECK(found);
}

TEST_CASE("Fillet: a radius that does not fit is refused before anything is built",
          "[fillet][req323]") {
  // ADR-046 amendment (i): `SelfIntersects` is documented as not general, so this cannot be an
  // after-the-fact test. The box's back face is only 8 tall, so the setback (= r at 90 degrees) must
  // be strictly under 8.
  const brep::Solid box = Box(20.0, 10.0, 8.0);
  const int ei = EdgeAt(box, {0.0, 5.0, 8.0});
  REQUIRE(ei >= 0);
  brep::Solid out;
  Problem why{};

  CHECK(brep::FilletEdge(box, ei, 7.99, &out, &why));  // fits, barely

  for (const double r : {8.0, 8.5, 100.0}) {
    brep::Solid none;
    Problem w{};
    CHECK_FALSE(brep::FilletEdge(box, ei, r, &none, &w));
    // At the limit the face does not merely become thin, it vanishes — so equality is refused too.
    CHECK(w == Problem::FilletRadiusTooLarge);
    CHECK(none.faces.empty());  // untouched, not half-built
  }
  for (const double r : {0.0, -1.0}) {
    Problem w{};
    brep::Solid none;
    CHECK_FALSE(brep::FilletEdge(box, ei, r, &none, &w));
    CHECK(w == Problem::FilletRadiusNotPositive);
  }
}

TEST_CASE("Fillet: what it refuses, each by name", "[fillet][req323]") {
  brep::Solid cyl;
  Problem why{};
  REQUIRE(brep::MakeCylinder(World(), 5.0, 10.0, &cyl, &why));

  SECTION("a curved face beside the edge") {
    // A cylinder's vertical seam edge lies between two halves of the WALL: both faces curved.
    int seam = -1;
    for (std::size_t i = 0; i < cyl.edges.size(); ++i)
      if (cyl.edges[i].kind == brep::CurveKind::Line)
        seam = static_cast<int>(i);
    REQUIRE(seam >= 0);
    brep::Solid out;
    Problem w{};
    CHECK_FALSE(brep::FilletEdge(cyl, seam, 1.0, &out, &w));
    CHECK(w == Problem::FilletFaceNotPlanar);
  }

  SECTION("an arc edge") {
    int rim = -1;
    for (std::size_t i = 0; i < cyl.edges.size(); ++i)
      if (cyl.edges[i].kind == brep::CurveKind::Arc)
        rim = static_cast<int>(i);
    REQUIRE(rim >= 0);
    brep::Solid out;
    Problem w{};
    CHECK_FALSE(brep::FilletEdge(cyl, rim, 1.0, &out, &w));
    CHECK(w == Problem::FilletEdgeNotLine);
  }

  SECTION("an index that names nothing") {
    brep::Solid out;
    Problem w{};
    CHECK_FALSE(brep::FilletEdge(cyl, 9999, 1.0, &out, &w));
    CHECK(w == Problem::IndexOutOfRange);
  }
}

TEST_CASE("Fillet: two edges with no shared corner are rounded together", "[fillet][req323]") {
  const brep::Solid box = Box(20.0, 10.0, 8.0);
  const int topBack = EdgeAt(box, {0.0, 5.0, 8.0});     // along X at y=5, z=8
  const int topFront = EdgeAt(box, {0.0, -5.0, 8.0});   // along X at y=-5, z=8
  REQUIRE(topBack >= 0);
  REQUIRE(topFront >= 0);

  brep::Solid out;
  // Two OPPOSITE top edges share no vertex, so they are independent and both are rounded in one
  // operation. Twice the volume comes off, and the topology delta applies twice.
  Problem ok{};
  REQUIRE(brep::FilletEdges(box, {topBack, topFront}, 2.0, &out, &ok));
  CHECK(brep::Validate(out) == Problem::Ok);
  CHECK(out.faces.size() == 8);
  CHECK(out.edges.size() == 18);
  CHECK(out.vertices.size() == 12);
  const brep::MassProperties mp = brep::ComputeMassProperties(out);
  CHECK(mp.volume == Approx(1600.0 - 2.0 * 20.0 * (4.0 - kPi)).epsilon(1e-12));
}

TEST_CASE("Fillet: a concave edge is refused, not silently built", "[fillet][req323]") {
  // REQ-323 item 6. A hand-built fixture, same style as the parallel-faces case above: convex vs.
  // concave is decided entirely by `dot(uA, nB)`, where `uA` is `cross(nA, dirA)` and `dirA` follows
  // the edge's traversal direction in face A's own loop. Face A here traverses the edge FORWARD
  // (`reversed = false`), which is the mirror image of a real convex corner's winding for this same
  // pair of face normals -- material occupies more than a quarter-turn, the opposite of a box corner.
  brep::Solid s;
  s.vertices.push_back(brep::Vertex{{0.0, 0.0, 0.0}});
  s.vertices.push_back(brep::Vertex{{10.0, 0.0, 0.0}});
  brep::Edge edge0;
  edge0.kind = brep::CurveKind::Line;
  edge0.v0 = 0;
  edge0.v1 = 1;
  s.edges.push_back(edge0);
  const int e0 = 0;

  brep::Face a;
  a.surface.kind = brep::SurfaceKind::Plane;
  a.surface.frame.zAxis = {0.0, 0.0, 1.0};
  a.loops.push_back(brep::Loop{{brep::EdgeUse{e0, false}}});
  s.faces.push_back(a);

  brep::Face b;
  b.surface.kind = brep::SurfaceKind::Plane;
  b.surface.frame.zAxis = {0.0, 1.0, 0.0};  // perpendicular to a, not parallel
  b.loops.push_back(brep::Loop{{brep::EdgeUse{e0, true}}});
  s.faces.push_back(b);

  brep::Solid out;
  Problem w{};
  CHECK_FALSE(brep::FilletEdge(s, e0, 1.0, &out, &w));
  CHECK(w == Problem::FilletEdgeConcave);
}

TEST_CASE("Fillet: two coplanar faces meeting an edge are refused, not divided by zero",
          "[fillet][req323]") {
  // A hand-built fixture rather than a primitive: no `Make*` shape in the kernel produces two
  // PARALLEL planar faces meeting a straight edge (that is a degenerate fold, not a solid corner),
  // so this pathological case is only reachable by constructing it directly — the way REQ-313's
  // `paramLoops` documents itself as "exercised only by hand-built test fixtures until" its consumer
  // exists. `tan(theta/2)` is undefined at theta = 0, which is exactly why this must be a pre-check.
  brep::Solid s;
  s.vertices.push_back(brep::Vertex{{0.0, 0.0, 0.0}});
  s.vertices.push_back(brep::Vertex{{10.0, 0.0, 0.0}});
  const int v0 = 0;
  const int v1 = 1;
  brep::Edge edge0;
  edge0.kind = brep::CurveKind::Line;
  edge0.v0 = v0;
  edge0.v1 = v1;
  s.edges.push_back(edge0);
  const int e0 = 0;

  brep::Face a;
  a.surface.kind = brep::SurfaceKind::Plane;
  a.surface.frame.zAxis = {0.0, 0.0, 1.0};
  a.loops.push_back(brep::Loop{{brep::EdgeUse{e0, false}}});
  s.faces.push_back(a);

  brep::Face b;
  b.surface.kind = brep::SurfaceKind::Plane;
  b.surface.frame.zAxis = {0.0, 0.0, 1.0};  // same normal as `a` -- coplanar/parallel, not a corner
  b.loops.push_back(brep::Loop{{brep::EdgeUse{e0, true}}});
  s.faces.push_back(b);

  brep::Solid out;
  Problem w{};
  CHECK_FALSE(brep::FilletEdge(s, e0, 1.0, &out, &w));
  CHECK(w == Problem::FilletFacesParallel);
}

TEST_CASE("Fillet: a vertex with more than three edges is refused, not guessed at",
          "[fillet][req323]") {
  // REQ-323's precondition assumes exactly one gap opens at each end when the edge is removed -- true
  // at an ordinary 3-edge solid vertex, but not at a higher-valence one. A hand-built fourth face
  // touching the box's own top-back-left vertex (reusing a real edge already there) manufactures that
  // vertex without needing a primitive that produces one.
  const brep::Solid box = Box(20.0, 10.0, 8.0);
  const int ei = EdgeAt(box, {0.0, 5.0, 8.0});
  REQUIRE(ei >= 0);
  const int v0 = box.edges[static_cast<std::size_t>(ei)].v0;

  int otherEdge = -1;
  for (std::size_t i = 0; i < box.edges.size(); ++i) {
    if (static_cast<int>(i) == ei)
      continue;
    if (box.edges[i].v0 == v0 || box.edges[i].v1 == v0) {
      otherEdge = static_cast<int>(i);
      break;
    }
  }
  REQUIRE(otherEdge >= 0);

  brep::Solid corrupt = box;
  brep::Face phantom;
  phantom.surface.kind = brep::SurfaceKind::Plane;
  phantom.surface.frame.zAxis = {0.0, 0.0, 1.0};
  phantom.loops.push_back(brep::Loop{{brep::EdgeUse{otherEdge, false}}});
  corrupt.faces.push_back(phantom);

  brep::Solid out;
  Problem w{};
  CHECK_FALSE(brep::FilletEdge(corrupt, ei, 2.0, &out, &w));
  CHECK(w == Problem::FilletVertexNotSimple);
}

TEST_CASE("Fillet: an edge that ends on a slanted face is cut off by it", "[fillet][req323]") {
  // A wedge's lower side edge runs 20 along X from its square back to its slope, z = 8 - 0.4 (x + 10),
  // so at height z the edge's cut is 20 - 2.5 z long. With q(z) = r - sqrt(r^2 - (r - z)^2) the width
  // of the cut there, the volume taken off is the integral of (20 - 2.5 z) q(z) from 0 to r, which is
  // 20 r^2 (1 - pi/4) - 2.5 r^3 (5/6 - pi/4).
  brep::Solid wedge;
  Problem why{};
  REQUIRE(brep::MakeWedge(World(), 20.0, 10.0, 8.0, &wedge, &why));
  const int low = EdgeAt(wedge, {0.0, 5.0, 0.0});
  REQUIRE(low >= 0);
  const double r = 2.0;
  brep::Solid out;
  REQUIRE(brep::FilletEdge(wedge, low, r, &out, &why));
  RequireBlended(out, 800.0 - (20.0 * r * r * kSquareEdge - 2.5 * r * r * r * (5.0 / 6.0 - kPi / 4.0)));

  // A pyramid's base rim ends on a slanted face at both ends.
  brep::Solid pyramid;
  REQUIRE(brep::MakePyramid(World(), 4, 5.0, 0.0, 6.0, &pyramid, &why));
  const int rim = EdgeAt(pyramid, {2.5, 2.5, 0.0});
  REQUIRE(rim >= 0);
  REQUIRE(brep::FilletEdge(pyramid, rim, 0.3, &out, &why));
  RequireBlended(out, 100.0 - RoundedOff({5, 0, 0}, {0, 5, 0}, {0, 0, -1}, {6, 6, 5}, {6, -6, 5}, {-6, 6, 5}, 0.3));

  // A regular tetrahedron of side 10, and a radius so large that the ends cross on the fillet's own axis.
  const double up = 10.0 * std::sqrt(2.0 / 3.0), foot = 10.0 / std::sqrt(3.0);
  brep::Solid tetra;
  REQUIRE(brep::MakePyramid(World(), 3, foot, 0.0, up, &tetra, &why));
  const ray3d::Vec3 top{0, 0, up}, a{foot, 0, 0}, b{-0.5 * foot, 5, 0}, c{-0.5 * foot, -5, 0};
  const auto side = [&](const ray3d::Vec3& p, const ray3d::Vec3& q) {
    return ray3d::Cross(ray3d::Sub(q, p), ray3d::Sub(top, p));
  };
  const int base = EdgeAt(tetra, ray3d::Scale(ray3d::Add(a, b), 0.5));
  REQUIRE(base >= 0);
  REQUIRE(brep::FilletEdge(tetra, base, 5.0, &out, &why));
  RequireBlended(out, 1000.0 / (6.0 * std::sqrt(2.0)) -
                          RoundedOff(a, b, {0, 0, -1}, side(a, b), side(c, a), side(b, c), 5.0));
}

TEST_CASE("Fillet: a filleted solid is still a solid the next operation accepts",
          "[fillet][req323]") {
  // REQ-323's last acceptance bullet. A fillet that left a shape later operations refused would be
  // worse than one that refused up front.
  const brep::Solid box = Box(20.0, 10.0, 8.0);
  const int ei = EdgeAt(box, {0.0, 5.0, 8.0});
  brep::Solid filleted;
  Problem why{};
  REQUIRE(brep::FilletEdge(box, ei, 2.0, &filleted, &why));

  // The bottom face is still a plane with parallel neighbours, so push/pull still moves it.
  int bottom = -1;
  for (std::size_t i = 0; i < filleted.faces.size(); ++i) {
    const brep::Surface& sf = filleted.faces[i].surface;
    if (sf.kind == brep::SurfaceKind::Plane && sf.frame.zAxis.z < -0.9)
      bottom = static_cast<int>(i);
  }
  REQUIRE(bottom >= 0);
  brep::Solid pushed;
  Problem w{};
  REQUIRE(brep::PushPullFace(filleted, bottom, 1.0, &pushed, &w));
  CHECK(brep::Validate(pushed) == Problem::Ok);
}

TEST_CASE("Fillet: every refusal has its own message, not the generic solid-invalid one",
          "[fillet][req323]") {
  // REQ-323 item 5: "refused by name". `ProblemText` is the one place that name reaches a user, so a
  // `Fillet*` value with no case in that switch would fall through to "The solid is not valid." --
  // true of nothing this function refuses, and actively misleading for e.g. a concave edge or an
  // oversized radius, neither of which touches the solid at all.
  const std::vector<Problem> filletProblems = {
      Problem::FilletRadiusNotPositive,  Problem::FilletEdgeNotLine,
      Problem::FilletFaceNotPlanar,      Problem::FilletFacesParallel,
      Problem::FilletEdgeConcave,        Problem::FilletRadiusTooLarge,
      Problem::FilletEndFaceUnsupported, Problem::FilletVertexNotSimple,
      Problem::FilletCornerPartial,      Problem::FilletCornerNotOrthogonal,
      Problem::FilletResultInvalid,
  };
  for (const Problem p : filletProblems) {
    const std::string text = brep::ProblemText(p);
    CHECK(text != "The solid is not valid.");
    CHECK_FALSE(text.empty());
  }
}

// --- REQ-323 increment 2: edge chains, and the spherical corner patch -----------------------------
//
// The closed forms for a fully rounded box are the acceptance here, and they are worth writing out
// because each term is separately checkable. With `a = L-2r`, `b = W-2r`, `c = H-2r`:
//
//   V = a*b*c                              the inner box
//     + 2r(ab + ac + bc)                   six slabs
//     + pi*r^2 (a + b + c)                 twelve quarter-cylinders
//     + (4/3) pi r^3                       eight octants, which together are one sphere
//
//   A = 2(ab + ac + bc) + 2 pi r (a+b+c) + 4 pi r^2
//
// For 20 x 10 x 8 at r = 2 that is 1120 + 344pi/3 and 368 + 120pi. Derived before the code, as
// increment 1's were - and increment 1 is exactly why: two of ITS acceptance numbers were wrong, and
// only writing them down first made that visible.

TEST_CASE("Fillet: all twelve edges of a box, against the rounded-box closed forms",
          "[fillet][req323]") {
  const brep::Solid box = Box(20.0, 10.0, 8.0);
  std::vector<int> all;
  for (std::size_t i = 0; i < box.edges.size(); ++i)
    all.push_back(static_cast<int>(i));
  REQUIRE(all.size() == 12);

  brep::Solid out;
  Problem why{};
  REQUIRE(brep::FilletEdges(box, all, 2.0, &out, &why));
  REQUIRE(brep::Validate(out) == Problem::Ok);

  const brep::MassProperties mp = brep::ComputeMassProperties(out);
  REQUIRE(mp.valid);
  CHECK(mp.volume == Approx(1120.0 + 344.0 * kPi / 3.0).epsilon(1e-12));
  CHECK(mp.surfaceArea == Approx(368.0 + 120.0 * kPi).epsilon(1e-12));

  // 6 planes + 12 cylinders + 8 octants; 8 corners x 3 tangent points; 12 x 2 tangent lines plus
  // 8 x 3 corner arcs. Euler holds: 24 - 48 + 26 = 2.
  CHECK(out.faces.size() == 26);
  CHECK(out.vertices.size() == 24);
  CHECK(out.edges.size() == 48);
  CHECK(brep::EulerCharacteristic(out) == brep::EulerCharacteristic(box));

  int planes = 0;
  int cylinders = 0;
  int spheres = 0;
  for (const brep::Face& f : out.faces) {
    if (f.surface.kind == brep::SurfaceKind::Plane)
      ++planes;
    else if (f.surface.kind == brep::SurfaceKind::Cylinder)
      ++cylinders;
    else if (f.surface.kind == brep::SurfaceKind::Sphere) {
      ++spheres;
      CHECK(f.surface.radius == Approx(2.0));
      // The octant, and this is the reason increment 2 asks for orthogonal corners: it keeps the
      // patch an ISO-RECTANGLE, so its area is the closed form rather than a numeric integral.
      CHECK(f.uEnd - f.uStart == Approx(kPi * 0.5));
      CHECK(f.vEnd - f.vStart == Approx(kPi * 0.5));
    }
  }
  CHECK(planes == 6);
  CHECK(cylinders == 12);
  CHECK(spheres == 8);
}

TEST_CASE("Fillet: three edges at one corner give one patch and three open ends",
          "[fillet][req323]") {
  const brep::Solid box = Box(20.0, 10.0, 8.0);
  const int e1 = EdgeAt(box, {0.0, 5.0, 8.0});     // along X at y=5, z=8
  const int e2 = EdgeAt(box, {-10.0, 0.0, 8.0});   // along Y at x=-10, z=8
  const int e3 = EdgeAt(box, {-10.0, 5.0, 4.0});   // along Z at x=-10, y=5
  REQUIRE(e1 >= 0);
  REQUIRE(e2 >= 0);
  REQUIRE(e3 >= 0);
  // They all meet at (-10, 5, 8).
  brep::Solid out;
  Problem why{};
  REQUIRE(brep::FilletEdges(box, {e1, e2, e3}, 2.0, &out, &why));
  REQUIRE(brep::Validate(out) == Problem::Ok);

  int spheres = 0;
  for (const brep::Face& f : out.faces)
    if (f.surface.kind == brep::SurfaceKind::Sphere)
      ++spheres;
  CHECK(spheres == 1);
  CHECK(out.faces.size() == 6 + 3 + 1);

  // The corner ball sits at distance r from all three planes, so its centre is (-8, 3, 6) and the
  // patch's three corners are that plus 2 along each outward normal.
  const auto hasVertex = [&](double x, double y, double z) {
    for (const brep::Vertex& v : out.vertices)
      if (std::fabs(v.p.x - x) < 1e-9 && std::fabs(v.p.y - y) < 1e-9 && std::fabs(v.p.z - z) < 1e-9)
        return true;
    return false;
  };
  CHECK(hasVertex(-8.0, 3.0, 8.0));   // on the top face
  CHECK(hasVertex(-8.0, 5.0, 6.0));   // on the y = 5 face
  CHECK(hasVertex(-10.0, 3.0, 6.0));  // on the x = -10 face
}

TEST_CASE("Fillet: two of a corner's three edges are rounded and the third stays sharp", "[fillet][req323]") {
  // The two rounded edges take the cuts they take alone, less what both cuts take at the corner.
  const brep::Solid box = Box(20.0, 10.0, 8.0);
  const int e1 = EdgeAt(box, {0.0, 5.0, 8.0});
  const int e2 = EdgeAt(box, {-10.0, 0.0, 8.0});
  const double r = 2.0;
  brep::Solid out;
  Problem why{};
  REQUIRE(brep::FilletEdges(box, {e1, e2}, r, &out, &why));
  RequireBlended(out, 1600.0 - 30.0 * r * r * kSquareEdge + r * r * r * kSquareCornerShared);
  CHECK(out.faces.size() == 8);

  // The upright edge at that corner now starts r below the top, and is still a sharp edge.
  CHECK(EdgeAt(out, {-10.0, 5.0, 3.0}) >= 0);

  // All the way round the top.
  REQUIRE(brep::FilletEdges(box, RimEdges(box, 8.0), r, &out, &why));
  RequireBlended(out, 1600.0 - 60.0 * r * r * kSquareEdge + 4.0 * r * r * r * kSquareCornerShared);

  // Round the top and the bottom, until the upright edges between them are used up.
  std::vector<int> both = RimEdges(box, 8.0);
  for (const int ei : RimEdges(box, 0.0))
    both.push_back(ei);
  REQUIRE(brep::FilletEdges(box, both, 3.5, &out, &why));
  RequireBlended(out, 1600.0 - 120.0 * 3.5 * 3.5 * kSquareEdge + 8.0 * 3.5 * 3.5 * 3.5 * kSquareCornerShared);
  CHECK_FALSE(brep::FilletEdges(box, both, 4.0, &out, &why));
}

TEST_CASE("Fillet: the rim of a plan with an inside corner is rounded in one piece", "[fillet][req323]") {
  // An L, 10 x 10 with a 6 x 6 notch, 3 high. A cut q wide all round takes 40 q - (5 - 1) q^2 off the
  // plan: each outside corner is counted twice by the straight strips, and the inside one not at all.
  const brep::Solid ell =
      Prism({{0, 0, 0}, {10, 0, 0}, {10, 4, 0}, {4, 4, 0}, {4, 10, 0}, {0, 10, 0}}, 3.0);
  const double r = 1.0;
  brep::Solid out;
  Problem why{};
  REQUIRE(brep::FilletEdges(ell, RimEdges(ell, 3.0), r, &out, &why));
  RequireBlended(out, 192.0 - 40.0 * r * r * kSquareEdge + 4.0 * r * r * r * kSquareCornerShared);

  // At corners that are not square in plan: a right triangle, 3-4-5 times 4. A strip q wide leaves a
  // similar triangle, 24 area for 12 perimeter times 16 and 4, less P q - (P^2 / 4A) q^2.
  const brep::Solid tri = Prism({{0, 0, 0}, {16, 0, 0}, {0, 12, 0}}, 5.0);
  REQUIRE(brep::FilletEdges(tri, RimEdges(tri, 5.0), r, &out, &why));
  RequireBlended(out, 480.0 - 48.0 * r * r * kSquareEdge + 6.0 * r * r * r * kSquareCornerShared);

  // A hexagon, past the radius where every other edge's strip would meet if the edges between did not cut
  // them short. Each corner counts cot(60 degrees) of a square one.
  const brep::Solid hex = RegularPrism(6, 5.0, 8.0);
  const double big = 3.0;
  REQUIRE(brep::FilletEdges(hex, RimEdges(hex, 8.0), big, &out, &why));
  RequireBlended(out, 300.0 * std::sqrt(3.0) - 30.0 * big * big * kSquareEdge +
                          6.0 / std::sqrt(3.0) * big * big * big * kSquareCornerShared);
  CHECK_FALSE(brep::FilletEdges(hex, RimEdges(hex, 8.0), 4.4, &out, &why));
}

TEST_CASE("Fillet: a solid that already has mitred fillets can be filleted again", "[fillet][req323]") {
  const brep::Solid box = Box(20.0, 10.0, 8.0);
  const double r = 2.0;
  brep::Solid first, out;
  Problem why{};
  REQUIRE(brep::FilletEdges(box, {EdgeAt(box, {0.0, 5.0, 8.0}), EdgeAt(box, {-10.0, 0.0, 8.0})}, r, &first, &why));
  REQUIRE(brep::FilletEdge(first, EdgeAt(first, {0.0, -5.0, 0.0}), r, &out, &why));
  RequireBlended(out, 1600.0 - 50.0 * r * r * kSquareEdge + r * r * r * kSquareCornerShared);
}

TEST_CASE("Fillet: a radius that would run into a notch in the face is refused", "[fillet][req323]") {
  // A 20 x 10 block, 8 high, with a slot cut in from the back to 4 from the front.
  const brep::Solid slotted = Prism(
      {{0, 0, 0}, {20, 0, 0}, {20, 10, 0}, {12, 10, 0}, {12, 4, 0}, {8, 4, 0}, {8, 10, 0}, {0, 10, 0}}, 8.0);
  const int front = EdgeAt(slotted, {10.0, 0.0, 8.0});
  REQUIRE(front >= 0);
  brep::Solid out;
  Problem why{};
  CHECK_FALSE(brep::FilletEdge(slotted, front, 5.0, &out, &why));
  CHECK(why == Problem::FilletRadiusTooLarge);
  REQUIRE(brep::FilletEdge(slotted, front, 3.0, &out, &why));
  RequireBlended(out, 8.0 * (200.0 - 24.0) - 20.0 * 9.0 * kSquareEdge);
}

TEST_CASE("Fillet: a radius that just reaches a hole in the face is refused", "[fillet][req323]") {
  for (const double turn : {0.0, kPi / 64.0, 0.3}) {
    INFO("turned " << turn);
    ray3d::Vec3 front[2];
    const brep::Solid holed = BlockWithHole(turn, front);
    const int edge = EdgeAt(holed, ray3d::Scale(ray3d::Add(front[0], front[1]), 0.5));
    REQUIRE(edge >= 0);
    brep::Solid out;
    Problem why{};
    CHECK_FALSE(brep::FilletEdge(holed, edge, 1.0001, &out, &why));
    CHECK(why == Problem::FilletRadiusTooLarge);
    REQUIRE(brep::FilletEdge(holed, edge, 0.9999, &out, &why));
    CHECK(brep::ComputeMassProperties(out).volume ==
          Approx(4.0 * (200.0 - kPi) - 20.0 * 0.9999 * 0.9999 * kSquareEdge).epsilon(1e-9));
  }
}

TEST_CASE("Fillet: an edge between two ends that slant alike keeps its length", "[fillet][req323]") {
  // Each end cuts up to 1.24 r off the edge, but never both on the same line of the fillet.
  const brep::Solid block = LeaningBlock(2.0, 3.0);
  const int low = EdgeAt(block, {1.0, 0.0, 0.0});
  REQUIRE(low >= 0);
  brep::Solid out;
  Problem why{};
  REQUIRE(brep::FilletEdge(block, low, 2.0, &out, &why));
  RequireBlended(out, 200.0 - 2.0 * 4.0 * kSquareEdge);
}

TEST_CASE("Fillet: two rounded edges that miss each other on the third are refused by name", "[fillet][req323]") {
  // At a wedge's toe the base meets the slope at a sharp angle and the side squarely, so fillets along
  // the toe and along the base's side reach the third edge at different places.
  brep::Solid wedge;
  Problem why{};
  REQUIRE(brep::MakeWedge(World(), 20.0, 10.0, 8.0, &wedge, &why));
  const int toe = EdgeAt(wedge, {10.0, 0.0, 0.0});
  const int side = EdgeAt(wedge, {0.0, 5.0, 0.0});
  REQUIRE(toe >= 0);
  REQUIRE(side >= 0);
  brep::Solid out;
  CHECK_FALSE(brep::FilletEdges(wedge, {toe, side}, 1.0, &out, &why));
  CHECK(why == Problem::FilletCornerPartial);
  CHECK(out.faces.empty());
}

TEST_CASE("Fillet: a corner with one face square to the other two is rounded", "[fillet][req323]") {
  // Every edge of a wedge. A solid rounded all over is the solid inset by r and grown back by r, whose
  // volume is V + S r + M r^2 + (4/3) pi r^3 of the inset one, with M half the sum over its edges of
  // length times the turn between the two faces. Insetting a triangle scales it about its incentre.
  brep::Solid wedge;
  Problem why{};
  REQUIRE(brep::MakeWedge(World(), 20.0, 10.0, 8.0, &wedge, &why));
  std::vector<int> all;
  for (std::size_t i = 0; i < wedge.edges.size(); ++i)
    all.push_back(static_cast<int>(i));
  const double r = 1.0;
  brep::Solid out;
  REQUIRE(brep::FilletEdges(wedge, all, r, &out, &why));
  const double perimeter = 28.0 + std::sqrt(464.0);
  const double k = 1.0 - r / (160.0 / perimeter);
  const double area = 80.0 * k * k;
  const double depth = 10.0 - 2.0 * r;
  const double round = perimeter * k;
  RequireBlended(out, area * depth + (2.0 * area + round * depth) * r +
                           (0.5 * kPi * round + kPi * depth) * r * r + 4.0 / 3.0 * kPi * r * r * r);
}

TEST_CASE("Fillet: a corner with no face square to the other two is refused by name", "[fillet][req323]") {
  brep::Solid pyramid;
  Problem why{};
  REQUIRE(brep::MakePyramid(World(), 4, 5.0, 2.0, 6.0, &pyramid, &why));
  const std::vector<int> corner = EdgesAtCorner(pyramid, {5.0, 0.0, 0.0});
  REQUIRE(corner.size() == 3);
  brep::Solid out;
  CHECK_FALSE(brep::FilletEdges(pyramid, corner, 0.3, &out, &why));
  CHECK(why == Problem::FilletCornerNotOrthogonal);
  CHECK(out.faces.empty());
}

// --- REQ-323 item 4 as amended (D-2026-09-08-g, ADR-046 amendment (l)) ----------------------------
//
// The precondition used to be measured ONE EDGE AT A TIME against the ORIGINAL solid, which meant it
// could not see two requested fillets running into each other. `FILLET 6` on the two 20-long top
// edges of a 20 x 10 x 8 box — 10 apart across a 10-wide face, so the two setbacks total 12 — was
// ACCEPTED, and returned a self-intersecting solid reporting volume 1290.97336. `Validate` is
// topological and did not object; the only case it happened to catch was exact equality, where the
// face reaches zero area.
//
// Found by `/code-review high` on the CHAMFER work (TASK-222 Finding 1), which inherited this
// precondition from the fillet verbatim.

TEST_CASE("Fillet: two fillets that would run into each other are refused", "[fillet][req323]") {
  // The top face is only 10 wide and each fillet sets back `r` into it, so the two cut lines cross
  // for any r > 5 and touch at exactly 5.
  const brep::Solid box = Box(20.0, 10.0, 8.0);
  const int back = EdgeAt(box, {0.0, 5.0, 8.0});
  const int front = EdgeAt(box, {0.0, -5.0, 8.0});
  REQUIRE(back >= 0);
  REQUIRE(front >= 0);

  for (const double r : {5.0, 6.0, 7.5}) {
    brep::Solid out;
    Problem why{};
    CHECK_FALSE(brep::FilletEdges(box, {back, front}, r, &out, &why));
    // Its OWN name, not `FilletRadiusTooLarge`: nothing is wrong with either edge on its own, and a
    // user told "the far side of an adjacent face" would look for the wrong thing.
    CHECK(why == Problem::FilletRadiusOverlapsAnother);
    CHECK(out.faces.empty());
    // Each edge alone at that radius is still perfectly fine, which is what makes the pairwise
    // check the thing that was missing rather than the per-edge one being wrong.
    brep::Solid alone;
    Problem w{};
    CHECK(brep::FilletEdge(box, back, r, &alone, &w));
  }

  // And the largest radius that DOES fit still lands on the closed form, so the new check has not
  // quietly shrunk the envelope: two prisms of `L r^2 (1 - pi/4)` come off.
  brep::Solid ok;
  Problem why{};
  REQUIRE(brep::FilletEdges(box, {back, front}, 4.9, &ok, &why));
  CHECK(brep::Validate(ok) == Problem::Ok);
  const brep::MassProperties mp = brep::ComputeMassProperties(ok);
  REQUIRE(mp.valid);
  CHECK(mp.volume == Approx(1600.0 - 2.0 * 20.0 * 4.9 * 4.9 * (1.0 - kPi / 4.0)).epsilon(1e-12));
}

TEST_CASE("Fillet: an edge too short for the corners at both its ends is refused",
          "[fillet][req323]") {
  // A vertical edge is 8 long, and a corner fillet runs `r` along it before the fillet even begins.
  // At r = 5 the two corners want 10 of the 8 available. The five edges here are that vertical plus
  // both complete corners, so nothing else refuses first.
  const brep::Solid box = Box(20.0, 10.0, 8.0);
  const std::vector<int> five = {
      EdgeAt(box, {-10.0, 5.0, 4.0}),  // the vertical
      EdgeAt(box, {0.0, 5.0, 8.0}),   EdgeAt(box, {-10.0, 0.0, 8.0}),  // its top corner
      EdgeAt(box, {0.0, 5.0, 0.0}),   EdgeAt(box, {-10.0, 0.0, 0.0}),  // its bottom corner
  };
  for (const int e : five)
    REQUIRE(e >= 0);

  brep::Solid out;
  Problem why{};
  CHECK_FALSE(brep::FilletEdges(box, five, 5.0, &out, &why));
  CHECK(why == Problem::FilletEdgeTooShortForItsCorners);
  CHECK(out.faces.empty());

  // 3 fits: the two corners want 6 of the 8.
  brep::Solid ok;
  Problem w{};
  REQUIRE(brep::FilletEdges(box, five, 3.0, &ok, &w));
  CHECK(brep::Validate(ok) == Problem::Ok);
}

TEST_CASE("Fillet: all twelve edges have a real upper bound now", "[fillet][req323]") {
  // The box is 8 in its shortest dimension, so the four edges along it are 8 long and a corner at
  // each end takes `r`. `r = 4` is the exact limit and is refused; `r = 2` — the case the
  // rounded-box acceptance uses — is unaffected, which is the point of running this beside it.
  const brep::Solid box = Box(20.0, 10.0, 8.0);
  std::vector<int> all;
  for (std::size_t i = 0; i < box.edges.size(); ++i)
    all.push_back(static_cast<int>(i));

  for (const double r : {4.0, 5.0}) {
    brep::Solid out;
    Problem why{};
    CHECK_FALSE(brep::FilletEdges(box, all, r, &out, &why));
    CHECK(why == Problem::FilletEdgeTooShortForItsCorners);
    CHECK(out.faces.empty());
  }

  brep::Solid ok;
  Problem w{};
  REQUIRE(brep::FilletEdges(box, all, 3.9, &ok, &w));
  CHECK(brep::Validate(ok) == Problem::Ok);
}

TEST_CASE("Fillet: the two new refusals have their own messages", "[fillet][req323]") {
  for (const Problem p :
       {Problem::FilletRadiusOverlapsAnother, Problem::FilletEdgeTooShortForItsCorners}) {
    const std::string text = brep::ProblemText(p);
    CHECK(text != "The solid is not valid.");
    CHECK(text != std::string(brep::ProblemText(Problem::FilletRadiusTooLarge)));
  }
}

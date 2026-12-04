#include "BrepTestFixtures.hpp"

// ---------------------------------------------------------------------------
// Feature operations — Slice (REQ-314 / ADR-046 increment 3, GitHub issue #147).
// ---------------------------------------------------------------------------

TEST_CASE("Slice of a box in half gives two boxes whose volumes sum to the original", "[brep][req314]") {
  Problem why = Problem::Ok;
  Solid box;
  REQUIRE(brep::MakeBox(At(50, 50, 0), 20, 12, 8, &box, &why));
  const double v0 = brep::ComputeMassProperties(box).volume;

  Solid top, bot;
  // A horizontal plane at z = 3 (the box rises from z = 0 to z = 8).
  REQUIRE(brep::Slice(box, Vec3{50, 50, 3}, Vec3{0, 0, 1}, brep::SliceKeep::Both, &top, &bot, &why));
  REQUIRE(brep::Validate(top) == Problem::Ok);
  REQUIRE(brep::Validate(bot) == Problem::Ok);
  const brep::MassProperties mt = brep::ComputeMassProperties(top);
  const brep::MassProperties mb = brep::ComputeMassProperties(bot);
  REQUIRE(mt.valid);
  REQUIRE(mb.valid);
  REQUIRE(mt.volume + mb.volume == Approx(v0).epsilon(1e-9));
  REQUIRE(mt.volume == Approx(20.0 * 12.0 * 5.0).epsilon(1e-9));  // z 3..8
  REQUIRE(mb.volume == Approx(20.0 * 12.0 * 3.0).epsilon(1e-9));  // z 0..3
}

TEST_CASE("Slice of a box by an oblique plane keeps both wedges", "[brep][req314]") {
  Problem why = Problem::Ok;
  Solid box;
  REQUIRE(brep::MakeBox(World(), 10, 10, 10, &box, &why));
  const double v0 = brep::ComputeMassProperties(box).volume;

  Solid a, b;
  // MakeBox centres the box in X/Y and rises from z=0, so its centre is (0,0,5).
  REQUIRE(brep::Slice(box, Vec3{0, 0, 5}, ray3d::Normalize(Vec3{1, 0, 1}), brep::SliceKeep::Both, &a, &b, &why));
  REQUIRE(brep::Validate(a) == Problem::Ok);
  REQUIRE(brep::Validate(b) == Problem::Ok);
  const double va = brep::ComputeMassProperties(a).volume;
  const double vb = brep::ComputeMassProperties(b).volume;
  REQUIRE(va + vb == Approx(v0).epsilon(1e-9));
  REQUIRE(va == Approx(v0 / 2.0).epsilon(1e-9));  // a plane through the centre halves it

  brep::Tessellation t;
  REQUIRE(brep::Tessellate(a, 0.01, &t, &why));
  RequireWindingMatchesNormals(t);
  REQUIRE(TessellatedVolume(t) == Approx(va).epsilon(1e-9));
}

TEST_CASE("Slice keeps only the requested side", "[brep][req314]") {
  Problem why = Problem::Ok;
  Solid box;
  REQUIRE(brep::MakeBox(World(), 6, 6, 6, &box, &why));

  Solid above;
  Solid untouched;
  brep::Problem w2 = brep::Problem::Ok;
  REQUIRE(brep::Slice(box, Vec3{0, 0, 2}, Vec3{0, 0, 1}, brep::SliceKeep::Above, &above, &untouched, &why));
  REQUIRE(brep::Validate(above) == Problem::Ok);
  REQUIRE(brep::ComputeMassProperties(above).volume == Approx(6.0 * 6.0 * 4.0).epsilon(1e-9));
  // The `below` output was not requested, so it stays empty.
  REQUIRE(untouched.faces.empty());
  (void)w2;
}

TEST_CASE("Slice of an extruded L is valid and conserves volume", "[brep][req314]") {
  Problem why = Problem::Ok;
  // An L, extruded 4.
  const brep::Profile pr = /* reuse PolyProfile from the extrude section */ [] {
    brep::Profile p;
    p.plane = World();
    for (const ucs::Point2D& q : {ucs::Point2D{0, 0}, {3, 0}, {3, 1}, {1, 1}, {1, 3}, {0, 3}})
      p.vertices.push_back(ucs::PlaneToWorld(World(), q));
    p.edges.assign(6, brep::ProfileEdge{});
    return p;
  }();
  Solid solid;
  REQUIRE(brep::Extrude(pr, 4.0, &solid, &why));
  const double v0 = brep::ComputeMassProperties(solid).volume;

  Solid a, b;
  REQUIRE(brep::Slice(solid, Vec3{0, 0, 1.5}, Vec3{0, 0, 1}, brep::SliceKeep::Both, &a, &b, &why));
  REQUIRE(brep::Validate(a) == Problem::Ok);
  REQUIRE(brep::Validate(b) == Problem::Ok);
  REQUIRE(brep::ComputeMassProperties(a).volume + brep::ComputeMassProperties(b).volume ==
          Approx(v0).epsilon(1e-9));
}

TEST_CASE("Slice refuses what it cannot do, by name", "[brep][req314]") {
  Problem why = Problem::Ok;
  Solid box;
  REQUIRE(brep::MakeBox(World(), 8, 8, 8, &box, &why));
  Solid a, b;

  SECTION("a plane that misses the solid") {
    REQUIRE_FALSE(brep::Slice(box, Vec3{0, 0, 20}, Vec3{0, 0, 1}, brep::SliceKeep::Both, &a, &b, &why));
    REQUIRE(why == Problem::SlicePlaneMissesSolid);
  }
  SECTION("a degenerate plane normal") {
    REQUIRE_FALSE(brep::Slice(box, Vec3{0, 0, 4}, Vec3{0, 0, 0}, brep::SliceKeep::Both, &a, &b, &why));
    REQUIRE(why == Problem::SliceDegeneratePlane);
  }
  SECTION("an OBLIQUE cut that would clip a cap is reported, not sliced") {
    Solid cyl;
    REQUIRE(brep::MakeCylinder(World(), 4, 10, &cyl, &why));
    // Steep tilt near the top: the ellipse would run off the end of the cylinder.
    REQUIRE_FALSE(brep::Slice(cyl, Vec3{0, 0, 9.5}, ray3d::Normalize(Vec3{3, 0, 1}),
                              brep::SliceKeep::Both, &a, &b, &why));
    REQUIRE(why == Problem::SliceCutCrossesCurvedEnd);
  }
  SECTION("a sphere cuts into two caps (#520)") {
    Solid sph;
    REQUIRE(brep::MakeSphere(World(), 5, &sph, &why));
    REQUIRE(brep::Slice(sph, Vec3{0, 0, 0}, Vec3{0, 0, 1}, brep::SliceKeep::Both, &a, &b, &why));
    const double half = 2.0 / 3.0 * kPi * 125.0;
    REQUIRE(brep::ComputeMassProperties(a).volume == Approx(half).epsilon(1e-9));
    REQUIRE(brep::ComputeMassProperties(b).volume == Approx(half).epsilon(1e-9));
  }
}

TEST_CASE("Curved B2b-1: an oblique plane slices a cylinder into two elliptical-ended pieces",
          "[brep][req314]") {
  Problem why = Problem::Ok;
  Solid cyl;
  REQUIRE(brep::MakeCylinder(World(), 4, 10, &cyl, &why));  // r 4, z 0..10 about +Z
  Solid up;
  Solid dn;
  // Plane through z=4 on the axis, tilted so cos(theta) = 2/sqrt(5) from the axis.
  REQUIRE(brep::Slice(cyl, Vec3{0, 0, 4}, ray3d::Normalize(Vec3{1, 0, 2}), brep::SliceKeep::Both, &up,
                      &dn, &why));
  REQUIRE(brep::Validate(up) == Problem::Ok);
  REQUIRE(brep::Validate(dn) == Problem::Ok);
  REQUIRE_FALSE(brep::SelfIntersects(up));
  REQUIRE_FALSE(brep::SelfIntersects(dn));

  const auto mUp = brep::ComputeMassProperties(up);
  const auto mDn = brep::ComputeMassProperties(dn);
  REQUIRE(mUp.valid);
  REQUIRE(mDn.valid);
  // A cylinder cut by an oblique plane at mean axis height z-bar has volume pi r^2 z-bar.
  REQUIRE(mDn.volume == Approx(kPi * 16.0 * 4.0).epsilon(1e-9));
  REQUIRE(mUp.volume == Approx(kPi * 16.0 * 6.0).epsilon(1e-9));
  REQUIRE(mUp.volume + mDn.volume == Approx(kPi * 16.0 * 10.0).epsilon(1e-9));

  // After the cut the pieces' lateral areas still sum to the whole cylinder's (2 pi r h), the two
  // original circular caps are unchanged, and each piece gains one elliptical cap of area pi a b
  // (b = r, a = r / cos theta).
  const double a = 4.0 / (2.0 / std::sqrt(5.0));
  const double wholeCyl = 2.0 * kPi * 16.0 + 2.0 * kPi * 4.0 * 10.0;  // 2 circular caps + lateral
  REQUIRE(mUp.surfaceArea + mDn.surfaceArea ==
          Approx(wholeCyl + 2.0 * kPi * a * 4.0).epsilon(1e-6));

  brep::Tessellation t;
  REQUIRE(brep::Tessellate(dn, 0.02, &t, &why));
  RequireWindingMatchesNormals(t);
  REQUIRE(TessellatedVolume(t) == Approx(kPi * 16.0 * 4.0).epsilon(0.01));  // chorded ellipse + slant

  // A document JSON payload round-trip preserves the ellipse edge.
  Solid reopened = dn;  // Translate is the cheap in-kernel proxy for the store path
  reopened = brep::Translate(reopened, Vec3{0, 0, 0});
  bool sawEllipse = false;
  for (const auto& e : reopened.edges)
    if (e.kind == brep::CurveKind::Ellipse) {
      sawEllipse = true;
      REQUIRE(e.radius > e.radius2);  // semi-major > semi-minor
      REQUIRE(e.radius2 == Approx(4.0).epsilon(1e-9));
    }
  REQUIRE(sawEllipse);
}

TEST_CASE("Curved B2b-2 tail: an oblique plane slices a cone into two elliptical-ended pieces",
          "[brep][req314]") {
  Problem why = Problem::Ok;
  Solid cone;
  REQUIRE(brep::MakeCone(World(), 6, 2, 8, &cone, &why));  // base r6 at z0, top r2 at z8

  const Vec3 planePoint{0, 0, 4};
  const Vec3 pn = ray3d::Normalize(Vec3{0.3, 0.0, 1.0});
  const double nx = pn.x, ny = pn.y, nz = pn.z;
  const double C = ray3d::Dot(pn, planePoint);
  const double k = (2.0 - 6.0) / 8.0;

  // Independent reference (no reuse of the ellipse-derivation code under test): at each height z the
  // cone's cross-section is a disk of radius rho(z), cut by the line nx*x+ny*y = C - nz*z, a standard
  // circular-segment area in closed form. Integrate that over z numerically (fine but 1-D, cheap).
  auto segmentAreaBelow = [&](double rho, double dist) {
    // Area of {x^2+y^2<=rho^2, x<=dist} in a frame where the cut line is x = dist.
    if (dist >= rho) return kPi * rho * rho;
    if (dist <= -rho) return 0.0;
    return dist * std::sqrt(rho * rho - dist * dist) + rho * rho * std::asin(dist / rho) +
           rho * rho * kPi * 0.5;
  };
  double vBelowRef = 0.0;
  const int nZ = 200000;
  for (int i = 0; i < nZ; ++i) {
    const double z = 8.0 * (i + 0.5) / nZ;
    const double rho = 6.0 + k * z;
    const double amp = std::sqrt(nx * nx + ny * ny);
    const double dist = (C - nz * z) / amp;  // signed distance (in the rotated frame) of the cut line
    vBelowRef += segmentAreaBelow(rho, dist) * (8.0 / nZ);
  }
  const double coneVol = kPi * 8.0 / 3.0 * (36.0 + 12.0 + 4.0);  // r0=6,r1=2,h=8
  const double vAboveRef = coneVol - vBelowRef;

  Solid up;
  Solid dn;
  REQUIRE(brep::Slice(cone, planePoint, pn, brep::SliceKeep::Both, &up, &dn, &why));
  REQUIRE(brep::Validate(up) == Problem::Ok);
  REQUIRE(brep::Validate(dn) == Problem::Ok);
  REQUIRE_FALSE(brep::SelfIntersects(up));
  REQUIRE_FALSE(brep::SelfIntersects(dn));
  REQUIRE(up.recipe.kind == brep::PrimitiveKind::None);  // no longer a plain cone recipe

  const auto mUp = brep::ComputeMassProperties(up);
  const auto mDn = brep::ComputeMassProperties(dn);
  REQUIRE(mUp.valid);
  REQUIRE(mDn.valid);
  REQUIRE(mDn.volume == Approx(vBelowRef).epsilon(1e-4));
  REQUIRE(mUp.volume == Approx(vAboveRef).epsilon(1e-4));
  REQUIRE(mUp.volume + mDn.volume == Approx(coneVol).epsilon(1e-9));

  brep::Tessellation t;
  REQUIRE(brep::Tessellate(dn, 0.02, &t, &why));
  RequireWindingMatchesNormals(t);
  REQUIRE(TessellatedVolume(t) == Approx(vBelowRef).epsilon(0.01));

  // document JSON payload round trip preserves the ellipse edge (Translate is the cheap in-kernel proxy).
  Solid reopened = brep::Translate(dn, Vec3{0, 0, 0});
  bool sawEllipse = false;
  for (const auto& e : reopened.edges)
    if (e.kind == brep::CurveKind::Ellipse)
      sawEllipse = true;
  REQUIRE(sawEllipse);
  REQUIRE(brep::Validate(reopened) == Problem::Ok);

  SECTION("surviving Translate at a survey-magnitude offset") {
    const Solid moved = brep::Translate(dn, Vec3{1.9e6, 6.4e6, 1200.0});
    REQUIRE(brep::Validate(moved) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(moved).volume == Approx(vBelowRef).epsilon(1e-4));
  }

  SECTION("a cut that would clip a cap is refused by name") {
    Solid up2, dn2;
    REQUIRE_FALSE(brep::Slice(cone, Vec3{0, 0, 0.5}, pn, brep::SliceKeep::Both, &up2, &dn2, &why));
    REQUIRE(why == Problem::SliceCutCrossesCurvedEnd);
  }

  SECTION("a steeper cut past the half-angle, tangent to the top cap, is still refused (two merged notches)") {
    // Cone half-angle here is atan(|k|) = atan(0.5); a plane tilted past that off the axis leaves the
    // ellipse regime. This particular plane's hump peaks exactly at the top rim, giving 4 level
    // crossings (not the 2 a single same-rim notch needs) - still refused, not the case TASK-204
    // slice (b) built.
    Solid up2, dn2;
    const Vec3 steep = ray3d::Normalize(Vec3{2.0, 0.0, 1.0});  // well past atan(0.5) from the axis
    REQUIRE_FALSE(brep::Slice(cone, planePoint, steep, brep::SliceKeep::Both, &up2, &dn2, &why));
    REQUIRE(why == Problem::SliceCutTooSteepForCone);
  }
}

TEST_CASE("Curved B2b-2 tail: a steep cone slice with a single same-rim notch (parabola regime)",
          "[brep][req314]") {
  Problem why = Problem::Ok;
  Solid cone;
  REQUIRE(brep::MakeCone(World(), 6, 2, 8, &cone, &why));  // base r6 at z0, top r2 at z8, k=-0.5

  const Vec3 planePoint{0, 0, 2.5};
  const Vec3 pn = ray3d::Normalize(Vec3{0.8, 0.0, 0.4});  // parabola-tangent direction (nz=|k|*amp)
  const double nx = pn.x, ny = pn.y, nz = pn.z;
  const double C = ray3d::Dot(pn, planePoint);
  const double k = (2.0 - 6.0) / 8.0;

  // Independent reference (no reuse of any code under test): at each height z the cone's
  // cross-section is a disk of radius rho(z), cut by the line nx*x+ny*y = C - nz*z - a standard
  // circular-segment area in closed form, same method as the ellipse-regime test above (this
  // reasoning holds regardless of regime: at any FIXED height, a plane always cuts a circle in one
  // simple chord). Integrate over z numerically.
  auto segmentAreaBelow = [&](double rho, double dist) {
    if (dist >= rho) return kPi * rho * rho;
    if (dist <= -rho) return 0.0;
    return dist * std::sqrt(rho * rho - dist * dist) + rho * rho * std::asin(dist / rho) +
           rho * rho * kPi * 0.5;
  };
  const double amp = std::sqrt(nx * nx + ny * ny);
  double vBelowRef = 0.0;
  const int nZ = 400000;
  for (int i = 0; i < nZ; ++i) {
    const double z = 8.0 * (i + 0.5) / nZ;
    const double rho = 6.0 + k * z;
    const double dist = (C - nz * z) / amp;
    vBelowRef += segmentAreaBelow(rho, dist) * (8.0 / nZ);
  }
  const double coneVol = kPi * 8.0 / 3.0 * (36.0 + 12.0 + 4.0);
  const double vAboveRef = coneVol - vBelowRef;

  Solid up;
  Solid dn;
  REQUIRE(brep::Slice(cone, planePoint, pn, brep::SliceKeep::Both, &up, &dn, &why));
  REQUIRE(brep::Validate(up) == Problem::Ok);
  REQUIRE(brep::Validate(dn) == Problem::Ok);
  REQUIRE_FALSE(brep::SelfIntersects(up));
  REQUIRE_FALSE(brep::SelfIntersects(dn));

  const auto mUp = brep::ComputeMassProperties(up);
  const auto mDn = brep::ComputeMassProperties(dn);
  REQUIRE(mUp.valid);
  REQUIRE(mDn.valid);
  // Unlike the closed-form ellipse regime, this cut is a marched Intersection curve (ADR-045 (b)),
  // so exact equality isn't achievable - same 1e-4 tolerance as the reference-volume checks below.
  REQUIRE(mUp.volume + mDn.volume == Approx(coneVol).epsilon(1e-4));
  // "above" is the +pn side, matching every other Slice recogniser's convention.
  REQUIRE(mDn.volume == Approx(vBelowRef).epsilon(1e-4));
  REQUIRE(mUp.volume == Approx(vAboveRef).epsilon(1e-4));

  brep::Tessellation t;
  REQUIRE(brep::Tessellate(dn, 0.02, &t, &why));
  RequireWindingMatchesNormals(t);
  REQUIRE(TessellatedVolume(t) == Approx(vBelowRef).epsilon(0.01));

  SECTION("surviving Translate at a survey-magnitude offset") {
    const Solid moved = brep::Translate(dn, Vec3{1.9e6, 6.4e6, 1200.0});
    REQUIRE(brep::Validate(moved) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(moved).volume == Approx(vBelowRef).epsilon(1e-4));
  }
}

TEST_CASE("Curved B2b-1: a tilted cylinder INTERSECT a box is an oblique elliptical-ended plug",
          "[brep][req314]") {
  Problem why = Problem::Ok;
  Solid box;
  REQUIRE(brep::MakeBox(World(), 20, 20, 10, &box, &why));  // z 0..10, x,y[-10,10]
  ucs::Ucs axis;
  const Vec3 dir = ray3d::Normalize(Vec3{0.3, 0.0, 1.0});
  REQUIRE(ucs::FromNormal(Vec3{-3, 0, -10}, dir, &axis));
  Solid cyl;
  REQUIRE(brep::MakeCylinder(axis, 2, 30, &cyl, &why));  // long enough to cross both faces

  std::vector<Solid> r;
  REQUIRE(brep::BooleanIntersect(box, cyl, &r, &why));
  REQUIRE(r.size() == 1);
  REQUIRE(brep::Validate(r[0]) == Problem::Ok);
  REQUIRE_FALSE(brep::SelfIntersects(r[0]));
  // Volume = pi r^2 * (axial gap) = pi * 4 * (10 / dir.z).
  REQUIRE(brep::ComputeMassProperties(r[0]).volume ==
          Approx(kPi * 4.0 * (10.0 / dir.z)).epsilon(1e-9));
  brep::Tessellation t;
  REQUIRE(brep::Tessellate(r[0], 0.05, &t, &why));
  RequireWindingMatchesNormals(t);

  // SUBTRACT drills a slanted elliptical-mouthed hole through the box.
  r.clear();
  REQUIRE(brep::BooleanSubtract(box, cyl, &r, &why));
  REQUIRE(r.size() == 1);
  REQUIRE(brep::Validate(r[0]) == Problem::Ok);
  REQUIRE_FALSE(brep::SelfIntersects(r[0]));
  REQUIRE(brep::ComputeMassProperties(r[0]).volume ==
          Approx(4000.0 - kPi * 4.0 * (10.0 / dir.z)).epsilon(1e-9));
  brep::Tessellation ts;
  REQUIRE(brep::Tessellate(r[0], 0.05, &ts, &why));
  RequireWindingMatchesNormals(ts);

  // UNION adds the two slanted stubs that stick out past each face (an elliptical-mouthed boss).
  r.clear();
  REQUIRE(brep::BooleanUnion(box, cyl, &r, &why));
  REQUIRE(r.size() == 1);
  REQUIRE(brep::Validate(r[0]) == Problem::Ok);
  REQUIRE_FALSE(brep::SelfIntersects(r[0]));
  REQUIRE(brep::ComputeMassProperties(r[0]).volume ==
          Approx(4000.0 + kPi * 4.0 * (30.0 - 10.0 / dir.z)).epsilon(1e-9));
  brep::Tessellation tu;
  REQUIRE(brep::Tessellate(r[0], 0.05, &tu, &why));
  RequireWindingMatchesNormals(tu);
}

TEST_CASE("Slice of a cylinder or cone perpendicular to its axis cuts it to length", "[brep][req314]") {
  Problem why = Problem::Ok;

  SECTION("cylinder -> two cylinders") {
    Solid cyl;
    REQUIRE(brep::MakeCylinder(World(), 4, 10, &cyl, &why));  // z 0..10 about +Z
    Solid top, bot;
    REQUIRE(brep::Slice(cyl, Vec3{0, 0, 6}, Vec3{0, 0, 1}, brep::SliceKeep::Both, &top, &bot, &why));
    REQUIRE(brep::Validate(top) == Problem::Ok);
    REQUIRE(brep::Validate(bot) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(top).volume == Approx(kPi * 16.0 * 4.0).epsilon(1e-9));  // z 6..10
    REQUIRE(brep::ComputeMassProperties(bot).volume == Approx(kPi * 16.0 * 6.0).epsilon(1e-9));  // z 0..6
    REQUIRE(top.recipe.kind == brep::PrimitiveKind::Cylinder);
  }

  SECTION("truncated cone -> two frustums, radius interpolated at the cut") {
    Solid cone;
    REQUIRE(brep::MakeCone(World(), 6, 2, 8, &cone, &why));  // base r6 at z0, top r2 at z8
    Solid top, bot;
    REQUIRE(brep::Slice(cone, Vec3{0, 0, 2}, Vec3{0, 0, 1}, brep::SliceKeep::Both, &top, &bot, &why));
    REQUIRE(brep::Validate(top) == Problem::Ok);
    REQUIRE(brep::Validate(bot) == Problem::Ok);
    // r at z=2 is 6 + (2-6)*2/8 = 5.  Bottom frustum r6..r5 over h2; top frustum r5..r2 over h6.
    const double vBot = kPi * 2.0 / 3.0 * (36.0 + 30.0 + 25.0);
    const double vTop = kPi * 6.0 / 3.0 * (25.0 + 10.0 + 4.0);
    REQUIRE(brep::ComputeMassProperties(bot).volume == Approx(vBot).epsilon(1e-9));
    REQUIRE(brep::ComputeMassProperties(top).volume == Approx(vTop).epsilon(1e-9));
  }

  SECTION("keep only one side") {
    Solid cyl;
    Solid above, below;
    REQUIRE(brep::MakeCylinder(At(0, 0, 0), 3, 12, &cyl, &why));
    REQUIRE(brep::Slice(cyl, Vec3{0, 0, 5}, Vec3{0, 0, 1}, brep::SliceKeep::Below, &above, &below, &why));
    REQUIRE(brep::ComputeMassProperties(below).volume == Approx(kPi * 9.0 * 5.0).epsilon(1e-9));  // z 0..5
    REQUIRE(above.faces.empty());
  }

  SECTION("a plane that misses the cylinder's height is reported") {
    Solid cyl;
    Solid a, b;
    REQUIRE(brep::MakeCylinder(World(), 4, 10, &cyl, &why));
    REQUIRE_FALSE(brep::Slice(cyl, Vec3{0, 0, 20}, Vec3{0, 0, 1}, brep::SliceKeep::Both, &a, &b, &why));
    REQUIRE(why == Problem::SlicePlaneMissesSolid);
  }
}

// ---------------------------------------------------------------------------
// GitHub issue #515 (D-2026-09-16-c): a cylinder or cone cuts the same way however it was made.
// Slice and SectionLoop recognise curved solids by their recipe; Extrude, Revolve and Loft now
// describe a result that IS a cylinder or cone, and a two-circle coaxial Loft is BUILT as one.
// ---------------------------------------------------------------------------

namespace {

/// Slice both solids at the same plane and require the same outcome: both refuse with the same
/// reason, or both succeed with pieces of the same volume.
void RequireSameSlice(const Solid& made, const Solid& primitive, const Vec3& p, const Vec3& n) {
  Solid ma, mb, pa, pb;
  Problem mw = Problem::Ok, pw = Problem::Ok;
  const bool mok = brep::Slice(made, p, n, brep::SliceKeep::Both, &ma, &mb, &mw);
  const bool pok = brep::Slice(primitive, p, n, brep::SliceKeep::Both, &pa, &pb, &pw);
  INFO("plane point (" << p.x << "," << p.y << "," << p.z << ") normal (" << n.x << "," << n.y << "," << n.z << ")");
  REQUIRE(mok == pok);
  if (!mok) {
    REQUIRE(mw == pw);
    return;
  }
  REQUIRE(brep::ComputeMassProperties(ma).volume == Approx(brep::ComputeMassProperties(pa).volume).epsilon(1e-9));
  REQUIRE(brep::ComputeMassProperties(mb).volume == Approx(brep::ComputeMassProperties(pb).volume).epsilon(1e-9));
}

/// The planes the primitive recognisers handle for a solid standing on z = 0 up to \p h: across
/// the axis (a circle), tilted between the caps (an ellipse), and one they refuse (along the axis).
void RequireSameCutsAsPrimitive(const Solid& made, const Solid& primitive, double h) {
  RequireSameSlice(made, primitive, Vec3{0, 0, 0.4 * h}, Vec3{0, 0, 1});
  RequireSameSlice(made, primitive, Vec3{0, 0, 0.5 * h}, Vec3{0.05, 0.0, 1.0});
  RequireSameSlice(made, primitive, Vec3{0, 0, 0.5 * h}, Vec3{1, 0, 0});

  ucs::Ucs pm, pp;
  brep::Path lm, lp;
  Problem wm = Problem::Ok, wp = Problem::Ok;
  REQUIRE(brep::SectionLoop(made, Vec3{0, 0, 0.4 * h}, Vec3{0, 0, 1}, &pm, &lm, &wm));
  REQUIRE(brep::SectionLoop(primitive, Vec3{0, 0, 0.4 * h}, Vec3{0, 0, 1}, &pp, &lp, &wp));
  REQUIRE(lm.segs.size() == lp.segs.size());
  REQUIRE(std::hypot(lm.start.x, lm.start.y) == Approx(std::hypot(lp.start.x, lp.start.y)).epsilon(1e-12));
}

brep::Profile XzProfile(const std::vector<ucs::Point2D>& pts) {
  ucs::Ucs xz;
  REQUIRE(ucs::FromNormal(Vec3{0, 0, 0}, Vec3{0, 1, 0}, &xz));
  return PolyProfile(xz, pts);
}

}  // namespace

TEST_CASE("An extruded circle is described as the cylinder it is, and cuts like one", "[brep][issue515]") {
  Problem why = Problem::Ok;
  const double r = 30.0, h = 50.0;
  Solid prim;
  REQUIRE(brep::MakeCylinder(World(), r, h, &prim, &why));

  SECTION("extruded up from its base") {
    Solid ext;
    REQUIRE(brep::Extrude(CircleProfile(World(), r), h, &ext, &why));
    REQUIRE(ext.recipe.kind == brep::PrimitiveKind::Cylinder);
    REQUIRE(ext.recipe.radius == Approx(r));
    REQUIRE(ext.recipe.height == Approx(h));
    REQUIRE(ext.recipe.frame.origin.z == Approx(0.0).margin(1e-12));
    REQUIRE(ext.recipe.frame.zAxis.z == Approx(1.0));
    RequireSameCutsAsPrimitive(ext, prim, h);
  }

  SECTION("extruded DOWN from its top: the base is where the solid starts, not where the profile was") {
    Solid ext;
    REQUIRE(brep::Extrude(CircleProfile(PlaneAlong(World(), h), r), -h, &ext, &why));
    REQUIRE(ext.recipe.kind == brep::PrimitiveKind::Cylinder);
    const brep::Recipe& rc = ext.recipe;
    // Either orientation describes the same solid; what matters is that it spans z 0..h.
    const double z0 = rc.frame.origin.z, z1 = rc.frame.origin.z + rc.frame.zAxis.z * rc.height;
    REQUIRE(std::min(z0, z1) == Approx(0.0).margin(1e-9));
    REQUIRE(std::max(z0, z1) == Approx(h));
    RequireSameCutsAsPrimitive(ext, prim, h);
  }

  SECTION("its topology is untouched: the recipe is description, not geometry") {
    Solid ext;
    REQUIRE(brep::Extrude(CircleProfile(World(), r), h, &ext, &why));
    REQUIRE(ext.faces.size() == prim.faces.size());
    REQUIRE(brep::ComputeMassProperties(ext).volume == Approx(kPi * r * r * h).epsilon(1e-12));
  }

  SECTION("a rectangle extrudes with no recipe, as before") {
    Solid ext;
    REQUIRE(brep::Extrude(PolyProfile(World(), {{0, 0}, {4, 0}, {4, 3}, {0, 3}}), 5.0, &ext, &why));
    REQUIRE(ext.recipe.kind == brep::PrimitiveKind::None);
  }

  SECTION("a closed loop of arcs that is NOT one circle keeps no recipe") {
    // Two half-turn arcs about DIFFERENT centres: a stadium-less lens that only resembles a circle.
    // Extrude itself refuses this one, so nothing is described either way — asserted, so the case
    // cannot silently check nothing.
    brep::Profile lens = CircleProfile(World(), r);
    lens.edges[1].centre = Vec3{0.0, 0.5, 0.0};
    Solid ext;
    REQUIRE_FALSE(brep::Extrude(lens, h, &ext, &why));
    REQUIRE(ext.faces.empty());
  }

  SECTION("a stadium — two half-circles joined by straight sides — builds, and keeps no recipe") {
    brep::Profile stadium;
    stadium.plane = World();
    stadium.vertices = {Vec3{-5, -3, 0}, Vec3{5, -3, 0}, Vec3{5, 3, 0}, Vec3{-5, 3, 0}};
    brep::ProfileEdge line;
    brep::ProfileEdge arcR;
    arcR.arc = true;
    arcR.centre = Vec3{5, 0, 0};
    arcR.sweep = kPi;
    brep::ProfileEdge arcL = arcR;
    arcL.centre = Vec3{-5, 0, 0};
    stadium.edges = {line, arcR, line, arcL};
    Solid ext;
    REQUIRE(brep::Extrude(stadium, h, &ext, &why));  // accepted, so the recipe check below is real
    REQUIRE(ext.recipe.kind == brep::PrimitiveKind::None);
  }

  SECTION("arcs whose sweeps do not carry one vertex to the next are not a circle") {
    // Shared centre, constant radius, sweeps totalling a turn — and the second vertex at 90 degrees
    // rather than 180, so the arcs contradict their own endpoints (code review on #515).
    brep::Profile bent = CircleProfile(World(), r);
    bent.vertices[1] = Vec3{0.0, r, 0.0};
    Solid ext;
    Problem bw = Problem::Ok;
    // Measured: Extrude refuses this before any recipe is considered (the arcs do not close the loop
    // they claim to), and so does Loft, which prepares profiles the same way. The endpoint check added to
    // ProfileIsFullCircle is therefore defence in depth; this pins the refusal it backs up.
    REQUIRE_FALSE(brep::Extrude(bent, h, &ext, &bw));
    REQUIRE(bw == Problem::NotClosed);

    // The same with four vertices at the quarter points: consistent quarter sweeps ARE a circle,
    // and a set that still totals one turn but disagrees with the vertices is refused.
    brep::Profile four = CircleProfile(World(), r);
    four.vertices = {Vec3{r, 0, 0}, Vec3{0, r, 0}, Vec3{-r, 0, 0}, Vec3{0, -r, 0}};
    const brep::ProfileEdge q = four.edges[0];
    four.edges = {q, q, q, q};
    for (brep::ProfileEdge& e : four.edges)
      e.sweep = kPi / 2;
    Solid quarters;
    REQUIRE(brep::Extrude(four, h, &quarters, &bw));
    REQUIRE(quarters.recipe.kind == brep::PrimitiveKind::Cylinder);
    four.edges[0].sweep = kPi;
    four.edges[1].sweep = kPi / 2;
    four.edges[2].sweep = kPi / 4;
    four.edges[3].sweep = kPi / 4;
    Solid wrong;
    REQUIRE_FALSE(brep::Extrude(four, h, &wrong, &bw));
  }
}

TEST_CASE("A full-turn revolve of a right profile about its edge is described as a cylinder or cone",
          "[brep][issue515]") {
  Problem why = Problem::Ok;
  const double r = 4.0, h = 9.0;

  SECTION("rectangle -> cylinder, and it cuts like the primitive") {
    Solid rev, prim;
    REQUIRE(brep::Revolve(XzProfile({{0, 0}, {r, 0}, {r, h}, {0, h}}), Vec3{0, 0, 0}, Vec3{0, 0, 1}, kTwoPiTest,
                          &rev, &why));
    REQUIRE(rev.recipe.kind == brep::PrimitiveKind::Cylinder);
    REQUIRE(rev.recipe.radius == Approx(r));
    REQUIRE(rev.recipe.height == Approx(h));
    REQUIRE(brep::MakeCylinder(World(), r, h, &prim, &why));
    RequireSameCutsAsPrimitive(rev, prim, h);
  }

  SECTION("right trapezoid -> cone frustum, the wider end as the base whichever end it is") {
    Solid rev, prim;
    REQUIRE(brep::Revolve(XzProfile({{0, 0}, {2, 0}, {6, h}, {0, h}}), Vec3{0, 0, 0}, Vec3{0, 0, 1}, kTwoPiTest,
                          &rev, &why));
    REQUIRE(rev.recipe.kind == brep::PrimitiveKind::Cone);
    REQUIRE(rev.recipe.radius == Approx(6.0));
    REQUIRE(rev.recipe.radius2 == Approx(2.0));
    REQUIRE(rev.recipe.frame.origin.z == Approx(h));
    REQUIRE(rev.recipe.frame.zAxis.z == Approx(-1.0));
    // The primitive built the same way up: base r 6 at z = h pointing down.
    ucs::Ucs down;
    REQUIRE(ucs::FromNormal(Vec3{0, 0, h}, Vec3{0, 0, -1}, &down));
    REQUIRE(brep::MakeCone(down, 6.0, 2.0, h, &prim, &why));
    RequireSameCutsAsPrimitive(rev, prim, h);
  }

  SECTION("right triangle -> cone with an apex") {
    Solid rev, prim;
    REQUIRE(brep::Revolve(XzProfile({{0, 0}, {5, 0}, {0, 12}}), Vec3{0, 0, 0}, Vec3{0, 0, 1}, kTwoPiTest, &rev,
                          &why));
    REQUIRE(rev.recipe.kind == brep::PrimitiveKind::Cone);
    REQUIRE(rev.recipe.radius == Approx(5.0));
    REQUIRE(rev.recipe.radius2 == Approx(0.0).margin(1e-12));
    REQUIRE(brep::MakeCone(World(), 5.0, 0.0, 12.0, &prim, &why));
    RequireSameCutsAsPrimitive(rev, prim, 12.0);
  }

  SECTION("the axis point may be picked anywhere along the axis") {
    // The recognition tolerance follows the profile's size, not the distance to the picked point.
    Solid rev;
    REQUIRE(brep::Revolve(XzProfile({{0, 0}, {r, 0}, {r, h}, {0, h}}), Vec3{0, 0, -5.0e5}, Vec3{0, 0, 1},
                          kTwoPiTest, &rev, &why));
    REQUIRE(rev.recipe.kind == brep::PrimitiveKind::Cylinder);
    // Either end may be the base of a cylinder; what matters is that the description spans z 0..h.
    const brep::Recipe& rc = rev.recipe;
    const double z0 = rc.frame.origin.z, z1 = rc.frame.origin.z + rc.frame.zAxis.z * rc.height;
    REQUIRE(std::min(z0, z1) == Approx(0.0).margin(1e-6));
    REQUIRE(std::max(z0, z1) == Approx(h));
  }

  SECTION("a slight taper over a long height is a cone, and slices to the right volume") {
    Solid rev, a, b;
    REQUIRE(brep::Revolve(XzProfile({{0, 0}, {0.5, 0}, {0.5009, 1000}, {0, 1000}}), Vec3{0, 0, 0}, Vec3{0, 0, 1},
                          kTwoPiTest, &rev, &why));
    REQUIRE(rev.recipe.kind == brep::PrimitiveKind::Cone);
    REQUIRE(brep::Slice(rev, Vec3{0, 0, 500}, Vec3{0, 0, 1}, brep::SliceKeep::Both, &a, &b, &why));
    REQUIRE(brep::ComputeMassProperties(a).volume + brep::ComputeMassProperties(b).volume ==
            Approx(brep::ComputeMassProperties(rev).volume).epsilon(1e-9));
  }

  SECTION("a partial revolve is not a cylinder") {
    Solid rev;
    REQUIRE(brep::Revolve(XzProfile({{0, 0}, {r, 0}, {r, h}, {0, h}}), Vec3{0, 0, 0}, Vec3{0, 0, 1}, kPi, &rev,
                          &why));
    REQUIRE(rev.recipe.kind == brep::PrimitiveKind::None);
  }

  SECTION("a stepped shaft is not one primitive: no recipe, and a cut across its side is refused by name") {
    // Two cylinders stacked: every face a cylinder or plane, one edge on the axis — and not a
    // CYLINDER or CONE, so it must not be described as one.
    Solid rev;
    REQUIRE(brep::Revolve(XzProfile({{0, 0}, {r, 0}, {r, 3}, {2, 3}, {2, h}, {0, h}}), Vec3{0, 0, 0},
                          Vec3{0, 0, 1}, kTwoPiTest, &rev, &why));
    REQUIRE(rev.recipe.kind == brep::PrimitiveKind::None);
    Solid a, b;
    REQUIRE_FALSE(brep::Slice(rev, Vec3{0, 0, 4}, Vec3{0, 0, 1}, brep::SliceKeep::Both, &a, &b, &why));
    REQUIRE(why == Problem::SliceCutCrossesCurvedFace);
  }
}

TEST_CASE("A loft between two coaxial circles is built as the cylinder or cone it is", "[brep][issue515]") {
  Problem why = Problem::Ok;

  SECTION("equal radii -> cylinder with analytic faces, cutting like the primitive") {
    Solid s, prim;
    REQUIRE(brep::Loft({CircleProfile(World(), 5.0), CircleProfile(PlaneAlong(World(), 8.0), 5.0)}, &s, &why));
    REQUIRE(s.recipe.kind == brep::PrimitiveKind::Cylinder);
    for (const brep::Face& f : s.faces)
      REQUIRE(f.surface.kind != brep::SurfaceKind::Nurbs);
    REQUIRE(brep::ComputeMassProperties(s).volume == Approx(kPi * 25.0 * 8.0).epsilon(1e-12));
    REQUIRE(brep::MakeCylinder(World(), 5.0, 8.0, &prim, &why));
    RequireSameCutsAsPrimitive(s, prim, 8.0);
  }

  SECTION("growing radius -> cone, the wider circle as the base") {
    Solid s, prim;
    REQUIRE(brep::Loft({CircleProfile(World(), 3.0), CircleProfile(PlaneAlong(World(), 10.0), 6.0)}, &s, &why));
    REQUIRE(s.recipe.kind == brep::PrimitiveKind::Cone);
    REQUIRE(s.recipe.radius == Approx(6.0));
    REQUIRE(s.recipe.radius2 == Approx(3.0));
    REQUIRE(brep::ComputeMassProperties(s).volume ==
            Approx(kPi * 10.0 / 3.0 * (9.0 + 18.0 + 36.0)).epsilon(1e-12));
    ucs::Ucs down;
    REQUIRE(ucs::FromNormal(Vec3{0, 0, 10}, Vec3{0, 0, -1}, &down));
    REQUIRE(brep::MakeCone(down, 6.0, 3.0, 10.0, &prim, &why));
    RequireSameCutsAsPrimitive(s, prim, 10.0);
  }

  SECTION("circles NOT on a shared axis keep the freeform loft and no recipe") {
    Solid s;
    ucs::Ucs shifted = PlaneAlong(World(), 8.0);
    shifted.origin.x += 2.0;
    REQUIRE(brep::Loft({CircleProfile(World(), 5.0), CircleProfile(shifted, 5.0)}, &s, &why));
    REQUIRE(s.recipe.kind == brep::PrimitiveKind::None);
    bool sawNurbs = false;
    for (const brep::Face& f : s.faces)
      sawNurbs = sawNurbs || f.surface.kind == brep::SurfaceKind::Nurbs;
    REQUIRE(sawNurbs);
  }

  SECTION("circles out of step with each other TWIST, so they are not a cylinder") {
    // The loft pairs vertex j with vertex j. Turn the top circle's vertices 90 degrees about the axis
    // and the ribbon twists into a pinched band: same axis, same radii, a different solid (code
    // review on #515 measured 418.88 against the cylinder's 628.32).
    Solid s;
    const ucs::Ucs top = ucs::RotatedAboutZ(PlaneAlong(World(), 8.0), 90.0);
    REQUIRE(brep::Loft({CircleProfile(World(), 5.0), CircleProfile(top, 5.0)}, &s, &why));
    REQUIRE(s.recipe.kind == brep::PrimitiveKind::None);
    REQUIRE(brep::ComputeMassProperties(s).volume < 0.9 * kPi * 25.0 * 8.0);
  }

  SECTION("a top circle facing DOWN is out of step by 180 degrees and twists the same way") {
    ucs::Ucs down;
    REQUIRE(ucs::FromNormal(Vec3{0, 0, 8}, Vec3{0, 0, -1}, &down));
    Solid s;
    REQUIRE(brep::Loft({CircleProfile(World(), 5.0), CircleProfile(down, 5.0)}, &s, &why));
    // Measured: the pinched band of volume 209.44 (the cylinder would be 628.32), with no recipe.
    REQUIRE(brep::ComputeMassProperties(s).volume == Approx(209.4395102).epsilon(1e-6));
    REQUIRE(s.recipe.kind == brep::PrimitiveKind::None);
  }

  SECTION("a coaxial pair drawn in a tilted UCS, with a float-stored normal, is still recognised") {
    // Circle normals are stored in float, centres in double; a fixed 1e-9 on the axis test refused
    // every such pair (code review on #515 measured 2.67e-8).
    const ucs::Ucs tilted = TiltedAt(1000.0, 2000.0, 50.0);
    ucs::Ucs base;
    const Vec3 nF{static_cast<float>(tilted.zAxis.x), static_cast<float>(tilted.zAxis.y),
                  static_cast<float>(tilted.zAxis.z)};
    REQUIRE(ucs::FromNormal(tilted.origin, nF, &base));
    ucs::Ucs top = base;
    top.origin = ray3d::Add(tilted.origin, ray3d::Scale(tilted.zAxis, 8.0));  // the double-precision axis
    Solid s, prim;
    REQUIRE(brep::Loft({CircleProfile(base, 5.0), CircleProfile(top, 5.0)}, &s, &why));
    REQUIRE(s.recipe.kind == brep::PrimitiveKind::Cylinder);
    REQUIRE(brep::MakeCylinder(base, 5.0, 8.0, &prim, &why));
    REQUIRE(brep::ComputeMassProperties(s).volume ==
            Approx(brep::ComputeMassProperties(prim).volume).epsilon(1e-9));
  }

  SECTION("a slight taper over a long height is a cone, not a cylinder") {
    // r 0.5 -> 0.5009 over 1000: a tolerance scaled by the HEIGHT called this a cylinder, and slices
    // rebuilt from that recipe came out 1.4 cubic units too large (code review on #515).
    Solid s;
    REQUIRE(brep::Loft({CircleProfile(World(), 0.5), CircleProfile(PlaneAlong(World(), 1000.0), 0.5009)}, &s,
                       &why));
    REQUIRE(s.recipe.kind == brep::PrimitiveKind::Cone);
    const double frustum = kPi * 1000.0 / 3.0 * (0.25 + 0.5 * 0.5009 + 0.5009 * 0.5009);
    REQUIRE(brep::ComputeMassProperties(s).volume == Approx(frustum).epsilon(1e-9));
  }

  SECTION("three circles stay a freeform stack") {
    Solid s;
    REQUIRE(brep::Loft({CircleProfile(World(), 5.0), CircleProfile(PlaneAlong(World(), 4.0), 8.0),
                        CircleProfile(PlaneAlong(World(), 11.0), 3.5)},
                       &s, &why));
    REQUIRE(s.recipe.kind == brep::PrimitiveKind::None);
  }

  SECTION("the answer holds at survey magnitude on a tilted frame") {
    const ucs::Ucs base = TiltedAt(2.196e6, 1.4e6, 250.0);
    Solid s, prim;
    REQUIRE(brep::Loft({CircleProfile(base, 5.0), CircleProfile(PlaneAlong(base, 8.0), 5.0)}, &s, &why));
    REQUIRE(s.recipe.kind == brep::PrimitiveKind::Cylinder);
    REQUIRE(brep::MakeCylinder(base, 5.0, 8.0, &prim, &why));
    REQUIRE(brep::ComputeMassProperties(s).volume ==
            Approx(brep::ComputeMassProperties(prim).volume).epsilon(1e-9));
    // A cut across the axis at mid-height, in the tilted frame.
    const Vec3 mid = ray3d::Add(base.origin, ray3d::Scale(base.zAxis, 4.0));
    Solid a, b, pa, pb;
    REQUIRE(brep::Slice(s, mid, base.zAxis, brep::SliceKeep::Both, &a, &b, &why));
    REQUIRE(brep::Slice(prim, mid, base.zAxis, brep::SliceKeep::Both, &pa, &pb, &why));
    REQUIRE(brep::ComputeMassProperties(a).volume == Approx(brep::ComputeMassProperties(pa).volume).epsilon(1e-9));
  }
}

// ---------------------------------------------------------------------------
// GitHub issue #516: a refused cut of a cylinder or cone says which cut it was.
// ---------------------------------------------------------------------------

TEST_CASE("SECTION and SLICE name the limit a curved cut actually hit", "[brep][issue516]") {
  Problem why = Problem::Ok;
  ucs::Ucs plane;
  brep::Path loop;
  Solid a, b;
  const Vec3 tilt45 = ray3d::Normalize(Vec3{0.0, -1.0, 1.0});  // UCS X 90 turned half-way: 45 degrees

  SECTION("a tilted cut crossing an end cap: the end, not 'disjoint pieces'") {
    Solid cyl;
    REQUIRE(brep::MakeCylinder(PlaneAlong(World(), -25.0), 30.0, 50.0, &cyl, &why));  // z -25..25
    REQUIRE_FALSE(brep::SectionLoop(cyl, Vec3{0, 0, 0}, tilt45, &plane, &loop, &why));
    REQUIRE(why == Problem::SliceCutCrossesCurvedEnd);
    REQUIRE_FALSE(brep::Slice(cyl, Vec3{0, 0, 0}, tilt45, brep::SliceKeep::Both, &a, &b, &why));
    REQUIRE(why == Problem::SliceCutCrossesCurvedEnd);
    REQUIRE(std::string(brep::ProblemText(why)).find("disjoint") == std::string::npos);
  }

  SECTION("a tilted cut between the caps: SLICE cuts it, SECTION names the ellipse") {
    Solid tall;
    REQUIRE(brep::MakeCylinder(PlaneAlong(World(), -100.0), 30.0, 200.0, &tall, &why));  // z -100..100
    REQUIRE(brep::Slice(tall, Vec3{0, 0, 0}, tilt45, brep::SliceKeep::Both, &a, &b, &why));
    REQUIRE_FALSE(brep::SectionLoop(tall, Vec3{0, 0, 0}, tilt45, &plane, &loop, &why));
    REQUIRE(why == Problem::SectionEllipse);
    REQUIRE(std::string(brep::ProblemText(why)).find("ellipse") != std::string::npos);
  }

  SECTION("a cut parallel to a cone's axis but off it: the hyperbola, not 'flat faces only'") {
    // A cut along a cylinder's axis, or through a cone's, is taken since #517 ([issue517]).
    Solid cone;
    REQUIRE(brep::MakeCone(PlaneAlong(World(), -25.0), 30.0, 15.0, 50.0, &cone, &why));
    REQUIRE_FALSE(brep::SectionLoop(cone, Vec3{0, 10, 0}, Vec3{0, 1, 0}, &plane, &loop, &why));
    REQUIRE(why == Problem::SliceCutConeOffAxis);
    REQUIRE_FALSE(brep::Slice(cone, Vec3{10, 0, 0}, Vec3{1, 0, 0}, brep::SliceKeep::Both, &a, &b, &why));
    REQUIRE(why == Problem::SliceCutConeOffAxis);
  }

  SECTION("a cut the kernel does take is unchanged: across the axis") {
    Solid cyl;
    REQUIRE(brep::MakeCylinder(PlaneAlong(World(), -25.0), 30.0, 50.0, &cyl, &why));
    REQUIRE(brep::SectionLoop(cyl, Vec3{0, 0, 0}, Vec3{0, 0, 1}, &plane, &loop, &why));
  }

  SECTION("a drilled box says the cut crosses a curved face — not a cut direction (#518)") {
    // A sphere was this case's example until #520 made every sphere cut a circle.
    Solid box, bore;
    REQUIRE(brep::MakeBox(World(), 40.0, 30.0, 20.0, &box, &why));
    REQUIRE(brep::MakeCylinder(PlaneAlong(World(), -5.0), 5.0, 30.0, &bore, &why));
    std::vector<Solid> drilled;
    REQUIRE(brep::BooleanSubtract(box, bore, &drilled, &why));
    REQUIRE(drilled.size() == 1);
    REQUIRE_FALSE(brep::SectionLoop(drilled[0], Vec3{0, 0, 10}, Vec3{0, 0, 1}, &plane, &loop, &why));
    REQUIRE(why == Problem::SliceCutCrossesCurvedFace);
  }

  SECTION("a flat solid with a hole: 'more than one outline', not 'disjoint pieces'") {
    // A square tube: the cut across it is a ring, which is one piece above and one below.
    Solid outer, inner;
    REQUIRE(brep::MakeBox(World(), 20.0, 20.0, 10.0, &outer, &why));
    REQUIRE(brep::MakeBox(PlaneAlong(World(), -1.0), 8.0, 8.0, 12.0, &inner, &why));
    std::vector<Solid> tube;
    REQUIRE(brep::BooleanSubtract(outer, inner, &tube, &why));
    REQUIRE(tube.size() == 1);
    REQUIRE_FALSE(brep::Slice(tube[0], Vec3{0, 0, 5}, Vec3{0, 0, 1}, brep::SliceKeep::Both, &a, &b, &why));
    INFO(brep::ProblemText(why));
    REQUIRE(why == Problem::SliceCutSeveralOutlines);
    REQUIRE(std::string(brep::ProblemText(why)).find("disjoint") == std::string::npos);
  }
}

// ---------------------------------------------------------------------------
// GitHub issue #517: a cut parallel to a cylinder's or cone's axis is taken — the vertical section
// through a pipe, culvert or manhole.
// ---------------------------------------------------------------------------

namespace {

/// The corners of a closed straight-sided section, in world coordinates.
std::vector<Vec3> SectionCornersWorld(const ucs::Ucs& plane, const brep::Path& loop) {
  std::vector<Vec3> out;
  for (const brep::PathSeg& seg : loop.segs) {
    REQUIRE(seg.sweep == 0.0);  // every edge of this cut is straight
    out.push_back(ucs::PlaneToWorld(plane, seg.end));
  }
  return out;
}

/// Signed area of a closed straight-sided path in its own plane (CCW positive).
double PathArea(const brep::Path& loop) {
  double a = 0.0;
  ucs::Point2D prev = loop.start;
  for (const brep::PathSeg& seg : loop.segs) {
    a += prev.x * seg.end.y - seg.end.x * prev.y;
    prev = seg.end;
  }
  return 0.5 * a;
}

/// Every expected corner is matched by a section corner within REQ-101's +/-0.002 ft, and the counts
/// agree — so the outline is that polygon and no other.
void RequireCorners(const std::vector<Vec3>& got, const std::vector<Vec3>& want) {
  REQUIRE(got.size() == want.size());
  for (const Vec3& w : want) {
    double best = 1e300;
    for (const Vec3& g : got)
      best = std::min(best, ray3d::Length(ray3d::Sub(g, w)));
    INFO("corner " << w.x << ", " << w.y << ", " << w.z << " nearest " << best);
    REQUIRE(best <= 0.002);
  }
}

/// Volume of a tessellation, about a reference point so survey magnitudes do not cancel. The edge and
/// isoline passes the viewport also draws must succeed on the same piece.
double MeshVolume(const Solid& s, const Vec3& ref) {
  brep::Tessellation t;
  Problem why = Problem::Ok;
  REQUIRE(brep::Tessellate(s, 0.01, &t, &why));
  std::vector<double> lines;
  REQUIRE(brep::TessellateEdges(s, 0.01, &lines, &why));
  REQUIRE_FALSE(lines.empty());
  lines.clear();
  REQUIRE(brep::TessellateIsolines(s, 4, 0.01, &lines, &why));
  double v = 0.0;
  auto P = [&](std::uint32_t i) {
    return Vec3{t.vertsXyz[3 * i] - ref.x, t.vertsXyz[3 * i + 1] - ref.y, t.vertsXyz[3 * i + 2] - ref.z};
  };
  for (std::size_t k = 0; k + 2 < t.indices.size(); k += 3)
    v += ray3d::Dot(P(t.indices[k]), ray3d::Cross(P(t.indices[k + 1]), P(t.indices[k + 2]))) / 6.0;
  return v;
}

} // namespace

TEST_CASE("A cut parallel to a cylinder's or cone's axis sections and slices", "[brep][issue517]") {
  Problem why = Problem::Ok;
  ucs::Ucs plane;
  brep::Path loop;
  Solid above, below;

  SECTION("a cylinder cut through its axis: a rectangle 2r by h") {
    Solid cyl;
    REQUIRE(brep::MakeCylinder(PlaneAlong(World(), -25.0), 30.0, 50.0, &cyl, &why));  // z -25..25
    REQUIRE(brep::SectionLoop(cyl, Vec3{0, 0, 0}, Vec3{0, 1, 0}, &plane, &loop, &why));
    REQUIRE(loop.closed);
    RequireCorners(SectionCornersWorld(plane, loop),
                   {{-30, 0, -25}, {30, 0, -25}, {30, 0, 25}, {-30, 0, 25}});
    REQUIRE(PathArea(loop) == Approx(60.0 * 50.0).epsilon(1e-12));  // CCW about the normal asked for

    // SLICE: two half-cylinders, each on its own side, each half the volume.
    const double whole = brep::ComputeMassProperties(cyl).volume;
    REQUIRE(brep::Slice(cyl, Vec3{0, 0, 0}, Vec3{0, 1, 0}, brep::SliceKeep::Both, &above, &below, &why));
    const brep::MassProperties ma = brep::ComputeMassProperties(above);
    const brep::MassProperties mb = brep::ComputeMassProperties(below);
    REQUIRE(ma.valid);
    REQUIRE(mb.valid);
    REQUIRE(ma.volume == Approx(0.5 * whole).epsilon(1e-9));
    REQUIRE(mb.volume == Approx(0.5 * whole).epsilon(1e-9));
    REQUIRE(ma.centroidValid);
    REQUIRE(mb.centroidValid);
    REQUIRE(ma.centroid.y == Approx(4.0 * 30.0 / (3.0 * kPi)).epsilon(1e-9));  // half-disc centroid, +pn side
    REQUIRE(mb.centroid.y == Approx(-4.0 * 30.0 / (3.0 * kPi)).epsilon(1e-9));
    REQUIRE(MeshVolume(above, Vec3{}) == Approx(ma.volume).epsilon(1e-3));
  }

  SECTION("a cylinder cut off its axis: a narrower rectangle, the pieces a segment and the rest") {
    Solid cyl;
    REQUIRE(brep::MakeCylinder(PlaneAlong(World(), -25.0), 30.0, 50.0, &cyl, &why));
    const double d = 10.0;
    const double halfChord = std::sqrt(30.0 * 30.0 - d * d);
    REQUIRE(brep::SectionLoop(cyl, Vec3{d, 0, 0}, Vec3{1, 0, 0}, &plane, &loop, &why));
    RequireCorners(SectionCornersWorld(plane, loop), {{d, -halfChord, -25},
                                                       {d, halfChord, -25},
                                                       {d, halfChord, 25},
                                                       {d, -halfChord, 25}});
    REQUIRE(PathArea(loop) == Approx(2.0 * halfChord * 50.0).epsilon(1e-12));

    REQUIRE(brep::Slice(cyl, Vec3{d, 0, 0}, Vec3{1, 0, 0}, brep::SliceKeep::Both, &above, &below, &why));
    const double segment = 30.0 * 30.0 * std::acos(d / 30.0) - d * halfChord;  // the smaller part of the disc
    REQUIRE(brep::ComputeMassProperties(above).volume == Approx(segment * 50.0).epsilon(1e-9));
    REQUIRE(brep::ComputeMassProperties(below).volume ==
            Approx((kPi * 30.0 * 30.0 - segment) * 50.0).epsilon(1e-9));
    REQUIRE(MeshVolume(below, Vec3{}) == Approx((kPi * 30.0 * 30.0 - segment) * 50.0).epsilon(1e-3));

    // Keep one side only, from the other direction: the normal's sign picks the side.
    Solid only;
    REQUIRE(brep::Slice(cyl, Vec3{d, 0, 0}, Vec3{-1, 0, 0}, brep::SliceKeep::Above, &only, nullptr, &why));
    REQUIRE(brep::ComputeMassProperties(only).volume ==
            Approx((kPi * 30.0 * 30.0 - segment) * 50.0).epsilon(1e-9));
  }

  SECTION("a cone cut through its axis: a trapezoid, and a pointed cone a triangle") {
    Solid frustum, pointed;
    REQUIRE(brep::MakeCone(PlaneAlong(World(), -25.0), 30.0, 15.0, 50.0, &frustum, &why));
    REQUIRE(brep::MakeCone(PlaneAlong(World(), -25.0), 30.0, 0.0, 50.0, &pointed, &why));

    REQUIRE(brep::SectionLoop(frustum, Vec3{0, 0, 0}, Vec3{0, 1, 0}, &plane, &loop, &why));
    RequireCorners(SectionCornersWorld(plane, loop),
                   {{-30, 0, -25}, {30, 0, -25}, {15, 0, 25}, {-15, 0, 25}});
    REQUIRE(PathArea(loop) == Approx(0.5 * (60.0 + 30.0) * 50.0).epsilon(1e-12));

    REQUIRE(brep::SectionLoop(pointed, Vec3{0, 0, 0}, Vec3{0, 1, 0}, &plane, &loop, &why));
    RequireCorners(SectionCornersWorld(plane, loop), {{-30, 0, -25}, {30, 0, -25}, {0, 0, 25}});
    REQUIRE(PathArea(loop) == Approx(0.5 * 60.0 * 50.0).epsilon(1e-12));

    for (const Solid* s : {&frustum, &pointed}) {
      const double whole = brep::ComputeMassProperties(*s).volume;
      REQUIRE(brep::Slice(*s, Vec3{0, 0, 0}, Vec3{1, 1, 0}, brep::SliceKeep::Both, &above, &below, &why));
      REQUIRE(brep::ComputeMassProperties(above).volume == Approx(0.5 * whole).epsilon(1e-9));
      REQUIRE(brep::ComputeMassProperties(below).volume == Approx(0.5 * whole).epsilon(1e-9));
      REQUIRE(MeshVolume(above, Vec3{}) == Approx(0.5 * whole).epsilon(1e-3));
    }
  }

  SECTION("a cone cut parallel to its axis but off it is a hyperbola: refused by that name") {
    Solid cone;
    REQUIRE(brep::MakeCone(PlaneAlong(World(), -25.0), 30.0, 15.0, 50.0, &cone, &why));
    REQUIRE_FALSE(brep::SectionLoop(cone, Vec3{10, 0, 0}, Vec3{1, 0, 0}, &plane, &loop, &why));
    REQUIRE(why == Problem::SliceCutConeOffAxis);
    REQUIRE(std::string(brep::ProblemText(why)).find("hyperbola") != std::string::npos);
    REQUIRE_FALSE(brep::Slice(cone, Vec3{10, 0, 0}, Vec3{1, 0, 0}, brep::SliceKeep::Both, &above, &below, &why));
    REQUIRE(why == Problem::SliceCutConeOffAxis);
  }

  SECTION("a plane beside the cylinder, or touching it, misses it") {
    Solid cyl;
    REQUIRE(brep::MakeCylinder(World(), 30.0, 50.0, &cyl, &why));
    REQUIRE_FALSE(brep::SectionLoop(cyl, Vec3{30, 0, 0}, Vec3{1, 0, 0}, &plane, &loop, &why));
    REQUIRE(why == Problem::SlicePlaneMissesSolid);
    REQUIRE_FALSE(brep::SectionLoop(cyl, Vec3{0, -45, 0}, Vec3{0, 1, 0}, &plane, &loop, &why));
    REQUIRE(why == Problem::SlicePlaneMissesSolid);
  }

  SECTION("at survey magnitude on a tilted frame: the rectangle and trapezoid within 0.002 ft") {
    const ucs::Ucs base = TiltedAt(2.196e6, 1.4e6, 250.0);
    auto at = [&](double x, double y, double z) { return ucs::UcsToWorld(base, Vec3{x, y, z}); };
    Solid cyl, cone;
    REQUIRE(brep::MakeCylinder(base, 30.0, 50.0, &cyl, &why));
    REQUIRE(brep::MakeCone(base, 30.0, 15.0, 50.0, &cone, &why));
    const brep::MassProperties before = brep::ComputeMassProperties(cyl);

    const double d = 10.0;
    const double halfChord = std::sqrt(30.0 * 30.0 - d * d);
    REQUIRE(brep::SectionLoop(cyl, at(d, 0.0, 25.0), base.xAxis, &plane, &loop, &why));
    RequireCorners(SectionCornersWorld(plane, loop), {at(d, -halfChord, 0.0), at(d, halfChord, 0.0),
                                                       at(d, halfChord, 50.0), at(d, -halfChord, 50.0)});
    REQUIRE(PathArea(loop) == Approx(2.0 * halfChord * 50.0).epsilon(1e-9));

    REQUIRE(brep::SectionLoop(cone, at(0.0, 0.0, 25.0), base.yAxis, &plane, &loop, &why));
    RequireCorners(SectionCornersWorld(plane, loop),
                   {at(-30.0, 0.0, 0.0), at(30.0, 0.0, 0.0), at(15.0, 0.0, 50.0), at(-15.0, 0.0, 50.0)});
    REQUIRE(PathArea(loop) == Approx(0.5 * (60.0 + 30.0) * 50.0).epsilon(1e-9));

    REQUIRE(brep::Slice(cyl, at(d, 0.0, 25.0), base.xAxis, brep::SliceKeep::Both, &above, &below, &why));
    const double segment = 30.0 * 30.0 * std::acos(d / 30.0) - d * halfChord;
    REQUIRE(brep::ComputeMassProperties(above).volume == Approx(segment * 50.0).epsilon(1e-9));
    REQUIRE(MeshVolume(above, base.origin) == Approx(segment * 50.0).epsilon(1e-3));

    // The solid sectioned is the solid it was: SectionLoop takes it by const reference, and its
    // measured shape agrees.
    REQUIRE(brep::ComputeMassProperties(cyl).volume == before.volume);
    REQUIRE(cyl.recipe.kind == brep::PrimitiveKind::Cylinder);
  }
}

// ---------------------------------------------------------------------------
// GitHub issue #518: a solid with curved faces is cut by a plane that crosses only its flat faces.
// ---------------------------------------------------------------------------

namespace {

/// The straight edge of \p s whose midpoint is \p mid.
int LineEdgeAt(const Solid& s, const Vec3& mid) {
  for (std::size_t i = 0; i < s.edges.size(); ++i) {
    const brep::Edge& e = s.edges[i];
    if (e.kind == brep::CurveKind::Line && ray3d::Length(ray3d::Sub(brep::EdgePointAt(s, e, 0.5), mid)) < 1e-6)
      return static_cast<int>(i);
  }
  FAIL("no straight edge at that midpoint");
  return -1;
}

int CountFaces(const Solid& s, brep::SurfaceKind kind) {
  int n = 0;
  for (const brep::Face& f : s.faces)
    n += f.surface.kind == kind ? 1 : 0;
  return n;
}

} // namespace

TEST_CASE("A plane that misses a solid's curved faces cuts it, carrying them whole", "[brep][issue518]") {
  Problem why = Problem::Ok;
  ucs::Ucs plane;
  brep::Path loop;
  Solid above, below;

  // The issue's box: x -50..50, y -35..35, z -25..25, with its top edge at y = +35 rounded at r 10.
  Solid box;
  REQUIRE(brep::MakeBox(PlaneAlong(World(), -25.0), 100.0, 70.0, 50.0, &box, &why));
  const double fillet = 10.0 * 10.0 * (1.0 - kPi / 4.0) * 100.0;  // the material a fillet removes
  Solid rounded;
  REQUIRE(brep::FilletEdge(box, LineEdgeAt(box, Vec3{0, 35, 25}), 10.0, &rounded, &why));
  const double whole = brep::ComputeMassProperties(rounded).volume;
  REQUIRE(whole == Approx(100.0 * 70.0 * 50.0 - fillet).epsilon(1e-12));

  SECTION("horizontal, below the fillet: the full 100 x 70 rectangle, the fillet carried up") {
    REQUIRE(brep::SectionLoop(rounded, Vec3{0, 0, 0}, Vec3{0, 0, 1}, &plane, &loop, &why));
    RequireCorners(SectionCornersWorld(plane, loop), {{-50, -35, 0}, {50, -35, 0}, {50, 35, 0}, {-50, 35, 0}});
    REQUIRE(PathArea(loop) == Approx(7000.0).epsilon(1e-12));

    REQUIRE(brep::Slice(rounded, Vec3{0, 0, 0}, Vec3{0, 0, 1}, brep::SliceKeep::Both, &above, &below, &why));
    REQUIRE(brep::ComputeMassProperties(above).volume == Approx(100.0 * 70.0 * 25.0 - fillet).epsilon(1e-12));
    REQUIRE(brep::ComputeMassProperties(below).volume == Approx(100.0 * 70.0 * 25.0).epsilon(1e-12));
    REQUIRE(CountFaces(above, brep::SurfaceKind::Cylinder) == 1);
    REQUIRE(CountFaces(below, brep::SurfaceKind::Cylinder) == 0);
    REQUIRE(MeshVolume(above, Vec3{}) == Approx(100.0 * 70.0 * 25.0 - fillet).epsilon(1e-3));
  }

  SECTION("vertical, beside the fillet: a 100 x 50 rectangle") {
    REQUIRE(brep::SectionLoop(rounded, Vec3{0, 0, 0}, Vec3{0, 1, 0}, &plane, &loop, &why));
    REQUIRE(PathArea(loop) == Approx(5000.0).epsilon(1e-12));
    REQUIRE(brep::Slice(rounded, Vec3{0, 0, 0}, Vec3{0, 1, 0}, brep::SliceKeep::Both, &above, &below, &why));
    REQUIRE(brep::ComputeMassProperties(above).volume == Approx(100.0 * 35.0 * 50.0 - fillet).epsilon(1e-12));
    REQUIRE(brep::ComputeMassProperties(below).volume == Approx(100.0 * 35.0 * 50.0).epsilon(1e-12));
  }

  SECTION("45 degrees, touching the fillet only along its tangent line: 100 x 50 root 2") {
    const Vec3 n = ray3d::Normalize(Vec3{0, -1, 1});  // the plane z = y, through the fillet's top edge line
    REQUIRE(brep::SectionLoop(rounded, Vec3{0, 0, 0}, n, &plane, &loop, &why));
    REQUIRE(PathArea(loop) == Approx(100.0 * 50.0 * std::sqrt(2.0)).epsilon(1e-12));
    REQUIRE(brep::Slice(rounded, Vec3{0, 0, 0}, n, brep::SliceKeep::Both, &above, &below, &why));
    REQUIRE(brep::ComputeMassProperties(above).volume == Approx(175000.0).epsilon(1e-12));
    REQUIRE(brep::ComputeMassProperties(below).volume == Approx(175000.0 - fillet).epsilon(1e-12));
  }

  SECTION("a plane that crosses the fillet is refused by that name, and nothing is written") {
    Solid untouchedAbove = box;
    REQUIRE_FALSE(brep::Slice(rounded, Vec3{0, 0, 0}, Vec3{1, 0, 0}, brep::SliceKeep::Both, &untouchedAbove,
                              &below, &why));
    REQUIRE(why == Problem::SliceCutCrossesCurvedFace);
    REQUIRE(untouchedAbove.faces.size() == box.faces.size());
    REQUIRE_FALSE(brep::SectionLoop(rounded, Vec3{0, 0, 20}, Vec3{0, 0, 1}, &plane, &loop, &why));
    REQUIRE(why == Problem::SliceCutCrossesCurvedFace);
    REQUIRE(std::string(brep::ProblemText(why)).find("curved face") != std::string::npos);
  }

  SECTION("several filleted edges: both long top edges") {
    Solid two;
    REQUIRE(brep::FilletEdges(box, {LineEdgeAt(box, Vec3{0, 35, 25}), LineEdgeAt(box, Vec3{0, -35, 25})}, 10.0,
                              &two, &why));
    REQUIRE(brep::SectionLoop(two, Vec3{0, 0, 0}, Vec3{0, 0, 1}, &plane, &loop, &why));
    REQUIRE(PathArea(loop) == Approx(7000.0).epsilon(1e-12));
    REQUIRE(brep::Slice(two, Vec3{0, 0, 0}, Vec3{0, 0, 1}, brep::SliceKeep::Both, &above, &below, &why));
    REQUIRE(brep::ComputeMassProperties(above).volume == Approx(100.0 * 70.0 * 25.0 - 2.0 * fillet).epsilon(1e-12));
    REQUIRE(CountFaces(above, brep::SurfaceKind::Cylinder) == 2);
  }

  SECTION("three filleted edges meeting at a corner ball: a corner cut clear of all of them") {
    Solid corner;
    REQUIRE(brep::FilletEdges(box,
                              {LineEdgeAt(box, Vec3{0, 35, 25}), LineEdgeAt(box, Vec3{50, 0, 25}),
                               LineEdgeAt(box, Vec3{50, 35, 0})},
                              10.0, &corner, &why));
    REQUIRE(CountFaces(corner, brep::SurfaceKind::Sphere) == 1);
    const double wholeCorner = brep::ComputeMassProperties(corner).volume;
    // x + y + z = -80 cuts a 30-30-30 tetrahedron off the far corner (-50, -35, -25).
    const Vec3 n = ray3d::Normalize(Vec3{1, 1, 1});
    REQUIRE(brep::SectionLoop(corner, Vec3{-50, -35, 5}, n, &plane, &loop, &why));
    REQUIRE(PathArea(loop) == Approx(std::sqrt(3.0) / 4.0 * 1800.0).epsilon(1e-12));
    REQUIRE(brep::Slice(corner, Vec3{-50, -35, 5}, n, brep::SliceKeep::Both, &above, &below, &why));
    REQUIRE(brep::ComputeMassProperties(below).volume == Approx(4500.0).epsilon(1e-12));
    REQUIRE(brep::ComputeMassProperties(above).volume == Approx(wholeCorner - 4500.0).epsilon(1e-12));
    REQUIRE(CountFaces(above, brep::SurfaceKind::Sphere) == 1);
    REQUIRE(CountFaces(above, brep::SurfaceKind::Cylinder) == 3);
  }

  SECTION("a box with a drilled hole: cut beside the hole, refused through it") {
    Solid bore;
    REQUIRE(brep::MakeCylinder(At(20.0, 0.0, -30.0), 5.0, 60.0, &bore, &why));
    std::vector<Solid> drilled;
    REQUIRE(brep::BooleanSubtract(box, bore, &drilled, &why));
    REQUIRE(drilled.size() == 1);
    REQUIRE(brep::Slice(drilled[0], Vec3{-10, 0, 0}, Vec3{1, 0, 0}, brep::SliceKeep::Both, &above, &below, &why));
    REQUIRE(brep::ComputeMassProperties(below).volume == Approx(40.0 * 70.0 * 50.0).epsilon(1e-12));
    REQUIRE(brep::ComputeMassProperties(above).volume ==
            Approx(60.0 * 70.0 * 50.0 - kPi * 25.0 * 50.0).epsilon(1e-9));
    REQUIRE_FALSE(brep::Slice(drilled[0], Vec3{20, 0, 0}, Vec3{1, 0, 0}, brep::SliceKeep::Both, &above, &below, &why));
    REQUIRE(why == Problem::SliceCutCrossesCurvedFace);
  }

  SECTION("at survey magnitude on a tilted frame: the section within 0.002 ft") {
    const ucs::Ucs base = TiltedAt(2.196e6, 1.4e6, 250.0);
    auto at = [&](double x, double y, double z) { return ucs::UcsToWorld(base, Vec3{x, y, z}); };
    Solid far;
    REQUIRE(brep::MakeBox(base, 100.0, 70.0, 50.0, &far, &why));
    Solid farRounded;
    REQUIRE(brep::FilletEdge(far, LineEdgeAt(far, at(0, 35, 50)), 10.0, &farRounded, &why));
    const double before = brep::ComputeMassProperties(farRounded).volume;
    REQUIRE(brep::SectionLoop(farRounded, at(0, 0, 25), base.zAxis, &plane, &loop, &why));
    RequireCorners(SectionCornersWorld(plane, loop),
                   {at(-50, -35, 25), at(50, -35, 25), at(50, 35, 25), at(-50, 35, 25)});
    REQUIRE(brep::Slice(farRounded, at(0, 0, 25), base.zAxis, brep::SliceKeep::Both, &above, &below, &why));
    REQUIRE(brep::ComputeMassProperties(below).volume == Approx(100.0 * 70.0 * 25.0).epsilon(1e-9));
    REQUIRE(brep::ComputeMassProperties(above).volume == Approx(100.0 * 70.0 * 25.0 - fillet).epsilon(1e-9));
    REQUIRE(MeshVolume(above, base.origin) == Approx(100.0 * 70.0 * 25.0 - fillet).epsilon(1e-3));
    REQUIRE(brep::ComputeMassProperties(farRounded).volume == before);  // the source is untouched
  }
}

// ---------------------------------------------------------------------------
// GitHub issue #515 follow-up (D-2026-09-17-a): a cut trusts only a recipe that describes its solid,
// and recognises a cylinder or cone from the geometry when there is none — a solid saved before #515,
// a Boolean result, a straight sweep.
// ---------------------------------------------------------------------------

namespace {

/// \p s with its recipe removed — what a solid built before #515 looks like after it is loaded.
Solid WithoutRecipe(Solid s) {
  s.recipe = brep::Recipe{};
  return s;
}

}  // namespace

TEST_CASE("A cylinder or cone with no recipe is recognised from its geometry when it is cut",
          "[brep][issue515][recognise]") {
  Problem why = Problem::Ok;
  const double r = 30.0, h = 50.0;
  Solid cyl;
  REQUIRE(brep::MakeCylinder(World(), r, h, &cyl, &why));

  SECTION("an extruded circle saved before #515") {
    Solid ext;
    REQUIRE(brep::Extrude(CircleProfile(World(), r), h, &ext, &why));
    RequireSameCutsAsPrimitive(WithoutRecipe(ext), cyl, h);
  }

  SECTION("a revolved rectangle saved before #515 (a different topology from the primitive's)") {
    Solid rev, prim;
    REQUIRE(brep::Revolve(XzProfile({{0, 0}, {4, 0}, {4, 9}, {0, 9}}), Vec3{0, 0, 0}, Vec3{0, 0, 1}, kTwoPiTest,
                          &rev, &why));
    REQUIRE(brep::MakeCylinder(World(), 4.0, 9.0, &prim, &why));
    RequireSameCutsAsPrimitive(WithoutRecipe(rev), prim, 9.0);
  }

  SECTION("a revolved right triangle saved before #515: a cone with an apex") {
    Solid rev, prim;
    REQUIRE(brep::Revolve(XzProfile({{0, 0}, {5, 0}, {0, 12}}), Vec3{0, 0, 0}, Vec3{0, 0, 1}, kTwoPiTest, &rev,
                          &why));
    REQUIRE(brep::MakeCone(World(), 5.0, 0.0, 12.0, &prim, &why));
    RequireSameCutsAsPrimitive(WithoutRecipe(rev), prim, 12.0);
  }

  SECTION("a loft of three equal coaxial circles: NURBS faces, still a cylinder") {
    Solid loft, prim;
    REQUIRE(brep::Loft({CircleProfile(World(), 5.0), CircleProfile(PlaneAlong(World(), 4.0), 5.0),
                        CircleProfile(PlaneAlong(World(), 8.0), 5.0)},
                       &loft, &why));
    REQUIRE(loft.recipe.kind == brep::PrimitiveKind::None);
    REQUIRE(brep::MakeCylinder(World(), 5.0, 8.0, &prim, &why));
    RequireSameCutsAsPrimitive(loft, prim, 8.0);
  }

  SECTION("a circle swept along a straight path") {
    Solid swept;
    REQUIRE(brep::Sweep(CircleProfile(World(), r), LinePath(Vec3{0, 0, 0}, Vec3{0, 0, h}), brep::SweepOptions{},
                        &swept, &why));
    REQUIRE(swept.recipe.kind == brep::PrimitiveKind::None);
    RequireSameCutsAsPrimitive(swept, cyl, h);
  }

  SECTION("look-alikes are still refused: a stepped shaft, a twisted loft, a three-circle barrel") {
    Solid shaft;
    REQUIRE(brep::Revolve(XzProfile({{0, 0}, {4, 0}, {4, 3}, {2, 3}, {2, 9}, {0, 9}}), Vec3{0, 0, 0},
                          Vec3{0, 0, 1}, kTwoPiTest, &shaft, &why));
    Solid a, b;
    REQUIRE_FALSE(brep::Slice(shaft, Vec3{0, 0, 5}, Vec3{0, 0, 1}, brep::SliceKeep::Both, &a, &b, &why));
    REQUIRE(why == Problem::SliceCutCrossesCurvedFace);  // #518 renamed this refusal

    ucs::Ucs down;
    REQUIRE(ucs::FromNormal(Vec3{0, 0, 8}, Vec3{0, 0, -1}, &down));
    Solid twisted;
    REQUIRE(brep::Loft({CircleProfile(World(), 5.0), CircleProfile(down, 5.0)}, &twisted, &why));
    REQUIRE_FALSE(brep::Slice(twisted, Vec3{0, 0, 4}, Vec3{0, 0, 1}, brep::SliceKeep::Both, &a, &b, &why));
    REQUIRE(why == Problem::SliceCutCrossesCurvedFace);  // #518 renamed this refusal

    Solid barrel;
    REQUIRE(brep::Loft({CircleProfile(World(), 5.0), CircleProfile(PlaneAlong(World(), 4.0), 7.0),
                        CircleProfile(PlaneAlong(World(), 8.0), 5.0)},
                       &barrel, &why));
    REQUIRE_FALSE(brep::Slice(barrel, Vec3{0, 0, 2}, Vec3{0, 0, 1}, brep::SliceKeep::Both, &a, &b, &why));
    REQUIRE(why == Problem::SliceCutCrossesCurvedFace);  // #518 renamed this refusal
  }
}

TEST_CASE("A recipe that does not describe its solid is not used to cut it", "[brep][issue515][recognise]") {
  Problem why = Problem::Ok;
  Solid cyl;
  REQUIRE(brep::MakeCylinder(World(), 30.0, 50.0, &cyl, &why));

  // What a damaged document JSON payload frame looks like: the recipe says the cylinder stands 100 units away.
  Solid moved = cyl;
  moved.recipe.frame.origin.x += 100.0;

  Solid a, b;
  REQUIRE(brep::Slice(moved, Vec3{0, 0, 20}, Vec3{0, 0, 1}, brep::SliceKeep::Both, &a, &b, &why));
  // The pieces come from the GEOMETRY: under the solid, not 100 units off.
  const brep::Bounds whole = brep::ComputeBounds(cyl);
  for (const Solid* piece : {&a, &b}) {
    const brep::Bounds pb = brep::ComputeBounds(*piece);
    REQUIRE(pb.mn.x >= whole.mn.x - 1e-6);
    REQUIRE(pb.mx.x <= whole.mx.x + 1e-6);
  }
  REQUIRE(brep::ComputeMassProperties(a).volume + brep::ComputeMassProperties(b).volume ==
          Approx(brep::ComputeMassProperties(cyl).volume).epsilon(1e-9));

  SECTION("and the section outline is where the solid is") {
    ucs::Ucs plane;
    brep::Path loop;
    REQUIRE(brep::SectionLoop(moved, Vec3{0, 0, 20}, Vec3{0, 0, 1}, &plane, &loop, &why));
    const Vec3 start = ucs::PlaneToWorld(plane, loop.start);
    REQUIRE(std::hypot(start.x, start.y) == Approx(30.0).epsilon(1e-9));
  }
}

// ---------------------------------------------------------------------------
// GitHub issue #519: a loft whose side strips are flat stores them as Plane faces.
// ---------------------------------------------------------------------------

TEST_CASE("A loft between similar parallel polygons has flat side faces and sections as the frustum",
          "[brep][issue519]") {
  Problem why = Problem::Ok;
  auto square = [](const ucs::Ucs& plane, double half) {
    return PolyProfile(plane, {{-half, -half}, {half, -half}, {half, half}, {-half, half}});
  };

  // The issue's loft: a 60 x 60 square at z -25 to a 30 x 30 square at z 25.
  Solid loft;
  REQUIRE(brep::Loft({square(PlaneAlong(World(), -25.0), 30.0), square(PlaneAlong(World(), 25.0), 15.0)}, &loft,
                     &why));
  REQUIRE(CountFaces(loft, brep::SurfaceKind::Plane) == 6);
  REQUIRE(CountFaces(loft, brep::SurfaceKind::Nurbs) == 0);

  // PYRAMID's corners sit on its frame's axes, so the same frustum is a 4-sided pyramid turned 45 degrees.
  ucs::Ucs turned = PlaneAlong(World(), -25.0);
  turned.xAxis = ray3d::Normalize(Vec3{1, 1, 0});
  turned.yAxis = ray3d::Normalize(Vec3{-1, 1, 0});
  Solid pyramid;
  REQUIRE(brep::MakePyramid(turned, 4, 30.0 * std::sqrt(2.0), 15.0 * std::sqrt(2.0), 50.0, &pyramid, &why));

  SECTION("volume and area are the frustum's") {
    const brep::MassProperties ml = brep::ComputeMassProperties(loft);
    const brep::MassProperties mp = brep::ComputeMassProperties(pyramid);
    const double slant = std::sqrt(15.0 * 15.0 + 50.0 * 50.0);
    REQUIRE(ml.volume == Approx(105000.0).epsilon(1e-12));
    REQUIRE(ml.surfaceArea == Approx(3600.0 + 900.0 + 4.0 * 45.0 * slant).epsilon(1e-12));
    REQUIRE(ml.volume == Approx(mp.volume).epsilon(1e-12));
    REQUIRE(ml.surfaceArea == Approx(mp.surfaceArea).epsilon(1e-12));
  }

  SECTION("SECTION matches the pyramid frustum at three planes, corner for corner") {
    const std::vector<std::pair<Vec3, Vec3>> planes = {
        {Vec3{0, 0, 0}, Vec3{0, 0, 1}},                          // horizontal: a 45 x 45 square
        {Vec3{0, 0, 0}, Vec3{0, 1, 0}},                          // vertical: a trapezoid
        {Vec3{0, 0, 0}, ray3d::Normalize(Vec3{0, -1, 1})},       // 45 degrees
    };
    for (const auto& pl : planes) {
      ucs::Ucs aPlane, bPlane;
      brep::Path a, b;
      REQUIRE(brep::SectionLoop(loft, pl.first, pl.second, &aPlane, &a, &why));
      REQUIRE(brep::SectionLoop(pyramid, pl.first, pl.second, &bPlane, &b, &why));
      RequireCorners(SectionCornersWorld(aPlane, a), SectionCornersWorld(bPlane, b));
      REQUIRE(PathArea(a) == Approx(PathArea(b)).epsilon(1e-12));
    }
    ucs::Ucs hp;
    brep::Path h;
    REQUIRE(brep::SectionLoop(loft, Vec3{0, 0, 0}, Vec3{0, 0, 1}, &hp, &h, &why));
    REQUIRE(PathArea(h) == Approx(45.0 * 45.0).epsilon(1e-12));
  }

  SECTION("a rotated top profile twists the sides: they stay freeform") {
    const ucs::Ucs top = PlaneAlong(World(), 25.0);
    const double c = std::cos(0.3), s = std::sin(0.3);
    std::vector<ucs::Point2D> pts;
    for (const ucs::Point2D& q : std::vector<ucs::Point2D>{{-15, -15}, {15, -15}, {15, 15}, {-15, 15}})
      pts.push_back({c * q.x - s * q.y, s * q.x + c * q.y});
    Solid twisted;
    REQUIRE(brep::Loft({square(PlaneAlong(World(), -25.0), 30.0), PolyProfile(top, pts)}, &twisted, &why));
    REQUIRE(CountFaces(twisted, brep::SurfaceKind::Nurbs) == 4);
    REQUIRE(CountFaces(twisted, brep::SurfaceKind::Plane) == 2);
  }

  SECTION("a rectangle over a square: not similar, but every side strip is flat, so every face is planar") {
    Solid rect;
    REQUIRE(brep::Loft({square(PlaneAlong(World(), -25.0), 30.0),
                        PolyProfile(PlaneAlong(World(), 25.0), {{-15, -5}, {15, -5}, {15, 5}, {-15, 5}})},
                       &rect, &why));
    REQUIRE(CountFaces(rect, brep::SurfaceKind::Plane) == 6);
    // Frustum-like prismatoid: V = h/6 (A0 + 4 Am + A1), Am the mid-height 45 x 35 rectangle.
    REQUIRE(brep::ComputeMassProperties(rect).volume ==
            Approx(50.0 / 6.0 * (3600.0 + 4.0 * 45.0 * 35.0 + 300.0)).epsilon(1e-12));
  }

  SECTION("a top profile turned half a turn makes bow-tie strips: they stay freeform") {
    // Every corner of such a strip lies in one plane, but the strip crosses itself, so it is not a
    // face. Found by the final review on #533.
    Solid bow;
    REQUIRE(brep::Loft({square(PlaneAlong(World(), -25.0), 30.0),
                        PolyProfile(PlaneAlong(World(), 25.0), {{15, 15}, {-15, 15}, {-15, -15}, {15, -15}})},
                       &bow, &why));
    REQUIRE(CountFaces(bow, brep::SurfaceKind::Nurbs) == 4);
  }

  SECTION("a non-similar top profile whose edges are not parallel stays freeform") {
    // A kite on top: no side strip has parallel ring edges, so none is flat.
    Solid kite;
    REQUIRE(brep::Loft({square(PlaneAlong(World(), -25.0), 30.0),
                        PolyProfile(PlaneAlong(World(), 25.0), {{0, -20}, {10, 0}, {0, 10}, {-10, 0}})},
                       &kite, &why));
    REQUIRE(CountFaces(kite, brep::SurfaceKind::Nurbs) == 4);
  }

  SECTION("at survey magnitude on a tilted frame: still flat, and sections as the frustum within 0.002 ft") {
    const ucs::Ucs base = TiltedAt(2.196e6, 1.4e6, 250.0);
    Solid far;
    REQUIRE(brep::Loft({square(base, 30.0), square(PlaneAlong(base, 50.0), 15.0)}, &far, &why));
    REQUIRE(CountFaces(far, brep::SurfaceKind::Plane) == 6);
    REQUIRE(brep::ComputeMassProperties(far).volume == Approx(105000.0).epsilon(1e-9));
    const Vec3 mid = ucs::UcsToWorld(base, Vec3{0, 0, 25});
    ucs::Ucs hp;
    brep::Path h;
    REQUIRE(brep::SectionLoop(far, mid, base.zAxis, &hp, &h, &why));
    RequireCorners(SectionCornersWorld(hp, h),
                   {ucs::UcsToWorld(base, Vec3{-22.5, -22.5, 25}), ucs::UcsToWorld(base, Vec3{22.5, -22.5, 25}),
                    ucs::UcsToWorld(base, Vec3{22.5, 22.5, 25}), ucs::UcsToWorld(base, Vec3{-22.5, 22.5, 25})});
  }
}

// ---------------------------------------------------------------------------
// GitHub issue #520: a sphere sections as a circle, and a torus cut square to its axis as a ring.
// ---------------------------------------------------------------------------

namespace {

struct SectionCircle {
  ucs::Point2D centre{};
  double radius = 0.0;
  double signedSweep = 0.0;  // +2pi for a circle wound CCW about the section normal, -2pi for a hole
};

/// The circle a two-arc closed \ref Path describes, in the section plane's own 2D coordinates.
SectionCircle CircleOf(const brep::Path& p) {
  REQUIRE(p.closed);
  REQUIRE(p.segs.size() == 2);
  REQUIRE(std::fabs(std::fabs(p.segs[0].sweep) - kPi) < 1e-9);
  REQUIRE(std::fabs(std::fabs(p.segs[1].sweep) - kPi) < 1e-9);
  const ucs::Point2D a = p.start;
  const ucs::Point2D b = p.segs[0].end;
  SectionCircle c;
  c.centre = {0.5 * (a.x + b.x), 0.5 * (a.y + b.y)};
  c.radius = 0.5 * std::hypot(b.x - a.x, b.y - a.y);
  c.signedSweep = p.segs[0].sweep + p.segs[1].sweep;
  return c;
}

} // namespace

TEST_CASE("A sphere sections as a circle and slices into two caps", "[brep][issue520]") {
  Problem why = Problem::Ok;
  ucs::Ucs plane;
  brep::Path loop;
  Solid above, below;
  const double R = 30.0;
  Solid sphere;
  REQUIRE(brep::MakeSphere(World(), R, &sphere, &why));

  SECTION("through the centre: a circle of the sphere's own radius, and two hemispheres") {
    REQUIRE(brep::SectionLoop(sphere, Vec3{0, 0, 0}, Vec3{0, 0, 1}, &plane, &loop, &why));
    const SectionCircle c = CircleOf(loop);
    REQUIRE(c.radius == Approx(R).epsilon(1e-12));
    REQUIRE(std::hypot(c.centre.x, c.centre.y) == Approx(0.0).margin(1e-9));
    REQUIRE(c.signedSweep == Approx(kTwoPiTest).epsilon(1e-12));  // an outer outline winds CCW

    REQUIRE(brep::Slice(sphere, Vec3{0, 0, 0}, Vec3{0, 0, 1}, brep::SliceKeep::Both, &above, &below, &why));
    const double hemisphere = 2.0 / 3.0 * kPi * R * R * R;
    REQUIRE(brep::ComputeMassProperties(above).volume == Approx(hemisphere).epsilon(1e-9));
    REQUIRE(brep::ComputeMassProperties(below).volume == Approx(hemisphere).epsilon(1e-9));
    // Curved surface of a hemisphere (2 pi R^2) plus the flat disc (pi R^2).
    REQUIRE(brep::ComputeMassProperties(above).surfaceArea == Approx(3.0 * kPi * R * R).epsilon(1e-9));
    REQUIRE(MeshVolume(above, Vec3{}) == Approx(hemisphere).epsilon(1e-3));
  }

  SECTION("off centre: radius sqrt(R^2 - d^2), and the cap volume formula") {
    const double d = 18.0;
    REQUIRE(brep::SectionLoop(sphere, Vec3{0, 0, d}, Vec3{0, 0, 1}, &plane, &loop, &why));
    REQUIRE(CircleOf(loop).radius == Approx(std::sqrt(R * R - d * d)).epsilon(1e-12));  // 24

    REQUIRE(brep::Slice(sphere, Vec3{0, 0, d}, Vec3{0, 0, 1}, brep::SliceKeep::Both, &above, &below, &why));
    const double h = R - d;  // cap height
    const double cap = kPi * h * h * (3.0 * R - h) / 3.0;
    REQUIRE(brep::ComputeMassProperties(above).volume == Approx(cap).epsilon(1e-9));
    REQUIRE(brep::ComputeMassProperties(below).volume ==
            Approx(4.0 / 3.0 * kPi * R * R * R - cap).epsilon(1e-9));
  }

  SECTION("a tilted plane is the same answer: the section is square to the plane, not to the world") {
    const Vec3 n = ray3d::Normalize(Vec3{1, -2, 2});
    const double d = 12.0;
    REQUIRE(brep::SectionLoop(sphere, ray3d::Scale(n, d), n, &plane, &loop, &why));
    REQUIRE(CircleOf(loop).radius == Approx(std::sqrt(R * R - d * d)).epsilon(1e-9));
    REQUIRE(brep::Slice(sphere, ray3d::Scale(n, d), n, brep::SliceKeep::Both, &above, &below, &why));
    const double h = R - d;
    REQUIRE(brep::ComputeMassProperties(above).volume ==
            Approx(kPi * h * h * (3.0 * R - h) / 3.0).epsilon(1e-9));
  }

  SECTION("a plane that misses the sphere, or touches it, says so") {
    REQUIRE_FALSE(brep::SectionLoop(sphere, Vec3{0, 0, R}, Vec3{0, 0, 1}, &plane, &loop, &why));
    REQUIRE(why == Problem::SlicePlaneMissesSolid);
    REQUIRE_FALSE(brep::SectionLoop(sphere, Vec3{0, 0, 40}, Vec3{0, 0, 1}, &plane, &loop, &why));
    REQUIRE(why == Problem::SlicePlaneMissesSolid);
  }

  SECTION("at survey magnitude on a tilted frame: the circle within 0.002 ft") {
    const ucs::Ucs base = TiltedAt(2.196e6, 1.4e6, 250.0);
    Solid far;
    REQUIRE(brep::MakeSphere(base, R, &far, &why));
    const double d = 10.0;
    const Vec3 at = ucs::UcsToWorld(base, Vec3{0, 0, d});
    REQUIRE(brep::SectionLoop(far, at, base.zAxis, &plane, &loop, &why));
    const SectionCircle c = CircleOf(loop);
    REQUIRE(c.radius == Approx(std::sqrt(R * R - d * d)).margin(0.002));
    // The circle is centred on the foot of the perpendicular from the sphere's centre.
    const Vec3 centreWorld = ucs::PlaneToWorld(plane, c.centre);
    REQUIRE(ray3d::Length(ray3d::Sub(centreWorld, at)) <= 0.002);
    REQUIRE(brep::ComputeMassProperties(far).volume == Approx(4.0 / 3.0 * kPi * R * R * R).epsilon(1e-9));
  }
}

TEST_CASE("A torus cut square to its axis sections as a ring", "[brep][issue520]") {
  Problem why = Problem::Ok;
  ucs::Ucs plane;
  brep::Path loop;
  std::vector<brep::Path> loops;
  Solid above, below;
  const double R = 20.0, r = 5.0;
  Solid torus;
  REQUIRE(brep::MakeTorus(World(), R, r, &torus, &why));
  const double whole = brep::ComputeMassProperties(torus).volume;
  REQUIRE(whole == Approx(2.0 * kPi * kPi * R * r * r).epsilon(1e-9));

  SECTION("through the centre: circles of R + r and R - r, the hole wound the other way") {
    REQUIRE(brep::SectionOutlines(torus, Vec3{0, 0, 0}, Vec3{0, 0, 1}, &plane, &loops, &why));
    REQUIRE(loops.size() == 2);
    const SectionCircle outer = CircleOf(loops[0]);
    const SectionCircle hole = CircleOf(loops[1]);
    REQUIRE(outer.radius == Approx(R + r).epsilon(1e-12));
    REQUIRE(hole.radius == Approx(R - r).epsilon(1e-12));
    REQUIRE(outer.signedSweep == Approx(kTwoPiTest).epsilon(1e-12));   // outer: counter-clockwise
    REQUIRE(hole.signedSweep == Approx(-kTwoPiTest).epsilon(1e-12));   // hole: clockwise
    REQUIRE(std::hypot(outer.centre.x, outer.centre.y) == Approx(0.0).margin(1e-9));
    REQUIRE(std::hypot(hole.centre.x, hole.centre.y) == Approx(0.0).margin(1e-9));

    // The single-outline entry point says which of the two ways there is more than one.
    REQUIRE_FALSE(brep::SectionLoop(torus, Vec3{0, 0, 0}, Vec3{0, 0, 1}, &plane, &loop, &why));
    REQUIRE(why == Problem::SectionHasHole);

    REQUIRE(brep::Slice(torus, Vec3{0, 0, 0}, Vec3{0, 0, 1}, brep::SliceKeep::Both, &above, &below, &why));
    REQUIRE(brep::ComputeMassProperties(above).volume == Approx(0.5 * whole).epsilon(1e-9));
    REQUIRE(brep::ComputeMassProperties(below).volume == Approx(0.5 * whole).epsilon(1e-9));
    REQUIRE(MeshVolume(above, Vec3{}) == Approx(0.5 * whole).epsilon(1e-2));
  }

  SECTION("off centre: R +/- sqrt(r^2 - d^2), and the pieces still add up") {
    const double d = 3.0;
    const double w = std::sqrt(r * r - d * d);  // 4
    REQUIRE(brep::SectionOutlines(torus, Vec3{0, 0, d}, Vec3{0, 0, 1}, &plane, &loops, &why));
    REQUIRE(loops.size() == 2);
    REQUIRE(CircleOf(loops[0]).radius == Approx(R + w).epsilon(1e-12));
    REQUIRE(CircleOf(loops[1]).radius == Approx(R - w).epsilon(1e-12));

    REQUIRE(brep::Slice(torus, Vec3{0, 0, d}, Vec3{0, 0, 1}, brep::SliceKeep::Both, &above, &below, &why));
    const double va = brep::ComputeMassProperties(above).volume;
    const double vb = brep::ComputeMassProperties(below).volume;
    REQUIRE(va + vb == Approx(whole).epsilon(1e-9));
    REQUIRE(va < vb);  // the plane is above the centre, so the upper piece is the smaller one
  }

  SECTION("every other torus cut says what kind of cut it is") {
    // Not `Vec3{1, 0, 0}` any more: that plane contains the axis, and its section is two circles
    // ([torusaxis]). What is left here is the genuinely quartic set — tilted, and parallel to the
    // axis but beside it.
    for (const Vec3& n : {ray3d::Normalize(Vec3{1, 0, 1}), ray3d::Normalize(Vec3{0, 1, 4})}) {
      REQUIRE_FALSE(brep::Slice(torus, Vec3{0, 0, 0}, n, brep::SliceKeep::Both, &above, &below, &why));
      INFO(brep::ProblemText(why));
      REQUIRE(why == Problem::SliceCutTorusCurve);
      REQUIRE_FALSE(brep::SectionOutlines(torus, Vec3{0, 0, 0}, n, &plane, &loops, &why));
      REQUIRE(why == Problem::SliceCutTorusCurve);
    }
    // Parallel to the axis but beside it: the section is a quartic, not two circles.
    REQUIRE_FALSE(brep::Slice(torus, Vec3{6, 0, 0}, Vec3{1, 0, 0}, brep::SliceKeep::Both, &above, &below, &why));
    REQUIRE(why == Problem::SliceCutTorusCurve);
    REQUIRE(std::string(brep::ProblemText(Problem::SliceCutTorusCurve)).find("torus") != std::string::npos);
  }

  SECTION("a plane square to the axis but clear of the tube misses it") {
    REQUIRE_FALSE(brep::Slice(torus, Vec3{0, 0, r}, Vec3{0, 0, 1}, brep::SliceKeep::Both, &above, &below, &why));
    REQUIRE(why == Problem::SlicePlaneMissesSolid);
    REQUIRE_FALSE(brep::Slice(torus, Vec3{0, 0, 9}, Vec3{0, 0, 1}, brep::SliceKeep::Both, &above, &below, &why));
    REQUIRE(why == Problem::SlicePlaneMissesSolid);
  }

  SECTION("at survey magnitude on a tilted frame: both circles within 0.002 ft") {
    const ucs::Ucs base = TiltedAt(2.196e6, 1.4e6, 250.0);
    Solid far;
    REQUIRE(brep::MakeTorus(base, R, r, &far, &why));
    REQUIRE(brep::SectionOutlines(far, base.origin, base.zAxis, &plane, &loops, &why));
    REQUIRE(loops.size() == 2);
    REQUIRE(CircleOf(loops[0]).radius == Approx(R + r).margin(0.002));
    REQUIRE(CircleOf(loops[1]).radius == Approx(R - r).margin(0.002));
    for (const brep::Path& p : loops) {
      const Vec3 centreWorld = ucs::PlaneToWorld(plane, CircleOf(p).centre);
      REQUIRE(ray3d::Length(ray3d::Sub(centreWorld, base.origin)) <= 0.002);
    }
  }
}

TEST_CASE("A round recipe that does not describe its solid is not used to cut it", "[brep][issue520]") {
  // The #526 rule, extended to the round primitives these builders rebuild from: a recipe whose
  // primitive is a different shape must not place the cut. Found by the final review on #541.
  Problem why = Problem::Ok;
  Solid a, b;

  Solid sphere;
  REQUIRE(brep::MakeSphere(World(), 30.0, &sphere, &why));
  Solid movedSphere = sphere;
  movedSphere.recipe.frame.origin.x += 100.0;  // what a damaged document JSON payload frame looks like
  REQUIRE_FALSE(brep::Slice(movedSphere, Vec3{0, 0, 0}, Vec3{0, 0, 1}, brep::SliceKeep::Both, &a, &b, &why));
  REQUIRE(why == Problem::SliceCutCrossesCurvedFace);  // refused, not cut 100 feet away

  Solid torus;
  REQUIRE(brep::MakeTorus(World(), 20.0, 5.0, &torus, &why));
  Solid wrongTorus = torus;
  wrongTorus.recipe.radius2 = 2.0;  // a tube the solid does not have
  REQUIRE_FALSE(brep::Slice(wrongTorus, Vec3{0, 0, 0}, Vec3{0, 0, 1}, brep::SliceKeep::Both, &a, &b, &why));
  REQUIRE(why == Problem::SliceCutCrossesCurvedFace);

  // A torus whose tube is as wide as its ring has no ring-shaped cut at all.
  Solid fat;
  REQUIRE(brep::MakeTorus(World(), 6.0, 9.0, &fat, &why));
  REQUIRE_FALSE(brep::ComputeMassProperties(fat).valid);  // self-intersecting: no measured shape to vet
  REQUIRE_FALSE(brep::Slice(fat, Vec3{0, 0, 0}, Vec3{0, 0, 1}, brep::SliceKeep::Both, &a, &b, &why));
  REQUIRE(why == Problem::SliceCutTorusCurve);
}

TEST_CASE("SectionOutlines returns what SectionLoop returns when there is one outline",
          "[brep][issue520]") {
  Problem why = Problem::Ok;
  ucs::Ucs planeA, planeB;
  brep::Path one;
  std::vector<brep::Path> many;
  Solid box;
  REQUIRE(brep::MakeBox(World(), 30.0, 20.0, 12.0, &box, &why));
  REQUIRE(brep::SectionLoop(box, Vec3{0, 0, 6}, Vec3{0, 0, 1}, &planeA, &one, &why));
  REQUIRE(brep::SectionOutlines(box, Vec3{0, 0, 6}, Vec3{0, 0, 1}, &planeB, &many, &why));
  REQUIRE(many.size() == 1);
  REQUIRE(many[0].segs.size() == one.segs.size());
  REQUIRE(many[0].start.x == Approx(one.start.x));
  REQUIRE(many[0].start.y == Approx(one.start.y));
  REQUIRE(PathArea(many[0]) == Approx(PathArea(one)));

  // A refusal is the same refusal through both, and neither writes anything.
  Solid sph;
  REQUIRE(brep::MakeSphere(World(), 5.0, &sph, &why));
  REQUIRE_FALSE(brep::SectionOutlines(sph, Vec3{0, 0, 8}, Vec3{0, 0, 1}, &planeB, &many, &why));
  REQUIRE(why == Problem::SlicePlaneMissesSolid);
  REQUIRE_FALSE(brep::SectionLoop(sph, Vec3{0, 0, 8}, Vec3{0, 0, 1}, &planeA, &one, &why));
  REQUIRE(why == Problem::SlicePlaneMissesSolid);
}

// ---------------------------------------------------------------------------
// Section coverage for the primitives that had no section test of their own — the WEDGE, the
// PYRAMID and the POLYSOLID (2026-09-22 sweep of every 3D object, at the user's request).
// ---------------------------------------------------------------------------

TEST_CASE("A wedge sections to the rectangle and the triangle its own shape gives",
          "[brep][req335][sectioncoverage]") {
  Problem why = Problem::Ok;
  ucs::Ucs plane;
  brep::Path loop;
  // Full height at x = -50, falling to zero at x = +50; 70 deep; 50 tall from z = 0.
  Solid wedge;
  REQUIRE(brep::MakeWedge(World(), 100.0, 70.0, 50.0, &wedge, &why));

  SECTION("cut level at mid-height: a rectangle half as long, because the top slopes") {
    REQUIRE(brep::SectionLoop(wedge, Vec3{0, 0, 25}, Vec3{0, 0, 1}, &plane, &loop, &why));
    RequireCorners(SectionCornersWorld(plane, loop),
                   {{-50, -35, 25}, {0, -35, 25}, {0, 35, 25}, {-50, 35, 25}});
    REQUIRE(std::fabs(PathArea(loop)) == Approx(50.0 * 70.0).epsilon(1e-12));
  }

  SECTION("cut down its length: the right triangle that IS a wedge") {
    REQUIRE(brep::SectionLoop(wedge, Vec3{0, 0, 0}, Vec3{0, 1, 0}, &plane, &loop, &why));
    RequireCorners(SectionCornersWorld(plane, loop), {{-50, 0, 0}, {50, 0, 0}, {-50, 0, 50}});
    REQUIRE(std::fabs(PathArea(loop)) == Approx(0.5 * 100.0 * 50.0).epsilon(1e-12));
  }

  SECTION("cut across it: the full rectangle") {
    REQUIRE(brep::SectionLoop(wedge, Vec3{-25, 0, 0}, Vec3{1, 0, 0}, &plane, &loop, &why));
    // At x = -25 the sloping top is three quarters of the way up: 37.5.
    REQUIRE(std::fabs(PathArea(loop)) == Approx(70.0 * 37.5).epsilon(1e-12));
  }
}

TEST_CASE("A pyramid frustum sections to the square at that height", "[brep][req335][sectioncoverage]") {
  Problem why = Problem::Ok;
  ucs::Ucs plane;
  brep::Path loop;
  // Four sides, circumradius 30 at the base, 15 at the top, 50 tall. PYRAMID's corners sit on its
  // frame's axes, so the square at any height is a diamond in world XY.
  Solid pyr;
  REQUIRE(brep::MakePyramid(World(), 4, 30.0, 15.0, 50.0, &pyr, &why));

  SECTION("level at mid-height: circumradius 22.5, so the area is 2 R^2") {
    REQUIRE(brep::SectionLoop(pyr, Vec3{0, 0, 25}, Vec3{0, 0, 1}, &plane, &loop, &why));
    RequireCorners(SectionCornersWorld(plane, loop),
                   {{22.5, 0, 25}, {0, 22.5, 25}, {-22.5, 0, 25}, {0, -22.5, 25}});
    REQUIRE(std::fabs(PathArea(loop)) == Approx(2.0 * 22.5 * 22.5).epsilon(1e-12));
  }

  SECTION("level near the base and near the top: the sizes the taper gives") {
    REQUIRE(brep::SectionLoop(pyr, Vec3{0, 0, 10}, Vec3{0, 0, 1}, &plane, &loop, &why));
    const double r10 = 30.0 + (15.0 - 30.0) * (10.0 / 50.0);  // 27
    REQUIRE(std::fabs(PathArea(loop)) == Approx(2.0 * r10 * r10).epsilon(1e-12));
    REQUIRE(brep::SectionLoop(pyr, Vec3{0, 0, 40}, Vec3{0, 0, 1}, &plane, &loop, &why));
    const double r40 = 30.0 + (15.0 - 30.0) * (40.0 / 50.0);  // 18
    REQUIRE(std::fabs(PathArea(loop)) == Approx(2.0 * r40 * r40).epsilon(1e-12));
  }

  SECTION("cut down through two opposite corners: the trapezoid of its own profile") {
    // The plane y = 0 passes through the corners at +X and -X, so the section is base 60, top 30,
    // height 50 — the same trapezoid a CONE of those radii gives.
    REQUIRE(brep::SectionLoop(pyr, Vec3{0, 0, 0}, Vec3{0, 1, 0}, &plane, &loop, &why));
    RequireCorners(SectionCornersWorld(plane, loop),
                   {{-30, 0, 0}, {30, 0, 0}, {15, 0, 50}, {-15, 0, 50}});
    REQUIRE(std::fabs(PathArea(loop)) == Approx(0.5 * (60.0 + 30.0) * 50.0).epsilon(1e-12));
  }

  SECTION("a pointed pyramid: the triangle") {
    Solid tip;
    REQUIRE(brep::MakePyramid(World(), 4, 30.0, 0.0, 50.0, &tip, &why));
    REQUIRE(brep::SectionLoop(tip, Vec3{0, 0, 0}, Vec3{0, 1, 0}, &plane, &loop, &why));
    RequireCorners(SectionCornersWorld(plane, loop), {{-30, 0, 0}, {30, 0, 0}, {0, 0, 50}});
    REQUIRE(std::fabs(PathArea(loop)) == Approx(0.5 * 60.0 * 50.0).epsilon(1e-12));
  }
}

TEST_CASE("A polysolid wall sections across and along its run", "[brep][req335][sectioncoverage]") {
  Problem why = Problem::Ok;
  ucs::Ucs plane;
  brep::Path loop;
  // A straight wall: 10 long, 2 wide (centred on the path), 5 tall.
  brep::Path run;
  run.start = ucs::Point2D{0.0, 0.0};
  run.segs.push_back(brep::PathSeg{ucs::Point2D{10.0, 0.0}, 0.0});
  Solid wall;
  REQUIRE(brep::MakePolysolid(World(), run, 2.0, 5.0, brep::Justify::Center, &wall, &why));

  SECTION("across the wall: its 2 x 5 cross-section") {
    REQUIRE(brep::SectionLoop(wall, Vec3{5, 0, 0}, Vec3{1, 0, 0}, &plane, &loop, &why));
    REQUIRE(std::fabs(PathArea(loop)) == Approx(2.0 * 5.0).epsilon(1e-12));
  }

  SECTION("level, half way up: the wall's plan footprint") {
    REQUIRE(brep::SectionLoop(wall, Vec3{0, 0, 2.5}, Vec3{0, 0, 1}, &plane, &loop, &why));
    REQUIRE(std::fabs(PathArea(loop)) == Approx(10.0 * 2.0).epsilon(1e-12));
  }

  SECTION("along the wall, down its middle: the elevation of the run") {
    REQUIRE(brep::SectionLoop(wall, Vec3{0, 0, 0}, Vec3{0, 1, 0}, &plane, &loop, &why));
    REQUIRE(std::fabs(PathArea(loop)) == Approx(10.0 * 5.0).epsilon(1e-12));
  }
}

// ---------------------------------------------------------------------------
// GitHub issue #522: a section outline keeps only the corners the shape has.
// ---------------------------------------------------------------------------

TEST_CASE("A section through a UNION drops the vertices its internal face splits left",
          "[brep][issue522]") {
  Problem why = Problem::Ok;
  ucs::Ucs plane;
  brep::Path loop;

  // The issue's own pair: BOX 0,0,-25 100 70 50 union BOX 50,40,-25 50 50 50. MakeBox centres its
  // frame in X and Y, so those are the boxes below.
  Solid a, b;
  REQUIRE(brep::MakeBox(PlaneAlong(World(), -25.0), 100.0, 70.0, 50.0, &a, &why));
  REQUIRE(brep::MakeBox(At(50.0, 40.0, -25.0), 50.0, 50.0, 50.0, &b, &why));
  std::vector<Solid> joined;
  REQUIRE(brep::BooleanUnion(a, b, &joined, &why));
  REQUIRE(joined.size() == 1);

  SECTION("cut level at z = 0: eight corners, and the area unchanged") {
    REQUIRE(brep::SectionLoop(joined[0], Vec3{0, 0, 0}, Vec3{0, 0, 1}, &plane, &loop, &why));
    REQUIRE(loop.segs.size() == 8);
    // 7000 + 2500 - 500 overlap, the issue's own arithmetic.
    REQUIRE(std::fabs(PathArea(loop)) == Approx(9000.0).epsilon(1e-12));
    // The issue's own list, corner for corner.
    RequireCorners(SectionCornersWorld(plane, loop),
                   {{-50, -35, 0}, {50, -35, 0}, {50, 15, 0}, {75, 15, 0},
                    {75, 65, 0}, {25, 65, 0}, {25, 35, 0}, {-50, 35, 0}});
  }

  SECTION("no three consecutive corners are in a line") {
    REQUIRE(brep::SectionLoop(joined[0], Vec3{0, 0, 0}, Vec3{0, 0, 1}, &plane, &loop, &why));
    const std::vector<Vec3> c = SectionCornersWorld(plane, loop);
    const std::size_t n = c.size();
    for (std::size_t i = 0; i < n; ++i) {
      const Vec3& p0 = c[(i + n - 1) % n];
      const Vec3& p1 = c[i];
      const Vec3& p2 = c[(i + 1) % n];
      const Vec3 u = ray3d::Sub(p1, p0);
      const Vec3 v = ray3d::Sub(p2, p1);
      INFO("corner " << i << " at (" << p1.x << ", " << p1.y << ")");
      REQUIRE(ray3d::Length(ray3d::Cross(u, v)) > 1e-6);
    }
  }

  SECTION("a 45 degree cut through the same union: still only its real corners") {
    const Vec3 n = ray3d::Normalize(Vec3{0, -1, 1});
    REQUIRE(brep::SectionLoop(joined[0], Vec3{0, 0, 0}, n, &plane, &loop, &why));
    const std::vector<Vec3> c = SectionCornersWorld(plane, loop);
    for (std::size_t i = 0; i < c.size(); ++i) {
      const Vec3 u = ray3d::Sub(c[i], c[(i + c.size() - 1) % c.size()]);
      const Vec3 v = ray3d::Sub(c[(i + 1) % c.size()], c[i]);
      INFO("corner " << i);
      REQUIRE(ray3d::Length(ray3d::Cross(u, v)) > 1e-6);
    }
  }

  SECTION("a single box still sections to four") {
    REQUIRE(brep::SectionLoop(a, Vec3{0, 0, 0}, Vec3{0, 0, 1}, &plane, &loop, &why));
    REQUIRE(loop.segs.size() == 4);
    REQUIRE(std::fabs(PathArea(loop)) == Approx(7000.0).epsilon(1e-12));
  }
}

TEST_CASE("An outline whose corners are all real keeps every one", "[brep][issue522]") {
  Problem why = Problem::Ok;
  ucs::Ucs plane;
  brep::Path loop;

  SECTION("a 6-sided pyramid section keeps its six corners") {
    Solid hex;
    REQUIRE(brep::MakePyramid(World(), 6, 20.0, 10.0, 30.0, &hex, &why));
    REQUIRE(brep::SectionLoop(hex, Vec3{0, 0, 15}, Vec3{0, 0, 1}, &plane, &loop, &why));
    REQUIRE(loop.segs.size() == 6);
  }

  SECTION("a cylinder's circle keeps both arcs — an arc endpoint is never dropped") {
    Solid cyl;
    REQUIRE(brep::MakeCylinder(World(), 12.0, 20.0, &cyl, &why));
    REQUIRE(brep::SectionLoop(cyl, Vec3{0, 0, 10}, Vec3{0, 0, 1}, &plane, &loop, &why));
    REQUIRE(loop.segs.size() == 2);
    REQUIRE(std::fabs(loop.segs[0].sweep) == Approx(kPi).epsilon(1e-12));
    REQUIRE(std::fabs(loop.segs[1].sweep) == Approx(kPi).epsilon(1e-12));
  }

  SECTION("a wedge's triangle keeps its three") {
    Solid wedge;
    REQUIRE(brep::MakeWedge(World(), 40.0, 20.0, 30.0, &wedge, &why));
    REQUIRE(brep::SectionLoop(wedge, Vec3{0, 0, 0}, Vec3{0, 1, 0}, &plane, &loop, &why));
    REQUIRE(loop.segs.size() == 3);
  }

  SECTION("a ring section keeps both of its outlines whole") {
    Solid torus;
    REQUIRE(brep::MakeTorus(World(), 20.0, 5.0, &torus, &why));
    std::vector<brep::Path> loops;
    REQUIRE(brep::SectionOutlines(torus, Vec3{0, 0, 0}, Vec3{0, 0, 1}, &plane, &loops, &why));
    REQUIRE(loops.size() == 2);
    REQUIRE(loops[0].segs.size() == 2);
    REQUIRE(loops[1].segs.size() == 2);
  }
}

// ---------------------------------------------------------------------------
// GitHub issue #531: a tilted cut of a cylinder or cone is one closed ellipse.
// ---------------------------------------------------------------------------

TEST_CASE("A tilted cut of a cylinder sections as the ellipse it is", "[brep][issue531]") {
  Problem why = Problem::Ok;
  ucs::Ucs plane;
  brep::SectionEllipse el;
  const double r = 30.0;
  // Tall enough that a 45-degree cut through the middle stays between the caps.
  Solid cyl;
  REQUIRE(brep::MakeCylinder(PlaneAlong(World(), -100.0), r, 200.0, &cyl, &why));

  SECTION("45 degrees: semi-minor r, semi-major r / cos 45, centred on the axis") {
    const Vec3 n = ray3d::Normalize(Vec3{0, -1, 1});
    REQUIRE(brep::SectionEllipseOutline(cyl, Vec3{0, 0, 0}, n, &plane, &el, &why));
    REQUIRE(el.valid);
    REQUIRE(el.minorSemi == Approx(r).epsilon(1e-9));
    REQUIRE(el.majorSemi == Approx(r / std::cos(kPi / 4.0)).epsilon(1e-9));
    REQUIRE(ray3d::Length(ray3d::Sub(el.centre, Vec3{0, 0, 0})) <= 1e-9);
    // The ellipse lies in the caller's own plane, and its major axis lies in it too.
    REQUIRE(std::fabs(ray3d::Dot(el.normal, n)) == Approx(1.0).epsilon(1e-9));
    REQUIRE(std::fabs(ray3d::Dot(el.majorDir, n)) == Approx(0.0).margin(1e-9));
    REQUIRE(ray3d::Length(el.majorDir) == Approx(1.0).epsilon(1e-9));
  }

  SECTION("a gentler tilt is a rounder ellipse, and the minor axis never changes") {
    for (const double deg : {15.0, 30.0, 60.0}) {
      const double rad = deg * kPi / 180.0;
      const Vec3 n = ray3d::Normalize(Vec3{0, -std::sin(rad), std::cos(rad)});
      REQUIRE(brep::SectionEllipseOutline(cyl, Vec3{0, 0, 0}, n, &plane, &el, &why));
      INFO(deg << " degrees");
      REQUIRE(el.minorSemi == Approx(r).epsilon(1e-9));
      REQUIRE(el.majorSemi == Approx(r / std::cos(rad)).epsilon(1e-9));
    }
  }

  SECTION("off the axis: the ellipse is the same shape, centred where the plane crosses") {
    const Vec3 n = ray3d::Normalize(Vec3{0, -1, 1});
    REQUIRE(brep::SectionEllipseOutline(cyl, Vec3{0, 0, 40.0}, n, &plane, &el, &why));
    REQUIRE(el.majorSemi == Approx(r * std::sqrt(2.0)).epsilon(1e-9));
    REQUIRE(el.centre.z == Approx(40.0).epsilon(1e-9));
  }

  SECTION("a cut that crosses an end cap is an arc plus a chord, not one ellipse") {
    Solid shortCyl;
    REQUIRE(brep::MakeCylinder(PlaneAlong(World(), -25.0), r, 50.0, &shortCyl, &why));
    REQUIRE_FALSE(brep::SectionEllipseOutline(shortCyl, Vec3{0, 0, 0}, ray3d::Normalize(Vec3{0, -1, 1}),
                                              &plane, &el, &why));
    REQUIRE(why == Problem::SliceCutCrossesCurvedEnd);
  }

  SECTION("at survey magnitude on a tilted frame") {
    const ucs::Ucs base = TiltedAt(2.196e6, 1.4e6, 250.0);
    Solid far;
    REQUIRE(brep::MakeCylinder(base, r, 200.0, &far, &why));
    // 45 degrees to the cylinder's own axis, in its own frame.
    const Vec3 n = ray3d::Normalize(ray3d::Add(base.zAxis, ray3d::Scale(base.yAxis, -1.0)));
    const Vec3 at = ucs::UcsToWorld(base, Vec3{0, 0, 100.0});
    REQUIRE(brep::SectionEllipseOutline(far, at, n, &plane, &el, &why));
    REQUIRE(el.minorSemi == Approx(r).margin(0.002));
    REQUIRE(el.majorSemi == Approx(r * std::sqrt(2.0)).margin(0.002));
    REQUIRE(ray3d::Length(ray3d::Sub(el.centre, at)) <= 0.002);
  }
}

TEST_CASE("A tilted cut of a cone sections as an ellipse too", "[brep][issue531]") {
  Problem why = Problem::Ok;
  ucs::Ucs plane;
  brep::SectionEllipse el;
  // A shallow taper, tall enough for a gentle cut to stay on the side.
  Solid cone;
  REQUIRE(brep::MakeCone(PlaneAlong(World(), -100.0), 40.0, 20.0, 200.0, &cone, &why));

  SECTION("a gentle tilt gives an ellipse whose axes the cone's own geometry sets") {
    const double rad = 10.0 * kPi / 180.0;
    const Vec3 n = ray3d::Normalize(Vec3{0, -std::sin(rad), std::cos(rad)});
    REQUIRE(brep::SectionEllipseOutline(cone, Vec3{0, 0, 0}, n, &plane, &el, &why));
    REQUIRE(el.valid);
    // At mid-height the cone's radius is 30; a 10-degree cut is very nearly that circle, a touch
    // longer along the tilt and centred a touch off the axis.
    REQUIRE(el.minorSemi == Approx(30.0).epsilon(1e-3));
    REQUIRE(el.majorSemi > el.minorSemi);
    REQUIRE(std::fabs(ray3d::Dot(el.normal, n)) == Approx(1.0).epsilon(1e-9));
  }

  SECTION("a cut steeper than the cone's own side is not an ellipse at all") {
    REQUIRE_FALSE(brep::SectionEllipseOutline(cone, Vec3{0, 0, 0}, Vec3{0, 1, 0}, &plane, &el, &why));
    REQUIRE(why != Problem::Ok);
  }
}

// ---------------------------------------------------------------------------
// GitHub issue #520, increment 3's second half: a torus cut THROUGH its axis is two circles.
// ---------------------------------------------------------------------------

TEST_CASE("A torus cut through its axis gives two circles and two half-doughnuts",
          "[brep][issue520][torusaxis]") {
  Problem why = Problem::Ok;
  ucs::Ucs plane;
  std::vector<brep::Path> loops;
  Solid above, below;
  const double R = 20.0, r = 5.0;
  Solid torus;
  REQUIRE(brep::MakeTorus(World(), R, r, &torus, &why));
  const double whole = brep::ComputeMassProperties(torus).volume;

  SECTION("the section is two circles of the tube's own radius, one each side of the ring") {
    REQUIRE(brep::SectionOutlines(torus, Vec3{0, 0, 0}, Vec3{0, 1, 0}, &plane, &loops, &why));
    REQUIRE(loops.size() == 2);
    // Each is a full circle, drawn as two half-turn arcs like every other circular section.
    for (const brep::Path& p : loops) {
      INFO("outline with " << p.segs.size() << " segments");
      REQUIRE(p.segs.size() == 2);
      REQUIRE(std::fabs(std::fabs(p.segs[0].sweep) - kPi) < 1e-9);
      REQUIRE(std::fabs(std::fabs(p.segs[1].sweep) - kPi) < 1e-9);
    }
    // Their centres sit at +/- R along the cut plane, and each has the tube's radius.
    std::vector<Vec3> centres;
    for (const brep::Path& p : loops) {
      const Vec3 a = ucs::PlaneToWorld(plane, p.start);
      const Vec3 b = ucs::PlaneToWorld(plane, p.segs[0].end);
      REQUIRE(ray3d::Length(ray3d::Sub(a, b)) == Approx(2.0 * r).epsilon(1e-9));
      centres.push_back(ray3d::Scale(ray3d::Add(a, b), 0.5));
    }
    REQUIRE(ray3d::Length(ray3d::Sub(centres[0], centres[1])) == Approx(2.0 * R).epsilon(1e-9));
    for (const Vec3& c : centres)
      REQUIRE(std::fabs(ray3d::Length(ray3d::Sub(c, Vec3{0, 0, 0})) - R) < 1e-9);
  }

  SECTION("SLICE gives two half-doughnuts, each half the volume") {
    REQUIRE(brep::Slice(torus, Vec3{0, 0, 0}, Vec3{0, 1, 0}, brep::SliceKeep::Both, &above, &below, &why));
    const brep::MassProperties ma = brep::ComputeMassProperties(above);
    const brep::MassProperties mb = brep::ComputeMassProperties(below);
    REQUIRE(ma.valid);
    REQUIRE(mb.valid);
    REQUIRE(ma.volume == Approx(0.5 * whole).epsilon(1e-9));
    REQUIRE(mb.volume == Approx(0.5 * whole).epsilon(1e-9));
    // Each piece keeps half the tube's surface plus its two flat ends.
    REQUIRE(ma.surfaceArea ==
            Approx(0.5 * (4.0 * kPi * kPi * R * r) + 2.0 * kPi * r * r).epsilon(1e-9));
    REQUIRE(MeshVolume(above, Vec3{}) == Approx(0.5 * whole).epsilon(1e-2));
    // And the halves are on the sides the normal names.
    REQUIRE(ma.centroidValid);
    REQUIRE(ma.centroid.y > 0.0);
    REQUIRE(mb.centroid.y < 0.0);
  }

  SECTION("the single-outline entry point says there are two of them") {
    brep::Path one;
    REQUIRE_FALSE(brep::SectionLoop(torus, Vec3{0, 0, 0}, Vec3{0, 1, 0}, &plane, &one, &why));
    REQUIRE(why == Problem::SliceCutSeveralOutlines);
  }

  SECTION("beside the axis, not through it, is still a quartic and still refused") {
    REQUIRE_FALSE(brep::Slice(torus, Vec3{0, 6, 0}, Vec3{0, 1, 0}, brep::SliceKeep::Both, &above, &below, &why));
    REQUIRE(why == Problem::SliceCutTorusCurve);
    REQUIRE_FALSE(brep::SectionOutlines(torus, Vec3{0, 6, 0}, Vec3{0, 1, 0}, &plane, &loops, &why));
    REQUIRE(why == Problem::SliceCutTorusCurve);
  }

  SECTION("at survey magnitude on a tilted frame") {
    const ucs::Ucs base = TiltedAt(2.196e6, 1.4e6, 250.0);
    Solid far;
    REQUIRE(brep::MakeTorus(base, R, r, &far, &why));
    REQUIRE(brep::SectionOutlines(far, base.origin, base.yAxis, &plane, &loops, &why));
    REQUIRE(loops.size() == 2);
    for (const brep::Path& p : loops) {
      const Vec3 a = ucs::PlaneToWorld(plane, p.start);
      const Vec3 b = ucs::PlaneToWorld(plane, p.segs[0].end);
      REQUIRE(ray3d::Length(ray3d::Sub(a, b)) == Approx(2.0 * r).margin(0.002));
    }
    REQUIRE(brep::Slice(far, base.origin, base.yAxis, brep::SliceKeep::Both, &above, &below, &why));
    REQUIRE(brep::ComputeMassProperties(above).volume ==
            Approx(0.5 * 2.0 * kPi * kPi * R * r * r).epsilon(1e-9));
  }
}

namespace {

/// A point at \p t in [0, 1] along a section's elliptical arc, in world.
Vec3 EllipseArcPointAt(const brep::SectionEllipseArc& a, double t) {
  const Vec3 minorDir = ray3d::Cross(a.normal, a.majorDir);
  const double u = a.startParam + a.sweep * t;
  return ray3d::Add(a.centre, ray3d::Add(ray3d::Scale(a.majorDir, a.majorSemi * std::cos(u)),
                                         ray3d::Scale(minorDir, a.minorSemi * std::sin(u))));
}

} // namespace

// ---------------------------------------------------------------------------
// GitHub #520 follow-up: a tilted cut that runs off the end of a pipe is an elliptical ARC plus the
// chord across the cap (D-2026-09-23-b).
// ---------------------------------------------------------------------------

TEST_CASE("A tilted cut that runs off one end sections as an arc plus a chord",
          "[brep][sectionarc]") {
  Problem why = Problem::Ok;
  ucs::Ucs plane;
  brep::SectionEllipseArc arc;
  const double r = 30.0;
  // Short enough that a 45-degree cut through the middle runs off the top.
  Solid cyl;
  REQUIRE(brep::MakeCylinder(PlaneAlong(World(), -25.0), r, 50.0, &cyl, &why));

  SECTION("the arc is part of the full ellipse, and its ends are on the cap") {
    const Vec3 n = ray3d::Normalize(Vec3{0, -1, 1});
    REQUIRE(brep::SectionEllipseArcOutline(cyl, Vec3{0, 0, 15}, n, &plane, &arc, &why));
    REQUIRE(arc.valid);
    // The ellipse it is cut from is the 45-degree one: semi-minor r, semi-major r root 2.
    REQUIRE(arc.minorSemi == Approx(r).epsilon(1e-9));
    REQUIRE(arc.majorSemi == Approx(r * std::sqrt(2.0)).epsilon(1e-9));
    // Less than a whole turn, and more than nothing.
    REQUIRE(std::fabs(arc.sweep) > 1e-6);
    REQUIRE(std::fabs(arc.sweep) < kTwoPiTest - 1e-6);
    // Both ends of the chord sit ON the cap the cut ran off (z = 25), and on the cylinder's wall.
    for (const Vec3& p : {arc.chordA, arc.chordB}) {
      REQUIRE(p.z == Approx(25.0).margin(1e-6));
      REQUIRE(std::hypot(p.x, p.y) == Approx(r).epsilon(1e-9));
    }
    // And the chord's ends are the arc's own ends.
    REQUIRE(ray3d::Length(ray3d::Sub(EllipseArcPointAt(arc, 0.0), arc.chordA)) <= 1e-6);
    REQUIRE(ray3d::Length(ray3d::Sub(EllipseArcPointAt(arc, 1.0), arc.chordB)) <= 1e-6);
  }

  SECTION("every point of the arc is inside the pipe, not out past the cap") {
    const Vec3 n = ray3d::Normalize(Vec3{0, -1, 1});
    REQUIRE(brep::SectionEllipseArcOutline(cyl, Vec3{0, 0, 15}, n, &plane, &arc, &why));
    for (int i = 0; i <= 20; ++i) {
      const Vec3 p = EllipseArcPointAt(arc, static_cast<double>(i) / 20.0);
      INFO("t = " << i / 20.0 << " at z " << p.z);
      REQUIRE(p.z <= 25.0 + 1e-6);   // not above the cap it ran off
      REQUIRE(p.z >= -25.0 - 1e-6);  // nor below the other one
      REQUIRE(std::hypot(p.x, p.y) == Approx(r).epsilon(1e-6));  // on the wall
    }
  }

  SECTION("a cut that stays between the caps is a whole ellipse, and says so") {
    Solid tall;
    REQUIRE(brep::MakeCylinder(PlaneAlong(World(), -100.0), r, 200.0, &tall, &why));
    REQUIRE_FALSE(brep::SectionEllipseArcOutline(tall, Vec3{0, 0, 0}, ray3d::Normalize(Vec3{0, -1, 1}),
                                                 &plane, &arc, &why));
    REQUIRE(why == Problem::SectionEllipse);
  }

  SECTION("a cut that runs off BOTH ends is two arcs and two chords: still refused") {
    // Through the middle, a 45-degree cut spans z -30 to 30 — past both ends at +/- 25.
    REQUIRE_FALSE(brep::SectionEllipseArcOutline(cyl, Vec3{0, 0, 0}, ray3d::Normalize(Vec3{0, -1, 1}),
                                                 &plane, &arc, &why));
    REQUIRE(why == Problem::SliceCutCrossesCurvedEnd);
  }

  SECTION("a cone's tilted cut off its end, and survey magnitude") {
    Solid cone;
    REQUIRE(brep::MakeCone(PlaneAlong(World(), -25.0), 30.0, 15.0, 50.0, &cone, &why));
    REQUIRE(brep::SectionEllipseArcOutline(cone, Vec3{0, 0, 15}, ray3d::Normalize(Vec3{0, -1, 1}), &plane,
                                           &arc, &why));
    REQUIRE(arc.valid);
    REQUIRE(std::fabs(arc.sweep) < kTwoPiTest - 1e-6);

    const ucs::Ucs base = TiltedAt(2.196e6, 1.4e6, 250.0);
    Solid far;
    REQUIRE(brep::MakeCylinder(base, r, 50.0, &far, &why));
    const Vec3 n = ray3d::Normalize(ray3d::Add(base.zAxis, ray3d::Scale(base.yAxis, -1.0)));
    const Vec3 at = ucs::UcsToWorld(base, Vec3{0, 0, 40.0});
    REQUIRE(brep::SectionEllipseArcOutline(far, at, n, &plane, &arc, &why));
    REQUIRE(arc.minorSemi == Approx(r).margin(0.002));
    REQUIRE(arc.majorSemi == Approx(r * std::sqrt(2.0)).margin(0.002));
    // The chord's ends are on the far cap, in the tilted frame.
    for (const Vec3& p : {arc.chordA, arc.chordB}) {
      const Vec3 local = ucs::WorldToUcs(base, p);
      REQUIRE(local.z == Approx(50.0).margin(0.002));
    }
  }
}

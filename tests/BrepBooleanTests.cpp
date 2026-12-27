#include "BrepTestFixtures.hpp"

// ---------------------------------------------------------------------------
// Feature operations — Booleans, B1 (REQ-314 / ADR-046 increment 4, GitHub issue #147).
// ---------------------------------------------------------------------------

TEST_CASE("Booleans of two overlapping boxes match the hand-computed volumes", "[brep][req314]") {
  Problem why = Problem::Ok;
  // A: x[-5,5] y[-5,5] z[0,10].  B: x[-1,9] y[-5,5] z[4,14].  Overlap: 6 x 10 x 6 = 360.
  Solid a;
  Solid b;
  REQUIRE(brep::MakeBox(World(), 10, 10, 10, &a, &why));
  REQUIRE(brep::MakeBox(At(4, 0, 4), 10, 10, 10, &b, &why));

  std::vector<Solid> r;
  REQUIRE(brep::BooleanIntersect(a, b, &r, &why));
  REQUIRE(r.size() == 1);
  REQUIRE(brep::Validate(r[0]) == Problem::Ok);
  REQUIRE(brep::ComputeMassProperties(r[0]).volume == Approx(6.0 * 10.0 * 6.0).epsilon(1e-9));

  r.clear();
  REQUIRE(brep::BooleanUnion(a, b, &r, &why));
  REQUIRE(r.size() == 1);
  REQUIRE(brep::Validate(r[0]) == Problem::Ok);
  REQUIRE(brep::ComputeMassProperties(r[0]).volume == Approx(1000.0 + 1000.0 - 360.0).epsilon(1e-9));
  brep::Tessellation t;
  REQUIRE(brep::Tessellate(r[0], 0.05, &t, &why));
  RequireWindingMatchesNormals(t);
  REQUIRE(TessellatedVolume(t) == Approx(1640.0).epsilon(1e-6));

  r.clear();
  REQUIRE(brep::BooleanSubtract(a, b, &r, &why));
  REQUIRE(r.size() == 1);
  REQUIRE(brep::Validate(r[0]) == Problem::Ok);
  REQUIRE(brep::ComputeMassProperties(r[0]).volume == Approx(1000.0 - 360.0).epsilon(1e-9));
}

TEST_CASE("Booleans report and refuse the cases B1 does not cover", "[brep][req314]") {
  Problem why = Problem::Ok;
  Solid box;
  Solid farBox;
  Solid cyl;
  REQUIRE(brep::MakeBox(World(), 4, 4, 4, &box, &why));
  REQUIRE(brep::MakeBox(At(100, 0, 0), 4, 4, 4, &farBox, &why));
  REQUIRE(brep::MakeCylinder(World(), 3, 6, &cyl, &why));
  std::vector<Solid> r;

  SECTION("INTERSECT of solids that do not touch is reported as empty") {
    REQUIRE_FALSE(brep::BooleanIntersect(box, farBox, &r, &why));
    REQUIRE(why == Problem::BooleanEmptyResult);
  }
  SECTION("UNION of solids that do not touch returns both, untouched") {
    REQUIRE(brep::BooleanUnion(box, farBox, &r, &why));
    REQUIRE(r.size() == 2);
    REQUIRE(brep::ComputeMassProperties(r[0]).volume == Approx(64.0).epsilon(1e-9));
    REQUIRE(brep::ComputeMassProperties(r[1]).volume == Approx(64.0).epsilon(1e-9));
  }
  SECTION("SUBTRACT of a solid that is not touched leaves it unchanged") {
    REQUIRE(brep::BooleanSubtract(box, farBox, &r, &why));
    REQUIRE(r.size() == 1);
    REQUIRE(brep::ComputeMassProperties(r[0]).volume == Approx(64.0).epsilon(1e-9));
  }
  SECTION("a curved operand is refused") {
    REQUIRE_FALSE(brep::BooleanUnion(box, cyl, &r, &why));
    REQUIRE(why == Problem::BooleanCurvedFace);
  }
}

TEST_CASE("SUBTRACT punches a blind hole through one face of a box", "[brep][req314]") {
  Problem why = Problem::Ok;
  // A 10-cube from z 0..10, minus a 2x2 bar entering the top and stopping at z = 4.
  Solid block;
  Solid bar;
  REQUIRE(brep::MakeBox(World(), 10, 10, 10, &block, &why));
  REQUIRE(brep::MakeBox(At(0, 0, 4), 2, 2, 8, &bar, &why));  // z 4..12, pokes out the top

  std::vector<Solid> r;
  REQUIRE(brep::BooleanSubtract(block, bar, &r, &why));
  REQUIRE(r.size() == 1);
  REQUIRE(brep::Validate(r[0]) == Problem::Ok);
  // Removed volume is the bar's part inside the block: 2 x 2 x 6 (z 4..10) = 24.
  REQUIRE(brep::ComputeMassProperties(r[0]).volume == Approx(1000.0 - 24.0).epsilon(1e-9));
  REQUIRE(brep::EulerCharacteristic(r[0]) == 2);  // still genus 0 — a blind pocket, not a tunnel
}

TEST_CASE("Booleans chain on a non-convex result", "[brep][req314]") {
  Problem why = Problem::Ok;
  // Start with a 10-cube, cut a corner notch out to make a non-convex L, then subtract again.
  Solid cube;
  Solid notch;
  REQUIRE(brep::MakeBox(World(), 10, 10, 10, &cube, &why));       // x,y[-5,5] z[0,10]
  REQUIRE(brep::MakeBox(At(4, 4, 6), 6, 6, 6, &notch, &why));     // x[1,7] y[1,7] z[6,12]
  // Removed part inside the cube: x[1,5] y[1,5] z[6,10] = 4 x 4 x 4 = 64.
  std::vector<Solid> ell;
  REQUIRE(brep::BooleanSubtract(cube, notch, &ell, &why));
  REQUIRE(ell.size() == 1);
  REQUIRE(brep::Validate(ell[0]) == Problem::Ok);
  const double vEll = brep::ComputeMassProperties(ell[0]).volume;
  REQUIRE(vEll == Approx(1000.0 - 64.0).epsilon(1e-9));

  // Now subtract a second bar from that NON-CONVEX solid.
  Solid bar;
  REQUIRE(brep::MakeBox(At(-3, -3, 5), 2, 2, 20, &bar, &why));  // x[-4,-2] y[-4,-2] z[5,25]
  std::vector<Solid> r;
  REQUIRE(brep::BooleanSubtract(ell[0], bar, &r, &why));
  REQUIRE(r.size() == 1);
  REQUIRE(brep::Validate(r[0]) == Problem::Ok);
  // Bar's part inside the L: x[-4,-2] y[-4,-2] z[5,10] = 2 x 2 x 5 = 20 (that corner is not in the notch).
  REQUIRE(brep::ComputeMassProperties(r[0]).volume == Approx(vEll - 20.0).epsilon(1e-9));
}

TEST_CASE("Curved B1: a cylinder axis-aligned through a box - plug, boss, and the refused cases",
          "[brep][req314]") {
  Problem why = Problem::Ok;
  Solid box;
  Solid cyl;
  REQUIRE(brep::MakeBox(World(), 10, 10, 10, &box, &why));       // x,y[-5,5] z[0,10]
  REQUIRE(brep::MakeCylinder(At(0, 0, -5), 2, 20, &cyl, &why));  // z[-5,15], r 2, clear of the edges

  std::vector<Solid> r;

  SECTION("INTERSECT is the plug where they overlap") {
    REQUIRE(brep::BooleanIntersect(box, cyl, &r, &why));
    REQUIRE(r.size() == 1);
    REQUIRE(brep::Validate(r[0]) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(r[0]).volume == Approx(kPiT * 4.0 * 10.0).epsilon(1e-9));
    // Ties the curved path to the primitive: it must BE a plain cylinder.
    Solid ref;
    REQUIRE(brep::MakeCylinder(World(), 2, 10, &ref, &why));
    REQUIRE(brep::ComputeMassProperties(r[0]).surfaceArea ==
            Approx(brep::ComputeMassProperties(ref).surfaceArea).epsilon(1e-9));
  }

  SECTION("UNION is a boss — the box plus the two stubs, no tunnel") {
    REQUIRE(brep::BooleanUnion(box, cyl, &r, &why));
    REQUIRE(r.size() == 1);
    REQUIRE(brep::Validate(r[0]) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(r[0]).volume ==
            Approx(1000.0 + kPiT * 4.0 * 10.0).epsilon(1e-6));
    // A bored face is an annulus, not a disk, so naive V-E+F is not 2 here — Validate is the check.
    brep::Tessellation t;
    REQUIRE(brep::Tessellate(r[0], 0.02, &t, &why));
    RequireWindingMatchesNormals(t);
    REQUIRE(TessellatedVolume(t) == Approx(1000.0 + kPiT * 4.0 * 10.0).epsilon(2e-3));
  }

  SECTION("SUBTRACT drills a round hole through the box (B2a — an inward wall)") {
    REQUIRE(brep::BooleanSubtract(box, cyl, &r, &why));
    REQUIRE(r.size() == 1);
    REQUIRE(brep::Validate(r[0]) == Problem::Ok);
    REQUIRE_FALSE(brep::SelfIntersects(r[0]));
    REQUIRE(brep::ComputeMassProperties(r[0]).volume ==
            Approx(1000.0 - kPiT * 4.0 * 10.0).epsilon(1e-9));
    // The two bored faces are annuli, not disks, so naive V-E+F is not the genus formula here.
    brep::Tessellation t;
    REQUIRE(brep::Tessellate(r[0], 0.02, &t, &why));
    RequireWindingMatchesNormals(t);  // the bore wall shades as a concave surface
    REQUIRE(TessellatedVolume(t) == Approx(1000.0 - kPiT * 4.0 * 10.0).epsilon(3e-3));
    // A bolt hole rendered "torn" (issue reported via screenshot): the bore wall and the flat
    // face's hole loop must tessellate to the SAME vertices at their shared rim, or the mesh has a
    // crack there.
    RequireMeshWatertight(t);
  }

  SECTION("SUBTRACT of a cylinder that stops inside is a blind round pocket") {
    ucs::Ucs down;
    REQUIRE(ucs::FromNormal(Vec3{0, 0, 12}, Vec3{0, 0, -1}, &down));
    Solid drill;
    REQUIRE(brep::MakeCylinder(down, 2, 8, &drill, &why));  // base z=12, axis down, floor at z=4
    REQUIRE(brep::BooleanSubtract(box, drill, &r, &why));
    REQUIRE(r.size() == 1);
    REQUIRE(brep::Validate(r[0]) == Problem::Ok);
    REQUIRE_FALSE(brep::SelfIntersects(r[0]));
    // removed = the cylinder's part inside the box: z[4,10] -> pi r^2 * 6
    REQUIRE(brep::ComputeMassProperties(r[0]).volume ==
            Approx(1000.0 - kPiT * 4.0 * 6.0).epsilon(1e-9));
    brep::Tessellation t;
    REQUIRE(brep::Tessellate(r[0], 0.05, &t, &why));
    RequireWindingMatchesNormals(t);
  }

  SECTION("SUBTRACT the other way (cylinder - box), box shorter than the cylinder, is refused") {
    // The box spans z[0,10] but the cylinder runs z[-5,15]; a partial-length pocket is a later slice.
    REQUIRE_FALSE(brep::BooleanSubtract(cyl, box, &r, &why));
    REQUIRE(why == Problem::BooleanCurvedFace);
  }

  SECTION("an oblique cylinder is refused by name") {
    ucs::Ucs oblique;
    REQUIRE(ucs::FromNormal(Vec3{0, 0, -4}, Vec3{0.32, 0.19, 0.93}, &oblique));
    Solid tilted;
    REQUIRE(brep::MakeCylinder(oblique, 1.5, 20, &tilted, &why));
    REQUIRE_FALSE(brep::BooleanUnion(box, tilted, &r, &why));
    REQUIRE(why == Problem::BooleanObliqueCylinder);
  }

  SECTION("a cone operand is still refused as a curved face") {
    Solid cone;
    REQUIRE(brep::MakeCone(At(0, 0, -5), 2, 0, 20, &cone, &why));
    REQUIRE_FALSE(brep::BooleanUnion(box, cone, &r, &why));
    REQUIRE(why == Problem::BooleanCurvedFace);
  }
}

TEST_CASE("Curved B1: a failed curved Boolean leaves the operands untouched", "[brep][req314]") {
  Problem why = Problem::Ok;
  Solid box;
  Solid cyl;
  REQUIRE(brep::MakeBox(World(), 10, 10, 10, &box, &why));
  REQUIRE(brep::MakeCylinder(At(0, 0, -5), 2, 20, &cyl, &why));
  Solid cone;
  REQUIRE(brep::MakeCone(At(0, 0, -5), 2, 0, 20, &cone, &why));
  const Solid boxBefore = box;
  const Solid coneBefore = cone;
  std::vector<Solid> r;
  REQUIRE_FALSE(brep::BooleanSubtract(box, cone, &r, &why));  // a cone operand is still refused
  REQUIRE(box.vertices.size() == boxBefore.vertices.size());
  REQUIRE(cone.faces.size() == coneBefore.faces.size());
  REQUIRE(brep::ComputeMassProperties(box).volume == Approx(1000.0).epsilon(1e-12));
  REQUIRE(brep::ComputeMassProperties(cone).volume ==
          Approx(brep::ComputeMassProperties(coneBefore).volume).epsilon(1e-12));
  (void)cyl;
}

TEST_CASE("Curved B2b-2: cylinder - box mills a single lengthwise flat (a notch)", "[brep][req314]") {
  Problem why = Problem::Ok;
  const double r = 4.0;
  const double L = 10.0;
  const double px = 2.0;  // cut plane at local x = 2, material x > 2 removed
  const double q = std::sqrt(r * r - px * px);
  const double seg = r * r * std::acos(px / r) - px * q;  // removed circular-segment area
  const double wantVol = L * (kPi * r * r - seg);

  SECTION("axis-aligned - closed form, 4v/6e/4f, winding, tessellated volume") {
    Solid cyl;
    Solid box;
    REQUIRE(brep::MakeCylinder(At(0, 0, 0), r, L, &cyl, &why));
    REQUIRE(brep::MakeBox(At(12, 0, -15), 20, 40, 40, &box, &why));  // -x face at x=2, engulfs the rest
    std::vector<Solid> out;
    REQUIRE(brep::BooleanSubtract(cyl, box, &out, &why));
    REQUIRE(out.size() == 1);
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE_FALSE(brep::SelfIntersects(out[0]));
    const Counts c = CountOf(out[0]);
    REQUIRE(c.v == 4);
    REQUIRE(c.e == 6);
    REQUIRE(c.f == 4);
    REQUIRE(brep::ComputeMassProperties(out[0]).volume == Approx(wantVol).epsilon(1e-9));
    brep::Tessellation t;
    REQUIRE(brep::Tessellate(out[0], 0.004, &t, &why));
    RequireWindingMatchesNormals(t);
    REQUIRE(TessellatedVolume(t) == Approx(wantVol).epsilon(3e-3));
  }

  SECTION("tilted survey-magnitude frame - same volume") {
    const ucs::Ucs fr = TiltedAt(2100000.0, 5900000.0, 300.0);
    Solid cyl;
    REQUIRE(brep::MakeCylinder(fr, r, L, &cyl, &why));
    // A box whose -x face (local) sits at x = px and which runs well past the cylinder every other way.
    ucs::Ucs bf = fr;
    bf.origin = ucs::UcsToWorld(fr, Vec3{px + 10.0, 0.0, -15.0});
    Solid box;
    REQUIRE(brep::MakeBox(bf, 20, 40, 40, &box, &why));
    std::vector<Solid> out;
    REQUIRE(brep::BooleanSubtract(cyl, box, &out, &why));
    REQUIRE(out.size() == 1);
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(out[0]).volume == Approx(wantVol).epsilon(1e-6));
  }

  SECTION("reversed roles are unaffected - box - cylinder still drills a hole") {
    Solid cyl;
    Solid box;
    REQUIRE(brep::MakeCylinder(At(0, 0, -5), 1.5, 20, &cyl, &why));
    REQUIRE(brep::MakeBox(World(), 10, 10, 10, &box, &why));
    std::vector<Solid> out;
    REQUIRE(brep::BooleanSubtract(box, cyl, &out, &why));
    REQUIRE(out.size() == 1);
    REQUIRE(brep::ComputeMassProperties(out[0]).volume ==
            Approx(1000.0 - kPi * 1.5 * 1.5 * 10.0).epsilon(1e-9));
  }

  SECTION("a partial-length box mills a pocket that reaches neither end") {
    const double za = 3.0;
    const double zb = 7.0;
    const double wantPocket = kPi * r * r * L - (zb - za) * seg;
    Solid cyl;
    Solid box;
    REQUIRE(brep::MakeCylinder(At(0, 0, 0), r, L, &cyl, &why));
    REQUIRE(brep::MakeBox(At(12, 0, za), 20, 40, zb - za, &box, &why));  // z[3,7] only - inside the length
    std::vector<Solid> out;
    REQUIRE(brep::BooleanSubtract(cyl, box, &out, &why));
    REQUIRE(out.size() == 1);
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE_FALSE(brep::SelfIntersects(out[0]));
    const Counts pc = CountOf(out[0]);
    REQUIRE(pc.v == 8);
    REQUIRE(pc.e == 16);
    REQUIRE(pc.f == 10);
    REQUIRE(brep::EulerCharacteristic(out[0]) == 2);
    REQUIRE(brep::ComputeMassProperties(out[0]).volume == Approx(wantPocket).epsilon(1e-9));
    brep::Tessellation t;
    REQUIRE(brep::Tessellate(out[0], 0.006, &t, &why));
    RequireWindingMatchesNormals(t);
    REQUIRE(TessellatedVolume(t) == Approx(wantPocket).epsilon(3e-3));
  }

  SECTION("a pocket that touches a cap is refused by name (not the interior shape)") {
    Solid cyl;
    Solid box;
    REQUIRE(brep::MakeCylinder(At(0, 0, 0), r, L, &cyl, &why));
    REQUIRE(brep::MakeBox(At(12, 0, 6), 20, 40, 8, &box, &why));  // z[6,14] - runs past the top cap
    std::vector<Solid> out;
    REQUIRE_FALSE(brep::BooleanSubtract(cyl, box, &out, &why));
    REQUIRE(why == Problem::BooleanCurvedFace);
  }

  SECTION("a slot bounded by two parallel faces leaves two wings") {
    const double pxw = -2.0;  // each wing's own kept-side threshold (symmetric slot: +/-2)
    const double qw = std::sqrt(r * r - pxw * pxw);
    const double wingSeg = r * r * std::acos(pxw / r) - pxw * qw;  // area of x > pxw
    const double wingVol = L * (kPi * r * r - wingSeg);  // kept x <= pxw (or the mirror x >= -pxw)
    Solid cyl;
    Solid box;
    REQUIRE(brep::MakeCylinder(At(0, 0, 0), r, L, &cyl, &why));
    REQUIRE(brep::MakeBox(At(0, 0, -15), 4, 40, 40, &box, &why));  // x[-2,2] - cuts two flats
    std::vector<Solid> out;
    REQUIRE(brep::BooleanSubtract(cyl, box, &out, &why));
    REQUIRE(out.size() == 2);
    double total = 0.0;
    for (const Solid& wing : out) {
      REQUIRE(brep::Validate(wing) == Problem::Ok);
      REQUIRE_FALSE(brep::SelfIntersects(wing));
      REQUIRE(CountOf(wing).v == 4);
      REQUIRE(CountOf(wing).e == 6);
      REQUIRE(CountOf(wing).f == 4);
      const double v = brep::ComputeMassProperties(wing).volume;
      REQUIRE(v == Approx(wingVol).epsilon(1e-9));
      total += v;
      brep::Tessellation t;
      REQUIRE(brep::Tessellate(wing, 0.006, &t, &why));
      RequireWindingMatchesNormals(t);
    }
    REQUIRE(total < kPi * r * r * L);  // strictly less than the full cylinder - the slot is real
  }

  SECTION("a slot that reaches only part of the length is still refused by name") {
    Solid cyl;
    Solid box;
    REQUIRE(brep::MakeCylinder(At(0, 0, 0), r, L, &cyl, &why));
    REQUIRE(brep::MakeBox(At(0, 0, 3), 4, 40, 4, &box, &why));  // x[-2,2], z[3,7] only
    std::vector<Solid> out;
    REQUIRE_FALSE(brep::BooleanSubtract(cyl, box, &out, &why));
    REQUIRE(why == Problem::BooleanCurvedFace);
  }

  SECTION("a box that swallows the whole cylinder reports an empty result") {
    Solid cyl;
    Solid box;
    REQUIRE(brep::MakeCylinder(At(0, 0, 0), r, L, &cyl, &why));
    REQUIRE(brep::MakeBox(At(0, 0, -15), 40, 40, 40, &box, &why));
    std::vector<Solid> out;
    REQUIRE_FALSE(brep::BooleanSubtract(cyl, box, &out, &why));
    REQUIRE(why == Problem::BooleanEmptyResult);
  }

  SECTION("a disjoint box leaves the cylinder unchanged") {
    Solid cyl;
    Solid box;
    REQUIRE(brep::MakeCylinder(At(0, 0, 0), r, L, &cyl, &why));
    REQUIRE(brep::MakeBox(At(100, 0, 0), 10, 10, 10, &box, &why));
    std::vector<Solid> out;
    REQUIRE(brep::BooleanSubtract(cyl, box, &out, &why));
    REQUIRE(out.size() == 1);
    REQUIRE(brep::ComputeMassProperties(out[0]).volume == Approx(kPi * r * r * L).epsilon(1e-9));
  }
}

TEST_CASE("Curved B2b-1: the Steinmetz bicylinder - INTERSECT of two equal perpendicular cylinders",
          "[brep][req314]") {
  Problem why = Problem::Ok;
  const double r = 3.0;

  SECTION("axes crossing at the origin - volume 16 r^3 / 3, area 16 r^2, four elliptical edges") {
    Solid cylZ;
    Solid cylX;
    REQUIRE(brep::MakeCylinder(At(0, 0, -6), r, 12, &cylZ, &why));  // axis +z, z in [-6, 6]
    ucs::Ucs alongX;
    REQUIRE(ucs::FromNormal(Vec3{-6, 0, 0}, Vec3{1, 0, 0}, &alongX));
    REQUIRE(brep::MakeCylinder(alongX, r, 12, &cylX, &why));  // axis +x, x in [-6, 6]

    std::vector<Solid> out;
    REQUIRE(brep::BooleanIntersect(cylZ, cylX, &out, &why));
    REQUIRE(out.size() == 1);
    RequireSolid(out[0], Counts{2, 4, 4}, 2, 16.0 * r * r * r / 3.0, 16.0 * r * r);

    int ellipses = 0;
    for (const auto& e : out[0].edges)
      if (e.kind == brep::CurveKind::Ellipse)
        ++ellipses;
    REQUIRE(ellipses == 4);

    brep::Tessellation t;
    REQUIRE(brep::Tessellate(out[0], 0.002, &t, &why));
    RequireWindingMatchesNormals(t);
    REQUIRE(TessellatedVolume(t) == Approx(16.0 * r * r * r / 3.0).epsilon(3e-3));
  }

  SECTION("the same figure on a tilted frame at survey coordinate magnitude, and after Translate") {
    const ucs::Ucs frame = TiltedAt(3.5e6, 1.24e7, 250.0);
    ucs::Ucs alongZ = frame;
    alongZ.origin = ucs::UcsToWorld(frame, Vec3{0, 0, -6});
    ucs::Ucs alongX;
    REQUIRE(ucs::FromNormal(ucs::UcsToWorld(frame, Vec3{-6, 0, 0}), frame.xAxis, &alongX));
    Solid cylZ;
    Solid cylX;
    REQUIRE(brep::MakeCylinder(alongZ, r, 12, &cylZ, &why));
    REQUIRE(brep::MakeCylinder(alongX, r, 12, &cylX, &why));

    std::vector<Solid> out;
    REQUIRE(brep::BooleanIntersect(cylZ, cylX, &out, &why));
    REQUIRE(out.size() == 1);
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(out[0]).volume ==
            Approx(16.0 * r * r * r / 3.0).epsilon(1e-9));

    const brep::Solid moved = brep::Translate(out[0], Vec3{-3.5e6, -1.24e7, -250.0});
    REQUIRE(brep::Validate(moved) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(moved).volume ==
            Approx(16.0 * r * r * r / 3.0).epsilon(1e-9));
  }

  SECTION("SUBTRACT bores a clean perpendicular channel - volume vol(A) - 16 r^3 / 3") {
    Solid cylZ;
    Solid cylX;
    REQUIRE(brep::MakeCylinder(At(0, 0, -6), r, 12, &cylZ, &why));  // vol pi r^2 * 12
    ucs::Ucs alongX;
    REQUIRE(ucs::FromNormal(Vec3{-6, 0, 0}, Vec3{1, 0, 0}, &alongX));
    REQUIRE(brep::MakeCylinder(alongX, r, 12, &cylX, &why));

    std::vector<Solid> out;
    REQUIRE(brep::BooleanSubtract(cylZ, cylX, &out, &why));
    REQUIRE(out.size() == 1);
    const double vA = kPi * r * r * 12.0;
    RequireSolid(out[0], Counts{6, 12, 8}, 2, vA - 16.0 * r * r * r / 3.0,
                 // area: A's wall (2 pi r * 12 minus the bicylinder's A-share 8 r^2) + two caps
                 //       + the channel wall (the bicylinder's B-share 8 r^2)
                 2.0 * kPi * r * 12.0 - 8.0 * r * r + 2.0 * kPi * r * r + 8.0 * r * r);
    REQUIRE_FALSE(brep::SelfIntersects(out[0]));

    brep::Tessellation t;
    REQUIRE(brep::Tessellate(out[0], 0.01, &t, &why));
    RequireWindingMatchesNormals(t);
    REQUIRE(TessellatedVolume(t) == Approx(vA - 16.0 * r * r * r / 3.0).epsilon(3e-3));
  }

  SECTION("SUBTRACT stays exact on a tilted survey-magnitude frame and after Translate") {
    const ucs::Ucs frame = TiltedAt(3.5e6, 1.24e7, 250.0);
    ucs::Ucs alongZ = frame;
    alongZ.origin = ucs::UcsToWorld(frame, Vec3{0, 0, -6});
    ucs::Ucs alongX;
    REQUIRE(ucs::FromNormal(ucs::UcsToWorld(frame, Vec3{-6, 0, 0}), frame.xAxis, &alongX));
    Solid cylZ;
    Solid cylX;
    REQUIRE(brep::MakeCylinder(alongZ, r, 12, &cylZ, &why));
    REQUIRE(brep::MakeCylinder(alongX, r, 12, &cylX, &why));
    std::vector<Solid> out;
    REQUIRE(brep::BooleanSubtract(cylZ, cylX, &out, &why));
    REQUIRE(out.size() == 1);
    const double want = kPi * r * r * 12.0 - 16.0 * r * r * r / 3.0;
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(out[0]).volume == Approx(want).epsilon(1e-9));
    const brep::Solid moved = brep::Translate(out[0], Vec3{-3.5e6, -1.24e7, -250.0});
    REQUIRE(brep::Validate(moved) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(moved).volume == Approx(want).epsilon(1e-9));
  }

  SECTION("UNION is a T-pipe - volume vol(A) + vol(B) - 16 r^3 / 3") {
    Solid cylZ;
    Solid cylX;
    REQUIRE(brep::MakeCylinder(At(0, 0, -6), r, 12, &cylZ, &why));  // vol pi r^2 * 12
    ucs::Ucs alongX;
    REQUIRE(ucs::FromNormal(Vec3{-9, 0, 0}, Vec3{1, 0, 0}, &alongX));
    REQUIRE(brep::MakeCylinder(alongX, r, 18, &cylX, &why));  // vol pi r^2 * 18, x in [-9, 9]

    std::vector<Solid> out;
    REQUIRE(brep::BooleanUnion(cylZ, cylX, &out, &why));
    REQUIRE(out.size() == 1);
    const double vA = kPi * r * r * 12.0;
    const double vB = kPi * r * r * 18.0;
    const double want = vA + vB - 16.0 * r * r * r / 3.0;
    RequireSolid(out[0], Counts{10, 20, 12}, 2, want,
                 // each cylinder's wall (2 pi r * len) loses its 8 r^2 elliptical bite; four caps.
                 (2.0 * kPi * r * 12.0 - 8.0 * r * r) + (2.0 * kPi * r * 18.0 - 8.0 * r * r) +
                     4.0 * kPi * r * r);
    REQUIRE_FALSE(brep::SelfIntersects(out[0]));

    brep::Tessellation t;
    REQUIRE(brep::Tessellate(out[0], 0.003, &t, &why));
    RequireWindingMatchesNormals(t);
    REQUIRE(TessellatedVolume(t) == Approx(want).epsilon(3e-3));
  }

  SECTION("UNION stays exact on a tilted survey-magnitude frame and after Translate") {
    const ucs::Ucs frame = TiltedAt(3.5e6, 1.24e7, 250.0);
    ucs::Ucs alongZ = frame;
    alongZ.origin = ucs::UcsToWorld(frame, Vec3{0, 0, -6});
    ucs::Ucs alongX;
    REQUIRE(ucs::FromNormal(ucs::UcsToWorld(frame, Vec3{-6, 0, 0}), frame.xAxis, &alongX));
    Solid cylZ;
    Solid cylX;
    REQUIRE(brep::MakeCylinder(alongZ, r, 12, &cylZ, &why));
    REQUIRE(brep::MakeCylinder(alongX, r, 12, &cylX, &why));
    std::vector<Solid> out;
    REQUIRE(brep::BooleanUnion(cylZ, cylX, &out, &why));
    REQUIRE(out.size() == 1);
    const double want = 2.0 * kPi * r * r * 12.0 - 16.0 * r * r * r / 3.0;
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(out[0]).volume == Approx(want).epsilon(1e-9));
    const brep::Solid moved = brep::Translate(out[0], Vec3{-3.5e6, -1.24e7, -250.0});
    REQUIRE(brep::Validate(moved) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(moved).volume == Approx(want).epsilon(1e-9));
  }

  SECTION("unequal radii are the branch-pipe recogniser (B2b-2), not the Steinmetz one") {
    Solid cylZ;
    Solid cylX;
    REQUIRE(brep::MakeCylinder(At(0, 0, -6), r, 12, &cylZ, &why));
    ucs::Ucs alongX;
    REQUIRE(ucs::FromNormal(Vec3{-6, 0, 0}, Vec3{1, 0, 0}, &alongX));
    REQUIRE(brep::MakeCylinder(alongX, r * 0.5, 12, &cylX, &why));
    std::vector<Solid> out;
    REQUIRE(brep::BooleanIntersect(cylZ, cylX, &out, &why));  // a pipe-tee lens now
    REQUIRE(out.size() == 1);
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE(CountOf(out[0]).f == 4);
  }
}

TEST_CASE("Curved B2b-2 first pair: sphere INTERSECT cylinder, axis through the centre",
          "[brep][req314]") {
  Problem why = Problem::Ok;
  const double Rs = 5.0;
  const double r = 3.0;
  const double h = 4.0;  // sqrt(Rs^2 - r^2)
  // Centred: the intersection is two plane circles, so the result is closed-form — a cylindrical
  // band (z in [-h, h]) capped by the two spherical zones the cylinder encloses.
  const double vol = 2.0 * kPi * r * r * h + 2.0 * (kPi * (Rs - h) * (Rs - h) * (2.0 * Rs + h) / 3.0);
  const double area = 4.0 * kPi * r * h + 4.0 * kPi * Rs * (Rs - h);

  SECTION("axis at the origin - closed-form volume and area, 6 v / 10 e / 6 f") {
    Solid sph;
    Solid cyl;
    REQUIRE(brep::MakeSphere(World(), Rs, &sph, &why));
    REQUIRE(brep::MakeCylinder(At(0, 0, -6), r, 12, &cyl, &why));  // axis +z, clears the sphere both ends

    std::vector<Solid> out;
    REQUIRE(brep::BooleanIntersect(sph, cyl, &out, &why));
    REQUIRE(out.size() == 1);
    RequireSolid(out[0], Counts{6, 10, 6}, 2, vol, area);
    REQUIRE_FALSE(brep::SelfIntersects(out[0]));

    brep::Tessellation t;
    REQUIRE(brep::Tessellate(out[0], 0.002, &t, &why));
    RequireWindingMatchesNormals(t);
    REQUIRE(TessellatedVolume(t) == Approx(vol).epsilon(3e-3));

    std::vector<Solid> rev;
    REQUIRE(brep::BooleanIntersect(cyl, sph, &rev, &why));  // operand order does not matter
    REQUIRE(brep::ComputeMassProperties(rev[0]).volume == Approx(vol).epsilon(1e-12));
  }

  SECTION("the same figure on a tilted survey-magnitude frame and after Translate") {
    const ucs::Ucs frame = TiltedAt(3.5e6, 1.24e7, 250.0);
    ucs::Ucs axis;
    REQUIRE(ucs::FromNormal(ucs::UcsToWorld(frame, Vec3{0, 0, -6}), frame.zAxis, &axis));
    Solid sph;
    Solid cyl;
    REQUIRE(brep::MakeSphere(frame, Rs, &sph, &why));
    REQUIRE(brep::MakeCylinder(axis, r, 12, &cyl, &why));
    std::vector<Solid> out;
    REQUIRE(brep::BooleanIntersect(sph, cyl, &out, &why));
    REQUIRE(out.size() == 1);
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(out[0]).volume == Approx(vol).epsilon(1e-9));
    const brep::Solid moved = brep::Translate(out[0], Vec3{-3.5e6, -1.24e7, -250.0});
    REQUIRE(brep::Validate(moved) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(moved).volume == Approx(vol).epsilon(1e-9));
  }

  SECTION("sphere - cylinder is a clean drilled ball, genus one") {
    const double vol = 4.0 / 3.0 * kPi * Rs * Rs * Rs -
                       (2.0 * kPi * r * r * h + 2.0 * (kPi * (Rs - h) * (Rs - h) * (2.0 * Rs + h) / 3.0));
    const double area = 4.0 * kPi * h * (Rs + r);
    Solid sph;
    Solid cyl;
    REQUIRE(brep::MakeSphere(World(), Rs, &sph, &why));
    REQUIRE(brep::MakeCylinder(At(0, 0, -6), r, 12, &cyl, &why));
    std::vector<Solid> out;
    REQUIRE(brep::BooleanSubtract(sph, cyl, &out, &why));
    REQUIRE(out.size() == 1);
    RequireSolid(out[0], Counts{4, 8, 4}, 0, vol, area);
    REQUIRE_FALSE(brep::SelfIntersects(out[0]));
    brep::Tessellation t;
    REQUIRE(brep::Tessellate(out[0], 0.002, &t, &why));
    RequireWindingMatchesNormals(t);
    REQUIRE(TessellatedVolume(t) == Approx(vol).epsilon(3e-3));

    const ucs::Ucs frame = TiltedAt(3.5e6, 1.24e7, 250.0);
    ucs::Ucs axis;
    REQUIRE(ucs::FromNormal(ucs::UcsToWorld(frame, Vec3{0, 0, -6}), frame.zAxis, &axis));
    Solid sph2;
    Solid cyl2;
    REQUIRE(brep::MakeSphere(frame, Rs, &sph2, &why));
    REQUIRE(brep::MakeCylinder(axis, r, 12, &cyl2, &why));
    std::vector<Solid> far;
    REQUIRE(brep::BooleanSubtract(sph2, cyl2, &far, &why));
    REQUIRE(brep::Validate(far[0]) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(far[0]).volume == Approx(vol).epsilon(1e-9));
    const brep::Solid moved = brep::Translate(far[0], Vec3{-3.5e6, -1.24e7, -250.0});
    REQUIRE(brep::Validate(moved) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(moved).volume == Approx(vol).epsilon(1e-9));
  }

  SECTION("cylinder - sphere leaves two stubs, each with a spherical dimple") {
    const double stubVol = kPi * r * r * (6.0 - h) - kPi * (Rs - h) * (Rs - h) * (2.0 * Rs + h) / 3.0;
    const double stubArea = kPi * r * r + 2.0 * kPi * r * (6.0 - h) + 2.0 * kPi * Rs * (Rs - h);
    Solid sph;
    Solid cyl;
    REQUIRE(brep::MakeSphere(World(), Rs, &sph, &why));
    REQUIRE(brep::MakeCylinder(At(0, 0, -6), r, 12, &cyl, &why));
    std::vector<Solid> out;
    REQUIRE(brep::BooleanSubtract(cyl, sph, &out, &why));
    REQUIRE(out.size() == 2);
    for (const Solid& stub : out) {
      RequireSolid(stub, Counts{5, 8, 5}, 2, stubVol, stubArea);
      REQUIRE_FALSE(brep::SelfIntersects(stub));
    }
  }

  SECTION("sphere union cylinder is a ball with a boss out each side") {
    const double vol = 4.0 / 3.0 * kPi * Rs * Rs * Rs + kPi * r * r * 12.0 -
                       (2.0 * kPi * r * r * h + 2.0 * (kPi * (Rs - h) * (Rs - h) * (2.0 * Rs + h) / 3.0));
    const double area = 4.0 * kPi * Rs * h + 2.0 * (2.0 * kPi * r * (6.0 - h)) + 2.0 * kPi * r * r;
    Solid sph;
    Solid cyl;
    REQUIRE(brep::MakeSphere(World(), Rs, &sph, &why));
    REQUIRE(brep::MakeCylinder(At(0, 0, -6), r, 12, &cyl, &why));
    std::vector<Solid> out;
    REQUIRE(brep::BooleanUnion(sph, cyl, &out, &why));
    REQUIRE(out.size() == 1);
    RequireSolid(out[0], Counts{8, 14, 8}, 2, vol, area);
    REQUIRE_FALSE(brep::SelfIntersects(out[0]));
    brep::Tessellation t;
    REQUIRE(brep::Tessellate(out[0], 0.002, &t, &why));
    RequireWindingMatchesNormals(t);
    REQUIRE(TessellatedVolume(t) == Approx(vol).epsilon(3e-3));

    std::vector<Solid> rev;
    REQUIRE(brep::BooleanUnion(cyl, sph, &rev, &why));  // operand order does not matter
    REQUIRE(brep::ComputeMassProperties(rev[0]).volume == Approx(vol).epsilon(1e-12));
  }

  SECTION("an offset axis with d ~= r (axis tangent to the pole) is refused as degenerate") {
    Solid sph;
    Solid cyl;
    REQUIRE(brep::MakeSphere(World(), Rs, &sph, &why));
    REQUIRE(brep::MakeCylinder(At(1.5, 0, -6), 1.5, 12, &cyl, &why));  // d = 1.5 = cyl radius
    std::vector<Solid> out;
    REQUIRE_FALSE(brep::BooleanIntersect(sph, cyl, &out, &why));
    REQUIRE_FALSE(brep::BooleanSubtract(sph, cyl, &out, &why));
  }

  SECTION("an offset axis with d < r (the pole-covered sub-case) - INTERSECT is a polar-capped plug") {
    const double dp = 1.0;
    const double rp = 2.0;  // dp < rp: the cylinder swallows each pole; dp + rp = 3 < Rs = 5
    // Reference: integrate 2*sqrt(Rs^2 - x^2 - y^2) over the disk (x-dp)^2 + y^2 <= rp^2.
    double vref = 0.0;
    const int nr = 1400;
    const int nt = 1400;
    for (int i = 0; i < nr; ++i) {
      const double rho = rp * (i + 0.5) / nr;
      for (int j = 0; j < nt; ++j) {
        const double th = kTwoPiTest * (j + 0.5) / nt;
        const double x = dp + rho * std::cos(th);
        const double y = rho * std::sin(th);
        vref += 2.0 * std::sqrt(std::max(0.0, Rs * Rs - x * x - y * y)) * rho * (rp / nr) *
                (kTwoPiTest / nt);
      }
    }
    Solid sph;
    Solid cyl;
    REQUIRE(brep::MakeSphere(World(), Rs, &sph, &why));
    REQUIRE(brep::MakeCylinder(At(dp, 0, -12), rp, 24, &cyl, &why));
    std::vector<Solid> out;
    REQUIRE(brep::BooleanIntersect(sph, cyl, &out, &why));
    REQUIRE(out.size() == 1);
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE_FALSE(brep::SelfIntersects(out[0]));
    REQUIRE(CountOf(out[0]).v == 4);
    REQUIRE(CountOf(out[0]).e == 6);
    REQUIRE(CountOf(out[0]).f == 4);
    REQUIRE(brep::EulerCharacteristic(out[0]) == 2);
    int isect = 0;
    for (const auto& e : out[0].edges)
      if (e.kind == brep::CurveKind::Intersection)
        ++isect;
    REQUIRE(isect == 4);
    REQUIRE(brep::ComputeMassProperties(out[0]).volume == Approx(vref).epsilon(3e-3));
    brep::Tessellation t;
    REQUIRE(brep::Tessellate(out[0], 0.01, &t, &why));
    RequireWindingMatchesNormals(t);
    REQUIRE(TessellatedVolume(t) == Approx(vref).epsilon(8e-3));

    std::vector<Solid> rev;
    REQUIRE(brep::BooleanIntersect(cyl, sph, &rev, &why));  // operand order does not matter
    REQUIRE(brep::ComputeMassProperties(rev[0]).volume == Approx(vref).epsilon(3e-3));

    const double sphereVol = 4.0 / 3.0 * kPi * Rs * Rs * Rs;
    const double cylVol = kPi * rp * rp * 24.0;

    std::vector<Solid> sub;
    REQUIRE(brep::BooleanSubtract(sph, cyl, &sub, &why));  // sphere - cylinder: the drilled ball
    REQUIRE(sub.size() == 1);
    REQUIRE(brep::Validate(sub[0]) == Problem::Ok);
    REQUIRE_FALSE(brep::SelfIntersects(sub[0]));
    REQUIRE(CountOf(sub[0]).v == 4);
    REQUIRE(CountOf(sub[0]).e == 8);
    REQUIRE(CountOf(sub[0]).f == 4);
    REQUIRE(brep::EulerCharacteristic(sub[0]) == 0);  // genus 1
    REQUIRE(brep::ComputeMassProperties(sub[0]).volume == Approx(sphereVol - vref).epsilon(3e-3));
    brep::Tessellation ts;
    REQUIRE(brep::Tessellate(sub[0], 0.01, &ts, &why));
    RequireWindingMatchesNormals(ts);
    REQUIRE(TessellatedVolume(ts) == Approx(sphereVol - vref).epsilon(6e-3));

    std::vector<Solid> stubs;
    REQUIRE(brep::BooleanSubtract(cyl, sph, &stubs, &why));  // cylinder - sphere: two stubs
    REQUIRE(stubs.size() == 2);
    double stubTotal = 0.0;
    for (const Solid& st : stubs) {
      REQUIRE(brep::Validate(st) == Problem::Ok);
      REQUIRE_FALSE(brep::SelfIntersects(st));
      REQUIRE(CountOf(st).v == 4);
      REQUIRE(CountOf(st).f == 4);
      REQUIRE(brep::EulerCharacteristic(st) == 2);
      stubTotal += brep::ComputeMassProperties(st).volume;
    }
    REQUIRE(stubTotal == Approx(cylVol - vref).epsilon(3e-3));

    std::vector<Solid> uni;
    REQUIRE(brep::BooleanUnion(sph, cyl, &uni, &why));  // sphere u cylinder: ball with a boss each side
    REQUIRE(uni.size() == 1);
    REQUIRE(brep::Validate(uni[0]) == Problem::Ok);
    REQUIRE_FALSE(brep::SelfIntersects(uni[0]));
    REQUIRE(CountOf(uni[0]).v == 8);
    REQUIRE(CountOf(uni[0]).e == 14);
    REQUIRE(CountOf(uni[0]).f == 8);
    REQUIRE(brep::ComputeMassProperties(uni[0]).volume ==
            Approx(sphereVol + cylVol - vref).epsilon(3e-3));
    brep::Tessellation tu;
    REQUIRE(brep::Tessellate(uni[0], 0.01, &tu, &why));
    RequireWindingMatchesNormals(tu);
    REQUIRE(TessellatedVolume(tu) == Approx(sphereVol + cylVol - vref).epsilon(6e-3));
  }

  SECTION("a d < r plug on a tilted survey-magnitude frame") {
    const double dp = 1.0;
    const double rp = 2.0;
    const ucs::Ucs frame = TiltedAt(2.7e6, 9.1e6, 180.0);
    ucs::Ucs axis;
    REQUIRE(ucs::FromNormal(ucs::UcsToWorld(frame, Vec3{dp, 0, -12}), frame.zAxis, &axis));
    Solid sph;
    Solid cyl;
    REQUIRE(brep::MakeSphere(frame, Rs, &sph, &why));
    REQUIRE(brep::MakeCylinder(axis, rp, 24, &cyl, &why));
    std::vector<Solid> flat;
    Solid sphF;
    Solid cylF;
    REQUIRE(brep::MakeSphere(World(), Rs, &sphF, &why));
    REQUIRE(brep::MakeCylinder(At(dp, 0, -12), rp, 24, &cylF, &why));
    REQUIRE(brep::BooleanIntersect(sphF, cylF, &flat, &why));
    std::vector<Solid> out;
    REQUIRE(brep::BooleanIntersect(sph, cyl, &out, &why));
    REQUIRE(out.size() == 1);
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(out[0]).volume ==
            Approx(brep::ComputeMassProperties(flat[0]).volume).epsilon(1e-6));
  }

  SECTION("a cylinder cap that reaches into the sphere is refused, not mis-built") {
    // The cap at z = -2 sits h(=4) past the centre but still inside the sphere (Rs = 5), so the
    // clean spherical-ended barrel is not the answer here.
    Solid sph;
    Solid cyl;
    REQUIRE(brep::MakeSphere(World(), Rs, &sph, &why));
    REQUIRE(brep::MakeCylinder(At(0, 0, -2), r, 12, &cyl, &why));
    std::vector<Solid> out;
    REQUIRE_FALSE(brep::BooleanIntersect(sph, cyl, &out, &why));
  }
}

TEST_CASE("Curved B2b-2: sphere INTERSECT cylinder with an offset axis (the quartic)",
          "[brep][req314]") {
  Problem why = Problem::Ok;
  const double Rs = 10.0;
  const double r = 2.0;
  const double d = 5.0;  // axis offset: d > r (misses the pole), d + r < Rs (clears the equator)

  // Reference plug volume: integrate 2*sqrt(Rs^2 - x^2 - y^2) over the disk (x-d)^2 + y^2 <= r^2.
  auto plugVolume = [&]() {
    const int nRho = 1400;
    const int nTh = 1400;
    double v = 0.0;
    for (int i = 0; i < nRho; ++i) {
      const double rho = r * (i + 0.5) / nRho;
      for (int j = 0; j < nTh; ++j) {
        const double th = kTwoPiTest * (j + 0.5) / nTh;
        const double x = d + rho * std::cos(th);
        const double y = rho * std::sin(th);
        v += 2.0 * std::sqrt(std::max(0.0, Rs * Rs - x * x - y * y)) * rho * (r / nRho) *
             (kTwoPiTest / nTh);
      }
    }
    return v;
  };
  const double vref = plugVolume();

  SECTION("axis parallel to +z, offset by d in x - a clean through-plug") {
    Solid sph;
    Solid cyl;
    REQUIRE(brep::MakeSphere(World(), Rs, &sph, &why));
    REQUIRE(brep::MakeCylinder(At(d, 0, -12), r, 24, &cyl, &why));  // caps at z = +/-12 clear the sphere

    std::vector<Solid> out;
    REQUIRE(brep::BooleanIntersect(sph, cyl, &out, &why));
    REQUIRE(out.size() == 1);
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE_FALSE(brep::SelfIntersects(out[0]));
    REQUIRE(CountOf(out[0]).v == 4);
    REQUIRE(CountOf(out[0]).e == 6);
    REQUIRE(CountOf(out[0]).f == 4);
    REQUIRE(brep::EulerCharacteristic(out[0]) == 2);
    int isect = 0;
    for (const auto& e : out[0].edges)
      if (e.kind == brep::CurveKind::Intersection)
        ++isect;
    REQUIRE(isect == 4);

    const brep::MassProperties mp = brep::ComputeMassProperties(out[0]);
    REQUIRE(mp.valid);
    REQUIRE(mp.volume == Approx(vref).epsilon(2e-3));

    brep::Tessellation t;
    REQUIRE(brep::Tessellate(out[0], 0.01, &t, &why));
    RequireWindingMatchesNormals(t);
    REQUIRE(TessellatedVolume(t) == Approx(vref).epsilon(8e-3));

    std::vector<Solid> rev;
    REQUIRE(brep::BooleanIntersect(cyl, sph, &rev, &why));  // operand order does not matter
    REQUIRE(brep::ComputeMassProperties(rev[0]).volume == Approx(vref).epsilon(2e-3));
  }

  SECTION("the same plug on a tilted survey-magnitude frame and after Translate") {
    const ucs::Ucs frame = TiltedAt(3.5e6, 1.24e7, 250.0);
    ucs::Ucs axis;
    REQUIRE(ucs::FromNormal(ucs::UcsToWorld(frame, Vec3{d, 0, -12}), frame.zAxis, &axis));
    Solid sph;
    Solid cyl;
    REQUIRE(brep::MakeSphere(frame, Rs, &sph, &why));
    REQUIRE(brep::MakeCylinder(axis, r, 24, &cyl, &why));
    std::vector<Solid> out;
    REQUIRE(brep::BooleanIntersect(sph, cyl, &out, &why));
    REQUIRE(out.size() == 1);
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(out[0]).volume == Approx(vref).epsilon(2e-3));
    const brep::Solid moved = brep::Translate(out[0], Vec3{-3.5e6, -1.24e7, -250.0});
    REQUIRE(brep::Validate(moved) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(moved).volume == Approx(vref).epsilon(2e-3));
  }

  SECTION("sphere - cylinder is an off-centre hole drilled clean through, genus one") {
    Solid sph;
    Solid cyl;
    REQUIRE(brep::MakeSphere(World(), Rs, &sph, &why));
    REQUIRE(brep::MakeCylinder(At(d, 0, -12), r, 24, &cyl, &why));
    std::vector<Solid> out;
    REQUIRE(brep::BooleanSubtract(sph, cyl, &out, &why));
    REQUIRE(out.size() == 1);
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE_FALSE(brep::SelfIntersects(out[0]));
    REQUIRE(CountOf(out[0]).v == 6);
    REQUIRE(CountOf(out[0]).e == 10);
    REQUIRE(CountOf(out[0]).f == 4);
    REQUIRE(brep::EulerCharacteristic(out[0]) == 0);
    int isect = 0;
    for (const auto& e : out[0].edges)
      if (e.kind == brep::CurveKind::Intersection)
        ++isect;
    REQUIRE(isect == 4);

    const double want = 4.0 / 3.0 * kPi * Rs * Rs * Rs - vref;
    REQUIRE(brep::ComputeMassProperties(out[0]).volume == Approx(want).epsilon(2e-3));

    brep::Tessellation t;
    REQUIRE(brep::Tessellate(out[0], 0.01, &t, &why));
    RequireWindingMatchesNormals(t);
    REQUIRE(TessellatedVolume(t) == Approx(want).epsilon(8e-3));

    std::vector<Solid> rev;
    REQUIRE(brep::BooleanSubtract(sph, cyl, &rev, &why));
    REQUIRE(brep::ComputeMassProperties(rev[0]).volume == Approx(want).epsilon(2e-3));

    const ucs::Ucs frame = TiltedAt(3.5e6, 1.24e7, 250.0);
    ucs::Ucs axis;
    REQUIRE(ucs::FromNormal(ucs::UcsToWorld(frame, Vec3{d, 0, -12}), frame.zAxis, &axis));
    Solid sph2;
    Solid cyl2;
    REQUIRE(brep::MakeSphere(frame, Rs, &sph2, &why));
    REQUIRE(brep::MakeCylinder(axis, r, 24, &cyl2, &why));
    std::vector<Solid> far;
    REQUIRE(brep::BooleanSubtract(sph2, cyl2, &far, &why));
    REQUIRE(brep::Validate(far[0]) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(far[0]).volume == Approx(want).epsilon(2e-3));
    const brep::Solid moved = brep::Translate(far[0], Vec3{-3.5e6, -1.24e7, -250.0});
    REQUIRE(brep::Validate(moved) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(moved).volume == Approx(want).epsilon(2e-3));
  }

  SECTION("sphere union cylinder is a ball with an off-centre boss out each side") {
    Solid sph;
    Solid cyl;
    REQUIRE(brep::MakeSphere(World(), Rs, &sph, &why));
    REQUIRE(brep::MakeCylinder(At(d, 0, -12), r, 24, &cyl, &why));
    std::vector<Solid> out;
    REQUIRE(brep::BooleanUnion(sph, cyl, &out, &why));
    REQUIRE(out.size() == 1);
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE_FALSE(brep::SelfIntersects(out[0]));
    REQUIRE(CountOf(out[0]).v == 10);
    REQUIRE(CountOf(out[0]).e == 16);
    REQUIRE(CountOf(out[0]).f == 8);
    REQUIRE(brep::EulerCharacteristic(out[0]) == 2);
    int isect = 0;
    for (const auto& e : out[0].edges)
      if (e.kind == brep::CurveKind::Intersection)
        ++isect;
    REQUIRE(isect == 4);

    const double want = 4.0 / 3.0 * kPi * Rs * Rs * Rs + kPi * r * r * 24.0 - vref;
    REQUIRE(brep::ComputeMassProperties(out[0]).volume == Approx(want).epsilon(2e-3));

    brep::Tessellation t;
    REQUIRE(brep::Tessellate(out[0], 0.01, &t, &why));
    RequireWindingMatchesNormals(t);
    REQUIRE(TessellatedVolume(t) == Approx(want).epsilon(8e-3));

    std::vector<Solid> rev;
    REQUIRE(brep::BooleanUnion(cyl, sph, &rev, &why));  // operand order does not matter
    REQUIRE(brep::ComputeMassProperties(rev[0]).volume == Approx(want).epsilon(2e-3));
  }

  SECTION("cylinder - sphere with an offset axis leaves two stubs, each with a lens dimple") {
    Solid sph;
    Solid cyl;
    REQUIRE(brep::MakeSphere(World(), Rs, &sph, &why));
    REQUIRE(brep::MakeCylinder(At(d, 0, -12), r, 24, &cyl, &why));  // caps at z = +/-12 clear the sphere
    std::vector<Solid> out;
    REQUIRE(brep::BooleanSubtract(cyl, sph, &out, &why));
    REQUIRE(out.size() == 2);
    for (const auto& stub : out) {
      REQUIRE(brep::Validate(stub) == Problem::Ok);
      REQUIRE_FALSE(brep::SelfIntersects(stub));
      REQUIRE(CountOf(stub).v == 4);
      REQUIRE(CountOf(stub).e == 6);
      REQUIRE(CountOf(stub).f == 4);
      REQUIRE(brep::EulerCharacteristic(stub) == 2);
      int isect = 0;
      for (const auto& e : stub.edges)
        if (e.kind == brep::CurveKind::Intersection)
          ++isect;
      REQUIRE(isect == 2);
    }

    // Total kept volume = the whole cylinder minus the sphere-cylinder intersection plug.
    const double want = kPi * r * r * 24.0 - vref;
    double vol = 0.0;
    for (const auto& stub : out)
      vol += brep::ComputeMassProperties(stub).volume;
    REQUIRE(vol == Approx(want).epsilon(3e-3));

    double tvol = 0.0;
    for (const auto& stub : out) {
      brep::Tessellation t;
      REQUIRE(brep::Tessellate(stub, 0.01, &t, &why));
      RequireWindingMatchesNormals(t);
      tvol += TessellatedVolume(t);
    }
    REQUIRE(tvol == Approx(want).epsilon(1e-2));

    // A tilted survey-magnitude frame, then Translate back to the origin.
    const ucs::Ucs frame = TiltedAt(3.5e6, 1.24e7, 250.0);
    ucs::Ucs axis;
    REQUIRE(ucs::FromNormal(ucs::UcsToWorld(frame, Vec3{d, 0, -12}), frame.zAxis, &axis));
    Solid sph2;
    Solid cyl2;
    REQUIRE(brep::MakeSphere(frame, Rs, &sph2, &why));
    REQUIRE(brep::MakeCylinder(axis, r, 24, &cyl2, &why));
    std::vector<Solid> far;
    REQUIRE(brep::BooleanSubtract(cyl2, sph2, &far, &why));
    REQUIRE(far.size() == 2);
    double fvol = 0.0;
    for (const auto& stub : far) {
      REQUIRE(brep::Validate(stub) == Problem::Ok);
      const brep::Solid moved = brep::Translate(stub, Vec3{-3.5e6, -1.24e7, -250.0});
      REQUIRE(brep::Validate(moved) == Problem::Ok);
      fvol += brep::ComputeMassProperties(moved).volume;
    }
    REQUIRE(fvol == Approx(want).epsilon(3e-3));
  }

  SECTION("an offset cylinder - sphere with a cap inside the sphere is still refused") {
    Solid sph;
    Solid cyl;
    REQUIRE(brep::MakeSphere(World(), Rs, &sph, &why));
    REQUIRE(brep::MakeCylinder(At(d, 0, -4), r, 8, &cyl, &why));  // caps at z = +/-4 sit inside
    std::vector<Solid> out;
    REQUIRE_FALSE(brep::BooleanSubtract(cyl, sph, &out, &why));
  }
}

TEST_CASE("Curved B1: two coaxial cylinders - union and intersect", "[brep][req314]") {
  Problem why = Problem::Ok;
  std::vector<Solid> r;

  SECTION("equal radius, overlapping — union merges to one cylinder, intersect is the overlap") {
    Solid a;
    Solid b;
    REQUIRE(brep::MakeCylinder(World(), 3, 10, &a, &why));       // z[0,10]
    REQUIRE(brep::MakeCylinder(At(0, 0, 5), 3, 10, &b, &why));   // z[5,15]

    REQUIRE(brep::BooleanUnion(a, b, &r, &why));
    REQUIRE(r.size() == 1);
    REQUIRE(brep::Validate(r[0]) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(r[0]).volume == Approx(kPiT * 9.0 * 15.0).epsilon(1e-9));

    r.clear();
    REQUIRE(brep::BooleanIntersect(a, b, &r, &why));
    REQUIRE(r.size() == 1);
    REQUIRE(brep::ComputeMassProperties(r[0]).volume == Approx(kPiT * 9.0 * 5.0).epsilon(1e-9));
  }

  SECTION("different radius — union is a stepped stack") {
    Solid a;
    Solid b;
    REQUIRE(brep::MakeCylinder(World(), 4, 10, &a, &why));       // z[0,10] r4
    REQUIRE(brep::MakeCylinder(At(0, 0, 4), 2, 10, &b, &why));   // z[4,14] r2

    REQUIRE(brep::BooleanUnion(a, b, &r, &why));
    REQUIRE(r.size() == 1);
    REQUIRE(brep::Validate(r[0]) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(r[0]).volume ==
            Approx(kPiT * 16.0 * 10.0 + kPiT * 4.0 * 4.0).epsilon(1e-9));
    brep::Tessellation t;
    REQUIRE(brep::Tessellate(r[0], 0.02, &t, &why));
    RequireWindingMatchesNormals(t);

    r.clear();
    REQUIRE(brep::BooleanIntersect(a, b, &r, &why));
    REQUIRE(r.size() == 1);
    REQUIRE(brep::ComputeMassProperties(r[0]).volume == Approx(kPiT * 4.0 * 6.0).epsilon(1e-9));
  }

  SECTION("disjoint along the axis — union returns both") {
    Solid a;
    Solid b;
    REQUIRE(brep::MakeCylinder(World(), 3, 5, &a, &why));         // z[0,5]
    REQUIRE(brep::MakeCylinder(At(0, 0, 20), 3, 5, &b, &why));    // z[20,25]
    REQUIRE(brep::BooleanUnion(a, b, &r, &why));
    REQUIRE(r.size() == 2);
    r.clear();
    REQUIRE_FALSE(brep::BooleanIntersect(a, b, &r, &why));
    REQUIRE(why == Problem::BooleanEmptyResult);
  }
}

TEST_CASE("Curved B2a: coaxial SUBTRACT bores a tube and a counterbore", "[brep][req314]") {
  Problem why = Problem::Ok;
  std::vector<Solid> r;

  SECTION("a narrower cylinder through the whole length is a tube") {
    Solid a;
    Solid b;
    REQUIRE(brep::MakeCylinder(World(), 4, 10, &a, &why));           // z[0,10] r4
    REQUIRE(brep::MakeCylinder(At(0, 0, -1), 2, 12, &b, &why));      // z[-1,11] r2, clears both ends
    REQUIRE(brep::BooleanSubtract(a, b, &r, &why));
    REQUIRE(r.size() == 1);
    REQUIRE(brep::Validate(r[0]) == Problem::Ok);
    REQUIRE_FALSE(brep::SelfIntersects(r[0]));
    REQUIRE(brep::ComputeMassProperties(r[0]).volume ==
            Approx(kPiT * (16.0 - 4.0) * 10.0).epsilon(1e-9));  // pi (rA^2 - rB^2) L
    brep::Tessellation t;
    REQUIRE(brep::Tessellate(r[0], 0.05, &t, &why));
    RequireWindingMatchesNormals(t);
  }

  SECTION("a narrower cylinder into one end is a counterbore (blind)") {
    Solid a;
    Solid b;
    REQUIRE(brep::MakeCylinder(World(), 4, 10, &a, &why));           // z[0,10] r4
    REQUIRE(brep::MakeCylinder(At(0, 0, -1), 2, 7, &b, &why));       // z[-1,6] r2, opens at z=0 only
    REQUIRE(brep::BooleanSubtract(a, b, &r, &why));
    REQUIRE(r.size() == 1);
    REQUIRE(brep::Validate(r[0]) == Problem::Ok);
    // removed = the bore inside A: z[0,6] * pi rB^2 = pi 4 * 6
    REQUIRE(brep::ComputeMassProperties(r[0]).volume ==
            Approx(kPiT * 16.0 * 10.0 - kPiT * 4.0 * 6.0).epsilon(1e-9));
  }

  SECTION("a wider cylinder over the middle splits A in two") {
    Solid a;
    Solid b;
    REQUIRE(brep::MakeCylinder(World(), 2, 12, &a, &why));           // z[0,12] r2
    REQUIRE(brep::MakeCylinder(At(0, 0, 4), 3, 4, &b, &why));        // z[4,8] r3 > rA
    REQUIRE(brep::BooleanSubtract(a, b, &r, &why));
    REQUIRE(r.size() == 2);
    REQUIRE(brep::ComputeMassProperties(r[0]).volume == Approx(kPiT * 4.0 * 4.0).epsilon(1e-9));
    REQUIRE(brep::ComputeMassProperties(r[1]).volume == Approx(kPiT * 4.0 * 4.0).epsilon(1e-9));
  }

  SECTION("a fully-internal narrower cylinder (a sealed cavity) is refused") {
    Solid a;
    Solid b;
    REQUIRE(brep::MakeCylinder(World(), 4, 10, &a, &why));
    REQUIRE(brep::MakeCylinder(At(0, 0, 3), 2, 4, &b, &why));        // z[3,7], both ends inside A
    REQUIRE_FALSE(brep::BooleanSubtract(a, b, &r, &why));
    REQUIRE(why == Problem::BooleanCurvedFace);
  }
}

TEST_CASE("Curved B1: a sphere cut by one face of a box - cap and boss", "[brep][req314]") {
  Problem why = Problem::Ok;
  Solid sphere;
  Solid box;
  REQUIRE(brep::MakeSphere(World(), 5, &sphere, &why));       // centre origin, r 5
  REQUIRE(brep::MakeBox(At(0, 0, 2), 20, 20, 10, &box, &why)); // z[2,12], x,y[-10,10]
  std::vector<Solid> r;

  SECTION("INTERSECT is the spherical cap inside the box") {
    REQUIRE(brep::BooleanIntersect(sphere, box, &r, &why));
    REQUIRE(r.size() == 1);
    REQUIRE(brep::Validate(r[0]) == Problem::Ok);
    // Cap of height h = r - d = 3 (d = 2): V = pi h^2 (3r - h) / 3.
    REQUIRE(brep::ComputeMassProperties(r[0]).volume ==
            Approx(kPiT * 9.0 * (15.0 - 3.0) / 3.0).epsilon(1e-6));
    brep::Tessellation t;
    REQUIRE(brep::Tessellate(r[0], 0.02, &t, &why));
    RequireWindingMatchesNormals(t);
  }

  SECTION("UNION is a boss - the box plus the cap that pokes out the bored face") {
    REQUIRE(brep::BooleanUnion(sphere, box, &r, &why));
    REQUIRE(r.size() == 1);
    REQUIRE(brep::Validate(r[0]) == Problem::Ok);
    // Outside cap height h = r + d = 7: box 4000 + pi 49 (15 - 7) / 3.
    REQUIRE(brep::ComputeMassProperties(r[0]).volume ==
            Approx(4000.0 + kPiT * 49.0 * 8.0 / 3.0).epsilon(1e-6));
    brep::Tessellation t;
    REQUIRE(brep::Tessellate(r[0], 0.02, &t, &why));
    RequireWindingMatchesNormals(t);
  }

  SECTION("SUBTRACT scoops a spherical dimple out of the box face (B2a)") {
    REQUIRE(brep::BooleanSubtract(box, sphere, &r, &why));
    REQUIRE(r.size() == 1);
    REQUIRE(brep::Validate(r[0]) == Problem::Ok);
    REQUIRE_FALSE(brep::SelfIntersects(r[0]));
    // removed = the cap inside the box, height h = r - d = 3: V = pi h^2 (3r - h) / 3
    REQUIRE(brep::ComputeMassProperties(r[0]).volume ==
            Approx(4000.0 - kPiT * 9.0 * (15.0 - 3.0) / 3.0).epsilon(1e-6));
    brep::Tessellation t;
    REQUIRE(brep::Tessellate(r[0], 0.05, &t, &why));
    RequireWindingMatchesNormals(t);
  }

  SECTION("SUBTRACT the other way (sphere - box) is still refused") {
    REQUIRE_FALSE(brep::BooleanSubtract(sphere, box, &r, &why));
    REQUIRE(why == Problem::BooleanCurvedFace);
  }
}

TEST_CASE("Curved B1: a sphere against a box - the refused and trivial cases", "[brep][req314]") {
  Problem why = Problem::Ok;
  Solid sphere;
  std::vector<Solid> r;

  SECTION("a sphere straddling a box corner (many cutting planes) is refused") {
    REQUIRE(brep::MakeSphere(World(), 5, &sphere, &why));
    Solid smallBox;
    REQUIRE(brep::MakeBox(World(), 6, 6, 6, &smallBox, &why));  // x,y[-3,3] z[0,6]
    REQUIRE_FALSE(brep::BooleanUnion(sphere, smallBox, &r, &why));
    REQUIRE(why == Problem::BooleanCurvedFace);
  }

  SECTION("a sphere wholly inside a box - intersect is the sphere, union is the box") {
    REQUIRE(brep::MakeSphere(At(0, 0, 50), 5, &sphere, &why));
    Solid bigBox;
    REQUIRE(brep::MakeBox(World(), 100, 100, 100, &bigBox, &why));
    REQUIRE(brep::BooleanIntersect(sphere, bigBox, &r, &why));
    REQUIRE(r.size() == 1);
    REQUIRE(brep::ComputeMassProperties(r[0]).volume ==
            Approx(4.0 / 3.0 * kPiT * 125.0).epsilon(1e-9));
    r.clear();
    REQUIRE(brep::BooleanUnion(sphere, bigBox, &r, &why));
    REQUIRE(r.size() == 1);
    REQUIRE(brep::ComputeMassProperties(r[0]).volume == Approx(1.0e6).epsilon(1e-9));
  }

  SECTION("a sphere far from the box - disjoint") {
    REQUIRE(brep::MakeSphere(At(100, 0, 0), 5, &sphere, &why));
    Solid box;
    REQUIRE(brep::MakeBox(World(), 6, 6, 6, &box, &why));
    REQUIRE(brep::BooleanUnion(sphere, box, &r, &why));
    REQUIRE(r.size() == 2);
  }
}

TEST_CASE("Curved B2a: a drilled hole stays exact at survey coordinate magnitude, and survives Translate",
          "[brep][req314]") {
  Problem why = Problem::Ok;
  Solid box;
  Solid cyl;
  REQUIRE(brep::MakeBox(At(3.5e6, 1.24e7, 0), 10, 10, 10, &box, &why));
  REQUIRE(brep::MakeCylinder(At(3.5e6, 1.24e7, -5), 2, 20, &cyl, &why));
  std::vector<Solid> r;
  REQUIRE(brep::BooleanSubtract(box, cyl, &r, &why));
  REQUIRE(r.size() == 1);
  REQUIRE(brep::Validate(r[0]) == Problem::Ok);
  REQUIRE(brep::ComputeMassProperties(r[0]).volume ==
          Approx(1000.0 - kPiT * 4.0 * 10.0).epsilon(1e-6));

  // Translate must carry the inward flag and every coordinate (REQ-101 rebase).
  const brep::Solid moved = brep::Translate(r[0], Vec3{-3.5e6, -1.24e7, 0});
  REQUIRE(brep::Validate(moved) == Problem::Ok);
  bool sawInward = false;
  for (const auto& f : moved.faces)
    if (f.surface.inward)
      sawInward = true;
  REQUIRE(sawInward);
  REQUIRE(brep::ComputeMassProperties(moved).volume ==
          Approx(1000.0 - kPiT * 4.0 * 10.0).epsilon(1e-9));
}

TEST_CASE("Curved B1: a boss stays exact at survey coordinate magnitude", "[brep][req314]") {
  Problem why = Problem::Ok;
  Solid box;
  Solid cyl;
  REQUIRE(brep::MakeBox(At(3.5e6, 1.24e7, 0), 10, 10, 10, &box, &why));
  REQUIRE(brep::MakeCylinder(At(3.5e6, 1.24e7, -5), 2, 20, &cyl, &why));
  std::vector<Solid> r;
  REQUIRE(brep::BooleanUnion(box, cyl, &r, &why));
  REQUIRE(r.size() == 1);
  REQUIRE(brep::Validate(r[0]) == Problem::Ok);
  REQUIRE(brep::ComputeMassProperties(r[0]).volume ==
          Approx(1000.0 + kPiT * 4.0 * 10.0).epsilon(1e-6));
}

TEST_CASE("3D subtraction with circles as cylindrical cutters", "[brep][circle-subtract]") {
  brep::Problem why = brep::Problem::Ok;
  brep::Solid box;
  REQUIRE(brep::MakeBox(ucs::Ucs{}, 10, 10, 10, &box, &why));
  const double r = 2.0;
  brep::Vec3 centre{0, 0, 5};
  brep::Vec3 normal{0, 0, 1};
  brep::Solid holed;
  REQUIRE(brep::SubtractCircleThrough(box, centre, normal, r, &holed, &why));
  REQUIRE(brep::Validate(holed) == brep::Problem::Ok);
  const double vol = brep::ComputeMassProperties(holed).volume;
  const double boxVol = 10 * 10 * 10;
  // Hole is through the top/bottom faces: cylinder of radius r through height 10
  const double holeVol = 3.141592653589793 * r * r * 10.0;
  REQUIRE(vol == Catch::Approx(boxVol - holeVol).epsilon(0.02));

  SECTION("tilted circle normal") {
    brep::Vec3 nTilt{0.3, 0.4, 0.8660254};
    brep::Solid holedTilt;
    REQUIRE(brep::SubtractCircleThrough(box, centre, nTilt, r, &holedTilt, &why));
    REQUIRE(brep::Validate(holedTilt) == brep::Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(holedTilt).valid);
  }

  SECTION("invalid radius refused") {
    brep::Solid bad;
    REQUIRE_FALSE(brep::SubtractCircleThrough(box, centre, normal, -1.0, &bad, &why));
    REQUIRE(why == brep::Problem::NonPositiveRadius);
  }

  SECTION("explicit depth variant") {
    brep::Solid holed2;
    brep::Vec3 c2{0,0,0};
    REQUIRE(brep::SubtractCircle(box, c2, normal, r, 10.0, &holed2, &why));
    REQUIRE(brep::Validate(holed2) == brep::Problem::Ok);
  }
}

TEST_CASE("A cylinder that ends inside a stepped solid cuts a hole that deep", "[brep][circle-subtract]") {
  brep::Problem why = brep::Problem::Ok;
  brep::Solid slab, pedestal;
  ucs::Ucs high;
  high.origin = brep::Vec3{0.0, 0.0, 1.5};
  REQUIRE(brep::MakeBox(ucs::Ucs{}, 12, 8, 1.5, &slab, &why));
  REQUIRE(brep::MakeBox(high, 8, 4, 2, &pedestal, &why));
  std::vector<brep::Solid> u;
  REQUIRE(brep::BooleanUnion(slab, pedestal, &u, &why));
  REQUIRE(u.size() == 1);
  const double whole = 208.0;
  const auto hole = [](double r, double depth) { return 3.141592653589793 * r * r * depth; };

  // However far it stands above the top, the hole is 1.5 deep. Then a second one beside it.
  for (const double top : {3.75, 4.0}) {
    brep::Solid first, second;
    REQUIRE(brep::SubtractBlindBore(u[0], {-3.5, -1.5, 2.0}, {-3.5, -1.5, top}, 0.15, &first, &why));
    CHECK(brep::Validate(first) == brep::Problem::Ok);
    CHECK(brep::ComputeMassProperties(first).volume == Catch::Approx(whole - hole(0.15, 1.5)).epsilon(1e-9));
    REQUIRE(brep::SubtractBlindBore(first, {3.5, -1.5, top}, {3.5, -1.5, 2.0}, 0.15, &second, &why));
    CHECK(brep::ComputeMassProperties(second).volume == Catch::Approx(whole - 2 * hole(0.15, 1.5)).epsilon(1e-9));
    // Across the first hole, or out through the side, is not a blind bore.
    brep::Solid none;
    CHECK_FALSE(brep::SubtractBlindBore(first, {-3.4, -1.5, 2.0}, {-3.4, -1.5, top}, 0.15, &none, &why));
    CHECK_FALSE(brep::SubtractBlindBore(u[0], {-3.95, -1.5, 2.0}, {-3.95, -1.5, top}, 0.15, &none, &why));
  }
  // A bolt at every corner, each cut into the result of the last, with the slab's corner on the origin.
  brep::Solid bolted;
  ucs::Ucs footing, pier;
  footing.origin = brep::Vec3{6.0, 4.0, 0.0};
  pier.origin = brep::Vec3{6.0, 4.0, 1.5};
  REQUIRE(brep::MakeBox(footing, 12, 8, 1.5, &slab, &why));
  REQUIRE(brep::MakeBox(pier, 8, 4, 2, &pedestal, &why));
  std::vector<brep::Solid> pad;
  REQUIRE(brep::BooleanUnion(slab, pedestal, &pad, &why));
  bolted = pad.at(0);
  for (const brep::Vec3& at : {brep::Vec3{2.5, 2.5, 0}, brep::Vec3{9.5, 2.5, 0}, brep::Vec3{2.5, 5.5, 0},
                               brep::Vec3{9.5, 5.5, 0}}) {
    brep::Solid next;
    REQUIRE(brep::SubtractBlindBore(bolted, {at.x, at.y, 2.5}, {at.x, at.y, 4.0}, 0.15, &next, &why));
    bolted = next;
  }
  CHECK(brep::ComputeMassProperties(bolted).volume == Catch::Approx(whole - 4 * hole(0.15, 1.0)).epsilon(1e-9));
  // Flush, clear of the solid, buried in it, or right through it: left to the callers that handle those.
  brep::Solid none;
  CHECK_FALSE(brep::SubtractBlindBore(u[0], {-3.5, -1.5, 2.0}, {-3.5, -1.5, 3.5}, 0.15, &none, &why));
  CHECK_FALSE(brep::SubtractBlindBore(u[0], {0, 0, 4.0}, {0, 0, 5.0}, 0.15, &none, &why));
  CHECK_FALSE(brep::SubtractBlindBore(u[0], {0, 0, 1.0}, {0, 0, 2.0}, 0.15, &none, &why));
  CHECK_FALSE(brep::SubtractBlindBore(u[0], {0, 0, -1.0}, {0, 0, 4.0}, 0.15, &none, &why));
}

TEST_CASE("A blind bore that would run on into another arm of the solid is refused", "[brep][circle-subtract]") {
  brep::Problem why = brep::Problem::Ok;
  // A C on its side: a floor to z 2, a wall at one end, and a roof from z 5 to z 6.
  brep::Solid floor, wall, roof;
  ucs::Ucs atWall, atRoof;
  atWall.origin = brep::Vec3{-5.0, 0.0, 2.0};
  atRoof.origin = brep::Vec3{0.0, 0.0, 5.0};
  REQUIRE(brep::MakeBox(ucs::Ucs{}, 12, 8, 2, &floor, &why));
  REQUIRE(brep::MakeBox(atWall, 2, 8, 3, &wall, &why));
  REQUIRE(brep::MakeBox(atRoof, 12, 8, 1, &roof, &why));
  std::vector<brep::Solid> low, c;
  REQUIRE(brep::BooleanUnion(floor, wall, &low, &why));
  REQUIRE(brep::BooleanUnion(low.at(0), roof, &c, &why));
  brep::Solid out;
  CHECK(brep::SubtractBlindBore(c.at(0), {2, 0, 1.0}, {2, 0, 4.5}, 0.5, &out, &why));  // stops in the open
  CHECK_FALSE(brep::SubtractBlindBore(c.at(0), {2, 0, 1.0}, {2, 0, 5.5}, 0.5, &out, &why));
  CHECK_FALSE(brep::SubtractBlindBore(c.at(0), {2, 0, 1.0}, {2, 0, 9.0}, 0.5, &out, &why));
}

TEST_CASE("SUBTRACT short PRESSPULL cylinder via through-hole fallback", "[brep][circle-subtract]") {
  brep::Problem why;
  brep::Solid box;
  REQUIRE(brep::MakeBox(ucs::Ucs{},10,10,10,&box,&why));
  ucs::Ucs fr; REQUIRE(ucs::FromNormal(brep::Vec3{0,0,5}, brep::Vec3{0,0,1}, &fr));
  brep::Solid cyl;
  REQUIRE(brep::MakeCylinder(fr, 2.0, 0.005, &cyl, &why));
  std::vector<brep::Solid> r;
  REQUIRE_FALSE(brep::BooleanSubtract(box,cyl,&r,&why));
  REQUIRE(why==brep::Problem::BooleanCurvedFace);
  brep::Solid cut;
  REQUIRE(brep::SubtractCircleThrough(box, brep::Vec3{0,0,5}, brep::Vec3{0,0,1}, 2.0, &cut, &why));
  REQUIRE(brep::Validate(cut)==brep::Problem::Ok);
  double vol = brep::ComputeMassProperties(cut).volume;
  REQUIRE(vol == Catch::Approx(1000 - 3.141592653589793*4*10).epsilon(0.02));
}

// issue #497 / REQ-339, ADR-057: a radial cross-hole through a coaxial cylinder stack — the gap
// left after 338a (which covers only an AXIAL bore through a composite target). The cutter's axis
// is perpendicular to the stack's own axis and passes through it.
TEST_CASE("Radial cross-hole entirely inside one segment of a coaxial stack (issue #497)",
         "[brep][req339][issue497]") {
  brep::Problem why = brep::Problem::Ok;
  // A 3-segment stack: r1[0,4], r2[4,8] (wide), r3[8,12] — the hole sits fully inside the middle,
  // wide segment, far from both shoulders.
  ucs::Ucs f1; f1.origin = brep::Vec3{0, 0, 0};
  brep::Solid s1; REQUIRE(brep::MakeCylinder(f1, 1.0, 4.0, &s1, &why));
  ucs::Ucs f2; f2.origin = brep::Vec3{0, 0, 4};
  brep::Solid s2; REQUIRE(brep::MakeCylinder(f2, 2.0, 4.0, &s2, &why));
  ucs::Ucs f3; f3.origin = brep::Vec3{0, 0, 8};
  brep::Solid s3; REQUIRE(brep::MakeCylinder(f3, 1.5, 4.0, &s3, &why));

  std::vector<brep::Solid> u1;
  REQUIRE(brep::BooleanUnion(s1, s2, &u1, &why));
  REQUIRE(u1.size() == 1);
  std::vector<brep::Solid> u2;
  REQUIRE(brep::BooleanUnion(u1[0], s3, &u2, &why));
  REQUIRE(u2.size() == 1);
  brep::Solid stack = std::move(u2[0]);
  REQUIRE(brep::Validate(stack) == brep::Problem::Ok);

  const double r = 0.5;
  const brep::Vec3 centre{0.0, 0.0, 6.0};  // z=6, mid-way through the wide segment [4,8]
  const brep::Vec3 axis{1.0, 0.0, 0.0};    // perpendicular to the stack's Z axis, zero offset

  brep::Solid cut;
  REQUIRE(brep::SubtractRadialCrossHoleThroughStack(stack, centre, axis, r, &cut, &why));
  CHECK(brep::Validate(cut) == brep::Problem::Ok);
  CHECK_FALSE(brep::SelfIntersects(cut));

  // Ground truth for the drilled middle segment: reuse the EXISTING, already-proven bare-cylinder
  // branch-pipe recogniser directly, rather than re-deriving the removed volume by hand.
  ucs::Ucs midFrame; midFrame.origin = brep::Vec3{0, 0, 4};
  brep::Solid midBare;
  REQUIRE(brep::MakeCylinder(midFrame, 2.0, 4.0, &midBare, &why));
  ucs::Ucs cutterFrame;
  REQUIRE(ucs::FromNormal(brep::Vec3{-4.0, 0.0, 6.0}, brep::Vec3{1.0, 0.0, 0.0}, &cutterFrame));
  brep::Solid cutter;
  REQUIRE(brep::MakeCylinder(cutterFrame, r, 8.0, &cutter, &why));
  std::vector<brep::Solid> drilledMid;
  REQUIRE(brep::BooleanSubtract(midBare, cutter, &drilledMid, &why));
  REQUIRE(drilledMid.size() == 1);
  const double midDrilledVol = brep::ComputeMassProperties(drilledMid[0]).volume;

  const double pi = 3.141592653589793;
  const double expected = pi * 1.0 * 1.0 * 4.0 + midDrilledVol + pi * 1.5 * 1.5 * 4.0;
  const double vol = brep::ComputeMassProperties(cut).volume;
  CHECK(vol == Catch::Approx(expected).epsilon(1e-4));
}

// A hole crossing the shoulder between two differently-radiused segments (REQ-339, GitHub issue
// #504, continuing #497): the wall's own mouth curve there is clipped by a second bound (the
// shoulder plane) via `IsectStripAt`'s extension, and the shape is cut as one welded solid.
TEST_CASE("Radial cross-hole crossing exactly one shoulder cuts correctly (issue #504)",
         "[brep][req339][issue504]") {
  brep::Problem why = brep::Problem::Ok;
  // A 3-segment stack: r1[0,4]=1.5, r2[4,8]=2.5 (wide), r3[8,12]=1.0 — the hole crosses the FIRST
  // shoulder (z=4), sitting partly in segment 1 and partly in segment 2, clear of the second.
  ucs::Ucs f1; f1.origin = brep::Vec3{0, 0, 0};
  brep::Solid s1; REQUIRE(brep::MakeCylinder(f1, 1.5, 4.0, &s1, &why));
  ucs::Ucs f2; f2.origin = brep::Vec3{0, 0, 4};
  brep::Solid s2; REQUIRE(brep::MakeCylinder(f2, 2.5, 4.0, &s2, &why));
  ucs::Ucs f3; f3.origin = brep::Vec3{0, 0, 8};
  brep::Solid s3; REQUIRE(brep::MakeCylinder(f3, 1.0, 4.0, &s3, &why));
  std::vector<brep::Solid> u1;
  REQUIRE(brep::BooleanUnion(s1, s2, &u1, &why));
  REQUIRE(u1.size() == 1);
  std::vector<brep::Solid> u2;
  REQUIRE(brep::BooleanUnion(u1[0], s3, &u2, &why));
  REQUIRE(u2.size() == 1);
  brep::Solid stack = std::move(u2[0]);
  REQUIRE(brep::Validate(stack) == brep::Problem::Ok);

  const double r = 0.8;
  const double zh = 3.5;  // shoulder at z=4 falls inside [zh-r, zh+r] = [2.7, 4.3]
  const brep::Vec3 centre{0.0, 0.0, zh};
  const brep::Vec3 axis{1.0, 0.0, 0.0};

  brep::Solid cut;
  REQUIRE(brep::SubtractRadialCrossHoleThroughStack(stack, centre, axis, r, &cut, &why));
  CHECK(brep::Validate(cut) == brep::Problem::Ok);
  CHECK_FALSE(brep::SelfIntersects(cut));

  // Ground truth (REQ-101), by an INDEPENDENT method entirely outside the kernel's own integrator:
  // slice along the stack axis and integrate the remaining cross-sectional area at each z with a
  // plain Simpson's rule, using elementary circular-segment geometry rather than anything from
  // `brep.cpp`. At a given z, the wall radius is 1.5 below the shoulder (z=4) and 2.5 above it; the
  // radial hole (centred at zh, radius r, running along X) removes the |Y| < sqrt(r^2-(z-zh)^2)
  // strip, leaving the two circular segments beyond it.
  auto circularSegmentArea = [](double R, double h) {  // area where Y >= h inside a disk of radius R
    if (h >= R) return 0.0;
    if (h <= -R) return 3.141592653589793 * R * R;
    return R * R * std::acos(h / R) - h * std::sqrt(std::max(0.0, R * R - h * h));
  };
  auto crossSectionArea = [&](double z) {
    const double R = z < 4.0 ? 1.5 : (z < 8.0 ? 2.5 : 1.0);
    const double dz = z - zh;
    if (std::fabs(dz) >= r) return 3.141592653589793 * R * R;
    const double yh = std::sqrt(std::max(0.0, r * r - dz * dz));
    return 2.0 * circularSegmentArea(R, yh);
  };
  const int n = 40000;  // even, for Simpson's rule
  const double z0 = 0.0, z1 = 12.0;
  double expected = crossSectionArea(z0) + crossSectionArea(z1);
  for (int i = 1; i < n; ++i) {
    const double z = z0 + (z1 - z0) * i / n;
    expected += crossSectionArea(z) * (i % 2 == 0 ? 2.0 : 4.0);
  }
  expected *= (z1 - z0) / n / 3.0;

  const double vol = brep::ComputeMassProperties(cut).volume;
  CHECK(vol == Catch::Approx(expected).epsilon(1e-4));
}

TEST_CASE("Radial cross-hole spanning more than one shoulder still refuses (issue #504)",
         "[brep][req339][issue504]") {
  brep::Problem why = brep::Problem::Ok;
  ucs::Ucs f1; f1.origin = brep::Vec3{0, 0, 0};
  brep::Solid s1; REQUIRE(brep::MakeCylinder(f1, 1.0, 3.0, &s1, &why));
  ucs::Ucs f2; f2.origin = brep::Vec3{0, 0, 3};
  brep::Solid s2; REQUIRE(brep::MakeCylinder(f2, 2.0, 1.0, &s2, &why));  // thin middle segment
  ucs::Ucs f3; f3.origin = brep::Vec3{0, 0, 4};
  brep::Solid s3; REQUIRE(brep::MakeCylinder(f3, 1.5, 3.0, &s3, &why));
  std::vector<brep::Solid> u1;
  REQUIRE(brep::BooleanUnion(s1, s2, &u1, &why));
  REQUIRE(u1.size() == 1);
  std::vector<brep::Solid> u2;
  REQUIRE(brep::BooleanUnion(u1[0], s3, &u2, &why));
  REQUIRE(u2.size() == 1);
  brep::Solid stack = std::move(u2[0]);
  REQUIRE(brep::Validate(stack) == brep::Problem::Ok);

  const double r = 0.9;  // wide enough to reach both shoulders (z=3 and z=4) from the middle
  const brep::Vec3 centre{0.0, 0.0, 3.5};
  const brep::Vec3 axis{1.0, 0.0, 0.0};

  brep::Solid cut;
  CHECK_FALSE(brep::SubtractRadialCrossHoleThroughStack(stack, centre, axis, r, &cut, &why));
}

TEST_CASE("Radial cross-hole through a coaxial stack refuses when out of scope (issue #497)",
         "[brep][req339][issue497]") {
  brep::Problem why = brep::Problem::Ok;
  ucs::Ucs f1; f1.origin = brep::Vec3{0, 0, 0};
  brep::Solid s1; REQUIRE(brep::MakeCylinder(f1, 1.0, 4.0, &s1, &why));
  ucs::Ucs f2; f2.origin = brep::Vec3{0, 0, 4};
  brep::Solid s2; REQUIRE(brep::MakeCylinder(f2, 1.5, 4.0, &s2, &why));
  std::vector<brep::Solid> u1;
  REQUIRE(brep::BooleanUnion(s1, s2, &u1, &why));
  brep::Solid stack = std::move(u1[0]);

  brep::Solid cut;
  SECTION("offset cutter axis (does not pass through the stack axis)") {
    CHECK_FALSE(brep::SubtractRadialCrossHoleThroughStack(
        stack, brep::Vec3{0.5, 0.0, 2.0}, brep::Vec3{1, 0, 0}, 0.3, &cut, &why));
  }
  SECTION("cutter axis not perpendicular to the stack axis") {
    CHECK_FALSE(brep::SubtractRadialCrossHoleThroughStack(
        stack, brep::Vec3{0.0, 0.0, 2.0}, brep::Vec3{1, 0, 1}, 0.3, &cut, &why));
  }
}

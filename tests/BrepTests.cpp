#include "BrepTestFixtures.hpp"

// The B-rep solid kernel (REQ-313 / ADR-045, GitHub issue #146 — Phase 3 of #120).
//
// Everything below runs with no window, no GL context and no document, which is the property the
// requirement exists to protect. Two whole classes of defect are only catchable here:
//
//   1. A shell that is not closed, or whose faces disagree about which way an edge runs. On screen
//      that renders as a perfectly ordinary-looking solid; it goes wrong later, in a volume report
//      or a Phase 4 boolean, far from the command that built it.
//   2. A volume or surface area that is *plausible*. A sphere whose volume is off by 3% looks
//      exactly like one that is right. So every figure here is asserted against the closed form,
//      not against a previously-recorded output.
//
// The tessellation cross-check is deliberately independent: it re-derives each volume from the
// triangles by the divergence theorem, so the analytic integrals and the triangulation have to
// agree with each other as well as with the textbook.

// ---------------------------------------------------------------------------
// The seven primitives: topology, then the two numbers a user actually reads.
// ---------------------------------------------------------------------------

TEST_CASE("Box is a closed solid with exact volume and area", "[brep][req313]") {
  Solid s;
  Problem why = Problem::Ok;
  REQUIRE(brep::MakeBox(World(), 20.0, 10.0, 8.0, &s, &why));
  REQUIRE(why == Problem::Ok);

  RequireSolid(s, Counts{8, 12, 6}, 2, 20.0 * 10.0 * 8.0,
               2.0 * (20.0 * 10.0 + 20.0 * 8.0 + 10.0 * 8.0));
  REQUIRE(s.recipe.kind == brep::PrimitiveKind::Box);
  REQUIRE(s.recipe.length == Approx(20.0));
  REQUIRE(s.shells.size() == 1);
  REQUIRE(s.shells[0].faces.size() == 6);
}

TEST_CASE("Wedge is a closed solid with exact volume and area", "[brep][req313]") {
  const double L = 12.0;
  const double W = 5.0;
  const double H = 9.0;
  Solid s;
  Problem why = Problem::Ok;
  REQUIRE(brep::MakeWedge(World(), L, W, H, &s, &why));

  const double area = L * W                              // base
                      + W * std::sqrt(L * L + H * H)     // the slope
                      + W * H                            // the vertical back
                      + L * H;                           // two triangular ends
  RequireSolid(s, Counts{6, 9, 5}, 2, 0.5 * L * W * H, area);
}

TEST_CASE("Pyramid on a square base is a closed solid with exact volume and area", "[brep][req313]") {
  const int n = 4;
  const double r = 6.0;
  const double h = 15.0;
  Solid s;
  Problem why = Problem::Ok;
  REQUIRE(brep::MakePyramid(World(), n, r, 0.0, h, &s, &why));

  const double baseArea = 0.5 * n * r * r * std::sin(2.0 * kPi / n);
  const double side = 2.0 * r * std::sin(kPi / n);
  const double apothem = r * std::cos(kPi / n);
  const double slant = std::sqrt(h * h + apothem * apothem);
  RequireSolid(s, Counts{5, 8, 5}, 2, baseArea * h / 3.0, baseArea + 0.5 * n * side * slant);
}

TEST_CASE("Truncated pyramid is a closed solid with exact volume and area", "[brep][req313]") {
  const int n = 6;
  const double r0 = 8.0;
  const double r1 = 3.0;
  const double h = 4.0;
  Solid s;
  Problem why = Problem::Ok;
  REQUIRE(brep::MakePyramid(World(), n, r0, r1, h, &s, &why));

  const double a0 = 0.5 * n * r0 * r0 * std::sin(2.0 * kPi / n);
  const double a1 = 0.5 * n * r1 * r1 * std::sin(2.0 * kPi / n);
  const double s0 = 2.0 * r0 * std::sin(kPi / n);
  const double s1 = 2.0 * r1 * std::sin(kPi / n);
  const double dApothem = (r0 - r1) * std::cos(kPi / n);
  const double slant = std::sqrt(h * h + dApothem * dApothem);
  const double lateral = n * 0.5 * (s0 + s1) * slant;
  RequireSolid(s, Counts{2 * n, 3 * n, n + 2}, 2,
               (h / 3.0) * (a0 + a1 + std::sqrt(a0 * a1)), a0 + a1 + lateral);
}

TEST_CASE("Cylinder is a closed solid with exact volume and area", "[brep][req313]") {
  const double r = 4.0;
  const double h = 25.0;
  Solid s;
  Problem why = Problem::Ok;
  REQUIRE(brep::MakeCylinder(World(), r, h, &s, &why));

  RequireSolid(s, Counts{4, 6, 4}, 2, kPi * r * r * h, 2.0 * kPi * r * r + 2.0 * kPi * r * h);
}

TEST_CASE("Cone with an apex is a closed solid with exact volume and area", "[brep][req313]") {
  const double r = 3.0;
  const double h = 11.0;
  Solid s;
  Problem why = Problem::Ok;
  REQUIRE(brep::MakeCone(World(), r, 0.0, h, &s, &why));

  RequireSolid(s, Counts{3, 4, 3}, 2, kPi * r * r * h / 3.0,
               kPi * r * r + kPi * r * std::sqrt(r * r + h * h));
}

TEST_CASE("Truncated cone is a closed solid with exact volume and area", "[brep][req313]") {
  const double r0 = 7.0;
  const double r1 = 2.5;
  const double h = 6.0;
  Solid s;
  Problem why = Problem::Ok;
  REQUIRE(brep::MakeCone(World(), r0, r1, h, &s, &why));

  const double slant = std::sqrt(h * h + (r0 - r1) * (r0 - r1));
  RequireSolid(s, Counts{4, 6, 4}, 2, (kPi * h / 3.0) * (r0 * r0 + r0 * r1 + r1 * r1),
               kPi * (r0 * r0 + r1 * r1) + kPi * (r0 + r1) * slant);
}

TEST_CASE("Sphere is a closed solid with exact volume and area", "[brep][req313]") {
  const double R = 5.0;
  Solid s;
  Problem why = Problem::Ok;
  REQUIRE(brep::MakeSphere(World(), R, &s, &why));

  RequireSolid(s, Counts{2, 2, 2}, 2, 4.0 / 3.0 * kPi * R * R * R, 4.0 * kPi * R * R);
}

TEST_CASE("Torus is a closed solid of genus one with exact volume and area", "[brep][req313]") {
  const double R = 10.0;
  const double r = 2.0;
  Solid s;
  Problem why = Problem::Ok;
  REQUIRE(brep::MakeTorus(World(), R, r, &s, &why));

  // Euler characteristic 0, not 2 — a torus has a hole, and reporting 2 would mean the topology
  // had quietly closed it.
  RequireSolid(s, Counts{4, 8, 4}, 0, 2.0 * kPi * kPi * R * r * r, 4.0 * kPi * kPi * R * r);
}

// ---------------------------------------------------------------------------
// Placement: the figures cannot depend on where or how the solid is oriented.
// ---------------------------------------------------------------------------

TEST_CASE("Volume and area are invariant under placement and rotation", "[brep][req313]") {
  const double r = 4.0;
  const double h = 25.0;
  const double volume = kPi * r * r * h;
  const double area = 2.0 * kPi * r * r + 2.0 * kPi * r * h;

  for (const ucs::Ucs& frame : {World(), At(100.0, -250.0, 37.5), TiltedAt(12.0, -8.0, 3.0)}) {
    Solid s;
    Problem why = Problem::Ok;
    REQUIRE(brep::MakeCylinder(frame, r, h, &s, &why));
    const brep::MassProperties mp = brep::ComputeMassProperties(s);
    REQUIRE(mp.valid);
    REQUIRE(mp.volume == Approx(volume).epsilon(1e-12));
    REQUIRE(mp.surfaceArea == Approx(area).epsilon(1e-12));
  }
}

TEST_CASE("Solids stay accurate at survey coordinate magnitudes", "[brep][req313]") {
  // A 10 ft object modelled on a state-plane grid: the case issue #120 calls out by name, and the
  // one where a formula that subtracts two world-magnitude numbers loses every digit that matters.
  const double e = 3'500'000.0;
  const double n = 12'400'000.0;
  const double z = 500.0;

  SECTION("box") {
    Solid s;
    Problem why = Problem::Ok;
    REQUIRE(brep::MakeBox(At(e, n, z), 10.0, 10.0, 10.0, &s, &why));
    const brep::MassProperties mp = brep::ComputeMassProperties(s);
    REQUIRE(mp.valid);
    // REQ-101 is +/-0.01 on a coordinate; a 1000 ft^3 volume held to 1e-6 ft^3 is far inside it.
    REQUIRE(mp.volume == Approx(1000.0).margin(1e-6));
    REQUIRE(mp.surfaceArea == Approx(600.0).margin(1e-6));
  }

  SECTION("sphere on a tilted frame") {
    Solid s;
    Problem why = Problem::Ok;
    REQUIRE(brep::MakeSphere(TiltedAt(e, n, z), 5.0, &s, &why));
    const brep::MassProperties mp = brep::ComputeMassProperties(s);
    REQUIRE(mp.valid);
    REQUIRE(mp.volume == Approx(4.0 / 3.0 * kPi * 125.0).margin(1e-6));
    REQUIRE(mp.surfaceArea == Approx(4.0 * kPi * 25.0).margin(1e-6));
  }

  SECTION("torus, whose integrals carry the most cancellation") {
    Solid s;
    Problem why = Problem::Ok;
    REQUIRE(brep::MakeTorus(At(e, n, z), 6.0, 1.5, &s, &why));
    const brep::MassProperties mp = brep::ComputeMassProperties(s);
    REQUIRE(mp.valid);
    REQUIRE(mp.volume == Approx(2.0 * kPi * kPi * 6.0 * 1.5 * 1.5).margin(1e-6));
  }
}

// ---------------------------------------------------------------------------
// Refusals. Each one is a solid a user could ask for and must not get.
// ---------------------------------------------------------------------------

TEST_CASE("Invalid dimensions are refused with a specific reason", "[brep][req313]") {
  Solid s;
  Problem why = Problem::Ok;

  REQUIRE_FALSE(brep::MakeBox(World(), 0.0, 1.0, 1.0, &s, &why));
  REQUIRE(why == Problem::NonPositiveLength);
  REQUIRE_FALSE(brep::MakeBox(World(), 1.0, -2.0, 1.0, &s, &why));
  REQUIRE(why == Problem::NonPositiveWidth);
  REQUIRE_FALSE(brep::MakeBox(World(), 1.0, 1.0, 0.0, &s, &why));
  REQUIRE(why == Problem::NonPositiveHeight);
  REQUIRE_FALSE(brep::MakeBox(World(), std::nan(""), 1.0, 1.0, &s, &why));
  REQUIRE(why == Problem::NonFiniteParameter);

  REQUIRE_FALSE(brep::MakeCylinder(World(), -1.0, 5.0, &s, &why));
  REQUIRE(why == Problem::NonPositiveRadius);

  REQUIRE_FALSE(brep::MakeCone(World(), 5.0, -1.0, 5.0, &s, &why));
  REQUIRE(why == Problem::NegativeTopRadius);
  REQUIRE_FALSE(brep::MakeCone(World(), 5.0, 5.0, 5.0, &s, &why));
  REQUIRE(why == Problem::TopRadiusNotBelowBase);

  REQUIRE_FALSE(brep::MakeSphere(World(), 0.0, &s, &why));
  REQUIRE(why == Problem::NonPositiveRadius);

  // A tube EXACTLY as fat as the ring collapses the inner equator to a point — the inner rim edges
  // have zero radius, so it is not a solid at all and is refused by name rather than left to
  // surface later as "degenerate edge".
  REQUIRE_FALSE(brep::MakeTorus(World(), 4.0, 4.0, &s, &why));
  REQUIRE(why == Problem::MinorRadiusEqualsMajor);

  REQUIRE_FALSE(brep::MakePyramid(World(), 2, 5.0, 0.0, 5.0, &s, &why));
  REQUIRE(why == Problem::SideCountOutOfRange);
  REQUIRE_FALSE(brep::MakePyramid(World(), brep::kMaxPyramidSides + 1, 5.0, 0.0, 5.0, &s, &why));
  REQUIRE(why == Problem::SideCountOutOfRange);

  // Every reason has to be sayable, or the command layer has nothing to print (REQ-201).
  REQUIRE(std::string(brep::ProblemText(Problem::MinorRadiusEqualsMajor)).size() > 0);
  REQUIRE(std::string(brep::ProblemText(Problem::NotClosed)).size() > 0);
}

TEST_CASE("Every failure reason and every primitive has its own name", "[brep][req313]") {
  // Both of these are `switch`es over an enum, and both fail the same silent way: a missing case
  // falls through to the default and every value starts reporting the same string. The command
  // layer would then refuse a torus and tell the user its length was wrong.
  const Problem all[] = {
      Problem::Ok,
      Problem::NonFiniteParameter,
      Problem::NonPositiveLength,
      Problem::NonPositiveWidth,
      Problem::NonPositiveHeight,
      Problem::NonPositiveRadius,
      Problem::NegativeTopRadius,
      Problem::TopRadiusNotBelowBase,
      Problem::MinorRadiusEqualsMajor,
      Problem::SideCountOutOfRange,
      Problem::DegenerateFrame,
      Problem::NoShell,
      Problem::EmptyShell,
      Problem::IndexOutOfRange,
      Problem::LoopNotClosed,
      Problem::EmptyLoop,
      Problem::EdgeNotUsedTwice,
      Problem::EdgeOrientationInconsistent,
      Problem::FaceHasNoLoop,
      Problem::DegenerateFace,
      Problem::DegenerateEdge,
      Problem::NonFiniteCoordinate,
      Problem::NotClosed,
      Problem::UnusedVertex,
      Problem::PlaneFaceNotSimple,
      Problem::NonPositiveTolerance,
      // The edge-use tally, split apart (D-2026-09-09-k). Listed here because this case's whole
      // job is to catch two values sharing one string — which is precisely what these two did
      // while they were both `EdgeNotUsedTwice`, and what let a non-manifold solid be reported to
      // the user as "not closed".
      Problem::ShellOpenAtEdge,
      Problem::EdgeNonManifold,
      // Curved-cut and section refusals that name their own limit (GitHub #516).
      Problem::SliceCurvedFace,
      Problem::SliceResultComplex,
      Problem::SliceCutCrossesCurvedEnd,
      Problem::SliceCutConeOffAxis,
      Problem::SliceCutTooSteepForCone,
      Problem::SliceCutSeveralOutlines,
      Problem::SliceResultInvalid,
      Problem::SectionEllipse,
      Problem::SectionCurve,
      Problem::SectionHasHole,
      Problem::SliceCutCrossesCurvedFace,
  };
  std::vector<std::string> seen;
  for (Problem p : all) {
    const std::string text = brep::ProblemText(p);
    INFO(text);
    REQUIRE_FALSE(text.empty());
    // The distinctness check alone would not catch a *single* missing case, because the first
    // value to fall through picks up the default sentence and nothing has claimed it yet. Naming
    // the sentinel closes that: no enumerated value is allowed to reach the fallthrough.
    REQUIRE(text != "The solid is not valid.");
    REQUIRE(std::find(seen.begin(), seen.end(), text) == seen.end());
    seen.push_back(text);
  }

  const brep::PrimitiveKind kinds[] = {
      brep::PrimitiveKind::None,     brep::PrimitiveKind::Box,      brep::PrimitiveKind::Wedge,
      brep::PrimitiveKind::Pyramid,  brep::PrimitiveKind::Cylinder, brep::PrimitiveKind::Cone,
      brep::PrimitiveKind::Sphere,   brep::PrimitiveKind::Torus,
  };
  std::vector<std::string> names;
  for (brep::PrimitiveKind k : kinds) {
    const std::string name = brep::PrimitiveKindName(k);
    INFO(name);
    REQUIRE_FALSE(name.empty());
    REQUIRE(std::find(names.begin(), names.end(), name) == names.end());
    names.push_back(name);
  }

  // And the name a built solid reports is the one for the kind it actually is.
  Solid built;
  Problem builtWhy = Problem::Ok;
  REQUIRE(brep::MakeTorus(World(), 5.0, 1.0, &built, &builtWhy));
  REQUIRE(std::string(brep::PrimitiveKindName(built.recipe.kind)) == "Torus");
}

TEST_CASE("A skewed or mirrored placement frame is refused", "[brep][req313]") {
  ucs::Ucs mirrored;
  mirrored.xAxis = {1.0, 0.0, 0.0};
  mirrored.yAxis = {0.0, 1.0, 0.0};
  mirrored.zAxis = {0.0, 0.0, -1.0};  // left-handed: X cross Y is +Z, not -Z

  Solid s;
  Problem why = Problem::Ok;
  REQUIRE_FALSE(brep::MakeBox(mirrored, 1.0, 1.0, 1.0, &s, &why));
  REQUIRE(why == Problem::DegenerateFrame);

  ucs::Ucs skewed;
  skewed.yAxis = {0.5, 0.5, 0.0};  // not unit, not perpendicular
  REQUIRE_FALSE(brep::MakeSphere(skewed, 1.0, &s, &why));
  REQUIRE(why == Problem::DegenerateFrame);
}

// ---------------------------------------------------------------------------
// Validity: what a deliberately broken solid must be caught doing.
// ---------------------------------------------------------------------------

TEST_CASE("Validate rejects broken topology", "[brep][req313]") {
  Solid good;
  Problem why = Problem::Ok;
  REQUIRE(brep::MakeBox(World(), 4.0, 3.0, 2.0, &good, &why));
  REQUIRE(brep::IsValid(good));

  SECTION("a missing face leaves edges bounding only one face") {
    Solid s = good;
    s.faces.pop_back();
    s.shells[0].faces.pop_back();
    REQUIRE(brep::Validate(s) == Problem::ShellOpenAtEdge);
  }

  SECTION("two faces agreeing on an edge's direction is not orientable") {
    // Reverse one face's boundary but leave its normal alone. The ring still closes — so this is
    // not caught by the cheaper closure check — but every edge it touches is now used twice in the
    // same direction, which is the definition of a shell that cannot be consistently oriented.
    Solid s = good;
    brep::Loop& lp = s.faces[0].loops[0];
    for (brep::EdgeUse& u : lp.uses)
      u.reversed = !u.reversed;
    std::reverse(lp.uses.begin(), lp.uses.end());
    REQUIRE(brep::Validate(s) == Problem::EdgeOrientationInconsistent);
  }

  SECTION("a boundary that does not close") {
    Solid s = good;
    s.faces[0].loops[0].uses.pop_back();
    REQUIRE(brep::Validate(s) == Problem::LoopNotClosed);
  }

  SECTION("a face pointing the wrong way turns the volume negative") {
    // Reverse every face's outward normal and its loop winding: the topology stays manifold and
    // orientable, but the shell now describes the outside of the universe rather than a solid.
    Solid s = good;
    for (brep::Face& f : s.faces) {
      f.surface.frame.zAxis = ray3d::Scale(f.surface.frame.zAxis, -1.0);
      f.surface.frame.xAxis = ray3d::Scale(f.surface.frame.xAxis, -1.0);
      for (brep::Loop& lp : f.loops) {
        for (brep::EdgeUse& u : lp.uses)
          u.reversed = !u.reversed;
        std::reverse(lp.uses.begin(), lp.uses.end());
      }
    }
    REQUIRE(brep::Validate(s) == Problem::NotClosed);
  }

  SECTION("a curved face whose span disagrees with its boundary") {
    // The case the topological checks cannot see: every edge still bounds exactly two faces, every
    // loop still closes, and the shell is still orientable — but one cylinder face now claims a
    // quarter turn while its boundary runs a half turn, so the surface has a hole in it. Caught
    // only by the geometric closure test, and it is exactly the shape a Phase 4 boolean could
    // produce by trimming a face without re-cutting its loop.
    Solid cyl;
    Problem cylWhy = Problem::Ok;
    REQUIRE(brep::MakeCylinder(World(), 3.0, 7.0, &cyl, &cylWhy));
    REQUIRE(brep::IsValid(cyl));

    bool narrowed = false;
    for (brep::Face& f : cyl.faces) {
      if (f.surface.kind == brep::SurfaceKind::Cylinder && !narrowed) {
        f.uEnd = f.uStart + (f.uEnd - f.uStart) * 0.5;
        narrowed = true;
      }
    }
    REQUIRE(narrowed);
    REQUIRE(brep::Validate(cyl) == Problem::NotClosed);
  }

  SECTION("a non-finite coordinate") {
    Solid s = good;
    s.vertices[0].p.x = std::nan("");
    REQUIRE(brep::Validate(s) == Problem::NonFiniteCoordinate);
  }

  SECTION("a solid with no shell is not a solid") {
    Solid s = good;
    s.shells.clear();
    REQUIRE(brep::Validate(s) == Problem::NoShell);
  }

  SECTION("mass properties refuse an invalid solid rather than reporting a number") {
    Solid s = good;
    s.faces.pop_back();
    s.shells[0].faces.pop_back();
    const brep::MassProperties mp = brep::ComputeMassProperties(s);
    REQUIRE_FALSE(mp.valid);
    REQUIRE(mp.volume == 0.0);
  }
}

// ---------------------------------------------------------------------------
// Edges: one parametrisation, and it starts and ends where the topology says.
// ---------------------------------------------------------------------------

TEST_CASE("Every edge runs from its start vertex to its end vertex", "[brep][req313]") {
  for (int which = 0; which < 3; ++which) {
    Solid s;
    Problem why = Problem::Ok;
    if (which == 0)
      REQUIRE(brep::MakeCylinder(TiltedAt(1000.0, 2000.0, 30.0), 4.0, 9.0, &s, &why));
    else if (which == 1)
      REQUIRE(brep::MakeSphere(TiltedAt(1000.0, 2000.0, 30.0), 6.0, &s, &why));
    else
      REQUIRE(brep::MakeTorus(TiltedAt(1000.0, 2000.0, 30.0), 8.0, 2.0, &s, &why));

    for (const brep::Edge& e : s.edges) {
      const Vec3 a = brep::EdgePointAt(s, e, 0.0);
      const Vec3 b = brep::EdgePointAt(s, e, 1.0);
      REQUIRE(ray3d::Length(ray3d::Sub(a, s.vertices[e.v0].p)) == Approx(0.0).margin(1e-9));
      REQUIRE(ray3d::Length(ray3d::Sub(b, s.vertices[e.v1].p)) == Approx(0.0).margin(1e-9));
    }
  }
}

// ---------------------------------------------------------------------------
// Tessellation: derived, cross-checking, and never allowed to change the solid.
// ---------------------------------------------------------------------------

TEST_CASE("Tessellation agrees with the analytic figures and winds outward", "[brep][req313]") {
  struct Case {
    const char* name;
    Solid s;
  };
  std::vector<Case> cases;
  Problem why = Problem::Ok;

  {
    Solid s;
    REQUIRE(brep::MakeBox(World(), 20.0, 10.0, 8.0, &s, &why));
    cases.push_back({"box", s});
  }
  {
    Solid s;
    REQUIRE(brep::MakeWedge(World(), 12.0, 5.0, 9.0, &s, &why));
    cases.push_back({"wedge", s});
  }
  {
    Solid s;
    REQUIRE(brep::MakePyramid(World(), 5, 6.0, 0.0, 15.0, &s, &why));
    cases.push_back({"pyramid", s});
  }
  {
    Solid s;
    REQUIRE(brep::MakePyramid(World(), 6, 8.0, 3.0, 4.0, &s, &why));
    cases.push_back({"pyramid frustum", s});
  }
  {
    Solid s;
    REQUIRE(brep::MakeCylinder(World(), 4.0, 25.0, &s, &why));
    cases.push_back({"cylinder", s});
  }
  {
    Solid s;
    REQUIRE(brep::MakeCone(World(), 3.0, 0.0, 11.0, &s, &why));
    cases.push_back({"cone", s});
  }
  {
    Solid s;
    REQUIRE(brep::MakeCone(World(), 7.0, 2.5, 6.0, &s, &why));
    cases.push_back({"cone frustum", s});
  }
  {
    Solid s;
    REQUIRE(brep::MakeSphere(World(), 5.0, &s, &why));
    cases.push_back({"sphere", s});
  }
  {
    Solid s;
    REQUIRE(brep::MakeTorus(World(), 10.0, 2.0, &s, &why));
    cases.push_back({"torus", s});
  }

  for (const Case& c : cases) {
    INFO(c.name);
    const brep::MassProperties mp = brep::ComputeMassProperties(c.s);
    REQUIRE(mp.valid);

    brep::Tessellation t;
    REQUIRE(brep::Tessellate(c.s, 0.001, &t, &why));
    REQUIRE(t.triangleCount() > 0);
    REQUIRE(t.vertsXyz.size() == t.normalsXyz.size());

    RequireWindingMatchesNormals(t);
    RequireMeshWatertight(t);
    RequireBoundsContain(brep::ComputeBounds(c.s), t);

    // An inscribed triangulation always understates a convex curved surface, so the tolerance is
    // one-sided in spirit; 0.5% at a 0.001 chord tolerance is loose enough not to be brittle and
    // tight enough that a wrong analytic formula cannot hide behind it.
    REQUIRE(TessellatedVolume(t) == Approx(mp.volume).epsilon(0.005));
    REQUIRE(TessellatedArea(t) == Approx(mp.surfaceArea).epsilon(0.005));
  }
}

TEST_CASE("Tessellation quality does not change the solid", "[brep][req313]") {
  // Radius 50, not 5 (issue #486 GUI pass) — same reasoning as the cylinder edge test above: the
  // new full-circle segment floor would otherwise flatten both tolerances to the same floored
  // count on a small radius.
  Solid s;
  Problem why = Problem::Ok;
  REQUIRE(brep::MakeSphere(World(), 50.0, &s, &why));
  const brep::MassProperties before = brep::ComputeMassProperties(s);

  brep::Tessellation coarse;
  brep::Tessellation fine;
  REQUIRE(brep::Tessellate(s, 0.5, &coarse, &why));
  REQUIRE(brep::Tessellate(s, 0.0005, &fine, &why));
  REQUIRE(fine.triangleCount() > coarse.triangleCount());

  const brep::MassProperties after = brep::ComputeMassProperties(s);
  REQUIRE(after.volume == before.volume);
  REQUIRE(after.surfaceArea == before.surfaceArea);

  // The finer mesh must be the closer one, or "quality" would not mean anything.
  const double coarseErr = std::fabs(TessellatedVolume(coarse) - before.volume);
  const double fineErr = std::fabs(TessellatedVolume(fine) - before.volume);
  REQUIRE(fineErr < coarseErr);
}

// ---------------------------------------------------------------------------
// Closest-point queries — what object snapping is built on. The failure these
// pin is not a crash: it is a snap that lands on the CHORD instead of on the
// surface, wrong by the sagitta, plausible on screen, and smaller every time
// the user zooms in to check it.
// ---------------------------------------------------------------------------

TEST_CASE("ClosestPointOnSurface lands exactly on the surface", "[brep][req313]") {
  Problem why = Problem::Ok;

  SECTION("cylinder") {
    Solid s;
    REQUIRE(brep::MakeCylinder(World(), 4.0, 20.0, &s, &why));
    const brep::Surface& side = [&]() -> const brep::Surface& {
      for (const brep::Face& f : s.faces)
        if (f.surface.kind == brep::SurfaceKind::Cylinder)
          return f.surface;
      return s.faces[0].surface;
    }();
    // A point well outside the cylinder comes back on the wall: same height, radius exactly 4.
    const Vec3 got = brep::ClosestPointOnSurface(side, Vec3{30.0, 40.0, 7.5});
    REQUIRE(std::sqrt(got.x * got.x + got.y * got.y) == Approx(4.0).epsilon(1e-12));
    REQUIRE(got.z == Approx(7.5).margin(1e-12));
    // A point on the axis has no nearest point; it must come back unchanged rather than as a NaN
    // or as an arbitrary direction (REQ-201).
    const Vec3 axis = brep::ClosestPointOnSurface(side, Vec3{0.0, 0.0, 3.0});
    REQUIRE(axis.x == Approx(0.0).margin(1e-12));
    REQUIRE(axis.z == Approx(3.0).margin(1e-12));
  }

  SECTION("sphere on a tilted frame at survey magnitude") {
    const ucs::Ucs frame = TiltedAt(3'500'000.0, 12'400'000.0, 500.0);
    Solid s;
    REQUIRE(brep::MakeSphere(frame, 5.0, &s, &why));
    const brep::Surface& sf = s.faces[0].surface;
    const Vec3 probe = ray3d::Add(frame.origin, Vec3{100.0, -40.0, 60.0});
    const Vec3 got = brep::ClosestPointOnSurface(sf, probe);
    REQUIRE(ray3d::Length(ray3d::Sub(got, frame.origin)) == Approx(5.0).margin(1e-6));
  }

  SECTION("cone — the taper is respected, not treated as a cylinder") {
    Solid s;
    REQUIRE(brep::MakeCone(World(), 10.0, 2.0, 8.0, &s, &why));
    const brep::Surface& side = [&]() -> const brep::Surface& {
      for (const brep::Face& f : s.faces)
        if (f.surface.kind == brep::SurfaceKind::Cone)
          return f.surface;
      return s.faces[0].surface;
    }();
    // Straight out from the mid-height point: the radius there is (10+2)/2 = 6.
    const Vec3 got = brep::ClosestPointOnSurface(side, Vec3{50.0, 0.0, 4.0});
    // The nearest point on a slanted wall is not at the same z as the probe, so the check is that
    // the point is ON the cone: its radius matches the cone's radius at its own height.
    const double rho = std::sqrt(got.x * got.x + got.y * got.y);
    const double expected = 10.0 + (2.0 - 10.0) * (got.z / 8.0);
    REQUIRE(rho == Approx(expected).margin(1e-9));
  }

  SECTION("torus") {
    Solid s;
    REQUIRE(brep::MakeTorus(World(), 10.0, 3.0, &s, &why));
    const brep::Surface& sf = s.faces[0].surface;
    const Vec3 got = brep::ClosestPointOnSurface(sf, Vec3{40.0, 0.0, 0.0});
    // On the tube: distance from the tube's centre circle is exactly the minor radius.
    const double rho = std::sqrt(got.x * got.x + got.y * got.y);
    const double dRing = std::sqrt((rho - 10.0) * (rho - 10.0) + got.z * got.z);
    REQUIRE(dRing == Approx(3.0).margin(1e-9));
  }
}

TEST_CASE("ClosestPointOnEdge stays on the edge, not on the line behind it", "[brep][req313]") {
  Problem why = Problem::Ok;
  Solid box;
  REQUIRE(brep::MakeBox(World(), 10.0, 10.0, 10.0, &box, &why));

  // A point far beyond a line edge's end clamps to that end — the whole reason this is not just a
  // projection onto the infinite line.
  for (const brep::Edge& e : box.edges) {
    const Vec3 a = box.vertices[e.v0].p;
    const Vec3 b = box.vertices[e.v1].p;
    const Vec3 beyond = ray3d::Add(b, ray3d::Scale(ray3d::Sub(b, a), 5.0));
    const Vec3 got = brep::ClosestPointOnEdge(box, e, beyond);
    REQUIRE(ray3d::Length(ray3d::Sub(got, b)) == Approx(0.0).margin(1e-9));
  }

  Solid cyl;
  REQUIRE(brep::MakeCylinder(World(), 6.0, 10.0, &cyl, &why));
  for (const brep::Edge& e : cyl.edges) {
    if (e.kind != brep::CurveKind::Arc)
      continue;
    // Every answer is ON the arc's circle, at the arc's own radius from its own centre.
    const Vec3 got = brep::ClosestPointOnEdge(cyl, e, Vec3{100.0, 55.0, -20.0});
    const Vec3 rel = ray3d::Sub(got, e.frame.origin);
    REQUIRE(ray3d::Length(rel) == Approx(e.radius).margin(1e-9));
    REQUIRE(ray3d::Dot(rel, e.frame.zAxis) == Approx(0.0).margin(1e-9));
    // And it is within the SWEPT half, not on the other half of the circle: the point nearest a
    // probe outside the far half would otherwise come back there, which is the clamp's whole job.
    const ucs::Point2D flat = ucs::WorldToPlane(e.frame, got);
    const double angle = std::atan2(flat.y, flat.x);
    const double lo = std::min(0.0, e.sweep) - 1e-9;
    const double hi = std::max(0.0, e.sweep) + 1e-9;
    REQUIRE(angle >= lo);
    REQUIRE(angle <= hi);
  }
}

TEST_CASE("A probe outside an arc gets the NEARER end, not the smaller angle", "[brep][req313]") {
  // The case a review found, and the reason "is the answer on the arc?" is not a sufficient test.
  //
  // A half-arc runs from angle 0 to pi. A probe at -2.0 rad is 2.0 rad from the start and only
  // 1.14 rad from the end, so the end is the nearest point on that arc. Clamping the raw `atan2`
  // value picks the START instead — because -2.0 is the smaller number — and the result is still
  // ON the arc, which is exactly why it went unnoticed.
  Solid s;
  Problem why = Problem::Ok;
  REQUIRE(brep::MakeCylinder(World(), 10.0, 5.0, &s, &why));

  const brep::Edge* rim = nullptr;
  for (const brep::Edge& e : s.edges) {
    if (e.kind != brep::CurveKind::Arc)
      continue;
    // The bottom rim half that runs (10,0,0) -> (-10,0,0) counter-clockwise, through +Y.
    if (s.vertices[e.v0].p.x > 9.0 && s.vertices[e.v1].p.x < -9.0 &&
        std::fabs(s.vertices[e.v0].p.z) < 1e-9) {
      rim = &e;
      break;
    }
  }
  REQUIRE(rim != nullptr);

  auto probeAt = [&](double angleRad) {
    return brep::ClosestPointOnEdge(s, *rim, Vec3{30.0 * std::cos(angleRad), 30.0 * std::sin(angleRad), 0.0});
  };

  // -2.0 rad: nearer to the pi end.
  REQUIRE(probeAt(-2.0).x == Approx(-10.0).margin(1e-9));
  REQUIRE(probeAt(-2.0).y == Approx(0.0).margin(1e-9));
  // -0.5 rad: nearer to the 0 end.
  REQUIRE(probeAt(-0.5).x == Approx(10.0).margin(1e-9));
  // Just inside either end stays inside, and the midpoint of the sweep is returned exactly.
  REQUIRE(probeAt(0.1).y > 0.0);
  REQUIRE(probeAt(kPi * 0.5).x == Approx(0.0).margin(1e-9));
  REQUIRE(probeAt(kPi * 0.5).y == Approx(10.0).margin(1e-9));

  // The two halves of a rim tile the whole circle, so for EVERY direction at least one of them
  // returns the exact point rather than an end. That is what masked the defect in the snap path,
  // and it is worth pinning so the masking is a stated property rather than a lucky one.
  for (int i = 0; i < 72; ++i) {
    const double a = -kPi + (kTwoPiTest * i) / 72.0;
    const Vec3 target{10.0 * std::cos(a), 10.0 * std::sin(a), 0.0};
    double best = 1e300;
    for (const brep::Edge& e : s.edges) {
      if (e.kind != brep::CurveKind::Arc || std::fabs(s.vertices[e.v0].p.z) > 1e-9)
        continue;
      const Vec3 got = brep::ClosestPointOnEdge(s, e, ray3d::Scale(target, 3.0));
      best = std::min(best, ray3d::Length(ray3d::Sub(got, target)));
    }
    INFO("direction " << a);
    REQUIRE(best == Approx(0.0).margin(1e-9));
  }
}

TEST_CASE("Every triangle knows which face it came from", "[brep][req313]") {
  // Without this the face snap could find the right triangle and then project onto the wrong
  // surface — a point exactly on a face the user was not pointing at.
  Solid s;
  Problem why = Problem::Ok;
  REQUIRE(brep::MakeCylinder(World(), 4.0, 12.0, &s, &why));

  brep::Tessellation t;
  REQUIRE(brep::Tessellate(s, 0.01, &t, &why));
  REQUIRE(t.triFace.size() == static_cast<size_t>(t.triangleCount()));

  std::vector<int> seen(s.faces.size(), 0);
  for (size_t i = 0; i < t.triFace.size(); ++i) {
    const int f = t.triFace[i];
    REQUIRE(f >= 0);
    REQUIRE(f < static_cast<int>(s.faces.size()));
    seen[static_cast<size_t>(f)] = 1;
    // Every vertex of the triangle must lie on the surface its face claims — which is the property
    // the snap projection depends on and the one a mismatched id would break.
    for (int k = 0; k < 3; ++k) {
      const std::uint32_t vi = t.indices[i * 3 + static_cast<size_t>(k)];
      const Vec3 p{t.vertsXyz[vi * 3], t.vertsXyz[vi * 3 + 1], t.vertsXyz[vi * 3 + 2]};
      const Vec3 on = brep::ClosestPointOnSurface(s.faces[static_cast<size_t>(f)].surface, p);
      REQUIRE(ray3d::Length(ray3d::Sub(on, p)) == Approx(0.0).margin(1e-9));
    }
  }
  for (size_t f = 0; f < seen.size(); ++f) {
    INFO("face " << f);
    REQUIRE(seen[f] == 1);  // every face contributes triangles; none is silently dropped
  }
}

TEST_CASE("A small-radius cylinder still tessellates smooth at the app's own chord tolerance",
          "[brep][req313][issue486]") {
  // GUI pass (issue #486 follow-up, first pass then a second GUI pass asking for "way more
  // segmentation"): a 4" pipe fitting (~0.167 ft radius) extruded/PRESSPULLed from a circle
  // rendered as a visible octagon, and even an ordinary few-foot cylinder still looked faceted at
  // this same tolerance. `SegmentsForArc` now floors a (near-)full turn at `kMinFullCircleSegments`
  // (128) regardless of `tol/radius`, so this holds at any radius, not just a small one.
  constexpr double kAppChordToleranceFt = 0.01;  // cadsolid::kSolidChordToleranceFt (D-2026-09-08-i)
  Solid s;
  Problem why = Problem::Ok;
  REQUIRE(brep::MakeCylinder(World(), 0.167, 0.5, &s, &why));

  brep::Tessellation t;
  REQUIRE(brep::Tessellate(s, kAppChordToleranceFt, &t, &why));

  // The side wall alone contributes 2 triangles per angular segment; caps add more on top, so a
  // wall with fewer than 128 segments cannot reach 256 side-wall triangles no matter what the caps
  // contribute — this is a coarse but tolerance-tolerant floor, not a triangle-count exact match.
  CHECK(t.triangleCount() >= 256);
}

TEST_CASE("An ordinary few-foot-radius cylinder gets the same full-circle floor",
          "[brep][req313][issue486]") {
  // The complaint was not only about tiny pipes: a 5 ft cylinder at the app's own chord tolerance
  // (0.01 ft) previously worked out to only ~45 segments (tol/radius = 0.002) — noticeably less
  // than the 128-segment floor this pins now.
  constexpr double kAppChordToleranceFt = 0.01;
  Solid s;
  Problem why = Problem::Ok;
  REQUIRE(brep::MakeCylinder(World(), 5.0, 3.0, &s, &why));

  brep::Tessellation t;
  REQUIRE(brep::Tessellate(s, kAppChordToleranceFt, &t, &why));
  CHECK(t.triangleCount() >= 256);
}

TEST_CASE("Edge tessellation follows the same chord rule as the faces", "[brep][req313]") {
  // Radius 50, not 5 (issue #486 GUI pass): the full-circle segment floor `SegmentsForArc` now
  // applies (128) would otherwise flatten BOTH the 0.5 and 0.001 tolerances to the same floored
  // count on a small radius, making them indistinguishable — a large radius keeps both requests
  // meaningfully above that floor, which is what this test is actually checking (that a finer
  // tolerance asks for more segments), not the floor itself (covered separately, [issue486]).
  Solid s;
  Problem why = Problem::Ok;
  REQUIRE(brep::MakeCylinder(World(), 50.0, 9.0, &s, &why));

  std::vector<double> coarse;
  std::vector<double> fine;
  REQUIRE(brep::TessellateEdges(s, 0.5, &coarse, &why));
  REQUIRE(brep::TessellateEdges(s, 0.001, &fine, &why));
  REQUIRE(coarse.size() % 6 == 0);
  REQUIRE(fine.size() > coarse.size());

  // Every emitted point is on the solid: each segment endpoint lies on one of its edges. Checked
  // against the arcs' own radius, because a wireframe that floats off the shading it outlines is
  // exactly what a divergent chord rule looks like.
  for (size_t i = 0; i + 5 < fine.size(); i += 6) {
    const Vec3 a{fine[i], fine[i + 1], fine[i + 2]};
    double best = 1e300;
    for (const brep::Edge& e : s.edges)
      best = std::min(best, ray3d::Length(ray3d::Sub(brep::ClosestPointOnEdge(s, e, a), a)));
    REQUIRE(best == Approx(0.0).margin(1e-6));
  }

  REQUIRE_FALSE(brep::TessellateEdges(s, 0.0, &fine, &why));
  REQUIRE(why == Problem::NonPositiveTolerance);

  Solid broken = s;
  broken.faces.pop_back();
  broken.shells[0].faces.pop_back();
  REQUIRE_FALSE(brep::TessellateEdges(broken, 0.01, &fine, &why));
  REQUIRE(why == Problem::ShellOpenAtEdge);
}

TEST_CASE("Edge (rubber-band preview) tessellation gets the same full-circle floor as the faces",
          "[brep][req313][issue486]") {
  // Issue #486 GUI pass: "include the rubber band previews". Every EXTRUDE/PRESSPULL/CYLINDER/
  // REVOLVE/LOFT/SWEEP ghost in CadRubberPreview.cpp draws through `TessellateEdges`, not
  // `Tessellate` — a separate call path, so the face floor above does not automatically cover it.
  // `SegmentsForArc`'s floor lives underneath both, so fixing it there is what keeps a live-drag
  // ghost as smooth as the solid it is about to commit.
  constexpr double kAppChordToleranceFt = 0.01;  // cadsolid::kSolidChordToleranceFt
  Solid s;
  Problem why = Problem::Ok;
  REQUIRE(brep::MakeCylinder(World(), 0.167, 0.5, &s, &why));

  std::vector<double> edges;
  REQUIRE(brep::TessellateEdges(s, kAppChordToleranceFt, &edges, &why));
  REQUIRE(edges.size() % 6 == 0);
  CHECK(edges.size() / 6 >= 128);
}

TEST_CASE("Tessellation refuses a bad tolerance and a bad solid", "[brep][req313]") {
  Solid s;
  Problem why = Problem::Ok;
  REQUIRE(brep::MakeBox(World(), 2.0, 2.0, 2.0, &s, &why));

  brep::Tessellation t;
  REQUIRE_FALSE(brep::Tessellate(s, 0.0, &t, &why));
  REQUIRE(why == Problem::NonPositiveTolerance);
  REQUIRE_FALSE(brep::Tessellate(s, -1.0, &t, &why));
  REQUIRE(why == Problem::NonPositiveTolerance);

  Solid broken = s;
  broken.faces.pop_back();
  broken.shells[0].faces.pop_back();
  REQUIRE_FALSE(brep::Tessellate(broken, 0.01, &t, &why));
  REQUIRE(why == Problem::ShellOpenAtEdge);
}

TEST_CASE("A torus whose tube exceeds its ring is built, and reports no volume", "[brep][req313]") {
  // AutoCAD builds this and users draw it on purpose (ADR-045 (f) as amended): the tube grows
  // through the centre and the surface passes through itself.
  Solid s;
  Problem why = Problem::Ok;
  REQUIRE(brep::MakeTorus(World(), 4.0, 9.0, &s, &why));
  REQUIRE(why == Problem::Ok);

  // The TOPOLOGY is perfectly sound — manifold, orientable, closed — which is why it draws.
  REQUIRE(brep::Validate(s) == Problem::Ok);
  REQUIRE(brep::EulerCharacteristic(s) == 0);
  brep::Tessellation t;
  REQUIRE(brep::Tessellate(s, 0.01, &t, &why));
  REQUIRE(t.triangleCount() > 0);

  // What it is not is a body with a meaningful volume: the surface encloses part of space twice, so
  // `2 pi^2 R r^2` is a number rather than an answer. Reported as unavailable, never as that number.
  REQUIRE(brep::SelfIntersects(s));
  const brep::MassProperties mp = brep::ComputeMassProperties(s);
  REQUIRE_FALSE(mp.valid);
  REQUIRE(mp.volume == 0.0);
  REQUIRE(mp.surfaceArea == 0.0);

  // An ordinary torus is unaffected: still valid, still reports both figures.
  Solid ok;
  REQUIRE(brep::MakeTorus(World(), 10.0, 2.0, &ok, &why));
  REQUIRE_FALSE(brep::SelfIntersects(ok));
  const brep::MassProperties okMp = brep::ComputeMassProperties(ok);
  REQUIRE(okMp.valid);
  REQUIRE(okMp.volume == Approx(2.0 * kPi * kPi * 10.0 * 4.0).epsilon(1e-12));
}

TEST_CASE("Isolines make a curved face read as curved", "[brep][req313]") {
  // A solid's EDGES alone are a poor picture of it: a cylinder's are two rims and two seams, which
  // draws as two circles joined by two lines. These are the extra curves every CAD package adds,
  // and the counts below are what AutoCAD's ISOLINES = 4 produces.
  Problem why = Problem::Ok;

  // How many distinct iso-curves a buffer holds, counted by their start points — each curve is
  // emitted as a run of segments, so counting segments would count tessellation instead.
  auto curveCount = [](const std::vector<double>& segs) {
    int runs = 0;
    for (std::size_t i = 0; i + 5 < segs.size(); i += 6) {
      const bool continues = i >= 6 && std::fabs(segs[i] - segs[i - 3]) < 1e-9 &&
                             std::fabs(segs[i + 1] - segs[i - 2]) < 1e-9 &&
                             std::fabs(segs[i + 2] - segs[i - 1]) < 1e-9;
      if (!continues)
        ++runs;
    }
    return runs;
  };

  SECTION("a cylinder gets four rulings and no rings") {
    Solid s;
    REQUIRE(brep::MakeCylinder(World(), 5.0, 10.0, &s, &why));
    std::vector<double> iso;
    REQUIRE(brep::TessellateIsolines(s, 4, 0.01, &iso, &why));
    // Four lines around the turn. The two at 0 and pi land on the seams and are excluded, so the
    // grid contributes the two at pi/2 and 3pi/2 — one inside each half-face — plus the seams which
    // are already real edges. Four vertical lines on screen, which is what AutoCAD shows.
    REQUIRE(curveCount(iso) == 2);
    // Every ruling is a single straight segment: the surface is ruled, so a chord is exact.
    REQUIRE(iso.size() == 2 * 6);
    // And they are ON the cylinder — at the radius, spanning the full height.
    for (std::size_t i = 0; i + 5 < iso.size(); i += 6) {
      REQUIRE(std::sqrt(iso[i] * iso[i] + iso[i + 1] * iso[i + 1]) == Approx(5.0).margin(1e-9));
      REQUIRE(std::fabs(iso[i + 5] - iso[i + 2]) == Approx(10.0).margin(1e-9));
    }
  }

  SECTION("a sphere gets meridians AND latitude circles") {
    Solid s;
    REQUIRE(brep::MakeSphere(World(), 5.0, &s, &why));
    std::vector<double> iso;
    REQUIRE(brep::TessellateIsolines(s, 4, 0.01, &iso, &why));
    // Two meridians from the global grid (the other two are the seams), plus two latitude circles
    // per half — a net rather than a lens.
    REQUIRE(curveCount(iso) == 6);
    // Every point is on the sphere.
    for (std::size_t i = 0; i + 2 < iso.size(); i += 3)
      REQUIRE(std::sqrt(iso[i] * iso[i] + iso[i + 1] * iso[i + 1] + iso[i + 2] * iso[i + 2]) ==
              Approx(5.0).margin(1e-6));
  }

  SECTION("a torus gets tube circles and ring circles") {
    Solid s;
    REQUIRE(brep::MakeTorus(World(), 10.0, 2.0, &s, &why));
    std::vector<double> iso;
    REQUIRE(brep::TessellateIsolines(s, 4, 0.01, &iso, &why));
    REQUIRE(curveCount(iso) > 0);
    // Every point is on the tube: its distance from the ring's centre circle is the minor radius.
    for (std::size_t i = 0; i + 2 < iso.size(); i += 3) {
      const double rho = std::sqrt(iso[i] * iso[i] + iso[i + 1] * iso[i + 1]);
      const double dRing = std::sqrt((rho - 10.0) * (rho - 10.0) + iso[i + 2] * iso[i + 2]);
      REQUIRE(dRing == Approx(2.0).margin(1e-6));
    }
  }

  SECTION("a box gets none — it is flat, and its edges already say everything") {
    Solid s;
    REQUIRE(brep::MakeBox(World(), 4.0, 4.0, 4.0, &s, &why));
    std::vector<double> iso;
    REQUIRE(brep::TessellateIsolines(s, 4, 0.01, &iso, &why));
    REQUIRE(iso.empty());
  }

  SECTION("zero is a legal setting and means edges only") {
    Solid s;
    REQUIRE(brep::MakeCylinder(World(), 5.0, 10.0, &s, &why));
    std::vector<double> iso;
    REQUIRE(brep::TessellateIsolines(s, 0, 0.01, &iso, &why));
    REQUIRE(iso.empty());
  }

  SECTION("more isolines means more curves, and never one on a seam") {
    Solid s;
    REQUIRE(brep::MakeCylinder(World(), 5.0, 10.0, &s, &why));
    std::vector<double> four;
    std::vector<double> sixteen;
    REQUIRE(brep::TessellateIsolines(s, 4, 0.01, &four, &why));
    REQUIRE(brep::TessellateIsolines(s, 16, 0.01, &sixteen, &why));
    REQUIRE(curveCount(sixteen) > curveCount(four));
    // A ruling exactly on a seam would double an edge that is already drawn. The seams are at
    // angle 0 and pi, so no isoline may sit at either.
    for (std::size_t i = 0; i + 1 < sixteen.size(); i += 6) {
      const double a = std::atan2(sixteen[i + 1], sixteen[i]);
      REQUIRE(std::fabs(a) > 1e-6);
      REQUIRE(std::fabs(std::fabs(a) - kPi) > 1e-6);
    }
  }

  SECTION("refuses a bad tolerance and an invalid solid, like the other tessellators") {
    Solid s;
    REQUIRE(brep::MakeCylinder(World(), 5.0, 10.0, &s, &why));
    std::vector<double> iso;
    REQUIRE_FALSE(brep::TessellateIsolines(s, 4, 0.0, &iso, &why));
    REQUIRE(why == Problem::NonPositiveTolerance);
    Solid broken = s;
    broken.faces.pop_back();
    broken.shells[0].faces.pop_back();
    REQUIRE_FALSE(brep::TessellateIsolines(broken, 4, 0.01, &iso, &why));
    REQUIRE(why == Problem::ShellOpenAtEdge);
  }
}

// ---------------------------------------------------------------------------
// GitHub #150 (3D Phase 7): the earthwork pad — a solid between sampled ground and a flat plane.
// ---------------------------------------------------------------------------

namespace {

/// Ground over `n` x `n` cells of 1 unit, two triangles each, with its height given by `f(x, y)`. Cells where
/// `within(column)` is false are left out.
template <class F>
brep::HeightField FieldOf(int n, double flatZ, bool flatIsBottom, F f, bool (*within)(int) = nullptr) {
  brep::HeightField hf;
  hf.flatZ = flatZ;
  hf.flatIsBottom = flatIsBottom;
  for (int j = 0; j <= n; ++j)
    for (int i = 0; i <= n; ++i)
      hf.nodes.push_back({static_cast<double>(i), static_cast<double>(j), f(static_cast<double>(i), static_cast<double>(j))});
  for (int j = 0; j < n; ++j)
    for (int i = 0; i < n; ++i) {
      if (within && !within(i)) continue;
      const auto a = static_cast<std::uint32_t>(j * (n + 1) + i), d = a + static_cast<std::uint32_t>(n) + 1;
      hf.triangles.insert(hf.triangles.end(), {a, a + 1, d + 1, a, d + 1, d});
    }
  return hf;
}

}  // namespace

TEST_CASE("A pad under level ground is a box, measured exactly", "[brep][issue150][padsolid]") {
  Problem why = Problem::Ok;
  // Ground flat at 10, pad floor at 0, 8 x 8 units of footprint: 640 cubic units, and the answer is
  // arithmetic rather than a tolerance.
  brep::Solid s;
  REQUIRE(brep::MakeHeightFieldSolid(FieldOf(8, 0.0, true, [](double, double) { return 10.0; }), &s, &why));
  const brep::MassProperties mp = brep::ComputeMassProperties(s);
  REQUIRE(mp.valid);
  CHECK(mp.volume == Approx(640.0).epsilon(1e-9));
  // It is a real solid, not a pile of triangles: closed, consistently wound, and it tessellates.
  CHECK(brep::Validate(s) == Problem::Ok);
  brep::Tessellation t;
  REQUIRE(brep::Tessellate(s, 0.02, &t, &why));
  RequireMeshWatertight(t);
  RequireWindingMatchesNormals(t);
  CHECK(TessellatedVolume(t) == Approx(640.0).epsilon(1e-6));
}

TEST_CASE("A pad under sloping ground measures the prism under the slope", "[brep][issue150][padsolid]") {
  // Ground rises 1 per unit of x, from 10 at x=0 to 18 at x=8; mean depth over the footprint is 14,
  // so the volume is 8 * 8 * 14 = 896. A plane is integrated exactly by the two-triangle split, so
  // this is again arithmetic and not an approximation.
  Problem why = Problem::Ok;
  brep::Solid s;
  REQUIRE(brep::MakeHeightFieldSolid(FieldOf(8, 0.0, true, [](double x, double) { return 10.0 + x; }), &s,
                                     &why));
  const brep::MassProperties mp = brep::ComputeMassProperties(s);
  REQUIRE(mp.valid);
  CHECK(mp.volume == Approx(896.0).epsilon(1e-9));
  CHECK(brep::Validate(s) == Problem::Ok);
}

TEST_CASE("A fill pad is the same solid the other way up", "[brep][issue150][padsolid]") {
  // Ground at 2, pad surface at 10: the fill is what must be brought in to reach the pad, 8 deep.
  Problem why = Problem::Ok;
  brep::Solid s;
  REQUIRE(brep::MakeHeightFieldSolid(FieldOf(8, 10.0, false, [](double, double) { return 2.0; }), &s, &why));
  const brep::MassProperties mp = brep::ComputeMassProperties(s);
  REQUIRE(mp.valid);
  CHECK(mp.volume == Approx(512.0).epsilon(1e-9));
  CHECK(brep::Validate(s) == Problem::Ok);
}

TEST_CASE("Only the marked cells are built, walls and all", "[brep][issue150][padsolid]") {
  // Half the footprint, so the volume halves and the solid still closes — the walls appear along the
  // new inside edge, which is what makes an L-shaped or clipped pad possible at all.
  Problem why = Problem::Ok;
  const brep::HeightField hf = FieldOf(8, 0.0, true, [](double, double) { return 10.0; }, [](int column) { return column < 4; });
  brep::Solid s;
  REQUIRE(brep::MakeHeightFieldSolid(hf, &s, &why));
  const brep::MassProperties mp = brep::ComputeMassProperties(s);
  REQUIRE(mp.valid);
  CHECK(mp.volume == Approx(320.0).epsilon(1e-9));
  CHECK(brep::Validate(s) == Problem::Ok);
  brep::Tessellation t;
  REQUIRE(brep::Tessellate(s, 0.02, &t, &why));
  RequireMeshWatertight(t);
}

TEST_CASE("A pad closes to an edge where the ground meets it", "[brep][issue150][padsolid][issue1908]") {
  // Ground rises from the pad's level at x=0 to 8 above it at x=8: a wedge, 8 * 8 * 8 / 2.
  Problem why = Problem::Ok;
  brep::Solid s;
  REQUIRE(brep::MakeHeightFieldSolid(FieldOf(8, 5.0, true, [](double x, double) { return 5.0 + x; }), &s, &why));
  CHECK(brep::Validate(s) == Problem::Ok);
  CHECK(brep::ComputeMassProperties(s).volume == Approx(256.0).epsilon(1e-9));
  // A valley down to the pad's level along the middle, and two corners that touch at one point only.
  REQUIRE(brep::MakeHeightFieldSolid(FieldOf(8, 5.0, true, [](double x, double) { return 5.0 + std::fabs(x - 4.0); }), &s, &why));
  CHECK(brep::Validate(s) == Problem::Ok);
  CHECK(brep::ComputeMassProperties(s).volume == Approx(128.0).epsilon(1e-9));
  brep::HeightField touching;
  touching.nodes = {{0, 0, 3}, {1, 0, 3}, {1, 1, 3}, {2, 1, 3}, {2, 2, 3}, {0, 1, 3}};
  touching.triangles = {0, 1, 2, 2, 3, 4};
  REQUIRE(brep::MakeHeightFieldSolid(touching, &s, &why));
  CHECK(brep::Validate(s) == Problem::Ok);
  CHECK(brep::ComputeMassProperties(s).volume == Approx(3.0).epsilon(1e-9));
}

TEST_CASE("A pad with no depth anywhere is refused, by name", "[brep][issue150][padsolid]") {
  // Ground sitting exactly on the pad elevation: there is no earthwork, and an empty solid would be
  // worse than a refusal (REQ-201).
  Problem why = Problem::Ok;
  brep::Solid s;
  CHECK_FALSE(brep::MakeHeightFieldSolid(FieldOf(4, 5.0, true, [](double, double) { return 5.0; }), &s, &why));
  CHECK(why == Problem::SlicePlaneMissesSolid);
}

TEST_CASE("A pad holds up at the size a real site needs", "[brep][issue150][padsolid]") {
  // 40 x 40 cells is 1,600 columns — about 8,000 faces once tops, bottoms and walls are counted.
  // Worth asserting rather than assuming: nothing else in this kernel builds a solid with thousands
  // of planar faces, and the whole pad feature rests on that being a solid the rest of the program
  // can measure, validate and draw.
  Problem why = Problem::Ok;
  brep::Solid s;
  REQUIRE(brep::MakeHeightFieldSolid(FieldOf(40, 0.0, true, [](double x, double y) {
                                       return 20.0 + 0.1 * x - 0.05 * y;
                                     }),
                                     &s, &why));
  CHECK(s.faces.size() > 3000u);
  CHECK(brep::Validate(s) == Problem::Ok);
  const brep::MassProperties mp = brep::ComputeMassProperties(s);
  REQUIRE(mp.valid);
  // Mean ground over the 40 x 40 footprint: 20 + 0.1*20 - 0.05*20 = 21. Volume 1600 * 21 = 33,600.
  CHECK(mp.volume == Approx(33600.0).epsilon(1e-9));
  brep::Tessellation t;
  REQUIRE(brep::Tessellate(s, 0.05, &t, &why));
  RequireMeshWatertight(t);
}

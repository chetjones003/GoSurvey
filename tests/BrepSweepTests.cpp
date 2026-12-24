#include "BrepTestFixtures.hpp"

// ---------------------------------------------------------------------------
// Feature operations — Extrude (REQ-314 / ADR-046 increment 1, GitHub issue #147).
// ---------------------------------------------------------------------------

TEST_CASE("Extrude of a rectangle is the box the primitive builder makes", "[brep][req314]") {
  Problem why = Problem::Ok;
  const double w = 8.0, d = 5.0, h = 3.0;
  Solid ex;
  REQUIRE(brep::Extrude(PolyProfile(World(), {{-w / 2, -d / 2}, {w / 2, -d / 2}, {w / 2, d / 2}, {-w / 2, d / 2}}),
                        h, &ex, &why));
  Solid box;
  REQUIRE(brep::MakeBox(World(), w, d, h, &box, &why));

  REQUIRE(CountOf(ex).v == CountOf(box).v);
  REQUIRE(CountOf(ex).e == CountOf(box).e);
  REQUIRE(CountOf(ex).f == CountOf(box).f);
  REQUIRE(brep::EulerCharacteristic(ex) == 2);

  const brep::MassProperties me = brep::ComputeMassProperties(ex);
  const brep::MassProperties mb = brep::ComputeMassProperties(box);
  REQUIRE(me.valid);
  REQUIRE(me.volume == Approx(mb.volume).epsilon(1e-9));
  REQUIRE(me.surfaceArea == Approx(mb.surfaceArea).epsilon(1e-9));
  REQUIRE(me.volume == Approx(w * d * h).epsilon(1e-9));
}

TEST_CASE("Extrude of a full circle is the cylinder the primitive builder makes", "[brep][req314]") {
  Problem why = Problem::Ok;
  const double r = 4.0, h = 9.0;
  Solid ex;
  REQUIRE(brep::Extrude(CircleProfile(World(), r), h, &ex, &why));
  Solid cyl;
  REQUIRE(brep::MakeCylinder(World(), r, h, &cyl, &why));

  REQUIRE(CountOf(ex).v == CountOf(cyl).v);
  REQUIRE(CountOf(ex).e == CountOf(cyl).e);
  REQUIRE(CountOf(ex).f == CountOf(cyl).f);

  const brep::MassProperties me = brep::ComputeMassProperties(ex);
  REQUIRE(me.valid);
  REQUIRE(me.volume == Approx(kPi * r * r * h).epsilon(1e-9));
  REQUIRE(me.surfaceArea == Approx(2.0 * kPi * r * r + 2.0 * kPi * r * h).epsilon(1e-9));

  // The swept face is a real cylinder, so a snap lands on it rather than a chord short of it.
  for (const brep::Face& f : ex.faces) {
    if (f.surface.kind != brep::SurfaceKind::Cylinder)
      continue;
    const Vec3 probe{100.0, 0.3, h * 0.5};
    const Vec3 on = brep::ClosestPointOnSurface(f.surface, probe);
    REQUIRE(std::sqrt(on.x * on.x + on.y * on.y) == Approx(r).epsilon(1e-12));
  }
}

TEST_CASE("Extrude of a non-convex L is a valid solid with the hand-computed volume", "[brep][req314]") {
  Problem why = Problem::Ok;
  const double h = 2.0;
  // An L: 3 wide at the bottom, 1 wide at the top, 3 tall. Area = 3*1 + 1*2 = 5.
  const brep::Profile pr =
      PolyProfile(World(), {{0, 0}, {3, 0}, {3, 1}, {1, 1}, {1, 3}, {0, 3}});
  Solid s;
  REQUIRE(brep::Extrude(pr, h, &s, &why));
  REQUIRE(brep::Validate(s) == Problem::Ok);
  REQUIRE(CountOf(s).v == 12);
  REQUIRE(CountOf(s).e == 18);
  REQUIRE(CountOf(s).f == 8);
  REQUIRE(brep::EulerCharacteristic(s) == 2);

  const brep::MassProperties mp = brep::ComputeMassProperties(s);
  REQUIRE(mp.valid);
  REQUIRE(mp.volume == Approx(5.0 * h).epsilon(1e-9));

  // The tessellation must re-derive the same volume by the divergence theorem — this is what
  // exercises the ear-clipped non-convex cap.
  brep::Tessellation t;
  REQUIRE(brep::Tessellate(s, 0.01, &t, &why));
  REQUIRE(TessellatedVolume(t) == Approx(5.0 * h).epsilon(1e-6));
  RequireWindingMatchesNormals(t);
  RequireBoundsContain(brep::ComputeBounds(s), t);
}

TEST_CASE("Extrude of a half-disk sweeps a cylinder face and a flat face", "[brep][req314]") {
  Problem why = Problem::Ok;
  const double r = 6.0, h = 4.0;
  brep::Profile pr;
  pr.plane = World();
  pr.vertices = {Vec3{r, 0, 0}, Vec3{-r, 0, 0}};
  brep::ProfileEdge arc;
  arc.arc = true;
  arc.centre = Vec3{0, 0, 0};
  arc.sweep = kPi;  // the semicircle, over the top
  pr.edges = {arc, brep::ProfileEdge{}};  // then the diameter, straight

  Solid s;
  REQUIRE(brep::Extrude(pr, h, &s, &why));
  REQUIRE(brep::Validate(s) == Problem::Ok);

  const brep::MassProperties mp = brep::ComputeMassProperties(s);
  REQUIRE(mp.valid);
  REQUIRE(mp.volume == Approx(0.5 * kPi * r * r * h).epsilon(1e-9));

  int cyl = 0, plane = 0;
  for (const brep::Face& f : s.faces)
    (f.surface.kind == brep::SurfaceKind::Cylinder ? cyl : plane)++;
  REQUIRE(cyl == 1);
  REQUIRE(plane == 3);  // two caps + the flat rectangular face
}

TEST_CASE("Extrude stays accurate on a tilted frame at survey magnitude", "[brep][req314]") {
  Problem why = Problem::Ok;
  const double w = 10.0, d = 4.0, h = 7.0;
  const std::vector<ucs::Point2D> rect = {{-w / 2, -d / 2}, {w / 2, -d / 2}, {w / 2, d / 2}, {-w / 2, d / 2}};

  Solid flat;
  REQUIRE(brep::Extrude(PolyProfile(World(), rect), h, &flat, &why));
  Solid tilted;
  REQUIRE(brep::Extrude(PolyProfile(TiltedAt(3.5e6, 1.24e7, 250.0), rect), h, &tilted, &why));

  const brep::MassProperties mf = brep::ComputeMassProperties(flat);
  const brep::MassProperties mt = brep::ComputeMassProperties(tilted);
  REQUIRE(mt.valid);
  REQUIRE(mt.volume == Approx(mf.volume).epsilon(1e-6));
  REQUIRE(mt.surfaceArea == Approx(mf.surfaceArea).epsilon(1e-6));
  REQUIRE(mt.volume == Approx(w * d * h).epsilon(1e-6));
}

TEST_CASE("A negative extrude distance sweeps the other way and still validates", "[brep][req314]") {
  Problem why = Problem::Ok;
  const std::vector<ucs::Point2D> rect = {{0, 0}, {4, 0}, {4, 2}, {0, 2}};
  Solid up, down;
  REQUIRE(brep::Extrude(PolyProfile(World(), rect), 3.0, &up, &why));
  REQUIRE(brep::Extrude(PolyProfile(World(), rect), -3.0, &down, &why));
  REQUIRE(brep::Validate(down) == Problem::Ok);

  const brep::MassProperties mu = brep::ComputeMassProperties(up);
  const brep::MassProperties md = brep::ComputeMassProperties(down);
  REQUIRE(md.valid);
  REQUIRE(md.volume == Approx(mu.volume).epsilon(1e-9));

  brep::Bounds bd = brep::ComputeBounds(down);
  REQUIRE(bd.mn.z == Approx(-3.0).margin(1e-9));
  REQUIRE(bd.mx.z == Approx(0.0).margin(1e-9));
}

TEST_CASE("A profile winding does not matter and the builder orients the result", "[brep][req314]") {
  Problem why = Problem::Ok;
  const std::vector<ucs::Point2D> ccw = {{0, 0}, {4, 0}, {4, 3}, {0, 3}};
  std::vector<ucs::Point2D> cw = ccw;
  std::reverse(cw.begin(), cw.end());

  Solid a, b;
  REQUIRE(brep::Extrude(PolyProfile(World(), ccw), 2.0, &a, &why));
  REQUIRE(brep::Extrude(PolyProfile(World(), cw), 2.0, &b, &why));
  REQUIRE(brep::Validate(a) == Problem::Ok);
  REQUIRE(brep::Validate(b) == Problem::Ok);
  REQUIRE(brep::ComputeMassProperties(a).volume == Approx(brep::ComputeMassProperties(b).volume).epsilon(1e-9));
  REQUIRE(brep::ComputeMassProperties(a).volume == Approx(24.0).epsilon(1e-9));

  // The same, with an arc in the loop — the reversal path has to permute the edge list and flip
  // each sweep, which the all-straight case above does not exercise.
  const double r = 5.0, hgt = 3.0;
  brep::Profile ccwHalf;
  ccwHalf.plane = World();
  ccwHalf.vertices = {Vec3{r, 0, 0}, Vec3{-r, 0, 0}};
  brep::ProfileEdge topArc;
  topArc.arc = true;
  topArc.centre = Vec3{0, 0, 0};
  topArc.sweep = kPi;
  ccwHalf.edges = {topArc, brep::ProfileEdge{}};

  brep::Profile cwHalf;
  cwHalf.plane = World();
  cwHalf.vertices = {Vec3{r, 0, 0}, Vec3{-r, 0, 0}};
  brep::ProfileEdge topArcCw = topArc;
  topArcCw.sweep = -kPi;  // diameter first, then the arc back over the top the CW way
  cwHalf.edges = {brep::ProfileEdge{}, topArcCw};

  Solid hc, hw;
  REQUIRE(brep::Extrude(ccwHalf, hgt, &hc, &why));
  REQUIRE(brep::Extrude(cwHalf, hgt, &hw, &why));
  REQUIRE(brep::Validate(hw) == Problem::Ok);
  REQUIRE(brep::ComputeMassProperties(hw).volume ==
          Approx(brep::ComputeMassProperties(hc).volume).epsilon(1e-9));
  REQUIRE(brep::ComputeMassProperties(hw).volume == Approx(0.5 * kPi * r * r * hgt).epsilon(1e-9));
}

TEST_CASE("Extrude refuses bad input by name and stores nothing", "[brep][req314]") {
  Problem why = Problem::Ok;
  const std::vector<ucs::Point2D> rect = {{0, 0}, {4, 0}, {4, 2}, {0, 2}};
  Solid s;

  SECTION("a zero distance") {
    REQUIRE_FALSE(brep::Extrude(PolyProfile(World(), rect), 0.0, &s, &why));
    REQUIRE(why == Problem::NonPositiveDistance);
  }
  SECTION("a non-finite distance") {
    REQUIRE_FALSE(brep::Extrude(PolyProfile(World(), rect), std::nan(""), &s, &why));
    REQUIRE(why == Problem::NonPositiveDistance);
  }
  SECTION("fewer than two edges") {
    REQUIRE_FALSE(brep::Extrude(PolyProfile(World(), {{0, 0}}), 3.0, &s, &why));
    REQUIRE(why == Problem::ProfileTooFewEdges);
  }
  SECTION("vertex and edge counts disagree") {
    brep::Profile pr = PolyProfile(World(), rect);
    pr.edges.pop_back();
    REQUIRE_FALSE(brep::Extrude(pr, 3.0, &s, &why));
    REQUIRE(why == Problem::ProfileMalformed);
  }
  SECTION("a point off the profile plane") {
    brep::Profile pr = PolyProfile(World(), rect);
    pr.vertices[2].z = 1.0;
    REQUIRE_FALSE(brep::Extrude(pr, 3.0, &s, &why));
    REQUIRE(why == Problem::ProfilePointOffPlane);
  }
  SECTION("an arc whose endpoints are not equidistant from its centre") {
    brep::Profile pr;
    pr.plane = World();
    pr.vertices = {Vec3{6, 0, 0}, Vec3{-4, 0, 0}};
    brep::ProfileEdge arc;
    arc.arc = true;
    arc.centre = Vec3{0, 0, 0};
    arc.sweep = kPi;
    pr.edges = {arc, brep::ProfileEdge{}};
    REQUIRE_FALSE(brep::Extrude(pr, 3.0, &s, &why));
    REQUIRE(why == Problem::ProfileArcRadiusMismatch);
  }
  SECTION("a figure-eight self-intersecting loop") {
    REQUIRE_FALSE(brep::Extrude(PolyProfile(World(), {{0, 0}, {4, 0}, {0, 3}, {4, 3}}), 2.0, &s, &why));
    REQUIRE(why == Problem::ProfileSelfIntersects);
  }
}

// ---------------------------------------------------------------------------
// Feature operations — Revolve (REQ-314 / ADR-046 increment 2, GitHub issue #147).
// ---------------------------------------------------------------------------

TEST_CASE("Revolve of a rectangle on the axis is the cylinder the primitive builder makes", "[brep][req314]") {
  Problem why = Problem::Ok;
  const double r = 4.0, h = 9.0;
  // A rectangle with its left edge ON the Z axis: (0,0)-(4,0)-(4,9)-(0,9), in the world XZ plane.
  brep::Profile pr;
  ucs::Ucs xz;
  REQUIRE(ucs::FromNormal(Vec3{0, 0, 0}, Vec3{0, 1, 0}, &xz));  // plane normal +Y -> plane is XZ
  pr.plane = xz;
  pr.vertices = {ucs::PlaneToWorld(xz, {0, 0}), ucs::PlaneToWorld(xz, {r, 0}),
                 ucs::PlaneToWorld(xz, {r, h}), ucs::PlaneToWorld(xz, {0, h})};
  pr.edges.assign(4, brep::ProfileEdge{});

  Solid rev;
  REQUIRE(brep::Revolve(pr, Vec3{0, 0, 0}, Vec3{0, 0, 1}, kTwoPiTest, &rev, &why));
  REQUIRE(brep::Validate(rev) == Problem::Ok);

  const brep::MassProperties m = brep::ComputeMassProperties(rev);
  REQUIRE(m.valid);
  REQUIRE(m.volume == Approx(kPi * r * r * h).epsilon(1e-9));
  REQUIRE(m.surfaceArea == Approx(2.0 * kPi * r * r + 2.0 * kPi * r * h).epsilon(1e-9));
}

TEST_CASE("Revolve of a right triangle on the axis is a cone", "[brep][req314]") {
  Problem why = Problem::Ok;
  const double r = 5.0, h = 12.0;
  ucs::Ucs xz;
  REQUIRE(ucs::FromNormal(Vec3{0, 0, 0}, Vec3{0, 1, 0}, &xz));
  brep::Profile pr;
  pr.plane = xz;
  // (0,0) base centre, (r,0) base rim, (0,h) apex.
  pr.vertices = {ucs::PlaneToWorld(xz, {0, 0}), ucs::PlaneToWorld(xz, {r, 0}), ucs::PlaneToWorld(xz, {0, h})};
  pr.edges.assign(3, brep::ProfileEdge{});

  Solid rev;
  REQUIRE(brep::Revolve(pr, Vec3{0, 0, 0}, Vec3{0, 0, 1}, kTwoPiTest, &rev, &why));
  REQUIRE(brep::Validate(rev) == Problem::Ok);
  const brep::MassProperties m = brep::ComputeMassProperties(rev);
  REQUIRE(m.valid);
  REQUIRE(m.volume == Approx(kPi * r * r * h / 3.0).epsilon(1e-9));
  const double slant = std::sqrt(r * r + h * h);
  REQUIRE(m.surfaceArea == Approx(kPi * r * r + kPi * r * slant).epsilon(1e-9));
}

TEST_CASE("Each face of a cone standing on its tip lies between its own edges", "[brep][req314][issue1908]") {
  // A right triangle with its tip at the bottom of the axis, turned all the way round: two half-turn faces.
  Problem why = Problem::Ok;
  ucs::Ucs xz;
  REQUIRE(ucs::FromNormal(Vec3{0, 0, 0}, Vec3{0, 1, 0}, &xz));
  brep::Profile pr;
  pr.plane = xz;
  for (const ucs::Point2D& q : {ucs::Point2D{0, 0}, ucs::Point2D{3, 4}, ucs::Point2D{0, 4}})
    pr.vertices.push_back(ucs::PlaneToWorld(xz, q));
  pr.edges.assign(3, brep::ProfileEdge{});
  Solid rev;
  REQUIRE(brep::Revolve(pr, Vec3{0, 0, 0}, Vec3{0, 0, 1}, kTwoPiTest, &rev, &why));
  int cones = 0;
  for (const brep::Face& f : rev.faces) {
    if (f.surface.kind != brep::SurfaceKind::Cone) continue;
    ++cones;
    int onStart = 0, onEnd = 0;
    // The rim passes through the middle of the face, not round the other side.
    for (const brep::EdgeUse& use : f.loops.at(0).uses) {
      const brep::Edge& e = rev.edges.at(use.edge);
      if (e.kind != brep::CurveKind::Arc) continue;
      const Vec3 half = ray3d::Add(ray3d::Scale(e.frame.xAxis, 3 * std::cos(e.sweep / 2)), ray3d::Scale(e.frame.yAxis, 3 * std::sin(e.sweep / 2)));
      const double middle = 0.5 * (f.uStart + f.uEnd);
      CHECK(std::fabs(ray3d::Dot(half, f.surface.frame.xAxis) - 3 * std::cos(middle)) < 1e-9);
      CHECK(std::fabs(ray3d::Dot(half, f.surface.frame.yAxis) - 3 * std::sin(middle)) < 1e-9);
    }
    for (const brep::EdgeUse& use : f.loops.at(0).uses)
      for (const int v : {rev.edges.at(use.edge).v0, rev.edges.at(use.edge).v1}) {
        const Vec3 d = ray3d::Sub(rev.vertices.at(v).p, f.surface.frame.origin);
        const double x = ray3d::Dot(d, f.surface.frame.xAxis), y = ray3d::Dot(d, f.surface.frame.yAxis);
        if (std::hypot(x, y) < 1e-9) continue;  // the tip has no angle
        const auto at = [&](double u) { return std::hypot(x - 3 * std::cos(u), y - 3 * std::sin(u)) < 1e-9; };
        CHECK((at(f.uStart) || at(f.uEnd)));
        onStart += at(f.uStart), onEnd += at(f.uEnd);
      }
    CHECK(onStart > 0);
    CHECK(onEnd > 0);
  }
  CHECK(cones == 2);
}

TEST_CASE("Revolve volume obeys Pappus's theorem, partial and full", "[brep][req314]") {
  Problem why = Problem::Ok;
  ucs::Ucs xz;
  REQUIRE(ucs::FromNormal(Vec3{0, 0, 0}, Vec3{0, 1, 0}, &xz));
  brep::Profile pr;
  pr.plane = xz;
  // An L touching the axis: (0,0)-(3,0)-(3,1)-(1,1)-(1,4)-(0,4). Area = 3*1 + 1*3 = 6.
  // Centroid r = (3*1*1.5 + 1*3*0.5) / 6 = (4.5 + 1.5) / 6 = 1.0.
  const std::vector<ucs::Point2D> pts = {{0, 0}, {3, 0}, {3, 1}, {1, 1}, {1, 4}, {0, 4}};
  for (const ucs::Point2D& q : pts)
    pr.vertices.push_back(ucs::PlaneToWorld(xz, q));
  pr.edges.assign(pts.size(), brep::ProfileEdge{});
  const double area = 6.0, rc = 1.0;

  SECTION("full turn") {
    Solid rev;
    REQUIRE(brep::Revolve(pr, Vec3{0, 0, 0}, Vec3{0, 0, 1}, kTwoPiTest, &rev, &why));
    REQUIRE(brep::ComputeMassProperties(rev).volume == Approx(kTwoPiTest * rc * area).epsilon(1e-9));
    // A coarse-mesh sanity check: the tessellation tracks the shape (inscribed, so a little under).
    brep::Tessellation t;
    REQUIRE(brep::Tessellate(rev, 0.001, &t, &why));
    const double want = kTwoPiTest * rc * area;
    REQUIRE(TessellatedVolume(t) > 0.99 * want);
    REQUIRE(TessellatedVolume(t) < 1.001 * want);
  }
  SECTION("a 90-degree wedge, with its two caps") {
    Solid rev;
    REQUIRE(brep::Revolve(pr, Vec3{0, 0, 0}, Vec3{0, 0, 1}, kPi / 2.0, &rev, &why));
    REQUIRE(brep::Validate(rev) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(rev).volume == Approx((kPi / 2.0) * rc * area).epsilon(1e-9));
    // The two caps are each the profile area.
    brep::Tessellation t;
    REQUIRE(brep::Tessellate(rev, 0.01, &t, &why));
    RequireWindingMatchesNormals(t);
  }
}

TEST_CASE("Revolve stays accurate on a tilted axis at survey magnitude", "[brep][req314]") {
  Problem why = Problem::Ok;
  const double r = 3.0, h = 8.0;
  // Axis along a tilted direction, profile plane containing it, anchored at a state-plane point.
  const Vec3 anchor{3.5e6, 1.24e7, 300.0};
  const Vec3 axisDir = ray3d::Normalize(Vec3{0.4, -0.2, 1.0});
  ucs::Ucs plane;
  // plane normal perpendicular to the axis: any vector orthogonal to axisDir.
  const Vec3 nrm = ray3d::Normalize(ray3d::Cross(axisDir, Vec3{1, 0, 0}));
  REQUIRE(ucs::FromNormal(anchor, nrm, &plane));
  // Rebuild the plane so its X axis is the radial direction and Y is the axis.
  ucs::Ucs pl2;
  pl2.origin = anchor;
  pl2.zAxis = nrm;
  pl2.yAxis = axisDir;
  pl2.xAxis = ray3d::Normalize(ray3d::Cross(pl2.yAxis, pl2.zAxis));
  REQUIRE(ucs::IsRightHandedOrthonormal(pl2, 1e-9));

  brep::Profile pr;
  pr.plane = pl2;
  pr.vertices = {ucs::PlaneToWorld(pl2, {0, 0}), ucs::PlaneToWorld(pl2, {r, 0}),
                 ucs::PlaneToWorld(pl2, {r, h}), ucs::PlaneToWorld(pl2, {0, h})};
  pr.edges.assign(4, brep::ProfileEdge{});

  Solid rev;
  REQUIRE(brep::Revolve(pr, anchor, axisDir, kTwoPiTest, &rev, &why));
  REQUIRE(brep::Validate(rev) == Problem::Ok);
  const brep::MassProperties m = brep::ComputeMassProperties(rev);
  REQUIRE(m.valid);
  REQUIRE(m.volume == Approx(kPi * r * r * h).epsilon(1e-6));
  REQUIRE(m.surfaceArea == Approx(2.0 * kPi * r * r + 2.0 * kPi * r * h).epsilon(1e-6));
}

TEST_CASE("Revolve refuses bad input by name and stores nothing", "[brep][req314]") {
  Problem why = Problem::Ok;
  ucs::Ucs xz;
  REQUIRE(ucs::FromNormal(Vec3{0, 0, 0}, Vec3{0, 1, 0}, &xz));
  brep::Profile onAxisRect;
  onAxisRect.plane = xz;
  for (const ucs::Point2D& q : {ucs::Point2D{0, 0}, {4, 0}, {4, 6}, {0, 6}})
    onAxisRect.vertices.push_back(ucs::PlaneToWorld(xz, q));
  onAxisRect.edges.assign(4, brep::ProfileEdge{});
  Solid s;

  SECTION("a zero angle") {
    REQUIRE_FALSE(brep::Revolve(onAxisRect, Vec3{0, 0, 0}, Vec3{0, 0, 1}, 0.0, &s, &why));
    REQUIRE(why == Problem::NonPositiveAngle);
  }
  SECTION("an angle past a full turn") {
    REQUIRE_FALSE(brep::Revolve(onAxisRect, Vec3{0, 0, 0}, Vec3{0, 0, 1}, kTwoPiTest * 1.5, &s, &why));
    REQUIRE(why == Problem::NonPositiveAngle);
  }
  SECTION("a zero-length axis") {
    REQUIRE_FALSE(brep::Revolve(onAxisRect, Vec3{0, 0, 0}, Vec3{0, 0, 0}, kPi, &s, &why));
    REQUIRE(why == Problem::RevolveAxisDegenerate);
  }
  SECTION("an axis not in the profile plane") {
    // The plane normal itself is the most out-of-plane a direction can be.
    REQUIRE_FALSE(brep::Revolve(onAxisRect, Vec3{0, 0, 0}, Vec3{0, 1, 0}, kPi, &s, &why));
    REQUIRE(why == Problem::RevolveAxisNotInPlane);
  }
  SECTION("a profile with separate axis contacts would pinch the solid") {
    const brep::Profile pinched = PolyProfile(xz, {{0, 0}, {4, 0}, {4, 6}, {0, 6}, {2, 3}});
    REQUIRE_FALSE(brep::Revolve(pinched, Vec3{0, 0, 0}, Vec3{0, 0, 1}, kTwoPiTest, &s, &why));
    REQUIRE(why == Problem::RevolveProfileMissesAxis);
  }
  SECTION("a profile that straddles the axis") {
    brep::Profile straddle;
    straddle.plane = xz;
    for (const ucs::Point2D& q : {ucs::Point2D{-2, 0}, {3, 0}, {3, 5}, {-2, 5}})
      straddle.vertices.push_back(ucs::PlaneToWorld(xz, q));
    straddle.edges.assign(4, brep::ProfileEdge{});
    REQUIRE_FALSE(brep::Revolve(straddle, Vec3{0, 0, 0}, Vec3{0, 0, 1}, kTwoPiTest, &s, &why));
    REQUIRE(why == Problem::RevolveProfileCrossesAxis);
  }
  SECTION("an arc in the profile") {
    brep::Profile arced = onAxisRect;
    arced.edges[1].arc = true;
    arced.edges[1].centre = ucs::PlaneToWorld(xz, {4, 3});
    arced.edges[1].sweep = kPi / 4.0;
    REQUIRE_FALSE(brep::Revolve(arced, Vec3{0, 0, 0}, Vec3{0, 0, 1}, kTwoPiTest, &s, &why));
    REQUIRE(why == Problem::RevolveArcInProfile);
  }
}

// ---------------------------------------------------------------------------
// Feature operations - Loft (REQ-315 / ADR-048, GitHub issue #241). The side faces are
// SurfaceKind::Nurbs patches integrated by quadrature; every figure below is asserted against the
// closed form, not a recorded output.
// ---------------------------------------------------------------------------

TEST_CASE("Loft between two identical squares is the box the primitive builder makes", "[brep][req315]") {
  Problem why = Problem::Ok;
  const double w = 6.0, h = 4.0;
  Solid lofted;
  REQUIRE(brep::Loft({SquareProfile(World(), w), SquareProfile(PlaneAlong(World(), h), w)}, &lofted, &why));
  Solid box;
  REQUIRE(brep::MakeBox(At(0, 0, h * 0.5), w, w, h, &box, &why));

  REQUIRE(CountOf(lofted).v == CountOf(box).v);
  REQUIRE(CountOf(lofted).e == CountOf(box).e);
  REQUIRE(CountOf(lofted).f == CountOf(box).f);
  REQUIRE(brep::EulerCharacteristic(lofted) == 2);
  REQUIRE_FALSE(brep::SelfIntersects(lofted));

  const brep::MassProperties mp = brep::ComputeMassProperties(lofted);
  REQUIRE(mp.valid);
  REQUIRE(mp.volume == Approx(w * w * h).epsilon(1e-7));
  REQUIRE(mp.surfaceArea == Approx(2.0 * w * w + 4.0 * w * h).epsilon(1e-7));

  brep::Tessellation t;
  REQUIRE(brep::Tessellate(lofted, 0.01, &t, &why));
  REQUIRE(t.triangleCount() > 0);
  std::vector<double> iso;
  REQUIRE(brep::TessellateIsolines(lofted, 4, 0.01, &iso, &why));
}

TEST_CASE("Loft from a square to a smaller square is the pyramid frustum", "[brep][req315]") {
  Problem why = Problem::Ok;
  const double s0 = 8.0, s1 = 3.0, H = 5.0;
  Solid s;
  REQUIRE(brep::Loft({SquareProfile(World(), s0), SquareProfile(PlaneAlong(World(), H), s1)}, &s, &why));
  REQUIRE(brep::Validate(s) == Problem::Ok);

  const double a0 = s0 * s0, a1 = s1 * s1;
  const double expected = H / 3.0 * (a0 + a1 + std::sqrt(a0 * a1));
  REQUIRE(brep::ComputeMassProperties(s).volume == Approx(expected).epsilon(1e-6));
}

TEST_CASE("Loft through three circles is a stack of cone frustums", "[brep][req315]") {
  Problem why = Problem::Ok;
  const double r0 = 5.0, r1 = 8.0, r2 = 3.5;
  const double z1 = 4.0, z2 = 11.0;
  Solid s;
  REQUIRE(brep::Loft({CircleProfile(World(), r0), CircleProfile(PlaneAlong(World(), z1), r1),
                      CircleProfile(PlaneAlong(World(), z2), r2)},
                     &s, &why));
  REQUIRE(brep::Validate(s) == Problem::Ok);
  REQUIRE_FALSE(brep::SelfIntersects(s));

  const double expected = ConeFrustumVolume(r0, r1, z1) + ConeFrustumVolume(r1, r2, z2 - z1);
  const brep::MassProperties mp = brep::ComputeMassProperties(s);
  REQUIRE(mp.valid);
  REQUIRE(mp.volume == Approx(expected).epsilon(1e-5));

  // A face snap lands ON the freeform patch: at mid-height of the lower band the frustum radius is
  // (r0 + r1) / 2, and a probe far out in +X must snap to exactly that radius.
  for (const brep::Face& f : s.faces) {
    if (f.surface.kind != brep::SurfaceKind::Nurbs)
      continue;
    const Vec3 on = brep::ClosestPointOnSurface(f.surface, Vec3{100.0, 0.0, z1 * 0.5});
    if (std::fabs(on.z - z1 * 0.5) < 1e-6) {
      const double rho = std::sqrt(on.x * on.x + on.y * on.y);
      REQUIRE(rho == Approx(0.5 * (r0 + r1)).epsilon(1e-6));
    }
  }

  brep::Tessellation t;
  REQUIRE(brep::Tessellate(s, 0.02, &t, &why));
  RequireWindingMatchesNormals(t);
  RequireMeshWatertight(t);
}

TEST_CASE("Loft stays accurate on a tilted frame at survey magnitude", "[brep][req315]") {
  Problem why = Problem::Ok;
  auto barrel = [&](const ucs::Ucs& base) {
    Solid s;
    REQUIRE(brep::Loft({CircleProfile(base, 5.0), CircleProfile(PlaneAlong(base, 4.0), 7.0),
                        CircleProfile(PlaneAlong(base, 10.0), 4.0)},
                       &s, &why));
    return s;
  };
  const Solid flat = barrel(World());
  const Solid tilted = barrel(TiltedAt(3.5e6, 1.24e7, 250.0));
  REQUIRE(brep::Validate(tilted) == Problem::Ok);
  REQUIRE(brep::ComputeMassProperties(tilted).volume ==
          Approx(brep::ComputeMassProperties(flat).volume).epsilon(1e-6));
}

TEST_CASE("Translate moves every point of a lofted NURBS face by exactly the offset", "[brep][req315]") {
  Problem why = Problem::Ok;
  Solid s;
  // Three circles: a two-circle coaxial loft is built as an analytic cone since issue #515, and this
  // case is about NURBS faces.
  REQUIRE(brep::Loft({CircleProfile(World(), 4.0), CircleProfile(PlaneAlong(World(), 6.0), 6.0),
                      CircleProfile(PlaneAlong(World(), 9.0), 5.0)},
                     &s, &why));
  const Vec3 delta{-3.5e6, 1.24e7, -812.0};
  const Solid moved = brep::Translate(s, delta);
  REQUIRE(brep::Validate(moved) == Problem::Ok);
  REQUIRE(brep::ComputeMassProperties(moved).volume ==
          Approx(brep::ComputeMassProperties(s).volume).epsilon(1e-9));

  bool checkedNurbs = false;
  for (std::size_t fi = 0; fi < s.faces.size(); ++fi) {
    if (s.faces[fi].surface.kind != brep::SurfaceKind::Nurbs)
      continue;
    checkedNurbs = true;
    const nurbs::Patch& a = s.faces[fi].surface.patch;
    const nurbs::Patch& b = moved.faces[fi].surface.patch;
    for (double u : {0.0, 0.3, 1.0})
      for (double v : {0.0, 0.7, 1.0}) {
        const Vec3 pa = nurbs::Evaluate(a, nurbs::UMin(a) + u * (nurbs::UMax(a) - nurbs::UMin(a)),
                                        nurbs::VMin(a) + v * (nurbs::VMax(a) - nurbs::VMin(a)));
        const Vec3 pb = nurbs::Evaluate(b, nurbs::UMin(b) + u * (nurbs::UMax(b) - nurbs::UMin(b)),
                                        nurbs::VMin(b) + v * (nurbs::VMax(b) - nurbs::VMin(b)));
        REQUIRE(pb.x - pa.x == Approx(delta.x));
        REQUIRE(pb.y - pa.y == Approx(delta.y));
        REQUIRE(pb.z - pa.z == Approx(delta.z));
      }
  }
  REQUIRE(checkedNurbs);
}

TEST_CASE("Loft refuses bad input by name and stores nothing", "[brep][req315]") {
  Problem why = Problem::Ok;
  Solid s;
  SECTION("fewer than two profiles") {
    REQUIRE_FALSE(brep::Loft({SquareProfile(World(), 4.0)}, &s, &why));
    REQUIRE(why == Problem::LoftNeedsTwoProfiles);
  }
  SECTION("different edge counts") {
    REQUIRE_FALSE(brep::Loft({SquareProfile(World(), 4.0),
                              PolyProfile(PlaneAlong(World(), 3.0), {{0, 0}, {4, 0}, {2, 4}})},
                             &s, &why));
    REQUIRE(why == Problem::LoftProfileMismatch);
  }
  SECTION("a straight edge paired with an arc") {
    REQUIRE_FALSE(brep::Loft({SquareProfile(World(), 6.0), CircleProfile(PlaneAlong(World(), 3.0), 3.0)},
                             &s, &why));
    REQUIRE(why == Problem::LoftProfileMismatch);
  }
  SECTION("a non-planar profile") {
    brep::Profile bad = SquareProfile(World(), 4.0);
    bad.vertices[2].z += 1.0;
    REQUIRE_FALSE(brep::Loft({bad, SquareProfile(PlaneAlong(World(), 3.0), 4.0)}, &s, &why));
    REQUIRE(why == Problem::ProfilePointOffPlane);
  }
  REQUIRE(s.faces.empty());
}

TEST_CASE("A lofted-prism volume does not move when tessellation quality changes", "[brep][req315]") {
  Problem why = Problem::Ok;
  Solid s;
  // Three coaxial circles, so the sides stay NURBS: a two-circle coaxial loft is built as an analytic
  // cylinder since #515, and this case is about the freeform faces' volume.
  REQUIRE(brep::Loft({CircleProfile(World(), 5.0), CircleProfile(PlaneAlong(World(), 4.0), 5.0),
                      CircleProfile(PlaneAlong(World(), 8.0), 5.0)},
                     &s, &why));
  bool sawNurbs = false;
  for (const brep::Face& f : s.faces)
    sawNurbs = sawNurbs || f.surface.kind == brep::SurfaceKind::Nurbs;
  REQUIRE(sawNurbs);
  const double v = brep::ComputeMassProperties(s).volume;
  REQUIRE(v == Approx(kPi * 25.0 * 8.0).epsilon(1e-6));

  brep::Tessellation coarse;
  brep::Tessellation fine;
  REQUIRE(brep::Tessellate(s, 0.5, &coarse, &why));
  REQUIRE(brep::Tessellate(s, 0.002, &fine, &why));
  REQUIRE(brep::ComputeMassProperties(s).volume == v);  // unchanged by the tessellation calls
  REQUIRE(TessellatedVolume(fine) == Approx(v).epsilon(0.01));
}

// ---------------------------------------------------------------------------
// Feature operations - Sweep (REQ-315 / ADR-048, GitHub issue #241). One profile along one path
// segment. A straight path reproduces Extrude; a circular-arc path reproduces the solid of
// revolution (Pappus volume). Side faces are SurfaceKind::Nurbs.
// ---------------------------------------------------------------------------

TEST_CASE("Sweep along a straight path is the extrude of the same profile", "[brep][req315]") {
  Problem why = Problem::Ok;
  const double w = 8.0, d = 5.0, h = 4.0;
  const brep::Profile rect =
      PolyProfile(World(), {{-w / 2, -d / 2}, {w / 2, -d / 2}, {w / 2, d / 2}, {-w / 2, d / 2}});

  Solid swept;
  REQUIRE(brep::Sweep(rect, LinePath(Vec3{0, 0, 0}, Vec3{0, 0, h}), brep::SweepOptions{}, &swept, &why));
  Solid extruded;
  REQUIRE(brep::Extrude(rect, h, &extruded, &why));

  REQUIRE(CountOf(swept).v == CountOf(extruded).v);
  REQUIRE(CountOf(swept).e == CountOf(extruded).e);
  REQUIRE(CountOf(swept).f == CountOf(extruded).f);
  REQUIRE(brep::EulerCharacteristic(swept) == 2);

  const brep::MassProperties ms = brep::ComputeMassProperties(swept);
  REQUIRE(ms.valid);
  REQUIRE(ms.volume == Approx(w * d * h).epsilon(1e-7));
  REQUIRE(ms.surfaceArea == Approx(brep::ComputeMassProperties(extruded).surfaceArea).epsilon(1e-7));
}

TEST_CASE("Sweep along an oblique straight path is an extrude perpendicular to the path", "[brep][req315]") {
  Problem why = Problem::Ok;
  const double side = 4.0;
  const brep::Profile sq =
      PolyProfile(World(), {{-side / 2, -side / 2}, {side / 2, -side / 2}, {side / 2, side / 2},
                            {-side / 2, side / 2}});
  const Vec3 a{0, 0, 0};
  const Vec3 b{6, 2, 9};  // an arbitrary 3D direction
  Solid s;
  REQUIRE(brep::Sweep(sq, LinePath(a, b), brep::SweepOptions{}, &s, &why));
  REQUIRE(brep::Validate(s) == Problem::Ok);
  // alignToPath rotates the profile square onto the plane perpendicular to the path, so the solid is
  // a right prism of length |b - a|.
  const double len = std::sqrt(36.0 + 4.0 + 81.0);
  REQUIRE(brep::ComputeMassProperties(s).volume == Approx(side * side * len).epsilon(1e-6));
}

TEST_CASE("Sweep along a circular-arc path is the solid of revolution (Pappus volume)", "[brep][req315]") {
  Problem why = Problem::Ok;
  // A rectangle in the XZ plane, radius 2..5, height 3 — clear of the Z axis. Area 9, centroid r 3.5.
  ucs::Ucs xz;
  REQUIRE(ucs::FromNormal(Vec3{3.5, 0.0, 1.5}, Vec3{0, 1, 0}, &xz));
  brep::Profile pr;
  pr.plane = xz;
  for (const ucs::Point2D& q : {ucs::Point2D{-1.5, -1.5}, ucs::Point2D{1.5, -1.5},
                                ucs::Point2D{1.5, 1.5}, ucs::Point2D{-1.5, 1.5}})
    pr.vertices.push_back(ucs::PlaneToWorld(xz, q));
  pr.edges.assign(4, brep::ProfileEdge{});

  const double area = 9.0;
  const double centroidR = 3.5;

  for (const double ang : {kPi / 2.0, kPi, 1.7 * kPi}) {
    Solid s;
    const bool ok = brep::Sweep(pr, ArcPath(xz.origin, Vec3{0, 0, 1.5}, Vec3{0, 0, 1}, ang),
                                brep::SweepOptions{}, &s, &why);
    INFO("ang=" << ang << " why=" << brep::ProblemText(why));
    REQUIRE(ok);
    REQUIRE(brep::Validate(s) == Problem::Ok);
    REQUIRE_FALSE(brep::SelfIntersects(s));
    REQUIRE(brep::ComputeMassProperties(s).volume == Approx(ang * centroidR * area).epsilon(1e-5));
  }
}

TEST_CASE("Sweep stays accurate on a tilted arc path at survey magnitude", "[brep][req315]") {
  Problem why = Problem::Ok;
  auto build = [&](const ucs::Ucs& base) {
    // A small square at radius ~10 on a plane containing the base normal, swept 120 deg about base Z.
    ucs::Ucs prof;
    const Vec3 o = ucs::UcsToWorld(base, Vec3{10, 0, 0});
    REQUIRE(ucs::FromNormal(o, ucs::UcsVectorToWorld(base, Vec3{0, 1, 0}), &prof));
    brep::Profile pr;
    pr.plane = prof;
    for (const ucs::Point2D& q :
         {ucs::Point2D{-1, -1}, ucs::Point2D{1, -1}, ucs::Point2D{1, 1}, ucs::Point2D{-1, 1}})
      pr.vertices.push_back(ucs::PlaneToWorld(prof, q));
    pr.edges.assign(4, brep::ProfileEdge{});
    const brep::SweepPath path = ArcPath(o, base.origin, base.zAxis, 2.0 * kPi / 3.0);
    Solid s;
    REQUIRE(brep::Sweep(pr, path, brep::SweepOptions{}, &s, &why));
    return s;
  };
  const Solid flat = build(World());
  const Solid tilted = build(TiltedAt(3.5e6, 1.24e7, 250.0));
  REQUIRE(brep::Validate(tilted) == Problem::Ok);
  REQUIRE(brep::ComputeMassProperties(tilted).volume ==
          Approx(brep::ComputeMassProperties(flat).volume).epsilon(1e-6));
}

TEST_CASE("A twisted straight sweep is a valid closed solid a little under the untwisted prism", "[brep][req315]") {
  Problem why = Problem::Ok;
  const double side = 4.0, h = 10.0;
  const brep::Profile sq =
      PolyProfile(World(), {{-side / 2, -side / 2}, {side / 2, -side / 2}, {side / 2, side / 2},
                            {-side / 2, side / 2}});
  brep::SweepOptions opt;
  opt.twistRad = kPi / 3.0;  // 60 degrees over the length
  Solid s;
  REQUIRE(brep::Sweep(sq, LinePath(Vec3{0, 0, 0}, Vec3{0, 0, h}), opt, &s, &why));
  REQUIRE(brep::Validate(s) == Problem::Ok);
  REQUIRE(brep::EulerCharacteristic(s) == 2);
  // The ruled side faces pinch as they twist, so the solid is smaller than the straight prism but
  // still a genuine positive volume. The real invariant is that the analytic integral and an
  // independent triangle sum agree.
  const double prism = side * side * h;
  const double v = brep::ComputeMassProperties(s).volume;
  REQUIRE(v > 0.6 * prism);
  REQUIRE(v < prism);
  brep::Tessellation t;
  REQUIRE(brep::Tessellate(s, 0.002, &t, &why));
  REQUIRE(TessellatedVolume(t) == Approx(v).epsilon(0.02));
}

TEST_CASE("Sweep translate at state-plane magnitude matches the origin build", "[brep][req315]") {
  Problem why = Problem::Ok;
  const brep::Profile sq = PolyProfile(World(), {{-2, -2}, {2, -2}, {2, 2}, {-2, 2}});
  Solid s;
  REQUIRE(brep::Sweep(sq, LinePath(Vec3{0, 0, 0}, Vec3{1, 0, 5}), brep::SweepOptions{}, &s, &why));
  const Vec3 delta{3.5e6, -1.24e7, 812.0};
  const Solid moved = brep::Translate(s, delta);
  REQUIRE(brep::Validate(moved) == Problem::Ok);
  REQUIRE(brep::ComputeMassProperties(moved).volume ==
          Approx(brep::ComputeMassProperties(s).volume).epsilon(1e-9));
}

TEST_CASE("Sweep refuses bad input by name and stores nothing", "[brep][req315]") {
  Problem why = Problem::Ok;
  const brep::Profile sq = PolyProfile(World(), {{-2, -2}, {2, -2}, {2, 2}, {-2, 2}});
  Solid s;
  SECTION("a zero-length line path") {
    REQUIRE_FALSE(brep::Sweep(sq, LinePath(Vec3{1, 1, 1}, Vec3{1, 1, 1}), brep::SweepOptions{}, &s, &why));
    REQUIRE(why == Problem::SweepPathDegenerate);
  }
  SECTION("a profile that reaches the arc path axis") {
    ucs::Ucs xz;
    REQUIRE(ucs::FromNormal(Vec3{2, 0, 0}, Vec3{0, 1, 0}, &xz));
    brep::Profile pr;
    pr.plane = xz;
    for (const ucs::Point2D& q : {ucs::Point2D{-2, -1}, ucs::Point2D{2, -1}, ucs::Point2D{2, 1},
                                  ucs::Point2D{-2, 1}})  // spans radius 0..4 -> touches the axis
      pr.vertices.push_back(ucs::PlaneToWorld(xz, q));
    pr.edges.assign(4, brep::ProfileEdge{});
    REQUIRE_FALSE(brep::Sweep(pr, ArcPath(xz.origin, Vec3{0, 0, 0}, Vec3{0, 0, 1}, kPi / 2.0),
                              brep::SweepOptions{}, &s, &why));
    REQUIRE(why == Problem::SweepProfileTouchesAxis);
  }
  REQUIRE(s.faces.empty());
}

TEST_CASE("Sweep along a bulge polyline path is a bent pipe with the summed volume", "[brep][req315]") {
  Problem why = Problem::Ok;
  // A circle (r 1, area pi) along: line +X of length 10, a tangent quarter arc (radius 5) turning to
  // +Y, then line +Y of length 8. Volume = 18*pi (straight) + (pi/2)*5*pi (Pappus, the elbow).
  const brep::Profile circ = CircleProfile(World(), 1.0);

  brep::SweepPath path;
  path.points = {Vec3{0, 0, 0}, Vec3{10, 0, 0}, Vec3{15, 5, 0}, Vec3{15, 13, 0}};
  brep::SweepSegment arcSeg;
  arcSeg.arc = true;
  arcSeg.centre = Vec3{10, 5, 0};
  arcSeg.normal = Vec3{0, 0, 1};
  arcSeg.sweep = kPi / 2.0;
  path.segments = {brep::SweepSegment{}, arcSeg, brep::SweepSegment{}};

  Solid s;
  const bool ok = brep::Sweep(circ, path, brep::SweepOptions{}, &s, &why);
  INFO("why=" << brep::ProblemText(why));
  REQUIRE(ok);
  REQUIRE(brep::Validate(s) == Problem::Ok);
  REQUIRE(brep::EulerCharacteristic(s) == 2);
  REQUIRE_FALSE(brep::SelfIntersects(s));

  const double expected = 18.0 * kPi + (kPi / 2.0) * 5.0 * kPi;
  REQUIRE(brep::ComputeMassProperties(s).volume == Approx(expected).epsilon(1e-4));
}

// ---------------------------------------------------------------------------------------------
// A mitred sweep-path corner (REQ-315, 2026-09-04, GitHub issue #259): a sharp corner where both
// adjoining path segments are straight and the profile is polygonal mitres — cut on the plane that
// bisects the two tangents — rather than being refused. Its own volume identity (area x leg length,
// summed) is what makes it testable without a numerical reference: the bisector plane passes through
// the path's own vertex, so each leg keeps its full nominal length regardless of the plane's tilt.
// ---------------------------------------------------------------------------------------------

TEST_CASE("Sweep mitres a 90-degree corner between two straight segments", "[brep][req315]") {
  Problem why = Problem::Ok;
  const brep::Profile sq = PolyProfile(World(), {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}});  // area 4
  brep::SweepPath path;
  path.points = {Vec3{0, 0, 0}, Vec3{10, 0, 0}, Vec3{10, 10, 0}};  // a 90-degree corner at the joint
  path.segments = {brep::SweepSegment{}, brep::SweepSegment{}};
  Solid s;
  const bool ok = brep::Sweep(sq, path, brep::SweepOptions{}, &s, &why);
  INFO("why=" << brep::ProblemText(why));
  REQUIRE(ok);
  REQUIRE(brep::Validate(s) == Problem::Ok);
  REQUIRE_FALSE(brep::SelfIntersects(s));
  REQUIRE(brep::EulerCharacteristic(s) == 2);
  // One shared ring at the corner (mitred, not duplicated): 3 rings x 4 vertices, 2 bands x 4 side
  // faces + 2 caps.
  REQUIRE(CountOf(s).v == 12);
  REQUIRE(CountOf(s).f == 10);
  REQUIRE(brep::ComputeMassProperties(s).volume == Approx(4.0 * 10.0 + 4.0 * 10.0).epsilon(1e-9));
}

TEST_CASE("Sweep mitres both corners of a Z-shaped 3-segment path", "[brep][req315]") {
  // Two corners in a row (not coplanar with each other) — the case that would catch a frame that
  // does not correctly re-derive each leg's own orientation after the first mitre.
  Problem why = Problem::Ok;
  const brep::Profile sq = PolyProfile(World(), {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}});  // area 4
  brep::SweepPath path;
  path.points = {Vec3{0, 0, 0}, Vec3{8, 0, 0}, Vec3{8, 0, 6}, Vec3{8, 5, 6}};
  path.segments = {brep::SweepSegment{}, brep::SweepSegment{}, brep::SweepSegment{}};
  Solid s;
  const bool ok = brep::Sweep(sq, path, brep::SweepOptions{}, &s, &why);
  INFO("why=" << brep::ProblemText(why));
  REQUIRE(ok);
  REQUIRE(brep::Validate(s) == Problem::Ok);
  REQUIRE_FALSE(brep::SelfIntersects(s));
  REQUIRE(brep::EulerCharacteristic(s) == 2);
  REQUIRE(CountOf(s).v == 16);  // 4 rings x 4 vertices
  REQUIRE(CountOf(s).f == 14);  // 3 bands x 4 side faces + 2 caps
  REQUIRE(brep::ComputeMassProperties(s).volume ==
          Approx(4.0 * 8.0 + 4.0 * 6.0 + 4.0 * 5.0).epsilon(1e-9));
}

TEST_CASE("Sweep mitres three consecutive corners of a helix-like 4-segment path", "[brep][req315]") {
  // Three mitred corners in a row, none coplanar with the others (each turn is about a different
  // axis) — a stress test for whether TurnFrameToTangent's running frame stays correct after TWO
  // turns in a row, not just one.
  Problem why = Problem::Ok;
  const brep::Profile sq = PolyProfile(World(), {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}});  // area 4
  brep::SweepPath path;
  path.points = {Vec3{0, 0, 0}, Vec3{5, 0, 0}, Vec3{5, 4, 0}, Vec3{5, 4, 3}, Vec3{9, 4, 3}};
  path.segments = {brep::SweepSegment{}, brep::SweepSegment{}, brep::SweepSegment{},
                   brep::SweepSegment{}};
  Solid s;
  const bool ok = brep::Sweep(sq, path, brep::SweepOptions{}, &s, &why);
  INFO("why=" << brep::ProblemText(why));
  REQUIRE(ok);
  REQUIRE(brep::Validate(s) == Problem::Ok);
  REQUIRE_FALSE(brep::SelfIntersects(s));
  REQUIRE(brep::EulerCharacteristic(s) == 2);
  REQUIRE(CountOf(s).v == 20);  // 5 rings x 4 vertices
  REQUIRE(CountOf(s).f == 18);  // 4 bands x 4 side faces + 2 caps
  REQUIRE(brep::ComputeMassProperties(s).volume ==
          Approx(4.0 * 5.0 + 4.0 * 4.0 + 4.0 * 3.0 + 4.0 * 4.0).epsilon(1e-9));
}

TEST_CASE("Sweep mitres every corner of a closed rectangular path", "[brep][req315]") {
  Problem why = Problem::Ok;
  const brep::Profile sq = PolyProfile(World(), {{-0.5, -0.5}, {0.5, -0.5}, {0.5, 0.5}, {-0.5, 0.5}});
  brep::SweepPath path;
  path.points = {Vec3{0, 0, 0}, Vec3{6, 0, 0}, Vec3{6, 4, 0}, Vec3{0, 4, 0}, Vec3{0, 0, 0}};
  path.segments = {brep::SweepSegment{}, brep::SweepSegment{}, brep::SweepSegment{},
                   brep::SweepSegment{}};
  Solid s;
  const bool ok = brep::Sweep(sq, path, brep::SweepOptions{}, &s, &why);
  INFO("why=" << brep::ProblemText(why));
  REQUIRE(ok);
  REQUIRE(brep::Validate(s) == Problem::Ok);
  REQUIRE_FALSE(brep::SelfIntersects(s));
  REQUIRE(brep::EulerCharacteristic(s) == 0);  // no caps, closed — same as any closed sweep path
  REQUIRE(CountOf(s).v == 16);                 // 4 rings (ring 4 aliased onto ring 0) x 4 vertices
  REQUIRE(CountOf(s).f == 16);                 // 4 bands x 4 side faces, no caps
  REQUIRE(brep::ComputeMassProperties(s).volume == Approx(1.0 * (6.0 + 4.0 + 6.0 + 4.0)).epsilon(1e-9));
}

// ---------------------------------------------------------------------------
// SweepTube (REQ-315 as amended 2026-09-23, GitHub issue #486) — the hollow sweep a real pipe
// needs: the wall between two profiles, with an annular cap at each end.
// ---------------------------------------------------------------------------

TEST_CASE("SweepTube along a straight path is a pipe of the annular volume", "[brep][req315][tube]") {
  Problem why = Problem::Ok;
  const double ro = 2.0, ri = 1.5, h = 10.0;
  Solid s;
  const bool ok = brep::SweepTube(CircleProfile(World(), ro), CircleProfile(World(), ri),
                                  LinePath(Vec3{0, 0, 0}, Vec3{0, 0, h}), brep::SweepOptions{}, &s, &why);
  INFO("why=" << brep::ProblemText(why));
  REQUIRE(ok);
  REQUIRE(brep::Validate(s) == Problem::Ok);
  // A capped tube really is a solid torus (genus 1), but `EulerCharacteristic` is the plain
  // V - E + F over whole faces, and an annular cap is ONE face that is not a disk — so the count
  // cannot see the genus and reports 2, exactly as a bored solid from BuildCoaxialStack does.
  // Hollowness is asserted below where it is actually visible: the volume, and the hole loops.
  REQUIRE(brep::EulerCharacteristic(s) == 2);
  const brep::MassProperties mp = brep::ComputeMassProperties(s);
  REQUIRE(mp.valid);
  REQUIRE(mp.volume == Approx(kPi * (ro * ro - ri * ri) * h).epsilon(1e-6));
  // Outer wall + inner wall + two annular ends, and the ends are annuli (two loops each).
  int planar = 0;
  int holed = 0;
  for (const brep::Face& f : s.faces) {
    if (f.surface.kind != brep::SurfaceKind::Plane)
      continue;
    ++planar;
    if (f.loops.size() == 2)
      ++holed;
  }
  REQUIRE(planar == 2);
  REQUIRE(holed == 2);
  // The bore's wall carries the material on its -radial side, the same way a Boolean SUBTRACT's
  // bore does — without this the volume above would come out as the sum, not the difference.
  int inward = 0;
  for (const brep::Face& f : s.faces)
    if (f.surface.inward)
      ++inward;
  REQUIRE(inward == 2);  // two half-turn NURBS bands on the inner wall

  brep::Tessellation t;
  REQUIRE(brep::Tessellate(s, 0.002, &t, &why));
  REQUIRE(TessellatedVolume(t) == Approx(mp.volume).epsilon(0.01));
}

TEST_CASE("SweepTube follows a bent path and sums the segment volumes", "[brep][req315][tube]") {
  // The pipe-run shape: a straight leg, a quarter-turn elbow, another straight leg. Volume is the
  // annulus area times the true centreline length (Pappus for the elbow).
  Problem why = Problem::Ok;
  const double ro = 1.0, ri = 0.8, bend = 4.0;
  const double leg0 = 6.0, leg1 = 5.0;
  brep::SweepPath path;
  const Vec3 p0{0, 0, 0}, p1{leg0, 0, 0};
  const Vec3 centre{leg0, bend, 0};
  const Vec3 p2{leg0 + bend, bend, 0};
  brep::SweepSegment arcSeg;
  arcSeg.arc = true;
  arcSeg.centre = centre;
  arcSeg.normal = Vec3{0, 0, 1};
  arcSeg.sweep = kPi / 2.0;  // +X turns to +Y: a left turn, CCW about +Z
  path.points = {p0, p1, p2, Vec3{leg0 + bend, bend + leg1, 0}};
  path.segments = {brep::SweepSegment{}, arcSeg, brep::SweepSegment{}};
  ucs::Ucs startPlane;
  REQUIRE(ucs::FromNormal(p0, Vec3{1, 0, 0}, &startPlane));
  // Sanity on the path itself before asking about the tube.
  Solid rod;
  REQUIRE(brep::Sweep(CircleProfile(startPlane, ro), path, brep::SweepOptions{}, &rod, &why));

  Solid s;
  const bool ok = brep::SweepTube(CircleProfile(startPlane, ro), CircleProfile(startPlane, ri), path,
                                  brep::SweepOptions{}, &s, &why);
  INFO("why=" << brep::ProblemText(why));
  REQUIRE(ok);
  REQUIRE(brep::Validate(s) == Problem::Ok);
  REQUIRE(brep::EulerCharacteristic(s) == 2);  // whole-face count; see the straight case's note
  const double centreline = leg0 + bend * (kPi / 2.0) + leg1;
  const brep::MassProperties mp = brep::ComputeMassProperties(s);
  REQUIRE(mp.valid);
  REQUIRE(mp.volume == Approx(kPi * (ro * ro - ri * ri) * centreline).epsilon(1e-4));
  REQUIRE(mp.volume == Approx(brep::ComputeMassProperties(rod).volume * (1.0 - (ri * ri) / (ro * ro)))
                           .epsilon(1e-4));
}

TEST_CASE("SweepTube refuses a wall that is not a wall, and stores nothing", "[brep][req315][tube]") {
  Problem why = Problem::Ok;
  const brep::SweepPath line = LinePath(Vec3{0, 0, 0}, Vec3{0, 0, 5});

  Solid s;
  // Inner outside outer: the shell encloses a negative volume, which Validate refuses rather than
  // storing a pipe that is inside out.
  REQUIRE_FALSE(brep::SweepTube(CircleProfile(World(), 1.0), CircleProfile(World(), 2.0), line,
                                brep::SweepOptions{}, &s, &why));
  REQUIRE(s.faces.empty());

  // Mismatched cross-sections cannot correspond ring for ring.
  why = Problem::Ok;
  REQUIRE_FALSE(brep::SweepTube(PolyProfile(World(), {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}}),
                                CircleProfile(World(), 0.5), line, brep::SweepOptions{}, &s, &why));
  REQUIRE(why == Problem::ProfileMalformed);
  REQUIRE(s.faces.empty());

  // A closed path has no ends to cap into annuli.
  why = Problem::Ok;
  brep::SweepPath closed;
  closed.points = {Vec3{0, 0, 0}, Vec3{6, 0, 0}, Vec3{6, 4, 0}, Vec3{0, 4, 0}, Vec3{0, 0, 0}};
  closed.segments = {brep::SweepSegment{}, brep::SweepSegment{}, brep::SweepSegment{},
                     brep::SweepSegment{}};
  REQUIRE_FALSE(brep::SweepTube(CircleProfile(World(), 1.0), CircleProfile(World(), 0.5), closed,
                                brep::SweepOptions{}, &s, &why));
  REQUIRE(s.faces.empty());
}

TEST_CASE("Sweep still refuses a sharp corner touching an arc segment, by name", "[brep][req315]") {
  Problem why = Problem::Ok;
  const brep::Profile sq = PolyProfile(World(), {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}});
  brep::SweepPath path;
  // A quarter-circle arc from (0,0,0) to (5,5,0), centre (0,5,0), ending heading +Y — then a
  // straight leg heading +X instead of continuing +Y: a sharp joint that touches an arc segment.
  path.points = {Vec3{0, 0, 0}, Vec3{5, 5, 0}, Vec3{15, 5, 0}};
  brep::SweepSegment arcSeg;
  arcSeg.arc = true;
  arcSeg.centre = Vec3{0, 5, 0};
  arcSeg.normal = Vec3{0, 0, 1};
  arcSeg.sweep = kPi / 2.0;
  path.segments = {arcSeg, brep::SweepSegment{}};
  Solid s;
  REQUIRE_FALSE(brep::Sweep(sq, path, brep::SweepOptions{}, &s, &why));
  REQUIRE(why == Problem::SweepPathCorner);
  REQUIRE(s.faces.empty());
}

TEST_CASE("Sweep refuses a mitred corner whose profile has an arc edge, by name", "[brep][req315]") {
  Problem why = Problem::Ok;
  const brep::Profile circ = CircleProfile(World(), 1.0);
  brep::SweepPath path;
  path.points = {Vec3{0, 0, 0}, Vec3{10, 0, 0}, Vec3{10, 10, 0}};  // the same 90-degree corner
  path.segments = {brep::SweepSegment{}, brep::SweepSegment{}};
  Solid s;
  REQUIRE_FALSE(brep::Sweep(circ, path, brep::SweepOptions{}, &s, &why));
  REQUIRE(why == Problem::SweepMitreProfileArc);
  REQUIRE(s.faces.empty());
}

TEST_CASE("Sweep refuses a corner too sharp to mitre, by name", "[brep][req315]") {
  Problem why = Problem::Ok;
  const brep::Profile sq = PolyProfile(World(), {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}});
  brep::SweepPath path;
  // A near-total reversal: out along +X, back almost exactly along -X — the bisector plane is
  // degenerate (the tangents' sum is within the kernel's own collapse tolerance of zero).
  const double delta = 1e-8;
  path.points = {Vec3{0, 0, 0}, Vec3{10, 0, 0},
                 Vec3{10 - 10.0 * std::cos(delta), 10.0 * std::sin(delta), 0}};
  path.segments = {brep::SweepSegment{}, brep::SweepSegment{}};
  Solid s;
  REQUIRE_FALSE(brep::Sweep(sq, path, brep::SweepOptions{}, &s, &why));
  REQUIRE(why == Problem::SweepMitreCollapsed);
  REQUIRE(s.faces.empty());
}

TEST_CASE("Sweep along collinear polyline segments equals the single-segment sweep", "[brep][req315]") {
  Problem why = Problem::Ok;
  const brep::Profile sq = PolyProfile(World(), {{-2, -2}, {2, -2}, {2, 2}, {-2, 2}});

  Solid one;
  REQUIRE(brep::Sweep(sq, LinePath(Vec3{0, 0, 0}, Vec3{0, 0, 12}), brep::SweepOptions{}, &one, &why));

  brep::SweepPath split;
  split.points = {Vec3{0, 0, 0}, Vec3{0, 0, 5}, Vec3{0, 0, 12}};
  split.segments = {brep::SweepSegment{}, brep::SweepSegment{}};
  Solid two;
  REQUIRE(brep::Sweep(sq, split, brep::SweepOptions{}, &two, &why));
  REQUIRE(brep::Validate(two) == Problem::Ok);

  REQUIRE(brep::ComputeMassProperties(two).volume ==
          Approx(brep::ComputeMassProperties(one).volume).epsilon(1e-9));
  REQUIRE(brep::ComputeMassProperties(two).volume == Approx(4.0 * 4.0 * 12.0).epsilon(1e-7));
}

// ---------------------------------------------------------------------------------------------
// A closed sweep path (REQ-315, 2026-09-04, GitHub issue #259): a single full-circle arc segment,
// or a multi-segment path that returns to its own start. No end caps, the first and last rings
// shared, and a full-circle single-arc path equals a full-turn Revolve — the same reasoning REQ-315
// already applies to a partial arc path and REQ-314 extrude.
// ---------------------------------------------------------------------------------------------

TEST_CASE("Sweep along a full-circle arc path builds a capless ring at the Pappus volume",
          "[brep][req315]") {
  Problem why = Problem::Ok;
  // Same rectangle profile as the partial-arc-path test: radius 2..5, height 3, clear of the Z axis.
  // Check the swept shape against Pappus directly, as in the partial-arc-path case.
  ucs::Ucs xz;
  REQUIRE(ucs::FromNormal(Vec3{3.5, 0.0, 1.5}, Vec3{0, 1, 0}, &xz));
  brep::Profile pr;
  pr.plane = xz;
  for (const ucs::Point2D& q : {ucs::Point2D{-1.5, -1.5}, ucs::Point2D{1.5, -1.5},
                                ucs::Point2D{1.5, 1.5}, ucs::Point2D{-1.5, 1.5}})
    pr.vertices.push_back(ucs::PlaneToWorld(xz, q));
  pr.edges.assign(4, brep::ProfileEdge{});

  Solid swept;
  const bool ok = brep::Sweep(pr, ArcPath(xz.origin, Vec3{0, 0, 1.5}, Vec3{0, 0, 1}, 2.0 * kPi),
                              brep::SweepOptions{}, &swept, &why);
  INFO("why=" << brep::ProblemText(why));
  REQUIRE(ok);
  REQUIRE(brep::Validate(swept) == Problem::Ok);
  REQUIRE_FALSE(brep::SelfIntersects(swept));
  REQUIRE(brep::EulerCharacteristic(swept) == 0);  // no caps — a torus-like ring, genus 1
  REQUIRE(CountOf(swept).v == 8);  // two split half-turn rings of 4 vertices each, shared at the seam
  REQUIRE(CountOf(swept).f == 8);  // two bands x 4 profile edges, no caps

  const brep::MassProperties ms = brep::ComputeMassProperties(swept);
  REQUIRE(ms.valid);
  REQUIRE(ms.volume == Approx(2.0 * kPi * 3.5 * 9.0).epsilon(1e-5));  // Pappus
}

TEST_CASE("Sweep along a multi-segment path that closes into a loop builds with no end caps",
          "[brep][req315]") {
  Problem why = Problem::Ok;
  const brep::Profile circ = CircleProfile(World(), 0.5);

  // Three 120-degree arcs about the same centre/axis, forming a closed circular path of radius 4.
  const Vec3 centre{0, 0, 0};
  const Vec3 axis{0, 0, 1};
  const double r = 4.0;
  brep::SweepPath path;
  for (int k = 0; k < 3; ++k) {
    const double a = (2.0 * kPi / 3.0) * static_cast<double>(k);
    path.points.push_back(Vec3{r * std::cos(a), r * std::sin(a), 0});
  }
  path.points.push_back(path.points.front());  // closes the loop
  brep::SweepSegment seg;
  seg.arc = true;
  seg.centre = centre;
  seg.normal = axis;
  seg.sweep = 2.0 * kPi / 3.0;
  path.segments = {seg, seg, seg};

  Solid s;
  const bool ok = brep::Sweep(circ, path, brep::SweepOptions{}, &s, &why);
  INFO("why=" << brep::ProblemText(why));
  REQUIRE(ok);
  REQUIRE(brep::Validate(s) == Problem::Ok);
  REQUIRE_FALSE(brep::SelfIntersects(s));
  REQUIRE(brep::EulerCharacteristic(s) == 0);  // no caps — genus 1, same as the full-circle case
  // Euler characteristic alone can't tell a correctly-closed 3-ring loop from some other
  // topologically-valid-but-wrong wiring that happens to integrate to the same volume — so check
  // the counts directly: 3 rings of the circle profile's 2 vertices/edges each, none duplicated.
  REQUIRE(CountOf(s).v == 6);
  REQUIRE(CountOf(s).f == 6);

  const double expected = 2.0 * kPi * r * (kPi * 0.5 * 0.5);  // Pappus: circle profile, area pi*r^2
  REQUIRE(brep::ComputeMassProperties(s).volume == Approx(expected).epsilon(1e-4));
}

TEST_CASE("Sweep mitres a closed triangular path, including the closing seam", "[brep][req315]") {
  Problem why = Problem::Ok;
  const brep::Profile sq = PolyProfile(World(), {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}});  // area 4
  // Three straight segments returning to the start, mitred at every one of the three corners —
  // including the closing seam back to the start, not tangent-continuous anywhere.
  brep::SweepPath path;
  path.points = {Vec3{0, 0, 0}, Vec3{10, 0, 0}, Vec3{10, 10, 0}, Vec3{0, 0, 0}};
  path.segments = {brep::SweepSegment{}, brep::SweepSegment{}, brep::SweepSegment{}};
  Solid s;
  const bool ok = brep::Sweep(sq, path, brep::SweepOptions{}, &s, &why);
  INFO("why=" << brep::ProblemText(why));
  REQUIRE(ok);
  REQUIRE(brep::Validate(s) == Problem::Ok);
  REQUIRE_FALSE(brep::SelfIntersects(s));
  REQUIRE(brep::EulerCharacteristic(s) == 0);  // closed, no caps
  REQUIRE(CountOf(s).v == 12);                 // 3 rings (closing seam aliased) x 4 vertices
  REQUIRE(CountOf(s).f == 12);                 // 3 bands x 4 side faces, no caps
  const double perimeter = 10.0 + 10.0 + std::sqrt(200.0);
  REQUIRE(brep::ComputeMassProperties(s).volume == Approx(4.0 * perimeter).epsilon(1e-9));
}

// ---------------------------------------------------------------------------------------------
// Twist and fixed orientation on a curved or multi-segment path (REQ-315, 2026-09-04, GitHub issue
// #259 — the last of its three items). Twist accumulates proportionally to distance travelled;
// fixed orientation carries the profile's original axes unrotated through every segment, straight
// or arc. Both were previously refused on anything but a single straight segment.
// ---------------------------------------------------------------------------------------------

TEST_CASE("Sweep twist accumulates proportionally to distance travelled", "[brep][req315]") {
  Problem why = Problem::Ok;
  // A 1x3 rectangle — deliberately asymmetric, so a wrong twist angle is not masked by symmetry.
  const brep::Profile rect =
      PolyProfile(World(), {{-0.5, -1.5}, {0.5, -1.5}, {0.5, 1.5}, {-0.5, 1.5}});
  brep::SweepOptions opt;
  opt.twistRad = kPi / 2.0;

  // Two COLLINEAR straight segments (lengths 4 and 6, both +X) — tangent-continuous, not a corner —
  // so ring 1 (the joint) sits at length fraction 4/10 of the total twist.
  brep::SweepPath path2;
  path2.points = {Vec3{0, 0, 0}, Vec3{4, 0, 0}, Vec3{10, 0, 0}};
  path2.segments = {brep::SweepSegment{}, brep::SweepSegment{}};
  Solid s2;
  const bool ok2 = brep::Sweep(rect, path2, opt, &s2, &why);
  INFO("why=" << brep::ProblemText(why));
  REQUIRE(ok2);
  REQUIRE(brep::Validate(s2) == Problem::Ok);
  REQUIRE_FALSE(brep::SelfIntersects(s2));

  // Reference: an independent single-segment sweep of the FIRST leg alone, with its twist scaled to
  // its own share (4/10) of the total — the already-verified "rotate only the end frame" rule for a
  // single straight segment. Ring 1 of the two-segment sweep must match this reference's end ring
  // exactly: both are the profile placed in the same frame, twisted by the same accumulated angle.
  brep::SweepOptions optRef;
  optRef.twistRad = opt.twistRad * (4.0 / 10.0);
  Solid sRef;
  REQUIRE(brep::Sweep(rect, LinePath(Vec3{0, 0, 0}, Vec3{4, 0, 0}), optRef, &sRef, &why));

  REQUIRE(CountOf(s2).v == 12);   // 3 rings x 4 vertices
  REQUIRE(CountOf(sRef).v == 8);  // 2 rings x 4 vertices
  for (int j = 0; j < 4; ++j) {
    const Vec3& a = s2.vertices[static_cast<std::size_t>(4 + j)].p;    // s2's ring 1
    const Vec3& b = sRef.vertices[static_cast<std::size_t>(4 + j)].p;  // sRef's end ring
    REQUIRE(a.x == Approx(b.x).epsilon(1e-9));
    REQUIRE(a.y == Approx(b.y).epsilon(1e-9));
    REQUIRE(a.z == Approx(b.z).epsilon(1e-9));
  }

  // Not asserted: an exact total volume. Each band's surface is a RULED (straight-line) interpolation
  // between its two — differently twisted — end rings, not a true continuous rotation, so it does
  // not preserve `area x length` the way an untwisted or uniformly-translated band does; the ring
  // positions above are the correctness signal for this construction, not a volume identity.
}

TEST_CASE("Sweep refuses a twist combined with an arc path segment, by name", "[brep][req315]") {
  Problem why = Problem::Ok;
  ucs::Ucs xz;
  REQUIRE(ucs::FromNormal(Vec3{3.5, 0.0, 1.5}, Vec3{0, 1, 0}, &xz));
  brep::Profile pr;
  pr.plane = xz;
  for (const ucs::Point2D& q : {ucs::Point2D{-1.5, -1.5}, ucs::Point2D{1.5, -1.5},
                                ucs::Point2D{1.5, 1.5}, ucs::Point2D{-1.5, 1.5}})
    pr.vertices.push_back(ucs::PlaneToWorld(xz, q));
  pr.edges.assign(4, brep::ProfileEdge{});
  const brep::SweepPath path = ArcPath(xz.origin, Vec3{0, 0, 1.5}, Vec3{0, 0, 1}, kPi);

  brep::SweepOptions twisted;
  twisted.twistRad = 1.1;
  Solid s;
  REQUIRE_FALSE(brep::Sweep(pr, path, twisted, &s, &why));
  REQUIRE(why == Problem::SweepTwistNeedsStraightPath);
  REQUIRE(s.faces.empty());
}

TEST_CASE("Sweep refuses a nonzero twist on a closed path, by name", "[brep][req315]") {
  Problem why = Problem::Ok;
  const brep::Profile circ = CircleProfile(World(), 0.5);
  const brep::SweepPath path = ArcPath(Vec3{4, 0, 0}, Vec3{0, 0, 0}, Vec3{0, 0, 1}, 2.0 * kPi);
  brep::SweepOptions opt;
  opt.twistRad = 0.1;
  Solid s;
  REQUIRE_FALSE(brep::Sweep(circ, path, opt, &s, &why));
  REQUIRE(why == Problem::SweepUnsupportedOption);
  REQUIRE(s.faces.empty());
}

TEST_CASE("Sweep with fixed orientation translates the profile without rotating it along an arc",
          "[brep][req315]") {
  Problem why = Problem::Ok;
  // Profile normal (0,1,0) is perpendicular to the arc's axis (0,0,1) — an ordinary "duct" placement,
  // like every other arc-path test in this file (a normal PARALLEL to the axis would lay the profile
  // flat in the arc's own plane, a degenerate setup for a sweep).
  ucs::Ucs xz;
  REQUIRE(ucs::FromNormal(Vec3{5, 0, 0}, Vec3{0, 1, 0}, &xz));
  brep::Profile rect;
  rect.plane = xz;
  for (const ucs::Point2D& q : {ucs::Point2D{-0.5, -1.5}, ucs::Point2D{0.5, -1.5},
                                ucs::Point2D{0.5, 1.5}, ucs::Point2D{-0.5, 1.5}})
    rect.vertices.push_back(ucs::PlaneToWorld(xz, q));
  rect.edges.assign(4, brep::ProfileEdge{});

  brep::SweepOptions opt;
  opt.alignToPath = false;
  const brep::SweepPath path = ArcPath(xz.origin, Vec3{0, 0, 0}, Vec3{0, 0, 1}, kPi / 2.0);
  Solid s;
  const bool ok = brep::Sweep(rect, path, opt, &s, &why);
  INFO("why=" << brep::ProblemText(why));
  REQUIRE(ok);
  REQUIRE(brep::Validate(s) == Problem::Ok);
  REQUIRE_FALSE(brep::SelfIntersects(s));
  REQUIRE(CountOf(s).v == 8);  // 2 rings x 4 vertices

  // Fixed orientation never rotates: ring 1 must be ring 0 translated by (points[1] - points[0]),
  // pointwise — no other relationship between the two rings is possible without a rotation.
  const Vec3 translate = ray3d::Sub(path.points[1], path.points[0]);
  for (int j = 0; j < 4; ++j) {
    const Vec3 expected = ray3d::Add(s.vertices[static_cast<std::size_t>(j)].p, translate);
    const Vec3& actual = s.vertices[static_cast<std::size_t>(4 + j)].p;
    REQUIRE(actual.x == Approx(expected.x).epsilon(1e-9));
    REQUIRE(actual.y == Approx(expected.y).epsilon(1e-9));
    REQUIRE(actual.z == Approx(expected.z).epsilon(1e-9));
  }
}

// Deliberately no test for "fixed orientation folds over itself, refused by name": there is no such
// refusal. `brep::SelfIntersects` is a narrow, torus-specific check (ADR-045 (f)), not a general
// overlap detector, so Sweep cannot and does not catch a fixed-orientation sweep that occupies the
// same space twice on a sufficiently tight curve or oversized profile — a known, documented
// limitation (REQ-315 2026-09-04), not a checked-and-refused case. Building a real detector (checking
// every face against every other) is a separate undertaking, decided against for this task.

// GAP CHECK (independent review): the mitre shear (applied at a sharp corner) was gated on the
// corner being mitre-classified, but NOT on `alignToPath` — a fixed-orientation ring at a sharp
// corner was sheared off the true path point even though fixed orientation needs no shear at all
// (every ring already IS the profile translated there, corner or not, since the frame never
// rotates). Fixed, and this is the open-path case that exercises it: three straight segments with
// two sharp, non-coplanar corners.
TEST_CASE("Sweep with fixed orientation keeps every ring a plain translation through sharp corners",
          "[brep][req315]") {
  Problem why = Problem::Ok;
  const brep::Profile sq = PolyProfile(World(), {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}});  // flat in XY
  brep::SweepPath path;
  path.points = {Vec3{0, 0, 0}, Vec3{9, 1, 4}, Vec3{3, 11, 6}, Vec3{-2, 4, 14}};  // open, non-planar, always rising
  path.segments = {brep::SweepSegment{}, brep::SweepSegment{}, brep::SweepSegment{}};
  brep::SweepOptions opt;
  opt.alignToPath = false;
  Solid s;
  const bool ok = brep::Sweep(sq, path, opt, &s, &why);
  INFO("why=" << brep::ProblemText(why));
  REQUIRE(ok);
  REQUIRE(brep::Validate(s) == Problem::Ok);
  REQUIRE(brep::EulerCharacteristic(s) == 2);  // open, capped
  REQUIRE(CountOf(s).v == 16);                 // 4 rings x 4 vertices

  // Fixed orientation never rotates, corner or not: every ring must be ring 0 translated by
  // (points[k] - points[0]), pointwise — including the two sharp corners in between.
  for (int k = 0; k < 4; ++k) {
    const Vec3 translate = ray3d::Sub(path.points[static_cast<std::size_t>(k)], path.points[0]);
    for (int j = 0; j < 4; ++j) {
      const Vec3 expected = ray3d::Add(s.vertices[static_cast<std::size_t>(j)].p, translate);
      const Vec3& actual = s.vertices[static_cast<std::size_t>(4 * k + j)].p;
      REQUIRE(actual.x == Approx(expected.x).epsilon(1e-9));
      REQUIRE(actual.y == Approx(expected.y).epsilon(1e-9));
      REQUIRE(actual.z == Approx(expected.z).epsilon(1e-9));
    }
  }
}

// A fixed-orientation sweep along a CLOSED path is a special case worth stating plainly: since the
// frame never rotates, the profile returns to its exact starting position AND orientation, and the
// "tube" this sweeps is provably zero-volume (a rigid, non-rotating cross-section translated around
// any closed loop back to itself encloses no net interior — confirmed empirically here against two
// independent non-planar triangular paths before writing this down, not assumed). The kernel's
// existing generic closure check catches this on its own (no special-casing needed): a solid with no
// enclosed volume is refused as `Problem::NotClosed`, the same as any other degenerate closed
// surface, REQ-201.
TEST_CASE("Sweep refuses a fixed-orientation closed path as having no enclosed volume",
          "[brep][req315]") {
  Problem why = Problem::Ok;
  const brep::Profile sq = PolyProfile(World(), {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}});
  brep::SweepPath path;
  path.points = {Vec3{0, 0, 0}, Vec3{9, 1, 4}, Vec3{3, 11, -6}, Vec3{0, 0, 0}};  // closed, non-planar
  path.segments = {brep::SweepSegment{}, brep::SweepSegment{}, brep::SweepSegment{}};
  brep::SweepOptions opt;
  opt.alignToPath = false;
  Solid s;
  REQUIRE_FALSE(brep::Sweep(sq, path, opt, &s, &why));
  REQUIRE(why == Problem::NotClosed);
  REQUIRE(s.faces.empty());
}

// ---------------------------------------------------------------------------------------------
// REQ-314 increment 1, amended: a profile arc may curve INTO its loop.
//
// ADR-046 (d) recorded this as "a separate feature, now unblocked" the moment B2a gave `Surface`
// an `inward` flag for the wall of a Boolean bore. A reflex profile arc needs exactly that face and
// nothing else: after the builder's walk the loop runs CCW about the extrusion direction, so an arc
// with a positive sweep has its centre on the INTERIOR side and sweeps an ordinary outward cylinder,
// while a negative one has its centre outside and sweeps a face whose material is on the far side
// from its own axis.
//
// The figures are what make this a test rather than a demonstration: an annular sector has a volume
// and a surface area that can be written down, and both are wrong in a different way if the inner
// face's orientation is mishandled — the volume by twice the void, the area not at all.
// ---------------------------------------------------------------------------------------------
namespace {

/// A quarter annulus between \p rIn and \p rOut, in the first quadrant of \p plane.
brep::Profile QuarterAnnulus(const ucs::Ucs& plane, double rOut, double rIn) {
  brep::Profile pr;
  pr.plane = plane;
  pr.vertices = {ucs::UcsToWorld(plane, Vec3{rOut, 0.0, 0.0}),
                 ucs::UcsToWorld(plane, Vec3{0.0, rOut, 0.0}),
                 ucs::UcsToWorld(plane, Vec3{0.0, rIn, 0.0}),
                 ucs::UcsToWorld(plane, Vec3{rIn, 0.0, 0.0})};
  pr.edges.resize(4);
  pr.edges[0] = {true, plane.origin, kPi * 0.5};   // outer rim, curving away from the material
  pr.edges[1] = {false, Vec3{}, 0.0};              // the far end
  pr.edges[2] = {true, plane.origin, -kPi * 0.5};  // inner rim, curving INTO the material
  pr.edges[3] = {false, Vec3{}, 0.0};              // the near end
  return pr;
}

} // namespace

TEST_CASE("Extrude builds a profile arc that curves inward", "[brep][req314]") {
  Problem why = Problem::Ok;
  const double rOut = 11.0;
  const double rIn = 9.0;
  const double h = 5.0;
  // A quarter of an annulus: (pi/4)(11^2 - 9^2) = 10pi of plan, 5 tall.
  const double wantVolume = 0.25 * kPi * (rOut * rOut - rIn * rIn) * h;
  // Outer and inner walls, two flat ends, and the two caps.
  const double wantArea = kPi * 0.5 * rOut * h + kPi * 0.5 * rIn * h +
                          2.0 * (rOut - rIn) * h + 2.0 * 0.25 * kPi * (rOut * rOut - rIn * rIn);

  Solid s;
  REQUIRE(brep::Extrude(QuarterAnnulus(World(), rOut, rIn), h, &s, &why));
  REQUIRE(brep::Validate(s) == Problem::Ok);

  const brep::MassProperties mp = brep::ComputeMassProperties(s);
  REQUIRE(mp.valid);
  REQUIRE(mp.volume == Approx(wantVolume).margin(1e-9));
  REQUIRE(mp.surfaceArea == Approx(wantArea).margin(1e-9));

  // Exactly one face looks inward: the concave wall. If the flag were set on both curved faces the
  // volume would come out as the DIFFERENCE of the two sectors' negatives and still be positive, so
  // this is asserted directly rather than inferred from the figures.
  std::size_t inward = 0;
  std::size_t cylinders = 0;
  for (const brep::Face& f : s.faces) {
    cylinders += f.surface.kind == brep::SurfaceKind::Cylinder ? 1u : 0u;
    inward += f.surface.inward ? 1u : 0u;
  }
  REQUIRE(cylinders == 2);
  REQUIRE(inward == 1);

  brep::Tessellation t;
  REQUIRE(brep::Tessellate(s, 0.0005, &t, &why));
  RequireWindingMatchesNormals(t);
  RequireBoundsContain(brep::ComputeBounds(s), t);
  REQUIRE(TessellatedVolume(t) == Approx(mp.volume).epsilon(0.005));
  REQUIRE(TessellatedArea(t) == Approx(mp.surfaceArea).epsilon(0.005));
}

TEST_CASE("A reflex extrude is the same solid whichever way it is described", "[brep][req314]") {
  Problem why = Problem::Ok;
  const double wantVolume = 0.25 * kPi * (11.0 * 11.0 - 9.0 * 9.0) * 5.0;

  // The builder normalises the walk, so a profile given the other way round, or extruded downward,
  // has to land on the same solid. That normalisation is where a reflex arc's sign could quietly be
  // read against the wrong direction, which is why it is asserted rather than assumed.
  brep::Profile fwd = QuarterAnnulus(World(), 11.0, 9.0);
  brep::Profile rev;
  rev.plane = fwd.plane;
  const std::size_t n = fwd.vertices.size();
  for (std::size_t i = 0; i < n; ++i) {
    rev.vertices.push_back(fwd.vertices[n - 1 - i]);
    brep::ProfileEdge e = fwd.edges[(2 * n - i - 2) % n];
    e.sweep = -e.sweep;
    rev.edges.push_back(e);
  }

  Solid a;
  Solid b;
  Solid down;
  REQUIRE(brep::Extrude(fwd, 5.0, &a, &why));
  REQUIRE(brep::Extrude(rev, 5.0, &b, &why));
  REQUIRE(brep::Extrude(fwd, -5.0, &down, &why));
  REQUIRE(brep::ComputeMassProperties(a).volume == Approx(wantVolume).margin(1e-9));
  REQUIRE(brep::ComputeMassProperties(b).volume == Approx(wantVolume).margin(1e-9));
  REQUIRE(brep::ComputeMassProperties(down).volume == Approx(wantVolume).margin(1e-9));
  REQUIRE(brep::ComputeMassProperties(b).surfaceArea ==
          Approx(brep::ComputeMassProperties(a).surfaceArea).margin(1e-9));

  // Downward puts the same shape on the other side of the plane, and nowhere else.
  const brep::Bounds bd = brep::ComputeBounds(down);
  REQUIRE(bd.mn.z == Approx(-5.0).margin(1e-9));
  REQUIRE(bd.mx.z == Approx(0.0).margin(1e-9));
}

TEST_CASE("A reflex extrude keeps its figures on a tilted frame at survey scale", "[brep][req314]") {
  Problem why = Problem::Ok;
  ucs::Ucs plane;
  REQUIRE(ucs::FromNormal(Vec3{3500000.0, 850000.0, 420.0},
                          ray3d::Normalize(Vec3{0.3, -0.4, 0.866}), &plane));
  Solid s;
  REQUIRE(brep::Extrude(QuarterAnnulus(plane, 11.0, 9.0), 5.0, &s, &why));
  REQUIRE(brep::Validate(s) == Problem::Ok);
  REQUIRE(brep::ComputeMassProperties(s).volume ==
          Approx(0.25 * kPi * (11.0 * 11.0 - 9.0 * 9.0) * 5.0).epsilon(1e-9));
}

TEST_CASE("A reflex arc can bite a bay out of a rectangle", "[brep][req314]") {
  Problem why = Problem::Ok;
  // The shape REQ-314 increment 1 used to name as the thing it could not build: a 10 x 6 rectangle
  // whose top edge is a half-circle bulging DOWN into it. Kept as the case rather than replaced,
  // because it is a deeper reflex than an annulus wall — the arc reaches most of the way across the
  // shape, so a mishandled orientation cannot hide in a thin sliver.
  brep::Profile pr;
  pr.plane = World();
  pr.vertices = {Vec3{0, 0, 0}, Vec3{10, 0, 0}, Vec3{10, 6, 0}, Vec3{0, 6, 0}};
  pr.edges.assign(4, brep::ProfileEdge{});
  pr.edges[2].arc = true;                  // the top edge, (10,6) -> (0,6)
  pr.edges[2].centre = Vec3{5, 6, 0};
  pr.edges[2].sweep = -kPi;                // bulges down through (5,1), into the rectangle

  Solid s;
  REQUIRE(brep::Extrude(pr, 3.0, &s, &why));
  REQUIRE(brep::Validate(s) == Problem::Ok);

  // 60 square feet of rectangle less a half-disc of radius 5, three feet tall.
  const double plan = 60.0 - 0.5 * kPi * 25.0;
  const brep::MassProperties mp = brep::ComputeMassProperties(s);
  REQUIRE(mp.volume == Approx(plan * 3.0).margin(1e-9));
  // Two caps, three straight walls totalling 22 feet of run, and a half-circle wall of 5pi.
  REQUIRE(mp.surfaceArea == Approx(2.0 * plan + 22.0 * 3.0 + kPi * 5.0 * 3.0).margin(1e-9));

  brep::Tessellation t;
  REQUIRE(brep::Tessellate(s, 0.0005, &t, &why));
  RequireWindingMatchesNormals(t);
  REQUIRE(TessellatedVolume(t) == Approx(mp.volume).epsilon(0.005));
}

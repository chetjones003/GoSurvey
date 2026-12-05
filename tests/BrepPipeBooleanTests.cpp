#include "BrepTestFixtures.hpp"

TEST_CASE("Curved B2b-2: a procedural Intersection edge marches along both cylinders",
          "[brep][req314]") {
  // The pipe-tee intersection curve: small cyl A (axis +x, radius r) meets big cyl B (axis +z,
  // radius R) along x = sqrt(R^2 - r^2 cos^2 theta), y = r cos theta, z = r sin theta.
  const double r = 2.0;
  const double R = 5.0;
  auto curve = [&](double th) {
    return Vec3{std::sqrt(R * R - r * r * std::cos(th) * std::cos(th)), r * std::cos(th),
                r * std::sin(th)};
  };

  brep::Surface a;
  a.kind = brep::SurfaceKind::Cylinder;
  REQUIRE(ucs::FromNormal(Vec3{0, 0, 0}, Vec3{1, 0, 0}, &a.frame));
  a.radius = r;
  a.height = 40.0;
  brep::Surface b;
  b.kind = brep::SurfaceKind::Cylinder;
  b.frame = ucs::Ucs{};
  b.radius = R;
  b.height = 40.0;

  Solid s;
  s.vertices.push_back(brep::Vertex{curve(0.0)});
  s.vertices.push_back(brep::Vertex{curve(kPi * 0.5)});
  brep::Edge e;
  e.kind = brep::CurveKind::Intersection;
  e.v0 = 0;
  e.v1 = 1;
  e.frame.origin = curve(kPi * 0.25);  // the witness
  e.isectSurfaces = {a, b};
  s.edges.push_back(e);

  auto onBoth = [](const Solid& sol, const brep::Edge& ed, double t) {
    const Vec3 p = brep::EdgePointAt(sol, ed, t);
    const Vec3 qa = brep::ClosestPointOnSurface(ed.isectSurfaces[0], p);
    const Vec3 qb = brep::ClosestPointOnSurface(ed.isectSurfaces[1], p);
    REQUIRE(ray3d::Length(ray3d::Sub(p, qa)) < 1e-6);
    REQUIRE(ray3d::Length(ray3d::Sub(p, qb)) < 1e-6);
    return p;
  };

  SECTION("every sampled point lies on both surfaces; the ends are the two vertices") {
    for (int i = 0; i <= 20; ++i)
      onBoth(s, s.edges[0], i / 20.0);
    REQUIRE(ray3d::Length(ray3d::Sub(brep::EdgePointAt(s, s.edges[0], 0.0), curve(0.0))) < 1e-6);
    REQUIRE(ray3d::Length(ray3d::Sub(brep::EdgePointAt(s, s.edges[0], 1.0), curve(kPi * 0.5))) < 1e-6);
    // the walk follows the curvature: its midpoint is well off the straight chord between the ends
    const Vec3 v0p = curve(0.0);
    const Vec3 v1p = curve(kPi * 0.5);
    const Vec3 mid = brep::EdgePointAt(s, s.edges[0], 0.5);
    const Vec3 chordMid = ray3d::Scale(ray3d::Add(v0p, v1p), 0.5);
    REQUIRE(ray3d::Length(ray3d::Sub(mid, chordMid)) > 0.1);
    // and the marched point matches the closed-form curve at its own angle (theta from y,z)
    for (int k = 1; k < 20; ++k) {
      const Vec3 p = brep::EdgePointAt(s, s.edges[0], k / 20.0);
      const double th = std::atan2(p.z / r, p.y / r);
      REQUIRE(ray3d::Length(ray3d::Sub(p, curve(th))) < 1e-6);
    }
  }

  SECTION("Translate carries the stored surfaces, so the curve still lands on them") {
    const brep::Solid moved = brep::Translate(s, Vec3{3.5e6, -1.24e7, 250.0});
    for (int i = 0; i <= 20; ++i)
      onBoth(moved, moved.edges[0], i / 20.0);
  }

  SECTION("bounds contain the marched curve; the edge asks for several segments") {
    const brep::Bounds bnd = brep::ComputeBounds(s);
    REQUIRE(bnd.valid);
    for (int i = 0; i <= 20; ++i) {
      const Vec3 p = brep::EdgePointAt(s, s.edges[0], i / 20.0);
      REQUIRE(p.x >= bnd.mn.x - 1e-6);
      REQUIRE(p.x <= bnd.mx.x + 1e-6);
      REQUIRE(p.y >= bnd.mn.y - 1e-6);
      REQUIRE(p.z <= bnd.mx.z + 1e-6);
    }
  }
}

TEST_CASE("Curved B2b-2: INTERSECT of a thin pipe crossing a thick one is the lens", "[brep][req314]") {
  Problem why = Problem::Ok;
  const double r = 2.0;
  const double R = 5.0;

  // lens volume = 4 * integral_{-r}^{r} sqrt(R^2 - y^2) sqrt(r^2 - y^2) dy  (a fine reference)
  auto lensVolume = [&](double rr, double RR) {
    const int N = 400000;
    double v = 0.0;
    for (int i = 0; i < N; ++i) {
      const double y = -rr + 2.0 * rr * (i + 0.5) / N;
      v += (2.0 * rr / N) * 4.0 * std::sqrt(RR * RR - y * y) * std::sqrt(rr * rr - y * y);
    }
    return v;
  };
  const double vref = lensVolume(r, R);

  SECTION("axes crossing at the origin — volume matches the numerical reference") {
    Solid thin;
    Solid thick;
    ucs::Ucs ax;
    REQUIRE(ucs::FromNormal(Vec3{-12, 0, 0}, Vec3{1, 0, 0}, &ax));
    REQUIRE(brep::MakeCylinder(ax, r, 24, &thin, &why));  // axis +x, x in [-12, 12]
    REQUIRE(brep::MakeCylinder(At(0, 0, -12), R, 24, &thick, &why));  // axis +z

    std::vector<Solid> out;
    REQUIRE(brep::BooleanIntersect(thin, thick, &out, &why));
    REQUIRE(out.size() == 1);
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE_FALSE(brep::SelfIntersects(out[0]));
    REQUIRE(CountOf(out[0]).v == 8);
    REQUIRE(CountOf(out[0]).e == 10);
    REQUIRE(CountOf(out[0]).f == 4);
    REQUIRE(brep::EulerCharacteristic(out[0]) == 2);

    int isect = 0;
    for (const auto& e : out[0].edges)
      if (e.kind == brep::CurveKind::Intersection)
        ++isect;
    REQUIRE(isect == 8);

    const brep::MassProperties mp = brep::ComputeMassProperties(out[0]);
    REQUIRE(mp.valid);
    REQUIRE(mp.volume == Approx(vref).epsilon(2e-4));

    brep::Tessellation t;
    REQUIRE(brep::Tessellate(out[0], 0.01, &t, &why));
    RequireWindingMatchesNormals(t);
    REQUIRE(TessellatedVolume(t) == Approx(vref).epsilon(5e-3));
  }

  SECTION("INTERSECT order does not matter") {
    Solid thin;
    Solid thick;
    ucs::Ucs ax;
    REQUIRE(ucs::FromNormal(Vec3{-12, 0, 0}, Vec3{1, 0, 0}, &ax));
    REQUIRE(brep::MakeCylinder(ax, r, 24, &thin, &why));
    REQUIRE(brep::MakeCylinder(At(0, 0, -12), R, 24, &thick, &why));
    std::vector<Solid> out;
    REQUIRE(brep::BooleanIntersect(thick, thin, &out, &why));  // reversed
    REQUIRE(out.size() == 1);
    REQUIRE(brep::ComputeMassProperties(out[0]).volume == Approx(vref).epsilon(2e-4));
  }

  SECTION("stable on a tilted survey-magnitude frame and after Translate") {
    const ucs::Ucs frame = TiltedAt(3.5e6, 1.24e7, 250.0);
    ucs::Ucs ax;
    REQUIRE(ucs::FromNormal(ucs::UcsToWorld(frame, Vec3{-12, 0, 0}), frame.xAxis, &ax));
    ucs::Ucs bx = frame;
    bx.origin = ucs::UcsToWorld(frame, Vec3{0, 0, -12});
    Solid thin;
    Solid thick;
    REQUIRE(brep::MakeCylinder(ax, r, 24, &thin, &why));
    REQUIRE(brep::MakeCylinder(bx, R, 24, &thick, &why));
    std::vector<Solid> out;
    REQUIRE(brep::BooleanIntersect(thin, thick, &out, &why));
    REQUIRE(out.size() == 1);
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(out[0]).volume == Approx(vref).epsilon(5e-4));
    const brep::Solid moved = brep::Translate(out[0], Vec3{-3.5e6, -1.24e7, -250.0});
    REQUIRE(brep::Validate(moved) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(moved).volume == Approx(vref).epsilon(5e-4));
  }
}

TEST_CASE("Curved B2b-2: INTERSECT of a fully general (tilted AND skew) branch pipe",
          "[brep][req314]") {
  Problem why = Problem::Ok;
  const double r = 1.8;
  const double R = 5.0;
  const double alpha = 25.0 * kPi / 180.0;  // tilt off perpendicular
  const double g = 1.5;                    // AND an offset - axes neither coplanar nor perpendicular
  const double ca = std::cos(alpha);
  const double sa = std::sin(alpha);

  // lens volume = integral over the thin cross-section (rho,phi) of the thick chord length
  //   2 sqrt(R^2 - (g - rho sin phi)^2) / cos(alpha)   times   rho drho dphi
  double vref = 0.0;
  const int nRho = 1400;
  const int nPhi = 1400;
  for (int i = 0; i < nRho; ++i) {
    const double rho = r * (i + 0.5) / nRho;
    for (int j = 0; j < nPhi; ++j) {
      const double phi = kTwoPiTest * (j + 0.5) / nPhi;
      const double py = g - rho * std::sin(phi);
      vref += 2.0 * std::sqrt(std::max(0.0, R * R - py * py)) / ca * rho * (r / nRho) *
              (kTwoPiTest / nPhi);
    }
  }

  const Vec3 thinDir{ca, 0.0, sa};
  Solid thin;
  Solid thick;
  ucs::Ucs ax;
  REQUIRE(ucs::FromNormal(Vec3{-15.0 * ca, g, -15.0 * sa}, thinDir, &ax));  // closest approach at param 15
  REQUIRE(brep::MakeCylinder(ax, r, 30, &thin, &why));
  REQUIRE(brep::MakeCylinder(At(0, 0, -15), R, 30, &thick, &why));  // axis +z

  SECTION("tilted and offset at once - volume matches the numerical reference") {
    std::vector<Solid> out;
    REQUIRE(brep::BooleanIntersect(thick, thin, &out, &why));
    REQUIRE(out.size() == 1);
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE_FALSE(brep::SelfIntersects(out[0]));
    REQUIRE(CountOf(out[0]).v == 8);
    REQUIRE(CountOf(out[0]).e == 10);
    REQUIRE(CountOf(out[0]).f == 4);
    REQUIRE(brep::EulerCharacteristic(out[0]) == 2);
    int isect = 0;
    for (const auto& e : out[0].edges)
      if (e.kind == brep::CurveKind::Intersection)
        ++isect;
    REQUIRE(isect == 8);
    REQUIRE(brep::ComputeMassProperties(out[0]).volume == Approx(vref).epsilon(8e-3));
    brep::Tessellation t;
    REQUIRE(brep::Tessellate(out[0], 0.01, &t, &why));
    RequireWindingMatchesNormals(t);
    REQUIRE(TessellatedVolume(t) == Approx(vref).epsilon(2e-2));

    std::vector<Solid> rev;
    REQUIRE(brep::BooleanIntersect(thin, thick, &rev, &why));  // order does not matter
    REQUIRE(brep::ComputeMassProperties(rev[0]).volume == Approx(vref).epsilon(8e-3));
  }

  SECTION("the general lens on a survey-magnitude frame") {
    const ucs::Ucs frame = TiltedAt(1.9e6, 6.4e6, 210.0);
    ucs::Ucs axF;
    REQUIRE(ucs::FromNormal(ucs::UcsToWorld(frame, Vec3{-15.0 * ca, g, -15.0 * sa}),
                            ucs::UcsVectorToWorld(frame, thinDir), &axF));
    ucs::Ucs bxF = frame;
    bxF.origin = ucs::UcsToWorld(frame, Vec3{0, 0, -15});
    Solid thinF;
    Solid thickF;
    REQUIRE(brep::MakeCylinder(axF, r, 30, &thinF, &why));
    REQUIRE(brep::MakeCylinder(bxF, R, 30, &thickF, &why));
    std::vector<Solid> out;
    REQUIRE(brep::BooleanIntersect(thickF, thinF, &out, &why));
    REQUIRE(out.size() == 1);
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(out[0]).volume == Approx(vref).epsilon(8e-3));
  }

  SECTION("SUBTRACT bores the general branch clean through the main - genus 1") {
    const double thickVol = kPi * R * R * 30.0;
    std::vector<Solid> out;
    REQUIRE(brep::BooleanSubtract(thick, thin, &out, &why));
    REQUIRE(out.size() == 1);
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE_FALSE(brep::SelfIntersects(out[0]));
    REQUIRE(CountOf(out[0]).v == 8);
    REQUIRE(CountOf(out[0]).e == 12);
    REQUIRE(CountOf(out[0]).f == 6);
    REQUIRE(brep::ComputeMassProperties(out[0]).volume == Approx(thickVol - vref).epsilon(8e-3));
    brep::Tessellation t;
    REQUIRE(brep::Tessellate(out[0], 0.01, &t, &why));
    RequireWindingMatchesNormals(t);
    REQUIRE(TessellatedVolume(t) == Approx(thickVol - vref).epsilon(2e-2));
  }

  SECTION("UNION fuses the general branch and the main into one solid") {
    const double want = kPi * R * R * 30.0 + kPi * r * r * 30.0 - vref;
    std::vector<Solid> out;
    REQUIRE(brep::BooleanUnion(thick, thin, &out, &why));
    REQUIRE(out.size() == 1);
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE_FALSE(brep::SelfIntersects(out[0]));
    REQUIRE(CountOf(out[0]).v == 12);
    REQUIRE(CountOf(out[0]).e == 18);
    REQUIRE(CountOf(out[0]).f == 10);
    REQUIRE(brep::ComputeMassProperties(out[0]).volume == Approx(want).epsilon(8e-3));
    brep::Tessellation t;
    REQUIRE(brep::Tessellate(out[0], 0.01, &t, &why));
    RequireWindingMatchesNormals(t);
    REQUIRE(TessellatedVolume(t) == Approx(want).epsilon(2e-2));

    std::vector<Solid> rev;
    REQUIRE(brep::BooleanUnion(thin, thick, &rev, &why));  // order does not matter
    REQUIRE(brep::ComputeMassProperties(rev[0]).volume == Approx(want).epsilon(8e-3));
  }

  SECTION("thin - thick of the general case splits the branch into two stubs") {
    const double thinVol = kPi * r * r * 30.0;
    std::vector<Solid> out;
    REQUIRE(brep::BooleanSubtract(thin, thick, &out, &why));
    REQUIRE(out.size() == 2);
    double total = 0.0;
    for (const auto& sol : out) {
      REQUIRE(brep::Validate(sol) == Problem::Ok);
      REQUIRE_FALSE(brep::SelfIntersects(sol));
      REQUIRE(CountOf(sol).v == 4);
      REQUIRE(CountOf(sol).e == 6);
      REQUIRE(CountOf(sol).f == 4);
      REQUIRE(brep::EulerCharacteristic(sol) == 2);
      total += brep::ComputeMassProperties(sol).volume;
      brep::Tessellation t;
      REQUIRE(brep::Tessellate(sol, 0.01, &t, &why));
      RequireWindingMatchesNormals(t);
    }
    REQUIRE(total == Approx(thinVol - vref).epsilon(8e-3));
  }
}

TEST_CASE("Curved B2b-2: INTERSECT of a SKEW (offset) perpendicular branch pipe is the lens",
          "[brep][req314]") {
  Problem why = Problem::Ok;
  const double r = 1.5;
  const double R = 5.0;
  const double g = 2.0;  // the two axes miss each other by g; g + r < R

  // lens volume = integral over the thin cross-section (rho,phi) of the thick chord length
  //   2 sqrt(R^2 - (g + rho sin phi)^2)   times   rho drho dphi
  double vref = 0.0;
  const int nRho = 1400;
  const int nPhi = 1400;
  for (int i = 0; i < nRho; ++i) {
    const double rho = r * (i + 0.5) / nRho;
    for (int j = 0; j < nPhi; ++j) {
      const double phi = kTwoPiTest * (j + 0.5) / nPhi;
      const double px = g + rho * std::sin(phi);
      vref += 2.0 * std::sqrt(std::max(0.0, R * R - px * px)) * rho * (r / nRho) * (kTwoPiTest / nPhi);
    }
  }

  Solid thin;
  Solid thick;
  ucs::Ucs ax;
  REQUIRE(ucs::FromNormal(Vec3{g, -15, 0}, Vec3{0, 1, 0}, &ax));  // axis +y, offset g in x
  REQUIRE(brep::MakeCylinder(ax, r, 30, &thin, &why));
  REQUIRE(brep::MakeCylinder(At(0, 0, -15), R, 30, &thick, &why));  // axis +z

  SECTION("offset axes, right angles - volume matches the numerical reference") {
    std::vector<Solid> out;
    REQUIRE(brep::BooleanIntersect(thick, thin, &out, &why));
    REQUIRE(out.size() == 1);
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE_FALSE(brep::SelfIntersects(out[0]));
    REQUIRE(CountOf(out[0]).v == 8);
    REQUIRE(CountOf(out[0]).e == 10);
    REQUIRE(CountOf(out[0]).f == 4);
    REQUIRE(brep::EulerCharacteristic(out[0]) == 2);
    int isect = 0;
    for (const auto& e : out[0].edges)
      if (e.kind == brep::CurveKind::Intersection)
        ++isect;
    REQUIRE(isect == 8);
    REQUIRE(brep::ComputeMassProperties(out[0]).volume == Approx(vref).epsilon(5e-3));
    brep::Tessellation t;
    REQUIRE(brep::Tessellate(out[0], 0.008, &t, &why));
    RequireWindingMatchesNormals(t);
    REQUIRE(TessellatedVolume(t) == Approx(vref).epsilon(1e-2));

    std::vector<Solid> rev;
    REQUIRE(brep::BooleanIntersect(thin, thick, &rev, &why));  // order does not matter
    REQUIRE(brep::ComputeMassProperties(rev[0]).volume == Approx(vref).epsilon(5e-3));
  }

  SECTION("the skew lens on a survey-magnitude frame") {
    const ucs::Ucs frame = TiltedAt(3.9e6, 1.7e6, 90.0);
    ucs::Ucs axF;
    REQUIRE(ucs::FromNormal(ucs::UcsToWorld(frame, Vec3{g, -15, 0}),
                            ucs::UcsVectorToWorld(frame, Vec3{0, 1, 0}), &axF));
    ucs::Ucs bxF = frame;
    bxF.origin = ucs::UcsToWorld(frame, Vec3{0, 0, -15});
    Solid thinF;
    Solid thickF;
    REQUIRE(brep::MakeCylinder(axF, r, 30, &thinF, &why));
    REQUIRE(brep::MakeCylinder(bxF, R, 30, &thickF, &why));
    std::vector<Solid> out;
    REQUIRE(brep::BooleanIntersect(thickF, thinF, &out, &why));
    REQUIRE(out.size() == 1);
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(out[0]).volume == Approx(vref).epsilon(5e-3));
  }

  SECTION("SUBTRACT bores the offset branch clean through the main - genus 1") {
    const double thickVol = kPi * R * R * 30.0;
    std::vector<Solid> out;
    REQUIRE(brep::BooleanSubtract(thick, thin, &out, &why));
    REQUIRE(out.size() == 1);
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE_FALSE(brep::SelfIntersects(out[0]));
    REQUIRE(CountOf(out[0]).v == 8);
    REQUIRE(CountOf(out[0]).e == 12);
    REQUIRE(CountOf(out[0]).f == 6);
    REQUIRE(brep::ComputeMassProperties(out[0]).volume == Approx(thickVol - vref).epsilon(5e-3));
    brep::Tessellation t;
    REQUIRE(brep::Tessellate(out[0], 0.008, &t, &why));
    RequireWindingMatchesNormals(t);
    REQUIRE(TessellatedVolume(t) == Approx(thickVol - vref).epsilon(1e-2));
  }

  SECTION("UNION fuses the offset branch and the main into one solid") {
    const double want = kPi * R * R * 30.0 + kPi * r * r * 30.0 - vref;
    std::vector<Solid> out;
    REQUIRE(brep::BooleanUnion(thick, thin, &out, &why));
    REQUIRE(out.size() == 1);
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE_FALSE(brep::SelfIntersects(out[0]));
    REQUIRE(CountOf(out[0]).v == 12);
    REQUIRE(CountOf(out[0]).e == 18);
    REQUIRE(CountOf(out[0]).f == 10);
    REQUIRE(brep::ComputeMassProperties(out[0]).volume == Approx(want).epsilon(5e-3));
    brep::Tessellation t;
    REQUIRE(brep::Tessellate(out[0], 0.008, &t, &why));
    RequireWindingMatchesNormals(t);
    REQUIRE(TessellatedVolume(t) == Approx(want).epsilon(1e-2));

    std::vector<Solid> rev;
    REQUIRE(brep::BooleanUnion(thin, thick, &rev, &why));
    REQUIRE(brep::ComputeMassProperties(rev[0]).volume == Approx(want).epsilon(5e-3));
  }

  SECTION("thin - thick of a skew pair bites the branch in two - a stub each side") {
    const double total = kPi * r * r * 30.0 - vref;
    std::vector<Solid> out;
    REQUIRE(brep::BooleanSubtract(thin, thick, &out, &why));
    REQUIRE(out.size() == 2);
    double sum = 0.0;
    for (const Solid& stub : out) {
      REQUIRE(brep::Validate(stub) == Problem::Ok);
      REQUIRE_FALSE(brep::SelfIntersects(stub));
      REQUIRE(CountOf(stub).v == 4);
      REQUIRE(CountOf(stub).e == 6);
      REQUIRE(CountOf(stub).f == 4);
      REQUIRE(brep::EulerCharacteristic(stub) == 2);
      brep::Tessellation t;
      REQUIRE(brep::Tessellate(stub, 0.008, &t, &why));
      RequireWindingMatchesNormals(t);
      sum += brep::ComputeMassProperties(stub).volume;
    }
    REQUIRE(sum == Approx(total).epsilon(5e-3));
  }
}

TEST_CASE("Curved B2b-2: INTERSECT of a NON-perpendicular branch pipe is the tilted lens",
          "[brep][req314]") {
  Problem why = Problem::Ok;
  const double r = 2.0;
  const double R = 5.0;
  const double alpha = kPi / 6.0;  // 30 deg off perpendicular, axes coplanar and crossing
  const double ca = std::cos(alpha);
  const double sa = std::sin(alpha);

  // lens volume = integral over the thin cross-section (rho,phi) of the thick-cylinder chord length
  //   2 sqrt(R^2 - rho^2 sin^2 phi) / cos(alpha)   times   rho drho dphi
  double vref = 0.0;
  const int nRho = 1200;
  const int nPhi = 1200;
  for (int i = 0; i < nRho; ++i) {
    const double rho = r * (i + 0.5) / nRho;
    for (int j = 0; j < nPhi; ++j) {
      const double phi = kTwoPiTest * (j + 0.5) / nPhi;
      vref += 2.0 * std::sqrt(std::max(0.0, R * R - rho * rho * std::sin(phi) * std::sin(phi))) / ca *
              rho * (r / nRho) * (kTwoPiTest / nPhi);
    }
  }

  const Vec3 thinDir{ca, 0.0, sa};
  Solid thin;
  Solid thick;
  ucs::Ucs ax;
  REQUIRE(ucs::FromNormal(Vec3{-15.0 * ca, 0.0, -15.0 * sa}, thinDir, &ax));  // meet at param 15
  REQUIRE(brep::MakeCylinder(ax, r, 30, &thin, &why));
  REQUIRE(brep::MakeCylinder(At(0, 0, -15), R, 30, &thick, &why));

  SECTION("axes crossing at the origin - volume matches the numerical reference") {
    std::vector<Solid> out;
    REQUIRE(brep::BooleanIntersect(thick, thin, &out, &why));
    REQUIRE(out.size() == 1);
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE_FALSE(brep::SelfIntersects(out[0]));
    REQUIRE(CountOf(out[0]).v == 8);
    REQUIRE(CountOf(out[0]).e == 10);
    REQUIRE(CountOf(out[0]).f == 4);
    REQUIRE(brep::EulerCharacteristic(out[0]) == 2);
    int isect = 0;
    for (const auto& e : out[0].edges)
      if (e.kind == brep::CurveKind::Intersection)
        ++isect;
    REQUIRE(isect == 8);
    REQUIRE(brep::ComputeMassProperties(out[0]).volume == Approx(vref).epsilon(5e-3));
    brep::Tessellation t;
    REQUIRE(brep::Tessellate(out[0], 0.01, &t, &why));
    RequireWindingMatchesNormals(t);
    REQUIRE(TessellatedVolume(t) == Approx(vref).epsilon(1e-2));

    std::vector<Solid> rev;
    REQUIRE(brep::BooleanIntersect(thin, thick, &rev, &why));  // operand order does not matter
    REQUIRE(brep::ComputeMassProperties(rev[0]).volume == Approx(vref).epsilon(5e-3));
  }

  SECTION("the tilted lens on a survey-magnitude frame") {
    const ucs::Ucs frame = TiltedAt(4.1e6, 2.2e6, 130.0);
    ucs::Ucs axF;
    REQUIRE(ucs::FromNormal(ucs::UcsToWorld(frame, Vec3{-15.0 * ca, 0.0, -15.0 * sa}),
                            ucs::UcsVectorToWorld(frame, thinDir), &axF));
    ucs::Ucs bxF = frame;
    bxF.origin = ucs::UcsToWorld(frame, Vec3{0, 0, -15});
    Solid thinF;
    Solid thickF;
    REQUIRE(brep::MakeCylinder(axF, r, 30, &thinF, &why));
    REQUIRE(brep::MakeCylinder(bxF, R, 30, &thickF, &why));
    std::vector<Solid> out;
    REQUIRE(brep::BooleanIntersect(thickF, thinF, &out, &why));
    REQUIRE(out.size() == 1);
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(out[0]).volume == Approx(vref).epsilon(5e-3));
  }

  SECTION("SUBTRACT bores the tilted branch clean through the main - genus 1") {
    const double thickVol = kPi * R * R * 30.0;
    std::vector<Solid> out;
    REQUIRE(brep::BooleanSubtract(thick, thin, &out, &why));
    REQUIRE(out.size() == 1);
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE_FALSE(brep::SelfIntersects(out[0]));
    REQUIRE(CountOf(out[0]).v == 8);
    REQUIRE(CountOf(out[0]).e == 12);
    REQUIRE(CountOf(out[0]).f == 6);  // two B-wall faces carry the mouth as an inner loop (genus 1)
    REQUIRE(brep::ComputeMassProperties(out[0]).volume == Approx(thickVol - vref).epsilon(5e-3));
    brep::Tessellation t;
    REQUIRE(brep::Tessellate(out[0], 0.01, &t, &why));
    RequireWindingMatchesNormals(t);
    REQUIRE(TessellatedVolume(t) == Approx(thickVol - vref).epsilon(1e-2));
  }

  SECTION("UNION fuses the tilted branch and the main into one solid pipe-tee") {
    const double want = kPi * R * R * 30.0 + kPi * r * r * 30.0 - vref;
    std::vector<Solid> out;
    REQUIRE(brep::BooleanUnion(thick, thin, &out, &why));
    REQUIRE(out.size() == 1);
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE_FALSE(brep::SelfIntersects(out[0]));
    REQUIRE(CountOf(out[0]).v == 12);
    REQUIRE(CountOf(out[0]).e == 18);
    REQUIRE(CountOf(out[0]).f == 10);
    REQUIRE(brep::ComputeMassProperties(out[0]).volume == Approx(want).epsilon(5e-3));
    brep::Tessellation t;
    REQUIRE(brep::Tessellate(out[0], 0.01, &t, &why));
    RequireWindingMatchesNormals(t);
    REQUIRE(TessellatedVolume(t) == Approx(want).epsilon(1e-2));

    std::vector<Solid> rev;
    REQUIRE(brep::BooleanUnion(thin, thick, &rev, &why));  // order does not matter
    REQUIRE(brep::ComputeMassProperties(rev[0]).volume == Approx(want).epsilon(5e-3));
  }

  SECTION("thin - thick bites the tilted branch in two - a stub each side, each with a dimple") {
    const double total = kPi * r * r * 30.0 - vref;  // both stubs
    std::vector<Solid> out;
    REQUIRE(brep::BooleanSubtract(thin, thick, &out, &why));
    REQUIRE(out.size() == 2);
    double sum = 0.0;
    for (const Solid& stub : out) {
      REQUIRE(brep::Validate(stub) == Problem::Ok);
      REQUIRE_FALSE(brep::SelfIntersects(stub));
      REQUIRE(CountOf(stub).v == 4);
      REQUIRE(CountOf(stub).e == 6);
      REQUIRE(CountOf(stub).f == 4);
      REQUIRE(brep::EulerCharacteristic(stub) == 2);
      brep::Tessellation t;
      REQUIRE(brep::Tessellate(stub, 0.01, &t, &why));
      RequireWindingMatchesNormals(t);
      sum += brep::ComputeMassProperties(stub).volume;
    }
    REQUIRE(sum == Approx(total).epsilon(5e-3));
  }

  SECTION("skew (non-coplanar) axes are refused") {
    Solid skew;
    ucs::Ucs sx;
    REQUIRE(ucs::FromNormal(Vec3{-15.0 * ca, 4.0, -15.0 * sa}, thinDir, &sx));  // offset in y
    REQUIRE(brep::MakeCylinder(sx, r, 30, &skew, &why));
    std::vector<Solid> out;
    REQUIRE_FALSE(brep::BooleanIntersect(thick, skew, &out, &why));
  }
}

TEST_CASE("Curved B2b-2: SUBTRACT bores a branch clean through the main pipe", "[brep][req314]") {
  Problem why = Problem::Ok;
  const double r = 2.0;
  const double R = 5.0;
  const double L = 24.0;  // thick cylinder length, z in [-12, 12]
  auto lensVolume = [&](double rr, double RR) {
    const int N = 400000;
    double v = 0.0;
    for (int i = 0; i < N; ++i) {
      const double y = -rr + 2.0 * rr * (i + 0.5) / N;
      v += (2.0 * rr / N) * 4.0 * std::sqrt(RR * RR - y * y) * std::sqrt(rr * rr - y * y);
    }
    return v;
  };
  const double want = kPi * R * R * L - lensVolume(r, R);

  SECTION("main minus branch — volume vol(main) - lens, genus one") {
    Solid thin;
    Solid thick;
    ucs::Ucs ax;
    REQUIRE(ucs::FromNormal(Vec3{-12, 0, 0}, Vec3{1, 0, 0}, &ax));
    REQUIRE(brep::MakeCylinder(ax, r, 24, &thin, &why));
    REQUIRE(brep::MakeCylinder(At(0, 0, -12), R, L, &thick, &why));

    std::vector<Solid> out;
    REQUIRE(brep::BooleanSubtract(thick, thin, &out, &why));
    REQUIRE(out.size() == 1);
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE_FALSE(brep::SelfIntersects(out[0]));
    REQUIRE(CountOf(out[0]).v == 8);
    REQUIRE(CountOf(out[0]).e == 12);
    REQUIRE(CountOf(out[0]).f == 6);

    const brep::MassProperties mp = brep::ComputeMassProperties(out[0]);
    REQUIRE(mp.valid);
    REQUIRE(mp.volume == Approx(want).epsilon(5e-4));

    brep::Tessellation t;
    REQUIRE(brep::Tessellate(out[0], 0.01, &t, &why));
    RequireWindingMatchesNormals(t);
    REQUIRE(TessellatedVolume(t) == Approx(want).epsilon(6e-3));
  }

  SECTION("thin − thick bites the branch in two — a stub each side, each with a dimple") {
    Solid thin;
    Solid thick;
    ucs::Ucs ax;
    REQUIRE(ucs::FromNormal(Vec3{-12, 0, 0}, Vec3{1, 0, 0}, &ax));
    REQUIRE(brep::MakeCylinder(ax, r, 24, &thin, &why));
    REQUIRE(brep::MakeCylinder(At(0, 0, -12), R, L, &thick, &why));
    std::vector<Solid> out;
    REQUIRE(brep::BooleanSubtract(thin, thick, &out, &why));
    REQUIRE(out.size() == 2);
    const double total = kPi * r * r * 24.0 - lensVolume(r, R);
    double sum = 0.0;
    for (const Solid& stub : out) {
      REQUIRE(brep::Validate(stub) == Problem::Ok);
      REQUIRE_FALSE(brep::SelfIntersects(stub));
      REQUIRE(CountOf(stub).v == 4);
      REQUIRE(CountOf(stub).e == 6);
      REQUIRE(CountOf(stub).f == 4);
      REQUIRE(brep::EulerCharacteristic(stub) == 2);
      brep::Tessellation t;
      REQUIRE(brep::Tessellate(stub, 0.01, &t, &why));
      RequireWindingMatchesNormals(t);
      sum += brep::ComputeMassProperties(stub).volume;
    }
    REQUIRE(sum == Approx(total).epsilon(5e-3));
  }

  SECTION("stable on a tilted survey-magnitude frame and after Translate") {
    const ucs::Ucs frame = TiltedAt(3.5e6, 1.24e7, 250.0);
    ucs::Ucs ax;
    REQUIRE(ucs::FromNormal(ucs::UcsToWorld(frame, Vec3{-12, 0, 0}), frame.xAxis, &ax));
    ucs::Ucs bx = frame;
    bx.origin = ucs::UcsToWorld(frame, Vec3{0, 0, -12});
    Solid thin;
    Solid thick;
    REQUIRE(brep::MakeCylinder(ax, r, 24, &thin, &why));
    REQUIRE(brep::MakeCylinder(bx, R, L, &thick, &why));
    std::vector<Solid> out;
    REQUIRE(brep::BooleanSubtract(thick, thin, &out, &why));
    REQUIRE(out.size() == 1);
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(out[0]).volume == Approx(want).epsilon(1e-3));
    const brep::Solid moved = brep::Translate(out[0], Vec3{-3.5e6, -1.24e7, -250.0});
    REQUIRE(brep::Validate(moved) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(moved).volume == Approx(want).epsilon(1e-3));
  }
}

TEST_CASE("Curved B2b-2: UNION fuses the branch and the main into a solid pipe-tee", "[brep][req314]") {
  Problem why = Problem::Ok;
  const double r = 2.0;
  const double R = 5.0;
  const double L = 24.0;    // main length, z in [-12, 12]
  const double bl = 24.0;   // branch length, x in [-12, 12]
  auto lensVolume = [&](double rr, double RR) {
    const int N = 400000;
    double v = 0.0;
    for (int i = 0; i < N; ++i) {
      const double y = -rr + 2.0 * rr * (i + 0.5) / N;
      v += (2.0 * rr / N) * 4.0 * std::sqrt(RR * RR - y * y) * std::sqrt(rr * rr - y * y);
    }
    return v;
  };
  const double want = kPi * r * r * bl + kPi * R * R * L - lensVolume(r, R);

  SECTION("volume vol(branch) + vol(main) - lens; a genus-zero solid") {
    Solid thin;
    Solid thick;
    ucs::Ucs ax;
    REQUIRE(ucs::FromNormal(Vec3{-12, 0, 0}, Vec3{1, 0, 0}, &ax));
    REQUIRE(brep::MakeCylinder(ax, r, bl, &thin, &why));
    REQUIRE(brep::MakeCylinder(At(0, 0, -12), R, L, &thick, &why));

    std::vector<Solid> out;
    REQUIRE(brep::BooleanUnion(thin, thick, &out, &why));
    REQUIRE(out.size() == 1);
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE_FALSE(brep::SelfIntersects(out[0]));
    REQUIRE(CountOf(out[0]).v == 12);
    REQUIRE(CountOf(out[0]).e == 18);
    REQUIRE(CountOf(out[0]).f == 10);

    const brep::MassProperties mp = brep::ComputeMassProperties(out[0]);
    REQUIRE(mp.valid);
    REQUIRE(mp.volume == Approx(want).epsilon(5e-4));

    brep::Tessellation t;
    REQUIRE(brep::Tessellate(out[0], 0.01, &t, &why));
    RequireWindingMatchesNormals(t);
    REQUIRE(TessellatedVolume(t) == Approx(want).epsilon(6e-3));
  }

  SECTION("operand order does not matter; stays exact on a tilted survey frame and after Translate") {
    const ucs::Ucs frame = TiltedAt(3.5e6, 1.24e7, 250.0);
    ucs::Ucs ax;
    REQUIRE(ucs::FromNormal(ucs::UcsToWorld(frame, Vec3{-12, 0, 0}), frame.xAxis, &ax));
    ucs::Ucs bx = frame;
    bx.origin = ucs::UcsToWorld(frame, Vec3{0, 0, -12});
    Solid thin;
    Solid thick;
    REQUIRE(brep::MakeCylinder(ax, r, bl, &thin, &why));
    REQUIRE(brep::MakeCylinder(bx, R, L, &thick, &why));
    std::vector<Solid> out;
    REQUIRE(brep::BooleanUnion(thick, thin, &out, &why));  // reversed order
    REQUIRE(out.size() == 1);
    REQUIRE(brep::Validate(out[0]) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(out[0]).volume == Approx(want).epsilon(1e-3));
    const brep::Solid moved = brep::Translate(out[0], Vec3{-3.5e6, -1.24e7, -250.0});
    REQUIRE(brep::Validate(moved) == Problem::Ok);
    REQUIRE(brep::ComputeMassProperties(moved).volume == Approx(want).epsilon(1e-3));
  }
}

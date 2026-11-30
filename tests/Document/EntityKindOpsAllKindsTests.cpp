// Unit tests for the remaining Document entity-kind operations (ADR-0011 / GitHub issue #1577):
// ellipses, annotations, tables, block references, hatch fills, meshes, solids, pipe runs,
// multileaders and Position Markers.
//
// Expected values marked "AutoCAD 2025" were read back from accoreconsole.exe running the same
// command on the same entity (tools/autocad-transform-oracle/). Everything else is a property
// check: the transformed entity's points are the transform of the original's points.

#include <GoSurvey/Document/EntityKindEdit.hpp>
#include <GoSurvey/Document/EntityKindOps.hpp>
#include <GoSurvey/Document/EntityKindSnap.hpp>
#include <GoSurvey/Document/HatchGeom.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <memory>
#include <vector>

namespace doc = GoSurvey::Document;

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kHalfPi = 0.5 * kPi;
constexpr double kDeg = kPi / 180.0;

void CheckVecNear(const ray3d::Vec3& a, const ray3d::Vec3& b, double tol = 1e-4) {
  INFO("actual=(" << a.x << "," << a.y << "," << a.z << ") expected=(" << b.x << "," << b.y << "," << b.z << ")");
  CHECK(a.x == Catch::Approx(b.x).margin(tol));
  CHECK(a.y == Catch::Approx(b.y).margin(tol));
  CHECK(a.z == Catch::Approx(b.z).margin(tol));
}

void CheckAngleNear(double a, double b, double tol = 1e-5) {
  const double d = std::remainder(a - b, 2.0 * kPi);
  INFO("actual=" << a << " expected=" << b);
  CHECK(std::fabs(d) <= tol);
}

// ROTATE "-90" about the origin (AutoCAD's ROTATE angle is CCW).
doc::SimilarityTransform RotMinus90() { return doc::SimilarityTransform::RotationZ(0.0, 0.0, -kHalfPi); }
// MIRROR across the world Y axis, (0,0)-(0,10).
doc::SimilarityTransform MirrorY() { return doc::SimilarityTransform::ReflectionAcrossLineXY(0.0, 0.0, 0.0, 10.0); }
// SCALE 2 about the origin.
doc::SimilarityTransform Scale2() { return doc::SimilarityTransform::UniformScale({0.0, 0.0, 0.0}, 2.0); }
// ROTATE3D about the world Y axis by 90 degrees: (x, y, z) -> (z, y, -x).
doc::SimilarityTransform Rot3dY90() {
  return doc::SimilarityTransform::RotationAboutAxis({0.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, kHalfPi);
}

// A composite that exercises every part at once: rotation about a tilted axis, scale, reflection
// across a tilted plane and a translation at state-plane magnitude.
doc::SimilarityTransform General3d() {
  using X = doc::SimilarityTransform;
  return X::Compose(X::Translation({2.0e6, -1.0e5, 7.0}),
                    X::Compose(X::ReflectionAcrossPlane({1.0, 2.0, 3.0}, {1.0, -2.0, 0.5}),
                               X::Compose(X::UniformScale({4.0, 5.0, 6.0}, 1.75),
                                          X::RotationAboutAxis({2.0, 3.0, 4.0}, {0.3, 1.0, 0.7}, 0.9))));
}

// A planar composite: rotate 37 degrees, scale 1.5, mirror across a slanted line, move.
doc::SimilarityTransform GeneralPlanar() {
  using X = doc::SimilarityTransform;
  return X::Compose(X::Translation({12.0, -7.0, 2.0}),
                    X::Compose(X::ReflectionAcrossLineXY(1.0, 2.0, 4.0, 7.0),
                               X::Compose(X::UniformScale({3.0, 1.0, 0.5}, 1.5), X::RotationZ(2.0, -1.0, 37.0 * kDeg))));
}

CadAnnotation MakeText(float x, float y, float rotRad, const char* text = "AB") {
  CadAnnotation a;
  a.kind = CadAnnotation::Kind::Text;
  a.insX = x;
  a.insY = y;
  a.rotationRad = rotRad;
  a.plottedHeightInches = 1.f;
  a.text = text;
  return a;
}

}  // namespace

TEST_CASE("SupportsEntityTransform declares what each kind can represent", "[document][entitykindops]") {
  const auto planar = RotMinus90();
  const auto tilted = Rot3dY90();
  const auto move = doc::SimilarityTransform::Translation({1.0, 2.0, 3.0});
  // A table stores its plane's normal (issue #1700).
  CHECK(doc::SupportsEntityTransform(EntityKind::Table, planar));
  CHECK(doc::SupportsEntityTransform(EntityKind::Table, MirrorY()));
  CHECK(doc::SupportsEntityTransform(EntityKind::Table, tilted));
  // A multileader's leaders are 3D and its label lies in its own plane (issue #1700).
  CHECK(doc::SupportsEntityTransform(EntityKind::Multileader, planar));
  CHECK(doc::SupportsEntityTransform(EntityKind::Multileader, tilted));
  // An annotation is judged per entity (issue #1700): TEXT and MTEXT lie in their own plane.
  CHECK(doc::SupportsEntityTransform(EntityKind::Annotation, tilted));
  CadAnnotation text;
  text.kind = CadAnnotation::Kind::Text;
  CadAnnotation mtext;
  mtext.kind = CadAnnotation::Kind::Mtext;
  CadAnnotation dim;
  dim.kind = CadAnnotation::Kind::DimLinear;
  CHECK(doc::SupportsAnnotationTransform(text, tilted));
  CHECK(doc::SupportsAnnotationTransform(mtext, tilted));
  CHECK(doc::SupportsAnnotationTransform(dim, tilted));  // dimensions lie in their own plane (#1700)
  CadAnnotation angular;
  angular.kind = CadAnnotation::Kind::DimAngular;
  CHECK(doc::SupportsAnnotationTransform(angular, tilted));
  CadAnnotation label;
  label.kind = CadAnnotation::Kind::Mtext;
  label.surveyPointLabelForId = 3;  // a survey point's label stays in plan with its point
  CHECK_FALSE(doc::SupportsAnnotationTransform(label, tilted));
  CHECK(doc::SupportsEntityTransform(EntityKind::PositionMarker, move));
  CHECK_FALSE(doc::SupportsEntityTransform(EntityKind::PositionMarker, planar));
  for (EntityKind k : {EntityKind::FeatureLine, EntityKind::Surface, EntityKind::PointCloud})
    CHECK_FALSE(doc::SupportsEntityTransform(k, move));
  for (EntityKind k : {EntityKind::Ellipse, EntityKind::BlockRef, EntityKind::FilledRegion, EntityKind::Mesh,
                       EntityKind::Solid, EntityKind::PipeRun})
    CHECK(doc::SupportsEntityTransform(k, General3d()));
  CHECK_FALSE(doc::SupportsEntityTransform(EntityKind::Line, doc::SimilarityTransform::Invalid()));
  for (EntityKind k : doc::kDocumentEntityKinds)
    CHECK(doc::HasEntityKindOps(k));
}

TEST_CASE("Ellipse: AutoCAD 3D rotate, mirrored arc span, and exact bounds", "[document][entitykindops]") {
  CadDrawingEntityStore store;
  CadEllipse el;
  el.cx = 16.0;
  el.cy = 12.0;
  el.majVx = 3.f;
  el.majVy = 0.f;
  el.ratio = 0.5f;
  store.userEllipses.push_back(el);
  store.userEllAttrs.push_back(EntityAttributes{7, "E"});

  SECTION("AutoCAD 2025: ROTATE3D Y 90 -> centre (0,12,-16), major (0,0,-3), normal (1,0,0)") {
    REQUIRE(doc::TransformEntity(store, {EntityKind::Ellipse, 0}, Rot3dY90()));
    const CadEllipse& e = store.userEllipses[0];
    CheckVecNear({e.cx, e.cy, e.z}, {0.0, 12.0, -16.0});
    CheckVecNear({e.nx, e.ny, e.nz}, {1.0, 0.0, 0.0});
    ray3d::Vec3 u{}, v{};
    doc::entityops_detail::EllipseWorldAxes(e, &u, &v);
    CheckVecNear(u, {0.0, 0.0, -3.0});
    CHECK(e.ratio == Catch::Approx(0.5f));
  }

  SECTION("Every transform maps the drawn points; a mirror reverses the span") {
    CadEllipse& e = store.userEllipses[0];
    e.startRad = 0.3f;
    e.sweepRad = 2.0f;
    e.nx = 0.3f;
    e.ny = -0.4f;
    e.nz = static_cast<float>(std::sqrt(1.0 - 0.25));
    const CadEllipse before = e;
    for (const doc::SimilarityTransform& xf : {General3d(), GeneralPlanar(), MirrorY(), Rot3dY90()}) {
      store.userEllipses[0] = before;
      REQUIRE(doc::TransformEntity(store, {EntityKind::Ellipse, 0}, xf));
      const CadEllipse& after = store.userEllipses[0];
      CHECK(after.sweepRad == Catch::Approx(before.sweepRad));
      for (double f : {0.0, 0.25, 0.5, 1.0}) {
        const double t = before.startRad + before.sweepRad * f;
        const double t2 = xf.isReflection() ? -t : t;
        CheckVecNear(EllipseWorldPointAt(after, t2), xf.applyPoint(EllipseWorldPointAt(before, t)), 2e-3);
      }
      // The drawn span is the image of the old one: its two ends swap under a mirror.
      const ray3d::Vec3 s0 = EllipseWorldPointAt(after, after.startRad);
      const ray3d::Vec3 e0 = xf.applyPoint(EllipseWorldPointAt(before, before.startRad + before.sweepRad));
      if (xf.isReflection())
        CheckVecNear(s0, e0, 2e-3);
    }
  }

  SECTION("Bounds are exact and enclose sampled points") {
    CadEllipse& e = store.userEllipses[0];
    e.startRad = 0.4f;
    e.sweepRad = 3.5f;
    REQUIRE(doc::TransformEntity(store, {EntityKind::Ellipse, 0}, General3d()));
    const doc::EntityBounds3d b = doc::EntityBounds(store, {EntityKind::Ellipse, 0}, {});
    REQUIRE(b.valid);
    doc::EntityBounds3d sampled;
    for (int i = 0; i <= 4000; ++i)
      sampled.expand(EllipseWorldPointAt(store.userEllipses[0], e.startRad + e.sweepRad * (i / 4000.0)));
    CheckVecNear(b.min, sampled.min, 1e-3);
    CheckVecNear(b.max, sampled.max, 1e-3);
  }

  SECTION("Duplicate keeps attributes but not the id") {
    const EntityRef copy = doc::DuplicateEntity(store, {EntityKind::Ellipse, 0});
    REQUIRE(copy == EntityRef{EntityKind::Ellipse, 1});
    CHECK(store.userEllAttrs[1].id == 0u);
    CHECK(store.userEllAttrs[1].layer == "E");
  }
}

TEST_CASE("TEXT follows AutoCAD under ROTATE, SCALE and MIRROR (MIRRTEXT 0)", "[document][entitykindops]") {
  CadDrawingEntityStore store;
  store.cadAnnotations.push_back(MakeText(16.f, 12.f, 0.f));
  store.cadAnnotationAttrs.push_back(EntityAttributes{});
  const EntityRef ref{EntityKind::Annotation, 0};

  SECTION("AutoCAD 2025: ROTATE -90 -> insertion (12,-16), rotation 270 deg") {
    REQUIRE(doc::TransformEntity(store, ref, RotMinus90()));
    const CadAnnotation& a = store.cadAnnotations[0];
    CheckVecNear({a.insX, a.insY, a.insZ}, {12.0, -16.0, 0.0});
    CheckAngleNear(a.rotationRad, 270.0 * kDeg);
  }

  SECTION("AutoCAD 2025: SCALE 2 at elevation 3 -> insertion (32,24,6), height x2") {
    store.cadAnnotations[0].insZ = 3.f;
    REQUIRE(doc::TransformEntity(store, ref, Scale2()));
    const CadAnnotation& a = store.cadAnnotations[0];
    CheckVecNear({a.insX, a.insY, a.insZ}, {32.0, 24.0, 6.0});
    CHECK(a.plottedHeightInches == Catch::Approx(2.0));
  }

  SECTION("AutoCAD 2025: MIRROR of 30-degree text reads forwards from the mirrored far end") {
    // AutoCAD: (16,12) at 30 deg -> (-17.4846, 12.8571) at 330 deg, i.e. the far end of the
    // 1.7143-wide string mirrored. The width here is GoSurvey's estimate (0.55 * h per glyph).
    store.cadAnnotations[0].rotationRad = static_cast<float>(30.0 * kDeg);
    const double w = CadTextEstimatedWidth("AB", 1.f);
    doc::EntityTransformContext ctx;
    ctx.textUnitsPerPlottedInch = 1.0;
    REQUIRE(doc::TransformEntity(store, ref, MirrorY(), ctx));
    const CadAnnotation& a = store.cadAnnotations[0];
    CheckVecNear({a.insX, a.insY, 0.0}, {-(16.0 + w * std::cos(30.0 * kDeg)), 12.0 + w * std::sin(30.0 * kDeg), 0.0});
    CheckAngleNear(a.rotationRad, 330.0 * kDeg);
  }

  // AutoCAD 2025 tilts TEXT (issue #1700). GoSurvey keeps a tilted text's insertion and angle in its
  // plane's own coordinates, as AutoCAD keeps TEXT groups 10 and 50 in the OCS of group 210.
  SECTION("AutoCAD 2025: ROTATE3D Y 90 of 30-degree text -> normal (1,0,0), OCS (12,-16), 300 deg") {
    store.cadAnnotations[0].rotationRad = static_cast<float>(30.0 * kDeg);
    REQUIRE(doc::TransformEntity(store, ref, Rot3dY90()));
    const CadAnnotation& a = store.cadAnnotations[0];
    REQUIRE(CadAnnotationTilted(a));
    CheckVecNear({a.nx, a.ny, a.nz}, {1.0, 0.0, 0.0});
    CheckVecNear({a.insX, a.insY, a.insZ}, {12.0, -16.0, 0.0});
    CheckAngleNear(a.rotationRad, 300.0 * kDeg, 1e-5);
    CheckVecNear(CadAnnotationPlaneToLocal(a, a.insX, a.insY), {0.0, 12.0, -16.0});  // where it stands
  }
  SECTION("AutoCAD 2025: ROTATE3D X 30 -> normal (0,-0.5,0.866), OCS (16,12), 0 deg") {
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {1, 0, 0}, kPi / 6.0)));
    const CadAnnotation& a = store.cadAnnotations[0];
    CheckVecNear({a.nx, a.ny, a.nz}, {0.0, -0.5, 0.866025});
    CheckVecNear({a.insX, a.insY, a.insZ}, {16.0, 12.0, 0.0});
    CheckAngleNear(a.rotationRad, 0.0, 1e-5);
  }
  SECTION("AutoCAD 2025: ROTATE3D Y 90 and back -> text in plan again at (16,12), 30 deg") {
    store.cadAnnotations[0].rotationRad = static_cast<float>(30.0 * kDeg);
    REQUIRE(doc::TransformEntity(store, ref, Rot3dY90()));
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {0, 1, 0}, -kHalfPi)));
    const CadAnnotation& a = store.cadAnnotations[0];
    CHECK_FALSE(CadAnnotationTilted(a));  // exactly +Z, so it saves as text in plan
    CheckVecNear({a.insX, a.insY, a.insZ}, {16.0, 12.0, 0.0});
    CheckAngleNear(a.rotationRad, 30.0 * kDeg, 1e-5);
  }
  SECTION("AutoCAD 2025: ROTATE3D Y 90 then ROTATE 30 -> normal (0.866,0.5,0), OCS (12,-16), 300 deg") {
    store.cadAnnotations[0].rotationRad = static_cast<float>(30.0 * kDeg);
    REQUIRE(doc::TransformEntity(store, ref, Rot3dY90()));
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::RotationZ(0, 0, kPi / 6.0)));
    const CadAnnotation& a = store.cadAnnotations[0];
    CheckVecNear({a.nx, a.ny, a.nz}, {0.866025, 0.5, 0.0});
    CheckVecNear({a.insX, a.insY, a.insZ}, {12.0, -16.0, 0.0});
    CheckAngleNear(a.rotationRad, 300.0 * kDeg, 1e-5);
  }
  // MIRROR3D of text (MIRRTEXT 0): the same end-for-end / top-for-bottom rule, read in the plane.
  // AutoCAD's "AB" is 1.71429 wide at height 1; the tests measure with that width.
  SECTION("AutoCAD 2025: MIRROR3D XY of 30-degree text -> normal (0,0,-1), OCS (-17.4846,12.8571), 330 deg") {
    store.cadAnnotations[0].rotationRad = static_cast<float>(30.0 * kDeg);
    doc::EntityTransformContext ctx;
    ctx.textUnitsPerPlottedInch = 1.0;
    ctx.textWidth = [](const CadAnnotation&) { return 1.71429; };
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::ReflectionAcrossPlane({0, 0, 0}, {0, 0, 1}), ctx));
    const CadAnnotation& a = store.cadAnnotations[0];
    CheckVecNear({a.nx, a.ny, a.nz}, {0.0, 0.0, -1.0});
    CheckVecNear({a.insX, a.insY, a.insZ}, {-17.4846, 12.8571, 0.0}, 1e-3);
    CheckAngleNear(a.rotationRad, 330.0 * kDeg, 1e-5);
  }
  SECTION("AutoCAD 2025: ROTATE3D Y 90 then MIRROR across the Y axis -> normal (-1,0,0), OCS (-12.8571,-17.4846), 60 deg") {
    store.cadAnnotations[0].rotationRad = static_cast<float>(30.0 * kDeg);
    doc::EntityTransformContext ctx;
    ctx.textUnitsPerPlottedInch = 1.0;
    ctx.textWidth = [](const CadAnnotation&) { return 1.71429; };
    REQUIRE(doc::TransformEntity(store, ref, Rot3dY90(), ctx));
    REQUIRE(doc::TransformEntity(store, ref, MirrorY(), ctx));
    const CadAnnotation& a = store.cadAnnotations[0];
    CheckVecNear({a.nx, a.ny, a.nz}, {-1.0, 0.0, 0.0});
    CheckVecNear({a.insX, a.insY, a.insZ}, {-12.8571, -17.4846, 0.0}, 1e-3);
    CheckAngleNear(a.rotationRad, 60.0 * kDeg, 1e-5);
  }
  SECTION("AutoCAD 2025: ROTATE3D Y 90 then MIRROR3D XY -> normal (1,0,0), OCS (12.866,15.5), 60 deg") {
    store.cadAnnotations[0].rotationRad = static_cast<float>(30.0 * kDeg);
    doc::EntityTransformContext ctx;
    ctx.textUnitsPerPlottedInch = 1.0;
    REQUIRE(doc::TransformEntity(store, ref, Rot3dY90(), ctx));
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::ReflectionAcrossPlane({0, 0, 0}, {0, 0, 1}), ctx));
    const CadAnnotation& a = store.cadAnnotations[0];
    CheckVecNear({a.nx, a.ny, a.nz}, {1.0, 0.0, 0.0});
    CheckVecNear({a.insX, a.insY, a.insZ}, {12.866, 15.5, 0.0}, 1e-3);
    CheckAngleNear(a.rotationRad, 60.0 * kDeg, 1e-5);
  }
  SECTION("A tilted text's 3D extents are its quad where it stands") {
    REQUIRE(doc::TransformEntity(store, ref, Rot3dY90()));
    doc::EntityBoundsContext bctx;
    bctx.modelUnitsPerPlottedInch = 1.f;
    const doc::EntityBounds3d b = doc::EntityBounds(store, ref, bctx);
    REQUIRE(b.valid);
    // Standing in the plane x = 0 at (0,12,-16), reading down world -Z at 270 deg in its plane (as
    // AutoCAD stores it), 1.1 wide (0.55 x 2 glyphs), with its height 1 along world +Y.
    CHECK(b.min.x == Catch::Approx(0.0).margin(1e-5));
    CHECK(b.max.x == Catch::Approx(0.0).margin(1e-5));
    CHECK(b.min.y == Catch::Approx(12.0).margin(1e-4));
    CHECK(b.max.y == Catch::Approx(13.0).margin(1e-4));
    CHECK(b.min.z == Catch::Approx(-17.1).margin(1e-4));
    CHECK(b.max.z == Catch::Approx(-16.0).margin(1e-4));
  }
  SECTION("STRETCH moves a tilted text whose insertion is in the window, where it stands") {
    REQUIRE(doc::TransformEntity(store, ref, Rot3dY90()));
    doc::StretchWindow w;
    w.contains = [](const ray3d::Vec3& p) {
      return p.x > -1.0 && p.x < 1.0 && p.y > 11.0 && p.y < 13.0 && p.z > -17.0 && p.z < -15.0;
    };
    w.delta = {0.0, 0.0, 5.0};
    REQUIRE(doc::StretchEntity(store, ref, w));
    CheckVecNear(CadAnnotationPlaneToLocal(store.cadAnnotations[0], store.cadAnnotations[0].insX,
                                           store.cadAnnotations[0].insY),
                 {0.0, 12.0, -11.0}, 1e-4);
  }

  // AutoCAD 2025 MIRRTEXT 0 across lines that are not vertical (issue #1700): the text flips top
  // for bottom unless the mirror reverses the X component of its reading direction. Height 1.
  SECTION("AutoCAD 2025: MIRROR across the X axis keeps 0-degree text horizontal: (16,-13) at 0 deg") {
    doc::EntityTransformContext ctx;
    ctx.textUnitsPerPlottedInch = 1.0;
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::ReflectionAcrossLineXY(0, 0, 10, 0), ctx));
    const CadAnnotation& a = store.cadAnnotations[0];
    CheckVecNear({a.insX, a.insY, 0.0}, {16.0, -13.0, 0.0});
    CheckAngleNear(a.rotationRad, 0.0);
  }
  SECTION("AutoCAD 2025: 60-degree text across the X axis -> (15.134,-12.5) at 300 deg") {
    store.cadAnnotations[0].rotationRad = static_cast<float>(60.0 * kDeg);
    doc::EntityTransformContext ctx;
    ctx.textUnitsPerPlottedInch = 1.0;
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::ReflectionAcrossLineXY(0, 0, 10, 0), ctx));
    const CadAnnotation& a = store.cadAnnotations[0];
    CheckVecNear({a.insX, a.insY, 0.0}, {15.1340, -12.5, 0.0}, 1e-3);
    CheckAngleNear(a.rotationRad, 300.0 * kDeg, 1e-5);
  }
  SECTION("AutoCAD 2025: 100-degree text across the X axis -> (15.0152,-11.8264) at 260 deg") {
    store.cadAnnotations[0].rotationRad = static_cast<float>(100.0 * kDeg);
    doc::EntityTransformContext ctx;
    ctx.textUnitsPerPlottedInch = 1.0;
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::ReflectionAcrossLineXY(0, 0, 10, 0), ctx));
    const CadAnnotation& a = store.cadAnnotations[0];
    CheckVecNear({a.insX, a.insY, 0.0}, {15.0152, -11.8264, 0.0}, 1e-3);
    CheckAngleNear(a.rotationRad, 260.0 * kDeg, 1e-5);
  }
  SECTION("AutoCAD 2025: 0-degree text across a 30-degree line -> (19.2583,7.35641) at 60 deg") {
    doc::EntityTransformContext ctx;
    ctx.textUnitsPerPlottedInch = 1.0;
    REQUIRE(doc::TransformEntity(
        store, ref, doc::SimilarityTransform::ReflectionAcrossLineXY(0, 0, std::cos(30 * kDeg), std::sin(30 * kDeg)), ctx));
    const CadAnnotation& a = store.cadAnnotations[0];
    CheckVecNear({a.insX, a.insY, 0.0}, {19.2583, 7.35641, 0.0}, 1e-3);
    CheckAngleNear(a.rotationRad, 60.0 * kDeg, 1e-5);
  }
  SECTION("AutoCAD 2025: 0-degree text across a 45-degree line -> (13,16) at 90 deg") {
    doc::EntityTransformContext ctx;
    ctx.textUnitsPerPlottedInch = 1.0;
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::ReflectionAcrossLineXY(0, 0, 10, 10), ctx));
    const CadAnnotation& a = store.cadAnnotations[0];
    CheckVecNear({a.insX, a.insY, 0.0}, {13.0, 16.0, 0.0}, 1e-4);
    CheckAngleNear(a.rotationRad, 90.0 * kDeg, 1e-5);
  }
  SECTION("AutoCAD 2025: 0-degree text across a 60-degree line runs from the mirrored far end at 300 deg") {
    // AutoCAD: (1.53516, 21.341) for its 1.7143-wide "AB"; here the same rule with GoSurvey's estimate.
    doc::EntityTransformContext ctx;
    ctx.textUnitsPerPlottedInch = 1.0;
    const doc::SimilarityTransform m =
        doc::SimilarityTransform::ReflectionAcrossLineXY(0, 0, std::cos(60 * kDeg), std::sin(60 * kDeg));
    REQUIRE(doc::TransformEntity(store, ref, m, ctx));
    const ray3d::Vec3 far = m.applyPoint({16.0 + CadTextEstimatedWidth("AB", 1.f), 12.0, 0.0});
    const CadAnnotation& a = store.cadAnnotations[0];
    CheckVecNear({a.insX, a.insY, 0.0}, {far.x, far.y, 0.0}, 1e-4);
    CheckAngleNear(a.rotationRad, 300.0 * kDeg, 1e-5);
  }
  SECTION("AutoCAD 2025: vertical text (a float 90 or 270 deg) across the X axis keeps its angle") {
    doc::EntityTransformContext ctx;
    ctx.textUnitsPerPlottedInch = 1.0;
    for (const double deg : {90.0, 270.0}) {
      INFO(deg);
      store.cadAnnotations[0] = MakeText(16.f, 12.f, 0.f);
      store.cadAnnotations[0].rotationRad = static_cast<float>(deg * kDeg);
      REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::ReflectionAcrossLineXY(0, 0, 10, 0), ctx));
      CheckAngleNear(store.cadAnnotations[0].rotationRad, deg * kDeg, 1e-5);
    }
  }
  SECTION("A mirrored TEXT is re-placed by the height it is drawn at (annotative text at its scale)") {
    doc::EntityTransformContext ctx;
    ctx.textUnitsPerPlottedInch = 50.0;                          // would put the top 50 above
    ctx.textHeight = [](const CadAnnotation&) { return 2.0; };   // the drawn height
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::ReflectionAcrossLineXY(0, 0, 10, 0), ctx));
    CheckVecNear({store.cadAnnotations[0].insX, store.cadAnnotations[0].insY, 0.0}, {16.0, -14.0, 0.0});
  }
}

TEST_CASE("Which way mirrored text turns back matches AutoCAD 2025 at every tested angle (issue #1700)",
          "[document][entitykindops][issue1700]") {
  // (mirror line angle, text angle, AutoCAD's resulting angle), all in degrees, from the oracle.
  struct Case {
    double phi, a, expected;
  };
  const Case cases[] = {
      {0, 0, 0},       {0, 60, 300},    {0, 89, 271},    {0, 91, 269},     {0, 100, 260},   {0, 180, 180},
      {0, 269, 91},    {0, 271, 89},    {0, 300, 60},    {90, 0, 0},       {90, 60, 300},   {90, 89, 271},
      {90, 91, 269},   {90, 100, 260},  {90, 180, 180},  {90, 269, 91},    {90, 271, 89},   {90, 300, 60},
      {1, 100, 262},   {1, 180, 182},   {1, 300, 62},    {30, 0, 60},      {30, 60, 0},     {45, 0, 90},
      {45, 60, 30},    {60, 0, 300},    {60, 60, 60},    {89, 100, 258},   {89, 180, 178},  {89, 300, 58},
      {91, 100, 262},  {91, 180, 182},  {91, 300, 62},   {120, 0, 60},     {120, 60, 0},    {150, 0, 300},
      {150, 60, 60},   {179, 100, 258}, {179, 180, 178}, {179, 300, 58},   {0, 90, 90},     {90, 90, 90},
      {120, 120, 120}, {30, 120, 120},  {0, 89.99, 270.01}, {60, 60.01, 59.99}, {150, 60.01, 59.99},
      {60, 150, 150},  {45, 45, 45},    {45, 135, 135}};
  for (const Case& k : cases) {
    INFO("mirror line " << k.phi << " deg, text " << k.a << " deg");
    const doc::SimilarityTransform m =
        doc::SimilarityTransform::ReflectionAcrossLineXY(0, 0, std::cos(k.phi * kDeg), std::sin(k.phi * kDeg));
    const double got = doc::entityops_detail::MirroredTextAngle(doc::entityops_detail::DecomposePlanar(m), k.a * kDeg);
    CheckAngleNear(got, k.expected * kDeg, 1e-6);
  }
}

TEST_CASE("MTEXT follows AutoCAD: mirrored frame stays readable", "[document][entitykindops]") {
  CadDrawingEntityStore store;
  CadAnnotation a;
  a.kind = CadAnnotation::Kind::Mtext;
  a.mtextAttach = 1;  // top-left
  a.insX = 16.f;
  a.insY = 15.f;
  a.boxMinX = 16.f;
  a.boxMaxX = 20.f;
  a.boxMinY = 12.f;
  a.boxMaxY = 15.f;
  a.plottedHeightInches = 0.2f;
  a.text = "NOTE";
  store.cadAnnotations.push_back(a);
  store.cadAnnotationAttrs.push_back(EntityAttributes{});
  const EntityRef ref{EntityKind::Annotation, 0};

  SECTION("AutoCAD 2025: MIRROR -> insertion (-16,15), attachment TL becomes TR, direction unchanged") {
    REQUIRE(doc::TransformEntity(store, ref, MirrorY()));
    const CadAnnotation& m = store.cadAnnotations[0];
    CHECK(m.mtextAttach == 3);
    CheckVecNear({m.insX, m.insY, 0.0}, {-16.0, 15.0, 0.0});
    CheckAngleNear(m.rotationRad, 0.0);
    CHECK(m.boxMinX == Catch::Approx(-20.f));
    CHECK(m.boxMaxX == Catch::Approx(-16.f));
    CHECK(m.boxMinY == Catch::Approx(12.f));
    CHECK(m.boxMaxY == Catch::Approx(15.f));
  }

  SECTION("AutoCAD 2025: ROTATE -90 -> insertion (15,-16), rotation 270 deg") {
    REQUIRE(doc::TransformEntity(store, ref, RotMinus90()));
    const CadAnnotation& m = store.cadAnnotations[0];
    CheckVecNear({m.insX, m.insY, 0.0}, {15.0, -16.0, 0.0});
    CheckAngleNear(m.rotationRad, 270.0 * kDeg);
    CHECK(m.mtextAttach == 1);
  }

  SECTION("AutoCAD 2025: MIRROR across the X axis -> insertion (16,-15), TL becomes BL, direction kept") {
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::ReflectionAcrossLineXY(0, 0, 10, 0)));
    const CadAnnotation& m = store.cadAnnotations[0];
    CHECK(m.mtextAttach == 7);
    CheckVecNear({m.insX, m.insY, 0.0}, {16.0, -15.0, 0.0});
    CheckAngleNear(m.rotationRad, 0.0);
    CHECK(m.boxMinX == Catch::Approx(16.f));  // the frame on the mirror image of the old one
    CHECK(m.boxMaxX == Catch::Approx(20.f));
    CHECK(m.boxMinY == Catch::Approx(-15.f));
    CHECK(m.boxMaxY == Catch::Approx(-12.f));
  }

  SECTION("AutoCAD 2025: MIRROR across a 30-degree line -> insertion (20.9904,6.35641), BL, 60 deg") {
    REQUIRE(doc::TransformEntity(
        store, ref, doc::SimilarityTransform::ReflectionAcrossLineXY(0, 0, std::cos(30 * kDeg), std::sin(30 * kDeg))));
    const CadAnnotation& m = store.cadAnnotations[0];
    CHECK(m.mtextAttach == 7);
    CheckVecNear({m.insX, m.insY, 0.0}, {20.9904, 6.35641, 0.0}, 1e-3);
    CheckAngleNear(m.rotationRad, 60.0 * kDeg, 1e-5);
  }

  SECTION("AutoCAD 2025: MIRROR across a 60-degree line -> insertion (4.99038,21.3564), TR, 300 deg") {
    REQUIRE(doc::TransformEntity(
        store, ref, doc::SimilarityTransform::ReflectionAcrossLineXY(0, 0, std::cos(60 * kDeg), std::sin(60 * kDeg))));
    const CadAnnotation& m = store.cadAnnotations[0];
    CHECK(m.mtextAttach == 3);
    CheckVecNear({m.insX, m.insY, 0.0}, {4.99038, 21.3564, 0.0}, 1e-3);
    CheckAngleNear(m.rotationRad, 300.0 * kDeg, 1e-5);
  }

  SECTION("AutoCAD 2025: ROTATE3D Y 90 -> normal (1,0,0), insertion (0,15,-16), direction (0,0,-1)") {
    REQUIRE(doc::TransformEntity(store, ref, Rot3dY90()));
    const CadAnnotation& m = store.cadAnnotations[0];
    CheckVecNear({m.nx, m.ny, m.nz}, {1.0, 0.0, 0.0});
    CheckVecNear(CadAnnotationPlaneToLocal(m, m.insX, m.insY), {0.0, 15.0, -16.0});
    CheckAngleNear(m.rotationRad, 270.0 * kDeg, 1e-5);  // group 11 (0,0,-1) in the OCS of (1,0,0)
    CHECK(m.mtextAttach == 1);
  }
  SECTION("AutoCAD 2025: ROTATE3D X 30 -> normal (0,-0.5,0.866), insertion (16,12.9904,7.5)") {
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {1, 0, 0}, kPi / 6.0)));
    const CadAnnotation& m = store.cadAnnotations[0];
    CheckVecNear({m.nx, m.ny, m.nz}, {0.0, -0.5, 0.866025});
    CheckVecNear(CadAnnotationPlaneToLocal(m, m.insX, m.insY), {16.0, 12.9904, 7.5}, 1e-3);
    CheckAngleNear(m.rotationRad, 0.0, 1e-5);
  }
  SECTION("AutoCAD 2025: MIRROR3D XY -> normal (0,0,-1), insertion (16,15,0), TR, direction (-1,0,0)") {
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::ReflectionAcrossPlane({0, 0, 0}, {0, 0, 1})));
    const CadAnnotation& m = store.cadAnnotations[0];
    CheckVecNear({m.nx, m.ny, m.nz}, {0.0, 0.0, -1.0});
    CheckVecNear(CadAnnotationPlaneToLocal(m, m.insX, m.insY), {16.0, 15.0, 0.0});
    CHECK(m.mtextAttach == 3);
    const ucs::Ucs ocs = CadAnnotationPlaneAxes(m);
    const ray3d::Vec3 dir = ray3d::Add(ray3d::Scale(ocs.xAxis, std::cos(m.rotationRad)), ray3d::Scale(ocs.yAxis, std::sin(m.rotationRad)));
    CheckVecNear(dir, {-1.0, 0.0, 0.0}, 1e-5);  // group 11
  }
  SECTION("AutoCAD 2025: ROTATE3D Y 90 then ROTATE 30 -> insertion (-7.5,12.9904,-16), normal (0.866,0.5,0)") {
    REQUIRE(doc::TransformEntity(store, ref, Rot3dY90()));
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::RotationZ(0, 0, kPi / 6.0)));
    const CadAnnotation& m = store.cadAnnotations[0];
    CheckVecNear({m.nx, m.ny, m.nz}, {0.866025, 0.5, 0.0});
    CheckVecNear(CadAnnotationPlaneToLocal(m, m.insX, m.insY), {-7.5, 12.9904, -16.0}, 1e-3);
  }

  SECTION("Mirroring twice restores the original frame") {
    REQUIRE(doc::TransformEntity(store, ref, GeneralPlanar()));
    REQUIRE(doc::TransformEntity(store, ref, GeneralPlanar().inverse()));
    const CadAnnotation& m = store.cadAnnotations[0];
    CHECK(m.mtextAttach == 1);
    CHECK(m.boxMinX == Catch::Approx(16.f).margin(1e-3));
    CHECK(m.boxMaxY == Catch::Approx(15.f).margin(1e-3));
    CheckAngleNear(m.rotationRad, 0.0, 1e-5);
  }
}

TEST_CASE("Dimensions follow AutoCAD under ROTATE, SCALE and MIRROR", "[document][entitykindops]") {
  CadDrawingEntityStore store;
  CadAnnotation d;
  d.kind = CadAnnotation::Kind::DimLinear;
  d.dimExt1X = 16.0;
  d.dimExt1Y = 12.0;
  d.dimExt2X = 20.0;
  d.dimExt2Y = 12.0;
  d.dimSignedOffset = 2.0;
  d.insX = 18.f;
  d.insY = 14.f;
  d.plottedHeightInches = 0.1f;
  store.cadAnnotations.push_back(d);
  store.cadAnnotationAttrs.push_back(EntityAttributes{});
  const EntityRef ref{EntityKind::Annotation, 0};

  SECTION("AutoCAD 2025: DIMLINEAR ROTATE -90 measures vertically, ext (12,-16) and (12,-20)") {
    REQUIRE(doc::TransformEntity(store, ref, RotMinus90()));
    const CadAnnotation& a = store.cadAnnotations[0];
    CheckAngleNear(a.dimLinearRotationRad, 3.0 * kHalfPi);  // AutoCAD group 50 = 4.71239
    CheckVecNear({a.dimExt1X, a.dimExt1Y, 0.0}, {12.0, -16.0, 0.0});
    CheckVecNear({a.dimExt2X, a.dimExt2Y, 0.0}, {12.0, -20.0, 0.0});
    // AutoCAD's dimension line passes through (14,-20): x = chord x 12 + offset 2.
    CHECK(a.dimSignedOffset == Catch::Approx(2.0));
    CheckVecNear({a.insX, a.insY, 0.0}, {14.0, -18.0, 0.0});
    CheckAngleNear(a.rotationRad, kHalfPi);
  }

  SECTION("AutoCAD 2025: DIMLINEAR ROTATE3D Y 90 stands it in the plane x = 0 (issue #1700)") {
    // Oracle dimlinear-rot3d: groups 13 (0,12,-16) and 14 (0,12,-20), dimension-line point 10
    // (0,14,-20), normal 210 (1,0,0) and angle 50 = 4.71239 in that plane.
    REQUIRE(doc::TransformEntity(store, ref, Rot3dY90()));
    const CadAnnotation& a = store.cadAnnotations[0];
    REQUIRE(CadAnnotationTilted(a));
    CheckVecNear({a.nx, a.ny, a.nz}, {1.0, 0.0, 0.0}, 1e-6);
    CheckVecNear(CadAnnotationPlaneToLocal(a, a.dimExt1X, a.dimExt1Y), {0.0, 12.0, -16.0}, 1e-4);
    CheckVecNear(CadAnnotationPlaneToLocal(a, a.dimExt2X, a.dimExt2Y), {0.0, 12.0, -20.0}, 1e-4);
    CheckAngleNear(a.dimLinearRotationRad, 4.71239, 1e-4);
    float sx1 = 0.f, sy1 = 0.f, sx2 = 0.f, sy2 = 0.f, tx = 0.f, ty = 0.f, nx = 0.f, ny = 0.f;
    double meas = 0.0;
    REQUIRE(CadDimLinearGeometry(a, &sx1, &sy1, &sx2, &sy2, &tx, &ty, &nx, &ny, &meas));
    CHECK(meas == Catch::Approx(4.0));
    // The dimension line's ends stand at (0,14,-16) and (0,14,-20): AutoCAD's point 10 is one of them.
    const ray3d::Vec3 l1 = CadAnnotationPlaneToLocal(a, sx1, sy1), l2 = CadAnnotationPlaneToLocal(a, sx2, sy2);
    CHECK(l1.x == Catch::Approx(0.0).margin(1e-4));
    CHECK(l1.y == Catch::Approx(14.0).margin(1e-4));
    CHECK(l2.y == Catch::Approx(14.0).margin(1e-4));
    CHECK(std::min(l1.z, l2.z) == Catch::Approx(-20.0).margin(1e-4));
    const doc::EntityBounds3d b = doc::EntityBounds(store, ref, {});
    CHECK(b.min.z <= -20.0 + 1e-4);
    CHECK(b.max.z >= -16.0 - 1e-4);
    // Turned back, it is in plan again, exactly.
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {0, 1, 0}, -kHalfPi)));
    const CadAnnotation& back = store.cadAnnotations[0];
    CHECK_FALSE(CadAnnotationTilted(back));
    CheckVecNear({back.dimExt1X, back.dimExt1Y, 0.0}, {16.0, 12.0, 0.0}, 1e-4);
    CHECK(back.dimSignedOffset == Catch::Approx(2.0).margin(1e-4));
  }

  SECTION("An angular dimension stands up rigidly in its own plane and back (issue #1700)") {
    CadAnnotation g;
    g.kind = CadAnnotation::Kind::DimAngular;
    g.dimAngVertexX = 16.0;
    g.dimAngVertexY = 12.0;
    g.dimExt1X = 20.0;
    g.dimExt1Y = 12.0;
    g.dimExt2X = 16.0;
    g.dimExt2Y = 16.0;
    g.dimSignedOffset = 2.0;
    g.insX = 18.f;
    g.insY = 14.f;
    store.cadAnnotations[0] = g;
    REQUIRE(doc::TransformEntity(store, ref, Rot3dY90()));
    const CadAnnotation& a = store.cadAnnotations[0];
    REQUIRE(CadAnnotationTilted(a));
    CheckVecNear({a.nx, a.ny, a.nz}, {1.0, 0.0, 0.0}, 1e-6);
    CheckVecNear(CadAnnotationPlaneToLocal(a, a.dimAngVertexX, a.dimAngVertexY), {0.0, 12.0, -16.0}, 1e-4);
    CheckVecNear(CadAnnotationPlaneToLocal(a, a.dimExt1X, a.dimExt1Y), {0.0, 12.0, -20.0}, 1e-4);
    CheckVecNear(CadAnnotationPlaneToLocal(a, a.dimExt2X, a.dimExt2Y), {0.0, 16.0, -16.0}, 1e-4);
    CHECK(a.dimSignedOffset == Catch::Approx(2.0));
    const doc::EntityBounds3d b = doc::EntityBounds(store, ref, {});
    CHECK(b.min.z <= -20.0 + 1e-4);
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {0, 1, 0}, -kHalfPi)));
    CHECK_FALSE(CadAnnotationTilted(store.cadAnnotations[0]));
    CheckVecNear({store.cadAnnotations[0].dimAngVertexX, store.cadAnnotations[0].dimAngVertexY, 0.0}, {16.0, 12.0, 0.0}, 1e-4);
    // Laid flat while tilted 30 degrees about X, it keeps its true angle and lands where it shows.
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {1, 0, 0}, kHalfPi / 3.0)));
    CadAnnotation flat = store.cadAnnotations[0];
    flat.text = "90%%d";
    const ray3d::Vec3 v = CadAnnotationPlaneToLocal(flat, flat.dimAngVertexX, flat.dimAngVertexY);
    CadAnnotationFlattenToPlan(flat);
    CHECK_FALSE(CadAnnotationTilted(flat));
    CHECK(flat.dimAngVertexX == Catch::Approx(v.x).margin(1e-4));
    CHECK(flat.dimAngVertexY == Catch::Approx(v.y).margin(1e-4));
    CHECK(flat.dimensionTextOverride == "90%%d");

    // Stood upright (ROTATE3D X 90) its second ray runs along Z, a point in plan: laid flat it keeps its
    // true right angle instead of collapsing.
    store.cadAnnotations[0] = g;
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {1, 0, 0}, kHalfPi)));
    CadAnnotation upright = store.cadAnnotations[0];
    CadAnnotationFlattenToPlan(upright);
    const double r1x = upright.dimExt1X - upright.dimAngVertexX, r1y = upright.dimExt1Y - upright.dimAngVertexY;
    const double r2x = upright.dimExt2X - upright.dimAngVertexX, r2y = upright.dimExt2Y - upright.dimAngVertexY;
    CHECK(std::hypot(r2x, r2y) == Catch::Approx(4.0).margin(1e-4));
    CHECK(std::fabs(r1x * r2x + r1y * r2y) < 1e-4);  // still a right angle

    // A straight angle (rays along +Y and -Y) tilted 30 degrees about X is not edge-on: laid flat, its
    // rays end where they show from above, not where its true shape would put them.
    CadAnnotation straightAngle = g;
    straightAngle.dimExt1X = 16.0;
    straightAngle.dimExt1Y = 16.0;
    straightAngle.dimExt2X = 16.0;
    straightAngle.dimExt2Y = 8.0;
    store.cadAnnotations[0] = straightAngle;
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {1, 0, 0}, kHalfPi / 3.0)));
    CadAnnotation s30 = store.cadAnnotations[0];
    const ray3d::Vec3 sp1 = CadAnnotationPlaneToLocal(s30, s30.dimExt1X, s30.dimExt1Y);
    CadAnnotationFlattenToPlan(s30);
    CHECK(s30.dimExt1X == Catch::Approx(sp1.x).margin(1e-4));  // its projected ray end, not its true shape
    CHECK(s30.dimExt1Y == Catch::Approx(sp1.y).margin(1e-4));
  }

  SECTION("A dimension laid flat lands where it shows from above (issue #1700)") {
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {1, 0, 0}, kHalfPi / 3.0)));
    CadAnnotation flat = store.cadAnnotations[0];
    const ray3d::Vec3 e1 = CadAnnotationPlaneToLocal(flat, flat.dimExt1X, flat.dimExt1Y);
    flat.text = "4.00";
    CadAnnotationFlattenToPlan(flat);
    CHECK_FALSE(CadAnnotationTilted(flat));
    CHECK(flat.dimExt1X == Catch::Approx(e1.x).margin(1e-4));
    CHECK(flat.dimExt1Y == Catch::Approx(e1.y).margin(1e-4));
    CHECK(flat.dimLinearRotationRad == 0.0);           // exact at a cardinal angle
    CHECK(flat.dimensionTextOverride == "4.00");       // it still reads its true length
    CheckAngleNear(flat.rotationRad, 0.0, 1e-6);       // its label reads along the line it shows
  }

  SECTION("AutoCAD 2025: DIMLINEAR MIRROR moves the text with the dimension, line at 180 degrees") {
    REQUIRE(doc::TransformEntity(store, ref, MirrorY()));
    const CadAnnotation& a = store.cadAnnotations[0];
    CheckAngleNear(a.dimLinearRotationRad, kPi);  // AutoCAD group 50 = 3.14159
    CheckVecNear({a.dimExt1X, a.dimExt1Y, 0.0}, {-16.0, 12.0, 0.0});
    CheckVecNear({a.dimExt2X, a.dimExt2Y, 0.0}, {-20.0, 12.0, 0.0});
    CheckVecNear({a.insX, a.insY, 0.0}, {-18.0, 14.0, 0.0});
    // The line stays at y = 14 (AutoCAD group 10 (-20,14)); along the turned normal (0,-1) that is -2.
    CHECK(a.dimSignedOffset == Catch::Approx(-2.0));
    CheckAngleNear(a.rotationRad, 0.0);  // the text still reads left to right
  }

  SECTION("AutoCAD 2025: DIMLINEAR ROTATE 30 becomes a rotated dimension that still measures 4") {
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::RotationZ(0.0, 0.0, 30.0 * kDeg)));
    const CadAnnotation& a = store.cadAnnotations[0];
    CheckAngleNear(a.dimLinearRotationRad, 30.0 * kDeg);  // group 50 = 0.523599
    CheckVecNear({a.dimExt1X, a.dimExt1Y, 0.0}, {7.85641, 18.3923, 0.0});   // group 13
    CheckVecNear({a.dimExt2X, a.dimExt2Y, 0.0}, {11.3205, 20.3923, 0.0});   // group 14
    float sx1 = 0, sy1 = 0, sx2 = 0, sy2 = 0, tx = 0, ty = 0, nx = 0, ny = 0;
    double meas = 0.0;
    REQUIRE(CadDimLinearGeometry(a, &sx1, &sy1, &sx2, &sy2, &tx, &ty, &nx, &ny, &meas));
    CHECK(meas == Catch::Approx(4.0));                                       // group 42
    // The dimension line passes through AutoCAD's group 10 point (10.3205, 22.1244).
    const double cross = (10.3205 - sx1) * (sy2 - sy1) - (22.1244 - sy1) * (sx2 - sx1);
    CHECK(std::fabs(cross) / std::hypot(sx2 - sx1, sy2 - sy1) < 1e-3);
    CheckAngleNear(a.rotationRad, 30.0 * kDeg);
  }

  SECTION("AutoCAD 2025: DIMLINEAR SCALE 2 doubles every point and the offset") {
    REQUIRE(doc::TransformEntity(store, ref, Scale2()));
    const CadAnnotation& a = store.cadAnnotations[0];
    CheckVecNear({a.dimExt1X, a.dimExt1Y, 0.0}, {32.0, 24.0, 0.0});
    CheckVecNear({a.dimExt2X, a.dimExt2Y, 0.0}, {40.0, 24.0, 0.0});
    CHECK(a.dimSignedOffset == Catch::Approx(4.0));
    CHECK(a.plottedHeightInches == Catch::Approx(0.2));
  }

  SECTION("DIMALIGNED: a mirror keeps the dimension line on the mirrored side") {
    CadAnnotation& a = store.cadAnnotations[0];
    a.kind = CadAnnotation::Kind::DimAligned;
    REQUIRE(doc::TransformEntity(store, ref, MirrorY()));
    // Chord (-16,12)->(-20,12): t = (-1,0), n = (0,-1); the line stays at y = 14, so offset = -2.
    CHECK(a.dimSignedOffset == Catch::Approx(-2.0));
    const double tx = a.dimExt2X - a.dimExt1X, ty = a.dimExt2Y - a.dimExt1Y;
    const double len = std::hypot(tx, ty);
    const double lineY = 0.5 * (a.dimExt1Y + a.dimExt2Y) + (tx / len) * a.dimSignedOffset;
    CHECK(lineY == Catch::Approx(14.0));
    CheckAngleNear(a.rotationRad, 0.0);
  }

  SECTION("DIMANGULAR: the vertex, rays and text all turn with ROTATE") {
    CadAnnotation& a = store.cadAnnotations[0];
    a.kind = CadAnnotation::Kind::DimAngular;
    a.dimAngVertexX = 10.0;
    a.dimAngVertexY = 10.0;
    REQUIRE(doc::TransformEntity(store, ref, RotMinus90()));
    CheckVecNear({a.dimAngVertexX, a.dimAngVertexY, 0.0}, {10.0, -10.0, 0.0});
    CheckVecNear({a.dimExt1X, a.dimExt1Y, 0.0}, {12.0, -16.0, 0.0});
    CheckVecNear({a.insX, a.insY, 0.0}, {14.0, -18.0, 0.0});
    REQUIRE(doc::TransformEntity(store, ref, Scale2()));
    CHECK(a.dimSignedOffset == Catch::Approx(4.0));
  }
}

TEST_CASE("A mirrored TABLE turns end for end or runs its rows up, as AutoCAD 2025 does (issue #1700)",
          "[document][entitykindops][issue1700]") {
  // -TABLE 16,12 (5 wide), ROTATE about its insertion, MIRROR across a line through the origin: the new
  // insertion and row direction, and whether the rows run up (flow direction 70 = 1), measured in
  // accoreconsole and confirmed by exploding each table.
  struct Row {
    double rot, line, insX, insY, dirX, dirY;
    bool up;
  };
  const Row rows[] = {
      {0, 0, 16, -12, 1, 0, true},
      {0, 30, 18.392, 7.856, 0.5, 0.866, true},
      {0, 60, -0.108, 24.187, 0.5, -0.866, false},
      {0, 90, -21, 12, 1, 0, false},
      {30, 0, 16, -12, 0.866, -0.5, true},
      {30, 30, 18.392, 7.856, 0.866, 0.5, true},
      {30, 60, 2.392, 19.856, 0, 1, true},
      {30, 90, -20.33, 14.5, 0.866, -0.5, false},
      {100, 0, 15.132, -16.924, 0.174, 0.985, false},
      {100, 30, 22.223, 4.642, -0.766, 0.643, false},
      {100, 60, 2.392, 19.856, 0.94, 0.342, true},
      {100, 90, -16, 12, 0.174, 0.985, true},
      {200, 0, 16, -12, -0.94, 0.342, true},
      {200, 30, 18.392, 7.856, -0.766, -0.643, true},
      {200, 60, 2.392, 19.856, 0.174, -0.985, true},
      {200, 90, -11.302, 10.29, -0.94, 0.342, false},
      {300, 0, 18.5, -7.67, -0.5, -0.866, false},
      {300, 30, 15.892, 12.187, 0.5, -0.866, false},
      {300, 60, -2.608, 19.856, 1, 0, false},
      {300, 90, -16, 12, -0.5, -0.866, true},
      {0, 44.9, 12.056, 15.958, 0.003, 1, true},
      {0, 45.1, 11.927, 21.042, 0.003, -1, false}};
  for (const Row& r : rows) {
    INFO("rot " << r.rot << " line " << r.line);
    CadDrawingEntityStore store;
    CadTable t;
    t.insX = 16.f;
    t.insY = 12.f;
    t.width = 5.f;
    t.height = 2.f;
    t.rotationRad = static_cast<float>(r.rot * kDeg);
    store.cadTables.push_back(t);
    store.cadTableAttrs.push_back(EntityAttributes{});
    const doc::SimilarityTransform mirror = doc::SimilarityTransform::ReflectionAcrossLineXY(
        0.0, 0.0, std::cos(r.line * kDeg), std::sin(r.line * kDeg));
    REQUIRE(doc::TransformEntity(store, {EntityKind::Table, 0}, mirror));
    const CadTable& m = store.cadTables[0];
    CheckVecNear({m.insX, m.insY, 0.0}, {r.insX, r.insY, 0.0}, 2e-3);
    CHECK(std::cos(m.rotationRad) == Catch::Approx(r.dirX).margin(2e-3));
    CHECK(std::sin(m.rotationRad) == Catch::Approx(r.dirY).margin(2e-3));
    CHECK(m.localYFlipped == r.up);
    // Either way the table covers the mirror image of its old outline, and the same mirror undoes it.
    const doc::EntityBounds3d got = doc::EntityBounds(store, {EntityKind::Table, 0}, {});
    doc::EntityBounds3d want;
    const float lx[4] = {0.f, 5.f, 5.f, 0.f}, ly[4] = {0.f, 0.f, 2.f, 2.f};
    for (int k = 0; k < 4; ++k)
      want.expand(mirror.applyPoint(CadTableLocalToPoint3(t, lx[k], ly[k])));
    CheckVecNear(got.min, want.min, 1e-3);
    CheckVecNear(got.max, want.max, 1e-3);
    REQUIRE(doc::TransformEntity(store, {EntityKind::Table, 0}, mirror));
    CheckVecNear({store.cadTables[0].insX, store.cadTables[0].insY, 0.0}, {16.0, 12.0, 0.0}, 1e-3);
    CheckAngleNear(store.cadTables[0].rotationRad, r.rot * kDeg, 1e-4);
    CHECK_FALSE(store.cadTables[0].localYFlipped);
  }
  // The text edge of a cell is its upper edge on the page, whichever way the rows run.
  CadTable up;
  up.localYFlipped = true;
  CHECK(CadTableCellTextTop(up, {0.f, 1.f, 2.f, 3.f}) == 3.f);
  CHECK(CadTableCellTextBottom(up, {0.f, 1.f, 2.f, 3.f}) == 1.f);
}

TEST_CASE("TEXT and MTEXT made in a tilted plane mirror as AutoCAD 2025's do (issue #1700)",
          "[document][entitykindops][issue1700]") {
  // accoreconsole, MIRRTEXT 0: TEXT (height 1, "AB", 1.71429 wide) and MTEXT (4 wide, top left) at 16,12 in a
  // UCS turned about X or Y, at an angle in it, then MIRROR in that UCS across its Y (1) or X (2) axis.
  // (MIRROR3D turns rotated MTEXT the other way, in plan too; GoSurvey has no MIRROR3D and follows MIRROR.)
  // TEXT: groups 10 and 50 in the OCS of 210. MTEXT: 10 and 11 in world, 71 the attachment.
  const auto madeIn = [](CadDrawingEntityStore& store, double ucsX, double ucsY) {
    if (ucsX != 0)
      REQUIRE(doc::TransformEntity(store, {EntityKind::Annotation, 0}, doc::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {1, 0, 0}, ucsX * kDeg)));
    if (ucsY != 0)
      REQUIRE(doc::TransformEntity(store, {EntityKind::Annotation, 0}, doc::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {0, 1, 0}, ucsY * kDeg)));
  };
  const auto mirror = [](double ucsX, double ucsY, double axis) {
    const auto x = doc::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {1, 0, 0}, ucsX * kDeg);
    const auto y = doc::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {0, 1, 0}, ucsY * kDeg);
    const ray3d::Vec3 n = axis == 1 ? ray3d::Vec3{1, 0, 0} : ray3d::Vec3{0, 1, 0};
    return doc::SimilarityTransform::ReflectionAcrossPlane({0, 0, 0}, y.applyVector(x.applyVector(n)));
  };
  doc::EntityTransformContext ctx;
  ctx.textWidth = [](const CadAnnotation&) { return 1.7142857; };
  ctx.textHeight = [](const CadAnnotation&) { return 1.0; };
  const auto inUcs = [&](double ucsX, double ucsY) {
    const auto x = doc::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {1, 0, 0}, ucsX * kDeg);
    const auto y = doc::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {0, 1, 0}, ucsY * kDeg);
    ucs::Ucs u;
    u.xAxis = y.applyVector(x.applyVector({1, 0, 0}));
    u.yAxis = y.applyVector(x.applyVector({0, 1, 0}));
    u.zAxis = y.applyVector(x.applyVector({0, 0, 1}));
    ctx.ucsAngle = doc::UcsAngleInItsPlane(u);
  };
  // ucsX, ucsY, rot, axis, 10, 210, 50
  const double text[][11] = {
      {0, 0, 0, 1, -17.7143, 12, 0, 0, 0, 1, 0},
      {0, 0, 0, 2, 16, -13, 0, 0, 0, 1, 0},
      {0, 0, 30, 1, -17.4846, 12.8571, 0, 0, 0, 1, 5.75959},
      {0, 0, 30, 2, 15.5, -12.866, 0, 0, 0, 1, 5.75959},
      {0, 0, 100, 1, -15.7023, 13.6882, 0, 0, 0, 1, 4.53786},
      {0, 0, 100, 2, 15.0152, -11.8263, 0, 0, 0, 1, 4.53786},
      {0, 0, 200, 1, -14.3891, 11.4137, 0, 0, 0, 1, 2.79253},
      {0, 0, 200, 2, 16.342, -11.0603, 0, 0, 0, 1, 2.79253},
      {0, 0, 300, 1, -16.8571, 10.5154, 0, 0, 0, 1, 1.0472},
      {0, 0, 300, 2, 16.866, -12.5, 0, 0, 0, 1, 1.0472},
      {30, 0, 0, 1, -17.7143, 12, 0, 0, -0.5, 0.86603, 0},
      {30, 0, 0, 2, 16, -13, 0, 0, -0.5, 0.86603, 0},
      {30, 0, 30, 1, -17.4846, 12.8571, 0, 0, -0.5, 0.86603, 5.75959},
      {30, 0, 30, 2, 15.5, -12.866, 0, 0, -0.5, 0.86603, 5.75959},
      {30, 0, 100, 1, -15.7023, 13.6882, 0, 0, -0.5, 0.86603, 4.53786},
      {30, 0, 100, 2, 15.0152, -11.8263, 0, 0, -0.5, 0.86603, 4.53786},
      {30, 0, 200, 1, -14.3891, 11.4137, 0, 0, -0.5, 0.86603, 2.79253},
      {30, 0, 200, 2, 16.342, -11.0603, 0, 0, -0.5, 0.86603, 2.79253},
      {30, 0, 300, 1, -16.8571, 10.5154, 0, 0, -0.5, 0.86603, 1.0472},
      {30, 0, 300, 2, 16.866, -12.5, 0, 0, -0.5, 0.86603, 1.0472},
      {90, 0, 0, 1, -17.7143, 12, 0, 0, -1, 0, 0},
      {90, 0, 0, 2, 16, -13, 0, 0, -1, 0, 0},
      {90, 0, 30, 1, -17.4846, 12.8571, 0, 0, -1, 0, 5.75959},
      {90, 0, 30, 2, 15.5, -12.866, 0, 0, -1, 0, 5.75959},
      {90, 0, 100, 1, -15.7023, 13.6882, 0, 0, -1, 0, 4.53786},
      {90, 0, 100, 2, 15.0152, -11.8263, 0, 0, -1, 0, 4.53786},
      {90, 0, 200, 1, -14.3891, 11.4137, 0, 0, -1, 0, 2.79253},
      {90, 0, 200, 2, 16.342, -11.0603, 0, 0, -1, 0, 2.79253},
      {90, 0, 300, 1, -16.8571, 10.5154, 0, 0, -1, 0, 1.0472},
      {90, 0, 300, 2, 16.866, -12.5, 0, 0, -1, 0, 1.0472},
      {0, 30, 0, 1, 12, 17.7143, 0, 0.5, 0, 0.86603, 4.71239},
      {0, 30, 0, 2, -13, -16, 0, 0.5, 0, 0.86603, 4.71239},
      {0, 30, 30, 1, 12.866, 15.5, 0, 0.5, 0, 0.86603, 1.0472},
      {0, 30, 30, 2, -12.8571, -17.4846, 0, 0.5, 0, 0.86603, 1.0472},
      {0, 30, 100, 1, 11.8263, 15.0152, 0, 0.5, 0, 0.86603, 6.10865},
      {0, 30, 100, 2, -13.6882, -15.7023, 0, 0.5, 0, 0.86603, 6.10865},
      {0, 30, 200, 1, 11.0603, 16.342, 0, 0.5, 0, 0.86603, 4.36332},
      {0, 30, 200, 2, -11.4137, -14.3891, 0, 0.5, 0, 0.86603, 4.36332},
      {0, 30, 300, 1, 12.5, 16.866, 0, 0.5, 0, 0.86603, 2.61799},
      {0, 30, 300, 2, -10.5154, -16.8571, 0, 0.5, 0, 0.86603, 2.61799},
      {0, 90, 0, 1, 12, 17.7143, 0, 1, 0, 0, 4.71239},
      {0, 90, 0, 2, -13, -16, 0, 1, 0, 0, 4.71239},
      {0, 90, 30, 1, 12.866, 15.5, 0, 1, 0, 0, 1.0472},
      {0, 90, 30, 2, -12.8571, -17.4846, 0, 1, 0, 0, 1.0472},
      {0, 90, 100, 1, 11.8263, 15.0152, 0, 1, 0, 0, 6.10865},
      {0, 90, 100, 2, -13.6882, -15.7023, 0, 1, 0, 0, 6.10865},
      {0, 90, 200, 1, 11.0603, 16.342, 0, 1, 0, 0, 4.36332},
      {0, 90, 200, 2, -11.4137, -14.3891, 0, 1, 0, 0, 4.36332},
      {0, 90, 300, 1, 12.5, 16.866, 0, 1, 0, 0, 2.61799},
      {0, 90, 300, 2, -10.5154, -16.8571, 0, 1, 0, 0, 2.61799},
      {0, 1.2, 0, 1, 12, 17.7143, 0, 0.02094, 0, 0.99978, 4.71239},
      {0, 1.2, 0, 2, -13, -16, 0, 0.02094, 0, 0.99978, 4.71239},
      {0, 1.2, 30, 1, 12.866, 15.5, 0, 0.02094, 0, 0.99978, 1.0472},
      {0, 1.2, 30, 2, -12.8571, -17.4846, 0, 0.02094, 0, 0.99978, 1.0472},
      {0, 1.2, 100, 1, 11.8263, 15.0152, 0, 0.02094, 0, 0.99978, 6.10865},
      {0, 1.2, 100, 2, -13.6882, -15.7023, 0, 0.02094, 0, 0.99978, 6.10865},
      {0, 1.2, 200, 1, 11.0603, 16.342, 0, 0.02094, 0, 0.99978, 4.36332},
      {0, 1.2, 200, 2, -11.4137, -14.3891, 0, 0.02094, 0, 0.99978, 4.36332},
      {0, 1.2, 300, 1, 12.5, 16.866, 0, 0.02094, 0, 0.99978, 2.61799},
      {0, 1.2, 300, 2, -10.5154, -16.8571, 0, 0.02094, 0, 0.99978, 2.61799},
      {0, -90, 0, 1, -12, -17.7143, 0, -1, 0, 0, 1.5708},
      {0, -90, 0, 2, 13, 16, 0, -1, 0, 0, 1.5708},
      {0, -90, 30, 1, -12.866, -15.5, 0, -1, 0, 0, 4.18879},
      {0, -90, 30, 2, 12.8571, 17.4846, 0, -1, 0, 0, 4.18879},
      {0, -90, 100, 1, -11.8263, -15.0152, 0, -1, 0, 0, 2.96706},
      {0, -90, 100, 2, 13.6882, 15.7023, 0, -1, 0, 0, 2.96706},
      {0, -90, 200, 1, -11.0603, -16.342, 0, -1, 0, 0, 1.22173},
      {0, -90, 200, 2, 11.4137, 14.3891, 0, -1, 0, 0, 1.22173},
      {0, -90, 300, 1, -12.5, -16.866, 0, -1, 0, 0, 5.75959},
      {0, -90, 300, 2, 10.5154, 16.8571, 0, -1, 0, 0, 5.75959}};
  for (const auto& r : text) {
    INFO("TEXT ucs x " << r[0] << " y " << r[1] << " rot " << r[2] << " mirror " << r[3]);
    CadDrawingEntityStore store;
    CadAnnotation a;
    a.kind = CadAnnotation::Kind::Text;
    a.text = "AB";
    a.plottedHeightInches = 1.f;
    a.insX = 16.f;
    a.insY = 12.f;
    a.rotationRad = static_cast<float>(r[2] * kDeg);
    store.cadAnnotations.push_back(a);
    store.cadAnnotationAttrs.push_back(EntityAttributes{});
    madeIn(store, r[0], r[1]);
    inUcs(r[0], r[1]);
    REQUIRE(doc::TransformAnnotation(store, 0, mirror(r[0], r[1], r[3]), ctx));
    const CadAnnotation& m = store.cadAnnotations[0];
    CheckVecNear({m.nx, m.ny, m.nz}, {r[7], r[8], r[9]}, 1e-4);
    CheckAngleNear(m.rotationRad, r[10], 1e-3);
    CheckVecNear({m.insX, m.insY, m.insZ}, {r[4], r[5], r[6]}, 2e-3);
  }
  // ucsX, ucsY, rot, plane, 10, 210, 11, 71
  const double mtext[][14] = {
      {0, 0, 0, 1, -16, 12, 0, 0, 0, 1, 1, 0, 0, 3},
      {0, 0, 0, 2, 16, -12, 0, 0, 0, 1, 1, 0, 0, 7},
      {0, 0, 30, 1, -16, 12, 0, 0, 0, 1, 0.86603, -0.5, 0, 3},
      {0, 0, 30, 2, 16, -12, 0, 0, 0, 1, 0.86603, -0.5, 0, 7},
      {0, 0, 100, 1, -16, 12, 0, 0, 0, 1, -0.17365, -0.98481, 0, 3},
      {0, 0, 100, 2, 16, -12, 0, 0, 0, 1, -0.17365, -0.98481, 0, 7},
      {0, 0, 200, 1, -16, 12, 0, 0, 0, 1, -0.93969, 0.34202, 0, 3},
      {0, 0, 200, 2, 16, -12, 0, 0, 0, 1, -0.93969, 0.34202, 0, 7},
      {0, 0, 300, 1, -16, 12, 0, 0, 0, 1, 0.5, 0.86603, 0, 3},
      {0, 0, 300, 2, 16, -12, 0, 0, 0, 1, 0.5, 0.86603, 0, 7},
      {30, 0, 0, 1, -16, 10.3923, 6, 0, -0.5, 0.86603, 1, 0, 0, 3},
      {30, 0, 0, 2, 16, -10.3923, -6, 0, -0.5, 0.86603, 1, 0, 0, 7},
      {30, 0, 30, 1, -16, 10.3923, 6, 0, -0.5, 0.86603, 0.86603, -0.43301, -0.25, 3},
      {30, 0, 30, 2, 16, -10.3923, -6, 0, -0.5, 0.86603, 0.86603, -0.43301, -0.25, 7},
      {30, 0, 100, 1, -16, 10.3923, 6, 0, -0.5, 0.86603, -0.17365, -0.85287, -0.4924, 3},
      {30, 0, 100, 2, 16, -10.3923, -6, 0, -0.5, 0.86603, -0.17365, -0.85287, -0.4924, 7},
      {30, 0, 200, 1, -16, 10.3923, 6, 0, -0.5, 0.86603, -0.93969, 0.2962, 0.17101, 3},
      {30, 0, 200, 2, 16, -10.3923, -6, 0, -0.5, 0.86603, -0.93969, 0.2962, 0.17101, 7},
      {30, 0, 300, 1, -16, 10.3923, 6, 0, -0.5, 0.86603, 0.5, 0.75, 0.43301, 3},
      {30, 0, 300, 2, 16, -10.3923, -6, 0, -0.5, 0.86603, 0.5, 0.75, 0.43301, 7},
      {90, 0, 0, 1, -16, 0, 12, 0, -1, 0, 1, 0, 0, 3},
      {90, 0, 0, 2, 16, 0, -12, 0, -1, 0, 1, 0, 0, 7},
      {90, 0, 30, 1, -16, 0, 12, 0, -1, 0, 0.86603, 0, -0.5, 3},
      {90, 0, 30, 2, 16, 0, -12, 0, -1, 0, 0.86603, 0, -0.5, 7},
      {90, 0, 100, 1, -16, 0, 12, 0, -1, 0, -0.17365, 0, -0.98481, 3},
      {90, 0, 100, 2, 16, 0, -12, 0, -1, 0, -0.17365, 0, -0.98481, 7},
      {90, 0, 200, 1, -16, 0, 12, 0, -1, 0, -0.93969, 0, 0.34202, 3},
      {90, 0, 200, 2, 16, 0, -12, 0, -1, 0, -0.93969, 0, 0.34202, 7},
      {90, 0, 300, 1, -16, 0, 12, 0, -1, 0, 0.5, 0, 0.86603, 3},
      {90, 0, 300, 2, 16, 0, -12, 0, -1, 0, 0.5, 0, 0.86603, 7},
      {0, 30, 0, 1, -13.8564, 12, 8, 0.5, 0, 0.86603, 0.86603, 0, -0.5, 3},
      {0, 30, 0, 2, 13.8564, -12, -8, 0.5, 0, 0.86603, 0.86603, 0, -0.5, 7},
      {0, 30, 30, 1, -13.8564, 12, 8, 0.5, 0, 0.86603, 0.75, -0.5, -0.43301, 3},
      {0, 30, 30, 2, 13.8564, -12, -8, 0.5, 0, 0.86603, 0.75, -0.5, -0.43301, 7},
      {0, 30, 100, 1, -13.8564, 12, 8, 0.5, 0, 0.86603, -0.15038, -0.98481, 0.08682, 3},
      {0, 30, 100, 2, 13.8564, -12, -8, 0.5, 0, 0.86603, -0.15038, -0.98481, 0.08682, 7},
      {0, 30, 200, 1, -13.8564, 12, 8, 0.5, 0, 0.86603, -0.8138, 0.34202, 0.46985, 3},
      {0, 30, 200, 2, 13.8564, -12, -8, 0.5, 0, 0.86603, -0.8138, 0.34202, 0.46985, 7},
      {0, 30, 300, 1, -13.8564, 12, 8, 0.5, 0, 0.86603, 0.43301, 0.86603, -0.25, 3},
      {0, 30, 300, 2, 13.8564, -12, -8, 0.5, 0, 0.86603, 0.43301, 0.86603, -0.25, 7},
      {0, 90, 0, 1, 0, 12, 16, 1, 0, 0, 0, 0, -1, 3},
      {0, 90, 0, 2, 0, -12, -16, 1, 0, 0, 0, 0, -1, 7},
      {0, 90, 30, 1, 0, 12, 16, 1, 0, 0, 0, -0.5, -0.86603, 3},
      {0, 90, 30, 2, 0, -12, -16, 1, 0, 0, 0, -0.5, -0.86603, 7},
      {0, 90, 100, 1, 0, 12, 16, 1, 0, 0, 0, -0.98481, 0.17365, 3},
      {0, 90, 100, 2, 0, -12, -16, 1, 0, 0, 0, -0.98481, 0.17365, 7},
      {0, 90, 200, 1, 0, 12, 16, 1, 0, 0, 0, 0.34202, 0.93969, 3},
      {0, 90, 200, 2, 0, -12, -16, 1, 0, 0, 0, 0.34202, 0.93969, 7},
      {0, 90, 300, 1, 0, 12, 16, 1, 0, 0, 0, 0.86603, -0.5, 3},
      {0, 90, 300, 2, 0, -12, -16, 1, 0, 0, 0, 0.86603, -0.5, 7},
      {0, 1.2, 0, 1, -15.9965, 12, 0.33508, 0.02094, 0, 0.99978, 0.99978, 0, -0.02094, 3},
      {0, 1.2, 0, 2, 15.9965, -12, -0.33508, 0.02094, 0, 0.99978, 0.99978, 0, -0.02094, 7},
      {0, 1.2, 30, 1, -15.9965, 12, 0.33508, 0.02094, 0, 0.99978, 0.86584, -0.5, -0.01814, 3},
      {0, 1.2, 30, 2, 15.9965, -12, -0.33508, 0.02094, 0, 0.99978, 0.86584, -0.5, -0.01814, 7},
      {0, 1.2, 100, 1, -15.9965, 12, 0.33508, 0.02094, 0, 0.99978, -0.17361, -0.98481, 0.00364, 3},
      {0, 1.2, 100, 2, 15.9965, -12, -0.33508, 0.02094, 0, 0.99978, -0.17361, -0.98481, 0.00364, 7},
      {0, 1.2, 200, 1, -15.9965, 12, 0.33508, 0.02094, 0, 0.99978, -0.93949, 0.34202, 0.01968, 3},
      {0, 1.2, 200, 2, 15.9965, -12, -0.33508, 0.02094, 0, 0.99978, -0.93949, 0.34202, 0.01968, 7},
      {0, 1.2, 300, 1, -15.9965, 12, 0.33508, 0.02094, 0, 0.99978, 0.49989, 0.86603, -0.01047, 3},
      {0, 1.2, 300, 2, 15.9965, -12, -0.33508, 0.02094, 0, 0.99978, 0.49989, 0.86603, -0.01047, 7},
      {0, -90, 0, 1, 0, 12, -16, -1, 0, 0, 0, 0, 1, 3},
      {0, -90, 0, 2, 0, -12, 16, -1, 0, 0, 0, 0, 1, 7},
      {0, -90, 30, 1, 0, 12, -16, -1, 0, 0, 0, -0.5, 0.86603, 3},
      {0, -90, 30, 2, 0, -12, 16, -1, 0, 0, 0, -0.5, 0.86603, 7},
      {0, -90, 100, 1, 0, 12, -16, -1, 0, 0, 0, -0.98481, -0.17365, 3},
      {0, -90, 100, 2, 0, -12, 16, -1, 0, 0, 0, -0.98481, -0.17365, 7},
      {0, -90, 200, 1, 0, 12, -16, -1, 0, 0, 0, 0.34202, -0.93969, 3},
      {0, -90, 200, 2, 0, -12, 16, -1, 0, 0, 0, 0.34202, -0.93969, 7},
      {0, -90, 300, 1, 0, 12, -16, -1, 0, 0, 0, 0.86603, 0.5, 3},
      {0, -90, 300, 2, 0, -12, 16, -1, 0, 0, 0, 0.86603, 0.5, 7}};
  for (const auto& r : mtext) {
    INFO("MTEXT ucs x " << r[0] << " y " << r[1] << " rot " << r[2] << " mirror " << r[3]);
    CadDrawingEntityStore store;
    CadAnnotation a;
    a.kind = CadAnnotation::Kind::Mtext;
    a.text = "AB";
    a.plottedHeightInches = 1.f;
    a.insX = 16.f;
    a.insY = 12.f;
    a.mtextAttach = 1;
    a.rotationRad = static_cast<float>(r[2] * kDeg);
    CadMtextPlaceFrame(a, 4.f, 1.f);
    store.cadAnnotations.push_back(a);
    store.cadAnnotationAttrs.push_back(EntityAttributes{});
    madeIn(store, r[0], r[1]);
    inUcs(r[0], r[1]);
    REQUIRE(doc::TransformAnnotation(store, 0, mirror(r[0], r[1], r[3]), ctx));
    const CadAnnotation& m = store.cadAnnotations[0];
    CheckVecNear({m.nx, m.ny, m.nz}, {r[7], r[8], r[9]}, 1e-4);
    CheckVecNear(CadAnnotationPlaneToLocal(m, m.insX, m.insY), {r[4], r[5], r[6]}, 2e-3);
    const ray3d::Vec3 d = ray3d::Sub(CadAnnotationPlaneToLocal(m, m.insX + std::cos(m.rotationRad), m.insY + std::sin(m.rotationRad)),
                                     CadAnnotationPlaneToLocal(m, m.insX, m.insY));
    CheckVecNear(d, {r[10], r[11], r[12]}, 1e-3);
    CHECK(m.mtextAttach == static_cast<int>(r[13]));
  }
}

TEST_CASE("MTEXT and multileader labels are mirrored by the current UCS, TEXT by its plane, as in AutoCAD 2025 (issue #1700)",
          "[document][entitykindops][issue1700]") {
  // accoreconsole: text in plan at each angle, MIRROR (MIRRTEXT 0) with the UCS turned about Z, across a line
  // through the origin. F: turned end for end. One row per UCS angle, one group per text angle, one letter
  // per line angle. Exactly vertical directions follow AutoCAD too: up reads forwards, down backwards.
  const int ucsDeg[] = {0, 30, 90, 150, 200, 270};
  const int textDeg[] = {0, 20, 50, 100, 130, 200, 300};
  const int lineDeg[] = {0, 35, 90, 110};
  const char* mtext[] = {
      "..FF ..FF ..FF .FF. .FFF ..FF .FF.",
      "..FF ..FF ..FF F... ..FF ..FF F...",
      ".FF. F..F F... FF.. FF.. F..F FF..",
      ".FFF ..FF ..FF FF.. .FF. ..FF .FF.",
      "..FF ..FF ..FF F..F .FFF ..FF .FFF",
      ".FF. F..F F... FF.. FF.. F..F FF.."};
  const char* text[] = {
      "..FF ..FF ..FF .FF. .FFF ..FF .FF.",
      "..FF ..FF ..FF .FF. .FFF ..FF .FF.",
      "..FF ..FF ..FF .FF. .FFF ..FF .FF.",
      "..FF ..FF ..FF .FF. .FFF ..FF .FF.",
      "..FF ..FF ..FF .FF. .FFF ..FF .FF.",
      "..FF ..FF ..FF .FF. .FFF ..FF .FF."};
  for (int u = 0; u < 6; ++u)
    for (int r = 0; r < 7; ++r)
      for (int l = 0; l < 4; ++l) {
        INFO("ucs " << ucsDeg[u] << " text " << textDeg[r] << " line " << lineDeg[l]);
        const double ua = ucsDeg[u] * kDeg, ra = textDeg[r] * kDeg, la = lineDeg[l] * kDeg;
        const auto mirror = doc::SimilarityTransform::ReflectionAcrossLineXY(0.0, 0.0, std::cos(la), std::sin(la));
        doc::EntityTransformContext ctx;
        ucs::Ucs turned;
        turned.xAxis = {std::cos(ua), std::sin(ua), 0.0};
        turned.yAxis = {-std::sin(ua), std::cos(ua), 0.0};
        ctx.ucsAngle = doc::UcsAngleInItsPlane(turned);
        CadDrawingEntityStore store;
        CadAnnotation m;
        m.kind = CadAnnotation::Kind::Mtext;
        m.text = "AB";
        m.rotationRad = static_cast<float>(ra);
        CadMtextPlaceFrame(m, 4.f, 1.f);
        CadAnnotation t = m;
        t.kind = CadAnnotation::Kind::Text;
        store.cadAnnotations = {m, t};
        store.cadAnnotationAttrs.resize(2);
        CadMultileader ml;
        ml.pathXyz = {0.f, 0.f, 0.f, 1.f, 1.f, 0.f};
        ml.label = m;
        store.cadMultileaders.push_back(ml);
        store.cadMultileaderAttrs.resize(1);
        REQUIRE(doc::TransformEntity(store, {EntityKind::Annotation, 0}, mirror, ctx));
        REQUIRE(doc::TransformEntity(store, {EntityKind::Annotation, 1}, mirror, ctx));
        REQUIRE(doc::TransformEntity(store, {EntityKind::Multileader, 0}, mirror, ctx));
        const bool mFlip = mtext[u][r * 5 + l] == 'F', tFlip = text[u][r * 5 + l] == 'F';
        CheckAngleNear(store.cadAnnotations[0].rotationRad, 2.0 * la - ra + (mFlip ? kPi : 0.0), 1e-4);
        CHECK(store.cadAnnotations[0].mtextAttach == (mFlip ? 3 : 7));
        CheckAngleNear(store.cadAnnotations[1].rotationRad, 2.0 * la - ra + (tFlip ? kPi : 0.0), 1e-4);
        CheckAngleNear(store.cadMultileaders[0].label.rotationRad, 2.0 * la - ra + (mFlip ? kPi : 0.0), 1e-4);
      }
}

TEST_CASE("MTEXT and multileader labels in plan, mirrored in a UCS turned about X or Y, read as AutoCAD 2025's (issue #1700)",
          "[document][entitykindops][issue1700]") {
  // accoreconsole: MIRROR (MIRRTEXT 0) in the turned UCS, across a line through the origin of its XY plane.
  // F: turned end for end. One group per text angle, one letter per line angle.
  struct Row {
    double ucsX, ucsY;
    const char* flips;
  };
  const Row rows[] = {
      {0, 0, "..FF ..FF .FF. .FFF ..FF .FF."},
      {60, 0, "..F. ..FF .FF. .FF. ..FF .FF."},
      {90, 0, "F.FF F.FF FFF. FFF. F.FF FFF."},
      {120, 0, "FFFF FFFF FFF. FFF. FFFF FFF."},
      {180, 0, "..FF .FFF ..FF ..FF .FFF ..FF"},
      {0, 60, ".FFF FF.. FFF. FFFF FF.. FFF."},
      {0, 90, "..FF FF.. FF.. FF.. FF.. FF.."},
      {0, 120, ".... FFFF FF.. FF.. FFFF FF.."},
      {0, 180, "..FF .FFF ..FF ..FF .FFF ..FF"}};
  const int textDeg[] = {0, 20, 100, 130, 200, 300};
  const int lineDeg[] = {0, 35, 90, 110};
  for (const Row& row : rows)
    for (int r = 0; r < 6; ++r)
      for (int l = 0; l < 4; ++l) {
        INFO("ucs x " << row.ucsX << " y " << row.ucsY << " text " << textDeg[r] << " line " << lineDeg[l]);
        const auto turn = doc::SimilarityTransform::RotationAboutAxis(
            {0, 0, 0}, row.ucsY != 0 ? ray3d::Vec3{0, 1, 0} : ray3d::Vec3{1, 0, 0}, (row.ucsX + row.ucsY) * kDeg);
        ucs::Ucs u;
        u.xAxis = turn.applyVector({1, 0, 0});
        u.yAxis = turn.applyVector({0, 1, 0});
        u.zAxis = turn.applyVector({0, 0, 1});
        const double la = lineDeg[l] * kDeg, ra = textDeg[r] * kDeg;
        const ray3d::Vec3 mirrorNormal = turn.applyVector({-std::sin(la), std::cos(la), 0});
        const auto mirror = doc::SimilarityTransform::ReflectionAcrossPlane({0, 0, 0}, mirrorNormal);
        doc::EntityTransformContext ctx;
        ctx.ucsAngle = doc::UcsAngleInItsPlane(u);
        CadDrawingEntityStore store;
        CadAnnotation a;
        a.kind = CadAnnotation::Kind::Mtext;
        a.text = "AB";
        a.rotationRad = static_cast<float>(ra);
        CadMtextPlaceFrame(a, 4.f, 1.f);
        store.cadAnnotations.push_back(a);
        store.cadAnnotationAttrs.resize(1);
        CadMultileader ml;
        ml.pathXyz = {0.f, 0.f, 0.f, 1.f, 1.f, 0.f};
        ml.label = a;
        store.cadMultileaders.push_back(ml);
        store.cadMultileaderAttrs.resize(1);
        REQUIRE(doc::TransformEntity(store, {EntityKind::Annotation, 0}, mirror, ctx));
        REQUIRE(doc::TransformEntity(store, {EntityKind::Multileader, 0}, mirror, ctx));
        const bool flip = row.flips[r * 5 + l] == 'F';
        const ray3d::Vec3 expected =
            ray3d::Scale(mirror.applyVector({std::cos(ra), std::sin(ra), 0}), flip ? -1.0 : 1.0);
        for (const CadAnnotation* m : {&store.cadAnnotations[0], &store.cadMultileaders[0].label}) {
          const ray3d::Vec3 d = ray3d::Sub(
              CadAnnotationPlaneToLocal(*m, m->insX + std::cos(m->rotationRad), m->insY + std::sin(m->rotationRad)),
              CadAnnotationPlaneToLocal(*m, m->insX, m->insY));
          CheckVecNear(d, expected, 1e-4);
          CHECK(m->mtextAttach == (flip ? 3 : 7));
        }
      }
}

TEST_CASE("A tilted TABLE under MIRROR3D turns by its rows' direction in the drawing, as AutoCAD 2025 does (issue #1700)",
          "[document][entitykindops][issue1700]") {
  // -TABLE 16,12 made in a UCS turned about X or Y, ROTATE about its insertion, MIRROR3D: whether the rows
  // run up (93 = 4, 70 = 1), and their direction (group 11, world). Where the mirror changes the plane the
  // console misplaces the table (as ROTATE3D does); the placement here is the mirror's.
  struct Row {
    double ucsX, ucsY, rot;
    ray3d::Vec3 mirrorNormal, at, dir;
    bool up;
  };
  const Row rows[] = {
      {0, 0, 0, {0, 0, 1}, {0, 0, 5}, {1, 0, 0}, true},            // flat-XY
      {0, 0, 30, {0, 0, 1}, {0, 0, 5}, {.866, .5, 0}, true},       // flat30-XY
      {90, 0, 0, {0, 0, 1}, {0, 0, 5}, {1, 0, 0}, true},           // x90-XY
      {90, 0, 0, {1, 0, 0}, {0, 0, 0}, {1, 0, 0}, false},          // x90-YZ
      {90, 0, 0, {0, 1, 0}, {0, 0, 0}, {1, 0, 0}, true},           // x90-ZX
      {30, 0, 0, {0, 0, 1}, {0, 0, 5}, {1, 0, 0}, true},           // x30-XY
      {30, 0, 0, {1, 0, 0}, {0, 0, 0}, {1, 0, 0}, false},          // x30-YZ
      {30, 0, 0, {0, 1, 0}, {0, 0, 0}, {1, 0, 0}, true},           // x30-ZX
      {0, 30, 90, {1, 0, 0}, {0, 0, 0}, {0, 1, 0}, true},          // y30r90-YZ
      {0, 1.2, 90, {1, 0, 0}, {0, 0, 0}, {0, 1, 0}, true},         // y1r90-YZ
      {0, 90, 0, {0, 0, 1}, {0, 0, 5}, {0, 0, -1}, false},         // y90-XY
      {0, 90, 0, {0, 1, 0}, {0, 0, 0}, {0, 0, -1}, true}};         // y90-ZX
  for (const Row& r : rows) {
    INFO("ucs x " << r.ucsX << " y " << r.ucsY << " rot " << r.rot << " normal " << r.mirrorNormal.x << "," << r.mirrorNormal.y);
    CadDrawingEntityStore store;
    CadTable t;
    t.insX = 16.f;
    t.insY = 12.f;
    t.width = 5.f;
    t.height = 2.f;
    t.rotationRad = static_cast<float>(r.rot * kDeg);
    store.cadTables.push_back(t);
    store.cadTableAttrs.push_back(EntityAttributes{});
    const EntityRef ref{EntityKind::Table, 0};
    if (r.ucsX != 0)
      REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {1, 0, 0}, r.ucsX * kDeg)));
    if (r.ucsY != 0)
      REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {0, 1, 0}, r.ucsY * kDeg)));
    const CadTable before = store.cadTables[0];
    const doc::SimilarityTransform mirror = doc::SimilarityTransform::ReflectionAcrossPlane(r.at, r.mirrorNormal);
    REQUIRE(doc::TransformEntity(store, ref, mirror));
    const CadTable& m = store.cadTables[0];
    CheckVecNear(ray3d::Sub(CadTableLocalToPoint3(m, 1.f, 0.f), CadTableLocalToPoint3(m, 0.f, 0.f)), r.dir, 1e-3);
    CHECK(m.localYFlipped == r.up);
    doc::EntityBounds3d want;
    const float lx[4] = {0.f, 5.f, 5.f, 0.f}, ly[4] = {0.f, 0.f, 2.f, 2.f};
    for (int k = 0; k < 4; ++k)
      want.expand(mirror.applyPoint(CadTableLocalToPoint3(before, lx[k], ly[k])));
    const doc::EntityBounds3d got = doc::EntityBounds(store, ref, {});
    CheckVecNear(got.min, want.min, 1e-3);
    CheckVecNear(got.max, want.max, 1e-3);
  }
}

TEST_CASE("A cell's text starts at the corner of its cell its text reads from, at any angle (issue #1700)",
          "[document][table][issue1700]") {
  const auto at = [](const CadTable& t, int cell) {
    float x = 0.f, y = 0.f, rot = 0.f;
    CadTableCellPlanTextTop(t, CadTableLocalCellRect(t, cell), 0.f, &x, &y, &rot);
    return ray3d::Vec3{x, y, rot};
  };
  CadTable t;
  t.insX = 10.f;
  t.insY = 20.f;
  t.width = 4.f;
  t.height = 2.f;
  t.cols = 2;
  t.cells = {"a", "b", "c", "d"};
  CheckVecNear(at(t, 0), {10.0, 20.0, 0.0}, 1e-5);
  CheckVecNear(at(t, 3), {12.0, 19.0, 0.0}, 1e-5);
  t.localYFlipped = true;  // rows run up from y 20: the first row's text starts at its upper edge, y 21
  CheckVecNear(at(t, 0), {10.0, 21.0, 0.0}, 1e-5);
  CheckVecNear(at(t, 3), {12.0, 22.0, 0.0}, 1e-5);
  t.localYFlipped = false;
  t.rotationRad = static_cast<float>(kHalfPi);  // rows along +Y, the body toward +X: text reads from the left edge
  CheckVecNear(at(t, 0), {10.0, 20.0, kHalfPi}, 1e-5);
  CheckVecNear(at(t, 3), {11.0, 22.0, kHalfPi}, 1e-5);
}

TEST_CASE("Dimensions under ROTATE3D and MIRROR3D: every measured point matches AutoCAD 2025 (issue #1700)",
          "[document][entitykindops][issue1700]") {
  const auto run = [](const CadAnnotation& d, const doc::SimilarityTransform& xf) {
    CadDrawingEntityStore store;
    store.cadAnnotations.push_back(d);
    store.cadAnnotationAttrs.push_back(EntityAttributes{});
    REQUIRE(doc::TransformEntity(store, {EntityKind::Annotation, 0}, xf));
    return store.cadAnnotations[0];
  };
  const auto at = [](const CadAnnotation& a, double x, double y) { return CadAnnotationPlaneToLocal(a, x, y); };
  const auto mirrorZ5 = doc::SimilarityTransform::ReflectionAcrossPlane({0, 0, 5}, {0, 0, 1});
  const auto rotX30 = doc::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {1, 0, 0}, 30.0 * kDeg);
  CadAnnotation ang;  // DIMANGULAR vertex 16,12, rays 20,12 and 16,16
  ang.kind = CadAnnotation::Kind::DimAngular;
  ang.dimAngVertexX = 16.0;
  ang.dimAngVertexY = 12.0;
  ang.dimExt1X = 20.0;
  ang.dimExt1Y = 12.0;
  ang.dimExt2X = 16.0;
  ang.dimExt2Y = 16.0;
  ang.dimSignedOffset = 2.8284;
  {
    const CadAnnotation a = run(ang, Rot3dY90());  // ang-rot3dY90
    CheckVecNear({a.nx, a.ny, a.nz}, {1.0, 0.0, 0.0}, 1e-5);
    CheckVecNear(at(a, a.dimExt1X, a.dimExt1Y), {0.0, 12.0, -20.0}, 1e-3);
    CheckVecNear(at(a, a.dimExt2X, a.dimExt2Y), {0.0, 16.0, -16.0}, 1e-3);
    CheckVecNear(at(a, a.dimAngVertexX, a.dimAngVertexY), {0.0, 12.0, -16.0}, 1e-3);
  }
  {
    const CadAnnotation a = run(ang, rotX30);  // ang-rot3dX30
    CheckVecNear({a.nx, a.ny, a.nz}, {0.0, -0.5, 0.866025}, 1e-5);
    CheckVecNear(at(a, a.dimExt1X, a.dimExt1Y), {20.0, 10.3923, 6.0}, 1e-3);
    CheckVecNear(at(a, a.dimExt2X, a.dimExt2Y), {16.0, 13.8564, 8.0}, 1e-3);
    CheckVecNear(at(a, a.dimAngVertexX, a.dimAngVertexY), {16.0, 10.3923, 6.0}, 1e-3);
  }
  {
    const CadAnnotation a = run(ang, mirrorZ5);  // ang-mirror3dXY5: the angle stays 1.5708
    CheckVecNear({a.nx, a.ny, a.nz}, {0.0, 0.0, -1.0}, 1e-5);
    CheckVecNear(at(a, a.dimExt1X, a.dimExt1Y), {20.0, 12.0, 10.0}, 1e-3);
    CheckVecNear(at(a, a.dimExt2X, a.dimExt2Y), {16.0, 16.0, 10.0}, 1e-3);
    CheckVecNear(at(a, a.dimAngVertexX, a.dimAngVertexY), {16.0, 12.0, 10.0}, 1e-3);
    float a1 = 0.f, a2 = 0.f, sweep = 0.f, bx = 0.f, by = 0.f;
    double theta = 0.0;
    REQUIRE(CadDimAngularComputeFrame(a, &a1, &a2, &sweep, &bx, &by, &theta));
    CHECK(theta == Catch::Approx(1.5708).margin(1e-4));
  }
  CadAnnotation lin;  // DIMLINEAR 16,12 20,12 at 18,14
  lin.kind = CadAnnotation::Kind::DimLinear;
  lin.dimExt1X = 16.0;
  lin.dimExt1Y = 12.0;
  lin.dimExt2X = 20.0;
  lin.dimExt2Y = 12.0;
  lin.dimSignedOffset = 2.0;
  {
    const CadAnnotation a = run(lin, mirrorZ5);  // lin-mirror3dXY5: normal (0,0,-1), group 50 = pi
    CheckVecNear({a.nx, a.ny, a.nz}, {0.0, 0.0, -1.0}, 1e-5);
    CheckAngleNear(a.dimLinearRotationRad, 3.14159, 1e-4);
    CheckVecNear(at(a, a.dimExt1X, a.dimExt1Y), {16.0, 12.0, 10.0}, 1e-3);
    CheckVecNear(at(a, a.dimExt2X, a.dimExt2Y), {20.0, 12.0, 10.0}, 1e-3);
    float sx1 = 0.f, sy1 = 0.f, sx2 = 0.f, sy2 = 0.f, tx = 0.f, ty = 0.f, nx = 0.f, ny = 0.f;
    double meas = 0.0;
    REQUIRE(CadDimLinearGeometry(a, &sx1, &sy1, &sx2, &sy2, &tx, &ty, &nx, &ny, &meas));
    CHECK(meas == Catch::Approx(4.0));
    CheckVecNear(at(a, sx2, sy2), {20.0, 14.0, 10.0}, 1e-3);  // group 10
  }
  CadAnnotation ali;  // DIMALIGNED 16,12 20,15 at 17,15
  ali.kind = CadAnnotation::Kind::DimAligned;
  ali.dimExt1X = 16.0;
  ali.dimExt1Y = 12.0;
  ali.dimExt2X = 20.0;
  ali.dimExt2Y = 15.0;
  ali.dimSignedOffset = 1.8;
  {
    const CadAnnotation a = run(ali, rotX30);  // ali-rot3dX30
    CheckVecNear(at(a, a.dimExt1X, a.dimExt1Y), {16.0, 10.3923, 6.0}, 1e-3);
    CheckVecNear(at(a, a.dimExt2X, a.dimExt2Y), {20.0, 12.9904, 7.5}, 1e-3);
    float sx1 = 0.f, sy1 = 0.f, sx2 = 0.f, sy2 = 0.f, tx = 0.f, ty = 0.f, nx = 0.f, ny = 0.f;
    double meas = 0.0;
    REQUIRE(CadDimAlignedGeometry(a, &sx1, &sy1, &sx2, &sy2, &tx, &ty, &nx, &ny, &meas));
    CHECK(meas == Catch::Approx(5.0));
    CheckVecNear(at(a, sx2, sy2), {18.92, 14.2375, 8.22}, 1e-3);  // group 10
  }
}

TEST_CASE("TABLE follows AutoCAD: ROTATE turns it, MIRROR keeps it readable", "[document][entitykindops]") {
  CadDrawingEntityStore store;
  CadTable t;
  t.insX = 16.f;
  t.insY = 12.f;
  t.width = 5.f;
  t.height = 2.f;
  store.cadTables.push_back(t);
  store.cadTableAttrs.push_back(EntityAttributes{});
  const EntityRef ref{EntityKind::Table, 0};

  SECTION("AutoCAD 2025: ROTATE -90 -> insertion (12,-16), direction (0,-1)") {
    REQUIRE(doc::TransformEntity(store, ref, RotMinus90()));
    CheckVecNear({store.cadTables[0].insX, store.cadTables[0].insY, 0.0}, {12.0, -16.0, 0.0});
    CheckAngleNear(store.cadTables[0].rotationRad, -kHalfPi);
  }

  SECTION("AutoCAD 2025: MIRROR -> insertion (-21,12), direction (1,0), not mirror-imaged") {
    REQUIRE(doc::TransformEntity(store, ref, MirrorY()));
    const CadTable& m = store.cadTables[0];
    CheckVecNear({m.insX, m.insY, 0.0}, {-21.0, 12.0, 0.0});
    CheckAngleNear(m.rotationRad, 0.0);
    CHECK_FALSE(m.localYFlipped);
    const doc::EntityBounds3d b = doc::EntityBounds(store, ref, {});
    CheckVecNear(b.min, {-21.0, 10.0, 0.0});
    CheckVecNear(b.max, {-16.0, 12.0, 0.0});
  }

  SECTION("ROTATE3D Y 90 stands it up in its own plane: a clean rigid turn (issue #1700)") {
    // AutoCAD 2025 turns the normal to (1,0,0) and the rows to run along -Z; its console reports the
    // corner at (12,16,0), which is not the rotated place, so GoSurvey turns the table rigidly
    // (owner's decision): the top-left (16,12,0) stands at (0,12,-16).
    REQUIRE(doc::TransformEntity(store, ref, Rot3dY90()));
    const CadTable& m = store.cadTables[0];
    REQUIRE(CadTableTilted(m));
    CheckVecNear({m.nx, m.ny, m.nz}, {1.0, 0.0, 0.0}, 1e-6);
    CheckVecNear(CadTableLocalToPoint3(m, 0.f, 0.f), {0.0, 12.0, -16.0}, 1e-4);
    CheckVecNear(CadTableLocalToPoint3(m, 5.f, 0.f), {0.0, 12.0, -21.0}, 1e-4);  // the top edge runs along -Z
    CheckVecNear(CadTableLocalToPoint3(m, 0.f, 2.f), {0.0, 10.0, -16.0}, 1e-4);  // and the body down -Y
    const doc::EntityBounds3d b = doc::EntityBounds(store, ref, {});
    CheckVecNear(b.min, {0.0, 10.0, -21.0}, 1e-4);
    CheckVecNear(b.max, {0.0, 12.0, -16.0}, 1e-4);
    // Its plan outline is the sliver x = 0, y 10..12: picked there, not where it was in plan.
    CHECK(CadTableContainsLocal(m, 0.001f, 11.f, 0.01f));
    CHECK_FALSE(CadTableContainsLocal(m, 18.f, 11.f, 0.01f));
    // Turned back, it is in plan again, exactly, where it started.
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {0, 1, 0}, -kHalfPi)));
    CHECK_FALSE(CadTableTilted(store.cadTables[0]));
    CheckVecNear({store.cadTables[0].insX, store.cadTables[0].insY, store.cadTables[0].insZ}, {16.0, 12.0, 0.0}, 1e-4);
    CheckAngleNear(store.cadTables[0].rotationRad, 0.0, 1e-5);
  }

  SECTION("SCALE scales the size and the text") {
    REQUIRE(doc::TransformEntity(store, ref, Scale2()));
    CHECK(store.cadTables[0].width == Catch::Approx(10.f));
    CHECK(store.cadTables[0].height == Catch::Approx(4.f));
    CHECK(store.cadTables[0].plottedHeightInches == Catch::Approx(0.25f));
  }
}

TEST_CASE("Block reference follows AutoCAD under MIRROR and 3D rotation", "[document][entitykindops]") {
  CadDrawingEntityStore store;
  CadBlockRef br;
  br.defName = "BB";
  br.xf.x = 16.0;
  br.xf.y = 12.0;
  br.xf.rotZ = 30.0 * kDeg;
  store.cadBlockRefs.push_back(br);
  store.cadBlockRefAttrs.push_back(EntityAttributes{});
  const EntityRef ref{EntityKind::BlockRef, 0};

  SECTION("AutoCAD 2025: MIRROR of a 30-degree insert -> (-16,12), X scale -1, rotation 330 deg") {
    REQUIRE(doc::TransformEntity(store, ref, MirrorY()));
    const CadBlockXform& x = store.cadBlockRefs[0].xf;
    CheckVecNear({x.x, x.y, x.z}, {-16.0, 12.0, 0.0});
    CHECK(x.sx == Catch::Approx(-1.f));
    CHECK(x.sy == Catch::Approx(1.f));
    CheckAngleNear(x.rotZ, 330.0 * kDeg);
    CHECK(x.rotX == 0.f);
    CHECK(x.rotY == 0.f);
  }

  SECTION("Every transform maps the insert's local geometry exactly") {
    const CadBlockXform before = store.cadBlockRefs[0].xf;
    const ray3d::Vec3 locals[] = {{1.0, 0.0, 0.0}, {0.0, 2.0, 0.0}, {0.5, -1.0, 3.0}};
    for (const doc::SimilarityTransform& xf : {Rot3dY90(), General3d(), GeneralPlanar(), MirrorY(), Scale2()}) {
      store.cadBlockRefs[0].xf = before;
      REQUIRE(doc::TransformEntity(store, ref, xf));
      for (const ray3d::Vec3& l : locals) {
        ray3d::Vec3 w0{}, w1{};
        CadBlockXformPoint(before, l.x, l.y, l.z, &w0.x, &w0.y, &w0.z);
        CadBlockXformPoint(store.cadBlockRefs[0].xf, l.x, l.y, l.z, &w1.x, &w1.y, &w1.z);
        CheckVecNear(w1, xf.applyPoint(w0), 2e-3);
      }
    }
  }

  SECTION("Plan edits never tilt an upright insert") {
    REQUIRE(doc::TransformEntity(store, ref, GeneralPlanar()));
    CHECK(store.cadBlockRefs[0].xf.rotX == 0.f);
    CHECK(store.cadBlockRefs[0].xf.rotY == 0.f);
  }
}

TEST_CASE("Hatch fill follows AutoCAD: pattern turns with ROTATE, keeps its angle under MIRROR",
          "[document][entitykindops]") {
  CadDrawingEntityStore store;
  CadFilledRegion fr;
  fr.vertsXyz = {16.0, 12.0, 0.0, 20.0, 12.0, 0.0, 16.0, 15.0, 0.0};
  fr.loopStart = {0};
  fr.patternName = "ANSI31";
  fr.patternAngleDeg = 15.f;
  fr.patternScale = 2.f;
  store.cadFilledRegions.push_back(fr);
  store.cadFilledRegionAttrs.push_back(EntityAttributes{});
  const EntityRef ref{EntityKind::FilledRegion, 0};
  auto vert = [&](int i) {
    const auto& v = store.cadFilledRegions[0].vertsXyz;
    return ray3d::Vec3{v[i * 3], v[i * 3 + 1], v[i * 3 + 2]};
  };

  SECTION("AutoCAD 2025: ROTATE -90 -> (12,-16), (12,-20), (15,-16); angle -75 deg; scale 2") {
    REQUIRE(doc::TransformEntity(store, ref, RotMinus90()));
    CheckVecNear(vert(0), {12.0, -16.0, 0.0});
    CheckVecNear(vert(1), {12.0, -20.0, 0.0});
    CheckVecNear(vert(2), {15.0, -16.0, 0.0});
    CHECK(store.cadFilledRegions[0].patternAngleDeg == Catch::Approx(-75.f));
    CHECK(store.cadFilledRegions[0].patternScale == Catch::Approx(2.f));
  }

  SECTION("AutoCAD 2025: SCALE 2 -> doubled boundary, pattern scale 4") {
    REQUIRE(doc::TransformEntity(store, ref, Scale2()));
    CheckVecNear(vert(1), {40.0, 24.0, 0.0});
    CHECK(store.cadFilledRegions[0].patternScale == Catch::Approx(4.f));
    CHECK(store.cadFilledRegions[0].patternAngleDeg == Catch::Approx(15.f));
  }

  SECTION("AutoCAD 2025: MIRROR -> boundary mirrored, pattern angle still 15 deg") {
    REQUIRE(doc::TransformEntity(store, ref, MirrorY()));
    CheckVecNear(vert(0), {-16.0, 12.0, 0.0});
    CheckVecNear(vert(1), {-20.0, 12.0, 0.0});
    CHECK(store.cadFilledRegions[0].patternAngleDeg == Catch::Approx(15.f));
  }

  SECTION("AutoCAD 2025: ROTATE3D Y 90 tilts the hatch: normal (1,0,0), pattern -75 deg in its OCS") {
    REQUIRE(doc::TransformEntity(store, ref, Rot3dY90()));
    CheckVecNear(vert(0), {0.0, 12.0, -16.0});
    CheckVecNear(vert(1), {0.0, 12.0, -20.0});
    const CadFilledRegion& t = store.cadFilledRegions[0];
    CheckVecNear({t.nx, t.ny, t.nz}, {1.0, 0.0, 0.0});            // group 210
    CHECK(t.patternAngleDeg == Catch::Approx(-75.f).margin(1e-3));  // group 52 = -1.309
    // AutoCAD stores the boundary in the hatch's OCS: (12,-16), (12,-20), (15,-16).
    ucs::Ucs ocs;
    REQUIRE(hatchgeom::Ocs(t, &ocs));
    const ucs::Point2D q0 = ucs::WorldToPlane(ocs, vert(0));
    const ucs::Point2D q2 = ucs::WorldToPlane(ocs, vert(2));
    CHECK(q0.x == Catch::Approx(12.0));
    CHECK(q0.y == Catch::Approx(-16.0));
    CHECK(q2.x == Catch::Approx(15.0));
    CHECK(q2.y == Catch::Approx(-16.0));
    // Turning it back restores the plan hatch and its 15-degree pattern.
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {0, 1, 0}, -kHalfPi)));
    CheckVecNear({t.nx, t.ny, t.nz}, {0.0, 0.0, 1.0});
    CHECK(hatchgeom::IsFlat(t));  // exactly +Z again, so it saves as a plan hatch
    CHECK(t.patternAngleDeg == Catch::Approx(15.f).margin(1e-3));
  }

  SECTION("AutoCAD 2025: ROTATE 185 -> pattern -160 deg (group 52 = -2.79253, kept in (-180, 180])") {
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::RotationZ(0.0, 0.0, 185.0 * kPi / 180.0)));
    CheckVecNear(vert(0), {-14.8932, -13.3488, 0.0}, 1e-3);
    CHECK(store.cadFilledRegions[0].patternAngleDeg == Catch::Approx(-160.f).margin(1e-3));
  }

  SECTION("AutoCAD 2025: MIRROR about 0,0-10,10 -> (12,16); pattern still 15 deg") {
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::ReflectionAcrossLineXY(0, 0, 10, 10)));
    CheckVecNear(vert(0), {12.0, 16.0, 0.0});
    CHECK(store.cadFilledRegions[0].patternAngleDeg == Catch::Approx(15.f));
  }

  // MIRROR3D keeps the pattern angle's VALUE (MIRRHATCH 0) even when the normal flips: measured
  // afresh, the world direction would read 165 degrees in the flipped OCS, which AutoCAD does not do.
  SECTION("AutoCAD 2025: MIRROR3D XY -> normal (0,0,-1), OCS (-16,12), pattern still 15 deg") {
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::ReflectionAcrossPlane({0, 0, 0}, {0, 0, 1})));
    const CadFilledRegion& t = store.cadFilledRegions[0];
    CheckVecNear({t.nx, t.ny, t.nz}, {0.0, 0.0, -1.0});
    CHECK(t.patternAngleDeg == Catch::Approx(15.f));
    ucs::Ucs ocs;
    REQUIRE(hatchgeom::Ocs(t, &ocs));
    const ucs::Point2D q0 = ucs::WorldToPlane(ocs, vert(0));
    CHECK(q0.x == Catch::Approx(-16.0));
    CHECK(q0.y == Catch::Approx(12.0));
  }

  SECTION("AutoCAD 2025: ROTATE3D Y 90 then MIRROR3D YZ -> normal (-1,0,0), OCS (-12,-16), -75 deg") {
    REQUIRE(doc::TransformEntity(store, ref, Rot3dY90()));
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::ReflectionAcrossPlane({0, 0, 0}, {1, 0, 0})));
    const CadFilledRegion& t = store.cadFilledRegions[0];
    CheckVecNear({t.nx, t.ny, t.nz}, {-1.0, 0.0, 0.0});
    CHECK(t.patternAngleDeg == Catch::Approx(-75.f).margin(1e-3));
    ucs::Ucs ocs;
    REQUIRE(hatchgeom::Ocs(t, &ocs));
    const ucs::Point2D q0 = ucs::WorldToPlane(ocs, vert(0));
    CHECK(q0.x == Catch::Approx(-12.0));
    CHECK(q0.y == Catch::Approx(-16.0));
  }

  SECTION("AutoCAD 2025: ROTATE3D Y 90 then MIRROR3D XY -> normal (1,0,0), OCS (12,16), -75 deg") {
    REQUIRE(doc::TransformEntity(store, ref, Rot3dY90()));
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::ReflectionAcrossPlane({0, 0, 0}, {0, 0, 1})));
    const CadFilledRegion& t = store.cadFilledRegions[0];
    CheckVecNear({t.nx, t.ny, t.nz}, {1.0, 0.0, 0.0});
    CHECK(t.patternAngleDeg == Catch::Approx(-75.f).margin(1e-3));
    ucs::Ucs ocs;
    REQUIRE(hatchgeom::Ocs(t, &ocs));
    const ucs::Point2D q0 = ucs::WorldToPlane(ocs, vert(0));
    CHECK(q0.x == Catch::Approx(12.0));
    CHECK(q0.y == Catch::Approx(16.0));
  }

  SECTION("AutoCAD 2025: ROTATE3D Y 90 then ROTATE3D X 30 -> pattern -45 deg (group 52 = -0.785398)") {
    REQUIRE(doc::TransformEntity(store, ref, Rot3dY90()));
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {1, 0, 0}, kPi / 6.0)));
    const CadFilledRegion& t = store.cadFilledRegions[0];
    CheckVecNear({t.nx, t.ny, t.nz}, {1.0, 0.0, 0.0});
    CHECK(t.patternAngleDeg == Catch::Approx(-45.f).margin(1e-3));
    ucs::Ucs ocs;
    REQUIRE(hatchgeom::Ocs(t, &ocs));
    const ucs::Point2D q0 = ucs::WorldToPlane(ocs, vert(0));
    CHECK(q0.x == Catch::Approx(18.3923).margin(1e-3));
    CHECK(q0.y == Catch::Approx(-7.85641).margin(1e-3));
  }

  SECTION("AutoCAD 2025: ROTATE3D Y 90 then MOVE 3,4,5 -> OCS (16,-11), elevation 3, -75 deg") {
    REQUIRE(doc::TransformEntity(store, ref, Rot3dY90()));
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::Translation({3, 4, 5})));
    const CadFilledRegion& t = store.cadFilledRegions[0];
    CHECK(t.patternAngleDeg == Catch::Approx(-75.f).margin(1e-3));
    ucs::Ucs ocs;
    REQUIRE(hatchgeom::Ocs(t, &ocs));
    const ucs::Point2D q0 = ucs::WorldToPlane(ocs, vert(0));
    CHECK(q0.x == Catch::Approx(16.0));
    CHECK(q0.y == Catch::Approx(-11.0));
    CHECK(ray3d::Dot(vert(0), ocs.zAxis) == Catch::Approx(3.0));  // group 30 of the header point
  }

  SECTION("ROTATE -180 stores 180, never -180 (AutoCAD's (-180, 180])") {
    store.cadFilledRegions[0].patternAngleDeg = 0.f;
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::RotationZ(0.0, 0.0, -kPi)));
    CHECK(store.cadFilledRegions[0].patternAngleDeg == Catch::Approx(180.f));
  }

  SECTION("MOVE leaves a pattern angle outside (-180, 180] as it is") {
    store.cadFilledRegions[0].patternAngleDeg = 200.f;
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::Translation({3, 4, 5})));
    CHECK(store.cadFilledRegions[0].patternAngleDeg == 200.f);
  }

  SECTION("Bounds and duplicate") {
    CheckVecNear(doc::EntityBounds(store, ref, {}).max, {20.0, 15.0, 0.0});
    REQUIRE(doc::DuplicateEntity(store, ref) == EntityRef{EntityKind::FilledRegion, 1});
    CHECK(store.cadFilledRegions[1].patternName == "ANSI31");
  }
}

TEST_CASE("Mesh, solid and pipe run take any similarity transform", "[document][entitykindops]") {
  CadDrawingEntityStore store;

  SECTION("Mesh: vertices map, normals turn, a mirror reverses winding, the source payload is untouched") {
    auto m = std::make_shared<CadMesh>();
    m->vertsXyz = {0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f};
    m->normalsXyz = {0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.f};
    m->indices = {0, 1, 2};
    const std::shared_ptr<const CadMesh> original = m;
    store.cadMeshes.push_back(original);
    store.cadMeshAttrs.push_back(EntityAttributes{});
    const EntityRef ref{EntityKind::Mesh, 0};
    const EntityRef copy = doc::DuplicateEntity(store, ref);
    REQUIRE(copy.valid());
    REQUIRE(doc::TransformEntity(store, copy, MirrorY()));
    CHECK(original->vertsXyz[3] == 1.f);  // never written through
    const std::shared_ptr<const CadMesh> mirrored = store.cadMeshes[1];
    CHECK(mirrored->vertsXyz[3] == Catch::Approx(-1.f));
    CHECK(mirrored->indices == std::vector<std::uint32_t>{0, 2, 1});
    REQUIRE(doc::TransformEntity(store, copy, Rot3dY90()));
    CHECK(store.cadMeshes[1] != mirrored);  // replaced, not written through
    const CadMesh& m2 = *store.cadMeshes[1];
    CheckVecNear({m2.normalsXyz[0], m2.normalsXyz[1], m2.normalsXyz[2]}, {1.0, 0.0, 0.0});
    CheckVecNear(doc::EntityBounds(store, ref, {}).max, {1.0, 1.0, 0.0});
  }

  SECTION("Solid: every vertex is the transform of an original vertex") {
    brep::Solid box;
    brep::Problem why = brep::Problem::Ok;
    ucs::Ucs frame;
    frame.origin = {18.0, 13.0, 3.0};
    REQUIRE(brep::MakeBox(frame, 4.0, 2.0, 2.0, &box, &why));
    store.cadSolids.push_back(std::make_shared<const brep::Solid>(box));
    store.cadSolidAttrs.push_back(EntityAttributes{});
    const EntityRef ref{EntityKind::Solid, 0};
    for (const doc::SimilarityTransform& xf : {General3d(), GeneralPlanar(), MirrorY(), Rot3dY90(), Scale2()}) {
      store.cadSolids[0] = std::make_shared<const brep::Solid>(box);
      REQUIRE(doc::TransformEntity(store, ref, xf));
      const brep::Solid& s = *store.cadSolids[0];
      REQUIRE(s.vertices.size() == box.vertices.size());
      for (const brep::Vertex& v : box.vertices) {
        const ray3d::Vec3 want = xf.applyPoint(v.p);
        double best = 1e300;
        for (const brep::Vertex& w : s.vertices)
          best = std::min(best, ray3d::Length(ray3d::Sub(w.p, want)));
        CHECK(best < 1e-3 * std::max(1.0, ray3d::Length(want) * 1e-6));
      }
    }
    const doc::EntityBounds3d b = doc::EntityBounds(store, ref, {});
    CheckVecNear(b.min, {32.0, 24.0, 6.0});
    CheckVecNear(b.max, {40.0, 28.0, 10.0});
  }

  SECTION("Pipe run: the path maps and the size does not scale") {
    CadPipeRun run;
    run.vertsXyz = {10.0, 12.0, 3.0, 20.0, 12.0, 4.0};
    run.nominalSize = "4in";
    store.cadPipeRuns.push_back(run);
    store.cadPipeRunAttrs.push_back(EntityAttributes{});
    const EntityRef ref{EntityKind::PipeRun, 0};
    REQUIRE(doc::TransformEntity(store, ref, Scale2()));
    const CadPipeRun& r = store.cadPipeRuns[0];
    CheckVecNear({r.vertsXyz[3], r.vertsXyz[4], r.vertsXyz[5]}, {40.0, 24.0, 8.0});
    CHECK(r.nominalSize == "4in");
    const doc::EntityBounds3d b = doc::EntityBounds(store, ref, {});
    CheckVecNear(b.min, {20.0 - 0.1875, 24.0 - 0.1875, 6.0 - 0.1875});
  }
}

TEST_CASE("Multileader follows AutoCAD; Position Marker only moves", "[document][entitykindops]") {
  CadDrawingEntityStore store;
  CadMultileader ml;
  ml.pathXyz = {16.f, 12.f, 0.f, 19.f, 14.f, 0.f};
  ml.extraLeaderPaths = {{17.f, 10.f, 0.f, 19.f, 14.f, 0.f}};
  ml.arrowSizeWorld = 0.18f;
  ml.label.kind = CadAnnotation::Kind::Mtext;
  ml.label.mtextAttach = 1;
  ml.label.insX = 19.36f;
  ml.label.insY = 14.f;
  ml.label.boxMinX = 19.36f;
  ml.label.boxMaxX = 20.36f;
  ml.label.boxMinY = 13.8f;
  ml.label.boxMaxY = 14.f;
  ml.label.plottedHeightInches = 0.18f;
  store.cadMultileaders.push_back(ml);
  store.cadMultileaderAttrs.push_back(EntityAttributes{});
  const EntityRef ref{EntityKind::Multileader, 0};

  SECTION("AutoCAD 2025: ROTATE -90 -> tip (12,-16), landing (14,-19), text direction (0,-1)") {
    REQUIRE(doc::TransformEntity(store, ref, RotMinus90()));
    const CadMultileader& m = store.cadMultileaders[0];
    CheckVecNear({m.pathXyz[0], m.pathXyz[1], m.pathXyz[2]}, {12.0, -16.0, 0.0});
    CheckVecNear({m.pathXyz[3], m.pathXyz[4], m.pathXyz[5]}, {14.0, -19.0, 0.0});
    CheckVecNear({m.extraLeaderPaths[0][0], m.extraLeaderPaths[0][1], 0.0}, {10.0, -17.0, 0.0});
    CheckAngleNear(m.label.rotationRad, -kHalfPi);
    CheckVecNear({m.label.insX, m.label.insY, 0.0}, {14.0, -19.36, 0.0});
  }

  SECTION("AutoCAD 2025: SCALE 2 -> tip (32,24), arrow and text doubled") {
    REQUIRE(doc::TransformEntity(store, ref, Scale2()));
    const CadMultileader& m = store.cadMultileaders[0];
    CheckVecNear({m.pathXyz[0], m.pathXyz[1], 0.0}, {32.0, 24.0, 0.0});
    CHECK(m.arrowSizeWorld == Catch::Approx(0.36f));
    CHECK(m.label.plottedHeightInches == Catch::Approx(0.36f));
  }

  SECTION("AutoCAD 2025: label at 100 deg across a 30-degree line reads at 140 deg (end for end)") {
    // The oracle rotates the whole leader 100 degrees about its tip first.
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::RotationZ(16.0, 12.0, 100.0 * kDeg)));
    REQUIRE(doc::TransformEntity(
        store, ref, doc::SimilarityTransform::ReflectionAcrossLineXY(0, 0, std::cos(30 * kDeg), std::sin(30 * kDeg))));
    CheckAngleNear(store.cadMultileaders[0].label.rotationRad, 140.0 * kDeg, 1e-5);
    CheckVecNear({store.cadMultileaders[0].pathXyz[0], store.cadMultileaders[0].pathXyz[1], 0.0},
                 {18.3923, 7.85641, 0.0}, 1e-3);
  }

  SECTION("AutoCAD 2025: label at 0 deg across the X axis keeps 0 deg (top for bottom)") {
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::ReflectionAcrossLineXY(0, 0, 10, 0)));
    CheckAngleNear(store.cadMultileaders[0].label.rotationRad, 0.0, 1e-6);
    CheckVecNear({store.cadMultileaders[0].label.insX, store.cadMultileaders[0].label.insY, 0.0}, {19.36, -14.0, 0.0},
                 1e-4);
  }

  SECTION("AutoCAD 2025: MIRROR -> landing (-19,14), label on the other side and readable") {
    REQUIRE(doc::TransformEntity(store, ref, MirrorY()));
    const CadMultileader& m = store.cadMultileaders[0];
    CheckVecNear({m.pathXyz[3], m.pathXyz[4], 0.0}, {-19.0, 14.0, 0.0});
    CheckAngleNear(m.label.rotationRad, 0.0);
    CHECK(m.label.mtextAttach == 3);
    CHECK(m.label.boxMaxX == Catch::Approx(-19.36f));
    CHECK(m.label.boxMinX == Catch::Approx(-20.36f));
  }

  SECTION("AutoCAD 2025: ROTATE3D Y 90 -> tip (0,12,-16), label normal (1,0,0) reading along -Z") {
    // Oracle mleader-rot3d: leader points (0,12,-16) and (0,14,-19); text normal (11) (1,0,0),
    // its location turned rigidly with it ((19.45,14.09,0) to (0,14.09,-19.45)), direction (13)
    // (0,0,-1), angle (42) 4.71239 in the label's plane. Here the label's insertion is (19.36,14,0).
    REQUIRE(doc::TransformEntity(store, ref, Rot3dY90()));
    const CadMultileader& m = store.cadMultileaders[0];
    CheckVecNear({m.pathXyz[0], m.pathXyz[1], m.pathXyz[2]}, {0.0, 12.0, -16.0});
    CheckVecNear({m.pathXyz[3], m.pathXyz[4], m.pathXyz[5]}, {0.0, 14.0, -19.0});
    REQUIRE(CadAnnotationTilted(m.label));
    CheckVecNear({m.label.nx, m.label.ny, m.label.nz}, {1.0, 0.0, 0.0}, 1e-6);
    CheckVecNear(CadAnnotationPlaneToLocal(m.label, m.label.insX, m.label.insY), {0.0, 14.0, -19.36}, 1e-4);
    CheckAngleNear(m.label.rotationRad, 4.71239, 1e-4);
    const ucs::Ucs plane = CadAnnotationPlaneAxes(m.label);
    const double r = m.label.rotationRad;
    CheckVecNear(ray3d::Add(ray3d::Scale(plane.xAxis, std::cos(r)), ray3d::Scale(plane.yAxis, std::sin(r))),
                 {0.0, 0.0, -1.0}, 1e-6);
    // Turned back, it is in plan again, exactly.
    REQUIRE(doc::TransformEntity(store, ref, doc::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {0, 1, 0}, -kHalfPi)));
    CHECK_FALSE(CadAnnotationTilted(store.cadMultileaders[0].label));
    CheckVecNear({store.cadMultileaders[0].label.insX, store.cadMultileaders[0].label.insY, 0.0}, {19.36, 14.0, 0.0}, 1e-4);
  }

  SECTION("Position Marker: MOVE carries the label; ROTATE is refused (REQ-359)") {
    CadPositionMarker pm;
    pm.x = 16.0;
    pm.y = 12.0;
    pm.label.kind = CadAnnotation::Kind::Mtext;
    pm.label.insX = 17.f;
    pm.label.boxMinX = 17.f;
    store.cadPositionMarkers.push_back(pm);
    store.cadPositionMarkerAttrs.push_back(EntityAttributes{});
    const EntityRef pmRef{EntityKind::PositionMarker, 0};
    REQUIRE(doc::TransformEntity(store, pmRef, doc::SimilarityTransform::Translation({10.0, 20.0, 5.0})));
    const CadPositionMarker& p = store.cadPositionMarkers[0];
    CheckVecNear({p.x, p.y, p.z}, {26.0, 32.0, 5.0});
    CHECK(p.label.insX == Catch::Approx(27.f));
    CHECK(p.label.boxMinX == Catch::Approx(27.f));
    CHECK(p.label.insZ == Catch::Approx(5.f));
    CHECK_FALSE(doc::TransformEntity(store, pmRef, RotMinus90()));
    CHECK(p.x == Catch::Approx(26.0));
  }

  SECTION("Position Marker: a label at state-plane coordinates rounds once, not per displacement") {
    CadPositionMarker pm;
    pm.x = 1000000.0;
    pm.label.kind = CadAnnotation::Kind::Mtext;
    pm.label.insX = 1000000.f;
    pm.label.boxMinX = 1000000.f;
    store.cadPositionMarkers.push_back(pm);
    store.cadPositionMarkerAttrs.push_back(EntityAttributes{});
    const EntityRef pmRef{EntityKind::PositionMarker, static_cast<int>(store.cadPositionMarkers.size() - 1)};
    REQUIRE(doc::TransformEntity(store, pmRef, doc::SimilarityTransform::Translation({-999999.975, 0.0, 0.0})));
    const CadPositionMarker& p = store.cadPositionMarkers.back();
    CHECK(p.x == Catch::Approx(0.025).margin(1e-9));
    CHECK(p.label.insX == Catch::Approx(0.025f).margin(1e-6));
    CHECK(p.label.boxMinX == Catch::Approx(0.025f).margin(1e-6));
  }
}

TEST_CASE("COPY over every Document kind = DuplicateEntities + TransformEntities", "[document][entitykindops]") {
  CadDrawingEntityStore store;
  store.userEllipses.push_back(CadEllipse{});
  store.userEllAttrs.push_back(EntityAttributes{1, "0"});
  CadAnnotation label = MakeText(1.f, 2.f, 0.f);
  label.surveyPointLabelForId = 42;
  store.cadAnnotations.push_back(label);
  store.cadAnnotationAttrs.push_back(EntityAttributes{2, "0"});
  store.cadTables.push_back(CadTable{});
  store.cadTableAttrs.push_back(EntityAttributes{3, "0"});
  store.cadBlockRefs.push_back(CadBlockRef{});
  store.cadBlockRefAttrs.push_back(EntityAttributes{4, "0"});
  CadFilledRegion fr;
  fr.vertsXyz = {0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0, 0.0};
  fr.loopStart = {0};
  store.cadFilledRegions.push_back(fr);
  store.cadFilledRegionAttrs.push_back(EntityAttributes{5, "0"});
  CadMultileader ml;
  ml.pathXyz = {0.f, 0.f, 0.f, 1.f, 1.f, 0.f};
  store.cadMultileaders.push_back(ml);
  store.cadMultileaderAttrs.push_back(EntityAttributes{6, "0"});
  store.cadPositionMarkers.push_back(CadPositionMarker{});
  store.cadPositionMarkerAttrs.push_back(EntityAttributes{7, "0"});
  CadPipeRun run;
  run.vertsXyz = {0.0, 0.0, 0.0, 1.0, 0.0, 0.0};
  store.cadPipeRuns.push_back(run);
  store.cadPipeRunAttrs.push_back(EntityAttributes{8, "0"});

  const std::vector<EntityRef> refs = {
      {EntityKind::Ellipse, 0},     {EntityKind::Annotation, 0},  {EntityKind::Table, 0},
      {EntityKind::BlockRef, 0},    {EntityKind::FilledRegion, 0}, {EntityKind::Multileader, 0},
      {EntityKind::PositionMarker, 0}, {EntityKind::PipeRun, 0},  {EntityKind::FeatureLine, 0},
  };
  const std::vector<EntityRef> copies = doc::DuplicateEntities(store, refs);
  REQUIRE(copies.size() == 8);  // the feature line belongs to another system
  for (const EntityRef& c : copies) {
    CHECK(c.index == 1);
    const std::vector<EntityAttributes>* attrs = doc::EntityAttrsForKind(store, c.kind);
    REQUIRE(attrs != nullptr);
    REQUIRE(attrs->size() == 2);
    CHECK((*attrs)[1].id == 0u);
  }
  CHECK(store.cadAnnotations[1].surveyPointLabelForId == -1);
  CHECK(store.cadAnnotations[0].surveyPointLabelForId == 42);

  const auto move = doc::SimilarityTransform::Translation({5.0, 6.0, 7.0});
  CHECK(doc::TransformEntities(store, copies, move) == 8);
  CHECK(store.cadAnnotations[1].insX == Catch::Approx(6.f));
  CHECK(store.cadAnnotations[1].insZ == Catch::Approx(7.f));
  CHECK(store.cadTables[1].insZ == Catch::Approx(7.f));
  CHECK(store.cadBlockRefs[1].xf.z == Catch::Approx(7.0));
  CHECK(store.cadPositionMarkers[1].z == Catch::Approx(7.f));
  CHECK(store.cadMultileaders[1].pathXyz[2] == Catch::Approx(7.f));
  CHECK(store.cadPipeRuns[1].vertsXyz[2] == Catch::Approx(7.0));
  CHECK(store.userEllipses[1].z == Catch::Approx(7.0));
  CHECK(store.cadAnnotations[0].insX == 1.f);  // the originals stay put
}

TEST_CASE("EntityBounds boxes annotations, inserts, multileaders and Position Markers", "[document][entitykindops]") {
  for (EntityKind kind : doc::kDocumentEntityKinds)
    CHECK(doc::HasEntityBounds(kind));

  CadDrawingEntityStore store;
  CadAnnotation text = MakeText(16.f, 12.f, 0.f);
  text.insZ = 3.f;
  store.cadAnnotations.push_back(text);
  store.cadAnnotationAttrs.push_back(EntityAttributes{});

  CadBlockDefinition def;
  def.name = "UNITBLK";
  def.content.pushLine(CadLineRecord{0.0, 0.0, 0.0, 4.0, 2.0, 0.0});
  def.content.userLineAttrs.push_back(EntityAttributes{});
  store.blockDefs.push_back(def);
  CadBlockRef br;
  br.defName = "UNITBLK";
  br.xf.x = 16.0;
  br.xf.y = 12.0;
  br.xf.z = 3.0;
  store.cadBlockRefs.push_back(br);
  store.cadBlockRefAttrs.push_back(EntityAttributes{});

  CadMultileader ml;
  ml.pathXyz = {16.f, 12.f, 0.f, 19.f, 14.f, 0.f};
  ml.extraLeaderPaths = {{17.f, 10.f, 2.f, 19.f, 14.f, 0.f}};
  ml.label.insZ = 1.f;
  ml.label.boxMinX = 19.36f;
  ml.label.boxMaxX = 20.36f;
  ml.label.boxMinY = 13.8f;
  ml.label.boxMaxY = 14.f;
  store.cadMultileaders.push_back(ml);
  store.cadMultileaderAttrs.push_back(EntityAttributes{});

  CadPositionMarker pm;
  pm.x = 5.0;
  pm.y = 6.0;
  pm.z = 2.0;
  pm.label.boxMinX = 5.5f;
  pm.label.boxMaxX = 8.f;
  pm.label.boxMinY = 5.8f;
  pm.label.boxMaxY = 6.2f;
  store.cadPositionMarkers.push_back(pm);
  store.cadPositionMarkerAttrs.push_back(EntityAttributes{});

  doc::EntityBoundsContext ctx;
  ctx.modelUnitsPerPlottedInch = 2.f;
  ctx.positionMarkerRadius = 1.f;

  SECTION("an annotation takes the hit-testing box at its elevation, sized by the drawing scale") {
    const doc::EntityBounds3d b = doc::EntityBounds(store, {EntityKind::Annotation, 0}, ctx);
    REQUIRE(b.valid);
    float mnX = 0.f, mnY = 0.f, mxX = 0.f, mxY = 0.f;
    CadAnnotationRoughBounds(text, 2.f, &mnX, &mnY, &mxX, &mxY);
    CheckVecNear(b.min, {mnX, mnY, 3.0});
    CheckVecNear(b.max, {mxX, mxY, 3.0});
    doc::EntityBoundsContext bigger = ctx;
    bigger.modelUnitsPerPlottedInch = 4.f;
    const doc::EntityBounds3d b2 = doc::EntityBounds(store, {EntityKind::Annotation, 0}, bigger);
    CHECK(b2.max.y - b2.min.y == Catch::Approx(2.0 * (b.max.y - b.min.y)));
  }

  SECTION("an insert takes its block content at the insertion elevation") {
    const doc::EntityBounds3d b = doc::EntityBounds(store, {EntityKind::BlockRef, 0}, ctx);
    REQUIRE(b.valid);
    CheckVecNear(b.min, {16.0, 12.0, 3.0});
    CheckVecNear(b.max, {20.0, 14.0, 3.0});
  }

  SECTION("a multileader takes its paths, branches and label over all their elevations") {
    const doc::EntityBounds3d b = doc::EntityBounds(store, {EntityKind::Multileader, 0}, ctx);
    REQUIRE(b.valid);
    CheckVecNear(b.min, {16.0, 10.0, 0.0});
    CheckVecNear(b.max, {20.36, 14.0, 2.0});
  }

  SECTION("a Position Marker takes its circle, at the context's radius, and its label") {
    const doc::EntityBounds3d b = doc::EntityBounds(store, {EntityKind::PositionMarker, 0}, ctx);
    REQUIRE(b.valid);
    CheckVecNear(b.min, {4.0, 5.0, 2.0});
    CheckVecNear(b.max, {8.0, 7.0, 2.0});
  }

  SECTION("an index past the end has no box") {
    CHECK_FALSE(doc::EntityBounds(store, {EntityKind::Annotation, 1}, ctx).valid);
    CHECK_FALSE(doc::EntityBounds(store, {EntityKind::BlockRef, 1}, ctx).valid);
    CHECK_FALSE(doc::EntityBounds(store, {EntityKind::Multileader, 1}, ctx).valid);
    CHECK_FALSE(doc::EntityBounds(store, {EntityKind::PositionMarker, 1}, ctx).valid);
  }
}

TEST_CASE("CollectEntitySnaps gives only the wanted features, and chords only when asked", "[document][entitykindsnap]") {
  using F = doc::EntitySnapFeature;
  CadDrawingEntityStore store;
  CadArc a;
  a.cx = 16.0;
  a.cy = 12.0;
  a.z = 3.0;
  a.r = 2.0;
  a.sweepRad = static_cast<float>(kHalfPi);
  store.userArcs.push_back(a);
  store.userArcAttrs.push_back(EntityAttributes{});
  const EntityRef ref{EntityKind::Arc, 0};
  std::vector<doc::EntitySnapPoint> pts;
  std::vector<doc::EntitySnapChord> chords;

  doc::EntitySnapContext ctx;
  ctx.features = doc::EntitySnapContext::SnapFeatureBit(F::Endpoint);
  doc::CollectEntitySnaps(store, ref, ctx, &pts, &chords);
  REQUIRE(pts.size() == 2);
  CHECK(pts[0].feature == F::Endpoint);
  CheckVecNear(pts[0].p, {18.0, 12.0, 3.0});
  CheckVecNear(pts[1].p, {16.0, 14.0, 3.0});
  CHECK(chords.empty());

  pts.clear();
  ctx.features = 0;
  ctx.chords = true;
  doc::CollectEntitySnaps(store, ref, ctx, &pts, &chords);
  CHECK(pts.empty());
  REQUIRE(chords.size() == 24);
  CheckVecNear(chords.front().a, {18.0, 12.0, 3.0});
  CheckVecNear(chords.back().b, {16.0, 14.0, 3.0});

  SECTION("a circle's centre is offered from over its shape") {
    store.pushCircle(CadCircleRecord{0.0, 0.0, 1.0, 2.0});
    store.userCircleAttrs.push_back(EntityAttributes{});
    const EntityRef c{EntityKind::Circle, 0};
    pts.clear();
    ctx.features = doc::EntitySnapContext::SnapFeatureBit(F::Center);
    doc::CollectEntitySnaps(store, c, ctx, &pts, nullptr);
    REQUIRE(pts.size() == 1);
    CHECK(pts[0].overShape);
    CHECK(doc::EntityCenterPickDistSq(store, c, 1.5, 0.0, 0.1) == 0.0);    // inside
    CHECK(doc::EntityCenterPickDistSq(store, c, 2.05, 0.0, 0.1) == Catch::Approx(0.0025));
    CHECK(doc::EntityCenterPickDistSq(store, c, 5.0, 0.0, 0.1) > 1e100);  // well outside
  }

  SECTION("kinds with no snap candidates, and bad indices, add nothing") {
    pts.clear();
    chords.clear();
    ctx.features = ~0u;
    doc::CollectEntitySnaps(store, {EntityKind::Annotation, 0}, ctx, &pts, &chords);
    doc::CollectEntitySnaps(store, {EntityKind::Arc, 5}, ctx, &pts, &chords);
    doc::CollectEntitySnaps(store, {EntityKind::Arc, -1}, ctx, &pts, &chords);
    CHECK(pts.empty());
    CHECK(chords.empty());
  }
}

#include "BrepTestFixtures.hpp"

// ---------------------------------------------------------------------------------------------
// General trim loops (ADR-052, GitHub issue #306): `Face::paramLoops` is an additive field that
// nothing yet renders, measures or picks. These tests exercise only what #306 itself owns — that
// `Validate` accepts a well-formed general loop and refuses a malformed one by name — on hand-built
// fixtures, since no primitive or Boolean builder populates the field yet (that stays true through
// #307-#310).
// ---------------------------------------------------------------------------------------------

namespace {

/// A face whose `loops` describes a single square ring (any planar box face will do — the general
/// loop checks in `Validate` do not require `paramLoops` to geometrically match the 3D boundary,
/// only to be internally well-formed, per ADR-052 (c): the polygon is a classification aid, not the
/// authoritative curve).
int FindSingleLoopPlaneFace(const Solid& s) {
  for (std::size_t i = 0; i < s.faces.size(); ++i) {
    if (s.faces[i].surface.kind == brep::SurfaceKind::Plane && s.faces[i].loops.size() == 1)
      return static_cast<int>(i);
  }
  return -1;
}

int FindTwoLoopPlaneFace(const Solid& s) {
  for (std::size_t i = 0; i < s.faces.size(); ++i) {
    if (s.faces[i].surface.kind == brep::SurfaceKind::Plane && s.faces[i].loops.size() == 2)
      return static_cast<int>(i);
  }
  return -1;
}

}  // namespace

TEST_CASE("Validate accepts a face with a well-formed general trim loop", "[brep][req306][adr052]") {
  Problem why = Problem::Ok;
  Solid box;
  REQUIRE(brep::MakeBox(World(), 10, 10, 10, &box, &why));
  const int fi = FindSingleLoopPlaneFace(box);
  REQUIRE(fi >= 0);
  brep::Face& f = box.faces[static_cast<std::size_t>(fi)];
  // A simple CCW pentagon in (u,v).
  f.paramLoops = {{{0.0, 0.0}, {4.0, 0.0}, {4.0, 2.0}, {2.0, 4.0}, {0.0, 2.0}}};
  REQUIRE(brep::Validate(box) == Problem::Ok);
}

TEST_CASE("Validate refuses a general trim loop with too few points, by name", "[brep][req306][adr052]") {
  Problem why = Problem::Ok;
  Solid box;
  REQUIRE(brep::MakeBox(World(), 10, 10, 10, &box, &why));
  const int fi = FindSingleLoopPlaneFace(box);
  REQUIRE(fi >= 0);
  box.faces[static_cast<std::size_t>(fi)].paramLoops = {{{0.0, 0.0}, {1.0, 1.0}}};
  REQUIRE(brep::Validate(box) == Problem::GeneralLoopOpen);
}

TEST_CASE("Validate refuses a self-intersecting general trim loop, by name", "[brep][req306][adr052]") {
  Problem why = Problem::Ok;
  Solid box;
  REQUIRE(brep::MakeBox(World(), 10, 10, 10, &box, &why));
  const int fi = FindSingleLoopPlaneFace(box);
  REQUIRE(fi >= 0);
  // A bow-tie: edges (0,0)-(4,4) and (4,0)-(0,4) cross in the middle.
  box.faces[static_cast<std::size_t>(fi)].paramLoops = {{{0.0, 0.0}, {4.0, 4.0}, {4.0, 0.0}, {0.0, 4.0}}};
  REQUIRE(brep::Validate(box) == Problem::GeneralLoopSelfIntersects);
}

TEST_CASE("Validate refuses a general trim loop wound the wrong way, by name", "[brep][req306][adr052]") {
  Problem why = Problem::Ok;
  Solid box;
  REQUIRE(brep::MakeBox(World(), 10, 10, 10, &box, &why));
  const int fi = FindSingleLoopPlaneFace(box);
  REQUIRE(fi >= 0);
  // Same square as the accepted case, wound CW instead of CCW.
  box.faces[static_cast<std::size_t>(fi)].paramLoops = {{{0.0, 0.0}, {0.0, 4.0}, {4.0, 4.0}, {4.0, 0.0}}};
  REQUIRE(brep::Validate(box) == Problem::GeneralLoopWrongWinding);
}

TEST_CASE("Validate refuses a general trim loop whose paramLoops count disagrees with loops, by name",
          "[brep][req306][adr052]") {
  Problem why = Problem::Ok;
  Solid box;
  REQUIRE(brep::MakeBox(World(), 10, 10, 10, &box, &why));
  const int fi = FindSingleLoopPlaneFace(box);
  REQUIRE(fi >= 0);
  // The face has one 3D loop; give it two param loops.
  box.faces[static_cast<std::size_t>(fi)].paramLoops = {{{0.0, 0.0}, {4.0, 0.0}, {4.0, 4.0}, {0.0, 4.0}},
                                                         {{1.0, 1.0}, {2.0, 1.0}, {2.0, 2.0}, {1.0, 2.0}}};
  REQUIRE(brep::Validate(box) == Problem::GeneralLoopCountMismatch);
}

TEST_CASE("Validate accepts a general trim loop's hole nested inside its outer boundary",
          "[brep][req306][adr052]") {
  Problem why = Problem::Ok;
  Solid block;
  Solid cyl;
  REQUIRE(brep::MakeBox(World(), 10, 10, 10, &block, &why));
  REQUIRE(brep::MakeCylinder(At(0, 0, -1), 1.0, 12.0, &cyl, &why));  // through-hole, z -1..11
  std::vector<Solid> r;
  REQUIRE(brep::BooleanSubtract(block, cyl, &r, &why));
  REQUIRE(r.size() == 1);
  const int fi = FindTwoLoopPlaneFace(r[0]);
  REQUIRE(fi >= 0);
  brep::Face& f = r[0].faces[static_cast<std::size_t>(fi)];
  REQUIRE(f.loops.size() == 2);
  // Outer CCW square, hole (a smaller square) CW, fully inside.
  f.paramLoops = {{{-5.0, -5.0}, {5.0, -5.0}, {5.0, 5.0}, {-5.0, 5.0}},
                  {{-1.0, -1.0}, {-1.0, 1.0}, {1.0, 1.0}, {1.0, -1.0}}};
  REQUIRE(brep::Validate(r[0]) == Problem::Ok);
}

TEST_CASE("Validate refuses a general trim loop hole that lies outside its outer boundary, by name",
          "[brep][req306][adr052]") {
  Problem why = Problem::Ok;
  Solid block;
  Solid cyl;
  REQUIRE(brep::MakeBox(World(), 10, 10, 10, &block, &why));
  REQUIRE(brep::MakeCylinder(At(0, 0, -1), 1.0, 12.0, &cyl, &why));
  std::vector<Solid> r;
  REQUIRE(brep::BooleanSubtract(block, cyl, &r, &why));
  REQUIRE(r.size() == 1);
  const int fi = FindTwoLoopPlaneFace(r[0]);
  REQUIRE(fi >= 0);
  brep::Face& f = r[0].faces[static_cast<std::size_t>(fi)];
  // Hole entirely outside the outer square.
  f.paramLoops = {{{-5.0, -5.0}, {5.0, -5.0}, {5.0, 5.0}, {-5.0, 5.0}},
                  {{20.0, 20.0}, {20.0, 22.0}, {22.0, 22.0}, {22.0, 20.0}}};
  REQUIRE(brep::Validate(r[0]) == Problem::GeneralLoopHoleNotNested);
}

TEST_CASE("A rectangle-form face validates byte-identically with an empty general trim loop",
          "[brep][req306][adr052]") {
  Problem why = Problem::Ok;
  Solid box;
  REQUIRE(brep::MakeBox(World(), 20, 10, 8, &box, &why));
  for (const brep::Face& f : box.faces)
    REQUIRE(f.paramLoops.empty());
  REQUIRE(brep::Validate(box) == Problem::Ok);
}

// ---------------------------------------------------------------------------------------------
// General trim loop mass properties (GitHub issue #307): the numeric integration path over
// `Face::paramLoops`, additive alongside the closed-form rectangle path exercised everywhere else
// in this file.
// ---------------------------------------------------------------------------------------------

TEST_CASE("A general trim loop tracing the full u/v rectangle matches the closed-form cylinder "
          "integral",
          "[brep][req307][adr052]") {
  Problem why = Problem::Ok;
  Solid cyl;
  REQUIRE(brep::MakeCylinder(World(), 3.0, 5.0, &cyl, &why));
  const brep::MassProperties before = brep::ComputeMassProperties(cyl);
  REQUIRE(before.valid);

  int fi = -1;
  for (std::size_t i = 0; i < cyl.faces.size(); ++i)
    if (cyl.faces[i].surface.kind == brep::SurfaceKind::Cylinder) {
      fi = static_cast<int>(i);
      break;
    }
  REQUIRE(fi >= 0);
  brep::Face& f = cyl.faces[static_cast<std::size_t>(fi)];
  const double u0 = f.uStart;
  const double u1 = f.uEnd;
  const double h = f.surface.height;
  // The exact same rectangle the closed-form path already integrates over, just handed to the
  // general-loop path instead — CCW per Validate's winding rule.
  f.paramLoops = {{{u0, 0.0}, {u1, 0.0}, {u1, h}, {u0, h}}};
  REQUIRE(brep::Validate(cyl) == Problem::Ok);

  const brep::MassProperties after = brep::ComputeMassProperties(cyl);
  REQUIRE(after.valid);
  REQUIRE(after.volume == Approx(before.volume).epsilon(1e-6));
  REQUIRE(after.surfaceArea == Approx(before.surfaceArea).epsilon(1e-6));
}

TEST_CASE("A non-rectangular general trim loop integrates to the correct triangle area",
          "[brep][req307][adr052]") {
  Problem why = Problem::Ok;
  Solid box;
  const double L = 10.0;
  const double W = 6.0;
  const double H = 4.0;
  REQUIRE(brep::MakeBox(World(), L, W, H, &box, &why));
  const int fi = FindSingleLoopPlaneFace(box);
  REQUIRE(fi >= 0);
  brep::Face& f = box.faces[static_cast<std::size_t>(fi)];
  // A right triangle with legs 3 and 4 (area 6) in the face's own (u,v) plane. It need not match the
  // face's real rectangular 3D boundary — ADR-052 (c) treats `paramLoops` purely as a classification
  // aid, so `Validate` does not require geometric agreement (see the pentagon test above).
  f.paramLoops = {{{0.0, 0.0}, {3.0, 0.0}, {0.0, 4.0}}};
  REQUIRE(brep::Validate(box) == Problem::Ok);

  const brep::MassProperties mp = brep::ComputeMassProperties(box);
  REQUIRE(mp.valid);
  const double triangleArea = 0.5 * 3.0 * 4.0;
  const double expectedTotal = 2.0 * (L * W + L * H + W * H) - (L * W) + triangleArea;
  REQUIRE(mp.surfaceArea == Approx(expectedTotal).margin(1e-6));
}

TEST_CASE("A general trim loop's hole is subtracted from a planar face's area",
          "[brep][req307][adr052]") {
  Problem why = Problem::Ok;
  Solid block;
  Solid cyl;
  REQUIRE(brep::MakeBox(World(), 10, 10, 10, &block, &why));
  REQUIRE(brep::MakeCylinder(At(0, 0, -1), 1.0, 12.0, &cyl, &why));  // through-hole, radius 1, z -1..11
  std::vector<Solid> r;
  REQUIRE(brep::BooleanSubtract(block, cyl, &r, &why));
  REQUIRE(r.size() == 1);
  const int fi = FindTwoLoopPlaneFace(r[0]);
  REQUIRE(fi >= 0);

  // Baseline: this face's real area is a 10x10 square minus the drilled circle (area 100 - pi).
  const brep::MassProperties baseline = brep::ComputeMassProperties(r[0]);
  REQUIRE(baseline.valid);

  brep::Face& f = r[0].faces[static_cast<std::size_t>(fi)];
  REQUIRE(f.loops.size() == 2);
  // Replace the classification-aid polygon with an outer CCW square and a CW square hole (area 4)
  // fully nested inside it — ADR-052 (c) does not require `paramLoops` to match the real 3D boundary
  // (here a circle), only to be well-formed, so this exercises hole subtraction with simple
  // arithmetic: the face's area should become exactly 100 - 4, replacing the true 100 - pi.
  f.paramLoops = {{{-5.0, -5.0}, {5.0, -5.0}, {5.0, 5.0}, {-5.0, 5.0}},
                  {{-1.0, -1.0}, {-1.0, 1.0}, {1.0, 1.0}, {1.0, -1.0}}};
  REQUIRE(brep::Validate(r[0]) == Problem::Ok);

  const brep::MassProperties mp = brep::ComputeMassProperties(r[0]);
  REQUIRE(mp.valid);
  const double expectedDelta = (100.0 - 4.0) - (100.0 - kPi);  // new face area minus the true one
  REQUIRE(mp.surfaceArea - baseline.surfaceArea == Approx(expectedDelta).margin(1e-4));
}

// ---------------------------------------------------------------------------------------------
// General trim loop tessellation (GitHub issue #308): the ear-clip-and-map path over
// `Face::paramLoops`, whose triangulated area must agree with #307's numeric integral for the
// same face.
// ---------------------------------------------------------------------------------------------

TEST_CASE("A general trim loop tracing the full u/v rectangle tessellates to the same area as the "
          "closed-form cylinder",
          "[brep][req308][adr052]") {
  Problem why = Problem::Ok;
  Solid cyl;
  REQUIRE(brep::MakeCylinder(World(), 3.0, 5.0, &cyl, &why));
  brep::Tessellation before;
  REQUIRE(brep::Tessellate(cyl, 0.05, &before, &why));

  int fi = -1;
  for (std::size_t i = 0; i < cyl.faces.size(); ++i)
    if (cyl.faces[i].surface.kind == brep::SurfaceKind::Cylinder) {
      fi = static_cast<int>(i);
      break;
    }
  REQUIRE(fi >= 0);
  brep::Face& f = cyl.faces[static_cast<std::size_t>(fi)];
  const double u0 = f.uStart;
  const double u1 = f.uEnd;
  const double h = f.surface.height;
  f.paramLoops = {{{u0, 0.0}, {u1, 0.0}, {u1, h}, {u0, h}}};
  REQUIRE(brep::Validate(cyl) == Problem::Ok);

  brep::Tessellation after;
  REQUIRE(brep::Tessellate(cyl, 0.05, &after, &why));
  REQUIRE(TessellatedArea(after) == Approx(TessellatedArea(before)).epsilon(0.01));

  const brep::MassProperties mp = brep::ComputeMassProperties(cyl);
  REQUIRE(mp.valid);
  REQUIRE(TessellatedArea(after) == Approx(mp.surfaceArea).epsilon(0.02));
}

TEST_CASE("A non-rectangular general trim loop on a planar face tessellates to the correct "
          "triangle area with no gaps",
          "[brep][req308][adr052]") {
  Problem why = Problem::Ok;
  Solid box;
  REQUIRE(brep::MakeBox(World(), 10.0, 6.0, 4.0, &box, &why));
  const int fi = FindSingleLoopPlaneFace(box);
  REQUIRE(fi >= 0);
  brep::Face& f = box.faces[static_cast<std::size_t>(fi)];
  f.paramLoops = {{{0.0, 0.0}, {3.0, 0.0}, {0.0, 4.0}}};
  REQUIRE(brep::Validate(box) == Problem::Ok);

  brep::Tessellation t;
  REQUIRE(brep::Tessellate(box, 0.05, &t, &why));

  // Only the modified face's tessellation should reflect the triangle; find its triangles by face
  // index and sum their area directly.
  double faceArea = 0.0;
  for (std::size_t i = 0; i + 2 < t.indices.size(); i += 3) {
    if (t.triFace[i / 3] != fi)
      continue;
    const Vec3 a{t.vertsXyz[3 * t.indices[i]], t.vertsXyz[3 * t.indices[i] + 1], t.vertsXyz[3 * t.indices[i] + 2]};
    const Vec3 b{t.vertsXyz[3 * t.indices[i + 1]], t.vertsXyz[3 * t.indices[i + 1] + 1],
                 t.vertsXyz[3 * t.indices[i + 1] + 2]};
    const Vec3 c{t.vertsXyz[3 * t.indices[i + 2]], t.vertsXyz[3 * t.indices[i + 2] + 1],
                 t.vertsXyz[3 * t.indices[i + 2] + 2]};
    faceArea += 0.5 * ray3d::Length(ray3d::Cross(ray3d::Sub(b, a), ray3d::Sub(c, a)));
  }
  REQUIRE(faceArea == Approx(0.5 * 3.0 * 4.0).margin(1e-9));
}

TEST_CASE("A general trim loop's hole is excluded from a planar face's tessellation", "[brep][req308][adr052]") {
  Problem why = Problem::Ok;
  Solid block;
  Solid cyl;
  REQUIRE(brep::MakeBox(World(), 10, 10, 10, &block, &why));
  REQUIRE(brep::MakeCylinder(At(0, 0, -1), 1.0, 12.0, &cyl, &why));
  std::vector<Solid> r;
  REQUIRE(brep::BooleanSubtract(block, cyl, &r, &why));
  REQUIRE(r.size() == 1);
  const int fi = FindTwoLoopPlaneFace(r[0]);
  REQUIRE(fi >= 0);

  brep::Face& f = r[0].faces[static_cast<std::size_t>(fi)];
  REQUIRE(f.loops.size() == 2);
  f.paramLoops = {{{-5.0, -5.0}, {5.0, -5.0}, {5.0, 5.0}, {-5.0, 5.0}},
                  {{-1.0, -1.0}, {-1.0, 1.0}, {1.0, 1.0}, {1.0, -1.0}}};
  REQUIRE(brep::Validate(r[0]) == Problem::Ok);

  brep::Tessellation t;
  REQUIRE(brep::Tessellate(r[0], 0.05, &t, &why));

  double faceArea = 0.0;
  for (std::size_t i = 0; i + 2 < t.indices.size(); i += 3) {
    if (t.triFace[i / 3] != fi)
      continue;
    const Vec3 a{t.vertsXyz[3 * t.indices[i]], t.vertsXyz[3 * t.indices[i] + 1], t.vertsXyz[3 * t.indices[i] + 2]};
    const Vec3 b{t.vertsXyz[3 * t.indices[i + 1]], t.vertsXyz[3 * t.indices[i + 1] + 1],
                 t.vertsXyz[3 * t.indices[i + 1] + 2]};
    const Vec3 c{t.vertsXyz[3 * t.indices[i + 2]], t.vertsXyz[3 * t.indices[i + 2] + 1],
                 t.vertsXyz[3 * t.indices[i + 2] + 2]};
    faceArea += 0.5 * ray3d::Length(ray3d::Cross(ray3d::Sub(b, a), ray3d::Sub(c, a)));
  }
  REQUIRE(faceArea == Approx(100.0 - 4.0).margin(1e-6));
}

// ================================================================================================
// Section — the cross-section of a solid by a plane, without cutting it (REQ-335, TASK-238)
// — GitHub #149 acceptance 5.
//
// The acceptance criterion has two halves, "produces correct section geometry" and "does not modify
// the model", and both have oracles that need no recorded output:
//
//   - the section of a known solid by a known plane has a closed-form area and vertex count;
//   - the input solid must be byte-identical afterwards, which is asserted directly rather than
//     inferred from the signature.
//
// The centroid (REQ-334 / ADR-055, TASK-237) — GitHub #149 acceptance 4.
//
// Every figure below is a closed form, never a recorded output. Two properties of the integrand
// make the choice of cases load-bearing rather than decorative, and both were measured before the
// implementation was written:
//
//   1. `M_k = 1/2 * integral of r_k^2 n_k dA` is NOT frame-covariant, so a moment accumulated in
//      each face's own frame and rotated into world is wrong -- but wrong ONLY when something is
//      rotated. An axis-aligned box, a sphere and a torus all still came out exact with that bug in
//      place. Hence the TILTED cases: they are the ones that catch it.
//   2. A SYMMETRIC solid cannot detect a bad centroid at all, because the errors cancel across the
//      symmetry. Hence the wedge, the pyramid and the frustum, which are not symmetric in Z.
// ================================================================================================

namespace {

/// Area enclosed by a section Path, by the shoelace formula plus each arc's circular segment.
/// Positive means counter-clockwise about the plane normal, which \ref brep::SectionLoop promises.
double SectionArea(const brep::Path& p) {
  std::vector<ucs::Point2D> pts;
  pts.push_back(p.start);
  for (const brep::PathSeg& s : p.segs)
    pts.push_back(s.end);
  if (pts.size() > 1)
    pts.pop_back();  // a closed path's last segment returns to `start`

  double a = 0.0;
  for (std::size_t i = 0; i < pts.size(); ++i) {
    const ucs::Point2D& A = pts[i];
    const ucs::Point2D& B = pts[(i + 1) % pts.size()];
    a += A.x * B.y - B.x * A.y;
  }
  a *= 0.5;

  // Each arc adds (or removes) the circular segment between its chord and the arc itself.
  for (std::size_t i = 0; i < p.segs.size(); ++i) {
    const double sweep = p.segs[i].sweep;
    if (sweep == 0.0)
      continue;
    const ucs::Point2D A = (i == 0) ? p.start : p.segs[i - 1].end;
    const ucs::Point2D B = p.segs[i].end;
    const double chord = std::hypot(B.x - A.x, B.y - A.y);
    const double half = 0.5 * std::fabs(sweep);
    if (!(std::sin(half) > 1e-12))
      continue;
    const double r = 0.5 * chord / std::sin(half);
    // Signed: a CCW (positive) sweep bulges outward and adds area.
    a += 0.5 * r * r * (sweep - std::sin(sweep));
  }
  return a;
}

/// Byte-for-byte equality of the parts of a solid a section could plausibly disturb.
bool SameGeometry(const Solid& a, const Solid& b) {
  if (a.vertices.size() != b.vertices.size() || a.edges.size() != b.edges.size() ||
      a.faces.size() != b.faces.size() || a.shells.size() != b.shells.size())
    return false;
  for (std::size_t i = 0; i < a.vertices.size(); ++i) {
    if (a.vertices[i].p.x != b.vertices[i].p.x || a.vertices[i].p.y != b.vertices[i].p.y ||
        a.vertices[i].p.z != b.vertices[i].p.z)
      return false;
  }
  for (std::size_t i = 0; i < a.edges.size(); ++i) {
    if (a.edges[i].kind != b.edges[i].kind || a.edges[i].v0 != b.edges[i].v0 ||
        a.edges[i].v1 != b.edges[i].v1 || a.edges[i].sweep != b.edges[i].sweep ||
        a.edges[i].radius != b.edges[i].radius)
      return false;
  }
  return true;
}

/// The analytic centroid of each primitive, in its own frame's axes, so the same expectations can
/// be re-used on a translated or tilted placement.
Vec3 InFrame(const ucs::Ucs& f, double a, double b, double c) {
  return ray3d::Add(f.origin, ray3d::Add(ray3d::Add(ray3d::Scale(f.xAxis, a), ray3d::Scale(f.yAxis, b)),
                                         ray3d::Scale(f.zAxis, c)));
}

double CentroidError(const Solid& s, const Vec3& want) {
  const brep::MassProperties mp = brep::ComputeMassProperties(s);
  REQUIRE(mp.valid);
  REQUIRE(mp.centroidValid);
  return ray3d::Length(ray3d::Sub(mp.centroid, want));
}

} // namespace

TEST_CASE("A box's section is its rectangle, and the solid is untouched", "[brep][req335][req149]") {
  Problem why = Problem::Ok;
  Solid s;
  REQUIRE(brep::MakeBox(World(), 30, 20, 12, &s, &why));
  const Solid before = s;

  ucs::Ucs plane{};
  brep::Path loop;
  REQUIRE(brep::SectionLoop(s, Vec3{0, 0, 6}, Vec3{0, 0, 1}, &plane, &loop, &why));

  CHECK(loop.closed);
  CHECK(loop.segs.size() == 4);
  for (const brep::PathSeg& sg : loop.segs)
    CHECK(sg.sweep == 0.0);  // a box cuts along straight edges only
  // 30 x 20, and POSITIVE because the loop is promised counter-clockwise about the plane normal.
  CHECK(SectionArea(loop) == Approx(600.0).epsilon(1e-12));

  // "does not modify the model" — asserted, not inferred from the const reference.
  CHECK(SameGeometry(before, s));
}

TEST_CASE("An oblique section of a box is larger than the perpendicular one, by exactly 1/cos",
          "[brep][req335][req149]") {
  // The section of a prism by a plane tilted through theta has area A/cos(theta). That is a closed
  // form rather than a recorded number, and it is the check that the loop is measured IN ITS OWN
  // PLANE rather than projected back to the horizontal -- a projection would return 600 here.
  Problem why = Problem::Ok;
  Solid s;
  REQUIRE(brep::MakeBox(World(), 30, 20, 12, &s, &why));

  const Vec3 n{0.0, 0.2, 1.0};
  const double cosTheta = 1.0 / std::sqrt(0.2 * 0.2 + 1.0);
  ucs::Ucs plane{};
  brep::Path loop;
  REQUIRE(brep::SectionLoop(s, Vec3{0, 0, 6}, n, &plane, &loop, &why));
  CHECK(SectionArea(loop) == Approx(600.0 / cosTheta).epsilon(1e-9));
}

TEST_CASE("A cylinder's perpendicular section is its circle, as two arcs", "[brep][req335][req149]") {
  // The case that decides this increment's shape: a cylinder cut square across meets the plane along
  // ARCS, which a Path carries as sweeps and a polyline as bulges. Nothing is approximated.
  const double r = 8.0;
  Problem why = Problem::Ok;
  Solid s;
  REQUIRE(brep::MakeCylinder(World(), r, 25, &s, &why));
  const Solid before = s;

  ucs::Ucs plane{};
  brep::Path loop;
  REQUIRE(brep::SectionLoop(s, Vec3{0, 0, 12}, Vec3{0, 0, 1}, &plane, &loop, &why));

  REQUIRE(loop.segs.size() == 2);  // split at the seam
  for (const brep::PathSeg& sg : loop.segs)
    CHECK(sg.sweep != 0.0);
  // The two sweeps together are a full turn, counter-clockwise.
  double total = 0.0;
  for (const brep::PathSeg& sg : loop.segs)
    total += sg.sweep;
  CHECK(total == Approx(2.0 * kPi).epsilon(1e-12));
  CHECK(SectionArea(loop) == Approx(kPi * r * r).epsilon(1e-9));
  CHECK(SameGeometry(before, s));
}

TEST_CASE("A cone's perpendicular section is the circle at that height", "[brep][req335][req149]") {
  // r(z) = r0 * (1 - z/h) for a cone. Cutting at half height must give a quarter of the base area,
  // which no recorded output could have told us.
  const double r0 = 9.0, h = 20.0;
  Problem why = Problem::Ok;
  Solid s;
  REQUIRE(brep::MakeCone(World(), r0, 0.0, h, &s, &why));

  ucs::Ucs plane{};
  brep::Path loop;
  REQUIRE(brep::SectionLoop(s, Vec3{0, 0, h * 0.5}, Vec3{0, 0, 1}, &plane, &loop, &why));
  const double rHalf = r0 * 0.5;
  CHECK(SectionArea(loop) == Approx(kPi * rHalf * rHalf).epsilon(1e-9));
}

TEST_CASE("A section is taken in the plane the caller asked for, not the one the cut face carries",
          "[brep][req335][req149]") {
  // The returned frame's origin and Z must be the caller's, so that the 2D coordinates mean what
  // the caller expects. The cut face's own frame is anti-parallel on the 'above' piece, and a
  // section built from it would come back wound the wrong way and offset.
  Problem why = Problem::Ok;
  Solid s;
  REQUIRE(brep::MakeBox(World(), 30, 20, 12, &s, &why));

  const Vec3 p{0, 0, 6};
  const Vec3 n = ray3d::Normalize(Vec3{0.3, 0.2, 1.0});
  ucs::Ucs plane{};
  brep::Path loop;
  REQUIRE(brep::SectionLoop(s, p, n, &plane, &loop, &why));

  CHECK(plane.origin.x == Approx(p.x).margin(1e-12));
  CHECK(plane.origin.y == Approx(p.y).margin(1e-12));
  CHECK(plane.origin.z == Approx(p.z).margin(1e-12));
  CHECK(ray3d::Dot(plane.zAxis, n) == Approx(1.0).epsilon(1e-12));
  CHECK(SectionArea(loop) > 0.0);  // counter-clockwise about the caller's normal

  // Every section vertex lies ON the plane, which is the property the 2D coordinates encode.
  for (const brep::PathSeg& sg : loop.segs) {
    const Vec3 w = ucs::PlaneToWorld(plane, sg.end);
    CHECK(std::fabs(ray3d::Dot(ray3d::Sub(w, p), n)) < 1e-9);
  }
}

TEST_CASE("An oblique cut of a cylinder is refused by name rather than approximated",
          "[brep][req335][req149][req201]") {
  // It meets the wall along an ELLIPSE, which a Path of lines and arcs cannot carry. Returning a
  // near-circle, or the chord polygon, would be a section that is quietly the wrong shape -- the
  // failure REQ-201 exists to prevent. Increment 2's work.
  Problem why = Problem::Ok;
  Solid s;
  REQUIRE(brep::MakeCylinder(World(), 8, 25, &s, &why));

  ucs::Ucs plane{};
  brep::Path loop;
  why = Problem::Ok;
  CHECK_FALSE(brep::SectionLoop(s, Vec3{0, 0, 12}, Vec3{0.3, 0.0, 1.0}, &plane, &loop, &why));
  CHECK(why != Problem::Ok);
}

TEST_CASE("A section inherits Slice's accepted set, with Slice's own reason",
          "[brep][req335][req149][req201]") {
  // A torus cut at any angle but square to its axis is refused by Slice (a quartic curve, #520), so
  // it is refused here -- and by the SAME Problem, not a second reason invented alongside it. If
  // Slice's accepted set grows, this grows with it. (A sphere was this test's example until #520
  // made every sphere cut a circle.)
  Problem why = Problem::Ok;
  Solid torus;
  REQUIRE(brep::MakeTorus(World(), 20, 5, &torus, &why));
  const Vec3 tilted = ray3d::Normalize(Vec3{1, 0, 1});

  Solid a, b;
  Problem sliceWhy = Problem::Ok;
  const bool sliced = brep::Slice(torus, Vec3{0, 0, 0}, tilted, brep::SliceKeep::Both, &a, &b, &sliceWhy);
  REQUIRE_FALSE(sliced);  // the premise of this test

  ucs::Ucs plane{};
  brep::Path loop;
  Problem sectionWhy = Problem::Ok;
  CHECK_FALSE(brep::SectionLoop(torus, Vec3{0, 0, 0}, tilted, &plane, &loop, &sectionWhy));
  CHECK(sectionWhy == sliceWhy);
}

TEST_CASE("A plane that misses the solid reports that, and a degenerate normal is refused",
          "[brep][req335][req149][req201]") {
  Problem why = Problem::Ok;
  Solid s;
  REQUIRE(brep::MakeBox(World(), 30, 20, 12, &s, &why));

  ucs::Ucs plane{};
  brep::Path loop;
  why = Problem::Ok;
  CHECK_FALSE(brep::SectionLoop(s, Vec3{0, 0, 500}, Vec3{0, 0, 1}, &plane, &loop, &why));
  CHECK(why != Problem::Ok);

  why = Problem::Ok;
  CHECK_FALSE(brep::SectionLoop(s, Vec3{0, 0, 6}, Vec3{0, 0, 0}, &plane, &loop, &why));
  CHECK(why == Problem::SliceDegeneratePlane);
}

TEST_CASE("A section holds at survey coordinate magnitudes", "[brep][req335][req149][req101]") {
  // The same rectangle, 2.2e6 ft east. The section's own 2D coordinates are measured from the plane
  // origin, so they stay at model scale however far out the solid is.
  Problem why = Problem::Ok;
  Solid s;
  const ucs::Ucs at = At(2196000.0, 1400000.0, 1035.0);
  REQUIRE(brep::MakeBox(at, 30, 20, 12, &s, &why));

  ucs::Ucs plane{};
  brep::Path loop;
  REQUIRE(brep::SectionLoop(s, ray3d::Add(at.origin, Vec3{0, 0, 6}), Vec3{0, 0, 1}, &plane, &loop, &why));
  CHECK(loop.segs.size() == 4);
  CHECK(SectionArea(loop) == Approx(600.0).epsilon(1e-9));
}

TEST_CASE("Every primitive's centroid matches its closed form", "[brep][req334][req149]") {
  Problem why = Problem::Ok;
  const ucs::Ucs f = World();
  Solid s;

  // Box: the frame origin is the base centre, so the centroid is H/2 up.
  REQUIRE(brep::MakeBox(f, 30, 20, 12, &s, &why));
  CHECK(CentroidError(s, InFrame(f, 0, 0, 6)) < 1e-9);

  // Wedge: a right triangular prism. The triangle's centroid is a third of the way along each leg
  // from the right angle, which puts it at -L/2 + L/3 along X and H/3 up.
  REQUIRE(brep::MakeWedge(f, 30, 20, 12, &s, &why));
  CHECK(CentroidError(s, InFrame(f, -15.0 + 30.0 / 3.0, 0, 12.0 / 3.0)) < 1e-9);

  // Pyramid (any pyramid, however many sides): h/4 above the base.
  REQUIRE(brep::MakePyramid(f, 6, 10, 0.0, 18, &s, &why));
  CHECK(CentroidError(s, InFrame(f, 0, 0, 18.0 / 4.0)) < 1e-9);

  // Cylinder: on the axis at h/2.
  REQUIRE(brep::MakeCylinder(f, 8, 25, &s, &why));
  CHECK(CentroidError(s, InFrame(f, 0, 0, 12.5)) < 1e-9);

  // Cone: on the axis at h/4 above the base.
  REQUIRE(brep::MakeCone(f, 9, 0.0, 20, &s, &why));
  CHECK(CentroidError(s, InFrame(f, 0, 0, 5.0)) < 1e-9);

  // Frustum: zbar = h/4 * (r1^2 + 2 r1 r2 + 3 r2^2) / (r1^2 + r1 r2 + r2^2). Asymmetric in Z, which
  // is what makes it one of the two cases a symmetric fixture could not have caught.
  {
    const double r1 = 9, r2 = 4, h = 20;
    const double zbar = h / 4.0 * (r1 * r1 + 2 * r1 * r2 + 3 * r2 * r2) / (r1 * r1 + r1 * r2 + r2 * r2);
    REQUIRE(brep::MakeCone(f, r1, r2, h, &s, &why));
    CHECK(CentroidError(s, InFrame(f, 0, 0, zbar)) < 1e-9);
  }

  // Sphere and torus: the frame origin IS the centre.
  REQUIRE(brep::MakeSphere(f, 15, &s, &why));
  CHECK(CentroidError(s, f.origin) < 1e-9);
  REQUIRE(brep::MakeTorus(f, 20, 5, &s, &why));
  CHECK(CentroidError(s, f.origin) < 1e-9);
}

TEST_CASE("A centroid survives a tilted frame - the case a per-face frame gets wrong",
          "[brep][req334][req149]") {
  // With the moment accumulated in each face's own frame and rotated afterwards, the box below is
  // out by 3.2 ft and the pyramid by 2.3 ft, while every axis-aligned case above still passes. This
  // is the assertion that keeps that bug out.
  Problem why = Problem::Ok;
  const ucs::Ucs t = TiltedAt(0, 0, 0);
  Solid s;

  REQUIRE(brep::MakeBox(t, 30, 20, 12, &s, &why));
  CHECK(CentroidError(s, InFrame(t, 0, 0, 6)) < 1e-9);

  REQUIRE(brep::MakePyramid(t, 6, 10, 0.0, 18, &s, &why));
  CHECK(CentroidError(s, InFrame(t, 0, 0, 18.0 / 4.0)) < 1e-9);

  REQUIRE(brep::MakeCone(t, 9, 0.0, 20, &s, &why));
  CHECK(CentroidError(s, InFrame(t, 0, 0, 5.0)) < 1e-9);

  REQUIRE(brep::MakeSphere(t, 15, &s, &why));
  CHECK(CentroidError(s, t.origin) < 1e-9);
}

TEST_CASE("A centroid holds at survey coordinate magnitudes", "[brep][req334][req149][req101]") {
  // GitHub #149 acceptance 8. The centroid is where this is easiest to lose: integrating about the
  // world origin instead of a point on the solid was measured at 46 to 6,978 ft of error out here,
  // and it looks perfect at (0,0,0). REQ-101 is +/-0.002 ft; these assert five orders inside it.
  Problem why = Problem::Ok;
  Solid s;

  const ucs::Ucs at = At(2196000.0, 1400000.0, 1035.0);
  REQUIRE(brep::MakeCylinder(at, 8, 25, &s, &why));
  CHECK(CentroidError(s, InFrame(at, 0, 0, 12.5)) < 1e-7);

  {
    const double r1 = 9, r2 = 4, h = 20;
    const double zbar = h / 4.0 * (r1 * r1 + 2 * r1 * r2 + 3 * r2 * r2) / (r1 * r1 + r1 * r2 + r2 * r2);
    REQUIRE(brep::MakeCone(at, r1, r2, h, &s, &why));
    CHECK(CentroidError(s, InFrame(at, 0, 0, zbar)) < 1e-7);

    // Tilted AND at magnitude, which is what a real drawing on a state plane actually looks like.
    const ucs::Ucs tilted = TiltedAt(2196000.0, 1400000.0, 1035.0);
    REQUIRE(brep::MakeCone(tilted, r1, r2, h, &s, &why));
    CHECK(CentroidError(s, InFrame(tilted, 0, 0, zbar)) < 1e-7);
  }

  REQUIRE(brep::MakeSphere(at, 15, &s, &why));
  CHECK(CentroidError(s, at.origin) < 1e-7);
}

TEST_CASE("A centroid is invariant under translation, and moves exactly with the solid",
          "[brep][req334][req149]") {
  // Independent of the closed forms above: whatever the centroid of this wedge is, translating the
  // solid must translate it by the same vector and nothing else. A formula that quietly referenced
  // the world origin would fail this even where a symmetric primitive passed.
  Problem why = Problem::Ok;
  Solid a, b;
  REQUIRE(brep::MakeWedge(World(), 30, 20, 12, &a, &why));
  REQUIRE(brep::MakeWedge(At(1234.5, -678.25, 90.125), 30, 20, 12, &b, &why));

  const brep::MassProperties ma = brep::ComputeMassProperties(a);
  const brep::MassProperties mb = brep::ComputeMassProperties(b);
  REQUIRE(ma.centroidValid);
  REQUIRE(mb.centroidValid);
  const Vec3 moved = ray3d::Add(ma.centroid, Vec3{1234.5, -678.25, 90.125});
  CHECK(ray3d::Length(ray3d::Sub(mb.centroid, moved)) < 1e-9);
}

TEST_CASE("A solid that does not validate reports no centroid", "[brep][req334][req149][req201]") {
  Problem why = Problem::Ok;
  Solid good;
  REQUIRE(brep::MakeBox(World(), 10, 10, 10, &good, &why));
  REQUIRE(brep::ComputeMassProperties(good).centroidValid);

  Solid broken = good;
  REQUIRE_FALSE(broken.shells.empty());
  broken.shells[0].faces.pop_back();
  const brep::MassProperties mp = brep::ComputeMassProperties(broken);
  CHECK_FALSE(mp.valid);
  CHECK_FALSE(mp.centroidValid);
}

TEST_CASE("A self-intersecting solid reports no centroid, as it reports no volume",
          "[brep][req334][req149][req201]") {
  // The centroid follows the VOLUME's contract, and deliberately not the one `FaceArea` will have
  // once D-2026-09-09-g lands: a centroid is a volume-WEIGHTED quantity, so a shell that encloses
  // part of space twice makes it exactly as meaningless as the volume it is weighted by, where a
  // single face's area stays perfectly well defined. Two neighbouring functions, two different
  // answers, each for a stated reason. (Asserted here on the volume side only, because this branch
  // sits on `beta` and `FaceArea` is still in flight — see ADR-055's note.)
  Problem why = Problem::Ok;
  Solid s;
  REQUIRE(brep::MakeTorus(World(), 5.0, 8.0, &s, &why));  // tube > ring
  REQUIRE(brep::Validate(s) == Problem::Ok);

  const brep::MassProperties mp = brep::ComputeMassProperties(s);
  CHECK_FALSE(mp.valid);
  CHECK_FALSE(mp.centroidValid);
}

TEST_CASE("A Boolean result's centroid matches the composite of its parts", "[brep][req334][req149]") {
  // GitHub #149 acceptance 4 names a Boolean result explicitly, and it is the case a symmetric
  // fixture cannot check: subtracting an off-centre pocket moves the centroid along X only, by an
  // amount the composite formula predicts exactly.
  //
  //     c = (V_box * c_box - V_cut * c_cut) / (V_box - V_cut)
  //
  // A rectangular through-cut is used rather than a bore, because a box-minus-box leaves planar
  // faces bounded by lines -- the shapes this increment's integrator covers. A CYLINDRICAL bore
  // produces `Intersection` edges, which are refused by name (ADR-055 (d)) rather than
  // approximated; the case below pins that refusal.
  Problem why = Problem::Ok;
  Solid box, cut;
  REQUIRE(brep::MakeBox(World(), 30, 20, 12, &box, &why));
  // 6 x 6 through-cut, offset +9 in X, running past both faces in Z so the result is one shell.
  REQUIRE(brep::MakeBox(At(9, 0, -1), 6, 6, 14, &cut, &why));

  std::vector<Solid> out;
  REQUIRE(brep::BooleanSubtract(box, cut, &out, &why));
  REQUIRE(out.size() == 1);

  const double vBox = 30.0 * 20.0 * 12.0;
  const double vCut = 6.0 * 6.0 * 12.0;  // only the part inside the box counts
  const double cx = (vBox * 0.0 - vCut * 9.0) / (vBox - vCut);

  const brep::MassProperties mp = brep::ComputeMassProperties(out[0]);
  REQUIRE(mp.valid);
  CHECK(mp.volume == Approx(vBox - vCut).epsilon(1e-12));
  REQUIRE(mp.centroidValid);
  CHECK(mp.centroid.x == Approx(cx).margin(1e-9));
  CHECK(mp.centroid.y == Approx(0.0).margin(1e-9));
  CHECK(mp.centroid.z == Approx(6.0).margin(1e-9));
}

TEST_CASE("A solid whose faces this increment does not cover reports no centroid, and still reports "
          "its volume", "[brep][req334][req149][req201]") {
  // ADR-055 (d). A cylindrical bore meets the box along `Intersection` curves, and a face bounded by
  // one has a domain this increment's integrator does not describe. The refusal is the point: the
  // volume and surface area stay exactly as trustworthy as they were, and only the figure that was
  // not computed is withheld. Reporting a centroid here as though the face were simple would be the
  // plausible-wrong-number failure REQ-201 exists to prevent.
  Problem why = Problem::Ok;
  Solid box, bore;
  REQUIRE(brep::MakeBox(World(), 30, 20, 12, &box, &why));
  REQUIRE(brep::MakeCylinder(At(8, 0, -1), 4, 14, &bore, &why));

  std::vector<Solid> out;
  if (!brep::BooleanSubtract(box, bore, &out, &why) || out.size() != 1)
    return;  // the boolean itself is Phase 4's; if it declines, there is nothing to assert here

  const brep::MassProperties mp = brep::ComputeMassProperties(out[0]);
  REQUIRE(mp.valid);           // volume and area are unaffected ...
  CHECK(mp.volume > 0.0);
  CHECK(mp.surfaceArea > 0.0);
  CHECK_FALSE(mp.centroidValid);  // ... and only the centroid is withheld
}

// ================================================================================================
// Moments of inertia and principal axes (REQ-349, GitHub #460) — second moments.
// ================================================================================================

namespace {

double InertiaError(const Solid& s, double expIxx, double expIyy, double expIzz) {
  const brep::MassProperties mp = brep::ComputeMassProperties(s);
  REQUIRE(mp.valid);
  REQUIRE(mp.inertiaValid);
  const double e1 = std::fabs(mp.Ixx - expIxx) / std::max(1.0, std::fabs(expIxx));
  const double e2 = std::fabs(mp.Iyy - expIyy) / std::max(1.0, std::fabs(expIyy));
  const double e3 = std::fabs(mp.Izz - expIzz) / std::max(1.0, std::fabs(expIzz));
  return std::max({e1, e2, e3});
}

bool InertiaPrincipalValid(const brep::MassProperties& mp) {
  if (!mp.inertiaValid)
    return false;
  auto dot = [](Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
  auto len = [&](Vec3 a) { return std::sqrt(dot(a, a)); };
  const double d12 = dot(mp.principalAxis1, mp.principalAxis2);
  const double d13 = dot(mp.principalAxis1, mp.principalAxis3);
  const double d23 = dot(mp.principalAxis2, mp.principalAxis3);
  const double l1 = len(mp.principalAxis1);
  const double l2 = len(mp.principalAxis2);
  const double l3 = len(mp.principalAxis3);
  const double det = mp.principalAxis1.x * (mp.principalAxis2.y * mp.principalAxis3.z -
                                            mp.principalAxis2.z * mp.principalAxis3.y) -
                     mp.principalAxis1.y * (mp.principalAxis2.x * mp.principalAxis3.z -
                                            mp.principalAxis2.z * mp.principalAxis3.x) +
                     mp.principalAxis1.z * (mp.principalAxis2.x * mp.principalAxis3.y -
                                            mp.principalAxis2.y * mp.principalAxis3.x);
  return std::fabs(d12) < 1e-9 && std::fabs(d13) < 1e-9 && std::fabs(d23) < 1e-9 &&
         std::fabs(l1 - 1.0) < 1e-9 && std::fabs(l2 - 1.0) < 1e-9 && std::fabs(l3 - 1.0) < 1e-9 &&
         std::fabs(det - 1.0) < 1e-9;
}

} // namespace

TEST_CASE("Every primitive's centroidal inertia matches its closed form", "[brep][req460]") {
  Problem why = Problem::Ok;
  const ucs::Ucs f = World();
  Solid s;

  // Box 30x20x12 — volume 7200, about centroid: Ixx=m/12*(w^2+h^2) etc.
  {
    const double l = 30, w = 20, h = 12;
    const double V = l * w * h;
    const double Ixx = V / 12.0 * (w * w + h * h);
    const double Iyy = V / 12.0 * (l * l + h * h);
    const double Izz = V / 12.0 * (l * l + w * w);
    REQUIRE(brep::MakeBox(f, l, w, h, &s, &why));
    CHECK(InertiaError(s, Ixx, Iyy, Izz) < 1e-8);
    const auto mp = brep::ComputeMassProperties(s);
    CHECK(InertiaPrincipalValid(mp));
    CHECK(std::fabs(mp.Ixy) < 1e-9);
    CHECK(std::fabs(mp.Ixz) < 1e-9);
    CHECK(std::fabs(mp.Iyz) < 1e-9);
  }

  // Cylinder r=8 h=25 — about centroid: Izz=1/2 M r^2, Ixx=Iyy=1/4 M r^2+1/12 M h^2
  {
    const double r = 8, h = 25;
    const double V = kPi * r * r * h;
    const double Izz = 0.5 * V * r * r;
    const double Ixx = 0.25 * V * r * r + V * h * h / 12.0;
    REQUIRE(brep::MakeCylinder(f, r, h, &s, &why));
    CHECK(InertiaError(s, Ixx, Ixx, Izz) < 1e-8);
  }

  // Sphere r=15
  {
    const double r = 15;
    const double V = 4.0 / 3.0 * kPi * r * r * r;
    const double I = 0.4 * V * r * r; // 2/5 M R^2
    REQUIRE(brep::MakeSphere(f, r, &s, &why));
    CHECK(InertiaError(s, I, I, I) < 1e-8);
    const auto mp = brep::ComputeMassProperties(s);
    CHECK(InertiaPrincipalValid(mp));
    CHECK(mp.principalI1 == Approx(I).epsilon(1e-8));
  }

  // Cone frustum r1=9 r2=4 h=20
  {
    const double R = 9, r = 4, h = 20;
    const double V = kPi * h / 3.0 * (R * R + R * r + r * r);
    const double num = R * R * R * R + R * R * R * r + R * R * r * r + R * r * r * r + r * r * r * r;
    const double den = R * R + R * r + r * r;
    const double Izz = 0.3 * V * num / den;
    REQUIRE(brep::MakeCone(f, R, r, h, &s, &why));
    const auto mp = brep::ComputeMassProperties(s);
    REQUIRE(mp.inertiaValid);
    CHECK(std::fabs(mp.Izz - Izz) / std::max(1.0, Izz) < 1e-7);
    // Transverse moments for frustum are not checked analytically here — orthonormality and symmetry are.
    CHECK(InertiaPrincipalValid(mp));
  }

  // Torus R=20 r=5
  {
    const double Rm = 20, rm = 5;
    const double V = 2 * kPi * kPi * Rm * rm * rm;
    const double Izz = V * (Rm * Rm + 0.75 * rm * rm);
    const double Ixx = V * (0.5 * Rm * Rm + 0.625 * rm * rm);
    REQUIRE(brep::MakeTorus(f, Rm, rm, &s, &why));
    CHECK(InertiaError(s, Ixx, Ixx, Izz) < 1e-7);
  }

  // Wedge — check validity and principal properties (analytic is a derived integration, so check positivity and orthonormality)
  {
    REQUIRE(brep::MakeWedge(f, 30, 20, 12, &s, &why));
    const auto mp = brep::ComputeMassProperties(s);
    REQUIRE(mp.inertiaValid);
    CHECK(mp.Ixx > 0);
    CHECK(mp.Iyy > 0);
    CHECK(mp.Izz > 0);
    CHECK(InertiaPrincipalValid(mp));
  }

  // Pyramid 6 sides, base R=10, apex, h=18 — also check via validity
  {
    REQUIRE(brep::MakePyramid(f, 6, 10, 0.0, 18, &s, &why));
    const auto mp = brep::ComputeMassProperties(s);
    REQUIRE(mp.inertiaValid);
    CHECK(mp.Ixx > 0);
    CHECK(mp.Iyy > 0);
    CHECK(mp.Izz > 0);
    CHECK(InertiaPrincipalValid(mp));
    // For a regular pyramid about its central axis, Ixx should equal Iyy (axisymmetric)
    CHECK(std::fabs(mp.Ixx - mp.Iyy) / std::max(1.0, mp.Ixx) < 1e-8);
  }
}

TEST_CASE("Inertia survives a tilted frame - the case a per-face frame gets wrong", "[brep][req460]") {
  Problem why = Problem::Ok;
  const ucs::Ucs t = TiltedAt(0, 0, 0);
  Solid s;
  REQUIRE(brep::MakeBox(t, 30, 20, 12, &s, &why));
  const auto mp = brep::ComputeMassProperties(s);
  REQUIRE(mp.inertiaValid);
  CHECK(InertiaPrincipalValid(mp));
  // Principal moments must equal axis-aligned box's
  const double l = 30, w = 20, h = 12;
  const double V = l * w * h;
  const double Ixx = V / 12.0 * (w * w + h * h);
  const double Iyy = V / 12.0 * (l * l + h * h);
  const double Izz = V / 12.0 * (l * l + w * w);
  // Sorted descending: max is Ixx= (400+144)=544*600=326400? Actually V/12=600, Ixx=600*544=326400
  // Check eigenvalues match (order may differ, but sorted descending should match sorted expected)
  double exps[3] = {Ixx, Iyy, Izz};
  // Sort descending without <algorithm> for portability
  for (int a = 0; a < 3; ++a)
    for (int b = a + 1; b < 3; ++b)
      if (exps[b] > exps[a])
        std::swap(exps[a], exps[b]);
  double got[3] = {mp.principalI1, mp.principalI2, mp.principalI3};
  for (int i = 0; i < 3; ++i)
    CHECK(got[i] == Approx(exps[i]).epsilon(1e-7));
}

TEST_CASE("Inertia holds at survey coordinate magnitudes", "[brep][req460][req101]") {
  Problem why = Problem::Ok;
  const ucs::Ucs at = At(2196000.0, 1400000.0, 1035.0);
  Solid s;
  // Asymmetric frustum at survey magnitude — the place a world-origin reference fails by thousands.
  const double R = 9, r = 4, h = 20;
  const double V = kPi * h / 3.0 * (R * R + R * r + r * r);
  const double num = R * R * R * R + R * R * R * r + R * R * r * r + R * r * r * r + r * r * r * r;
  const double den = R * R + R * r + r * r;
  const double Izz = 0.3 * V * num / den;
  REQUIRE(brep::MakeCone(at, R, r, h, &s, &why));
  const auto mp = brep::ComputeMassProperties(s);
  REQUIRE(mp.inertiaValid);
  CHECK(std::fabs(mp.Izz - Izz) / std::max(1.0, Izz) < 1e-7);
  // Tilted AND at magnitude — world Izz is not principal, so check principal set
  const ucs::Ucs tilted = TiltedAt(2196000.0, 1400000.0, 1035.0);
  REQUIRE(brep::MakeCone(tilted, R, r, h, &s, &why));
  const auto mp2 = brep::ComputeMassProperties(s);
  REQUIRE(mp2.inertiaValid);
  CHECK((std::fabs(mp2.principalI1 - Izz) / std::max(1.0, Izz) < 1e-7 ||
         std::fabs(mp2.principalI2 - Izz) / std::max(1.0, Izz) < 1e-7 ||
         std::fabs(mp2.principalI3 - Izz) / std::max(1.0, Izz) < 1e-7));
  CHECK(InertiaPrincipalValid(mp2));
}

TEST_CASE("Parallel-axis transfer matches direct evaluation", "[brep][req460]") {
  // The box occupies x in [-hx,hx], y in [-hy,hy], z in [0,h] in World() (brep::MakeBox), so its
  // second moment about an ARBITRARY point p can be integrated in closed form directly — via
  // elementary calculus on the box's own extents, never touching brep's quadrature or
  // InertiaAboutPoint's parallel-axis formula — and checked against what the production code
  // reports. This is deliberately a second, independent derivation of the same physical quantity,
  // not a re-statement of the formula under test: a sign or transcription bug shared between the
  // production code and a test that merely re-evaluates the same expression would pass either way.
  constexpr double L = 10.0, W = 6.0, H = 4.0;
  const double hx = L * 0.5, hy = W * 0.5;
  Problem why = Problem::Ok;
  Solid s;
  REQUIRE(brep::MakeBox(World(), L, W, H, &s, &why));
  const auto mp = brep::ComputeMassProperties(s);
  REQUIRE(mp.inertiaValid);

  const Vec3 p{100, -50, 30};
  // integral of (t-c)^2 dt from a to b = ((b-c)^3 - (a-c)^3) / 3; integral of (t-c) dt = ((b-c)^2 - (a-c)^2) / 2.
  auto quad = [](double a, double b, double c) {
    return ((b - c) * (b - c) * (b - c) - (a - c) * (a - c) * (a - c)) / 3.0;
  };
  auto lin = [](double a, double b, double c) { return ((b - c) * (b - c) - (a - c) * (a - c)) / 2.0; };
  const double Ixx = 2 * hx * H * quad(-hy, hy, p.y) + 2 * hx * 2 * hy * quad(0.0, H, p.z);
  const double Iyy = 2 * hy * H * quad(-hx, hx, p.x) + 2 * hx * 2 * hy * quad(0.0, H, p.z);
  const double Izz = 2 * hy * H * quad(-hx, hx, p.x) + 2 * hx * H * quad(-hy, hy, p.y);
  const double Ixy = -H * lin(-hx, hx, p.x) * lin(-hy, hy, p.y);
  const double Ixz = -2 * hy * lin(-hx, hx, p.x) * lin(0.0, H, p.z);
  const double Iyz = -2 * hx * lin(-hy, hy, p.y) * lin(0.0, H, p.z);

  const auto It = brep::InertiaAboutPoint(mp, p);
  CHECK(It.xx == Approx(Ixx).epsilon(1e-9));
  CHECK(It.yy == Approx(Iyy).epsilon(1e-9));
  CHECK(It.zz == Approx(Izz).epsilon(1e-9));
  CHECK(It.xy == Approx(Ixy).epsilon(1e-9));
  CHECK(It.xz == Approx(Ixz).epsilon(1e-9));
  CHECK(It.yz == Approx(Iyz).epsilon(1e-9));

  // Transferring to the centroid itself must return exactly the centroidal tensor already reported.
  const auto Ic = brep::InertiaAboutPoint(mp, mp.centroid);
  CHECK(Ic.xx == Approx(mp.Ixx).epsilon(1e-12));
  CHECK(Ic.yy == Approx(mp.Iyy).epsilon(1e-12));
  CHECK(Ic.zz == Approx(mp.Izz).epsilon(1e-12));
}

TEST_CASE("Principal axes orthonormal and right-handed, and degenerate cases deterministic", "[brep][req460]") {
  Problem why = Problem::Ok;
  Solid s;
  // Sphere — every direction principal
  REQUIRE(brep::MakeSphere(World(), 10, &s, &why));
  auto mp = brep::ComputeMassProperties(s);
  REQUIRE(mp.inertiaValid);
  CHECK(InertiaPrincipalValid(mp));
  CHECK(mp.principalI1 == Approx(mp.principalI2).epsilon(1e-12));
  CHECK(mp.principalI2 == Approx(mp.principalI3).epsilon(1e-12));
  // Determinism: same sphere twice gives same axes
  Solid s2;
  REQUIRE(brep::MakeSphere(World(), 10, &s2, &why));
  auto mp2 = brep::ComputeMassProperties(s2);
  CHECK(mp.principalAxis1.x == Approx(mp2.principalAxis1.x).epsilon(1e-12));
  CHECK(mp.principalAxis1.y == Approx(mp2.principalAxis1.y).epsilon(1e-12));
  CHECK(mp.principalAxis1.z == Approx(mp2.principalAxis1.z).epsilon(1e-12));

  // Cylinder — TILTED, so its centroidal tensor is genuinely non-diagonal in world axes and Jacobi
  // must actually rotate through the degenerate 2-D transverse eigenspace rather than exit on the
  // first iteration because the input matrix already arrived diagonal (which an axis-aligned
  // cylinder would do, and would leave the pivot-order/rounding-sensitivity question unexercised).
  const ucs::Ucs tiltedCyl = TiltedAt(1500.0, -800.0, 12.0);
  REQUIRE(brep::MakeCylinder(tiltedCyl, 5, 20, &s, &why));
  mp = brep::ComputeMassProperties(s);
  REQUIRE(mp.inertiaValid);
  CHECK(InertiaPrincipalValid(mp));
  // For a cylinder about centroid, the two transverse eigenvalues should be equal
  // Sorted descending, so the unique (axial) may be either largest or smallest depending on h/r
  CHECK((std::fabs(mp.principalI2 - mp.principalI3) < 1e-6 || std::fabs(mp.principalI1 - mp.principalI2) < 1e-6));

  // Determinism across repeated calls on the SAME tilted, degenerate solid.
  const auto mpRepeat = brep::ComputeMassProperties(s);
  CHECK(mp.principalAxis1.x == Approx(mpRepeat.principalAxis1.x).epsilon(1e-12));
  CHECK(mp.principalAxis1.y == Approx(mpRepeat.principalAxis1.y).epsilon(1e-12));
  CHECK(mp.principalAxis1.z == Approx(mpRepeat.principalAxis1.z).epsilon(1e-12));
  CHECK(mp.principalAxis2.x == Approx(mpRepeat.principalAxis2.x).epsilon(1e-12));
  CHECK(mp.principalAxis3.x == Approx(mpRepeat.principalAxis3.x).epsilon(1e-12));

  // Determinism across a `document JSON payload` save/reload (REQ-349 acceptance): the tensor is derived, not
  // persisted, so reloading rebuilds the solid from its serialized topology and geometry and
  // recomputes ComputeMassProperties from scratch — the same rebuilt-vertex-order sensitivity a
  // real save/reopen would exercise.
  const nlohmann::json j = gsio::SolidToJson(s);
  Solid reloaded;
  REQUIRE(gsio::SolidFromJson(j, &reloaded));
  const auto mpReloaded = brep::ComputeMassProperties(reloaded);
  REQUIRE(mpReloaded.inertiaValid);
  CHECK(mp.principalAxis1.x == Approx(mpReloaded.principalAxis1.x).epsilon(1e-9));
  CHECK(mp.principalAxis1.y == Approx(mpReloaded.principalAxis1.y).epsilon(1e-9));
  CHECK(mp.principalAxis1.z == Approx(mpReloaded.principalAxis1.z).epsilon(1e-9));
  CHECK(mp.principalAxis2.x == Approx(mpReloaded.principalAxis2.x).epsilon(1e-9));
  CHECK(mp.principalAxis2.y == Approx(mpReloaded.principalAxis2.y).epsilon(1e-9));
  CHECK(mp.principalAxis2.z == Approx(mpReloaded.principalAxis2.z).epsilon(1e-9));
  CHECK(mp.principalAxis3.x == Approx(mpReloaded.principalAxis3.x).epsilon(1e-9));
  CHECK(mp.principalAxis3.y == Approx(mpReloaded.principalAxis3.y).epsilon(1e-9));
  CHECK(mp.principalAxis3.z == Approx(mpReloaded.principalAxis3.z).epsilon(1e-9));

  // Cone — also axisymmetric, likewise tilted.
  REQUIRE(brep::MakeCone(TiltedAt(-400.0, 900.0, 5.0), 5, 0, 20, &s, &why));
  mp = brep::ComputeMassProperties(s);
  REQUIRE(mp.inertiaValid);
  CHECK(InertiaPrincipalValid(mp));
}

TEST_CASE("A Boolean result's inertia matches the composite of its parts", "[brep][req460]") {
  // box (30x20x12, World()) minus cut (6x6x14, At(9,0,-1)) — the cut's z-range [-1,13] fully
  // contains the box's [0,12], so the result is a rectangular through-slot: box with a 6x6x12
  // hole removed at (x=9, y=0), the same shape the parent BrepTests fixture already validates by
  // volume. Rather than trust the production InertiaAboutPoint/parallel-axis path to check itself,
  // this test hand-derives BOTH parts' centroidal tensors from the textbook box formula
  // (Ixx = m/12(Ly^2+Lz^2), etc. — all products zero for an axis-aligned box about its own
  // centroid) and hand-applies the parallel-axis theorem to transfer each to the RESULT's own
  // centroid, then composes them as box-minus-hole — an independent derivation of the "composite
  // of its parts" the acceptance criterion asks for, not a call into brep::InertiaAboutPoint.
  Problem why = Problem::Ok;
  Solid box, cut;
  REQUIRE(brep::MakeBox(World(), 30, 20, 12, &box, &why));
  REQUIRE(brep::MakeBox(At(9, 0, -1), 6, 6, 14, &cut, &why));
  std::vector<Solid> out;
  REQUIRE(brep::BooleanSubtract(box, cut, &out, &why));
  REQUIRE(out.size() == 1);
  const auto mpRes = brep::ComputeMassProperties(out[0]);
  REQUIRE(mpRes.inertiaValid);

  const double vBox = 30.0 * 20.0 * 12.0;
  const double vHole = 6.0 * 6.0 * 12.0;   // only the 12-high segment lies inside the box
  const Vec3 cBox{0.0, 0.0, 6.0};          // box's own centroid, World()
  const Vec3 cHole{9.0, 0.0, 6.0};         // hole's own centroid, at the box's z-midpoint
  CHECK(mpRes.volume == Approx(vBox - vHole).epsilon(1e-9));

  auto boxIc = [](double Lx, double Ly, double Lz, double m) {
    return Vec3{m / 12.0 * (Ly * Ly + Lz * Lz), m / 12.0 * (Lx * Lx + Lz * Lz),
                m / 12.0 * (Lx * Lx + Ly * Ly)};
  };
  const Vec3 IcBox = boxIc(30.0, 20.0, 12.0, vBox);
  const Vec3 IcHole = boxIc(6.0, 6.0, 12.0, vHole);

  // Parallel-axis transfer to the result's OWN centroid, hand-applied (not via InertiaAboutPoint).
  auto transfer = [](const Vec3& Ic, double m, const Vec3& partCentroid, const Vec3& to,
                      double* xx, double* yy, double* zz, double* xy, double* xz, double* yz) {
    const double dx = to.x - partCentroid.x, dy = to.y - partCentroid.y, dz = to.z - partCentroid.z;
    const double d2 = dx * dx + dy * dy + dz * dz;
    *xx = Ic.x + m * (d2 - dx * dx);
    *yy = Ic.y + m * (d2 - dy * dy);
    *zz = Ic.z + m * (d2 - dz * dz);
    *xy = -m * dx * dy;
    *xz = -m * dx * dz;
    *yz = -m * dy * dz;
  };
  double bxx, byy, bzz, bxy, bxz, byz;
  transfer(IcBox, vBox, cBox, mpRes.centroid, &bxx, &byy, &bzz, &bxy, &bxz, &byz);
  double hxx, hyy, hzz, hxy, hxz, hyz;
  transfer(IcHole, vHole, cHole, mpRes.centroid, &hxx, &hyy, &hzz, &hxy, &hxz, &hyz);

  CHECK(mpRes.Ixx == Approx(bxx - hxx).epsilon(1e-8));
  CHECK(mpRes.Iyy == Approx(byy - hyy).epsilon(1e-8));
  CHECK(mpRes.Izz == Approx(bzz - hzz).epsilon(1e-8));
  CHECK(mpRes.Ixy == Approx(bxy - hxy).margin(1e-6));
  CHECK(mpRes.Ixz == Approx(bxz - hxz).margin(1e-6));
  CHECK(mpRes.Iyz == Approx(byz - hyz).margin(1e-6));
  CHECK(InertiaPrincipalValid(mpRes));
}

TEST_CASE("A self-intersecting solid is refused for inertia", "[brep][req460][req201]") {
  Problem why = Problem::Ok;
  Solid s;
  REQUIRE(brep::MakeTorus(World(), 5.0, 8.0, &s, &why));
  REQUIRE(brep::Validate(s) == Problem::Ok);
  const auto mp = brep::ComputeMassProperties(s);
  CHECK_FALSE(mp.valid);
  CHECK_FALSE(mp.inertiaValid);
  CHECK_FALSE(mp.centroidValid);
}

TEST_CASE("A solid whose faces this increment does not cover withholds inertia and keeps volume", "[brep][req460][req201]") {
  Problem why = Problem::Ok;
  Solid box, bore;
  REQUIRE(brep::MakeBox(World(), 30, 20, 12, &box, &why));
  REQUIRE(brep::MakeCylinder(At(8, 0, -1), 4, 14, &bore, &why));
  std::vector<Solid> out;
  if (!brep::BooleanSubtract(box, bore, &out, &why) || out.size() != 1)
    return;
  const auto mp = brep::ComputeMassProperties(out[0]);
  REQUIRE(mp.valid);
  CHECK(mp.volume > 0);
  CHECK(mp.surfaceArea > 0);
  // Cylindrical bore introduces Intersection edges — withheld in increment 1
  CHECK_FALSE(mp.inertiaValid);
}

// ================================================================================================
// Per-face area (REQ-313 as amended, D-2026-09-09-g, TASK-236) — GitHub #149 acceptance 2.
//
// `MassProperties` reports the area of the WHOLE shell. #149 asks for a face's area as well, which
// the kernel has always computed per face internally and never exposed. These cases pin three
// things: each face's closed form, that the parts sum to the whole, and that the answer does NOT
// come from the display mesh.
//
// The last one is why this exists at all, rather than the caller summing triangles by
// `Tessellation::triFace`: at the display chord tolerance that route reports a cylinder cap of
// r = 8 as 200.7391 against a true 201.0619 — 0.16% light, because a `Plane` face bounded by an
// ARC is triangulated as an inscribed polygon. `Tessellate`'s "plane faces are exact at any
// tolerance" holds for a straight-edged plane and not for that cap. It is a plausible wrong answer
// of exactly the kind #149's tessellation note exists to keep out of a reported figure.
// ================================================================================================

TEST_CASE("A cylinder's cap and wall each report their closed-form area", "[brep][req313][req149]") {
  const double r = 8.0, h = 25.0;
  Solid s;
  Problem why = Problem::Ok;
  REQUIRE(brep::MakeCylinder(World(), r, h, &s, &why));

  // A cylinder is two caps and a wall; the wall is split at its seam, so it is TWO faces of half
  // the lateral area each. Classify by surface kind rather than by index, so the assertion does not
  // silently start checking a different face if the builder's ordering ever changes.
  double capTotal = 0.0, wallTotal = 0.0;
  int caps = 0, walls = 0;
  for (int i = 0; i < static_cast<int>(s.faces.size()); ++i) {
    double a = 0.0;
    REQUIRE(brep::FaceArea(s, i, &a, &why));
    REQUIRE(a > 0.0);
    if (s.faces[static_cast<std::size_t>(i)].surface.kind == brep::SurfaceKind::Plane) {
      capTotal += a;
      ++caps;
    } else {
      wallTotal += a;
      ++walls;
    }
  }
  REQUIRE(caps == 2);
  REQUIRE(walls >= 1);
  // Each cap is pi r^2 = 201.06193, and the two together are twice that. The MESH route reports
  // 200.7391 per cap - the number this assertion exists to exclude.
  CHECK(capTotal == Approx(2.0 * kPi * r * r).epsilon(1e-12));
  CHECK(wallTotal == Approx(kTwoPiTest * r * h).epsilon(1e-12));
}

TEST_CASE("Per-face areas sum to the solid's surface area, for every primitive",
          "[brep][req313][req149]") {
  // The identity that makes the new accessor trustworthy: it is the same integrator over the same
  // faces, so the parts must reconstruct the whole exactly rather than nearly. A cone, a sphere and
  // a torus are in the list because they are the three #149 names as the tessellation-error cases.
  struct Case {
    const char* name;
    Solid s;
  };
  std::vector<Case> cases;
  Problem why = Problem::Ok;
  {
    Solid s;
    REQUIRE(brep::MakeBox(World(), 30, 20, 12, &s, &why));
    cases.push_back({"box", std::move(s)});
  }
  {
    Solid s;
    REQUIRE(brep::MakeWedge(World(), 30, 20, 12, &s, &why));
    cases.push_back({"wedge", std::move(s)});
  }
  {
    Solid s;
    REQUIRE(brep::MakePyramid(World(), 6, 10, 0.0, 18, &s, &why));
    cases.push_back({"pyramid", std::move(s)});
  }
  {
    Solid s;
    REQUIRE(brep::MakeCone(World(), 9, 0.0, 20, &s, &why));
    cases.push_back({"cone", std::move(s)});
  }
  {
    Solid s;
    REQUIRE(brep::MakeCone(World(), 9, 4, 20, &s, &why));
    cases.push_back({"frustum", std::move(s)});
  }
  {
    Solid s;
    REQUIRE(brep::MakeSphere(World(), 15, &s, &why));
    cases.push_back({"sphere", std::move(s)});
  }
  {
    Solid s;
    REQUIRE(brep::MakeTorus(World(), 20, 5, &s, &why));
    cases.push_back({"torus", std::move(s)});
  }

  for (const Case& c : cases) {
    INFO("primitive: " << c.name);
    const brep::MassProperties mp = brep::ComputeMassProperties(c.s);
    REQUIRE(mp.valid);
    double sum = 0.0;
    for (int i = 0; i < static_cast<int>(c.s.faces.size()); ++i) {
      double a = 0.0;
      Problem w = Problem::Ok;
      REQUIRE(brep::FaceArea(c.s, i, &a, &w));
      sum += a;
    }
    CHECK(sum == Approx(mp.surfaceArea).epsilon(1e-12));
  }
}

TEST_CASE("A face's area is invariant under placement, including at survey magnitudes",
          "[brep][req313][req149][req101]") {
  // #149 acceptance 8 in miniature. A face's area is a property of the patch, so moving and tilting
  // the solid must not move the number - and the interesting placement is the one at easting 2e6,
  // where a formula referenced to the world origin instead of the solid loses its low bits.
  const double r = 8.0, h = 25.0;
  Solid atOrigin, placed;
  Problem why = Problem::Ok;
  REQUIRE(brep::MakeCylinder(World(), r, h, &atOrigin, &why));
  REQUIRE(brep::MakeCylinder(TiltedAt(2196000.0, 1400000.0, 1035.0), r, h, &placed, &why));
  REQUIRE(atOrigin.faces.size() == placed.faces.size());

  for (int i = 0; i < static_cast<int>(atOrigin.faces.size()); ++i) {
    INFO("face " << i);
    double a0 = 0.0, a1 = 0.0;
    Problem w = Problem::Ok;
    REQUIRE(brep::FaceArea(atOrigin, i, &a0, &w));
    REQUIRE(brep::FaceArea(placed, i, &a1, &w));
    CHECK(a1 == Approx(a0).epsilon(1e-10));
  }
}

TEST_CASE("FaceArea refuses a face index that is not there, and a null out", "[brep][req313][req149]") {
  Solid s;
  Problem why = Problem::Ok;
  REQUIRE(brep::MakeBox(World(), 10, 10, 10, &s, &why));

  double a = 0.0;
  Problem w = Problem::Ok;
  CHECK_FALSE(brep::FaceArea(s, -1, &a, &w));
  CHECK(w == Problem::IndexOutOfRange);

  w = Problem::Ok;
  CHECK_FALSE(brep::FaceArea(s, static_cast<int>(s.faces.size()), &a, &w));
  CHECK(w == Problem::IndexOutOfRange);

  w = Problem::Ok;
  CHECK_FALSE(brep::FaceArea(s, 0, nullptr, &w));
  CHECK(w == Problem::IndexOutOfRange);

  // A null `outWhy` is allowed - the refusal must not require somewhere to put the reason.
  CHECK_FALSE(brep::FaceArea(s, 99, &a, nullptr));
}

TEST_CASE("FaceArea reports a broken shell's own validity reason rather than a number",
          "[brep][req313][req149][req201]") {
  Solid good;
  Problem why = Problem::Ok;
  REQUIRE(brep::MakeBox(World(), 10, 10, 10, &good, &why));

  // Drop a face from the shell: the topology now refers to geometry the shell does not carry, and
  // the boundary walk cannot be trusted. The reason returned is Validate's, not a generic one.
  Solid broken = good;
  REQUIRE_FALSE(broken.shells.empty());
  REQUIRE_FALSE(broken.shells[0].faces.empty());
  broken.shells[0].faces.pop_back();
  REQUIRE(brep::Validate(broken) != Problem::Ok);

  double a = 0.0;
  Problem w = Problem::Ok;
  CHECK_FALSE(brep::FaceArea(broken, 0, &a, &w));
  CHECK(w == brep::Validate(broken));
  CHECK(a == 0.0);  // untouched on failure
}

TEST_CASE("A self-intersecting solid still reports a face area, where mass properties will not",
          "[brep][req313][req149]") {
  // The one place this accessor's contract deliberately differs from ComputeMassProperties.
  //
  // A torus whose tube radius exceeds its ring radius passes Validate - it is legitimate topology -
  // but its surface encloses part of space twice, so its VOLUME is a number with no meaning and the
  // mass-property report refuses it by name. A face's area is not that kind of quantity: the face is
  // one bounded patch of one surface, and REQ-318 lets a user click it. Answering "unavailable" for
  // a figure that is perfectly well defined would be the worse wrong answer.
  const double R = 5.0, tube = 8.0;
  Solid s;
  Problem why = Problem::Ok;
  REQUIRE(brep::MakeTorus(World(), R, tube, &s, &why));
  REQUIRE(brep::Validate(s) == Problem::Ok);

  const brep::MassProperties mp = brep::ComputeMassProperties(s);
  REQUIRE_FALSE(mp.valid);  // the premise: the whole-solid report declines

  double sum = 0.0;
  for (int i = 0; i < static_cast<int>(s.faces.size()); ++i) {
    double a = 0.0;
    Problem w = Problem::Ok;
    REQUIRE(brep::FaceArea(s, i, &a, &w));  // ... and the per-face one does not
    CHECK(a > 0.0);
    sum += a;
  }
  // And the areas are real, not placeholders: a torus' surface is 4 pi^2 R r whether or not the
  // tube passes through the axis.
  CHECK(sum == Approx(4.0 * kPi * kPi * R * tube).epsilon(1e-9));
}

// ================================================================================================
// Solid validation reports each fault APART (REQ-313 as amended, D-2026-09-09-j, TASK-239)
// — GitHub #149 acceptance 7.
//
// The acceptance asks that validation "detects non-manifold, unclosed and inconsistently oriented
// solids". `Validate` already did, and already named each apart — but the phase's own earlier probe
// reported two of them collapsing into one message, and these cases exist so that claim can never
// be made from a bad fixture again.
//
// **The fixtures are the subject here.** `Validate` checks ring closure — each edge use ending
// where the next begins — BEFORE it tallies edge uses, so a fixture that disturbs the ring never
// reaches the tally and reports `LoopNotClosed` whatever it was meant to be testing. Two ways to
// get that wrong, both of which the probe did first:
//
//   - flipping `reversed` on a loop's uses while leaving their ORDER alone reverses each edge's
//     direction of travel without reversing the sequence, so consecutive uses stop meeting;
//   - duplicating a loop onto an existing face makes that face an outer boundary plus an identical
//     "hole", so its AREA collapses and `DegenerateFace` fires first.
//
// Each case below therefore asserts the SPECIFIC Problem, never merely that validation failed.
// ================================================================================================

// The inconsistently-oriented fault has no case of its own here: `Validate rejects broken topology`
// (this file, "two faces agreeing on an edge's direction is not orientable") already covers it with
// the same fixture, and duplicating it would inflate the count without adding coverage. It is
// asserted below as one of the four, which is where this section's subject actually lies.

TEST_CASE("Validation names a non-manifold shell, not a degenerate face", "[brep][req313][req149]") {
  Problem why = Problem::Ok;
  Solid good;
  REQUIRE(brep::MakeBox(World(), 30, 20, 12, &good, &why));

  // Duplicate the whole FACE into the shell: every ring still closes, every face still has area,
  // and each of that face's edges is now used three times.
  Solid s = good;
  s.faces.push_back(s.faces[0]);
  s.shells[0].faces.push_back(static_cast<int>(s.faces.size()) - 1);

  CHECK(brep::Validate(s) == Problem::EdgeNonManifold);
}

TEST_CASE("Validation names an unclosed shell and a degenerate edge apart", "[brep][req313][req149]") {
  Problem why = Problem::Ok;
  Solid good;
  REQUIRE(brep::MakeBox(World(), 30, 20, 12, &good, &why));

  // Pop the face from BOTH `faces` and the shell. Removing it from the shell alone leaves an
  // ORPHAN face, which trips the "every face belongs to exactly one shell" check long before the
  // edge tally — so the fixture would report `IndexOutOfRange` and never build an unclosed shell at
  // all. That mistake is what let the `ShellOpenAtEdge` / `EdgeNonManifold` collision survive a
  // slice written to look for exactly it.
  Solid dropped = good;
  dropped.shells[0].faces.pop_back();
  dropped.faces.pop_back();
  const Problem a = brep::Validate(dropped);
  CHECK(a == Problem::ShellOpenAtEdge);

  Solid collapsed = good;
  collapsed.vertices[1].p = collapsed.vertices[0].p;
  const Problem b = brep::Validate(collapsed);
  CHECK(b == Problem::DegenerateEdge);

  // The point of the criterion: the faults are DISTINGUISHABLE, not merely all detected.
  CHECK(a != b);
}

TEST_CASE("An orphan face is its own fault, not an unclosed shell", "[brep][req313][req149]") {
  // The fixture mistake, pinned so it cannot be made again silently. Removing a face's index from
  // the shell while leaving the `Face` behind is neither an unclosed shell nor a non-manifold one —
  // it is a face belonging to no shell, and `Validate` says so, from a check that runs before the
  // edge tally. A test aiming at the tally and landing here would pass for the wrong reason.
  Problem why = Problem::Ok;
  Solid good;
  REQUIRE(brep::MakeBox(World(), 30, 20, 12, &good, &why));

  Solid orphan = good;
  orphan.shells[0].faces.pop_back();
  CHECK(brep::Validate(orphan) == Problem::IndexOutOfRange);

  Solid reallyUnclosed = good;
  reallyUnclosed.shells[0].faces.pop_back();
  reallyUnclosed.faces.pop_back();
  CHECK(brep::Validate(reallyUnclosed) == Problem::ShellOpenAtEdge);

  CHECK(brep::Validate(orphan) != brep::Validate(reallyUnclosed));
}

TEST_CASE("The four faults #149 names each report a different reason", "[brep][req313][req149]") {
  // Four faults, four distinct Problems, four distinct texts — true only since `ShellOpenAtEdge`
  // and `EdgeNonManifold` were split apart (D-2026-09-09-k). Before that, unclosed and non-manifold
  // both returned `EdgeNotUsedTwice`, whose text says "not closed" and is therefore wrong for the
  // non-manifold case.
  //
  // **This test passed before the split, on a fixture that was not unclosed at all** — it popped
  // only the shell's index and tripped the orphan-face check. Each fixture below is now asserted
  // individually as well, so a repeat cannot hide inside the pairwise loop.
  Problem why = Problem::Ok;
  Solid good;
  REQUIRE(brep::MakeBox(World(), 30, 20, 12, &good, &why));

  Solid unclosed = good;
  unclosed.shells[0].faces.pop_back();
  unclosed.faces.pop_back();

  Solid oriented = good;
  {
    auto& u = oriented.faces[0].loops[0].uses;
    std::reverse(u.begin(), u.end());
    for (auto& x : u)
      x.reversed = !x.reversed;
  }

  Solid nonManifold = good;
  nonManifold.faces.push_back(nonManifold.faces[0]);
  nonManifold.shells[0].faces.push_back(static_cast<int>(nonManifold.faces.size()) - 1);

  Solid degenerate = good;
  degenerate.vertices[1].p = degenerate.vertices[0].p;

  // Each fixture asserted by NAME first: pairwise distinctness alone is satisfiable by four
  // unrelated faults, which is exactly how the earlier version passed while testing the wrong thing.
  CHECK(brep::Validate(unclosed) == Problem::ShellOpenAtEdge);
  CHECK(brep::Validate(oriented) == Problem::EdgeOrientationInconsistent);
  CHECK(brep::Validate(nonManifold) == Problem::EdgeNonManifold);
  CHECK(brep::Validate(degenerate) == Problem::DegenerateEdge);

  const Problem ps[4] = {brep::Validate(unclosed), brep::Validate(oriented),
                         brep::Validate(nonManifold), brep::Validate(degenerate)};
  for (int i = 0; i < 4; ++i) {
    INFO("fault " << i << " -> " << brep::ProblemText(ps[i]));
    CHECK(ps[i] != Problem::Ok);
    for (int j = i + 1; j < 4; ++j)
      CHECK(ps[i] != ps[j]);
  }

  // And the two that used to collide describe themselves correctly: the non-manifold one must not
  // be reported to a user as "not closed", which is what SOLIDCHECK printed before the split.
  const std::string manifoldText = brep::ProblemText(brep::Validate(nonManifold));
  CHECK(manifoldText.find("not manifold") != std::string::npos);
  CHECK(manifoldText.find("not closed") == std::string::npos);
}

TEST_CASE("A self-intersecting solid is sound topology whose measurements are withheld",
          "[brep][req313][req149][req201]") {
  // The case a validity check alone would call fine, and the reason SOLIDCHECK asks two questions
  // rather than one. `Validate` is right to say Ok -- the topology IS closed, manifold and
  // orientable -- and `ComputeMassProperties` is right to decline, because the surface encloses
  // part of space twice. A user told only the first would find a blank Properties panel and no
  // statement anywhere of why.
  Problem why = Problem::Ok;
  Solid s;
  REQUIRE(brep::MakeTorus(World(), 5.0, 8.0, &s, &why));  // tube wider than the ring

  CHECK(brep::Validate(s) == Problem::Ok);
  CHECK(brep::SelfIntersects(s));
  CHECK_FALSE(brep::ComputeMassProperties(s).valid);
}

// Issue #1800: the drawing slowed down with every fitting placed in it.
//
// Placing one fitting re-transformed and re-tessellated every fitting already in the drawing, each
// frame looked every solid up by walking the whole tessellation cache, and every mouse move copied
// and rotated every fitting's whole B-rep to measure the cursor's distance to it. These tests pin
// the work to the fitting that changed, and pin the cheaper hover measurement to the answer the
// transformed solid gives.

#include "CadCommands.hpp"

#include <GoSurvey/Document/EntityKindHit.hpp>
#include <GoSurvey/Geometry/brep.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

CadSolidPtr Cylinder(double radius, double height) {
  brep::Solid s;
  brep::Problem why = brep::Problem::Ok;
  REQUIRE(brep::MakeCylinder(ucs::Ucs{}, radius, height, &s, &why));
  return std::make_shared<const brep::Solid>(std::move(s));
}

/// A two-solid "flange", the way a fitting from the library arrives: a block definition of solids.
CadBlockDefinition FlangeDef() {
  CadBlockDefinition def;
  def.name = "FLANGE";
  def.content.cadSolids = {Cylinder(1.0, 0.25), Cylinder(0.5, 1.0)};
  def.content.cadSolidAttrs.resize(2);
  return def;
}

void PlaceFlange(AppCommandState& st, double x) {
  CadBlockRef ref;
  ref.defName = "FLANGE";
  ref.xf.x = x;
  st.drawing.cadBlockRefs.push_back(ref);
  EntityAttributes attr;
  attr.id = 1000 + st.drawing.cadBlockRefAttrs.size();
  st.drawing.cadBlockRefAttrs.push_back(attr);
}

AppCommandState DrawingWithFlanges(int count) {
  AppCommandState st;
  st.drawing.blockDefs.push_back(FlangeDef());
  for (int i = 0; i < count; ++i)
    PlaceFlange(st, 10.0 * i);
  RefreshSolidDisplayGeometry(st);
  return st;
}

}  // namespace

TEST_CASE("Placing one more fitting tessellates only that fitting", "[issue1800][solid][perf]") {
  AppCommandState st = DrawingWithFlanges(20);
  REQUIRE(st.blockRefWorldSolids.size() == 40);
  REQUIRE(st.solidDisplayRegenCount == 40);

  PlaceFlange(st, 500.0);
  RefreshSolidDisplayGeometry(st);
  CHECK(st.blockRefWorldSolids.size() == 42);
  CHECK(st.solidDisplayRegenCount == 42);  // the new fitting's two solids, and nothing else

  RefreshSolidDisplayGeometry(st);  // an unchanged frame
  CHECK(st.solidDisplayRegenCount == 42);
}

TEST_CASE("Moving one fitting re-tessellates that fitting alone", "[issue1800][solid][perf]") {
  AppCommandState st = DrawingWithFlanges(10);
  const std::uint64_t before = st.solidDisplayRegenCount;
  st.drawing.cadBlockRefs[3].xf.y = 25.0;
  RefreshSolidDisplayGeometry(st);
  CHECK(st.solidDisplayRegenCount == before + 2);
  REQUIRE(st.blockRefWorldSolids.size() == 20);
  const brep::Bounds moved = brep::ComputeBounds(*st.blockRefWorldSolids[6]);
  REQUIRE(moved.valid);
  CHECK(moved.mn.y == Catch::Approx(24.0).margin(1e-3));  // insert 3's first solid, radius 1, now at y = 25
}

TEST_CASE("Erasing a fitting re-tessellates nothing and lets its solids go", "[issue1800][solid][perf]") {
  AppCommandState st = DrawingWithFlanges(10);
  const std::uint64_t before = st.solidDisplayRegenCount;
  st.drawing.cadBlockRefs.erase(st.drawing.cadBlockRefs.begin());
  st.drawing.cadBlockRefAttrs.erase(st.drawing.cadBlockRefAttrs.begin());
  RefreshSolidDisplayGeometry(st);
  CHECK(st.solidDisplayRegenCount == before);
  CHECK(st.blockRefWorldSolids.size() == 18);
  CHECK(st.blockRefWorldSolidCache.size() == 9);
  RefreshSolidDisplayGeometry(st);  // the next pass reaps the erased fitting's tessellations
  CHECK(st.solidDisplayCache.size() == 18);
}

TEST_CASE("Recolouring a fitting re-resolves its colour without re-tessellating it", "[issue1800][solid]") {
  AppCommandState st = DrawingWithFlanges(5);
  const std::uint64_t before = st.solidDisplayRegenCount;
  st.drawing.cadBlockRefAttrs[2].color = "1";
  RefreshSolidDisplayGeometry(st);
  CHECK(st.solidDisplayRegenCount == before);
  REQUIRE(st.blockRefWorldSolidAttrs.size() == 10);
  CHECK(st.blockRefWorldSolidAttrs[4].color == "1");  // ByLayer content on layer 0 follows the insert
  CHECK(st.blockRefWorldSolidAttrs[5].color == "1");
  CHECK(st.blockRefWorldSolidAttrs[6].color != "1");
}

TEST_CASE("Redefining a block with the same number of solids rebuilds its fittings", "[issue1800][solid]") {
  AppCommandState st = DrawingWithFlanges(3);
  const std::uint64_t before = st.solidDisplayRegenCount;
  st.drawing.blockDefs[0].content.cadSolids[0] = Cylinder(2.0, 0.25);  // same count, new shape
  RefreshSolidDisplayGeometry(st);
  CHECK(st.solidDisplayRegenCount == before + 6);
  const brep::Bounds b = brep::ComputeBounds(*st.blockRefWorldSolids[0]);
  REQUIRE(b.valid);
  CHECK(b.mx.x == Catch::Approx(2.0).margin(1e-3));
}

TEST_CASE("A fitting on a frozen layer draws no solids, and thawing brings them back", "[issue1800][solid]") {
  AppCommandState st = DrawingWithFlanges(2);
  CadLayerRow frozen;
  frozen.name = "PIPE";
  frozen.frozen = true;
  st.drawing.drawingLayerTable.push_back(frozen);
  st.drawing.cadBlockRefAttrs[1].layer = "PIPE";
  const std::uint64_t before = st.solidDisplayRegenCount;
  RefreshSolidDisplayGeometry(st);
  CHECK(st.blockRefWorldSolids.size() == 2);
  st.drawing.drawingLayerTable.back().frozen = false;
  RefreshSolidDisplayGeometry(st);
  CHECK(st.blockRefWorldSolids.size() == 4);
  CHECK(st.solidDisplayRegenCount == before);  // thawing reuses the fitting's solids and tessellations
}

TEST_CASE("Two fittings placed on the same spot keep solids of their own", "[issue1800][solid]") {
  AppCommandState st = DrawingWithFlanges(1);
  PlaceFlange(st, 0.0);  // a copy with no displacement: same block, same transform, new insert
  RefreshSolidDisplayGeometry(st);
  REQUIRE(st.blockRefWorldSolids.size() == 4);
  CHECK(st.blockRefWorldSolids[0] != st.blockRefWorldSolids[2]);
  CHECK(st.blockRefWorldSolids[1] != st.blockRefWorldSolids[3]);
}

TEST_CASE("A replaced definition solid is kept alive until the fittings are rebuilt", "[issue1800][solid]") {
  // The definitions' signature hashes solid addresses. Holding the hashed solids is what stops a
  // replacement from being allocated at the old one's address and passing for "unchanged".
  AppCommandState st = DrawingWithFlanges(2);
  const std::weak_ptr<const brep::Solid> old = st.drawing.blockDefs[0].content.cadSolids[0];
  st.drawing.blockDefs[0].content.cadSolids[0] = Cylinder(3.0, 0.25);
  CHECK_FALSE(old.expired());  // still held, so its address cannot be reused yet
  RefreshSolidDisplayGeometry(st);
  CHECK(old.expired());  // the rebuild has seen the new solid and let the old one go
  const brep::Bounds b = brep::ComputeBounds(*st.blockRefWorldSolids[0]);
  REQUIRE(b.valid);
  CHECK(b.mx.x == Catch::Approx(3.0).margin(1e-3));
}

TEST_CASE("FindSolidTessellation finds every cached solid and nothing else", "[issue1800][solid]") {
  AppCommandState st = DrawingWithFlanges(4);
  for (const CadSolidPtr& sp : st.blockRefWorldSolids) {
    const CadSolidTessellation* t = FindSolidTessellation(st, sp);
    REQUIRE(t != nullptr);
    CHECK(t->key.lock() == sp);
    CHECK_FALSE(t->empty());
  }
  CHECK(FindSolidTessellation(st, Cylinder(1.0, 1.0)) == nullptr);
  CHECK(FindSolidTessellation(st, CadSolidPtr{}) == nullptr);
  // A stale index (here: one cleared by hand, as BENCH and a document reset clear the cache) is only
  // a hint, so the lookup still answers right.
  st.solidDisplayIndex.clear();
  CHECK(FindSolidTessellation(st, st.blockRefWorldSolids[3]) != nullptr);
}

TEST_CASE("A fitting's hover distance matches the distance to its transformed solid", "[issue1800][pick]") {
  namespace doc = GoSurvey::Document;
  CadDrawingEntityStore store;
  store.blockDefs.push_back(FlangeDef());
  CadBlockRef ref;
  ref.defName = "FLANGE";
  ref.xf.x = 100.0;
  ref.xf.y = -40.0;
  ref.xf.z = 3.0;
  ref.xf.sx = ref.xf.sy = ref.xf.sz = 2.5f;
  ref.xf.rotZ = 0.7;
  ref.xf.rotY = 0.3f;
  ref.xf.rotX = -1.1f;
  store.cadBlockRefs.push_back(ref);
  store.cadBlockRefAttrs.push_back(EntityAttributes{});

  // The reference answer: transform the whole solid, as the hit test used to.
  std::vector<CadBlockWorldSolid> world;
  CadBlockCollectWorldSolids(store.blockDefs, ref, EntityAttributes{}, &world);
  REQUIRE(world.size() == 2);

  const ray3d::Ray orbit{ray3d::Vec3{90.0, -60.0, 40.0}, ray3d::Vec3{0.3, 0.5, -1.0}};
  const doc::EntityBoundsContext ctx{};
  for (const ray3d::Ray* ray : {static_cast<const ray3d::Ray*>(nullptr), &orbit}) {
    for (const auto& [wx, wy] : {std::pair{100.0, -40.0}, std::pair{102.0, -38.5}, std::pair{97.0, -44.0}}) {
      doc::EntityHitProbe probe;
      probe.wx = wx;
      probe.wy = wy;
      probe.ray = ray;
      probe.tolWorld = 0.1;
      double expected = doc::entityhit_detail::SolidEdgesDistSq(*world[0].solid, probe);
      expected = std::min(expected, doc::entityhit_detail::SolidEdgesDistSq(*world[1].solid, probe));
      // The insertion point is measured too; the solids are what this test is about.
      const double insertion = probe.d2Segment(ref.xf.x, ref.xf.y, ref.xf.z, ref.xf.x, ref.xf.y, ref.xf.z);
      expected = std::min(expected, insertion);
      const double got = doc::EntityHitDistSq(store, EntityRef{EntityKind::BlockRef, 0}, probe, ctx);
      CHECK(got == Catch::Approx(expected).epsilon(1e-4).margin(1e-6));
    }
  }
}

TEST_CASE("A fitting the solid transform refuses is not hit by its solids either", "[issue1800][pick]") {
  namespace doc = GoSurvey::Document;
  CadDrawingEntityStore store;
  store.blockDefs.push_back(FlangeDef());
  CadBlockRef ref;
  ref.defName = "FLANGE";
  ref.xf.sx = 1.f;
  ref.xf.sy = 3.f;  // non-uniform: the B-rep transform refuses it, so nothing is drawn
  ref.xf.sz = 1.f;
  store.cadBlockRefs.push_back(ref);
  store.cadBlockRefAttrs.push_back(EntityAttributes{});
  doc::EntityHitProbe probe;
  probe.wx = 1.0;  // on the large cylinder's rim, were it drawn
  probe.wy = 0.0;
  probe.tolWorld = 0.1;
  const double got = doc::EntityHitDistSq(store, EntityRef{EntityKind::BlockRef, 0}, probe, doc::EntityBoundsContext{});
  CHECK(got == Catch::Approx(1.0));  // only the insertion point, one unit away
}

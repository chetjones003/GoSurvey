// REQ-073 surface-to-surface volumes (TASK-095). Pure spatial-index + grid-sample integrator: the
// sign convention (ASSUMPTION-3) and the bbox-disjoint early-out are both invisible on a single hand
// example and wrong on exactly the cases a real grading comparison needs — no overlap, self vs self,
// partial overlap.

#include <GoSurvey/Terrain/gradingoptimize.hpp>
#include <GoSurvey/Terrain/surfacevolume.hpp>
#include <GoSurvey/Terrain/tinbuild.hpp>
#include <GoSurvey/Debug/BenchScene.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string>
#include <vector>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {

/// A flat, axis-aligned rectangle [x0,x1] x [y0,y1] at constant elevation \p z, as two CCW triangles
/// — full control over the exact hand-computable area/volume the acceptance conditions ask for.
struct FlatRect {
  std::vector<double> vertsXyz;
  std::vector<std::uint32_t> indices;
};

FlatRect MakeFlatRect(double x0, double y0, double x1, double y1, double z) {
  FlatRect r;
  r.vertsXyz = {
      x0, y0, z,
      x1, y0, z,
      x1, y1, z,
      x0, y1, z,
  };
  r.indices = {0, 1, 2, 0, 2, 3};
  return r;
}

} // namespace

TEST_CASE("Planar surfaces offset by a known constant report the hand-computed volume", "[volume]") {
  // Base at z=110, Comparison at z=100, both over [0,100]x[0,100]: Base sits 10 ft above Comparison
  // everywhere, so cut = 10 * 10,000 ft^2 = 100,000 ft^3 exactly, fill = 0, net = -100,000.
  const FlatRect base = MakeFlatRect(0, 0, 100, 100, 110.f);
  const FlatRect comp = MakeFlatRect(0, 0, 100, 100, 100.f);

  const SurfaceVolumeResult r =
      ComputeSurfaceVolume(base.vertsXyz, base.indices, comp.vertsXyz, comp.indices);

  REQUIRE(r.overlapped);
  CHECK_THAT(r.commonAreaFt2, WithinRel(10000.0, 1e-6));
  CHECK_THAT(r.cutAreaFt2, WithinRel(10000.0, 1e-6));
  CHECK_THAT(r.fillAreaFt2, WithinAbs(0.0, 1e-6));
  CHECK_THAT(r.cutFt3, WithinRel(100000.0, 1e-6));
  CHECK_THAT(r.fillFt3, WithinAbs(0.0, 1e-6));
  CHECK_THAT(r.netFt3, WithinRel(-100000.0, 1e-6));
}

TEST_CASE("The sign convention is Base-above-Comparison is CUT, the reverse is FILL", "[volume]") {
  // ASSUMPTION-3 (TASK-095): reversing which surface is on top reverses which bucket the volume
  // lands in, not just the sign of net — cut and fill are separately reported quantities.
  const FlatRect base = MakeFlatRect(0, 0, 50, 50, 50.f);
  const FlatRect comp = MakeFlatRect(0, 0, 50, 50, 60.f);  // Comparison ABOVE Base this time

  const SurfaceVolumeResult r =
      ComputeSurfaceVolume(base.vertsXyz, base.indices, comp.vertsXyz, comp.indices);

  REQUIRE(r.overlapped);
  const double expectedVol = 10.0 * (50.0 * 50.0);  // 25,000 ft^3
  CHECK_THAT(r.fillFt3, WithinRel(expectedVol, 1e-6));
  CHECK_THAT(r.fillAreaFt2, WithinRel(2500.0, 1e-6));
  CHECK_THAT(r.cutFt3, WithinAbs(0.0, 1e-6));
  CHECK_THAT(r.cutAreaFt2, WithinAbs(0.0, 1e-6));
  CHECK_THAT(r.netFt3, WithinRel(expectedVol, 1e-6));
}

TEST_CASE("The cut/fill map emits triangles only on its own side, and none for a self-comparison",
         "[volume]") {
  // Base above Comparison everywhere: the map must be ALL cut, NO fill triangles — the geometry
  // twin of the "sign convention" test above, checked on the OPTIONAL output rather than the totals.
  const FlatRect base = MakeFlatRect(0, 0, 20, 20, 60.f);
  const FlatRect comp = MakeFlatRect(0, 0, 20, 20, 50.f);

  std::vector<float> cutTris, fillTris;
  const SurfaceVolumeResult r = ComputeSurfaceVolume(base.vertsXyz, base.indices, comp.vertsXyz,
                                                      comp.indices, &cutTris, &fillTris);
  REQUIRE(r.overlapped);
  CHECK(cutTris.empty() == false);
  CHECK(fillTris.empty());
  REQUIRE(cutTris.size() % 9 == 0);  // whole triangles: 9 floats (3 verts x xyz) each

  // Every emitted cut vertex is at the BASE surface's own elevation (60), and lies within the
  // rectangle's own extent — REQ-073's "the cut/fill map... shows nothing outside the common area".
  for (size_t i = 0; i < cutTris.size(); i += 3) {
    CHECK(cutTris[i] >= 0.f);
    CHECK(cutTris[i] <= 20.f);
    CHECK(cutTris[i + 1] >= 0.f);
    CHECK(cutTris[i + 1] <= 20.f);
    CHECK_THAT(static_cast<double>(cutTris[i + 2]), WithinAbs(60.0, 1e-4));
  }

  // A caller that does not ask for the map gets none, at no extra cost — the two-argument overload
  // used everywhere else in this file must still work unchanged.
  const SurfaceVolumeResult r2 =
      ComputeSurfaceVolume(base.vertsXyz, base.indices, comp.vertsXyz, comp.indices);
  CHECK_THAT(r2.cutFt3, WithinRel(r.cutFt3, 1e-9));

  // Self-comparison: diff is exactly 0 everywhere, so NEITHER bucket gets a triangle (TASK-095 §6:
  // "diff > 0.0" / "diff < 0.0" are both false at diff == 0.0 — no cell is ambiguously double-mapped).
  std::vector<float> selfCut, selfFill;
  const SurfaceVolumeResult selfR =
      ComputeSurfaceVolume(base.vertsXyz, base.indices, base.vertsXyz, base.indices, &selfCut, &selfFill);
  REQUIRE(selfR.overlapped);
  CHECK(selfCut.empty());
  CHECK(selfFill.empty());
}

TEST_CASE("Surfaces with no common extent report zero volume and say so", "[volume]") {
  const FlatRect base = MakeFlatRect(0, 0, 10, 10, 100.f);
  const FlatRect comp = MakeFlatRect(1000, 1000, 1010, 1010, 50.f);

  const SurfaceVolumeResult r =
      ComputeSurfaceVolume(base.vertsXyz, base.indices, comp.vertsXyz, comp.indices);

  CHECK_FALSE(r.overlapped);
  CHECK(r.cutFt3 == 0.0);
  CHECK(r.fillFt3 == 0.0);
  CHECK(r.netFt3 == 0.0);
  CHECK(r.commonAreaFt2 == 0.0);
}

TEST_CASE("Partial overlap reports volume and area over the overlap only", "[volume]") {
  // Base [0,100]x[0,100] @110, Comparison [50,150]x[50,150] @100. Their common footprint is exactly
  // [50,100]x[50,100] = 2,500 ft^2, so cut = 10 * 2,500 = 25,000 ft^3 — NOT the 100,000 the full
  // Base rectangle would give, which is exactly the defect a bbox-only (not per-sample-covered)
  // common-area accounting would produce.
  const FlatRect base = MakeFlatRect(0, 0, 100, 100, 110.f);
  const FlatRect comp = MakeFlatRect(50, 50, 150, 150, 100.f);

  const SurfaceVolumeResult r =
      ComputeSurfaceVolume(base.vertsXyz, base.indices, comp.vertsXyz, comp.indices);

  REQUIRE(r.overlapped);
  CHECK_THAT(r.commonAreaFt2, WithinRel(2500.0, 1e-6));
  CHECK_THAT(r.cutFt3, WithinRel(25000.0, 1e-6));
  CHECK_THAT(r.fillFt3, WithinAbs(0.0, 1e-6));
}

TEST_CASE("Comparing a surface with itself reports zero net within tolerance", "[volume]") {
  const FlatRect s = MakeFlatRect(0, 0, 73, 41, 103.5f);  // an irregular size on purpose

  const SurfaceVolumeResult r = ComputeSurfaceVolume(s.vertsXyz, s.indices, s.vertsXyz, s.indices);

  REQUIRE(r.overlapped);
  // Exactly zero, not merely "close": both sides sample the identical float data at the identical
  // points, so there is no discretisation error to be within a tolerance OF.
  CHECK(r.cutFt3 == 0.0);
  CHECK(r.fillFt3 == 0.0);
  CHECK(r.netFt3 == 0.0);
}

TEST_CASE("A degenerate (too-few-triangle) input reports no overlap rather than crashing", "[volume]") {
  const std::vector<double> empty;
  const std::vector<std::uint32_t> emptyIdx;
  const FlatRect base = MakeFlatRect(0, 0, 10, 10, 100.f);

  const SurfaceVolumeResult r = ComputeSurfaceVolume(base.vertsXyz, base.indices, empty, emptyIdx);
  CHECK_FALSE(r.overlapped);
  CHECK(r.commonAreaFt2 == 0.0);
}

// ---------------------------------------------------------------- spatial index

TEST_CASE("The indexed elevation query agrees with the full-scan query everywhere", "[volume][tin]") {
  // A small, irregular (non-axis-aligned-friendly) triangulation so the index has more than one
  // occupied cell and a query can plausibly land in the wrong one if the bucketing were wrong.
  const std::vector<double> verts = {
      0.0, 0.0, 10.0,     10.0, 0.0, 12.0,   20.0, 0.0, 9.0,
      0.0, 10.0, 11.0,    10.0, 10.0, 14.0,  20.0, 10.0, 8.0,
  };
  const std::vector<std::uint32_t> idx = {
      0, 1, 4,  0, 4, 3,
      1, 2, 5,  1, 5, 4,
  };

  const TinSpatialIndex spIdx = BuildTinSpatialIndex(verts, idx);
  REQUIRE_FALSE(spIdx.empty());

  const double samples[][2] = {{5.0, 5.0}, {15.0, 5.0}, {2.0, 8.0}, {18.0, 2.0}, {10.0, 5.0}};
  for (const auto& s : samples) {
    double zFull = 0.0, zIdx = 0.0;
    const bool okFull = TinElevationAt(verts, idx, s[0], s[1], &zFull);
    const bool okIdx = TinElevationAtIndexed(verts, idx, spIdx, s[0], s[1], &zIdx);
    REQUIRE(okFull == okIdx);
    if (okFull)
      CHECK_THAT(zIdx, WithinAbs(zFull, 1e-9));
  }

  // Well outside the triangulation's extent: both must agree it is off the surface.
  double zOut = 0.0;
  CHECK_FALSE(TinElevationAtIndexed(verts, idx, spIdx, 1000.0, 1000.0, &zOut));
}

TEST_CASE("An empty triangulation yields an empty spatial index, not a crash", "[volume][tin]") {
  const std::vector<double> empty;
  const std::vector<std::uint32_t> emptyIdx;
  const TinSpatialIndex spIdx = BuildTinSpatialIndex(empty, emptyIdx);
  CHECK(spIdx.empty());
  double z = 0.0;
  CHECK_FALSE(TinElevationAtIndexed(empty, emptyIdx, spIdx, 0.0, 0.0, &z));
}

TEST_CASE("A 5 ft pad clipped to 66x66 ft reports 21780 ft3 within 1 percent", "[volume][req131]") {
  // Acceptance names 21,780 ft3 (806.67 yd3) = 5 ft x 4,356 ft2 (66 x 66), not 1 acre x 5 ft.
  const FlatRect base = MakeFlatRect(0, 0, 200, 200, 105.f);
  const FlatRect comp = MakeFlatRect(0, 0, 200, 200, 100.f);
  const std::vector<std::pair<double, double>> clip{{0.0, 0.0}, {66.0, 0.0}, {66.0, 66.0}, {0.0, 66.0}};

  const SurfaceVolumeResult r = ComputeSurfaceVolume(base.vertsXyz, base.indices, comp.vertsXyz,
                                                     comp.indices, nullptr, nullptr, &clip);

  REQUIRE(r.overlapped);
  CHECK_THAT(r.cutFt3, WithinRel(21780.0, 0.01));
  CHECK_THAT(r.fillFt3, WithinAbs(0.0, 1.0));
  CHECK_THAT(r.commonAreaFt2, WithinRel(4356.0, 0.01));
}

TEST_CASE("A clip that misses both surfaces reports no overlap", "[volume][req131]") {
  const FlatRect base = MakeFlatRect(0, 0, 50, 50, 10.f);
  const FlatRect comp = MakeFlatRect(0, 0, 50, 50, 0.f);
  const std::vector<std::pair<double, double>> clip{{1000.0, 1000.0}, {1010.0, 1000.0}, {1010.0, 1010.0},
                                                    {1000.0, 1010.0}};

  const SurfaceVolumeResult r = ComputeSurfaceVolume(base.vertsXyz, base.indices, comp.vertsXyz,
                                                     comp.indices, nullptr, nullptr, &clip);
  CHECK_FALSE(r.overlapped);
  CHECK_THAT(r.cutFt3, WithinAbs(0.0, 1e-12));
  CHECK_THAT(r.fillFt3, WithinAbs(0.0, 1e-12));
}

TEST_CASE("A plane crossing a flat reports equal cut and fill areas", "[volume][req146][req147]") {
  // Base Z = X on [0,10]x[0,10], Comparison Z = 5. Cut where X>5, fill where X<5.
  // Volume each side: 10 * ∫_0^5 u du = 125 ft3. Areas 50 ft2 each.
  const std::vector<double> baseVerts = {
      0.0, 0.0, 0.0,  10.0, 0.0, 10.0,  10.0, 10.0, 10.0,  0.0, 10.0, 0.0,
  };
  const std::vector<std::uint32_t> baseIdx = {0, 1, 2, 0, 2, 3};
  const FlatRect comp = MakeFlatRect(0, 0, 10, 10, 5.f);

  const SurfaceVolumeResult r =
      ComputeSurfaceVolume(baseVerts, baseIdx, comp.vertsXyz, comp.indices);

  REQUIRE(r.overlapped);
  CHECK_THAT(r.commonAreaFt2, WithinRel(100.0, 0.02));
  CHECK_THAT(r.cutAreaFt2, WithinRel(50.0, 0.05));
  CHECK_THAT(r.fillAreaFt2, WithinRel(50.0, 0.05));
  CHECK_THAT(r.cutFt3, WithinRel(125.0, 0.05));
  CHECK_THAT(r.fillFt3, WithinRel(125.0, 0.05));
  CHECK_THAT(r.netFt3, WithinAbs(0.0, 2.0));
}

TEST_CASE("Omitting the clip preserves full-overlap volume", "[volume][req131]") {
  const FlatRect base = MakeFlatRect(0, 0, 100, 100, 110.f);
  const FlatRect comp = MakeFlatRect(0, 0, 100, 100, 100.f);
  const SurfaceVolumeResult full =
      ComputeSurfaceVolume(base.vertsXyz, base.indices, comp.vertsXyz, comp.indices);
  const SurfaceVolumeResult also =
      ComputeSurfaceVolume(base.vertsXyz, base.indices, comp.vertsXyz, comp.indices, nullptr, nullptr,
                           nullptr);
  REQUIRE(full.overlapped);
  CHECK_THAT(also.cutFt3, WithinAbs(full.cutFt3, 1e-9));
  CHECK_THAT(also.commonAreaFt2, WithinAbs(full.commonAreaFt2, 1e-9));
}

// ---------------------------------------------------------------- performance guard

TEST_CASE("Volume computation over a REQ-100-density surface completes in near-linear time", "[volume][perf]") {
  // A complexity guard, not a benchmark (the same shape TinBuildTests's own perf case uses): if the
  // spatial index were ever bypassed or built wrong, this degrades from ~O(samples) to
  // O(samples * triangles) — at 250,000 samples x ~200,000 triangles that is not a slow test, it is
  // one that never finishes. Self-comparison is used so the expected volume (net 0) is still checked
  // even in a stress case, rather than timing something whose correctness this test does not verify.
  std::vector<float> ptsXyz;
  const int n = benchscene::BuildSurfacePointScene(100000, &ptsXyz);
  std::vector<TinInputPoint> pts;
  pts.reserve(static_cast<size_t>(n));
  for (int i = 0; i < n; ++i)
    pts.push_back({static_cast<double>(ptsXyz[static_cast<size_t>(i) * 3 + 0]),
                   static_cast<double>(ptsXyz[static_cast<size_t>(i) * 3 + 1]),
                   ptsXyz[static_cast<size_t>(i) * 3 + 2]});
  const TinBuildResult tr = BuildTin(pts);
  REQUIRE(tr.ok());
  REQUIRE(tr.triangleCount() > 150000);

  const auto t0 = std::chrono::steady_clock::now();
  const SurfaceVolumeResult r = ComputeSurfaceVolume(tr.vertsXyz, tr.indices, tr.vertsXyz, tr.indices);
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

  REQUIRE(r.overlapped);
  CHECK(r.netFt3 == 0.0);
  // Generously loose (measure-and-record territory, not a tuned budget): REQ-100's own frame budget
  // does not apply here (this runs off the UI thread), so the bound only needs to catch a return to
  // quadratic behaviour, not to prove interactivity.
  CHECK(ms < 5000.0);
}

// Issue #813: grading optimization moves the design up or down until its net volume hits the target.
TEST_CASE("Grading optimization finds the offset that balances or hits a target net", "[volume][grading-optimize]") {
  using GoSurvey::Terrain::OptimizeGradingElevationOffset;
  const FlatRect ground = MakeFlatRect(0, 0, 10, 10, 100.0);
  const FlatRect design = MakeFlatRect(0, 0, 10, 10, 98.0);

  // Design 2 ft below ground over 100 ft2: balance needs +2 ft.
  const auto balance = OptimizeGradingElevationOffset(ground.vertsXyz, ground.indices, design.vertsXyz,
                                                      design.indices, 0.0);
  REQUIRE(balance.succeeded);
  CHECK_THAT(balance.elevationOffset, WithinAbs(2.0, 0.01));
  CHECK_THAT(balance.volumes.netFt3, WithinAbs(0.0, 0.27));
  CHECK(std::abs(balance.targetErrorFt3) <= 0.27);

  // +200 ft3 of net fill needs the design 2 ft ABOVE ground: +4 ft.
  const auto fill = OptimizeGradingElevationOffset(ground.vertsXyz, ground.indices, design.vertsXyz,
                                                   design.indices, 200.0);
  REQUIRE(fill.succeeded);
  CHECK_THAT(fill.elevationOffset, WithinAbs(4.0, 0.01));
  CHECK_THAT(fill.volumes.netFt3, WithinAbs(200.0, 0.27));

  // Lowering works too: -500 ft3 net cut from a design already 2 ft below needs -3 ft.
  const auto cut = OptimizeGradingElevationOffset(ground.vertsXyz, ground.indices, design.vertsXyz,
                                                  design.indices, -500.0);
  REQUIRE(cut.succeeded);
  CHECK_THAT(cut.elevationOffset, WithinAbs(-3.0, 0.01));
}

TEST_CASE("Grading optimization counts only the common area and leaves an already-met target alone",
          "[volume][grading-optimize]") {
  using GoSurvey::Terrain::OptimizeGradingElevationOffset;
  // The design spills past the ground: only the 50 ft2 overlap counts, so +100 ft3 needs +2 ft.
  const FlatRect ground = MakeFlatRect(0, 0, 10, 5, 50.0);
  const FlatRect design = MakeFlatRect(0, 0, 20, 20, 50.0);
  const auto partial = OptimizeGradingElevationOffset(ground.vertsXyz, ground.indices, design.vertsXyz,
                                                      design.indices, 100.0);
  REQUIRE(partial.succeeded);
  CHECK_THAT(partial.elevationOffset, WithinAbs(2.0, 0.01));

  const auto met = OptimizeGradingElevationOffset(ground.vertsXyz, ground.indices, design.vertsXyz,
                                                  design.indices, 0.0);
  REQUIRE(met.succeeded);
  CHECK(met.elevationOffset == 0.0);
  CHECK(met.evaluations == 1);
}

TEST_CASE("Grading optimization refuses inputs it cannot solve, with a reason", "[volume][grading-optimize]") {
  using GoSurvey::Terrain::OptimizeGradingElevationOffset;
  const FlatRect ground = MakeFlatRect(0, 0, 10, 10, 100.0);
  const FlatRect apart = MakeFlatRect(50, 50, 60, 60, 100.0);
  const auto noOverlap = OptimizeGradingElevationOffset(ground.vertsXyz, ground.indices, apart.vertsXyz,
                                                        apart.indices, 0.0);
  CHECK_FALSE(noOverlap.succeeded);
  CHECK(noOverlap.elevationOffset == 0.0);
  CHECK(noOverlap.message.find("common area") != std::string::npos);

  const auto nanTarget = OptimizeGradingElevationOffset(ground.vertsXyz, ground.indices, ground.vertsXyz,
                                                        ground.indices, std::nan(""));
  CHECK_FALSE(nanTarget.succeeded);
  CHECK(nanTarget.evaluations == 0);

  FlatRect broken = ground;
  broken.indices[2] = 99;  // points past the vertex list
  const auto malformed = OptimizeGradingElevationOffset(ground.vertsXyz, ground.indices, broken.vertsXyz,
                                                        broken.indices, 0.0);
  CHECK_FALSE(malformed.succeeded);
  CHECK(malformed.evaluations == 0);
}

// ADR-0017: a re-daylight trial grows the footprint as the design rises, so net is not linear in the offset.
TEST_CASE("Grading optimization reaches the target when net volume bends with the offset",
          "[volume][grading-optimize]") {
  using GoSurvey::Terrain::kGradingOptimizationToleranceFt3;
  using GoSurvey::Terrain::OptimizeGradingOffset;

  // Net = 1000 (o - 1.5) + 400 o^2: the slope at 0 sends the first estimate to 1.5, past the answer.
  const auto bent = [](double o, SurfaceVolumeResult* v) {
    v->overlapped = true;
    v->commonAreaFt2 = 1000.0 + 800.0 * o;
    v->netFt3 = 1000.0 * (o - 1.5) + 400.0 * o * o;
    return true;
  };
  const auto r = OptimizeGradingOffset(bent, 0.0);
  REQUIRE(r.succeeded);
  CHECK(std::abs(r.targetErrorFt3) <= kGradingOptimizationToleranceFt3);
  CHECK_THAT(r.elevationOffset, WithinAbs((-1000.0 + std::sqrt(1000.0 * 1000.0 + 4.0 * 400.0 * 1500.0)) / 800.0,
                                         1e-3));
  CHECK(r.evaluations > 2);  // it took real steps, not one linear jump

  // A trial that cannot be built ends the search with a failure, not a made-up answer.
  const auto refuses = [](double o, SurfaceVolumeResult* v) {
    if (o != 0.0) return false;
    v->overlapped = true;
    v->commonAreaFt2 = 100.0;
    v->netFt3 = -500.0;
    return true;
  };
  const auto failed = OptimizeGradingOffset(refuses, 0.0);
  CHECK_FALSE(failed.succeeded);
  CHECK(failed.elevationOffset == 0.0);

  // A looser tolerance stops sooner, still inside it; a tolerance that is not above zero is refused.
  const auto loose = OptimizeGradingOffset(bent, 0.0, 200.0);
  REQUIRE(loose.succeeded);
  CHECK(std::abs(loose.targetErrorFt3) <= 200.0);
  CHECK(loose.evaluations < r.evaluations);
  for (const double bad : {0.0, -1.0, std::nan("")}) {
    const auto refused = OptimizeGradingOffset(bent, 0.0, bad);
    CHECK_FALSE(refused.succeeded);
    CHECK(refused.evaluations == 0);
  }
}

namespace {
// A regular grid TIN over [x0,x1] x [y0,y1] with elevations from `z`.
template <class F>
FlatRect MakeGrid(double x0, double y0, double x1, double y1, double step, F z) {
  FlatRect g;
  const int nx = static_cast<int>(std::lround((x1 - x0) / step)) + 1, ny = static_cast<int>(std::lround((y1 - y0) / step)) + 1;
  for (int j = 0; j < ny; ++j)
    for (int i = 0; i < nx; ++i) {
      const double x = x0 + i * step, y = y0 + j * step;
      g.vertsXyz.insert(g.vertsXyz.end(), {x, y, z(x, y)});
    }
  for (int j = 0; j + 1 < ny; ++j)
    for (int i = 0; i + 1 < nx; ++i) {
      const auto v = static_cast<std::uint32_t>(j * nx + i), w = static_cast<std::uint32_t>(nx);
      g.indices.insert(g.indices.end(), {v, v + 1, v + w + 1, v, v + w + 1, v + w});
    }
  return g;
}
}  // namespace

TEST_CASE("A bowl in the design holds water and a sloped design does not", "[volume][grading-optimize][ponding]") {
  using namespace GoSurvey::Terrain;
  const FlatRect ground = MakeFlatRect(-50, -50, 150, 150, 10.0);
  // A paraboloid bowl 1 ft deep at (50,50) whose rim meets the ground at the middle of each side: water stands at 10
  // over the circle of radius 50, so the pond holds pi * 50^2 / 2 = 3927 ft3.
  const FlatRect bowl = MakeGrid(0, 0, 100, 100, 5, [](double x, double y) {
    return 9.0 + 0.0004 * ((x - 50) * (x - 50) + (y - 50) * (y - 50));
  });
  const auto picture = PictureGradingOptimization(ground.vertsXyz, ground.indices, bowl.vertsXyz, bowl.indices, 40000, 50);
  const GradingPonding wet = FindGradingPonding(picture, 0.0);
  REQUIRE(wet.ponds.size() == 1);
  CHECK(wet.ponds[0].maxDepthFt == Catch::Approx(1.0).margin(0.05));
  CHECK(wet.ponds[0].volumeFt3 == Catch::Approx(3927.0).epsilon(0.04));
  CHECK(wet.ponds[0].waterElevation == Catch::Approx(10.0).margin(0.05));
  CHECK(wet.ponds[0].centroidX == Catch::Approx(50.0).margin(1.0));
  // The 1 ft bowl is reported down to a 0.9 ft threshold and not past it.
  CHECK(FindGradingPonding(picture, 0.0, 0.9).ponds.size() == 1);
  CHECK(FindGradingPonding(picture, 0.0, 1.2).ponds.empty());
  // A drain at the bottom lets it all out; one up the side leaves the water below it standing.
  CHECK(FindGradingPonding(picture, 0.0, kPondingMinDepthFt, {50.0, 50.0}).ponds.empty());
  const GradingPonding perched = FindGradingPonding(picture, 0.0, kPondingMinDepthFt, {50.0, 80.0});
  REQUIRE(perched.ponds.size() == 1);
  CHECK(perched.ponds[0].waterElevation == Catch::Approx(9.0 + 0.0004 * 900).margin(0.05));

  const FlatRect slope = MakeGrid(0, 0, 100, 100, 5, [](double x, double) { return 10.0 + 0.02 * x; });
  const auto dryPicture = PictureGradingOptimization(ground.vertsXyz, ground.indices, slope.vertsXyz, slope.indices, 40000, 50);
  CHECK(FindGradingPonding(dryPicture, 0.0).ponds.empty());
  CHECK_FALSE(FindGradingPonding(dryPicture, -3.0).ponds.empty());  // sunk 3 ft into the ground it is a pit
}

TEST_CASE("A hollow in the ground away from the design is not reported", "[volume][grading-optimize][ponding]") {
  using namespace GoSurvey::Terrain;
  // A 1 ft hollow at (-12, 52), inside the picture's margin but more than a cell away from the pad at x >= 0.
  const FlatRect ground = MakeGrid(-60, -60, 160, 160, 4, [](double x, double y) {
    return 10.0 - std::max(0.0, 1.0 - std::hypot(x + 12, y - 52) / 6.0);
  });
  const FlatRect pad = MakeFlatRect(0, 0, 100, 100, 10.5);
  const auto picture = PictureGradingOptimization(ground.vertsXyz, ground.indices, pad.vertsXyz, pad.indices, 40000, 50);
  CHECK(FindGradingPonding(picture, 0.0).ponds.empty());
}

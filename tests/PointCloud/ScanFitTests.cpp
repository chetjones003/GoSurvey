// Scans laid on control points and on each other (issue #1953).

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "GoSurvey/PointCloud/ScanFit.hpp"
#include "PointCloud/ShapeScan.hpp"

namespace {

using Catch::Approx;
using pointcloud::FitPair;
using pointcloud::RigidMove;
using pointcloud::SurfaceCells;
using ray3d::Add;
using ray3d::Length;
using ray3d::Sub;
using ray3d::Vec3;

constexpr double kDegree = 3.14159265358979323846 / 180.0;

/// Where \p p is when it was turned about \p axis at \p pivot, then shifted.
Vec3 Moved(const Vec3& p, const Vec3& pivot, const Vec3& axis, double degrees, const Vec3& shift) {
  return Add(ray3d::RotatePointAboutAxis(p, pivot, ray3d::Normalize(axis), degrees * kDegree), shift);
}

SurfaceCells CellsOf(const std::vector<double>& xyz, double size = 0.25) {
  SurfaceCells cells(size);
  for (std::size_t i = 0; i < xyz.size(); i += 3)
    cells.add({xyz[i], xyz[i + 1], xyz[i + 2]});
  return cells;
}

bool Never() { return false; }

/// A yard with ground and two buildings, scanned with other points and noise for each \p seed.
ShapeScan Yard(unsigned seed, const Vec3& at) {
  ShapeScan s;
  s.rng.seed(seed);
  s.sheet(at, {40, 0, 0.4}, {0, 30, 0}, 0.09);
  s.sheet(Add(at, {5, 12, 0}), {12, 0, 0}, {0, 0, 9}, 0.07);
  s.sheet(Add(at, {5, 12, 0}), {0, 10, 0}, {0, 0, 9}, 0.07);
  s.sheet(Add(at, {26, 6, 0}), {6, 6, 0}, {0, 0, 7}, 0.07);
  return s;
}

}  // namespace

TEST_CASE("Three and more pairs turn, tip and shift a scan with the least residuals", "[pointcloud][scanfit][issue1953]") {
  const Vec3 pivot{2'100'000, 700'000, 50}, axis{0.1, -0.05, 1.0}, shift{12.5, -7.25, 1.5};
  std::vector<FitPair> pairs;
  for (const Vec3& d : {Vec3{0, 0, 0}, Vec3{80, 5, 2}, Vec3{70, 60, -3}, Vec3{-5, 55, 6}}) {
    const Vec3 p = Add(pivot, d);
    pairs.push_back({p, Moved(p, pivot, axis, 31.0, shift)});
  }
  const auto fit = pointcloud::FitPairs(pairs, false);
  REQUIRE(fit);
  CHECK(fit->tilted);
  CHECK(fit->move.angle() == Approx(31.0 * kDegree).margin(1e-7));
  CHECK(*fit->scale == Approx(1.0).margin(1e-7));
  for (const FitPair& p : pairs)
    CHECK(Length(Sub(fit->move.moved(p.from), p.to)) < 1e-5);

  // One that only checks does not pull; when it is used it does.
  pairs[3].to.z += 0.4;
  pairs[3].used = false;
  CHECK(Length(Sub(pointcloud::FitPairs(pairs, false)->move.moved(pairs[0].from), pairs[0].to)) < 1e-5);
  pairs[3].used = true;
  CHECK(Length(Sub(pointcloud::FitPairs(pairs, false)->move.moved(pairs[0].from), pairs[0].to)) > 0.05);
}

TEST_CASE("Kept level a scan is only turned in plan, and a few pairs settle less", "[pointcloud][scanfit][issue1953]") {
  const Vec3 up{0, 0, 1}, shift{3, 4, 5};
  std::vector<FitPair> pairs;
  for (const Vec3& p : {Vec3{0, 0, 0}, Vec3{50, 0, 1}, Vec3{50, 40, 2}, Vec3{0, 40, 0}})
    pairs.push_back({p, Moved(p, {10, 10, 0}, up, -170.0, shift)});
  auto fit = pointcloud::FitPairs(pairs, true);
  REQUIRE(fit);
  CHECK(fit->turned);
  CHECK_FALSE(fit->tilted);
  CHECK(fit->move.planTurn() == Approx(-170.0 * kDegree));
  CHECK(fit->move.tilt() == Approx(0.0).margin(1e-7));
  CHECK(Length(Sub(fit->move.moved(pairs[2].from), pairs[2].to)) < 1e-9);

  pairs.resize(2);  // in one line: it cannot say how to tip it, even when it may
  fit = pointcloud::FitPairs(pairs, false);
  CHECK(fit->turned);
  CHECK_FALSE(fit->tilted);
  CHECK(Length(Sub(fit->move.moved(pairs[1].from), pairs[1].to)) < 1e-9);
  pairs.resize(1);
  fit = pointcloud::FitPairs(pairs, false);
  CHECK_FALSE(fit->turned);
  CHECK_FALSE(fit->scale);
  CHECK(Length(Sub(fit->move.moved(pairs[0].from), pairs[0].to)) < 1e-9);
  pairs.push_back({Add(pairs[0].from, {0, 0, 10}), Add(pairs[0].to, {0, 0, 10})});  // straight above
  CHECK_FALSE(pointcloud::FitPairs(pairs, true)->turned);
  CHECK(*pointcloud::FitPairs(pairs, true)->scale == Approx(1.0));  // how far apart they are is known all the same
  pairs[0].used = pairs[1].used = false;
  CHECK_FALSE(pointcloud::FitPairs(pairs, true));
  CHECK_FALSE(pointcloud::FitPairs({}, true));

  // The same points, with a scan 2 percent too small.
  pairs = {{{0, 0, 0}, {0, 0, 0}}, {{98, 0, 0}, {100, 0, 0}}, {{0, 49, 0}, {0, 50, 0}}};
  CHECK(*pointcloud::FitPairs(pairs, true)->scale == Approx(100.0 / 98.0));
}

TEST_CASE("A scan is laid on another one, closer than its noise", "[pointcloud][scanfit][issue1953]") {
  const Vec3 base{2'000'000, 600'000, 100}, about = Add(base, {20, 15, 0});
  const ShapeScan fixed = Yard(1, base), there = Yard(2, base);
  const bool level = GENERATE(true, false);
  const Vec3 axis = level ? Vec3{0, 0, 1} : Vec3{0.3, 0.2, 1};
  const Vec3 off{1.1, -0.8, 0.5};
  std::vector<double> moving;
  for (std::size_t i = 0; i < there.xyz.size(); i += 3) {
    const Vec3 p = Moved({there.xyz[i], there.xyz[i + 1], there.xyz[i + 2]}, about, axis, 2.0, off);
    moving.insert(moving.end(), {p.x, p.y, p.z});
  }
  pointcloud::ScanFitSettings settings;
  settings.level = level;
  const auto fit = pointcloud::FitScans(CellsOf(moving), CellsOf(fixed.xyz), {}, settings, Never);
  REQUIRE(fit.ok);
  for (const Vec3& d : {Vec3{0, 0, 0}, Vec3{40, 0, 0}, Vec3{40, 30, 9}, Vec3{0, 30, 0}}) {
    const Vec3 p = Add(base, d);
    CHECK(Length(Sub(fit.move.moved(Moved(p, about, axis, 2.0, off)), p)) < 0.01);
  }
  CHECK(fit.rootMeanSquare < 0.01);
  CHECK(fit.shared > 0.8);
  CHECK(fit.loose.empty());
  if (level)
    CHECK(fit.move.tilt() < 1e-9);
}

TEST_CASE("One wall pulls a scan that the ground already fits", "[pointcloud][scanfit][issue1953]") {
  // The ground is laid within its noise from the start, and is nearly all there is. The walls are still off.
  const auto site = [](unsigned seed, const Vec3& at) {
    ShapeScan s;
    s.rng.seed(seed);
    s.noise = std::normal_distribution<double>(0.0, 0.003);
    s.sheet(at, {70, 0, 0}, {0, 50, 0}, 0.06);
    s.sheet(Add(at, {52, 38, 0}), {0, 12, 0}, {0, 0, 6}, 0.06);
    s.sheet(Add(at, {52, 38, 0}), {18, 0, 0}, {0, 0, 6}, 0.06);
    return s;
  };
  const Vec3 off{0.1, -0.09, 0.0};
  const auto fit = pointcloud::FitScans(CellsOf(site(2, off).xyz), CellsOf(site(1, {}).xyz), {}, {}, Never);
  REQUIRE(fit.ok);
  CHECK(Length(Sub(fit.move.moved(Add({52, 38, 0}, off)), {52, 38, 0})) < 0.01);
  CHECK(fit.loose.empty());
}

TEST_CASE("Flat ground alone does not say where along it a scan belongs", "[pointcloud][scanfit][issue1953]") {
  ShapeScan a, b;
  b.rng.seed(5);
  const double noise = GENERATE(0.004, 0.02);
  a.noise = b.noise = std::normal_distribution<double>(0.0, noise);  // the noise is not taken for bumps to hold on to
  a.sheet({0, 0, 0}, {30, 0, 0}, {0, 30, 0}, 0.09);
  b.sheet({0, 0, 0.6}, {30, 0, 0}, {0, 30, 0}, 0.1);
  const auto fit = pointcloud::FitScans(CellsOf(b.xyz), CellsOf(a.xyz), {}, {}, Never);
  REQUIRE(fit.ok);
  CHECK(fit.move.shift.z == Approx(-0.6).margin(0.5 * noise));
  CHECK(std::hypot(fit.move.shift.x, fit.move.shift.y) < 0.02);
  CHECK(fit.loose.size() == 3);  // both ways along it, and turned on it

  ShapeScan away;
  away.sheet({500, 0, 0}, {30, 0, 0}, {0, 30, 0}, 0.1);
  CHECK_FALSE(pointcloud::FitScans(CellsOf(away.xyz), CellsOf(a.xyz), {}, {}, Never).ok);
  CHECK_FALSE(pointcloud::FitScans(CellsOf({}), CellsOf(a.xyz), {}, {}, Never).ok);
  CHECK_FALSE(pointcloud::FitScans(CellsOf(b.xyz), CellsOf(a.xyz), {}, {}, [] { return true; }).ok);
}

TEST_CASE("A scan too sparse for the finest cubes is reported as it was moved", "[pointcloud][scanfit][issue1953]") {
  // One corner is dense enough for a few of the finest pieces, too few to go on with.
  const auto site = [](unsigned seed, const Vec3& at) {
    ShapeScan s = Yard(seed, at);
    ShapeScan sparse;
    for (std::size_t i = 0; i < s.xyz.size(); i += 3)
      if (i % 24 == 0 || (s.xyz[i] - at.x < 1.8 && s.xyz[i + 1] - at.y < 1.8))
        sparse.add({s.xyz[i], s.xyz[i + 1], s.xyz[i + 2]});
    return sparse;
  };
  const SurfaceCells moving = CellsOf(site(2, {0.4, -0.3, 0.2}).xyz), fixed = CellsOf(site(1, {}).xyz);
  const auto fit = pointcloud::FitScans(moving, fixed, {}, {}, Never);
  REQUIRE(fit.ok);
  CHECK(Length(Sub(fit.move.moved({20.4, 14.7, 0.2}), {20, 15, 0})) < 0.05);

  // No face is taken from farther off than was asked for, not even with cubes wider than that.
  pointcloud::ScanFitSettings close;
  close.reach = 0.1;
  ShapeScan a, b;
  a.sheet({0, 0, 0}, {20, 0, 0}, {0, 20, 0}, 0.08);
  b.sheet({0, 0, 0.2}, {20, 0, 0}, {0, 20, 0}, 0.08);
  CHECK_FALSE(pointcloud::FitScans(CellsOf(b.xyz), CellsOf(a.xyz), {}, close, Never).ok);
  close.reach = 0.3;
  CHECK(pointcloud::FitScans(CellsOf(b.xyz), CellsOf(a.xyz), {}, close, Never).ok);
}

TEST_CASE("Surface cells grow instead of running out of room", "[pointcloud][scanfit][issue1953]") {
  ShapeScan s;
  s.sheet({0, 0, 0}, {40, 0, 0}, {0, 40, 0}, 0.1);
  SurfaceCells cells(0.1, 5000);
  for (std::size_t i = 0; i < s.xyz.size(); i += 3)
    cells.add({s.xyz[i], s.xyz[i + 1], s.xyz[i + 2]});
  CHECK(cells.size() >= 0.8);
  const auto flat = cells.flat();
  REQUIRE_FALSE(flat.empty());
  for (const auto& f : flat) {
    CHECK(std::fabs(f.normal.z) > 0.999);
    CHECK(std::fabs(f.at.z) < 0.01);
  }
}

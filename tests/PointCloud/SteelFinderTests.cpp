// Steel members found in made-up scans (issue #1953).

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <GoSurvey/Document/StandardSteelShapes.hpp>

#include "GoSurvey/PointCloud/SteelFinder.hpp"
#include "PointCloud/ShapeScan.hpp"

#include <algorithm>
#include <string>

namespace {

using Catch::Approx;
using ray3d::Add;
using ray3d::Dot;
using ray3d::Normalize;
using ray3d::Scale;
using ray3d::Sub;
using ray3d::Vec3;

const std::vector<pointcloud::SteelSection>& Shapes(SteelStandard standard = SteelStandard::Aisc) {
  const auto make = [](SteelStandard of) {
    std::vector<pointcloud::SteelSection> out;
    for (const StandardSteelShape& s : StandardSteelShapes(of))
      out.push_back({SteelOutline(s), static_cast<int>(s.family)});
    return out;
  };
  static const std::vector<pointcloud::SteelSection> aisc = make(SteelStandard::Aisc), european = make(SteelStandard::European);
  return standard == SteelStandard::European ? european : aisc;
}

/// The sides of a member that face \p scanner, or all of them when it was scanned from all round.
void AddSteel(ShapeScan* scan, const char* name, const Vec3& from, const Vec3& to, const Vec3& xAxis, const Vec3& scanner,
              bool allRound = false, double step = 0.012, SteelStandard standard = SteelStandard::Aisc) {
  const StandardSteelShape* shape = FindStandardSteelShape(name, standard);
  REQUIRE(shape);
  const Vec3 along = Sub(to, from), z = Normalize(along), x = Normalize(Sub(xAxis, Scale(z, Dot(xAxis, z)))), y = ray3d::Cross(z, x);
  const auto outline = SteelOutline(*shape);
  const auto at = [&](const Vec3& c) { return Add(from, Add(Scale(x, c.x), Scale(y, c.y))); };
  for (std::size_t i = 0; i < outline.size(); ++i) {
    const Vec3 a = at(outline[i]), side = Sub(at(outline[(i + 1) % outline.size()]), a);
    if (allRound || Dot(ray3d::Cross(side, z), scanner) > 0.05 * ray3d::Length(side))
      scan->sheet(a, side, along, step);
  }
}

pointcloud::ScannedSteel Find(const ShapeScan& scan, const Vec3& click, SteelStandard standard = SteelStandard::Aisc) {
  return pointcloud::FindSteel(scan.nearest(click), Shapes(standard), {}, scan.reader());
}
std::string NameOf(const pointcloud::ScannedSteel& s) { return StandardSteelShapes(SteelStandard::Aisc)[s.fits.front().shape].name; }
/// Among the first few, as sizes of one depth differ by less than a scan shows.
bool Offered(const pointcloud::ScannedSteel& s, const std::string& name, SteelStandard standard = SteelStandard::Aisc) {
  for (std::size_t i = 0; i < std::min<std::size_t>(s.fits.size(), 8); ++i)
    if (StandardSteelShapes(standard)[s.fits[i].shape].name == name)
      return true;
  return false;
}

}  // namespace

TEST_CASE("A column on a floor is found with its shape, ends and lean", "[pointcloud][steel][issue1953]") {
  ShapeScan scan;
  scan.noise = std::normal_distribution<double>(0.0, 0.003);
  const Vec3 from{10, 20, 0}, to{10.1, 20, 12};
  AddSteel(&scan, "W12x26", from, to, {0.94, 0.34, 0}, {0.5, -1, 0.2});
  scan.sheet({7, 17, 0}, {6, 0, 0}, {0, 6, 0}, 0.03);
  const auto steel = Find(scan, {10, 19.5, 5});
  REQUIRE(steel.ok);
  INFO(NameOf(steel));
  CHECK(Offered(steel, "W12x26"));
  CHECK(StandardSteelShapes(SteelStandard::Aisc)[steel.fits.front().shape].depth == Approx(12.2 / 12.0).margin(0.02));
  const auto place = pointcloud::PlaceOf(steel, steel.fits.front());
  const bool up = place.to.z > place.from.z;
  const Vec3 low = up ? place.from : place.to, high = up ? place.to : place.from;
  CHECK(ray3d::Length(Sub(low, from)) < 0.06);
  CHECK(ray3d::Length(Sub(high, to)) < 0.06);
  CHECK(steel.bow < 0.02);
  const auto square = pointcloud::SquareSteel(place, 3.0);
  CHECK(std::fabs(Normalize(Sub(square.to, square.from)).z) == Approx(1.0));
}

TEST_CASE("Beams, channels, angles and tube are told apart", "[pointcloud][steel][issue1953]") {
  struct Case {
    const char* name;
    Vec3 scanner;
    double depth;
  };
  // Standing upright: x is level and y up. The channel is open toward the scanner.
  for (const Case& c : {Case{"W18x35", {0.6, -0.8, -0.6}, 17.7}, Case{"C10x20", {0.6, -0.6, -0.5}, 10.0}, Case{"L6x4x1/2", {0.7, 0.2, 0.7}, 6.0},
                        Case{"HSS8x4x1/4", {0.7, -0.3, -0.7}, 8.0}}) {
    ShapeScan scan;
    scan.noise = std::normal_distribution<double>(0.0, 0.003);
    // Runs along y, so that x is east.
    AddSteel(&scan, c.name, {0, 14, 10}, {0, 0, 10}, {1, 0, 0}, c.scanner);
    const StandardSteelShape& shape = *FindStandardSteelShape(c.name, SteelStandard::Aisc);
    const auto steel = Find(scan, {0.5 * shape.width, 6, 10 - 0.3 * shape.depth});
    INFO(c.name);
    REQUIRE(steel.ok);
    INFO(NameOf(steel));
    const StandardSteelShape& found = StandardSteelShapes(SteelStandard::Aisc)[steel.fits.front().shape];
    CHECK(found.family == shape.family);
    CHECK(found.depth * 12.0 == Approx(c.depth).margin(0.3));
    CHECK(Offered(steel, c.name));
    const auto place = pointcloud::SquareSteel(pointcloud::PlaceOf(steel, steel.fits.front()), 3.0);
    CHECK(std::fabs(place.from.z - 10.0) < 0.03);
    CHECK(place.from.z == Approx(place.to.z));
    CHECK(std::fabs(place.from.x) < 0.03);
    CHECK(std::fabs(ray3d::Length(Sub(place.to, place.from)) - 14.0) < 0.1);
    double sum = 0.0;
    for (std::size_t i = 0; i < steel.points.size(); i += 3)
      sum += pointcloud::DistanceToSteel(Shapes()[steel.fits.front().shape], pointcloud::PlaceOf(steel, steel.fits.front()),
                                         {steel.points[i], steel.points[i + 1], steel.points[i + 2]});
    CHECK(sum / (steel.points.size() / 3) < 0.006);
  }
}

TEST_CASE("Another size can be put where the steel is", "[pointcloud][steel][issue1953]") {
  ShapeScan scan;
  AddSteel(&scan, "W12x26", {0, 0, 0}, {0, 0, 8}, {1, 0, 0}, {0.5, -1, 0.2});
  const auto steel = Find(scan, {0, -0.5, 4});
  REQUIRE(steel.ok);
  const StandardSteelShape* other = FindStandardSteelShape("W12x40", SteelStandard::Aisc);
  const auto fit = pointcloud::FitSteelSection(steel, {SteelOutline(*other), 0});
  REQUIRE(fit.has_value());
  const auto place = pointcloud::PlaceOf(steel, *fit);
  CHECK(std::hypot(place.from.x, place.from.y) < 0.1);
  CHECK(fit->score < steel.fits.front().score);
}

TEST_CASE("The size of a wide or heavy column is offered when one side of it was seen", "[pointcloud][steel][issue1988]") {
  struct Case {
    const char* name;
    SteelStandard standard;
  };
  for (const Case& c : {Case{"W14x90", SteelStandard::Aisc}, Case{"HEB300", SteelStandard::European}, Case{"HEM300", SteelStandard::European}}) {
    ShapeScan scan;
    scan.noise = std::normal_distribution<double>(0.0, 0.003);
    AddSteel(&scan, c.name, {10, 20, 0}, {10.1, 20, 8}, {1, 0, 0}, {0.6, -1, 0.2}, false, 0.012, c.standard);
    const auto steel = Find(scan, {10, 19.4, 4}, c.standard);
    INFO(c.name);
    REQUIRE(steel.ok);
    CHECK(Offered(steel, c.name, c.standard));
  }
}

TEST_CASE("Walls, room corners and pipe are not steel", "[pointcloud][steel][issue1953]") {
  ShapeScan room;
  room.sheet({0, 0, 0}, {12, 0, 0}, {0, 0, 8}, 0.03);
  room.sheet({0, -10, 0}, {12, 0, 0}, {0, 10, 0}, 0.03);
  CHECK_FALSE(Find(room, {5, 0, 4}).ok);
  CHECK_FALSE(Find(room, {5, 0, 0.1}).ok);
  ShapeScan pipe;
  for (double z = 0; z < 8; z += 0.015)
    for (double a = 0; a < 4.0; a += 0.04)
      pipe.add({0.36 * std::cos(a), 0.36 * std::sin(a), z});
  CHECK_FALSE(Find(pipe, {0.36, 0, 4}).ok);
  CHECK_FALSE(pointcloud::FindSteel({0, 0, 0}, Shapes(), {}, [](const Vec3&, double, std::vector<double>*) { return true; }).ok);
}

TEST_CASE("Steel scanned from all round is the right size, though both faces of its walls were seen", "[pointcloud][steel][issue1953]") {
  for (const char* name : {"W12x40", "W16x36", "C8x11.5", "L6x4x1/2"})
    for (const Vec3& xAxis : {Vec3{1, 0, 0}, Vec3{-1, 0, 0}}) {
      ShapeScan scan;
      AddSteel(&scan, name, {5, 5, 1}, {5, 5, 7}, xAxis, {}, true, 0.02);
      const auto steel = Find(scan, {5, 4.5, 4});
      INFO(name);
      REQUIRE(steel.ok);
      INFO(NameOf(steel));
      CHECK(StandardSteelShapes(SteelStandard::Aisc)[steel.fits.front().shape].family == FindStandardSteelShape(name, SteelStandard::Aisc)->family);
      CHECK(Offered(steel, name));
      CHECK(StandardSteelShapes(SteelStandard::Aisc)[steel.fits.front().shape].depth == Approx(FindStandardSteelShape(name, SteelStandard::Aisc)->depth).margin(0.02));
      CHECK(StandardSteelShapes(SteelStandard::Aisc)[steel.fits.front().shape].width == Approx(FindStandardSteelShape(name, SteelStandard::Aisc)->width).margin(0.02));
    }
}

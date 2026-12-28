#include <GoSurvey/Document/StandardPipeParts.hpp>
#include <GoSurvey/Geometry/brep.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <iterator>
#include <set>
#include <string>

using Catch::Approx;

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kMm = 1.0 / 304.8;  // feet

CadBlockDefinition Built(const std::string& name) {
  INFO(name);
  const StandardPipePart* part = FindStandardPipePart(name);
  REQUIRE(part);
  CadBlockDefinition def;
  std::string why;
  const bool ok = BuildStandardPipePart(*part, &def, &why);
  INFO(why);
  REQUIRE(ok);
  return def;
}

double VolumeOf(const CadBlockDefinition& def) {
  return brep::ComputeMassProperties(*def.content.cadSolids.front()).volume;
}

const CadBlockConnection& Port(const CadBlockDefinition& def, const std::string& name) {
  for (const CadBlockConnection& c : def.connections)
    if (c.name == name)
      return c;
  FAIL("no port " << name);
  return def.connections.front();
}

/// Volume the triangles enclose, keeping their winding. Measured from the part's own middle, so the hairline
/// gaps between faces count for next to nothing.
double MeshVolume(const brep::Solid& s, double tolerance) {
  brep::Tessellation t;
  if (!brep::Tessellate(s, tolerance, &t, nullptr))
    return 0.0;
  brep::Vec3 middle{};
  for (std::size_t i = 0; i + 2 < t.vertsXyz.size(); i += 3)
    middle = ray3d::Add(middle, {t.vertsXyz[i], t.vertsXyz[i + 1], t.vertsXyz[i + 2]});
  middle = ray3d::Scale(middle, 1.0 / t.vertexCount());
  const auto at = [&](std::uint32_t i) {
    return ray3d::Sub({t.vertsXyz[3 * i], t.vertsXyz[3 * i + 1], t.vertsXyz[3 * i + 2]}, middle);
  };
  double v = 0.0;
  for (std::size_t k = 0; k + 2 < t.indices.size(); k += 3)
    v += ray3d::Dot(at(t.indices[k]), ray3d::Cross(at(t.indices[k + 1]), at(t.indices[k + 2]))) / 6.0;
  return v;
}

}  // namespace

TEST_CASE("Every standard pipe part builds a sound hollow solid that is drawn as it measures", "[fittings]") {
  std::set<std::string> names;
  for (const StandardPipePart& part : StandardPipeParts()) {
    INFO(part.name);
    CHECK(names.insert(part.name).second);
    CadBlockDefinition def;
    std::string why;
    const bool ok = BuildStandardPipePart(part, &def, &why);
    INFO(why);
    CHECK(ok);
    if (!ok)
      continue;
    CHECK(def.name == part.name);
    CHECK_FALSE(def.connections.empty());
    REQUIRE(def.content.cadSolids.size() == 1);
    const brep::Solid& s = *def.content.cadSolids.front();
    CHECK(brep::ProblemText(brep::Validate(s)) == brep::ProblemText(brep::Problem::Ok));
    const brep::MassProperties m = brep::ComputeMassProperties(s);
    CHECK(m.valid);
    CHECK(MeshVolume(s, 2e-4) == Approx(m.volume).epsilon(0.03));
    std::vector<double> lines;
    CHECK(brep::TessellateEdges(s, 1e-3, &lines, nullptr));
    CHECK(brep::TessellateIsolines(s, 4, 1e-3, &lines, nullptr));
  }
}

TEST_CASE("Butt-weld parts stand at the published centre-to-end distances", "[fittings]") {
  // ASME B16.9 in millimetres, from a published table that is not the inch table the parts are built from.
  static const char* sizes[] = {"0.5", "0.75", "1",  "1.25", "1.5", "2",  "2.5", "3",  "3.5", "4", "5",
                                "6",   "8",    "10", "12",   "14",  "16", "18",  "20", "22",  "24"};
  static const double lr90[] = {38,  38,  38,  48,  57,  76,  95,  114, 133, 152, 190,
                                229, 305, 381, 457, 533, 610, 686, 762, 838, 914};
  static const double lr45[] = {16, 19,  22,  25,  29,  35,  44,  51,  57,  64, 79,
                                95, 127, 159, 190, 222, 254, 286, 318, 343, 381};
  static const double tee[] = {25,  29,  38,  48,  57,  64,  76,  86,  95,  105, 124,
                               143, 178, 216, 254, 279, 305, 343, 381, 419, 432};
  for (std::size_t i = 0; i < std::size(sizes); ++i) {
    const std::string n = std::string(sizes[i]) + "in_";
    INFO(n);
    const CadBlockDefinition e90 = Built(n + "ELBOW_90_LR");
    CHECK(Port(e90, "inlet").x == Approx(-lr90[i] * kMm).margin(kMm));
    CHECK(Port(e90, "outlet").y == Approx(lr90[i] * kMm).margin(kMm));
    CHECK(Port(e90, "outlet").centreToEnd == Approx(lr90[i] * kMm).margin(kMm));
    const CadBlockDefinition e45 = Built(n + "ELBOW_45_LR");
    CHECK(Port(e45, "inlet").x == Approx(-lr45[i] * kMm).margin(kMm));
    CHECK(Port(e45, "outlet").x == Approx(std::sqrt(0.5) * Port(e45, "outlet").centreToEnd));
    const CadBlockDefinition t = Built(n + "TEE");
    CHECK(Port(t, "outlet").x == Approx(tee[i] * kMm).margin(kMm));
    CHECK(Port(t, "branch").y == Approx(tee[i] * kMm).margin(kMm));
  }
  const std::pair<const char*, double> outlets[] = {{"2in_x_1in_TEE", 51},   {"4in_x_3in_TEE", 98},
                                                    {"4in_x_2in_TEE", 89},   {"6in_x_4in_TEE", 130},
                                                    {"8in_x_6in_TEE", 168},  {"10in_x_6in_TEE", 194},
                                                    {"12in_x_8in_TEE", 229}, {"24in_x_20in_TEE", 432}};
  for (const auto& [name, mm] : outlets) {
    INFO(name);
    CHECK(Port(Built(name), "branch").y == Approx(mm * kMm).margin(kMm));
  }
}

TEST_CASE("Standard elbow and tee volumes agree with hand calculation", "[fittings]") {
  const double ro = 0.5 * 4.5 / 12.0;
  const double ri = ro - 0.237 / 12.0;  // 4 in schedule 40
  const double wall = kPi * (ro * ro - ri * ri);
  CHECK(VolumeOf(Built("4in_ELBOW_90_LR")) == Approx(wall * 0.5 * (0.5 * kPi)).epsilon(1e-6));
  CHECK(VolumeOf(Built("4in_ELBOW_90_SR")) == Approx(wall * (4.0 / 12.0) * (0.5 * kPi)).epsilon(1e-6));
  // Two crossing rods of one radius share 16r^3/3; a branch stops at the run's centre, so it shares half.
  const double c = 4.12 / 12.0;
  const auto rod = [&](double r) { return kPi * r * r * 3.0 * c - 8.0 * r * r * r / 3.0; };
  CHECK(VolumeOf(Built("4in_TEE")) == Approx(rod(ro) - rod(ri)).epsilon(1e-5));
}

TEST_CASE("Reducing tee and socket-weld volumes agree with hand calculation", "[fittings]") {
  // A branch of radius b, `reach` long from the centre of a run of radius r: what stands outside the run.
  const auto standing = [](double r, double b, double reach) {
    constexpr int kSteps = 20000;
    const double step = 2.0 * b / kSteps;
    double v = 0.0;
    for (int i = 0; i < kSteps; ++i) {
      const double x = -b + (i + 0.5) * step;  // across the run
      v += (reach - std::sqrt(r * r - x * x)) * 2.0 * std::sqrt(b * b - x * x) * step;
    }
    return v;
  };
  const auto area = [](double r) { return kPi * r * r; };
  {
    const double ro = 2.25 / 12.0, ri = ro - 0.237 / 12.0, bo = 1.1875 / 12.0, bi = bo - 0.154 / 12.0;
    const double run = 2.0 * 4.12 / 12.0, reach = 3.5 / 12.0;
    const double expected = area(ro) * run + standing(ro, bo, reach) - area(ri) * run - standing(ri, bi, reach);
    CHECK(VolumeOf(Built("4in_x_2in_TEE")) == Approx(expected).epsilon(1e-3));
  }
  const double socket = 0.5 * 61.225 * kMm, ro = socket + 6.95 * kMm, ri = (1.1875 - 0.154) / 12.0;
  const double depth = 16.0 * kMm;
  const double widened = (area(socket) - area(ri)) * depth;  // one socket, beyond the bore
  // A mitred bend holds its section times the length of its centreline.
  const double arm90 = (38.0 + 16.0) * kMm, arm45 = (25.0 + 16.0) * kMm;
  CHECK(VolumeOf(Built("2in_SW_ELBOW_90")) == Approx((area(ro) - area(ri)) * 2.0 * arm90 - 2.0 * widened).epsilon(1e-4));
  CHECK(VolumeOf(Built("2in_SW_ELBOW_45")) == Approx((area(ro) - area(ri)) * 2.0 * arm45 - 2.0 * widened).epsilon(1e-4));
  const auto tee = [&](double r) { return 3.0 * area(r) * arm90 - 8.0 * r * r * r / 3.0; };
  CHECK(VolumeOf(Built("2in_SW_TEE")) == Approx(tee(ro) - tee(ri) - 3.0 * widened).epsilon(1e-4));
}

TEST_CASE("A weldolet's volume is what stands between the pipe and its own outline", "[fittings]") {
  // Columns over a grid on the pipe: from the pipe's surface up to the band, taper or outlet end.
  struct Case { const char* name; double run, branch, wall, height, base; };
  for (const Case& c : {Case{"8in_x_2in_WELDOLET", 8.625, 2.375, 0.154, 38.10, 88.90},
                        Case{"24in_x_16in_WELDOLET", 24.0, 16.0, 0.500, 93.66, 463.55}}) {
    INFO(c.name);
    const double pipe = 0.5 * c.run / 12.0;
    const double outer = 0.5 * c.branch / 12.0;
    const double bore = outer - c.wall / 12.0;
    const double base = 0.5 * c.base * kMm;
    const double top = pipe + c.height * kMm;
    const double band = pipe + 0.25 * c.height * kMm;
    constexpr int kSteps = 2000;
    const double step = 2.0 * base / kSteps;
    double volume = 0.0;
    for (int i = 0; i < kSteps; ++i) {
      for (int j = 0; j < kSteps; ++j) {
        const double x = -base + (i + 0.5) * step;
        const double y = -base + (j + 0.5) * step;
        const double r = std::hypot(x, y);
        if (r < bore || r > base)
          continue;
        const double z = r <= outer ? top : band + (base - r) / (base - outer) * (top - band);
        volume += (z - std::sqrt(pipe * pipe - y * y)) * step * step;
      }
    }
    CHECK(VolumeOf(Built(c.name)) == Approx(volume).epsilon(1e-3));
  }
}

TEST_CASE("Standard pipe parts are found by name in any case, and only by a real name", "[fittings]") {
  REQUIRE(FindStandardPipePart("4IN_elbow_90_lr"));
  CHECK(FindStandardPipePart("4in_elbow_90_lr")->partType == CadPipePartType::Elbow90);
  CHECK_FALSE(FindStandardPipePart(""));
  CHECK_FALSE(FindStandardPipePart("4in_ELBOW_91_LR"));
  CHECK_FALSE(FindStandardPipePart("4in_x_4in_WELDOLET"));  // a branch as large as the run takes a tee
}

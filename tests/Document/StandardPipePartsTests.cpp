#include <GoSurvey/Document/StandardPipeParts.hpp>
#include <GoSurvey/Geometry/brep.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <set>
#include <string>
#include <utility>
#include <vector>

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
  int olets = 0;
  for (const StandardPipePart& part : StandardPipeParts()) {
    INFO(part.name);
    CHECK(names.insert(part.name).second);
    // Working out where an olet meets its pipe is slow, so only every ninth one is built.
    if (part.name.find("OLET") != std::string::npos && olets++ % 9 != 0)
      continue;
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
                                                    {"12in_x_8in_TEE", 229}, {"22in_x_10in_TEE", 359},
                                                    {"24in_x_20in_TEE", 432}};
  for (const auto& [name, mm] : outlets) {
    INFO(name);
    CHECK(Port(Built(name), "branch").y == Approx(mm * kMm).margin(kMm));
  }
}

TEST_CASE("Reducers and caps are as long as published, in every size made", "[fittings]") {
  // ASME B16.9 in millimetres, from the same published table.
  struct Row { double size, reducer, cap; std::vector<double> smallEnds; };
  const std::vector<Row> rows = {
      {0.75, 38, 25, {0.5}},
      {1, 51, 38, {0.5, 0.75}},
      {1.25, 51, 38, {0.5, 0.75, 1}},
      {1.5, 64, 38, {0.5, 0.75, 1, 1.25}},
      {2, 76, 38, {0.75, 1, 1.25, 1.5}},
      {2.5, 89, 38, {1, 1.25, 1.5, 2}},
      {3, 89, 51, {1.25, 1.5, 2, 2.5}},
      {3.5, 102, 64, {1.25, 1.5, 2, 2.5, 3}},
      {4, 102, 64, {1.5, 2, 2.5, 3, 3.5}},
      {5, 127, 76, {2, 2.5, 3, 3.5, 4}},
      {6, 140, 89, {2.5, 3, 3.5, 4, 5}},
      {8, 152, 102, {3.5, 4, 5, 6}},
      {10, 178, 127, {4, 5, 6, 8}},
      {12, 203, 152, {5, 6, 8, 10}},
      {14, 330, 165, {6, 8, 10, 12}},
      {16, 356, 178, {8, 10, 12, 14}},
      {18, 381, 203, {10, 12, 14, 16}},
      {20, 508, 229, {12, 14, 16, 18}},
      {22, 508, 254, {14, 16, 18, 20}},
      {24, 508, 267, {16, 18, 20, 22}},
  };
  std::size_t reducers = 0;
  for (const Row& r : rows) {
    const auto label = [](double size) {
      char text[16];
      std::snprintf(text, sizeof(text), "%gin", size);
      return std::string(text);
    };
    const brep::Bounds cap = brep::ComputeBounds(*Built(label(r.size) + "_CAP").content.cadSolids.front());
    CHECK(cap.mx.x - cap.mn.x == Approx(r.cap * kMm).margin(kMm));
    for (const double small : r.smallEnds) {
      for (const char* kind : {"_REDUCER_CONC", "_REDUCER_ECC"}) {
        const CadBlockDefinition def = Built(label(r.size) + "_x_" + label(small) + kind);
        CHECK(Port(def, "outlet").x - Port(def, "inlet").x == Approx(r.reducer * kMm).margin(kMm));
        CHECK(Port(def, "inlet").nominalSize == label(r.size));
        CHECK(Port(def, "outlet").nominalSize == label(small));
        ++reducers;
      }
    }
  }
  std::size_t listed = 0;
  for (const StandardPipePart& p : StandardPipeParts())
    listed += p.partType == CadPipePartType::Reducer;
  CHECK(listed == reducers);
}

TEST_CASE("Olets stand off the pipe by the published height", "[fittings]") {
  // MSS SP-97 heights in inches; the last three are as large as their run.
  struct Row { const char* name; double od, height; };
  for (const Row& r : {Row{"4in_x_1in_WELDOLET", 4.5, 1.0 + 1.0 / 16}, Row{"8in_x_3.5in_WELDOLET", 8.625, 1.875},
                       Row{"12in_x_6in_WELDOLET", 12.75, 2.375}, Row{"24in_x_20in_WELDOLET", 24.0, 4.0},
                       Row{"6in_x_1.5in_SOCKOLET", 6.625, 1.375}, Row{"6in_x_4in_SOCKOLET", 6.625, 1.875},
                       Row{"6in_x_2.5in_THREADOLET", 6.625, 1.8125}, Row{"6in_x_4in_THREADOLET", 6.625, 2.25},
                       Row{"4in_x_4in_WELDOLET", 4.5, 2.0}, Row{"18in_x_18in_WELDOLET", 18.0, 4.0 + 1.0 / 16},
                       Row{"24in_x_24in_WELDOLET", 24.0, 5.375}}) {
    INFO(r.name);
    CHECK(Port(Built(r.name), "branch").z == Approx((0.5 * r.od + r.height) / 12.0).margin(0.02 / 12.0));
  }
}

TEST_CASE("Forged elbows, tees and couplings stop the pipe where published", "[fittings]") {
  // Centre to the bottom of the socket, in millimetres, from a maker's own table. The standard allows 1.5 mm.
  const std::pair<const char*, double> stops[] = {{"0.5in", 15.88}, {"0.75in", 19.05}, {"1in", 22.23}, {"1.25in", 26.99},
                                                  {"1.5in", 31.75}, {"2in", 38.10}};
  for (const auto& [size, mm] : stops)
    for (const char* kind : {"_SW_ELBOW_90", "_SW_TEE"}) {
      INFO(size << kind);
      const CadBlockDefinition def = Built(std::string(size) + kind);
      const CadBlockConnection& in = Port(def, "inlet");
      CHECK(in.centreToEnd - in.modes.front().engagementLength == Approx(mm * kMm).margin(0.6 * kMm));
    }
}

TEST_CASE("Nozzle flanges have the published outline and bolting", "[fittings]") {
  // ASME B16.5 in inches, from a maker's table; the parts are built from the millimetre one.
  struct Row { const char* size; double outside, thick, hub, raised; int bolts; double hole, circle; };
  const Row class150[] = {
      {"0.5", 3.50, .38, 1.19, 1.38, 4, .62, 2.38},      {"0.75", 3.88, .44, 1.50, 1.69, 4, .62, 2.75},
      {"1", 4.25, .50, 1.94, 2.00, 4, .62, 3.12},        {"1.25", 4.62, .56, 2.31, 2.50, 4, .62, 3.50},
      {"1.5", 5.00, .62, 2.56, 2.88, 4, .62, 3.88},      {"2", 6.00, .69, 3.06, 3.62, 4, .75, 4.75},
      {"2.5", 7.00, .81, 3.56, 4.12, 4, .75, 5.50},      {"3", 7.50, .88, 4.25, 5.00, 4, .75, 6.00},
      {"3.5", 8.50, .88, 4.81, 5.50, 8, .75, 7.00},      {"4", 9.00, .88, 5.31, 6.19, 8, .75, 7.50},
      {"5", 10.00, .88, 6.44, 7.31, 8, .88, 8.50},       {"6", 11.00, .94, 7.56, 8.50, 8, .88, 9.50},
      {"8", 13.50, 1.06, 9.69, 10.62, 8, .88, 11.75},    {"10", 16.00, 1.12, 12.00, 12.75, 12, 1.00, 14.25},
      {"12", 19.00, 1.19, 14.38, 15.00, 12, 1.00, 17.00}, {"14", 21.00, 1.31, 15.75, 16.25, 12, 1.12, 18.75},
      {"16", 23.50, 1.38, 18.00, 18.50, 16, 1.12, 21.25}, {"18", 25.00, 1.50, 19.88, 21.00, 16, 1.25, 22.75},
      {"20", 27.50, 1.62, 22.00, 23.00, 20, 1.25, 25.00}, {"24", 32.00, 1.81, 26.12, 27.25, 20, 1.38, 29.50}};
  const Row class300[] = {
      {"0.5", 3.75, .50, 1.50, 1.38, 4, .63, 2.62},      {"0.75", 4.62, .56, 1.88, 1.69, 4, .75, 3.25},
      {"1", 4.88, .62, 2.12, 2.00, 4, .75, 3.50},        {"1.25", 5.25, .69, 2.50, 2.50, 4, .75, 3.88},
      {"1.5", 6.12, .75, 2.75, 2.88, 4, .88, 4.50},      {"2", 6.50, .81, 3.31, 3.62, 8, .75, 5.00},
      {"2.5", 7.50, .94, 3.94, 4.12, 8, .88, 5.88},      {"3", 8.25, 1.06, 4.62, 5.00, 8, .88, 6.62},
      {"3.5", 9.00, 1.12, 5.25, 5.50, 8, .88, 7.25},     {"4", 10.00, 1.19, 5.75, 6.19, 8, .88, 7.88},
      {"5", 11.00, 1.31, 7.00, 7.31, 8, .88, 9.25},      {"6", 12.50, 1.38, 8.12, 8.50, 12, .88, 10.62},
      {"8", 15.00, 1.56, 10.25, 10.62, 12, 1.00, 13.00}, {"10", 17.50, 1.81, 12.62, 12.75, 16, 1.12, 15.25},
      {"12", 20.50, 1.94, 14.75, 15.00, 16, 1.25, 17.75}, {"14", 23.00, 2.06, 16.75, 16.25, 20, 1.25, 20.25},
      {"16", 25.50, 2.19, 19.00, 18.50, 20, 1.38, 22.50}, {"18", 28.00, 2.31, 21.00, 21.00, 24, 1.38, 24.75},
      {"20", 30.50, 2.44, 23.12, 23.00, 24, 1.38, 27.00}, {"24", 36.00, 2.69, 27.62, 27.25, 24, 1.63, 32.00}};
  const auto check = [](const Row& r, const char* pressureClass) {
    const CadBlockDefinition def = Built(std::string(r.size) + "in_NOZZLE_" + pressureClass);
    INFO(def.name);
    const double tol = 0.08;  // the metric edition rounds outside diameters to the nearest 5 mm
    double rimRadius = 0.0, rimHeight = 0.0, hub = 0.0, raised = 0.0;
    std::set<std::pair<long, long>> holes;
    double holeRadius = 0.0, circle = 0.0;
    for (const brep::Face& f : def.content.cadSolids.front()->faces) {
      const brep::Surface& sf = f.surface;
      if (sf.kind == brep::SurfaceKind::Cone)
        hub = std::max({hub, 12.0 * sf.radius, 12.0 * sf.radius2});
      if (sf.kind != brep::SurfaceKind::Cylinder)
        continue;
      const double off = 12.0 * std::hypot(sf.frame.origin.x, sf.frame.origin.y);
      if (off > 0.01) {
        holes.insert({std::lround(1e4 * sf.frame.origin.x), std::lround(1e4 * sf.frame.origin.y)});
        holeRadius = 12.0 * sf.radius;
        circle = off;
      } else if (12.0 * sf.radius > rimRadius) {
        rimRadius = 12.0 * sf.radius;
        rimHeight = 12.0 * sf.height;
      }
      if (off <= 0.01 && std::fabs(12.0 * sf.height * 25.4 - 2.0) < 1e-6)
        raised = 12.0 * sf.radius;
    }
    CHECK(2.0 * rimRadius == Approx(r.outside).margin(2.0 * tol));
    CHECK(rimHeight == Approx(r.thick).margin(0.01));
    CHECK(2.0 * hub == Approx(r.hub).margin(0.05));
    CHECK(2.0 * raised == Approx(r.raised).margin(0.01));
    CHECK(static_cast<int>(holes.size()) == r.bolts);
    CHECK(2.0 * holeRadius == Approx(r.hole).margin(0.01));
    CHECK(2.0 * circle == Approx(r.circle).margin(0.01));
  };
  for (const Row& r : class150)
    check(r, "CS150");
  for (const Row& r : class300)
    check(r, "CS300");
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
  CHECK_FALSE(FindStandardPipePart("4in_x_6in_WELDOLET"));
}

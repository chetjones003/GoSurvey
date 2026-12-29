// Cut and fill held to hand math (issue #1908). HandMathVolumes.py works the answers in exact fractions and
// HandMathVolumes.ps1 checks them from cross-sections; nothing here shares math with the app.
#include <catch2/catch_test_macros.hpp>

#include <GoSurvey/Terrain/surfacestats.hpp>
#include <GoSurvey/Terrain/surfacevolume.hpp>
#include <GoSurvey/Terrain/tinvolume.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <regex>
#include <string>
#include <utility>
#include <vector>

#include "CadCommands.hpp"

namespace {

struct Mesh {
  std::vector<double> xyz;
  std::vector<std::uint32_t> faces;
};

struct Pair {
  Mesh base, other;
  std::vector<std::pair<double, double>> ring;
  double common = 0.0, cutArea = 0.0, fillArea = 0.0, cut = 0.0, fill = 0.0;
};

std::vector<Pair> Pairs() {
  std::vector<Pair> all;
  const auto point = [](Mesh& m, long long x, long long y, long long z) {
    m.xyz.insert(m.xyz.end(), {static_cast<double>(x) / 1000.0, static_cast<double>(y) / 1000.0, static_cast<double>(z) / 1000.0});
  };
#define PAIR() all.emplace_back();
#define BASE_POINT(x, y, z) point(all.back().base, x, y, z);
#define OTHER_POINT(x, y, z) point(all.back().other, x, y, z);
#define BASE_FACE(a, b, c) all.back().base.faces.insert(all.back().base.faces.end(), {a, b, c});
#define OTHER_FACE(a, b, c) all.back().other.faces.insert(all.back().other.faces.end(), {a, b, c});
#define RING(x, y) all.back().ring.push_back({static_cast<double>(x) / 1000.0, static_cast<double>(y) / 1000.0});
#define ANSWER(common_, cutArea_, fillArea_, cut_, fill_) \
  all.back().common = common_, all.back().cutArea = cutArea_, all.back().fillArea = fillArea_, all.back().cut = cut_, \
  all.back().fill = fill_;
#include "HandMathVolumes.inc"
#undef PAIR
#undef BASE_POINT
#undef OTHER_POINT
#undef BASE_FACE
#undef OTHER_FACE
#undef RING
#undef ANSWER
  return all;
}

struct Tally {
  const char* name;
  int checked = 0, wrong = 0;
  double worst = 0.0;
  std::string first;
  explicit Tally(const char* n) : name(n) {}
  void Near(double got, double want, double tolerance, size_t pair) {
    ++checked;
    const double off = std::fabs(got - want);
    worst = std::max(worst, std::isnan(off) ? HUGE_VAL : off / tolerance);
    if (off <= tolerance) return;
    char buf[160];
    std::snprintf(buf, sizeof(buf), "\n  pair %zu: got %.9f, by hand %.9f", pair, got, want);
    if (wrong++ < 3) first += buf;
  }
  void Finish(int atLeast) const {
    INFO(name << ": wrong " << wrong << " of " << checked << ", worst " << worst << " of the tolerance" << first);
    CHECK(wrong == 0);
    CHECK(checked >= atLeast);
  }
};

/// Coordinates three million feet out are doubles good to about 5e-10 ft, and that moves every boundary and height.
double AreaTolerance(const Pair& p) { return 2e-8 * std::sqrt(p.common) + 1e-12 * p.common; }
double VolumeTolerance(const Pair& p) { return 2e-8 * (p.common + std::sqrt(p.common) * (p.cut + p.fill) / p.common); }

}  // namespace

TEST_CASE("Cut and fill between two surfaces match hand math", "[handmath][volumes][issue1908]") {
  Tally common("common area"), cutArea("cut area"), fillArea("fill area"), cut("cut"), fill("fill"), net("net"), swapped("swapped"),
      map("cut/fill map");
  const std::vector<Pair> pairs = Pairs();
  for (size_t i = 0; i < pairs.size(); ++i) {
    const Pair& p = pairs[i];
    std::vector<float> cutMap, fillMap;
    const auto* ring = p.ring.empty() ? nullptr : &p.ring;
    const SurfaceVolumeResult r =
        ComputeSurfaceVolume(p.base.xyz, p.base.faces, p.other.xyz, p.other.faces, &cutMap, &fillMap, ring);
    REQUIRE(r.overlapped);
    const double at = AreaTolerance(p), vt = VolumeTolerance(p);
    common.Near(r.commonAreaFt2, p.common, at, i);
    cutArea.Near(r.cutAreaFt2, p.cutArea, at, i);
    fillArea.Near(r.fillAreaFt2, p.fillArea, at, i);
    cut.Near(r.cutFt3, p.cut, vt, i);
    fill.Near(r.fillFt3, p.fill, vt, i);
    net.Near(r.netFt3, p.fill - p.cut, 2.0 * vt, i);
    const SurfaceVolumeResult back = ComputeSurfaceVolume(p.other.xyz, p.other.faces, p.base.xyz, p.base.faces, nullptr, nullptr, ring);
    swapped.Near(back.fillFt3, p.cut, vt, i);
    swapped.Near(back.cutFt3, p.fill, vt, i);
    // An imported surface may list its triangles' corners clockwise.
    std::vector<std::uint32_t> clockwise = p.base.faces;
    for (size_t k = 0; k + 2 < clockwise.size(); k += 3) std::swap(clockwise[k + 1], clockwise[k + 2]);
    const SurfaceVolumeResult turned = ComputeSurfaceVolume(p.base.xyz, clockwise, p.other.xyz, p.other.faces, nullptr, nullptr, ring);
    swapped.Near(turned.cutFt3, p.cut, vt, i);
    swapped.Near(turned.fillFt3, p.fill, vt, i);
    if (p.base.xyz[0] > 10000.0) continue;  // the map is drawn in floats near the drawing's origin
    const auto drawn = [](const std::vector<float>& t) {
      double area = 0.0;
      for (size_t k = 0; k + 8 < t.size(); k += 9)
        area += 0.5 * std::fabs((static_cast<double>(t[k + 3]) - t[k]) * (static_cast<double>(t[k + 7]) - t[k + 1]) -
                                (static_cast<double>(t[k + 4]) - t[k + 1]) * (static_cast<double>(t[k + 6]) - t[k]));
      return area;
    };
    map.Near(drawn(cutMap), p.cutArea, 1e-5 * p.common, i);
    map.Near(drawn(fillMap), p.fillArea, 1e-5 * p.common, i);
  }
  for (const Tally* t : {&common, &cutArea, &fillArea, &cut, &fill, &net}) t->Finish(40);
  swapped.Finish(160);
  map.Finish(40);
}

TEST_CASE("A volume surface holds the hand-math cut and fill", "[handmath][volumes][issue1908]") {
  Tally area("area"), cut("cut"), fill("fill");
  const std::vector<Pair> pairs = Pairs();
  for (size_t i = 0; i < pairs.size(); ++i) {
    const Pair& p = pairs[i];
    if (!p.ring.empty()) continue;
    const TinBuildResult tin = BuildTinVolumeSurface(p.base.xyz, p.base.faces, p.other.xyz, p.other.faces, 0.0, 0.0);
    REQUIRE(tin.ok());
    const SurfaceStats s = ComputeSurfaceStats(tin.vertsXyz, tin.indices, 0, true);
    // Its corners are shared to a millionth of a foot.
    area.Near(s.area2d, p.common, 1e-5 * std::sqrt(p.common), i);
    cut.Near(s.volumeCutFt3, p.cut, 1e-5 * std::sqrt(p.common) + 1e-7 * (p.cut + p.fill), i);
    fill.Near(s.volumeFillFt3, p.fill, 1e-5 * std::sqrt(p.common) + 1e-7 * (p.cut + p.fill), i);
  }
  for (const Tally* t : {&area, &cut, &fill}) t->Finish(30);
}

TEST_CASE("VOLUMES prints the hand-math yardage, clipped by curves too", "[handmath][volumes][issue1908]") {
  for (const double origin : {0.0, 2000000.0}) {
    AppCommandState st;
    st.displayLinearPrecision = 4;
    st.drawing.worldDocumentOriginX = origin;
    std::vector<std::string> log;
    const auto surface = [&](const char* name, std::vector<double> xyz, std::vector<std::uint32_t> faces) {
      auto tin = std::make_shared<CadTin>();
      tin->vertsXyz = std::move(xyz);
      tin->indices = std::move(faces);
      CadSurface s;
      s.name = name;
      s.tin = tin;
      st.drawing.cadSurfaces.push_back(std::move(s));
    };
    surface("Ground", {-200, -200, 100, 400, -200, 100, 400, 400, 100, -200, 400, 100}, {0, 1, 2, 0, 2, 3});
    surface("Five Up", {-200, -200, 105, 400, -200, 105, 400, 400, 105, -200, 400, 105}, {0, 1, 2, 0, 2, 3});
    // A 100 x 60 pad 5 ft up with 3:1 slopes, so its toe is 130 x 90: 5/6 x (6000 + 4 x 115 x 75 + 11700) = 43,500 ft3.
    surface("Pad", {0, 0, 105, 100, 0, 105, 100, 60, 105, 0, 60, 105, -15, -15, 100, 115, -15, 100, 115, 75, 100, -15, 75, 100},
            {0, 1, 2, 0, 2, 3, 4, 5, 1, 4, 1, 0, 5, 6, 2, 5, 2, 1, 6, 7, 3, 6, 3, 2, 7, 4, 0, 7, 0, 3});
    const auto run = [&](const std::string& text) {
      char buf[128];
      std::snprintf(buf, sizeof(buf), "%s", text.c_str());
      ProcessCommandLineSubmit(buf, sizeof(buf), st, log);
      return log.back();
    };
    const std::string quotes = "\"Ground\" (base) vs \"";
    CHECK(run("VOLUMES Ground, Pad") == "VOLUMES \xE2\x80\x94 " + quotes +
          "Pad\" (comparison): cut 0.0000 yd3, fill 1611.1111 yd3, net 1611.1111 yd3, "
          "cut area 0.0000 ft2, fill area 11700.0000 ft2, common area 11700.0000 ft2.");
    // Clips: a circle of R 50 drawn as two half-circle arcs, then a 100 x 50 slot with round ends of R 25.
    const auto clip = [&](std::vector<double> xyz, std::vector<double> bulges) {
      auto& d = st.drawing;
      if (d.userPolylineOffsets.empty()) d.userPolylineOffsets.push_back(0);
      d.userPolylineVerts.insert(d.userPolylineVerts.end(), xyz.begin(), xyz.end());
      d.userPolylineVertsBulge.insert(d.userPolylineVertsBulge.end(), bulges.begin(), bulges.end());
      for (size_t k = 0; k < bulges.size(); ++k) d.userPolylineVertsNormal.insert(d.userPolylineVertsNormal.end(), {0.0, 0.0, 1.0});
      d.userPolylineOffsets.push_back(static_cast<int>(d.userPolylineVerts.size() / 3));
      d.userPolylineClosed.push_back(1);
      EntityAttributes attrs;
      attrs.id = 500 + d.userPolylineAttrs.size();
      d.userPolylineAttrs.push_back(attrs);
    };
    clip({0, 0, 0, 100, 0, 0}, {1.0, 1.0});
    clip({0, 0, 0, 100, 0, 0, 100, 50, 0, 0, 50, 0}, {0.0, 1.0, 0.0, 1.0});
    // 5 x pi x 50^2 = 39,269.9082 ft3; 5 x (5000 + pi x 25^2) = 34,817.4770 ft3.
    CHECK(run("VOLUMES Ground, Five Up, 500") == "VOLUMES \xE2\x80\x94 " + quotes +
          "Five Up\" (comparison): cut 0.0000 yd3, fill 1454.4410 yd3, net 1454.4410 yd3, "
          "cut area 0.0000 ft2, fill area 7853.9816 ft2, common area 7853.9816 ft2.");
    CHECK(run("VOLUMES Five Up, Ground, 501").find("cut 1289.5362 yd3, fill 0.0000 yd3, net -1289.5362 yd3, cut area 6963.4954 ft2") !=
          std::string::npos);
  }
}

TEST_CASE("A flat boundary trims a surface without pulling it down", "[handmath][volumes][issue1908]") {
  for (const double origin : {0.0, 2000000.0}) {
    AppCommandState st;
    st.displayLinearPrecision = 4;
    st.drawing.worldDocumentOriginX = origin;
    std::vector<std::string> log;
    const auto run = [&](const std::string& text) {
      char buf[128];
      std::snprintf(buf, sizeof(buf), "%s", text.c_str());
      ProcessCommandLineSubmit(buf, sizeof(buf), st, log);
      return log.back();
    };
    // Shots every 30 ft on a hillside rising 2% to the east, and a stray low shot outside the boundary.
    CadSurface hill, level;
    hill.name = "Hill";
    level.name = "Level";
    for (int i = -4; i <= 8; ++i)
      for (int j = -6; j <= 6; ++j) {
        const double x = 30.0 * i + (j % 3), y = 30.0 * j + (i % 2);
        hill.addedPointXyz.insert(hill.addedPointXyz.end(), {x, y, i == -4 && j == -6 ? 20.0 : 100.0 + 0.02 * x});
        level.addedPointXyz.insert(level.addedPointXyz.end(), {x, y, 90.0});
      }
    auto& d = st.drawing;
    d.cadSurfaces = {hill, level};
    d.cadSurfaceAttrs.resize(2);
    d.cadSurfaceAttrs[0].id = 900;
    d.cadSurfaceAttrs[1].id = 901;
    d.userPolylineOffsets = {0, 2};  // a circle of R 50 about 50,0, drawn at elevation 0
    d.userPolylineVerts = {0, 0, 0, 100, 0, 0};
    d.userPolylineVertsBulge = {1.0, 1.0};
    d.userPolylineVertsNormal = {0, 0, 1, 0, 0, 1};
    d.userPolylineClosed = {1};
    d.userPolylineAttrs.resize(1);
    d.userPolylineAttrs[0].id = 500;
    for (const CadBoundaryKind kind : {CadBoundaryKind::Outer, CadBoundaryKind::Clip, CadBoundaryKind::Hide}) {
      d.cadSurfaces[0].boundaries = {CadSurfaceBoundary{500, kind, ""}};
      run("SURFACEREBUILD");
      REQUIRE(d.cadSurfaces[0].tin);
      const std::string shown = run("VOLUMES Hill, Level");
      INFO(shown);
      const SurfaceStats s = ComputeSurfaceStats(d.cadSurfaces[0].tin->vertsXyz, d.cadSurfaces[0].tin->indices, 0);
      if (kind == CadBoundaryKind::Hide) {
        const SurfaceStats whole = ComputeSurfaceStats(d.cadSurfaces[1].tin->vertsXyz, d.cadSurfaces[1].tin->indices, 0);
        CHECK(std::fabs(whole.area2d - s.area2d - 7853.98163397448) < 1e-5);
        continue;
      }
      // The ground's average height over a circle is its height at the centre, 101: 11 x pi x 50^2 = 86,393.7980 ft3.
      CHECK(shown.find("cut 3199.7703 yd3, fill 0.0000 yd3") != std::string::npos);
      CHECK(shown.find("common area 7853.9816 ft2") != std::string::npos);
      CHECK(std::fabs(s.minZ - 100.0) < 1e-3);  // not 20, and not 0; the ring stands off a curve by 0.0007
      CHECK(std::fabs(s.maxZ - 102.0) < 1e-3);
      CHECK(std::fabs(s.meanSlopePct - 2.0) < 1e-6);
    }
  }
}

TEST_CASE("Surfaces that only share an edge have no common ground", "[handmath][volumes][issue1908]") {
  // Two triangles either side of a sloping line, 20 ft apart in height; the second one's corner lies part way along it.
  int overlapped = 0;
  for (int k = 0; k < 200; ++k) {
    const double x = 40000.0 + 7.3 * k, y = 90000.0 - 3.1 * k, dx = 300.0 + k / 7.0, dy = 170.0 + k / 3.0, u = (k + 1) / 211.0;
    const std::vector<double> base = {x, y, 100, x + dx, y + dy, 100, x - dy, y + dx, 100};
    const std::vector<double> comp = {x + u * dx, y + u * dy, 120, x + dy, y - dx, 120, x + dx, y + dy, 120};
    const SurfaceVolumeResult r = ComputeSurfaceVolume(base, {0, 1, 2}, comp, {0, 1, 2});
    overlapped += r.overlapped || r.cutFt3 != 0.0 || r.fillFt3 != 0.0;
  }
  CHECK(overlapped == 0);
  // One foot of real overlap is still measured: a strip 1 ft by 10 ft, 20 ft deep.
  const std::vector<double> flat = {0, 0, 100, 10, 0, 100, 10, 10, 100, 0, 10, 100}, past = {9, 0, 120, 19, 0, 120, 19, 10, 120, 9, 10, 120};
  const std::vector<std::uint32_t> two = {0, 1, 2, 0, 2, 3};
  CHECK(std::fabs(ComputeSurfaceVolume(flat, two, past, two).fillFt3 - 200.0) < 1e-9);
}

TEST_CASE("Volume reports print hand-math numbers under the right surfaces", "[handmath][volumes][issue1908]") {
  Tally words("reported numbers");
  const std::filesystem::path csv = std::filesystem::temp_directory_path() / "gosurvey-handmath-volumes.csv";
  const std::vector<Pair> pairs = Pairs();
  for (size_t i = 0; i < pairs.size(); ++i) {
    const Pair& p = pairs[i];
    CAPTURE(i);
    const int units = std::vector<int>{2, 6, 1, 4}[i % 4];  // feet, metres, inches, millimetres
    const double perUnit = units == 6 ? 1.0 : units == 4 ? 1.0e9 : units == 1 ? 46656.0 : 27.0;
    const std::string cubic = units == 6 || units == 4 ? "m3" : "yd3";
    const std::string square = units == 6 ? "m2" : units == 4 ? "mm2" : units == 1 ? "in2" : "ft2";
    const int places = static_cast<int>(i % 7);
    AppCommandState st;
    st.displayLinearPrecision = places;
    st.drawing.drawingInsUnits = units;
    std::vector<std::string> log;
    const auto run = [&](const std::string& text) {
      char buf[512];
      std::snprintf(buf, sizeof(buf), "%s", text.c_str());
      ProcessCommandLineSubmit(buf, sizeof(buf), st, log);
      return log.back();
    };
    const auto surface = [&](const char* name, const Mesh& m, std::uint64_t id) {
      auto tin = std::make_shared<CadTin>();
      tin->vertsXyz = m.xyz;
      tin->indices = m.faces;
      CadSurface s;
      s.name = name;
      s.tin = tin;
      st.drawing.cadSurfaces.push_back(std::move(s));
      EntityAttributes attrs;
      attrs.id = id;
      st.drawing.cadSurfaceAttrs.push_back(attrs);
    };
    surface("Before", p.base, 901);
    surface("After", p.other, 902);
    std::string clip;
    if (!p.ring.empty()) {
      auto& d = st.drawing;
      if (d.userPolylineOffsets.empty()) d.userPolylineOffsets.push_back(0);
      for (const auto& [x, y] : p.ring) d.pushVertex(CadPolyVertex{x, y, 0.0});
      d.userPolylineOffsets.push_back(static_cast<int>(p.ring.size()));
      d.userPolylineClosed.push_back(1);
      EntityAttributes attrs;
      attrs.id = 903;
      d.userPolylineAttrs.push_back(attrs);
      clip = "903";
    }
    // A printed number is right when the hand answer lies within half of its last digit.
    const auto check = [&](const std::string& shown, double want, bool volume) {
      const double per = volume ? perUnit : 1.0;
      const size_t dot = shown.find('.');
      REQUIRE((dot == std::string::npos ? 0 : static_cast<int>(shown.size() - dot - 1)) == places);
      words.Near(std::stod(shown) * per, want, 0.5 * per * std::pow(10.0, -places) + 2.0 * (volume ? VolumeTolerance(p) : AreaTolerance(p)), i);
    };
    const auto six = [&](const std::vector<std::string>& shown, bool swapped) {
      REQUIRE(shown.size() == 6);
      check(shown[0], swapped ? p.fill : p.cut, true);
      check(shown[1], swapped ? p.cut : p.fill, true);
      check(shown[2], swapped ? p.cut - p.fill : p.fill - p.cut, true);
      check(shown[3], swapped ? p.fillArea : p.cutArea, false);
      check(shown[4], swapped ? p.cutArea : p.fillArea, false);
      check(shown[5], p.common, false);
    };
    const auto numbers = [&](const std::string& text) {
      std::vector<std::string> out;
      const std::regex number("(-?[0-9]+(?:\\.[0-9]+)?) (" + cubic + "|" + square + ")(?![0-9a-z])");
      for (std::sregex_iterator it(text.begin(), text.end(), number), end; it != end; ++it) out.push_back((*it)[1]);
      return out;
    };
    const auto table = [&] {
      run("VOLREPORT TABLE");
      REQUIRE(!st.drawing.cadTables.empty());
      std::string all;
      for (size_t k = 2; k < 14; k += 2) all += st.drawing.cadTables.back().cells[k] + " " + st.drawing.cadTables.back().cells[k + 1] + "\n";
      return numbers(all);
    };
    const auto rows = [&] {
      run("VOLCSV " + csv.string());
      std::ifstream f(csv);
      std::vector<std::vector<std::string>> out;
      for (std::string line, cell; std::getline(f, line);) {
        out.emplace_back();
        for (size_t at = 0; at <= line.size();) {
          const size_t comma = std::min(line.find(',', at), line.size());
          cell = line.substr(at, comma - at);
          if (const size_t space = cell.find(' '); space != std::string::npos) cell.resize(space);  // its unit
          out.back().push_back(cell);
          at = comma + 1;
        }
      }
      return out;
    };
    const auto tail = [](const std::vector<std::string>& row) { return std::vector<std::string>(row.begin() + 3, row.end()); };

    run("VOLDASH PICK Before, After");
    if (!clip.empty()) run("VOLDASH CLIP " + clip);
    for (CadSurface& s : st.drawing.cadSurfaces) s.builtAtRevision = st.cadGpuRevision;
    six(numbers(run("VOLDASH RECOMPUTE")), false);
    run("VOLREPORT");
    REQUIRE(st.drawing.cadAnnotations.size() == 1);
    six(numbers(st.drawing.cadAnnotations[0].text), false);
    six(table(), false);
    run("VOLDASH ADD Stage");
    // The surfaces picked the other way round, not worked out yet: the old numbers must not go under their names.
    run("VOLDASH PICK After, Before");
    run("VOLDASH ADD Wrong");
    CHECK(st.volumeDashboard.rows.size() == 1);
    auto sheet = rows();
    REQUIRE(sheet.size() == 3);
    for (size_t r = 1; r < 3; ++r) {
      REQUIRE(sheet[r].size() == 9);
      CHECK(sheet[r][1] == "\"Before\"");
      CHECK(sheet[r][2] == "\"After\"");
      six(tail(sheet[r]), false);
    }
    // VOLUMES is newer than the dashboard now, so the text, the table and the sheet all follow it.
    six(numbers(run("VOLUMES After, Before" + (clip.empty() ? "" : ", " + clip))), true);
    run("VOLREPORT");
    six(numbers(st.drawing.cadAnnotations.back().text), true);
    six(table(), true);
    sheet = rows();
    REQUIRE(sheet.size() == 3);
    CHECK(sheet[2][1] == "\"After\"");
    CHECK(sheet[1][0] == "\"Stage\"");
    CHECK(sheet[2][0] == "\"volumes\"");
    six(tail(sheet[2]), true);
    six(tail(sheet[1]), false);  // the row added before keeps its own
  }
  std::filesystem::remove(csv);
  words.Finish(54 * 40);
}

TEST_CASE("A volume is never kept under a boundary it was not worked out in, or shown after a newer empty one",
          "[handmath][volumes][issue1908]") {
  AppCommandState st;
  st.drawing.drawingInsUnits = 2;
  std::vector<std::string> log;
  const auto run = [&](const std::string& text) {
    char buf[256];
    std::snprintf(buf, sizeof(buf), "%s", text.c_str());
    ProcessCommandLineSubmit(buf, sizeof(buf), st, log);
  };
  const auto level = [&](const char* name, double x, double z, std::uint64_t id) {
    auto tin = std::make_shared<CadTin>();
    tin->vertsXyz = {x, 0, z, x + 30, 0, z, x + 30, 30, z, x, 30, z};
    tin->indices = {0, 1, 2, 0, 2, 3};
    CadSurface s;
    s.name = name;
    s.tin = tin;
    st.drawing.cadSurfaces.push_back(std::move(s));
    EntityAttributes attrs;
    attrs.id = id;
    st.drawing.cadSurfaceAttrs.push_back(attrs);
  };
  level("Low", 0, 0, 901);
  level("High", 0, 3, 902);
  level("Away", 500, 0, 903);
  auto& d = st.drawing;
  d.userPolylineOffsets = {0, 4};
  for (const auto& [x, y] : {std::pair{0.0, 0.0}, {10.0, 0.0}, {10.0, 10.0}, {0.0, 10.0}}) d.pushVertex({x, y, 0.0});
  d.userPolylineClosed = {1};
  d.userPolylineAttrs = {{}};
  d.userPolylineAttrs[0].id = 904;
  run("VOLDASH PICK Low, High");
  for (CadSurface& s : d.cadSurfaces) s.builtAtRevision = st.cadGpuRevision;
  run("VOLDASH RECOMPUTE");
  run("VOLDASH CLIP 904");
  run("VOLDASH ADD Stale");
  CHECK(st.volumeDashboard.rows.empty());  // 30 x 30 x 3, not the 10 x 10 x 3 inside the boundary
  run("VOLUMES Low, High, 904");
  run("VOLDASH ADD Inside");
  REQUIRE(st.volumeDashboard.rows.size() == 1);
  CHECK(std::fabs(st.volumeDashboard.rows[0].result.fillFt3 - 300.0) < 1e-9);
  run("VOLUMES Low, Away");
  run("VOLREPORT");
  REQUIRE(!d.cadAnnotations.empty());
  CHECK(d.cadAnnotations.back().text.find("no common area") != std::string::npos);
  CHECK(st.lastVolumeResult.fillFt3 == 0.0);
}

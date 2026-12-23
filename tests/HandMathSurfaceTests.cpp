// Ground surfaces held to hand math (issue #1908). HandMathSurfaces.py works the triangles, heights, grades, contours,
// profiles and lines of sight in whole numbers and exact fractions; HandMathSurfaces.ps1 checks them by other formulas.
// Nothing here shares math with the app: the app is given the shots and asked through its own commands.
#include <catch2/catch_test_macros.hpp>

#include <GoSurvey/Geometry/brep.hpp>
#include <GoSurvey/Survey/AlignmentGroundModel.hpp>
#include <GoSurvey/Terrain/surfacequery.hpp>
#include <GoSurvey/Terrain/surfacestats.hpp>
#include <GoSurvey/Terrain/tinbuild.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "CadCommands.hpp"
#include "HandMath.hpp"
#include "HandMathJob.hpp"

namespace {

using handmath::After;
using handmath::Job;
using handmath::Tally;
using handmath::Typed;

struct Mark { double station, z; };
struct Path {
  long long x0 = 0, y0 = 0, x1 = 0, y1 = 0;                            // a straight line
  long long azimuth = 0, delta = 0, t0 = 0, radius = 0, t1 = 0;        // or a tangent, a curve and a tangent
  bool curved = false, right = false;
  std::vector<Mark> marks;
};
struct Spot { long long x, y; bool on; double z, grade, slope, aspect; };
struct Level { long long z; double length, mx, my; };
struct Sight { long long x0, y0, h0, x1, y1, h1; bool blocked; double x, y; };
struct Ground {
  long long interval = 0;
  std::vector<std::vector<long long>> shots;
  int breakline[2] = {-1, -1};
  int triangles = 0;
  double plan = 0, face = 0, low = 0, high = 0, smallest = 0, largest = 0;
  double grades[6] = {};
  std::vector<Level> levels;
  std::vector<Spot> spots;
  std::vector<Path> paths;
  std::vector<Sight> sights;
};

const std::vector<Ground>& Grounds() {
  static const std::vector<Ground> all = [] {
    std::vector<Ground> g;
#define SURFACE(step) g.emplace_back(); g.back().interval = step;
#define SHOT(x, y, z) g.back().shots.push_back({x, y, z});
#define BREAKLINE(a, b) g.back().breakline[0] = a, g.back().breakline[1] = b;
#define TOTALS(n, plan_, face_, low_, high_, small_, large_) \
  g.back().triangles = n, g.back().plan = plan_, g.back().face = face_, g.back().low = low_, g.back().high = high_, \
  g.back().smallest = small_, g.back().largest = large_;
#define GRADES(a, b, c, d, e, f) \
  { const double v[] = {a, b, c, d, e, f}; std::copy(v, v + 6, g.back().grades); }
#define LEVEL(z, length, mx, my) g.back().levels.push_back({z, length, mx, my});
#define SPOT(x, y, z, grade, slope, aspect) g.back().spots.push_back({x, y, true, z, grade, slope, aspect});
#define OFF(x, y) g.back().spots.push_back({x, y, false, 0, 0, 0, 0});
#define LINE(ax, ay, bx, by) { Path p; p.x0 = ax; p.y0 = ay; p.x1 = bx; p.y1 = by; g.back().paths.push_back(p); }
#define ROUTE(x, y, az, first, r, turn, toRight, last) \
  { Path p; p.x0 = x; p.y0 = y; p.azimuth = az; p.t0 = first; p.radius = r; p.delta = turn; p.right = toRight != 0; \
    p.t1 = last; p.curved = true; g.back().paths.push_back(p); }
#define MARK(station, z) g.back().paths.back().marks.push_back({station, z});
#define SIGHT(ax, ay, ah, bx, by, bh, blocked, x, y) g.back().sights.push_back({ax, ay, ah, bx, by, bh, blocked != 0, x, y});
#include "HandMathSurfaces.inc"
#undef SURFACE
#undef SHOT
#undef BREAKLINE
#undef TOTALS
#undef GRADES
#undef LEVEL
#undef SPOT
#undef OFF
#undef LINE
#undef ROUTE
#undef MARK
#undef SIGHT
    return g;
  }();
  return all;
}

std::string Where(size_t surface, size_t item) { return "surface " + std::to_string(surface) + " item " + std::to_string(item); }

/// How far a height can move when a coordinate 13.4 million feet out moves by a double's last place there (2e-9 ft).
double HeightTolerance(const Ground& g) { return 1e-8 * (1.0 + g.grades[1] / 100.0); }

}  // namespace

TEST_CASE("Surfaces have the hand-math triangles, areas and grades", "[handmath][surfaces][issue1908]") {
  Tally area("areas"), grade("grades"), shown("SURFACESTATS");
  for (size_t i = 0; i < Grounds().size(); ++i) {
    const Ground& g = Grounds()[i];
    Job job(g.shots, g.breakline);
    REQUIRE(job.Tin());
    const SurfaceStats s = ComputeSurfaceStats(job.Tin()->vertsXyz, job.Tin()->indices, 0);
    INFO("surface " << i);
    CHECK(s.triangles == g.triangles);
    CHECK(s.points == static_cast<int>(g.shots.size()));
    // The origin is taken off a coordinate 13.4 million feet out, which is good to 2e-9 ft; that moves a border.
    const double border = 2e-8 * std::sqrt(g.plan);
    area.Near(s.area2d, g.plan, border, Where(i, 0));
    area.Near(s.area3d, g.face, border * (1.0 + g.grades[1] / 100.0), Where(i, 1));
    area.Near(s.minTriArea2d, g.smallest, border, Where(i, 2));
    area.Near(s.maxTriArea2d, g.largest, border, Where(i, 3));
    area.Near(s.minZ, g.low, 1e-10, Where(i, 4));
    area.Near(s.maxZ, g.high, 1e-10, Where(i, 5));
    const double got[] = {s.minSlopePct, s.maxSlopePct, s.meanSlopePct, s.minSlopeDeg, s.maxSlopeDeg, s.meanSlopeDeg};
    for (size_t k = 0; k < 6; ++k) grade.Near(got[k], g.grades[k], 1e-8 * (1.0 + g.grades[k]), Where(i, k));
    const std::string line = job.Run("SURFACESTATS Ground");
    INFO(line);
    CHECK(line.find(" " + std::to_string(g.triangles) + " triangles") != std::string::npos);
    shown.Near(After(line, "2D area "), g.plan, 6e-9 + border, Where(i, 0));
    shown.Near(After(line, "3D area "), g.face, 6e-9 + border * (1.0 + g.grades[1] / 100.0), Where(i, 1));
    shown.Near(After(line, "%), slope "), g.grades[3], 0.00501, Where(i, 2));
    shown.Near(After(line, "% (mean "), g.grades[2], 0.00501, Where(i, 3));
  }
  area.Finish(200);
  grade.Finish(200);
  shown.Finish(140);
}

TEST_CASE("A surface reaches its outer shots along a side that is nearly straight", "[handmath][surfaces][issue1908]") {
  // A 1000 x 400 field whose south side bows in by up to 0.1 ft: the ground between the end shots is still ground.
  std::vector<TinInputPoint> shots = {{0, 0, 100}, {1000, 0, 110}, {1000, 400, 114}, {0, 400, 104}, {450, 220, 105.5}};
  for (int i = 1; i < 20; ++i) {
    const double x = 50.0 * i;
    shots.push_back({x, 0.4 * (x / 1000.0) * (1.0 - x / 1000.0), 100 + x / 100});
  }
  const TinBuildResult tin = BuildTin(shots);
  REQUIRE(tin.ok());
  const SurfaceStats s = ComputeSurfaceStats(tin.vertsXyz, tin.indices, 0);
  CHECK(std::fabs(s.area2d - 400000.0) < 1e-6);
  double z = 0.0;
  CHECK(TinElevationAt(tin.vertsXyz, tin.indices, 500.0, 0.05, &z));
  CHECK(std::fabs(z - 105.0) < 1e-3);
  // A side that is straight but for a last-digit shot gets no slivers.
  shots = {{0, 0, 100}, {1000, 0, 110}, {1000, 400, 114}, {0, 400, 104}, {333.333, 0.001, 250}};
  const TinBuildResult plain = BuildTin(shots);
  CHECK(plain.indices.size() == 9);
}

TEST_CASE("Spot elevations, grades and falls match hand math", "[handmath][surfaces][issue1908]") {
  Tally height("height"), grade("grade"), slope("slope"), aspect("aspect"), shown("SURFELEV"), between("grade between"), draped("DRAPE");
  int off = 0;
  for (size_t i = 0; i < Grounds().size(); ++i) {
    const Ground& g = Grounds()[i];
    Job job(g.shots, g.breakline);
    REQUIRE(job.Tin());
    const TinSurfaceQuery ask(job.Tin()->vertsXyz, job.Tin()->indices);
    const double tolerance = HeightTolerance(g);
    const Spot* last = nullptr;
    std::vector<const Spot*> onGround;
    for (size_t k = 0; k < g.spots.size(); ++k) {
      const Spot& s = g.spots[k];
      const std::string where = Where(i, k), at = Typed(s.x) + "," + Typed(s.y);
      job.Run("SURFELEV");
      const std::string line = job.Run(at);
      job.Run(at);  // the same spot again ends the command
      double z = NAN, pct = NAN, deg = NAN, way = NAN;
      const bool on = ask.elevationAt(job.X(s.x), job.Y(s.y), &z);
      INFO(where << " " << line);
      CHECK(on == s.on);
      if (!s.on) {
        CHECK(line.find("outside surface") != std::string::npos);
        ++off;
        continue;
      }
      onGround.push_back(&s);
      height.Near(z, s.z, tolerance, where);
      shown.Near(After(line, "elevation "), s.z, tolerance + 6e-9, where);
      if (s.grade >= 0.0) {
        CHECK(ask.slopePercentAt(job.X(s.x), job.Y(s.y), &pct));
        CHECK(ask.slopeAngleDegAt(job.X(s.x), job.Y(s.y), &deg));
        grade.Near(pct, s.grade, 1e-9 * (1.0 + s.grade), where);
        slope.Near(deg, s.slope, 1e-8, where);
        shown.Near(After(line, "grade "), s.grade, 0.00501, where);
        shown.Near(After(line, "slope "), s.slope, 0.00501, where);
        if (s.aspect >= 0.0) {
          CHECK(ask.aspectDegAt(job.X(s.x), job.Y(s.y), &way));
          aspect.Near(std::remainder(way - s.aspect, 360.0), 0.0, 1e-7, where);
          shown.Near(std::remainder(After(line, "aspect ") - s.aspect, 360.0), 0.0, 0.00501, where);
        }
      }
      if (last) {
        job.Run("SURFELEV");
        job.Run(Typed(last->x) + "," + Typed(last->y));
        const std::string to = job.Run(at);
        const double dx = static_cast<double>(s.x - last->x) / 1000.0, dy = static_cast<double>(s.y - last->y) / 1000.0;
        const double run = std::sqrt(dx * dx + dy * dy);
        between.Near(After(to, "vert "), s.z - last->z, 2.0 * tolerance + 6e-9, where);
        between.Near(After(to, "horiz "), run, 1e-8, where);
        if (std::fabs(s.z - last->z) > 1e-6) between.Near(After(to, "grade "), 100.0 * (s.z - last->z) / run, 0.00501, where);
      }
      last = &s;
    }
    // One polyline through every spot on the ground, draped.
    auto& d = job.st.drawing;
    d.userPolylineOffsets = {0, static_cast<int>(onGround.size())};
    for (const Spot* s : onGround) {
      d.userPolylineVerts.insert(d.userPolylineVerts.end(), {job.X(s->x), job.Y(s->y), 0.0});
      d.userPolylineVertsBulge.push_back(0.0);
      d.userPolylineVertsNormal.insert(d.userPolylineVertsNormal.end(), {0.0, 0.0, 1.0});
    }
    d.userPolylineClosed = {0};
    d.userPolylineAttrs.resize(1);
    d.userPolylineAttrs[0].id = 500;
    job.st.selection = {{SelectedEntity::Type::Polyline, 0}};
    job.Run("DRAPE Ground");
    REQUIRE(d.userPolylineVerts.size() == 3 * onGround.size());
    for (size_t k = 0; k < onGround.size(); ++k) draped.Near(d.userPolylineVerts[3 * k + 2], onGround[k]->z, tolerance, Where(i, k));
  }
  height.Finish(300);
  for (const Tally* t : {&grade, &slope, &aspect}) t->Finish(250);
  shown.Finish(1000);
  between.Finish(600);
  draped.Finish(300);
  CHECK(off >= 100);
}

TEST_CASE("Contours run where hand math puts them", "[handmath][surfaces][issue1908]") {
  Tally length("length"), centre("centre");
  for (size_t i = 0; i < Grounds().size(); ++i) {
    const Ground& g = Grounds()[i];
    Job job(g.shots, g.breakline);
    REQUIRE(job.Tin());
    auto& d = job.st.drawing;
    REQUIRE_FALSE(d.surfaceStyles.empty());
    for (SurfaceStyle& style : d.surfaceStyles) {
      style.minorIntervalFt = static_cast<double>(g.interval) / 1000.0;
      style.majorIntervalFt = static_cast<double>(5 * g.interval) / 1000.0;
      style.minorContour.visible = style.majorContour.visible = true;
    }
    const std::string said = job.Run("EXTRACT Ground");
    INFO("surface " << i << " " << said);
    std::map<long long, Level> got;
    const double x0 = job.X(g.shots[0][0]), y0 = job.Y(g.shots[0][1]);
    for (size_t p = 0; p + 1 < d.userPolylineOffsets.size(); ++p) {
      const size_t from = static_cast<size_t>(d.userPolylineOffsets[p]), to = static_cast<size_t>(d.userPolylineOffsets[p + 1]);
      const double z = d.userPolylineVerts[3 * from + 2];
      const long long mils = std::llround(z * 1000.0);
      CHECK(z == static_cast<double>(mils) / 1000.0);  // 100.3, not 100.30000000000001
      Level& l = got[mils];
      const size_t count = to - from, legs = d.userPolylineClosed[p] ? count : count - 1;
      for (size_t k = 0; k < legs; ++k) {
        const double* a = &d.userPolylineVerts[3 * (from + k)];
        const double* b = &d.userPolylineVerts[3 * (from + (k + 1) % count)];
        CHECK(a[2] == z);
        const double leg = std::hypot(b[0] - a[0], b[1] - a[1]);
        l.length += leg;
        l.mx += leg * ((a[0] + b[0]) / 2.0 - x0);
        l.my += leg * ((a[1] + b[1]) / 2.0 - y0);
      }
    }
    int drawn = 0;
    for (size_t k = 0; k < g.levels.size(); ++k) {
      const Level& want = g.levels[k];
      const double size = std::sqrt(g.plan);
      const Level l = got[want.z];
      length.Near(l.length, want.length, 1e-7 + 1e-10 * size, Where(i, k));
      centre.Near(l.mx, want.mx, (1e-7 + 1e-10 * size) * size, Where(i, k));
      centre.Near(l.my, want.my, (1e-7 + 1e-10 * size) * size, Where(i, k));
      drawn += want.length > 1e-6;
    }
    int extra = 0;
    for (const auto& [z, l] : got)
      extra += l.length > 1e-6 && std::none_of(g.levels.begin(), g.levels.end(), [z = z](const Level& w) { return w.z == z; });
    CHECK(extra == 0);
    CHECK(drawn > 0);
  }
  length.Finish(200);
  centre.Finish(400);
}

TEST_CASE("Profiles hold every break in the ground", "[handmath][surfaces][issue1908]") {
  Tally marks("breaks"), heights("heights between"), range("printed range");
  for (size_t i = 0; i < Grounds().size(); ++i) {
    const Ground& g = Grounds()[i];
    Job job(g.shots, g.breakline);
    REQUIRE(job.Tin());
    for (size_t k = 0; k < g.paths.size(); ++k) {
      const Path& p = g.paths[k];
      const std::string where = Where(i, k);
      if (p.marks.empty()) continue;
      std::string said;
      if (p.curved) {
        constexpr double kRad = 3.14159265358979323846 / 1800000.0;
        alignment::Alignment a;
        REQUIRE(a.AppendTangent({job.X(p.x0), job.Y(p.y0)}, static_cast<double>(p.azimuth) * kRad, static_cast<double>(p.t0) / 1000.0));
        REQUIRE(a.AppendCurveByDelta(static_cast<double>(p.radius) / 1000.0, static_cast<double>(p.delta) * kRad, p.right));
        REQUIRE(a.AppendTangent(static_cast<double>(p.t1) / 1000.0));
        a.name = "Route";
        job.st.drawing.alignments = {a};
        said = job.Run("QUICKPROFILE Ground, Route");
      } else {
        said = job.Run("QUICKPROFILE Ground, " + Typed(p.x0) + ", " + Typed(p.y0) + ", " + Typed(p.x1) + ", " + Typed(p.y1));
      }
      INFO(where << " " << said);
      const auto& samples = job.st.quickProfile.samples;
      REQUIRE(samples.size() >= 2);
      const double steep = 1.0 + g.grades[1] / 100.0;
      double low = HUGE_VAL, high = -HUGE_VAL;
      for (const Mark& m : p.marks) {
        // A break is a sample on the ground at that station: nothing is read off between samples here.
        double best = HUGE_VAL, z = NAN;
        for (const SurfaceProfileSample& s : samples)
          if (s.onSurface && std::fabs(s.station - m.station) < best) best = std::fabs(s.station - m.station), z = s.z;
        marks.Near(best, 0.0, 1e-6, where + " station " + std::to_string(m.station));
        heights.Near(z, m.z, 2e-6 * steep, where + " station " + std::to_string(m.station));
        low = std::min(low, m.z);
        high = std::max(high, m.z);
      }
      if (p.curved) continue;  // between breaks the ground along a curve isn't straight
      range.Near(After(said, "elev "), low, 1e-7 * steep, where);
      range.Near(After(said, " to "), high, 1e-7 * steep, where);
      for (const SurfaceProfileSample& s : samples) {
        if (!s.onSurface) continue;
        for (size_t m = 1; m < p.marks.size(); ++m) {
          const Mark &a = p.marks[m - 1], &b = p.marks[m];
          if (s.station < a.station || s.station > b.station || b.station - a.station < 1e-6) continue;
          heights.Near(s.z, a.z + (b.z - a.z) * (s.station - a.station) / (b.station - a.station), 1e-7 * steep, where);
          break;
        }
      }
    }
  }
  marks.Finish(1000);
  heights.Finish(2000);
  range.Finish(200);
}

TEST_CASE("Lines of sight stop where hand math says", "[handmath][surfaces][issue1908]") {
  Tally place("where the sight is blocked");
  int clear = 0;
  for (size_t i = 0; i < Grounds().size(); ++i) {
    const Ground& g = Grounds()[i];
    Job job(g.shots, g.breakline);
    REQUIRE(job.Tin());
    for (size_t k = 0; k < g.sights.size(); ++k) {
      const Sight& s = g.sights[k];
      const std::string said = job.Run("SURFACEVISIBILITY Ground, LOS, " + Typed(s.x0) + ", " + Typed(s.y0) + ", " + Typed(s.h0) +
                                       ", " + Typed(s.x1) + ", " + Typed(s.y1) + ", " + Typed(s.h1));
      INFO(Where(i, k) << " " << said);
      CHECK((said.find("target is visible") != std::string::npos) == !s.blocked);
      CHECK((said.find("target is obstructed") != std::string::npos) == s.blocked);
      if (!s.blocked) {
        ++clear;
        continue;
      }
      const size_t comma = said.find(", ", said.find("obstruction at "));
      REQUIRE(comma != std::string::npos);
      place.Near(After(said, "obstruction at "), s.x, 1e-6, Where(i, k));
      place.Near(std::strtod(said.c_str() + comma + 2, nullptr), s.y, 1e-6, Where(i, k));
    }
  }
  place.Finish(24);
  CHECK(clear >= 40);
}

TEST_CASE("A ridge a thousandth of a foot over the line of sight hides the target", "[handmath][surfaces][issue1908]") {
  // Level ground with a ridge across the middle, looked over from 10 ft up at each end.
  const int none[2] = {-1, -1};
  for (const long long ridge : {9999LL, 10001LL}) {
    std::vector<std::vector<long long>> shots;
    for (const long long y : {0LL, 50000LL})
      for (const long long x : {0LL, 20000LL, 50000LL, 80000LL, 100000LL}) shots.push_back({x, y, x == 50000 ? ridge : 0});
    Job job(shots, none);
    REQUIRE(job.Tin());
    const std::string said = job.Run("SURFACEVISIBILITY Ground, LOS, 10, 25, 10, 90, 25, 10");
    INFO(ridge << " " << said);
    CHECK((said.find("target is obstructed") != std::string::npos) == (ridge > 10000));
    CHECK((said.find("target is visible") != std::string::npos) == (ridge < 10000));
  }
}

TEST_CASE("A profile round a curve breaks at every line it bows over", "[handmath][surfaces][issue1908]") {
  // Ground in strips, four close together at every foot north, and a half circle: it meets the line x = i where
  // i = cx - r cos(s / r), y = j where j = r sin(s / r). Many of the tops bow over a strip or two and back.
  constexpr int kAcross = 60;
  constexpr double kPi = 3.14159265358979323846;
  std::vector<double> rows, xyz;
  for (int j = 0; j <= 30; ++j)
    for (const double more : {0.0, 0.03, 0.06, 0.09}) rows.push_back(j + more);
  std::vector<std::uint32_t> faces;
  for (size_t j = 0; j < rows.size(); ++j)
    for (int i = 0; i <= kAcross; ++i) xyz.insert(xyz.end(), {1.0 * i, rows[j], (i * 7 + static_cast<int>(j) * 5) % 4 * 0.5});
  for (std::uint32_t j = 0; j + 1 < rows.size(); ++j)
    for (std::uint32_t i = 0; i < kAcross; ++i) {
      const std::uint32_t a = j * (kAcross + 1) + i, b = a + 1, c = a + kAcross + 1, d = c + 1;
      faces.insert(faces.end(), {a, b, d, a, d, c});
    }
  const TinSurfaceQuery ask(xyz, faces);
  Tally breaks("breaks");
  for (int k = 0; k < 180; ++k) {
    // The last sixty are placed so that only the bow of a piece reaches the next cell of the triangle index.
    const double r = k < 60 ? 9.752 + 0.3006 * k : k < 120 ? 10.002 + 0.3 * (k - 60) : 6.031 + 0.0015 * (k - 120), cx = 30.0;
    const double south = k < 120 ? 0.25 : 1.0;
    alignment::Alignment a;
    REQUIRE(a.AppendTangent({cx - r, south}, 0.0, 1e-3));
    REQUIRE(a.AppendCurveByDelta(r, kPi, true));
    std::vector<alignment::GroundPoint> samples;
    std::string err;
    REQUIRE(alignment::SampleGround(a, ask, 1000.0, 1000, &samples, &err));
    alignment::AddGroundBreaks(a, xyz, faces, [&](double x, double y, double* z) { return ask.elevationAt(x, y, z); }, &samples);
    std::vector<double> want;
    for (const double row : rows) {
      const double up = (row - south - 1e-3) / r;
      if (up > 0.0 && up < 1.0) want.insert(want.end(), {1e-3 + r * std::asin(up), 1e-3 + r * (kPi - std::asin(up))});
    }
    for (int i = 0; i <= kAcross; ++i)
      if (std::fabs(cx - i) < r) want.push_back(1e-3 + r * std::acos((cx - i) / r));
    for (const double station : want) {
      double best = HUGE_VAL;
      for (const alignment::GroundPoint& p : samples)
        if (p.hasGround) best = std::min(best, std::fabs(p.internalStation - a.StartStation() - station));
      breaks.Near(best, 0.0, 1e-6, "radius " + std::to_string(r) + " station " + std::to_string(station));
    }
  }
  breaks.Finish(20000);
}

TEST_CASE("PADSOLID gives the hand-math cut and fill, and solids to match", "[handmath][surfaces][padsolid][issue1908]") {
  struct Pad {
    std::vector<double> xyz, ring;
    std::vector<std::uint32_t> faces;
    double z = 0.0, common = 0.0, cut = 0.0, fill = 0.0;
  };
  std::vector<Pad> pads;
  long long ox = 0, oy = 0;
#define PAIR() pads.emplace_back(); ox = -1;
#define BASE_POINT(x, y, h) \
  if (ox < 0) ox = (x) / 1000000 * 1000000, oy = (y) / 1000000 * 1000000; \
  pads.back().xyz.insert(pads.back().xyz.end(), {static_cast<double>((x) - ox) / 1000.0, static_cast<double>((y) - oy) / 1000.0, \
                                                 static_cast<double>(h) / 1000.0});
#define OTHER_POINT(x, y, h) pads.back().z = static_cast<double>(h) / 1000.0;
#define BASE_FACE(a, b, c) pads.back().faces.insert(pads.back().faces.end(), {a, b, c});
#define OTHER_FACE(a, b, c)
#define RING(x, y) \
  pads.back().ring.insert(pads.back().ring.end(), {static_cast<double>((x) - ox) / 1000.0, static_cast<double>((y) - oy) / 1000.0, 0.0});
#define ANSWER(common_, cutArea_, fillArea_, cut_, fill_) \
  pads.back().common = common_, pads.back().cut = cut_, pads.back().fill = fill_;
#include "HandMathPads.inc"
#undef PAIR
#undef BASE_POINT
#undef OTHER_POINT
#undef BASE_FACE
#undef OTHER_FACE
#undef RING
#undef ANSWER
  Tally printed("printed"), solid("solids");
  for (const bool metric : {false, true})
    for (size_t i = 0; i < pads.size(); ++i) {
      const Pad& p = pads[i];
      AppCommandState st;
      st.displayLinearPrecision = 8;
      if (metric) st.drawing.drawingInsUnits = 6;  // metres
      auto tin = std::make_shared<CadTin>();
      tin->vertsXyz = p.xyz;
      tin->indices = p.faces;
      CadSurface s;
      s.name = "Ground";
      s.tin = tin;
      st.drawing.cadSurfaces.push_back(std::move(s));
      auto& d = st.drawing;
      const size_t n = p.ring.size() / 3;
      d.userPolylineOffsets = {0, static_cast<int>(n)};
      d.userPolylineVerts = p.ring;
      d.userPolylineVertsBulge.assign(n, 0.0);
      for (size_t k = 0; k < n; ++k) d.userPolylineVertsNormal.insert(d.userPolylineVertsNormal.end(), {0.0, 0.0, 1.0});
      d.userPolylineClosed = {1};
      d.userPolylineAttrs.resize(1);
      d.userPolylineAttrs[0].id = 500;
      st.selection = {{SelectedEntity::Type::Polyline, 0}};
      char buf[128];
      std::snprintf(buf, sizeof(buf), "PADSOLID Ground, %.3f", p.z);
      std::vector<std::string> log;
      ProcessCommandLineSubmit(buf, sizeof(buf), st, log);
      std::string said;
      for (const std::string& l : log) said += l + "\n";
      INFO("pad " << i << (metric ? " metric " : " ") << said);
      const double unit = metric ? 1.0 : 27.0;  // 27 cubic feet to the yard
      const double tolerance = 2e-8 * p.common + 1e-8 * (p.cut + p.fill) + 2e-7;  // eight decimals of a yard
      size_t next = 0;
      for (const auto& [label, want] : {std::pair<const char*, double>{"cut solid created, volume ", p.cut}, {"fill solid created, volume ", p.fill}}) {
        if (want < 1e-9) {
          CHECK(said.find(label) == std::string::npos);
          continue;
        }
        printed.Near(After(said, label) * unit, want, tolerance, "pad " + std::to_string(i));
        const size_t at = said.find(label);
        REQUIRE(at != std::string::npos);
        const std::string tail = said.substr(at, said.find('\n', at) - at);
        CHECK((tail.find(" m3.") != std::string::npos) == metric);
        CHECK((tail.find(" yd3.") != std::string::npos) == !metric);
        REQUIRE(d.cadSolids.size() > next);
        const brep::MassProperties mass = brep::ComputeMassProperties(*d.cadSolids[next++]);
        CHECK(mass.valid);
        solid.Near(mass.volume, want, 1e-6 * (p.common + p.cut + p.fill), "pad " + std::to_string(i));
      }
      CHECK(d.cadSolids.size() == next);
    }
  printed.Finish(60);
  solid.Finish(60);
}

// Issue #1908: GRADING must run side slopes out to where hand math says they meet the ground, at the slopes typed. The
// answers come from HandMathGrading.py (exact fractions and 60-digit decimals); HandMathGrading.ps1 confirms them by
// other formulas.
#include "HandMath.hpp"
#include "HandMathJob.hpp"

namespace {

using handmath::Job;
using handmath::Tally;
using handmath::Typed;

struct Meeting { bool found; double x, y, z; bool cut; };
struct Baseline {
  bool closed, left;
  int cut, fill;
  char target;
  long long value;
  int percent;
  std::vector<std::vector<long long>> corners;
  std::vector<Meeting> meets;
};
struct Site {
  std::vector<std::vector<long long>> shots;
  std::vector<Baseline> lines;
};

const std::vector<Site>& Sites() {
  static const std::vector<Site> all = [] {
    std::vector<Site> s;
#define GROUND() s.emplace_back();
#define SHOT(x, y, z) s.back().shots.push_back({x, y, z});
#define BASELINE(closed, left, cut, fill, target, value, percent) \
  s.back().lines.push_back({closed != 0, left != 0, cut, fill, target, value, percent, {}, {}});
#define CORNER(x, y, z) s.back().lines.back().corners.push_back({x, y, z});
#define MEETS(x, y, z, cut) s.back().lines.back().meets.push_back({true, x, y, z, cut != 0});
#define MISSES() s.back().lines.back().meets.push_back({false, 0, 0, 0, false});
#include "HandMathGrading.inc"
#undef GROUND
#undef SHOT
#undef BASELINE
#undef CORNER
#undef MEETS
#undef MISSES
    return s;
  }();
  return all;
}

/// Draws \p points as a feature line and grades from it with the options typed. Returns everything GRADING said.
std::string Grade(Job& job, const std::vector<std::string>& points, bool closed, const std::vector<std::string>& options) {
  job.Run("FEATURELINE Edge");
  for (const std::string& p : points) job.Run(p);
  job.Run(closed ? "CLOSE" : "END");
  CancelActiveCommand(job.st, job.log);
  REQUIRE(job.st.drawing.featureLineInfo.size() == 1);
  job.st.selection = {{SelectedEntity::Type::FeatureLine, 0}};
  std::string said = job.Run("GRADING");
  for (const std::string& o : options) said += job.Run(o);
  return said + job.Run("");
}

}  // namespace

TEST_CASE("Side slopes meet the ground where hand math says", "[handmath][grading][issue1908]") {
  const int none[2] = {-1, -1};
  Tally places("daylight points"), heights("daylight elevations"), counts("stations");
  int number = 0;
  for (const Site& site : Sites())
    for (const Baseline& b : site.lines) {
      const std::string where = "baseline " + std::to_string(number++);
      Job job(site.shots, none);
      REQUIRE(job.Tin());
      std::vector<std::string> points, options;
      for (const auto& p : b.corners) points.push_back(Typed(p[0]) + "," + Typed(p[1]) + "," + Typed(p[2]));
      options = {"C", Typed(b.cut) + ":1", "F", Typed(b.fill) + ":1"};
      if (!b.closed) options.insert(options.end(), {"D", b.left ? "L" : "R"});
      if (b.target == 'S') options.insert(options.end(), {"S", "Ground"});
      else options.insert(options.end(), {"T", std::string(1, b.target), Typed(b.value)});
      if (b.target == 'D') options.push_back(Typed(b.percent));
      const std::string said = Grade(job, points, b.closed, options);
      INFO(where << ": " << said);
      size_t found = 0, cut = 0;
      for (const Meeting& m : b.meets) found += m.found, cut += m.found && m.cut;
      const auto& d = job.st.drawing;
      if (found < (b.closed ? 3u : 2u)) {  // too few to make a line of
        CHECK(d.featureLineInfo.size() == 1);
        continue;
      }
      REQUIRE(d.featureLineInfo.size() == 2);
      const std::vector<double> xyz(d.featureLineVerts.begin() + 3 * d.featureLineOffsets[1], d.featureLineVerts.begin() + 3 * d.featureLineOffsets[2]);
      REQUIRE(xyz.size() == 3 * found);
      CHECK((d.featureLineClosed[1] != 0) == (b.closed && found == b.meets.size()));
      counts.Near(handmath::After(said.substr(said.find("GRADING - cut ")), " at "), static_cast<double>(cut), 0.0, where + ", in cut");
      size_t at = 0;
      for (const Meeting& m : b.meets) {
        if (!m.found) continue;
        places.Near(xyz[at] + d.worldDocumentOriginX, m.x, 1e-6, where);
        places.Near(xyz[at + 1] + d.worldDocumentOriginY, m.y, 1e-6, where);
        heights.Near(xyz[at + 2], m.z, 1e-6, where);
        at += 3;
      }
    }
  places.Finish(1300);
  heights.Finish(650);
  counts.Finish(140);
}

TEST_CASE("A square pad's side faces have the slope typed, corners included", "[handmath][grading][issue1908]") {
  // Level ground at 100, a 100 ft square pad at 110: at 3:1 the toe is a 160 ft square, 30 ft out from every side.
  const int none[2] = {-1, -1};
  Job job({{0, 0, 100000}, {300000, 0, 100000}, {300000, 300000, 100000}, {0, 299000, 100000}}, none);
  const std::string said = Grade(job, {"100,100,110", "200,100,110", "200,200,110", "100,200,110"}, true, {"F", "3:1", "S", "Ground"});
  INFO(said);
  REQUIRE(job.st.drawing.featureLineInfo.size() == 2);
  const std::vector<double> want = {70, 70, 100, 230, 70, 100, 230, 230, 100, 70, 230, 100};
  for (size_t i = 0; i < want.size(); ++i) CHECK(std::fabs(job.st.drawing.featureLineVerts[12 + i] - want[i]) < 1e-9);
}

TEST_CASE("Side slopes stop at a narrow berm and reach the last foot of the surface", "[handmath][grading][issue1908]") {
  // Flat at 100 with a berm half a foot wide and 8 ft high, 20 ft out from the edge of a fill 10 ft up. At 3:1 the slope
  // is 3.333 ft over the flat there, so it stops on the berm's near face: 110 - t / 3 = 100 + 32 (t - 20).
  std::vector<std::vector<long long>> shots;
  for (const long long y : {0LL, 100000LL, 200000LL})
    for (const long long x : {0LL, 50000LL, 70000LL, 70250LL, 70500LL, 300000LL})
      shots.push_back({x, y + x / 1000, x == 70250 ? 108000 : 100000});
  const int none[2] = {-1, -1};
  {
    Job job(shots, none);
    Grade(job, {"50,120,110", "50,130,110"}, false, {"F", "3:1", "D", "R", "S", "Ground"});
    REQUIRE(job.st.drawing.featureLineInfo.size() == 2);
    const double out = 650.0 / (32.0 + 1.0 / 3.0);
    for (size_t v = 0; v < 2; ++v) {
      CHECK(std::fabs(job.st.drawing.featureLineVerts[6 + 3 * v] - 50.0 - out) < 1e-9);
      CHECK(std::fabs(job.st.drawing.featureLineVerts[8 + 3 * v] - (110.0 - out / 3.0)) < 1e-9);
    }
  }
  // The surface ends 30.001 ft out, a thousandth past where the slope lands; then a thousandth short of it.
  for (const long long edge : {80001LL, 79999LL}) {
    Job job({{0, 0, 100000}, {edge, 0, 100000}, {edge, 200000, 100000}, {0, 199000, 100000}}, none);
    const std::string said = Grade(job, {"50,110,110", "50,90,110"}, false, {"F", "3:1", "D", "L", "S", "Ground"});
    INFO(said);
    CHECK(job.st.drawing.featureLineInfo.size() == (edge > 80000 ? 2u : 1u));
  }
}

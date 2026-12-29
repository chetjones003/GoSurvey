// Feature line stations, grades and elevation points against the answer key (issue #1908).
#include <catch2/catch_test_macros.hpp>

#include "CadCommandsInternal.hpp"
#include "HandMath.hpp"
#include "featureline/CadFeatureLineCommands.hpp"

#include <GoSurvey/Geometry/geom2d.hpp>

#include <algorithm>
#include <cmath>
#include <sstream>

namespace {

struct Vert { long long e, n, bulge, z; };
struct Row { double station, length; std::string shownStation, shownLength, back, ahead; };
struct Added { long long station, z; double x, y; };
struct Graded { long long grade; double z; };
struct Line {
  bool closed;
  std::vector<Vert> verts;
  std::vector<Row> rows;
  std::vector<Added> added;
  std::vector<Graded> graded;
};

std::vector<Line> Lines() {
  std::vector<Line> all;
#define NUM(x) std::strtod(#x, nullptr)
#define LINE(closed) all.push_back({closed, {}, {}, {}, {}});
#define VERT(e, n, b, z) all.back().verts.push_back({e, n, b, z});
#define ROW(s, l, ss, sl, gb, ga) all.back().rows.push_back({NUM(s), NUM(l), ss, sl, gb, ga});
#define ADDED(s, z, x, y) all.back().added.push_back({s, z, NUM(x), NUM(y)});
#define GRADED(g, z) all.back().graded.push_back({g, NUM(z)});
#include "HandMathFeatureLines.inc"
#undef GRADED
#undef ADDED
#undef ROW
#undef VERT
#undef LINE
#undef NUM
  return all;
}

struct Tally {
  int checked = 0, wrong = 0;
  double worst = 0.0;
  std::string first;
  void Near(double got, double want, double tolerance, const std::string& what) {
    ++checked;
    const double off = std::fabs(got - want);
    worst = std::max(worst, std::isnan(off) ? HUGE_VAL : off);
    if (off <= tolerance) return;
    char buf[120];
    std::snprintf(buf, sizeof(buf), ": got %.10f, by hand %.10f", got, want);
    if (wrong++ < 3) first += "\n  " + what + buf;
  }
  void Text(const std::string& got, const std::string& want, const std::string& what) {
    ++checked;
    if (got != want && wrong++ < 3) first += "\n  " + what + ": shown " + got + ", by hand " + want;
  }
  void Finish(int atLeast) const {
    INFO(wrong << " of " << checked << " wrong, worst " << worst << first);
    CHECK(wrong == 0);
    CHECK(checked >= atLeast);
  }
};

/// The line under test sits between two others, which no edit may touch.
constexpr int kLine = 2;

struct Run {
  AppCommandState st;
  std::vector<std::string> log;

  void Add(const std::vector<Vert>& verts, bool closed) {
    DrawingContent& d = st.drawing;
    if (d.featureLineOffsets.empty()) d.featureLineOffsets.push_back(0);
    CadFeatureLineInfo info;
    for (const Vert& v : verts) {
      d.featureLineVerts.insert(d.featureLineVerts.end(), {v.e / 1000.0, v.n / 1000.0, v.z / 1000.0});
      d.featureLineElevPt.push_back(0);
      info.segmentBulges.push_back(v.bulge / 1e6);
    }
    d.featureLineOffsets.push_back(static_cast<int>(d.featureLineVerts.size() / 3));
    d.featureLineClosed.push_back(closed ? 1 : 0);
    d.featureLineInfo.push_back(info);
    EntityAttributes attrs;
    attrs.id = 100 + d.featureLineAttrs.size();
    d.featureLineAttrs.push_back(attrs);
  }
  explicit Run(const Line& line) {
    st.documents.resize(2);
    st.activeDrawingIdx = 1;
    Add(kBefore, false);
    Add(line.verts, line.closed);
    Add(kAfter, true);
  }
  void Cmd(const std::string& text) {
    char buf[256];
    std::snprintf(buf, sizeof(buf), "%s", text.c_str());
    ProcessCommandLineSubmit(buf, sizeof(buf), st, log);
  }
  std::vector<FeatureLineElevRow> Table() {
    std::vector<FeatureLineElevRow> rows;
    BuildFeatureLineElevTable(st, kLine - 1, &rows);
    return rows;
  }
  ray3d::Vec3 At(int line, size_t i) {
    const double* v = &st.drawing.featureLineVerts[(static_cast<size_t>(st.drawing.featureLineOffsets[line - 1]) + i) * 3];
    return {v[0], v[1], v[2]};
  }
  void NeighboursUntouched(Tally* tally, const std::string& what) {
    for (const auto& [line, verts] : {std::pair{1, &kBefore}, std::pair{3, &kAfter}})
      for (size_t i = 0; i < verts->size(); ++i) {
        const Vert& v = (*verts)[i];
        const ray3d::Vec3 p = At(line, i);
        tally->Near(std::fabs(p.x - v.e / 1000.0) + std::fabs(p.y - v.n / 1000.0) + std::fabs(p.z - v.z / 1000.0), 0.0, 0.0,
                    what + ": neighbour moved");
        tally->Near(st.drawing.featureLineInfo[line - 1].bulgeAt(i), v.bulge / 1e6, 0.0, what + ": neighbour's arc");
      }
  }
  static inline const std::vector<Vert> kBefore = {{1000, 2000, 500000, 3000}, {9000, 2000, 0, 4000}, {9000, 7000, 0, 5000}};
  static inline const std::vector<Vert> kAfter = {{-1000, -2000, 0, 6000}, {-9000, -2000, -250000, 7000}, {-9000, -7000, 0, 8000}};
};

constexpr double kFar = 2e-8;  // coordinates 13 million feet out are doubles good to about 2e-9

/// Every station, length, elevation and grade of the untouched line.
void AsDrawn(Run& r, const Line& line, Tally* tally, const std::string& what) {
  const auto rows = r.Table();
  tally->Near(static_cast<double>(rows.size()), static_cast<double>(line.rows.size()), 0.0, what + ": points");
  for (size_t i = 0; i < std::min(rows.size(), line.rows.size()); ++i) {
    const std::string at = what + " point " + std::to_string(i + 1);
    tally->Near(rows[i].station, line.rows[i].station, 1e-12 * line.rows[i].station + kFar, at + " station");
    tally->Near(rows[i].lengthAhead, line.rows[i].length, 1e-12 * line.rows[i].length + kFar, at + " length");
    tally->Near(rows[i].elevation, line.verts[i].z / 1000.0, 1e-9, at + " elevation");
  }
}


}  // namespace

TEST_CASE("Feature line tables show the hand-math stations, lengths and grades", "[handmath][featurelines][issue1908]") {
  Tally tally;
  int index = 0;
  for (const Line& line : Lines()) {
    const std::string name = "line " + std::to_string(++index);
    Run r(line);
    AsDrawn(r, line, &tally, name);
    r.log.clear();
    r.Cmd("FLELEV 2");
    for (size_t i = 0; i < line.rows.size(); ++i) {
      const Row& want = line.rows[i];
      const auto pct = [](const std::string& s) { return s == "-" ? s : s + "%"; };
      std::string got = "(missing)";
      for (const std::string& text : r.log) {
        std::istringstream in(text);
        std::string number, word, rest;
        if (in >> number >> word && number == std::to_string(i + 1) && word == "PI") {
          got.clear();
          while (in >> rest) got += (got.empty() ? "" : " ") + rest;
        }
      }
      tally.Text(got, want.shownStation + " " + handmath::Typed(line.verts[i].z) + " " + want.shownLength + " " + pct(want.back) +
                          " " + pct(want.ahead), name + " row " + std::to_string(i + 1));
    }
  }
  tally.Finish(3000);
}

TEST_CASE("Feature line grades and elevations set by command land on the hand-math elevation", "[handmath][featurelines][issue1908]") {
  Tally tally;
  int index = 0;
  for (const Line& line : Lines()) {
    const std::string name = "line " + std::to_string(++index);
    const size_t n = line.verts.size();
    for (size_t i = 0; i < line.graded.size(); ++i) {
      const size_t next = (i + 1) % n;
      const std::string grade = handmath::Typed(line.graded[i].grade), at = name + " leg " + std::to_string(i + 1);
      for (const bool ahead : {true, false}) {
        Run r(line);
        r.Cmd(ahead ? "FLELEV 2 GRADEAHEAD " + std::to_string(i + 1) + " " + grade
                    : "FLELEV 2 GRADEBACK " + std::to_string(next + 1) + " " + grade);
        for (size_t k = 0; k < n; ++k)
          tally.Near(r.At(kLine, k).z, k == next ? line.graded[i].z : line.verts[k].z / 1000.0, 1e-8, at + (ahead ? " ahead" : " back"));
        tally.Near(r.Table()[i].gradeAheadPct, line.graded[i].grade / 1000.0, 1e-7, at + " reads back the grade typed");
        r.NeighboursUntouched(&tally, at);
      }
    }
    Run r(line);
    r.Cmd("FLELEV 2 RAISE -12.345");
    r.Cmd("FLELEV 2 SET 2 " + handmath::Typed(line.verts[0].z + 777));
    for (size_t k = 0; k < n; ++k)
      tally.Near(r.At(kLine, k).z, (k == 1 ? line.verts[0].z + 777 : line.verts[k].z - 12345) / 1000.0, 1e-9, name + " raised, set");
    r.NeighboursUntouched(&tally, name);
  }
  tally.Finish(10000);
}

TEST_CASE("Feature line elevation points go in at the hand-math spot and leave the line alone", "[handmath][featurelines][issue1908]") {
  Tally tally;
  int index = 0;
  for (const Line& line : Lines()) {
    const std::string name = "line " + std::to_string(++index);
    Run r(line);
    // From the far end back, so the points before each one keep their numbers; then all of them are on the line at once.
    for (size_t i = line.added.size(); i-- > 0;)
      r.Cmd("FLELEV 2 INSERT " + handmath::Typed(line.added[i].station) + " " + handmath::Typed(line.added[i].z));
    const auto rows = r.Table();
    tally.Near(static_cast<double>(rows.size()), static_cast<double>(line.verts.size() + line.added.size()), 0.0, name + " points");
    if (rows.size() != line.verts.size() + line.added.size()) continue;
    for (size_t i = 0; i < line.added.size(); ++i) {
      const std::string at = name + " new point " + std::to_string(i + 1);
      const Added& want = line.added[i];
      const ray3d::Vec3 p = r.At(kLine, 2 * i + 1);
      tally.Near(std::hypot(p.x - want.x, p.y - want.y), 0.0, 2e-7, at + " (distance from the right spot)");
      tally.Near(p.z, want.z / 1000.0, 1e-9, at + " elevation");
      tally.Near(rows[2 * i + 1].station, want.station / 1000.0, 1e-7, at + " station");
      tally.Near(rows[2 * i].station, line.rows[i].station, 1e-7, at + ": corner before it, station");
      // The two halves still turn through the arc's whole angle, so the line has not changed shape.
      const auto& info = r.st.drawing.featureLineInfo[kLine - 1];
      tally.Near(std::atan(info.bulgeAt(2 * i)) + std::atan(info.bulgeAt(2 * i + 1)), std::atan(line.verts[i].bulge / 1e6), 1e-12,
                 at + ": arc angle");
      tally.Near(rows[2 * i + 1].isElevationPoint ? 1.0 : 0.0, 1.0, 0.0, at + " kind");
    }
    r.NeighboursUntouched(&tally, name);
    // Taken out again (first to last), the line is as drawn.
    for (size_t i = 0; i < line.added.size(); ++i) r.Cmd("FLELEV 2 DELETE " + std::to_string(i + 2));
    AsDrawn(r, line, &tally, name + " after deleting");
    for (size_t i = 0; i < line.added.size(); ++i) {
      const double bulge = line.verts[i].bulge / 1e6;
      tally.Near(r.st.drawing.featureLineInfo[kLine - 1].bulgeAt(i), bulge, 1e-10 * (1 + bulge * bulge), name + " arc after deleting");
    }
    r.NeighboursUntouched(&tally, name + " after deleting");
  }
  tally.Finish(8000);
}

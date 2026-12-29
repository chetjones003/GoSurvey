// Issue #1908: cross sections must hold every break in the ground at the offset and elevation hand math gives, and the
// section sheets must draw them there. The answers come from HandMathSections.py (exact fractions and 60-digit
// decimals); HandMathSections.ps1 confirms them by other formulas.
#include "HandMath.hpp"
#include "HandMathJob.hpp"
#include "HandMathShapes.hpp"

#include <GoSurvey/Survey/AlignmentSampleLines.hpp>

#include <chrono>
#include <filesystem>

#include "DwgIo.hpp"

namespace {

using handmath::Job;
using handmath::Tally;
using handmath::Typed;

struct Break { double offset, z; bool goesOn; };
struct Cut {
  std::string name;
  double x, y, ux, uy;
  std::vector<Break> breaks;
};
struct Road {
  long long x, y, azimuth, first, radius, delta;
  bool right;
  long long step, last, left, over;
  std::vector<Cut> cuts;
};
struct Site {
  std::vector<std::vector<long long>> shots;
  std::vector<Road> roads;
};

const std::vector<Site>& Sites() {
  static const std::vector<Site> all = [] {
    std::vector<Site> s;
#define GROUND() s.emplace_back();
#define SHOT(x, y, z) s.back().shots.push_back({x, y, z});
#define ROAD(x, y, az, first, r, delta, right, step, last, left, over) \
  s.back().roads.push_back({x, y, az, first, r, delta, right != 0, step, last, left, over, {}});
#define LINE(name, x, y, ux, uy) s.back().roads.back().cuts.push_back({name, x, y, ux, uy, {}});
#define POINT(offset, z, goesOn) s.back().roads.back().cuts.back().breaks.push_back({offset, z, goesOn != 0});
#include "HandMathSections.inc"
#undef GROUND
#undef SHOT
#undef ROAD
#undef LINE
#undef POINT
    return s;
  }();
  return all;
}

/// The site's ground with the road laid over it and cut into sections by command. Returns what the command said.
std::string CutSections(Job& job, const Road& r) {
  constexpr double kRad = 3.14159265358979323846 / 1800000.0;
  alignment::Alignment a;
  REQUIRE(a.AppendTangent({job.X(r.x), job.Y(r.y)}, static_cast<double>(r.azimuth) * kRad, static_cast<double>(r.first) / 1000.0));
  if (r.radius)
    REQUIRE(a.AppendCurveByDelta(static_cast<double>(r.radius) / 1000.0, static_cast<double>(r.delta) * kRad, r.right));
  a.name = "Route";
  a.id = 77;
  job.st.drawing.alignments = {a};
  return job.Run("CREATESAMPLELINES Route, 0, " + Typed(r.last) + ", " + Typed(r.step) + ", " + Typed(r.left) + ", " +
                 Typed(r.over) + ", Ground");
}

/// The sheets are built on Civil 3D's title block, which a test machine may not have: this puts a plain 34 x 22 border
/// where the app looks for it.
struct TitleBlock {
  std::filesystem::path dir;
  std::string before;
  TitleBlock() {
    dir = std::filesystem::temp_directory_path() /
          ("gosurvey-sheets-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const auto folder = dir / "Autodesk" / "C3D 2026" / "enu" / "Template" / "AutoCAD Template";
    std::filesystem::create_directories(folder);
    AppCommandState st;
    std::vector<std::string> log;
    auto& d = st.drawing;
    d.userPolylineOffsets.push_back(0);
    for (const auto& [x, y] : {std::pair{0.0, 0.0}, {34.0, 0.0}, {34.0, 22.0}, {0.0, 22.0}}) {
      d.pushVertex({x, y, 0.0});
      d.userPolylineVertsBulge.push_back(0.0);
      d.userPolylineVertsNormal.insert(d.userPolylineVertsNormal.end(), {0.0, 0.0, 1.0});
    }
    d.userPolylineOffsets.push_back(4);
    d.userPolylineClosed.push_back(1);
    d.userPolylineAttrs.push_back(handmath::Attrs(4));
    REQUIRE(ExportDwgFile(st, (folder / "Generic 24in x 36in Title Block.dwg").string().c_str(), log));
    if (const char* was = std::getenv("LOCALAPPDATA")) before = was;
    _putenv_s("LOCALAPPDATA", dir.string().c_str());
  }
  ~TitleBlock() {
    _putenv_s("LOCALAPPDATA", before.c_str());
    std::error_code ignored;
    std::filesystem::remove_all(dir, ignored);
  }
};

}  // namespace

TEST_CASE("Cross sections hold every break in the ground", "[handmath][sections][issue1908]") {
  const int none[2] = {-1, -1};
  Tally places("section lines"), offsets("offsets"), heights("elevations"), counts("breaks in each section");
  for (size_t i = 0; i < Sites().size(); ++i)
    for (size_t k = 0; k < Sites()[i].roads.size(); ++k) {
      const Road& r = Sites()[i].roads[k];
      Job job(Sites()[i].shots, none);
      REQUIRE(job.Tin());
      const std::string said = CutSections(job, r);
      INFO("site " << i << " road " << k << ": " << said);
      const auto& lines = job.st.drawing.sampleLines;
      REQUIRE(lines.size() == r.cuts.size());
      const double ox = job.st.drawing.worldDocumentOriginX, oy = job.st.drawing.worldDocumentOriginY;
      for (size_t n = 0; n < lines.size(); ++n) {
        const Cut& want = r.cuts[n];
        const alignment::SampleLine& got = lines[n];
        const std::string where = "site " + std::to_string(i) + " road " + std::to_string(k) + " at " + want.name;
        INFO(where);
        CHECK(got.name == want.name);
        places.Near(got.origin.x + ox, want.x, 1e-8, where);
        places.Near(got.origin.y + oy, want.y, 1e-8, where);
        places.Near(got.direction.x, want.ux, 1e-11, where);
        places.Near(got.direction.y, want.uy, 1e-11, where);
        counts.Near(static_cast<double>(got.section.size()), static_cast<double>(want.breaks.size()), 0.0, where);
        for (size_t p = 0; p < std::min(got.section.size(), want.breaks.size()); ++p) {
          const std::string spot = where + " offset " + std::to_string(want.breaks[p].offset);
          offsets.Near(got.section[p].offset, want.breaks[p].offset, 1e-7, spot);
          heights.Near(got.section[p].ground, want.breaks[p].z, 1e-7, spot);
          if (p + 1 < want.breaks.size())
            counts.Near(got.section[p].gapAfter, !want.breaks[p].goesOn, 0.0, spot + ", ground goes on");
        }
      }
    }
  places.Finish(1800);
  offsets.Finish(1250);
  heights.Finish(1250);
  counts.Finish(1400);
}

TEST_CASE("Section sheets draw the ground to the scale they print", "[handmath][sections][issue1908]") {
  const TitleBlock titleBlock;
  const int none[2] = {-1, -1};
  Tally places("ground on the sheets, in inches");
  for (size_t i = 0; i < Sites().size(); i += 3) {
    const Road& r = Sites()[i].roads[1];
    Job job(Sites()[i].shots, none);
    REQUIRE(job.Tin());
    CutSections(job, r);
    const long long axis = Sites()[i].shots[0][2] / 10000 * 10000;
    const std::string said = job.Run("CREATESECTIONSHEETS Route, ALL, 4, " + Typed(axis));
    INFO("site " << i << ": " << said);
    const auto& sheets = job.st.drawing.paperLayouts;
    REQUIRE(sheets.size() == (r.cuts.size() + 3) / 4);
    for (size_t s = 0; s < sheets.size(); ++s) {
      double across = NAN, down = NAN;
      for (const CadAnnotation& t : sheets[s].paperTexts)
        if (t.text.rfind("Horizontal 1", 0) == 0) across = handmath::After(t.text, "Horizontal 1\" = "), down = handmath::After(t.text, "Vertical 1\" = ");
      REQUIRE(across >= 1.0);
      REQUIRE(down >= 1.0);
      const std::vector<Cut> cuts(r.cuts.begin() + static_cast<long>(4 * s), r.cuts.begin() + static_cast<long>(std::min(r.cuts.size(), 4 * s + 4)));
      size_t lines = 0;  // an axis for each section, then its ground; the title block's own lines come first
      for (const Cut& c : cuts) {
        ++lines;
        for (size_t p = 0; p + 1 < c.breaks.size(); ++p) lines += c.breaks[p].goesOn;
      }
      const std::vector<double>& drawn = sheets[s].paperLines;
      REQUIRE(drawn.size() >= 6 * lines);
      const double* at = drawn.data() + drawn.size() - 6 * lines;
      for (const Cut& c : cuts) {
        const double middle = (at[0] + at[3]) / 2, level = at[1], half = (at[3] - at[0]) / 2;
        CHECK(at[1] == at[4]);
        at += 6;
        for (size_t p = 0; p + 1 < c.breaks.size(); ++p) {
          if (!c.breaks[p].goesOn) continue;
          for (size_t end = 0; end < 2; ++end) {
            const Break& b = c.breaks[p + end];
            places.Near(at[3 * end], middle + b.offset / across, 1e-8, "site " + std::to_string(i) + " at " + c.name);
            places.Near(at[3 * end + 1], level + (b.z - static_cast<double>(axis) / 1000.0) / down, 1e-7, "site " + std::to_string(i) + " at " + c.name);
            CHECK(std::fabs(b.offset) / across <= half + 1e-9);  // inside its column
          }
          at += 6;
        }
      }
    }
  }
  places.Finish(500);
}

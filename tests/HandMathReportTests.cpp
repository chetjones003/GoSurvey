// Issue #1908: what alignment reports, tables, labels and CSV rows print, and what line labels print for grade, slope
// and true north, must be what a person working by hand would write. The key comes from HandMathReports.py (60-digit
// decimals); HandMathReports.ps1 confirms it by textbook formulas. Text is compared character for character.
#include "HandMath.hpp"
#include "HandMathJob.hpp"

#include <GoSurvey/Core/SheetGrid.hpp>
#include <GoSurvey/Survey/AlignmentLabels.hpp>
#include <GoSurvey/Survey/AlignmentModel.hpp>
#include <GoSurvey/Survey/AlignmentReportModel.hpp>
#include <GoSurvey/Survey/AlignmentTables.hpp>
#include <GoSurvey/Survey/CoordinateSystems.hpp>

#include <limits>
#include <string>
#include <variant>
#include <vector>

#include "annotation/CadLineLabels.hpp"

namespace {
namespace reportskey {

using namespace alignment;
constexpr double NONE = std::numeric_limits<double>::infinity();  // a cell the hand sheet leaves blank

struct Spot {
  double x, y;
  std::string text, offset;
};
struct Sheet {
  Alignment a;
  AlignmentReportFormat format;
  double nextAzimuth = 0.0;
  std::vector<std::string> report, rows, lineRows, curveRows, spiralRows, equationRows, segmentLabels, pointLabels;
  std::vector<std::vector<double>> numbers;
  std::vector<Spot> spots;

  void Start(long long e, long long n, long long tenths) {
    a.name = "KEY";
    a.segmentLabels = true;
    first.start = {static_cast<double>(e) / 1000.0, static_cast<double>(n) / 1000.0};
    first.startAzimuth = static_cast<double>(tenths) * kPi / 6480000.0;
  }
  void Piece(int kind, long long length, long long r0, long long r1, bool right) {
    const double ft = static_cast<double>(length) / 1000.0, from = static_cast<double>(r0) / 1000.0, to = static_cast<double>(r1) / 1000.0;
    if (!a.Empty()) {
      REQUIRE((kind == 0 ? a.AppendTangent(ft) : kind == 1 ? a.AppendCurve(to, ft, right) : a.AppendSpiral(ft, from, to, right)));
      return;
    }
    first.kind = kind == 0 ? alignment::EntityKind::Line : kind == 1 ? alignment::EntityKind::Arc : alignment::EntityKind::Spiral;
    first.length = ft;
    first.radius = to;
    first.startRadius = kind == 2 ? from : 0.0;
    first.right = right;
    REQUIRE(a.AppendRaw(first));
  }
  void Style(int linear, int kind, int places, int decimals, int digits, long long start, long long raw, long long ahead, bool more) {
    format.linearPrecision = linear;
    format.angles = {static_cast<AngleDisplayType>(kind), places, true, 0.0};
    format.station.decimals = decimals;
    format.station.digitsRight = digits;
    a.startingStation = static_cast<double>(start) / 1000.0;
    if (raw < 0) return;
    std::string why;
    INFO(why);
    REQUIRE(a.AddStationEquation({static_cast<double>(raw) / 1000.0, static_cast<double>(ahead) / 1000.0, more}, &why));
  }

 private:
  Entity first;
};

struct Slope {
  long long e, n, z, de, dn, dz;
  int places;
  std::string grade, slope, distance;
};
struct North {
  std::string zone;
  long long x1, y1, x2, y2;
  double grid, truth;  // seconds
};

struct Key {
  std::vector<Sheet> sheets;
  std::vector<Slope> slopes;
  std::vector<North> norths;
  Key() {
#define PATH(e, n, az) sheets.emplace_back(), sheets.back().Start(e, n, az);
#define PIECE(...) sheets.back().Piece(__VA_ARGS__);
#define STYLE(...) sheets.back().Style(__VA_ARGS__);
#define REPORTS(text) sheets.back().report.push_back(text);
#define ROW(text) sheets.back().rows.push_back(text);
#define LINEROW(text) sheets.back().lineRows.push_back(text);
#define CURVEROW(text) sheets.back().curveRows.push_back(text);
#define SPIRALROW(text) sheets.back().spiralRows.push_back(text);
#define EQUATIONROW(text) sheets.back().equationRows.push_back(text);
#define SEGMENTLABEL(text) sheets.back().segmentLabels.push_back(text);
#define POINTLABEL(text) sheets.back().pointLabels.push_back(text);
#define NUMBERS(...) sheets.back().numbers.push_back({__VA_ARGS__});
#define SPOT(...) sheets.back().spots.push_back({__VA_ARGS__});
#define SLOPE(...) slopes.push_back({__VA_ARGS__});
#define NORTH(...) norths.push_back({__VA_ARGS__});
#include "HandMathReports.inc"
#undef PATH
#undef PIECE
#undef STYLE
#undef REPORTS
#undef ROW
#undef LINEROW
#undef CURVEROW
#undef SPIRALROW
#undef EQUATIONROW
#undef SEGMENTLABEL
#undef POINTLABEL
#undef NUMBERS
#undef SPOT
#undef SLOPE
#undef NORTH
  }
};

const Key& TheKey() {
  static const Key key;
  return key;
}

struct Words {
  const char* name;
  int checked = 0, wrong = 0;
  std::string first;
  explicit Words(const char* n) : name(n) {}
  void Same(const std::string& got, const std::string& want, const std::string& where) {
    ++checked;
    if (got != want && wrong++ < 4) first += "\n  " + where + ": shows [" + got + "], by hand [" + want + "]";
  }
  void All(const std::vector<std::string>& got, const std::vector<std::string>& want, const std::string& where) {
    Same(std::to_string(got.size()) + " lines", std::to_string(want.size()) + " lines", where);
    for (size_t i = 0; i < got.size() && i < want.size(); ++i) Same(got[i], want[i], where + ", line " + std::to_string(i + 1));
  }
  void Finish(int atLeast) const {
    INFO(name << ": wrong " << wrong << " of " << checked << first);
    CHECK(wrong == 0);
    CHECK(checked >= atLeast);
  }
};

template <class Cells>
std::string Joined(const Cells& cells, size_t from, size_t count) {
  std::string out;
  for (size_t i = 0; i < count; ++i) out += (i ? "|" : "") + cells[from + i];
  return out;
}

std::vector<std::string> Rows(const Sheet& s, AlignmentTableKind kind) {
  AlignmentTableText t;
  std::string why;
  REQUIRE(BuildAlignmentTableText(s.a, kind, s.format.linearPrecision, s.format.angles, &t, &why, s.format.station));
  std::vector<std::string> out;
  const size_t cols = static_cast<size_t>(t.cols);
  for (size_t at = cols; at + cols <= t.cells.size(); at += cols) out.push_back(Joined(t.cells, at, cols));  // past the header
  return out;
}

}  // namespace reportskey
}  // namespace

TEST_CASE("Alignment reports, tables and labels print what hand math gives", "[handmath][reports][issue1908]") {
  using namespace reportskey;
  Words report("report"), tables("tables"), segments("segment labels"), points("geometry point labels"), spots("station and offset labels");
  int number = 0;
  for (const Sheet& s : TheKey().sheets) {
    const std::string where = "alignment " + std::to_string(number++);
    std::vector<std::string> lines;
    BuildAlignmentReportLines(s.a, s.format, &lines);
    report.All(lines, s.report, where);
    tables.All(Rows(s, AlignmentTableKind::Segment), s.rows, where + " segment table");
    tables.All(Rows(s, AlignmentTableKind::Line), s.lineRows, where + " line table");
    tables.All(Rows(s, AlignmentTableKind::Curve), s.curveRows, where + " curve table");
    tables.All(Rows(s, AlignmentTableKind::Spiral), s.spiralRows, where + " spiral table");
    tables.All(Rows(s, AlignmentTableKind::StationEquation), s.equationRows, where + " equation table");
    std::vector<std::string> labels;
    for (int i = 0; i < static_cast<int>(s.a.Entities().size()); ++i) {
      const Entity& e = s.a.Entities()[static_cast<size_t>(i)];
      std::vector<std::string> parts;
      CurveData curve;
      SpiralData spiral;
      if (e.kind == alignment::EntityKind::Line) parts = LineLabelLines(e, s.format.linearPrecision, s.format.angles);
      else if (s.a.CurveDataFor(i, &curve)) parts = CurveLabelLines(curve, s.format.linearPrecision, s.format.angles);
      else if (SpiralDataFor(i, s.a, &spiral)) parts = SpiralLabelLines(spiral, s.format.linearPrecision);
      labels.push_back(Joined(parts, 0, parts.size()));
    }
    segments.All(labels, s.segmentLabels, where);
    labels.clear();
    for (const GeometryPointLabel& g : CollectGeometryPointLabels(s.a, s.format.station)) labels.push_back(g.text);
    points.All(labels, s.pointLabels, where);
    for (const Spot& spot : s.spots) {
      StationOffsetLabel label;
      label.fixed = label.showCoordinates = true;
      label.fixedPoint = {spot.x, spot.y};
      const StationOffsetLabelPlacement placed = PlaceStationOffsetLabel(s.a, label, s.format.linearPrecision, s.format.station);
      spots.Same(placed.text, spot.text, where);
      REQUIRE(placed.lines.size() == 3);
      spots.Same(placed.lines[2], spot.offset, where);
    }
  }
  report.Finish(2500);
  tables.Finish(700);
  segments.Finish(280);
  points.Finish(400);
  spots.Finish(200);
}

TEST_CASE("The alignment CSV holds the full hand-math values", "[handmath][reports][issue1908]") {
  using namespace reportskey;
  handmath::Tally numbers("csv numbers");
  int number = 0, blanks = 0;
  for (const Sheet& s : TheKey().sheets) {
    const SheetGrid::Grid grid = BuildAlignmentReportCsv(s.a, s.format);
    REQUIRE(grid.size() == s.numbers.size() + 1);
    for (size_t i = 0; i < s.numbers.size(); ++i)
      for (size_t c = 0; c < s.numbers[i].size(); ++c) {
        INFO("alignment " << number << ", row " << i + 1 << ", column " << c + 8);
        const auto& cell = grid[i + 1][c + 7];
        const double want = s.numbers[i][c];
        if (want == NONE) {
          CHECK(std::holds_alternative<std::monostate>(cell));
          ++blanks;
          continue;
        }
        REQUIRE(std::holds_alternative<double>(cell));
        numbers.Near(std::get<double>(cell), want, 1e-9 + 1e-12 * std::fabs(want), "alignment " + std::to_string(number) + ", row " + std::to_string(i + 1) + ", column " + std::to_string(c + 8));
      }
    ++number;
  }
  numbers.Finish(900);
  CHECK(blanks > 900);
}

TEST_CASE("Line labels print hand-math grades and slopes", "[handmath][reports][issue1908]") {
  using namespace reportskey;
  Words words("grades and slopes");
  for (const Slope& c : TheKey().slopes) {
    AppCommandState st;
    st.drawing.drawingInsUnits = 2;
    st.displayLinearPrecision = c.places;
    // Held from a round origin near the line, as a drawing holds it.
    const long long ox = c.e / 1000000 * 1000000, oy = c.n / 1000000 * 1000000;
    const auto ft = [](long long mils) { return static_cast<double>(mils) / 1000.0; };
    st.drawing.worldDocumentOriginX = ft(ox);
    st.drawing.worldDocumentOriginY = ft(oy);
    const double a[3] = {ft(c.e - ox), ft(c.n - oy), ft(c.z)}, b[3] = {ft(c.e - ox + c.de), ft(c.n - oy + c.dn), ft(c.z + c.dz)};
    const std::string where = "from " + handmath::Typed(c.e) + "," + handmath::Typed(c.n) + " rising " + handmath::Typed(c.dz);
    words.Same(LineLabelText(st, static_cast<int>(LineLabelStyle::GradeOverDistance), a, b), c.grade + "\n" + c.distance, where);
    words.Same(LineLabelText(st, static_cast<int>(LineLabelStyle::SlopeOverDistance), a, b), c.slope + "\n" + c.distance, where);
  }
  words.Finish(320);
}

TEST_CASE("Line labels read true north and grid north as hand math does", "[handmath][reports][issue1908]") {
  using namespace reportskey;
  if (!geo::DictionariesLoaded()) REQUIRE(geo::LoadDictionaries(GOSURVEY_CSMAP_DICTIONARY_DIR));
  handmath::Tally grid("grid azimuth, seconds"), truth("geodetic azimuth, seconds");
  for (const North& c : TheKey().norths) {
    AppCommandState st;
    st.drawing.drawingSettings.zoneCode = c.zone;
    const bool metric = c.zone == "TX83-NC" || c.zone == "UTM83-16", international = c.zone == "AZ83-CIF";
    st.drawing.drawingInsUnits = metric ? 6 : 2;
    st.drawing.drawingSettings.footDefinition =
        international ? DrawingSettings::FootDefinition::International : DrawingSettings::FootDefinition::UsSurvey;
    st.angleDisplayType = static_cast<int>(AngleDisplayType::DegMinSec);
    st.angleDisplayPrecision = 4;
    const long long ox = c.x1 / 1000000 * 1000000, oy = c.y1 / 1000000 * 1000000;
    const auto ft = [](long long mils) { return static_cast<double>(mils) / 1000.0; };
    st.drawing.worldDocumentOriginX = ft(ox);
    st.drawing.worldDocumentOriginY = ft(oy);
    const double a[3] = {ft(c.x1 - ox), ft(c.y1 - oy), 0.0}, b[3] = {ft(c.x2 - ox), ft(c.y2 - oy), 0.0};
    const auto seconds = [&](LineLabelStyle style) {
      const std::string text = LineLabelText(st, static_cast<int>(style), a, b);
      const size_t min = text.find("\xC2\xB0"), sec = text.find('\'');
      REQUIRE(sec != std::string::npos);
      return std::strtod(text.c_str(), nullptr) * 3600.0 + std::strtod(text.c_str() + min + 2, nullptr) * 60.0 +
             std::strtod(text.c_str() + sec + 1, nullptr);
    };
    const auto near360 = [](double got, double want) { return want + std::remainder(got - want, 1296000.0); };
    const std::string where = c.zone + " from " + handmath::Typed(c.x1) + "," + handmath::Typed(c.y1);
    grid.Near(near360(seconds(LineLabelStyle::GridAzimuthOverDistance), c.grid), c.grid, 5.1e-5, where);
    truth.Near(near360(seconds(LineLabelStyle::GeodeticAzimuthOverDistance), c.truth), c.truth, 5e-4, where);
  }
  grid.Finish(120);
  truth.Finish(120);
}

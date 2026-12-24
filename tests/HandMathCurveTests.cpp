// Issue #1908: curves, spirals, stations and vertical curves must give the hand-math answer. The answers come from
// HandMathCurves.py (60-digit decimals) and are confirmed by HandMathCurves.ps1 with the handbook formulas.
#include <catch2/catch_test_macros.hpp>

#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Survey/AlignmentModel.hpp>
#include <GoSurvey/Survey/AlignmentProfile.hpp>
#include <GoSurvey/Survey/AlignmentReportModel.hpp>
#include <GoSurvey/Survey/AlignmentTables.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "HandMath.hpp"

namespace {

using namespace alignment;
constexpr double kTenth = kPi / 6480000.0;

double Num(const char* s) { return std::strtod(s, nullptr); }
#define NUM(x) Num(#x)

struct Tally {
  double tolerance;
  int checked = 0, wrong = 0;
  double worst = 0.0;
  std::string first;
  explicit Tally(double t) : tolerance(t) {}
  void operator()(double got, double want, const std::string& what) {
    ++checked;
    const double off = std::fabs(got - want);
    worst = std::max(worst, std::isnan(off) ? HUGE_VAL : off);
    if (off <= tolerance) return;
    char buf[160];
    std::snprintf(buf, sizeof(buf), ": got %.10f, by hand %.10f", got, want);
    if (wrong++ < 3) first += "\n  " + what + buf;
  }
  void Direction(double gotRad, double wantDeg, const std::string& what) {
    (*this)(wantDeg + std::remainder(gotRad * 180.0 / kPi - wantDeg, 360.0), wantDeg, what);
  }
  void At(Point2 got, Point2 want, const std::string& what) {
    (*this)(got.x, want.x, what + " easting");
    (*this)(got.y, want.y, what + " northing");
  }
  void Text(const std::string& got, const std::string& want, const std::string& what) {
    ++checked;
    if (got != want && wrong++ < 3) first += "\n  " + what + ": shown " + got + ", by hand " + want;
  }
};
#define REPORT(tally, count)                                                                      \
  do {                                                                                            \
    INFO(tally.first);                                                                            \
    INFO(#tally << ": wrong " << tally.wrong << " of " << tally.checked << ", worst " << tally.worst); \
    CHECK(tally.wrong == 0);                                                                      \
    CHECK(tally.checked >= (count));                                                              \
  } while (false)

struct Piece {
  int kind;
  double length, r0, r1;
  bool right;
};
struct Stop {
  double station;
  Point2 at;
  double azimuth, offset;
  Point2 beside;
  bool unique;
};
struct Spiral {
  int piece;
  double theta, a, x, y, p, k, longTangent, shortTangent;
  Point2 spi;
  std::string aText;
};
struct Path {
  Point2 start;
  double azimuth;
  std::vector<Piece> pieces;
  std::vector<Point2> nodes;
  std::vector<double> nodeAzimuths;
  std::vector<Stop> stops;
  std::vector<Spiral> spirals;
};

std::vector<Path> Paths() {
  std::vector<Path> all;
#define PATH(e, n, az) all.push_back({{e / 1000.0, n / 1000.0}, az * kTenth, {}, {}, {}, {}, {}});
#define PIECE(kind, length, r0, r1, right) all.back().pieces.push_back({kind, length / 1000.0, r0 / 1000.0, r1 / 1000.0, right});
#define NODE(x, y, az) all.back().nodes.push_back({NUM(x), NUM(y)}), all.back().nodeAzimuths.push_back(NUM(az));
#define AT(s, x, y, az, off, ox, oy, unique) \
  all.back().stops.push_back({s / 1000.0, {NUM(x), NUM(y)}, NUM(az), off / 1000.0, {NUM(ox), NUM(oy)}, unique});
#define SPIRALDATA(i, theta, a, x, y, p, k, lt, st, sx, sy) \
  all.back().spirals.push_back({i, NUM(theta), NUM(a), NUM(x), NUM(y), NUM(p), NUM(k), NUM(lt), NUM(st), {NUM(sx), NUM(sy)}, #a});
#include "HandMathCurves.inc"
#undef PATH
#undef PIECE
#undef NODE
#undef AT
#undef SPIRALDATA
  return all;
}

Entity ToEntity(const Piece& p, Point2 start, double azimuth) {
  Entity e;
  e.kind = p.kind == 0 ? EntityKind::Line : p.kind == 1 ? EntityKind::Arc : EntityKind::Spiral;
  e.start = start;
  e.startAzimuth = azimuth;
  e.length = p.length;
  e.radius = p.r1;
  e.startRadius = p.kind == 2 ? p.r0 : 0.0;
  e.right = p.right;
  return e;
}

/// Entered the way a user does: the first piece placed, every other one continuing from the last.
Alignment Build(const Path& p) {
  Alignment a;
  a.name = "KEY";
  REQUIRE(a.AppendRaw(ToEntity(p.pieces.front(), p.start, p.azimuth)));
  for (size_t i = 1; i < p.pieces.size(); ++i) {
    const Piece& q = p.pieces[i];
    REQUIRE((q.kind == 0 ? a.AppendTangent(q.length)
                         : q.kind == 1 ? a.AppendCurve(q.r1, q.length, q.right) : a.AppendSpiral(q.length, q.r0, q.r1, q.right)));
  }
  return a;
}

std::string Name(size_t path, double station) { return "path " + std::to_string(path) + " at " + std::to_string(station); }

const AngleDisplaySettings kDms{AngleDisplayType::DegMinSec, 1, true, 0.0};

}  // namespace

TEST_CASE("Alignment points, directions, stations and offsets match hand math", "[handmath][curves][issue1908]") {
  Tally ends(1e-8), points(1e-8), directions(1e-9), beside(1e-8), stations(1e-7), offsets(1e-8);
  const std::vector<Path> paths = Paths();
  for (size_t i = 0; i < paths.size(); ++i) {
    const Path& p = paths[i];
    const Alignment a = Build(p);
    for (size_t k = 0; k < p.nodes.size(); ++k) {
      const int e = static_cast<int>(k);
      ends.At(a.PointAtEntityDistance(e, p.pieces[k].length), p.nodes[k], Name(i, a.EntityEndStation(e)));
      directions.Direction(a.GetBearingAtStation(a.EntityEndStation(e)), p.nodeAzimuths[k], Name(i, a.EntityEndStation(e)));
    }
    for (const Stop& s : p.stops) {
      const std::string where = Name(i, s.station);
      points.At(a.GetPointAtStation(s.station), s.at, where);
      directions.Direction(a.GetBearingAtStation(s.station), s.azimuth, where);
      beside.At(a.GetPointFromStationOffset(s.station, s.offset), s.beside, where);
      if (!s.unique) continue;
      const StationOffset so = a.GetStationOffset(s.beside.x, s.beside.y);
      stations(so.internalStation, s.station, where + " station");
      offsets(so.offset, s.offset, where + " offset");
    }
  }
  REPORT(ends, 480);
  REPORT(points, 1400);
  REPORT(directions, 900);
  REPORT(beside, 1400);
  REPORT(stations, 700);
  REPORT(offsets, 700);
}

TEST_CASE("Moving, turning, mirroring, scaling, reversing and cutting keep hand math", "[handmath][curves][issue1908]") {
  Tally moved(2e-8), offset(2e-8);
  int offsetPaths = 0;
  const std::vector<Path> paths = Paths();
  for (size_t i = 0; i < paths.size(); ++i) {
    const Path& p = paths[i];
    const Alignment a = Build(p);
    Alignment shifted = a, turned = a, mirrored = a, mirrored45 = a, scaled = a, reversed = a, cut;
    shifted.Translate(1000.0, -500.0);
    turned.Rotate(5000.0, 5000.0, kPi / 2.0);  // clockwise
    REQUIRE(mirrored.Mirror(5000.0, 0.0, 5000.0, 1.0));
    REQUIRE(mirrored45.Mirror(0.0, 0.0, 1.0, 1.0));
    REQUIRE(scaled.Scale(5000.0, 5000.0, 2.0));
    REQUIRE(reversed.Reverse());
    const double from = a.Length() * 0.25, to = a.Length() * 0.75;
    REQUIRE(a.ExtractRange(from, to, &cut));
    Alignment beside;
    const bool hasOffset = std::none_of(p.pieces.begin(), p.pieces.end(), [](const Piece& q) { return q.kind == 2; });
    offsetPaths += hasOffset;
    for (const Stop& s : p.stops) {
      const std::string where = Name(i, s.station);
      const double x = s.at.x, y = s.at.y;
      moved.At(shifted.GetPointAtStation(s.station), {x + 1000.0, y - 500.0}, where + " moved");
      moved.At(turned.GetPointAtStation(s.station), {y, 10000.0 - x}, where + " turned");
      moved.At(mirrored.GetPointAtStation(s.station), {10000.0 - x, y}, where + " mirrored");
      moved.At(mirrored45.GetPointAtStation(s.station), {y, x}, where + " mirrored on a diagonal");
      moved.At(scaled.GetPointAtStation(2.0 * s.station), {2.0 * x - 5000.0, 2.0 * y - 5000.0}, where + " scaled");
      moved.At(reversed.GetPointAtStation(a.Length() - s.station), s.at, where + " reversed");
      if (s.station >= from && s.station <= to) moved.At(cut.GetPointAtStation(s.station), s.at, where + " cut");
      if (hasOffset && s.offset != 0.0 && MakeOffset(a, s.offset, &beside, nullptr) && s.unique)
        offset(beside.GetStationOffset(s.beside.x, s.beside.y).offset, 0.0, where + " offset alignment");
    }
  }
  REPORT(moved, 8000);
  REPORT(offset, 20);
  CHECK(offsetPaths >= 5);
}

TEST_CASE("Spiral values match the handbook", "[handmath][curves][issue1908]") {
  Tally values(1e-8), text(0.0);
  int ties = 0;
  const std::vector<Path> paths = Paths();
  for (size_t i = 0; i < paths.size(); ++i) {
    Alignment a = Build(paths[i]);
    a.segmentLabels = true;
    AlignmentTableText table;
    REQUIRE(BuildAlignmentTableText(a, AlignmentTableKind::Spiral, 4, kDms, &table, nullptr));
    const std::vector<std::string> tags = SegmentTags(a);
    const SheetGrid::Grid csv = BuildAlignmentReportCsv(a, {});
    for (const Spiral& s : paths[i].spirals) {
      SpiralData d;
      REQUIRE(SpiralDataFor(s.piece, a, &d));
      const std::string where = "path " + std::to_string(i) + " spiral " + std::to_string(s.piece + 1) + " ";
      values(d.deflection * 180.0 / kPi, s.theta, where + "theta");
      values(d.parameterA, s.a, where + "A");
      values(d.totalX, s.x, where + "X");
      values(d.totalY, s.y, where + "Y");
      values(d.p, s.p, where + "P");
      values(d.k, s.k, where + "K");
      values(d.longTangent, s.longTangent, where + "LT");
      values(d.shortTangent, s.shortTangent, where + "ST");
      values(std::hypot(d.spi.x - s.spi.x, d.spi.y - s.spi.y), 0.0, where + "SPI");
      values(std::get<double>(csv[static_cast<size_t>(s.piece) + 1][9]), s.theta, where + "theta in the CSV");
      const std::string& tag = tags[static_cast<size_t>(s.piece)];
      for (size_t c = 9; c + 8 < table.cells.size(); c += 9) {
        if (table.cells[c] != tag) continue;
        // An answer within 1e-8 of a rounding tie may print either way (one spiral in the key).
        const bool tie = std::fabs(std::remainder(s.a * 1e4 - 0.5, 1.0)) < 1.1e-4;
        ties += tie;
        if (!tie) text.Text(table.cells[c + 4], handmath::Rounded(s.aText, 4), where + "A in the table");
        text.Text(table.cells[c + 7], handmath::Dms(std::llround(s.theta * 36000.0), 1), where + "deflection in the table");
      }
    }
  }
  REPORT(values, 800);
  REPORT(text, 160);
  CHECK(ties <= 1);
}

TEST_CASE("Curve values match the handbook however the curve is defined", "[handmath][curves][issue1908]") {
  Tally values(1e-7), far(1e-9), radii(1e-9), text(0.0);
  int row = 0;
  auto curve = [&](long long e, long long n, long long az, long long radius, long long delta, bool right, const std::string& arc,
                   const std::string& t, const std::string& c, const std::string& ext, const std::string& m,
                   const std::string& da, const std::string& dc, Point2 pi, Point2 mid, Point2 pt, Point2 centre) {
    const std::string where = "curve " + std::to_string(++row) + " ";
    const double turn = delta * kTenth, r = radius / 1000.0;
    const auto num = [](const std::string& s) { return std::strtod(s.c_str(), nullptr); };
    Alignment a;
    a.name = "KEY";
    REQUIRE(a.AppendRaw(ToEntity({1, r * turn, r, r, right}, {e / 1000.0, n / 1000.0}, az * kTenth)));
    a.segmentLabels = true;
    CurveData d;
    REQUIRE(a.CurveDataFor(0, &d));
    values(d.arcLength, num(arc), where + "L");
    values(d.chord, num(c), where + "C");
    values(d.midOrdinate, num(m), where + "M");
    values(d.degreeOfCurveArc, num(da), where + "degree by arc");
    values(d.degreeOfCurveChord, num(dc), where + "degree by chord");
    values.At(a.EndPoint(), pt, where + "PT");
    values.At(d.pt, pt, where + "PT in the data");
    values.At(d.center, centre, where + "centre");
    values.At(a.GetPointAtStation(a.Length() / 2.0), mid, where + "middle");
    const bool bent = delta >= 6480000;
    CHECK(d.hasPI == !bent);
    if (!bent) {  // near a half turn the tangents run for miles, so hold those to a part in a billion
      const double scale = std::max(100.0, num(t));
      far(d.tangentLength / scale, num(t) / scale, where + "T");
      far(d.external / scale, num(ext) / scale, where + "E");
      far(std::hypot(d.pi.x - pi.x, d.pi.y - pi.y) / scale, 0.0, where + "PI");
    }
    const auto from = [&](EditParam p, const std::string& value) {
      double got = 0.0;
      CHECK(RadiusForCurveParameter(p, num(value), turn, &got));
      radii(got / r, 1.0, where + "radius from definition " + std::to_string(static_cast<int>(p)));
    };
    from(EditParam::CurveDegree, da);
    from(EditParam::CurveChord, c);
    from(EditParam::CurveMiddleOrdinate, m);
    if (!bent) {
      from(EditParam::CurveTangent, t);
      from(EditParam::CurveExternal, ext);
    }
    AlignmentTableText table;
    REQUIRE(BuildAlignmentTableText(a, AlignmentTableKind::Curve, 4, kDms, &table, nullptr));
    REQUIRE(table.cells.size() == 18);
    text.Text(table.cells[12], handmath::Rounded(handmath::Typed(radius) + "0000000", 4), where + "radius in the table");
    text.Text(table.cells[13], handmath::Dms(delta, 1), where + "delta in the table");
    text.Text(table.cells[14], handmath::Rounded(arc, 4), where + "length in the table");
    if (!bent && num(t) < 1e6) text.Text(table.cells[15], handmath::Rounded(t, 4), where + "tangent in the table");
    text.Text(table.cells[16], handmath::Rounded(c, 4), where + "chord in the table");
    std::vector<std::string> lines;
    AlignmentReportFormat format;
    format.linearPrecision = 4;
    format.angles = kDms;
    BuildAlignmentReportLines(a, format, &lines);
    const std::string want = "Delta: " + handmath::Dms(delta, 1);
    text.Text(std::count(lines.begin(), lines.end(), want) == 1 ? want : "(another delta)", want, where + "delta in the report");
    text.Text(CurveLabelLines(d, 4, kDms)[1], "\xCE\x94 = " + handmath::Dms(delta, 1), where + "delta in the label");
  };
#define CURVE(e, n, az, r, delta, right, arc, t, c, ext, m, da, dc, pix, piy, mx, my, ptx, pty, cx, cy)           \
  curve(e, n, az, r, delta, right, #arc, #t, #c, #ext, #m, #da, #dc, {NUM(pix), NUM(piy)}, {NUM(mx), NUM(my)}, \
        {NUM(ptx), NUM(pty)}, {NUM(cx), NUM(cy)});
#include "HandMathCurves.inc"
#undef CURVE
  REPORT(values, 1000);
  REPORT(far, 200);
  REPORT(radii, 350);
  REPORT(text, 500);
}

TEST_CASE("Curves and spirals laid out at a corner match hand math", "[handmath][curves][issue1908]") {
  Tally joints(2e-8), lengths(2e-8), through(1e-7);
  int row = 0;
  auto corner = [&](Point2 start, Point2 pi, Point2 end, double radius, double in, double outLength, bool right, double back,
                    double ahead, double total, const Point2 (&pts)[4]) {
    const std::string where = "corner " + std::to_string(++row) + " ";
    CurveSettings s;
    s.radius = radius;
    s.spiralInLength = in;
    s.spiralOutLength = outLength;
    Alignment a;
    std::vector<std::string> warnings;
    REQUIRE(BuildFromPis({start, pi, end}, s, &a, nullptr, &warnings));
    CHECK(warnings.empty());
    const int group = 1 + (in > 0.0) + (outLength > 0.0);
    REQUIRE(a.Entities().size() == static_cast<size_t>(group) + 2);
    for (int k = 0; k <= group; ++k) joints.At(a.Entities()[static_cast<size_t>(k) + 1].start, pts[k], where + "joint " + std::to_string(k));
    joints.At(a.EndPoint(), end, where + "end");
    lengths(a.Entities().front().length, std::hypot(pi.x - start.x, pi.y - start.y) - back, where + "back tangent");
    lengths(a.Entities().back().length, std::hypot(pi.x - end.x, pi.y - end.y) - ahead, where + "ahead tangent");
    lengths(a.Length(), total, where + "whole length");
    CHECK(a.Entities()[1].right == right);
    if (group != 1) return;
    // The same curve, found by asking for a curve through its own middle point.
    CurveData d;
    REQUIRE(a.CurveDataFor(1, &d));
    const Point2 middle = a.GetPointAtStation(a.EntityStartStation(1) + d.arcLength / 2.0);
    s.radius = radius * 0.6;
    Alignment b;
    REQUIRE(BuildFromPis({start, pi, end}, s, &b, nullptr));
    REQUIRE(b.EditCurveThroughPoint(1, middle));
    through(b.Entities()[1].radius, radius, where + "radius through a point");
  };
#define CORNER(e, n, pix, piy, ex, ey, r, in, outLength, right, back, ahead, total, ax, ay, bx, by, cx, cy, dx, dy)      \
  corner({e / 1000.0, n / 1000.0}, {NUM(pix), NUM(piy)}, {NUM(ex), NUM(ey)}, r / 1000.0, in / 1000.0, outLength / 1000.0, \
         right, NUM(back), NUM(ahead), NUM(total),                                                                       \
         {{NUM(ax), NUM(ay)}, {NUM(bx), NUM(by)}, {NUM(cx), NUM(cy)}, {NUM(dx), NUM(dy)}});
#include "HandMathCurves.inc"
#undef CORNER
  REPORT(joints, 300);
  REPORT(lengths, 120);
  REPORT(through, 10);
}

TEST_CASE("Where alignments cross matches hand math", "[handmath][curves][issue1908]") {
  Tally points(1e-7), stations(1e-7), angles(1e-7);
  const std::vector<Path> paths = Paths();
  int row = 0;
  auto crossing = [&](int first, double station, Point2 at, const Piece& piece, Point2 start, double azimuth, double along, double angle) {
    const std::string where = "crossing " + std::to_string(++row) + " ";
    const Alignment a = Build(paths[static_cast<size_t>(first)]);
    Alignment b;
    REQUIRE(b.AppendRaw(ToEntity(piece, start, azimuth * kPi / 180.0)));
    for (const bool swapped : {false, true}) {
      const std::vector<Intersection> all = swapped ? IntersectAlignments(b, a) : IntersectAlignments(a, b);
      const Intersection* best = nullptr;
      const auto gap = [&](const Intersection& q) { return std::hypot(q.point.x - at.x, q.point.y - at.y); };
      for (const Intersection& q : all)
        if (best == nullptr || gap(q) < gap(*best)) best = &q;
      points(best == nullptr ? HUGE_VAL : gap(*best), 0.0, where + "point");
      if (best == nullptr) continue;
      stations(swapped ? best->stationB : best->stationA, station, where + "station");
      stations(swapped ? best->stationA : best->stationB, along, where + "station on the other");
      angles(best->angle * 180.0 / kPi, angle, where + "angle");
    }
  };
#define CROSSING(a, s, x, y, kind, length, r0, r1, right, sx, sy, az, along, angle)                                     \
  crossing(a, s / 1000.0, {NUM(x), NUM(y)}, {kind, length / 1000.0, r0 / 1000.0, r1 / 1000.0, right}, {NUM(sx), NUM(sy)}, \
           NUM(az), along / 1000.0, NUM(angle));
#include "HandMathCurves.inc"
#undef CROSSING
  REPORT(points, 120);
  REPORT(stations, 240);
  REPORT(angles, 120);
}

TEST_CASE("Stations print and read back as typed", "[handmath][curves][issue1908]") {
  Tally text(0.0), back(1e-9);
  auto station = [&](long long mils, int digits, int places, const char* want) {
    StationFormat f;
    f.digitsRight = digits;
    f.decimals = places;
    const double typed = std::strtod(handmath::Typed(mils).c_str(), nullptr);
    text.Text(FormatStation(typed, f), want, handmath::Typed(mils));
    if (places < 3) return;
    double read = 0.0;
    CHECK(ParseStation(want, &read, f));
    back(read, typed, want);
  };
#define STATION(mils, digits, places, text) station(mils, digits, places, text);
#include "HandMathCurves.inc"
#undef STATION
  REPORT(text, 580);
  REPORT(back, 190);
}

TEST_CASE("Vertical curve elevations and grades match hand math", "[handmath][curves][issue1908]") {
  Tally levels(1e-9), grades(1e-12);
  VerticalProfile p;
#define PROFILE(count) p = {};
#define PVI(s, z, length) p.points.push_back({s / 1000.0, z / 1000.0, length / 1000.0});
#define LEVEL(s, z, g)                                                         \
  {                                                                            \
    const ProfileSample q = ProfileAtStation(p, s / 1000.0);                   \
    CHECK(q.hasValue);                                                         \
    levels(q.elevation, NUM(z), "elevation at " + std::to_string(s / 1000.0)); \
    grades(q.grade, NUM(g), "grade at " + std::to_string(s / 1000.0));         \
  }
#include "HandMathCurves.inc"
#undef PROFILE
#undef PVI
#undef LEVEL
  REPORT(levels, 360);
  REPORT(grades, 360);
}

TEST_CASE("Mirroring keeps a spiral's flat end on its tangent", "[handmath][curves][issue1908]") {
  Alignment a = Build(Paths().front());  // tangent, spiral, curve, spiral, tangent
  REQUIRE(a.Mirror(0.0, 0.0, 0.0, 1.0));
  const std::vector<ContinuityIssue> joints = a.CheckContinuity({1e-8, 1e-9, 1e-12});
  REQUIRE(joints.size() == 4);
  for (const ContinuityIssue& c : joints) CHECK((c.c0 && c.c1 && c.c2));
}

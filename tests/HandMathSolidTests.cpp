// Solid volumes, areas, centroids and moments against the answer key AutoCAD agrees with (issue #1908).
#include <catch2/catch_test_macros.hpp>

#include "CadCommandsInternal.hpp"
#include "HandMath.hpp"

#include <GoSurvey/Geometry/brep.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace {

struct Corner { long long e, n, bulge; };
/// Something drawn: a polyline's corners as easting, northing, height and bulge, or a circle's centre and radius.
struct Shape {
  bool round, closed;
  std::vector<std::array<double, 4>> points;
};
struct Solid {
  double volume, area;
  std::array<double, 3> centroid;
  std::array<double, 6> own, world;  // moments about the centroid, and about 0,0,0
};
struct Case {
  double originE, originN;
  std::vector<Shape> drawn;
  std::vector<std::string> typed;
  std::vector<Solid> solids;
};

std::vector<Case> Cases(bool swept) {
  std::vector<Case> all;
  std::vector<std::vector<std::array<double, 6>>> moments;
#define CASE(e, n) all.push_back({static_cast<double>(e), static_cast<double>(n), {}, {}, {}}); moments.emplace_back();
#define CORNER(e, n, b) \
  if (all.back().drawn.empty()) all.back().drawn.push_back({false, true, {}}); \
  all.back().drawn[0].points.push_back({e / 1000.0, n / 1000.0, 0.0, b / 1e6});
#define SHAPE(closed) all.back().drawn.push_back({false, closed != 0, {}});
#define POINT(e, n, z, b) all.back().drawn.back().points.push_back({e / 1000.0, n / 1000.0, z / 1000.0, static_cast<double>(b)});
#define ROUND(e, n, z, r) all.back().drawn.push_back({true, true, {{e / 1000.0, n / 1000.0, z / 1000.0, r / 1000.0}}});
#define TYPE(text) all.back().typed.push_back(text);
#define SOLID(v, a, x, y, z) all.back().solids.push_back({v, a, {x, y, z}, {}, {}});
#define MOMENTS(xx, yy, zz, xy, xz, yz) moments.back().push_back({xx, yy, zz, xy, xz, yz});
  if (swept) {
#include "HandMathSweeps.inc"
  } else {
#include "HandMathSolids.inc"
  }
#undef MOMENTS
#undef SOLID
#undef TYPE
#undef ROUND
#undef POINT
#undef SHAPE
#undef CORNER
#undef CASE
  for (size_t i = 0; i < all.size(); ++i)
    for (size_t k = 0; k < all[i].solids.size(); ++k) all[i].solids[k].own = moments[i][2 * k], all[i].solids[k].world = moments[i][2 * k + 1];
  return all;
}

struct Tally {
  std::string name;
  int checked = 0, wrong = 0;
  double worst = 0.0;
  std::string first;
  explicit Tally(std::string n) : name(std::move(n)) {}
  void Near(double got, double want, double tolerance, const std::string& what) {
    ++checked;
    const double off = std::fabs(got - want);
    worst = std::max(worst, std::isnan(off) ? HUGE_VAL : off / tolerance);
    if (off <= tolerance) return;
    char buf[140];
    std::snprintf(buf, sizeof(buf), ": got %.12g, by hand %.12g", got, want);
    if (wrong++ < 40) first += "\n  " + what + buf;
  }
  void Finish(int atLeast) const {
    INFO(name << ": " << wrong << " of " << checked << " wrong, worst " << worst << " tolerances" << first);
    CHECK(wrong == 0);
    CHECK(checked >= atLeast);
  }
};

struct Run {
  AppCommandState st;
  std::vector<std::string> log;
  std::vector<SelectedEntity> entities;  // what was drawn, in order

  explicit Run(const Case& c) {
    st.documents.resize(2);
    st.activeDrawingIdx = 1;
    DrawingContent& d = st.drawing;
    d.worldDocumentOriginX = c.originE;
    d.worldDocumentOriginY = c.originN;
    if (!c.drawn.empty()) d.userPolylineOffsets = {0};
    using Type = SelectedEntity::Type;
    for (const Shape& s : c.drawn) {
      EntityAttributes attrs;
      attrs.id = 100 + entities.size();
      if (s.round) {
        const auto& p = s.points[0];
        entities.push_back({Type::Circle, static_cast<int>(d.circleCount())});
        d.userCirclesCxCyZR.insert(d.userCirclesCxCyZR.end(), {p[0] - c.originE, p[1] - c.originN, p[2], p[3]});
        d.userCircleNormals.insert(d.userCircleNormals.end(), {0.0, 0.0, 1.0});
        d.userCircleAttrs.push_back(attrs);
        continue;
      }
      entities.push_back({Type::Polyline, static_cast<int>(d.userPolylineClosed.size())});
      for (const auto& p : s.points) {
        d.userPolylineVerts.insert(d.userPolylineVerts.end(), {p[0] - c.originE, p[1] - c.originN, p[2]});
        d.userPolylineVertsBulge.push_back(p[3]);
        d.userPolylineVertsNormal.insert(d.userPolylineVertsNormal.end(), {0.0, 0.0, 1.0});
      }
      d.userPolylineOffsets.push_back(static_cast<int>(d.vertexCount()));
      d.userPolylineClosed.push_back(s.closed ? 1 : 0);
      d.userPolylineAttrs.push_back(attrs);
    }
  }
  void Cmd(const std::string& text) {
    using Type = SelectedEntity::Type;
    if (text.rfind("*PICK", 0) == 0) {
      st.selection.clear();
      for (const char c : text.substr(5))
        if (c != ' ') st.selection.push_back(entities[static_cast<size_t>(c - '0')]);
    } else if (text.rfind("*TOUCH", 0) == 0) {
      double e = 0.0, n = 0.0;
      REQUIRE(std::sscanf(text.c_str() + 6, "%lf %lf", &e, &n) == 2);
      CadPolysolidConvertObjectAt(st, e / 1000.0 - st.drawing.worldDocumentOriginX, n / 1000.0 - st.drawing.worldDocumentOriginY, log);
    } else if (text == "*OUTLINE") {
      st.selection = {{Type::Polyline, 0}};
    } else if (text == "*ALL") {
      st.selection.clear();
      for (size_t i = 0; i < st.drawing.cadSolids.size(); ++i) st.selection.push_back({Type::Solid, static_cast<int>(i)});
    } else if (text[0] == '*') {
      st.selection = {{Type::Solid, text[1] - '0'}};
    } else {
      char buf[256];
      std::snprintf(buf, sizeof(buf), "%s", text.c_str());
      ProcessCommandLineSubmit(buf, sizeof(buf), st, log);
    }
  }
};

/// The numbers after \p label in the log from line \p from on, for the \p nth solid.
std::vector<double> Printed(const std::vector<std::string>& log, size_t from, const std::string& label, size_t nth, size_t count) {
  std::vector<double> out;
  for (size_t i = from; i < log.size(); ++i) {
    const size_t at = log[i].find(label);
    if (at == std::string::npos || nth-- > 0) continue;
    for (const char* p = log[i].c_str() + at + label.size(); *p && out.size() < count;) {
      char* end = nullptr;
      const double v = std::strtod(p, &end);
      if (end == p) {
        ++p;
      } else {
        out.push_back(v);
        p = end;
      }
    }
    break;
  }
  out.resize(count, NAN);
  return out;
}

/// Each case's solid, against the key and in what MASSPROP and SOLIDLIST print.
void Compare(bool swept, Tally& tally) {
  int number = -1;
  for (const Case& c : Cases(swept)) {
    ++number;
    Run r(c);
    std::string name = "case " + std::to_string(number);
    for (const std::string& line : c.typed) {
      r.Cmd(line);
      name += " | " + line;
    }
    const auto& made = r.st.drawing.cadSolids;
    tally.Near(static_cast<double>(made.size()), static_cast<double>(c.solids.size()), 0.1, name + ": solids" + (r.log.empty() ? "" : " (" + r.log.back() + ")"));
    if (made.size() != c.solids.size()) continue;
    // The key and the drawing may list two halves in either order.
    std::vector<size_t> order(made.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    if (order.size() == 2 && std::fabs(brep::ComputeMassProperties(*made[0]).volume - c.solids[0].volume) > 1e-6 * c.solids[0].volume) std::swap(order[0], order[1]);
    const size_t before = r.log.size();
    r.Cmd("MASSPROP");
    const size_t between = r.log.size();
    r.Cmd("SOLIDLIST");
    for (size_t k = 0; k < order.size(); ++k) {
      const Solid& want = c.solids[k];
      const size_t i = order[k];
      const brep::MassProperties mp = brep::ComputeMassProperties(*made[i]);
      const bool far = c.originE != 0.0;
      const double place = far ? 2e-8 : 1e-9, size = std::cbrt(want.volume);
      const double share = 1e-11 + place / size;  // a corner off by `place` moves a volume by about this much of itself
      CHECK(mp.valid);
      CHECK(mp.centroidValid);
      CHECK(mp.inertiaValid);
      tally.Near(mp.volume, want.volume, want.volume * share, name + ": volume");
      tally.Near(mp.surfaceArea, want.area, want.area * share, name + ": area");
      const double at[3] = {mp.centroid.x + c.originE, mp.centroid.y + c.originN, mp.centroid.z};
      const double own[6] = {mp.Ixx, mp.Iyy, mp.Izz, mp.Ixy, mp.Ixz, mp.Iyz};
      const double most = std::max({want.own[0], want.own[1], want.own[2]});
      for (int a = 0; a < 3; ++a) tally.Near(at[a], want.centroid[a], 2 * place, name + ": centroid " + "XYZ"[a]);
      for (int a = 0; a < 6; ++a) tally.Near(own[a], want.own[a], most * 4 * share, name + ": moment " + std::to_string(a));
      // The principal moments: right sum, right sum of squares, and each axis turns the tensor into its own moment.
      const double main[3] = {mp.principalI1, mp.principalI2, mp.principalI3};
      const ray3d::Vec3 axes[3] = {mp.principalAxis1, mp.principalAxis2, mp.principalAxis3};
      const auto& w = want.own;
      for (int a = 0; a < 3; ++a) {
        const ray3d::Vec3 u = axes[a];
        const double turned = w[0] * u.x * u.x + w[1] * u.y * u.y + w[2] * u.z * u.z + 2 * (w[3] * u.x * u.y + w[4] * u.x * u.z + w[5] * u.y * u.z);
        tally.Near(main[a], turned, most * 1e-9 + most * 4 * share, name + ": principal moment");
        tally.Near(std::hypot(u.x, u.y, u.z), 1.0, 1e-12, name + ": principal axis length");
      }
      tally.Near(main[0] + main[1] + main[2], w[0] + w[1] + w[2], most * 12 * share, name + ": principal sum");
      tally.Near(main[0] * main[0] + main[1] * main[1] + main[2] * main[2],
                 w[0] * w[0] + w[1] * w[1] + w[2] * w[2] + 2 * (w[3] * w[3] + w[4] * w[4] + w[5] * w[5]), most * most * 40 * share, name + ": principal squares");

      // What the two commands print: world coordinates, six and four places.
      const auto figures = Printed(r.log, before, "       volume", i, 1), skin = Printed(r.log, before, "  area", i, 1);
      const auto middle = Printed(r.log, before, "centroid (", i, 3);
      tally.Near(figures[0], want.volume, 6e-7 + want.volume * share, name + ": MASSPROP volume");
      tally.Near(skin[0], want.area, 6e-7 + want.area * share, name + ": MASSPROP area");
      for (int a = 0; a < 3; ++a) tally.Near(middle[a], want.centroid[a], 6e-7, name + ": MASSPROP centroid " + "XYZ"[a]);
      const char* names[6] = {"Ixx", "Iyy", "Izz", "Ixy", "Ixz", "Iyz"};
      const double wide = std::max({want.world[0], want.world[1], want.world[2]});
      for (int a = 0; a < 6; ++a) {
        const std::string prefix = "about world origin: ";
        std::string label = names[a];
        size_t from = before;
        for (size_t seen = 0; from < between; ++from)
          if (r.log[from].find(prefix) != std::string::npos && seen++ == i) break;
        tally.Near(Printed(r.log, from, label, 0, 1)[0], want.world[a], 6e-7 + wide * share, name + ": MASSPROP about 0,0,0 " + label);
      }
      const auto listed = Printed(r.log, between, "       centroid (", i, 3), listedVolume = Printed(r.log, between, "— volume", i, 1);
      tally.Near(listedVolume[0], want.volume, 6e-5 + want.volume * share, name + ": SOLIDLIST volume");
      for (int a = 0; a < 3; ++a) tally.Near(listed[a], want.centroid[a], 6e-5, name + ": SOLIDLIST centroid " + "XYZ"[a]);
    }
  }
}

}  // namespace

TEST_CASE("MASSPROP and SOLIDLIST report the hand-math solid", "[handmath][solids][issue1908]") {
  Tally tally("solids");
  Compare(false, tally);
  tally.Finish(6000);
}

TEST_CASE("SWEEP, LOFT and POLYSOLID make the hand-math solid", "[handmath][solids][sweeps][issue1908]") {
  Tally tally("sweeps");
  Compare(true, tally);
  tally.Finish(4400);
}

TEST_CASE("Outlines with arcs make the solid they enclose, or are refused by name", "[handmath][solids][issue1908]") {
  constexpr double kPi = 3.14159265358979323846;
  const auto made = [](std::vector<Corner> outline, const std::vector<std::string>& typed, double down = 1.0) {
    Case c{0.0, 0.0, {{false, true, {}}}, {}, {}};
    for (const Corner& p : outline) c.drawn[0].points.push_back({p.e / 1000.0, p.n / 1000.0, 0.0, p.bulge / 1e6});
    Run r(c);
    for (size_t i = 2; i < r.st.drawing.userPolylineVertsNormal.size(); i += 3) r.st.drawing.userPolylineVertsNormal[i] = down;
    for (const std::string& line : typed) r.Cmd(line);
    return r;
  };
  const auto volume = [](const Run& r) { return r.st.drawing.cadSolids.empty() ? 0.0 : brep::ComputeMassProperties(*r.st.drawing.cadSolids[0]).volume; };
  const std::vector<std::string> up10 = {"*OUTLINE", "EXTRUDE 10"};

  // Two half circles of radius 5, corners in one line.
  CHECK(std::fabs(volume(made({{0, 0, 1000000}, {10000, 0, 1000000}}, up10)) - 250 * kPi) < 1e-9);
  // A slot: tangent half circles on a 20 x 10 rectangle, drawn each way round, then facing down, where a bulge turns the other way.
  const std::vector<Corner> slot = {{0, 0, 0}, {20000, 0, 1000000}, {20000, 10000, 0}, {0, 10000, 1000000}};
  const std::vector<Corner> back = {{0, 10000, 0}, {20000, 10000, -1000000}, {20000, 0, 0}, {0, 0, -1000000}};
  CHECK(std::fabs(volume(made(slot, up10)) - (2000 + 250 * kPi)) < 1e-9);
  CHECK(std::fabs(volume(made(back, up10)) - (2000 + 250 * kPi)) < 1e-9);
  CHECK(std::fabs(volume(made(slot, up10, -1.0)) - (2000 - 250 * kPi)) < 1e-9);
  // Both ends bitten in by half circles that do not touch (they would at 10 wide).
  CHECK(std::fabs(volume(made(back, up10, -1.0)) - (2000 - 250 * kPi)) < 1e-9);

  // An arc dipping through the far side encloses nothing sensible.
  const Run crossed = made({{0, 0, -1000000}, {20000, 0, 0}, {20000, 5000, 0}, {0, 5000, 0}}, up10);
  CHECK(crossed.st.drawing.cadSolids.empty());
  CHECK(std::any_of(crossed.log.begin(), crossed.log.end(), [](const std::string& l) { return l.find("crosses itself") != std::string::npos; }));

  // REVOLVE has no arcs yet: it says so and does not revolve the chords.
  const Run turned = made(slot, {"*OUTLINE", "REVOLVE", "-50,0", "-50,10", "360"});
  CHECK(turned.st.drawing.cadSolids.empty());
  CHECK(std::any_of(turned.log.begin(), turned.log.end(), [](const std::string& l) { return l.find("straight-edged profiles only") != std::string::npos; }));
}

TEST_CASE("A round pipe keeps its volume along a path of bends too slight to see", "[handmath][solids][sweeps][issue1908]") {
  constexpr double kPi = 3.14159265358979323846;
  // Straights of 10, and straights alternating with arcs of 10, each joint bending by the same 0.07 degrees.
  // The circle rides centred on the path, so its volume is its area times the length (Pappus).
  for (const bool arcs : {false, true}) {
    Case c{0.0, 0.0, {{true, true, {{500.0, 0.0, 0.0, 2.0}}}, {false, false, {}}}, {"*PICK 0 1", "SWEEP"}, {}};
    double e = 0.0, n = 0.0, facing = 0.0, length = 0.0;
    for (int i = 0; i < 80; ++i, facing += 0.07 * kPi / 180.0) {
      const double turn = arcs && i % 2 == 1 ? 0.05 : 0.0, chord = turn > 0.0 ? 2 * (10 / turn) * std::sin(turn / 2) : 10.0;
      c.drawn[1].points.push_back({e, n, 0.0, std::tan(turn / 4)});
      e += chord * std::cos(facing + turn / 2);
      n += chord * std::sin(facing + turn / 2);
      facing += turn;
      length += 10.0;
    }
    c.drawn[1].points.push_back({e, n, 0.0, 0.0});
    Run r(c);
    for (const std::string& line : c.typed) r.Cmd(line);
    REQUIRE(r.st.drawing.cadSolids.size() == 1);
    const brep::MassProperties mp = brep::ComputeMassProperties(*r.st.drawing.cadSolids[0]);
    INFO((arcs ? "straights and arcs" : "straights") << ": " << mp.volume << " by hand " << 4 * kPi * length);
    CHECK(std::fabs(mp.volume / (4 * kPi * length) - 1.0) < 1e-6);
  }
}

TEST_CASE("POLYSOLID follows arcs the way they are drawn, whichever way the polyline faces", "[handmath][solids][sweeps][issue1908]") {
  constexpr double kPi = 3.14159265358979323846;
  // A half circle of radius 10 from 0,0 to 20,0. Its bulge is +1 facing up and -1 facing down; both dip to -10.
  for (const double up : {1.0, -1.0}) {
    Run r(Case{0.0, 0.0, {{false, false, {{0.0, 0.0, 0.0, up}, {20.0, 0.0, 0.0, 0.0}}}}, {}, {}});
    for (size_t i = 2; i < r.st.drawing.userPolylineVertsNormal.size(); i += 3) r.st.drawing.userPolylineVertsNormal[i] = up;
    for (const char* line : {"POLYSOLID", "H 5", "W 2", "J C", "O", "*TOUCH 0 0"}) r.Cmd(line);
    REQUIRE(r.st.drawing.cadSolids.size() == 1);
    const brep::MassProperties mp = brep::ComputeMassProperties(*r.st.drawing.cadSolids[0]);
    CHECK(std::fabs(mp.volume - 100 * kPi) < 1e-9);
    // The centroid of a half ring: 4/3 (R^3 - r^3) / (pi (R^2 - r^2)) from the centre.
    CHECK(std::fabs(mp.centroid.y + 4.0 / 3.0 * (1331 - 729) / (kPi * (121 - 81))) < 1e-9);
  }
  // A closed square that repeats its first corner: 20 a side, 2 wide, 5 high.
  Run r(Case{0.0, 0.0, {{false, true, {{0, 0, 0, 0}, {20, 0, 0, 0}, {20, 20, 0, 0}, {0, 20, 0, 0}, {0, 0, 0, 0}}}}, {}, {}});
  for (const char* line : {"POLYSOLID", "H 5", "W 2", "J C", "O", "*TOUCH 0 0"}) r.Cmd(line);
  REQUIRE(r.st.drawing.cadSolids.size() == 1);
  CHECK(std::fabs(brep::ComputeMassProperties(*r.st.drawing.cadSolids[0]).volume - 800.0) < 1e-9);
  // A ring of two half circles, radius 10, 2 wide, 5 high.
  Run ring(Case{0.0, 0.0, {{false, true, {{0, 0, 0, 1}, {20, 0, 0, 1}}}}, {}, {}});
  for (const char* line : {"POLYSOLID", "H 5", "W 2", "J C", "O", "*TOUCH 0 0"}) ring.Cmd(line);
  REQUIRE(ring.st.drawing.cadSolids.size() == 1);
  CHECK(std::fabs(brep::ComputeMassProperties(*ring.st.drawing.cadSolids[0]).volume - 200 * kPi) < 1e-9);
}

TEST_CASE("SWEEP along a line or an arc is the solid its polyline makes", "[handmath][solids][sweeps][issue1908]") {
  constexpr double kPi = 3.14159265358979323846;
  using Type = SelectedEntity::Type;
  // A circle of radius 1: along a line of length 13 (3, 4, 12), and round a quarter of radius 10.
  Run r(Case{0.0, 0.0, {{true, true, {{50.0, 0.0, 0.0, 1.0}}}}, {}, {}});
  r.st.drawing.userLinesFlat = {0.0, 0.0, 0.0, 3.0, 4.0, 12.0};
  r.st.drawing.userLineAttrs.resize(1);
  CadArc arc{};
  arc.r = 10.0;
  arc.sweepRad = kPi / 2;
  arc.nz = 1.0;
  r.st.drawing.userArcs = {arc};
  r.st.drawing.userArcAttrs.resize(1);
  for (const SelectedEntity& path : {SelectedEntity{Type::LineSeg, 0}, SelectedEntity{Type::Arc, 0}}) {
    r.st.selection = {{Type::Circle, 0}, path};
    r.Cmd("SWEEP");
  }
  REQUIRE(r.st.drawing.cadSolids.size() == 2);
  const brep::MassProperties line = brep::ComputeMassProperties(*r.st.drawing.cadSolids[0]), bend = brep::ComputeMassProperties(*r.st.drawing.cadSolids[1]);
  CHECK(std::fabs(line.volume - 13 * kPi) < 1e-9);
  CHECK(std::fabs(line.centroid.z - 6.0) < 1e-9);
  CHECK(std::fabs(bend.volume - 5 * kPi * kPi) < 1e-9);
  // The middle of a bent bar: (R^2 + r^2 / 4) / R times sin of the angle over the angle.
  CHECK(std::fabs(bend.centroid.x - (100.25 / 10) / (kPi / 2)) < 1e-9);
}

TEST_CASE("SWEEP says a twisted solid holds less than a true twist", "[handmath][solids][sweeps][issue1908]") {
  for (const bool twisted : {false, true}) {
    Run r(Case{0.0, 0.0, {{false, true, {{0, 0, 0, 0}, {4, 0, 0, 0}, {4, 2, 0, 0}, {0, 2, 0, 0}}}, {false, false, {{0, 0, 0, 0}, {0, 0, 10, 0}}}}, {}, {}});
    r.Cmd("*PICK");
    r.Cmd("SWEEP");
    if (twisted) r.Cmd("T 90");
    r.Cmd("*PICK 0 1");
    r.Cmd("");
    REQUIRE(r.st.drawing.cadSolids.size() == 1);
    CHECK(std::any_of(r.log.begin(), r.log.end(), [](const std::string& l) { return l.find("This is not a true twist") != std::string::npos; }) == twisted);
  }
}

TEST_CASE("SWEEP refuses a path whose solid would overlap or twist, and says why", "[handmath][solids][sweeps][issue1908]") {
  constexpr double kPi = 3.14159265358979323846;
  using Points = std::vector<std::array<double, 4>>;
  // A 2 x 2 square facing +X, or lying flat.
  const Points standing = {{0, -1, -1, 0}, {0, 1, -1, 0}, {0, 1, 1, 0}, {0, -1, 1, 0}}, lying = {{40, 0, 0, 0}, {42, 0, 0, 0}, {42, 2, 0, 0}, {40, 2, 0, 0}};
  const auto sweep = [](const Points& ring, bool closed, const Points& path, bool turning) {
    Run r(Case{0.0, 0.0, {{false, true, ring}, {false, closed, path}}, {}, {}});
    r.Cmd("*PICK");
    r.Cmd("SWEEP");
    if (!turning) r.Cmd("A N");
    r.Cmd("*PICK 0 1");
    r.Cmd("");
    return r;
  };
  const auto volume = [](const Run& r) { return r.st.drawing.cadSolids.size() == 1 ? brep::ComputeMassProperties(*r.st.drawing.cadSolids[0]).volume : NAN; };
  const auto says = [](const Run& r, const char* what) {
    return r.st.drawing.cadSolids.empty() && std::any_of(r.log.begin(), r.log.end(), [&](const std::string& l) { return l.find(what) != std::string::npos; });
  };
  // Arcs of radius 10 setting off along +X: a quarter gains 10, a third of a turn comes back to 8.66.
  const auto arc = [&](double turn) { return Points{{0, 0, 0, std::tan(turn / 4)}, {10 * std::sin(turn), 10 - 10 * std::cos(turn), 0, 0}}; };
  CHECK(std::fabs(volume(sweep(standing, false, arc(kPi / 2), false)) - 40.0) < 1e-9);
  CHECK(says(sweep(standing, false, arc(2 * kPi / 3), false), "come back through"));
  CHECK(says(sweep(standing, false, {{0, 0, 0, 0}, {10, 3, 0, 0}, {5, 9, 0, 0}}, false), "come back through"));
  // The path may set off from either side of the square.
  CHECK(std::fabs(volume(sweep(standing, false, {{0, 0, 0, 0}, {-10, 3, 0, 0}}, false)) - 40.0) < 1e-9);
  // Half a circle sets off and arrives along the square: only its middle tells which way it went.
  for (const double side : {1.0, -1.0}) {
    CHECK(std::fabs(volume(sweep(standing, false, {{0, 0, 0, side}, {20, 0, 0, 0}}, false)) - 80.0) < 1e-9);
    CHECK(std::fabs(volume(sweep(standing, false, {{0, 0, 0, side}, {-20, 0, 0, 0}}, false)) - 80.0) < 1e-9);
    CHECK(says(sweep(standing, false, {{0, 0, 0, 0}, {10, 0, 0, side}, {-10, 0, 0, 0}}, false), "come back through"));
    CHECK(says(sweep(standing, false, {{0, 0, 0, side}, {-20, 0, 0, 0}, {5, 0, 0, 0}}, false), "come back through"));
  }
  // So may a slot's, whose ends are arcs: 6 x 2 and two half circles, carried down 10.
  CHECK(std::fabs(volume(sweep({{-3, -1, 0, 0}, {3, -1, 0, 1}, {3, 1, 0, 0}, {-3, 1, 0, 1}}, false, {{0, 0, 0, 0}, {2, 1, -10, 0}}, false)) - (120 + 10 * kPi)) < 1e-9);

  // A level ring of straights closes; one that climbs brings the square back turned.
  const Points level = {{0, 0, 0, 0}, {40, 0, 0, 0}, {40, 30, 0, 0}, {0, 30, 0, 0}}, climbing = {{0, 0, 0, 0}, {40, 0, 0, 0}, {40, 30, 20, 0}, {0, 30, 5, 0}};
  CHECK(std::fabs(volume(sweep(lying, true, level, true)) - 560.0) < 1e-9);
  CHECK(says(sweep(lying, true, climbing, true), "comes back to its start turned"));

  // Slight bends between arcs add up too: a few are within reach, eighty are not.
  Points arcs;
  double e = 0.0, n = 0.0, facing = 0.0;
  for (int i = 0; i <= 80; ++i, facing += 0.07 * kPi / 180.0 + 0.05) {
    arcs.push_back({e, n, 0.0, std::tan(0.05 / 4)});
    e += 400 * std::sin(0.025) * std::cos(facing + 0.025);
    n += 400 * std::sin(0.025) * std::sin(facing + 0.025);
  }
  CHECK(says(sweep(lying, false, arcs, true), "sharp corner touching an arc"));

  // A ring of two half circles, and a D from either corner, are closed paths: Pappus for the ring.
  CHECK(std::fabs(volume(sweep(lying, true, {{0, 0, 0, 1}, {20, 0, 0, 1}}, true)) - 80 * kPi) < 1e-9);
  for (const Points& d : {Points{{0, 0, 0, 0}, {20, 0, 0, 1}}, Points{{20, 0, 0, 1}, {0, 0, 0, 0}}}) {
    CHECK(says(sweep(lying, true, d, true), "sharp corner touching an arc"));  // it is a ring, with two sharp corners
    Run r(Case{0.0, 0.0, {{false, true, d}}, {}, {}});
    for (const char* line : {"POLYSOLID", "H 5", "W 2", "J C", "O", "*TOUCH 0 0"}) r.Cmd(line);
    // A D of radius 10: 1 further out all round, less 1 further in; the outer arc and the lines meet at sqrt(11^2 - 1).
    const auto half = [](double radius, double off) { const double x = std::sqrt(radius * radius - off * off); return radius * radius * (3.14159265358979323846 / 2 + std::asin(off / radius)) + x * off; };
    CHECK(std::fabs(volume(r) - 5 * (half(11, 1) - half(9, -1))) < 1e-9);
  }
}

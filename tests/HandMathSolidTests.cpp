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
struct Solid {
  double volume, area;
  std::array<double, 3> centroid;
  std::array<double, 6> own, world;  // moments about the centroid, and about 0,0,0
};
struct Case {
  double originE, originN;
  std::vector<Corner> outline;
  std::vector<std::string> typed;
  std::vector<Solid> solids;
};

std::vector<Case> Cases() {
  std::vector<Case> all;
  std::vector<std::vector<std::array<double, 6>>> moments;
#define CASE(e, n) all.push_back({static_cast<double>(e), static_cast<double>(n), {}, {}, {}}); moments.emplace_back();
#define CORNER(e, n, b) all.back().outline.push_back({e, n, b});
#define TYPE(text) all.back().typed.push_back(text);
#define SOLID(v, a, x, y, z) all.back().solids.push_back({v, a, {x, y, z}, {}, {}});
#define MOMENTS(xx, yy, zz, xy, xz, yz) moments.back().push_back({xx, yy, zz, xy, xz, yz});
#include "HandMathSolids.inc"
#undef MOMENTS
#undef SOLID
#undef TYPE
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
    if (wrong++ < 6) first += "\n  " + what + buf;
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

  explicit Run(const Case& c) {
    st.documents.resize(2);
    st.activeDrawingIdx = 1;
    DrawingContent& d = st.drawing;
    d.worldDocumentOriginX = c.originE;
    d.worldDocumentOriginY = c.originN;
    if (c.outline.empty()) return;
    d.userPolylineOffsets = {0};
    for (const Corner& p : c.outline) {
      d.userPolylineVerts.insert(d.userPolylineVerts.end(), {p.e / 1000.0 - c.originE, p.n / 1000.0 - c.originN, 0.0});
      d.userPolylineVertsBulge.push_back(p.bulge / 1e6);
      d.userPolylineVertsNormal.insert(d.userPolylineVertsNormal.end(), {0.0, 0.0, 1.0});
    }
    d.userPolylineOffsets.push_back(static_cast<int>(c.outline.size()));
    d.userPolylineClosed.push_back(1);
    EntityAttributes attrs;
    attrs.id = 100;
    d.userPolylineAttrs.push_back(attrs);
  }
  void Cmd(const std::string& text) {
    using Type = SelectedEntity::Type;
    if (text == "*OUTLINE") {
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

}  // namespace

TEST_CASE("MASSPROP and SOLIDLIST report the hand-math solid", "[handmath][solids][issue1908]") {
  Tally tally("solids");
  int number = -1;
  for (const Case& c : Cases()) {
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
  tally.Finish(6000);
}

TEST_CASE("Outlines with arcs make the solid they enclose, or are refused by name", "[handmath][solids][issue1908]") {
  constexpr double kPi = 3.14159265358979323846;
  const auto made = [](std::vector<Corner> outline, const std::vector<std::string>& typed, double down = 1.0) {
    Case c{0.0, 0.0, std::move(outline), {}, {}};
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

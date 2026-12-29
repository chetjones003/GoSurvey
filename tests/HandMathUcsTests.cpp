// Issue #1908: what is typed in a turned or tilted UCS must land where hand math puts it, and read back as it was typed.
// The answers come from HandMathUcs.py (60-digit decimals), which also compares them with AutoCAD 2025's.
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "CadCommands.hpp"
#include "HandMath.hpp"
#include "HandMathJob.hpp"

namespace {

using handmath::After;
using handmath::Tally;
using handmath::Typed;
using ray3d::Vec3;

struct Case {
  bool level;
  std::vector<std::vector<std::string>> steps;  ///< What is typed at each UCS prompt.
  long long a[3] = {}, by[3] = {}, flat[2] = {}, other[3] = {};
  std::vector<Vec3> at;
};

std::string Point(std::initializer_list<long long> v) {
  std::string s;
  for (const long long c : v) s += (s.empty() ? "" : ",") + Typed(c);
  return s;
}

const std::vector<Case>& TheKey() {
  static const std::vector<Case> key = [] {
    std::vector<Case> k;
#define CASE(level) k.push_back({level, {}, {}, {}, {}, {}, {}});
#define ORIGIN(x, y, z) k.back().steps.push_back({Point({x, y, z}), ""});
#define THREE(a, b, c, d, e, f, g, h, i) k.back().steps.push_back({Point({a, b, c}), Point({d, e, f}), Point({g, h, i})});
#define ZAXIS(a, b, c, d, e, f) k.back().steps.push_back({"ZA", Point({a, b, c}), Point({d, e, f})});
#define TURN(axis, degrees) k.back().steps.push_back({#axis, #degrees});
#define TYPE(...)                                                                     \
  {                                                                                   \
    const long long v[] = {__VA_ARGS__};                                              \
    Case& q = k.back();                                                               \
    for (int n = 0; n < 3; ++n) q.a[n] = v[n], q.by[n] = v[3 + n], q.other[n] = v[8 + n]; \
    q.flat[0] = v[6], q.flat[1] = v[7];                                               \
  }
#define AT(x, y, z) k.back().at.push_back({x, y, z});
#include "HandMathUcs.inc"
#undef CASE
#undef ORIGIN
#undef THREE
#undef ZAXIS
#undef TURN
#undef TYPE
#undef AT
    return k;
  }();
  return key;
}

struct Desk {
  AppCommandState st;
  std::vector<std::string> log;
  explicit Desk(const Case& c, bool rebased) {
    st.displayLinearPrecision = 8;
    if (rebased) {
      st.drawing.worldDocumentOriginX = std::round(c.at[0].x / 1000.0) * 1000.0;
      st.drawing.worldDocumentOriginY = std::round(c.at[0].y / 1000.0) * 1000.0;
    }
    for (const auto& step : c.steps) {
      Say("UCS");
      for (const std::string& line : step) Say(line);
    }
  }
  std::string Say(const std::string& text) {
    char buf[256];
    std::snprintf(buf, sizeof(buf), "%s", text.c_str());
    log.clear();
    ProcessCommandLineSubmit(buf, sizeof(buf), st, log);
    std::string all;
    for (const std::string& l : log) all += l + "\n";
    return all;
  }
  void Stop() { CancelActiveCommand(st, log); }
};

double Off(const Vec3& a, const Vec3& b) { return std::max({std::fabs(a.x - b.x), std::fabs(a.y - b.y), std::fabs(a.z - b.z)}); }

} // namespace

TEST_CASE("Points typed in any UCS land where hand math puts them", "[handmath][ucs][issue1908]") {
  Tally place("typed points"), read("ID and DIST, shown to 8 places"), moved("MOVE and COPY");
  for (size_t k = 0; k < TheKey().size(); ++k) {
    const Case& c = TheKey()[k];
    const bool far = std::fabs(c.at[0].x) > 1e6;
    for (const bool rebased : {false, true}) {
      Desk desk(c, rebased);
      const std::string what = "case " + std::to_string(k) + (rebased ? ", moved origin" : "");
      DrawingContent& d = desk.st.drawing;
      const Vec3 origin{d.worldDocumentOriginX, d.worldDocumentOriginY, 0.0};
      const double tolerance = far ? 4e-8 : 1e-10;  // a double near 13,400,000 steps by 1.9e-9, and a tilted UCS adds up several
      desk.Say("LINE");
      desk.Say(Point({c.a[0], c.a[1], c.a[2]}));
      desk.Say("@" + Point({c.by[0], c.by[1], c.by[2]}));
      desk.Say("@" + Point({c.flat[0], c.flat[1]}));
      desk.Stop();
      desk.Say("LINE");
      desk.Say(Point({c.other[0], c.other[1]}));
      desk.Say(Point({c.a[0], c.a[1], c.a[2]}));
      desk.Stop();
      REQUIRE(d.lineCount() == 3);
      const auto check = [&](size_t line, bool start, const Vec3& want, const char* which) {
        const CadLineRecord l = d.line(line);
        const Vec3 got = ray3d::Add(start ? Vec3{l.x0, l.y0, l.z0} : Vec3{l.x1, l.y1, l.z1}, origin);
        place.Near(Off(got, want), 0.0, tolerance, what + which);
      };
      check(0, true, c.at[0], ", x,y,z");
      check(0, false, c.at[1], ", @x,y,z");
      check(1, true, c.at[1], ", @x,y,z");
      check(1, false, c.at[2], ", @x,y");
      check(2, true, c.at[3], ", x,y");
      check(2, false, c.at[0], ", x,y,z again");

      desk.Say("MKLINE " + Point({c.other[0], c.other[1], c.a[0], c.a[1]}));  // the one-line commands read points the same way
      REQUIRE(d.lineCount() == 4);
      check(3, true, c.at[3], ", typed in one line");

      desk.Say("ID");
      const std::string id = desk.Say(Point({c.a[0], c.a[1], c.a[2]}));
      const char* names[] = {"X = ", "Y = ", "Z = "};
      for (int i = 0; i < 3; ++i) read.Near(After(id, names[i]), static_cast<double>(c.a[i]) / 1000.0, tolerance * 2, what + ", ID " + names[i]);
      desk.Say("DIST");
      desk.Say(Point({c.a[0], c.a[1], c.a[2]}));
      const std::string dist = desk.Say(Point({c.other[0], c.other[1], c.other[2]}));
      const char* gaps[] = {"dX = ", "dY = ", "dZ = "};
      double sum = 0.0;
      Vec3 way{};
      for (int i = 0; i < 3; ++i) {
        const double want = static_cast<double>(c.other[i] - c.a[i]) / 1000.0;
        (i == 0 ? way.x : i == 1 ? way.y : way.z) = want;
        sum += want * want;
        read.Near(After(dist, gaps[i]), want, tolerance * 2, what + ", DIST " + gaps[i]);
      }
      read.Near(After(dist, "slope dist = "), std::sqrt(sum), 5e-9 + tolerance * 2, what + ", DIST slope");
      read.Near(After(dist, "horiz "), std::hypot(way.x, way.y), 5e-9 + tolerance * 2, what + ", DIST horizontal");

      // MOVE and COPY from the one typed point to the other: every object goes that far along the UCS's own axes.
      const ucs::Ucs& u = desk.st.activeUcs;
      const Vec3 want = ray3d::Add(ray3d::Add(ray3d::Scale(u.xAxis, way.x), ray3d::Scale(u.yAxis, way.y)), ray3d::Scale(u.zAxis, way.z));
      for (const char* command : {"COPY", "MOVE"}) {
        const CadLineRecord before = d.line(0);
        desk.st.selection = {{SelectedEntity::Type::LineSeg, 0}};
        desk.Say(command);
        desk.Say(Point({c.a[0], c.a[1], c.a[2]}));
        desk.Say(Point({c.other[0], c.other[1], c.other[2]}));
        desk.Stop();
        const CadLineRecord after = d.line(command[0] == 'C' ? d.lineCount() - 1 : 0);
        moved.Near(Off({after.x0 - before.x0, after.y0 - before.y0, after.z0 - before.z0}, want), 0.0, tolerance * 2, what + ", " + command);
        moved.Near(Off({after.x1 - before.x1, after.y1 - before.y1, after.z1 - before.z1}, want), 0.0, tolerance * 2, what + ", " + command);
      }
    }
  }
  place.Finish(500);
  read.Finish(700);
  moved.Finish(300);
}

TEST_CASE("A point typed from the one before it stays at that one's elevation", "[handmath][ucs][issue1908]") {
  // AutoCAD 2025: LINE 1,2,10 then @5,3 ends at 6,5,10, whatever ELEVATION is. The same goes for a distance on a bearing.
  for (const char* elevation : {"0", "7"}) {
    AppCommandState st;
    std::vector<std::string> log;
    const auto say = [&](const std::string& text) {
      char buf[256];
      std::snprintf(buf, sizeof(buf), "%s", text.c_str());
      ProcessCommandLineSubmit(buf, sizeof(buf), st, log);
    };
    say("ELEV");
    say(elevation);
    for (const char* line : {"LINE", "1,2,10", "@5,3", "@3,4,2", "A 90", "100"}) say(line);
    CancelActiveCommand(st, log);
    REQUIRE(st.drawing.lineCount() == 3);
    const CadLineRecord a = st.drawing.line(0), b = st.drawing.line(1), c = st.drawing.line(2);
    CHECK(Off({a.x1, a.y1, a.z1}, {6, 5, 10}) < 1e-12);
    CHECK(Off({b.x1, b.y1, b.z1}, {9, 9, 12}) < 1e-12);
    CHECK(Off({c.x1, c.y1, c.z1}, {109, 9, 12}) < 1e-12);
    for (const char* line : {"POLYLINE", "1,2,10", "@5,3", "A 180", "50", "END"}) say(line);
    REQUIRE(st.drawing.vertexCount() == 3);
    const CadPolyVertex end = st.drawing.vertex(2);
    CHECK(Off({end.x, end.y, end.z}, {6, -45, 10}) < 1e-12);
    say("LINE");  // a first point with no height still goes on the current elevation
    say("20,20");
    say("@1,1");
    CHECK(std::fabs(st.drawing.line(3).z1 - std::atof(elevation)) < 1e-12);
  }
}

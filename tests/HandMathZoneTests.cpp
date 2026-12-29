// Issue #1908: state plane, UTM and ground-to-grid coordinates, and drawings converted between zones or units, must
// give the hand-math answer. The key comes from HandMathZones.py (60-digit decimals); HandMathZones.ps1 confirms it.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "CadCommands.hpp"
#include "ConvertDrawing.hpp"
#include "ProjectWarnings.hpp"
#include "SurveyPointActions.hpp"
#include <GoSurvey/Geometry/spline.hpp>
#include <GoSurvey/Survey/CoordinateSystems.hpp>
#include <GoSurvey/Survey/DrawingConversion.hpp>

namespace {

constexpr double kUsFoot = 1200.0 / 3937.0;

struct Place {
  long long lat, lon;  // hundred-thousandths of a second
  double e, n, k;
};
struct Zone {
  std::string code;
  double unit;
  std::vector<Place> places;
};
struct Shot {
  double x, y, e, n;
};
struct Ground {
  std::string code;
  int way;
  double le, ln, ge, gn, k, height, a, b, rx, ry, re, rn;
  std::vector<Shot> shots;
};
struct Mark {
  double e1, n1, e2, n2;
};

struct Key {
  std::vector<Zone> zones;
  std::vector<Ground> grounds;
  std::vector<std::vector<Mark>> neighbours;
  Key() {
#define NUM(x) std::strtod(#x, nullptr)
#define ZONE(code, unit) zones.push_back({code, NUM(unit), {}});
#define PLACE(lat, lon, e, n, k) zones.back().places.push_back({lat, lon, NUM(e), NUM(n), NUM(k)});
#define GROUND(code, way, le, ln, ge, gn, k, h, a, b, rx, ry, re, rn)                                                   \
  grounds.push_back({code, way, le / 1000.0, ln / 1000.0, ge / 1000.0, gn / 1000.0, k / 1e12, h / 1000.0, a / 36000.0,  \
                     b / 36000.0, rx / 1000.0, ry / 1000.0, re / 1000.0, rn / 1000.0, {}});
#define SHOT(x, y, e, n) grounds.back().shots.push_back({x / 1000.0, y / 1000.0, NUM(e), NUM(n)});
#define NEIGHBOURS() neighbours.push_back({});
#define MARK(e1, n1, e2, n2) neighbours.back().push_back({NUM(e1), NUM(n1), NUM(e2), NUM(n2)});
#include "HandMathZones.inc"
  }
};

const Key& TheKey() {
  static const Key key;
  return key;
}

struct Tally {
  const char* what;
  double allowed;
  int checked = 0, wrong = 0;
  double worst = 0.0;
  void Note(double error) {
    ++checked;
    if (!(std::abs(error) <= allowed)) ++wrong;
    worst = std::max(worst, std::isfinite(error) ? std::abs(error) : 1e300);
  }
  ~Tally() {
    INFO(what << ": wrong " << wrong << " of " << checked << ", worst " << worst);
    CHECK(checked > 0);
    CHECK(wrong == 0);
  }
};

void LoadShippedDictionary() {
  if (!geo::DictionariesLoaded())
    REQUIRE(geo::LoadDictionaries(GOSURVEY_CSMAP_DICTIONARY_DIR));
}

void Type(AppCommandState& st, const std::string& text, std::vector<std::string>& log) {
  char line[256];
  std::snprintf(line, sizeof(line), "%s", text.c_str());
  ProcessCommandLineSubmit(line, sizeof(line), st, log);
}

/// Hundred-thousandths of a second as typed: 32 17 45.70882N.
std::string TypedDms(long long units, char pos, char neg) {
  const long long u = std::llabs(units), s = u % 6000000;
  char buf[48];
  std::snprintf(buf, sizeof(buf), "%lld %lld %lld.%05lld%c", u / 360000000, u / 6000000 % 60, s / 100000, s % 100000,
                units < 0 ? neg : pos);
  return buf;
}

/// A drawing in \p zone's own unit.
AppCommandState DrawingIn(const std::string& zone, double unit) {
  AppCommandState st;
  st.drawing.drawingSettings.zoneCode = zone;
  st.drawing.drawingInsUnits = unit == 1.0 ? 6 : 2;
  st.drawing.drawingSettings.footDefinition =
      unit == 0.3048 ? DrawingSettings::FootDefinition::International : DrawingSettings::FootDefinition::UsSurvey;
  return st;
}

double WorldX(const AppCommandState& st, double x) { return x + st.drawing.worldDocumentOriginX; }
double WorldY(const AppCommandState& st, double y) { return y + st.drawing.worldDocumentOriginY; }

}  // namespace

TEST_CASE("State plane and UTM coordinates match hand math (#1908)", "[handmath][zones][issue1908]") {
  LoadShippedDictionary();
  Tally grid{"latitude and longitude to grid", 1e-5}, back{"grid to latitude and longitude, seconds", 1e-6},
      factor{"grid scale factor", 1e-9}, marker{"typed GEOMARKLATLONG", 1e-5};
  for (const Zone& z : TheKey().zones)
    for (const Place& p : z.places) {
      INFO(z.code);
      const double lat = p.lat / 360000000.0, lon = p.lon / 360000000.0;
      const geo::GeoResult g = geo::LatLongToGrid(z.code, lon, lat);
      REQUIRE(g.ok);
      grid.Note(std::hypot(g.x - p.e, g.y - p.n));
      const geo::GeoResult ll = geo::GridToLatLong(z.code, p.e, p.n);
      REQUIRE(ll.ok);
      back.Note((ll.y - lat) * 3600.0);
      back.Note((ll.x - lon) * 3600.0);
      const geo::GeoResult k = geo::GridScaleFactor(z.code, p.e, p.n);
      REQUIRE(k.ok);
      factor.Note(k.x - p.k);

      AppCommandState st = DrawingIn(z.code, z.unit);
      std::vector<std::string> log;
      Type(st, "GEOMARKLATLONG", log);
      Type(st, TypedDms(p.lat, 'N', 'S'), log);
      Type(st, TypedDms(p.lon, 'E', 'W'), log);
      REQUIRE(st.drawing.cadPositionMarkers.size() == 1);
      const CadPositionMarker& m = st.drawing.cadPositionMarkers[0];
      marker.Note(std::hypot(WorldX(st, m.x) - p.e, WorldY(st, m.y) - p.n));
    }
}

TEST_CASE("Ground coordinates reach the grid where hand math puts them (#1908)", "[handmath][zones][issue1908]") {
  LoadShippedDictionary();
  using Tx = DrawingSettings::Transform;
  Tally out{"ground to grid", 1e-7}, back{"grid to ground", 1e-7};
  for (const Ground& g : TheKey().grounds) {
    const auto zone = std::find_if(TheKey().zones.begin(), TheKey().zones.end(), [&](const Zone& z) { return z.code == g.code; });
    AppCommandState st = DrawingIn(g.code, zone->unit);
    Tx& t = st.drawing.drawingSettings.transform;
    t.apply = t.applySeaLevel = true;
    t.elevation = g.height;
    t.computation = Tx::Computation::UserDefined;
    t.userScaleFactor = g.k;
    t.refLocalX = g.le, t.refLocalY = g.ln, t.refGridE = g.ge, t.refGridN = g.gn;
    t.rotation = g.way == 0 ? Tx::Rotation::Azimuth : g.way == 1 ? Tx::Rotation::ToNorth : Tx::Rotation::RotationPoint;
    t.localAzimuthDeg = g.a, t.gridAzimuthDeg = g.b, t.toNorthDeg = g.a;
    t.rotLocalX = g.rx, t.rotLocalY = g.ry, t.rotGridE = g.re, t.rotGridN = g.rn;
    REQUIRE(ValidateDrawingTransform(st.drawing.drawingSettings).empty());
    for (const Shot& s : g.shots) {
      const geo::GeoResult e = DrawingWorldToGrid(st.drawing.drawingSettings, st.drawing.drawingInsUnits, s.x, s.y);
      REQUIRE(e.ok);
      out.Note(std::hypot(e.x - s.e, e.y - s.n));
      const geo::GeoResult l = GridToDrawingWorld(st.drawing.drawingSettings, st.drawing.drawingInsUnits, s.e, s.n);
      REQUIRE(l.ok);
      back.Note(std::hypot(l.x - s.x, l.y - s.y));
    }
  }
}

namespace {

/// One of each plain object, at \p at (world). Returns nothing the caller needs: SpotsOf reads them back.
AppCommandState OneOfEach(const std::vector<std::pair<double, double>>& at) {
  AppCommandState st;
  st.drawing.worldDocumentOriginX = std::floor(at[0].first);
  st.drawing.worldDocumentOriginY = std::floor(at[0].second);
  const double ox = st.drawing.worldDocumentOriginX, oy = st.drawing.worldDocumentOriginY;
  std::vector<spline::Vec3> controls;
  for (size_t i = 0; i < at.size(); ++i) {
    const double x = at[i].first - ox, y = at[i].second - oy, z = 10.0 * static_cast<double>(i);
    SurveyPoint p;
    p.id = static_cast<int>(i) + 1;
    p.easting = x, p.northing = y, p.elevation = z;
    st.drawing.surveyPoints.push_back(p);
    st.drawing.cadPoints.push_back({x, y, z});
    st.drawing.cadPointAttrs.push_back(EntityAttributes{});
    st.drawing.pushVertex(CadPolyVertex{x, y, z});
    st.drawing.userPolylineVertsBulge.push_back(0.0);
    CadArc a;
    a.cx = x, a.cy = y, a.z = z, a.r = 100.0, a.startRad = 0.0, a.sweepRad = 1.0;
    st.drawing.userArcs.push_back(a);
    st.drawing.userArcAttrs.push_back(EntityAttributes{});
    controls.push_back({x, y, z});
  }
  st.drawing.userPolylineOffsets = {0, static_cast<int>(at.size())};
  st.drawing.userPolylineClosed = {0};
  st.drawing.userPolylineAttrs = {EntityAttributes{}};
  CadSpline s;
  std::string why;
  REQUIRE(spline::MakeControl(controls, false, &s, &why));
  st.drawing.cadSplines.push_back(s);
  st.drawing.cadSplineAttrs.push_back(EntityAttributes{});
  return st;
}

/// Every kind's i'th spot, world.
template <class Content>
std::vector<std::vector<spline::Vec3>> SpotsOf(const Content& c, double ox, double oy, size_t count) {
  std::vector<std::vector<spline::Vec3>> all(count);
  for (size_t i = 0; i < count; ++i) {
    REQUIRE(c.surveyPoints.size() == count);
    const auto v = c.vertex(i);
    all[i] = {{c.surveyPoints[i].easting, c.surveyPoints[i].northing, c.surveyPoints[i].elevation},
              {c.cadPoints[i].x, c.cadPoints[i].y, c.cadPoints[i].z},
              {v.x, v.y, v.z},
              {c.userArcs[i].cx, c.userArcs[i].cy, c.userArcs[i].z},
              c.cadSplines[0].ctrl[i]};
    for (spline::Vec3& p : all[i]) {
      p.x += ox;
      p.y += oy;
    }
  }
  return all;
}

}  // namespace

TEST_CASE("A drawing moved to another zone keeps every object on its mark (#1908)", "[handmath][zones][issue1908]") {
  LoadShippedDictionary();
  Tally drawing{"converted drawing, beyond the reported leftover", 1e-4}, clip{"converted copy, beyond the reported leftover", 1e-4};
  for (const std::vector<Mark>& marks : TheKey().neighbours) {
    std::vector<std::pair<double, double>> at;
    for (const Mark& m : marks) at.push_back({m.e1, m.n1});
    AppCommandState st = OneOfEach(at);
    st.drawing.drawingInsUnits = 2;
    st.drawing.drawingSettings.zoneCode = "TX83-NCF";

    geo::ConversionInput in;
    in.fromZone = "TX83-NCF", in.toZone = "TX83-CF";
    in.fromMetersPerUnit = in.toMetersPerUnit = kUsFoot;
    DrawingWorldExtents(st, &in.minX, &in.maxX, &in.minY, &in.maxY);
    const geo::ConversionPlan plan = geo::PlanConversion(in);
    INFO(plan.error);
    REQUIRE(plan.ok);
    REQUIRE(UnconvertibleKinds(st, true).empty());

    AppCommandState dest;  // the paste, into an empty drawing of the other zone
    dest.drawing.drawingInsUnits = 2;
    dest.drawing.drawingSettings.zoneCode = "TX83-CF";
    dest.drawing.worldDocumentOriginX = 3000000.0;
    dest.drawing.worldDocumentOriginY = 10300000.0;
    TagClipboardOrigin(st);
    dest.clipboard = st.clipboard;
    static_cast<CadDrawingEntityStore&>(dest.clipboard.content) = st.drawing;
    dest.clipboard.content.surveyPoints = st.drawing.surveyPoints;

    std::vector<std::string> log;
    ApplyDrawingConversion(st, plan.transform, log);
    const auto moved = SpotsOf(st.drawing, st.drawing.worldDocumentOriginX, st.drawing.worldDocumentOriginY, marks.size());
    REQUIRE(ConvertClipboardForPaste(dest, log));
    const auto pasted = SpotsOf(dest.clipboard.content, 3000000.0, 10300000.0, marks.size());
    for (size_t i = 0; i < marks.size(); ++i)
      for (size_t kind = 0; kind < moved[i].size(); ++kind) {
        INFO("kind " << kind);
        const double leftover = plan.residualMeters / kUsFoot;
        drawing.Note(std::max(0.0, std::hypot(moved[i][kind].x - marks[i].e2, moved[i][kind].y - marks[i].n2) - leftover));
        clip.Note(std::max(0.0, std::hypot(pasted[i][kind].x - marks[i].e2, pasted[i][kind].y - marks[i].n2) - leftover));
      }
  }
}

TEST_CASE("A drawing moved to another unit is scaled exactly (#1908)", "[handmath][zones][issue1908]") {
  // The definitions: a US survey foot is 1200/3937 m, an international foot 0.3048 m.
  Tally place{"converted unit", 1e-8};
  for (const auto& [from, to] : {std::pair{kUsFoot, 1.0}, std::pair{1.0, kUsFoot}, std::pair{0.3048, kUsFoot}, std::pair{0.0254, 0.001}}) {
    const std::vector<std::pair<double, double>> at = {{2970600.342, 6806111.834}, {2971000.125, 6806900.5}, {2972344.001, 6805000.25},
                                                       {2969000.75, 6807123.456}};
    AppCommandState st = OneOfEach(at);
    geo::ConversionInput in;
    in.fromMetersPerUnit = from, in.toMetersPerUnit = to;
    const geo::ConversionPlan plan = geo::PlanConversion(in);
    REQUIRE(plan.ok);
    std::vector<std::string> log;
    ApplyDrawingConversion(st, plan.transform, log);
    const auto moved = SpotsOf(st.drawing, st.drawing.worldDocumentOriginX, st.drawing.worldDocumentOriginY, at.size());
    for (size_t i = 0; i < at.size(); ++i)
      for (const spline::Vec3& p : moved[i]) {
        place.Note((p.x - at[i].first * from / to) / std::max(1.0, from / to));
        place.Note((p.y - at[i].second * from / to) / std::max(1.0, from / to));
        place.Note(p.z - 10.0 * static_cast<double>(i) * from / to);
      }
    CHECK(std::abs(st.drawing.userArcs[0].r - 100.0 * from / to) < 1e-9);
  }
}

TEST_CASE("A conversion refuses what it would leave behind (#1908)", "[handmath][zones][issue1908]") {
  AppCommandState st;
  CHECK(UnconvertibleKinds(st, true).empty());
  st.drawing.alignments.emplace_back();
  st.drawing.surfaceProfiles.emplace_back();
  st.drawing.drains.emplace_back();
  st.drawing.cadRasterImages.emplace_back();
  CHECK(UnconvertibleKinds(st, false).size() == 4);
  st.drawing.drawingSettings.transform.apply = true;  // ground coordinates are not the zone's grid
  CHECK(UnconvertibleKinds(st, false).size() == 4);
  CHECK(UnconvertibleKinds(st, true).size() == 5);

  AppCommandState source;
  source.drawing.drawingSettings.transform.apply = true;
  TagClipboardOrigin(source);
  CHECK(UnconvertibleKinds(source.clipboard, true).size() == 1);
  CHECK(UnconvertibleKinds(source.clipboard, false).empty());
}

TEST_CASE("Typed latitudes and longitudes read as written (#1908)", "[handmath][zones][issue1908]") {
  double deg = 0.0;
  REQUIRE(ParseGeoAngleDegrees("-0 30 0", true, &deg));  // half a degree south, not north
  CHECK(deg == -0.5);
  REQUIRE(ParseGeoAngleDegrees("0 30 0 W", false, &deg));
  CHECK(deg == -0.5);
  REQUIRE(ParseGeoAngleDegrees("30 15.5 N", true, &deg));
  CHECK(std::abs(deg - 30.2583333333333333) < 1e-14);
  CHECK_FALSE(ParseGeoAngleDegrees("30.5 17 0", true, &deg));
  CHECK_FALSE(ParseGeoAngleDegrees("30 17.5 10", true, &deg));
  CHECK_FALSE(ParseGeoAngleDegrees("-0 30 0 S", true, &deg));
}

TEST_CASE("Placing a point reports the coordinates it has (#1908)", "[handmath][points][issue1908]") {
  AppCommandState st;
  st.drawing.worldDocumentOriginX = 3115000.0;
  st.drawing.worldDocumentOriginY = 10077000.0;
  std::vector<std::string> log;
  REQUIRE(TryPlaceSurveyPoint(st, 243.14, 391.265, 512.5, log, true));
  const std::string text = log.empty() ? "" : log.front();
  INFO(text);
  CHECK(text.find("E 3115243.1400 N 10077391.2650 Z 512.5000") != std::string::npos);
}

TEST_CASE("A transformation pick names a point only when it is on it (#1908)", "[handmath][points][issue1908]") {
  AppCommandState st;
  SurveyPoint p;
  p.id = 7;
  p.easting = 3115243.14;
  p.northing = 10077391.26;
  st.drawing.surveyPoints.push_back(p);
  std::vector<std::string> log;
  using Target = AppCommandState::DrawingSettingsPickState::Target;
  REQUIRE(StartDrawingSettingsPick(st, Target::ReferencePoint, log));
  REQUIRE(SubmitGeoCommandPoint(st, 3115243.14, 10077391.76, log));  // half a foot away
  CHECK(st.drawingSettingsPick.pointNumber == 0);
  REQUIRE(StartDrawingSettingsPick(st, Target::ReferencePoint, log));
  REQUIRE(SubmitGeoCommandPoint(st, 3115243.14, 10077391.26, log));
  CHECK(st.drawingSettingsPick.pointNumber == 7);
}

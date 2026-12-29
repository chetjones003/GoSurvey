// Every shape in the answer keys, saved to each format GoSurvey writes and opened again: still where it was and still the
// hand-math length (issue #1908). HandMathFiles.ps1 has AutoCAD open the same files and measure them; set
// GOSURVEY_HANDMATH_FILES to a folder to keep them for it.
#include <catch2/catch_test_macros.hpp>
#include <pugixml.hpp>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "CadCommands.hpp"
#include "CadPropertyEdit.hpp"
#include "DwgIo.hpp"
#include "DxfIo.hpp"
#include "HandMath.hpp"
#include "HandMathJob.hpp"
#include "HandMathShapes.hpp"
#include "LandXmlIo.hpp"
#include "SurveyCsv.hpp"

namespace {

namespace fs = std::filesystem;

struct Folder {
  fs::path path;
  bool keep = false;
  Folder() {
#pragma warning(suppress : 4996)
    if (const char* given = std::getenv("GOSURVEY_HANDMATH_FILES")) {
      path = given;
      keep = true;
    } else {
      path = fs::temp_directory_path() / ("gosurvey-handmath-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    }
    fs::create_directories(path);
  }
  ~Folder() {
    std::error_code ec;
    if (!keep) fs::remove_all(path, ec);
  }
};

/// Takes GoSurvey's own copy of the drawing off the end of a DWG, leaving what any other program reads.
void LeaveOnlyDwg(const std::string& path) {
  std::string bytes, own;
  {
    std::ifstream in(path, std::ios::binary);
    bytes.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  }
  REQUIRE(TryGoSurveyDwgPayloadFromBytes(bytes, own));
  std::ofstream(path, std::ios::binary | std::ios::trunc) << bytes.substr(0, bytes.find(own));
}

struct Course3d { double x0, y0, z0, x1, y1, z1; };

/// Everything in one drawing: the shapes, a line for each course in the key, and a survey point at each line's end.
void Fill(AppCommandState& st, double originE, double originN) {
  DrawingContent& d = st.drawing;
  d.worldDocumentOriginX = originE;
  d.worldDocumentOriginY = originN;
  handmath::AddShapes(d);
  std::uint64_t id = 90000;
  int number = 0;
  for (const handmath::Course& c : handmath::kCourses) {
    const double z = static_cast<double>(c.dN % 7919) / 1000.0;
    d.pushLine(CadLineRecord{static_cast<double>(c.e) / 1000.0 - originE, static_cast<double>(c.n) / 1000.0 - originN, z,
                             static_cast<double>(c.e + c.dE) / 1000.0 - originE, static_cast<double>(c.n + c.dN) / 1000.0 - originN, -z});
    d.userLineAttrs.push_back(handmath::Attrs(++id));
    SurveyPoint p;
    p.id = ++number;
    p.easting = static_cast<double>(c.e + c.dE) / 1000.0 - originE;
    p.northing = static_cast<double>(c.n + c.dN) / 1000.0 - originN;
    p.elevation = z;
    p.layer = "0";
    d.surveyPoints.push_back(p);
  }
}

/// How far any corner, centre, size or length in \p after has moved from \p before, in world coordinates.
void Compare(const AppCommandState& before, const AppCommandState& after, const std::string& format) {
  INFO(format);
  const DrawingContent &a = before.drawing, &b = after.drawing;
  const double ax = a.worldDocumentOriginX, ay = a.worldDocumentOriginY, bx = b.worldDocumentOriginX, by = b.worldDocumentOriginY;
  handmath::Tally place("positions"), size("sizes"), length("lengths");
  // 13.4 million feet is held to 2e-9; two subtractions of an origin can add as much again.
  const double here = 1e-8;
  const auto at = [&](double x0, double y0, double x1, double y1, const std::string& what) {
    place.Near(x1 + bx, x0 + ax, here, what + " E");
    place.Near(y1 + by, y0 + ay, here, what + " N");
  };
  REQUIRE(b.lineCount() == a.lineCount());
  for (size_t i = 0; i < a.lineCount(); ++i) {
    const CadLineRecord p = a.line(i), q = b.line(i);
    const std::string what = "line " + std::to_string(i);
    at(p.x0, p.y0, q.x0, q.y0, what);
    at(p.x1, p.y1, q.x1, q.y1, what);
    place.Near(q.z0, p.z0, 1e-9, what + " Z");
    place.Near(q.z1, p.z1, 1e-9, what + " Z");
  }
  REQUIRE(b.circleCount() == a.circleCount());
  for (size_t i = 0; i < a.circleCount(); ++i) {
    const CadCircleRecord p = a.circle(i), q = b.circle(i);
    at(p.cx, p.cy, q.cx, q.cy, "circle " + std::to_string(i));
    size.Near(q.r, p.r, 1e-9, "circle " + std::to_string(i));
  }
  REQUIRE(b.userArcs.size() == a.userArcs.size());
  for (size_t i = 0; i < a.userArcs.size(); ++i) {
    const CadArc &p = a.userArcs[i], &q = b.userArcs[i];
    at(p.cx, p.cy, q.cx, q.cy, "arc " + std::to_string(i));
    size.Near(q.r, p.r, 1e-9, "arc radius " + std::to_string(i));
    size.Near(std::fabs(q.sweepRad), std::fabs(p.sweepRad), 1e-12, "arc turn " + std::to_string(i));
  }
  REQUIRE(b.userEllipses.size() == a.userEllipses.size());
  for (size_t i = 0; i < a.userEllipses.size(); ++i) {
    const CadEllipse &p = a.userEllipses[i], &q = b.userEllipses[i];
    at(p.cx, p.cy, q.cx, q.cy, "ellipse " + std::to_string(i));
    size.Near(q.majVx, p.majVx, 1e-9, "ellipse axis " + std::to_string(i));
    size.Near(q.majVy, p.majVy, 1e-9, "ellipse axis " + std::to_string(i));
    size.Near(q.ratio, p.ratio, 1e-12, "ellipse ratio " + std::to_string(i));
  }
  REQUIRE(b.userPolylineOffsets == a.userPolylineOffsets);
  CHECK(b.userPolylineClosed == a.userPolylineClosed);
  for (size_t i = 0; i + 2 < a.userPolylineVerts.size(); i += 3) {
    at(a.userPolylineVerts[i], a.userPolylineVerts[i + 1], b.userPolylineVerts[i], b.userPolylineVerts[i + 1], "corner " + std::to_string(i / 3));
    size.Near(b.userPolylineVertsBulge[i / 3], a.userPolylineVertsBulge[i / 3], 1e-12, "bulge " + std::to_string(i / 3));
  }
  REQUIRE(b.cadSplines.size() == a.cadSplines.size());
  using T = SelectedEntity::Type;
  const auto lengths = [&](T type, size_t count) {
    for (size_t i = 0; i < count; ++i) {
      const SelectedEntity e{type, static_cast<int>(i)};
      const double want = *propedit::PlanLength(a, e);
      length.Near(propedit::PlanLength(b, e).value_or(NAN), want, 1e-7 + 1e-12 * want, "length " + std::to_string(static_cast<int>(type)) + "/" + std::to_string(i));
    }
  };
  lengths(T::Arc, a.userArcs.size());
  lengths(T::Ellipse, a.userEllipses.size());
  lengths(T::Spline, a.cadSplines.size());
  lengths(T::Polyline, a.userPolylineClosed.size());
  place.Finish(4000);
  size.Finish(500);
  length.Finish(300);
}

void ComparePoints(const AppCommandState& before, const AppCommandState& after, const std::string& format, double tolerance) {
  INFO(format);
  handmath::Tally place("survey points");
  REQUIRE(after.drawing.surveyPoints.size() == before.drawing.surveyPoints.size());
  for (const SurveyPoint& p : before.drawing.surveyPoints) {
    const SurveyPoint* found = nullptr;
    for (const SurveyPoint& q : after.drawing.surveyPoints)
      if (q.id == p.id) found = &q;
    REQUIRE(found);
    const std::string what = "point " + std::to_string(p.id);
    place.Near(found->easting + after.drawing.worldDocumentOriginX, p.easting + before.drawing.worldDocumentOriginX, tolerance, what + " E");
    place.Near(found->northing + after.drawing.worldDocumentOriginY, p.northing + before.drawing.worldDocumentOriginY, tolerance, what + " N");
    place.Near(found->elevation, p.elevation, 1e-9, what + " Z");
  }
  place.Finish(600);
}

}  // namespace

TEST_CASE("Drawings opened again from any format are where they were", "[handmath][files][issue1908]") {
  const Folder folder;
  for (const double origin : {0.0, 13400000.0}) {
    AppCommandState st;
    Fill(st, origin, origin == 0.0 ? 0.0 : 7100000.0);
    const std::string tag = origin == 0.0 ? "-0" : "-far";
    std::vector<std::string> log;
    {
      const std::string path = (folder.path / ("shapes" + tag + ".dxf")).string();
      REQUIRE(ExportDxfFile(st, path.c_str(), log));
      AppCommandState back;
      REQUIRE(ImportDxfFile(back, path.c_str(), log));
      Compare(st, back, "DXF" + tag);
    }
    size_t count = 0;
    const DwgExportFormatRow* rows = DwgExportFormatRows(&count);
    int saved = 0;
    for (size_t i = 0; i < count; ++i) {
      if (!rows[i].selectable) continue;
      ++saved;
      const std::string path = (folder.path / ("shapes" + tag + "-" + rows[i].acTag + ".dwg")).string();
      st.dwgExportVersion = rows[i].version;
      REQUIRE(ExportDwgFile(st, path.c_str(), log));
      AppCommandState own, plain;
      REQUIRE(ImportDwgFile(own, path.c_str(), log));
      Compare(st, own, std::string("GoSurvey ") + rows[i].acTag + tag);
      ComparePoints(st, own, std::string("GoSurvey ") + rows[i].acTag + tag, 1e-8);
      // To other programs a survey point is a block with its marker drawn in it, so the shapes go alone.
      AppCommandState shapes;
      shapes.drawing = st.drawing;
      shapes.drawing.surveyPoints.clear();
      shapes.dwgExportVersion = rows[i].version;
      REQUIRE(ExportDwgFile(shapes, path.c_str(), log));
      LeaveOnlyDwg(path);
      // The 2013 file GoSurvey writes opens in neither AutoCAD nor here without its own copy (issue #993, not a matter of math).
      if (rows[i].version == DwgSaveVersion::R2013) continue;
      REQUIRE(ImportDwgFile(plain, path.c_str(), log));
      Compare(st, plain, std::string("DWG ") + rows[i].acTag + tag);
    }
    CHECK(saved >= 5);
    {
      const std::string path = (folder.path / ("points" + tag + ".xml")).string();
      REQUIRE(ExportLandXmlFile(st, path.c_str(), log));
      AppCommandState back;
      REQUIRE(ImportLandXmlFile(back, path.c_str(), log));
      ComparePoints(st, back, "LandXML" + tag, 1e-8);
    }
  }
}

TEST_CASE("Tilted, upside-down and tall ellipses survive a DWG and a DXF", "[handmath][files][issue1908]") {
  const Folder folder;
  AppCommandState st;
  const auto add = [&](double nx, double ny, double nz, double ratio, double start, double sweep) {
    CadEllipse e;
    const double n = std::sqrt(nx * nx + ny * ny + nz * nz);
    e.cx = 1000.0 + 50.0 * static_cast<double>(st.drawing.userEllipses.size());
    e.cy = 2000.0;
    e.z = 12.5;
    e.nx = nx / n, e.ny = ny / n, e.nz = nz / n;
    e.majVx = 12.0, e.majVy = 5.0, e.ratio = ratio;
    e.startRad = start, e.sweepRad = sweep;
    st.drawing.userEllipses.push_back(e);
    st.drawing.userEllAttrs.push_back(handmath::Attrs(st.drawing.userEllipses.size()));
  };
  constexpr double kTurn = 6.28318530717958647692;
  add(0, 0, 1, 0.5, 0.0, kTurn);
  add(0, 0, 1, 0.5, 0.3, -1.9);
  add(0, 0, 1, 2.5, 0.3, 1.9);
  add(0, 0, 1, 2.5, 0.3, -1.9);
  add(3, 2, 6, 0.5, 0.0, kTurn);
  add(3, 2, 6, 0.5, 5.0, 2.5);
  add(3, 2, 6, 0.4, 5.0, -2.5);
  add(0, 0, -1, 0.5, 0.4, 1.1);
  add(1, 0, 0, 1.6, 0.4, 1.1);
  std::vector<std::string> log;
  for (const char* name : {"tilted.dwg", "tilted.dxf"}) {
    INFO(name);
    const std::string path = (folder.path / name).string();
    AppCommandState back;
    if (path.back() == 'g') {
      REQUIRE(ExportDwgFile(st, path.c_str(), log));
      LeaveOnlyDwg(path);
      REQUIRE(ImportDwgFile(back, path.c_str(), log));
    } else {
      REQUIRE(ExportDxfFile(st, path.c_str(), log));
      REQUIRE(ImportDxfFile(back, path.c_str(), log));
    }
    REQUIRE(back.drawing.userEllipses.size() == st.drawing.userEllipses.size());
    for (size_t i = 0; i < st.drawing.userEllipses.size(); ++i) {
      INFO("ellipse " << i);
      const CadEllipse &a = st.drawing.userEllipses[i], &b = back.drawing.userEllipses[i];
      const bool whole = EllipseIsFullTurn(a);
      CHECK(EllipseIsFullTurn(b) == whole);
      CHECK(b.ratio <= 1.0);  // DWG and DXF allow no other, whatever GoSurvey can read back
      CHECK(std::fabs(std::fabs(b.sweepRad) - std::fabs(a.sweepRad)) < 1e-9);
      const auto at = [&](const DrawingContent& d, const CadEllipse& e, double angle) {
        const ray3d::Vec3 p = EllipseWorldPointAt(e, angle);
        return ray3d::Vec3{p.x + d.worldDocumentOriginX, p.y + d.worldDocumentOriginY, p.z};
      };
      // The same two ends, either way round, and the same middle.
      const auto apart = [&](double s, double t) {
        return ray3d::Length(ray3d::Sub(at(st.drawing, a, a.startRad + s * a.sweepRad), at(back.drawing, b, b.startRad + t * b.sweepRad)));
      };
      CHECK(apart(0.5, 0.5) < 1e-8);
      CHECK(std::min(apart(0.0, 0.0) + apart(0.25, 0.25), apart(0.0, 1.0) + apart(0.25, 0.75)) < 1e-8);
    }
  }
}

TEST_CASE("Dimensions and tilted arcs opened again say and stand the same", "[handmath][files][issue1908]") {
  const Folder folder;
  for (const double origin : {0.0, 2400000.0}) {
    AppCommandState st;
    st.drawing.worldDocumentOriginX = origin;
    st.drawing.worldDocumentOriginY = origin * 3;
    st.drawing.activeDimensionStyle.unitPrecision = 4;
    st.drawing.dimensionStyles.assign(1, st.drawing.activeDimensionStyle);
    st.angleDisplayType = 0;
    st.angleDisplayPrecision = 4;
    std::vector<std::string> log;
    const auto run = [&](const std::string& text) {
      char buf[256];
      if (text.rfind("DIM", 0) == 0) CancelActiveCommand(st, log);  // the one before is ready for another
      std::snprintf(buf, sizeof(buf), "%s", text.c_str());
      ProcessCommandLineSubmit(buf, sizeof(buf), st, log);
    };
    // What each must read, from the keys.
    std::vector<std::string> want;
    const long long e0 = std::llround(origin * 1000.0), n0 = 3 * e0;
    size_t i = 0;
    for (const handmath::Course& c : handmath::kCourses) {
      if (++i % 3 || std::llabs(c.dE) < 1000 || std::llabs(c.dN) < 1000) continue;
      const long long e = e0 + static_cast<long long>(i) * 7001, n = n0 - static_cast<long long>(i) * 3001;
      const auto at = [&](long long dE, long long dN) { return handmath::Typed(e + dE) + "," + handmath::Typed(n + dN); };
      const long long away = 3 * (std::llabs(c.dE) + std::llabs(c.dN)) + 1000;
      run("DIMALIGNED"), run(at(0, 0)), run(at(c.dE, c.dN)), run(at(c.dE / 2 - c.dN, c.dN / 2 + c.dE));
      want.push_back(handmath::Rounded(c.distance, 4));
      run("DIMLINEAR"), run(at(0, 0)), run(at(c.dE, c.dN)), run(at(c.dE / 2, away));
      want.push_back(handmath::RoundedMils(std::llabs(c.dE), 4));
      run("DIMLINEAR"), run(at(0, 0)), run(at(c.dE, c.dN)), run(at(away, c.dN / 2));
      want.push_back(handmath::RoundedMils(std::llabs(c.dN), 4));
    }
    const auto corner = [&](long long, long long, long long de1, long long dn1, long long de2, long long dn2, const std::string& inside, const std::string& outside) {
      if (std::min(std::llabs(de1) + std::llabs(dn1), std::llabs(de2) + std::llabs(dn2)) < 20000 || ++i % 4) return;
      const double l1 = std::hypot(static_cast<double>(de1), static_cast<double>(dn1)), l2 = std::hypot(static_cast<double>(de2), static_cast<double>(dn2));
      const long long midE = std::llround(1e6 * (static_cast<double>(de1) / l1 + static_cast<double>(de2) / l2));
      const long long midN = std::llround(1e6 * (static_cast<double>(dn1) / l1 + static_cast<double>(dn2) / l2));
      const auto at = [&](long long dE, long long dN) { return handmath::Typed(e0 + dE) + "," + handmath::Typed(n0 + dN); };
      for (const bool out : {false, true}) {
        run("DIMANGULAR"), run(at(0, 0)), run(at(de1, dn1)), run(at(de2, dn2)), run(at(out ? -midE : midE, out ? -midN : midN));
        want.push_back(handmath::Rounded(out ? outside : inside, 4) + "\xC2\xB0");
      }
    };
#define ANGLE(...) corner(__VA_ARGS__);
#include "HandMathAngles.inc"
#undef ANGLE
    REQUIRE(st.drawing.cadAnnotations.size() == want.size());
    REQUIRE(want.size() > 400);
    for (size_t k = 0; k < want.size(); ++k) {
      if (st.drawing.cadAnnotations[k].text != want[k]) FAIL("dimension " << k << " reads " << st.drawing.cadAnnotations[k].text << ", by hand " << want[k]);
    }
    for (int k = 0; k < 40; ++k) {
      CadArc a;
      const double nx = k % 7 - 3, ny = k % 5 - 2, nz = k % 3 == 0 ? -1.5 : 2.25, len = std::sqrt(nx * nx + ny * ny + nz * nz);
      a.cx = 500.125 + 60.0 * k, a.cy = -300.5 + 11.0 * k, a.z = 12.375 - k;
      a.r = 5.0 + 3.7 * k;
      a.nx = nx / len, a.ny = ny / len, a.nz = nz / len;
      a.startRad = 0.31 * k, a.sweepRad = k % 2 ? 0.4 + 0.12 * k : -0.4 - 0.12 * k;
      st.drawing.userArcs.push_back(a);
      st.drawing.userArcAttrs.push_back(handmath::Attrs(70000 + static_cast<std::uint64_t>(k)));
    }
    for (const char* name : {"own.dwg", "plain.dwg", "dims.dxf"}) {
      INFO(name << ", origin " << origin);
      const std::string path = (folder.path / name).string();
      AppCommandState back;
      back.angleDisplayType = 0;  // how angles read is the user's own setting, not the file's
      back.angleDisplayPrecision = 4;
      if (path.back() == 'g') {
        REQUIRE(ExportDwgFile(st, path.c_str(), log));
        if (name[0] == 'p') LeaveOnlyDwg(path);
        REQUIRE(ImportDwgFile(back, path.c_str(), log));
      } else {
        REQUIRE(ExportDxfFile(st, path.c_str(), log));
        REQUIRE(ImportDxfFile(back, path.c_str(), log));
      }
      handmath::Tally place("places");
      REQUIRE(back.drawing.cadAnnotations.size() == want.size());
      int wrong = 0;
      std::string first;
      const double ax = st.drawing.worldDocumentOriginX - back.drawing.worldDocumentOriginX, ay = st.drawing.worldDocumentOriginY - back.drawing.worldDocumentOriginY;
      for (size_t k = 0; k < want.size(); ++k) {
        const CadAnnotation& a = st.drawing.cadAnnotations[k];
        CadAnnotation b = back.drawing.cadAnnotations[k];
        const std::string what = "dimension " + std::to_string(k);
        REQUIRE(b.kind == a.kind);
        const double here = 1e-8;
        place.Near(b.dimExt1X, a.dimExt1X + ax, here, what), place.Near(b.dimExt1Y, a.dimExt1Y + ay, here, what);
        place.Near(b.dimExt2X, a.dimExt2X + ax, here, what), place.Near(b.dimExt2Y, a.dimExt2Y + ay, here, what);
        if (a.kind == CadAnnotation::Kind::DimAngular)
          place.Near(b.dimAngVertexX, a.dimAngVertexX + ax, here, what), place.Near(b.dimAngVertexY, a.dimAngVertexY + ay, here, what);
        place.Near(b.dimSignedOffset, a.dimSignedOffset, 1e-7, what + " line");
        const std::string opened = b.text;
        b.text.clear();
        CadDimRefreshMeasurementText(&b, st.drawing.activeDimensionStyle, CadAngleDisplaySettings(st));
        if ((opened != want[k] || b.text != want[k]) && ++wrong <= 6)
          first += "\n  " + what + " by hand " + want[k] + ", opened " + opened + ", measured again " + b.text;
      }
      INFO(wrong << " wrong" << first);
      CHECK(wrong == 0);
      REQUIRE(back.drawing.userArcs.size() == st.drawing.userArcs.size());
      const auto on = [](const CadArc& a, double along) {
        const ucs::Ucs u = CurvePlane(a);
        const double t = a.startRad + along * a.sweepRad;
        return ray3d::Add(u.origin, ray3d::Add(ray3d::Scale(u.xAxis, a.r * std::cos(t)), ray3d::Scale(u.yAxis, a.r * std::sin(t))));
      };
      for (size_t k = 0; k < st.drawing.userArcs.size(); ++k) {
        const CadArc &a = st.drawing.userArcs[k], &b = back.drawing.userArcs[k];
        const auto apart = [&](double s, double t) {
          const ray3d::Vec3 p = on(a, s), q = on(b, t);
          return std::max({std::fabs(p.x + ax - q.x), std::fabs(p.y + ay - q.y), std::fabs(p.z - q.z)});
        };
        const std::string what = "tilted arc " + std::to_string(k);
        place.Near(b.r, a.r, 1e-9, what + " radius");
        place.Near(apart(0.5, 0.5), 0.0, 1e-8, what + " middle");
        place.Near(std::min(std::max(apart(0, 0), apart(1, 1)), std::max(apart(0, 1), apart(1, 0))), 0.0, 1e-8, what + " ends");
      }
      place.Finish(2500);
    }
  }
}

TEST_CASE("Point files are read as written and written back rounded the way it is done by hand", "[handmath][files][csv][issue1908]") {
  const Folder folder;
  // Hundred-thousandths, so four places have to be rounded; every other one is a dead half.
  struct Shot { long long e, n, z; };
  std::vector<Shot> shots;
  long long number = 0;
  for (const handmath::Course& c : handmath::kCourses) {
    const long long k = ++number % 2 ? 5 : (number * 37) % 100;
    shots.push_back({c.e * 100 + k, -(c.n * 100 + k), (c.dE % 5000000) * 100 + k});
  }
  shots.push_back({5, -5, 4});        // 0.0001, -0.0001, 0.0000
  shots.push_back({-4, 99995, -1});   // no minus sign on a zero; the carry runs up to 1.0000
  const auto five = [](long long v) {
    char buf[48];
    std::snprintf(buf, sizeof(buf), "%s%lld.%05lld", v < 0 ? "-" : "", std::llabs(v) / 100000, std::llabs(v) % 100000);
    return std::string(buf);
  };
  const auto four = [](long long v) {  // half up, away from zero
    const long long r = (std::llabs(v) + 5) / 10;
    char buf[48];
    std::snprintf(buf, sizeof(buf), "%s%lld.%04lld", v < 0 && r ? "-" : "", r / 10000, r % 10000);
    return std::string(buf);
  };
  for (const int layout : {0, 1, 2, 3}) {
    const bool numbered = layout < 2, northFirst = layout == 0 || layout == 2;
    std::string given, want;
    for (size_t i = 0; i < shots.size(); ++i) {
      const Shot& s = shots[i];
      const std::string id = numbered ? std::to_string(i + 1) + "," : "", tail = numbered ? ",PIN\n" : "\n";
      const long long first = northFirst ? s.n : s.e, second = northFirst ? s.e : s.n;
      given += id + five(first) + "," + five(second) + "," + five(s.z) + tail;
      want += id + four(first) + "," + four(second) + "," + four(s.z) + tail;
    }
    for (const double origin : {0.0, 13400000.0}) {
      INFO("layout " << layout << ", origin " << origin);
      AppCommandState st;
      st.documents.resize(2);
      st.activeDrawingIdx = 1;
      st.drawing.worldDocumentOriginX = origin;
      st.drawing.worldDocumentOriginY = origin / 2;
      const std::string in = (folder.path / "in.csv").string(), out = (folder.path / "out.csv").string();
      std::ofstream(in, std::ios::binary | std::ios::trunc) << given;
      std::snprintf(st.surveyImportCsvPath, sizeof(st.surveyImportCsvPath), "%s", in.c_str());
      std::snprintf(st.surveyExportCsvPath, sizeof(st.surveyExportCsvPath), "%s", out.c_str());
      st.surveyImportCsvLayoutIdx = st.surveyExportCsvLayoutIdx = layout;
      st.surveyImportCsvSkipFirstRow = st.surveyExportCsvWriteHeader = false;
      std::vector<std::string> log;
      REQUIRE(SurveyCsvImportFile(st, log));
      REQUIRE(st.drawing.surveyPoints.size() == shots.size());
      handmath::Tally place("points read");
      for (size_t i = 0; i < shots.size(); ++i) {
        const SurveyPoint& p = st.drawing.surveyPoints[i];
        const std::string what = "point " + std::to_string(i + 1);
        place.Near(p.easting + st.drawing.worldDocumentOriginX, shots[i].e / 1e5, 1e-8, what + " E");
        place.Near(p.northing + st.drawing.worldDocumentOriginY, shots[i].n / 1e5, 1e-8, what + " N");
        place.Near(p.elevation, shots[i].z / 1e5, 1e-10, what + " Z");
      }
      place.Finish(600);
      REQUIRE(SurveyCsvExportFile(st, log));
      std::ifstream file(out, std::ios::binary);
      const std::string got((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
      size_t at = 0, wrong = 0;
      std::string firstWrong;
      for (size_t from = 0; from < want.size(); from = want.find('\n', from) + 1) {
        const std::string a = want.substr(from, want.find('\n', from) - from), b = at < got.size() ? got.substr(at, got.find('\n', at) - at) : "";
        if (a != b && wrong++ == 0) firstWrong = "wrote " + b + ", by hand " + a;
        at += b.size() + 1;
      }
      INFO(wrong << " lines wrong; " << firstWrong);
      CHECK(wrong == 0);
      CHECK(at == got.size());
    }
  }
}

TEST_CASE("Curved feature lines go through LandXML as the arcs hand math has", "[handmath][files][landxml][issue1908]") {
  struct Bend { double x, y, r, from, turn, along; };
  constexpr double kTenth = 3.14159265358979323846 / 6480000.0;
  std::vector<Bend> bends;
#define ROUND(...)
#define OVAL(...)
#define FLOWING(...)
#define THROUGH(...)
#define BEND(x, y, mils, from, turn, along)   bends.push_back({(x) / 1000.0, (y) / 1000.0, (mils) / 1000.0, (from) * kTenth, (turn) * kTenth, along});
#include "HandMathShapes.inc"
#undef ROUND
#undef OVAL
#undef FLOWING
#undef THROUGH
#undef BEND
  const Folder folder;
  handmath::Tally centre("centres"), radius("radii"), length("lengths");
  // The answer key's arcs as another program would write them, start, centre and end; the last is a whole circle.
  std::string xml = "<?xml version=\"1.0\"?><LandXML xmlns=\"http://www.landxml.org/schema/LandXML-1.2\" version=\"1.2\">"
                    "<PlanFeatures>";
  for (const Bend& b : bends) {
    char buf[500];
    std::snprintf(buf, sizeof(buf),
                  "<PlanFeature><CoordGeom><Curve rot=\"%s\"><Start>%.10f %.10f 5</Start><Center>%.10f %.10f</Center>"
                  "<End>%.10f %.10f 7</End></Curve></CoordGeom></PlanFeature>",
                  b.turn > 0.0 ? "ccw" : "cw", b.y + b.r * std::sin(b.from), b.x + b.r * std::cos(b.from), b.y, b.x,
                  b.y + b.r * std::sin(b.from + b.turn), b.x + b.r * std::cos(b.from + b.turn));
    xml += buf;
  }
  xml += "<PlanFeature><CoordGeom><Curve rot=\"cw\"><Start>200 110 3</Start><Center>200 100 3</Center><End>200 110 3</End>"
         "</Curve></CoordGeom></PlanFeature></PlanFeatures></LandXML>";
  const std::string theirs = (folder.path / "theirs.xml").string(), ours = (folder.path / "ours.xml").string();
  std::ofstream(theirs, std::ios::binary) << xml;
  for (const bool again : {false, true}) {  // theirs, then what GoSurvey writes for it
    AppCommandState st;
    std::vector<std::string> log;
    REQUIRE(ImportLandXmlFile(st, (again ? ours : theirs).c_str(), log));
    const DrawingContent& d = st.drawing;
    REQUIRE(d.featureLineInfo.size() == bends.size() + 1);
    for (size_t i = 0; i <= bends.size(); ++i) {
      const double want = i < bends.size() ? bends[i].along : 20.0 * 3.14159265358979323846;
      const int first = d.featureLineOffsets[i], count = d.featureLineOffsets[i + 1] - first;
      REQUIRE(count == 2);
      const double* v = d.featureLineVerts.data() + first * 3;
      const CadFeatureLineInfo& info = d.featureLineInfo[i];
      double got = BulgeSegmentLength(v[0], v[1], v[3], v[4], info.bulgeAt(0));
      CHECK((d.featureLineClosed[i] != 0) == (i == bends.size()));
      if (d.featureLineClosed[i] != 0) got += BulgeSegmentLength(v[3], v[4], v[0], v[1], info.bulgeAt(1));
      // The file's points are good to a few billionths of a foot, which a short chord across a big turn magnifies.
      const double chord = std::hypot(v[3] - v[0], v[4] - v[1]), r = i < bends.size() ? bends[i].r : 10.0;
      length.Near(got, want, 1e-8 * std::max(1.0, r / chord), "arc " + std::to_string(i));
    }
    if (again) break;
    REQUIRE(ExportLandXmlFile(st, ours.c_str(), log));
    pugi::xml_document doc;
    REQUIRE(doc.load_file(ours.c_str()));
    size_t i = 0;
    for (const pugi::xml_node feature : doc.child("LandXML").child("PlanFeatures").children("PlanFeature")) {
      if (i == bends.size()) break;
      const Bend& b = bends[i];
      const pugi::xml_node curve = feature.child("CoordGeom").child("Curve");
      const std::string what = "arc " + std::to_string(i++);
      char* rest = nullptr;
      const double n = std::strtod(curve.child("Center").text().as_string(), &rest), e = std::strtod(rest, nullptr);
      const double loose = 1e-8 * std::max(1.0, 1.0 / std::fabs(std::sin(b.turn / 2.0)));
      centre.Near(e, b.x, loose, what + " E");
      centre.Near(n, b.y, loose, what + " N");
      radius.Near(curve.attribute("radius").as_double(), b.r, loose, what);
      CHECK(std::string(curve.attribute("rot").as_string()) == (b.turn > 0.0 ? "ccw" : "cw"));
    }
  }
  centre.Finish(80);
  radius.Finish(40);
  length.Finish(82);
}

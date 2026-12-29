// Issue #1908: every route a traverse takes into GoSurvey must give the hand-math answer. The answers come
// from HandMathTraverses.py (60-digit decimals) and are confirmed a second way by HandMathTraverses.ps1.
#include <catch2/catch_test_macros.hpp>

#include <GoSurvey/IO/FbkImportPublic.hpp>
#include <GoSurvey/IO/JobXmlImportPublic.hpp>
#include <GoSurvey/IO/Rw5ImportPublic.hpp>
#include <GoSurvey/IO/StarNetImportPublic.hpp>
#include <GoSurvey/IO/TraverseCommandLangPublic.hpp>
#include <GoSurvey/IO/TraverseIoPublic.hpp>
#include <GoSurvey/Survey/TraverseCalcPublic.hpp>
#include <GoSurvey/Survey/TraverseLeastSquares.hpp>
#include <GoSurvey/Survey/TraverseReport.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;

struct Shot {
  int angle, zenith, slope, hi, ht;  // tenths of a second, thousandths of a foot
  double e, n, z;
  double horiz = 0, adjE = 0, adjN = 0, netE = 0, netN = 0, netZ = 0;
};
struct Loop {
  int count, startE, startN, startZ, startAz;
  double misE, misN, perimeter, ratio, reference, major, minor, axis;
  std::vector<Shot> legs, sides;
};

std::vector<Loop> Loops() {
  std::vector<Loop> loops;
  auto d = [](const char* s) { return std::strtod(s, nullptr); };
#define LOOP(c, e, n, z, az, me, mn, per, ratio, ref, major, minor, axis) \
  loops.push_back({c, e, n, z, az, d(me), d(mn), d(per), d(ratio), d(ref), d(major), d(minor), d(axis), {}, {}});
#define LEG(a, z, s, hi, ht, e, n, u, h, ae, an, ne, nn, nu) \
  loops.back().legs.push_back({a, z, s, hi, ht, d(e), d(n), d(u), d(h), d(ae), d(an), d(ne), d(nn), d(nu)});
#define SIDE(a, z, s, hi, ht, e, n, u) loops.back().sides.push_back({a, z, s, hi, ht, d(e), d(n), d(u)});
#include "HandMathTraverses.inc"
#undef LOOP
#undef LEG
#undef SIDE
  return loops;
}

template <class... A> std::string F(const char* format, A... args) {
  char buf[256];
  std::snprintf(buf, sizeof(buf), format, args...);
  return buf;
}
int Turn(long long tenths) { return static_cast<int>(((tenths % 12960000) + 12960000) % 12960000); }
/// 57d16'30.5" as 57.16305
std::string Packed(long long tenths) {
  const int t = Turn(tenths);
  return F("%d.%02d%02d%d", t / 36000, t / 600 % 60, t / 10 % 60, t % 10);
}
std::string Dashed(long long tenths) {
  const int t = Turn(tenths);
  return F("%d-%02d-%02d.%d", t / 36000, t / 600 % 60, t / 10 % 60, t % 10);
}
std::string Mils(int v) { return F("%d.%03d", v / 1000, v % 1000); }

std::string WriteFile(const std::string& name, const std::string& text) {
  const auto dir = std::filesystem::temp_directory_path() / "gosurvey-handmath";
  std::filesystem::create_directories(dir);
  const std::string path = (dir / name).string();
  std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
  return path;
}

/// Counts what is off by more than \p tolerance; says where the first one is.
struct Tally {
  double tolerance;
  int checked = 0, wrong = 0;
  double worst = 0.0;
  std::string first;
  void operator()(double got, double want, const std::string& what) {
    ++checked;
    const double off = std::fabs(got - want);
    if (off <= tolerance) { worst = std::max(worst, off); return; }
    if (wrong++ == 0) first = what + F(": got %.9f, by hand %.9f", got, want);
  }
};
#define REPORT(tally, count)                                       \
  INFO(tally.first);                                               \
  INFO("wrong " << tally.wrong << " of " << tally.checked);        \
  CHECK(tally.wrong == 0);                                         \
  CHECK(tally.checked >= (count))

LsaWeights KeyWeights() {
  LsaWeights w;
  w.sigmaAngleSec = 5.0;
  w.sigmaDistConstFt = 0.01;
  w.sigmaDistPpm = 3.0;
  return w;
}

template <class T> void Observe(T& to, const Shot& s) {
  to.hasHorizAngle = to.hasVertAngle = to.hasSlopeDist = to.isZenithAngle = true;
  to.horizAngleDeg = s.angle / 36000.0;
  to.vertAngleDeg = s.zenith / 36000.0;
  to.slopeDist = s.slope / 1000.0;
  to.instrumentHeight = s.hi / 1000.0;
  to.targetHeight = s.ht / 1000.0;
}

TraverseData Typed(const Loop& loop) {
  TraverseData td;
  td.startStationId = 1;
  td.startEasting = loop.startE / 1000.0;
  td.startNorthing = loop.startN / 1000.0;
  td.startElevation = loop.startZ / 1000.0;
  td.startBearingDeg = loop.startAz / 36000.0;
  td.hasStartBearing = td.isClosedLoop = true;
  for (int i = 0; i < loop.count; ++i) {
    TraverseLeg leg;
    leg.stationId = i + 1 == loop.count ? 1 : i + 2;
    Observe(leg, loop.legs[i]);
    td.legs.push_back(leg);
    TraverseSideShot side;
    side.atStationId = i + 1;
    side.stationId = 100 + i;
    Observe(side, loop.sides[i]);
    td.sideShots.push_back(side);
  }
  return td;
}

/// \p unit is feet per traverse unit: 1, or 1/0.3048 for a metric drawing.
void CheckRaw(Tally& t, TraverseData& td, const Loop& loop, const std::string& where, bool sides, double unit = 1.0) {
  ComputeTraverse(td);
  if (td.legs.size() != loop.legs.size()) { t(0, 1, where + " leg count"); return; }
  for (size_t i = 0; i < loop.legs.size(); ++i) {
    const std::string at = where + F(" leg %zu ", i + 1);
    t(td.legs[i].computedEasting * unit, loop.legs[i].e, at + "easting");
    t(td.legs[i].computedNorthing * unit, loop.legs[i].n, at + "northing");
    t(td.legs[i].computedElevation * unit, loop.legs[i].z, at + "elevation");
    t(td.legs[i].computedHorizDist * unit, loop.legs[i].horiz, at + "horizontal distance");
  }
  t(td.closureDeltaE * unit, loop.misE, where + " misclosure E");
  t(td.closureDeltaN * unit, loop.misN, where + " misclosure N");
  t(td.closurePerimeter * unit, loop.perimeter, where + " perimeter");
  t(td.closurePrecision / loop.ratio, 1.0, where + " precision ratio");
  if (!sides) return;
  if (td.sideShots.size() != loop.sides.size()) { t(0, 1, where + " side shot count"); return; }
  for (size_t i = 0; i < loop.sides.size(); ++i) {
    const std::string at = where + F(" side shot %zu ", i + 1);
    t(td.sideShots[i].computedEasting * unit, loop.sides[i].e, at + "easting");
    t(td.sideShots[i].computedNorthing * unit, loop.sides[i].n, at + "northing");
    t(td.sideShots[i].computedElevation * unit, loop.sides[i].z, at + "elevation");
  }
}

/// Two sets on two faces with the backsight reading either side of zero; every spread averages out.
std::string Fbk(const Loop& loop) {
  const double az = loop.startAz / 36000.0 * kPi / 180.0;
  std::string out = "UNITS FOOT DMS\nHORIZ ANGLE RIGHT\nVERT ANGLE ZENITH\nSF 1.0000000\nNEZ \"P1\" " +
                    Mils(loop.startN) + " " + Mils(loop.startE) + " " + Mils(loop.startZ) + "\n" +
                    F("NEZ \"REF\" %.12f %.12f 0\n", loop.startN / 1000.0 + 1000 * std::cos(az), loop.startE / 1000.0 + 1000 * std::sin(az));
  for (int i = 0; i < loop.count; ++i) {
    const Shot& s = loop.legs[i];
    const std::string back = i == 0 ? "\"REF\"" : F("\"P%d\"", i), to = i + 1 == loop.count ? "\"P1.1\"" : F("\"P%d\"", i + 2);
    out += F("PRISM 3.210\nSTN \"P%d\" ", i + 1) + Mils(s.hi) + "\nBS " + back + " " + Packed(-20) + "\n";
    for (int set : {-1, 1}) {
      out += "F1 VA " + back + " " + Packed(20 * set) + " 100.000 90.00000\n";
      out += "PRISM " + Mils(s.ht) + "\n";
      out += "F1 VA " + to + " " + Packed(s.angle + 30 * set) + " " + Mils(s.slope + 5 * set) + " " + Packed(s.zenith + 40 * set) + "\n";
      out += "F2 VA " + to + " " + Packed(s.angle + 6480000 + 10 * set) + " " + Mils(s.slope - 5 * set) + " " + Packed(12960000 - s.zenith + 20 * set) + "\n";
      out += "PRISM 3.210\nF2 VA " + back + " " + Packed(6480000 - 60 * set) + " 100.000 270.00000\n";
    }
  }
  return out;
}

std::string Rw5(const Loop& loop) {
  std::string out = "JB,NMHAND,DT01-01-2026,TM12:00:00\nMO,AD0,UN0,SF1.00000000,EC1,EO0.0,AU0\n";
  out += "OC,OP1,N " + Mils(loop.startN) + ",E " + Mils(loop.startE) + ",EL" + Mils(loop.startZ) + ",--\n";
  for (int i = 0; i < loop.count; ++i) {
    const Shot& s = loop.legs[i];
    const int circle = i % 2 ? 44 * 10 : 0;  // the backsight need not read zero
    if (i > 0) out += F("OC,OP%d\n", i + 1);
    out += "LS,HI" + Mils(s.hi) + ",HR3.210\n";
    out += F("BK,OP%d,BP%d,BS", i + 1, i == 0 ? 99 : i) + Packed(i == 0 ? loop.startAz : 0) + ",BC" + Packed(circle) + "\n";
    out += "LS,HR" + Mils(s.ht) + "\n";
    // Every third course is read on face 2 only.
    const bool face2 = i % 3 == 2;
    out += F("TR,OP%d,FP%d,AR", i + 1, i + 1 == loop.count ? 1 : i + 2) + Packed(s.angle + circle + (face2 ? 6480000 : 0)) + ",ZE" +
           Packed(face2 ? 12960000 - s.zenith : s.zenith) + ",SD" + Mils(s.slope) + "000,--CP\n";
  }
  return out;
}

std::string JobXml(const Loop& loop) {
  auto metres = [](double feet) { return F("%.12f", feet * 0.3048); };
  const double az = loop.startAz / 36000.0 * kPi / 180.0, prism = -0.034, ppm = 12.5;
  std::string field = "<AtmosphereRecord ID=\"A\"><PPM>12.5</PPM><ApplyPPMToRawDistances>true</ApplyPPMToRawDistances></AtmosphereRecord>";
  int id = 0;
  for (int i = 0; i < loop.count; ++i) {
    const std::string at = F("%d", i + 1), back = i == 0 ? std::string("REF") : F("P%d", i);
    field += "<StationRecord ID=\"S" + at + "\"><StationName>P" + at + "</StationName><TheodoliteHeight>" + metres(loop.legs[i].hi / 1000.0) +
             "</TheodoliteHeight><AtmosphereID>A</AtmosphereID></StationRecord>";
    field += "<BackBearingRecord ID=\"B" + at + "\"><Station>P" + at + "</Station><BackSight>" + back +
             "</BackSight><Face1HorizontalCircle>359.75</Face1HorizontalCircle></BackBearingRecord>";
    for (const bool side : {false, true}) {
      const Shot& s = side ? loop.sides[i] : loop.legs[i];
      const std::string to = side ? "S" + at : F("P%d", i + 1 == loop.count ? 1 : i + 2), target = F("T%d", ++id);
      field += "<TargetRecord ID=\"" + target + "\"><PrismConstant>-0.034</PrismConstant><TargetHeight>" + metres(s.ht / 1000.0) + "</TargetHeight></TargetRecord>";
      field += "<PointRecord ID=\"R" + target + "\"><Name>" + to + "</Name><StationID>S" + at + "</StationID><BackBearingID>B" + at + "</BackBearingID><TargetID>" + target +
               F("</TargetID><Circle><HorizontalCircle>%.12f</HorizontalCircle><VerticalCircle>%.12f</VerticalCircle><EDMDistance>%.12f</EDMDistance><Face>Face1</Face></Circle></PointRecord>",
                 std::fmod(s.angle / 36000.0 + 359.75, 360.0), s.zenith / 36000.0, s.slope / 1000.0 * 0.3048 / (1 + ppm * 1e-6) - prism);
    }
  }
  auto point = [&](const char* name, double e, double n, double z) {
    return std::string("<Point><Name>") + name + "</Name><Grid><North>" + metres(n) + "</North><East>" + metres(e) + "</East><Elevation>" + metres(z) + "</Elevation></Grid></Point>";
  };
  const double e = loop.startE / 1000.0, n = loop.startN / 1000.0;
  return "<JOBFile><FieldBook>" + field + "</FieldBook><Reductions>" + point("P1", e, n, loop.startZ / 1000.0) +
         point("REF", e + 1000 * std::sin(az), n + 1000 * std::cos(az), 0) + "</Reductions></JOBFile>";
}

/// M lines (slope distance and zenith), or with \p flat a TB..TE traverse of horizontal distances.
std::string StarNet(const Loop& loop, bool flat, bool metric = false) {
  auto length = [&](double feet) { return F("%.12f", metric ? feet * 0.3048 : feet); };
  std::string out = metric ? ".UNITS METERS\n" : ".UNITS FEET\n";
  out += ".ORDER NE\nC P1 " + length(loop.startN / 1000.0) + " " + length(loop.startE / 1000.0) + (flat ? "" : " " + length(loop.startZ / 1000.0) + " ! ! !") + "\n";
  if (flat) {
    out += "TB " + Dashed(loop.startAz) + "\n";
    for (int i = 0; i < loop.count; ++i) out += F("T P%d ", i + 1) + Dashed(loop.legs[i].angle) + " " + length(loop.legs[i].horiz) + "\n";
    return out + "TE P1\n";
  }
  for (int i = 0; i + 1 < loop.count; ++i)
    out += F("C P%d ", i + 2) + length(loop.legs[i].n) + " " + length(loop.legs[i].e) + " " + length(loop.legs[i].z) + " * * *\n";
  for (int i = 0; i < loop.count; ++i) {
    const Shot& s = loop.legs[i];
    const int to = i + 1 == loop.count ? 1 : i + 2;
    out += i == 0 ? F("BM P1-P%d ", to) + Dashed(loop.startAz + s.angle) : F("M P%d-P%d-P%d ", i + 1, i, to) + Dashed(s.angle);
    out += " " + length(s.slope / 1000.0) + " " + Dashed(s.zenith) + " 5.0 " + length(0.01) + " 10.0 " + length(s.hi / 1000.0) + "/" + length(s.ht / 1000.0) + "\n";
  }
  return out;
}

}  // namespace

TEST_CASE("Hand math: traverse courses, elevations, side shots and closure", "[handmath][traverse]") {
  Tally t{2e-9};
  int n = 0;
  for (const Loop& loop : Loops()) {
    TraverseData td = Typed(loop);
    CheckRaw(t, td, loop, F("loop %d typed", ++n), true);
  }
  CHECK(n == 40);
  REPORT(t, 1000);
}

TEST_CASE("Hand math: a traverse keeps its answer through the text editor and .gstrav", "[handmath][traverse]") {
  Tally t{2e-9};
  int n = 0;
  for (const Loop& loop : Loops()) {
    TraverseData typed = Typed(loop), text, file;
    for (TraverseLeg& leg : typed.legs) {  // a prism constant that must survive too
      leg.hasPrismConstant = true;
      leg.prismConstant = 1.0 / 3.0;
      leg.slopeDist -= leg.prismConstant;
    }
    LsaWeights weights = KeyWeights(), back;
    std::string err;
    REQUIRE(travcmd::Parse(travcmd::Serialize(typed, weights), text, back, err));
    CheckRaw(t, text, loop, F("loop %d text", ++n), true);
    const std::string path = WriteFile("loop.gstrav", "");
    REQUIRE(traverseio::Save(path, typed, weights, err));
    REQUIRE(traverseio::Load(path, file, back, err));
    CheckRaw(t, file, loop, F("loop %d .gstrav", n), true);
  }
  REPORT(t, 2000);
}

TEST_CASE("Hand math: a .gstrav keeps the curvature choice and per-leg weights", "[handmath][traverse]") {
  TraverseData td = Typed(Loops().front()), back;
  td.applyCurvRefCorr = false;
  td.refractionCoeff = 0.21;
  td.legs[1].hasTsWeights = td.legs[1].hasPoleError = td.legs[1].hasPrismError = true;
  td.legs[1].tsWeights.sigmaAngleSec = 1.7;
  td.legs[1].tsWeights.sigmaDistConstFt = 0.0031;
  td.legs[1].tsWeights.sigmaDistPpm = 1.3;
  td.legs[1].poleError = 0.007;
  td.legs[1].prismError = 0.002;
  LsaWeights w;
  std::string err;
  const std::string path = WriteFile("settings.gstrav", "");
  REQUIRE(traverseio::Save(path, td, w, err));
  REQUIRE(traverseio::Load(path, back, w, err));
  ComputeTraverse(td);
  ComputeTraverse(back);
  CHECK(back.legs.back().computedElevation == td.legs.back().computedElevation);
  CHECK(back.refractionCoeff == 0.21);
  const LsaResult a = ComputeTraverseLeastSquares(td, w), b = ComputeTraverseLeastSquares(back, w);
  REQUIRE(a.ok);
  CHECK(a.adjEasting == b.adjEasting);
  // Saved in a drawing in metres and opened in one in feet, the lengths on the ground stay what they were.
  td.metersPerUnit = 1.0;
  REQUIRE(traverseio::Save(path, td, w, err));
  TraverseData feet;
  REQUIRE(traverseio::Load(path, feet, w, err));
  CHECK((feet.unitKnown && feet.metersPerUnit == 1.0));
  CHECK(std::fabs(TraverseConvertImportedUnits(feet, 0.3048) - 1.0 / 0.3048) < 1e-15);
  CHECK(std::fabs(feet.legs[1].slopeDist * 0.3048 - td.legs[1].slopeDist) < 1e-12 * td.legs[1].slopeDist);
  // A job from before the unit was saved says so, and nothing is guessed.
  TraverseData old;
  REQUIRE(traverseio::Load(WriteFile("old.gstrav", "{\"format\": \"gstrav\", \"version\": 1}"), old, w, err));
  CHECK_FALSE(old.unitKnown);
}

TEST_CASE("Hand math: field files give the same traverse as typing it", "[handmath][traverse][io]") {
  Tally t{1e-8};
  int n = 0;
  std::string err;
  for (const Loop& loop : Loops()) {
    const std::string name = F("loop %d ", ++n);
    TraverseData td;
    INFO(name);
    REQUIRE((FbkImport(WriteFile("loop.fbk", Fbk(loop)).c_str(), td, err)));
    CheckRaw(t, td, loop, name + "FBK", false);
    INFO(err);
    REQUIRE((Rw5Import(WriteFile("loop.rw5", Rw5(loop)).c_str(), td, err)));
    CheckRaw(t, td, loop, name + "RW5", false);
    REQUIRE((JobXmlImport(WriteFile("loop.jxl", JobXml(loop)).c_str(), td, err)));
    CheckRaw(t, td, loop, name + "JobXML", true);
    REQUIRE((JobXmlImport(WriteFile("loop.jxl", JobXml(loop)).c_str(), td, err)));
    TraverseConvertImportedUnits(td, 1.0);
    CheckRaw(t, td, loop, name + "JobXML into a metric drawing", true, 1.0 / 0.3048);
    REQUIRE((FbkImport(WriteFile("loop.fbk", Fbk(loop)).c_str(), td, err)));
    TraverseConvertImportedUnits(td, 1.0);
    CheckRaw(t, td, loop, name + "FBK in feet into a metric drawing", false, 1.0 / 0.3048);
    for (const bool metric : {false, true}) {
      REQUIRE((StarNetImport(WriteFile("loop.dat", StarNet(loop, true, metric)).c_str(), td, err)));
      ComputeTraverse(td);
      for (size_t i = 0; i < loop.legs.size(); ++i) {
        t(td.legs[i].computedEasting, loop.legs[i].e, name + "STAR*NET easting");
        t(td.legs[i].computedNorthing, loop.legs[i].n, name + "STAR*NET northing");
      }
    }
  }
  REPORT(t, 5000);
}

TEST_CASE("Hand math: least-squares adjustment", "[handmath][traverse][lsa]") {
  Tally t{1e-7}, ratios{1e-6}, axes{1e-4};
  int n = 0;
  for (const Loop& loop : Loops()) {
    const std::string name = F("loop %d ", ++n);
    TraverseData td = Typed(loop);
    ComputeTraverse(td);
    const LsaResult r = ComputeTraverseLeastSquares(td, KeyWeights());
    REQUIRE(r.ok);
    REQUIRE(r.stationIds.size() == loop.legs.size() - 1);
    for (size_t i = 0; i < r.stationIds.size(); ++i) {
      const Shot& leg = loop.legs[static_cast<size_t>(r.stationIds[i]) - 2];
      t(r.adjEasting[i], leg.adjE, name + "adjusted easting");
      t(r.adjNorthing[i], leg.adjN, name + "adjusted northing");
      if (r.stationIds[i] != 3) continue;
      t(r.stationSemiMajorFt[i], loop.major, name + "ellipse major");
      t(r.stationSemiMinorFt[i], loop.minor, name + "ellipse minor");
      axes(std::remainder(r.stationEllipseAzimuthDeg[i] - loop.axis, 180.0), 0.0, name + "ellipse azimuth");
    }
    ratios(r.refStdDev, loop.reference, name + "reference factor");
    t(r.adjClosureLinear, 0.0, name + "closure after adjusting");
  }
  REPORT(t, 300);
  REPORT(ratios, 40);
  REPORT(axes, 40);
}

TEST_CASE("Hand math: 3D network adjustment from STAR*NET data", "[handmath][traverse][lsa]") {
  Tally t{1e-7};
  int n = 0;
  std::string err;
  for (const Loop& loop : Loops()) {
    ++n;
    for (const bool metric : {false, true}) {
      const std::string name = F(metric ? "loop %d metres " : "loop %d feet ", n);
      TraverseData td;
      INFO(name << err);
      REQUIRE((StarNetImport(WriteFile("net.dat", StarNet(loop, false, metric)).c_str(), td, err)));
      if (metric) TraverseConvertImportedUnits(td, 1.0);
      const double unit = metric ? 1.0 / 0.3048 : 1.0;
      ComputeTraverse(td);
      const LsaResult r = ComputeTraverseLeastSquares(td, LsaWeights{});
      INFO(r.message);
      REQUIRE(r.ok);
      REQUIRE(r.stationIds.size() == loop.legs.size() - 1);
      for (size_t i = 0; i < r.stationIds.size(); ++i) {
        // Station ids follow no order here, so match each to the nearest answer: they are tens of feet apart.
        const Shot* near = &loop.legs[0];
        auto away = [&](const Shot& s) { return std::hypot(s.netE - r.adjEasting[i] * unit, s.netN - r.adjNorthing[i] * unit); };
        for (const Shot& s : loop.legs) if (away(s) < away(*near)) near = &s;
        t(r.adjEasting[i] * unit, near->netE, name + "easting");
        t(r.adjNorthing[i] * unit, near->netN, name + "northing");
        t(r.adjElevation[i] * unit, near->netZ, name + "elevation");
      }
    }
  }
  REPORT(t, 800);
}

// A real 2024 job. The Leica total station wrote its own computed coordinates into the file as comments.
// Working back from them, it placed the first point from the first single shot (51d20'21.0") and the other two
// from the averaged sets, so only that shot is kept at the first setup, with its own prism height, which the
// sample has switched off.
TEST_CASE("Hand math: a real Leica job matches the instrument's own coordinates", "[handmath][traverse][io]") {
  std::ifstream in(std::string(GOSURVEY_TEST_DATA_DIR) + "/closed_loop_trav.fbk");
  std::string text;
  int setup = 0;
  for (std::string line; std::getline(in, line);) {
    if (line.rfind("STN ", 0) == 0) ++setup;
    const bool shot = line.rfind("F1 VA", 0) == 0 || line.rfind("F2 VA", 0) == 0;
    if (setup == 1 && shot) {
      if (line.rfind("F1 VA \"KCP3\" 9.20161", 0) != 0) continue;
      text += "PRISM 4.980\n";
    }
    text += line + "\n";
  }
  TraverseData td;
  std::string err;
  REQUIRE(FbkImport(WriteFile("leica.fbk", text).c_str(), td, err));
  ComputeTraverse(td);
  REQUIRE(td.legs.size() == 3);
  const double leica[3][3] = {{10402.8114, 32048.8746, 9.6134}, {9737.7925, 31975.0405, 14.2916}, {10289.8585, 31361.9366, 9.4798}};
  Tally t{0.0005};  // the instrument rounds each angle, distance and point, then carries the rounded values on
  for (int i = 0; i < 3; ++i) {
    t(td.legs[i].computedEasting, leica[i][0], F("point %d easting", i + 1));
    t(td.legs[i].computedNorthing, leica[i][1], F("point %d northing", i + 1));
    t(td.legs[i].computedElevation, leica[i][2], F("point %d elevation", i + 1));
  }
  REPORT(t, 9);
}

// By hand: 100 up 1.00 with a level (0.01 ft) and up 2.05 without one (0.02 ft) should reach 103, so 0.05 is
// shared 0.01^2 : 0.02^2 = 1 : 4, and the middle is 101 - 0.01 = 100.99. Trusted alike it would be 100.975.
TEST_CASE("Hand math: a level run keeps its own trust through the text and the file", "[handmath][traverse][io]") {
  const std::string dat = ".UNITS FEET\n.3D\nC 1 0 0 100 ! ! !\nC 2 0 100 101 ! ! *\nC 3 0 200 103 ! ! !\n.DELTA ON\n# the bench run\nL 1-2 1.00 'rod A\nV 2-3 2.05\n";
  const std::string text = "CTRL 1 0 0 100 ! ! !\nCTRL 2 100 0 101 ! ! *\nCTRL 3 200 0 103 ! ! !\nLEVEL 1 2 1.00\nEDIF 2 3 2.05\n";
  LsaWeights w;
  std::string err;
  const auto middle = [&](const TraverseData& td) {
    const LsaResult r = ComputeTraverseLeastSquares(td, w);
    INFO(r.message);
    CHECK(r.ok);
    for (std::size_t i = 0; i < r.stationIds.size() && i < r.adjElevation.size(); ++i)
      if (r.stationIds[i] == 2) return r.adjElevation[i];
    return 0.0;
  };
  TraverseData typed, imported, retyped, reopened;
  REQUIRE(travcmd::Parse(text, typed, w, err));
  CHECK(std::fabs(middle(typed) - 100.99) < 1e-9);
  const bool read = StarNetImport(WriteFile("level.dat", dat).c_str(), imported, err);
  INFO(err);
  REQUIRE(read);
  CHECK(std::fabs(middle(imported) - 100.99) < 1e-9);
  REQUIRE(travcmd::Parse(travcmd::Serialize(imported, w), retyped, w, err));
  CHECK(std::fabs(middle(retyped) - 100.99) < 1e-9);
  const std::string path = WriteFile("level.gstrav", "");
  REQUIRE(traverseio::Save(path, imported, w, err));
  REQUIRE(traverseio::Load(path, reopened, w, err));
  CHECK(std::fabs(middle(reopened) - 100.99) < 1e-9);
  CHECK(travcmd::Serialize(imported, w).find("rod A") != std::string::npos);
  CHECK(travcmd::Serialize(imported, w).find("the bench run") != std::string::npos);
  CHECK(travcmd::Serialize(reopened, w) == travcmd::Serialize(imported, w));  // in the same order, with every note
  const std::string metric = traverserpt::BuildReportText(typed, w, ComputeTraverseLeastSquares(typed, w), "", "m");
  CHECK(metric.find(": 0.02 m") != std::string::npos);
  CHECK(metric.find(" ft") == std::string::npos);
}

TEST_CASE("Reading the text leaves the settings it does not state", "[handmath][traverse][io]") {
  LsaWeights w;
  w.sigmaZenithSec = 3.3, w.sigmaAzimuthSec = 1.7, w.sigmaLevelFt = 0.0031, w.sigmaVertConstFt = 0.0123, w.sigmaVertPpm = 0.7;
  w.centeringInstrumentFt = 0.0049, w.centeringTargetFt = 0.0082, w.centeringVerticalFt = 0.0017;
  w.refractionCoefficient = 0.0714, w.convergenceLimit = 1e-7, w.maxIterations = 37, w.adjustmentIs3D = !w.adjustmentIs3D;
  LsaWeights now = w;
  TraverseData td;
  std::string err;
  REQUIRE(travcmd::Parse("STATION 1 0 0 0\n#ERRORS 0.333333333333 0.00656167979 1.23456\n", td, now, err));
  CHECK((now.sigmaAngleSec == 0.333333333333 && now.sigmaDistConstFt == 0.00656167979 && now.sigmaDistPpm == 1.23456));
  CHECK((now.sigmaZenithSec == 3.3 && now.sigmaAzimuthSec == 1.7 && now.sigmaLevelFt == 0.0031 && now.sigmaVertConstFt == 0.0123));
  CHECK((now.sigmaVertPpm == 0.7 && now.centeringInstrumentFt == 0.0049 && now.centeringTargetFt == 0.0082 && now.centeringVerticalFt == 0.0017));
  CHECK((now.refractionCoefficient == 0.0714 && now.convergenceLimit == 1e-7 && now.maxIterations == 37 && now.adjustmentIs3D == w.adjustmentIs3D));
}

TEST_CASE("Angles with a degree sign, and readings either side of zero", "[handmath][traverse]") {
  double deg = 0;
  REQUIRE(TraverseParseAngle("45\xC2\xB0" "30'10.5\"", &deg));
  CHECK(std::fabs(deg - (45 + 30 / 60.0 + 10.5 / 3600)) < 1e-13);
  REQUIRE(TraverseParseAngle("45d30m10.5s", &deg));
  CHECK_FALSE(TraverseParseAngle("45\xC2" "30'10\"", &deg));
  CHECK(std::fabs(std::remainder(TraverseMeanCircleDeg({359.999, 0.001, 359.998, 0.002}), 360.0)) < 1e-12);
  CHECK(std::fabs(TraverseMeanCircleDeg({10.0, 11.0}) - 10.5) < 1e-12);
}

TEST_CASE("Settings a field file cannot be read without are refused, not ignored", "[handmath][traverse][io]") {
  const Loop loop = Loops().front();
  TraverseData td;
  std::string err;
  for (const char* line : {"UNITS FOOT GRAD\n", "UNITS METER DECDEG\n", "HORIZ ANGLE LEFT\n", "VERT ANGLE NADIR\n", "SF 0.99987\n", "PRISM CONSTANT -30\n"}) {
    INFO(line);
    CHECK_FALSE(FbkImport(WriteFile("bad.fbk", Fbk(loop) + line).c_str(), td, err));
    CHECK(err.find("not supported") != std::string::npos);
  }
  for (const char* line : {"MO,AD0,UN0,SF0.99987,EO0.0,AU0\n", "MO,AD0,UN0,SF1.0,AU1\n", "MO,AD1,UN0,SF1.0,AU0\n", "MO,AD0,UN0,SF1.0,EO0.1,AU0\n"}) {
    INFO(line);
    CHECK_FALSE(Rw5Import(WriteFile("bad.rw5", line + Rw5(loop).substr(Rw5(loop).find("OC,"))).c_str(), td, err));
    CHECK(err.find("not supported") != std::string::npos);
  }
}

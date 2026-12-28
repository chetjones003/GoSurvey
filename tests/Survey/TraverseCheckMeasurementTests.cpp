// Every check a crew measures counts in the adjustment (issue #1950): return shots, ties and closing backsights on
// loops and linked traverses, and networks whose stations come without coordinates.

#include <catch2/catch_test_macros.hpp>
#include "TraverseTestApprox.hpp"

#include "GoSurvey/Survey/TraverseCalc.hpp"
#include "GoSurvey/Survey/TraverseLeastSquares.hpp"
#include <GoSurvey/IO/TraverseCommandLangPublic.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

namespace {

struct Mark { double e, n, z; };
using Marks = std::map<int, Mark>;

double Bearing(const Mark& a, const Mark& b) {
  return TraverseNormBearing(std::atan2(b.e - a.e, b.n - a.n) * 180.0 / 3.14159265358979323846);
}

/// One face-1 reading from \p a to \p b with the circle turned \p circle degrees off north; both heights are 5 ft.
/// \p curved lowers the far mark by the earth's curvature less refraction, as a real instrument sees it.
TraverseMeasSet Sight(const Mark& a, Mark b, double circle, bool curved = false) {
  if (curved) {
    const double metres = std::hypot(b.e - a.e, b.n - a.n) * 0.3048;
    b.z -= (1.0 - TraverseData{}.refractionCoeff) * metres * metres / (2.0 * kTraverseEarthRadiusM) / 0.3048;
  }
  TraverseMeasSet set;
  set.setNo = 1;
  set.hasF1 = set.f1HasZenith = set.hasF1TargetHeight = true;
  set.f1HzDec = TraverseNormBearing(Bearing(a, b) - circle);
  set.f1Sd = std::hypot(std::hypot(b.e - a.e, b.n - a.n), b.z - a.z);
  set.f1VaDec = std::acos((b.z - a.z) / set.f1Sd) * 180.0 / 3.14159265358979323846;
  set.f1TargetHeight = 5.0;
  return set;
}

/// A traverse with perfect readings through \p route. Its first backsight is a mark off the traverse, not measured to.
TraverseData Perfect(const Marks& marks, const std::vector<int>& route, bool returnShots, bool curved = false) {
  TraverseData td;
  td.applyCurvRefCorr = curved;
  td.startStationId = route.front();
  td.startEasting = marks.at(route.front()).e;
  td.startNorthing = marks.at(route.front()).n;
  td.startElevation = marks.at(route.front()).z;
  td.startBearingDeg = 210.0;
  td.hasStartBearing = true;
  td.isClosedLoop = route.front() == route.back();
  for (std::size_t k = 0; k + 1 < route.size(); ++k) {
    const Mark& at = marks.at(route[k]);
    const double circle = 17.0 * static_cast<double>(k);
    TraverseLeg leg;
    leg.stationId = route[k + 1];
    leg.hasInstrumentHeight = leg.hasBacksightCircle = true;
    leg.instrumentHeight = 5.0;
    leg.backsightCircleDeg = TraverseNormBearing((k == 0 ? td.startBearingDeg : Bearing(at, marks.at(route[k - 1]))) - circle);
    if (k > 0 && returnShots) leg.backsightRawSets.push_back(Sight(at, marks.at(route[k - 1]), circle, curved));
    leg.rawSets.push_back(Sight(at, marks.at(route[k + 1]), circle, curved));
    ReduceLegFromSets(leg);
    td.legs.push_back(leg);
  }
  for (const auto& [id, mark] : marks) TraverseSetStationName(td, id, "P" + std::to_string(id));
  ComputeTraverse(td);
  return td;
}

/// A side shot from the setup on leg \p k to \p to, numbered \p id.
void AddSide(TraverseData& td, const Marks& marks, std::size_t k, int to, int id) {
  const int at = k == 0 ? td.startStationId : td.legs[k - 1].stationId;
  TraverseSideShot shot;
  shot.atStationId = at;
  shot.stationId = id;
  shot.hasInstrumentHeight = shot.hasBacksightCircle = true;
  shot.instrumentHeight = 5.0;
  shot.backsightCircleDeg = td.legs[k].backsightCircleDeg;
  shot.rawSets.push_back(Sight(marks.at(at), marks.at(to), 17.0 * static_cast<double>(k)));
  ReduceSideShotFromSets(shot);
  td.sideShots.push_back(shot);
  TraverseSetStationName(td, id, "P" + std::to_string(to));
  ComputeTraverse(td);
}

void CheckMarks(const LsaResult& r, const Marks& marks, double margin, bool elevations = false) {
  for (std::size_t i = 0; i < r.stationIds.size(); ++i) {
    INFO("station " << r.stationIds[i]);
    const Mark& mark = marks.at(r.stationIds[i]);
    CHECK(r.adjEasting[i] == Approx(mark.e).margin(margin));
    CHECK(r.adjNorthing[i] == Approx(mark.n).margin(margin));
    if (elevations) CHECK(r.adjElevation[i] == Approx(mark.z).margin(margin));
  }
}

int Flagged(const LsaResult& r) {
  return static_cast<int>(std::count_if(r.measResiduals.begin(), r.measResiduals.end(), [](const auto& m) { return m.flagged; }));
}

const LsaMeasResidual& Worst(const LsaResult& r) {
  return *std::max_element(r.measResiduals.begin(), r.measResiduals.end(),
      [](const auto& a, const auto& b) { return std::abs(a.stdResidual) < std::abs(b.stdResidual); });
}

const Marks kBlock = {{1, {5000, 5000, 100}}, {2, {5030, 5410, 104}}, {3, {5390, 5450, 97}}, {4, {5440, 5020, 91}}, {9, {5210, 5230, 120}}};
const std::vector<int> kLoop = {1, 2, 3, 4, 1};

LsaResult Network(const std::string& commands, TraverseData& td) {
  LsaWeights weights;
  std::string error;
  const bool parsed = travcmd::Parse(commands, td, weights, error);
  INFO(error);
  REQUIRE(parsed);
  return ComputeTraverseLeastSquares(td, weights);
}

std::string Num(double value) { return std::to_string(value); }
std::string Dist(int a, int b, const Marks& m) {
  return "DIST " + std::to_string(a) + " " + std::to_string(b) + " " + Num(std::hypot(m.at(b).e - m.at(a).e, m.at(b).n - m.at(a).n)) + "\n";
}
std::string Angle(int at, int from, int to, const Marks& m) {
  return "ANGLE " + std::to_string(at) + " " + std::to_string(from) + " " + std::to_string(to) + " " +
         Num(TraverseNormBearing(Bearing(m.at(at), m.at(to)) - Bearing(m.at(at), m.at(from)))) + "\n";
}
std::string Control(int id, const Marks& m) {
  return "CTRL " + std::to_string(id) + " " + Num(m.at(id).e) + " " + Num(m.at(id).n) + "\n";
}

}  // namespace

TEST_CASE("A loop counts its return shots as checks", "[traverse][lsa][issue1950]") {
  const LsaResult plain = ComputeTraverseLeastSquares(Perfect(kBlock, kLoop, false), LsaWeights{});
  REQUIRE(plain.ok);
  CHECK(plain.redundancy == 2);

  TraverseData td = Perfect(kBlock, kLoop, true);
  const LsaResult r = ComputeTraverseLeastSquares(td, LsaWeights{});
  INFO(r.message);
  REQUIRE(r.ok);
  // 7 distances + 6 directions + the azimuth, less 3 stations' coordinates and 3 circle orientations.
  CHECK(r.observations == 14);
  CHECK(r.redundancy == 5);
  CheckMarks(r, kBlock, 1e-5);
  CHECK(Flagged(r) == 0);
  CHECK(AnalyzeBracedTraverse(td).reciprocalBacksightCount == 3);

  // A half-foot bust in one return shot leaves the leg chain closing perfectly, so only the return shot can show it.
  td.legs[2].backsightRawSets[0].f1Sd += 0.5;
  const LsaResult bust = ComputeTraverseLeastSquares(td, LsaWeights{});
  REQUIRE(bust.ok);
  CHECK(Flagged(bust) > 0);
  CHECK_FALSE(bust.chiSquare.passed);
  CHECK(Worst(bust).kind == LsaMeasKind::Distance);
  CHECK(Worst(bust).fromStationId == 3);
  CHECK(Worst(bust).toStationId == 2);
}

TEST_CASE("A linked traverse averages its return shots, by hand", "[traverse][lsa][issue1950]") {
  // Straight up a line held at 0 and 200, all level: 100.02 out, 100.05 back, 100.02 on.
  // y minimises (y-100.02)^2 + (y-100.05)^2 + (200-y-100.02)^2, so y = 300.05 / 3.
  TraverseData td = Perfect({{1, {0, 0, 0}}, {2, {0, 100, 0}}, {3, {0, 200, 0}}}, {1, 2, 3}, true);
  td.legs[0].rawSets[0].f1Sd = 100.02;
  td.legs[1].backsightRawSets[0].f1Sd = 100.05;
  td.legs[1].rawSets[0].f1Sd = 100.02;
  for (TraverseLeg& leg : td.legs) ReduceLegFromSets(leg);
  td.hasEndCoordinates = true;
  td.endEasting = 0.0;
  td.endNorthing = 200.0;
  ComputeTraverse(td);
  LsaWeights w;
  w.sigmaDistPpm = 0.0;
  const LsaResult r = ComputeTraverseLeastSquares(td, w);
  INFO(r.message);
  REQUIRE(r.ok);
  CHECK(r.redundancy == 3);
  REQUIRE(r.stationIds == std::vector<int>{2});
  CHECK(r.adjEasting[0] == Approx(0.0).margin(1e-9));
  CHECK(r.adjNorthing[0] == Approx(300.05 / 3.0).margin(1e-9));
  // The squares sum to 0.0033333^2 + 0.0333333^2 + 0.0366667^2 over 0.02^2 and three spare measurements.
  CHECK(r.refStdDev == Approx(std::sqrt((0.01 * 0.01 + 0.1 * 0.1 + 0.11 * 0.11) / 9.0 / (0.02 * 0.02) / 3.0)).epsilon(1e-6));
}

TEST_CASE("Ties across a loop count, and shots that only share a description do not", "[traverse][lsa][issue1950]") {
  TraverseData td = Perfect(kBlock, kLoop, false);
  AddSide(td, kBlock, 0, 9, 109);
  AddSide(td, kBlock, 2, 9, 209);
  AddSide(td, kBlock, 1, 4, 104);
  const TraverseBracedInfo info = AnalyzeBracedTraverse(td);
  CHECK(info.braceStationCount == 1);
  CHECK(info.crossTieCount == 1);
  CHECK(TraverseCheckSummary(info) == "1 tie point, 1 cross tie");
  const LsaResult r = ComputeTraverseLeastSquares(td, LsaWeights{});
  INFO(r.message);
  REQUIRE(r.ok);
  Marks marks = kBlock;
  marks[109] = marks[9];
  CheckMarks(r, marks, 1e-5);
  CHECK(r.stationIds.size() == 4);

  TraverseData trees = Perfect(kBlock, kLoop, false);
  AddSide(trees, kBlock, 0, 9, 301);
  AddSide(trees, kBlock, 2, 9, 302);
  trees.stationNames.clear();
  for (TraverseSideShot& shot : trees.sideShots) shot.description = "TREE";
  CHECK_FALSE(AnalyzeBracedTraverse(trees).canAdjustAsNetwork);
  CHECK(ComputeTraverseLeastSquares(trees, LsaWeights{}).redundancy == 2);
}

TEST_CASE("A first backsight on the last loop station checks the starting angle", "[traverse][lsa][issue1950]") {
  TraverseData td = Perfect(kBlock, kLoop, true);
  td.startBearingDeg = Bearing(kBlock.at(1), kBlock.at(4));
  td.legs[0].backsightCircleDeg = td.startBearingDeg;
  td.legs[0].rawSets[0].f1HzDec += 90.0 / 3600.0;  // a 90" bust in the first angle
  ReduceLegFromSets(td.legs[0]);
  ComputeTraverse(td);
  // Without the backsight's name the bust just swings the whole loop, unseen.
  const LsaResult blind = ComputeTraverseLeastSquares(td, LsaWeights{});
  REQUIRE(blind.ok);
  CHECK(Flagged(blind) == 0);
  td.legs[0].backsightStationId = 4;
  CHECK(AnalyzeBracedTraverse(td).closesOnFirstBacksight);
  const LsaResult seen = ComputeTraverseLeastSquares(td, LsaWeights{});
  REQUIRE(seen.ok);
  CHECK(seen.redundancy == blind.redundancy + 1);
  CHECK(Flagged(seen) > 0);
}

TEST_CASE("A second setup on a station keeps its own backsight", "[traverse][lsa][issue1950]") {
  // After closing, the crew sets up on 1 again with the circle at 17 on station 4, and shoots stations 2 and 3.
  TraverseData td = Perfect(kBlock, kLoop, true);
  td.legs[0].backsightCircleDeg = 17.0;  // the same circle as the first setup, which was on an outside mark
  td.legs[0].rawSets[0] = Sight(kBlock.at(1), kBlock.at(2), td.startBearingDeg - 17.0);
  ReduceLegFromSets(td.legs[0]);
  const double circle = Bearing(kBlock.at(1), kBlock.at(4)) - 17.0;
  for (const int to : {2, 3}) {
    TraverseSideShot shot;
    shot.atStationId = 1;
    shot.stationId = 200 + to;
    shot.backsightStationId = 4;
    shot.hasInstrumentHeight = shot.hasBacksightCircle = true;
    shot.instrumentHeight = 5.0;
    shot.backsightCircleDeg = 17.0;
    shot.rawSets.push_back(Sight(kBlock.at(1), kBlock.at(to), circle));
    ReduceSideShotFromSets(shot);
    td.sideShots.push_back(shot);
    TraverseSetStationName(td, shot.stationId, "P" + std::to_string(to));
  }
  ComputeTraverse(td);
  CHECK(td.sideShots[0].computedEasting == Approx(kBlock.at(2).e).margin(1e-6));
  CHECK(td.sideShots[0].computedNorthing == Approx(kBlock.at(2).n).margin(1e-6));
  const LsaResult r = ComputeTraverseLeastSquares(td, LsaWeights{});
  INFO(r.message);
  REQUIRE(r.ok);
  CHECK(Flagged(r) == 0);
  CHECK(r.redundancy == 5 + 2 + 3 - 1);  // two distances and three directions more, one circle orientation more
  CheckMarks(r, kBlock, 1e-5);
}

TEST_CASE("A single shot onto the measured backsight mark is a tie", "[traverse][lsa][issue1950]") {
  Marks marks = kBlock;
  marks[8] = {5000 + 300 * std::sin(210.0 * 3.14159265358979323846 / 180), 5000 + 300 * std::cos(210.0 * 3.14159265358979323846 / 180), 100};
  TraverseData td = Perfect(marks, kLoop, false);
  td.legs[0].backsightStationId = 8;
  td.legs[0].backsightRawSets.push_back(Sight(marks.at(1), marks.at(8), 0.0));
  ReduceLegFromSets(td.legs[0]);
  AddSide(td, marks, 1, 8, 108);
  CHECK(AnalyzeBracedTraverse(td).braceStationCount == 1);
  LsaResult r = ComputeTraverseLeastSquares(td, LsaWeights{});
  INFO(r.message);
  REQUIRE(r.ok);
  CheckMarks(r, marks, 1e-5);
  // Sighted for direction only, the mark still needs two shots, and they join the backsight rather than a second mark.
  td.legs[0].backsightRawSets.clear();
  ComputeTraverse(td);
  CHECK_FALSE(AnalyzeBracedTraverse(td).canAdjustAsNetwork);
  AddSide(td, marks, 2, 8, 208);
  r = ComputeTraverseLeastSquares(td, LsaWeights{});
  REQUIRE(r.ok);
  CHECK(r.stationIds.size() == 4);
  CHECK(Flagged(r) == 0);
}

TEST_CASE("A tie typed with an elevation angle uses its level distance", "[traverse][lsa][issue1950]") {
  TraverseData td = Perfect(kBlock, kLoop, false);
  AddSide(td, kBlock, 1, 4, 104);
  TraverseSideShot& shot = td.sideShots[0];
  shot.vertAngleDeg = 90.0 - shot.vertAngleDeg;
  shot.isZenithAngle = false;
  shot.rawSets.clear();
  ComputeTraverse(td);
  const LsaResult r = ComputeTraverseLeastSquares(td, LsaWeights{});
  REQUIRE(r.ok);
  CheckMarks(r, kBlock, 1e-5);
}

TEST_CASE("A start bearing onto the known end point does not fight the two coordinates", "[traverse][lsa][issue1950]") {
  TraverseData td = Perfect(kBlock, {1, 2, 3, 4}, true);
  td.hasEndCoordinates = true;
  td.endEasting = kBlock.at(4).e;
  td.endNorthing = kBlock.at(4).n;
  td.endElevation = kBlock.at(4).z;
  td.legs[0].backsightStationId = 4;
  td.startBearingDeg = Bearing(kBlock.at(1), kBlock.at(4));
  td.legs[0].backsightCircleDeg = td.startBearingDeg;
  td.startBearingDeg += 3.0 / 3600.0;
  ComputeTraverse(td);
  const LsaResult r = ComputeTraverseLeastSquares(td, LsaWeights{});
  INFO(r.message);
  REQUIRE(r.ok);
  CHECK(Flagged(r) == 0);
  CheckMarks(r, kBlock, 1e-4);
}

TEST_CASE("A loop with return shots adjusts elevations too", "[traverse][lsa][issue1950]") {
  TraverseData td = Perfect(kBlock, kLoop, true);
  LsaWeights w;
  w.adjustmentIs3D = true;
  LsaResult r = ComputeTraverseLeastSquares(td, w);
  INFO(r.message);
  REQUIRE(r.ok);
  CheckMarks(r, kBlock, 1e-5, true);

  // Curvature and refraction come off once, not again in the adjustment.
  Marks far = kBlock;
  for (auto& [id, mark] : far) mark = {mark.e * 10.0, mark.n * 10.0, mark.z};
  r = ComputeTraverseLeastSquares(Perfect(far, kLoop, true, true), w);
  REQUIRE(r.ok);
  CheckMarks(r, far, 1e-3, true);

  // A leg with no rod height still carries its rise.
  td.legs[1].rawSets[0].hasF1TargetHeight = false;
  td.legs[1].hasTargetHeight = true;
  td.legs[1].targetHeight = 5.0;
  ReduceLegFromSets(td.legs[1]);
  ComputeTraverse(td);
  r = ComputeTraverseLeastSquares(td, w);
  REQUIRE(r.ok);
  CheckMarks(r, kBlock, 1e-5, true);
}

TEST_CASE("A leg's own standard errors hold when the traverse is adjusted from raw readings", "[traverse][lsa][issue1950]") {
  TraverseData td = Perfect(kBlock, kLoop, true);
  td.legs[1].hasTsWeights = true;
  td.legs[1].tsWeights.sigmaAngleSec = 2.0;
  td.legs[1].tsWeights.sigmaDistConstFt = 0.004;
  td.legs[1].tsWeights.sigmaDistPpm = 0.0;
  LsaWeights w;
  w.centeringTargetFt = 0.003;
  const LsaResult r = ComputeTraverseLeastSquares(td, w);
  REQUIRE(r.ok);
  int found = 0;
  for (const LsaMeasResidual& row : r.measResiduals)
    if (row.kind == LsaMeasKind::Distance && row.fromStationId == 2) {
      CHECK(row.stdError == Approx(0.005).margin(1e-9));  // 0.004 and 0.003 combined
      ++found;
    }
  CHECK(found == 2);

  // A leg's own prism error stands in place of the project's, even when it is the smaller.
  td.legs[1].hasTsWeights = false;
  td.legs[1].hasPrismError = true;
  td.legs[1].prismError = 0.001;
  w.sigmaDistConstFt = 0.004;
  w.sigmaDistPpm = 0.0;
  const LsaResult own = ComputeTraverseLeastSquares(td, w);
  REQUIRE(own.ok);
  for (const LsaMeasResidual& row : own.measResiduals)
    if (row.kind == LsaMeasKind::Distance && row.fromStationId == 2)
      CHECK(row.stdError == Approx(row.toStationId == 3 ? std::hypot(0.004, 0.001) : 0.005).margin(1e-9));
}

TEST_CASE("Return shots are named as left out when GPS vectors are used", "[traverse][lsa][issue1950]") {
  TraverseData td = Perfect(kBlock, kLoop, true);
  TraverseGpsVector vector;
  vector.fromStationId = 1;
  vector.toStationId = 3;
  vector.computed = vector.hasCovariance = true;
  vector.computedDeltaEastFt = 390.0;
  vector.computedDeltaNorthFt = 450.0;
  vector.computedDeltaUpFt = -3.0;
  vector.varXM2 = vector.varYM2 = vector.varZM2 = 1e-4;
  td.gpsVectors.push_back(vector);
  const LsaResult r = ComputeTraverseLeastSquares(td, LsaWeights{});
  INFO(r.message);
  REQUIRE(r.ok);
  CHECK(r.usedGpsVectors);
  CHECK(r.message.find("left out") != std::string::npos);
  CHECK(TraverseCheckSummary(AnalyzeBracedTraverse(td)).find("left out") != std::string::npos);
}

TEST_CASE("A network works out its own starting coordinates", "[traverse][lsa][issue1950]") {
  const Marks m = {{1, {1000, 1000, 0}}, {2, {1500, 1040, 0}}, {3, {1460, 1520, 0}}, {4, {980, 1450, 0}}, {5, {1210, 1230, 0}}};
  TraverseData td;
  SECTION("by angle and distance") {
    const LsaResult r = Network(Control(1, m) + Control(2, m) + Angle(2, 1, 3, m) + Dist(2, 3, m) + Angle(3, 2, 4, m) +
                                Dist(3, 4, m) + Dist(4, 1, m), td);
    INFO(r.message);
    REQUIRE(r.ok);
    CHECK(r.stationIds.size() == 2);
    CheckMarks(r, m, 1e-3);
  }
  SECTION("by crossing two sight lines") {
    const LsaResult r = Network(Control(1, m) + Control(2, m) + Angle(1, 2, 5, m) + Angle(2, 1, 5, m) + Angle(5, 1, 2, m), td);
    INFO(r.message);
    REQUIRE(r.ok);
    CheckMarks(r, m, 1e-3);
  }
  SECTION("by two distances and the angle between them") {
    for (const int id : {3, 5}) {
      TraverseData one;
      const LsaResult r = Network(Control(1, m) + Control(2, m) + Dist(id, 1, m) + Dist(id, 2, m) + Angle(id, 1, 2, m), one);
      INFO(r.message);
      REQUIRE(r.ok);
      CheckMarks(r, m, 1e-3);
    }
  }
  SECTION("by resection") {
    const LsaResult r = Network(Control(1, m) + Control(2, m) + Control(3, m) + Control(4, m) + Angle(5, 1, 2, m) +
                                Angle(5, 2, 3, m) + Angle(5, 3, 4, m), td);
    INFO(r.message);
    REQUIRE(r.ok);
    CHECK(r.stationIds == std::vector<int>{5});
    CheckMarks(r, m, 1e-3);
  }
  SECTION("by resection when the first two marks are in line with the instrument") {
    const Marks line = {{1, {0, 1000, 0}}, {2, {0, -1000, 0}}, {3, {1000, 0, 0}}, {4, {700, 900, 0}}, {5, {0, 0, 0}}};
    const LsaResult r = Network(Control(1, line) + Control(2, line) + Control(3, line) + Control(4, line) +
                                Angle(5, 1, 2, line) + Angle(5, 1, 3, line) + Angle(5, 1, 4, line), td);
    INFO(r.message);
    REQUIRE(r.ok);
    CheckMarks(r, line, 1e-3);
  }
  SECTION("by swinging a chain with no starting direction between two control points") {
    const LsaResult r = Network(Control(1, m) + Control(3, m) + Dist(1, 5, m) + Dist(5, 2, m) + Dist(2, 3, m) +
                                Angle(5, 1, 2, m) + Angle(2, 5, 3, m), td);
    INFO(r.message);
    REQUIRE(r.ok);
    CheckMarks(r, m, 1e-3);
  }
  SECTION("and names the stations nothing ties to") {
    td = {};
    LsaWeights weights;
    std::string error;
    REQUIRE(travcmd::Parse(Control(1, m) + Control(2, m) + Dist(1, 2, m) + Angle(1, 2, 3, m) + Dist(4, 5, m), td, weights, error));
    TraverseSetStationName(td, 4, "MH-4");
    const LsaResult r = ComputeTraverseLeastSquares(td, weights);
    CHECK_FALSE(r.ok);
    CHECK(r.message.find("station 3, station MH-4 and station 5") != std::string::npos);
  }
}

TEST_CASE("A network carries elevations to stations without one, and names those it cannot reach", "[traverse][lsa][issue1950]") {
  // Station 2 stands 40 ft above station 1 at 100 ft: too steep to start from zero.
  const std::string plan = "CTRL 1 0 0 1000 ! ! !\nCTRL 2 100 0\nCTRL 3 100 100\nDIST 1 2 100\nDIST 2 3 100\n";
  LsaWeights w;
  TraverseData td;
  const LsaResult r = Network(plan + "ZENITH 1 2 68.198590513648\nZENITH 2 1 111.801409486352\nEDIF 2 3 5\nEDIF 1 3 45\n", td);
  INFO(r.message);
  REQUIRE(r.ok);
  std::map<int, double> up;
  for (std::size_t i = 0; i < r.stationIds.size(); ++i) up[r.stationIds[i]] = r.adjElevation[i];
  CHECK(up[2] == Approx(1040.0).margin(0.01));
  CHECK(up[3] == Approx(1045.0).margin(0.01));

  // Control with elevations, and nothing vertical measured: positions only.
  TraverseData flat;
  const LsaResult level = Network("CTRL 1 0 0 100 ! ! !\nCTRL 2 100 0 120 ! ! !\nDIST 1 3 100\nDIST 2 3 141.4213562\nANGLE 1 3 2 90\n", flat);
  INFO(level.message);
  REQUIRE(level.ok);
  REQUIRE(level.stationIds == std::vector<int>{3});
  CHECK(level.adjNorthing[0] == Approx(100.0).margin(1e-3));
  CHECK(level.message.find("No elevation was measured to station 3") != std::string::npos);

  // Weighted control is what the elevations hang on when nothing is fixed.
  TraverseData soft;
  const LsaResult hung = Network("CTRL 1 0 0\nCTRL 2 1000 0 500 ! ! 0.05\nDIST 1 2 1000\nEDIF 1 2 10\nEDIF 2 1 -10\n", soft);
  INFO(hung.message);
  REQUIRE(hung.ok);
  for (std::size_t i = 0; i < hung.stationIds.size(); ++i)
    CHECK(hung.adjElevation[i] == Approx(hung.stationIds[i] == 1 ? 490.0 : 500.0).margin(1e-3));

  TraverseData loose;
  const LsaResult missing = Network(plan + "ZENITH 1 2 68.198590513648\nEDIF 3 4 5\nDIST 3 4 50\nAZIMUTH 3 4 0\n", loose);
  CHECK_FALSE(missing.ok);
  CHECK(missing.message.find("station 3") != std::string::npos);
}

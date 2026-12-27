#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <GoSurvey/IO/Rw5RawObsImport.hpp>
#include <GoSurvey/Survey/RawObservations.hpp>

#include <cmath>
#include <string>

using Catch::Approx;
namespace rawobs = GoSurvey::Survey::rawobs;
namespace rawio = GoSurvey::IO::rawobs;

namespace {

constexpr const char* kTopoFixtureRw5 =
    "JB,NMTOPO_TEST,DT12-26-2026,TM08:00:00\n"
    "MO,AD0,UN0,SF1.00000000,EC0,EO0.0,AU0\n"
    "SP,PN100,N 1000.000,E 2000.000,EL100.000,--CTRL\n"
    "SP,PN101,N 1200.000,E 2000.000,EL100.000,--CTRL\n"
    "OC,OP100,N 1000.000,E 2000.000,EL100.000\n"
    "BK,OP100,BP101,BS0.0000,BC0.0000\n"
    "LS,HI5.000,HR6.500\n"
    "SS,OP100,FP201,AR90.0000,ZE90.0000,SD100.000,--EP1 BEG\n"
    "SS,OP100,FP202,AR0.0000,ZE90.0000,SD50.000,--EP1 END\n"
    "TR,OP100,FP102,AR90.0000,ZE90.0000,SD200.000,--CTRL\n"
    "OC,OP102\n"
    "BK,OP102,BP100,BC0.0000\n"
    "LS,HI5.400,HR6.500\n"
    "SS,OP102,FP300,AR180.0000,ZE90.0000,SD40.000,--TBC1 BEG\n"
    "SS,OP102,FP301,AR180.0000,ZE90.0000,SD80.000,--TBC1 END\n"
    "LS,HR2.000\n"
    "GS,PN400,N 1050.000,E 2050.000,EL103.250,--MH\n";

const rawobs::RawShot* FindShot(const rawobs::RawObservationBook& book, int pointId) {
  for (const auto& sh : book.shots) {
    if (sh.pointId == pointId) return &sh;
  }
  return nullptr;
}

rawobs::RawShot* FindShotMut(rawobs::RawObservationBook& book, int pointId) {
  for (auto& sh : book.shots) {
    if (sh.pointId == pointId) return &sh;
  }
  return nullptr;
}

}  // namespace

TEST_CASE("RawObservations: RW5 reduction, rod-height edit, setup HI propagation, and untouched shot invariance",
          "[f2f][rawobs][issue1861]") {
  rawobs::RawObservationBook book;
  std::string err;
  REQUIRE(rawio::ImportRw5RawObservationsText(kTopoFixtureRw5, "topo_test.rw5", 0.3048, &book, &err));
  CHECK(err.empty());
  REQUIRE(book.setups.size() == 2);
  REQUIRE(book.shots.size() == 6);

  // Verify exact initial reduced coordinates:
  // Setup 1 at (E=2000, N=1000, Z=100), BS Az=0 (North), HI=5.0, HR=6.5 => dZ = 5.0 - 6.5 = -1.5.
  const auto* p201 = FindShot(book, 201);
  const auto* p202 = FindShot(book, 202);
  const auto* p102 = FindShot(book, 102);
  const auto* p300 = FindShot(book, 300);
  const auto* p301 = FindShot(book, 301);
  const auto* p400 = FindShot(book, 400);
  REQUIRE(p201);
  REQUIRE(p202);
  REQUIRE(p102);
  REQUIRE(p300);
  REQUIRE(p301);
  REQUIRE(p400);

  CHECK(p201->computedEasting == Approx(2100.0).margin(1e-9));
  CHECK(p201->computedNorthing == Approx(1000.0).margin(1e-9));
  CHECK(p201->computedElevation == Approx(98.5).margin(1e-9));
  CHECK(p201->rawCode == "EP1 BEG");

  CHECK(p202->computedEasting == Approx(2000.0).margin(1e-9));
  CHECK(p202->computedNorthing == Approx(1050.0).margin(1e-9));
  CHECK(p202->computedElevation == Approx(98.5).margin(1e-9));

  // TR to 102: East 200 -> (E=2200, N=1000, Z=98.5).
  CHECK(p102->kind == rawobs::RawRecordKind::TraverseLeg);
  CHECK(p102->computedEasting == Approx(2200.0).margin(1e-9));
  CHECK(p102->computedNorthing == Approx(1000.0).margin(1e-9));
  CHECK(p102->computedElevation == Approx(98.5).margin(1e-9));

  // Setup 2 at 102 (E=2200, N=1000, Z=98.5), BS=100 (due West, Az=270), AR=180 => East (Az=90),
  // HI=5.4, HR=6.5 => dZ = 5.4 - 6.5 = -1.1 => Z = 97.4.
  CHECK(book.setups[1].instrumentHeight == Approx(5.4).margin(1e-9));
  CHECK(p300->computedEasting == Approx(2240.0).margin(1e-9));
  CHECK(p300->computedNorthing == Approx(1000.0).margin(1e-9));
  CHECK(p300->computedElevation == Approx(97.4).margin(1e-9));
  CHECK(p301->computedEasting == Approx(2280.0).margin(1e-9));
  CHECK(p301->computedNorthing == Approx(1000.0).margin(1e-9));
  CHECK(p301->computedElevation == Approx(97.4).margin(1e-9));

  // GNSS shot 400 at HR=2.0:
  CHECK(p400->kind == rawobs::RawRecordKind::GnssShot);
  CHECK(p400->computedElevation == Approx(103.25).margin(1e-9));

  // 1) Change ONE shot's rod height (Pt 300: 6.5 -> 2.0 => +4.50 ft). Verify exact delta and untouched shots stay exact.
  FindShotMut(book, 300)->rodHeight = 2.0;
  rawobs::ReduceRawObservations(book);
  CHECK(FindShot(book, 300)->computedElevation == Approx(101.9).margin(1e-9));
  CHECK(FindShot(book, 300)->computedEasting == Approx(2240.0).margin(1e-9));
  CHECK(FindShot(book, 300)->computedNorthing == Approx(1000.0).margin(1e-9));
  CHECK(FindShot(book, 301)->computedElevation == Approx(97.4).margin(1e-12));
  CHECK(FindShot(book, 201)->computedElevation == Approx(98.5).margin(1e-12));
  CHECK(FindShot(book, 202)->computedElevation == Approx(98.5).margin(1e-12));
  CHECK(FindShot(book, 400)->computedElevation == Approx(103.25).margin(1e-12));

  // 2) Change GNSS shot 400 rod height (2.0 -> 6.0 => -4.00 ft).
  FindShotMut(book, 400)->rodHeight = 6.0;
  rawobs::ReduceRawObservations(book);
  CHECK(FindShot(book, 400)->computedElevation == Approx(99.25).margin(1e-9));

  // 3) Change Setup 1 HI (5.0 -> 5.75 => +0.75 ft): propagates to Pt 201, 202, TR 102, AND downstream Setup 2 (300, 301)!
  book.setups[0].instrumentHeight = 5.75;
  rawobs::ReduceRawObservations(book);
  CHECK(FindShot(book, 201)->computedElevation == Approx(99.25).margin(1e-9));
  CHECK(FindShot(book, 202)->computedElevation == Approx(99.25).margin(1e-9));
  CHECK(FindShot(book, 102)->computedElevation == Approx(99.25).margin(1e-9));
  CHECK(FindShot(book, 300)->computedElevation == Approx(102.65).margin(1e-9));
  CHECK(FindShot(book, 301)->computedElevation == Approx(98.15).margin(1e-9));
  // Standalone GNSS shot 400 is completely unaffected by total-station Setup 1 HI.
  CHECK(FindShot(book, 400)->computedElevation == Approx(99.25).margin(1e-12));
}

TEST_CASE("RawObservations: pure radial topo RW5 (no TR records) and metric MO unit conversion",
          "[f2f][rawobs][issue1861]") {
  const std::string metricRw5 =
      "MO,AD0,UN1,SF1.00000000,EC0,EO0.0,AU0\n"
      "OC,OP1,N 100.000,E 200.000,EL50.000\n"
      "BK,OP1,BP2,BS90.0000,BC0.0000\n"
      "LS,HI1.500,HR2.000\n"
      "SS,OP1,FP10,AR0.0000,ZE90.0000,SD10.000,--EP1 BEG\n";
  rawobs::RawObservationBook book;
  std::string err;
  // Target drawing units = meters (1.0 m/unit).
  REQUIRE(rawio::ImportRw5RawObservationsText(metricRw5, "metric.rw5", 1.0, &book, &err));
  REQUIRE(book.shots.size() == 1);
  CHECK(book.shots[0].computedEasting == Approx(210.0).margin(1e-9));
  CHECK(book.shots[0].computedNorthing == Approx(100.0).margin(1e-9));
  CHECK(book.shots[0].computedElevation == Approx(49.5).margin(1e-9));
}

TEST_CASE("RawObservations: PR #1947 boundary regressions (ID reservation, OC without EL, SS/GS station dependency, height-distinct repeats, SD missing VA)",
          "[f2f][rawobs][issue1861]") {
  // 1) Named station "BASE" before numeric point "1" must NOT steal ID 1 from FP1.
  const std::string idRw5 =
      "MO,AD0,UN0,SF1.00000000,EC0,EO0.0,AU0\n"
      "SP,PNBASE,N 1000.0,E 2000.0,EL100.0,--CTRL\n"
      "OC,OPBASE,N 1000.0,E 2000.0\n"  // Repeats N/E WITHOUT EL -> must retain SP elevation 100.0!
      "BK,OPBASE,BPBS,BS0.0000,BC0.0000\n"
      "LS,HI5.000,HR5.000\n"
      "SS,OPBASE,FP1,AR90.0000,ZE90.0000,SD100.000,--EP1 BEG\n"
      "LS,HR2.000\n"
      // Re-shot FP1 at different HR=2.0 -> must NOT be height-blindly averaged into HR=5.0 shot!
      "SS,OPBASE,FP1,AR90.0000,ZE90.0000,SD100.000,--EP1 BEG\n"
      // Later setup occupies station "1" established via SS -> must inherit live reduced coords!
      "OC,OP1\n"
      "BK,OP1,BPBASE,BC0.0000\n"
      "LS,HI5.000,HR5.000\n"
      "SS,OP1,FP2,AR180.0000,ZE90.0000,SD50.000,--EP1 END\n";
  rawobs::RawObservationBook book;
  std::string err;
  REQUIRE(rawio::ImportRw5RawObservationsText(idRw5, "id_test.rw5", 0.3048, &book, &err));
  CHECK(book.setups[0].occupiedPointId != 1);
  REQUIRE(book.shots.size() == 3);
  CHECK(book.shots[0].pointId == 1);
  CHECK(book.shots[0].rodHeight == Approx(5.0));
  CHECK(book.shots[0].computedElevation == Approx(100.0).margin(1e-9));  // SP elevation 100 retained!
  CHECK(book.shots[1].pointId == 1);
  CHECK(book.shots[1].rodHeight == Approx(2.0));
  CHECK(book.shots[1].computedElevation == Approx(103.0).margin(1e-9));
  CHECK(book.shots[2].pointId == 2);
  CHECK(book.shots[2].computedEasting == Approx(2150.0).margin(1e-9));
  CHECK(book.shots[2].computedElevation == Approx(103.0).margin(1e-9));

  // 2) SS with SD and missing ZE/VA fails loudly instead of silently dropping shots.
  const std::string badSdRw5 =
      "OC,OP1,N 1000.0,E 2000.0,EL100.0\n"
      "BK,OP1,BP2,BS0.0000,BC0.0000\n"
      "SS,OP1,FP3,AR90.0000,SD50.000,--EP1\n";
  rawobs::RawObservationBook badBook;
  std::string badErr;
  CHECK_FALSE(rawio::ImportRw5RawObservationsText(badSdRw5, "bad.rw5", 0.3048, &badBook, &badErr));
  CHECK_FALSE(badErr.empty());
}

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <GoSurvey/Survey/FieldPhotos.hpp>
#include <GoSurvey/Survey/FieldReplay.hpp>
#include <GoSurvey/Survey/FieldReview.hpp>
#include <GoSurvey/Survey/FieldToFinish.hpp>

#include <cmath>
#include <unordered_set>

using namespace GoSurvey::Survey::f2f;

namespace {

SurveyPoint MakePoint(int id, double x, double y, double z, const char* rawDesc, const char* desc = "") {
  SurveyPoint p;
  p.id = id;
  p.easting = x;
  p.northing = y;
  p.elevation = z;
  p.rawDescription = rawDesc;
  p.description = desc[0] != '\0' ? desc : rawDesc;
  return p;
}

}  // namespace

TEST_CASE("F2F default library contains core survey codes", "[f2f][survey]") {
  const FieldCodeLibrary lib = DefaultFieldCodeLibrary();
  REQUIRE(!lib.entries.empty());

  const FieldCodeEntry* ep = lib.Find("ep");
  REQUIRE(ep != nullptr);
  CHECK(ep->kind == FeatureKind::Line);
  CHECK(ep->breakline);
  CHECK(ep->connect3d);
  CHECK(ep->layer == "V-ROAD-EDGE");

  const FieldCodeEntry* fnc = lib.Find("FNC");
  REQUIRE(fnc != nullptr);
  CHECK(fnc->kind == FeatureKind::Line);
  CHECK_FALSE(fnc->breakline);

  const FieldCodeEntry* mh = lib.Find("MH");
  REQUIRE(mh != nullptr);
  CHECK(mh->kind == FeatureKind::Point);
  CHECK_FALSE(mh->breakline);
}

TEST_CASE("F2F parser handles suffix, prefix, string numbers, multi-code and notes", "[f2f][survey]") {
  const FieldCodeLibrary lib = DefaultFieldCodeLibrary();

  SECTION("Suffix control codes with string numbers") {
    const auto a = ParseFieldRawDescription("ep1 beg pc", lib);
    REQUIRE(a.size() == 1);
    CHECK(a[0].code == "EP");
    CHECK(a[0].stringNumber == "1");
    CHECK(a[0].begin);
    CHECK(a[0].beginCurve);
    CHECK_FALSE(a[0].end);
    CHECK_FALSE(a[0].close);
    CHECK_FALSE(a[0].endCurve);
  }

  SECTION("Prefix control codes") {
    const auto a = ParseFieldRawDescription("B EP-02", lib);
    REQUIRE(a.size() == 1);
    CHECK(a[0].code == "EP");
    CHECK(a[0].stringNumber == "2");
    CHECK(a[0].begin);
  }

  SECTION("Multi-code shot separated by space (suffix mode)") {
    const auto a = ParseFieldRawDescription("EP1 BEG TBC2 CLO", lib);
    REQUIRE(a.size() == 2);
    CHECK(a[0].code == "EP");
    CHECK(a[0].stringNumber == "1");
    CHECK(a[0].begin);
    CHECK_FALSE(a[0].close);

    CHECK(a[1].code == "TBC");
    CHECK(a[1].stringNumber == "2");
    CHECK(a[1].close);
    CHECK_FALSE(a[1].begin);
  }

  SECTION("Multi-code shot separated by space (prefix mode)") {
    const auto a = ParseFieldRawDescription("B EP1 E TBC1", lib);
    REQUIRE(a.size() == 2);
    CHECK(a[0].code == "EP");
    CHECK(a[0].stringNumber == "1");
    CHECK(a[0].begin);
    CHECK(a[1].code == "TBC");
    CHECK(a[1].stringNumber == "1");
    CHECK(a[1].end);
  }

  SECTION("Multi-code shot separated by slash with mixed prefix and suffix") {
    const auto a = ParseFieldRawDescription("EP1 END / B TBC1", lib);
    REQUIRE(a.size() == 2);
    CHECK(a[0].code == "EP");
    CHECK(a[0].stringNumber == "1");
    CHECK(a[0].end);
    CHECK(a[1].code == "TBC");
    CHECK(a[1].stringNumber == "1");
    CHECK(a[1].begin);
  }

  SECTION("Trailing attribute notes stay attached to the feature instead of becoming bogus codes") {
    const auto a = ParseFieldRawDescription("TREE 18 OAK", lib);
    REQUIRE(a.size() == 1);
    CHECK(a[0].code == "TREE");
    CHECK(a[0].stringNumber.empty());
    CHECK(a[0].notes == "18 OAK");

    // Compass directions or note words that happen to match line codes (SW, TOP, CL) must NOT hijack notes.
    const auto mon = ParseFieldRawDescription("MON SW CORNER CONC", lib);
    REQUIRE(mon.size() == 1);
    CHECK(mon[0].code == "MON");
    CHECK(mon[0].notes == "SW CORNER CONC");

    const auto spot = ParseFieldRawDescription("SPOT PAD SW", lib);
    REQUIRE(spot.size() == 1);
    CHECK(spot[0].code == "SPOT");
    CHECK(spot[0].notes == "PAD SW");
  }

  SECTION("Single-letter B/E/C yield if defined as a code in the library") {
    FieldCodeLibrary custom = lib;
    FieldCodeEntry bCode;
    bCode.code = "B";
    bCode.kind = FeatureKind::Point;
    bCode.layer = "V-CUSTOM";
    custom.entries.push_back(bCode);

    const auto a = ParseFieldRawDescription("B", custom);
    REQUIRE(a.size() == 1);
    CHECK(a[0].code == "B");
    CHECK_FALSE(a[0].begin);
  }
}

TEST_CASE("F2F builds strings in ascending point ID order with auto-start, BEG, END, CLO", "[f2f][survey]") {
  const FieldCodeLibrary lib = DefaultFieldCodeLibrary();

  // Deliberately unsorted input order; F2F must sort by SurveyPoint::id.
  const std::vector<SurveyPoint> pts = {
      MakePoint(103, 20.0, 10.0, 102.0, "EP1 END"),
      MakePoint(101, 0.0, 0.0, 100.0, "EP1"),
      MakePoint(102, 10.0, 0.0, 101.0, "EP1"),
      // Separate string number EP2 with explicit BEG and CLO
      MakePoint(201, 0.0, 20.0, 100.0, "EP2 BEG"),
      MakePoint(202, 10.0, 20.0, 100.5, "EP2"),
      MakePoint(203, 10.0, 30.0, 101.0, "EP2 CLO"),
      // Explicit BEG on EP1 starts a second string instance (#2)
      MakePoint(301, 50.0, 0.0, 105.0, "EP1 BEG"),
      MakePoint(302, 60.0, 0.0, 106.0, "EP1"),
  };

  const FieldToFinishResult res = BuildFieldToFinish(pts, lib);
  REQUIRE(res.strings.size() == 3);

  // String 0: EP:1@101 (101 -> 102 -> 103), auto-started and explicitly ended.
  CHECK(res.strings[0].stringKey == "EP:1@101");
  CHECK(res.strings[0].pointIds == std::vector<int>{101, 102, 103});
  CHECK_FALSE(res.strings[0].closed);
  CHECK_FALSE(res.strings[0].explicitBegin);
  CHECK(res.strings[0].explicitEnd);
  CHECK(res.strings[0].layer == "V-ROAD-EDGE");
  CHECK(res.strings[0].breakline);
  REQUIRE(res.strings[0].vertsXyz.size() == 9);
  CHECK(res.strings[0].vertsXyz[2] == Catch::Approx(100.0));
  CHECK(res.strings[0].vertsXyz[5] == Catch::Approx(101.0));
  CHECK(res.strings[0].vertsXyz[8] == Catch::Approx(102.0));

  // String 1: EP:2@201 (201 -> 202 -> 203), closed.
  CHECK(res.strings[1].stringKey == "EP:2@201");
  CHECK(res.strings[1].pointIds == std::vector<int>{201, 202, 203});
  CHECK(res.strings[1].closed);
  CHECK(res.strings[1].explicitBegin);
  CHECK(res.strings[1].explicitEnd);

  // String 2: EP:1@301 (301 -> 302).
  CHECK(res.strings[2].stringKey == "EP:1@301");
  CHECK(res.strings[2].pointIds == std::vector<int>{301, 302});
  CHECK_FALSE(res.strings[2].closed);
  CHECK(res.strings[2].explicitBegin);
  CHECK_FALSE(res.strings[2].explicitEnd);
}

TEST_CASE("F2F fits true circular arcs for PC..PT while keeping every shot vertex and Z", "[f2f][survey]") {
  const FieldCodeLibrary lib = DefaultFieldCodeLibrary();

  SECTION("3-point semicircle CCW preserves all 3 vertices and exact elevations") {
    const std::vector<SurveyPoint> pts = {
        MakePoint(1, 10.0, 0.0, 100.0, "EP1 BEG PC"),
        MakePoint(2, 0.0, 10.0, 101.5, "EP1"),
        MakePoint(3, -10.0, 0.0, 103.0, "EP1 PT END"),
    };
    const FieldToFinishResult res = BuildFieldToFinish(pts, lib);
    REQUIRE(res.strings.size() == 1);
    const GeneratedString& s = res.strings[0];
    REQUIRE(s.pointIds == std::vector<int>{1, 2, 3});
    REQUIRE(s.vertsXyz.size() == 9);
    CHECK(s.vertsXyz[2] == Catch::Approx(100.0));
    CHECK(s.vertsXyz[5] == Catch::Approx(101.5));
    CHECK(s.vertsXyz[8] == Catch::Approx(103.0));

    // Each quarter-circle sub-arc has sweep +pi/2 -> bulge = tan(pi/8) = sqrt(2) - 1.
    const double expectedBulge = std::tan(3.14159265358979323846 / 8.0);
    REQUIRE(s.bulges.size() == 3);
    CHECK(s.bulges[0] == Catch::Approx(expectedBulge).margin(1e-6));
    CHECK(s.bulges[1] == Catch::Approx(expectedBulge).margin(1e-6));
    CHECK(s.bulges[2] == Catch::Approx(0.0));
  }

  SECTION("4-point CW quarter-circle fit produces negative sub-arc bulges") {
    constexpr double kR = 20.0;
    constexpr double kPi = 3.14159265358979323846;
    const auto ptOnArc = [&](int id, double deg, double z, const char* code) {
      const double rad = deg * kPi / 180.0;
      return MakePoint(id, 500000.0 + kR * std::cos(rad), 200000.0 + kR * std::sin(rad), z, code);
    };
    const std::vector<SurveyPoint> pts = {
        ptOnArc(10, 90.0, 50.0, "TBC1 PC"),
        ptOnArc(11, 60.0, 50.5, "TBC1"),
        ptOnArc(12, 30.0, 51.0, "TBC1"),
        ptOnArc(13, 0.0, 51.5, "TBC1 PT"),
    };
    const FieldToFinishResult res = BuildFieldToFinish(pts, lib);
    REQUIRE(res.strings.size() == 1);
    const GeneratedString& s = res.strings[0];
    REQUIRE(s.pointIds.size() == 4);
    const double expectedBulge = std::tan((-kPi / 6.0) / 4.0);  // -30 deg each segment
    CHECK(s.bulges[0] == Catch::Approx(expectedBulge).margin(1e-5));
    CHECK(s.bulges[1] == Catch::Approx(expectedBulge).margin(1e-5));
    CHECK(s.bulges[2] == Catch::Approx(expectedBulge).margin(1e-5));
    CHECK(s.bulges[3] == Catch::Approx(0.0));
  }

  SECTION("Collinear PC..PT falls back to straight segments") {
    const std::vector<SurveyPoint> pts = {
        MakePoint(1, 0.0, 0.0, 10.0, "EP1 PC"),
        MakePoint(2, 10.0, 0.0, 11.0, "EP1"),
        MakePoint(3, 20.0, 0.0, 12.0, "EP1 PT"),
    };
    const FieldToFinishResult res = BuildFieldToFinish(pts, lib);
    REQUIRE(res.strings.size() == 1);
    CHECK(res.strings[0].bulges[0] == Catch::Approx(0.0));
    CHECK(res.strings[0].bulges[1] == Catch::Approx(0.0));
  }
}

TEST_CASE("F2F handles symbols, 2D flattening, point assignments, detached keys, and rebuild after code edit",
          "[f2f][survey]") {
  FieldCodeLibrary lib = DefaultFieldCodeLibrary();
  for (FieldCodeEntry& e : lib.entries) {
    if (e.code == "MH") {
      e.blockName = "MANHOLE_SYM";
      e.blockScale = 2.0;
      e.pointStyleName = "Utility";
    }
  }

  std::vector<SurveyPoint> pts = {
      MakePoint(1, 0.0, 0.0, 100.0, "OHW1 BEG"),
      MakePoint(2, 10.0, 0.0, 120.0, "OHW1 END"),
      MakePoint(3, 5.0, 5.0, 98.5, "MH"),
      MakePoint(4, 15.0, 5.0, 99.0, "TREE 18 OAK"),
      MakePoint(5, 25.0, 5.0, 99.0, "ZZZUNKNOWN"),
  };

  const FieldToFinishResult res = BuildFieldToFinish(pts, lib);

  // OHW is connect3d=false -> Z flattened to 0.
  REQUIRE(res.strings.size() == 1);
  CHECK(res.strings[0].stringKey == "OHW:1@1");
  CHECK(res.strings[0].vertsXyz[2] == Catch::Approx(0.0));
  CHECK(res.strings[0].vertsXyz[5] == Catch::Approx(0.0));

  // MH emits a managed block symbol and assigns point style.
  REQUIRE(res.symbols.size() == 1);
  CHECK(res.symbols[0].symbolKey == "SYM:3:MH");
  CHECK(res.symbols[0].blockName == "MANHOLE_SYM");
  CHECK(res.symbols[0].scale == Catch::Approx(2.0));
  CHECK(res.symbols[0].z == Catch::Approx(98.5));

  // TREE 18 OAK expands description with notes.
  REQUIRE(res.pointAssignments.size() == 4);
  CHECK(res.pointAssignments[2].pointStyleName == "Utility");
  CHECK(res.pointAssignments[3].fullDescription == "Tree 18 OAK");

  // Unmatched point reported.
  CHECK(res.unmatchedPointIds == std::vector<int>{5});

  // Detached keys exclude both strings and symbols from emitted output.
  const std::unordered_set<std::string> detached = {"OHW:1@1", "SYM:3:MH"};
  const FieldToFinishResult detachedRes = BuildFieldToFinish(pts, lib, detached);
  CHECK(detachedRes.strings.empty());
  CHECK(detachedRes.symbols.empty());

  // Rebuilding after fixing a mis-coded point immediately updates linework.
  pts[4].rawDescription = "OHW1";
  pts.push_back(MakePoint(6, 35.0, 5.0, 99.0, "OHW1"));
  const FieldToFinishResult rebuilt = BuildFieldToFinish(pts, lib);
  REQUIRE(rebuilt.strings.size() == 2);
  CHECK(rebuilt.strings[1].stringKey == "OHW:1@5");
  CHECK(rebuilt.strings[1].pointIds == std::vector<int>{5, 6});
  CHECK(rebuilt.unmatchedPointIds.empty());
}

TEST_CASE("F2F uses persistent provenance keys, ignores office description, and folds ASCII", "[f2f][survey]") {
  const FieldCodeLibrary lib = DefaultFieldCodeLibrary();

  SECTION("Removing an earlier string preserves later string's key and detached state") {
    std::vector<SurveyPoint> pts = {
        MakePoint(10, 0.0, 0.0, 100.0, "EP1 BEG"),
        MakePoint(11, 10.0, 0.0, 100.0, "EP1 END"),
        MakePoint(20, 0.0, 20.0, 100.0, "EP1 BEG"),
        MakePoint(21, 10.0, 20.0, 100.0, "EP1 END"),
    };
    const FieldToFinishResult initial = BuildFieldToFinish(pts, lib);
    REQUIRE(initial.strings.size() == 2);
    CHECK(initial.strings[0].stringKey == "EP:1@10");
    CHECK(initial.strings[1].stringKey == "EP:1@20");

    // Detach second string, then clear the first string's raw codes.
    const std::unordered_set<std::string> detached = {"EP:1@20"};
    pts[0].rawDescription.clear();
    pts[1].rawDescription.clear();
    const FieldToFinishResult after = BuildFieldToFinish(pts, lib, detached);
    CHECK(after.strings.empty());  // Second string stayed EP:1@20 and remained detached.
    REQUIRE(after.allStrings.size() == 1);
    CHECK(after.allStrings[0].stringKey == "EP:1@20");
  }

  SECTION("Empty rawDescription never falls back to office description") {
    const std::vector<SurveyPoint> pts = {
        MakePoint(1, 0.0, 0.0, 100.0, "", "EP"),
        MakePoint(2, 10.0, 0.0, 100.0, "", "EP"),
    };
    const FieldToFinishResult res = BuildFieldToFinish(pts, lib);
    CHECK(res.strings.empty());
    CHECK(res.pointAssignments.empty());
    CHECK(res.unmatchedPointIds.empty());
  }

  SECTION("ASCII case folding handles ip/IP consistently") {
    CHECK(CodeEqualsIgnoreCase("ip", "IP"));
    CHECK(UpperAscii("ip1 beg") == "IP1 BEG");
    CHECK(lib.Find("ip") != nullptr);
  }
}

TEST_CASE("Field Review checks detect rod-height bust, zig-zag, crossing breaklines, open BEG, duplicates, and honor overrides & units",
          "[f2f][review][survey]") {
  const FieldCodeLibrary lib = DefaultFieldCodeLibrary();

  SECTION("Unit-aware default thresholds scale cleanly between Feet and Meters") {
    const FieldReviewThresholds ft = DefaultFieldReviewThresholds(2);  // Feet
    const FieldReviewThresholds m = DefaultFieldReviewThresholds(6);   // Meters
    CHECK(ft.rodHeightJump == Catch::Approx(3.0).margin(1e-6));
    CHECK(m.rodHeightJump == Catch::Approx(3.0 * 0.3048).margin(1e-4));
    CHECK(m.crossingElevDelta == Catch::Approx(0.25 * 0.3048).margin(1e-4));
    CHECK(m.duplicateTolerance == Catch::Approx(0.05 * 0.3048).margin(1e-4));
  }

  SECTION("Rod-height bust with per-code override") {
    const std::vector<SurveyPoint> pts = {
        MakePoint(1, 0.0, 0.0, 100.0, "EP1 BEG"),
        MakePoint(2, 10.0, 0.0, 105.0, "EP1"),      // +5 ft bust!
        MakePoint(3, 20.0, 0.0, 100.0, "EP1 END"),
    };
    const FieldToFinishResult built = BuildFieldToFinish(pts, lib);
    FieldReviewThresholds t = DefaultFieldReviewThresholds(2);
    const auto items = RunSurveyFieldReview(pts, lib, built, t);
    REQUIRE(items.size() == 1);
    CHECK(items[0].kind == ReviewIssueKind::RodHeightBust);
    CHECK(items[0].primaryPointId == 2);

    // Raising the per-code override for EP clears the item.
    t.codeOverrides.push_back({"EP", 6.0, -1.0});
    CHECK(RunSurveyFieldReview(pts, lib, built, t).empty());
  }

  SECTION("Zig-zag / out-of-sequence shot vs normal 90-degree corner") {
    const std::vector<SurveyPoint> pts = {
        MakePoint(1, 0.0, 0.0, 100.0, "EP1 BEG"),
        MakePoint(2, 20.0, 0.0, 100.0, "EP1"),
        MakePoint(3, 5.0, 1.0, 100.0, "EP1"),       // Reverses back ~176 deg!
        MakePoint(4, 30.0, 1.0, 100.0, "EP1 END"),
        // Clean 90-degree corner on TBC1 must NOT trigger zig-zag:
        MakePoint(10, 0.0, 50.0, 100.0, "TBC1 BEG"),
        MakePoint(11, 10.0, 50.0, 100.0, "TBC1"),
        MakePoint(12, 10.0, 60.0, 100.0, "TBC1 END"),
    };
    const FieldToFinishResult built = BuildFieldToFinish(pts, lib);
    const auto items = RunSurveyFieldReview(pts, lib, built, DefaultFieldReviewThresholds(2));
    bool foundZig = false;
    for (const auto& it : items) {
      if (it.kind == ReviewIssueKind::ZigZag) {
        foundZig = true;
        CHECK(it.stringKey == "EP:1@1");
      }
    }
    CHECK(foundZig);
  }

  SECTION("Crossing breaklines with elevation delta vs matching elevation") {
    std::vector<SurveyPoint> pts = {
        MakePoint(1, 0.0, 5.0, 100.0, "EP1 BEG"),
        MakePoint(2, 10.0, 5.0, 100.0, "EP1 END"),
        MakePoint(3, 5.0, 0.0, 102.0, "TBC1 BEG"),
        MakePoint(4, 5.0, 10.0, 102.0, "TBC1 END"),
    };
    auto built = BuildFieldToFinish(pts, lib);
    auto items = RunSurveyFieldReview(pts, lib, built, DefaultFieldReviewThresholds(2));
    REQUIRE(items.size() == 1);
    CHECK(items[0].kind == ReviewIssueKind::CrossingBreaklines);
    CHECK(items[0].x == Catch::Approx(5.0));
    CHECK(items[0].y == Catch::Approx(5.0));

    // When both breaklines meet at the same elevation (100.0), no crossing-elevation alert fires.
    pts[2].elevation = 100.0;
    pts[3].elevation = 100.0;
    built = BuildFieldToFinish(pts, lib);
    CHECK(RunSurveyFieldReview(pts, lib, built, DefaultFieldReviewThresholds(2)).empty());
  }

  SECTION("Open BEG without END and duplicate points") {
    const std::vector<SurveyPoint> pts = {
        MakePoint(1, 0.0, 0.0, 100.0, "EP1 BEG"),
        MakePoint(2, 10.0, 0.0, 100.0, "EP1"),      // No END or CLO -> OpenBegin!
        MakePoint(3, 10.01, 0.01, 100.0, "EG"),     // Within 0.05 ft of Pt 2 -> DuplicatePoint!
    };
    const FieldToFinishResult built = BuildFieldToFinish(pts, lib);
    const auto items = RunSurveyFieldReview(pts, lib, built, DefaultFieldReviewThresholds(2));
    bool foundOpenBeg = false;
    bool foundDup = false;
    for (const auto& it : items) {
      if (it.kind == ReviewIssueKind::OpenBegin) foundOpenBeg = true;
      if (it.kind == ReviewIssueKind::DuplicatePoint) foundDup = true;
    }
    CHECK(foundOpenBeg);
    CHECK(foundDup);
  }

  SECTION("Unknown raw codes, control-only codes, and broken multi-codes are reported while fractions stay intact") {
    const std::vector<SurveyPoint> pts = {
        MakePoint(1, 0.0, 0.0, 100.0, "EPP1"),
        MakePoint(2, 10.0, 0.0, 100.0, "IP SE CORNER 5/8 REBAR"),
        MakePoint(3, 20.0, 0.0, 100.0, "EP1 / MHH"),
        MakePoint(4, 30.0, 0.0, 100.0, "BEG"),
    };
    const FieldToFinishResult built = BuildFieldToFinish(pts, lib);
    const auto items = RunSurveyFieldReview(pts, lib, built, DefaultFieldReviewThresholds(2));
    std::vector<int> unknownIds;
    for (const auto& it : items) {
      if (it.kind == ReviewIssueKind::UnknownCode) unknownIds.push_back(it.primaryPointId);
    }
    CHECK(unknownIds == std::vector<int>{1, 3, 4});
    // Point 2's 5/8 fraction must stay intact in the expanded description without splitting into a bogus clause.
    bool foundPt2 = false;
    for (const auto& pa : built.pointAssignments) {
      if (pa.pointId == 2) {
        foundPt2 = true;
        CHECK(pa.fullDescription == "Iron Pin SE CORNER 5/8 REBAR");
      }
    }
    CHECK(foundPt2);
  }

  SECTION("ParseFieldToFinishKey decodes line and symbol provenance keys") {
    const ParsedFieldToFinishKey lineKey = ParseFieldToFinishKey("FNC:1@1540");
    CHECK_FALSE(lineKey.isSymbol);
    CHECK(lineKey.code == "FNC");
    CHECK(lineKey.stringNumber == "1");
    CHECK(lineKey.anchorPointId == 1540);
    CHECK(lineKey.displayName == "FNC1");

    const ParsedFieldToFinishKey dupKey = ParseFieldToFinishKey("EP:2@10#2");
    CHECK(dupKey.code == "EP");
    CHECK(dupKey.stringNumber == "2");
    CHECK(dupKey.anchorPointId == 10);
    CHECK(dupKey.displayName == "EP2");

    const ParsedFieldToFinishKey symKey = ParseFieldToFinishKey("SYM:1501:MH");
    CHECK(symKey.isSymbol);
    CHECK(symKey.code == "MH");
    CHECK(symKey.anchorPointId == 1501);
    CHECK(symKey.displayName == "MH");

    // A line feature whose code is "SYM" carries '@' and must not be mistaken for a symbol key.
    const ParsedFieldToFinishKey symLineKey = ParseFieldToFinishKey("SYM:1@1540");
    CHECK_FALSE(symLineKey.isSymbol);
    CHECK(symLineKey.code == "SYM");
    CHECK(symLineKey.stringNumber == "1");
    CHECK(symLineKey.anchorPointId == 1540);
    CHECK(symLineKey.displayName == "SYM1");

    // Oversized point IDs must not overflow signed int.
    CHECK(ParseFieldToFinishKey("SYM:2147483648:MH").anchorPointId == 0);
    CHECK(ParseFieldToFinishKey("EP:1@2147483648").anchorPointId == 0);
  }

  SECTION("SuggestFieldCodeCandidates ranks close typos and preserves string numbers, controls, and notes") {
    const auto epp = SuggestFieldCodeCandidates("EPP1", lib, 5);
    REQUIRE(!epp.empty());
    CHECK(epp[0].code == "EP");
    CHECK(epp[0].suggestedRaw == "EP1");

    const auto buld = SuggestFieldCodeCandidates("BULD1", lib, 5);
    REQUIRE(!buld.empty());
    CHECK(buld[0].code == "BLDG");
    CHECK(buld[0].suggestedRaw == "BLDG1");

    const auto mhh = SuggestFieldCodeCandidates("MHH STORM RIM", lib, 5);
    REQUIRE(!mhh.empty());
    CHECK(mhh[0].code == "MH");
    CHECK(mhh[0].suggestedRaw == "MH STORM RIM");

    const auto hydrnt = SuggestFieldCodeCandidates("HYDRNT RED 3-WAY", lib, 5);
    REQUIRE(!hydrnt.empty());
    CHECK(hydrnt[0].code == "HYD");
    CHECK(hydrnt[0].suggestedRaw == "HYD RED 3-WAY");

    const auto curb = SuggestFieldCodeCandidates("CURB1 BEG", lib, 5);
    REQUIRE(!curb.empty());
    CHECK((curb[0].code == "TBC" || curb[0].code == "BC" || curb[0].code == "TC"));
    CHECK(curb[0].suggestedRaw == curb[0].code + "1 BEG");

    const auto multi = SuggestFieldCodeCandidates("EP1 / MHH", lib, 5);
    REQUIRE(!multi.empty());
    CHECK(multi[0].code == "MH");
    CHECK(multi[0].suggestedRaw == "EP1 / MH");
  }

  SECTION("Issue #1862: typo-tolerant codes, neighbour context, non-destructive overrides, and remembered aliases") {
    // Lowercase and trailing spaces match case-insensitively without triggering UnknownCode.
    const std::vector<SurveyPoint> casePts = {
        MakePoint(1, 0.0, 0.0, 100.0, "ep1 BEG"),
        MakePoint(2, 10.0, 0.0, 100.0, "EP1 "),
        MakePoint(3, 20.0, 0.0, 100.0, "Ep1 END"),
    };
    const FieldToFinishResult caseBuilt = BuildFieldToFinish(casePts, lib);
    CHECK(caseBuilt.unmatchedPointIds.empty());
    REQUIRE(caseBuilt.strings.size() == 1);
    CHECK(caseBuilt.strings[0].vertexCount() == 3);

    // Transposition typo TCB -> TBC and neighbour sequence context boosts EP even for garbled mid-string shots.
    const auto tcb = SuggestFieldCodeCandidates("TCB1", lib, 5);
    REQUIRE(!tcb.empty());
    CHECK(tcb[0].code == "TBC");
    CHECK(tcb[0].suggestedRaw == "TBC1");

    const std::vector<SurveyPoint> ctxPts = {
        MakePoint(10, 0.0, 0.0, 100.0, "EP1 BEG"),
        MakePoint(11, 10.0, 0.0, 100.0, "XYZ1"),
        MakePoint(12, 20.0, 0.0, 100.0, "EP1 END"),
    };
    const auto ctxSug = SuggestFieldCodeCandidates("XYZ1", lib, 5, &ctxPts, 11);
    REQUIRE(!ctxSug.empty());
    CHECK(ctxSug[0].code == "EP");
    CHECK(ctxSug[0].suggestedRaw == "EP1");

    // Non-destructive override connects the string while preserving rawDescription verbatim.
    std::map<int, std::string> overrides;
    overrides[11] = "EP1";
    const FieldToFinishResult ovBuilt = BuildFieldToFinish(ctxPts, lib, {}, overrides);
    CHECK(ovBuilt.unmatchedPointIds.empty());
    REQUIRE(ovBuilt.strings.size() == 1);
    CHECK(ovBuilt.strings[0].vertexCount() == 3);
    CHECK(ctxPts[1].rawDescription == "XYZ1");

    // Remembered alias maps EPP -> EP automatically on build and emits an informative AutoMappedCode notice.
    FieldCodeLibrary aliasLib = lib;
    aliasLib.SetAlias("EPP", "EP");
    const std::vector<SurveyPoint> aliasPts = {
        MakePoint(20, 0.0, 0.0, 100.0, "EP1 BEG"),
        MakePoint(21, 10.0, 0.0, 100.0, "EPP1"),
        MakePoint(22, 20.0, 0.0, 100.0, "EP1 END"),
    };
    const FieldToFinishResult aliasBuilt = BuildFieldToFinish(aliasPts, aliasLib);
    CHECK(aliasBuilt.unmatchedPointIds.empty());
    REQUIRE(aliasBuilt.strings.size() == 1);
    CHECK(aliasBuilt.strings[0].vertexCount() == 3);
    REQUIRE(aliasBuilt.appliedMappings.size() == 1);
    CHECK(aliasBuilt.appliedMappings[0].viaRememberedAlias);
    CHECK(aliasBuilt.appliedMappings[0].fromCode == "EPP");
    CHECK(aliasBuilt.appliedMappings[0].toCode == "EP");
    CHECK(aliasPts[1].rawDescription == "EPP1");

    const auto review = RunSurveyFieldReview(aliasPts, aliasLib, aliasBuilt, DefaultFieldReviewThresholds(2));
    REQUIRE(review.size() == 1);
    CHECK(review[0].kind == ReviewIssueKind::AutoMappedCode);
    CHECK(review[0].primaryPointId == 21);
    const auto forgetRes = SuggestFieldReviewResolutions(review[0], aliasPts, aliasLib, aliasBuilt);
    REQUIRE(!forgetRes.empty());
    CHECK(forgetRes[0].action == ReviewResolutionAction::ForgetAlias);
    CHECK(forgetRes[0].newRawCode == "EPP");

    // Multi-clause mapping inference derives only the corrected clause (EP1 / MHH -> EP1 / MH maps MHH -> MH, never EP).
    const auto inferredMulti = InferTypoMappingFromEdit("EP1 / MHH", "EP1 / MH", lib);
    REQUIRE(inferredMulti.has_value());
    CHECK(inferredMulti->first == "MHH");
    CHECK(inferredMulti->second == "MH");
    CHECK(!InferTypoMappingFromEdit("EP1 / MH", "EP1 / MH NOTE", lib).has_value());

    // Valid digit-suffixed library code (EPP2) is never rewritten when replacing typo EPP -> EP.
    FieldCodeLibrary digitLib = lib;
    FieldCodeEntry epp2;
    epp2.code = "EPP2";
    epp2.kind = FeatureKind::Point;
    epp2.layer = "V-MISC";
    digitLib.entries.push_back(epp2);
    CHECK(ReplaceBaseCodeInRaw("EPP2", "EPP", "EP", digitLib).empty());
    CHECK(ReplaceBaseCodeInRaw("EPP1 BEG", "EPP", "EP", digitLib) == "EP1 BEG");

    // Dangling alias (target deleted from library) is NOT treated as matched by helpers or parser.
    FieldCodeLibrary danglingLib = lib;
    danglingLib.SetAlias("MHH", "MH");
    danglingLib.entries.erase(
        std::remove_if(danglingLib.entries.begin(), danglingLib.entries.end(),
                       [](const FieldCodeEntry& e) { return e.code == "MH"; }),
        danglingLib.entries.end());
    CHECK(danglingLib.ResolveAlias("MHH") == nullptr);
    CHECK(ExtractUnmatchedBaseCode("MHH", danglingLib) == "MHH");

    // Neighbour context honors per-point code overrides when neighbours were corrected without remembering an alias.
    const std::vector<SurveyPoint> ovNeighborPts = {
        MakePoint(30, 0.0, 0.0, 100.0, "BAD1 BEG"),
        MakePoint(31, 10.0, 0.0, 100.0, "QQQ1"),
        MakePoint(32, 20.0, 0.0, 100.0, "BAD1 END"),
    };
    std::map<int, std::string> nbOverrides;
    nbOverrides[30] = "TBC1 BEG";
    nbOverrides[32] = "TBC1 END";
    const auto nbSug = SuggestFieldCodeCandidates("QQQ1", lib, 5, &ovNeighborPts, 31, &nbOverrides);
    REQUIRE(!nbSug.empty());
    CHECK(nbSug[0].code == "TBC");

    // Explicit empty override suppresses unwanted linework while preserving rawDescription.
    std::map<int, std::string> clearOverride;
    clearOverride[1] = "";
    const FieldToFinishResult clearedBuilt = BuildFieldToFinish(casePts, lib, {}, clearOverride);
    REQUIRE(clearedBuilt.strings.size() == 1);
    CHECK(clearedBuilt.strings[0].vertexCount() == 2);
    CHECK(casePts[0].rawDescription == "ep1 BEG");
  }

  SECTION("Issue #1863: same points processed through two client standards yield expected layers, symbols, linetypes, and label styles") {
    const std::vector<SurveyPoint> pts = {
        MakePoint(1, 0.0, 0.0, 100.0, "EP1 BEG"),
        MakePoint(2, 20.0, 0.0, 100.5, "EP1 END"),
        MakePoint(3, 5.0, 10.0, 99.8, "MH"),
        MakePoint(4, 15.0, 10.0, 101.2, "FL1 BEG"),
        MakePoint(5, 25.0, 10.0, 101.0, "FL1 END"),
    };
    const std::vector<FieldCodeLibrary> stds = BuiltInClientStandards();
    REQUIRE(stds.size() >= 4);
    const FieldCodeLibrary& ncs = stds[0];
    const FieldCodeLibrary& dot = stds[1];
    const FieldCodeLibrary& muni = stds[2];

    const FieldToFinishResult rNcs = BuildFieldToFinish(pts, ncs);
    const FieldToFinishResult rDot = BuildFieldToFinish(pts, dot);
    const FieldToFinishResult rMuni = BuildFieldToFinish(pts, muni);

    REQUIRE(rNcs.strings.size() == 2);
    REQUIRE(rDot.strings.size() == 2);
    REQUIRE(rMuni.strings.size() == 2);
    CHECK(rNcs.strings[0].layer == "V-ROAD-EDGE");
    CHECK(rDot.strings[0].layer == "DOT-RDWY-PAVE");
    CHECK(rMuni.strings[0].layer == "MUNI-STREET-EP");
    CHECK(rDot.strings[1].layer == "DOT-RDWY-GUTR");
    CHECK(rDot.strings[1].linetype == "DASHED");

    REQUIRE(rDot.symbols.size() == 1);
    CHECK(rDot.symbols[0].blockName == "DOT_MH");
    CHECK(rDot.symbols[0].layer == "DOT-DRNG-STRC");
    REQUIRE(rMuni.symbols.size() == 1);
    CHECK(rMuni.symbols[0].blockName == "MUNI_MH");
    CHECK(rMuni.symbols[0].layer == "MUNI-SEWER-MH");

    // Verify label style propagation on point assignments.
    REQUIRE(rDot.pointAssignments.size() == 5);
    CHECK(rDot.pointAssignments[2].labelStyleName == "Elevation and Description");
    CHECK(rMuni.pointAssignments[2].labelStyleName == "Point#-Elevation-Description");

    // PreviewStandardSwitch summarizes layer, symbol, linetype, and label style changes accurately.
    const StandardSwitchPreview pv = PreviewStandardSwitch(pts, ncs, dot);
    CHECK(pv.stringsBefore == 2);
    CHECK(pv.stringsAfter == 2);
    CHECK(pv.symbolsBefore == 0);
    CHECK(pv.symbolsAfter == 1);
    CHECK(pv.layerChanges == 3);
    CHECK(pv.symbolChanges == 1);
    CHECK(pv.linetypeChanges == 3);
    CHECK(pv.labelStyleChanges == 1);
    CHECK(pv.newlyUnmatchedPoints == 0);

    // Alias remap (OLD -> NEW) pairs by point identity: 1 row with exact shot count (never doubled).
    FieldCodeLibrary srcAliasLib;
    srcAliasLib.name = "Source";
    FieldCodeEntry oldEntry;
    oldEntry.code = "OLD";
    oldEntry.kind = FeatureKind::Point;
    oldEntry.layer = "V-OLD";
    oldEntry.color = "Yellow";
    oldEntry.labelStyleName = "Standard";
    srcAliasLib.entries.push_back(oldEntry);

    FieldCodeLibrary dstAliasLib;
    dstAliasLib.name = "Target";
    FieldCodeEntry newEntry;
    newEntry.code = "NEW";
    newEntry.kind = FeatureKind::Point;
    newEntry.layer = "V-NEW";
    newEntry.color = "Cyan";
    newEntry.labelStyleName = "";  // empty means leave point label style alone
    dstAliasLib.entries.push_back(newEntry);
    dstAliasLib.SetAlias("OLD", "NEW");

    const std::vector<SurveyPoint> aliasPts = {
        MakePoint(10, 0.0, 0.0, 100.0, "OLD"),
        MakePoint(11, 5.0, 0.0, 100.0, "OLD"),
    };
    const StandardSwitchPreview pvAlias = PreviewStandardSwitch(aliasPts, srcAliasLib, dstAliasLib);
    REQUIRE(pvAlias.codeDiffs.size() == 1);
    CHECK(pvAlias.codeDiffs[0].code == "OLD -> NEW");
    CHECK(pvAlias.codeDiffs[0].shotCount == 2);
    CHECK(pvAlias.codeDiffs[0].matchedInTarget);
    CHECK(pvAlias.codeDiffs[0].fromLabelStyle == "Standard");
    CHECK(pvAlias.codeDiffs[0].toLabelStyle == "Standard");  // empty target retains prior style
    CHECK(pvAlias.labelStyleChanges == 0);

    // Changing only color or blockScale still marks the code diff as changed (not "Unchanged").
    FieldCodeLibrary colorOnlyLib = srcAliasLib;
    colorOnlyLib.name = "ColorOnly";
    colorOnlyLib.entries[0].color = "Red";
    const StandardSwitchPreview pvColor = PreviewStandardSwitch(aliasPts, srcAliasLib, colorOnlyLib);
    REQUIRE(pvColor.codeDiffs.size() == 1);
    CHECK(pvColor.codeDiffs[0].changed);
  }
}

namespace {

constexpr double kArcPi = 3.14159265358979323846;

struct PlanShot {
  double x, y;
};

PlanShot OnCircle(double cx, double cy, double r, double deg) {
  return {cx + r * std::cos(deg * kArcPi / 180.0), cy + r * std::sin(deg * kArcPi / 180.0)};
}

/// One string of \p code over \p shots, with no curve codes.
GeneratedString BuildUncoded(const std::vector<PlanShot>& shots, const std::string& code, bool close = false,
                             const ArcFitOptions& options = {}, const FieldCodeLibrary& lib = DefaultFieldCodeLibrary()) {
  std::vector<SurveyPoint> pts;
  for (std::size_t i = 0; i < shots.size(); ++i) {
    std::string raw = code + "1";
    if (i == 0) raw += " BEG";
    if (i + 1 == shots.size()) raw += close ? " CLO" : " END";
    pts.push_back(MakePoint(static_cast<int>(i) + 1, shots[i].x, shots[i].y, 100.0 + static_cast<double>(i), raw.c_str()));
  }
  const FieldToFinishResult res = BuildFieldToFinish(pts, lib, {}, {}, options);
  REQUIRE(res.strings.size() == 1);
  return res.strings[0];
}

bool AllStraight(const GeneratedString& s) {
  for (const double b : s.bulges)
    if (b != 0.0) return false;
  return s.curves.empty();
}

/// A fixed "noise" within +-0.05, so a failure repeats.
double Noise(std::size_t i) {
  constexpr double kPattern[] = {0.031, -0.044, 0.012, 0.05, -0.023, -0.05, 0.038, -0.009};
  return kPattern[i % 8];
}

}  // namespace

TEST_CASE("F2F fits arcs to shots on a circle without PC and PT codes", "[f2f][survey]") {
  SECTION("noisy shots at state plane coordinates give the radius and centre back") {
    constexpr double kCx = 2345678.0, kCy = 654321.0, kR = 50.0;
    std::vector<PlanShot> shots;
    for (std::size_t i = 0; i < 9; ++i) shots.push_back(OnCircle(kCx, kCy, kR + Noise(i), 11.25 * static_cast<double>(i)));
    const GeneratedString s = BuildUncoded(shots, "EP");
    REQUIRE(s.curves.size() == 1);
    CHECK(s.curves[0].fromVertex == 0);
    CHECK(s.curves[0].toVertex == 8);
    CHECK(s.curves[0].shotCount == 9);
    CHECK(s.curves[0].radius == Catch::Approx(kR).margin(0.10));
    CHECK(s.curves[0].centerX == Catch::Approx(kCx).epsilon(0).margin(0.10));
    CHECK(s.curves[0].centerY == Catch::Approx(kCy).epsilon(0).margin(0.10));
    CHECK(s.curves[0].maxResidual > 0.0);
    CHECK(s.curves[0].maxResidual <= 0.10);
    // The shots stay the vertices, with their own elevations.
    REQUIRE(s.vertexCount() == 9);
    CHECK(s.vertsXyz[0] == shots[0].x);
    CHECK(s.vertsXyz[8 * 3 + 2] == Catch::Approx(108.0));
  }

  SECTION("a noisy straight run and a building stay straight") {
    std::vector<PlanShot> line;
    for (std::size_t i = 0; i < 12; ++i) line.push_back({25.0 * static_cast<double>(i), Noise(i)});
    CHECK(AllStraight(BuildUncoded(line, "EP")));
    // The four corners of a rectangle lie exactly on a circle.
    CHECK(AllStraight(BuildUncoded({{0, 0}, {40, 0}, {40, 25}, {0, 25}}, "EP", true)));
    CHECK(AllStraight(BuildUncoded({{0, 0}, {30, 0}, {30, 30}}, "EP")));
  }

  SECTION("tangent straights are not pulled into the curve") {
    std::vector<PlanShot> shots = {{-60, 0}, {-30, 0}};
    for (const double deg : {-90.0, -67.5, -45.0, -22.5, 0.0}) shots.push_back(OnCircle(0, 50, 50, deg));
    shots.push_back({50, 80});
    shots.push_back({50, 110});
    const GeneratedString s = BuildUncoded(shots, "TBC");
    REQUIRE(s.curves.size() == 1);
    CHECK(s.curves[0].fromVertex == 2);
    CHECK(s.curves[0].toVertex == 6);
    CHECK(s.curves[0].radius == Catch::Approx(50.0).margin(1e-6));
    CHECK(s.bulges[0] == 0.0);
    CHECK(s.bulges[1] == 0.0);
    CHECK(s.bulges[2] == Catch::Approx(std::tan(22.5 * kArcPi / 180.0 / 4.0)).margin(1e-6));
    CHECK(s.bulges[6] == 0.0);
    CHECK(s.bulges[7] == 0.0);
  }

  SECTION("three shots need tangent neighbours") {
    const PlanShot a = OnCircle(0, 25, 25, -90), b = OnCircle(0, 25, 25, -45), c = OnCircle(0, 25, 25, 0);
    const GeneratedString tangent = BuildUncoded({{-40, 0}, a, b, c, {25, 60}}, "TBC");
    REQUIRE(tangent.curves.size() == 1);
    CHECK(tangent.curves[0].radius == Catch::Approx(25.0).margin(1e-6));
    CHECK(AllStraight(BuildUncoded({{-40, 30}, a, b, c, {60, 40}}, "TBC")));
    CHECK(AllStraight(BuildUncoded({a, b, c}, "TBC")));  // nothing to be tangent to
  }

  SECTION("reverse curves are two arcs that turn opposite ways") {
    std::vector<PlanShot> shots;
    for (const double deg : {-90.0, -75.0, -60.0, -45.0, -30.0}) shots.push_back(OnCircle(0, 0, 60, deg));
    const PlanShot joint = shots.back();
    const PlanShot c2 = {joint.x + 40 * std::cos(-30 * kArcPi / 180), joint.y + 40 * std::sin(-30 * kArcPi / 180)};
    for (const double deg : {130.0, 110.0, 90.0, 70.0}) shots.push_back(OnCircle(c2.x, c2.y, 40, deg));
    const GeneratedString s = BuildUncoded(shots, "EP");
    REQUIRE(s.curves.size() == 2);
    CHECK(s.curves[0].radius == Catch::Approx(60.0).margin(0.2));
    CHECK(s.curves[0].sweepRad > 0.0);
    CHECK(s.curves[1].radius == Catch::Approx(40.0).margin(0.2));
    CHECK(s.curves[1].sweepRad < 0.0);
  }

  SECTION("a closed string is fitted across its seam") {
    std::vector<PlanShot> shots;
    for (int i = 0; i < 12; ++i) shots.push_back(OnCircle(100, 100, 40, 30.0 * i));
    const GeneratedString s = BuildUncoded(shots, "EP", true);
    REQUIRE(s.closed);
    REQUIRE(s.curves.size() == 1);
    CHECK(s.curves[0].radius == Catch::Approx(40.0).margin(1e-6));
    for (const double b : s.bulges) CHECK(b == Catch::Approx(std::tan(30.0 * kArcPi / 180.0 / 4.0)).margin(1e-6));
  }

  SECTION("the code decides: Off never fits and Soft edge allows three times the tolerance") {
    std::vector<PlanShot> shots;
    for (std::size_t i = 0; i < 9; ++i)
      shots.push_back(OnCircle(0, 0, 50.0 + (i % 2 == 0 ? 0.2 : -0.2), 15.0 * static_cast<double>(i)));
    CHECK(BuildUncoded(shots, "SHLD").curves.size() == 1);
    for (const FittedCurve& c : BuildUncoded(shots, "EP").curves) CHECK(c.shotCount == 3);  // chance triples only
    for (std::size_t i = 0; i < 9; ++i) shots[i] = OnCircle(0, 0, 50, 15.0 * static_cast<double>(i));
    CHECK(AllStraight(BuildUncoded(shots, "FNC")));
    CHECK(BuildUncoded(shots, "EP").curves.size() == 1);
    ArcFitOptions narrow;
    narrow.maxRadius = 40.0;
    CHECK(AllStraight(BuildUncoded(shots, "EP", false, narrow)));
  }

  SECTION("shots kept straight stay straight and are still described") {
    std::vector<PlanShot> shots;
    for (int i = 0; i < 7; ++i) shots.push_back(OnCircle(0, 0, 50, 15.0 * i));
    ArcFitOptions options;
    options.straightSpans.push_back({"EP", "1", {1, 2, 3, 4, 5, 6, 7}});
    const GeneratedString s = BuildUncoded(shots, "EP", false, options);
    for (const double b : s.bulges) CHECK(b == 0.0);
    REQUIRE(s.curves.size() == 1);
    CHECK(s.curves[0].keptStraight);
    CHECK(s.curves[0].radius == Catch::Approx(50.0).margin(1e-6));

    // Moved off the circle, they are still listed, so the choice can be taken back.
    shots[3].x += 5.0;
    const GeneratedString moved = BuildUncoded(shots, "EP", false, options);
    REQUIRE(moved.curves.size() == 1);
    CHECK(moved.curves[0].keptStraight);
    CHECK(moved.curves[0].radius == 0.0);
    CHECK(moved.curves[0].shotCount == 7);
  }

  SECTION("an evenly cut corner stays a corner") {
    const double h = 10.0 * std::sqrt(0.5);
    CHECK(AllStraight(BuildUncoded({{-40, 0}, {0, 0}, {10, 0}, {10 + h, h}, {10 + h, 10 + h}, {10 + h, 60}}, "SW")));
  }

  SECTION("a short reverse curve of 4 shots each is two arcs") {
    std::vector<PlanShot> shots = {{-40, 0}};
    for (const double deg : {-90.0, -75.0, -60.0, -45.0}) shots.push_back(OnCircle(0, 50, 50, deg));
    const double d = 100.0 * std::sqrt(0.5);  // the second centre lies past the joint, on the other side
    for (const double deg : {120.0, 105.0, 90.0}) shots.push_back(OnCircle(d, 50 - d, 50, deg));
    shots.push_back({d + 40, 100 - d});
    const GeneratedString s = BuildUncoded(shots, "EP");
    REQUIRE(s.curves.size() == 2);
    CHECK(s.curves[0].radius == Catch::Approx(50.0).margin(1e-6));
    CHECK(s.curves[1].radius == Catch::Approx(50.0).margin(1e-6));
    CHECK(s.curves[0].toVertex == s.curves[1].fromVertex);
  }

  SECTION("a curve that runs over the start of a closed string is whole") {
    // A stadium: one curved end, started at each of its shots in turn.
    std::vector<PlanShot> outline;
    for (int i = 0; i < 7; ++i) outline.push_back(OnCircle(0, 0, 30, -90.0 + 30.0 * i));
    outline.push_back({-80, 30});
    outline.push_back({-80, -30});
    for (std::size_t start = 0; start < outline.size(); ++start) {
      std::vector<PlanShot> shots(outline.begin() + static_cast<std::ptrdiff_t>(start), outline.end());
      shots.insert(shots.end(), outline.begin(), outline.begin() + static_cast<std::ptrdiff_t>(start));
      const GeneratedString s = BuildUncoded(shots, "EP", true);
      CAPTURE(start);
      REQUIRE(s.curves.size() == 1);
      CHECK(s.curves[0].shotCount == 7);
      CHECK(std::fabs(s.curves[0].sweepRad) == Catch::Approx(kArcPi));
    }
  }

  SECTION("a shot taken twice does not split the curve") {
    std::vector<PlanShot> shots;
    for (int i = 0; i < 7; ++i) shots.push_back(OnCircle(0, 0, 50, 15.0 * i));
    shots.insert(shots.begin() + 3, shots[3]);
    PlanShot back = OnCircle(0, 0, 50, 45.0 - 0.05);
    shots.insert(shots.begin() + 5, back);
    const GeneratedString s = BuildUncoded(shots, "EP");
    REQUIRE(s.curves.size() == 1);
    CHECK(s.curves[0].shotCount == 9);
    CHECK(s.curves[0].radius == Catch::Approx(50.0).margin(0.01));
  }
}

TEST_CASE("F2F explicit PC and PT win over the automatic arc", "[f2f][survey]") {
  const FieldCodeLibrary lib = DefaultFieldCodeLibrary();
  std::vector<SurveyPoint> pts;
  for (int i = 0; i < 9; ++i) {
    const PlanShot p = OnCircle(0, 0, 50, 15.0 * i);
    pts.push_back(MakePoint(i + 1, p.x, p.y, 0.0, i == 0 ? "EP1 BEG" : i == 2 ? "EP1 PC" : i == 5 ? "EP1 PT" : "EP1"));
  }
  pts[3].easting += 2.0;  // off the circle, but the crew says it is on the curve
  FieldCodeLibrary off = lib;
  for (FieldCodeEntry& e : off.entries) e.arcFit = ArcFit::Off;
  const FieldToFinishResult automatic = BuildFieldToFinish(pts, lib);
  const FieldToFinishResult coded = BuildFieldToFinish(pts, off);
  REQUIRE(automatic.strings.size() == 1);
  for (std::size_t k = 2; k < 5; ++k) {
    CHECK(coded.strings[0].bulges[k] != 0.0);
    CHECK(automatic.strings[0].bulges[k] == coded.strings[0].bulges[k]);
  }
  for (const FittedCurve& c : automatic.strings[0].curves) CHECK((c.toVertex <= 2 || c.fromVertex >= 5));
}

TEST_CASE("Arc fit limits follow the drawing units", "[f2f][survey]") {
  CHECK(DefaultFieldReviewThresholds(2).arcTolerance == Catch::Approx(0.10));
  CHECK(DefaultFieldReviewThresholds(6).arcTolerance == Catch::Approx(0.03048));
  CHECK(DefaultFieldReviewThresholds(6).arcMaxRadius == Catch::Approx(1524.0));
  CHECK(DefaultFieldReviewThresholds(2).buildingSquareAngleDeg == Catch::Approx(5.0));
  CHECK(DefaultFieldReviewThresholds(2).buildingSquareMaxMove == Catch::Approx(0.50));
  CHECK(DefaultFieldReviewThresholds(6).buildingSquareAngleDeg == Catch::Approx(5.0));
  CHECK(DefaultFieldReviewThresholds(6).buildingSquareMaxMove == Catch::Approx(0.1524));
}

namespace {

double CornerInteriorAngleDeg(const GeneratedString& gs, std::size_t idx) {
  const std::size_t n = gs.vertexCount();
  const std::size_t prev = (idx + n - 1) % n;
  const std::size_t next = (idx + 1) % n;
  const double ux = gs.vertsXyz[idx * 3 + 0] - gs.vertsXyz[prev * 3 + 0];
  const double uy = gs.vertsXyz[idx * 3 + 1] - gs.vertsXyz[prev * 3 + 1];
  const double vx = gs.vertsXyz[next * 3 + 0] - gs.vertsXyz[idx * 3 + 0];
  const double vy = gs.vertsXyz[next * 3 + 1] - gs.vertsXyz[idx * 3 + 1];
  const double turn = std::fabs(std::atan2(ux * vy - uy * vx, ux * vx + uy * vy)) * (180.0 / kArcPi);
  return 180.0 - turn;
}

}  // namespace

TEST_CASE("F2F squares noisy buildings to exact 90 degrees and reports residuals (#1865)", "[f2f][survey]") {
  const FieldCodeLibrary lib = DefaultFieldCodeLibrary();
  REQUIRE(lib.Find("BLDG") != nullptr);
  CHECK(lib.Find("BLDG")->squareCorners);
  CHECK_FALSE(lib.Find("FNC")->squareCorners);

  SECTION("noisy rotated rectangle squares to exact 90 degrees without moving survey points") {
    const double ang = 37.0 * kArcPi / 180.0;
    const double c = std::cos(ang), s = std::sin(ang);
    auto rot = [&](double u, double v) -> std::pair<double, double> {
      return {100.0 + u * c - v * s, 200.0 + u * s + v * c};
    };
    const auto p0 = rot(0.0, 0.0);
    const auto p1 = rot(40.0, 0.18);
    const auto p2 = rot(39.85, 25.05);
    const auto p3 = rot(0.10, 24.90);
    const std::vector<SurveyPoint> pts = {
        MakePoint(101, p0.first, p0.second, 10.0, "BLDG1 BEG"),
        MakePoint(102, p1.first, p1.second, 10.0, "BLDG1"),
        MakePoint(103, p2.first, p2.second, 10.0, "BLDG1"),
        MakePoint(104, p3.first, p3.second, 10.0, "BLDG1 CLO"),
    };

    const FieldToFinishResult res = BuildFieldToFinish(pts, lib);
    REQUIRE(res.strings.size() == 1);
    const GeneratedString& gs = res.strings[0];
    REQUIRE(gs.closed);
    REQUIRE(gs.vertexCount() == 4);
    REQUIRE(gs.buildingSquare.active);
    CHECK_FALSE(gs.buildingSquare.keptUnsquared);
    CHECK(gs.buildingSquare.squaredCornerCount == 4);
    CHECK(gs.buildingSquare.flaggedCornerCount == 0);
    CHECK(gs.buildingSquare.maxMove > 0.01);
    CHECK(gs.buildingSquare.maxMove < 0.25);
    CHECK(gs.buildingSquare.rmsMove > 0.0);

    for (std::size_t k = 0; k < 4; ++k) {
      CHECK(CornerInteriorAngleDeg(gs, k) == Catch::Approx(90.0).margin(1e-7));
      const BuildingCornerResidual& cr = gs.buildingSquare.corners[k];
      CHECK(cr.status == BuildingCornerStatus::Squared);
      CHECK(cr.deltaX == Catch::Approx(gs.vertsXyz[k * 3 + 0] - pts[k].easting).margin(1e-9));
      CHECK(cr.deltaY == Catch::Approx(gs.vertsXyz[k * 3 + 1] - pts[k].northing).margin(1e-9));
      CHECK(cr.moveDistance == Catch::Approx(std::hypot(cr.deltaX, cr.deltaY)).margin(1e-9));
    }

    const auto review = RunSurveyFieldReview(pts, lib, res, DefaultFieldReviewThresholds(2));
    int sqCount = 0;
    int cornerFlags = 0;
    for (const FieldReviewItem& it : review) {
      if (it.kind == ReviewIssueKind::SquaredBuilding) {
        ++sqCount;
        CHECK(it.reason.find("Residuals:") != std::string::npos);
        CHECK(it.reason.find("Pt 101") != std::string::npos);
      }
      if (it.kind == ReviewIssueKind::OutOfSquareCorner) ++cornerFlags;
    }
    CHECK(sqCount == 1);
    CHECK(cornerFlags == 0);
  }

  SECTION("L-shaped building squares all 6 corners to exact 90 degrees") {
    const std::vector<SurveyPoint> pts = {
        MakePoint(1, 0.0, 0.0, 0.0, "BLDG1 BEG"),
        MakePoint(2, 40.0, 0.15, 0.0, "BLDG1"),
        MakePoint(3, 39.9, 15.0, 0.0, "BLDG1"),
        MakePoint(4, 20.1, 15.1, 0.0, "BLDG1"),
        MakePoint(5, 20.0, 30.0, 0.0, "BLDG1"),
        MakePoint(6, -0.1, 29.9, 0.0, "BLDG1 CLO"),
    };
    const FieldToFinishResult res = BuildFieldToFinish(pts, lib);
    REQUIRE(res.strings.size() == 1);
    const GeneratedString& gs = res.strings[0];
    REQUIRE(gs.buildingSquare.squaredCornerCount == 6);
    CHECK(gs.buildingSquare.flaggedCornerCount == 0);
    for (std::size_t k = 0; k < 6; ++k) {
      CHECK(CornerInteriorAngleDeg(gs, k) == Catch::Approx(90.0).margin(1e-7));
    }
  }

  SECTION("building with a 45-degree bay window squares 90-degree corners and leaves the bay quiet") {
    // Main rectangle 40x30 with a 45-degree chamfer cutting the NE corner: (30,30) -> (40,20).
    const std::vector<SurveyPoint> pts = {
        MakePoint(1, 0.0, 0.0, 0.0, "BLDG1 BEG"),
        MakePoint(2, 40.0, 0.12, 0.0, "BLDG1"),
        MakePoint(3, 40.05, 20.0, 0.0, "BLDG1"),
        MakePoint(4, 30.0, 30.05, 0.0, "BLDG1"),
        MakePoint(5, -0.08, 30.0, 0.0, "BLDG1 CLO"),
    };
    const FieldToFinishResult res = BuildFieldToFinish(pts, lib);
    REQUIRE(res.strings.size() == 1);
    const GeneratedString& gs = res.strings[0];
    CHECK(gs.buildingSquare.squaredCornerCount == 3);
    CHECK(gs.buildingSquare.flaggedCornerCount == 0);
    CHECK(CornerInteriorAngleDeg(gs, 0) == Catch::Approx(90.0).margin(1e-7));
    CHECK(CornerInteriorAngleDeg(gs, 1) == Catch::Approx(90.0).margin(1e-7));
    CHECK(CornerInteriorAngleDeg(gs, 4) == Catch::Approx(90.0).margin(1e-7));
    CHECK(gs.buildingSquare.corners[2].status == BuildingCornerStatus::LeftFree);
    CHECK(gs.buildingSquare.corners[3].status == BuildingCornerStatus::LeftFree);

    const auto review = RunSurveyFieldReview(pts, lib, res, DefaultFieldReviewThresholds(2));
    for (const FieldReviewItem& it : review) {
      CHECK(it.kind != ReviewIssueKind::OutOfSquareCorner);
    }
  }

  SECTION("open 3-shot building string squares its interior corner without closing") {
    const std::vector<SurveyPoint> pts = {
        MakePoint(1, 0.0, 0.0, 0.0, "BLDG1 BEG"),
        MakePoint(2, 20.0, 0.0, 0.0, "BLDG1"),
        MakePoint(3, 20.3, 20.0, 0.0, "BLDG1 END"),
    };
    const FieldToFinishResult res = BuildFieldToFinish(pts, lib);
    REQUIRE(res.strings.size() == 1);
    const GeneratedString& gs = res.strings[0];
    CHECK_FALSE(gs.closed);
    CHECK(gs.buildingSquare.squaredCornerCount == 1);
    CHECK(CornerInteriorAngleDeg(gs, 1) == Catch::Approx(90.0).margin(1e-7));
  }

  SECTION("out-of-angle-tolerance corner is flagged and stays at its exact surveyed position") {
    // Corners at Pt 1 and Pt 2 are noisy near-90° (squared); Pt 3 (~81°) and Pt 4 (~99°) are outside +-5° tolerance.
    const std::vector<SurveyPoint> pts = {
        MakePoint(1, 0.12, 0.08, 0.0, "BLDG1 BEG"),
        MakePoint(2, 30.0, -0.06, 0.0, "BLDG1"),
        MakePoint(3, 30.0, 20.0, 0.0, "BLDG1"),
        MakePoint(4, 0.0, 15.2, 0.0, "BLDG1 CLO"),
    };
    const FieldToFinishResult res = BuildFieldToFinish(pts, lib);
    REQUIRE(res.strings.size() == 1);
    const GeneratedString& gs = res.strings[0];
    CHECK(gs.buildingSquare.squaredCornerCount == 2);
    CHECK(gs.buildingSquare.flaggedCornerCount == 2);
    CHECK(gs.buildingSquare.corners[2].status == BuildingCornerStatus::OutOfAngleTol);
    CHECK(gs.buildingSquare.corners[3].status == BuildingCornerStatus::OutOfAngleTol);
    // Adjacent squared corners become exact 90°, while flagged corners do not move at all.
    CHECK(CornerInteriorAngleDeg(gs, 0) == Catch::Approx(90.0).margin(1e-7));
    CHECK(CornerInteriorAngleDeg(gs, 1) == Catch::Approx(90.0).margin(1e-7));
    CHECK(gs.vertsXyz[2 * 3 + 0] == Catch::Approx(30.0).margin(1e-12));
    CHECK(gs.vertsXyz[2 * 3 + 1] == Catch::Approx(20.0).margin(1e-12));
    CHECK(gs.vertsXyz[3 * 3 + 0] == Catch::Approx(0.0).margin(1e-12));
    CHECK(gs.vertsXyz[3 * 3 + 1] == Catch::Approx(15.2).margin(1e-12));
    CHECK(gs.buildingSquare.corners[2].moveDistance == Catch::Approx(0.0).margin(1e-12));
    CHECK(gs.buildingSquare.corners[3].moveDistance == Catch::Approx(0.0).margin(1e-12));
    // Out-of-tolerance corner Pt 4 was not forced to 90 degrees.
    CHECK(std::fabs(CornerInteriorAngleDeg(gs, 3) - 90.0) > 5.0);

    const auto review = RunSurveyFieldReview(pts, lib, res, DefaultFieldReviewThresholds(2));
    int flaggedItems = 0;
    for (const FieldReviewItem& it : review) {
      if (it.kind == ReviewIssueKind::OutOfSquareCorner) ++flaggedItems;
    }
    CHECK(flaggedItems == 2);
  }

  SECTION("line code with both squareCorners and arcFit fits arcs to post-squaring vertices") {
    FieldCodeLibrary bothLib = lib;
    FieldCodeEntry* bldg = nullptr;
    for (FieldCodeEntry& e : bothLib.entries) {
      if (e.code == "BLDG") {
        e.squareCorners = true;
        e.arcFit = ArcFit::HardEdge;
        bldg = &e;
      }
    }
    REQUIRE(bldg != nullptr);
    // Noisy 90° corner at Pt 2 leading into a true R=20 arc along Pt 3..Pt 7.
    std::vector<SurveyPoint> pts = {
        MakePoint(1, 0.0, 0.0, 0.0, "BLDG1 BEG"),
        MakePoint(2, 30.0, 0.25, 0.0, "BLDG1"),
    };
    for (int i = 0; i <= 4; ++i) {
      const PlanShot p = OnCircle(50.0, 20.0, 20.0, 180.0 - 22.5 * i);
      pts.push_back(MakePoint(3 + i, p.x, p.y, 0.0, i == 4 ? "BLDG1 END" : "BLDG1"));
    }
    const FieldToFinishResult res = BuildFieldToFinish(pts, bothLib);
    REQUIRE(res.strings.size() == 1);
    const GeneratedString& gs = res.strings[0];
    CHECK(gs.buildingSquare.squaredCornerCount >= 1);
    REQUIRE_FALSE(gs.curves.empty());
    // Every vertex on each fitted curve must lie on the reported circle using the FINAL (post-squaring) vertsXyz.
    for (const FittedCurve& c : gs.curves) {
      for (std::size_t k = c.fromVertex; k <= c.toVertex; ++k) {
        const double dist = std::hypot(gs.vertsXyz[k * 3 + 0] - c.centerX, gs.vertsXyz[k * 3 + 1] - c.centerY);
        CHECK(std::fabs(dist - c.radius) <= c.maxResidual + 1e-6);
        CHECK(std::fabs(dist - c.radius) <= 0.10 + 1e-6);
      }
    }
  }

  SECTION("corner exceeding max move cap is flagged rather than forced") {
    // 100-ft wall skewed ~2.3 deg (within +-5 deg angle tol, but squaring would move corners ~1.0 ft > 0.50 ft cap).
    const std::vector<SurveyPoint> pts = {
        MakePoint(1, 0.0, 0.0, 0.0, "BLDG1 BEG"),
        MakePoint(2, 100.0, 0.0, 0.0, "BLDG1"),
        MakePoint(3, 100.0, 50.0, 0.0, "BLDG1"),
        MakePoint(4, -2.0, 50.0, 0.0, "BLDG1 CLO"),
    };
    const FieldToFinishResult res = BuildFieldToFinish(pts, lib);
    REQUIRE(res.strings.size() == 1);
    const GeneratedString& gs = res.strings[0];
    CHECK(gs.buildingSquare.flaggedCornerCount >= 1);
    bool sawMoveCap = false;
    for (const BuildingCornerResidual& cr : gs.buildingSquare.corners) {
      CHECK(cr.moveDistance <= 0.50 + 1e-6);
      if (cr.status == BuildingCornerStatus::ExceededMoveCap) {
        sawMoveCap = true;
        CHECK(cr.attemptedMove > 0.50);
      }
    }
    CHECK(sawMoveCap);
  }
}

TEST_CASE("F2F RECT shape codes build 2-shot and 3-shot rectangles (#1865)", "[f2f][survey]") {
  const FieldCodeLibrary lib = DefaultFieldCodeLibrary();

  SECTION("2-shot + width builds exact rectangle on right or left of travel") {
    const std::vector<SurveyPoint> rightPts = {
        MakePoint(1, 10.0, 20.0, 100.0, "BLDG1 BEG"),
        MakePoint(2, 60.0, 20.0, 101.0, "BLDG1 RECT 40"),
    };
    const FieldToFinishResult rightRes = BuildFieldToFinish(rightPts, lib);
    REQUIRE(rightRes.strings.size() == 1);
    const GeneratedString& r = rightRes.strings[0];
    REQUIRE(r.closed);
    REQUIRE(r.fromRectCode);
    REQUIRE(r.vertexCount() == 4);
    // Travel is East (+X), so right of travel is South (-Y).
    CHECK(r.vertsXyz[0] == Catch::Approx(10.0));
    CHECK(r.vertsXyz[1] == Catch::Approx(20.0));
    CHECK(r.vertsXyz[3] == Catch::Approx(60.0));
    CHECK(r.vertsXyz[4] == Catch::Approx(20.0));
    CHECK(r.vertsXyz[6] == Catch::Approx(60.0));
    CHECK(r.vertsXyz[7] == Catch::Approx(-20.0));
    CHECK(r.vertsXyz[9] == Catch::Approx(10.0));
    CHECK(r.vertsXyz[10] == Catch::Approx(-20.0));
    CHECK(r.pointIds == std::vector<int>({1, 2, 0, 0}));

    // Left of travel via negative width, explicit L, trailing L, and prefix RECT L 40.
    for (const char* secondCode : {"BLDG1 RECT -40", "BLDG1 RECT L 40", "BLDG1 RECT 40 L", "BLDG1 RECT 40L",
                                   "RECT L 40 BLDG1"}) {
      const std::vector<SurveyPoint> leftPts = {
          MakePoint(1, 10.0, 20.0, 100.0, "BLDG1 BEG"),
          MakePoint(2, 60.0, 20.0, 100.0, secondCode),
      };
      const FieldToFinishResult leftRes = BuildFieldToFinish(leftPts, lib);
      CAPTURE(secondCode);
      REQUIRE(leftRes.strings.size() == 1);
      const GeneratedString& l = leftRes.strings[0];
      REQUIRE(l.closed);
      REQUIRE(l.vertexCount() == 4);
      CHECK(l.vertsXyz[6] == Catch::Approx(60.0));
      CHECK(l.vertsXyz[7] == Catch::Approx(60.0));
      CHECK(l.vertsXyz[9] == Catch::Approx(10.0));
      CHECK(l.vertsXyz[10] == Catch::Approx(60.0));
    }

    // RECT width on shot 1 completes when shot 2 arrives.
    const std::vector<SurveyPoint> firstShotRect = {
        MakePoint(1, 0.0, 0.0, 0.0, "BLDG1 RECT R 25"),
        MakePoint(2, 0.0, 30.0, 0.0, "BLDG1"),
    };
    const FieldToFinishResult fRes = BuildFieldToFinish(firstShotRect, lib);
    REQUIRE(fRes.strings.size() == 1);
    REQUIRE(fRes.strings[0].vertexCount() == 4);
    // Travel is North (+Y), so right of travel is East (+X).
    CHECK(fRes.strings[0].vertsXyz[6] == Catch::Approx(25.0));
    CHECK(fRes.strings[0].vertsXyz[7] == Catch::Approx(30.0));
    CHECK(fRes.strings[0].vertsXyz[9] == Catch::Approx(25.0));
    CHECK(fRes.strings[0].vertsXyz[10] == Catch::Approx(0.0));
  }

  SECTION("3-shot RECT builds exact rectangle from two sides or a shot on the opposite wall") {
    const std::vector<SurveyPoint> pts = {
        MakePoint(1, 0.0, 0.0, 50.0, "BLDG1 BEG"),
        MakePoint(2, 40.0, 0.0, 50.0, "BLDG1"),
        MakePoint(3, 25.0, 30.0, 50.0, "BLDG1 RECT"),
    };
    const FieldToFinishResult res = BuildFieldToFinish(pts, lib);
    REQUIRE(res.strings.size() == 1);
    const GeneratedString& gs = res.strings[0];
    REQUIRE(gs.closed);
    REQUIRE(gs.fromRectCode);
    REQUIRE(gs.vertexCount() == 4);
    CHECK(gs.vertsXyz[6] == Catch::Approx(40.0));
    CHECK(gs.vertsXyz[7] == Catch::Approx(30.0));
    CHECK(gs.vertsXyz[9] == Catch::Approx(0.0));
    CHECK(gs.vertsXyz[10] == Catch::Approx(30.0));
    for (std::size_t k = 0; k < 4; ++k) {
      CHECK(CornerInteriorAngleDeg(gs, k) == Catch::Approx(90.0).margin(1e-7));
    }

    // RECT works on any line code (e.g. a concrete pad / walk), and produces no spurious Field Review alarms.
    const std::vector<SurveyPoint> padPts = {
        MakePoint(10, 0.0, 0.0, 10.0, "SW1 BEG"),
        MakePoint(11, 20.0, 0.0, 10.0, "SW1 RECT 10"),
    };
    const FieldToFinishResult padRes = BuildFieldToFinish(padPts, lib);
    REQUIRE(padRes.strings.size() == 1);
    CHECK(padRes.strings[0].closed);
    CHECK(padRes.strings[0].vertexCount() == 4);
    const auto review = RunSurveyFieldReview(padPts, lib, padRes, DefaultFieldReviewThresholds(2));
    CHECK(review.empty());
  }

  SECTION("prefix RECT preserves typo suggestion on mistyped building code") {
    CHECK(ExtractUnmatchedBaseCode("RECT 40 BULD1", lib) == "BULD");
    const auto cands = SuggestFieldCodeCandidates("RECT 40 BULD1", lib, 3);
    REQUIRE_FALSE(cands.empty());
    CHECK(cands[0].code == "BLDG");
    CHECK(cands[0].suggestedRaw == "RECT 40 BLDG1");
    const auto inferred = InferTypoMappingFromEdit("RECT 40 BULD1", "RECT 40 BLDG1", lib);
    REQUIRE(inferred.has_value());
    CHECK(inferred->first == "BULD");
    CHECK(inferred->second == "BLDG");
  }

  SECTION("degenerate RECT failure keeps the active string open for continuation") {
    // Coincident 2-shot RECT 40 fails; subsequent shots continue the same string instead of splitting.
    const std::vector<SurveyPoint> dupPts = {
        MakePoint(1, 0.0, 0.0, 0.0, "BLDG1 BEG"),
        MakePoint(2, 0.0, 0.0, 0.0, "BLDG1 RECT 40"),
        MakePoint(3, 40.0, 0.0, 0.0, "BLDG1"),
        MakePoint(4, 40.0, 20.0, 0.0, "BLDG1 END"),
    };
    const FieldToFinishResult dupRes = BuildFieldToFinish(dupPts, lib);
    REQUIRE(dupRes.strings.size() == 1);
    CHECK_FALSE(dupRes.strings[0].fromRectCode);
    CHECK(dupRes.strings[0].pointIds == std::vector<int>({1, 2, 3, 4}));

    // Collinear 3-shot RECT fails; 4th shot continues the same string.
    const std::vector<SurveyPoint> colPts = {
        MakePoint(10, 0.0, 0.0, 0.0, "BLDG2 BEG"),
        MakePoint(11, 20.0, 0.0, 0.0, "BLDG2"),
        MakePoint(12, 40.0, 0.0, 0.0, "BLDG2 RECT"),
        MakePoint(13, 40.0, 25.0, 0.0, "BLDG2 END"),
    };
    const FieldToFinishResult colRes = BuildFieldToFinish(colPts, lib);
    REQUIRE(colRes.strings.size() == 1);
    CHECK_FALSE(colRes.strings[0].fromRectCode);
    CHECK(colRes.strings[0].pointIds == std::vector<int>({10, 11, 12, 13}));
  }
}

TEST_CASE("F2F utility structures, pipes, slopes, Field Review, and structure table (#1866)", "[f2f][survey]") {
  const FieldCodeLibrary lib = DefaultFieldCodeLibrary();

  SECTION("collector-friendly attribute parser handles no-= keywords, DIP measure-downs, = syntax, and ignores non-utility notes") {
    const ParsedUtilityAttributes a = ParseUtilityStructureAttributes("INV N 804.2 18RCP INV S 804.0 18RCP", 812.4);
    CHECK(a.hasAnyUtilityTag);
    CHECK_FALSE(a.hasExplicitRim);
    CHECK(a.rimElevation == Catch::Approx(812.4));
    REQUIRE(a.inverts.size() == 2);
    CHECK(a.inverts[0].direction == "N");
    CHECK(a.inverts[0].elevation == Catch::Approx(804.2));
    CHECK(a.inverts[0].sizeInches == Catch::Approx(18.0));
    CHECK(a.inverts[0].material == "RCP");
    CHECK(a.inverts[1].direction == "S");
    CHECK(a.inverts[1].elevation == Catch::Approx(804.0));
    CHECK(a.inverts[1].sizeInches == Catch::Approx(18.0));
    CHECK(a.inverts[1].material == "RCP");

    // DIP measure-down subtracts depth from rim elevation (including explicit RIM override).
    const ParsedUtilityAttributes dip = ParseUtilityStructureAttributes("RIM 100.0 DIP E 6.5 12PVC DIPW 6.2 TO 102 NAME MH-A", 99.0);
    CHECK(dip.hasExplicitRim);
    CHECK(dip.rimElevation == Catch::Approx(100.0));
    CHECK(dip.customName == "MH-A");
    REQUIRE(dip.explicitTargetPointIds == std::vector<int>({102}));
    REQUIRE(dip.inverts.size() == 2);
    CHECK(dip.inverts[0].direction == "E");
    CHECK(dip.inverts[0].isMeasureDown);
    CHECK(dip.inverts[0].measureDown == Catch::Approx(6.5));
    CHECK(dip.inverts[0].elevation == Catch::Approx(93.5));
    CHECK(dip.inverts[0].sizeInches == Catch::Approx(12.0));
    CHECK(dip.inverts[0].material == "PVC");
    CHECK(dip.inverts[1].direction == "W");
    CHECK(dip.inverts[1].elevation == Catch::Approx(93.8));

    // Legacy = syntax still works seamlessly.
    const ParsedUtilityAttributes eq = ParseUtilityStructureAttributes("RIM=812.4 INV1=804.2 INV2=804.0 SIZE=24 MAT=CMP", 800.0);
    CHECK(eq.hasExplicitRim);
    CHECK(eq.rimElevation == Catch::Approx(812.4));
    REQUIRE(eq.inverts.size() == 2);
    CHECK(eq.inverts[0].elevation == Catch::Approx(804.2));
    CHECK(eq.inverts[1].elevation == Catch::Approx(804.0));
    CHECK(eq.defaultSizeInches == Catch::Approx(24.0));
    CHECK(eq.defaultMaterial == "CMP");

    // Regular non-utility notes (e.g. TREE 18 OAK, MON ID 5) must NOT trigger utility structure detection.
    const ParsedUtilityAttributes tree = ParseUtilityStructureAttributes("18 OAK", 100.0);
    CHECK_FALSE(tree.hasAnyUtilityTag);
    CHECK(tree.inverts.empty());
    const ParsedUtilityAttributes mon = ParseUtilityStructureAttributes("ID 5", 100.0);
    CHECK_FALSE(mon.hasAnyUtilityTag);
  }

  SECTION("shared utility line string connects structures by compass bearing and suppresses duplicate rim polyline") {
    // Pt 101 at (0, 0) rim 100, INV E 95.0 18RCP -> Pt 102 at (100, 0) rim 99.5, INV W 93.0 18RCP -> 2.00% downhill.
    const std::vector<SurveyPoint> pts = {
        MakePoint(101, 0.0, 0.0, 100.0, "MH INV E 95.0 18RCP / STM1 BEG"),
        MakePoint(102, 100.0, 0.0, 99.5, "CB INV W 93.0 18RCP INV S 92.8 18RCP / STM1"),
        MakePoint(103, 100.0, -50.0, 99.0, "MH INV N 91.8 18RCP / STM1 END"),
    };
    const FieldToFinishResult built = BuildFieldToFinish(pts, lib);
    CHECK(built.unmatchedPointIds.empty());
    // Rim-level STM1 string is consumed by the 3D utility pipes so no duplicate rim polyline is emitted.
    CHECK(built.strings.empty());
    REQUIRE(built.utilityNetwork.structures.size() == 3);
    REQUIRE(built.utilityNetwork.pipes.size() == 2);

    const UtilityPipe& p1 = built.utilityNetwork.pipes[0];
    CHECK(p1.fromPointId == 101);
    CHECK(p1.toPointId == 102);
    CHECK(p1.startInvert == Catch::Approx(95.0));
    CHECK(p1.endInvert == Catch::Approx(93.0));
    CHECK(p1.length == Catch::Approx(100.0));
    CHECK(p1.hasSlope);
    CHECK(p1.slopePct == Catch::Approx(2.0));
    CHECK_FALSE(p1.reverseSlope);
    CHECK_FALSE(p1.flatSlope);
    CHECK(p1.sizeInches == Catch::Approx(18.0));
    CHECK(p1.material == "RCP");
    CHECK(p1.layer == "V-STRM-PIPE");

    const UtilityPipe& p2 = built.utilityNetwork.pipes[1];
    CHECK(p2.fromPointId == 102);
    CHECK(p2.toPointId == 103);
    CHECK(p2.startInvert == Catch::Approx(92.8));
    CHECK(p2.endInvert == Catch::Approx(91.8));
    CHECK(p2.length == Catch::Approx(50.0));
    CHECK(p2.slopePct == Catch::Approx(2.0));
    CHECK_FALSE(p2.reverseSlope);

    // Clean downhill network produces zero Field Review alarms.
    const auto review = RunSurveyFieldReview(pts, lib, built, DefaultFieldReviewThresholds(2));
    CHECK(review.empty());

    // Structure table rows report structure name, rim, max depth, inverts, and outgoing pipe slopes.
    const auto rows = BuildUtilityStructureTableRows(built.utilityNetwork, 2, "'");
    REQUIRE(rows.size() == 3);
    CHECK(rows[0].pointIdText == "101");
    CHECK(rows[0].rimText == "100.00");
    CHECK(rows[0].depthText == "5.00'");
    CHECK(rows[0].invertsText.find("E: 95.00") != std::string::npos);
    CHECK(rows[0].pipesText.find("2.00%") != std::string::npos);
  }

  SECTION("numbered runs, explicit TO, manual links, and Field Review QA (reverse, flat, missing invert, invert above rim)") {
    const std::vector<SurveyPoint> pts = {
        // Pt 1 -> Pt 2 via numbered run MH1: reverse slope (90.0 -> 91.0) AND invert above rim on Pt 1 (102.0 > 100.0).
        MakePoint(1, 0.0, 0.0, 100.0, "MH1 INV E 90.0 INV N 102.0"),
        MakePoint(2, 100.0, 0.0, 100.0, "MH1 INV W 91.0 INV E 91.0 TO 3"),
        // Pt 2 -> Pt 3 via explicit TO: flat 0.00% slope (91.0 -> 91.0).
        MakePoint(3, 200.0, 0.0, 100.0, "CB INV W 91.0"),
        // Pt 3 -> Pt 4 via manual link: Pt 4 has no inverts (missing invert QA).
        MakePoint(4, 300.0, 0.0, 100.0, "CB"),
    };
    const std::vector<ManualUtilityPipeLink> manual = {{3, 4, 15.0, "HDPE"}};
    const FieldToFinishResult built = BuildFieldToFinish(pts, lib, {}, {}, {}, {}, manual);
    REQUIRE(built.utilityNetwork.structures.size() == 4);
    REQUIRE(built.utilityNetwork.pipes.size() == 3);

    CHECK(built.utilityNetwork.pipes[0].manualLink);
    CHECK_FALSE(built.utilityNetwork.pipes[0].hasEndInvert);
    CHECK(built.utilityNetwork.pipes[1].flatSlope);
    CHECK(built.utilityNetwork.pipes[2].reverseSlope);

    const auto review = RunSurveyFieldReview(pts, lib, built, DefaultFieldReviewThresholds(2));
    int invAboveRim = 0, reverseCnt = 0, flatCnt = 0, missingCnt = 0;
    for (const FieldReviewItem& it : review) {
      if (it.kind == ReviewIssueKind::UtilityInvertAboveRim) ++invAboveRim;
      if (it.kind == ReviewIssueKind::UtilityPipeSlope) {
        if (it.itemKey.rfind("UTILREV:", 0) == 0) ++reverseCnt;
        if (it.itemKey.rfind("UTILFLAT:", 0) == 0) ++flatCnt;
        if (it.itemKey.rfind("UTILNOINV:", 0) == 0) ++missingCnt;
      }
    }
    CHECK(invAboveRim == 1);
    CHECK(reverseCnt == 1);
    CHECK(flatCnt == 1);
    CHECK(missingCnt == 1);

    // Manual reverse-slope pipe suggests FlipManualUtilityPipe resolution.
    const std::vector<SurveyPoint> revManualPts = {
        MakePoint(10, 0.0, 0.0, 100.0, "MH INV E 90.0"),
        MakePoint(11, 50.0, 0.0, 100.0, "MH INV W 92.0"),
    };
    const std::vector<ManualUtilityPipeLink> revManual = {{10, 11, 12.0, "PVC"}};
    const FieldToFinishResult revBuilt = BuildFieldToFinish(revManualPts, lib, {}, {}, {}, {}, revManual);
    const auto revItems = RunSurveyFieldReview(revManualPts, lib, revBuilt, DefaultFieldReviewThresholds(2));
    REQUIRE(revItems.size() == 1);
    CHECK(revItems[0].kind == ReviewIssueKind::UtilityPipeSlope);
    const auto res = SuggestFieldReviewResolutions(revItems[0], revManualPts, lib, revBuilt);
    REQUIRE_FALSE(res.empty());
    CHECK(res[0].action == ReviewResolutionAction::FlipManualUtilityPipe);
    CHECK(res[0].pointIdA == 10);
    CHECK(res[0].pointIdB == 11);
  }

  SECTION("regression: out-of-order numbered slots, reserved TO inverts, zero-length slope QA, and custom block RIM Z") {
    // 1. Out-of-order numbered attributes bind strictly to their explicit slot (never overwrite another slot).
    const ParsedUtilityAttributes ooo = ParseUtilityStructureAttributes("INV2 90 DIR1 N SIZE1 18 MAT1 RCP INV1 91", 100.0);
    REQUIRE(ooo.inverts.size() == 2);
    CHECK(ooo.inverts[0].elevation == Catch::Approx(90.0));
    CHECK(ooo.inverts[0].direction.empty());
    CHECK(ooo.inverts[0].sizeInches == Catch::Approx(0.0));
    CHECK(ooo.inverts[0].material.empty());
    CHECK(ooo.inverts[1].elevation == Catch::Approx(91.0));
    CHECK(ooo.inverts[1].direction == "N");
    CHECK(ooo.inverts[1].sizeInches == Catch::Approx(18.0));
    CHECK(ooo.inverts[1].material == "RCP");

    // Prefix DIR1 before INV1 is preserved cleanly.
    const ParsedUtilityAttributes pref = ParseUtilityStructureAttributes("DIR1 S SIZE1 12 MAT1 PVC INV1 88.5", 100.0);
    REQUIRE(pref.inverts.size() == 1);
    CHECK(pref.inverts[0].direction == "S");
    CHECK(pref.inverts[0].sizeInches == Catch::Approx(12.0));
    CHECK(pref.inverts[0].material == "PVC");

    // 2. Inverts reserved with TO <otherId> are excluded from fallback matching to an unrelated structure.
    const std::vector<SurveyPoint> resPts = {
        MakePoint(1, 0.0, 0.0, 100.0, "MH INV 95 TO 2 INV 90 TO 3"),
        MakePoint(2, 50.0, 0.0, 100.0, "MH INV 94"),
        MakePoint(3, 0.0, 50.0, 100.0, "MH INV 89"),
        MakePoint(4, 50.0, 50.0, 100.0, "MH INV 88"),
    };
    const std::vector<ManualUtilityPipeLink> resManual = {{1, 4, 12.0, "PVC"}};
    const FieldToFinishResult resBuilt = BuildFieldToFinish(resPts, lib, {}, {}, {}, {}, resManual);
    REQUIRE(resBuilt.utilityNetwork.pipes.size() == 3);
    // Manual link 1 -> 4 must NOT steal Pt 1's TO 2 or TO 3 inverts!
    CHECK_FALSE(resBuilt.utilityNetwork.pipes[0].hasStartInvert);

    // 3. Coincident XY structures (zero-length pipe) produce an undefined-slope Field Review item.
    const std::vector<SurveyPoint> zeroPts = {
        MakePoint(10, 50.0, 50.0, 100.0, "MH INV 95.0"),
        MakePoint(11, 50.0, 50.0, 100.0, "MH INV 96.0"),
    };
    const std::vector<ManualUtilityPipeLink> zeroManual = {{10, 11, 12.0, "PVC"}};
    const FieldToFinishResult zeroBuilt = BuildFieldToFinish(zeroPts, lib, {}, {}, {}, {}, zeroManual);
    REQUIRE(zeroBuilt.utilityNetwork.pipes.size() == 1);
    CHECK_FALSE(zeroBuilt.utilityNetwork.pipes[0].hasSlope);
    const auto zeroRev = RunSurveyFieldReview(zeroPts, lib, zeroBuilt, DefaultFieldReviewThresholds(2));
    bool foundZeroSlope = false;
    for (const FieldReviewItem& it : zeroRev) {
      if (it.kind == ReviewIssueKind::UtilityPipeSlope && it.itemKey == "UTILZERO:10-11") foundZeroSlope = true;
    }
    CHECK(foundZeroSlope);

    // 4. Custom blockName on a utility structure honors explicit RIM override elevation.
    FieldCodeLibrary customLib = lib;
    for (FieldCodeEntry& e : customLib.entries)
      if (e.code == "MH") e.blockName = "CUSTOM_MH";
    const std::vector<SurveyPoint> rimPts = {MakePoint(20, 10.0, 20.0, 99.0, "MH RIM 100.0 INV 94.0")};
    const FieldToFinishResult rimBuilt = BuildFieldToFinish(rimPts, customLib);
    REQUIRE(rimBuilt.symbols.size() == 1);
    CHECK(rimBuilt.symbols[0].z == Catch::Approx(100.0));
  }
}

TEST_CASE("F2F trees from attribute codes, scaled symbols, canopies, species table, and tree table (#1867)",
          "[f2f][survey]") {
  const FieldCodeLibrary lib = DefaultFieldCodeLibrary();

  SECTION("order-independent attributes, multi-trunk ISA DBH, metric units, and verbatim unknown species") {
    const ParsedTreeAttributes a = ParseTreeAttributes("18 OAK", lib.treeSpecies);
    CHECK(a.hasDbh);
    CHECK_FALSE(a.isMetricCm);
    CHECK(a.trunks == std::vector<double>({18.0}));
    CHECK(a.effectiveDbh == Catch::Approx(18.0));
    CHECK(a.speciesCode == "OAK");
    CHECK(a.speciesName == "Oak");
    CHECK_FALSE(a.conifer);

    // Order-independent: species first, diameter second, explicit canopy and condition.
    const ParsedTreeAttributes scanned = ParseTreeAttributes("13.8IN D7.9 HT25.1", lib.treeSpecies);
    CHECK(scanned.effectiveDbh == Catch::Approx(13.8));
    CHECK(scanned.canopyRadius == Catch::Approx(7.9));
    CHECK(scanned.speciesName.empty());
    const ParsedTreeAttributes b = ParseTreeAttributes("LO 24\" D28 GOOD", lib.treeSpecies);
    CHECK(b.effectiveDbh == Catch::Approx(24.0));
    CHECK(b.speciesCode == "LO");
    CHECK(b.speciesName == "Live Oak");
    CHECK(b.hasExplicitCanopy);
    CHECK(b.canopyRadius == Catch::Approx(28.0));
    CHECK(b.condition == "Good");

    // Multi-trunk with '+' and '/' separators compute ISA equivalent DBH sqrt(sum d^2).
    const ParsedTreeAttributes mtPlus = ParseTreeAttributes("12+10+8 OAK DEAD", lib.treeSpecies);
    REQUIRE(mtPlus.trunks.size() == 3);
    CHECK(mtPlus.effectiveDbh == Catch::Approx(std::sqrt(144.0 + 100.0 + 64.0)));
    CHECK(mtPlus.condition == "Dead");

    const ParsedTreeAttributes mtSlash = ParseTreeAttributes("12/10 PN DRIP 18", lib.treeSpecies);
    REQUIRE(mtSlash.trunks.size() == 2);
    CHECK(mtSlash.effectiveDbh == Catch::Approx(std::sqrt(144.0 + 100.0)));
    CHECK(mtSlash.speciesName == "Pine");
    CHECK(mtSlash.conifer);
    CHECK(mtSlash.hasExplicitCanopy);
    CHECK(mtSlash.canopyRadius == Catch::Approx(18.0));

    // Metric drawing defaults bare numbers to cm; explicit CM / IN overrides either way.
    const ParsedTreeAttributes met = ParseTreeAttributes("45 CY", lib.treeSpecies, /*defaultMetric=*/true);
    CHECK(met.isMetricCm);
    CHECK(met.effectiveDbh == Catch::Approx(45.0));
    CHECK(met.speciesName == "Cypress");
    CHECK(met.conifer);

    const ParsedTreeAttributes cmOverride = ParseTreeAttributes("30CM OAK", lib.treeSpecies, /*defaultMetric=*/false);
    CHECK(cmOverride.isMetricCm);
    CHECK(cmOverride.effectiveDbh == Catch::Approx(30.0));

    // Mixed explicit units in a single multi-trunk token convert consistently to the drawing default unit.
    const ParsedTreeAttributes mixedImp = ParseTreeAttributes("12IN+30CM OAK", lib.treeSpecies, /*defaultMetric=*/false);
    CHECK_FALSE(mixedImp.isMetricCm);
    REQUIRE(mixedImp.trunks.size() == 2);
    CHECK(mixedImp.trunks[0] == Catch::Approx(12.0));
    CHECK(mixedImp.trunks[1] == Catch::Approx(30.0 / 2.54));
    CHECK(mixedImp.effectiveDbh == Catch::Approx(std::hypot(12.0, 30.0 / 2.54)));

    const ParsedTreeAttributes mixedMet = ParseTreeAttributes("12IN+30CM OAK", lib.treeSpecies, /*defaultMetric=*/true);
    CHECK(mixedMet.isMetricCm);
    REQUIRE(mixedMet.trunks.size() == 2);
    CHECK(mixedMet.trunks[0] == Catch::Approx(12.0 * 2.54));
    CHECK(mixedMet.trunks[1] == Catch::Approx(30.0));
    CHECK(mixedMet.effectiveDbh == Catch::Approx(std::hypot(12.0 * 2.54, 30.0)));

    // Unknown species pass through verbatim unchanged.
    const ParsedTreeAttributes unk = ParseTreeAttributes("16 MysteriousTree", lib.treeSpecies);
    CHECK(unk.speciesCode.empty());
    CHECK(unk.speciesName == "MysteriousTree");
    CHECK_FALSE(unk.conifer);

    // Custom editable species table expands custom abbreviations.
    const std::vector<TreeSpeciesEntry> customSpecies = {{"BSP", "Blue Spruce", true}};
    const ParsedTreeAttributes cust = ParseTreeAttributes("20 BSP", customSpecies);
    CHECK(cust.speciesCode == "BSP");
    CHECK(cust.speciesName == "Blue Spruce");
    CHECK(cust.conifer);
  }

  SECTION("BuildFieldToFinish scales tree symbols linearly by DBH, computes canopy circles, and formats tree table rows") {
    const std::vector<SurveyPoint> pts = {
        MakePoint(1, 0.0, 0.0, 100.0, "TREE 12 OAK"),
        MakePoint(2, 50.0, 0.0, 100.0, "TREE 24 LO D30 GOOD"),
        MakePoint(3, 100.0, 0.0, 100.0, "TREE 12+10+8 PN DEAD"),
        MakePoint(4, 150.0, 0.0, 100.0, "TREE 16 UnknownSp"),
    };
    const FieldToFinishResult built = BuildFieldToFinish(pts, lib);
    REQUIRE(built.trees.size() == 4);

    // 24" tree has exact 2.0x symbol scale of 12" tree; ratio fallback canopy is 12' for 12" DBH, explicit D30 is 30'.
    CHECK(built.trees[1].symbolScale == Catch::Approx(2.0 * built.trees[0].symbolScale));
    CHECK(built.trees[0].hasCanopy);
    CHECK_FALSE(built.trees[0].canopyFromAttribute);
    CHECK(built.trees[0].canopyRadius == Catch::Approx(12.0));
    CHECK(built.trees[1].canopyFromAttribute);
    CHECK(built.trees[1].canopyRadius == Catch::Approx(30.0));
    CHECK(built.trees[0].labelText == "12\" Oak");
    CHECK(built.trees[1].labelText == "24\" Live Oak (Good)");
    CHECK(built.trees[2].labelText == "12\"+10\"+8\" Pine (Dead)");
    CHECK(built.trees[2].conifer);
    CHECK(built.trees[3].labelText == "16\" UnknownSp");

    // Setting treeCanopyRatio = 0 disables ratio fallback while keeping explicit dripline D30.
    FieldCodeLibrary noRatioLib = lib;
    noRatioLib.treeCanopyRatio = 0.0;
    const FieldToFinishResult noRatioBuilt = BuildFieldToFinish(pts, noRatioLib);
    CHECK_FALSE(noRatioBuilt.trees[0].hasCanopy);
    CHECK(noRatioBuilt.trees[1].hasCanopy);
    CHECK(noRatioBuilt.trees[1].canopyRadius == Catch::Approx(30.0));

    // Metric drawing: 30 cm DBH -> 0.30 m trunk -> 3.60 m fallback canopy radius (12x trunk diameter).
    const std::vector<SurveyPoint> metricPts = {MakePoint(10, 0.0, 0.0, 10.0, "TREE 30 OAK")};
    const FieldToFinishResult metricBuilt =
        BuildFieldToFinish(metricPts, lib, {}, {}, {}, {}, {}, TreeOptions{true, 1.0});
    REQUIRE(metricBuilt.trees.size() == 1);
    CHECK(metricBuilt.trees[0].isMetricCm);
    CHECK(metricBuilt.trees[0].canopyRadius == Catch::Approx(3.6));

    // Custom blockName also scales linearly with DBH (12" -> 1.0x, 24" -> 2.0x).
    FieldCodeLibrary customBlkLib = lib;
    for (FieldCodeEntry& e : customBlkLib.entries)
      if (e.code == "TREE") e.blockName = "CUSTOM_TREE";
    const FieldToFinishResult blkBuilt = BuildFieldToFinish(pts, customBlkLib);
    REQUIRE(blkBuilt.symbols.size() == 4);
    CHECK(blkBuilt.symbols[0].scale == Catch::Approx(1.0));
    CHECK(blkBuilt.symbols[1].scale == Catch::Approx(2.0));

    // Tree table rows format single-stem, multi-trunk ISA equivalent DBH, canopy, and condition.
    const auto rows = BuildTreeTableRows(built.trees, 1, "'");
    REQUIRE(rows.size() == 4);
    CHECK(rows[0].pointIdText == "1");
    CHECK(rows[0].speciesText == "Oak");
    CHECK(rows[0].dbhText == "12\"");
    CHECK(rows[0].canopyText == "12.0' rad");
    CHECK(rows[0].conditionText == "—");
    CHECK(rows[1].speciesText == "Live Oak");
    CHECK(rows[1].canopyText == "30.0' rad");
    CHECK(rows[1].conditionText == "Good");
    CHECK(rows[2].dbhText.find("12\"+10\"+8\"") != std::string::npos);
    CHECK(rows[2].dbhText.find("17.5\" eq") != std::string::npos);
    CHECK(rows[3].speciesText == "UnknownSp");
  }
}

namespace {

/// Builds a compact (<400 byte) valid JPEG + APP1 EXIF fixture in memory for testing both LE and BE byte orders.
std::vector<std::uint8_t> BuildTestJpegWithExif(bool littleEndian, double latDeg, double lonDeg,
                                                const char* dateTimeOrig, std::uint16_t orientation = 1,
                                                bool includeGps = true) {
  std::vector<std::uint8_t> tiff;
  auto pushU16 = [&](std::uint16_t v) {
    if (littleEndian) {
      tiff.push_back(static_cast<std::uint8_t>(v & 0xFF));
      tiff.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFF));
    } else {
      tiff.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFF));
      tiff.push_back(static_cast<std::uint8_t>(v & 0xFF));
    }
  };
  auto pushU32 = [&](std::uint32_t v) {
    if (littleEndian) {
      tiff.push_back(static_cast<std::uint8_t>(v & 0xFF));
      tiff.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFF));
      tiff.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFF));
      tiff.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFF));
    } else {
      tiff.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFF));
      tiff.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFF));
      tiff.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFF));
      tiff.push_back(static_cast<std::uint8_t>(v & 0xFF));
    }
  };
  auto patchU32 = [&](std::size_t off, std::uint32_t v) {
    if (littleEndian) {
      tiff[off] = static_cast<std::uint8_t>(v & 0xFF);
      tiff[off + 1] = static_cast<std::uint8_t>((v >> 8) & 0xFF);
      tiff[off + 2] = static_cast<std::uint8_t>((v >> 16) & 0xFF);
      tiff[off + 3] = static_cast<std::uint8_t>((v >> 24) & 0xFF);
    } else {
      tiff[off] = static_cast<std::uint8_t>((v >> 24) & 0xFF);
      tiff[off + 1] = static_cast<std::uint8_t>((v >> 16) & 0xFF);
      tiff[off + 2] = static_cast<std::uint8_t>((v >> 8) & 0xFF);
      tiff[off + 3] = static_cast<std::uint8_t>(v & 0xFF);
    }
  };
  auto addEntry = [&](std::uint16_t tag, std::uint16_t type, std::uint32_t count, std::uint32_t valOrOff) {
    pushU16(tag);
    pushU16(type);
    pushU32(count);
    pushU32(valOrOff);
  };

  // TIFF header (8 bytes)
  tiff.push_back(littleEndian ? 'I' : 'M');
  tiff.push_back(littleEndian ? 'I' : 'M');
  pushU16(42);
  pushU32(8);

  // IFD0: Orientation (0x0112), ExifIFD (0x8769), optional GPSIFD (0x8825)
  const std::uint16_t ifd0Count = includeGps ? 3 : 2;
  pushU16(ifd0Count);
  // Orientation value stored inline in first 2 bytes of value field
  pushU16(0x0112);
  pushU16(3);
  pushU32(1);
  pushU16(orientation);
  pushU16(0);

  const std::size_t exifPtrOff = tiff.size() + 8;
  addEntry(0x8769, 4, 1, 0);
  std::size_t gpsPtrOff = 0;
  if (includeGps) {
    gpsPtrOff = tiff.size() + 8;
    addEntry(0x8825, 4, 1, 0);
  }
  pushU32(0);  // Next IFD = 0

  // ExifIFD: DateTimeOriginal (0x9003)
  const std::uint32_t exifIfdStart = static_cast<std::uint32_t>(tiff.size());
  patchU32(exifPtrOff, exifIfdStart);
  pushU16(1);
  const std::string dt = dateTimeOrig ? std::string(dateTimeOrig) : std::string("2026:12:28 14:30:00");
  const std::size_t dtPtrOff = tiff.size() + 8;
  addEntry(0x9003, 2, static_cast<std::uint32_t>(dt.size() + 1), 0);
  pushU32(0);
  const std::uint32_t dtValOff = static_cast<std::uint32_t>(tiff.size());
  patchU32(dtPtrOff, dtValOff);
  for (char c : dt) tiff.push_back(static_cast<std::uint8_t>(c));
  tiff.push_back(0);
  if (tiff.size() & 1u) tiff.push_back(0);

  // GPSIFD: LatRef, Lat, LonRef, Lon
  if (includeGps) {
    const std::uint32_t gpsIfdStart = static_cast<std::uint32_t>(tiff.size());
    patchU32(gpsPtrOff, gpsIfdStart);
    pushU16(4);
    // Tag 0x0001 GPSLatitudeRef
    pushU16(0x0001);
    pushU16(2);
    pushU32(2);
    tiff.push_back(latDeg < 0.0 ? 'S' : 'N');
    tiff.push_back(0);
    tiff.push_back(0);
    tiff.push_back(0);
    // Tag 0x0002 GPSLatitude (3 rationals)
    const std::size_t latValPtr = tiff.size() + 8;
    addEntry(0x0002, 5, 3, 0);
    // Tag 0x0003 GPSLongitudeRef
    pushU16(0x0003);
    pushU16(2);
    pushU32(2);
    tiff.push_back(lonDeg < 0.0 ? 'W' : 'E');
    tiff.push_back(0);
    tiff.push_back(0);
    tiff.push_back(0);
    // Tag 0x0004 GPSLongitude (3 rationals)
    const std::size_t lonValPtr = tiff.size() + 8;
    addEntry(0x0004, 5, 3, 0);
    pushU32(0);

    auto pushDms = [&](double degAbs) {
      const double d = std::floor(degAbs);
      const double remM = (degAbs - d) * 60.0;
      const double m = std::floor(remM);
      const double s = (remM - m) * 60.0;
      pushU32(static_cast<std::uint32_t>(d));
      pushU32(1);
      pushU32(static_cast<std::uint32_t>(m));
      pushU32(1);
      pushU32(static_cast<std::uint32_t>(std::llround(s * 10000.0)));
      pushU32(10000);
    };

    patchU32(latValPtr, static_cast<std::uint32_t>(tiff.size()));
    pushDms(std::fabs(latDeg));
    patchU32(lonValPtr, static_cast<std::uint32_t>(tiff.size()));
    pushDms(std::fabs(lonDeg));
  }

  // Wrap in minimal JPEG: SOI + APP1 ("Exif\0\0" + tiff) + EOI
  std::vector<std::uint8_t> jpeg = {0xFF, 0xD8, 0xFF, 0xE1};
  const std::uint16_t segLen = static_cast<std::uint16_t>(2 + 6 + tiff.size());
  jpeg.push_back(static_cast<std::uint8_t>((segLen >> 8) & 0xFF));
  jpeg.push_back(static_cast<std::uint8_t>(segLen & 0xFF));
  jpeg.insert(jpeg.end(), {'E', 'x', 'i', 'f', 0, 0});
  jpeg.insert(jpeg.end(), tiff.begin(), tiff.end());
  jpeg.push_back(0xFF);
  jpeg.push_back(0xD9);
  return jpeg;
}

}  // namespace

TEST_CASE("Field photos: EXIF parsing, filename extraction, and GPS/CRS matching (#1868)", "[f2f][survey][photos]") {
  using namespace GoSurvey::Survey;

  SECTION("EXIF parser reads LE and BE JPEG GPS coordinates, timestamp, and orientation, and survives malformed bytes") {
    const auto leJpeg = BuildTestJpegWithExif(true, 30.267200, -97.743100, "2026:12:28 09:15:42", 6, true);
    const ExifMetadata le = ParseExifFromBytes(leJpeg.data(), leJpeg.size());
    CHECK(le.hasExif);
    CHECK(le.hasGps);
    CHECK(le.latitudeDeg == Catch::Approx(30.2672).margin(1e-5));
    CHECK(le.longitudeDeg == Catch::Approx(-97.7431).margin(1e-5));
    CHECK(le.dateTimeOriginal == "2026-12-28 09:15:42");
    CHECK(le.orientation == 6);

    const auto beJpeg = BuildTestJpegWithExif(false, -33.868800, 151.209300, "2026:07:04 16:00:00", 3, true);
    const ExifMetadata be = ParseExifFromBytes(beJpeg.data(), beJpeg.size());
    CHECK(be.hasExif);
    CHECK(be.hasGps);
    CHECK(be.latitudeDeg == Catch::Approx(-33.8688).margin(1e-5));
    CHECK(be.longitudeDeg == Catch::Approx(151.2093).margin(1e-5));
    CHECK(be.dateTimeOriginal == "2026-07-04 16:00:00");
    CHECK(be.orientation == 3);

    // Truncated & junk buffers never crash.
    const std::vector<std::uint8_t> truncated(leJpeg.begin(), leJpeg.begin() + 24);
    const ExifMetadata bad = ParseExifFromBytes(truncated.data(), truncated.size());
    CHECK_FALSE(bad.hasGps);
    const std::uint8_t junk[] = {0xFF, 0xD8, 0xFF, 0xE1, 0x00, 0x04, 0x00, 0x00};
    CHECK_FALSE(ParseExifFromBytes(junk, sizeof(junk)).hasGps);
  }

  SECTION("filename extractor matches point numbers and ignores camera sequence names") {
    const std::unordered_set<int> known = {1, 2, 12, 214, 215, 305, 123456, 1000000000};
    CHECK(ExtractPointIdFromPhotoFilename("214.jpg", known) == 214);
    CHECK(ExtractPointIdFromPhotoFilename("PT214_2.jpg", known) == 214);
    CHECK(ExtractPointIdFromPhotoFilename("P-214-MH.JPG", known) == 214);
    CHECK(ExtractPointIdFromPhotoFilename("Point_215_lid.png", known) == 215);
    CHECK(ExtractPointIdFromPhotoFilename("MH_305.jpeg", known) == 305);
    CHECK(ExtractPointIdFromPhotoFilename("0214.jpg", known) == 214);
    CHECK(ExtractPointIdFromPhotoFilename("0000000214.jpg", known) == 214);
    CHECK(ExtractPointIdFromPhotoFilename("1000000000.jpg", known) == 1000000000);
    CHECK(ExtractPointIdFromPhotoFilename("MH_123456.jpg", known) == 123456);

    // When the leading/prefixed point ID is absent, NEVER reinterpret its photo suffix (_2) as Pt 2.
    const std::unordered_set<int> onlyTwo = {2};
    int hint214 = 0;
    CHECK_FALSE(ExtractPointIdFromPhotoFilename("214_2.jpg", onlyTwo, &hint214).has_value());
    CHECK(hint214 == 214);
    CHECK_FALSE(ExtractPointIdFromPhotoFilename("PT214_2.jpg", onlyTwo, &hint214).has_value());
    CHECK(hint214 == 214);

    // Standard camera filenames must NOT falsely bind to Pt 1 or Pt 12!
    CHECK_FALSE(ExtractPointIdFromPhotoFilename("IMG_0001.jpg", known).has_value());
    CHECK_FALSE(ExtractPointIdFromPhotoFilename("DSC_0012.jpg", known).has_value());
    CHECK_FALSE(ExtractPointIdFromPhotoFilename("DSC0012.jpg", known).has_value());
    CHECK_FALSE(ExtractPointIdFromPhotoFilename("PXL_20261228_143022.jpg", known).has_value());

    int hint = 0;
    CHECK_FALSE(ExtractPointIdFromPhotoFilename("PT999.jpg", known, &hint).has_value());
    CHECK(hint == 999);
  }

  SECTION("MatchFieldPhotos prioritizes filename, matches GPS with ambiguity check, and flags missing CRS") {
    const std::vector<SurveyPoint> pts = {
        MakePoint(214, 100.0, 200.0, 100.0, "MH"),
        MakePoint(215, 160.0, 200.0, 100.0, "CB"),
        MakePoint(216, 170.0, 200.0, 100.0, "FNC"),
    };

    PhotoCandidateInput byName{"c:/in/PT214_2.jpg", "PT214_2.jpg", {}};
    PhotoCandidateInput byGpsClean{"c:/in/IMG_0001.jpg", "IMG_0001.jpg", {}};
    byGpsClean.exif.hasGps = true;
    byGpsClean.exif.latitudeDeg = 30.0001;
    byGpsClean.exif.longitudeDeg = -97.0001;

    PhotoCandidateInput byGpsTie{"c:/in/IMG_0002.jpg", "IMG_0002.jpg", {}};
    byGpsTie.exif.hasGps = true;
    byGpsTie.exif.latitudeDeg = 30.0002;
    byGpsTie.exif.longitudeDeg = -97.0002;

    PhotoCandidateInput byGpsFar{"c:/in/IMG_0003.jpg", "IMG_0003.jpg", {}};
    byGpsFar.exif.hasGps = true;
    byGpsFar.exif.latitudeDeg = 30.0009;
    byGpsFar.exif.longitudeDeg = -97.0009;

    // 1. Without a CRS: filename matches, GPS photos are skipped and flagged.
    PhotoMatchOptions noCrs;
    const PhotoMatchReport rNoCrs = MatchFieldPhotos({byName, byGpsClean}, pts, noCrs);
    CHECK_FALSE(rNoCrs.crsAvailable);
    CHECK(rNoCrs.skippedGpsForMissingCrs);
    CHECK(rNoCrs.matchedCount == 1);
    CHECK(rNoCrs.unmatchedCount == 1);
    CHECK(rNoCrs.entries[0].matchedPointId == 214);
    CHECK(rNoCrs.entries[0].source == PhotoMatchSource::Filename);
    CHECK(rNoCrs.entries[1].status == PhotoMatchStatus::Unmatched);

    // 2. With CRS projector: clean GPS matches Pt 214, tie between 215 & 216 flags Ambiguous, far shot is Unmatched.
    PhotoMatchOptions withCrs;
    withCrs.maxGpsDistance = 25.0;
    withCrs.wgs84ToLocal = [](double lon, double lat, double* outX, double* outY) {
      if (std::fabs(lat - 30.0001) < 1e-5) { *outX = 103.0; *outY = 200.0; return true; }  // 3 ft from Pt 214
      if (std::fabs(lat - 30.0002) < 1e-5) { *outX = 164.5; *outY = 200.0; return true; }  // 4.5 ft to 215, 5.5 ft to 216 -> tie!
      if (std::fabs(lat - 30.0009) < 1e-5) { *outX = 400.0; *outY = 400.0; return true; }  // far away
      (void)lon;
      return false;
    };
    const PhotoMatchReport rCrs = MatchFieldPhotos({byName, byGpsClean, byGpsTie, byGpsFar}, pts, withCrs);
    CHECK(rCrs.crsAvailable);
    CHECK_FALSE(rCrs.skippedGpsForMissingCrs);
    CHECK(rCrs.matchedCount == 2);
    CHECK(rCrs.ambiguousCount == 1);
    CHECK(rCrs.unmatchedCount == 1);
    CHECK(rCrs.entries[1].status == PhotoMatchStatus::Matched);
    CHECK(rCrs.entries[1].source == PhotoMatchSource::ExifGps);
    CHECK(rCrs.entries[1].matchedPointId == 214);
    CHECK(rCrs.entries[1].matchedDistance == Catch::Approx(3.0));
    CHECK(rCrs.entries[2].status == PhotoMatchStatus::Ambiguous);
    REQUIRE(rCrs.entries[2].candidates.size() >= 2);
    CHECK(rCrs.entries[2].candidates[0].pointId == 215);
    CHECK(rCrs.entries[2].candidates[1].pointId == 216);
    CHECK(rCrs.entries[3].status == PhotoMatchStatus::Unmatched);

    // 3. Spatial tie breaks cleanly when EXIF DateTimeOriginal matches one shot's timestamp.
    byGpsTie.exif.dateTimeOriginal = "2026-12-28 10:15:10";
    withCrs.pointTimestampsIso[215] = "2026-12-28 08:30:00";
    withCrs.pointTimestampsIso[216] = "2026-12-28 10:15:00";
    const PhotoMatchReport rTimed = MatchFieldPhotos({byGpsTie}, pts, withCrs);
    CHECK(rTimed.matchedCount == 1);
    CHECK(rTimed.ambiguousCount == 0);
    CHECK(rTimed.entries[0].status == PhotoMatchStatus::Matched);
    CHECK(rTimed.entries[0].matchedPointId == 216);
  }
}

TEST_CASE("Field Day Replay parses timestamps and builds chronological timeline (#1869)", "[f2f][replay]") {
  using namespace GoSurvey::Survey;

  SECTION("Timestamp normalization handles ISO, EXIF, US, RW5 DT/TM, and rejects invalid dates") {
    std::string iso;
    std::int64_t sec1 = 0, sec2 = 0;
    REQUIRE(ParseFieldTimestampIso("2026-05-14T09:15:32.450Z", {}, &iso, &sec1));
    CHECK(iso == "2026-05-14 09:15:32");

    REQUIRE(ParseFieldTimestampIso("2026:05:14 09:16:32", {}, &iso, &sec2));
    CHECK(iso == "2026-05-14 09:16:32");
    CHECK(sec2 - sec1 == 60);

    REQUIRE(ParseFieldTimestampIso("05/14/2026 1:05:09 PM", {}, &iso));
    CHECK(iso == "2026-05-14 13:05:09");

    std::string ymd;
    REQUIRE(ExtractFieldDateYmd("DT05-14-2026", &ymd));
    CHECK(ymd == "2026-05-14");
    REQUIRE(ParseFieldTimestampIso("TM08:30:15", ymd, &iso));
    CHECK(iso == "2026-05-14 08:30:15");

    CHECK_FALSE(ParseFieldTimestampIso("2026-02-30 10:00:00", {}, &iso));
    CHECK_FALSE(ParseFieldTimestampIso("2026-13-01 10:00:00", {}, &iso));
    CHECK_FALSE(ParseFieldTimestampIso("2026-05-14 25:00:00", {}, &iso));
    CHECK_FALSE(ParseFieldTimestampIso("not a timestamp", {}, &iso));
  }

  SECTION("Chronological sorting detects out-of-sequence IDs, lunch gaps, setup moves, and filters") {
    std::vector<SurveyPoint> pts;
    auto addPt = [&](int id, double e, double n, const char* code, const char* ts, int order, int setup) {
      SurveyPoint p = MakePoint(id, e, n, 100.0, code);
      p.capturedAtIso = ts;
      p.shotOrder = order;
      p.setupNumber = setup;
      pts.push_back(p);
    };
    // Stored in point-ID order, NOT capture order: Pt 103 was actually shot AFTER Pt 105 (out-of-sequence!),
    // followed by a 45-minute lunch break, then a move to Setup 2.
    addPt(101, 0.0, 0.0, "EP1 BEG", "2026-05-14 08:30:00", 1, 1);
    addPt(102, 20.0, 0.0, "EP1", "2026-05-14 08:32:00", 2, 1);
    addPt(103, 60.0, 10.0, "MH", "2026-05-14 08:36:00", 4, 1);     // out-of-sequence!
    addPt(105, 40.0, 0.0, "EP1 END", "2026-05-14 08:34:00", 3, 1);
    addPt(106, 80.0, 20.0, "BLDG1 BEG", "2026-05-14 09:21:00", 5, 1);  // 45m gap (lunch/break)
    addPt(107, 120.0, 40.0, "BLDG1", "2026-05-14 09:40:00", 6, 2);     // 19m gap + setup move
    addPt(108, 150.0, 60.0, "TREE 12 OAK", "2026-05-14 09:45:00", 7, 0);  // GNSS shot

    const FieldReplayTimeline tl = BuildFieldReplayTimeline(pts);
    REQUIRE(tl.hasRealTimestamps);
    REQUIRE(tl.shots.size() == 7);
    CHECK(tl.shots[0].pointId == 101);
    CHECK(tl.shots[1].pointId == 102);
    CHECK(tl.shots[2].pointId == 105);
    CHECK(tl.shots[3].pointId == 103);
    CHECK(tl.shots[3].isOutOfSequence);
    CHECK(tl.outOfSequenceCount == 1);
    REQUIRE(tl.outOfSequenceShotIndices.size() == 1);
    CHECK(tl.outOfSequenceShotIndices[0] == 3);

    // Gaps >= 15 min: 45m break before Pt 106, and 19m setup move before Pt 107.
    REQUIRE(tl.gaps.size() == 2);
    CHECK(tl.gaps[0].durationSeconds == 45 * 60);
    CHECK_FALSE(tl.gaps[0].isSetupMove);
    CHECK(tl.shots[4].startsNewSegment);
    CHECK(tl.gaps[1].durationSeconds == 19 * 60);
    CHECK(tl.gaps[1].isSetupMove);
    CHECK(tl.shots[5].startsNewSegment);
    CHECK(tl.shots[6].isSetupChangeAfterPrev);
    CHECK(tl.shots[6].startsNewSegment);

    // Click-to-jump and scrubber fraction lookup
    CHECK(FindFieldReplayShotByPointId(tl, 103) == 3);
    CHECK(FindFieldReplayShotAtFraction(tl, 0.0) == 0);
    CHECK(FindFieldReplayShotAtFraction(tl, 1.0) == 6);

    // Filter by Setup 2 keeps all setups in dropdown list but only Setup 2 shots in timeline.
    FieldReplayOptions s2Opts;
    s2Opts.setupFilter = 2;
    const FieldReplayTimeline tlS2 = BuildFieldReplayTimeline(pts, nullptr, s2Opts);
    REQUIRE(tlS2.shots.size() == 1);
    CHECK(tlS2.shots[0].pointId == 107);
    CHECK(tlS2.setups.size() == 3);  // Setup 1, Setup 2, GNSS

    // Appended untimestamped control point breaks trail segment and is not falsely flagged out-of-sequence.
    addPt(2, -10.0, 0.0, "BS", "", 0, 0);
    const FieldReplayTimeline tlMixed = BuildFieldReplayTimeline(pts);
    REQUIRE(tlMixed.shots.size() == 8);
    CHECK(tlMixed.shots.back().pointId == 2);
    CHECK_FALSE(tlMixed.shots.back().hasTimestamp);
    CHECK(tlMixed.shots.back().startsNewSegment);
    CHECK_FALSE(tlMixed.shots.back().isOutOfSequence);
    CHECK(tlMixed.outOfSequenceCount == 1);
  }

  SECTION("Timezone offsets, partial timestamps, coincident ticks, zero-span mix, and multi-setup re-observations") {
    // 1. Timezone offsets normalize consistently: 09:00+02:00 (07:00Z) precedes 08:00Z.
    std::string isoA, isoB;
    std::int64_t secA = 0, secB = 0;
    REQUIRE(ParseFieldTimestampIso("2026-05-14T09:00:00+02:00", {}, &isoA, &secA));
    REQUIRE(ParseFieldTimestampIso("2026-05-14T08:00:00Z", {}, &isoB, &secB));
    CHECK(isoA == "2026-05-14 07:00:00");
    CHECK(isoB == "2026-05-14 08:00:00");
    CHECK(secA + 3600 == secB);

    // 2. Partial timestamps keep known shotOrder (1[08:00], 2[none], 3[08:05] -> 1, 2, 3).
    std::vector<SurveyPoint> partial;
    auto pushP = [&](int id, const char* ts, int order, int setup) {
      SurveyPoint p = MakePoint(id, id * 10.0, 0.0, 100.0, "EP1");
      p.capturedAtIso = ts;
      p.shotOrder = order;
      p.setupNumber = setup;
      partial.push_back(p);
    };
    pushP(101, "2026-05-14 08:00:00", 1, 1);
    pushP(102, "", 2, 1);
    pushP(103, "2026-05-14 08:05:00", 3, 1);
    const FieldReplayTimeline tlPartial = BuildFieldReplayTimeline(partial);
    REQUIRE(tlPartial.shots.size() == 3);
    CHECK(tlPartial.shots[0].pointId == 101);
    CHECK(tlPartial.shots[1].pointId == 102);
    CHECK(tlPartial.shots[2].pointId == 103);
    CHECK(tlPartial.outOfSequenceCount == 0);

    // 3. Coincident timestamps remain strictly monotonic and last shot is reachable at fraction 1.0.
    std::vector<SurveyPoint> tied;
    for (int i = 0; i < 4; ++i) {
      SurveyPoint p = MakePoint(200 + i, i * 10.0, 0.0, 100.0, "EP1");
      p.capturedAtIso = (i < 2) ? "2026-05-14 08:00:00" : "2026-05-14 08:10:00";
      p.shotOrder = i + 1;
      tied.push_back(p);
    }
    const FieldReplayTimeline tlTied = BuildFieldReplayTimeline(tied);
    REQUIRE(tlTied.shots.size() == 4);
    for (std::size_t i = 1; i < tlTied.shots.size(); ++i) {
      CHECK(tlTied.shots[i].timelineFraction > tlTied.shots[i - 1].timelineFraction);
    }
    CHECK(FindFieldReplayShotAtFraction(tlTied, 1.0) == 3);

    // 4. Zero-span timestamped + untimestamped points stay monotonic (no backward jump to 0.93).
    std::vector<SurveyPoint> zeroSpan;
    for (int i = 0; i < 10; ++i) {
      SurveyPoint p = MakePoint(300 + i, i * 5.0, 0.0, 100.0, "EP1");
      p.capturedAtIso = "2026-05-14 09:00:00";
      p.shotOrder = i + 1;
      zeroSpan.push_back(p);
    }
    SurveyPoint untimed = MakePoint(399, 99.0, 0.0, 100.0, "CTRL");
    zeroSpan.push_back(untimed);
    const FieldReplayTimeline tlZero = BuildFieldReplayTimeline(zeroSpan);
    REQUIRE(tlZero.shots.size() == 11);
    for (std::size_t i = 1; i < tlZero.shots.size(); ++i) {
      CHECK(tlZero.shots[i].timelineFraction > tlZero.shots[i - 1].timelineFraction);
    }

    // 5. Multi-setup re-observation of the same point ID in rawBook emits BOTH events.
    rawobs::RawObservationBook book;
    rawobs::RawSetup s1; s1.setupNumber = 1; s1.occupiedName = "1"; book.setups.push_back(s1);
    rawobs::RawSetup s2; s2.setupNumber = 2; s2.occupiedName = "2"; book.setups.push_back(s2);
    rawobs::RawShot sh1;
    sh1.pointId = 101; sh1.setupIndex = 0; sh1.computed = true; sh1.shotOrder = 1;
    sh1.timestampIso = "2026-05-14 08:10:00"; sh1.computedEasting = 10.0; sh1.computedNorthing = 10.0;
    rawobs::RawShot sh2;
    sh2.pointId = 101; sh2.setupIndex = 1; sh2.computed = true; sh2.shotOrder = 2;
    sh2.timestampIso = "2026-05-14 09:10:00"; sh2.computedEasting = 10.1; sh2.computedNorthing = 10.0;
    book.shots = {sh1, sh2};
    SurveyPoint pt101 = MakePoint(101, 10.1, 10.0, 100.0, "MON");
    pt101.capturedAtIso = "2026-05-14 09:10:00"; pt101.shotOrder = 2; pt101.setupNumber = 2;
    const FieldReplayTimeline tlReobs = BuildFieldReplayTimeline({pt101}, &book);
    REQUIRE(tlReobs.shots.size() == 2);
    CHECK(tlReobs.shots[0].setupNumber == 1);
    CHECK(tlReobs.shots[1].setupNumber == 2);
    FieldReplayOptions f1; f1.setupFilter = 1;
    const FieldReplayTimeline tlS1Only = BuildFieldReplayTimeline({pt101}, &book, f1);
    REQUIRE(tlS1Only.shots.size() == 1);
    CHECK(tlS1Only.shots[0].setupNumber == 1);
  }

  SECTION("Untimestamped drawings fall back cleanly to capture order") {
    std::vector<SurveyPoint> pts;
    SurveyPoint a = MakePoint(200, 0.0, 0.0, 10.0, "EP1");
    a.shotOrder = 2;
    SurveyPoint b = MakePoint(100, 10.0, 0.0, 10.0, "EP1");
    b.shotOrder = 1;
    pts.push_back(a);
    pts.push_back(b);

    const FieldReplayTimeline tl = BuildFieldReplayTimeline(pts);
    CHECK_FALSE(tl.hasRealTimestamps);
    REQUIRE(tl.shots.size() == 2);
    CHECK(tl.shots[0].pointId == 100);
    CHECK(tl.shots[1].pointId == 200);
    CHECK(tl.shots[0].timelineFraction == Catch::Approx(0.0));
    CHECK(tl.shots[1].timelineFraction == Catch::Approx(1.0));
  }
}

// Regression tests for LSA Editor raw observation preservation and reduction (issue #1937).

#include <catch2/catch_test_macros.hpp>
#include "TraverseTestApprox.hpp"

#include "CadCommands.hpp"
#include "TraverseActions.hpp"
#include "GoSurvey/Survey/TraverseCalc.hpp"
#include "GoSurvey/Survey/TraverseLeastSquares.hpp"
#include <GoSurvey/IO/FbkImportPublic.hpp>
#include <GoSurvey/IO/JobXmlImportPublic.hpp>
#include <GoSurvey/IO/Rw5ImportPublic.hpp>
#include <GoSurvey/IO/TraverseCommandLangPublic.hpp>
#include <GoSurvey/IO/TraverseIoPublic.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>

TEST_CASE("Raw shot provenance survives appending another source", "[traverse][issue1937]") {
    TraverseData first;
    first.startStationId = 1;
    first.legs.emplace_back().stationId = 2;
    TraverseMeasSet shot;
    shot.hasF1 = true;
    shot.f1SourceLine = 1;
    first.legs.front().rawSets.push_back(shot);
    TraverseData second = first;
    first.rawSourceFiles.push_back({"first.rw5", "RW5", "first shot\n"});
    second.rawSourceFiles.push_back({"second.rw5", "RW5", "second shot\n"});
    TraverseAppendImported(first, std::move(second));
    REQUIRE(first.rawSourceFiles.size() == 2);
    REQUIRE(first.legs.size() == 2);
    CHECK(first.legs[0].rawSets.front().sourceFileIndex == 0);
    CHECK(first.legs[1].rawSets.front().sourceFileIndex == 1);
    CHECK(first.legs[1].rawSets.front().f1SourceLine == 1);
}

TEST_CASE("Appending imports preserves a serializable chain and source comments", "[traverse][issue1937]") {
    const std::string chain = "STATION 1 0 0 0\nBEARING 0\nSTN 1 2\nHANG REF 1 2 0\nHDIST 1 2 100\n"
                              "STN 2 3\nHANG 1 2 3 180\nHDIST 2 3 100\n";
    TraverseData first, second, parsed;
    LsaWeights weights;
    std::string error;
    REQUIRE(travcmd::Parse(chain, first, weights, error));
    REQUIRE(travcmd::Parse(chain + "// second file note\n", second, weights, error));
    TraverseAppendImported(first, std::move(second));
    const std::string text = travcmd::Serialize(first, weights);
    REQUIRE(text.find("second file note") != std::string::npos);
    INFO(error);
    REQUIRE(travcmd::Parse(text, parsed, weights, error));
    REQUIRE(parsed.legs.size() == 4);
}

TEST_CASE("Raw instrument heights and fallback corrections survive a command round trip", "[traverse][issue1937]") {
    const std::string commands = "STATION 1 0 0 0\nBEARING 0\nSTN 1 2\n"
        "F1 1 2 1 0 100 90 HI 5 HT 4\nF2 1 2 1 180 100 270 HI 7 HT 4\n"
        "PRISM 1 2 0.025 0\nSTN 1 3 SIDE\nHANG REF 1 3 90\nSDIST 1 3 100\n"
        "VANG 1 3 90\nHEIGHTS 1 3 - 0\nPRISM 1 3 0.05 0\n";
    TraverseData data;
    LsaWeights weights;
    std::string error;
    REQUIRE(travcmd::Parse(commands, data, weights, error));
    REQUIRE(travcmd::Parse(travcmd::Serialize(data, weights), data, weights, error));
    data.applyCurvRefCorr = false;
    auto& leg = data.legs.front();
    ReduceLegFromSets(leg);
    ComputeTraverse(data);
    CHECK(leg.rawSets.front().f1InstrumentHeight == Approx(5.0));
    CHECK(leg.rawSets.front().f2InstrumentHeight == Approx(7.0));
    CHECK(leg.computedDeltaZ == Approx(2.0));
    CHECK(leg.prismConstant == Approx(0.025));
    REQUIRE(data.sideShots.size() == 1);
    CHECK(data.sideShots.front().hasTargetHeight);
    CHECK_FALSE(data.sideShots.front().hasInstrumentHeight);
    CHECK(data.sideShots.front().prismConstant == Approx(0.05));
}

TEST_CASE("FbkImport retains unmatched F1/F2 observations and per-observation rod height changes without shifting",
          "[fbk][issue1937]") {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "gosurvey-issue1937";
    std::filesystem::create_directories(dir);
    const std::string path = (dir / "heights_and_faces.fbk").string();
    {
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        f << "UNITS FOOT DMS\n"
          << "NEZ \"A\" 1000.0 1000.0 100.0\n"
          << "NEZ \"REF\" 1100.0 1000.0 100.0\n"
          << "STN \"A\" 5.000\n"
          << "BS \"REF\" 0.00000\n"
          // Set 1 F1 has NO prior PRISM line -> target height must stay explicitly absent (not shifted from Set 2).
          << "F1 VA \"B\" 90.00000 100.000 90.00000\n"
          << "PRISM 4.500\n"
          << "F1 VA \"B\" 90.00000 100.000 90.00000\n"
          << "PRISM 5.500\n"
          << "F2 VA \"B\" 270.00000 100.000 270.00000\n"
          // Extra unmatched F2 shot with another rod height change.
          << "PRISM 6.000\n"
          << "F2 VA \"B\" 270.00000 100.000 270.00000\n"
          << "STN \"B\" 5.000\nBS \"A\" 0.00000\n"
          << "F1 VA \"A\" 0.00000 100.000 90.00000\n"
          << "F2 VA \"A\" 180.00000 100.000 270.00000\n";
    }

    TraverseData td;
    std::string err;
    REQUIRE(FbkImport(path.c_str(), td, err));
    REQUIRE(td.legs.size() == 1);
    const TraverseLeg& leg = td.legs[0];
    REQUIRE(leg.rawSets.size() == 2);

    // Set 1: F1 had no PRISM yet; F2 had PRISM 5.500.
    CHECK(leg.rawSets[0].hasF1);
    CHECK_FALSE(leg.rawSets[0].hasF1TargetHeight);
    CHECK_FALSE(leg.rawSets[0].hasF1PrismConstant);
    CHECK(leg.rawSets[0].hasF2);
    CHECK(leg.rawSets[0].hasF2TargetHeight);
    CHECK(leg.rawSets[0].f2TargetHeight == Approx(5.5));
    CHECK_FALSE(leg.rawSets[0].hasF2PrismConstant);

    // Set 2: F1 had PRISM 4.500; F2 had PRISM 6.000.
    CHECK(leg.rawSets[1].hasF1);
    CHECK(leg.rawSets[1].hasF1TargetHeight);
    CHECK(leg.rawSets[1].f1TargetHeight == Approx(4.5));
    CHECK(leg.rawSets[1].hasF2);
    CHECK(leg.rawSets[1].hasF2TargetHeight);
    CHECK(leg.rawSets[1].f2TargetHeight == Approx(6.0));
    CHECK(leg.targetHeight == Approx((4.5 + 5.5 + 6.0) / 3.0));
    REQUIRE(td.sideShots.size() == 1);
    CHECK(td.sideShots.front().isCheckShot);
    REQUIRE(td.sideShots.front().rawSets.size() == 1);
    CHECK(td.sideShots.front().rawSets.front().hasF1);
    CHECK(td.sideShots.front().rawSets.front().hasF2);
    LsaWeights weights;
    REQUIRE(travcmd::Parse(travcmd::Serialize(td, weights), td, weights, err));
    REQUIRE(td.sideShots.size() == 1);
    CHECK(td.sideShots.front().rawSets.front().hasF2);
}

TEST_CASE("JobXmlImport preserves raw F1/F2 sets and per-shot target height and prism constant changes",
          "[jobxml][issue1937]") {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "gosurvey-issue1937";
    std::filesystem::create_directories(dir);
    const std::string path = (dir / "raw_sets_prism.jxl").string();
    {
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        f << "<JOBFile><FieldBook>\n"
          << "  <TargetRecord ID=\"T1\"><TargetHeight>1.500</TargetHeight><PrismConstant>-0.030</PrismConstant></TargetRecord>\n"
          << "  <TargetRecord ID=\"T2\"><TargetHeight>2.100</TargetHeight><PrismConstant>0.000</PrismConstant></TargetRecord>\n"
          << "  <StationRecord ID=\"S1\"><StationName>A</StationName><TheodoliteHeight>1.600</TheodoliteHeight></StationRecord>\n"
          << "  <BackBearingRecord ID=\"B1\"><Station>A</Station><BackSight>REF</BackSight><Face1HorizontalCircle>0.0</Face1HorizontalCircle></BackBearingRecord>\n"
          << "  <PointRecord ID=\"P1\"><Name>B</Name><StationID>S1</StationID><BackBearingID>B1</BackBearingID><TargetID>T1</TargetID>"
          << "<Circle><HorizontalCircle>90.0</HorizontalCircle><VerticalCircle>90.0</VerticalCircle><EDMDistance>30.510</EDMDistance><Face>Face1</Face></Circle></PointRecord>\n"
          << "  <PointRecord ID=\"P2\"><Name>B</Name><StationID>S1</StationID><BackBearingID>B1</BackBearingID><TargetID>T2</TargetID>"
          << "<Circle><HorizontalCircle>270.0</HorizontalCircle><VerticalCircle>270.0</VerticalCircle><EDMDistance>30.480</EDMDistance><Face>Face2</Face></Circle></PointRecord>\n"
          // Unmatched Face1 with no TargetID -> height and prism constant stay absent.
          << "  <PointRecord ID=\"P3\"><Name>B</Name><StationID>S1</StationID><BackBearingID>B1</BackBearingID>"
          << "<Circle><HorizontalCircle>90.0</HorizontalCircle><VerticalCircle>90.0</VerticalCircle><EDMDistance>30.480</EDMDistance><Face>Face1</Face></Circle></PointRecord>\n"
          << "  <StationRecord ID=\"S2\"><StationName>B</StationName></StationRecord>\n"
          << "</FieldBook><Reductions>\n"
          << "  <Point><Name>A</Name><Grid><North>0</North><East>0</East><Elevation>0</Elevation></Grid></Point>\n"
          << "  <Point><Name>REF</Name><Grid><North>100</North><East>0</East><Elevation>0</Elevation></Grid></Point>\n"
          << "</Reductions></JOBFile>\n";
    }

    TraverseData td;
    std::string err;
    REQUIRE(JobXmlImport(path.c_str(), td, err));
    REQUIRE(td.legs.size() == 1);
    const TraverseLeg& leg = td.legs[0];
    REQUIRE(leg.rawSets.size() == 2);
    CHECK(leg.hasBacksightCircle);
    CHECK(leg.rawSets[0].hasF1);
    CHECK(leg.rawSets[0].hasF2);
    CHECK(leg.rawSets[0].hasF1TargetHeight);
    CHECK(leg.rawSets[0].f1TargetHeight == Approx(1.5 / 0.3048));
    CHECK(leg.rawSets[0].hasF1PrismConstant);
    CHECK(leg.rawSets[0].f1PrismConstant == Approx(-0.030 / 0.3048));
    CHECK(leg.rawSets[0].hasF2TargetHeight);
    CHECK(leg.rawSets[0].f2TargetHeight == Approx(2.1 / 0.3048));
    CHECK(leg.rawSets[0].hasF2PrismConstant);
    CHECK(leg.rawSets[0].f2PrismConstant == Approx(0.0));

    CHECK(leg.rawSets[1].hasF1);
    CHECK_FALSE(leg.rawSets[1].hasF2);
    CHECK_FALSE(leg.rawSets[1].hasF1TargetHeight);
    CHECK_FALSE(leg.rawSets[1].hasF1PrismConstant);

    // Each observation's corrected slope distance is exactly 30.48 m = 100.0 ft.
    CHECK((leg.slopeDist + (leg.hasPrismConstant ? leg.prismConstant : 0.0)) == Approx(100.0).margin(1e-9));
}

TEST_CASE("Rw5Import retains multi-face TR sets and changing LS rod heights without inventing prism constants",
          "[rw5][issue1937]") {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "gosurvey-issue1937";
    std::filesystem::create_directories(dir);
    const std::string path = (dir / "multi_face.rw5").string();
    {
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        f << "OC,OP1,N 1000.0,E 1000.0,EL100.0\n"
          << "BK,OP1,BP0,BS0.0000,BC0.0000\n"
          << "LS,HI5.000,HR4.500\n"
          << "TR,OP1,FP2,AR90.0000,ZE90.0000,SD100.000\n"
          << "LS,HI6.000,HR5.500\n"
          << "TR,OP1,FP2,AR270.0000,ZE270.0000,SD100.000\n";
    }

    TraverseData td;
    std::string err;
    REQUIRE(Rw5Import(path.c_str(), td, err));
    REQUIRE(td.legs.size() == 1);
    const TraverseLeg& leg = td.legs[0];
    REQUIRE(leg.rawSets.size() == 1);
    CHECK(leg.rawSets[0].hasF1);
    CHECK(leg.rawSets[0].hasF2);
    CHECK(leg.rawSets[0].hasF1TargetHeight);
    CHECK(leg.rawSets[0].f1TargetHeight == Approx(4.5));
    CHECK(leg.rawSets[0].hasF2TargetHeight);
    CHECK(leg.rawSets[0].f2TargetHeight == Approx(5.5));
    CHECK(leg.rawSets[0].hasF1InstrumentHeight);
    CHECK(leg.rawSets[0].f1InstrumentHeight == Approx(5.0));
    CHECK(leg.rawSets[0].hasF2InstrumentHeight);
    CHECK(leg.rawSets[0].f2InstrumentHeight == Approx(6.0));
    CHECK_FALSE(leg.rawSets[0].hasF1PrismConstant);
    CHECK_FALSE(leg.rawSets[0].hasF2PrismConstant);
    CHECK(leg.targetHeight == Approx(5.0));
}

TEST_CASE("TraverseCommandLang and TraverseIo round-trip raw F1/F2 sets, HT/PC changes, and explicit absences",
          "[traverse][io][issue1937]") {
    TraverseData td;
    td.startStationId = 1;
    td.startEasting = 1000.0;
    td.startNorthing = 2000.0;
    td.startElevation = 50.0;
    td.startBearingDeg = 0.0;
    td.hasStartBearing = true;
    td.metersPerUnit = 1.0;

    TraverseLeg leg;
    leg.stationId = 2;
    leg.description = "FS2";
    leg.hasBacksightCircle = true;
    leg.backsightCircleDeg = 10.0;
    leg.instrumentHeight = 1.5;
    leg.hasInstrumentHeight = true;

    TraverseMeasSet s1;
    s1.setNo = 1;
    s1.hasF1 = true; s1.f1HzDec = 100.0; s1.f1Sd = 100.05; s1.f1VaDec = 90.0;
    s1.hasF1TargetHeight = true; s1.f1TargetHeight = 1.4;
    s1.hasF1PrismConstant = true; s1.f1PrismConstant = -0.05;
    s1.hasF2 = true; s1.f2HzDec = 280.0; s1.f2Sd = 100.0; s1.f2VaDec = 270.0;
    s1.hasF2TargetHeight = true; s1.f2TargetHeight = 1.6;
    s1.hasF2PrismConstant = true; s1.f2PrismConstant = 0.0;  // explicit 0.0 must stay present!
    leg.rawSets.push_back(s1);

    TraverseMeasSet s2;
    s2.setNo = 2;
    s2.hasF1 = true; s2.f1HzDec = 100.0; s2.f1Sd = 100.0; s2.f1VaDec = 90.0;
    s2.hasF1TargetHeight = false;
    s2.hasF1PrismConstant = false;
    leg.rawSets.push_back(s2);

    ReduceLegFromSets(leg);
    td.legs.push_back(leg);

    LsaWeights weights;
    const std::string text = travcmd::Serialize(td, weights);
    CHECK(text.find("BS") != std::string::npos);
    CHECK(text.find("F1") != std::string::npos);
    CHECK(text.find("F2") != std::string::npos);
    CHECK(text.find("HT") != std::string::npos);
    CHECK(text.find("PC") != std::string::npos);

    TraverseData parsed;
    LsaWeights parsedWeights;
    std::string err;
    REQUIRE(travcmd::Parse(text, parsed, parsedWeights, err));
    REQUIRE(parsed.legs.size() == 1);
    REQUIRE(parsed.legs[0].rawSets.size() == 2);
    CHECK(parsed.legs[0].rawSets[0].hasF1TargetHeight);
    CHECK(parsed.legs[0].rawSets[0].f1TargetHeight == Approx(1.4));
    CHECK(parsed.legs[0].rawSets[0].hasF1PrismConstant);
    CHECK(parsed.legs[0].rawSets[0].f1PrismConstant == Approx(-0.05));
    CHECK(parsed.legs[0].rawSets[0].hasF2PrismConstant);
    CHECK(parsed.legs[0].rawSets[0].f2PrismConstant == Approx(0.0));
    CHECK_FALSE(parsed.legs[0].rawSets[1].hasF1TargetHeight);
    CHECK_FALSE(parsed.legs[0].rawSets[1].hasF1PrismConstant);
    CHECK_FALSE(parsed.legs[0].rawSets[1].hasF2);
    CHECK(parsed.legs[0].horizAngleDeg == Approx(90.0));
    CHECK((parsed.legs[0].slopeDist + parsed.legs[0].prismConstant) == Approx(100.0).margin(1e-9));

    // Malformed raw lines are rejected cleanly.
    CHECK_FALSE(travcmd::Parse("STATION 1 0 0 0\nSTN 1 2\nF1 1 2 1 90 100 90\nF1 1 2 1 91 100 90\n", parsed, parsedWeights, err));
    CHECK_FALSE(travcmd::Parse("STATION 1 0 0 0\nSTN 1 2\nF1 1 2 0 90 100 90\n", parsed, parsedWeights, err));
    CHECK_FALSE(travcmd::Parse("STATION 1 0 0 0\nSTN 1 2\nF1 1 2 1 90 -5 90\n", parsed, parsedWeights, err));
    CHECK_FALSE(travcmd::Parse("STATION 1 0 0 0\nSTN 1 2\nF1 1 2 1 90 100 90 BAD 1\n", parsed, parsedWeights, err));

    // .gstrav round-trip + unit conversion scales raw target heights and prism constants too.
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "gosurvey-issue1937";
    std::filesystem::create_directories(dir);
    const std::string gstravPath = (dir / "raw_meta.gstrav").string();
    REQUIRE(traverseio::Save(gstravPath, td, weights, err));
    TraverseData reloaded;
    LsaWeights reloadedWeights;
    REQUIRE(traverseio::Load(gstravPath, reloaded, reloadedWeights, err));
    REQUIRE(reloaded.legs.size() == 1);
    REQUIRE(reloaded.legs[0].rawSets.size() == 2);
    CHECK(reloaded.legs[0].rawSets[0].hasF1TargetHeight);
    CHECK(reloaded.legs[0].rawSets[0].f1TargetHeight == Approx(1.4));
    CHECK(reloaded.legs[0].rawSets[0].hasF1PrismConstant);
    CHECK(reloaded.legs[0].rawSets[0].f1PrismConstant == Approx(-0.05));
    CHECK(reloaded.legs[0].rawSets[0].hasF2PrismConstant);
    CHECK(reloaded.legs[0].rawSets[0].f2PrismConstant == Approx(0.0));
    CHECK_FALSE(reloaded.legs[0].rawSets[1].hasF1TargetHeight);
    CHECK_FALSE(reloaded.legs[0].rawSets[1].hasF1PrismConstant);

    TraverseConvertImportedUnits(reloaded, 0.3048);
    CHECK(reloaded.legs[0].rawSets[0].f1TargetHeight == Approx(1.4 / 0.3048));
    CHECK(reloaded.legs[0].rawSets[0].f1PrismConstant == Approx(-0.05 / 0.3048));

    // Clearing instrument height clears reduced targetHeight (heights only apply as a pair) while keeping raw set HTs.
    reloaded.legs[0].hasInstrumentHeight = false;
    reloaded.legs[0].instrumentHeight = 0.0;
    ReduceLegFromSets(reloaded.legs[0]);
    CHECK(reloaded.legs[0].targetHeight == Approx(0.0));
    CHECK(reloaded.legs[0].rawSets[0].hasF1TargetHeight);
}

TEST_CASE("FbkImport 1-to-1 preserves disabled shots, backsight sets, HI without PRISM, comments, station names, and source lines",
          "[fbk][issue1937]") {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "gosurvey-issue1937";
    std::filesystem::create_directories(dir);
    const std::string path = (dir / "leica_full_1to1.fbk").string();
    {
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        f << "!Setup note from Leica\n"
          << "UNITS FOOT DMS\n"
          << "NEZ \"KCP2\" 1000.0 1000.0 100.0\n"
          << "NEZ \"KCP1\" 1100.0 1000.0 100.0\n"
          << "STN \"KCP2\" 5.410\n"
          << "BS \"KCP1\" 0.00000\n"
          << "F1 VA \"KCP1\" 0.00000 100.000 90.00000\n"
          << "F2 VA \"KCP1\" 180.00010 100.002 270.00010\n"
          << "F1 VA \"KCP3\" 90.00000 200.000 90.00000\n"
          << "!Disabled by user F2 VA \"KCP3\" 270.01000 200.500 269.59000\n"
          << "F2 VA \"KCP3\" 270.00010 200.004 270.00010\n";
    }

    TraverseData td;
    std::string err;
    REQUIRE(FbkImport(path.c_str(), td, err));
    REQUIRE(td.legs.size() == 1);
    const TraverseLeg& leg = td.legs[0];

    // Station names and comments preserved.
    REQUIRE(TraverseStationName(td, td.startStationId) != nullptr);
    CHECK(*TraverseStationName(td, td.startStationId) == "KCP2");
    REQUIRE(TraverseStationName(td, leg.stationId) != nullptr);
    CHECK(*TraverseStationName(td, leg.stationId) == "KCP3");
    CHECK_FALSE(td.sourceComments.empty());

    // HI preserved even without PRISM, and hasTargetHeight stays false so elevation is not shifted by HI (+5.41 ft).
    CHECK(leg.hasInstrumentHeight);
    CHECK(leg.instrumentHeight == Approx(5.41));
    CHECK_FALSE(leg.hasTargetHeight);
    ComputeTraverse(td);
    CHECK(td.legs[0].computedElevation == Approx(100.001308).margin(1e-4));

    // Backsight F1/F2 preserved in backsightRawSets with source line numbers.
    REQUIRE(leg.backsightRawSets.size() == 1);
    CHECK(leg.backsightRawSets[0].hasF1);
    CHECK(leg.backsightRawSets[0].hasF2);
    CHECK(leg.backsightRawSets[0].f1SourceLine == 7);
    CHECK(leg.backsightRawSets[0].f2SourceLine == 8);

    // Foresight has 1 enabled F1, 1 disabled F2 (excluded from reduction), 1 enabled F2.
    const TraverseLegDiagnostics diag = ComputeLegDiagnostics(leg);
    CHECK(diag.activeF1 == 1);
    CHECK(diag.activeF2 == 1);
    CHECK(diag.disabledCount == 1);
    CHECK(diag.activeBsF1 == 1);
    CHECK(diag.activeBsF2 == 1);
    CHECK(diag.hasHzSpread);
    CHECK(diag.hasSdSpread);
    CHECK(diag.maxSdSpread == Approx(0.004).margin(1e-6));
    CHECK(leg.slopeDist == Approx(200.002).margin(1e-6));

    // Round-trip through GSTC command text preserves NAME, HI, BSF1/BSF2, and OFF!
    LsaWeights w;
    const std::string text = travcmd::Serialize(td, w);
    CHECK(text.find("NAME") != std::string::npos);
    CHECK(text.find("HI ") != std::string::npos);
    CHECK(text.find("BSF1") != std::string::npos);
    CHECK(text.find("BSF2") != std::string::npos);
    CHECK(text.find("OFF") != std::string::npos);

    TraverseData parsed;
    LsaWeights pw;
    REQUIRE(travcmd::Parse(text, parsed, pw, err));
    REQUIRE(parsed.legs.size() == 1);
    CHECK(parsed.legs[0].hasInstrumentHeight);
    CHECK_FALSE(parsed.legs[0].hasTargetHeight);
    REQUIRE(parsed.legs[0].backsightRawSets.size() == 1);
    const TraverseLegDiagnostics diag2 = ComputeLegDiagnostics(parsed.legs[0]);
    CHECK(diag2.activeF1 == 1);
    CHECK(diag2.activeF2 == 1);
    CHECK(diag2.disabledCount == 1);
    CHECK(parsed.legs[0].slopeDist == Approx(200.002).margin(1e-6));

    // Re-enabling the disabled shot immediately updates reduction!
    for (TraverseMeasSet& s : parsed.legs[0].rawSets) {
        if (s.hasF2 && !s.f2Enabled) s.f2Enabled = true;
    }
    ReduceLegFromSets(parsed.legs[0]);
    CHECK(parsed.legs[0].slopeDist == Approx((200.0 + 200.5 + 200.004) / 3.0).margin(1e-6));
}

TEST_CASE("Rw5Import 1-to-1 preserves BD/BR backsights, SS/FD/FR side shots, codes, notes, and HI without HR",
          "[rw5][issue1937]") {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "gosurvey-issue1937";
    std::filesystem::create_directories(dir);
    const std::string path = (dir / "full_1to1.rw5").string();
    {
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        f << "JB,NMTestJob\n"
          << "--Field crew note\n"
          << "OC,OP1,N 1000.0,E 1000.0,EL100.0\n"
          << "BK,OP1,BP10,BS0.0000,BC0.0000\n"
          << "LS,HI5.250\n"
          << "BD,OP1,FP10,AR0.0000,ZE90.0000,SD100.000\n"
          << "BR,OP1,FP10,AR180.0000\n"
          << "LS,HR4.800\n"
          << "TR,OP1,FP2,AR90.0000,ZE90.0000,SD150.000,--IPF\n"
          << "SS,OP1,FP101,AR45.0000,ZE90.0000,SD50.000,--HYD\n"
          << "FD,OP1,FP102,AR120.0000,ZE90.0000,SD60.000,--MH\n"
          << "FR,OP1,FP102,AR300.0000,ZE270.0000,SD60.004,--MH\n";
    }

    TraverseData td;
    std::string err;
    REQUIRE(Rw5Import(path.c_str(), td, err));
    REQUIRE(td.legs.size() == 1);
    CHECK(td.legs[0].code == "IPF");
    REQUIRE(td.legs[0].backsightRawSets.size() == 1);
    CHECK(td.legs[0].backsightRawSets[0].hasF1);
    CHECK(td.legs[0].backsightRawSets[0].hasF2);
    CHECK_FALSE(td.legs[0].backsightRawSets[0].f2HasZenith);
    CHECK(td.legs[0].backsightRawSets[0].f2Sd == 0.0);
    CHECK_FALSE(td.sourceComments.empty());

    REQUIRE(td.sideShots.size() == 2);
    CHECK(td.sideShots[0].code == "HYD");
    REQUIRE(td.sideShots[0].rawSets.size() == 1);
    CHECK(td.sideShots[1].code == "MH");
    REQUIRE(td.sideShots[1].rawSets.size() == 1);
    CHECK(td.sideShots[1].rawSets[0].hasF1);
    CHECK(td.sideShots[1].rawSets[0].hasF2);
    CHECK(td.sideShots[1].slopeDist == Approx(60.002).margin(1e-6));

    // Side-shot raw sets round-trip through GSTC and .gstrav.
    td.rawSourceFiles.push_back({path, "RW5", "JB,NMTestJob\n"});
    LsaWeights w;
    const std::string text = travcmd::Serialize(td, w);
    TraverseData parsed;
    LsaWeights pw;
    REQUIRE(travcmd::Parse(text, parsed, pw, err));
    REQUIRE(parsed.sideShots.size() == 2);
    REQUIRE(parsed.sideShots[1].rawSets.size() == 1);
    CHECK(parsed.sideShots[1].rawSets[0].hasF1);
    CHECK(parsed.sideShots[1].rawSets[0].hasF2);

    const std::string gstravPath = (dir / "rw5_full.gstrav").string();
    REQUIRE(traverseio::Save(gstravPath, td, w, err));
    TraverseData loaded;
    LsaWeights lw;
    REQUIRE(traverseio::Load(gstravPath, loaded, lw, err));
    REQUIRE(loaded.rawSourceFiles.size() == 1);
    CHECK(loaded.rawSourceFiles[0].content == "JB,NMTestJob\n");
    REQUIRE(loaded.legs[0].backsightRawSets.size() == 1);
    REQUIRE(loaded.sideShots[1].rawSets.size() == 1);
}

TEST_CASE("closed_loop_trav.fbk imports 1-to-1 with all backsights, disabled shots, station names, and lossless GSTC round-trip",
          "[fbk][traverse][issue1937]") {
    const std::string path = std::string(GOSURVEY_TEST_DATA_DIR) + "/closed_loop_trav.fbk";
    TraverseData td;
    std::string err;
    REQUIRE(FbkImport(path.c_str(), td, err));
    REQUIRE(td.legs.size() == 3);
    ComputeTraverse(td);
    REQUIRE(td.closureValid);

    int totalForesightActive = 0;
    int totalForesightDisabled = 0;
    int totalBacksightObs = 0;
    for (const TraverseLeg& leg : td.legs) {
        const TraverseLegDiagnostics d = ComputeLegDiagnostics(leg);
        totalForesightActive += d.activeF1 + d.activeF2;
        totalForesightDisabled += d.disabledCount;
        totalBacksightObs += d.activeBsF1 + d.activeBsF2 + d.disabledBsCount;
    }
    CHECK(totalForesightActive > 0);
    CHECK(totalForesightDisabled > 0);  // Leica !Disabled by user shots are preserved!
    CHECK(totalBacksightObs > 0);       // Backsight F1/F2 observations are preserved!
    CHECK_FALSE(td.stationNames.empty());
    CHECK_FALSE(td.sourceComments.empty());

    // Round-trip through GSTC command language and verify closure matches identically.
    LsaWeights w;
    const std::string text = travcmd::Serialize(td, w);
    TraverseData rt;
    LsaWeights rtw;
    REQUIRE(travcmd::Parse(text, rt, rtw, err));
    rt.applyCurvRefCorr = td.applyCurvRefCorr;
    rt.refractionCoeff = td.refractionCoeff;
    rt.metersPerUnit = td.metersPerUnit;
    ComputeTraverse(rt);
    REQUIRE(rt.closureValid);
    CHECK(rt.closureLinear == Approx(td.closureLinear).margin(1e-9));
    CHECK(rt.closureDeltaE == Approx(td.closureDeltaE).margin(1e-9));
    CHECK(rt.closureDeltaN == Approx(td.closureDeltaN).margin(1e-9));
}

TEST_CASE("Braced open traverse with common tie points and reciprocal backsights adjusts automatically in 2D and 3D",
          "[lsa][traverse][issue1937]") {
    // Open 2-leg backbone (100 -> 102 -> 104) with NO ENDPOINT and NO closed loop,
    // braced by common point 201 (observed from 100 and 102 as 201 and 201.1) and reciprocal BS (102 -> 100).
    TraverseData td;
    td.startStationId = 1;
    td.startEasting = 1000.0;
    td.startNorthing = 1000.0;
    td.startElevation = 100.0;
    td.startBearingDeg = 0.0;
    td.hasStartBearing = true;
    td.isClosedLoop = false;
    td.hasEndCoordinates = false;
    td.applyCurvRefCorr = false;
    td.metersPerUnit = 0.3048;
    TraverseSetStationName(td, 1, "100");
    TraverseSetStationName(td, 2, "102");
    TraverseSetStationName(td, 3, "104");
    TraverseSetStationName(td, 4, "201");
    TraverseSetStationName(td, 5, "201");

    // Leg 1: 100 -> 102 (East, 100 ft, level)
    TraverseLeg leg1;
    leg1.stationId = 2;
    leg1.description = "102";
    leg1.hasBacksightCircle = true;
    leg1.backsightCircleDeg = 0.0;
    leg1.hasInstrumentHeight = true;
    leg1.instrumentHeight = 5.0;
    {
        TraverseMeasSet ms;
        ms.setNo = 1;
        ms.hasF1 = true; ms.f1HzDec = 90.0; ms.f1Sd = 100.0; ms.f1VaDec = 90.0; ms.hasF1TargetHeight = true; ms.f1TargetHeight = 5.0;
        ms.hasF2 = true; ms.f2HzDec = 270.0; ms.f2Sd = 100.002; ms.f2VaDec = 270.0; ms.hasF2TargetHeight = true; ms.f2TargetHeight = 5.0;
        leg1.rawSets.push_back(ms);
    }
    ReduceLegFromSets(leg1);
    td.legs.push_back(leg1);

    // Leg 2: 102 -> 104 (North, 100 ft, +2 ft elev) with reciprocal BS to 100 (West, 100 ft)
    TraverseLeg leg2;
    leg2.stationId = 3;
    leg2.description = "104";
    leg2.hasBacksightCircle = true;
    leg2.backsightCircleDeg = 270.0;
    leg2.backsightStationId = 1;
    leg2.backsightName = "100";
    leg2.hasInstrumentHeight = true;
    leg2.instrumentHeight = 5.0;
    {
        TraverseMeasSet bs;
        bs.setNo = 1;
        bs.hasF1 = true; bs.f1HzDec = 270.0; bs.f1Sd = 99.998; bs.f1VaDec = 90.0; bs.hasF1TargetHeight = true; bs.f1TargetHeight = 5.0;
        bs.hasF2 = true; bs.f2HzDec = 90.0; bs.f2Sd = 100.001; bs.f2VaDec = 270.0; bs.hasF2TargetHeight = true; bs.f2TargetHeight = 5.0;
        leg2.backsightRawSets.push_back(bs);
    }
    {
        TraverseMeasSet ms;
        ms.setNo = 1;
        ms.hasF1 = true; ms.f1HzDec = 0.0; ms.f1Sd = 100.0; ms.f1VaDec = 90.0; ms.hasF1TargetHeight = true; ms.f1TargetHeight = 5.0;
        ms.hasF2 = true; ms.f2HzDec = 180.0; ms.f2Sd = 100.002; ms.f2VaDec = 270.0; ms.hasF2TargetHeight = true; ms.f2TargetHeight = 5.0;
        leg2.rawSets.push_back(ms);
    }
    ReduceLegFromSets(leg2);
    td.legs.push_back(leg2);

    // Brace point 201 at (1050, 1050, 100): shot from 100 (Az 45 deg, dist 70.7107) and from 102 (Az 315 deg, dist 70.7107).
    const double dBrace = std::sqrt(50.0 * 50.0 + 50.0 * 50.0);
    TraverseSideShot s1;
    s1.atStationId = 1; s1.stationId = 4; s1.description = "201";
    s1.hasBacksightCircle = true; s1.backsightCircleDeg = 0.0;
    s1.hasInstrumentHeight = true; s1.instrumentHeight = 5.0;
    {
        TraverseMeasSet ms;
        ms.setNo = 1;
        ms.hasF1 = true; ms.f1HzDec = 45.0; ms.f1Sd = dBrace; ms.f1VaDec = 90.0; ms.hasF1TargetHeight = true; ms.f1TargetHeight = 5.0;
        s1.rawSets.push_back(ms);
    }
    ReduceSideShotFromSets(s1);
    td.sideShots.push_back(s1);

    TraverseSideShot s2;
    s2.atStationId = 2; s2.stationId = 5; s2.description = "201.1";
    s2.hasBacksightCircle = true; s2.backsightCircleDeg = 270.0;
    s2.hasInstrumentHeight = true; s2.instrumentHeight = 5.0;
    {
        TraverseMeasSet ms;
        ms.setNo = 1;
        ms.hasF1 = true; ms.f1HzDec = 315.0; ms.f1Sd = dBrace + 0.003; ms.f1VaDec = 90.0; ms.hasF1TargetHeight = true; ms.f1TargetHeight = 5.0;
        s2.rawSets.push_back(ms);
    }
    ReduceSideShotFromSets(s2);
    td.sideShots.push_back(s2);

    ComputeTraverse(td);
    const TraverseBracedInfo info = AnalyzeBracedTraverse(td);
    CHECK(info.canAdjustAsNetwork);
    CHECK(info.braceStationCount == 1);
    CHECK(info.reciprocalBacksightCount == 2);

    // 2D horizontal adjustment succeeds with positive redundancy and tight residuals.
    LsaWeights w2d;
    w2d.adjustmentIs3D = false;
    const LsaResult r2d = ComputeTraverseLeastSquares(td, w2d);
    INFO(r2d.message);
    REQUIRE(r2d.ok);
    CHECK(r2d.redundancy > 0);
    // AdjustNetwork reports free stations (102, 104, and merged brace station 201 = id 4; start 100 is fixed).
    CHECK(r2d.stationIds.size() == 3);
    CHECK(std::find(r2d.stationIds.begin(), r2d.stationIds.end(), 4) != r2d.stationIds.end());

    // Committing places each mark once, at its adjusted position and under its field name: point 201 was
    // sighted from two setups but is one point.
    {
        AppCommandState st;
        st.drawingTabs.resize(2);
        st.activeDrawingIdx = 1;
        TraverseData accepted = td;
        std::string error;
        REQUIRE(AcceptTraverseAdjustment(accepted, r2d, error));
        std::vector<std::string> log;
        CHECK(CommitTraverseToDrawing(st, accepted, &r2d, log) == 4);
        REQUIRE(st.drawing.surveyPoints.size() == 4);
        std::set<std::string> names;
        for (const SurveyPoint& p : st.drawing.surveyPoints) names.insert(p.description);
        CHECK(names == std::set<std::string>{"100", "102", "104", "201"});
    }

    // A plain side shot moves with the station it was taken from when the adjustment is accepted.
    {
        TraverseData accepted = td;
        const double before = accepted.sideShots[1].computedEasting - accepted.legs[0].computedEasting;
        std::string error;
        REQUIRE(AcceptTraverseAdjustment(accepted, r2d, error));
        CHECK(std::abs(accepted.sideShots[1].computedEasting - accepted.legs[0].computedEasting - before) < 1e-9);
    }

    // 3D adjustment solves elevations too; introducing a 1.0 ft HT blunder on leg 2 backsight triggers a flagged zenith residual in 3D,
    // while 2D remains completely unaffected!
    td.legs[1].backsightRawSets[0].f1TargetHeight = 6.0;
    LsaWeights w3d = w2d;
    w3d.adjustmentIs3D = true;
    const LsaResult r3d = ComputeTraverseLeastSquares(td, w3d);
    INFO(r3d.message);
    REQUIRE(r3d.ok);
    CHECK(r3d.adjElevation.size() == r3d.stationIds.size());
    bool sawFlaggedZenith = false;
    for (const auto& mr : r3d.measResiduals)
        if (mr.kind == LsaMeasKind::Zenith && mr.flagged) sawFlaggedZenith = true;
    CHECK(sawFlaggedZenith);

    // Ignoring Z on that single bad backsight shot (f1UseZ = false, like STAR*NET &&*) clears the flagged zenith
    // while keeping 3D elevations and horizontal direction/distance active!
    td.legs[1].backsightRawSets[0].f1UseZ = false;
    const LsaResult r3dNoZ = ComputeTraverseLeastSquares(td, w3d);
    INFO(r3dNoZ.message);
    REQUIRE(r3dNoZ.ok);
    bool sawFlaggedAfterNoZ = false;
    for (const auto& mr : r3dNoZ.measResiduals)
        if (mr.kind == LsaMeasKind::Zenith && mr.flagged) sawFlaggedAfterNoZ = true;
    CHECK_FALSE(sawFlaggedAfterNoZ);

    // GSTC round-trips NOZ cleanly.
    const std::string gstc = travcmd::Serialize(td, w3d);
    CHECK(gstc.find("NOZ") != std::string::npos);
    TraverseData parsedTd;
    LsaWeights parsedW = w3d;
    std::string parseErr;
    REQUIRE(travcmd::Parse(gstc, parsedTd, parsedW, parseErr));
    REQUIRE(parsedTd.legs.size() == 2);
    REQUIRE(parsedTd.legs[1].backsightRawSets.size() == 1);
    CHECK_FALSE(parsedTd.legs[1].backsightRawSets[0].f1UseZ);
    CHECK(parsedTd.legs[1].backsightRawSets[0].f2UseZ);
}

TEST_CASE("ReviewTraverse names the shot, the rod change and the line whose ends disagree", "[traverse][issue1937][review]") {
    const auto shot = [](int set, double hz, double sd, double va, double ht) {
        TraverseMeasSet s;
        s.setNo = set;
        s.hasF1 = true;
        s.f1HzDec = hz;
        s.f1Sd = sd;
        s.f1VaDec = va;
        s.hasF1TargetHeight = true;
        s.f1TargetHeight = ht;
        return s;
    };
    TraverseData td;
    td.metersPerUnit = 0.3048;
    td.startStationId = 1;
    td.legs.resize(2);
    for (TraverseLeg& leg : td.legs) { leg.instrumentHeight = 5.0; leg.hasInstrumentHeight = true; }
    td.legs[0].stationId = 2;
    td.legs[1].stationId = 3;
    // Readings either side of 0 are 2" apart, not 360 degrees.
    td.legs[0].rawSets = {shot(1, 359.0 + 3599.0 / 3600.0, 200.0, 90.0, 5.0), shot(2, 1.0 / 3600.0, 200.0, 90.0, 5.0)};
    td.legs[1].backsightRawSets = {shot(1, 0.0, 200.0, 90.0, 5.0), shot(2, 0.0, 200.0, 90.0, 5.0)};
    td.legs[1].rawSets = {shot(1, 90.0, 300.0, 90.0, 5.0), shot(2, 90.0, 300.0, 90.0, 5.0), shot(3, 90.0, 300.0, 90.0, 5.0)};
    CHECK(ReviewTraverse(td, nullptr).empty());

    using Kind = TraverseFinding::Kind;
    SECTION("the farthest shot of a round is named, and omitting it clears the finding") {
        td.legs[1].rawSets[2].f1HzDec = 90.0 + 30.0 / 3600.0;
        const auto found = ReviewTraverse(td, nullptr);
        REQUIRE(found.size() == 1);
        CHECK(found[0].kind == Kind::HzSpread);
        CHECK(found[0].fromId == 2);
        CHECK(found[0].toId == 3);
        CHECK(found[0].setIndex == 2);
        CHECK(std::abs(found[0].value - 30.0) < 1e-6);
        td.legs[1].rawSets[2].f1Enabled = false;
        CHECK(ReviewTraverse(td, nullptr).empty());
        // The omitted shot still reports how far out it was, against the shots in use.
        const auto offsets = TraverseRoundOffsets(td.legs[1].rawSets);
        REQUIRE(offsets.size() == 3);
        CHECK(std::abs(offsets[2].hzSec - 30.0) < 1e-6);
    }
    SECTION("a spread at its limit is not a finding") {
        td.legs[1].rawSets[2].f1Sd = 300.0199;
        CHECK(ReviewTraverse(td, nullptr).empty());
        td.legs[1].rawSets[2].f1Sd = 300.0201;
        CHECK(ReviewTraverse(td, nullptr).size() == 1);
    }
    SECTION("a rod height typed wrong at one end shows as a height that does not close") {
        for (TraverseMeasSet& s : td.legs[1].backsightRawSets) s.f1TargetHeight = 6.0;
        const auto found = ReviewTraverse(td, nullptr);
        REQUIRE(found.size() == 1);
        CHECK(found[0].kind == Kind::BothEndsHeight);
        CHECK(found[0].fromId == 1);
        CHECK(found[0].toId == 2);
        CHECK(std::abs(found[0].value - 1.0) < 0.002);
    }
    SECTION("a rod height that changes in a round is one finding, not also a zenith spread") {
        td.legs[1].rawSets[1].f1TargetHeight = 6.0;
        td.legs[1].rawSets[1].f1VaDec = 90.2;
        const auto found = ReviewTraverse(td, nullptr);
        REQUIRE(found.size() == 1);
        CHECK(found[0].kind == Kind::RodHeightChanged);
        CHECK(found[0].setIndex == 1);
    }
    SECTION("the limits are the same length in a metric drawing") {
        CHECK(std::abs(TraverseReviewLimitsFor(1.0).dist - 0.02 * 0.3048) < 1e-12);
    }
}

TEST_CASE("A network adjustment gives each free station its error ellipse", "[lsa][issue1937]") {
    // Easting is measured twice, 0.04 apart, and northing once: the residuals are 0.02 each with one redundancy,
    // so 1 sigma is 0.02 east and 0.02 * sqrt(2) north whatever the weights are.
    TraverseData td;
    LsaWeights weights;
    std::string err;
    REQUIRE(travcmd::Parse("CTRL 1 0 100 0 ! ! !\nCTRL 2 100 0 0 ! ! !\nCTRL 3 100 100 0 * * !\n"
                           "DIST 1 3 99.98\nDIST 1 3 100.02\nDIST 2 3 100\n", td, weights, err));
    const LsaResult result = ComputeTraverseLeastSquares(td, weights);
    INFO(result.message);
    REQUIRE(result.ok);
    REQUIRE(result.stationIds.size() == 1);
    REQUIRE(result.stationSemiMajorFt.size() == 1);
    CHECK(std::abs(result.stationSemiMinorFt[0] - 0.02) < 1e-5);
    CHECK(std::abs(result.stationSemiMajorFt[0] - 0.02 * std::sqrt(2.0)) < 1e-5);
    CHECK(std::abs(std::remainder(result.stationEllipseAzimuthDeg[0], 180.0)) < 1e-3);
}

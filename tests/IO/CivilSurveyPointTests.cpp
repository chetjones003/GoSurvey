#include "CadCommands.hpp"
#include "LibreDwgCivil.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

class BitWriter {
 public:
  void WriteBits(uint32_t value, unsigned count) {
    for (unsigned i = 0; i < count; ++i) {
      const unsigned bit = (value >> (count - 1 - i)) & 1u;
      if (bitCount_ % 8 == 0) bytes_.push_back(0);
      bytes_[bitCount_ / 8] |= static_cast<unsigned char>(bit << (7 - (bitCount_ % 8)));
      ++bitCount_;
    }
  }

  void WriteBS(uint32_t value) {
    if (value == 0) {
      WriteBits(2, 2);
    } else if (value == 256) {
      WriteBits(3, 2);
    } else if (value < 256) {
      WriteBits(1, 2);
      WriteBits(value, 8);
    } else {
      WriteBits(0, 2);
      WriteBits(value & 0xffu, 8);
      WriteBits((value >> 8) & 0xffu, 8);
    }
  }

  void WriteBL(uint32_t value) {
    if (value == 0) {
      WriteBits(2, 2);
    } else if (value < 256) {
      WriteBits(1, 2);
      WriteBits(value, 8);
    } else {
      WriteBits(0, 2);
      WriteBits(value & 0xffu, 8);
      WriteBits((value >> 8) & 0xffu, 8);
      WriteBits((value >> 16) & 0xffu, 8);
      WriteBits((value >> 24) & 0xffu, 8);
    }
  }

  void WriteBD(double value) {
    if (value == 0.0 && !std::signbit(value)) {
      WriteBits(2, 2);
    } else if (value == 1.0) {
      WriteBits(1, 2);
    } else {
      WriteBits(0, 2);
      uint64_t encoded = 0;
      std::memcpy(&encoded, &value, sizeof(encoded));
      for (unsigned i = 0; i < 8; ++i)
        WriteBits(static_cast<uint32_t>((encoded >> (i * 8)) & 0xffu), 8);
    }
  }

  void WriteLittleU32(uint32_t value) {
    for (unsigned i = 0; i < 4; ++i)
      WriteBits((value >> (i * 8)) & 0xffu, 8);
  }

  void WriteText(const std::u16string& s) {
    WriteBS(static_cast<uint32_t>(s.size()));
    for (char16_t ch : s) {
      WriteBits(static_cast<uint32_t>(ch & 0xffu), 8);
      WriteBits(static_cast<uint32_t>((ch >> 8) & 0xffu), 8);
    }
  }

  void WriteHandleAbs(uint64_t handle) {
    uint8_t octets[8];
    unsigned size = 0;
    uint64_t v = handle;
    while (v != 0) {
      octets[size++] = static_cast<uint8_t>(v & 0xffu);
      v >>= 8;
    }
    WriteBits(4, 4);     // soft pointer absolute handle
    WriteBits(size, 4);
    for (unsigned i = 0; i < size; ++i)
      WriteBits(octets[size - 1 - i], 8);
  }

  const unsigned char* data() const { return bytes_.data(); }
  std::size_t bitCount() const { return bitCount_; }

 private:
  std::vector<unsigned char> bytes_;
  std::size_t bitCount_ = 0;
};

void WriteU32Le(std::vector<unsigned char>& out, uint32_t v) {
  for (int i = 0; i < 4; ++i) out.push_back(static_cast<unsigned char>((v >> (i * 8)) & 0xffu));
}

void WriteDoubleLe(std::vector<unsigned char>& out, double v) {
  unsigned char b[8];
  std::memcpy(b, &v, sizeof(b));
  out.insert(out.end(), b, b + 8);
}

}  // namespace

TEST_CASE("AECC_POINT_NODE decodes locked points, varied flags, no-elevation sentinels, per-point label styles and point names",
          "[dwg][libredwg][civil3d][points]") {
  BitWriter w;
  w.WriteBits(0x2f81u, 16);
  w.WriteBits(0x9152u, 19);
  w.WriteBL(5);  // 5 points

  // Point 1: normal unlocked point (flags 0x0420)
  w.WriteBL(1); w.WriteBD(1000.5); w.WriteBD(2000.25); w.WriteBD(100.125); w.WriteBL(1); w.WriteBS(0x0420u);
  // Point 2: Civil 3D locked / survey point (flags 0x0430)
  w.WriteBL(1); w.WriteBD(1050.0); w.WriteBD(2050.0); w.WriteBD(0.0); w.WriteBL(2); w.WriteBS(0x0430u);
  // Point 3: hidden label (flags 0x0400) + Civil no-elevation sentinel (-1e20)
  w.WriteBL(1); w.WriteBD(1100.0); w.WriteBD(2100.0); w.WriteBD(-1.0e20); w.WriteBL(3); w.WriteBS(0x0400u);
  // Point 4: extra flag bits (flags 0x04a4)
  w.WriteBL(1); w.WriteBD(1150.0); w.WriteBD(2150.0); w.WriteBD(42.75); w.WriteBL(500); w.WriteBS(0x04a4u);
  // Point 5: compact < 256 flags (flags 0x0020, 10-bit BS)
  w.WriteBL(1); w.WriteBD(1200.0); w.WriteBD(2200.0); w.WriteBD(-5.5); w.WriteBL(501); w.WriteBS(0x0020u);

  // Table 1: marker styles (points 1, 500)
  w.WriteBL(2); w.WriteBL(1); w.WriteBL(500);
  // Table 2: label styles (points 1, 2, 500)
  w.WriteBL(3); w.WriteBL(1); w.WriteBL(2); w.WriteBL(500);
  // Table 3: description format ("$*" for point 3)
  w.WriteBL(1); w.WriteBL(3); w.WriteBL(0x80000100u);
  // Table 4: point names (point 500 -> "BENCH-1")
  w.WriteBL(1); w.WriteBL(500); w.WriteBL(0x80000101u);
  // Table 5: point names reverse map ("BENCH-1" -> point 500)
  w.WriteBL(1); w.WriteBL(0x80000101u); w.WriteBL(500);
  // Table 6: raw descriptions (1 -> "IP", 2 -> built-in 2449 "CP", 3 -> built-in 2451 "CL", 500 -> built-in 2770 "IPS", 501 -> "TREE")
  w.WriteBL(5);
  w.WriteBL(1);   w.WriteBL(0x80000102u);
  w.WriteBL(2);   w.WriteBL(2449u);
  w.WriteBL(3);   w.WriteBL(2451u);
  w.WriteBL(500); w.WriteBL(2770u);
  w.WriteBL(501); w.WriteBL(0x80000104u);

  const std::size_t stringStart = w.bitCount();
  w.WriteText(u"");         // header empty string
  w.WriteText(u"$*");       // Table 3
  w.WriteText(u"BENCH-1");  // Table 4
  w.WriteText(u"BENCH-1");  // Table 5
  w.WriteText(u"IP");       // Table 6 [0]
  w.WriteText(u"TREE");     // Table 6 [4]
  const std::size_t stringBitCount = w.bitCount() - stringStart;

  const std::size_t handleStart = w.bitCount();
  w.WriteHandleAbs(0x8bu);    // common handle 0
  w.WriteHandleAbs(0x9abu);   // marker style for pt 1
  w.WriteHandleAbs(0x18bcu);  // marker style for pt 500
  w.WriteHandleAbs(0x18ffu);  // label style for pt 1
  w.WriteHandleAbs(0x1910u);  // label style for pt 2
  w.WriteHandleAbs(0x1920u);  // label style for pt 500

  const auto locations = libredwgcivil::DecodePointNodeLocations(w.data(), w.bitCount());
  REQUIRE(locations.has_value());
  REQUIRE(locations->size() == 5);
  CHECK((*locations)[0].number == 1);
  CHECK((*locations)[0].location.z == Catch::Approx(100.125));
  CHECK((*locations)[0].labelVisible);
  CHECK((*locations)[1].number == 2);
  CHECK((*locations)[1].labelVisible);
  CHECK((*locations)[2].number == 3);
  CHECK((*locations)[2].location.z == Catch::Approx(0.0));  // -1e20 normalized
  CHECK_FALSE((*locations)[2].labelVisible);
  CHECK((*locations)[3].number == 500);
  CHECK((*locations)[3].labelVisible);
  CHECK((*locations)[4].number == 501);
  CHECK((*locations)[4].location.z == Catch::Approx(-5.5));
  CHECK((*locations)[4].labelVisible);

  const auto markerStyles = libredwgcivil::DecodePointNodeMarkerStyles(w.data(), w.bitCount(), handleStart, 1, 0x8ce3u);
  REQUIRE(markerStyles.has_value());
  REQUIRE(markerStyles->size() == 2);
  CHECK((*markerStyles)[0] == std::pair<int, uint64_t>{1, 0x9abu});
  CHECK((*markerStyles)[1] == std::pair<int, uint64_t>{500, 0x18bcu});

  const auto labelStyles = libredwgcivil::DecodePointNodeLabelStyles(w.data(), w.bitCount(), handleStart, 1, 0x8ce3u);
  REQUIRE(labelStyles.has_value());
  REQUIRE(labelStyles->size() == 3);
  CHECK((*labelStyles)[0] == std::pair<int, uint64_t>{1, 0x18ffu});
  CHECK((*labelStyles)[1] == std::pair<int, uint64_t>{2, 0x1910u});
  CHECK((*labelStyles)[2] == std::pair<int, uint64_t>{500, 0x1920u});

  const auto descs = libredwgcivil::DecodePointNodeDescriptions(w.data(), w.bitCount(), stringStart, stringBitCount);
  REQUIRE(descs.has_value());
  REQUIRE(descs->size() == 5);
  CHECK((*descs)[0].number == 1);
  CHECK((*descs)[0].text == u"IP");
  CHECK((*descs)[1].number == 2);
  CHECK((*descs)[1].text == u"CP");
  CHECK((*descs)[2].number == 3);
  CHECK((*descs)[2].text == u"CL");
  CHECK((*descs)[2].descriptionFormat == u"$*");
  CHECK((*descs)[3].number == 500);
  CHECK((*descs)[3].text == u"IPS");
  CHECK((*descs)[3].descriptionFormat.empty());
  CHECK((*descs)[4].number == 501);
  CHECK((*descs)[4].text == u"TREE");
}

TEST_CASE("AECC_POINT_PG decodes Civil 3D 2026 short header with overrides and members",
          "[dwg][libredwg][civil3d][points]") {
  BitWriter w;
  w.WriteBS(1214);
  w.WriteBL(0x80000100u);  // literal name "Control"
  // Short header (25 bits after nameToken):
  w.WriteBits(0xau, 4);    // 10 10 (two zero BLs)
  w.WriteBits(0x100u, 10); // 01 00000000
  w.WriteBits(1u, 1);      // labelStyleOverride = true
  w.WriteBits(0u, 1);      // markerStyleOverride = false
  w.WriteBits(0x020u, 9);  // 000100000
  w.WriteBL(3);            // displayPriority = 3
  w.WriteBL(2);            // 2 members
  w.WriteLittleU32(10);
  w.WriteLittleU32(20);
  const std::size_t stringStart = w.bitCount();
  w.WriteText(u"Control");
  const std::size_t stringBitCount = w.bitCount() - stringStart;

  const std::unordered_set<int> known = {10, 20, 30};
  const auto group = libredwgcivil::DecodePointGroup(w.data(), w.bitCount(), stringStart, stringBitCount, known);
  REQUIRE(group.has_value());
  CHECK(group->name == u"Control");
  CHECK(group->labelStyleOverride);
  CHECK_FALSE(group->markerStyleOverride);
  CHECK(group->displayPriority == 3);
  CHECK(group->membersDecoded);
  CHECK(group->members == std::vector<int>{10, 20});
}

TEST_CASE("DecodeCogoPointProxyCenter accepts non-8 chunk counts and normalizes unset elevation",
          "[dwg][libredwg][civil3d][points]") {
  std::vector<unsigned char> preview;
  // Placeholder 8-byte header (size, chunkCount=2)
  WriteU32Le(preview, 0);
  WriteU32Le(preview, 2);
  // Chunk 1: opcode 6 (3D polyline), 2 vertices forming an X arm around (100, 200, -1e20)
  const uint32_t polyChunkSize = 12 + 2 * 3 * 8;
  WriteU32Le(preview, polyChunkSize);
  WriteU32Le(preview, 6);
  WriteU32Le(preview, 2);
  WriteDoubleLe(preview, 99.0);  WriteDoubleLe(preview, 199.0); WriteDoubleLe(preview, -1.0e20);
  WriteDoubleLe(preview, 101.0); WriteDoubleLe(preview, 201.0); WriteDoubleLe(preview, -1.0e20);
  // Chunk 2: harmless unknown opcode 1, 8 bytes
  WriteU32Le(preview, 8);
  WriteU32Le(preview, 1);

  const uint32_t totalSize = static_cast<uint32_t>(preview.size());
  preview[0] = static_cast<unsigned char>(totalSize & 0xffu);
  preview[1] = static_cast<unsigned char>((totalSize >> 8) & 0xffu);
  preview[2] = static_cast<unsigned char>((totalSize >> 16) & 0xffu);
  preview[3] = static_cast<unsigned char>((totalSize >> 24) & 0xffu);

  const auto center = libredwgcivil::DecodeCogoPointProxyCenter(preview.data(), preview.size());
  REQUIRE(center.has_value());
  CHECK(center->x == Catch::Approx(100.0));
  CHECK(center->y == Catch::Approx(200.0));
  CHECK(center->z == Catch::Approx(0.0));

  // Mismatched chunk count (neither 8 nor actual 2) is still rejected.
  preview[4] = 5;
  CHECK_FALSE(libredwgcivil::DecodeCogoPointProxyCenter(preview.data(), preview.size()).has_value());
}

TEST_CASE("CivilLabelContentsToSurveyLabelStyle maps Civil property IDs to GoSurvey label styles",
          "[dwg][libredwg][civil3d][points]") {
  using libredwgcivil::CivilLabelContentsToSurveyLabelStyle;
  CHECK(CivilLabelContentsToSurveyLabelStyle({"<[16797697]>", "<[33574914]>", "<[67129348]>"}) ==
        SurveyPointLabelStyle::NumberElevDesc);
  CHECK(CivilLabelContentsToSurveyLabelStyle({"<[16797697]>", "<[67129348]>"}) ==
        SurveyPointLabelStyle::NumberDesc);
  CHECK(CivilLabelContentsToSurveyLabelStyle({"<[16797697]>"}) ==
        SurveyPointLabelStyle::NumberOnly);
  CHECK(CivilLabelContentsToSurveyLabelStyle({"<[67129348]>"}) ==
        SurveyPointLabelStyle::DescOnly);
  CHECK(CivilLabelContentsToSurveyLabelStyle({"<[33574914]>"}) ==
        SurveyPointLabelStyle::ElevOnly);
  CHECK(CivilLabelContentsToSurveyLabelStyle({"<[33574914]>", "<[67129348]>"}) ==
        SurveyPointLabelStyle::ElevDesc);
  CHECK(CivilLabelContentsToSurveyLabelStyle({"<[33574917]>", "<[33574918]>"}) ==
        SurveyPointLabelStyle::NorthEast);
  CHECK(CivilLabelContentsToSurveyLabelStyle({"<[16797697]>", "<[33574917]>", "<[33574918]>", "<[33574914]>"}) ==
        SurveyPointLabelStyle::NumberNorthEastElev);
}

TEST_CASE("ExpandCivilDescriptionFormat expands Civil 3D DescriptionFormat parameters",
          "[dwg][libredwg][civil3d][points]") {
  using libredwgcivil::ExpandCivilDescriptionFormat;
  CHECK(ExpandCivilDescriptionFormat("", "SHOT 2") == "SHOT 2");
  CHECK(ExpandCivilDescriptionFormat("$*", "SHOT 2") == "SHOT 2");
  CHECK(ExpandCivilDescriptionFormat("FOUND $*", "SHOT 2") == "FOUND SHOT 2");
  CHECK(ExpandCivilDescriptionFormat("FIRE HYDRANT", "FH") == "FIRE HYDRANT");
  CHECK(ExpandCivilDescriptionFormat("$1\" $2 TREE", "TR 12 OAK") == "12\" OAK TREE");
  CHECK(ExpandCivilDescriptionFormat("$0: $1/$2", "IPF 1/2") == "IPF: 1/2/");
  CHECK(ExpandCivilDescriptionFormat("COST $50 $0", "BM") == "COST 0 BM");
  CHECK(ExpandCivilDescriptionFormat("LITERAL $X", "EP") == "LITERAL $X");
}

TEST_CASE("ResolveSurveyPointLabelStyle and <none> marker visibility match Civil 3D style switches",
          "[dwg][libredwg][civil3d][points]") {
  SurveyPointStyleDefinition basic;
  basic.name = "Basic";
  basic.markerVisible = true;
  basic.labelVisible = true;
  SurveyPointStyleDefinition hiddenLabel;
  hiddenLabel.name = "NoLabelMarker";
  hiddenLabel.markerVisible = true;
  hiddenLabel.labelVisible = false;
  const std::vector<SurveyPointStyleDefinition> markerStyles = {basic, hiddenLabel};

  SurveyPointLabelStyleDefinition ped;
  ped.name = "Point#-Elevation-Description";
  ped.visible = true;
  ped.civilTextContents = {"<[16797697]>", "<[33574914]>", "<[67129348]>"};
  SurveyPointLabelStyleDefinition descOnly;
  descOnly.name = "Description Only";
  descOnly.visible = true;
  descOnly.civilTextContents = {"<[67129348]>"};
  SurveyPointLabelStyleDefinition hidden;
  hidden.name = "Hidden";
  hidden.visible = false;
  hidden.civilTextContents = {"<[16797697]>"};
  const std::vector<SurveyPointLabelStyleDefinition> labelStyles = {ped, descOnly, hidden};

  SurveyPoint pt;
  pt.styleName = "Basic";
  pt.labelStyleName = "Point#-Elevation-Description";
  CHECK(SurveyPointMarkerVisible(pt, markerStyles));
  CHECK(ResolveSurveyPointLabelStyle(pt, markerStyles, labelStyles) == SurveyPointLabelStyle::NumberElevDesc);

  pt.labelStyleName = "Description Only";
  CHECK(ResolveSurveyPointLabelStyle(pt, markerStyles, labelStyles) == SurveyPointLabelStyle::DescOnly);

  pt.labelStyleName = "<none>";
  CHECK(ResolveSurveyPointLabelStyle(pt, markerStyles, labelStyles) == SurveyPointLabelStyle::None);

  pt.labelStyleName = "Hidden";
  CHECK(ResolveSurveyPointLabelStyle(pt, markerStyles, labelStyles) == SurveyPointLabelStyle::None);

  pt.labelStyleName = "Point#-Elevation-Description";
  pt.styleName = "NoLabelMarker";
  CHECK(ResolveSurveyPointLabelStyle(pt, markerStyles, labelStyles) == SurveyPointLabelStyle::None);

  pt.styleName = "<none>";
  CHECK_FALSE(SurveyPointMarkerVisible(pt, markerStyles));
}

TEST_CASE("Every point label style formats strictly what its components define",
          "[survey-point][civil3d][points][styles]") {
  SurveyPoint pt{};
  pt.id = 513;
  pt.easting = 963.7792;
  pt.northing = 1330.5542;
  pt.elevation = 84.6672;
  pt.description = "FINGRADE";
  pt.rawDescription = "FG";

  auto makeCivilStyle = [](const std::string& name, std::vector<std::string> contents, bool visible = true) {
    SurveyPointLabelStyleDefinition s;
    s.name = name;
    s.visible = visible;
    s.civilTextContents = std::move(contents);
    return s;
  };

  // Exact Civil 3D component sets (including DWG handle order where Description precedes Elev/Number).
  const auto elevOnly = makeCivilStyle("Elevation Only", {"<[33574914(2097|2387|2433|2657|2593|2609)]>"});
  const auto elevAndDesc = makeCivilStyle(
      "Elevation and Description",
      {"<[67129348(2449)]>", "<[33574914(2097|2387|2433|2657|2593|2609)]>"});
  const auto descOnly = makeCivilStyle("Description Only", {"<[67129348(2449)]>"});
  const auto numOnly = makeCivilStyle("Point Number Only", {"<[16797697(2593)]>"});
  const auto numAndDesc = makeCivilStyle(
      "Point# and Description", {"<[67129348(2449)]>", "<[16797697(2593)]>"});
  const auto ped = makeCivilStyle(
      "Point#-Elevation-Description",
      {"<[67129348(2449)]>", "<[16797697(2593)]>", "<[33574914(2097|2387|2433|2657|2593|2609)]>"});
  const auto northEast = makeCivilStyle(
      "Northing and Easting",
      {"N:<[33574917(2097|2387|2433|2657|2593|2609)]>\\\\PE:<[33574918(2097|2387|2433|2657|2593|2609)]>"});
  const auto standard = makeCivilStyle(
      "Standard",
      {"<[16797697]>", "<[33574914(2097|2388|2433|2593|2609|2657)]>", "<[67129348(2449)]>"});
  const auto hidden = makeCivilStyle("no points", {"<[16797697]>"}, false);

  CHECK(FormatSurveyPointWithLabelStyle(pt, elevOnly, 4) == "84.67");
  CHECK(FormatSurveyPointWithLabelStyle(pt, elevAndDesc, 4) == "84.67\nFINGRADE");
  CHECK(FormatSurveyPointWithLabelStyle(pt, descOnly, 4) == "FINGRADE");
  CHECK(FormatSurveyPointWithLabelStyle(pt, numOnly, 4) == "513");
  CHECK(FormatSurveyPointWithLabelStyle(pt, numAndDesc, 4) == "513\nFINGRADE");
  CHECK(FormatSurveyPointWithLabelStyle(pt, ped, 4) == "513\n84.67\nFINGRADE");
  CHECK(FormatSurveyPointWithLabelStyle(pt, northEast, 4, 1000.0, 2000.0) == "N:3330.55\nE:1963.78");
  CHECK(FormatSurveyPointWithLabelStyle(pt, standard, 4) == "513\n84.667\nFINGRADE");
  CHECK(FormatSurveyPointWithLabelStyle(pt, hidden, 4).empty());

  // Component visibility toggle inside Composer components: hiding Elevation leaves only Description.
  SurveyPointLabelStyleDefinition custom = elevAndDesc;
  custom.components = MaterializeSurveyPointLabelComponents(custom);
  REQUIRE(custom.components.size() == 2);
  CHECK(custom.components[0].name == "Point Elev");
  CHECK(custom.components[1].name == "Point Description");
  custom.components[0].visible = false;
  CHECK(FormatSurveyPointWithLabelStyle(pt, custom, 4) == "FINGRADE");

  // Plain enum fallback also obeys ElevOnly and ElevDesc without injecting point number.
  SurveyLabelStyleTemplates tpl;
  CHECK(FormatSurveyPointLabelPlain(pt, SurveyPointLabelStyle::ElevOnly, tpl, 2) == "84.67");
  CHECK(FormatSurveyPointLabelPlain(pt, SurveyPointLabelStyle::ElevDesc, tpl, 2) == "84.67\nFINGRADE");
  CHECK(FormatSurveyPointLabelPlain(pt, SurveyPointLabelStyle::DescOnly, tpl, 2) == "FINGRADE");
  CHECK(FormatSurveyPointLabelPlain(pt, SurveyPointLabelStyle::NumberOnly, tpl, 2) == "513");

  // End-to-end EnsureSurveyPointLabelMtext reflects style switches faithfully.
  AppCommandState st;
  st.drawing.surveyPointLabelStyles = {elevOnly, elevAndDesc, descOnly, numOnly, numAndDesc, ped, northEast, standard, hidden};
  st.drawing.surveyPoints.push_back(pt);
  auto checkStyleMtext = [&](const std::string& styleName, const std::string& expectedText) {
    SurveyPoint& sp = st.drawing.surveyPoints[0];
    sp.labelStyleName = styleName;
    sp.labelStyle = ResolveSurveyPointLabelStyle(sp, st.drawing.surveyPointStyles, st.drawing.surveyPointLabelStyles);
    EnsureSurveyPointLabelMtext(st, 0, nullptr);
    if (expectedText.empty()) {
      CHECK(sp.labelMtextAnnId == 0);
      CHECK(st.drawing.cadAnnotations.empty());
    } else {
      REQUIRE(sp.labelMtextAnnId != 0);
      REQUIRE(st.drawing.cadAnnotations.size() == 1);
      CHECK(st.drawing.cadAnnotations[0].text == expectedText);
    }
  };
  checkStyleMtext("Elevation Only", "84.67");
  checkStyleMtext("Elevation and Description", "84.67\nFINGRADE");
  checkStyleMtext("Description Only", "FINGRADE");
  checkStyleMtext("Point Number Only", "513");
  checkStyleMtext("Point# and Description", "513\nFINGRADE");
  checkStyleMtext("Point#-Elevation-Description", "513\n84.67\nFINGRADE");
  checkStyleMtext("Northing and Easting", "N:1330.55\nE:963.78");
  checkStyleMtext("Standard", "513\n84.667\nFINGRADE");
  checkStyleMtext("no points", "");
  checkStyleMtext("<none>", "");
}

TEST_CASE("Label offsets are stored and resolved per point label style per label component",
          "[survey-point][civil3d][points][styles]") {
  SurveyPoint pt{};
  pt.id = 42;
  pt.easting = 100.0;
  pt.northing = 200.0;
  pt.elevation = 55.25;
  pt.description = "EDGE";

  SurveyPointLabelStyleDefinition styleA;
  styleA.name = "Style A";
  styleA.visible = true;
  styleA.civilTextContents = {"<[33574914(2097|2387|2433|2657|2593|2609)]>", "<[67129348(2449)]>"};
  styleA.components = MaterializeSurveyPointLabelComponents(styleA);
  REQUIRE(styleA.components.size() == 2);
  // Anchor both components independently to <Feature> with distinct per-part offsets.
  styleA.components[0].anchorComponent = "<Feature>";
  styleA.components[0].anchorPoint = "Middle Right";
  styleA.components[0].attachment = "Middle Left";
  styleA.components[0].xOffsetInches = 0.25f;
  styleA.components[0].yOffsetInches = 0.15f;

  styleA.components[1].anchorComponent = "<Feature>";
  styleA.components[1].anchorPoint = "Middle Right";
  styleA.components[1].attachment = "Middle Left";
  styleA.components[1].xOffsetInches = 0.40f;
  styleA.components[1].yOffsetInches = -0.20f;

  SurveyPointLabelStyleDefinition styleB;
  styleB.name = "Style B";
  styleB.visible = true;
  styleB.civilTextContents = {"<[33574914(2097|2387|2433|2657|2593|2609)]>"};
  styleB.components = MaterializeSurveyPointLabelComponents(styleB);
  REQUIRE(styleB.components.size() == 1);
  styleB.components[0].anchorComponent = "<Feature>";
  styleB.components[0].anchorPoint = "Middle Left";
  styleB.components[0].attachment = "Middle Right";
  styleB.components[0].xOffsetInches = -0.10f;
  styleB.components[0].yOffsetInches = 0.0f;

  const auto partsA = LayoutSurveyPointLabelComponents(pt, styleA, 0.05, 2);
  REQUIRE(partsA.size() == 2);
  CHECK(partsA[0].text == "55.25");
  CHECK(partsA[0].minX == Catch::Approx(0.05 + 0.25));
  CHECK(0.5 * (partsA[0].minY + partsA[0].maxY) == Catch::Approx(0.15));
  CHECK(partsA[1].text == "EDGE");
  CHECK(partsA[1].minX == Catch::Approx(0.05 + 0.40));
  CHECK(0.5 * (partsA[1].minY + partsA[1].maxY) == Catch::Approx(-0.20));

  const auto partsB = LayoutSurveyPointLabelComponents(pt, styleB, 0.05, 2);
  REQUIRE(partsB.size() == 1);
  CHECK(partsB[0].maxX == Catch::Approx(-0.05 - 0.10));

  // Verify RepositionSurveyLabelMtextForPoint uses each style's own per-part offsets, not the global offset.
  AppCommandState st;
  st.drawing.modelUnitsPerPlottedInch = 10.f;
  st.drawing.display.surveyLabelOffsetEastPlottedIn = 9.0f;   // intentionally huge global fallback that must NOT be used
  st.drawing.display.surveyLabelOffsetNorthPlottedIn = 9.0f;
  st.drawing.surveyPointLabelStyles = {styleA, styleB};

  SurveyPoint pA = pt;
  pA.id = 1;
  pA.labelStyleName = "Style A";
  pA.labelStyle = ResolveSurveyPointLabelStyle(pA, st.drawing.surveyPointStyles, st.drawing.surveyPointLabelStyles);
  SurveyPoint pB = pt;
  pB.id = 2;
  pB.labelStyleName = "Style B";
  pB.labelStyle = ResolveSurveyPointLabelStyle(pB, st.drawing.surveyPointStyles, st.drawing.surveyPointLabelStyles);
  st.drawing.surveyPoints = {pA, pB};
  EnsureSurveyPointLabelMtext(st, 0, nullptr);
  EnsureSurveyPointLabelMtext(st, 1, nullptr);

  REQUIRE(st.drawing.cadAnnotations.size() == 2);
  // Style A lies east of the point around x = 100 + (0.05 + 0.25)*10 = 103 (NOT 190 from global offset!).
  CHECK(st.drawing.cadAnnotations[0].boxMinX > 102.0f);
  CHECK(st.drawing.cadAnnotations[0].boxMinX < 104.0f);
  // Style B lies west of the point (maxX around 100 - 0.15*10 = 98.5).
  CHECK(st.drawing.cadAnnotations[1].boxMaxX < 99.5f);
}

TEST_CASE("Survey label bounds follow annotation scale and stay fixed in model units during zoom",
          "[survey-point][civil3d]") {
  AppCommandState st;
  st.drawing.modelUnitsPerPlottedInch = 10.f;
  st.drawing.annotationScales = {{"1 in = 10 ft", 1.f, 10.f}, {"1 in = 40 ft", 1.f, 40.f}};
  st.currentAnnotationScaleIndex = 0;
  st.measureAnnotationText = [](float pixels, const std::string&, const std::string&, float* w, float* h) {
    *w = 2.f * pixels;
    *h = pixels;
  };
  SurveyPointLabelStyleDefinition style;
  style.name = "Number";
  style.civilTextContents = {"<[Point Number(CP)]>"};
  style.components = MaterializeSurveyPointLabelComponents(style);
  st.drawing.surveyPointLabelStyles.push_back(style);
  SurveyPoint point;
  point.id = 100;
  point.labelStyleName = style.name;
  point.labelStyle = ResolveSurveyPointLabelStyle(point, st.drawing.surveyPointStyles, st.drawing.surveyPointLabelStyles);
  st.drawing.surveyPoints.push_back(point);
  EnsureSurveyPointLabelMtext(st, 0, nullptr);

  REQUIRE(st.drawing.cadAnnotations.size() == 1);
  const auto& label = st.drawing.cadAnnotations.front();
  const float originalWidth = label.boxMaxX - label.boxMinX;
  REQUIRE(originalWidth > 0.f);
  SetCurrentAnnotationScaleIndex(st, 1);
  CHECK(label.boxMaxX - label.boxMinX == Catch::Approx(4.f * originalWidth));

  st.viewportLastSurveyLayoutOrthoHalfH *= 16.f;
  RepositionSurveyLabelMtextForPoint(st, 0);
  CHECK(label.boxMaxX - label.boxMinX == Catch::Approx(4.f * originalWidth));
}

TEST_CASE("Survey marker size follows the selected scale only in drawing-scale mode", "[survey-point][civil3d]") {
  SurveyPointStyleDefinition style;
  style.hasExplicitMarkerGeometry = true;
  style.crossSpanPlottedInches = 0.2f;
  CHECK(SurveyPointMarkerHalfWorld(&style, .1f, 10.f, 50.f) == Catch::Approx(1.0));
  CHECK(SurveyPointMarkerHalfWorld(&style, .1f, 40.f, 25.f) == Catch::Approx(4.0));

  style.markerSize = 4.0;
  style.markerSizeType = 2;
  CHECK(SurveyPointMarkerHalfWorld(&style, .1f, 10.f, 50.f) == Catch::Approx(2.0));
  CHECK(SurveyPointMarkerHalfWorld(&style, .1f, 40.f, 25.f) == Catch::Approx(2.0));

  style.markerSizeType = 1;
  CHECK(SurveyPointMarkerHalfWorld(&style, .1f, 10.f, 50.f) == Catch::Approx(2.0));
  CHECK(SurveyPointMarkerHalfWorld(&style, .1f, 40.f, 25.f) == Catch::Approx(1.0));
}

TEST_CASE("Civil label tokens preserve literal numbers and honor length and case modifiers", "[survey-point][civil3d]") {
  SurveyPoint pt;
  pt.elevation = 10.0;
  pt.easting = 10.0;
  pt.northing = 1.0;
  pt.description = "Mixed Case";
  const SurveyPointLabelFormat feet{.3048};
  CHECK(FormatSurveyPointLabelExpression(pt, "Lot 2097 <[33574914(2098|2387)]> 2387", 4, 0, 0, feet)
        == "Lot 2097 3.05 2387");
  CHECK(FormatSurveyPointLabelExpression(pt, "<[Easting(Uin|P0)]> <[Northing(Um|P2)]>", 4, 0, 9, feet)
        == "120 3.05");
  CHECK(FormatSurveyPointLabelExpression(pt, "<[67129348(2450)]> <[67129348(2451)]>", 4)
        == "MIXED CASE mixed case");

  SurveyPointLabelStyleDefinition legacy;
  legacy.name = "Standard";
  legacy.components = MaterializeSurveyPointLabelComponents(legacy);
  SurveyLabelStyleTemplates templates;
  templates.numberDesc = "Lot {id} - {desc}";
  pt.id = 9;
  pt.labelStyle = SurveyPointLabelStyle::NumberDesc;
  CHECK(ResolveSurveyPointLabelStyle(pt, {}, {legacy}) == SurveyPointLabelStyle::NumberDesc);
  CHECK(FormatSurveyPointWithLabelStyle(pt, legacy, 2, 0, 0, {.3048, &templates}) == "Lot 9 - Mixed Case");
}

TEST_CASE("Rotated Civil label bounds drive component anchors", "[survey-point][civil3d]") {
  SurveyPoint pt;
  SurveyPointLabelStyleDefinition style;
  SurveyPointLabelComponent first;
  first.name = "Heading";
  first.contents = "Heading";
  first.attachment = "Bottom Left";
  first.rotationDeg = 90.f;
  SurveyPointLabelComponent second = first;
  second.name = "Details";
  second.contents = "Details";
  second.anchorComponent = first.name;
  second.anchorPoint = "Top Left";
  second.rotationDeg = 0.f;
  style.components = {first, second};
  const auto parts = LayoutSurveyPointLabelComponents(pt, style, 0.0, 2, 0.0, 0.0,
      [](const std::string&, float, double* width, double* height) { *width = 2.0; *height = 1.0; });
  REQUIRE(parts.size() == 2);
  CHECK(parts[0].maxX - parts[0].minX == Catch::Approx(1.0));
  CHECK(parts[0].maxY - parts[0].minY == Catch::Approx(2.0));
  CHECK(parts[1].attachY == Catch::Approx(parts[0].maxY));
}

// What dimensions say, held to hand math under styles that scale, round, add alternate units, tolerances and limits
// (issue #1908). Plain and angular dimensions are held to it in MeasurementAgreementTests.cpp.
#include <catch2/catch_test_macros.hpp>

#include <cstdio>
#include <string>
#include <vector>

#include "CadCommands.hpp"
#include "DimensionStyle.hpp"

namespace {

std::string Zeros(int places) { return places == 0 ? "0" : "0." + std::string(static_cast<size_t>(places), '0'); }

/// The text of a dimension drawn along a line \p mils long under \p style.
std::string Drawn(long long mils, const DimensionStyle& style) {
  AppCommandState st;
  st.drawing.activeDimensionStyle = style;
  st.drawing.dimensionStyles = {style};
  std::vector<std::string> log;
  char to[64];
  std::snprintf(to, sizeof(to), "%lld.%03lld,0", mils / 1000, mils % 1000);
  for (const std::string& line : {std::string("DIMALIGNED"), std::string("0,0"), std::string(to), std::string("0,20")}) {
    char buf[96];
    std::snprintf(buf, sizeof(buf), "%s", line.c_str());
    ProcessCommandLineSubmit(buf, sizeof(buf), st, log);
  }
  return st.drawing.cadAnnotations.size() == 1 ? st.drawing.cadAnnotations[0].text : "(no dimension)";
}

}  // namespace

TEST_CASE("Dimension text matches hand math under every style setting", "[handmath][dims][issue1908]") {
  int checked = 0, wrong = 0;
  std::string first;
  const auto expect = [&](int row, const char* what, const std::string& got, const std::string& want) {
    ++checked;
    if (got != want && ++wrong <= 8) first += "\n  row " + std::to_string(row) + " " + what + ": " + got + ", by hand " + want;
  };
  int row = 0;
  const auto dim = [&](long long mils, double scale, int places, DimUnitFormat format, const char* step, const char* other, int otherPlaces,
                       const char* otherStep, int tolerancePlaces, const char* up, const char* down, const std::string& main,
                       const std::string& alternate, const std::string& high, const std::string& low, const std::string& plus,
                       const std::string& minus) {
    ++row;
    DimensionStyle style;
    style.unitScale = scale;
    style.unitPrecision = places;
    style.unitFormat = format;
    style.props["roundOff"] = step;
    expect(row, "length", Drawn(mils, style), main);
    style.props["altEnabled"] = "1";
    style.props["altMultiplier"] = other;
    style.props["altPrecision"] = Zeros(otherPlaces);
    style.props["altRound"] = otherStep;
    expect(row, "alternate", Drawn(mils, style), main + " [" + alternate + "]");
    style.props.erase("altEnabled");
    style.props["tolPrecision"] = Zeros(tolerancePlaces);
    style.props["tolUpper"] = up;
    style.props["tolLower"] = down;
    style.props["tolMethod"] = "Limits";
    expect(row, "limits", Drawn(mils, style), high + "\n" + low);
    style.props["tolMethod"] = "Deviation";
    expect(row, "deviation", Drawn(mils, style), main + " +" + plus + "/-" + minus);
    style.props["tolMethod"] = "Symmetrical";
    expect(row, "tolerance", Drawn(mils, style), main + " \xC2\xB1" + plus);
  };
#define DIM(mils, scale, places, format, ...) dim(mils, scale, places, DimUnitFormat::format, __VA_ARGS__);
#include "HandMathDims.inc"
#undef DIM
  INFO(wrong << " of " << checked << " wrong" << first);
  CHECK(wrong == 0);
  CHECK(checked >= 4000);
}

TEST_CASE("Dimension text matches what AutoCAD prints", "[handmath][dims][issue1908]") {
  // AutoCAD 2025, DIMALIGNED on a line this long, DIMZIN 0.
  DimensionStyle style;
  style.props = {{"roundOff", "5"}, {"altEnabled", "1"}, {"altMultiplier", "25.4"}, {"altPrecision", "0.00"}};
  CHECK(Drawn(403123, style) == "405.00 [10239.32]");
  style.props["altMultiplier"] = "0.3048";
  style.props["altPrecision"] = "0.000";
  CHECK(Drawn(403123, style) == "405.00 [122.872]");
  style.props["altRound"] = "0.5";
  CHECK(Drawn(403123, style) == "405.00 [123.000]");
  style.props = {{"roundOff", "5"}, {"tolMethod", "Limits"}, {"tolPrecision", "0.00"}, {"tolUpper", "0.1"}, {"tolLower", "0.2"}};
  CHECK(Drawn(403123, style) == "405.10\n404.80");
  style.props["roundOff"] = "0";
  CHECK(Drawn(403245, style) == "403.35\n403.05");
  style.props["tolMethod"] = "Symmetrical";
  style.props["tolUpper"] = "0.125";
  CHECK(Drawn(403123, style) == "403.12 \xC2\xB1" "0.13");
  style.props["tolMethod"] = "Deviation";
  style.props["tolLower"] = "0.245";
  CHECK(Drawn(403123, style) == "403.12 +0.13/-0.25");
}

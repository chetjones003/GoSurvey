#include "AcadMtextCodes.hpp"

#include <catch2/catch_test_macros.hpp>

#include <string>

// Issue #1685: AutoCAD MTEXT codes are read into GoSurvey text, and plain text is written so AutoCAD
// shows it as typed.

TEST_CASE("MTEXT paragraph codes become line breaks (issue #1685)", "[mtextcodes][issue1685]") {
  CHECK(AcadMtextToRichWire(R"(GT BASE\PANCHOR SUPPORT)") == "GT BASE\nANCHOR SUPPORT");
  CHECK(AcadMtextToRichWire(R"(A\~B)") == "A B");
}

TEST_CASE("MTEXT escapes and formatting codes read as text (issue #1685)", "[mtextcodes][issue1685]") {
  CHECK(AcadMtextToRichWire(R"(C:\\temp \{x\})") == R"(C:\temp {x})");
  CHECK(AcadMtextToRichWire(R"({\H2.5;\C1;\A1;BIG} text)") == "BIG text");
  CHECK(AcadMtextToRichWire(R"(\Lunder\l plain)") == "[[u]]under[[/u]] plain");
  CHECK(AcadMtextToRichWire(R"({\fArial|b1|i0;Bold} plain)") == "[[font:Arial]][[b]]Bold[[/b]][[/font]] plain");
  CHECK(AcadMtextToRichWire(R"(1\S1^2; in)") == "11/2 in");
  CHECK(AcadMtextToRichWire("90%%d") == "90\xC2\xB0");
  CHECK(AcadMtextToRichWire(R"(N45\U+00B030'E)") == "N45\xC2\xB0" "30'E");
  CHECK(AcadMtextToRichWire(R"(\U+20AC5)") == "\xE2\x82\xAC" "5");
  CHECK(AcadMtextToRichWire(R"(\U+zz)") == "U+zz");  // not a code point: read as text
}

TEST_CASE("MTEXT Unicode escapes decode UTF-16 surrogate pairs (issue #1685)", "[mtextcodes][issue1685]") {
  CHECK(AcadMtextToRichWire(R"(\U+D83D\U+DE00)") == "\xF0\x9F\x98\x80");
  CHECK(AcadMtextToRichWire(R"(\U+D83D\U+0041\U+DE00)") == "\xEF\xBF\xBD" "A" "\xEF\xBF\xBD");
  CHECK(AcadMtextToRichWire(R"(X\U+D800)") == "X\xEF\xBF\xBD");
  CHECK(AcadMtextToRichWire(R"(\U+0000)") == "\xEF\xBF\xBD");
}

TEST_CASE("MTEXT field codes pass through untouched (issue #1685)", "[mtextcodes][issue1685]") {
  const std::string field = R"(%<\AcVar Date \f "M/d/yyyy">%)";
  CHECK(AcadMtextToRichWire("Plotted " + field + R"(\Pend)") == "Plotted " + field + "\nend");
  CHECK(AcadMtextWireFromPlain("Plotted " + field) == "Plotted " + field);
  const std::string nested = R"(%<\AcExpr (%<\AcVar Filename>%) \f "%tc1">%)";
  CHECK(AcadMtextToRichWire(nested) == nested);
}

TEST_CASE("Plain text is escaped for MTEXT and reads back unchanged (issue #1685)", "[mtextcodes][issue1685]") {
  const std::string plain = "Line {1}\r\nC:\\temp\\file";
  CHECK(AcadMtextWireFromPlain(plain) == R"(Line \{1\}\PC:\\temp\\file)");
  CHECK(AcadMtextToRichWire(AcadMtextWireFromPlain(plain)) == "Line {1}\nC:\\temp\\file");
  CHECK(AcadMtextWireFromPlain("").empty());
  // An unclosed field is ordinary text.
  CHECK(AcadMtextWireFromPlain("50%< done") == "50%< done");
}

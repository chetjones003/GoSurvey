#include "AcadMtextCodes.hpp"
#include "GoSurvey/Document/MtextRichFormat.hpp"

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
  CHECK(AcadMtextToRichWire(R"({\H2.5;\C1;\A1;BIG} text)") == "[[color:FF0000]]BIG[[/color]] text");  // #1624
  CHECK(AcadMtextToRichWire(R"(\Lunder\l plain)") == "[[u]]under[[/u]] plain");
  CHECK(AcadMtextToRichWire(R"({\fArial|b1|i0;Bold} plain)") == "[[font:Arial]][[b]]Bold[[/b]][[/font]] plain");
  CHECK(AcadMtextToRichWire(R"(1\S1^2; in)") == "1[[stack]]1^2[[/stack]] in");  // #1624: a stack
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

TEST_CASE("MTEXT formatting is read from AutoCAD codes and written back (issue #1624)", "[mtextcodes][issue1624]") {
  CHECK(AcadMtextToRichWire(R"(\Oover\o \Kstrike\k)") == "[[o]]over[[/o]] [[s]]strike[[/s]]");
  CHECK(AcadMtextToRichWire(R"({\H5;big})", 2.5) == "[[h:2]]big[[/h]]");  // an absolute height, against the object's
  CHECK(AcadMtextToRichWire(R"({\H1.5x;\W0.8;\Q15;\T1.2;x})") == "[[h:1.5]][[w:0.8]][[q:15]][[t:1.2]]x[[/t]][[/q]][[/w]][[/h]]");
  CHECK(AcadMtextToRichWire(R"(m\S2^;)") == "m[[sup]]2[[/sup]]");
  CHECK(AcadMtextToRichWire(R"(H\S^2;O)") == "H[[sub]]2[[/sub]]O");
  CHECK(AcadMtextToRichWire(R"(\pxqc;Centered\PLeft)") == "[[pa:c]]Centered\nLeft");
  // AutoCAD \c uses 24-bit BGR (red = 255, blue = 16711680); malformed \c; is ignored.
  CHECK(AcadMtextToRichWire(R"({\c255;red}{\c16711680;blue}{\c;plain})") ==
        "[[color:FF0000]]red[[/color]][[color:0000FF]]blue[[/color]]plain");
  CHECK(AcadMtextWireFromRich("[[color:FF0000]]red[[/color]]", "Arial", 2.5) == R"({\c255;red})");
  // A line break right after a superscript stays outside \S...;.
  CHECK(AcadMtextWireFromRich("m[[sup]]2\n[[/sup]]next", "Arial", 2.5) == R"(m\S2^;\Pnext)");

  // A formatted wire written for AutoCAD and read back is the same wire.
  const std::string wire =
      "[[pa:c]]Title\n[[font:Arial]][[b]]Bold[[/b]][[/font]] [[o]]over[[/o]] [[s]]strike[[/s]] [[h:1.5]]big[[/h]] [[w:0.8]]narrow[[/w]] "
      "[[q:15]]slant[[/q]] [[t:1.5]]wide[[/t]] m[[sup]]2[[/sup]] H[[sub]]2[[/sub]]O [[stack]]1/2[[/stack]] "
      "[[color:FF0000]]red[[/color]] [[u]]under[[/u]]";
  const std::string acad = AcadMtextWireFromRich(wire, "Arial", 2.5);
  CHECK(acad.find(R"(\pxqc;Title\P)") == 0);
  CHECK(MtextRichNormalize(AcadMtextToRichWire(acad, 2.5)) == MtextRichNormalize(wire));
}

TEST_CASE("AutoCAD MTEXT list markers and indentation import as nested lists", "[mtextcodes][mtextlists]") {
  const std::string acad = R"(\pxi-3,l3,t3;\U+2022^IFirst\P\pxi-6,l6,t6;\U+2022^IChild\P\pxi-3,l3,t3;2.^ISecond)";
  const std::string rich = AcadMtextToRichWire(acad);
  CHECK(rich == "[[li:bullet:0]]First\n[[li:bullet:1]]Child\n[[li:number:0]]Second");
  CHECK(MtextRichNormalize(AcadMtextToRichWire(AcadMtextWireFromRich(rich, "Arial", 2.5))) ==
        MtextRichNormalize(rich));
}

TEST_CASE("AutoCAD dimension text decodes its codes, and plain text writes back without font codes", "[mtextcodes][issue1818]") {
  CHECK(AcadMtextToRichWire(R"(\A1;90\U+00B001'33")") == "90\xC2\xB0" "01'33\"");
  CHECK(AcadMtextToRichWire(R"(<>\X1.5 MIN)") == "<>\n1.5 MIN");  // \X: the text below the dimension line
  CHECK(AcadMtextWireFromRich("90\xC2\xB0" "01'33\"", "romans.shx", 0.0) == "90\xC2\xB0" "01'33\"");
  CHECK(AcadMtextWireFromRich(R"(C:\temp {a})", "Arial", 0.0) == R"(C:\\temp \{a\})");
}

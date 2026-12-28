#include <catch2/catch_test_macros.hpp>

#include <GoSurvey/Core/StringUtil.hpp>

TEST_CASE("String utilities trim whitespace and lowercase ASCII", "[core][string]") {
  CHECK(StringUtil::trimCopy(" \tGoSurvey Core\r\n") == "GoSurvey Core");
  CHECK(StringUtil::trimCopy(" \t\r\n").empty());
  CHECK(StringUtil::toLowerAsciiCopy("GoSurvey CORE 123") == "gosurvey core 123");
}

TEST_CASE("Comma fields keep a quoted name whole", "[core][string]") {
  using Fields = std::vector<std::string>;
  CHECK(StringUtil::splitCommaFields("Ground , 1.5,, x") == Fields{"Ground", "1.5", "", "x"});
  CHECK(StringUtil::splitCommaFields("") == Fields{""});
  CHECK(StringUtil::splitCommaFields("\"Pond, North\" , SPOT") == Fields{"Pond, North", "SPOT"});
  // An inch mark is not a quote, and a lone one is only a character.
  CHECK(StringUtil::splitCommaFields("6\" main, 2") == Fields{"6\" main", "2"});
  CHECK(StringUtil::splitCommaFields("\"A\" pond, 2") == Fields{"\"A\" pond", "2"});
  CHECK(StringUtil::splitCommaFields("\"open, 2") == Fields{"\"open", "2"});
  for (const std::string name : {"Ground", "Pond, North", "\"A\", or B", "6\" main, east", "\"quoted\""})
    CHECK(StringUtil::splitCommaFields(StringUtil::commaField(name) + ", 2") == Fields{name, "2"});
}

// DIST between points at different heights, held to hand math (issue #1908). Level lines are held to it in
// MeasurementAgreementTests.cpp.
#include <catch2/catch_test_macros.hpp>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "CadCommands.hpp"

TEST_CASE("DIST reads hand-math slopes and grades", "[handmath][slopes][issue1908]") {
  int checked = 0, wrong = 0;
  std::string first;
  const auto slope = [&](long long e, long long n, long long z, long long de, long long dn, long long dz, int places, const std::string& distances,
                         const std::string& grade) {
    AppCommandState st;
    st.displayLinearPrecision = places;
    std::vector<std::string> log;
    const auto run = [&](const std::string& text) {
      char buf[256];
      std::snprintf(buf, sizeof(buf), "%s", text.c_str());
      ProcessCommandLineSubmit(buf, sizeof(buf), st, log);
    };
    const auto typed = [](long long mils) {
      char buf[64];
      std::snprintf(buf, sizeof(buf), "%s%lld.%03lld", mils < 0 ? "-" : "", std::llabs(mils) / 1000, std::llabs(mils) % 1000);
      return std::string(buf);
    };
    run("DIST");
    run(typed(e) + "," + typed(n) + "," + typed(z));
    run(typed(e + de) + "," + typed(n + dn) + "," + typed(z + dz));
    for (const std::string& want : {distances, grade}) {
      ++checked;
      bool found = false;
      for (const std::string& line : log) found = found || (line.size() >= want.size() && line.compare(line.size() - want.size(), want.size(), want) == 0);
      if (!found && ++wrong <= 6) first += "\n  by hand: " + want + "\n     read: " + (log.size() > 1 ? log[log.size() - 2] + " | " : "") + log.back();
    }
  };
#define SLOPE(...) slope(__VA_ARGS__);
#include "HandMathSlopes.inc"
#undef SLOPE
  INFO("wrong " << wrong << " of " << checked << first);
  CHECK(wrong == 0);
  CHECK(checked == 1200);
}

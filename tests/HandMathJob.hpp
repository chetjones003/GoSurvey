#pragma once

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include "CadCommands.hpp"

/// A drawing with one surface, "Ground", built by the app from typed shots, and a tally of answers held to a key (#1908).
namespace handmath {

struct Tally {
  const char* name;
  int checked = 0, wrong = 0;
  double worst = 0.0;
  std::string first;
  explicit Tally(const char* n) : name(n) {}
  bool Near(double got, double want, double tolerance, const std::string& where) {
    ++checked;
    const double off = std::fabs(got - want);
    worst = std::max(worst, std::isnan(off) ? HUGE_VAL : off / tolerance);
    if (off <= tolerance) return true;
    char buf[200];
    std::snprintf(buf, sizeof(buf), "\n  %s: got %.10f, by hand %.10f", where.c_str(), got, want);
    if (wrong++ < 4) first += buf;
    return false;
  }
  void Finish(int atLeast) const {
    INFO(name << ": wrong " << wrong << " of " << checked << ", worst " << worst << " of the tolerance" << first);
    CHECK(wrong == 0);
    CHECK(checked >= atLeast);
  }
};

/// The number after \p label in \p text, or NaN.
inline double After(const std::string& text, const std::string& label) {
  const size_t at = text.find(label);
  return at == std::string::npos ? NAN : std::strtod(text.c_str() + at + label.size(), nullptr);
}

struct Job {
  AppCommandState st;
  std::vector<std::string> log;
  long long ox = 0, oy = 0;  // the drawing's origin, thousandths

  double X(long long mils) const { return static_cast<double>(mils - ox) / 1000.0; }
  double Y(long long mils) const { return static_cast<double>(mils - oy) / 1000.0; }

  std::string Run(const std::string& text) {
    char buf[256];
    std::snprintf(buf, sizeof(buf), "%s", text.c_str());
    log.clear();
    ProcessCommandLineSubmit(buf, sizeof(buf), st, log);
    std::string all;
    for (const std::string& l : log) all += l + "\n";
    return all;
  }

  /// Coordinates past a million feet are held from a round origin near the first shot, as a real job's are.
  Job(const std::vector<std::vector<long long>>& shots, const int (&breakline)[2]) {
    st.displayLinearPrecision = 8;
    if (shots[0][0] > 1000000000) {
      ox = shots[0][0] / 1000000 * 1000000;
      oy = shots[0][1] / 1000000 * 1000000;
    }
    st.drawing.worldDocumentOriginX = static_cast<double>(ox) / 1000.0;
    st.drawing.worldDocumentOriginY = static_cast<double>(oy) / 1000.0;
    CadSurface s;
    s.name = "Ground";
    for (const auto& p : shots)
      s.addedPointXyz.insert(s.addedPointXyz.end(), {X(p[0]), Y(p[1]), static_cast<double>(p[2]) / 1000.0});
    if (breakline[0] >= 0) {
      const auto &a = shots[static_cast<size_t>(breakline[0])], &b = shots[static_cast<size_t>(breakline[1])];
      st.drawing.pushLine(CadLineRecord{X(a[0]), Y(a[1]), static_cast<double>(a[2]) / 1000.0, X(b[0]), Y(b[1]),
                                        static_cast<double>(b[2]) / 1000.0});
      EntityAttributes attrs;
      attrs.id = 700;
      st.drawing.userLineAttrs.push_back(attrs);
      CadSurfaceBreakline line;
      line.entityId = 700;
      s.breaklines.push_back(line);
    }
    st.drawing.cadSurfaces.push_back(std::move(s));
    st.drawing.cadSurfaceAttrs.resize(1);
    st.drawing.cadSurfaceAttrs[0].id = 900;
    Run("SURFACEREBUILD");
  }
  const CadTin* Tin() const { return st.drawing.cadSurfaces[0].tin.get(); }
};

}  // namespace handmath

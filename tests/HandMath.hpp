#pragma once

#include <cstdio>
#include <cstdlib>
#include <string>

/// The answer key every distance and direction readout is held to (issue #1906). HandMathCourses.py works it
/// out in 60-digit decimal arithmetic; this header only rounds that text, so nothing here shares math with the app.
namespace handmath {

struct Course {
  long long e, n, dE, dN;  // thousandths, as the surveyor types them
  const char* distance;
  const char* azimuthDeg;
  const char* azimuthSec;
  const char* angleToPrevious;
  const char* areaWithPrevious;
  int angleSure;  // bit p set: the angle to p decimals does not hang on how coordinates are stored
};

inline constexpr Course kCourses[] = {
#include "HandMathCourses.inc"
};

/// \p mils as typed: 3403776 -> "3403.776".
inline std::string Typed(long long mils) {
  char buf[48];
  std::snprintf(buf, sizeof(buf), "%s%lld.%03lld", mils < 0 ? "-" : "", std::llabs(mils) / 1000, std::llabs(mils) % 1000);
  return buf;
}

/// \p exact (a decimal string with 20 places, no sign) rounded half up by hand, digit by digit.
inline std::string Rounded(const std::string& exact, int places) {
  const size_t point = exact.find('.');
  std::string out = exact.substr(0, point + 1 + static_cast<size_t>(places));
  bool carry = exact[point + 1 + static_cast<size_t>(places)] >= '5';
  for (size_t i = out.size(); carry && i-- > 0;) {
    if (out[i] == '.') continue;
    carry = out[i] == '9';
    out[i] = carry ? '0' : static_cast<char>(out[i] + 1);
  }
  if (carry) out.insert(out.begin(), '1');
  if (places == 0) out.pop_back();  // the point
  return out;
}

inline std::string RoundedMils(long long mils, int places) {
  const std::string text = Rounded(Typed(std::llabs(mils)) + "00000000000000000", places);
  return mils < 0 && text.find_first_not_of("0.") != std::string::npos ? "-" + text : text;
}

/// Decimal degrees clockwise from north; a course that rounds up to 360 reads 0.
inline std::string Degrees(const Course& c, int places) {
  const std::string text = Rounded(c.azimuthDeg, places);
  return (text.rfind("360", 0) == 0 ? Rounded("0.00000000000000000000", places) : text) + "\xC2\xB0";
}

/// \p seconds (already rounded, \p places decimals) as D°MM'SS".
inline std::string Dms(long long units, int places) {
  long long perSecond = 1;
  for (int i = 0; i < places; ++i) perSecond *= 10;
  const long long whole = units / perSecond;
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%lld\xC2\xB0%02lld'%02lld", whole / 3600, whole / 60 % 60, whole % 60);
  std::string out = buf;
  if (places > 0) {
    std::snprintf(buf, sizeof(buf), ".%0*lld", places, units % perSecond);
    out += buf;
  }
  return out + "\"";
}

/// The azimuth in units of the last shown place of a second.
inline long long SecondUnits(const Course& c, int places) {
  std::string digits = Rounded(c.azimuthSec, places);
  if (const size_t point = digits.find('.'); point != std::string::npos) digits.erase(point, 1);
  return std::strtoll(digits.c_str(), nullptr, 10);
}

inline long long FullTurn(int places) {
  long long turn = 360 * 3600;
  for (int i = 0; i < places; ++i) turn *= 10;
  return turn;
}

inline std::string DegMinSec(const Course& c, int places) {
  return Dms(SecondUnits(c, places) % FullTurn(places), places);
}

inline std::string Bearing(const Course& c, int places) {
  const long long turn = FullTurn(places), az = SecondUnits(c, places);
  const char* ns = c.dN > 0 || (c.dN == 0 && c.dE > 0) ? "N " : "S ";
  const char* ew = c.dE > 0 || (c.dE == 0) ? " E" : " W";
  long long acute = az <= turn / 4 ? az : az <= turn / 2 ? turn / 2 - az : az <= 3 * turn / 4 ? az - turn / 2 : turn - az;
  return ns + Dms(acute, places) + ew;
}

}  // namespace handmath

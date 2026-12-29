#include <GoSurvey/Core/Units.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

namespace GoSurvey::Core {

namespace {

std::string TrimAscii(std::string_view sv) {
  std::size_t a = 0;
  std::size_t b = sv.size();
  while (a < b && std::isspace(static_cast<unsigned char>(sv[a])))
    ++a;
  while (b > a && std::isspace(static_cast<unsigned char>(sv[b - 1])))
    --b;
  return std::string(sv.substr(a, b - a));
}

void ReplaceAll(std::string& s, std::string_view from, std::string_view to) {
  for (std::size_t at = s.find(from); at != std::string::npos; at = s.find(from, at + to.size()))
    s.replace(at, from.size(), to);
}

std::string NormalizePunctuation(std::string s) {
  ReplaceAll(s, "\xE2\x80\x99", "'");   // U+2019 right single quotation mark
  ReplaceAll(s, "\xE2\x80\xB2", "'");   // U+2032 prime
  ReplaceAll(s, "\xC2\xB4", "'");       // U+00B4 acute accent
  ReplaceAll(s, "\xE2\x80\x9D", "\"");  // U+201D right double quotation mark
  ReplaceAll(s, "\xE2\x80\xB3", "\"");  // U+2033 double prime
  ReplaceAll(s, "\xE2\x80\x93", "-");   // U+2013 en dash
  ReplaceAll(s, "\xE2\x80\x94", "-");   // U+2014 em dash
  ReplaceAll(s, "\xE2\x88\x92", "-");   // U+2212 minus sign
  return s;
}

bool IsAllDigits(std::string_view s) {
  if (s.empty())
    return false;
  for (const char c : s) {
    if (c < '0' || c > '9')
      return false;
  }
  return true;
}

bool ParseUnsignedDecimal(const std::string& s, double* out) {
  if (s.empty())
    return false;
  const char first = s[0];
  if (!((first >= '0' && first <= '9') || first == '.'))
    return false;
  for (const char c : s) {
    if (c == 'x' || c == 'X' || std::isspace(static_cast<unsigned char>(c)))
      return false;
  }
  char* end = nullptr;
  const double v = std::strtod(s.c_str(), &end);
  if (end != s.c_str() + s.size() || !std::isfinite(v) || v < 0.0)
    return false;
  *out = v;
  return true;
}

bool ParseUnsignedFraction(std::string_view s, double* out) {
  const std::size_t slash = s.find('/');
  if (slash == std::string_view::npos || s.find('/', slash + 1) != std::string_view::npos)
    return false;
  const std::string_view numStr = s.substr(0, slash);
  const std::string_view denStr = s.substr(slash + 1);
  if (!IsAllDigits(numStr) || !IsAllDigits(denStr))
    return false;
  const std::string numOwned(numStr);
  const std::string denOwned(denStr);
  const double num = std::strtod(numOwned.c_str(), nullptr);
  const double den = std::strtod(denOwned.c_str(), nullptr);
  if (!std::isfinite(num) || !std::isfinite(den) || !(den > 0.0))
    return false;
  const double v = num / den;
  if (!std::isfinite(v))
    return false;
  *out = v;
  return true;
}

bool ParseUnsignedNumberOrMixed(std::string_view raw, double* out) {
  const std::string s = TrimAscii(raw);
  if (s.empty())
    return false;
  std::vector<std::string> tokens;
  std::size_t i = 0;
  while (i < s.size()) {
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i])))
      ++i;
    if (i >= s.size())
      break;
    const std::size_t start = i;
    while (i < s.size() && !std::isspace(static_cast<unsigned char>(s[i])))
      ++i;
    tokens.push_back(s.substr(start, i - start));
    if (tokens.size() > 2)
      return false;
  }
  if (tokens.size() == 1) {
    const std::string& tok = tokens[0];
    if (tok.find('/') != std::string::npos) {
      const std::size_t dash = tok.find('-');
      if (dash != std::string::npos) {
        const std::string_view wholeStr(tok.data(), dash);
        const std::string_view fracStr(tok.data() + dash + 1, tok.size() - dash - 1);
        double frac = 0.0;
        if (!IsAllDigits(wholeStr) || !ParseUnsignedFraction(fracStr, &frac))
          return false;
        const std::string wholeOwned(wholeStr);
        const double whole = std::strtod(wholeOwned.c_str(), nullptr);
        const double v = whole + frac;
        if (!std::isfinite(v))
          return false;
        *out = v;
        return true;
      }
      return ParseUnsignedFraction(tok, out);
    }
    return ParseUnsignedDecimal(tok, out);
  }
  if (tokens.size() == 2) {
    double frac = 0.0;
    if (!IsAllDigits(tokens[0]) || !ParseUnsignedFraction(tokens[1], &frac))
      return false;
    const double whole = std::strtod(tokens[0].c_str(), nullptr);
    const double v = whole + frac;
    if (!std::isfinite(v))
      return false;
    *out = v;
    return true;
  }
  return false;
}

bool EndsWithUnitWord(const std::string& s, char u0, char u1) {
  if (s.size() < 3)
    return false;
  const auto low = [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); };
  if (low(s[s.size() - 2]) != u0 || low(s[s.size() - 1]) != u1)
    return false;
  const unsigned char before = static_cast<unsigned char>(s[s.size() - 3]);
  return !std::isalpha(before);
}

double ConvertFeetInchesToInsUnits(double feet, double inches, int insUnits, bool usSurveyFoot) {
  if (insUnits == 1)
    return feet * 12.0 + inches;
  const double totalFeet = feet + inches / 12.0;
  if (insUnits == 2 || insUnits == 0)
    return totalFeet;
  const double metersPerUnit = MetersPerInsUnit(insUnits, usSurveyFoot);
  if (!(metersPerUnit > 0.0))
    return totalFeet;
  const double metersPerFoot = MetersPerInsUnit(2, usSurveyFoot);
  return totalFeet * (metersPerFoot / metersPerUnit);
}

}  // namespace

double MetersPerInsUnit(int insUnits, bool usSurveyFoot) {
  constexpr double kUsSurveyFootMeters = 1200.0 / 3937.0;
  constexpr double kInternationalFootMeters = 0.3048;
  switch (insUnits) {
    case 1: return 0.0254;
    case 2: return usSurveyFoot ? kUsSurveyFootMeters : kInternationalFootMeters;
    case 4: return 0.001;
    case 6: return 1.0;
    default: return 0.0;
  }
}

bool ParseLinearMeasurement(std::string_view raw, double* outValue, int insUnits, bool usSurveyFoot) {
  if (!outValue)
    return false;
  std::string s = TrimAscii(NormalizePunctuation(std::string(raw)));
  if (s.empty())
    return false;

  double sign = 1.0;
  if (s[0] == '-') {
    sign = -1.0;
    s.erase(0, 1);
  } else if (s[0] == '+') {
    s.erase(0, 1);
  }
  if (s.empty() || std::isspace(static_cast<unsigned char>(s[0])) || s[0] == '+' || s[0] == '-')
    return false;

  double result = 0.0;
  const std::size_t ftPos = s.find('\'');
  if (ftPos != std::string::npos) {
    if (s.find('\'', ftPos + 1) != std::string::npos)
      return false;
    double feet = 0.0;
    if (!ParseUnsignedNumberOrMixed(std::string_view(s).substr(0, ftPos), &feet))
      return false;
    std::string rest = TrimAscii(std::string_view(s).substr(ftPos + 1));
    double inches = 0.0;
    if (!rest.empty()) {
      if (rest[0] == '-') {
        rest = TrimAscii(std::string_view(rest).substr(1));
        if (rest.empty())
          return false;
      }
      if (rest.back() == '"') {
        rest = TrimAscii(std::string_view(rest).substr(0, rest.size() - 1));
        if (rest.empty() || rest.find('"') != std::string::npos)
          return false;
      } else if (EndsWithUnitWord(rest, 'i', 'n')) {
        rest = TrimAscii(std::string_view(rest).substr(0, rest.size() - 2));
        if (rest.empty() || rest.find('"') != std::string::npos)
          return false;
      } else if (rest.find('"') != std::string::npos) {
        return false;
      }
      if (!ParseUnsignedNumberOrMixed(rest, &inches))
        return false;
    }
    result = sign * ConvertFeetInchesToInsUnits(feet, inches, insUnits, usSurveyFoot);
  } else if (s.back() == '"') {
    std::string inchStr = TrimAscii(std::string_view(s).substr(0, s.size() - 1));
    if (inchStr.empty() || inchStr.find('"') != std::string::npos)
      return false;
    double inches = 0.0;
    if (!ParseUnsignedNumberOrMixed(inchStr, &inches))
      return false;
    result = sign * ConvertFeetInchesToInsUnits(0.0, inches, insUnits, usSurveyFoot);
  } else if (s.find('"') != std::string::npos) {
    return false;
  } else if (EndsWithUnitWord(s, 'f', 't')) {
    double feet = 0.0;
    if (!ParseUnsignedNumberOrMixed(std::string_view(s).substr(0, s.size() - 2), &feet))
      return false;
    result = sign * ConvertFeetInchesToInsUnits(feet, 0.0, insUnits, usSurveyFoot);
  } else if (EndsWithUnitWord(s, 'i', 'n')) {
    double inches = 0.0;
    if (!ParseUnsignedNumberOrMixed(std::string_view(s).substr(0, s.size() - 2), &inches))
      return false;
    result = sign * ConvertFeetInchesToInsUnits(0.0, inches, insUnits, usSurveyFoot);
  } else {
    double val = 0.0;
    if (!ParseUnsignedNumberOrMixed(s, &val))
      return false;
    result = sign * val;
  }

  if (!std::isfinite(result))
    return false;
  if (result == 0.0)
    result = 0.0;
  *outValue = result;
  return true;
}

}  // namespace GoSurvey::Core

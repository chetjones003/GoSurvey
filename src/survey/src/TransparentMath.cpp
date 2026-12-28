#include "GoSurvey/Survey/TransparentMath.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace survey::transparent {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kDegToRad = kPi / 180.0;
constexpr double kRadToDeg = 180.0 / kPi;

std::string Trim(const std::string& s) {
  std::size_t a = 0;
  while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
  std::size_t b = s.size();
  while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
  return s.substr(a, b - a);
}

std::string ToUpperAscii(std::string s) {
  for (char& c : s)
    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return s;
}

bool ParseDoubleStrict(const std::string& raw, double* out) {
  const std::string s = Trim(raw);
  if (s.empty() || !out) return false;
  char* end = nullptr;
  const double v = std::strtod(s.c_str(), &end);
  if (!end || *end != '\0' || !std::isfinite(v)) return false;
  *out = v;
  return true;
}

bool ParseIntStrict(const std::string& raw, int* out) {
  const std::string s = Trim(raw);
  if (s.empty() || !out) return false;
  char* end = nullptr;
  const long v = std::strtol(s.c_str(), &end, 10);
  if (!end || *end != '\0') return false;
  *out = static_cast<int>(v);
  return true;
}

/// Converts DD.MMSS[sss] dot notation to decimal degrees.
bool ParseDdmmssValue(const std::string& raw, double* outDegrees) {
  const std::string s = Trim(raw);
  if (s.empty()) return false;
  std::size_t pos = 0;
  double sign = 1.0;
  if (s[pos] == '+') {
    ++pos;
  } else if (s[pos] == '-') {
    sign = -1.0;
    ++pos;
  }
  const std::string body = s.substr(pos);
  if (body.empty()) return false;
  const std::size_t dot = body.find('.');
  if (dot == std::string::npos) {
    double deg = 0.0;
    if (!ParseDoubleStrict(body, &deg)) return false;
    *outDegrees = sign * deg;
    return true;
  }
  const std::string degStr = body.substr(0, dot);
  const std::string frac = body.substr(dot + 1);
  for (char c : degStr)
    if (!std::isdigit(static_cast<unsigned char>(c))) return false;
  for (char c : frac)
    if (!std::isdigit(static_cast<unsigned char>(c))) return false;
  const double deg = degStr.empty() ? 0.0 : std::strtod(degStr.c_str(), nullptr);
  if (frac.empty()) {
    *outDegrees = sign * deg;
    return true;
  }
  // Pad frac on the right with zeros so "45.3" -> 45d 30m 00s, "45.3015" -> 45d 30m 15s,
  // "45.30155" -> 45d 30m 15.5s.
  std::string padded = frac;
  while (padded.size() < 4) padded.push_back('0');
  const int mm = (padded[0] - '0') * 10 + (padded[1] - '0');
  const int ssInt = (padded[2] - '0') * 10 + (padded[3] - '0');
  double ssFrac = 0.0;
  if (padded.size() > 4) {
    const std::string sub = "0." + padded.substr(4);
    ssFrac = std::strtod(sub.c_str(), nullptr);
  }
  if (mm >= 60 || ssInt >= 60) return false;
  const double total = deg + static_cast<double>(mm) / 60.0 + (static_cast<double>(ssInt) + ssFrac) / 3600.0;
  *outDegrees = sign * total;
  return std::isfinite(*outDegrees);
}

/// Replaces UTF-8 degree/prime/double-prime symbols with ASCII d/'/" for uniform parsing.
std::string NormalizeDmsSymbols(const std::string& raw) {
  std::string out;
  out.reserve(raw.size());
  for (std::size_t i = 0; i < raw.size();) {
    const unsigned char c = static_cast<unsigned char>(raw[i]);
    if (c == 0xC2 && i + 1 < raw.size() && static_cast<unsigned char>(raw[i + 1]) == 0xB0) {
      out.push_back('d');
      i += 2;
    } else if (c == 0xE2 && i + 2 < raw.size() && static_cast<unsigned char>(raw[i + 1]) == 0x80 &&
               static_cast<unsigned char>(raw[i + 2]) == 0xB2) {
      out.push_back('\'');
      i += 3;
    } else if (c == 0xE2 && i + 2 < raw.size() && static_cast<unsigned char>(raw[i + 1]) == 0x80 &&
               static_cast<unsigned char>(raw[i + 2]) == 0xB3) {
      out.push_back('"');
      i += 3;
    } else {
      out.push_back(raw[i]);
      ++i;
    }
  }
  return out;
}

bool ParseExplicitDms(const std::string& raw, double* outDegrees) {
  const std::string norm = NormalizeDmsSymbols(Trim(raw));
  if (norm.empty()) return false;

  std::string work = norm;
  double sign = 1.0;
  if (!work.empty() && work[0] == '-') {
    sign = -1.0;
    work.erase(work.begin());
  } else if (!work.empty() && work[0] == '+') {
    work.erase(work.begin());
  }
  if (work.empty()) return false;

  // Detect explicit d/D/m/M/s/S/'/"/:/- markers or space-separated D M [S]
  const bool hasMarker =
      work.find_first_of("dDmMsS'\":-") != std::string::npos;
  const bool hasSpace = work.find_first_of(" \t") != std::string::npos;
  if (!hasMarker && !hasSpace) return false;
  // Reject trailing separator like "45-" or "45:"
  if (work.back() == '-' || work.back() == ':') return false;

  // Replace separators with spaces
  for (char& c : work) {
    if (c == 'd' || c == 'D' || c == 'm' || c == 'M' || c == 's' || c == 'S' ||
        c == '\'' || c == '"' || c == ':' || c == '-' || c == '\t') {
      c = ' ';
    }
  }
  std::istringstream iss(work);
  std::vector<double> parts;
  std::string tok;
  while (iss >> tok) {
    double v = 0.0;
    if (!ParseDoubleStrict(tok, &v) || v < 0.0) return false;
    parts.push_back(v);
  }
  if (parts.empty() || parts.size() > 3) return false;
  const double d = parts[0];
  const double m = parts.size() >= 2 ? parts[1] : 0.0;
  const double s = parts.size() >= 3 ? parts[2] : 0.0;
  if (m >= 60.0 || s >= 60.0) return false;
  *outDegrees = sign * (d + m / 60.0 + s / 3600.0);
  return std::isfinite(*outDegrees);
}

}  // namespace

double NormalizeAzimuthDeg(double deg) {
  if (!std::isfinite(deg)) return 0.0;
  double r = std::fmod(deg, 360.0);
  if (r < 0.0) r += 360.0;
  if (r >= 360.0) r = 0.0;
  return r;
}

bool ParseAngleDeg(const std::string& raw, bool ddmmssDefault, double* outDegrees) {
  if (!outDegrees) return false;
  const std::string s = Trim(raw);
  if (s.empty()) return false;
  if (ParseExplicitDms(s, outDegrees)) return true;
  if (ddmmssDefault) {
    return ParseDdmmssValue(s, outDegrees);
  }
  return ParseDoubleStrict(s, outDegrees);
}

bool ParseLatLonDeg(const std::string& raw, bool latitude, double* outDegrees) {
  std::string s = Trim(raw);
  if (s.empty()) return false;
  const char last = static_cast<char>(std::toupper(static_cast<unsigned char>(s.back())));
  if (last != 'N' && last != 'S' && last != 'E' && last != 'W') return ParseAngleDeg(s, false, outDegrees);
  if (latitude != (last == 'N' || last == 'S')) return false;
  s.pop_back();
  double deg = 0.0;
  if (!outDegrees || !ParseAngleDeg(s, false, &deg) || deg < 0.0) return false;
  *outDegrees = last == 'S' || last == 'W' ? -deg : deg;
  return true;
}

int ParseQuadrantToken(const std::string& raw) {
  const std::string u = ToUpperAscii(Trim(raw));
  if (u == "1" || u == "NE") return 1;
  if (u == "2" || u == "SE") return 2;
  if (u == "3" || u == "SW") return 3;
  if (u == "4" || u == "NW") return 4;
  return 0;
}

bool AzimuthFromQuadrantBearing(int quadrant, double bearingDeg, double* outAzimuthDeg) {
  if (!outAzimuthDeg || !std::isfinite(bearingDeg)) return false;
  if (bearingDeg < -1e-9 || bearingDeg > 90.0 + 1e-9) return false;
  const double b = std::clamp(bearingDeg, 0.0, 90.0);
  switch (quadrant) {
    case 1: *outAzimuthDeg = NormalizeAzimuthDeg(b); return true;
    case 2: *outAzimuthDeg = NormalizeAzimuthDeg(180.0 - b); return true;
    case 3: *outAzimuthDeg = NormalizeAzimuthDeg(180.0 + b); return true;
    case 4: *outAzimuthDeg = NormalizeAzimuthDeg(360.0 - b); return true;
    default: return false;
  }
}

bool ParseBearing(const std::string& raw, bool ddmmssDefault,
                  double* outAzimuthDeg, int* outQuadrant) {
  if (!outAzimuthDeg) return false;
  const std::string s = Trim(raw);
  if (s.size() < 2) return false;
  const std::string u = ToUpperAscii(s);

  // Form 1: Leading N/S and trailing E/W, e.g. "N45.3015E", "S 12d30'15\" W"
  if ((u.front() == 'N' || u.front() == 'S') && (u.back() == 'E' || u.back() == 'W')) {
    const bool north = (u.front() == 'N');
    const bool east = (u.back() == 'E');
    const int q = north ? (east ? 1 : 4) : (east ? 2 : 3);
    const std::string middle = Trim(s.substr(1, s.size() - 2));
    double b = 0.0;
    if (!ParseAngleDeg(middle, ddmmssDefault, &b)) return false;
    if (!AzimuthFromQuadrantBearing(q, b, outAzimuthDeg)) return false;
    if (outQuadrant) *outQuadrant = q;
    return true;
  }

  // Form 2: Leading quadrant token + bearing, e.g. "1 45.3015", "NE 45d30'"
  const std::size_t sp = s.find_first_of(" \t");
  if (sp != std::string::npos) {
    const int q = ParseQuadrantToken(s.substr(0, sp));
    if (q != 0) {
      double b = 0.0;
      if (!ParseAngleDeg(s.substr(sp + 1), ddmmssDefault, &b)) return false;
      if (!AzimuthFromQuadrantBearing(q, b, outAzimuthDeg)) return false;
      if (outQuadrant) *outQuadrant = q;
      return true;
    }
  }
  return false;
}

bool ParseBearingDistanceOneShot(const std::string& raw, bool ddmmssDefault,
                                 double* outAzimuthDeg, int* outQuadrant,
                                 double* outDistance) {
  if (!outAzimuthDeg || !outDistance) return false;
  const std::string s = Trim(raw);
  const std::size_t lastSp = s.find_last_of(" \t");
  if (lastSp == std::string::npos) return false;
  double dist = 0.0;
  if (!ParseDoubleStrict(s.substr(lastSp + 1), &dist) || dist <= 0.0) return false;
  const std::string bearingPart = Trim(s.substr(0, lastSp));
  int q = 0;
  if (!ParseBearing(bearingPart, ddmmssDefault, outAzimuthDeg, &q)) return false;
  if (outQuadrant) *outQuadrant = q;
  *outDistance = dist;
  return true;
}

bool AzimuthBetween(Point2 from, Point2 to, double* outAzimuthDeg) {
  if (!outAzimuthDeg) return false;
  const double dx = to.x - from.x;
  const double dy = to.y - from.y;
  if (std::hypot(dx, dy) < 1e-12) return false;
  *outAzimuthDeg = NormalizeAzimuthDeg(std::atan2(dx, dy) * kRadToDeg);
  return true;
}

Point2 PointFromAzimuthDistance(Point2 origin, double azimuthDegCwNorth, double distance) {
  const double rad = azimuthDegCwNorth * kDegToRad;
  return {origin.x + distance * std::sin(rad), origin.y + distance * std::cos(rad)};
}

bool PointFromTurnedAngle(Point2 occupied, Point2 backsight, double turnedAngleDeg,
                          bool turnRight, double distance, Point2* outTarget,
                          double* outForesightAzDeg) {
  if (!outTarget || !std::isfinite(turnedAngleDeg) || !std::isfinite(distance) || distance <= 0.0)
    return false;
  double bsAz = 0.0;
  if (!AzimuthBetween(occupied, backsight, &bsAz)) return false;
  const double fsAz = NormalizeAzimuthDeg(bsAz + (turnRight ? turnedAngleDeg : -turnedAngleDeg));
  *outTarget = PointFromAzimuthDistance(occupied, fsAz, distance);
  if (outForesightAzDeg) *outForesightAzDeg = fsAz;
  return true;
}

bool PointFromDeflection(Point2 prev, Point2 current, double deflectionDeg,
                         bool turnRight, double distance, Point2* outTarget,
                         double* outForesightAzDeg) {
  if (!outTarget || !std::isfinite(deflectionDeg) || !std::isfinite(distance) || distance <= 0.0)
    return false;
  double incomingAz = 0.0;
  if (!AzimuthBetween(prev, current, &incomingAz)) return false;
  const double fsAz = NormalizeAzimuthDeg(incomingAz + (turnRight ? deflectionDeg : -deflectionDeg));
  *outTarget = PointFromAzimuthDistance(current, fsAz, distance);
  if (outForesightAzDeg) *outForesightAzDeg = fsAz;
  return true;
}

bool IntersectBearingBearing(Point2 p1, double az1Deg, Point2 p2, double az2Deg,
                             Point2* outIntersection) {
  if (!outIntersection) return false;
  const double r1 = az1Deg * kDegToRad;
  const double r2 = az2Deg * kDegToRad;
  const double d1x = std::sin(r1), d1y = std::cos(r1);
  const double d2x = std::sin(r2), d2y = std::cos(r2);
  const double det = d1x * (-d2y) - d1y * (-d2x);
  if (std::fabs(det) < 1e-10) return false;
  const double rx = p2.x - p1.x;
  const double ry = p2.y - p1.y;
  const double t = (rx * (-d2y) - ry * (-d2x)) / det;
  *outIntersection = {p1.x + t * d1x, p1.y + t * d1y};
  return std::isfinite(outIntersection->x) && std::isfinite(outIntersection->y);
}

int IntersectDistanceDistance(Point2 p1, double r1, Point2 p2, double r2,
                              Point2* outSol1, Point2* outSol2) {
  if (r1 <= 0.0 || r2 <= 0.0 || !std::isfinite(r1) || !std::isfinite(r2)) return 0;
  const double dx = p2.x - p1.x;
  const double dy = p2.y - p1.y;
  const double d = std::hypot(dx, dy);
  if (d < 1e-12) return 0;
  if (d > r1 + r2 + 1e-9 || d < std::fabs(r1 - r2) - 1e-9) return 0;
  const double a = (r1 * r1 - r2 * r2 + d * d) / (2.0 * d);
  const double hSq = r1 * r1 - a * a;
  const double ux = dx / d;
  const double uy = dy / d;
  const double mx = p1.x + a * ux;
  const double my = p1.y + a * uy;
  if (hSq <= 1e-12) {
    if (outSol1) *outSol1 = {mx, my};
    return 1;
  }
  const double h = std::sqrt(hSq);
  if (outSol1) *outSol1 = {mx - h * uy, my + h * ux};
  if (outSol2) *outSol2 = {mx + h * uy, my - h * ux};
  return 2;
}

int IntersectBearingDistance(Point2 p1, double az1Deg, Point2 p2, double r2,
                             Point2* outSol1, Point2* outSol2) {
  if (r2 <= 0.0 || !std::isfinite(r2)) return 0;
  const double rad = az1Deg * kDegToRad;
  const double dx = std::sin(rad);
  const double dy = std::cos(rad);
  const double fx = p1.x - p2.x;
  const double fy = p1.y - p2.y;
  // |p1 + t*d - p2|^2 = r2^2  =>  t^2 + 2*(f.d)*t + (f.f - r2^2) = 0
  const double b = 2.0 * (fx * dx + fy * dy);
  const double c = fx * fx + fy * fy - r2 * r2;
  const double disc = b * b - 4.0 * c;
  if (disc < -1e-9) return 0;
  if (disc <= 1e-12) {
    const double t = -0.5 * b;
    if (outSol1) *outSol1 = {p1.x + t * dx, p1.y + t * dy};
    return 1;
  }
  const double sq = std::sqrt(disc);
  const double t1 = 0.5 * (-b - sq);
  const double t2 = 0.5 * (-b + sq);
  if (outSol1) *outSol1 = {p1.x + t1 * dx, p1.y + t1 * dy};
  if (outSol2) *outSol2 = {p1.x + t2 * dx, p1.y + t2 * dy};
  return 2;
}

bool ParsePointNumberList(const std::string& raw, std::vector<int>* outIds, int maxPoints) {
  if (!outIds) return false;
  outIds->clear();
  const std::string s = Trim(raw);
  if (s.empty()) return false;
  std::stringstream ss(s);
  std::string item;
  while (std::getline(ss, item, ',')) {
    const std::string part = Trim(item);
    if (part.empty()) return false;
    const std::size_t dash = part.find('-', 1);  // skip any leading sign
    if (dash != std::string::npos) {
      int a = 0, b = 0;
      if (!ParseIntStrict(part.substr(0, dash), &a) || !ParseIntStrict(part.substr(dash + 1), &b))
        return false;
      const int step = (b >= a) ? 1 : -1;
      const int count = std::abs(b - a) + 1;
      if (static_cast<int>(outIds->size()) + count > maxPoints) return false;
      for (int id = a; ; id += step) {
        outIds->push_back(id);
        if (id == b) break;
      }
    } else {
      int id = 0;
      if (!ParseIntStrict(part, &id)) return false;
      if (static_cast<int>(outIds->size()) + 1 > maxPoints) return false;
      outIds->push_back(id);
    }
  }
  return !outIds->empty();
}

bool ParseStation(const std::string& raw, double* outStation) {
  if (!outStation) return false;
  const std::string s = Trim(raw);
  if (s.empty()) return false;
  const std::size_t plus = s.find('+', 1);
  if (plus != std::string::npos) {
    double hundreds = 0.0;
    double rem = 0.0;
    const std::string left = s.substr(0, plus);
    const std::string right = s.substr(plus + 1);
    const bool neg = !left.empty() && left[0] == '-';
    if (!ParseDoubleStrict(left, &hundreds) || !ParseDoubleStrict(right, &rem) || rem < 0.0)
      return false;
    *outStation = neg ? (hundreds * 100.0 - rem) : (hundreds * 100.0 + rem);
    return std::isfinite(*outStation);
  }
  return ParseDoubleStrict(s, outStation);
}

bool ParseGradeOrSlope(const std::string& raw, double* outSlopeRatio) {
  if (!outSlopeRatio) return false;
  const std::string s = Trim(raw);
  if (s.empty()) return false;
  const std::size_t colon = s.find(':');
  if (colon != std::string::npos) {
    double h = 0.0, v = 0.0;
    if (!ParseDoubleStrict(s.substr(0, colon), &h) || !ParseDoubleStrict(s.substr(colon + 1), &v))
      return false;
    if (std::fabs(h) < 1e-12 || v <= 0.0) return false;
    *outSlopeRatio = (h < 0.0 ? -1.0 : 1.0) * (v / std::fabs(h));
    return std::isfinite(*outSlopeRatio);
  }
  if (s.back() == '%') {
    double pct = 0.0;
    if (!ParseDoubleStrict(s.substr(0, s.size() - 1), &pct)) return false;
    *outSlopeRatio = pct / 100.0;
    return std::isfinite(*outSlopeRatio);
  }
  // Bare number is interpreted as percent grade (e.g. "2.5" -> 2.5% = 0.025)
  double pct = 0.0;
  if (!ParseDoubleStrict(s, &pct)) return false;
  *outSlopeRatio = pct / 100.0;
  return std::isfinite(*outSlopeRatio);
}

std::string FormatAngleDms(double degrees) {
  if (!std::isfinite(degrees)) return "0°00′00″";
  const bool neg = degrees < 0.0;
  const double absDeg = std::fabs(degrees);
  long long totalSec = static_cast<long long>(std::llround(absDeg * 3600.0));
  const long long d = totalSec / 3600;
  totalSec %= 3600;
  const long long m = totalSec / 60;
  const long long s = totalSec % 60;
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%s%lld°%02lld′%02lld″", neg ? "-" : "", d, m, s);
  return std::string(buf);
}

std::string FormatBearingDms(double azimuthDeg) {
  const double az = NormalizeAzimuthDeg(azimuthDeg);
  char ns = 'N';
  char ew = 'E';
  double b = az;
  if (az <= 90.0) {
    ns = 'N'; ew = 'E'; b = az;
  } else if (az <= 180.0) {
    ns = 'S'; ew = 'E'; b = 180.0 - az;
  } else if (az <= 270.0) {
    ns = 'S'; ew = 'W'; b = az - 180.0;
  } else {
    ns = 'N'; ew = 'W'; b = 360.0 - az;
  }
  return std::string(1, ns) + " " + FormatAngleDms(b) + " " + std::string(1, ew);
}

std::string FormatStation(double station) {
  if (!std::isfinite(station)) return "0+00.00";
  const bool neg = station < 0.0;
  const double a = std::fabs(station);
  const long long hundreds = static_cast<long long>(std::floor(a / 100.0 + 1e-9));
  const double rem = a - static_cast<double>(hundreds) * 100.0;
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%s%lld+%05.2f", neg ? "-" : "", hundreds, rem);
  return std::string(buf);
}

}  // namespace survey::transparent

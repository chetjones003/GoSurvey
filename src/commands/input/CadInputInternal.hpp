#include "CadCommandsInternal.hpp"
#include <cmath>
#include <string>
#include <vector>

// Bearings stay double (ADR-054): a float bearing near 300 degrees is only good to ~3e-5 degrees,
// which moves the end of a 1,000 ft course by ~0.0005 ft.
static double NormalizeBearingDegreesCwNorth(double deg) {
  deg = std::fmod(deg, 360.0);
  if (deg < 0.0)
    deg += 360.0;
  return deg;
}

static bool ParseBearingCwNorthStringWithOptionalDelta(const std::string& raw, double* bearingCombinedDegOut,
                                                       std::vector<std::string>& log) {
  std::string work = StringUtil::trimCopy(raw);
  if (work.empty())
    return false;
  double bear = 0.0;
  double delta = 0.0;
  bool hasDelta = false;
  std::string bearOnly = work;

  const size_t sp = work.rfind(' ');
  if (sp != std::string::npos && sp + 1 < work.size()) {
    std::string tail = StringUtil::trimCopy(work.substr(sp + 1));
    std::string head = StringUtil::trimCopy(work.substr(0, sp));
    if (!tail.empty() && (tail[0] == '+' || tail[0] == '-')) {
      if (!ParseAngleDegreesInternal(tail, &delta)) {
        log.push_back("Invalid adjustment — use +90 / -45 (decimal or DMS).");
        return false;
      }
      hasDelta = true;
      bearOnly = head;
    }
  }

  // 45-30-15 is degrees, minutes and seconds; 45-30 stays a bearing less an adjustment.
  if (!hasDelta && std::count(work.begin() + 1, work.end(), '-') == 2 && work.find('+') == std::string::npos &&
      ParseAngleDegreesInternal(work, &bear)) {
    *bearingCombinedDegOut = NormalizeBearingDegreesCwNorth(bear);
    return true;
  }
  if (!hasDelta) {
    for (size_t k = 1; k < work.size(); ++k) {
      if (work[k] != '+' && work[k] != '-')
        continue;
      std::string head = StringUtil::trimCopy(work.substr(0, k));
      std::string tail = StringUtil::trimCopy(work.substr(k));
      if (head.empty() || tail.empty())
        continue;
      if (!ParseAngleDegreesInternal(head, &bear))
        continue;
      if (!ParseAngleDegreesInternal(tail, &delta))
        continue;
      *bearingCombinedDegOut = NormalizeBearingDegreesCwNorth(bear + delta);
      return true;
    }
  }

  if (!ParseAngleDegreesInternal(bearOnly, &bear)) {
    log.push_back("Could not parse bearing — decimal degrees or DMS (° clockwise from north).");
    return false;
  }
  *bearingCombinedDegOut = NormalizeBearingDegreesCwNorth(bear + (hasDelta ? delta : 0.0));
  return true;
}

static inline void CommitSegmentAnglePickLock(AppCommandState& st, std::vector<std::string>& log) {
  auto* ang = stepengine::ActiveSegmentAngleState(st);
  if (!ang)
    return;
  const double br = NormalizeBearingDegreesCwNorth(ang->pickDraftBearingDeg);
  const double theta = MathAngleRadFromBearingCwNorthDegD(br);
  ang->lockUx = std::cos(theta);
  ang->lockUy = std::sin(theta);
  ang->lockActive = true;
  ang->pickPhase = stepengine::SegmentAnglePickPhase::Idle;
  char buf[144];
  std::snprintf(buf, sizeof(buf),
                "Bearing locked %.6g° clockwise from north — distance (+/-) or click on ray (A clears).",
                static_cast<double>(br));
  log.push_back(buf);
}

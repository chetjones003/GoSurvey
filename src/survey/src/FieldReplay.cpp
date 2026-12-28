#include "GoSurvey/Survey/FieldReplay.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <unordered_map>
#include <unordered_set>

namespace GoSurvey::Survey {

namespace {

bool IsDigitChar(char c) {
  return c >= '0' && c <= '9';
}

std::string_view TrimView(std::string_view s) {
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
  while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
  return s;
}

bool IsLeapYear(int y) {
  return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
}

int DaysInMonth(int y, int m) {
  static constexpr int kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (m < 1 || m > 12) return 0;
  if (m == 2 && IsLeapYear(y)) return 29;
  return kDays[m - 1];
}

// Howard Hinnant's civil-to-days / days-to-civil algorithms (days since 1970-01-01, exact for Gregorian dates).
std::int64_t DaysFromCivil(int y, int m, int d) {
  const std::int64_t yr = static_cast<std::int64_t>(y) - (m <= 2 ? 1 : 0);
  const std::int64_t era = (yr >= 0 ? yr : yr - 399) / 400;
  const std::int64_t yoe = yr - era * 400;
  const std::int64_t mp = m + (m > 2 ? -3 : 9);
  const std::int64_t doy = (153 * mp + 2) / 5 + d - 1;
  const std::int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}

void CivilFromDays(std::int64_t z, int* yOut, int* mOut, int* dOut) {
  z += 719468;
  const std::int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const std::int64_t doe = z - era * 146097;
  const std::int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  std::int64_t y = yoe + era * 400;
  const std::int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const std::int64_t mp = (5 * doy + 2) / 153;
  const int d = static_cast<int>(doy - (153 * mp + 2) / 5 + 1);
  const int m = static_cast<int>(mp + (mp < 10 ? 3 : -9));
  y += (m <= 2 ? 1 : 0);
  *yOut = static_cast<int>(y);
  *mOut = m;
  *dOut = d;
}

bool ParseUintSpan(std::string_view s, std::size_t& pos, std::size_t minDigits, std::size_t maxDigits, int* out) {
  std::size_t start = pos;
  int val = 0;
  while (pos < s.size() && (pos - start) < maxDigits && IsDigitChar(s[pos])) {
    val = val * 10 + (s[pos] - '0');
    ++pos;
  }
  const std::size_t count = pos - start;
  if (count < minDigits) {
    pos = start;
    return false;
  }
  *out = val;
  return true;
}

bool ValidYmd(int y, int m, int d) {
  return y >= 1970 && y <= 2200 && m >= 1 && m <= 12 && d >= 1 && d <= DaysInMonth(y, m);
}

bool ValidHms(int hh, int mm, int ss) {
  return hh >= 0 && hh <= 23 && mm >= 0 && mm <= 59 && ss >= 0 && ss <= 59;
}

bool TryParseDateAt(std::string_view s, std::size_t start, int* yOut, int* mOut, int* dOut, std::size_t* endOut) {
  std::size_t pos = start;
  int a = 0, b = 0, c = 0;
  if (!ParseUintSpan(s, pos, 1, 4, &a)) return false;
  const std::size_t lenA = pos - start;
  if (pos >= s.size()) return false;
  const char sep1 = s[pos];
  if (sep1 != '-' && sep1 != '/' && sep1 != ':') return false;
  ++pos;
  if (!ParseUintSpan(s, pos, 1, 2, &b)) return false;
  if (pos >= s.size() || s[pos] != sep1) return false;
  ++pos;
  const std::size_t cStart = pos;
  if (!ParseUintSpan(s, pos, 1, 4, &c)) return false;
  const std::size_t lenC = pos - cStart;
  if (pos < s.size() && IsDigitChar(s[pos])) return false;

  int y = 0, m = 0, d = 0;
  if (lenA == 4) {
    if (lenC > 2) return false;
    y = a;
    m = b;
    d = c;
  } else if (lenC == 4 && sep1 != ':') {
    y = c;
    if (a <= 12 && b <= 31) {
      m = a;
      d = b;
    } else if (b <= 12 && a <= 31) {
      d = a;
      m = b;
    } else {
      return false;
    }
  } else if (lenC == 2 && sep1 != ':') {
    y = (c >= 70) ? (1900 + c) : (2000 + c);
    if (a <= 12 && b <= 31) {
      m = a;
      d = b;
    } else {
      return false;
    }
  } else {
    return false;
  }

  if (!ValidYmd(y, m, d)) return false;
  *yOut = y;
  *mOut = m;
  *dOut = d;
  if (endOut) *endOut = pos;
  return true;
}

bool TryParseTimeAt(std::string_view s, std::size_t start, int* hOut, int* mOut, int* sOut,
                    std::int64_t* tzOffsetSecOut, std::size_t* endOut) {
  std::size_t pos = start;
  int hh = 0, mm = 0, ss = 0;
  if (!ParseUintSpan(s, pos, 1, 2, &hh)) return false;
  if (pos >= s.size() || s[pos] != ':') return false;
  ++pos;
  if (!ParseUintSpan(s, pos, 2, 2, &mm)) return false;
  bool hasSec = false;
  if (pos < s.size() && s[pos] == ':') {
    ++pos;
    if (!ParseUintSpan(s, pos, 2, 2, &ss)) return false;
    hasSec = true;
  }
  // Optional fractional seconds (.123)
  if (hasSec && pos < s.size() && s[pos] == '.') {
    ++pos;
    while (pos < s.size() && IsDigitChar(s[pos])) ++pos;
  }
  if (pos < s.size() && (s[pos] == ':' || IsDigitChar(s[pos]))) return false;

  // Optional AM / PM suffix (with optional single space)
  std::size_t apPos = pos;
  while (apPos < s.size() && s[apPos] == ' ') ++apPos;
  bool hasAmPm = false;
  if (apPos + 2 <= s.size()) {
    const char c0 = static_cast<char>(std::toupper(static_cast<unsigned char>(s[apPos])));
    const char c1 = static_cast<char>(std::toupper(static_cast<unsigned char>(s[apPos + 1])));
    const bool boundary = (apPos + 2 == s.size()) || !std::isalpha(static_cast<unsigned char>(s[apPos + 2]));
    if (boundary && ((c0 == 'A' && c1 == 'M') || (c0 == 'P' && c1 == 'M'))) {
      if (hh < 1 || hh > 12) return false;
      if (c0 == 'A') {
        if (hh == 12) hh = 0;
      } else {
        if (hh != 12) hh += 12;
      }
      pos = apPos + 2;
      hasAmPm = true;
    }
  }

  // Optional ISO-8601 explicit timezone offset: Z / z / ±HH:MM / ±HHMM / ±HH.
  std::int64_t tzOffsetSec = 0;
  if (!hasAmPm && pos < s.size()) {
    if (s[pos] == 'Z' || s[pos] == 'z') {
      ++pos;
    } else if (s[pos] == '+' || s[pos] == '-') {
      const int sign = (s[pos] == '+') ? 1 : -1;
      std::size_t tzPos = pos + 1;
      int tzH = 0, tzM = 0;
      if (ParseUintSpan(s, tzPos, 2, 2, &tzH)) {
        if (tzPos < s.size() && s[tzPos] == ':') {
          ++tzPos;
          if (!ParseUintSpan(s, tzPos, 2, 2, &tzM)) return false;
        } else if (tzPos + 2 <= s.size() && IsDigitChar(s[tzPos]) && IsDigitChar(s[tzPos + 1])) {
          if (!ParseUintSpan(s, tzPos, 2, 2, &tzM)) return false;
        }
        if (tzH > 14 || tzM > 59) return false;
        tzOffsetSec = static_cast<std::int64_t>(sign) * (static_cast<std::int64_t>(tzH) * 3600LL +
                                                         static_cast<std::int64_t>(tzM) * 60LL);
        pos = tzPos;
      }
    }
  }

  if (!ValidHms(hh, mm, ss)) return false;
  *hOut = hh;
  *mOut = mm;
  *sOut = ss;
  if (tzOffsetSecOut) *tzOffsetSecOut = tzOffsetSec;
  if (endOut) *endOut = pos;
  return true;
}

std::string FormatYmd(int y, int m, int d) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", y, m, d);
  return buf;
}

std::string FormatHms(int hh, int mm, int ss) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d", hh, mm, ss);
  return buf;
}

std::string FormatIso(int y, int m, int d, int hh, int mm, int ss) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d", y, m, d, hh, mm, ss);
  return buf;
}

std::int64_t ComputeEpochSec(int y, int m, int d, int hh, int mm, int ss) {
  return DaysFromCivil(y, m, d) * 86400LL + static_cast<std::int64_t>(hh) * 3600LL +
         static_cast<std::int64_t>(mm) * 60LL + static_cast<std::int64_t>(ss);
}

std::string FormatIsoFromEpoch(std::int64_t epochSec) {
  std::int64_t days = epochSec / 86400LL;
  std::int64_t rem = epochSec % 86400LL;
  if (rem < 0) {
    rem += 86400LL;
    --days;
  }
  int y = 0, m = 0, d = 0;
  CivilFromDays(days, &y, &m, &d);
  const int hh = static_cast<int>(rem / 3600LL);
  const int mm = static_cast<int>((rem % 3600LL) / 60LL);
  const int ss = static_cast<int>(rem % 60LL);
  return FormatIso(y, m, d, hh, mm, ss);
}

std::string FormatSetupDisplayLabel(int setupNumber, const std::string& occupiedName) {
  if (setupNumber <= 0) return "GNSS / Unassigned";
  if (!occupiedName.empty()) {
    return "Setup " + std::to_string(setupNumber) + " (Stn " + occupiedName + ")";
  }
  return "Setup " + std::to_string(setupNumber);
}

}  // namespace

bool ExtractFieldDateYmd(std::string_view text, std::string* outYmd) {
  std::string_view s = TrimView(text);
  if (s.size() >= 2 &&
      (s[0] == 'D' || s[0] == 'd') && (s[1] == 'T' || s[1] == 't')) {
    s.remove_prefix(2);
    s = TrimView(s);
    if (!s.empty() && (s.front() == ':' || s.front() == '=')) s.remove_prefix(1);
    s = TrimView(s);
  }
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (!IsDigitChar(s[i])) continue;
    if (i > 0 && IsDigitChar(s[i - 1])) continue;
    int y = 0, m = 0, d = 0;
    std::size_t end = 0;
    if (TryParseDateAt(s, i, &y, &m, &d, &end)) {
      if (outYmd) *outYmd = FormatYmd(y, m, d);
      return true;
    }
  }
  return false;
}

bool ExtractFieldTimeHms(std::string_view text, std::string* outHms) {
  std::string_view s = TrimView(text);
  if (s.size() >= 2 &&
      (s[0] == 'T' || s[0] == 't') && (s[1] == 'M' || s[1] == 'm')) {
    s.remove_prefix(2);
    s = TrimView(s);
    if (!s.empty() && (s.front() == ':' || s.front() == '=')) s.remove_prefix(1);
    s = TrimView(s);
  }
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (!IsDigitChar(s[i])) continue;
    if (i > 0 && (IsDigitChar(s[i - 1]) || s[i - 1] == ':')) continue;
    int dy = 0, dm = 0, dd = 0;
    std::size_t dEnd = 0;
    if (TryParseDateAt(s, i, &dy, &dm, &dd, &dEnd)) {
      i = dEnd;
      continue;
    }
    int hh = 0, mm = 0, ss = 0;
    std::int64_t tzOff = 0;
    std::size_t tEnd = 0;
    if (TryParseTimeAt(s, i, &hh, &mm, &ss, &tzOff, &tEnd)) {
      if (outHms) *outHms = FormatHms(hh, mm, ss);
      return true;
    }
  }
  return false;
}

bool ParseFieldTimestampIso(std::string_view text, std::string_view fallbackDateYmd,
                            std::string* outIso, std::int64_t* outEpochSec) {
  const std::string_view s = TrimView(text);
  if (s.empty()) return false;

  int y = 0, m = 0, d = 0;
  bool hasDate = false;
  std::size_t searchTimeFrom = 0;

  for (std::size_t i = 0; i < s.size(); ++i) {
    if (!IsDigitChar(s[i])) continue;
    if (i > 0 && IsDigitChar(s[i - 1])) continue;
    std::size_t dEnd = 0;
    if (TryParseDateAt(s, i, &y, &m, &d, &dEnd)) {
      hasDate = true;
      searchTimeFrom = dEnd;
      break;
    }
  }

  if (!hasDate && !fallbackDateYmd.empty()) {
    std::size_t dEnd = 0;
    const std::string_view fb = TrimView(fallbackDateYmd);
    if (TryParseDateAt(fb, 0, &y, &m, &d, &dEnd)) {
      hasDate = true;
      searchTimeFrom = 0;
    }
  }

  if (!hasDate) return false;

  int hh = 0, mm = 0, ss = 0;
  std::int64_t tzOffsetSec = 0;
  bool hasTime = false;
  for (std::size_t i = searchTimeFrom; i < s.size(); ++i) {
    if (!IsDigitChar(s[i])) continue;
    if (i > searchTimeFrom && (IsDigitChar(s[i - 1]) || s[i - 1] == ':')) continue;
    std::size_t tEnd = 0;
    if (TryParseTimeAt(s, i, &hh, &mm, &ss, &tzOffsetSec, &tEnd)) {
      hasTime = true;
      break;
    }
  }

  if (!hasTime) return false;

  // Normalize explicit ISO-8601 timezone offsets (e.g. +02:00 / -05:00) to UTC consistently.
  const std::int64_t epochSec = ComputeEpochSec(y, m, d, hh, mm, ss) - tzOffsetSec;
  if (outIso) *outIso = (tzOffsetSec == 0) ? FormatIso(y, m, d, hh, mm, ss) : FormatIsoFromEpoch(epochSec);
  if (outEpochSec) *outEpochSec = epochSec;
  return true;
}

bool ParseIsoTimestampSeconds(std::string_view iso, std::int64_t* outEpochSec) {
  std::string normalized;
  return ParseFieldTimestampIso(iso, {}, &normalized, outEpochSec);
}

std::string FormatReplayDuration(std::int64_t seconds) {
  if (seconds < 0) seconds = 0;
  if (seconds < 60) {
    return std::to_string(seconds) + "s";
  }
  const std::int64_t mins = seconds / 60;
  const std::int64_t remSec = seconds % 60;
  if (mins < 60) {
    if (remSec == 0 || mins >= 10) return std::to_string(mins) + "m";
    return std::to_string(mins) + "m " + std::to_string(remSec) + "s";
  }
  const std::int64_t hours = mins / 60;
  const std::int64_t remMin = mins % 60;
  if (remMin == 0) return std::to_string(hours) + "h";
  return std::to_string(hours) + "h " + std::to_string(remMin) + "m";
}

std::string FormatReplayClock(std::string_view iso) {
  const std::string_view s = TrimView(iso);
  if (s.size() >= 19 && (s[10] == ' ' || s[10] == 'T' || s[10] == 't')) {
    return std::string(s.substr(11, 8));
  }
  std::string hms;
  if (ExtractFieldTimeHms(s, &hms)) return hms;
  return {};
}

FieldReplayTimeline BuildFieldReplayTimeline(
    const std::vector<SurveyPoint>& points,
    const rawobs::RawObservationBook* rawBook,
    const FieldReplayOptions& opts) {
  FieldReplayTimeline tl;
  tl.totalDrawingPoints = static_cast<int>(points.size());
  if (points.empty()) return tl;

  std::unordered_map<int, int> pointIndexById;
  pointIndexById.reserve(points.size());
  for (std::size_t i = 0; i < points.size(); ++i) {
    pointIndexById.try_emplace(points[i].id, static_cast<int>(i));
  }

  std::unordered_map<int, std::string> setupOccupiedByNum;
  struct RawFallbackInfo {
    std::string timestampIso;
    int setupNumber = 0;
  };
  std::unordered_map<int, RawFallbackInfo> controlFallbackByPointId;
  if (rawBook) {
    for (const rawobs::RawSetup& st : rawBook->setups) {
      setupOccupiedByNum[st.setupNumber] = st.occupiedName;
      if (st.occupiedPointId > 0 && !st.timestampIso.empty()) {
        auto& fb = controlFallbackByPointId[st.occupiedPointId];
        if (fb.timestampIso.empty()) fb.timestampIso = st.timestampIso;
        if (fb.setupNumber == 0) fb.setupNumber = st.setupNumber;
      }
    }
    for (const rawobs::RawKnownPoint& kp : rawBook->knownPoints) {
      if (kp.pointId <= 0) continue;
      auto& fb = controlFallbackByPointId[kp.pointId];
      if (fb.timestampIso.empty() && !kp.timestampIso.empty()) fb.timestampIso = kp.timestampIso;
    }
  }

  struct CandidateEvent {
    FieldReplayShot shot;
    int insertionIndex = 0;
    double sortEpoch = 0.0;
    bool hasSortEpoch = false;
  };

  std::map<int, FieldReplaySetupInfo> setupMap;
  std::vector<CandidateEvent> events;
  events.reserve(points.size() + (rawBook ? rawBook->shots.size() : 0));
  std::unordered_set<int> emittedPointIdsFromRaw;

  auto pushEvent = [&](int pointIdx, const SurveyPoint& pt, double e, double n, double z,
                       const std::string& rawCode, const std::string& tsRaw, int order, int setupNum) {
    const std::string occupied =
        (setupNum > 0 && setupOccupiedByNum.count(setupNum)) ? setupOccupiedByNum[setupNum] : std::string();
    auto& sInfo = setupMap[setupNum];
    if (sInfo.shotCount == 0) {
      sInfo.setupNumber = setupNum;
      sInfo.occupiedName = occupied;
      sInfo.label = FormatSetupDisplayLabel(setupNum, occupied);
    }
    ++sInfo.shotCount;

    if (opts.setupFilter >= 0 && setupNum != opts.setupFilter) return;

    CandidateEvent ev;
    ev.insertionIndex = static_cast<int>(events.size());
    FieldReplayShot& sh = ev.shot;
    sh.pointIndex = pointIdx;
    sh.pointId = pt.id;
    sh.easting = e;
    sh.northing = n;
    sh.elevation = z;
    sh.rawCode = !rawCode.empty() ? rawCode : (!pt.rawDescription.empty() ? pt.rawDescription : pt.description);
    sh.description = pt.description;
    sh.shotOrder = order;
    sh.setupNumber = setupNum;
    sh.setupLabel = sInfo.label;

    if (!tsRaw.empty()) {
      std::string normalized;
      std::int64_t epoch = 0;
      if (ParseFieldTimestampIso(tsRaw, {}, &normalized, &epoch)) {
        sh.timestampIso = std::move(normalized);
        sh.epochSeconds = epoch;
        sh.hasTimestamp = true;
        ev.sortEpoch = static_cast<double>(epoch);
        ev.hasSortEpoch = true;
      }
    }
    events.push_back(std::move(ev));
  };

  // 1. Emit every raw observation shot when rawBook is present so multi-setup re-observations
  // of the same point ID are all preserved in playback and setup filters.
  if (rawBook && !rawBook->shots.empty()) {
    for (const rawobs::RawShot& rsh : rawBook->shots) {
      if (!rsh.computed || rsh.pointId <= 0) continue;
      const auto pIt = pointIndexById.find(rsh.pointId);
      if (pIt == pointIndexById.end()) continue;
      const SurveyPoint& pt = points[static_cast<std::size_t>(pIt->second)];
      int setupNum = 0;
      if (rsh.setupIndex >= 0 && static_cast<std::size_t>(rsh.setupIndex) < rawBook->setups.size()) {
        setupNum = rawBook->setups[static_cast<std::size_t>(rsh.setupIndex)].setupNumber;
      }
      // Prefer drawing coordinates when there's only one observation of this point, or raw reduced coords otherwise.
      const double e = std::isfinite(rsh.computedEasting) ? rsh.computedEasting : pt.easting;
      const double n = std::isfinite(rsh.computedNorthing) ? rsh.computedNorthing : pt.northing;
      const double z = std::isfinite(rsh.computedElevation) ? rsh.computedElevation : pt.elevation;
      const std::string ts = !rsh.timestampIso.empty() ? rsh.timestampIso : pt.capturedAtIso;
      const int order = (rsh.shotOrder > 0) ? rsh.shotOrder : pt.shotOrder;
      emittedPointIdsFromRaw.insert(pt.id);
      pushEvent(pIt->second, pt, e, n, z, rsh.rawCode, ts, order, setupNum);
    }
  }

  // 2. Emit every SurveyPoint not already emitted from rawBook->shots (control points, CSV, JobXML, manual points).
  for (std::size_t i = 0; i < points.size(); ++i) {
    const SurveyPoint& pt = points[i];
    if (emittedPointIdsFromRaw.find(pt.id) != emittedPointIdsFromRaw.end()) continue;
    std::string ts = pt.capturedAtIso;
    int setupNum = pt.setupNumber;
    if (const auto fbIt = controlFallbackByPointId.find(pt.id); fbIt != controlFallbackByPointId.end()) {
      if (ts.empty()) ts = fbIt->second.timestampIso;
      if (setupNum <= 0) setupNum = fbIt->second.setupNumber;
    }
    pushEvent(static_cast<int>(i), pt, pt.easting, pt.northing, pt.elevation, pt.rawDescription,
              ts, pt.shotOrder, setupNum);
  }

  // 3. Position partial untimestamped observations that carry a known shotOrder cleanly between their
  // bracketing timestamped neighbors by shotOrder (so an RW5 sequence 1[08:00], 2[none], 3[08:05]
  // replays as 1, 2, 3 instead of jumping 1, 3, 2!).
  {
    std::vector<std::size_t> orderedIdx;
    orderedIdx.reserve(events.size());
    for (std::size_t i = 0; i < events.size(); ++i) {
      if (events[i].shot.shotOrder > 0) orderedIdx.push_back(i);
    }
    std::stable_sort(orderedIdx.begin(), orderedIdx.end(), [&](std::size_t a, std::size_t b) {
      if (events[a].shot.shotOrder != events[b].shot.shotOrder) {
        return events[a].shot.shotOrder < events[b].shot.shotOrder;
      }
      return events[a].insertionIndex < events[b].insertionIndex;
    });
    for (std::size_t k = 0; k < orderedIdx.size(); ++k) {
      CandidateEvent& cur = events[orderedIdx[k]];
      if (cur.hasSortEpoch) continue;
      // Find nearest preceding and following timestamped observations in capture order.
      int prevPos = -1;
      for (int p = static_cast<int>(k) - 1; p >= 0; --p) {
        if (events[orderedIdx[static_cast<std::size_t>(p)]].shot.hasTimestamp) {
          prevPos = p;
          break;
        }
      }
      int nextPos = -1;
      for (std::size_t q = k + 1; q < orderedIdx.size(); ++q) {
        if (events[orderedIdx[q]].shot.hasTimestamp) {
          nextPos = static_cast<int>(q);
          break;
        }
      }
      if (prevPos >= 0 && nextPos >= 0) {
        const auto& a = events[orderedIdx[static_cast<std::size_t>(prevPos)]].shot;
        const auto& b = events[orderedIdx[static_cast<std::size_t>(nextPos)]].shot;
        const double denom = static_cast<double>(nextPos - prevPos);
        const double t = static_cast<double>(static_cast<int>(k) - prevPos) / std::max(1.0, denom);
        cur.sortEpoch = static_cast<double>(a.epochSeconds) +
                        t * static_cast<double>(b.epochSeconds - a.epochSeconds);
        cur.hasSortEpoch = true;
      } else if (prevPos >= 0) {
        const auto& a = events[orderedIdx[static_cast<std::size_t>(prevPos)]].shot;
        cur.sortEpoch = static_cast<double>(a.epochSeconds) +
                        0.001 * static_cast<double>(static_cast<int>(k) - prevPos);
        cur.hasSortEpoch = true;
      } else if (nextPos >= 0) {
        const auto& b = events[orderedIdx[static_cast<std::size_t>(nextPos)]].shot;
        cur.sortEpoch = static_cast<double>(b.epochSeconds) -
                        0.001 * static_cast<double>(nextPos - static_cast<int>(k));
        cur.hasSortEpoch = true;
      }
    }
  }

  // 4. Sort chronologically using sortEpoch (real or capture-order interpolated), tie-breaking by shotOrder then insertion.
  std::stable_sort(events.begin(), events.end(), [](const CandidateEvent& a, const CandidateEvent& b) {
    if (a.hasSortEpoch != b.hasSortEpoch) return a.hasSortEpoch;
    if (a.hasSortEpoch && b.hasSortEpoch && a.sortEpoch != b.sortEpoch) {
      return a.sortEpoch < b.sortEpoch;
    }
    const int ordA = (a.shot.shotOrder > 0) ? a.shot.shotOrder : std::numeric_limits<int>::max();
    const int ordB = (b.shot.shotOrder > 0) ? b.shot.shotOrder : std::numeric_limits<int>::max();
    if (ordA != ordB) return ordA < ordB;
    return a.insertionIndex < b.insertionIndex;
  });

  // 5. Count real timestamps and compute real epoch bounds.
  std::int64_t minEpoch = std::numeric_limits<std::int64_t>::max();
  std::int64_t maxEpoch = std::numeric_limits<std::int64_t>::min();
  int placedCount = 0;
  int unplacedCount = 0;
  for (const CandidateEvent& ev : events) {
    if (ev.shot.hasTimestamp) {
      ++tl.timestampedCount;
      minEpoch = std::min(minEpoch, ev.shot.epochSeconds);
      maxEpoch = std::max(maxEpoch, ev.shot.epochSeconds);
    } else {
      ++tl.untimestampedCount;
    }
    if (ev.hasSortEpoch) ++placedCount;
    else ++unplacedCount;
  }
  tl.hasRealTimestamps = (tl.timestampedCount > 0);
  if (tl.hasRealTimestamps) {
    tl.startEpochSeconds = minEpoch;
    tl.endEpochSeconds = maxEpoch;
    tl.totalSpanSeconds = std::max<std::int64_t>(0, maxEpoch - minEpoch);
    for (const CandidateEvent& ev : events) {
      if (ev.shot.hasTimestamp) {
        if (tl.startTimestampIso.empty()) tl.startTimestampIso = ev.shot.timestampIso;
        tl.endTimestampIso = ev.shot.timestampIso;
      }
    }
  }

  // 6. Compute strictly monotonic timelineFraction in [0, 1] so coincident timestamps and zero-span
  // mixed timelines never reverse or become unreachable when scrubbing.
  const std::size_t n = events.size();
  const double placedMaxFrac = (placedCount > 0 && unplacedCount > 0) ? 0.90 : 1.0;
  int placedSeen = 0;
  int unplacedSeen = 0;
  std::vector<double> rawFrac(n, 0.0);
  for (std::size_t i = 0; i < n; ++i) {
    const CandidateEvent& ev = events[i];
    if (n == 1) {
      rawFrac[i] = 0.0;
    } else if (tl.hasRealTimestamps && ev.hasSortEpoch) {
      if (tl.totalSpanSeconds > 0) {
        const double u = (ev.sortEpoch - static_cast<double>(tl.startEpochSeconds)) /
                         static_cast<double>(tl.totalSpanSeconds);
        rawFrac[i] = std::clamp(u, 0.0, 1.0) * placedMaxFrac;
      } else {
        const double u = (placedCount <= 1)
                             ? 0.0
                             : static_cast<double>(placedSeen) / static_cast<double>(placedCount - 1);
        rawFrac[i] = u * placedMaxFrac;
      }
      ++placedSeen;
    } else if (tl.hasRealTimestamps && !ev.hasSortEpoch && unplacedCount > 0) {
      const double base = 0.93;
      const double span = 0.07;
      const double u = (unplacedCount <= 1)
                           ? 1.0
                           : static_cast<double>(unplacedSeen) / static_cast<double>(unplacedCount - 1);
      rawFrac[i] = base + u * span;
      ++unplacedSeen;
    } else {
      rawFrac[i] = static_cast<double>(i) / static_cast<double>(n - 1);
    }
  }
  // Blend a tiny monotonic index weight (0.2%) so shots sharing identical timestamps remain
  // strictly ordered and individually reachable by scrubbing, with endpoints pinned to [0, 1].
  for (std::size_t i = 0; i < n; ++i) {
    if (n <= 1) {
      events[i].shot.timelineFraction = 0.0;
    } else if (i == 0) {
      events[i].shot.timelineFraction = 0.0;
    } else if (i + 1 == n) {
      events[i].shot.timelineFraction = 1.0;
    } else {
      const double idxFrac = static_cast<double>(i) / static_cast<double>(n - 1);
      const double blended = 0.998 * rawFrac[i] + 0.002 * idxFrac;
      events[i].shot.timelineFraction = std::clamp(blended, 0.0, 1.0);
    }
  }

  // 7. Extract final shots vector and compute gaps, setup changes, segment breaks, and out-of-sequence flags.
  std::vector<FieldReplayShot> finalShots;
  finalShots.reserve(n);
  const std::int64_t gapThresh = std::max<std::int64_t>(1, opts.gapThresholdSeconds);
  for (std::size_t i = 0; i < n; ++i) {
    FieldReplayShot sh = std::move(events[i].shot);
    const bool curPlaced = events[i].hasSortEpoch;
    if (i == 0) {
      sh.startsNewSegment = true;
    } else {
      const FieldReplayShot& prev = finalShots[i - 1];
      const bool prevPlaced = events[i - 1].hasSortEpoch;
      if (sh.hasTimestamp && prev.hasTimestamp) {
        sh.deltaPrevSeconds = std::max<std::int64_t>(0, sh.epochSeconds - prev.epochSeconds);
        sh.isGapAfterPrev = (sh.deltaPrevSeconds >= gapThresh);
      }
      if (sh.setupNumber != prev.setupNumber && (sh.setupNumber > 0 || prev.setupNumber > 0)) {
        sh.isSetupChangeAfterPrev = true;
      }
      const bool placedToUnplaced = (prevPlaced && !curPlaced);
      sh.startsNewSegment = sh.isGapAfterPrev || sh.isSetupChangeAfterPrev || placedToUnplaced;
      if (curPlaced == prevPlaced && sh.pointId > 0 && prev.pointId > 0 && sh.pointId < prev.pointId) {
        sh.isOutOfSequence = true;
        ++tl.outOfSequenceCount;
        tl.outOfSequenceShotIndices.push_back(static_cast<int>(i));
      }
      if (sh.isGapAfterPrev) {
        FieldReplayGap gap;
        gap.afterShotIndex = static_cast<int>(i - 1);
        gap.beforeShotIndex = static_cast<int>(i);
        gap.startFraction = prev.timelineFraction;
        gap.endFraction = sh.timelineFraction;
        gap.durationSeconds = sh.deltaPrevSeconds;
        gap.isSetupMove = sh.isSetupChangeAfterPrev;
        gap.startClock = FormatReplayClock(prev.timestampIso);
        gap.endClock = FormatReplayClock(sh.timestampIso);
        gap.label = FormatReplayDuration(gap.durationSeconds) +
                    (gap.isSetupMove ? (" setup move -> " + sh.setupLabel) : " gap");
        tl.gaps.push_back(std::move(gap));
      }
    }

    auto sIt = setupMap.find(sh.setupNumber);
    if (sIt != setupMap.end() && sIt->second.firstShotIndex < 0) {
      sIt->second.firstShotIndex = static_cast<int>(i);
      sIt->second.startFraction = sh.timelineFraction;
    }
    finalShots.push_back(std::move(sh));
  }

  for (const auto& [num, info] : setupMap) {
    if (num > 0) tl.setups.push_back(info);
  }
  if (const auto it0 = setupMap.find(0); it0 != setupMap.end()) {
    tl.setups.push_back(it0->second);
  }

  tl.shots = std::move(finalShots);
  return tl;
}

int FindFieldReplayShotByPointId(const FieldReplayTimeline& timeline, int pointId) {
  if (pointId <= 0) return -1;
  for (std::size_t i = 0; i < timeline.shots.size(); ++i) {
    if (timeline.shots[i].pointId == pointId) return static_cast<int>(i);
  }
  return -1;
}

int FindFieldReplayShotAtFraction(const FieldReplayTimeline& timeline, double fraction) {
  if (timeline.shots.empty()) return -1;
  const double clamped = std::clamp(fraction, 0.0, 1.0);
  if (clamped <= 0.0) return 0;
  if (clamped >= 1.0) return static_cast<int>(timeline.shots.size()) - 1;
  int bestIdx = 0;
  double bestDist = std::fabs(timeline.shots[0].timelineFraction - clamped);
  for (std::size_t i = 1; i < timeline.shots.size(); ++i) {
    const double d = std::fabs(timeline.shots[i].timelineFraction - clamped);
    if (d < bestDist) {
      bestDist = d;
      bestIdx = static_cast<int>(i);
    }
  }
  return bestIdx;
}

}  // namespace GoSurvey::Survey

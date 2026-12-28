#include "GoSurvey/Survey/FieldReplay.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <unordered_map>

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

// Howard Hinnant's civil-to-days algorithm (days since 1970-01-01, exact for all Gregorian dates).
std::int64_t DaysFromCivil(int y, int m, int d) {
  const std::int64_t yr = static_cast<std::int64_t>(y) - (m <= 2 ? 1 : 0);
  const std::int64_t era = (yr >= 0 ? yr : yr - 399) / 400;
  const std::int64_t yoe = yr - era * 400;
  const std::int64_t mp = m + (m > 2 ? -3 : 9);
  const std::int64_t doy = (153 * mp + 2) / 5 + d - 1;
  const std::int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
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
  const std::size_t bStart = pos;
  if (!ParseUintSpan(s, pos, 1, 2, &b)) return false;
  const std::size_t lenB = pos - bStart;
  (void)lenB;
  if (pos >= s.size() || s[pos] != sep1) return false;
  ++pos;
  const std::size_t cStart = pos;
  if (!ParseUintSpan(s, pos, 1, 4, &c)) return false;
  const std::size_t lenC = pos - cStart;
  // Do not match if immediately followed by another digit (e.g. a longer token).
  if (pos < s.size() && IsDigitChar(s[pos])) return false;

  int y = 0, m = 0, d = 0;
  if (lenA == 4) {
    // YYYY-MM-DD / YYYY/MM/DD / YYYY:MM:DD
    if (lenC > 2) return false;
    y = a;
    m = b;
    d = c;
  } else if (lenC == 4 && sep1 != ':') {
    // MM-DD-YYYY / MM/DD/YYYY (or DD/MM/YYYY when first field > 12)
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
    // MM-DD-YY / MM/DD/YY (Carlson SurvCE occasionally uses 2-digit year)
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

bool TryParseTimeAt(std::string_view s, std::size_t start, int* hOut, int* mOut, int* sOut, std::size_t* endOut) {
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
  // Reject if immediately followed by ':' (that was an EXIF date like 2026:05:14) or digit
  if (pos < s.size() && (s[pos] == ':' || IsDigitChar(s[pos]))) return false;

  // Optional AM / PM suffix (with optional single space)
  std::size_t apPos = pos;
  while (apPos < s.size() && s[apPos] == ' ') ++apPos;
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
    }
  }

  if (!ValidHms(hh, mm, ss)) return false;
  *hOut = hh;
  *mOut = mm;
  *sOut = ss;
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
    // Skip past an EXIF YYYY:MM:DD date prefix before scanning time.
    int dy = 0, dm = 0, dd = 0;
    std::size_t dEnd = 0;
    if (TryParseDateAt(s, i, &dy, &dm, &dd, &dEnd)) {
      i = dEnd;
      continue;
    }
    int hh = 0, mm = 0, ss = 0;
    std::size_t tEnd = 0;
    if (TryParseTimeAt(s, i, &hh, &mm, &ss, &tEnd)) {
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

  // 1. Scan for an embedded date in `text`.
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

  // 2. If no date in text, use fallbackDateYmd if provided.
  if (!hasDate && !fallbackDateYmd.empty()) {
    std::size_t dEnd = 0;
    const std::string_view fb = TrimView(fallbackDateYmd);
    if (TryParseDateAt(fb, 0, &y, &m, &d, &dEnd)) {
      hasDate = true;
      searchTimeFrom = 0;
    }
  }

  if (!hasDate) return false;

  // 3. Scan for a clock time after the date (or from start when using fallbackDateYmd).
  int hh = 0, mm = 0, ss = 0;
  bool hasTime = false;
  for (std::size_t i = searchTimeFrom; i < s.size(); ++i) {
    if (!IsDigitChar(s[i])) continue;
    if (i > searchTimeFrom && (IsDigitChar(s[i - 1]) || s[i - 1] == ':')) continue;
    std::size_t tEnd = 0;
    if (TryParseTimeAt(s, i, &hh, &mm, &ss, &tEnd)) {
      hasTime = true;
      break;
    }
  }

  if (!hasTime) return false;

  if (outIso) *outIso = FormatIso(y, m, d, hh, mm, ss);
  if (outEpochSec) *outEpochSec = ComputeEpochSec(y, m, d, hh, mm, ss);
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

  // Index setup metadata and raw-shot fallbacks from RawObservationBook when available.
  std::unordered_map<int, std::string> setupOccupiedByNum;
  struct RawFallbackInfo {
    std::string timestampIso;
    int shotOrder = 0;
    int setupNumber = 0;
  };
  std::unordered_map<int, RawFallbackInfo> rawFallbackByPointId;

  if (rawBook) {
    for (const rawobs::RawSetup& st : rawBook->setups) {
      setupOccupiedByNum[st.setupNumber] = st.occupiedName;
      if (st.occupiedPointId > 0 && !st.timestampIso.empty()) {
        auto& fb = rawFallbackByPointId[st.occupiedPointId];
        if (fb.timestampIso.empty()) fb.timestampIso = st.timestampIso;
        if (fb.setupNumber == 0) fb.setupNumber = st.setupNumber;
      }
    }
    for (const rawobs::RawKnownPoint& kp : rawBook->knownPoints) {
      if (kp.pointId <= 0) continue;
      auto& fb = rawFallbackByPointId[kp.pointId];
      if (fb.timestampIso.empty() && !kp.timestampIso.empty()) fb.timestampIso = kp.timestampIso;
    }
    for (const rawobs::RawShot& sh : rawBook->shots) {
      if (sh.pointId <= 0) continue;
      int setupNum = 0;
      if (sh.setupIndex >= 0 && static_cast<std::size_t>(sh.setupIndex) < rawBook->setups.size()) {
        setupNum = rawBook->setups[static_cast<std::size_t>(sh.setupIndex)].setupNumber;
      }
      RawFallbackInfo info;
      info.timestampIso = sh.timestampIso;
      info.shotOrder = sh.shotOrder;
      info.setupNumber = setupNum;
      rawFallbackByPointId[sh.pointId] = std::move(info);
    }
  }

  // First pass: collect setup counts across ALL drawing points for the setup filter dropdown,
  // and build filtered shot list.
  std::map<int, FieldReplaySetupInfo> setupMap;
  std::vector<FieldReplayShot> allFiltered;
  allFiltered.reserve(points.size());

  for (std::size_t i = 0; i < points.size(); ++i) {
    const SurveyPoint& pt = points[i];
    std::string ts = pt.capturedAtIso;
    int order = pt.shotOrder;
    int setupNum = pt.setupNumber;

    if (const auto fbIt = rawFallbackByPointId.find(pt.id); fbIt != rawFallbackByPointId.end()) {
      if (ts.empty()) ts = fbIt->second.timestampIso;
      if (order <= 0) order = fbIt->second.shotOrder;
      if (setupNum <= 0) setupNum = fbIt->second.setupNumber;
    }

    const std::string occupied =
        (setupNum > 0 && setupOccupiedByNum.count(setupNum)) ? setupOccupiedByNum[setupNum] : std::string();
    auto& sInfo = setupMap[setupNum];
    if (sInfo.shotCount == 0) {
      sInfo.setupNumber = setupNum;
      sInfo.occupiedName = occupied;
      sInfo.label = FormatSetupDisplayLabel(setupNum, occupied);
    }
    ++sInfo.shotCount;

    if (opts.setupFilter >= 0 && setupNum != opts.setupFilter) continue;

    FieldReplayShot sh;
    sh.pointIndex = static_cast<int>(i);
    sh.pointId = pt.id;
    sh.easting = pt.easting;
    sh.northing = pt.northing;
    sh.elevation = pt.elevation;
    sh.rawCode = !pt.rawDescription.empty() ? pt.rawDescription : pt.description;
    sh.description = pt.description;
    sh.shotOrder = order;
    sh.setupNumber = setupNum;
    sh.setupLabel = sInfo.label;

    if (!ts.empty()) {
      std::string normalized;
      std::int64_t epoch = 0;
      if (ParseFieldTimestampIso(ts, {}, &normalized, &epoch)) {
        sh.timestampIso = std::move(normalized);
        sh.epochSeconds = epoch;
        sh.hasTimestamp = true;
      }
    }
    allFiltered.push_back(std::move(sh));
  }

  // Sort shots: timestamped shots chronologically (tie-break by shotOrder, then pointIndex);
  // untimestamped shots follow in shotOrder (if assigned) then pointIndex order.
  std::stable_sort(allFiltered.begin(), allFiltered.end(), [](const FieldReplayShot& a, const FieldReplayShot& b) {
    if (a.hasTimestamp != b.hasTimestamp) return a.hasTimestamp;
    if (a.hasTimestamp && b.hasTimestamp && a.epochSeconds != b.epochSeconds) {
      return a.epochSeconds < b.epochSeconds;
    }
    const int ordA = (a.shotOrder > 0) ? a.shotOrder : std::numeric_limits<int>::max();
    const int ordB = (b.shotOrder > 0) ? b.shotOrder : std::numeric_limits<int>::max();
    if (ordA != ordB) return ordA < ordB;
    return a.pointIndex < b.pointIndex;
  });

  // Count timestamped vs untimestamped and find epoch bounds.
  std::int64_t minEpoch = std::numeric_limits<std::int64_t>::max();
  std::int64_t maxEpoch = std::numeric_limits<std::int64_t>::min();
  for (const FieldReplayShot& sh : allFiltered) {
    if (sh.hasTimestamp) {
      ++tl.timestampedCount;
      minEpoch = std::min(minEpoch, sh.epochSeconds);
      maxEpoch = std::max(maxEpoch, sh.epochSeconds);
    } else {
      ++tl.untimestampedCount;
    }
  }
  tl.hasRealTimestamps = (tl.timestampedCount > 0);
  if (tl.hasRealTimestamps) {
    tl.startEpochSeconds = minEpoch;
    tl.endEpochSeconds = maxEpoch;
    tl.totalSpanSeconds = std::max<std::int64_t>(0, maxEpoch - minEpoch);
    for (const FieldReplayShot& sh : allFiltered) {
      if (sh.hasTimestamp) {
        if (tl.startTimestampIso.empty()) tl.startTimestampIso = sh.timestampIso;
        tl.endTimestampIso = sh.timestampIso;
      }
    }
  }

  // Assign normalized timelineFraction in [0, 1].
  const std::size_t n = allFiltered.size();
  const double timestampedMaxFrac =
      (tl.untimestampedCount > 0 && tl.timestampedCount > 0) ? 0.90 : 1.0;
  int untimestampedSeen = 0;
  for (std::size_t i = 0; i < n; ++i) {
    FieldReplayShot& sh = allFiltered[i];
    if (n == 1) {
      sh.timelineFraction = 0.0;
    } else if (tl.hasRealTimestamps && tl.totalSpanSeconds > 0 && sh.hasTimestamp) {
      const double u = static_cast<double>(sh.epochSeconds - tl.startEpochSeconds) /
                       static_cast<double>(tl.totalSpanSeconds);
      sh.timelineFraction = std::clamp(u, 0.0, 1.0) * timestampedMaxFrac;
    } else if (tl.hasRealTimestamps && !sh.hasTimestamp && tl.untimestampedCount > 0) {
      const double base = 0.93;
      const double span = 0.07;
      const double u = (tl.untimestampedCount <= 1)
                           ? 1.0
                           : static_cast<double>(untimestampedSeen) / static_cast<double>(tl.untimestampedCount - 1);
      sh.timelineFraction = base + u * span;
      ++untimestampedSeen;
    } else {
      sh.timelineFraction = static_cast<double>(i) / static_cast<double>(n - 1);
    }
  }

  // Detect gaps, setup moves, segment breaks, and out-of-sequence point IDs.
  const std::int64_t gapThresh = std::max<std::int64_t>(1, opts.gapThresholdSeconds);
  for (std::size_t i = 0; i < n; ++i) {
    FieldReplayShot& sh = allFiltered[i];
    if (i == 0) {
      sh.startsNewSegment = true;
    } else {
      const FieldReplayShot& prev = allFiltered[i - 1];
      if (sh.hasTimestamp && prev.hasTimestamp) {
        sh.deltaPrevSeconds = std::max<std::int64_t>(0, sh.epochSeconds - prev.epochSeconds);
        sh.isGapAfterPrev = (sh.deltaPrevSeconds >= gapThresh);
      }
      if (sh.setupNumber != prev.setupNumber && (sh.setupNumber > 0 || prev.setupNumber > 0)) {
        sh.isSetupChangeAfterPrev = true;
      }
      const bool timedToUntimed = (prev.hasTimestamp && !sh.hasTimestamp);
      sh.startsNewSegment = sh.isGapAfterPrev || sh.isSetupChangeAfterPrev || timedToUntimed;
      if (sh.hasTimestamp == prev.hasTimestamp && sh.pointId > 0 && prev.pointId > 0 && sh.pointId < prev.pointId) {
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
  }

  // Emit setups ordered: numbered setups 1..N first, then GNSS / Unassigned (0) last if present.
  for (const auto& [num, info] : setupMap) {
    if (num > 0) tl.setups.push_back(info);
  }
  if (const auto it0 = setupMap.find(0); it0 != setupMap.end()) {
    tl.setups.push_back(it0->second);
  }

  tl.shots = std::move(allFiltered);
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

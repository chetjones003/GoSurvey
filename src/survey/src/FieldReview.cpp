#include <GoSurvey/Survey/FieldReview.hpp>

#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/Units.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numeric>
#include <unordered_map>

namespace GoSurvey::Survey::f2f {

namespace {

constexpr double kRadToDeg = 180.0 / 3.14159265358979323846;

std::string FmtNum(double v, int decimals = 2) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.*f", decimals, v);
  return buf;
}

double RodJumpForCode(const FieldReviewThresholds& t, std::string_view code) {
  for (const FieldReviewCodeOverride& ov : t.codeOverrides) {
    if (CodeEqualsIgnoreCase(ov.code, code) && ov.rodHeightJump > 0.0) return ov.rodHeightJump;
  }
  return t.rodHeightJump;
}

double ZigZagDegForCode(const FieldReviewThresholds& t, std::string_view code) {
  for (const FieldReviewCodeOverride& ov : t.codeOverrides) {
    if (CodeEqualsIgnoreCase(ov.code, code) && ov.zigZagTurnDeg > 0.0) return ov.zigZagTurnDeg;
  }
  return t.zigZagTurnDeg;
}

struct BreaklineSeg {
  std::string stringKey;
  int ptA = 0;
  int ptB = 0;
  double ax = 0.0, ay = 0.0, az = 0.0;
  double bx = 0.0, by = 0.0, bz = 0.0;
  double minX = 0.0, maxX = 0.0, minY = 0.0, maxY = 0.0;
};

/// Strict interior 2D segment intersection (returns true when segments cross away from endpoints).
bool SegmentProperCross2d(const BreaklineSeg& s1, const BreaklineSeg& s2, double* outT, double* outU,
                          double* outX, double* outY) {
  const double dx1 = s1.bx - s1.ax;
  const double dy1 = s1.by - s1.ay;
  const double dx2 = s2.bx - s2.ax;
  const double dy2 = s2.by - s2.ay;
  const double denom = dx1 * dy2 - dy1 * dx2;
  const double scale = (std::fabs(dx1) + std::fabs(dy1)) * (std::fabs(dx2) + std::fabs(dy2));
  if (scale <= 1e-12 || std::fabs(denom) <= 1e-10 * scale) return false;

  const double rx = s2.ax - s1.ax;
  const double ry = s2.ay - s1.ay;
  const double t = (rx * dy2 - ry * dx2) / denom;
  const double u = (rx * dy1 - ry * dx1) / denom;
  constexpr double kEps = 1e-4;
  if (!(t > kEps && t < 1.0 - kEps && u > kEps && u < 1.0 - kEps)) return false;

  *outT = t;
  *outU = u;
  *outX = s1.ax + t * dx1;
  *outY = s1.ay + t * dy1;
  return true;
}

std::string FriendlyStringLabel(std::string_view key) {
  const ParsedFieldToFinishKey parsed = ParseFieldToFinishKey(key);
  return parsed.displayName.empty() ? std::string(key) : parsed.displayName;
}

constexpr bool IsSpaceAscii(char c) noexcept {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

constexpr bool IsDigitAscii(char c) noexcept {
  return c >= '0' && c <= '9';
}

constexpr bool IsAlphaNumAscii(char c) noexcept {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}

bool IsControlKeyword(std::string_view upper, const FieldCodeLibrary& library) {
  if (upper == "BEG" || upper == "END" || upper == "CLO" || upper == "CLS" || upper == "PC" || upper == "PT" ||
      upper == "RECT") {
    return true;
  }
  if ((upper == "B" || upper == "E" || upper == "C") && !library.Find(upper)) return true;
  return false;
}

bool LooksLikeRectNumber(std::string_view upper) {
  if (upper.empty()) return false;
  std::size_t end = upper.size();
  if (end >= 2 && (upper.back() == 'L' || upper.back() == 'R')) --end;
  std::size_t pos = 0;
  if (pos < end && (upper[pos] == '+' || upper[pos] == '-')) ++pos;
  bool anyDigit = false;
  bool seenDot = false;
  while (pos < end) {
    if (IsDigitAscii(upper[pos])) {
      anyDigit = true;
    } else if (upper[pos] == '.' && !seenDot) {
      seenDot = true;
    } else {
      return false;
    }
    ++pos;
  }
  return anyDigit;
}

bool IsRectSideWord(std::string_view upper) {
  return upper == "L" || upper == "LEFT" || upper == "R" || upper == "RIGHT";
}

int DamerauLevenshtein(std::string_view a, std::string_view b) {
  const std::size_t m = a.size();
  const std::size_t n = b.size();
  if (m == 0) return static_cast<int>(n);
  if (n == 0) return static_cast<int>(m);

  std::vector<int> dp((m + 1) * (n + 1), 0);
  auto at = [&](std::size_t i, std::size_t j) -> int& { return dp[i * (n + 1) + j]; };
  for (std::size_t i = 0; i <= m; ++i) at(i, 0) = static_cast<int>(i);
  for (std::size_t j = 0; j <= n; ++j) at(0, j) = static_cast<int>(j);

  for (std::size_t i = 1; i <= m; ++i) {
    for (std::size_t j = 1; j <= n; ++j) {
      const int cost = (a[i - 1] == b[j - 1]) ? 0 : 1;
      int best = std::min({at(i - 1, j) + 1, at(i, j - 1) + 1, at(i - 1, j - 1) + cost});
      if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) {
        best = std::min(best, at(i - 2, j - 2) + 1);
      }
      at(i, j) = best;
    }
  }
  return at(m, n);
}

bool IsSubsequence(std::string_view needle, std::string_view haystack) {
  if (needle.empty()) return false;
  std::size_t ni = 0;
  for (char c : haystack) {
    if (c == needle[ni]) {
      if (++ni == needle.size()) return true;
    }
  }
  return false;
}

std::vector<std::string> SplitUpperWords(std::string_view text) {
  std::vector<std::string> words;
  std::size_t i = 0;
  while (i < text.size()) {
    while (i < text.size() && !IsAlphaNumAscii(text[i])) ++i;
    const std::size_t start = i;
    while (i < text.size() && IsAlphaNumAscii(text[i])) ++i;
    if (i > start) words.push_back(UpperAscii(text.substr(start, i - start)));
  }
  return words;
}

struct TokenSpan {
  std::size_t start = 0;
  std::size_t len = 0;
  std::string upper;
};

std::vector<TokenSpan> TokenizeSpan(std::string_view raw, std::size_t segStart, std::size_t segEnd) {
  std::vector<TokenSpan> out;
  std::size_t i = segStart;
  while (i < segEnd) {
    while (i < segEnd && IsSpaceAscii(raw[i])) ++i;
    const std::size_t s = i;
    while (i < segEnd && !IsSpaceAscii(raw[i])) ++i;
    if (i > s) {
      out.push_back(TokenSpan{s, i - s, UpperAscii(raw.substr(s, i - s))});
    }
  }
  return out;
}

std::pair<std::string, std::string> SplitBaseAndDigits(std::string_view upperTok) {
  std::size_t d = upperTok.size();
  while (d > 0 && IsDigitAscii(upperTok[d - 1])) --d;
  if (d == 0 || d == upperTok.size()) return {std::string(upperTok), {}};
  std::size_t baseEnd = d;
  if (baseEnd > 1 && (upperTok[baseEnd - 1] == '-' || upperTok[baseEnd - 1] == '_')) --baseEnd;
  if (baseEnd == 0) return {std::string(upperTok), {}};
  std::string num(upperTok.substr(d));
  // Strip leading zeros on numeric suffix (matching FieldToFinish canonicalization).
  std::size_t nz = 0;
  while (nz + 1 < num.size() && num[nz] == '0') ++nz;
  num.erase(0, nz);
  return {std::string(upperTok.substr(0, baseEnd)), num};
}

std::size_t FindFeatureTokenIndex(const std::vector<TokenSpan>& toks, const FieldCodeLibrary& library) {
  std::size_t idx = 0;
  while (idx + 1 < toks.size() && IsControlKeyword(toks[idx].upper, library)) {
    const bool isRect = (toks[idx].upper == "RECT");
    ++idx;
    if (isRect) {
      if (idx + 2 < toks.size() && IsRectSideWord(toks[idx].upper) && LooksLikeRectNumber(toks[idx + 1].upper)) {
        idx += 2;
      } else if (idx + 1 < toks.size() && LooksLikeRectNumber(toks[idx].upper)) {
        ++idx;
        if (idx + 1 < toks.size() && IsRectSideWord(toks[idx].upper) && !library.Find(toks[idx].upper)) {
          ++idx;
        }
      }
    }
  }
  return idx;
}

}  // namespace

const char* ReviewIssueKindLabel(ReviewIssueKind kind) {
  switch (kind) {
  case ReviewIssueKind::UnknownCode: return "Unknown code";
  case ReviewIssueKind::RodHeightBust: return "Rod-height bust";
  case ReviewIssueKind::ZigZag: return "Zig-zag / sequence";
  case ReviewIssueKind::CrossingBreaklines: return "Crossing breaklines";
  case ReviewIssueKind::SurfaceSpike: return "Surface spike";
  case ReviewIssueKind::OpenBegin: return "Open BEG";
  case ReviewIssueKind::DuplicatePoint: return "Duplicate point";
  case ReviewIssueKind::AutoMappedCode: return "Auto-mapped code";
  case ReviewIssueKind::FittedArc: return "Fitted arc";
  case ReviewIssueKind::SquaredBuilding: return "Squared building";
  case ReviewIssueKind::OutOfSquareCorner: return "Out-of-square corner";
  case ReviewIssueKind::UtilityInvertAboveRim: return "Invert above rim";
  case ReviewIssueKind::UtilityPipeSlope: return "Utility pipe slope";
  }
  return "Field review";
}

FieldReviewThresholds DefaultFieldReviewThresholds(int drawingInsUnits) {
  FieldReviewThresholds t;
  const double metersPerUnit = GoSurvey::Core::MetersPerInsUnit(drawingInsUnits, /*usSurveyFoot=*/false);
  // Reference unit is Feet (0.3048 m). Scale linear thresholds proportionally when in meters, mm, inches, etc.
  const double unitsPerFoot = (metersPerUnit > 1e-9) ? (0.3048 / metersPerUnit) : 1.0;
  t.rodHeightJump = 3.0 * unitsPerFoot;
  t.crossingElevDelta = 0.25 * unitsPerFoot;
  t.duplicateTolerance = 0.05 * unitsPerFoot;
  t.zigZagTurnDeg = 135.0;
  t.surfaceSpikeGradePct = 100.0;
  t.surfaceSpikeNeighborRatio = 3.0;
  t.arcTolerance = 0.10 * unitsPerFoot;
  t.arcMinRadius = 2.0 * unitsPerFoot;
  t.arcMaxRadius = 5000.0 * unitsPerFoot;
  t.buildingSquareAngleDeg = 5.0;
  t.buildingSquareMaxMove = 0.50 * unitsPerFoot;
  return t;
}

std::string FittedArcItemKey(std::string_view code, std::string_view stringNumber, int fromPointId, int toPointId,
                             bool keptStraight) {
  std::string key = keptStraight ? "STRAIGHT:" : "ARC:";
  key.append(code).append(":").append(stringNumber);
  return key + ":" + std::to_string(fromPointId) + "-" + std::to_string(toPointId);
}

std::string SquaredBuildingItemKey(std::string_view code, std::string_view stringNumber, int firstPointId,
                                   int lastPointId, bool keptUnsquared) {
  std::string key = keptUnsquared ? "UNSQUARED:" : "SQUARE:";
  key.append(code).append(":").append(stringNumber);
  return key + ":" + std::to_string(firstPointId) + "-" + std::to_string(lastPointId);
}

std::vector<FieldReviewItem> RunSurveyFieldReview(const std::vector<SurveyPoint>& points,
                                                  const FieldCodeLibrary& library,
                                                  const FieldToFinishResult& built,
                                                  const FieldReviewThresholds& thresholds,
                                                  const std::unordered_set<std::string>& dismissedKeys,
                                                  std::size_t* outDismissedCount) {
  std::vector<FieldReviewItem> items;
  std::size_t dismissedCount = 0;

  auto emit = [&](FieldReviewItem item) {
    if (dismissedKeys.find(item.itemKey) != dismissedKeys.end()) {
      ++dismissedCount;
      return;
    }
    items.push_back(std::move(item));
  };

  // --- 0: Unknown / unmatched raw field codes ---
  if (!built.unmatchedPointIds.empty()) {
    std::unordered_set<int> unmatchedSet(built.unmatchedPointIds.begin(), built.unmatchedPointIds.end());
    for (const SurveyPoint& pt : points) {
      if (unmatchedSet.find(pt.id) == unmatchedSet.end()) continue;
      FieldReviewItem it;
      it.itemKey = "CODE:" + std::to_string(pt.id) + ":" + UpperAscii(pt.rawDescription);
      it.kind = ReviewIssueKind::UnknownCode;
      it.title = "Pt " + std::to_string(pt.id) + " — \"" + pt.rawDescription + "\"";
      it.reason = "Raw code \"" + pt.rawDescription +
                  "\" is not defined in the active Field Code Library. Fix the raw code below or add it in F2FLIBRARY.";
      it.primaryPointId = pt.id;
      it.relatedPointIds = {pt.id};
      it.x = pt.easting;
      it.y = pt.northing;
      it.z = pt.elevation;
      emit(std::move(it));
    }
  }

  // --- 0b: Informational notices for remembered typo mappings applied automatically (issue #1862) ---
  if (!built.appliedMappings.empty()) {
    std::unordered_map<int, const SurveyPoint*> pointById;
    pointById.reserve(points.size());
    for (const SurveyPoint& p : points) pointById.emplace(p.id, &p);

    std::unordered_set<std::string> emittedMapKeys;
    for (const AppliedCodeMapping& mp : built.appliedMappings) {
      if (!mp.viaRememberedAlias) continue;
      const std::string key = "MAP:" + std::to_string(mp.pointId) + ":" + mp.fromCode + "->" + mp.toCode;
      if (!emittedMapKeys.insert(key).second) continue;
      const auto ptIt = pointById.find(mp.pointId);
      if (ptIt == pointById.end() || !ptIt->second) continue;
      const SurveyPoint* ptPtr = ptIt->second;
      FieldReviewItem it;
      it.itemKey = key;
      it.kind = ReviewIssueKind::AutoMappedCode;
      it.title = "Pt " + std::to_string(mp.pointId) + " — \"" + mp.fromCode + "\" \xE2\x86\x92 " + mp.toCode +
                 " (remembered)";
      it.reason = "Auto-mapped mistyped code \"" + mp.fromCode + "\" to \"" + mp.toCode +
                  "\" using your remembered typo fix. Original raw description \"" + mp.rawDescription +
                  "\" is preserved unchanged.";
      it.stringKey = mp.fromCode;  // Carry fromCode so ForgetAlias resolution can remove the exact mapping.
      it.primaryPointId = ptPtr->id;
      it.relatedPointIds = {ptPtr->id};
      it.x = ptPtr->easting;
      it.y = ptPtr->northing;
      it.z = ptPtr->elevation;
      emit(std::move(it));
    }
  }

  // --- 1 & 2: Rod-height busts and zig-zag / out-of-sequence shots along strings ---
  for (const GeneratedString& gs : built.strings) {
    const std::size_t n = gs.vertexCount();
    if (n < 2 || gs.vertsXyz.size() < n * 3) continue;

    const FieldCodeEntry* entry = library.Find(gs.code);
    const bool is3d = !entry || entry->connect3d;
    const double maxJump = RodJumpForCode(thresholds, gs.code);
    const double maxTurnDeg = ZigZagDegForCode(thresholds, gs.code);

    auto vx = [&](std::size_t k) { return gs.vertsXyz[k * 3 + 0]; };
    auto vy = [&](std::size_t k) { return gs.vertsXyz[k * 3 + 1]; };
    auto vz = [&](std::size_t k) { return gs.vertsXyz[k * 3 + 2]; };

    if (is3d && maxJump > 0.0 && !gs.fromRectCode) {
      // Interior shots: compare against interpolated chord Z and both adjacent shots.
      for (std::size_t k = 1; k + 1 < n; ++k) {
        if (gs.pointIds[k - 1] <= 0 || gs.pointIds[k] <= 0 || gs.pointIds[k + 1] <= 0) continue;
        const double dPrev = std::hypot(vx(k) - vx(k - 1), vy(k) - vy(k - 1));
        const double dNext = std::hypot(vx(k + 1) - vx(k), vy(k + 1) - vy(k));
        const double total = dPrev + dNext;
        const double frac = total > 1e-9 ? (dPrev / total) : 0.5;
        const double zInterp = vz(k - 1) + frac * (vz(k + 1) - vz(k - 1));
        const double deltaInterp = vz(k) - zInterp;
        const double deltaPrev = std::fabs(vz(k) - vz(k - 1));
        const double deltaNext = std::fabs(vz(k) - vz(k + 1));

        if (std::fabs(deltaInterp) > maxJump && deltaPrev > maxJump && deltaNext > maxJump) {
          FieldReviewItem it;
          it.itemKey = "ROD:" + std::to_string(gs.pointIds[k]) + ":" + gs.stringKey;
          it.kind = ReviewIssueKind::RodHeightBust;
          const std::string sign = deltaInterp >= 0.0 ? "+" : "";
          it.title = "Pt " + std::to_string(gs.pointIds[k]) + " — " + gs.code + gs.stringNumber + " (" + sign +
                     FmtNum(deltaInterp) + ")";
          it.reason = "Elevation jumps by " + sign + FmtNum(deltaInterp) + " relative to neighbours Pt " +
                      std::to_string(gs.pointIds[k - 1]) + " (Z=" + FmtNum(vz(k - 1)) + ") and Pt " +
                      std::to_string(gs.pointIds[k + 1]) + " (Z=" + FmtNum(vz(k + 1)) + ").";
          it.stringKey = gs.stringKey;
          it.primaryPointId = gs.pointIds[k];
          it.relatedPointIds = {gs.pointIds[k - 1], gs.pointIds[k], gs.pointIds[k + 1]};
          it.x = vx(k);
          it.y = vy(k);
          it.z = vz(k);
          it.hasExpectedZ = true;
          it.expectedZ = zInterp;
          emit(std::move(it));
        } else if (k >= 2) {
          // Sustained rod-height step (e.g. rod changed from 6.5 to 2.0 at shot k and stayed there):
          // sharp elevation step between k-1 and k while both preceding and following spans stay steady.
          const double stepDelta = vz(k) - vz(k - 1);
          const double prevSpan = std::fabs(vz(k - 1) - vz(k - 2));
          if (std::fabs(stepDelta) > maxJump && prevSpan <= 0.5 * maxJump && deltaNext <= 0.5 * maxJump) {
            FieldReviewItem it;
            it.itemKey = "RODSTEP:" + std::to_string(gs.pointIds[k]) + ":" + gs.stringKey;
            it.kind = ReviewIssueKind::RodHeightBust;
            const std::string sign = stepDelta >= 0.0 ? "+" : "";
            it.title = "Pt " + std::to_string(gs.pointIds[k]) + " — " + gs.code + gs.stringNumber + " step (" + sign +
                       FmtNum(stepDelta) + ")";
            it.reason = "Elevation steps by " + sign + FmtNum(stepDelta) + " from Pt " +
                        std::to_string(gs.pointIds[k - 1]) + " (Z=" + FmtNum(vz(k - 1)) + ") to Pt " +
                        std::to_string(gs.pointIds[k]) + " (Z=" + FmtNum(vz(k)) +
                        ") while surrounding shots stay steady — likely an unlogged rod-height change starting here.";
            it.stringKey = gs.stringKey;
            it.primaryPointId = gs.pointIds[k];
            it.relatedPointIds = {gs.pointIds[k - 1], gs.pointIds[k], gs.pointIds[k + 1]};
            it.x = vx(k);
            it.y = vy(k);
            it.z = vz(k);
            it.hasExpectedZ = true;
            it.expectedZ = vz(k - 1);
            emit(std::move(it));
          }
        }
      }

      // Open string endpoints: flag first or last shot if it jumps sharply while adjacent span is steady.
      if (!gs.closed && n >= 3) {
        const double jumpFirst = vz(0) - vz(1);
        const double nextSpan = std::fabs(vz(1) - vz(2));
        if (std::fabs(jumpFirst) > maxJump && nextSpan <= 0.5 * maxJump) {
          FieldReviewItem it;
          it.itemKey = "ROD:" + std::to_string(gs.pointIds[0]) + ":" + gs.stringKey;
          it.kind = ReviewIssueKind::RodHeightBust;
          const std::string sign = jumpFirst >= 0.0 ? "+" : "";
          it.title = "Pt " + std::to_string(gs.pointIds[0]) + " — " + gs.code + gs.stringNumber + " start (" + sign +
                     FmtNum(jumpFirst) + ")";
          it.reason = "Start shot Z=" + FmtNum(vz(0)) + " jumps by " + sign + FmtNum(jumpFirst) +
                      " from next shot Pt " + std::to_string(gs.pointIds[1]) + " (Z=" + FmtNum(vz(1)) + ").";
          it.stringKey = gs.stringKey;
          it.primaryPointId = gs.pointIds[0];
          it.relatedPointIds = {gs.pointIds[0], gs.pointIds[1]};
          it.x = vx(0);
          it.y = vy(0);
          it.z = vz(0);
          it.hasExpectedZ = true;
          it.expectedZ = vz(1);
          emit(std::move(it));
        }

        const double jumpLast = vz(n - 1) - vz(n - 2);
        const double prevSpan = std::fabs(vz(n - 2) - vz(n - 3));
        if (std::fabs(jumpLast) > maxJump && prevSpan <= 0.5 * maxJump) {
          FieldReviewItem it;
          it.itemKey = "ROD:" + std::to_string(gs.pointIds[n - 1]) + ":" + gs.stringKey;
          it.kind = ReviewIssueKind::RodHeightBust;
          const std::string sign = jumpLast >= 0.0 ? "+" : "";
          it.title = "Pt " + std::to_string(gs.pointIds[n - 1]) + " — " + gs.code + gs.stringNumber + " end (" + sign +
                     FmtNum(jumpLast) + ")";
          it.reason = "End shot Z=" + FmtNum(vz(n - 1)) + " jumps by " + sign + FmtNum(jumpLast) +
                      " from previous shot Pt " + std::to_string(gs.pointIds[n - 2]) + " (Z=" + FmtNum(vz(n - 2)) +
                      ").";
          it.stringKey = gs.stringKey;
          it.primaryPointId = gs.pointIds[n - 1];
          it.relatedPointIds = {gs.pointIds[n - 2], gs.pointIds[n - 1]};
          it.x = vx(n - 1);
          it.y = vy(n - 1);
          it.z = vz(n - 1);
          it.hasExpectedZ = true;
          it.expectedZ = vz(n - 2);
          emit(std::move(it));
        }
      }
    }

    // Zig-zag / out-of-sequence check on interior vertices.
    if (maxTurnDeg > 0.0 && maxTurnDeg < 180.0 && n >= 3 && !gs.fromRectCode) {
      for (std::size_t k = 1; k + 1 < n; ++k) {
        if (gs.pointIds[k - 1] <= 0 || gs.pointIds[k] <= 0 || gs.pointIds[k + 1] <= 0) continue;
        const double dx1 = vx(k) - vx(k - 1);
        const double dy1 = vy(k) - vy(k - 1);
        const double dx2 = vx(k + 1) - vx(k);
        const double dy2 = vy(k + 1) - vy(k);
        const double len1 = std::hypot(dx1, dy1);
        const double len2 = std::hypot(dx2, dy2);
        if (len1 <= 1e-6 || len2 <= 1e-6) continue;
        const double cosTheta = std::clamp((dx1 * dx2 + dy1 * dy2) / (len1 * len2), -1.0, 1.0);
        const double turnDeg = std::acos(cosTheta) * kRadToDeg;
        if (turnDeg >= maxTurnDeg) {
          FieldReviewItem it;
          it.itemKey = "ZIG:" + std::to_string(gs.pointIds[k]) + ":" + gs.stringKey;
          it.kind = ReviewIssueKind::ZigZag;
          it.title = "Pt " + std::to_string(gs.pointIds[k]) + " — " + gs.code + gs.stringNumber + " (" +
                     FmtNum(turnDeg, 0) + "° turn)";
          it.reason = "String reverses sharply by " + FmtNum(turnDeg, 1) + "° between Pt " +
                      std::to_string(gs.pointIds[k - 1]) + " → Pt " + std::to_string(gs.pointIds[k]) +
                      " → Pt " + std::to_string(gs.pointIds[k + 1]) +
                      " (out-of-sequence shot or wrong string number).";
          it.stringKey = gs.stringKey;
          it.primaryPointId = gs.pointIds[k];
          it.relatedPointIds = {gs.pointIds[k - 1], gs.pointIds[k], gs.pointIds[k + 1]};
          it.x = vx(k);
          it.y = vy(k);
          it.z = vz(k);
          emit(std::move(it));
        }
      }
    }
  }

  // --- 3: Crossing breaklines with different elevations ---
  if (thresholds.crossingElevDelta >= 0.0) {
    std::vector<BreaklineSeg> segs;
    for (const GeneratedString& gs : built.strings) {
      if (!gs.breakline) continue;
      const std::size_t n = gs.vertexCount();
      if (n < 2 || gs.vertsXyz.size() < n * 3) continue;
      const std::size_t segCount = gs.closed ? n : (n - 1);
      for (std::size_t k = 0; k < segCount; ++k) {
        const std::size_t kNext = (k + 1) % n;
        BreaklineSeg s;
        s.stringKey = gs.stringKey;
        s.ptA = gs.pointIds[k];
        s.ptB = gs.pointIds[kNext];
        s.ax = gs.vertsXyz[k * 3 + 0];
        s.ay = gs.vertsXyz[k * 3 + 1];
        s.az = gs.vertsXyz[k * 3 + 2];
        s.bx = gs.vertsXyz[kNext * 3 + 0];
        s.by = gs.vertsXyz[kNext * 3 + 1];
        s.bz = gs.vertsXyz[kNext * 3 + 2];
        s.minX = std::min(s.ax, s.bx);
        s.maxX = std::max(s.ax, s.bx);
        s.minY = std::min(s.ay, s.by);
        s.maxY = std::max(s.ay, s.by);
        segs.push_back(std::move(s));
      }
    }

    for (std::size_t i = 0; i < segs.size(); ++i) {
      for (std::size_t j = i + 1; j < segs.size(); ++j) {
        const BreaklineSeg& a = segs[i];
        const BreaklineSeg& b = segs[j];
        if (a.maxX < b.minX || b.maxX < a.minX || a.maxY < b.minY || b.maxY < a.minY) continue;
        if ((a.ptA > 0 && (a.ptA == b.ptA || a.ptA == b.ptB)) ||
            (a.ptB > 0 && (a.ptB == b.ptA || a.ptB == b.ptB))) continue;

        double t = 0.0, u = 0.0, ix = 0.0, iy = 0.0;
        if (!SegmentProperCross2d(a, b, &t, &u, &ix, &iy)) continue;
        const double zA = a.az + t * (a.bz - a.az);
        const double zB = b.az + u * (b.bz - b.az);
        const double dz = std::fabs(zA - zB);
        if (dz <= thresholds.crossingElevDelta) continue;

        FieldReviewItem it;
        const std::string labelA = FriendlyStringLabel(a.stringKey);
        const std::string labelB = FriendlyStringLabel(b.stringKey);
        it.itemKey = "XING:" + a.stringKey + ":" + std::to_string(a.ptA) + "-" + std::to_string(a.ptB) +
                     ":" + b.stringKey + ":" + std::to_string(b.ptA) + "-" + std::to_string(b.ptB);
        it.kind = ReviewIssueKind::CrossingBreaklines;
        it.title = labelA + " × " + labelB + " (ΔZ " + FmtNum(dz) + ")";
        it.reason = "Breakline " + labelA + " (Pt " + std::to_string(a.ptA) + "–" + std::to_string(a.ptB) +
                    ", Z=" + FmtNum(zA) + ") crosses " + labelB + " (Pt " + std::to_string(b.ptA) + "–" +
                    std::to_string(b.ptB) + ", Z=" + FmtNum(zB) + ") with elevation difference " + FmtNum(dz) + ".";
        it.stringKey = a.stringKey;
        it.primaryPointId = a.ptA;
        it.relatedPointIds = {a.ptA, a.ptB, b.ptA, b.ptB};
        it.x = ix;
        it.y = iy;
        it.z = 0.5 * (zA + zB);
        emit(std::move(it));
      }
    }
  }

  // --- 4: Open BEG with no END or CLO ---
  for (const GeneratedString& gs : built.allStrings) {
    if (!gs.explicitBegin || gs.explicitEnd || gs.closed || gs.pointIds.empty()) continue;
    FieldReviewItem it;
    it.itemKey = "BEG:" + gs.stringKey + ":" + std::to_string(gs.pointIds.front());
    it.kind = ReviewIssueKind::OpenBegin;
    it.title = gs.code + gs.stringNumber + " — missing END (Pt " + std::to_string(gs.pointIds.back()) + ")";
    it.reason = "String " + gs.code + gs.stringNumber + " started with BEG at Pt " +
                std::to_string(gs.pointIds.front()) + " and has " + std::to_string(gs.pointIds.size()) +
                " shot(s) with no END or CLO (last shot Pt " + std::to_string(gs.pointIds.back()) + ").";
    it.stringKey = gs.stringKey;
    it.primaryPointId = gs.pointIds.back();
    it.relatedPointIds = {gs.pointIds.front(), gs.pointIds.back()};
    const std::size_t lastIdx = gs.pointIds.size() - 1;
    if (gs.vertsXyz.size() >= (lastIdx + 1) * 3) {
      it.x = gs.vertsXyz[lastIdx * 3 + 0];
      it.y = gs.vertsXyz[lastIdx * 3 + 1];
      it.z = gs.vertsXyz[lastIdx * 3 + 2];
    }
    emit(std::move(it));
  }

  // --- 4b: Arcs fitted without PC/PT codes, and shots kept straight (issue #1864) ---
  for (const GeneratedString& gs : built.strings) {
    const std::size_t n = gs.vertexCount();
    for (const FittedCurve& curve : gs.curves) {
      const int from = gs.pointIds[curve.fromVertex];
      const int to = gs.pointIds[curve.toVertex];
      const std::string shots = std::to_string(curve.shotCount) + " shots, Pt " + std::to_string(from) + "–" +
                                std::to_string(to);
      const bool fits = curve.radius > 0.0;
      const std::string size =
          fits ? "R=" + FormatLinear(curve.radius, 2) + ", max off " + FormatLinear(curve.maxResidual, 3) : "";
      const std::string fit = fits ? "lie on a circle of radius " + FormatLinear(curve.radius, 2) +
                                         "; the farthest is " + FormatLinear(curve.maxResidual, 3) + " off it"
                                   : "no longer lie on a circle";
      FieldReviewItem it;
      it.itemKey = FittedArcItemKey(gs.code, gs.stringNumber, from, to, curve.keptStraight);
      it.kind = ReviewIssueKind::FittedArc;
      it.title = gs.code + gs.stringNumber + " — " + size + (fits && curve.keptStraight ? " " : "") +
                 (curve.keptStraight ? "(kept straight)" : "");
      it.reason = curve.keptStraight
                      ? "Kept as straight segments. The " + shots + ", " + fit + "."
                      : "Drawn as an arc without PC/PT codes. The " + shots + ", " + fit + "." +
                            (curve.shotCount == 3 ? " Three shots always fit a circle; this one is also tangent to the "
                                                    "segments beside it."
                                                  : "");
      it.stringKey = gs.stringKey;
      it.primaryPointId = from;
      for (std::size_t k = 0; k < curve.shotCount; ++k)
        it.relatedPointIds.push_back(gs.pointIds[(curve.fromVertex + k) % n]);
      const std::size_t middle = (curve.fromVertex + curve.shotCount / 2) % n;
      it.x = gs.vertsXyz[middle * 3 + 0];
      it.y = gs.vertsXyz[middle * 3 + 1];
      it.z = gs.vertsXyz[middle * 3 + 2];
      emit(std::move(it));
    }
  }

  // --- 4c: Squared buildings and out-of-tolerance corners (issue #1865) ---
  for (const GeneratedString& gs : built.strings) {
    const SquaredBuildingReport& sq = gs.buildingSquare;
    if (!sq.active) continue;
    const std::size_t n = gs.vertexCount();
    if (n < 3 || gs.vertsXyz.size() < n * 3) continue;

    std::vector<int> realIds;
    realIds.reserve(n);
    double cx = 0.0, cy = 0.0, cz = 0.0;
    for (std::size_t k = 0; k < n; ++k) {
      if (gs.pointIds[k] > 0) realIds.push_back(gs.pointIds[k]);
      cx += gs.vertsXyz[k * 3 + 0];
      cy += gs.vertsXyz[k * 3 + 1];
      cz += gs.vertsXyz[k * 3 + 2];
    }
    if (realIds.empty()) continue;
    cx /= static_cast<double>(n);
    cy /= static_cast<double>(n);
    cz /= static_cast<double>(n);

    const std::string bldgLabel = gs.code + gs.stringNumber;
    if (sq.keptUnsquared || (sq.squaredCornerCount > 0 && sq.maxMove > 1e-5)) {
      FieldReviewItem it;
      it.itemKey = SquaredBuildingItemKey(gs.code, gs.stringNumber, realIds.front(), realIds.back(), sq.keptUnsquared);
      it.kind = ReviewIssueKind::SquaredBuilding;
      if (sq.keptUnsquared) {
        it.title = bldgLabel +
                   (sq.squaredCornerCount > 0 ? " — max move " + FormatLinear(sq.maxMove, 3) + " (kept as surveyed)"
                                              : " (kept as surveyed)");
      } else {
        it.title = bldgLabel + " — max move " + FormatLinear(sq.maxMove, 3) + " (" +
                   std::to_string(sq.squaredCornerCount) + " corner" + (sq.squaredCornerCount == 1 ? "" : "s") +
                   " squared)";
      }

      std::string detail;
      if (sq.keptUnsquared) {
        detail = "Kept at raw surveyed corners. ";
        if (sq.squaredCornerCount > 0) {
          detail += "Squaring would adjust " + std::to_string(sq.squaredCornerCount) + " corner(s) (max move " +
                    FormatLinear(sq.maxMove, 3) + ", RMS " + FormatLinear(sq.rmsMove, 3) + ").";
        } else {
          detail += "No corners currently fall within squaring tolerance.";
        }
      } else {
        detail = "Squared " + std::to_string(sq.squaredCornerCount) + " corner(s) to exact 90° by least squares " +
                 "(max move " + FormatLinear(sq.maxMove, 3) + ", RMS " + FormatLinear(sq.rmsMove, 3) +
                 "; raw survey points untouched).";
        if (sq.flaggedCornerCount > 0) {
          detail += " " + std::to_string(sq.flaggedCornerCount) +
                    " corner(s) fell outside tolerance and were left unsquared.";
        }
      }

      // Per-corner residual summary.
      std::string residuals;
      for (const BuildingCornerResidual& cr : sq.corners) {
        if (cr.pointId <= 0) continue;
        if (cr.status == BuildingCornerStatus::LeftFree && cr.moveDistance <= 1e-5) continue;
        if (!residuals.empty()) residuals += ", ";
        residuals += "Pt " + std::to_string(cr.pointId) + " (";
        if (cr.status == BuildingCornerStatus::Squared) {
          residuals += FmtNum(cr.originalAngleDeg, 1) + "°, moved " + FormatLinear(cr.moveDistance, 3);
        } else if (cr.status == BuildingCornerStatus::OutOfAngleTol) {
          residuals += FmtNum(cr.originalAngleDeg, 1) + "° flagged";
        } else if (cr.status == BuildingCornerStatus::ExceededMoveCap) {
          residuals += FmtNum(cr.originalAngleDeg, 1) + "° over move cap";
        } else {
          residuals += "moved " + FormatLinear(cr.moveDistance, 3);
        }
        residuals += ")";
      }
      if (!residuals.empty()) detail += " Residuals: " + residuals + ".";

      it.reason = std::move(detail);
      it.stringKey = gs.stringKey;
      it.primaryPointId = realIds.front();
      it.relatedPointIds = realIds;
      it.x = cx;
      it.y = cy;
      it.z = cz;
      emit(std::move(it));
    }

    if (!sq.keptUnsquared) {
      for (const BuildingCornerResidual& cr : sq.corners) {
        if (cr.status != BuildingCornerStatus::OutOfAngleTol && cr.status != BuildingCornerStatus::ExceededMoveCap) {
          continue;
        }
        if (cr.pointId <= 0 || cr.vertexIndex >= n) continue;
        FieldReviewItem it;
        it.itemKey = "SQCORNER:" + gs.code + ":" + gs.stringNumber + ":" + std::to_string(cr.pointId);
        it.kind = ReviewIssueKind::OutOfSquareCorner;
        const double dev = std::fabs(cr.originalAngleDeg - 90.0);
        if (cr.status == BuildingCornerStatus::OutOfAngleTol) {
          it.title = "Pt " + std::to_string(cr.pointId) + " — " + bldgLabel + " corner " +
                     FmtNum(cr.originalAngleDeg, 1) + "° (outside ±" + FmtNum(thresholds.buildingSquareAngleDeg, 1) +
                     "°)";
          it.reason = "Building corner at Pt " + std::to_string(cr.pointId) + " measures " +
                      FmtNum(cr.originalAngleDeg, 2) + "° (" + FmtNum(dev, 2) + "° off 90°), outside the ±" +
                      FmtNum(thresholds.buildingSquareAngleDeg, 1) +
                      "° squaring tolerance. Left at its surveyed position — inspect the shot or adjust tolerances.";
        } else {
          it.title = "Pt " + std::to_string(cr.pointId) + " — " + bldgLabel + " move " +
                     FormatLinear(cr.attemptedMove, 3) + " exceeds " +
                     FormatLinear(thresholds.buildingSquareMaxMove, 3) + " limit";
          it.reason = "Building corner at Pt " + std::to_string(cr.pointId) + " measures " +
                      FmtNum(cr.originalAngleDeg, 2) + "°, but squaring would move a corner by " +
                      FormatLinear(cr.attemptedMove, 3) + " (limit " +
                      FormatLinear(thresholds.buildingSquareMaxMove, 3) +
                      "). Left unsquared rather than forced.";
        }
        it.stringKey = gs.stringKey;
        it.primaryPointId = cr.pointId;
        const std::size_t prevIdx = (cr.vertexIndex + n - 1) % n;
        const std::size_t nextIdx = (cr.vertexIndex + 1) % n;
        if (gs.pointIds[prevIdx] > 0) it.relatedPointIds.push_back(gs.pointIds[prevIdx]);
        it.relatedPointIds.push_back(cr.pointId);
        if (gs.pointIds[nextIdx] > 0) it.relatedPointIds.push_back(gs.pointIds[nextIdx]);
        it.x = gs.vertsXyz[cr.vertexIndex * 3 + 0];
        it.y = gs.vertsXyz[cr.vertexIndex * 3 + 1];
        it.z = gs.vertsXyz[cr.vertexIndex * 3 + 2];
        emit(std::move(it));
      }
    }
  }

  // --- 4d: Utility structure & gravity pipe checks (issue #1866) ---
  for (const UtilityStructure& s : built.utilityNetwork.structures) {
    for (std::size_t k = 0; k < s.inverts.size(); ++k) {
      const UtilityInvert& inv = s.inverts[k];
      if (inv.elevation <= s.rimElevation + 1e-6) continue;
      const double excess = inv.elevation - s.rimElevation;
      FieldReviewItem it;
      it.itemKey = "UTILINV:" + std::to_string(s.pointId) + ":" + std::to_string(k);
      it.kind = ReviewIssueKind::UtilityInvertAboveRim;
      const std::string invTag =
          !inv.direction.empty() ? ("INV " + inv.direction) : ("INV #" + std::to_string(k + 1));
      it.title = s.name + " (Pt " + std::to_string(s.pointId) + ") — " + invTag + " " + FmtNum(inv.elevation, 2) +
                 " above rim " + FmtNum(s.rimElevation, 2);
      it.reason = "Structure " + s.name + " has " + invTag + " at " + FmtNum(inv.elevation, 2) + ", which is " +
                  FmtNum(excess, 2) + " above its rim elevation (" + FmtNum(s.rimElevation, 2) +
                  "). Check for a transposed digit, wrong rim elevation, or negative dip.";
      it.primaryPointId = s.pointId;
      it.relatedPointIds = {s.pointId};
      it.x = s.x;
      it.y = s.y;
      it.z = s.rimElevation;
      emit(std::move(it));
    }
  }

  for (const UtilityPipe& p : built.utilityNetwork.pipes) {
    if (p.hasSlope && !p.reverseSlope && !p.flatSlope) continue;
    FieldReviewItem it;
    it.kind = ReviewIssueKind::UtilityPipeSlope;
    it.stringKey = p.pipeKey;
    it.primaryPointId = p.fromPointId;
    it.relatedPointIds = {p.fromPointId, p.toPointId};
    it.x = 0.5 * (p.fromX + p.toX);
    it.y = 0.5 * (p.fromY + p.toY);
    it.z = 0.5 * (p.startInvert + p.endInvert);
    if (!p.hasStartInvert || !p.hasEndInvert) {
      it.itemKey = "UTILNOINV:" + std::to_string(p.fromPointId) + "-" + std::to_string(p.toPointId);
      const std::string missingEnd = (!p.hasStartInvert && !p.hasEndInvert)
                                         ? (p.fromName + " and " + p.toName)
                                         : (!p.hasStartInvert ? p.fromName : p.toName);
      it.title = p.fromName + " \xE2\x86\x92 " + p.toName + " — missing invert at " + missingEnd;
      it.reason = "Pipe connects " + p.fromName + " to " + p.toName + " (" + FmtNum(p.length, 1) +
                  "), but " + missingEnd + " has no matched invert elevation so pipe slope cannot be computed.";
    } else if (!p.hasSlope) {
      it.itemKey = "UTILZERO:" + std::to_string(p.fromPointId) + "-" + std::to_string(p.toPointId);
      it.title = p.fromName + " \xE2\x86\x92 " + p.toName + " — undefined slope (zero length)";
      it.reason = "Pipe connects " + p.fromName + " (INV " + FmtNum(p.startInvert, 2) + ") to " + p.toName +
                  " (INV " + FmtNum(p.endInvert, 2) +
                  "), but both structures share identical plan coordinates (length 0.0), so grade is undefined.";
    } else if (p.reverseSlope) {
      it.itemKey = "UTILREV:" + std::to_string(p.fromPointId) + "-" + std::to_string(p.toPointId);
      it.title = p.fromName + " \xE2\x86\x92 " + p.toName + " — reverse slope (" + FmtNum(p.slopePct, 2) + "%)";
      it.reason = "Gravity pipe from " + p.fromName + " (INV " + FmtNum(p.startInvert, 2) + ") to " + p.toName +
                  " (INV " + FmtNum(p.endInvert, 2) + ") rises by " + FmtNum(p.endInvert - p.startInvert, 2) +
                  " over " + FmtNum(p.length, 1) + " (" + FmtNum(p.slopePct, 2) +
                  "% adverse grade). Check invert shots or pipe direction.";
    } else {
      it.itemKey = "UTILFLAT:" + std::to_string(p.fromPointId) + "-" + std::to_string(p.toPointId);
      it.title = p.fromName + " \xE2\x86\x92 " + p.toName + " — flat pipe (0.00%)";
      it.reason = "Pipe from " + p.fromName + " to " + p.toName + " has equal start and end inverts (" +
                  FmtNum(p.startInvert, 2) + ") over " + FmtNum(p.length, 1) + " (0.00% slope).";
    }
    emit(std::move(it));
  }

  // --- 5: Duplicate points (same ID or within plan tolerance) ---
  if (points.size() >= 2) {
    std::vector<std::size_t> byX(points.size());
    std::iota(byX.begin(), byX.end(), 0);
    std::sort(byX.begin(), byX.end(), [&](std::size_t a, std::size_t b) {
      return points[a].easting < points[b].easting;
    });

    const double tol = std::max(0.0, thresholds.duplicateTolerance);
    std::unordered_set<std::string> reportedPairs;

    for (std::size_t i = 0; i < byX.size(); ++i) {
      const SurveyPoint& pa = points[byX[i]];
      for (std::size_t j = i + 1; j < byX.size(); ++j) {
        const SurveyPoint& pb = points[byX[j]];
        if (pb.easting - pa.easting > tol) break;
        const double dist = std::hypot(pb.easting - pa.easting, pb.northing - pa.northing);
        if (dist > tol) continue;

        const int idLo = std::min(pa.id, pb.id);
        const int idHi = std::max(pa.id, pb.id);
        const std::string key = "DUP:" + std::to_string(idLo) + ":" + std::to_string(idHi);
        if (!reportedPairs.insert(key).second) continue;

        FieldReviewItem it;
        it.itemKey = key;
        it.kind = ReviewIssueKind::DuplicatePoint;
        it.title = "Pt " + std::to_string(idLo) + " & Pt " + std::to_string(idHi) + " (" + FmtNum(dist, 3) + ")";
        it.reason = "Pt " + std::to_string(pa.id) + " (Z=" + FmtNum(pa.elevation) + ") and Pt " +
                    std::to_string(pb.id) + " (Z=" + FmtNum(pb.elevation) + ") are " + FmtNum(dist, 3) +
                    " apart in plan (ΔZ=" + FmtNum(std::fabs(pa.elevation - pb.elevation)) + ").";
        it.primaryPointId = idHi;
        it.relatedPointIds = {idLo, idHi};
        it.x = pb.easting;
        it.y = pb.northing;
        it.z = pb.elevation;
        emit(std::move(it));
      }
    }
  }

  if (outDismissedCount) *outDismissedCount = dismissedCount;
  return items;
}

std::vector<FieldCodeCandidate> SuggestFieldCodeCandidates(std::string_view rawDescription,
                                                           const FieldCodeLibrary& library,
                                                           std::size_t maxResults,
                                                           const std::vector<SurveyPoint>* allPoints,
                                                           int currentPointId,
                                                           const std::map<int, std::string>* pointCodeOverrides) {
  std::vector<FieldCodeCandidate> out;
  if (library.entries.empty() || maxResults == 0) return out;

  // Gather neighbouring shot codes in ascending point ID sequence for context boosting (issue #1862).
  std::unordered_map<std::string, int> neighborCodeBoost;
  std::unordered_map<std::string, std::string> neighborStringNum;
  if (allPoints && currentPointId > 0 && !allPoints->empty()) {
    const SurveyPoint* prevPt = nullptr;
    const SurveyPoint* nextPt = nullptr;
    for (const SurveyPoint& p : *allPoints) {
      if (p.id < currentPointId) {
        if (!prevPt || p.id > prevPt->id) prevPt = &p;
      } else if (p.id > currentPointId) {
        if (!nextPt || p.id < nextPt->id) nextPt = &p;
      }
    }
    auto recordNeighbor = [&](const SurveyPoint* np) {
      if (!np) return;
      std::string_view effRaw = np->rawDescription;
      if (pointCodeOverrides) {
        if (const auto ovIt = pointCodeOverrides->find(np->id); ovIt != pointCodeOverrides->end()) {
          effRaw = ovIt->second;
        }
      }
      if (effRaw.empty()) return;
      const auto acts = ParseFieldRawDescription(effRaw, library);
      for (const ParsedCodeAction& a : acts) {
        const FieldCodeEntry* e = library.Find(a.code);
        if (!e) e = library.ResolveAlias(a.code);
        if (!e) continue;
        const std::string u = UpperAscii(e->code);
        neighborCodeBoost[u] += 36;
        if (!a.stringNumber.empty() && neighborStringNum.find(u) == neighborStringNum.end()) {
          neighborStringNum[u] = a.stringNumber;
        }
      }
    };
    recordNeighbor(prevPt);
    recordNeighbor(nextPt);
  }

  // Locate slash-separated clauses (ignoring fractions like "5/8").
  struct ClauseRange {
    std::size_t start = 0;
    std::size_t end = 0;
  };
  std::vector<ClauseRange> clauses;
  std::size_t pos = 0;
  while (pos <= rawDescription.size()) {
    std::size_t slash = std::string_view::npos;
    for (std::size_t k = pos; k < rawDescription.size(); ++k) {
      if (rawDescription[k] == '/') {
        const bool isFraction = (k > 0 && k + 1 < rawDescription.size() &&
                                 IsDigitAscii(rawDescription[k - 1]) && IsDigitAscii(rawDescription[k + 1]));
        if (!isFraction) {
          slash = k;
          break;
        }
      }
    }
    const std::size_t end = (slash == std::string_view::npos) ? rawDescription.size() : slash;
    clauses.push_back(ClauseRange{pos, end});
    if (slash == std::string_view::npos) break;
    pos = slash + 1;
  }

  // Pick the first unmatched clause (or fall back to the first non-empty clause).
  std::size_t targetTokStart = 0;
  std::size_t targetTokLen = 0;
  bool haveTargetToken = false;
  std::string queryBase;
  std::string stringNumber;
  bool looksLikeLine = false;
  bool prependToControlOnly = false;

  auto pickClause = [&](const ClauseRange& cr, bool requireUnmatched) -> bool {
    const std::vector<TokenSpan> toks = TokenizeSpan(rawDescription, cr.start, cr.end);
    if (toks.empty()) return false;
    std::size_t featureIdx = 0;
    bool sawCtrl = false;
    for (const TokenSpan& t : toks) {
      if (IsControlKeyword(t.upper, library)) sawCtrl = true;
    }
    // Skip leading prefix control tokens (e.g. "BEG EPP1", "RECT 40 BULD1") when a feature token follows.
    featureIdx = FindFeatureTokenIndex(toks, library);
    const TokenSpan& feat = toks[featureIdx];
    const bool onlyControl = (toks.size() == 1 || featureIdx == toks.size() - 1) &&
                             IsControlKeyword(feat.upper, library);
    if (onlyControl) {
      if (requireUnmatched) {
        targetTokStart = toks.front().start;
        targetTokLen = 0;
        haveTargetToken = true;
        prependToControlOnly = true;
        looksLikeLine = true;
        queryBase.clear();
        stringNumber.clear();
        return true;
      }
      return false;
    }

    const bool exactMatch = library.Find(feat.upper) != nullptr || library.ResolveAlias(feat.upper) != nullptr;
    const auto [base, num] = exactMatch
        ? std::pair<std::string, std::string>{feat.upper, std::string{}}
        : SplitBaseAndDigits(feat.upper);
    const bool matched = exactMatch || (library.Find(base) != nullptr) || (library.ResolveAlias(base) != nullptr);
    if (requireUnmatched && matched) return false;

    targetTokStart = feat.start;
    targetTokLen = feat.len;
    haveTargetToken = true;
    prependToControlOnly = false;
    queryBase = base;
    stringNumber = num;
    looksLikeLine = !num.empty() || sawCtrl;
    return true;
  };

  for (const ClauseRange& cr : clauses) {
    if (pickClause(cr, /*requireUnmatched=*/true)) break;
  }
  if (!haveTargetToken) {
    for (const ClauseRange& cr : clauses) {
      if (pickClause(cr, /*requireUnmatched=*/false)) break;
    }
  }

  auto buildSuggestedRaw = [&](const FieldCodeEntry& entry) -> std::string {
    std::string replacement = entry.code;
    if (entry.kind == FeatureKind::Line && !stringNumber.empty()) {
      replacement += stringNumber;
    }
    if (!haveTargetToken) {
      return replacement;
    }
    if (prependToControlOnly) {
      std::string s(rawDescription);
      s.insert(targetTokStart, replacement + " ");
      return s;
    }
    std::string s(rawDescription);
    s.replace(targetTokStart, targetTokLen, replacement);
    return s;
  };

  out.reserve(library.entries.size());
  for (const FieldCodeEntry& entry : library.entries) {
    if (entry.code.empty()) continue;
    const std::string upperCode = UpperAscii(entry.code);
    int score = 0;
    std::string hint;

    if (!queryBase.empty()) {
      const int dist = DamerauLevenshtein(queryBase, upperCode);
      const int maxLen = static_cast<int>(std::max(queryBase.size(), upperCode.size()));
      const int lenDiff = static_cast<int>(std::abs(static_cast<int>(queryBase.size()) - static_cast<int>(upperCode.size())));

      const bool isAdjacentTransposition = [&]() {
        if (dist != 1 || queryBase.size() < 2 || queryBase.size() != upperCode.size()) return false;
        std::string a = queryBase;
        std::string b = upperCode;
        std::sort(a.begin(), a.end());
        std::sort(b.begin(), b.end());
        return a == b;
      }();

      if (queryBase == upperCode) {
        score += 180;
        hint = "Exact code";
      } else if (queryBase.size() >= 2 && upperCode.size() >= 2) {
        if (upperCode.rfind(queryBase, 0) == 0) {
          // User typed a prefix/abbreviation of a longer library code (e.g. "TB" -> "TBC", "BLD" -> "BLDG").
          score += std::max(70, 140 - lenDiff * 12);
          hint = "Prefix match";
        } else if (queryBase.rfind(upperCode, 0) == 0) {
          // User typed extra trailing letters after a library code.
          // Classic doubled-letter typos ("EPP" -> "EP", "MHH" -> "MH") earn a strong bonus;
          // non-doubled 1-char extras ("TCB" vs "TC") get a modest bonus so exact transpositions ("TCB" -> "TBC") win.
          const bool doubledLast = (lenDiff == 1 && queryBase.back() == upperCode.back());
          if (doubledLast) {
            score += 95;
            hint = "Doubled letter";
          } else if (dist == 1) {
            score += 40;
            hint = "Prefix match";
          } else {
            score += std::max(55, 110 - lenDiff * 12);
            hint = "Prefix match";
          }
        }
      }

      // Damerau-Levenshtein similarity (handles extra/missing/swapped characters like EPP->EP, BULD->BLDG, TCB->TBC).
      const int minLen = static_cast<int>(std::min(queryBase.size(), upperCode.size()));
      const int sim = (maxLen > 0) ? ((maxLen - dist) * 100 / maxLen) : 0;
      if (isAdjacentTransposition) {
        score += 165;
        hint = "Swapped letters";
      } else if (dist == 1) {
        score += 110;
        if (hint.empty()) hint = "1-char typo";
      } else if (dist == 2 && minLen >= 3) {
        score += 65 + sim / 3;
        if (hint.empty()) hint = "Close spelling";
      } else if (sim >= 50 && minLen >= 3) {
        score += sim / 2;
        if (hint.empty()) hint = "Similar code";
      }

      // Ordered character subsequence bonus (e.g. "BULD" shares B-L-D with "BLDG").
      if (upperCode.size() >= 3 && IsSubsequence(upperCode, queryBase)) {
        score += 25;
      } else if (queryBase.size() >= 3 && IsSubsequence(queryBase, upperCode)) {
        score += 25;
      }

      // First-letter agreement is a strong surveying cue (BULD->BLDG, HYDRNT->HYD, MHH->MH).
      if (queryBase.front() == upperCode.front()) {
        score += 14;
      }

      // Full-description word matching (e.g. "CURB" -> "Top Back of Curb", "HYDRNT" -> "Fire Hydrant").
      const std::vector<std::string> descWords = SplitUpperWords(entry.fullDescription);
      int bestDescBonus = 0;
      for (const std::string& w : descWords) {
        if (w.size() < 2) continue;
        if (w == queryBase) {
          bestDescBonus = std::max(bestDescBonus, 125);
        } else if (queryBase.size() >= 3 && (w.rfind(queryBase, 0) == 0 || queryBase.rfind(w, 0) == 0)) {
          bestDescBonus = std::max(bestDescBonus, 80);
        } else if (queryBase.size() >= 3 && w.size() >= 3) {
          const int wd = DamerauLevenshtein(queryBase, w);
          const int wm = static_cast<int>(std::max(queryBase.size(), w.size()));
          if (wd == 1) {
            bestDescBonus = std::max(bestDescBonus, 90);
          } else if (wd == 2 && wm >= 5) {
            bestDescBonus = std::max(bestDescBonus, 58);
          } else if (w.find(queryBase) != std::string::npos) {
            bestDescBonus = std::max(bestDescBonus, 45);
          }
        }
      }
      if (bestDescBonus > 0) {
        score += bestDescBonus;
        if (hint.empty() || bestDescBonus >= 75) hint = "Matches description";
      }
    }

    // Context affinity: line controls or string numbers favor Line codes; bare shots slightly favor Point codes.
    if (looksLikeLine) {
      if (entry.kind == FeatureKind::Line) {
        score += 24;
        if (hint.empty()) hint = "Line feature";
      }
    } else if (!queryBase.empty() && entry.kind == FeatureKind::Point) {
      score += 4;
    }

    // Sequence-neighbour context boost (issue #1862): shots immediately before/after on the same string.
    if (const auto nbIt = neighborCodeBoost.find(upperCode); nbIt != neighborCodeBoost.end()) {
      int bonus = nbIt->second;
      if (!stringNumber.empty()) {
        if (const auto nsIt = neighborStringNum.find(upperCode);
            nsIt != neighborStringNum.end() && nsIt->second == stringNumber) {
          bonus += 24;
        }
      }
      score += bonus;
      if (bonus >= 60 || hint.empty()) hint = "Matches neighbouring shots";
    }

    FieldCodeCandidate cand;
    cand.code = entry.code;
    cand.fullDescription = entry.fullDescription;
    cand.layer = entry.layer.empty() ? "0" : entry.layer;
    cand.color = entry.color;
    cand.kind = entry.kind;
    cand.suggestedRaw = buildSuggestedRaw(entry);
    cand.score = score;
    cand.matchHint = hint.empty() ? (entry.kind == FeatureKind::Line ? "Line code" : "Point code") : hint;
    out.push_back(std::move(cand));
  }

  std::stable_sort(out.begin(), out.end(), [](const FieldCodeCandidate& a, const FieldCodeCandidate& b) {
    if (a.score != b.score) return a.score > b.score;
    return UpperAscii(a.code) < UpperAscii(b.code);
  });

  if (out.size() > maxResults) {
    out.resize(maxResults);
  }
  return out;
}

std::string ExtractUnmatchedBaseCode(std::string_view rawDescription, const FieldCodeLibrary& library) {
  std::size_t pos = 0;
  while (pos <= rawDescription.size()) {
    std::size_t slash = std::string_view::npos;
    for (std::size_t k = pos; k < rawDescription.size(); ++k) {
      if (rawDescription[k] == '/') {
        const bool isFraction = (k > 0 && k + 1 < rawDescription.size() &&
                                 IsDigitAscii(rawDescription[k - 1]) && IsDigitAscii(rawDescription[k + 1]));
        if (!isFraction) { slash = k; break; }
      }
    }
    const std::size_t end = (slash == std::string_view::npos) ? rawDescription.size() : slash;
    const std::vector<TokenSpan> toks = TokenizeSpan(rawDescription, pos, end);
    if (!toks.empty()) {
      const std::size_t featureIdx = FindFeatureTokenIndex(toks, library);
      const TokenSpan& feat = toks[featureIdx];
      const bool onlyControl = (toks.size() == 1 || featureIdx == toks.size() - 1) &&
                               IsControlKeyword(feat.upper, library);
      if (!onlyControl) {
        const bool exactMatch = library.Find(feat.upper) != nullptr || library.ResolveAlias(feat.upper) != nullptr;
        const auto [base, num] = exactMatch
            ? std::pair<std::string, std::string>{feat.upper, std::string{}}
            : SplitBaseAndDigits(feat.upper);
        const bool matched = exactMatch || (library.Find(base) != nullptr) || (library.ResolveAlias(base) != nullptr);
        if (!matched && !base.empty()) return base;
      }
    }
    if (slash == std::string_view::npos) break;
    pos = slash + 1;
  }
  return {};
}

std::optional<std::pair<std::string, std::string>> InferTypoMappingFromEdit(
    std::string_view oldRaw, std::string_view newRaw, const FieldCodeLibrary& library) {
  auto extractClauseBases = [&](std::string_view raw) {
    struct ClauseInfo {
      std::string base;
      const FieldCodeEntry* resolved = nullptr;
    };
    std::vector<ClauseInfo> clauses;
    std::size_t pos = 0;
    while (pos <= raw.size()) {
      std::size_t slash = std::string_view::npos;
      for (std::size_t k = pos; k < raw.size(); ++k) {
        if (raw[k] == '/') {
          const bool isFraction = (k > 0 && k + 1 < raw.size() &&
                                   IsDigitAscii(raw[k - 1]) && IsDigitAscii(raw[k + 1]));
          if (!isFraction) { slash = k; break; }
        }
      }
      const std::size_t end = (slash == std::string_view::npos) ? raw.size() : slash;
      const std::vector<TokenSpan> toks = TokenizeSpan(raw, pos, end);
      ClauseInfo ci;
      if (!toks.empty()) {
        const std::size_t featureIdx = FindFeatureTokenIndex(toks, library);
        const TokenSpan& feat = toks[featureIdx];
        const bool onlyControl = (toks.size() == 1 || featureIdx == toks.size() - 1) &&
                                 IsControlKeyword(feat.upper, library);
        if (!onlyControl) {
          const FieldCodeEntry* exact = library.Find(feat.upper);
          if (!exact) exact = library.ResolveAlias(feat.upper);
          if (exact) {
            ci.base = feat.upper;
            ci.resolved = exact;
          } else {
            const auto [base, num] = SplitBaseAndDigits(feat.upper);
            ci.base = base;
            ci.resolved = library.Find(base);
            if (!ci.resolved) ci.resolved = library.ResolveAlias(base);
          }
        }
      }
      clauses.push_back(std::move(ci));
      if (slash == std::string_view::npos) break;
      pos = slash + 1;
    }
    return clauses;
  };

  const auto oldClauses = extractClauseBases(oldRaw);
  const auto newClauses = extractClauseBases(newRaw);
  if (oldClauses.size() != newClauses.size()) return std::nullopt;

  for (std::size_t i = 0; i < oldClauses.size(); ++i) {
    const auto& oc = oldClauses[i];
    const auto& nc = newClauses[i];
    if (oc.resolved == nullptr && !oc.base.empty() && nc.resolved != nullptr) {
      const std::string target = UpperAscii(nc.resolved->code);
      if (!CodeEqualsIgnoreCase(oc.base, target)) {
        return std::make_pair(oc.base, target);
      }
    }
  }
  return std::nullopt;
}

std::string ReplaceBaseCodeInRaw(std::string_view rawDescription, std::string_view fromBaseCode,
                                 std::string_view toCode, const FieldCodeLibrary& library) {
  const std::string fromUpper = UpperAscii(fromBaseCode);
  const std::string toUpper = UpperAscii(toCode);
  if (fromUpper.empty() || toUpper.empty() || rawDescription.empty()) return {};

  const FieldCodeEntry* targetEntry = library.Find(toUpper);
  const bool targetIsLine = !targetEntry || targetEntry->kind == FeatureKind::Line;
  const std::string canonTarget = targetEntry ? targetEntry->code : toUpper;

  struct Edit {
    std::size_t start = 0;
    std::size_t len = 0;
    std::string replacement;
  };
  std::vector<Edit> edits;

  std::size_t pos = 0;
  while (pos <= rawDescription.size()) {
    std::size_t slash = std::string_view::npos;
    for (std::size_t k = pos; k < rawDescription.size(); ++k) {
      if (rawDescription[k] == '/') {
        const bool isFraction = (k > 0 && k + 1 < rawDescription.size() &&
                                 IsDigitAscii(rawDescription[k - 1]) && IsDigitAscii(rawDescription[k + 1]));
        if (!isFraction) { slash = k; break; }
      }
    }
    const std::size_t end = (slash == std::string_view::npos) ? rawDescription.size() : slash;
    const std::vector<TokenSpan> toks = TokenizeSpan(rawDescription, pos, end);
    if (!toks.empty()) {
      const std::size_t featureIdx = FindFeatureTokenIndex(toks, library);
      const TokenSpan& feat = toks[featureIdx];
      const bool onlyControl = (toks.size() == 1 || featureIdx == toks.size() - 1) &&
                               IsControlKeyword(feat.upper, library);
      if (!onlyControl) {
        const bool exactCode = (feat.upper == fromUpper) ||
                               (library.Find(feat.upper) != nullptr) ||
                               (library.ResolveAlias(feat.upper) != nullptr);
        const auto [base, num] = exactCode
            ? std::pair<std::string, std::string>{feat.upper, std::string{}}
            : SplitBaseAndDigits(feat.upper);
        if (base == fromUpper) {
          std::string rep = canonTarget;
          if (targetIsLine && !num.empty()) rep += num;
          edits.push_back(Edit{feat.start, feat.len, std::move(rep)});
        }
      }
    }
    if (slash == std::string_view::npos) break;
    pos = slash + 1;
  }

  if (edits.empty()) return {};
  std::string result(rawDescription);
  for (auto it = edits.rbegin(); it != edits.rend(); ++it) {
    result.replace(it->start, it->len, it->replacement);
  }
  return result;
}

std::vector<FieldReviewResolution> SuggestFieldReviewResolutions(
    const FieldReviewItem& item, const std::vector<SurveyPoint>& points, const FieldCodeLibrary& library,
    const FieldToFinishResult& built, const std::map<int, std::string>* pointCodeOverrides) {
  std::vector<FieldReviewResolution> out;

  auto findPt = [&](int id) -> const SurveyPoint* {
    if (id <= 0) return nullptr;
    for (const SurveyPoint& p : points) {
      if (p.id == id) return &p;
    }
    return nullptr;
  };

  auto effectiveCode = [&](const SurveyPoint& p) -> const std::string& {
    if (pointCodeOverrides) {
      const auto it = pointCodeOverrides->find(p.id);
      if (it != pointCodeOverrides->end()) return it->second;
    }
    return p.rawDescription;
  };

  auto findString = [&](std::string_view key) -> const GeneratedString* {
    if (key.empty()) return nullptr;
    for (const GeneratedString& gs : built.allStrings) {
      if (gs.stringKey == key) return &gs;
    }
    return nullptr;
  };

  auto nextUnusedStringNumber = [&](std::string_view code) -> std::string {
    int maxNum = 0;
    for (const GeneratedString& gs : built.allStrings) {
      if (!CodeEqualsIgnoreCase(gs.code, code)) continue;
      if (gs.stringNumber.empty()) {
        maxNum = std::max(maxNum, 1);
      } else {
        int v = 0;
        bool digits = true;
        for (char c : gs.stringNumber) {
          if (!IsDigitAscii(c)) { digits = false; break; }
          v = v * 10 + (c - '0');
        }
        if (digits) maxNum = std::max(maxNum, v);
      }
    }
    return std::to_string(maxNum + 1);
  };

  auto turnAngleDeg = [](const SurveyPoint* a, const SurveyPoint* b, const SurveyPoint* c) -> double {
    if (!a || !b || !c) return 0.0;
    const double dx1 = b->easting - a->easting;
    const double dy1 = b->northing - a->northing;
    const double dx2 = c->easting - b->easting;
    const double dy2 = c->northing - b->northing;
    const double l1 = std::hypot(dx1, dy1);
    const double l2 = std::hypot(dx2, dy2);
    if (l1 <= 1e-6 || l2 <= 1e-6) return 0.0;
    const double cosT = std::clamp((dx1 * dx2 + dy1 * dy2) / (l1 * l2), -1.0, 1.0);
    return std::acos(cosT) * kRadToDeg;
  };

  auto fallbackSpotCode = [&]() -> std::string {
    if (library.Find("SPOT")) return "SPOT";
    if (library.Find("EG")) return "EG";
    if (library.Find("GS")) return "GS";
    return {};
  };

  auto fallbackGroundCode = [&]() -> std::string {
    if (library.Find("EG")) return "EG";
    if (library.Find("GS")) return "GS";
    if (library.Find("SPOT")) return "SPOT";
    return {};
  };

  auto stripToken = [](std::string_view raw, std::string_view tokenUpper) -> std::string {
    const std::vector<TokenSpan> toks = TokenizeSpan(raw, 0, raw.size());
    std::string rebuilt;
    for (const TokenSpan& t : toks) {
      if (t.upper == tokenUpper) continue;
      if (!rebuilt.empty()) rebuilt.push_back(' ');
      rebuilt.append(raw.substr(t.start, t.len));
    }
    return rebuilt;
  };

  switch (item.kind) {
  case ReviewIssueKind::UnknownCode:
    // Handled by the dedicated Suggested codes fuzzy list.
    break;

  case ReviewIssueKind::AutoMappedCode: {
    if (!item.stringKey.empty()) {
      FieldReviewResolution r;
      r.action = ReviewResolutionAction::ForgetAlias;
      r.pointIdA = item.primaryPointId;
      r.newRawCode = item.stringKey;  // fromCode
      r.label = "Forget remembered mapping (\"" + item.stringKey + "\")";
      r.detail = "Removes \"" + item.stringKey + "\" from remembered typo fixes and flags matching shots for review.";
      out.push_back(std::move(r));
    }
    break;
  }

  case ReviewIssueKind::FittedArc: {
    const GeneratedString* gs = findString(item.stringKey);
    if (!gs) break;
    for (const FittedCurve& curve : gs->curves) {
      FieldReviewResolution r;
      r.pointIdA = gs->pointIds[curve.fromVertex];
      r.pointIdB = gs->pointIds[curve.toVertex];
      if (item.itemKey != FittedArcItemKey(gs->code, gs->stringNumber, r.pointIdA, r.pointIdB, curve.keptStraight))
        continue;
      r.stringKey = gs->stringKey;
      r.itemKey = item.itemKey;
      for (std::size_t k = 0; k < curve.shotCount; ++k)
        r.pointIds.push_back(gs->pointIds[(curve.fromVertex + k) % gs->pointIds.size()]);
      if (curve.fromVertex == curve.toVertex) r.pointIds.push_back(r.pointIdA);
      if (curve.keptStraight) {
        r.action = ReviewResolutionAction::RestoreArc;
        r.label = curve.radius > 0.0 ? "Draw the arc again (R=" + FormatLinear(curve.radius, 2) + ")"
                                     : "Stop keeping these shots straight";
        r.detail = "These shots are drawn as an arc again when they lie on a circle.";
        out.push_back(std::move(r));
        break;
      }
      r.action = ReviewResolutionAction::AcceptArc;
      r.recommended = true;
      r.label = "Accept arc (R=" + FormatLinear(curve.radius, 2) + ")";
      r.detail = "Keeps the arc and removes it from this list.";
      out.push_back(r);
      r.action = ReviewResolutionAction::KeepStraight;
      r.recommended = false;
      r.label = "Keep straight segments";
      r.detail = "Draws these shots as straight segments, also after later rebuilds.";
      out.push_back(std::move(r));
      break;
    }
    break;
  }

  case ReviewIssueKind::SquaredBuilding: {
    const GeneratedString* gs = findString(item.stringKey);
    if (!gs || !gs->buildingSquare.active) break;
    std::vector<int> realIds;
    for (int id : gs->pointIds) {
      if (id > 0) realIds.push_back(id);
    }
    if (realIds.size() < 2) break;
    const SquaredBuildingReport& sq = gs->buildingSquare;
    if (item.itemKey !=
        SquaredBuildingItemKey(gs->code, gs->stringNumber, realIds.front(), realIds.back(), sq.keptUnsquared)) {
      break;
    }

    FieldReviewResolution r;
    r.stringKey = gs->stringKey;
    r.itemKey = item.itemKey;
    r.pointIdA = realIds.front();
    r.pointIdB = realIds.back();
    r.pointIds = realIds;
    if (sq.keptUnsquared) {
      r.action = ReviewResolutionAction::RestoreSquaring;
      r.label = sq.squaredCornerCount > 0
                    ? "Square building corners again (max move " + FormatLinear(sq.maxMove, 3) + ")"
                    : "Stop keeping this building unsquared";
      r.detail = "Re-enables least-squares 90° squaring for this building on rebuild.";
      out.push_back(std::move(r));
    } else {
      r.action = ReviewResolutionAction::AcceptSquaredBuilding;
      r.recommended = true;
      r.label = "Accept squared building (max move " + FormatLinear(sq.maxMove, 3) + ")";
      r.detail = "Keeps the squared building and removes it from this list.";
      out.push_back(r);
      r.action = ReviewResolutionAction::KeepUnsquared;
      r.recommended = false;
      r.label = "Keep as surveyed";
      r.detail = "Leaves this building's corners at their raw surveyed coordinates, also after later rebuilds.";
      out.push_back(std::move(r));
    }
    break;
  }

  case ReviewIssueKind::OutOfSquareCorner:
    // Out-of-tolerance corners are flagged for inspection, never forced.
    break;

  case ReviewIssueKind::UtilityInvertAboveRim:
    break;

  case ReviewIssueKind::UtilityPipeSlope: {
    for (const UtilityPipe& p : built.utilityNetwork.pipes) {
      if (p.pipeKey != item.stringKey) continue;
      if (p.reverseSlope && p.manualLink) {
        FieldReviewResolution r;
        r.action = ReviewResolutionAction::FlipManualUtilityPipe;
        r.pointIdA = p.fromPointId;
        r.pointIdB = p.toPointId;
        r.stringKey = p.pipeKey;
        r.recommended = true;
        r.label = "Reverse pipe direction (" + p.toName + " \xE2\x86\x92 " + p.fromName + ")";
        r.detail = "Flips the manual F2FCONNECTPIPE link so flow runs downhill from " + p.toName + " to " +
                   p.fromName + ".";
        out.push_back(std::move(r));
      }
      break;
    }
    break;
  }

  case ReviewIssueKind::ZigZag: {
    const GeneratedString* gs = findString(item.stringKey);
    const SurveyPoint* curPt = findPt(item.primaryPointId);
    if (gs && curPt) {
      std::size_t idx = gs->pointIds.size();
      for (std::size_t i = 0; i < gs->pointIds.size(); ++i) {
        if (gs->pointIds[i] == item.primaryPointId) { idx = i; break; }
      }
      if (idx < gs->pointIds.size()) {
        // Test whether swapping an adjacent out-of-order pair (idx, idx+1) or (idx-1, idx) eliminates the zig-zag.
        auto evalSwap = [&](std::size_t a, std::size_t b) -> double {
          std::vector<int> ids = gs->pointIds;
          std::swap(ids[a], ids[b]);
          double worst = 0.0;
          const std::size_t lo = (a > 0) ? (a - 1) : 0;
          const std::size_t hi = std::min(ids.size() - 1, b + 1);
          for (std::size_t k = std::max<std::size_t>(1, lo); k + 1 <= hi; ++k) {
            worst = std::max(worst, turnAngleDeg(findPt(ids[k - 1]), findPt(ids[k]), findPt(ids[k + 1])));
          }
          return worst;
        };

        double curWorst = 0.0;
        if (idx > 0 && idx + 1 < gs->pointIds.size()) {
          curWorst = turnAngleDeg(findPt(gs->pointIds[idx - 1]), findPt(gs->pointIds[idx]),
                                  findPt(gs->pointIds[idx + 1]));
        }

        int bestSwapA = 0, bestSwapB = 0;
        double bestSwapAngle = curWorst;
        if (idx + 1 < gs->pointIds.size()) {
          const double w = evalSwap(idx, idx + 1);
          if (w + 30.0 < bestSwapAngle) {
            bestSwapAngle = w;
            bestSwapA = gs->pointIds[idx];
            bestSwapB = gs->pointIds[idx + 1];
          }
        }
        if (idx > 0) {
          const double w = evalSwap(idx - 1, idx);
          if (w + 30.0 < bestSwapAngle) {
            bestSwapAngle = w;
            bestSwapA = gs->pointIds[idx - 1];
            bestSwapB = gs->pointIds[idx];
          }
        }

        if (bestSwapA > 0 && bestSwapB > 0) {
          FieldReviewResolution r;
          r.action = ReviewResolutionAction::SwapPointIds;
          r.pointIdA = bestSwapA;
          r.pointIdB = bestSwapB;
          r.recommended = true;
          r.label = "Swap Pt " + std::to_string(bestSwapA) + " \xE2\x86\x94 Pt " + std::to_string(bestSwapB);
          r.detail = "Fixes out-of-sequence shots on " + gs->code + gs->stringNumber + " (reduces turn from " +
                     FmtNum(curWorst, 0) + "\xC2\xB0 to " + FmtNum(bestSwapAngle, 0) + "\xC2\xB0).";
          out.push_back(std::move(r));
        }

        // Option: split into a new string starting at this shot.
        const std::string nextNum = nextUnusedStringNumber(gs->code);
        {
          FieldReviewResolution r;
          r.action = ReviewResolutionAction::SetRawCode;
          r.pointIdA = curPt->id;
          r.newRawCode = gs->code + nextNum + " BEG";
          r.label = "Start new string \"" + r.newRawCode + "\" at Pt " + std::to_string(curPt->id);
          r.detail = "Splits Pt " + std::to_string(curPt->id) + " onto its own " + gs->code + nextNum + " string.";
          out.push_back(std::move(r));
        }

        // Option: drop this shot from the line string into a ground/spot shot.
        const std::string gnd = fallbackGroundCode();
        if (!gnd.empty()) {
          FieldReviewResolution r;
          r.action = ReviewResolutionAction::SetRawCode;
          r.pointIdA = curPt->id;
          r.newRawCode = gnd;
          r.label = "Remove Pt " + std::to_string(curPt->id) + " from string (set to \"" + gnd + "\")";
          r.detail = "Keeps the shot elevation as a ground point without pulling " + gs->code + gs->stringNumber + ".";
          out.push_back(std::move(r));
        }
      }
    }
    break;
  }

  case ReviewIssueKind::RodHeightBust: {
    const SurveyPoint* curPt = findPt(item.primaryPointId);
    if (curPt) {
      if (item.hasExpectedZ && std::isfinite(item.expectedZ)) {
        const double delta = curPt->elevation - item.expectedZ;
        const std::string sign = delta >= 0.0 ? "+" : "";
        FieldReviewResolution r;
        r.action = ReviewResolutionAction::SetElevation;
        r.pointIdA = curPt->id;
        r.newElevation = item.expectedZ;
        r.recommended = true;
        r.label = "Interpolate Pt " + std::to_string(curPt->id) + " Z \xE2\x86\x92 " + FmtNum(item.expectedZ, 2);
        r.detail = "Matches straight grade between neighbouring shots (removes " + sign + FmtNum(delta, 2) + " bust).";
        out.push_back(std::move(r));

        // If the jump is close to a clean 0.5-unit prism-pole step (e.g. 5.00 or -4.50) and differs slightly from zInterp.
        const double snappedStep = std::round(delta * 2.0) * 0.5;
        if (std::fabs(snappedStep) >= 0.5 && std::fabs(delta - snappedStep) <= 0.15 &&
            std::fabs((curPt->elevation - snappedStep) - item.expectedZ) > 0.01) {
          FieldReviewResolution rod;
          rod.action = ReviewResolutionAction::SetElevation;
          rod.pointIdA = curPt->id;
          rod.newElevation = curPt->elevation - snappedStep;
          const std::string stepSign = snappedStep >= 0.0 ? "-" : "+";
          rod.label = "Adjust rod height (" + stepSign + FmtNum(std::fabs(snappedStep), 2) +
                      ") \xE2\x86\x92 " + FmtNum(rod.newElevation, 2);
          rod.detail = "Corrects a likely " + FmtNum(std::fabs(snappedStep), 2) + " rod-height entry mistake.";
          out.push_back(std::move(rod));
        }
      }
      const std::string spot = fallbackSpotCode();
      if (!spot.empty()) {
        FieldReviewResolution r;
        r.action = ReviewResolutionAction::SetRawCode;
        r.pointIdA = curPt->id;
        r.newRawCode = spot;
        r.label = "Exclude Pt " + std::to_string(curPt->id) + " from breakline (set to \"" + spot + "\")";
        r.detail = "Keeps the shot record without spiking the 3D linework or TIN breakline.";
        out.push_back(std::move(r));
      }
    }
    break;
  }

  case ReviewIssueKind::OpenBegin: {
    const GeneratedString* gs = findString(item.stringKey);
    const SurveyPoint* lastPt = findPt(item.primaryPointId);
    if (gs && lastPt) {
      const std::string& lastCode = effectiveCode(*lastPt);
      {
        FieldReviewResolution r;
        r.action = ReviewResolutionAction::SetRawCode;
        r.pointIdA = lastPt->id;
        r.newRawCode = lastCode + " END";
        r.recommended = true;
        r.label = "Append END to Pt " + std::to_string(lastPt->id) + " (\"" + r.newRawCode + "\")";
        r.detail = "Cleanly terminates open string " + gs->code + gs->stringNumber + " at its last shot.";
        out.push_back(std::move(r));
      }
      if (gs->pointIds.size() >= 3) {
        FieldReviewResolution r;
        r.action = ReviewResolutionAction::SetRawCode;
        r.pointIdA = lastPt->id;
        r.newRawCode = lastCode + " CLO";
        r.label = "Close loop with CLO on Pt " + std::to_string(lastPt->id) + " (\"" + r.newRawCode + "\")";
        r.detail = "Closes " + gs->code + gs->stringNumber + " back to its start shot Pt " +
                   std::to_string(gs->pointIds.front()) + ".";
        out.push_back(std::move(r));
      }
      if (!gs->pointIds.empty()) {
        if (const SurveyPoint* firstPt = findPt(gs->pointIds.front())) {
          const std::string& firstCode = effectiveCode(*firstPt);
          const std::string stripped = stripToken(firstCode, "BEG");
          if (!stripped.empty() && stripped != firstCode) {
            FieldReviewResolution r;
            r.action = ReviewResolutionAction::SetRawCode;
            r.pointIdA = firstPt->id;
            r.newRawCode = stripped;
            r.label = "Remove BEG from start shot Pt " + std::to_string(firstPt->id);
            r.detail = "Changes Pt " + std::to_string(firstPt->id) + " to \"" + stripped + "\".";
            out.push_back(std::move(r));
          }
        }
      }
    }
    break;
  }

  case ReviewIssueKind::CrossingBreaklines: {
    // relatedPointIds carries {s1.ptA, s1.ptB, s2.ptA, s2.ptB} from the two crossing segments.
    if (item.relatedPointIds.size() >= 4) {
      const int p1a = item.relatedPointIds[0];
      const int p1b = item.relatedPointIds[1];
      const int p2a = item.relatedPointIds[2];
      const int p2b = item.relatedPointIds[3];

      auto findStringContainingEdge = [&](int a, int b) -> const GeneratedString* {
        for (const GeneratedString& gs : built.strings) {
          for (std::size_t k = 0; k + 1 < gs.pointIds.size(); ++k) {
            if ((gs.pointIds[k] == a && gs.pointIds[k + 1] == b) ||
                (gs.pointIds[k] == b && gs.pointIds[k + 1] == a)) {
              return &gs;
            }
          }
        }
        return nullptr;
      };

      const GeneratedString* gs1 = findStringContainingEdge(p1a, p1b);
      const GeneratedString* gs2 = findStringContainingEdge(p2a, p2b);
      const std::string spot = fallbackSpotCode();

      auto maybeAddTrim = [&](const GeneratedString* gs, int a, int b) {
        if (!gs || gs->closed || gs->pointIds.size() < 3 || spot.empty()) return;
        if (gs->pointIds.back() == b && gs->pointIds[gs->pointIds.size() - 2] == a) {
          FieldReviewResolution r;
          r.action = ReviewResolutionAction::TrimStringEnd;
          r.pointIdA = a;
          r.pointIdB = b;
          r.newRawCode = spot;
          r.recommended = out.empty();
          r.label = "Trim " + gs->code + gs->stringNumber + " before crossing (end at Pt " + std::to_string(a) + ")";
          r.detail = "Moves END to Pt " + std::to_string(a) + " and changes overshooting shot Pt " +
                     std::to_string(b) + " to \"" + spot + "\".";
          out.push_back(std::move(r));
        }
      };

      // Check both strings for a terminal overshooting segment (prefer non-closed open string like DITCH1).
      maybeAddTrim(gs2, p2a, p2b);
      maybeAddTrim(gs1, p1a, p1b);

      // Compute exact crossing elevations on each segment so the user can match either breakline to the other.
      const SurveyPoint* sp1a = findPt(p1a);
      const SurveyPoint* sp1b = findPt(p1b);
      const SurveyPoint* sp2a = findPt(p2a);
      const SurveyPoint* sp2b = findPt(p2b);
      if (sp1a && sp1b && sp2a && sp2b) {
        auto interpAtCross = [&](const SurveyPoint* a, const SurveyPoint* b) -> double {
          const double len = std::hypot(b->easting - a->easting, b->northing - a->northing);
          const double da = std::hypot(item.x - a->easting, item.y - a->northing);
          const double t = len > 1e-9 ? std::clamp(da / len, 0.0, 1.0) : 0.5;
          return a->elevation + t * (b->elevation - a->elevation);
        };
        const double z1 = interpAtCross(sp1a, sp1b);
        const double z2 = interpAtCross(sp2a, sp2b);

        const auto nearerToCross = [&](const SurveyPoint* a, const SurveyPoint* b) -> const SurveyPoint* {
          const double da = std::hypot(item.x - a->easting, item.y - a->northing);
          const double db = std::hypot(item.x - b->easting, item.y - b->northing);
          return da <= db ? a : b;
        };
        const SurveyPoint* near2 = nearerToCross(sp2a, sp2b);
        const SurveyPoint* near1 = nearerToCross(sp1a, sp1b);
        {
          FieldReviewResolution r;
          r.action = ReviewResolutionAction::SetElevation;
          r.pointIdA = near2->id;
          r.newElevation = z1;
          if (out.empty()) r.recommended = true;
          r.label = "Match crossing Z on Pt " + std::to_string(near2->id) + " \xE2\x86\x92 " + FmtNum(z1, 2);
          r.detail = "Adjusts Pt " + std::to_string(near2->id) + " to match the crossing elevation (" +
                     FmtNum(z1, 2) + ").";
          out.push_back(std::move(r));
        }
        {
          FieldReviewResolution r;
          r.action = ReviewResolutionAction::SetElevation;
          r.pointIdA = near1->id;
          r.newElevation = z2;
          r.label = "Match crossing Z on Pt " + std::to_string(near1->id) + " \xE2\x86\x92 " + FmtNum(z2, 2);
          r.detail = "Adjusts Pt " + std::to_string(near1->id) + " to match the crossing elevation (" +
                     FmtNum(z2, 2) + ").";
          out.push_back(std::move(r));
        }
      }
    }
    break;
  }

  case ReviewIssueKind::DuplicatePoint: {
    if (item.relatedPointIds.size() >= 2) {
      const int idLo = item.relatedPointIds[0];
      const int idHi = item.relatedPointIds[1];
      const SurveyPoint* pLo = findPt(idLo);
      const SurveyPoint* pHi = findPt(idHi);
      if (pLo && pHi) {
        auto isGenericGround = [](const SurveyPoint& p) {
          const std::string u = UpperAscii(p.rawDescription);
          return u.empty() || u == "EG" || u == "GS" || u == "NG";
        };
        // Prefer keeping a specific feature shot over a generic ground shot, otherwise keep the earlier point ID.
        const bool preferHi = isGenericGround(*pLo) && !isGenericGround(*pHi);
        const SurveyPoint* keepPt = preferHi ? pHi : pLo;
        const SurveyPoint* dropPt = preferHi ? pLo : pHi;

        {
          FieldReviewResolution r;
          r.action = ReviewResolutionAction::DeletePoint;
          r.pointIdA = dropPt->id;
          r.recommended = true;
          r.label = "Keep Pt " + std::to_string(keepPt->id) + " (" + keepPt->rawDescription +
                    "), delete Pt " + std::to_string(dropPt->id);
          r.detail = "Deletes duplicate shot Pt " + std::to_string(dropPt->id) + " (\"" + dropPt->rawDescription +
                     "\") and retains Pt " + std::to_string(keepPt->id) + ".";
          out.push_back(std::move(r));
        }
        {
          FieldReviewResolution r;
          r.action = ReviewResolutionAction::AverageAndMerge;
          r.pointIdA = keepPt->id;
          r.pointIdB = dropPt->id;
          r.label = "Average N/E/Z into Pt " + std::to_string(keepPt->id) + " & delete Pt " +
                    std::to_string(dropPt->id);
          r.detail = "Means both check-shot coordinates (Z \xE2\x86\x92 " +
                     FmtNum(0.5 * (keepPt->elevation + dropPt->elevation), 2) + ") into Pt " +
                     std::to_string(keepPt->id) + ".";
          out.push_back(std::move(r));
        }
        {
          FieldReviewResolution r;
          r.action = ReviewResolutionAction::DeletePoint;
          r.pointIdA = keepPt->id;
          r.label = "Keep Pt " + std::to_string(dropPt->id) + " (" + dropPt->rawDescription +
                    "), delete Pt " + std::to_string(keepPt->id);
          r.detail = "Deletes Pt " + std::to_string(keepPt->id) + " and retains Pt " + std::to_string(dropPt->id) + ".";
          out.push_back(std::move(r));
        }
      }
    }
    break;
  }

  case ReviewIssueKind::SurfaceSpike: {
    const SurveyPoint* curPt = findPt(item.primaryPointId);
    if (curPt) {
      if (item.hasExpectedZ && std::isfinite(item.expectedZ)) {
        FieldReviewResolution r;
        r.action = ReviewResolutionAction::SetElevation;
        r.pointIdA = curPt->id;
        r.newElevation = item.expectedZ;
        r.recommended = true;
        r.label = "Set Pt " + std::to_string(curPt->id) + " Z to surrounding TIN (\xE2\x86\x92 " +
                  FmtNum(item.expectedZ, 2) + ")";
        r.detail = "Replaces spike elevation " + FmtNum(curPt->elevation, 2) +
                   " with the median elevation of surrounding TIN vertices (" + FmtNum(item.expectedZ, 2) + ").";
        out.push_back(std::move(r));
      }
      const std::string spot = fallbackSpotCode();
      if (!spot.empty() && !CodeEqualsIgnoreCase(curPt->rawDescription, spot)) {
        FieldReviewResolution r;
        r.action = ReviewResolutionAction::SetRawCode;
        r.pointIdA = curPt->id;
        r.newRawCode = spot;
        r.label = "Exclude Pt " + std::to_string(curPt->id) + " from ground surface (set to \"" + spot + "\")";
        r.detail = "Keeps the point record while removing it from live Field-to-Finish ground points.";
        out.push_back(std::move(r));
      }
      {
        FieldReviewResolution r;
        r.action = ReviewResolutionAction::DeletePoint;
        r.pointIdA = curPt->id;
        r.label = "Delete spike shot Pt " + std::to_string(curPt->id);
        r.detail = "Removes erroneous spike shot Pt " + std::to_string(curPt->id) + " from the drawing.";
        out.push_back(std::move(r));
      }
    }
    break;
  }
  }

  return out;
}

}  // namespace GoSurvey::Survey::f2f

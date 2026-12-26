#include <GoSurvey/Survey/FieldReview.hpp>

#include <GoSurvey/Core/Units.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numeric>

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
  if (upper == "BEG" || upper == "END" || upper == "CLO" || upper == "CLS" || upper == "PC" || upper == "PT") {
    return true;
  }
  if ((upper == "B" || upper == "E" || upper == "C") && !library.Find(upper)) return true;
  return false;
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
  return t;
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

    if (is3d && maxJump > 0.0) {
      // Interior shots: compare against interpolated chord Z and both adjacent shots.
      for (std::size_t k = 1; k + 1 < n; ++k) {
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
          emit(std::move(it));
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
          emit(std::move(it));
        }
      }
    }

    // Zig-zag / out-of-sequence check on interior vertices.
    if (maxTurnDeg > 0.0 && maxTurnDeg < 180.0 && n >= 3) {
      for (std::size_t k = 1; k + 1 < n; ++k) {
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
        if (a.ptA == b.ptA || a.ptA == b.ptB || a.ptB == b.ptA || a.ptB == b.ptB) continue;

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
                                                           std::size_t maxResults) {
  std::vector<FieldCodeCandidate> out;
  if (library.entries.empty() || maxResults == 0) return out;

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
    // Skip leading prefix control tokens (e.g. "BEG EPP1") when a feature token follows.
    while (featureIdx + 1 < toks.size() && IsControlKeyword(toks[featureIdx].upper, library)) {
      ++featureIdx;
    }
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

    const auto [base, num] = SplitBaseAndDigits(feat.upper);
    const bool matched = (library.Find(feat.upper) != nullptr) || (library.Find(base) != nullptr);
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

      if (queryBase == upperCode) {
        score += 180;
        hint = "Exact code";
      } else if (queryBase.size() >= 2 && upperCode.size() >= 2 &&
                 (queryBase.rfind(upperCode, 0) == 0 || upperCode.rfind(queryBase, 0) == 0)) {
        score += std::max(70, 140 - lenDiff * 12);
        hint = "Prefix match";
      }

      // Damerau-Levenshtein similarity (handles extra/missing/swapped characters like EPP->EP, BULD->BLDG, CTB->TBC).
      const int minLen = static_cast<int>(std::min(queryBase.size(), upperCode.size()));
      const int sim = (maxLen > 0) ? ((maxLen - dist) * 100 / maxLen) : 0;
      if (dist == 1) {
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

}  // namespace GoSurvey::Survey::f2f

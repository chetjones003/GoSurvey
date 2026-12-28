#include <GoSurvey/Survey/FieldToFinish.hpp>

#include "FieldArcFit.hpp"
#include "FieldBuildingSquare.hpp"
#include "FieldTreesInternal.hpp"
#include "FieldUtilityNetworkInternal.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>
#include <unordered_map>

namespace GoSurvey::Survey::f2f {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTwoPi = 2.0 * kPi;

enum class ControlToken : std::uint8_t {
  None = 0,
  Begin,
  End,
  Close,
  BeginCurve,
  EndCurve,
  Rect,
};

struct ControlFlags {
  bool begin = false;
  bool end = false;
  bool close = false;
  bool beginCurve = false;
  bool endCurve = false;
  bool rect = false;
  bool hasRectWidth = false;
  double rectWidth = 0.0;

  [[nodiscard]] bool any() const { return begin || end || close || beginCurve || endCurve || rect; }
  void apply(ControlToken tok) {
    switch (tok) {
    case ControlToken::Begin: begin = true; break;
    case ControlToken::End: end = true; break;
    case ControlToken::Close: close = true; break;
    case ControlToken::BeginCurve: beginCurve = true; break;
    case ControlToken::EndCurve: endCurve = true; break;
    case ControlToken::Rect: rect = true; break;
    case ControlToken::None: break;
    }
  }
  void mergeInto(ParsedCodeAction& dst) const {
    dst.begin |= begin;
    dst.end |= end;
    dst.close |= close;
    dst.beginCurve |= beginCurve;
    dst.endCurve |= endCurve;
    if (rect) {
      dst.rect = true;
      if (hasRectWidth) {
        dst.hasRectWidth = true;
        dst.rectWidth = rectWidth;
      }
    }
  }
};

constexpr bool IsAsciiSpace(char c) noexcept {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

constexpr bool IsAsciiDigit(char c) noexcept {
  return c >= '0' && c <= '9';
}

constexpr char FoldAsciiUpper(char c) noexcept {
  return (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
}

std::string_view TrimAscii(std::string_view s) {
  while (!s.empty() && IsAsciiSpace(s.front())) s.remove_prefix(1);
  while (!s.empty() && IsAsciiSpace(s.back())) s.remove_suffix(1);
  return s;
}

ControlToken ClassifyControlToken(std::string_view upper, const FieldCodeLibrary& library) {
  if (upper == "BEG") return ControlToken::Begin;
  if (upper == "END") return ControlToken::End;
  if (upper == "CLO" || upper == "CLS") return ControlToken::Close;
  if (upper == "PC") return ControlToken::BeginCurve;
  if (upper == "PT") return ControlToken::EndCurve;
  if (upper == "RECT") return ControlToken::Rect;
  // Single-letter control shorthands yield if the user's code library explicitly defines that letter as a code.
  if (upper == "B" && !library.Find("B")) return ControlToken::Begin;
  if (upper == "E" && !library.Find("E")) return ControlToken::End;
  if (upper == "C" && !library.Find("C")) return ControlToken::Close;
  return ControlToken::None;
}

bool ParseStrictDouble(std::string_view tok, double* out) {
  if (tok.empty()) return false;
  std::size_t pos = 0;
  if (tok[pos] == '+' || tok[pos] == '-') ++pos;
  bool anyDigit = false;
  bool seenDot = false;
  while (pos < tok.size()) {
    const char c = tok[pos];
    if (IsAsciiDigit(c)) {
      anyDigit = true;
    } else if (c == '.' && !seenDot) {
      seenDot = true;
    } else {
      return false;
    }
    ++pos;
  }
  if (!anyDigit) return false;
  // std::from_chars rejects leading '+' so skip it explicitly; always uses '.' regardless of LC_NUMERIC.
  const std::string_view parseSlice = (!tok.empty() && tok.front() == '+') ? tok.substr(1) : tok;
  double v = 0.0;
  const auto res = std::from_chars(parseSlice.data(), parseSlice.data() + parseSlice.size(), v);
  if (res.ec != std::errc{} || res.ptr != parseSlice.data() + parseSlice.size() || !std::isfinite(v)) return false;
  *out = v;
  return true;
}

int ParseRectSideToken(std::string_view upper) {
  if (upper == "L" || upper == "LEFT") return -1;
  if (upper == "R" || upper == "RIGHT") return +1;
  return 0;
}

/// Consumes optional width and side arguments immediately following a RECT token at \p idx:
///   RECT 40        -> +40 (right of travel)
///   RECT -40       -> -40 (left of travel)
///   RECT L 40      -> -40
///   RECT R 40      -> +40
///   RECT 40 L/R    -> -40 / +40
///   RECT 40L/40R   -> -40 / +40
/// Leaves \p idx on the last consumed token.
void ConsumeRectArgs(const std::vector<std::string_view>& rawTokens, const std::vector<std::string>& upperTokens,
                     std::size_t& idx, const FieldCodeLibrary& library, ControlFlags& flags) {
  if (idx + 2 < upperTokens.size()) {
    const int side = ParseRectSideToken(upperTokens[idx + 1]);
    double val = 0.0;
    if (side != 0 && ParseStrictDouble(rawTokens[idx + 2], &val) && std::fabs(val) > 1e-9) {
      flags.hasRectWidth = true;
      flags.rectWidth = static_cast<double>(side) * std::fabs(val);
      idx += 2;
      return;
    }
  }
  if (idx + 1 < upperTokens.size()) {
    double val = 0.0;
    if (ParseStrictDouble(rawTokens[idx + 1], &val) && std::fabs(val) > 1e-9) {
      flags.hasRectWidth = true;
      flags.rectWidth = val;
      idx += 1;
      if (idx + 1 < upperTokens.size()) {
        const int side = ParseRectSideToken(upperTokens[idx + 1]);
        if (side != 0 && !library.Find(upperTokens[idx + 1])) {
          flags.rectWidth = static_cast<double>(side) * std::fabs(val);
          idx += 1;
        }
      }
      return;
    }
    const std::string& nextU = upperTokens[idx + 1];
    if (nextU.size() >= 2 && (nextU.back() == 'L' || nextU.back() == 'R') && !library.Find(nextU)) {
      const std::string_view numPart = rawTokens[idx + 1].substr(0, rawTokens[idx + 1].size() - 1);
      if (ParseStrictDouble(numPart, &val) && std::fabs(val) > 1e-9) {
        const double side = (nextU.back() == 'L') ? -1.0 : 1.0;
        flags.hasRectWidth = true;
        flags.rectWidth = side * std::fabs(val);
        idx += 1;
      }
    }
  }
}

/// Splits a feature token like "EP1", "EP01", "EP-2", "EP_3" into (baseCode, canonicalStringNumber).
/// If the full token matches an entry in \p library verbatim, the string number stays empty.
std::pair<std::string, std::string> SplitCodeAndStringNumber(std::string_view upperToken,
                                                             const FieldCodeLibrary& library) {
  if (upperToken.empty()) return {{}, {}};
  if (library.Find(upperToken) != nullptr || library.ResolveAlias(upperToken) != nullptr) {
    return {std::string(upperToken), {}};
  }

  // Find trailing digits.
  std::size_t digitStart = upperToken.size();
  while (digitStart > 0 && IsAsciiDigit(upperToken[digitStart - 1])) {
    --digitStart;
  }
  if (digitStart == upperToken.size() || digitStart == 0) {
    return {std::string(upperToken), {}};
  }

  std::size_t baseEnd = digitStart;
  if (baseEnd > 1 && (upperToken[baseEnd - 1] == '-' || upperToken[baseEnd - 1] == '_')) {
    --baseEnd;
  }
  if (baseEnd == 0) return {std::string(upperToken), {}};

  std::string_view base = upperToken.substr(0, baseEnd);
  std::string_view digits = upperToken.substr(digitStart);
  // Canonicalize leading zeros ("01" -> "1", "00" -> "0") so EP1 and EP01 join the same string.
  std::size_t firstNonZero = 0;
  while (firstNonZero + 1 < digits.size() && digits[firstNonZero] == '0') ++firstNonZero;
  return {std::string(base), std::string(digits.substr(firstNonZero))};
}

bool LooksLikeFeatureCodeToken(std::string_view upperToken, const FieldCodeLibrary& library) {
  if (upperToken.empty()) return false;
  if (library.Find(upperToken) != nullptr) return true;
  auto [base, num] = SplitCodeAndStringNumber(upperToken, library);
  return !base.empty() && library.Find(base) != nullptr;
}

void AppendNote(std::string& notes, std::string_view tok) {
  if (tok.empty()) return;
  if (!notes.empty()) notes.push_back(' ');
  notes.append(tok);
}

void ParseClause(std::string_view clause, const FieldCodeLibrary& library,
                 std::vector<ParsedCodeAction>& out) {
  std::vector<std::string_view> rawTokens;
  std::size_t pos = 0;
  while (pos < clause.size()) {
    while (pos < clause.size() && IsAsciiSpace(clause[pos])) ++pos;
    if (pos >= clause.size()) break;
    const std::size_t start = pos;
    while (pos < clause.size() && !IsAsciiSpace(clause[pos])) ++pos;
    rawTokens.push_back(clause.substr(start, pos - start));
  }
  if (rawTokens.empty()) return;

  std::vector<std::string> upperTokens;
  upperTokens.reserve(rawTokens.size());
  for (std::string_view t : rawTokens) upperTokens.push_back(UpperAscii(t));

  // If the clause starts with a control keyword (e.g. "B EP1" or "B PC EP1 B TBC1"),
  // control tokens attach to the FOLLOWING feature token (prefix mode).
  // Otherwise (e.g. "EP1 BEG TBC1 BEG"), control tokens attach to the PRECEDING feature token (suffix mode).
  const bool prefixMode = ClassifyControlToken(upperTokens.front(), library) != ControlToken::None;

  if (prefixMode) {
    ControlFlags pending;
    bool haveAnyFeature = false;
    for (std::size_t i = 0; i < rawTokens.size(); ++i) {
      const ControlToken ctrl = ClassifyControlToken(upperTokens[i], library);
      if (ctrl != ControlToken::None) {
        pending.apply(ctrl);
        if (ctrl == ControlToken::Rect) ConsumeRectArgs(rawTokens, upperTokens, i, library, pending);
        continue;
      }
      const bool startFeature = !haveAnyFeature || pending.any() || LooksLikeFeatureCodeToken(upperTokens[i], library);
      if (startFeature) {
        auto [base, num] = SplitCodeAndStringNumber(upperTokens[i], library);
        ParsedCodeAction act;
        act.code = std::move(base);
        act.stringNumber = std::move(num);
        pending.mergeInto(act);
        pending = {};
        out.push_back(std::move(act));
        haveAnyFeature = true;
      } else if (!out.empty()) {
        AppendNote(out.back().notes, rawTokens[i]);
      }
    }
    // Trailing suffix controls after the last feature in a mixed clause (e.g. "B EP1 PC"):
    if (pending.any() && !out.empty()) {
      pending.mergeInto(out.back());
    }
    return;
  }

  // Suffix mode: first token is always a feature code (even if unknown to the library).
  // Subsequent tokens in the same space-separated clause only start another feature when we have not
  // yet entered trailing notes AND the token is separated by a control token, carries a string number
  // (e.g. "TBC2"), or is immediately followed by a control token (e.g. "TBC BEG"). This prevents
  // ordinary note words like "SW" in "MON SW CORNER CONC" or "SPOT PAD SW" from hijacking line codes.
  bool haveFeatureInClause = false;
  bool sawControlSinceFeature = false;
  bool inNotes = false;
  for (std::size_t i = 0; i < rawTokens.size(); ++i) {
    const ControlToken ctrl = ClassifyControlToken(upperTokens[i], library);
    if (ctrl != ControlToken::None && haveFeatureInClause && !inNotes) {
      ControlFlags f;
      f.apply(ctrl);
      if (ctrl == ControlToken::Rect) ConsumeRectArgs(rawTokens, upperTokens, i, library, f);
      f.mergeInto(out.back());
      sawControlSinceFeature = true;
      continue;
    }
    bool startNextFeature = false;
    if (!haveFeatureInClause) {
      startNextFeature = true;
    } else if (!inNotes && LooksLikeFeatureCodeToken(upperTokens[i], library)) {
      const auto [candBase, candNum] = SplitCodeAndStringNumber(upperTokens[i], library);
      const bool nextIsCtrl =
          (i + 1 < upperTokens.size()) && ClassifyControlToken(upperTokens[i + 1], library) != ControlToken::None;
      if (sawControlSinceFeature || !candNum.empty() || nextIsCtrl) {
        startNextFeature = true;
      }
    }
    if (startNextFeature) {
      auto [base, num] = SplitCodeAndStringNumber(upperTokens[i], library);
      ParsedCodeAction act;
      act.code = std::move(base);
      act.stringNumber = std::move(num);
      out.push_back(std::move(act));
      haveFeatureInClause = true;
      sawControlSinceFeature = false;
    } else {
      AppendNote(out.back().notes, rawTokens[i]);
      inNotes = true;
    }
  }
}

struct ShotVertex {
  int pointId = 0;
  double x = 0.0;
  double y = 0.0;
  double z = 0.0;
  bool beginCurve = false;
  bool endCurve = false;
};

struct WorkingString {
  std::string stringKey;
  std::string code;
  std::string stringNumber;
  std::string layer;
  std::string color = "ByLayer";
  std::string linetype = "ByLayer";
  bool breakline = false;
  bool closed = false;
  bool explicitBegin = false;
  bool explicitEnd = false;
  ArcFit arcFit = ArcFit::Off;
  bool squareCorners = false;
  bool rectRequested = false;
  bool hasRectWidth = false;
  double rectWidth = 0.0;
  bool fromRectCode = false;
  std::vector<ShotVertex> shots;
};

/// Completes a 2-shot (+ width) or 3-shot rectangle in XY (issue #1865).
/// Positive width offsets to the right of travel (P0 -> P1); negative width offsets to the left.
bool TryCompleteRectangle(WorkingString& ws) {
  if (ws.shots.size() == 2 && ws.hasRectWidth && std::fabs(ws.rectWidth) > 1e-9) {
    const ShotVertex p0 = ws.shots[0];
    const ShotVertex p1 = ws.shots[1];
    const double dx = p1.x - p0.x;
    const double dy = p1.y - p0.y;
    const double len = std::hypot(dx, dy);
    if (!(len > 1e-9) || !std::isfinite(len)) return false;
    // Right of travel in Easting(X)/Northing(Y): (dy/len, -dx/len).
    const double rx = dy / len;
    const double ry = -dx / len;
    const double vx = ws.rectWidth * rx;
    const double vy = ws.rectWidth * ry;
    ShotVertex c2;
    c2.pointId = 0;
    c2.x = p1.x + vx;
    c2.y = p1.y + vy;
    c2.z = p1.z;
    ShotVertex c3;
    c3.pointId = 0;
    c3.x = p0.x + vx;
    c3.y = p0.y + vy;
    c3.z = p0.z;
    ws.shots.push_back(c2);
    ws.shots.push_back(c3);
    ws.closed = true;
    ws.explicitEnd = true;
    ws.fromRectCode = true;
    return true;
  }
  if (ws.shots.size() == 3) {
    const ShotVertex p0 = ws.shots[0];
    const ShotVertex p1 = ws.shots[1];
    const ShotVertex p2 = ws.shots[2];
    const double dx = p1.x - p0.x;
    const double dy = p1.y - p0.y;
    const double len = std::hypot(dx, dy);
    if (!(len > 1e-9) || !std::isfinite(len)) return false;
    const double rx = dy / len;
    const double ry = -dx / len;
    const double w = (p2.x - p1.x) * rx + (p2.y - p1.y) * ry;
    if (!(std::fabs(w) > 1e-9) || !std::isfinite(w)) return false;
    const double vx = w * rx;
    const double vy = w * ry;
    ws.shots[2].x = p1.x + vx;
    ws.shots[2].y = p1.y + vy;
    ShotVertex c3;
    c3.pointId = 0;
    c3.x = p0.x + vx;
    c3.y = p0.y + vy;
    c3.z = p0.z + (p2.z - p1.z);
    ws.shots.push_back(c3);
    ws.closed = true;
    ws.explicitEnd = true;
    ws.fromRectCode = true;
    return true;
  }
  return false;
}

/// Fits a circular arc in XY through shots[iStart..iEnd] (inclusive, >= 3 points) and assigns
/// exact sub-arc bulges to each consecutive shot pair [k -> k+1], preserving every shot vertex
/// and its surveyed elevation Z.
void FitCurveSpanBulges(const std::vector<ShotVertex>& shots, std::size_t iStart, std::size_t iEnd,
                        std::vector<double>& bulges) {
  if (iEnd < iStart + 2 || iEnd >= shots.size()) return;
  const std::size_t m = iEnd - iStart + 1;

  // Compute total chord length for scale-aware degeneracy checks.
  double totalChord = 0.0;
  for (std::size_t k = iStart; k < iEnd; ++k) {
    totalChord += std::hypot(shots[k + 1].x - shots[k].x, shots[k + 1].y - shots[k].y);
  }
  if (!(totalChord > 1e-9) || !std::isfinite(totalChord)) return;

  // Determine overall turning orientation from signed cross products along the curve span.
  double signedTurn = 0.0;
  for (std::size_t k = iStart; k + 2 <= iEnd; ++k) {
    const double dx1 = shots[k + 1].x - shots[k].x;
    const double dy1 = shots[k + 1].y - shots[k].y;
    const double dx2 = shots[k + 2].x - shots[k + 1].x;
    const double dy2 = shots[k + 2].y - shots[k + 1].y;
    signedTurn += dx1 * dy2 - dy1 * dx2;
  }
  if (std::fabs(signedTurn) <= 1e-12 * totalChord * totalChord) return;  // collinear
  const bool ccw = signedTurn > 0.0;

  std::vector<detail::PlanPoint> pts;
  pts.reserve(m);
  for (std::size_t k = iStart; k <= iEnd; ++k) pts.push_back({shots[k].x, shots[k].y});
  detail::PlanCircle circle;
  if (!detail::FitCircle(pts.data(), pts.size(), &circle)) return;
  const double cx = circle.cx;
  const double cy = circle.cy;

  for (std::size_t k = iStart; k < iEnd; ++k) {
    const double chord = std::hypot(shots[k + 1].x - shots[k].x, shots[k + 1].y - shots[k].y);
    if (chord <= 1e-9) continue;
    const double a0 = std::atan2(shots[k].y - cy, shots[k].x - cx);
    const double a1 = std::atan2(shots[k + 1].y - cy, shots[k + 1].x - cx);
    double dTheta = a1 - a0;
    if (ccw) {
      while (dTheta <= 0.0) dTheta += kTwoPi;
      while (dTheta > kTwoPi) dTheta -= kTwoPi;
    } else {
      while (dTheta >= 0.0) dTheta -= kTwoPi;
      while (dTheta < -kTwoPi) dTheta += kTwoPi;
    }
    // Reject noisy near-full-circle wraparound on an individual sub-segment.
    if (std::fabs(dTheta) >= 1.95 * kPi) continue;
    const double b = std::tan(0.25 * dTheta);
    if (std::isfinite(b)) bulges[k] = b;
  }
}

/// Fits arcs to the shots PC..PT did not cover (issue #1864), and describes the spans the user keeps straight.
/// \p coded marks the segments between PC and PT.
void FitUncodedCurves(const WorkingString& ws, const ArcFitOptions& options, std::vector<char> coded,
                      GeneratedString& out) {
  const std::size_t n = ws.shots.size();
  if (ws.arcFit == ArcFit::Off || n < 3) return;
  const detail::ArcLimits limits{
      options.tolerance * (ws.arcFit == ArcFit::SoftEdge ? kSoftEdgeToleranceFactor : 1.0), options.minRadius,
      options.maxRadius};
  std::vector<detail::PlanPoint> pts;
  pts.reserve(n);
  for (std::size_t k = 0; k < n; ++k) pts.push_back({out.vertsXyz[k * 3 + 0], out.vertsXyz[k * 3 + 1]});

  std::vector<FittedCurve> kept;
  for (const StraightSpan& span : options.straightSpans) {
    if (span.code != ws.code || span.stringNumber != ws.stringNumber) continue;
    std::vector<std::size_t> at;
    for (const int id : span.pointIds)
      for (std::size_t k = 0; k < n; ++k)
        if (ws.shots[k].pointId == id) at.push_back(k);
    if (at.size() < 2) continue;
    const std::size_t from = out.closed ? at.front() : *std::min_element(at.begin(), at.end());
    const std::size_t to = out.closed ? at.back() : *std::max_element(at.begin(), at.end());
    if (from == to && !out.closed) continue;
    bool uncoded = true;
    std::size_t k = from;
    do {
      uncoded = uncoded && !coded[k];
      coded[k] = 1;
      k = (k + 1) % n;
    } while (k != to);
    if (!uncoded) continue;
    FittedCurve curve;
    if (!detail::DescribeArc(pts, from, to, limits, &curve)) {
      curve = {};
      curve.fromVertex = from;
      curve.toVertex = to;
      curve.shotCount = from == to ? n : (to + n - from) % n + 1;
    }
    curve.keptStraight = true;
    kept.push_back(curve);
  }
  out.curves = detail::FitArcs(pts, out.closed, coded, limits, out.bulges);
  out.curves.insert(out.curves.end(), kept.begin(), kept.end());
  std::sort(out.curves.begin(), out.curves.end(),
            [](const FittedCurve& a, const FittedCurve& b) { return a.fromVertex < b.fromVertex; });
}

bool IsKeptUnsquared(const WorkingString& ws, const BuildingSquareOptions& options) {
  if (options.unsquaredBuildings.empty()) return false;
  std::size_t realCount = 0;
  for (const ShotVertex& sv : ws.shots) {
    if (sv.pointId > 0) ++realCount;
  }
  if (realCount < 2) return false;
  for (const UnsquaredBuilding& ub : options.unsquaredBuildings) {
    if (ub.code != ws.code || ub.stringNumber != ws.stringNumber || ub.pointIds.size() < 2) continue;
    std::size_t matched = 0;
    for (int id : ub.pointIds) {
      if (id <= 0) continue;
      for (const ShotVertex& sv : ws.shots) {
        if (sv.pointId == id) {
          ++matched;
          break;
        }
      }
    }
    const std::size_t minSize = std::min(ub.pointIds.size(), realCount);
    if (matched >= 2 && matched * 2 >= minSize) return true;
  }
  return false;
}

GeneratedString FinalizeWorkingString(const WorkingString& ws, const ArcFitOptions& arcOptions,
                                      const BuildingSquareOptions& squareOptions) {
  GeneratedString out;
  out.stringKey = ws.stringKey;
  out.code = ws.code;
  out.stringNumber = ws.stringNumber;
  out.layer = ws.layer.empty() ? "0" : ws.layer;
  out.color = ws.color.empty() ? "ByLayer" : ws.color;
  out.linetype = ws.linetype.empty() ? "ByLayer" : ws.linetype;
  out.breakline = ws.breakline;
  out.closed = ws.closed && ws.shots.size() >= 3;
  out.explicitBegin = ws.explicitBegin;
  out.explicitEnd = ws.explicitEnd;
  out.fromRectCode = ws.fromRectCode;

  const std::size_t n = ws.shots.size();
  out.pointIds.reserve(n);
  out.vertsXyz.reserve(n * 3);
  out.bulges.assign(n, 0.0);
  for (const ShotVertex& sv : ws.shots) {
    out.pointIds.push_back(sv.pointId);
    out.vertsXyz.push_back(sv.x);
    out.vertsXyz.push_back(sv.y);
    out.vertsXyz.push_back(sv.z);
  }

  // Fit PC..PT circular arcs while keeping every shot vertex intact.
  std::vector<char> coded(n, 0);
  const auto fitCoded = [&](std::size_t from, std::size_t to) {
    std::fill(coded.begin() + static_cast<std::ptrdiff_t>(from), coded.begin() + static_cast<std::ptrdiff_t>(to), char{1});
    FitCurveSpanBulges(ws.shots, from, to, out.bulges);
  };
  std::size_t i = 0;
  while (i < n) {
    if (!ws.shots[i].beginCurve) {
      ++i;
      continue;
    }
    std::size_t j = i + 1;
    while (j < n && !ws.shots[j].endCurve && !ws.shots[j].beginCurve) ++j;
    if (j < n && ws.shots[j].endCurve) {
      fitCoded(i, j);
      // A compound curve can have both PT and PC on the same vertex; advance accordingly.
      i = ws.shots[j].beginCurve ? j : j + 1;
    } else if (j < n && ws.shots[j].beginCurve) {
      // Unclosed PC followed by another PC: fit up to the new PC if >= 3 shots.
      fitCoded(i, j);
      i = j;
    } else {
      // Unclosed PC running to the end of the string.
      fitCoded(i, n - 1);
      break;
    }
  }

  // Square up near-90° corners by least squares for building codes (issue #1865).
  if (ws.squareCorners && !ws.fromRectCode && n >= 3) {
    const bool keptUnsquared = IsKeptUnsquared(ws, squareOptions);
    std::vector<detail::PlanPoint> planPts;
    planPts.reserve(n);
    for (const ShotVertex& sv : ws.shots) planPts.push_back({sv.x, sv.y});
    const detail::BuildingSquareLimits sqLimits{squareOptions.angleToleranceDeg, squareOptions.maxCornerMove,
                                                squareOptions.flagBandDeg};
    out.buildingSquare = detail::SquareBuildingCorners(planPts, out.pointIds, out.closed, coded, sqLimits,
                                                       /*applyToPoints=*/!keptUnsquared);
    if (keptUnsquared) {
      out.buildingSquare.keptUnsquared = true;
      out.buildingSquare.active = true;
    } else if (out.buildingSquare.squaredCornerCount > 0) {
      for (std::size_t k = 0; k < n; ++k) {
        out.vertsXyz[k * 3 + 0] = planPts[k].x;
        out.vertsXyz[k * 3 + 1] = planPts[k].y;
      }
    }
  }

  FitUncodedCurves(ws, arcOptions, std::move(coded), out);
  return out;
}

}  // namespace

bool CodeEqualsIgnoreCase(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (FoldAsciiUpper(a[i]) != FoldAsciiUpper(b[i])) return false;
  }
  return true;
}

std::string UpperAscii(std::string_view s) {
  std::string out;
  out.reserve(s.size());
  for (char ch : s) out.push_back(FoldAsciiUpper(ch));
  return out;
}

const FieldCodeEntry* FieldCodeLibrary::Find(std::string_view code) const {
  const std::string_view trimmed = TrimAscii(code);
  if (trimmed.empty()) return nullptr;
  for (const FieldCodeEntry& e : entries) {
    if (CodeEqualsIgnoreCase(e.code, trimmed)) return &e;
  }
  return nullptr;
}

const FieldCodeAlias* FieldCodeLibrary::FindAlias(std::string_view fromCode) const {
  const std::string_view trimmed = TrimAscii(fromCode);
  if (trimmed.empty()) return nullptr;
  for (const FieldCodeAlias& a : aliases) {
    if (CodeEqualsIgnoreCase(a.fromCode, trimmed)) return &a;
  }
  return nullptr;
}

const FieldCodeEntry* FieldCodeLibrary::ResolveAlias(std::string_view fromCode,
                                                     const FieldCodeAlias** outAlias) const {
  const FieldCodeAlias* alias = FindAlias(fromCode);
  if (!alias) return nullptr;
  const FieldCodeEntry* target = Find(alias->toCode);
  if (!target) return nullptr;
  if (outAlias) *outAlias = alias;
  return target;
}

void FieldCodeLibrary::SetAlias(std::string_view fromCode, std::string_view toCode) {
  const std::string from = UpperAscii(TrimAscii(fromCode));
  const std::string to = UpperAscii(TrimAscii(toCode));
  if (from.empty() || to.empty() || from == to) return;
  for (FieldCodeAlias& a : aliases) {
    if (CodeEqualsIgnoreCase(a.fromCode, from)) {
      a.fromCode = from;
      a.toCode = to;
      return;
    }
  }
  aliases.push_back(FieldCodeAlias{from, to});
}

bool FieldCodeLibrary::RemoveAlias(std::string_view fromCode) {
  const std::string_view trimmed = TrimAscii(fromCode);
  if (trimmed.empty()) return false;
  const auto oldSize = aliases.size();
  aliases.erase(std::remove_if(aliases.begin(), aliases.end(), [&](const FieldCodeAlias& a) {
                  return CodeEqualsIgnoreCase(a.fromCode, trimmed);
                }),
                aliases.end());
  return aliases.size() != oldSize;
}

FieldCodeLibrary DefaultFieldCodeLibrary() {
  FieldCodeLibrary lib;
  lib.name = "GoSurvey Default";
  auto line = [&](const char* code, const char* desc, const char* layer, const char* color,
                  const char* linetype, bool breakline, bool connect3d = true) {
    FieldCodeEntry e;
    e.code = code;
    e.fullDescription = desc;
    e.layer = layer;
    e.color = color;
    e.linetype = linetype;
    e.kind = FeatureKind::Line;
    e.breakline = breakline;
    e.connect3d = connect3d;
    lib.entries.push_back(std::move(e));
  };
  auto pt = [&](const char* code, const char* desc, const char* layer, const char* color) {
    FieldCodeEntry e;
    e.code = code;
    e.fullDescription = desc;
    e.layer = layer;
    e.color = color;
    e.linetype = "ByLayer";
    e.kind = FeatureKind::Point;
    e.breakline = false;
    e.connect3d = true;
    lib.entries.push_back(std::move(e));
  };

  // Road, paving, grading & topo breaklines (NCS / APWA standard survey colors)
  line("EP", "Edge of Pavement", "V-ROAD-EDGE", "#CBD5E1", "ByLayer", true);
  line("TBC", "Top Back of Curb", "V-ROAD-CURB", "Yellow", "ByLayer", true);
  line("BC", "Back of Curb", "V-ROAD-CURB", "Yellow", "ByLayer", true);
  line("TC", "Top of Curb", "V-ROAD-CURB", "Yellow", "ByLayer", true);
  line("FL", "Flow Line", "V-ROAD-GUTR", "Cyan", "ByLayer", true);
  line("GUT", "Gutter", "V-ROAD-GUTR", "Cyan", "ByLayer", true);
  line("CL", "Centerline", "V-ROAD-CNTR", "Red", "CENTER", true);
  line("SHLD", "Shoulder", "V-ROAD-SHLD", "#94A3B8", "ByLayer", true);
  line("DWY", "Driveway", "V-ROAD-DRWY", "#CBD5E1", "ByLayer", true);
  line("SW", "Sidewalk", "V-ROAD-SWLK", "#E2D9C8", "ByLayer", true);
  line("TOE", "Toe of Slope", "V-TOPO-BRKL", "#C68B59", "ByLayer", true);
  line("TOP", "Top of Bank", "V-TOPO-BRKL", "#C68B59", "ByLayer", true);
  line("DITCH", "Ditch Flow Line", "V-TOPO-DTCH", "#38BDF8", "ByLayer", true);
  line("WALL", "Retaining Wall", "V-SITE-WALL", "Orange", "ByLayer", true);

  // Planimetric / non-breakline linear features
  line("BLDG", "Building", "V-BLDG", "#F59E0B", "ByLayer", false);
  line("FNC", "Fence", "V-SITE-FENC", "Magenta", "DASHED", false);
  line("OHW", "Overhead Wire", "V-POWR-OHLN", "Red", "DASHED", false, false);
  line("UG", "Underground Utility", "V-UTIL-UGLN", "#FACC15", "DASHED", false, false);
  line("STM", "Storm Drain Pipe", "V-STRM-PIPE", "Green", "ByLayer", false, true);
  line("SAN", "Sanitary Sewer Pipe", "V-SSWR-PIPE", "#22C55E", "ByLayer", false, true);

  // Topo ground shots & point features
  pt("EG", "Existing Ground", "V-NODE-TOPO", "Gray");
  pt("GS", "Ground Shot", "V-NODE-TOPO", "Gray");
  pt("SPOT", "Spot Elevation", "V-NODE-SPOT", "#94A3B8");
  pt("MH", "Manhole", "V-STRM-STRC", "Green");
  pt("CB", "Catch Basin", "V-STRM-STRC", "Green");
  pt("HYD", "Fire Hydrant", "V-DOMW-HYDR", "#3B82F6");
  pt("WV", "Water Valve", "V-DOMW-VALV", "#3B82F6");
  pt("PP", "Power Pole", "V-POWR-POLE", "Red");
  pt("LP", "Light Pole", "V-LITE-POLE", "#FDE047");
  pt("TREE", "Tree", "V-SITE-TREE", "#22C55E");
  pt("SIGN", "Sign", "V-SITE-SIGN", "Orange");
  pt("MON", "Monument", "V-PROP-MONU", "Magenta");
  pt("IP", "Iron Pin", "V-PROP-MONU", "Magenta");
  pt("BM", "Benchmark", "V-CTRL-BNCH", "Cyan");

  // Road edges curve; buildings, fences and grade breaks keep their corners unless the user asks (issue #1864).
  // Buildings square up near-90° corners by default (issue #1865); MH and CB are utility structures (issue #1866);
  // TREE scales symbols, canopies, labels and tree tables from attributes (issue #1867).
  for (FieldCodeEntry& e : lib.entries) {
    for (const char* code : {"EP", "TBC", "BC", "TC", "FL", "GUT", "CL", "DWY", "SW"})
      if (e.code == code) e.arcFit = ArcFit::HardEdge;
    if (e.code == "SHLD") e.arcFit = ArcFit::SoftEdge;
    if (e.code == "BLDG") e.squareCorners = true;
    if (e.code == "MH" || e.code == "CB") e.utilityStructure = true;
    if (e.code == "TREE") e.treeFeature = true;
  }
  lib.treeSpecies = DefaultTreeSpecies();

  return lib;
}

namespace {
constexpr std::string_view kCurveLabelPrefix = "CURVE ";
}

std::string CurveLabelKey(std::string_view stringKey, int fromPointId, int toPointId) {
  std::string key(kCurveLabelPrefix);
  key.append(stringKey);
  return key + " " + std::to_string(fromPointId) + "-" + std::to_string(toPointId);
}

bool IsCurveLabelKeyOf(std::string_view key, std::string_view stringKey) {
  if (key.substr(0, kCurveLabelPrefix.size()) != kCurveLabelPrefix) return false;
  key.remove_prefix(kCurveLabelPrefix.size());
  return key.size() > stringKey.size() && key.substr(0, stringKey.size()) == stringKey && key[stringKey.size()] == ' ';
}

ParsedFieldToFinishKey ParseFieldToFinishKey(std::string_view key) {
  ParsedFieldToFinishKey out;
  if (key.empty()) return out;

  auto parseCheckedPositiveInt = [](std::string_view digits) -> int {
    if (digits.empty()) return 0;
    std::uint64_t val = 0;
    for (char c : digits) {
      if (!IsAsciiDigit(c)) return 0;
      val = val * 10u + static_cast<std::uint64_t>(c - '0');
      if (val > static_cast<std::uint64_t>(std::numeric_limits<int>::max())) return 0;
    }
    return static_cast<int>(val);
  };

  if (key.substr(0, kCurveLabelPrefix.size()) == kCurveLabelPrefix) {
    key.remove_prefix(kCurveLabelPrefix.size());
    const std::size_t space = key.find(' ');
    out = ParseFieldToFinishKey(key.substr(0, space));
    out.isCurveLabel = true;
    if (space != std::string_view::npos) {
      const std::string_view shots = key.substr(space + 1);
      const std::size_t dash = shots.find('-');
      out.curveFromPointId = parseCheckedPositiveInt(shots.substr(0, dash));
      if (dash != std::string_view::npos) out.curveToPointId = parseCheckedPositiveInt(shots.substr(dash + 1));
    }
    return out;
  }

  // Utility keys (issue #1866): "UTILSYM:<ptId>:<CODE>", "UTILPIPE:<from>-<to>", "UTILARROW:<from>-<to>", "UTILLBL:<from>-<to>".
  if (key.size() > 8 && key.substr(0, 8) == "UTILSYM:") {
    out.isSymbol = true;
    out.isUtilitySymbol = true;
    const std::string_view rest = key.substr(8);
    const std::size_t colon = rest.find(':');
    if (colon != std::string_view::npos) {
      out.anchorPointId = parseCheckedPositiveInt(rest.substr(0, colon));
      out.code = std::string(rest.substr(colon + 1));
    } else {
      out.code = std::string(rest);
    }
    out.displayName = out.code + (out.anchorPointId > 0 ? "-" + std::to_string(out.anchorPointId) : "");
    return out;
  }
  auto parseUtilPipeSpan = [&](std::string_view prefix, bool isPipe, bool isArrow, bool isLabel) -> bool {
    if (key.size() <= prefix.size() || key.substr(0, prefix.size()) != prefix) return false;
    out.isUtilityPipe = isPipe;
    out.isUtilityArrow = isArrow;
    out.isUtilityLabel = isLabel;
    const std::string_view span = key.substr(prefix.size());
    const std::size_t dash = span.find('-');
    out.curveFromPointId = parseCheckedPositiveInt(span.substr(0, dash));
    if (dash != std::string_view::npos) out.curveToPointId = parseCheckedPositiveInt(span.substr(dash + 1));
    out.anchorPointId = out.curveFromPointId;
    out.displayName = "Pipe " + std::to_string(out.curveFromPointId) + "-" + std::to_string(out.curveToPointId);
    return true;
  };
  if (parseUtilPipeSpan("UTILPIPE:", true, false, false)) return out;
  if (parseUtilPipeSpan("UTILARROW:", false, true, false)) return out;
  if (parseUtilPipeSpan("UTILLBL:", false, false, true)) return out;

  // Tree keys (issue #1867): "TREESYM:<ptId>:<CODE>", "TREECAN:<ptId>:<CODE>", "TREELBL:<ptId>:<CODE>".
  auto parseTreeKey = [&](std::string_view prefix, bool isSym, bool isCanopy, bool isLabel) -> bool {
    if (key.size() <= prefix.size() || key.substr(0, prefix.size()) != prefix) return false;
    out.isSymbol = isSym;
    out.isTreeSymbol = isSym;
    out.isTreeCanopy = isCanopy;
    out.isTreeLabel = isLabel;
    const std::string_view rest = key.substr(prefix.size());
    const std::size_t colon = rest.find(':');
    if (colon != std::string_view::npos) {
      out.anchorPointId = parseCheckedPositiveInt(rest.substr(0, colon));
      out.code = std::string(rest.substr(colon + 1));
    } else {
      out.code = std::string(rest);
    }
    out.displayName = out.code + (out.anchorPointId > 0 ? "-" + std::to_string(out.anchorPointId) : "");
    return true;
  };
  if (parseTreeKey("TREESYM:", true, false, false)) return out;
  if (parseTreeKey("TREECAN:", false, true, false)) return out;
  if (parseTreeKey("TREELBL:", false, false, true)) return out;

  // Symbol key format: "SYM:<pointId>:<CODE>" (no '@' anchor; line keys always use '@' for start point).
  if (key.size() > 4 && key.substr(0, 4) == "SYM:" && key.find('@') == std::string_view::npos) {
    out.isSymbol = true;
    const std::string_view rest = key.substr(4);
    const std::size_t colon = rest.find(':');
    if (colon != std::string_view::npos) {
      out.anchorPointId = parseCheckedPositiveInt(rest.substr(0, colon));
      out.code = std::string(rest.substr(colon + 1));
    } else {
      out.code = std::string(rest);
    }
    out.displayName = out.code;
    return out;
  }

  // String key format: "<CODE>:<strNum>@<startPtId>[#<dup>]"
  const std::size_t at = key.find('@');
  const std::string_view base = (at == std::string_view::npos) ? key : key.substr(0, at);
  if (at != std::string_view::npos && at + 1 < key.size()) {
    std::string_view afterAt = key.substr(at + 1);
    const std::size_t hash = afterAt.find('#');
    if (hash != std::string_view::npos) afterAt = afterAt.substr(0, hash);
    out.anchorPointId = parseCheckedPositiveInt(afterAt);
  }

  const std::size_t colon = base.find(':');
  if (colon == std::string_view::npos) {
    out.code = std::string(base);
    out.displayName = out.code;
  } else {
    out.code = std::string(base.substr(0, colon));
    out.stringNumber = std::string(base.substr(colon + 1));
    out.displayName = out.code + out.stringNumber;
  }
  return out;
}

std::vector<ParsedCodeAction> ParseFieldRawDescription(std::string_view raw,
                                                       const FieldCodeLibrary& library) {
  std::vector<ParsedCodeAction> result;
  std::size_t start = 0;
  while (start <= raw.size()) {
    // Split on '/' except when embedded between two digits (e.g. "5/8 REBAR" or "1/2 IN").
    std::size_t slash = std::string_view::npos;
    for (std::size_t pos = start; pos < raw.size(); ++pos) {
      if (raw[pos] == '/') {
        const bool isFraction = (pos > 0 && pos + 1 < raw.size() &&
                                 IsAsciiDigit(raw[pos - 1]) && IsAsciiDigit(raw[pos + 1]));
        if (!isFraction) {
          slash = pos;
          break;
        }
      }
    }
    const std::string_view clause =
        TrimAscii(slash == std::string_view::npos ? raw.substr(start) : raw.substr(start, slash - start));
    if (!clause.empty()) ParseClause(clause, library, result);
    if (slash == std::string_view::npos) break;
    start = slash + 1;
  }
  return result;
}

FieldToFinishResult BuildFieldToFinish(const std::vector<SurveyPoint>& points,
                                       const FieldCodeLibrary& library,
                                       const std::unordered_set<std::string>& detachedKeys,
                                       const std::map<int, std::string>& pointCodeOverrides,
                                       const ArcFitOptions& arcOptions,
                                       const BuildingSquareOptions& squareOptions,
                                       const std::vector<ManualUtilityPipeLink>& manualPipeLinks,
                                       const TreeOptions& treeOptions) {
  FieldToFinishResult out;
  if (points.empty()) return out;

  // Connect in ascending SurveyPoint::id order (stable tie-break by original array order).
  std::vector<std::size_t> order(points.size());
  std::iota(order.begin(), order.end(), 0);
  std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
    return points[a].id < points[b].id;
  });

  std::vector<WorkingString> working;
  std::vector<detail::UtilityShotInput> utilityShots;
  // Base key ("CODE:STRNUM") -> index in working of currently open string.
  std::unordered_map<std::string, std::size_t> activeByBaseKey;
  // Anchor key ("CODE:STRNUM@<startPointId>") -> count of strings started at that exact shot.
  std::unordered_map<std::string, int> instanceCountByAnchor;

  for (const std::size_t ptIdx : order) {
    const SurveyPoint& pt = points[ptIdx];
    const auto ovIt = pointCodeOverrides.find(pt.id);
    const bool hasOverride = (ovIt != pointCodeOverrides.end());
    const std::string& effectiveRaw = hasOverride ? ovIt->second : pt.rawDescription;
    if (TrimAscii(effectiveRaw).empty()) continue;

    const std::vector<ParsedCodeAction> actions = ParseFieldRawDescription(effectiveRaw, library);
    if (actions.empty()) {
      out.unmatchedPointIds.push_back(pt.id);
      continue;
    }

    bool matchedAny = false;
    bool unmatchedAny = false;
    bool assignedPrimary = false;
    std::unordered_set<std::string> emittedSymbolCodes;

    for (const ParsedCodeAction& act : actions) {
      const FieldCodeEntry* entry = library.Find(act.code);
      bool viaAlias = false;
      if (!entry) {
        const FieldCodeAlias* alias = nullptr;
        entry = library.ResolveAlias(act.code, &alias);
        if (entry && alias) {
          viaAlias = true;
        }
      }
      if (!entry) {
        unmatchedAny = true;
        continue;
      }
      matchedAny = true;

      const std::string canonCode = UpperAscii(entry->code);
      if (viaAlias) {
        AppliedCodeMapping mp;
        mp.pointId = pt.id;
        mp.rawDescription = pt.rawDescription;
        mp.fromCode = UpperAscii(act.code);
        mp.toCode = canonCode;
        mp.viaRememberedAlias = true;
        out.appliedMappings.push_back(std::move(mp));
      } else if (hasOverride && !assignedPrimary) {
        AppliedCodeMapping mp;
        mp.pointId = pt.id;
        mp.rawDescription = pt.rawDescription;
        mp.fromCode = pt.rawDescription;
        mp.toCode = effectiveRaw;
        mp.viaRememberedAlias = false;
        out.appliedMappings.push_back(std::move(mp));
      }
      const std::string resolvedLayer = entry->layer.empty() ? "0" : entry->layer;

      if (!assignedPrimary) {
        PointCodeAssignment assign;
        assign.pointId = pt.id;
        assign.pointIndex = ptIdx;
        assign.primaryCode = canonCode;
        assign.layer = resolvedLayer;
        assign.color = entry->color.empty() ? "ByLayer" : entry->color;
        assign.linetype = entry->linetype.empty() ? "ByLayer" : entry->linetype;
        assign.pointStyleName = entry->pointStyleName;
        assign.labelStyleName = entry->labelStyleName;
        assign.fullDescription = entry->fullDescription;
        if (!act.notes.empty() && !assign.fullDescription.empty()) {
          assign.fullDescription += " " + act.notes;
        }
        out.pointAssignments.push_back(std::move(assign));
        assignedPrimary = true;
      }

      // Parse utility attributes up front so custom-block utility symbols also honor explicit RIM overrides (#1866).
      bool isUtilityShot = false;
      ParsedUtilityAttributes uAttrs;
      if (entry->utilityStructure || (entry->kind == FeatureKind::Point && !act.notes.empty())) {
        uAttrs = ParseUtilityStructureAttributes(act.notes, pt.elevation);
        isUtilityShot = entry->utilityStructure || uAttrs.hasExplicitRim || !uAttrs.inverts.empty();
      }

      // Parse tree attributes up front so custom-block tree symbols also scale from DBH (#1867).
      bool hasTree = false;
      GeneratedTree builtTree;
      if (entry->treeFeature) {
        detail::TreeShotInput ts;
        ts.pointId = pt.id;
        ts.code = canonCode;
        ts.layer = resolvedLayer;
        ts.color = entry->color.empty() ? "ByLayer" : entry->color;
        ts.blockName = entry->blockName;
        ts.blockScale = entry->blockScale;
        ts.x = pt.easting;
        ts.y = pt.northing;
        ts.z = pt.elevation;
        ts.connect3d = entry->connect3d;
        ts.attrs = ParseTreeAttributes(act.notes, library.treeSpecies, treeOptions.metricDefault);
        builtTree = detail::BuildGeneratedTree(ts, library.treeCanopyRatio, treeOptions);
        hasTree = true;
      }

      if (!entry->blockName.empty() && emittedSymbolCodes.insert(canonCode).second) {
        GeneratedSymbol sym;
        sym.symbolKey = "SYM:" + std::to_string(pt.id) + ":" + canonCode;
        sym.pointId = pt.id;
        sym.code = canonCode;
        sym.blockName = entry->blockName;
        sym.layer = resolvedLayer;
        sym.color = entry->color.empty() ? "ByLayer" : entry->color;
        sym.x = pt.easting;
        sym.y = pt.northing;
        const double symElev = (isUtilityShot && uAttrs.hasExplicitRim) ? uAttrs.rimElevation : pt.elevation;
        sym.z = entry->connect3d ? symElev : 0.0;
        sym.scale = hasTree ? builtTree.symbolScale
                            : ((std::isfinite(entry->blockScale) && entry->blockScale > 0.0) ? entry->blockScale : 1.0);
        if (detachedKeys.find(sym.symbolKey) == detachedKeys.end()) {
          out.symbols.push_back(std::move(sym));
        }
      }

      if (hasTree) {
        out.trees.push_back(std::move(builtTree));
      }

      if (isUtilityShot) {
        detail::UtilityShotInput us;
        us.pointId = pt.id;
        us.code = canonCode;
        us.stringNumber = act.stringNumber;
        us.layer = resolvedLayer;
        us.color = entry->color.empty() ? "ByLayer" : entry->color;
        us.blockName = entry->blockName;
        us.x = pt.easting;
        us.y = pt.northing;
        us.z = pt.elevation;
        us.explicitBegin = act.begin;
        us.explicitEnd = act.end;
        us.explicitClose = act.close;
        us.attrs = std::move(uAttrs);
        utilityShots.push_back(std::move(us));
      }

      if (entry->kind != FeatureKind::Line) continue;

      const std::string baseKey = canonCode + ":" + act.stringNumber;
      auto activeIt = activeByBaseKey.find(baseKey);
      if (act.begin || activeIt == activeByBaseKey.end()) {
        const std::string anchorBase = baseKey + "@" + std::to_string(pt.id);
        const int dup = ++instanceCountByAnchor[anchorBase];
        WorkingString ws;
        ws.stringKey = (dup == 1) ? anchorBase : (anchorBase + "#" + std::to_string(dup));
        ws.code = canonCode;
        ws.stringNumber = act.stringNumber;
        ws.layer = resolvedLayer;
        ws.color = entry->color.empty() ? "ByLayer" : entry->color;
        ws.linetype = entry->linetype.empty() ? "ByLayer" : entry->linetype;
        ws.breakline = entry->breakline;
        ws.arcFit = entry->arcFit;
        ws.squareCorners = entry->squareCorners;
        ws.explicitBegin = act.begin;
        working.push_back(std::move(ws));
        activeByBaseKey[baseKey] = working.size() - 1;
        activeIt = activeByBaseKey.find(baseKey);
      }

      WorkingString& cur = working[activeIt->second];
      ShotVertex sv;
      sv.pointId = pt.id;
      sv.x = pt.easting;
      sv.y = pt.northing;
      sv.z = entry->connect3d ? pt.elevation : 0.0;
      sv.beginCurve = act.beginCurve;
      sv.endCurve = act.endCurve;
      cur.shots.push_back(sv);

      if (act.rect) {
        cur.rectRequested = true;
        if (act.hasRectWidth) {
          cur.hasRectWidth = true;
          cur.rectWidth = act.rectWidth;
        }
      }

      const bool readyFor2ShotRect = cur.rectRequested && cur.hasRectWidth && cur.shots.size() == 2;
      const bool readyFor3ShotRect = cur.rectRequested && cur.shots.size() == 3;
      if (readyFor2ShotRect || readyFor3ShotRect) {
        if (TryCompleteRectangle(cur)) {
          cur.explicitEnd = true;
          activeByBaseKey.erase(activeIt);
          continue;
        }
        // Coincident shots or collinear 3rd shot: clear the failed RECT request so later shots can continue
        // the original string (or honor explicit END/CLO on this shot).
        cur.rectRequested = false;
        cur.hasRectWidth = false;
        cur.rectWidth = 0.0;
      }
      if (act.close) {
        cur.closed = true;
        cur.explicitEnd = true;
        activeByBaseKey.erase(activeIt);
      } else if (act.end) {
        cur.explicitEnd = true;
        activeByBaseKey.erase(activeIt);
      }
    }

    if (!matchedAny || unmatchedAny) {
      out.unmatchedPointIds.push_back(pt.id);
    }
  }

  out.allStrings.reserve(working.size());
  for (const WorkingString& ws : working) {
    out.allStrings.push_back(FinalizeWorkingString(ws, arcOptions, squareOptions));
  }

  std::vector<char> consumedByUtilityPipes;
  out.utilityNetwork = detail::BuildUtilityNetwork(utilityShots, out.allStrings, manualPipeLinks,
                                                   &consumedByUtilityPipes);

  out.strings.reserve(out.allStrings.size());
  for (std::size_t si = 0; si < out.allStrings.size(); ++si) {
    const GeneratedString& gs = out.allStrings[si];
    if (si < consumedByUtilityPipes.size() && consumedByUtilityPipes[si] != 0) continue;
    if (gs.vertexCount() >= 2 && detachedKeys.find(gs.stringKey) == detachedKeys.end()) {
      out.strings.push_back(gs);
    }
  }

  return out;
}

std::vector<FieldCodeLibrary> BuiltInClientStandards() {
  std::vector<FieldCodeLibrary> standards;

  // 1. GoSurvey Standard (NCS / APWA)
  FieldCodeLibrary ncs = DefaultFieldCodeLibrary();
  ncs.name = "GoSurvey Standard (NCS / APWA)";
  for (FieldCodeEntry& e : ncs.entries) {
    if (e.labelStyleName.empty()) e.labelStyleName = "Standard";
  }
  standards.push_back(ncs);

  auto applyRule = [](FieldCodeLibrary& lib, std::string_view code, std::string_view layer,
                      std::string_view color, std::string_view linetype, std::string_view blockName,
                      std::string_view labelStyle) {
    for (FieldCodeEntry& e : lib.entries) {
      if (!CodeEqualsIgnoreCase(e.code, code)) continue;
      if (!layer.empty()) e.layer = std::string(layer);
      if (!color.empty()) e.color = std::string(color);
      if (!linetype.empty()) e.linetype = std::string(linetype);
      e.blockName = std::string(blockName);
      if (!labelStyle.empty()) e.labelStyleName = std::string(labelStyle);
      return;
    }
  };

  // 2. State DOT / Highway Standard
  FieldCodeLibrary dot = DefaultFieldCodeLibrary();
  dot.name = "State DOT / Highway Standard";
  for (FieldCodeEntry& e : dot.entries) {
    if (e.layer.rfind("V-ROAD-", 0) == 0) e.layer = "DOT-RDWY-" + e.layer.substr(7);
    else if (e.layer.rfind("V-TOPO-", 0) == 0) e.layer = "DOT-TOPO-" + e.layer.substr(7);
    else if (e.layer.rfind("V-SITE-", 0) == 0) e.layer = "DOT-SITE-" + e.layer.substr(7);
    else if (e.layer.rfind("V-BLDG-", 0) == 0) e.layer = "DOT-BLDG-" + e.layer.substr(7);
    else if (e.layer.rfind("V-STRM-", 0) == 0) e.layer = "DOT-DRNG-" + e.layer.substr(7);
    else if (e.layer.rfind("V-SSWR-", 0) == 0) e.layer = "DOT-SWR-" + e.layer.substr(7);
    else if (e.layer.rfind("V-WATR-", 0) == 0) e.layer = "DOT-WTR-" + e.layer.substr(7);
    else if (e.layer.rfind("V-POWR-", 0) == 0) e.layer = "DOT-UTIL-" + e.layer.substr(7);
    else if (e.layer.rfind("V-CTRL-", 0) == 0) e.layer = "DOT-CTRL-" + e.layer.substr(7);
    else if (e.layer.rfind("V-PROP-", 0) == 0) e.layer = "DOT-ROW-" + e.layer.substr(7);
    else if (!e.layer.empty()) e.layer = "DOT-" + e.layer;
    e.labelStyleName = (e.kind == FeatureKind::Point) ? "Elevation and Description" : "Standard";
  }
  applyRule(dot, "EP", "DOT-RDWY-PAVE", "White", "Continuous", "", "Standard");
  applyRule(dot, "TBC", "DOT-RDWY-CURB", "Yellow", "Continuous", "", "Standard");
  applyRule(dot, "FL", "DOT-RDWY-GUTR", "Cyan", "DASHED", "", "Standard");
  applyRule(dot, "CL", "DOT-RDWY-CNTR", "Red", "CENTER", "", "Standard");
  applyRule(dot, "MH", "DOT-DRNG-STRC", "Green", "Continuous", "DOT_MH", "Elevation and Description");
  applyRule(dot, "CB", "DOT-DRNG-INLT", "Green", "Continuous", "DOT_INLET", "Elevation and Description");
  applyRule(dot, "HYD", "DOT-WTR-HYDR", "Blue", "Continuous", "DOT_HYD", "Description Only");
  applyRule(dot, "PP", "DOT-UTIL-POLE", "Red", "Continuous", "DOT_POLE", "Description Only");
  applyRule(dot, "TREE", "DOT-VEG-TREE", "Green", "Continuous", "DOT_TREE", "Description Only");
  standards.push_back(std::move(dot));

  // 3. Municipal / Utility Standard
  FieldCodeLibrary muni = DefaultFieldCodeLibrary();
  muni.name = "Municipal / Utility Standard";
  for (FieldCodeEntry& e : muni.entries) {
    if (e.layer.rfind("V-", 0) == 0) e.layer = "MUNI-" + e.layer.substr(2);
    else if (!e.layer.empty()) e.layer = "MUNI-" + e.layer;
    e.labelStyleName = (e.kind == FeatureKind::Point) ? "Point#-Elevation-Description" : "Description Only";
  }
  applyRule(muni, "EP", "MUNI-STREET-EP", "Gray", "Continuous", "", "Description Only");
  applyRule(muni, "TBC", "MUNI-STREET-CURB", "Orange", "Continuous", "", "Description Only");
  applyRule(muni, "MH", "MUNI-SEWER-MH", "Magenta", "Continuous", "MUNI_MH", "Point#-Elevation-Description");
  applyRule(muni, "CB", "MUNI-STORM-CB", "Cyan", "Continuous", "MUNI_CB", "Point#-Elevation-Description");
  applyRule(muni, "WV", "MUNI-WATER-VALVE", "Blue", "Continuous", "MUNI_WV", "Point#-Elevation-Description");
  applyRule(muni, "HYD", "MUNI-WATER-HYD", "Blue", "Continuous", "MUNI_HYD", "Description Only");
  applyRule(muni, "PP", "MUNI-ELEC-POLE", "Red", "Continuous", "MUNI_PP", "Description Only");
  standards.push_back(std::move(muni));

  // 4. ALTA / NSPS Land Title Standard
  FieldCodeLibrary alta = DefaultFieldCodeLibrary();
  alta.name = "ALTA / NSPS Land Title Standard";
  for (FieldCodeEntry& e : alta.entries) {
    if (e.layer.rfind("V-BLDG-", 0) == 0) e.layer = "ALTA-BLDG";
    else if (e.layer.rfind("V-PROP-", 0) == 0 || e.layer.rfind("V-CTRL-", 0) == 0) e.layer = "ALTA-BNDY";
    else if (e.layer.rfind("V-ROAD-", 0) == 0) e.layer = "ALTA-PAVE";
    else if (e.layer.rfind("V-SITE-", 0) == 0) e.layer = "ALTA-IMPR";
    else if (e.layer.rfind("V-STRM-", 0) == 0 || e.layer.rfind("V-SSWR-", 0) == 0 ||
             e.layer.rfind("V-WATR-", 0) == 0 || e.layer.rfind("V-POWR-", 0) == 0) e.layer = "ALTA-UTIL";
    else e.layer = "ALTA-TOPO";
    e.labelStyleName = "Description Only";
  }
  applyRule(alta, "BLDG", "ALTA-BLDG", "Yellow", "Continuous", "", "Description Only");
  applyRule(alta, "FNC", "ALTA-FENCE", "Orange", "DASHED", "", "Description Only");
  applyRule(alta, "EP", "ALTA-PAVE", "White", "Continuous", "", "Description Only");
  applyRule(alta, "MH", "ALTA-UTIL", "Cyan", "Continuous", "ALTA_MH", "Description Only");
  applyRule(alta, "IPF", "ALTA-MONUMENT", "Red", "Continuous", "ALTA_MON", "Point#-Elevation-Description");
  applyRule(alta, "IPS", "ALTA-MONUMENT", "Red", "Continuous", "ALTA_MON", "Point#-Elevation-Description");
  standards.push_back(std::move(alta));

  return standards;
}

StandardSwitchPreview PreviewStandardSwitch(const std::vector<SurveyPoint>& points,
                                            const FieldCodeLibrary& fromLibrary,
                                            const FieldCodeLibrary& toLibrary,
                                            const std::unordered_set<std::string>& detachedKeys,
                                            const std::map<int, std::string>& pointCodeOverrides,
                                            DetachedContentPolicy detachedPolicy, bool preserveAliases) {
  FieldCodeLibrary effectiveTarget = toLibrary;
  if (preserveAliases) {
    for (const FieldCodeAlias& al : fromLibrary.aliases) {
      if (!effectiveTarget.FindAlias(al.fromCode) && effectiveTarget.Find(al.toCode) != nullptr) {
        effectiveTarget.SetAlias(al.fromCode, al.toCode);
      }
    }
  }

  const std::unordered_set<std::string> emptyDetached;
  const std::unordered_set<std::string>& afterDetached =
      (detachedPolicy == DetachedContentPolicy::RelinkAll) ? emptyDetached : detachedKeys;

  const FieldToFinishResult before = BuildFieldToFinish(points, fromLibrary, detachedKeys, pointCodeOverrides);
  const FieldToFinishResult after = BuildFieldToFinish(points, effectiveTarget, afterDetached, pointCodeOverrides);

  StandardSwitchPreview preview;
  preview.fromLibraryName = fromLibrary.name;
  preview.toLibraryName = toLibrary.name;
  preview.stringsBefore = before.strings.size();
  preview.stringsAfter = after.strings.size();
  preview.symbolsBefore = before.symbols.size();
  preview.symbolsAfter = after.symbols.size();
  preview.preservedDetachedCount =
      (detachedPolicy == DetachedContentPolicy::PreserveDetached) ? detachedKeys.size() : 0;

  std::unordered_set<int> beforeUnmatched(before.unmatchedPointIds.begin(), before.unmatchedPointIds.end());
  for (int pid : after.unmatchedPointIds) {
    if (beforeUnmatched.find(pid) == beforeUnmatched.end()) ++preview.newlyUnmatchedPoints;
  }

  // Pair before/after assignments by point identity so alias remaps (OLD -> NEW) produce a single row without double counting.
  std::unordered_map<std::size_t, const PointCodeAssignment*> beforeByIdx;
  std::unordered_map<std::size_t, const PointCodeAssignment*> afterByIdx;
  beforeByIdx.reserve(before.pointAssignments.size());
  afterByIdx.reserve(after.pointAssignments.size());
  for (const PointCodeAssignment& pa : before.pointAssignments) {
    if (!pa.primaryCode.empty()) beforeByIdx[pa.pointIndex] = &pa;
  }
  for (const PointCodeAssignment& pa : after.pointAssignments) {
    if (!pa.primaryCode.empty()) afterByIdx[pa.pointIndex] = &pa;
  }

  std::map<std::pair<std::string, std::string>, std::size_t> pairCounts;
  for (std::size_t ptIdx = 0; ptIdx < points.size(); ++ptIdx) {
    const auto bit = beforeByIdx.find(ptIdx);
    const auto ait = afterByIdx.find(ptIdx);
    if (bit == beforeByIdx.end() && ait == afterByIdx.end()) continue;
    const std::string bCode = (bit != beforeByIdx.end()) ? UpperAscii(bit->second->primaryCode) : std::string();
    const std::string aCode = (ait != afterByIdx.end()) ? UpperAscii(ait->second->primaryCode) : std::string();
    ++pairCounts[{bCode, aCode}];
  }

  auto normLayer = [](const FieldCodeEntry* e) -> std::string {
    if (!e) return "";
    return e->layer.empty() ? "0" : e->layer;
  };
  auto normLt = [](const FieldCodeEntry* e) -> std::string {
    if (!e) return "";
    return e->linetype.empty() ? "ByLayer" : e->linetype;
  };

  for (const auto& [codePair, count] : pairCounts) {
    const std::string& bCode = codePair.first;
    const std::string& aCode = codePair.second;
    const FieldCodeEntry* fe = bCode.empty() ? nullptr : fromLibrary.Find(bCode);
    const FieldCodeEntry* te = aCode.empty() ? nullptr : effectiveTarget.Find(aCode);

    StandardCodeDiff diff;
    if (!bCode.empty() && !aCode.empty() && bCode != aCode) {
      diff.code = bCode + " -> " + aCode;
    } else {
      diff.code = !bCode.empty() ? bCode : aCode;
    }
    diff.shotCount = count;
    diff.fromLayer = normLayer(fe);
    diff.toLayer = normLayer(te);
    diff.fromLinetype = normLt(fe);
    diff.toLinetype = normLt(te);
    diff.fromSymbol = fe ? fe->blockName : "";
    diff.toSymbol = te ? te->blockName : "";
    diff.fromLabelStyle = fe ? fe->labelStyleName : "";
    // An empty target labelStyleName leaves existing point label styles intact during rebuild.
    diff.toLabelStyle = te ? (!te->labelStyleName.empty() ? te->labelStyleName : diff.fromLabelStyle) : "";
    diff.matchedInTarget = (te != nullptr);

    const bool layerDiff = diff.fromLayer != diff.toLayer;
    const bool symDiff = diff.fromSymbol != diff.toSymbol;
    const bool ltDiff = diff.fromLinetype != diff.toLinetype;
    const bool lblDiff = diff.fromLabelStyle != diff.toLabelStyle;
    const bool otherEntryDiff =
        fe && te &&
        (fe->kind != te->kind || fe->color != te->color || std::abs(fe->blockScale - te->blockScale) > 1e-9 ||
         fe->breakline != te->breakline || fe->connect3d != te->connect3d ||
         fe->arcFit != te->arcFit || fe->squareCorners != te->squareCorners ||
         fe->utilityStructure != te->utilityStructure || fe->treeFeature != te->treeFeature ||
         (!te->pointStyleName.empty() && fe->pointStyleName != te->pointStyleName) ||
         fe->fullDescription != te->fullDescription);
    const bool codeRemapped = (!bCode.empty() && !aCode.empty() && bCode != aCode) || (fe == nullptr && te != nullptr);
    diff.changed = !diff.matchedInTarget || codeRemapped || layerDiff || symDiff || ltDiff || lblDiff || otherEntryDiff;

    if (layerDiff) ++preview.layerChanges;
    if (symDiff) ++preview.symbolChanges;
    if (ltDiff) ++preview.linetypeChanges;
    if (lblDiff) ++preview.labelStyleChanges;
    preview.codeDiffs.push_back(std::move(diff));
  }

  return preview;
}

}  // namespace GoSurvey::Survey::f2f

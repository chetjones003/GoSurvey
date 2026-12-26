// What in a traverse's raw observations deserves a second look: rounds that disagree with themselves,
// lines whose two ends disagree, and the sights the adjustment flagged.
#include "GoSurvey/Survey/TraverseCalc.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

namespace {

constexpr double kDegToRad = 3.14159265358979323846 / 180.0;

struct Shot {
    std::size_t setIndex = 0;
    bool isF2 = false;
    bool enabled = true;
    double hz = 0.0;  ///< Face-1 frame, degrees.
    double va = 90.0; ///< Face-1 zenith, degrees.
    bool hasVa = true;
    double dist = 0.0;
    bool hasHt = false;
    double ht = 0.0;
    bool hasPc = false;
    double pc = 0.0;
    bool hasHi = false;
    double hi = 0.0;
};

std::vector<Shot> ShotsOf(const std::vector<TraverseMeasSet>& round) {
    std::vector<Shot> shots;
    for (std::size_t i = 0; i < round.size(); ++i) {
        const TraverseMeasSet& s = round[i];
        if (s.hasF1)
            shots.push_back({i, false, s.f1Enabled, s.f1HzDec, s.f1VaDec, s.f1HasZenith,
                             s.f1Sd > 0.0 ? s.f1Sd + (s.hasF1PrismConstant ? s.f1PrismConstant : 0.0) : 0.0,
                             s.hasF1TargetHeight, s.f1TargetHeight, s.hasF1PrismConstant, s.f1PrismConstant,
                             s.hasF1InstrumentHeight, s.f1InstrumentHeight});
        if (s.hasF2)
            shots.push_back({i, true, s.f2Enabled, TraverseNormBearing(s.f2HzDec + 180.0), 360.0 - s.f2VaDec, s.f2HasZenith,
                             s.f2Sd > 0.0 ? s.f2Sd + (s.hasF2PrismConstant ? s.f2PrismConstant : 0.0) : 0.0,
                             s.hasF2TargetHeight, s.f2TargetHeight, s.hasF2PrismConstant, s.f2PrismConstant,
                             s.hasF2InstrumentHeight, s.f2InstrumentHeight});
    }
    return shots;
}

/// The first shot in use whose height or prism differs from the first one in use, or null.
const Shot* FirstChange(const std::vector<Shot>& shots, bool Shot::*has, double Shot::*value) {
    const Shot* first = nullptr;
    for (const Shot& s : shots) {
        if (!s.enabled || !(s.*has)) continue;
        if (!first) first = &s;
        else if (std::abs(s.*value - first->*value) > 1e-6) return &s;
    }
    return nullptr;
}

/// Mean horizontal distance and mark-to-mark height difference of a round's shots in use.
struct Line {
    bool hasDistance = false;
    bool hasHeight = false;
    double distance = 0.0;
    double height = 0.0;
};

Line LineOf(const std::vector<TraverseMeasSet>& round, bool hasHi, double hi) {
    Line line;
    int n = 0;
    bool heights = true;
    for (const Shot& s : ShotsOf(round)) {
        if (!s.enabled || s.dist <= 0.0 || !s.hasVa) continue;
        ++n;
        line.distance += s.dist * std::sin(s.va * kDegToRad);
        line.height += s.dist * std::cos(s.va * kDegToRad) + (s.hasHi ? s.hi : hi) - s.ht;
        heights = heights && (s.hasHi || hasHi) && s.hasHt;
    }
    if (n == 0) return line;
    line.distance /= n;
    line.height /= n;
    line.hasDistance = true;
    line.hasHeight = heights;
    return line;
}

int OccupiedStation(const TraverseData& td, std::size_t legIndex) {
    return legIndex == 0 ? td.startStationId : td.legs[legIndex - 1].stationId;
}

void ReviewRound(const std::vector<TraverseMeasSet>& round, const TraverseReviewLimits& limits, TraverseFinding base,
                 std::vector<TraverseFinding>& out) {
    using Kind = TraverseFinding::Kind;
    const std::vector<Shot> shots = ShotsOf(round);
    const auto add = [&](Kind kind, std::size_t setIndex, bool isF2, double value, double limit) {
        TraverseFinding f = base;
        f.kind = kind;
        f.setIndex = setIndex;
        f.isF2 = isF2;
        f.value = value;
        f.limit = limit;
        out.push_back(f);
    };
    if (const Shot* s = FirstChange(shots, &Shot::hasHt, &Shot::ht)) add(Kind::RodHeightChanged, s->setIndex, s->isF2, s->ht, 0.0);
    if (const Shot* s = FirstChange(shots, &Shot::hasPc, &Shot::pc)) add(Kind::PrismChanged, s->setIndex, s->isF2, s->pc, 0.0);

    const std::vector<TraverseShotOffset> offsets = TraverseRoundOffsets(round);
    const auto spread = [&](Kind kind, double TraverseShotOffset::*value, bool TraverseShotOffset::*has, double limit) {
        const TraverseShotOffset* worst = nullptr;
        double low = 0.0, high = 0.0;
        for (const TraverseShotOffset& o : offsets) {
            const TraverseMeasSet& s = round[o.setIndex];
            if (!(o.isF2 ? s.f2Enabled : s.f1Enabled) || (has && !(o.*has))) continue;
            low = std::min(low, o.*value);
            high = std::max(high, o.*value);
            if (!worst || std::abs(o.*value) > std::abs(worst->*value)) worst = &o;
        }
        if (worst && high - low > limit) add(kind, worst->setIndex, worst->isF2, high - low, limit);
    };
    spread(Kind::HzSpread, &TraverseShotOffset::hzSec, nullptr, limits.hzSec);
    spread(Kind::ZenithSpread, &TraverseShotOffset::vaSec, &TraverseShotOffset::hasVa, limits.vaSec);
    spread(Kind::DistanceSpread, &TraverseShotOffset::dist, &TraverseShotOffset::hasDist, limits.dist);
}

}  // namespace

TraverseReviewLimits TraverseReviewLimitsFor(double metersPerUnit) {
    TraverseReviewLimits limits;
    if (metersPerUnit > 0.0) {
        const double feet = 0.3048 / metersPerUnit;
        limits.dist *= feet;
        limits.height *= feet;
    }
    return limits;
}

int TraverseBacksightStation(const TraverseData& td, std::size_t legIndex) {
    if (legIndex >= td.legs.size()) return 0;
    if (td.legs[legIndex].backsightStationId != 0) return td.legs[legIndex].backsightStationId;
    return legIndex == 0 ? 0 : OccupiedStation(td, legIndex - 1);
}

std::vector<TraverseShotOffset> TraverseRoundOffsets(const std::vector<TraverseMeasSet>& round) {
    const std::vector<Shot> shots = ShotsOf(round);
    std::vector<double> hz;
    double vaSum = 0.0, distSum = 0.0;
    int distCount = 0, vaCount = 0;
    for (const Shot& s : shots) {
        if (!s.enabled) continue;
        hz.push_back(s.hz);
        if (s.hasVa) { vaSum += s.va; ++vaCount; }
        if (s.dist > 0.0) { distSum += s.dist; ++distCount; }
    }
    std::vector<TraverseShotOffset> offsets;
    if (hz.size() < 2) return offsets;
    const bool sameRod = FirstChange(shots, &Shot::hasHt, &Shot::ht) == nullptr;
    const double hzMean = TraverseMeanCircleDeg(hz);
    const double vaMean = vaCount > 0 ? vaSum / vaCount : 0.0;
    for (const Shot& s : shots) {
        TraverseShotOffset o;
        o.setIndex = s.setIndex;
        o.isF2 = s.isF2;
        o.hzSec = std::remainder(s.hz - hzMean, 360.0) * 3600.0;
        o.hasVa = sameRod && s.hasVa && vaCount >= 2;
        if (o.hasVa) o.vaSec = (s.va - vaMean) * 3600.0;
        o.hasDist = s.dist > 0.0 && distCount >= 2;
        if (o.hasDist) o.dist = s.dist - distSum / distCount;
        offsets.push_back(o);
    }
    return offsets;
}

std::vector<TraverseFinding> ReviewTraverse(const TraverseData& td, const LsaResult* adjustment) {
    using Kind = TraverseFinding::Kind;
    const TraverseReviewLimits limits = TraverseReviewLimitsFor(td.metersPerUnit);
    std::vector<TraverseFinding> findings;
    for (std::size_t li = 0; li < td.legs.size(); ++li) {
        const TraverseLeg& leg = td.legs[li];
        TraverseFinding base;
        base.fromId = OccupiedStation(td, li);
        base.legIndex = static_cast<int>(li);
        base.toId = leg.stationId;
        ReviewRound(leg.rawSets, limits, base, findings);
        base.toId = TraverseBacksightStation(td, li);
        base.backsight = true;
        ReviewRound(leg.backsightRawSets, limits, base, findings);

        // This setup's backsight looks back along the leg before it: the same line from its other end.
        if (li == 0 || base.toId != OccupiedStation(td, li - 1)) continue;
        const TraverseLeg& before = td.legs[li - 1];
        const Line there = LineOf(before.rawSets, before.hasInstrumentHeight, before.instrumentHeight);
        const Line back = LineOf(leg.backsightRawSets, leg.hasInstrumentHeight, leg.instrumentHeight);
        if (!there.hasDistance || !back.hasDistance) continue;
        base.fromId = OccupiedStation(td, li - 1);
        base.toId = before.stationId;
        base.legIndex = static_cast<int>(li) - 1;
        base.backsight = false;
        const double dist = std::abs(there.distance - back.distance);
        if (dist > limits.dist) {
            base.kind = Kind::BothEndsDistance;
            base.value = dist;
            base.limit = limits.dist;
            findings.push_back(base);
        }
        if (!there.hasHeight || !back.hasHeight) continue;
        // Curvature and refraction lower the sighted height from both ends, so they add instead of cancelling.
        const double radius = kTraverseEarthRadiusM / (td.metersPerUnit > 0.0 ? td.metersPerUnit : 0.3048);
        const double curvature = td.applyCurvRefCorr
            ? (1.0 - td.refractionCoeff) * there.distance * there.distance / (2.0 * radius) : 0.0;
        const double height = std::abs(there.height + back.height + 2.0 * curvature);
        if (height > limits.height) {
            base.kind = Kind::BothEndsHeight;
            base.value = height;
            base.limit = limits.height;
            findings.push_back(base);
        }
    }
    for (std::size_t si = 0; si < td.sideShots.size(); ++si) {
        const auto& side = td.sideShots[si];
        TraverseFinding base;
        base.fromId = side.atStationId;
        base.toId = side.stationId;
        base.sideIndex = static_cast<int>(si);
        ReviewRound(side.rawSets, limits, base, findings);
    }
    if (adjustment && adjustment->ok) {
        std::map<std::pair<int, int>, double> worst;
        for (const LsaMeasResidual& r : adjustment->measResiduals) {
            if (!r.flagged) continue;
            const int from = r.atStationId > 0 ? r.atStationId : r.fromStationId;
            double& value = worst[{from, r.toStationId}];
            value = std::max(value, std::abs(r.stdResidual));
        }
        for (const auto& [sight, value] : worst) {
            TraverseFinding f;
            f.kind = Kind::Residual;
            f.fromId = sight.first;
            f.toId = sight.second;
            f.value = value;
            f.limit = 3.0;
            findings.push_back(f);
        }
    }
    const auto weight = [](const TraverseFinding& f) { return f.limit > 0.0 ? f.value / f.limit : 1.0; };
    std::stable_sort(findings.begin(), findings.end(),
                     [&](const TraverseFinding& a, const TraverseFinding& b) { return weight(a) > weight(b); });
    return findings;
}

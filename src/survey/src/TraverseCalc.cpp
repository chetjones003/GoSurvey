#include "GoSurvey/Survey/TraverseCalc.hpp"
#include <GoSurvey/Core/NumFormat.hpp>

#include "GoSurvey/Survey/EcefTransform.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <string>
#include <unordered_map>

static constexpr double kDeg2Rad = 3.14159265358979323846 / 180.0;

// ------------------------------------------------------------------ parsing --

bool TraverseParseAngle(const std::string& raw, double* degreesOut) {
    if (!degreesOut)
        return false;

    // Strip leading/trailing whitespace
    size_t s = 0, e = raw.size();
    while (s < e && std::isspace(static_cast<unsigned char>(raw[s]))) ++s;
    while (e > s && std::isspace(static_cast<unsigned char>(raw[e - 1]))) --e;
    if (s >= e)
        return false;

    const std::string t = raw.substr(s, e - s);

    // Try decimal degrees first: plain floating-point number (may be negative)
    char* end = nullptr;
    double val = std::strtod(t.c_str(), &end);
    // Skip trailing whitespace after number
    while (end && std::isspace(static_cast<unsigned char>(*end))) ++end;
    if (end && *end == '\0') {
        *degreesOut = val;
        return true;
    }

    // DMS formats: 45d30m10.5s  /  45D30M10S  /  45°30'10"  /  45d30m (no seconds)
    // Accept negative prefix.
    bool neg = false;
    size_t pos = 0;
    if (pos < t.size() && t[pos] == '-') { neg = true; ++pos; }
    else if (pos < t.size() && t[pos] == '+') { ++pos; }

    auto readNum = [&](double* out) -> bool {
        if (pos >= t.size())
            return false;
        char* ep = nullptr;
        double n = std::strtod(t.c_str() + pos, &ep);
        if (!ep || ep == t.c_str() + pos)
            return false;
        pos = static_cast<size_t>(ep - t.c_str());
        *out = n;
        return true;
    };
    auto skipDelim = [&](const char* delims) -> bool {
        if (pos >= t.size())
            return false;
        unsigned char c = static_cast<unsigned char>(t[pos]);
        while (delims && *delims) {
            if (c == static_cast<unsigned char>(*delims)) { ++pos; return true; }
            ++delims;
        }
        // Also accept degree symbol UTF-8 0xC2 0xB0 as degree delimiter
        if (c == 0xC2u && pos + 1 < t.size() &&
            static_cast<unsigned char>(t[pos + 1]) == 0xB0u) {
            pos += 2;
            return true;
        }
        return false;
    };

    double deg = 0.0, min = 0.0, sec = 0.0;
    if (!readNum(&deg))
        return false;
    if (!skipDelim("dD"))
        return false;

    if (!readNum(&min))
        return false;
    skipDelim("mM'");

    // Seconds optional
    if (pos < t.size()) {
        readNum(&sec);
        skipDelim("sS\"");
    }

    // Skip remaining whitespace / junk
    while (pos < t.size() && std::isspace(static_cast<unsigned char>(t[pos]))) ++pos;
    if (pos != t.size())
        return false; // unexpected trailing characters

    double result = deg + min / 60.0 + sec / 3600.0;
    *degreesOut = neg ? -result : result;
    return true;
}


// ----------------------------------------------------------------- math helpers --

double TraverseNormBearing(double deg) {
    deg = std::fmod(deg, 360.0);
    if (deg < 0.0)
        deg += 360.0;
    return deg;
}

double TraverseReduceToHoriz(double slopeDist, double angleDeg, bool isZenith) {
    if (isZenith)
        return slopeDist * std::sin(angleDeg * kDeg2Rad);
    return slopeDist * std::cos(angleDeg * kDeg2Rad);
}

double TraverseReduceToVert(double slopeDist, double angleDeg, bool isZenith) {
    if (isZenith)
        return slopeDist * std::cos(angleDeg * kDeg2Rad);
    return slopeDist * std::sin(angleDeg * kDeg2Rad);
}

double TraverseSlopeFromHoriz(double horizDist, double angleDeg, bool isZenith) {
    // horiz = slope * sin(zenith)  (or slope * cos(elevation))  ->  invert.
    const double factor = isZenith ? std::sin(angleDeg * kDeg2Rad)
                                   : std::cos(angleDeg * kDeg2Rad);
    if (std::abs(factor) < 1e-10)
        return 0.0;  // near-horizontal zenith / near-vertical elevation: undefined.
    return horizDist / factor;
}

StatSummary ComputeStats(const std::vector<double>& samples) {
    StatSummary s;
    s.n = static_cast<int>(samples.size());
    if (s.n == 0)
        return s;
    for (double x : samples)
        s.sum += x;
    s.mean = s.sum / s.n;
    if (s.n >= 2) {
        double sq = 0.0;
        for (double x : samples) {
            const double d = x - s.mean;
            sq += d * d;
        }
        s.stddev = std::sqrt(sq / (s.n - 1));
    }
    return s;
}

double TraverseMeanCircleDeg(const std::vector<double>& readingsDeg) {
    if (readingsDeg.empty()) return 0.0;
    double sum = 0.0;
    for (double r : readingsDeg) sum += std::remainder(r - readingsDeg.front(), 360.0);
    return TraverseNormBearing(readingsDeg.front() + sum / static_cast<double>(readingsDeg.size()));
}

double TraverseAverageFaceHoriz(double face1Deg, double face2Deg) {
    // F2 should be ~ F1 ± 180°. Adjust F2 by +180° to bring it onto the same scale as F1.
    double adj2 = std::fmod(face2Deg + 180.0, 360.0);
    if (adj2 < 0.0)
        adj2 += 360.0;
    double diff = adj2 - face1Deg;
    // Normalize to (-180, +180]
    while (diff > 180.0)  diff -= 360.0;
    while (diff <= -180.0) diff += 360.0;
    return TraverseNormBearing(face1Deg + diff * 0.5);
}

double TraverseAverageFaceZenith(double face1Deg, double face2Deg) {
    // For zenith angles: F1 + F2 = 360° when there is no vertical index error.
    return (face1Deg + (360.0 - face2Deg)) * 0.5;
}

double TraverseAverageFaceElevation(double face1Deg, double face2Deg) {
    return (face1Deg + face2Deg) * 0.5;
}


// ------------------------------------------------------------------ formatting --

std::string TraverseFormatBearing(double bearingDeg) {
    double b = std::fmod(bearingDeg, 360.0);
    if (b < 0.0)
        b += 360.0;
    // Whole tenths of a second, so seconds carry and never print as 60.0.
    const int tenths = static_cast<int>(std::lround(b * 36000.0)) % 12960000;
    char buf[32];
    PrintRounded(buf, sizeof(buf), "%03d\xc2\xb0%02d'%04.1f\"", tenths / 36000, tenths / 600 % 60, (tenths % 600) / 10.0);
    return std::string(buf);
}

std::string TraverseFormatDist(double val) {
    char buf[32];
    PrintRounded(buf, sizeof(buf), "%.4f", val);
    return std::string(buf);
}


// ------------------------------------------------------------------ reduction --

void ReduceLegFromSets(TraverseLeg& leg) {
    if (leg.rawSets.empty())
        return;  // manually entered leg — nothing to reduce.

    // Average the literal per-face circle readings / zenith angles / slope
    // distances over the enabled sets that carry that face.
    auto meanOf = [](const std::vector<double>& v) -> double {
        if (v.empty()) return 0.0;
        double s = 0.0;
        for (double x : v) s += x;
        return s / static_cast<double>(v.size());
    };

    std::vector<double> f1Hz, f1Va, f1Sd, f2Hz, f2Va, f2Sd;
    std::vector<double> targetHeights;
    double prismConstantSum = 0.0;
    bool anyPrismConstant = false;
    for (const TraverseMeasSet& s : leg.rawSets) {
        if (s.hasF1 && s.f1Enabled) {
            f1Hz.push_back(s.f1HzDec);
            if (s.f1HasZenith) f1Va.push_back(s.f1VaDec);
            if (s.f1Sd > 0.0) f1Sd.push_back(s.f1Sd);
            if (s.hasF1TargetHeight) targetHeights.push_back(s.f1TargetHeight);
            if (s.hasF1PrismConstant && s.f1Sd > 0.0) {
                prismConstantSum += s.f1PrismConstant;
                anyPrismConstant = true;
            }
        }
        if (s.hasF2 && s.f2Enabled) {
            f2Hz.push_back(s.f2HzDec);
            if (s.f2HasZenith) f2Va.push_back(s.f2VaDec);
            if (s.f2Sd > 0.0) f2Sd.push_back(s.f2Sd);
            if (s.hasF2TargetHeight) targetHeights.push_back(s.f2TargetHeight);
            if (s.hasF2PrismConstant && s.f2Sd > 0.0) {
                prismConstantSum += s.f2PrismConstant;
                anyPrismConstant = true;
            }
        }
    }

    const bool hasF1 = !f1Hz.empty();
    const bool hasF2 = !f2Hz.empty();
    leg.hasFace1 = hasF1;
    leg.hasFace2 = hasF2;
    if (!hasF1 && !hasF2) {
        leg.hasHorizAngle = false;
        leg.hasVertAngle  = false;
        leg.hasSlopeDist  = false;
        leg.prismConstant = leg.fallbackPrismConstant.value_or(0.0);
        leg.hasPrismConstant = leg.prismConstant != 0.0;
        leg.targetHeight = leg.fallbackTargetHeight.value_or(0.0);
        leg.hasTargetHeight = leg.fallbackTargetHeight.has_value();
        return;
    }

    // Recompute backsight circle reading from enabled backsight raw sets when present,
    // matching the faces active on the foresight (identical to FbkImport's BacksightCircle).
    if (!leg.backsightRawSets.empty()) {
        std::vector<double> bsF1, bsF2;
        for (const TraverseMeasSet& b : leg.backsightRawSets) {
            if (b.hasF1 && b.f1Enabled) bsF1.push_back(b.f1HzDec);
            if (b.hasF2 && b.f2Enabled) bsF2.push_back(b.f2HzDec);
        }
        const bool useBsF1 = hasF1 && !bsF1.empty();
        const bool useBsF2 = hasF2 && !bsF2.empty();
        if (useBsF1 && useBsF2) {
            leg.backsightCircleDeg = TraverseAverageFaceHoriz(TraverseMeanCircleDeg(bsF1), TraverseMeanCircleDeg(bsF2));
            leg.hasBacksightCircle = true;
        } else if (useBsF1) {
            leg.backsightCircleDeg = TraverseMeanCircleDeg(bsF1);
            leg.hasBacksightCircle = true;
        } else if (useBsF2) {
            leg.backsightCircleDeg = TraverseNormBearing(TraverseMeanCircleDeg(bsF2) + 180.0);
            leg.hasBacksightCircle = true;
        }
    }

    const double bs = leg.hasBacksightCircle ? leg.backsightCircleDeg : 0.0;

    // --- Horizontal: face-average circle readings, then subtract backsight. ---
    const double avgF1Hz = TraverseMeanCircleDeg(f1Hz);
    const double avgF2Hz = TraverseMeanCircleDeg(f2Hz);
    double faceHz;
    if (hasF1 && hasF2)
        faceHz = TraverseAverageFaceHoriz(avgF1Hz, avgF2Hz);
    else if (hasF1)
        faceHz = avgF1Hz;
    else
        faceHz = TraverseNormBearing(avgF2Hz + 180.0);  // F2 only: onto the F1 frame.

    leg.horizAngleDeg = TraverseNormBearing(faceHz - bs);
    leg.hasHorizAngle = true;
    leg.horizAngleBuf = TraverseFormatDist(leg.horizAngleDeg);

    if (hasF1) {
        leg.face1HorizDeg = TraverseNormBearing(avgF1Hz - bs);
        leg.face1HorizBuf = TraverseFormatDist(leg.face1HorizDeg);
    }
    if (hasF2) {
        leg.face2HorizDeg = TraverseNormBearing(avgF2Hz - bs);
        leg.face2HorizBuf = TraverseFormatDist(leg.face2HorizDeg);
    }

    // --- Zenith: face-average (FBK vertical circle readings are zenith). ---
    const double avgF1Va = meanOf(f1Va);
    const double avgF2Va = meanOf(f2Va);
    if (!f1Va.empty() && !f2Va.empty())
        leg.vertAngleDeg = TraverseAverageFaceZenith(avgF1Va, avgF2Va);
    else if (!f1Va.empty())
        leg.vertAngleDeg = avgF1Va;
    else if (!f2Va.empty())
        leg.vertAngleDeg = 360.0 - avgF2Va;  // F2 only: onto the F1 frame, as for the circle above.
    leg.isZenithAngle = true;
    leg.hasVertAngle = !f1Va.empty() || !f2Va.empty();
    leg.vertAngleBuf = leg.hasVertAngle ? TraverseFormatDist(leg.vertAngleDeg) : std::string();
    if (!f1Va.empty()) { leg.face1VertDeg = avgF1Va; leg.face1VertBuf = TraverseFormatDist(avgF1Va); }
    if (!f2Va.empty()) { leg.face2VertDeg = avgF2Va; leg.face2VertBuf = TraverseFormatDist(avgF2Va); }

    // --- Slope distance: mean across all faces' distances. ---
    std::vector<double> allSd = f1Sd;
    allSd.insert(allSd.end(), f2Sd.begin(), f2Sd.end());
    const double sd = meanOf(allSd);
    if (sd > 0.0) {
        leg.slopeDist    = sd;
        leg.hasSlopeDist = true;
    } else {
        leg.hasSlopeDist = false;
    }

    // --- Prism constant: mean effective offset across all face observations ---
    // Observations without a prism constant contribute 0 so mean(sd) + mean(pc) == mean(sd + pc).
    if (anyPrismConstant && !allSd.empty()) {
        leg.prismConstant = prismConstantSum / static_cast<double>(allSd.size());
        leg.hasPrismConstant = (std::abs(leg.prismConstant) > 1e-12);
    } else {
        leg.prismConstant = leg.fallbackPrismConstant.value_or(0.0);
        leg.hasPrismConstant = leg.prismConstant != 0.0;
    }

    // --- Target height: mean of supplied per-observation target heights ---
    // Heights change the elevation only as a pair when instrument height is known.
    const bool hasHi = leg.hasInstrumentHeight || (leg.instrumentHeight != 0.0);
    if (!targetHeights.empty() && hasHi) {
        leg.targetHeight = meanOf(targetHeights);
        leg.hasTargetHeight = true;
    } else {
        leg.targetHeight = leg.fallbackTargetHeight.value_or(0.0);
        leg.hasTargetHeight = leg.fallbackTargetHeight.has_value();
    }
}


void ReduceSideShotFromSets(TraverseSideShot& ss) {
    if (ss.rawSets.empty()) return;
    TraverseLeg tmp;
    tmp.backsightCircleDeg = ss.backsightCircleDeg;
    tmp.hasBacksightCircle = ss.hasBacksightCircle;
    tmp.instrumentHeight = ss.instrumentHeight;
    tmp.hasInstrumentHeight = ss.hasInstrumentHeight;
    tmp.fallbackTargetHeight = ss.fallbackTargetHeight;
    tmp.fallbackPrismConstant = ss.fallbackPrismConstant;
    tmp.rawSets = ss.rawSets;
    ReduceLegFromSets(tmp);
    ss.horizAngleDeg = tmp.horizAngleDeg;
    ss.hasHorizAngle = tmp.hasHorizAngle;
    ss.horizAngleBuf = tmp.horizAngleBuf;
    ss.vertAngleDeg = tmp.vertAngleDeg;
    ss.hasVertAngle = tmp.hasVertAngle;
    ss.vertAngleBuf = tmp.vertAngleBuf;
    ss.isZenithAngle = tmp.isZenithAngle;
    ss.slopeDist = tmp.slopeDist;
    ss.hasSlopeDist = tmp.hasSlopeDist;
    ss.prismConstant = tmp.prismConstant;
    ss.hasPrismConstant = tmp.hasPrismConstant;
    ss.targetHeight = tmp.targetHeight;
    ss.hasTargetHeight = tmp.hasTargetHeight;
}


TraverseLegDiagnostics ComputeLegDiagnostics(const TraverseLeg& leg) {
    TraverseLegDiagnostics d;
    bool haveTh = false, havePc = false;
    double firstTh = 0.0, firstPc = 0.0;
    double minSd = 0.0, maxSd = 0.0;
    int sdCount = 0;

    auto noteMeta = [&](bool hasTh, double th, bool hasPc, double pc, double sd) {
        if (hasTh) {
            if (!haveTh) { haveTh = true; firstTh = th; }
            else if (std::abs(th - firstTh) > 1e-6) d.targetHeightVaries = true;
        }
        if (hasPc) {
            if (!havePc) { havePc = true; firstPc = pc; }
            else if (std::abs(pc - firstPc) > 1e-6) d.prismConstantVaries = true;
        }
        if (sd > 0.0) {
            const double corr = sd + (hasPc ? pc : 0.0);
            if (sdCount == 0) { minSd = maxSd = corr; }
            else { minSd = std::min(minSd, corr); maxSd = std::max(maxSd, corr); }
            ++sdCount;
        }
    };

    std::vector<double> allHzF1Frame;
    std::vector<double> allVaF1Frame;
    for (const TraverseMeasSet& s : leg.rawSets) {
        if (s.hasF1) {
            if (s.f1Enabled) {
                ++d.activeF1;
                allHzF1Frame.push_back(s.f1HzDec);
                if (s.f1HasZenith) allVaF1Frame.push_back(s.f1VaDec);
                noteMeta(s.hasF1TargetHeight, s.f1TargetHeight, s.hasF1PrismConstant, s.f1PrismConstant, s.f1Sd);
            } else {
                ++d.disabledCount;
            }
        }
        if (s.hasF2) {
            if (s.f2Enabled) {
                ++d.activeF2;
                allHzF1Frame.push_back(TraverseNormBearing(s.f2HzDec + 180.0));
                if (s.f2HasZenith) allVaF1Frame.push_back(360.0 - s.f2VaDec);
                noteMeta(s.hasF2TargetHeight, s.f2TargetHeight, s.hasF2PrismConstant, s.f2PrismConstant, s.f2Sd);
            } else {
                ++d.disabledCount;
            }
        }
    }
    if (allHzF1Frame.size() >= 2) {
        const double meanHz = TraverseMeanCircleDeg(allHzF1Frame);
        double minOff = 0.0, maxOff = 0.0;
        for (size_t i = 0; i < allHzF1Frame.size(); ++i) {
            const double off = std::remainder(allHzF1Frame[i] - meanHz, 360.0) * 3600.0;
            if (i == 0) { minOff = maxOff = off; }
            else { minOff = std::min(minOff, off); maxOff = std::max(maxOff, off); }
        }
        d.maxHzSpreadSec = maxOff - minOff;
        d.hasHzSpread = true;
    }
    if (allVaF1Frame.size() >= 2) {
        double minVa = allVaF1Frame[0], maxVa = allVaF1Frame[0];
        for (size_t i = 1; i < allVaF1Frame.size(); ++i) {
            minVa = std::min(minVa, allVaF1Frame[i]);
            maxVa = std::max(maxVa, allVaF1Frame[i]);
        }
        d.maxVaSpreadSec = (maxVa - minVa) * 3600.0;
        d.hasVaSpread = true;
    }
    if (sdCount >= 2) {
        d.maxSdSpread = maxSd - minSd;
        d.hasSdSpread = true;
    }
    for (const TraverseMeasSet& b : leg.backsightRawSets) {
        if (b.hasF1) { if (b.f1Enabled) ++d.activeBsF1; else ++d.disabledBsCount; }
        if (b.hasF2) { if (b.f2Enabled) ++d.activeBsF2; else ++d.disabledBsCount; }
    }
    return d;
}


const std::string* TraverseStationName(const TraverseData& td, int stationId) {
    for (const auto& entry : td.stationNames)
        if (entry.first == stationId) return &entry.second;
    return nullptr;
}


void TraverseSetStationName(TraverseData& td, int stationId, const std::string& name) {
    if (name.empty()) return;
    for (auto& entry : td.stationNames) {
        if (entry.first == stationId) { entry.second = name; return; }
    }
    td.stationNames.emplace_back(stationId, name);
}


double TraverseConvertImportedUnits(TraverseData& td, double metersPerUnit) {
    if (!(metersPerUnit > 0.0)) return 1.0;
    auto isFoot = [](double m) { return std::abs(m - 0.3048) < 1e-5; };  // international or US survey
    const double f = !td.importedFromMetric && isFoot(td.metersPerUnit) && isFoot(metersPerUnit)
                         ? 1.0 : td.metersPerUnit / metersPerUnit;
    td.metersPerUnit = metersPerUnit;
    if (f == 1.0) return f;
    auto scale = [f](auto&... v) { ((v *= f), ...); };
    auto scaleSets = [&](std::vector<TraverseMeasSet>& sets) {
        for (TraverseMeasSet& s : sets)
            scale(s.f1Sd, s.f2Sd, s.f1InstrumentHeight, s.f2InstrumentHeight,
                  s.f1TargetHeight, s.f2TargetHeight, s.f1PrismConstant, s.f2PrismConstant);
    };
    scale(td.startEasting, td.startNorthing, td.startElevation, td.endEasting, td.endNorthing, td.endElevation);
    for (TraverseLeg& leg : td.legs) {
        if (leg.fallbackTargetHeight) scale(*leg.fallbackTargetHeight);
        if (leg.fallbackPrismConstant) scale(*leg.fallbackPrismConstant);
        scale(leg.horizDist, leg.slopeDist, leg.prismConstant, leg.prismError, leg.poleError,
              leg.instrumentHeight, leg.targetHeight);
        if (leg.hasTsWeights) scale(leg.tsWeights.sigmaDistConstFt);
        scaleSets(leg.rawSets);
        scaleSets(leg.backsightRawSets);
    }
    for (TraverseSideShot& ss : td.sideShots) {
        if (ss.fallbackTargetHeight) scale(*ss.fallbackTargetHeight);
        if (ss.fallbackPrismConstant) scale(*ss.fallbackPrismConstant);
        scale(ss.horizDist, ss.slopeDist, ss.prismConstant, ss.knownEasting, ss.knownNorthing,
              ss.instrumentHeight, ss.targetHeight);
        scaleSets(ss.rawSets);
    }
    for (NetworkStation& st : td.networkStations)
        scale(st.easting.value, st.easting.stdError, st.northing.value, st.northing.stdError,
              st.elevation.value, st.elevation.stdError);
    for (NetworkDistObs& d : td.networkDists) scale(d.distance, d.stdError);
    for (NetworkElevDiffObs& d : td.networkElevDiffs) scale(d.deltaZ, d.stdError);
    return f;
}


void TraverseAppendImported(TraverseData& into, TraverseData&& imported) {
    if (into.legs.empty() && into.sideShots.empty() && into.gpsVectors.empty() &&
        into.networkStations.empty() && into.networkAngles.empty() && into.networkDists.empty() &&
        into.networkAzimuths.empty() && into.networkElevDiffs.empty() && into.networkZeniths.empty() &&
        into.networkDirections.empty()) {
        into = std::move(imported);
        return;
    }

    int maxUsedId = into.startStationId;
    for (const TraverseLeg& leg : into.legs) {
        maxUsedId = std::max(maxUsedId, leg.stationId);
        if (leg.backsightStationId > 0) maxUsedId = std::max(maxUsedId, leg.backsightStationId);
    }
    for (const TraverseSideShot& shot : into.sideShots)
        maxUsedId = std::max({maxUsedId, shot.atStationId, shot.stationId, shot.backsightStationId});
    for (const TraverseGpsVector& vector : into.gpsVectors)
        maxUsedId = std::max({maxUsedId, vector.fromStationId, vector.toStationId});
    for (const auto& sn : into.stationNames)
        maxUsedId = std::max(maxUsedId, sn.first);

    const int chainEndId = into.legs.empty() ? into.startStationId : into.legs.back().stationId;
    std::unordered_map<int, int> remap;
    remap[imported.startStationId] = chainEndId;
    int nextId = maxUsedId + 1;
    auto mapId = [&](int oldId) {
        const auto found = remap.find(oldId);
        if (found != remap.end()) return found->second;
        const int newId = nextId++;
        remap.emplace(oldId, newId);
        return newId;
    };
    const auto offsetSource = [&](std::vector<TraverseMeasSet>& sets) {
        for (auto& set : sets) {
            if (set.sourceFileIndex < 0 && imported.rawSourceFiles.size() == 1 &&
                (set.f1SourceLine > 0 || set.f2SourceLine > 0)) set.sourceFileIndex = 0;
            if (set.sourceFileIndex >= 0) set.sourceFileIndex += static_cast<int>(into.rawSourceFiles.size());
        }
    };
    // An older single-source session did not store the file index.
    if (into.rawSourceFiles.size() == 1) {
        const auto stamp = [](std::vector<TraverseMeasSet>& sets) {
            for (auto& set : sets)
                if (set.sourceFileIndex < 0 && (set.f1SourceLine > 0 || set.f2SourceLine > 0)) set.sourceFileIndex = 0;
        };
        for (auto& leg : into.legs) { stamp(leg.rawSets); stamp(leg.backsightRawSets); }
        for (auto& shot : into.sideShots) stamp(shot.rawSets);
    }

    int sourceOrderOffset = 0;
    for (const auto& leg : into.legs) sourceOrderOffset = std::max(sourceOrderOffset, leg.sourceOrder);
    for (const auto& shot : into.sideShots) sourceOrderOffset = std::max(sourceOrderOffset, shot.sourceOrder);
    for (const auto& note : into.sourceComments) sourceOrderOffset = std::max(sourceOrderOffset, note.beforeOrder);
    // Give unordered existing blocks a position before incoming ordered blocks.
    for (auto& leg : into.legs) if (leg.sourceOrder <= 0) leg.sourceOrder = ++sourceOrderOffset;
    for (auto& shot : into.sideShots) if (shot.sourceOrder <= 0) shot.sourceOrder = ++sourceOrderOffset;
    for (auto& note : imported.sourceComments) {
        if (note.beforeOrder > 0) note.beforeOrder += sourceOrderOffset;
    }
    for (TraverseLeg& leg : imported.legs) {
        leg.stationId = mapId(leg.stationId);
        if (leg.sourceOrder > 0) leg.sourceOrder += sourceOrderOffset;
        if (leg.backsightStationId > 0) leg.backsightStationId = mapId(leg.backsightStationId);
        offsetSource(leg.rawSets);
        offsetSource(leg.backsightRawSets);
    }
    for (TraverseSideShot& shot : imported.sideShots) {
        shot.atStationId = mapId(shot.atStationId);
        shot.stationId = mapId(shot.stationId);
        if (shot.backsightStationId > 0) shot.backsightStationId = mapId(shot.backsightStationId);
        if (shot.sourceOrder > 0) shot.sourceOrder += sourceOrderOffset;
        offsetSource(shot.rawSets);
    }
    for (TraverseGpsVector& vector : imported.gpsVectors) {
        vector.fromStationId = mapId(vector.fromStationId);
        vector.toStationId = mapId(vector.toStationId);
    }
    for (const auto& sn : imported.stationNames) {
        const int newId = mapId(sn.first);
        if (!TraverseStationName(into, newId)) TraverseSetStationName(into, newId, sn.second);
    }

    into.legs.insert(into.legs.end(), std::make_move_iterator(imported.legs.begin()),
                     std::make_move_iterator(imported.legs.end()));
    into.sideShots.insert(into.sideShots.end(), std::make_move_iterator(imported.sideShots.begin()),
                          std::make_move_iterator(imported.sideShots.end()));
    into.gpsVectors.insert(into.gpsVectors.end(), std::make_move_iterator(imported.gpsVectors.begin()),
                           std::make_move_iterator(imported.gpsVectors.end()));
    into.rawSourceFiles.insert(into.rawSourceFiles.end(), std::make_move_iterator(imported.rawSourceFiles.begin()),
                               std::make_move_iterator(imported.rawSourceFiles.end()));
    into.sourceComments.insert(into.sourceComments.end(), std::make_move_iterator(imported.sourceComments.begin()),
                               std::make_move_iterator(imported.sourceComments.end()));
}


// ------------------------------------------------------------------ computation --

static double RawHeightCorrection(const std::vector<TraverseMeasSet>& sets,
                                  bool hasHi, double hi, bool hasHt, double ht) {
    const double setupCorrection = (hasHi && hasHt) || (!hasHi && !hasHt && (hi != 0.0 || ht != 0.0)) ? hi - ht : 0.0;
    bool hasShotHi = false;
    double sum = 0.0;
    int count = 0;
    const auto add = [&](bool active, bool hasInstrument, double instrument, bool hasRod, double rod) {
        if (!active) return;
        hasShotHi |= hasInstrument;
        if ((hasInstrument || hasHi) && hasRod) {
            sum += (hasInstrument ? instrument : hi) - rod;
            ++count;
        }
    };
    for (const auto& set : sets) {
        add(set.hasF1 && set.f1Enabled && set.f1HasZenith, set.hasF1InstrumentHeight, set.f1InstrumentHeight,
            set.hasF1TargetHeight, set.f1TargetHeight);
        add(set.hasF2 && set.f2Enabled && set.f2HasZenith, set.hasF2InstrumentHeight, set.f2InstrumentHeight,
            set.hasF2TargetHeight, set.f2TargetHeight);
    }
    return hasShotHi ? (count > 0 ? sum / count : 0.0) : setupCorrection;
}

void ComputeTraverse(TraverseData& td) {
    td.closureValid = false;
    td.closureDeltaE = 0.0;
    td.closureDeltaN = 0.0;
    td.closureLinear = 0.0;
    td.closurePerimeter = 0.0;
    td.closurePrecision = 0.0;

    if (!td.hasStartBearing) {
        for (auto& leg : td.legs) {
            leg.computed = false;
            leg.hasSufficientData = false;
            leg.errorMsg = "Starting bearing required";
        }
        return;
    }

    const double earthRadius = kTraverseEarthRadiusM / td.metersPerUnit;
    double curE = td.startEasting;
    double curN = td.startNorthing;
    double curZ = td.startElevation;
    // prevFwdBearing is used to compute each leg's forward bearing.
    // For the first leg: fwd = startBearing + HA  (startBearing is the reference orientation)
    // This is equivalent to treating startBearing as the "previous forward bearing minus 180°"
    // so the formula (prevFwd + 180° + HA) becomes (startBearing - 180° + 180° + HA) = startBearing + HA.
    double prevFwdBearing = td.startBearingDeg - 180.0;

    // Per-occupied-station position + effective backsight bearing, captured as
    // each leg resolves, for the side-shot/check-shot pass below (REQ-409).
    struct StationSetup { double e = 0.0, n = 0.0, z = 0.0, backBearingDeg = 0.0; bool valid = false; int backsightId = 0; };
    std::unordered_map<int, StationSetup> setups;
    setups[td.startStationId] = {td.startEasting, td.startNorthing, td.startElevation, td.startBearingDeg, true,
                                  td.legs.empty() ? 0 : td.legs.front().backsightStationId};
    int occupiedId = td.startStationId;

    for (auto& leg : td.legs) {
        leg.computed = false;
        leg.hasSufficientData = false;
        leg.errorMsg.clear();

        // --- Horizontal angle ---
        double ha = 0.0;
        bool hasHA = false;
        if (td.useFace1Face2 && (leg.hasFace1 || leg.hasFace2)) {
            if (leg.hasFace1 && leg.hasFace2)
                ha = TraverseAverageFaceHoriz(leg.face1HorizDeg, leg.face2HorizDeg);
            else if (leg.hasFace1)
                ha = leg.face1HorizDeg;
            else  // F2 only: bring onto the F1 frame (F2 reads ~F1 ± 180°).
                ha = TraverseNormBearing(leg.face2HorizDeg + 180.0);
            hasHA = true;
        } else if (leg.hasHorizAngle) {
            ha = leg.horizAngleDeg;
            hasHA = true;
        }

        if (!hasHA) {
            leg.errorMsg = "Horizontal angle required";
            // Propagation stops here; subsequent legs cannot be computed.
            break;
        }
        leg.computedHorizAngleDeg = ha;

        // --- Forward bearing ---
        // Back-bearing at the current instrument station = prevFwd + 180°
        // Forward bearing to foresight = back-bearing + HA
        const double fwdBearing = TraverseNormBearing(prevFwdBearing + 180.0 + ha);
        leg.computedBearingDeg = fwdBearing;

        // --- Horizontal and vertical distances ---
        double hd = 0.0;
        double dz = 0.0;
        bool hasHD = false;
        bool hasVA = false;  // a vertical angle was resolved for this leg

        // Resolve the active vertical angle (F1/F2 or single)
        auto resolveVA = [&](double* vaOut) -> bool {
            if (td.useFace1Face2 && (leg.hasFace1 || leg.hasFace2)) {
                if (leg.hasFace1 && leg.hasFace2)
                    *vaOut = leg.isZenithAngle
                                 ? TraverseAverageFaceZenith(leg.face1VertDeg, leg.face2VertDeg)
                                 : TraverseAverageFaceElevation(leg.face1VertDeg, leg.face2VertDeg);
                else if (leg.hasFace1)
                    *vaOut = leg.face1VertDeg;
                else  // F2 only: a zenith F2 reads ~360° − F1; elevation is symmetric.
                    *vaOut = leg.isZenithAngle ? (360.0 - leg.face2VertDeg) : leg.face2VertDeg;
                return true;
            }
            if (leg.hasVertAngle) {
                *vaOut = leg.vertAngleDeg;
                return true;
            }
            return false;
        };

        if (leg.hasHorizDist) {
            hd = leg.horizDist;
            hasHD = true;
            // Compute dz from vertical angle if available
            double va = 0.0;
            if (resolveVA(&va)) {
                hasVA = true;
                if (leg.isZenithAngle) {
                    const double sinZ = std::sin(va * kDeg2Rad);
                    dz = (std::abs(sinZ) > 1e-10) ? hd * std::cos(va * kDeg2Rad) / sinZ : 0.0;
                } else {
                    dz = hd * std::tan(va * kDeg2Rad);
                }
            }
        } else if (leg.hasSlopeDist) {
            double va = 0.0;
            if (!resolveVA(&va)) {
                leg.errorMsg = "Slope distance requires vertical angle";
                break;
            }
            hasVA = true;  // slope distances always carry a vertical angle
            // Prism constant (GitHub issue #845 follow-up): a real EDM correction,
            // applied before reduction — only meaningful for a measured slope
            // distance, not one already entered as a reduced horizontal distance.
            const double correctedSd = leg.slopeDist + (leg.hasPrismConstant ? leg.prismConstant : 0.0);
            hd = TraverseReduceToHoriz(correctedSd, va, leg.isZenithAngle);
            dz = TraverseReduceToVert(correctedSd, va, leg.isZenithAngle);
            hasHD = true;
        }

        if (!hasHD || hd < 0.0) {
            leg.errorMsg = "Horizontal or slope distance required";
            break;
        }

        // --- Earth curvature + atmospheric refraction (issue #826) ---
        // Combined correction C = (1 - k) * hd^2 / (2R), added to the trig dZ.
        // hd is the horizontal distance resolved above, for both the entered-HD
        // and slope-distance paths. Applied only when a vertical angle was
        // resolved: legs with no vertical observation keep legacy flat behavior.
        if (td.applyCurvRefCorr && hasVA) {
            dz += (1.0 - td.refractionCoeff) * hd * hd / (2.0 * earthRadius);
        }

        if (hasVA) dz += RawHeightCorrection(leg.rawSets, leg.hasInstrumentHeight, leg.instrumentHeight,
                                             leg.hasTargetHeight, leg.targetHeight);

        // --- Coordinate increments ---
        const double bearingRad = fwdBearing * kDeg2Rad;
        // REQ-401: reduce ground to grid when requested; off (the default) reproduces hd exactly.
        const double gridHd = td.applyScaleFactor ? hd * td.scaleFactor : hd;
        leg.computedGroundHorizDist = hd;
        leg.computedHorizDist = gridHd;
        leg.computedDeltaE    = gridHd * std::sin(bearingRad);
        leg.computedDeltaN    = gridHd * std::cos(bearingRad);
        leg.computedDeltaZ    = dz;
        leg.computedEasting   = curE + leg.computedDeltaE;
        leg.computedNorthing  = curN + leg.computedDeltaN;
        leg.computedElevation = curZ + dz;
        leg.computed          = true;
        leg.hasSufficientData = true;

        td.closurePerimeter += gridHd;

        // A station keeps its first setup: the leg that closes a loop must not re-orient the start station,
        // whose side shots were turned from the starting backsight.
        setups.emplace(leg.stationId, StationSetup{leg.computedEasting, leg.computedNorthing, leg.computedElevation,
                                                   TraverseNormBearing(fwdBearing + 180.0), true, occupiedId});
        occupiedId = leg.stationId;

        curE = leg.computedEasting;
        curN = leg.computedNorthing;
        curZ = leg.computedElevation;
        prevFwdBearing = fwdBearing;
    }

    // --- Side shots and check shots (REQ-409, GitHub issue #853) ---
    // Reduced with the exact same trig as a leg, using the occupied station's
    // resolved position and effective backsight bearing captured above — a
    // shot's forward bearing is simply (that station's back-bearing + its own
    // turned angle), matching the per-leg formula exactly (see `setups` above).
    for (auto& ss : td.sideShots) {
        ss.computed = false;
        ss.hasSufficientData = false;
        ss.errorMsg.clear();
        ss.checkDiscrepancy = 0.0;

        const auto it = setups.find(ss.atStationId);
        if (it == setups.end() || !it->second.valid) {
            ss.errorMsg = "Occupied station not found or not resolved";
            continue;
        }
        if (!ss.hasHorizAngle) {
            ss.errorMsg = "Horizontal angle required";
            continue;
        }

        double hd = 0.0, dz = 0.0;
        bool hasHD = false, hasVA = false;
        if (ss.hasHorizDist) {
            hd = ss.horizDist;
            hasHD = true;
            if (ss.hasVertAngle) {
                hasVA = true;
                if (ss.isZenithAngle) {
                    const double sinZ = std::sin(ss.vertAngleDeg * kDeg2Rad);
                    dz = (std::abs(sinZ) > 1e-10) ? hd * std::cos(ss.vertAngleDeg * kDeg2Rad) / sinZ : 0.0;
                } else {
                    dz = hd * std::tan(ss.vertAngleDeg * kDeg2Rad);
                }
            }
        } else if (ss.hasSlopeDist) {
            if (!ss.hasVertAngle) {
                ss.errorMsg = "Slope distance requires vertical angle";
                continue;
            }
            hasVA = true;
            const double correctedSd = ss.slopeDist + (ss.hasPrismConstant ? ss.prismConstant : 0.0);
            hd = TraverseReduceToHoriz(correctedSd, ss.vertAngleDeg, ss.isZenithAngle);
            dz = TraverseReduceToVert(correctedSd, ss.vertAngleDeg, ss.isZenithAngle);
            hasHD = true;
        }

        if (!hasHD || hd < 0.0) {
            ss.errorMsg = "Horizontal or slope distance required";
            continue;
        }

        if (td.applyCurvRefCorr && hasVA) {
            dz += (1.0 - td.refractionCoeff) * hd * hd / (2.0 * earthRadius);
        }

        if (hasVA) dz += RawHeightCorrection(ss.rawSets, ss.hasInstrumentHeight, ss.instrumentHeight,
                                             ss.hasTargetHeight, ss.targetHeight);

        // A later setup on the same station can have another backsight; its line comes from the two stations.
        double backBearing = it->second.backBearingDeg;
        if (ss.backsightStationId != 0 && ss.backsightStationId != it->second.backsightId) {
            const auto back = setups.find(ss.backsightStationId);
            if (back != setups.end() && std::hypot(back->second.e - it->second.e, back->second.n - it->second.n) > 1e-6)
                backBearing = std::atan2(back->second.e - it->second.e, back->second.n - it->second.n) / kDeg2Rad;
        }
        const double fwdBearing = TraverseNormBearing(backBearing + ss.horizAngleDeg);
        const double bearingRad = fwdBearing * kDeg2Rad;
        const double gridHd = td.applyScaleFactor ? hd * td.scaleFactor : hd;

        ss.computedBearingDeg = fwdBearing;
        ss.computedHorizDist = gridHd;
        ss.computedDeltaE = gridHd * std::sin(bearingRad);
        ss.computedDeltaN = gridHd * std::cos(bearingRad);
        ss.computedDeltaZ = dz;
        ss.computedEasting = it->second.e + ss.computedDeltaE;
        ss.computedNorthing = it->second.n + ss.computedDeltaN;
        ss.computedElevation = it->second.z + dz;
        ss.computed = true;
        ss.hasSufficientData = true;

        if (ss.hasKnownCoords) {
            const double dE = ss.computedEasting - ss.knownEasting;
            const double dN = ss.computedNorthing - ss.knownNorthing;
            ss.checkDiscrepancy = std::sqrt(dE * dE + dN * dN);
        }
    }

    // --- GPS vectors (REQ-416, GitHub issue #847) ---
    // Resolved only when the "from" station already has a known local position
    // (start station, a computed leg station, or another already-resolved GPS
    // vector's end station, in file order) — a GPS-only sub-network with no tie
    // into the conventional traverse is a defined gap, not a guess.
    const double unitsPerMeter = 1.0 / td.metersPerUnit;
    for (auto& gv : td.gpsVectors) {
        gv.computed = false;
        gv.errorMsg.clear();

        if (!td.hasGpsOrigin) {
            gv.errorMsg = "GPS origin latitude/longitude required to resolve vectors";
            continue;
        }
        const auto it = setups.find(gv.fromStationId);
        if (it == setups.end() || !it->second.valid) {
            gv.errorMsg = "Origin station \"" + gv.fromName +
                          "\" has no known position (not the start station, a computed "
                          "traverse leg, or an already-resolved GPS vector)";
            continue;
        }

        double eastM = 0.0, northM = 0.0, upM = 0.0;
        geo::EcefDeltaToEnu(gv.deltaXEcefM, gv.deltaYEcefM, gv.deltaZEcefM,
                            td.gpsOriginLatDeg, td.gpsOriginLonDeg, &eastM, &northM, &upM);

        gv.computedDeltaEastFt = eastM * unitsPerMeter;
        gv.computedDeltaNorthFt = northM * unitsPerMeter;
        gv.computedDeltaUpFt = upM * unitsPerMeter;
        gv.computedToEasting = it->second.e + gv.computedDeltaEastFt;
        gv.computedToNorthing = it->second.n + gv.computedDeltaNorthFt;
        gv.computedToElevation = it->second.z + gv.computedDeltaUpFt;
        gv.computed = true;

        // Make the resolved end station available to a later vector chained off it.
        setups[gv.toStationId] = {gv.computedToEasting, gv.computedToNorthing,
                                   gv.computedToElevation, 0.0, true};
    }

    // --- Closure --- (issue #848 follow-up: an open traverse with known end
    // coordinates closes against THAT point instead of the start — closing
    // against the start wouldn't mean anything once the chain doesn't loop
    // back there).
    if (!td.legs.empty() && td.legs.back().computed &&
        (td.isClosedLoop || td.hasEndCoordinates)) {
        const double closeToE = td.isClosedLoop ? td.startEasting : td.endEasting;
        const double closeToN = td.isClosedLoop ? td.startNorthing : td.endNorthing;
        td.closureDeltaE = curE - closeToE;
        td.closureDeltaN = curN - closeToN;
        td.closureLinear = std::sqrt(td.closureDeltaE * td.closureDeltaE +
                                     td.closureDeltaN * td.closureDeltaN);
        if (td.closureLinear > 1e-10 && td.closurePerimeter > 1e-10)
            td.closurePrecision = td.closurePerimeter / td.closureLinear;
        td.closureValid = true;
    }
}

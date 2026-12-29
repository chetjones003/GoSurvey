#include <GoSurvey/IO/JobXmlImportPublic.hpp>
#include <GoSurvey/Survey/FieldReplay.hpp>

#include <pugixml.hpp>

#include <cmath>
#include <cstdlib>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// ---------------------------------------------------------------------------
// Trimble JobXML importer (GitHub issue #846, Phase B; generalized for real
// Trimble Access field exports — GitHub issue #848 follow-up). See
// JobXmlImport.hpp for the exact supported grammar and the documented
// defined-gap boundary. Grounded in Trimble's official JobXMLSchema-5.72.xsd.
// ---------------------------------------------------------------------------

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kMetersToFeet = 1.0 / 0.3048;  // exact international foot.

// Text of a child element, or empty if the element is absent or itself empty
// (JobXML's "OrNull" types are represented as an empty element — see the
// schema's distOrNullType/angleOrNullType/coordOrNullType definitions).
std::string ChildText(const pugi::xml_node& node, const char* name) {
    return node.child(name).text().as_string();
}

bool ChildDouble(const pugi::xml_node& node, const char* name, double* out) {
    const std::string s = ChildText(node, name);
    if (s.empty()) return false;
    char* ep = nullptr;
    *out = std::strtod(s.c_str(), &ep);
    return ep != s.c_str();
}

struct KnownPt { double n = 0.0, e = 0.0, z = 0.0; bool has = false, hasZ = false; };

bool ResolveAzimuth(const std::unordered_map<std::string, KnownPt>& knownPts,
                    const std::string& from, const std::string& to, double* azOut) {
    const auto itFrom = knownPts.find(from);
    const auto itTo = knownPts.find(to);
    if (itFrom == knownPts.end() || !itFrom->second.has) return false;
    if (itTo == knownPts.end() || !itTo->second.has) return false;
    const double dE = itTo->second.e - itFrom->second.e;
    const double dN = itTo->second.n - itFrom->second.n;
    double az = std::atan2(dE, dN) * (180.0 / kPi);
    if (az < 0.0) az += 360.0;
    *azOut = az;
    return true;
}

// Record types this importer explicitly recognizes as "not a terrestrial leg
// observation, and not supported" when present on a PointRecord alongside (or
// instead of) a plain Circle/MTA — GPS/ECEF/resection/offset/etc. methods.
// MTA (Mean Turned Angle) used to be in this list; it's now a first-class
// supported reading (see JobXmlImport.hpp) — Trimble's own pre-averaged
// multi-round observation, read directly instead of being rejected.
constexpr const char* kUnsupportedPointElements[] = {
    "WGS84", "ECEF", "RTXECEF", "Local", "Polar", "EnteredData", "AngleOffset",
    "DistanceOffset", "DualPrismOffset", "CircularObject", "RemoteObject",
    "LevelData", "ReducedLevelData", "ReducedLevelObsReferences",
    "StationAndOffset", "PhotogrammetryObs", "PointOnPlane",
};

struct StationRec { double height = 0.0, ppm = 0.0; bool hasHeight = false; };
struct TargetRec { double height = 0.0, prismConstant = 0.0; bool hasHeight = false, hasPrismConstant = false; };

struct BackBearingRec { std::string backSight; double face1Hz = 0.0; bool hasFace1 = false; };

// One already-classified terrestrial observation (a Circle face reading, or an
// MTA already-reduced reading), before grouping. Multiple ShotObs can share
// the same (stationIdAttr, name) — e.g. a Face1 + Face2 + MTA trio for one
// physical sight — and are merged by ShotGroup below.
struct ShotObs {
    std::string name, stationIdAttr, backBearingIdAttr, face, code, timestampIso;
    int sourceOrder = 0;
    double hz = 0.0, va = 90.0, sd = 0.0;
    double targetHeight = 0.0;
    double prismConstant = 0.0;
    bool hasVa = false, isMta = false, hasTargetHeight = false, hasPrismConstant = false;
    bool isBackSight = false;
};

// Every ShotObs sharing one (stationIdAttr, name): a physical sight, possibly
// observed more than once (Face1/Face2, one or more rounds). Reduced to a
// single turned-angle/zenith/distance observation by ReduceGroup / BuildLeg below —
// preferring Trimble's own MTA average when the controller produced one
// (StartRoundsRecord/EndRoundsRecord jobs always do), otherwise face-averaging
// the raw Circle readings exactly as FbkImport reduces F1/F2 sets.
// Raw sets and MTA lengths are stored in feet.
struct ShotGroup {
    std::string stationIdAttr, name, backBearingIdAttr, code, timestampIso;
    int sourceOrder = 0;
    int setupNumber = 0;
    bool hasMta = false;
    double mtaHz = 0.0, mtaVa = 90.0, mtaSdFt = 0.0;
    double mtaTargetHeightFt = 0.0, mtaPrismConstantFt = 0.0;
    bool mtaHasVa = false, mtaHasTargetHeight = false, mtaHasPrismConstant = false;
    std::vector<TraverseMeasSet> rawSets;
    bool rawAnyHasVa = false;
    bool rawAnyHasTargetHeight = false;
};

double MeanRawTargetHeightFt(const std::vector<TraverseMeasSet>& sets, bool* hasAny) {
    double sum = 0.0;
    int count = 0;
    for (const TraverseMeasSet& s : sets) {
        if (s.hasF1 && s.hasF1TargetHeight) { sum += s.f1TargetHeight; ++count; }
        if (s.hasF2 && s.hasF2TargetHeight) { sum += s.f2TargetHeight; ++count; }
    }
    if (hasAny) *hasAny = count > 0;
    return count > 0 ? (sum / static_cast<double>(count)) : 0.0;
}

bool ReduceSideShotGroup(const ShotGroup& g, const std::unordered_map<std::string, BackBearingRec>& backBearings,
                         double* outHz, double* outVa, bool* outHasVa, double* outCorrectedSdFt,
                         double* outTargetHeightFt, bool* outHasTargetHeight, std::string* err) {
    const auto bbIt = backBearings.find(g.backBearingIdAttr);
    if (bbIt == backBearings.end()) {
        *err = "internal: no backsight context for the observation of " + g.name;
        return false;
    }
    const double bs = bbIt->second.face1Hz;
    if (g.hasMta) {
        *outHz = TraverseNormBearing(g.mtaHz);
        *outVa = g.mtaHasVa ? g.mtaVa : 90.0;
        *outHasVa = g.mtaHasVa;
        *outCorrectedSdFt = g.mtaSdFt + (g.mtaHasPrismConstant ? g.mtaPrismConstantFt : 0.0);
        if (g.mtaHasTargetHeight) {
            *outTargetHeightFt = g.mtaTargetHeightFt;
            *outHasTargetHeight = true;
        } else {
            *outTargetHeightFt = MeanRawTargetHeightFt(g.rawSets, outHasTargetHeight);
        }
        return true;
    }
    if (g.rawSets.empty()) {
        *err = "internal: no readings recorded for " + g.name;
        return false;
    }
    TraverseLeg tmp;
    tmp.hasBacksightCircle = true;
    tmp.backsightCircleDeg = bs;
    tmp.rawSets = g.rawSets;
    ReduceLegFromSets(tmp);
    *outHz = tmp.horizAngleDeg;
    *outVa = tmp.vertAngleDeg;
    *outHasVa = g.rawAnyHasVa && tmp.hasVertAngle;
    *outCorrectedSdFt = (tmp.hasSlopeDist ? tmp.slopeDist : 0.0) + (tmp.hasPrismConstant ? tmp.prismConstant : 0.0);
    *outTargetHeightFt = MeanRawTargetHeightFt(g.rawSets, outHasTargetHeight);
    return true;
}

bool PopulateLegFromGroup(const ShotGroup& g, const std::unordered_map<std::string, BackBearingRec>& backBearings,
                          const StationRec& st, int stationId, const std::string& displayName,
                          int backsightStationId, const std::vector<TraverseMeasSet>& backsightRawSets,
                          TraverseLeg& leg, std::string* err) {
    const auto bbIt = backBearings.find(g.backBearingIdAttr);
    if (bbIt == backBearings.end()) {
        *err = "internal: no backsight context for the observation of " + g.name;
        return false;
    }
    if (!g.hasMta && g.rawSets.empty()) {
        *err = "internal: no readings recorded for " + g.name;
        return false;
    }
    leg = TraverseLeg{};
    leg.stationId = stationId;
    leg.description = displayName;
    leg.code = g.code;
    leg.sourceOrder = g.sourceOrder;
    leg.setupNumber = g.setupNumber;
    leg.timestampIso = g.timestampIso;
    leg.isZenithAngle = true;
    leg.backsightCircleDeg = bbIt->second.face1Hz;
    leg.hasBacksightCircle = true;
    leg.backsightStationId = backsightStationId;
    leg.backsightName = bbIt->second.backSight;
    leg.backsightRawSets = backsightRawSets;
    leg.rawSets = g.rawSets;
    if (st.hasHeight) {
        leg.instrumentHeight = st.height * kMetersToFeet;
        leg.hasInstrumentHeight = true;
    }

    if (g.rawSets.empty()) {
        // MTA already holds a turned angle. When circles are available, use
        // their reduction so editing a face directly changes the adjustment.
        leg.horizAngleDeg = TraverseNormBearing(g.mtaHz);
        leg.hasHorizAngle = true;
        leg.horizAngleBuf = TraverseFormatDist(leg.horizAngleDeg);
        leg.slopeDist = g.mtaSdFt;
        leg.hasSlopeDist = (g.mtaSdFt > 0.0);
        if (g.mtaHasPrismConstant) {
            leg.prismConstant = g.mtaPrismConstantFt;
            leg.hasPrismConstant = (std::abs(g.mtaPrismConstantFt) > 1e-12);
        }
        if (g.mtaHasVa) {
            leg.vertAngleDeg = g.mtaVa;
            leg.hasVertAngle = true;
            leg.vertAngleBuf = TraverseFormatDist(g.mtaVa);
        }
        bool hasRawTh = false;
        const double rawTh = MeanRawTargetHeightFt(g.rawSets, &hasRawTh);
        const bool hasTh = g.mtaHasTargetHeight || hasRawTh;
        if (st.hasHeight && hasTh) {
            leg.targetHeight = g.mtaHasTargetHeight ? g.mtaTargetHeightFt : rawTh;
            leg.hasTargetHeight = true;
        }
        return true;
    }

    ReduceLegFromSets(leg);
    if (!g.rawAnyHasVa) leg.hasVertAngle = false;
    return true;
}

}  // namespace

bool JobXmlImport(const char* path, TraverseData& td, std::string& errorMsg) {
    pugi::xml_document doc;
    const pugi::xml_parse_result result = doc.load_file(path);
    if (!result) {
        errorMsg = "Cannot open or parse file: ";
        errorMsg += path;
        errorMsg += " (";
        errorMsg += result.description();
        errorMsg += ")";
        return false;
    }

    const pugi::xml_node root = doc.child("JOBFile");
    if (!root) {
        errorMsg = "not a JobXML file (missing JOBFile root element)";
        return false;
    }
    const pugi::xml_node fieldBook = root.child("FieldBook");
    if (!fieldBook) {
        errorMsg = "missing FieldBook element";
        return false;
    }
    const pugi::xml_node reductions = root.child("Reductions");

    // ---------- known points, from <Reductions><Point> (for azimuth lookup and
    // demoting a repeat shot of a known point to a CHECK rather than a SIDE) ---
    std::unordered_map<std::string, KnownPt> knownPts;
    if (reductions) {
        for (const pugi::xml_node pt : reductions.children("Point")) {
            const std::string name = ChildText(pt, "Name");
            const pugi::xml_node grid = pt.child("Grid");
            if (name.empty() || !grid) continue;
            double n, e;
            if (!ChildDouble(grid, "North", &n) || !ChildDouble(grid, "East", &e)) continue;
            KnownPt kp;
            kp.n = n * kMetersToFeet;
            kp.e = e * kMetersToFeet;
            kp.has = true;
            double z;
            if (ChildDouble(grid, "Elevation", &z)) { kp.z = z * kMetersToFeet; kp.hasZ = true; }
            knownPts[name] = kp;
        }
    }

    // ---------- FieldBook walk: collect raw shots, one setup (StationRecord) at
    // a time, in document order (the order the crew actually worked) -----------
    std::unordered_map<std::string, std::string> stationNames;       // StationRecord ID -> name
    std::unordered_map<std::string, int> stationSetupNums;           // StationRecord ID -> 1-based setup #
    std::unordered_map<std::string, BackBearingRec> backBearings;    // BackBearingRecord ID -> rec
    std::vector<std::pair<std::string, std::string>> stationSeq;     // (StationRecord ID, name), in order.
    std::vector<ShotObs> shots;
    int nextShotOrder = 0;
    std::vector<std::string> sourceNotes;
    std::unordered_map<std::string, double> atmospherePpm;           // AtmosphereRecord ID -> ppm still to apply
    std::unordered_map<std::string, StationRec> stationRecs;         // StationRecord ID -> height, ppm
    std::unordered_map<std::string, TargetRec> targets;              // TargetRecord ID -> height, constant

    for (const pugi::xml_node child : fieldBook.children()) {
        const std::string tag = child.name();
        const std::string idAttr = child.attribute("ID").as_string();

        auto fail = [&](const std::string& msg) -> bool {
            errorMsg = tag;
            errorMsg += " (ID=";
            errorMsg += idAttr;
            errorMsg += "): ";
            errorMsg += msg;
            return false;
        };

        // The schema says circle distances carry neither the prism constant nor (unless the record says
        // so) the atmospheric ppm: the reader applies both.
        if (tag == "AtmosphereRecord") {
            double ppm = 0.0;
            if (ChildDouble(child, "PPM", &ppm) && ChildText(child, "ApplyPPMToRawDistances") != "false") {
                atmospherePpm[idAttr] = ppm;
                if (ppm != 0.0)
                    sourceNotes.push_back("JobXML Atmosphere " + idAttr + ": PPM " + ChildText(child, "PPM"));
            } else {
                atmospherePpm[idAttr] = 0.0;
            }
            continue;
        }
        if (tag == "NoteRecord") {
            const std::string note = ChildText(child, "Notes");
            if (!note.empty()) sourceNotes.push_back(note);
            continue;
        }
        if (tag == "TargetRecord") {
            TargetRec t;
            t.hasHeight = ChildDouble(child, "TargetHeight", &t.height);
            t.hasPrismConstant = ChildDouble(child, "PrismConstant", &t.prismConstant);
            targets[idAttr] = t;
            continue;
        }

        if (tag == "StationRecord") {
            const std::string name = ChildText(child, "StationName");
            if (name.empty()) return fail("missing StationName");
            stationNames[idAttr] = name;
            stationSeq.emplace_back(idAttr, name);
            stationSetupNums[idAttr] = static_cast<int>(stationSeq.size());
            StationRec rec;
            rec.hasHeight = ChildDouble(child, "TheodoliteHeight", &rec.height);
            if (const auto it = atmospherePpm.find(ChildText(child, "AtmosphereID")); it != atmospherePpm.end())
                rec.ppm = it->second;
            stationRecs[idAttr] = rec;
            continue;
        }

        if (tag == "BackBearingRecord") {
            BackBearingRec bb;
            bb.backSight = ChildText(child, "BackSight");
            bb.hasFace1 = ChildDouble(child, "Face1HorizontalCircle", &bb.face1Hz);
            backBearings[idAttr] = bb;
            continue;
        }

        if (tag == "PointRecord") {
            const pugi::xml_node circleNode = child.child("Circle");
            const pugi::xml_node mtaNode = child.child("MTA");
            const pugi::xml_node stationIdNode = child.child("StationID");
            const pugi::xml_node backBearingIdNode = child.child("BackBearingID");
            const bool anyTerrestrial = circleNode || mtaNode || stationIdNode || backBearingIdNode;
            if (!anyTerrestrial)
                continue;  // a keyed-in/Cogo/non-observation point — not a leg, not an error.
            if ((!circleNode && !mtaNode) || !stationIdNode || !backBearingIdNode)
                return fail("a terrestrial-looking record is missing Circle/MTA, StationID, or BackBearingID");

            for (const char* other : kUnsupportedPointElements) {
                if (child.child(other)) {
                    std::string msg = "has a <";
                    msg += other;
                    msg += "> element — only plain terrestrial Circle/MTA observations are supported";
                    return fail(msg);
                }
            }

            const std::string name = ChildText(child, "Name");
            const std::string stationId = stationIdNode.text().as_string();
            const std::string backBearingId = backBearingIdNode.text().as_string();
            if (name.empty()) return fail("missing Name");

            const auto stIt = stationNames.find(stationId);
            if (stIt == stationNames.end()) {
                std::string msg = "StationID ";
                msg += stationId;
                msg += " has no matching StationRecord";
                return fail(msg);
            }
            const auto bbIt = backBearings.find(backBearingId);
            if (bbIt == backBearings.end()) {
                std::string msg = "BackBearingID ";
                msg += backBearingId;
                msg += " has no matching BackBearingRecord";
                return fail(msg);
            }
            if (!bbIt->second.hasFace1)
                return fail("its BackBearingRecord has no Face1HorizontalCircle reading");

            const std::string classification = ChildText(child, "Classification");
            const bool isBackSight = (classification == "BackSight" || name == bbIt->second.backSight);

            const bool isMta = (classification == "MTA") && mtaNode;
            const pugi::xml_node obsNode = isMta ? mtaNode : (circleNode ? circleNode : mtaNode);

            double hz = 0.0, sd = 0.0;
            if (!ChildDouble(obsNode, "HorizontalCircle", &hz)) return fail("has no HorizontalCircle reading");
            const bool hasSd = ChildDouble(obsNode, "EDMDistance", &sd);
            if (!hasSd && !isBackSight) return fail("has no EDMDistance");

            ShotObs obs;
            obs.name = name;
            obs.stationIdAttr = stationId;
            obs.backBearingIdAttr = backBearingId;
            obs.code = ChildText(child, "Code");
            {
                std::string rawTs = child.attribute("TimeStamp").as_string();
                if (rawTs.empty()) rawTs = ChildText(child, "TimeStamp");
                if (!rawTs.empty()) {
                    std::string normTs;
                    if (GoSurvey::Survey::ParseFieldTimestampIso(rawTs, {}, &normTs)) {
                        obs.timestampIso = std::move(normTs);
                    }
                }
            }
            obs.sourceOrder = ++nextShotOrder;
            obs.isBackSight = isBackSight;
            obs.hz = hz;
            if (const auto it = targets.find(ChildText(child, "TargetID")); it != targets.end()) {
                obs.targetHeight = it->second.height;
                obs.hasTargetHeight = it->second.hasHeight;
                obs.prismConstant = it->second.prismConstant;
                obs.hasPrismConstant = it->second.hasPrismConstant;
            }
            // Trimble corrects only the reduced coordinates of a JobXML file; its observations, averaged (MTA)
            // ones too, still want the prism constant and ppm. Keep prismConstant explicit while folding ppm
            // into obs.sd so (obs.sd + obs.prismConstant) == (sd + prismConstant) * (1 + ppm * 1e-6) exactly.
            if (hasSd) {
                const double ppmFactor = 1.0 + stationRecs[stationId].ppm * 1e-6;
                const double prism = obs.hasPrismConstant ? obs.prismConstant : 0.0;
                obs.sd = (sd + prism) * ppmFactor - prism;
            }
            obs.va = 90.0;
            obs.hasVa = ChildDouble(obsNode, "VerticalCircle", &obs.va);
            obs.isMta = (obsNode == mtaNode);
            obs.face = ChildText(circleNode, "Face");  // empty (MTA, or a Face-less Circle) -> Face1.

            shots.push_back(std::move(obs));
            continue;
        }

        // Everything else (UnitsRecord, CoordinateSystemRecord, InstrumentRecord,
        // TargetRecord, AtmosphereRecord, StartRoundsRecord/StartRoundRecord/
        // EndRoundRecord/EndRoundsRecord, RoundsMeanTurnedAngleResiduals,
        // NoteRecord, GPS-related records, ...) carries no traverse-leg
        // information this importer needs — informational only.
    }

    if (stationSeq.empty()) {
        errorMsg = "no StationRecord found";
        return false;
    }

    // ---------- group raw shots by (StationID, Name): one physical sight -------
    // Backsight shots are grouped by StationID into backsightSetsByStation so they
    // attach to legs from that setup instead of being discarded.
    std::unordered_map<std::string, std::vector<TraverseMeasSet>> backsightSetsByStation;
    auto appendCircleToSets = [](std::vector<TraverseMeasSet>& sets, const ShotObs& s) {
        const bool isF2 = (s.face == "Face2");
        TraverseMeasSet* targetSet = nullptr;
        if (!sets.empty()) {
            TraverseMeasSet& last = sets.back();
            if (isF2 && last.hasF1 && !last.hasF2) targetSet = &last;
            else if (!isF2 && !last.hasF1 && last.hasF2) targetSet = &last;
        }
        if (!targetSet) {
            TraverseMeasSet ms;
            ms.setNo = static_cast<int>(sets.size()) + 1;
            sets.push_back(ms);
            targetSet = &sets.back();
        }
        if (isF2) {
            targetSet->hasF2 = true;
            targetSet->f2HzDec = s.hz;
            targetSet->f2HasZenith = s.hasVa;
            targetSet->f2VaDec = s.va;
            targetSet->f2Sd = s.sd * kMetersToFeet;
            targetSet->hasF2TargetHeight = s.hasTargetHeight;
            targetSet->f2TargetHeight = s.hasTargetHeight ? s.targetHeight * kMetersToFeet : 0.0;
            targetSet->hasF2PrismConstant = s.hasPrismConstant;
            targetSet->f2PrismConstant = s.hasPrismConstant ? s.prismConstant * kMetersToFeet : 0.0;
        } else {
            targetSet->hasF1 = true;
            targetSet->f1HzDec = s.hz;
            targetSet->f1HasZenith = s.hasVa;
            targetSet->f1VaDec = s.va;
            targetSet->f1Sd = s.sd * kMetersToFeet;
            targetSet->hasF1TargetHeight = s.hasTargetHeight;
            targetSet->f1TargetHeight = s.hasTargetHeight ? s.targetHeight * kMetersToFeet : 0.0;
            targetSet->hasF1PrismConstant = s.hasPrismConstant;
            targetSet->f1PrismConstant = s.hasPrismConstant ? s.prismConstant * kMetersToFeet : 0.0;
        }
    };

    std::vector<ShotGroup> groups;
    std::unordered_map<std::string, size_t> groupIndex;
    for (const ShotObs& s : shots) {
        if (s.isBackSight) {
            if (!s.isMta) appendCircleToSets(backsightSetsByStation[s.stationIdAttr], s);
            continue;
        }
        const std::string key = s.stationIdAttr + "\x1f" + s.name;
        size_t idx;
        const auto it = groupIndex.find(key);
        if (it == groupIndex.end()) {
            ShotGroup g;
            g.stationIdAttr = s.stationIdAttr;
            g.name = s.name;
            g.code = s.code;
            g.timestampIso = s.timestampIso;
            g.sourceOrder = s.sourceOrder;
            if (const auto sNumIt = stationSetupNums.find(s.stationIdAttr); sNumIt != stationSetupNums.end()) {
                g.setupNumber = sNumIt->second;
            }
            g.backBearingIdAttr = s.backBearingIdAttr;  // first member's orientation context wins.
            groups.push_back(std::move(g));
            idx = groups.size() - 1;
            groupIndex[key] = idx;
        } else {
            idx = it->second;
            if (groups[idx].code.empty() && !s.code.empty()) groups[idx].code = s.code;
            if (groups[idx].timestampIso.empty() && !s.timestampIso.empty()) groups[idx].timestampIso = s.timestampIso;
        }
        ShotGroup& g = groups[idx];
        if (s.isMta) {
            if (!g.hasMta) {
                g.hasMta = true;
                g.mtaHz = s.hz;
                g.mtaVa = s.va;
                g.mtaSdFt = s.sd * kMetersToFeet;
                g.mtaHasVa = s.hasVa;
                g.mtaHasTargetHeight = s.hasTargetHeight;
                g.mtaTargetHeightFt = s.targetHeight * kMetersToFeet;
                g.mtaHasPrismConstant = s.hasPrismConstant;
                g.mtaPrismConstantFt = s.prismConstant * kMetersToFeet;
            }
        } else {
            g.rawAnyHasVa = g.rawAnyHasVa || s.hasVa;
            g.rawAnyHasTargetHeight = g.rawAnyHasTargetHeight || s.hasTargetHeight;
            appendCircleToSets(g.rawSets, s);
        }
    }
    auto findGroup = [&](const std::string& stationIdAttr, const std::string& name) -> const ShotGroup* {
        const auto it = groupIndex.find(stationIdAttr + "\x1f" + name);
        return it == groupIndex.end() ? nullptr : &groups[it->second];
    };

    // ---------- sequential integer id map: backbone station names first, so a
    // side shot's station id doesn't depend on processing order ---------------
    std::unordered_map<std::string, int> ptIdMap;
    std::vector<std::pair<int, std::string>> idToName;
    int nextId = 1;
    auto GetId = [&](const std::string& name) -> int {
        const auto it = ptIdMap.find(name);
        if (it != ptIdMap.end()) return it->second;
        const int id = nextId++;
        ptIdMap[name] = id;
        idToName.emplace_back(id, name);
        return id;
    };
    for (const auto& st : stationSeq) GetId(st.second);

    // ---------- backbone traverse legs: one per consecutive StationRecord pair.
    // The surveyor's own setup sequence (not shot order) is the chain — every
    // qualifying shot that ISN'T "from this setup, to the very next setup's
    // point" is a side/check shot (REQ-401-style: every GSTC leg must continue
    // the chain; Trimble's own exports mix in topo/control side shots at every
    // setup, which the old single-Circle-record grammar had no way to tell
    // apart from a real leg). ----------------------------------------------
    std::vector<TraverseLeg> legs;
    std::unordered_set<std::string> attachedBacksights;
    std::vector<bool> consumed(groups.size(), false);
    double startBearingDeg = 0.0;
    bool hasStartBearing = false;
    const std::string& firstOccupied = stationSeq.front().second;

    for (size_t k = 0; k + 1 < stationSeq.size(); ++k) {
        const std::string& curName = stationSeq[k].second;
        const std::string& curId = stationSeq[k].first;
        const std::string& nextName = stationSeq[k + 1].second;

        const ShotGroup* g = findGroup(curId, nextName);
        if (!g) {
            errorMsg = "no observation found from station ";
            errorMsg += curName;
            errorMsg += " to station ";
            errorMsg += nextName;
            errorMsg += " (expected to continue the traverse chain)";
            return false;
        }
        const auto bbIt = backBearings.find(g->backBearingIdAttr);
        if (k > 0 && bbIt != backBearings.end() && bbIt->second.backSight != stationSeq[k - 1].second) {
            errorMsg = "the observation from station ";
            errorMsg += curName;
            errorMsg += " to station ";
            errorMsg += nextName;
            errorMsg += " backsights ";
            errorMsg += bbIt->second.backSight;
            errorMsg += ", which doesn't match the station (";
            errorMsg += stationSeq[k - 1].second;
            errorMsg += ") the traverse chain expects";
            return false;
        }

        TraverseLeg leg;
        std::string err;
        const int bsId = (bbIt != backBearings.end() && !bbIt->second.backSight.empty()) ? GetId(bbIt->second.backSight) : 0;
        const auto bsSetsIt = backsightSetsByStation.find(g->stationIdAttr);
        attachedBacksights.insert(g->stationIdAttr);
        const std::vector<TraverseMeasSet> emptyBs;
        if (!PopulateLegFromGroup(*g, backBearings, stationRecs[g->stationIdAttr], GetId(nextName), nextName,
                                  bsId, bsSetsIt != backsightSetsByStation.end() ? bsSetsIt->second : emptyBs, leg, &err)) {
            errorMsg = err;
            return false;
        }

        if (legs.empty() && bbIt != backBearings.end()) {
            double az;
            if (ResolveAzimuth(knownPts, curName, bbIt->second.backSight, &az)) {
                startBearingDeg = az;
                hasStartBearing = true;
            }
            // Otherwise: no coordinates for the backsight station, so no bearing can be
            // resolved — hasStartBearing stays false, matching StarNetImport/Rw5Import.
        }

        legs.push_back(std::move(leg));
        consumed[static_cast<size_t>(g - groups.data())] = true;
    }

    // ---------- closing leg: the last setup shooting back to the start point.
    // Not a backbone StationRecord pair (the crew doesn't re-occupy the start
    // monument, just confirms closure from the last setup) — detected the same
    // way the single-record grammar always has (a shot named for the start). --
    bool isClosedLoop = false;
    {
        const std::string& lastId = stationSeq.back().first;
        if (const ShotGroup* g = findGroup(lastId, firstOccupied)) {
            const auto bbIt = backBearings.find(g->backBearingIdAttr);
            const bool backsightOk = stationSeq.size() < 2 || bbIt == backBearings.end() ||
                                     bbIt->second.backSight == stationSeq[stationSeq.size() - 2].second;
            if (backsightOk) {
                TraverseLeg leg;
                std::string err;
                const int bsId = (bbIt != backBearings.end() && !bbIt->second.backSight.empty()) ? GetId(bbIt->second.backSight) : 0;
                const auto bsSetsIt = backsightSetsByStation.find(g->stationIdAttr);
                const std::vector<TraverseMeasSet> emptyBs;
                if (PopulateLegFromGroup(*g, backBearings, stationRecs[g->stationIdAttr], GetId(firstOccupied), firstOccupied,
                                         bsId, bsSetsIt != backsightSetsByStation.end() ? bsSetsIt->second : emptyBs, leg, &err)) {
                    attachedBacksights.insert(g->stationIdAttr);
                    legs.push_back(std::move(leg));
                    isClosedLoop = true;
                    consumed[static_cast<size_t>(groupIndex[lastId + "\x1f" + firstOccupied])] = true;
                }
            }
        }
    }

    if (legs.empty()) {
        errorMsg = "no terrestrial traverse observations found";
        return false;
    }

    // ---------- every other shot is a side shot (REQ: issue #853) — a detail
    // point if its name has no known coordinates, a check shot if it does
    // (comparing against the already-known position). A name re-shot from more
    // than one setup gets a ".N" re-observation suffix for the 2nd/3rd/... time,
    // the same convention FbkImport uses for a repeated closing monument — GSTC
    // requires every STN's own point number to be unique. ----------------------
    std::vector<TraverseSideShot> sideShots;
    std::unordered_map<std::string, int> nameUseCount;
    for (const auto& st : stationSeq) nameUseCount[st.second] = 1;  // backbone names already "used".

    for (size_t gi = 0; gi < groups.size(); ++gi) {
        if (consumed[gi]) continue;
        const ShotGroup& g = groups[gi];

        int& useCount = nameUseCount[g.name];
        const std::string displayName = (useCount == 0) ? g.name : (g.name + "." + std::to_string(useCount));
        ++useCount;

        TraverseSideShot ss;
        ss.atStationId = GetId(stationNames[g.stationIdAttr]);
        ss.stationId = nextId++;
        idToName.emplace_back(ss.stationId, g.name);
        ss.description = displayName;
        ss.code = g.code;
        ss.sourceOrder = g.sourceOrder;
        ss.setupNumber = g.setupNumber;
        ss.timestampIso = g.timestampIso;
        ss.isZenithAngle = true;
        const auto bbIt = backBearings.find(g.backBearingIdAttr);
        if (bbIt != backBearings.end()) {
            ss.backsightCircleDeg = bbIt->second.face1Hz;
            ss.hasBacksightCircle = true;
            if (!bbIt->second.backSight.empty()) ss.backsightStationId = GetId(bbIt->second.backSight);
        }
        const StationRec& st = stationRecs[g.stationIdAttr];
        if (st.hasHeight) {
            ss.instrumentHeight = st.height * kMetersToFeet;
            ss.hasInstrumentHeight = true;
        }
        ss.rawSets = g.rawSets;

        if (!g.rawSets.empty()) {
            ReduceSideShotFromSets(ss);
            if (!g.rawAnyHasVa) ss.hasVertAngle = false;
        } else if (g.hasMta) {
            // Keep MTA slope distance raw with prismConstant explicit (matching PopulateLegFromGroup),
            // so GSTC round-trip and ComputeTraverse never apply prismConstant twice.
            ss.hasHorizAngle = true;
            ss.horizAngleDeg = TraverseNormBearing(g.mtaHz);
            ss.horizAngleBuf = TraverseFormatDist(ss.horizAngleDeg);
            ss.hasSlopeDist = (g.mtaSdFt > 0.0);
            ss.slopeDist = g.mtaSdFt;
            if (g.mtaHasPrismConstant) {
                ss.prismConstant = g.mtaPrismConstantFt;
                ss.hasPrismConstant = (std::abs(g.mtaPrismConstantFt) > 1e-12);
            }
            bool hasRawTh = false;
            const double rawTh = MeanRawTargetHeightFt(g.rawSets, &hasRawTh);
            if (st.hasHeight && (g.mtaHasTargetHeight || hasRawTh)) {
                ss.targetHeight = g.mtaHasTargetHeight ? g.mtaTargetHeightFt : rawTh;
                ss.hasTargetHeight = true;
            }
            if (g.mtaHasVa) {
                ss.hasVertAngle = true;
                ss.vertAngleDeg = g.mtaVa;
                ss.vertAngleBuf = TraverseFormatDist(g.mtaVa);
            }
        } else {
            double hz, va, sdFt, targetHeightFt = 0.0;
            bool hasVa = false, hasTargetHeight = false;
            std::string err;
            if (!ReduceSideShotGroup(g, backBearings, &hz, &va, &hasVa, &sdFt, &targetHeightFt, &hasTargetHeight, &err)) {
                errorMsg = err;
                return false;
            }
            ss.hasHorizAngle = true;
            ss.horizAngleDeg = hz;
            ss.horizAngleBuf = TraverseFormatDist(hz);
            ss.hasSlopeDist = (sdFt > 0.0);
            ss.slopeDist = sdFt;
            if (st.hasHeight && hasTargetHeight) {
                ss.targetHeight = targetHeightFt;
                ss.hasTargetHeight = true;
            }
            if (hasVa) {
                ss.hasVertAngle = true;
                ss.vertAngleDeg = va;
                ss.vertAngleBuf = TraverseFormatDist(va);
            }
        }
        const auto kpIt = knownPts.find(g.name);
        if (kpIt != knownPts.end() && kpIt->second.has) {
            ss.isCheckShot = true;
            ss.hasKnownCoords = true;
            ss.knownEasting = kpIt->second.e;
            ss.knownNorthing = kpIt->second.n;
        }
        sideShots.push_back(std::move(ss));
    }

    for (const ShotObs& shot : shots) {
        if (!shot.isBackSight || shot.isMta || !attachedBacksights.insert(shot.stationIdAttr).second) continue;
        TraverseSideShot check;
        check.atStationId = GetId(stationNames.at(shot.stationIdAttr));
        check.stationId = nextId++;
        idToName.emplace_back(check.stationId, shot.name);
        check.description = shot.name;
        check.isCheckShot = true;
        const auto bearing = backBearings.find(shot.backBearingIdAttr);
        if (bearing != backBearings.end()) {
            check.hasBacksightCircle = true;
            check.backsightCircleDeg = bearing->second.face1Hz;
            if (!bearing->second.backSight.empty()) check.backsightStationId = GetId(bearing->second.backSight);
        }
        const StationRec& setup = stationRecs.at(shot.stationIdAttr);
        check.hasInstrumentHeight = setup.hasHeight;
        check.instrumentHeight = setup.height * kMetersToFeet;
        check.rawSets = std::move(backsightSetsByStation.at(shot.stationIdAttr));
        ReduceSideShotFromSets(check);
        sideShots.push_back(std::move(check));
    }

    // ---------- assemble ------------------------------------------------------
    TraverseData newTd;
    newTd.importedFromMetric = true;
    newTd.stationNames = std::move(idToName);
    for (const std::string& note : sourceNotes)
        newTd.sourceComments.push_back({1, note, false});
    newTd.startStationId = GetId(firstOccupied);
    {
        const auto it = knownPts.find(firstOccupied);
        if (it != knownPts.end() && it->second.has) {
            newTd.startNorthing = it->second.n;
            newTd.startEasting = it->second.e;
            if (it->second.hasZ) newTd.startElevation = it->second.z;
        }
    }
    if (hasStartBearing) {
        newTd.startBearingDeg = startBearingDeg;
        newTd.hasStartBearing = true;
        newTd.startBearingBuf = TraverseFormatBearing(startBearingDeg);
    }

    newTd.legs = std::move(legs);
    newTd.sideShots = std::move(sideShots);
    newTd.isClosedLoop = isClosedLoop;

    td = std::move(newTd);
    return true;
}

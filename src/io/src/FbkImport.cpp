#include <GoSurvey/IO/FbkImportPublic.hpp>
#include <GoSurvey/Survey/TraverseCalcPublic.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

// ---------------------------------------------------------------------------
// This parser handles the Autodesk/Leica FBK (Field Book) format used by
// Civil 3D and Leica total stations.  Key records:
//
//   NEZ "name" northing easting elev  — known point coordinates
//   STN "name" [hi]                   — instrument setup (occupy)
//   BS  "name" hz_packed_dms          — backsight Hz circle reading
//   F1 VA "name" hz sd va             — face-1 observation (packed DMS angles)
//   F2 VA "name" hz sd va             — face-2 observation
//
// Angles use packed DMS: e.g. 317.59551 = 317°59'55.1"
// Distances are plain decimal.
// Lines / partial lines beginning with ! or -- are comments.
// ---------------------------------------------------------------------------

namespace {

static constexpr double kPi = 3.14159265358979323846;

// Unpack Autodesk packed DMS (D.MMSS) to decimal degrees.
static double UnpackFbkAngle(double packed) {
    const bool neg = (packed < 0.0);
    const double absVal = std::abs(packed);
    const double deg = std::floor(absVal);
    const double mmFull = (absVal - deg) * 100.0;
    const double mm = std::floor(mmFull + 1e-9);
    const double ss = (mmFull - mm) * 100.0;
    const double result = deg + mm / 60.0 + ss / 3600.0;
    return neg ? -result : result;
}

static double ComputeAzimuth(double fromN, double fromE, double toN, double toE) {
    const double dE = toE - fromE;
    const double dN = toN - fromN;
    double az = std::atan2(dE, dN) * (180.0 / kPi);
    if (az < 0.0) az += 360.0;
    return az;
}

// Parse a quoted name token: "KCP2" → KCP2
static bool ParseQuotedName(const std::string& tok, std::string* out) {
    if (tok.size() < 2 || tok.front() != '"' || tok.back() != '"')
        return false;
    *out = tok.substr(1, tok.size() - 2);
    return true;
}

// Tokenize a FBK line: strip inline "--" comment, split on whitespace,
// uppercase the first two tokens (record type and subtype code).
static std::vector<std::string> TokenizeFbkLine(const std::string& line) {
    std::string content = line;
    for (size_t i = 0; i + 1 < content.size(); ++i) {
        if (content[i] == '-' && content[i + 1] == '-') {
            if (i == 0 || std::isspace(static_cast<unsigned char>(content[i - 1]))) {
                content = content.substr(0, i);
                break;
            }
        }
    }
    std::vector<std::string> tokens;
    {
        std::istringstream ss(content);
        std::string tok;
        while (ss >> tok)
            tokens.push_back(tok);
    }
    // Uppercase only tokens[0] (record type). Quoted names must not be cased.
    if (!tokens.empty())
        for (char& c : tokens[0])
            c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return tokens;
}

// One foresight point's accumulated face observations within a setup.
struct PointObs {
    std::vector<double> f1Hz, f1Va, f1Sd;
    std::vector<double> f2Hz, f2Va, f2Sd;
    std::vector<double> targetHeights;  // PRISM in force at each observation; empty when none was given.
};

// One instrument setup (STN → BS → observations).
struct SetupRec {
    std::string stnName;
    std::string bsName;
    double bsHzDec = 0.0;    // backsight Hz reading in decimal degrees
    bool hasBs = false;
    double instrumentHeight = 0.0;
    bool hasInstrumentHeight = false;
    std::vector<std::string> obsOrder;     // unique point names in insertion order
    std::map<std::string, PointObs> obs;
};

// The backsight direction to subtract from a foresight read on the given faces: the mean of every
// backsight reading on those faces, on the face-1 frame. The BS record alone is only the first of them.
double BacksightCircle(const SetupRec& setup, bool face1, bool face2) {
    const auto it = setup.obs.find(setup.bsName);
    if (it == setup.obs.end()) return setup.bsHzDec;
    const PointObs& bs = it->second;
    const bool useF1 = face1 && !bs.f1Hz.empty();
    const bool useF2 = face2 && !bs.f2Hz.empty();
    if (useF1 && useF2)
        return TraverseAverageFaceHoriz(TraverseMeanCircleDeg(bs.f1Hz), TraverseMeanCircleDeg(bs.f2Hz));
    if (useF1) return TraverseMeanCircleDeg(bs.f1Hz);
    if (useF2) return TraverseNormBearing(TraverseMeanCircleDeg(bs.f2Hz) + 180.0);
    return setup.bsHzDec;
}

} // namespace


bool FbkImport(const char* path, TraverseData& td, std::string& errorMsg) {
    std::ifstream f(path);
    if (!f.is_open()) {
        errorMsg = "Cannot open file: ";
        errorMsg += path;
        return false;
    }

    struct KnownPt { double n = 0.0, e = 0.0, z = 0.0; };
    std::unordered_map<std::string, KnownPt> knownPts;

    std::vector<SetupRec> setups;
    SetupRec* cur = nullptr;
    double targetHeight = 0.0;
    bool hasTargetHeight = false;
    double toFeet = 1.0;
    double metersPerFoot = 0.3048;
    bool metric = false;
    int lineNo = 0;

    std::string line;
    while (std::getline(f, line)) {
        ++lineNo;
        if (!line.empty() && line.back() == '\r')
            line.pop_back();

        const auto tokens = TokenizeFbkLine(line);
        if (tokens.empty()) continue;

        const std::string& rec = tokens[0];
        // Skip comment lines (! at start or -- at start)
        if (rec[0] == '!' || (rec.size() >= 2 && rec[0] == '-' && rec[1] == '-'))
            continue;

        auto upper = [&](size_t i) {
            std::string s = i < tokens.size() ? tokens[i] : std::string();
            for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            return s;
        };
        // Settings that change what the numbers mean. One this importer cannot honour stops the import:
        // reading the file anyway would give a wrong answer without saying so.
        auto unsupported = [&](const std::string& what) {
            errorMsg = "line " + std::to_string(lineNo) + ": " + what + " is not supported";
            return false;
        };
        if (rec == "UNITS") {
            for (size_t i = 1; i < tokens.size() && tokens[i][0] != '!'; ++i) {
                const std::string u = upper(i);
                if (u.rfind("MET", 0) == 0) { toFeet = 1.0 / 0.3048; metric = true; }
                else if (u == "USFOOT") metersPerFoot = 1200.0 / 3937.0;
                else if (u != "FOOT" && u != "FEET" && u != "DMS") return unsupported("UNITS " + u);
            }
            continue;
        }
        if (rec == "HORIZ" || rec == "VERT" || rec == "ANGLES") {
            for (size_t i = 1; i < tokens.size() && tokens[i][0] != '!'; ++i) {
                const std::string a = upper(i);
                if (a != "ANGLE" && a != "RIGHT" && a != "ZENITH") return unsupported(rec + " " + a);
            }
            continue;
        }
        if (rec == "SF" && tokens.size() >= 2) {
            if (std::strtod(tokens[1].c_str(), nullptr) != 1.0)
                return unsupported("SF " + tokens[1] + " (set it to 1 and use the editor's Scale factor option)");
            continue;
        }
        if (rec == "PRISM" && tokens.size() >= 2) {
            char* ep = nullptr;
            const double height = std::strtod(tokens[1].c_str(), &ep);
            if (ep != tokens[1].c_str()) {
                targetHeight = height;
                hasTargetHeight = true;
            } else if (tokens.size() >= 3 && std::strtod(tokens[2].c_str(), nullptr) != 0.0) {
                return unsupported("PRISM " + upper(1) + " " + tokens[2]);
            }
            continue;
        }
        // ---- NEZ "name" northing easting elev ----
        if (rec == "NEZ" && tokens.size() >= 5) {
            std::string name;
            if (!ParseQuotedName(tokens[1], &name)) continue;
            KnownPt kp;
            kp.n = std::strtod(tokens[2].c_str(), nullptr) * toFeet;
            kp.e = std::strtod(tokens[3].c_str(), nullptr) * toFeet;
            kp.z = std::strtod(tokens[4].c_str(), nullptr) * toFeet;
            knownPts[name] = kp;
        }
        // ---- STN "name" [hi] ---- start a new setup
        else if (rec == "STN" && tokens.size() >= 2) {
            std::string name;
            if (!ParseQuotedName(tokens[1], &name)) continue;
            setups.emplace_back();
            setups.back().stnName = name;
            cur = &setups.back();
            if (tokens.size() >= 3) {
                char* ep = nullptr;
                cur->instrumentHeight = std::strtod(tokens[2].c_str(), &ep) * toFeet;
                cur->hasInstrumentHeight = ep != tokens[2].c_str();
            }
        }
        // ---- BS "name" hz_packed_dms ----
        else if (rec == "BS" && tokens.size() >= 3 && cur) {
            std::string name;
            if (!ParseQuotedName(tokens[1], &name)) continue;
            char* ep = nullptr;
            const double packed = std::strtod(tokens[2].c_str(), &ep);
            if (ep == tokens[2].c_str()) continue;
            cur->bsName   = name;
            cur->bsHzDec  = UnpackFbkAngle(packed);
            cur->hasBs    = true;
        }
        // ---- F1 VA "name" hz sd va  /  F2 VA "name" hz sd va ----
        else if ((rec == "F1" || rec == "F2") && tokens.size() >= 6 && cur) {
            // tokens[1] is the observation subtype; must be "VA" (case-insensitive)
            std::string subtype = tokens[1];
            for (char& c : subtype) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            if (subtype != "VA") continue;
            std::string name;
            if (!ParseQuotedName(tokens[2], &name)) continue;
            char* ep = nullptr;
            const double hz = UnpackFbkAngle(std::strtod(tokens[3].c_str(), &ep));
            if (ep == tokens[3].c_str()) continue;
            const double sd = std::strtod(tokens[4].c_str(), nullptr) * toFeet;
            const double va = UnpackFbkAngle(std::strtod(tokens[5].c_str(), nullptr));

            PointObs& po = cur->obs[name];
            if (std::find(cur->obsOrder.begin(), cur->obsOrder.end(), name)
                == cur->obsOrder.end())
                cur->obsOrder.push_back(name);

            if (hasTargetHeight) po.targetHeights.push_back(targetHeight * toFeet);

            if (rec == "F1") {
                po.f1Hz.push_back(hz);
                po.f1Va.push_back(va);
                po.f1Sd.push_back(sd);
            } else {
                po.f2Hz.push_back(hz);
                po.f2Va.push_back(va);
                po.f2Sd.push_back(sd);
            }
        }
        // All other records (JOB, TEMP, PRESS, etc.) are ignored.
    }

    if (setups.empty()) {
        errorMsg = "No STN records found — is this an Autodesk FBK file?";
        return false;
    }

    // ---------- sequential integer ID map (preserves encounter order) --------
    std::unordered_map<std::string, int> ptIdMap;
    int nextId = 1;
    auto GetId = [&](const std::string& name) -> int {
        auto it = ptIdMap.find(name);
        if (it != ptIdMap.end()) return it->second;
        const int id = nextId++;
        ptIdMap[name] = id;
        return id;
    };
    for (const auto& s : setups) {
        GetId(s.stnName);
        for (const auto& n : s.obsOrder) GetId(n);
    }

    // ---------- populate TraverseData ----------------------------------------
    td = TraverseData{};
    td.metersPerUnit = metric ? 0.3048 : metersPerFoot;
    td.importedFromMetric = metric;
    td.useFace1Face2 = false; // face averaging done during import; pre-averaged values in horizAngleDeg/vertAngleDeg

    // Starting station from first setup
    const SetupRec& first = setups[0];
    td.startStationId = GetId(first.stnName);
    {
        const auto it = knownPts.find(first.stnName);
        if (it != knownPts.end()) {
            td.startNorthing  = it->second.n;
            td.startEasting   = it->second.e;
            td.startElevation = it->second.z;
        }
    }

    // Reference bearing = azimuth from first STN to first BS (from coordinates)
    if (first.hasBs) {
        const auto itStn = knownPts.find(first.stnName);
        const auto itBs  = knownPts.find(first.bsName);
        if (itStn != knownPts.end() && itBs != knownPts.end()) {
            const double az = ComputeAzimuth(itStn->second.n, itStn->second.e,
                                             itBs->second.n,  itBs->second.e);
            td.startBearingDeg = az;
            td.hasStartBearing = true;
            td.startBearingBuf = TraverseFormatBearing(az);
        }
    }

    // Build traverse legs from every setup's foresight observations
    for (const auto& setup : setups) {
        if (!setup.hasBs) continue;

        for (const auto& pname : setup.obsOrder) {
            if (pname == setup.bsName) continue;  // skip backsight check shots

            const auto& po = setup.obs.at(pname);
            const bool hasF1 = !po.f1Hz.empty();
            const bool hasF2 = !po.f2Hz.empty();
            if (!hasF1 && !hasF2) continue;

            TraverseLeg leg;
            leg.stationId          = GetId(pname);
            leg.description        = pname;
            leg.isZenithAngle      = true;
            leg.backsightCircleDeg = BacksightCircle(setup, hasF1, hasF2);
            leg.hasBacksightCircle = setup.hasBs;     // (a setup with no BS is skipped above).

            // Heights change the elevation only as a pair; with one missing, neither is applied.
            if (setup.hasInstrumentHeight && !po.targetHeights.empty()) {
                leg.instrumentHeight = setup.instrumentHeight;
                double sum = 0.0;
                for (double h : po.targetHeights) sum += h;
                leg.targetHeight = sum / static_cast<double>(po.targetHeights.size());
            }

            // Populate raw measurement sets — the literal per-set F1/F2 circle
            // readings, slope distances, and zenith angles.  Pair by index;
            // unmatched singles carry forward.  The reduced per-leg values are
            // then derived from these by ReduceLegFromSets (ADR-003), so the
            // import path and the editor's edit path reduce identically.
            const size_t nSets = std::max(po.f1Hz.size(), po.f2Hz.size());
            for (size_t s = 0; s < nSets; ++s) {
                TraverseMeasSet ms;
                ms.setNo = static_cast<int>(s) + 1;
                if (s < po.f1Hz.size()) {
                    ms.f1HzDec = po.f1Hz[s];
                    ms.f1VaDec = (s < po.f1Va.size()) ? po.f1Va[s] : 90.0;
                    ms.f1Sd    = (s < po.f1Sd.size()) ? po.f1Sd[s] : 0.0;
                    ms.hasF1   = true;
                }
                if (s < po.f2Hz.size()) {
                    ms.f2HzDec = po.f2Hz[s];
                    ms.f2VaDec = (s < po.f2Va.size()) ? po.f2Va[s] : 90.0;
                    ms.f2Sd    = (s < po.f2Sd.size()) ? po.f2Sd[s] : 0.0;
                    ms.hasF2   = true;
                }
                leg.rawSets.push_back(ms);
            }

            ReduceLegFromSets(leg);  // fills horizAngleDeg / vertAngleDeg / slopeDist + buffers.
            td.legs.push_back(leg);
        }
    }

    if (td.legs.empty()) {
        errorMsg = "FBK parsed but no traverse legs could be extracted";
        return false;
    }

    // ---------- closed-loop detection ----------------------------------------
    // A loop traverse ends back on the start monument, typically re-observed
    // under a suffixed name (e.g. start "KCP2" closes as foresight "KCP2.1").
    // Strip a trailing ".<digits>" re-observation suffix and compare to the
    // start station name; if they match, this is a closed loop.
    {
        auto baseName = [](const std::string& s) -> std::string {
            const size_t dot = s.find_last_of('.');
            if (dot != std::string::npos && dot + 1 < s.size()) {
                bool allDigits = true;
                for (size_t i = dot + 1; i < s.size(); ++i)
                    if (!std::isdigit(static_cast<unsigned char>(s[i]))) { allDigits = false; break; }
                if (allDigits)
                    return s.substr(0, dot);
            }
            return s;
        };
        if (baseName(td.legs.back().description) == baseName(first.stnName)) {
            td.isClosedLoop = true;
            // A re-observation of the start is the fixed start monument, not an
            // extra free station. Otherwise the solver counts two extra unknowns.
            td.legs.back().stationId = td.startStationId;
        }
    }

    return true;
}

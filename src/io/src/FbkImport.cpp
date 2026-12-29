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

// One raw face-1 or face-2 observation with the target height in force at that shot.
struct FaceObs {
    double hz = 0.0;
    double va = 90.0;
    double sd = 0.0;
    double targetHeight = 0.0;
    bool hasTargetHeight = false;
    bool enabled = true;
    int sourceLine = 0;
};

// One foresight or backsight point's accumulated face observations within a setup.
struct PointObs {
    std::vector<FaceObs> f1;
    std::vector<FaceObs> f2;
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
    std::vector<std::string> leadingComments;
};

std::string TrimWhitespace(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::vector<TraverseMeasSet> BuildSetsFromPointObs(const PointObs& po) {
    std::vector<TraverseMeasSet> sets;
    const size_t nSets = std::max(po.f1.size(), po.f2.size());
    sets.reserve(nSets);
    for (size_t s = 0; s < nSets; ++s) {
        TraverseMeasSet ms;
        ms.setNo = static_cast<int>(s) + 1;
        if (s < po.f1.size()) {
            const FaceObs& o = po.f1[s];
            ms.f1HzDec = o.hz;
            ms.f1VaDec = o.va;
            ms.f1Sd    = o.sd;
            ms.hasF1   = true;
            ms.f1Enabled = o.enabled;
            ms.f1SourceLine = o.sourceLine;
            ms.f1TargetHeight    = o.targetHeight;
            ms.hasF1TargetHeight = o.hasTargetHeight;
        }
        if (s < po.f2.size()) {
            const FaceObs& o = po.f2[s];
            ms.f2HzDec = o.hz;
            ms.f2VaDec = o.va;
            ms.f2Sd    = o.sd;
            ms.hasF2   = true;
            ms.f2Enabled = o.enabled;
            ms.f2SourceLine = o.sourceLine;
            ms.f2TargetHeight    = o.targetHeight;
            ms.hasF2TargetHeight = o.hasTargetHeight;
        }
        sets.push_back(ms);
    }
    return sets;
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
    std::vector<std::string> pendingComments;
    double targetHeight = 0.0;
    bool hasTargetHeight = false;
    double toFeet = 1.0;
    double metersPerFoot = 0.3048;
    bool metric = false;
    int lineNo = 0;

    auto recordFaceShot = [&](const std::vector<std::string>& shotTokens, bool enabled) -> bool {
        if (!cur || shotTokens.size() < 6) return false;
        const std::string& faceRec = shotTokens[0];
        if (faceRec != "F1" && faceRec != "F2") return false;
        std::string subtype = shotTokens[1];
        for (char& c : subtype) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if (subtype != "VA") return false;
        std::string name;
        if (!ParseQuotedName(shotTokens[2], &name)) return false;
        char* ep = nullptr;
        const double hz = UnpackFbkAngle(std::strtod(shotTokens[3].c_str(), &ep));
        if (ep == shotTokens[3].c_str()) return false;
        const double sd = std::strtod(shotTokens[4].c_str(), nullptr) * toFeet;
        const double va = UnpackFbkAngle(std::strtod(shotTokens[5].c_str(), nullptr));

        PointObs& po = cur->obs[name];
        if (std::find(cur->obsOrder.begin(), cur->obsOrder.end(), name) == cur->obsOrder.end())
            cur->obsOrder.push_back(name);

        FaceObs obs;
        obs.hz = hz;
        obs.va = va;
        obs.sd = sd;
        obs.enabled = enabled;
        obs.sourceLine = lineNo;
        if (hasTargetHeight) {
            obs.targetHeight = targetHeight * toFeet;
            obs.hasTargetHeight = true;
        }
        if (faceRec == "F1") po.f1.push_back(obs);
        else po.f2.push_back(obs);
        return true;
    };

    std::string line;
    while (std::getline(f, line)) {
        ++lineNo;
        if (!line.empty() && line.back() == '\r')
            line.pop_back();

        const std::string trimmedLine = TrimWhitespace(line);
        if (trimmedLine.empty()) continue;

        // Leica / Civil 3D FBK marks user-disabled shots as "!Disabled by user F1 VA ..." / "!Disabled by user F2 VA ...".
        // Preserve them as disabled observations (excluded from reduction, visible and toggleable in the editor).
        if (trimmedLine[0] == '!') {
            const std::string body = TrimWhitespace(trimmedLine.substr(1));
            std::string bodyUpper = body;
            for (char& c : bodyUpper) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            constexpr const char* kDisabledPrefix = "DISABLED BY USER ";
            if (cur && bodyUpper.rfind(kDisabledPrefix, 0) == 0) {
                const auto disabledToks = TokenizeFbkLine(body.substr(std::strlen(kDisabledPrefix)));
                if (recordFaceShot(disabledToks, /*enabled=*/false))
                    continue;
            }
            if (!body.empty()) pendingComments.push_back(body);
            continue;
        }
        if (trimmedLine.size() >= 2 && trimmedLine[0] == '-' && trimmedLine[1] == '-') {
            const std::string body = TrimWhitespace(trimmedLine.substr(2));
            if (!body.empty()) pendingComments.push_back(body);
            continue;
        }

        const auto tokens = TokenizeFbkLine(line);
        if (tokens.empty()) continue;

        const std::string& rec = tokens[0];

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
            setups.back().leadingComments = std::move(pendingComments);
            pendingComments.clear();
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
            (void)recordFaceShot(tokens, /*enabled=*/true);
        }
        // Preserve informational records (JOB, TEMP, PRESS, etc.) as source comments so nothing is lost.
        else {
            pendingComments.push_back(trimmedLine);
        }
    }

    if (setups.empty()) {
        errorMsg = "No STN records found — is this an Autodesk FBK file?";
        return false;
    }

    // ---------- sequential integer ID map (preserves encounter order) --------
    std::unordered_map<std::string, int> ptIdMap;
    std::vector<std::pair<int, std::string>> idToName;
    int nextId = 1;
    auto GetId = [&](const std::string& name) -> int {
        auto it = ptIdMap.find(name);
        if (it != ptIdMap.end()) return it->second;
        const int id = nextId++;
        ptIdMap[name] = id;
        idToName.emplace_back(id, name);
        return id;
    };
    for (const auto& s : setups) {
        GetId(s.stnName);
        if (s.hasBs && !s.bsName.empty()) GetId(s.bsName);
        for (const auto& n : s.obsOrder) GetId(n);
    }

    // ---------- populate TraverseData ----------------------------------------
    td = TraverseData{};
    td.metersPerUnit = metric ? 0.3048 : metersPerFoot;
    td.importedFromMetric = metric;
    td.useFace1Face2 = false; // face averaging done during import; pre-averaged values in horizAngleDeg/vertAngleDeg
    td.stationNames = std::move(idToName);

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

    // Build traverse legs from every setup's foresight observations, keeping all
    // backsight F1/F2 check shots, disabled shots, and setup comments intact.
    int nextOrder = 1;
    for (const auto& setup : setups) {
        if (!setup.hasBs) continue;

        std::vector<TraverseMeasSet> setupBsSets;
        if (const auto bsIt = setup.obs.find(setup.bsName); bsIt != setup.obs.end())
            setupBsSets = BuildSetsFromPointObs(bsIt->second);

        bool attachedSetupComments = false;
        for (const auto& pname : setup.obsOrder) {
            if (pname == setup.bsName) continue;  // backsight shots are attached via leg.backsightRawSets

            const auto& po = setup.obs.at(pname);
            if (po.f1.empty() && po.f2.empty()) continue;

            TraverseLeg leg;
            leg.stationId          = GetId(pname);
            leg.description        = pname;
            leg.isZenithAngle      = true;
            leg.backsightCircleDeg = setup.bsHzDec;
            leg.hasBacksightCircle = setup.hasBs;
            leg.backsightStationId = !setup.bsName.empty() ? GetId(setup.bsName) : 0;
            leg.backsightName      = setup.bsName;
            leg.backsightRawSets   = setupBsSets;
            leg.sourceOrder        = nextOrder++;

            if (!attachedSetupComments) {
                for (const std::string& note : setup.leadingComments)
                    td.sourceComments.push_back({leg.sourceOrder, note, false});
                attachedSetupComments = true;
            }

            // Preserve setup instrument height even when PRISM is absent; ComputeTraverse
            // applies (HI - HT) only when both HI and HT are present.
            if (setup.hasInstrumentHeight) {
                leg.instrumentHeight = setup.instrumentHeight;
                leg.hasInstrumentHeight = true;
            }

            // Populate raw measurement sets — every F1/F2 circle reading, slope distance,
            // zenith angle, target height, enabled flag, and source line. ReduceLegFromSets
            // also derives backsightCircleDeg from enabled backsightRawSets.
            leg.rawSets = BuildSetsFromPointObs(po);
            ReduceLegFromSets(leg);
            td.legs.push_back(leg);
        }
        if (!attachedSetupComments && !setupBsSets.empty()) {
            TraverseSideShot check;
            check.atStationId = GetId(setup.stnName);
            check.backsightStationId = GetId(setup.bsName);
            check.stationId = nextId++;
            td.stationNames.emplace_back(check.stationId, setup.bsName);
            check.description = setup.bsName;
            check.isCheckShot = true;
            check.sourceOrder = nextOrder++;
            check.hasBacksightCircle = true;
            check.backsightCircleDeg = setup.bsHzDec;
            check.hasInstrumentHeight = setup.hasInstrumentHeight;
            check.instrumentHeight = setup.instrumentHeight;
            check.rawSets = std::move(setupBsSets);
            ReduceSideShotFromSets(check);
            for (const std::string& note : setup.leadingComments)
                td.sourceComments.push_back({check.sourceOrder, note, false});
            td.sideShots.push_back(std::move(check));
        }
    }
    for (const std::string& note : pendingComments)
        td.sourceComments.push_back({nextOrder, note, false});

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

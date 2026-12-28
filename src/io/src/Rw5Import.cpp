#include <GoSurvey/IO/Rw5ImportPublic.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <unordered_map>
#include <vector>

// ---------------------------------------------------------------------------
// Carlson SurvCE/SurvPC .rw5 importer (GitHub issue #846, Phase B). See
// Rw5Import.hpp for the exact supported grammar and the documented
// defined-gap/ignored-by-design boundaries. Grounded in Carlson's official
// "SurvCE Raw Data File Format (*.rw5) — Version 3.03" reference.
// ---------------------------------------------------------------------------

namespace {

std::vector<std::string> SplitComma(const std::string& line) {
    std::vector<std::string> toks;
    std::string cur;
    for (char c : line) {
        if (c == ',') { toks.push_back(cur); cur.clear(); }
        else cur += c;
    }
    toks.push_back(cur);
    return toks;
}

bool ParseDoubleTok(const std::string& s, double* out) {
    char* ep = nullptr;
    const double v = std::strtod(s.c_str(), &ep);
    if (ep == s.c_str() || *ep != '\0') return false;
    *out = v;
    return true;
}

// Finds a field matching `header` among `fields` (the record's tokens after
// the record-type token) and returns the value text after it. A single-
// letter header (only "N"/"E" in this format) must be followed by a literal
// space before the value, per the spec's own field-header table.
bool FindFieldStr(const std::vector<std::string>& fields, const char* header, std::string* valueOut) {
    const std::string h = header;
    for (const auto& tok : fields) {
        if (tok.size() >= 2 && tok[0] == '-' && tok[1] == '-') continue;  // a note field.
        if (h.size() == 1) {
            if (tok.size() > 2 && tok[0] == h[0] && tok[1] == ' ') {
                *valueOut = tok.substr(2);
                return true;
            }
        } else if (tok.size() > h.size() && tok.compare(0, h.size(), h) == 0) {
            *valueOut = tok.substr(h.size());
            return true;
        }
    }
    return false;
}

bool FindFieldNum(const std::vector<std::string>& fields, const char* header, double* valueOut) {
    std::string s;
    return FindFieldStr(fields, header, &s) && ParseDoubleTok(s, valueOut);
}

// Angles are written DDD.MMSSs: 57.1630 is 57d16'30". (Carlson's own direct/reverse samples prove it:
// zeniths 89.4305 and 270.1548 make a full circle only as degrees-minutes-seconds.)
bool FindFieldAngle(const std::vector<std::string>& fields, const char* header, double* degOut) {
    std::string s;
    double packed = 0.0;
    if (!FindFieldStr(fields, header, &s) || !ParseDoubleTok(s, &packed)) return false;
    const double a = std::abs(packed);
    const double deg = std::floor(a + 1e-9);
    const double mmss = std::max(0.0, (a - deg) * 100.0);
    const double min = std::floor(mmss + 1e-7);
    const double sec = std::max(0.0, (mmss - min) * 100.0);
    if (min >= 60.0 || sec > 60.0 - 1e-5) return false;  // not DDD.MMSS
    *degOut = std::copysign(deg + min / 60.0 + sec / 3600.0, packed);
    return true;
}

std::string FindTrailingNote(const std::vector<std::string>& fields) {
    for (const auto& tok : fields) {
        if (tok.size() > 2 && tok[0] == '-' && tok[1] == '-') {
            std::string note = tok.substr(2);
            size_t a = 0;
            while (a < note.size() && (note[a] == ' ' || note[a] == '\t')) ++a;
            size_t b = note.size();
            while (b > a && (note[b - 1] == ' ' || note[b - 1] == '\t')) --b;
            return note.substr(a, b - a);
        }
    }
    return {};
}

struct KnownPt { double n = 0.0, e = 0.0, z = 0.0; bool has = false, hasZ = false; };

}  // namespace

bool Rw5Import(const char* path, TraverseData& td, std::string& errorMsg) {
    std::ifstream f(path);
    if (!f.is_open()) {
        errorMsg = "Cannot open file: ";
        errorMsg += path;
        return false;
    }

    std::unordered_map<std::string, KnownPt> knownPts;

    bool haveOccupied = false;
    std::string currentOccupied;
    int setupNumber = 0;

    bool haveBackForCurrent = false;
    std::string currentBackPoint;   // BK's BP for the current OC, if given.
    bool haveCurrentBackPoint = false;

    bool sawFirstBk = false;
    std::string firstBackPoint;
    bool haveFirstBackPoint = false;
    bool haveFirstBackAz = false;
    double firstBackAzDeg = 0.0;

    std::string firstOccupied;
    bool haveFirstOccupied = false;

    double toFeet = 1.0;
    double metersPerFoot = 0.3048;
    bool metric = false;
    double instrumentHeight = 0.0, targetHeight = 0.0;  // LS values stay in force until changed.
    bool haveInstrumentHeight = false, haveTargetHeight = false;
    double backCircleDeg = 0.0;  // BK's BC: the circle reading on the backsight.

    std::vector<TraverseLeg> legs;
    std::vector<std::string> legOccupied;
    std::vector<TraverseMeasSet> currentSetupBsSets;
    struct PendingSideShot {
        int setupNumber = 0;
        std::string atName;
        std::string toName;
        std::string backName;
        TraverseSideShot shot;
    };
    std::vector<PendingSideShot> pendingSides;
    std::vector<std::string> sourceNotes;

    auto appendFaceToSets = [&](std::vector<TraverseMeasSet>& sets, double arDeg, double zeDeg, double sdFt,
                               bool haveTh, double thFt, int srcLine, bool forceF2 = false, bool forceF1 = false,
                               bool hasZenith = true) {
        const bool isF2 = forceF2 || (!forceF1 && zeDeg > 180.0);
        TraverseMeasSet* setPtr = nullptr;
        if (!sets.empty()) {
            TraverseMeasSet& last = sets.back();
            if (isF2 && last.hasF1 && !last.hasF2) setPtr = &last;
            else if (!isF2 && !last.hasF1 && last.hasF2) setPtr = &last;
        }
        if (!setPtr) {
            TraverseMeasSet ms;
            ms.setNo = static_cast<int>(sets.size()) + 1;
            sets.push_back(ms);
            setPtr = &sets.back();
        }
        if (isF2) {
            setPtr->hasF2 = true;
            setPtr->f2HzDec = TraverseNormBearing(arDeg);
            setPtr->f2VaDec = zeDeg;
            setPtr->f2HasZenith = hasZenith;
            setPtr->f2Sd = sdFt;
            setPtr->f2SourceLine = srcLine;
            setPtr->hasF2InstrumentHeight = haveInstrumentHeight;
            setPtr->f2InstrumentHeight = instrumentHeight;
            setPtr->hasF2TargetHeight = haveTh;
            setPtr->f2TargetHeight = haveTh ? thFt : 0.0;
        } else {
            setPtr->hasF1 = true;
            setPtr->f1HzDec = TraverseNormBearing(arDeg);
            setPtr->f1VaDec = zeDeg;
            setPtr->f1HasZenith = hasZenith;
            setPtr->f1Sd = sdFt;
            setPtr->f1SourceLine = srcLine;
            setPtr->hasF1InstrumentHeight = haveInstrumentHeight;
            setPtr->f1InstrumentHeight = instrumentHeight;
            setPtr->hasF1TargetHeight = haveTh;
            setPtr->f1TargetHeight = haveTh ? thFt : 0.0;
        }
    };

    std::string line;
    int lineNo = 0;
    while (std::getline(f, line)) {
        ++lineNo;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;

        const auto toks = SplitComma(line);
        if (toks.empty() || toks[0].empty()) continue;

        auto fail = [&](const std::string& msg) -> bool {
            errorMsg = "line " + std::to_string(lineNo) + ": " + msg;
            return false;
        };

        const std::string& code = toks[0];
        const std::vector<std::string> fields(toks.begin() + 1, toks.end());

        if (code.size() >= 2 && code[0] == '-' && code[1] == '-') {
            const std::string note = line.substr(2);
            if (!note.empty()) sourceNotes.push_back(note);
            continue;
        }

        if (code == "JB") {
            sourceNotes.push_back(line);
            continue;
        }

        if (code == "MO") {
            std::string un;
            if (FindFieldStr(fields, "UN", &un)) {  // without it the units already in force stay
                metric = un == "1";
                toFeet = metric ? 1.0 / 0.3048 : 1.0;
                metersPerFoot = un == "2" ? 1200.0 / 3937.0 : 0.3048;
            }
            // Settings that change what the numbers mean, which this importer cannot honour: stop
            // rather than read the file wrongly without saying so.
            double value = 0.0;
            if (FindFieldNum(fields, "AD", &value) && value != 0.0)
                return fail("MO declares south azimuths (AD1) — not supported");
            if (FindFieldNum(fields, "AU", &value) && value != 0.0)
                return fail("MO declares grads (AU1) — not supported");
            if (FindFieldNum(fields, "SF", &value) && value != 1.0)
                return fail("MO declares a scale factor — not supported; set SF to 1 and use the editor's Scale factor option");
            if (FindFieldNum(fields, "EO", &value) && value != 0.0)
                return fail("MO declares an EDM offset (EO) — not supported");
            continue;
        }

        if (code == "LS") {
            double height = 0.0;
            if (FindFieldNum(fields, "HI", &height)) { instrumentHeight = height * toFeet; haveInstrumentHeight = true; }
            if (FindFieldNum(fields, "HR", &height)) { targetHeight = height * toFeet; haveTargetHeight = true; }
            continue;
        }

        if (code == "SP") {
            std::string pn;
            double n, e;
            if (!FindFieldStr(fields, "PN", &pn) || !FindFieldNum(fields, "N", &n) ||
                !FindFieldNum(fields, "E", &e))
                return fail("expected SP with PN, N, and E fields");
            KnownPt kp;
            kp.n = n * toFeet;
            kp.e = e * toFeet;
            kp.has = true;
            double el;
            if (FindFieldNum(fields, "EL", &el)) { kp.z = el * toFeet; kp.hasZ = true; }
            knownPts[pn] = kp;
            continue;
        }

        if (code == "OC") {
            std::string op;
            if (!FindFieldStr(fields, "OP", &op)) return fail("expected OC with an OP field");
            currentOccupied = op;
            ++setupNumber;
            haveOccupied = true;
            haveBackForCurrent = false;
            haveCurrentBackPoint = false;
            currentSetupBsSets.clear();
            if (!haveFirstOccupied) {
                firstOccupied = op;
                haveFirstOccupied = true;
            }
            double n, e;
            if (FindFieldNum(fields, "N", &n) && FindFieldNum(fields, "E", &e)) {
                KnownPt kp;
                kp.n = n * toFeet;
                kp.e = e * toFeet;
                kp.has = true;
                double el;
                if (FindFieldNum(fields, "EL", &el)) { kp.z = el * toFeet; kp.hasZ = true; }
                knownPts[op] = kp;
            }
            continue;
        }

        if (code == "BK") {
            if (!haveOccupied) return fail("BK with no preceding OC");
            std::string op;
            if (!FindFieldStr(fields, "OP", &op)) return fail("expected BK with an OP field");
            if (op != currentOccupied) {
                std::string msg = "BK's OP (";
                msg += op;
                msg += ") doesn't match the currently occupied station (";
                msg += currentOccupied;
                msg += ")";
                return fail(msg);
            }

            std::string bp;
            const bool haveBp = FindFieldStr(fields, "BP", &bp);
            double bs;
            const bool haveBs = FindFieldAngle(fields, "BS", &bs);
            std::string text;
            if (!haveBs && FindFieldStr(fields, "BS", &text)) return fail("BK: BS is not a DDD.MMSS angle");
            backCircleDeg = 0.0;
            if (FindFieldStr(fields, "BC", &text) && !FindFieldAngle(fields, "BC", &backCircleDeg))
                return fail("BK: BC is not a DDD.MMSS angle");

            currentBackPoint = bp;
            haveCurrentBackPoint = haveBp;
            haveBackForCurrent = true;

            if (!sawFirstBk) {
                sawFirstBk = true;
                firstBackPoint = bp;
                haveFirstBackPoint = haveBp;
                firstBackAzDeg = bs;
                haveFirstBackAz = haveBs;
            }
            continue;
        }

        if (code == "TR") {
            if (!haveOccupied) return fail("TR with no preceding OC");
            if (!haveBackForCurrent)
                return fail("TR with no preceding BK for this setup — can't verify its backsight");

            std::string op, fp;
            if (!FindFieldStr(fields, "OP", &op) || !FindFieldStr(fields, "FP", &fp))
                return fail("expected TR with OP and FP fields");
            if (op != currentOccupied) {
                std::string msg = "TR's OP (";
                msg += op;
                msg += ") doesn't match the currently occupied station (";
                msg += currentOccupied;
                msg += ")";
                return fail(msg);
            }

            // Check if this TR is a repeat observation (e.g. Face 2 or an additional set)
            // on the immediately preceding leg from the same occupied station to the same foresight.
            const bool repeatSameLeg = !legs.empty() && legOccupied.back() == op && legs.back().description == fp;

            if (!repeatSameLeg) {
                // The chain: this leg's AT must be the previous leg's FP (or the start
                // station for the first leg), and its backsight (BK's BP) must be the
                // station occupied before THAT — exactly the FROM-validation
                // StarNetImport does, just driven by OC/BK state instead of inline
                // tokens. An unverifiable backsight (BS given but no BP) is a defined
                // gap rather than a silently-trusted angle once there's a prior leg to
                // check it against.
                const std::string expectedAt = legs.empty() ? firstOccupied : legs.back().description;
                if (op != expectedAt) {
                    std::string msg = "TR's OP (";
                    msg += op;
                    msg += ") doesn't continue the traverse chain (expected ";
                    msg += expectedAt;
                    msg += ")";
                    return fail(msg);
                }
                if (!legs.empty()) {
                    const std::string expectedBack = (legs.size() == 1) ? firstOccupied : legs[legs.size() - 2].description;
                    if (!haveCurrentBackPoint) {
                        std::string msg = "this setup's BK has no BP to verify against the traverse chain "
                                           "(expected backsight ";
                        msg += expectedBack;
                        msg += ")";
                        return fail(msg);
                    }
                    if (currentBackPoint != expectedBack) {
                        std::string msg = "this setup's backsight (";
                        msg += currentBackPoint;
                        msg += ") doesn't match the station the traverse chain expects (";
                        msg += expectedBack;
                        msg += ")";
                        return fail(msg);
                    }
                }
            }

            double ar = 0.0, al = 0.0;
            const bool haveAr = FindFieldAngle(fields, "AR", &ar);
            const bool haveAl = (!haveAr) && FindFieldAngle(fields, "AL", &al);
            if (!haveAr && !haveAl) {
                std::string dummy;
                if (FindFieldStr(fields, "AZ", &dummy) || FindFieldStr(fields, "BR", &dummy) ||
                    FindFieldStr(fields, "DR", &dummy) || FindFieldStr(fields, "DL", &dummy))
                    return fail("TR uses an AZ/BR/DR/DL angle field — only AR/AL are supported");
                return fail("expected a TR angle field (AR or AL) in DDD.MMSS");
            }

            double ze = 0.0, va = 0.0;
            const bool haveZe = FindFieldAngle(fields, "ZE", &ze);
            const bool haveVa = (!haveZe) && FindFieldAngle(fields, "VA", &va);
            if (!haveZe && !haveVa) {
                std::string dummy;
                if (FindFieldStr(fields, "CE", &dummy))
                    return fail("TR uses a CE (change-elevation) field — not supported, no angle to reduce");
                return fail("expected a TR vertical field (ZE or VA) in DDD.MMSS");
            }

            double sd = 0.0, hd = 0.0;
            const bool haveSd = FindFieldNum(fields, "SD", &sd);
            const bool haveHd = (!haveSd) && FindFieldNum(fields, "HD", &hd);
            if (!haveSd && !haveHd) return fail("expected a TR distance field (SD or HD)");

            const std::string noteCode = FindTrailingNote(fields);

            if (repeatSameLeg) {
                if (!haveAr || !haveZe || !haveSd || legs.back().rawSets.empty())
                    return fail("repeated TR observation on the same leg requires AR, ZE, and SD fields");
                TraverseLeg& prev = legs.back();
                if (prev.code.empty() && !noteCode.empty()) prev.code = noteCode;
                std::vector<TraverseMeasSet> savedBs = std::move(prev.backsightRawSets);
                appendFaceToSets(prev.rawSets, ar, ze, sd * toFeet, haveTargetHeight, targetHeight, lineNo);
                ReduceLegFromSets(prev);
                prev.backsightRawSets = std::move(savedBs);
                continue;
            }

            TraverseLeg leg;
            leg.description = fp;
            leg.code = noteCode;
            leg.backsightName = haveCurrentBackPoint ? currentBackPoint : std::string();
            if (haveInstrumentHeight) {
                leg.instrumentHeight = instrumentHeight;
                leg.hasInstrumentHeight = true;
            }
            if (haveAr && haveZe && haveSd) {
                leg.backsightCircleDeg = backCircleDeg;
                leg.hasBacksightCircle = true;
                appendFaceToSets(leg.rawSets, ar, ze, sd * toFeet, haveTargetHeight, targetHeight, lineNo);
                ReduceLegFromSets(leg);
            } else {
                leg.hasHorizAngle = true;
                // AR is the circle reading; the turned angle is measured from the backsight's reading.
                leg.horizAngleDeg = TraverseNormBearing(haveAr ? ar - backCircleDeg : 360.0 - al);
                leg.hasVertAngle = true;
                leg.isZenithAngle = haveZe;
                leg.vertAngleDeg = haveZe ? ze : va;
                if (haveZe && ze > 180.0) {  // read on face 2: bring both circles onto the face-1 frame.
                    leg.vertAngleDeg = 360.0 - ze;
                    leg.horizAngleDeg = TraverseNormBearing(leg.horizAngleDeg + 180.0);
                }
                if (haveTargetHeight) {
                    leg.targetHeight = targetHeight;
                    leg.hasTargetHeight = true;
                }
                if (haveSd) { leg.slopeDist = sd * toFeet; leg.hasSlopeDist = (sd > 0.0); }
                else { leg.horizDist = hd * toFeet; leg.hasHorizDist = (hd > 0.0); }
            }
            leg.backsightRawSets = currentSetupBsSets;

            legs.push_back(std::move(leg));
            legOccupied.push_back(op);
            continue;
        }

        if (code == "BD" || code == "BR") {
            double ar = 0.0, ze = 0.0, sd = 0.0;
            if (haveOccupied && FindFieldAngle(fields, "AR", &ar)) {
                const bool hasZenith = FindFieldAngle(fields, "ZE", &ze);
                (void)FindFieldNum(fields, "SD", &sd);
                appendFaceToSets(currentSetupBsSets, ar, ze, sd * toFeet, haveTargetHeight, targetHeight, lineNo,
                                 code == "BR", code == "BD", hasZenith);
                if (!legs.empty() && legOccupied.back() == currentOccupied)
                    legs.back().backsightRawSets = currentSetupBsSets;
            }
            continue;
        }

        if (code == "SS" || code == "FD" || code == "FR") {
            std::string op, fp;
            double ar = 0.0, al = 0.0, ze = 90.0, va = 0.0, sd = 0.0, hd = 0.0;
            const bool haveOp = FindFieldStr(fields, "OP", &op);
            const bool haveFp = FindFieldStr(fields, "FP", &fp);
            const bool haveAr = FindFieldAngle(fields, "AR", &ar);
            const bool haveAl = (!haveAr) && FindFieldAngle(fields, "AL", &al);
            const bool haveZe = FindFieldAngle(fields, "ZE", &ze);
            const bool haveVa = (!haveZe) && FindFieldAngle(fields, "VA", &va);
            const bool haveSd = FindFieldNum(fields, "SD", &sd);
            const bool haveHd = (!haveSd) && FindFieldNum(fields, "HD", &hd);
            if (haveOccupied && haveOp && op == currentOccupied && haveFp && (haveAr || haveAl) && (haveSd || haveHd)) {
                if (code == "SS" && haveCurrentBackPoint && fp == currentBackPoint && haveAr && haveZe && haveSd) {
                    appendFaceToSets(currentSetupBsSets, ar, ze, sd * toFeet, haveTargetHeight, targetHeight, lineNo);
                    if (!legs.empty() && legOccupied.back() == currentOccupied)
                        legs.back().backsightRawSets = currentSetupBsSets;
                } else {
                    const std::string noteCode = FindTrailingNote(fields);
                    PendingSideShot* existing = nullptr;
                    for (auto& ps : pendingSides) {
                        if (ps.setupNumber == setupNumber && ps.toName == fp) { existing = &ps; break; }
                    }
                    if (!existing) {
                        PendingSideShot ps;
                        ps.setupNumber = setupNumber;
                        ps.atName = op;
                        ps.toName = fp;
                        if (haveCurrentBackPoint) ps.backName = currentBackPoint;
                        ps.shot.description = fp;
                        ps.shot.code = noteCode;
                        ps.shot.isZenithAngle = haveZe || !haveVa;
                        ps.shot.backsightCircleDeg = backCircleDeg;
                        ps.shot.hasBacksightCircle = true;
                        if (haveInstrumentHeight) {
                            ps.shot.instrumentHeight = instrumentHeight;
                            ps.shot.hasInstrumentHeight = true;
                        }
                        pendingSides.push_back(std::move(ps));
                        existing = &pendingSides.back();
                    }
                    TraverseSideShot& ss = existing->shot;
                    if (ss.code.empty() && !noteCode.empty()) ss.code = noteCode;
                    if (haveAr && haveZe && haveSd) {
                        appendFaceToSets(ss.rawSets, ar, ze, sd * toFeet, haveTargetHeight, targetHeight, lineNo,
                                         code == "FR", code == "FD");
                        ReduceSideShotFromSets(ss);
                    } else {
                        ss.hasHorizAngle = true;
                        ss.horizAngleDeg = TraverseNormBearing(haveAr ? ar - backCircleDeg : 360.0 - al);
                        if (haveZe || haveVa) {
                            ss.hasVertAngle = true;
                            ss.isZenithAngle = haveZe;
                            ss.vertAngleDeg = haveZe ? ze : va;
                            if (haveZe && ze > 180.0) {
                                ss.vertAngleDeg = 360.0 - ze;
                                ss.horizAngleDeg = TraverseNormBearing(ss.horizAngleDeg + 180.0);
                            }
                        }
                        if (haveTargetHeight) {
                            ss.targetHeight = targetHeight;
                            ss.hasTargetHeight = true;
                        }
                        if (haveSd) { ss.slopeDist = sd * toFeet; ss.hasSlopeDist = (sd > 0.0); }
                        else { ss.horizDist = hd * toFeet; ss.hasHorizDist = (hd > 0.0); }
                    }
                }
            }
            continue;
        }

        if (code == "OF") {
            sourceNotes.push_back(line);
            continue;
        }

        if (code == "GPS" || code == "BP" || code == "G0" || code == "G1" || code == "G2" ||
            code == "G3" || code == "G4")
            return fail("unsupported RW5 GNSS record \"" + code + "\" (GPS vectors are out of scope, see #847)");

        return fail("unsupported RW5 record type \"" + code + "\"");
    }

    if (legs.empty()) {
        errorMsg = "no TR (traverse) records found";
        return false;
    }

    // ---------- sequential integer id map (preserves encounter order) --------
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
    GetId(firstOccupied);
    if (haveFirstBackPoint && !firstBackPoint.empty()) GetId(firstBackPoint);
    for (auto& leg : legs) {
        leg.stationId = GetId(leg.description);
        if (!leg.backsightName.empty()) leg.backsightStationId = GetId(leg.backsightName);
    }
    std::vector<TraverseSideShot> sideShots;
    std::unordered_map<std::string, int> sideNameCount;
    sideNameCount[firstOccupied] = 1;
    for (const auto& leg : legs) sideNameCount[leg.description] = 1;
    for (auto& ps : pendingSides) {
        int& count = sideNameCount[ps.toName];
        const std::string disp = (count == 0) ? ps.toName : (ps.toName + "." + std::to_string(count));
        ++count;
        ps.shot.atStationId = GetId(ps.atName);
        if (!ps.backName.empty()) ps.shot.backsightStationId = GetId(ps.backName);
        ps.shot.stationId = nextId++;
        idToName.emplace_back(ps.shot.stationId, ps.toName);
        ps.shot.description = disp;
        const auto kpIt = knownPts.find(ps.toName);
        if (kpIt != knownPts.end() && kpIt->second.has) {
            ps.shot.isCheckShot = true;
            ps.shot.hasKnownCoords = true;
            ps.shot.knownEasting = kpIt->second.e;
            ps.shot.knownNorthing = kpIt->second.n;
        }
        sideShots.push_back(std::move(ps.shot));
    }

    td = TraverseData{};
    td.metersPerUnit = metric ? 0.3048 : metersPerFoot;
    td.importedFromMetric = metric;
    td.startStationId = GetId(firstOccupied);
    td.stationNames = std::move(idToName);
    for (const std::string& note : sourceNotes)
        td.sourceComments.push_back({1, note, false});
    {
        const auto it = knownPts.find(firstOccupied);
        if (it != knownPts.end() && it->second.has) {
            td.startNorthing = it->second.n;
            td.startEasting = it->second.e;
            if (it->second.hasZ) td.startElevation = it->second.z;
        }
    }

    if (haveFirstBackAz) {
        td.startBearingDeg = firstBackAzDeg;
        td.hasStartBearing = true;
        td.startBearingBuf = TraverseFormatBearing(firstBackAzDeg);
    } else if (haveFirstBackPoint) {
        const auto itStn = knownPts.find(firstOccupied);
        const auto itBs = knownPts.find(firstBackPoint);
        if (itStn != knownPts.end() && itStn->second.has && itBs != knownPts.end() && itBs->second.has) {
            const double dE = itBs->second.e - itStn->second.e;
            const double dN = itBs->second.n - itStn->second.n;
            double az = std::atan2(dE, dN) * (180.0 / 3.14159265358979323846);
            if (az < 0.0) az += 360.0;
            td.startBearingDeg = az;
            td.hasStartBearing = true;
            td.startBearingBuf = TraverseFormatBearing(az);
        }
    }

    td.legs = std::move(legs);
    td.sideShots = std::move(sideShots);

    if (!td.legs.empty() && td.legs.back().description == firstOccupied)
        td.isClosedLoop = true;

    return true;
}

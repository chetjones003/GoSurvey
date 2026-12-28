#include <GoSurvey/IO/Rw5RawObsImport.hpp>

#include <GoSurvey/Survey/FieldReplay.hpp>
#include <GoSurvey/Survey/TraverseCalcPublic.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <locale>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace GoSurvey::IO::rawobs {

namespace {

namespace rmodel = GoSurvey::Survey::rawobs;

std::vector<std::string> SplitComma(const std::string& line) {
  std::vector<std::string> toks;
  std::string cur;
  for (char c : line) {
    if (c == ',') {
      toks.push_back(cur);
      cur.clear();
    } else {
      cur += c;
    }
  }
  toks.push_back(cur);
  return toks;
}

std::string Trim(std::string s) {
  std::size_t a = 0;
  while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
  std::size_t b = s.size();
  while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
  return s.substr(a, b - a);
}

bool ParseDoubleTok(const std::string& s, double* out) {
  const std::string t = Trim(s);
  if (t.empty()) return false;
  std::istringstream input(t);
  input.imbue(std::locale::classic());
  double v = 0.0;
  input >> std::noskipws >> v;
  if (!input || !input.eof() || !std::isfinite(v)) return false;
  *out = v;
  return true;
}

bool ParsePositiveInt(const std::string& s, int* out) {
  const std::string t = Trim(s);
  if (t.empty()) return false;
  for (char c : t) {
    if (!std::isdigit(static_cast<unsigned char>(c))) return false;
  }
  try {
    const long long v = std::stoll(t);
    if (v <= 0 || v > 2000000000LL) return false;
    *out = static_cast<int>(v);
    return true;
  } catch (...) {
    return false;
  }
}

bool FindFieldStr(const std::vector<std::string>& fields, const char* header, std::string* valueOut) {
  const std::string h = header;
  for (const auto& tok : fields) {
    if (tok.size() >= 2 && tok[0] == '-' && tok[1] == '-') continue;
    if (h.size() == 1) {
      if (tok.size() > 2 && tok[0] == h[0] && tok[1] == ' ') {
        *valueOut = Trim(tok.substr(2));
        return true;
      }
    } else if (tok.size() > h.size() && tok.compare(0, h.size(), h) == 0) {
      *valueOut = Trim(tok.substr(h.size()));
      return true;
    }
  }
  return false;
}

bool FindFieldNum(const std::vector<std::string>& fields, const char* header, double* valueOut) {
  std::string s;
  return FindFieldStr(fields, header, &s) && ParseDoubleTok(s, valueOut);
}

bool FindFieldAngle(const std::vector<std::string>& fields, const char* header, double* degOut) {
  std::string s;
  double packed = 0.0;
  if (!FindFieldStr(fields, header, &s) || !ParseDoubleTok(s, &packed)) return false;
  const double a = std::fabs(packed);
  const double deg = std::floor(a + 1e-9);
  const double mmss = std::max(0.0, (a - deg) * 100.0);
  const double min = std::floor(mmss + 1e-7);
  const double sec = std::max(0.0, (mmss - min) * 100.0);
  if (min >= 60.0 || sec > 60.0 - 1e-5) return false;
  *degOut = std::copysign(deg + min / 60.0 + sec / 3600.0, packed);
  return true;
}

std::string FindTrailingNote(const std::vector<std::string>& fields) {
  for (const auto& tok : fields) {
    if (tok.size() > 2 && tok[0] == '-' && tok[1] == '-') {
      return Trim(tok.substr(2));
    }
  }
  return {};
}

}  // namespace

bool ImportRw5RawObservationsText(const std::string& rw5Text, const std::string& sourceFileName,
                                  double targetMetersPerUnit, rmodel::RawObservationBook* outBook,
                                  std::string* outError) {
  if (!outBook) return false;
  const double dstMpu = (targetMetersPerUnit > 1e-9) ? targetMetersPerUnit : 0.3048;

  rmodel::RawObservationBook book;
  book.sourceFileName = sourceFileName;
  book.metersPerUnit = dstMpu;
  book.scaleFactor = 1.0;

  double srcMetersPerUnit = 0.3048;  // RW5 UN0 default: international feet.
  double lenScale = srcMetersPerUnit / dstMpu;
  bool curvRef = false;
  double edmOffset = 0.0;

  double activeHi = 0.0;
  bool hasActiveHi = false;
  double activeHr = 0.0;
  bool hasActiveHr = false;

  int currentSetupIdx = -1;
  bool currentSetupHadShots = false;
  double currentBackCircleDeg = 0.0;
  std::string activeDateYmd;
  std::string pendingTimestampIso;
  int nextShotOrder = 0;

  auto extractRecordTimestamp = [&](const std::vector<std::string>& flds, bool consumePending) -> std::string {
    std::string dtStr, tmStr, tsStr;
    if (FindFieldStr(flds, "DT", &dtStr)) {
      std::string ymd;
      if (GoSurvey::Survey::ExtractFieldDateYmd(dtStr, &ymd)) activeDateYmd = ymd;
    }
    if (FindFieldStr(flds, "TS", &tsStr)) {
      std::string iso;
      if (GoSurvey::Survey::ParseFieldTimestampIso(tsStr, activeDateYmd, &iso)) {
        if (iso.size() >= 10) activeDateYmd = iso.substr(0, 10);
        if (consumePending) pendingTimestampIso.clear();
        return iso;
      }
    }
    if (FindFieldStr(flds, "TM", &tmStr)) {
      std::string iso;
      if (GoSurvey::Survey::ParseFieldTimestampIso(tmStr, activeDateYmd, &iso)) {
        if (consumePending) pendingTimestampIso.clear();
        return iso;
      }
    }
    if (consumePending && !pendingTimestampIso.empty()) {
      std::string out = std::move(pendingTimestampIso);
      pendingTimestampIso.clear();
      return out;
    }
    return {};
  };

  auto parseCommentOrG0Timestamp = [&](const std::string& rawLine, bool isG0,
                                       const std::vector<std::string>& flds) {
    if (isG0) {
      // Carlson G0 GNSS header: e.g. G0,05/14/2026 09:15:32,... or G0,DT05-14-2026,TM09:15:32
      std::string inlineTs = extractRecordTimestamp(flds, false);
      if (!inlineTs.empty()) {
        pendingTimestampIso = std::move(inlineTs);
        return;
      }
      for (const std::string& tok : flds) {
        std::string ymd;
        if (GoSurvey::Survey::ExtractFieldDateYmd(tok, &ymd)) activeDateYmd = ymd;
        std::string iso;
        if (GoSurvey::Survey::ParseFieldTimestampIso(tok, activeDateYmd, &iso)) {
          if (iso.size() >= 10) activeDateYmd = iso.substr(0, 10);
          pendingTimestampIso = std::move(iso);
          return;
        }
      }
      return;
    }
    // `--` comment line: parse explicit date/time comments like `--DT05-14-2026,TM09:15:32`,
    // `--TS2026-05-14 09:15:32`, `--Time: 09:15:32`, `--Date/Time: 05/14/2026 09:15:32`.
    std::string noteBody = Trim(rawLine);
    if (noteBody.size() >= 2 && noteBody[0] == '-' && noteBody[1] == '-') {
      noteBody = Trim(noteBody.substr(2));
    }
    if (noteBody.empty()) return;
    std::string ymd;
    const bool hasDateInNote = GoSurvey::Survey::ExtractFieldDateYmd(noteBody, &ymd);
    if (hasDateInNote) activeDateYmd = ymd;
    if (hasDateInNote) {
      std::string iso;
      if (GoSurvey::Survey::ParseFieldTimestampIso(noteBody, activeDateYmd, &iso)) {
        pendingTimestampIso = std::move(iso);
      }
      return;
    }
    // Time-only comment: require an explicit tag (TM/TS/TIME) or full HH:MM:SS so notes like "--Ratio 1:20" never match.
    std::string upper = noteBody;
    for (char& ch : upper) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    const bool hasExplicitTag =
        upper.rfind("TM", 0) == 0 || upper.rfind("TS", 0) == 0 || upper.rfind("TIME", 0) == 0 ||
        upper.find(" TM") != std::string::npos || upper.find(",TM") != std::string::npos;
    const bool hasTwoColons = (std::count(noteBody.begin(), noteBody.end(), ':') >= 2);
    if ((hasExplicitTag || hasTwoColons) && !activeDateYmd.empty()) {
      std::string iso;
      if (GoSurvey::Survey::ParseFieldTimestampIso(noteBody, activeDateYmd, &iso)) {
        pendingTimestampIso = std::move(iso);
      }
    }
  };

  // Deterministic numeric ID assignment for point names: reserve every explicit positive integer
  // name across the entire file first so named stations (e.g. "BASE") never steal numeric IDs like "1".
  std::unordered_map<std::string, int> nameToId;
  std::unordered_set<int> usedIds;
  {
    std::istringstream preScan(rw5Text);
    std::string preLine;
    while (std::getline(preScan, preLine)) {
      if (!preLine.empty() && preLine.back() == '\r') preLine.pop_back();
      const auto toks = SplitComma(preLine);
      if (toks.size() < 2) continue;
      const std::string c = Trim(toks[0]);
      if (c.size() >= 2 && c[0] == '-' && c[1] == '-') continue;
      const std::vector<std::string> flds(toks.begin() + 1, toks.end());
      std::string v;
      int parsed = 0;
      for (const char* key : {"PN", "OP", "FP", "BP"}) {
        if (FindFieldStr(flds, key, &v) && ParsePositiveInt(v, &parsed)) {
          usedIds.insert(parsed);
          nameToId[v] = parsed;
        }
      }
    }
  }
  int nextFallbackId = 1;
  auto resolvePointId = [&](const std::string& name) -> int {
    if (const auto it = nameToId.find(name); it != nameToId.end()) return it->second;
    int parsed = 0;
    if (ParsePositiveInt(name, &parsed) && usedIds.find(parsed) == usedIds.end()) {
      nameToId[name] = parsed;
      usedIds.insert(parsed);
      return parsed;
    }
    while (usedIds.find(nextFallbackId) != usedIds.end()) ++nextFallbackId;
    const int assigned = nextFallbackId++;
    nameToId[name] = assigned;
    usedIds.insert(assigned);
    return assigned;
  };

  // Keyed O(1) lookup for merging repeated face observations (e.g. FD/FR) only within identical HI/HR context.
  std::unordered_map<std::string, std::size_t> latestShotByKey;

  // For averaging multi-face observations (FD/FR or repeated SS/TR on same setup+point).
  struct FaceAccum {
    std::vector<double> hzList;
    std::vector<double> vaList;
    std::vector<double> sdList;
    std::vector<double> hdList;
    bool isZenith = true;
  };
  std::vector<FaceAccum> shotAccums;

  auto recordShotAngleDist = [&](std::size_t shotIdx, double hzDeg, bool haveVa, bool isZenith, double vaDeg,
                                 bool haveSd, double sdVal, bool haveHd, double hdVal) {
    rmodel::RawShot& sh = book.shots[shotIdx];
    FaceAccum& acc = shotAccums[shotIdx];

    // Normalize face-2 zenith readings (> 180 deg) into face-1 frame.
    double f1Hz = TraverseNormBearing(hzDeg);
    double f1Va = vaDeg;
    if (haveVa && isZenith && vaDeg > 180.0) {
      f1Va = 360.0 - vaDeg;
      f1Hz = TraverseNormBearing(f1Hz + 180.0);
    }

    acc.hzList.push_back(f1Hz);
    if (haveVa) {
      acc.isZenith = isZenith;
      acc.vaList.push_back(f1Va);
    }
    if (haveSd) acc.sdList.push_back(sdVal);
    if (haveHd) acc.hdList.push_back(hdVal);

    sh.hasHorizAngle = true;
    sh.horizAngleDeg = TraverseMeanCircleDeg(acc.hzList);
    if (!acc.vaList.empty()) {
      double sum = 0.0;
      for (double v : acc.vaList) sum += v;
      sh.hasVertAngle = true;
      sh.isZenithAngle = acc.isZenith;
      sh.vertAngleDeg = sum / static_cast<double>(acc.vaList.size());
    }
    if (!acc.sdList.empty()) {
      double sum = 0.0;
      for (double v : acc.sdList) sum += v;
      sh.hasSlopeDist = true;
      sh.slopeDist = sum / static_cast<double>(acc.sdList.size());
    } else if (!acc.hdList.empty()) {
      double sum = 0.0;
      for (double v : acc.hdList) sum += v;
      sh.hasHorizDist = true;
      sh.horizDist = sum / static_cast<double>(acc.hdList.size());
    }
  };

  std::istringstream stream(rw5Text);
  std::string line;
  int lineNo = 0;

  auto fail = [&](const std::string& msg) -> bool {
    if (outError) *outError = "RW5 line " + std::to_string(lineNo) + ": " + msg;
    return false;
  };

  while (std::getline(stream, line)) {
    ++lineNo;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (Trim(line).empty()) continue;

    const auto toks = SplitComma(line);
    if (toks.empty() || toks[0].empty()) continue;
    const std::string code = Trim(toks[0]);
    const std::vector<std::string> fields(toks.begin() + 1, toks.end());

    if (code.size() >= 2 && code[0] == '-' && code[1] == '-') {
      parseCommentOrG0Timestamp(line, false, fields);
      continue;
    }
    if (code == "JB") {
      std::string dtStr;
      if (FindFieldStr(fields, "DT", &dtStr)) {
        std::string ymd;
        if (GoSurvey::Survey::ExtractFieldDateYmd(dtStr, &ymd)) activeDateYmd = ymd;
      }
      continue;
    }
    if (code == "G0") {
      parseCommentOrG0Timestamp(line, true, fields);
      continue;
    }
    if (code == "OF" || code == "BD" || code == "BR" || code == "BP" ||
        code == "G1" || code == "G2" || code == "G3" || code == "G4") {
      continue;
    }

    if (code == "MO") {
      std::string un;
      if (FindFieldStr(fields, "UN", &un)) {
        if (un == "1") srcMetersPerUnit = 1.0;
        else if (un == "2") srcMetersPerUnit = 1200.0 / 3937.0;
        else srcMetersPerUnit = 0.3048;
        lenScale = srcMetersPerUnit / dstMpu;
      }
      double v = 0.0;
      if (FindFieldNum(fields, "AD", &v) && v != 0.0) {
        return fail("south azimuths (AD1) are not supported.");
      }
      if (FindFieldNum(fields, "AU", &v) && v != 0.0) {
        return fail("grads angle unit (AU1) is not supported.");
      }
      if (FindFieldNum(fields, "SF", &v) && v > 0.0) {
        book.scaleFactor = v;
      }
      if (FindFieldNum(fields, "EC", &v)) {
        curvRef = (v != 0.0);
      }
      if (FindFieldNum(fields, "EO", &v)) {
        edmOffset = v * lenScale;
      }
      continue;
    }

    if (code == "LS") {
      double h = 0.0;
      if (FindFieldNum(fields, "HI", &h)) {
        activeHi = h * lenScale;
        hasActiveHi = true;
        if (currentSetupIdx >= 0 && static_cast<std::size_t>(currentSetupIdx) < book.setups.size() &&
            !currentSetupHadShots) {
          rmodel::RawSetup& st = book.setups[static_cast<std::size_t>(currentSetupIdx)];
          st.origInstrumentHeight = activeHi;
          st.instrumentHeight = activeHi;
          st.hasInstrumentHeight = true;
        }
      }
      if (FindFieldNum(fields, "HR", &h)) {
        activeHr = h * lenScale;
        hasActiveHr = true;
      }
      continue;
    }

    if (code == "SP") {
      std::string pn;
      double n = 0.0, e = 0.0;
      if (!FindFieldStr(fields, "PN", &pn) || !FindFieldNum(fields, "N", &n) || !FindFieldNum(fields, "E", &e)) {
        return fail("SP record requires PN, N, and E fields.");
      }
      rmodel::RawKnownPoint kp;
      kp.name = pn;
      kp.pointId = resolvePointId(pn);
      kp.northing = n * lenScale;
      kp.easting = e * lenScale;
      double el = 0.0;
      if (FindFieldNum(fields, "EL", &el)) {
        kp.elevation = el * lenScale;
        kp.hasElevation = true;
      }
      kp.rawCode = FindTrailingNote(fields);
      kp.sourceLine = lineNo;
      kp.timestampIso = extractRecordTimestamp(fields, /*consumePending=*/false);
      book.knownPoints.push_back(kp);
      continue;
    }

    if (code == "GS" || code == "GPS") {
      std::string pn;
      double n = 0.0, e = 0.0;
      if (FindFieldStr(fields, "PN", &pn) && FindFieldNum(fields, "N", &n) && FindFieldNum(fields, "E", &e)) {
        double el = 0.0;
        (void)FindFieldNum(fields, "EL", &el);
        rmodel::RawShot sh;
        sh.kind = rmodel::RawRecordKind::GnssShot;
        sh.pointName = pn;
        sh.pointId = resolvePointId(pn);
        sh.rawCode = FindTrailingNote(fields);
        sh.sourceLine = lineNo;
        sh.shotOrder = ++nextShotOrder;
        sh.timestampIso = extractRecordTimestamp(fields, /*consumePending=*/true);
        sh.setupIndex = -1;
        sh.baseNorthing = n * lenScale;
        sh.baseEasting = e * lenScale;
        sh.baseElevation = el * lenScale;
        sh.usesSetupInstrumentHeight = false;
        if (hasActiveHr) {
          sh.origRodHeight = activeHr;
          sh.rodHeight = activeHr;
          sh.hasRodHeight = true;
        }
        book.shots.push_back(std::move(sh));
        shotAccums.emplace_back();
      }
      continue;
    }

    if (code == "OC") {
      std::string op;
      if (!FindFieldStr(fields, "OP", &op)) return fail("OC record requires an OP field.");
      rmodel::RawSetup setup;
      setup.setupNumber = static_cast<int>(book.setups.size()) + 1;
      setup.occupiedName = op;
      setup.occupiedPointId = resolvePointId(op);
      setup.sourceLine = lineNo;
      setup.timestampIso = extractRecordTimestamp(fields, /*consumePending=*/true);
      double n = 0.0, e = 0.0;
      if (FindFieldNum(fields, "N", &n) && FindFieldNum(fields, "E", &e)) {
        setup.hasExplicitCoords = true;
        setup.explicitNorthing = n * lenScale;
        setup.explicitEasting = e * lenScale;
        double el = 0.0;
        if (FindFieldNum(fields, "EL", &el)) {
          setup.explicitElevation = el * lenScale;
          setup.hasExplicitElevation = true;
        }
      }
      if (hasActiveHi) {
        setup.origInstrumentHeight = activeHi;
        setup.instrumentHeight = activeHi;
        setup.hasInstrumentHeight = true;
      }
      currentSetupIdx = static_cast<int>(book.setups.size());
      currentSetupHadShots = false;
      currentBackCircleDeg = 0.0;
      book.setups.push_back(std::move(setup));
      continue;
    }

    if (code == "BK") {
      if (currentSetupIdx < 0) return fail("BK record with no preceding OC setup.");
      rmodel::RawSetup& setup = book.setups[static_cast<std::size_t>(currentSetupIdx)];
      std::string op;
      if (FindFieldStr(fields, "OP", &op) && op != setup.occupiedName) {
        return fail("BK's OP (" + op + ") does not match currently occupied station (" + setup.occupiedName + ").");
      }
      std::string bp;
      if (FindFieldStr(fields, "BP", &bp)) setup.backsightName = bp;
      double bs = 0.0;
      if (FindFieldAngle(fields, "BS", &bs)) {
        setup.hasBacksightAzimuth = true;
        setup.backsightAzimuthDeg = bs;
      }
      double bc = 0.0;
      if (FindFieldAngle(fields, "BC", &bc)) {
        setup.backsightCircleDeg = bc;
        currentBackCircleDeg = bc;
      }
      continue;
    }

    if (code == "TR" || code == "SS" || code == "FD" || code == "FR") {
      if (currentSetupIdx < 0) return fail(code + " record with no preceding OC setup.");
      std::string op, fp;
      if (!FindFieldStr(fields, "OP", &op) || !FindFieldStr(fields, "FP", &fp)) {
        return fail(code + " record requires OP and FP fields.");
      }

      const rmodel::RawSetup& setup = book.setups[static_cast<std::size_t>(currentSetupIdx)];
      if (op != setup.occupiedName) {
        return fail(code + "'s OP (" + op + ") does not match currently occupied station (" +
                    setup.occupiedName + ").");
      }
      // Skip backsight check sideshots (SS pointing back at the backsight station with no new point).
      if (code == "SS" && !setup.backsightName.empty() && fp == setup.backsightName) {
        continue;
      }

      double ar = 0.0, al = 0.0;
      const bool haveAr = FindFieldAngle(fields, "AR", &ar);
      const bool haveAl = (!haveAr) && FindFieldAngle(fields, "AL", &al);
      if (!haveAr && !haveAl) return fail(code + " record requires an AR or AL angle field.");

      double ze = 90.0, va = 0.0;
      const bool haveZe = FindFieldAngle(fields, "ZE", &ze);
      const bool haveVa = (!haveZe) && FindFieldAngle(fields, "VA", &va);

      double sd = 0.0, hd = 0.0;
      const bool haveSd = FindFieldNum(fields, "SD", &sd);
      const bool haveHd = (!haveSd) && FindFieldNum(fields, "HD", &hd);
      if (!haveSd && !haveHd) return fail(code + " record requires an SD or HD distance field.");
      if (haveSd && !haveZe && !haveVa) {
        return fail(code + " record with slope distance (SD) requires a valid ZE or VA vertical angle.");
      }

      const double turnedDeg = TraverseNormBearing(haveAr ? (ar - currentBackCircleDeg) : (360.0 - al));
      const std::string noteCode = FindTrailingNote(fields);
      const rmodel::RawRecordKind recKind =
          (code == "TR") ? rmodel::RawRecordKind::TraverseLeg : rmodel::RawRecordKind::SideShot;

      // Keyed O(1) lookup for merging repeated face observations ONLY when HI/HR height context matches.
      const std::string obsKey =
          std::to_string(currentSetupIdx) + "|" + std::to_string(static_cast<int>(recKind)) + "|" + fp;
      std::size_t targetIdx = book.shots.size();
      if (const auto keyIt = latestShotByKey.find(obsKey); keyIt != latestShotByKey.end()) {
        const auto& prev = book.shots[keyIt->second];
        const bool hiSame = (prev.hasInstrumentHeight == hasActiveHi) &&
                            (!hasActiveHi || std::fabs(prev.instrumentHeight - activeHi) <= 1e-9);
        const bool hrSame = (prev.hasRodHeight == hasActiveHr) &&
                            (!hasActiveHr || std::fabs(prev.rodHeight - activeHr) <= 1e-9);
        if (hiSame && hrSame) {
          targetIdx = keyIt->second;
        }
      }

      const std::string shotTs = extractRecordTimestamp(fields, /*consumePending=*/true);
      if (targetIdx == book.shots.size()) {
        rmodel::RawShot sh;
        sh.kind = recKind;
        sh.pointName = fp;
        sh.pointId = resolvePointId(fp);
        sh.rawCode = noteCode;
        sh.setupIndex = currentSetupIdx;
        sh.sourceLine = lineNo;
        sh.shotOrder = ++nextShotOrder;
        sh.timestampIso = shotTs;
        sh.curvRefEnabled = curvRef;
        if (std::fabs(edmOffset) > 1e-12) {
          sh.prismConstant = edmOffset;
          sh.hasPrismConstant = true;
        }
        sh.usesSetupInstrumentHeight =
            (!hasActiveHi || !setup.hasInstrumentHeight || std::fabs(activeHi - setup.instrumentHeight) <= 1e-9);
        if (hasActiveHi) {
          sh.origInstrumentHeight = activeHi;
          sh.instrumentHeight = activeHi;
          sh.hasInstrumentHeight = true;
        }
        if (hasActiveHr) {
          sh.origRodHeight = activeHr;
          sh.rodHeight = activeHr;
          sh.hasRodHeight = true;
        }
        book.shots.push_back(std::move(sh));
        shotAccums.emplace_back();
        latestShotByKey[obsKey] = targetIdx;
      } else {
        if (book.shots[targetIdx].rawCode.empty() && !noteCode.empty()) {
          book.shots[targetIdx].rawCode = noteCode;
        }
        if (book.shots[targetIdx].timestampIso.empty() && !shotTs.empty()) {
          book.shots[targetIdx].timestampIso = shotTs;
        }
      }

      currentSetupHadShots = true;
      recordShotAngleDist(targetIdx, turnedDeg, haveZe || haveVa, haveZe || !haveVa, haveZe ? ze : va,
                          haveSd, sd * lenScale, haveHd, hd * lenScale);
      continue;
    }
  }

  if (book.shots.empty() && book.knownPoints.empty()) {
    if (outError) *outError = "No raw shots or control points were found in the RW5 file.";
    return false;
  }

  rmodel::ReduceRawObservations(book);
  for (const rmodel::RawSetup& s : book.setups) {
    if (!s.resolved) {
      if (outError) {
        *outError = "RW5 line " + std::to_string(s.sourceLine) + " (Setup " + std::to_string(s.setupNumber) +
                    ", Stn " + s.occupiedName + "): " +
                    (s.errorMsg.empty() ? "Setup could not be resolved." : s.errorMsg);
      }
      return false;
    }
  }
  for (const rmodel::RawShot& sh : book.shots) {
    if (!sh.computed) {
      if (outError) {
        *outError = "RW5 line " + std::to_string(sh.sourceLine) + " (Pt " + sh.pointName + "): " +
                    (sh.errorMsg.empty() ? "Shot could not be reduced." : sh.errorMsg);
      }
      return false;
    }
  }

  *outBook = std::move(book);
  return true;
}

bool ImportRw5RawObservationsFile(const std::filesystem::path& path, double targetMetersPerUnit,
                                  rmodel::RawObservationBook* outBook, std::string* outError) {
  std::ifstream f(path, std::ios::binary);
  if (!f.is_open()) {
    if (outError) *outError = "Could not open RW5 file: " + path.u8string();
    return false;
  }
  std::ostringstream ss;
  ss << f.rdbuf();
  if (f.bad()) {
    if (outError) *outError = "Failed reading RW5 file: " + path.u8string();
    return false;
  }
  return ImportRw5RawObservationsText(ss.str(), path.filename().u8string(), targetMetersPerUnit, outBook, outError);
}

}  // namespace GoSurvey::IO::rawobs

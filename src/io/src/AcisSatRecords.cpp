#include "AcisSatRecords.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <sstream>
#include <utility>

namespace acissat {

namespace {

std::string Trim(const std::string& s) {
  size_t a = s.find_first_not_of(" \t\r\n");
  if (a == std::string::npos)
    return {};
  size_t b = s.find_last_not_of(" \t\r\n");
  return s.substr(a, b - a + 1);
}

std::vector<std::string> SplitWhitespace(const std::string& s) {
  std::vector<std::string> out;
  std::istringstream iss(s);
  std::string tok;
  while (iss >> tok)
    out.push_back(tok);
  return out;
}

}  // namespace

/// Splits the SAT text into records: skips the 3 mandated ACIS header lines, then splits the
/// remainder on '#' (every record, including the last, ends with one).
std::vector<SatRecord> Tokenize(const std::string& sat) {
  std::vector<std::string> lines;
  {
    std::istringstream iss(sat);
    std::string line;
    while (std::getline(iss, line))
      lines.push_back(line);
  }
  size_t headerLinesSeen = 0;
  size_t bodyStart = 0;
  for (size_t i = 0; i < lines.size(); ++i) {
    if (Trim(lines[i]).empty())
      continue;
    ++headerLinesSeen;
    if (headerLinesSeen == 3) {
      bodyStart = i + 1;
      break;
    }
  }
  std::string body;
  for (size_t i = bodyStart; i < lines.size(); ++i) {
    body += lines[i];
    body += ' ';
  }
  std::vector<SatRecord> records;
  size_t pos = 0;
  while (pos < body.size()) {
    size_t hash = body.find('#', pos);
    std::string chunk = Trim(hash == std::string::npos ? body.substr(pos) : body.substr(pos, hash - pos));
    pos = (hash == std::string::npos) ? body.size() : hash + 1;
    if (chunk.empty())
      continue;
    if (chunk.rfind("End-of-ACIS", 0) == 0)
      continue;
    std::vector<std::string> toks = SplitWhitespace(chunk);
    if (toks.empty())
      continue;
    SatRecord rec;
    rec.type = toks.front();
    rec.fields.assign(toks.begin() + 1, toks.end());
    records.push_back(std::move(rec));
  }
  return records;
}

[[nodiscard]] bool DetectPlantAsmSatStream(const std::vector<SatRecord>& recs) {
  bool plantFaceLayout = false;
  bool plantSolidHistory = false;
  for (const SatRecord& r : recs) {
    if (r.type == "persubent-acadSolidHistory-attrib")
      plantSolidHistory = true;
    if (r.type == "face" && r.fields.size() >= 9 && !r.fields[0].empty() && r.fields[0][0] == '$' &&
        r.fields[0] != "$-1" && r.fields[1] == "-1" && r.fields[2] == "$-1")
      plantFaceLayout = true;
  }
  // Civil 3D ACISOUT shares the face token layout but not Plant's solid-history attribs (issue #473).
  return plantFaceLayout && plantSolidHistory;
}

/// The ACIS header's third line is `<mm-per-unit> <resabs> <resnor>`; a standalone `.sat` file
/// carries no other unit hint. Returns 0 when the line cannot be read.
double HeaderMmPerUnit(const std::string& sat) {
  std::istringstream iss(sat);
  std::string line;
  int seen = 0;
  while (std::getline(iss, line)) {
    if (Trim(line).empty())
      continue;
    if (++seen < 3)
      continue;
    const std::string t = Trim(line);
    char* end = nullptr;
    const double v = std::strtod(t.c_str(), &end);
    return (end != t.c_str() && std::isfinite(v) && v > 0.0) ? v : 0.0;
  }
  return 0.0;
}

/// Real ACIS/ASM writes each entity record with a leading `$attribute -1 $pattern` triple and, on
/// several records, extra pointer/parameter fields the hand-authored fixture schema this parser was
/// first built against (ADR-051, GitHub #299) omits. Rather than fork every field accessor, this
/// rewrites a real-format record's `fields` in place to that simplified layout — dropping the
/// attribute/pattern/id fields, curve/surface bound markers, and coedge back-pointers, while
/// preserving edge parameter ranges needed for partial rim arcs (Plant ASM, issue #786). Unknown
/// record types (`color-adesk-attrib`, and `transform`, which `Build` reads with its real layout)
/// are left untouched so `$n` record numbering stays intact (GitHub #473).
///
/// LibreDWG's ASM→SAT conversion (AcDs / ShapeManager, issue #786) can emit `shell`/`face`/`transform`
/// records while the `body`/`lump` pair stays inside the binary `asmheader` wrapper. Append a
/// fixture-schema body/lump that points at the first shell (and optional transform) so `Build` can run.
/// Plant ASM loop records carry a bare record-id `-1` field and put `next/coedge/owner` at [3..5].
/// Rewrite to the hand-authored fixture layout (`loop $-1 $next $coedge $owner`) \ref WalkLoop expects.
/// Plant `body` records place the lump pointer at field [3] (`body $-1 -1 $-1 $lump $-1 $transform`).
void AdaptPlantAsmBodyRecord(std::vector<SatRecord>& recs) {
  for (SatRecord& r : recs) {
    if (r.type != "body" || r.fields.size() < 4)
      continue;
    if (r.fields[1] != "-1" || r.fields[2] != "$-1")
      continue;
    if (r.fields[3].empty() || r.fields[3][0] != '$')
      continue;
    const std::string lump = r.fields[3];
    const std::string transform =
        (r.fields.size() > 5 && !r.fields[5].empty() && r.fields[5][0] == '$') ? r.fields[5] : std::string("$-1");
    r.fields = {"$-1", lump, "$-1", transform};
  }
}

void AdaptPlantAsmLumpShellRecords(std::vector<SatRecord>& recs) {
  for (SatRecord& r : recs) {
    if (r.type == "lump" && r.fields.size() >= 5 && r.fields[1] == "-1" && r.fields[4][0] == '$') {
      const std::string owner = (r.fields.size() > 5 && r.fields[5][0] == '$') ? r.fields[5] : std::string("$-1");
      r.fields = {"$-1", "$-1", r.fields[4], owner};
      continue;
    }
    if (r.type == "shell" && r.fields.size() >= 6 && r.fields[1] == "-1") {
      std::string facePtr = "$-1";
      std::string ownerPtr = "$-1";
      for (size_t i = 3; i < r.fields.size(); ++i) {
        if (r.fields[i].empty() || r.fields[i][0] != '$' || r.fields[i] == "$-1")
          continue;
        const int id = static_cast<int>(std::strtol(r.fields[i].c_str() + 1, nullptr, 10));
        if (id < 0 || static_cast<size_t>(id) >= recs.size())
          continue;
        if (recs[static_cast<size_t>(id)].type == "face" && facePtr == "$-1")
          facePtr = r.fields[i];
        else if (facePtr != "$-1")
          ownerPtr = r.fields[i];
      }
      r.fields = {"$-1", "$-1", "$-1", facePtr, "$-1", ownerPtr};
    }
  }
}

void AdaptPlantAsmEdgeRecords(std::vector<SatRecord>& recs) {
  auto pick = [](const SatRecord& r, std::initializer_list<size_t> idx) {
    std::vector<std::string> out;
    for (size_t i : idx)
      out.push_back(i < r.fields.size() ? r.fields[i] : std::string("$-1"));
    return out;
  };
  auto edgeHasParamRange = [](const std::vector<std::string>& f) {
    if (f.size() < 8)
      return false;
    auto isNum = [](const std::string& tok) {
      if (tok.empty() || tok[0] == '$')
        return false;
      char* end = nullptr;
      const double v = std::strtod(tok.c_str(), &end);
      return end != tok.c_str() && std::isfinite(v);
    };
    return f[3][0] == '$' && isNum(f[4]) && f[5][0] == '$' && isNum(f[6]);
  };
  for (SatRecord& r : recs) {
    if (r.type != "edge" || r.fields.size() < 8 || r.fields[1] != "-1")
      continue;
    // Real Plant ASM: curve at [8] ($-1 for null-curve seams); [7] is a coedge back-pointer.
    if (edgeHasParamRange(r.fields)) {
      std::vector<std::string> nf = pick(r, {0, 3, 5, 8});
      nf.push_back(r.fields[4]);
      nf.push_back(r.fields[6]);
      r.fields = std::move(nf);
    } else if (r.fields.size() <= 5) {
      r.fields = pick(r, {0, 1, 2, 3});
    } else {
      r.fields = pick(r, {0, 3, 5, 8});
    }
  }
}

/// Plant ASM skips \ref NormalizeRealAcisSchema (face records must stay on the Plant layout). Rewrite
/// vertex/point/curve/surface numeric fields to the fixture layout the importer already expects.
void AdaptPlantAsmVertexPointAndGeometryRecords(std::vector<SatRecord>& recs) {
  auto pick = [](const SatRecord& r, std::initializer_list<size_t> idx) {
    std::vector<std::string> out;
    for (size_t i : idx)
      out.push_back(i < r.fields.size() ? r.fields[i] : std::string("$-1"));
    return out;
  };
  for (SatRecord& r : recs) {
    if (r.type == "vertex") {
      size_t pt = 4;
      if (r.fields.size() > 4 && !r.fields[4].empty() && r.fields[4][0] != '$')
        pt = 5;
      r.fields = pick(r, {0, 3, pt});
    } else if (r.type == "point") {
      r.fields = pick(r, {0, 3, 4, 5});
    } else if (r.type == "ellipse-curve") {
      r.fields = pick(r, {0, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12});
    } else if (r.type == "straight-curve") {
      r.fields = pick(r, {0, 3, 4, 5, 6, 7, 8});
    } else if (r.type == "plane-surface") {
      r.fields = pick(r, {0, 3, 4, 5, 6, 7, 8, 9, 10, 11});
    } else if (r.type == "cone-surface") {
      r.fields = pick(r, {0, 3, 4, 5, 6, 7, 8, 9, 10, 11, 15, 16, 17, 12});
      // Plant often leaves sin/cos as 0/1 placeholders; the ref-direction length is the section radius.
      if (r.fields.size() > 12) {
        double sinA = 0.0;
        double cosA = 1.0;
        char* end = nullptr;
        sinA = std::strtod(r.fields[10].c_str(), &end);
        if (end == r.fields[10].c_str())
          sinA = 0.0;
        end = nullptr;
        cosA = std::strtod(r.fields[11].c_str(), &end);
        if (end == r.fields[11].c_str())
          cosA = 1.0;
        if (std::fabs(sinA) < 1e-12 && std::fabs(cosA - 1.0) < 1e-12) {
          double rx = 0.0;
          double ry = 0.0;
          double rz = 0.0;
          end = nullptr;
          rx = std::strtod(r.fields[7].c_str(), &end);
          if (end != r.fields[7].c_str()) {
            end = nullptr;
            ry = std::strtod(r.fields[8].c_str(), &end);
            end = nullptr;
            rz = std::strtod(r.fields[9].c_str(), &end);
            const double refLen = std::hypot(rx, std::hypot(ry, rz));
            if (refLen > kTol)
              r.fields[12] = std::to_string(refLen);
          }
        }
      }
    } else if (r.type == "torus-surface") {
      r.fields = pick(r, {0, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13});
    } else if (r.type == "sphere-surface") {
      r.fields = pick(r, {0, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12});
    }
  }
}

void AdaptPlantAsmCoedgeRecords(std::vector<SatRecord>& recs) {
  for (SatRecord& r : recs) {
    if (r.type != "coedge" || r.fields.size() < 8)
      continue;
    if (r.fields[1] != "-1")
      continue;
    if (r.fields.size() < 8 || r.fields[3].empty() || r.fields[3][0] != '$' || r.fields[6].empty() ||
        r.fields[6][0] != '$')
      continue;
    std::string sense = r.fields[7];
    if (sense == "I")
      sense = "reversed";
    else if (sense == "F")
      sense = "forward";
    const std::string owner =
        (r.fields.size() > 8 && !r.fields[8].empty() && r.fields[8][0] == '$') ? r.fields[8] : std::string("$-1");
    const std::string partner =
        (r.fields[5].empty() || r.fields[5][0] != '$') ? std::string("$-1") : r.fields[5];
    r.fields = {"$-1", r.fields[3], r.fields[4], partner, r.fields[6], sense, owner};
  }
}

void AdaptPlantAsmLoopRecords(std::vector<SatRecord>& recs) {
  for (SatRecord& r : recs) {
    if (r.type != "loop" || r.fields.size() < 6)
      continue;
    if (r.fields[1] != "-1" || r.fields[2] != "$-1")
      continue;
    if (r.fields[3].empty() || r.fields[3][0] != '$' || r.fields[4].empty() || r.fields[4][0] != '$')
      continue;
    const std::string owner = (r.fields.size() > 5 && !r.fields[5].empty()) ? r.fields[5] : std::string("$-1");
    r.fields = {"$-1", r.fields[3], r.fields[4], owner};
  }
}

void SynthesizeBodyLumpIfMissing(std::vector<SatRecord>& recs) {
  for (const SatRecord& r : recs)
    if (r.type == "body")
      return;
  int shellIdx = -1;
  for (size_t i = 0; i < recs.size(); ++i) {
    if (recs[i].type == "shell") {
      shellIdx = static_cast<int>(i);
      break;
    }
  }
  if (shellIdx < 0)
    return;
  int transformIdx = -1;
  for (size_t i = 0; i < recs.size(); ++i) {
    if (recs[i].type == "transform") {
      transformIdx = static_cast<int>(i);
      break;
    }
  }
  const int lumpIdx = static_cast<int>(recs.size());
  SatRecord lump;
  lump.type = "lump";
  // Real ACIS layout (pre-`NormalizeRealAcisSchema`); field 4 is the shell pointer.
  lump.fields = {"$-1", "-1", "$-1", "$-1", "$" + std::to_string(shellIdx), "$-1"};
  recs.push_back(std::move(lump));
  SatRecord body;
  body.type = "body";
  body.fields = {"$-1",
                 "-1",
                 "$-1",
                 "$" + std::to_string(lumpIdx),
                 "$-1",
                 transformIdx >= 0 ? "$" + std::to_string(transformIdx) : std::string("$-1")};
  recs.push_back(std::move(body));
}

/// Detection: a real-format `body` record's second field is the bare id `-1`; the fixture schema's
/// is the `$lump` pointer. Returns true when the stream was real-format (and was rewritten).
bool NormalizeRealAcisSchema(std::vector<SatRecord>& recs) {
  const SatRecord* body = nullptr;
  for (const SatRecord& r : recs)
    if (r.type == "body") {
      body = &r;
      break;
    }
  if (body == nullptr || body->fields.size() < 2 || body->fields[1].empty() || body->fields[1][0] == '$')
    return false;  // fixture schema, or no body — leave it to the existing path / error
  // LibreDWG Plant ASM (issue #786): same face token layout as some Civil exports, but Plant also carries
  // `persubent-acadSolidHistory-attrib`. Skip real-ACIS rewrite only for that stream — Civil flange (#473)
  // shares the face layout and still needs `NormalizeRealAcisSchema`.
  if (DetectPlantAsmSatStream(recs))
    return false;

  auto edgeHasParamRange = [](const std::vector<std::string>& f) {
    if (f.size() < 8)
      return false;
    auto isNum = [](const std::string& tok) {
      if (tok.empty() || tok[0] == '$')
        return false;
      char* end = nullptr;
      const double v = std::strtod(tok.c_str(), &end);
      return end != tok.c_str() && std::isfinite(v);
    };
    return f[3][0] == '$' && isNum(f[4]) && f[5][0] == '$' && isNum(f[6]) && f[7][0] == '$';
  };

  auto pick = [](const SatRecord& r, std::initializer_list<size_t> idx) {
    std::vector<std::string> out;
    for (size_t i : idx)
      out.push_back(i < r.fields.size() ? r.fields[i] : std::string("$-1"));
    return out;
  };
  for (SatRecord& r : recs) {
    // Field indices below are into the real record, AFTER the record type name:
    //   [0]=$attrib [1]=id(-1) [2]=$pattern, then the record-specific fields.
    if (r.type == "body")            r.fields = pick(r, {0, 3, 4, 5});                 // attrib lump wire transform
    else if (r.type == "lump")       r.fields = pick(r, {0, 3, 4});                    // attrib next shell
    else if (r.type == "shell")      r.fields = pick(r, {0, 3, 4, 5});                 // attrib next subshell face
    else if (r.type == "face")       r.fields = pick(r, {0, 3, 4, 5, 7, 8, 9});        // attrib next loop owner surface sense sides
    else if (r.type == "loop")       r.fields = pick(r, {0, 3, 4});                    // attrib next coedge
    else if (r.type == "coedge")     r.fields = pick(r, {0, 3, 4, 5, 6, 7});           // attrib next prev partner edge sense
    else if (r.type == "edge") {
      // Real ASM: start-vtx, t0, end-vtx, t1, coedge, curve — curve is at [8] ($-1 for null-curve seams).
      if (edgeHasParamRange(r.fields)) {
        std::vector<std::string> nf = pick(r, {0, 3, 5, 8});
        nf.push_back(r.fields[4]);
        nf.push_back(r.fields[6]);
        r.fields = std::move(nf);
      } else if (r.fields.size() <= 5) {
        r.fields = pick(r, {0, 1, 2, 3});  // hand-authored fixture: attrib start end curve
      } else {
        r.fields = pick(r, {0, 3, 5, 8});
      }
    }
    else if (r.type == "vertex") {
      // Real Civil 3D SAT: point at [4]. Plant ASM convert inserts a flag int at [4], point at [5].
      size_t pt = 4;
      if (r.fields.size() > 4 && !r.fields[4].empty() && r.fields[4][0] != '$')
        pt = 5;
      r.fields = pick(r, {0, 3, pt}); // attrib edge point
    }
    else if (r.type == "point")      r.fields = pick(r, {0, 3, 4, 5});                 // attrib x y z
    else if (r.type == "ellipse-curve")
      r.fields = pick(r, {0, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12});                        // attrib centre[3] normal[3] major[3] ratio
    else if (r.type == "straight-curve")
      r.fields = pick(r, {0, 3, 4, 5, 6, 7, 8});                                       // attrib root[3] dir[3] (unread; type name is enough)
    else if (r.type == "plane-surface")
      r.fields = pick(r, {0, 3, 4, 5, 6, 7, 8, 9, 10, 11});                            // attrib origin[3] normal[3] refdir[3]
    else if (r.type == "cone-surface")
      r.fields = pick(r, {0, 3, 4, 5, 6, 7, 8, 9, 10, 11, 15, 16, 17, 12});            // attrib origin[3] axis[3] refdir[3] sin cos radius ratio
    else if (r.type == "torus-surface")
      r.fields = pick(r, {0, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13});                    // attrib centre[3] axis[3] refdir[3] major minor
    else if (r.type == "sphere-surface")
      r.fields = pick(r, {0, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12});                       // attrib centre[3] radius axis[3] refdir[3]
    // else: attribute records, transform, or an unknown type — untouched.
  }
  return true;
}

}  // namespace acissat

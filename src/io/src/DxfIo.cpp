#include "DxfIo.hpp"
#include "AcadMtextCodes.hpp"

#include "LibreDwgCad.hpp"

#include "CadCommands.hpp"
#include "CadCoordinateFrame.hpp"
#include "PolylineTiltedArc.hpp"
#include "CadDimStroke.hpp"  // one source for dimension geometry, shared with the viewport and the plot
#include "CadLinetype.hpp"
#include "DxfColors.hpp"
#include "DxfDimensionXdata.hpp"
#include "DxfEntityEmit.hpp"
#include "GoSurvey/Document/MtextRichFormat.hpp"
#include "TextStyle.hpp"
#include "GoSurvey/Document/cadtable.hpp"
#include <GoSurvey/Math/ucs.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kDegToRad = kPi / 180.0;

/// Degrees as a DXF ARC states them → the `float` radians a `CadArc` holds.
///
/// The ONE definition of that conversion. The reader uses it to build an arc; the writer uses it to
/// know what the reader will build (issue #111). Two copies of this would be two answers to "what
/// arc does this file describe", which is the whole defect.
void DxfArcAnglesFromDegrees(double a0deg, double a1deg, float* startRad, float* sweepRad) {
  double sweep = a1deg - a0deg;
  // DXF has no way to state a zero-length arc: a full circle written as an ARC has group 51 equal to
  // group 50, so an end that does not differ from the start means one full turn, by convention.
  if (std::fabs(sweep) < 1e-9)
    sweep = 360.0;
  while (sweep < 0)
    sweep += 360.0;
  while (sweep > 360.0)
    sweep -= 360.0;
  if (sweep < 1e-9)
    sweep = 360.0;
  *startRad = static_cast<float>(a0deg * kDegToRad);
  *sweepRad = static_cast<float>(sweep * kDegToRad);
}

/// The arc a DXF file can actually state, for an arc GoSurvey holds in memory.
///
/// `CadArc` holds a start and a sweep as `float` RADIANS. A DXF ARC states a start and an END in
/// DEGREES, rounded to six decimals like every other number this writer emits. Both conversions lose
/// information, so the arc that comes back from a round trip is not always the arc that went out —
/// and every part of the writer has to agree about WHICH of the two it is describing, or the header
/// and the entity records describe different drawings and the file never settles (issue #111; the
/// same failure shape TASK-083 fixed for polylines, one entity type over).
///
/// This is the one answer. `startDeg`/`endDeg` are the exact text of groups 50 and 51;
/// `startRad`/`sweepRad` are what the reader reconstructs from that text, and so are what the header
/// extents must be swept from.
struct DxfArcAsWritten {
  std::string startDeg;
  std::string endDeg;
  float startRad = 0.f;
  float sweepRad = 0.f;
};

/// The WORLD point a curve's group 10/20/30 names, given its group 210 (REQ-312).
///
/// Group 210 does not merely annotate a world point with a direction: it makes the entity's own
/// coordinates OBJECT-coordinate values, in the Arbitrary Axis Algorithm frame the normal defines.
/// Reading 10/20/30 as world coordinates when 210 is not +Z - which is what this importer did until
/// now, by never reading 210 at all - lands a tilted ARC or CIRCLE flat and misplaced, with no
/// message (REQ-201).
///
/// `ucs::FromNormal` IS that algorithm (REQ-311), and for a +Z normal it returns the world axes
/// exactly, so a flat entity's OCS point is its world point unchanged.
///
/// False for a degenerate 210, which is a malformed file. The caller reports it rather than
/// adopting a garbage frame.
[[nodiscard]] bool DxfOcsToWorld(double x, double y, double z, double nx, double ny, double nz,
                                 ray3d::Vec3* out) {
  ucs::Ucs frame;
  if (!ucs::FromNormal({0.0, 0.0, 0.0}, {nx, ny, nz}, &frame))
    return false;
  if (out)
    *out = ucs::UcsToWorld(frame, {x, y, z});
  return true;
}

/// The OCS group 10/20/30 a curve's WORLD centre is written as, given its group 210 (REQ-312) — the
/// inverse of `DxfOcsToWorld`, through the same `ucs::FromNormal` frame. False for a degenerate 210.
///
/// Used on export to reconstruct the centre a READER will hold: our OCS point, rounded to the six
/// decimals `std::to_string` writes, projected back. Sweeping `$EXTMIN/$EXTMAX` from that rather
/// than from the in-memory centre is what lets a tilted arc's DXF byte-settle at state-plane
/// magnitude (issue #188) — the same writer/reader agreement the flat and angle paths already keep.
[[nodiscard]] bool DxfWorldToOcs(double wx, double wy, double wz, double nx, double ny, double nz,
                                 ray3d::Vec3* out) {
  ucs::Ucs frame;
  if (!ucs::FromNormal({0.0, 0.0, 0.0}, {nx, ny, nz}, &frame))
    return false;
  if (out)
    *out = ucs::WorldToUcs(frame, {wx, wy, wz});
  return true;
}

/// Converts DXF INSERT's OCS normal/rotation into the block Euler convention used by CadBlockXform.
[[nodiscard]] bool DxfInsertRotationFromOcs(double nx, double ny, double nz, double rotationRad,
                                             CadBlockXform* out) {
  if (out == nullptr || !std::isfinite(rotationRad))
    return false;
  ucs::Ucs frame;
  if (!ucs::FromNormal({0.0, 0.0, 0.0}, {nx, ny, nz}, &frame))
    return false;
  const double c = std::cos(rotationRad), s = std::sin(rotationRad);
  const ray3d::Vec3 xAxis = ray3d::Add(ray3d::Scale(frame.xAxis, c), ray3d::Scale(frame.yAxis, s));
  const ray3d::Vec3 yAxis = ray3d::Cross(frame.zAxis, xAxis);
  const double m[3][3] = {{xAxis.x, yAxis.x, frame.zAxis.x},
                          {xAxis.y, yAxis.y, frame.zAxis.y},
                          {xAxis.z, yAxis.z, frame.zAxis.z}};
  // CadBlockXformDirection applies Z, then Y, then X to a vector, so its matrix is Rx * Ry * Rz.
  // The general CAD-block matrix helper decomposes Rz * Ry * Rx and is not the inverse here.
  const double cy = std::hypot(m[0][0], m[0][1]);
  if (cy > 1e-6) {
    out->rotX = static_cast<float>(std::atan2(-m[1][2], m[2][2]));
    out->rotY = static_cast<float>(std::atan2(m[0][2], cy));
    out->rotZ = std::atan2(-m[0][1], m[0][0]);
  } else {
    out->rotX = 0.f;
    out->rotY = static_cast<float>(std::copysign(kPi / 2.0, m[0][2]));
    out->rotZ = std::atan2(m[1][0], m[1][1]);
  }
  return true;
}

/// Converts a CadBlockXform orientation and WCS insertion point to DXF INSERT OCS fields.
[[nodiscard]] bool DxfInsertToOcs(const CadBlockXform& xf, double wx, double wy, double wz,
                                  ray3d::Vec3* insertOcs, double* nx, double* ny, double* nz,
                                  double* rotationRad) {
  if (insertOcs == nullptr || nx == nullptr || ny == nullptr || nz == nullptr || rotationRad == nullptr)
    return false;
  CadBlockXform rotation = xf;
  rotation.sx = rotation.sy = rotation.sz = 1.f;
  float xx = 0.f, xy = 0.f, xz = 0.f, zx = 0.f, zy = 0.f, zz = 0.f;
  CadBlockXformDirection(rotation, 1.f, 0.f, 0.f, &xx, &xy, &xz);
  CadBlockXformDirection(rotation, 0.f, 0.f, 1.f, &zx, &zy, &zz);
  const ray3d::Vec3 normal = ray3d::Normalize({static_cast<double>(zx), static_cast<double>(zy),
                                               static_cast<double>(zz)});
  if (ray3d::Length(normal) < 0.5 || !DxfWorldToOcs(wx, wy, wz, normal.x, normal.y, normal.z, insertOcs))
    return false;
  ucs::Ucs frame;
  if (!ucs::FromNormal({0.0, 0.0, 0.0}, normal, &frame))
    return false;
  const ray3d::Vec3 xAxis{static_cast<double>(xx), static_cast<double>(xy), static_cast<double>(xz)};
  *rotationRad = std::atan2(ray3d::Dot(xAxis, frame.yAxis), ray3d::Dot(xAxis, frame.xAxis));
  *nx = normal.x;
  *ny = normal.y;
  *nz = normal.z;
  return true;
}

/// True when a parsed group 210 is the default world +Z, i.e. the entity is flat.
[[nodiscard]] bool DxfExtrusionIsFlat(double nx, double ny, double nz) {
  return nx == 0.0 && ny == 0.0 && nz == 1.0;
}

DxfArcAsWritten DxfArcToWrite(const CadArc& arc) {
  auto normDeg = [](double rad) {
    double d = rad * (180.0 / kPi);
    d = std::fmod(d, 360.0);
    if (d < 0.0)
      d += 360.0;
    return d;
  };

  // DIRECTION IS THE TRAP HERE. A DXF ARC always runs COUNTER-CLOCKWISE from group 50 to group 51,
  // while `CadArc::sweepRad` is SIGNED. Writing 50 = startRad and 51 = startRad + sweepRad for a
  // clockwise arc describes the COMPLEMENT of the intended arc — a file that opens fine and shows
  // the wrong geometry. A negative sweep therefore swaps the ends rather than negating anything.
  const double sweep = static_cast<double>(arc.sweepRad);
  const double ccwStart = (sweep >= 0.0) ? static_cast<double>(arc.startRad)
                                         : static_cast<double>(arc.startRad) + sweep;

  DxfArcAsWritten w;

  // (1) `ccwStart` is a DOUBLE sum of two floats whenever the sweep is negative — a value no
  //     `CadArc` can hold. Emitting it means the reader stores a neighbouring float and the very
  //     next export states a different angle. Narrow it first, so the file states an angle that
  //     survives the trip.
  const float startHeld = static_cast<float>(normDeg(ccwStart) * kDegToRad);
  w.startDeg = std::to_string(normDeg(static_cast<double>(startHeld)));

  // (2) The reader derives the sweep as `group 51 - group 50`, a difference of two INDEPENDENTLY
  //     rounded angles, so it lands up to 1e-6 deg from the sweep we hold — and above ~8.4 deg that
  //     is wider than the `float` spacing, so it lands on a different float. State the end as the
  //     WRITTEN start plus the sweep, and that subtraction gives our sweep back exactly.
  double endDeg = std::stod(w.startDeg) + std::fabs(sweep) * (180.0 / kPi);
  endDeg = std::fmod(endDeg, 360.0);
  if (endDeg < 0.0)
    endDeg += 360.0;
  w.endDeg = std::to_string(endDeg);

  DxfArcAnglesFromDegrees(std::stod(w.startDeg), std::stod(w.endDeg), &w.startRad, &w.sweepRad);
  return w;
}

/// The ellipse a DXF file can actually state, for an ellipse GoSurvey holds in memory.
///
/// `CadEllipse` holds `majVx`, `majVy`, and `ratio` as `float`. A DXF ELLIPSE states the
/// major-axis vector (groups 11/21) and the ratio (group 40) at six decimals. Both lose
/// information, so the ellipse that comes back from a round trip is not always the one that went
/// out. Sweeping the header extents from the in-memory ellipse while the entity record describes
/// the post-round-trip one describes two drawings in one file (issue #113, same shape #111 fixed
/// for arcs and TASK-083 fixed for polylines). This is the one answer: the quantized values the
/// file actually states and the reader reconstructs.
inline float DxfQuantizeFloat(float v) {
  return static_cast<float>(std::stod(std::to_string(static_cast<double>(v))));
}

struct DxfEllipseAsWritten {
  float majVx = 0.f;
  float majVy = 0.f;
  float ratio = 0.f;
};

DxfEllipseAsWritten DxfEllipseToWrite(const CadEllipse& el) {
  DxfEllipseAsWritten w{};
  w.majVx = DxfQuantizeFloat(el.majVx);
  w.majVy = DxfQuantizeFloat(el.majVy);
  w.ratio = DxfQuantizeFloat(el.ratio);
  return w;
}

std::string Trim(const std::string& s) {
  size_t a = 0;
  while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a])))
    ++a;
  size_t b = s.size();
  while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1])))
    --b;
  return s.substr(a, b - a);
}

bool EqCiNorm(const std::string& aRaw, const char* expectAscii) {
  const std::string a = Trim(aRaw);
  const std::string e(expectAscii);
  if (a.size() != e.size())
    return false;
  for (size_t i = 0; i < a.size(); ++i) {
    const unsigned char ca = static_cast<unsigned char>(a[i]);
    const unsigned char cb = static_cast<unsigned char>(e[i]);
    if (std::tolower(ca) != std::tolower(cb))
      return false;
  }
  return true;
}

bool EqCiStr(const std::string& a, const std::string& b) {
  if (a.size() != b.size())
    return false;
  for (size_t i = 0; i < a.size(); ++i) {
    if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
      return false;
  }
  return true;
}

struct DxfPair {
  int code = 0;
  std::string value;
};

bool FindSectionBounds(const std::vector<DxfPair>& t, const char* sectionNameCi, size_t* contentBegin,
                       size_t* contentEnd);

std::string NormalizeDxfHandle(std::string handle) {
  handle = Trim(std::move(handle));
  std::transform(handle.begin(), handle.end(), handle.begin(),
                 [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
  return handle;
}

std::unordered_map<std::string, std::string> BuildPlotStyleNamesByHandle(const std::vector<DxfPair>& pairs) {
  std::unordered_map<std::string, std::string> result;
  size_t begin = 0, end = 0;
  if (!FindSectionBounds(pairs, "OBJECTS", &begin, &end))
    return result;
  std::string dictHandle;
  for (size_t i = begin; i < end; ++i) {
    if (pairs[i].code == 3 && EqCiStr(pairs[i].value, "ACAD_PLOTSTYLENAME")) {
      for (size_t j = i + 1; j < end && pairs[j].code != 0; ++j)
        if (pairs[j].code == 350) { dictHandle = Trim(pairs[j].value); break; }
      break;
    }
  }
  if (dictHandle.empty())
    return result;
  for (size_t i = begin; i < end; ++i) {
    if (pairs[i].code != 0 || !EqCiStr(pairs[i].value, "ACDBDICTIONARYWDFLT"))
      continue;
    size_t j = i + 1;
    while (j < end && pairs[j].code != 0) ++j;
    std::string handle;
    for (size_t k = i + 1; k < j; ++k)
      if (pairs[k].code == 5) { handle = Trim(pairs[k].value); break; }
    if (!EqCiStr(handle, dictHandle)) { i = j - 1; continue; }
    std::string name;
    for (size_t k = i + 1; k < j; ++k) {
      if (pairs[k].code == 3) name = Trim(pairs[k].value);
      else if (pairs[k].code == 350 && !name.empty()) {
        result[NormalizeDxfHandle(pairs[k].value)] = name;
        name.clear();
      }
    }
    break;
  }
  return result;
}

void ApplyDxfLayerPlotStyles(const std::vector<DxfPair>& pairs,
                            const std::unordered_map<std::string, std::string>& namesByHandle,
                            AppCommandState& st) {
  size_t begin = 0, end = 0;
  if (!FindSectionBounds(pairs, "TABLES", &begin, &end)) return;
  for (size_t i = begin; i < end; ++i) {
    if (pairs[i].code != 0 || !EqCiStr(pairs[i].value, "LAYER")) continue;
    size_t j = i + 1;
    while (j < end && pairs[j].code != 0) ++j;
    std::string name, styleHandle;
    for (size_t k = i + 1; k < j; ++k) {
      if (pairs[k].code == 2) name = Trim(pairs[k].value);
      else if (pairs[k].code == 390) styleHandle = Trim(pairs[k].value);
    }
    const auto style = namesByHandle.find(NormalizeDxfHandle(std::move(styleHandle)));
    if (!name.empty() && style != namesByHandle.end()) {
      auto row = std::find_if(st.drawing.drawingLayerTable.begin(), st.drawing.drawingLayerTable.end(),
                              [&](const CadLayerRow& r) { return EqCiStr(r.name, name); });
      if (row == st.drawing.drawingLayerTable.end()) {
        CadLayerRow added{};
        added.name = name;
        added.plotStyleName = style->second;
        st.drawing.drawingLayerTable.push_back(std::move(added));
      } else {
        row->plotStyleName = style->second;
      }
    }
    i = j - 1;
  }
}

bool LoadDxfPairs(const std::filesystem::path& path, std::vector<DxfPair>* out, std::string* err) {
  out->clear();
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    *err = "Could not open DXF file.";
    return false;
  }
  std::string blob((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (blob.size() >= 22 && blob.compare(0, 22, "AutoCAD Binary DXF") == 0) {
    *err = "Binary DXF is not supported — in AutoCAD use Save As → ASCII DXF.";
    return false;
  }
  if (blob.size() >= 3 && static_cast<unsigned char>(blob[0]) == 0xEF && static_cast<unsigned char>(blob[1]) == 0xBB &&
      static_cast<unsigned char>(blob[2]) == 0xBF)
    blob.erase(0, 3);
  std::istringstream lines(blob);
  std::string lc;
  std::string lv;
  while (std::getline(lines, lc)) {
    if (!std::getline(lines, lv)) {
      *err = "DXF truncated (missing value line).";
      return false;
    }
    // Strip CR when CRLF
    if (!lc.empty() && lc.back() == '\r')
      lc.pop_back();
    if (!lv.empty() && lv.back() == '\r')
      lv.pop_back();
    DxfPair p{};
    try {
      p.code = std::stoi(Trim(lc));
    } catch (...) {
      *err = "DXF parse error at group code line.";
      return false;
    }
    p.value = Trim(lv);
    out->push_back(std::move(p));
  }
  return true;
}

bool ParseDouble(const std::string& s, double* o) {
  try {
    size_t idx = 0;
    *o = std::stod(s, &idx);
    return idx > 0;
  } catch (...) {
    return false;
  }
}

bool ParseIntFlexible(const std::string& s, int* o) {
  try {
    *o = std::stoi(s);
    return true;
  } catch (...) {
    return false;
  }
}

int NormalizeAci(int raw) {
  int v = raw;
  if (v < 0)
    v = -v;
  v = v % 256;
  if (v == 0 || v == 256)
    return 256; // ByLayer sentinel
  return std::clamp(v, 1, 255);
}

static int HexNibble(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return 10 + (c - 'a');
  if (c >= 'A' && c <= 'F')
    return 10 + (c - 'A');
  return -1;
}

bool Hex7ToRgbPacked(const std::string& h, uint32_t* rgb) {
  if (h.size() != 7 || h[0] != '#')
    return false;
  const int h10 = HexNibble(h[1]);
  const int h11 = HexNibble(h[2]);
  const int h20 = HexNibble(h[3]);
  const int h21 = HexNibble(h[4]);
  const int h30 = HexNibble(h[5]);
  const int h31 = HexNibble(h[6]);
  if (h10 < 0 || h11 < 0 || h20 < 0 || h21 < 0 || h30 < 0 || h31 < 0)
    return false;
  const int rh = (h10 << 4) | h11;
  const int gh = (h20 << 4) | h21;
  const int bh = (h30 << 4) | h31;
  *rgb = (static_cast<uint32_t>(rh) << 16) | (static_cast<uint32_t>(gh) << 8) | static_cast<uint32_t>(bh);
  return true;
}

bool NamedColorToRgbPacked(const std::string& c, uint32_t* rgb) {
  static const struct {
    const char* name;
    uint32_t rgb;
  } k[] = {{"Red", 0xFF0000},       {"Yellow", 0xFFFF00}, {"Green", 0x00FF00}, {"Cyan", 0x00FFFF},
           {"Blue", 0x0000FF},      {"Magenta", 0xFF00FF}, {"White", 0xFFFFFF}, {"Gray", 0x808080},
           {"Black", 0x000000},     {"Orange", 0xFF8000}};
  for (const auto& e : k) {
    if (c == e.name) {
      *rgb = e.rgb;
      return true;
    }
  }
  return false;
}

uint32_t ResolveLayerRgbPacked(const std::unordered_map<std::string, uint32_t>& layerRgb,
                               const std::string& layer) {
  auto it = layerRgb.find(layer);
  if (it != layerRgb.end())
    return it->second & 0xFFFFFFu;
  return DxfRgbPackedFromAci(7);
}

std::string HexFromRgbPacked(uint32_t rgb) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "#%06X", static_cast<unsigned>(rgb & 0xFFFFFFu));
  return std::string(buf);
}

std::string EntityColorStorage(int color62, bool has420, int rgb420, const std::string& layer,
                               const std::unordered_map<std::string, uint32_t>& layerRgb) {
  uint32_t rgb = 0;
  if (has420) {
    rgb = static_cast<uint32_t>(rgb420) & 0xFFFFFFu;
    return HexFromRgbPacked(rgb);
  }
  const int aci = NormalizeAci(color62);
  if (aci == 256)
    return HexFromRgbPacked(ResolveLayerRgbPacked(layerRgb, layer));
  rgb = DxfRgbPackedFromAci(aci);
  return HexFromRgbPacked(rgb);
}

/// Finds DXF section body `[contentBegin, contentEnd)` — indices of pairs inside section before ENDSEC.
bool FindSectionBounds(const std::vector<DxfPair>& t, const char* sectionNameCi, size_t* contentBegin,
                       size_t* contentEnd) {
  for (size_t i = 0; i < t.size(); ++i) {
    if (t[i].code != 0 || !EqCiNorm(t[i].value, "SECTION"))
      continue;
    for (size_t k = i + 1; k < t.size() && k < i + 160; ++k) {
      if (t[k].code == 0 && EqCiNorm(t[k].value, "SECTION"))
        break;
      if (t[k].code == 2 && EqCiNorm(t[k].value, sectionNameCi)) {
        const size_t start = k + 1;
        for (size_t j = start; j < t.size(); ++j) {
          if (t[j].code == 0 && EqCiNorm(t[j].value, "ENDSEC")) {
            *contentBegin = start;
            *contentEnd = j;
            return true;
          }
        }
        return false;
      }
    }
  }
  return false;
}

bool FindMatchingEndBlk(const std::vector<DxfPair>& t, size_t blockIdx, size_t limitExclusive, size_t* endBlkIdx) {
  size_t j = blockIdx + 1;
  int depth = 1;
  while (j < limitExclusive) {
    if (t[j].code == 0 && EqCiNorm(t[j].value, "BLOCK"))
      depth++;
    else if (t[j].code == 0 && EqCiNorm(t[j].value, "ENDBLK")) {
      depth--;
      if (depth == 0) {
        *endBlkIdx = j;
        return true;
      }
    }
    ++j;
  }
  return false;
}

bool IsModelSpaceBlockName(const std::string& raw) {
  // AutoCAD R2000+ uses *Model_Space; older/other writers use *MODEL_SPACE or *MODEL_SPACE*.
  std::string s = Trim(raw);
  for (char& ch : s)
    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  while (!s.empty() && s.back() == '*')
    s.pop_back();
  return s == "*model_space";
}

/// Geometry sometimes lives only inside block *MODEL_SPACE (no ENTITIES section). Range is [begin,end) exclusive of ENDBLK.
bool FindModelSpaceEntityRange(const std::vector<DxfPair>& t, size_t* beginOut, size_t* endOut) {
  size_t bs0 = 0;
  size_t bs1 = 0;
  if (!FindSectionBounds(t, "BLOCKS", &bs0, &bs1))
    return false;

  size_t i = bs0;
  while (i < bs1) {
    if (!(t[i].code == 0 && EqCiNorm(t[i].value, "BLOCK"))) {
      ++i;
      continue;
    }
    size_t be = 0;
    if (!FindMatchingEndBlk(t, i, bs1, &be)) {
      ++i;
      continue;
    }
    bool isMs = false;
    for (size_t k = i; k < be; ++k) {
      if (t[k].code == 2 && IsModelSpaceBlockName(t[k].value)) {
        isMs = true;
        break;
      }
    }
    if (isMs) {
      *beginOut = i + 1;
      *endOut = be;
      return true;
    }
    i = be + 1;
  }
  return false;
}

bool EntityRangeIsPaperSpace(const std::vector<DxfPair>& t, size_t lo, size_t hi) {
  for (size_t k = lo; k < hi; ++k) {
    if (t[k].code != 67)
      continue;
    int v = 0;
    if (ParseIntFlexible(t[k].value, &v) && v != 0)
      return true;
  }
  return false;
}

bool IsPaperSpaceBlockName(const std::string& raw) {
  std::string s = Trim(raw);
  for (char& ch : s)
    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  return s.find("*paper_space") != std::string::npos;
}

struct Affine2D {
  double m00 = 1, m01 = 0, m02 = 0;
  double m10 = 0, m11 = 1, m12 = 0;

  bool isIdentity() const {
    return std::fabs(m00 - 1.0) < 1e-12 && std::fabs(m01) < 1e-12 && std::fabs(m02) < 1e-12 &&
           std::fabs(m10) < 1e-12 && std::fabs(m11 - 1.0) < 1e-12 && std::fabs(m12) < 1e-12;
  }

  void apply(double x, double y, double* ox, double* oy) const {
    *ox = m00 * x + m01 * y + m02;
    *oy = m10 * x + m11 * y + m12;
  }

  Affine2D compose(const Affine2D& b) const {
    Affine2D r;
    r.m00 = m00 * b.m00 + m01 * b.m10;
    r.m01 = m00 * b.m01 + m01 * b.m11;
    r.m02 = m00 * b.m02 + m01 * b.m12 + m02;
    r.m10 = m10 * b.m00 + m11 * b.m10;
    r.m11 = m10 * b.m01 + m11 * b.m11;
    r.m12 = m10 * b.m02 + m11 * b.m12 + m12;
    return r;
  }

  static Affine2D FromInsert(double ix, double iy, double sx, double sy, double rotDeg) {
    const double rad = rotDeg * kDegToRad;
    const double c = std::cos(rad);
    const double s = std::sin(rad);
    Affine2D r;
    r.m00 = c * sx;
    r.m01 = -s * sy;
    r.m02 = ix;
    r.m10 = s * sx;
    r.m11 = c * sy;
    r.m12 = iy;
    return r;
  }
};

/// A DXF text style (STYLE table record): the font it maps to and whether it is oblique (italic).
struct DxfTextStyle {
  std::string font;     // group 3 primary font file, e.g. "romans.shx" or "arial.ttf"
  bool italic = false;  // group 50 oblique angle != 0
};

inline void UpdateCoordMag(double* mag, double x, double y) {
  const double m = std::fabs(x) + std::fabs(y);
  if (m > *mag)
    *mag = m;
}

// Convert AutoCAD TEXT/MTEXT "%%" control codes to plain text: %%d→°, %%p→±, %%c→Ø,
// %%%→%, and underline/overline/strike toggles (%%u %%o %%k) are dropped. %%nnn → ASCII char.
std::string DxfPercentCodesToPlain(const std::string& in) {
  std::string out;
  out.reserve(in.size());
  for (size_t i = 0; i < in.size();) {
    if (in[i] == '%' && i + 2 < in.size() && in[i + 1] == '%') {
      const char code = static_cast<char>(std::tolower(static_cast<unsigned char>(in[i + 2])));
      switch (code) {
        case 'd': out += "\xC2\xB0"; i += 3; continue;  // degree °
        case 'p': out += "\xC2\xB1"; i += 3; continue;  // plus/minus ±
        case 'c': out += "\xC3\x98"; i += 3; continue;  // diameter Ø
        case '%': out += "%";        i += 3; continue;
        case 'u': case 'o': case 'k': i += 3; continue; // underline/overline/strike toggles
        default: break;
      }
      // %%nnn numeric ASCII code (up to 3 digits)
      if (std::isdigit(static_cast<unsigned char>(in[i + 2]))) {
        int val = 0, n = 0;
        size_t k = i + 2;
        while (k < in.size() && n < 3 && std::isdigit(static_cast<unsigned char>(in[k]))) {
          val = val * 10 + (in[k] - '0');
          ++k;
          ++n;
        }
        if (val > 0 && val < 256)
          out.push_back(static_cast<char>(val));
        i = k;
        continue;
      }
    }
    out.push_back(in[i]);
    ++i;
  }
  return out;
}

void CollectBlockDefinitions(const std::vector<DxfPair>& t,
                             std::unordered_map<std::string, std::pair<size_t, size_t>>* defsOut) {
  defsOut->clear();
  size_t bs0 = 0;
  size_t bs1 = 0;
  if (!FindSectionBounds(t, "BLOCKS", &bs0, &bs1))
    return;
  size_t i = bs0;
  while (i < bs1) {
    if (!(t[i].code == 0 && EqCiNorm(t[i].value, "BLOCK"))) {
      ++i;
      continue;
    }
    size_t be = 0;
    if (!FindMatchingEndBlk(t, i, bs1, &be)) {
      ++i;
      continue;
    }
    std::string blkName;
    for (size_t k = i + 1; k < be && k < i + 120; ++k) {
      if (t[k].code == 2) {
        blkName = Trim(t[k].value);
        break;
      }
    }
    if (!blkName.empty())
      (*defsOut)[blkName] = {i + 1, be};
    i = be + 1;
  }
}

struct NativeDxfDimensions {
  const AppCommandState& source;
  std::unordered_map<uint64_t, size_t> indexByHandle;
};

void ParseEntityRegion(const std::vector<DxfPair>& t, size_t entBegin, size_t entEnd, AppCommandState& st,
                       const std::unordered_map<std::string, uint32_t>& layerRgb,
                       const std::unordered_map<std::string, std::string>& plotStyleNamesByHandle,
                       const std::unordered_map<std::string, std::pair<size_t, size_t>>* blockDefs, const Affine2D& xf,
                       int insertDepth, double* coordMagMax, int* skippedPaper, int* skippedViewport,
                       int* skippedUnknown, std::unordered_map<std::string, int>* skipCounts,
                       std::vector<SurveyPoint>* embeddedPointsLocal,
                       const std::unordered_map<std::string, DxfTextStyle>* textStyles,
                       int* degenerateExtrusionsOut, bool preserveInsertRefs = false,
                       const NativeDxfDimensions* nativeDimensions = nullptr,
                       bool restoreExportedDimensions = false) {
  // Counted here, reported once by the caller, in the shape the other four counters already use.
  const auto refuseDegenerateExtrusion = [&]() {
    if (degenerateExtrusionsOut)
      ++*degenerateExtrusionsOut;
  };

  constexpr int kMaxInsertDepth = 64;

  // Resolve a TEXT/MTEXT style name (DXF group 7; empty → "Standard") to its registered style name (for the
  // annotation's live style reference, REQ-044) + font + italic flag. The returned name matches a drawing
  // TextStyle registered by RegisterDxfTextStylesIntoDrawing, so a style edit ripples to this annotation.
  auto resolveStyle = [&](const std::string& styleName, std::string* outStyleName, std::string* outFont,
                          bool* outItalic) {
    *outStyleName = styleName.empty() ? std::string("Standard") : styleName;
    *outFont = std::string();
    *outItalic = false;
    if (!textStyles)
      return;
    auto it = textStyles->find(*outStyleName);
    if (it == textStyles->end()) {
      // case-insensitive fallback
      for (const auto& kv : *textStyles)
        if (EqCiStr(kv.first, *outStyleName)) { it = textStyles->find(kv.first); break; }
    }
    if (it != textStyles->end()) {
      *outStyleName = it->first;  // canonical registered name (matches the drawing's TextStyle)
      *outFont = it->second.font;
      *outItalic = it->second.italic;
    }
  };

  auto collectEntityRange = [&](size_t startIdx, size_t* endIdxOut) {
    size_t jj = startIdx + 1;
    while (jj < entEnd && !(t[jj].code == 0))
      ++jj;
    *endIdxOut = jj;
  };

  // \p z0 / \p z1 are DXF group 30 / 31 elevations (REQ-057). They default to 0 so the many
  // callers that build inherently flat geometry (expanded POINT cross-lines, tessellated curves,
  // dimension leaders) stay unchanged. Z is carried through **unrebased**: the document origin is
  // X/Y-only (ADR-025 D2), and \c xf is a 2D transform, so a block INSERT's Z scale/translation is
  // not applied — a known limitation, recorded rather than silently approximated.
  auto appendSegXF = [&](double x0, double y0, double x1, double y1, const EntityAttributes& at,
                         double z0 = 0.0, double z1 = 0.0) {
    double ox0 = 0, oy0 = 0, ox1 = 0, oy1 = 0;
    xf.apply(x0, y0, &ox0, &oy0);
    xf.apply(x1, y1, &ox1, &oy1);
    UpdateCoordMag(coordMagMax, ox0, oy0);
    UpdateCoordMag(coordMagMax, ox1, oy1);
    st.drawing.pushLine(CadLineRecord{ox0 - st.drawing.worldDocumentOriginX, oy0 - st.drawing.worldDocumentOriginY, z0,
                              ox1 - st.drawing.worldDocumentOriginX, oy1 - st.drawing.worldDocumentOriginY, z1});
    st.drawing.userLineAttrs.push_back(at);
  };

  // A DXF POLYLINE/LWPOLYLINE vertex on its way into the polyline store: model-space X/Y (still to
  // be transformed and rebased) and the absolute Z the entity gave it.
  struct ImportPolyVert {
    double x = 0, y = 0, z = 0;
    double bulge = 0;  // REQ-316 / ADR-047: DXF group 42 on the vertex; 0 = straight
  };

  // Store a vertex run AS a polyline (REQ-053's four parallel arrays) rather than as loose segments.
  // Until this existed the importer had no polyline sink at all — every POLYLINE and LWPOLYLINE was
  // decomposed into `userLinesFlat`, so a DXF round trip shattered every polyline into unrelated
  // lines (issue #64), and so did an ordinary import of any file Civil 3D wrote. Same transform and
  // same `local = world - worldDocumentOrigin` rebase as appendSegXF; Z is carried unrebased, the
  // document origin being X/Y-only (ADR-025 D2).
  /// \p planeNormal is the plane a curved segment of this polyline turns in (REQ-325 / ADR-053), in
  /// WORLD axes — group 210 for an LWPOLYLINE that is not level (GitHub #521). World +Z, the
  /// default, is every flat polyline and stores nothing new.
  auto appendPolylineXF = [&](const std::vector<ImportPolyVert>& pts, bool closed,
                              const EntityAttributes& at,
                              const ray3d::Vec3& planeNormal = ray3d::Vec3{0.0, 0.0, 1.0}) {
    if (pts.size() < 2)
      return;
    const int baseVert = st.drawing.userPolylineOffsets.empty() ? 0 : st.drawing.userPolylineOffsets.back();
    if (st.drawing.userPolylineOffsets.empty())
      st.drawing.userPolylineOffsets.push_back(baseVert);
    bool anyBulge = false;
    for (const ImportPolyVert& p : pts)
      if (std::fabs(p.bulge) > 1e-12) { anyBulge = true; break; }
    // REQ-316 / ADR-047: keep the polyline store's bulge array in step. Bulge is preserved verbatim
    // (the import transform here is rigid + uniform, which maps circular arcs to circular arcs).
    if (anyBulge && st.drawing.userPolylineVertsBulge.size() < st.drawing.vertexCount())
      st.drawing.userPolylineVertsBulge.resize(st.drawing.vertexCount(), 0.0f);
    for (const ImportPolyVert& p : pts) {
      double ox = 0, oy = 0;
      xf.apply(p.x, p.y, &ox, &oy);
      UpdateCoordMag(coordMagMax, ox, oy);
      st.drawing.pushVertex(CadPolyVertex{ox - st.drawing.worldDocumentOriginX, oy - st.drawing.worldDocumentOriginY, p.z});
      if (anyBulge || !st.drawing.userPolylineVertsBulge.empty())
        st.drawing.userPolylineVertsBulge.push_back(static_cast<float>(p.bulge));
    }
    // The plane of the curved segments, per vertex. The array is per VERTEX and must stay that way
    // (`docinvariants`): once anything in the drawing is tilted it is kept full length, with +Z for
    // every flat vertex. A drawing with nothing tilted keeps it empty, exactly as before.
    const bool tiltedPlane = !IsFlatNormal(static_cast<float>(planeNormal.x),
                                           static_cast<float>(planeNormal.y),
                                           static_cast<float>(planeNormal.z));
    if (tiltedPlane || !st.drawing.userPolylineVertsNormal.empty())
      SyncPolylineNormal(st.drawing.userPolylineVertsNormal, st.drawing.userPolylineVerts.size());
    if (tiltedPlane) {
      double ax = 0.0, ay = 0.0, bx = 0.0, by = 0.0;
      xf.apply(0.0, 0.0, &ax, &ay);
      xf.apply(planeNormal.x, planeNormal.y, &bx, &by);
      ray3d::Vec3 n{bx - ax, by - ay, planeNormal.z};
      if (ray3d::Length(n) > 1e-12)
        n = ray3d::Normalize(n);
      else
        n = ray3d::Vec3{0.0, 0.0, 1.0};
      const size_t first = static_cast<size_t>(baseVert) * 3;  // the run just appended
      for (size_t i = 0; i < pts.size(); ++i) {
        const size_t k = first + i * 3;
        if (k + 2 >= st.drawing.userPolylineVertsNormal.size())
          break;
        st.drawing.userPolylineVertsNormal[k] = static_cast<float>(n.x);
        st.drawing.userPolylineVertsNormal[k + 1] = static_cast<float>(n.y);
        st.drawing.userPolylineVertsNormal[k + 2] = static_cast<float>(n.z);
      }
    }
    st.drawing.userPolylineOffsets.push_back(baseVert + static_cast<int>(pts.size()));
    st.drawing.userPolylineClosed.push_back(closed ? uint8_t{1} : uint8_t{0});
    st.drawing.userPolylineAttrs.push_back(at);
  };

  // Map a model-space (insertion, height, rotation) triple through the active INSERT transform into the
  // document's local frame, producing the annotation fields. plottedHeightInches is set so that
  // CadAnnotationHeightWorld(...) reproduces the model height (round-trips DXF group 40 exactly).
  struct AnnXf { double insX, insY; float plottedH; float rotWorld; double scaleX, scaleY; };
  // A TEXT or MTEXT in a tilted plane (issue #1700), read at the top level: \p ocsX, \p ocsY and
  // \p elev are its group 10/20/30 in its OCS (TEXT) and \p normal its group 210. Sets \p an's plane,
  // its plane coordinates (of the drawing's local storage) and its elevation. False when the
  // normal is in plan or degenerate, or the text sits inside an exploded insert, which keeps the plan
  // reading.
  auto placeTiltedText = [&](CadAnnotation& an, double ocsX, double ocsY, double elev, const ray3d::Vec3& normal,
                             double* planeX, double* planeY) -> bool {
    if (!xf.isIdentity() || DxfExtrusionIsFlat(normal.x, normal.y, normal.z))
      return false;
    ucs::Ucs ocs;
    if (!ucs::FromNormal({0.0, 0.0, 0.0}, normal, &ocs))
      return false;
    const ray3d::Vec3 world = ucs::UcsToWorld(ocs, {ocsX, ocsY, elev});
    const ray3d::Vec3 local{world.x - st.drawing.worldDocumentOriginX, world.y - st.drawing.worldDocumentOriginY, world.z};
    an.nx = static_cast<float>(ocs.zAxis.x);
    an.ny = static_cast<float>(ocs.zAxis.y);
    an.nz = static_cast<float>(ocs.zAxis.z);
    an.insZ = static_cast<float>(ray3d::Dot(local, ocs.zAxis));
    const ucs::Point2D q = CadAnnotationLocalToPlane(an, local);
    *planeX = q.x;
    *planeY = q.y;
    UpdateCoordMag(coordMagMax, world.x, world.y);
    return true;
  };
  auto xfAnnotation = [&](double x, double y, double hModel, double rotModel) -> AnnXf {
    double ox = 0, oy = 0;
    xf.apply(x, y, &ox, &oy);
    UpdateCoordMag(coordMagMax, ox, oy);
    const double cdx = xf.m00 * std::cos(rotModel) + xf.m01 * std::sin(rotModel);
    const double cdy = xf.m10 * std::cos(rotModel) + xf.m11 * std::sin(rotModel);
    const double scaleX = std::hypot(xf.m00, xf.m10);
    const double scaleY = std::hypot(xf.m01, xf.m11);
    const double mup = std::max(static_cast<double>(st.drawing.modelUnitsPerPlottedInch), 1e-6);
    AnnXf r;
    r.insX = ox - st.drawing.worldDocumentOriginX;
    r.insY = oy - st.drawing.worldDocumentOriginY;
    r.plottedH = static_cast<float>((hModel * scaleY) / mup);
    r.rotWorld = static_cast<float>(std::atan2(cdy, cdx));
    r.scaleX = scaleX;
    r.scaleY = scaleY;
    return r;
  };

  // REQ-316 / ADR-047: the old `appendBulgeXF` lambda that tessellated a bulge arc into loose
  // segments is gone — POLYLINE/LWPOLYLINE bulges are now stored on the polyline (group 42 ->
  // per-vertex bulge, see appendPolylineXF), so the arc and the entity both survive the round trip.

  /// A FULL ellipse standing in its own plane (GitHub #531): group 210 names the plane, and groups
  /// 11/21/31 give the major axis in WORLD axes, which `CadEllipse` stores in that plane's own axes.
  ///
  /// Only the untransformed case takes the store, exactly as the flat sink below does: an INSERT
  /// transform can shear a circle into an ellipse and an ellipse into one this entity cannot state,
  /// so a transformed one tessellates there rather than being stored wrongly here.
  auto appendTiltedEllipseXF = [&](double cx, double cy, double cz, double majx, double majy, double majz,
                                   double nx, double ny, double nz, double ratio,
                                   const EntityAttributes& at) {
    const double a = std::sqrt(majx * majx + majy * majy + majz * majz);
    if (a < 1e-12 || !xf.isIdentity())
      return;  // a transformed tilted ellipse is out of this sink's remit
    double ocx = 0, ocy = 0;
    xf.apply(cx, cy, &ocx, &ocy);
    UpdateCoordMag(coordMagMax, ocx, ocy);
    CadEllipse el{};
    el.cx = ocx - st.drawing.worldDocumentOriginX;
    el.cy = ocy - st.drawing.worldDocumentOriginY;
    el.z = cz;
    el.nx = static_cast<float>(nx);
    el.ny = static_cast<float>(ny);
    el.nz = static_cast<float>(nz);
    // The major axis, turned from world into the ellipse's own plane — the inverse of what the
    // writer does, through the same `CurvePlane` frame, so the round trip closes.
    const ucs::Ucs plane = CurvePlane(el);
    const ucs::Point2D centre2d = ucs::WorldToPlane(plane, ray3d::Vec3{ocx, ocy, cz});
    const ucs::Point2D major2d =
        ucs::WorldToPlane(plane, ray3d::Vec3{ocx + majx, ocy + majy, cz + majz});
    el.majVx = static_cast<float>(major2d.x - centre2d.x);
    el.majVy = static_cast<float>(major2d.y - centre2d.y);
    el.ratio = static_cast<float>(ratio);
    st.drawing.userEllipses.push_back(el);
    st.drawing.userEllAttrs.push_back(at);
  };

  auto appendEllipseXF = [&](double cx, double cy, double majx, double majy, double ratio, double t0, double t1,
                             const EntityAttributes& at, double cz = 0.0) {
    const double a = std::hypot(majx, majy);
    if (a < 1e-12)
      return;
    const double b = ratio * a;
    // #63: this function READ like a sink and was not one — it tessellated every ellipse, so
    // ellipses lost identity on import as well as being dropped on export. A FULL ellipse now takes
    // the real store, on the same identity-vs-tessellate split `appendCircleXF` established.
    //
    // A TRIMMED ellipse used to tessellate, because `CadEllipse` had no start/end parameter to store
    // the range in (TASK-114 DEBT-1). It has one now (GitHub #520 follow-up — a tilted cut off the end
    // of a pipe IS a trimmed ellipse), so the range is kept and the entity survives the round trip.
    // A zero-length span still reads as "no range given" = a full turn, as it always did.
    double spanFull = t1 - t0;
    while (spanFull < 0.0)
      spanFull += 2.0 * kPi;
    const bool isFullTurn = (spanFull < 1e-9) || (std::fabs(spanFull - 2.0 * kPi) < 1e-6);
    if (!isFullTurn && xf.isIdentity()) {
      double ocx = 0, ocy = 0;
      xf.apply(cx, cy, &ocx, &ocy);
      UpdateCoordMag(coordMagMax, ocx, ocy);
      UpdateCoordMag(coordMagMax, ocx + a, ocy + a);
      CadEllipse el{};
      el.cx = ocx - st.drawing.worldDocumentOriginX;
      el.cy = ocy - st.drawing.worldDocumentOriginY;
      el.majVx = static_cast<float>(majx);
      el.majVy = static_cast<float>(majy);
      el.ratio = static_cast<float>(ratio);
      el.z = static_cast<float>(cz);
      el.startRad = static_cast<float>(t0);
      el.sweepRad = static_cast<float>(spanFull);
      st.drawing.userEllipses.push_back(el);
      st.drawing.userEllAttrs.push_back(at);
      return;
    }
    if (isFullTurn && xf.isIdentity()) {
      double ocx = 0, ocy = 0;
      xf.apply(cx, cy, &ocx, &ocy);
      UpdateCoordMag(coordMagMax, ocx, ocy);
      UpdateCoordMag(coordMagMax, ocx + a, ocy + a);
      CadEllipse el{};
      el.cx = ocx - st.drawing.worldDocumentOriginX;
      el.cy = ocy - st.drawing.worldDocumentOriginY;
      // Groups 11/21 are a VECTOR from the centre, not a point, so they take no origin shift.
      el.majVx = static_cast<float>(majx);
      el.majVy = static_cast<float>(majy);
      el.ratio = static_cast<float>(ratio);
      el.z = static_cast<float>(cz);  // group 30 (REQ-057), unrebased
      st.drawing.userEllipses.push_back(el);
      st.drawing.userEllAttrs.push_back(at);
      return;
    }
    const double ux = majx / a;
    const double uy = majy / a;
    const double vx = -uy;
    const double vy = ux;
    auto eval = [&](double t, double* ox, double* oy) {
      *ox = cx + a * std::cos(t) * ux + b * std::sin(t) * vx;
      *oy = cy + a * std::cos(t) * uy + b * std::sin(t) * vy;
    };
    double tt0 = t0;
    double tt1 = t1;
    while (tt1 < tt0)
      tt1 += 2.0 * kPi;
    double span = tt1 - tt0;
    if (span < 1e-9)
      span = 2.0 * kPi;
    const int nseg = std::clamp(static_cast<int>(std::ceil(span / (kPi / 32))), 8, 256);
    double ox0 = 0, oy0 = 0;
    eval(tt0, &ox0, &oy0);
    for (int s = 1; s <= nseg; ++s) {
      const double u = tt0 + span * (static_cast<double>(s) / static_cast<double>(nseg));
      double ox1 = 0, oy1 = 0;
      eval(u, &ox1, &oy1);
      appendSegXF(ox0, oy0, ox1, oy1, at);
      ox0 = ox1;
      oy0 = oy1;
    }
  };

  // \p cx,\p cy,\p cz are WORLD, already resolved out of the OCS by the caller (REQ-312); \p nx..nz
  // is the plane the circle lies in, world +Z for every flat one.
  auto appendCircleXF = [&](double cx, double cy, double rad, const EntityAttributes& at, double cz = 0.0,
                            double nx = 0.0, double ny = 0.0, double nz = 1.0) {
    if (rad <= 1e-9)
      return;
    const bool flat = DxfExtrusionIsFlat(nx, ny, nz);
    if (xf.isIdentity()) {
      double ocx = 0, ocy = 0;
      xf.apply(cx, cy, &ocx, &ocy);
      UpdateCoordMag(coordMagMax, ocx, ocy);
      UpdateCoordMag(coordMagMax, ocx + rad, ocy);
      // Group 30 (REQ-057) is unrebased; the centre X/Y rebase onto the drawing origin.
      st.drawing.pushCircle(CadCircleRecord{ocx - st.drawing.worldDocumentOriginX, ocy - st.drawing.worldDocumentOriginY, cz, rad});
      st.drawing.userCircleAttrs.push_back(at);
      PushCircleNormal(st.drawing.userCircleNormals, static_cast<float>(nx), static_cast<float>(ny),
                       static_cast<float>(nz));  // REQ-312: group 210
      return;
    }
    // Under a non-identity INSERT transform the circle loses its identity and becomes segments (see
    // appendArcXF's note). A tilted one is walked in its own plane first, so what degrades to
    // segments is the ring the file states rather than its XY shadow.
    constexpr int nseg = 64;
    const ucs::Ucs plane =
        flat ? ucs::Ucs{} : CurvePlane(cx, cy, cz, nx, ny, nz);
    for (int s = 0; s < nseg; ++s) {
      const double u0 = (kPi * 2.0) * (static_cast<double>(s) / static_cast<double>(nseg));
      const double u1 = (kPi * 2.0) * (static_cast<double>(s + 1) / static_cast<double>(nseg));
      if (flat) {
        appendSegXF(cx + rad * std::cos(u0), cy + rad * std::sin(u0), cx + rad * std::cos(u1),
                    cy + rad * std::sin(u1), at, cz, cz);  // the tessellated ring stays on its own plane
        continue;
      }
      const ray3d::Vec3 p0 = CurvePointAt(plane, rad, u0);
      const ray3d::Vec3 p1 = CurvePointAt(plane, rad, u1);
      appendSegXF(p0.x, p0.y, p1.x, p1.y, at, p0.z, p1.z);
    }
  };

  // Arcs (#63). Before TASK-114 there was no sink at all: the ARC branch parsed groups 50/51
  // correctly and then threw the identity away into 48 line segments, so an arc from Civil 3D
  // arrived as loose segments that could not be selected, trimmed or offset as the object it is.
  //
  // The identity-vs-tessellate split is `appendCircleXF`'s, deliberately reused rather than
  // reinvented: `CadArc` stores ONE radius, so a non-uniform or skewed INSERT scale produces a
  // curve it cannot represent, and degrading to segments is the honest outcome there.
  //
  // `a0` / `sweep` arrive already normalized by the caller to a CCW span in (0, 360], which is what
  // DXF guarantees. That canonicalizes direction: a clockwise arc drawn here, exported and
  // re-imported comes back as the same geometry described CCW. The shape is identical and the
  // re-export is byte-identical — only the internal sign convention settles to one form.
  // \p cx,\p cy,\p cz are WORLD, already resolved out of the OCS by the caller (REQ-312); \p a0 and
  // \p sweep are measured in the arc's own frame, which is the frame group 210 defines - so they
  // need no adjustment, only the centre does.
  auto appendArcXF = [&](double cx, double cy, double rad, double a0, double sweep,
                         const EntityAttributes& at, double cz = 0.0, double nx = 0.0, double ny = 0.0,
                         double nz = 1.0) {
    if (rad <= 1e-9)
      return;
    const bool flat = DxfExtrusionIsFlat(nx, ny, nz);
    if (xf.isIdentity()) {
      double ocx = 0, ocy = 0;
      xf.apply(cx, cy, &ocx, &ocy);
      UpdateCoordMag(coordMagMax, ocx, ocy);
      UpdateCoordMag(coordMagMax, ocx + rad, ocy);
      CadArc arc{};
      arc.cx = ocx - st.drawing.worldDocumentOriginX;
      arc.cy = ocy - st.drawing.worldDocumentOriginY;
      arc.r = rad;
      arc.startRad = static_cast<float>(a0);
      arc.sweepRad = static_cast<float>(sweep);
      arc.z = cz;  // group 30 (REQ-057), unrebased
      arc.nx = static_cast<float>(nx);  // REQ-312: group 210
      arc.ny = static_cast<float>(ny);
      arc.nz = static_cast<float>(nz);
      st.drawing.userArcs.push_back(arc);
      st.drawing.userArcAttrs.push_back(at);
      return;
    }
    constexpr int nseg = 48;
    const ucs::Ucs plane = flat ? ucs::Ucs{} : CurvePlane(cx, cy, cz, nx, ny, nz);
    for (int s = 0; s < nseg; ++s) {
      const double u0 = a0 + sweep * (static_cast<double>(s) / static_cast<double>(nseg));
      const double u1 = a0 + sweep * (static_cast<double>(s + 1) / static_cast<double>(nseg));
      if (flat) {
        appendSegXF(cx + rad * std::cos(u0), cy + rad * std::sin(u0), cx + rad * std::cos(u1),
                    cy + rad * std::sin(u1), at, cz, cz);  // the arc stays on its group-30 plane
        continue;
      }
      const ray3d::Vec3 p0 = CurvePointAt(plane, rad, u0);
      const ray3d::Vec3 p1 = CurvePointAt(plane, rad, u1);
      appendSegXF(p0.x, p0.y, p1.x, p1.y, at, p0.z, p1.z);
    }
  };

  auto hatchEmit = [&](size_t lo, size_t hi, const EntityAttributes& at) -> bool {
    bool any = false;
    size_t k = lo;
    while (k < hi) {
      if (t[k].code != 72) {
        ++k;
        continue;
      }
      const std::string edgeKind = Trim(t[k].value);
      if (edgeKind == "1") {
        double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        size_t kk = k + 1;
        for (; kk < hi && t[kk].code != 72 && t[kk].code != 91 && !(t[kk].code == 0); ++kk) {
          if (t[kk].code == 10)
            ParseDouble(t[kk].value, &x0);
          else if (t[kk].code == 20)
            ParseDouble(t[kk].value, &y0);
          else if (t[kk].code == 11)
            ParseDouble(t[kk].value, &x1);
          else if (t[kk].code == 21)
            ParseDouble(t[kk].value, &y1);
        }
        appendSegXF(x0, y0, x1, y1, at);
        any = true;
        k = kk;
        continue;
      }
      if (edgeKind == "2") {
        double cx = 0, cy = 0, r = 0, a0deg = 0, a1deg = 0;
        size_t kk = k + 1;
        for (; kk < hi && t[kk].code != 72 && t[kk].code != 91 && !(t[kk].code == 0); ++kk) {
          if (t[kk].code == 10)
            ParseDouble(t[kk].value, &cx);
          else if (t[kk].code == 20)
            ParseDouble(t[kk].value, &cy);
          else if (t[kk].code == 40)
            ParseDouble(t[kk].value, &r);
          else if (t[kk].code == 50)
            ParseDouble(t[kk].value, &a0deg);
          else if (t[kk].code == 51)
            ParseDouble(t[kk].value, &a1deg);
        }
        if (r > 1e-9) {
          double sweep = a1deg - a0deg;
          while (sweep < 0)
            sweep += 360.0;
          while (sweep > 360.0)
            sweep -= 360.0;
          if (sweep < 1e-6)
            sweep = 360.0;
          const double a0 = a0deg * kDegToRad;
          const double sw = sweep * kDegToRad;
          constexpr int nseg = 24;
          for (int s = 0; s < nseg; ++s) {
            const double u0 = a0 + sw * (static_cast<double>(s) / static_cast<double>(nseg));
            const double u1 = a0 + sw * (static_cast<double>(s + 1) / static_cast<double>(nseg));
            appendSegXF(cx + r * std::cos(u0), cy + r * std::sin(u0), cx + r * std::cos(u1), cy + r * std::sin(u1),
                        at);
          }
          any = true;
        }
        k = kk;
        continue;
      }
      ++k;
    }
    return any;
  };

  // Collect SOLID-fill HATCH boundary loops as filled regions (ADR-011). Each boundary path (group 92)
  // becomes one CadFilledRegion: line edges contribute their start vertex, arc edges are tessellated,
  // polyline boundaries contribute their listed vertices. Coordinates pass through the active INSERT
  // transform and are rebased to local storage, exactly like appendSegXF.
  // The boundary's 10/20 are in the hatch's OCS (group 210) at its elevation (group 30 of the header
  // point). A hatch in plan keeps its boundary as written, at that elevation; a tilted one (issue
  // #1700) is mapped to world through the Arbitrary Axis frame, and its normal turns with an INSERT.
  auto appendHatchSolidFills = [&](size_t lo, size_t hi, const EntityAttributes& at, double elev,
                                   const ray3d::Vec3& normal) {
    // Accumulate ALL boundary paths of one hatch into a single region: loop 0 outer, the rest holes.
    CadFilledRegion region;
    ucs::Ucs ocs;
    const bool tilted = !DxfExtrusionIsFlat(normal.x, normal.y, normal.z) &&
                        ucs::FromNormal({0.0, 0.0, 0.0}, normal, &ocs);
    if (tilted) {
      // A normal takes the inverse-transpose of the INSERT's plan transform, so it stays square
      // to the boundary under an unequal X/Y scale.
      const double det = xf.m00 * xf.m11 - xf.m01 * xf.m10;
      const ray3d::Vec3 n = std::fabs(det) > 1e-24
                                ? ray3d::Vec3{(xf.m11 * ocs.zAxis.x - xf.m10 * ocs.zAxis.y) / det,
                                              (-xf.m01 * ocs.zAxis.x + xf.m00 * ocs.zAxis.y) / det, ocs.zAxis.z}
                                : ocs.zAxis;
      const double len = ray3d::Length(n);
      if (len > 1e-12 && std::isfinite(len)) {
        region.nx = static_cast<float>(n.x / len);
        region.ny = static_cast<float>(n.y / len);
        region.nz = static_cast<float>(n.z / len);
      }
    }
    auto pushVertWorld = [&](double mx, double my) {
      double mz = elev;  // a hatch in plan sits at its elevation (group 30)
      if (tilted) {
        const ray3d::Vec3 w = ucs::UcsToWorld(ocs, {mx, my, elev});
        mx = w.x;
        my = w.y;
        mz = w.z;
      }
      double ox = 0, oy = 0;
      xf.apply(mx, my, &ox, &oy);
      UpdateCoordMag(coordMagMax, ox, oy);
      region.vertsXyz.push_back(ox - st.drawing.worldDocumentOriginX);
      region.vertsXyz.push_back(oy - st.drawing.worldDocumentOriginY);
      region.vertsXyz.push_back(mz);
    };
    auto endLoop = [&]() {
      // Drop a just-finished loop that has fewer than 3 vertices (degenerate).
      if (!region.loopStart.empty()) {
        const int start = region.loopStart.back();
        if (static_cast<int>(region.vertsXyz.size() / 3) - start < 3) {
          region.vertsXyz.resize(static_cast<size_t>(start) * 3);
          region.loopStart.pop_back();
        }
      }
    };
    auto beginLoop = [&]() { region.loopStart.push_back(static_cast<int>(region.vertsXyz.size() / 3)); };
    size_t k = lo;
    bool inBoundary = false;
    bool polylineBoundary = false;
    while (k < hi) {
      const int c = t[k].code;
      if (c == 0) break;  // end of entity
      if (c == 91) { ++k; continue; }  // number of boundary paths
      if (c == 92) {                   // new boundary path → new loop
        endLoop();
        beginLoop();
        inBoundary = true;
        int flags = 0;
        ParseIntFlexible(t[k].value, &flags);
        polylineBoundary = (flags & 2) != 0;
        ++k;
        continue;
      }
      // Pattern/seed/gradient data follows the boundary paths — stop collecting vertices there.
      if (c == 75 || c == 76 || c == 98 || c == 450 || c == 470) { inBoundary = false; ++k; continue; }
      if (!inBoundary) { ++k; continue; }
      if (polylineBoundary) {
        if (c == 10) {
          double x = 0, y = 0;
          ParseDouble(t[k].value, &x);
          if (k + 1 < hi && t[k + 1].code == 20)
            ParseDouble(t[k + 1].value, &y);
          pushVertWorld(x, y);
          k += 2;
          continue;
        }
        ++k;
        continue;
      }
      if (c == 72) {  // edge type within an edge-based boundary
        int et = 1;
        ParseIntFlexible(t[k].value, &et);
        size_t kk = k + 1;
        if (et == 2) {  // arc edge — tessellate (angles in degrees, group 73 = CCW flag)
          double cx = 0, cy = 0, r = 0, a0 = 0, a1 = 0;
          int ccw = 1;
          for (; kk < hi && t[kk].code != 72 && t[kk].code != 92 && t[kk].code != 97 &&
                 t[kk].code != 98 && t[kk].code != 0; ++kk) {
            const int cc = t[kk].code;
            if (cc == 10) ParseDouble(t[kk].value, &cx);
            else if (cc == 20) ParseDouble(t[kk].value, &cy);
            else if (cc == 40) ParseDouble(t[kk].value, &r);
            else if (cc == 50) ParseDouble(t[kk].value, &a0);
            else if (cc == 51) ParseDouble(t[kk].value, &a1);
            else if (cc == 73) ParseIntFlexible(t[kk].value, &ccw);
          }
          if (r > 1e-9) {
            double sweep = a1 - a0;
            if (ccw) { while (sweep < 0) sweep += 360.0; }
            else     { while (sweep > 0) sweep -= 360.0; }
            if (std::fabs(sweep) < 1e-6) sweep = ccw ? 360.0 : -360.0;
            constexpr int nseg = 24;
            for (int s = 0; s < nseg; ++s) {  // skip the final point — next edge supplies it
              const double u = (a0 + sweep * (static_cast<double>(s) / nseg)) * kDegToRad;
              pushVertWorld(cx + r * std::cos(u), cy + r * std::sin(u));
            }
          }
          k = kk;
          continue;
        }
        // Line (et == 1) and other edge types: take the edge start point (10,20).
        double x = 0, y = 0;
        for (; kk < hi && t[kk].code != 72 && t[kk].code != 92 && t[kk].code != 97 &&
               t[kk].code != 98 && t[kk].code != 0; ++kk) {
          const int cc = t[kk].code;
          if (cc == 10) ParseDouble(t[kk].value, &x);
          else if (cc == 20) ParseDouble(t[kk].value, &y);
        }
        pushVertWorld(x, y);
        k = kk;
        continue;
      }
      ++k;
    }
    endLoop();
    if (!region.loopStart.empty() && region.vertsXyz.size() >= 9) {  // >= 3 vertices × 3 floats
      st.drawing.cadFilledRegions.push_back(std::move(region));
      st.drawing.cadFilledRegionAttrs.push_back(at);
    }
  };

  // Common entity base fields — layer, linetype, ACI color index, and true-color override.
  // parse() handles group codes 8/6/62/420; makeAttr() builds EntityAttributes.
  struct EntityBase {
    std::string layer{"0"};
    std::string ltype;  // DXF group 6; empty → EntityAttributes default ByLayer
    int c62{256};
    bool has420{false};
    int rgb420{0};
    std::string plotStyleHandle;
    void parse(int code, const std::string& v) {
      if      (code ==   8) layer = v;
      else if (code ==   6) ltype = Trim(v);
      else if (code ==  62) ParseIntFlexible(v, &c62);
      else if (code == 420) has420 = ParseIntFlexible(v, &rgb420);
      else if (code == 390) plotStyleHandle = Trim(v);
    }
    EntityAttributes makeAttr(const std::unordered_map<std::string, uint32_t>& lrgb,
                              const std::unordered_map<std::string, std::string>& styles) const {
      EntityAttributes at{};
      at.layer = layer;
      at.color = EntityColorStorage(c62, has420, rgb420, layer, lrgb);
      if (!ltype.empty())
        at.linetype = CadCanonicalLinetypeNameForDxf(ltype);
      if (!plotStyleHandle.empty()) {
        const auto it = styles.find(NormalizeDxfHandle(plotStyleHandle));
        if (it != styles.end()) at.plotStyleName = it->second;
      }
      return at;
    }
  };

  struct PendingLw {
    std::string layer = "0";
    std::string ltype;
    int c62 = 256;
    bool has420 = false;
    int rgb420 = 0;
    int flags = 0;
    std::vector<double> vx;
    std::vector<double> vy;
    std::vector<double> vb;  // group 42 bulge, one per vertex (0 = the edge leaving it is straight)
  };

  // Only the exported model-space LINE/TEXT group has a definition in this coordinate frame.
  std::unordered_map<std::string, dxf_dimension::Definition> dimensionDefinitions;
  if (restoreExportedDimensions)
    dimensionDefinitions = dxf_dimension::ReadDefinitions(t, entBegin, entEnd, EntityRangeIsPaperSpace);
  size_t i = entBegin;
  while (i < entEnd) {
    if (t[i].code != 0) {
      ++i;
      continue;
    }
    const std::string& typ = t[i].value;
    size_t j = entEnd;
    collectEntityRange(i, &j);

    if (EqCiNorm(typ, "VIEWPORT")) {
      (*skippedViewport)++;
      i = j;
      continue;
    }

    if (EqCiNorm(typ, "POLYLINE")) {
      EntityBase base;
      int flags70 = 0;
      size_t k = i + 1;
      for (; k < entEnd && t[k].code != 0; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        base.parse(c, v);
        if (c == 70) ParseIntFlexible(v, &flags70);
      }

      struct PolyVtx {
        double x = 0, y = 0, z = 0, bulge = 0;
      };
      std::vector<PolyVtx> verts;

      while (k < entEnd && t[k].code == 0 && EqCiNorm(t[k].value, "VERTEX")) {
        size_t vEnd = entEnd;
        collectEntityRange(k, &vEnd);
        PolyVtx pv{};
        for (size_t kk = k + 1; kk < vEnd; ++kk) {
          const int c = t[kk].code;
          const std::string& v = t[kk].value;
          if (c == 10)
            ParseDouble(v, &pv.x);
          else if (c == 20)
            ParseDouble(v, &pv.y);
          else if (c == 30)
            ParseDouble(v, &pv.z);  // a 3D POLYLINE gives every vertex its own elevation (REQ-057)
          else if (c == 42)
            ParseDouble(v, &pv.bulge);
        }
        verts.push_back(pv);
        k = vEnd;
      }

      size_t seqEnd = k;
      if (k < entEnd && t[k].code == 0 && EqCiNorm(t[k].value, "SEQEND"))
        collectEntityRange(k, &seqEnd);

      if (EntityRangeIsPaperSpace(t, i + 1, seqEnd)) {
        (*skippedPaper)++;
        i = seqEnd;
        continue;
      }

      const auto at = base.makeAttr(layerRgb, plotStyleNamesByHandle);
      const int nv = static_cast<int>(verts.size());
      if (nv >= 2) {
        // REQ-316 / ADR-047: bulges are stored on the polyline now (group 42 -> per-vertex bulge),
        // not tessellated into loose segments — the entity keeps its identity (REQ-053 / REQ-204).
        std::vector<ImportPolyVert> pts;
        pts.reserve(verts.size());
        for (const PolyVtx& pv : verts)
          pts.push_back(ImportPolyVert{pv.x, pv.y, pv.z, pv.bulge});
        appendPolylineXF(pts, (flags70 & 1) != 0, at);
      }

      i = seqEnd;
      continue;
    }

    if (EntityRangeIsPaperSpace(t, i + 1, j)) {
      (*skippedPaper)++;
      i = j;
      continue;
    }

    if (!dimensionDefinitions.empty() && typ == "LINE" &&
        dimensionDefinitions.count(dxf_dimension::ReadData(t, i + 1, j))) {
      i = j;
      continue;
    }
    if (!dimensionDefinitions.empty() && typ == "TEXT") {
      EntityBase base;
      std::string handle;
      for (size_t k = i + 1; k < j; ++k) {
        base.parse(t[k].code, t[k].value);
        if (t[k].code == 5)
          handle = t[k].value;
      }
      if (const auto definition = dimensionDefinitions.find(handle); definition != dimensionDefinitions.end()) {
        st.drawing.cadAnnotations.push_back(dxf_dimension::InDrawingFrame(
            definition->second.annotation, definition->second.originX - st.drawing.worldDocumentOriginX,
            definition->second.originY - st.drawing.worldDocumentOriginY));
        st.drawing.cadAnnotationAttrs.push_back(base.makeAttr(layerRgb, plotStyleNamesByHandle));
        i = j;
        continue;
      }
    }

    if (typ == "LINE") {
      EntityBase base;
      double x0 = 0, y0 = 0, z0 = 0, x1 = 0, y1 = 0, z1 = 0;
      for (size_t k = i + 1; k < j; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        base.parse(c, v);
        if      (c == 10) ParseDouble(v, &x0);
        else if (c == 20) ParseDouble(v, &y0);
        else if (c == 30) ParseDouble(v, &z0);
        else if (c == 11) ParseDouble(v, &x1);
        else if (c == 21) ParseDouble(v, &y1);
        else if (c == 31) ParseDouble(v, &z1);
      }
      appendSegXF(x0, y0, x1, y1, base.makeAttr(layerRgb, plotStyleNamesByHandle), z0, z1);  // groups 30/31 (REQ-057)
      i = j;
      continue;
    }

    if (typ == "LWPOLYLINE") {
      PendingLw lw;
      double pendX = NAN;
      double lwElev = 0.0;  // DXF group 38 — the polyline's constant Z (absent → 0)
      // Group 210: the plane an LWPOLYLINE lies in. Absent means world +Z, which is every flat file.
      // Reading it is what lets a vertical or tilted polyline — every SECTION outline that is not
      // level — come back where it was written instead of projected onto XY (GitHub #521).
      double lwNx = 0.0, lwNy = 0.0, lwNz = 1.0;
      for (size_t k = i + 1; k < j; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        if (c == 8)
          lw.layer = v;
        else if (c == 6)
          lw.ltype = Trim(v);
        else if (c == 62)
          ParseIntFlexible(v, &lw.c62);
        else if (c == 420)
          lw.has420 = ParseIntFlexible(v, &lw.rgb420);
        else if (c == 70)
          ParseIntFlexible(v, &lw.flags);
        else if (c == 38)
          ParseDouble(v, &lwElev);  // LWPOLYLINE carries ONE elevation for all vertices (REQ-057)
        else if (c == 210)
          ParseDouble(v, &lwNx);
        else if (c == 220)
          ParseDouble(v, &lwNy);
        else if (c == 230)
          ParseDouble(v, &lwNz);
        else if (c == 10) {
          ParseDouble(v, &pendX);
        } else if (c == 20) {
          double yv = 0;
          if (ParseDouble(v, &yv) && std::isfinite(pendX)) {
            lw.vx.push_back(pendX);
            lw.vy.push_back(yv);
            lw.vb.push_back(0.0);
            pendX = NAN;
          }
        } else if (c == 42 && !lw.vb.empty()) {
          ParseDouble(v, &lw.vb.back());  // group 42 trails the 10/20 pair of the vertex it bulges
        }
      }
      EntityAttributes at{};
      at.layer = lw.layer;
      at.color = EntityColorStorage(lw.c62, lw.has420, lw.rgb420, lw.layer, layerRgb);
      if (!lw.ltype.empty())
        at.linetype = CadCanonicalLinetypeNameForDxf(lw.ltype);
      const int nv = static_cast<int>(lw.vx.size());
      if (nv >= 2) {
        // REQ-316 / ADR-047: group 42 bulges are stored on the polyline (per-vertex), not
        // tessellated — the LWPOLYLINE keeps its identity and its arcs (REQ-053 / REQ-204).
        std::vector<ImportPolyVert> pts;
        pts.reserve(lw.vx.size());
        const bool lwFlat = IsFlatNormal(static_cast<float>(lwNx), static_cast<float>(lwNy),
                                         static_cast<float>(lwNz));
        bool ocsOk = true;
        for (int a = 0; a < nv; ++a) {
          const double vx = lw.vx[static_cast<size_t>(a)];
          const double vy = lw.vy[static_cast<size_t>(a)];
          if (lwFlat) {
            pts.push_back(ImportPolyVert{vx, vy, lwElev, lw.vb[static_cast<size_t>(a)]});
            continue;
          }
          // The vertices and the elevation are in the polyline's OWN plane (its OCS); the document
          // holds world coordinates, so they are mapped through the same Arbitrary Axis frame every
          // tilted ARC and CIRCLE already uses (REQ-312).
          ray3d::Vec3 w{};
          if (!DxfOcsToWorld(vx, vy, lwElev, lwNx, lwNy, lwNz, &w)) {
            ocsOk = false;  // a degenerate 210 is a malformed file: reported, not guessed at
            break;
          }
          pts.push_back(ImportPolyVert{w.x, w.y, w.z, lw.vb[static_cast<size_t>(a)]});
        }
        if (ocsOk)
          appendPolylineXF(pts, (lw.flags & 1) != 0, at,
                           lwFlat ? ray3d::Vec3{0.0, 0.0, 1.0} : ray3d::Vec3{lwNx, lwNy, lwNz});
      }
      i = j;
      continue;
    }

    if (typ == "CIRCLE") {
      EntityBase base;
      double cx = 0, cy = 0, cz = 0, rad = 0;
      // Group 210 defaults to world +Z when absent, which is what every flat DXF omits.
      double nx = 0, ny = 0, nz = 1;
      for (size_t k = i + 1; k < j; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        base.parse(c, v);
        if      (c == 10) ParseDouble(v, &cx);
        else if (c == 20) ParseDouble(v, &cy);
        else if (c == 30) ParseDouble(v, &cz);
        else if (c == 40) ParseDouble(v, &rad);
        else if (c == 210) ParseDouble(v, &nx);   // REQ-312
        else if (c == 220) ParseDouble(v, &ny);
        else if (c == 230) ParseDouble(v, &nz);
      }
      ray3d::Vec3 w{cx, cy, cz};
      if (!DxfExtrusionIsFlat(nx, ny, nz) && !DxfOcsToWorld(cx, cy, cz, nx, ny, nz, &w)) {
        refuseDegenerateExtrusion();  // a zero-length 210: refused, not silently taken as flat (REQ-201)
        i = j;
        continue;
      }
      appendCircleXF(w.x, w.y, rad, base.makeAttr(layerRgb, plotStyleNamesByHandle), w.z, nx, ny, nz);  // group 30 (REQ-057)
      i = j;
      continue;
    }

    if (typ == "ARC") {
      EntityBase base;
      double cx = 0, cy = 0, cz = 0, rad = 0, a0deg = 0, a1deg = 0;
      double nx = 0, ny = 0, nz = 1;   // group 210 default (REQ-312)
      for (size_t k = i + 1; k < j; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        base.parse(c, v);
        if      (c == 10) ParseDouble(v, &cx);
        else if (c == 20) ParseDouble(v, &cy);
        else if (c == 30) ParseDouble(v, &cz);
        else if (c == 40) ParseDouble(v, &rad);
        else if (c == 50) ParseDouble(v, &a0deg);
        else if (c == 51) ParseDouble(v, &a1deg);
        else if (c == 210) ParseDouble(v, &nx);
        else if (c == 220) ParseDouble(v, &ny);
        else if (c == 230) ParseDouble(v, &nz);
      }
      const auto at = base.makeAttr(layerRgb, plotStyleNamesByHandle);
      ray3d::Vec3 w{cx, cy, cz};
      if (!DxfExtrusionIsFlat(nx, ny, nz) && !DxfOcsToWorld(cx, cy, cz, nx, ny, nz, &w)) {
        refuseDegenerateExtrusion();
        i = j;
        continue;
      }
      if (rad > 1e-9) {
        float startRadF = 0.f, sweepRadF = 0.f;
        DxfArcAnglesFromDegrees(a0deg, a1deg, &startRadF, &sweepRadF);
        appendArcXF(w.x, w.y, rad, static_cast<double>(startRadF), static_cast<double>(sweepRadF), at,
                    w.z, nx, ny, nz);  // group 30 (REQ-057)
      }
      i = j;
      continue;
    }

    if (typ == "SPLINE") {
      EntityBase base;
      int flags = 0, degree = 0;
      int declaredKnots = -1, declaredCtrl = -1, declaredFit = -1;
      std::vector<double> knots, cx, cy, cz, weights, fx, fy, fz;
      for (size_t k = i + 1; k < j; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        base.parse(c, v);
        double d = 0.0;
        if (c == 70) { ParseIntFlexible(v, &flags); }
        else if (c == 71) { ParseIntFlexible(v, &degree); }
        else if (c == 72) { ParseIntFlexible(v, &declaredKnots); }
        else if (c == 73) { ParseIntFlexible(v, &declaredCtrl); }
        else if (c == 74) { ParseIntFlexible(v, &declaredFit); }
        else if (c == 40 && ParseDouble(v, &d)) knots.push_back(d);
        else if (c == 10 && ParseDouble(v, &d)) cx.push_back(d);
        else if (c == 20 && ParseDouble(v, &d)) cy.push_back(d);
        else if (c == 30 && ParseDouble(v, &d)) cz.push_back(d);
        else if (c == 41 && ParseDouble(v, &d)) weights.push_back(d);
        else if (c == 11 && ParseDouble(v, &d)) fx.push_back(d);
        else if (c == 21 && ParseDouble(v, &d)) fy.push_back(d);
        else if (c == 31 && ParseDouble(v, &d)) fz.push_back(d);
      }
      bool accepted = false;
      if (degree > 0 && static_cast<size_t>(degree) < cx.size() && cy.size() == cx.size() &&
          (cz.empty() || cz.size() == cx.size()) && knots.size() == cx.size() + static_cast<size_t>(degree) + 1 &&
          (((flags & 4) == 0 && weights.empty()) || weights.size() == cx.size()) &&
          (declaredKnots < 0 || static_cast<size_t>(declaredKnots) == knots.size()) &&
          (declaredCtrl < 0 || static_cast<size_t>(declaredCtrl) == cx.size()) &&
          (declaredFit < 0 || static_cast<size_t>(declaredFit) == fx.size()) &&
          fx.size() == fy.size() && (fz.empty() || fz.size() == fx.size())) {
        CadSpline s;
        s.degree = degree;
        s.periodic = (flags & 3) != 0;
        s.knots = std::move(knots);
        for (size_t n = 0; n < cx.size(); ++n) {
          double wx = 0.0, wy = 0.0;
          xf.apply(cx[n], cy[n], &wx, &wy);
          s.ctrl.push_back({wx - st.drawing.worldDocumentOriginX, wy - st.drawing.worldDocumentOriginY,
                            cz.empty() ? 0.0 : cz[n]});
        }
        if (weights.size() == s.ctrl.size()) s.weights = std::move(weights);
        for (size_t n = 0; n < fx.size(); ++n) {
          double wx = 0.0, wy = 0.0;
          xf.apply(fx[n], fy[n], &wx, &wy);
          s.fit.push_back({wx - st.drawing.worldDocumentOriginX, wy - st.drawing.worldDocumentOriginY,
                           fz.empty() ? 0.0 : fz[n]});
        }
        if (spline::Validate(s).empty()) {
          st.drawing.cadSplines.push_back(std::move(s));
          st.drawing.cadSplineAttrs.push_back(base.makeAttr(layerRgb, plotStyleNamesByHandle));
          accepted = true;
        }
      }
      if (!accepted) {
        ++*skippedUnknown;
        if (skipCounts)
          ++(*skipCounts)["SPLINE (malformed or unsupported)"];
      }
      i = j;
      continue;
    }

    if (typ == "ELLIPSE") {
      EntityBase base;
      double cx = 0, cy = 0, cz = 0, mx = 1, my = 0, mz = 0, ratio = 0.5, t0 = 0, t1 = 2.0 * kPi;
      double enx = 0, eny = 0, enz = 1;  // group 210: the ellipse's plane (GitHub #531)
      for (size_t k = i + 1; k < j; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        base.parse(c, v);
        if      (c == 210) ParseDouble(v, &enx);
        else if (c == 220) ParseDouble(v, &eny);
        else if (c == 230) ParseDouble(v, &enz);
        else if (c == 10) ParseDouble(v, &cx);
        else if (c == 20) ParseDouble(v, &cy);
        else if (c == 30) ParseDouble(v, &cz);
        else if (c == 11) ParseDouble(v, &mx);
        else if (c == 21) ParseDouble(v, &my);
        else if (c == 31) ParseDouble(v, &mz);
        else if (c == 40) ParseDouble(v, &ratio);
        else if (c == 41) ParseDouble(v, &t0);
        else if (c == 42) ParseDouble(v, &t1);
      }
      if (ratio <= 1e-12) ratio = 1e-12;
      // Group 210 names the ellipse's plane and 31 gives the major axis its own Z (GitHub #531).
      // Absent or +Z is the flat case every file wrote before, byte-identical through this path.
      if (IsFlatNormal(static_cast<float>(enx), static_cast<float>(eny), static_cast<float>(enz)) &&
          std::fabs(mz) <= 1e-12) {
        appendEllipseXF(cx, cy, mx, my, ratio, t0, t1, base.makeAttr(layerRgb, plotStyleNamesByHandle), cz);  // group 30 (REQ-057)
      } else {
        appendTiltedEllipseXF(cx, cy, cz, mx, my, mz, enx, eny, enz, ratio, base.makeAttr(layerRgb, plotStyleNamesByHandle));
      }
      i = j;
      continue;
    }

    if (typ == "POINT") {
      EntityBase base;
      double px = 0, py = 0, pz = 0;
      bool isGoSurvey = false, inGoSurveyXdata = false;
      int sid = 0, slabel = 0;
      std::string sdesc, sraw;
      int nGoSurveyStrings = 0;  // how many XDATA 1000s seen; position identifies which field
      for (size_t k = i + 1; k < j; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        base.parse(c, v);
        if      (c == 10) ParseDouble(v, &px);
        else if (c == 20) ParseDouble(v, &py);
        else if (c == 30) ParseDouble(v, &pz);
        else if (c == 1001) { inGoSurveyXdata = (v == "GOSURVEY"); if (inGoSurveyXdata) isGoSurvey = true; }
        else if (inGoSurveyXdata && c == 1071) ParseIntFlexible(v, &sid);
        else if (inGoSurveyXdata && c == 1070) ParseIntFlexible(v, &slabel);
        else if (inGoSurveyXdata && c == 1000) {
          // Order is the discriminator (REQ-066): first 1000 = description, second = raw
          // description. A pre-REQ-066 POINT carries only the first, so sraw stays empty.
          if (nGoSurveyStrings == 0) sdesc = v;
          else if (nGoSurveyStrings == 1) sraw = v;
          ++nGoSurveyStrings;
        }
      }
      const auto at = base.makeAttr(layerRgb, plotStyleNamesByHandle);
      if (isGoSurvey) {
        // REQ-023: reconstruct the survey point, applying the same INSERT transform + world-origin offset
        // used for geometry (so it lands 1:1, in precise local coords). Collected in a side buffer and
        // merged with the session's existing points after parsing rather than pushed directly.
        double wx = 0, wy = 0;
        xf.apply(px, py, &wx, &wy);
        SurveyPoint sp;
        sp.id        = sid;
        sp.easting   = wx - st.drawing.worldDocumentOriginX;
        sp.northing  = wy - st.drawing.worldDocumentOriginY;
        sp.elevation = pz;
        sp.description = sdesc;
        sp.rawDescription = sraw;  // empty for a pre-REQ-066 DXF — the documented fallback case
        sp.layer = at.layer.empty() ? std::string("0") : at.layer;
        sp.labelStyle = static_cast<SurveyPointLabelStyle>(
            std::clamp(slabel, 0, static_cast<int>(SurveyPointLabelStyle::NumberNorthEastElev)));
        if (embeddedPointsLocal)
          embeddedPointsLocal->push_back(sp);
        i = j;
        continue;
      }
      double wx = 0, wy = 0;
      xf.apply(px, py, &wx, &wy);
      CadPoint cp;
      cp.x = wx - st.drawing.worldDocumentOriginX;
      cp.y = wy - st.drawing.worldDocumentOriginY;
      cp.z = pz;
      st.drawing.cadPoints.push_back(cp);
      st.drawing.cadPointAttrs.push_back(at);
      i = j;
      continue;
    }

    if (typ == "TEXT" || typ == "ATTDEF") {
      EntityBase base;
      double x = 0, y = 0, z = 0, ax = 0, ay = 0, h = 2.5, rot = 0;
      ray3d::Vec3 textNormal{0.0, 0.0, 1.0};  // group 210 (issue #1700)
      int halign = 0, valign = 0, attrFlags = 0;
      bool haveAlign = false;
      std::string txt, styleName, attrTag, attrPrompt;
      for (size_t k = i + 1; k < j; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        base.parse(c, v);
        if      (c == 10) ParseDouble(v, &x);
        else if (c == 20) ParseDouble(v, &y);
        else if (c == 30) ParseDouble(v, &z);
        else if (c == 210) ParseDouble(v, &textNormal.x);
        else if (c == 220) ParseDouble(v, &textNormal.y);
        else if (c == 230) ParseDouble(v, &textNormal.z);
        else if (c == 11) { ParseDouble(v, &ax); haveAlign = true; }
        else if (c == 21) { ParseDouble(v, &ay); haveAlign = true; }
        else if (c == 40) ParseDouble(v, &h);
        else if (c == 50) ParseDouble(v, &rot); // ObjectARX: AcDbText group 50 is rotation in DEGREES
        else if (c ==  7) styleName = Trim(v);
        else if (c == 72) ParseIntFlexible(v, &halign);
        else if (c == 73) ParseIntFlexible(v, &valign);
        else if (c == 74) ParseIntFlexible(v, &valign);  // ATTDEF vertical alignment
        else if (c ==  1) txt = v;
        else if (c ==  2 && typ == "ATTDEF") attrTag = Trim(v);
        else if (c == 70 && typ == "ATTDEF") ParseIntFlexible(v, &attrFlags);
        else if (c == 101 && typ == "ATTDEF") break;  // the embedded MTEXT of a multiline one
        else if (c ==  3) attrPrompt = v;
      }
      if (typ == "ATTDEF") {
        const bool useAlignPt = haveAlign && (halign != 0 || valign != 0);
        const double px = useAlignPt ? ax : x;
        const double py = useAlignPt ? ay : y;
        const AnnXf a = xfAnnotation(px, py, h, rot * kDegToRad);
        CadBlockAttrDef ad;
        ad.tag = attrTag.empty() ? std::string("TAG") : attrTag;
        ad.prompt = attrPrompt;
        ad.defaultValue = DxfPercentCodesToPlain(txt);
        std::string attrStyle;
        bool attrItalic = false;
        resolveStyle(styleName, &attrStyle, &ad.fontFamily, &attrItalic);
        ad.attrs = base.makeAttr(layerRgb, plotStyleNamesByHandle);
        ad.localX = static_cast<float>(a.insX);
        ad.localY = static_cast<float>(a.insY);
        ad.height = (a.plottedH > 1.e-6f) ? a.plottedH : 0.125f;
        ad.rotationRad = a.rotWorld;
        ad.invisible = (attrFlags & 1) != 0;
        ad.constant = (attrFlags & 2) != 0;
        st.importedDxfAttrDefs.push_back(std::move(ad));
        i = j;
        continue;
      }
      // %%u toggles underline; the title-block convention is a leading %%u (underline the whole string).
      auto hasUnderlineCode = [](const std::string& s) {
        for (size_t p = 0; p + 2 < s.size(); ++p)
          if (s[p] == '%' && s[p + 1] == '%' && (s[p + 2] == 'u' || s[p + 2] == 'U'))
            return true;
        return false;
      };
      const bool underline = hasUnderlineCode(txt);
      txt = DxfPercentCodesToPlain(txt);
      if (txt.empty()) { i = j; continue; }
      std::string styleRef, styleFont;
      bool styleItalic = false;
      resolveStyle(styleName, &styleRef, &styleFont, &styleItalic);
      // When the text is non-left/baseline aligned, group 11/21 carries the true placement point
      // (group 10/20 is then the unused first-fit point), so prefer it.
      const bool useAlignPt = haveAlign && (halign != 0 || valign != 0);
      const double px = useAlignPt ? ax : x;
      const double py = useAlignPt ? ay : y;
      const AnnXf a = xfAnnotation(px, py, h, rot * kDegToRad);
      // A model TEXT's insertion is its baseline, where DXF group 10/20 puts it (the model renderer
      // draws the glyphs up from it). A middle or top alignment point is moved down to the baseline;
      // a sheet moves its TEXT to the top-left after reading (CadPaperTextBaselineShift).
      const double worldH = h * a.scaleY;
      double baseY = a.insY;                               // valign 0 (baseline) / 1 (bottom)
      if (valign == 2)      baseY = a.insY - 0.5 * worldH;  // middle
      else if (valign == 3) baseY = a.insY - worldH;        // top
      CadAnnotation an;
      an.kind = CadAnnotation::Kind::Text;
      an.insX = static_cast<float>(a.insX);
      an.insY = static_cast<float>(baseY);
      an.plottedHeightInches = a.plottedH;
      an.rotationRad = a.rotWorld;
      an.text = txt;
      an.fontFamily = styleFont;
      an.italic = styleItalic;
      an.underline = underline;
      // REQ-044: link to the imported STYLE so editing that style ripples to this text. The DXF group-40
      // height is per-text, so it is an override (ovHeight) — a style edit changes font/italic, not height.
      an.styleName = styleRef;
      an.ovHeight = true;
      // A tilted TEXT (issue #1700): groups 10/20/30 and 50 are in its OCS, which is the text's own
      // plane frame here, so they become its plane coordinates as they are, with the same alignment
      // shift as in plan.
      double planeX = 0.0, planeY = 0.0;
      if (std::isfinite(textNormal.x) && std::isfinite(textNormal.y) && std::isfinite(textNormal.z) &&
          placeTiltedText(an, px, py, z, textNormal, &planeX, &planeY)) {
        double planeBase = planeY;
        if (valign == 2)      planeBase = planeY - 0.5 * worldH;
        else if (valign == 3) planeBase = planeY - worldH;
        an.insX = static_cast<float>(planeX);
        an.insY = static_cast<float>(planeBase);
        an.rotationRad = static_cast<float>(rot * kDegToRad);
      }
      st.drawing.cadAnnotations.push_back(an);
      st.drawing.cadAnnotationAttrs.push_back(base.makeAttr(layerRgb, plotStyleNamesByHandle));
      i = j;
      continue;
    }

    if (typ == "MTEXT") {
      EntityBase base;
      double ix = 0, iy = 0, iz = 0, h = 3, refW = 0, rot = 0, dirX = 0, dirY = 0, dirZ = 0;
      ray3d::Vec3 mtextNormal{0.0, 0.0, 1.0};  // group 210 (issue #1700)
      int attach = 1;  // 1 = top-left (DXF default)
      bool haveDir = false, haveRot = false;
      std::string txt, styleName;
      bool isSurveyLabel = false;
      // AutoCAD 2018+ (AC1032) appends an "Embedded Object" (group 101) to MTEXT — a second serialization
      // of the same text that REUSES the entity's group codes with different meanings: 10/20/30 is the
      // X-axis direction, 11/21/31 the insertion point, 40 the reference-rectangle width, 41/42/43 the
      // rectangle/extent sizes, 71/72 fixed flags. Feeding those to the entity fields overwrote the
      // insertion point with the direction vector (~1,0), read the insertion point as a direction (a
      // garbage rotation), and replaced the text height with the box width — so every label landed far
      // off the drawing at a wildly wrong size. The embedded object is a separate object per the DXF
      // spec, so skip its codes; XDATA (>= 1000) still trails it and is still read.
      bool inEmbedded = false;
      for (size_t k = i + 1; k < j; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        if (c == 101) { inEmbedded = true; continue; }
        if (inEmbedded) {
          if (c < 1000) continue;
          inEmbedded = false;
        }
        base.parse(c, v);
        if      (c == 10) ParseDouble(v, &ix);
        else if (c == 20) ParseDouble(v, &iy);
        else if (c == 30) ParseDouble(v, &iz);
        else if (c == 11) { ParseDouble(v, &dirX); haveDir = true; }
        else if (c == 21) { ParseDouble(v, &dirY); haveDir = true; }
        else if (c == 31) ParseDouble(v, &dirZ);
        else if (c == 210) ParseDouble(v, &mtextNormal.x);
        else if (c == 220) ParseDouble(v, &mtextNormal.y);
        else if (c == 230) ParseDouble(v, &mtextNormal.z);
        else if (c == 40) ParseDouble(v, &h);
        else if (c == 41) ParseDouble(v, &refW);
        else if (c == 50) { ParseDouble(v, &rot); haveRot = true; } // group 50 is DEGREES
        else if (c == 71) ParseIntFlexible(v, &attach);
        else if (c ==  7) styleName = Trim(v);
        else if (c == 1 || c == 3) txt += v;
        else if (c == 1001 && v == "GOSURVEY") isSurveyLabel = true;
      }
      // REQ-023: a survey-point label is regenerated from the reconstructed point;
      // skip the exported MTEXT so we don't create a duplicate/orphan annotation.
      if (isSurveyLabel) { i = j; continue; }
      txt = AcadMtextToRichWire(txt, h);  // preserve \L underline, \f font, bold/italic as rich tags
      if (txt.empty()) { i = j; continue; }
      std::string styleRef, styleFont;
      bool styleItalic = false;
      resolveStyle(styleName, &styleRef, &styleFont, &styleItalic);
      // Rotation: prefer the X-axis direction vector (group 11/21); else group 50 degrees.
      double rotModel = 0;
      if (haveDir && (std::fabs(dirX) > 1e-12 || std::fabs(dirY) > 1e-12))
        rotModel = std::atan2(dirY, dirX);
      else if (haveRot)
        rotModel = rot * kDegToRad;
      const AnnXf a = xfAnnotation(ix, iy, h, rotModel);
      // Box: width = reference width (model→world via scaleX); height from line count. Positioned by the
      // attachment point (group 71): col 0/1/2 = left/center/right, row 0/1/2 = top/middle/bottom.
      int lineCount = 1;
      for (char ch : txt)
        if (ch == '\n') ++lineCount;
      const double hWorld = static_cast<double>(a.plottedH) *
                            std::max(static_cast<double>(st.drawing.modelUnitsPerPlottedInch), 1e-6);
      const double textW = static_cast<double>(txt.size()) * hWorld * 0.62;
      double boxW = (refW > 1e-9 ? refW * a.scaleX : textW);
      if (boxW < hWorld) boxW = std::max(textW, hWorld);
      const double boxH = std::max(hWorld * 1.3, lineCount * hWorld * 1.3);
      CadAnnotation an;
      an.kind = CadAnnotation::Kind::Mtext;
      an.mtextAttach = std::clamp(attach, 1, 9);
      an.plottedHeightInches = a.plottedH;
      an.rotationRad = a.rotWorld;
      an.text = txt;
      an.fontFamily = styleFont;  // base typeface; per-run [[font:…]] tags may override
      an.italic = styleItalic;
      // REQ-044: link to the imported STYLE (font/italic ripple on a style edit); DXF group-40 height is a
      // per-text override so the imported box height is preserved.
      an.styleName = styleRef;
      an.ovHeight = true;
      // Issue #1667: the insertion is the group-71 attachment point; the frame turns with the text.
      an.insX = static_cast<float>(a.insX);
      an.insY = static_cast<float>(a.insY);
      // A tilted MTEXT (issue #1700): group 10 and the X direction (11) are in world coordinates and
      // group 210 names its plane; the insertion and direction are read in that plane.
      if (std::isfinite(mtextNormal.x) && std::isfinite(mtextNormal.y) && std::isfinite(mtextNormal.z) &&
          xf.isIdentity() && !DxfExtrusionIsFlat(mtextNormal.x, mtextNormal.y, mtextNormal.z)) {
        ucs::Ucs ocs;
        if (ucs::FromNormal({0.0, 0.0, 0.0}, mtextNormal, &ocs)) {
          const ray3d::Vec3 local{ix - st.drawing.worldDocumentOriginX, iy - st.drawing.worldDocumentOriginY, iz};
          an.nx = static_cast<float>(ocs.zAxis.x);
          an.ny = static_cast<float>(ocs.zAxis.y);
          an.nz = static_cast<float>(ocs.zAxis.z);
          an.insZ = static_cast<float>(ray3d::Dot(local, ocs.zAxis));
          const ucs::Point2D q = CadAnnotationLocalToPlane(an, local);
          an.insX = static_cast<float>(q.x);
          an.insY = static_cast<float>(q.y);
          const ray3d::Vec3 d{dirX, dirY, dirZ};
          if (haveDir && ray3d::Length(d) > 1e-12)
            an.rotationRad = static_cast<float>(std::atan2(ray3d::Dot(d, ocs.yAxis), ray3d::Dot(d, ocs.xAxis)));
          else if (haveRot)
            an.rotationRad = static_cast<float>(rot * kDegToRad);
        }
      }
      CadMtextPlaceFrame(an, static_cast<float>(boxW), static_cast<float>(boxH));
      st.drawing.cadAnnotations.push_back(an);
      st.drawing.cadAnnotationAttrs.push_back(base.makeAttr(layerRgb, plotStyleNamesByHandle));
      i = j;
      continue;
    }

    if (EqCiNorm(typ, "DIMENSION")) {
      EntityBase base;
      double px10 = NAN, py10 = NAN, px13 = NAN, py13 = NAN, px14 = NAN, py14 = NAN,
             px15 = NAN, py15 = NAN, px16 = NAN, py16 = NAN;
      uint64_t handle = 0;
      for (size_t k = i + 1; k < j; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        base.parse(c, v);
        if (c == 5 && nativeDimensions)
          std::from_chars(v.data(), v.data() + v.size(), handle, 16);
        if      (c == 10) ParseDouble(v, &px10);
        else if (c == 20) ParseDouble(v, &py10);
        else if (c == 13) ParseDouble(v, &px13);
        else if (c == 23) ParseDouble(v, &py13);
        else if (c == 14) ParseDouble(v, &px14);
        else if (c == 24) ParseDouble(v, &py14);
        else if (c == 15) ParseDouble(v, &px15);
        else if (c == 25) ParseDouble(v, &py15);
        else if (c == 16) ParseDouble(v, &px16);
        else if (c == 26) ParseDouble(v, &py16);
      }
      const auto at = base.makeAttr(layerRgb, plotStyleNamesByHandle);
      if (nativeDimensions) {
        const auto index = nativeDimensions->indexByHandle.find(handle);
        if (index != nativeDimensions->indexByHandle.end()) {
          const auto& drawing = nativeDimensions->source.drawing;
          st.drawing.cadAnnotations.push_back(dxf_dimension::InDrawingFrame(
              drawing.cadAnnotations[index->second], drawing.worldDocumentOriginX - st.drawing.worldDocumentOriginX,
              drawing.worldDocumentOriginY - st.drawing.worldDocumentOriginY));
          st.drawing.cadAnnotationAttrs.push_back(at);
          i = j;
          continue;
        }
      }
      auto finitePair = [](double x, double y) { return std::isfinite(x) && std::isfinite(y); };
      if (finitePair(px13, py13) && finitePair(px14, py14))
        appendSegXF(px13, py13, px14, py14, at);
      else if (finitePair(px10, py10) && finitePair(px15, py15))
        appendSegXF(px10, py10, px15, py15, at);
      else if (finitePair(px10, py10) && finitePair(px16, py16))
        appendSegXF(px10, py10, px16, py16, at);
      else if (finitePair(px10, py10) && finitePair(px13, py13))
        appendSegXF(px10, py10, px13, py13, at);
      else if (finitePair(px13, py13) && finitePair(px15, py15))
        appendSegXF(px13, py13, px15, py15, at);
      i = j;
      continue;
    }

    if (EqCiNorm(typ, "ACAD_TABLE")) {
      EntityBase base;
      double minx = 1e300, maxx = -1e300, miny = 1e300, maxy = -1e300;
      bool anyPt = false, haveX = false;
      double pendX = 0;
      for (size_t k = i + 1; k < j; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        base.parse(c, v);
        if (c == 10 || c == 11) {
          ParseDouble(v, &pendX);
          haveX = true;
        } else if ((c == 20 || c == 21) && haveX) {
          double yv = 0;
          if (ParseDouble(v, &yv)) {
            minx = std::min(minx, pendX); maxx = std::max(maxx, pendX);
            miny = std::min(miny, yv);   maxy = std::max(maxy, yv);
            anyPt = true;
          }
          haveX = false;
        }
      }
      const auto at = base.makeAttr(layerRgb, plotStyleNamesByHandle);
      if (anyPt && maxx > minx && maxy > miny && maxx - minx < 1e200 && maxy - miny < 1e200) {
        appendSegXF(minx, miny, maxx, miny, at);
        appendSegXF(maxx, miny, maxx, maxy, at);
        appendSegXF(maxx, maxy, minx, maxy, at);
        appendSegXF(minx, maxy, minx, miny, at);
      }
      i = j;
      continue;
    }

    if (typ == "HATCH") {
      EntityBase base;
      bool solid = false;
      std::string patName;
      double elev = 0.0;                        // group 30 of the header point
      ray3d::Vec3 normal{0.0, 0.0, 1.0};        // group 210, +Z when absent
      bool inHeader = true;                     // the header ends at the boundary count (91)
      for (size_t k = i + 1; k < j; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        base.parse(c, v);
        if      (c == 70) { int f = 0; if (ParseIntFlexible(v, &f)) solid = (f != 0); } // 70 = solid-fill flag
        else if (c ==  2) patName = Trim(v);
        else if (c == 91) inHeader = false;
        else if (inHeader && c == 30) ParseDouble(v, &elev);
        else if (inHeader && c == 210) ParseDouble(v, &normal.x);
        else if (inHeader && c == 220) ParseDouble(v, &normal.y);
        else if (inHeader && c == 230) ParseDouble(v, &normal.z);
      }
      if (!std::isfinite(elev))
        elev = 0.0;
      if (!std::isfinite(normal.x) || !std::isfinite(normal.y) || !std::isfinite(normal.z))
        normal = {0.0, 0.0, 1.0};
      const auto at = base.makeAttr(layerRgb, plotStyleNamesByHandle);
      // ADR-011: a SOLID-fill hatch becomes filled region(s); a pattern hatch keeps the boundary outline.
      if (solid || EqCiStr(patName, "SOLID"))
        appendHatchSolidFills(i + 1, j, at, elev, normal);
      else
        (void)hatchEmit(i + 1, j, at);
      i = j;
      continue;
    }

    if (typ == "INSERT") {
      EntityBase base;
      std::string blk;
      double ix = 0, iy = 0, iz = 0, sx = 1, sy = 1, sz = 1, rot = 0;
      double nx = 0, ny = 0, nz = 1;
      bool has41 = false, has42 = false, has43 = false;
      int hasAttribs = 0;
      for (size_t k = i + 1; k < j; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        base.parse(c, v);
        if      (c ==  2) blk = Trim(v);
        else if (c == 10) ParseDouble(v, &ix);
        else if (c == 20) ParseDouble(v, &iy);
        else if (c == 30) ParseDouble(v, &iz);
        else if (c == 41) { ParseDouble(v, &sx); has41 = true; }
        else if (c == 42) { ParseDouble(v, &sy); has42 = true; }
        else if (c == 43) { ParseDouble(v, &sz); has43 = true; }
        else if (c == 66) ParseIntFlexible(v, &hasAttribs);
        else if (c == 50) ParseDouble(v, &rot);
        else if (c == 210) ParseDouble(v, &nx);
        else if (c == 220) ParseDouble(v, &ny);
        else if (c == 230) ParseDouble(v, &nz);
      }
      if (!has41) sx = 1;
      if (!has42) sy = 1;
      if (!has43) sz = 1;
      const auto at = base.makeAttr(layerRgb, plotStyleNamesByHandle);

      if (!blockDefs || blk.empty() || insertDepth >= kMaxInsertDepth) {
        (*skippedUnknown)++;
        if (skipCounts)
          (*skipCounts)[typ]++;
        i = j;
        continue;
      }
      if (IsPaperSpaceBlockName(blk)) {
        (*skippedPaper)++;
        i = j;
        continue;
      }
      if (IsModelSpaceBlockName(blk)) {
        (*skippedUnknown)++;
        if (skipCounts)
          (*skipCounts)["INSERT *MODEL_SPACE"]++;
        i = j;
        continue;
      }

      std::pair<size_t, size_t> br = {0, 0};
      const auto itEx = blockDefs->find(blk);
      if (itEx != blockDefs->end())
        br = itEx->second;
      else {
        for (const auto& kv : *blockDefs) {
          if (EqCiStr(Trim(kv.first), Trim(blk))) {
            br = kv.second;
            break;
          }
        }
      }
      if (br.first >= br.second) {
        (*skippedUnknown)++;
        if (skipCounts)
          (*skipCounts)["INSERT ?"]++;
        i = j;
        continue;
      }

      if (preserveInsertRefs) {
        CadBlockRef ref;
        ref.defName = blk;
        ray3d::Vec3 worldInsert;
        if (!DxfOcsToWorld(ix, iy, iz, nx, ny, nz, &worldInsert) ||
            !DxfInsertRotationFromOcs(nx, ny, nz, rot * kDegToRad, &ref.xf)) {
          (*skippedUnknown)++;
          if (skipCounts)
            (*skipCounts)["INSERT (invalid extrusion)"]++;
          i = j;
          continue;
        }
        ref.xf.x = worldInsert.x - st.drawing.worldDocumentOriginX;
        ref.xf.y = worldInsert.y - st.drawing.worldDocumentOriginY;
        ref.xf.z = worldInsert.z;
        ref.xf.sx = static_cast<float>(sx);
        ref.xf.sy = static_cast<float>(sy);
        ref.xf.sz = static_cast<float>(sz);
        // The ATTRIBs that follow it up to SEQEND are its attribute values (issue #1732).
        CadBlockXform fileXf = ref.xf;
        fileXf.x = worldInsert.x;
        fileXf.y = worldInsert.y;
        while (hasAttribs != 0 && j < entEnd && t[j].code == 0 && EqCiNorm(t[j].value, "ATTRIB")) {
          size_t next = j + 1;
          CadBlockAttrValue value;
          ray3d::Vec3 at10, normal{0.0, 0.0, 1.0};
          double height = 0.0, rotDeg = 0.0;
          int flags = 0;
          bool embedded = false;  // the embedded MTEXT of a multiline one repeats these groups
          EntityBase attribBase;
          std::string style;
          for (; next < entEnd && t[next].code != 0; ++next) {
            const std::string& v = t[next].value;
            if (embedded)
              continue;
            attribBase.parse(t[next].code, v);
            switch (t[next].code) {
            case 101: embedded = true; break;
            case 7: style = Trim(v); break;
            case 70: ParseIntFlexible(v, &flags); break;
            case 1: value.value = DxfPercentCodesToPlain(v); break;
            case 2: value.tag = Trim(v); break;
            case 10: ParseDouble(v, &at10.x); break;
            case 20: ParseDouble(v, &at10.y); break;
            case 30: ParseDouble(v, &at10.z); break;
            case 40: ParseDouble(v, &height); break;
            case 50: ParseDouble(v, &rotDeg); break;
            case 210: ParseDouble(v, &normal.x); break;
            case 220: ParseDouble(v, &normal.y); break;
            case 230: ParseDouble(v, &normal.z); break;
            default: break;
            }
          }
          if (!value.tag.empty()) {
            std::string styleOut;
            bool italic = false;
            resolveStyle(style, &styleOut, &value.fontFamily, &italic);
            value.ownLook = true;
            value.invisible = (flags & 1) != 0;
            value.attrs = attribBase.makeAttr(layerRgb, plotStyleNamesByHandle);
            CadBlockAttrPlace(&value, fileXf, at10, normal, rotDeg * kDegToRad, height,
                              static_cast<double>(st.drawing.modelUnitsPerPlottedInch));
            ref.attributes.push_back(std::move(value));
          }
          j = next;
        }
        if (hasAttribs != 0 && j < entEnd && t[j].code == 0 && EqCiNorm(t[j].value, "SEQEND")) {
          do
            ++j;
          while (j < entEnd && t[j].code != 0);
        }
        st.drawing.cadBlockRefs.push_back(std::move(ref));
        st.drawing.cadBlockRefAttrs.push_back(at);
        i = j;
        continue;
      }

      const Affine2D ins = Affine2D::FromInsert(ix, iy, sx, sy, rot);
      const Affine2D nest = xf.compose(ins);
      ParseEntityRegion(t, br.first, br.second, st, layerRgb, plotStyleNamesByHandle, blockDefs, nest, insertDepth + 1, coordMagMax, skippedPaper,
                        skippedViewport, skippedUnknown, skipCounts, embeddedPointsLocal, textStyles,
                        degenerateExtrusionsOut);
      // Store the INSERT insertion point as a zero-length segment so snap can hit the exact
      // world coordinate — Civil 3D COGO points use INSERT entities whose center must be snap-able.
      appendSegXF(ix, iy, ix, iy, base.makeAttr(layerRgb, plotStyleNamesByHandle));
      i = j;
      continue;
    }

    if (EqCiNorm(typ, "ENDSEC") || EqCiNorm(typ, "SECTION") || EqCiNorm(typ, "ENDBLK"))
      break;

    if (EqCiNorm(typ, "VERTEX")) {
      i = j;
      continue;
    }

    if (EqCiNorm(typ, "BLOCK") || EqCiNorm(typ, "SEQEND")) {
      collectEntityRange(i, &j);
      i = j;
      continue;
    }

    (*skippedUnknown)++;
    if (skipCounts)
      (*skipCounts)[typ]++;
    i = j;
  }
}
bool BuildLayerRgbTable(const std::vector<DxfPair>& t, std::unordered_map<std::string, uint32_t>* layerRgb,
                        std::vector<std::string>& log) {
  layerRgb->clear();
  size_t i = 0;
  while (i < t.size()) {
    if (t[i].code != 0 || t[i].value != "LAYER") {
      ++i;
      continue;
    }
    size_t j = i + 1;
    while (j < t.size() && t[j].code != 0)
      ++j;

    bool foundSubclass = false;
    for (size_t k = i + 1; k < j; ++k) {
      if (t[k].code == 100 && t[k].value == "AcDbLayerTableRecord") {
        foundSubclass = true;
        break;
      }
    }
    if (!foundSubclass) {
      i = j;
      continue;
    }

    std::string name = "0";
    int c62 = 7;
    bool has420 = false;
    int rgb420 = 0;
    bool pastSubclass = false;
    for (size_t k = i + 1; k < j; ++k) {
      if (!pastSubclass) {
        if (t[k].code == 100 && t[k].value == "AcDbLayerTableRecord")
          pastSubclass = true;
        continue;
      }
      if (t[k].code == 2)
        name = t[k].value;
      else if (t[k].code == 62)
        ParseIntFlexible(t[k].value, &c62);
      else if (t[k].code == 420) {
        has420 = ParseIntFlexible(t[k].value, &rgb420);
      }
    }

    uint32_t packed = DxfRgbPackedFromAci(7);
    if (has420)
      packed = static_cast<uint32_t>(rgb420) & 0xFFFFFFu;
    else {
      const int aci = NormalizeAci(c62);
      if (aci != 256)
        packed = DxfRgbPackedFromAci(aci);
      else
        packed = DxfRgbPackedFromAci(7);
    }
    (*layerRgb)[name] = packed;
    i = j;
  }
  log.push_back("DXF layer table — " + std::to_string(layerRgb->size()) + " layer color(s).");
  return true;
}

// Build a map of STYLE-table records: style name → {font file, italic}. TEXT/MTEXT group 7 references
// these; the default style is "Standard". Font names are passed to the font registry, which substitutes
// SHX fonts (romans.shx, txt, …) with the closest TrueType.
void BuildTextStyleTable(const std::vector<DxfPair>& t, std::unordered_map<std::string, DxfTextStyle>* styles) {
  styles->clear();
  size_t i = 0;
  while (i < t.size()) {
    if (t[i].code != 0 || !EqCiNorm(t[i].value, "STYLE")) {
      ++i;
      continue;
    }
    size_t j = i + 1;
    while (j < t.size() && t[j].code != 0)
      ++j;
    std::string name, font;
    double oblique = 0;
    for (size_t k = i + 1; k < j; ++k) {
      if (t[k].code == 2) name = Trim(t[k].value);
      else if (t[k].code == 3) font = Trim(t[k].value);
      else if (t[k].code == 50) ParseDouble(t[k].value, &oblique);
    }
    if (!name.empty()) {
      DxfTextStyle s;
      s.font = font;
      s.italic = std::fabs(oblique) > 1e-6;
      (*styles)[name] = s;
    }
    i = j;
  }
}

// Register each imported DXF STYLE record as a live GoSurvey text style (REQ-044) so that editing the
// style later updates every TEXT/MTEXT that references it — completing the DXF STYLE-table round-trip that
// ADR-020 deferred. A style already present in the drawing is left as-is, except that an unset (empty) font
// is filled from the DXF, so a user/session-defined style is never clobbered. Name matching is exact: the
// imported entities link by the same DXF style name, so the reference always resolves to a real style.
void RegisterDxfTextStylesIntoDrawing(AppCommandState& st,
                                      const std::unordered_map<std::string, DxfTextStyle>& dxf) {
  TextStyles::EnsureStandard(st.drawing.textStyles);
  for (const auto& kv : dxf) {
    const std::string& name = kv.first;
    if (name.empty())
      continue;
    if (TextStyle* existing = TextStyles::Find(st.drawing.textStyles, name)) {
      if (existing->fontFamily.empty() && !kv.second.font.empty()) {
        existing->fontFamily = kv.second.font;
        existing->italic = kv.second.italic;
      }
      continue;
    }
    TextStyle s;
    s.name = name;
    s.fontFamily = kv.second.font;
    s.italic = kv.second.italic;
    st.drawing.textStyles.push_back(s);
  }
}

void ImportDxfBlockDefinitions(const std::vector<DxfPair>& t,
                               const std::unordered_map<std::string, std::pair<size_t, size_t>>& blockRanges,
                               AppCommandState& st, const std::unordered_map<std::string, uint32_t>& layerRgb,
                               const std::unordered_map<std::string, std::string>& plotStyleNamesByHandle,
                               const std::unordered_map<std::string, DxfTextStyle>& textStyles,
                               std::vector<std::string>& log) {
  uint64_t nextId = 1;
  for (const CadBlockDefinition& have : st.drawing.blockDefs)
    nextId = std::max(nextId, have.id + 1);
  const Affine2D identity{};
  size_t imported = 0;
  for (const auto& entry : blockRanges) {
    const std::string& name = entry.first;
    if (IsModelSpaceBlockName(name) || IsPaperSpaceBlockName(name))
      continue;
    if (std::any_of(st.drawing.blockDefs.begin(), st.drawing.blockDefs.end(), [&](const CadBlockDefinition& have) {
          return EqCiStr(have.name, name);
        }))
      continue;

    CadBlockDefinition def;
    def.id = nextId++;
    def.name = name;
    const size_t begin = entry.second.first;
    const size_t end = entry.second.second;
    for (size_t k = begin; k < end && t[k].code != 0; ++k) {
      double value = 0.0;
      if (!ParseDouble(t[k].value, &value))
        continue;
      if (t[k].code == 10) def.baseX = static_cast<float>(value);
      else if (t[k].code == 20) def.baseY = static_cast<float>(value);
      else if (t[k].code == 30) def.baseZ = static_cast<float>(value);
    }
    AppCommandState scratch;
    scratch.drawing.worldDocumentOriginX = 0.0;
    scratch.drawing.worldDocumentOriginY = 0.0;
    scratch.drawing.modelUnitsPerPlottedInch = st.drawing.modelUnitsPerPlottedInch;  // text heights in its plotted inches
    double mag = 0.0;
    int skPaper = 0, skVp = 0, skUnknown = 0, degenerate = 0;
    std::unordered_map<std::string, int> skipCounts;
    ParseEntityRegion(t, begin, end, scratch, layerRgb, plotStyleNamesByHandle, &blockRanges, identity, 0, &mag,
                      &skPaper, &skVp, &skUnknown, &skipCounts, nullptr, &textStyles, &degenerate,
                      /*preserveInsertRefs=*/true);
    // CadBlockContent has no filled-region collection. Count HATCH records directly from the
    // block's entity range so unsupported fills are reported even when a malformed or partial
    // boundary prevents the general entity parser from constructing a scratch filled region.
    for (size_t entity = begin; entity < end;) {
      if (t[entity].code != 0) {
        ++entity;
        continue;
      }
      const std::string type = Trim(t[entity].value);
      size_t next = entity + 1;
      while (next < end && t[next].code != 0)
        ++next;
      if (EqCiNorm(type, "HATCH")) {
        bool solid = false;
        for (size_t field = entity + 1; field < next; ++field) {
          if (t[field].code == 2 && EqCiStr(Trim(t[field].value), "SOLID"))
            solid = true;
          else if (t[field].code == 70) {
            int flags = 0;
            if (ParseIntFlexible(t[field].value, &flags) && flags != 0)
              solid = true;
          }
        }
        if (solid) {
          ++skUnknown;
          ++skipCounts["HATCH"];
        }
      }
      entity = next;
    }
    // CadBlockContent has no spline collection yet. The general parser can decode block SPLINEs
    // into scratch state, so account for them explicitly instead of silently dropping them.
    if (!scratch.drawing.cadSplines.empty()) {
      const int splineCount = static_cast<int>(scratch.drawing.cadSplines.size());
      skUnknown += splineCount;
      skipCounts["SPLINE"] += splineCount;
    }
    def.attrDefs = std::move(scratch.importedDxfAttrDefs);
    auto& content = def.content;
    content.userLinesFlat.assign(scratch.drawing.userLinesFlat.begin(), scratch.drawing.userLinesFlat.end());
    content.userLineAttrs = std::move(scratch.drawing.userLineAttrs);
    content.userCirclesCxCyZR.assign(scratch.drawing.userCirclesCxCyZR.begin(), scratch.drawing.userCirclesCxCyZR.end());
    content.userCircleAttrs = std::move(scratch.drawing.userCircleAttrs);
    content.userCircleNormals = std::move(scratch.drawing.userCircleNormals);
    content.userArcs = std::move(scratch.drawing.userArcs);
    content.userArcAttrs = std::move(scratch.drawing.userArcAttrs);
    content.userEllipses = std::move(scratch.drawing.userEllipses);
    content.userEllAttrs = std::move(scratch.drawing.userEllAttrs);
    content.userPolylineOffsets = std::move(scratch.drawing.userPolylineOffsets);
    content.userPolylineVerts = std::move(scratch.drawing.userPolylineVerts);
    content.userPolylineVertsBulge = std::move(scratch.drawing.userPolylineVertsBulge);
    content.userPolylineClosed = std::move(scratch.drawing.userPolylineClosed);
    content.userPolylineAttrs = std::move(scratch.drawing.userPolylineAttrs);
    content.cadAnnotations = std::move(scratch.drawing.cadAnnotations);
    content.cadAnnotationAttrs = std::move(scratch.drawing.cadAnnotationAttrs);
    for (size_t refIndex = 0; refIndex < scratch.drawing.cadBlockRefs.size(); ++refIndex) {
      const CadBlockRef& ref = scratch.drawing.cadBlockRefs[refIndex];
      CadBlockNested nested;
      nested.defName = ref.defName;
      nested.xf = ref.xf;
      if (refIndex < scratch.drawing.cadBlockRefAttrs.size())
        nested.attrs = scratch.drawing.cadBlockRefAttrs[refIndex];
      def.content.nested.push_back(std::move(nested));
    }
    if (skUnknown > 0 || degenerate > 0) {
      std::string skippedTypes;
      for (const auto& skipped : skipCounts) {
        if (!skippedTypes.empty()) skippedTypes += ", ";
        skippedTypes += skipped.first + " × " + std::to_string(skipped.second);
      }
      log.push_back("DXF import — block definition '" + name + "' skipped " + std::to_string(skUnknown) +
                    " unsupported entity/entities" +
                    (skippedTypes.empty() ? std::string{} : " (" + skippedTypes + ")") +
                    " and refused " + std::to_string(degenerate) + " malformed curve(s).");
    }
    CadBlockBakeBasePoint(&def);  // its content from its base, as the world walkers read it (issue #1732)
    st.drawing.blockDefs.push_back(std::move(def));
    ++imported;
  }
  if (imported > 0)
    log.push_back("DXF import — read " + std::to_string(imported) + " block definition(s) (REQ-113, issue #780).");
}

uint32_t AttrResolvedRgbPacked(const EntityAttributes& e,
                               const std::unordered_map<std::string, uint32_t>& layerRgbHint) {
  const std::string& c = e.color;
  uint32_t rgb = 0;
  if (c.empty() || c == "ByLayer") {
    auto it = layerRgbHint.find(e.layer);
    if (it != layerRgbHint.end())
      return it->second & 0xFFFFFFu;
    return DxfRgbPackedFromAci(7);
  }
  if (!c.empty() && c[0] == '#' && Hex7ToRgbPacked(c, &rgb))
    return rgb & 0xFFFFFFu;
  if (NamedColorToRgbPacked(c, &rgb))
    return rgb & 0xFFFFFFu;
  return DxfRgbPackedFromAci(7);
}

void BuildExportLayerRgbHint(const AppCommandState& st, std::unordered_map<std::string, uint32_t>* hint) {
  hint->clear();
  std::unordered_set<std::string> layers;
  const size_t nSeg = st.drawing.lineCount();
  for (size_t i = 0; i < nSeg && i < st.drawing.userLineAttrs.size(); ++i)
    layers.insert(st.drawing.userLineAttrs[i].layer.empty() ? std::string("0") : st.drawing.userLineAttrs[i].layer);
  const size_t nCirc = st.drawing.circleCount();
  for (size_t i = 0; i < nCirc && i < st.drawing.userCircleAttrs.size(); ++i)
    layers.insert(st.drawing.userCircleAttrs[i].layer.empty() ? std::string("0") : st.drawing.userCircleAttrs[i].layer);
  for (size_t i = 0; i < st.drawing.cadAnnotationAttrs.size(); ++i) {
    const EntityAttributes& at = st.drawing.cadAnnotationAttrs[i];
    layers.insert(at.layer.empty() ? std::string("0") : at.layer);
  }
  for (const CadBlockDefinition& def : st.drawing.blockDefs)
    for (const CadBlockNested& nested : def.content.nested)
      layers.insert(nested.attrs.layer.empty() ? std::string("0") : nested.attrs.layer);
  for (const SurveyPoint& p : st.drawing.surveyPoints)
    layers.insert(p.layer.empty() ? std::string("0") : p.layer);
  layers.insert("0");
  const uint32_t defw = DxfRgbPackedFromAci(7);
  for (const auto& lyr : layers)
    (*hint)[lyr] = defw;

  auto seedFromAttrs = [&](const EntityAttributes& at) {
    if (at.color.empty() || at.color == "ByLayer")
      return;
    uint32_t rgb = 0;
    if (!at.color.empty() && at.color[0] == '#' && Hex7ToRgbPacked(at.color, &rgb))
      (*hint)[at.layer.empty() ? std::string("0") : at.layer] = rgb & 0xFFFFFFu;
    else if (NamedColorToRgbPacked(at.color, &rgb))
      (*hint)[at.layer.empty() ? std::string("0") : at.layer] = rgb & 0xFFFFFFu;
  };

  for (size_t i = 0; i < nSeg && i < st.drawing.userLineAttrs.size(); ++i)
    seedFromAttrs(st.drawing.userLineAttrs[i]);
  for (size_t i = 0; i < nCirc && i < st.drawing.userCircleAttrs.size(); ++i)
    seedFromAttrs(st.drawing.userCircleAttrs[i]);
  for (size_t i = 0; i < st.drawing.cadAnnotationAttrs.size(); ++i)
    seedFromAttrs(st.drawing.cadAnnotationAttrs[i]);
  for (const CadBlockDefinition& def : st.drawing.blockDefs)
    for (const CadBlockNested& nested : def.content.nested)
      seedFromAttrs(nested.attrs);

  for (const CadLayerRow& row : st.drawing.drawingLayerTable) {
    if (row.name.empty())
      continue;
    uint32_t rgb = 0;
    if (!row.color.empty() && row.color[0] == '#' && Hex7ToRgbPacked(row.color, &rgb))
      (*hint)[row.name] = rgb & 0xFFFFFFu;
    else if (NamedColorToRgbPacked(row.color, &rgb))
      (*hint)[row.name] = rgb & 0xFFFFFFu;
  }
}

const CadLayerRow* FindLayerRowDxfExport(const AppCommandState& st, const std::string& name) {
  for (const auto& r : st.drawing.drawingLayerTable) {
    if (EqCiStr(r.name, name))
      return &r;
  }
  return nullptr;
}

std::string DxfExportEntityLtype6(const EntityAttributes& at) {
  const std::string c = CadCanonicalLinetypeNameForDxf(at.linetype);
  if (c.empty() || c == "ByLayer")
    return "BYLAYER";
  if (c == "ByBlock")
    return "BYBLOCK";
  return CadCanonicalLinetypeNameForDxf(at.linetype);
}

// Issue #768 / REQ-113: paper space on DXF import. Layouts come from the OBJECTS section's LAYOUT records
// (name, tab order, paper size and rotation); each paper-space entity (group 67, or inside a *Paper_Space
// block) lands on the layout named by its group 410, or the layout that owns its block. The entity itself
// is read by ParseEntityRegion into a scratch state at origin 0, so every number is already paper inches,
// then moved into the layout's own stores. Returns the number of paper entities read.
struct DxfLayoutRec {
  std::string name;
  int tab = 0;
  double w = 0.0, h = 0.0;
  int units = 0, rotation = 0;
};

int ImportDxfPaperSpace(const std::vector<DxfPair>& t, AppCommandState& st,
                        const std::unordered_map<std::string, uint32_t>& layerRgb,
                        const std::unordered_map<std::string, std::pair<size_t, size_t>>& blockDefs,
                        const std::unordered_map<std::string, DxfTextStyle>& textStyles, bool hasEntitiesSec,
                        size_t eb, size_t ee, std::vector<std::string>& log) {
  constexpr double kPiD = 3.14159265358979323846;
  const auto plotStyleNamesByHandle = BuildPlotStyleNamesByHandle(t);
  // --- layouts
  std::vector<DxfLayoutRec> recs;
  size_t ob = 0, oe = 0;
  if (FindSectionBounds(t, "OBJECTS", &ob, &oe)) {
    for (size_t i = ob; i < oe; ++i) {
      if (!(t[i].code == 0 && EqCiNorm(t[i].value, "LAYOUT")))
        continue;
      size_t j = i + 1;
      while (j < oe && t[j].code != 0)
        ++j;
      DxfLayoutRec r;
      bool inLayout = false;
      for (size_t k = i + 1; k < j; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        if (c == 100) {
          inLayout = (v == "AcDbLayout");
          continue;
        }
        if (inLayout) {
          if (c == 1)
            r.name = Trim(v);
          else if (c == 71)
            ParseIntFlexible(v, &r.tab);
        } else if (c == 44) {
          ParseDouble(v, &r.w);
        } else if (c == 45) {
          ParseDouble(v, &r.h);
        } else if (c == 72) {
          ParseIntFlexible(v, &r.units);
        } else if (c == 73) {
          ParseIntFlexible(v, &r.rotation);
        }
      }
      if (!r.name.empty() && !EqCiStr(r.name, "Model"))
        recs.push_back(r);
      i = j - 1;
    }
  }
  std::stable_sort(recs.begin(), recs.end(),
                   [](const DxfLayoutRec& a, const DxfLayoutRec& b) { return a.tab < b.tab; });

  std::vector<PaperLayout> layouts;
  for (const DxfLayoutRec& r : recs) {
    PaperLayout pl;
    pl.name = r.name;
    const double toIn = r.units == 0 ? 1.0 : (r.units == 1 ? 1.0 / 25.4 : 0.0);
    const double rw = r.w * toIn, rh = r.h * toIn;
    if (rw > 1.0 && rh > 1.0) {
      const bool rotated = (r.rotation & 1) != 0;
      const double sheetW = rotated ? rh : rw, sheetH = rotated ? rw : rh;
      pl.portraitWidthIn = static_cast<float>(std::min(sheetW, sheetH));
      pl.portraitHeightIn = static_cast<float>(std::max(sheetW, sheetH));
      pl.landscape = sheetW > sheetH;
      pl.presetIdx = -1;
      for (int pi = 0; pi < kPaperSizePresetCount; ++pi)
        if (std::fabs(kPaperSizePresets[pi].widthIn - pl.portraitWidthIn) < 0.02f &&
            std::fabs(kPaperSizePresets[pi].heightIn - pl.portraitHeightIn) < 0.02f)
          pl.presetIdx = pi;
    }
    layouts.push_back(std::move(pl));
  }

  // --- frozen-layer handles -> layer names
  std::unordered_map<std::string, std::string> layerNameByHandle;
  {
    size_t tb = 0, te = 0;
    if (FindSectionBounds(t, "TABLES", &tb, &te)) {
      for (size_t i = tb; i < te; ++i) {
        if (!(t[i].code == 0 && EqCiNorm(t[i].value, "LAYER")))
          continue;
        std::string handle, name;
        for (size_t k = i + 1; k < te && t[k].code != 0; ++k) {
          if (t[k].code == 5)
            handle = Trim(t[k].value);
          else if (t[k].code == 2)
            name = Trim(t[k].value);
        }
        if (!handle.empty() && !name.empty())
          layerNameByHandle[handle] = name;
      }
    }
  }

  // --- entity records
  struct Rec {
    size_t lo, hi;
    int layout;
  };
  std::vector<Rec> found;
  auto layoutByName = [&](const std::string& n) {
    for (size_t i = 0; i < layouts.size(); ++i)
      if (EqCiStr(layouts[i].name, n))
        return static_cast<int>(i);
    return -1;
  };
  auto ensureLayout = [&](size_t idx) {
    while (layouts.size() <= idx) {
      PaperLayout pl;
      pl.name = "Layout" + std::to_string(layouts.size() + 1);
      layouts.push_back(std::move(pl));
    }
  };
  // Splits [lo, hi) into entity records (a POLYLINE runs through its SEQEND).
  auto forEachRecord = [&](size_t lo, size_t hi, auto&& fn) {
    size_t i = lo;
    while (i < hi) {
      if (t[i].code != 0) {
        ++i;
        continue;
      }
      size_t j = i + 1;
      while (j < hi && t[j].code != 0)
        ++j;
      if (EqCiNorm(t[i].value, "POLYLINE")) {
        size_t k = j;
        while (k < hi && !(t[k].code == 0 && EqCiNorm(t[k].value, "SEQEND")))
          ++k;
        if (k < hi) {
          ++k;
          while (k < hi && t[k].code != 0)
            ++k;
          j = k;
        }
      }
      fn(i, j);
      i = j;
    }
  };
  if (hasEntitiesSec) {
    forEachRecord(eb, ee, [&](size_t lo, size_t hi) {
      if (!EntityRangeIsPaperSpace(t, lo + 1, hi))
        return;
      std::string layoutName;
      for (size_t k = lo + 1; k < hi; ++k)
        if (t[k].code == 410) {
          layoutName = Trim(t[k].value);
          break;
        }
      int idx = layoutName.empty() ? 0 : layoutByName(layoutName);
      if (idx < 0) {
        PaperLayout pl;
        pl.name = layoutName;
        layouts.push_back(std::move(pl));
        idx = static_cast<int>(layouts.size()) - 1;
      }
      ensureLayout(static_cast<size_t>(idx));
      found.push_back({lo, hi, idx});
    });
  }
  // Later layouts' entities live in their own *Paper_Space block: "" = layout 0, "N" = layout N + 1.
  for (const auto& kv : blockDefs) {
    if (!IsPaperSpaceBlockName(kv.first))
      continue;
    std::string lower = Trim(kv.first);
    for (char& ch : lower)
      ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    const std::string suffix = lower.substr(lower.find("*paper_space") + std::strlen("*paper_space"));
    size_t idx = 0;
    if (!suffix.empty()) {
      int n = 0;
      if (!ParseIntFlexible(suffix, &n) || n < 0)
        continue;
      idx = static_cast<size_t>(n) + 1;
    }
    forEachRecord(kv.second.first, kv.second.second, [&](size_t lo, size_t hi) {
      if (EqCiNorm(t[lo].value, "BLOCK") || EqCiNorm(t[lo].value, "ENDBLK"))
        return;
      ensureLayout(idx);  // only a block that holds entities makes a layout; an empty one is just the DXF skeleton
      found.push_back({lo, hi, static_cast<int>(idx)});
    });
  }
  if (layouts.empty())
    return 0;

  int nRead = 0;
  std::unordered_map<std::string, int> unsupportedPaperCounts;
  int malformedPaperCurves = 0;
  const Affine2D xfRoot{};
  const auto normalizeHandle = [](std::string handle) {
    std::transform(handle.begin(), handle.end(), handle.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return handle;
  };
  std::unordered_map<std::string, std::vector<Viewport::ClipVertex>> clipBoundaryByHandle;
  std::unordered_set<std::string> viewportClipHandles;
  for (const Rec& r : found) {
    const std::string type = Trim(t[r.lo].value);
    std::string handle;
    if (EqCiNorm(type, "VIEWPORT")) {
      for (size_t k = r.lo + 1; k < r.hi; ++k)
        if (t[k].code == 340)
          viewportClipHandles.insert(normalizeHandle(Trim(t[k].value)));
      continue;
    }
    if (!EqCiNorm(type, "LWPOLYLINE"))
      continue;
    std::vector<Viewport::ClipVertex> points;
    bool closed = false;
    for (size_t k = r.lo + 1; k < r.hi; ++k) {
      if (t[k].code == 5)
        handle = normalizeHandle(Trim(t[k].value));
      else if (t[k].code == 10) {
        double x = 0.0;
        if (ParseDouble(t[k].value, &x))
          points.push_back({static_cast<float>(x), 0.f, 0.f});
      } else if (t[k].code == 20 && !points.empty()) {
        double y = 0.0;
        if (ParseDouble(t[k].value, &y)) points.back().yIn = static_cast<float>(y);
      } else if (t[k].code == 42 && !points.empty()) {
        double bulge = 0.0;
        if (ParseDouble(t[k].value, &bulge)) points.back().bulge = static_cast<float>(bulge);
      } else if (t[k].code == 70) {
        int flags = 0;
        if (ParseIntFlexible(t[k].value, &flags)) closed = (flags & 1) != 0;
      }
    }
    if (!handle.empty() && closed && points.size() >= 2)
      clipBoundaryByHandle.emplace(std::move(handle), std::move(points));
  }
  for (const Rec& r : found) {
    PaperLayout& L = layouts[static_cast<size_t>(r.layout)];
    const std::string recordType = Trim(t[r.lo].value);
    std::string recordHandle;
    if (!EqCiNorm(recordType, "VIEWPORT")) {
      for (size_t k = r.lo + 1; k < r.hi; ++k)
        if (t[k].code == 5) { recordHandle = normalizeHandle(Trim(t[k].value)); break; }
      if (!recordHandle.empty() && viewportClipHandles.count(recordHandle) != 0)
        continue; // The invisible support polyline belongs to the VIEWPORT, not paper geometry.
    }
    if (EqCiNorm(t[r.lo].value, "VIEWPORT")) {
      Viewport vp;
      double cx = 0, cy = 0, w = 0, h = 0, vcx = 0, vcy = 0, vh = 0, dx = 0, dy = 0, dz = 1, twist = 0;
      int id = 0, flags = 32768, onOff = 1;
      std::string clipHandle;
      bool hasFlags = false;
      for (size_t k = r.lo + 1; k < r.hi; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        if (c == 10)
          ParseDouble(v, &cx);
        else if (c == 20)
          ParseDouble(v, &cy);
        else if (c == 40)
          ParseDouble(v, &w);
        else if (c == 41)
          ParseDouble(v, &h);
        else if (c == 68)
          ParseIntFlexible(v, &onOff);
        else if (c == 69)
          ParseIntFlexible(v, &id);
        else if (c == 340)
          clipHandle = normalizeHandle(Trim(v));
        else if (c == 12)
          ParseDouble(v, &vcx);
        else if (c == 22)
          ParseDouble(v, &vcy);
        else if (c == 16)
          ParseDouble(v, &dx);
        else if (c == 26)
          ParseDouble(v, &dy);
        else if (c == 36)
          ParseDouble(v, &dz);
        else if (c == 45)
          ParseDouble(v, &vh);
        else if (c == 51)
          ParseDouble(v, &twist);
        else if (c == 90) {
          ParseIntFlexible(v, &flags);
          hasFlags = true;
        } else if (c == 8)
          vp.layer = Trim(v);
        else if (c == 331) {
          const auto it = layerNameByHandle.find(Trim(v));
          if (it != layerNameByHandle.end())
            vp.frozenLayers.push_back(it->second);
        }
      }
      // AutoCAD's own sheet-spanning viewport is chrome, not a user viewport.
      if (id == 1 || (L.sheetWidthIn() > 1.f && w >= L.sheetWidthIn() * 0.99 && h >= L.sheetHeightIn() * 0.99))
        continue;
      vp.paperWIn = static_cast<float>(w);
      vp.paperHIn = static_cast<float>(h);
      vp.paperXIn = static_cast<float>(cx - w * 0.5);
      vp.paperYIn = static_cast<float>(cy - h * 0.5);
      if (h > 1e-6 && vh > 0.0)
        vp.scaleModelPerPaperIn = static_cast<float>(vh / h);
      vp.modelCenterX = vcx - st.drawing.worldDocumentOriginX;
      vp.modelCenterY = vcy - st.drawing.worldDocumentOriginY;
      vp.on = onOff != 0 && (!hasFlags || (flags & 32768) != 0);
      vp.locked = hasFlags && (flags & 16384) != 0;
      vp.hidePlot = hasFlags && (flags & 2048) != 0;
      const double len = std::sqrt(dx * dx + dy * dy + dz * dz);
      if (len > 1e-9) {
        vp.camElevationDeg = static_cast<float>(std::asin(std::clamp(dz / len, -1.0, 1.0)) * (180.0 / kPiD));
        vp.camAzimuthDeg = (std::fabs(dx) + std::fabs(dy) < 1e-9)
                               ? 0.f
                               : static_cast<float>(std::atan2(-dx, -dy) * (180.0 / kPiD));
      }
      vp.camRollDeg = static_cast<float>(twist * (180.0 / kPiD));
      if (const auto clip = clipBoundaryByHandle.find(clipHandle); clip != clipBoundaryByHandle.end())
        vp.clipBoundary = clip->second;
      L.viewports.push_back(std::move(vp));
      ++nRead;
      continue;
    }
    // Everything else: read it with the model-space reader, with the paper-space tags removed so the
    // reader does not skip it, into a scratch state at origin 0 and one unit per plotted inch.
    if (EqCiNorm(recordType, "ATTRIB") || EqCiNorm(recordType, "SEQEND"))
      continue;  // read with its INSERT
    size_t hi = r.hi;
    if (EqCiNorm(recordType, "INSERT"))
      while (hi < t.size() && t[hi].code == 0 && (EqCiNorm(t[hi].value, "ATTRIB") || EqCiNorm(t[hi].value, "SEQEND"))) {
        const bool last = EqCiNorm(t[hi].value, "SEQEND");
        do
          ++hi;
        while (hi < t.size() && t[hi].code != 0);
        if (last)
          break;
      }
    std::vector<DxfPair> sub;
    sub.reserve(hi - r.lo);
    for (size_t k = r.lo; k < hi; ++k)
      if (!(t[k].code == 67 || t[k].code == 410))
        sub.push_back(t[k]);
    AppCommandState scratch;
    scratch.drawing.worldDocumentOriginX = 0.0;
    scratch.drawing.worldDocumentOriginY = 0.0;
    scratch.drawing.modelUnitsPerPlottedInch = 1.f;
    double mag = 0;
    int skPaper = 0, skVp = 0, skUnknown = 0, degenerate = 0;
    std::unordered_map<std::string, int> skipCounts;
    ParseEntityRegion(sub, 0, sub.size(), scratch, layerRgb, plotStyleNamesByHandle, &blockDefs, xfRoot, 0, &mag, &skPaper, &skVp,
                      &skUnknown, &skipCounts, nullptr, &textStyles, &degenerate, /*preserveInsertRefs=*/true);
    for (const auto& skipped : skipCounts)
      unsupportedPaperCounts[skipped.first] += skipped.second;
    malformedPaperCurves += degenerate;
    for (CadAnnotation& an : scratch.drawing.cadAnnotations) {
      CadAnnotationFlattenToPlan(an);  // a sheet is flat (issue #1700)
      // A sheet TEXT keeps its top-left; the file has its baseline (paper inches: 1 unit per inch).
      CadPaperTextBaselineShift(an, CadAnnotationHeightWorld(an, 1.f), true);
    }
    AppendScratchToPaperLayout(L, scratch);
    for (size_t refIndex = 0; refIndex < scratch.drawing.cadBlockRefs.size(); ++refIndex) {
      CadBlockRef& ref = scratch.drawing.cadBlockRefs[refIndex];
      for (CadBlockAttrValue& value : ref.attributes)  // the definitions' text heights are at the drawing's scale
        value.height /= std::max(st.drawing.modelUnitsPerPlottedInch, 1.e-6f);
      L.paperBlockRefs.push_back(ref);
      if (refIndex < scratch.drawing.cadBlockRefAttrs.size())
        L.paperBlockRefAttrs.push_back(scratch.drawing.cadBlockRefAttrs[refIndex]);
      else
        L.paperBlockRefAttrs.emplace_back();
    }
    ++nRead;
  }
  for (const auto& skipped : unsupportedPaperCounts)
    log.push_back("DXF import — skipped paper-space \"" + skipped.first + "\" × " +
                  std::to_string(skipped.second) + ".");
  if (malformedPaperCurves > 0)
    log.push_back("DXF import — refused " + std::to_string(malformedPaperCurves) +
                  " malformed paper-space ARC/CIRCLE record(s) (zero-length extrusion).");
  st.drawing.paperLayouts = std::move(layouts);
  log.push_back("DXF import — " + std::to_string(st.drawing.paperLayouts.size()) + " paper layout(s), " +
                std::to_string(nRead) + " paper-space entit" + (nRead == 1 ? "y" : "ies") + " (REQ-113).");
  return nRead;
}

// REQ-113 acceptance (15): activate the layout named by the HEADER's $CTAB. A missing or unknown name
// (or "Model") activates model space, so a stale index from the previous drawing never survives.
void ActivateDxfCurrentTab(const std::vector<DxfPair>& t, AppCommandState& st) {
  std::string ctab;
  size_t hb = 0, he = 0;
  if (FindSectionBounds(t, "HEADER", &hb, &he)) {
    for (size_t i = hb; i + 1 < he; ++i) {
      if (t[i].code != 9 || t[i].value != "$CTAB")
        continue;
      for (size_t k = i + 1; k < he && t[k].code != 9; ++k)
        if (t[k].code == 1) {
          ctab = Trim(t[k].value);
          break;
        }
      break;
    }
  }
  int active = kModelSpaceIndex;
  for (size_t i = 0; i < st.drawing.paperLayouts.size(); ++i)
    if (!ctab.empty() && !EqCiStr(ctab, "Model") && EqCiStr(st.drawing.paperLayouts[i].name, ctab))
      active = static_cast<int>(i);
  st.activeSpaceIndex = active;
  st.lastPaperLayoutIndex = std::max(0, active);
}

bool ImportDxfFile_Impl(AppCommandState& st, const char* pathUtf8, std::vector<std::string>& log,
                        const NativeDxfDimensions* nativeDimensions = nullptr) {
  if (!pathUtf8 || pathUtf8[0] == '\0') {
    log.push_back("DXF import — no path.");
    return false;
  }
  std::vector<DxfPair> pairs;
  std::string err;
  const std::filesystem::path p = std::filesystem::u8path(pathUtf8);
  if (!LoadDxfPairs(p, &pairs, &err)) {
    log.push_back(err);
    return false;
  }

  std::unordered_map<std::string, uint32_t> layerRgb;
  BuildLayerRgbTable(pairs, &layerRgb, log);
  const auto plotStyleNamesByHandle = BuildPlotStyleNamesByHandle(pairs);

  std::unordered_map<std::string, std::pair<size_t, size_t>> blockDefs;
  CollectBlockDefinitions(pairs, &blockDefs);

  std::unordered_map<std::string, DxfTextStyle> textStyles;
  BuildTextStyleTable(pairs, &textStyles);
  RegisterDxfTextStylesIntoDrawing(st, textStyles);  // REQ-044: imported STYLEs become live text styles

  size_t eb = 0, ee = 0;
  const bool hasEntitiesSec = FindSectionBounds(pairs, "ENTITIES", &eb, &ee);
  size_t mb = 0, me = 0;
  const bool hasModelSpace = FindModelSpaceEntityRange(pairs, &mb, &me);

  if (!hasEntitiesSec && !hasModelSpace) {
    log.push_back(
        "DXF import — no ENTITIES section and no *MODEL_SPACE block found. Save as ASCII DXF (not Binary) from AutoCAD.");
    return false;
  }

  // Import replaces the CAD drawing, but KEEPS survey points already in the session (e.g. CSV-imported)
  // so the two orders — points-then-DXF and DXF-then-points — behave the same. Points embedded in the
  // DXF are reconstructed below and merged with the existing ones (ID conflicts resolved via a prompt).
  const double oldOriginX = st.drawing.worldDocumentOriginX;
  const double oldOriginY = st.drawing.worldDocumentOriginY;
  ResetCadToolStateToIdle(st);
  ClearCadGeometry(st);  // zeroes the document origin and drops all annotations (incl. survey labels)
  ImportDxfBlockDefinitions(pairs, blockDefs, st, layerRgb, plotStyleNamesByHandle, textStyles, log);
  ApplyDxfLayerPlotStyles(pairs, plotStyleNamesByHandle, st);
  st.selectedSurveyPointIndices.clear();
  const bool hadExistingPoints = !st.drawing.surveyPoints.empty();
  if (hadExistingPoints) {
    // The points are still in the OLD local frame but the origin is now 0; move them to world space so the
    // origin established below rebases them with the new geometry. Their label links were just cleared, so
    // reset each so EnsureSurveyPointLabelMtext rebuilds fresh labels.
    if (oldOriginX != 0.0 || oldOriginY != 0.0)
      CadCoord::ShiftAllStorageBy(st, oldOriginX, oldOriginY);
    for (SurveyPoint& p : st.drawing.surveyPoints)
      p.labelMtextAnnId = 0;
  }

  // Parse HEADER $EXTMIN/$EXTMAX to set the world origin before entity parsing.
  // This lets appendSegXF subtract a near-zero offset before the double→float cast,
  // preserving sub-unit precision for state-plane coordinates (Civil 3D, etc.).
  {
    size_t hb = 0, he = 0;
    if (FindSectionBounds(pairs, "HEADER", &hb, &he)) {
      double minX = 0, minY = 0, maxX = 0, maxY = 0;
      bool gotMin = false, gotMax = false;
      for (size_t k = hb; k < he; ++k) {
        if (pairs[k].code != 9)
          continue;
        const bool isMin = (pairs[k].value == "$EXTMIN");
        const bool isMax = (pairs[k].value == "$EXTMAX");
        if (!isMin && !isMax)
          continue;
        double vx = 0, vy = 0;
        bool hx = false, hy = false;
        for (size_t kk = k + 1; kk < he && pairs[kk].code != 9; ++kk) {
          if (pairs[kk].code == 10) { ParseDouble(pairs[kk].value, &vx); hx = true; }
          else if (pairs[kk].code == 20) { ParseDouble(pairs[kk].value, &vy); hy = true; }
        }
        if (hx && hy) {
          if (isMin) { minX = vx; minY = vy; gotMin = true; }
          else       { maxX = vx; maxY = vy; gotMax = true; }
        }
      }
      // Drawing unit (REQ-022): adopt $INSUNITS as a relabel only — never scale
      // coordinates, so the import stays 1:1 (REQ-002). Only the offered codes are
      // accepted; anything else leaves the current unit unchanged.
      for (size_t k = hb; k < he; ++k) {
        if (pairs[k].code != 9 || pairs[k].value != "$INSUNITS")
          continue;
        for (size_t kk = k + 1; kk < he && pairs[kk].code != 9; ++kk) {
          if (pairs[kk].code == 70) {
            int u = 0;
            if (ParseIntFlexible(pairs[kk].value, &u) && CadDrawingInsUnitsOffered(u))
              st.drawing.drawingInsUnits = u;
            break;
          }
        }
        break;
      }

      // Only trust HEADER extents if min and max are in the same coordinate system.
      // Civil 3D sometimes writes $EXTMIN in local/paper space and $EXTMAX in state-plane
      // (or vice-versa), producing a span of millions of feet. A span > 1e6 ft (~190 miles)
      // signals a mixed-system HEADER — ignore it and fall back to entity scanning below.
      const double spanX = gotMin && gotMax ? std::fabs(maxX - minX) : 0.0;
      const double spanY = gotMin && gotMax ? std::fabs(maxY - minY) : 0.0;
      const bool headerSane = std::max(spanX, spanY) < 1e6;
      // Only rebase when the coordinates are actually large enough to need it (#94).
      //
      // `internal document payload` load has always been gated this way — `MaybeRebaseLargeCoordinates` fires only above
      // `kLargeCoordinateRebaseThreshold`. DXF import was not, and rebased on EVERY import, so a
      // drawing spanning 150 units had its origin moved to the extents centre and every stored
      // float re-rounded — buying no precision whatsoever, since local storage only helps when the
      // world coordinates are large. That re-rounding is what walked the drawing ~2e-6 further on
      // every export/import cycle, monotonically, with no convergence (#94).
      //
      // The magnitude test reads the HEADER extents rather than the geometry, because at this point
      // no geometry has been parsed — the origin has to be established before `appendSegXF` casts
      // anything to float, which is the entire reason this block runs first.
      const double headerMag =
          std::max({std::fabs(minX), std::fabs(maxX), std::fabs(minY), std::fabs(maxY)});
      if (headerSane && headerMag >= CadCoord::kLargeCoordinateRebaseThreshold) {
        // ApplyDocumentOriginRebase (rather than a blind assignment) so any survey points kept from the
        // session are shifted into the new origin's local frame instead of being left in the old one.
        if (gotMin && gotMax && (spanX > 0.0 || spanY > 0.0)) {
          CadCoord::ApplyDocumentOriginRebase(st, 0.5 * (minX + maxX), 0.5 * (minY + maxY), &log);
        } else if (gotMin) {
          CadCoord::ApplyDocumentOriginRebase(st, minX, minY, &log);
        }
      }
    }
  }

  // If HEADER gave no usable origin, scan entity coordinates for the first large-magnitude
  // value to use as the world origin (avoids float precision loss for state-plane coordinates).
  if (st.drawing.worldDocumentOriginX == 0.0 && st.drawing.worldDocumentOriginY == 0.0) {
    double candX = 0.0, candY = 0.0;
    auto prescanEntities = [&](size_t a, size_t b) {
      bool gotX = false, gotY = false;
      for (size_t k = a; k < b; ++k) {
        if (!gotX && pairs[k].code == 10) {
          double v = 0;
          if (ParseDouble(pairs[k].value, &v) && std::fabs(v) > 10000.0) {
            candX = v; gotX = true;
          }
        }
        if (!gotY && pairs[k].code == 20) {
          double v = 0;
          if (ParseDouble(pairs[k].value, &v) && std::fabs(v) > 10000.0) {
            candY = v; gotY = true;
          }
        }
        if (gotX && gotY) break;
      }
    };
    if (hasEntitiesSec) prescanEntities(eb, ee);
    else if (hasModelSpace) prescanEntities(mb, me);
    // Rebase (not assign) so kept survey points shift into the new local frame.
    if (candX != 0.0 || candY != 0.0)
      CadCoord::ApplyDocumentOriginRebase(st, candX, candY, &log);
  }

  double coordMagMax = 0;
  int skippedPaper = 0;
  int skippedViewport = 0;
  int skipped = 0;
  // Curves whose group 210 is a zero-length vector (REQ-312). A malformed file: the extrusion names
  // no plane, so there is no frame to read the entity's coordinates in. Refused and counted rather
  // than quietly taken as flat, which would place the curve somewhere it is not (REQ-201).
  int degenerateExtrusions = 0;
  std::unordered_map<std::string, int> skipHist;
  std::vector<SurveyPoint> embeddedPoints;  // GOSURVEY XDATA points, local coords (rel. parse-time origin)
  const Affine2D xfRoot{};
  if (hasEntitiesSec)
    ParseEntityRegion(pairs, eb, ee, st, layerRgb, plotStyleNamesByHandle, &blockDefs, xfRoot, 0, &coordMagMax, &skippedPaper,
                      &skippedViewport, &skipped, &skipHist, &embeddedPoints, &textStyles,
                      &degenerateExtrusions, /*preserveInsertRefs=*/true, nativeDimensions, /*restoreExportedDimensions=*/true);

  // Polylines count as geometry. Before they had a sink of their own, a file holding nothing but
  // polylines still filled userLinesFlat; now it does not, and without this a polyline-only DXF
  // would be judged empty and read a SECOND time out of the *MODEL_SPACE block — duplicating it.
  // Arcs and ellipses count as geometry too, and must be listed here for the same reason polylines
  // were: until #63 they always landed in `userLinesFlat` as tessellation, so this test could not
  // see them and did not need to. Now that they have stores of their own, a DXF holding nothing but
  // arcs would otherwise be judged empty and read a SECOND time from the *MODEL_SPACE block —
  // duplicating every entity in it.
  const bool noDimensions = std::none_of(st.drawing.cadAnnotations.begin(), st.drawing.cadAnnotations.end(),
                                         CadAnnotationIsDimension);
  const bool noGeom = noDimensions && st.drawing.userLinesFlat.empty() && st.drawing.userCirclesCxCyZR.empty() &&
                      st.drawing.userPolylineOffsets.empty() && st.drawing.userArcs.empty() && st.drawing.userEllipses.empty() &&
                      st.drawing.cadSplines.empty() && st.drawing.cadPoints.empty();
  if ((!hasEntitiesSec || noGeom) && hasModelSpace) {
    if (!hasEntitiesSec)
      log.push_back("DXF import — ENTITIES section missing; reading geometry from *MODEL_SPACE block.");
    else if (noGeom)
      log.push_back("DXF import — ENTITIES empty after model-space filter; reading geometry from *MODEL_SPACE block.");
    ParseEntityRegion(pairs, mb, me, st, layerRgb, plotStyleNamesByHandle, &blockDefs, xfRoot, 0, &coordMagMax, &skippedPaper,
                      &skippedViewport, &skipped, &skipHist, &embeddedPoints, &textStyles,
                      &degenerateExtrusions, /*preserveInsertRefs=*/true, nativeDimensions, /*restoreExportedDimensions=*/true);
  }

  const size_t nLines = st.drawing.lineCount();
  const size_t nCirc = st.drawing.circleCount();
  const size_t nPoly = st.drawing.userPolylineOffsets.empty() ? 0 : st.drawing.userPolylineOffsets.size() - 1;
  std::ostringstream os;
  os << "DXF import — " << nLines << " line segment(s), " << nCirc << " circle(s), " << nPoly
     << " polyline(s).";
  log.push_back(os.str());
  if (ImportDxfPaperSpace(pairs, st, layerRgb, blockDefs, textStyles, hasEntitiesSec, eb, ee, log) > 0)
    skippedPaper = 0;  // read onto their layouts instead (issue #768)
  ActivateDxfCurrentTab(pairs, st);
  if (skippedPaper > 0)
    log.push_back("DXF import — skipped " + std::to_string(skippedPaper) +
                  " paper-space-only ENTITIES (group 67); layouts/title blocks not imported.");
  if (skippedViewport > 0)
    log.push_back("DXF import — skipped " + std::to_string(skippedViewport) + " VIEWPORT record(s).");
  if (degenerateExtrusions > 0)
    log.push_back("DXF import — refused " + std::to_string(degenerateExtrusions) +
                  " ARC/CIRCLE record(s) whose group 210 extrusion is a zero-length vector.");
  if (skipped > 0) {
    log.push_back("DXF import — skipped " + std::to_string(skipped) + " unsupported ENTITIES record(s).");
    int printed = 0;
    for (const auto& kv : skipHist) {
      if (printed >= 8)
        break;
      log.push_back("  skipped \"" + kv.first + "\" × " + std::to_string(kv.second));
      ++printed;
    }
  }
  // Merge the DXF's embedded survey points with the session's existing ones. Embedded coords are local
  // (relative to the current/parse origin). Non-colliding IDs are added now so the rebase below shifts and
  // labels them with the rest; colliding IDs are converted to world coords and deferred to the conflict
  // modal (overwrite vs. offset). With no pre-existing points there are no conflicts — all just import.
  std::vector<SurveyPoint> embeddedConflictsWorld;
  {
    auto idInUse = [&](int id) {
      for (const SurveyPoint& p : st.drawing.surveyPoints)
        if (p.id == id)
          return true;
      return false;
    };
    for (SurveyPoint& sp : embeddedPoints) {
      if (hadExistingPoints && idInUse(sp.id)) {
        SurveyPoint w = sp;
        w.easting = sp.easting + st.drawing.worldDocumentOriginX;
        w.northing = sp.northing + st.drawing.worldDocumentOriginY;
        embeddedConflictsWorld.push_back(w);
      } else {
        sp.labelMtextAnnId = 0;
        st.drawing.surveyPoints.push_back(sp);
      }
    }
  }

  // #94: was an UNCONDITIONAL RebaseDrawingToLocalOrigin. `MaybeRebaseLargeCoordinates`
  // is the same call behind `internal document payload` load's two guards — it no-ops when the origin is already set (the
  // large-coordinate case, where the header block above just established it) and no-ops below
  // `kLargeCoordinateRebaseThreshold` (the small-drawing case, which is #94). So the composition is:
  //   small drawing            -> header skipped, this skips  -> origin stays (0,0), nothing re-rounds
  //   large, sane header       -> header fires, this no-ops   -> exactly one rebase
  //   large, missing/bad header-> header skipped, this fires  -> exactly one rebase
  CadCoord::MaybeRebaseLargeCoordinates(st, &log);
  {
    double rawMnX = 0., rawMxX = 0., rawMnY = 0., rawMxY = 0.;
    if (ComputeWorldExtents(st, &rawMnX, &rawMxX, &rawMnY, &rawMxY)) {
      char buf[256];
      std::snprintf(buf, sizeof(buf),
                    "DXF import — full local bbox: X %.6g..%.6g (span %.6g), Y %.6g..%.6g (span %.6g).", rawMnX,
                    rawMxX, rawMxX - rawMnX, rawMnY, rawMxY, rawMxY - rawMnY);
      log.push_back(buf);
    }
    double mnX = 0., mxX = 0., mnY = 0., mxY = 0.;
    int skipped = 0;
    if (ComputeRobustWorldExtents(st, &mnX, &mxX, &mnY, &mxY, &skipped)) {
      char buf[256];
      std::snprintf(
          buf, sizeof(buf),
          "DXF import — robust local bbox: X %.6g..%.6g (span %.6g), Y %.6g..%.6g (span %.6g), skipped=%d outlier(s).",
          mnX, mxX, mxX - mnX, mnY, mxY, mxY - mnY, skipped);
      log.push_back(buf);
    }
  }
  const int fbW = std::max(st.viewportLastFbW, 1);
  const int fbH = std::max(st.viewportLastFbH, 1);
  const float aspect = static_cast<float>(fbW) / static_cast<float>(fbH);
  if (CadCoord::FitViewportToDrawing(st, aspect, fbW, fbH)) {
    char buf[256];
    std::snprintf(buf, sizeof(buf),
                  "DXF import — zoom extents applied (pan=%.6g,%.6g zoom=%.6g fb=%dx%d).", st.viewportPanX,
                  st.viewportPanY, static_cast<double>(st.viewportZoom), fbW, fbH);
    log.push_back(buf);
  } else
    st.pendingZoomExtents = true;
  // REQ-023: regenerate the linked label for each reconstructed survey point
  // (their exported label MTEXTs were skipped above to avoid duplicates).
  for (size_t spi = 0; spi < st.drawing.surveyPoints.size(); ++spi)
    EnsureSurveyPointLabelMtext(st, spi, nullptr);

  // Embedded points whose IDs collide with existing session points were deferred; ask the user how to
  // reconcile them (overwrite the existing rows, or offset the imported IDs).
  if (!embeddedConflictsWorld.empty()) {
    int maxId = 0;
    for (const SurveyPoint& p : st.drawing.surveyPoints)
      maxId = std::max(maxId, p.id);
    st.pendingDxfConflictPoints = std::move(embeddedConflictsWorld);
    st.dxfPointConflictOffset = std::max(maxId, 1);  // default offset clears the existing range
    st.dxfPointConflictModalOpen = true;
    st.dxfPointConflictModalOpenRequested = true;
    log.push_back("DXF import — " + std::to_string(st.pendingDxfConflictPoints.size()) +
                  " imported survey point ID(s) conflict with existing points; choose overwrite or offset.");
  }

  BumpCadGpuCache(st);
  return true;
}

// REQ-113 / issue #765: paper-space entities. One block record + BLOCK per layout (the first reuses
// the fixed *Paper_Space pair); every entity is owned by its layout's block record (group 330) and tagged
// group 67 = 1 and group 410 = the layout name. AutoCAD needs 410 to put an entity on the right sheet
// (measured: without it every paper entity landed on the first layout). LibreDWG's DXF reader rejects
// 410 on entities, which does not matter here: the app reads DXF with DxfIo's own parser.
std::string DxfPaperBlockName(size_t layoutIdx) {
  return layoutIdx == 0 ? std::string("*Paper_Space") : "*Paper_Space" + std::to_string(layoutIdx - 1);
}

bool DxfBlockXformIsFinite(const CadBlockXform& xf) {
  return std::isfinite(xf.x) && std::isfinite(xf.y) && std::isfinite(xf.z) && std::isfinite(xf.sx) &&
         std::isfinite(xf.sy) && std::isfinite(xf.sz) && std::isfinite(xf.rotX) && std::isfinite(xf.rotY) &&
         std::isfinite(xf.rotZ);
}

// Entities a layout writes. Counted by the same rule the writer uses, so the HANDSEED and the writer
// cannot drift apart (a degenerate polyline is counted but not written: a gap in handles is legal).
uint64_t DxfPaperLayoutEntityCount(const PaperLayout& L) {
  const size_t nPoly = L.paperPolyOffsets.size() > 0 ? L.paperPolyOffsets.size() - 1 : 0;
  // Issue #768: a fill is a HATCH; a multileader is written as its leader LINE segments plus its label.
  uint64_t nLeaderParts = 0;
  for (const CadMultileader& ml : L.paperMultileaders) {
    nLeaderParts += ml.pathXyz.size() / 3 + 1;
    for (const std::vector<float>& branch : ml.extraLeaderPaths)
      nLeaderParts += branch.size() / 3;
  }
  // A table is written as its outline and dividers (LINEs) plus one text per cell.
  for (const CadTable& tb : L.paperTables)
    nLeaderParts += 4 + static_cast<uint64_t>(std::max(tb.cols - 1, 0) + std::max(CadTableRowCount(tb) - 1, 0)) +
                    tb.cells.size();
  return L.paperLines.size() / 6 + L.paperCircles.size() / 3 + L.paperArcs.size() + L.paperEllipses.size() +
         nPoly + L.paperTexts.size() + L.viewports.size() +
         static_cast<uint64_t>(std::count_if(L.viewports.begin(), L.viewports.end(),
             [](const Viewport& vp) { return vp.clipBoundary.size() >= 3; })) +
         L.paperFilledRegions.size() + nLeaderParts + L.paperBlockRefs.size() +
         L.paperPoints.size() + L.paperSplines.size();
}

std::string DxfHex(uint64_t v) {
  char b[24];
  std::snprintf(b, sizeof(b), "%llX", static_cast<unsigned long long>(v));
  return b;
}

// Inserts groups 67 and 410 right after the AcDbEntity subclass marker, where AutoCAD writes them.
void DxfTagPaperSpace(std::vector<DxfOutPair>* v, const std::string& layoutName) {
  for (size_t i = 0; i < v->size(); ++i) {
    if ((*v)[i].code == 100 && (*v)[i].value == "AcDbEntity") {
      v->insert(v->begin() + static_cast<std::ptrdiff_t>(i + 1),
                {DxfOutPair{67, "1"}, DxfOutPair{410, layoutName}});
      return;
    }
  }
}

// Appends one layout's paper-space entities (REQ-113). Coordinates are paper inches and are written as
// they are: no document-origin shift, because a sheet is not in the drawing's coordinate system.
// Entity properties and paper-space ownership tags follow the same rules for primitives and INSERTs.
void DxfAppendPaperLayoutEntities(const AppCommandState& st, const PaperLayout& L, const std::string& ownerHex,
                                  const std::unordered_map<std::string, uint32_t>& layerRgbHint,
                                  const std::unordered_map<std::string, std::string>& layerHandleHex,
                                  const std::unordered_set<std::string>& blockNames,
                                  uint64_t* nextHandle, std::vector<DxfOutPair>* out, size_t* nWritten,
                                  size_t* nBlockRefsSkipped, bool textFromTop = true) {
  constexpr double kPiD = 3.14159265358979323846;
  auto num = [](double v) { return std::to_string(v); };
  struct Common {
    std::string layer, ltype, aci, trueColor, lw, tr;
    bool hasTr = false;
  };
  auto commonOf = [&](const EntityAttributes& at) {
    Common c;
    c.layer = at.layer.empty() ? std::string("0") : at.layer;
    c.ltype = DxfExportEntityLtype6(at);
    c.aci = std::to_string(DxfNearestAciFromRgbPacked(AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu));
    uint32_t explicitRgb = 0;
    if (!at.color.empty() && at.color[0] == '#' && Hex7ToRgbPacked(at.color, &explicitRgb))
      c.trueColor = std::to_string(explicitRgb & 0xFFFFFFu);
    else if (NamedColorToRgbPacked(at.color, &explicitRgb))
      c.trueColor = std::to_string(explicitRgb & 0xFFFFFFu);
    c.lw = at.lineweightMm < 0.f ? std::string("-1") : std::to_string(CadDxfLineweightEnum370FromMm(at.lineweightMm));
    int pack = 0;
    if (DxfTransparency440(EffectiveEntityTransparency01(at, FindLayerRowDxfExport(st, c.layer)), &pack)) {
      c.hasTr = true;
      c.tr = std::to_string(pack);
    }
    return c;
  };
  // Starts an entity: type, handle, owner, AcDbEntity, 67/410, layer, linetype, colour, lineweight.
  auto begin = [&](std::vector<DxfOutPair>& v, const char* type, const Common& c) {
    v.push_back({0, type});
    v.push_back({5, DxfHex((*nextHandle)++)});
    v.push_back({330, ownerHex});
    v.push_back({100, "AcDbEntity"});
    v.push_back({67, "1"});
    v.push_back({410, L.name});
    v.push_back({8, c.layer});
    v.push_back({6, c.ltype});
    v.push_back({62, c.aci});
    if (!c.trueColor.empty())
      v.push_back({420, c.trueColor});
    v.push_back({370, c.lw});
    if (c.hasTr)
      v.push_back({440, c.tr});
  };
  auto flat = [](std::vector<DxfOutPair>& v) {
    v.push_back({210, "0.0"});
    v.push_back({220, "0.0"});
    v.push_back({230, "1.0"});
  };
  auto attrAt = [](const std::vector<EntityAttributes>& a, size_t i) {
    return i < a.size() ? a[i] : EntityAttributes{};
  };
  auto flush = [&](const std::vector<DxfOutPair>& v) {
    out->insert(out->end(), v.begin(), v.end());
    ++*nWritten;
  };
  auto oneLine = [](std::string t) {
    for (char& ch : t)
      if (ch == '\r' || ch == '\n')
        ch = ' ';
    return t;
  };

  for (size_t i = 0; i + 5 < L.paperLines.size(); i += 6) {
    std::vector<DxfOutPair> v;
    begin(v, "LINE", commonOf(attrAt(L.paperLineAttrs, i / 6)));
    v.push_back({100, "AcDbLine"});
    for (int k = 0; k < 3; ++k)
      v.push_back({10 + 10 * k, num(L.paperLines[i + static_cast<size_t>(k)])});
    for (int k = 0; k < 3; ++k)
      v.push_back({11 + 10 * k, num(L.paperLines[i + 3 + static_cast<size_t>(k)])});
    flat(v);
    flush(v);
  }
  for (size_t i = 0; i + 2 < L.paperCircles.size(); i += 3) {
    std::vector<DxfOutPair> v;
    begin(v, "CIRCLE", commonOf(attrAt(L.paperCircleAttrs, i / 3)));
    v.push_back({100, "AcDbCircle"});
    v.push_back({10, num(L.paperCircles[i])});
    v.push_back({20, num(L.paperCircles[i + 1])});
    v.push_back({30, "0.0"});
    v.push_back({40, num(L.paperCircles[i + 2])});
    flat(v);
    flush(v);
  }
  for (size_t i = 0; i < L.paperArcs.size(); ++i) {
    const CadArc& a = L.paperArcs[i];
    const DxfArcAsWritten aw = DxfArcToWrite(a);
    std::vector<DxfOutPair> v;
    begin(v, "ARC", commonOf(attrAt(L.paperArcAttrs, i)));
    v.push_back({100, "AcDbCircle"});
    v.push_back({10, num(a.cx)});
    v.push_back({20, num(a.cy)});
    v.push_back({30, "0.0"});
    v.push_back({40, num(a.r)});
    flat(v);
    v.push_back({100, "AcDbArc"});
    v.push_back({50, aw.startDeg});
    v.push_back({51, aw.endDeg});
    flush(v);
  }
  for (size_t i = 0; i < L.paperEllipses.size(); ++i) {
    const CadEllipse& el = L.paperEllipses[i];
    const DxfEllipseAsWritten ew = DxfEllipseToWrite(el);
    std::vector<DxfOutPair> v;
    begin(v, "ELLIPSE", commonOf(attrAt(L.paperEllAttrs, i)));
    v.push_back({100, "AcDbEllipse"});
    v.push_back({10, num(el.cx)});
    v.push_back({20, num(el.cy)});
    v.push_back({30, "0.0"});
    v.push_back({11, num(ew.majVx)});
    v.push_back({21, num(ew.majVy)});
    v.push_back({31, "0.0"});
    flat(v);
    v.push_back({40, num(ew.ratio)});
    v.push_back({41, "0.0"});
    v.push_back({42, num(2.0 * kPiD)});
    flush(v);
  }
  const size_t nPoly = L.paperPolyOffsets.size() > 0 ? L.paperPolyOffsets.size() - 1 : 0;
  for (size_t p = 0; p < nPoly; ++p) {
    const int a = L.paperPolyOffsets[p];
    const int b = L.paperPolyOffsets[p + 1];
    if (b - a < 2 || static_cast<size_t>(b) * 3 > L.paperPolyVerts.size())
      continue;  // degenerate: the model writer skips these too
    const Common c = commonOf(attrAt(L.paperPolyAttrs, p));
    DxfLwPolylineRecord rec;
    rec.handleHex = DxfHex((*nextHandle)++);
    rec.ownerHandleHex = ownerHex;
    rec.layer = c.layer;
    rec.linetype = c.ltype;
    rec.colorAci = c.aci;
    rec.lineweight370 = c.lw;
    rec.hasTransparency = c.hasTr;
    rec.transparency440 = c.tr;
    rec.closed = p < L.paperPolyClosed.size() && L.paperPolyClosed[p] != 0;
    for (int vi = a; vi < b; ++vi) {
      rec.vertices.push_back({num(L.paperPolyVerts[static_cast<size_t>(vi) * 3]),
                              num(L.paperPolyVerts[static_cast<size_t>(vi) * 3 + 1])});
      const float bg = static_cast<size_t>(vi) < L.paperPolyVertsBulge.size() ? L.paperPolyVertsBulge[static_cast<size_t>(vi)]
                                                                             : 0.f;
      rec.bulges.push_back(bg == 0.f ? std::string("0") : num(bg));
    }
    std::vector<DxfOutPair> v;
    DxfAppendLwPolylineRecord(rec, &v);
    DxfTagPaperSpace(&v, L.name);
    flush(v);
  }
  for (size_t si = 0; si < L.paperSplines.size(); ++si) {
    const CadSpline& s = L.paperSplines[si];
    if (!spline::Validate(s).empty())
      continue;
    const Common c = commonOf(attrAt(L.paperSplineAttrs, si));
    std::vector<DxfOutPair> v;
    begin(v, "SPLINE", c);
    v.push_back({100, "AcDbSpline"});
    v.push_back({70, std::to_string((s.periodic ? 3 : 0) | (!s.weights.empty() ? 4 : 0))});
    v.push_back({71, std::to_string(s.degree)});
    v.push_back({72, std::to_string(s.knots.size())});
    v.push_back({73, std::to_string(s.ctrl.size())});
    v.push_back({74, std::to_string(s.fit.size())});
    for (double knot : s.knots)
      v.push_back({40, num(knot)});
    for (const auto& p : s.ctrl) {
      v.push_back({10, num(p.x)});
      v.push_back({20, num(p.y)});
      v.push_back({30, num(p.z)});
    }
    if (!s.weights.empty()) {
      for (double weight : s.weights)
        v.push_back({41, num(weight)});
    }
    for (const auto& p : s.fit) {
      v.push_back({11, num(p.x)});
      v.push_back({21, num(p.y)});
      v.push_back({31, num(p.z)});
    }
    flush(v);
  }
  for (size_t pi = 0; pi < L.paperPoints.size(); ++pi) {
    const CadPoint& p = L.paperPoints[pi];
    const Common c = commonOf(attrAt(L.paperPointAttrs, pi));
    std::vector<DxfOutPair> v;
    begin(v, "POINT", c);
    v.push_back({100, "AcDbPoint"});
    v.push_back({10, num(p.x)});
    v.push_back({20, num(p.y)});
    v.push_back({30, num(p.z)});
    flat(v);
    flush(v);
  }
  const auto exactText = [](float v) {  // a normal is an angle: every digit counts (REQ-312)
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%.17g", static_cast<double>(v));
    return std::string(buf);
  };
  for (size_t i = 0; i < L.paperTexts.size(); ++i) {
    const CadAnnotation& an = L.paperTexts[i];
    const Common c = commonOf(attrAt(L.paperTextAttrs, i));
    // Paper text height is plotted inches, i.e. paper inches: no model-unit scale applies.
    const double h = static_cast<double>(an.plottedHeightInches);
    const double rotDeg = static_cast<double>(an.rotationRad) * (180.0 / kPiD);
    if (an.kind == CadAnnotation::Kind::Mtext) {
      std::vector<DxfOutPair> v;
      begin(v, "MTEXT", c);
      v.push_back({100, "AcDbMText"});
      // The insertion is the attachment point on the frame (group 71), as in model space.
      float insX = an.insX, insY = an.insY;
      if (an.boxMaxX > an.boxMinX && an.boxMaxY > an.boxMinY)
        CadMtextInsertionFromBox(an, &insX, &insY);
      const bool tilted = !textFromTop && CadAnnotationTilted(an);  // in a block definition (issue #1700)
      const ucs::Ucs plane = CadAnnotationPlaneAxes(an);
      const double rot = static_cast<double>(an.rotationRad);
      ray3d::Vec3 at{insX, insY, textFromTop ? 0.0 : static_cast<double>(an.insZ)};
      ray3d::Vec3 dir{std::cos(rot), std::sin(rot), 0.0};
      if (tilted) {
        at = CadAnnotationPlaneToLocal(an, insX, insY);
        dir = ray3d::Add(ray3d::Scale(plane.xAxis, std::cos(rot)), ray3d::Scale(plane.yAxis, std::sin(rot)));
      }
      v.push_back({10, num(at.x)});
      v.push_back({20, num(at.y)});
      v.push_back({30, num(at.z)});
      v.push_back({40, num(h)});
      v.push_back({41, num(std::max(1.0, std::fabs(static_cast<double>(an.boxMaxX - an.boxMinX))))});
      v.push_back({71, std::to_string(std::clamp(an.mtextAttach, 1, 9))});
      v.push_back({72, "0"});
      v.push_back({11, num(dir.x)});
      v.push_back({21, num(dir.y)});
      v.push_back({31, num(dir.z)});  // direction vector carries the rotation; LibreDWG rejects group 50 here
      if (tilted) {
        v.push_back({210, exactText(an.nx)});
        v.push_back({220, exactText(an.ny)});
        v.push_back({230, exactText(an.nz)});
      } else {
        flat(v);
      }
      v.push_back({1, oneLine(MtextRichFlattenToPlain(an.text))});
      flush(v);
    } else if (an.kind == CadAnnotation::Kind::Text) {
      DxfTextRecord rec;
      rec.handleHex = DxfHex((*nextHandle)++);
      rec.ownerHandleHex = ownerHex;
      rec.layer = c.layer;
      rec.linetype = c.ltype;
      rec.colorAci = c.aci;
      rec.lineweight370 = c.lw;
      rec.hasTransparency = c.hasTr;
      rec.transparency440 = c.tr;
      // DXF group 10/20 is the baseline. A sheet TEXT keeps its top-left, one height up its own Y
      // axis; a block's TEXT (textFromTop false) keeps the baseline already.
      CadAnnotation base = an;
      if (textFromTop)
        CadPaperTextBaselineShift(base, static_cast<float>(h), false);
      rec.x = num(base.insX);
      rec.y = num(base.insY);
      rec.z = textFromTop ? std::string("0.0") : num(base.insZ);
      if (!textFromTop && CadAnnotationTilted(an)) {  // its OCS is its plane's own coordinates (issue #1700)
        rec.extrusionX = exactText(an.nx);
        rec.extrusionY = exactText(an.ny);
        rec.extrusionZ = exactText(an.nz);
      }
      rec.height = num(h);
      rec.text = (an.underline ? std::string("%%u") : std::string()) + oneLine(an.text);
      rec.rotationDeg = num(rotDeg);
      std::vector<DxfOutPair> v;
      DxfAppendTextRecord(rec, &v);
      DxfTagPaperSpace(&v, L.name);
    flush(v);
  }
  }
  for (size_t ri = 0; ri < L.paperBlockRefs.size(); ++ri) {
    const CadBlockRef& ref = L.paperBlockRefs[ri];
    const bool hasDefinition = std::any_of(blockNames.begin(), blockNames.end(), [&](const std::string& name) {
      return EqCiStr(name, Trim(ref.defName));
    });
    if (!hasDefinition || !DxfBlockXformIsFinite(ref.xf)) {
      if (nBlockRefsSkipped)
        ++*nBlockRefsSkipped;
      continue;
    }
    ray3d::Vec3 insertOcs;
    double nx = 0.0, ny = 0.0, nz = 1.0, rotationRad = 0.0;
    if (!DxfInsertToOcs(ref.xf, ref.xf.x, ref.xf.y, ref.xf.z, &insertOcs, &nx, &ny, &nz, &rotationRad)) {
      if (nBlockRefsSkipped)
        ++*nBlockRefsSkipped;
      continue;
    }
    std::vector<DxfOutPair> v;
    begin(v, "INSERT", commonOf(attrAt(L.paperBlockRefAttrs, ri)));
    v.push_back({100, "AcDbBlockReference"});
    v.push_back({2, ref.defName});
    v.push_back({10, num(insertOcs.x)});
    v.push_back({20, num(insertOcs.y)});
    v.push_back({30, num(insertOcs.z)});
    v.push_back({41, num(ref.xf.sx)});
    v.push_back({42, num(ref.xf.sy)});
    v.push_back({43, num(ref.xf.sz)});
    v.push_back({50, num(rotationRad * 180.0 / kPiD)});
    flat(v);
    v.erase(std::remove_if(v.begin(), v.end(), [](const DxfOutPair& pair) {
              return pair.code == 210 || pair.code == 220 || pair.code == 230;
            }), v.end());
    v.push_back({210, num(nx)});
    v.push_back({220, num(ny)});
    v.push_back({230, num(nz)});
    flush(v);
  }
  // Issue #768: fills as solid HATCH, one boundary path per loop (the same shape model space writes).
  for (size_t fi = 0; fi < L.paperFilledRegions.size(); ++fi) {
    const CadFilledRegion& fr = L.paperFilledRegions[fi];
    if (fr.loopStart.empty() || fr.vertsXyz.size() < 9)
      continue;
    std::vector<DxfOutPair> v;
    begin(v, "HATCH", commonOf(attrAt(L.paperFilledRegionAttrs, fi)));
    v.push_back({100, "AcDbHatch"});
    v.push_back({10, "0.0"});
    v.push_back({20, "0.0"});
    v.push_back({30, "0.0"});
    flat(v);
    v.push_back({2, "SOLID"});
    v.push_back({70, "1"});
    v.push_back({71, "0"});
    v.push_back({91, std::to_string(fr.loopStart.size())});
    for (size_t li = 0; li < fr.loopStart.size(); ++li) {
      const int b0 = fr.loopStart[li];
      const int cnt = fr.loopCount(li);
      if (cnt < 3)
        continue;
      v.push_back({92, "3"});
      v.push_back({72, "0"});
      v.push_back({73, "1"});
      v.push_back({93, std::to_string(cnt)});
      for (int k = 0; k < cnt; ++k) {
        v.push_back({10, num(fr.vertsXyz[static_cast<size_t>(b0 + k) * 3])});
        v.push_back({20, num(fr.vertsXyz[static_cast<size_t>(b0 + k) * 3 + 1])});
      }
      v.push_back({97, "0"});
    }
    v.push_back({75, "0"});
    v.push_back({76, "1"});
    v.push_back({98, "1"});
    v.push_back({10, num(fr.vertsXyz[0])});
    v.push_back({20, num(fr.vertsXyz[1])});
    flush(v);
  }
  int vpId = 2;  // id 1 is the sheet's own viewport
  for (const Viewport& gv : L.viewports) {
    std::string clipBoundaryHandle;
    if (gv.clipBoundary.size() >= 3) {
      clipBoundaryHandle = DxfHex(*nextHandle);
      Common hiddenBoundary;
      hiddenBoundary.layer = "0";
      hiddenBoundary.ltype = "BYLAYER";
      hiddenBoundary.aci = "256";
      hiddenBoundary.lw = "-1";
      std::vector<DxfOutPair> boundary;
      begin(boundary, "LWPOLYLINE", hiddenBoundary);
      boundary.push_back({60, "1"}); // clipping support geometry is invisible as a paper entity
      boundary.push_back({100, "AcDbPolyline"});
      boundary.push_back({90, std::to_string(gv.clipBoundary.size())});
      boundary.push_back({70, "1"});
      boundary.push_back({38, "0.0"});
      for (const Viewport::ClipVertex& point : gv.clipBoundary) {
        boundary.push_back({10, num(point.xIn)});
        boundary.push_back({20, num(point.yIn)});
        if (point.bulge != 0.f)
          boundary.push_back({42, num(point.bulge)});
      }
      flat(boundary);
      flush(boundary);
    }
    EntityAttributes la;
    la.layer = gv.layer;
    std::vector<DxfOutPair> v;
    begin(v, "VIEWPORT", commonOf(la));
    v.push_back({100, "AcDbViewport"});
    v.push_back({10, num(gv.paperXIn + gv.paperWIn * 0.5)});
    v.push_back({20, num(gv.paperYIn + gv.paperHIn * 0.5)});
    v.push_back({30, "0.0"});
    v.push_back({40, num(gv.paperWIn)});
    v.push_back({41, num(gv.paperHIn)});
    v.push_back({68, gv.on ? "1" : "0"});  // on / off
    v.push_back({69, std::to_string(vpId++)});
    if (!clipBoundaryHandle.empty())
      v.push_back({340, clipBoundaryHandle});
    const double cx = gv.modelCenterX + st.drawing.worldDocumentOriginX;
    const double cy = gv.modelCenterY + st.drawing.worldDocumentOriginY;
    v.push_back({12, num(cx)});
    v.push_back({22, num(cy)});
    {
      // Issue #768: the camera as VIEWDIR (target -> camera); plan view is (0, 0, 1).
      const double az = static_cast<double>(gv.camAzimuthDeg) * (kPiD / 180.0);
      const double el = static_cast<double>(gv.camElevationDeg) * (kPiD / 180.0);
      v.push_back({16, num(-std::sin(az) * std::cos(el))});
      v.push_back({26, num(-std::cos(az) * std::cos(el))});
      v.push_back({36, num(std::sin(el))});
    }
    v.push_back({17, num(cx)});
    v.push_back({27, num(cy)});
    v.push_back({37, "0.0"});
    v.push_back({42, "50.0"});
    v.push_back({45, num(static_cast<double>(gv.paperHIn) * static_cast<double>(gv.safeScale()))});
    v.push_back({51, num(static_cast<double>(gv.camRollDeg) * (kPiD / 180.0))});  // view twist
    // VIEWPORT status flags: 2048 = hide from plotting, 16384 = display locked, 32768 = on,
    // 65536 = nonrectangular clipping enabled.
    const bool hasNonrectangularClip = !clipBoundaryHandle.empty();
    v.push_back({90, std::to_string(32 | (gv.hidePlot ? 2048 : 0) | (gv.locked ? 16384 : 0) |
                                      (gv.on ? 32768 : 0) | (hasNonrectangularClip ? 65536 : 0))});
    for (const std::string& frozen : gv.frozenLayers) {
      const auto it = layerHandleHex.find(frozen);
      if (it != layerHandleHex.end())
        v.push_back({331, it->second});  // frozen layer in this viewport
    }
    flush(v);
  }
  // Issue #768: DXF has no multileader writer, so each one is written as its leader LINEs plus its label
  // text. The content and position survive; the multileader identity does not (reported by the caller).
  if (!L.paperMultileaders.empty() || !L.paperTables.empty()) {
    PaperLayout parts;
    parts.name = L.name;
    for (size_t ti = 0; ti < L.paperTables.size(); ++ti) {
      const CadTable& tb = L.paperTables[ti];
      const EntityAttributes at = attrAt(L.paperTableAttrs, ti);
      auto seg = [&](float ax, float ay, float bx, float by) {
        parts.paperLines.insert(parts.paperLines.end(), {ax, ay, 0.f, bx, by, 0.f});
        parts.paperLineAttrs.push_back(at);
      };
      float cx[4], cy[4];
      for (int c = 0; c < 4; ++c)
        CadTableWorldCorner(tb, c, &cx[c], &cy[c]);
      for (int c = 0; c < 4; ++c)
        seg(cx[c], cy[c], cx[(c + 1) % 4], cy[(c + 1) % 4]);
      const float tw = std::max(tb.width, 1.e-3f), th = std::max(tb.height, 1.e-3f);
      const int rows = CadTableRowCount(tb);
      for (int c = 1; c < tb.cols; ++c) {
        float ax, ay, bx, by;
        const float lx = tw * static_cast<float>(c) / static_cast<float>(tb.cols);
        CadTableLocalToWorld(tb, lx, 0.f, &ax, &ay);
        CadTableLocalToWorld(tb, lx, th, &bx, &by);
        seg(ax, ay, bx, by);
      }
      for (int r = 1; r < rows; ++r) {
        float ax, ay, bx, by;
        const float ly = th * static_cast<float>(r) / static_cast<float>(rows);
        CadTableLocalToWorld(tb, 0.f, ly, &ax, &ay);
        CadTableLocalToWorld(tb, tw, ly, &bx, &by);
        seg(ax, ay, bx, by);
      }
      std::vector<CadTableCellRect> cells;
      CadTableLayoutWorldCells(tb, &cells);
      for (size_t ci = 0; ci < cells.size() && ci < tb.cells.size(); ++ci) {
        if (tb.cells[ci].empty())
          continue;
        CadAnnotation cell;
        cell.kind = CadAnnotation::Kind::Text;
        cell.text = tb.cells[ci];
        cell.fontFamily = tb.fontFamily;
        cell.plottedHeightInches = tb.plottedHeightInches;
        const CadTableCellRect local = CadTableLocalCellRect(tb, static_cast<int>(ci));
        if (local.x1 <= local.x0 || local.y1 <= local.y0)
          continue;
        CadTableCellPlanTextTop(tb, local, 0.02f, &cell.insX, &cell.insY, &cell.rotationRad);
        parts.paperTexts.push_back(std::move(cell));
        parts.paperTextAttrs.push_back(at);
      }
    }
    for (size_t mi = 0; mi < L.paperMultileaders.size(); ++mi) {
      const CadMultileader& ml = L.paperMultileaders[mi];
      const EntityAttributes at = attrAt(L.paperMultileaderAttrs, mi);
      auto addPath = [&](const std::vector<float>& pts) {
        for (size_t k = 0; k + 5 < pts.size(); k += 3) {
          parts.paperLines.insert(parts.paperLines.end(), {pts[k], pts[k + 1], 0.f, pts[k + 3], pts[k + 4], 0.f});
          parts.paperLineAttrs.push_back(at);
        }
      };
      addPath(ml.pathXyz);
      for (const std::vector<float>& branch : ml.extraLeaderPaths)
        addPath(branch);
      parts.paperTexts.push_back(ml.label);
      parts.paperTextAttrs.push_back(at);
    }
    static const std::unordered_set<std::string> noBlockNames;
    DxfAppendPaperLayoutEntities(st, parts, ownerHex, layerRgbHint, layerHandleHex, noBlockNames, nextHandle, out,
                                 nWritten, nullptr);
  }
}

// Reuse the paper primitive writer for the two-dimensional geometry that block definitions own.
// BLOCK entities have the same local coordinate tuples as a sheet but no group 67/410 tags.
std::vector<DxfOutPair> DxfBlockDefinitionEntityPairs(const AppCommandState& st,
                                                      const CadBlockDefinition& def,
                                                      const std::string& ownerHex,
                                                      const std::unordered_map<std::string, uint32_t>& layerRgbHint,
                                                      const std::unordered_map<std::string, std::string>& layerHandleHex,
                                                      const std::unordered_set<std::string>& nestedBlockNames,
                                                      uint64_t* nextHandle, size_t* unsupportedCount) {
  PaperLayout block;
  block.name = "";
  const CadBlockContent& src = def.content;
  auto toFloat = [](const std::vector<double>& in, std::vector<float>* out) {
    out->reserve(in.size());
    for (double v : in)
      out->push_back(static_cast<float>(v));
  };
  toFloat(src.userLinesFlat, &block.paperLines);
  block.paperLineAttrs = src.userLineAttrs;
  for (size_t circleIndex = 0; circleIndex < src.circleCount(); ++circleIndex) {
    const CadCircleRecord c = src.circle(circleIndex);
    float nx = 0.f, ny = 0.f, nz = 1.f;
    CircleNormalAt(src.userCircleNormals, circleIndex, &nx, &ny, &nz);
    if (std::fabs(c.cz) > 1e-6 || !IsFlatNormal(nx, ny, nz)) {
      ++*unsupportedCount;  // Paper-space circle codec is planar; do not flatten elevated or tilted circles.
      continue;
    }
    block.paperCircles.insert(block.paperCircles.end(), {static_cast<float>(c.cx), static_cast<float>(c.cy),
                                                          static_cast<float>(c.r)});
    const size_t attrIndex = circleIndex;
    block.paperCircleAttrs.push_back(attrIndex < src.userCircleAttrs.size() ? src.userCircleAttrs[attrIndex]
                                                                       : EntityAttributes{});
  }
  block.paperArcs = src.userArcs;
  block.paperArcAttrs = src.userArcAttrs;
  block.paperEllipses = src.userEllipses;
  block.paperEllAttrs = src.userEllAttrs;
  block.paperPolyOffsets = src.userPolylineOffsets;
  toFloat(src.userPolylineVerts, &block.paperPolyVerts);
  block.paperPolyVertsBulge = src.userPolylineVertsBulge;
  block.paperPolyClosed = src.userPolylineClosed;
  block.paperPolyAttrs = src.userPolylineAttrs;
  block.paperTexts = src.cadAnnotations;
  for (CadAnnotation& an : block.paperTexts)  // the sheet writer writes plotted inches; a block is in drawing units
    an.plottedHeightInches = CadAnnotationHeightWorld(an, st.drawing.modelUnitsPerPlottedInch);
  block.paperTextAttrs = src.cadAnnotationAttrs;
  block.paperBlockRefs.reserve(src.nested.size());
  for (const CadBlockNested& nested : src.nested) {
    const bool isAllowed = std::any_of(nestedBlockNames.begin(), nestedBlockNames.end(),
                                       [&](const std::string& name) { return EqCiStr(name, Trim(nested.defName)); });
    if (!isAllowed || !DxfBlockXformIsFinite(nested.xf))
      continue;
    CadBlockRef ref;
    ref.defName = nested.defName;
    ref.xf = nested.xf;
    ref.visState = nested.visState;
    block.paperBlockRefs.push_back(std::move(ref));
    block.paperBlockRefAttrs.push_back(nested.attrs);
  }
  std::vector<DxfOutPair> pairs;
  size_t written = 0;
  size_t skippedNestedRefs = 0;
  DxfAppendPaperLayoutEntities(st, block, ownerHex, layerRgbHint, layerHandleHex, nestedBlockNames, nextHandle, &pairs,
                               &written, &skippedNestedRefs, /*textFromTop=*/false);
  pairs.erase(std::remove_if(pairs.begin(), pairs.end(), [](const DxfOutPair& p) {
                return (p.code == 67 || p.code == 410) &&
                       (p.code != 410 || p.value.empty());
              }), pairs.end());
  if (!src.cadMeshes.empty() || !src.cadSolids.empty())
    *unsupportedCount += src.cadMeshes.size() + src.cadSolids.size();
  *unsupportedCount += skippedNestedRefs;
  return pairs;
}

bool ExportDxfFile_Impl(const AppCommandState& st, const char* pathUtf8, std::vector<std::string>& log) {
  if (!pathUtf8 || pathUtf8[0] == '\0') {
    log.push_back("DXF export — no path.");
    return false;
  }
  std::unordered_map<std::string, uint32_t> layerRgbHint;
  BuildExportLayerRgbHint(st, &layerRgbHint);

  // Emit only block definitions reachable from a model, paper, or nested INSERT.
  std::vector<size_t> dxfBlockDefIndices;
  std::unordered_set<std::string> dxfBlockDefNames;
  std::vector<std::unordered_set<std::string>> nestedBlockNamesByDefinition(st.drawing.blockDefs.size());
  size_t missingNestedBlockRefs = 0;
  size_t cyclicNestedBlockRefs = 0;
  size_t limitedNestedBlockRefs = 0;
  size_t invalidNestedBlockRefs = 0;
  auto findBlockDef = [&](const std::string& name) -> size_t {
    for (size_t i = 0; i < st.drawing.blockDefs.size(); ++i)
      if (EqCiStr(Trim(st.drawing.blockDefs[i].name), Trim(name)))
        return i;
    return st.drawing.blockDefs.size();
  };
  auto blockNameKey = [](std::string name) {
    name = Trim(std::move(name));
    std::transform(name.begin(), name.end(), name.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return name;
  };
  // Include reachable definitions once, while retaining only nested edges that do not create a
  // recursive BLOCK cycle. A cycle would make CAD renderers recurse indefinitely or report an
  // invalid circular reference, so omit the offending edge and report it below.
  std::unordered_set<std::string> activeBlockDefKeys;
  std::function<void(size_t, size_t)> includeBlockDef = [&](size_t index, size_t depth) {
    const std::string key = blockNameKey(st.drawing.blockDefs[index].name);
    if (!dxfBlockDefNames.insert(key).second)
      return;
    dxfBlockDefIndices.push_back(index);
    activeBlockDefKeys.insert(key);
    for (const CadBlockNested& nested : st.drawing.blockDefs[index].content.nested) {
      const size_t childIndex = findBlockDef(nested.defName);
      if (nested.defName.empty() || childIndex == st.drawing.blockDefs.size()) {
        ++missingNestedBlockRefs;
        continue;
      }
      if (!DxfBlockXformIsFinite(nested.xf)) {
        ++invalidNestedBlockRefs;
        continue;
      }
      const std::string childKey = blockNameKey(st.drawing.blockDefs[childIndex].name);
      if (activeBlockDefKeys.find(childKey) != activeBlockDefKeys.end()) {
        ++cyclicNestedBlockRefs;
        continue;
      }
      if (depth >= 16) {
        ++limitedNestedBlockRefs;
        continue;
      }
      nestedBlockNamesByDefinition[index].insert(st.drawing.blockDefs[childIndex].name);
      includeBlockDef(childIndex, depth + 1);
    }
    activeBlockDefKeys.erase(key);
  };
  for (const CadBlockRef& ref : st.drawing.cadBlockRefs) {
    const size_t index = findBlockDef(ref.defName);
    if (index != st.drawing.blockDefs.size())
      includeBlockDef(index, 0);
  }
  for (const PaperLayout& layout : st.drawing.paperLayouts)
    for (const CadBlockRef& ref : layout.paperBlockRefs) {
      const size_t index = findBlockDef(ref.defName);
      if (index != st.drawing.blockDefs.size())
        includeBlockDef(index, 0);
    }

  std::unordered_set<std::string> layerNames;
  auto addLayerName = [&](const std::string& raw) {
    layerNames.insert(raw.empty() ? std::string("0") : raw);
  };
  for (size_t i = 0; i < st.drawing.userLineAttrs.size(); ++i)
    addLayerName(st.drawing.userLineAttrs[i].layer);
  for (size_t i = 0; i < st.drawing.userCircleAttrs.size(); ++i)
    addLayerName(st.drawing.userCircleAttrs[i].layer);
  for (size_t i = 0; i < st.drawing.cadAnnotationAttrs.size(); ++i)
    addLayerName(st.drawing.cadAnnotationAttrs[i].layer.empty() ? std::string("0") : st.drawing.cadAnnotationAttrs[i].layer);
  for (size_t i = 0; i < st.drawing.cadTableAttrs.size(); ++i)
    addLayerName(st.drawing.cadTableAttrs[i].layer);
  // Polylines (#72) and filled regions (the same omission, unreported) — the two entity branches
  // added to the writer without being added here. Every layer this sweep misses is a layer some
  // entity's group 8 can name with no LAYER table row behind it: an invalid file, written silently.
  // `drawingLayerTable` below masks it for layers created in this session, which is why it survived
  // this long, but not for one that arrived on an imported entity.
  for (size_t i = 0; i < st.drawing.userPolylineAttrs.size(); ++i)
    addLayerName(st.drawing.userPolylineAttrs[i].layer);
  for (size_t i = 0; i < st.drawing.cadFilledRegionAttrs.size(); ++i)
    addLayerName(st.drawing.cadFilledRegionAttrs[i].layer);
  // Arcs and ellipses (#63) — the third instance of the same omission. They reached this sweep only
  // now because until this change they had no export branch to name a layer from at all.
  for (size_t i = 0; i < st.drawing.userArcAttrs.size(); ++i)
    addLayerName(st.drawing.userArcAttrs[i].layer);
  for (size_t i = 0; i < st.drawing.userEllAttrs.size(); ++i)
    addLayerName(st.drawing.userEllAttrs[i].layer);
  for (const PaperLayout& pl : st.drawing.paperLayouts) {
    for (const auto* attrs : {&pl.paperLineAttrs, &pl.paperCircleAttrs, &pl.paperArcAttrs, &pl.paperEllAttrs,
                              &pl.paperPolyAttrs, &pl.paperTextAttrs, &pl.paperFilledRegionAttrs,
                              &pl.paperMultileaderAttrs, &pl.paperTableAttrs})
      for (const EntityAttributes& at : *attrs)
        addLayerName(at.layer);
    for (const Viewport& gv : pl.viewports) {
      addLayerName(gv.layer);
      for (const std::string& frozen : gv.frozenLayers)
        addLayerName(frozen);
    }
  }
  for (const SurveyPoint& p : st.drawing.surveyPoints)
    addLayerName(p.layer);
  for (const CadLayerRow& lr : st.drawing.drawingLayerTable) {
    if (!lr.name.empty())
      addLayerName(lr.name);
  }
  for (size_t di : dxfBlockDefIndices) {
    const CadBlockContent& content = st.drawing.blockDefs[di].content;
    for (const auto* attrs : {&content.userLineAttrs, &content.userCircleAttrs, &content.userArcAttrs, &content.userEllAttrs,
                              &content.userPolylineAttrs, &content.cadAnnotationAttrs})
      for (const EntityAttributes& at : *attrs)
        addLayerName(at.layer);
    for (const CadBlockNested& nested : content.nested)
      addLayerName(nested.attrs.layer);
  }
  for (const EntityAttributes& at : st.drawing.cadBlockRefAttrs)
    addLayerName(at.layer);
  for (const PaperLayout& layout : st.drawing.paperLayouts)
    for (const EntityAttributes& at : layout.paperBlockRefAttrs)
      addLayerName(at.layer);
  layerNames.insert("0");

  std::unordered_map<std::string, std::string> layerHandleHex;
  {
    uint64_t lh = 0x10;
    for (const std::string& layer : layerNames)
      layerHandleHex[layer] = DxfHex(lh++);
  }

  std::vector<std::string> plotStyleNames{"Normal"};
  auto addPlotStyleName = [&](const std::string& name) {
    if (name.empty()) return;
    if (std::none_of(plotStyleNames.begin(), plotStyleNames.end(), [&](const std::string& existing) { return EqCiStr(existing, name); }))
      plotStyleNames.push_back(name);
  };
  auto collectPlotStyles = [&](const std::vector<EntityAttributes>& attrs) {
    for (const EntityAttributes& at : attrs) addPlotStyleName(at.plotStyleName);
  };
  for (const CadLayerRow& layer : st.drawing.drawingLayerTable) addPlotStyleName(layer.plotStyleName);
  for (const auto* attrs : {&st.drawing.userLineAttrs, &st.drawing.userCircleAttrs, &st.drawing.userArcAttrs, &st.drawing.userEllAttrs,
                            &st.drawing.userPolylineAttrs, &st.drawing.featureLineAttrs, &st.drawing.cadAnnotationAttrs,
                            &st.drawing.cadFilledRegionAttrs, &st.drawing.cadMeshAttrs, &st.drawing.cadPointCloudAttrs,
                            &st.drawing.cadSurfaceAttrs, &st.drawing.cadSolidAttrs, &st.drawing.cadTableAttrs,
                            &st.drawing.cadPositionMarkerAttrs, &st.drawing.cadMultileaderAttrs, &st.drawing.cadSplineAttrs,
                            &st.drawing.cadPointAttrs, &st.drawing.cadPipeRunAttrs, &st.drawing.cadBlockRefAttrs})
    collectPlotStyles(*attrs);
  for (size_t di : dxfBlockDefIndices)
    for (const CadBlockNested& nested : st.drawing.blockDefs[di].content.nested)
      addPlotStyleName(nested.attrs.plotStyleName);
  for (const PaperLayout& layout : st.drawing.paperLayouts)
    for (const auto* attrs : {&layout.paperLineAttrs, &layout.paperCircleAttrs, &layout.paperArcAttrs,
                              &layout.paperEllAttrs, &layout.paperPolyAttrs, &layout.paperTextAttrs,
                              &layout.paperFilledRegionAttrs, &layout.paperMultileaderAttrs,
                              &layout.paperTableAttrs, &layout.paperImageAttrs, &layout.paperBlockRefAttrs,
                              &layout.paperPointAttrs})
      collectPlotStyles(*attrs);
  std::sort(plotStyleNames.begin() + 1, plotStyleNames.end());

  const size_t nSeg = st.drawing.lineCount();
  const size_t nCirc = st.drawing.circleCount();
  const size_t nLayerRows = layerNames.size();
  // Symbol handles (hex, unique): fixed small IDs for tables/rows where handle < layer base (0x10),
  // then layer rows 0x10.., then VPORT, VIEW, UCS, APPID, DIMSTYLE, BLOCK_RECORD, BLOCK pairs.
  const uint64_t symAfterLayers = 0x10ull + static_cast<uint64_t>(nLayerRows);
  const uint64_t symVportTab = symAfterLayers;
  const uint64_t symVportActive = symAfterLayers + 1;
  const uint64_t symViewTab = symAfterLayers + 2;
  const uint64_t symUcsTab = symAfterLayers + 3;
  const uint64_t symAppidTab = symAfterLayers + 4;
  const uint64_t symAppidAcad = symAfterLayers + 5;
  const uint64_t symDimstyleTab = symAfterLayers + 6;
  const uint64_t symDimstyleStd = symAfterLayers + 7;
  const uint64_t symBlockRecordTab = symAfterLayers + 8;
  const uint64_t symBrModel = symAfterLayers + 9;
  const uint64_t symBrPaper = symAfterLayers + 10;
  const uint64_t symBlkModel0 = symAfterLayers + 11;
  const uint64_t symBlkModel1 = symAfterLayers + 12;
  const uint64_t symBlkPaper0 = symAfterLayers + 13;
  const uint64_t symBlkPaper1 = symAfterLayers + 14;
  // Registered APPID for survey-point XDATA (REQ-023, ADR-005). Appended at the end
  // of the symbol-handle range so no existing handle shifts.
  const uint64_t symGoSurveyAppid = symAfterLayers + 15;
  const uint64_t symBlockRecordBase = symAfterLayers + 16;
  const uint64_t lastSymHandle = symBlockRecordBase + static_cast<uint64_t>(dxfBlockDefIndices.size()) -
                                 (dxfBlockDefIndices.empty() ? 1ull : 0ull);
  std::unordered_map<std::string, std::string> dxfBlockRecordHandleByName;
  for (size_t i = 0; i < dxfBlockDefIndices.size(); ++i)
    dxfBlockRecordHandleByName[st.drawing.blockDefs[dxfBlockDefIndices[i]].name] = DxfHex(symBlockRecordBase + i);

  // Every store the writer below emits an entity from must be counted here, or its entities are
  // handed handles the OBJECTS block also owns (#71). Polylines and filled regions were missing:
  // the LWPOLYLINE branch arrived with REQ-053 and the HATCH branch earlier, each updating the
  // writer and neither updating this sum. Counting the STORES rather than the entities the writer
  // will keep is deliberate — the writer skips degenerate polylines (< 2 vertices) and degenerate
  // regions (< 3 vertices), so this can over-count, which leaves an unused gap ahead of OBJECTS.
  // DXF permits a gap in the handle sequence; it does not permit a duplicate.
  //
  // `userArcs` and `userEllipses` are counted here as of TASK-114 (#63), which gave them the export
  // branch they had never had. Before that they consumed no handles because nothing emitted them —
  // this sum and the writer must move together, which is what the note left here by TASK-107 asked.
  const size_t nPoly =
      st.drawing.userPolylineOffsets.size() > 0 ? st.drawing.userPolylineOffsets.size() - 1 : 0;
  uint64_t entityHandleCount = static_cast<uint64_t>(nSeg) + static_cast<uint64_t>(nCirc) +
                               static_cast<uint64_t>(st.drawing.surveyPoints.size()) +
                               static_cast<uint64_t>(st.drawing.cadBlockRefs.size()) +
                               static_cast<uint64_t>(nPoly) +
                               static_cast<uint64_t>(st.drawing.cadFilledRegions.size()) +
                               static_cast<uint64_t>(st.drawing.userArcs.size()) +
                               static_cast<uint64_t>(st.drawing.userEllipses.size()) +
                               static_cast<uint64_t>(st.drawing.cadSplines.size()) +
                               static_cast<uint64_t>(st.drawing.cadPoints.size());
  // Dimension geometry comes from CadDimStroke.hpp - the same module the viewport (CadUi) and the
  // plot (PdfPlot) already use - rather than being rebuilt here. The block this replaces handled
  // DimAligned and DimLinear only, so an angular dimension exported as a bare label with no arc, no
  // extension rays and no vertex (issue #252). Sharing the module fixes that kind, fixes every kind
  // added later for free, and stops the three output paths disagreeing about what a dimension is.
  // Model space is exported at the current annotation scale with the drawing arrow multiplier (issue #1676).
  auto dxfDimParamsFor = [&](const CadAnnotation& an, const DimensionStyle& style) {
    return CadDimStrokeParamsFor(an, style, st.drawing.modelUnitsPerPlottedInch, &st.drawing.annotationScales,
                                 st.currentAnnotationScaleIndex, nullptr, true, st.viewportDimArrowScale);
  };
  // An exploded dimension costs one LINE per stroke (strokes.segs already includes the arrowhead
  // outline as Arrow-kind segments - this writer has no filled-triangle entity, and strokes.arrows
  // only repeats those same three edges) plus one TEXT for the label. The count pre-pass and the
  // emit below MUST agree - a mismatch shifts every later entity handle - so both ask this function.
  const auto dxfDimEntityCount = [](const CadDimWorldStrokes& s) {
    return static_cast<uint64_t>(s.segs.size() + 1u);
  };
  for (size_t ai = 0; ai < st.drawing.cadAnnotations.size(); ++ai) {
    const CadAnnotation& an = st.drawing.cadAnnotations[ai];
    if (an.kind == CadAnnotation::Kind::Text)
      ++entityHandleCount;
    else if (CadAnnotationIsDimension(an)) {
      CadDimWorldStrokes strokes;
      const auto& dimensionStyle = CadDimensionStyleForAnnotation(st, an);
      if (!CadDimBuildWorldStrokes(an, dxfDimParamsFor(an, dimensionStyle), &strokes))
        continue;
      entityHandleCount += dxfDimEntityCount(strokes);
    } else
      ++entityHandleCount;
  }
  const uint64_t entityHandleStart = std::max(0x1000ull, lastSymHandle + 1ull);
  // OBJECTS: root NOD + ACAD_GROUP + ACAD_PLOTSTYLENAME (AcDbDictionaryWithDefault + Normal -> placeholder).
  // LAYER rows require group 390 -> plot-style placeholder (AutoCAD / Civil 3D DXF2000+).
  const uint64_t objDictRoot = entityHandleStart + entityHandleCount;
  const uint64_t objDictAcadGroup = objDictRoot + 1ull;
  const uint64_t objPlotDictWdflt = objDictAcadGroup + 1ull;
  const uint64_t objPlotPlaceholder = objPlotDictWdflt + 1ull;
  // Paper-space handles (REQ-113): one ACAD_LAYOUT dictionary; per layout its entities and a LAYOUT
  // object, plus a block record and a BLOCK/ENDBLK pair for every layout after the first.
  const uint64_t paperHandleBase = objPlotPlaceholder + static_cast<uint64_t>(plotStyleNames.size());
  uint64_t paperHandleCount = st.drawing.paperLayouts.empty() ? 0ull : 2ull;  // dictionary + Model LAYOUT
  for (size_t li = 0; li < st.drawing.paperLayouts.size(); ++li)
    paperHandleCount += DxfPaperLayoutEntityCount(st.drawing.paperLayouts[li]) + 1ull + (li == 0 ? 0ull : 3ull);
  struct PaperHandles {
    uint64_t br = 0, b0 = 0, b1 = 0, layout = 0, ent = 0;
  };
  std::vector<PaperHandles> paperH;
  uint64_t paperNext = paperHandleBase + 1ull;  // paperHandleBase itself is the ACAD_LAYOUT dictionary
  const uint64_t modelLayoutHandle = st.drawing.paperLayouts.empty() ? 0ull : paperNext++;
  for (size_t li = 0; li < st.drawing.paperLayouts.size(); ++li) {
    PaperHandles x;
    if (li == 0) {
      x.br = symBrPaper;
      x.b0 = symBlkPaper0;
      x.b1 = symBlkPaper1;
    } else {
      x.br = paperNext++;
      x.b0 = paperNext++;
      x.b1 = paperNext++;
    }
    x.layout = paperNext++;
    x.ent = paperNext;
    paperNext += DxfPaperLayoutEntityCount(st.drawing.paperLayouts[li]);
    paperH.push_back(x);
  }
  const uint64_t userBlockHandleBase = paperHandleBase + paperHandleCount;
  uint64_t nextBlockEntityHandle = userBlockHandleBase + 2ull * dxfBlockDefIndices.size();
  std::vector<std::vector<DxfOutPair>> blockDefinitionPairs(dxfBlockDefIndices.size());
  size_t unsupportedBlockParts = 0;
  for (size_t i = 0; i < dxfBlockDefIndices.size(); ++i) {
    const CadBlockDefinition& def = st.drawing.blockDefs[dxfBlockDefIndices[i]];
    blockDefinitionPairs[i] = DxfBlockDefinitionEntityPairs(
        st, def, dxfBlockRecordHandleByName[def.name], layerRgbHint, layerHandleHex,
        nestedBlockNamesByDefinition[dxfBlockDefIndices[i]], &nextBlockEntityHandle,
        &unsupportedBlockParts);
  }
  const uint64_t handSeedVal = nextBlockEntityHandle;
  char handSeedBuf[24];
  std::snprintf(handSeedBuf, sizeof(handSeedBuf), "%llX", static_cast<unsigned long long>(handSeedVal));

  char hVportTab[24], hVportAct[24], hViewTab[24], hUcsTab[24], hAppidTab[24], hAppidAcad[24], hDimTab[24],
      hDimStd[24];
  char hBrTab[24], hBrModel[24], hBrPaper[24], hBlkM0[24], hBlkM1[24], hBlkP0[24], hBlkP1[24];
  char hObjRoot[24], hObjAcadGroup[24], hObjPlotDict[24], hObjPlotPh[24];
  std::snprintf(hVportTab, sizeof(hVportTab), "%llX", static_cast<unsigned long long>(symVportTab));
  std::snprintf(hVportAct, sizeof(hVportAct), "%llX", static_cast<unsigned long long>(symVportActive));
  std::snprintf(hViewTab, sizeof(hViewTab), "%llX", static_cast<unsigned long long>(symViewTab));
  std::snprintf(hUcsTab, sizeof(hUcsTab), "%llX", static_cast<unsigned long long>(symUcsTab));
  std::snprintf(hAppidTab, sizeof(hAppidTab), "%llX", static_cast<unsigned long long>(symAppidTab));
  std::snprintf(hAppidAcad, sizeof(hAppidAcad), "%llX", static_cast<unsigned long long>(symAppidAcad));
  char hGoSurveyAppid[24];
  std::snprintf(hGoSurveyAppid, sizeof(hGoSurveyAppid), "%llX", static_cast<unsigned long long>(symGoSurveyAppid));
  std::snprintf(hDimTab, sizeof(hDimTab), "%llX", static_cast<unsigned long long>(symDimstyleTab));
  std::snprintf(hDimStd, sizeof(hDimStd), "%llX", static_cast<unsigned long long>(symDimstyleStd));
  std::snprintf(hBrTab, sizeof(hBrTab), "%llX", static_cast<unsigned long long>(symBlockRecordTab));
  std::snprintf(hBrModel, sizeof(hBrModel), "%llX", static_cast<unsigned long long>(symBrModel));
  std::snprintf(hBrPaper, sizeof(hBrPaper), "%llX", static_cast<unsigned long long>(symBrPaper));
  std::snprintf(hBlkM0, sizeof(hBlkM0), "%llX", static_cast<unsigned long long>(symBlkModel0));
  std::snprintf(hBlkM1, sizeof(hBlkM1), "%llX", static_cast<unsigned long long>(symBlkModel1));
  std::snprintf(hBlkP0, sizeof(hBlkP0), "%llX", static_cast<unsigned long long>(symBlkPaper0));
  std::snprintf(hBlkP1, sizeof(hBlkP1), "%llX", static_cast<unsigned long long>(symBlkPaper1));
  std::snprintf(hObjRoot, sizeof(hObjRoot), "%llX", static_cast<unsigned long long>(objDictRoot));
  std::snprintf(hObjAcadGroup, sizeof(hObjAcadGroup), "%llX", static_cast<unsigned long long>(objDictAcadGroup));
  std::snprintf(hObjPlotDict, sizeof(hObjPlotDict), "%llX", static_cast<unsigned long long>(objPlotDictWdflt));
  std::snprintf(hObjPlotPh, sizeof(hObjPlotPh), "%llX", static_cast<unsigned long long>(objPlotPlaceholder));
  const auto plotStyleHandleHex = [&](const std::string& name) {
    for (size_t i = 0; i < plotStyleNames.size(); ++i)
      if (EqCiStr(plotStyleNames[i], name)) return DxfHex(objPlotPlaceholder + static_cast<uint64_t>(i));
    return std::string(hObjPlotPh);
  };
  double extMnX = 0., extMxX = 0., extMnY = 0., extMxY = 0., extMnZ = 0., extMxZ = 0.;
  bool extAny = false;
  bool extZAny = false;

  // The sweep MUST see the coordinates a READER reconstructs from this file, not the full-precision
  // doubles in memory (the note further down on `ComputeWorldExtents` agreement). Every coordinate is
  // written by `std::to_string` (six decimals), so the reader holds `stod(to_string(world))`. With
  // `float` storage this was free — a `float` at model magnitude already round-trips through six-ish
  // significant digits — but `double` storage carries 15+, so a large centre and radius that nearly
  // cancel (a shallow, huge-radius arc — issue #111) land ~1e-6 apart on the second export unless
  // each input is snapped to the written grid here first. `q6` snaps a bare value; `q6l` snaps a
  // local X/Y the way the entity record does (world round-tripped, then back to local).
  const auto q6 = [](double v) { return std::isfinite(v) ? std::stod(std::to_string(v)) : v; };
  const double sweepOx = st.drawing.worldDocumentOriginX;
  const double sweepOy = st.drawing.worldDocumentOriginY;
  const auto q6lx = [&](double lx) { return q6(lx + sweepOx) - sweepOx; };
  const auto q6ly = [&](double ly) { return q6(ly + sweepOy) - sweepOy; };
  auto accExt = [&](double x, double y) {
    if (!extAny) {
      extMnX = extMxX = x;
      extMnY = extMxY = y;
      extAny = true;
    } else {
      extMnX = std::min(extMnX, x);
      extMxX = std::max(extMxX, x);
      extMnY = std::min(extMnY, y);
      extMxY = std::max(extMxY, y);
    }
  };
  auto accExtZ = [&](double z) {
    if (!extZAny) {
      extMnZ = extMxZ = z;
      extZAny = true;
    } else {
      extMnZ = std::min(extMnZ, z);
      extMxZ = std::max(extMxZ, z);
    }
  };
  for (size_t i = 0; i < nSeg; ++i) {
    const CadLineRecord ln = st.drawing.line(i);
    accExt(q6lx(ln.x0), q6ly(ln.y0));
    accExt(q6lx(ln.x1), q6ly(ln.y1));
    accExtZ(ln.z0);
    accExtZ(ln.z1);
  }
  for (size_t ci = 0; ci < nCirc; ++ci) {
    const CadCircleRecord circle = st.drawing.circle(ci);
    const double cx = q6lx(circle.cx);
    const double cy = q6ly(circle.cy);
    const double rr = q6(std::fabs(circle.r));
    accExt(cx - rr, cy - rr);
    accExt(cx + rr, cy + rr);
  }
  for (const CadAnnotation& an : st.drawing.cadAnnotations) {
    float amnX = 0.f, amnY = 0.f, amxX = 0.f, amxY = 0.f;
    CadAnnotationRoughBounds(an, st.drawing.modelUnitsPerPlottedInch, &amnX, &amnY, &amxX, &amxY);
    accExt(static_cast<double>(amnX), static_cast<double>(amnY));
    accExt(static_cast<double>(amxX), static_cast<double>(amxY));
  }
  for (const CadTable& t : st.drawing.cadTables) {
    float tmnX = 0.f, tmnY = 0.f, tmxX = 0.f, tmxY = 0.f;
    CadTableWorldAabb(t, &tmnX, &tmnY, &tmxX, &tmxY);
    accExt(static_cast<double>(tmnX), static_cast<double>(tmnY));
    accExt(static_cast<double>(tmxX), static_cast<double>(tmxY));
    const float w = std::max(t.width, 1.e-3f), h = std::max(t.height, 1.e-3f);
    const float lx[4] = {0.f, w, w, 0.f}, ly[4] = {0.f, 0.f, h, h};
    for (int k = 0; k < 4; ++k)  // its corners' heights: in its plane when tilted (issue #1700)
      accExtZ(CadTableLocalToPoint3(t, lx[k], ly[k]).z);
  }
  for (const SurveyPoint& p : st.drawing.surveyPoints) {
    // Same q6 reader-agreement technique as every other entity kind here (Phase B): the extent
    // sweep must see what a reader reconstructs from the written six-decimal-place text, not the
    // in-memory double.
    accExt(q6lx(p.easting), q6ly(p.northing));
    accExtZ(q6(p.elevation));
  }
  // Polylines are geometry too, and this sweep did not know they existed — REQ-053 gave the exporter
  // a LWPOLYLINE branch but not an extents branch. The omission travels, because the IMPORTER sets
  // the document origin from $EXTMIN/$EXTMAX: a drawing whose polylines lie outside its lines came
  // back centred on the wrong point, and re-exported to different bytes (issue #64).
  {
    const size_t nPolyVert =
        st.drawing.userPolylineOffsets.empty() ? 0u : static_cast<size_t>(st.drawing.userPolylineOffsets.back());
    for (size_t vi = 0; vi < nPolyVert && vi * 3 + 2 < st.drawing.userPolylineVerts.size(); ++vi) {
      accExt(q6lx(st.drawing.vertex(static_cast<size_t>(vi)).x),
                    q6ly(st.drawing.vertex(static_cast<size_t>(vi)).y));
      accExtZ(static_cast<double>(st.drawing.vertex(static_cast<size_t>(vi)).z));
    }
  }
  // Arcs and ellipses (#63), for the same reason and with the same consequence: an entity type the
  // sweep does not know about is one the document origin is not derived from, so a drawing whose
  // arcs lie outside its linework re-imports centred on the wrong point and never settles.
  //
  // THE SAMPLING BELOW MUST MATCH `ComputeWorldExtents` IN CadCommands.cpp EXACTLY — same segment
  // counts, same angles, same order of operations. That is not a stylistic preference, and a
  // "tighter" or "more conservative" box here is not a free choice:
  //
  //   DXF import ends by calling `RebaseDrawingToLocalOrigin`, which re-centres the document origin
  //   on `ComputeWorldExtents`. If this sweep disagrees with that one, the origin the header asked
  //   for is not the origin the import settles on, so `ShiftAllStorageBy` moves every stored
  //   coordinate — through FLOAT — and the re-export lands ~1e-6 off in every Y. Export → import →
  //   export then never settles, which is precisely REQ-204's stability invariant.
  //
  //   Agreement makes the rebase delta zero, so it takes its own `< 1e-9` early-out and no lossy
  //   shift happens at all. That, not the accuracy of the box, is what the round trip needs. A
  //   whole-circle box for arcs was tried first and failed exactly this way.
  //
  // Swept from the arc THIS FILE STATES, not the one in memory — `DxfArcToWrite` is the single
  // answer to which that is (issue #111). The two differ whenever a stored angle survives the trip
  // to six-decimal degrees and back as a neighbouring float, and a header swept from the in-memory
  // arc then describes a drawing the entity records below do not contain. It also STRENGTHENS the
  // agreement the note above demands: the document a reader builds holds exactly these angles, so
  // its `ComputeWorldExtents` matches this sweep rather than merely coming close.
  for (const CadArc& a : st.drawing.userArcs) {
    const DxfArcAsWritten aw = DxfArcToWrite(a);
    const double dr = q6(std::fabs(a.r));
    if (dr <= 1e-12)
      continue;
    const int n =
        std::max(8, static_cast<int>(std::fabs(static_cast<double>(aw.sweepRad)) / (3.14159265 / 16.0)) + 1);
    // A tilted arc (REQ-312) is walked in its own plane here for the same reason the angles come
    // from `aw`: the box has to be the one a READER computes from this file, and a reader holds the
    // arc's plane. Walking it in the XY projection instead gives a box that is too SMALL, and the
    // agreement the note above depends on is then lost in the direction that crops geometry.
    const bool arcFlat = IsFlatNormal(a.nx, a.ny, a.nz);

    // The centre is the one THIS FILE STATES too (issue #188), for the same reason `aw` gives the
    // angles: a tilted arc's group 10/20/30 is an OCS coordinate `std::to_string` rounds to six
    // decimals, and at state-plane magnitude that rounding, projected back through the group-210
    // frame, lands the reader's centre a sub-micron off the in-memory one. Sweeping from the
    // in-memory centre then makes `$EXTMIN/$EXTMAX` describe a drawing the entity records do not
    // contain, the import rebase shifts every coordinate through `float`, and the file never
    // byte-settles. Reconstructing the reader's centre here makes the rebase delta zero — its own
    // `< 1e-9` early-out then fires and nothing shifts. A flat arc's OCS point is its world point
    // unchanged, so this is a no-op for it.
    double dcx = q6lx(a.cx);
    double dcy = q6ly(a.cy);
    double dcz = static_cast<double>(a.z);
    if (!arcFlat) {
      const auto snap6 = [](double v) {
        return std::isfinite(v) ? std::stod(std::to_string(v)) : v;
      };
      ray3d::Vec3 ocs{}, wc{};
      if (DxfWorldToOcs(dcx + st.drawing.worldDocumentOriginX, dcy + st.drawing.worldDocumentOriginY, dcz,
                        static_cast<double>(a.nx), static_cast<double>(a.ny),
                        static_cast<double>(a.nz), &ocs) &&
          DxfOcsToWorld(snap6(ocs.x), snap6(ocs.y), snap6(ocs.z), static_cast<double>(a.nx),
                        static_cast<double>(a.ny), static_cast<double>(a.nz), &wc)) {
        dcx = wc.x - st.drawing.worldDocumentOriginX;
        dcy = wc.y - st.drawing.worldDocumentOriginY;
        dcz = wc.z;
      }
    }
    const ucs::Ucs arcPlane =
        arcFlat ? ucs::Ucs{}
                : CurvePlane(dcx, dcy, dcz, static_cast<double>(a.nx), static_cast<double>(a.ny),
                             static_cast<double>(a.nz));
    for (int i = 0; i <= n; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(n);
      const double t = static_cast<double>(aw.startRad) + static_cast<double>(aw.sweepRad) * u;
      if (arcFlat) {
        accExt(dcx + dr * std::cos(t), dcy + dr * std::sin(t));
        continue;
      }
      const ray3d::Vec3 p = CurvePointAt(arcPlane, dr, t);
      accExt(p.x, p.y);
      accExtZ(p.z);  // a tilted arc spans elevations; its centre's Z is not its extent
    }
    accExtZ(static_cast<double>(a.z));
  }
  for (const CadEllipse& el : st.drawing.userEllipses) {
    // Swept from the ellipse THIS FILE STATES — `DxfEllipseToWrite` is the single answer to
    // which that is (issue #113). The in-memory `ratio`/`majV` do not survive six decimals,
    // so a header swept from them describes a drawing the entity records below do not contain.
    const DxfEllipseAsWritten ew = DxfEllipseToWrite(el);
    const double ma = std::hypot(static_cast<double>(ew.majVx), static_cast<double>(ew.majVy));
    if (ma < 1e-12)
      continue;
    constexpr int n = 48;
    constexpr double kTwoPi = 6.283185307179586;
    const double ux = static_cast<double>(ew.majVx) / ma;
    const double uy = static_cast<double>(ew.majVy) / ma;
    const double px = -uy;
    const double py = ux;
    const double mb = ma * static_cast<double>(ew.ratio);
    const double ecx = q6lx(el.cx);
    const double ecy = q6ly(el.cy);
    for (int i = 0; i < n; ++i) {
      const double ang = kTwoPi * static_cast<double>(i) / static_cast<double>(n);
      const double c = std::cos(ang);
      const double s = std::sin(ang);
      accExt(ecx + ux * (ma * c) + px * (mb * s), ecy + uy * (ma * c) + py * (mb * s));
    }
    accExtZ(static_cast<double>(el.z));
  }
  // Match ComputeWorldExtents' adaptive sampling so importing the header does not trigger a lossy
  // rebase of the spline or of neighboring geometry.
  {
    std::vector<spline::Vec3> points;
    for (const CadSpline& sp : st.drawing.cadSplines) {
      points.clear();
      spline::Tessellate(sp, kSplineSampleTolerance, &points);
      for (const auto& p : points) {
        accExt(q6lx(p.x), q6ly(p.y));
        accExtZ(p.z);
      }
    }
  }
  for (const CadPoint& p : st.drawing.cadPoints) {
    accExt(q6lx(p.x), q6ly(p.y));
    accExtZ(p.z);
  }
  if (!extAny) {
    extMnX = extMxX = extMnY = extMxY = 0.;
  } else {
    const double pad = std::max((extMxX - extMnX), (extMxY - extMnY)) * 0.05 + 1.0;
    extMnX -= pad;
    extMxX += pad;
    extMnY -= pad;
    extMxY += pad;
    // Every entity below is written in WORLD coordinates (the `worldX`/`worldY` helpers add the
    // document origin); the sweep above read the LOCAL store. Shift the result so the header
    // describes the same frame as the body. Without this the file changed whenever the origin
    // moved — and importing a file is precisely what moves it, so an export → import → export
    // cycle never settled (REQ-204's stability invariant). Z needs no shift: the document origin
    // is X/Y-only (ADR-025 D2).
    extMnX += st.drawing.worldDocumentOriginX;
    extMxX += st.drawing.worldDocumentOriginX;
    extMnY += st.drawing.worldDocumentOriginY;
    extMxY += st.drawing.worldDocumentOriginY;
  }
  if (!extZAny) {
    extMnZ = extMxZ = 0.;
  } else {
    const double zSpan = extMxZ - extMnZ;
    if (zSpan < 1e-9) {
      // Coplanar Z: keep a single elevation in $EXTMIN/$EXTMAX (no ± padding); matches typical 2D survey.
    } else {
      const double padZ = std::max((extMxZ - extMnZ) * 0.05 + 0.01, 1e-9);
      extMnZ -= padZ;
      extMxZ += padZ;
    }
  }

  // Every number in this file is written by `std::to_string`, which rounds to six decimals. Snap
  // the extents to that grid HERE, before anything is derived from them, so the variables below
  // hold exactly what the file will state.
  //
  // The header view (VPORT groups 12/22/40/41) is derived from the extents, and `* 1.1 + 1.0`
  // AMPLIFIES: two runs whose raw extents differ by less than half of the last written decimal —
  // which is all a DXF round trip can leave behind, since a re-imported coordinate is the
  // six-decimal text read back — round to the SAME $EXTMIN/$EXTMAX and still land on different
  // sixth decimals in the view height. That is issue #98: a first export and a second differed on
  // group 40 alone, by 1e-6, with every other byte identical. Deriving from the snapped extents
  // removes the amplifier — the view this file states is exactly the view a reader derives from
  // the extents the same file states — so the FIRST export is already a fixed point (REQ-204
  // stability invariant), with no idempotence carve-out of the kind REQ-079 needed for `internal document payload`.
  const auto snapToWritePrecision = [](double v) {
    return std::isfinite(v) ? std::stod(std::to_string(v)) : v;
  };
  extMnX = snapToWritePrecision(extMnX);
  extMxX = snapToWritePrecision(extMxX);
  extMnY = snapToWritePrecision(extMnY);
  extMxY = snapToWritePrecision(extMxY);
  extMnZ = snapToWritePrecision(extMnZ);
  extMxZ = snapToWritePrecision(extMxZ);

  const double vCx = (extMnX + extMxX) * 0.5;
  const double vCy = (extMnY + extMxY) * 0.5;
  const double vW = extMxX - extMnX;
  const double vHspan = extMxY - extMnY;
  const double vViewH = std::max(1.0, std::max(vW, vHspan) * 1.1 + 1.0);
  const double vAsp = (vHspan > 1e-12) ? (vW / vHspan) : 1.0;

  std::ofstream out(std::filesystem::u8path(pathUtf8), std::ios::binary);
  if (!out) {
    log.push_back("DXF export — could not open file for writing.");
    return false;
  }
  out << std::setprecision(16);

  auto emitPair = [&](int code, const std::string& val) {
    out << code << "\r\n" << val << "\r\n";
  };
  auto emitDoublePair = [&](int code, double val) {
    std::ostringstream formatted;
    formatted << std::setprecision(16) << val;
    emitPair(code, formatted.str());
  };

  auto dxfEmitTransparency440IfNeeded = [&](float transparency01) {
    int pack = 0;
    if (DxfTransparency440(transparency01, &pack))
      emitPair(440, std::to_string(pack));
  };
  // Same packing, but returning the value instead of emitting it — for record descriptors
  // (DxfEntityEmit.hpp) that carry group 440 as an optional pre-formatted field.
  auto dxfTransparency440Str = [](float transparency01, std::string* out) -> bool {
    int pack = 0;
    if (!DxfTransparency440(transparency01, &pack))
      return false;
    if (out)
      *out = std::to_string(pack);
    return true;
  };
  auto emitTextRecord = [&](const DxfTextRecord& rec) {
    std::vector<DxfOutPair> pairs;
    DxfAppendTextRecord(rec, &pairs);
    for (const DxfOutPair& p : pairs)
      emitPair(p.code, p.value);
  };
  auto emitLwPolylineRecord = [&](const DxfLwPolylineRecord& rec) {
    std::vector<DxfOutPair> pairs;
    DxfAppendLwPolylineRecord(rec, &pairs);
    for (const DxfOutPair& p : pairs)
      emitPair(p.code, p.value);
  };
  auto dxfEntityLineweight370Str = [](const EntityAttributes& at) -> std::string {
    if (at.lineweightMm < 0.f)
      return "-1";
    return std::to_string(CadDxfLineweightEnum370FromMm(at.lineweightMm));
  };
  auto dxfLayerLineweight370Str = [](const CadLayerRow* row) -> std::string {
    if (!row || row->lineweightMm < 0.f)
      return "-3";
    return std::to_string(CadDxfLineweightEnum370FromMm(row->lineweightMm));
  };

  emitPair(0, "SECTION");
  emitPair(2, "HEADER");
  emitPair(9, "$ACADVER");
  emitPair(1, "AC1032");
  emitPair(9, "$ACADMAINTVER");
  emitPair(90, "378");
  emitPair(9, "$DWGCODEPAGE");
  emitPair(3, "ANSI_1252");
  emitPair(9, "$LASTSAVEDBY");
  emitPair(1, "GoSurvey");
  emitPair(9, "$REQUIREDVERSIONS");
  emitPair(160, "0");
  emitPair(9, "$INSBASE");
  emitPair(10, "0.0");
  emitPair(20, "0.0");
  emitPair(30, "0.0");
  // Drawing unit (REQ-022): AutoCAD INSUNITS relabel. Metadata only — coordinates
  // above/below are written unscaled, so this never changes geometry.
  emitPair(9, "$INSUNITS");
  emitPair(70, std::to_string(st.drawing.drawingInsUnits));
  // REQ-357 "Set drawing variables to match": linear units decimal, angular units from the drawing.
  if (st.drawing.drawingSettings.setDrawingVariables) {
    emitPair(9, "$LUNITS");
    emitPair(70, "2");
    emitPair(9, "$AUNITS");
    emitPair(70, std::to_string(DrawingAunitsCode(st.drawing.drawingSettings.angularUnits)));
  }
  emitPair(9, "$EXTMIN");
  emitPair(10, std::to_string(extMnX));
  emitPair(20, std::to_string(extMnY));
  emitPair(30, std::to_string(extMnZ));
  emitPair(9, "$EXTMAX");
  emitPair(10, std::to_string(extMxX));
  emitPair(20, std::to_string(extMxY));
  emitPair(30, std::to_string(extMxZ));
  emitPair(9, "$LIMMIN");
  emitPair(10, "0.0");
  emitPair(20, "0.0");
  emitPair(9, "$LIMMAX");
  emitPair(10, "4000.0");
  emitPair(20, "4000.0");
  emitPair(9, "$ORTHOMODE");
  emitPair(70, "0");
  emitPair(9, "$REGENMODE");
  emitPair(70, "1");
  emitPair(9, "$FILLMODE");
  emitPair(70, "1");
  emitPair(9, "$QTEXTMODE");
  emitPair(70, "0");
  emitPair(9, "$MIRRTEXT");
  emitPair(70, "0");
  if (!st.drawing.cadPoints.empty() || !st.drawing.surveyPoints.empty()) {
    emitPair(9, "$PDMODE");
    emitPair(70, std::to_string(!st.drawing.cadPoints.empty() ? st.drawing.pdMode : 3));
    emitPair(9, "$PDSIZE");
    emitPair(40, std::to_string(!st.drawing.cadPoints.empty() ? st.drawing.pdSize : 0.0));
  }
  emitPair(9, "$LTSCALE");
  emitPair(40, "1.0");
  emitPair(9, "$ATTMODE");
  emitPair(70, "1");
  emitPair(9, "$TEXTSIZE");
  emitPair(40, "0.1");
  emitPair(9, "$TRACEWID");
  emitPair(40, "0.05");
  emitPair(9, "$TEXTSTYLE");
  emitPair(7, "Standard");
  emitPair(9, "$CLAYER");
  emitPair(8, "0");
  // REQ-113 acceptance (15): the current layout tab. Model space when no layout is active.
  emitPair(9, "$CTAB");
  emitPair(1, st.activeSpaceIndex >= 0 && static_cast<size_t>(st.activeSpaceIndex) < st.drawing.paperLayouts.size()
                  ? st.drawing.paperLayouts[static_cast<size_t>(st.activeSpaceIndex)].name
                  : std::string("Model"));
  emitPair(9, "$CELTYPE");
  emitPair(6, "ByLayer");
  emitPair(9, "$CECOLOR");
  emitPair(62, "256");
  emitPair(9, "$PSTYLEMODE");
  emitPair(290, "1");
  emitPair(9, "$CELTSCALE");
  emitPair(40, "1.0");
  emitPair(9, "$DISPSILH");
  emitPair(70, "1");
  emitPair(9, "$DIMSCALE");
  emitPair(40, "1.0");
  emitPair(9, "$DIMASZ");
  emitPair(40, "0.05");
  emitPair(9, "$DIMEXO");
  emitPair(40, "0.0");
  emitPair(9, "$DIMDLI");
  emitPair(40, "0.2");
  emitPair(9, "$DIMRND");
  emitPair(40, "0.0");
  emitPair(9, "$DIMDLE");
  emitPair(40, "0.0");
  emitPair(9, "$DIMEXE");
  emitPair(40, "0.0");
  emitPair(9, "$DIMTP");
  emitPair(40, "0.0");
  emitPair(9, "$DIMTM");
  emitPair(40, "0.0");
  emitPair(9, "$DIMTXT");
  emitPair(40, "0.1");
  emitPair(9, "$DIMCEN");
  emitPair(40, "0.09");
  emitPair(9, "$DIMTSZ");
  emitPair(40, "0.0");
  emitPair(9, "$DIMTOL");
  emitPair(70, "0");
  emitPair(9, "$DIMLIM");
  emitPair(70, "0");
  emitPair(9, "$DIMTIH");
  emitPair(70, "0");
  emitPair(9, "$DIMTOH");
  emitPair(70, "0");
  emitPair(9, "$DIMSE1");
  emitPair(70, "0");
  emitPair(9, "$DIMSE2");
  emitPair(70, "0");
  emitPair(9, "$DIMTAD");
  emitPair(70, "1");
  emitPair(9, "$DIMZIN");
  emitPair(70, "0");
  emitPair(9, "$DIMBLK");
  emitPair(1, "");
  emitPair(9, "$DIMASO");
  emitPair(70, "1");
  emitPair(9, "$DIMSHO");
  emitPair(70, "1");
  emitPair(9, "$DIMPOST");
  emitPair(1, "");
  emitPair(9, "$DIMAPOST");
  emitPair(1, "");
  emitPair(9, "$DIMALT");
  emitPair(70, "0");
  emitPair(9, "$DIMALTD");
  emitPair(70, "0");
  emitPair(9, "$DIMALTF");
  emitPair(40, "25.4");
  emitPair(9, "$DIMLFAC");
  emitPair(40, "1.0");
  emitPair(9, "$DIMTOFL");
  emitPair(70, "0");
  emitPair(9, "$DIMTVP");
  emitPair(40, "0.0");
  emitPair(9, "$DIMTIX");
  emitPair(70, "0");
  emitPair(9, "$DIMSOXD");
  emitPair(70, "0");
  emitPair(9, "$DIMSAH");
  emitPair(70, "0");
  emitPair(9, "$DIMBLK1");
  emitPair(1, "");
  emitPair(9, "$DIMBLK2");
  emitPair(1, "");
  emitPair(9, "$DIMSTYLE");
  emitPair(2, "Standard");
  emitPair(9, "$DIMCLRD");
  emitPair(70, "256");
  emitPair(9, "$DIMCLRE");
  emitPair(70, "256");
  emitPair(9, "$DIMCLRT");
  emitPair(70, "256");
  emitPair(9, "$DIMTFAC");
  emitPair(40, "1.0");
  emitPair(9, "$DIMGAP");
  emitPair(40, "0.09");
  emitPair(9, "$DIMJUST");
  emitPair(70, "0");
  emitPair(9, "$DIMSD1");
  emitPair(70, "0");
  emitPair(9, "$DIMSD2");
  emitPair(70, "0");
  emitPair(9, "$DIMTOLJ");
  emitPair(70, "1");
  emitPair(9, "$DIMTZIN");
  emitPair(70, "0");
  emitPair(9, "$DIMALTZ");
  emitPair(70, "0");
  emitPair(9, "$DIMALTTZ");
  emitPair(70, "0");
  emitPair(9, "$DIMUPT");
  emitPair(70, "0");
  emitPair(9, "$DIMDEC");
  emitPair(70, "4");
  emitPair(9, "$DIMTDEC");
  emitPair(70, "4");
  emitPair(9, "$DIMALTU");
  emitPair(70, "2");
  emitPair(9, "$DIMALTTD");
  emitPair(70, "2");
  emitPair(9, "$DIMTXSTY");
  emitPair(7, "Standard");
  emitPair(9, "$DIMAUNIT");
  emitPair(70, "0");
  emitPair(9, "$DIMADEC");
  emitPair(70, "0");
  emitPair(9, "$DIMALTRND");
  emitPair(40, "0.0");
  emitPair(9, "$DIMAZIN");
  emitPair(70, "0");
  emitPair(9, "$DIMDSEP");
  emitPair(70, "46");
  emitPair(9, "$DIMATFIT");
  emitPair(70, "3");
  emitPair(9, "$DIMFRAC");
  emitPair(70, "0");
  emitPair(9, "$DIMLDRBLK");
  emitPair(1, "");
  emitPair(9, "$DIMLUNIT");
  emitPair(70, "2");
  emitPair(9, "$DIMLWD");
  emitPair(70, "-2");
  emitPair(9, "$DIMLWE");
  emitPair(70, "-2");
  emitPair(9, "$DIMTMOVE");
  emitPair(70, "0");
  emitPair(9, "$HANDSEED");
  emitPair(5, handSeedBuf);
  emitPair(0, "ENDSEC");

  // DXF R13+: CLASSES is required (may be empty). See ezdxf "DXF File Structure" / Autodesk DXF reference.
  emitPair(0, "SECTION");
  emitPair(2, "CLASSES");
  emitPair(0, "ENDSEC");

  emitPair(0, "SECTION");
  emitPair(2, "TABLES");

  emitPair(0, "TABLE");
  emitPair(2, "LTYPE");
  emitPair(5, "3");
  emitPair(100, "AcDbSymbolTable");
  emitPair(70, "7");
  emitPair(0, "LTYPE");
  emitPair(5, "4");
  emitPair(330, "3");
  emitPair(100, "AcDbSymbolTableRecord");
  emitPair(100, "AcDbLinetypeTableRecord");
  emitPair(2, "ByBlock");
  emitPair(70, "0");
  emitPair(3, "");
  emitPair(72, "65");
  emitPair(73, "0");
  emitPair(40, "0.0");
  emitPair(0, "LTYPE");
  emitPair(5, "5");
  emitPair(330, "3");
  emitPair(100, "AcDbSymbolTableRecord");
  emitPair(100, "AcDbLinetypeTableRecord");
  emitPair(2, "ByLayer");
  emitPair(70, "0");
  emitPair(3, "");
  emitPair(72, "65");
  emitPair(73, "0");
  emitPair(40, "0.0");
  emitPair(0, "LTYPE");
  emitPair(5, "6");
  emitPair(330, "3");
  emitPair(100, "AcDbSymbolTableRecord");
  emitPair(100, "AcDbLinetypeTableRecord");
  emitPair(2, "Continuous");
  emitPair(70, "0");
  emitPair(3, "Solid line");
  emitPair(72, "65");
  emitPair(73, "0");
  emitPair(40, "0.0");
  emitPair(0, "LTYPE");
  emitPair(5, "7");
  emitPair(330, "3");
  emitPair(100, "AcDbSymbolTableRecord");
  emitPair(100, "AcDbLinetypeTableRecord");
  emitPair(2, "DASHED");
  emitPair(70, "0");
  emitPair(3, "Dashed __ __ __ __ __ __ __ __ __ __ __ __ __ __");
  emitPair(72, "65");
  emitPair(73, "2");
  emitPair(40, "0.75");
  emitPair(49, "0.5");
  emitPair(74, "0");
  emitPair(49, "-0.25");
  emitPair(74, "0");
  emitPair(0, "LTYPE");
  emitPair(5, "8");
  emitPair(330, "3");
  emitPair(100, "AcDbSymbolTableRecord");
  emitPair(100, "AcDbLinetypeTableRecord");
  emitPair(2, "HIDDEN");
  emitPair(70, "0");
  emitPair(3, "Hidden __ __ __ __ __ __ __ __ __ __ __ __ __ __ __ __ __");
  emitPair(72, "65");
  emitPair(73, "2");
  emitPair(40, "0.375");
  emitPair(49, "0.25");
  emitPair(74, "0");
  emitPair(49, "-0.125");
  emitPair(74, "0");
  emitPair(0, "LTYPE");
  emitPair(5, "9");
  emitPair(330, "3");
  emitPair(100, "AcDbSymbolTableRecord");
  emitPair(100, "AcDbLinetypeTableRecord");
  emitPair(2, "CENTER");
  emitPair(70, "0");
  emitPair(3, "Center ____ _ ____ _ ____ _ ____ _ ____ _ ____");
  emitPair(72, "65");
  emitPair(73, "4");
  emitPair(40, "2.0");
  emitPair(49, "1.25");
  emitPair(74, "0");
  emitPair(49, "-0.25");
  emitPair(74, "0");
  emitPair(49, "0.25");
  emitPair(74, "0");
  emitPair(49, "-0.25");
  emitPair(74, "0");
  emitPair(0, "LTYPE");
  emitPair(5, "A");
  emitPair(330, "3");
  emitPair(100, "AcDbSymbolTableRecord");
  emitPair(100, "AcDbLinetypeTableRecord");
  emitPair(2, "PHANTOM");
  emitPair(70, "0");
  emitPair(3, "Phantom ______  __  __  ______  __  __  ______  __  __  _");
  emitPair(72, "65");
  emitPair(73, "6");
  emitPair(40, "2.5");
  emitPair(49, "1.25");
  emitPair(74, "0");
  emitPair(49, "-0.25");
  emitPair(74, "0");
  emitPair(49, "0.25");
  emitPair(74, "0");
  emitPair(49, "-0.25");
  emitPair(74, "0");
  emitPair(49, "0.25");
  emitPair(74, "0");
  emitPair(49, "-0.25");
  emitPair(74, "0");
  emitPair(0, "ENDTAB");

  emitPair(0, "TABLE");
  emitPair(2, "STYLE");
  emitPair(5, "B");
  emitPair(100, "AcDbSymbolTable");
  emitPair(70, "1");
  emitPair(0, "STYLE");
  emitPair(5, "C");
  emitPair(100, "AcDbSymbolTableRecord");
  emitPair(100, "AcDbTextStyleTableRecord");
  emitPair(2, "Standard");
  emitPair(70, "0");
  emitPair(40, "0.0");
  emitPair(41, "1.0");
  emitPair(50, "0.0");
  emitPair(71, "0");
  emitPair(42, "2.5");
  emitPair(3, "txt");
  emitPair(0, "ENDTAB");

  emitPair(0, "TABLE");
  emitPair(2, "LAYER");
  emitPair(5, "2");
  emitPair(100, "AcDbSymbolTable");
  emitPair(70, std::to_string(static_cast<int>(std::max<size_t>(1, nLayerRows))));

  uint32_t layerRowHandle = 0x10;
  for (const std::string& lyr : layerNames) {
    char hbuf[16];
    std::snprintf(hbuf, sizeof(hbuf), "%X", layerRowHandle++);
    uint32_t lr = DxfRgbPackedFromAci(7);
    auto it = layerRgbHint.find(lyr);
    if (it != layerRgbHint.end())
      lr = it->second & 0xFFFFFFu;
    const int lac = DxfNearestAciFromRgbPacked(lr);

    const CadLayerRow* row = FindLayerRowDxfExport(st, lyr);
    std::string ltype6 = "Continuous";
    if (row && !row->linetype.empty()) {
      ltype6 = CadCanonicalLinetypeNameForDxf(row->linetype);
      if (ltype6.empty())
        ltype6 = "Continuous";
    }

    emitPair(0, "LAYER");
    emitPair(5, hbuf);
    emitPair(330, "2");
    emitPair(100, "AcDbSymbolTableRecord");
    emitPair(100, "AcDbLayerTableRecord");
    emitPair(2, lyr);
    emitPair(70, "0");
    emitPair(62, std::to_string(lac));
    emitPair(6, ltype6);
    emitPair(290, "1");
    emitPair(370, dxfLayerLineweight370Str(row));
    if (row)
      dxfEmitTransparency440IfNeeded(row->transparency);
    emitPair(390, plotStyleHandleHex(row ? row->plotStyleName : "Normal"));
  }

  emitPair(0, "ENDTAB");

  emitPair(0, "TABLE");
  emitPair(2, "VPORT");
  emitPair(5, hVportTab);
  emitPair(100, "AcDbSymbolTable");
  emitPair(70, "1");
  emitPair(0, "VPORT");
  emitPair(5, hVportAct);
  emitPair(100, "AcDbSymbolTableRecord");
  emitPair(100, "AcDbViewportTableRecord");
  emitPair(2, "*Active");
  emitPair(70, "0");
  emitPair(10, "0.0");
  emitPair(20, "0.0");
  emitPair(11, "1.0");
  emitPair(21, "1.0");
  emitPair(12, std::to_string(vCx));
  emitPair(22, std::to_string(vCy));
  emitPair(13, "0.0");
  emitPair(23, "0.0");
  emitPair(14, "10.0");
  emitPair(24, "10.0");
  emitPair(15, "10.0");
  emitPair(25, "10.0");
  emitPair(16, "0.0");
  emitPair(26, "0.0");
  emitPair(36, "1.0");
  emitPair(17, "0.0");
  emitPair(27, "0.0");
  emitPair(37, "0.0");
  emitPair(40, std::to_string(vViewH));
  emitPair(41, std::to_string(vAsp));
  emitPair(42, "50.0");
  emitPair(43, "0.0");
  emitPair(44, "0.0");
  emitPair(50, "0.0");
  emitPair(51, "0.0");
  emitPair(71, "0");
  emitPair(72, "100");
  emitPair(73, "1");
  emitPair(74, "3");
  emitPair(75, "0");
  emitPair(76, "0");
  emitPair(77, "0");
  emitPair(78, "0");
  emitPair(281, "0");
  emitPair(65, "1");
  emitPair(110, "0.0");
  emitPair(120, "0.0");
  emitPair(130, "0.0");
  emitPair(111, "1.0");
  emitPair(121, "0.0");
  emitPair(131, "0.0");
  emitPair(112, "0.0");
  emitPair(122, "1.0");
  emitPair(132, "0.0");
  emitPair(79, "0");
  emitPair(146, "0.0");
  emitPair(0, "ENDTAB");

  emitPair(0, "TABLE");
  emitPair(2, "VIEW");
  emitPair(5, hViewTab);
  emitPair(330, "0");
  emitPair(100, "AcDbSymbolTable");
  emitPair(70, "0");
  emitPair(0, "ENDTAB");

  emitPair(0, "TABLE");
  emitPair(2, "UCS");
  emitPair(5, hUcsTab);
  emitPair(330, "0");
  emitPair(100, "AcDbSymbolTable");
  emitPair(70, "0");
  emitPair(0, "ENDTAB");

  emitPair(0, "TABLE");
  emitPair(2, "APPID");
  emitPair(5, hAppidTab);
  emitPair(100, "AcDbSymbolTable");
  emitPair(70, "2");
  emitPair(0, "APPID");
  emitPair(5, hAppidAcad);
  emitPair(100, "AcDbSymbolTableRecord");
  emitPair(100, "AcDbRegAppTableRecord");
  emitPair(2, "ACAD");
  emitPair(70, "0");
  // Registered app id for survey-point identity XDATA (REQ-023).
  emitPair(0, "APPID");
  emitPair(5, hGoSurveyAppid);
  emitPair(100, "AcDbSymbolTableRecord");
  emitPair(100, "AcDbRegAppTableRecord");
  emitPair(2, "GOSURVEY");
  emitPair(70, "0");
  emitPair(0, "ENDTAB");

  emitPair(0, "TABLE");
  emitPair(2, "DIMSTYLE");
  emitPair(5, hDimTab);
  emitPair(100, "AcDbSymbolTable");
  emitPair(70, "1");
  emitPair(100, "AcDbDimStyleTable");
  emitPair(71, "1");
  emitPair(0, "DIMSTYLE");
  emitPair(105, hDimStd);
  emitPair(330, hDimTab);
  emitPair(100, "AcDbSymbolTableRecord");
  emitPair(100, "AcDbDimStyleTableRecord");
  emitPair(2, "Standard");
  emitPair(70, "0");
  emitPair(3, "");
  emitPair(40, "1.0");
  emitPair(41, "2.5");
  emitPair(42, "0.625");
  emitPair(43, "3.75");
  emitPair(44, "1.25");
  emitPair(45, "0.0");
  emitPair(46, "0.0");
  emitPair(47, "0.0");
  emitPair(48, "0.0");
  emitPair(140, "2.5");
  emitPair(141, "2.5");
  emitPair(142, "0.625");
  emitPair(143, "0.03937007874016");
  emitPair(144, "1.0");
  emitPair(145, "0.0");
  emitPair(146, "0.0");
  emitPair(147, "0.625");
  emitPair(148, "0.0");
  emitPair(71, "0");
  emitPair(72, "0");
  emitPair(73, "0");
  emitPair(74, "0");
  emitPair(75, "0");
  emitPair(0, "ENDTAB");

  emitPair(0, "TABLE");
  emitPair(2, "BLOCK_RECORD");
  emitPair(5, hBrTab);
  emitPair(100, "AcDbSymbolTable");
  emitPair(70, std::to_string(2 + dxfBlockDefIndices.size()));
  emitPair(0, "BLOCK_RECORD");
  emitPair(5, hBrModel);
  emitPair(100, "AcDbSymbolTableRecord");
  emitPair(100, "AcDbBlockTableRecord");
  emitPair(2, "*Model_Space");
  emitPair(70, "0");
  emitPair(280, "1");
  emitPair(281, "0");
  emitPair(0, "BLOCK_RECORD");
  emitPair(5, hBrPaper);
  emitPair(100, "AcDbSymbolTableRecord");
  emitPair(100, "AcDbBlockTableRecord");
  emitPair(2, "*Paper_Space");
  emitPair(70, "0");
  emitPair(280, "1");
  emitPair(281, "0");
  if (!paperH.empty())
    emitPair(340, DxfHex(paperH[0].layout));
  for (size_t i = 0; i < dxfBlockDefIndices.size(); ++i) {
    const CadBlockDefinition& def = st.drawing.blockDefs[dxfBlockDefIndices[i]];
    emitPair(0, "BLOCK_RECORD");
    emitPair(5, DxfHex(symBlockRecordBase + i));
    emitPair(330, hBrTab);
    emitPair(100, "AcDbSymbolTableRecord");
    emitPair(100, "AcDbBlockTableRecord");
    emitPair(2, def.name);
    emitPair(70, "0");
    emitPair(280, "1");
    emitPair(281, "0");
  }
  // Entity records are built here, once: the first layout's go in ENTITIES (as AutoCAD writes them),
  // every later layout's go inside its own BLOCK definition (AutoCAD puts them on the wrong sheet if
  // they are all in ENTITIES — measured with accoreconsole).
  std::vector<std::vector<DxfOutPair>> paperPairs(st.drawing.paperLayouts.size());
  size_t nPaperWritten = 0;
  size_t nPaperBlockRefsSkipped = 0;
  for (size_t li = 0; li < st.drawing.paperLayouts.size(); ++li) {
    uint64_t h = paperH[li].ent;
    DxfAppendPaperLayoutEntities(st, st.drawing.paperLayouts[li], DxfHex(paperH[li].br), layerRgbHint, layerHandleHex,
                                 dxfBlockDefNames, &h, &paperPairs[li], &nPaperWritten, &nPaperBlockRefsSkipped);
  }
  for (size_t li = 1; li < paperH.size(); ++li) {
    emitPair(0, "BLOCK_RECORD");
    emitPair(5, DxfHex(paperH[li].br));
    emitPair(100, "AcDbSymbolTableRecord");
    emitPair(100, "AcDbBlockTableRecord");
    emitPair(2, DxfPaperBlockName(li));
    emitPair(70, "0");
    emitPair(280, "1");
    emitPair(281, "0");
    emitPair(340, DxfHex(paperH[li].layout));
  }
  emitPair(0, "ENDTAB");

  emitPair(0, "ENDSEC");

  emitPair(0, "SECTION");
  emitPair(2, "BLOCKS");
  emitPair(0, "BLOCK");
  emitPair(5, hBlkM0);
  emitPair(330, hBrModel);
  emitPair(100, "AcDbEntity");
  emitPair(8, "0");
  emitPair(100, "AcDbBlockBegin");
  emitPair(2, "*Model_Space");
  emitPair(70, "0");
  emitPair(10, "0.0");
  emitPair(20, "0.0");
  emitPair(30, "0.0");
  emitPair(3, "*Model_Space");
  emitPair(0, "ENDBLK");
  emitPair(5, hBlkM1);
  emitPair(330, hBrModel);
  emitPair(100, "AcDbEntity");
  emitPair(8, "0");
  emitPair(100, "AcDbBlockEnd");
  emitPair(0, "BLOCK");
  emitPair(5, hBlkP0);
  emitPair(330, hBrPaper);
  emitPair(100, "AcDbEntity");
  emitPair(8, "0");
  emitPair(100, "AcDbBlockBegin");
  emitPair(2, "*Paper_Space");
  emitPair(70, "0");  // AutoCAD audits flag 1 here as an "invalid anonymous block"
  emitPair(10, "0.0");
  emitPair(20, "0.0");
  emitPair(30, "0.0");
  emitPair(3, "*Paper_Space");
  emitPair(0, "ENDBLK");
  emitPair(5, hBlkP1);
  emitPair(330, hBrPaper);
  emitPair(100, "AcDbEntity");
  emitPair(8, "0");
  emitPair(100, "AcDbBlockEnd");
  for (size_t li = 1; li < paperH.size(); ++li) {
    emitPair(0, "BLOCK");
    emitPair(5, DxfHex(paperH[li].b0));
    emitPair(330, DxfHex(paperH[li].br));
    emitPair(100, "AcDbEntity");
    emitPair(8, "0");
    emitPair(100, "AcDbBlockBegin");
    emitPair(2, DxfPaperBlockName(li));
    emitPair(70, "0");
    emitPair(10, "0.0");
    emitPair(20, "0.0");
    emitPair(30, "0.0");
    emitPair(3, DxfPaperBlockName(li));
    for (const DxfOutPair& pp : paperPairs[li])
      emitPair(pp.code, pp.value);
    emitPair(0, "ENDBLK");
    emitPair(5, DxfHex(paperH[li].b1));
    emitPair(330, DxfHex(paperH[li].br));
    emitPair(100, "AcDbEntity");
    emitPair(8, "0");
    emitPair(100, "AcDbBlockEnd");
  }
  for (size_t i = 0; i < dxfBlockDefIndices.size(); ++i) {
    const CadBlockDefinition& def = st.drawing.blockDefs[dxfBlockDefIndices[i]];
    const std::string recordHandle = dxfBlockRecordHandleByName[def.name];
    emitPair(0, "BLOCK");
    emitPair(5, DxfHex(userBlockHandleBase + 2ull * i));
    emitPair(330, recordHandle);
    emitPair(100, "AcDbEntity");
    emitPair(8, "0");
    emitPair(100, "AcDbBlockBegin");
    emitPair(2, def.name);
    emitPair(70, "0");
    emitPair(10, std::to_string(def.baseX));
    emitPair(20, std::to_string(def.baseY));
    emitPair(30, std::to_string(def.baseZ));
    emitPair(3, def.name);
    for (const DxfOutPair& pp : blockDefinitionPairs[i])
      emitPair(pp.code, pp.value);
    emitPair(0, "ENDBLK");
    emitPair(5, DxfHex(userBlockHandleBase + 2ull * i + 1ull));
    emitPair(330, recordHandle);
    emitPair(100, "AcDbEntity");
    emitPair(8, "0");
    emitPair(100, "AcDbBlockEnd");
  }
  emitPair(0, "ENDSEC");

  emitPair(0, "SECTION");
  emitPair(2, "ENTITIES");

  const double ox = st.drawing.worldDocumentOriginX;
  const double oy = st.drawing.worldDocumentOriginY;
  auto worldX = [&](double lx) { return static_cast<double>(lx) + ox; };
  auto worldY = [&](double ly) { return static_cast<double>(ly) + oy; };

  // Group 210 is written at FULL double precision, not through `std::to_string` like every other
  // number here (REQ-312). It is the one value in a DXF whose error is ANGULAR rather than
  // positional: the reader rebuilds the entity's whole coordinate frame from it, and an angular
  // error of dTheta moves a point R from the world origin by about R * dTheta. At state-plane
  // magnitude R is ~1e6, so the six decimals that are ample for a coordinate are not remotely
  // enough for a direction.
  //
  // Measured over 400,000 random normals with centres out to +/-2e6, worst case:
  //     six decimals (std::to_string)          65.4       ft   - fails REQ-101 by ~6500x
  //     %.9g          (round-trips a float)     0.009     ft   - inside +/-0.01, with no margin
  //     %.17g         (round-trips a double)    0.00000086 ft  - what this uses
  // %.9g is not enough because the READER parses to double: nine digits identify the float but not
  // the double the reader ends up holding, and that residual is an angle too.
  //
  // Flat curves never reach this - they emit the literal "0.0"/"0.0"/"1.0" below, unchanged, so no
  // existing DXF changes by a byte.
  auto extrusionText = [](double v) {
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%.17g", v);
    return std::string(buf);
  };

  // A curve's group 10/20/30 in the OCS its group 210 implies (REQ-312).
  //
  // Group 210 does not merely annotate a world point with a direction: it makes the entity's own
  // coordinates OBJECT-coordinate values, in the Arbitrary Axis Algorithm frame built from the
  // normal. Writing world coordinates alongside a non-+Z 210 would describe a different circle to
  // every other DXF consumer. `ucs::FromNormal` IS that algorithm (REQ-311, D-2026-08-31-e), and
  // for a +Z normal it returns the world axes exactly - so a flat curve's OCS point is its world
  // point, bit for bit, and the flat path below is unchanged.
  auto ocsPointOf = [](double wx, double wy, double wz, double nx, double ny, double nz) {
    ucs::Ucs frame;
    if (!ucs::FromNormal({0.0, 0.0, 0.0}, {nx, ny, nz}, &frame))
      return ray3d::Vec3{wx, wy, wz};  // refused upstream; never a silent garbage frame (REQ-201)
    return ucs::WorldToUcs(frame, {wx, wy, wz});
  };
  // Common DXF entity header: handle, model-space owner, AcDbEntity subclass, layer, linetype, color, lineweight, transparency.
  auto emitEntityHeader = [&](const char* hb, const std::string& layer8, const EntityAttributes& at,
                               int aci, const CadLayerRow* lyr) {
    emitPair(5, hb);
    emitPair(330, hBrModel);
    emitPair(100, "AcDbEntity");
    emitPair(8, layer8);
    emitPair(6, DxfExportEntityLtype6(at));
    emitPair(62, std::to_string(aci));
    emitPair(370, dxfEntityLineweight370Str(at));
    if (!at.plotStyleName.empty())
      emitPair(390, plotStyleHandleHex(at.plotStyleName));
    dxfEmitTransparency440IfNeeded(EffectiveEntityTransparency01(at, lyr));
  };

  uint64_t entHandle = entityHandleStart;
  for (size_t i = 0; i < nSeg; ++i) {
    char hb[24];
    std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
    const CadLineRecord ln = st.drawing.line(i);
    const float x0 = static_cast<float>(ln.x0);
    const float y0 = static_cast<float>(ln.y0);
    const float z0 = static_cast<float>(ln.z0);
    const float x1 = static_cast<float>(ln.x1);
    const float y1 = static_cast<float>(ln.y1);
    const float z1 = static_cast<float>(ln.z1);
    EntityAttributes at{};
    if (i < st.drawing.userLineAttrs.size())
      at = st.drawing.userLineAttrs[i];
    const uint32_t rgb =
        AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu;
    const int entAci = DxfNearestAciFromRgbPacked(rgb);

    const std::string layer8 = at.layer.empty() ? std::string("0") : at.layer;
    const CadLayerRow* lyr = FindLayerRowDxfExport(st, layer8);

    emitPair(0, "LINE");
    emitEntityHeader(hb, layer8, at, entAci, lyr);
    emitPair(100, "AcDbLine");
    emitPair(10, std::to_string(worldX(x0)));
    emitPair(20, std::to_string(worldY(y0)));
    emitPair(30, std::to_string(static_cast<double>(z0)));
    emitPair(11, std::to_string(worldX(x1)));
    emitPair(21, std::to_string(worldY(y1)));
    emitPair(31, std::to_string(static_cast<double>(z1)));
    emitPair(210, "0.0");
    emitPair(220, "0.0");
    emitPair(230, "1.0");
  }

  for (size_t ci = 0; ci < nCirc; ++ci) {
    char hb[24];
    std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
    EntityAttributes at{};
    if (ci < st.drawing.userCircleAttrs.size())
      at = st.drawing.userCircleAttrs[ci];
    const uint32_t rgb =
        AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu;
    const int entAci = DxfNearestAciFromRgbPacked(rgb);
    const CadCircleRecord circle = st.drawing.circle(ci);
    const float cx = static_cast<float>(circle.cx);
    const float cy = static_cast<float>(circle.cy);
    const float cz = static_cast<float>(circle.cz);
    const float rr = static_cast<float>(circle.r);

    const std::string layer8 = at.layer.empty() ? std::string("0") : at.layer;
    const CadLayerRow* lyr = FindLayerRowDxfExport(st, layer8);

    float cnx = kFlatNormalX;
    float cny = kFlatNormalY;
    float cnz = kFlatNormalZ;
    CircleNormalAt(st.drawing.userCircleNormals, ci, &cnx, &cny, &cnz);
    const bool circFlat = IsFlatNormal(cnx, cny, cnz);
    const ray3d::Vec3 p10 =
        circFlat ? ray3d::Vec3{worldX(cx), worldY(cy), static_cast<double>(cz)}
                 : ocsPointOf(worldX(cx), worldY(cy), static_cast<double>(cz), static_cast<double>(cnx),
                              static_cast<double>(cny), static_cast<double>(cnz));

    emitPair(0, "CIRCLE");
    emitEntityHeader(hb, layer8, at, entAci, lyr);
    emitPair(100, "AcDbCircle");
    emitPair(10, std::to_string(p10.x));
    emitPair(20, std::to_string(p10.y));
    emitPair(30, std::to_string(p10.z));  // elevation (REQ-057), absolute; OCS Z when tilted
    emitPair(40, std::to_string(static_cast<double>(rr)));
    if (circFlat) {
      emitPair(210, "0.0");
      emitPair(220, "0.0");
      emitPair(230, "1.0");
    } else {
      emitPair(210, extrusionText(static_cast<double>(cnx)));
      emitPair(220, extrusionText(static_cast<double>(cny)));
      emitPair(230, extrusionText(static_cast<double>(cnz)));
    }
  }

  // Arcs (#63). The exporter named `userArcs` nowhere, so every arc GoSurvey ever wrote to a DXF was
  // silently absent from the file — REQ-204's "an entity type silently dropped by an exporter with
  // no branch for it", found by the oracle written to find it.
  //
  // The angles themselves come from `DxfArcToWrite` — including the counter-clockwise direction
  // trap, which lives next to the code that handles it (issue #111).
  for (size_t ai = 0; ai < st.drawing.userArcs.size(); ++ai) {
    char hb[24];
    std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
    const CadArc& arc = st.drawing.userArcs[ai];
    EntityAttributes at{};
    if (ai < st.drawing.userArcAttrs.size())
      at = st.drawing.userArcAttrs[ai];
    const uint32_t rgb = AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu;
    const int entAci = DxfNearestAciFromRgbPacked(rgb);

    const std::string layer8 = at.layer.empty() ? std::string("0") : at.layer;
    const CadLayerRow* lyr = FindLayerRowDxfExport(st, layer8);

    // The one answer to what arc this file states — the same one the header extents above were
    // swept from (issue #111).
    const DxfArcAsWritten aw = DxfArcToWrite(arc);

    // Groups 50/51 need no adjustment for a tilted arc: `DxfArcToWrite` measures them in the arc's
    // own frame, `ucs::FromNormal(centre, normal)`, and the OCS shares that frame's AXES - it
    // differs only in where its origin sits, which an angle about the centre cannot see.
    const bool arcFlat = IsFlatNormal(arc.nx, arc.ny, arc.nz);
    const ray3d::Vec3 a10 =
        arcFlat ? ray3d::Vec3{worldX(arc.cx), worldY(arc.cy), static_cast<double>(arc.z)}
                : ocsPointOf(worldX(arc.cx), worldY(arc.cy), static_cast<double>(arc.z),
                             static_cast<double>(arc.nx), static_cast<double>(arc.ny),
                             static_cast<double>(arc.nz));

    emitPair(0, "ARC");
    emitEntityHeader(hb, layer8, at, entAci, lyr);
    emitPair(100, "AcDbCircle");
    emitPair(10, std::to_string(a10.x));
    emitPair(20, std::to_string(a10.y));
    emitPair(30, std::to_string(a10.z));  // elevation (REQ-057), absolute; OCS Z when tilted
    emitPair(40, std::to_string(static_cast<double>(arc.r)));
    if (arcFlat) {
      emitPair(210, "0.0");
      emitPair(220, "0.0");
      emitPair(230, "1.0");
    } else {
      emitPair(210, extrusionText(static_cast<double>(arc.nx)));
      emitPair(220, extrusionText(static_cast<double>(arc.ny)));
      emitPair(230, extrusionText(static_cast<double>(arc.nz)));
    }
    emitPair(100, "AcDbArc");
    emitPair(50, aw.startDeg);
    emitPair(51, aw.endDeg);
  }

  // Native SPLINE entities preserve the standard degree, knot, control, weight and fit arrays.
  for (size_t si = 0; si < st.drawing.cadSplines.size(); ++si) {
    const CadSpline& s = st.drawing.cadSplines[si];
    if (!spline::Validate(s).empty()) continue;
    char hb[24];
    std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
    EntityAttributes at{};
    if (si < st.drawing.cadSplineAttrs.size()) at = st.drawing.cadSplineAttrs[si];
    const uint32_t rgb = AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu;
    const int entAci = DxfNearestAciFromRgbPacked(rgb);
    const std::string layer8 = at.layer.empty() ? std::string("0") : at.layer;
    const CadLayerRow* lyr = FindLayerRowDxfExport(st, layer8);
    emitPair(0, "SPLINE");
    emitEntityHeader(hb, layer8, at, entAci, lyr);
    emitPair(100, "AcDbSpline");
    emitPair(70, std::to_string((s.periodic ? 3 : 0) | (!s.weights.empty() ? 4 : 0)));
    emitPair(71, std::to_string(s.degree));
    emitPair(72, std::to_string(s.knots.size()));
    emitPair(73, std::to_string(s.ctrl.size()));
    emitPair(74, std::to_string(s.fit.size()));
    for (double knot : s.knots) emitDoublePair(40, knot);
    for (size_t i = 0; i < s.ctrl.size(); ++i) {
      emitDoublePair(10, worldX(s.ctrl[i].x));
      emitDoublePair(20, worldY(s.ctrl[i].y));
      emitDoublePair(30, s.ctrl[i].z);
    }
    if (!s.weights.empty()) for (double weight : s.weights) emitDoublePair(41, weight);
    for (const auto& p : s.fit) {
      emitDoublePair(11, worldX(p.x));
      emitDoublePair(21, worldY(p.y));
      emitDoublePair(31, p.z);
    }
  }

  for (size_t pi = 0; pi < st.drawing.cadPoints.size(); ++pi) {
    const CadPoint& p = st.drawing.cadPoints[pi];
    char hb[24];
    std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
    EntityAttributes at{};
    if (pi < st.drawing.cadPointAttrs.size()) at = st.drawing.cadPointAttrs[pi];
    const uint32_t rgb = AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu;
    const int entAci = DxfNearestAciFromRgbPacked(rgb);
    const std::string layer8 = at.layer.empty() ? std::string("0") : at.layer;
    const CadLayerRow* lyr = FindLayerRowDxfExport(st, layer8);
    emitPair(0, "POINT");
    emitEntityHeader(hb, layer8, at, entAci, lyr);
    emitPair(100, "AcDbPoint");
    emitPair(10, std::to_string(worldX(p.x)));
    emitPair(20, std::to_string(worldY(p.y)));
    emitPair(30, std::to_string(p.z));
    emitPair(210, "0.0");
    emitPair(220, "0.0");
    emitPair(230, "1.0");
  }

  // Ellipses (#63), dropped the same way and by the same omission. Group 11/21/31 is the major-axis
  // ENDPOINT RELATIVE TO THE CENTRE — a vector, not a point — so it takes no document-origin shift,
  // unlike the centre above. `CadEllipse` holds no parameter range, so every ellipse it can describe
  // is a full one: 41/42 span exactly one turn. A trimmed ELLIPSE read from another program is
  // tessellated on import and never reaches this store (TASK-114 DEBT-1).
  for (size_t ei = 0; ei < st.drawing.userEllipses.size(); ++ei) {
    char hb[24];
    std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
    const CadEllipse& el = st.drawing.userEllipses[ei];
    EntityAttributes at{};
    if (ei < st.drawing.userEllAttrs.size())
      at = st.drawing.userEllAttrs[ei];
    const uint32_t rgb = AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu;
    const int entAci = DxfNearestAciFromRgbPacked(rgb);

    const std::string layer8 = at.layer.empty() ? std::string("0") : at.layer;
    const CadLayerRow* lyr = FindLayerRowDxfExport(st, layer8);

    emitPair(0, "ELLIPSE");
    emitEntityHeader(hb, layer8, at, entAci, lyr);
    emitPair(100, "AcDbEllipse");
    // The one answer to what ellipse this file states — the same one the header extents
    // above were swept from (issue #113).
    const DxfEllipseAsWritten ewEmit = DxfEllipseToWrite(el);
    emitPair(10, std::to_string(worldX(el.cx)));
    emitPair(20, std::to_string(worldY(el.cy)));
    emitPair(30, std::to_string(static_cast<double>(el.z)));  // elevation (REQ-057), absolute
    if (EllipseIsFlat(el)) {
      emitPair(11, std::to_string(static_cast<double>(ewEmit.majVx)));
      emitPair(21, std::to_string(static_cast<double>(ewEmit.majVy)));
      emitPair(31, "0.0");
      emitPair(210, "0.0");
      emitPair(220, "0.0");
      emitPair(230, "1.0");
    } else {
      // A tilted ellipse (GitHub #531). DXF states an ELLIPSE's centre (10/20/30) and its major axis
      // relative to that centre (11/21/31) in WORLD axes, with 210 naming the plane — unlike an
      // LWPOLYLINE, which is written in its own OCS. So the stored in-plane major axis is turned
      // back into world here, through the ellipse's own frame, and the normal is written as it is.
      const ucs::Ucs plane = CurvePlane(el);
      const ray3d::Vec3 centreW = ucs::PlaneToWorld(plane, ucs::Point2D{0.0, 0.0});
      const ray3d::Vec3 majW = ucs::PlaneToWorld(
          plane, ucs::Point2D{static_cast<double>(ewEmit.majVx), static_cast<double>(ewEmit.majVy)});
      emitPair(11, std::to_string(majW.x - centreW.x));
      emitPair(21, std::to_string(majW.y - centreW.y));
      emitPair(31, std::to_string(majW.z - centreW.z));
      emitPair(210, std::to_string(static_cast<double>(el.nx)));
      emitPair(220, std::to_string(static_cast<double>(el.ny)));
      emitPair(230, std::to_string(static_cast<double>(el.nz)));
    }
    emitPair(40, std::to_string(static_cast<double>(ewEmit.ratio)));
    // Groups 41/42 are the start and end parameter of the span actually drawn — a full turn for a
    // closed ellipse, which is what every ellipse was before an elliptical ARC could exist
    // (GitHub #520 follow-up). Written from the entity rather than assumed, or the arc of a cut that
    // runs off a pipe's end would export as the whole ellipse it was cut from.
    if (EllipseIsFullTurn(el)) {
      emitPair(41, "0.0");
      emitPair(42, std::to_string(2.0 * kPi));
    } else {
      emitPair(41, std::to_string(static_cast<double>(el.startRad)));
      emitPair(42, std::to_string(static_cast<double>(el.startRad) + static_cast<double>(el.sweepRad)));
    }
  }

  // Polylines — including every RECT, which is stored as a 4-vertex closed polyline (REQ-053). Before this
  // the exporter had no LWPOLYLINE branch at all, so polylines were dropped from the DXF without a word.
  size_t nPolyOut = 0;
  {
    // Writes vertices [vStart, vEndIncl] of a polyline as one LWPOLYLINE, `closed` decided by the
    // caller (the whole-polyline path passes the real flag; a split-off run is never closed — REQ-325
    // / ADR-053 increment 4 does not attempt to preserve closure through a tilted-segment split).
    // Bulge is carried for whichever straight/flat-curved vertices fall in this range; a tilted one
    // never does, by construction of the caller that decides the range.
    // The world vertices of a run, and the plane they lie in — what decides HOW the run is written
    // (GitHub #521). Three answers: flat (every Z the same), planar on some other plane, or not
    // planar at all.
    struct RunPlane {
      bool flat = false;        ///< every vertex at one Z: the LWPOLYLINE this writer always wrote
      bool planar = false;      ///< all vertices within tolerance of one plane
      ray3d::Vec3 normal{0, 0, 1};
    };
    auto runWorldVerts = [&](int vStart, int vEndIncl) {
      std::vector<ray3d::Vec3> w;
      w.reserve(static_cast<size_t>(vEndIncl - vStart + 1));
      for (int vi = vStart; vi <= vEndIncl; ++vi)
        w.push_back(ray3d::Vec3{worldX(st.drawing.vertex(static_cast<size_t>(vi)).x),
                                worldY(st.drawing.vertex(static_cast<size_t>(vi)).y),
                                static_cast<double>(st.drawing.vertex(static_cast<size_t>(vi)).z)});
      return w;
    };
    /// \p curvedOutOfPlane says a segment of this run turns in a plane that is not level — a circle
    /// standing on edge has both its VERTICES at one Z while the arc between them rises out of XY,
    /// so vertex heights alone cannot answer "is this flat?" (GitHub #521).
    auto classifyRunPlane = [&](const std::vector<ray3d::Vec3>& w, const ray3d::Vec3& preferred,
                                bool curvedOutOfPlane) {
      RunPlane rp;
      if (w.size() < 2)
        return rp;
      double zMin = w[0].z, zMax = w[0].z, size = 0.0;
      for (const ray3d::Vec3& p : w) {
        zMin = std::min(zMin, p.z);
        zMax = std::max(zMax, p.z);
        size = std::max(size, ray3d::Length(ray3d::Sub(p, w[0])));
      }
      const double tol = std::max(1e-7 * std::max(size, 1.0), 1e-9);
      if (zMax - zMin <= tol && !curvedOutOfPlane) {
        rp.flat = true;
        rp.planar = true;
        rp.normal = ray3d::Vec3{0, 0, 1};
        return rp;
      }
      // The polyline's own stored normal is preferred when it has one (a SECTION outline carries its
      // cut plane, REQ-325), because it is the exact plane rather than one re-derived from rounded
      // vertices. Newell's normal otherwise, which needs no three points chosen by hand.
      ray3d::Vec3 n = preferred;
      if (!(ray3d::Length(n) > 1e-12)) {
        ray3d::Vec3 acc{};
        for (size_t i = 0; i < w.size(); ++i) {
          const ray3d::Vec3& a = w[i];
          const ray3d::Vec3& b = w[(i + 1) % w.size()];
          acc.x += (a.y - b.y) * (a.z + b.z);
          acc.y += (a.z - b.z) * (a.x + b.x);
          acc.z += (a.x - b.x) * (a.y + b.y);
        }
        n = acc;
      }
      if (!(ray3d::Length(n) > 1e-12))
        return rp;  // collinear and not level: no plane to name, so it goes out as a 3D polyline
      n = ray3d::Normalize(n);
      for (const ray3d::Vec3& p : w)
        if (std::fabs(ray3d::Dot(ray3d::Sub(p, w[0]), n)) > tol)
          return rp;  // genuinely 3D
      if (std::fabs(std::fabs(n.z) - 1.0) <= 1e-12 && !curvedOutOfPlane) {
        rp.flat = true;  // a level plane IS the flat case, whichever way the normal was derived
        rp.planar = true;
        rp.normal = ray3d::Vec3{0, 0, 1};
        return rp;
      }
      rp.planar = true;
      rp.normal = n;
      return rp;
    };

    /// A run that is planar but NOT level: one LWPOLYLINE in its own OCS, which is how AutoCAD
    /// writes it and what round-trips exactly (GitHub #521). Before this, group 38 took the first
    /// vertex's Z, the extrusion stayed (0,0,1) and the vertices were the XY projection — a vertical
    /// section came back as a zero-area sliver.
    auto emitPolylineRunOcs = [&](int vStart, int vEndIncl, bool closed, const EntityAttributes& at,
                                  const std::vector<ray3d::Vec3>& w, const ray3d::Vec3& normal) {
      const uint32_t rgb = AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu;
      const std::string layer8 = at.layer.empty() ? std::string("0") : at.layer;
      const CadLayerRow* lyr = FindLayerRowDxfExport(st, layer8);
      char hb[24];
      std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
      DxfLwPolylineRecord rec;
      rec.handleHex = hb;
      rec.ownerHandleHex = hBrModel;
      rec.layer = layer8;
      rec.linetype = DxfExportEntityLtype6(at);
      rec.colorAci = std::to_string(DxfNearestAciFromRgbPacked(rgb));
      rec.lineweight370 = dxfEntityLineweight370Str(at);
      rec.hasTransparency =
          dxfTransparency440Str(EffectiveEntityTransparency01(at, lyr), &rec.transparency440);
      rec.closed = closed;
      rec.extrusionX = std::to_string(normal.x);
      rec.extrusionY = std::to_string(normal.y);
      rec.extrusionZ = std::to_string(normal.z);
      double elev = 0.0;
      rec.vertices.reserve(w.size());
      for (size_t i = 0; i < w.size(); ++i) {
        ray3d::Vec3 o{};
        if (!DxfWorldToOcs(w[i].x, w[i].y, w[i].z, normal.x, normal.y, normal.z, &o))
          return false;
        if (i == 0)
          elev = o.z;
        rec.vertices.emplace_back(std::to_string(o.x), std::to_string(o.y));
      }
      rec.elevation38 = std::to_string(elev);
      bool anyBulge = false;
      for (int vi = vStart; vi <= vEndIncl && vi < static_cast<int>(st.drawing.userPolylineVertsBulge.size()); ++vi)
        if (st.drawing.userPolylineVertsBulge[static_cast<size_t>(vi)] != 0.0f) { anyBulge = true; break; }
      if (anyBulge) {
        rec.bulges.reserve(w.size());
        for (int vi = vStart; vi <= vEndIncl; ++vi) {
          const float b = vi < static_cast<int>(st.drawing.userPolylineVertsBulge.size())
                              ? st.drawing.userPolylineVertsBulge[static_cast<size_t>(vi)] : 0.0f;
          rec.bulges.push_back(b == 0.0f ? std::string("0") : std::to_string(static_cast<double>(b)));
        }
      }
      emitLwPolylineRecord(rec);
      ++nPolyOut;
      return true;
    };

    /// A run that is not planar at all: the 3D `POLYLINE` / `VERTEX` / `SEQEND` triple, the only DXF
    /// entity that carries a Z per vertex (GitHub #521). Group 70 bit 8 marks it 3D; a 3D polyline
    /// has no bulge, so a curved segment cannot arrive here — one that is curved is planar by
    /// construction and took the OCS path above.
    auto emitPolyline3d = [&](bool closed, const EntityAttributes& at, const std::vector<ray3d::Vec3>& w) {
      const uint32_t rgb = AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu;
      const std::string layer8 = at.layer.empty() ? std::string("0") : at.layer;
      const CadLayerRow* lyr = FindLayerRowDxfExport(st, layer8);
      std::string transparency;
      const bool hasTransparency =
          dxfTransparency440Str(EffectiveEntityTransparency01(at, lyr), &transparency);
      const std::string ltype = DxfExportEntityLtype6(at);
      const std::string aci = std::to_string(DxfNearestAciFromRgbPacked(rgb));
      const std::string lw370 = dxfEntityLineweight370Str(at);
      char hb[24];
      std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
      emitPair(0, "POLYLINE");
      emitPair(5, hb);
      emitPair(330, hBrModel);
      emitPair(100, "AcDbEntity");
      emitPair(8, layer8);
      emitPair(6, ltype);
      emitPair(62, aci);
      emitPair(370, lw370);
      if (hasTransparency)
        emitPair(440, transparency);
      emitPair(100, "AcDb3dPolyline");
      emitPair(66, "1");  // vertices follow
      emitPair(10, "0.0");
      emitPair(20, "0.0");
      emitPair(30, "0.0");
      emitPair(70, closed ? "9" : "8");  // bit 8: 3D polyline; bit 1: closed
      for (const ray3d::Vec3& p : w) {
        char vhb[24];
        std::snprintf(vhb, sizeof(vhb), "%llX", static_cast<unsigned long long>(entHandle++));
        emitPair(0, "VERTEX");
        emitPair(5, vhb);
        emitPair(330, hb);
        emitPair(100, "AcDbEntity");
        emitPair(8, layer8);
        emitPair(100, "AcDbVertex");
        emitPair(100, "AcDb3dPolylineVertex");
        emitPair(10, std::to_string(p.x));
        emitPair(20, std::to_string(p.y));
        emitPair(30, std::to_string(p.z));
        emitPair(70, "32");  // bit 32: a 3D polyline vertex
      }
      char shb[24];
      std::snprintf(shb, sizeof(shb), "%llX", static_cast<unsigned long long>(entHandle++));
      emitPair(0, "SEQEND");
      emitPair(5, shb);
      emitPair(330, hb);
      emitPair(100, "AcDbEntity");
      emitPair(8, layer8);
      ++nPolyOut;
    };

    auto emitPolylineRun = [&](int vStart, int vEndIncl, bool closed, const EntityAttributes& at) {
      if (vEndIncl - vStart < 1)
        return;
      // GitHub #521: a run that is not level is written in its own plane (or as a 3D polyline),
      // instead of being flattened onto XY at the first vertex's elevation.
      {
        const std::vector<ray3d::Vec3> w = runWorldVerts(vStart, vEndIncl);
        ray3d::Vec3 stored{};
        bool curved = false;
        for (int vi = vStart; vi <= vEndIncl; ++vi) {
          const size_t k = static_cast<size_t>(vi) * 3;
          if (k + 2 >= st.drawing.userPolylineVertsNormal.size())
            continue;
          if (IsFlatNormal(st.drawing.userPolylineVertsNormal[k], st.drawing.userPolylineVertsNormal[k + 1],
                           st.drawing.userPolylineVertsNormal[k + 2]))
            continue;
          stored = ray3d::Vec3{st.drawing.userPolylineVertsNormal[k], st.drawing.userPolylineVertsNormal[k + 1],
                               st.drawing.userPolylineVertsNormal[k + 2]};
          if (vi < static_cast<int>(st.drawing.userPolylineVertsBulge.size()) &&
              st.drawing.userPolylineVertsBulge[static_cast<size_t>(vi)] != 0.0f)
            curved = true;  // an arc that turns out of the level plane (GitHub #521)
        }
        const RunPlane rp = classifyRunPlane(w, stored, curved);
        if (!rp.flat) {
          if (rp.planar && emitPolylineRunOcs(vStart, vEndIncl, closed, at, w, rp.normal))
            return;
          emitPolyline3d(closed, at, w);
          return;
        }
      }
      const uint32_t rgb = AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu;
      const std::string layer8 = at.layer.empty() ? std::string("0") : at.layer;
      const CadLayerRow* lyr = FindLayerRowDxfExport(st, layer8);
      char hb[24];
      std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
      DxfLwPolylineRecord rec;
      rec.handleHex = hb;
      rec.ownerHandleHex = hBrModel;
      rec.layer = layer8;
      rec.linetype = DxfExportEntityLtype6(at);
      rec.colorAci = std::to_string(DxfNearestAciFromRgbPacked(rgb));
      rec.lineweight370 = dxfEntityLineweight370Str(at);
      rec.hasTransparency =
          dxfTransparency440Str(EffectiveEntityTransparency01(at, lyr), &rec.transparency440);
      rec.closed = closed;
      // LWPOLYLINE carries ONE elevation (group 38) for the whole polyline, so a genuinely 3D
      // polyline cannot round-trip through it — the first vertex's Z is written and the rest are
      // dropped. Recorded as technical debt in the TASK-034 log: carrying per-vertex Z needs the
      // 3D POLYLINE/VERTEX entity pair, which is its own change.
      rec.elevation38 = std::to_string(static_cast<double>(st.drawing.vertex(static_cast<size_t>(vStart)).z));
      rec.vertices.reserve(static_cast<size_t>(vEndIncl - vStart + 1));
      for (int vi = vStart; vi <= vEndIncl; ++vi)
        rec.vertices.emplace_back(std::to_string(worldX(st.drawing.vertex(static_cast<size_t>(vi)).x)),
                                  std::to_string(worldY(st.drawing.vertex(static_cast<size_t>(vi)).y)));
      // REQ-316 / ADR-047: per-vertex bulge (group 42). Only emitted when this run has any curved
      // segment; a straight run writes no group 42 and round-trips exactly as before.
      {
        bool anyBulge = false;
        for (int vi = vStart; vi <= vEndIncl && vi < static_cast<int>(st.drawing.userPolylineVertsBulge.size()); ++vi)
          if (st.drawing.userPolylineVertsBulge[static_cast<size_t>(vi)] != 0.0f) { anyBulge = true; break; }
        if (anyBulge) {
          rec.bulges.reserve(static_cast<size_t>(vEndIncl - vStart + 1));
          for (int vi = vStart; vi <= vEndIncl; ++vi) {
            const float b = vi < static_cast<int>(st.drawing.userPolylineVertsBulge.size())
                                ? st.drawing.userPolylineVertsBulge[static_cast<size_t>(vi)] : 0.0f;
            rec.bulges.push_back(b == 0.0f ? std::string("0") : std::to_string(static_cast<double>(b)));
          }
        }
      }
      emitLwPolylineRecord(rec);
      ++nPolyOut;
    };

    // REQ-325 / ADR-053 increment 4: writes one tilted curved segment (a `CadArc` derived from its
    // two polyline vertices, not a stored entity) as its own ARC, reusing the exact tilted-ARC
    // groups the real userArcs loop above writes — so a re-imported file, re-`JOIN`ed, produces the
    // identical plane REQ-312's own math already trusts.
    auto emitSyntheticArc = [&](const CadArc& arc, const EntityAttributes& at) {
      char hb[24];
      std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
      const uint32_t rgb = AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu;
      const int entAci = DxfNearestAciFromRgbPacked(rgb);
      const std::string layer8 = at.layer.empty() ? std::string("0") : at.layer;
      const CadLayerRow* lyr = FindLayerRowDxfExport(st, layer8);
      const DxfArcAsWritten aw = DxfArcToWrite(arc);
      const bool arcFlat = IsFlatNormal(arc.nx, arc.ny, arc.nz);
      const ray3d::Vec3 a10 =
          arcFlat ? ray3d::Vec3{worldX(arc.cx), worldY(arc.cy), static_cast<double>(arc.z)}
                  : ocsPointOf(worldX(arc.cx), worldY(arc.cy), static_cast<double>(arc.z),
                               static_cast<double>(arc.nx), static_cast<double>(arc.ny),
                               static_cast<double>(arc.nz));
      emitPair(0, "ARC");
      emitEntityHeader(hb, layer8, at, entAci, lyr);
      emitPair(100, "AcDbCircle");
      emitPair(10, std::to_string(a10.x));
      emitPair(20, std::to_string(a10.y));
      emitPair(30, std::to_string(a10.z));
      emitPair(40, std::to_string(static_cast<double>(arc.r)));
      if (arcFlat) {
        emitPair(210, "0.0");
        emitPair(220, "0.0");
        emitPair(230, "1.0");
      } else {
        emitPair(210, extrusionText(static_cast<double>(arc.nx)));
        emitPair(220, extrusionText(static_cast<double>(arc.ny)));
        emitPair(230, extrusionText(static_cast<double>(arc.nz)));
      }
      emitPair(100, "AcDbArc");
      emitPair(50, aw.startDeg);
      emitPair(51, aw.endDeg);
    };

    // REQ-325 / ADR-053 (shared helper): the same construction now lives in
    // PolylineTiltedArc.hpp so DXF and DWG cannot disagree.
    auto buildTiltedSegmentArc = [&](int ia, int ib, float bulge, float nx, float ny, float nz,
                                     CadArc* out) -> bool {
      const ray3d::Vec3 pA{st.drawing.vertex(ia).x,
                           st.drawing.vertex(ia).y,
                           st.drawing.vertex(ia).z};
      const ray3d::Vec3 pB{st.drawing.vertex(ib).x,
                           st.drawing.vertex(ib).y,
                           st.drawing.vertex(ib).z};
      return BuildTiltedPolylineSegmentArc(pA, pB, static_cast<double>(bulge),
                                           ray3d::Vec3{static_cast<double>(nx), static_cast<double>(ny),
                                                       static_cast<double>(nz)},
                                           out);
    };

    const int polyCount =
        static_cast<int>(st.drawing.userPolylineOffsets.size() > 0 ? st.drawing.userPolylineOffsets.size() - 1 : 0);
    for (int pi = 0; pi < polyCount; ++pi) {
      const int v0 = st.drawing.userPolylineOffsets[static_cast<size_t>(pi)];
      const int v1 = st.drawing.userPolylineOffsets[static_cast<size_t>(pi + 1)];
      if (v1 - v0 < 2)
        continue;
      EntityAttributes at{};
      if (static_cast<size_t>(pi) < st.drawing.userPolylineAttrs.size())
        at = st.drawing.userPolylineAttrs[static_cast<size_t>(pi)];
      const bool closed = static_cast<size_t>(pi) < st.drawing.userPolylineClosed.size() &&
                          st.drawing.userPolylineClosed[static_cast<size_t>(pi)] != 0;

      auto normalAt = [&](int vi, float* nx, float* ny, float* nz) {
        const size_t k = static_cast<size_t>(vi) * 3;
        if (k + 2 < st.drawing.userPolylineVertsNormal.size()) {
          *nx = st.drawing.userPolylineVertsNormal[k];
          *ny = st.drawing.userPolylineVertsNormal[k + 1];
          *nz = st.drawing.userPolylineVertsNormal[k + 2];
        } else {
          *nx = 0.f; *ny = 0.f; *nz = 1.f;
        }
      };
      auto bulgeAt = [&](int vi) -> float {
        return static_cast<size_t>(vi) < st.drawing.userPolylineVertsBulge.size()
                   ? st.drawing.userPolylineVertsBulge[static_cast<size_t>(vi)] : 0.f;
      };
      auto isTiltedEdge = [&](int vi) {
        float nx = 0.f, ny = 0.f, nz = 1.f;
        normalAt(vi, &nx, &ny, &nz);
        return bulgeAt(vi) != 0.f && !IsFlatNormal(nx, ny, nz);
      };

      bool hasTilted = false;
      for (int vi = v0; vi + 1 < v1; ++vi)
        if (isTiltedEdge(vi)) { hasTilted = true; break; }
      if (closed && v1 - v0 >= 2 && isTiltedEdge(v1 - 1))
        hasTilted = true;

      if (!hasTilted) {
        // Unchanged path — byte-identical to before REQ-325.
        emitPolylineRun(v0, v1 - 1, closed, at);
        continue;
      }

      // GitHub #521: a polyline whose curved segments all turn in ONE plane, with every vertex on
      // it, is that plane's own LWPOLYLINE — written in its OCS, bulges and closure intact. A
      // sphere's vertical section is exactly this: a circle standing on edge. Splitting it into
      // ARCs (below) keeps the shape but loses the polyline, which is what ADR-053 (e) called out
      // as the cost of the split; in this case the cost is now avoidable.
      {
        bool oneP1ane = true;
        float n0x = 0.f, n0y = 0.f, n0z = 1.f;
        normalAt(v0, &n0x, &n0y, &n0z);
        for (int vi = v0; vi < v1 && oneP1ane; ++vi) {
          float nx = 0.f, ny = 0.f, nz = 1.f;
          normalAt(vi, &nx, &ny, &nz);
          if (bulgeAt(vi) == 0.f)
            continue;  // a straight segment turns in no plane of its own
          const ray3d::Vec3 a{n0x, n0y, n0z};
          const ray3d::Vec3 b{nx, ny, nz};
          if (ray3d::Length(ray3d::Cross(a, b)) > 1e-6)
            oneP1ane = false;
        }
        if (oneP1ane) {
          const std::vector<ray3d::Vec3> w = runWorldVerts(v0, v1 - 1);
          const RunPlane rp = classifyRunPlane(w, ray3d::Vec3{n0x, n0y, n0z}, /*curvedOutOfPlane=*/true);
          if (rp.planar && !rp.flat) {
            emitPolylineRun(v0, v1 - 1, closed, at);
            continue;
          }
        }
      }

      // REQ-325 / ADR-053 increment 4: split at each tilted edge into flat runs (their own
      // LWPOLYLINE) plus one ARC per tilted segment. The closing wrap edge, if tilted, is handled
      // the same way as any other edge — closure itself is not preserved through a split (documented
      // in ADR-053 (e)).
      int runStart = v0;
      for (int vi = v0; vi + 1 < v1; ++vi) {
        if (!isTiltedEdge(vi))
          continue;
        emitPolylineRun(runStart, vi, false, at);
        CadArc arc{};
        float nx = 0.f, ny = 0.f, nz = 1.f;
        normalAt(vi, &nx, &ny, &nz);
        if (buildTiltedSegmentArc(vi, vi + 1, bulgeAt(vi), nx, ny, nz, &arc))
          emitSyntheticArc(arc, at);
        runStart = vi + 1;
      }
      if (closed && v1 - v0 >= 2 && isTiltedEdge(v1 - 1)) {
        emitPolylineRun(runStart, v1 - 1, false, at);
        CadArc arc{};
        float nx = 0.f, ny = 0.f, nz = 1.f;
        normalAt(v1 - 1, &nx, &ny, &nz);
        if (buildTiltedSegmentArc(v1 - 1, v0, bulgeAt(v1 - 1), nx, ny, nz, &arc))
          emitSyntheticArc(arc, at);
      } else {
        emitPolylineRun(runStart, v1 - 1, false, at);
      }
    }
  }

  size_t nPointOut = 0;
  for (const SurveyPoint& p : st.drawing.surveyPoints) {
    char hb[24];
    std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
    EntityAttributes at{};
    at.layer = p.layer.empty() ? std::string("0") : p.layer;
    at.color = "ByLayer";
    const uint32_t rgb = AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu;
    const int entAci = DxfNearestAciFromRgbPacked(rgb);
    const std::string layer = at.layer;
    const CadLayerRow* lyr = FindLayerRowDxfExport(st, layer);

    emitPair(0, "POINT");
    emitEntityHeader(hb, layer, at, entAci, lyr);
    emitPair(100, "AcDbPoint");
    emitPair(10, std::to_string(worldX(p.easting)));
    emitPair(20, std::to_string(worldY(p.northing)));
    emitPair(30, std::to_string(static_cast<double>(p.elevation)));
    emitPair(39, "0.0");
    emitPair(210, "0.0");
    emitPair(220, "0.0");
    emitPair(230, "1.0");
    // Survey-point identity XDATA (REQ-023, ADR-005): id, label style, description.
    // Coordinates stay in 10/20/30 and layer in 8; a reader that ignores the
    // GOSURVEY app id still sees a valid POINT.
    {
      auto flatten = [](std::string s) {
        for (char& c : s)
          if (c == '\r' || c == '\n') c = ' ';
        if (s.size() > 255) s.resize(255);  // XDATA string limit
        return s;
      };
      emitPair(1001, "GOSURVEY");
      emitPair(1071, std::to_string(p.id));
      emitPair(1070, std::to_string(static_cast<int>(p.labelStyle)));
      // Two 1000 strings, distinguished by ORDER: first = description, second = raw description
      // (REQ-066). 1000 is the only general string code XDATA offers, so position is the only
      // discriminator available; the reader counts them the same way. A pre-REQ-066 file emits one,
      // which is why an old DXF loads with rawDescription empty rather than misreading the
      // description as a field code.
      emitPair(1000, flatten(p.description));
      emitPair(1000, flatten(p.rawDescription));
    }
    ++nPointOut;
  }

  auto sanitizeDxfText = [](std::string t) {
    for (char& c : t) {
      if (c == '\r' || c == '\n')
        c = ' ';
    }
    return t;
  };

  size_t nTextOut = 0;
  size_t nMtextOut = 0;
  size_t nDimExplodedLines = 0;
  for (size_t ai = 0; ai < st.drawing.cadAnnotations.size(); ++ai) {
    const CadAnnotation& an = st.drawing.cadAnnotations[ai];
    EntityAttributes at{};
    if (ai < st.drawing.cadAnnotationAttrs.size())
      at = st.drawing.cadAnnotationAttrs[ai];
    const uint32_t rgb =
        AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu;
    const int entAci = DxfNearestAciFromRgbPacked(rgb);
    const std::string layer = at.layer.empty() ? std::string("0") : at.layer;
    const CadLayerRow* annLyr = FindLayerRowDxfExport(st, layer);

    if (an.kind == CadAnnotation::Kind::Text) {
      char hb[24];
      std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
      // Underline round-trips through the AutoCAD %%u toggle.
      const std::string txt = (an.underline ? std::string("%%u") : std::string()) + sanitizeDxfText(an.text);
      const double rotRad = static_cast<double>(an.rotationRad);
      const double hWorld = static_cast<double>(CadAnnotationHeightWorld(an, st.drawing.modelUnitsPerPlottedInch));
      // Record layout (incl. the mandatory second AcDbText subclass) lives in DxfEntityEmit.hpp
      // so it can be unit-tested without the GUI stack — see that header for why.
      DxfTextRecord rec;
      rec.handleHex = hb;
      rec.ownerHandleHex = hBrModel;
      rec.layer = layer;
      rec.linetype = DxfExportEntityLtype6(at);
      rec.colorAci = std::to_string(entAci);
      rec.lineweight370 = dxfEntityLineweight370Str(at);
      rec.hasTransparency = dxfTransparency440Str(EffectiveEntityTransparency01(at, annLyr),
                                                  &rec.transparency440);
      // A model TEXT's insertion is its baseline, DXF group 10/20.
      rec.x = std::to_string(static_cast<double>(an.insX));
      rec.y = std::to_string(static_cast<double>(an.insY));
      rec.z = std::to_string(static_cast<double>(an.insZ));  // elevation (REQ-057)
      rec.height = std::to_string(hWorld);
      rec.text = txt;
      rec.rotationDeg = std::to_string(rotRad * (180.0 / kPi)); // DXF group 50 is DEGREES
      if (CadAnnotationTilted(an)) {
        // A tilted TEXT (issue #1700): groups 10/20/30 and 50 in its OCS, the frame of group 210.
        // The baseline point is mapped into the drawing (world coordinates), then into the OCS.
        const ray3d::Vec3 base = CadAnnotationPlaneToLocal(an, an.insX, an.insY);
        const ray3d::Vec3 world{worldX(base.x), worldY(base.y), base.z};
        const ucs::Ucs ocs = CadAnnotationPlaneAxes(an);
        const ray3d::Vec3 q = ucs::WorldToUcs(ocs, world);
        rec.x = std::to_string(q.x);
        rec.y = std::to_string(q.y);
        rec.z = std::to_string(q.z);
        rec.extrusionX = extrusionText(static_cast<double>(an.nx));
        rec.extrusionY = extrusionText(static_cast<double>(an.ny));
        rec.extrusionZ = extrusionText(static_cast<double>(an.nz));
      }
      emitTextRecord(rec);
      ++nTextOut;
    } else if (an.kind == CadAnnotation::Kind::Table && an.tableCols > 0) {
      std::vector<CadTableCellRect> cells;
      CadTableLayoutCells(an.boxMinX, an.boxMinY, an.boxMaxX, an.boxMaxY, an.tableCols, an.tableCells, &cells);
      const double hWorld = static_cast<double>(CadAnnotationHeightWorld(an, st.drawing.modelUnitsPerPlottedInch));
      for (size_t ci = 0; ci < cells.size() && ci < an.tableCells.size(); ++ci) {
        char hb[24];
        std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
        DxfTextRecord rec;
        rec.handleHex = hb;
        rec.ownerHandleHex = hBrModel;
        rec.layer = layer;
        rec.linetype = DxfExportEntityLtype6(at);
        rec.colorAci = std::to_string(entAci);
        rec.lineweight370 = dxfEntityLineweight370Str(at);
        rec.hasTransparency = dxfTransparency440Str(EffectiveEntityTransparency01(at, annLyr),
                                                    &rec.transparency440);
        rec.x = std::to_string(worldX(cells[ci].x0));
        rec.y = std::to_string(worldY(static_cast<float>(static_cast<double>(cells[ci].y1) - hWorld)));
        rec.z = std::to_string(static_cast<double>(an.insZ));
        rec.height = std::to_string(hWorld);
        rec.text = sanitizeDxfText(an.tableCells[ci]);
        rec.rotationDeg = "0";
        emitTextRecord(rec);
        ++nTextOut;
      }
    } else if (CadAnnotationIsDimension(an)) {
      CadDimWorldStrokes strokes;
      const auto& dimensionStyle = CadDimensionStyleForAnnotation(st, an);
      const CadDimStrokeParams dxfDimParams = dxfDimParamsFor(an, dimensionStyle);
      if (!CadDimBuildWorldStrokes(an, dxfDimParams, &strokes))
        continue;
      char labelHandle[24];
      std::snprintf(labelHandle, sizeof(labelHandle), "%llX",
                    static_cast<unsigned long long>(entHandle + strokes.segs.size()));
      auto emitLine = [&](float x0, float y0, float x1, float y1) {
        char hb[24];
        std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
        emitPair(0, "LINE");
        emitEntityHeader(hb, layer, at, entAci, annLyr);
        emitPair(100, "AcDbLine");
        // A dimension's strokes sit on the dimension's own plane (REQ-057): at its elevation in plan,
        // in its tilted plane otherwise (issue #1700). Written in the drawing's world coordinates.
        const ray3d::Vec3 p0 = CadAnnotationPlaneToLocal(an, x0, y0);
        const ray3d::Vec3 p1 = CadAnnotationPlaneToLocal(an, x1, y1);
        emitPair(10, std::to_string(worldX(p0.x)));
        emitPair(20, std::to_string(worldY(p0.y)));
        emitPair(30, std::to_string(p0.z));
        emitPair(11, std::to_string(worldX(p1.x)));
        emitPair(21, std::to_string(worldY(p1.y)));
        emitPair(31, std::to_string(p1.z));
        emitPair(210, "0.0");
        emitPair(220, "0.0");
        emitPair(230, "1.0");
        emitPair(1001, "GOSURVEY");
        emitPair(1000, dxf_dimension::kMarker);
        emitPair(1000, labelHandle);
        ++nDimExplodedLines;
      };
      // Every stroke, including the arrowhead outlines. The stroke module emits each arrowhead as
      // three Arrow-kind segments in strokes.segs (and insets the dimension line by the arrow length
      // at each end, so dropping them would leave a visible gap where the head belongs). strokes.arrows
      // carries the same three edges as a triangle for a filled renderer; emitting it here too would
      // just double every arrowhead line. A filled head would want a DXF SOLID, which this writer has
      // no other use for - the outline reads correctly at every scale and stays within LINE + TEXT.
      for (const CadDimWorldSeg& sg : strokes.segs)
        emitLine(sg.x0, sg.y0, sg.x1, sg.y1);
      char hb[24];
      std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
      const std::string txt = sanitizeDxfText(an.text);
      DxfTextRecord rec;
      rec.handleHex = hb;
      rec.ownerHandleHex = hBrModel;
      rec.layer = layer;
      rec.linetype = DxfExportEntityLtype6(at);
      rec.colorAci = std::to_string(entAci);
      rec.lineweight370 = dxfEntityLineweight370Str(at);
      rec.hasTransparency = dxfTransparency440Str(EffectiveEntityTransparency01(at, annLyr),
                                                  &rec.transparency440);
      // The label goes where the stroke module puts it, not at the raw insertion point: for an
      // angular dimension those differ, the label riding the arc rather than sitting at insX/insY.
      rec.x = std::to_string(worldX(strokes.labelX));
      rec.y = std::to_string(worldY(strokes.labelY));
      rec.z = std::to_string(static_cast<double>(an.insZ));  // elevation (REQ-057)
      if (CadAnnotationTilted(an)) {
        // A tilted dimension's label (issue #1700): groups 10/20/30 and 50 in the OCS of group 210.
        const ray3d::Vec3 lp = CadAnnotationPlaneToLocal(an, strokes.labelX, strokes.labelY);
        const ray3d::Vec3 q = ucs::WorldToUcs(CadAnnotationPlaneAxes(an), {worldX(lp.x), worldY(lp.y), lp.z});
        rec.x = std::to_string(q.x);
        rec.y = std::to_string(q.y);
        rec.z = std::to_string(q.z);
        rec.extrusionX = extrusionText(static_cast<double>(an.nx));
        rec.extrusionY = extrusionText(static_cast<double>(an.ny));
        rec.extrusionZ = extrusionText(static_cast<double>(an.nz));
      }
      rec.height = std::to_string(static_cast<double>(
          CadDimTextHeightWorld(an, &dimensionStyle, dxfDimParams.modelUnitsPerPlottedInch)));  // issue #1676
      rec.text = txt;
      rec.rotationDeg =
          std::to_string(static_cast<double>(strokes.labelRotRad) * (180.0 / kPi)); // group 50 is DEGREES
      emitTextRecord(rec);
      dxf_dimension::WriteDefinition(an, st.drawing.worldDocumentOriginX,
                                     st.drawing.worldDocumentOriginY, emitPair);
      ++nTextOut;
    } else {
      char hb[24];
      std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
      const std::string txt = sanitizeDxfText(MtextRichFlattenToPlain(an.text));
      const float bw =
          std::max(1.f, std::fabs(an.boxMaxX - an.boxMinX));
      const double rotRad = static_cast<double>(an.rotationRad);
      const double m11 = std::cos(rotRad);
      const double m21 = std::sin(rotRad);
      emitPair(0, "MTEXT");
      emitPair(5, hb);
      emitPair(330, hBrModel);
      emitPair(100, "AcDbEntity");
      emitPair(8, layer);
      emitPair(6, DxfExportEntityLtype6(at));
      emitPair(7, "Standard");
      emitPair(62, std::to_string(entAci));
      emitPair(370, dxfEntityLineweight370Str(at));
      dxfEmitTransparency440IfNeeded(EffectiveEntityTransparency01(at, annLyr));
      emitPair(100, "AcDbMText");
      // Insertion point is the box corner/edge selected by the attachment (group 71):
      // col 0/1/2 = left/center/right (min/mid/max X), row 0/1/2 = top/middle/bottom (max/mid/min Y).
      // Issue #1667: the attachment point on the rotated frame.
      const int attach = std::clamp(an.mtextAttach, 1, 9);
      float insXf = 0.f, insYf = 0.f;
      CadMtextInsertionFromBox(an, &insXf, &insYf);
      const bool tiltedMtext = CadAnnotationTilted(an);
      if (tiltedMtext) {
        // A tilted MTEXT (issue #1700): group 10 and the X direction in world coordinates, group 210
        // its plane.
        const ray3d::Vec3 p = CadAnnotationPlaneToLocal(an, insXf, insYf);
        emitPair(10, std::to_string(worldX(p.x)));
        emitPair(20, std::to_string(worldY(p.y)));
        emitPair(30, std::to_string(p.z));
      } else {
        emitPair(10, std::to_string(static_cast<double>(insXf)));
        emitPair(20, std::to_string(static_cast<double>(insYf)));
        emitPair(30, std::to_string(static_cast<double>(an.insZ)));  // elevation (REQ-057)
      }
      emitPair(40, std::to_string(static_cast<double>(CadAnnotationHeightWorld(an, st.drawing.modelUnitsPerPlottedInch))));
      emitPair(41, std::to_string(static_cast<double>(bw)));
      emitPair(71, std::to_string(attach));
      emitPair(72, "0");
      if (tiltedMtext) {
        const ucs::Ucs ocs = CadAnnotationPlaneAxes(an);
        const ray3d::Vec3 d = ray3d::Add(ray3d::Scale(ocs.xAxis, m11), ray3d::Scale(ocs.yAxis, m21));
        emitPair(11, extrusionText(d.x));
        emitPair(21, extrusionText(d.y));
        emitPair(31, extrusionText(d.z));
        emitPair(50, std::to_string(rotRad * (180.0 / kPi)));  // in its OCS, DEGREES
        emitPair(210, extrusionText(static_cast<double>(an.nx)));
        emitPair(220, extrusionText(static_cast<double>(an.ny)));
        emitPair(230, extrusionText(static_cast<double>(an.nz)));
      } else {
        emitPair(11, std::to_string(m11));
        emitPair(21, std::to_string(m21));
        emitPair(31, "0.0");
        emitPair(50, std::to_string(rotRad * (180.0 / kPi))); // DXF group 50 is DEGREES
        emitPair(210, "0.0");
        emitPair(220, "0.0");
        emitPair(230, "1.0");
      }
      emitPair(1, txt);
      // Survey-point label marker (REQ-023): import skips these and lets the
      // reconstructed point regenerate its own linked label (avoids duplicates).
      if (an.surveyPointLabelForId >= 0)
        emitPair(1001, "GOSURVEY");
      ++nMtextOut;
    }
  }

  // Position Markers (REQ-359 item 3, D-2026-09-29-e): other programs see a CIRCLE, a cross of two
  // LINEs and the label MTEXT. GoSurvey itself keeps the one object in its own document data.
  for (size_t mi = 0; mi < st.drawing.cadPositionMarkers.size(); ++mi) {
    const CadPositionMarker& m = st.drawing.cadPositionMarkers[mi];
    EntityAttributes at{};
    if (mi < st.drawing.cadPositionMarkerAttrs.size())
      at = st.drawing.cadPositionMarkerAttrs[mi];
    const int entAci = DxfNearestAciFromRgbPacked(AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu);
    const std::string layer = at.layer.empty() ? std::string("0") : at.layer;
    const CadLayerRow* mLyr = FindLayerRowDxfExport(st, layer);
    const double r = static_cast<double>(PositionMarkerRadiusWorld(st));
    const double cx = worldX(m.x);
    const double cy = worldY(m.y);
    const double cz = static_cast<double>(m.z);
    char hb[24];
    std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
    emitPair(0, "CIRCLE");
    emitEntityHeader(hb, layer, at, entAci, mLyr);
    emitPair(100, "AcDbCircle");
    emitPair(10, std::to_string(cx));
    emitPair(20, std::to_string(cy));
    emitPair(30, std::to_string(cz));
    emitPair(40, std::to_string(r));
    for (int arm = 0; arm < 2; ++arm) {
      const double ax = arm == 0 ? r : 0.0;
      const double ay = arm == 0 ? 0.0 : r;
      std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
      emitPair(0, "LINE");
      emitEntityHeader(hb, layer, at, entAci, mLyr);
      emitPair(100, "AcDbLine");
      emitPair(10, std::to_string(cx - ax));
      emitPair(20, std::to_string(cy - ay));
      emitPair(30, std::to_string(cz));
      emitPair(11, std::to_string(cx + ax));
      emitPair(21, std::to_string(cy + ay));
      emitPair(31, std::to_string(cz));
    }
    const CadAnnotation& an = m.label;
    std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
    emitPair(0, "MTEXT");
    emitEntityHeader(hb, layer, at, entAci, mLyr);
    emitPair(100, "AcDbMText");
    emitPair(10, std::to_string(worldX(std::min(an.boxMinX, an.boxMaxX))));  // attachment 1: top-left
    emitPair(20, std::to_string(worldY(std::max(an.boxMinY, an.boxMaxY))));
    emitPair(30, std::to_string(static_cast<double>(an.insZ)));
    emitPair(40, std::to_string(static_cast<double>(CadAnnotationHeightWorld(an, st.drawing.modelUnitsPerPlottedInch))));
    emitPair(41, std::to_string(static_cast<double>(std::max(1.f, std::fabs(an.boxMaxX - an.boxMinX)))));
    emitPair(71, "1");
    emitPair(72, "1");
    // The rich wire as AutoCAD codes: line breaks as \P, formatting kept (issue #1624).
    std::string wire = AcadMtextWireFromRich(an.text, an.fontFamily,
                                             CadAnnotationHeightWorld(an, st.drawing.modelUnitsPerPlottedInch));
    emitPair(1, wire);
  }

  for (size_t ti = 0; ti < st.drawing.cadTables.size(); ++ti) {
    const CadTable& t = st.drawing.cadTables[ti];
    if (t.cols <= 0)
      continue;
    EntityAttributes at{};
    if (ti < st.drawing.cadTableAttrs.size())
      at = st.drawing.cadTableAttrs[ti];
    const uint32_t rgb = AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu;
    const int entAci = DxfNearestAciFromRgbPacked(rgb);
    const std::string layer = at.layer.empty() ? std::string("0") : at.layer;
    const CadLayerRow* tblLyr = FindLayerRowDxfExport(st, layer);
    std::vector<CadTableCellRect> cells;
    CadTableLayoutWorldCells(t, &cells);
    const double hWorld = static_cast<double>(CadTableHeightWorld(t, st.drawing.modelUnitsPerPlottedInch));
    const double rotDeg = static_cast<double>(t.rotationRad) * (180.0 / kPi);
    for (size_t ci = 0; ci < cells.size() && ci < t.cells.size(); ++ci) {
      char hb[24];
      std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
      DxfTextRecord rec;
      rec.handleHex = hb;
      rec.ownerHandleHex = hBrModel;
      rec.layer = layer;
      rec.linetype = DxfExportEntityLtype6(at);
      rec.colorAci = std::to_string(entAci);
      rec.lineweight370 = dxfEntityLineweight370Str(at);
      rec.hasTransparency = dxfTransparency440Str(EffectiveEntityTransparency01(at, tblLyr), &rec.transparency440);
      // The baseline start: one text height down the cell from its text's top-left, at any table angle.
      const CadTableCellRect cellRect = CadTableLocalCellRect(t, static_cast<int>(ci));
      const float downCell = static_cast<float>(t.localYFlipped ? -hWorld : hWorld);
      const ray3d::Vec3 cellBase = CadTableLocalToPoint3(t, cellRect.x0, CadTableCellTextTop(t, cellRect) + downCell);
      rec.x = std::to_string(worldX(cellBase.x));
      rec.y = std::to_string(worldY(cellBase.y));
      rec.z = std::to_string(static_cast<double>(t.insZ));
      rec.height = std::to_string(hWorld);
      rec.text = sanitizeDxfText(t.cells[ci]);
      rec.rotationDeg = std::to_string(rotDeg);
      if (CadTableTilted(t)) {
        // A tilted table (issue #1700): each cell's text in the table's plane, groups 10/20/30 and 50
        // in the OCS of group 210.
        const ray3d::Vec3 q = ucs::WorldToUcs(CadTablePlaneAxes(t), {worldX(cellBase.x), worldY(cellBase.y), cellBase.z});
        rec.x = std::to_string(q.x);
        rec.y = std::to_string(q.y);
        rec.z = std::to_string(q.z);
        rec.extrusionX = extrusionText(static_cast<double>(t.nx));
        rec.extrusionY = extrusionText(static_cast<double>(t.ny));
        rec.extrusionZ = extrusionText(static_cast<double>(t.nz));
      }
      emitTextRecord(rec);
      ++nTextOut;
    }
  }

  // Filled regions (ADR-011) → SOLID HATCH; each boundary loop (outer + holes) is one polyline path.
  size_t nHatchOut = 0;
  for (size_t fi = 0; fi < st.drawing.cadFilledRegions.size(); ++fi) {
    const CadFilledRegion& fr = st.drawing.cadFilledRegions[fi];
    if (fr.loopStart.empty() || fr.vertsXyz.size() < 9)  // < 3 vertices × 3 floats
      continue;
    EntityAttributes at{};
    if (fi < st.drawing.cadFilledRegionAttrs.size())
      at = st.drawing.cadFilledRegionAttrs[fi];
    const uint32_t rgb = AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu;
    const int entAci = DxfNearestAciFromRgbPacked(rgb);
    const std::string layer = at.layer.empty() ? std::string("0") : at.layer;
    const CadLayerRow* lyr = FindLayerRowDxfExport(st, layer);
    char hb[24];
    std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
    // A tilted hatch (issue #1700) is written in its OCS: group 210 is its normal, the boundary its
    // Arbitrary Axis Algorithm X/Y, and the elevation point its distance along the normal.
    ucs::Ucs hatchOcs;
    const bool hatchTilted =
        !hatchgeom::IsFlat(fr) &&
        ucs::FromNormal({0.0, 0.0, 0.0}, {static_cast<double>(fr.nx), static_cast<double>(fr.ny), static_cast<double>(fr.nz)},
                        &hatchOcs);
    const auto hatchPt = [&](size_t vi, double* x, double* y) {
      const double wx = worldX(fr.vertsXyz[vi * 3]), wy = worldY(fr.vertsXyz[vi * 3 + 1]);
      if (!hatchTilted) {
        *x = wx;
        *y = wy;
        return;
      }
      const ucs::Point2D q = ucs::WorldToPlane(hatchOcs, {wx, wy, fr.vertsXyz[vi * 3 + 2]});
      *x = q.x;
      *y = q.y;
    };
    const double hatchElev =
        hatchTilted ? ray3d::Dot({worldX(fr.vertsXyz[0]), worldY(fr.vertsXyz[1]), fr.vertsXyz[2]}, hatchOcs.zAxis)
                    : (fr.vertsXyz.size() >= 3 ? fr.vertsXyz[2] : 0.0);
    emitPair(0, "HATCH");
    emitEntityHeader(hb, layer, at, entAci, lyr);
    emitPair(100, "AcDbHatch");
    emitPair(10, "0.0");  // elevation point
    emitPair(20, "0.0");
    // A flat hatch at Z 0 is written exactly as before this change, byte for byte. Group 210 is
    // written at full precision, as for every tilted curve (REQ-312): the reader rebuilds the OCS
    // from it, so six decimals would turn the boundary about the world origin.
    emitPair(30, hatchTilted || hatchElev != 0.0 ? std::to_string(hatchElev) : std::string("0.0"));
    emitPair(210, hatchTilted ? extrusionText(static_cast<double>(fr.nx)) : std::string("0.0"));
    emitPair(220, hatchTilted ? extrusionText(static_cast<double>(fr.ny)) : std::string("0.0"));
    emitPair(230, hatchTilted ? extrusionText(static_cast<double>(fr.nz)) : std::string("1.0"));
    emitPair(2, "SOLID");
    emitPair(70, "1");  // solid fill
    emitPair(71, "0");  // non-associative
    emitPair(91, std::to_string(fr.loopStart.size()));  // boundary path count
    for (size_t li = 0; li < fr.loopStart.size(); ++li) {
      const int begin = fr.loopStart[li];
      const int cnt = fr.loopCount(li);
      if (cnt < 3)
        continue;
      emitPair(92, "3");  // external (1) + polyline (2)
      emitPair(72, "0");  // polyline boundary, no bulges
      emitPair(73, "1");  // closed
      emitPair(93, std::to_string(cnt));
      for (int v = 0; v < cnt; ++v) {
        double hx = 0.0, hy = 0.0;
        hatchPt(static_cast<size_t>(begin + v), &hx, &hy);
        emitPair(10, std::to_string(hx));
        emitPair(20, std::to_string(hy));
      }
      emitPair(97, "0");  // number of source boundary objects
    }
    emitPair(75, "0");  // hatch style = normal
    emitPair(76, "1");  // predefined pattern type
    emitPair(98, "1");  // one seed point
    double seedX = 0.0, seedY = 0.0;
    hatchPt(0, &seedX, &seedY);
    emitPair(10, std::to_string(seedX));
    emitPair(20, std::to_string(seedY));
    ++nHatchOut;
  }

  size_t nModelBlockRefsSkipped = 0;
  for (size_t ri = 0; ri < st.drawing.cadBlockRefs.size(); ++ri) {
    const CadBlockRef& ref = st.drawing.cadBlockRefs[ri];
    if (findBlockDef(ref.defName) == st.drawing.blockDefs.size() || !DxfBlockXformIsFinite(ref.xf)) {
      ++nModelBlockRefsSkipped;
      continue;
    }
    ray3d::Vec3 insertOcs;
    double nx = 0.0, ny = 0.0, nz = 1.0, rotationRad = 0.0;
    if (!DxfInsertToOcs(ref.xf, worldX(ref.xf.x), worldY(ref.xf.y), ref.xf.z,
                        &insertOcs, &nx, &ny, &nz, &rotationRad)) {
      ++nModelBlockRefsSkipped;
      continue;
    }
    const EntityAttributes at = ri < st.drawing.cadBlockRefAttrs.size() ? st.drawing.cadBlockRefAttrs[ri] : EntityAttributes{};
    const std::string layer = at.layer.empty() ? std::string("0") : at.layer;
    const CadLayerRow* lyr = FindLayerRowDxfExport(st, layer);
    const int aci = DxfNearestAciFromRgbPacked(AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu);
    char hb[24];
    std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
    emitPair(0, "INSERT");
    emitEntityHeader(hb, layer, at, aci, lyr);
    emitPair(100, "AcDbBlockReference");
    emitPair(2, ref.defName);
    emitPair(10, std::to_string(insertOcs.x));
    emitPair(20, std::to_string(insertOcs.y));
    emitPair(30, std::to_string(insertOcs.z));
    emitPair(41, std::to_string(ref.xf.sx));
    emitPair(42, std::to_string(ref.xf.sy));
    emitPair(43, std::to_string(ref.xf.sz));
    emitPair(50, std::to_string(rotationRad * 180.0 / kPi));
    emitPair(210, std::to_string(nx));
    emitPair(220, std::to_string(ny));
    emitPair(230, std::to_string(nz));
  }

  // Paper space (REQ-113, issue #765): each layout's entities, owned by that layout's block record.
  {
    if (!paperPairs.empty())
      for (const DxfOutPair& pp : paperPairs[0])
        emitPair(pp.code, pp.value);
    if (!st.drawing.paperLayouts.empty())
      log.push_back("DXF export — wrote " + std::to_string(nPaperWritten) + " paper-space entit" +
                    (nPaperWritten == 1 ? "y" : "ies") + " on " + std::to_string(st.drawing.paperLayouts.size()) +
                    " layout(s) (REQ-113).");
    {
      size_t nLeaders = 0;
      for (const PaperLayout& pl : st.drawing.paperLayouts)
        nLeaders += pl.paperMultileaders.size();
      size_t nTables = 0;
      for (const PaperLayout& pl : st.drawing.paperLayouts)
        nTables += pl.paperTables.size();
      if (nTables > 0)
        log.push_back("DXF export — " + std::to_string(nTables) +
                      " paper-space table(s) written as LINE segments plus text: DXF has no table writer here (REQ-113).");
      if (nLeaders > 0)
        log.push_back("DXF export — " + std::to_string(nLeaders) +
                      " paper-space multileader(s) written as LINE segments plus text: DXF has no multileader here (REQ-113).");
    }
    if (nModelBlockRefsSkipped > 0 || nPaperBlockRefsSkipped > 0)
      log.push_back("DXF export — skipped " + std::to_string(nModelBlockRefsSkipped) + " model-space and " +
                    std::to_string(nPaperBlockRefsSkipped) +
                    " paper-space INSERT(s) with a missing definition or non-finite transform (REQ-201).");
    if (missingNestedBlockRefs > 0 || cyclicNestedBlockRefs > 0 || limitedNestedBlockRefs > 0 ||
        invalidNestedBlockRefs > 0 || unsupportedBlockParts > 0)
      log.push_back("DXF export — skipped " + std::to_string(missingNestedBlockRefs) +
                    " nested INSERT(s) with missing definitions, " + std::to_string(cyclicNestedBlockRefs) +
                    " cyclic nested INSERT(s), " + std::to_string(limitedNestedBlockRefs) +
                    " nested INSERT(s) beyond the depth limit, " + std::to_string(invalidNestedBlockRefs) +
                    " nested INSERT(s) with non-finite transforms, and " + std::to_string(unsupportedBlockParts) +
                    " unsupported block member(s) (REQ-201).");
  }

  emitPair(0, "ENDSEC");

  // Named object dictionary: ACAD_GROUP + ACAD_PLOTSTYLENAME (required for LAYER group 390).
  emitPair(0, "SECTION");
  emitPair(2, "OBJECTS");
  emitPair(0, "DICTIONARY");
  emitPair(5, hObjRoot);
  emitPair(330, "0");
  emitPair(100, "AcDbDictionary");
  emitPair(281, "1");
  emitPair(3, "ACAD_GROUP");
  emitPair(350, hObjAcadGroup);
  emitPair(3, "ACAD_PLOTSTYLENAME");
  emitPair(350, hObjPlotDict);
  if (!paperH.empty()) {
    emitPair(3, "ACAD_LAYOUT");
    emitPair(350, DxfHex(paperHandleBase));
  }
  emitPair(0, "DICTIONARY");
  emitPair(5, hObjAcadGroup);
  emitPair(330, hObjRoot);
  emitPair(100, "AcDbDictionary");
  emitPair(281, "1");
  emitPair(0, "ACDBPLACEHOLDER");
  emitPair(5, hObjPlotPh);
  emitPair(330, hObjPlotDict);
  emitPair(0, "ACDBDICTIONARYWDFLT");
  emitPair(5, hObjPlotDict);
  emitPair(330, hObjRoot);
  emitPair(100, "AcDbDictionary");
  emitPair(281, "1");
  emitPair(3, "Normal");
  emitPair(350, hObjPlotPh);
  for (size_t i = 1; i < plotStyleNames.size(); ++i) {
    emitPair(3, plotStyleNames[i]);
    emitPair(350, DxfHex(objPlotPlaceholder + static_cast<uint64_t>(i)));
  }
  emitPair(100, "AcDbDictionaryWithDefault");
  emitPair(340, hObjPlotPh);
  for (size_t i = 1; i < plotStyleNames.size(); ++i) {
    emitPair(0, "ACDBPLACEHOLDER");
    emitPair(5, DxfHex(objPlotPlaceholder + static_cast<uint64_t>(i)));
    emitPair(330, hObjPlotDict);
  }
  if (!paperH.empty()) {
    // REQ-113: the layout dictionary AutoCAD expects: "Model" plus one AcDbLayout per paper layout.
    emitPair(0, "DICTIONARY");
    emitPair(5, DxfHex(paperHandleBase));
    emitPair(330, hObjRoot);
    emitPair(100, "AcDbDictionary");
    emitPair(281, "1");
    emitPair(3, "Model");
    emitPair(350, DxfHex(modelLayoutHandle));
    for (size_t li = 0; li < paperH.size(); ++li) {
      emitPair(3, st.drawing.paperLayouts[li].name);
      emitPair(350, DxfHex(paperH[li].layout));
    }
    auto emitLayoutObject = [&](uint64_t handle, const std::string& name, int tabOrder, double wIn, double hIn,
                                uint64_t blockRecord) {
      emitPair(0, "LAYOUT");
      emitPair(5, DxfHex(handle));
      emitPair(330, DxfHex(paperHandleBase));
      emitPair(100, "AcDbPlotSettings");
      emitPair(1, "");
      emitPair(2, "none_device");
      emitPair(4, "");
      emitPair(6, "");
      for (int g : {40, 41, 42, 43})
        emitPair(g, "0.0");
      emitPair(44, std::to_string(wIn));
      emitPair(45, std::to_string(hIn));
      for (int g : {46, 47, 48, 49, 140, 141})
        emitPair(g, "0.0");
      emitPair(142, "1.0");
      emitPair(143, "1.0");
      emitPair(70, "0");
      emitPair(72, "0");  // paper units: inches
      emitPair(73, "0");
      emitPair(74, "5");
      emitPair(7, "");
      emitPair(75, "16");
      emitPair(147, "1.0");
      emitPair(148, "0.0");
      emitPair(149, "0.0");
      emitPair(100, "AcDbLayout");
      emitPair(1, name);
      emitPair(70, "1");
      emitPair(71, std::to_string(tabOrder));
      emitPair(10, "0.0");
      emitPair(20, "0.0");
      emitPair(11, std::to_string(wIn));
      emitPair(21, std::to_string(hIn));
      emitPair(12, "0.0");
      emitPair(22, "0.0");
      emitPair(32, "0.0");
      emitPair(14, "0.0");
      emitPair(24, "0.0");
      emitPair(34, "0.0");
      emitPair(15, std::to_string(wIn));
      emitPair(25, std::to_string(hIn));
      emitPair(35, "0.0");
      emitPair(146, "0.0");
      emitPair(13, "0.0");
      emitPair(23, "0.0");
      emitPair(33, "0.0");
      emitPair(16, "1.0");
      emitPair(26, "0.0");
      emitPair(36, "0.0");
      emitPair(17, "0.0");
      emitPair(27, "1.0");
      emitPair(37, "0.0");
      emitPair(76, "0");
      emitPair(330, DxfHex(blockRecord));
    };
    emitLayoutObject(modelLayoutHandle, "Model", 0, 12.0, 9.0, symBrModel);
    for (size_t li = 0; li < paperH.size(); ++li) {
      const PaperLayout& pl = st.drawing.paperLayouts[li];
      emitLayoutObject(paperH[li].layout, pl.name, static_cast<int>(li) + 1,
                       static_cast<double>(pl.sheetWidthIn()), static_cast<double>(pl.sheetHeightIn()),
                       paperH[li].br);
    }
  }
  emitPair(0, "ENDSEC");

  emitPair(0, "EOF");
  out.close();
  if (!out) {
    log.push_back("DXF export — could not finish writing the file.");
    return false;
  }

  log.push_back("DXF export — wrote " + std::to_string(nSeg) + " LINE(s), " + std::to_string(nCirc) + " CIRCLE(s), " +
                std::to_string(nPolyOut) + " LWPOLYLINE(s), " +
                std::to_string(nPointOut) + " POINT(s), " + std::to_string(nTextOut) + " TEXT, " +
                std::to_string(nMtextOut) + " MTEXT, " + std::to_string(nDimExplodedLines) + " LINE(s) from dimensions, " +
                std::to_string(nHatchOut) + " HATCH(es).");

  // REQ-068 / ADR-028 (f): surfaces have no lossless DXF representation and are not written. The
  // exclusion is NAMED rather than left to be discovered — a drawing that quietly lost its surface
  // on export and a drawing that never had one look identical in the resulting file (REQ-201). Same
  // treatment REQ-063 meshes get.
  if (!st.drawing.cadSurfaces.empty()) {
    std::string names;
    for (size_t i = 0; i < st.drawing.cadSurfaces.size(); ++i)
      names += (i ? ", " : "") + st.drawing.cadSurfaces[i].name;
    log.push_back("DXF export — excluded " + std::to_string(st.drawing.cadSurfaces.size()) +
                  " TIN surface(s) (no DXF representation): " + names +
                  ". Extract contours first if they are needed in the DXF.");
  }

  // REQ-313 / ADR-045 (i): solids are excluded, and the exclusion is NAMED and COUNTED. A real
  // solid in DXF is an ACIS 3DSOLID — a proprietary binary B-rep GoSurvey cannot write without a
  // third-party kernel REQ-300 does not permit — and a tessellated approximation was considered and
  // rejected: it hands the user a picture of their solid that round-trips back as an uneditable bag
  // of triangles with an approximate volume. Same treatment, and the same reason, as the meshes and
  // surfaces above: a drawing that quietly lost its solids on export and one that never had any
  // look identical in the resulting file (REQ-201).
  if (!st.drawing.cadSolids.empty()) {
    log.push_back("DXF export — skipped " + std::to_string(st.drawing.cadSolids.size()) +
                  " solid(s): DXF has no lossless representation for a B-rep solid (ADR-045).");
  }
  return true;
}

bool HasAutoCadViewportState(const AppCommandState& st) {
  for (const PaperLayout& layout : st.drawing.paperLayouts) {
    for (const Viewport& vp : layout.viewports) {
      if (!vp.annotationScaleName.empty() || !vp.vpColorLayers.empty() || !vp.cameraIsPlan() ||
          !ucs::IsWorld(vp.activeUcs))
        return true;
    }
  }
  return false;
}

bool FindNativeDxfData(const char* pathUtf8, bool& hasViewportState, bool& hasDimensions, std::string& error) {
  hasDimensions = false;
  if (pathUtf8 == nullptr || pathUtf8[0] == '\0') {
    error = "DXF path is empty while checking native viewport state.";
    return false;
  }
  std::ifstream input(std::filesystem::u8path(pathUtf8), std::ios::binary);
  if (!input) {
    error = "Could not read DXF while checking native viewport state.";
    return false;
  }
  const std::string text((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
  if (input.bad()) {
    error = "Failed while reading DXF native viewport state.";
    return false;
  }
  hasViewportState = text.find("ASDK_XREC_ANNOTATION_SCALE_INFO") != std::string::npos ||
                     text.find("ADSK_XREC_LAYER_COLOR_OVR") != std::string::npos;

  // Camera projection and UCS are native VIEWPORT fields and do not require XRECORDs.
  // Detect those fields within VIEWPORT entities so the native-property overlay below runs
  // even when a file contains only a perspective camera or a per-viewport UCS.
  std::istringstream lines(text);
  std::string codeLine;
  std::string valueLine;
  bool inViewport = false;
  bool perspective = false;
  bool ucsViewport = false;
  bool viewportUcsData = false;
  const auto trim = [](std::string& value) {
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back())))
      value.pop_back();
    const size_t first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos)
      value.clear();
    else if (first != 0)
      value.erase(0, first);
  };
  while (std::getline(lines, codeLine)) {
    if (!std::getline(lines, valueLine)) {
      error = "DXF ends with a group code that has no value.";
      return false;
    }
    trim(codeLine);
    trim(valueLine);
    int code = 0;
    try {
      size_t parsed = 0;
      code = std::stoi(codeLine, &parsed);
      if (parsed != codeLine.size())
        throw std::invalid_argument("trailing characters");
    } catch (const std::exception&) {
      error = "DXF contains an invalid group code: " + codeLine;
      return false;
    }
    if (code == 0) {
      hasViewportState |= inViewport && (perspective || (ucsViewport && viewportUcsData));
      hasDimensions |= valueLine == "DIMENSION";
      inViewport = valueLine == "VIEWPORT";
      perspective = false;
      ucsViewport = false;
      viewportUcsData = false;
      continue;
    }
    if (!inViewport)
      continue;
    if (code == 90 || code == 71) {
      int value = 0;
      try {
        size_t parsed = 0;
        value = std::stoi(valueLine, &parsed);
        if (parsed != valueLine.size())
          throw std::invalid_argument("trailing characters");
      } catch (const std::exception&) {
        error = "DXF VIEWPORT contains an invalid integer for group code " + std::to_string(code) + ".";
        return false;
      }
      if (code == 90)
        perspective = (value & 1) != 0;
      else
        ucsViewport = value != 0;
    } else if (code >= 110 && code <= 132) {
      viewportUcsData = true;
    }
  }
  hasViewportState |= inViewport && (perspective || (ucsViewport && viewportUcsData));
  return true;
}

} // namespace

bool ImportDxfFile(AppCommandState& st, const char* pathUtf8, std::vector<std::string>& log) {
  bool hasNativeViewportState = false;
  bool hasNativeDimensions = false;
  std::string scanError;
  if (!FindNativeDxfData(pathUtf8, hasNativeViewportState, hasNativeDimensions, scanError)) {
    log.push_back("DXF import failed: " + scanError);
    return false;
  }
  if (!hasNativeViewportState && !hasNativeDimensions)
    return ImportDxfFile_Impl(st, pathUtf8, log);

  // Use LibreDWG for native viewport and dimension data; keep the established reader for other entities.
  AppCommandState nativeState;
  NativeDxfDimensions nativeDimensions{nativeState, {}};
  std::vector<std::string> nativeLog;
  if (!ImportLibreCadFile(nativeState, pathUtf8, nativeLog, true, &nativeDimensions.indexByHandle))
    return !hasNativeViewportState && ImportDxfFile_Impl(st, pathUtf8, log);
  if (!ImportDxfFile_Impl(st, pathUtf8, log, &nativeDimensions))
    return false;
  if (!hasNativeViewportState)
    return true;
  for (PaperLayout& layout : st.drawing.paperLayouts) {
    const auto nativeLayout = std::find_if(nativeState.drawing.paperLayouts.begin(), nativeState.drawing.paperLayouts.end(),
                                           [&](const PaperLayout& candidate) {
                                             return candidate.name == layout.name;
                                           });
    if (nativeLayout == nativeState.drawing.paperLayouts.end())
      continue;
    // The established DXF reader does not yet retain every paper-space VIEWPORT entity. Take the
    // complete viewport list from LibreDWG, while keeping its ordinary model/paper entities above.
    layout.viewports = nativeLayout->viewports;
    // Native MULTILEADER DXF records are not decoded by the established reader yet. Preserve that
    // entity class from LibreDWG when the ordinary reader did not produce a paper-space leader.
    if (layout.paperMultileaders.empty() && !nativeLayout->paperMultileaders.empty()) {
      layout.paperMultileaders = nativeLayout->paperMultileaders;
      layout.paperMultileaderAttrs = nativeLayout->paperMultileaderAttrs;
    }
  }
  if (st.drawing.cadMultileaders.empty() && !nativeState.drawing.cadMultileaders.empty()) {
    st.drawing.cadMultileaders = nativeState.drawing.cadMultileaders;
    st.drawing.cadMultileaderAttrs = nativeState.drawing.cadMultileaderAttrs;
  }
  return true;
}

bool ExportDxfFile(const AppCommandState& st, const char* pathUtf8, std::vector<std::string>& log) {
  // Both writers emit R2018. Use LibreDWG for #1013's native viewport SCALE/XRECORD data; retain
  // the established writer for drawings that do not need those records.
  return HasAutoCadViewportState(st) ? ExportLibreCadFile(st, pathUtf8, log, true)
                                     : ExportDxfFile_Impl(st, pathUtf8, log);
}

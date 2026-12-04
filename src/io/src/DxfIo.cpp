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

#include "DxfReadEntities.inl"

#include "DxfReadLayersStylesAndBlocks.inl"

#include "DxfWriteAttributes.inl"

#include "DxfReadLayouts.inl"

#include "DxfReadDrawing.inl"

#include "DxfWriteLayoutsAndBlocks.inl"

#include "DxfWriteDrawing.inl"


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

#include "CadLinetype.hpp"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <sstream>
#include <cmath>
#include <cctype>

namespace {

bool EqCiAscii(const std::string& a, const char* b) {
  size_t i = 0;
  for (; i < a.size() && b[i]; ++i) {
    if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
      return false;
  }
  return i == a.size() && b[i] == '\0';
}

std::string TrimAscii(const std::string& s) {
  size_t a = 0;
  while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a])))
    ++a;
  size_t b = s.size();
  while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1])))
    --b;
  return s.substr(a, b - a);
}

// Pattern elements: positive = solid length, negative = gap, in abstract units (scaled to world outside).
struct Pattern {
  std::vector<double> elems;
  std::vector<CadLinetypeEmbed> embeds;
  double scale = 1.0;  ///< brings a pattern drawn in large units to the size of the built-in ones
  int count = 0;
};

std::string LowerAscii(std::string s) {
  for (char& c : s)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

Pattern MakePattern(const CadLinetypeDef& def) {
  Pattern p;
  p.elems = def.elements;
  p.embeds = def.embeds;
  double cycle = 0.0;
  for (double& e : p.elems) {
    if (e == 0.0)
      e = 0.02;  // a dot is drawn as a very short dash
    cycle += std::fabs(e);
  }
  // The dash size on screen follows the view, not the drawing's units, so a pattern in millimetres or in
  // feet is brought to the range the built-in patterns have.
  if (cycle > 6.0 || (cycle > 0.0 && cycle < 0.3))
    p.scale = 1.5 / cycle;
  p.count = static_cast<int>(p.elems.size());
  return p;
}

using PatternMap = std::map<std::string, Pattern>;  // by lower-case name

// DASHED ~ 0.5 on, 0.25 off (scaled); CENTER long-dash short-dash; HIDDEN dense; PHANTOM double dash.
const PatternMap& BuiltInPatterns() {
  static const PatternMap patterns = [] {
    PatternMap m;
    const auto add = [&m](const char* name, std::vector<double> elems) {
      Pattern p;
      p.elems = std::move(elems);
      p.count = static_cast<int>(p.elems.size());
      m[name] = std::move(p);
    };
    add("continuous", {1.0});
    add("bylayer", {1.0});
    add("byblock", {1.0});
    add("dashed", {0.5, -0.25});
    add("hidden", {0.25, -0.125});
    add("center", {1.25, -0.25, 0.25, -0.25});
    add("centre", {1.25, -0.25, 0.25, -0.25});
    add("phantom", {1.25, -0.25, 0.25, -0.25, 0.25, -0.25});
    add("divide", {0.5, -0.125, 0.125, -0.125});
    add("border", {0.5, -0.25, 0.5, -0.25, 0.0, -0.25});
    return m;
  }();
  return patterns;
}

// The active drawing's own linetypes, then the bundled library's, then the built-in few.
PatternMap& DrawingPatterns() { static PatternMap m; return m; }
std::vector<CadLinetypeDef>& DrawingDefs() { static std::vector<CadLinetypeDef> d; return d; }
PatternMap& LibraryPatterns() { static PatternMap m; return m; }

const Pattern* FindPatternCi(const std::string& name) {
  const std::string key = LowerAscii(name);
  for (const PatternMap* map : {&static_cast<const PatternMap&>(DrawingPatterns()),
                                &static_cast<const PatternMap&>(LibraryPatterns()), &BuiltInPatterns()})
    if (const auto it = map->find(key); it != map->end() && it->second.count > 0)
      return &it->second;
  return nullptr;
}

void EmitSolidSegVc(float x0, float y0, float z0, float x1, float y1, float z1, const float rgba[4],
                     std::vector<float>* o) {
  o->push_back(x0);
  o->push_back(y0);
  o->push_back(z0);
  o->push_back(rgba[0]);
  o->push_back(rgba[1]);
  o->push_back(rgba[2]);
  o->push_back(rgba[3]);
  o->push_back(x1);
  o->push_back(y1);
  o->push_back(z1);
  o->push_back(rgba[0]);
  o->push_back(rgba[1]);
  o->push_back(rgba[2]);
  o->push_back(rgba[3]);
}

// A plain stroke letter in a 4 x 6 cell: polylines of two-digit points, separated by spaces.
const char* StrokeLetter(char c) {
  switch (std::toupper(static_cast<unsigned char>(c))) {
  case 'A': return "002640 1232";
  case 'B': return "00063645443303 3342413000";
  case 'C': return "4536160501103041";
  case 'D': return "00062644422000";
  case 'E': return "40000646 0333";
  case 'F': return "000646 0333";
  case 'G': return "45361605011030414323";
  case 'H': return "0006 4046 0343";
  case 'I': return "2026";
  case 'J': return "4641301001";
  case 'K': return "0006 4603 1440";
  case 'L': return "060040";
  case 'M': return "0006234640";
  case 'N': return "00064046";
  case 'O': case '0': return "103041453616050110";
  case 'P': return "00063645443303";
  case 'Q': return "103041453616050110 2240";
  case 'R': return "00063645443303 2340";
  case 'S': return "453616050413334241301001";
  case 'T': return "0646 2620";
  case 'U': return "060110304146";
  case 'V': return "062046";
  case 'W': return "0610233046";
  case 'X': return "0046 0640";
  case 'Y': return "062346 2320";
  case 'Z': return "06460040";
  case '1': return "152620";
  case '2': return "05163645440040";
  case '3': return "05163645443313 334241301001";
  case '4': return "30360242";
  case '5': return "460603334241301001";
  case '6': return "45361605011030414233 3302";
  case '7': return "064620";
  case '8': return "13040516364544331302011030414233";
  case '9': return "011030414536160504133344";
  case '-': return "1333";
  case '/': return "0046";
  case '.': return "2021";
  case '+': return "1333 2224";
  default: return "";
  }
}

// Draw embed \p e where the pattern reached (px, py) going along (ux, uy); \p sc is world units per pattern unit.
void EmitEmbed(const CadLinetypeEmbed& e, double px, double py, float z, double ux, double uy, double sc, const float rgba[4],
               std::vector<float>* o) {
  px += (ux * e.offsetX - uy * e.offsetY) * sc;
  py += (uy * e.offsetX + ux * e.offsetY) * sc;
  double angle = e.rotationRad + (e.absoluteRotation ? 0.0 : std::atan2(uy, ux));
  const double c = std::cos(angle), s = std::sin(angle), k = e.scale * sc;
  const auto line = [&](double ax, double ay, double bx, double by) {
    EmitSolidSegVc(static_cast<float>(px + (ax * c - ay * s) * k), static_cast<float>(py + (ax * s + ay * c) * k), z,
                   static_cast<float>(px + (bx * c - by * s) * k), static_cast<float>(py + (bx * s + by * c) * k), z, rgba, o);
  };
  if (!e.text.empty()) {
    double at = 0.0;
    for (char ch : e.text) {
      double lx = 0.0, ly = 0.0;
      bool pen = false;
      for (const char* p = StrokeLetter(ch); *p; ) {
        if (*p == ' ') { pen = false; ++p; continue; }
        if (!p[1]) break;
        const double x = at + (p[0] - '0') / 6.0, y = (p[1] - '0') / 6.0;
        if (pen) line(lx, ly, x, y);
        lx = x;
        ly = y;
        pen = true;
        p += 2;
      }
      at += 5.2 / 6.0;
    }
    return;
  }
  switch (e.shape) {
  case 130: line(0, -1, 0, 1); break;
  case 131: line(0, 0, 1, 1); line(1, 1, 2, 0); break;
  case 132: line(0, -1, 2, -1); line(2, -1, 2, 1); line(2, 1, 0, 1); line(0, 1, 0, -1); break;
  case 133:
    for (int i = 0; i < 12; ++i) {
      const double a = 0.5235987755982988 * i, b = 0.5235987755982988 * (i + 1);
      line(1 + std::cos(a), std::sin(a), 1 + std::cos(b), std::sin(b));
    }
    break;
  case 134: line(0, 0, 0, 1); line(0, 1, 1, 1.6); line(1, 1.6, 2, 1); line(2, 1, 2, 0); break;
  default: break;
  }
}

constexpr int kMaxLinetypeSegmentsPerCall = 100000;

/// Locate the active non-zero pattern element at \p inCyc within [0, \p cyc).
/// Guarantees 0 <= *outIdx < pat->count and *outElWorld > 0 so callers never index out of bounds
/// when \p inCyc lands within floating-point epsilon of \p cyc or hits a zero-length dot element.
void FindPatternElement(const Pattern* pat, double sc, double cyc, double* inCyc, int* outIdx, double* outAcc,
                        double* outElWorld) {
  double c = *inCyc;
  if (c < 0.0 || c >= cyc) {
    c = std::fmod(c, cyc);
    if (c < 0.0)
      c += cyc;
  }
  double acc = 0.0;
  for (int i = 0; i < pat->count; ++i) {
    const double w = std::fabs(pat->elems[i]) * sc;
    if (w <= 0.0)
      continue;
    if (c < acc + w - 1e-12) {
      *inCyc = c;
      *outIdx = i;
      *outAcc = acc;
      *outElWorld = w;
      return;
    }
    acc += w;
  }
  // Landed within epsilon of the cycle end; wrap cleanly to the first non-zero element.
  for (int i = 0; i < pat->count; ++i) {
    const double w = std::fabs(pat->elems[i]) * sc;
    if (w > 0.0) {
      *inCyc = 0.0;
      *outIdx = i;
      *outAcc = 0.0;
      *outElWorld = w;
      return;
    }
  }
  *inCyc = 0.0;
  *outIdx = 0;
  *outAcc = 0.0;
  *outElWorld = cyc;
}

/// Liang-Barsky clip of the 2D segment (x0,y0)->(x1,y1) against [-halfExtent, +halfExtent]^2.
/// Returns false when the segment lies completely outside the square; otherwise writes the visible
/// parameter range [*t0Out, *t1Out] subset of [0, 1].
bool ClipSegmentToOriginSquare(double x0, double y0, double x1, double y1, double halfExtent, double* t0Out,
                               double* t1Out) {
  const double dx = x1 - x0;
  const double dy = y1 - y0;
  const double p[4] = {-dx, dx, -dy, dy};
  const double q[4] = {x0 + halfExtent, halfExtent - x0, y0 + halfExtent, halfExtent - y0};
  double t0 = 0.0;
  double t1 = 1.0;
  for (int i = 0; i < 4; ++i) {
    if (p[i] == 0.0) {
      if (q[i] < 0.0)
        return false;
      continue;
    }
    const double t = q[i] / p[i];
    if (p[i] < 0.0) {
      if (t > t1)
        return false;
      t0 = std::max(t0, t);
    } else {
      if (t < t0)
        return false;
      t1 = std::min(t1, t);
    }
  }
  *t0Out = t0;
  *t1Out = t1;
  return true;
}

} // namespace

bool CadLinetypeNameEqCi(const std::string& a, const std::string& b) {
  if (a.size() != b.size())
    return false;
  for (size_t i = 0; i < a.size(); ++i) {
    if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
      return false;
  }
  return true;
}

std::string CadCanonicalLinetypeNameForDxf(const std::string& raw) {
  const std::string t = TrimAscii(raw);
  if (t.empty())
    return t;
  if (EqCiAscii(t, "ByLayer") || EqCiAscii(t, "BYLAYER"))
    return "ByLayer";
  if (EqCiAscii(t, "ByBlock") || EqCiAscii(t, "BYBLOCK"))
    return "ByBlock";
  if (EqCiAscii(t, "Continuous") || EqCiAscii(t, "CONTINUOUS"))
    return "Continuous";
  if (EqCiAscii(t, "Dashed") || EqCiAscii(t, "DASHED"))
    return "DASHED";
  if (EqCiAscii(t, "Hidden") || EqCiAscii(t, "HIDDEN"))
    return "HIDDEN";
  if (EqCiAscii(t, "Center") || EqCiAscii(t, "CENTER") || EqCiAscii(t, "Centre") || EqCiAscii(t, "CENTRE"))
    return "CENTER";
  if (EqCiAscii(t, "Phantom") || EqCiAscii(t, "PHANTOM"))
    return "PHANTOM";
  if (EqCiAscii(t, "Divide") || EqCiAscii(t, "DIVIDE") || EqCiAscii(t, "Divided"))
    return "DIVIDE";
  if (EqCiAscii(t, "Border") || EqCiAscii(t, "BORDER"))
    return "BORDER";
  return t;
}

bool CadLinetypeIsSolidCi(const std::string& name) {
  const std::string c = CadCanonicalLinetypeNameForDxf(name);
  return c.empty() || EqCiAscii(c, "Continuous") || EqCiAscii(c, "ByLayer") || EqCiAscii(c, "ByBlock");
}

void CadTessellateLinetypeSegmentVc(float x0, float y0, float z0, float x1, float y1, float z1,
                                     const std::string& linetypeName, float patternScaleWorld, const float rgba[4],
                                     std::vector<float>* outVerts7) {
  if (!outVerts7)
    return;
  const std::string canon = CadCanonicalLinetypeNameForDxf(linetypeName);
  if (CadLinetypeIsSolidCi(canon)) {
    EmitSolidSegVc(x0, y0, z0, x1, y1, z1, rgba, outVerts7);
    return;
  }
  const Pattern* pat = FindPatternCi(canon);
  if (!pat) {
    EmitSolidSegVc(x0, y0, z0, x1, y1, z1, rgba, outVerts7);
    return;
  }
  const float dx = x1 - x0;
  const float dy = y1 - y0;
  const float len = std::hypot(dx, dy);
  if (len < 1e-8f) {
    EmitSolidSegVc(x0, y0, z0, x1, y1, z1, rgba, outVerts7);
    return;
  }
  const float ux = dx / len;
  const float uy = dy / len;
  const double sc = std::max(static_cast<double>(patternScaleWorld), 1e-9) * pat->scale;
  double cyc = 0;
  for (int i = 0; i < pat->count; ++i)
    cyc += std::fabs(pat->elems[i]) * sc;
  if (!std::isfinite(len) || cyc < 1e-12 ||
      static_cast<double>(len) / cyc > static_cast<double>(kMaxLinetypeSegmentsPerCall)) {
    EmitSolidSegVc(x0, y0, z0, x1, y1, z1, rgba, outVerts7);
    return;
  }

  double pos = 0;
  int emitted = 0;
  while (pos < static_cast<double>(len) - 1e-9) {
    if (emitted >= kMaxLinetypeSegmentsPerCall) {
      const float sx = x0 + ux * static_cast<float>(pos);
      const float sy = y0 + uy * static_cast<float>(pos);
      EmitSolidSegVc(sx, sy, z0, x1, y1, z1, rgba, outVerts7);
      break;
    }
    double inCyc = std::fmod(pos, cyc);
    double acc = 0;
    int ei = 0;
    double elWorld = 0;
    FindPatternElement(pat, sc, cyc, &inCyc, &ei, &acc, &elWorld);
    const double into = inCyc - acc;
    const bool draw = pat->elems[ei] > 0;
    const double remainInElem = elWorld - into;
    const double remainLine = static_cast<double>(len) - pos;
    const double step = std::min(remainInElem, remainLine);
    if (step <= 1e-12)
      break;
    const double nextPos = pos + step;
    if (!(nextPos > pos))
      break;
    if (draw) {
      const float sx = x0 + ux * static_cast<float>(pos);
      const float sy = y0 + uy * static_cast<float>(pos);
      const float ex = x0 + ux * static_cast<float>(nextPos);
      const float ey = y0 + uy * static_cast<float>(nextPos);
      EmitSolidSegVc(sx, sy, z0, ex, ey, z1, rgba, outVerts7);
      ++emitted;
    }
    if (step >= remainInElem - 1e-12)
      for (const CadLinetypeEmbed& e : pat->embeds)
        if (e.afterElement == ei) {
          EmitEmbed(e, x0 + ux * nextPos, y0 + uy * nextPos, z0, ux, uy, sc, rgba, outVerts7);
          ++emitted;
        }
    pos = nextPos;
  }
}

void CadTessellateLinetypeChainVc(const float* xy, int nPts, float z, bool closed, const std::string& linetypeName,
                                  float patternScaleWorld, const float rgba[4], std::vector<float>* outVerts7,
                                  const float* zPerPt, float clipHalfExtent) {
  if (!xy || nPts < 2 || !outVerts7)
    return;
  // Elevation of point i: its own when the caller supplied a per-vertex array, else the chain's.
  const auto zAt = [&](int i) { return zPerPt ? zPerPt[i] : z; };
  const std::string canon = CadCanonicalLinetypeNameForDxf(linetypeName);
  const Pattern* pat = CadLinetypeIsSolidCi(canon) ? nullptr : FindPatternCi(canon);
  double cyc = 0;
  const double sc = std::max(static_cast<double>(patternScaleWorld), 1e-9) * (pat ? pat->scale : 1.0);
  if (pat) {
    for (int i = 0; i < pat->count; ++i)
      cyc += std::fabs(pat->elems[i]) * sc;
  }
  // Solid linetype, unknown pattern name, or a degenerate zero-length cycle: one segment per edge.
  if (!pat || cyc < 1e-12) {
    const int nSeg = closed ? nPts : nPts - 1;
    for (int i = 0; i < nSeg; ++i) {
      const int j = (i + 1) % nPts;
      EmitSolidSegVc(xy[i * 2], xy[i * 2 + 1], zAt(i), xy[j * 2], xy[j * 2 + 1], zAt(j), rgba, outVerts7);
    }
    return;
  }

  const int nSeg = closed ? nPts : nPts - 1;
  const double clipR = (clipHalfExtent > 0.f && std::isfinite(clipHalfExtent))
                           ? static_cast<double>(clipHalfExtent)
                           : 0.0;
  double patAcc = 0;
  int emitted = 0;
  for (int si = 0; si < nSeg; ++si) {
    const int j = (si + 1) % nPts;
    const float x0 = xy[si * 2];
    const float y0 = xy[si * 2 + 1];
    const float x1 = xy[j * 2];
    const float y1 = xy[j * 2 + 1];
    const float z0 = zAt(si);
    const float z1 = zAt(j);
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float slen = std::hypot(dx, dy);
    if (!std::isfinite(slen) || slen < 1e-8f)
      continue;
    const double slenD = static_cast<double>(slen);
    double t0 = 0.0;
    double t1 = 1.0;
    if (clipR > 0.0) {
      if (!ClipSegmentToOriginSquare(x0, y0, x1, y1, clipR, &t0, &t1)) {
        // Off-screen chord: advance dash phase in O(1) without emitting vertices.
        patAcc = std::fmod(patAcc + slenD, cyc);
        continue;
      }
    }
    const float ux = dx / slen;
    const float uy = dy / slen;
    // Each dash starts and ends partway along the edge, so its endpoints take the edge's
    // elevation interpolated at the same parameter — otherwise a dashed sloped segment would
    // stair-step between two flat levels.
    const auto zAlong = [&](double along) {
      return z0 + (z1 - z0) * static_cast<float>(along / slenD);
    };
    const double uStart = t0 * slenD;
    const double uEnd = t1 * slenD;
    if (uStart > 0.0)
      patAcc = std::fmod(patAcc + uStart, cyc);
    const double visLen = uEnd - uStart;
    if (visLen <= 1e-9) {
      patAcc = std::fmod(patAcc + (slenD - uStart), cyc);
      continue;
    }
    const int budget = kMaxLinetypeSegmentsPerCall - emitted;
    if (budget <= 0 || visLen / cyc > static_cast<double>(budget)) {
      // Sub-pixel dash density or safety cap reached: emit the visible span as one solid chord.
      const float sx = x0 + ux * static_cast<float>(uStart);
      const float sy = y0 + uy * static_cast<float>(uStart);
      const float ex = x0 + ux * static_cast<float>(uEnd);
      const float ey = y0 + uy * static_cast<float>(uEnd);
      EmitSolidSegVc(sx, sy, zAlong(uStart), ex, ey, zAlong(uEnd), rgba, outVerts7);
      ++emitted;
      patAcc = std::fmod(patAcc + (slenD - uStart), cyc);
      continue;
    }
    double u = uStart;
    while (u < uEnd - 1e-9) {
      if (emitted >= kMaxLinetypeSegmentsPerCall) {
        const float sx = x0 + ux * static_cast<float>(u);
        const float sy = y0 + uy * static_cast<float>(u);
        const float ex = x0 + ux * static_cast<float>(uEnd);
        const float ey = y0 + uy * static_cast<float>(uEnd);
        EmitSolidSegVc(sx, sy, zAlong(u), ex, ey, zAlong(uEnd), rgba, outVerts7);
        u = uEnd;
        break;
      }
      double inCyc = std::fmod(patAcc, cyc);
      double acc = 0;
      int ei = 0;
      double elWorld = 0;
      FindPatternElement(pat, sc, cyc, &inCyc, &ei, &acc, &elWorld);
      const double into = inCyc - acc;
      const bool draw = pat->elems[ei] > 0;
      const double remainInElem = elWorld - into;
      const double remainLine = uEnd - u;
      const double step = std::min(remainInElem, remainLine);
      if (step <= 1e-12)
        break;
      const double nextU = u + step;
      if (!(nextU > u))
        break;
      if (draw) {
        const float sx = x0 + ux * static_cast<float>(u);
        const float sy = y0 + uy * static_cast<float>(u);
        const float ex = x0 + ux * static_cast<float>(nextU);
        const float ey = y0 + uy * static_cast<float>(nextU);
        EmitSolidSegVc(sx, sy, zAlong(u), ex, ey, zAlong(nextU), rgba, outVerts7);
        ++emitted;
      }
      if (step >= remainInElem - 1e-12)
        for (const CadLinetypeEmbed& e : pat->embeds)
          if (e.afterElement == ei) {
            EmitEmbed(e, x0 + ux * nextU, y0 + uy * nextU, zAlong(nextU), ux, uy, sc, rgba, outVerts7);
            ++emitted;
          }
      patAcc = std::fmod(patAcc + step, cyc);
      u = nextU;
    }
    if (slenD > u)
      patAcc = std::fmod(patAcc + (slenD - u), cyc);
  }
}

void CadTessellateLinetypePolylineVc(const float* xy, int nPts, float z, const std::string& linetypeName,
                                    float patternScaleWorld, const float rgba[4], std::vector<float>* outVerts7) {
  CadTessellateLinetypeChainVc(xy, nPts, z, false, linetypeName, patternScaleWorld, rgba, outVerts7);
}

bool CadLinetypeUseDrawing(const std::vector<CadLinetypeDef>& defs) {
  if (defs == DrawingDefs())
    return false;
  DrawingDefs() = defs;
  DrawingPatterns().clear();
  for (const CadLinetypeDef& def : defs)
    if (!CadLinetypeIsSolidCi(def.name))
      DrawingPatterns()[LowerAscii(def.name)] = MakePattern(def);
  return true;
}

void CadLinetypeUseLibrary(const std::vector<CadLinetypeDef>& defs) {
  LibraryPatterns().clear();
  for (const CadLinetypeDef& def : defs)
    LibraryPatterns()[LowerAscii(def.name)] = MakePattern(def);
}

std::vector<CadLinetypeDef> CadLinetypeParseLin(const std::string& text) {
  std::vector<CadLinetypeDef> out;
  std::istringstream in(text);
  std::string line;
  CadLinetypeDef def;
  bool named = false;
  while (std::getline(in, line)) {
    line = TrimAscii(line);
    if (line.empty() || line[0] == ';')
      continue;
    if (line[0] == '*') {
      def = CadLinetypeDef{};
      const size_t comma = line.find(',');
      def.name = TrimAscii(line.substr(1, comma == std::string::npos ? std::string::npos : comma - 1));
      def.description = comma == std::string::npos ? std::string() : TrimAscii(line.substr(comma + 1));
      named = !def.name.empty();
      continue;
    }
    if (!named || std::toupper(static_cast<unsigned char>(line[0])) != 'A')
      continue;
    named = false;
    // Fields are separated by commas, but not inside [ ].
    std::vector<std::string> fields;
    std::string field;
    int depth = 0;
    for (char c : line) {
      if (c == '[') ++depth;
      if (c == ']') --depth;
      if (c == ',' && depth == 0) { fields.push_back(TrimAscii(field)); field.clear(); continue; }
      field.push_back(c);
    }
    fields.push_back(TrimAscii(field));
    for (size_t f = 1; f < fields.size(); ++f) {
      const std::string& item = fields[f];
      if (item.empty())
        continue;
      if (item[0] != '[') {
        def.elements.push_back(std::strtod(item.c_str(), nullptr));
        continue;
      }
      CadLinetypeEmbed e;
      e.afterElement = std::max(0, static_cast<int>(def.elements.size()) - 1);
      std::istringstream parts(item.substr(1, item.rfind(']') == std::string::npos ? std::string::npos : item.rfind(']') - 1));
      std::string part;
      for (int n = 0; std::getline(parts, part, ','); ++n) {
        part = TrimAscii(part);
        if (n == 0) {
          if (part.size() >= 2 && part.front() == '"') e.text = part.substr(1, part.size() - 2);
          else if (EqCiAscii(part, "TRACK1")) e.shape = 130;
          else if (EqCiAscii(part, "ZIG")) e.shape = 131;
          else if (EqCiAscii(part, "BOX")) e.shape = 132;
          else if (EqCiAscii(part, "CIRC1")) e.shape = 133;
          else if (EqCiAscii(part, "BAT")) e.shape = 134;
        } else if (n > 1 && part.size() > 2 && part[1] == '=') {
          const double v = std::strtod(part.c_str() + 2, nullptr);
          switch (std::tolower(static_cast<unsigned char>(part[0]))) {
          case 's': e.scale = v; break;
          case 'x': e.offsetX = v; break;
          case 'y': e.offsetY = v; break;
          case 'r': e.rotationRad = v * 3.14159265358979323846 / 180.0; break;
          case 'a': e.rotationRad = v * 3.14159265358979323846 / 180.0; e.absoluteRotation = true; break;
          default: break;
          }
        }
      }
      if (!e.text.empty() || e.shape != 0)
        def.embeds.push_back(std::move(e));
    }
    if (!def.elements.empty())
      out.push_back(def);
  }
  return out;
}

double CadLinetypeCycle(const std::string& name) {
  const Pattern* pat = CadLinetypeIsSolidCi(name) ? nullptr : FindPatternCi(CadCanonicalLinetypeNameForDxf(name));
  double cycle = 0.0;
  if (pat)
    for (double e : pat->elems)
      cycle += std::fabs(e) * pat->scale;
  return cycle;
}

std::vector<std::string> CadLinetypeNames() {
  std::map<std::string, std::string> names;  // lower-case -> as spelled
  for (const char* plain : {"Continuous", "DASHED", "HIDDEN", "CENTER", "PHANTOM", "DIVIDE", "BORDER"})
    names.emplace(LowerAscii(plain), plain);
  for (const auto& [key, pattern] : LibraryPatterns()) {
    std::string upper = key;
    for (char& c : upper) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    names.emplace(key, upper);
  }
  for (const CadLinetypeDef& def : DrawingDefs())
    names[LowerAscii(def.name)] = def.name;
  std::vector<std::string> out{"Continuous"};
  for (const auto& [key, name] : names)
    if (key != "continuous" && !CadLinetypeIsSolidCi(name))
      out.push_back(name);
  return out;
}

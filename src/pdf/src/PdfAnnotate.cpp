#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "GoSurvey/Pdf/PdfAnnotate.hpp"

#include "GoSurvey/Core/CadFontName.hpp"
#include "GoSurvey/Pdf/PdfDocument.hpp"
#include "GoSurvey/Core/ShxFont.hpp"

#include <fpdf_annot.h>
#include <fpdf_edit.h>
#include <fpdf_save.h>
#include <fpdfview.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <system_error>

namespace pdfview {

// ---------------------------------------------------------------------------------------------------
// Annot / AnnotSession
// ---------------------------------------------------------------------------------------------------

bool Annot::operator==(const Annot& o) const {
  return kind == o.kind && page == o.page && x0 == o.x0 && y0 == o.y0 && x1 == o.x1 && y1 == o.y1 &&
         color == o.color && thickness == o.thickness && fill == o.fill && text == o.text && font == o.font &&
         bold == o.bold && italic == o.italic && fontFile == o.fontFile && fontSize == o.fontSize && pts == o.pts &&
         decimals == o.decimals && offset == o.offset;
}

// ---------------------------------------------------------------------------------------------------
// Dimension values (REQ-391)
// ---------------------------------------------------------------------------------------------------

double PathLengthPt(const std::vector<std::pair<float, float>>& pts, bool closed) {
  double sum = 0.0;  // subtracted in double: a float difference would round again (issue #1908)
  const auto between = [](const std::pair<float, float>& p, const std::pair<float, float>& q) {
    return std::hypot(static_cast<double>(q.first) - p.first, static_cast<double>(q.second) - p.second);
  };
  for (size_t i = 1; i < pts.size(); ++i)
    sum += between(pts[i - 1], pts[i]);
  if (closed && pts.size() > 2)
    sum += between(pts.back(), pts.front());
  return sum;
}

double PolygonAreaSqPt(const std::vector<std::pair<float, float>>& pts) {
  double twice = 0.0;
  for (size_t i = 0; i < pts.size(); ++i) {
    const auto& a = pts[i];
    const auto& b = pts[(i + 1) % pts.size()];
    twice += static_cast<double>(a.first) * b.second - static_cast<double>(b.first) * a.second;
  }
  return std::fabs(twice) * 0.5;
}

double AngleDegrees(const std::vector<std::pair<float, float>>& pts) {
  if (pts.size() < 3)
    return 0.0;
  const double ax = static_cast<double>(pts[0].first) - pts[1].first, ay = static_cast<double>(pts[0].second) - pts[1].second;
  const double bx = static_cast<double>(pts[2].first) - pts[1].first, by = static_cast<double>(pts[2].second) - pts[1].second;
  // By sine and cosine together: a cosine alone loses angles near 0 and 180 degrees (issue #1908).
  return std::atan2(std::fabs(ax * by - ay * bx), ax * bx + ay * by) * 180.0 / 3.14159265358979323846;
}

bool DimensionComplete(const Annot& a) {
  switch (a.kind) {
  case Annot::Kind::Length: return a.pts.size() == 2;
  case Annot::Kind::PolyLength: return a.pts.size() >= 2;
  case Annot::Kind::Area: return a.pts.size() >= 3;
  case Annot::Kind::Angle: return a.pts.size() == 3;
  default: return false;
  }
}

DimLine LengthDimLine(const Annot& a) {
  DimLine d;
  if (a.pts.size() < 2)
    return d;
  const float dx = a.pts[1].first - a.pts[0].first, dy = a.pts[1].second - a.pts[0].second;
  const float len = std::hypot(dx, dy);
  if (len > 1e-6f) {
    d.nx = -dy / len;
    d.ny = dx / len;
  }
  d.x0 = a.pts[0].first + d.nx * a.offset;
  d.y0 = a.pts[0].second + d.ny * a.offset;
  d.x1 = a.pts[1].first + d.nx * a.offset;
  d.y1 = a.pts[1].second + d.ny * a.offset;
  return d;
}

void PlaceDimensionPreview(Annot& a, std::pair<float, float> pointer) {
  if (a.kind == Annot::Kind::Length && !a.pts.empty()) {
    const DimLine line = LengthDimLine(a);
    a.offset = (pointer.first - a.pts[0].first) * line.nx + (pointer.second - a.pts[0].second) * line.ny;
  } else if (a.kind == Annot::Kind::Angle) {
    a.pts.push_back(pointer);
  }
}

float DimensionLabelAngleDeg(const Annot& a) {
  if (a.kind != Annot::Kind::Length || a.pts.size() < 2)
    return 0.f;
  float deg = std::atan2(a.pts[1].second - a.pts[0].second, a.pts[1].first - a.pts[0].first) * 180.f / 3.14159265f;
  if (deg > 90.f)
    deg -= 180.f;
  else if (deg <= -90.f)
    deg += 180.f;
  return deg;
}

std::pair<float, float> DimensionLabelAnchor(const Annot& a) {
  const auto& pts = a.pts;
  if (pts.empty())
    return {0.f, 0.f};
  const float fs = std::max(4.f, a.fontSize);
  float ax = 0.f, ay = 0.f;
  if (a.kind == Annot::Kind::Length && pts.size() >= 2) {
    const DimLine d = LengthDimLine(a);
    const float mx = (d.x0 + d.x1) * 0.5f, my = (d.y0 + d.y1) * 0.5f;
    // The label sits just above its line: along the "up" of the text, which is the line's left normal turned
    // with the label so it stays on the readable side.
    const float rad = DimensionLabelAngleDeg(a) * 3.14159265f / 180.f;
    return {mx - std::sin(rad) * fs * 0.45f, my + std::cos(rad) * fs * 0.45f};
  }
  if (a.kind == Annot::Kind::Area) {
    for (const auto& p : pts) {
      ax += p.first;
      ay += p.second;
    }
    ax /= static_cast<float>(pts.size());
    ay /= static_cast<float>(pts.size());
  } else if (a.kind == Annot::Kind::Angle && pts.size() >= 3) {
    const float d1x = pts[0].first - pts[1].first, d1y = pts[0].second - pts[1].second;
    const float d2x = pts[2].first - pts[1].first, d2y = pts[2].second - pts[1].second;
    const float l1 = std::max(1e-3f, std::hypot(d1x, d1y)), l2 = std::max(1e-3f, std::hypot(d2x, d2y));
    float bx = d1x / l1 + d2x / l2, by = d1y / l1 + d2y / l2;
    const float bl = std::hypot(bx, by);
    if (bl < 1e-3f) { // a straight angle: the bisector is perpendicular to the line
      bx = -d1y / l1;
      by = d1x / l1;
    } else {
      bx /= bl;
      by /= bl;
    }
    ax = pts[1].first + bx * fs * 2.5f;
    ay = pts[1].second + by * fs * 2.5f;
  } else {
    float best = -1.f;
    for (size_t i = 1; i < pts.size(); ++i) {
      const float len = std::hypot(pts[i].first - pts[i - 1].first, pts[i].second - pts[i - 1].second);
      if (len > best) {
        best = len;
        ax = (pts[i].first + pts[i - 1].first) * 0.5f;
        ay = (pts[i].second + pts[i - 1].second) * 0.5f;
      }
    }
  }
  return {ax, ay};
}

namespace {
// A filled arrowhead with its tip at (tx,ty), its body running back along the unit direction (ux,uy).
DimStroke Arrowhead(float tx, float ty, float ux, float uy, float length) {
  const float w = length * 0.3f;
  return {{{tx, ty}, {tx + ux * length - uy * w, ty + uy * length + ux * w}, {tx + ux * length + uy * w, ty + uy * length - ux * w}}, true};
}
} // namespace

std::vector<DimStroke> DimensionStrokes(const Annot& a) {
  std::vector<DimStroke> out;
  if (!DimensionComplete(a))
    return out;
  const float fs = std::max(4.f, a.fontSize);
  if (a.kind == Annot::Kind::Length) {
    const DimLine d = LengthDimLine(a);
    out.push_back({{{d.x0, d.y0}, {d.x1, d.y1}}, false});
    if (std::fabs(a.offset) > 0.5f) { // extension lines, with a small gap at the measured point and an overshoot
      const float s = a.offset > 0.f ? 1.f : -1.f, gap = std::min(2.f, std::fabs(a.offset) * 0.3f), over = 2.f;
      for (int i = 0; i < 2; ++i) {
        const auto& p = a.pts[static_cast<size_t>(i)];
        out.push_back({{{p.first + d.nx * s * gap, p.second + d.ny * s * gap},
                        {(i == 0 ? d.x0 : d.x1) + d.nx * s * over, (i == 0 ? d.y0 : d.y1) + d.ny * s * over}}, false});
      }
    }
    const float len = std::hypot(d.x1 - d.x0, d.y1 - d.y0);
    if (len > 1e-3f) {
      const float ux = (d.x1 - d.x0) / len, uy = (d.y1 - d.y0) / len;
      const float al = std::clamp(fs * 0.6f, 2.f, len / 3.f);
      out.push_back(Arrowhead(d.x0, d.y0, ux, uy, al));
      out.push_back(Arrowhead(d.x1, d.y1, -ux, -uy, al));
    }
    return out;
  }
  out.push_back({a.pts, false});
  if (a.kind == Annot::Kind::Area)
    out.back().pts.push_back(a.pts.front());
  if (a.kind == Annot::Kind::Angle) { // an arc between the legs, inside the label, with an arrow at each end
    const auto& c = a.pts[1];
    const float l1 = std::hypot(a.pts[0].first - c.first, a.pts[0].second - c.second);
    const float l2 = std::hypot(a.pts[2].first - c.first, a.pts[2].second - c.second);
    const float r = std::min(fs * 1.6f, 0.8f * std::min(l1, l2));
    if (r > 1e-3f) {
      const float t0 = std::atan2(a.pts[0].second - c.second, a.pts[0].first - c.first);
      float sweep = std::atan2(a.pts[2].second - c.second, a.pts[2].first - c.first) - t0;
      while (sweep > 3.14159265f) sweep -= 6.2831853f;
      while (sweep <= -3.14159265f) sweep += 6.2831853f;
      DimStroke arc;
      constexpr int kSteps = 32;
      for (int i = 0; i <= kSteps; ++i) {
        const float t = t0 + sweep * static_cast<float>(i) / kSteps;
        arc.pts.emplace_back(c.first + r * std::cos(t), c.second + r * std::sin(t));
      }
      out.push_back(arc);
      const float arcLen = std::fabs(sweep) * r;
      if (arcLen > 1e-3f) {
        const float al = std::clamp(fs * 0.6f, 1.f, arcLen / 3.f), sg = sweep >= 0.f ? 1.f : -1.f, t1 = t0 + sweep;
        out.push_back(Arrowhead(arc.pts.front().first, arc.pts.front().second, -std::sin(t0) * sg, std::cos(t0) * sg, al));
        out.push_back(Arrowhead(arc.pts.back().first, arc.pts.back().second, std::sin(t1) * sg, -std::cos(t1) * sg, al));
      }
    }
  }
  return out;
}

std::string DimensionLabel(const Annot& a, const PageScale& s) {
  const std::string u = UnitLabel(s.realUnit);
  switch (a.kind) {
  case Annot::Kind::Length:
  case Annot::Kind::PolyLength:
    return FormatValue(s.PointsToReal(PathLengthPt(a.pts, false)), a.decimals) + " " + u;
  case Annot::Kind::Area:
    return "A = " + FormatValue(s.SqPointsToReal(PolygonAreaSqPt(a.pts)), a.decimals) + " sq " + u + "\nP = " +
           FormatValue(s.PointsToReal(PathLengthPt(a.pts, true)), a.decimals) + " " + u;
  case Annot::Kind::Angle:
    return FormatValue(AngleDegrees(a.pts), a.decimals) + "\xC2\xB0";
  default:
    return {};
  }
}

void AnnotSession::Push() {
  undo_.push_back(state_);
  redo_.clear();
}

int AnnotSession::Add(const Annot& a) {
  Push();
  state_.items.push_back(a);
  return static_cast<int>(state_.items.size()) - 1;
}

bool AnnotSession::Remove(int index) {
  if (index < 0 || index >= static_cast<int>(state_.items.size()))
    return false;
  Push();
  state_.items.erase(state_.items.begin() + index);
  return true;
}

bool AnnotSession::Replace(int index, const Annot& a) {
  if (index < 0 || index >= static_cast<int>(state_.items.size()) || state_.items[static_cast<size_t>(index)] == a)
    return false;
  Push();
  state_.items[static_cast<size_t>(index)] = a;
  return true;
}

bool AnnotSession::SetScales(const std::map<int, PageScale>& changes, const ScaleCheck* alsoAdd) {
  State next = state_;
  for (const auto& [page, scale] : changes)
    next.scales[page] = scale;
  if (alsoAdd != nullptr)
    next.checks.push_back(*alsoAdd);
  if (next == state_ && alsoAdd == nullptr)
    return false;
  Push();
  state_ = std::move(next);
  return true;
}

int AnnotSession::AddCheck(const ScaleCheck& c) {
  Push();
  state_.checks.push_back(c);
  return static_cast<int>(state_.checks.size()) - 1;
}

bool AnnotSession::RemoveCheck(int index) {
  if (index < 0 || index >= static_cast<int>(state_.checks.size()))
    return false;
  Push();
  state_.checks.erase(state_.checks.begin() + index);
  return true;
}

bool AnnotSession::Undo() {
  if (undo_.empty())
    return false;
  redo_.push_back(state_);
  state_ = std::move(undo_.back());
  undo_.pop_back();
  return true;
}

bool AnnotSession::Redo() {
  if (redo_.empty())
    return false;
  undo_.push_back(state_);
  state_ = std::move(redo_.back());
  redo_.pop_back();
  return true;
}

void EstimateTextBox(const std::string& utf8, float fontSize, float& wPt, float& hPt) {
  size_t lines = 1, widest = 0, cur = 0;
  for (unsigned char c : utf8) {
    if (c == '\n') {
      ++lines;
      cur = 0;
    } else if ((c & 0xC0) != 0x80) { // count code points, not bytes
      widest = std::max(widest, ++cur);
    }
  }
  wPt = std::max(1.f, static_cast<float>(widest)) * fontSize * 0.55f;
  hPt = static_cast<float>(lines) * fontSize * 1.2f;
}

Shx::Font* StrokeFontFor(const std::string& family, const std::string& text) {
  if (!cadfont::PreferShxStrokes(family, text))
    return nullptr;
  Shx::Font* f = Shx::Resolve(family);
  return f != nullptr && f->valid() ? f : nullptr;
}

void MeasureText(const std::string& family, const std::string& utf8, float size, float& wPt, float& hPt) {
  Shx::Font* f = StrokeFontFor(family, utf8);
  if (f == nullptr) {
    EstimateTextBox(utf8, size, wPt, hPt);
    return;
  }
  size_t lines = 1;
  float widest = 0.f;
  size_t from = 0;
  while (true) {
    const size_t nl = utf8.find('\n', from);
    const std::string line = utf8.substr(from, nl == std::string::npos ? std::string::npos : nl - from);
    widest = std::max(widest, Shx::MeasureWidthPx(*f, line, size));
    if (nl == std::string::npos)
      break;
    ++lines;
    from = nl + 1;
  }
  wPt = std::max(1.f, widest);
  hPt = static_cast<float>(lines) * size * kStrokeLineSpacing;
}

// Revision cloud shape: scallop length grows with the line width; each scallop bulges out about 0.4 of its chord (a cubic
// Bezier's control points sit 4/3 of the rise away from the chord).
constexpr float kCloudMinChord = 6.f, kCloudChordPerWidth = 8.f, kCloudChordBase = 8.f, kCloudBulge = 0.4f, kBezierArc = 4.f / 3.f;

std::vector<CloudArc> RevCloudArcs(const Annot& a) {
  std::vector<CloudArc> arcs;
  const auto& pts = a.pts;
  if (pts.size() < 3)
    return arcs;
  double area2 = 0.0; // twice the signed area: positive when the corners run counter-clockwise
  for (size_t i = 0; i < pts.size(); ++i) {
    const auto& p = pts[i];
    const auto& q = pts[(i + 1) % pts.size()];
    area2 += static_cast<double>(p.first) * q.second - static_cast<double>(q.first) * p.second;
  }
  const float outward = area2 >= 0.0 ? -1.f : 1.f; // which side of each edge is the outside
  const float chord = std::max(kCloudMinChord, a.thickness * kCloudChordPerWidth + kCloudChordBase);
  for (size_t i = 0; i < pts.size(); ++i) {
    const auto& p = pts[i];
    const auto& q = pts[(i + 1) % pts.size()];
    const float dx = q.first - p.first, dy = q.second - p.second, len = std::hypot(dx, dy);
    if (len < 1e-3f)
      continue;
    const int n = std::max(1, static_cast<int>(std::lround(len / chord)));
    const float nx = outward * -dy / len, ny = outward * dx / len;
    const float h = kCloudBulge * (len / n) * kBezierArc; // control offset: the arc rises about 0.4 of its chord
    for (int k = 0; k < n; ++k) {
      CloudArc c;
      c.x0 = p.first + dx * k / n;
      c.y0 = p.second + dy * k / n;
      c.x1 = p.first + dx * (k + 1) / n;
      c.y1 = p.second + dy * (k + 1) / n;
      c.c1x = c.x0 + nx * h;
      c.c1y = c.y0 + ny * h;
      c.c2x = c.x1 + nx * h;
      c.c2y = c.y1 + ny * h;
      arcs.push_back(c);
    }
  }
  return arcs;
}

namespace {
void SetBoundsFromPoints(Annot& annotation) {
  if (annotation.pts.empty())
    return;
  annotation.x0 = annotation.x1 = annotation.pts.front().first;
  annotation.y0 = annotation.y1 = annotation.pts.front().second;
  for (const auto& point : annotation.pts) {
    annotation.x0 = std::min(annotation.x0, point.first);
    annotation.x1 = std::max(annotation.x1, point.first);
    annotation.y0 = std::min(annotation.y0, point.second);
    annotation.y1 = std::max(annotation.y1, point.second);
  }
}
} // namespace

LeaderGeom LeaderLine(const Annot& a) {
  LeaderGeom g;
  const float tx = a.pts.empty() ? a.x0 : a.pts[0].first, ty = a.pts.empty() ? a.y0 : a.pts[0].second;
  const float l = std::min(a.x0, a.x1), r = std::max(a.x0, a.x1), b = std::min(a.y0, a.y1), t = std::max(a.y0, a.y1);
  const float cx = (l + r) * 0.5f, cy = (b + t) * 0.5f;
  const float mids[4][2] = {{l, cy}, {r, cy}, {cx, t}, {cx, b}};
  int best = 0;
  float bestD = 1e30f;
  for (int i = 0; i < 4; ++i) {
    const float d = std::hypot(mids[i][0] - tx, mids[i][1] - ty);
    if (d < bestD) {
      bestD = d;
      best = i;
    }
  }
  g.sx = mids[best][0];
  g.sy = mids[best][1];
  g.tx = tx;
  g.ty = ty;
  const float len = std::hypot(g.sx - tx, g.sy - ty);
  if (len > 1e-3f) {
    const float al = std::min(std::max(6.f, a.thickness * 3.f + 4.f), len * 0.8f), aw = al * 0.35f;
    const float ux = (g.sx - tx) / len, uy = (g.sy - ty) / len; // from the tip back along the line
    g.w1x = tx + ux * al - uy * aw;
    g.w1y = ty + uy * al + ux * aw;
    g.w2x = tx + ux * al + uy * aw;
    g.w2y = ty + uy * al - ux * aw;
  } else {
    g.w1x = g.w2x = tx;
    g.w1y = g.w2y = ty;
  }
  return g;
}

// ---------------------------------------------------------------------------------------------------
// Writing
// ---------------------------------------------------------------------------------------------------

namespace {

std::vector<unsigned short> Utf16(const std::string& s) {
  std::vector<unsigned short> out;
  for (size_t i = 0; i < s.size();) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    unsigned cp = 0xFFFD;
    size_t len = 1;
    if (c < 0x80) {
      cp = c;
    } else if ((c >> 5) == 0x6 && i + 1 < s.size()) {
      cp = ((c & 0x1Fu) << 6) | (static_cast<unsigned char>(s[i + 1]) & 0x3Fu);
      len = 2;
    } else if ((c >> 4) == 0xE && i + 2 < s.size()) {
      cp = ((c & 0x0Fu) << 12) | ((static_cast<unsigned char>(s[i + 1]) & 0x3Fu) << 6) |
           (static_cast<unsigned char>(s[i + 2]) & 0x3Fu);
      len = 3;
    } else if ((c >> 3) == 0x1E && i + 3 < s.size()) {
      cp = ((c & 0x07u) << 18) | ((static_cast<unsigned char>(s[i + 1]) & 0x3Fu) << 12) |
           ((static_cast<unsigned char>(s[i + 2]) & 0x3Fu) << 6) | (static_cast<unsigned char>(s[i + 3]) & 0x3Fu);
      len = 4;
    }
    i += len;
    if (cp >= 0x10000) {
      cp -= 0x10000;
      out.push_back(static_cast<unsigned short>(0xD800 + (cp >> 10)));
      out.push_back(static_cast<unsigned short>(0xDC00 + (cp & 0x3FF)));
    } else {
      out.push_back(static_cast<unsigned short>(cp));
    }
  }
  out.push_back(0);
  return out;
}

std::string Utf8(const std::vector<unsigned short>& u16, size_t n) {
  std::string out;
  for (size_t i = 0; i < n; ++i) {
    unsigned cp = u16[i];
    if (cp >= 0xD800 && cp < 0xDC00 && i + 1 < n) {
      cp = 0x10000 + ((cp - 0xD800) << 10) + (u16[i + 1] - 0xDC00u);
      ++i;
    }
    if (cp < 0x80) {
      out += static_cast<char>(cp);
    } else if (cp < 0x800) {
      out += static_cast<char>(0xC0 | (cp >> 6));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
      out += static_cast<char>(0xE0 | (cp >> 12));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
      out += static_cast<char>(0xF0 | (cp >> 18));
      out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    }
  }
  return out;
}

bool SetString(FPDF_ANNOTATION a, const char* key, const std::string& utf8) {
  const std::vector<unsigned short> w = Utf16(utf8);
  return FPDFAnnot_SetStringValue(a, key, reinterpret_cast<FPDF_WIDESTRING>(w.data())) != 0;
}

std::string GetString(FPDF_ANNOTATION a, const char* key) {
  const unsigned long bytes = FPDFAnnot_GetStringValue(a, key, nullptr, 0);
  if (bytes < 2)
    return {};
  std::vector<unsigned short> buf(bytes / 2 + 1, 0);
  FPDFAnnot_GetStringValue(a, key, reinterpret_cast<FPDF_WCHAR*>(buf.data()), bytes);
  return Utf8(buf, bytes / 2 - 1);
}

struct Rgb {
  unsigned r, g, b;
};
Rgb Split(unsigned c) { return {(c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF}; }

std::string Num(float v) {
  char b[32];
  std::snprintf(b, sizeof(b), "%.4f", static_cast<double>(v));
  return b;
}

// A colour component 0..255 as the PDF 0..1 number: enough digits that PDFium's truncating read gives the byte back.
std::string Comp(unsigned v) {
  char b[32];
  std::snprintf(b, sizeof(b), "%.6f", (static_cast<double>(v) + 0.001) / 255.0);
  return b;
}

// The PDF font behind a text annotation: a standard font by name, or an embedded TrueType file.
std::string StandardFontName(const Annot& a) {
  std::string f = a.font;
  std::string fam = "Helvetica";
  if (f.rfind("Times", 0) == 0)
    fam = "Times";
  else if (f.rfind("Courier", 0) == 0)
    fam = "Courier";
  if (fam == "Times")
    return a.bold ? (a.italic ? "Times-BoldItalic" : "Times-Bold") : (a.italic ? "Times-Italic" : "Times-Roman");
  return fam + (a.bold ? (a.italic ? "-BoldOblique" : "-Bold") : (a.italic ? "-Oblique" : ""));
}

constexpr size_t kPadChars = 200; // room, inside the placeholder annotation, for the Line / FreeText byte patch

// One annotation that PDFium cannot write as-is: it is created as a Stamp (which keeps the drawn objects as its
// appearance) and rewritten to its true type in the saved bytes (D-2026-10-06-e).
struct Patch {
  std::string marker;     ///< unique /NM value that finds the annotation in the saved file
  std::string subtype;    ///< "Line" or "FreeText"
  std::string extra;      ///< for a Line: "/L[x1 y1 x2 y2]/C[r g b]/Border[0 0 w]"
};

bool AddRect(FPDF_PAGE page, const Annot& a) {
  const float t = std::max(0.f, a.thickness);
  const float l = std::min(a.x0, a.x1), r = std::max(a.x0, a.x1);
  const float b = std::min(a.y0, a.y1), tp = std::max(a.y0, a.y1);
  const bool ellipse = a.kind == Annot::Kind::Ellipse;
  FPDF_ANNOTATION an = FPDFPage_CreateAnnot(page, ellipse ? FPDF_ANNOT_CIRCLE : FPDF_ANNOT_SQUARE);
  if (an == nullptr)
    return false;
  const Rgb c = Split(a.color);
  FS_RECTF rc{l - t / 2, tp + t / 2, r + t / 2, b - t / 2}; // left, top, right, bottom
  bool ok = FPDFAnnot_SetRect(an, &rc) != 0;
  ok = ok && FPDFAnnot_SetColor(an, FPDFANNOT_COLORTYPE_Color, c.r, c.g, c.b, 255) != 0;
  if (a.fill)
    ok = ok && FPDFAnnot_SetColor(an, FPDFANNOT_COLORTYPE_InteriorColor, c.r, c.g, c.b, 255) != 0;
  ok = ok && FPDFAnnot_SetBorder(an, 0.f, 0.f, t) != 0;
  if (!a.text.empty()) // REQ-393: a change region's note ("Added ...") shows as the annotation's comment
    ok = ok && SetString(an, "Contents", a.text);
  // The appearance PDFium does not generate for us: the shape, in page space, inside the annotation rect.
  std::ostringstream ap;
  ap << "q " << Comp(c.r) << " " << Comp(c.g) << " " << Comp(c.b) << " RG ";
  if (a.fill)
    ap << Comp(c.r) << " " << Comp(c.g) << " " << Comp(c.b) << " rg ";
  ap << Num(t) << " w ";
  if (!ellipse) {
    ap << Num(l) << " " << Num(b) << " " << Num(r - l) << " " << Num(tp - b) << " re ";
  } else {
    const float cx = (l + r) / 2, cy = (b + tp) / 2, rx = (r - l) / 2, ry = (tp - b) / 2, k = 0.5522847f;
    ap << Num(cx + rx) << " " << Num(cy) << " m ";
    ap << Num(cx + rx) << " " << Num(cy + k * ry) << " " << Num(cx + k * rx) << " " << Num(cy + ry) << " " << Num(cx)
       << " " << Num(cy + ry) << " c ";
    ap << Num(cx - k * rx) << " " << Num(cy + ry) << " " << Num(cx - rx) << " " << Num(cy + k * ry) << " " << Num(cx - rx)
       << " " << Num(cy) << " c ";
    ap << Num(cx - rx) << " " << Num(cy - k * ry) << " " << Num(cx - k * rx) << " " << Num(cy - ry) << " " << Num(cx)
       << " " << Num(cy - ry) << " c ";
    ap << Num(cx + k * rx) << " " << Num(cy - ry) << " " << Num(cx + rx) << " " << Num(cy - k * ry) << " " << Num(cx + rx)
       << " " << Num(cy) << " c h ";
  }
  ap << (a.fill ? "B" : "S") << " Q";
  const std::vector<unsigned short> w = Utf16(ap.str());
  ok = ok && FPDFAnnot_SetAP(an, FPDF_ANNOT_APPEARANCEMODE_NORMAL, reinterpret_cast<FPDF_WIDESTRING>(w.data())) != 0;
  FPDFPage_CloseAnnot(an);
  return ok;
}

// A Stamp annotation holding the given page objects; its rectangle is exactly their bounds.
FPDF_ANNOTATION NewObjectAnnot(FPDF_PAGE page, const std::vector<FPDF_PAGEOBJECT>& objs) {
  FPDF_ANNOTATION an = FPDFPage_CreateAnnot(page, FPDF_ANNOT_STAMP);
  if (an == nullptr)
    return nullptr;
  float l = 1e30f, b = 1e30f, r = -1e30f, t = -1e30f;
  for (FPDF_PAGEOBJECT o : objs) {
    float ol, ob, orr, ot;
    if (FPDFPageObj_GetBounds(o, &ol, &ob, &orr, &ot)) {
      l = std::min(l, ol);
      b = std::min(b, ob);
      r = std::max(r, orr);
      t = std::max(t, ot);
    }
  }
  // The rectangle goes in first: PDFium takes the appearance's BBox from it when the objects are appended.
  FS_RECTF rc{l, t, r, b};
  if (!FPDFAnnot_SetRect(an, &rc)) {
    FPDFPage_CloseAnnot(an);
    return nullptr;
  }
  for (FPDF_PAGEOBJECT o : objs)
    if (!FPDFAnnot_AppendObject(an, o)) {
      FPDFPage_CloseAnnot(an);
      return nullptr;
    }
  return an;
}

bool AddLine(FPDF_PAGE page, const Annot& a, int serial, std::vector<Patch>& patches) {
  const Rgb c = Split(a.color);
  FPDF_PAGEOBJECT path = FPDFPageObj_CreateNewPath(a.x0, a.y0);
  if (path == nullptr)
    return false;
  FPDFPath_LineTo(path, a.x1, a.y1);
  FPDFPageObj_SetStrokeColor(path, c.r, c.g, c.b, 255);
  FPDFPageObj_SetStrokeWidth(path, std::max(0.1f, a.thickness));
  FPDFPath_SetDrawMode(path, 0, 1);
  FPDFPageObj_Transform(path, 1, 0, 0, 1, 0, 0); // makes PDFium work out the object's bounds, stroke width included
  FPDF_ANNOTATION an = NewObjectAnnot(page, {path});
  if (an == nullptr) {
    FPDFPageObj_Destroy(path);
    return false;
  }
  Patch p;
  char id[16];
  std::snprintf(id, sizeof(id), "gsa%05d", serial);
  p.marker = id;
  p.subtype = "Line";
  // PDFium refuses colour and border on a Stamp, so they ride in the same patch as the end points.
  p.extra = "/L[" + Num(a.x0) + " " + Num(a.y0) + " " + Num(a.x1) + " " + Num(a.y1) + "]/C[" + Comp(c.r) + " " +
            Comp(c.g) + " " + Comp(c.b) + "]/Border[0 0 " + Num(std::max(0.1f, a.thickness)) + "]";
  bool ok = SetString(an, "NM", p.marker);
  ok = ok && SetString(an, "GSPAD", std::string(kPadChars, 'x'));
  FPDFPage_CloseAnnot(an);
  if (ok)
    patches.push_back(p);
  return ok;
}

void StrokeLine(std::vector<FPDF_PAGEOBJECT>& objs, Shx::Font& f, const std::string& text, float size, unsigned color,
                float bx, float by, float cs, float sn);

FPDF_PAGEOBJECT StrokePath(const std::vector<std::pair<float, float>>& pts, const Rgb& c, float width, bool fillToo) {
  FPDF_PAGEOBJECT p = FPDFPageObj_CreateNewPath(pts[0].first, pts[0].second);
  if (p == nullptr)
    return nullptr;
  for (size_t i = 1; i < pts.size(); ++i)
    FPDFPath_LineTo(p, pts[i].first, pts[i].second);
  if (fillToo)
    FPDFPath_Close(p);
  FPDFPageObj_SetStrokeColor(p, c.r, c.g, c.b, 255);
  FPDFPageObj_SetStrokeWidth(p, width);
  if (fillToo)
    FPDFPageObj_SetFillColor(p, c.r, c.g, c.b, 255);
  FPDFPath_SetDrawMode(p, fillToo ? 2 : 0, 1);
  FPDFPageObj_Transform(p, 1, 0, 0, 1, 0, 0);
  return p;
}

// A Length with its offset (REQ-391): extension lines from the two measured points to the dimension line, the
// dimension line with an arrow at each end, and the label turned along the line. Same placeholder-then-patch as
// the other dimensions; /L is the dimension line and /LL the (negated) offset back to the measured points.
bool AddLengthDimension(FPDF_DOCUMENT doc, FPDF_PAGE page, const Annot& a, const PageScale& scale, int serial,
                        std::vector<Patch>& patches, std::string& error) {
  const Rgb c = Split(a.color);
  const float w = std::max(0.1f, a.thickness);
  const float fs = std::max(4.f, a.fontSize);
  const DimLine d = LengthDimLine(a);
  std::vector<FPDF_PAGEOBJECT> objs;
  const auto add = [&](FPDF_PAGEOBJECT o) {
    if (o != nullptr)
      objs.push_back(o);
  };
  for (const DimStroke& stroke : DimensionStrokes(a))
    add(StrokePath(stroke.pts, c, stroke.filled ? 0.1f : w, stroke.filled));
  const std::string label = DimensionLabel(a, scale);
  Shx::Font* sf = StrokeFontFor(a.font, label);
  FPDF_FONT font = sf != nullptr ? nullptr : FPDFText_LoadStandardFont(doc, "Helvetica");
  if (sf == nullptr && font == nullptr) {
    for (FPDF_PAGEOBJECT o : objs)
      FPDFPageObj_Destroy(o);
    error = "the font for the dimension label could not be loaded";
    return false;
  }
  {
    float tw = 0.f, th = 0.f;
    MeasureText(a.font, label, fs, tw, th);
    const float rad = DimensionLabelAngleDeg(a) * 3.14159265f / 180.f, cs = std::cos(rad), sn = std::sin(rad);
    const auto [ax, ay] = DimensionLabelAnchor(a); // the middle of the label
    if (sf != nullptr) { // stroke text: centred on the anchor, half the cap height down from the middle
      StrokeLine(objs, *sf, label, fs, a.color, ax - cs * tw * 0.5f + sn * fs * 0.5f, ay - sn * tw * 0.5f - cs * fs * 0.5f, cs, sn);
    }
    FPDF_PAGEOBJECT t = sf != nullptr ? nullptr : FPDFPageObj_CreateTextObj(doc, font, fs);
    if (t != nullptr) {
      const std::vector<unsigned short> u16 = Utf16(label);
      FPDFText_SetText(t, reinterpret_cast<FPDF_WIDESTRING>(u16.data()));
      FPDFPageObj_SetFillColor(t, c.r, c.g, c.b, 255);
      // Baseline start: back half the text width along the line, down 0.3 of the size so the text is centred on the anchor.
      const float px = ax - cs * tw * 0.5f + sn * fs * 0.3f, py = ay - sn * tw * 0.5f - cs * fs * 0.3f;
      FPDFPageObj_Transform(t, cs, sn, -sn, cs, px, py);
      objs.push_back(t);
    }
  }
  FPDF_ANNOTATION an = NewObjectAnnot(page, objs);
  if (an == nullptr) {
    for (FPDF_PAGEOBJECT o : objs)
      FPDFPageObj_Destroy(o);
    error = "PDFium could not create a dimension annotation";
    return false;
  }
  Patch p;
  char id[16];
  std::snprintf(id, sizeof(id), "gsa%05d", serial);
  p.marker = id;
  p.subtype = "Line";
  p.extra = "/L[" + Num(d.x0) + " " + Num(d.y0) + " " + Num(d.x1) + " " + Num(d.y1) + "]/LL " + Num(-a.offset) +
            "/LLE 0/IT/LineDimension/C[" + Comp(c.r) + " " + Comp(c.g) + " " + Comp(c.b) + "]/Border[0 0 " + Num(w) +
            "]/Measure" + BuildMeasureDict(scale);
  bool ok = SetString(an, "NM", p.marker);
  ok = ok && SetString(an, "GSPAD", std::string(p.extra.size() + 48, 'x'));
  ok = ok && SetString(an, "Contents", label);
  FPDFPage_CloseAnnot(an);
  if (ok)
    patches.push_back(p);
  else
    error = "PDFium could not fill in a dimension annotation";
  return ok;
}

// A scaled dimension (REQ-391): a Stamp placeholder drawn as the path plus its label, then rewritten to a true
// Line / PolyLine / Polygon carrying the page's /Measure (D-2026-10-06-e).
bool AddDimension(FPDF_DOCUMENT doc, FPDF_PAGE page, const Annot& a, const PageScale& scale, int serial,
                  std::vector<Patch>& patches, std::string& error) {
  if (!DimensionComplete(a)) {
    error = "a dimension on page " + std::to_string(a.page + 1) + " has too few points";
    return false;
  }
  if (a.kind == Annot::Kind::Length)
    return AddLengthDimension(doc, page, a, scale, serial, patches, error);
  const Rgb c = Split(a.color);
  const auto& pts = a.pts;
  const bool closed = a.kind == Annot::Kind::Area;
  FPDF_PAGEOBJECT path = FPDFPageObj_CreateNewPath(pts[0].first, pts[0].second);
  if (path == nullptr)
    return false;
  for (size_t i = 1; i < pts.size(); ++i)
    FPDFPath_LineTo(path, pts[i].first, pts[i].second);
  if (closed)
    FPDFPath_Close(path);
  FPDFPageObj_SetStrokeColor(path, c.r, c.g, c.b, 255);
  FPDFPageObj_SetStrokeWidth(path, std::max(0.1f, a.thickness));
  FPDFPath_SetDrawMode(path, 0, 1);
  FPDFPageObj_Transform(path, 1, 0, 0, 1, 0, 0);
  std::vector<FPDF_PAGEOBJECT> objs = {path};
  if (a.kind == Annot::Kind::Angle) { // the arc and its arrows; the legs are `path`
    const auto strokes = DimensionStrokes(a);
    for (size_t i = 1; i < strokes.size(); ++i)
      if (FPDF_PAGEOBJECT o = StrokePath(strokes[i].pts, c, strokes[i].filled ? 0.1f : std::max(0.1f, a.thickness), strokes[i].filled))
        objs.push_back(o);
  }

  const float fs = std::max(4.f, a.fontSize);
  const auto [ax, ay] = DimensionLabelAnchor(a);
  const std::string label = DimensionLabel(a, scale);
  Shx::Font* sf = StrokeFontFor(a.font, label);
  FPDF_FONT font = sf != nullptr ? nullptr : FPDFText_LoadStandardFont(doc, "Helvetica");
  if (sf == nullptr && font == nullptr) {
    for (FPDF_PAGEOBJECT o : objs)
      FPDFPageObj_Destroy(o);
    error = "the font for the dimension label could not be loaded";
    return false;
  }
  float tw = 0.f, th = 0.f;
  MeasureText(a.font, label, fs, tw, th);
  const float pitch = fs * (sf != nullptr ? kStrokeLineSpacing : 1.2f);
  // The first line sits above the anchor, later ones below it.
  float baseline = sf != nullptr ? ay - fs * 0.5f + (th - pitch) : ay + fs * 0.4f + (th - fs * 1.2f);
  std::istringstream lines(label);
  std::string line;
  while (std::getline(lines, line)) {
    float w1 = 0.f, h1 = 0.f;
    MeasureText(a.font, line, fs, w1, h1);
    if (sf != nullptr) {
      StrokeLine(objs, *sf, line, fs, a.color, ax - w1 * 0.5f, baseline, 1.f, 0.f);
      baseline -= pitch;
      continue;
    }
    FPDF_PAGEOBJECT t = FPDFPageObj_CreateTextObj(doc, font, fs);
    if (t == nullptr)
      break;
    const std::vector<unsigned short> w = Utf16(line);
    FPDFText_SetText(t, reinterpret_cast<FPDF_WIDESTRING>(w.data()));
    FPDFPageObj_SetFillColor(t, c.r, c.g, c.b, 255);
    FPDFPageObj_Transform(t, 1, 0, 0, 1, ax - w1 * 0.5f, baseline);
    objs.push_back(t);
    baseline -= fs * 1.2f;
  }
  FPDF_ANNOTATION an = NewObjectAnnot(page, objs);
  if (an == nullptr) {
    for (FPDF_PAGEOBJECT o : objs)
      FPDFPageObj_Destroy(o);
    error = "PDFium could not create a dimension annotation";
    return false;
  }
  Patch p;
  char id[16];
  std::snprintf(id, sizeof(id), "gsa%05d", serial);
  p.marker = id;
  std::string vertices;
  for (const auto& pt : pts)
    vertices += (vertices.empty() ? "" : " ") + Num(pt.first) + " " + Num(pt.second);
  const std::string style = "/C[" + Comp(c.r) + " " + Comp(c.g) + " " + Comp(c.b) + "]/Border[0 0 " +
                            Num(std::max(0.1f, a.thickness)) + "]";
  switch (a.kind) {
  case Annot::Kind::Length:
    p.subtype = "Line";
    p.extra = "/L[" + vertices + "]/IT/LineDimension" + style + "/Measure" + BuildMeasureDict(scale);
    break;
  case Annot::Kind::PolyLength:
    p.subtype = "PolyLine";
    p.extra = "/Vertices[" + vertices + "]/IT/PolyLineDimension" + style + "/Measure" + BuildMeasureDict(scale);
    break;
  case Annot::Kind::Area:
    p.subtype = "Polygon";
    p.extra = "/Vertices[" + vertices + "]/IT/PolygonDimension" + style + "/Measure" + BuildMeasureDict(scale);
    break;
  default: // Angle: the standard has no angle dimension, so a labelled PolyLine with a GoSurvey mark
    p.subtype = "PolyLine";
    p.extra = "/Vertices[" + vertices + "]/GSKind(angle)" + style;
    break;
  }
  bool ok = SetString(an, "NM", p.marker);
  ok = ok && SetString(an, "GSPAD", std::string(p.extra.size() + 48, 'x'));
  ok = ok && SetString(an, "Contents", label);
  FPDFPage_CloseAnnot(an);
  if (ok)
    patches.push_back(p);
  else
    error = "PDFium could not fill in a dimension annotation";
  return ok;
}

// The font a note (or a Leader's text) is written in: the embedded TrueType file when it has one, else the
// standard PDF font. Null, with `error` set, when neither loads.
FPDF_FONT LoadNoteFont(FPDF_DOCUMENT doc, const Annot& a, std::string& error) {
  FPDF_FONT font = nullptr;
  std::string fontBytes;
  if (!a.fontFile.empty()) {
    std::ifstream in(std::filesystem::u8path(a.fontFile), std::ios::binary);
    fontBytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    if (!fontBytes.empty())
      font = FPDFText_LoadFont(doc, reinterpret_cast<const uint8_t*>(fontBytes.data()),
                               static_cast<uint32_t>(fontBytes.size()), FPDF_FONT_TRUETYPE, 0);
  }
  if (font == nullptr)
    font = FPDFText_LoadStandardFont(doc, StandardFontName(a).c_str());
  if (font == nullptr)
    error = "the font \"" + a.font + "\" could not be loaded";
  return font;
}

// One line of SHX stroke text as stroked paths (the way the plot writes it): baseline-left at (bx, by), turned by
// (cs, sn), `size` the text height. A PDF has no way to embed an SHX font, so the strokes are the text.
void StrokeLine(std::vector<FPDF_PAGEOBJECT>& objs, Shx::Font& f, const std::string& text, float size, unsigned color,
                float bx, float by, float cs, float sn) {
  const Rgb c = Split(color);
  const float s = size / f.capHeight(), width = std::max(0.3f, size * 0.07f);
  float pen = 0.f;
  for (unsigned char ch : text) {
    if (ch == '\n')
      continue;
    const Shx::Glyph* g = f.glyph(ch);
    if (g == nullptr)
      continue;
    const auto map = [&](const Shx::Vec2& p, float& x, float& y) {
      const float lx = (pen + p.x) * s, ly = p.y * s;
      x = bx + lx * cs - ly * sn;
      y = by + lx * sn + ly * cs;
    };
    for (const auto& stroke : g->strokes) {
      if (stroke.size() < 2)
        continue;
      float x, y;
      map(stroke[0], x, y);
      FPDF_PAGEOBJECT path = FPDFPageObj_CreateNewPath(x, y);
      if (path == nullptr)
        continue;
      for (size_t i = 1; i < stroke.size(); ++i) {
        map(stroke[i], x, y);
        FPDFPath_LineTo(path, x, y);
      }
      FPDFPageObj_SetStrokeColor(path, c.r, c.g, c.b, 255);
      FPDFPageObj_SetStrokeWidth(path, width);
      FPDFPath_SetDrawMode(path, 0, 1);
      FPDFPageObj_SetLineCap(path, FPDF_LINECAP_ROUND);
      FPDFPageObj_SetLineJoin(path, FPDF_LINEJOIN_ROUND);
      FPDFPageObj_Transform(path, 1, 0, 0, 1, 0, 0);
      objs.push_back(path);
    }
    pen += g->advance;
  }
}

// One text object per line of the note (stroked paths for an SHX font `sf`), the first line's top at `top` and its
// left at `left`.
void NoteTextObjects(FPDF_DOCUMENT doc, FPDF_FONT font, Shx::Font* sf, const Annot& a, float left, float top,
                     std::vector<FPDF_PAGEOBJECT>& objs) {
  const Rgb c = Split(a.color);
  std::istringstream lines(a.text);
  std::string line;
  float baseline = top - a.fontSize * (sf != nullptr ? 1.f : 0.9f);
  const float pitch = a.fontSize * (sf != nullptr ? kStrokeLineSpacing : 1.2f);
  while (std::getline(lines, line)) {
    if (sf != nullptr) {
      StrokeLine(objs, *sf, line, a.fontSize, a.color, left, baseline, 1.f, 0.f);
    } else if (!line.empty()) {
      FPDF_PAGEOBJECT t = FPDFPageObj_CreateTextObj(doc, font, a.fontSize);
      if (t == nullptr)
        break;
      const std::vector<unsigned short> w = Utf16(line);
      FPDFText_SetText(t, reinterpret_cast<FPDF_WIDESTRING>(w.data()));
      FPDFPageObj_SetFillColor(t, c.r, c.g, c.b, 255);
      FPDFPageObj_Transform(t, 1, 0, 0, 1, left, baseline);
      objs.push_back(t);
    }
    baseline -= pitch;
  }
}

// The entries both note kinds carry: /DA, the text, and the font label our own reader gets the font back from.
bool SetNoteEntries(FPDF_ANNOTATION an, const Annot& a, const std::string& marker, size_t padChars) {
  const Rgb c = Split(a.color);
  const std::string da = "/Helv " + Num(a.fontSize) + " Tf " + Comp(c.r) + " " + Comp(c.g) + " " + Comp(c.b) + " rg";
  bool ok = SetString(an, "NM", marker);
  ok = ok && SetString(an, "GSPAD", std::string(padChars, 'x'));
  ok = ok && SetString(an, "DA", da);
  ok = ok && SetString(an, "Contents", a.text);
  ok = ok && SetString(an, "GSFont", a.font + "|" + (a.bold ? "b" : "-") + "|" + (a.italic ? "i" : "-"));
  return ok;
}

bool AddText(FPDF_DOCUMENT doc, FPDF_PAGE page, const Annot& a, int serial, std::vector<Patch>& patches,
             std::string& error) {
  Shx::Font* sf = StrokeFontFor(a.font, a.text);
  FPDF_FONT font = sf != nullptr ? nullptr : LoadNoteFont(doc, a, error);
  if (sf == nullptr && font == nullptr)
    return false;
  std::vector<FPDF_PAGEOBJECT> objs;
  NoteTextObjects(doc, font, sf, a, std::min(a.x0, a.x1), std::max(a.y0, a.y1), objs);
  if (objs.empty()) {
    error = "a text note has no text";
    return false;
  }
  FPDF_ANNOTATION an = NewObjectAnnot(page, objs);
  if (an == nullptr) {
    for (FPDF_PAGEOBJECT o : objs)
      FPDFPageObj_Destroy(o);
    error = "PDFium could not create the text annotation";
    return false;
  }
  Patch p;
  char id[16];
  std::snprintf(id, sizeof(id), "gsa%05d", serial);
  p.marker = id;
  p.subtype = "FreeText";
  const bool ok = SetNoteEntries(an, a, p.marker, kPadChars);
  FPDFPage_CloseAnnot(an);
  if (ok)
    patches.push_back(p);
  else
    error = "PDFium could not fill in the text annotation";
  return ok;
}

// A Leader (REQ-396): a FreeText callout. The placeholder draws the box, its text and the arrow; the patch makes it
// a FreeText of intent FreeTextCallout whose /CL starts at the arrow tip. GSLeader keeps the tip and box for our
// own reader (the annotation's /Rect also covers the arrow).
bool AddLeader(FPDF_DOCUMENT doc, FPDF_PAGE page, const Annot& a, int serial, std::vector<Patch>& patches,
               std::string& error) {
  if (a.pts.empty() || a.text.empty()) {
    error = "a leader has no tip or no text";
    return false;
  }
  Shx::Font* sf = StrokeFontFor(a.font, a.text);
  FPDF_FONT font = sf != nullptr ? nullptr : LoadNoteFont(doc, a, error);
  if (sf == nullptr && font == nullptr)
    return false;
  const Rgb c = Split(a.color);
  const float w = std::max(0.1f, a.thickness);
  const float l = std::min(a.x0, a.x1), r = std::max(a.x0, a.x1), b = std::min(a.y0, a.y1), t = std::max(a.y0, a.y1);
  const LeaderGeom g = LeaderLine(a);
  std::vector<FPDF_PAGEOBJECT> objs;
  const auto add = [&](FPDF_PAGEOBJECT o) {
    if (o != nullptr)
      objs.push_back(o);
  };
  add(StrokePath({{l, t}, {r, t}, {r, b}, {l, b}, {l, t}}, c, w, false));
  add(StrokePath({{g.sx, g.sy}, {g.tx, g.ty}}, c, w, false));
  add(StrokePath({{g.tx, g.ty}, {g.w1x, g.w1y}, {g.w2x, g.w2y}}, c, 0.1f, true));
  NoteTextObjects(doc, font, sf, a, l + kLeaderPad, t - kLeaderPad, objs);
  FPDF_ANNOTATION an = NewObjectAnnot(page, objs);
  if (an == nullptr) {
    for (FPDF_PAGEOBJECT o : objs)
      FPDFPageObj_Destroy(o);
    error = "PDFium could not create the leader annotation";
    return false;
  }
  Patch p;
  char id[16];
  std::snprintf(id, sizeof(id), "gsa%05d", serial);
  p.marker = id;
  p.subtype = "FreeText";
  p.extra = "/IT/FreeTextCallout/CL[" + Num(g.tx) + " " + Num(g.ty) + " " + Num(g.sx) + " " + Num(g.sy) +
            "]/LE/OpenArrow";
  bool ok = SetNoteEntries(an, a, p.marker, p.extra.size() + 48);
  ok = ok && SetString(an, "GSLeader",
                       Num(g.tx) + " " + Num(g.ty) + " " + Num(l) + " " + Num(b) + " " + Num(r) + " " + Num(t) + " " + Num(w));
  FPDFPage_CloseAnnot(an);
  if (ok)
    patches.push_back(p);
  else
    error = "PDFium could not fill in the leader annotation";
  return ok;
}

// A revision cloud: a Square annotation (so any reader shows a markup) whose appearance is the scalloped outline;
// GSRevCloud keeps the corners and the stroke width for our own reader.
bool AddRevCloud(FPDF_PAGE page, const Annot& a) {
  const std::vector<CloudArc> arcs = RevCloudArcs(a);
  if (arcs.empty())
    return true; // fewer than three distinct corners (a malformed file): nothing to draw, and that must not stop the save
  const float t = std::max(0.1f, a.thickness);
  float l = 1e30f, b = 1e30f, r = -1e30f, tp = -1e30f;
  const auto grow = [&](float x, float y) {
    l = std::min(l, x);
    r = std::max(r, x);
    b = std::min(b, y);
    tp = std::max(tp, y);
  };
  for (const CloudArc& c : arcs) {
    grow(c.x0, c.y0);
    grow(c.x1, c.y1);
    grow(c.c1x, c.c1y);
    grow(c.c2x, c.c2y);
  }
  FPDF_ANNOTATION an = FPDFPage_CreateAnnot(page, FPDF_ANNOT_SQUARE);
  if (an == nullptr)
    return false;
  const Rgb c = Split(a.color);
  FS_RECTF rc{l - t, tp + t, r + t, b - t};
  bool ok = FPDFAnnot_SetRect(an, &rc) != 0;
  ok = ok && FPDFAnnot_SetColor(an, FPDFANNOT_COLORTYPE_Color, c.r, c.g, c.b, 255) != 0;
  ok = ok && FPDFAnnot_SetBorder(an, 0.f, 0.f, t) != 0;
  std::ostringstream ap;
  ap << "q " << Comp(c.r) << " " << Comp(c.g) << " " << Comp(c.b) << " RG " << Num(t) << " w 1 j ";
  ap << Num(arcs.front().x0) << " " << Num(arcs.front().y0) << " m ";
  for (const CloudArc& arc : arcs)
    ap << Num(arc.c1x) << " " << Num(arc.c1y) << " " << Num(arc.c2x) << " " << Num(arc.c2y) << " " << Num(arc.x1) << " "
       << Num(arc.y1) << " c ";
  ap << "S Q";
  std::string corners = Num(t);
  for (const auto& p : a.pts)
    corners += " " + Num(p.first) + " " + Num(p.second);
  ok = ok && SetString(an, "GSRevCloud", corners);
  const std::vector<unsigned short> w = Utf16(ap.str());
  ok = ok && FPDFAnnot_SetAP(an, FPDF_ANNOT_APPEARANCEMODE_NORMAL, reinterpret_cast<FPDF_WIDESTRING>(w.data())) != 0;
  FPDFPage_CloseAnnot(an);
  return ok;
}

// Viewer page coordinates (points from the displayed page's bottom-left) -> page user space, found by asking
// PDFium where three viewer points land. Identity for an ordinary unrotated page that starts at zero.
struct ViewerToUser {
  bool identity = true;
  double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0; ///< ux = a x + c y + e,  uy = b x + d y + f
  void Pt(float& x, float& y) const {
    const double ux = a * x + c * y + e, uy = b * x + d * y + f;
    x = static_cast<float>(ux);
    y = static_cast<float>(uy);
  }
  void Apply(Annot& m) const {
    Pt(m.x0, m.y0);
    Pt(m.x1, m.y1);
    for (auto& p : m.pts)
      Pt(p.first, p.second);
  }
  void UnPt(float& x, float& y) const {
    const double det = a * d - b * c;
    if (std::fabs(det) < 1e-12) return;
    const double ux = x - e, uy = y - f;
    const double vx = (d * ux - c * uy) / det, vy = (-b * ux + a * uy) / det;
    x = static_cast<float>(vx); y = static_cast<float>(vy);
  }
  void Unapply(Annot& m) const {
    UnPt(m.x0, m.y0); UnPt(m.x1, m.y1);
    for (auto& p : m.pts) UnPt(p.first, p.second);
    if (m.kind == Annot::Kind::Rect || m.kind == Annot::Kind::Ellipse || m.kind == Annot::Kind::Text || m.kind == Annot::Kind::Leader) {
      if (m.x0 > m.x1) std::swap(m.x0, m.x1);
      if (m.y0 > m.y1) std::swap(m.y0, m.y1);
    } else if (m.kind == Annot::Kind::RevCloud && !m.pts.empty()) {
      // The viewer-to-user rotation can reverse either axis. Rebuild the box from every transformed corner;
      // RevCloud's saved PDF rectangle is only an envelope and its original diagonal may now be reversed.
      SetBoundsFromPoints(m);
    }
  }
};

ViewerToUser MakeViewerToUser(FPDF_PAGE page) {
  ViewerToUser m;
  const double W = FPDF_GetPageWidthF(page), H = FPDF_GetPageHeightF(page);
  constexpr int kScale = 8;
  const int dw = std::max(1, static_cast<int>(std::lround(W * kScale))), dh = std::max(1, static_cast<int>(std::lround(H * kScale)));
  const double sx = dw / std::max(1e-3, W), sy = dh / std::max(1e-3, H);
  const auto toUser = [&](double vx, double vy, double& ux, double& uy) {
    FPDF_DeviceToPage(page, 0, 0, dw, dh, 0, static_cast<int>(std::lround(vx * sx)), static_cast<int>(std::lround((H - vy) * sy)), &ux, &uy);
  };
  double ox = 0, oy = 0, x1 = 0, y1 = 0, x2 = 0, y2 = 0;
  toUser(0, 0, ox, oy);
  toUser(100, 0, x1, y1);
  toUser(0, 100, x2, y2);
  m.a = (x1 - ox) / 100.0;
  m.b = (y1 - oy) / 100.0;
  m.c = (x2 - ox) / 100.0;
  m.d = (y2 - oy) / 100.0;
  m.e = ox;
  m.f = oy;
  m.identity = std::fabs(m.a - 1) < 1e-3 && std::fabs(m.b) < 1e-3 && std::fabs(m.c) < 1e-3 && std::fabs(m.d - 1) < 1e-3 &&
               std::fabs(m.e) < 0.2 && std::fabs(m.f) < 0.2;
  return m;
}

struct MemWriter : FPDF_FILEWRITE {
  std::string bytes;
};
int WriteMem(FPDF_FILEWRITE* self, const void* data, unsigned long size) {
  static_cast<MemWriter*>(self)->bytes.append(static_cast<const char*>(data), size);
  return 1;
}

// Rewrites each placeholder annotation to its true type, in place and at the same total length, so no
// cross-reference offset moves. Returns "" or the reason it could not.
std::string ApplyPatches(std::string& bytes, const std::vector<Patch>& patches) {
  for (const Patch& p : patches) {
    const std::string nm = "/NM(" + p.marker + ")";
    const size_t at = bytes.find(nm);
    if (at == std::string::npos)
      return "the saved file did not contain an expected annotation entry";
    const size_t objStart = bytes.rfind(" obj", at);
    const size_t objEnd = bytes.find("endobj", at);
    if (objStart == std::string::npos || objEnd == std::string::npos)
      return "the saved file's annotation object could not be located";
    std::string obj = bytes.substr(objStart, objEnd - objStart);

    const std::string oldType = "/Subtype/Stamp";
    const size_t st = obj.find(oldType);
    const size_t padAt = obj.find("/GSPAD(");
    if (st == std::string::npos || padAt == std::string::npos)
      return "the saved file's annotation entries were not in the expected form";
    const size_t padEnd = obj.find(')', padAt);
    if (padEnd == std::string::npos)
      return "the saved file's annotation padding was not in the expected form";
    const std::string newType = "/Subtype/" + p.subtype;
    const long delta = static_cast<long>(newType.size()) - static_cast<long>(oldType.size());
    const size_t padLen = padEnd + 1 - padAt;
    const long room = static_cast<long>(padLen) - delta;
    if (room < static_cast<long>(p.extra.size()))
      return "the saved file's annotation had no room for the line end points";
    std::string repl = p.extra + std::string(static_cast<size_t>(room) - p.extra.size(), ' ');
    // Edit the later position first so the earlier one's index stays valid.
    if (st < padAt) {
      obj.replace(padAt, padLen, repl);
      obj.replace(st, oldType.size(), newType);
    } else {
      obj.replace(st, oldType.size(), newType);
      obj.replace(padAt, padLen, repl);
    }
    if (obj.size() != objEnd - objStart)
      return "internal error: the annotation edit changed the file length";
    bytes.replace(objStart, obj.size(), obj);
  }
  return {};
}

} // namespace

std::string SaveAnnotated(const std::filesystem::path& source, const std::vector<Annot>& items,
                          const std::filesystem::path& dest, const std::map<int, PageScale>& scales,
                          const std::map<int, PageScale>& pageScales) {
  std::error_code ec;
  for (const Annot& a : items) // a length or area with no scale would be a guess: refuse before anything is written
    if (a.IsDimension() && a.kind != Annot::Kind::Angle && pageScales.count(a.page) == 0)
      return "page " + std::to_string(a.page + 1) + " has a dimension but no scale; set the page's scale first";
  if (source.lexically_normal() == dest.lexically_normal() ||
      (std::filesystem::exists(dest, ec) && std::filesystem::equivalent(source, dest, ec)))
    return "Save As must use a new file name; the original is never overwritten";

  std::string bytes;
  {
    std::ifstream in(source, std::ios::binary);
    if (!in)
      return "cannot read the original file";
    bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  }
  if (bytes.empty())
    return "the original file is empty";

  std::string error;
  MemWriter w;
  {
    std::lock_guard<std::recursive_mutex> lock(PdfiumMutex());
    FPDF_InitLibrary();
    FPDF_DOCUMENT doc = FPDF_LoadMemDocument(bytes.data(), static_cast<int>(bytes.size()), nullptr);
    if (doc == nullptr)
      return "the original file could not be read as a PDF";
    const int pageCount = FPDF_GetPageCount(doc);
    std::map<int, std::vector<const Annot*>> byPage;
    for (const Annot& a : items) {
      if (a.page < 0 || a.page >= pageCount) {
        FPDF_CloseDocument(doc);
        return "an annotation is on page " + std::to_string(a.page + 1) + ", which is not in the file";
      }
      byPage[a.page].push_back(&a);
    }
    std::vector<Patch> patches;
    int serial = 0;
    for (const auto& [pageIdx, list] : byPage) {
      FPDF_PAGE page = FPDF_LoadPage(doc, pageIdx);
      if (page == nullptr) {
        error = "page " + std::to_string(pageIdx + 1) + " could not be loaded";
        break;
      }
      // The viewer measures from the page as displayed; the file wants page user space. They differ on a rotated page
      // or one whose page box does not start at zero, so the marks are carried over before they are written.
      const ViewerToUser vu = MakeViewerToUser(page);
      for (const Annot* orig : list) {
        Annot mapped = *orig;
        if (!vu.identity)
          vu.Apply(mapped);
        const Annot* a = &mapped;
        bool ok = false;
        switch (a->kind) {
        case Annot::Kind::Rect:
        case Annot::Kind::Ellipse:
          ok = AddRect(page, *a);
          break;
        case Annot::Kind::Line:
          ok = AddLine(page, *a, ++serial, patches);
          break;
        case Annot::Kind::Text:
          ok = AddText(doc, page, *a, ++serial, patches, error);
          break;
        case Annot::Kind::RevCloud:
          ok = AddRevCloud(page, *a);
          break;
        case Annot::Kind::Leader:
          ok = AddLeader(doc, page, *a, ++serial, patches, error);
          break;
        case Annot::Kind::Length:
        case Annot::Kind::PolyLength:
        case Annot::Kind::Area:
        case Annot::Kind::Angle: {
          const auto sc = pageScales.find(a->page);
          ok = AddDimension(doc, page, *a, sc != pageScales.end() ? sc->second : PageScale{}, ++serial, patches, error);
          break;
        }
        }
        if (!ok) {
          if (error.empty())
            error = "PDFium could not create an annotation on page " + std::to_string(pageIdx + 1);
          break;
        }
      }
      FPDF_ClosePage(page);
      if (!error.empty())
        break;
    }
    if (error.empty()) {
      w.version = 1;
      w.WriteBlock = &WriteMem;
      if (FPDF_SaveAsCopy(doc, &w, 0) == 0)
        error = "PDFium could not write the new PDF";
      else
        error = ApplyPatches(w.bytes, patches);
      if (error.empty() && !scales.empty()) { // REQ-390: each changed page's /VP, on the bytes PDFium just wrote
        std::vector<PageSize> sizes(static_cast<size_t>(pageCount));
        for (int i = 0; i < pageCount; ++i) {
          FS_SIZEF sz{};
          if (FPDF_GetPageSizeByIndexF(doc, i, &sz))
            sizes[static_cast<size_t>(i)] = {sz.width, sz.height};
        }
        error = ApplyPageScales(w.bytes, scales, sizes);
      }
    }
    FPDF_CloseDocument(doc);
  }
  if (!error.empty())
    return error;

  const std::filesystem::path tmp = dest.parent_path() / (dest.filename().string() + ".gsannot.tmp");
  {
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    out.write(w.bytes.data(), static_cast<std::streamsize>(w.bytes.size()));
    out.close();
    if (!out) {
      std::filesystem::remove(tmp, ec);
      return "writing the new PDF failed (disk full or no permission?)";
    }
  }
  std::filesystem::rename(tmp, dest, ec);
  if (ec) {
    std::error_code ec2;
    std::filesystem::remove(tmp, ec2);
    return "could not put the new file in place: " + ec.message();
  }
  return {};
}

// ---------------------------------------------------------------------------------------------------
// Reading back
// ---------------------------------------------------------------------------------------------------

namespace {

// Pulls "<size> Tf" and "<r> <g> <b> rg" out of a /DA string.
void ParseDa(const std::string& da, float& size, unsigned& color) {
  std::istringstream in(da);
  std::vector<std::string> tok;
  std::string t;
  while (in >> t)
    tok.push_back(t);
  for (size_t i = 0; i < tok.size(); ++i) {
    if (tok[i] == "Tf" && i >= 1)
      size = static_cast<float>(std::atof(tok[i - 1].c_str()));
    if (tok[i] == "rg" && i >= 3) {
      const auto to8 = [](const std::string& s) {
        return static_cast<unsigned>(std::lround(std::clamp(std::atof(s.c_str()), 0.0, 1.0) * 255.0));
      };
      color = (to8(tok[i - 3]) << 16) | (to8(tok[i - 2]) << 8) | to8(tok[i - 1]);
    }
  }
}

} // namespace

std::vector<Annot> ReadAnnotations(const std::filesystem::path& file) {
  std::vector<Annot> out;
  std::string bytes;
  {
    std::ifstream in(file, std::ios::binary);
    bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  }
  if (bytes.empty())
    return out;
  std::lock_guard<std::recursive_mutex> lock(PdfiumMutex());
  FPDF_InitLibrary();
  FPDF_DOCUMENT doc = FPDF_LoadMemDocument(bytes.data(), static_cast<int>(bytes.size()), nullptr);
  if (doc == nullptr)
    return out;
  const int pages = FPDF_GetPageCount(doc);
  for (int pi = 0; pi < pages; ++pi) {
    FPDF_PAGE page = FPDF_LoadPage(doc, pi);
    if (page == nullptr)
      continue;
    const ViewerToUser viewerToUser = MakeViewerToUser(page);
    const int n = FPDFPage_GetAnnotCount(page);
    for (int i = 0; i < n; ++i) {
      FPDF_ANNOTATION an = FPDFPage_GetAnnot(page, i);
      if (an == nullptr)
        continue;
      const FPDF_ANNOTATION_SUBTYPE st = FPDFAnnot_GetSubtype(an);
      Annot a;
      a.page = pi;
      FS_RECTF rc{};
      FPDFAnnot_GetRect(an, &rc);
      float h = 0.f, v = 0.f, bw = 1.f;
      FPDFAnnot_GetBorder(an, &h, &v, &bw);
      // GetColor refuses an annotation that has an appearance stream; this document is a private in-memory
      // copy that is never saved, so the appearance is dropped to read the colour entries.
      FPDFAnnot_SetAP(an, FPDF_ANNOT_APPEARANCEMODE_NORMAL, nullptr);
      unsigned r = 0, g = 0, b = 0, alpha = 0;
      const bool hasColor = FPDFAnnot_GetColor(an, FPDFANNOT_COLORTYPE_Color, &r, &g, &b, &alpha) != 0;
      a.color = (r << 16) | (g << 8) | b;
      a.thickness = bw;
      bool known = true;
      if (st == FPDF_ANNOT_LINE) {
        a.kind = FPDFAnnot_HasKey(an, "Measure") ? Annot::Kind::Length : Annot::Kind::Line;
        FS_POINTF s{}, e{};
        FPDFAnnot_GetLine(an, &s, &e);
        a.x0 = s.x;
        a.y0 = s.y;
        a.x1 = e.x;
        a.y1 = e.y;
        if (a.kind == Annot::Kind::Length) {
          // /L is the dimension line and /LL the leader length back to the measured points (to the left when
          // positive), so the measured points are the line's ends moved by LL along its left normal.
          float ll = 0.f;
          FPDFAnnot_GetNumberValue(an, "LL", &ll);
          const float dx = e.x - s.x, dy = e.y - s.y, len = std::max(1e-6f, std::hypot(dx, dy));
          const float nx = -dy / len, ny = dx / len;
          a.pts = {{s.x + nx * ll, s.y + ny * ll}, {e.x + nx * ll, e.y + ny * ll}};
          a.offset = -ll;
          a.text = GetString(an, "Contents");
        }
      } else if (st == FPDF_ANNOT_POLYLINE || st == FPDF_ANNOT_POLYGON) {
        a.kind = st == FPDF_ANNOT_POLYGON ? Annot::Kind::Area
                 : FPDFAnnot_HasKey(an, "GSKind") ? Annot::Kind::Angle
                                                  : Annot::Kind::PolyLength;
        const unsigned long count = FPDFAnnot_GetVertices(an, nullptr, 0);
        std::vector<FS_POINTF> v2(count);
        if (count > 0)
          FPDFAnnot_GetVertices(an, v2.data(), count);
        for (const FS_POINTF& p : v2)
          a.pts.push_back({p.x, p.y});
        a.text = GetString(an, "Contents");
      } else if (st == FPDF_ANNOT_SQUARE && FPDFAnnot_HasKey(an, "GSRevCloud")) {
        std::istringstream in(GetString(an, "GSRevCloud"));
        float x = 0.f, y = 0.f;
        in >> a.thickness;
        while (in >> x >> y)
          a.pts.push_back({x, y});
        a.kind = Annot::Kind::RevCloud;
        SetBoundsFromPoints(a); // bounding box for callers that read x0..y1
      } else if (st == FPDF_ANNOT_SQUARE || st == FPDF_ANNOT_CIRCLE) {
        a.kind = st == FPDF_ANNOT_SQUARE ? Annot::Kind::Rect : Annot::Kind::Ellipse;
        a.x0 = rc.left + bw / 2;
        a.x1 = rc.right - bw / 2;
        a.y0 = rc.bottom + bw / 2;
        a.y1 = rc.top - bw / 2;
        a.fill = FPDFAnnot_HasKey(an, "IC") != 0;
        a.text = GetString(an, "Contents");
      } else if (st == FPDF_ANNOT_FREETEXT) {
        a.kind = Annot::Kind::Text;
        a.x0 = rc.left;
        a.x1 = rc.right;
        a.y0 = rc.bottom;
        a.y1 = rc.top;
        float lead[7] = {};
        if (std::sscanf(GetString(an, "GSLeader").c_str(), "%f %f %f %f %f %f %f", &lead[0], &lead[1], &lead[2], &lead[3],
                        &lead[4], &lead[5], &lead[6]) == 7) { // a Leader: its tip and box are kept beside the rect
          a.kind = Annot::Kind::Leader;
          a.pts = {{lead[0], lead[1]}};
          a.x0 = lead[2];
          a.y0 = lead[3];
          a.x1 = lead[4];
          a.y1 = lead[5];
        }
        a.text = GetString(an, "Contents");
        float size = 12.f;
        unsigned col = 0;
        ParseDa(GetString(an, "DA"), size, col);
        a.fontSize = size;
        a.color = col;
        a.thickness = a.kind == Annot::Kind::Leader ? lead[6] : 1.f;
        const std::string f = GetString(an, "GSFont"); // family|b|i
        const size_t p1 = f.find('|');
        if (p1 != std::string::npos && f.size() >= p1 + 4) {
          a.font = f.substr(0, p1);
          a.bold = f[p1 + 1] == 'b';
          a.italic = f[p1 + 3] == 'i';
        }
      } else {
        known = false;
      }
      (void)hasColor;
      FPDFPage_CloseAnnot(an);
      if (known) {
        if (!viewerToUser.identity) viewerToUser.Unapply(a);
        out.push_back(a);
      }
    }
    FPDF_ClosePage(page);
  }
  FPDF_CloseDocument(doc);
  return out;
}

} // namespace pdfview

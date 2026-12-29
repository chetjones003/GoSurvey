#pragma once

// One polyline, model or paper, seen as straight and arc segments. Editing commands read corners as \ref PolyVert and
// write them back through ReplacePolylineVerts, so each corner's arc size and arc plane always travel with it.

#include "CadCommands.hpp"

#include <GoSurvey/Geometry/curveintersect.hpp>
#include <GoSurvey/Geometry/geom2d.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

/// A polyline corner and the segment that leaves it: the segment's bulge (0 = straight) and the plane it curves in.
struct PolyVert {
  double x = 0.0, y = 0.0, z = 0.0;
  double bulge = 0.0;
  double nx = 0.0, ny = 0.0, nz = 1.0;

  [[nodiscard]] bool TiltedArc() const { return bulge != 0.0 && !IsFlatNormal(nx, ny, nz); }
};

using PolyVerts = std::vector<PolyVert>;

inline PolyVerts ReadPolyVerts(const std::vector<double>& verts, const std::vector<double>& bulge,
                               const std::vector<double>& normal, int v0, int v1) {
  PolyVerts out;
  for (size_t i = static_cast<size_t>(v0); i < static_cast<size_t>(v1) && i * 3 + 2 < verts.size(); ++i) {
    PolyVert v{verts[i * 3], verts[i * 3 + 1], verts[i * 3 + 2]};
    if (i < bulge.size())
      v.bulge = bulge[i];
    if (i * 3 + 2 < normal.size())
      v.nx = normal[i * 3], v.ny = normal[i * 3 + 1], v.nz = normal[i * 3 + 2];
    out.push_back(v);
  }
  return out;
}

inline PolyVerts PolylineVertsOf(const AppCommandState& st, int pi) {
  const CadDrawingEntityStore& d = st.drawing;
  return ReadPolyVerts(d.userPolylineVerts, d.userPolylineVertsBulge, d.userPolylineVertsNormal,
                       d.userPolylineOffsets[static_cast<size_t>(pi)], d.userPolylineOffsets[static_cast<size_t>(pi) + 1]);
}

inline PolyVerts PaperPolylineVertsOf(const PaperLayout& L, int pi) {
  return ReadPolyVerts(L.paperPolyVerts, L.paperPolyVertsBulge, {}, L.paperPolyOffsets[static_cast<size_t>(pi)],
                       L.paperPolyOffsets[static_cast<size_t>(pi) + 1]);
}

/// Replaces one polyline's corners. Later polylines keep their own arcs; their offsets shift.
/// \p normal is null for a store without arc planes (paper).
inline void WritePolyVerts(std::vector<double>* verts, std::vector<double>* bulge, std::vector<double>* normal,
                           std::vector<int>* offsets, int pi, const PolyVerts& corners) {
  const int v0 = (*offsets)[static_cast<size_t>(pi)], v1 = (*offsets)[static_cast<size_t>(pi) + 1];
  std::vector<double> xyz, sizes, planes;
  for (const PolyVert& c : corners) {
    xyz.insert(xyz.end(), {c.x, c.y, c.z});
    sizes.push_back(c.bulge);
    planes.insert(planes.end(), {c.nx, c.ny, c.nz});
  }
  const auto splice = [v0, v1](std::vector<double>* to, const std::vector<double>& from, int stride) {
    const auto first = to->erase(to->begin() + static_cast<std::ptrdiff_t>(v0) * stride,
                                 to->begin() + static_cast<std::ptrdiff_t>(v1) * stride);
    to->insert(first, from.begin(), from.end());
  };
  SyncPolylineBulge(*bulge, verts->size());
  splice(bulge, sizes, 1);
  if (normal) {
    SyncPolylineNormal(*normal, verts->size());
    splice(normal, planes, 3);
  }
  splice(verts, xyz, 3);
  for (size_t i = static_cast<size_t>(pi) + 1; i < offsets->size(); ++i)
    (*offsets)[i] += static_cast<int>(corners.size()) - (v1 - v0);
}

inline void ReplacePolylineVerts(AppCommandState& st, int pi, const PolyVerts& corners) {
  CadDrawingEntityStore& d = st.drawing;
  WritePolyVerts(&d.userPolylineVerts, &d.userPolylineVertsBulge, &d.userPolylineVertsNormal, &d.userPolylineOffsets, pi,
                 corners);
}

inline void ReplacePaperPolylineVerts(PaperLayout* L, int pi, const PolyVerts& corners) {
  WritePolyVerts(&L->paperPolyVerts, &L->paperPolyVertsBulge, nullptr, &L->paperPolyOffsets, pi, corners);
}

[[nodiscard]] inline size_t PolySegmentCount(const PolyVerts& p, bool closed) {
  return p.size() < 2 ? 0 : closed ? p.size() : p.size() - 1;
}

[[nodiscard]] inline double PolySegmentLength(const PolyVerts& p, size_t i) {
  const PolyVert &a = p[i], &b = p[(i + 1) % p.size()];
  return BulgeSegmentLength(a.x, a.y, b.x, b.y, a.bulge);
}

[[nodiscard]] inline double PolyPlanLength(const PolyVerts& p, bool closed) {
  double total = 0.0;
  for (size_t i = 0; i < PolySegmentCount(p, closed); ++i)
    total += PolySegmentLength(p, i);
  return total;
}

/// The point on the polyline nearest (px,py), on the arcs themselves rather than their chords.
inline bool NearestOnPolyline(const PolyVerts& p, bool closed, double px, double py, BreakPoint* out) {
  double best = -1.0, before = 0.0;
  for (size_t i = 0; i < PolySegmentCount(p, closed); ++i) {
    const PolyVert &a = p[i], &b = p[(i + 1) % p.size()];
    const BulgePoint q = ClosestPointOnBulgeSegment(a.x, a.y, b.x, b.y, a.bulge, px, py);
    const double d2 = (q.x - px) * (q.x - px) + (q.y - py) * (q.y - py), length = PolySegmentLength(p, i);
    if (best < 0.0 || d2 < best) {
      best = d2;
      out->x = q.x;
      out->y = q.y;
      out->z = a.z + (b.z - a.z) * q.fraction;
      out->param = before + length * q.fraction;
      out->fraction = q.fraction;
      out->segIndex = static_cast<int>(i);
    }
    before += length;
  }
  return best >= 0.0;
}

/// The part of the polyline from \p from forward to \p to, as an open polyline; an arc cut part way keeps its radius.
/// On a closed polyline the walk wraps, and \p from == \p to goes all the way round.
inline PolyVerts PolylineBetween(const PolyVerts& p, bool closed, const BreakPoint& from, const BreakPoint& to) {
  PolyVerts out;
  const size_t count = PolySegmentCount(p, closed), last = static_cast<size_t>(to.segIndex);
  PolyVert at = p[static_cast<size_t>(from.segIndex)];
  at.x = from.x, at.y = from.y, at.z = from.z;
  double start = from.fraction;
  size_t seg = static_cast<size_t>(from.segIndex);
  bool wrap = closed && seg == last && to.fraction <= start;
  for (size_t step = 0; step <= count; ++step) {
    const bool final = seg == last && !wrap;
    const double part = (final ? to.fraction : 1.0) - start;
    if (part * PolySegmentLength(p, seg) > 1e-6) {
      PolyVert v = at;
      v.bulge = BulgePart(p[seg].bulge, part);
      out.push_back(v);
    }
    if (final)
      break;
    wrap = false;
    seg = (seg + 1) % p.size();
    at = p[seg];
    start = 0.0;
    if (seg >= count)
      break;
  }
  out.push_back({to.x, to.y, to.z});
  return out;
}

inline BreakPoint PolylineStart(const PolyVerts& p) {
  BreakPoint at;
  at.x = p.front().x, at.y = p.front().y, at.z = p.front().z;
  at.segIndex = 0;
  return at;
}

inline BreakPoint PolylineEnd(const PolyVerts& p) {
  BreakPoint at;
  at.x = p.back().x, at.y = p.back().y, at.z = p.back().z;
  at.fraction = 1.0;
  at.segIndex = static_cast<int>(p.size()) - 2;
  return at;
}

/// The same path walked the other way. Each arc now leaves the corner it used to arrive at, curving the other way.
inline PolyVerts ReversedPolyline(const PolyVerts& p, bool closed) {
  PolyVerts out(p.rbegin(), p.rend());
  for (size_t i = 0; i < out.size(); ++i) {
    const bool leaves = i + 1 < p.size() || closed;
    const PolyVert& from = p[i + 1 < p.size() ? p.size() - 2 - i : p.size() - 1];
    out[i].bulge = leaves ? -from.bulge : 0.0;
    out[i].nx = from.nx, out[i].ny = from.ny, out[i].nz = from.nz;
  }
  return out;
}

/// Makes an open polyline's end segment \p length long by moving its free end along the segment's own line or arc.
/// False when that would close an arc on itself.
inline bool SetEndSegmentLength(PolyVerts* p, bool first, double length) {
  PolyVert& a = (*p)[first ? 0 : p->size() - 2];
  PolyVert& b = (*p)[first ? 1 : p->size() - 1];
  const double part = length / BulgeSegmentLength(a.x, a.y, b.x, b.y, a.bulge);
  if (std::fabs(std::atan(a.bulge)) * part > 1.5707)  // a full circle is a quarter turn of atan(bulge)
    return false;
  const BulgePoint q = first ? PointOnBulgeSegment(b.x, b.y, a.x, a.y, -a.bulge, part)
                             : PointOnBulgeSegment(a.x, a.y, b.x, b.y, a.bulge, part);
  a.bulge = BulgePart(a.bulge, part);
  PolyVert &moving = first ? a : b, &fixed = first ? b : a;
  moving.x = q.x;
  moving.y = q.y;
  moving.z = fixed.z + (moving.z - fixed.z) * part;  // runs on at the segment's own grade
  return true;
}

/// Adds the polyline's segments to the edges EXTEND can reach.
inline void AppendPolylineShapes(const PolyVerts& p, bool closed, std::vector<curveisect::Seg>* segs,
                                 std::vector<curveisect::Conic>* conics) {
  for (size_t i = 0; i < PolySegmentCount(p, closed); ++i) {
    const PolyVert &a = p[i], &b = p[(i + 1) % p.size()];
    const BulgeArcSpan arc = BulgeArc(a.x, a.y, b.x, b.y, a.TiltedArc() ? 0.0 : a.bulge);
    if (arc.valid)
      conics->push_back(curveisect::MakeArc(arc.cx, arc.cy, arc.radius, arc.startAngle, arc.sweep));
    else
      segs->push_back({{a.x, a.y}, {b.x, b.y}});
  }
}

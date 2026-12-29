// Quick TRIM (issue #1624): the piece of an object under the cursor, between the nearest crossings on either
// side of it, is the piece to remove. Crossings are exact (curveintersect.hpp), so a trimmed arc or circle
// ends on the object that cut it, not on a chord. Crossings are taken in plan, as AutoCAD's PROJMODE does; objects
// that lie in one upright or tilted plane, where plan shows no crossing, are cut where they really meet.

#include "modify/CadQuickTrim.hpp"

#include "CadCommandsInternal.hpp"
#include <GoSurvey/Document/EntityKindEdit.hpp>
#include <GoSurvey/Document/EntityKindSnap.hpp>
#include <GoSurvey/Document/cadblockentities.hpp>
#include <GoSurvey/Geometry/curveintersect.hpp>
#include <GoSurvey/Geometry/geom2d.hpp>
#include <GoSurvey/Geometry/spline.hpp>
#include <GoSurvey/Math/ucs.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace {

namespace doc = GoSurvey::Document;

constexpr double kTwoPi = 6.283185307179586;
constexpr double kMeetTolerance = 0.001;  // objects this close in space meet

/// One edge of the object being trimmed. Its parameter runs 0..1 from its start to its end.
struct Piece {
  bool curve = false;
  curveisect::Seg seg{};
  curveisect::Conic conic{};
  double z0 = 0.0, z1 = 0.0;

  [[nodiscard]] ray3d::Vec3 at(double t) const {
    const double z = z0 + (z1 - z0) * t;
    if (!curve)
      return {seg.a.x + (seg.b.x - seg.a.x) * t, seg.a.y + (seg.b.y - seg.a.y) * t, z};
    const curveisect::Vec2 p = conic.point(conic.tStart + conic.tSweep * t);
    return {p.x, p.y, z};
  }
  /// The parameter of conic angle \p angle, in 0..1 around the sweep (a point just before the start reads ~0).
  [[nodiscard]] double ofAngle(double angle) const {
    const double sign = conic.tSweep < 0.0 ? -1.0 : 1.0;
    double d = std::fmod((angle - conic.tStart) * sign, kTwoPi);
    if (d < 0.0)
      d += kTwoPi;
    const double span = std::fabs(conic.tSweep);
    if (d > span && kTwoPi - d < 1e-7)
      d = 0.0;
    return span > 0.0 ? std::min(1.0, d / span) : 0.0;
  }
};

/// The object being trimmed as a chain of edges; a place on it is `edge index + parameter`.
struct Chain {
  std::vector<Piece> pieces;
  bool closed = false;

  [[nodiscard]] double end() const { return static_cast<double>(pieces.size()); }
  [[nodiscard]] ray3d::Vec3 at(double u) const {
    const double top = end();
    if (closed) {
      u = std::fmod(u, top);
      if (u < 0.0)
        u += top;
    }
    const std::size_t i = std::min(pieces.size() - 1, static_cast<std::size_t>(std::max(0.0, std::floor(u))));
    return pieces[i].at(std::clamp(u - static_cast<double>(i), 0.0, 1.0));
  }
};

Piece SegPiece(double x0, double y0, double z0, double x1, double y1, double z1) {
  Piece p;
  p.seg = {{x0, y0}, {x1, y1}};
  p.z0 = z0;
  p.z1 = z1;
  return p;
}

bool BuildChain(const AppCommandState& st, const SelectedEntity& e, Chain* out, std::string* why) {
  using T = SelectedEntity::Type;
  out->pieces.clear();
  out->closed = false;
  const std::size_t i = static_cast<std::size_t>(e.index);
  const auto conicPiece = [&](const curveisect::Conic& k, double z) {
    Piece p;
    p.curve = true;
    p.conic = k;
    p.z0 = p.z1 = z;
    out->pieces.push_back(p);
  };
  switch (e.type) {
  case T::LineSeg: {
    if (i >= st.drawing.lineCount())
      return false;
    const CadLineRecord ln = st.drawing.line(i);
    out->pieces.push_back(SegPiece(ln.x0, ln.y0, ln.z0, ln.x1, ln.y1, ln.z1));
    break;
  }
  case T::Polyline: {
    if (i + 1 >= st.drawing.userPolylineOffsets.size())
      return false;
    const int v0 = st.drawing.userPolylineOffsets[i], v1 = st.drawing.userPolylineOffsets[i + 1];
    out->closed = i < st.drawing.userPolylineClosed.size() && st.drawing.userPolylineClosed[i] != 0 && v1 - v0 >= 2;
    const int edges = out->closed ? v1 - v0 : v1 - v0 - 1;
    for (int k = 0; k < edges; ++k) {
      const std::size_t a = static_cast<std::size_t>(v0 + k);
      const std::size_t b = static_cast<std::size_t>(v0 + (k + 1) % (v1 - v0));
      const CadPolyVertex A = st.drawing.vertex(a), B = st.drawing.vertex(b);
      if (a * 3 + 2 < st.drawing.userPolylineVertsNormal.size() &&
          !IsFlatNormal(st.drawing.userPolylineVertsNormal[a * 3], st.drawing.userPolylineVertsNormal[a * 3 + 1],
                        st.drawing.userPolylineVertsNormal[a * 3 + 2])) {
        *why = "a polyline with tilted arcs cannot be trimmed";
        return false;
      }
      const double bulge = a < st.drawing.userPolylineVertsBulge.size() ? st.drawing.userPolylineVertsBulge[a] : 0.0;
      const BulgeArcSpan arc = bulge != 0.0 ? BulgeArc(A.x, A.y, B.x, B.y, bulge) : BulgeArcSpan{};
      if (arc.valid) {
        Piece p;
        p.curve = true;
        p.conic = curveisect::MakeArc(arc.cx, arc.cy, arc.radius, arc.startAngle, arc.sweep);
        p.z0 = A.z;
        p.z1 = B.z;
        out->pieces.push_back(p);
      } else {
        out->pieces.push_back(SegPiece(A.x, A.y, A.z, B.x, B.y, B.z));
      }
    }
    break;
  }
  case T::Circle: {
    if (i >= st.drawing.circleCount())
      return false;
    if (!CircleIsFlat(st.drawing.userCircleNormals, i)) {
      *why = "a circle that does not lie flat cannot be trimmed";
      return false;
    }
    const CadCircleRecord c = st.drawing.circle(i);
    conicPiece(curveisect::MakeCircle(c.cx, c.cy, c.r), c.cz);
    out->closed = true;
    break;
  }
  case T::Arc: {
    if (i >= st.drawing.userArcs.size())
      return false;
    const CadArc& a = st.drawing.userArcs[i];
    if (!IsFlatNormal(a.nx, a.ny, a.nz)) {
      *why = "an arc that does not lie flat cannot be trimmed";
      return false;
    }
    conicPiece(curveisect::MakeArc(a.cx, a.cy, a.r, a.startRad, a.sweepRad), a.z);
    out->closed = std::fabs(std::fabs(static_cast<double>(a.sweepRad)) - kTwoPi) < 1e-6;
    break;
  }
  case T::Ellipse: {
    if (i >= st.drawing.userEllipses.size())
      return false;
    const CadEllipse& el = st.drawing.userEllipses[i];
    if (!EllipseIsFlat(el)) {
      *why = "an ellipse that does not lie flat cannot be trimmed";
      return false;
    }
    curveisect::Conic k = curveisect::MakeEllipse(el.cx, el.cy, el.majVx, el.majVy, el.ratio);
    k.tStart = static_cast<double>(el.startRad);
    k.tSweep = static_cast<double>(el.sweepRad);
    conicPiece(k, el.z);
    out->closed = EllipseIsFullTurn(el);
    break;
  }
  case T::Spline: *why = "splines cannot be trimmed"; return false;
  case T::FeatureLine: *why = "1 feature line ignored: trimming one has no defined elevation for the new end"; return false;
  default: *why = "only lines, polylines, circles, arcs and ellipses can be trimmed"; return false;
  }
  return !out->pieces.empty();
}

/// A straight cutting edge, or one chord of a spline (the crossing is then moved on to the spline itself).
struct CutSeg {
  ray3d::Vec3 a, b;
  const spline::Spline* curve = nullptr;
};
/// A curve that does not lie flat, in its own plane.
struct TiltedCutter {
  ucs::Ucs plane;
  curveisect::Conic conic;
};
/// The linework that can cut, off and frozen layers and isolated-out objects excluded.
struct Cutters {
  std::vector<CutSeg> segs;
  std::vector<curveisect::Conic> conics;
  std::vector<TiltedCutter> tilted;
};

void CollectTilted(const CadDrawingEntityStore& d, EntityKind kind, std::size_t i, Cutters* out) {
  if (kind == EntityKind::Circle && !CircleIsFlat(d.userCircleNormals, i)) {
    const CadCircleRecord c = d.circle(i);
    double nx = 0.0, ny = 0.0, nz = 1.0;
    CircleNormalAt(d.userCircleNormals, i, &nx, &ny, &nz);
    out->tilted.push_back({CurvePlane(c.cx, c.cy, c.cz, nx, ny, nz), curveisect::MakeCircle(0.0, 0.0, c.r)});
  } else if (kind == EntityKind::Arc) {
    const CadArc& a = d.userArcs[i];
    if (!IsFlatNormal(a.nx, a.ny, a.nz))
      out->tilted.push_back({CurvePlane(a), curveisect::MakeArc(0.0, 0.0, a.r, a.startRad, a.sweepRad)});
  }
}

void CollectCutters(const AppCommandState& st, const SelectedEntity& target, const std::vector<SelectedEntity>* only,
                    Cutters* out) {
  std::vector<doc::EntitySnapChord> chords;
  std::vector<doc::EntityIntersectionCurve> curves;
  std::vector<ray3d::Vec3> pts;
  doc::ForEachDocumentKind([&](EntityKind kind) {
    if (kind != EntityKind::Line && kind != EntityKind::Polyline && kind != EntityKind::Circle &&
        kind != EntityKind::Arc && kind != EntityKind::Ellipse && kind != EntityKind::Spline &&
        kind != EntityKind::BlockRef)
      return;
    const std::vector<EntityAttributes>* attrs = doc::EntityAttrsForKind(st.drawing, kind);
    const std::size_t n = doc::EntityCountForKind(st.drawing, kind);
    for (std::size_t i = 0; i < n; ++i) {
      SelectedEntity e{};
      e.type = SelectionTypeForEntityKind(kind);
      e.index = static_cast<int>(i);
      if (e.type == target.type && e.index == target.index)
        continue;
      if (only && std::none_of(only->begin(), only->end(), [&](const SelectedEntity& c) {
            return c.type == e.type && c.index == e.index;
          }))
        continue;
      if (attrs && i < attrs->size()) {
        if (CadEntityIdHidden(&st.hiddenEntityIds, (*attrs)[i].id))
          continue;
        const CadLayerRow* layer = FindDrawingLayerRowCi(st, (*attrs)[i].layer);
        if (layer && (!layer->on || layer->frozen))
          continue;
      }
      if (kind == EntityKind::BlockRef) {
        CadDrawingEntityStore inside;
        CadBlockCollectWorldEntities(st.drawing.blockDefs, st.drawing.cadBlockRefs[i],
                                     attrs && i < attrs->size() ? (*attrs)[i] : EntityAttributes{}, &inside);
        for (const EntityKind part : {EntityKind::Line, EntityKind::Polyline, EntityKind::Circle, EntityKind::Arc, EntityKind::Ellipse}) {
          const std::vector<EntityAttributes>& partAttrs = *doc::EntityAttrsForKind(inside, part);
          for (std::size_t k = 0; k < partAttrs.size(); ++k) {
            const CadLayerRow* layer = FindDrawingLayerRowCi(st, partAttrs[k].layer);
            if (layer && (!layer->on || layer->frozen))
              continue;
            chords.clear();
            curves.clear();
            doc::CollectEntityIntersectionShapes(inside, EntityRef{part, static_cast<int>(k)}, &chords, &curves);
            for (const doc::EntitySnapChord& c : chords)
              out->segs.push_back({c.a, c.b});
            for (const doc::EntityIntersectionCurve& c : curves)
              out->conics.push_back(c.k);
            CollectTilted(inside, part, k, out);
          }
        }
        continue;
      }
      if (kind == EntityKind::Spline) {
        pts.clear();
        spline::Tessellate(st.drawing.cadSplines[i], kSplineSampleTolerance, &pts);
        for (std::size_t k = 1; k < pts.size(); ++k)
          out->segs.push_back({pts[k - 1], pts[k], &st.drawing.cadSplines[i]});
        continue;
      }
      chords.clear();
      curves.clear();
      doc::CollectEntityIntersectionShapes(st.drawing, EntityRef{kind, static_cast<int>(i)}, &chords, &curves);
      for (const doc::EntitySnapChord& c : chords)
        out->segs.push_back({c.a, c.b});
      for (const doc::EntityIntersectionCurve& k : curves)
        out->conics.push_back(k.k);
      CollectTilted(st.drawing, kind, i, out);
    }
  });
}

/// Where two straight edges that run together in plan meet in space, as a place on the first; false if they do not.
bool MeetInSpace(const ray3d::Vec3& a, const ray3d::Vec3& b, const CutSeg& s, double* t) {
  using namespace ray3d;
  const Vec3 d = Sub(b, a), e = Sub(s.b, s.a), w = Sub(a, s.a);
  const double dd = Dot(d, d), ee = Dot(e, e), de = Dot(d, e), denom = dd * ee - de * de;
  if (denom <= 1e-14 * dd * ee)
    return false;
  const double u = (de * Dot(e, w) - ee * Dot(d, w)) / denom, v = (dd * Dot(e, w) - de * Dot(d, w)) / denom;
  if (u < -1e-9 || u > 1.0 + 1e-9 || v < -1e-9 || v > 1.0 + 1e-9 ||
      Length(Sub(Add(a, Scale(d, u)), Add(s.a, Scale(e, v)))) > kMeetTolerance)
    return false;
  *t = std::clamp(u, 0.0, 1.0);
  return true;
}

/// The place on \p p where \p curve really crosses it, from \p t, where one of the curve's chords did.
double OntoSpline(const Piece& p, const spline::Spline& curve, double t) {
  ray3d::Vec3 q;
  double s = 0.0, off = 0.0;
  // How far the curve is to one side of the edge, and how far along it.
  const auto side = [&](double at, double* along) {
    q = spline::Evaluate(curve, at);
    if (!p.curve) {
      const double dx = p.seg.b.x - p.seg.a.x, dy = p.seg.b.y - p.seg.a.y, len = std::hypot(dx, dy);
      const double wx = q.x - p.seg.a.x, wy = q.y - p.seg.a.y;
      *along = (wx * dx + wy * dy) / (len * len);
      return (dx * wy - dy * wx) / len;
    }
    const curveisect::Conic& k = p.conic;
    const double wx = q.x - k.c.x, wy = q.y - k.c.y, det = k.u.x * k.v.y - k.u.y * k.v.x;
    const double c = (wx * k.v.y - wy * k.v.x) / det, sn = (k.u.x * wy - k.u.y * wx) / det;
    *along = p.ofAngle(std::atan2(sn, c));
    return (std::hypot(c, sn) - 1.0) * std::hypot(k.u.x, k.u.y);
  };
  const ray3d::Vec3 from = p.at(t);
  spline::ClosestPoint(curve, {from.x, from.y, spline::Evaluate(curve, spline::DomainMin(curve)).z}, &s, &q, &off);
  const double lo = spline::DomainMin(curve), hi = spline::DomainMax(curve);
  double s0 = s, along = t, g0 = side(s0, &along);
  double s1 = s0 + (s0 + (hi - lo) * 1e-6 <= hi ? 1.0 : -1.0) * (hi - lo) * 1e-6;
  for (int i = 0; i < 30; ++i) {
    const double g1 = side(s1, &along);
    if (std::fabs(g1) < 1e-10)
      break;
    if (g1 == g0)
      return t;
    const double next = std::clamp(s1 - g1 * (s1 - s0) / (g1 - g0), lo, hi);
    s0 = s1;
    g0 = g1;
    s1 = next;
  }
  const ray3d::Vec3 to = p.at(std::clamp(along, 0.0, 1.0));
  const bool near = std::hypot(to.x - from.x, to.y - from.y) < 100.0 * kSplineSampleTolerance;
  return near && std::fabs(side(s1, &along)) < 1e-8 ? std::clamp(along, 0.0, 1.0) : t;
}

/// Where the chain is crossed, as places on it, sorted and each once.
std::vector<double> Crossings(const Chain& chain, const Cutters& cutters, bool cutsItself) {
  std::vector<double> u;
  std::vector<curveisect::Hit2> hits;
  const auto withSeg = [&](const Piece& p, const CutSeg& s, double base) {
    hits.clear();
    const curveisect::Seg flat{{s.a.x, s.a.y}, {s.b.x, s.b.y}};
    if (p.curve) {
      curveisect::IntersectSegConic(flat, p.conic, &hits);
      for (auto& h : hits) h.tA = p.ofAngle(h.tB);
    } else {
      const double dx = p.seg.b.x - p.seg.a.x, dy = p.seg.b.y - p.seg.a.y;
      const double ex = s.b.x - s.a.x, ey = s.b.y - s.a.y;
      if (std::fabs(dx * ey - dy * ex) <= 1e-7 * std::hypot(dx, dy) * std::hypot(ex, ey)) {
        double t = 0.0;
        if (MeetInSpace(p.at(0.0), p.at(1.0), s, &t)) u.push_back(base + t);
        return;
      }
      curveisect::IntersectSegSeg(p.seg, flat, &hits);
    }
    for (const auto& h : hits)
      u.push_back(base + (s.curve ? OntoSpline(p, *s.curve, h.tA) : h.tA));
  };
  const auto withConic = [&](const Piece& p, const curveisect::Conic& k, double base) {
    hits.clear();
    if (p.curve) {
      curveisect::IntersectConicConic(p.conic, k, &hits);
      for (const auto& h : hits) u.push_back(base + p.ofAngle(h.tA));
    } else {
      curveisect::IntersectSegConic(p.seg, k, &hits);
      for (const auto& h : hits) u.push_back(base + h.tA);
    }
  };
  const auto withTilted = [&](const Piece& p, const TiltedCutter& k, double base) {
    const ray3d::Vec3 a = p.at(0.0), b = p.at(1.0);
    if (p.curve || std::fabs(ucs::SignedDistanceToPlane(k.plane, a)) > kMeetTolerance ||
        std::fabs(ucs::SignedDistanceToPlane(k.plane, b)) > kMeetTolerance)
      return;
    const ucs::Point2D pa = ucs::WorldToPlane(k.plane, a), pb = ucs::WorldToPlane(k.plane, b);
    hits.clear();
    curveisect::IntersectSegConic({{pa.x, pa.y}, {pb.x, pb.y}}, k.conic, &hits);
    for (const auto& h : hits) u.push_back(base + h.tA);
  };
  const std::size_t n = chain.pieces.size();
  for (std::size_t i = 0; i < n; ++i) {
    const Piece& p = chain.pieces[i];
    const double base = static_cast<double>(i);
    for (const auto& s : cutters.segs) withSeg(p, s, base);
    for (const auto& k : cutters.conics) withConic(p, k, base);
    for (const auto& k : cutters.tilted) withTilted(p, k, base);
    // The object's own crossings cut it too, but not the corners where its edges meet.
    for (std::size_t j = 0; cutsItself && j < n; ++j) {
      const std::size_t gap = i > j ? i - j : j - i;
      if (gap <= 1 || (chain.closed && gap == n - 1))
        continue;
      if (chain.pieces[j].curve) withConic(p, chain.pieces[j].conic, base);
      else withSeg(p, {chain.pieces[j].at(0.0), chain.pieces[j].at(1.0)}, base);
    }
  }
  const double top = chain.end();
  if (chain.closed)
    for (double& v : u)
      if (v >= top - 1e-9) v -= top;
  std::sort(u.begin(), u.end());
  // Two crossings at one place (a corner touched by both of its edges) are one cut.
  std::vector<double> once;
  for (double v : u) {
    if (!once.empty()) {
      const ray3d::Vec3 a = chain.at(once.back()), b = chain.at(v);
      if (v - once.back() < 0.5 && ray3d::Length(ray3d::Sub(a, b)) < 1e-6)
        continue;
    }
    once.push_back(v);
  }
  if (chain.closed && once.size() > 1) {
    const ray3d::Vec3 a = chain.at(once.back()), b = chain.at(once.front());
    if (top - once.back() + once.front() < 0.5 && ray3d::Length(ray3d::Sub(a, b)) < 1e-6)
      once.pop_back();
  } else if (!chain.closed) {  // a cut at the very end removes nothing
    const ray3d::Vec3 start = chain.at(0.0), end = chain.at(top);
    once.erase(std::remove_if(once.begin(), once.end(), [&](double v) {
                 const ray3d::Vec3 p = chain.at(v);
                 return (v < 0.5 && ray3d::Length(ray3d::Sub(p, start)) < 1e-6) ||
                        (v > top - 0.5 && ray3d::Length(ray3d::Sub(p, end)) < 1e-6);
               }), once.end());
  }
  return once;
}

/// The place on the chain where \p distanceTo(point) is least, and that distance.
template <typename DistanceTo>
double NearestPlace(const Chain& chain, const DistanceTo& distanceTo, double* least = nullptr) {
  const auto distance = [&](double u) { return distanceTo(chain.at(u)); };
  double best = 0.0, bestD = std::numeric_limits<double>::max();
  for (std::size_t i = 0; i < chain.pieces.size(); ++i) {
    const int samples = chain.pieces[i].curve ? 64 : 1;
    for (int k = 0; k < samples; ++k) {
      // Narrow each span by golden section: distance to one short span has a single minimum.
      double lo = static_cast<double>(i) + static_cast<double>(k) / samples;
      double hi = static_cast<double>(i) + static_cast<double>(k + 1) / samples;
      hi = std::min(hi, chain.end() - (chain.closed ? 1e-12 : 0.0));
      for (int it = 0; it < 40; ++it) {
        const double a = hi - 0.6180339887498949 * (hi - lo), b = lo + 0.6180339887498949 * (hi - lo);
        if (distance(a) < distance(b)) hi = b; else lo = a;
      }
      const double u = 0.5 * (lo + hi), d = distance(u);
      if (d < bestD) {
        bestD = d;
        best = u;
      }
    }
  }
  if (least)
    *least = bestD;
  return best;
}

/// The polyline vertices of the chain from \p a to \p b (b may run past the end of a closed chain).
struct OutVertex {
  ray3d::Vec3 p;
  double bulge = 0.0;
};
std::vector<OutVertex> SubPolyline(const Chain& chain, double a, double b) {
  std::vector<OutVertex> out;
  const std::size_t n = chain.pieces.size();
  double u = a;
  while (u < b - 1e-12) {
    const double edge = std::floor(u + 1e-12);
    const double next = std::min(b, edge + 1.0);
    const Piece& p = chain.pieces[static_cast<std::size_t>(edge) % n];
    const double t0 = std::max(0.0, u - edge), t1 = next - edge;
    const ray3d::Vec3 from = p.at(t0), to = p.at(t1);
    if (std::hypot(to.x - from.x, to.y - from.y) > 1e-9 || p.curve)
      out.push_back({from, p.curve ? std::tan(p.conic.tSweep * (t1 - t0) * 0.25) : 0.0});
    u = next;
  }
  const double last = std::floor(b - 1e-12);
  out.push_back({chain.pieces[static_cast<std::size_t>(last) % n].at(b - last), 0.0});
  return out;
}

void AppendPolyline(AppCommandState& st, const std::vector<OutVertex>& verts, const EntityAttributes& attrs) {
  if (verts.size() < 2)
    return;
  if (st.drawing.userPolylineOffsets.empty())
    st.drawing.userPolylineOffsets.push_back(0);
  SyncPolylineBulge(st.drawing.userPolylineVertsBulge, st.drawing.userPolylineVerts.size());
  for (const OutVertex& v : verts) {
    st.drawing.pushVertex(CadPolyVertex{v.p.x, v.p.y, v.p.z});
    st.drawing.userPolylineVertsBulge.push_back(v.bulge);
  }
  st.drawing.userPolylineOffsets.push_back(st.drawing.userPolylineOffsets.back() + static_cast<int>(verts.size()));
  SyncPolylineBulge(st.drawing.userPolylineVertsBulge, st.drawing.userPolylineVerts.size());
  SyncPolylineNormal(st.drawing.userPolylineVertsNormal, st.drawing.userPolylineVerts.size());
  st.drawing.userPolylineClosed.push_back(0u);
  st.drawing.userPolylineAttrs.push_back(attrs);
}

EntityAttributes AttrsOf(const AppCommandState& st, const SelectedEntity& e) {
  const std::optional<EntityKind> kind = EntityKindForSelection(e.type);
  const std::vector<EntityAttributes>* all = kind ? doc::EntityAttrsForKind(st.drawing, *kind) : nullptr;
  return all && static_cast<std::size_t>(e.index) < all->size() ? (*all)[static_cast<std::size_t>(e.index)] : EntityAttributes{};
}

/// Every visible, unlocked object TRIM can cut, as its chain.
template <typename Visit>
void ForEachTrimmable(const AppCommandState& st, const Visit& visit) {
  std::string why;
  Chain chain;
  for (const EntityKind kind : {EntityKind::Line, EntityKind::Polyline, EntityKind::Circle, EntityKind::Arc, EntityKind::Ellipse}) {
    const std::size_t n = doc::EntityCountForKind(st.drawing, kind);
    const std::vector<EntityAttributes>* attrs = doc::EntityAttrsForKind(st.drawing, kind);
    for (std::size_t i = 0; i < n; ++i) {
      if (attrs && i < attrs->size()) {
        if (CadEntityIdHidden(&st.hiddenEntityIds, (*attrs)[i].id))
          continue;
        const CadLayerRow* layer = FindDrawingLayerRowCi(st, (*attrs)[i].layer);
        if (layer && (!layer->on || layer->frozen || layer->locked))
          continue;
      }
      SelectedEntity e{};
      e.type = SelectionTypeForEntityKind(kind);
      e.index = static_cast<int>(i);
      if (BuildChain(st, e, &chain, &why))
        visit(e, chain);
    }
  }
}

/// The piece of \p hit around \p at, between the nearest crossings on either side of it.
bool PlanAround(const AppCommandState& st, const SelectedEntity& hit, const Chain& chain, double at,
                const std::vector<SelectedEntity>* onlyCutters, bool mayErase, QuickTrimPlan* out, std::string* why) {
  Cutters cutters;
  CollectCutters(st, hit, onlyCutters, &cutters);
  const bool cutsItself = !onlyCutters || std::any_of(onlyCutters->begin(), onlyCutters->end(), [&](const SelectedEntity& c) {
    return c.type == hit.type && c.index == hit.index;
  });
  const std::vector<double> cuts = Crossings(chain, cutters, cutsItself);
  const double top = chain.end();
  out->target = hit;
  out->lo = 0.0;
  out->hi = top;
  if (chain.closed) {
    if (cuts.size() == 1) {
      *why = "it is crossed only once, so there is no piece to remove";
      return false;
    }
    if (cuts.size() >= 2) {
      const auto after = std::upper_bound(cuts.begin(), cuts.end(), at);
      out->hi = after != cuts.end() ? *after : cuts.front() + top;
      out->lo = after != cuts.begin() ? *(after - 1) : cuts.back() - top;
    }
    out->whole = cuts.empty();
  } else {
    const auto after = std::upper_bound(cuts.begin(), cuts.end(), at);
    if (after != cuts.end())
      out->hi = *after;
    if (after != cuts.begin())
      out->lo = *(after - 1);
    out->whole = cuts.empty();
  }
  if (out->whole && !mayErase) {
    *why = "segment does not cross a cutting edge";
    return false;
  }
  // What will go, for the preview.
  double u = out->lo;
  out->removed.push_back(chain.at(u));
  while (u < out->hi - 1e-12) {
    const double edge = std::floor(u + 1e-12), next = std::min(out->hi, edge + 1.0);
    const std::size_t n = chain.pieces.size();
    const long index = static_cast<long>(edge);
    const Piece& p = chain.pieces[static_cast<std::size_t>(((index % static_cast<long>(n)) + static_cast<long>(n)) % static_cast<long>(n))];
    const int steps = p.curve ? std::max(2, static_cast<int>(std::ceil(std::fabs(p.conic.tSweep) * (next - u) / 0.1))) : 1;
    for (int k = 1; k <= steps; ++k)
      out->removed.push_back(p.at(std::clamp(u - edge + (next - u) * k / steps, 0.0, 1.0)));
    u = next;
  }
  return true;
}

} // namespace

bool CadQuickTrimPlan(const AppCommandState& st, double wx, double wy, double tol, const ray3d::Ray* ray,
                      const std::vector<SelectedEntity>* onlyCutters, QuickTrimPlan* out, std::string* why) {
  *out = QuickTrimPlan{};
  why->clear();
  SelectedEntity hit{};
  if (!PickClosestCadEntity(st, wx, wy, tol, &hit, nullptr, ray))
    return false;
  const EntityAttributes hitAttrs = AttrsOf(st, hit);
  if (!hitAttrs.fieldToFinishKey.empty()) {
    *why = "that object is managed by Field-to-Finish (\"" + hitAttrs.fieldToFinishKey +
           "\"); edit the survey point codes or run F2FDETACH first";
    return false;
  }
  const CadLayerRow* layer = FindDrawingLayerRowCi(st, hitAttrs.layer);
  if (layer && layer->locked) {
    *why = "that object is on a locked layer";
    return false;
  }
  Chain chain;
  if (!BuildChain(st, hit, &chain, why))
    return false;
  const double at = NearestPlace(chain, [&](const ray3d::Vec3& p) {
    return ray ? ray3d::RayPointDistance(*ray, p) : std::hypot(p.x - wx, p.y - wy);
  });
  return PlanAround(st, hit, chain, at, onlyCutters, onlyCutters == nullptr, out, why);  // chosen edges never erase
}

bool CadDrawnTrimPlan(const AppCommandState& st, const ray3d::Vec3& from, const ray3d::Vec3& to, bool inPlan, double tol,
                      QuickTrimPlan* out, std::string* why) {
  using namespace ray3d;
  *out = QuickTrimPlan{};
  why->clear();
  const auto drop = [&](Vec3 p) {
    if (inPlan) p.z = 0.0;
    return p;
  };
  const Vec3 a = drop(from), d = Sub(drop(to), a), middle = Add(a, Scale(d, 0.5));
  const double len2 = Dot(d, d);
  const auto toStroke = [&](const Vec3& p) {
    const Vec3 w = Sub(drop(p), a);
    return Length(Sub(w, Scale(d, len2 > 0.0 ? std::clamp(Dot(w, d) / len2, 0.0, 1.0) : 0.0)));
  };
  const auto toMiddle = [&](const Vec3& p) { return Length(Sub(drop(p), middle)); };
  const double x0 = std::min(from.x, to.x) - tol, x1 = std::max(from.x, to.x) + tol;
  const double y0 = std::min(from.y, to.y) - tol, y1 = std::max(from.y, to.y) + tol;
  const auto nearby = [&](const Piece& p) {
    if (p.curve) {
      const curveisect::Conic& k = p.conic;
      const double rx = std::hypot(k.u.x, k.v.x), ry = std::hypot(k.u.y, k.v.y);
      return k.c.x + rx >= x0 && k.c.x - rx <= x1 && k.c.y + ry >= y0 && k.c.y - ry <= y1;
    }
    return std::max(p.seg.a.x, p.seg.b.x) >= x0 && std::min(p.seg.a.x, p.seg.b.x) <= x1 &&
           std::max(p.seg.a.y, p.seg.b.y) >= y0 && std::min(p.seg.a.y, p.seg.b.y) <= y1;
  };
  // Of the objects the drawn line touches, the one its middle is nearest.
  SelectedEntity target{};
  Chain chain;
  double best = std::numeric_limits<double>::max();
  ForEachTrimmable(st, [&](const SelectedEntity& e, const Chain& c) {
    if (std::none_of(c.pieces.begin(), c.pieces.end(), nearby))
      return;
    double touch = 0.0, off = 0.0;
    (void)NearestPlace(c, toStroke, &touch);
    if (touch > tol)
      return;
    (void)NearestPlace(c, toMiddle, &off);
    if (off >= best)
      return;
    best = off;
    target = e;
    chain = c;
  });
  if (chain.pieces.empty())
    return false;
  const double at = NearestPlace(chain, toMiddle);
  return PlanAround(st, target, chain, at, nullptr, false, out, why);
}

bool CadQuickTrimApply(AppCommandState& st, const QuickTrimPlan& plan) {
  using T = SelectedEntity::Type;
  Chain chain;
  std::string why;
  if (!BuildChain(st, plan.target, &chain, &why))
    return false;
  const std::size_t i = static_cast<std::size_t>(plan.target.index);
  const std::optional<EntityKind> kind = EntityKindForSelection(plan.target.type);
  const EntityAttributes attrs = AttrsOf(st, plan.target);
  ClearCadSelection(st);  // an erase renumbers the objects after it
  if (plan.whole)
    return kind && doc::EraseEntity(st.drawing, EntityRef{*kind, plan.target.index});
  const double top = chain.end();
  const bool keepStart = !chain.closed && plan.lo > 0.0, keepEnd = !chain.closed && plan.hi < top;
  switch (plan.target.type) {
  case T::LineSeg: {
    const CadLineRecord ln = st.drawing.line(i);
    const ray3d::Vec3 a = chain.at(plan.lo), b = chain.at(plan.hi);
    if (keepStart) {
      st.drawing.lineComponent(i, CadLineComponent::X1) = a.x;
      st.drawing.lineComponent(i, CadLineComponent::Y1) = a.y;
      st.drawing.lineComponent(i, CadLineComponent::Z1) = a.z;
      if (keepEnd) {
        st.drawing.pushLine(CadLineRecord{b.x, b.y, b.z, ln.x1, ln.y1, ln.z1});
        st.drawing.userLineAttrs.resize(std::max(st.drawing.userLineAttrs.size(), st.drawing.lineCount() - 1));
        st.drawing.userLineAttrs.push_back(DuplicatedEntityAttrs(attrs));
      }
    } else {
      st.drawing.lineComponent(i, CadLineComponent::X0) = b.x;
      st.drawing.lineComponent(i, CadLineComponent::Y0) = b.y;
      st.drawing.lineComponent(i, CadLineComponent::Z0) = b.z;
    }
    return true;
  }
  case T::Circle: {
    const CadCircleRecord c = st.drawing.circle(i);
    CadArc a{};
    a.cx = c.cx;
    a.cy = c.cy;
    a.z = c.cz;
    a.r = static_cast<decltype(a.r)>(c.r);
    a.startRad = std::fmod(plan.hi, 1.0) * kTwoPi;
    a.sweepRad = (1.0 - (plan.hi - plan.lo)) * kTwoPi;
    if (!doc::EraseEntity(st.drawing, EntityRef{EntityKind::Circle, plan.target.index}))
      return false;
    st.drawing.userArcs.push_back(a);
    st.drawing.userArcAttrs.resize(std::max(st.drawing.userArcAttrs.size(), st.drawing.userArcs.size() - 1));
    st.drawing.userArcAttrs.push_back(attrs);
    return true;
  }
  case T::Arc:
  case T::Ellipse: {
    const bool arc = plan.target.type == T::Arc;
    const double start = arc ? st.drawing.userArcs[i].startRad : st.drawing.userEllipses[i].startRad;
    const double sweep = arc ? st.drawing.userArcs[i].sweepRad : st.drawing.userEllipses[i].sweepRad;
    const auto set = [&](std::size_t index, double from, double to) {
      double& s = arc ? st.drawing.userArcs[index].startRad : st.drawing.userEllipses[index].startRad;
      double& w = arc ? st.drawing.userArcs[index].sweepRad : st.drawing.userEllipses[index].sweepRad;
      s = start + sweep * from;
      w = sweep * (to - from);
    };
    if (chain.closed) {
      set(i, plan.hi, plan.lo + 1.0);
    } else if (keepStart && keepEnd) {
      if (arc) {
        st.drawing.userArcs.push_back(CadArc(st.drawing.userArcs[i]));
        st.drawing.userArcAttrs.resize(std::max(st.drawing.userArcAttrs.size(), st.drawing.userArcs.size() - 1));
        st.drawing.userArcAttrs.push_back(DuplicatedEntityAttrs(attrs));
        set(st.drawing.userArcs.size() - 1, plan.hi, 1.0);
      } else {
        st.drawing.userEllipses.push_back(CadEllipse(st.drawing.userEllipses[i]));
        st.drawing.userEllAttrs.resize(std::max(st.drawing.userEllAttrs.size(), st.drawing.userEllipses.size() - 1));
        st.drawing.userEllAttrs.push_back(DuplicatedEntityAttrs(attrs));
        set(st.drawing.userEllipses.size() - 1, plan.hi, 1.0);
      }
      set(i, 0.0, plan.lo);
    } else if (keepStart) {
      set(i, 0.0, plan.lo);
    } else {
      set(i, plan.hi, 1.0);
    }
    return true;
  }
  case T::Polyline: {
    std::vector<std::vector<OutVertex>> kept;
    if (chain.closed) {
      double from = plan.hi, to = plan.lo + top;
      if (from >= top) {
        from -= top;
        to -= top;
      }
      kept.push_back(SubPolyline(chain, from, to));
    } else {
      if (keepStart) kept.push_back(SubPolyline(chain, 0.0, plan.lo));
      if (keepEnd) kept.push_back(SubPolyline(chain, plan.hi, top));
    }
    if (!doc::EraseEntity(st.drawing, EntityRef{EntityKind::Polyline, plan.target.index}))
      return false;
    for (std::size_t k = 0; k < kept.size(); ++k)
      AppendPolyline(st, kept[k], k == 0 ? attrs : DuplicatedEntityAttrs(attrs));
    return true;
  }
  default:
    return false;
  }
}

std::vector<ray3d::Vec3> CadQuickTrimFenceHits(const AppCommandState& st, double x0, double y0, double x1, double y1) {
  std::vector<ray3d::Vec3> out;
  const curveisect::Seg fence{{x0, y0}, {x1, y1}};
  std::vector<curveisect::Hit2> hits;
  ForEachTrimmable(st, [&](const SelectedEntity&, const Chain& chain) {
    for (const Piece& p : chain.pieces) {
      hits.clear();
      if (p.curve) curveisect::IntersectSegConic(fence, p.conic, &hits);
      else curveisect::IntersectSegSeg(fence, p.seg, &hits);
      for (const auto& h : hits)
        out.push_back({h.p.x, h.p.y, p.z0});
    }
  });
  return out;
}

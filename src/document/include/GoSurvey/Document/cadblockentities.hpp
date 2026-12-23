#pragma once

#include <GoSurvey/Document/cadblock.hpp>

/// A placed block as the objects it is made of (issue #1908): its circles are circles and its arcs arcs, where
/// \ref CadBlockCollectWorldLines gives the chords they are drawn with. EXPLODE leaves these, and TRIM and EXTEND
/// cut at them, so what a surveyor measures there is the curve and not a chord of it.

namespace cadblock_detail {

/// One frame's curves, carried into the drawing's store.
struct WorldEntityWriter {
  const CadBlockDefinition& def;
  const CadBlockRef& ref;
  const CadBlockWalkFrame& frame;
  CadEntityStore* out;

  /// \p p after the block's own dynamic actions, in the definition.
  [[nodiscard]] ray3d::Vec3 acted(ray3d::Vec3 p) const {
    CadBlockApplyActionsToPoint(def, ref, &p.x, &p.y, "geom", {});
    return p;
  }
  [[nodiscard]] ray3d::Vec3 world(const ray3d::Vec3& p) const {
    ray3d::Vec3 w;
    frame.point(p.x, p.y, p.z, &w.x, &w.y, &w.z);
    return w;
  }
  [[nodiscard]] ray3d::Vec3 direction(const ray3d::Vec3& d) const {
    ray3d::Vec3 w;
    frame.direction(d.x, d.y, d.z, &w.x, &w.y, &w.z);
    return w;
  }

  void line(const ray3d::Vec3& a, const ray3d::Vec3& b, const EntityAttributes& attr) const {
    out->pushLine(CadLineRecord{a.x, a.y, a.z, b.x, b.y, b.z});
    out->userLineAttrs.push_back(attr);
  }

  /// centre + \p u cos t + \p v sin t for t from \p start through \p sweep, in the definition.
  void curve(const ray3d::Vec3& centre, const ray3d::Vec3& u, const ray3d::Vec3& v, double start, double sweep,
             const EntityAttributes& attr) const {
    constexpr double kTurn = 6.28318530717958647692;
    const auto at = [&](double t) {
      return ray3d::Add(centre, ray3d::Add(ray3d::Scale(u, std::cos(t)), ray3d::Scale(v, std::sin(t))));
    };
    const ray3d::Vec3 moved = ray3d::Sub(acted(centre), centre);
    if (!def.actions.empty() && !def.dynamicAnonymous) {
      // A dynamic block's stretch can catch part of a curve, which is then no arc: its chords, as it is drawn.
      constexpr int kSteps = 48;
      bool whole = true;
      for (int k = 0; whole && k <= kSteps; ++k) {
        const ray3d::Vec3 p = at(start + sweep * k / kSteps);
        whole = ray3d::Length(ray3d::Sub(ray3d::Sub(acted(p), p), moved)) <= 1e-9 * (1.0 + ray3d::Length(p));
      }
      if (!whole) {
        for (int k = 0; k < kSteps; ++k)
          line(world(acted(at(start + sweep * k / kSteps))), world(acted(at(start + sweep * (k + 1) / kSteps))), attr);
        return;
      }
    }
    const ray3d::Vec3 c = world(ray3d::Add(centre, moved)), wu = direction(u), wv = direction(v);
    const double a = ray3d::Length(wu), b = ray3d::Length(wv);
    if (!(a > 0.0) || !(b > 0.0) || !std::isfinite(a) || !std::isfinite(b))
      return;
    const bool round = std::fabs(a - b) <= 1e-12 * a && std::fabs(ray3d::Dot(wu, wv)) <= 1e-12 * a * b;
    if (!round) {
      CadEllipse e;
      if (EllipseFromAxes(c, wu, wv, std::min(start, start + sweep), std::max(start, start + sweep), &e)) {
        out->userEllipses.push_back(e);
        out->userEllAttrs.push_back(attr);
      } else {  // squashed onto a line
        for (int k = 0; k < 48; ++k)
          line(world(at(start + sweep * k / 48)), world(at(start + sweep * (k + 1) / 48)), attr);
      }
      return;
    }
    ray3d::Vec3 n = ray3d::Normalize(ray3d::Cross(wu, wv));
    if (std::fabs(n.x) + std::fabs(n.y) < 1e-12) {
      if (n.z < 0.0)
        sweep = -sweep;  // seen from below it runs the other way
      n = {0.0, 0.0, 1.0};
    }
    if (std::fabs(sweep) >= kTurn * (1.0 - 1e-12)) {
      out->pushCircle(CadCircleRecord{c.x, c.y, c.z, a});
      out->userCircleAttrs.push_back(attr);
      EnsureCircleNormals(out->userCircleNormals, out->circleCount() - 1);
      PushCircleNormal(out->userCircleNormals, n.x, n.y, n.z);
      return;
    }
    CadArc arc;
    arc.cx = c.x;
    arc.cy = c.y;
    arc.z = c.z;
    arc.r = a;
    arc.nx = n.x;
    arc.ny = n.y;
    arc.nz = n.z;
    const ucs::Ucs plane = CurvePlane(arc);
    const ray3d::Vec3 from = ray3d::Add(ray3d::Scale(wu, std::cos(start)), ray3d::Scale(wv, std::sin(start)));
    arc.startRad = std::atan2(ray3d::Dot(from, plane.yAxis), ray3d::Dot(from, plane.xAxis));
    arc.sweepRad = sweep;
    out->userArcs.push_back(arc);
    out->userArcAttrs.push_back(attr);
  }

  /// A polyline stays one while its arcs stay arcs in plan; otherwise it comes apart into its lines and curves.
  void polyline(const std::vector<CadPolyVertex>& v, const std::vector<double>& bulge, bool closed, const EntityAttributes& attr) const {
    if (v.size() < 2)
      return;
    std::vector<ray3d::Vec3> at;
    for (const CadPolyVertex& p : v)
      at.push_back(acted({p.x, p.y, p.z}));
    std::vector<double> bent = bulge;
    const size_t edges = closed ? v.size() : v.size() - 1;
    bool curved = false;
    for (size_t i = 0; i < edges; ++i) {
      const size_t j = (i + 1) % v.size();
      const BulgeArcSpan arc = BulgeArc(v[i].x, v[i].y, v[j].x, v[j].y, bent[i]);
      if (!arc.valid) {
        bent[i] = 0.0;
        continue;
      }
      curved = true;
      if (def.actions.empty() || def.dynamicAnonymous)
        continue;
      // Through the moved ends and middle: the same arc, whatever the action turned, flipped or scaled it by.
      const double t = arc.startAngle + 0.5 * arc.sweep;
      const ray3d::Vec3 m = acted({arc.cx + arc.radius * std::cos(t), arc.cy + arc.radius * std::sin(t), v[i].z});
      const double dx = at[j].x - at[i].x, dy = at[j].y - at[i].y;
      const double len2 = dx * dx + dy * dy;
      if (len2 > 0.0)
        bent[i] = -2.0 * (dx * (m.y - at[i].y) - dy * (m.x - at[i].x)) / len2;
    }
    const ray3d::Vec3 x = direction({1.0, 0.0, 0.0}), y = direction({0.0, 1.0, 0.0}), z = direction({0.0, 0.0, 1.0});
    const double size = ray3d::Length(x);
    const double tiny = 1e-12 * size;
    const bool plan = std::fabs(x.z) <= tiny && std::fabs(y.z) <= tiny && std::fabs(z.x) + std::fabs(z.y) <= 1e-12 * ray3d::Length(z) &&
                      std::fabs(size - ray3d::Length(y)) <= tiny && std::fabs(ray3d::Dot(x, y)) <= tiny * size;
    if (!curved || plan) {
      const bool mirrored = x.x * y.y - x.y * y.x < 0.0;
      if (out->userPolylineOffsets.empty())
        out->userPolylineOffsets.push_back(static_cast<int>(out->vertexCount()));
      out->userPolylineVertsBulge.resize(out->vertexCount(), 0.0);
      for (size_t i = 0; i < at.size(); ++i) {
        const ray3d::Vec3 w = world(at[i]);
        out->pushVertex({w.x, w.y, w.z});
        out->userPolylineVertsBulge.push_back(mirrored ? -bent[i] : bent[i]);
      }
      out->userPolylineOffsets.push_back(static_cast<int>(out->vertexCount()));
      out->userPolylineClosed.push_back(closed ? 1 : 0);
      out->userPolylineAttrs.push_back(attr);
      return;
    }
    for (size_t i = 0; i < edges; ++i) {
      const size_t j = (i + 1) % v.size();
      const BulgeArcSpan arc = BulgeArc(at[i].x, at[i].y, at[j].x, at[j].y, bent[i]);
      if (!arc.valid || at[i].z != at[j].z) {  // an arc that climbs is drawn as its chord
        line(world(at[i]), world(at[j]), attr);
        continue;
      }
      const CadBlockDefinition still{};  // the actions have already moved it
      const WorldEntityWriter flat{still, ref, frame, out};
      flat.curve({arc.cx, arc.cy, at[i].z}, {arc.radius, 0.0, 0.0}, {0.0, arc.radius, 0.0}, arc.startAngle, arc.sweep, attr);
    }
  }
};

}  // namespace cadblock_detail

/// Appends the lines, circles, arcs, ellipses, polylines and meshes \p rootRef and the blocks inside it place, in the
/// drawing. An unevenly stretched circle is the ellipse it becomes. Text and solids have their own collectors.
inline void CadBlockCollectWorldEntities(const std::vector<CadBlockDefinition>& defs, const CadBlockRef& rootRef,
                                         const EntityAttributes& insertAttr, CadEntityStore* out) {
  assert(out != nullptr);
  const int root = CadBlockFindDef(defs, rootRef.defName);
  if (root < 0)
    return;
  std::vector<CadBlockWalkFrame> stack{CadBlockWalkFrame{root, rootRef.xf, rootRef.visState, &rootRef, false, {}}};
  for (int steps = 0; !stack.empty() && steps < kCadBlockMaxWalk; ++steps) {
    const CadBlockWalkFrame fr = stack.back();
    stack.pop_back();
    const CadBlockDefinition& def = defs[static_cast<size_t>(fr.defIndex)];
    const CadBlockRef own = fr.ref ? *fr.ref : CadBlockRef{};
    const CadBlockContent& c = def.content;
    const cadblock_detail::WorldEntityWriter to{def, own, fr, out};
    const auto attr = [&](const std::vector<EntityAttributes>& attrs, size_t i) {
      return CadBlockResolveAttr(i < attrs.size() ? attrs[i] : EntityAttributes{}, insertAttr);
    };
    constexpr double kTurn = 6.28318530717958647692;
    for (size_t i = 0; i < c.lineCount(); ++i) {
      if (i < c.lineVis.size() && CadBlockVisHidden(c.lineVis[i], fr.vis))
        continue;
      const CadLineRecord l = c.line(i);
      to.line(to.world(to.acted({l.x0, l.y0, l.z0})), to.world(to.acted({l.x1, l.y1, l.z1})), attr(c.userLineAttrs, i));
    }
    const auto round = [&](const ucs::Ucs& plane, double r, double start, double sweep, const EntityAttributes& a) {
      to.curve(plane.origin, ray3d::Scale(plane.xAxis, r), ray3d::Scale(plane.yAxis, r), start, sweep, a);
    };
    for (size_t i = 0; i < c.circleCount(); ++i) {
      if (i < c.circleVis.size() && CadBlockVisHidden(c.circleVis[i], fr.vis))
        continue;
      const CadCircleRecord cr = c.circle(i);
      double nx = kFlatNormalX, ny = kFlatNormalY, nz = kFlatNormalZ;
      CircleNormalAt(c.userCircleNormals, i, &nx, &ny, &nz);
      round(CurvePlane(cr.cx, cr.cy, cr.cz, nx, ny, nz), cr.r, 0.0, kTurn, attr(c.userCircleAttrs, i));
    }
    for (size_t i = 0; i < c.userArcs.size(); ++i) {
      const CadArc& a = c.userArcs[i];
      if (a.r > 1e-12 && std::isfinite(a.sweepRad))
        round(CurvePlane(a), a.r, a.startRad, a.sweepRad, attr(c.userArcAttrs, i));
    }
    for (size_t i = 0; i < c.userEllipses.size(); ++i) {
      const CadEllipse& e = c.userEllipses[i];
      const ucs::Ucs plane = CurvePlane(e);
      const ray3d::Vec3 major = ucs::UcsVectorToWorld(plane, {e.majVx, e.majVy, 0.0});
      const ray3d::Vec3 minor = ucs::UcsVectorToWorld(plane, {-e.majVy * e.ratio, e.majVx * e.ratio, 0.0});
      to.curve(plane.origin, major, minor, e.startRad, e.sweepRad, attr(c.userEllAttrs, i));
    }
    for (size_t p = 0; p + 1 < c.userPolylineOffsets.size(); ++p) {
      std::vector<CadPolyVertex> v;
      std::vector<double> bulge;
      for (size_t k = static_cast<size_t>(c.userPolylineOffsets[p]); k < static_cast<size_t>(c.userPolylineOffsets[p + 1]) && k < c.vertexCount(); ++k) {
        v.push_back(c.vertex(k));
        bulge.push_back(k < c.userPolylineVertsBulge.size() ? c.userPolylineVertsBulge[k] : 0.0);
      }
      to.polyline(v, bulge, p < c.userPolylineClosed.size() && c.userPolylineClosed[p] != 0, attr(c.userPolylineAttrs, p));
    }
    for (size_t i = 0; i < c.cadMeshes.size(); ++i) {
      if (!c.cadMeshes[i])
        continue;
      auto mesh = std::make_shared<CadMesh>(*c.cadMeshes[i]);
      for (size_t k = 0; k + 2 < mesh->vertsXyz.size(); k += 3) {
        const ray3d::Vec3 w = to.world({mesh->vertsXyz[k], mesh->vertsXyz[k + 1], mesh->vertsXyz[k + 2]});
        mesh->vertsXyz[k] = static_cast<float>(w.x);
        mesh->vertsXyz[k + 1] = static_cast<float>(w.y);
        mesh->vertsXyz[k + 2] = static_cast<float>(w.z);
      }
      const ray3d::Vec3 x = to.direction({1.0, 0.0, 0.0}), y = to.direction({0.0, 1.0, 0.0}), z = to.direction({0.0, 0.0, 1.0});
      const double side = ray3d::Dot(ray3d::Cross(x, y), z) < 0.0 ? -1.0 : 1.0;
      for (size_t k = 0; k + 2 < mesh->normalsXyz.size(); k += 3) {
        const ray3d::Vec3 n = ray3d::Normalize(ray3d::Scale(
            ray3d::Add(ray3d::Add(ray3d::Scale(ray3d::Cross(y, z), mesh->normalsXyz[k]), ray3d::Scale(ray3d::Cross(z, x), mesh->normalsXyz[k + 1])),
                       ray3d::Scale(ray3d::Cross(x, y), mesh->normalsXyz[k + 2])),
            side));
        mesh->normalsXyz[k] = static_cast<float>(n.x);
        mesh->normalsXyz[k + 1] = static_cast<float>(n.y);
        mesh->normalsXyz[k + 2] = static_cast<float>(n.z);
      }
      out->cadMeshes.push_back(std::move(mesh));
      out->cadMeshAttrs.push_back(attr(c.cadMeshAttrs, i));
    }
    for (const CadBlockNested& child : c.nested) {
      const int ci = CadBlockFindDef(defs, child.defName);
      if (ci >= 0 && stack.size() < static_cast<size_t>(kCadBlockMaxNest))
        stack.push_back(CadBlockChildFrame(fr, child, ci));
    }
  }
}

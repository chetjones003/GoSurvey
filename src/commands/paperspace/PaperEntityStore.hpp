#pragma once

/// Paper-space objects through Document's per-kind operations (ADR-0011, issue #1700 phase 6).
///
/// A sheet keeps its own arrays, in paper inches and partly in float (PaperLayout, ADR-009). Each
/// edit, pick or box test copies the object into a scratch Document store, asks the same per-kind
/// operation model space asks, and (for an edit) writes the result back in place or appends it as
/// a new paper object.

#include "PaperSpace.hpp"
#include <GoSurvey/Document/EntityKindHit.hpp>
#include <GoSurvey/Geometry/geom2d.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

/// Append a copy of paper object \p r to the scratch \p s; returns its ref there (invalid when \p r
/// does not resolve). One store can hold a whole sheet, so a pick or box test builds it once.
inline EntityRef CopyPaperEntityInto(const PaperLayout& L, const PaperEntityRef& r, CadDrawingEntityStore* s) {
  const size_t i = static_cast<size_t>(r.index);
  if (r.index < 0)
    return {};
  switch (r.type) {
  case PaperEntityRef::Type::Line:
    if (i * 6 + 5 >= L.paperLines.size())
      return {};
    s->pushLine(CadLineRecord{L.paperLines[i * 6], L.paperLines[i * 6 + 1], L.paperLines[i * 6 + 2],
                              L.paperLines[i * 6 + 3], L.paperLines[i * 6 + 4], L.paperLines[i * 6 + 5]});
    s->userLineAttrs.push_back(EntityAttributes{});
    return {EntityKind::Line, static_cast<int>(s->lineCount()) - 1};
  case PaperEntityRef::Type::Circle:
    if (i * 3 + 2 >= L.paperCircles.size())
      return {};
    // A sheet has no elevation and is 2D (ADR-025 (g)): Z 0, world-XY plane.
    s->pushCircle(CadCircleRecord{L.paperCircles[i * 3], L.paperCircles[i * 3 + 1], 0.0, L.paperCircles[i * 3 + 2]});
    s->userCircleAttrs.push_back(EntityAttributes{});
    PushCircleNormal(s->userCircleNormals);
    return {EntityKind::Circle, static_cast<int>(s->circleCount()) - 1};
  case PaperEntityRef::Type::Arc:
    if (i >= L.paperArcs.size())
      return {};
    s->userArcs.push_back(L.paperArcs[i]);
    s->userArcAttrs.push_back(EntityAttributes{});
    return {EntityKind::Arc, static_cast<int>(s->userArcs.size()) - 1};
  case PaperEntityRef::Type::Ellipse:
    if (i >= L.paperEllipses.size())
      return {};
    s->userEllipses.push_back(L.paperEllipses[i]);
    s->userEllAttrs.push_back(EntityAttributes{});
    return {EntityKind::Ellipse, static_cast<int>(s->userEllipses.size()) - 1};
  case PaperEntityRef::Type::Polyline: {
    if (i + 1 >= L.paperPolyOffsets.size())
      return {};
    const int v0 = L.paperPolyOffsets[i], v1 = L.paperPolyOffsets[i + 1];
    if (v0 < 0 || v1 < v0 || static_cast<size_t>(v1) * 3 > L.paperPolyVerts.size())
      return {};  // a corrupt offset table: leave the object alone
    if (s->userPolylineOffsets.empty())
      s->userPolylineOffsets.push_back(0);
    s->userPolylineOffsets.push_back(s->userPolylineOffsets.back() + (v1 - v0));
    for (int v = v0; v < v1; ++v) {
      const size_t k = static_cast<size_t>(v) * 3;
      s->pushVertex(CadPolyVertex{L.paperPolyVerts[k], L.paperPolyVerts[k + 1], L.paperPolyVerts[k + 2]});
      s->userPolylineVertsBulge.push_back(static_cast<size_t>(v) < L.paperPolyVertsBulge.size()
                                              ? L.paperPolyVertsBulge[static_cast<size_t>(v)]
                                              : 0.f);
      s->userPolylineVertsNormal.insert(s->userPolylineVertsNormal.end(), {0.f, 0.f, 1.f});
    }
    s->userPolylineClosed.push_back(static_cast<uint8_t>(i < L.paperPolyClosed.size() ? L.paperPolyClosed[i] : 0u));
    s->userPolylineAttrs.push_back(EntityAttributes{});
    return {EntityKind::Polyline, static_cast<int>(s->userPolylineOffsets.size()) - 2};
  }
  case PaperEntityRef::Type::Text:
    if (i >= L.paperTexts.size())
      return {};
    s->cadAnnotations.push_back(L.paperTexts[i]);
    s->cadAnnotationAttrs.push_back(EntityAttributes{});
    return {EntityKind::Annotation, static_cast<int>(s->cadAnnotations.size()) - 1};
  case PaperEntityRef::Type::Block:
    if (i >= L.paperBlockRefs.size())
      return {};
    s->cadBlockRefs.push_back(L.paperBlockRefs[i]);
    s->cadBlockRefAttrs.push_back(EntityAttributes{});
    return {EntityKind::BlockRef, static_cast<int>(s->cadBlockRefs.size()) - 1};
  case PaperEntityRef::Type::Leader:
    if (i >= L.paperMultileaders.size())
      return {};
    s->cadMultileaders.push_back(L.paperMultileaders[i]);
    s->cadMultileaderAttrs.push_back(EntityAttributes{});
    return {EntityKind::Multileader, static_cast<int>(s->cadMultileaders.size()) - 1};
  case PaperEntityRef::Type::Table:
    if (i >= L.paperTables.size())
      return {};
    s->cadTables.push_back(L.paperTables[i]);
    s->cadTableAttrs.push_back(EntityAttributes{});
    return {EntityKind::Table, static_cast<int>(s->cadTables.size()) - 1};
  case PaperEntityRef::Type::Spline:
    if (i >= L.paperSplines.size())
      return {};
    s->cadSplines.push_back(L.paperSplines[i]);
    s->cadSplineAttrs.push_back(EntityAttributes{});
    return {EntityKind::Spline, static_cast<int>(s->cadSplines.size()) - 1};
  case PaperEntityRef::Type::Point:
    if (i >= L.paperPoints.size())
      return {};
    s->cadPoints.push_back(L.paperPoints[i]);
    s->cadPointAttrs.push_back(EntityAttributes{});
    return {EntityKind::Point, static_cast<int>(s->cadPoints.size()) - 1};
  }
  return {};
}

/// Box-select on the sheet (REQ-037): a window takes objects wholly inside the box, a crossing box
/// those that touch it. Each kind is tested by its Document select shape (its drawn path, an exact
/// circle, a box or a point). Text is tested by its sheet text box, an insert by its block's extent
/// (from \p blockDefs, or its insertion point without them), and a multileader by its paths and label.
inline void SelectPaperEntitiesInBox(const PaperLayout& L, float bx0, float by0, float bx1, float by1,
                                     bool windowMode, std::vector<PaperEntityRef>& out,
                                     const std::vector<CadBlockDefinition>* blockDefs = nullptr) {
  using T = PaperEntityRef::Type;
  const auto boxSel = [&](float ex0, float ey0, float ex1, float ey1) {
    return windowMode ? (ex0 >= bx0 && ex1 <= bx1 && ey0 >= by0 && ey1 <= by1)
                      : (ex0 <= bx1 && ex1 >= bx0 && ey0 <= by1 && ey1 >= by0);
  };
  const auto pathHits = [&](const std::vector<ray3d::Vec3>& pts, bool window) {
    if (pts.empty())
      return false;
    if (pts.size() == 1)
      return PointInsideClosedRect(static_cast<float>(pts[0].x), static_cast<float>(pts[0].y), bx0, bx1, by0, by1);
    for (std::size_t k = 0; k < pts.size(); ++k) {
      const float x = static_cast<float>(pts[k].x), y = static_cast<float>(pts[k].y);
      if (window) {
        if (!PointInsideClosedRect(x, y, bx0, bx1, by0, by1))
          return false;
      } else if (k > 0 && SegIntersectsAABB(static_cast<float>(pts[k - 1].x), static_cast<float>(pts[k - 1].y), x, y,
                                            bx0, bx1, by0, by1)) {
        return true;
      }
    }
    return window;
  };
  GoSurvey::Document::EntitySelectShape shape;
  const GoSurvey::Document::EntityBoundsContext ctx{};
  CadDrawingEntityStore scratch;  // one store for the whole box test
  const auto shapeOf = [&](const PaperEntityRef& r) {
    const EntityRef ref = CopyPaperEntityInto(L, r, &scratch);
    shape.form = GoSurvey::Document::EntitySelectShape::Form::None;
    if (ref.valid())
      GoSurvey::Document::EntitySelectShapeOf(scratch, ref, ctx, /*orbited=*/false, &shape);
    using Form = GoSurvey::Document::EntitySelectShape::Form;
    switch (shape.form) {
    case Form::None:       return false;
    case Form::Path:       return pathHits(shape.path, windowMode);
    case Form::Point:      return PointInsideClosedRect(static_cast<float>(shape.a.x), static_cast<float>(shape.a.y), bx0, bx1, by0, by1);
    case Form::Box:        return boxSel(static_cast<float>(shape.a.x), static_cast<float>(shape.a.y),
                                         static_cast<float>(shape.b.x), static_cast<float>(shape.b.y));
    case Form::PlanCircle: {
      const float cx = static_cast<float>(shape.a.x), cy = static_cast<float>(shape.a.y);
      const float r = static_cast<float>(shape.radius);
      return windowMode ? CircleFullyInsideRect(cx, cy, r, bx0, bx1, by0, by1)
                        : CircleIntersectsAABB(cx, cy, r, bx0, bx1, by0, by1);
    }
    }
    return false;
  };
  const auto each = [&](T type, std::size_t n) {
    for (std::size_t i = 0; i < n; ++i) {
      const PaperEntityRef r{type, static_cast<int>(i)};
      if (shapeOf(r))
        out.push_back(r);
    }
  };
  each(T::Line, L.paperLines.size() / 6);
  for (int ti = 0; ti < static_cast<int>(L.paperTexts.size()); ++ti) {
    float tx0, ty0, tx1, ty1;
    PaperTextBoundsIn(L.paperTexts[static_cast<std::size_t>(ti)], &tx0, &ty0, &tx1, &ty1);
    if (boxSel(tx0, ty0, tx1, ty1))
      out.push_back({T::Text, ti});
  }
  each(T::Circle, L.paperCircles.size() / 3);
  each(T::Arc, L.paperArcs.size());
  each(T::Ellipse, L.paperEllipses.size());
  each(T::Polyline, L.paperPolyOffsets.empty() ? 0 : L.paperPolyOffsets.size() - 1);
  for (int bi = 0; bi < static_cast<int>(L.paperBlockRefs.size()); ++bi) {
    const CadBlockRef& br = L.paperBlockRefs[static_cast<std::size_t>(bi)];
    float mnX = static_cast<float>(br.xf.x), mnY = static_cast<float>(br.xf.y), mxX = mnX, mxY = mnY;
    if (blockDefs)
      CadBlockWorldAabb(*blockDefs, br, &mnX, &mnY, &mxX, &mxY);
    if (boxSel(mnX, mnY, mxX, mxY))
      out.push_back({T::Block, bi});
  }
  std::vector<ray3d::Vec3> chain;
  for (int mi = 0; mi < static_cast<int>(L.paperMultileaders.size()); ++mi) {
    // Its leader paths plus its label box: touching any part selects it (crossing); window needs
    // every part inside.
    const CadMultileader& ml = L.paperMultileaders[static_cast<std::size_t>(mi)];
    bool allIn = true, touch = false;
    const auto path = [&](const std::vector<float>& xyz) {
      chain.clear();
      for (std::size_t k = 0; k + 2 < xyz.size(); k += 3)
        chain.push_back({xyz[k], xyz[k + 1], 0.0});
      if (chain.size() < 2)
        return;
      touch = touch || pathHits(chain, /*window=*/false);
      allIn = allIn && pathHits(chain, /*window=*/true);
    };
    path(ml.pathXyz);
    for (const std::vector<float>& branch : ml.extraLeaderPaths)
      path(branch);
    float lx0 = 0.f, ly0 = 0.f, lx1 = 0.f, ly1 = 0.f;  // the label's frame, turned by its angle
    CadMultileaderLabelPlanBox(ml, &lx0, &ly0, &lx1, &ly1);
    if (lx0 <= bx1 && lx1 >= bx0 && ly0 <= by1 && ly1 >= by0)
      touch = true;
    if (!(lx0 >= bx0 && lx1 <= bx1 && ly0 >= by0 && ly1 <= by1))
      allIn = false;
    if (windowMode ? allIn : touch)
      out.push_back({T::Leader, mi});
  }
  each(T::Table, L.paperTables.size());
  each(T::Spline, L.paperSplines.size());
  each(T::Point, L.paperPoints.size());
}

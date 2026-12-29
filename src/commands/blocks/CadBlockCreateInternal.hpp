#include "CadBlocks.hpp"
#include "CadCommands.hpp"
#include <GoSurvey/Document/EntityKindEdit.hpp>
#include <string>
#include <vector>

namespace {

EntityAttributes NewBlockAttr(const AppCommandState& st) {
  EntityAttributes a;
  a.layer = st.drawing.currentLayer.empty() ? std::string("0") : st.drawing.currentLayer;
  a.color = st.drawing.currentColor.empty() ? std::string("ByLayer") : st.drawing.currentColor;  // REQ-356
  a.linetype = "ByLayer";
  a.lineweightMm = -1.f;
  a.transparency = -1.f;
  return a;
}

void NoteRecent(AppCommandState& st, const std::string& name) {
  st.blockRecent.erase(std::remove_if(st.blockRecent.begin(), st.blockRecent.end(),
                                      [&](const std::string& n) { return CadBlockEqCi(n, name); }),
                       st.blockRecent.end());
  st.blockRecent.insert(st.blockRecent.begin(), name);
  if (st.blockRecent.size() > 24)
    st.blockRecent.resize(24);
}

/// TEXT or MTEXT, the annotations a block keeps in a tilted plane (issue #1700).
[[nodiscard]] inline bool IsPlainText(const CadAnnotation& a) {
  return a.kind == CadAnnotation::Kind::Text || a.kind == CadAnnotation::Kind::Mtext;
}

/// Whether \p e is a polyline a block can hold: a block's polylines keep no plane of their own, so not one with an arc
/// out of plan.
[[nodiscard]] inline bool IsBlockPolyline(const DrawingContent& d, const SelectedEntity& e) {
  if (e.type != SelectedEntity::Type::Polyline || e.index < 0 || static_cast<size_t>(e.index) + 1 >= d.userPolylineOffsets.size())
    return false;
  for (size_t v = static_cast<size_t>(d.userPolylineOffsets[static_cast<size_t>(e.index)]);
       v < static_cast<size_t>(d.userPolylineOffsets[static_cast<size_t>(e.index) + 1]); ++v)
    if (v < d.userPolylineVertsBulge.size() && d.userPolylineVertsBulge[v] != 0.0 && v * 3 + 2 < d.userPolylineVertsNormal.size() &&
        !IsFlatNormal(d.userPolylineVertsNormal[v * 3], d.userPolylineVertsNormal[v * 3 + 1], d.userPolylineVertsNormal[v * 3 + 2]))
      return false;
  return true;
}

/// Copies the selection into \p c, an empty content, relative to the base point. A tilted TEXT or MTEXT keeps its
/// plane; a tilted dimension (issue #1700) goes in laid flat, and \p log, when given, says how many.
void CaptureSelectionInto(const AppCommandState& st, CadBlockContent* c, double bx, double by, double bz,
                          std::vector<std::string>* log = nullptr, const char* commandName = "BLOCK") {
  assert(c != nullptr);
  if (log) {
    size_t tilted = 0;
    for (const SelectedEntity& e : st.selection)
      if (e.type == SelectedEntity::Type::Annotation && e.index >= 0 &&
          static_cast<size_t>(e.index) < st.drawing.cadAnnotations.size() &&
          CadAnnotationTilted(st.drawing.cadAnnotations[static_cast<size_t>(e.index)]) &&
          !IsPlainText(st.drawing.cadAnnotations[static_cast<size_t>(e.index)]))
        ++tilted;
    if (tilted > 0)
      log->push_back(std::string(commandName) + " — " + std::to_string(tilted) +
                     " dimension(s) in a tilted plane laid flat in the block: a block's dimensions are in plan.");
  }
  int left = 0;
  for (const SelectedEntity& e : st.selection) {
    if (e.type == SelectedEntity::Type::LineSeg) {
      const size_t li = static_cast<size_t>(e.index);
      if (li >= st.drawing.lineCount())
        continue;
      c->pushLine(st.drawing.line(li));
      EntityAttributes a{};
      if (static_cast<size_t>(e.index) < st.drawing.userLineAttrs.size())
        a = st.drawing.userLineAttrs[static_cast<size_t>(e.index)];
      c->userLineAttrs.push_back(a);
      c->lineVis.push_back("");
    } else if (e.type == SelectedEntity::Type::Circle) {
      const size_t ci = static_cast<size_t>(e.index);
      if (ci >= st.drawing.circleCount())
        continue;
      c->pushCircle(st.drawing.circle(ci));
      EntityAttributes a{};
      if (static_cast<size_t>(e.index) < st.drawing.userCircleAttrs.size())
        a = st.drawing.userCircleAttrs[static_cast<size_t>(e.index)];
      c->userCircleAttrs.push_back(a);
      double bnx = 0.0, bny = 0.0, bnz = 1.0;
      CircleNormalAt(st.drawing.userCircleNormals, static_cast<size_t>(e.index), &bnx, &bny, &bnz);
      PushCircleNormal(c->userCircleNormals, bnx, bny, bnz);
      c->circleVis.push_back("");
    } else if (e.type == SelectedEntity::Type::Annotation) {
      if (e.index < 0 || static_cast<size_t>(e.index) >= st.drawing.cadAnnotations.size())
        continue;
      CadAnnotation t = st.drawing.cadAnnotations[static_cast<size_t>(e.index)];
      if (!IsPlainText(t))
        CadAnnotationFlattenToPlan(t);  // a block's dimensions are in plan (issue #1700)
      c->cadAnnotations.push_back(std::move(t));
      EntityAttributes a{};
      if (static_cast<size_t>(e.index) < st.drawing.cadAnnotationAttrs.size())
        a = st.drawing.cadAnnotationAttrs[static_cast<size_t>(e.index)];
      c->cadAnnotationAttrs.push_back(a);
    } else if (e.type == SelectedEntity::Type::Arc) {
      if (e.index < 0 || static_cast<size_t>(e.index) >= st.drawing.userArcs.size())
        continue;
      c->userArcs.push_back(st.drawing.userArcs[static_cast<size_t>(e.index)]);
      EntityAttributes at{};
      if (static_cast<size_t>(e.index) < st.drawing.userArcAttrs.size())
        at = st.drawing.userArcAttrs[static_cast<size_t>(e.index)];
      c->userArcAttrs.push_back(at);
    } else if (e.type == SelectedEntity::Type::Ellipse) {
      if (e.index < 0 || static_cast<size_t>(e.index) >= st.drawing.userEllipses.size())
        continue;
      c->userEllipses.push_back(st.drawing.userEllipses[static_cast<size_t>(e.index)]);
      c->userEllAttrs.push_back(static_cast<size_t>(e.index) < st.drawing.userEllAttrs.size()
                                    ? st.drawing.userEllAttrs[static_cast<size_t>(e.index)]
                                    : EntityAttributes{});
    } else if (IsBlockPolyline(st.drawing, e)) {
      const size_t p = static_cast<size_t>(e.index);
      if (c->userPolylineOffsets.empty())
        c->userPolylineOffsets.push_back(0);
      for (size_t v = static_cast<size_t>(st.drawing.userPolylineOffsets[p]);
           v < static_cast<size_t>(st.drawing.userPolylineOffsets[p + 1]) && v < st.drawing.vertexCount(); ++v) {
        c->pushVertex(st.drawing.vertex(v));
        c->userPolylineVertsBulge.push_back(v < st.drawing.userPolylineVertsBulge.size() ? st.drawing.userPolylineVertsBulge[v] : 0.0);
      }
      c->userPolylineOffsets.push_back(static_cast<int>(c->vertexCount()));
      c->userPolylineClosed.push_back(p < st.drawing.userPolylineClosed.size() ? st.drawing.userPolylineClosed[p] : 0);
      c->userPolylineAttrs.push_back(p < st.drawing.userPolylineAttrs.size() ? st.drawing.userPolylineAttrs[p] : EntityAttributes{});
    } else if (e.type == SelectedEntity::Type::BlockRef) {
      if (e.index < 0 || static_cast<size_t>(e.index) >= st.drawing.cadBlockRefs.size())
        continue;
      CadBlockNested n;
      n.defName = st.drawing.cadBlockRefs[static_cast<size_t>(e.index)].defName;
      n.xf = st.drawing.cadBlockRefs[static_cast<size_t>(e.index)].xf;
      c->nested.push_back(std::move(n));
    } else if (e.type == SelectedEntity::Type::FilledRegion) {
      if (e.index < 0 || static_cast<size_t>(e.index) >= st.drawing.cadFilledRegions.size())
        continue;
      c->cadFilledRegions.push_back(st.drawing.cadFilledRegions[static_cast<size_t>(e.index)]);
      EntityAttributes a{};
      if (static_cast<size_t>(e.index) < st.drawing.cadFilledRegionAttrs.size())
        a = st.drawing.cadFilledRegionAttrs[static_cast<size_t>(e.index)];
      c->cadFilledRegionAttrs.push_back(a);
    } else if (e.type == SelectedEntity::Type::Mesh) {
      if (e.index < 0 || static_cast<size_t>(e.index) >= st.drawing.cadMeshes.size())
        continue;
      c->cadMeshes.push_back(st.drawing.cadMeshes[static_cast<size_t>(e.index)]);
      EntityAttributes a{};
      if (static_cast<size_t>(e.index) < st.drawing.cadMeshAttrs.size())
        a = st.drawing.cadMeshAttrs[static_cast<size_t>(e.index)];
      c->cadMeshAttrs.push_back(a);
    } else if (e.type == SelectedEntity::Type::Solid) {
      if (e.index < 0 || static_cast<size_t>(e.index) >= st.drawing.cadSolids.size())
        continue;
      const CadSolidPtr& sp = st.drawing.cadSolids[static_cast<size_t>(e.index)];
      if (!sp)
        continue;
      c->cadSolids.push_back(sp);
      EntityAttributes a{};
      if (static_cast<size_t>(e.index) < st.drawing.cadSolidAttrs.size())
        a = st.drawing.cadSolidAttrs[static_cast<size_t>(e.index)];
      c->cadSolidAttrs.push_back(a);
    } else {
      ++left;
    }
  }
  CadBlockShiftContent(c, -bx, -by, -bz);
  if (log && left > 0)
    log->push_back(std::string(commandName) + " — " + std::to_string(left) +
                   " selected object(s) left as they are: a block cannot hold their kind.");
}

void EraseSelectedSources(AppCommandState& st) {
  std::vector<int> lines;
  std::vector<int> circles;
  std::vector<int> anns;
  std::vector<int> arcs;
  std::vector<int> meshes;
  std::vector<int> refs;
  // Solids were missing here while `CaptureSelectionInto` has copied them into the definition since
  // REQ-320 — so BLOCK's "Convert to block" and "Delete" left the original solid in the drawing
  // alongside a block reference holding a copy of it, silently duplicating the geometry (found by
  // the `block-create-basepoint-pick` GUI test, 2026-09-23).
  std::vector<int> solids, polylines, ellipses, fills;
  for (const SelectedEntity& e : st.selection) {
    if (e.type == SelectedEntity::Type::LineSeg)
      lines.push_back(e.index);
    else if (e.type == SelectedEntity::Type::Circle)
      circles.push_back(e.index);
    else if (e.type == SelectedEntity::Type::Annotation)
      anns.push_back(e.index);
    else if (e.type == SelectedEntity::Type::Arc)
      arcs.push_back(e.index);
    else if (e.type == SelectedEntity::Type::Mesh)
      meshes.push_back(e.index);
    else if (e.type == SelectedEntity::Type::BlockRef)
      refs.push_back(e.index);
    else if (e.type == SelectedEntity::Type::Solid)
      solids.push_back(e.index);
    else if (e.type == SelectedEntity::Type::Ellipse)
      ellipses.push_back(e.index);
    else if (IsBlockPolyline(st.drawing, e))
      polylines.push_back(e.index);
    else if (e.type == SelectedEntity::Type::FilledRegion)
      fills.push_back(e.index);
  }
  const auto erase = [&](std::vector<int>& idx, EntityKind kind) {
    std::sort(idx.begin(), idx.end(), std::greater<int>());
    idx.erase(std::unique(idx.begin(), idx.end()), idx.end());
    for (const int k : idx)
      GoSurvey::Document::EraseEntity(st.drawing, EntityRef{kind, k});
  };
  erase(polylines, EntityKind::Polyline);
  erase(ellipses, EntityKind::Ellipse);
  auto dropLines = [&](std::vector<int>& idx) {
    std::sort(idx.begin(), idx.end());
    idx.erase(std::unique(idx.begin(), idx.end()), idx.end());
    for (int i = static_cast<int>(idx.size()) - 1; i >= 0; --i) {
      const int k = idx[static_cast<size_t>(i)];
      if (k < 0)
        continue;
      if (static_cast<size_t>(k) < st.drawing.lineCount())
        st.drawing.eraseLine(static_cast<size_t>(k));
      if (static_cast<size_t>(k) < st.drawing.userLineAttrs.size())
        st.drawing.userLineAttrs.erase(st.drawing.userLineAttrs.begin() + k);
    }
  };
  dropLines(lines);
  auto dedup = [](std::vector<int>& v) {
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
  };
  dedup(fills);
  for (int i = static_cast<int>(fills.size()) - 1; i >= 0; --i) {
    const int k = fills[static_cast<size_t>(i)];
    if (k >= 0 && static_cast<size_t>(k) < st.drawing.cadFilledRegions.size())
      st.drawing.cadFilledRegions.erase(st.drawing.cadFilledRegions.begin() + k);
    if (k >= 0 && static_cast<size_t>(k) < st.drawing.cadFilledRegionAttrs.size())
      st.drawing.cadFilledRegionAttrs.erase(st.drawing.cadFilledRegionAttrs.begin() + k);
  }
  dedup(circles);
  for (int i = static_cast<int>(circles.size()) - 1; i >= 0; --i) {
    const int k = circles[static_cast<size_t>(i)];
    if (static_cast<size_t>(k) < st.drawing.circleCount())
      st.drawing.eraseCircle(static_cast<size_t>(k));
    if (static_cast<size_t>(k) < st.drawing.userCircleAttrs.size())
      st.drawing.userCircleAttrs.erase(st.drawing.userCircleAttrs.begin() + k);
    EraseCircleNormal(st.drawing.userCircleNormals, static_cast<size_t>(k));
  }
  dedup(anns);
  for (int i = static_cast<int>(anns.size()) - 1; i >= 0; --i) {
    const int k = anns[static_cast<size_t>(i)];
    if (k >= 0 && static_cast<size_t>(k) < st.drawing.cadAnnotations.size())
      st.drawing.cadAnnotations.erase(st.drawing.cadAnnotations.begin() + k);
    if (k >= 0 && static_cast<size_t>(k) < st.drawing.cadAnnotationAttrs.size())
      st.drawing.cadAnnotationAttrs.erase(st.drawing.cadAnnotationAttrs.begin() + k);
  }
  dedup(arcs);
  for (int i = static_cast<int>(arcs.size()) - 1; i >= 0; --i) {
    const int k = arcs[static_cast<size_t>(i)];
    if (k >= 0 && static_cast<size_t>(k) < st.drawing.userArcs.size())
      st.drawing.userArcs.erase(st.drawing.userArcs.begin() + k);
    if (k >= 0 && static_cast<size_t>(k) < st.drawing.userArcAttrs.size())
      st.drawing.userArcAttrs.erase(st.drawing.userArcAttrs.begin() + k);
  }
  std::sort(meshes.begin(), meshes.end());
  for (int i = static_cast<int>(meshes.size()) - 1; i >= 0; --i) {
    const int k = meshes[static_cast<size_t>(i)];
    if (k >= 0 && static_cast<size_t>(k) < st.drawing.cadMeshes.size())
      st.drawing.cadMeshes.erase(st.drawing.cadMeshes.begin() + k);
    if (k >= 0 && static_cast<size_t>(k) < st.drawing.cadMeshAttrs.size())
      st.drawing.cadMeshAttrs.erase(st.drawing.cadMeshAttrs.begin() + k);
  }
  std::sort(refs.begin(), refs.end());
  for (int i = static_cast<int>(refs.size()) - 1; i >= 0; --i) {
    const int k = refs[static_cast<size_t>(i)];
    if (k >= 0 && static_cast<size_t>(k) < st.drawing.cadBlockRefs.size())
      st.drawing.cadBlockRefs.erase(st.drawing.cadBlockRefs.begin() + k);
    if (k >= 0 && static_cast<size_t>(k) < st.drawing.cadBlockRefAttrs.size())
      st.drawing.cadBlockRefAttrs.erase(st.drawing.cadBlockRefAttrs.begin() + k);
  }
  std::sort(solids.begin(), solids.end());
  for (int i = static_cast<int>(solids.size()) - 1; i >= 0; --i) {
    const int k = solids[static_cast<size_t>(i)];
    if (k >= 0 && static_cast<size_t>(k) < st.drawing.cadSolids.size())
      st.drawing.cadSolids.erase(st.drawing.cadSolids.begin() + k);
    if (k >= 0 && static_cast<size_t>(k) < st.drawing.cadSolidAttrs.size())
      st.drawing.cadSolidAttrs.erase(st.drawing.cadSolidAttrs.begin() + k);
  }
  st.selection.clear();
}

} // namespace

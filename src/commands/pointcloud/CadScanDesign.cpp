#include "pointcloud/CadScanDesign.hpp"

#include "CadCommandsInternal.hpp"
#include <GoSurvey/Geometry/TriangleTree.hpp>

#include <algorithm>
#include <unordered_map>
#include <utility>

namespace {

/// On its own layer and not hidden, as \ref SolidVisible has it for a solid.
bool Visible(const AppCommandState& st, const std::vector<EntityAttributes>& attrs, std::size_t i) {
  if (i >= attrs.size())
    return true;
  const CadLayerRow* layer = FindDrawingLayerRowCi(st, attrs[i].layer);
  return !CadEntityIdHidden(&st.hiddenEntityIds, attrs[i].id) && !(layer && (!layer->on || layer->frozen));
}

struct Found {
  ScanDesignObject object;
  SelectedEntity::Type type;
  std::size_t index;
};

bool IsPipePart(const AppCommandState& st, const CadBlockRef& ref) {
  const int def = CadBlockFindDef(st.drawing.blockDefs, ref.defName);
  return def >= 0 && st.drawing.blockDefs[static_cast<std::size_t>(def)].partType != CadPipePartType::None;
}

/// Every object of the drawing a scan can be checked against, or only the visible ones.
std::vector<Found> DesignObjects(AppCommandState& st, bool onlyVisible) {
  using Type = SelectedEntity::Type;
  EnsureEntityIds(st);
  RefreshSolidDisplayGeometry(st);  // works out the solids of the pipes and blocks
  const auto id = [](const std::vector<EntityAttributes>& attrs, std::size_t i) { return i < attrs.size() ? attrs[i].id : 0; };
  std::vector<Found> found;
  for (std::size_t i = 0; i < st.drawing.cadSolids.size(); ++i)
    if (st.drawing.cadSolids[i] && (!onlyVisible || SolidVisible(st, i)))
      found.push_back({{id(st.drawing.cadSolidAttrs, i), "Solid", {st.drawing.cadSolids[i]}, nullptr, false}, Type::Solid, i});

  std::vector<ScanDesignObject> runs(st.drawing.cadPipeRuns.size());
  for (std::size_t i = 0; i < st.pipeRunWorldSolids.size(); ++i)
    if (st.pipeRunWorldSolids[i] && (!onlyVisible || PipeRunWorldSolidVisible(st, i)))
      runs[static_cast<std::size_t>(st.pipeRunWorldSolidOwnerIndex[i])].solids.push_back(st.pipeRunWorldSolids[i]);
  for (std::size_t i = 0; i < runs.size(); ++i) {
    const CadPipeRun& run = st.drawing.cadPipeRuns[i];
    runs[i].id = id(st.drawing.cadPipeRunAttrs, i);
    runs[i].name = run.name.empty() ? "Pipe " + run.nominalSize : run.name;
    runs[i].filled = true;
    found.push_back({std::move(runs[i]), Type::PipeRun, i});
  }

  std::unordered_map<std::uint64_t, std::size_t> insertOf;
  std::vector<ScanDesignObject> inserts(st.drawing.cadBlockRefs.size());
  for (std::size_t i = 0; i < inserts.size(); ++i)
    insertOf.emplace(id(st.drawing.cadBlockRefAttrs, i), i);
  for (std::size_t i = 0; i < st.blockRefWorldSolids.size(); ++i) {
    if (!st.blockRefWorldSolids[i] || (onlyVisible && !BlockRefWorldSolidVisible(st, i)))
      continue;
    if (const auto it = insertOf.find(id(st.blockRefWorldSolidAttrs, i)); it != insertOf.end())
      inserts[it->second].solids.push_back(st.blockRefWorldSolids[i]);
  }
  for (std::size_t i = 0; i < inserts.size(); ++i) {
    const CadBlockRef& ref = st.drawing.cadBlockRefs[i];
    inserts[i].id = id(st.drawing.cadBlockRefAttrs, i);
    inserts[i].name = ref.dynamicCanonicalName.empty() ? ref.defName : ref.dynamicCanonicalName;
    inserts[i].filled = IsPipePart(st, ref);
    found.push_back({std::move(inserts[i]), Type::BlockRef, i});
  }

  for (std::size_t i = 0; i < st.drawing.cadMeshes.size(); ++i)
    if (const auto& mesh = st.drawing.cadMeshes[i]; mesh && (!onlyVisible || Visible(st, st.drawing.cadMeshAttrs, i)))
      found.push_back({{id(st.drawing.cadMeshAttrs, i), mesh->sourceName.empty() ? "Mesh" : mesh->sourceName, {}, mesh, false},
                       Type::Mesh, i});
  found.erase(std::remove_if(found.begin(), found.end(), [](const Found& f) { return f.object.solids.empty() && !f.object.mesh; }),
              found.end());
  return found;
}

/// The solids of pipes and blocks are made again now and then, so one that is not the same object can still be the same.
bool SameShape(const CadSolidPtr& a, const CadSolidPtr& b) {
  if (a == b)
    return true;
  const auto same = [](const Vec3& p, const Vec3& q) { return p.x == q.x && p.y == q.y && p.z == q.z; };
  return a->vertices.size() == b->vertices.size() && a->edges.size() == b->edges.size() && a->faces.size() == b->faces.size() &&
         std::equal(a->vertices.begin(), a->vertices.end(), b->vertices.begin(),
                    [&](const brep::Vertex& p, const brep::Vertex& q) { return same(p.p, q.p); }) &&
         std::equal(a->faces.begin(), a->faces.end(), b->faces.begin(), [&](const brep::Face& p, const brep::Face& q) {
           const brep::Surface &s = p.surface, &t = q.surface;
           return s.kind == t.kind && s.kind != brep::SurfaceKind::Nurbs && s.inward == t.inward && s.radius == t.radius &&
                  s.radius2 == t.radius2 && s.height == t.height && same(s.frame.origin, t.frame.origin) &&
                  same(s.frame.xAxis, t.frame.xAxis) && same(s.frame.zAxis, t.frame.zAxis);
         });
}

}  // namespace

std::string ScanDesign::text() const {
  return objects.size() == 1 ? objects.front().name : std::to_string(objects.size()) + " objects";
}

ScanDesign ScanDesignShown(AppCommandState& st) {
  std::vector<Found> found = DesignObjects(st, true);
  const auto selected = [&](const Found& f) {
    return std::any_of(st.selection.begin(), st.selection.end(), [&](const SelectedEntity& e) {
      return e.type == f.type && e.index == static_cast<int>(f.index);
    });
  };
  ScanDesign design;
  design.everyShown = std::none_of(found.begin(), found.end(), selected);
  design.chord /= FeetPerUnit(st);
  if (!design.everyShown)
    found.erase(std::remove_if(found.begin(), found.end(), [&](const Found& f) { return !selected(f); }), found.end());
  for (Found& f : found)
    design.objects.push_back(std::move(f.object));
  return design;
}

bool ScanDesignUnchanged(AppCommandState& st, const ScanDesign& design) {
  if (design.objects.empty())
    return true;
  std::unordered_map<std::uint64_t, ScanDesignObject> now;
  for (Found& f : DesignObjects(st, false))
    now.emplace(f.object.id, std::move(f.object));
  const auto thereStill = [&](const ScanDesignObject& was) {
    const auto it = now.find(was.id);
    return it != now.end() && it->second.mesh == was.mesh &&
           std::equal(was.solids.begin(), was.solids.end(), it->second.solids.begin(), it->second.solids.end(), SameShape);
  };
  if (!std::all_of(design.objects.begin(), design.objects.end(), thereStill))
    return false;
  if (!design.everyShown)
    return true;
  const std::vector<Found> shown = DesignObjects(st, true);
  return std::all_of(shown.begin(), shown.end(), [&](const Found& f) {
    return std::any_of(design.objects.begin(), design.objects.end(), [&](const ScanDesignObject& was) { return was.id == f.object.id; });
  });
}

bool AddDesignTriangles(const ScanDesignObject& object, double chord, std::vector<double>* vertsXyz,
                        std::vector<std::uint32_t>* indices) {
  bool whole = true;
  const auto add = [&](const std::vector<double>& verts, const std::vector<std::uint32_t>& triangles) {
    const auto base = static_cast<std::uint32_t>(vertsXyz->size() / 3);
    vertsXyz->insert(vertsXyz->end(), verts.begin(), verts.end());
    for (const std::uint32_t i : triangles)
      indices->push_back(base + i);
    whole = whole && !triangles.empty();
  };
  if (object.mesh) {
    const std::vector<double> verts(object.mesh->vertsXyz.begin(), object.mesh->vertsXyz.end());
    std::vector<std::uint32_t> triangles(object.mesh->indices.begin(), object.mesh->indices.end());
    geometry::FaceOutward(verts, &triangles);
    add(verts, triangles);
  }
  for (const CadSolidPtr& solid : object.solids) {
    brep::Tessellation t;
    brep::Problem why = brep::Problem::Ok;
    if (!brep::Tessellate(*solid, chord, &t, &why, brep::kDraftFullCircleSegments)) {
      whole = false;
      continue;
    }
    std::vector<std::uint32_t> kept, bores;
    for (std::size_t i = 0; i + 2 < t.indices.size(); i += 3) {
      const int face = t.triFace[i / 3];
      const bool bore = object.filled && face >= 0 && solid->faces[static_cast<std::size_t>(face)].surface.inward;
      std::vector<std::uint32_t>& to = bore ? bores : kept;
      to.insert(to.end(), {t.indices[i], t.indices[i + 1], t.indices[i + 2]});
    }
    geometry::LidsForHoles(&t.vertsXyz, &bores);  // or the open end of a pipe would be as far off as its rim
    kept.insert(kept.end(), bores.begin(), bores.end());
    add(t.vertsXyz, kept);
  }
  return whole;
}

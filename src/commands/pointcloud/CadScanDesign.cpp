#include "pointcloud/CadScanDesign.hpp"

#include "CadCommandsInternal.hpp"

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
  if (std::any_of(found.begin(), found.end(), selected))
    found.erase(std::remove_if(found.begin(), found.end(), [&](const Found& f) { return !selected(f); }), found.end());
  ScanDesign design;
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
  return std::all_of(design.objects.begin(), design.objects.end(), [&](const ScanDesignObject& was) {
    const auto it = now.find(was.id);
    return it != now.end() && it->second.mesh == was.mesh &&
           std::all_of(was.solids.begin(), was.solids.end(), [&](const CadSolidPtr& solid) {
             return std::find(it->second.solids.begin(), it->second.solids.end(), solid) != it->second.solids.end();
           });
  });
}

void AddDesignTriangles(const ScanDesignObject& object, std::vector<double>* vertsXyz, std::vector<std::uint32_t>* indices) {
  constexpr double kChord = 0.002;  // finer than for the screen: this one is measured from
  const auto add = [&](const auto& verts, auto first, auto last) {
    const auto base = static_cast<std::uint32_t>(vertsXyz->size() / 3);
    vertsXyz->insert(vertsXyz->end(), verts.begin(), verts.end());
    for (; first != last; ++first)
      indices->push_back(base + *first);
  };
  if (object.mesh)
    add(object.mesh->vertsXyz, object.mesh->indices.begin(), object.mesh->indices.end());
  for (const CadSolidPtr& solid : object.solids) {
    brep::Tessellation t;
    brep::Problem why = brep::Problem::Ok;
    if (!brep::Tessellate(*solid, kChord, &t, &why, brep::kDraftFullCircleSegments))
      continue;
    std::vector<std::uint32_t> kept;
    for (std::size_t i = 0; i + 2 < t.indices.size(); i += 3) {
      const int face = t.triFace[i / 3];
      const bool bore = object.filled && face >= 0 && solid->faces[static_cast<std::size_t>(face)].surface.inward;
      if (!bore)
        kept.insert(kept.end(), {t.indices[i], t.indices[i + 1], t.indices[i + 2]});
    }
    add(t.vertsXyz, kept.begin(), kept.end());
  }
}

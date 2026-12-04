void ImportObject(AppCommandState& st, Dwg_Data* dwg, Dwg_Object* obj, const Xf2& xf, int depth,
                  std::unordered_map<std::string, int>* skipHist, int* degenerateExtrusions,
                  AppCommandState* blockDefCatalog, const LegacyLeaderScaleContext& scaleContext);

/// REQ-320 / ADR-051 (GitHub issue #299, increment 2 TASK-734): a `3DSOLID` entity's geometry is an
/// ACIS record stream, not lines/circles LibreDWG can hand back directly. `acis_data` is SAT (v1) or
/// SAB/ASM binary (v2+, including AcDs-attached ShapeManager streams). Unsupported content is reported
/// through `NoteSkip` (REQ-201: never silent).
/// The `brep::Solid` a `3DSOLID` entity stores, in its own (SAT) coordinates. On failure returns
/// false and sets \p skipLabel to the `NoteSkip` label naming why (REQ-201).
bool LoadAcisSolid(Dwg_Data* dwg, const Dwg_Entity__3DSOLID* sol, brep::Solid* out, std::string* skipLabel) {
  if (sol->acis_empty || sol->acis_data == nullptr) {
    // GitHub issue #369 / D-2026-09-10-b: name a Civil 3D parts-catalog placeholder for what it
    // is, rather than the ambiguous "(empty)" that reads like a decode failure. The block's other
    // 2D/annotation content still imports (BLOCKIMPORT keeps it).
    *skipLabel = libredwgcad_detail::DwgHasCivil3dCatalogClasses(dwg)
                     ? "3DSOLID(Civil3D parts-catalog part, no portable geometry)"
                     : "3DSOLID(empty)";
    return false;
  }
  std::string sat;
  if (sol->version >= 2) {
    auto* mutableSol = const_cast<Dwg_Entity__3DSOLID*>(sol);
    sat = libredwgcad_detail::SatTextFrom3dSolidSab(mutableSol);
    if (sat.empty()) {
      *skipLabel = "3DSOLID(SAB/ASM binary could not be converted to SAT)";
      return false;
    }
  } else {
    // `acis_data` is LibreDWG's decrypted buffer; the SAT-decryption cipher preserves length, so the
    // encrypted blocks' summed size is the decrypted length — read exactly that many bytes rather than
    // trusting a NUL terminator, which a corrupted or unusually-encoded file need not have.
    if (sol->num_blocks > 0 && sol->block_size != nullptr) {
      std::size_t total = 0;
      for (BITCODE_BL i = 0; i < sol->num_blocks; ++i)
        total += sol->block_size[i];
      sat.assign(reinterpret_cast<const char*>(sol->acis_data), total);
    } else {
      sat.assign(reinterpret_cast<const char*>(sol->acis_data));
    }
  }
  acissat::ImportResult r = acissat::ImportSatSolid(sat, "3DSOLID");
  if (!r.ok) {
    *skipLabel = "3DSOLID(" + r.error + ")";
    return false;
  }
  *out = std::move(r.solid);
  return true;
}

void ImportAcisSolid(AppCommandState& st, Dwg_Data* dwg, const Dwg_Object_Entity* ownerEnt,
                     const Dwg_Entity__3DSOLID* sol, const Xf2& xf, const EntityAttributes& at,
                     std::unordered_map<std::string, int>* skipHist) {
  // A rotated or non-uniformly-scaled placement (a 3DSOLID reached through a rotated/scaled nested
  // INSERT) would need every surface/edge frame in the imported solid transformed consistently, not
  // just its vertices — out of scope this increment. The primary case (a block DEFINITION's own
  // 3DSOLID, imported directly by BLOCKIMPORT) always reaches here with an identity transform.
  const bool identityXf = std::fabs(xf.ox) < 1e-9 && std::fabs(xf.oy) < 1e-9 &&
                           std::fabs(xf.ang) < 1e-9 && std::fabs(xf.sx - 1.0) < 1e-9 &&
                           std::fabs(xf.sy - 1.0) < 1e-9;
  if (!identityXf && !sol->acis_empty && sol->acis_data != nullptr) {
    NoteSkip(skipHist, "3DSOLID(rotated/scaled placement not supported)");
    return;
  }
  brep::Solid solid;
  std::string skipLabel;
  if (!LoadAcisSolid(dwg, sol, &solid, &skipLabel)) {
    NoteSkip(skipHist, skipLabel.c_str());
    return;
  }
  // Every other imported entity localizes against the document origin (LocalLine/LocalCircle/etc.,
  // above) — a solid's vertices and surface/edge frames need the identical shift, or it renders and
  // exports offset from every other entity in a state-plane drawing (REQ-101's Local storage
  // invariant).
  const brep::Solid localized =
      brep::Translate(solid, ray3d::Vec3{-st.drawing.worldDocumentOriginX, -st.drawing.worldDocumentOriginY, 0.0});
  st.drawing.cadSolids.push_back(std::make_shared<const brep::Solid>(localized));
  EntityAttributes solidAt = at;
  if (ownerEnt != nullptr && dwg != nullptr)
    DwgImportApplyEntityMaterial(dwg, ownerEnt, &solidAt);
  st.drawing.cadSolidAttrs.push_back(solidAt);
}

/// Plant 3D parts in model space (REQ-320 increment 2, D-2026-10-08-b, GitHub issue #786). A
/// fitting or gasket places the solid of a `Plant3DCatalogItem_*` block definition that no INSERT
/// references; a straight pipe is built from its centreline and radius. Each catalog block's solid
/// is loaded once, however many parts place it. Anything not placed is named in the log (REQ-201).
void ImportPlantParts(AppCommandState& st, Dwg_Data* dwg, Dwg_Object* mspace,
                      std::unordered_map<std::string, int>* skipHist) {
  struct CatalogSolids {
    std::vector<brep::Solid> solids;  // block-local, base point at the origin
    std::string refused;              // NoteSkip label when the block's solid could not be read
  };
  std::unordered_map<unsigned long long, CatalogSolids> catalog;
  const auto catalogSolids = [&](unsigned long long blockHandle) -> const CatalogSolids& {
    const auto found = catalog.find(blockHandle);
    if (found != catalog.end())
      return found->second;
    CatalogSolids c;
    Dwg_Object* blk = dwg_resolve_handle(dwg, blockHandle);
    const Dwg_Object_BLOCK_HEADER* hdr =
        (blk != nullptr && blk->tio.object != nullptr) ? blk->tio.object->tio.BLOCK_HEADER : nullptr;
    if (hdr != nullptr) {
      const ray3d::Vec3 base{-hdr->base_pt.x, -hdr->base_pt.y, -hdr->base_pt.z};
      for (Dwg_Object* e = get_first_owned_entity(blk); e != nullptr; e = get_next_owned_entity(blk, e)) {
        if (e->fixedtype != DWG_TYPE__3DSOLID || e->tio.entity == nullptr || e->tio.entity->tio._3DSOLID == nullptr)
          continue;
        brep::Solid s;
        std::string label;
        if (LoadAcisSolid(dwg, e->tio.entity->tio._3DSOLID, &s, &label))
          c.solids.push_back(brep::Translate(s, base));
        else
          c.refused = label;
      }
    }
    if (c.solids.empty() && c.refused.empty())
      c.refused = "catalog block holds no solid";
    return catalog.emplace(blockHandle, std::move(c)).first->second;
  };

  const ray3d::Vec3 docOrigin{st.drawing.worldDocumentOriginX, st.drawing.worldDocumentOriginY, 0.0};
  for (Dwg_Object* e = get_first_owned_entity(mspace); e != nullptr; e = get_next_owned_entity(mspace, e)) {
    const std::string cls = libredwgplant::PlantClassName(dwg, e);
    if (cls.empty() || e->supertype != DWG_SUPERTYPE_ENTITY || e->tio.entity == nullptr)
      continue;
    libredwgplant::Part part;
    std::string why;
    if (!libredwgplant::DecodePart(dwg, e, &part, &why)) {
      NoteSkip(skipHist, (cls + "(" + why + ")").c_str());
      continue;
    }
    const EntityAttributes at = AttrFromEnt(dwg, e->tio.entity);
    const auto keep = [&](brep::Solid&& s) {
      st.drawing.cadSolids.push_back(std::make_shared<const brep::Solid>(std::move(s)));
      st.drawing.cadSolidAttrs.push_back(at);
    };
    if (part.kind == libredwgplant::Part::Kind::Pipe) {
      brep::Solid pipe;
      if (libredwgplant::MakePipe(part, docOrigin, &pipe))
        keep(std::move(pipe));
      else
        NoteSkip(skipHist, (cls + "(pipe solid could not be built)").c_str());
      continue;
    }
    if (part.kind == libredwgplant::Part::Kind::Beam) {
      brep::Solid beam;
      if (libredwgplant::MakeBeam(part, docOrigin, &beam))
        keep(std::move(beam));
      else
        NoteSkip(skipHist, (cls + "(beam solid could not be built)").c_str());
      continue;
    }
    for (const libredwgplant::BlockPlacement& placement : part.blocks) {
      const CatalogSolids& c = catalogSolids(placement.blockHandle);
      if (!c.refused.empty()) {
        NoteSkip(skipHist, (cls + "(catalog part not imported: " + c.refused + ")").c_str());
        continue;
      }
      for (const brep::Solid& local : c.solids) {
        brep::Solid placed;
        if (libredwgplant::PlaceSolid(local, placement, docOrigin, &placed))
          keep(std::move(placed));
        else
          NoteSkip(skipHist, (cls + "(placement is not a rigid rotation)").c_str());
      }
    }
  }
}

[[nodiscard]] bool DwgBlockDefNameIsImportable(std::string_view name) {
  if (name.empty())
    return false;
  if (CadBlockNameIsDynamicAnonymous(name))
    return true;
  if (name[0] == '*')
    return false;
  return name != "GOSURVEY_POINT";
}

[[nodiscard]] std::string BlockHeaderDwgName(const Dwg_Data* dwg, const Dwg_Object* blkHeaderObj) {
  if (blkHeaderObj == nullptr || blkHeaderObj->fixedtype != DWG_TYPE_BLOCK_HEADER ||
      blkHeaderObj->tio.object == nullptr || blkHeaderObj->tio.object->tio.BLOCK_HEADER == nullptr)
    return {};
  return FromT(dwg, blkHeaderObj->tio.object->tio.BLOCK_HEADER->name);
}

static bool ScratchHasBlockGeometry(const AppCommandState& s) {
  return !s.drawing.userLinesFlat.empty() || !s.drawing.userCirclesCxCyZR.empty() || !s.drawing.userArcs.empty() ||
         !s.drawing.userEllipses.empty() || s.drawing.userPolylineOffsets.size() >= 2 || !s.drawing.cadAnnotations.empty() ||
         !s.drawing.cadMeshes.empty() || !s.drawing.cadSolids.empty() || !s.drawing.cadBlockRefs.empty();
}

static void CaptureScratchIntoBlockContent(const AppCommandState& st, CadBlockContent* c) {
  assert(c != nullptr);
  c->userLinesFlat = st.drawing.userLinesFlat;
  c->userLineAttrs = st.drawing.userLineAttrs;
  c->lineVis.assign(st.drawing.userLineAttrs.size(), "");
  c->userCirclesCxCyZR = st.drawing.userCirclesCxCyZR;
  c->userCircleAttrs = st.drawing.userCircleAttrs;
  c->circleVis.assign(st.drawing.userCircleAttrs.size(), "");
  c->userCircleNormals = st.drawing.userCircleNormals;
  EnsureCircleNormals(c->userCircleNormals, st.drawing.circleCount());
  c->userArcs = st.drawing.userArcs;
  c->userArcAttrs = st.drawing.userArcAttrs;
  c->userEllipses = st.drawing.userEllipses;
  c->userEllAttrs = st.drawing.userEllAttrs;
  c->userPolylineOffsets = st.drawing.userPolylineOffsets;
  c->userPolylineVerts = st.drawing.userPolylineVerts;
  c->userPolylineVertsBulge = st.drawing.userPolylineVertsBulge;
  c->userPolylineClosed = st.drawing.userPolylineClosed;
  c->userPolylineAttrs = st.drawing.userPolylineAttrs;
  c->cadAnnotations = st.drawing.cadAnnotations;
  c->cadAnnotationAttrs = st.drawing.cadAnnotationAttrs;
  c->cadMeshes = st.drawing.cadMeshes;
  c->cadMeshAttrs = st.drawing.cadMeshAttrs;
  c->cadSolids = st.drawing.cadSolids;
  c->cadSolidAttrs = st.drawing.cadSolidAttrs;
  for (size_t refIndex = 0; refIndex < st.drawing.cadBlockRefs.size(); ++refIndex) {
    const CadBlockRef& r = st.drawing.cadBlockRefs[refIndex];
    CadBlockNested n;
    n.defName = r.defName;
    n.xf = r.xf;
    if (refIndex < st.drawing.cadBlockRefAttrs.size())
      n.attrs = st.drawing.cadBlockRefAttrs[refIndex];
    c->nested.push_back(std::move(n));
  }
}

void ImportAttdefIntoDefinition(Dwg_Data* dwg, const Dwg_Entity_ATTDEF* ad, CadBlockDefinition& def,
                                double originX, double originY, double modelUnitsPerPlottedInch) {
  if (ad == nullptr)
    return;
  CadBlockAttrDef d;
  d.tag = FromT(dwg, ad->tag);
  if (d.tag.empty())
    return;
  d.prompt = FromT(dwg, ad->prompt);
  d.defaultValue = FromT(dwg, ad->default_value);
  d.localX = static_cast<float>(ad->ins_pt.x - originX);
  d.localY = static_cast<float>(ad->ins_pt.y - originY);
  d.localZ = static_cast<float>(ad->elevation);
  // Plotted inches, as a TEXT's height (issue #1732).
  d.height = ad->height > 0.0 ? static_cast<float>(ad->height / std::max(modelUnitsPerPlottedInch, 1e-6)) : 0.125f;
  d.rotationRad = static_cast<float>(ad->rotation);
  d.invisible = (ad->flags & 1) != 0;
  d.constant = (ad->flags & 2) != 0;
  if (ad->parent != nullptr) {
    d.attrs = AttrFromEnt(dwg, ad->parent);
    d.attrs.id = 0;
  }
  d.fontFamily = ImportTextStyleFontFamily(dwg, ad->style);
  def.attrDefs.push_back(std::move(d));
}

bool EnsureDwgBlockDefinitionImported(AppCommandState& st, Dwg_Data* dwg, Dwg_Object* blkHeaderObj,
                                      std::unordered_map<std::string, int>* skipHist,
                                      int* degenerateExtrusions,
                                      const LegacyLeaderScaleContext& scaleContext) {
  const std::string name = BlockHeaderDwgName(dwg, blkHeaderObj);
  if (!DwgBlockDefNameIsImportable(name))
    return false;
  if (CadBlockFindDef(st.drawing.blockDefs, name) >= 0)
    return true;
  if (blkHeaderObj->tio.object == nullptr || blkHeaderObj->tio.object->tio.BLOCK_HEADER == nullptr)
    return false;
  const Dwg_Object_BLOCK_HEADER* hdr = blkHeaderObj->tio.object->tio.BLOCK_HEADER;

  AppCommandState scratch;
  // A definition's coordinates are local to its base, independent of the survey origin.
  // Subtract that base in double before storing any float geometry or attribute positions.
  scratch.drawing.worldDocumentOriginX = hdr->base_pt.x;
  scratch.drawing.worldDocumentOriginY = hdr->base_pt.y;
  scratch.drawing.modelUnitsPerPlottedInch = st.drawing.modelUnitsPerPlottedInch;
  const Xf2 id{};
  for (Dwg_Object* e = get_first_owned_entity(blkHeaderObj); e != nullptr;
       e = get_next_owned_entity(blkHeaderObj, e)) {
    if (e->fixedtype == DWG_TYPE_ATTDEF && e->tio.entity != nullptr && e->tio.entity->tio.ATTDEF != nullptr)
      continue;  // collected below
    ImportObject(scratch, dwg, e, id, 1, skipHist, degenerateExtrusions, &st, scaleContext);
  }
  if (!ScratchHasBlockGeometry(scratch))
    return false;

  CadBlockDefinition def;
  def.name = name;
  def.dynamicAnonymous = CadBlockNameIsDynamicAnonymous(name);
  def.baseX = 0.f;
  def.baseY = 0.f;
  def.baseZ = static_cast<float>(hdr->base_pt.z);
  for (Dwg_Object* e = get_first_owned_entity(blkHeaderObj); e != nullptr;
       e = get_next_owned_entity(blkHeaderObj, e)) {
    if (e->fixedtype == DWG_TYPE_ATTDEF && e->tio.entity != nullptr && e->tio.entity->tio.ATTDEF != nullptr)
      ImportAttdefIntoDefinition(dwg, e->tio.entity->tio.ATTDEF, def, hdr->base_pt.x, hdr->base_pt.y,
                                 static_cast<double>(st.drawing.modelUnitsPerPlottedInch));
  }
  CaptureScratchIntoBlockContent(scratch, &def.content);
  CadBlockBakeBasePoint(&def);
  ImportDynamicBlockDefinitionFromDwg(dwg, blkHeaderObj, def);
  st.drawing.blockDefs.push_back(std::move(def));
  return true;
}

inline constexpr const char* kGosurveyAnnotativeBlockEed = "annotative";
inline constexpr const char* kGosurveyAnnoVisScalesEed = "annoVisScales";
inline constexpr const char* kAcadAnnotativeDataEed = "AnnotativeData";
inline constexpr const char* kGosurveyCannoscaleEedTag = "CANNOSCALE";

[[nodiscard]] std::string JoinAnnotativeVisibleScaleNames(const std::vector<std::string>& names) {
  std::string out;
  for (const std::string& n : names) {
    if (n.empty())
      continue;
    if (!out.empty())
      out += ',';
    out += n;
  }
  return out;
}

void SplitAnnotativeVisibleScaleNames(const std::string& csv, std::vector<std::string>* out) {
  if (out == nullptr)
    return;
  out->clear();
  size_t i = 0;
  while (i < csv.size()) {
    const size_t j = csv.find(',', i);
    const size_t end = j == std::string::npos ? csv.size() : j;
    std::string tok = csv.substr(i, end - i);
    while (!tok.empty() && (tok.front() == ' ' || tok.front() == '\t'))
      tok.erase(tok.begin());
    while (!tok.empty() && (tok.back() == ' ' || tok.back() == '\t'))
      tok.pop_back();
    if (!tok.empty())
      out->push_back(std::move(tok));
    if (j == std::string::npos)
      break;
    i = j + 1;
  }
}

[[nodiscard]] bool GosurveyEedCode0String(const Dwg_Eed_Data* data, std::string* out) {
  if (out == nullptr || data == nullptr || data->code != 0)
    return false;
  if (data->u.eed_0.is_tu != 0) {
    *out = libredwgcad_detail::DecodeDwgString(data->u.eed_0.string, true);
    return !out->empty();
  }
  const unsigned short len = data->u.eed_0.length;
  if (len == 0)
    return false;
  out->assign(reinterpret_cast<const char*>(data->u.eed_0.string), len);
  return true;
}

void ImportAnnotativeVisibilityFromEntityEed(const Dwg_Object_Entity* ent, std::vector<std::string>* out) {
  if (out == nullptr || ent == nullptr || ent->eed == nullptr || ent->num_eed == 0)
    return;
  std::vector<std::string> strings;
  strings.reserve(static_cast<size_t>(ent->num_eed));
  for (BITCODE_BL i = 0; i < ent->num_eed; ++i) {
    std::string s;
    if (GosurveyEedCode0String(ent->eed[i].data, &s))
      strings.push_back(std::move(s));
  }
  for (size_t i = 0; i + 1 < strings.size(); ++i) {
    if (strings[i] != kGosurveyAnnoVisScalesEed)
      continue;
    SplitAnnotativeVisibleScaleNames(strings[i + 1], out);
    return;
  }
}

[[nodiscard]] bool GosurveyEedMarksAnnotative(const Dwg_Object_Entity* ent) {
  if (ent == nullptr || ent->eed == nullptr || ent->num_eed == 0)
    return false;
  for (BITCODE_BL i = 0; i < ent->num_eed; ++i) {
    std::string s;
    if (!GosurveyEedCode0String(ent->eed[i].data, &s))
      continue;
    if (s == kGosurveyAnnotativeBlockEed)
      return true;
  }
  return false;
}

[[nodiscard]] bool EntityEedHasAppidHandle(const Dwg_Object_Entity* ent, BITCODE_RLL appidAbsRef) {
  if (ent == nullptr || ent->eed == nullptr || ent->num_eed == 0 || appidAbsRef == 0)
    return false;
  for (BITCODE_BL i = 0; i < ent->num_eed; ++i) {
    if (ent->eed[i].handle.value == appidAbsRef)
      return true;
  }
  return false;
}

[[nodiscard]] bool AcadAnnotativeEedMarksAnnotative(const Dwg_Data* dwg, const Dwg_Object_Entity* ent) {
  if (ent == nullptr || ent->eed == nullptr || ent->num_eed == 0)
    return false;
  BITCODE_RLL acadAppRef = 0;
  if (dwg != nullptr) {
    const BITCODE_H appid = dwg_find_tablehandle(const_cast<Dwg_Data*>(dwg), "AcadAnnotative", "APPID");
    if (appid != nullptr)
      acadAppRef = appid->absolute_ref;
  }
  for (BITCODE_BL i = 0; i < ent->num_eed; ++i) {
    std::string s;
    if (!GosurveyEedCode0String(ent->eed[i].data, &s))
      continue;
    if (s != kAcadAnnotativeDataEed)
      continue;
    if (acadAppRef == 0 || ent->eed[i].handle.value == acadAppRef) {
      unsigned flags = 0;
      for (BITCODE_BL j = i + 1; j < ent->num_eed; ++j) {
        const auto* value = ent->eed[j].data;
        if (!value) continue;
        if (value->code == 0) break;
        if (value->code == 70 && ++flags == 2) return value->u.eed_70.rs != 0;
      }
    }
  }
  return false;
}

[[nodiscard]] bool ImportEedMarksAnnotative(const Dwg_Data* dwg, const Dwg_Object_Entity* ent) {
  return GosurveyEedMarksAnnotative(ent) || AcadAnnotativeEedMarksAnnotative(dwg, ent);
}

bool ObjectStyleIsAnnotative(const Dwg_Data* dwg, const Dwg_Object_Object* object) {
  if (!object) return false;
  Dwg_Object_Entity view{};
  view.num_eed = object->num_eed;
  view.eed = object->eed;
  return AcadAnnotativeEedMarksAnnotative(dwg, &view);
}

[[nodiscard]] bool GosurveyEedMarksAnnotativeBlockInsert(const Dwg_Object_Entity* ent) {
  return GosurveyEedMarksAnnotative(ent);
}

[[nodiscard]] static std::uint64_t DwgObjectHandleValue(const Dwg_Object* o) {
  return o != nullptr ? o->handle.value : 0u;
}

[[nodiscard]] static bool DwgBlockHeaderHasDynamicPurgePreventer(const Dwg_Data* dwg,
                                                                 const Dwg_Object* blkHeaderObj) {
  if (dwg == nullptr || blkHeaderObj == nullptr)
    return false;
  const std::uint64_t target = DwgObjectHandleValue(blkHeaderObj);
  if (target == 0u)
    return false;
  for (BITCODE_BL i = 0; i < dwg->num_objects; ++i) {
    const Dwg_Object* o = &dwg->object[i];
    if (o->fixedtype != DWG_TYPE_DYNAMICBLOCKPURGEPREVENTER || o->tio.object == nullptr ||
        o->tio.object->tio.DYNAMICBLOCKPURGEPREVENTER == nullptr)
      continue;
    const Dwg_Object_DYNAMICBLOCKPURGEPREVENTER* pp = o->tio.object->tio.DYNAMICBLOCKPURGEPREVENTER;
    if (pp->block == nullptr)
      continue;
    Dwg_Object* linked = dwg_resolve_handle_silent(const_cast<Dwg_Data*>(dwg), pp->block->absolute_ref);
    if (linked != nullptr && DwgObjectHandleValue(linked) == target)
      return true;
  }
  return false;
}

[[nodiscard]] static bool DwgInsertReferencesForeignDynamicDefinition(const Dwg_Data* dwg, const Dwg_Object* blkHeaderObj) {
  if (blkHeaderObj == nullptr)
    return false;
  const std::string name = BlockHeaderDwgName(dwg, blkHeaderObj);
  if (name.empty() || CadBlockNameIsDynamicAnonymous(name))
    return false;
  return DwgBlockHeaderHasDynamicPurgePreventer(dwg, blkHeaderObj);
}

[[nodiscard]] static std::string DwgUniqueDynamicCanonicalBlockName(const Dwg_Data* dwg) {
  if (dwg == nullptr)
    return {};
  std::vector<std::string> names;
  for (BITCODE_BL i = 0; i < dwg->num_objects; ++i) {
    const Dwg_Object* o = &dwg->object[i];
    if (o->fixedtype != DWG_TYPE_DYNAMICBLOCKPURGEPREVENTER || o->tio.object == nullptr ||
        o->tio.object->tio.DYNAMICBLOCKPURGEPREVENTER == nullptr)
      continue;
    const Dwg_Object_DYNAMICBLOCKPURGEPREVENTER* pp = o->tio.object->tio.DYNAMICBLOCKPURGEPREVENTER;
    if (pp->block == nullptr)
      continue;
    Dwg_Object* linked = dwg_resolve_handle_silent(const_cast<Dwg_Data*>(dwg), pp->block->absolute_ref);
    if (linked == nullptr)
      continue;
    const std::string name = BlockHeaderDwgName(dwg, linked);
    if (name.empty() || CadBlockNameIsDynamicAnonymous(name))
      continue;
    bool dup = false;
    for (const std::string& have : names) {
      if (CadBlockEqCi(have, name)) {
        dup = true;
        break;
      }
    }
    if (!dup)
      names.push_back(name);
  }
  if (names.size() == 1)
    return names[0];
  return {};
}

void CollectInsertAttributes(Dwg_Data* dwg, const Dwg_Entity_INSERT* ins, double modelUnitsPerPlottedInch,
                             std::vector<CadBlockAttrValue>& out) {
  if (ins == nullptr || ins->attribs == nullptr || ins->num_owned == 0)
    return;
  for (BITCODE_BL i = 0; i < ins->num_owned; ++i) {
    if (ins->attribs[i] == nullptr)
      continue;
    Dwg_Object* ao = dwg_resolve_handle_silent(const_cast<Dwg_Data*>(dwg), ins->attribs[i]->absolute_ref);
    if (ao == nullptr || ao->fixedtype != DWG_TYPE_ATTRIB || ao->tio.entity == nullptr ||
        ao->tio.entity->tio.ATTRIB == nullptr)
      continue;
    const Dwg_Entity_ATTRIB* at = ao->tio.entity->tio.ATTRIB;
    const std::string tag = FromT(dwg, at->tag);
    if (tag.empty())
      continue;
    CadBlockAttrValue value;
    value.tag = tag;
    value.value = FromT(dwg, at->text_value);
    // Its own place, against the insert as it is read: in the file's coordinates, in plan.
    CadBlockXform xf;
    xf.x = ins->ins_pt.x;
    xf.y = ins->ins_pt.y;
    xf.z = ins->ins_pt.z;
    xf.sx = ins->scale.x != 0.0 ? static_cast<float>(ins->scale.x) : 1.f;
    xf.sy = ins->scale.y != 0.0 ? static_cast<float>(ins->scale.y) : 1.f;
    xf.sz = ins->scale.z != 0.0 ? static_cast<float>(ins->scale.z) : 1.f;
    xf.rotZ = ins->rotation;
    value.ownLook = true;
    value.invisible = (at->flags & 1) != 0;
    value.attrs = AttrFromEnt(dwg, ao->tio.entity);
    value.attrs.id = 0;
    value.fontFamily = ImportTextStyleFontFamily(dwg, at->style);
    // An insert flipped or tilted by its extrusion is not read in that plane yet, so its attributes stay with it.
    if (IsFlatNormal(static_cast<float>(ins->extrusion.x), static_cast<float>(ins->extrusion.y), static_cast<float>(ins->extrusion.z)))
      CadBlockAttrPlace(&value, xf, {at->ins_pt.x, at->ins_pt.y, at->elevation},
                      {at->extrusion.x, at->extrusion.y, at->extrusion.z}, at->rotation, at->height,
                        modelUnitsPerPlottedInch);
    out.push_back(std::move(value));
  }
}

static bool ImportNamedInsertAsBlockRef(AppCommandState& st, Dwg_Data* dwg, Dwg_Object_Entity* ent,
                                        const EntityAttributes& at,
                                        std::unordered_map<std::string, int>* skipHist, int* degenerateExtrusions,
                                        double originSubtractX, double originSubtractY,
                                        std::vector<CadBlockRef>& outRefs, std::vector<EntityAttributes>& outAttrs,
                                        AppCommandState* blockDefCatalog,
                                        const LegacyLeaderScaleContext& scaleContext) {
  if (ent == nullptr || ent->tio.INSERT == nullptr)
    return false;
  const Dwg_Entity_INSERT* ins = ent->tio.INSERT;
  if (ins->block_header == nullptr)
    return false;
  Dwg_Object* blk = dwg_resolve_handle_silent(dwg, ins->block_header->absolute_ref);
  if (blk == nullptr)
    return false;
  const std::string name = BlockHeaderDwgName(dwg, blk);
  if (!DwgBlockDefNameIsImportable(name))
    return false;
  AppCommandState& catalog = blockDefCatalog != nullptr ? *blockDefCatalog : st;
  if (!EnsureDwgBlockDefinitionImported(catalog, dwg, blk, skipHist, degenerateExtrusions, scaleContext))
    return false;
  if (CadBlockFindDef(catalog.drawing.blockDefs, name) < 0)
    return false;

  CadBlockRef ref;
  ref.defName = name;
  if (CadBlockNameIsDynamicAnonymous(name))
    ref.dynamicCanonicalName = DwgUniqueDynamicCanonicalBlockName(dwg);
  ref.xf.x = ins->ins_pt.x - originSubtractX;
  ref.xf.y = ins->ins_pt.y - originSubtractY;
  ref.xf.z = ins->ins_pt.z;
  ref.xf.sx = ins->scale.x != 0.0 ? static_cast<float>(ins->scale.x) : 1.f;
  ref.xf.sy = ins->scale.y != 0.0 ? static_cast<float>(ins->scale.y) : 1.f;
  ref.xf.sz = ins->scale.z != 0.0 ? static_cast<float>(ins->scale.z) : 1.f;
  ref.xf.rotZ = ins->rotation;
  ref.annotative = ImportEedMarksAnnotative(dwg, ent);
  ImportAnnotativeVisibilityFromEntityEed(ent, &ref.annotativeVisibleScaleNames);
  CollectInsertAttributes(dwg, ins, static_cast<double>(catalog.drawing.modelUnitsPerPlottedInch), ref.attributes);
  if (!CadBlockNameIsDynamicAnonymous(name)) {
    const int di = CadBlockFindDef(catalog.drawing.blockDefs, name);
    if (di >= 0) {
      const CadBlockDefinition& bdef = catalog.drawing.blockDefs[static_cast<size_t>(di)];
      if (!bdef.parameters.empty() && ref.paramState.empty())
        ref.paramState = bdef.parameters;
    }
  }
  outRefs.push_back(std::move(ref));
  outAttrs.push_back(at);
  return true;
}

static bool ImportNestedInsertAsBlockRef(AppCommandState& st, Dwg_Data* dwg, Dwg_Object_Entity* ent, const Xf2& xf,
                                         std::unordered_map<std::string, int>* skipHist, int* degenerateExtrusions,
                                         AppCommandState* blockDefCatalog,
                                         const LegacyLeaderScaleContext& scaleContext) {
  if (ent == nullptr || ent->tio.INSERT == nullptr)
    return false;
  const Dwg_Entity_INSERT* ins = ent->tio.INSERT;
  if (ins->block_header == nullptr)
    return false;
  Dwg_Object* blk = dwg_resolve_handle_silent(dwg, ins->block_header->absolute_ref);
  if (blk == nullptr)
    return false;
  const std::string name = BlockHeaderDwgName(dwg, blk);
  if (!DwgBlockDefNameIsImportable(name))
    return false;
  AppCommandState& catalog = blockDefCatalog != nullptr ? *blockDefCatalog : st;
  if (!EnsureDwgBlockDefinitionImported(catalog, dwg, blk, skipHist, degenerateExtrusions, scaleContext))
    return false;
  if (CadBlockFindDef(catalog.drawing.blockDefs, name) < 0)
    return false;

  double wx = 0.0;
  double wy = 0.0;
  xf.apply(ins->ins_pt.x, ins->ins_pt.y, &wx, &wy);
  const double insSx = ins->scale.x != 0.0 ? ins->scale.x : 1.0;
  const double insSy = ins->scale.y != 0.0 ? ins->scale.y : 1.0;
  const double insSz = ins->scale.z != 0.0 ? ins->scale.z : 1.0;
  CadBlockRef ref;
  ref.defName = name;
  ref.xf.x = wx - st.drawing.worldDocumentOriginX;
  ref.xf.y = wy - st.drawing.worldDocumentOriginY;
  ref.xf.z = ins->ins_pt.z;
  ref.xf.sx = static_cast<float>(insSx * xf.sx);
  ref.xf.sy = static_cast<float>(insSy * xf.sy);
  ref.xf.sz = static_cast<float>(insSz);
  ref.xf.rotZ = ins->rotation + xf.ang;
  ref.annotative = ImportEedMarksAnnotative(dwg, ent);
  ImportAnnotativeVisibilityFromEntityEed(ent, &ref.annotativeVisibleScaleNames);
  CollectInsertAttributes(dwg, ins, static_cast<double>(catalog.drawing.modelUnitsPerPlottedInch), ref.attributes);
  if (!CadBlockNameIsDynamicAnonymous(name)) {
    const int di = CadBlockFindDef(catalog.drawing.blockDefs, name);
    if (di >= 0) {
      const CadBlockDefinition& bdef = catalog.drawing.blockDefs[static_cast<size_t>(di)];
      if (!bdef.parameters.empty() && ref.paramState.empty())
        ref.paramState = bdef.parameters;
    }
  }
  st.drawing.cadBlockRefs.push_back(std::move(ref));
  st.drawing.cadBlockRefAttrs.push_back(EntityAttributes{});
  return true;
}

bool TryImportInsertAsBlockRef(AppCommandState& st, Dwg_Data* dwg, Dwg_Object_Entity* ent, int depth,
                               const EntityAttributes& at, std::unordered_map<std::string, int>* skipHist,
                               int* degenerateExtrusions,
                               const LegacyLeaderScaleContext& scaleContext) {
  if (depth != 0)
    return false;
  return ImportNamedInsertAsBlockRef(st, dwg, ent, at, skipHist, degenerateExtrusions, st.drawing.worldDocumentOriginX,
                                     st.drawing.worldDocumentOriginY, st.drawing.cadBlockRefs, st.drawing.cadBlockRefAttrs, nullptr,
                                     scaleContext);
}

void ExplodeInsert(AppCommandState& st, Dwg_Data* dwg, Dwg_Object_Entity* ent, int depth,
                   std::unordered_map<std::string, int>* skipHist, int* degenerateExtrusions,
                   AppCommandState* blockDefCatalog, const LegacyLeaderScaleContext& scaleContext) {
  if (depth > 8 || ent == nullptr || ent->tio.INSERT == nullptr)
    return;
  const Dwg_Entity_INSERT* ins = ent->tio.INSERT;
  if (ins->block_header == nullptr)
    return;
  Dwg_Object* blk = dwg_resolve_handle_silent(dwg, ins->block_header->absolute_ref);
  if (blk == nullptr)
    return;
  Xf2 child = {};
  child.ox = ins->ins_pt.x;
  child.oy = ins->ins_pt.y;
  child.ang = ins->rotation;
  child.sx = ins->scale.x != 0.0 ? ins->scale.x : 1.0;
  child.sy = ins->scale.y != 0.0 ? ins->scale.y : 1.0;
  for (Dwg_Object* e = get_first_owned_entity(blk); e != nullptr; e = get_next_owned_entity(blk, e))
    ImportObject(st, dwg, e, child, depth + 1, skipHist, degenerateExtrusions, blockDefCatalog,
                 scaleContext);
}

// REQ-366, issue #607: imports a DIMENSION's anonymous "*D" block content as plain entities —
// same fallback an unsupported DIMENSION subtype (Radius/Diameter/Ordinate/2-line Angular) takes.
// Unlike ExplodeInsert, there is no INSERT transform to apply: AutoCAD bakes an anonymous
// dimension block's content at the dimension's actual WCS location (see WriteDimAnonymousBlock's
// comment on the save side), so the block's own entities are imported with the identity transform.
void ExplodeDimensionBlock(AppCommandState& st, Dwg_Data* dwg, const Dwg_DIMENSION_common* common, int depth,
                           std::unordered_map<std::string, int>* skipHist, int* degenerateExtrusions,
                           const LegacyLeaderScaleContext& scaleContext) {
  if (depth > 8 || common == nullptr || common->block == nullptr)
    return;
  Dwg_Object* blk = dwg_resolve_handle_silent(dwg, common->block->absolute_ref);
  if (blk == nullptr)
    return;
  const Xf2 identity{};
  for (Dwg_Object* e = get_first_owned_entity(blk); e != nullptr; e = get_next_owned_entity(blk, e))
    ImportObject(st, dwg, e, identity, depth + 1, skipHist, degenerateExtrusions, nullptr,
                 scaleContext);
}

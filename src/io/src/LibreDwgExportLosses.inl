// REQ-170 / REQ-201, issue #614: what DWG save actually drops or degrades, computed from the
// drawing instead of a fixed list — so the "Export DWG" warning and the save log cannot disagree
// with each other or with what FillFromState above actually writes, and a line disappears here the
// moment the entity class it names gets a real writer.
std::vector<DwgExportLoss> ComputeDwgExportLossesImpl(const AppCommandState& st) {
  std::vector<DwgExportLoss> out;
  auto add = [&](const char* label, size_t n) {
    if (n > 0)
      out.push_back(DwgExportLoss{label, static_cast<int>(n)});
  };

  // Entity classes with no DWG writer at all (silent today — nothing in FillFromState touches
  // these vectors). Survey points (REQ-365, #605), feature lines (REQ-057, #603) and block
  // references (REQ-107, #606) are written, so none of the three is here.
  add("table(s)", dwg_table_export::CountSkippedTables(st));
  add("pipe run(s)", dwg_solid_export::CountSkippedPipeRuns(st));
  // Issue #1788: Civil 3D content of the opened drawing that no DWG writer keeps.
  for (const auto& [className, count] : st.drawing.sourceDrawing.civilEntities)
    add(("Civil 3D " + className + " object(s) (not kept; at most their drawn geometry is saved)").c_str(),
        static_cast<size_t>(count));
  add("AutoCAD table(s) in the R2010+ format (GoSurvey cannot read them; not saved)",
      static_cast<size_t>(st.drawing.sourceDrawing.unreadTables));
  add("other Civil 3D object(s) (styles and settings; not kept)",
      static_cast<size_t>(st.drawing.sourceDrawing.civilObjects));
  // REQ-366, issue #607: dimensions now write as real DIMSTYLE/DIMENSION_* objects (see
  // FillFromState) — "dimension(s)" removed from this loss list the same way #631 removed "block
  // reference(s)" once blocks got a real writer.

  // Entity classes GoSurvey already refuses on principle (ADR-042/045/026) — counted and logged,
  // now also surfaced in the pre-export warning so the user sees them before committing to it.
  add("mesh(es)", dwg_mesh_export::CountSkippedMeshes(st));
  add("point cloud(s)", dwg_pointcloud_export::CountSkippedPointClouds(st));
  add("TIN surface(s)", dwg_mesh_export::CountSkippedSurfaces(st));
  add("solid(s)", dwg_solid_export::CountSkippedSolids(st));

  // Degradations: the entity IS written, but a property on it is not.
  const std::vector<EntityAttributes>* attrSets[] = {&st.drawing.userLineAttrs, &st.drawing.userCircleAttrs,
                                                      &st.drawing.userArcAttrs,  &st.drawing.userPolylineAttrs,
                                                      &st.drawing.cadAnnotationAttrs, &st.drawing.userEllAttrs,
                                                      &st.drawing.cadFilledRegionAttrs};
  const bool r2004Write = DwgSaveVersionUsesR2004Features(st.dwgExportVersion);
  size_t nColorRounded = 0, nTransparency = 0;
  auto countRoundedRgb = [&](const std::string& colorStr) {
    if (r2004Write)
      return;
    uint32_t rgb = 0;
    if (!DxfColorStringToRgbPacked(colorStr, &rgb))
      return;
    const int aci = DxfNearestAciFromRgbPacked(rgb);
    if ((DxfRgbPackedFromAci(aci) & 0xFFFFFFu) != (rgb & 0xFFFFFFu))
      ++nColorRounded;
  };
  auto countTransparencyLoss = [&](const EntityAttributes& a, const CadLayerRow* layer) {
    if (r2004Write)
      return;
    if (EffectiveEntityTransparency01(a, layer) > 1.e-5f)
      ++nTransparency;
  };
  for (const std::vector<EntityAttributes>* v : attrSets) {
    for (const EntityAttributes& a : *v) {
      countRoundedRgb(a.color);
      countTransparencyLoss(a, FindDrawingLayerRowCi(st, a.layer.empty() ? std::string("0") : a.layer));
    }
  }
  for (const CadLayerRow& row : st.drawing.drawingLayerTable)
    countRoundedRgb(row.color);
  add("colour(s) (rounded to the nearest AutoCAD index colour)", nColorRounded);
  add("object(s) with transparency (not written)", nTransparency);

  size_t nRotatedText = 0;
  for (const CadAnnotation& a : st.drawing.cadAnnotations)
    if ((a.kind == CadAnnotation::Kind::Text || a.kind == CadAnnotation::Kind::Mtext) &&
        std::fabs(a.rotationRad) > 1e-6f)
      ++nRotatedText;
  add("rotated text/mtext label(s) (rotation not written)", nRotatedText);

  const bool nativeMl = LibreDwgVersionFromExport(st.dwgExportVersion) >= R_2010;
  if (!nativeMl) {
    size_t nMlExtraBranches = 0;
    for (const CadMultileader& ml : st.drawing.cadMultileaders)
      nMlExtraBranches += ml.extraLeaderPaths.size();
    add("multileader extra branch(es) (R2000/R2004 export keeps primary branch only)", nMlExtraBranches);
  }

  if (!r2004Write) {
    size_t nDynBlock = 0;
    for (const CadBlockDefinition& d : st.drawing.blockDefs) {
      if (CadBlockDefinitionNeedsDynamicDwgExport(d))
        ++nDynBlock;
    }
    add("block definition(s) with dynamic parameters (ACAD evaluation graph requires R2004+)", nDynBlock);
  } else {
    const CadBlockDynamicExportLossCounts dyn = ComputeCadBlockDynamicExportLossCounts(st);
    add("block definition(s) with visibility dynamic parameters (not written to DWG yet)", dyn.visibilityBlockDefs);
    add("dynamic block parameter(s) with no R2004+ DWG encoder yet", dyn.unsupportedParameters);
    add("extra linear dynamic parameter(s) (only one linear/stretch chain is written per block)", dyn.extraLinearParameters);
    add("block insert(s) with conflicting dynamic parameter values (block definition default written)",
        dyn.insertParamConflicts);
    add("dynamic stretch action(s) without entity associations (AutoCAD may not stretch geometry)",
        dyn.stretchWithoutEntityLinks);
  }

  // REQ-057, issue #603: a varying-Z polyline now writes as POLYLINE_3D (real per-vertex Z), but
  // POLYLINE_3D has no bulge — a run that is BOTH 3D and curved still degrades to straight
  // segments between its vertices.
  size_t nFlattenedCurves = 0;
  for (size_t i = 0; i + 1 < st.drawing.userPolylineOffsets.size(); ++i) {
    const int a = st.drawing.userPolylineOffsets[i];
    const int b = st.drawing.userPolylineOffsets[i + 1];
    if (b - a < 2)
      continue;
    const float z0 = st.drawing.vertex(a).z;
    bool is3d = false, anyBulge = false;
    for (int vi = a; vi < b; ++vi) {
      if (vi > a && std::fabs(st.drawing.vertex(vi).z - z0) > 1e-4f)
        is3d = true;
      if (static_cast<size_t>(vi) < st.drawing.userPolylineVertsBulge.size() &&
          st.drawing.userPolylineVertsBulge[static_cast<size_t>(vi)] != 0.f)
        anyBulge = true;
    }
    if (is3d && anyBulge)
      ++nFlattenedCurves;
  }
  add("3D polyline curve(s) (straightened between vertices; POLYLINE_3D has no bulge)",
      nFlattenedCurves);

  const int nMatAppearance = DwgExportCountMaterialAppearanceLosses(st);
  if (nMatAppearance > 0) {
    const bool r2007MaterialExport =
        LibreDwgVersionFromExport(st.dwgExportVersion) >= R_2007;
    if (r2007MaterialExport) {
      add("solid(s) with MATERIAL appearance (entity material not written on 3DSOLID yet)",
          static_cast<size_t>(nMatAppearance));
    } else {
      add("object(s) with MATERIAL appearance (native MATERIAL requires R2010+ DWG export)",
          static_cast<size_t>(nMatAppearance));
    }
  }

  const DwgAnnotContextExportLossCounts annotCtxLoss = DwgExportAnnotContextLossCounts(st);
  if (annotCtxLoss.annotativeWithoutContext > 0) {
    add("annotative object(s) (per-scale annotation context requires R2010+ DWG export)",
        annotCtxLoss.annotativeWithoutContext);
  }
  if (annotCtxLoss.hatchSimplifiedContext > 0) {
    add("annotative hatch(es) (scale-only context; hatch view/geometry context not encoded)",
        annotCtxLoss.hatchSimplifiedContext);
  }

  const int lightSunLoss = DwgExportCountLightSunLosses(st);
  if (lightSunLoss > 0) {
    add("LIGHT/SUN/LIGHTLIST presentation object(s) (native lights require R2010+ DWG export)",
        static_cast<size_t>(lightSunLoss));
  }

  return out;
}

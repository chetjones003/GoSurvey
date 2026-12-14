bool ExportDxfFile_Impl(const AppCommandState& st, const char* pathUtf8, std::vector<std::string>& log) {
  if (!pathUtf8 || pathUtf8[0] == '\0') {
    log.push_back("DXF export — no path.");
    return false;
  }
  std::unordered_map<std::string, uint32_t> layerRgbHint;
  BuildExportLayerRgbHint(st, &layerRgbHint);

  // Emit only block definitions reachable from a model, paper, or nested INSERT.
  std::vector<size_t> dxfBlockDefIndices;
  std::unordered_set<std::string> dxfBlockDefNames;
  std::vector<std::unordered_set<std::string>> nestedBlockNamesByDefinition(st.drawing.blockDefs.size());
  size_t missingNestedBlockRefs = 0;
  size_t cyclicNestedBlockRefs = 0;
  size_t limitedNestedBlockRefs = 0;
  size_t invalidNestedBlockRefs = 0;
  auto findBlockDef = [&](const std::string& name) -> size_t {
    for (size_t i = 0; i < st.drawing.blockDefs.size(); ++i)
      if (EqCiStr(Trim(st.drawing.blockDefs[i].name), Trim(name)))
        return i;
    return st.drawing.blockDefs.size();
  };
  auto blockNameKey = [](std::string name) {
    name = Trim(std::move(name));
    std::transform(name.begin(), name.end(), name.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return name;
  };
  // Include reachable definitions once, while retaining only nested edges that do not create a
  // recursive BLOCK cycle. A cycle would make CAD renderers recurse indefinitely or report an
  // invalid circular reference, so omit the offending edge and report it below.
  std::unordered_set<std::string> activeBlockDefKeys;
  std::function<void(size_t, size_t)> includeBlockDef = [&](size_t index, size_t depth) {
    const std::string key = blockNameKey(st.drawing.blockDefs[index].name);
    if (!dxfBlockDefNames.insert(key).second)
      return;
    dxfBlockDefIndices.push_back(index);
    activeBlockDefKeys.insert(key);
    for (const CadBlockNested& nested : st.drawing.blockDefs[index].content.nested) {
      const size_t childIndex = findBlockDef(nested.defName);
      if (nested.defName.empty() || childIndex == st.drawing.blockDefs.size()) {
        ++missingNestedBlockRefs;
        continue;
      }
      if (!DxfBlockXformIsFinite(nested.xf)) {
        ++invalidNestedBlockRefs;
        continue;
      }
      const std::string childKey = blockNameKey(st.drawing.blockDefs[childIndex].name);
      if (activeBlockDefKeys.find(childKey) != activeBlockDefKeys.end()) {
        ++cyclicNestedBlockRefs;
        continue;
      }
      if (depth >= 16) {
        ++limitedNestedBlockRefs;
        continue;
      }
      nestedBlockNamesByDefinition[index].insert(st.drawing.blockDefs[childIndex].name);
      includeBlockDef(childIndex, depth + 1);
    }
    activeBlockDefKeys.erase(key);
  };
  for (const CadBlockRef& ref : st.drawing.cadBlockRefs) {
    const size_t index = findBlockDef(ref.defName);
    if (index != st.drawing.blockDefs.size())
      includeBlockDef(index, 0);
  }
  for (const PaperLayout& layout : st.drawing.paperLayouts)
    for (const CadBlockRef& ref : layout.paperBlockRefs) {
      const size_t index = findBlockDef(ref.defName);
      if (index != st.drawing.blockDefs.size())
        includeBlockDef(index, 0);
    }

  std::unordered_set<std::string> layerNames;
  auto addLayerName = [&](const std::string& raw) {
    layerNames.insert(raw.empty() ? std::string("0") : raw);
  };
  for (size_t i = 0; i < st.drawing.userLineAttrs.size(); ++i)
    addLayerName(st.drawing.userLineAttrs[i].layer);
  for (size_t i = 0; i < st.drawing.userCircleAttrs.size(); ++i)
    addLayerName(st.drawing.userCircleAttrs[i].layer);
  for (size_t i = 0; i < st.drawing.cadAnnotationAttrs.size(); ++i)
    addLayerName(st.drawing.cadAnnotationAttrs[i].layer.empty() ? std::string("0") : st.drawing.cadAnnotationAttrs[i].layer);
  for (size_t i = 0; i < st.drawing.cadTableAttrs.size(); ++i)
    addLayerName(st.drawing.cadTableAttrs[i].layer);
  // Polylines (#72) and filled regions (the same omission, unreported) — the two entity branches
  // added to the writer without being added here. Every layer this sweep misses is a layer some
  // entity's group 8 can name with no LAYER table row behind it: an invalid file, written silently.
  // `drawingLayerTable` below masks it for layers created in this session, which is why it survived
  // this long, but not for one that arrived on an imported entity.
  for (size_t i = 0; i < st.drawing.userPolylineAttrs.size(); ++i)
    addLayerName(st.drawing.userPolylineAttrs[i].layer);
  for (size_t i = 0; i < st.drawing.cadFilledRegionAttrs.size(); ++i)
    addLayerName(st.drawing.cadFilledRegionAttrs[i].layer);
  // Arcs and ellipses (#63) — the third instance of the same omission. They reached this sweep only
  // now because until this change they had no export branch to name a layer from at all.
  for (size_t i = 0; i < st.drawing.userArcAttrs.size(); ++i)
    addLayerName(st.drawing.userArcAttrs[i].layer);
  for (size_t i = 0; i < st.drawing.userEllAttrs.size(); ++i)
    addLayerName(st.drawing.userEllAttrs[i].layer);
  for (const PaperLayout& pl : st.drawing.paperLayouts) {
    for (const auto* attrs : {&pl.paperLineAttrs, &pl.paperCircleAttrs, &pl.paperArcAttrs, &pl.paperEllAttrs,
                              &pl.paperPolyAttrs, &pl.paperTextAttrs, &pl.paperFilledRegionAttrs,
                              &pl.paperMultileaderAttrs, &pl.paperTableAttrs})
      for (const EntityAttributes& at : *attrs)
        addLayerName(at.layer);
    for (const Viewport& gv : pl.viewports) {
      addLayerName(gv.layer);
      for (const std::string& frozen : gv.frozenLayers)
        addLayerName(frozen);
    }
  }
  for (const SurveyPoint& p : st.drawing.surveyPoints)
    addLayerName(p.layer);
  for (const CadLayerRow& lr : st.drawing.drawingLayerTable) {
    if (!lr.name.empty())
      addLayerName(lr.name);
  }
  for (size_t di : dxfBlockDefIndices) {
    const CadBlockContent& content = st.drawing.blockDefs[di].content;
    for (const auto* attrs : {&content.userLineAttrs, &content.userCircleAttrs, &content.userArcAttrs, &content.userEllAttrs,
                              &content.userPolylineAttrs, &content.cadAnnotationAttrs})
      for (const EntityAttributes& at : *attrs)
        addLayerName(at.layer);
    for (const CadBlockNested& nested : content.nested)
      addLayerName(nested.attrs.layer);
  }
  for (const EntityAttributes& at : st.drawing.cadBlockRefAttrs)
    addLayerName(at.layer);
  for (const PaperLayout& layout : st.drawing.paperLayouts)
    for (const EntityAttributes& at : layout.paperBlockRefAttrs)
      addLayerName(at.layer);
  layerNames.insert("0");

  std::unordered_map<std::string, std::string> layerHandleHex;
  {
    uint64_t lh = 0x10;
    for (const std::string& layer : layerNames)
      layerHandleHex[layer] = DxfHex(lh++);
  }

  std::vector<std::string> plotStyleNames{"Normal"};
  auto addPlotStyleName = [&](const std::string& name) {
    if (name.empty()) return;
    if (std::none_of(plotStyleNames.begin(), plotStyleNames.end(), [&](const std::string& existing) { return EqCiStr(existing, name); }))
      plotStyleNames.push_back(name);
  };
  auto collectPlotStyles = [&](const std::vector<EntityAttributes>& attrs) {
    for (const EntityAttributes& at : attrs) addPlotStyleName(at.plotStyleName);
  };
  for (const CadLayerRow& layer : st.drawing.drawingLayerTable) addPlotStyleName(layer.plotStyleName);
  for (const auto* attrs : {&st.drawing.userLineAttrs, &st.drawing.userCircleAttrs, &st.drawing.userArcAttrs, &st.drawing.userEllAttrs,
                            &st.drawing.userPolylineAttrs, &st.drawing.featureLineAttrs, &st.drawing.cadAnnotationAttrs,
                            &st.drawing.cadFilledRegionAttrs, &st.drawing.cadMeshAttrs, &st.drawing.cadPointCloudAttrs,
                            &st.drawing.cadSurfaceAttrs, &st.drawing.cadSolidAttrs, &st.drawing.cadTableAttrs,
                            &st.drawing.cadPositionMarkerAttrs, &st.drawing.cadMultileaderAttrs, &st.drawing.cadSplineAttrs,
                            &st.drawing.cadPointAttrs, &st.drawing.cadPipeRunAttrs, &st.drawing.cadBlockRefAttrs})
    collectPlotStyles(*attrs);
  for (size_t di : dxfBlockDefIndices)
    for (const CadBlockNested& nested : st.drawing.blockDefs[di].content.nested)
      addPlotStyleName(nested.attrs.plotStyleName);
  for (const PaperLayout& layout : st.drawing.paperLayouts)
    for (const auto* attrs : {&layout.paperLineAttrs, &layout.paperCircleAttrs, &layout.paperArcAttrs,
                              &layout.paperEllAttrs, &layout.paperPolyAttrs, &layout.paperTextAttrs,
                              &layout.paperFilledRegionAttrs, &layout.paperMultileaderAttrs,
                              &layout.paperTableAttrs, &layout.paperImageAttrs, &layout.paperBlockRefAttrs,
                              &layout.paperPointAttrs})
      collectPlotStyles(*attrs);
  std::sort(plotStyleNames.begin() + 1, plotStyleNames.end());

  const size_t nSeg = st.drawing.lineCount();
  const size_t nCirc = st.drawing.circleCount();
  const size_t nLayerRows = layerNames.size();
  // Symbol handles (hex, unique): fixed small IDs for tables/rows where handle < layer base (0x10),
  // then layer rows 0x10.., then VPORT, VIEW, UCS, APPID, DIMSTYLE, BLOCK_RECORD, BLOCK pairs.
  const uint64_t symAfterLayers = 0x10ull + static_cast<uint64_t>(nLayerRows);
  const uint64_t symVportTab = symAfterLayers;
  const uint64_t symVportActive = symAfterLayers + 1;
  const uint64_t symViewTab = symAfterLayers + 2;
  const uint64_t symUcsTab = symAfterLayers + 3;
  const uint64_t symAppidTab = symAfterLayers + 4;
  const uint64_t symAppidAcad = symAfterLayers + 5;
  const uint64_t symDimstyleTab = symAfterLayers + 6;
  const uint64_t symDimstyleStd = symAfterLayers + 7;
  const uint64_t symBlockRecordTab = symAfterLayers + 8;
  const uint64_t symBrModel = symAfterLayers + 9;
  const uint64_t symBrPaper = symAfterLayers + 10;
  const uint64_t symBlkModel0 = symAfterLayers + 11;
  const uint64_t symBlkModel1 = symAfterLayers + 12;
  const uint64_t symBlkPaper0 = symAfterLayers + 13;
  const uint64_t symBlkPaper1 = symAfterLayers + 14;
  // Registered APPID for survey-point XDATA (REQ-023, ADR-005). Appended at the end
  // of the symbol-handle range so no existing handle shifts.
  const uint64_t symGoSurveyAppid = symAfterLayers + 15;
  const uint64_t symBlockRecordBase = symAfterLayers + 16;
  const uint64_t lastSymHandle = symBlockRecordBase + static_cast<uint64_t>(dxfBlockDefIndices.size()) -
                                 (dxfBlockDefIndices.empty() ? 1ull : 0ull);
  std::unordered_map<std::string, std::string> dxfBlockRecordHandleByName;
  for (size_t i = 0; i < dxfBlockDefIndices.size(); ++i)
    dxfBlockRecordHandleByName[st.drawing.blockDefs[dxfBlockDefIndices[i]].name] = DxfHex(symBlockRecordBase + i);

  // Every store the writer below emits an entity from must be counted here, or its entities are
  // handed handles the OBJECTS block also owns (#71). Polylines and filled regions were missing:
  // the LWPOLYLINE branch arrived with REQ-053 and the HATCH branch earlier, each updating the
  // writer and neither updating this sum. Counting the STORES rather than the entities the writer
  // will keep is deliberate — the writer skips degenerate polylines (< 2 vertices) and degenerate
  // regions (< 3 vertices), so this can over-count, which leaves an unused gap ahead of OBJECTS.
  // DXF permits a gap in the handle sequence; it does not permit a duplicate.
  //
  // `userArcs` and `userEllipses` are counted here as of TASK-114 (#63), which gave them the export
  // branch they had never had. Before that they consumed no handles because nothing emitted them —
  // this sum and the writer must move together, which is what the note left here by TASK-107 asked.
  const size_t nPoly =
      st.drawing.userPolylineOffsets.size() > 0 ? st.drawing.userPolylineOffsets.size() - 1 : 0;
  uint64_t entityHandleCount = static_cast<uint64_t>(nSeg) + static_cast<uint64_t>(nCirc) +
                               static_cast<uint64_t>(st.drawing.surveyPoints.size()) +
                               static_cast<uint64_t>(st.drawing.cadBlockRefs.size()) +
                               static_cast<uint64_t>(nPoly) +
                               static_cast<uint64_t>(st.drawing.cadFilledRegions.size()) +
                               static_cast<uint64_t>(st.drawing.userArcs.size()) +
                               static_cast<uint64_t>(st.drawing.userEllipses.size()) +
                               static_cast<uint64_t>(st.drawing.cadSplines.size()) +
                               static_cast<uint64_t>(st.drawing.cadPoints.size());
  // Dimension geometry comes from CadDimStroke.hpp - the same module the viewport (CadUi) and the
  // plot (PdfPlot) already use - rather than being rebuilt here. The block this replaces handled
  // DimAligned and DimLinear only, so an angular dimension exported as a bare label with no arc, no
  // extension rays and no vertex (issue #252). Sharing the module fixes that kind, fixes every kind
  // added later for free, and stops the three output paths disagreeing about what a dimension is.
  // Model space is exported at the current annotation scale with the drawing arrow multiplier (issue #1676).
  auto dxfDimParamsFor = [&](const CadAnnotation& an, const DimensionStyle& style) {
    return CadDimStrokeParamsFor(an, style, st.drawing.modelUnitsPerPlottedInch, &st.drawing.annotationScales,
                                 st.currentAnnotationScaleIndex, nullptr, true, st.viewportDimArrowScale);
  };
  // An exploded dimension costs one LINE per stroke (strokes.segs already includes the arrowhead
  // outline as Arrow-kind segments - this writer has no filled-triangle entity, and strokes.arrows
  // only repeats those same three edges) plus one TEXT for the label. The count pre-pass and the
  // emit below MUST agree - a mismatch shifts every later entity handle - so both ask this function.
  const auto dxfDimEntityCount = [](const CadDimWorldStrokes& s) {
    return static_cast<uint64_t>(s.segs.size() + 1u);
  };
  for (size_t ai = 0; ai < st.drawing.cadAnnotations.size(); ++ai) {
    const CadAnnotation& an = st.drawing.cadAnnotations[ai];
    if (an.kind == CadAnnotation::Kind::Text)
      ++entityHandleCount;
    else if (CadAnnotationIsDimension(an)) {
      CadDimWorldStrokes strokes;
      const auto& dimensionStyle = CadDimensionStyleForAnnotation(st, an);
      if (!CadDimBuildWorldStrokes(an, dxfDimParamsFor(an, dimensionStyle), &strokes))
        continue;
      entityHandleCount += dxfDimEntityCount(strokes);
    } else
      ++entityHandleCount;
  }
  const uint64_t entityHandleStart = std::max(0x1000ull, lastSymHandle + 1ull);
  // OBJECTS: root NOD + ACAD_GROUP + ACAD_PLOTSTYLENAME (AcDbDictionaryWithDefault + Normal -> placeholder).
  // LAYER rows require group 390 -> plot-style placeholder (AutoCAD / Civil 3D DXF2000+).
  const uint64_t objDictRoot = entityHandleStart + entityHandleCount;
  const uint64_t objDictAcadGroup = objDictRoot + 1ull;
  const uint64_t objPlotDictWdflt = objDictAcadGroup + 1ull;
  const uint64_t objPlotPlaceholder = objPlotDictWdflt + 1ull;
  // Paper-space handles (REQ-113): one ACAD_LAYOUT dictionary; per layout its entities and a LAYOUT
  // object, plus a block record and a BLOCK/ENDBLK pair for every layout after the first.
  const uint64_t paperHandleBase = objPlotPlaceholder + static_cast<uint64_t>(plotStyleNames.size());
  uint64_t paperHandleCount = st.drawing.paperLayouts.empty() ? 0ull : 2ull;  // dictionary + Model LAYOUT
  for (size_t li = 0; li < st.drawing.paperLayouts.size(); ++li)
    paperHandleCount += DxfPaperLayoutEntityCount(st.drawing.paperLayouts[li]) + 1ull + (li == 0 ? 0ull : 3ull);
  struct PaperHandles {
    uint64_t br = 0, b0 = 0, b1 = 0, layout = 0, ent = 0;
  };
  std::vector<PaperHandles> paperH;
  uint64_t paperNext = paperHandleBase + 1ull;  // paperHandleBase itself is the ACAD_LAYOUT dictionary
  const uint64_t modelLayoutHandle = st.drawing.paperLayouts.empty() ? 0ull : paperNext++;
  for (size_t li = 0; li < st.drawing.paperLayouts.size(); ++li) {
    PaperHandles x;
    if (li == 0) {
      x.br = symBrPaper;
      x.b0 = symBlkPaper0;
      x.b1 = symBlkPaper1;
    } else {
      x.br = paperNext++;
      x.b0 = paperNext++;
      x.b1 = paperNext++;
    }
    x.layout = paperNext++;
    x.ent = paperNext;
    paperNext += DxfPaperLayoutEntityCount(st.drawing.paperLayouts[li]);
    paperH.push_back(x);
  }
  const uint64_t userBlockHandleBase = paperHandleBase + paperHandleCount;
  uint64_t nextBlockEntityHandle = userBlockHandleBase + 2ull * dxfBlockDefIndices.size();
  std::vector<std::vector<DxfOutPair>> blockDefinitionPairs(dxfBlockDefIndices.size());
  size_t unsupportedBlockParts = 0;
  for (size_t i = 0; i < dxfBlockDefIndices.size(); ++i) {
    const CadBlockDefinition& def = st.drawing.blockDefs[dxfBlockDefIndices[i]];
    blockDefinitionPairs[i] = DxfBlockDefinitionEntityPairs(
        st, def, dxfBlockRecordHandleByName[def.name], layerRgbHint, layerHandleHex,
        nestedBlockNamesByDefinition[dxfBlockDefIndices[i]], &nextBlockEntityHandle,
        &unsupportedBlockParts);
  }
  const uint64_t handSeedVal = nextBlockEntityHandle;
  char handSeedBuf[24];
  std::snprintf(handSeedBuf, sizeof(handSeedBuf), "%llX", static_cast<unsigned long long>(handSeedVal));

  char hVportTab[24], hVportAct[24], hViewTab[24], hUcsTab[24], hAppidTab[24], hAppidAcad[24], hDimTab[24],
      hDimStd[24];
  char hBrTab[24], hBrModel[24], hBrPaper[24], hBlkM0[24], hBlkM1[24], hBlkP0[24], hBlkP1[24];
  char hObjRoot[24], hObjAcadGroup[24], hObjPlotDict[24], hObjPlotPh[24];
  std::snprintf(hVportTab, sizeof(hVportTab), "%llX", static_cast<unsigned long long>(symVportTab));
  std::snprintf(hVportAct, sizeof(hVportAct), "%llX", static_cast<unsigned long long>(symVportActive));
  std::snprintf(hViewTab, sizeof(hViewTab), "%llX", static_cast<unsigned long long>(symViewTab));
  std::snprintf(hUcsTab, sizeof(hUcsTab), "%llX", static_cast<unsigned long long>(symUcsTab));
  std::snprintf(hAppidTab, sizeof(hAppidTab), "%llX", static_cast<unsigned long long>(symAppidTab));
  std::snprintf(hAppidAcad, sizeof(hAppidAcad), "%llX", static_cast<unsigned long long>(symAppidAcad));
  char hGoSurveyAppid[24];
  std::snprintf(hGoSurveyAppid, sizeof(hGoSurveyAppid), "%llX", static_cast<unsigned long long>(symGoSurveyAppid));
  std::snprintf(hDimTab, sizeof(hDimTab), "%llX", static_cast<unsigned long long>(symDimstyleTab));
  std::snprintf(hDimStd, sizeof(hDimStd), "%llX", static_cast<unsigned long long>(symDimstyleStd));
  std::snprintf(hBrTab, sizeof(hBrTab), "%llX", static_cast<unsigned long long>(symBlockRecordTab));
  std::snprintf(hBrModel, sizeof(hBrModel), "%llX", static_cast<unsigned long long>(symBrModel));
  std::snprintf(hBrPaper, sizeof(hBrPaper), "%llX", static_cast<unsigned long long>(symBrPaper));
  std::snprintf(hBlkM0, sizeof(hBlkM0), "%llX", static_cast<unsigned long long>(symBlkModel0));
  std::snprintf(hBlkM1, sizeof(hBlkM1), "%llX", static_cast<unsigned long long>(symBlkModel1));
  std::snprintf(hBlkP0, sizeof(hBlkP0), "%llX", static_cast<unsigned long long>(symBlkPaper0));
  std::snprintf(hBlkP1, sizeof(hBlkP1), "%llX", static_cast<unsigned long long>(symBlkPaper1));
  std::snprintf(hObjRoot, sizeof(hObjRoot), "%llX", static_cast<unsigned long long>(objDictRoot));
  std::snprintf(hObjAcadGroup, sizeof(hObjAcadGroup), "%llX", static_cast<unsigned long long>(objDictAcadGroup));
  std::snprintf(hObjPlotDict, sizeof(hObjPlotDict), "%llX", static_cast<unsigned long long>(objPlotDictWdflt));
  std::snprintf(hObjPlotPh, sizeof(hObjPlotPh), "%llX", static_cast<unsigned long long>(objPlotPlaceholder));
  const auto plotStyleHandleHex = [&](const std::string& name) {
    for (size_t i = 0; i < plotStyleNames.size(); ++i)
      if (EqCiStr(plotStyleNames[i], name)) return DxfHex(objPlotPlaceholder + static_cast<uint64_t>(i));
    return std::string(hObjPlotPh);
  };
  double extMnX = 0., extMxX = 0., extMnY = 0., extMxY = 0., extMnZ = 0., extMxZ = 0.;
  bool extAny = false;
  bool extZAny = false;

  // The sweep MUST see the coordinates a READER reconstructs from this file, not the full-precision
  // doubles in memory (the note further down on `ComputeWorldExtents` agreement). Every coordinate is
  // written by `std::to_string` (six decimals), so the reader holds `stod(to_string(world))`. With
  // `float` storage this was free — a `float` at model magnitude already round-trips through six-ish
  // significant digits — but `double` storage carries 15+, so a large centre and radius that nearly
  // cancel (a shallow, huge-radius arc — issue #111) land ~1e-6 apart on the second export unless
  // each input is snapped to the written grid here first. `q6` snaps a bare value; `q6l` snaps a
  // local X/Y the way the entity record does (world round-tripped, then back to local).
  const auto q6 = [](double v) { return std::isfinite(v) ? std::stod(std::to_string(v)) : v; };
  const double sweepOx = st.drawing.worldDocumentOriginX;
  const double sweepOy = st.drawing.worldDocumentOriginY;
  const auto q6lx = [&](double lx) { return q6(lx + sweepOx) - sweepOx; };
  const auto q6ly = [&](double ly) { return q6(ly + sweepOy) - sweepOy; };
  auto accExt = [&](double x, double y) {
    if (!extAny) {
      extMnX = extMxX = x;
      extMnY = extMxY = y;
      extAny = true;
    } else {
      extMnX = std::min(extMnX, x);
      extMxX = std::max(extMxX, x);
      extMnY = std::min(extMnY, y);
      extMxY = std::max(extMxY, y);
    }
  };
  auto accExtZ = [&](double z) {
    if (!extZAny) {
      extMnZ = extMxZ = z;
      extZAny = true;
    } else {
      extMnZ = std::min(extMnZ, z);
      extMxZ = std::max(extMxZ, z);
    }
  };
  for (size_t i = 0; i < nSeg; ++i) {
    const CadLineRecord ln = st.drawing.line(i);
    accExt(q6lx(ln.x0), q6ly(ln.y0));
    accExt(q6lx(ln.x1), q6ly(ln.y1));
    accExtZ(ln.z0);
    accExtZ(ln.z1);
  }
  for (size_t ci = 0; ci < nCirc; ++ci) {
    const CadCircleRecord circle = st.drawing.circle(ci);
    const double cx = q6lx(circle.cx);
    const double cy = q6ly(circle.cy);
    const double rr = q6(std::fabs(circle.r));
    accExt(cx - rr, cy - rr);
    accExt(cx + rr, cy + rr);
  }
  for (const CadAnnotation& an : st.drawing.cadAnnotations) {
    float amnX = 0.f, amnY = 0.f, amxX = 0.f, amxY = 0.f;
    CadAnnotationRoughBounds(an, st.drawing.modelUnitsPerPlottedInch, &amnX, &amnY, &amxX, &amxY);
    accExt(static_cast<double>(amnX), static_cast<double>(amnY));
    accExt(static_cast<double>(amxX), static_cast<double>(amxY));
  }
  for (const CadTable& t : st.drawing.cadTables) {
    float tmnX = 0.f, tmnY = 0.f, tmxX = 0.f, tmxY = 0.f;
    CadTableWorldAabb(t, &tmnX, &tmnY, &tmxX, &tmxY);
    accExt(static_cast<double>(tmnX), static_cast<double>(tmnY));
    accExt(static_cast<double>(tmxX), static_cast<double>(tmxY));
    const float w = std::max(t.width, 1.e-3f), h = std::max(t.height, 1.e-3f);
    const float lx[4] = {0.f, w, w, 0.f}, ly[4] = {0.f, 0.f, h, h};
    for (int k = 0; k < 4; ++k)  // its corners' heights: in its plane when tilted (issue #1700)
      accExtZ(CadTableLocalToPoint3(t, lx[k], ly[k]).z);
  }
  for (const SurveyPoint& p : st.drawing.surveyPoints) {
    // Same q6 reader-agreement technique as every other entity kind here (Phase B): the extent
    // sweep must see what a reader reconstructs from the written six-decimal-place text, not the
    // in-memory double.
    accExt(q6lx(p.easting), q6ly(p.northing));
    accExtZ(q6(p.elevation));
  }
  // Polylines are geometry too, and this sweep did not know they existed — REQ-053 gave the exporter
  // a LWPOLYLINE branch but not an extents branch. The omission travels, because the IMPORTER sets
  // the document origin from $EXTMIN/$EXTMAX: a drawing whose polylines lie outside its lines came
  // back centred on the wrong point, and re-exported to different bytes (issue #64).
  {
    const size_t nPolyVert =
        st.drawing.userPolylineOffsets.empty() ? 0u : static_cast<size_t>(st.drawing.userPolylineOffsets.back());
    for (size_t vi = 0; vi < nPolyVert && vi * 3 + 2 < st.drawing.userPolylineVerts.size(); ++vi) {
      accExt(q6lx(st.drawing.vertex(static_cast<size_t>(vi)).x),
                    q6ly(st.drawing.vertex(static_cast<size_t>(vi)).y));
      accExtZ(static_cast<double>(st.drawing.vertex(static_cast<size_t>(vi)).z));
    }
  }
  // Arcs and ellipses (#63), for the same reason and with the same consequence: an entity type the
  // sweep does not know about is one the document origin is not derived from, so a drawing whose
  // arcs lie outside its linework re-imports centred on the wrong point and never settles.
  //
  // THE SAMPLING BELOW MUST MATCH `ComputeWorldExtents` IN CadCommands.cpp EXACTLY — same segment
  // counts, same angles, same order of operations. That is not a stylistic preference, and a
  // "tighter" or "more conservative" box here is not a free choice:
  //
  //   DXF import ends by calling `RebaseDrawingToLocalOrigin`, which re-centres the document origin
  //   on `ComputeWorldExtents`. If this sweep disagrees with that one, the origin the header asked
  //   for is not the origin the import settles on, so `ShiftAllStorageBy` moves every stored
  //   coordinate — through FLOAT — and the re-export lands ~1e-6 off in every Y. Export → import →
  //   export then never settles, which is precisely REQ-204's stability invariant.
  //
  //   Agreement makes the rebase delta zero, so it takes its own `< 1e-9` early-out and no lossy
  //   shift happens at all. That, not the accuracy of the box, is what the round trip needs. A
  //   whole-circle box for arcs was tried first and failed exactly this way.
  //
  // Swept from the arc THIS FILE STATES, not the one in memory — `DxfArcToWrite` is the single
  // answer to which that is (issue #111). The two differ whenever a stored angle survives the trip
  // to six-decimal degrees and back as a neighbouring float, and a header swept from the in-memory
  // arc then describes a drawing the entity records below do not contain. It also STRENGTHENS the
  // agreement the note above demands: the document a reader builds holds exactly these angles, so
  // its `ComputeWorldExtents` matches this sweep rather than merely coming close.
  for (const CadArc& a : st.drawing.userArcs) {
    const DxfArcAsWritten aw = DxfArcToWrite(a);
    const double dr = q6(std::fabs(a.r));
    if (dr <= 1e-12)
      continue;
    const int n =
        std::max(8, static_cast<int>(std::fabs(static_cast<double>(aw.sweepRad)) / (3.14159265 / 16.0)) + 1);
    // A tilted arc (REQ-312) is walked in its own plane here for the same reason the angles come
    // from `aw`: the box has to be the one a READER computes from this file, and a reader holds the
    // arc's plane. Walking it in the XY projection instead gives a box that is too SMALL, and the
    // agreement the note above depends on is then lost in the direction that crops geometry.
    const bool arcFlat = IsFlatNormal(a.nx, a.ny, a.nz);

    // The centre is the one THIS FILE STATES too (issue #188), for the same reason `aw` gives the
    // angles: a tilted arc's group 10/20/30 is an OCS coordinate `std::to_string` rounds to six
    // decimals, and at state-plane magnitude that rounding, projected back through the group-210
    // frame, lands the reader's centre a sub-micron off the in-memory one. Sweeping from the
    // in-memory centre then makes `$EXTMIN/$EXTMAX` describe a drawing the entity records do not
    // contain, the import rebase shifts every coordinate through `float`, and the file never
    // byte-settles. Reconstructing the reader's centre here makes the rebase delta zero — its own
    // `< 1e-9` early-out then fires and nothing shifts. A flat arc's OCS point is its world point
    // unchanged, so this is a no-op for it.
    double dcx = q6lx(a.cx);
    double dcy = q6ly(a.cy);
    double dcz = static_cast<double>(a.z);
    if (!arcFlat) {
      const auto snap6 = [](double v) {
        return std::isfinite(v) ? std::stod(std::to_string(v)) : v;
      };
      ray3d::Vec3 ocs{}, wc{};
      if (DxfWorldToOcs(dcx + st.drawing.worldDocumentOriginX, dcy + st.drawing.worldDocumentOriginY, dcz,
                        static_cast<double>(a.nx), static_cast<double>(a.ny),
                        static_cast<double>(a.nz), &ocs) &&
          DxfOcsToWorld(snap6(ocs.x), snap6(ocs.y), snap6(ocs.z), static_cast<double>(a.nx),
                        static_cast<double>(a.ny), static_cast<double>(a.nz), &wc)) {
        dcx = wc.x - st.drawing.worldDocumentOriginX;
        dcy = wc.y - st.drawing.worldDocumentOriginY;
        dcz = wc.z;
      }
    }
    const ucs::Ucs arcPlane =
        arcFlat ? ucs::Ucs{}
                : CurvePlane(dcx, dcy, dcz, static_cast<double>(a.nx), static_cast<double>(a.ny),
                             static_cast<double>(a.nz));
    for (int i = 0; i <= n; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(n);
      const double t = static_cast<double>(aw.startRad) + static_cast<double>(aw.sweepRad) * u;
      if (arcFlat) {
        accExt(dcx + dr * std::cos(t), dcy + dr * std::sin(t));
        continue;
      }
      const ray3d::Vec3 p = CurvePointAt(arcPlane, dr, t);
      accExt(p.x, p.y);
      accExtZ(p.z);  // a tilted arc spans elevations; its centre's Z is not its extent
    }
    accExtZ(static_cast<double>(a.z));
  }
  for (const CadEllipse& el : st.drawing.userEllipses) {
    // Swept from the ellipse THIS FILE STATES — `DxfEllipseToWrite` is the single answer to
    // which that is (issue #113). The in-memory `ratio`/`majV` do not survive six decimals,
    // so a header swept from them describes a drawing the entity records below do not contain.
    const DxfEllipseAsWritten ew = DxfEllipseToWrite(el);
    const double ma = std::hypot(static_cast<double>(ew.majVx), static_cast<double>(ew.majVy));
    if (ma < 1e-12)
      continue;
    constexpr int n = 48;
    constexpr double kTwoPi = 6.283185307179586;
    const double ux = static_cast<double>(ew.majVx) / ma;
    const double uy = static_cast<double>(ew.majVy) / ma;
    const double px = -uy;
    const double py = ux;
    const double mb = ma * static_cast<double>(ew.ratio);
    const double ecx = q6lx(el.cx);
    const double ecy = q6ly(el.cy);
    for (int i = 0; i < n; ++i) {
      const double ang = kTwoPi * static_cast<double>(i) / static_cast<double>(n);
      const double c = std::cos(ang);
      const double s = std::sin(ang);
      accExt(ecx + ux * (ma * c) + px * (mb * s), ecy + uy * (ma * c) + py * (mb * s));
    }
    accExtZ(static_cast<double>(el.z));
  }
  // Match ComputeWorldExtents' adaptive sampling so importing the header does not trigger a lossy
  // rebase of the spline or of neighboring geometry.
  {
    std::vector<spline::Vec3> points;
    for (const CadSpline& sp : st.drawing.cadSplines) {
      points.clear();
      spline::Tessellate(sp, kSplineSampleTolerance, &points);
      for (const auto& p : points) {
        accExt(q6lx(p.x), q6ly(p.y));
        accExtZ(p.z);
      }
    }
  }
  for (const CadPoint& p : st.drawing.cadPoints) {
    accExt(q6lx(p.x), q6ly(p.y));
    accExtZ(p.z);
  }
  if (!extAny) {
    extMnX = extMxX = extMnY = extMxY = 0.;
  } else {
    const double pad = std::max((extMxX - extMnX), (extMxY - extMnY)) * 0.05 + 1.0;
    extMnX -= pad;
    extMxX += pad;
    extMnY -= pad;
    extMxY += pad;
    // Every entity below is written in WORLD coordinates (the `worldX`/`worldY` helpers add the
    // document origin); the sweep above read the LOCAL store. Shift the result so the header
    // describes the same frame as the body. Without this the file changed whenever the origin
    // moved — and importing a file is precisely what moves it, so an export → import → export
    // cycle never settled (REQ-204's stability invariant). Z needs no shift: the document origin
    // is X/Y-only (ADR-025 D2).
    extMnX += st.drawing.worldDocumentOriginX;
    extMxX += st.drawing.worldDocumentOriginX;
    extMnY += st.drawing.worldDocumentOriginY;
    extMxY += st.drawing.worldDocumentOriginY;
  }
  if (!extZAny) {
    extMnZ = extMxZ = 0.;
  } else {
    const double zSpan = extMxZ - extMnZ;
    if (zSpan < 1e-9) {
      // Coplanar Z: keep a single elevation in $EXTMIN/$EXTMAX (no ± padding); matches typical 2D survey.
    } else {
      const double padZ = std::max((extMxZ - extMnZ) * 0.05 + 0.01, 1e-9);
      extMnZ -= padZ;
      extMxZ += padZ;
    }
  }

  // Every number in this file is written by `std::to_string`, which rounds to six decimals. Snap
  // the extents to that grid HERE, before anything is derived from them, so the variables below
  // hold exactly what the file will state.
  //
  // The header view (VPORT groups 12/22/40/41) is derived from the extents, and `* 1.1 + 1.0`
  // AMPLIFIES: two runs whose raw extents differ by less than half of the last written decimal —
  // which is all a DXF round trip can leave behind, since a re-imported coordinate is the
  // six-decimal text read back — round to the SAME $EXTMIN/$EXTMAX and still land on different
  // sixth decimals in the view height. That is issue #98: a first export and a second differed on
  // group 40 alone, by 1e-6, with every other byte identical. Deriving from the snapped extents
  // removes the amplifier — the view this file states is exactly the view a reader derives from
  // the extents the same file states — so the FIRST export is already a fixed point (REQ-204
  // stability invariant), with no idempotence carve-out of the kind REQ-079 needed for `internal document payload`.
  const auto snapToWritePrecision = [](double v) {
    return std::isfinite(v) ? std::stod(std::to_string(v)) : v;
  };
  extMnX = snapToWritePrecision(extMnX);
  extMxX = snapToWritePrecision(extMxX);
  extMnY = snapToWritePrecision(extMnY);
  extMxY = snapToWritePrecision(extMxY);
  extMnZ = snapToWritePrecision(extMnZ);
  extMxZ = snapToWritePrecision(extMxZ);

  const double vCx = (extMnX + extMxX) * 0.5;
  const double vCy = (extMnY + extMxY) * 0.5;
  const double vW = extMxX - extMnX;
  const double vHspan = extMxY - extMnY;
  const double vViewH = std::max(1.0, std::max(vW, vHspan) * 1.1 + 1.0);
  const double vAsp = (vHspan > 1e-12) ? (vW / vHspan) : 1.0;

  std::ofstream out(std::filesystem::u8path(pathUtf8), std::ios::binary);
  if (!out) {
    log.push_back("DXF export — could not open file for writing.");
    return false;
  }
  out << std::setprecision(16);

  auto emitPair = [&](int code, const std::string& val) {
    out << code << "\r\n" << val << "\r\n";
  };
  auto emitDoublePair = [&](int code, double val) {
    std::ostringstream formatted;
    formatted << std::setprecision(16) << val;
    emitPair(code, formatted.str());
  };

  auto dxfEmitTransparency440IfNeeded = [&](float transparency01) {
    int pack = 0;
    if (DxfTransparency440(transparency01, &pack))
      emitPair(440, std::to_string(pack));
  };
  // Same packing, but returning the value instead of emitting it — for record descriptors
  // (DxfEntityEmit.hpp) that carry group 440 as an optional pre-formatted field.
  auto dxfTransparency440Str = [](float transparency01, std::string* out) -> bool {
    int pack = 0;
    if (!DxfTransparency440(transparency01, &pack))
      return false;
    if (out)
      *out = std::to_string(pack);
    return true;
  };
  auto emitTextRecord = [&](const DxfTextRecord& rec) {
    std::vector<DxfOutPair> pairs;
    DxfAppendTextRecord(rec, &pairs);
    for (const DxfOutPair& p : pairs)
      emitPair(p.code, p.value);
  };
  auto emitLwPolylineRecord = [&](const DxfLwPolylineRecord& rec) {
    std::vector<DxfOutPair> pairs;
    DxfAppendLwPolylineRecord(rec, &pairs);
    for (const DxfOutPair& p : pairs)
      emitPair(p.code, p.value);
  };
  auto dxfEntityLineweight370Str = [](const EntityAttributes& at) -> std::string {
    if (at.lineweightMm < 0.f)
      return "-1";
    return std::to_string(CadDxfLineweightEnum370FromMm(at.lineweightMm));
  };
  auto dxfLayerLineweight370Str = [](const CadLayerRow* row) -> std::string {
    if (!row || row->lineweightMm < 0.f)
      return "-3";
    return std::to_string(CadDxfLineweightEnum370FromMm(row->lineweightMm));
  };

  emitPair(0, "SECTION");
  emitPair(2, "HEADER");
  emitPair(9, "$ACADVER");
  emitPair(1, "AC1032");
  emitPair(9, "$ACADMAINTVER");
  emitPair(90, "378");
  emitPair(9, "$DWGCODEPAGE");
  emitPair(3, "ANSI_1252");
  emitPair(9, "$LASTSAVEDBY");
  emitPair(1, "GoSurvey");
  emitPair(9, "$REQUIREDVERSIONS");
  emitPair(160, "0");
  emitPair(9, "$INSBASE");
  emitPair(10, "0.0");
  emitPair(20, "0.0");
  emitPair(30, "0.0");
  // Drawing unit (REQ-022): AutoCAD INSUNITS relabel. Metadata only — coordinates
  // above/below are written unscaled, so this never changes geometry.
  emitPair(9, "$INSUNITS");
  emitPair(70, std::to_string(st.drawing.drawingInsUnits));
  // REQ-357 "Set drawing variables to match": linear units decimal, angular units from the drawing.
  if (st.drawing.drawingSettings.setDrawingVariables) {
    emitPair(9, "$LUNITS");
    emitPair(70, "2");
    emitPair(9, "$AUNITS");
    emitPair(70, std::to_string(DrawingAunitsCode(st.drawing.drawingSettings.angularUnits)));
  }
  emitPair(9, "$EXTMIN");
  emitPair(10, std::to_string(extMnX));
  emitPair(20, std::to_string(extMnY));
  emitPair(30, std::to_string(extMnZ));
  emitPair(9, "$EXTMAX");
  emitPair(10, std::to_string(extMxX));
  emitPair(20, std::to_string(extMxY));
  emitPair(30, std::to_string(extMxZ));
  emitPair(9, "$LIMMIN");
  emitPair(10, "0.0");
  emitPair(20, "0.0");
  emitPair(9, "$LIMMAX");
  emitPair(10, "4000.0");
  emitPair(20, "4000.0");
  emitPair(9, "$ORTHOMODE");
  emitPair(70, "0");
  emitPair(9, "$REGENMODE");
  emitPair(70, "1");
  emitPair(9, "$FILLMODE");
  emitPair(70, "1");
  emitPair(9, "$QTEXTMODE");
  emitPair(70, "0");
  emitPair(9, "$MIRRTEXT");
  emitPair(70, "0");
  if (!st.drawing.cadPoints.empty() || !st.drawing.surveyPoints.empty()) {
    emitPair(9, "$PDMODE");
    emitPair(70, std::to_string(!st.drawing.cadPoints.empty() ? st.drawing.pdMode : 3));
    emitPair(9, "$PDSIZE");
    emitPair(40, std::to_string(!st.drawing.cadPoints.empty() ? st.drawing.pdSize : 0.0));
  }
  emitPair(9, "$LTSCALE");
  emitPair(40, "1.0");
  emitPair(9, "$ATTMODE");
  emitPair(70, "1");
  emitPair(9, "$TEXTSIZE");
  emitPair(40, "0.1");
  emitPair(9, "$TRACEWID");
  emitPair(40, "0.05");
  emitPair(9, "$TEXTSTYLE");
  emitPair(7, "Standard");
  emitPair(9, "$CLAYER");
  emitPair(8, "0");
  // REQ-113 acceptance (15): the current layout tab. Model space when no layout is active.
  emitPair(9, "$CTAB");
  emitPair(1, st.activeSpaceIndex >= 0 && static_cast<size_t>(st.activeSpaceIndex) < st.drawing.paperLayouts.size()
                  ? st.drawing.paperLayouts[static_cast<size_t>(st.activeSpaceIndex)].name
                  : std::string("Model"));
  emitPair(9, "$CELTYPE");
  emitPair(6, "ByLayer");
  emitPair(9, "$CECOLOR");
  emitPair(62, "256");
  emitPair(9, "$PSTYLEMODE");
  emitPair(290, "1");
  emitPair(9, "$CELTSCALE");
  emitPair(40, "1.0");
  emitPair(9, "$DISPSILH");
  emitPair(70, "1");
  emitPair(9, "$DIMSCALE");
  emitPair(40, "1.0");
  emitPair(9, "$DIMASZ");
  emitPair(40, "0.05");
  emitPair(9, "$DIMEXO");
  emitPair(40, "0.0");
  emitPair(9, "$DIMDLI");
  emitPair(40, "0.2");
  emitPair(9, "$DIMRND");
  emitPair(40, "0.0");
  emitPair(9, "$DIMDLE");
  emitPair(40, "0.0");
  emitPair(9, "$DIMEXE");
  emitPair(40, "0.0");
  emitPair(9, "$DIMTP");
  emitPair(40, "0.0");
  emitPair(9, "$DIMTM");
  emitPair(40, "0.0");
  emitPair(9, "$DIMTXT");
  emitPair(40, "0.1");
  emitPair(9, "$DIMCEN");
  emitPair(40, "0.09");
  emitPair(9, "$DIMTSZ");
  emitPair(40, "0.0");
  emitPair(9, "$DIMTOL");
  emitPair(70, "0");
  emitPair(9, "$DIMLIM");
  emitPair(70, "0");
  emitPair(9, "$DIMTIH");
  emitPair(70, "0");
  emitPair(9, "$DIMTOH");
  emitPair(70, "0");
  emitPair(9, "$DIMSE1");
  emitPair(70, "0");
  emitPair(9, "$DIMSE2");
  emitPair(70, "0");
  emitPair(9, "$DIMTAD");
  emitPair(70, "1");
  emitPair(9, "$DIMZIN");
  emitPair(70, "0");
  emitPair(9, "$DIMBLK");
  emitPair(1, "");
  emitPair(9, "$DIMASO");
  emitPair(70, "1");
  emitPair(9, "$DIMSHO");
  emitPair(70, "1");
  emitPair(9, "$DIMPOST");
  emitPair(1, "");
  emitPair(9, "$DIMAPOST");
  emitPair(1, "");
  emitPair(9, "$DIMALT");
  emitPair(70, "0");
  emitPair(9, "$DIMALTD");
  emitPair(70, "0");
  emitPair(9, "$DIMALTF");
  emitPair(40, "25.4");
  emitPair(9, "$DIMLFAC");
  emitPair(40, "1.0");
  emitPair(9, "$DIMTOFL");
  emitPair(70, "0");
  emitPair(9, "$DIMTVP");
  emitPair(40, "0.0");
  emitPair(9, "$DIMTIX");
  emitPair(70, "0");
  emitPair(9, "$DIMSOXD");
  emitPair(70, "0");
  emitPair(9, "$DIMSAH");
  emitPair(70, "0");
  emitPair(9, "$DIMBLK1");
  emitPair(1, "");
  emitPair(9, "$DIMBLK2");
  emitPair(1, "");
  emitPair(9, "$DIMSTYLE");
  emitPair(2, "Standard");
  emitPair(9, "$DIMCLRD");
  emitPair(70, "256");
  emitPair(9, "$DIMCLRE");
  emitPair(70, "256");
  emitPair(9, "$DIMCLRT");
  emitPair(70, "256");
  emitPair(9, "$DIMTFAC");
  emitPair(40, "1.0");
  emitPair(9, "$DIMGAP");
  emitPair(40, "0.09");
  emitPair(9, "$DIMJUST");
  emitPair(70, "0");
  emitPair(9, "$DIMSD1");
  emitPair(70, "0");
  emitPair(9, "$DIMSD2");
  emitPair(70, "0");
  emitPair(9, "$DIMTOLJ");
  emitPair(70, "1");
  emitPair(9, "$DIMTZIN");
  emitPair(70, "0");
  emitPair(9, "$DIMALTZ");
  emitPair(70, "0");
  emitPair(9, "$DIMALTTZ");
  emitPair(70, "0");
  emitPair(9, "$DIMUPT");
  emitPair(70, "0");
  emitPair(9, "$DIMDEC");
  emitPair(70, "4");
  emitPair(9, "$DIMTDEC");
  emitPair(70, "4");
  emitPair(9, "$DIMALTU");
  emitPair(70, "2");
  emitPair(9, "$DIMALTTD");
  emitPair(70, "2");
  emitPair(9, "$DIMTXSTY");
  emitPair(7, "Standard");
  emitPair(9, "$DIMAUNIT");
  emitPair(70, "0");
  emitPair(9, "$DIMADEC");
  emitPair(70, "0");
  emitPair(9, "$DIMALTRND");
  emitPair(40, "0.0");
  emitPair(9, "$DIMAZIN");
  emitPair(70, "0");
  emitPair(9, "$DIMDSEP");
  emitPair(70, "46");
  emitPair(9, "$DIMATFIT");
  emitPair(70, "3");
  emitPair(9, "$DIMFRAC");
  emitPair(70, "0");
  emitPair(9, "$DIMLDRBLK");
  emitPair(1, "");
  emitPair(9, "$DIMLUNIT");
  emitPair(70, "2");
  emitPair(9, "$DIMLWD");
  emitPair(70, "-2");
  emitPair(9, "$DIMLWE");
  emitPair(70, "-2");
  emitPair(9, "$DIMTMOVE");
  emitPair(70, "0");
  emitPair(9, "$HANDSEED");
  emitPair(5, handSeedBuf);
  emitPair(0, "ENDSEC");

  // DXF R13+: CLASSES is required (may be empty). See ezdxf "DXF File Structure" / Autodesk DXF reference.
  emitPair(0, "SECTION");
  emitPair(2, "CLASSES");
  emitPair(0, "ENDSEC");

  emitPair(0, "SECTION");
  emitPair(2, "TABLES");

  emitPair(0, "TABLE");
  emitPair(2, "LTYPE");
  emitPair(5, "3");
  emitPair(100, "AcDbSymbolTable");
  emitPair(70, "7");
  emitPair(0, "LTYPE");
  emitPair(5, "4");
  emitPair(330, "3");
  emitPair(100, "AcDbSymbolTableRecord");
  emitPair(100, "AcDbLinetypeTableRecord");
  emitPair(2, "ByBlock");
  emitPair(70, "0");
  emitPair(3, "");
  emitPair(72, "65");
  emitPair(73, "0");
  emitPair(40, "0.0");
  emitPair(0, "LTYPE");
  emitPair(5, "5");
  emitPair(330, "3");
  emitPair(100, "AcDbSymbolTableRecord");
  emitPair(100, "AcDbLinetypeTableRecord");
  emitPair(2, "ByLayer");
  emitPair(70, "0");
  emitPair(3, "");
  emitPair(72, "65");
  emitPair(73, "0");
  emitPair(40, "0.0");
  emitPair(0, "LTYPE");
  emitPair(5, "6");
  emitPair(330, "3");
  emitPair(100, "AcDbSymbolTableRecord");
  emitPair(100, "AcDbLinetypeTableRecord");
  emitPair(2, "Continuous");
  emitPair(70, "0");
  emitPair(3, "Solid line");
  emitPair(72, "65");
  emitPair(73, "0");
  emitPair(40, "0.0");
  emitPair(0, "LTYPE");
  emitPair(5, "7");
  emitPair(330, "3");
  emitPair(100, "AcDbSymbolTableRecord");
  emitPair(100, "AcDbLinetypeTableRecord");
  emitPair(2, "DASHED");
  emitPair(70, "0");
  emitPair(3, "Dashed __ __ __ __ __ __ __ __ __ __ __ __ __ __");
  emitPair(72, "65");
  emitPair(73, "2");
  emitPair(40, "0.75");
  emitPair(49, "0.5");
  emitPair(74, "0");
  emitPair(49, "-0.25");
  emitPair(74, "0");
  emitPair(0, "LTYPE");
  emitPair(5, "8");
  emitPair(330, "3");
  emitPair(100, "AcDbSymbolTableRecord");
  emitPair(100, "AcDbLinetypeTableRecord");
  emitPair(2, "HIDDEN");
  emitPair(70, "0");
  emitPair(3, "Hidden __ __ __ __ __ __ __ __ __ __ __ __ __ __ __ __ __");
  emitPair(72, "65");
  emitPair(73, "2");
  emitPair(40, "0.375");
  emitPair(49, "0.25");
  emitPair(74, "0");
  emitPair(49, "-0.125");
  emitPair(74, "0");
  emitPair(0, "LTYPE");
  emitPair(5, "9");
  emitPair(330, "3");
  emitPair(100, "AcDbSymbolTableRecord");
  emitPair(100, "AcDbLinetypeTableRecord");
  emitPair(2, "CENTER");
  emitPair(70, "0");
  emitPair(3, "Center ____ _ ____ _ ____ _ ____ _ ____ _ ____");
  emitPair(72, "65");
  emitPair(73, "4");
  emitPair(40, "2.0");
  emitPair(49, "1.25");
  emitPair(74, "0");
  emitPair(49, "-0.25");
  emitPair(74, "0");
  emitPair(49, "0.25");
  emitPair(74, "0");
  emitPair(49, "-0.25");
  emitPair(74, "0");
  emitPair(0, "LTYPE");
  emitPair(5, "A");
  emitPair(330, "3");
  emitPair(100, "AcDbSymbolTableRecord");
  emitPair(100, "AcDbLinetypeTableRecord");
  emitPair(2, "PHANTOM");
  emitPair(70, "0");
  emitPair(3, "Phantom ______  __  __  ______  __  __  ______  __  __  _");
  emitPair(72, "65");
  emitPair(73, "6");
  emitPair(40, "2.5");
  emitPair(49, "1.25");
  emitPair(74, "0");
  emitPair(49, "-0.25");
  emitPair(74, "0");
  emitPair(49, "0.25");
  emitPair(74, "0");
  emitPair(49, "-0.25");
  emitPair(74, "0");
  emitPair(49, "0.25");
  emitPair(74, "0");
  emitPair(49, "-0.25");
  emitPair(74, "0");
  emitPair(0, "ENDTAB");

  emitPair(0, "TABLE");
  emitPair(2, "STYLE");
  emitPair(5, "B");
  emitPair(100, "AcDbSymbolTable");
  emitPair(70, "1");
  emitPair(0, "STYLE");
  emitPair(5, "C");
  emitPair(100, "AcDbSymbolTableRecord");
  emitPair(100, "AcDbTextStyleTableRecord");
  emitPair(2, "Standard");
  emitPair(70, "0");
  emitPair(40, "0.0");
  emitPair(41, "1.0");
  emitPair(50, "0.0");
  emitPair(71, "0");
  emitPair(42, "2.5");
  emitPair(3, "txt");
  emitPair(0, "ENDTAB");

  emitPair(0, "TABLE");
  emitPair(2, "LAYER");
  emitPair(5, "2");
  emitPair(100, "AcDbSymbolTable");
  emitPair(70, std::to_string(static_cast<int>(std::max<size_t>(1, nLayerRows))));

  uint32_t layerRowHandle = 0x10;
  for (const std::string& lyr : layerNames) {
    char hbuf[16];
    std::snprintf(hbuf, sizeof(hbuf), "%X", layerRowHandle++);
    uint32_t lr = DxfRgbPackedFromAci(7);
    auto it = layerRgbHint.find(lyr);
    if (it != layerRgbHint.end())
      lr = it->second & 0xFFFFFFu;
    const int lac = DxfNearestAciFromRgbPacked(lr);

    const CadLayerRow* row = FindLayerRowDxfExport(st, lyr);
    std::string ltype6 = "Continuous";
    if (row && !row->linetype.empty()) {
      ltype6 = CadCanonicalLinetypeNameForDxf(row->linetype);
      if (ltype6.empty())
        ltype6 = "Continuous";
    }

    emitPair(0, "LAYER");
    emitPair(5, hbuf);
    emitPair(330, "2");
    emitPair(100, "AcDbSymbolTableRecord");
    emitPair(100, "AcDbLayerTableRecord");
    emitPair(2, lyr);
    emitPair(70, "0");
    emitPair(62, std::to_string(lac));
    emitPair(6, ltype6);
    emitPair(290, "1");
    emitPair(370, dxfLayerLineweight370Str(row));
    if (row)
      dxfEmitTransparency440IfNeeded(row->transparency);
    emitPair(390, plotStyleHandleHex(row ? row->plotStyleName : "Normal"));
  }

  emitPair(0, "ENDTAB");

  emitPair(0, "TABLE");
  emitPair(2, "VPORT");
  emitPair(5, hVportTab);
  emitPair(100, "AcDbSymbolTable");
  emitPair(70, "1");
  emitPair(0, "VPORT");
  emitPair(5, hVportAct);
  emitPair(100, "AcDbSymbolTableRecord");
  emitPair(100, "AcDbViewportTableRecord");
  emitPair(2, "*Active");
  emitPair(70, "0");
  emitPair(10, "0.0");
  emitPair(20, "0.0");
  emitPair(11, "1.0");
  emitPair(21, "1.0");
  emitPair(12, std::to_string(vCx));
  emitPair(22, std::to_string(vCy));
  emitPair(13, "0.0");
  emitPair(23, "0.0");
  emitPair(14, "10.0");
  emitPair(24, "10.0");
  emitPair(15, "10.0");
  emitPair(25, "10.0");
  emitPair(16, "0.0");
  emitPair(26, "0.0");
  emitPair(36, "1.0");
  emitPair(17, "0.0");
  emitPair(27, "0.0");
  emitPair(37, "0.0");
  emitPair(40, std::to_string(vViewH));
  emitPair(41, std::to_string(vAsp));
  emitPair(42, "50.0");
  emitPair(43, "0.0");
  emitPair(44, "0.0");
  emitPair(50, "0.0");
  emitPair(51, "0.0");
  emitPair(71, "0");
  emitPair(72, "100");
  emitPair(73, "1");
  emitPair(74, "3");
  emitPair(75, "0");
  emitPair(76, "0");
  emitPair(77, "0");
  emitPair(78, "0");
  emitPair(281, "0");
  emitPair(65, "1");
  emitPair(110, "0.0");
  emitPair(120, "0.0");
  emitPair(130, "0.0");
  emitPair(111, "1.0");
  emitPair(121, "0.0");
  emitPair(131, "0.0");
  emitPair(112, "0.0");
  emitPair(122, "1.0");
  emitPair(132, "0.0");
  emitPair(79, "0");
  emitPair(146, "0.0");
  emitPair(0, "ENDTAB");

  emitPair(0, "TABLE");
  emitPair(2, "VIEW");
  emitPair(5, hViewTab);
  emitPair(330, "0");
  emitPair(100, "AcDbSymbolTable");
  emitPair(70, "0");
  emitPair(0, "ENDTAB");

  emitPair(0, "TABLE");
  emitPair(2, "UCS");
  emitPair(5, hUcsTab);
  emitPair(330, "0");
  emitPair(100, "AcDbSymbolTable");
  emitPair(70, "0");
  emitPair(0, "ENDTAB");

  emitPair(0, "TABLE");
  emitPair(2, "APPID");
  emitPair(5, hAppidTab);
  emitPair(100, "AcDbSymbolTable");
  emitPair(70, "2");
  emitPair(0, "APPID");
  emitPair(5, hAppidAcad);
  emitPair(100, "AcDbSymbolTableRecord");
  emitPair(100, "AcDbRegAppTableRecord");
  emitPair(2, "ACAD");
  emitPair(70, "0");
  // Registered app id for survey-point identity XDATA (REQ-023).
  emitPair(0, "APPID");
  emitPair(5, hGoSurveyAppid);
  emitPair(100, "AcDbSymbolTableRecord");
  emitPair(100, "AcDbRegAppTableRecord");
  emitPair(2, "GOSURVEY");
  emitPair(70, "0");
  emitPair(0, "ENDTAB");

  emitPair(0, "TABLE");
  emitPair(2, "DIMSTYLE");
  emitPair(5, hDimTab);
  emitPair(100, "AcDbSymbolTable");
  emitPair(70, "1");
  emitPair(100, "AcDbDimStyleTable");
  emitPair(71, "1");
  emitPair(0, "DIMSTYLE");
  emitPair(105, hDimStd);
  emitPair(330, hDimTab);
  emitPair(100, "AcDbSymbolTableRecord");
  emitPair(100, "AcDbDimStyleTableRecord");
  emitPair(2, "Standard");
  emitPair(70, "0");
  emitPair(3, "");
  emitPair(40, "1.0");
  emitPair(41, "2.5");
  emitPair(42, "0.625");
  emitPair(43, "3.75");
  emitPair(44, "1.25");
  emitPair(45, "0.0");
  emitPair(46, "0.0");
  emitPair(47, "0.0");
  emitPair(48, "0.0");
  emitPair(140, "2.5");
  emitPair(141, "2.5");
  emitPair(142, "0.625");
  emitPair(143, "0.03937007874016");
  emitPair(144, "1.0");
  emitPair(145, "0.0");
  emitPair(146, "0.0");
  emitPair(147, "0.625");
  emitPair(148, "0.0");
  emitPair(71, "0");
  emitPair(72, "0");
  emitPair(73, "0");
  emitPair(74, "0");
  emitPair(75, "0");
  emitPair(0, "ENDTAB");

  emitPair(0, "TABLE");
  emitPair(2, "BLOCK_RECORD");
  emitPair(5, hBrTab);
  emitPair(100, "AcDbSymbolTable");
  emitPair(70, std::to_string(2 + dxfBlockDefIndices.size()));
  emitPair(0, "BLOCK_RECORD");
  emitPair(5, hBrModel);
  emitPair(100, "AcDbSymbolTableRecord");
  emitPair(100, "AcDbBlockTableRecord");
  emitPair(2, "*Model_Space");
  emitPair(70, "0");
  emitPair(280, "1");
  emitPair(281, "0");
  emitPair(0, "BLOCK_RECORD");
  emitPair(5, hBrPaper);
  emitPair(100, "AcDbSymbolTableRecord");
  emitPair(100, "AcDbBlockTableRecord");
  emitPair(2, "*Paper_Space");
  emitPair(70, "0");
  emitPair(280, "1");
  emitPair(281, "0");
  if (!paperH.empty())
    emitPair(340, DxfHex(paperH[0].layout));
  for (size_t i = 0; i < dxfBlockDefIndices.size(); ++i) {
    const CadBlockDefinition& def = st.drawing.blockDefs[dxfBlockDefIndices[i]];
    emitPair(0, "BLOCK_RECORD");
    emitPair(5, DxfHex(symBlockRecordBase + i));
    emitPair(330, hBrTab);
    emitPair(100, "AcDbSymbolTableRecord");
    emitPair(100, "AcDbBlockTableRecord");
    emitPair(2, def.name);
    emitPair(70, "0");
    emitPair(280, "1");
    emitPair(281, "0");
  }
  // Entity records are built here, once: the first layout's go in ENTITIES (as AutoCAD writes them),
  // every later layout's go inside its own BLOCK definition (AutoCAD puts them on the wrong sheet if
  // they are all in ENTITIES — measured with accoreconsole).
  std::vector<std::vector<DxfOutPair>> paperPairs(st.drawing.paperLayouts.size());
  size_t nPaperWritten = 0;
  size_t nPaperBlockRefsSkipped = 0;
  for (size_t li = 0; li < st.drawing.paperLayouts.size(); ++li) {
    uint64_t h = paperH[li].ent;
    DxfAppendPaperLayoutEntities(st, st.drawing.paperLayouts[li], DxfHex(paperH[li].br), layerRgbHint, layerHandleHex,
                                 dxfBlockDefNames, &h, &paperPairs[li], &nPaperWritten, &nPaperBlockRefsSkipped);
  }
  for (size_t li = 1; li < paperH.size(); ++li) {
    emitPair(0, "BLOCK_RECORD");
    emitPair(5, DxfHex(paperH[li].br));
    emitPair(100, "AcDbSymbolTableRecord");
    emitPair(100, "AcDbBlockTableRecord");
    emitPair(2, DxfPaperBlockName(li));
    emitPair(70, "0");
    emitPair(280, "1");
    emitPair(281, "0");
    emitPair(340, DxfHex(paperH[li].layout));
  }
  emitPair(0, "ENDTAB");

  emitPair(0, "ENDSEC");

  emitPair(0, "SECTION");
  emitPair(2, "BLOCKS");
  emitPair(0, "BLOCK");
  emitPair(5, hBlkM0);
  emitPair(330, hBrModel);
  emitPair(100, "AcDbEntity");
  emitPair(8, "0");
  emitPair(100, "AcDbBlockBegin");
  emitPair(2, "*Model_Space");
  emitPair(70, "0");
  emitPair(10, "0.0");
  emitPair(20, "0.0");
  emitPair(30, "0.0");
  emitPair(3, "*Model_Space");
  emitPair(0, "ENDBLK");
  emitPair(5, hBlkM1);
  emitPair(330, hBrModel);
  emitPair(100, "AcDbEntity");
  emitPair(8, "0");
  emitPair(100, "AcDbBlockEnd");
  emitPair(0, "BLOCK");
  emitPair(5, hBlkP0);
  emitPair(330, hBrPaper);
  emitPair(100, "AcDbEntity");
  emitPair(8, "0");
  emitPair(100, "AcDbBlockBegin");
  emitPair(2, "*Paper_Space");
  emitPair(70, "0");  // AutoCAD audits flag 1 here as an "invalid anonymous block"
  emitPair(10, "0.0");
  emitPair(20, "0.0");
  emitPair(30, "0.0");
  emitPair(3, "*Paper_Space");
  emitPair(0, "ENDBLK");
  emitPair(5, hBlkP1);
  emitPair(330, hBrPaper);
  emitPair(100, "AcDbEntity");
  emitPair(8, "0");
  emitPair(100, "AcDbBlockEnd");
  for (size_t li = 1; li < paperH.size(); ++li) {
    emitPair(0, "BLOCK");
    emitPair(5, DxfHex(paperH[li].b0));
    emitPair(330, DxfHex(paperH[li].br));
    emitPair(100, "AcDbEntity");
    emitPair(8, "0");
    emitPair(100, "AcDbBlockBegin");
    emitPair(2, DxfPaperBlockName(li));
    emitPair(70, "0");
    emitPair(10, "0.0");
    emitPair(20, "0.0");
    emitPair(30, "0.0");
    emitPair(3, DxfPaperBlockName(li));
    for (const DxfOutPair& pp : paperPairs[li])
      emitPair(pp.code, pp.value);
    emitPair(0, "ENDBLK");
    emitPair(5, DxfHex(paperH[li].b1));
    emitPair(330, DxfHex(paperH[li].br));
    emitPair(100, "AcDbEntity");
    emitPair(8, "0");
    emitPair(100, "AcDbBlockEnd");
  }
  for (size_t i = 0; i < dxfBlockDefIndices.size(); ++i) {
    const CadBlockDefinition& def = st.drawing.blockDefs[dxfBlockDefIndices[i]];
    const std::string recordHandle = dxfBlockRecordHandleByName[def.name];
    emitPair(0, "BLOCK");
    emitPair(5, DxfHex(userBlockHandleBase + 2ull * i));
    emitPair(330, recordHandle);
    emitPair(100, "AcDbEntity");
    emitPair(8, "0");
    emitPair(100, "AcDbBlockBegin");
    emitPair(2, def.name);
    emitPair(70, "0");
    emitPair(10, std::to_string(def.baseX));
    emitPair(20, std::to_string(def.baseY));
    emitPair(30, std::to_string(def.baseZ));
    emitPair(3, def.name);
    for (const DxfOutPair& pp : blockDefinitionPairs[i])
      emitPair(pp.code, pp.value);
    emitPair(0, "ENDBLK");
    emitPair(5, DxfHex(userBlockHandleBase + 2ull * i + 1ull));
    emitPair(330, recordHandle);
    emitPair(100, "AcDbEntity");
    emitPair(8, "0");
    emitPair(100, "AcDbBlockEnd");
  }
  emitPair(0, "ENDSEC");

  emitPair(0, "SECTION");
  emitPair(2, "ENTITIES");

  const double ox = st.drawing.worldDocumentOriginX;
  const double oy = st.drawing.worldDocumentOriginY;
  auto worldX = [&](double lx) { return static_cast<double>(lx) + ox; };
  auto worldY = [&](double ly) { return static_cast<double>(ly) + oy; };

  // Group 210 is written at FULL double precision, not through `std::to_string` like every other
  // number here (REQ-312). It is the one value in a DXF whose error is ANGULAR rather than
  // positional: the reader rebuilds the entity's whole coordinate frame from it, and an angular
  // error of dTheta moves a point R from the world origin by about R * dTheta. At state-plane
  // magnitude R is ~1e6, so the six decimals that are ample for a coordinate are not remotely
  // enough for a direction.
  //
  // Measured over 400,000 random normals with centres out to +/-2e6, worst case:
  //     six decimals (std::to_string)          65.4       ft   - fails REQ-101 by ~6500x
  //     %.9g          (round-trips a float)     0.009     ft   - inside +/-0.01, with no margin
  //     %.17g         (round-trips a double)    0.00000086 ft  - what this uses
  // %.9g is not enough because the READER parses to double: nine digits identify the float but not
  // the double the reader ends up holding, and that residual is an angle too.
  //
  // Flat curves never reach this - they emit the literal "0.0"/"0.0"/"1.0" below, unchanged, so no
  // existing DXF changes by a byte.
  auto extrusionText = [](double v) {
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%.17g", v);
    return std::string(buf);
  };

  // A curve's group 10/20/30 in the OCS its group 210 implies (REQ-312).
  //
  // Group 210 does not merely annotate a world point with a direction: it makes the entity's own
  // coordinates OBJECT-coordinate values, in the Arbitrary Axis Algorithm frame built from the
  // normal. Writing world coordinates alongside a non-+Z 210 would describe a different circle to
  // every other DXF consumer. `ucs::FromNormal` IS that algorithm (REQ-311, D-2026-08-31-e), and
  // for a +Z normal it returns the world axes exactly - so a flat curve's OCS point is its world
  // point, bit for bit, and the flat path below is unchanged.
  auto ocsPointOf = [](double wx, double wy, double wz, double nx, double ny, double nz) {
    ucs::Ucs frame;
    if (!ucs::FromNormal({0.0, 0.0, 0.0}, {nx, ny, nz}, &frame))
      return ray3d::Vec3{wx, wy, wz};  // refused upstream; never a silent garbage frame (REQ-201)
    return ucs::WorldToUcs(frame, {wx, wy, wz});
  };
  // Common DXF entity header: handle, model-space owner, AcDbEntity subclass, layer, linetype, color, lineweight, transparency.
  auto emitEntityHeader = [&](const char* hb, const std::string& layer8, const EntityAttributes& at,
                               int aci, const CadLayerRow* lyr) {
    emitPair(5, hb);
    emitPair(330, hBrModel);
    emitPair(100, "AcDbEntity");
    emitPair(8, layer8);
    emitPair(6, DxfExportEntityLtype6(at));
    emitPair(62, std::to_string(aci));
    emitPair(370, dxfEntityLineweight370Str(at));
    if (!at.plotStyleName.empty())
      emitPair(390, plotStyleHandleHex(at.plotStyleName));
    dxfEmitTransparency440IfNeeded(EffectiveEntityTransparency01(at, lyr));
  };

  uint64_t entHandle = entityHandleStart;
  for (size_t i = 0; i < nSeg; ++i) {
    char hb[24];
    std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
    // Written from the double store as it stands (ADR-054). A float copy here wrote 100.3333337 as
    // 100.333336 while the $EXTMIN/$EXTMAX sweep above used 100.333334 (issue #98's fixed point).
    const CadLineRecord ln = st.drawing.line(i);
    const double x0 = ln.x0;
    const double y0 = ln.y0;
    const double z0 = ln.z0;
    const double x1 = ln.x1;
    const double y1 = ln.y1;
    const double z1 = ln.z1;
    EntityAttributes at{};
    if (i < st.drawing.userLineAttrs.size())
      at = st.drawing.userLineAttrs[i];
    const uint32_t rgb =
        AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu;
    const int entAci = DxfNearestAciFromRgbPacked(rgb);

    const std::string layer8 = at.layer.empty() ? std::string("0") : at.layer;
    const CadLayerRow* lyr = FindLayerRowDxfExport(st, layer8);

    emitPair(0, "LINE");
    emitEntityHeader(hb, layer8, at, entAci, lyr);
    emitPair(100, "AcDbLine");
    emitPair(10, std::to_string(worldX(x0)));
    emitPair(20, std::to_string(worldY(y0)));
    emitPair(30, std::to_string(z0));
    emitPair(11, std::to_string(worldX(x1)));
    emitPair(21, std::to_string(worldY(y1)));
    emitPair(31, std::to_string(z1));
    emitPair(210, "0.0");
    emitPair(220, "0.0");
    emitPair(230, "1.0");
  }

  for (size_t ci = 0; ci < nCirc; ++ci) {
    char hb[24];
    std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
    EntityAttributes at{};
    if (ci < st.drawing.userCircleAttrs.size())
      at = st.drawing.userCircleAttrs[ci];
    const uint32_t rgb =
        AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu;
    const int entAci = DxfNearestAciFromRgbPacked(rgb);
    const CadCircleRecord circle = st.drawing.circle(ci);
    const float cx = static_cast<float>(circle.cx);
    const float cy = static_cast<float>(circle.cy);
    const float cz = static_cast<float>(circle.cz);
    const float rr = static_cast<float>(circle.r);

    const std::string layer8 = at.layer.empty() ? std::string("0") : at.layer;
    const CadLayerRow* lyr = FindLayerRowDxfExport(st, layer8);

    float cnx = kFlatNormalX;
    float cny = kFlatNormalY;
    float cnz = kFlatNormalZ;
    CircleNormalAt(st.drawing.userCircleNormals, ci, &cnx, &cny, &cnz);
    const bool circFlat = IsFlatNormal(cnx, cny, cnz);
    const ray3d::Vec3 p10 =
        circFlat ? ray3d::Vec3{worldX(cx), worldY(cy), static_cast<double>(cz)}
                 : ocsPointOf(worldX(cx), worldY(cy), static_cast<double>(cz), static_cast<double>(cnx),
                              static_cast<double>(cny), static_cast<double>(cnz));

    emitPair(0, "CIRCLE");
    emitEntityHeader(hb, layer8, at, entAci, lyr);
    emitPair(100, "AcDbCircle");
    emitPair(10, std::to_string(p10.x));
    emitPair(20, std::to_string(p10.y));
    emitPair(30, std::to_string(p10.z));  // elevation (REQ-057), absolute; OCS Z when tilted
    emitPair(40, std::to_string(static_cast<double>(rr)));
    if (circFlat) {
      emitPair(210, "0.0");
      emitPair(220, "0.0");
      emitPair(230, "1.0");
    } else {
      emitPair(210, extrusionText(static_cast<double>(cnx)));
      emitPair(220, extrusionText(static_cast<double>(cny)));
      emitPair(230, extrusionText(static_cast<double>(cnz)));
    }
  }

  // Arcs (#63). The exporter named `userArcs` nowhere, so every arc GoSurvey ever wrote to a DXF was
  // silently absent from the file — REQ-204's "an entity type silently dropped by an exporter with
  // no branch for it", found by the oracle written to find it.
  //
  // The angles themselves come from `DxfArcToWrite` — including the counter-clockwise direction
  // trap, which lives next to the code that handles it (issue #111).
  for (size_t ai = 0; ai < st.drawing.userArcs.size(); ++ai) {
    char hb[24];
    std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
    const CadArc& arc = st.drawing.userArcs[ai];
    EntityAttributes at{};
    if (ai < st.drawing.userArcAttrs.size())
      at = st.drawing.userArcAttrs[ai];
    const uint32_t rgb = AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu;
    const int entAci = DxfNearestAciFromRgbPacked(rgb);

    const std::string layer8 = at.layer.empty() ? std::string("0") : at.layer;
    const CadLayerRow* lyr = FindLayerRowDxfExport(st, layer8);

    // The one answer to what arc this file states — the same one the header extents above were
    // swept from (issue #111).
    const DxfArcAsWritten aw = DxfArcToWrite(arc);

    // Groups 50/51 need no adjustment for a tilted arc: `DxfArcToWrite` measures them in the arc's
    // own frame, `ucs::FromNormal(centre, normal)`, and the OCS shares that frame's AXES - it
    // differs only in where its origin sits, which an angle about the centre cannot see.
    const bool arcFlat = IsFlatNormal(arc.nx, arc.ny, arc.nz);
    const ray3d::Vec3 a10 =
        arcFlat ? ray3d::Vec3{worldX(arc.cx), worldY(arc.cy), static_cast<double>(arc.z)}
                : ocsPointOf(worldX(arc.cx), worldY(arc.cy), static_cast<double>(arc.z),
                             static_cast<double>(arc.nx), static_cast<double>(arc.ny),
                             static_cast<double>(arc.nz));

    emitPair(0, "ARC");
    emitEntityHeader(hb, layer8, at, entAci, lyr);
    emitPair(100, "AcDbCircle");
    emitPair(10, std::to_string(a10.x));
    emitPair(20, std::to_string(a10.y));
    emitPair(30, std::to_string(a10.z));  // elevation (REQ-057), absolute; OCS Z when tilted
    emitPair(40, std::to_string(static_cast<double>(arc.r)));
    if (arcFlat) {
      emitPair(210, "0.0");
      emitPair(220, "0.0");
      emitPair(230, "1.0");
    } else {
      emitPair(210, extrusionText(static_cast<double>(arc.nx)));
      emitPair(220, extrusionText(static_cast<double>(arc.ny)));
      emitPair(230, extrusionText(static_cast<double>(arc.nz)));
    }
    emitPair(100, "AcDbArc");
    emitPair(50, aw.startDeg);
    emitPair(51, aw.endDeg);
  }

  // Native SPLINE entities preserve the standard degree, knot, control, weight and fit arrays.
  for (size_t si = 0; si < st.drawing.cadSplines.size(); ++si) {
    const CadSpline& s = st.drawing.cadSplines[si];
    if (!spline::Validate(s).empty()) continue;
    char hb[24];
    std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
    EntityAttributes at{};
    if (si < st.drawing.cadSplineAttrs.size()) at = st.drawing.cadSplineAttrs[si];
    const uint32_t rgb = AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu;
    const int entAci = DxfNearestAciFromRgbPacked(rgb);
    const std::string layer8 = at.layer.empty() ? std::string("0") : at.layer;
    const CadLayerRow* lyr = FindLayerRowDxfExport(st, layer8);
    emitPair(0, "SPLINE");
    emitEntityHeader(hb, layer8, at, entAci, lyr);
    emitPair(100, "AcDbSpline");
    emitPair(70, std::to_string((s.periodic ? 3 : 0) | (!s.weights.empty() ? 4 : 0)));
    emitPair(71, std::to_string(s.degree));
    emitPair(72, std::to_string(s.knots.size()));
    emitPair(73, std::to_string(s.ctrl.size()));
    emitPair(74, std::to_string(s.fit.size()));
    for (double knot : s.knots) emitDoublePair(40, knot);
    for (size_t i = 0; i < s.ctrl.size(); ++i) {
      emitDoublePair(10, worldX(s.ctrl[i].x));
      emitDoublePair(20, worldY(s.ctrl[i].y));
      emitDoublePair(30, s.ctrl[i].z);
    }
    if (!s.weights.empty()) for (double weight : s.weights) emitDoublePair(41, weight);
    for (const auto& p : s.fit) {
      emitDoublePair(11, worldX(p.x));
      emitDoublePair(21, worldY(p.y));
      emitDoublePair(31, p.z);
    }
  }

  for (size_t pi = 0; pi < st.drawing.cadPoints.size(); ++pi) {
    const CadPoint& p = st.drawing.cadPoints[pi];
    char hb[24];
    std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
    EntityAttributes at{};
    if (pi < st.drawing.cadPointAttrs.size()) at = st.drawing.cadPointAttrs[pi];
    const uint32_t rgb = AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu;
    const int entAci = DxfNearestAciFromRgbPacked(rgb);
    const std::string layer8 = at.layer.empty() ? std::string("0") : at.layer;
    const CadLayerRow* lyr = FindLayerRowDxfExport(st, layer8);
    emitPair(0, "POINT");
    emitEntityHeader(hb, layer8, at, entAci, lyr);
    emitPair(100, "AcDbPoint");
    emitPair(10, std::to_string(worldX(p.x)));
    emitPair(20, std::to_string(worldY(p.y)));
    emitPair(30, std::to_string(p.z));
    emitPair(210, "0.0");
    emitPair(220, "0.0");
    emitPair(230, "1.0");
  }

  // Ellipses (#63), dropped the same way and by the same omission. Group 11/21/31 is the major-axis
  // ENDPOINT RELATIVE TO THE CENTRE — a vector, not a point — so it takes no document-origin shift,
  // unlike the centre above. `CadEllipse` holds no parameter range, so every ellipse it can describe
  // is a full one: 41/42 span exactly one turn. A trimmed ELLIPSE read from another program is
  // tessellated on import and never reaches this store (TASK-114 DEBT-1).
  for (size_t ei = 0; ei < st.drawing.userEllipses.size(); ++ei) {
    char hb[24];
    std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
    const CadEllipse& el = st.drawing.userEllipses[ei];
    EntityAttributes at{};
    if (ei < st.drawing.userEllAttrs.size())
      at = st.drawing.userEllAttrs[ei];
    const uint32_t rgb = AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu;
    const int entAci = DxfNearestAciFromRgbPacked(rgb);

    const std::string layer8 = at.layer.empty() ? std::string("0") : at.layer;
    const CadLayerRow* lyr = FindLayerRowDxfExport(st, layer8);

    emitPair(0, "ELLIPSE");
    emitEntityHeader(hb, layer8, at, entAci, lyr);
    emitPair(100, "AcDbEllipse");
    // The one answer to what ellipse this file states — the same one the header extents
    // above were swept from (issue #113).
    const DxfEllipseAsWritten ewEmit = DxfEllipseToWrite(el);
    emitPair(10, std::to_string(worldX(el.cx)));
    emitPair(20, std::to_string(worldY(el.cy)));
    emitPair(30, std::to_string(static_cast<double>(el.z)));  // elevation (REQ-057), absolute
    if (EllipseIsFlat(el)) {
      emitPair(11, std::to_string(static_cast<double>(ewEmit.majVx)));
      emitPair(21, std::to_string(static_cast<double>(ewEmit.majVy)));
      emitPair(31, "0.0");
      emitPair(210, "0.0");
      emitPair(220, "0.0");
      emitPair(230, "1.0");
    } else {
      // A tilted ellipse (GitHub #531). DXF states an ELLIPSE's centre (10/20/30) and its major axis
      // relative to that centre (11/21/31) in WORLD axes, with 210 naming the plane — unlike an
      // LWPOLYLINE, which is written in its own OCS. So the stored in-plane major axis is turned
      // back into world here, through the ellipse's own frame, and the normal is written as it is.
      const ucs::Ucs plane = CurvePlane(el);
      const ray3d::Vec3 centreW = ucs::PlaneToWorld(plane, ucs::Point2D{0.0, 0.0});
      const ray3d::Vec3 majW = ucs::PlaneToWorld(
          plane, ucs::Point2D{static_cast<double>(ewEmit.majVx), static_cast<double>(ewEmit.majVy)});
      emitPair(11, std::to_string(majW.x - centreW.x));
      emitPair(21, std::to_string(majW.y - centreW.y));
      emitPair(31, std::to_string(majW.z - centreW.z));
      emitPair(210, std::to_string(static_cast<double>(el.nx)));
      emitPair(220, std::to_string(static_cast<double>(el.ny)));
      emitPair(230, std::to_string(static_cast<double>(el.nz)));
    }
    emitPair(40, std::to_string(static_cast<double>(ewEmit.ratio)));
    // Groups 41/42 are the start and end parameter of the span actually drawn — a full turn for a
    // closed ellipse, which is what every ellipse was before an elliptical ARC could exist
    // (GitHub #520 follow-up). Written from the entity rather than assumed, or the arc of a cut that
    // runs off a pipe's end would export as the whole ellipse it was cut from.
    if (EllipseIsFullTurn(el)) {
      emitPair(41, "0.0");
      emitPair(42, std::to_string(2.0 * kPi));
    } else {
      emitPair(41, std::to_string(static_cast<double>(el.startRad)));
      emitPair(42, std::to_string(static_cast<double>(el.startRad) + static_cast<double>(el.sweepRad)));
    }
  }

  // Polylines — including every RECT, which is stored as a 4-vertex closed polyline (REQ-053). Before this
  // the exporter had no LWPOLYLINE branch at all, so polylines were dropped from the DXF without a word.
  size_t nPolyOut = 0;
  {
    // Writes vertices [vStart, vEndIncl] of a polyline as one LWPOLYLINE, `closed` decided by the
    // caller (the whole-polyline path passes the real flag; a split-off run is never closed — REQ-325
    // / ADR-053 increment 4 does not attempt to preserve closure through a tilted-segment split).
    // Bulge is carried for whichever straight/flat-curved vertices fall in this range; a tilted one
    // never does, by construction of the caller that decides the range.
    // The world vertices of a run, and the plane they lie in — what decides HOW the run is written
    // (GitHub #521). Three answers: flat (every Z the same), planar on some other plane, or not
    // planar at all.
    struct RunPlane {
      bool flat = false;        ///< every vertex at one Z: the LWPOLYLINE this writer always wrote
      bool planar = false;      ///< all vertices within tolerance of one plane
      ray3d::Vec3 normal{0, 0, 1};
    };
    auto runWorldVerts = [&](int vStart, int vEndIncl) {
      std::vector<ray3d::Vec3> w;
      w.reserve(static_cast<size_t>(vEndIncl - vStart + 1));
      for (int vi = vStart; vi <= vEndIncl; ++vi)
        w.push_back(ray3d::Vec3{worldX(st.drawing.vertex(static_cast<size_t>(vi)).x),
                                worldY(st.drawing.vertex(static_cast<size_t>(vi)).y),
                                static_cast<double>(st.drawing.vertex(static_cast<size_t>(vi)).z)});
      return w;
    };
    /// \p curvedOutOfPlane says a segment of this run turns in a plane that is not level — a circle
    /// standing on edge has both its VERTICES at one Z while the arc between them rises out of XY,
    /// so vertex heights alone cannot answer "is this flat?" (GitHub #521).
    auto classifyRunPlane = [&](const std::vector<ray3d::Vec3>& w, const ray3d::Vec3& preferred,
                                bool curvedOutOfPlane) {
      RunPlane rp;
      if (w.size() < 2)
        return rp;
      double zMin = w[0].z, zMax = w[0].z, size = 0.0;
      for (const ray3d::Vec3& p : w) {
        zMin = std::min(zMin, p.z);
        zMax = std::max(zMax, p.z);
        size = std::max(size, ray3d::Length(ray3d::Sub(p, w[0])));
      }
      const double tol = std::max(1e-7 * std::max(size, 1.0), 1e-9);
      if (zMax - zMin <= tol && !curvedOutOfPlane) {
        rp.flat = true;
        rp.planar = true;
        rp.normal = ray3d::Vec3{0, 0, 1};
        return rp;
      }
      // The polyline's own stored normal is preferred when it has one (a SECTION outline carries its
      // cut plane, REQ-325), because it is the exact plane rather than one re-derived from rounded
      // vertices. Newell's normal otherwise, which needs no three points chosen by hand.
      ray3d::Vec3 n = preferred;
      if (!(ray3d::Length(n) > 1e-12)) {
        ray3d::Vec3 acc{};
        for (size_t i = 0; i < w.size(); ++i) {
          const ray3d::Vec3& a = w[i];
          const ray3d::Vec3& b = w[(i + 1) % w.size()];
          acc.x += (a.y - b.y) * (a.z + b.z);
          acc.y += (a.z - b.z) * (a.x + b.x);
          acc.z += (a.x - b.x) * (a.y + b.y);
        }
        n = acc;
      }
      if (!(ray3d::Length(n) > 1e-12))
        return rp;  // collinear and not level: no plane to name, so it goes out as a 3D polyline
      n = ray3d::Normalize(n);
      for (const ray3d::Vec3& p : w)
        if (std::fabs(ray3d::Dot(ray3d::Sub(p, w[0]), n)) > tol)
          return rp;  // genuinely 3D
      if (std::fabs(std::fabs(n.z) - 1.0) <= 1e-12 && !curvedOutOfPlane) {
        rp.flat = true;  // a level plane IS the flat case, whichever way the normal was derived
        rp.planar = true;
        rp.normal = ray3d::Vec3{0, 0, 1};
        return rp;
      }
      rp.planar = true;
      rp.normal = n;
      return rp;
    };

    /// A run that is planar but NOT level: one LWPOLYLINE in its own OCS, which is how AutoCAD
    /// writes it and what round-trips exactly (GitHub #521). Before this, group 38 took the first
    /// vertex's Z, the extrusion stayed (0,0,1) and the vertices were the XY projection — a vertical
    /// section came back as a zero-area sliver.
    auto emitPolylineRunOcs = [&](int vStart, int vEndIncl, bool closed, const EntityAttributes& at,
                                  const std::vector<ray3d::Vec3>& w, const ray3d::Vec3& normal) {
      const uint32_t rgb = AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu;
      const std::string layer8 = at.layer.empty() ? std::string("0") : at.layer;
      const CadLayerRow* lyr = FindLayerRowDxfExport(st, layer8);
      char hb[24];
      std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
      DxfLwPolylineRecord rec;
      rec.handleHex = hb;
      rec.ownerHandleHex = hBrModel;
      rec.layer = layer8;
      rec.linetype = DxfExportEntityLtype6(at);
      rec.colorAci = std::to_string(DxfNearestAciFromRgbPacked(rgb));
      rec.lineweight370 = dxfEntityLineweight370Str(at);
      rec.hasTransparency =
          dxfTransparency440Str(EffectiveEntityTransparency01(at, lyr), &rec.transparency440);
      rec.closed = closed;
      rec.extrusionX = std::to_string(normal.x);
      rec.extrusionY = std::to_string(normal.y);
      rec.extrusionZ = std::to_string(normal.z);
      double elev = 0.0;
      rec.vertices.reserve(w.size());
      for (size_t i = 0; i < w.size(); ++i) {
        ray3d::Vec3 o{};
        if (!DxfWorldToOcs(w[i].x, w[i].y, w[i].z, normal.x, normal.y, normal.z, &o))
          return false;
        if (i == 0)
          elev = o.z;
        rec.vertices.emplace_back(std::to_string(o.x), std::to_string(o.y));
      }
      rec.elevation38 = std::to_string(elev);
      bool anyBulge = false;
      for (int vi = vStart; vi <= vEndIncl && vi < static_cast<int>(st.drawing.userPolylineVertsBulge.size()); ++vi)
        if (st.drawing.userPolylineVertsBulge[static_cast<size_t>(vi)] != 0.0f) { anyBulge = true; break; }
      if (anyBulge) {
        rec.bulges.reserve(w.size());
        for (int vi = vStart; vi <= vEndIncl; ++vi) {
          const float b = vi < static_cast<int>(st.drawing.userPolylineVertsBulge.size())
                              ? st.drawing.userPolylineVertsBulge[static_cast<size_t>(vi)] : 0.0f;
          rec.bulges.push_back(b == 0.0f ? std::string("0") : std::to_string(static_cast<double>(b)));
        }
      }
      emitLwPolylineRecord(rec);
      ++nPolyOut;
      return true;
    };

    /// A run that is not planar at all: the 3D `POLYLINE` / `VERTEX` / `SEQEND` triple, the only DXF
    /// entity that carries a Z per vertex (GitHub #521). Group 70 bit 8 marks it 3D; a 3D polyline
    /// has no bulge, so a curved segment cannot arrive here — one that is curved is planar by
    /// construction and took the OCS path above.
    auto emitPolyline3d = [&](bool closed, const EntityAttributes& at, const std::vector<ray3d::Vec3>& w) {
      const uint32_t rgb = AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu;
      const std::string layer8 = at.layer.empty() ? std::string("0") : at.layer;
      const CadLayerRow* lyr = FindLayerRowDxfExport(st, layer8);
      std::string transparency;
      const bool hasTransparency =
          dxfTransparency440Str(EffectiveEntityTransparency01(at, lyr), &transparency);
      const std::string ltype = DxfExportEntityLtype6(at);
      const std::string aci = std::to_string(DxfNearestAciFromRgbPacked(rgb));
      const std::string lw370 = dxfEntityLineweight370Str(at);
      char hb[24];
      std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
      emitPair(0, "POLYLINE");
      emitPair(5, hb);
      emitPair(330, hBrModel);
      emitPair(100, "AcDbEntity");
      emitPair(8, layer8);
      emitPair(6, ltype);
      emitPair(62, aci);
      emitPair(370, lw370);
      if (hasTransparency)
        emitPair(440, transparency);
      emitPair(100, "AcDb3dPolyline");
      emitPair(66, "1");  // vertices follow
      emitPair(10, "0.0");
      emitPair(20, "0.0");
      emitPair(30, "0.0");
      emitPair(70, closed ? "9" : "8");  // bit 8: 3D polyline; bit 1: closed
      for (const ray3d::Vec3& p : w) {
        char vhb[24];
        std::snprintf(vhb, sizeof(vhb), "%llX", static_cast<unsigned long long>(entHandle++));
        emitPair(0, "VERTEX");
        emitPair(5, vhb);
        emitPair(330, hb);
        emitPair(100, "AcDbEntity");
        emitPair(8, layer8);
        emitPair(100, "AcDbVertex");
        emitPair(100, "AcDb3dPolylineVertex");
        emitPair(10, std::to_string(p.x));
        emitPair(20, std::to_string(p.y));
        emitPair(30, std::to_string(p.z));
        emitPair(70, "32");  // bit 32: a 3D polyline vertex
      }
      char shb[24];
      std::snprintf(shb, sizeof(shb), "%llX", static_cast<unsigned long long>(entHandle++));
      emitPair(0, "SEQEND");
      emitPair(5, shb);
      emitPair(330, hb);
      emitPair(100, "AcDbEntity");
      emitPair(8, layer8);
      ++nPolyOut;
    };

    auto emitPolylineRun = [&](int vStart, int vEndIncl, bool closed, const EntityAttributes& at) {
      if (vEndIncl - vStart < 1)
        return;
      // GitHub #521: a run that is not level is written in its own plane (or as a 3D polyline),
      // instead of being flattened onto XY at the first vertex's elevation.
      {
        const std::vector<ray3d::Vec3> w = runWorldVerts(vStart, vEndIncl);
        ray3d::Vec3 stored{};
        bool curved = false;
        for (int vi = vStart; vi <= vEndIncl; ++vi) {
          const size_t k = static_cast<size_t>(vi) * 3;
          if (k + 2 >= st.drawing.userPolylineVertsNormal.size())
            continue;
          if (IsFlatNormal(st.drawing.userPolylineVertsNormal[k], st.drawing.userPolylineVertsNormal[k + 1],
                           st.drawing.userPolylineVertsNormal[k + 2]))
            continue;
          stored = ray3d::Vec3{st.drawing.userPolylineVertsNormal[k], st.drawing.userPolylineVertsNormal[k + 1],
                               st.drawing.userPolylineVertsNormal[k + 2]};
          if (vi < static_cast<int>(st.drawing.userPolylineVertsBulge.size()) &&
              st.drawing.userPolylineVertsBulge[static_cast<size_t>(vi)] != 0.0f)
            curved = true;  // an arc that turns out of the level plane (GitHub #521)
        }
        const RunPlane rp = classifyRunPlane(w, stored, curved);
        if (!rp.flat) {
          if (rp.planar && emitPolylineRunOcs(vStart, vEndIncl, closed, at, w, rp.normal))
            return;
          emitPolyline3d(closed, at, w);
          return;
        }
      }
      const uint32_t rgb = AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu;
      const std::string layer8 = at.layer.empty() ? std::string("0") : at.layer;
      const CadLayerRow* lyr = FindLayerRowDxfExport(st, layer8);
      char hb[24];
      std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
      DxfLwPolylineRecord rec;
      rec.handleHex = hb;
      rec.ownerHandleHex = hBrModel;
      rec.layer = layer8;
      rec.linetype = DxfExportEntityLtype6(at);
      rec.colorAci = std::to_string(DxfNearestAciFromRgbPacked(rgb));
      rec.lineweight370 = dxfEntityLineweight370Str(at);
      rec.hasTransparency =
          dxfTransparency440Str(EffectiveEntityTransparency01(at, lyr), &rec.transparency440);
      rec.closed = closed;
      // LWPOLYLINE carries ONE elevation (group 38) for the whole polyline, so a genuinely 3D
      // polyline cannot round-trip through it — the first vertex's Z is written and the rest are
      // dropped. Recorded as technical debt in the TASK-034 log: carrying per-vertex Z needs the
      // 3D POLYLINE/VERTEX entity pair, which is its own change.
      rec.elevation38 = std::to_string(static_cast<double>(st.drawing.vertex(static_cast<size_t>(vStart)).z));
      rec.vertices.reserve(static_cast<size_t>(vEndIncl - vStart + 1));
      for (int vi = vStart; vi <= vEndIncl; ++vi)
        rec.vertices.emplace_back(std::to_string(worldX(st.drawing.vertex(static_cast<size_t>(vi)).x)),
                                  std::to_string(worldY(st.drawing.vertex(static_cast<size_t>(vi)).y)));
      // REQ-316 / ADR-047: per-vertex bulge (group 42). Only emitted when this run has any curved
      // segment; a straight run writes no group 42 and round-trips exactly as before.
      {
        bool anyBulge = false;
        for (int vi = vStart; vi <= vEndIncl && vi < static_cast<int>(st.drawing.userPolylineVertsBulge.size()); ++vi)
          if (st.drawing.userPolylineVertsBulge[static_cast<size_t>(vi)] != 0.0f) { anyBulge = true; break; }
        if (anyBulge) {
          rec.bulges.reserve(static_cast<size_t>(vEndIncl - vStart + 1));
          for (int vi = vStart; vi <= vEndIncl; ++vi) {
            const float b = vi < static_cast<int>(st.drawing.userPolylineVertsBulge.size())
                                ? st.drawing.userPolylineVertsBulge[static_cast<size_t>(vi)] : 0.0f;
            rec.bulges.push_back(b == 0.0f ? std::string("0") : std::to_string(static_cast<double>(b)));
          }
        }
      }
      emitLwPolylineRecord(rec);
      ++nPolyOut;
    };

    // REQ-325 / ADR-053 increment 4: writes one tilted curved segment (a `CadArc` derived from its
    // two polyline vertices, not a stored entity) as its own ARC, reusing the exact tilted-ARC
    // groups the real userArcs loop above writes — so a re-imported file, re-`JOIN`ed, produces the
    // identical plane REQ-312's own math already trusts.
    auto emitSyntheticArc = [&](const CadArc& arc, const EntityAttributes& at) {
      char hb[24];
      std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
      const uint32_t rgb = AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu;
      const int entAci = DxfNearestAciFromRgbPacked(rgb);
      const std::string layer8 = at.layer.empty() ? std::string("0") : at.layer;
      const CadLayerRow* lyr = FindLayerRowDxfExport(st, layer8);
      const DxfArcAsWritten aw = DxfArcToWrite(arc);
      const bool arcFlat = IsFlatNormal(arc.nx, arc.ny, arc.nz);
      const ray3d::Vec3 a10 =
          arcFlat ? ray3d::Vec3{worldX(arc.cx), worldY(arc.cy), static_cast<double>(arc.z)}
                  : ocsPointOf(worldX(arc.cx), worldY(arc.cy), static_cast<double>(arc.z),
                               static_cast<double>(arc.nx), static_cast<double>(arc.ny),
                               static_cast<double>(arc.nz));
      emitPair(0, "ARC");
      emitEntityHeader(hb, layer8, at, entAci, lyr);
      emitPair(100, "AcDbCircle");
      emitPair(10, std::to_string(a10.x));
      emitPair(20, std::to_string(a10.y));
      emitPair(30, std::to_string(a10.z));
      emitPair(40, std::to_string(static_cast<double>(arc.r)));
      if (arcFlat) {
        emitPair(210, "0.0");
        emitPair(220, "0.0");
        emitPair(230, "1.0");
      } else {
        emitPair(210, extrusionText(static_cast<double>(arc.nx)));
        emitPair(220, extrusionText(static_cast<double>(arc.ny)));
        emitPair(230, extrusionText(static_cast<double>(arc.nz)));
      }
      emitPair(100, "AcDbArc");
      emitPair(50, aw.startDeg);
      emitPair(51, aw.endDeg);
    };

    // REQ-325 / ADR-053 (shared helper): the same construction now lives in
    // PolylineTiltedArc.hpp so DXF and DWG cannot disagree.
    auto buildTiltedSegmentArc = [&](int ia, int ib, float bulge, float nx, float ny, float nz,
                                     CadArc* out) -> bool {
      const ray3d::Vec3 pA{st.drawing.vertex(ia).x,
                           st.drawing.vertex(ia).y,
                           st.drawing.vertex(ia).z};
      const ray3d::Vec3 pB{st.drawing.vertex(ib).x,
                           st.drawing.vertex(ib).y,
                           st.drawing.vertex(ib).z};
      return BuildTiltedPolylineSegmentArc(pA, pB, static_cast<double>(bulge),
                                           ray3d::Vec3{static_cast<double>(nx), static_cast<double>(ny),
                                                       static_cast<double>(nz)},
                                           out);
    };

    const int polyCount =
        static_cast<int>(st.drawing.userPolylineOffsets.size() > 0 ? st.drawing.userPolylineOffsets.size() - 1 : 0);
    for (int pi = 0; pi < polyCount; ++pi) {
      const int v0 = st.drawing.userPolylineOffsets[static_cast<size_t>(pi)];
      const int v1 = st.drawing.userPolylineOffsets[static_cast<size_t>(pi + 1)];
      if (v1 - v0 < 2)
        continue;
      EntityAttributes at{};
      if (static_cast<size_t>(pi) < st.drawing.userPolylineAttrs.size())
        at = st.drawing.userPolylineAttrs[static_cast<size_t>(pi)];
      const bool closed = static_cast<size_t>(pi) < st.drawing.userPolylineClosed.size() &&
                          st.drawing.userPolylineClosed[static_cast<size_t>(pi)] != 0;

      auto normalAt = [&](int vi, float* nx, float* ny, float* nz) {
        const size_t k = static_cast<size_t>(vi) * 3;
        if (k + 2 < st.drawing.userPolylineVertsNormal.size()) {
          *nx = st.drawing.userPolylineVertsNormal[k];
          *ny = st.drawing.userPolylineVertsNormal[k + 1];
          *nz = st.drawing.userPolylineVertsNormal[k + 2];
        } else {
          *nx = 0.f; *ny = 0.f; *nz = 1.f;
        }
      };
      auto bulgeAt = [&](int vi) -> float {
        return static_cast<size_t>(vi) < st.drawing.userPolylineVertsBulge.size()
                   ? st.drawing.userPolylineVertsBulge[static_cast<size_t>(vi)] : 0.f;
      };
      auto isTiltedEdge = [&](int vi) {
        float nx = 0.f, ny = 0.f, nz = 1.f;
        normalAt(vi, &nx, &ny, &nz);
        return bulgeAt(vi) != 0.f && !IsFlatNormal(nx, ny, nz);
      };

      bool hasTilted = false;
      for (int vi = v0; vi + 1 < v1; ++vi)
        if (isTiltedEdge(vi)) { hasTilted = true; break; }
      if (closed && v1 - v0 >= 2 && isTiltedEdge(v1 - 1))
        hasTilted = true;

      if (!hasTilted) {
        // Unchanged path — byte-identical to before REQ-325.
        emitPolylineRun(v0, v1 - 1, closed, at);
        continue;
      }

      // GitHub #521: a polyline whose curved segments all turn in ONE plane, with every vertex on
      // it, is that plane's own LWPOLYLINE — written in its OCS, bulges and closure intact. A
      // sphere's vertical section is exactly this: a circle standing on edge. Splitting it into
      // ARCs (below) keeps the shape but loses the polyline, which is what ADR-053 (e) called out
      // as the cost of the split; in this case the cost is now avoidable.
      {
        bool oneP1ane = true;
        float n0x = 0.f, n0y = 0.f, n0z = 1.f;
        normalAt(v0, &n0x, &n0y, &n0z);
        for (int vi = v0; vi < v1 && oneP1ane; ++vi) {
          float nx = 0.f, ny = 0.f, nz = 1.f;
          normalAt(vi, &nx, &ny, &nz);
          if (bulgeAt(vi) == 0.f)
            continue;  // a straight segment turns in no plane of its own
          const ray3d::Vec3 a{n0x, n0y, n0z};
          const ray3d::Vec3 b{nx, ny, nz};
          if (ray3d::Length(ray3d::Cross(a, b)) > 1e-6)
            oneP1ane = false;
        }
        if (oneP1ane) {
          const std::vector<ray3d::Vec3> w = runWorldVerts(v0, v1 - 1);
          const RunPlane rp = classifyRunPlane(w, ray3d::Vec3{n0x, n0y, n0z}, /*curvedOutOfPlane=*/true);
          if (rp.planar && !rp.flat) {
            emitPolylineRun(v0, v1 - 1, closed, at);
            continue;
          }
        }
      }

      // REQ-325 / ADR-053 increment 4: split at each tilted edge into flat runs (their own
      // LWPOLYLINE) plus one ARC per tilted segment. The closing wrap edge, if tilted, is handled
      // the same way as any other edge — closure itself is not preserved through a split (documented
      // in ADR-053 (e)).
      int runStart = v0;
      for (int vi = v0; vi + 1 < v1; ++vi) {
        if (!isTiltedEdge(vi))
          continue;
        emitPolylineRun(runStart, vi, false, at);
        CadArc arc{};
        float nx = 0.f, ny = 0.f, nz = 1.f;
        normalAt(vi, &nx, &ny, &nz);
        if (buildTiltedSegmentArc(vi, vi + 1, bulgeAt(vi), nx, ny, nz, &arc))
          emitSyntheticArc(arc, at);
        runStart = vi + 1;
      }
      if (closed && v1 - v0 >= 2 && isTiltedEdge(v1 - 1)) {
        emitPolylineRun(runStart, v1 - 1, false, at);
        CadArc arc{};
        float nx = 0.f, ny = 0.f, nz = 1.f;
        normalAt(v1 - 1, &nx, &ny, &nz);
        if (buildTiltedSegmentArc(v1 - 1, v0, bulgeAt(v1 - 1), nx, ny, nz, &arc))
          emitSyntheticArc(arc, at);
      } else {
        emitPolylineRun(runStart, v1 - 1, false, at);
      }
    }
  }

  size_t nPointOut = 0;
  for (const SurveyPoint& p : st.drawing.surveyPoints) {
    char hb[24];
    std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
    EntityAttributes at{};
    at.layer = p.layer.empty() ? std::string("0") : p.layer;
    at.color = "ByLayer";
    const uint32_t rgb = AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu;
    const int entAci = DxfNearestAciFromRgbPacked(rgb);
    const std::string layer = at.layer;
    const CadLayerRow* lyr = FindLayerRowDxfExport(st, layer);

    emitPair(0, "POINT");
    emitEntityHeader(hb, layer, at, entAci, lyr);
    emitPair(100, "AcDbPoint");
    emitPair(10, std::to_string(worldX(p.easting)));
    emitPair(20, std::to_string(worldY(p.northing)));
    emitPair(30, std::to_string(static_cast<double>(p.elevation)));
    emitPair(39, "0.0");
    emitPair(210, "0.0");
    emitPair(220, "0.0");
    emitPair(230, "1.0");
    // Survey-point identity XDATA (REQ-023, ADR-005): id, label style, description.
    // Coordinates stay in 10/20/30 and layer in 8; a reader that ignores the
    // GOSURVEY app id still sees a valid POINT.
    {
      auto flatten = [](std::string s) {
        for (char& c : s)
          if (c == '\r' || c == '\n') c = ' ';
        if (s.size() > 255) s.resize(255);  // XDATA string limit
        return s;
      };
      emitPair(1001, "GOSURVEY");
      emitPair(1071, std::to_string(p.id));
      emitPair(1070, std::to_string(static_cast<int>(p.labelStyle)));
      // Two 1000 strings, distinguished by ORDER: first = description, second = raw description
      // (REQ-066). 1000 is the only general string code XDATA offers, so position is the only
      // discriminator available; the reader counts them the same way. A pre-REQ-066 file emits one,
      // which is why an old DXF loads with rawDescription empty rather than misreading the
      // description as a field code.
      emitPair(1000, flatten(p.description));
      emitPair(1000, flatten(p.rawDescription));
    }
    ++nPointOut;
  }

  auto sanitizeDxfText = [](std::string t) {
    for (char& c : t) {
      if (c == '\r' || c == '\n')
        c = ' ';
    }
    return t;
  };

  size_t nTextOut = 0;
  size_t nMtextOut = 0;
  size_t nDimExplodedLines = 0;
  for (size_t ai = 0; ai < st.drawing.cadAnnotations.size(); ++ai) {
    const CadAnnotation& an = st.drawing.cadAnnotations[ai];
    EntityAttributes at{};
    if (ai < st.drawing.cadAnnotationAttrs.size())
      at = st.drawing.cadAnnotationAttrs[ai];
    const uint32_t rgb =
        AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu;
    const int entAci = DxfNearestAciFromRgbPacked(rgb);
    const std::string layer = at.layer.empty() ? std::string("0") : at.layer;
    const CadLayerRow* annLyr = FindLayerRowDxfExport(st, layer);

    if (an.kind == CadAnnotation::Kind::Text) {
      char hb[24];
      std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
      // Underline round-trips through the AutoCAD %%u toggle.
      const std::string txt = (an.underline ? std::string("%%u") : std::string()) + sanitizeDxfText(an.text);
      const double rotRad = static_cast<double>(an.rotationRad);
      const double hWorld = static_cast<double>(CadAnnotationHeightWorld(an, st.drawing.modelUnitsPerPlottedInch));
      // Record layout (incl. the mandatory second AcDbText subclass) lives in DxfEntityEmit.hpp
      // so it can be unit-tested without the GUI stack — see that header for why.
      DxfTextRecord rec;
      rec.handleHex = hb;
      rec.ownerHandleHex = hBrModel;
      rec.layer = layer;
      rec.linetype = DxfExportEntityLtype6(at);
      rec.colorAci = std::to_string(entAci);
      rec.lineweight370 = dxfEntityLineweight370Str(at);
      rec.hasTransparency = dxfTransparency440Str(EffectiveEntityTransparency01(at, annLyr),
                                                  &rec.transparency440);
      // A model TEXT's insertion is its baseline, DXF group 10/20.
      rec.x = std::to_string(static_cast<double>(an.insX));
      rec.y = std::to_string(static_cast<double>(an.insY));
      rec.z = std::to_string(static_cast<double>(an.insZ));  // elevation (REQ-057)
      rec.height = std::to_string(hWorld);
      rec.text = txt;
      rec.rotationDeg = std::to_string(rotRad * (180.0 / kPi)); // DXF group 50 is DEGREES
      if (CadAnnotationTilted(an)) {
        // A tilted TEXT (issue #1700): groups 10/20/30 and 50 in its OCS, the frame of group 210.
        // The baseline point is mapped into the drawing (world coordinates), then into the OCS.
        const ray3d::Vec3 base = CadAnnotationPlaneToLocal(an, an.insX, an.insY);
        const ray3d::Vec3 world{worldX(base.x), worldY(base.y), base.z};
        const ucs::Ucs ocs = CadAnnotationPlaneAxes(an);
        const ray3d::Vec3 q = ucs::WorldToUcs(ocs, world);
        rec.x = std::to_string(q.x);
        rec.y = std::to_string(q.y);
        rec.z = std::to_string(q.z);
        rec.extrusionX = extrusionText(static_cast<double>(an.nx));
        rec.extrusionY = extrusionText(static_cast<double>(an.ny));
        rec.extrusionZ = extrusionText(static_cast<double>(an.nz));
      }
      emitTextRecord(rec);
      ++nTextOut;
    } else if (an.kind == CadAnnotation::Kind::Table && an.tableCols > 0) {
      std::vector<CadTableCellRect> cells;
      CadTableLayoutCells(an.boxMinX, an.boxMinY, an.boxMaxX, an.boxMaxY, an.tableCols, an.tableCells, &cells);
      const double hWorld = static_cast<double>(CadAnnotationHeightWorld(an, st.drawing.modelUnitsPerPlottedInch));
      for (size_t ci = 0; ci < cells.size() && ci < an.tableCells.size(); ++ci) {
        char hb[24];
        std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
        DxfTextRecord rec;
        rec.handleHex = hb;
        rec.ownerHandleHex = hBrModel;
        rec.layer = layer;
        rec.linetype = DxfExportEntityLtype6(at);
        rec.colorAci = std::to_string(entAci);
        rec.lineweight370 = dxfEntityLineweight370Str(at);
        rec.hasTransparency = dxfTransparency440Str(EffectiveEntityTransparency01(at, annLyr),
                                                    &rec.transparency440);
        rec.x = std::to_string(worldX(cells[ci].x0));
        rec.y = std::to_string(worldY(static_cast<float>(static_cast<double>(cells[ci].y1) - hWorld)));
        rec.z = std::to_string(static_cast<double>(an.insZ));
        rec.height = std::to_string(hWorld);
        rec.text = sanitizeDxfText(an.tableCells[ci]);
        rec.rotationDeg = "0";
        emitTextRecord(rec);
        ++nTextOut;
      }
    } else if (CadAnnotationIsDimension(an)) {
      CadDimWorldStrokes strokes;
      const auto& dimensionStyle = CadDimensionStyleForAnnotation(st, an);
      const CadDimStrokeParams dxfDimParams = dxfDimParamsFor(an, dimensionStyle);
      if (!CadDimBuildWorldStrokes(an, dxfDimParams, &strokes))
        continue;
      char labelHandle[24];
      std::snprintf(labelHandle, sizeof(labelHandle), "%llX",
                    static_cast<unsigned long long>(entHandle + strokes.segs.size()));
      auto emitLine = [&](float x0, float y0, float x1, float y1) {
        char hb[24];
        std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
        emitPair(0, "LINE");
        emitEntityHeader(hb, layer, at, entAci, annLyr);
        emitPair(100, "AcDbLine");
        // A dimension's strokes sit on the dimension's own plane (REQ-057): at its elevation in plan,
        // in its tilted plane otherwise (issue #1700). Written in the drawing's world coordinates.
        const ray3d::Vec3 p0 = CadAnnotationPlaneToLocal(an, x0, y0);
        const ray3d::Vec3 p1 = CadAnnotationPlaneToLocal(an, x1, y1);
        emitPair(10, std::to_string(worldX(p0.x)));
        emitPair(20, std::to_string(worldY(p0.y)));
        emitPair(30, std::to_string(p0.z));
        emitPair(11, std::to_string(worldX(p1.x)));
        emitPair(21, std::to_string(worldY(p1.y)));
        emitPair(31, std::to_string(p1.z));
        emitPair(210, "0.0");
        emitPair(220, "0.0");
        emitPair(230, "1.0");
        emitPair(1001, "GOSURVEY");
        emitPair(1000, dxf_dimension::kMarker);
        emitPair(1000, labelHandle);
        ++nDimExplodedLines;
      };
      // Every stroke, including the arrowhead outlines. The stroke module emits each arrowhead as
      // three Arrow-kind segments in strokes.segs (and insets the dimension line by the arrow length
      // at each end, so dropping them would leave a visible gap where the head belongs). strokes.arrows
      // carries the same three edges as a triangle for a filled renderer; emitting it here too would
      // just double every arrowhead line. A filled head would want a DXF SOLID, which this writer has
      // no other use for - the outline reads correctly at every scale and stays within LINE + TEXT.
      for (const CadDimWorldSeg& sg : strokes.segs)
        emitLine(sg.x0, sg.y0, sg.x1, sg.y1);
      char hb[24];
      std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
      const std::string txt = sanitizeDxfText(an.text);
      DxfTextRecord rec;
      rec.handleHex = hb;
      rec.ownerHandleHex = hBrModel;
      rec.layer = layer;
      rec.linetype = DxfExportEntityLtype6(at);
      rec.colorAci = std::to_string(entAci);
      rec.lineweight370 = dxfEntityLineweight370Str(at);
      rec.hasTransparency = dxfTransparency440Str(EffectiveEntityTransparency01(at, annLyr),
                                                  &rec.transparency440);
      // The label goes where the stroke module puts it, not at the raw insertion point: for an
      // angular dimension those differ, the label riding the arc rather than sitting at insX/insY.
      rec.x = std::to_string(worldX(strokes.labelX));
      rec.y = std::to_string(worldY(strokes.labelY));
      rec.z = std::to_string(static_cast<double>(an.insZ));  // elevation (REQ-057)
      if (CadAnnotationTilted(an)) {
        // A tilted dimension's label (issue #1700): groups 10/20/30 and 50 in the OCS of group 210.
        const ray3d::Vec3 lp = CadAnnotationPlaneToLocal(an, strokes.labelX, strokes.labelY);
        const ray3d::Vec3 q = ucs::WorldToUcs(CadAnnotationPlaneAxes(an), {worldX(lp.x), worldY(lp.y), lp.z});
        rec.x = std::to_string(q.x);
        rec.y = std::to_string(q.y);
        rec.z = std::to_string(q.z);
        rec.extrusionX = extrusionText(static_cast<double>(an.nx));
        rec.extrusionY = extrusionText(static_cast<double>(an.ny));
        rec.extrusionZ = extrusionText(static_cast<double>(an.nz));
      }
      rec.height = std::to_string(static_cast<double>(
          CadDimTextHeightWorld(an, &dimensionStyle, dxfDimParams.modelUnitsPerPlottedInch)));  // issue #1676
      rec.text = txt;
      rec.rotationDeg =
          std::to_string(static_cast<double>(strokes.labelRotRad) * (180.0 / kPi)); // group 50 is DEGREES
      emitTextRecord(rec);
      dxf_dimension::WriteDefinition(an, st.drawing.worldDocumentOriginX,
                                     st.drawing.worldDocumentOriginY, emitPair);
      ++nTextOut;
    } else {
      char hb[24];
      std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
      const std::string txt = sanitizeDxfText(MtextRichFlattenToPlain(an.text));
      const float bw =
          std::max(1.f, std::fabs(an.boxMaxX - an.boxMinX));
      const double rotRad = static_cast<double>(an.rotationRad);
      const double m11 = std::cos(rotRad);
      const double m21 = std::sin(rotRad);
      emitPair(0, "MTEXT");
      emitPair(5, hb);
      emitPair(330, hBrModel);
      emitPair(100, "AcDbEntity");
      emitPair(8, layer);
      emitPair(6, DxfExportEntityLtype6(at));
      emitPair(7, "Standard");
      emitPair(62, std::to_string(entAci));
      emitPair(370, dxfEntityLineweight370Str(at));
      dxfEmitTransparency440IfNeeded(EffectiveEntityTransparency01(at, annLyr));
      emitPair(100, "AcDbMText");
      // Insertion point is the box corner/edge selected by the attachment (group 71):
      // col 0/1/2 = left/center/right (min/mid/max X), row 0/1/2 = top/middle/bottom (max/mid/min Y).
      // Issue #1667: the attachment point on the rotated frame.
      const int attach = std::clamp(an.mtextAttach, 1, 9);
      float insXf = 0.f, insYf = 0.f;
      CadMtextInsertionFromBox(an, &insXf, &insYf);
      const bool tiltedMtext = CadAnnotationTilted(an);
      if (tiltedMtext) {
        // A tilted MTEXT (issue #1700): group 10 and the X direction in world coordinates, group 210
        // its plane.
        const ray3d::Vec3 p = CadAnnotationPlaneToLocal(an, insXf, insYf);
        emitPair(10, std::to_string(worldX(p.x)));
        emitPair(20, std::to_string(worldY(p.y)));
        emitPair(30, std::to_string(p.z));
      } else {
        emitPair(10, std::to_string(static_cast<double>(insXf)));
        emitPair(20, std::to_string(static_cast<double>(insYf)));
        emitPair(30, std::to_string(static_cast<double>(an.insZ)));  // elevation (REQ-057)
      }
      emitPair(40, std::to_string(static_cast<double>(CadAnnotationHeightWorld(an, st.drawing.modelUnitsPerPlottedInch))));
      emitPair(41, std::to_string(static_cast<double>(bw)));
      emitPair(71, std::to_string(attach));
      emitPair(72, "0");
      if (tiltedMtext) {
        const ucs::Ucs ocs = CadAnnotationPlaneAxes(an);
        const ray3d::Vec3 d = ray3d::Add(ray3d::Scale(ocs.xAxis, m11), ray3d::Scale(ocs.yAxis, m21));
        emitPair(11, extrusionText(d.x));
        emitPair(21, extrusionText(d.y));
        emitPair(31, extrusionText(d.z));
        emitPair(50, std::to_string(rotRad * (180.0 / kPi)));  // in its OCS, DEGREES
        emitPair(210, extrusionText(static_cast<double>(an.nx)));
        emitPair(220, extrusionText(static_cast<double>(an.ny)));
        emitPair(230, extrusionText(static_cast<double>(an.nz)));
      } else {
        emitPair(11, std::to_string(m11));
        emitPair(21, std::to_string(m21));
        emitPair(31, "0.0");
        emitPair(50, std::to_string(rotRad * (180.0 / kPi))); // DXF group 50 is DEGREES
        emitPair(210, "0.0");
        emitPair(220, "0.0");
        emitPair(230, "1.0");
      }
      emitPair(1, txt);
      // Survey-point label marker (REQ-023): import skips these and lets the
      // reconstructed point regenerate its own linked label (avoids duplicates).
      if (an.surveyPointLabelForId >= 0)
        emitPair(1001, "GOSURVEY");
      ++nMtextOut;
    }
  }

  // Position Markers (REQ-359 item 3, D-2026-09-29-e): other programs see a CIRCLE, a cross of two
  // LINEs and the label MTEXT. GoSurvey itself keeps the one object in its own document data.
  for (size_t mi = 0; mi < st.drawing.cadPositionMarkers.size(); ++mi) {
    const CadPositionMarker& m = st.drawing.cadPositionMarkers[mi];
    EntityAttributes at{};
    if (mi < st.drawing.cadPositionMarkerAttrs.size())
      at = st.drawing.cadPositionMarkerAttrs[mi];
    const int entAci = DxfNearestAciFromRgbPacked(AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu);
    const std::string layer = at.layer.empty() ? std::string("0") : at.layer;
    const CadLayerRow* mLyr = FindLayerRowDxfExport(st, layer);
    const double r = static_cast<double>(PositionMarkerRadiusWorld(st));
    const double cx = worldX(m.x);
    const double cy = worldY(m.y);
    const double cz = static_cast<double>(m.z);
    char hb[24];
    std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
    emitPair(0, "CIRCLE");
    emitEntityHeader(hb, layer, at, entAci, mLyr);
    emitPair(100, "AcDbCircle");
    emitPair(10, std::to_string(cx));
    emitPair(20, std::to_string(cy));
    emitPair(30, std::to_string(cz));
    emitPair(40, std::to_string(r));
    for (int arm = 0; arm < 2; ++arm) {
      const double ax = arm == 0 ? r : 0.0;
      const double ay = arm == 0 ? 0.0 : r;
      std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
      emitPair(0, "LINE");
      emitEntityHeader(hb, layer, at, entAci, mLyr);
      emitPair(100, "AcDbLine");
      emitPair(10, std::to_string(cx - ax));
      emitPair(20, std::to_string(cy - ay));
      emitPair(30, std::to_string(cz));
      emitPair(11, std::to_string(cx + ax));
      emitPair(21, std::to_string(cy + ay));
      emitPair(31, std::to_string(cz));
    }
    const CadAnnotation& an = m.label;
    std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
    emitPair(0, "MTEXT");
    emitEntityHeader(hb, layer, at, entAci, mLyr);
    emitPair(100, "AcDbMText");
    emitPair(10, std::to_string(worldX(std::min(an.boxMinX, an.boxMaxX))));  // attachment 1: top-left
    emitPair(20, std::to_string(worldY(std::max(an.boxMinY, an.boxMaxY))));
    emitPair(30, std::to_string(static_cast<double>(an.insZ)));
    emitPair(40, std::to_string(static_cast<double>(CadAnnotationHeightWorld(an, st.drawing.modelUnitsPerPlottedInch))));
    emitPair(41, std::to_string(static_cast<double>(std::max(1.f, std::fabs(an.boxMaxX - an.boxMinX)))));
    emitPair(71, "1");
    emitPair(72, "1");
    // The rich wire as AutoCAD codes: line breaks as \P, formatting kept (issue #1624).
    std::string wire = AcadMtextWireFromRich(an.text, an.fontFamily,
                                             CadAnnotationHeightWorld(an, st.drawing.modelUnitsPerPlottedInch));
    emitPair(1, wire);
  }

  for (size_t ti = 0; ti < st.drawing.cadTables.size(); ++ti) {
    const CadTable& t = st.drawing.cadTables[ti];
    if (t.cols <= 0)
      continue;
    EntityAttributes at{};
    if (ti < st.drawing.cadTableAttrs.size())
      at = st.drawing.cadTableAttrs[ti];
    const uint32_t rgb = AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu;
    const int entAci = DxfNearestAciFromRgbPacked(rgb);
    const std::string layer = at.layer.empty() ? std::string("0") : at.layer;
    const CadLayerRow* tblLyr = FindLayerRowDxfExport(st, layer);
    std::vector<CadTableCellRect> cells;
    CadTableLayoutWorldCells(t, &cells);
    const double hWorld = static_cast<double>(CadTableHeightWorld(t, st.drawing.modelUnitsPerPlottedInch));
    const double rotDeg = static_cast<double>(t.rotationRad) * (180.0 / kPi);
    for (size_t ci = 0; ci < cells.size() && ci < t.cells.size(); ++ci) {
      char hb[24];
      std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
      DxfTextRecord rec;
      rec.handleHex = hb;
      rec.ownerHandleHex = hBrModel;
      rec.layer = layer;
      rec.linetype = DxfExportEntityLtype6(at);
      rec.colorAci = std::to_string(entAci);
      rec.lineweight370 = dxfEntityLineweight370Str(at);
      rec.hasTransparency = dxfTransparency440Str(EffectiveEntityTransparency01(at, tblLyr), &rec.transparency440);
      // The baseline start: one text height down the cell from its text's top-left, at any table angle.
      const CadTableCellRect cellRect = CadTableLocalCellRect(t, static_cast<int>(ci));
      const float downCell = static_cast<float>(t.localYFlipped ? -hWorld : hWorld);
      const ray3d::Vec3 cellBase = CadTableLocalToPoint3(t, cellRect.x0, CadTableCellTextTop(t, cellRect) + downCell);
      rec.x = std::to_string(worldX(cellBase.x));
      rec.y = std::to_string(worldY(cellBase.y));
      rec.z = std::to_string(static_cast<double>(t.insZ));
      rec.height = std::to_string(hWorld);
      rec.text = sanitizeDxfText(t.cells[ci]);
      rec.rotationDeg = std::to_string(rotDeg);
      if (CadTableTilted(t)) {
        // A tilted table (issue #1700): each cell's text in the table's plane, groups 10/20/30 and 50
        // in the OCS of group 210.
        const ray3d::Vec3 q = ucs::WorldToUcs(CadTablePlaneAxes(t), {worldX(cellBase.x), worldY(cellBase.y), cellBase.z});
        rec.x = std::to_string(q.x);
        rec.y = std::to_string(q.y);
        rec.z = std::to_string(q.z);
        rec.extrusionX = extrusionText(static_cast<double>(t.nx));
        rec.extrusionY = extrusionText(static_cast<double>(t.ny));
        rec.extrusionZ = extrusionText(static_cast<double>(t.nz));
      }
      emitTextRecord(rec);
      ++nTextOut;
    }
  }

  // Filled regions (ADR-011) → SOLID HATCH; each boundary loop (outer + holes) is one polyline path.
  size_t nHatchOut = 0;
  for (size_t fi = 0; fi < st.drawing.cadFilledRegions.size(); ++fi) {
    const CadFilledRegion& fr = st.drawing.cadFilledRegions[fi];
    if (fr.loopStart.empty() || fr.vertsXyz.size() < 9)  // < 3 vertices × 3 floats
      continue;
    EntityAttributes at{};
    if (fi < st.drawing.cadFilledRegionAttrs.size())
      at = st.drawing.cadFilledRegionAttrs[fi];
    const uint32_t rgb = AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu;
    const int entAci = DxfNearestAciFromRgbPacked(rgb);
    const std::string layer = at.layer.empty() ? std::string("0") : at.layer;
    const CadLayerRow* lyr = FindLayerRowDxfExport(st, layer);
    char hb[24];
    std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
    // A tilted hatch (issue #1700) is written in its OCS: group 210 is its normal, the boundary its
    // Arbitrary Axis Algorithm X/Y, and the elevation point its distance along the normal.
    ucs::Ucs hatchOcs;
    const bool hatchTilted =
        !hatchgeom::IsFlat(fr) &&
        ucs::FromNormal({0.0, 0.0, 0.0}, {static_cast<double>(fr.nx), static_cast<double>(fr.ny), static_cast<double>(fr.nz)},
                        &hatchOcs);
    const auto hatchPt = [&](size_t vi, double* x, double* y) {
      const double wx = worldX(fr.vertsXyz[vi * 3]), wy = worldY(fr.vertsXyz[vi * 3 + 1]);
      if (!hatchTilted) {
        *x = wx;
        *y = wy;
        return;
      }
      const ucs::Point2D q = ucs::WorldToPlane(hatchOcs, {wx, wy, fr.vertsXyz[vi * 3 + 2]});
      *x = q.x;
      *y = q.y;
    };
    const double hatchElev =
        hatchTilted ? ray3d::Dot({worldX(fr.vertsXyz[0]), worldY(fr.vertsXyz[1]), fr.vertsXyz[2]}, hatchOcs.zAxis)
                    : (fr.vertsXyz.size() >= 3 ? fr.vertsXyz[2] : 0.0);
    emitPair(0, "HATCH");
    emitEntityHeader(hb, layer, at, entAci, lyr);
    emitPair(100, "AcDbHatch");
    emitPair(10, "0.0");  // elevation point
    emitPair(20, "0.0");
    // A flat hatch at Z 0 is written exactly as before this change, byte for byte. Group 210 is
    // written at full precision, as for every tilted curve (REQ-312): the reader rebuilds the OCS
    // from it, so six decimals would turn the boundary about the world origin.
    emitPair(30, hatchTilted || hatchElev != 0.0 ? std::to_string(hatchElev) : std::string("0.0"));
    emitPair(210, hatchTilted ? extrusionText(static_cast<double>(fr.nx)) : std::string("0.0"));
    emitPair(220, hatchTilted ? extrusionText(static_cast<double>(fr.ny)) : std::string("0.0"));
    emitPair(230, hatchTilted ? extrusionText(static_cast<double>(fr.nz)) : std::string("1.0"));
    emitPair(2, "SOLID");
    emitPair(70, "1");  // solid fill
    emitPair(71, "0");  // non-associative
    emitPair(91, std::to_string(fr.loopStart.size()));  // boundary path count
    for (size_t li = 0; li < fr.loopStart.size(); ++li) {
      const int begin = fr.loopStart[li];
      const int cnt = fr.loopCount(li);
      if (cnt < 3)
        continue;
      emitPair(92, "3");  // external (1) + polyline (2)
      emitPair(72, "0");  // polyline boundary, no bulges
      emitPair(73, "1");  // closed
      emitPair(93, std::to_string(cnt));
      for (int v = 0; v < cnt; ++v) {
        double hx = 0.0, hy = 0.0;
        hatchPt(static_cast<size_t>(begin + v), &hx, &hy);
        emitPair(10, std::to_string(hx));
        emitPair(20, std::to_string(hy));
      }
      emitPair(97, "0");  // number of source boundary objects
    }
    emitPair(75, "0");  // hatch style = normal
    emitPair(76, "1");  // predefined pattern type
    emitPair(98, "1");  // one seed point
    double seedX = 0.0, seedY = 0.0;
    hatchPt(0, &seedX, &seedY);
    emitPair(10, std::to_string(seedX));
    emitPair(20, std::to_string(seedY));
    ++nHatchOut;
  }

  size_t nModelBlockRefsSkipped = 0;
  for (size_t ri = 0; ri < st.drawing.cadBlockRefs.size(); ++ri) {
    const CadBlockRef& ref = st.drawing.cadBlockRefs[ri];
    if (findBlockDef(ref.defName) == st.drawing.blockDefs.size() || !DxfBlockXformIsFinite(ref.xf)) {
      ++nModelBlockRefsSkipped;
      continue;
    }
    ray3d::Vec3 insertOcs;
    double nx = 0.0, ny = 0.0, nz = 1.0, rotationRad = 0.0;
    if (!DxfInsertToOcs(ref.xf, worldX(ref.xf.x), worldY(ref.xf.y), ref.xf.z,
                        &insertOcs, &nx, &ny, &nz, &rotationRad)) {
      ++nModelBlockRefsSkipped;
      continue;
    }
    const EntityAttributes at = ri < st.drawing.cadBlockRefAttrs.size() ? st.drawing.cadBlockRefAttrs[ri] : EntityAttributes{};
    const std::string layer = at.layer.empty() ? std::string("0") : at.layer;
    const CadLayerRow* lyr = FindLayerRowDxfExport(st, layer);
    const int aci = DxfNearestAciFromRgbPacked(AttrResolvedRgbPacked(at, layerRgbHint) & 0xFFFFFFu);
    char hb[24];
    std::snprintf(hb, sizeof(hb), "%llX", static_cast<unsigned long long>(entHandle++));
    emitPair(0, "INSERT");
    emitEntityHeader(hb, layer, at, aci, lyr);
    emitPair(100, "AcDbBlockReference");
    emitPair(2, ref.defName);
    emitPair(10, std::to_string(insertOcs.x));
    emitPair(20, std::to_string(insertOcs.y));
    emitPair(30, std::to_string(insertOcs.z));
    emitPair(41, std::to_string(ref.xf.sx));
    emitPair(42, std::to_string(ref.xf.sy));
    emitPair(43, std::to_string(ref.xf.sz));
    emitPair(50, std::to_string(rotationRad * 180.0 / kPi));
    emitPair(210, std::to_string(nx));
    emitPair(220, std::to_string(ny));
    emitPair(230, std::to_string(nz));
  }

  // Paper space (REQ-113, issue #765): each layout's entities, owned by that layout's block record.
  {
    if (!paperPairs.empty())
      for (const DxfOutPair& pp : paperPairs[0])
        emitPair(pp.code, pp.value);
    if (!st.drawing.paperLayouts.empty())
      log.push_back("DXF export — wrote " + std::to_string(nPaperWritten) + " paper-space entit" +
                    (nPaperWritten == 1 ? "y" : "ies") + " on " + std::to_string(st.drawing.paperLayouts.size()) +
                    " layout(s) (REQ-113).");
    {
      size_t nLeaders = 0;
      for (const PaperLayout& pl : st.drawing.paperLayouts)
        nLeaders += pl.paperMultileaders.size();
      size_t nTables = 0;
      for (const PaperLayout& pl : st.drawing.paperLayouts)
        nTables += pl.paperTables.size();
      if (nTables > 0)
        log.push_back("DXF export — " + std::to_string(nTables) +
                      " paper-space table(s) written as LINE segments plus text: DXF has no table writer here (REQ-113).");
      if (nLeaders > 0)
        log.push_back("DXF export — " + std::to_string(nLeaders) +
                      " paper-space multileader(s) written as LINE segments plus text: DXF has no multileader here (REQ-113).");
    }
    if (nModelBlockRefsSkipped > 0 || nPaperBlockRefsSkipped > 0)
      log.push_back("DXF export — skipped " + std::to_string(nModelBlockRefsSkipped) + " model-space and " +
                    std::to_string(nPaperBlockRefsSkipped) +
                    " paper-space INSERT(s) with a missing definition or non-finite transform (REQ-201).");
    if (missingNestedBlockRefs > 0 || cyclicNestedBlockRefs > 0 || limitedNestedBlockRefs > 0 ||
        invalidNestedBlockRefs > 0 || unsupportedBlockParts > 0)
      log.push_back("DXF export — skipped " + std::to_string(missingNestedBlockRefs) +
                    " nested INSERT(s) with missing definitions, " + std::to_string(cyclicNestedBlockRefs) +
                    " cyclic nested INSERT(s), " + std::to_string(limitedNestedBlockRefs) +
                    " nested INSERT(s) beyond the depth limit, " + std::to_string(invalidNestedBlockRefs) +
                    " nested INSERT(s) with non-finite transforms, and " + std::to_string(unsupportedBlockParts) +
                    " unsupported block member(s) (REQ-201).");
  }

  emitPair(0, "ENDSEC");

  // Named object dictionary: ACAD_GROUP + ACAD_PLOTSTYLENAME (required for LAYER group 390).
  emitPair(0, "SECTION");
  emitPair(2, "OBJECTS");
  emitPair(0, "DICTIONARY");
  emitPair(5, hObjRoot);
  emitPair(330, "0");
  emitPair(100, "AcDbDictionary");
  emitPair(281, "1");
  emitPair(3, "ACAD_GROUP");
  emitPair(350, hObjAcadGroup);
  emitPair(3, "ACAD_PLOTSTYLENAME");
  emitPair(350, hObjPlotDict);
  if (!paperH.empty()) {
    emitPair(3, "ACAD_LAYOUT");
    emitPair(350, DxfHex(paperHandleBase));
  }
  emitPair(0, "DICTIONARY");
  emitPair(5, hObjAcadGroup);
  emitPair(330, hObjRoot);
  emitPair(100, "AcDbDictionary");
  emitPair(281, "1");
  emitPair(0, "ACDBPLACEHOLDER");
  emitPair(5, hObjPlotPh);
  emitPair(330, hObjPlotDict);
  emitPair(0, "ACDBDICTIONARYWDFLT");
  emitPair(5, hObjPlotDict);
  emitPair(330, hObjRoot);
  emitPair(100, "AcDbDictionary");
  emitPair(281, "1");
  emitPair(3, "Normal");
  emitPair(350, hObjPlotPh);
  for (size_t i = 1; i < plotStyleNames.size(); ++i) {
    emitPair(3, plotStyleNames[i]);
    emitPair(350, DxfHex(objPlotPlaceholder + static_cast<uint64_t>(i)));
  }
  emitPair(100, "AcDbDictionaryWithDefault");
  emitPair(340, hObjPlotPh);
  for (size_t i = 1; i < plotStyleNames.size(); ++i) {
    emitPair(0, "ACDBPLACEHOLDER");
    emitPair(5, DxfHex(objPlotPlaceholder + static_cast<uint64_t>(i)));
    emitPair(330, hObjPlotDict);
  }
  if (!paperH.empty()) {
    // REQ-113: the layout dictionary AutoCAD expects: "Model" plus one AcDbLayout per paper layout.
    emitPair(0, "DICTIONARY");
    emitPair(5, DxfHex(paperHandleBase));
    emitPair(330, hObjRoot);
    emitPair(100, "AcDbDictionary");
    emitPair(281, "1");
    emitPair(3, "Model");
    emitPair(350, DxfHex(modelLayoutHandle));
    for (size_t li = 0; li < paperH.size(); ++li) {
      emitPair(3, st.drawing.paperLayouts[li].name);
      emitPair(350, DxfHex(paperH[li].layout));
    }
    auto emitLayoutObject = [&](uint64_t handle, const std::string& name, int tabOrder, double wIn, double hIn,
                                uint64_t blockRecord) {
      emitPair(0, "LAYOUT");
      emitPair(5, DxfHex(handle));
      emitPair(330, DxfHex(paperHandleBase));
      emitPair(100, "AcDbPlotSettings");
      emitPair(1, "");
      emitPair(2, "none_device");
      emitPair(4, "");
      emitPair(6, "");
      for (int g : {40, 41, 42, 43})
        emitPair(g, "0.0");
      emitPair(44, std::to_string(wIn));
      emitPair(45, std::to_string(hIn));
      for (int g : {46, 47, 48, 49, 140, 141})
        emitPair(g, "0.0");
      emitPair(142, "1.0");
      emitPair(143, "1.0");
      emitPair(70, "0");
      emitPair(72, "0");  // paper units: inches
      emitPair(73, "0");
      emitPair(74, "5");
      emitPair(7, "");
      emitPair(75, "16");
      emitPair(147, "1.0");
      emitPair(148, "0.0");
      emitPair(149, "0.0");
      emitPair(100, "AcDbLayout");
      emitPair(1, name);
      emitPair(70, "1");
      emitPair(71, std::to_string(tabOrder));
      emitPair(10, "0.0");
      emitPair(20, "0.0");
      emitPair(11, std::to_string(wIn));
      emitPair(21, std::to_string(hIn));
      emitPair(12, "0.0");
      emitPair(22, "0.0");
      emitPair(32, "0.0");
      emitPair(14, "0.0");
      emitPair(24, "0.0");
      emitPair(34, "0.0");
      emitPair(15, std::to_string(wIn));
      emitPair(25, std::to_string(hIn));
      emitPair(35, "0.0");
      emitPair(146, "0.0");
      emitPair(13, "0.0");
      emitPair(23, "0.0");
      emitPair(33, "0.0");
      emitPair(16, "1.0");
      emitPair(26, "0.0");
      emitPair(36, "0.0");
      emitPair(17, "0.0");
      emitPair(27, "1.0");
      emitPair(37, "0.0");
      emitPair(76, "0");
      emitPair(330, DxfHex(blockRecord));
    };
    emitLayoutObject(modelLayoutHandle, "Model", 0, 12.0, 9.0, symBrModel);
    for (size_t li = 0; li < paperH.size(); ++li) {
      const PaperLayout& pl = st.drawing.paperLayouts[li];
      emitLayoutObject(paperH[li].layout, pl.name, static_cast<int>(li) + 1,
                       static_cast<double>(pl.sheetWidthIn()), static_cast<double>(pl.sheetHeightIn()),
                       paperH[li].br);
    }
  }
  emitPair(0, "ENDSEC");

  emitPair(0, "EOF");
  out.close();
  if (!out) {
    log.push_back("DXF export — could not finish writing the file.");
    return false;
  }

  log.push_back("DXF export — wrote " + std::to_string(nSeg) + " LINE(s), " + std::to_string(nCirc) + " CIRCLE(s), " +
                std::to_string(nPolyOut) + " LWPOLYLINE(s), " +
                std::to_string(nPointOut) + " POINT(s), " + std::to_string(nTextOut) + " TEXT, " +
                std::to_string(nMtextOut) + " MTEXT, " + std::to_string(nDimExplodedLines) + " LINE(s) from dimensions, " +
                std::to_string(nHatchOut) + " HATCH(es).");

  // REQ-068 / ADR-028 (f): surfaces have no lossless DXF representation and are not written. The
  // exclusion is NAMED rather than left to be discovered — a drawing that quietly lost its surface
  // on export and a drawing that never had one look identical in the resulting file (REQ-201). Same
  // treatment REQ-063 meshes get.
  if (!st.drawing.cadSurfaces.empty()) {
    std::string names;
    for (size_t i = 0; i < st.drawing.cadSurfaces.size(); ++i)
      names += (i ? ", " : "") + st.drawing.cadSurfaces[i].name;
    log.push_back("DXF export — excluded " + std::to_string(st.drawing.cadSurfaces.size()) +
                  " TIN surface(s) (no DXF representation): " + names +
                  ". Extract contours first if they are needed in the DXF.");
  }

  // REQ-313 / ADR-045 (i): solids are excluded, and the exclusion is NAMED and COUNTED. A real
  // solid in DXF is an ACIS 3DSOLID — a proprietary binary B-rep GoSurvey cannot write without a
  // third-party kernel REQ-300 does not permit — and a tessellated approximation was considered and
  // rejected: it hands the user a picture of their solid that round-trips back as an uneditable bag
  // of triangles with an approximate volume. Same treatment, and the same reason, as the meshes and
  // surfaces above: a drawing that quietly lost its solids on export and one that never had any
  // look identical in the resulting file (REQ-201).
  if (!st.drawing.cadSolids.empty()) {
    log.push_back("DXF export — skipped " + std::to_string(st.drawing.cadSolids.size()) +
                  " solid(s): DXF has no lossless representation for a B-rep solid (ADR-045).");
  }
  return true;
}

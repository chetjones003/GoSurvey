bool BuildLayerRgbTable(const std::vector<DxfPair>& t, std::unordered_map<std::string, uint32_t>* layerRgb,
                        std::vector<std::string>& log) {
  layerRgb->clear();
  size_t i = 0;
  while (i < t.size()) {
    if (t[i].code != 0 || t[i].value != "LAYER") {
      ++i;
      continue;
    }
    size_t j = i + 1;
    while (j < t.size() && t[j].code != 0)
      ++j;

    bool foundSubclass = false;
    for (size_t k = i + 1; k < j; ++k) {
      if (t[k].code == 100 && t[k].value == "AcDbLayerTableRecord") {
        foundSubclass = true;
        break;
      }
    }
    if (!foundSubclass) {
      i = j;
      continue;
    }

    std::string name = "0";
    int c62 = 7;
    bool has420 = false;
    int rgb420 = 0;
    bool pastSubclass = false;
    for (size_t k = i + 1; k < j; ++k) {
      if (!pastSubclass) {
        if (t[k].code == 100 && t[k].value == "AcDbLayerTableRecord")
          pastSubclass = true;
        continue;
      }
      if (t[k].code == 2)
        name = t[k].value;
      else if (t[k].code == 62)
        ParseIntFlexible(t[k].value, &c62);
      else if (t[k].code == 420) {
        has420 = ParseIntFlexible(t[k].value, &rgb420);
      }
    }

    uint32_t packed = DxfRgbPackedFromAci(7);
    if (has420)
      packed = static_cast<uint32_t>(rgb420) & 0xFFFFFFu;
    else {
      const int aci = NormalizeAci(c62);
      if (aci != 256)
        packed = DxfRgbPackedFromAci(aci);
      else
        packed = DxfRgbPackedFromAci(7);
    }
    (*layerRgb)[name] = packed;
    i = j;
  }
  log.push_back("DXF layer table — " + std::to_string(layerRgb->size()) + " layer color(s).");
  return true;
}

// Build a map of STYLE-table records: style name → {font file, italic}. TEXT/MTEXT group 7 references
// these; the default style is "Standard". Font names are passed to the font registry, which substitutes
// SHX fonts (romans.shx, txt, …) with the closest TrueType.
void BuildTextStyleTable(const std::vector<DxfPair>& t, std::unordered_map<std::string, DxfTextStyle>* styles) {
  styles->clear();
  size_t i = 0;
  while (i < t.size()) {
    if (t[i].code != 0 || !EqCiNorm(t[i].value, "STYLE")) {
      ++i;
      continue;
    }
    size_t j = i + 1;
    while (j < t.size() && t[j].code != 0)
      ++j;
    std::string name, font;
    double oblique = 0;
    for (size_t k = i + 1; k < j; ++k) {
      if (t[k].code == 2) name = Trim(t[k].value);
      else if (t[k].code == 3) font = Trim(t[k].value);
      else if (t[k].code == 50) ParseDouble(t[k].value, &oblique);
    }
    if (!name.empty()) {
      DxfTextStyle s;
      s.font = font;
      s.italic = std::fabs(oblique) > 1e-6;
      (*styles)[name] = s;
    }
    i = j;
  }
}

// Register each imported DXF STYLE record as a live GoSurvey text style (REQ-044) so that editing the
// style later updates every TEXT/MTEXT that references it — completing the DXF STYLE-table round-trip that
// ADR-020 deferred. A style already present in the drawing is left as-is, except that an unset (empty) font
// is filled from the DXF, so a user/session-defined style is never clobbered. Name matching is exact: the
// imported entities link by the same DXF style name, so the reference always resolves to a real style.
void RegisterDxfTextStylesIntoDrawing(AppCommandState& st,
                                      const std::unordered_map<std::string, DxfTextStyle>& dxf) {
  TextStyles::EnsureStandard(st.drawing.textStyles);
  for (const auto& kv : dxf) {
    const std::string& name = kv.first;
    if (name.empty())
      continue;
    if (TextStyle* existing = TextStyles::Find(st.drawing.textStyles, name)) {
      if (existing->fontFamily.empty() && !kv.second.font.empty()) {
        existing->fontFamily = kv.second.font;
        existing->italic = kv.second.italic;
      }
      continue;
    }
    TextStyle s;
    s.name = name;
    s.fontFamily = kv.second.font;
    s.italic = kv.second.italic;
    st.drawing.textStyles.push_back(s);
  }
}

void ImportDxfBlockDefinitions(const std::vector<DxfPair>& t,
                               const std::unordered_map<std::string, std::pair<size_t, size_t>>& blockRanges,
                               AppCommandState& st, const std::unordered_map<std::string, uint32_t>& layerRgb,
                               const std::unordered_map<std::string, std::string>& plotStyleNamesByHandle,
                               const std::unordered_map<std::string, DxfTextStyle>& textStyles,
                               std::vector<std::string>& log) {
  uint64_t nextId = 1;
  for (const CadBlockDefinition& have : st.drawing.blockDefs)
    nextId = std::max(nextId, have.id + 1);
  const Affine2D identity{};
  size_t imported = 0;
  for (const auto& entry : blockRanges) {
    const std::string& name = entry.first;
    if (IsModelSpaceBlockName(name) || IsPaperSpaceBlockName(name))
      continue;
    if (std::any_of(st.drawing.blockDefs.begin(), st.drawing.blockDefs.end(), [&](const CadBlockDefinition& have) {
          return EqCiStr(have.name, name);
        }))
      continue;

    CadBlockDefinition def;
    def.id = nextId++;
    def.name = name;
    const size_t begin = entry.second.first;
    const size_t end = entry.second.second;
    for (size_t k = begin; k < end && t[k].code != 0; ++k) {
      double value = 0.0;
      if (!ParseDouble(t[k].value, &value))
        continue;
      if (t[k].code == 10) def.baseX = static_cast<float>(value);
      else if (t[k].code == 20) def.baseY = static_cast<float>(value);
      else if (t[k].code == 30) def.baseZ = static_cast<float>(value);
    }
    AppCommandState scratch;
    scratch.drawing.worldDocumentOriginX = 0.0;
    scratch.drawing.worldDocumentOriginY = 0.0;
    scratch.drawing.modelUnitsPerPlottedInch = st.drawing.modelUnitsPerPlottedInch;  // text heights in its plotted inches
    double mag = 0.0;
    int skPaper = 0, skVp = 0, skUnknown = 0, degenerate = 0;
    std::unordered_map<std::string, int> skipCounts;
    ParseEntityRegion(t, begin, end, scratch, layerRgb, plotStyleNamesByHandle, &blockRanges, identity, 0, &mag,
                      &skPaper, &skVp, &skUnknown, &skipCounts, nullptr, &textStyles, &degenerate,
                      /*preserveInsertRefs=*/true);
    // CadBlockContent has no filled-region collection. Count HATCH records directly from the
    // block's entity range so unsupported fills are reported even when a malformed or partial
    // boundary prevents the general entity parser from constructing a scratch filled region.
    for (size_t entity = begin; entity < end;) {
      if (t[entity].code != 0) {
        ++entity;
        continue;
      }
      const std::string type = Trim(t[entity].value);
      size_t next = entity + 1;
      while (next < end && t[next].code != 0)
        ++next;
      if (EqCiNorm(type, "HATCH")) {
        bool solid = false;
        for (size_t field = entity + 1; field < next; ++field) {
          if (t[field].code == 2 && EqCiStr(Trim(t[field].value), "SOLID"))
            solid = true;
          else if (t[field].code == 70) {
            int flags = 0;
            if (ParseIntFlexible(t[field].value, &flags) && flags != 0)
              solid = true;
          }
        }
        if (solid) {
          ++skUnknown;
          ++skipCounts["HATCH"];
        }
      }
      entity = next;
    }
    // CadBlockContent has no spline collection yet. The general parser can decode block SPLINEs
    // into scratch state, so account for them explicitly instead of silently dropping them.
    if (!scratch.drawing.cadSplines.empty()) {
      const int splineCount = static_cast<int>(scratch.drawing.cadSplines.size());
      skUnknown += splineCount;
      skipCounts["SPLINE"] += splineCount;
    }
    def.attrDefs = std::move(scratch.importedDxfAttrDefs);
    auto& content = def.content;
    content.userLinesFlat.assign(scratch.drawing.userLinesFlat.begin(), scratch.drawing.userLinesFlat.end());
    content.userLineAttrs = std::move(scratch.drawing.userLineAttrs);
    content.userCirclesCxCyZR.assign(scratch.drawing.userCirclesCxCyZR.begin(), scratch.drawing.userCirclesCxCyZR.end());
    content.userCircleAttrs = std::move(scratch.drawing.userCircleAttrs);
    content.userCircleNormals = std::move(scratch.drawing.userCircleNormals);
    content.userArcs = std::move(scratch.drawing.userArcs);
    content.userArcAttrs = std::move(scratch.drawing.userArcAttrs);
    content.userEllipses = std::move(scratch.drawing.userEllipses);
    content.userEllAttrs = std::move(scratch.drawing.userEllAttrs);
    content.userPolylineOffsets = std::move(scratch.drawing.userPolylineOffsets);
    content.userPolylineVerts = std::move(scratch.drawing.userPolylineVerts);
    content.userPolylineVertsBulge = std::move(scratch.drawing.userPolylineVertsBulge);
    content.userPolylineClosed = std::move(scratch.drawing.userPolylineClosed);
    content.userPolylineAttrs = std::move(scratch.drawing.userPolylineAttrs);
    content.cadAnnotations = std::move(scratch.drawing.cadAnnotations);
    content.cadAnnotationAttrs = std::move(scratch.drawing.cadAnnotationAttrs);
    for (size_t refIndex = 0; refIndex < scratch.drawing.cadBlockRefs.size(); ++refIndex) {
      const CadBlockRef& ref = scratch.drawing.cadBlockRefs[refIndex];
      CadBlockNested nested;
      nested.defName = ref.defName;
      nested.xf = ref.xf;
      if (refIndex < scratch.drawing.cadBlockRefAttrs.size())
        nested.attrs = scratch.drawing.cadBlockRefAttrs[refIndex];
      def.content.nested.push_back(std::move(nested));
    }
    if (skUnknown > 0 || degenerate > 0) {
      std::string skippedTypes;
      for (const auto& skipped : skipCounts) {
        if (!skippedTypes.empty()) skippedTypes += ", ";
        skippedTypes += skipped.first + " × " + std::to_string(skipped.second);
      }
      log.push_back("DXF import — block definition '" + name + "' skipped " + std::to_string(skUnknown) +
                    " unsupported entity/entities" +
                    (skippedTypes.empty() ? std::string{} : " (" + skippedTypes + ")") +
                    " and refused " + std::to_string(degenerate) + " malformed curve(s).");
    }
    CadBlockBakeBasePoint(&def);  // its content from its base, as the world walkers read it (issue #1732)
    st.drawing.blockDefs.push_back(std::move(def));
    ++imported;
  }
  if (imported > 0)
    log.push_back("DXF import — read " + std::to_string(imported) + " block definition(s) (REQ-113, issue #780).");
}

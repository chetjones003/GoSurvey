/// The LAYER table: each layer's color, On/Frozen/Locked state, linetype, lineweight, plot style and Plot flag.
void ApplyDxfLayerTable(const std::vector<DxfPair>& pairs, const std::unordered_map<std::string, std::string>& plotStyleNamesByHandle,
                        AppCommandState& st, std::vector<std::string>& log) {
  size_t begin = 0, end = 0;
  if (!FindSectionBounds(pairs, "TABLES", &begin, &end))
    return;
  int count = 0;
  for (size_t i = begin; i < end; ++i) {
    if (pairs[i].code != 0 || !EqCiStr(pairs[i].value, "LAYER"))
      continue;
    std::string name, linetype, styleHandle, application;
    int c62 = 7, rgb420 = 0, lineweight = -3, flags = 0, transparency = 0;
    bool has420 = false, plottable = true;
    for (size_t k = i + 1; k < end && pairs[k].code != 0; ++k) {
      const std::string& v = pairs[k].value;
      switch (pairs[k].code) {
      case 2: name = Trim(v); break;
      case 6: linetype = Trim(v); break;
      case 62: ParseIntFlexible(v, &c62); break;
      case 70: ParseIntFlexible(v, &flags); break;
      case 420: has420 = ParseIntFlexible(v, &rgb420); break;
      case 370: ParseIntFlexible(v, &lineweight); break;
      case 390: styleHandle = Trim(v); break;
      case 290: plottable = Trim(v) != "0"; break;
      case 1001: application = Trim(v); break;
      case 1071:
        if (application == kDxfLayerTransparencyApp)
          ParseIntFlexible(v, &transparency);
        break;
      default: break;
      }
    }
    if (name.empty())
      continue;
    ++count;
    std::vector<CadLayerRow>& rows = st.drawing.drawingLayerTable;
    auto row = std::find_if(rows.begin(), rows.end(), [&](const CadLayerRow& r) { return EqCiStr(r.name, name); });
    if (row == rows.end()) {
      row = rows.insert(rows.end(), CadLayerRow{});
      row->name = name;
    }
    const std::string color = DxfColorStorage(c62, has420, rgb420);
    row->color = CadColorIsByLayer(color) || CadColorIsByBlock(color) ? CadColorStorageFromAci(7) : color;
    if (!linetype.empty())
      row->linetype = CadCanonicalLinetypeNameForDxf(linetype);
    row->lineweightMm = CadDxfLineweightMmFromEnum370(lineweight);
    row->plottable = plottable;
    row->transparency = std::max(0.f, DxfTransparency01From440(transparency));
    row->on = c62 >= 0;  // a negative color number is a layer turned off
    row->frozen = (flags & 1) != 0;
    row->locked = (flags & 4) != 0;
    const auto style = plotStyleNamesByHandle.find(NormalizeDxfHandle(std::move(styleHandle)));
    if (style != plotStyleNamesByHandle.end())
      row->plotStyleName = style->second;
  }
  log.push_back("DXF import — " + std::to_string(count) + " layer(s).");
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
                               AppCommandState& st,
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
      if (t[k].code == 10) def.baseX = value;
      else if (t[k].code == 20) def.baseY = value;
      else if (t[k].code == 30) def.baseZ = value;
    }
    AppCommandState scratch;
    scratch.drawing.worldDocumentOriginX = 0.0;
    scratch.drawing.worldDocumentOriginY = 0.0;
    scratch.drawing.modelUnitsPerPlottedInch = st.drawing.modelUnitsPerPlottedInch;  // text heights in its plotted inches
    double mag = 0.0;
    int skPaper = 0, skVp = 0, skUnknown = 0, degenerate = 0;
    std::unordered_map<std::string, int> skipCounts;
    ParseEntityRegion(t, begin, end, scratch, plotStyleNamesByHandle, &blockRanges, identity, 0, &mag,
                      &skPaper, &skVp, &skUnknown, &skipCounts, nullptr, &textStyles, &degenerate,
                      /*preserveInsertRefs=*/true, nullptr, /*restoreExportedDimensions=*/true);
    // A HATCH whose boundary is malformed or partial gives no fill: report it.
    int hatches = 0;
    for (size_t entity = begin; entity < end; ++entity)
      if (t[entity].code == 0 && EqCiNorm(Trim(t[entity].value), "HATCH"))
        ++hatches;
    if (const int lost = hatches - static_cast<int>(scratch.drawing.cadFilledRegions.size()); lost > 0) {
      skUnknown += lost;
      skipCounts["HATCH"] += lost;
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
    content.cadFilledRegions = std::move(scratch.drawing.cadFilledRegions);
    content.cadFilledRegionAttrs = std::move(scratch.drawing.cadFilledRegionAttrs);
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

// Issue #1858: read classic flat AcDbTableStyle records from the DXF OBJECTS section
// (data, title, header cells; ACI 62-69 and true color 420-427; fill 283; borders 274-279, 284-289).
void ImportDxfTableStyles(const std::vector<DxfPair>& t, AppCommandState& st) {
  st.drawing.tableStyles = CadTableBuiltinStyles();
  size_t ob = 0, oe = 0;
  if (!FindSectionBounds(t, "OBJECTS", &ob, &oe))
    return;

  const auto normalizeHandle = [](const std::string& raw) -> std::string {
    std::string h = Trim(raw);
    for (char& ch : h)
      ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    return h;
  };
  const auto formatDouble = [](double value) -> std::string {
    char buf[64];
    const auto [ptr, ec] = std::to_chars(buf, buf + sizeof(buf), value);
    return ec == std::errc{} ? std::string(buf, ptr) : std::string("0");
  };

  // Map TABLESTYLE handles to their ACAD_TABLESTYLE dictionary keys as a fallback for empty group 3.
  std::unordered_map<std::string, std::string> dictNamesByHandle;
  for (size_t i = ob; i < oe;) {
    if (t[i].code != 0 || !EqCiNorm(t[i].value, "DICTIONARY")) {
      ++i;
      continue;
    }
    size_t j = i + 1;
    while (j < oe && t[j].code != 0)
      ++j;
    std::string pendingKey;
    for (size_t k = i + 1; k < j; ++k) {
      if (t[k].code == 3) {
        pendingKey = Trim(t[k].value);
      } else if ((t[k].code == 350 || t[k].code == 360) && !pendingKey.empty()) {
        dictNamesByHandle[normalizeHandle(t[k].value)] = pendingKey;
        pendingKey.clear();
      }
    }
    i = j;
  }

  const auto colorFromDxf = [](int aci, bool hasRgb, int rgb) -> std::string {
    if (hasRgb) {
      char buf[16];
      std::snprintf(buf, sizeof(buf), "#%06X", static_cast<unsigned>(rgb) & 0xFFFFFFu);
      return buf;
    }
    if (aci == 256) return "ByLayer";
    if (aci == 0) return "ByBlock";
    if (aci == 257) return "None";
    char buf[16];
    std::snprintf(buf, sizeof(buf), "#%06X",
                  static_cast<unsigned>(DxfRgbPackedFromAci(std::abs(aci)) & 0xFFFFFFu));
    return buf;
  };
  const auto weightName = [](int w) -> std::string {
    if (w == -1) return "ByLayer";
    if (w == -2) return "ByBlock";
    if (w == -3) return "Default";
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%s%d.%02d mm", w < 0 ? "-" : "",
                  std::abs(w / 100), std::abs(w % 100));
    return buf;
  };
  const auto alignmentName = [](int align) -> std::string {
    static const char* const kOptions[] = {
        "Top Left", "Top Center", "Top Right",
        "Middle Left", "Middle Center", "Middle Right",
        "Bottom Left", "Bottom Center", "Bottom Right"};
    const int idx = align - 1;
    return (idx >= 0 && idx < 9) ? kOptions[idx] : kOptions[0];
  };

  const double mup = std::max<double>(st.drawing.modelUnitsPerPlottedInch, 1.e-6);

  struct FlatBorder {
    int linewt = -1;
    int visible = 1;
    int colorAci = 256;
    bool hasColorRgb = false;
    int colorRgb = 0;
  };
  struct FlatCell {
    std::string textStyle;
    double textHeight = 0.0;
    int alignment = 5;
    int textColorAci = 256;
    bool hasTextColorRgb = false;
    int textColorRgb = 0;
    int fillColorAci = 7;
    bool hasFillColorRgb = false;
    int fillColorRgb = 0;
    int hasBgColor = 0;
    int dataType = 0;
    int unitType = 0;
    std::string formatString;
    FlatBorder borders[6];
  };

  for (size_t i = ob; i < oe;) {
    if (t[i].code != 0 || !EqCiNorm(t[i].value, "TABLESTYLE")) {
      ++i;
      continue;
    }
    size_t j = i + 1;
    while (j < oe && t[j].code != 0)
      ++j;

    std::string handle;
    std::string name;
    int flowDirection = 0;
    double horizMargin = 0.06;
    double vertMargin = 0.06;
    int isHeaderSuppressed = 0;
    bool inTableStyle = false;
    std::vector<FlatCell> cells;

    for (size_t k = i + 1; k < j; ++k) {
      const int code = t[k].code;
      const std::string& val = t[k].value;
      if (code == 5 && handle.empty()) {
        handle = normalizeHandle(val);
        continue;
      }
      if (!inTableStyle) {
        if (code == 100 && Trim(val) == "AcDbTableStyle")
          inTableStyle = true;
        continue;
      }
      if (code == 7) {
        if (cells.size() < 3) {
          cells.emplace_back();
          cells.back().textStyle = Trim(val);
        } else {
          break;
        }
        continue;
      }
      if (cells.empty()) {
        if (code == 3) name = Trim(val);
        else if (code == 70) ParseIntFlexible(val, &flowDirection);
        else if (code == 40) ParseDouble(val, &horizMargin);
        else if (code == 41) ParseDouble(val, &vertMargin);
        else if (code == 281) ParseIntFlexible(val, &isHeaderSuppressed);
        continue;
      }
      FlatCell& cell = cells.back();
      if (code == 140) ParseDouble(val, &cell.textHeight);
      else if (code == 170) ParseIntFlexible(val, &cell.alignment);
      else if (code == 62) ParseIntFlexible(val, &cell.textColorAci);
      else if (code == 420) cell.hasTextColorRgb = ParseIntFlexible(val, &cell.textColorRgb);
      else if (code == 63) ParseIntFlexible(val, &cell.fillColorAci);
      else if (code == 421) cell.hasFillColorRgb = ParseIntFlexible(val, &cell.fillColorRgb);
      else if (code == 283) ParseIntFlexible(val, &cell.hasBgColor);
      else if (code == 90) ParseIntFlexible(val, &cell.dataType);
      else if (code == 91) ParseIntFlexible(val, &cell.unitType);
      else if (code == 1) cell.formatString = val;
      else if (code >= 274 && code <= 279) ParseIntFlexible(val, &cell.borders[code - 274].linewt);
      else if (code >= 284 && code <= 289) ParseIntFlexible(val, &cell.borders[code - 284].visible);
      else if (code >= 64 && code <= 69) ParseIntFlexible(val, &cell.borders[code - 64].colorAci);
      else if (code >= 422 && code <= 427) {
        auto& b = cell.borders[code - 422];
        b.hasColorRgb = ParseIntFlexible(val, &b.colorRgb);
      }
    }

    if (name.empty() && !handle.empty()) {
      const auto it = dictNamesByHandle.find(handle);
      if (it != dictNamesByHandle.end())
        name = it->second;
    }
    if (!name.empty() && !cells.empty()) {
      CadTableStyle style;
      style.name = name;
      style.headerRow = !isHeaderSuppressed;
      style.props["direction"] = flowDirection ? "Up" : "Down";
      for (size_t n = 0; n < cells.size(); ++n) {
        const FlatCell& cell = cells[n];
        const std::string kind = n == 0 ? "Data" : n == 1 ? "Title" : "Header";
        const double heightD = cell.textHeight / mup;
        const double height = heightD;
        if (kind == "Title") {
          style.titleTextHeightInches = height;
        } else if (kind == "Header") {
          style.headerTextHeightInches = height;
        } else {
          style.textHeightInches = height;
          style.rowHeightInches = std::max<double>(style.textHeightInches * 1.6,
              static_cast<double>((vertMargin * 2.0 + cell.textHeight) / mup));
        }
        const std::string textColor = colorFromDxf(cell.textColorAci, cell.hasTextColorRgb, cell.textColorRgb);
        if (kind == "Title") { style.titleTextStyleName = cell.textStyle; style.titleTextColor = textColor; }
        else if (kind == "Header") { style.headerTextStyleName = cell.textStyle; style.headerTextColor = textColor; }
        else { style.textStyleName = cell.textStyle; style.dataTextColor = textColor; }
        style.props[kind + ".textStyle"] = cell.textStyle;
        style.props[kind + ".textHeight"] = formatDouble(heightD);
        style.props[kind + ".textColor"] = textColor;
        style.props[kind + ".alignment"] = alignmentName(cell.alignment);
        style.props[kind + ".horizontalMargin"] = formatDouble(horizMargin / mup);
        style.props[kind + ".verticalMargin"] = formatDouble(vertMargin / mup);
        style.props[kind + ".fillColor"] = !cell.hasBgColor
            ? "None"
            : colorFromDxf(cell.fillColorAci, cell.hasFillColorRgb, cell.fillColorRgb);
        style.props[kind + ".nativeDataType"] = std::to_string(cell.dataType);
        style.props[kind + ".nativeUnitType"] = std::to_string(cell.unitType);
        style.props[kind + ".nativeFormat"] = cell.formatString;
        const FlatBorder& border = cell.borders[0];
        const std::string borderColor = colorFromDxf(border.colorAci, border.hasColorRgb, border.colorRgb);
        style.props[kind + ".borderColor"] = borderColor;
        style.props[kind + ".borderWeight"] = weightName(border.linewt);
        style.props[kind + ".bordersVisible"] = border.visible ? "1" : "0";
        if (kind == "Data") style.gridLineColor = borderColor;
        if (kind == "Title") style.borderColor = borderColor;
      }
      auto existing = std::find_if(st.drawing.tableStyles.begin(), st.drawing.tableStyles.end(),
                                   [&](const CadTableStyle& old) { return CadTableNameEquals(old.name, style.name); });
      if (existing == st.drawing.tableStyles.end())
        st.drawing.tableStyles.push_back(std::move(style));
      else
        *existing = std::move(style);
    }
    i = j;
  }
}

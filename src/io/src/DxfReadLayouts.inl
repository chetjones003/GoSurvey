// Issue #768 / REQ-113: paper space on DXF import. Layouts come from the OBJECTS section's LAYOUT records
// (name, tab order, paper size and rotation); each paper-space entity (group 67, or inside a *Paper_Space
// block) lands on the layout named by its group 410, or the layout that owns its block. The entity itself
// is read by ParseEntityRegion into a scratch state at origin 0, so every number is already paper inches,
// then moved into the layout's own stores. Returns the number of paper entities read.
struct DxfLayoutRec {
  std::string name;
  int tab = 0;
  double w = 0.0, h = 0.0;
  int units = 0, rotation = 0;
};

int ImportDxfPaperSpace(const std::vector<DxfPair>& t, AppCommandState& st,
                        const std::unordered_map<std::string, std::pair<size_t, size_t>>& blockDefs,
                        const std::unordered_map<std::string, DxfTextStyle>& textStyles, bool hasEntitiesSec,
                        size_t eb, size_t ee, std::vector<std::string>& log,
                        const NativeDxfDimensions* nativeDimensions) {
  constexpr double kPiD = 3.14159265358979323846;
  const auto plotStyleNamesByHandle = BuildPlotStyleNamesByHandle(t);
  // --- layouts
  std::vector<DxfLayoutRec> recs;
  size_t ob = 0, oe = 0;
  if (FindSectionBounds(t, "OBJECTS", &ob, &oe)) {
    for (size_t i = ob; i < oe; ++i) {
      if (!(t[i].code == 0 && EqCiNorm(t[i].value, "LAYOUT")))
        continue;
      size_t j = i + 1;
      while (j < oe && t[j].code != 0)
        ++j;
      DxfLayoutRec r;
      bool inLayout = false;
      for (size_t k = i + 1; k < j; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        if (c == 100) {
          inLayout = (v == "AcDbLayout");
          continue;
        }
        if (inLayout) {
          if (c == 1)
            r.name = Trim(v);
          else if (c == 71)
            ParseIntFlexible(v, &r.tab);
        } else if (c == 44) {
          ParseDouble(v, &r.w);
        } else if (c == 45) {
          ParseDouble(v, &r.h);
        } else if (c == 72) {
          ParseIntFlexible(v, &r.units);
        } else if (c == 73) {
          ParseIntFlexible(v, &r.rotation);
        }
      }
      if (!r.name.empty() && !EqCiStr(r.name, "Model"))
        recs.push_back(r);
      i = j - 1;
    }
  }
  std::stable_sort(recs.begin(), recs.end(),
                   [](const DxfLayoutRec& a, const DxfLayoutRec& b) { return a.tab < b.tab; });

  std::vector<PaperLayout> layouts;
  for (const DxfLayoutRec& r : recs) {
    PaperLayout pl;
    pl.name = r.name;
    const double toIn = r.units == 0 ? 1.0 : (r.units == 1 ? 1.0 / 25.4 : 0.0);
    const double rw = r.w * toIn, rh = r.h * toIn;
    if (rw > 1.0 && rh > 1.0) {
      const bool rotated = (r.rotation & 1) != 0;
      const double sheetW = rotated ? rh : rw, sheetH = rotated ? rw : rh;
      pl.portraitWidthIn = std::min(sheetW, sheetH);
      pl.portraitHeightIn = std::max(sheetW, sheetH);
      pl.landscape = sheetW > sheetH;
      pl.presetIdx = -1;
      for (int pi = 0; pi < kPaperSizePresetCount; ++pi)
        if (std::fabs(kPaperSizePresets[pi].widthIn - pl.portraitWidthIn) < 0.02 &&
            std::fabs(kPaperSizePresets[pi].heightIn - pl.portraitHeightIn) < 0.02)
          pl.presetIdx = pi;
    }
    layouts.push_back(std::move(pl));
  }

  // --- frozen-layer handles -> layer names
  std::unordered_map<std::string, std::string> layerNameByHandle;
  {
    size_t tb = 0, te = 0;
    if (FindSectionBounds(t, "TABLES", &tb, &te)) {
      for (size_t i = tb; i < te; ++i) {
        if (!(t[i].code == 0 && EqCiNorm(t[i].value, "LAYER")))
          continue;
        std::string handle, name;
        for (size_t k = i + 1; k < te && t[k].code != 0; ++k) {
          if (t[k].code == 5)
            handle = Trim(t[k].value);
          else if (t[k].code == 2)
            name = Trim(t[k].value);
        }
        if (!handle.empty() && !name.empty())
          layerNameByHandle[handle] = name;
      }
    }
  }

  // --- entity records
  struct Rec {
    size_t lo, hi;
    int layout;
  };
  std::vector<Rec> found;
  auto layoutByName = [&](const std::string& n) {
    for (size_t i = 0; i < layouts.size(); ++i)
      if (EqCiStr(layouts[i].name, n))
        return static_cast<int>(i);
    return -1;
  };
  auto ensureLayout = [&](size_t idx) {
    while (layouts.size() <= idx) {
      PaperLayout pl;
      pl.name = "Layout" + std::to_string(layouts.size() + 1);
      layouts.push_back(std::move(pl));
    }
  };
  // Splits [lo, hi) into entity records (a POLYLINE runs through its SEQEND).
  auto forEachRecord = [&](size_t lo, size_t hi, auto&& fn) {
    size_t i = lo;
    while (i < hi) {
      if (t[i].code != 0) {
        ++i;
        continue;
      }
      size_t j = i + 1;
      while (j < hi && t[j].code != 0)
        ++j;
      if (EqCiNorm(t[i].value, "POLYLINE")) {
        size_t k = j;
        while (k < hi && !(t[k].code == 0 && EqCiNorm(t[k].value, "SEQEND")))
          ++k;
        if (k < hi) {
          ++k;
          while (k < hi && t[k].code != 0)
            ++k;
          j = k;
        }
      }
      fn(i, j);
      i = j;
    }
  };
  if (hasEntitiesSec) {
    forEachRecord(eb, ee, [&](size_t lo, size_t hi) {
      if (!EntityRangeIsPaperSpace(t, lo + 1, hi))
        return;
      std::string layoutName;
      for (size_t k = lo + 1; k < hi; ++k)
        if (t[k].code == 410) {
          layoutName = Trim(t[k].value);
          break;
        }
      int idx = layoutName.empty() ? 0 : layoutByName(layoutName);
      if (idx < 0) {
        PaperLayout pl;
        pl.name = layoutName;
        layouts.push_back(std::move(pl));
        idx = static_cast<int>(layouts.size()) - 1;
      }
      ensureLayout(static_cast<size_t>(idx));
      found.push_back({lo, hi, idx});
    });
  }
  // Later layouts' entities live in their own *Paper_Space block: "" = layout 0, "N" = layout N + 1.
  for (const auto& kv : blockDefs) {
    if (!IsPaperSpaceBlockName(kv.first))
      continue;
    std::string lower = Trim(kv.first);
    for (char& ch : lower)
      ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    const std::string suffix = lower.substr(lower.find("*paper_space") + std::strlen("*paper_space"));
    size_t idx = 0;
    if (!suffix.empty()) {
      int n = 0;
      if (!ParseIntFlexible(suffix, &n) || n < 0)
        continue;
      idx = static_cast<size_t>(n) + 1;
    }
    forEachRecord(kv.second.first, kv.second.second, [&](size_t lo, size_t hi) {
      if (EqCiNorm(t[lo].value, "BLOCK") || EqCiNorm(t[lo].value, "ENDBLK"))
        return;
      ensureLayout(idx);  // only a block that holds entities makes a layout; an empty one is just the DXF skeleton
      found.push_back({lo, hi, static_cast<int>(idx)});
    });
  }
  if (layouts.empty())
    return 0;

  int nRead = 0;
  std::unordered_map<std::string, int> unsupportedPaperCounts;
  int malformedPaperCurves = 0;
  const Affine2D xfRoot{};
  const auto normalizeHandle = [](std::string handle) {
    std::transform(handle.begin(), handle.end(), handle.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return handle;
  };
  std::unordered_map<std::string, std::vector<Viewport::ClipVertex>> clipBoundaryByHandle;
  std::unordered_set<std::string> viewportClipHandles;
  for (const Rec& r : found) {
    const std::string type = Trim(t[r.lo].value);
    std::string handle;
    if (EqCiNorm(type, "VIEWPORT")) {
      for (size_t k = r.lo + 1; k < r.hi; ++k)
        if (t[k].code == 340)
          viewportClipHandles.insert(normalizeHandle(Trim(t[k].value)));
      continue;
    }
    if (!EqCiNorm(type, "LWPOLYLINE"))
      continue;
    std::vector<Viewport::ClipVertex> points;
    bool closed = false;
    for (size_t k = r.lo + 1; k < r.hi; ++k) {
      if (t[k].code == 5)
        handle = normalizeHandle(Trim(t[k].value));
      else if (t[k].code == 10) {
        double x = 0.0;
        if (ParseDouble(t[k].value, &x))
          points.push_back({x, 0.0, 0.0});
      } else if (t[k].code == 20 && !points.empty()) {
        double y = 0.0;
        if (ParseDouble(t[k].value, &y)) points.back().yIn = y;
      } else if (t[k].code == 42 && !points.empty()) {
        double bulge = 0.0;
        if (ParseDouble(t[k].value, &bulge)) points.back().bulge = bulge;
      } else if (t[k].code == 70) {
        int flags = 0;
        if (ParseIntFlexible(t[k].value, &flags)) closed = (flags & 1) != 0;
      }
    }
    if (!handle.empty() && closed && points.size() >= 2)
      clipBoundaryByHandle.emplace(std::move(handle), std::move(points));
  }
  std::unordered_map<std::string, dxf_dimension::Definition> dimensions;  // by label handle
  for (const Rec& r : found)
    dimensions.merge(dxf_dimension::ReadDefinitions(t, r.lo, r.hi, [](const auto&, size_t, size_t) { return false; }));
  for (const Rec& r : found) {
    PaperLayout& L = layouts[static_cast<size_t>(r.layout)];
    const std::string recordType = Trim(t[r.lo].value);
    std::string recordHandle;
    if (!EqCiNorm(recordType, "VIEWPORT")) {
      for (size_t k = r.lo + 1; k < r.hi; ++k)
        if (t[k].code == 5) { recordHandle = normalizeHandle(Trim(t[k].value)); break; }
      if (!recordHandle.empty() && viewportClipHandles.count(recordHandle) != 0)
        continue; // The invisible support polyline belongs to the VIEWPORT, not paper geometry.
    }
    if (EqCiNorm(t[r.lo].value, "VIEWPORT")) {
      Viewport vp;
      double cx = 0, cy = 0, w = 0, h = 0, vcx = 0, vcy = 0, vh = 0, dx = 0, dy = 0, dz = 1, twist = 0;
      int id = 0, flags = 32768, onOff = 1;
      std::string clipHandle;
      bool hasFlags = false;
      for (size_t k = r.lo + 1; k < r.hi; ++k) {
        const int c = t[k].code;
        const std::string& v = t[k].value;
        if (c == 10)
          ParseDouble(v, &cx);
        else if (c == 20)
          ParseDouble(v, &cy);
        else if (c == 40)
          ParseDouble(v, &w);
        else if (c == 41)
          ParseDouble(v, &h);
        else if (c == 68)
          ParseIntFlexible(v, &onOff);
        else if (c == 69)
          ParseIntFlexible(v, &id);
        else if (c == 340)
          clipHandle = normalizeHandle(Trim(v));
        else if (c == 12)
          ParseDouble(v, &vcx);
        else if (c == 22)
          ParseDouble(v, &vcy);
        else if (c == 16)
          ParseDouble(v, &dx);
        else if (c == 26)
          ParseDouble(v, &dy);
        else if (c == 36)
          ParseDouble(v, &dz);
        else if (c == 45)
          ParseDouble(v, &vh);
        else if (c == 51)
          ParseDouble(v, &twist);
        else if (c == 90) {
          ParseIntFlexible(v, &flags);
          hasFlags = true;
        } else if (c == 8)
          vp.layer = Trim(v);
        else if (c == 331) {
          const auto it = layerNameByHandle.find(Trim(v));
          if (it != layerNameByHandle.end())
            vp.frozenLayers.push_back(it->second);
        }
      }
      // AutoCAD's own sheet-spanning viewport is chrome, not a user viewport.
      if (id == 1 || (L.sheetWidthIn() > 1.0 && w >= L.sheetWidthIn() * 0.99 && h >= L.sheetHeightIn() * 0.99))
        continue;
      vp.paperWIn = w;
      vp.paperHIn = h;
      vp.paperXIn = cx - w * 0.5;
      vp.paperYIn = cy - h * 0.5;
      if (h > 1e-6 && vh > 0.0)
        vp.scaleModelPerPaperIn = vh / h;
      vp.modelCenterX = vcx;  // world coordinates, as Viewport::modelCenterX holds them
      vp.modelCenterY = vcy;
      vp.on = onOff != 0 && (!hasFlags || (flags & 32768) != 0);
      vp.locked = hasFlags && (flags & 16384) != 0;
      vp.hidePlot = hasFlags && (flags & 2048) != 0;
      const double len = std::sqrt(dx * dx + dy * dy + dz * dz);
      if (len > 1e-9) {
        vp.camElevationDeg = static_cast<float>(std::asin(std::clamp(dz / len, -1.0, 1.0)) * (180.0 / kPiD));
        vp.camAzimuthDeg = (std::fabs(dx) + std::fabs(dy) < 1e-9)
                               ? 0.f
                               : static_cast<float>(std::atan2(-dx, -dy) * (180.0 / kPiD));
      }
      vp.camRollDeg = static_cast<float>(twist * (180.0 / kPiD));
      if (const auto clip = clipBoundaryByHandle.find(clipHandle); clip != clipBoundaryByHandle.end())
        vp.clipBoundary = clip->second;
      L.viewports.push_back(std::move(vp));
      ++nRead;
      continue;
    }
    // Everything else: read it with the model-space reader, with the paper-space tags removed so the
    // reader does not skip it, into a scratch state at origin 0 and one unit per plotted inch.
    if (EqCiNorm(recordType, "LINE") && dimensions.count(dxf_dimension::ReadData(t, r.lo + 1, r.hi)) != 0)
      continue;  // a stroke of a dimension, which its label restores
    if (EqCiNorm(recordType, "ATTRIB") || EqCiNorm(recordType, "SEQEND"))
      continue;  // read with its INSERT
    size_t hi = r.hi;
    if (EqCiNorm(recordType, "INSERT"))
      while (hi < t.size() && t[hi].code == 0 && (EqCiNorm(t[hi].value, "ATTRIB") || EqCiNorm(t[hi].value, "SEQEND"))) {
        const bool last = EqCiNorm(t[hi].value, "SEQEND");
        do
          ++hi;
        while (hi < t.size() && t[hi].code != 0);
        if (last)
          break;
      }
    std::vector<DxfPair> sub;
    sub.reserve(hi - r.lo);
    for (size_t k = r.lo; k < hi; ++k)
      if (!(t[k].code == 67 || t[k].code == 410))
        sub.push_back(t[k]);
    AppCommandState scratch;
    scratch.drawing.worldDocumentOriginX = 0.0;
    scratch.drawing.worldDocumentOriginY = 0.0;
    scratch.drawing.modelUnitsPerPlottedInch = 1.f;
    double mag = 0;
    int skPaper = 0, skVp = 0, skUnknown = 0, degenerate = 0;
    std::unordered_map<std::string, int> skipCounts;
    ParseEntityRegion(sub, 0, sub.size(), scratch, plotStyleNamesByHandle, &blockDefs, xfRoot, 0, &mag, &skPaper, &skVp,
                      &skUnknown, &skipCounts, nullptr, &textStyles, &degenerate, /*preserveInsertRefs=*/true, nativeDimensions, /*restoreExportedDimensions=*/true);
    for (const auto& skipped : skipCounts)
      unsupportedPaperCounts[skipped.first] += skipped.second;
    malformedPaperCurves += degenerate;
    for (CadAnnotation& an : scratch.drawing.cadAnnotations) {
      CadAnnotationFlattenToPlan(an);  // a sheet is flat (issue #1700)
      // A sheet TEXT keeps its top-left; the file has its baseline (paper inches: 1 unit per inch).
      if (!CadAnnotationIsDimension(an))
        CadPaperTextBaselineShift(an, CadAnnotationHeightWorld(an, 1.0), true);
    }
    AppendScratchToPaperLayout(L, scratch);
    for (size_t refIndex = 0; refIndex < scratch.drawing.cadBlockRefs.size(); ++refIndex) {
      CadBlockRef& ref = scratch.drawing.cadBlockRefs[refIndex];
      for (CadBlockAttrValue& value : ref.attributes)  // the definitions' text heights are at the drawing's scale
        value.height /= std::max(st.drawing.modelUnitsPerPlottedInch, 1.e-6f);
      L.paperBlockRefs.push_back(ref);
      if (refIndex < scratch.drawing.cadBlockRefAttrs.size())
        L.paperBlockRefAttrs.push_back(scratch.drawing.cadBlockRefAttrs[refIndex]);
      else
        L.paperBlockRefAttrs.emplace_back();
    }
    ++nRead;
  }
  for (const auto& skipped : unsupportedPaperCounts)
    log.push_back("DXF import — skipped paper-space \"" + skipped.first + "\" × " +
                  std::to_string(skipped.second) + ".");
  if (malformedPaperCurves > 0)
    log.push_back("DXF import — refused " + std::to_string(malformedPaperCurves) +
                  " malformed paper-space ARC/CIRCLE record(s) (zero-length extrusion).");
  st.drawing.paperLayouts = std::move(layouts);
  log.push_back("DXF import — " + std::to_string(st.drawing.paperLayouts.size()) + " paper layout(s), " +
                std::to_string(nRead) + " paper-space entit" + (nRead == 1 ? "y" : "ies") + " (REQ-113).");
  return nRead;
}

// REQ-113 acceptance (15): activate the layout named by the HEADER's $CTAB. A missing or unknown name
// (or "Model") activates model space, so a stale index from the previous drawing never survives.
void ActivateDxfCurrentTab(const std::vector<DxfPair>& t, AppCommandState& st) {
  std::string ctab;
  size_t hb = 0, he = 0;
  if (FindSectionBounds(t, "HEADER", &hb, &he)) {
    for (size_t i = hb; i + 1 < he; ++i) {
      if (t[i].code != 9 || t[i].value != "$CTAB")
        continue;
      for (size_t k = i + 1; k < he && t[k].code != 9; ++k)
        if (t[k].code == 1) {
          ctab = Trim(t[k].value);
          break;
        }
      break;
    }
  }
  int active = kModelSpaceIndex;
  for (size_t i = 0; i < st.drawing.paperLayouts.size(); ++i)
    if (!ctab.empty() && !EqCiStr(ctab, "Model") && EqCiStr(st.drawing.paperLayouts[i].name, ctab))
      active = static_cast<int>(i);
  st.activeSpaceIndex = active;
  st.lastPaperLayoutIndex = std::max(0, active);
}

json BuildRoot(const AppCommandState& st) {
  json root;
  root["format"] = "gosurvey";
  root["version"] = kGsFormatVersion;

  json doc;
  doc["worldDocumentOriginX"] = st.drawing.worldDocumentOriginX;
  {  // REQ-483.4: written only when it differs from the default, so legacy drawings save unchanged
    const alignment::StationFormat& sf = st.drawing.alignmentStationFormat;
    const alignment::StationFormat def{};
    if (sf.delimiter != def.delimiter || sf.digitsRight != def.digitsRight || sf.decimals != def.decimals ||
        sf.prefix != def.prefix || sf.suffix != def.suffix)
      doc["stationFormat"] = {{"delimiter", sf.delimiter == '\0' ? std::string() : std::string(1, sf.delimiter)},
                              {"digits", sf.digitsRight},
                              {"decimals", sf.decimals},
                              {"prefix", sf.prefix},
                              {"suffix", sf.suffix}};
  }
  doc["worldDocumentOriginY"] = st.drawing.worldDocumentOriginY;
  // The section plane (REQ-343 amended, GitHub issue #479 acceptance 8). Additive: a reader that
  // does not know the key ignores it, and a file saved before this loads with the clip off — the
  // same "legacy file loads unchanged" rule every other additive section here follows (ADR-020
  // (d)), so no kGsFormatVersion bump. Local coordinates, like every other frame in this file.
  //
  // Gated on `viewportSectionClipFrameValid`, NOT just `viewportSectionClip` — REQ-341's
  // `SECTIONCLIP` (aimed from the active UCS, no face) stays the view state it always was and is
  // still NEVER written to `internal document payload`, exactly like it is never undo-tracked (see
  // `CaptureGeometrySnapshot`'s comment, ADR-059 (i)). Without this gate a plain `SECTIONCLIP ON`
  // with no `SECTIONPLANE` ever placed would start round-tripping through save/reopen, which REQ-341
  // explicitly rules out.
  if (st.viewportSectionClip && st.viewportSectionClipFrameValid) {
    json sp;
    sp["active"] = true;
    sp["frameValid"] = true;
    sp["frame"] = UcsFrameToJson(st.viewportSectionClipFrame);
    sp["offset"] = st.viewportSectionClipOffset;
    sp["flip"] = st.viewportSectionClipFlip;
    if (st.viewportSectionClipExtent.valid) {
      json ext;
      ext["cu"] = st.viewportSectionClipExtent.cu;
      ext["cv"] = st.viewportSectionClipExtent.cv;
      ext["halfU"] = st.viewportSectionClipExtent.halfU;
      ext["halfV"] = st.viewportSectionClipExtent.halfV;
      sp["extent"] = std::move(ext);
    }
    doc["sectionPlane"] = std::move(sp);
  }
  // REQ-076: the id counter is saved so ids are not reused across a save/load, which is what makes a
  // stored reference safe over a file's whole life rather than only within one session.
  doc["nextEntityId"] = st.nextEntityId;
  // Named point groups (REQ-067). Additive section — a reader that does not know it ignores it, and
  // a file without it loads with no groups. Rules only: membership is resolved from the current
  // points on demand, so persisting a member list would only let it go stale.
  {
    json groups = json::array();
    for (const PointGroup& g : st.drawing.pointGroups) {
      json o;
      o["name"] = g.name;
      o["idRanges"] = g.rule.idRangesText;
      o["descriptionMatch"] = g.rule.descriptionMatch;
      o["rawDescriptionMatch"] = g.rule.rawDescriptionMatch;
      o["explicitIds"] = g.rule.explicitIds;
      o["pointStyleName"] = g.pointStyleName;
      o["labelStyleName"] = g.labelStyleName;
      o["displayPriority"] = g.displayPriority;
      o["pointStyleOverride"] = g.pointStyleOverride;
      o["labelStyleOverride"] = g.labelStyleOverride;
      groups.push_back(std::move(o));
    }
    doc["pointGroups"] = std::move(groups);
  }
  // Field-to-Finish (issue #1860): drawing-owned code library, auto-rebuild toggle, detached keys,
  // and auto-expanded descriptions. Additive section; older readers ignore it.
  {
    const auto& f2fState = st.drawing.fieldToFinish;
    json f2fObj = json::object();
    f2fObj["autoRebuild"] = f2fState.autoRebuild;
    json libObj = json::object();
    libObj["name"] = f2fState.library.name;
    json entriesArr = json::array();
    for (const auto& e : f2fState.library.entries) {
      if (e.code.empty()) continue;
      json eo = json::object();
      eo["code"] = e.code;
      if (!e.fullDescription.empty()) eo["fullDescription"] = e.fullDescription;
      if (!e.layer.empty()) eo["layer"] = e.layer;
      if (!e.color.empty() && e.color != "ByLayer") eo["color"] = e.color;
      if (!e.linetype.empty() && e.linetype != "ByLayer") eo["linetype"] = e.linetype;
      eo["kind"] = (e.kind == GoSurvey::Survey::f2f::FeatureKind::Line) ? "line" : "point";
      if (e.breakline) eo["breakline"] = true;
      if (!e.connect3d) eo["connect3d"] = false;
      if (e.arcFit != GoSurvey::Survey::f2f::ArcFit::Off) eo["arcFit"] = f2fio::ArcFitName(e.arcFit);
      if (e.squareCorners) eo["squareCorners"] = true;
      if (e.utilityStructure) eo["utilityStructure"] = true;
      if (e.treeFeature) eo["treeFeature"] = true;
      if (!e.pointStyleName.empty()) eo["pointStyleName"] = e.pointStyleName;
      if (!e.labelStyleName.empty()) eo["labelStyleName"] = e.labelStyleName;
      if (!e.blockName.empty()) eo["blockName"] = e.blockName;
      if (e.blockScale != 1.0) eo["blockScale"] = e.blockScale;
      entriesArr.push_back(std::move(eo));
    }
    libObj["entries"] = std::move(entriesArr);
    if (!f2fState.library.aliases.empty()) {
      json aliasArr = json::array();
      for (const auto& a : f2fState.library.aliases) {
        if (a.fromCode.empty() || a.toCode.empty()) continue;
        json ao = json::object();
        ao["from"] = a.fromCode;
        ao["to"] = a.toCode;
        aliasArr.push_back(std::move(ao));
      }
      if (!aliasArr.empty()) libObj["aliases"] = std::move(aliasArr);
    }
    if (!f2fState.library.treeSpecies.empty()) {
      json spArr = json::array();
      for (const auto& sp : f2fState.library.treeSpecies) {
        if (sp.code.empty() || sp.fullName.empty()) continue;
        json so = {{"code", sp.code}, {"name", sp.fullName}};
        if (sp.conifer) so["conifer"] = true;
        spArr.push_back(std::move(so));
      }
      if (!spArr.empty()) libObj["treeSpecies"] = std::move(spArr);
    }
    if (std::isfinite(f2fState.library.treeCanopyRatio) && f2fState.library.treeCanopyRatio >= 0.0 &&
        f2fState.library.treeCanopyRatio != 1.0) {
      libObj["treeCanopyRatio"] = std::min(f2fState.library.treeCanopyRatio, 20.0);
    }
    if (!f2fState.library.treeShowLabel) libObj["treeShowLabel"] = false;
    if (f2fState.library.treeShowPointLabel) libObj["treeShowPointLabel"] = true;
    f2fObj["library"] = std::move(libObj);
    if (!f2fState.pointCodeOverrides.empty()) {
      json ovObj = json::object();
      for (const auto& [ptId, code] : f2fState.pointCodeOverrides) {
        ovObj[std::to_string(ptId)] = code;
      }
      if (!ovObj.empty()) f2fObj["pointCodeOverrides"] = std::move(ovObj);
    }
    if (!f2fState.detachedKeys.empty()) f2fObj["detachedKeys"] = f2fState.detachedKeys;
    if (!f2fState.detachedEntityIds.empty()) f2fObj["detachedEntityIds"] = f2fState.detachedEntityIds;
    if (!f2fState.autoExpandedDescriptions.empty()) {
      json expObj = json::object();
      for (const auto& [ptId, desc] : f2fState.autoExpandedDescriptions)
        expObj[std::to_string(ptId)] = desc;
      f2fObj["autoExpandedDescriptions"] = std::move(expObj);
    }
    if (!f2fState.autoSuppressedPointLabels.empty()) {
      json supArr = json::array();
      for (int ptId : f2fState.autoSuppressedPointLabels) supArr.push_back(ptId);
      f2fObj["autoSuppressedPointLabels"] = std::move(supArr);
    }
    if (f2fState.customReviewThresholds) {
      const auto& rt = f2fState.reviewThresholds;
      json rtObj = json::object();
      rtObj["rodHeightJump"] = rt.rodHeightJump;
      rtObj["zigZagTurnDeg"] = rt.zigZagTurnDeg;
      rtObj["crossingElevDelta"] = rt.crossingElevDelta;
      rtObj["duplicateTolerance"] = rt.duplicateTolerance;
      rtObj["surfaceSpikeGradePct"] = rt.surfaceSpikeGradePct;
      rtObj["surfaceSpikeNeighborRatio"] = rt.surfaceSpikeNeighborRatio;
      rtObj["arcTolerance"] = rt.arcTolerance;
      rtObj["arcMinRadius"] = rt.arcMinRadius;
      rtObj["arcMaxRadius"] = rt.arcMaxRadius;
      rtObj["buildingSquareAngleDeg"] = rt.buildingSquareAngleDeg;
      rtObj["buildingSquareMaxMove"] = rt.buildingSquareMaxMove;
      if (!rt.codeOverrides.empty()) {
        json ovArr = json::array();
        for (const auto& ov : rt.codeOverrides) {
          json ovo = json::object();
          ovo["code"] = ov.code;
          if (ov.rodHeightJump > 0.0) ovo["rodHeightJump"] = ov.rodHeightJump;
          if (ov.zigZagTurnDeg > 0.0) ovo["zigZagTurnDeg"] = ov.zigZagTurnDeg;
          ovArr.push_back(std::move(ovo));
        }
        rtObj["codeOverrides"] = std::move(ovArr);
      }
      f2fObj["reviewThresholds"] = std::move(rtObj);
    }
    f2fObj["curveLabels"] = static_cast<int>(f2fState.curveLabels);
    if (!f2fState.straightSpans.empty()) {
      json spans = json::array();
      for (const auto& s : f2fState.straightSpans)
        spans.push_back({{"code", s.code}, {"string", s.stringNumber}, {"points", s.pointIds}});
      f2fObj["straightSpans"] = std::move(spans);
    }
    if (!f2fState.unsquaredBuildings.empty()) {
      json bldgs = json::array();
      for (const auto& b : f2fState.unsquaredBuildings)
        bldgs.push_back({{"code", b.code}, {"string", b.stringNumber}, {"points", b.pointIds}});
      f2fObj["unsquaredBuildings"] = std::move(bldgs);
    }
    if (!f2fState.utilityPipeLinks.empty()) {
      json links = json::array();
      for (const auto& l : f2fState.utilityPipeLinks) {
        json lo = {{"from", l.fromPointId}, {"to", l.toPointId}};
        if (l.sizeInches > 0.0) lo["sizeInches"] = l.sizeInches;
        if (!l.material.empty()) lo["material"] = l.material;
        links.push_back(std::move(lo));
      }
      f2fObj["utilityPipeLinks"] = std::move(links);
    }
    if (!f2fState.dismissedReviewKeys.empty()) {
      f2fObj["dismissedReviewKeys"] = f2fState.dismissedReviewKeys;
    }
    if (f2fState.legendOptions != GoSurvey::Survey::f2f::DrawingLegendOptions{}) {
      const auto& lo = f2fState.legendOptions;
      f2fObj["legendOptions"] = {
          {"title", lo.title}, {"columns", lo.columns},
          {"sortOrder", static_cast<int>(lo.sortOrder)}, {"showCategoryHeaders", lo.showCategoryHeaders},
          {"includeContours", lo.includeContours}, {"includeUtilityPipes", lo.includeUtilityPipes},
          {"includeBoundaryLines", lo.includeBoundaryLines}};
    }
    if (!f2fState.rawObservations.empty() || !f2fState.rawObservations.auditTrail.empty()) {
      const auto& raw = f2fState.rawObservations;
      json rawObj = json::object();
      rawObj["sourceFileName"] = raw.sourceFileName;
      rawObj["metersPerUnit"] = raw.metersPerUnit;
      rawObj["scaleFactor"] = raw.scaleFactor;
      rawObj["refractionCoeff"] = raw.refractionCoeff;
      if (!raw.knownPoints.empty()) {
        json arr = json::array();
        for (const auto& kp : raw.knownPoints) {
          arr.push_back({{"name", kp.name}, {"pointId", kp.pointId}, {"e", kp.easting}, {"n", kp.northing},
                         {"z", kp.elevation}, {"hasZ", kp.hasElevation}, {"rawCode", kp.rawCode},
                         {"line", kp.sourceLine}, {"ts", kp.timestampIso}});
        }
        rawObj["knownPoints"] = std::move(arr);
      }
      if (!raw.setups.empty()) {
        json arr = json::array();
        for (const auto& s : raw.setups) {
          arr.push_back({{"setupNumber", s.setupNumber}, {"occupiedName", s.occupiedName},
                         {"occupiedPointId", s.occupiedPointId}, {"hasExplicitCoords", s.hasExplicitCoords},
                         {"e", s.explicitEasting}, {"n", s.explicitNorthing}, {"z", s.explicitElevation},
                         {"hasZ", s.hasExplicitElevation}, {"backsightName", s.backsightName},
                         {"hasBsAz", s.hasBacksightAzimuth}, {"bsAz", s.backsightAzimuthDeg},
                         {"bsCircle", s.backsightCircleDeg}, {"origHi", s.origInstrumentHeight},
                         {"hi", s.instrumentHeight}, {"hasHi", s.hasInstrumentHeight}, {"line", s.sourceLine},
                         {"ts", s.timestampIso}});
        }
        rawObj["setups"] = std::move(arr);
      }
      if (!raw.shots.empty()) {
        json arr = json::array();
        for (const auto& sh : raw.shots) {
          arr.push_back({{"pointId", sh.pointId}, {"pointName", sh.pointName}, {"rawCode", sh.rawCode},
                         {"kind", static_cast<int>(sh.kind)}, {"setupIndex", sh.setupIndex}, {"line", sh.sourceLine},
                         {"order", sh.shotOrder}, {"ts", sh.timestampIso},
                         {"hz", sh.horizAngleDeg}, {"hasHz", sh.hasHorizAngle}, {"va", sh.vertAngleDeg},
                         {"isZenith", sh.isZenithAngle}, {"hasVa", sh.hasVertAngle}, {"sd", sh.slopeDist},
                         {"hasSd", sh.hasSlopeDist}, {"hd", sh.horizDist}, {"hasHd", sh.hasHorizDist},
                         {"pc", sh.prismConstant}, {"hasPc", sh.hasPrismConstant}, {"curvRef", sh.curvRefEnabled},
                         {"baseE", sh.baseEasting}, {"baseN", sh.baseNorthing}, {"baseZ", sh.baseElevation},
                         {"usesSetupHi", sh.usesSetupInstrumentHeight}, {"origHi", sh.origInstrumentHeight},
                         {"hi", sh.instrumentHeight}, {"hasHi", sh.hasInstrumentHeight},
                         {"origHr", sh.origRodHeight}, {"hr", sh.rodHeight}, {"hasHr", sh.hasRodHeight},
                         {"lastE", sh.lastAppliedEasting}, {"lastN", sh.lastAppliedNorthing},
                         {"lastZ", sh.lastAppliedElevation}, {"hasLast", sh.hasLastApplied}});
        }
        rawObj["shots"] = std::move(arr);
      }
      if (!raw.auditTrail.empty()) {
        json arr = json::array();
        for (const auto& ae : raw.auditTrail) {
          json pts = json::array();
          for (const auto& d : ae.affectedPoints) {
            pts.push_back({{"pointId", d.pointId}, {"shotIndex", d.shotIndex}, {"pointName", d.pointName},
                           {"previousHeight", d.previousHeight}, {"hasPreviousHeight", d.hasPreviousHeight},
                           {"dE", d.dE}, {"dN", d.dN}, {"dZ", d.dZ}, {"dist3d", d.dist3d},
                           {"skippedHandEdited", d.skippedHandEdited}});
          }
          arr.push_back({{"timestampIso", ae.timestampIso}, {"userName", ae.userName}, {"field", ae.field},
                         {"scopeLabel", ae.scopeLabel}, {"originalValue", ae.originalValue},
                         {"newValue", ae.newValue}, {"affectedPoints", std::move(pts)}});
        }
        rawObj["auditTrail"] = std::move(arr);
      }
      if (!raw.lastAppliedByPointId.empty()) {
        json baseObj = json::object();
        for (const auto& [ptId, base] : raw.lastAppliedByPointId) {
          baseObj[std::to_string(ptId)] = {{"e", base.easting}, {"n", base.northing}, {"z", base.elevation}};
        }
        rawObj["lastAppliedByPointId"] = std::move(baseObj);
      }
      f2fObj["rawObservations"] = std::move(rawObj);
    }
    doc["fieldToFinish"] = std::move(f2fObj);
  }
  gsio::WriteFieldPhotosJson(st.drawing.fieldPhotos, doc);
  doc["modelUnitsPerPlottedInch"] = st.drawing.modelUnitsPerPlottedInch;
  doc["drawingInsUnits"] = st.drawing.drawingInsUnits;
  const auto& source = st.drawing.sourceDrawing;
  if (source.present) {
    doc["sourceDwgHeader"] = {{"insUnits", source.insUnits},
                              {"importedInsUnits", source.importedInsUnits},
                              {"measurement", source.measurement},
                              {"linearUnits", source.linearUnits},
                              {"linearPrecision", source.linearPrecision},
                              {"limitsMin", source.limitsMin},
                              {"limitsMax", source.limitsMax}};
  }
  doc["drawingSettings"] = DrawingSettingsToJson(st.drawing.drawingSettings);  // REQ-357; additive: absent opens with the defaults
  doc["defaultPlottedTextHeightInches"] = st.drawing.defaultPlottedTextHeightInches;
  doc["currentLayer"] = st.drawing.currentLayer;
  doc["currentColor"] = st.drawing.currentColor;  // REQ-356; additive, older readers ignore it
  // Named text styles (REQ-044). Additive — older readers ignore it; no kGsFormatVersion bump.
  doc["activeTextStyleName"] = st.drawing.activeTextStyleName;
  {
    json styles = json::array();
    for (const TextStyle& s : st.drawing.textStyles) {
      json o;
      o["name"] = s.name;
      if (!s.fontFamily.empty()) o["fontFamily"] = s.fontFamily;
      o["heightInches"] = s.heightInches;
      if (!s.props.empty()) o["props"] = s.props;
      o["widthFactor"] = s.widthFactor;
      if (s.obliqueDeg != 0.0) o["obliqueDeg"] = s.obliqueDeg;
      if (s.bold)   o["bold"] = true;
      if (s.italic) o["italic"] = true;
      styles.push_back(std::move(o));
    }
    doc["textStyles"] = std::move(styles);
  }
  // Named surface styles (REQ-070 / ADR-036 (d)). Additive, no kGsFormatVersion bump — ADR-020 (d),
  // the same rule the mesh and surface sections follow.
  //
  // **Written only when the table holds more than the untouched default**, so a drawing with no
  // surfaces — or one whose surfaces all use an unedited "Standard" — still serialises byte for byte
  // as it did before this section existed. Resave idempotence is what BUG-015 and BUG-019 were both
  // made of, and a section that appears on every file the moment it is opened is exactly that defect.
  {
    const bool onlyUntouchedStandard =
        st.drawing.surfaceStyles.size() == 1 && st.drawing.surfaceStyles[0] == SurfaceStyles::StandardSurfaceStyle();
    if (!st.drawing.surfaceStyles.empty() && !onlyUntouchedStandard) {
      const auto componentToJson = [](const SurfaceComponentStyle& c) {
        json o;
        o["visible"] = c.visible;
        o["color"] = c.color;
        o["linetype"] = c.linetype;
        o["lineweightMm"] = c.lineweightMm;
        return o;
      };
      const auto bandsToJson = [](const std::vector<SurfaceBand>& bands) {
        json a = json::array();
        for (const SurfaceBand& b : bands) {
          json o;
          o["upperBound"] = b.upperBound;
          o["color"] = b.color;
          a.push_back(std::move(o));
        }
        return a;
      };
      json styles = json::array();
      for (const SurfaceStyle& s : st.drawing.surfaceStyles) {
        json o;
        o["name"] = s.name;
        o["triangles"] = componentToJson(s.triangles);
        o["border"] = componentToJson(s.border);
        o["majorContour"] = componentToJson(s.majorContour);
        o["minorContour"] = componentToJson(s.minorContour);
        o["points"] = componentToJson(s.points);
        o["minorIntervalFt"] = s.minorIntervalFt;
        o["majorIntervalFt"] = s.majorIntervalFt;
        // REQ-072 analysis (ADR-036 (g)). Written only when the style actually carries some, so a
        // drawing saved before REQ-072 existed — and any style that never opens the Analysis tab —
        // still resaves byte for byte. The same rule the section around it follows, applied per
        // style: a key that appears on every file the moment it is opened is what BUG-015 and
        // BUG-019 were both made of.
        if (s.analysisMode != SurfaceAnalysisMode::None || s.slopeArrowsOn || !s.bands.empty() ||
            !s.arrowBands.empty() || !s.userContourFt.empty() || s.contourSmoothPasses != 0 ||
            s.contourLabelSpacingFt != 0.0) {
          o["analysisMode"] = static_cast<int>(s.analysisMode);
          o["slopeArrowsOn"] = s.slopeArrowsOn;
          o["bands"] = bandsToJson(s.bands);
          o["arrowBands"] = bandsToJson(s.arrowBands);
          if (!s.userContourFt.empty())
            o["userContourFt"] = s.userContourFt;
          if (s.contourSmoothPasses != 0)
            o["contourSmoothPasses"] = s.contourSmoothPasses;
          if (s.contourLabelSpacingFt != 0.0)
            o["contourLabelSpacingFt"] = s.contourLabelSpacingFt;
        }
        styles.push_back(std::move(o));
      }
      doc["surfaceStyles"] = std::move(styles);
    }
  }
  {
    const bool onlyUntouchedStandard =
        st.drawing.alignmentStyles.size() == 1 && st.drawing.alignmentStyles[0] == AlignmentStyles::StandardAlignmentStyle();
    if (!st.drawing.alignmentStyles.empty() && !onlyUntouchedStandard) {
      const auto componentToJson = [](const SurfaceComponentStyle& c) {
        json o;
        o["visible"] = c.visible;
        o["color"] = c.color;
        o["linetype"] = c.linetype;
        o["lineweightMm"] = c.lineweightMm;
        return o;
      };
      json styles = json::array();
      for (const AlignmentStyle& s : st.drawing.alignmentStyles) {
        json o;
        o["name"] = s.name;
        o["tangent"] = componentToJson(s.tangent);
        o["curve"] = componentToJson(s.curve);
        o["spiral"] = componentToJson(s.spiral);
        o["ticks"] = componentToJson(s.ticks);  // REQ-491
        o["majorTickLength"] = s.majorTickLength;
        o["minorTickLength"] = s.minorTickLength;
        o["tickSide"] = s.tickSide;
        o["markers"] = componentToJson(s.markers);
        o["markerHalfSize"] = s.markerHalfSize;
        o["arrows"] = componentToJson(s.arrows);
        o["arrowLength"] = s.arrowLength;
        o["labelsVisible"] = s.labelsVisible;
        if (!s.checkSetName.empty()) o["checkSet"] = s.checkSetName;  // REQ-502 / D-2026-11-04-b
        if (!s.codeMarkers.empty()) {  // REQ-491 per-code markers
          json markers = json::array();
          for (const AlignmentMarkerSpec& m : s.codeMarkers)
            markers.push_back({{"code", m.code}, {"shape", static_cast<int>(m.shape)}, {"halfSize", m.halfSize},
                               {"color", m.color}});
          o["codeMarkers"] = std::move(markers);
        }
        styles.push_back(std::move(o));
      }
      doc["alignmentStyles"] = std::move(styles);
    }
  }
  if (st.drawing.alignmentStyleCurrent != AlignmentStyles::kStandardName) doc["alignmentStyleCurrent"] = st.drawing.alignmentStyleCurrent;
  {
    const bool onlyUntouchedStandard =
        st.drawing.alignmentLabelSets.size() == 1 && st.drawing.alignmentLabelSets[0] == AlignmentLabelSets::StandardLabelSet();
    if (!st.drawing.alignmentLabelSets.empty() && !onlyUntouchedStandard) {
      json sets = json::array();
      for (const AlignmentLabelSet& s : st.drawing.alignmentLabelSets) {
        json o;
        o["name"] = s.name;
        o["majorStationsOn"] = s.majorStationsOn;
        o["minorStationsOn"] = s.minorStationsOn;
        o["equationsOn"] = s.equationsOn;  // REQ-492.1
        o["geometryPointsOn"] = s.geometryPointsOn;  // D-2026-11-04-c
        o["designSpeedsOn"] = s.designSpeedsOn;
        o["majorInterval"] = s.majorInterval;
        o["minorInterval"] = s.minorInterval;
        json styles;  // REQ-492.5: the label style of each item
        styles["major"] = s.majorStyle;
        styles["geometry"] = s.geometryStyle;
        styles["speeds"] = s.speedStyle;
        styles["equations"] = s.equationStyle;
        styles["segments"] = s.segmentStyle;
        styles["offsets"] = s.offsetStyle;
        o["styles"] = std::move(styles);
        if (!s.geometryCodes.empty()) o["geometryCodes"] = s.geometryCodes;  // REQ-492.1 repeated items
        if (!s.extraGeometryItems.empty()) {
          json items = json::array();
          for (const AlignmentGeometryLabelItem& item : s.extraGeometryItems)
            items.push_back({{"style", item.style}, {"codes", item.codes}});
          o["geometryItems"] = std::move(items);
        }
        if (s.profileGeometryPointsOn) o["profileGeometryPointsOn"] = true;  // REQ-492.1 placeholders
        if (s.superelevationPointsOn) o["superelevationPointsOn"] = true;
        sets.push_back(std::move(o));
      }
      doc["alignmentLabelSets"] = std::move(sets);
    }
  }
  {  // REQ-492.5: alignment label styles (omitted while only an untouched Standard exists)
    const bool onlyUntouchedStandard = st.drawing.alignmentLabelStyles.size() == 1 &&
                                       st.drawing.alignmentLabelStyles[0] == AlignmentLabelStyles::StandardLabelStyle();
    if (!st.drawing.alignmentLabelStyles.empty() && !onlyUntouchedStandard) {
      json styles = json::array();
      for (const AlignmentLabelStyle& s : st.drawing.alignmentLabelStyles) {
        json o;
        o["name"] = s.name;
        o["textStyle"] = s.textStyle;
        o["heightInches"] = s.heightInches;
        o["color"] = s.color;
        if (s.precision >= 0) o["precision"] = s.precision;  // REQ-492.5 formatting
        if (!s.prefix.empty()) o["prefix"] = s.prefix;
        if (!s.suffix.empty()) o["suffix"] = s.suffix;
        if (s.viewOriented) o["viewOriented"] = true;
        styles.push_back(std::move(o));
      }
      doc["alignmentLabelStyles"] = std::move(styles);
    }
  }
  {  // REQ-502: drawing-owned check sets (omitted when there are none)
    if (!st.drawing.alignmentCheckSets.empty()) {
      json sets = json::array();
      for (const alignment::AlignmentCheckSet& s : st.drawing.alignmentCheckSets) sets.push_back(CheckSetToJson(s));
      doc["alignmentCheckSets"] = std::move(sets);
    }
  }
  // Dimension style (issue #99). Single active style, additive, no version bump.
  {
    const DimensionStyle& ds = st.drawing.activeDimensionStyle;
    const DimensionStyle def = DimensionStyles::Default();
    const bool isDefault = (ds == def);
    if (!isDefault) {
      json o;
      o["name"] = ds.name;
      o["textSizeInches"] = ds.textSizeInches;
      if (!ds.textFont.empty()) o["textFont"] = ds.textFont;
      o["textColor"] = ds.textColor;
      o["textAlign"] = static_cast<int>(ds.textAlign);
      o["dimLineColor"] = ds.dimLineColor;
      o["dimLineType"] = ds.dimLineType;
      o["extLineColor"] = ds.extLineColor;
      o["extLineType"] = ds.extLineType;
      o["arrowSizeInches"] = ds.arrowSizeInches;
      o["arrowType"] = static_cast<int>(ds.arrowType);
      o["arrowColor"] = ds.arrowColor;
      o["unitFormat"] = static_cast<int>(ds.unitFormat);
      o["unitPrecision"] = ds.unitPrecision;
      o["unitScale"] = ds.unitScale;
      if (!ds.unitSuffix.empty()) o["unitSuffix"] = ds.unitSuffix;
      if (!ds.props.empty()) o["props"] = ds.props;
      doc["dimensionStyle"] = std::move(o);
    }
    doc["dimensionFeetInchesFrom"] = "inches";  // what Architectural and Engineering take a scaled length to be
    json all = json::array();
    std::vector<DimensionStyle> styles =
        st.drawing.dimensionStyles.empty() ? DimensionStyles::DefaultStyles() : st.drawing.dimensionStyles;
    auto active = std::find_if(styles.begin(), styles.end(), [&](const DimensionStyle& style) {
      return style.name == ds.name;
    });
    if (active == styles.end())
      styles.push_back(ds);
    else
      *active = ds;
    for (const DimensionStyle& style : styles) {
      json o;
      o["name"] = style.name;
      o["textSizeInches"] = style.textSizeInches;
      o["textFont"] = style.textFont;
      o["textColor"] = style.textColor;
      o["textAlign"] = static_cast<int>(style.textAlign);
      o["dimLineColor"] = style.dimLineColor;
      o["dimLineType"] = style.dimLineType;
      o["extLineColor"] = style.extLineColor;
      o["extLineType"] = style.extLineType;
      o["arrowSizeInches"] = style.arrowSizeInches;
      o["arrowType"] = static_cast<int>(style.arrowType);
      o["arrowColor"] = style.arrowColor;
      o["unitFormat"] = static_cast<int>(style.unitFormat);
      o["unitPrecision"] = style.unitPrecision;
      o["unitScale"] = style.unitScale;
      if (!style.unitSuffix.empty()) o["unitSuffix"] = style.unitSuffix;
      if (!style.props.empty()) o["props"] = style.props;
      all.push_back(std::move(o));
    }
    doc["dimensionStyles"] = std::move(all);
  }
  {
    const MultileaderStyle& ms = st.drawing.activeMultileaderStyle;
    const MultileaderStyle def = MultileaderStyles::Default();
    if (ms != def) {
      json o;
      if (!ms.name.empty() && ms.name != "Standard")
        o["name"] = ms.name;
      if (ms.annotativeDefault)
        o["annotativeDefault"] = true;
      o["textSizeInches"] = ms.textSizeInches;
      if (!ms.textFont.empty())
        o["textFont"] = ms.textFont;
      o["arrowSizeInches"] = ms.arrowSizeInches;
      o["landingGapInches"] = ms.landingGapInches;
      if (!ms.props.empty()) o["props"] = ms.props;
      doc["multileaderStyle"] = std::move(o);
    }
    json all = json::array();
    std::vector<MultileaderStyle> named =
        st.drawing.multileaderStyles.empty() ? MultileaderStyles::DefaultStyles() : st.drawing.multileaderStyles;
    auto active = std::find_if(named.begin(), named.end(), [&](const MultileaderStyle& style) {
      return style.name == ms.name;
    });
    if (active == named.end())
      named.push_back(ms);
    else
      *active = ms;
    for (const MultileaderStyle& style : named) {
      json item;
      item["name"] = style.name;
      item["textSizeInches"] = style.textSizeInches;
      item["textFont"] = style.textFont;
      item["arrowSizeInches"] = style.arrowSizeInches;
      item["landingGapInches"] = style.landingGapInches;
      item["annotativeDefault"] = style.annotativeDefault;
      if (!style.props.empty()) item["props"] = style.props;
      all.push_back(std::move(item));
    }
    doc["multileaderStyles"] = std::move(all);
  }
  {
    json styles = json::array();
    for (const CadTableStyle& style : st.drawing.tableStyles) {
      json o;
      o["name"] = style.name;
      o["point"] = style.point;
      o["headerRow"] = style.headerRow;
      o["textHeightInches"] = style.textHeightInches;
      o["columnWidthInches"] = style.columnWidthInches;
      o["rowHeightInches"] = style.rowHeightInches;
      o["columnHeaders"] = style.columnHeaders;
      o["columnExpressions"] = style.columnExpressions;
      o["columnWidths"] = style.columnWidths;
      if (!style.props.empty()) o["props"] = style.props;
      o["title"] = style.title;
      o["civilStyleName"] = style.civilStyleName;
      o["textStyleName"] = style.textStyleName;
      o["headerTextStyleName"] = style.headerTextStyleName;
      o["titleTextStyleName"] = style.titleTextStyleName;
      o["headerTextHeightInches"] = style.headerTextHeightInches;
      o["titleTextHeightInches"] = style.titleTextHeightInches;
      if (!style.dataTextColor.empty()) o["dataTextColor"] = style.dataTextColor;
      if (!style.headerTextColor.empty()) o["headerTextColor"] = style.headerTextColor;
      if (!style.titleTextColor.empty()) o["titleTextColor"] = style.titleTextColor;
      if (!style.gridLineColor.empty()) o["gridLineColor"] = style.gridLineColor;
      if (!style.borderColor.empty()) o["borderColor"] = style.borderColor;
      json columns = json::array();
      for (CadPointTableColumn column : style.pointColumns) columns.push_back(static_cast<int>(column));
      o["pointColumns"] = std::move(columns);
      styles.push_back(std::move(o));
    }
    doc["tableStyles"] = std::move(styles);
  }
  // Paper space layouts (REQ-031). Viewports/frozen layers persist in a later increment.
  {
    // REQ-155: while floating model space is entered, the floating viewport's active UCS is held
    // live in st.activeUcs and has not yet been folded back into its Viewport — serialize the live
    // one for that viewport so a save mid-float records what the user sees.
    auto liveViewportUcs = [&](const PaperLayout& l, const Viewport& v) -> const ucs::Ucs& {
      if (st.floatingUcsSwapActive && st.floatingViewportLayout >= 0 &&
          static_cast<size_t>(st.floatingViewportLayout) < st.drawing.paperLayouts.size() &&
          &st.drawing.paperLayouts[static_cast<size_t>(st.floatingViewportLayout)] == &l &&
          st.floatingViewportIndex >= 0 &&
          static_cast<size_t>(st.floatingViewportIndex) < l.viewports.size() &&
          &l.viewports[static_cast<size_t>(st.floatingViewportIndex)] == &v)
        return st.activeUcs;
      return v.activeUcs;
    };
    json layouts = json::array();
    for (const PaperLayout& l : st.drawing.paperLayouts) {
      json o;
      o["name"] = l.name;
      o["portraitWidthIn"] = l.portraitWidthIn;
      o["portraitHeightIn"] = l.portraitHeightIn;
      o["landscape"] = l.landscape;
      o["presetIdx"] = l.presetIdx;
      o["pageSetupName"] = l.pageSetupName;
      if (!l.plotStyleTablePath.empty())
        o["plotStyleTablePath"] = l.plotStyleTablePath;
      o["fitToPaper"] = l.fitToPaper;
      o["scaleModelPerPaperIn"] = l.scaleModelPerPaperIn;
      o["plotArea"] = l.plotArea;
      o["offsetXIn"] = l.offsetXIn;
      o["offsetYIn"] = l.offsetYIn;
      o["centerPlot"] = l.centerPlot;
      o["viewPanX"] = l.viewPanX;
      o["viewPanY"] = l.viewPanY;
      o["viewZoom"] = l.viewZoom;
      o["viewInit"] = l.viewInit;
      json vps = json::array();
      for (const Viewport& v : l.viewports) {
        json vo;
        vo["paperXIn"] = v.paperXIn;
        vo["paperYIn"] = v.paperYIn;
        vo["paperWIn"] = v.paperWIn;
        vo["paperHIn"] = v.paperHIn;
        if (!v.clipBoundary.empty()) {
          json boundary = json::array();
          for (const Viewport::ClipVertex& vertex : v.clipBoundary)
            boundary.push_back({vertex.xIn, vertex.yIn, vertex.bulge});
          vo["clipBoundary"] = std::move(boundary);
        }
        vo["modelCenterX"] = v.modelCenterX;
        vo["modelCenterY"] = v.modelCenterY;
        vo["scaleModelPerPaperIn"] = v.scaleModelPerPaperIn;
        if (!v.annotationScaleName.empty())
          vo["annotationScaleName"] = v.annotationScaleName;
        vo["visualStyle"] = static_cast<int>(v.visualStyle);  // REQ-371 (additive)
        vo["camAzimuthDeg"] = v.camAzimuthDeg;      // REQ-061: per-viewport camera (additive)
        vo["camElevationDeg"] = v.camElevationDeg;
        vo["camRollDeg"] = v.camRollDeg;
        vo["camPerspective"] = v.camPerspective;
        vo["camFovDeg"] = v.camFovDeg;
        {
          const ucs::Ucs& vUcs = liveViewportUcs(l, v);  // REQ-155: per-viewport active UCS
          if (!ucs::IsWorld(vUcs))  // additive; absent on read = World (every legacy internal document payload)
            vo["ucs"] = UcsFrameToJson(vUcs);
        }
        vo["layer"] = v.layer;
        vo["frozenLayers"] = v.frozenLayers;
        vo["on"] = v.on;  // REQ-482: independent paper viewport display state.
        vo["locked"] = v.locked;
        vo["hidePlot"] = v.hidePlot;
        vo["vpColorLayers"] = v.vpColorLayers;    // REQ-046: per-viewport layer color override (parallel arrays)
        vo["vpColorValues"] = v.vpColorValues;
        vps.push_back(vo);
      }
      o["viewports"] = vps;
      // Native paper-space geometry (REQ-037): lines + text in paper inches, owned by the layout.
      o["paperLines"] = l.paperLines;  // flat x0,y0,z0,x1,y1,z1 per segment
      {
        json plAttrs = json::array();
        for (const EntityAttributes& a : l.paperLineAttrs) {
          json ao;
          EntityAttributesToJson(a, ao);
          plAttrs.push_back(ao);
        }
        o["paperLineAttrs"] = std::move(plAttrs);
        json pTexts = json::array();
        for (const CadAnnotation& a : l.paperTexts) {
          json ao;
          CadAnnotationToJson(a, ao);
          pTexts.push_back(ao);
        }
        o["paperTexts"] = std::move(pTexts);
        json ptAttrs = json::array();
        for (const EntityAttributes& a : l.paperTextAttrs) {
          json ao;
          EntityAttributesToJson(a, ao);
          ptAttrs.push_back(ao);
        }
        o["paperTextAttrs"] = std::move(ptAttrs);
      }
      // Full paper-space primitive store (REQ-038, ADR-013): circles/arcs/ellipses/polylines, paper inches.
      {
        auto attrsToJson = [](const std::vector<EntityAttributes>& src) {
          json arr = json::array();
          for (const EntityAttributes& a : src) {
            json ao;
            EntityAttributesToJson(a, ao);
            arr.push_back(ao);
          }
          return arr;
        };
        o["paperCircles"] = l.paperCircles;  // flat cx,cy,r triples
        o["paperCircleAttrs"] = attrsToJson(l.paperCircleAttrs);
        json arcs = json::array();
        for (const CadArc& a : l.paperArcs) {
          json ao;
          CadArcToJson(a, ao);
          arcs.push_back(ao);
        }
        o["paperArcs"] = std::move(arcs);
        o["paperArcAttrs"] = attrsToJson(l.paperArcAttrs);
        json ells = json::array();
        for (const CadEllipse& e : l.paperEllipses) {
          json eo;
          CadEllipseToJson(e, eo);
          ells.push_back(eo);
        }
        o["paperEllipses"] = std::move(ells);
        json pimgs = json::array();  // REQ-457 / issue #1010: sheet raster IMAGE underlays
        for (const CadRasterImage& im : l.paperImages) {
          json io;
          io["path"] = im.path;
          io["insX"] = im.insX;
          io["insY"] = im.insY;
          io["width"] = im.width;
          io["height"] = im.height;
          io["rotationRad"] = im.rotationRad;
          io["pixelW"] = im.pixelW;
          io["pixelH"] = im.pixelH;
          pimgs.push_back(io);
        }
        o["paperImages"] = std::move(pimgs);
        o["paperImageAttrs"] = attrsToJson(l.paperImageAttrs);
        o["paperEllAttrs"] = attrsToJson(l.paperEllAttrs);
        o["paperPolyOffsets"] = l.paperPolyOffsets;
        o["paperPolyVerts"] = l.paperPolyVerts;
        o["paperPolyVertsBulge"] = l.paperPolyVertsBulge;
        json pc = json::array();
        for (uint8_t c : l.paperPolyClosed)
          pc.push_back(static_cast<int>(c));
        o["paperPolyClosed"] = std::move(pc);
        o["paperPolyAttrs"] = attrsToJson(l.paperPolyAttrs);
        json pfills = json::array();
        for (const CadFilledRegion& fr : l.paperFilledRegions)
          pfills.push_back(FilledRegionToJson(fr));
        o["paperFilledRegions"] = std::move(pfills);
        o["paperFilledRegionAttrs"] = attrsToJson(l.paperFilledRegionAttrs);
        json pbr = json::array();
        for (const CadBlockRef& r : l.paperBlockRefs)
          pbr.push_back(CadBlockRefToJson(r));
        o["paperBlockRefs"] = std::move(pbr);
        o["paperBlockRefAttrs"] = attrsToJson(l.paperBlockRefAttrs);
        json psp = json::array();
        for (const CadSpline& s : l.paperSplines) {
          json so;
          so["degree"] = s.degree;
          so["periodic"] = s.periodic;
          so["knots"] = s.knots;
          so["ctrl"] = json::array();
          for (const ray3d::Vec3& p : s.ctrl)
            so["ctrl"].push_back({p.x, p.y, p.z});
          so["weights"] = s.weights;
          so["fit"] = json::array();
          for (const ray3d::Vec3& p : s.fit)
            so["fit"].push_back({p.x, p.y, p.z});
          psp.push_back(std::move(so));
        }
        o["paperSplines"] = std::move(psp);
        o["paperSplineAttrs"] = attrsToJson(l.paperSplineAttrs);
        json ppt = json::array();
        for (const CadPoint& p : l.paperPoints)
          ppt.push_back({p.x, p.y, p.z});
        o["paperPoints"] = std::move(ppt);
        o["paperPointAttrs"] = attrsToJson(l.paperPointAttrs);
        if (!l.paperMultileaders.empty()) {
          json leaders = json::array();
          for (const CadMultileader& ml : l.paperMultileaders)
            leaders.push_back(CadMultileaderToJson(ml));
          o["paperMultileaders"] = std::move(leaders);
          o["paperMultileaderAttrs"] = attrsToJson(l.paperMultileaderAttrs);
        }
        if (!l.paperTables.empty()) {
          json sheetTables = json::array();
          for (const CadTable& t : l.paperTables) {
            json table;
            CadTableToJson(t, table);
            sheetTables.push_back(std::move(table));
          }
          o["paperTables"] = std::move(sheetTables);
          o["paperTableAttrs"] = attrsToJson(l.paperTableAttrs);
        }
      }
      layouts.push_back(o);
    }
    doc["paperLayouts"] = layouts;
    doc["activeSpaceIndex"] = st.activeSpaceIndex;
    json setups = json::array();
    for (const PageSetup& ps : st.drawing.savedPageSetups) {
      json o;
      o["name"] = ps.name;
      o["presetIdx"] = ps.presetIdx;
      o["portraitWidthIn"] = ps.portraitWidthIn;
      o["portraitHeightIn"] = ps.portraitHeightIn;
      o["landscape"] = ps.landscape;
      o["fitToPaper"] = ps.fitToPaper;
      o["scaleModelPerPaperIn"] = ps.scaleModelPerPaperIn;
      o["plotArea"] = ps.plotArea;
      o["offsetXIn"] = ps.offsetXIn;
      o["offsetYIn"] = ps.offsetYIn;
      o["centerPlot"] = ps.centerPlot;
      if (!ps.plotStyleTablePath.empty())
        o["plotStyleTablePath"] = ps.plotStyleTablePath;
      setups.push_back(o);
    }
    doc["savedPageSetups"] = setups;
  }
  doc["lineVerts"] = st.drawing.userLinesFlat;
  json lineAttrs = json::array();
  for (const auto& a : st.drawing.userLineAttrs) {
    json o;
    EntityAttributesToJson(a, o);
    lineAttrs.push_back(std::move(o));
  }
  doc["lineAttrs"] = std::move(lineAttrs);
  // In memory circles are cx,cy,z,r (stride 4). On disk the long-standing "circles" key stays
  // cx,cy,r triples and Z rides in an additive "circlesZ" (one per circle), omitted when all zero
  // — same tolerant-key pattern as filled regions (ADR-020 (d)), no kGsFormatVersion bump. An
  // older build therefore still reads correct flat circles, and unchanged drawings still save
  // byte-identically.
  {
    json cxyr = json::array();
    json cz = json::array();
    json cn = json::array();
    bool anyZ = false;
    bool anyTilted = false;
    for (size_t ci = 0; ci < st.drawing.circleCount(); ++ci) {
      const CadCircleRecord c = st.drawing.circle(ci);
      cxyr.push_back(c.cx);
      cxyr.push_back(c.cy);
      cxyr.push_back(c.r);  // radius
      cz.push_back(c.cz);   // z
      anyZ = anyZ || c.cz != 0.0;
      // The plane normal (REQ-312), in an additive "circlesN" of 3 floats per circle — the same
      // shape and the same bargain as "circlesZ" above. Omitted when every circle is flat, which is
      // every drawing that predates the field, so those still save byte-identically.
      double nx = kFlatNormalX;
      double ny = kFlatNormalY;
      double nz = kFlatNormalZ;
      CircleNormalAt(st.drawing.userCircleNormals, ci, &nx, &ny, &nz);
      cn.push_back(nx);
      cn.push_back(ny);
      cn.push_back(nz);
      anyTilted = anyTilted || !IsFlatNormal(nx, ny, nz);
    }
    doc["circles"] = std::move(cxyr);
    if (anyZ)
      doc["circlesZ"] = std::move(cz);
    if (anyTilted)
      doc["circlesN"] = std::move(cn);
  }
  json circleAttrs = json::array();
  for (const auto& a : st.drawing.userCircleAttrs) {
    json o;
    EntityAttributesToJson(a, o);
    circleAttrs.push_back(std::move(o));
  }
  doc["circleAttrs"] = std::move(circleAttrs);

  json arcs = json::array();
  for (const auto& a : st.drawing.userArcs) {
    json o;
    CadArcToJson(a, o);
    arcs.push_back(std::move(o));
  }
  doc["arcs"] = std::move(arcs);
  json arcAttrs = json::array();
  for (const auto& a : st.drawing.userArcAttrs) {
    json o;
    EntityAttributesToJson(a, o);
    arcAttrs.push_back(std::move(o));
  }
  doc["arcAttrs"] = std::move(arcAttrs);

  json ells = json::array();
  for (const auto& e : st.drawing.userEllipses) {
    json o;
    CadEllipseToJson(e, o);
    ells.push_back(std::move(o));
  }
  doc["ellipses"] = std::move(ells);
  json ellAttrs = json::array();
  for (const auto& a : st.drawing.userEllAttrs) {
    json o;
    EntityAttributesToJson(a, o);
    ellAttrs.push_back(std::move(o));
  }
  doc["ellAttrs"] = std::move(ellAttrs);

  doc["polylineOffsets"] = st.drawing.userPolylineOffsets;
  doc["polylineVerts"] = st.drawing.userPolylineVerts;
  // REQ-316 / ADR-047: additive, no kGsFormatVersion bump. Written only when at least one segment
  // is actually curved, so a drawing with no arcs re-saves byte-identically to a pre-ADR-047 file.
  {
    bool anyBulge = false;
    for (double b : st.drawing.userPolylineVertsBulge)
      if (b != 0.0) { anyBulge = true; break; }
    if (anyBulge)
      doc["polylineVertsBulge"] = st.drawing.userPolylineVertsBulge;
  }
  // REQ-325 / ADR-053: the plane each curved segment turns in. Additive and guarded exactly as the
  // bulge array above is — written only when something is actually tilted, so a drawing with nothing
  // tilted re-saves byte-identically. Without it a section on a vertical or tilted plane came back
  // from its own file lying flat, and exported flat (GitHub #521): the store existed but no file
  // carried it.
  {
    bool anyTilted = false;
    for (std::size_t i = 0; i + 2 < st.drawing.userPolylineVertsNormal.size(); i += 3)
      if (!IsFlatNormal(st.drawing.userPolylineVertsNormal[i], st.drawing.userPolylineVertsNormal[i + 1],
                        st.drawing.userPolylineVertsNormal[i + 2])) { anyTilted = true; break; }
    if (anyTilted)
      doc["polylineVertsNormal"] = st.drawing.userPolylineVertsNormal;
  }
  json polyClosed = json::array();
  for (uint8_t c : st.drawing.userPolylineClosed)
    polyClosed.push_back(static_cast<int>(c));
  doc["polylineClosed"] = std::move(polyClosed);
  json polyAttrs = json::array();
  for (const auto& a : st.drawing.userPolylineAttrs) {
    json o;
    EntityAttributesToJson(a, o);
    polyAttrs.push_back(std::move(o));
  }
  doc["polylineAttrs"] = std::move(polyAttrs);

  // Feature lines (REQ-087). Same shape as polylines, plus the per-vertex elevation-point flag and
  // the per-line name. All six arrays are additive — a drawing written before REQ-087 has none of
  // them, and the reader guards on that.
  doc["featureLineOffsets"] = st.drawing.featureLineOffsets;
  doc["featureLineVerts"] = st.drawing.featureLineVerts;
  json flClosed = json::array();
  for (uint8_t c : st.drawing.featureLineClosed)
    flClosed.push_back(static_cast<int>(c));
  doc["featureLineClosed"] = std::move(flClosed);
  json flElev = json::array();
  for (uint8_t c : st.drawing.featureLineElevPt)
    flElev.push_back(static_cast<int>(c));
  doc["featureLineElevPt"] = std::move(flElev);
  json flInfo = json::array();
  for (const CadFeatureLineInfo& i : st.drawing.featureLineInfo) {
    json o;
    o["name"] = i.name;
    o["description"] = i.description;
    if (!i.segmentBulges.empty()) o["segmentBulges"] = i.segmentBulges;
    if (i.relativeSurfaceHandle != 0) {
      o["relativeSurfaceHandle"] = i.relativeSurfaceHandle;
      o["relativeSurfaceName"] = i.relativeSurfaceName;
      json elevations = json::array();
      for (const auto& value : i.relativeElevations)
        elevations.push_back(value ? json(*value) : json(nullptr));
      o["relativeElevations"] = std::move(elevations);
    }
    if (i.sourceAlignmentId != 0) {  // REQ-498.2: the link, so a refresh can rebuild the line from its alignment
      json link;
      link["alignmentId"] = i.sourceAlignmentId;
      link["interval"] = i.sampleInterval;
      link["tolerance"] = i.chordTolerance;
      link["hasSurface"] = i.hasSurface;
      link["surface"] = i.surfaceName;
      link["z"] = i.constantZ;
      o["alignmentLink"] = std::move(link);
    }
    if (i.grading) {  // REQ-398 / issue #997: written only on grading results
      json g;
      g["baselineId"] = i.grading->baselineId;
      g["surfaceId"] = i.grading->surfaceId;
      g["cutRun"] = i.grading->cutRun;
      g["fillRun"] = i.grading->fillRun;
      g["sideLeft"] = i.grading->sideLeft;
      if (i.grading->target != CadGradingDefinition::Target::Surface) {
        g["target"] = static_cast<int>(i.grading->target);
        g["targetValue"] = i.grading->targetValue;
        if (i.grading->target == CadGradingDefinition::Target::Distance)
          g["distanceGradePercent"] = i.grading->distanceGradePercent;
      }
      o["grading"] = std::move(g);
    }
    flInfo.push_back(std::move(o));
  }
  doc["featureLineInfo"] = std::move(flInfo);
  if (!st.drawing.gradingPresets.empty()) {
    json presets = json::array();
    for (const CadGradingPreset& p : st.drawing.gradingPresets) {
      json o;
      o["name"] = p.name;
      o["targetSurfaceId"] = p.targetSurfaceId;
      o["cutRun"] = p.cutRun;
      o["fillRun"] = p.fillRun;
      o["sideLeft"] = p.sideLeft;
      o["target"] = static_cast<int>(p.target);
      o["targetValue"] = p.targetValue;
      o["distanceGradePercent"] = p.distanceGradePercent;
      presets.push_back(std::move(o));
    }
    doc["gradingPresets"] = std::move(presets);
  }
  json flAttrs = json::array();
  for (const auto& a : st.drawing.featureLineAttrs) {
    json o;
    EntityAttributesToJson(a, o);
    flAttrs.push_back(std::move(o));
  }
  doc["featureLineAttrs"] = std::move(flAttrs);

  json anns = json::array();
  for (const auto& a : st.drawing.cadAnnotations) {
    json o;
    CadAnnotationToJson(a, o);
    anns.push_back(std::move(o));
  }
  doc["annotations"] = std::move(anns);
  json annAttrs = json::array();
  for (const auto& a : st.drawing.cadAnnotationAttrs) {
    json o;
    EntityAttributesToJson(a, o);
    annAttrs.push_back(std::move(o));
  }
  doc["annotationAttrs"] = std::move(annAttrs);

  json tables = json::array();
  for (const auto& t : st.drawing.cadTables) {
    json o;
    CadTableToJson(t, o);
    tables.push_back(std::move(o));
  }
  if (!tables.empty())
    doc["tables"] = std::move(tables);
  json tableAttrs = json::array();
  for (const auto& a : st.drawing.cadTableAttrs) {
    json o;
    EntityAttributesToJson(a, o);
    tableAttrs.push_back(std::move(o));
  }
  if (!tableAttrs.empty())
    doc["tableAttrs"] = std::move(tableAttrs);

  // Position Markers (REQ-359 item 3): additive arrays, absent when empty (ADR-020 (d)).
  json markers = json::array();
  for (const CadPositionMarker& m : st.drawing.cadPositionMarkers) {
    json o;
    o["x"] = m.x;
    o["y"] = m.y;
    o["z"] = m.z;
    o["lat"] = m.latitudeDeg;
    o["lon"] = m.longitudeDeg;
    json label;
    CadAnnotationToJson(m.label, label);
    o["label"] = std::move(label);
    markers.push_back(std::move(o));
  }
  if (!markers.empty())
    doc["positionMarkers"] = std::move(markers);
  json markerAttrs = json::array();
  for (const auto& a : st.drawing.cadPositionMarkerAttrs) {
    json o;
    EntityAttributesToJson(a, o);
    markerAttrs.push_back(std::move(o));
  }
  if (!markerAttrs.empty())
    doc["positionMarkerAttrs"] = std::move(markerAttrs);

  json multileaders = json::array();
  for (const CadMultileader& ml : st.drawing.cadMultileaders) {
    multileaders.push_back(CadMultileaderToJson(ml));
  }
  if (!multileaders.empty())
    doc["multileaders"] = std::move(multileaders);
  json multileaderAttrs = json::array();
  for (const auto& a : st.drawing.cadMultileaderAttrs) {
    json o;
    EntityAttributesToJson(a, o);
    multileaderAttrs.push_back(std::move(o));
  }
  if (!multileaderAttrs.empty())
    doc["multileaderAttrs"] = std::move(multileaderAttrs);

  json splines = json::array();
  for (const CadSpline& s : st.drawing.cadSplines)
    splines.push_back(CadSplineToJson(s));
  if (!splines.empty())
    doc["splines"] = std::move(splines);
  json splineAttrs = json::array();
  for (const auto& a : st.drawing.cadSplineAttrs) {
    json o;
    EntityAttributesToJson(a, o);
    splineAttrs.push_back(std::move(o));
  }
  if (!splineAttrs.empty())
    doc["splineAttrs"] = std::move(splineAttrs);

  json points = json::array();
  for (const CadPoint& p : st.drawing.cadPoints)
    points.push_back({p.x, p.y, p.z});
  if (!points.empty())
    doc["cadPoints"] = std::move(points);
  json pointAttrs = json::array();
  for (const auto& a : st.drawing.cadPointAttrs) {
    json o;
    EntityAttributesToJson(a, o);
    pointAttrs.push_back(std::move(o));
  }
  if (!pointAttrs.empty())
    doc["cadPointAttrs"] = std::move(pointAttrs);
  if (st.drawing.pdMode != 0)
    doc["pdMode"] = st.drawing.pdMode;
  if (st.drawing.pdSize != 0.0)
    doc["pdSize"] = st.drawing.pdSize;

  doc["drawingInsUnits"] = st.drawing.drawingInsUnits;
  json blockDefs = json::array();
  for (const CadBlockDefinition& d : st.drawing.blockDefs)
    blockDefs.push_back(CadBlockDefToJson(d));
  if (!blockDefs.empty())
    doc["blockDefs"] = std::move(blockDefs);
  json blockRefs = json::array();
  for (const CadBlockRef& r : st.drawing.cadBlockRefs)
    blockRefs.push_back(CadBlockRefToJson(r));
  if (!blockRefs.empty())
    doc["blockRefs"] = std::move(blockRefs);
  json blockRefAttrs = json::array();
  for (const auto& a : st.drawing.cadBlockRefAttrs) {
    json o;
    EntityAttributesToJson(a, o);
    blockRefAttrs.push_back(std::move(o));
  }
  if (!blockRefAttrs.empty())
    doc["blockRefAttrs"] = std::move(blockRefAttrs);
  if (!st.blockFavorites.empty())
    doc["blockFavorites"] = st.blockFavorites;
  if (!st.blockRecent.empty())
    doc["blockRecent"] = st.blockRecent;

  // Filled regions (ADR-011): each is {verts:[x,y,…], loops:[startPairIdx,…]} + a parallel attribute object.
  json fills = json::array();
  for (const auto& fr : st.drawing.cadFilledRegions)
    fills.push_back(FilledRegionToJson(fr));
  doc["filledRegions"] = std::move(fills);

  if (!st.drawing.linetypes.empty()) LinetypesToJson(st.drawing.linetypes, &doc["linetypes"]);
  if (!st.drawing.annotationScales.empty()) {
    json scales = json::array();
    for (const CadAnnotationScale& s : st.drawing.annotationScales) {
      json o;
      o["name"] = s.name;
      o["paperUnits"] = s.paperUnits;
      o["drawingUnits"] = s.drawingUnits;
      scales.push_back(std::move(o));
    }
    doc["annotationScales"] = std::move(scales);
    if (st.currentAnnotationScaleIndex >= 0)
      doc["currentAnnotationScaleIndex"] = st.currentAnnotationScaleIndex;
  }

  if (!st.drawing.viewportZoomScales.empty()) {
    json scales = json::array();
    for (const CadAnnotationScale& s : st.drawing.viewportZoomScales) {
      json o;
      o["name"] = s.name;
      o["paperUnits"] = s.paperUnits;
      o["drawingUnits"] = s.drawingUnits;
      scales.push_back(std::move(o));
    }
    doc["viewportZoomScales"] = std::move(scales);
    if (st.currentViewportZoomScaleIndex >= 0)
      doc["currentViewportZoomScaleIndex"] = st.currentViewportZoomScaleIndex;
  }

  if (!st.dwgImportedLights.empty() || st.dwgImportedSunPresent || st.dwgImportedLightListPresent) {
    json lights = json::array();
    for (const CadDwgImportedLight& l : st.dwgImportedLights) {
      json o;
      if (!l.name.empty())
        o["name"] = l.name;
      o["type"] = l.type;
      o["on"] = l.on;
      o["colorRgb24"] = l.colorRgb24;
      o["intensity"] = l.intensity;
      o["pos"] = json::array({l.posX, l.posY, l.posZ});
      o["target"] = json::array({l.targetX, l.targetY, l.targetZ});
      if (l.hotspotAngle != 0.0)
        o["hotspotAngle"] = l.hotspotAngle;
      if (l.falloffAngle != 0.0)
        o["falloffAngle"] = l.falloffAngle;
      lights.push_back(std::move(o));
    }
    doc["dwgImportedLights"] = std::move(lights);
    if (st.dwgImportedSunPresent) {
      json sun;
      sun["on"] = st.dwgImportedSun.on;
      sun["colorRgb24"] = st.dwgImportedSun.colorRgb24;
      sun["intensity"] = st.dwgImportedSun.intensity;
      sun["hasShadow"] = st.dwgImportedSun.hasShadow;
      sun["julianDay"] = st.dwgImportedSun.julianDay;
      sun["msecs"] = st.dwgImportedSun.msecs;
      sun["isDst"] = st.dwgImportedSun.isDst;
      doc["dwgImportedSun"] = std::move(sun);
    }
    if (st.dwgImportedLightListPresent) {
      json reg;
      reg["classVersion"] = st.dwgImportedLightList.classVersion;
      if (!st.dwgImportedLightListDictKey.empty())
        reg["dictKey"] = st.dwgImportedLightListDictKey;
      json entries = json::array();
      for (const CadDwgImportedLightListEntry& e : st.dwgImportedLightList.entries) {
        json o;
        if (!e.name.empty())
          o["name"] = e.name;
        entries.push_back(std::move(o));
      }
      reg["entries"] = std::move(entries);
      doc["dwgImportedLightList"] = std::move(reg);
    }
  }

  // Imported meshes (REQ-063). Additive section — omitted entirely when there are none, so every
  // pre-REQ-063 drawing still serializes byte-identically and no kGsFormatVersion bump is needed
  // (the ADR-020 (d) tolerant-key precedent).
  //
  // Positions and normals are written as flat float arrays and indices as flat integers: the JSON
  // is large for a big model, but it is exact. Vertex positions must reload bit-identically
  // (REQ-063 acceptance), which is why nothing here is rounded or reformatted on the way out.
  if (!st.drawing.cadMeshes.empty()) {
    json meshes = json::array();
    for (const auto& mp : st.drawing.cadMeshes) {
      if (!mp)
        continue;
      json m;
      m["verts"] = mp->vertsXyz;
      m["normals"] = mp->normalsXyz;
      m["indices"] = mp->indices;
      if (!mp->sourceName.empty())
        m["source"] = mp->sourceName;
      json parts = json::array();
      for (const CadMeshPart& p : mp->parts) {
        json jp;
        jp["name"] = p.name;
        jp["begin"] = p.indexBegin;
        jp["count"] = p.indexCount;
        jp["rgb"] = json::array({p.r, p.g, p.b});
        parts.push_back(std::move(jp));
      }
      m["parts"] = std::move(parts);
      meshes.push_back(std::move(m));
    }
    doc["meshes"] = std::move(meshes);
    json meshAttrs = json::array();
    for (const auto& a : st.drawing.cadMeshAttrs) {
      json o;
      EntityAttributesToJson(a, o);
      meshAttrs.push_back(std::move(o));
    }
    doc["meshAttrs"] = std::move(meshAttrs);
  }

  // Point clouds (REQ-171 / ADR-042/ADR-060). Additive section — omitted entirely when there are
  // none, same ADR-020 (d) tolerant-key precedent as meshes above. Only the bounded PREVIEW sample
  // (`CadPointCloud::pointsXyz`) is written, not the full cloud — `cloudCache` names the `.gscloud`
  // sidecar the LOD renderer pages full detail from, so this is not the only copy of the data. A
  // cloud with no cache (e.g. `cloudCachePath` empty) still round-trips its preview sample alone.
  if (!st.drawing.cadPointClouds.empty()) {
    json clouds = json::array();
    for (const auto& pc : st.drawing.cadPointClouds) {
      if (!pc)
        continue;
      json c;
      c["points"] = pc->pointsXyz;
      if (!pc->colorsRgb.empty())
        c["colors"] = pc->colorsRgb;
      if (!pc->intensity.empty())
        c["intensity"] = pc->intensity;
      if (!pc->sourceClasses.empty())
        c["sourceClasses"] = pc->sourceClasses;
      if (pc->classes != pc->sourceClasses)
        c["classes"] = pc->classes;
      if (pc->view)
        c["view"] = gsio::ScanViewToJson(*pc->view);
      if (pc->shownPointCount > 0)
        c["shownPointCount"] = pc->shownPointCount;
      if (pc->previewFromLeaves)
        c["previewFromLeaves"] = true;
      if (pc->prioritySample)
        c["prioritySample"] = true;
      if (pc->sampleStale)
        c["sampleStale"] = true;
      if (const pointcloud::PointSet& hidden = pc->hiddenPreview; !hidden.xyz.empty())
        c["hidden"] = {{"points", hidden.xyz},
                       {"colors", hidden.colorsRgb},
                       {"intensity", hidden.intensity},
                       {"classes", hidden.classes}};
      if (!pc->sourcePath.empty())
        c["source"] = pc->sourcePath;
      if (!pc->cloudCachePath.empty())
        c["cloudCache"] = pc->cloudCachePath;
      c["totalPointCount"] = pc->totalPointCount;
      if (pc->scanVersion != 0)
        c["scanVersion"] = pc->scanVersion;
      if (!pc->placement.isIdentity()) {  // omitted for an unplaced cloud, so its file is unchanged (issue #1700)
        const pointcloud::Placement& pl = pc->placement;
        c["placement"] = {{"origin", {pl.origin[0], pl.origin[1], pl.origin[2]}},
                          {"xAxis", {pl.xAxis[0], pl.xAxis[1], pl.xAxis[2]}},
                          {"yAxis", {pl.yAxis[0], pl.yAxis[1], pl.yAxis[2]}},
                          {"zAxis", {pl.zAxis[0], pl.zAxis[1], pl.zAxis[2]}}};
      }
      clouds.push_back(std::move(c));
    }
    doc["pointClouds"] = std::move(clouds);
    json cloudAttrs = json::array();
    for (const auto& a : st.drawing.cadPointCloudAttrs) {
      json o;
      EntityAttributesToJson(a, o);
      cloudAttrs.push_back(std::move(o));
    }
    doc["pointCloudAttrs"] = std::move(cloudAttrs);
  }

  // B-rep solids (REQ-313 / ADR-045). Additive and omitted when there are none, so every drawing
  // written before solids existed still serializes byte-identically — the same ADR-020 (d)
  // precedent the mesh section above follows. See SolidToJson for why the topology is written
  // rather than the recipe.
  if (!st.drawing.cadSolids.empty()) {
    json solids = json::array();
    for (const CadSolidPtr& sp : st.drawing.cadSolids) {
      if (!sp)
        continue;
      solids.push_back(gsio::SolidToJson(*sp));
    }
    doc["solids"] = std::move(solids);
    json solidAttrs = json::array();
    for (const auto& a : st.drawing.cadSolidAttrs) {
      json o;
      EntityAttributesToJson(a, o);
      solidAttrs.push_back(std::move(o));
    }
    doc["solidAttrs"] = std::move(solidAttrs);
  }

  // Pipe runs (issue #486 increment B1 / REQ-345). Additive and omitted when there are none. Only
  // the PATH and its size/class labels are written — never the swept solid, which
  // `RebuildPipeRunWorldSolids` derives from this on load, the same "topology, not geometry" split
  // CadPipeRun's own doc comment explains.
  if (!st.drawing.cadPipeRuns.empty()) {
    json pipeRuns = json::array();
    for (const CadPipeRun& r : st.drawing.cadPipeRuns) {
      json o;
      o["vertsXyz"] = r.vertsXyz;
      if (!r.name.empty())  // issue #486, "pipe runs need to be namable"
        o["name"] = r.name;
      if (!r.nominalSize.empty())
        o["nominalSize"] = r.nominalSize;
      // Wall thickness (D-2026-09-23-a). Omitted when unstated, so a run left at the schedule-40
      // default re-saves byte-identically to how it loaded and a reader without this key is
      // unaffected (ADR-020 (d), additive).
      if (r.wallThicknessIn > 0.0)
        o["wallThicknessIn"] = r.wallThicknessIn;
      if (r.exactBends)  // issue #1953, likewise only when they say something
        o["exactBends"] = true;
      if (r.measuredOdIn > 0.0)
        o["measuredOdIn"] = r.measuredOdIn;
      if (r.bendRadiusFt > 0.0)
        o["bendRadiusFt"] = r.bendRadiusFt;
      if (!r.pressureClassTag.empty())
        o["pressureClassTag"] = r.pressureClassTag;
      pipeRuns.push_back(std::move(o));
    }
    doc["pipeRuns"] = std::move(pipeRuns);
    json pipeRunAttrs = json::array();
    for (const auto& a : st.drawing.cadPipeRunAttrs) {
      json o;
      EntityAttributesToJson(a, o);
      pipeRunAttrs.push_back(std::move(o));
    }
    doc["pipeRunAttrs"] = std::move(pipeRunAttrs);
  }

  // Alignments (REQ-480 / REQ-496, ADR-075). Additive and omitted when there are none. Exact parameters
  // only - never a sampled polyline (REQ-480.2) - in drawing-local doubles.
  if (!st.drawing.alignments.empty()) {
    json arr = json::array();
    for (const alignment::Alignment& a : st.drawing.alignments) {
      json o;
      o["id"] = a.id;
      o["name"] = a.name;
      if (!a.description.empty()) o["description"] = a.description;
      o["layer"] = a.layer;
      o["style"] = a.style;
      if (a.labelSet != AlignmentLabelSets::kStandardName) o["labelSet"] = a.labelSet;
      o["type"] = static_cast<int>(a.type);
      o["startingStation"] = a.startingStation;
      if (a.hasReference) o["referenceDistance"] = a.referenceDistance;  // REQ-483.1
      if (!a.metadata.empty()) {  // REQ-480.1
        json meta = json::array();
        for (const auto& [key, value] : a.metadata) meta.push_back(json::array({key, value}));
        o["metadata"] = std::move(meta);
      }
      if (a.continuityRequirement != alignment::ContinuityRequirement::C1)
        o["continuityRequirement"] = static_cast<int>(a.continuityRequirement);
      if (a.parentId != 0) {  // REQ-488: a linked offset alignment
        o["parentId"] = a.parentId;
        o["offsetDistance"] = a.offsetDistance;
        if (a.HasOffsetRange()) {  // REQ-488.1: an offset of part of the parent
          o["offsetFrom"] = a.offsetFromStation;
          o["offsetTo"] = a.offsetToStation;
        }
      }
      if (a.segmentLabels) o["segmentLabels"] = true;  // REQ-492.3 / REQ-493.3
      if (!a.segmentLabelStations.empty()) o["segmentLabelStations"] = a.segmentLabelStations;  // single segment labels
      if (!a.checkSetName.empty()) o["checkSet"] = a.checkSetName;  // REQ-502: criteria applied to this alignment
      if (!a.designSpeeds.empty()) {  // REQ-502: design speed by internal station
        json speeds = json::array();
        for (const alignment::DesignSpeed& d : a.designSpeeds)
          speeds.push_back({{"station", d.internalStation}, {"speed", d.speed}});
        o["designSpeeds"] = std::move(speeds);
      }
      if (!a.profileIds.empty()) o["profiles"] = a.profileIds;  // REQ-500: profile references, ids only
      if (!a.stationLabels.empty()) {  // REQ-492.4: station/offset labels, owned by the alignment
        json labels = json::array();
        for (const alignment::StationOffsetLabel& l : a.stationLabels) {
          json lo = {{"fixed", l.fixed}, {"station", l.internalStation}, {"offset", l.offset},
                     {"x", l.fixedPoint.x}, {"y", l.fixedPoint.y}};
          if (l.dragged) {
            lo["dragged"] = true;
            lo["draggedX"] = l.draggedPoint.x;
            lo["draggedY"] = l.draggedPoint.y;
          }
          if (l.showCoordinates) lo["showCoordinates"] = true;
          labels.push_back(std::move(lo));
        }
        o["stationLabels"] = std::move(labels);
      }
      if (!a.tables.empty()) {  // REQ-493: the table links, so dynamic tables keep following their alignment
        json links = json::array();
        for (const alignment::AlignmentTableLink& t : a.tables) {
          json link = {{"id", t.tableId}, {"kind", static_cast<int>(t.kind)}, {"dynamic", t.dynamic}};
          if (t.firstRow != 0 || t.rowCount != 0) {
            link["firstRow"] = t.firstRow;
            link["rowCount"] = t.rowCount;
          }
          links.push_back(std::move(link));
        }
        o["tables"] = std::move(links);
      }
      json ents = json::array();
      for (const alignment::Entity& e : a.Entities()) {
        json q;
        q["k"] = e.kind == alignment::EntityKind::Line ? "L" : e.kind == alignment::EntityKind::Arc ? "A" : "S";
        q["x"] = e.start.x;
        q["y"] = e.start.y;
        q["az"] = e.startAzimuth;
        q["len"] = e.length;
        if (e.kind == alignment::EntityKind::Arc) {
          q["r"] = e.radius;
          q["right"] = e.right;
        }
        if (e.kind == alignment::EntityKind::Spiral) {
          q["r"] = e.radius;
          q["rs"] = e.startRadius;
          q["right"] = e.right;
        }
        q["c"] = static_cast<int>(e.constraint);
        if (e.locks != 0) q["lk"] = static_cast<int>(e.locks);
        if (e.kind == alignment::EntityKind::Arc && e.definedByLength) q["dl"] = true;  // D-2026-11-04-f
        if (e.sizeBy != alignment::Entity::SizeBy::Radius) q["sz"] = static_cast<int>(e.sizeBy);  // REQ-481.5a
        ents.push_back(std::move(q));
      }
      o["entities"] = std::move(ents);
      if (!a.equations.empty()) {
        json eqs = json::array();
        for (const alignment::StationEquation& q : a.equations)
          eqs.push_back({{"rawBack", q.rawBack}, {"ahead", q.ahead}, {"increasing", q.increasing}});
        o["equations"] = std::move(eqs);
      }
      arr.push_back(std::move(o));
    }
    doc["alignments"] = std::move(arr);
  }

  // View frame groups (REQ-517). Only the settings are stored; the frames are rebuilt from them on load, so the file
  // holds no derived geometry and cannot disagree with the alignment it follows.
  if (!st.drawing.viewFrameGroups.empty()) {
    json arr = json::array();
    for (const alignment::ViewFrameGroup& g : st.drawing.viewFrameGroups) {
      json o;
      o["id"] = g.id;
      o["alignmentId"] = g.alignmentId;
      o["name"] = g.name;
      o["startStation"] = g.settings.startStation;
      o["endStation"] = g.settings.endStation;
      o["sheetWidthIn"] = g.settings.sheetWidthIn;
      o["sheetHeightIn"] = g.settings.sheetHeightIn;
      o["groundPerInch"] = g.settings.groundPerInch;
      o["overlap"] = g.settings.overlap;
      o["placement"] = static_cast<int>(g.settings.placement);
      o["sheetName"] = g.settings.sheetName;
      o["scaleName"] = g.settings.scaleName;
      arr.push_back(std::move(o));
    }
    doc["viewFrameGroups"] = std::move(arr);
  }

  // Sample lines (REQ-519). Their geometry is stored in plan coordinates and their sections as sampled, so a line and its
  // section persist with the drawing and stay put when the alignment is edited (REQ-519.13).
  if (!st.drawing.sampleLines.empty()) {
    json arr = json::array();
    for (const alignment::SampleLine& l : st.drawing.sampleLines) {
      json o;
      o["id"] = l.id;
      o["alignmentId"] = l.alignmentId;
      o["name"] = l.name;
      o["internalStation"] = l.internalStation;
      o["originX"] = l.origin.x;
      o["originY"] = l.origin.y;
      o["directionX"] = l.direction.x;
      o["directionY"] = l.direction.y;
      o["leftWidth"] = l.leftWidth;
      o["rightWidth"] = l.rightWidth;
      o["hasSection"] = l.hasSection;
      o["surfaceName"] = l.surfaceName;
      json points = json::array();
      for (const alignment::SectionPoint& p : l.section) points.push_back(json::array({p.offset, p.ground, p.gapAfter}));
      o["section"] = std::move(points);
      arr.push_back(std::move(o));
    }
    doc["sampleLines"] = std::move(arr);
  }

  // Design vertical profiles (REQ-521): the PVIs and the alignment id each belongs to. A deleted alignment's id is kept,
  // so the profile reports "alignment missing" rather than vanishing (REQ-521.7). Omitted when there are none.
  if (!st.drawing.profiles.empty()) {
    json arr = json::array();
    for (const alignment::VerticalProfile& p : st.drawing.profiles) {
      json o;
      o["id"] = p.id;
      o["name"] = p.name;
      o["alignmentId"] = p.alignmentId;
      json pvis = json::array();
      for (const alignment::VerticalPoint& q : p.points)
        pvis.push_back(json::array({q.station, q.elevation, q.curveLength}));
      o["points"] = std::move(pvis);
      arr.push_back(std::move(o));
    }
    doc["designProfiles"] = std::move(arr);
  }

  if (!st.drawing.surfaceProfiles.empty()) {
    json profiles = json::array();
    for (const CadSurfaceProfile& profile : st.drawing.surfaceProfiles) {
      json p;
      p["id"] = profile.id; p["name"] = profile.name; p["surfaceId"] = profile.surfaceId;
      p["alignmentId"] = profile.alignmentId; p["sampleInterval"] = profile.sampleInterval;
      p["viewX"] = profile.viewX; p["viewY"] = profile.viewY;
      p["horizontalScale"] = profile.horizontalScale; p["verticalScale"] = profile.verticalScale;
      p["stations"] = profile.stations; p["elevations"] = profile.elevations;
      p["viewEntityIds"] = profile.viewEntityIds;
      profiles.push_back(std::move(p));
    }
    doc["surfaceProfiles"] = std::move(profiles);
  }

  // Issue #1783: drains, drawing-local. Omitted when there are none, so older readers see nothing new.
  if (!st.drawing.drains.empty()) {
    json drains = json::array();
    for (const CadDrain& d : st.drawing.drains) {
      json o = {{"name", d.name}, {"x", d.x}, {"y", d.y}};
      if (d.rim == CadDrain::Rim::Fixed) o["rimFt"] = d.rimFt;
      if (d.rim == CadDrain::Rim::Free && d.hasRange) o["rimRangeFt"] = {d.rimMinFt, d.rimMaxFt};
      if (d.sumpDepthFt > 0.0) o["sumpFt"] = {d.sumpDepthFt, d.sumpRadiusFt};
      drains.push_back(std::move(o));
    }
    doc["drains"] = std::move(drains);
  }

  // Piping networks (issue #486 increment B3 / REQ-345). Additive and omitted when there are none,
  // same ADR-020 (d) shape as pipeRuns just above — a network is metadata only (a name plus indices
  // into pipeRuns), never geometry.
  if (!st.drawing.cadPipingSystems.empty()) {
    json pipingSystems = json::array();
    for (const CadPipingSystem& sys : st.drawing.cadPipingSystems) {
      json o;
      o["name"] = sys.name;
      o["pipeRunIndices"] = sys.pipeRunIndices;
      pipingSystems.push_back(std::move(o));
    }
    doc["pipingSystems"] = std::move(pipingSystems);
  }

  // TIN surfaces (REQ-068). Additive and omitted when there are none, so a pre-REQ-068 drawing still
  // serializes byte-identically — the same ADR-020 (d) precedent the mesh section above follows.
  //
  // The triangulation is written out rather than rebuilt on load, for two reasons: rebuilding would
  // make opening a drawing depend on its point groups still resolving the same way, and REQ-068's
  // acceptance requires vertex positions to reload **bit-identically**, which only storing them can
  // guarantee. Nothing here is rounded or reformatted on the way out.
  if (!st.drawing.cadSurfaces.empty()) {
    json surfaces = json::array();
    for (const CadSurface& s : st.drawing.cadSurfaces) {
      json o;
      o["name"] = s.name;
      if (s.reducedDisplayLod)
        o["reducedDisplayLod"] = true;
      if (s.dataShortcutReadOnly) {
        o["dataShortcut"] = {{"drawing", s.dataShortcutDrawing},
                             {"surfaceId", s.dataShortcutSurfaceId}};
      }
      if (s.gradingGroup) {
        o["gradingMembers"] = json::array();
        for (const auto &member : s.gradingMembers) {
          json row = {{"gradingId", member.gradingId},
                      {"strips", member.strips ? json(*member.strips) : json::array()}};
          if (member.infill) row["infill"] = true;
          if (member.spots && !member.spots->empty()) row["spots"] = *member.spots;
          if (!member.outlets.empty()) row["outlets"] = member.outlets;
          if (member.breaklines && !member.breaklines->empty()) {
            row["breaklines"] = *member.breaklines;
            row["breaklineIds"] = member.breaklineIds;
            if (member.valleyLines > 0) row["valleyLines"] = member.valleyLines;
          }
          // ADR-0019: written only when not the default, so older groups keep their exact bytes.
          if (member.mode != CadGradingGroupMember::Mode::Auto) row["mode"] = GradingModeName(member.mode).word;
          if (member.edge != CadGradingGroupMember::Edge::Slope) row["edge"] = GradingEdgeName(member.edge).word;
          o["gradingMembers"].push_back(std::move(row));
        }
        const CadGradingOptimizeSettings defaults;
        const CadGradingOptimizeSettings& g = s.gradingOptimize;
        if (g.toleranceFt3 != defaults.toleranceFt3 || g.pondingMinDepthFt != defaults.pondingMinDepthFt ||
            g.rigid != defaults.rigid || g.searchSeconds != defaults.searchSeconds ||
            g.drainage != defaults.drainage || g.drainageSpacingFt != defaults.drainageSpacingFt ||
            g.drainageSmoothness != defaults.drainageSmoothness) {
          o["gradingOptimize"] = {{"toleranceFt3", g.toleranceFt3},
                                  {"pondingMinDepthFt", g.pondingMinDepthFt},
                                  {"rigid", g.rigid},
                                  {"searchSeconds", g.searchSeconds}};
          // Issue #1784: written only when not the default, so level B groups keep their exact bytes.
          if (g.drainage != defaults.drainage || g.drainageSpacingFt != defaults.drainageSpacingFt ||
              g.drainageSmoothness != defaults.drainageSmoothness) {
            o["gradingOptimize"]["drainage"] = g.drainage;
            o["gradingOptimize"]["drainageSpacingFt"] = g.drainageSpacingFt;
            o["gradingOptimize"]["drainageSmoothness"] = g.drainageSmoothness;
          }
        }
        if (!s.gradingLocks.empty()) {
          json locks = json::array();
          for (const CadGradingVertexLock& lock : s.gradingLocks)
            locks.push_back({{"lineId", lock.lineId}, {"x", lock.x}, {"y", lock.y}});
          o["gradingLocks"] = std::move(locks);
        }
        if (!s.gradingAreas.empty()) {
          json areas = json::array();
          for (const CadGradingDrainageArea& a : s.gradingAreas) areas.push_back({{"lineId", a.lineId}, {"drain", a.drain}});
          o["gradingAreas"] = std::move(areas);
        }
        // Issue #1783: written only once GRADINGRULE has edited them; until then a group has Must drain alone.
        if (s.gradingRulesSet) {
          json rules = json::array();
          for (const CadGradingRule& r : s.gradingRules) {
            json row = {{"kind", GradingRuleKindWord(r.kind)}, {"must", r.must}};
            if (r.a != 0) row["a"] = r.a;
            if (r.b != 0) row["b"] = r.b;
            if (r.x1 != 0.0 || r.y1 != 0.0) row["p1"] = {r.x1, r.y1};
            if (r.x2 != 0.0 || r.y2 != 0.0) row["p2"] = {r.x2, r.y2};
            if (r.v1 != 0.0 || r.v2 != 0.0) row["v"] = {r.v1, r.v2};
            if (r.points) row["points"] = true;
            if (!r.drain.empty()) row["drain"] = r.drain;
            rules.push_back(std::move(row));
          }
          o["gradingRules"] = std::move(rules);
        }
      }
      // REQ-070: the style is a reference by name, and it is omitted when empty so a surface that
      // has never been given one writes exactly the bytes it wrote before styles existed.
      if (!s.styleName.empty())
        o["styleName"] = s.styleName;
      o["sourcePointGroups"] = s.sourcePointGroups;
      WriteSurfaceAutoSpotSettings(o, s.autoSpots);
      if (s.fieldToFinishBreaklines) o["fieldToFinishBreaklines"] = true;
      if (s.fieldToFinishPoints) o["fieldToFinishPoints"] = true;
      // REQ-086: linked point files travel with their layout, because a point file does not describe
      // its own column order and a link that re-guessed would swap northing for easting on reload.
      json pointFiles = json::array();
      for (const CadSurfacePointFile& pf : s.sourcePointFiles) {
        json pfo;
        pfo["path"] = pf.path;
        pfo["layoutIndex"] = pf.layoutIndex;
        pfo["skipFirstRow"] = pf.skipFirstRow;
        pointFiles.push_back(std::move(pfo));
      }
      o["sourcePointFiles"] = std::move(pointFiles);
      if (s.scan.linked())
        o["scan"] = gsio::SurfaceScanToJson(s.scan);
      // REQ-069: breaklines/boundaries are stored by stable entity id (REQ-076), never index —
      // the same rule every other cross-object reference in this file follows.
      //
      // REQ-075 gave both a descriptive string, so breaklines became objects like boundaries already
      // were. The old `breaklineIds` array of bare numbers is still READ below; it is no longer
      // written, so a file makes exactly one trip through the change.
      json breaklines = json::array();
      for (const CadSurfaceBreakline& bl : s.breaklines) {
        json blo;
        blo["entityId"] = bl.entityId;
        blo["description"] = bl.description;
        breaklines.push_back(std::move(blo));
      }
      o["breaklines"] = std::move(breaklines);
      json corrections = json::array();
      for (const CadSurfaceCrossingCorrection& correction : s.crossingCorrections) {
        json co;
        co["entityA"] = correction.entityA;
        co["entityB"] = correction.entityB;
        co["x"] = correction.x;
        co["y"] = correction.y;
        co["customElevation"] = correction.customElevation;
        switch (correction.kind) {
        case CadSurfaceCrossingCorrection::Kind::Higher: co["kind"] = "higher"; break;
        case CadSurfaceCrossingCorrection::Kind::Lower: co["kind"] = "lower"; break;
        case CadSurfaceCrossingCorrection::Kind::Average: co["kind"] = "average"; break;
        case CadSurfaceCrossingCorrection::Kind::Custom: co["kind"] = "custom"; break;
        case CadSurfaceCrossingCorrection::Kind::TrimA: co["kind"] = "trimA"; break;
        case CadSurfaceCrossingCorrection::Kind::TrimB: co["kind"] = "trimB"; break;
        }
        corrections.push_back(std::move(co));
      }
      if (!corrections.empty()) o["crossingCorrections"] = std::move(corrections);
      json contours = json::array();
      for (const CadSurfaceBreakline& c : s.contourSources) {
        json co;
        co["entityId"] = c.entityId;
        co["description"] = c.description;
        contours.push_back(std::move(co));
      }
      o["contourSources"] = std::move(contours);
      json boundaries = json::array();
      for (const CadSurfaceBoundary& b : s.boundaries) {
        json bo;
        bo["entityId"] = b.entityId;
        bo["kind"] = b.kind == CadBoundaryKind::Outer ? "outer"
                    : b.kind == CadBoundaryKind::Hide  ? "hide"
                    : b.kind == CadBoundaryKind::Show  ? "show"
                    : b.kind == CadBoundaryKind::Mask  ? "mask"
                                                       : "clip";
        bo["name"] = b.name;
        boundaries.push_back(std::move(bo));
      }
      o["boundaries"] = std::move(boundaries);
      if (s.kind != SurfaceKind::Tin)
        o["kind"] = s.kind == SurfaceKind::Grid         ? "grid"
                    : s.kind == SurfaceKind::TinVolume  ? "tinVolume"
                    : s.kind == SurfaceKind::GridVolume ? "gridVolume"
                                                        : "corridor";
      if (!s.description.empty())
        o["description"] = s.description;
      if (s.kind == SurfaceKind::Grid || s.kind == SurfaceKind::GridVolume) {
        o["gridOriginX"] = s.gridOriginX;
        o["gridOriginY"] = s.gridOriginY;
        o["gridSpacingX"] = s.gridSpacingX;
        o["gridSpacingY"] = s.gridSpacingY;
        o["gridCols"] = s.gridCols;
        o["gridRows"] = s.gridRows;
        o["gridZ"] = s.gridZ;
      }
      if (!s.swappedEdgePicks.empty()) {
        json swaps = json::array();
        for (const auto& p : s.swappedEdgePicks) {
          json sp;
          sp["x"] = p.first;
          sp["y"] = p.second;
          swaps.push_back(std::move(sp));
        }
        o["swappedEdgePicks"] = std::move(swaps);
      }
      if (!s.deletedEdgePicks.empty()) {
        json delsE = json::array();
        for (const auto& p : s.deletedEdgePicks) {
          json sp;
          sp["x"] = p.first;
          sp["y"] = p.second;
          delsE.push_back(std::move(sp));
        }
        o["deletedEdgePicks"] = std::move(delsE);
      }
      if (!s.addedPointXyz.empty())
        o["addedPointXyz"] = s.addedPointXyz;
      if (!s.deletedPointPicks.empty()) {
        json dels = json::array();
        for (const auto& p : s.deletedPointPicks) {
          json dp;
          dp["x"] = p.first;
          dp["y"] = p.second;
          dels.push_back(std::move(dp));
        }
        o["deletedPointPicks"] = std::move(dels);
      }
      if (!s.movedPoints.empty()) {
        json moves = json::array();
        for (const auto& m : s.movedPoints) {
          json mo;
          mo["fromX"] = m.fromX;
          mo["fromY"] = m.fromY;
          mo["toX"] = m.toX;
          mo["toY"] = m.toY;
          mo["toZ"] = m.toZ;
          moves.push_back(std::move(mo));
        }
        o["movedPoints"] = std::move(moves);
      }
      json corr = json::array();
      for (const CadSurfaceBreakline& fl : s.corridorFeatureLines) {
        json flo;
        flo["entityId"] = fl.entityId;
        flo["description"] = fl.description;
        corr.push_back(std::move(flo));
      }
      if (!corr.empty())
        o["corridorFeatureLines"] = std::move(corr);
      if (!s.volumeBaseName.empty())
        o["volumeBaseName"] = s.volumeBaseName;
      if (!s.volumeComparisonName.empty())
        o["volumeComparisonName"] = s.volumeComparisonName;
      if (s.importedFixedTin) o["importedFixedTin"] = true;
      if (s.tin) {
        o["verts"] = s.tin->vertsXyz;
        o["indices"] = s.tin->indices;
      }
      surfaces.push_back(std::move(o));
    }
    doc["surfaces"] = std::move(surfaces);
    json surfAttrs = json::array();
    for (const auto& a : st.drawing.cadSurfaceAttrs) {
      json o;
      EntityAttributesToJson(a, o);
      surfAttrs.push_back(std::move(o));
    }
    doc["surfaceAttrs"] = std::move(surfAttrs);
  }
  if (!st.drawing.cadRasterImages.empty()) {
    json images = json::array();
    for (const CadRasterImage& image : st.drawing.cadRasterImages) {
      images.push_back({{"id", image.id}, {"surfaceId", image.surfaceId}, {"path", image.path},
                        {"layer", image.layer}, {"insX", image.insX}, {"insY", image.insY},
                        {"width", image.width}, {"height", image.height},
                        {"rotationRad", image.rotationRad}, {"pixelW", image.pixelW},
                        {"pixelH", image.pixelH}});
    }
    doc["modelImages"] = std::move(images);
  }
  doc["pdfAttachments"] = PdfAttachmentsToJson(st.drawing.pdfAttachments);
  json fillAttrs = json::array();
  for (const auto& a : st.drawing.cadFilledRegionAttrs) {
    json o;
    EntityAttributesToJson(a, o);
    fillAttrs.push_back(std::move(o));
  }
  doc["filledRegionAttrs"] = std::move(fillAttrs);

  json layers = json::array();
  for (const auto& r : st.drawing.drawingLayerTable) {
    json o;
    CadLayerRowToJson(r, o);
    layers.push_back(std::move(o));
  }
  doc["layers"] = std::move(layers);

  json survey = json::array();
  // REQ-376 / ADR-065 (c): a project drawing's trailer carries no points, only its rules and overrides.
  const std::vector<SurveyPoint> noPoints;
  for (const auto& p : ProjectOwnsActiveTabPoints(st) ? noPoints : st.drawing.surveyPoints) {
    json o;
    o["id"] = p.id;
    o["easting"] = p.easting;
    o["northing"] = p.northing;
    o["elevation"] = p.elevation;
    o["description"] = p.description;
    o["rawDescription"] = p.rawDescription;  // REQ-066; additive, no format-version bump
    o["layer"] = p.layer;
    o["color"] = p.color;
    o["labelStyle"] = static_cast<int>(p.labelStyle);
    o["styleName"] = p.styleName;
    o["labelStyleName"] = p.labelStyleName;
    o["labelSuppressed"] = p.labelSuppressed;
    o["labelMtextAnnId"] = p.labelMtextAnnId;  // annotation entity id since REQ-076, not an index
    if (!p.capturedAtIso.empty()) o["capturedAtIso"] = p.capturedAtIso;
    if (p.shotOrder > 0) o["shotOrder"] = p.shotOrder;
    if (p.setupNumber > 0) o["setupNumber"] = p.setupNumber;
    survey.push_back(std::move(o));
  }
  doc["surveyPoints"] = std::move(survey);
  {
    json styles = json::array();
    for (const SurveyPointStyleDefinition& style : st.drawing.surveyPointStyles) {
      json item;
      item["name"] = style.name;
      if (!style.description.empty()) item["description"] = style.description;
      if (!style.createdBy.empty()) item["createdBy"] = style.createdBy;
      if (!style.lastModifiedBy.empty()) item["lastModifiedBy"] = style.lastModifiedBy;
      item["crossSpanPlottedInches"] = style.crossSpanPlottedInches;
      item["color"] = style.color;
      item["labelStyleName"] = style.labelStyleName;
      item["markerVisible"] = style.markerVisible;
      item["labelVisible"] = style.labelVisible;
      item["annotative"] = style.annotative;
      item["hasExplicitMarkerGeometry"] = style.hasExplicitMarkerGeometry;
      item["markerType"] = style.markerType;
      item["customMarker"] = style.customMarker;
      item["markerOverlay"] = style.markerOverlay;
      item["markerSizeType"] = style.markerSizeType;
      item["markerOrientation"] = style.markerOrientation;
      item["markerDisplay3dType"] = style.markerDisplay3dType;
      item["markerSize"] = style.markerSize;
      item["markerRotationRad"] = style.markerRotationRad;
      item["markerFixedScale"] = style.markerFixedScale;
      item["markerElevation"] = style.markerElevation;
      item["markerScaleFactor"] = style.markerScaleFactor;
      item["markerBlockName"] = style.markerBlockName;
      item["displayComponents"] = json::array();
      for (const auto& component : style.displayComponents)
        item["displayComponents"].push_back({{"visible", component.visible}, {"color", component.color},
            {"layer", component.layer}, {"linetype", component.linetype},
            {"lineweight", component.lineweight}, {"linetypeScale", component.linetypeScale}});
      styles.push_back(std::move(item));
    }
    doc["surveyPointStyles"] = std::move(styles);
  }
  {
    json styles = json::array();
    for (const SurveyPointLabelStyleDefinition& style : st.drawing.surveyPointLabelStyles) {
      json item;
      item["name"] = style.name;
      json templates;
      SurveyLabelTemplatesToJson(style.templates, templates);
      item["templates"] = std::move(templates);
      item["fontFamily"] = style.fontFamily;
      item["textHeightPlottedInches"] = style.textHeightPlottedInches;
      item["color"] = style.color;
      item["visible"] = style.visible;
      item["civilTextContents"] = style.civilTextContents;
      if (!style.description.empty()) item["description"] = style.description;
      if (!style.layer.empty()) item["layer"] = style.layer;
      if (!style.createdBy.empty()) item["createdBy"] = style.createdBy;
      if (!style.lastModifiedBy.empty()) item["lastModifiedBy"] = style.lastModifiedBy;
      if (!style.orientationReference.empty() && style.orientationReference != "Object")
        item["orientationReference"] = style.orientationReference;
      if (!style.planReadable) item["planReadable"] = false;
      if (!style.leaderVisible) item["leaderVisible"] = false;
      if (std::fabs(style.leaderArrowSizeInches - 0.10) > 1e-6) item["leaderArrowSizeInches"] = style.leaderArrowSizeInches;
      if (!style.leaderColor.empty() && style.leaderColor != "ByBlock") item["leaderColor"] = style.leaderColor;
      if (std::fabs(style.draggedTextHeightInches - 0.10) > 1e-6) item["draggedTextHeightInches"] = style.draggedTextHeightInches;
      if (style.draggedBorderVisible) item["draggedBorderVisible"] = true;
      if (!style.components.empty()) {
        json comps = json::array();
        for (const auto& c : style.components) {
          comps.push_back({{"name", c.name}, {"visible", c.visible}, {"anchorComponent", c.anchorComponent},
                           {"anchorPoint", c.anchorPoint}, {"contents", c.contents},
                           {"textHeightPlottedInches", c.textHeightPlottedInches}, {"rotationDeg", c.rotationDeg},
                           {"attachment", c.attachment}, {"xOffsetInches", c.xOffsetInches},
                           {"yOffsetInches", c.yOffsetInches}, {"color", c.color},
                           {"borderVisible", c.borderVisible}, {"backgroundMask", c.backgroundMask},
                           {"borderGapInches", c.borderGapInches}});
        }
        item["components"] = std::move(comps);
      }
      styles.push_back(std::move(item));
    }
    doc["surveyPointLabelStyles"] = std::move(styles);
  }
  doc["createPointsNextId"] = st.drawing.createPointsNextId;
  if (!st.drawing.pointVisibility.IsDefault()) {  // REQ-377: a project drawing's point visibility rules; additive
    const projpts::Rules& r = st.drawing.pointVisibility;
    json v;
    v["idRanges"] = r.idRanges;
    v["description"] = r.description;
    v["useElevation"] = r.useElevation;
    v["elevMin"] = r.elevMin;
    v["elevMax"] = r.elevMax;
    v["group"] = r.group;
    v["sourceDrawing"] = r.sourceDrawing;
    v["shown"] = projpts::IdsToText(r.shown);
    v["hidden"] = projpts::IdsToText(r.hidden);
    doc["pointVisibility"] = std::move(v);
  }
  if (json looks = PointLooksToJson(st.drawing.pointLooks, ProjectOwnsActiveTabPoints(st) ? st.drawing.surveyPoints : noPoints);
      !looks.empty())
    doc["pointLooks"] = std::move(looks);
  json cpo;
  CreatePointsOptionsToJson(st.drawing.createPointsOpts, cpo);
  doc["createPointsOptions"] = std::move(cpo);

  // Saved view (REQ-055): reopen the drawing looking at what the user left on screen.
  // The pan is the view CENTRE in local storage space, but it is written in WORLD coordinates —
  // loading may rebase the document origin (MaybeRebaseLargeCoordinates), which would silently move a
  // local pan somewhere else in the drawing. World coordinates are invariant under that rebase.
  json view;
  view["panWorldX"] = st.viewportPanX + st.drawing.worldDocumentOriginX;
  view["panWorldY"] = st.viewportPanY + st.drawing.worldDocumentOriginY;
  view["zoom"] = st.viewportZoom;
  // Camera orientation and work plane (REQ-058), additive and omitted at their defaults so a
  // drawing that was never orbited still serializes exactly as before.
  if (st.viewportPanZ != 0.0)
    view["panZ"] = st.viewportPanZ;
  if (st.viewportAzimuthDeg != 0.f)
    view["azimuthDeg"] = st.viewportAzimuthDeg;
  if (st.viewportElevationDeg != 90.f)
    view["elevationDeg"] = st.viewportElevationDeg;
  if (st.viewportRollDeg != 0.f)  // #153: screen roll under a tilted-UCS PLAN
    view["rollDeg"] = st.viewportRollDeg;
  // Projection (REQ-309), additive and omitted at its default for the same reason as the camera
  // keys above: a drawing that was never switched to perspective still serializes exactly as
  // before, and a build that predates this key reads such a file unchanged.
  if (st.viewportProjection != Camera::Projection::Orthographic)
    view["projection"] = "perspective";
  if (st.viewportFovDeg != kDefaultFovDeg)
    view["fovDeg"] = st.viewportFovDeg;
  // The UCS (REQ-154), additive and omitted at its default for the same reason as the camera keys
  // above: a drawing that never used UCS still serializes byte-for-byte as before.
  //
  // `ucsElevation` is still written whenever the frame is a plain elevation change, so a drawing
  // saved by this build still opens correctly in one that predates the full UCS. Newer builds
  // prefer the `ucs` object and only fall back to `ucsElevation` when it is absent.
  auto writeUcs = [](const ucs::Ucs& u) { return UcsFrameToJson(u); };
  // REQ-155: while floating model space is entered, st.activeUcs is a VIEWPORT's frame — the
  // drawing's own UCS is parked in the stash. Persist the drawing-scoped one.
  const ucs::Ucs& drawUcs = CadUcsToSave(st);
  if (!ucs::IsWorld(drawUcs)) {
    view["ucs"] = writeUcs(drawUcs);
    // A pure elevation change — world axes, origin only in Z — is exactly what the old key meant,
    // so that (and only that) case stays readable by an older build.
    const bool elevationOnly = ucs::IsWorld(ucs::WithOrigin(drawUcs, {0.0, 0.0, 0.0})) &&
                               drawUcs.origin.x == 0.0 && drawUcs.origin.y == 0.0;
    if (elevationOnly)
      view["ucsElevation"] = drawUcs.origin.z;
  }
  if (st.ucsFollow)
    view["ucsFollow"] = true;
  if (!st.drawing.ucsNamed.empty()) {
    json named = json::array();
    for (const NamedUcs& n : st.drawing.ucsNamed) {
      json entry = writeUcs(n.frame);
      entry["name"] = n.name;
      named.push_back(std::move(entry));
    }
    view["namedUcs"] = std::move(named);
  }
  // Named views (REQ-106), additive and omitted when empty for the same reason as the keys above: a
  // drawing that never saved a view serializes byte-for-byte as it did before this existed, so no
  // format-version bump is needed (the ADR-020 (d) / ADR-025 (g) precedent).
  if (!st.drawing.namedViews.empty()) {
    json views = json::array();
    for (const NamedView& v : st.drawing.namedViews) {
      json e;
      e["name"] = v.name;
      e["panX"] = v.panX;
      e["panY"] = v.panY;
      if (v.panZ != 0.0)
        e["panZ"] = v.panZ;
      e["zoom"] = v.zoom;
      e["azimuthDeg"] = v.azimuthDeg;
      e["elevationDeg"] = v.elevationDeg;
      if (v.rollDeg != 0.f)  // #153
        e["rollDeg"] = v.rollDeg;
      // Projection rides with the view too (REQ-309) — without it a view saved in perspective
      // would silently restore as orthographic. Omitted at the default, like the keys above.
      if (v.projection != Camera::Projection::Orthographic)
        e["projection"] = "perspective";
      if (v.fovDeg != kDefaultFovDeg)
        e["fovDeg"] = v.fovDeg;
      // The frame rides with the view (REQ-106). Omitted at World so the common case stays compact.
      if (!ucs::IsWorld(v.ucs))
        e["ucs"] = writeUcs(v.ucs);
      views.push_back(std::move(e));
    }
    view["namedViews"] = std::move(views);
  }
  if (!st.activeViewName.empty())
    view["activeViewName"] = st.activeViewName;
  doc["view"] = std::move(view);

  root["document"] = std::move(doc);

  const auto& display = st.drawing.display;
  json settings;
  settings["surveyPointCrossSpanPlottedInches"] = display.surveyPointCrossSpanPlottedInches;
  settings["surveyPointShowIdInViewport"] = display.surveyPointShowIdInViewport;
  settings["surveyPointLabelPlottedHeightInches"] = display.surveyPointLabelPlottedHeightInches;
  settings["surveyLabelOffsetEastPlottedIn"] = display.surveyLabelOffsetEastPlottedIn;
  settings["surveyLabelOffsetNorthPlottedIn"] = display.surveyLabelOffsetNorthPlottedIn;
  settings["surveyLabelBoxWidthPlottedIn"] = display.surveyLabelBoxWidthPlottedIn;
  settings["surveyLabelBoxHeightPlottedIn"] = display.surveyLabelBoxHeightPlottedIn;
  settings["surveyLabelLeaderArrowPx"] = display.surveyLabelLeaderArrowPx;
  json tpl;
  SurveyLabelTemplatesToJson(display.surveyLabelTemplates, tpl);
  settings["surveyLabelTemplates"] = std::move(tpl);

  settings["viewportVisualStyle"] = static_cast<int>(display.viewportVisualStyle);
  settings["viewportSolidIsolines"] = display.viewportSolidIsolines;

  root["settings"] = std::move(settings);
  return root;
}

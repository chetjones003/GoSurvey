void ApplyDocumentFromJson(AppCommandState& st, const json& doc, std::vector<std::string>& log) {
  st.drawing.worldDocumentOriginX = doc.value("worldDocumentOriginX", 0.0);
  const auto pdfs = doc.find("pdfAttachments");
  st.drawing.pdfAttachments = pdfs == doc.end() ? std::vector<PdfAttachment>{}
      : PdfAttachmentsFromJson(*pdfs, log);
  st.drawing.alignmentStationFormat = alignment::StationFormat{};
  if (doc.contains("stationFormat") && doc["stationFormat"].is_object()) {  // REQ-483.4
    const json& sf = doc["stationFormat"];
    const std::string delim = sf.value("delimiter", std::string("+"));
    st.drawing.alignmentStationFormat.delimiter = delim.empty() ? '\0' : delim[0];
    st.drawing.alignmentStationFormat.digitsRight = std::clamp(sf.value("digits", 2), 1, 6);
    st.drawing.alignmentStationFormat.decimals = std::clamp(sf.value("decimals", 2), 0, 6);
    st.drawing.alignmentStationFormat.prefix = sf.value("prefix", std::string());
    st.drawing.alignmentStationFormat.suffix = sf.value("suffix", std::string());
  }
  st.drawing.worldDocumentOriginY = doc.value("worldDocumentOriginY", 0.0);
  // A legacy file has no counter; 1 is correct there because every entity in it also has no id, so
  // the post-load EnsureEntityIds numbers the whole drawing from 1. EnsureEntityIds independently
  // raises the counter above any id actually present, so a hand-edited or newer file cannot make it
  // hand out an id that is already in use.
  st.nextEntityId = doc.value("nextEntityId", static_cast<std::uint64_t>(1));

  // The section plane (REQ-343 amended, issue #479 acceptance 8). Absent → off, which is a fresh
  // document's and a pre-#479 file's state alike.
  st.viewportSectionClip = false;
  st.viewportSectionClipFrameValid = false;
  st.viewportSectionClipFrame = ucs::Ucs{};
  st.viewportSectionClipOffset = 0.0;
  st.viewportSectionClipFlip = false;
  st.viewportSectionClipExtent = SectionPlaneExtent{};
  st.sectionPlaneSelected = false;
  if (doc.contains("sectionPlane") && doc["sectionPlane"].is_object()) {
    const json& sp = doc["sectionPlane"];
    st.viewportSectionClip = sp.value("active", false);
    if (sp.contains("frame")) {
      ucs::Ucs frame;
      if (UcsFrameFromJson(sp["frame"], &frame)) {
        st.viewportSectionClipFrame = frame;
        st.viewportSectionClipFrameValid = sp.value("frameValid", true);
      }
    }
    st.viewportSectionClipOffset = sp.value("offset", 0.0);
    st.viewportSectionClipFlip = sp.value("flip", false);
    if (sp.contains("extent") && sp["extent"].is_object()) {
      const json& ext = sp["extent"];
      SectionPlaneExtent e;
      e.cu = ext.value("cu", 0.0);
      e.cv = ext.value("cv", 0.0);
      e.halfU = ext.value("halfU", 0.0);
      e.halfV = ext.value("halfV", 0.0);
      e.valid = (e.halfU > 1e-9 && e.halfV > 1e-9);
      st.viewportSectionClipExtent = e;
    }
    // A malformed/non-finite offset must not silently clip the whole model or refuse to load it
    // (REQ-201's "refuse rather than misbehave" applies to a hand-edited file too).
    if (!std::isfinite(st.viewportSectionClipOffset)) {
      st.viewportSectionClip = false;
      st.viewportSectionClipOffset = 0.0;
    }
  }

  // Point groups (REQ-067). Absent in every file written before them → no groups, which is the
  // "legacy `internal document payload` loads unchanged" acceptance condition.
  st.drawing.pointGroups.clear();
  if (doc.contains("pointGroups") && doc["pointGroups"].is_array()) {
    for (const auto& o : doc["pointGroups"]) {
      if (!o.is_object())
        continue;
      PointGroup g;
      g.name = o.value("name", std::string());
      if (g.name.empty())
        continue;  // an unnamed group cannot be referenced or edited; dropping it beats keeping it
      g.rule.idRangesText = o.value("idRanges", std::string());
      g.rule.descriptionMatch = o.value("descriptionMatch", std::string());
      g.rule.rawDescriptionMatch = o.value("rawDescriptionMatch", std::string());
      g.pointStyleName = o.value("pointStyleName", std::string());
      g.labelStyleName = o.value("labelStyleName", std::string());
      g.displayPriority = o.value("displayPriority", 0u);
      g.pointStyleOverride = o.value("pointStyleOverride", false);
      g.labelStyleOverride = o.value("labelStyleOverride", false);
      if (o.contains("explicitIds") && o["explicitIds"].is_array())
        for (const auto& v : o["explicitIds"])
          if (v.is_number_integer())
            g.rule.explicitIds.push_back(v.get<int>());
      st.drawing.pointGroups.push_back(std::move(g));
    }
  }
  // Field-to-Finish (issue #1860). Absent in older files -> defaults (built-in library, autoRebuild=true).
  st.drawing.fieldToFinish = {};
  if (doc.contains("fieldToFinish") && doc["fieldToFinish"].is_object()) {
    const auto& f2fObj = doc["fieldToFinish"];
    auto strOr = [](const nlohmann::json& o, const char* k, const char* def) -> std::string {
      const auto it = o.find(k);
      return (it != o.end() && it->is_string()) ? it->get<std::string>() : std::string(def);
    };
    auto boolOr = [](const nlohmann::json& o, const char* k, bool def) -> bool {
      const auto it = o.find(k);
      return (it != o.end() && it->is_boolean()) ? it->get<bool>() : def;
    };
    auto numOr = [](const nlohmann::json& o, const char* k, double def) -> double {
      const auto it = o.find(k);
      return (it != o.end() && it->is_number()) ? it->get<double>() : def;
    };
    auto intOr = [](const nlohmann::json& o, const char* k, int def) -> int {
      const auto it = o.find(k);
      return (it != o.end() && it->is_number_integer()) ? it->get<int>() : def;
    };
    st.drawing.fieldToFinish.autoRebuild = boolOr(f2fObj, "autoRebuild", true);
    if (f2fObj.contains("library") && f2fObj["library"].is_object()) {
      const auto& libObj = f2fObj["library"];
      GoSurvey::Survey::f2f::FieldCodeLibrary lib;
      lib.name = strOr(libObj, "name", "GoSurvey Default");
      if (libObj.contains("entries") && libObj["entries"].is_array()) {
        for (const auto& eo : libObj["entries"]) {
          if (!eo.is_object()) continue;
          GoSurvey::Survey::f2f::FieldCodeEntry e;
          e.code = strOr(eo, "code", "");
          if (e.code.empty()) continue;
          e.fullDescription = strOr(eo, "fullDescription", "");
          e.layer = strOr(eo, "layer", "");
          e.color = strOr(eo, "color", "ByLayer");
          e.linetype = strOr(eo, "linetype", "ByLayer");
          const std::string kindStr = strOr(eo, "kind", "point");
          e.kind = (kindStr == "line" || kindStr == "Line")
                       ? GoSurvey::Survey::f2f::FeatureKind::Line
                       : GoSurvey::Survey::f2f::FeatureKind::Point;
          e.breakline = boolOr(eo, "breakline", false);
          e.connect3d = boolOr(eo, "connect3d", true);
          e.arcFit = f2fio::ArcFitFromName(strOr(eo, "arcFit", ""));
          e.squareCorners = boolOr(eo, "squareCorners", false);
          e.utilityStructure = boolOr(eo, "utilityStructure", false);
          e.treeFeature = boolOr(eo, "treeFeature", false);
          e.pointStyleName = strOr(eo, "pointStyleName", "");
          e.labelStyleName = strOr(eo, "labelStyleName", "");
          e.blockName = strOr(eo, "blockName", "");
          e.blockScale = numOr(eo, "blockScale", 1.0);
          if (!std::isfinite(e.blockScale) || e.blockScale <= 0.0) e.blockScale = 1.0;
          lib.entries.push_back(std::move(e));
        }
      }
      if (libObj.contains("aliases") && libObj["aliases"].is_array()) {
        for (const auto& ao : libObj["aliases"]) {
          if (!ao.is_object()) continue;
          const std::string fromCode = strOr(ao, "from", "");
          const std::string toCode = strOr(ao, "to", "");
          if (!fromCode.empty() && !toCode.empty()) lib.SetAlias(fromCode, toCode);
        }
      }
      if (libObj.contains("treeSpecies") && libObj["treeSpecies"].is_array()) {
        for (const auto& so : libObj["treeSpecies"]) {
          if (!so.is_object()) continue;
          GoSurvey::Survey::f2f::TreeSpeciesEntry sp;
          sp.code = GoSurvey::Survey::f2f::UpperAscii(strOr(so, "code", ""));
          sp.fullName = strOr(so, "name", "");
          sp.conifer = boolOr(so, "conifer", false);
          if (!sp.code.empty() && !sp.fullName.empty()) lib.treeSpecies.push_back(std::move(sp));
        }
      }
      const double canopyRatio = numOr(libObj, "treeCanopyRatio", 1.0);
      lib.treeCanopyRatio =
          (std::isfinite(canopyRatio) && canopyRatio >= 0.0 && canopyRatio <= 20.0) ? canopyRatio : 1.0;
      lib.treeShowLabel = boolOr(libObj, "treeShowLabel", true);
      lib.treeShowPointLabel = boolOr(libObj, "treeShowPointLabel", false);
      st.drawing.fieldToFinish.library = std::move(lib);
    }
    if (f2fObj.contains("pointCodeOverrides") && f2fObj["pointCodeOverrides"].is_object()) {
      for (auto it = f2fObj["pointCodeOverrides"].begin();
           it != f2fObj["pointCodeOverrides"].end(); ++it) {
        if (!it.value().is_string()) continue;
        try {
          const int id = std::stoi(it.key());
          const std::string val = it.value().get<std::string>();
          st.drawing.fieldToFinish.pointCodeOverrides[id] = val;
        } catch (...) {
        }
      }
    }
    if (f2fObj.contains("detachedKeys") && f2fObj["detachedKeys"].is_array()) {
      for (const auto& v : f2fObj["detachedKeys"]) {
        if (v.is_string() && !v.get<std::string>().empty())
          st.drawing.fieldToFinish.detachedKeys.push_back(v.get<std::string>());
      }
    }
    if (f2fObj.contains("detachedEntityIds") && f2fObj["detachedEntityIds"].is_array()) {
      for (const auto& v : f2fObj["detachedEntityIds"]) {
        if (v.is_number_unsigned()) {
          const std::uint64_t id = v.get<std::uint64_t>();
          if (id != 0) st.drawing.fieldToFinish.detachedEntityIds.push_back(id);
        }
      }
    }
    if (f2fObj.contains("autoExpandedDescriptions") && f2fObj["autoExpandedDescriptions"].is_object()) {
      for (auto it = f2fObj["autoExpandedDescriptions"].begin();
           it != f2fObj["autoExpandedDescriptions"].end(); ++it) {
        if (!it.value().is_string()) continue;
        try {
          const int id = std::stoi(it.key());
          st.drawing.fieldToFinish.autoExpandedDescriptions[id] = it.value().get<std::string>();
        } catch (...) {
        }
      }
    }
    if (f2fObj.contains("autoSuppressedPointLabels") && f2fObj["autoSuppressedPointLabels"].is_array()) {
      for (const auto& v : f2fObj["autoSuppressedPointLabels"]) {
        if (v.is_number_integer()) st.drawing.fieldToFinish.autoSuppressedPointLabels.insert(v.get<int>());
      }
    }
    if (f2fObj.contains("reviewThresholds") && f2fObj["reviewThresholds"].is_object()) {
      const auto& rtObj = f2fObj["reviewThresholds"];
      auto& rt = st.drawing.fieldToFinish.reviewThresholds;
      st.drawing.fieldToFinish.customReviewThresholds = true;
      // Settings the file predates take the defaults of its own units (read here, ahead of the drawing's).
      rt = GoSurvey::Survey::f2f::DefaultFieldReviewThresholds(intOr(doc, "drawingInsUnits", 2));
      rt.rodHeightJump = numOr(rtObj, "rodHeightJump", rt.rodHeightJump);
      rt.zigZagTurnDeg = numOr(rtObj, "zigZagTurnDeg", rt.zigZagTurnDeg);
      rt.crossingElevDelta = numOr(rtObj, "crossingElevDelta", rt.crossingElevDelta);
      rt.duplicateTolerance = numOr(rtObj, "duplicateTolerance", rt.duplicateTolerance);
      rt.surfaceSpikeGradePct = numOr(rtObj, "surfaceSpikeGradePct", rt.surfaceSpikeGradePct);
      rt.surfaceSpikeNeighborRatio = numOr(rtObj, "surfaceSpikeNeighborRatio", rt.surfaceSpikeNeighborRatio);
      rt.arcTolerance = numOr(rtObj, "arcTolerance", rt.arcTolerance);
      rt.arcMinRadius = numOr(rtObj, "arcMinRadius", rt.arcMinRadius);
      rt.arcMaxRadius = numOr(rtObj, "arcMaxRadius", rt.arcMaxRadius);
      rt.buildingSquareAngleDeg = numOr(rtObj, "buildingSquareAngleDeg", rt.buildingSquareAngleDeg);
      rt.buildingSquareMaxMove = numOr(rtObj, "buildingSquareMaxMove", rt.buildingSquareMaxMove);
      if (rtObj.contains("codeOverrides") && rtObj["codeOverrides"].is_array()) {
        for (const auto& ovo : rtObj["codeOverrides"]) {
          if (!ovo.is_object()) continue;
          GoSurvey::Survey::f2f::FieldReviewCodeOverride ov;
          ov.code = strOr(ovo, "code", "");
          if (ov.code.empty()) continue;
          ov.rodHeightJump = numOr(ovo, "rodHeightJump", -1.0);
          ov.zigZagTurnDeg = numOr(ovo, "zigZagTurnDeg", -1.0);
          rt.codeOverrides.push_back(std::move(ov));
        }
      }
    }
    {
      using LabelContent = DrawingContent::CurveLabelContent;
      const int labels = intOr(f2fObj, "curveLabels", static_cast<int>(LabelContent::Radius));
      if (labels >= static_cast<int>(LabelContent::Off) && labels <= static_cast<int>(LabelContent::RadiusLengthDelta))
        st.drawing.fieldToFinish.curveLabels = static_cast<LabelContent>(labels);
    }
    if (f2fObj.contains("straightSpans") && f2fObj["straightSpans"].is_array()) {
      for (const auto& s : f2fObj["straightSpans"]) {
        if (!s.is_object() || !s.contains("points") || !s["points"].is_array()) continue;
        GoSurvey::Survey::f2f::StraightSpan span{strOr(s, "code", ""), strOr(s, "string", ""), {}};
        for (const auto& id : s["points"])
          if (id.is_number_integer()) span.pointIds.push_back(id.get<int>());
        st.drawing.fieldToFinish.straightSpans.push_back(std::move(span));
      }
    }
    if (f2fObj.contains("unsquaredBuildings") && f2fObj["unsquaredBuildings"].is_array()) {
      for (const auto& b : f2fObj["unsquaredBuildings"]) {
        if (!b.is_object() || !b.contains("points") || !b["points"].is_array()) continue;
        GoSurvey::Survey::f2f::UnsquaredBuilding ub{strOr(b, "code", ""), strOr(b, "string", ""), {}};
        for (const auto& id : b["points"])
          if (id.is_number_integer()) ub.pointIds.push_back(id.get<int>());
        st.drawing.fieldToFinish.unsquaredBuildings.push_back(std::move(ub));
      }
    }
    if (f2fObj.contains("utilityPipeLinks") && f2fObj["utilityPipeLinks"].is_array()) {
      for (const auto& l : f2fObj["utilityPipeLinks"]) {
        if (!l.is_object()) continue;
        GoSurvey::Survey::f2f::ManualUtilityPipeLink link;
        link.fromPointId = intOr(l, "from", 0);
        link.toPointId = intOr(l, "to", 0);
        const double sizeInches = numOr(l, "sizeInches", 0.0);
        link.sizeInches = (std::isfinite(sizeInches) && sizeInches > 0.0 && sizeInches <= 240.0) ? sizeInches : 0.0;
        link.material = strOr(l, "material", "");
        if (link.fromPointId > 0 && link.toPointId > 0 && link.fromPointId != link.toPointId) {
          st.drawing.fieldToFinish.utilityPipeLinks.push_back(std::move(link));
        }
      }
    }
    if (f2fObj.contains("dismissedReviewKeys") && f2fObj["dismissedReviewKeys"].is_array()) {
      for (const auto& v : f2fObj["dismissedReviewKeys"]) {
        if (v.is_string() && !v.get<std::string>().empty())
          st.drawing.fieldToFinish.dismissedReviewKeys.push_back(v.get<std::string>());
      }
    }
    if (f2fObj.contains("legendOptions") && f2fObj["legendOptions"].is_object()) {
      const auto& lo = f2fObj["legendOptions"];
      auto& dst = st.drawing.fieldToFinish.legendOptions;
      dst.title = strOr(lo, "title", "LEGEND");
      dst.columns = std::clamp(intOr(lo, "columns", 1), 1, 4);
      dst.sortOrder = (intOr(lo, "sortOrder", 0) == 1) ? GoSurvey::Survey::f2f::LegendSortOrder::Alphabetical : GoSurvey::Survey::f2f::LegendSortOrder::ByCategory;
      dst.showCategoryHeaders = boolOr(lo, "showCategoryHeaders", true);
      dst.includeContours = boolOr(lo, "includeContours", false);
      dst.includeUtilityPipes = boolOr(lo, "includeUtilityPipes", false);
      dst.includeBoundaryLines = boolOr(lo, "includeBoundaryLines", false);
    }
    if (f2fObj.contains("rawObservations") && f2fObj["rawObservations"].is_object()) {
      const auto& rawObj = f2fObj["rawObservations"];
      auto& raw = st.drawing.fieldToFinish.rawObservations;
      raw = GoSurvey::Survey::rawobs::RawObservationBook{};
      raw.sourceFileName = strOr(rawObj, "sourceFileName", "");
      raw.metersPerUnit = numOr(rawObj, "metersPerUnit", 0.3048);
      raw.scaleFactor = numOr(rawObj, "scaleFactor", 1.0);
      raw.refractionCoeff = numOr(rawObj, "refractionCoeff", 0.14);
      if (rawObj.contains("knownPoints") && rawObj["knownPoints"].is_array()) {
        for (const auto& o : rawObj["knownPoints"]) {
          if (!o.is_object()) continue;
          GoSurvey::Survey::rawobs::RawKnownPoint kp;
          kp.name = strOr(o, "name", "");
          kp.pointId = intOr(o, "pointId", 0);
          kp.easting = numOr(o, "e", 0.0);
          kp.northing = numOr(o, "n", 0.0);
          kp.elevation = numOr(o, "z", 0.0);
          kp.hasElevation = boolOr(o, "hasZ", false);
          kp.rawCode = strOr(o, "rawCode", "");
          kp.sourceLine = intOr(o, "line", 0);
          kp.timestampIso = strOr(o, "ts", "");
          raw.knownPoints.push_back(std::move(kp));
        }
      }
      if (rawObj.contains("setups") && rawObj["setups"].is_array()) {
        for (const auto& o : rawObj["setups"]) {
          if (!o.is_object()) continue;
          GoSurvey::Survey::rawobs::RawSetup s;
          s.setupNumber = intOr(o, "setupNumber", 1);
          s.occupiedName = strOr(o, "occupiedName", "");
          s.occupiedPointId = intOr(o, "occupiedPointId", 0);
          s.hasExplicitCoords = boolOr(o, "hasExplicitCoords", false);
          s.explicitEasting = numOr(o, "e", 0.0);
          s.explicitNorthing = numOr(o, "n", 0.0);
          s.explicitElevation = numOr(o, "z", 0.0);
          s.hasExplicitElevation = boolOr(o, "hasZ", false);
          s.backsightName = strOr(o, "backsightName", "");
          s.hasBacksightAzimuth = boolOr(o, "hasBsAz", false);
          s.backsightAzimuthDeg = numOr(o, "bsAz", 0.0);
          s.backsightCircleDeg = numOr(o, "bsCircle", 0.0);
          s.origInstrumentHeight = numOr(o, "origHi", 0.0);
          s.instrumentHeight = numOr(o, "hi", 0.0);
          s.hasInstrumentHeight = boolOr(o, "hasHi", false);
          s.sourceLine = intOr(o, "line", 0);
          s.timestampIso = strOr(o, "ts", "");
          raw.setups.push_back(std::move(s));
        }
      }
      if (rawObj.contains("shots") && rawObj["shots"].is_array()) {
        for (const auto& o : rawObj["shots"]) {
          if (!o.is_object()) continue;
          GoSurvey::Survey::rawobs::RawShot sh;
          sh.pointId = intOr(o, "pointId", 0);
          sh.pointName = strOr(o, "pointName", "");
          sh.rawCode = strOr(o, "rawCode", "");
          const int k = intOr(o, "kind", 0);
          sh.kind = (k >= 0 && k <= 3) ? static_cast<GoSurvey::Survey::rawobs::RawRecordKind>(k)
                                       : GoSurvey::Survey::rawobs::RawRecordKind::SideShot;
          sh.setupIndex = intOr(o, "setupIndex", -1);
          sh.sourceLine = intOr(o, "line", 0);
          sh.shotOrder = intOr(o, "order", 0);
          sh.timestampIso = strOr(o, "ts", "");
          sh.horizAngleDeg = numOr(o, "hz", 0.0);
          sh.hasHorizAngle = boolOr(o, "hasHz", false);
          sh.vertAngleDeg = numOr(o, "va", 90.0);
          sh.isZenithAngle = boolOr(o, "isZenith", true);
          sh.hasVertAngle = boolOr(o, "hasVa", false);
          sh.slopeDist = numOr(o, "sd", 0.0);
          sh.hasSlopeDist = boolOr(o, "hasSd", false);
          sh.horizDist = numOr(o, "hd", 0.0);
          sh.hasHorizDist = boolOr(o, "hasHd", false);
          sh.prismConstant = numOr(o, "pc", 0.0);
          sh.hasPrismConstant = boolOr(o, "hasPc", false);
          sh.curvRefEnabled = boolOr(o, "curvRef", false);
          sh.baseEasting = numOr(o, "baseE", 0.0);
          sh.baseNorthing = numOr(o, "baseN", 0.0);
          sh.baseElevation = numOr(o, "baseZ", 0.0);
          sh.usesSetupInstrumentHeight = boolOr(o, "usesSetupHi", true);
          sh.origInstrumentHeight = numOr(o, "origHi", 0.0);
          sh.instrumentHeight = numOr(o, "hi", 0.0);
          sh.hasInstrumentHeight = boolOr(o, "hasHi", false);
          sh.origRodHeight = numOr(o, "origHr", 0.0);
          sh.rodHeight = numOr(o, "hr", 0.0);
          sh.hasRodHeight = boolOr(o, "hasHr", false);
          sh.lastAppliedEasting = numOr(o, "lastE", 0.0);
          sh.lastAppliedNorthing = numOr(o, "lastN", 0.0);
          sh.lastAppliedElevation = numOr(o, "lastZ", 0.0);
          sh.hasLastApplied = boolOr(o, "hasLast", false);
          raw.shots.push_back(std::move(sh));
        }
      }
      if (rawObj.contains("auditTrail") && rawObj["auditTrail"].is_array()) {
        for (const auto& o : rawObj["auditTrail"]) {
          if (!o.is_object()) continue;
          GoSurvey::Survey::rawobs::RawObsAuditEntry ae;
          ae.timestampIso = strOr(o, "timestampIso", "");
          ae.userName = strOr(o, "userName", "");
          ae.field = strOr(o, "field", "");
          ae.scopeLabel = strOr(o, "scopeLabel", "");
          ae.originalValue = numOr(o, "originalValue", 0.0);
          ae.newValue = numOr(o, "newValue", 0.0);
          if (o.contains("affectedPoints") && o["affectedPoints"].is_array()) {
            for (const auto& dObj : o["affectedPoints"]) {
              if (!dObj.is_object()) continue;
              GoSurvey::Survey::rawobs::RawObsPointDelta d;
              d.pointId = intOr(dObj, "pointId", 0);
              d.shotIndex = intOr(dObj, "shotIndex", -1);
              d.pointName = strOr(dObj, "pointName", "");
              d.previousHeight = numOr(dObj, "previousHeight", 0.0);
              d.hasPreviousHeight = boolOr(dObj, "hasPreviousHeight", false);
              d.dE = numOr(dObj, "dE", 0.0);
              d.dN = numOr(dObj, "dN", 0.0);
              d.dZ = numOr(dObj, "dZ", 0.0);
              d.dist3d = numOr(dObj, "dist3d", 0.0);
              d.skippedHandEdited = boolOr(dObj, "skippedHandEdited", false);
              ae.affectedPoints.push_back(std::move(d));
            }
          }
          raw.auditTrail.push_back(std::move(ae));
        }
      }
      if (rawObj.contains("lastAppliedByPointId") && rawObj["lastAppliedByPointId"].is_object()) {
        for (auto it = rawObj["lastAppliedByPointId"].begin();
             it != rawObj["lastAppliedByPointId"].end(); ++it) {
          if (!it.value().is_object()) continue;
          try {
            const int pid = std::stoi(it.key());
            GoSurvey::Survey::rawobs::RawPointBaseline b;
            b.easting = numOr(it.value(), "e", 0.0);
            b.northing = numOr(it.value(), "n", 0.0);
            b.elevation = numOr(it.value(), "z", 0.0);
            raw.lastAppliedByPointId[pid] = b;
          } catch (...) {
          }
        }
      }
      GoSurvey::Survey::rawobs::ReduceRawObservations(raw);
    }
  }
  gsio::ReadFieldPhotosJson(doc, st.drawing.fieldPhotos);
  st.drawing.modelUnitsPerPlottedInch = doc.value("modelUnitsPerPlottedInch", 50.f);
  st.drawing.drawingInsUnits = doc.value("drawingInsUnits", 2);
  auto& source = st.drawing.sourceDrawing;
  source = {};
  if (const auto header = doc.find("sourceDwgHeader"); header != doc.end() && header->is_object()) {
    source.present = true;
    source.insUnits = header->value("insUnits", st.drawing.drawingInsUnits);
    source.importedInsUnits = header->value("importedInsUnits", st.drawing.drawingInsUnits);
    source.measurement = header->value("measurement", source.measurement);
    source.linearUnits = header->value("linearUnits", source.linearUnits);
    source.linearPrecision = header->value("linearPrecision", source.linearPrecision);
    source.limitsMin = header->value("limitsMin", source.limitsMin);
    source.limitsMax = header->value("limitsMax", source.limitsMax);
  }
  if (const auto classes = doc.find("sourceDwgSkippedClasses"); classes != doc.end() && classes->is_array()) {
    for (const auto& item : *classes) {
      if (item.is_array() && item.size() == 2 && item[0].is_string() && item[1].is_number_integer() &&
          item[1].get<int>() > 0)
        source.skippedClasses.emplace_back(item[0].get<std::string>(), item[1].get<int>());
    }
  }
  st.drawing.drawingSettings = DrawingSettings{};  // REQ-357: absent or partial → the defaults
  if (doc.contains("drawingSettings") && doc["drawingSettings"].is_object())
    DrawingSettingsFromJson(doc["drawingSettings"], st.drawing.drawingSettings, log);
  // Paper space layouts (REQ-031). Missing/garbage → no layouts, model space (no crash).
  st.drawing.paperLayouts.clear();
  if (doc.contains("paperLayouts") && doc["paperLayouts"].is_array()) {
    for (const auto& o : doc["paperLayouts"]) {
      if (!o.is_object())
        continue;
      PaperLayout l;
      if (o.contains("name") && o["name"].is_string())
        l.name = o["name"].get<std::string>();
      l.portraitWidthIn = o.value("portraitWidthIn", l.portraitWidthIn);
      l.portraitHeightIn = o.value("portraitHeightIn", l.portraitHeightIn);
      l.landscape = o.value("landscape", l.landscape);
      l.presetIdx = o.value("presetIdx", l.presetIdx);
      if (o.contains("pageSetupName") && o["pageSetupName"].is_string())
        l.pageSetupName = o["pageSetupName"].get<std::string>();
      l.plotStyleTablePath = o.value("plotStyleTablePath", l.plotStyleTablePath);
      l.fitToPaper = o.value("fitToPaper", l.fitToPaper);
      l.scaleModelPerPaperIn = o.value("scaleModelPerPaperIn", l.scaleModelPerPaperIn);
      l.plotArea = o.value("plotArea", l.plotArea);
      l.offsetXIn = o.value("offsetXIn", l.offsetXIn);
      l.offsetYIn = o.value("offsetYIn", l.offsetYIn);
      l.centerPlot = o.value("centerPlot", l.centerPlot);
      l.viewPanX = o.value("viewPanX", l.viewPanX);
      l.viewPanY = o.value("viewPanY", l.viewPanY);
      l.viewZoom = o.value("viewZoom", l.viewZoom);
      l.viewInit = o.value("viewInit", l.viewInit);
      if (o.contains("viewports") && o["viewports"].is_array()) {
        for (const auto& vo : o["viewports"]) {
          if (!vo.is_object())
            continue;
          Viewport v;
          v.paperXIn = vo.value("paperXIn", v.paperXIn);
          v.paperYIn = vo.value("paperYIn", v.paperYIn);
          v.paperWIn = vo.value("paperWIn", v.paperWIn);
          v.paperHIn = vo.value("paperHIn", v.paperHIn);
          if (vo.contains("clipBoundary") && vo["clipBoundary"].is_array()) {
            for (const auto& item : vo["clipBoundary"]) {
              if (!item.is_array() || item.size() != 3 || !item[0].is_number() || !item[1].is_number() ||
                  !item[2].is_number()) {
                v.clipBoundary.clear();
                break;
              }
              const double x = item[0].get<double>(), y = item[1].get<double>(), bulge = item[2].get<double>();
              if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(bulge)) {
                v.clipBoundary.clear();
                break;
              }
              v.clipBoundary.push_back({x, y, bulge});
            }
            if (v.clipBoundary.size() >= 2) {
              double twiceArea = 0.0;
              bool validBoundary = true;
              for (size_t i = 0; i < v.clipBoundary.size(); ++i) {
                const auto& a = v.clipBoundary[i];
                const auto& b = v.clipBoundary[(i + 1) % v.clipBoundary.size()];
                ForEachBulgeChord(a.xIn, a.yIn, b.xIn, b.yIn, a.bulge, 16,
                                  [&](double x0, double y0, double x1, double y1) {
                                    if (!std::isfinite(x0) || !std::isfinite(y0) || !std::isfinite(x1) ||
                                        !std::isfinite(y1)) {
                                      validBoundary = false;
                                      return;
                                    }
                                    twiceArea += x0 * y1 - y0 * x1;
                                  });
              }
              if (!validBoundary || !std::isfinite(twiceArea) || std::fabs(twiceArea) < 1.e-8)
                v.clipBoundary.clear();
            } else if (!v.clipBoundary.empty()) {
              v.clipBoundary.clear();
            }
          }
          v.modelCenterX = vo.value("modelCenterX", v.modelCenterX);
          v.modelCenterY = vo.value("modelCenterY", v.modelCenterY);
          v.scaleModelPerPaperIn = vo.value("scaleModelPerPaperIn", v.scaleModelPerPaperIn);
          v.annotationScaleName = vo.value("annotationScaleName", v.annotationScaleName);
          if (vo.contains("visualStyle") && vo["visualStyle"].is_number_integer()) {
            const int vsRaw = vo["visualStyle"].get<int>();
            v.visualStyle = (vsRaw >= 0 && vsRaw <= static_cast<int>(VisualStyle::Shaded))
                                ? static_cast<VisualStyle>(vsRaw)
                                : VisualStyle::Wireframe2D;
          }
          // REQ-061: per-viewport camera. Absent in a legacy internal document payload -> the defaults (plan view) stand,
          // and ModelToPaperInThroughCamera then reproduces the pre-change projection exactly.
          v.camAzimuthDeg = vo.value("camAzimuthDeg", v.camAzimuthDeg);
          v.camElevationDeg = vo.value("camElevationDeg", v.camElevationDeg);
          v.camRollDeg = vo.value("camRollDeg", v.camRollDeg);
          v.camPerspective = vo.value("camPerspective", v.camPerspective);
          v.camFovDeg = vo.value("camFovDeg", v.camFovDeg);
          // REQ-155: per-viewport active UCS. Absent (legacy internal document payload) or broken -> World, so every
          // pre-REQ-155 file loads with each viewport on the drawing frame, unchanged.
          {
            const auto vu = vo.find("ucs");
            if (vu != vo.end() && !UcsFrameFromJson(*vu, &v.activeUcs))
              v.activeUcs = ucs::Ucs{};
          }
          if (vo.contains("layer") && vo["layer"].is_string())
            v.layer = vo["layer"].get<std::string>();
          v.on = vo.value("on", v.on);
          v.locked = vo.value("locked", v.locked);
          v.hidePlot = vo.value("hidePlot", v.hidePlot);
          if (vo.contains("frozenLayers") && vo["frozenLayers"].is_array()) {
            for (const auto& fl : vo["frozenLayers"]) {
              if (fl.is_string())
                v.frozenLayers.push_back(fl.get<std::string>());
            }
          }
          // REQ-046: per-viewport layer color override (kept as equal-length parallel arrays).
          if (vo.contains("vpColorLayers") && vo["vpColorLayers"].is_array() && vo.contains("vpColorValues") &&
              vo["vpColorValues"].is_array()) {
            const auto& ls = vo["vpColorLayers"];
            const auto& cs = vo["vpColorValues"];
            const size_t n = std::min(ls.size(), cs.size());
            for (size_t k = 0; k < n; ++k) {
              if (ls[k].is_string() && cs[k].is_string()) {
                v.vpColorLayers.push_back(ls[k].get<std::string>());
                v.vpColorValues.push_back(cs[k].get<std::string>());
              }
            }
          }
          l.viewports.push_back(v);
        }
      }
      // Native paper-space geometry (REQ-037). Missing/garbage → empty (no crash); attrs padded to match.
      if (o.contains("paperLines") && o["paperLines"].is_array()) {
        for (const auto& f : o["paperLines"]) {
          if (f.is_number())
            l.paperLines.push_back(f.get<double>());
        }
        if (l.paperLines.size() % 6 != 0)  // drop a trailing partial segment
          l.paperLines.resize(l.paperLines.size() - (l.paperLines.size() % 6));
      }
      if (o.contains("paperLineAttrs") && o["paperLineAttrs"].is_array()) {
        for (const auto& ao : o["paperLineAttrs"])
          if (ao.is_object())
            l.paperLineAttrs.push_back(EntityAttributesFromJson(ao));
      }
      l.paperLineAttrs.resize(l.paperLines.size() / 6);  // keep parallel (default-fill or trim)
      if (o.contains("paperTexts") && o["paperTexts"].is_array()) {
        for (const auto& ao : o["paperTexts"])
          if (ao.is_object())
            l.paperTexts.push_back(CadAnnotationFromJson(ao));
      }
      if (o.contains("paperTextAttrs") && o["paperTextAttrs"].is_array()) {
        for (const auto& ao : o["paperTextAttrs"])
          if (ao.is_object())
            l.paperTextAttrs.push_back(EntityAttributesFromJson(ao));
      }
      l.paperTextAttrs.resize(l.paperTexts.size());  // keep parallel
      // Full paper-space primitive store (REQ-038, ADR-013). Missing → empty; attrs padded to stay parallel.
      {
        auto readAttrs = [&](const char* key, std::vector<EntityAttributes>& dst) {
          if (o.contains(key) && o[key].is_array())
            for (const auto& ao : o[key])
              if (ao.is_object())
                dst.push_back(EntityAttributesFromJson(ao));
        };
        if (o.contains("paperCircles") && o["paperCircles"].is_array()) {
          for (const auto& f : o["paperCircles"])
            if (f.is_number())
              l.paperCircles.push_back(f.get<double>());
          if (l.paperCircles.size() % 3 != 0)
            l.paperCircles.resize(l.paperCircles.size() - (l.paperCircles.size() % 3));
        }
        readAttrs("paperCircleAttrs", l.paperCircleAttrs);
        l.paperCircleAttrs.resize(l.paperCircles.size() / 3);
        if (o.contains("paperArcs") && o["paperArcs"].is_array())
          for (const auto& ao : o["paperArcs"])
            if (ao.is_object())
              l.paperArcs.push_back(CadArcFromJson(ao));
        readAttrs("paperArcAttrs", l.paperArcAttrs);
        l.paperArcAttrs.resize(l.paperArcs.size());
        if (o.contains("paperEllipses") && o["paperEllipses"].is_array())
          for (const auto& eo : o["paperEllipses"])
            if (eo.is_object())
              l.paperEllipses.push_back(CadEllipseFromJson(eo));
        readAttrs("paperEllAttrs", l.paperEllAttrs);
        l.paperEllAttrs.resize(l.paperEllipses.size());
        if (o.contains("paperImages") && o["paperImages"].is_array())
          for (const auto& io : o["paperImages"]) {
            if (!io.is_object() || !io.contains("path") || !io["path"].is_string())
              continue;
            CadRasterImage im;
            im.path = io["path"].get<std::string>();
            im.insX = io.value("insX", 0.0);
            im.insY = io.value("insY", 0.0);
            im.width = io.value("width", 0.0);
            im.height = io.value("height", 0.0);
            im.rotationRad = io.value("rotationRad", 0.0);
            im.pixelW = io.value("pixelW", 0);
            im.pixelH = io.value("pixelH", 0);
            l.paperImages.push_back(im);
          }
        readAttrs("paperImageAttrs", l.paperImageAttrs);
        l.paperImageAttrs.resize(l.paperImages.size());
        if (o.contains("paperPolyOffsets") && o["paperPolyOffsets"].is_array())
          for (const auto& v : o["paperPolyOffsets"])
            if (v.is_number())
              l.paperPolyOffsets.push_back(v.get<int>());
        if (o.contains("paperPolyVerts") && o["paperPolyVerts"].is_array())
          for (const auto& v : o["paperPolyVerts"])
            if (v.is_number())
              l.paperPolyVerts.push_back(v.get<double>());
        if (o.contains("paperPolyVertsBulge") && o["paperPolyVertsBulge"].is_array())
          for (const auto& v : o["paperPolyVertsBulge"])
            if (v.is_number())
              l.paperPolyVertsBulge.push_back(v.get<double>());
        if (o.contains("paperPolyClosed") && o["paperPolyClosed"].is_array())
          for (const auto& v : o["paperPolyClosed"])
            if (v.is_number())
              l.paperPolyClosed.push_back(static_cast<uint8_t>(std::clamp(v.get<int>(), 0, 1)));
        // Drop a malformed offset table (must start at 0 and be monotonic) rather than risk OOB on render.
        const int nPoly = static_cast<int>(l.paperPolyOffsets.size()) - 1;
        if (nPoly < 0 || (!l.paperPolyOffsets.empty() && l.paperPolyOffsets.front() != 0) ||
            (nPoly >= 0 && !l.paperPolyOffsets.empty() &&
             static_cast<size_t>(l.paperPolyOffsets.back()) * 3 != l.paperPolyVerts.size())) {
          l.paperPolyOffsets.clear();
          l.paperPolyVerts.clear();
          l.paperPolyVertsBulge.clear();
          l.paperPolyClosed.clear();
          l.paperPolyAttrs.clear();
        } else {
          readAttrs("paperPolyAttrs", l.paperPolyAttrs);
          l.paperPolyClosed.resize(static_cast<size_t>(std::max(0, nPoly)));
          l.paperPolyAttrs.resize(static_cast<size_t>(std::max(0, nPoly)));
          l.paperPolyVertsBulge.resize(l.paperPolyVerts.size() / 3, 0.0);
        }
        if (o.contains("paperFilledRegions") && o["paperFilledRegions"].is_array())
          for (const auto& el : o["paperFilledRegions"])
            if (el.is_object())
              l.paperFilledRegions.push_back(FilledRegionFromJson(el));
        readAttrs("paperFilledRegionAttrs", l.paperFilledRegionAttrs);
        l.paperFilledRegionAttrs.resize(l.paperFilledRegions.size());
        if (o.contains("paperBlockRefs") && o["paperBlockRefs"].is_array())
          for (const auto& br : o["paperBlockRefs"])
            if (br.is_object())
              l.paperBlockRefs.push_back(CadBlockRefFromJson(br));
        readAttrs("paperBlockRefAttrs", l.paperBlockRefAttrs);
        l.paperBlockRefAttrs.resize(l.paperBlockRefs.size());
        if (o.contains("paperSplines") && o["paperSplines"].is_array()) {
          for (const auto& so : o["paperSplines"]) {
            if (!so.is_object())
              continue;
            CadSpline s;
            s.degree = so.value("degree", 3);
            s.periodic = so.value("periodic", false);
            if (so.contains("knots") && so["knots"].is_array())
              for (const auto& k : so["knots"])
                if (k.is_number()) s.knots.push_back(k.get<double>());
            auto readPts = [](const json& list, std::vector<ray3d::Vec3>* out) {
              if (!list.is_array()) return;
              for (const auto& p : list) {
                if (!p.is_array() || p.size() != 3 || !p[0].is_number() || !p[1].is_number() || !p[2].is_number())
                  continue;
                out->push_back({p[0].get<double>(), p[1].get<double>(), p[2].get<double>()});
              }
            };
            if (so.contains("ctrl")) readPts(so["ctrl"], &s.ctrl);
            if (so.contains("fit")) readPts(so["fit"], &s.fit);
            if (so.contains("weights") && so["weights"].is_array())
              for (const auto& w : so["weights"])
                if (w.is_number()) s.weights.push_back(w.get<double>());
            if (spline::Validate(s).empty())
              l.paperSplines.push_back(std::move(s));
          }
        }
        readAttrs("paperSplineAttrs", l.paperSplineAttrs);
        l.paperSplineAttrs.resize(l.paperSplines.size());
        if (o.contains("paperPoints") && o["paperPoints"].is_array()) {
          for (const auto& p : o["paperPoints"]) {
            if (!p.is_array() || p.size() != 3 || !p[0].is_number() || !p[1].is_number() || !p[2].is_number())
              continue;
            l.paperPoints.push_back(CadPoint{p[0].get<double>(), p[1].get<double>(), p[2].get<double>()});
          }
        }
        readAttrs("paperPointAttrs", l.paperPointAttrs);
        l.paperPointAttrs.resize(l.paperPoints.size());
        if (o.contains("paperMultileaders") && o["paperMultileaders"].is_array()) {
          std::vector<EntityAttributes> attrs;
          readAttrs("paperMultileaderAttrs", attrs);
          attrs.resize(o["paperMultileaders"].size());
          std::size_t i = 0;
          for (const auto& mo : o["paperMultileaders"]) {
            EntityAttributes& attr = attrs[i++];
            if (!mo.is_object())
              continue;
            CadMultileader ml = CadMultileaderFromJson(mo);
            if (ml.pathXyz.size() < 6)
              continue;
            l.paperMultileaders.push_back(std::move(ml));
            l.paperMultileaderAttrs.push_back(std::move(attr));
          }
        }
        if (o.contains("paperTables") && o["paperTables"].is_array())
          for (const auto& to : o["paperTables"])
            if (to.is_object())
              l.paperTables.push_back(CadTableFromJson(to));
        readAttrs("paperTableAttrs", l.paperTableAttrs);
        l.paperTableAttrs.resize(l.paperTables.size());
      }
      st.drawing.paperLayouts.push_back(l);
    }
  }
  {
    int asi = doc.value("activeSpaceIndex", kModelSpaceIndex);
    if (asi < 0 || asi >= static_cast<int>(st.drawing.paperLayouts.size()))
      asi = kModelSpaceIndex;
    st.activeSpaceIndex = asi;
    st.lastPaperLayoutIndex =
        st.drawing.paperLayouts.empty() ? 0 : std::max(0, asi < 0 ? 0 : asi);
  }
  st.drawing.savedPageSetups.clear();
  if (doc.contains("savedPageSetups") && doc["savedPageSetups"].is_array()) {
    for (const auto& o : doc["savedPageSetups"]) {
      if (!o.is_object())
        continue;
      PageSetup ps;
      if (o.contains("name") && o["name"].is_string())
        ps.name = o["name"].get<std::string>();
      ps.presetIdx = o.value("presetIdx", ps.presetIdx);
      ps.portraitWidthIn = o.value("portraitWidthIn", ps.portraitWidthIn);
      ps.portraitHeightIn = o.value("portraitHeightIn", ps.portraitHeightIn);
      ps.landscape = o.value("landscape", ps.landscape);
      ps.fitToPaper = o.value("fitToPaper", ps.fitToPaper);
      ps.scaleModelPerPaperIn = o.value("scaleModelPerPaperIn", ps.scaleModelPerPaperIn);
      ps.plotArea = o.value("plotArea", ps.plotArea);
      ps.offsetXIn = o.value("offsetXIn", ps.offsetXIn);
      ps.offsetYIn = o.value("offsetYIn", ps.offsetYIn);
      ps.centerPlot = o.value("centerPlot", ps.centerPlot);
      ps.plotStyleTablePath = o.value("plotStyleTablePath", ps.plotStyleTablePath);
      st.drawing.savedPageSetups.push_back(ps);
    }
  }
  st.drawing.defaultPlottedTextHeightInches = doc.value("defaultPlottedTextHeightInches", 0.125);
  if (doc.contains("currentLayer") && doc["currentLayer"].is_string())
    st.drawing.currentLayer = doc["currentLayer"].get<std::string>();
  else
    st.drawing.currentLayer = "0";
  // REQ-356: a drawing saved before the current colour existed opens ByLayer, as it was drawn.
  if (doc.contains("currentColor") && doc["currentColor"].is_string() &&
      !doc["currentColor"].get<std::string>().empty())
    st.drawing.currentColor = doc["currentColor"].get<std::string>();
  else
    st.drawing.currentColor = "ByLayer";

  // Named text styles (REQ-044). Read tolerantly: a missing table (older internal document payload) synthesizes "Standard",
  // so existing text — which carries no styleName — renders from its own fields, unchanged.
  const bool hadTextStyles =
      doc.contains("textStyles") && doc["textStyles"].is_array() && !doc["textStyles"].empty();
  st.drawing.textStyles.clear();
  if (hadTextStyles) {
    for (const auto& o : doc["textStyles"]) {
      TextStyle s;
      s.name         = o.value("name", std::string());
      s.fontFamily   = o.value("fontFamily", std::string());
      s.heightInches = o.value("heightInches", 0.125);
      s.widthFactor  = o.value("widthFactor", 1.0);
      s.obliqueDeg   = o.value("obliqueDeg", 0.0);
      if (o.contains("props") && o["props"].is_object()) {
        for (const auto& property : o["props"].items())
          if (property.value().is_string()) s.props[property.key()] = property.value().get<std::string>();
      }
      s.bold         = o.value("bold", false);
      s.italic       = o.value("italic", false);
      if (!s.name.empty()) st.drawing.textStyles.push_back(std::move(s));
    }
  }
  TextStyles::EnsureStandard(st.drawing.textStyles);
  st.drawing.activeTextStyleName = doc.value("activeTextStyleName", std::string(TextStyles::kStandardName));
  if (!TextStyles::Find(st.drawing.textStyles, st.drawing.activeTextStyleName))
    st.drawing.activeTextStyleName = TextStyles::kStandardName;
  // Keep the active style's height and the new-text default height consistent. For an older file (no
  // table) the synthesized "Standard" inherits the file's default so new-text height is unchanged; for a
  // file that carries styles the active style drives the new-text height.
  if (!hadTextStyles) {
    if (TextStyle* standard = TextStyles::Find(st.drawing.textStyles, TextStyles::kStandardName))
      standard->heightInches = std::max<double>(st.drawing.defaultPlottedTextHeightInches, 1.0e-6);
  } else if (const TextStyle* active = TextStyles::Find(st.drawing.textStyles, st.drawing.activeTextStyleName)) {
    st.drawing.defaultPlottedTextHeightInches = std::max<double>(active->heightInches, 1.0e-6);
  }

  // Named surface styles (REQ-070 / ADR-036 (d)). Read tolerantly, every field with a default: a file
  // with no section synthesizes "Standard" and every surface in it — whose styleName is empty —
  // resolves to it, which is REQ-070's "a legacy `internal document payload` loads unchanged".
  st.drawing.surfaceStyles.clear();
  if (doc.contains("surfaceStyles") && doc["surfaceStyles"].is_array()) {
    const auto componentFromJson = [](const json& o, SurfaceComponentStyle* c) {
      if (!o.is_object())
        return;
      c->visible = o.value("visible", c->visible);
      c->color = o.value("color", c->color);
      c->linetype = o.value("linetype", c->linetype);
      c->lineweightMm = o.value("lineweightMm", c->lineweightMm);
    };
    // Each band carries its own colour, so sorting repairs a hand-edited or corrupt table without
    // repainting anything: AssignBand requires strictly ascending bounds, and a descending pair would
    // otherwise put a value in a band that is not its own. Reordering is the honest fix here; drawing
    // from a table known to violate its own precondition is not.
    const auto bandsFromJson = [](const json& a, std::vector<SurfaceBand>* out) {
      out->clear();
      if (!a.is_array())
        return;
      for (const auto& e : a) {
        if (!e.is_object())
          continue;
        SurfaceBand b;
        b.upperBound = e.value("upperBound", 0.0);
        b.color = e.value("color", std::string("ByLayer"));
        out->push_back(std::move(b));
      }
      std::stable_sort(out->begin(), out->end(),
                       [](const SurfaceBand& x, const SurfaceBand& y) {
                         return x.upperBound < y.upperBound;
                       });
    };
    for (const auto& o : doc["surfaceStyles"]) {
      if (!o.is_object())
        continue;
      // Seeded from the built-in default rather than from a value-initialised SurfaceStyle, so a key
      // REQ-072 adds to this object later reads back as the default it was written against instead of
      // as a zero nobody chose. ADR-020 (d)'s additive read, applied forward as well as backward.
      SurfaceStyle s = SurfaceStyles::StandardSurfaceStyle();
      s.name = o.value("name", std::string());
      if (s.name.empty())
        continue;  // an unnamed style cannot be referenced
      componentFromJson(o.value("triangles", json::object()), &s.triangles);
      componentFromJson(o.value("border", json::object()), &s.border);
      componentFromJson(o.value("majorContour", json::object()), &s.majorContour);
      componentFromJson(o.value("minorContour", json::object()), &s.minorContour);
      componentFromJson(o.value("points", json::object()), &s.points);
      s.minorIntervalFt = o.value("minorIntervalFt", s.minorIntervalFt);
      s.majorIntervalFt = o.value("majorIntervalFt", s.majorIntervalFt);
      // REQ-072 analysis. Absent keys leave the seeded defaults alone — banding off — which is what
      // makes a pre-REQ-072 drawing open with its plain display rather than with a zeroed table.
      if (o.contains("analysisMode")) {
        // An unrecognised mode falls back to None rather than becoming an enum value no switch
        // handles: a file written by a later version must degrade to "not banded", not to undefined.
        const int mode = o.value("analysisMode", 0);
        s.analysisMode = mode == 1   ? SurfaceAnalysisMode::Elevation
                         : mode == 2 ? SurfaceAnalysisMode::Slope
                         : mode == 3 ? SurfaceAnalysisMode::Direction
                         : mode == 4 ? SurfaceAnalysisMode::SlopeAngle
                                     : SurfaceAnalysisMode::None;
      }
      s.slopeArrowsOn = o.value("slopeArrowsOn", s.slopeArrowsOn);
      if (o.contains("userContourFt") && o["userContourFt"].is_array())
        s.userContourFt = o["userContourFt"].get<std::vector<double>>();
      s.contourSmoothPasses = o.value("contourSmoothPasses", s.contourSmoothPasses);
      s.contourLabelSpacingFt = o.value("contourLabelSpacingFt", s.contourLabelSpacingFt);
      if (o.contains("bands"))
        bandsFromJson(o["bands"], &s.bands);
      if (o.contains("arrowBands"))
        bandsFromJson(o["arrowBands"], &s.arrowBands);
      st.drawing.surfaceStyles.push_back(std::move(s));
    }
  }
  SurfaceStyles::EnsureStandard(st.drawing.surfaceStyles);

  st.drawing.alignmentStyles.clear();
  if (doc.contains("alignmentStyles") && doc["alignmentStyles"].is_array()) {
    const auto componentFromJson = [](const json& o, SurfaceComponentStyle* c) {
      if (!o.is_object() || c == nullptr) return;
      if (o.contains("visible") && o["visible"].is_boolean()) c->visible = o["visible"].get<bool>();
      if (o.contains("color") && o["color"].is_string()) c->color = o["color"].get<std::string>();
      if (o.contains("linetype") && o["linetype"].is_string()) c->linetype = o["linetype"].get<std::string>();
      if (o.contains("lineweightMm") && o["lineweightMm"].is_number()) c->lineweightMm = o["lineweightMm"].get<float>();
    };
    for (const auto& o : doc["alignmentStyles"]) {
      if (!o.is_object() || !o.contains("name") || !o["name"].is_string()) continue;
      AlignmentStyle s;
      s.name = o["name"].get<std::string>();
      if (o.contains("tangent")) componentFromJson(o["tangent"], &s.tangent);
      if (o.contains("curve")) componentFromJson(o["curve"], &s.curve);
      if (o.contains("spiral")) componentFromJson(o["spiral"], &s.spiral);
      if (o.contains("ticks")) componentFromJson(o["ticks"], &s.ticks);  // REQ-491; a style saved before these read as defaults
      if (o.contains("majorTickLength") && o["majorTickLength"].is_number()) s.majorTickLength = o["majorTickLength"].get<double>();
      if (o.contains("minorTickLength") && o["minorTickLength"].is_number()) s.minorTickLength = o["minorTickLength"].get<double>();
      if (o.contains("tickSide") && o["tickSide"].is_number_integer()) s.tickSide = std::clamp(o["tickSide"].get<int>(), 0, 2);
      if (o.contains("markers")) componentFromJson(o["markers"], &s.markers);
      if (o.contains("markerHalfSize") && o["markerHalfSize"].is_number()) s.markerHalfSize = o["markerHalfSize"].get<double>();
      s.arrows.visible = false;  // a style saved before arrows existed has none (REQ-491)
      if (o.contains("arrows")) componentFromJson(o["arrows"], &s.arrows);
      if (o.contains("arrowLength") && o["arrowLength"].is_number()) s.arrowLength = o["arrowLength"].get<double>();
      if (o.contains("labelsVisible") && o["labelsVisible"].is_boolean()) s.labelsVisible = o["labelsVisible"].get<bool>();
      if (o.contains("checkSet") && o["checkSet"].is_string()) s.checkSetName = o["checkSet"].get<std::string>();
      if (o.contains("codeMarkers") && o["codeMarkers"].is_array()) {
        for (const auto& m : o["codeMarkers"]) {
          if (!m.is_object() || !m.contains("code") || !m["code"].is_string()) continue;
          AlignmentMarkerSpec spec;
          spec.code = m["code"].get<std::string>();
          if (m.contains("shape") && m["shape"].is_number_integer())
            spec.shape = static_cast<AlignmentMarkerShape>(std::clamp(m["shape"].get<int>(), 0, 4));
          if (m.contains("halfSize") && m["halfSize"].is_number()) spec.halfSize = std::max(0.0, m["halfSize"].get<double>());
          if (m.contains("color") && m["color"].is_string()) spec.color = m["color"].get<std::string>();
          s.codeMarkers.push_back(std::move(spec));
        }
      }
      st.drawing.alignmentStyles.push_back(std::move(s));
    }
  }
  AlignmentStyles::EnsureStandard(st.drawing.alignmentStyles);
  st.drawing.alignmentStyleCurrent = AlignmentStyles::kStandardName;  // REQ-491 current style
  if (doc.contains("alignmentStyleCurrent") && doc["alignmentStyleCurrent"].is_string()) {
    const std::string current = doc["alignmentStyleCurrent"].get<std::string>();
    if (AlignmentStyles::Find(st.drawing.alignmentStyles, current) != nullptr) st.drawing.alignmentStyleCurrent = current;
    else log.push_back("ALIGNMENTSTYLE — current style \"" + current + "\" is missing; using Standard.");
  }

  st.drawing.alignmentLabelSets.clear();
  if (doc.contains("alignmentLabelSets") && doc["alignmentLabelSets"].is_array()) {
    for (const auto& o : doc["alignmentLabelSets"]) {
      if (!o.is_object() || !o.contains("name") || !o["name"].is_string()) continue;
      AlignmentLabelSet s;
      s.name = o["name"].get<std::string>();
      if (o.contains("equationsOn") && o["equationsOn"].is_boolean())
        s.equationsOn = o["equationsOn"].get<bool>();
      if (o.contains("geometryPointsOn") && o["geometryPointsOn"].is_boolean())
        s.geometryPointsOn = o["geometryPointsOn"].get<bool>();
      if (o.contains("designSpeedsOn") && o["designSpeedsOn"].is_boolean())
        s.designSpeedsOn = o["designSpeedsOn"].get<bool>();
      if (o.contains("majorStationsOn") && o["majorStationsOn"].is_boolean())
        s.majorStationsOn = o["majorStationsOn"].get<bool>();
      if (o.contains("minorStationsOn") && o["minorStationsOn"].is_boolean())
        s.minorStationsOn = o["minorStationsOn"].get<bool>();
      if (o.contains("majorInterval") && o["majorInterval"].is_number())
        s.majorInterval = o["majorInterval"].get<double>();
      if (o.contains("minorInterval") && o["minorInterval"].is_number())
        s.minorInterval = o["minorInterval"].get<double>();
      if (o.contains("styles") && o["styles"].is_object()) {  // REQ-492.5
        const json& styles = o["styles"];
        const std::array<std::pair<const char*, std::string*>, 6> items{{
            {"major", &s.majorStyle},       {"geometry", &s.geometryStyle}, {"speeds", &s.speedStyle},
            {"equations", &s.equationStyle}, {"segments", &s.segmentStyle},  {"offsets", &s.offsetStyle}}};
        for (const auto& [key, field] : items)
          if (styles.contains(key) && styles[key].is_string()) *field = styles[key].get<std::string>();
      }
      if (o.contains("geometryCodes") && o["geometryCodes"].is_array())
        for (const auto& c : o["geometryCodes"])
          if (c.is_string()) s.geometryCodes.push_back(c.get<std::string>());
      if (o.contains("geometryItems") && o["geometryItems"].is_array()) {
        for (const auto& it : o["geometryItems"]) {
          if (!it.is_object()) continue;
          AlignmentGeometryLabelItem item;
          if (it.contains("style") && it["style"].is_string()) item.style = it["style"].get<std::string>();
          if (it.contains("codes") && it["codes"].is_array())
            for (const auto& c : it["codes"])
              if (c.is_string()) item.codes.push_back(c.get<std::string>());
          s.extraGeometryItems.push_back(std::move(item));
        }
      }
      s.profileGeometryPointsOn = o.value("profileGeometryPointsOn", false);
      s.superelevationPointsOn = o.value("superelevationPointsOn", false);
      st.drawing.alignmentLabelSets.push_back(std::move(s));
    }
  }
  AlignmentLabelSets::EnsureStandard(st.drawing.alignmentLabelSets);

  st.drawing.alignmentLabelStyles.clear();  // REQ-492.5
  if (doc.contains("alignmentLabelStyles") && doc["alignmentLabelStyles"].is_array()) {
    for (const auto& o : doc["alignmentLabelStyles"]) {
      if (!o.is_object() || !o.contains("name") || !o["name"].is_string()) continue;
      AlignmentLabelStyle s;
      s.name = o["name"].get<std::string>();
      if (o.contains("textStyle") && o["textStyle"].is_string()) s.textStyle = o["textStyle"].get<std::string>();
      if (o.contains("heightInches") && o["heightInches"].is_number()) s.heightInches = o["heightInches"].get<double>();
      if (o.contains("color") && o["color"].is_string()) s.color = o["color"].get<std::string>();
      if (!(s.heightInches > 0.0) || !std::isfinite(s.heightInches)) s.heightInches = AlignmentLabelStyle{}.heightInches;
      if (o.contains("precision") && o["precision"].is_number_integer()) s.precision = std::clamp(o["precision"].get<int>(), -1, 8);
      if (o.contains("prefix") && o["prefix"].is_string()) s.prefix = o["prefix"].get<std::string>();
      if (o.contains("suffix") && o["suffix"].is_string()) s.suffix = o["suffix"].get<std::string>();
      s.viewOriented = o.value("viewOriented", false);
      st.drawing.alignmentLabelStyles.push_back(std::move(s));
    }
  }
  AlignmentLabelStyles::EnsureStandard(st.drawing.alignmentLabelStyles);
  for (AlignmentLabelSet& set : st.drawing.alignmentLabelSets) {  // REQ-492.5: a label set's styles must exist
    for (std::string* ref : AlignmentLabelStyles::References(set)) {
      if (AlignmentLabelStyles::Find(st.drawing.alignmentLabelStyles, *ref) != nullptr) continue;
      log.push_back("ALIGNMENTLABELSET — label set \"" + set.name + "\" references missing label style \"" + *ref +
                    "\"; using Standard.");
      *ref = AlignmentLabelStyles::kStandardName;
    }
  }

  st.drawing.alignmentCheckSets.clear();  // REQ-502
  if (doc.contains("alignmentCheckSets") && doc["alignmentCheckSets"].is_array()) {
    for (const auto& o : doc["alignmentCheckSets"]) {
      alignment::AlignmentCheckSet s;
      if (CheckSetFromJson(o, &s)) st.drawing.alignmentCheckSets.push_back(std::move(s));
    }
  }

  // Dimension style (issue #99). Missing section -> default.
  {
    // Architectural and Engineering once multiplied a scaled length by 12, taking it for feet. AutoCAD takes it for
    // inches, and so do they now: an older style gets that 12 in its own settings, so its dimensions read the same.
    const bool feetInchesFromFeet = !doc.contains("dimensionFeetInchesFrom");
    const auto upgradeFeetInches = [&](DimensionStyle& s) {
      if (!feetInchesFromFeet)
        return;
      const auto multiply = [&](const char* key, double fallback, double by) {
        const double value = StyleNumber(s.props, key, fallback) * by;
        if (value == 0.0)
          return;
        char text[32];
        const auto end = std::to_chars(text, text + sizeof(text), value);
        s.props[key].assign(text, end.ptr);
      };
      const std::string altFormat = StyleFlag(s.props, "altEnabled") ? StyleProperty(s.props, "altFormat", "Decimal") : "";
      const bool altInches = altFormat == "Architectural" || altFormat == "Engineering";
      const bool inches = DimensionStyles::IsFeetInches(s.unitFormat);
      if (inches) {
        s.unitScale *= 12.0;
        multiply("roundOff", 0.0, 12.0);
        if (StyleProperty(s.props, "tolMethod") == "Limits") {  // added to the scaled length
          multiply("tolUpper", 0.0, 12.0);
          multiply("tolLower", 0.0, 12.0);
        }
      }
      if (altInches)
        multiply("altRound", 0.0, 12.0);
      if (!altFormat.empty() && altInches != inches)  // the multiplier applies to the primary's scaled length
        multiply("altMultiplier", 25.4, altInches ? 12.0 : 1.0 / 12.0);
    };
    DimensionStyle ds = DimensionStyles::Default();
    if (doc.contains("dimensionStyle") && doc["dimensionStyle"].is_object()) {
      const auto& o = doc["dimensionStyle"];
      ds.name = o.value("name", ds.name);
      ds.textSizeInches = o.value("textSizeInches", ds.textSizeInches);
      ds.textFont = o.value("textFont", ds.textFont);
      ds.textColor = o.value("textColor", ds.textColor);
      ds.textAlign = static_cast<DimTextAlign>(o.value("textAlign", static_cast<int>(ds.textAlign)));
      ds.dimLineColor = o.value("dimLineColor", ds.dimLineColor);
      ds.dimLineType = o.value("dimLineType", ds.dimLineType);
      ds.extLineColor = o.value("extLineColor", ds.extLineColor);
      ds.extLineType = o.value("extLineType", ds.extLineType);
      ds.arrowSizeInches = o.value("arrowSizeInches", ds.arrowSizeInches);
      ds.arrowType = static_cast<DimArrowType>(o.value("arrowType", static_cast<int>(ds.arrowType)));
      ds.arrowColor = o.value("arrowColor", ds.arrowColor);
      ds.unitFormat = static_cast<DimUnitFormat>(o.value("unitFormat", static_cast<int>(ds.unitFormat)));
      ds.unitPrecision = o.value("unitPrecision", ds.unitPrecision);
      ds.unitScale = o.value("unitScale", ds.unitScale);
      ds.unitSuffix = o.value("unitSuffix", ds.unitSuffix);
      if (o.contains("props") && o["props"].is_object()) {
        for (const auto& property : o["props"].items())
          if (property.value().is_string()) ds.props[property.key()] = property.value().get<std::string>();
      }
    }
    upgradeFeetInches(ds);
    st.drawing.dimensionStyles.clear();
    if (doc.contains("dimensionStyles") && doc["dimensionStyles"].is_array()) {
      for (const auto& o : doc["dimensionStyles"]) {
        if (!o.is_object()) continue;
        DimensionStyle style = DimensionStyles::Default();
        style.name = o.value("name", style.name);
        style.textSizeInches = o.value("textSizeInches", style.textSizeInches);
        style.textFont = o.value("textFont", style.textFont);
        style.textColor = o.value("textColor", style.textColor);
        style.textAlign = static_cast<DimTextAlign>(o.value("textAlign", static_cast<int>(style.textAlign)));
        style.dimLineColor = o.value("dimLineColor", style.dimLineColor);
        style.dimLineType = o.value("dimLineType", style.dimLineType);
        style.extLineColor = o.value("extLineColor", style.extLineColor);
        style.extLineType = o.value("extLineType", style.extLineType);
        style.arrowSizeInches = o.value("arrowSizeInches", style.arrowSizeInches);
        style.arrowType = static_cast<DimArrowType>(o.value("arrowType", static_cast<int>(style.arrowType)));
        style.arrowColor = o.value("arrowColor", style.arrowColor);
        style.unitFormat = static_cast<DimUnitFormat>(o.value("unitFormat", static_cast<int>(style.unitFormat)));
        style.unitPrecision = o.value("unitPrecision", style.unitPrecision);
        style.unitScale = o.value("unitScale", style.unitScale);
        style.unitSuffix = o.value("unitSuffix", style.unitSuffix);
      if (o.contains("props") && o["props"].is_object()) {
        for (const auto& property : o["props"].items())
          if (property.value().is_string()) style.props[property.key()] = property.value().get<std::string>();
      }
        upgradeFeetInches(style);
        if (std::none_of(st.drawing.dimensionStyles.begin(), st.drawing.dimensionStyles.end(), [&](const DimensionStyle& existing) {
              return existing.name == style.name;
            })) st.drawing.dimensionStyles.push_back(std::move(style));
      }
    }
    if (st.drawing.dimensionStyles.empty()) st.drawing.dimensionStyles.push_back(ds);
    if (const DimensionStyle* active = DimensionStyles::Find(st.drawing.dimensionStyles, ds.name)) ds = *active;
    st.drawing.activeDimensionStyle = ds;
    st.dimStyleDraft = ds;
  }

  {
    MultileaderStyle ms = MultileaderStyles::Default();
    if (doc.contains("multileaderStyle") && doc["multileaderStyle"].is_object()) {
      const auto& o = doc["multileaderStyle"];
      ms.name = o.value("name", ms.name);
      ms.textSizeInches = o.value("textSizeInches", ms.textSizeInches);
      ms.textFont = o.value("textFont", ms.textFont);
      ms.arrowSizeInches = o.value("arrowSizeInches", ms.arrowSizeInches);
      ms.landingGapInches = o.value("landingGapInches", ms.landingGapInches);
      ms.annotativeDefault = o.value("annotativeDefault", false);
      if (o.contains("props") && o["props"].is_object()) {
        for (const auto& property : o["props"].items())
          if (property.value().is_string()) ms.props[property.key()] = property.value().get<std::string>();
      }
    }
    st.drawing.activeMultileaderStyle = ms;
    st.mleaderStyleDraft = ms;
    st.drawing.multileaderStyles.clear();
    if (doc.contains("multileaderStyles") && doc["multileaderStyles"].is_array()) {
      for (const auto& o : doc["multileaderStyles"]) {
        if (!o.is_object()) continue;
        MultileaderStyle style = MultileaderStyles::Default();
        style.name = o.value("name", style.name);
        if (style.name.empty()) continue;
        style.textSizeInches = o.value("textSizeInches", style.textSizeInches);
        style.textFont = o.value("textFont", style.textFont);
        style.arrowSizeInches = o.value("arrowSizeInches", style.arrowSizeInches);
        style.landingGapInches = o.value("landingGapInches", style.landingGapInches);
        style.annotativeDefault = o.value("annotativeDefault", style.annotativeDefault);
      if (o.contains("props") && o["props"].is_object()) {
        for (const auto& property : o["props"].items())
          if (property.value().is_string()) style.props[property.key()] = property.value().get<std::string>();
      }
        if (MultileaderStyles::Find(st.drawing.multileaderStyles, style.name) == nullptr)
          st.drawing.multileaderStyles.push_back(std::move(style));
      }
    }
    if (st.drawing.multileaderStyles.empty()) st.drawing.multileaderStyles.push_back(ms);
    if (MultileaderStyles::Find(st.drawing.multileaderStyles, ms.name) == nullptr)
      st.drawing.multileaderStyles.push_back(ms);
    else if (const MultileaderStyle* active = MultileaderStyles::Find(st.drawing.multileaderStyles, ms.name))
      ms = *active;
    st.drawing.activeMultileaderStyle = ms;
    st.mleaderStyleDraft = ms;
  }
  st.drawing.tableStyles.clear();
  if (doc.contains("tableStyles") && doc["tableStyles"].is_array()) {
    for (const auto& o : doc["tableStyles"]) {
      if (!o.is_object()) continue;
      CadTableStyle style;
      style.name = o.value("name", std::string());
      if (style.name.empty()) continue;
      style.point = o.value("point", false);
      style.headerRow = o.value("headerRow", true);
      style.textHeightInches = o.value("textHeightInches", style.textHeightInches);
      style.columnWidthInches = o.value("columnWidthInches", style.columnWidthInches);
      style.rowHeightInches = o.value("rowHeightInches", style.rowHeightInches);
      style.columnHeaders = o.value("columnHeaders", style.columnHeaders);
      style.columnExpressions = o.value("columnExpressions", style.columnExpressions);
      style.columnWidths = o.value("columnWidths", style.columnWidths);
      if (o.contains("props") && o["props"].is_object()) {
        for (const auto& property : o["props"].items())
          if (property.value().is_string()) style.props[property.key()] = property.value().get<std::string>();
      }
      style.title = o.value("title", style.title);
      style.civilStyleName = o.value("civilStyleName", style.civilStyleName);
      style.textStyleName = o.value("textStyleName", style.textStyleName);
      style.headerTextStyleName = o.value("headerTextStyleName", style.headerTextStyleName);
      style.titleTextStyleName = o.value("titleTextStyleName", style.titleTextStyleName);
      style.headerTextHeightInches = o.value("headerTextHeightInches", style.headerTextHeightInches);
      style.titleTextHeightInches = o.value("titleTextHeightInches", style.titleTextHeightInches);
      style.dataTextColor = o.value("dataTextColor", style.dataTextColor);
      style.headerTextColor = o.value("headerTextColor", style.headerTextColor);
      style.titleTextColor = o.value("titleTextColor", style.titleTextColor);
      style.gridLineColor = o.value("gridLineColor", style.gridLineColor);
      style.borderColor = o.value("borderColor", style.borderColor);
      if (o.contains("pointColumns") && o["pointColumns"].is_array()) {
        for (const auto& column : o["pointColumns"]) {
          const int value = column.get<int>();
          if (value >= 0 && value <= static_cast<int>(CadPointTableColumn::Description))
            style.pointColumns.push_back(static_cast<CadPointTableColumn>(value));
        }
      }
      if (std::none_of(st.drawing.tableStyles.begin(), st.drawing.tableStyles.end(), [&](const CadTableStyle& existing) {
            return existing.name == style.name;
          })) st.drawing.tableStyles.push_back(std::move(style));
    }
  }
  if (st.drawing.tableStyles.empty()) st.drawing.tableStyles = CadTableBuiltinStyles();

  st.drawing.userLinesFlat.clear();
  for (const auto& v : doc["lineVerts"])
    st.drawing.userLinesFlat.push_back(v.get<double>());
  st.drawing.userLineAttrs.clear();
  for (const auto& o : doc["lineAttrs"])
    st.drawing.userLineAttrs.push_back(EntityAttributesFromJson(o));

  // "circles" is cx,cy,r on disk; "circlesZ" is the additive per-circle Z (absent → all flat,
  // which is exactly how every pre-3D drawing loads).
  st.drawing.userCirclesCxCyZR.clear();
  {
    const auto& cxyr = doc["circles"];
    const bool hasZ = doc.contains("circlesZ");
    const auto& cz = hasZ ? doc["circlesZ"] : cxyr;  // cz unread unless hasZ
    size_t ci = 0;
    for (size_t i = 0; i + 2 < cxyr.size(); i += 3, ++ci) {
      st.drawing.pushCircle(CadCircleRecord{cxyr[i + 0].get<double>(), cxyr[i + 1].get<double>(),
                                            hasZ && ci < cz.size() ? cz[ci].get<double>() : 0.0, cxyr[i + 2].get<double>()});
    }
  }
  // The plane normals (REQ-312), from the additive "circlesN" written beside "circles". Absent
  // means every circle is flat, which is exactly how a drawing written before that key existed
  // loads — as the world-XY circles it has always been.
  //
  // CLEARED first, not merely resized. `EnsureCircleNormals` only grows or truncates, so loading a
  // second document over a first would have kept the first document's normals for every index the
  // new one also has. Invisible while every normal in every file was +Z; a real cross-document leak
  // the moment one is not.
  st.drawing.userCircleNormals.clear();
  if (doc.contains("circlesN") && doc["circlesN"].is_array())
    for (const auto& v : doc["circlesN"])
      st.drawing.userCircleNormals.push_back(v.get<double>());
  // Short, long or absent, the side-car ends up matching the circle count, so `docinvariants`
  // cannot fire on a freshly loaded document (REQ-204).
  EnsureCircleNormals(st.drawing.userCircleNormals, st.drawing.circleCount());
  st.drawing.userCircleAttrs.clear();
  for (const auto& o : doc["circleAttrs"])
    st.drawing.userCircleAttrs.push_back(EntityAttributesFromJson(o));

  st.drawing.userArcs.clear();
  for (const auto& o : doc["arcs"])
    st.drawing.userArcs.push_back(CadArcFromJson(o));
  st.drawing.userArcAttrs.clear();
  for (const auto& o : doc["arcAttrs"])
    st.drawing.userArcAttrs.push_back(EntityAttributesFromJson(o));

  st.drawing.userEllipses.clear();
  for (const auto& o : doc["ellipses"])
    st.drawing.userEllipses.push_back(CadEllipseFromJson(o));
  st.drawing.userEllAttrs.clear();
  for (const auto& o : doc["ellAttrs"])
    st.drawing.userEllAttrs.push_back(EntityAttributesFromJson(o));

  st.drawing.userPolylineOffsets.clear();
  for (const auto& v : doc["polylineOffsets"])
    st.drawing.userPolylineOffsets.push_back(v.get<int>());
  st.drawing.userPolylineVerts.clear();
  for (const auto& v : doc["polylineVerts"])
    st.drawing.userPolylineVerts.push_back(v.get<double>());
  // REQ-316 / ADR-047: additive, guarded (no kGsFormatVersion bump) — a pre-ADR-047 file has no
  // "polylineVertsBulge" key and loads with the array left EMPTY, which every reader treats as
  // "all segments straight". Kept empty (not zero-filled) so a straight drawing re-saves identically.
  st.drawing.userPolylineVertsBulge.clear();
  if (doc.contains("polylineVertsBulge"))
    for (const auto& v : doc["polylineVertsBulge"])
      st.drawing.userPolylineVertsBulge.push_back(v.get<double>());
  if (!st.drawing.userPolylineVertsBulge.empty())
    SyncPolylineBulge(st.drawing.userPolylineVertsBulge, st.drawing.userPolylineVerts.size());
  // REQ-325 / ADR-053, same guarded shape: a file without the key loads with the array EMPTY, which
  // every reader treats as "every segment flat" (GitHub #521).
  st.drawing.userPolylineVertsNormal.clear();
  if (doc.contains("polylineVertsNormal"))
    for (const auto& v : doc["polylineVertsNormal"])
      st.drawing.userPolylineVertsNormal.push_back(v.get<double>());
  if (!st.drawing.userPolylineVertsNormal.empty())
    SyncPolylineNormal(st.drawing.userPolylineVertsNormal, st.drawing.userPolylineVerts.size());
  st.drawing.userPolylineClosed.clear();
  for (const auto& v : doc["polylineClosed"])
    st.drawing.userPolylineClosed.push_back(static_cast<uint8_t>(std::clamp(v.get<int>(), 0, 1)));
  st.drawing.userPolylineAttrs.clear();
  for (const auto& o : doc["polylineAttrs"])
    st.drawing.userPolylineAttrs.push_back(EntityAttributesFromJson(o));

  // Feature lines (REQ-087). Every key is guarded, unlike the polyline block above, because these
  // arrays are NEW: a drawing written before REQ-087 has none of them and `doc["..."]` on a missing
  // key would throw rather than yield an empty surface.
  st.drawing.featureLineOffsets.clear();
  st.drawing.featureLineVerts.clear();
  st.drawing.featureLineClosed.clear();
  st.drawing.featureLineElevPt.clear();
  st.drawing.featureLineInfo.clear();
  st.drawing.gradingPresets.clear();
  st.drawing.featureLineAttrs.clear();
  if (doc.contains("featureLineOffsets") && doc["featureLineOffsets"].is_array())
    for (const auto& v : doc["featureLineOffsets"])
      st.drawing.featureLineOffsets.push_back(v.get<int>());
  if (doc.contains("featureLineVerts") && doc["featureLineVerts"].is_array())
    for (const auto& v : doc["featureLineVerts"])
      st.drawing.featureLineVerts.push_back(v.get<double>());
  if (doc.contains("featureLineClosed") && doc["featureLineClosed"].is_array())
    for (const auto& v : doc["featureLineClosed"])
      st.drawing.featureLineClosed.push_back(static_cast<uint8_t>(std::clamp(v.get<int>(), 0, 1)));
  if (doc.contains("featureLineElevPt") && doc["featureLineElevPt"].is_array())
    for (const auto& v : doc["featureLineElevPt"])
      st.drawing.featureLineElevPt.push_back(static_cast<uint8_t>(std::clamp(v.get<int>(), 0, 1)));
  if (doc.contains("featureLineInfo") && doc["featureLineInfo"].is_array())
    for (const auto& o : doc["featureLineInfo"]) {
      CadFeatureLineInfo i;
      if (o.is_object()) {
        i.name = o.value("name", std::string());
        i.description = o.value("description", std::string());
        const size_t lineIndex = st.drawing.featureLineInfo.size();
        size_t vertexCount = 0;
        if (lineIndex + 1 < st.drawing.featureLineOffsets.size()) {
          const int first = st.drawing.featureLineOffsets[lineIndex];
          const int end = st.drawing.featureLineOffsets[lineIndex + 1];
          if (first >= 0 && end >= first && static_cast<size_t>(end) <= st.drawing.featureLineVerts.size() / 3)
            vertexCount = static_cast<size_t>(end - first);
        }
        const auto bulges = o.find("segmentBulges");
        if (bulges != o.end() && bulges->is_array() && bulges->size() == vertexCount) {
          for (const auto& value : *bulges) {
            const double b = value.is_number() ? value.get<double>() : 0.0;
            i.segmentBulges.push_back(std::isfinite(b) ? b : 0.0);
          }
        }
        i.relativeSurfaceHandle = o.value("relativeSurfaceHandle", std::uint64_t{0});
        i.relativeSurfaceName = o.value("relativeSurfaceName", std::string());
        const auto elevations = o.find("relativeElevations");
        if (elevations != o.end() && elevations->is_array() && elevations->size() == vertexCount) {
          for (const auto& value : *elevations) {
            const bool ok = value.is_number() && std::isfinite(value.get<double>());
            i.relativeElevations.push_back(ok ? std::optional(value.get<double>()) : std::nullopt);
          }
        }
        const auto link = o.find("alignmentLink");  // REQ-498.2; a line saved before links read as ordinary
        if (link != o.end() && link->is_object()) {
          i.sourceAlignmentId = link->value("alignmentId", std::uint64_t{0});
          i.sampleInterval = link->value("interval", 10.0);
          i.chordTolerance = link->value("tolerance", 0.01);
          i.hasSurface = link->value("hasSurface", false);
          i.surfaceName = link->value("surface", std::string());
          i.constantZ = link->value("z", 0.0);
          if (!(i.sampleInterval >= 0.0) || !(i.chordTolerance > 0.0)) i.sourceAlignmentId = 0;
        }
        // Issue #997. A definition without a usable baseline or slope is dropped, leaving an
        // ordinary feature line, rather than one that can never be rebuilt.
        const auto g = o.find("grading");
        if (g != o.end() && g->is_object()) {
          CadGradingDefinition d;
          d.baselineId = g->value("baselineId", std::uint64_t{0});
          d.surfaceId = g->value("surfaceId", std::uint64_t{0});
          d.cutRun = g->value("cutRun", 0.0);
          d.fillRun = g->value("fillRun", 0.0);
          d.sideLeft = g->value("sideLeft", true);
          const int target = g->value("target", 0);
          const bool validTarget = target >= 0 && target <= 3;
          if (validTarget) d.target = static_cast<CadGradingDefinition::Target>(target);
          d.targetValue = g->value("targetValue", 0.0);
          d.distanceGradePercent = g->value("distanceGradePercent", 0.0);
          if (d.baselineId != 0 && std::isfinite(d.cutRun) && d.cutRun > 0.0 &&
              std::isfinite(d.fillRun) && d.fillRun > 0.0 &&
              validTarget && std::isfinite(d.targetValue) && std::isfinite(d.distanceGradePercent) &&
              (d.target != CadGradingDefinition::Target::Distance || d.targetValue > 0.0))
            i.grading = d;
        }
      }
      st.drawing.featureLineInfo.push_back(std::move(i));
    }
  if (doc.contains("gradingPresets") && doc["gradingPresets"].is_array())
    for (const auto& o : doc["gradingPresets"]) {
      CadGradingPreset p;
      p.name = o.at("name").get<std::string>();
      p.targetSurfaceId = o.at("targetSurfaceId").get<std::uint64_t>();
      p.cutRun = o.at("cutRun").get<double>();
      p.fillRun = o.at("fillRun").get<double>();
      p.sideLeft = o.at("sideLeft").get<bool>();
      p.target = static_cast<CadGradingDefinition::Target>(o.at("target").get<int>());
      p.targetValue = o.at("targetValue").get<double>();
      p.distanceGradePercent = o.at("distanceGradePercent").get<double>();
      st.drawing.gradingPresets.push_back(std::move(p));
    }
  if (doc.contains("featureLineAttrs") && doc["featureLineAttrs"].is_array())
    for (const auto& o : doc["featureLineAttrs"])
      st.drawing.featureLineAttrs.push_back(EntityAttributesFromJson(o));

  st.drawing.cadAnnotations.clear();
  for (const auto& o : doc["annotations"])
    st.drawing.cadAnnotations.push_back(CadAnnotationFromJson(o));
  st.drawing.cadAnnotationAttrs.clear();
  for (const auto& o : doc["annotationAttrs"])
    st.drawing.cadAnnotationAttrs.push_back(EntityAttributesFromJson(o));

  st.drawing.cadTables.clear();
  st.drawing.cadTableAttrs.clear();
  if (doc.contains("tables") && doc["tables"].is_array()) {
    for (const auto& o : doc["tables"])
      st.drawing.cadTables.push_back(CadTableFromJson(o));
  }
  if (doc.contains("tableAttrs") && doc["tableAttrs"].is_array()) {
    for (const auto& o : doc["tableAttrs"])
      st.drawing.cadTableAttrs.push_back(EntityAttributesFromJson(o));
  }
  st.drawing.cadTableAttrs.resize(st.drawing.cadTables.size());
  MigrateLegacyAnnotationTables(st);
  CadTableSyncSurveyPointTables(st.drawing.cadTables, st.drawing.tableStyles, st.drawing.modelUnitsPerPlottedInch);

  // Position Markers (REQ-359 item 3). Missing / garbage entries are skipped, never a crash.
  st.drawing.cadPositionMarkers.clear();
  st.drawing.cadPositionMarkerAttrs.clear();
  if (doc.contains("positionMarkers") && doc["positionMarkers"].is_array()) {
    for (const auto& o : doc["positionMarkers"]) {
      if (!o.is_object())
        continue;
      CadPositionMarker m;
      m.x = o.value("x", 0.0);
      m.y = o.value("y", 0.0);
      m.z = o.value("z", 0.0);
      m.latitudeDeg = o.value("lat", 0.0);
      m.longitudeDeg = o.value("lon", 0.0);
      if (o.contains("label") && o["label"].is_object())
        m.label = CadAnnotationFromJson(o["label"]);
      m.label.kind = CadAnnotation::Kind::Mtext;
      st.drawing.cadPositionMarkers.push_back(std::move(m));
    }
  }
  if (doc.contains("positionMarkerAttrs") && doc["positionMarkerAttrs"].is_array()) {
    for (const auto& o : doc["positionMarkerAttrs"])
      st.drawing.cadPositionMarkerAttrs.push_back(EntityAttributesFromJson(o));
  }
  st.drawing.cadPositionMarkerAttrs.resize(st.drawing.cadPositionMarkers.size());

  st.drawing.cadMultileaders.clear();
  st.drawing.cadMultileaderAttrs.clear();
  if (doc.contains("multileaders") && doc["multileaders"].is_array()) {
    for (const auto& o : doc["multileaders"]) {
      if (!o.is_object())
        continue;
      CadMultileader ml = CadMultileaderFromJson(o);
      if (ml.pathXyz.size() >= 6)
        st.drawing.cadMultileaders.push_back(std::move(ml));
    }
  }
  if (doc.contains("multileaderAttrs") && doc["multileaderAttrs"].is_array()) {
    for (const auto& o : doc["multileaderAttrs"])
      st.drawing.cadMultileaderAttrs.push_back(EntityAttributesFromJson(o));
  }
  st.drawing.cadMultileaderAttrs.resize(st.drawing.cadMultileaders.size());

  st.drawing.cadSplines.clear();
  st.drawing.cadSplineAttrs.clear();
  if (doc.contains("splines") && doc["splines"].is_array()) {
    const json* attrs = doc.contains("splineAttrs") && doc["splineAttrs"].is_array()
                            ? &doc["splineAttrs"] : nullptr;
    size_t splineIndex = 0;
    for (const auto& o : doc["splines"]) {
      const size_t attrIndex = splineIndex++;
      if (!o.is_object())
        continue;
      CadSpline s = CadSplineFromJson(o);
      if (spline::Validate(s).empty()) {
        st.drawing.cadSplines.push_back(std::move(s));
        st.drawing.cadSplineAttrs.push_back(attrs != nullptr && attrIndex < attrs->size() && (*attrs)[attrIndex].is_object()
                                        ? EntityAttributesFromJson((*attrs)[attrIndex])
                                        : EntityAttributes{});
      }
    }
  }
  st.drawing.cadSplineAttrs.resize(st.drawing.cadSplines.size());

  st.drawing.cadPoints.clear();
  st.drawing.cadPointAttrs.clear();
  if (doc.contains("cadPoints") && doc["cadPoints"].is_array()) {
    const json* attrs = doc.contains("cadPointAttrs") && doc["cadPointAttrs"].is_array()
                            ? &doc["cadPointAttrs"] : nullptr;
    size_t i = 0;
    for (const auto& p : doc["cadPoints"]) {
      const size_t attrIndex = i++;
      if (!p.is_array() || p.size() != 3 || !p[0].is_number() || !p[1].is_number() || !p[2].is_number())
        continue;
      st.drawing.cadPoints.push_back(CadPoint{p[0].get<double>(), p[1].get<double>(), p[2].get<double>()});
      st.drawing.cadPointAttrs.push_back(attrs != nullptr && attrIndex < attrs->size() && (*attrs)[attrIndex].is_object()
                                     ? EntityAttributesFromJson((*attrs)[attrIndex])
                                     : EntityAttributes{});
    }
  }
  st.drawing.cadPointAttrs.resize(st.drawing.cadPoints.size());
  st.drawing.pdMode = doc.value("pdMode", 0);
  st.drawing.pdSize = doc.value("pdSize", 0.0);

  st.drawing.drawingInsUnits = doc.value("drawingInsUnits", st.drawing.drawingInsUnits);
  st.drawing.blockDefs.clear();
  st.drawing.cadBlockRefs.clear();
  st.drawing.cadBlockRefAttrs.clear();
  if (doc.contains("blockDefs") && doc["blockDefs"].is_array()) {
    for (const auto& o : doc["blockDefs"])
      st.drawing.blockDefs.push_back(CadBlockDefFromJson(o));
  }
  if (doc.contains("blockRefs") && doc["blockRefs"].is_array()) {
    for (const auto& o : doc["blockRefs"])
      st.drawing.cadBlockRefs.push_back(CadBlockRefFromJson(o));
  }
  if (doc.contains("blockRefAttrs") && doc["blockRefAttrs"].is_array()) {
    for (const auto& o : doc["blockRefAttrs"])
      st.drawing.cadBlockRefAttrs.push_back(EntityAttributesFromJson(o));
  }
  st.drawing.cadBlockRefAttrs.resize(st.drawing.cadBlockRefs.size());
  if (doc.contains("blockFavorites") && doc["blockFavorites"].is_array())
    st.blockFavorites = doc["blockFavorites"].get<std::vector<std::string>>();
  if (doc.contains("blockRecent") && doc["blockRecent"].is_array())
    st.blockRecent = doc["blockRecent"].get<std::vector<std::string>>();

  // Imported meshes (REQ-063). Guarded with contains(), so a pre-REQ-063 drawing simply has none —
  // the "legacy internal document payload loads unchanged" acceptance condition.
  //
  // Every mesh is VALIDATED before it is stored. A malformed or truncated file must be refused with
  // a specific reason rather than partly loaded (REQ-201): an index that overruns the vertex array
  // would otherwise reach the GPU, where it is an out-of-bounds read rather than an error message.
  st.drawing.cadMeshes.clear();
  st.drawing.cadMeshAttrs.clear();
  if (doc.contains("meshes") && doc["meshes"].is_array()) {
    int meshIdx = 0;
    for (const auto& el : doc["meshes"]) {
      ++meshIdx;
      if (!el.is_object())
        continue;
      auto m = std::make_shared<CadMesh>();
      if (el.contains("verts"))
        m->vertsXyz = el["verts"].get<std::vector<float>>();
      if (el.contains("normals"))
        m->normalsXyz = el["normals"].get<std::vector<float>>();
      if (el.contains("indices"))
        m->indices = el["indices"].get<std::vector<std::uint32_t>>();
      if (el.contains("source"))
        m->sourceName = el["source"].get<std::string>();
      std::vector<std::pair<int, int>> partRanges;
      if (el.contains("parts") && el["parts"].is_array()) {
        for (const auto& jp : el["parts"]) {
          CadMeshPart p;
          if (jp.contains("name"))
            p.name = jp["name"].get<std::string>();
          if (jp.contains("begin"))
            p.indexBegin = jp["begin"].get<int>();
          if (jp.contains("count"))
            p.indexCount = jp["count"].get<int>();
          if (jp.contains("rgb") && jp["rgb"].is_array() && jp["rgb"].size() == 3) {
            p.r = jp["rgb"][0].get<float>();
            p.g = jp["rgb"][1].get<float>();
            p.b = jp["rgb"][2].get<float>();
          }
          partRanges.emplace_back(p.indexBegin, p.indexCount);
          m->parts.push_back(std::move(p));
        }
      }
      const meshgeom::MeshProblem problem =
          meshgeom::ValidateMesh(m->vertsXyz, m->normalsXyz, m->indices, partRanges);
      if (problem != meshgeom::MeshProblem::Ok) {
        log.push_back(std::string("Mesh ") + std::to_string(meshIdx) + " skipped — " +
                      meshgeom::MeshProblemText(problem) + ".");
        continue;
      }
      if (m->normalsXyz.empty() && !m->indices.empty())
        meshgeom::ComputeVertexNormals(m->vertsXyz, m->indices, &m->normalsXyz);
      // One part covering everything, so a mesh saved without parts still draws.
      if (m->parts.empty() && !m->indices.empty()) {
        CadMeshPart p;
        p.indexBegin = 0;
        p.indexCount = static_cast<int>(m->indices.size());
        m->parts.push_back(std::move(p));
      }
      st.drawing.cadMeshes.push_back(std::move(m));
    }
  }
  if (doc.contains("meshAttrs") && doc["meshAttrs"].is_array())
    for (const auto& o : doc["meshAttrs"])
      st.drawing.cadMeshAttrs.push_back(EntityAttributesFromJson(o));
  st.drawing.cadMeshAttrs.resize(st.drawing.cadMeshes.size());  // keep the parallel arrays length-locked

  // Point clouds (REQ-171 / ADR-042). Guarded with contains(), so a pre-REQ-171 drawing simply has
  // none — the "legacy internal document payload loads unchanged" acceptance condition, same as meshes above.
  //
  // A cloud whose points array is not a multiple of 3, or whose parallel colour/intensity array
  // does not match the point count, is refused (REQ-201) rather than loaded with a silently
  // truncated or misaligned channel.
  st.drawing.cadPointClouds.clear();
  st.drawing.cadPointCloudAttrs.clear();
  // Which saved cloud each loaded one is, so `pointCloudAttrs` (a parallel array) stays aligned
  // when a malformed cloud is skipped.
  std::vector<size_t> loadedCloudSources;
  if (doc.contains("pointClouds") && doc["pointClouds"].is_array()) {
    int cloudIdx = 0;
    for (const auto& el : doc["pointClouds"]) {
      ++cloudIdx;
      if (!el.is_object())
        continue;
      auto pc = std::make_shared<CadPointCloud>();
      if (el.contains("points"))
        pc->pointsXyz = el["points"].get<std::vector<double>>();
      if (el.contains("colors"))
        pc->colorsRgb = el["colors"].get<std::vector<float>>();
      if (el.contains("intensity"))
        pc->intensity = el["intensity"].get<std::vector<float>>();
      if (el.contains("sourceClasses"))
        pc->sourceClasses = el["sourceClasses"].get<std::vector<std::uint8_t>>();
      pc->classes = el.contains("classes") ? el["classes"].get<std::vector<std::uint8_t>>() : pc->sourceClasses;
      if (const auto it = el.find("hidden"); it != el.end()) {
        it->at("points").get_to(pc->hiddenPreview.xyz);
        it->at("colors").get_to(pc->hiddenPreview.colorsRgb);
        it->at("intensity").get_to(pc->hiddenPreview.intensity);
        it->at("classes").get_to(pc->hiddenPreview.classes);
      }
      if (const auto it = el.find("view"); it != el.end()) {
        auto view = std::make_shared<pointcloud::ScanView>();
        if (!gsio::ScanViewFromJson(*it, view.get())) {
          log.push_back("Point cloud " + std::to_string(cloudIdx) + " skipped - malformed clips or classes.");
          continue;
        }
        pc->view = std::move(view);
        pc->shownPointCount = el.value("shownPointCount", std::int64_t{0});
        pc->previewFromLeaves = el.value("previewFromLeaves", false);
      }
      pc->prioritySample = el.value("prioritySample", false);
      pc->sampleStale = el.value("sampleStale", false);
      if (el.contains("source"))
        pc->sourcePath = el["source"].get<std::string>();
      pc->scanVersion = el.value("scanVersion", std::uint64_t{0});
      if (el.contains("cloudCache")) {
        pc->cloudCachePath = el["cloudCache"].get<std::string>();
        // Reopen the .gscloud cache to repopulate the octree the LOD renderer needs. A missing or
        // stale cache is a logged degrade to preview-only display, not a load failure (ADR-060 (d))
        // — the drawing still opens, with this one cloud showing only its bounded preview sample
        // until it is re-imported.
        const pointcloudcache::OpenResult reopened = pointcloudcache::Open(pc->cloudCachePath, pc->view);
        if (reopened.ok) {
          pc->octree = reopened.cache.octree;
          // The scan was replaced since the drawing was saved: what was kept of it no longer fits.
          const std::uint64_t version = pointcloudcache::ScanVersion(reopened.cache);
          if (pc->scanVersion != 0 && pc->scanVersion != version)
            pc->sampleStale = true;
          pc->scanVersion = version;
          if (!pointcloud_e57::IsPlacedCache(pc->cloudCachePath) && std::filesystem::u8path(pc->sourcePath).extension() == ".e57" &&
              pointcloud_e57::ReadSetups(pc->sourcePath).apart)
            log.push_back("Point cloud " + std::to_string(cloudIdx) +
                          " - its setups are on top of each other, as an earlier version read them. Attach the file again and erase this one.");
          if (const std::string lost = pointcloudcache::MissingClassLayer(reopened.cache); !lost.empty()) {
            log.push_back("Point cloud " + std::to_string(cloudIdx) + " - " + lost);
            pc->view = reopened.cache.view;
            pc->sampleStale = true;  // its classes came from that file
          }
        } else {
          log.push_back("Point cloud " + std::to_string(cloudIdx) + " — .gscloud cache unavailable (" +
                        reopened.errorMessage + "); showing preview sample only until re-imported.");
        }
      }
      pc->totalPointCount = el.contains("totalPointCount")
                                 ? el["totalPointCount"].get<std::int64_t>()
                                 : static_cast<std::int64_t>(pc->pointsXyz.size() / 3);
      if (const auto plIt = el.find("placement"); plIt != el.end()) {
        // Where the cache sits in the drawing (issue #1700). A malformed placement is refused with
        // the cloud, as a malformed channel is below: drawing the cache somewhere else would be wrong.
        pointcloud::Placement pl;
        bool plOk = plIt->is_object();  // present but not an object is malformed, not "unplaced"
        const auto read3 = [&](const char* key, double* out) {
          if (!plOk)
            return;
          const auto it = plIt->find(key);
          if (it == plIt->end() || !it->is_array() || it->size() != 3) {
            plOk = false;
            return;
          }
          for (size_t k = 0; k < 3; ++k) {
            if (!(*it)[k].is_number() || !std::isfinite((*it)[k].get<double>())) {
              plOk = false;
              return;
            }
            out[k] = (*it)[k].get<double>();
          }
        };
        read3("origin", pl.origin);
        read3("xAxis", pl.xAxis);
        read3("yAxis", pl.yAxis);
        read3("zAxis", pl.zAxis);
        if (!plOk || !pl.isSimilarity()) {
          log.push_back("Point cloud " + std::to_string(cloudIdx) + " skipped — malformed placement.");
          continue;
        }
        pc->placement = pl;
      }
      const bool colorsOk = pc->colorsRgb.empty() || pc->colorsRgb.size() == pc->pointsXyz.size();
      const bool intensityOk =
          pc->intensity.empty() || pc->intensity.size() == pc->pointsXyz.size() / 3;
      const auto classesOk = [&](const std::vector<std::uint8_t>& c) {
        return c.empty() || c.size() == pc->pointsXyz.size() / 3;
      };
      if (pc->pointsXyz.size() % 3 != 0 || !colorsOk || !intensityOk || !classesOk(pc->classes) ||
          !classesOk(pc->sourceClasses) || !pc->hiddenPreview.consistent()) {
        log.push_back("Point cloud " + std::to_string(cloudIdx) +
                      " skipped — malformed point/colour/intensity/class array length.");
        continue;
      }
      st.drawing.cadPointClouds.push_back(std::move(pc));
      loadedCloudSources.push_back(static_cast<size_t>(cloudIdx - 1));
    }
  }
  if (doc.contains("pointCloudAttrs") && doc["pointCloudAttrs"].is_array()) {
    const auto& attrs = doc["pointCloudAttrs"];
    for (size_t src : loadedCloudSources)
      st.drawing.cadPointCloudAttrs.push_back(src < attrs.size() ? EntityAttributesFromJson(attrs[src])
                                                                 : EntityAttributes{});
  }
  st.drawing.cadPointCloudAttrs.resize(st.drawing.cadPointClouds.size());  // keep the parallel arrays length-locked

  // B-rep solids (REQ-313 / ADR-045). Guarded, so a drawing written before them simply has none.
  //
  // Every solid is VALIDATED before it is stored, exactly as a mesh is above and for a sharper
  // reason: an invalid solid does not crash, it quietly reports a wrong volume and hands a Phase 4
  // boolean a shape that is not closed. A file that carries one is refused with the kernel's own
  // reason (REQ-201) rather than partly loaded.
  st.drawing.cadSolids.clear();
  st.drawing.cadSolidAttrs.clear();
  st.solidDisplayCache.clear();
  st.solidDisplayIndex.clear();
  st.solidDisplayGeometry.solids.clear();
  if (doc.contains("solids") && doc["solids"].is_array()) {
    int solidIdx = 0;
    for (const auto& el : doc["solids"]) {
      ++solidIdx;
      brep::Solid s;
      if (!gsio::SolidFromJson(el, &s)) {
        log.push_back("Solid " + std::to_string(solidIdx) + " skipped — the stored topology is malformed.");
        continue;
      }
      const brep::Problem why = brep::Validate(s);
      if (why != brep::Problem::Ok) {
        log.push_back("Solid " + std::to_string(solidIdx) + " skipped — " + brep::ProblemText(why));
        continue;
      }
      st.drawing.cadSolids.push_back(std::make_shared<const brep::Solid>(std::move(s)));
    }
  }
  if (doc.contains("solidAttrs") && doc["solidAttrs"].is_array())
    for (const auto& o : doc["solidAttrs"])
      st.drawing.cadSolidAttrs.push_back(EntityAttributesFromJson(o));
  st.drawing.cadSolidAttrs.resize(st.drawing.cadSolids.size());  // keep the parallel arrays length-locked

  // Pipe runs (issue #486 increment B1 / REQ-345). Guarded, so a drawing written before them
  // simply has none. `pipeRunWorldSolidsSig` is left at its default (0) so the very next
  // `RefreshSolidDisplayGeometry` call rebuilds the swept solids from the loaded path rather than
  // trusting whatever was cached before the load.
  st.drawing.cadPipeRuns.clear();
  st.drawing.cadPipeRunAttrs.clear();
  st.pipeRunWorldSolids.clear();
  st.pipeRunWorldSolidAttrs.clear();
  st.pipeRunWorldSolidOwnerIndex.clear();
  st.pipeRunWorldSolidsSig = 0;
  if (doc.contains("pipeRuns") && doc["pipeRuns"].is_array()) {
    for (const auto& el : doc["pipeRuns"]) {
      CadPipeRun r;
      if (el.contains("vertsXyz") && el["vertsXyz"].is_array())
        r.vertsXyz = el["vertsXyz"].get<std::vector<double>>();
      if (el.contains("name") && el["name"].is_string())
        r.name = el["name"].get<std::string>();
      if (el.contains("nominalSize") && el["nominalSize"].is_string())
        r.nominalSize = el["nominalSize"].get<std::string>();
      // Absent (every drawing written before pipes were hollow) leaves 0, which builds at the
      // schedule-40 wall for the run's size rather than as a rod — D-2026-09-23-a, the user's call.
      if (el.contains("wallThicknessIn") && el["wallThicknessIn"].is_number())
        r.wallThicknessIn = el["wallThicknessIn"].get<double>();
      if (el.contains("exactBends") && el["exactBends"].is_boolean())
        r.exactBends = el["exactBends"].get<bool>();
      if (el.contains("measuredOdIn") && el["measuredOdIn"].is_number())
        r.measuredOdIn = el["measuredOdIn"].get<double>();
      if (el.contains("bendRadiusFt") && el["bendRadiusFt"].is_number())
        r.bendRadiusFt = el["bendRadiusFt"].get<double>();
      if (el.contains("pressureClassTag") && el["pressureClassTag"].is_string())
        r.pressureClassTag = el["pressureClassTag"].get<std::string>();
      st.drawing.cadPipeRuns.push_back(std::move(r));
    }
  }
  if (doc.contains("pipeRunAttrs") && doc["pipeRunAttrs"].is_array())
    for (const auto& o : doc["pipeRunAttrs"])
      st.drawing.cadPipeRunAttrs.push_back(EntityAttributesFromJson(o));
  st.drawing.cadPipeRunAttrs.resize(st.drawing.cadPipeRuns.size());  // keep the parallel arrays length-locked

  // Alignments (REQ-480 / REQ-496). Guarded, so a drawing written before them simply has none. An invalid
  // entity (REQ-499: non-positive length or radius) drops THAT alignment; the entity setter refuses what the
  // spec forbids, so a corrupt entity can never be stored.
  st.drawing.alignments.clear();
  if (doc.contains("alignments") && doc["alignments"].is_array()) {
    for (const auto& el : doc["alignments"]) {
      if (!el.is_object()) continue;
      alignment::Alignment a;
      if (el.contains("id") && el["id"].is_number_unsigned()) a.id = el["id"].get<std::uint64_t>();
      if (el.contains("name") && el["name"].is_string()) a.name = el["name"].get<std::string>();
      if (el.contains("description") && el["description"].is_string()) a.description = el["description"].get<std::string>();
      if (el.contains("layer") && el["layer"].is_string()) a.layer = el["layer"].get<std::string>();
      if (el.contains("style") && el["style"].is_string()) a.style = el["style"].get<std::string>();
      if (el.contains("labelSet") && el["labelSet"].is_string()) a.labelSet = el["labelSet"].get<std::string>();
      if (el.contains("type") && el["type"].is_number_integer()) {
        const int t = el["type"].get<int>();
        if (t >= 1 && t <= 5) a.type = static_cast<alignment::AlignmentType>(t);
      }
      if (el.contains("startingStation") && el["startingStation"].is_number())
        a.startingStation = el["startingStation"].get<double>();
      if (el.contains("referenceDistance") && el["referenceDistance"].is_number()) {
        a.hasReference = true;
        a.referenceDistance = el["referenceDistance"].get<double>();
      }
      if (el.contains("metadata") && el["metadata"].is_array()) {
        for (const auto& kv : el["metadata"])
          if (kv.is_array() && kv.size() == 2 && kv[0].is_string() && kv[1].is_string())
            a.metadata.emplace_back(kv[0].get<std::string>(), kv[1].get<std::string>());
      }
      if (el.contains("continuityRequirement") && el["continuityRequirement"].is_number_integer()) {
        const int cr = el["continuityRequirement"].get<int>();
        if (cr >= 0 && cr <= 2) a.continuityRequirement = static_cast<alignment::ContinuityRequirement>(cr);
      }
      if (el.contains("segmentLabels") && el["segmentLabels"].is_boolean()) a.segmentLabels = el["segmentLabels"].get<bool>();
      if (el.contains("segmentLabelStations") && el["segmentLabelStations"].is_array())
        for (const auto& s : el["segmentLabelStations"])
          if (s.is_number()) a.segmentLabelStations.push_back(s.get<double>());
      if (el.contains("checkSet") && el["checkSet"].is_string()) a.checkSetName = el["checkSet"].get<std::string>();
      if (el.contains("designSpeeds") && el["designSpeeds"].is_array()) {
        for (const auto& d : el["designSpeeds"]) {
          if (!d.is_object() || !d.contains("station") || !d.contains("speed")) continue;
          if (!d["station"].is_number() || !d["speed"].is_number()) continue;
          a.designSpeeds.push_back({d["station"].get<double>(), d["speed"].get<double>()});
        }
      }
      if (el.contains("profiles") && el["profiles"].is_array())
        for (const auto& pid : el["profiles"])
          if (pid.is_number_unsigned()) a.profileIds.push_back(pid.get<std::uint64_t>());
      if (el.contains("stationLabels") && el["stationLabels"].is_array()) {
        for (const auto& l : el["stationLabels"]) {
          alignment::StationOffsetLabel sl;
          if (l.contains("fixed") && l["fixed"].is_boolean()) sl.fixed = l["fixed"].get<bool>();
          if (l.contains("station") && l["station"].is_number()) sl.internalStation = l["station"].get<double>();
          if (l.contains("offset") && l["offset"].is_number()) sl.offset = l["offset"].get<double>();
          if (l.contains("x") && l["x"].is_number()) sl.fixedPoint.x = l["x"].get<double>();
          if (l.contains("y") && l["y"].is_number()) sl.fixedPoint.y = l["y"].get<double>();
          if (l.contains("dragged") && l["dragged"].is_boolean()) sl.dragged = l["dragged"].get<bool>();
          if (l.contains("draggedX") && l["draggedX"].is_number()) sl.draggedPoint.x = l["draggedX"].get<double>();
          if (l.contains("draggedY") && l["draggedY"].is_number()) sl.draggedPoint.y = l["draggedY"].get<double>();
          if (l.contains("showCoordinates") && l["showCoordinates"].is_boolean())
            sl.showCoordinates = l["showCoordinates"].get<bool>();
          a.stationLabels.push_back(sl);
        }
      }
      if (el.contains("tables") && el["tables"].is_array()) {
        for (const auto& t : el["tables"]) {
          alignment::AlignmentTableLink link;
          if (t.contains("id") && t["id"].is_number_unsigned()) link.tableId = t["id"].get<std::uint64_t>();
          if (t.contains("kind") && t["kind"].is_number_integer()) {
            const int k = t["kind"].get<int>();
            if (k >= 0 && k <= 4) link.kind = static_cast<alignment::AlignmentTableKind>(k);
          }
          if (t.contains("dynamic") && t["dynamic"].is_boolean()) link.dynamic = t["dynamic"].get<bool>();
          if (t.contains("firstRow") && t["firstRow"].is_number_integer()) link.firstRow = std::max(0, t["firstRow"].get<int>());
          if (t.contains("rowCount") && t["rowCount"].is_number_integer()) link.rowCount = std::max(0, t["rowCount"].get<int>());
          if (link.tableId != 0) a.tables.push_back(link);
        }
      }
      if (el.contains("parentId") && el["parentId"].is_number_unsigned()) a.parentId = el["parentId"].get<std::uint64_t>();
      if (el.contains("offsetDistance") && el["offsetDistance"].is_number()) a.offsetDistance = el["offsetDistance"].get<double>();
      if (el.contains("offsetFrom") && el["offsetFrom"].is_number() && el.contains("offsetTo") && el["offsetTo"].is_number()) {
        a.offsetFromStation = el["offsetFrom"].get<double>();
        a.offsetToStation = el["offsetTo"].get<double>();
      }
      bool ok = el.contains("entities") && el["entities"].is_array();
      if (ok) {
        for (const auto& q : el["entities"]) {
          alignment::Entity e;
          e.kind = (q.contains("k") && q["k"].is_string() && q["k"].get<std::string>() == "A") ? alignment::EntityKind::Arc
                   : (q.contains("k") && q["k"].is_string() && q["k"].get<std::string>() == "S")
                         ? alignment::EntityKind::Spiral
                         : alignment::EntityKind::Line;
          if (q.contains("x") && q["x"].is_number()) e.start.x = q["x"].get<double>();
          if (q.contains("y") && q["y"].is_number()) e.start.y = q["y"].get<double>();
          if (q.contains("az") && q["az"].is_number()) e.startAzimuth = q["az"].get<double>();
          if (q.contains("len") && q["len"].is_number()) e.length = q["len"].get<double>();
          if (q.contains("r") && q["r"].is_number()) e.radius = q["r"].get<double>();
          if (q.contains("rs") && q["rs"].is_number()) e.startRadius = q["rs"].get<double>();
          if (q.contains("right") && q["right"].is_boolean()) e.right = q["right"].get<bool>();
          if (q.contains("c") && q["c"].is_number_integer()) {
            const int c = q["c"].get<int>();
            if (c >= 0 && c <= 3) e.constraint = static_cast<alignment::Entity::Constraint>(c);
          }
          if (q.contains("lk") && q["lk"].is_number_integer()) e.locks = static_cast<unsigned char>(q["lk"].get<int>() & alignment::Entity::kLockMask);
          // D-2026-11-04-f: absent in older files, which read as radius-and-delta curves.
          e.definedByLength = e.kind == alignment::EntityKind::Arc && q.contains("dl") && q["dl"].is_boolean() &&
                              q["dl"].get<bool>();
          if (q.contains("sz") && q["sz"].is_number_integer())  // REQ-481.5a
            e.sizeBy = static_cast<alignment::Entity::SizeBy>(std::clamp(q["sz"].get<int>(), 0, 7));
          if (!a.AppendRaw(e)) {
            ok = false;
            break;
          }
        }
      }
      if (!ok) continue;  // an alignment with no geometry yet is valid (REQ-480: ALIGNMENT creates it empty)
      if (el.contains("equations") && el["equations"].is_array()) {
        for (const auto& q : el["equations"]) {
          alignment::StationEquation eq;
          if (q.contains("rawBack") && q["rawBack"].is_number()) eq.rawBack = q["rawBack"].get<double>();
          if (q.contains("ahead") && q["ahead"].is_number()) eq.ahead = q["ahead"].get<double>();
          if (q.contains("increasing") && q["increasing"].is_boolean()) eq.increasing = q["increasing"].get<bool>();
          (void)a.AddStationEquation(eq);  // a refused equation is dropped, never stored half-valid
        }
      }
      st.drawing.alignments.push_back(std::move(a));
    }
  }
  for (alignment::Alignment& a : st.drawing.alignments) {
    if (a.style.empty()) continue;
    if (AlignmentStyles::Find(st.drawing.alignmentStyles, a.style) != nullptr) continue;
    log.push_back("ALIGNMENT — alignment \"" + a.name + "\" references missing style \"" + a.style +
                  "\"; using Standard.");
    a.style = AlignmentStyles::kStandardName;
  }
  // View frame groups (REQ-517). Frames are regenerated from the stored settings against their alignment. A group
  // whose alignment is missing is dropped (REQ-517.9); one whose settings no longer fit is kept and logged.
  st.drawing.viewFrameGroups.clear();
  if (doc.contains("viewFrameGroups") && doc["viewFrameGroups"].is_array()) {
    for (const auto& el : doc["viewFrameGroups"]) {
      if (!el.is_object()) continue;
      alignment::ViewFrameGroup g;
      if (el.contains("id") && el["id"].is_number_unsigned()) g.id = el["id"].get<std::uint64_t>();
      if (el.contains("alignmentId") && el["alignmentId"].is_number_unsigned())
        g.alignmentId = el["alignmentId"].get<std::uint64_t>();
      if (el.contains("name") && el["name"].is_string()) g.name = el["name"].get<std::string>();
      auto num = [&](const char* key, double* out) {
        if (el.contains(key) && el[key].is_number()) *out = el[key].get<double>();
      };
      num("startStation", &g.settings.startStation);
      num("endStation", &g.settings.endStation);
      num("sheetWidthIn", &g.settings.sheetWidthIn);
      num("sheetHeightIn", &g.settings.sheetHeightIn);
      num("groundPerInch", &g.settings.groundPerInch);
      num("overlap", &g.settings.overlap);
      if (el.contains("placement") && el["placement"].is_number_integer()) {
        const int p = el["placement"].get<int>();
        g.settings.placement = p == 1 ? alignment::ViewFramePlacement::Left
                               : p == 2 ? alignment::ViewFramePlacement::Right
                                        : alignment::ViewFramePlacement::Centred;
      }
      if (el.contains("sheetName") && el["sheetName"].is_string()) g.settings.sheetName = el["sheetName"].get<std::string>();
      if (el.contains("scaleName") && el["scaleName"].is_string()) g.settings.scaleName = el["scaleName"].get<std::string>();
      st.drawing.viewFrameGroups.push_back(std::move(g));
    }
  }
  {
    std::vector<std::string> notes;
    alignment::SyncViewFrameGroups(st.drawing.alignments, st.drawing.viewFrameGroups, &notes);
    for (const std::string& n : notes) log.push_back(n);
  }
  // Sample lines (REQ-519): loaded as saved. A line whose alignment is missing is dropped.
  st.drawing.sampleLines.clear();
  if (doc.contains("sampleLines") && doc["sampleLines"].is_array()) {
    for (const auto& el : doc["sampleLines"]) {
      if (!el.is_object()) continue;
      alignment::SampleLine l;
      if (el.contains("id") && el["id"].is_number_unsigned()) l.id = el["id"].get<std::uint64_t>();
      if (el.contains("alignmentId") && el["alignmentId"].is_number_unsigned())
        l.alignmentId = el["alignmentId"].get<std::uint64_t>();
      if (el.contains("name") && el["name"].is_string()) l.name = el["name"].get<std::string>();
      if (el.contains("surfaceName") && el["surfaceName"].is_string()) l.surfaceName = el["surfaceName"].get<std::string>();
      if (el.contains("hasSection") && el["hasSection"].is_boolean()) l.hasSection = el["hasSection"].get<bool>();
      auto num = [&](const char* key, double* out) {
        if (el.contains(key) && el[key].is_number()) *out = el[key].get<double>();
      };
      num("internalStation", &l.internalStation);
      num("originX", &l.origin.x);
      num("originY", &l.origin.y);
      num("directionX", &l.direction.x);
      num("directionY", &l.direction.y);
      num("leftWidth", &l.leftWidth);
      num("rightWidth", &l.rightWidth);
      if (el.contains("section") && el["section"].is_array()) {
        for (const auto& pt : el["section"]) {
          if (pt.is_array() && pt.size() >= 2 && pt[0].is_number() && pt[1].is_number()) {
            const bool gap = pt.size() >= 3 && pt[2].is_boolean() && pt[2].get<bool>();
            l.section.push_back({pt[0].get<double>(), pt[1].get<double>(), gap});
          }
        }
      }
      st.drawing.sampleLines.push_back(std::move(l));
    }
  }
  alignment::SyncSampleLines(st.drawing.alignments, st.drawing.sampleLines);

  // Design vertical profiles (REQ-521). Loaded as saved, with type guards: a field of the wrong type is ignored, never
  // thrown on. A profile is NOT loaded, and the load log names it, when its name is missing or repeats an earlier name,
  // or when its points are missing or malformed (REQ-521.8): a partial profile would show elevations the designer never
  // drew. A profile whose alignment is gone is kept (REQ-521.7).
  st.drawing.profiles.clear();
  if (doc.contains("designProfiles") && doc["designProfiles"].is_array()) {
    size_t entry = 0;  // 1-based position, so a skipped entry with no usable name can still be named
    for (const auto& el : doc["designProfiles"]) {
      ++entry;
      if (!el.is_object()) {
        log.push_back("Design profile entry " + std::to_string(entry) + " was not loaded: it is not an object.");
        continue;
      }
      alignment::VerticalProfile p;
      if (el.contains("id") && el["id"].is_number_unsigned()) p.id = el["id"].get<std::uint64_t>();
      if (el.contains("name") && el["name"].is_string()) p.name = el["name"].get<std::string>();
      if (el.contains("alignmentId") && el["alignmentId"].is_number_unsigned())
        p.alignmentId = el["alignmentId"].get<std::uint64_t>();
      {  // the commands trim a name they are given, so a stored name is trimmed the same way
        const size_t first = p.name.find_first_not_of(" \t\r\n");
        p.name = first == std::string::npos ? std::string() : p.name.substr(first, p.name.find_last_not_of(" \t\r\n") - first + 1);
      }
      if (p.name.empty()) {
        log.push_back("Design profile entry " + std::to_string(entry) + " was not loaded: its name is missing or blank.");
        continue;
      }
      bool repeats = false;  // REQ-521.1: names are unique within the drawing, ignoring capitals
      for (const alignment::VerticalProfile& q : st.drawing.profiles) {
        std::string a = q.name, b = p.name;
        for (char& c : a) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        for (char& c : b) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (a == b) repeats = true;
      }
      if (repeats) {
        log.push_back("Design profile \"" + p.name + "\" was not loaded: another profile in the file already has that name.");
        continue;
      }
      if (!el.contains("points") || !el["points"].is_array()) {
        log.push_back("Design profile \"" + p.name + "\" was not loaded: its stored points are missing.");
        continue;
      }
      bool wellFormed = true;
      for (const auto& pt : el["points"]) {
        if (pt.is_array() && pt.size() == 3 && pt[0].is_number() && pt[1].is_number() && pt[2].is_number() &&
            std::isfinite(pt[0].get<double>()) && std::isfinite(pt[1].get<double>()) && std::isfinite(pt[2].get<double>())) {
          p.points.push_back({pt[0].get<double>(), pt[1].get<double>(), pt[2].get<double>()});
        } else {
          wellFormed = false;
          break;
        }
      }
      if (!wellFormed) {
        log.push_back("Design profile \"" + p.name + "\" was not loaded: a stored vertical point is malformed.");
        continue;
      }
      st.drawing.profiles.push_back(std::move(p));
    }
  }
  st.drawing.surfaceProfiles.clear();
  if (doc.contains("surfaceProfiles") && doc["surfaceProfiles"].is_array()) {
    for (const auto& el : doc["surfaceProfiles"]) {
      if (!el.is_object()) continue;
      CadSurfaceProfile p;
      p.id = el.value("id", p.id); p.name = el.value("name", p.name);
      p.surfaceId = el.value("surfaceId", p.surfaceId); p.alignmentId = el.value("alignmentId", p.alignmentId);
      p.sampleInterval = el.value("sampleInterval", p.sampleInterval); p.viewX = el.value("viewX", p.viewX);
      p.viewY = el.value("viewY", p.viewY); p.horizontalScale = el.value("horizontalScale", p.horizontalScale);
      p.verticalScale = el.value("verticalScale", p.verticalScale);
      if (el.contains("stations") && el["stations"].is_array()) p.stations = el["stations"].get<std::vector<double>>();
      if (el.contains("elevations") && el["elevations"].is_array()) {
        for (const auto& value : el["elevations"])
          p.elevations.push_back(value.is_number() ? value.get<double>() : std::numeric_limits<double>::quiet_NaN());
      }
      if (el.contains("viewEntityIds") && el["viewEntityIds"].is_array()) p.viewEntityIds = el["viewEntityIds"].get<std::vector<std::uint64_t>>();
      if (p.stations.size() != p.elevations.size() || p.sampleInterval <= 0.0 || p.horizontalScale <= 0.0 || p.verticalScale <= 0.0) {
        log.push_back("PROFILE — invalid saved surface profile \"" + p.name + "\" was ignored."); continue;
      }
      st.drawing.surfaceProfiles.push_back(std::move(p));
    }
  }
  st.drawing.drains.clear();
  if (doc.contains("drains") && doc["drains"].is_array()) {
    const auto finite = [](const json& v) { return v.is_number() && std::isfinite(v.get<double>()); };
    const auto pair = [&finite](const json& el, const char* key, double* a, double* b) {
      const json& v = el[key];
      if (!v.is_array() || v.size() != 2 || !finite(v[0]) || !finite(v[1])) return false;
      *a = v[0].get<double>();
      *b = v[1].get<double>();
      return true;
    };
    for (const auto& el : doc["drains"]) {
      if (!el.is_object()) continue;
      CadDrain d;
      d.name = el.value("name", std::string());
      bool ok = !d.name.empty() && el.contains("x") && el.contains("y") && finite(el["x"]) && finite(el["y"]);
      if (ok) {
        d.x = el["x"].get<double>();
        d.y = el["y"].get<double>();
      }
      if (ok && el.contains("rimFt")) {
        ok = finite(el["rimFt"]) && !el.contains("rimRangeFt");
        d.rim = CadDrain::Rim::Fixed;
        if (ok) d.rimFt = el["rimFt"].get<double>();
      } else if (ok && el.contains("rimRangeFt")) {
        ok = pair(el, "rimRangeFt", &d.rimMinFt, &d.rimMaxFt) && d.rimMinFt <= d.rimMaxFt;
        d.hasRange = true;
      }
      if (ok && el.contains("sumpFt"))
        ok = pair(el, "sumpFt", &d.sumpDepthFt, &d.sumpRadiusFt) && d.sumpDepthFt > 0.0 && d.sumpRadiusFt > 0.0;
      if (!ok) {
        log.push_back("DRAIN - a saved drain \"" + d.name + "\" is malformed and was not loaded.");
        continue;
      }
      st.drawing.drains.push_back(std::move(d));
    }
  }
  for (alignment::Alignment& a : st.drawing.alignments) {
    if (a.labelSet.empty()) continue;
    if (AlignmentLabelSets::Find(st.drawing.alignmentLabelSets, a.labelSet) != nullptr) continue;
    log.push_back("ALIGNMENT — alignment \"" + a.name + "\" references missing label set \"" + a.labelSet +
                  "\"; using Standard.");
    a.labelSet = AlignmentLabelSets::kStandardName;
  }
  for (AlignmentStyle& s : st.drawing.alignmentStyles) {  // REQ-502: a style's check set must exist
    if (s.checkSetName.empty()) continue;
    bool found = false;
    for (const alignment::AlignmentCheckSet& cs : st.drawing.alignmentCheckSets) found = found || cs.name == s.checkSetName;
    if (found) continue;
    log.push_back("ALIGNMENT — style \"" + s.name + "\" references missing check set \"" + s.checkSetName +
                  "\"; no criteria applied.");
    s.checkSetName.clear();
  }
  for (alignment::Alignment& a : st.drawing.alignments) {  // REQ-502
    if (a.checkSetName.empty()) continue;
    bool found = false;
    for (const alignment::AlignmentCheckSet& cs : st.drawing.alignmentCheckSets) found = found || cs.name == a.checkSetName;
    if (found) continue;
    log.push_back("ALIGNMENT — alignment \"" + a.name + "\" references missing check set \"" + a.checkSetName +
                  "\"; no criteria applied.");
    a.checkSetName.clear();
  }

  // Piping networks (issue #486 increment B3 / REQ-345). Guarded, so a drawing written before them
  // simply has none. An out-of-range index (a hand-edited or corrupted file) is dropped rather than
  // trusted — REQ-201: nothing invalid is ever stored, and pipeRuns above is already loaded so its
  // final size is known here.
  st.drawing.cadPipingSystems.clear();
  if (doc.contains("pipingSystems") && doc["pipingSystems"].is_array()) {
    for (const auto& el : doc["pipingSystems"]) {
      if (!el.is_object())
        continue;
      CadPipingSystem sys;
      sys.name = el.value("name", std::string());
      if (sys.name.empty())
        continue;  // an unnamed network cannot be referenced or managed
      if (el.contains("pipeRunIndices") && el["pipeRunIndices"].is_array()) {
        for (const auto& iv : el["pipeRunIndices"]) {
          if (!iv.is_number_integer())
            continue;
          const int idx = iv.get<int>();
          if (idx >= 0 && static_cast<size_t>(idx) < st.drawing.cadPipeRuns.size())
            sys.pipeRunIndices.push_back(idx);
        }
      }
      st.drawing.cadPipingSystems.push_back(std::move(sys));
    }
  }

  // TIN surfaces (REQ-068). Guarded, so a drawing written before them simply has none.
  st.drawing.cadSurfaces.clear();
  st.drawing.cadSurfaceAttrs.clear();
  if (doc.contains("surfaces") && doc["surfaces"].is_array()) {
    for (const auto& el : doc["surfaces"]) {
      if (!el.is_object())
        continue;
      CadSurface s;
      if (el.contains("gradingMembers")) {
        s.gradingGroup = true;
        for (const auto& row : el["gradingMembers"]) {
          CadGradingGroupMember member;
          member.gradingId = row["gradingId"].get<std::uint64_t>();
          member.infill = row.value("infill", false);
          // Absent is Auto and Slope; ValidateDocumentJson has already refused a word that is neither.
          (void)ParseGradingModeWord(row.value("mode", std::string()), &member.mode);
          (void)ParseGradingEdgeWord(row.value("edge", std::string()), &member.edge);
          member.strips = std::make_shared<const std::vector<std::vector<double>>>(
              row["strips"].get<std::vector<std::vector<double>>>());
          if (row.contains("spots"))
            member.spots = std::make_shared<const std::vector<double>>(row["spots"].get<std::vector<double>>());
          if (row.contains("outlets")) member.outlets = row["outlets"].get<std::vector<std::array<double, 4>>>();
          if (row.contains("breaklines")) {
            member.breaklines = std::make_shared<const std::vector<std::vector<double>>>(
                row["breaklines"].get<std::vector<std::vector<double>>>());
            member.breaklineIds = row["breaklineIds"].get<std::vector<std::uint64_t>>();
            member.valleyLines = row.value("valleyLines", static_cast<size_t>(0));
          }
          s.gradingMembers.push_back(std::move(member));
        }
        if (el.contains("gradingOptimize") && el["gradingOptimize"].is_object()) {
          const auto& g = el["gradingOptimize"];
          CadGradingOptimizeSettings& settings = s.gradingOptimize;
          settings.toleranceFt3 = g.value("toleranceFt3", settings.toleranceFt3);
          settings.pondingMinDepthFt = g.value("pondingMinDepthFt", settings.pondingMinDepthFt);
          settings.rigid = g.value("rigid", settings.rigid);
          settings.searchSeconds = g.value("searchSeconds", settings.searchSeconds);
          settings.drainage = g.value("drainage", settings.drainage);
          settings.drainageSpacingFt = g.value("drainageSpacingFt", settings.drainageSpacingFt);
          settings.drainageSmoothness = g.value("drainageSmoothness", settings.drainageSmoothness);
        }
        if (el.contains("gradingLocks") && el["gradingLocks"].is_array())
          for (const auto& row : el["gradingLocks"]) {
            const bool ok = row.is_object() && row.contains("lineId") && row["lineId"].is_number_unsigned() &&
                            row.contains("x") && row["x"].is_number() && row.contains("y") && row["y"].is_number() &&
                            std::isfinite(row["x"].get<double>()) && std::isfinite(row["y"].get<double>());
            if (!ok) {
              log.push_back("GRADINGGROUP - a saved lock of a grading group is malformed and was not loaded.");
              continue;
            }
            s.gradingLocks.push_back(
                {row["lineId"].get<std::uint64_t>(), row["x"].get<double>(), row["y"].get<double>()});
          }
        if (el.contains("gradingAreas") && el["gradingAreas"].is_array())
          for (const auto& row : el["gradingAreas"]) {
            const bool ok = row.is_object() && row.contains("lineId") && row["lineId"].is_number_unsigned() &&
                            row.contains("drain") && row["drain"].is_string() &&
                            !row["drain"].get<std::string>().empty();
            if (!ok) {
              log.push_back("GRADINGGROUP - a saved drainage area of a grading group is malformed and was not loaded.");
              continue;
            }
            s.gradingAreas.push_back({row["lineId"].get<std::uint64_t>(), row["drain"].get<std::string>()});
          }
        if (el.contains("gradingRules") && el["gradingRules"].is_array()) {
          s.gradingRulesSet = true;
          const auto pair = [](const json& row, const char* key, double* a, double* b) {
            if (!row.contains(key)) return true;
            const json& v = row[key];
            if (!v.is_array() || v.size() != 2 || !v[0].is_number() || !v[1].is_number()) return false;
            *a = v[0].get<double>();
            *b = v[1].get<double>();
            return std::isfinite(*a) && std::isfinite(*b);
          };
          for (const auto& row : el["gradingRules"]) {
            CadGradingRule r;
            const std::string kind = row.is_object() ? row.value("kind", std::string()) : std::string();
            bool ok = ParseGradingRuleKindWord(kind, &r.kind) && pair(row, "p1", &r.x1, &r.y1) &&
                      pair(row, "p2", &r.x2, &r.y2) && pair(row, "v", &r.v1, &r.v2);
            if (ok) {
              r.must = row.value("must", true);
              r.a = row.contains("a") && row["a"].is_number_unsigned() ? row["a"].get<std::uint64_t>() : 0;
              r.b = row.contains("b") && row["b"].is_number_unsigned() ? row["b"].get<std::uint64_t>() : 0;
              r.points = row.value("points", false);
              r.drain = row.value("drain", std::string());
            }
            if (!ok) {
              log.push_back("GRADINGRULE - a saved rule of a grading group is malformed and was not loaded.");
              continue;
            }
            s.gradingRules.push_back(std::move(r));
          }
        }
      }
      s.name = el.value("name", std::string());
      if (s.name.empty())
        continue;  // an unnamed surface cannot be referenced or managed
      // REQ-070. Absent in every file written before styles existed, and absent again in any file
      // whose surfaces never left "Standard" — both read as empty, which resolves to the default on
      // read (ADR-036 (d)). A name whose style was since deleted is NOT repaired here: it stays as
      // written and falls back at draw time, so re-pointing the surface at a style with that name
      // later restores it instead of finding the reference silently rewritten.
      s.styleName = el.value("styleName", std::string());
      s.reducedDisplayLod = el.value("reducedDisplayLod", false);
      if (el.contains("dataShortcut") && el["dataShortcut"].is_object()) {
        s.dataShortcutReadOnly = true;
        s.dataShortcutDrawing = el["dataShortcut"].value("drawing", std::string());
        s.dataShortcutSurfaceId = el["dataShortcut"].value("surfaceId", std::uint64_t{0});
      }
      {
        const std::string ks = el.value("kind", std::string());
        s.kind = ks == "grid"          ? SurfaceKind::Grid
                 : ks == "tinVolume"   ? SurfaceKind::TinVolume
                 : ks == "gridVolume"  ? SurfaceKind::GridVolume
                 : ks == "corridor"    ? SurfaceKind::Corridor
                                       : SurfaceKind::Tin;
      }
      s.description = el.value("description", std::string());
      s.gridOriginX = el.value("gridOriginX", 0.0);
      s.gridOriginY = el.value("gridOriginY", 0.0);
      s.gridSpacingX = el.value("gridSpacingX", 1.0);
      s.gridSpacingY = el.value("gridSpacingY", 1.0);
      s.gridCols = el.value("gridCols", 0);
      s.gridRows = el.value("gridRows", 0);
      if (el.contains("gridZ") && el["gridZ"].is_array())
        s.gridZ = el["gridZ"].get<std::vector<double>>();
      if (el.contains("swappedEdgePicks") && el["swappedEdgePicks"].is_array()) {
        for (const auto& sp : el["swappedEdgePicks"]) {
          if (!sp.is_object())
            continue;
          s.swappedEdgePicks.emplace_back(sp.value("x", 0.0), sp.value("y", 0.0));
        }
      }
      if (el.contains("deletedEdgePicks") && el["deletedEdgePicks"].is_array()) {
        for (const auto& sp : el["deletedEdgePicks"]) {
          if (!sp.is_object())
            continue;
          s.deletedEdgePicks.emplace_back(sp.value("x", 0.0), sp.value("y", 0.0));
        }
      }
      if (el.contains("addedPointXyz") && el["addedPointXyz"].is_array())
        s.addedPointXyz = el["addedPointXyz"].get<std::vector<double>>();
      if (el.contains("deletedPointPicks") && el["deletedPointPicks"].is_array()) {
        for (const auto& dp : el["deletedPointPicks"]) {
          if (!dp.is_object())
            continue;
          s.deletedPointPicks.emplace_back(dp.value("x", 0.0), dp.value("y", 0.0));
        }
      }
      if (el.contains("movedPoints") && el["movedPoints"].is_array()) {
        for (const auto& mo : el["movedPoints"]) {
          if (!mo.is_object())
            continue;
          CadSurface::MovedPoint m;
          m.fromX = mo.value("fromX", 0.0);
          m.fromY = mo.value("fromY", 0.0);
          m.toX = mo.value("toX", 0.0);
          m.toY = mo.value("toY", 0.0);
          m.toZ = mo.value("toZ", 0.0);
          s.movedPoints.push_back(m);
        }
      }
      if (el.contains("corridorFeatureLines") && el["corridorFeatureLines"].is_array()) {
        for (const auto& flo : el["corridorFeatureLines"]) {
          if (!flo.is_object() || !flo.contains("entityId"))
            continue;
          CadSurfaceBreakline fl;
          fl.entityId = flo["entityId"].get<std::uint64_t>();
          fl.description = flo.value("description", std::string());
          s.corridorFeatureLines.push_back(std::move(fl));
        }
      }
      s.volumeBaseName = el.value("volumeBaseName", std::string());
      s.volumeComparisonName = el.value("volumeComparisonName", std::string());
      if (el.contains("sourcePointGroups") && el["sourcePointGroups"].is_array())
        for (const auto& g : el["sourcePointGroups"])
          if (g.is_string())
            s.sourcePointGroups.push_back(g.get<std::string>());
      s.autoSpots = ReadSurfaceAutoSpotSettings(el);
      s.fieldToFinishBreaklines = el.contains("fieldToFinishBreaklines") &&
                                  el["fieldToFinishBreaklines"].is_boolean() &&
                                  el["fieldToFinishBreaklines"].get<bool>();
      s.fieldToFinishPoints = el.contains("fieldToFinishPoints") && el["fieldToFinishPoints"].is_boolean() &&
                              el["fieldToFinishPoints"].get<bool>();
      // REQ-069. Ids are resolved lazily against the current drawing the next time the surface
      // rebuilds (BuildSurfaceFromSources / ResolveSurfaceInputs) — the same lazy-resolution rule
      // every other stable-id reference in this codebase already follows (ADR-027). An id that no
      // longer resolves is silently absent here; it is reported and pruned on that next rebuild, not
      // treated as a load-time error — a legacy file predating REQ-069 simply has none of either.
      // REQ-086. Absent in any file written before it — a legacy drawing simply has no linked files.
      if (el.contains("sourcePointFiles") && el["sourcePointFiles"].is_array())
        for (const auto& pfo : el["sourcePointFiles"]) {
          if (!pfo.is_object() || !pfo.contains("path") || !pfo["path"].is_string())
            continue;
          CadSurfacePointFile pf;
          pf.path = pfo["path"].get<std::string>();
          pf.layoutIndex = pfo.value("layoutIndex", 0);
          pf.skipFirstRow = pfo.value("skipFirstRow", false);
          s.sourcePointFiles.push_back(std::move(pf));
        }
      if (const auto scanIt = el.find("scan"); scanIt != el.end() && !gsio::SurfaceScanFromJson(*scanIt, &s.scan)) {
        s.scan = {};
        log.push_back("Surface \"" + s.name + "\" - its link to a point cloud is malformed and was dropped.");
      }
      //
      // Breaklines are read in BOTH forms. `breaklines` is the current one, objects carrying the
      // REQ-075 description; `breaklineIds` is what REQ-069 originally wrote, a bare id array. A
      // drawing saved before REQ-075 therefore keeps its breaklines instead of silently losing them,
      // and is written back in the new form — one migration, on first save, with no separate step.
      if (el.contains("breaklines") && el["breaklines"].is_array()) {
        for (const auto& blo : el["breaklines"]) {
          if (!blo.is_object() || !blo.contains("entityId") || !blo["entityId"].is_number_unsigned())
            continue;
          CadSurfaceBreakline bl;
          bl.entityId = blo["entityId"].get<std::uint64_t>();
          bl.description = blo.value("description", std::string());
          s.breaklines.push_back(std::move(bl));
        }
      } else if (el.contains("breaklineIds") && el["breaklineIds"].is_array()) {
        for (const auto& id : el["breaklineIds"])
          if (id.is_number_unsigned()) {
            CadSurfaceBreakline bl;
            bl.entityId = id.get<std::uint64_t>();
            s.breaklines.push_back(std::move(bl));  // legacy: no description existed to carry
          }
      }
      if (el.contains("crossingCorrections") && el["crossingCorrections"].is_array()) {
        for (const auto& co : el["crossingCorrections"]) {
          if (!co.is_object() || !co.contains("entityA") || !co.contains("entityB")) continue;
          CadSurfaceCrossingCorrection correction;
          correction.entityA = co.value("entityA", std::uint64_t{0});
          correction.entityB = co.value("entityB", std::uint64_t{0});
          correction.x = co.value("x", 0.0);
          correction.y = co.value("y", 0.0);
          correction.customElevation = co.value("customElevation", 0.0);
          const std::string kind = co.value("kind", std::string("average"));
          correction.kind = kind == "higher" ? CadSurfaceCrossingCorrection::Kind::Higher
                            : kind == "lower" ? CadSurfaceCrossingCorrection::Kind::Lower
                            : kind == "custom" ? CadSurfaceCrossingCorrection::Kind::Custom
                            : kind == "trimA" ? CadSurfaceCrossingCorrection::Kind::TrimA
                            : kind == "trimB" ? CadSurfaceCrossingCorrection::Kind::TrimB
                                               : CadSurfaceCrossingCorrection::Kind::Average;
          s.crossingCorrections.push_back(correction);
        }
      }
      if (el.contains("contourSources") && el["contourSources"].is_array()) {
        for (const auto& co : el["contourSources"]) {
          if (!co.is_object() || !co.contains("entityId") || !co["entityId"].is_number_unsigned())
            continue;
          CadSurfaceBreakline c;
          c.entityId = co["entityId"].get<std::uint64_t>();
          c.description = co.value("description", std::string());
          s.contourSources.push_back(std::move(c));
        }
      }
      if (el.contains("boundaries") && el["boundaries"].is_array())
        for (const auto& bo : el["boundaries"]) {
          if (!bo.is_object() || !bo.contains("entityId") || !bo["entityId"].is_number_unsigned())
            continue;
          CadSurfaceBoundary b;
          b.entityId = bo["entityId"].get<std::uint64_t>();
          const std::string kindStr = bo.value("kind", std::string("outer"));
          b.kind = kindStr == "hide" ? CadBoundaryKind::Hide
                 : kindStr == "show" ? CadBoundaryKind::Show
                 : kindStr == "clip" ? CadBoundaryKind::Clip
                 : kindStr == "mask" ? CadBoundaryKind::Mask
                                     : CadBoundaryKind::Outer;
          b.name = bo.value("name", std::string());  // absent in a pre-REQ-075 file
          s.boundaries.push_back(std::move(b));
        }
      if (el.contains("verts") && el["verts"].is_array() && el.contains("indices") &&
          el["indices"].is_array()) {
        auto tin = std::make_shared<CadTin>();
        tin->vertsXyz = el["verts"].get<std::vector<double>>();
        tin->indices = el["indices"].get<std::vector<std::uint32_t>>();
        // A triangulation whose arrays do not agree is corrupt; drop it rather than let the renderer
        // index past the end of the vertex array (REQ-201 — refuse, do not absorb).
        const bool sane = (tin->vertsXyz.size() % 3 == 0) && (tin->indices.size() % 3 == 0);
        bool inRange = sane;
        const std::uint32_t nv = static_cast<std::uint32_t>(tin->vertsXyz.size() / 3);
        if (sane)
          for (std::uint32_t ix : tin->indices)
            if (ix >= nv) {
              inRange = false;
              break;
            }
        if (inRange)
          s.tin = std::move(tin);
        else
          log.push_back("Surface \"" + s.name + "\": stored triangulation is inconsistent — dropped.");
      }
      s.importedFixedTin = s.tin && el.value("importedFixedTin", false);
      st.drawing.cadSurfaces.push_back(std::move(s));
    }
  }
  if (doc.contains("surfaceAttrs") && doc["surfaceAttrs"].is_array())
    for (const auto& o : doc["surfaceAttrs"])
      st.drawing.cadSurfaceAttrs.push_back(EntityAttributesFromJson(o));
  st.drawing.cadSurfaceAttrs.resize(st.drawing.cadSurfaces.size());  // length-locked, as with meshes
  st.drawing.cadRasterImages.clear();
  if (doc.contains("modelImages") && doc["modelImages"].is_array()) {
    for (const auto& item : doc["modelImages"]) {
      if (!item.is_object() || !item.contains("path") || !item["path"].is_string()) continue;
      CadRasterImage image;
      image.id = item.value("id", std::uint64_t{0});
      image.surfaceId = item.value("surfaceId", std::uint64_t{0});
      image.path = item["path"].get<std::string>();
      image.layer = item.value("layer", std::string("0"));
      image.insX = item.value("insX", 0.0);
      image.insY = item.value("insY", 0.0);
      image.width = item.value("width", 0.0);
      image.height = item.value("height", 0.0);
      image.rotationRad = item.value("rotationRad", 0.0);
      image.pixelW = item.value("pixelW", 0);
      image.pixelH = item.value("pixelH", 0);
      st.drawing.cadRasterImages.push_back(std::move(image));
    }
  }
  if (!st.drawing.cadMeshes.empty()) {
    // REQ-063 requires the count to be REPORTED, not merely survived: a silent truncation and a
    // successful load are indistinguishable without it.
    long long tris = 0;
    long long parts = 0;
    for (const auto& mp : st.drawing.cadMeshes) {
      tris += mp->triangleCount();
      parts += static_cast<long long>(mp->parts.size());
    }
    log.push_back("Loaded " + std::to_string(st.drawing.cadMeshes.size()) + " mesh(es): " + std::to_string(tris) +
                  " triangles, " + std::to_string(parts) + " part(s).");
  }
  if (!st.drawing.cadPointClouds.empty()) {
    // REQ-172 requires the count to be REPORTED, same reason as meshes above.
    long long pts = 0;
    for (const auto& pc : st.drawing.cadPointClouds) pts += pc->pointCount();
    log.push_back("Loaded " + std::to_string(st.drawing.cadPointClouds.size()) + " point cloud(s): " +
                  std::to_string(pts) + " points.");
  }

  // Filled regions (ADR-011) — guarded with contains() so older internal document payload files load unchanged.
  st.drawing.cadFilledRegions.clear();
  if (doc.contains("filledRegions") && doc["filledRegions"].is_array()) {
    for (const auto& el : doc["filledRegions"])
      st.drawing.cadFilledRegions.push_back(FilledRegionFromJson(el));
  }
  st.drawing.cadFilledRegionAttrs.clear();
  if (doc.contains("filledRegionAttrs") && doc["filledRegionAttrs"].is_array()) {
    for (const auto& o : doc["filledRegionAttrs"])
      st.drawing.cadFilledRegionAttrs.push_back(EntityAttributesFromJson(o));
  }

  if (doc.contains("linetypes")) st.drawing.linetypes = LinetypesFromJson(doc["linetypes"]);  // else the DWG's table stands
  st.drawing.annotationScales.clear();
  if (doc.contains("annotationScales") && doc["annotationScales"].is_array()) {
    for (const auto& el : doc["annotationScales"]) {
      CadAnnotationScale s;
      s.name = el.value("name", std::string{});
      s.paperUnits = el.value("paperUnits", 1.0);
      s.drawingUnits = el.value("drawingUnits", 1.0);
      if (!s.name.empty() && s.paperUnits > 0.0 && s.drawingUnits > 0.0)
        st.drawing.annotationScales.push_back(std::move(s));
    }
    st.currentAnnotationScaleIndex = doc.value("currentAnnotationScaleIndex", -1);
    if (st.currentAnnotationScaleIndex >= static_cast<int>(st.drawing.annotationScales.size()))
      st.currentAnnotationScaleIndex = st.drawing.annotationScales.empty() ? -1 : 0;
  }

  st.drawing.viewportZoomScales.clear();
  st.currentViewportZoomScaleIndex = -1;
  if (doc.contains("viewportZoomScales") && doc["viewportZoomScales"].is_array()) {
    for (const auto& el : doc["viewportZoomScales"]) {
      CadAnnotationScale s;
      s.name = el.value("name", std::string{});
      s.paperUnits = el.value("paperUnits", 1.0);
      s.drawingUnits = el.value("drawingUnits", 1.0);
      if (!s.name.empty() && s.paperUnits > 0.0 && s.drawingUnits > 0.0)
        st.drawing.viewportZoomScales.push_back(std::move(s));
    }
    st.currentViewportZoomScaleIndex = doc.value("currentViewportZoomScaleIndex", -1);
    if (st.currentViewportZoomScaleIndex >= static_cast<int>(st.drawing.viewportZoomScales.size()))
      st.currentViewportZoomScaleIndex = st.drawing.viewportZoomScales.empty() ? -1 : 0;
  }

  st.dwgImportedLights.clear();
  st.dwgImportedSunPresent = false;
  st.dwgImportedLightList = {};
  st.dwgImportedLightListPresent = false;
  st.dwgImportedLightListDictKey.clear();
  if (doc.contains("dwgImportedLights") && doc["dwgImportedLights"].is_array()) {
    for (const auto& el : doc["dwgImportedLights"]) {
      CadDwgImportedLight l;
      l.name = el.value("name", std::string{});
      l.type = el.value("type", 2u);
      l.on = el.value("on", true);
      l.colorRgb24 = el.value("colorRgb24", 0xFFFFFFu);
      l.intensity = el.value("intensity", 1.0);
      if (el.contains("pos") && el["pos"].is_array() && el["pos"].size() >= 3) {
        l.posX = el["pos"][0].get<double>();
        l.posY = el["pos"][1].get<double>();
        l.posZ = el["pos"][2].get<double>();
      }
      if (el.contains("target") && el["target"].is_array() && el["target"].size() >= 3) {
        l.targetX = el["target"][0].get<double>();
        l.targetY = el["target"][1].get<double>();
        l.targetZ = el["target"][2].get<double>();
      }
      l.hotspotAngle = el.value("hotspotAngle", 0.0);
      l.falloffAngle = el.value("falloffAngle", 0.0);
      st.dwgImportedLights.push_back(std::move(l));
    }
  }
  if (doc.contains("dwgImportedSun") && doc["dwgImportedSun"].is_object()) {
    const auto& sun = doc["dwgImportedSun"];
    st.dwgImportedSun.on = sun.value("on", true);
    st.dwgImportedSun.colorRgb24 = sun.value("colorRgb24", 0xFFFFFFu);
    st.dwgImportedSun.intensity = sun.value("intensity", 1.0);
    st.dwgImportedSun.hasShadow = sun.value("hasShadow", true);
    st.dwgImportedSun.julianDay = sun.value("julianDay", 0u);
    st.dwgImportedSun.msecs = sun.value("msecs", 0u);
    st.dwgImportedSun.isDst = sun.value("isDst", false);
    st.dwgImportedSunPresent = true;
  }
  if (doc.contains("dwgImportedLightList") && doc["dwgImportedLightList"].is_object()) {
    const auto& reg = doc["dwgImportedLightList"];
    st.dwgImportedLightListPresent = true;
    st.dwgImportedLightList.classVersion = reg.value("classVersion", 1u);
    st.dwgImportedLightListDictKey = reg.value("dictKey", std::string{});
    if (reg.contains("entries") && reg["entries"].is_array()) {
      for (const auto& el : reg["entries"]) {
        CadDwgImportedLightListEntry e;
        e.name = el.value("name", std::string{});
        st.dwgImportedLightList.entries.push_back(std::move(e));
      }
    }
    if (st.dwgImportedLightListDictKey.empty())
      st.dwgImportedLightListDictKey = "Default";
  }

  st.drawing.drawingLayerTable.clear();
  if (doc.contains("layers") && doc["layers"].is_array()) {
    for (const auto& o : doc["layers"])
      st.drawing.drawingLayerTable.push_back(CadLayerRowFromJson(o));
  }

  st.drawing.surveyPoints.clear();
  if (doc.contains("surveyPoints") && doc["surveyPoints"].is_array()) {
    for (const auto& o : doc["surveyPoints"]) {
      SurveyPoint p;
      p.id = o.value("id", 0);
      p.easting = o.value("easting", 0.0);
      p.northing = o.value("northing", 0.0);
      p.elevation = o.value("elevation", 0.0);
      if (o.contains("description") && o["description"].is_string())
        p.description = o["description"].get<std::string>();
      // Absent in every pre-REQ-066 file, which is exactly the "loads empty and falls back to
      // description" case the acceptance calls for — not an error, not a copy of the description.
      if (o.contains("rawDescription") && o["rawDescription"].is_string())
        p.rawDescription = o["rawDescription"].get<std::string>();
      if (o.contains("layer") && o["layer"].is_string())
        p.layer = o["layer"].get<std::string>();
      p.styleName = o.value("styleName", std::string("Standard"));
      p.labelStyleName = o.value("labelStyleName", std::string("Standard"));
      p.color = o.value("color", std::string("ByLayer"));
      p.labelSuppressed = o.value("labelSuppressed", false);
      const int ls = o.value("labelStyle", static_cast<int>(SurveyPointLabelStyle::NumberDesc));
      if (ls >= 0 && ls <= static_cast<int>(SurveyPointLabelStyle::ElevDesc))
        p.labelStyle = static_cast<SurveyPointLabelStyle>(ls);
      // The pre-REQ-076 "labelMtextAnnIndex" is deliberately not read: a legacy file's links are
      // rebuilt from the annotation side alone (see ReconcileSurveyLabelLinks), which needs one
      // direction, not two that could disagree.
      p.labelMtextAnnId = o.value("labelMtextAnnId", static_cast<std::uint64_t>(0));
      if (o.contains("capturedAtIso") && o["capturedAtIso"].is_string()) p.capturedAtIso = o["capturedAtIso"].get<std::string>();
      if (o.contains("shotOrder") && o["shotOrder"].is_number_integer()) p.shotOrder = std::max(0, o["shotOrder"].get<int>());
      if (o.contains("setupNumber") && o["setupNumber"].is_number_integer()) p.setupNumber = std::max(0, o["setupNumber"].get<int>());
      st.drawing.surveyPoints.push_back(std::move(p));
    }
  }
  st.drawing.surveyPointStyles.clear();
  if (doc.contains("surveyPointStyles") && doc["surveyPointStyles"].is_array()) {
    for (const auto& o : doc["surveyPointStyles"]) {
      if (!o.is_object()) continue;
      SurveyPointStyleDefinition style;
      style.name = o.value("name", style.name);
      if (style.name.empty()) continue;
      style.description = o.value("description", std::string());
      style.createdBy = o.value("createdBy", std::string());
      style.lastModifiedBy = o.value("lastModifiedBy", std::string());
      style.crossSpanPlottedInches = o.value("crossSpanPlottedInches", style.crossSpanPlottedInches);
      style.color = o.value("color", style.color);
      style.labelStyleName = o.value("labelStyleName", style.labelStyleName);
      style.markerVisible = o.value("markerVisible", style.markerVisible);
      style.labelVisible = o.value("labelVisible", style.labelVisible);
      style.annotative = o.value("annotative", style.annotative);
      style.hasExplicitMarkerGeometry = o.value("hasExplicitMarkerGeometry", false);
      style.markerType = o.value("markerType", style.markerType);
      style.customMarker = o.value("customMarker", style.customMarker);
      style.markerOverlay = o.value("markerOverlay", style.markerOverlay);
      style.markerSizeType = o.value("markerSizeType", style.markerSizeType);
      style.markerOrientation = o.value("markerOrientation", style.markerOrientation);
      style.markerDisplay3dType = o.value("markerDisplay3dType", style.markerDisplay3dType);
      style.markerSize = o.value("markerSize", style.markerSize);
      style.markerRotationRad = o.value("markerRotationRad", style.markerRotationRad);
      style.markerFixedScale = o.value("markerFixedScale", style.markerFixedScale);
      style.markerElevation = o.value("markerElevation", style.markerElevation);
      style.markerScaleFactor = o.value("markerScaleFactor", style.markerScaleFactor);
      style.markerBlockName = o.value("markerBlockName", style.markerBlockName);
      if (o.contains("displayComponents") && o["displayComponents"].is_array()) {
        const auto& components = o["displayComponents"];
        for (std::size_t i = 0; i < std::min(components.size(), style.displayComponents.size()); ++i) {
          if (!components[i].is_object()) continue;
          auto& component = style.displayComponents[i];
          component.visible = components[i].value("visible", component.visible);
          component.color = components[i].value("color", component.color);
          component.layer = components[i].value("layer", component.layer);
          component.linetype = components[i].value("linetype", component.linetype);
          component.lineweight = components[i].value("lineweight", component.lineweight);
          component.linetypeScale = components[i].value("linetypeScale", component.linetypeScale);
        }
      }
      st.drawing.surveyPointStyles.push_back(std::move(style));
    }
  }
  if (st.drawing.surveyPointStyles.empty()) st.drawing.surveyPointStyles = DefaultSurveyPointStyles();
  st.drawing.surveyPointLabelStyles.clear();
  if (doc.contains("surveyPointLabelStyles") && doc["surveyPointLabelStyles"].is_array()) {
    for (const auto& o : doc["surveyPointLabelStyles"]) {
      if (!o.is_object()) continue;
      SurveyPointLabelStyleDefinition style;
      style.name = o.value("name", style.name);
      if (style.name.empty()) continue;
      if (o.contains("templates") && o["templates"].is_object())
        style.templates = SurveyLabelTemplatesFromJson(o["templates"]);
      style.fontFamily = o.value("fontFamily", style.fontFamily);
      style.textHeightPlottedInches = o.value("textHeightPlottedInches", style.textHeightPlottedInches);
      style.color = o.value("color", style.color);
      style.visible = o.value("visible", true);
      if (o.contains("civilTextContents") && o["civilTextContents"].is_array())
        for (const auto& content : o["civilTextContents"])
          if (content.is_string()) style.civilTextContents.push_back(content.get<std::string>());
      style.description = o.value("description", std::string());
      style.layer = o.value("layer", std::string());
      style.createdBy = o.value("createdBy", style.createdBy);
      style.lastModifiedBy = o.value("lastModifiedBy", style.lastModifiedBy);
      style.orientationReference = o.value("orientationReference", style.orientationReference);
      style.planReadable = o.value("planReadable", true);
      style.leaderVisible = o.value("leaderVisible", true);
      style.leaderArrowSizeInches = o.value("leaderArrowSizeInches", style.leaderArrowSizeInches);
      style.leaderColor = o.value("leaderColor", style.leaderColor);
      style.draggedTextHeightInches = o.value("draggedTextHeightInches", style.draggedTextHeightInches);
      style.draggedBorderVisible = o.value("draggedBorderVisible", false);
      if (o.contains("components") && o["components"].is_array()) {
        for (const auto& c : o["components"]) {
          if (!c.is_object()) continue;
          SurveyPointLabelComponent comp;
          comp.name = c.value("name", comp.name);
          comp.visible = c.value("visible", true);
          comp.anchorComponent = c.value("anchorComponent", comp.anchorComponent);
          comp.anchorPoint = c.value("anchorPoint", comp.anchorPoint);
          comp.contents = c.value("contents", comp.contents);
          comp.textHeightPlottedInches = c.value("textHeightPlottedInches", comp.textHeightPlottedInches);
          comp.rotationDeg = c.value("rotationDeg", 0.0);
          comp.attachment = c.value("attachment", comp.attachment);
          comp.xOffsetInches = c.value("xOffsetInches", 0.0);
          comp.yOffsetInches = c.value("yOffsetInches", 0.0);
          comp.color = c.value("color", comp.color);
          comp.borderVisible = c.value("borderVisible", false);
          comp.backgroundMask = c.value("backgroundMask", false);
          comp.borderGapInches = c.value("borderGapInches", comp.borderGapInches);
          style.components.push_back(std::move(comp));
        }
      }
      st.drawing.surveyPointLabelStyles.push_back(std::move(style));
    }
  }
  if (st.drawing.surveyPointLabelStyles.empty()) st.drawing.surveyPointLabelStyles = DefaultSurveyPointLabelStyles();

  st.drawing.createPointsNextId = doc.value("createPointsNextId", 1);
  st.drawing.pointVisibility = projpts::Rules{};  // REQ-377: absent -> show every point of the project
  if (doc.contains("pointVisibility") && doc["pointVisibility"].is_object()) {
    const json& v = doc["pointVisibility"];
    projpts::Rules& r = st.drawing.pointVisibility;
    r.idRanges = v.value("idRanges", std::string());
    r.description = v.value("description", std::string());
    r.useElevation = v.value("useElevation", false);
    r.elevMin = v.value("elevMin", 0.0);
    r.elevMax = v.value("elevMax", 0.0);
    r.group = v.value("group", std::string());
    r.sourceDrawing = v.value("sourceDrawing", std::string());
    r.shown = projpts::IdsFromText(v.value("shown", std::string()));
    r.hidden = projpts::IdsFromText(v.value("hidden", std::string()));
  }
  st.drawing.pointLooks = PointLooksFromJson(doc);
  if (doc.contains("createPointsOptions") && doc["createPointsOptions"].is_object())
    st.drawing.createPointsOpts = CreatePointsOptionsFromJson(doc["createPointsOptions"]);
  else
    st.drawing.createPointsOpts = CreatePointsOptions{};

  CadCoord::MaybeRebaseLargeCoordinates(st, &log);

  // Saved view (REQ-055). Applied AFTER the rebase above, because that is what fixes
  // worldDocumentOrigin — converting the stored world pan to local any earlier would use an origin the
  // drawing no longer has. Files written before this key fall back to framing the drawing, which is
  // still better than the default view they get today; an empty drawing keeps the default.
  if (doc.contains("view") && doc["view"].is_object()) {
    const json& view = doc["view"];
    const double panWorldX = view.value("panWorldX", 0.0);
    const double panWorldY = view.value("panWorldY", 0.0);
    const float zoom = view.value("zoom", 1.f);
    st.viewportPanX = panWorldX - st.drawing.worldDocumentOriginX;
    st.viewportPanY = panWorldY - st.drawing.worldDocumentOriginY;
    // Clamp to the range the zoom controls themselves use, so a corrupt or hand-edited value cannot
    // leave the drawing on an unrecoverable view (REQ-201).
    st.viewportZoom = std::clamp(zoom, 1.e-9f, 1.e9f);
    // Absent keys give plan view at world elevation, which is how every pre-3D drawing loads.
    // Elevation is clamped for the same reason the zoom is: a hand-edited value must not leave the
    // camera somewhere it cannot be recovered from (REQ-201).
    st.viewportPanZ = view.value("panZ", 0.0);
    st.viewportAzimuthDeg = view.value("azimuthDeg", 0.f);
    st.viewportElevationDeg = std::clamp(view.value("elevationDeg", 90.f), -90.f, 90.f);
    st.viewportRollDeg = view.value("rollDeg", 0.f);  // #153
    if (!std::isfinite(st.viewportRollDeg))
      st.viewportRollDeg = 0.f;
    // Projection (REQ-309). An absent key — every drawing saved before this build — is
    // orthographic, which is what makes a legacy file render identically to pre-change. Anything
    // other than the one recognised spelling is treated as orthographic rather than rejected: a
    // hand-edited value should degrade to the safe default, not refuse the file (REQ-201).
    st.viewportProjection = (view.value("projection", std::string()) == "perspective")
                                ? Camera::Projection::Perspective
                                : Camera::Projection::Orthographic;
    st.viewportFovDeg = std::clamp(view.value("fovDeg", kDefaultFovDeg), kMinFovDeg, kMaxFovDeg);
    if (!std::isfinite(st.viewportFovDeg))
      st.viewportFovDeg = kDefaultFovDeg;
    // The UCS (REQ-154). A full frame wins; `ucsElevation` alone is what every drawing saved before
    // the UCS command carries, and still loads as the elevated world-parallel plane it described.
    // A frame that does not survive its own validity check is DISCARDED rather than adopted: a
    // hand-edited or truncated basis would silently skew every coordinate the user then entered,
    // and falling back to the WCS is the one outcome that cannot be wrong (REQ-201).
    auto readVec = [](const json& j, const char* key, ray3d::Vec3 fallback) {
      const auto it = j.find(key);
      if (it == j.end() || !it->is_array() || it->size() != 3)
        return fallback;
      return ray3d::Vec3{(*it)[0].get<double>(), (*it)[1].get<double>(), (*it)[2].get<double>()};
    };
    auto readUcs = [&](const json& j, ucs::Ucs* out) {
      ucs::Ucs u;
      u.origin = readVec(j, "origin", {0.0, 0.0, 0.0});
      u.xAxis = readVec(j, "xAxis", {1.0, 0.0, 0.0});
      u.yAxis = readVec(j, "yAxis", {0.0, 1.0, 0.0});
      u.zAxis = readVec(j, "zAxis", {0.0, 0.0, 1.0});
      if (!std::isfinite(u.origin.x) || !std::isfinite(u.origin.y) || !std::isfinite(u.origin.z))
        return false;
      if (!ucs::IsRightHandedOrthonormal(u, 1e-6))
        return false;
      *out = u;
      return true;
    };

    st.activeUcs = ucs::Ucs{};
    const auto ucsIt = view.find("ucs");
    if (ucsIt != view.end() && ucsIt->is_object()) {
      if (!readUcs(*ucsIt, &st.activeUcs))
        st.activeUcs = ucs::Ucs{};
    } else {
      st.activeUcs.origin.z = view.value("ucsElevation", 0.0);
    }
    st.ucsFollow = view.value("ucsFollow", false);
    st.drawing.ucsNamed.clear();
    const auto namedIt = view.find("namedUcs");
    if (namedIt != view.end() && namedIt->is_array()) {
      for (const auto& entry : *namedIt) {
        if (!entry.is_object())
          continue;
        NamedUcs n;
        n.name = entry.value("name", std::string());
        if (n.name.empty() || !readUcs(entry, &n.frame))
          continue;
        st.drawing.ucsNamed.push_back(std::move(n));
      }
    }

    // Named views (REQ-106). A view whose numbers are not finite is DISCARDED rather than loaded:
    // restoring it would send the camera somewhere it cannot come back from, and losing one saved
    // bookmark is a far smaller harm than a drawing you cannot look at (REQ-201).
    st.drawing.namedViews.clear();
    const auto nvIt = view.find("namedViews");
    if (nvIt != view.end() && nvIt->is_array()) {
      for (const auto& entry : *nvIt) {
        if (!entry.is_object())
          continue;
        NamedView v;
        v.name = entry.value("name", std::string());
        if (v.name.empty())
          continue;
        v.panX = entry.value("panX", 0.0);
        v.panY = entry.value("panY", 0.0);
        v.panZ = entry.value("panZ", 0.0);
        v.zoom = entry.value("zoom", 1.f);
        v.azimuthDeg = entry.value("azimuthDeg", 0.f);
        v.elevationDeg = std::clamp(entry.value("elevationDeg", 90.f), -90.f, 90.f);
        v.rollDeg = entry.value("rollDeg", 0.f);  // #153
        // REQ-309, same defaulting rule as the active view above.
        v.projection = (entry.value("projection", std::string()) == "perspective")
                           ? Camera::Projection::Perspective
                           : Camera::Projection::Orthographic;
        v.fovDeg = std::clamp(entry.value("fovDeg", kDefaultFovDeg), kMinFovDeg, kMaxFovDeg);
        if (!std::isfinite(v.fovDeg))
          v.fovDeg = kDefaultFovDeg;
        if (!std::isfinite(v.panX) || !std::isfinite(v.panY) || !std::isfinite(v.panZ) ||
            !std::isfinite(v.zoom) || v.zoom <= 0.f || !std::isfinite(v.azimuthDeg) ||
            !std::isfinite(v.rollDeg))
          continue;
        const auto vu = entry.find("ucs");
        if (vu != entry.end() && vu->is_object() && !readUcs(*vu, &v.ucs))
          v.ucs = ucs::Ucs{};  // a broken frame falls back to World, as the active one does
        st.drawing.namedViews.push_back(std::move(v));
      }
    }
    st.activeViewName = view.value("activeViewName", std::string());
    // A name that no longer resolves is dropped rather than shown: the ribbon would otherwise claim
    // the camera is sitting in a view the drawing does not contain.
    if (!st.activeViewName.empty() && !FindNamedView(st, st.activeViewName))
      st.activeViewName.clear();
  } else {
    const int fbW = std::max(st.viewportLastFbW, 1);
    const int fbH = std::max(st.viewportLastFbH, 1);
    CadCoord::FitViewportToDrawing(st, static_cast<float>(fbW) / static_cast<float>(fbH), fbW, fbH);
  }

  // Survey-point ↔ label links (REQ-076). Ids must exist before either branch runs: the legacy path
  // writes an annotation's id into a point, and the current path validates against ids.
  EnsureAttrCounts(st);
  EnsureEntityIds(st);

  // A file with no document-level "nextEntityId" predates REQ-076, so every label link in it is an
  // array index. One flag for the whole file rather than a per-annotation marker, because the format
  // changed as a unit — a file cannot be half-migrated.
  const bool legacyIndexLinks = !doc.contains("nextEntityId");

  if (legacyIndexLinks) {
    // Rebuild both halves from the annotation side. That direction alone is sufficient, and using
    // only one source means the two cannot contradict each other — which the old index pair could,
    // and which is why the code below it existed at all.
    for (SurveyPoint& p : st.drawing.surveyPoints)
      p.labelMtextAnnId = 0;
    int migrated = 0;
    int skippedNotMtext = 0;
    int skippedBadIndex = 0;
    int skippedNoId = 0;
    for (size_t ai = 0; ai < st.drawing.cadAnnotations.size(); ++ai) {
      CadAnnotation& a = st.drawing.cadAnnotations[ai];
      const int legacyPointIndex = a.surveyPointLabelForId;  // still an index on this path
      a.surveyPointLabelForId = -1;
      if (legacyPointIndex < 0)
        continue;  // not a label at all — an ordinary annotation
      if (a.kind != CadAnnotation::Kind::Mtext) {
        ++skippedNotMtext;
        continue;
      }
      if (static_cast<size_t>(legacyPointIndex) >= st.drawing.surveyPoints.size()) {
        ++skippedBadIndex;
        continue;
      }
      const std::uint64_t annId = st.drawing.cadAnnotationAttrs[ai].id;
      if (annId == 0) {
        // Would silently produce an unlinked label and a duplicate on the next step (REQ-201).
        ++skippedNoId;
        continue;
      }
      SurveyPoint& p = st.drawing.surveyPoints[static_cast<size_t>(legacyPointIndex)];
      a.surveyPointLabelForId = p.id;
      p.labelMtextAnnId = annId;
      ++migrated;
    }
    if (migrated > 0 || skippedNotMtext > 0 || skippedBadIndex > 0 || skippedNoId > 0) {
      std::string msg = "Migrated " + std::to_string(migrated) +
                        " survey-point label link(s) from the pre-REQ-076 format.";
      if (skippedNotMtext > 0)
        msg += " Skipped " + std::to_string(skippedNotMtext) + " (annotation is not MTEXT).";
      if (skippedBadIndex > 0)
        msg += " Skipped " + std::to_string(skippedBadIndex) + " (point index out of range).";
      if (skippedNoId > 0)
        msg += " Skipped " + std::to_string(skippedNoId) + " (annotation had no entity id).";
      log.push_back(msg);
    }
    return;
  }

  // Current files: drop any half-link. Both directions must agree, or neither is trusted — a label
  // pointing at a point that does not point back is an orphan, not a label.
  for (SurveyPoint& p : st.drawing.surveyPoints) {
    const int ai = FindSurveyLabelAnnIndex(st, p);
    if (ai < 0 || st.drawing.cadAnnotations[static_cast<size_t>(ai)].kind != CadAnnotation::Kind::Mtext ||
        st.drawing.cadAnnotations[static_cast<size_t>(ai)].surveyPointLabelForId != p.id)
      p.labelMtextAnnId = 0;
  }
  for (size_t ai = 0; ai < st.drawing.cadAnnotations.size(); ++ai) {
    CadAnnotation& a = st.drawing.cadAnnotations[ai];
    if (a.surveyPointLabelForId < 0)
      continue;
    // No points here: in a project they arrive later, so keep whose label this is until then.
    if (st.drawing.surveyPoints.empty() && a.kind == CadAnnotation::Kind::Mtext)
      RememberPointLabel(st.drawing.pointLooks, a.surveyPointLabelForId, st.drawing.cadAnnotationAttrs[ai].id);
    const int pi = SurveyPointIndexForId(st, a.surveyPointLabelForId);
    if (pi < 0 || st.drawing.surveyPoints[static_cast<size_t>(pi)].labelMtextAnnId != st.drawing.cadAnnotationAttrs[ai].id)
      a.surveyPointLabelForId = -1;
  }
}

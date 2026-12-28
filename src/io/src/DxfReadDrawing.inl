bool ImportDxfFile_Impl(AppCommandState& st, const char* pathUtf8, std::vector<std::string>& log,
                        const NativeDxfDimensions* nativeDimensions = nullptr) {
  if (!pathUtf8 || pathUtf8[0] == '\0') {
    log.push_back("DXF import — no path.");
    return false;
  }
  std::vector<DxfPair> pairs;
  std::string err;
  const std::filesystem::path p = std::filesystem::u8path(pathUtf8);
  if (!LoadDxfPairs(p, &pairs, &err)) {
    log.push_back(err);
    return false;
  }

  const auto plotStyleNamesByHandle = BuildPlotStyleNamesByHandle(pairs);

  std::unordered_map<std::string, std::pair<size_t, size_t>> blockDefs;
  CollectBlockDefinitions(pairs, &blockDefs);

  std::unordered_map<std::string, DxfTextStyle> textStyles;
  BuildTextStyleTable(pairs, &textStyles);
  RegisterDxfTextStylesIntoDrawing(st, textStyles);  // REQ-044: imported STYLEs become live text styles

  size_t eb = 0, ee = 0;
  const bool hasEntitiesSec = FindSectionBounds(pairs, "ENTITIES", &eb, &ee);
  size_t mb = 0, me = 0;
  const bool hasModelSpace = FindModelSpaceEntityRange(pairs, &mb, &me);

  if (!hasEntitiesSec && !hasModelSpace) {
    log.push_back(
        "DXF import — no ENTITIES section and no *MODEL_SPACE block found. Save as ASCII DXF (not Binary) from AutoCAD.");
    return false;
  }

  // Import replaces the CAD drawing, but KEEPS survey points already in the session (e.g. CSV-imported)
  // so the two orders — points-then-DXF and DXF-then-points — behave the same. Points embedded in the
  // DXF are reconstructed below and merged with the existing ones (ID conflicts resolved via a prompt).
  const double oldOriginX = st.drawing.worldDocumentOriginX;
  const double oldOriginY = st.drawing.worldDocumentOriginY;
  ResetCadToolStateToIdle(st);
  ClearCadGeometry(st);  // zeroes the document origin and drops all annotations (incl. survey labels)
  ImportDxfBlockDefinitions(pairs, blockDefs, st, plotStyleNamesByHandle, textStyles, log);
  ApplyDxfLayerTable(pairs, plotStyleNamesByHandle, st, log);
  ImportDxfTableStyles(pairs, st);
  st.selectedSurveyPointIndices.clear();
  const bool hadExistingPoints = !st.drawing.surveyPoints.empty();
  if (hadExistingPoints) {
    // The points are still in the OLD local frame but the origin is now 0; move them to world space so the
    // origin established below rebases them with the new geometry. Their label links were just cleared, so
    // reset each so EnsureSurveyPointLabelMtext rebuilds fresh labels.
    if (oldOriginX != 0.0 || oldOriginY != 0.0)
      CadCoord::ShiftAllStorageBy(st, oldOriginX, oldOriginY);
    for (SurveyPoint& p : st.drawing.surveyPoints)
      p.labelMtextAnnId = 0;
  }

  // Parse HEADER $EXTMIN/$EXTMAX to set the world origin before entity parsing.
  // This lets appendSegXF subtract a near-zero offset before the double→float cast,
  // preserving sub-unit precision for state-plane coordinates (Civil 3D, etc.).
  {
    size_t hb = 0, he = 0;
    if (FindSectionBounds(pairs, "HEADER", &hb, &he)) {
      double minX = 0, minY = 0, maxX = 0, maxY = 0;
      bool gotMin = false, gotMax = false;
      for (size_t k = hb; k < he; ++k) {
        if (pairs[k].code != 9)
          continue;
        const bool isMin = (pairs[k].value == "$EXTMIN");
        const bool isMax = (pairs[k].value == "$EXTMAX");
        if (!isMin && !isMax)
          continue;
        double vx = 0, vy = 0;
        bool hx = false, hy = false;
        for (size_t kk = k + 1; kk < he && pairs[kk].code != 9; ++kk) {
          if (pairs[kk].code == 10) { ParseDouble(pairs[kk].value, &vx); hx = true; }
          else if (pairs[kk].code == 20) { ParseDouble(pairs[kk].value, &vy); hy = true; }
        }
        if (hx && hy) {
          if (isMin) { minX = vx; minY = vy; gotMin = true; }
          else       { maxX = vx; maxY = vy; gotMax = true; }
        }
      }
      // Drawing unit (REQ-022): adopt $INSUNITS as a relabel only — never scale
      // coordinates, so the import stays 1:1 (REQ-002). Only the offered codes are
      // accepted; anything else leaves the current unit unchanged.
      for (size_t k = hb; k < he; ++k) {
        if (pairs[k].code != 9 || pairs[k].value != "$INSUNITS")
          continue;
        for (size_t kk = k + 1; kk < he && pairs[kk].code != 9; ++kk) {
          if (pairs[kk].code == 70) {
            int u = 0;
            if (ParseIntFlexible(pairs[kk].value, &u) && CadDrawingInsUnitsOffered(u))
              st.drawing.drawingInsUnits = u;
            break;
          }
        }
        break;
      }

      // Only trust HEADER extents if min and max are in the same coordinate system.
      // Civil 3D sometimes writes $EXTMIN in local/paper space and $EXTMAX in state-plane
      // (or vice-versa), producing a span of millions of feet. A span > 1e6 ft (~190 miles)
      // signals a mixed-system HEADER — ignore it and fall back to entity scanning below.
      const double spanX = gotMin && gotMax ? std::fabs(maxX - minX) : 0.0;
      const double spanY = gotMin && gotMax ? std::fabs(maxY - minY) : 0.0;
      const bool headerSane = std::max(spanX, spanY) < 1e6;
      // Only rebase when the coordinates are actually large enough to need it (#94).
      //
      // `internal document payload` load has always been gated this way — `MaybeRebaseLargeCoordinates` fires only above
      // `kLargeCoordinateRebaseThreshold`. DXF import was not, and rebased on EVERY import, so a
      // drawing spanning 150 units had its origin moved to the extents centre and every stored
      // float re-rounded — buying no precision whatsoever, since local storage only helps when the
      // world coordinates are large. That re-rounding is what walked the drawing ~2e-6 further on
      // every export/import cycle, monotonically, with no convergence (#94).
      //
      // The magnitude test reads the HEADER extents rather than the geometry, because at this point
      // no geometry has been parsed — the origin has to be established before `appendSegXF` casts
      // anything to float, which is the entire reason this block runs first.
      const double headerMag =
          std::max({std::fabs(minX), std::fabs(maxX), std::fabs(minY), std::fabs(maxY)});
      if (headerSane && headerMag >= CadCoord::kLargeCoordinateRebaseThreshold) {
        // ApplyDocumentOriginRebase (rather than a blind assignment) so any survey points kept from the
        // session are shifted into the new origin's local frame instead of being left in the old one.
        if (gotMin && gotMax && (spanX > 0.0 || spanY > 0.0)) {
          CadCoord::ApplyDocumentOriginRebase(st, 0.5 * (minX + maxX), 0.5 * (minY + maxY), &log);
        } else if (gotMin) {
          CadCoord::ApplyDocumentOriginRebase(st, minX, minY, &log);
        }
      }
    }
  }

  // If HEADER gave no usable origin, scan entity coordinates for the first large-magnitude
  // value to use as the world origin (avoids float precision loss for state-plane coordinates).
  if (st.drawing.worldDocumentOriginX == 0.0 && st.drawing.worldDocumentOriginY == 0.0) {
    double candX = 0.0, candY = 0.0;
    auto prescanEntities = [&](size_t a, size_t b) {
      bool gotX = false, gotY = false;
      for (size_t k = a; k < b; ++k) {
        if (!gotX && pairs[k].code == 10) {
          double v = 0;
          if (ParseDouble(pairs[k].value, &v) && std::fabs(v) > 10000.0) {
            candX = v; gotX = true;
          }
        }
        if (!gotY && pairs[k].code == 20) {
          double v = 0;
          if (ParseDouble(pairs[k].value, &v) && std::fabs(v) > 10000.0) {
            candY = v; gotY = true;
          }
        }
        if (gotX && gotY) break;
      }
    };
    if (hasEntitiesSec) prescanEntities(eb, ee);
    else if (hasModelSpace) prescanEntities(mb, me);
    // Rebase (not assign) so kept survey points shift into the new local frame.
    if (candX != 0.0 || candY != 0.0)
      CadCoord::ApplyDocumentOriginRebase(st, candX, candY, &log);
  }

  double coordMagMax = 0;
  int skippedPaper = 0;
  int skippedViewport = 0;
  int skipped = 0;
  // Curves whose group 210 is a zero-length vector (REQ-312). A malformed file: the extrusion names
  // no plane, so there is no frame to read the entity's coordinates in. Refused and counted rather
  // than quietly taken as flat, which would place the curve somewhere it is not (REQ-201).
  int degenerateExtrusions = 0;
  std::unordered_map<std::string, int> skipHist;
  std::vector<SurveyPoint> embeddedPoints;  // GOSURVEY XDATA points, local coords (rel. parse-time origin)
  const Affine2D xfRoot{};
  if (hasEntitiesSec)
    ParseEntityRegion(pairs, eb, ee, st, plotStyleNamesByHandle, &blockDefs, xfRoot, 0, &coordMagMax, &skippedPaper,
                      &skippedViewport, &skipped, &skipHist, &embeddedPoints, &textStyles,
                      &degenerateExtrusions, /*preserveInsertRefs=*/true, nativeDimensions, /*restoreExportedDimensions=*/true);

  // Polylines count as geometry. Before they had a sink of their own, a file holding nothing but
  // polylines still filled userLinesFlat; now it does not, and without this a polyline-only DXF
  // would be judged empty and read a SECOND time out of the *MODEL_SPACE block — duplicating it.
  // Arcs and ellipses count as geometry too, and must be listed here for the same reason polylines
  // were: until #63 they always landed in `userLinesFlat` as tessellation, so this test could not
  // see them and did not need to. Now that they have stores of their own, a DXF holding nothing but
  // arcs would otherwise be judged empty and read a SECOND time from the *MODEL_SPACE block —
  // duplicating every entity in it.
  const bool noDimensions = std::none_of(st.drawing.cadAnnotations.begin(), st.drawing.cadAnnotations.end(),
                                         CadAnnotationIsDimension);
  const bool noGeom = noDimensions && st.drawing.userLinesFlat.empty() && st.drawing.userCirclesCxCyZR.empty() &&
                      st.drawing.userPolylineOffsets.empty() && st.drawing.userArcs.empty() && st.drawing.userEllipses.empty() &&
                      st.drawing.cadSplines.empty() && st.drawing.cadPoints.empty() && st.drawing.cadFilledRegions.empty();
  if ((!hasEntitiesSec || noGeom) && hasModelSpace) {
    if (!hasEntitiesSec)
      log.push_back("DXF import — ENTITIES section missing; reading geometry from *MODEL_SPACE block.");
    else if (noGeom)
      log.push_back("DXF import — ENTITIES empty after model-space filter; reading geometry from *MODEL_SPACE block.");
    ParseEntityRegion(pairs, mb, me, st, plotStyleNamesByHandle, &blockDefs, xfRoot, 0, &coordMagMax, &skippedPaper,
                      &skippedViewport, &skipped, &skipHist, &embeddedPoints, &textStyles,
                      &degenerateExtrusions, /*preserveInsertRefs=*/true, nativeDimensions, /*restoreExportedDimensions=*/true);
  }

  const size_t nLines = st.drawing.lineCount();
  const size_t nCirc = st.drawing.circleCount();
  const size_t nPoly = st.drawing.userPolylineOffsets.empty() ? 0 : st.drawing.userPolylineOffsets.size() - 1;
  std::ostringstream os;
  os << "DXF import — " << nLines << " line segment(s), " << nCirc << " circle(s), " << nPoly
     << " polyline(s).";
  log.push_back(os.str());
  if (ImportDxfPaperSpace(pairs, st, blockDefs, textStyles, hasEntitiesSec, eb, ee, log, nativeDimensions) > 0)
    skippedPaper = 0;  // read onto their layouts instead (issue #768)
  ActivateDxfCurrentTab(pairs, st);
  if (skippedPaper > 0)
    log.push_back("DXF import — skipped " + std::to_string(skippedPaper) +
                  " paper-space-only ENTITIES (group 67); layouts/title blocks not imported.");
  if (skippedViewport > 0)
    log.push_back("DXF import — skipped " + std::to_string(skippedViewport) + " VIEWPORT record(s).");
  if (degenerateExtrusions > 0)
    log.push_back("DXF import — refused " + std::to_string(degenerateExtrusions) +
                  " ARC/CIRCLE record(s) whose group 210 extrusion is a zero-length vector.");
  if (skipped > 0) {
    log.push_back("DXF import — skipped " + std::to_string(skipped) + " unsupported ENTITIES record(s).");
    int printed = 0;
    for (const auto& kv : skipHist) {
      if (printed >= 8)
        break;
      log.push_back("  skipped \"" + kv.first + "\" × " + std::to_string(kv.second));
      ++printed;
    }
  }
  // Merge the DXF's embedded survey points with the session's existing ones. Embedded coords are local
  // (relative to the current/parse origin). Non-colliding IDs are added now so the rebase below shifts and
  // labels them with the rest; colliding IDs are converted to world coords and deferred to the conflict
  // modal (overwrite vs. offset). With no pre-existing points there are no conflicts — all just import.
  std::vector<SurveyPoint> embeddedConflictsWorld;
  {
    auto idInUse = [&](int id) {
      for (const SurveyPoint& p : st.drawing.surveyPoints)
        if (p.id == id)
          return true;
      return false;
    };
    for (SurveyPoint& sp : embeddedPoints) {
      if (hadExistingPoints && idInUse(sp.id)) {
        SurveyPoint w = sp;
        w.easting = sp.easting + st.drawing.worldDocumentOriginX;
        w.northing = sp.northing + st.drawing.worldDocumentOriginY;
        embeddedConflictsWorld.push_back(w);
      } else {
        sp.labelMtextAnnId = 0;
        st.drawing.surveyPoints.push_back(sp);
      }
    }
  }

  // #94: was an UNCONDITIONAL RebaseDrawingToLocalOrigin. `MaybeRebaseLargeCoordinates`
  // is the same call behind `internal document payload` load's two guards — it no-ops when the origin is already set (the
  // large-coordinate case, where the header block above just established it) and no-ops below
  // `kLargeCoordinateRebaseThreshold` (the small-drawing case, which is #94). So the composition is:
  //   small drawing            -> header skipped, this skips  -> origin stays (0,0), nothing re-rounds
  //   large, sane header       -> header fires, this no-ops   -> exactly one rebase
  //   large, missing/bad header-> header skipped, this fires  -> exactly one rebase
  CadCoord::MaybeRebaseLargeCoordinates(st, &log);
  {
    double rawMnX = 0., rawMxX = 0., rawMnY = 0., rawMxY = 0.;
    if (ComputeWorldExtents(st, &rawMnX, &rawMxX, &rawMnY, &rawMxY)) {
      char buf[256];
      std::snprintf(buf, sizeof(buf),
                    "DXF import — full local bbox: X %.6g..%.6g (span %.6g), Y %.6g..%.6g (span %.6g).", rawMnX,
                    rawMxX, rawMxX - rawMnX, rawMnY, rawMxY, rawMxY - rawMnY);
      log.push_back(buf);
    }
    double mnX = 0., mxX = 0., mnY = 0., mxY = 0.;
    int skipped = 0;
    if (ComputeRobustWorldExtents(st, &mnX, &mxX, &mnY, &mxY, &skipped)) {
      char buf[256];
      std::snprintf(
          buf, sizeof(buf),
          "DXF import — robust local bbox: X %.6g..%.6g (span %.6g), Y %.6g..%.6g (span %.6g), skipped=%d outlier(s).",
          mnX, mxX, mxX - mnX, mnY, mxY, mxY - mnY, skipped);
      log.push_back(buf);
    }
  }
  const int fbW = std::max(st.viewportLastFbW, 1);
  const int fbH = std::max(st.viewportLastFbH, 1);
  const float aspect = static_cast<float>(fbW) / static_cast<float>(fbH);
  if (CadCoord::FitViewportToDrawing(st, aspect, fbW, fbH)) {
    char buf[256];
    std::snprintf(buf, sizeof(buf),
                  "DXF import — zoom extents applied (pan=%.6g,%.6g zoom=%.6g fb=%dx%d).", st.viewportPanX,
                  st.viewportPanY, static_cast<double>(st.viewportZoom), fbW, fbH);
    log.push_back(buf);
  } else
    st.pendingZoomExtents = true;
  // REQ-023: regenerate the linked label for each reconstructed survey point
  // (their exported label MTEXTs were skipped above to avoid duplicates).
  for (size_t spi = 0; spi < st.drawing.surveyPoints.size(); ++spi)
    EnsureSurveyPointLabelMtext(st, spi, nullptr);

  // Embedded points whose IDs collide with existing session points were deferred; ask the user how to
  // reconcile them (overwrite the existing rows, or offset the imported IDs).
  if (!embeddedConflictsWorld.empty()) {
    int maxId = 0;
    for (const SurveyPoint& p : st.drawing.surveyPoints)
      maxId = std::max(maxId, p.id);
    st.pendingDxfConflictPoints = std::move(embeddedConflictsWorld);
    st.dxfPointConflictOffset = std::max(maxId, 1);  // default offset clears the existing range
    st.dxfPointConflictModalOpen = true;
    st.dxfPointConflictModalOpenRequested = true;
    log.push_back("DXF import — " + std::to_string(st.pendingDxfConflictPoints.size()) +
                  " imported survey point ID(s) conflict with existing points; choose overwrite or offset.");
  }

  std::vector<const CadBlockDefinition*> blocks;
  for (const CadBlockDefinition& def : st.drawing.blockDefs)
    blocks.push_back(&def);
  LogMissingHatchPatterns(st, blocks, "DXF import", "show no lines", &log);
  BumpCadGpuCache(st);
  return true;
}

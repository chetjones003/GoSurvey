
    std::string arg;
    const std::string what = UpperAscii(FirstWord(rest, &arg));
    if (what == "ANNKIND" || what == "ANNTEXT") {
      std::istringstream is(arg);
      int ix = -1;
      std::string want;
      const bool ok = (is >> ix) && ix >= 0 && (what == "ANNKIND" ? static_cast<bool>(is >> want)
                                                                  : static_cast<bool>(std::getline(is >> std::ws, want)));
      if (!ok) { Fail(run, "parse", "EXPECT " + what + " needs index and value, got: " + arg, sourceLine); return false; }
      if (static_cast<size_t>(ix) >= run.st.drawing.cadAnnotations.size()) {
        Fail(run, "state", "EXPECT " + what + ": annotation index out of range", sourceLine);
        return false;
      }
      const CadAnnotation& ann = run.st.drawing.cadAnnotations[static_cast<size_t>(ix)];
      const std::string got = what == "ANNKIND" ? std::string(AnnotationKindTag(ann.kind)) : ann.text;
      if (want != got) { Fail(run, "expect", what + ": annotation " + std::to_string(ix) + " expected " + want + ", got " + got, sourceLine); return false; }
    } else if (what == "DYNLABELS") {
      // EXPECT DYNLABELS <labels> — the boxes the point prompt's dynamic input shows right now,
      // e.g. `X Y`, `@ ΔX ΔY ΔZ`, `Distance < Angle` (REQ-354). Nothing typed yet: the prompt's own
      // opening layout.
      if (!SyncDynInput(run)) {
        Fail(run, "state", "EXPECT DYNLABELS: the active prompt has no point dynamic input", sourceLine);
        return false;
      }
      const std::string got = dyninput::LabelLine(run.dyn);
      if (got != Trim(arg)) {
        Fail(run, "expect", "DYNLABELS: expected '" + Trim(arg) + "', got '" + got + "'", sourceLine);
        return false;
      }
    } else if (what == "VERTEX" || what == "ELEVATION") {
      // EXPECT VERTEX    <kind> <entity> <vertex> <x> <y> <z>   — one vertex, in WORLD coordinates
      // EXPECT ELEVATION <kind> <entity> <z>                    — EVERY vertex of one entity, at z
      //
      // The oracle this suite was missing. Every other EXPECT counts entities, matches log text, or
      // checks a structural invariant, and none of those can see a drawing whose coordinates are
      // well-formed and wrong. `CheckDocumentInvariants` is a CORRUPTION oracle: a polyline with
      // every Z replaced by 0 is correctly strided, entirely finite, unchanged in count and id, and
      // so passes it — which is precisely how eight commands discarded elevation under a green
      // suite.
      //
      // ELEVATION asserts the whole entity rather than one vertex on purpose: "this polyline is at
      // 12" is the claim worth making, and it also catches a PARTIAL flattening that a single-vertex
      // check would walk past.
      //
      // Storage is local in XY and absolute in Z (ADR-025 (b)), so XY is lifted back to world before
      // comparing — otherwise expected numbers would silently depend on whether the drawing had been
      // rebased. Compared with VPFRAME's relative tolerance, and for the reason its comment gives.
      const bool wantVertex = (what == "VERTEX");
      std::istringstream vs(arg);
      std::string kind;
      long ei = -1;
      long vi = 0;
      double wx = 0., wy = 0., wz = 0.;
      const bool parsed = wantVertex ? static_cast<bool>(vs >> kind >> ei >> vi >> wx >> wy >> wz)
                                     : static_cast<bool>(vs >> kind >> ei >> wz);
      if (!parsed) {
        Fail(run, "parse",
             wantVertex ? "EXPECT VERTEX needs <kind> <entity> <vertex> <x> <y> <z>, got: " + arg
                        : "EXPECT ELEVATION needs <kind> <entity> <z>, got: " + arg,
             sourceLine);
        return false;
      }
      kind = UpperAscii(kind);

      // Collect the entity's vertices as (localX, localY, absoluteZ), whatever store it lives in.
      //
      // `float`, matching `CadCoord::WorldFromLocal`'s own parameters below: the stores are
      // `double` since ADR-054 Phase A, but the local->world conversion this oracle has to go
      // through is still float-in, so widening the collection alone would buy no precision and
      // would only move the narrowing one line further down. The casts are explicit so that is a
      // stated limit of the oracle rather than an accident of the store's type.
      std::vector<std::array<float, 3>> verts;
      std::string why;
      if (kind == "LINE") {
        const size_t base = static_cast<size_t>(ei) * 6;
        if (ei < 0 || base + 5 >= run.st.drawing.userLinesFlat.size())
          why = "no line at index " + std::to_string(ei) + " (there are " +
                std::to_string(run.st.drawing.userLinesFlat.size() / 6) + ")";
        else
          verts = {{{static_cast<float>(run.st.drawing.userLinesFlat[base]), static_cast<float>(run.st.drawing.userLinesFlat[base + 1]), static_cast<float>(run.st.drawing.userLinesFlat[base + 2])}},
                   {{static_cast<float>(run.st.drawing.userLinesFlat[base + 3]), static_cast<float>(run.st.drawing.userLinesFlat[base + 4]), static_cast<float>(run.st.drawing.userLinesFlat[base + 5])}}};
      } else if (kind == "POLYLINE") {
        const size_t n = PolylineCountOf(run.st);
        if (ei < 0 || static_cast<size_t>(ei) >= n)
          why = "no polyline at index " + std::to_string(ei) + " (there are " + std::to_string(n) + ")";
        else {
          const int b = run.st.drawing.userPolylineOffsets[static_cast<size_t>(ei)];
          const int e = run.st.drawing.userPolylineOffsets[static_cast<size_t>(ei) + 1];
          for (int v = b; v < e; ++v) {
            const size_t o = static_cast<size_t>(v) * 3;
            if (o + 2 < run.st.drawing.userPolylineVerts.size())
              verts.push_back({{static_cast<float>(run.st.drawing.userPolylineVerts[o]),
                                static_cast<float>(run.st.drawing.userPolylineVerts[o + 1]),
                                static_cast<float>(run.st.drawing.userPolylineVerts[o + 2])}});
          }
        }
      } else if (kind == "CIRCLE") {
        const size_t base = static_cast<size_t>(ei) * 4;
        if (ei < 0 || base + 3 >= run.st.drawing.userCirclesCxCyZR.size())
          why = "no circle at index " + std::to_string(ei) + " (there are " +
                std::to_string(run.st.drawing.userCirclesCxCyZR.size() / 4) + ")";
        else  // centre + elevation; the radius is not a coordinate
          verts = {{{static_cast<float>(run.st.drawing.userCirclesCxCyZR[base]), static_cast<float>(run.st.drawing.userCirclesCxCyZR[base + 1]),
                     static_cast<float>(run.st.drawing.userCirclesCxCyZR[base + 2])}}};
      } else if (kind == "ARC") {
        if (ei < 0 || static_cast<size_t>(ei) >= run.st.drawing.userArcs.size())
          why = "no arc at index " + std::to_string(ei) + " (there are " +
                std::to_string(run.st.drawing.userArcs.size()) + ")";
        else {
          const CadArc& a = run.st.drawing.userArcs[static_cast<size_t>(ei)];
          verts = {{{static_cast<float>(a.cx), static_cast<float>(a.cy), static_cast<float>(a.z)}}};
        }
      } else if (kind == "FEATURELINE") {
        const auto& offsets = run.st.drawing.featureLineOffsets;
        const size_t n = offsets.empty() ? 0 : offsets.size() - 1;
        if (ei < 0 || static_cast<size_t>(ei) >= n)
          why = "no feature line at index " + std::to_string(ei) + " (there are " + std::to_string(n) + ")";
        else {
          for (int v = offsets[static_cast<size_t>(ei)]; v < offsets[static_cast<size_t>(ei) + 1]; ++v) {
            const size_t o = static_cast<size_t>(v) * 3;
            if (o + 2 < run.st.drawing.featureLineVerts.size())
              verts.push_back({{static_cast<float>(run.st.drawing.featureLineVerts[o]),
                                static_cast<float>(run.st.drawing.featureLineVerts[o + 1]),
                                static_cast<float>(run.st.drawing.featureLineVerts[o + 2])}});
          }
        }
      } else {
        Fail(run, "parse",
             "EXPECT " + what + ": unknown kind " + kind + " (LINE/POLYLINE/CIRCLE/ARC/FEATURELINE)", sourceLine);
        return false;
      }
      if (!why.empty()) {
        Fail(run, "expect", "EXPECT " + what + ": " + why, sourceLine);
        return false;
      }

      auto near = [](double got, double want) {
        return std::fabs(got - want) <= 1e-4 * std::max(1.0, std::fabs(want));
      };
      if (wantVertex) {
        if (vi < 0 || static_cast<size_t>(vi) >= verts.size()) {
          Fail(run, "expect",
               "EXPECT VERTEX: " + kind + " " + std::to_string(ei) + " has no vertex " +
                   std::to_string(vi) + " (it has " + std::to_string(verts.size()) + ")",
               sourceLine);
          return false;
        }
        const auto& v = verts[static_cast<size_t>(vi)];
        double gx = 0., gy = 0.;
        CadCoord::WorldFromLocal(run.st, v[0], v[1], &gx, &gy);
        const double got[3] = {gx, gy, static_cast<double>(v[2])};
        const double wantXYZ[3] = {wx, wy, wz};
        const char* names[3] = {"x", "y", "z"};
        for (int k = 0; k < 3; ++k) {
          if (!near(got[k], wantXYZ[k])) {
            char msg[224];
            std::snprintf(msg, sizeof(msg), "EXPECT VERTEX %s %ld vertex %ld: %s is %.6f, expected %.6f",
                          kind.c_str(), ei, vi, names[k], got[k], wantXYZ[k]);
            Fail(run, "expect", msg, sourceLine);
            return false;
          }
        }
      } else {
        for (size_t k = 0; k < verts.size(); ++k) {
          if (!near(static_cast<double>(verts[k][2]), wz)) {
            char msg[224];
            std::snprintf(msg, sizeof(msg),
                          "EXPECT ELEVATION %s %ld: vertex %zu is at z %.6f, expected %.6f",
                          kind.c_str(), ei, k, static_cast<double>(verts[k][2]), wz);
            Fail(run, "expect", msg, sourceLine);
            return false;
          }
        }
      }
    } else if (what == "VPFRAME") {
      // EXPECT VPFRAME <centreX> <centreY> <scaleModelPerPaperIn> — the FLOATING viewport's framing
      // (REQ-123 / GitHub #100).
      //
      // A viewport's view is three numbers, and asserting the LOG line instead would assert a
      // `%.6g` rendering of them — which turns a float rounding at the sixth significant digit into
      // a red test about nothing. Compared with a relative tolerance for the same reason.
      std::istringstream vs(arg);
      double wantCx = 0., wantCy = 0., wantScale = 0.;
      if (!(vs >> wantCx >> wantCy >> wantScale)) {
        Fail(run, "parse", "EXPECT VPFRAME needs centreX centreY scale, got: " + arg, sourceLine);
        return false;
      }
      if (!InFloatingModelSpace(run.st) || run.st.floatingViewportLayout < 0 ||
          static_cast<size_t>(run.st.floatingViewportLayout) >= run.st.drawing.paperLayouts.size()) {
        Fail(run, "state", "EXPECT VPFRAME: not in floating model space — use CMD MSPACE first", sourceLine);
        return false;
      }
      const PaperLayout& FL = run.st.drawing.paperLayouts[static_cast<size_t>(run.st.floatingViewportLayout)];
      if (run.st.floatingViewportIndex < 0 ||
          static_cast<size_t>(run.st.floatingViewportIndex) >= FL.viewports.size()) {
        Fail(run, "state", "EXPECT VPFRAME: the floating viewport index is out of range", sourceLine);
        return false;
      }
      const Viewport& FV = FL.viewports[static_cast<size_t>(run.st.floatingViewportIndex)];
      const double gotCx = FV.modelCenterX;
      const double gotCy = FV.modelCenterY;
      const double gotScale = static_cast<double>(FV.scaleModelPerPaperIn);
      auto near = [](double got, double want) {
        return std::fabs(got - want) <= 1e-4 * std::max(1.0, std::fabs(want));
      };
      if (!near(gotCx, wantCx) || !near(gotCy, wantCy) || !near(gotScale, wantScale)) {
        char vb[256];
        std::snprintf(vb, sizeof(vb), "VPFRAME: expected centre %.6g, %.6g scale %.6g; got %.6g, %.6g scale %.6g",
                      wantCx, wantCy, wantScale, gotCx, gotCy, gotScale);
        Fail(run, "expect", vb, sourceLine);
        return false;
      }
    } else if (what == "SAMEFILE" || what == "DIFFERENTFILE") {
      const bool wantSame = (what == "SAMEFILE");
      // EXPECT SAMEFILE <a> <b> — compares embedded GoSurvey payload JSON. This is what makes the document-payload oracle
      // expressible in a transcript rather than needing a separate build-system step, which in turn
      // is what lets the fuzzer generate it.
      //
      // EXPECT DIFFERENTFILE <a> <b> is its counterpart, and it exists for one reason: an oracle
      // shaped "do something, undo it, compare" PASSES TRIVIALLY when the something did not happen.
      // A check that cannot fail reports success forever, which is the failure mode this harness has
      // already been bitten by twice (docs/fuzz-harness.md §8). DIFFERENTFILE is how a generated
      // transcript asserts that the document actually MOVED before asserting that it came back.
      std::istringstream fs2(ExpandVars(run, arg));
      std::string pa;
      std::string pb;
      if (!(fs2 >> pa >> pb)) {
        Fail(run, "parse", "EXPECT " + what + " needs two paths", sourceLine);
        return false;
      }
      std::ifstream fa(pa, std::ios::binary);
      std::ifstream fb(pb, std::ios::binary);
      if (!fa || !fb) {
        Fail(run, "io", "EXPECT " + what + ": cannot open " + (!fa ? pa : pb), sourceLine);
        return false;
      }
      const std::string saRaw((std::istreambuf_iterator<char>(fa)), std::istreambuf_iterator<char>());
      const std::string sbRaw((std::istreambuf_iterator<char>(fb)), std::istreambuf_iterator<char>());
      std::string saPayload;
      std::string sbPayload;
      const std::string& sa =
          TryGoSurveyDwgPayloadFromBytes(saRaw, saPayload) ? saPayload : saRaw;
      const std::string& sb =
          TryGoSurveyDwgPayloadFromBytes(sbRaw, sbPayload) ? sbPayload : sbRaw;
      if (wantSame && sa != sb) {
        // Report the first differing offset: on a JSON document that is usually enough to name the
        // field, and it keeps the failure line short enough to read in a summary.
        size_t off = 0;
        while (off < sa.size() && off < sb.size() && sa[off] == sb[off])
          ++off;
        Fail(run, "expect",
             "SAMEFILE: files differ at byte " + std::to_string(off) + " (" +
                 std::to_string(sa.size()) + " vs " + std::to_string(sb.size()) + " bytes)",
             sourceLine);
        return false;
      }
      if (!wantSame && sa == sb) {
        Fail(run, "expect",
             "DIFFERENTFILE: files are identical (" + std::to_string(sa.size()) +
                 " bytes) — the step between them changed nothing, so any check that follows is "
                 "vacuous",
             sourceLine);
        return false;
      }
    } else if (what == "FILECONTAINS" || what == "FILELACKS") {
      // EXPECT FILECONTAINS <path> "<text>"   /   EXPECT FILELACKS <path> "<text>"
      //
      // A literal substring test over a saved document, reading the `document JSON payload` JSON out of a DWG trailer
      // exactly as SAMEFILE above does, so it works on either extension.
      //
      // It exists for a shape of acceptance condition no count and no byte comparison can state:
      // that a key is ABSENT. REQ-312 requires a flat drawing to save with NO plane-normal key at
      // all — that omission is the whole mechanism by which a legacy drawing re-saves byte for byte
      // — and a save/reopen/re-save round trip passes just as happily with the key written on every
      // circle in the file. FILELACKS is the half that can fail.
      const std::string expanded = ExpandVars(run, arg);
      std::istringstream fs3(expanded);
      std::string path;
      if (!(fs3 >> path)) {
        Fail(run, "parse", "EXPECT " + what + " needs <path> then the text to look for", sourceLine);
        return false;
      }
      std::string needle = Trim(expanded.substr(std::min(expanded.size(), expanded.find(path) + path.size())));
      if (needle.size() >= 2 && needle.front() == '"' && needle.back() == '"')
        needle = needle.substr(1, needle.size() - 2);
      // Escapes, so the needle can be anchored to the START OF A LINE. Without \n this is a bare
      // substring test, which cannot tell a DOCUMENT-level key from the same key inside a block
      // definition nested ten spaces deeper — and the template ships block definitions that carry
      // solids, so "this drawing wrote no solids array" was not provable at all. Only these four:
      // enough to pin an indent, and deliberately not a regex language inside a transcript.
      {
        std::string unescaped;
        unescaped.reserve(needle.size());
        for (size_t ni = 0; ni < needle.size(); ++ni) {
          if (needle[ni] != '\\' || ni + 1 >= needle.size()) {
            unescaped.push_back(needle[ni]);
            continue;
          }
          const char esc = needle[++ni];
          switch (esc) {
            case 'n':  unescaped.push_back('\n'); break;
            case 't':  unescaped.push_back('\t'); break;
            case '"':  unescaped.push_back('"'); break;
            case '\\': unescaped.push_back('\\'); break;
            default:   unescaped.push_back('\\'); unescaped.push_back(esc); break;
          }
        }
        needle.swap(unescaped);
      }
      if (needle.empty()) {
        Fail(run, "parse", "EXPECT " + what + ": the text to look for is empty", sourceLine);
        return false;
      }
      std::ifstream ff(path, std::ios::binary);
      if (!ff) {
        Fail(run, "io", "EXPECT " + what + ": cannot open " + path, sourceLine);
        return false;
      }
      const std::string rawBytes((std::istreambuf_iterator<char>(ff)), std::istreambuf_iterator<char>());
      std::string payload;
      const std::string& hay = TryGoSurveyDwgPayloadFromBytes(rawBytes, payload) ? payload : rawBytes;
      const bool found = hay.find(needle) != std::string::npos;
      if (what == "FILECONTAINS" && !found) {
        Fail(run, "expect", "FILECONTAINS: " + path + " does not contain: " + needle, sourceLine);
        return false;
      }
      if (what == "FILELACKS" && found) {
        Fail(run, "expect", "FILELACKS: " + path + " contains: " + needle, sourceLine);
        return false;
      }
    } else if (what == "LAYERSDEFINED") {
      // EXPECT LAYERSDEFINED <dxf> — every layer an ENTITIES-section group 8 names has an
      // AcDbLayerTableRecord in the same file.
      //
      // Issue #72: `ExportDxfFile_Impl`'s layer-name sweep collected names from lines, circles,
      // annotations, survey points and the drawing's own layer table — but not from
      // `userPolylineAttrs` or `cadFilledRegionAttrs`. A polyline or a hatch was therefore the one
      // entity that could write a layer reference the LAYER table did not define. An entity naming
      // an undefined layer is an invalid file, and it was written silently.
      //
      // This reads the WRITTEN FILE rather than the document, which is the point: the defect is
      // entirely in what the exporter emits, and a document-side assertion cannot see it. It is
      // also why the existing `dxf-export-stable` round trip misses it — that oracle compares two
      // exports, and both name the same undefined layer.
      const std::string path = ExpandVars(run, Trim(arg));
      std::ifstream df(path, std::ios::binary);
      if (!df) {
        Fail(run, "io", "EXPECT LAYERSDEFINED: cannot open " + path, sourceLine);
        return false;
      }
      // A DXF is a flat stream of (group code, value) line pairs. Section is tracked so a group 8
      // inside TABLES/BLOCKS is not mistaken for an entity's layer reference, and so the LAYER
      // records read are the real table rather than anything else carrying a group 2.
      std::set<std::string> defined;
      std::set<std::string> referenced;
      std::string section;
      std::string tableName;
      bool inLayerRecord = false;
      std::string codeLine;
      std::string valueLine;
      while (std::getline(df, codeLine) && std::getline(df, valueLine)) {
        const std::string code = Trim(codeLine);
        const std::string value = Trim(valueLine);
        if (code == "0") {
          if (value == "SECTION") {
            section.clear();  // the following group 2 names it
          } else if (value == "ENDSEC") {
            section.clear();
            tableName.clear();
          } else if (value == "TABLE") {
            tableName.clear();  // likewise
          }
          inLayerRecord = (section == "TABLES" && tableName == "LAYER" && value == "LAYER");
          continue;
        }
        if (code == "2") {
          if (section.empty())
            section = value;            // SECTION's name: HEADER / TABLES / BLOCKS / ENTITIES
          else if (section == "TABLES" && tableName.empty())
            tableName = value;          // TABLE's name: VPORT / LTYPE / LAYER / ...
          else if (inLayerRecord)
            defined.insert(value);      // an AcDbLayerTableRecord's own name
          continue;
        }
        if (code == "8" && section == "ENTITIES")
          referenced.insert(value.empty() ? std::string("0") : value);
      }
      std::vector<std::string> undefined;
      for (const std::string& r : referenced) {
        if (defined.find(r) == defined.end())
          undefined.push_back(r);
      }
      if (!undefined.empty()) {
        std::string names;
        for (size_t i = 0; i < undefined.size(); ++i)
          names += (i ? ", " : "") + undefined[i];
        Fail(run, "expect",
             "LAYERSDEFINED: " + std::to_string(undefined.size()) +
                 " layer(s) referenced by an entity but absent from the LAYER table: " + names +
                 " (" + std::to_string(defined.size()) + " defined, " +
                 std::to_string(referenced.size()) + " referenced)",
             sourceLine);
        return false;
      }
      if (referenced.empty()) {
        // Vacuity guard, in the spirit of EXPECT DIFFERENTFILE: a file with no entity at all
        // satisfies "every referenced layer is defined" perfectly while proving nothing. If the
        // export dropped everything (see #63), this check must say so rather than pass.
        Fail(run, "expect",
             "LAYERSDEFINED: no entity in the file names a layer at all — nothing was checked",
             sourceLine);
        return false;
      }
    } else if (what == "HANDLESUNIQUE") {
      // EXPECT HANDLESUNIQUE <dxf> — no two records in the file share a group-5 handle, and
      // $HANDSEED exceeds every handle the file uses.
      //
      // Issue #71: `ExportDxfFile_Impl` reserves a block of entity handles by COUNTING the entities
      // it is about to write, and that count omitted polylines and filled regions. Every OBJECTS
      // handle derives from the sum, so the running `entHandle++` walks straight through the OBJECTS
      // block and both own the same handles. A handle is the identity a DXF uses for every internal
      // reference — group 330 ownership, dictionary entries, XDATA links — so duplicating them is
      // not cosmetic, and a $HANDSEED below the highest handle in use means the next handle a
      // consumer allocates collides again.
      //
      // Why this reads the written file rather than comparing two exports: the collision is
      // DETERMINISTIC. `dxf-export-stable` exports twice and compares, and both passes collide
      // identically, so a differential oracle reports success on a file AutoCAD would reject. That
      // is the whole reason this verb exists rather than a round-trip step.
      const std::string path = ExpandVars(run, Trim(arg));
      std::ifstream df(path, std::ios::binary);
      if (!df) {
        Fail(run, "io", "EXPECT HANDLESUNIQUE: cannot open " + path, sourceLine);
        return false;
      }
      // $HANDSEED is a HEADER variable that happens to be carried on group 5. It is the declared
      // ceiling, not a handle anything owns, so it is pulled out here rather than counted as one.
      std::set<std::string> seen;
      std::set<std::string> dupes;
      std::string seedHex;
      std::string section;
      std::string lastVar;
      unsigned long long maxHandle = 0;
      size_t handleCount = 0;
      std::string codeLine;
      std::string valueLine;
      while (std::getline(df, codeLine) && std::getline(df, valueLine)) {
        const std::string code = Trim(codeLine);
        const std::string value = Trim(valueLine);
        if (code == "0") {
          if (value == "SECTION" || value == "ENDSEC")
            section.clear();  // the following group 2 names the next one
          continue;
        }
        if (code == "2" && section.empty()) {
          section = value;
          continue;
        }
        if (code == "9") {
          lastVar = value;
          continue;
        }
        if (code != "5")
          continue;
        if (section == "HEADER" && lastVar == "$HANDSEED") {
          seedHex = value;
          continue;
        }
        if (!seen.insert(value).second)
          dupes.insert(value);
        ++handleCount;
        const unsigned long long h = std::strtoull(value.c_str(), nullptr, 16);
        if (h > maxHandle)
          maxHandle = h;
      }
      if (handleCount == 0) {
        // Vacuity guard, in the spirit of EXPECT DIFFERENTFILE: a file holding no handle at all
        // satisfies "all handles are unique" perfectly while proving nothing.
        Fail(run, "expect", "HANDLESUNIQUE: the file carries no group-5 handle — nothing was checked",
             sourceLine);
        return false;
      }
      if (!dupes.empty()) {
        std::string names;
        size_t i = 0;
        for (const std::string& d : dupes)
          names += (i++ ? ", " : "") + d;
        Fail(run, "expect",
             "HANDLESUNIQUE: " + std::to_string(dupes.size()) + " handle(s) used more than once: " +
                 names + " (" + std::to_string(handleCount) + " handles, " +
                 std::to_string(seen.size()) + " distinct)",
             sourceLine);
        return false;
      }
      if (seedHex.empty()) {
        Fail(run, "expect", "HANDLESUNIQUE: the file declares no $HANDSEED", sourceLine);
        return false;
      }
      const unsigned long long seed = std::strtoull(seedHex.c_str(), nullptr, 16);
      if (seed <= maxHandle) {
        Fail(run, "expect",
             "HANDLESUNIQUE: $HANDSEED is " + seedHex + " but handle " +
                 std::to_string(maxHandle) + " (decimal) is in use — the seed must exceed every "
                 "handle in the file, or the next handle a consumer allocates collides",
             sourceLine);
        return false;
      }
    } else if (what == "LOG") {
      // EXPECT LOG "text" — substring match over the whole log, so a transcript can assert that a
      // command reported something (REQ-201) without depending on the exact wording around it.
      std::string needle = Trim(arg);
      if (needle.size() >= 2 && needle.front() == '"' && needle.back() == '"')
        needle = needle.substr(1, needle.size() - 2);
      bool found = false;
      for (const std::string& l : run.log) {
        if (l.find(needle) != std::string::npos) {
          found = true;
          break;
        }
      }
      if (!found) {
        Fail(run, "expect", "no log line contains: " + needle, sourceLine);
        return false;
      }
    } else if (what == "NOLOG") {
      // EXPECT NOLOG "text" — the mirror of LOG, and it exists because some defects are a line that
      // should NOT be there. TASK-224: a FILLET/CHAMFER value the kernel refused was followed by
      // "Could not parse ... input", which is false — the input parsed, the kernel declined it — and
      // no positive assertion can catch a message being wrongly PRESENT.
      //
      // Scoped to the MOST RECENT CMD, unlike LOG, which searches the whole accumulated log. A
      // whole-log search would be near-useless here: nothing resets the log (NEW included), so a
      // transcript that legitimately provokes a message once could never assert its absence again.
      // "That command did not say this" is both the stronger claim and the one worth making.
      std::string needle = Trim(arg);
      if (needle.size() >= 2 && needle.front() == '"' && needle.back() == '"')
        needle = needle.substr(1, needle.size() - 2);
      for (std::size_t i = run.logMarkBeforeLastCmd; i < run.log.size(); ++i) {
        if (run.log[i].find(needle) != std::string::npos) {
          Fail(run, "expect", "the last command logged what must not be said: " + needle,
               sourceLine);
          return false;
        }
      }
    } else if (what == "PROJECTION") {
      // EXPECT PROJECTION <ORTHOGRAPHIC|PERSPECTIVE> — the LIVE projection (REQ-309).
      //
      // Needed because `EXPECT LOG` is a substring match over the WHOLE accumulated log, so once a
      // transcript has switched to perspective even once, every later `EXPECT LOG "Projection =
      // Perspective"` passes whether or not it is still true. That makes exactly the assertions
      // this requirement most needs — the ones after a save/reopen and after restoring a named
      // view — silently vacuous. Proven, not assumed: suppressing the named-view projection write
      // in `GsIo` left the log-based transcript green.
      std::string wantS = Trim(arg);
      for (char& c : wantS)
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
      bool wantPersp = false;
      if (wantS == "PERSPECTIVE" || wantS == "P")
        wantPersp = true;
      else if (wantS == "ORTHOGRAPHIC" || wantS == "ORTHO" || wantS == "O")
        wantPersp = false;
      else {
        Fail(run, "parse", "EXPECT PROJECTION needs ORTHOGRAPHIC or PERSPECTIVE", sourceLine);
        return false;
      }
      const bool isPersp = run.st.viewportProjection == Camera::Projection::Perspective;
      if (isPersp != wantPersp) {
        Fail(run, "expect",
             std::string("EXPECT PROJECTION: is ") + (isPersp ? "Perspective" : "Orthographic") +
                 ", expected " + (wantPersp ? "Perspective" : "Orthographic"),
             sourceLine);
        return false;
      }
    } else if (what == "CROSSHAIR3D") {
      // EXPECT CROSSHAIR3D <ON|OFF> — the LIVE setting (REQ-310). Same reason as EXPECT PROJECTION:
      // EXPECT LOG matches the whole accumulated log, so it cannot assert a toggle's CURRENT value
      // once that value has been reported at least once.
      std::string wantS = Trim(arg);
      for (char& c : wantS)
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
      bool want = false;
      if (wantS == "ON" || wantS == "1")
        want = true;
      else if (wantS == "OFF" || wantS == "0")
        want = false;
      else {
        Fail(run, "parse", "EXPECT CROSSHAIR3D needs ON or OFF", sourceLine);
        return false;
      }
      if (run.st.viewportCrosshair3d != want) {
        Fail(run, "expect",
             std::string("EXPECT CROSSHAIR3D: is ") + (run.st.viewportCrosshair3d ? "ON" : "OFF") +
                 ", expected " + (want ? "ON" : "OFF"),
             sourceLine);
        return false;
      }
    } else if (what == "ACTIVE") {
      // EXPECT ACTIVE <KIND> — which command is currently running, by the same name
      // `AppCommandState::KindName` reports (NONE when idle). General-purpose: any transcript
      // driving a command that PROMPTS needs to assert that the prompt actually opened and actually
      // closed, and neither is visible in the log — a command that never opened its prompt and one
      // that opened and closed it look identical from the outside.
      std::string wantS = Trim(arg);
      for (char& c : wantS)
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
      // `KindName` has no case for `Kind::None` and returns an empty string for it. Mapped here
      // rather than in production: that return value is already formatted into driver messages and
      // possibly elsewhere, and a test verb is not a reason to change what the app reports.
      std::string got = AppCommandState::KindName(run.st.active);
      if (got.empty())
        got = "NONE";
      if (got != wantS) {
        Fail(run, "expect", "EXPECT ACTIVE: is " + got + ", expected " + wantS, sourceLine);
        return false;
      }
    } else if (what == "SECTIONCLIP") {
      // EXPECT SECTIONCLIP <ON|OFF> — the LIVE section clip (REQ-341). Same reason as EXPECT
      // CROSSHAIR3D: EXPECT LOG matches the whole accumulated log, so once a toggle has reported
      // any value it can no longer be used to assert the CURRENT one.
      std::string wantS = Trim(arg);
      for (char& c : wantS)
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
      bool want = false;
      if (wantS == "ON" || wantS == "1")
        want = true;
      else if (wantS == "OFF" || wantS == "0")
        want = false;
      else {
        Fail(run, "parse", "EXPECT SECTIONCLIP needs ON or OFF", sourceLine);
        return false;
      }
      if (run.st.viewportSectionClip != want) {
        Fail(run, "expect",
             std::string("EXPECT SECTIONCLIP: is ") + (run.st.viewportSectionClip ? "ON" : "OFF") +
                 ", expected " + (want ? "ON" : "OFF"),
             sourceLine);
        return false;
      }
    } else if (what == "SECTIONCLIPOFFSET") {
      // EXPECT SECTIONCLIPOFFSET <distance> — where the clip plane sits along the UCS Z (REQ-341).
      // Compared at REQ-101's +/-0.002 ft, because this offset IS a coordinate the user typed.
      std::istringstream is(arg);
      double want = 0.0;
      if (!(is >> want)) {
        Fail(run, "parse", "EXPECT SECTIONCLIPOFFSET needs <distance>", sourceLine);
        return false;
      }
      const double got = run.st.viewportSectionClipOffset;
      if (std::fabs(got - want) > 0.002) {
        // %.10g, not %.6g: this verb's tolerance is REQ-101's 0.002 ft, and at the magnitudes that
        // matter here a 6-digit format prints BOTH sides of a real 0.0056 ft miss as "200000",
        // which reads as a test failing against itself.
        char buf[192];
        std::snprintf(buf, sizeof(buf), "EXPECT SECTIONCLIPOFFSET: is %.10g, expected %.10g (differ by %.6g)",
                      got, want, got - want);
        Fail(run, "expect", buf, sourceLine);
        return false;
      }
    } else if (what == "SECTIONCLIPFLIP") {
      // EXPECT SECTIONCLIPFLIP <ON|OFF> — which half survives (REQ-341).
      std::string wantS = Trim(arg);
      for (char& c : wantS)
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
      const bool want = (wantS == "ON" || wantS == "1");
      if (wantS != "ON" && wantS != "1" && wantS != "OFF" && wantS != "0") {
        Fail(run, "parse", "EXPECT SECTIONCLIPFLIP needs ON or OFF", sourceLine);
        return false;
      }
      if (run.st.viewportSectionClipFlip != want) {
        Fail(run, "expect",
             std::string("EXPECT SECTIONCLIPFLIP: is ") + (run.st.viewportSectionClipFlip ? "ON" : "OFF") +
                 ", expected " + (want ? "ON" : "OFF"),
             sourceLine);
        return false;
      }
    } else if (what == "SECTIONCLIPFRAME") {
      // EXPECT SECTIONCLIPFRAME <UCS|FACE> — which plane the clip is built on (REQ-342).
      //
      // There is ONE clip plane and two ways to aim it (D-2026-09-11-b), so "is it on?" and "where
      // is it?" no longer answer "which command put it there?". A transcript that ran SECTIONPLANE
      // and then checked only the offset would pass just as happily if the face had been ignored
      // and the active UCS used instead.
      std::string wantS = Trim(arg);
      for (char& c : wantS)
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
      bool want = false;
      if (wantS == "FACE")
        want = true;
      else if (wantS == "UCS")
        want = false;
      else {
        Fail(run, "parse", "EXPECT SECTIONCLIPFRAME needs UCS or FACE", sourceLine);
        return false;
      }
      if (run.st.viewportSectionClipFrameValid != want) {
        Fail(run, "expect",
             std::string("EXPECT SECTIONCLIPFRAME: is ") +
                 (run.st.viewportSectionClipFrameValid ? "FACE" : "UCS") + ", expected " + wantS,
             sourceLine);
        return false;
      }
    } else if (what == "SECTIONCLIPNORMAL") {
      // EXPECT SECTIONCLIPNORMAL <nx> <ny> <nz> — the clip frame's Z axis (REQ-342).
      //
      // WHICH face was picked, which SECTIONCLIPFRAME cannot say: every face of a box answers
      // "FACE" and offset 0. Without this, a transcript aiming at the bottom of a box and silently
      // hitting the top — which is what a plan-view ray does — passes while proving nothing.
      std::istringstream is(arg);
      double wx = 0.0, wy = 0.0, wz = 0.0;
      if (!(is >> wx >> wy >> wz)) {
        Fail(run, "parse", "EXPECT SECTIONCLIPNORMAL needs <nx> <ny> <nz>", sourceLine);
        return false;
      }
      // The EFFECTIVE frame, the single decider ADR-059 (a) names — not the raw stored one, which
      // is never written in UCS-aimed mode and reads as a default (0,0,1). A transcript asserting
      // the true normal under a rotated UCS would have failed, and one asserting (0,0,1) would have
      // passed while proving nothing, which is the failure this verb exists to prevent.
      const ray3d::Vec3 got = CadEffectiveSectionClipFrame(run.st).zAxis;
      if (std::fabs(got.x - wx) > 1e-6 || std::fabs(got.y - wy) > 1e-6 ||
          std::fabs(got.z - wz) > 1e-6) {
        char buf[224];
        std::snprintf(buf, sizeof(buf),
                      "EXPECT SECTIONCLIPNORMAL: is (%.6g, %.6g, %.6g), expected (%.6g, %.6g, %.6g)",
                      got.x, got.y, got.z, wx, wy, wz);
        Fail(run, "expect", buf, sourceLine);
        return false;
      }
    } else if (what == "FOV") {
      // EXPECT FOV <degrees> — the LIVE field of view (REQ-309). Same reason as EXPECT PROJECTION.
      std::istringstream is(arg);
      double want = 0.0;
      if (!(is >> want)) {
        Fail(run, "parse", "EXPECT FOV needs <degrees>", sourceLine);
        return false;
      }
      const double got = static_cast<double>(run.st.viewportFovDeg);
      if (std::fabs(got - want) > 1e-3) {
        char buf[128];
        std::snprintf(buf, sizeof(buf), "EXPECT FOV: is %.6g, expected %.6g", got, want);
        Fail(run, "expect", buf, sourceLine);
        return false;
      }
    } else if (what == "SOLIDPROPS") {
      // EXPECT SOLIDPROPS <index> <volume> <area> <vertices> <edges> <faces>
      //
      // One verb for all six numbers, because they are one claim: this solid is the shape it was
      // asked for. Splitting them into six verbs would let a transcript assert the volume of a solid
      // whose topology had silently changed, which is exactly the failure that must not pass.
      //
      // Volume and area are compared to a RELATIVE 1e-6, not to REQ-101's 0.01: these come from
      // closed-form integrals over analytic faces (REQ-313), so a figure that merely scraped under
      // 0.01 would mean something had been faceted or narrowed on the way through.
      std::istringstream is(arg);
      long idx = -1;
      double wantVol = 0.0;
      double wantArea = 0.0;
      long wantV = 0;
      long wantE = 0;
      long wantF = 0;
      if (!(is >> idx >> wantVol >> wantArea >> wantV >> wantE >> wantF)) {
        Fail(run, "parse",
             "EXPECT SOLIDPROPS needs <index> <volume> <area> <vertices> <edges> <faces>", sourceLine);
        return false;
      }
      if (idx < 0 || static_cast<size_t>(idx) >= run.st.drawing.cadSolids.size() ||
          !run.st.drawing.cadSolids[static_cast<size_t>(idx)]) {
        Fail(run, "expect",
             "EXPECT SOLIDPROPS: no solid at index " + std::to_string(idx) + " (there are " +
                 std::to_string(run.st.drawing.cadSolids.size()) + ")",
             sourceLine);
        return false;
      }
      const brep::Solid& s = *run.st.drawing.cadSolids[static_cast<size_t>(idx)];
      const brep::Problem why = brep::Validate(s);
      if (why != brep::Problem::Ok) {
        Fail(run, "expect",
             std::string("EXPECT SOLIDPROPS: solid ") + std::to_string(idx) + " is not valid — " +
                 brep::ProblemText(why),
             sourceLine);
        return false;
      }
      const brep::MassProperties mp = brep::ComputeMassProperties(s);
      const double volTol = std::max(1e-6, std::fabs(wantVol) * 1e-6);
      const double areaTol = std::max(1e-6, std::fabs(wantArea) * 1e-6);
      char buf[220];
      if (std::fabs(mp.volume - wantVol) > volTol) {
        std::snprintf(buf, sizeof(buf), "EXPECT SOLIDPROPS %ld: volume is %.9g, expected %.9g", idx,
                      mp.volume, wantVol);
        Fail(run, "expect", buf, sourceLine);
        return false;
      }
      if (std::fabs(mp.surfaceArea - wantArea) > areaTol) {
        std::snprintf(buf, sizeof(buf), "EXPECT SOLIDPROPS %ld: area is %.9g, expected %.9g", idx,
                      mp.surfaceArea, wantArea);
        Fail(run, "expect", buf, sourceLine);
        return false;
      }
      const long gotV = static_cast<long>(s.vertices.size());
      const long gotE = static_cast<long>(s.edges.size());
      const long gotF = static_cast<long>(s.faces.size());
      if (gotV != wantV || gotE != wantE || gotF != wantF) {
        std::snprintf(buf, sizeof(buf),
                      "EXPECT SOLIDPROPS %ld: topology is %ld/%ld/%ld (v/e/f), expected %ld/%ld/%ld",
                      idx, gotV, gotE, gotF, wantV, wantE, wantF);
        Fail(run, "expect", buf, sourceLine);
        return false;
      }
    } else if (what == "PREVIEWBOUNDS") {
      // EXPECT PREVIEWBOUNDS <mnX> <mnY> <mnZ> <mxX> <mxY> <mxZ> — the bounding box of the RUBBER
      // the viewport would draw right now, in world coordinates, to REQ-101's 0.01 ft.
      //
      // This is what makes the live preview a tested claim rather than a screenshot. Asserting a
      // segment COUNT would prove only that something was drawn; asserting the bounds proves the
      // preview is the shape the cursor implies — and paired with a CLICK at the same place, that it
      // is the same shape the commit builds.
      std::istringstream is(arg);
      double want[6] = {0, 0, 0, 0, 0, 0};
      if (!(is >> want[0] >> want[1] >> want[2] >> want[3] >> want[4] >> want[5])) {
        Fail(run, "parse", "EXPECT PREVIEWBOUNDS needs <mnX> <mnY> <mnZ> <mxX> <mxY> <mxZ>", sourceLine);
        return false;
      }
      std::vector<float> rubber;
      AppendCadDraftRubberLines(run.st, run.hoverX, run.hoverY, /*orthoEnabled=*/false, 0.0, 0.0,
                                run.st.viewportZoom > 0.f ? 50.f / run.st.viewportZoom : 50.f, 700,
                                rubber);
      if (rubber.size() < 6) {
        Fail(run, "expect", "EXPECT PREVIEWBOUNDS: the preview is empty", sourceLine);
        return false;
      }
      double got[6] = {1e300, 1e300, 1e300, -1e300, -1e300, -1e300};
      for (std::size_t i = 0; i + 2 < rubber.size(); i += 3) {
        for (int k = 0; k < 3; ++k) {
          const double c = static_cast<double>(rubber[i + static_cast<std::size_t>(k)]) +
                           (k == 0 ? run.st.drawing.worldDocumentOriginX : (k == 1 ? run.st.drawing.worldDocumentOriginY : 0.0));
          got[k] = std::min(got[k], c);
          got[k + 3] = std::max(got[k + 3], c);
        }
      }
      const char* names[6] = {"mnX", "mnY", "mnZ", "mxX", "mxY", "mxZ"};
      for (int k = 0; k < 6; ++k) {
        // Looser than REQ-101 on purpose, and the reason is geometric rather than sloppy: the preview
        // is CHORDED, so a circle of radius r has its extreme vertex up to a sagitta inside r. Twice
        // the chord tolerance covers that and still fails on any real error - a wrong radius is out
        // by feet, not by hundredths.
        if (std::fabs(got[k] - want[k]) > 2.0 * kSolidChordToleranceFt) {
          char msg[160];
          std::snprintf(msg, sizeof(msg), "EXPECT PREVIEWBOUNDS: %s is %.6f, expected %.6f", names[k],
                        got[k], want[k]);
          Fail(run, "expect", msg, sourceLine);
          return false;
        }
      }
    } else if (what == "SOLIDBOUNDS") {
      // EXPECT SOLIDBOUNDS <index> <mnX> <mnY> <mnZ> <mxX> <mxY> <mxZ> — the solid's analytic bounds
      // in WORLD coordinates, to REQ-101's 0.01 ft.
      //
      // The only verb here that says WHERE a solid is. Every other one says what shape it is, and a
      // review found exactly the defect that gap allows: a solid that did not follow the document
      // origin when it was established silently moved by the origin's whole magnitude, with correct
      // volume, correct area and correct topology the entire time.
      std::istringstream is(arg);
      long idx = -1;
      double want[6] = {0, 0, 0, 0, 0, 0};
      if (!(is >> idx >> want[0] >> want[1] >> want[2] >> want[3] >> want[4] >> want[5])) {
        Fail(run, "parse", "EXPECT SOLIDBOUNDS needs <index> <mnX> <mnY> <mnZ> <mxX> <mxY> <mxZ>",
             sourceLine);
        return false;
      }
      if (idx < 0 || static_cast<size_t>(idx) >= run.st.drawing.cadSolids.size() ||
          !run.st.drawing.cadSolids[static_cast<size_t>(idx)]) {
        Fail(run, "expect", "EXPECT SOLIDBOUNDS: no solid at index " + std::to_string(idx), sourceLine);
        return false;
      }
      const brep::Bounds b = brep::ComputeBounds(*run.st.drawing.cadSolids[static_cast<size_t>(idx)]);
      if (!b.valid) {
        Fail(run, "expect", "EXPECT SOLIDBOUNDS: the solid has no bounds", sourceLine);
        return false;
      }
      // Storage is local in XY and absolute in Z (ADR-025 D2), so the box is lifted back to world
      // before comparing — otherwise the expected numbers would depend on where the origin happens
      // to sit, which is the very thing this verb exists to check.
      const double got[6] = {b.mn.x + run.st.drawing.worldDocumentOriginX, b.mn.y + run.st.drawing.worldDocumentOriginY,
                             b.mn.z,
                             b.mx.x + run.st.drawing.worldDocumentOriginX, b.mx.y + run.st.drawing.worldDocumentOriginY,
                             b.mx.z};
      const char* names[6] = {"mnX", "mnY", "mnZ", "mxX", "mxY", "mxZ"};
      for (int k = 0; k < 6; ++k) {
        if (std::fabs(got[k] - want[k]) > 0.01) {
          char msg[160];
          std::snprintf(msg, sizeof(msg), "EXPECT SOLIDBOUNDS %ld: %s is %.6f, expected %.6f", idx,
                        names[k], got[k], want[k]);
          Fail(run, "expect", msg, sourceLine);
          return false;
        }
      }
    } else if (what == "SOLIDKIND") {
      // EXPECT SOLIDKIND <index> <name> — the recipe the solid remembers (ADR-045 (c)). Separate
      // from SOLIDPROPS on purpose: the recipe is NOT the geometry, and a test that could only
      // check them together could not tell the two apart.
      std::istringstream is(arg);
      long idx = -1;
      std::string wantName;
      if (!(is >> idx >> wantName)) {
        Fail(run, "parse", "EXPECT SOLIDKIND needs <index> <kind name>", sourceLine);
        return false;
      }
      if (idx < 0 || static_cast<size_t>(idx) >= run.st.drawing.cadSolids.size() ||
          !run.st.drawing.cadSolids[static_cast<size_t>(idx)]) {
        Fail(run, "expect", "EXPECT SOLIDKIND: no solid at index " + std::to_string(idx), sourceLine);
        return false;
      }
      const std::string got = brep::PrimitiveKindName(run.st.drawing.cadSolids[static_cast<size_t>(idx)]->recipe.kind);
      if (got != wantName) {
        Fail(run, "expect", "EXPECT SOLIDKIND " + std::to_string(idx) + ": is " + got + ", expected " + wantName,
             sourceLine);
        return false;
      }
    } else if (what == "LINEXYZ") {
      // EXPECT LINEXYZ <index> <x1> <y1> <z1> <x2> <y2> <z2> — one line's endpoints, in WORLD
      // coordinates, to REQ-101's 0.01 ft.
      //
      // Added for the UCS work (REQ-154). Every other EXPECT here counts entities or matches log
      // text, and neither can state the thing a UCS has to be judged on: that geometry drawn in a
      // rotated or tilted frame lands at the WORLD position the frame implies. A count passes just
      // as happily when the line went somewhere else entirely, and the command log reports what was
      // typed rather than where it ended up — so without this, "drawing commands respect the UCS"
      // has no failing test available to it.
      std::istringstream is(arg);
      long idx = -1;
      double want[6] = {0, 0, 0, 0, 0, 0};
      if (!(is >> idx) || !(is >> want[0] >> want[1] >> want[2] >> want[3] >> want[4] >> want[5])) {
        Fail(run, "parse", "EXPECT LINEXYZ needs <index> <x1> <y1> <z1> <x2> <y2> <z2>", sourceLine);
        return false;
      }
      const size_t base = static_cast<size_t>(idx) * 6;
      if (idx < 0 || base + 5 >= run.st.drawing.userLinesFlat.size()) {
        Fail(run, "expect",
             "EXPECT LINEXYZ: no line at index " + std::to_string(idx) + " (there are " +
                 std::to_string(run.st.drawing.userLinesFlat.size() / 6) + ")",
             sourceLine);
        return false;
      }
      // Storage is local in XY and absolute in Z (ADR-025 (b)), so the endpoints are lifted back to
      // world before comparing — otherwise a transcript's expected numbers would silently depend on
      // whether the drawing happened to have been rebased.
      double gx1 = 0.;
      double gy1 = 0.;
      double gx2 = 0.;
      double gy2 = 0.;
      CadCoord::WorldFromLocal(run.st, static_cast<float>(run.st.drawing.userLinesFlat[base]),
                                static_cast<float>(run.st.drawing.userLinesFlat[base + 1]), &gx1, &gy1);
      CadCoord::WorldFromLocal(run.st, static_cast<float>(run.st.drawing.userLinesFlat[base + 3]),
                                static_cast<float>(run.st.drawing.userLinesFlat[base + 4]), &gx2, &gy2);
      const double got[6] = {gx1, gy1, static_cast<double>(run.st.drawing.userLinesFlat[base + 2]),
                             gx2, gy2, static_cast<double>(run.st.drawing.userLinesFlat[base + 5])};
      const char* names[6] = {"x1", "y1", "z1", "x2", "y2", "z2"};
      for (int k = 0; k < 6; ++k) {
        if (std::fabs(got[k] - want[k]) > 0.01) {
          char msg[256];
          std::snprintf(msg, sizeof(msg), "EXPECT LINEXYZ %ld: %s is %.6f, expected %.6f", idx, names[k], got[k],
                        want[k]);
          Fail(run, "expect", msg, sourceLine);
          return false;
        }
      }
      return true;
    } else if (what == "PIPEVERT") {
      // EXPECT PIPEVERT <run> <vertex> <x> <y> <z> — one pipe-run vertex in WORLD coordinates, to
      // 0.01 ft. Added for #1797: a run count cannot tell WHERE PIPESPLIT cut a run, which is the
      // thing a typed point in a tilted UCS has to be judged on.
      std::istringstream is(arg);
      long ri = -1, vi = -1;
      double want[3] = {0, 0, 0};
      if (!(is >> ri >> vi >> want[0] >> want[1] >> want[2])) {
        Fail(run, "parse", "EXPECT PIPEVERT needs <run> <vertex> <x> <y> <z>", sourceLine);
        return false;
      }
      const auto& runs = run.st.drawing.cadPipeRuns;
      if (ri < 0 || static_cast<size_t>(ri) >= runs.size()) {
        Fail(run, "expect",
             "EXPECT PIPEVERT: no run " + std::to_string(ri) + " (there are " + std::to_string(runs.size()) + ")",
             sourceLine);
        return false;
      }
      const size_t vertexCount = runs[static_cast<size_t>(ri)].vertsXyz.size() / 3;
      if (vi < 0 || static_cast<size_t>(vi) >= vertexCount) {
        Fail(run, "expect",
             "EXPECT PIPEVERT: no vertex " + std::to_string(vi) + " on run " + std::to_string(ri) + " (it has " +
                 std::to_string(vertexCount) + ")",
             sourceLine);
        return false;
      }
      const auto& v = runs[static_cast<size_t>(ri)].vertsXyz;
      const size_t b = static_cast<size_t>(vi) * 3;
      double gx = 0.;
      double gy = 0.;
      CadCoord::WorldFromLocal(run.st, v[b], v[b + 1], &gx, &gy);
      const double got[3] = {gx, gy, static_cast<double>(v[b + 2])};
      const char* names[3] = {"x", "y", "z"};
      for (int k = 0; k < 3; ++k) {
        if (std::fabs(got[k] - want[k]) > 0.01) {
          char msg[256];
          std::snprintf(msg, sizeof(msg), "EXPECT PIPEVERT %ld %ld: %s is %.6f, expected %.6f", ri, vi, names[k],
                        got[k], want[k]);
          Fail(run, "expect", msg, sourceLine);
          return false;
        }
      }
      return true;
    } else if (what == "POLYBULGE") {
      // EXPECT POLYBULGE <polylineIndex> <vertexIndexWithinPolyline> <bulge> — one polyline
      // segment's per-vertex bulge (REQ-316 / ADR-047). A count or a log line cannot state that a
      // segment is the RIGHT amount of curved; a wrong sign or a flattened arc is silent in plan
      // view, the same reason EXPECT LINEXYZ exists for the UCS work. An empty bulge array reads as
      // 0 for every vertex (a straight polyline).
      std::istringstream is(arg);
      long pi = -1, vi = -1;
      double want = 0.0;
      if (!(is >> pi) || !(is >> vi) || !(is >> want)) {
        Fail(run, "parse", "EXPECT POLYBULGE needs <polylineIndex> <vertexIndex> <bulge>", sourceLine);
        return false;
      }
      if (pi < 0 || static_cast<size_t>(pi) + 1 >= run.st.drawing.userPolylineOffsets.size()) {
        Fail(run, "expect", "EXPECT POLYBULGE: no polyline at index " + std::to_string(pi), sourceLine);
        return false;
      }
      const int v0 = run.st.drawing.userPolylineOffsets[static_cast<size_t>(pi)];
      const int v1 = run.st.drawing.userPolylineOffsets[static_cast<size_t>(pi) + 1];
      if (vi < 0 || vi >= (v1 - v0)) {
        Fail(run, "expect", "EXPECT POLYBULGE: vertex index out of range for that polyline", sourceLine);
        return false;
      }
      const size_t gv = static_cast<size_t>(v0) + static_cast<size_t>(vi);
      const double got = gv < run.st.drawing.userPolylineVertsBulge.size()
                             ? static_cast<double>(run.st.drawing.userPolylineVertsBulge[gv])
                             : 0.0;
      if (std::fabs(got - want) > 1e-4) {
        char msg[192];
        std::snprintf(msg, sizeof(msg), "EXPECT POLYBULGE %ld %ld: is %.6f, expected %.6f", pi, vi, got, want);
        Fail(run, "expect", msg, sourceLine);
        return false;
      }
      return true;
    } else if (what == "PAPERPOLYVERT") {
      // EXPECT PAPERPOLYVERT <layoutIndex> <polylineIndex> <vertexIndex> <x> <y> <z> — one
      // native paper-space polyline vertex. Paper coordinates are already expressed in sheet inches.
      std::istringstream is(arg);
      long li = -1, pi = -1, vi = -1;
      double want[3] = {0, 0, 0};
      if (!(is >> li >> pi >> vi) || !(is >> want[0] >> want[1] >> want[2])) {
        Fail(run, "parse", "EXPECT PAPERPOLYVERT needs <layoutIndex> <polylineIndex> <vertexIndex> <x> <y> <z>",
             sourceLine);
        return false;
      }
      if (li < 0 || static_cast<size_t>(li) >= run.st.drawing.paperLayouts.size()) {
        Fail(run, "expect", "EXPECT PAPERPOLYVERT: no layout at index " + std::to_string(li), sourceLine);
        return false;
      }
      const PaperLayout& layout = run.st.drawing.paperLayouts[static_cast<size_t>(li)];
      if (pi < 0 || static_cast<size_t>(pi) + 1 >= layout.paperPolyOffsets.size()) {
        Fail(run, "expect", "EXPECT PAPERPOLYVERT: no polyline at index " + std::to_string(pi), sourceLine);
        return false;
      }
      const int v0 = layout.paperPolyOffsets[static_cast<size_t>(pi)];
      const int v1 = layout.paperPolyOffsets[static_cast<size_t>(pi) + 1];
      if (vi < 0 || vi >= v1 - v0) {
        Fail(run, "expect", "EXPECT PAPERPOLYVERT: vertex index out of range for that polyline", sourceLine);
        return false;
      }
      const size_t gv = static_cast<size_t>(v0 + vi) * 3;
      if (gv + 2 >= layout.paperPolyVerts.size()) {
        Fail(run, "expect", "EXPECT PAPERPOLYVERT: vertex storage out of range", sourceLine);
        return false;
      }
      const double got[3] = {layout.paperPolyVerts[gv], layout.paperPolyVerts[gv + 1],
                             layout.paperPolyVerts[gv + 2]};
      const char* names[3] = {"x", "y", "z"};
      for (int k = 0; k < 3; ++k) {
        if (std::fabs(got[k] - want[k]) > 0.01) {
          char msg[224];
          std::snprintf(msg, sizeof(msg), "EXPECT PAPERPOLYVERT %ld %ld %ld: %s is %.6f, expected %.6f",
                        li, pi, vi, names[k], got[k], want[k]);
          Fail(run, "expect", msg, sourceLine);
          return false;
        }
      }
      return true;
    } else if (what == "POLYVERT") {
      // EXPECT POLYVERT <polylineIndex> <vertexIndexWithinPolyline> <x> <y> <z> — one polyline
      // vertex's WORLD coordinates (REQ-057, issue #373). Added because JOIN's own polyline output
      // had no test able to see Z at all: EXPECT POLYLINES only counts, and EXPECT POLYBULGE checks
      // curvature, not position — a real bug (JOIN silently writing 0 for every vertex's Z) passed
      // every existing JOIN transcript.
      std::istringstream is(arg);
      long pi = -1, vi = -1;
      double want[3] = {0, 0, 0};
      if (!(is >> pi) || !(is >> vi) || !(is >> want[0] >> want[1] >> want[2])) {
        Fail(run, "parse", "EXPECT POLYVERT needs <polylineIndex> <vertexIndex> <x> <y> <z>", sourceLine);
        return false;
      }
      if (pi < 0 || static_cast<size_t>(pi) + 1 >= run.st.drawing.userPolylineOffsets.size()) {
        Fail(run, "expect", "EXPECT POLYVERT: no polyline at index " + std::to_string(pi), sourceLine);
        return false;
      }
      const int v0 = run.st.drawing.userPolylineOffsets[static_cast<size_t>(pi)];
      const int v1 = run.st.drawing.userPolylineOffsets[static_cast<size_t>(pi) + 1];
      if (vi < 0 || vi >= (v1 - v0)) {
        Fail(run, "expect", "EXPECT POLYVERT: vertex index out of range for that polyline", sourceLine);
        return false;
      }
      const size_t gv = static_cast<size_t>(v0 + vi) * 3;
      if (gv + 2 >= run.st.drawing.userPolylineVerts.size()) {
        Fail(run, "expect", "EXPECT POLYVERT: vertex storage out of range", sourceLine);
        return false;
      }
      double gx = 0., gy = 0.;
      CadCoord::WorldFromLocal(run.st, static_cast<float>(run.st.drawing.userPolylineVerts[gv]),
                                static_cast<float>(run.st.drawing.userPolylineVerts[gv + 1]), &gx, &gy);
      const double got[3] = {gx, gy, static_cast<double>(run.st.drawing.userPolylineVerts[gv + 2])};
      const char* names[3] = {"x", "y", "z"};
      for (int k = 0; k < 3; ++k) {
        if (std::fabs(got[k] - want[k]) > 0.01) {
          char msg[192];
          std::snprintf(msg, sizeof(msg), "EXPECT POLYVERT %ld %ld: %s is %.6f, expected %.6f", pi, vi, names[k],
                        got[k], want[k]);
          Fail(run, "expect", msg, sourceLine);
          return false;
        }
      }
      return true;
    } else if (what == "PICKAT") {
      // EXPECT PICKAT <x> <y> <tolWorld> <NONE|LINE|ARC|POLYLINE|CIRCLE|ELLIPSE> — what
      // PickClosestCadEntity resolves at a world point within a world tolerance. The screen-space
      // hover/click plumbing has no headless equivalent, but the geometry math (REQ-316: a curved
      // polyline segment / an arc must be pickable ON the curve, not only near its chord) does.
      std::istringstream is(arg);
      double px = 0.0, py = 0.0, tol = 0.0;
      std::string want;
      if (!(is >> px >> py >> tol >> want)) {
        Fail(run, "parse", "EXPECT PICKAT needs <x> <y> <tolWorld> <TYPE>", sourceLine);
        return false;
      }
      SelectedEntity hit{};
      float d2 = 0.f;
      const bool got = PickClosestCadEntity(run.st, px, py, static_cast<float>(tol), &hit, &d2, nullptr);
      const std::string gotType =
          !got ? "NONE"
               : (hit.type == SelectedEntity::Type::LineSeg     ? "LINE"
                  : hit.type == SelectedEntity::Type::Arc        ? "ARC"
                  : hit.type == SelectedEntity::Type::Polyline   ? "POLYLINE"
                  : hit.type == SelectedEntity::Type::Circle     ? "CIRCLE"
                  : hit.type == SelectedEntity::Type::Ellipse    ? "ELLIPSE"
                                                                 : "OTHER");
      if (gotType != UpperAscii(want)) {
        Fail(run, "expect",
             "EXPECT PICKAT (" + std::to_string(px) + "," + std::to_string(py) + " tol " +
                 std::to_string(tol) + "): got " + gotType + ", expected " + UpperAscii(want),
             sourceLine);
        return false;
      }
      return true;
    } else if (what == "POLYARCS") {
      // EXPECT POLYARCS <polylineIndex> <count> — how many of a polyline's segments are curved
      // (non-zero bulge). Direction-independent, so it is the right assertion for a JOIN result
      // whose Eulerian walk may traverse an arc either way (REQ-316 / ADR-047).
      std::istringstream is(arg);
      long pi = -1, want = -1;
      if (!(is >> pi) || !(is >> want)) {
        Fail(run, "parse", "EXPECT POLYARCS needs <polylineIndex> <count>", sourceLine);
        return false;
      }
      if (pi < 0 || static_cast<size_t>(pi) + 1 >= run.st.drawing.userPolylineOffsets.size()) {
        Fail(run, "expect", "EXPECT POLYARCS: no polyline at index " + std::to_string(pi), sourceLine);
        return false;
      }
      const int v0 = run.st.drawing.userPolylineOffsets[static_cast<size_t>(pi)];
      const int v1 = run.st.drawing.userPolylineOffsets[static_cast<size_t>(pi) + 1];
      long got = 0;
      for (int vi = v0; vi < v1; ++vi)
        if (static_cast<size_t>(vi) < run.st.drawing.userPolylineVertsBulge.size() &&
            std::fabs(run.st.drawing.userPolylineVertsBulge[static_cast<size_t>(vi)]) > 1e-9)
          ++got;
      if (got != want) {
        Fail(run, "expect",
             "EXPECT POLYARCS " + std::to_string(pi) + ": " + std::to_string(got) +
                 " curved segments, expected " + std::to_string(want),
             sourceLine);
        return false;
      }
      return true;
    } else if (what == "CIRCLEXYZ") {
      // EXPECT CIRCLEXYZ <index> <cx> <cy> <cz> <r> <nx> <ny> <nz> — one circle's centre in WORLD
      // coordinates, its radius, and its PLANE NORMAL (REQ-312).
      //
      // The normal is the half no count and no log line can see. A circle drawn on a tilted UCS
      // whose normal came out world +Z is a flat circle in the wrong plane, and it passes every
      // other oracle in this file — which is exactly how the gap this requirement closes survived.
      std::istringstream is(arg);
      long idx = -1;
      double want[7] = {0, 0, 0, 0, 0, 0, 1};
      if (!(is >> idx) || !(is >> want[0] >> want[1] >> want[2] >> want[3] >> want[4] >> want[5] >> want[6])) {
        Fail(run, "parse", "EXPECT CIRCLEXYZ needs <index> <cx> <cy> <cz> <r> <nx> <ny> <nz>", sourceLine);
        return false;
      }
      const size_t base = static_cast<size_t>(idx) * 4;
      if (idx < 0 || base + 3 >= run.st.drawing.userCirclesCxCyZR.size()) {
        Fail(run, "expect",
             "EXPECT CIRCLEXYZ: no circle at index " + std::to_string(idx) + " (there are " +
                 std::to_string(run.st.drawing.userCirclesCxCyZR.size() / 4) + ")",
             sourceLine);
        return false;
      }
      double gcx = 0.;
      double gcy = 0.;
      CadCoord::WorldFromLocal(run.st, static_cast<float>(run.st.drawing.userCirclesCxCyZR[base]),
                               static_cast<float>(run.st.drawing.userCirclesCxCyZR[base + 1]), &gcx, &gcy);
      float nx = 0.f;
      float ny = 0.f;
      float nz = 1.f;
      CircleNormalAt(run.st.drawing.userCircleNormals, static_cast<size_t>(idx), &nx, &ny, &nz);
      const double got[7] = {gcx,
                             gcy,
                             static_cast<double>(run.st.drawing.userCirclesCxCyZR[base + 2]),
                             static_cast<double>(run.st.drawing.userCirclesCxCyZR[base + 3]),
                             static_cast<double>(nx),
                             static_cast<double>(ny),
                             static_cast<double>(nz)};
      const char* names[7] = {"cx", "cy", "cz", "r", "nx", "ny", "nz"};
      for (int k = 0; k < 7; ++k) {
        // The first four are lengths and get REQ-101's 0.01 ft. The normal is a unit direction with
        // no unit of length at all, so it is held to 1e-4 — loose enough for the float round trip
        // through the store, tight enough that a plane off by a fifth of a degree still fails.
        const double tol = k < 4 ? 0.01 : 1e-4;
        if (std::fabs(got[k] - want[k]) > tol) {
          char msg[256];
          std::snprintf(msg, sizeof(msg), "EXPECT CIRCLEXYZ %ld: %s is %.6f, expected %.6f", idx, names[k],
                        got[k], want[k]);
          Fail(run, "expect", msg, sourceLine);
          return false;
        }
      }
      return true;
    } else if (what == "ARCPOINTS") {
      // EXPECT ARCPOINTS <index> <sx> <sy> <sz> <ex> <ey> <ez> — where an arc actually STARTS and
      // ENDS, in WORLD coordinates, to REQ-101's 0.01 ft.
      //
      // The arc counterpart of LINEXYZ, and deliberately expressed as endpoints rather than as
      // centre/start/sweep: REQ-312's acceptance is written about where an arc's ends land, and a
      // centre, a start angle and a sweep can each be individually plausible while the plane they
      // are measured in is the wrong one. Resolved through the one shared parametrisation
      // (`CurvePlane` + `CurvePointAt`), so this asserts the same maths the renderer draws with.
      std::istringstream is(arg);
      long idx = -1;
      double want[6] = {0, 0, 0, 0, 0, 0};
      if (!(is >> idx) || !(is >> want[0] >> want[1] >> want[2] >> want[3] >> want[4] >> want[5])) {
        Fail(run, "parse", "EXPECT ARCPOINTS needs <index> <sx> <sy> <sz> <ex> <ey> <ez>", sourceLine);
        return false;
      }
      if (idx < 0 || static_cast<size_t>(idx) >= run.st.drawing.userArcs.size()) {
        Fail(run, "expect",
             "EXPECT ARCPOINTS: no arc at index " + std::to_string(idx) + " (there are " +
                 std::to_string(run.st.drawing.userArcs.size()) + ")",
             sourceLine);
        return false;
      }
      const CadArc& a = run.st.drawing.userArcs[static_cast<size_t>(idx)];
      const ucs::Ucs plane = CurvePlane(a);
      const ray3d::Vec3 s = CurvePointAt(plane, static_cast<double>(a.r), static_cast<double>(a.startRad));
      const ray3d::Vec3 e =
          CurvePointAt(plane, static_cast<double>(a.r), static_cast<double>(a.startRad) + static_cast<double>(a.sweepRad));
      // Storage is local in XY, absolute in Z (ADR-025 (b)) — lifted to world so a transcript's
      // numbers do not silently depend on whether the drawing happened to have been rebased.
      double sx = 0.;
      double sy = 0.;
      double ex = 0.;
      double ey = 0.;
      CadCoord::WorldFromLocal(run.st, static_cast<float>(s.x), static_cast<float>(s.y), &sx, &sy);
      CadCoord::WorldFromLocal(run.st, static_cast<float>(e.x), static_cast<float>(e.y), &ex, &ey);
      const double got[6] = {sx, sy, s.z, ex, ey, e.z};
      const char* names[6] = {"sx", "sy", "sz", "ex", "ey", "ez"};
      for (int k = 0; k < 6; ++k) {
        if (std::fabs(got[k] - want[k]) > 0.01) {
          char msg[256];
          std::snprintf(msg, sizeof(msg), "EXPECT ARCPOINTS %ld: %s is %.6f, expected %.6f", idx, names[k],
                        got[k], want[k]);
          Fail(run, "expect", msg, sourceLine);
          return false;
        }
      }
      return true;
    } else if (what == "LABELANCHOR") {
      // EXPECT LABELANCHOR — every survey label holds the same position relative to its own point,
      // whatever its text says: same LEFT EDGE offset, same VERTICAL CENTRE offset.
      //
      // Two axes, two different reasons, and the asymmetry is the design rather than an oversight.
      // X is where the marker was in danger: with a centred X, half of every added character came
      // back west, so the longest description was the one that buried its own point. X is therefore
      // pinned at the left edge and the box grows away east. Y was never exposed — the box already
      // stands clear to the east — so Y is centred, which is what puts the label beside the point
      // instead of hanging under it. Pinning `boxMaxY` here instead would re-assert the old
      // hangs-below layout and fail the moment a label had two lines rather than one.
      //
      // The width check is a vacuity guard, in the spirit of EXPECT DIFFERENTFILE: six boxes of
      // identical size would satisfy an equal-offsets test perfectly while proving nothing, because
      // the text never varied. Offsets equal AND widths varying is what has content.
      float dx0 = 0.f;
      float dy0 = 0.f;
      float w0 = 0.f;
      bool first = true;
      bool widthVaries = false;
      long labels = 0;
      for (const SurveyPoint& p : run.st.drawing.surveyPoints) {
        const int aix = FindSurveyLabelAnnIndex(run.st, p);
        if (aix < 0)
          continue;
        const CadAnnotation& a = run.st.drawing.cadAnnotations[static_cast<size_t>(aix)];
        const float dx = a.boxMinX - static_cast<float>(p.easting);
        const float dy = 0.5f * (a.boxMinY + a.boxMaxY) - static_cast<float>(p.northing);
        const float w = a.boxMaxX - a.boxMinX;
        ++labels;
        if (dx < 0.f) {
          Fail(run, "expect",
               "LABELANCHOR: point " + std::to_string(p.id) + " starts west of its own marker (dx=" +
                   std::to_string(dx) + ")",
               sourceLine);
          return false;
        }
        if (first) {
          dx0 = dx;
          dy0 = dy;
          w0 = w;
          first = false;
          continue;
        }
        // Tolerance is a whisker: these offsets are the SAME arithmetic on the same two floats for
        // every point, so anything beyond rounding means the text moved the anchor.
        constexpr float kTol = 1.e-3f;
        if (std::fabs(dx - dx0) > kTol || std::fabs(dy - dy0) > kTol) {
          Fail(run, "expect",
               "LABELANCHOR: point " + std::to_string(p.id) + " anchors at (" + std::to_string(dx) +
                   ", " + std::to_string(dy) + ") but the first label anchors at (" +
                   std::to_string(dx0) + ", " + std::to_string(dy0) +
                   ") — the label's text is moving its anchor",
               sourceLine);
          return false;
        }
        if (std::fabs(w - w0) > kTol)
          widthVaries = true;
      }
      if (labels < 2) {
        Fail(run, "expect",
             "LABELANCHOR: needs at least two labelled points to compare, found " +
                 std::to_string(labels),
             sourceLine);
        return false;
      }
      if (!widthVaries) {
        Fail(run, "expect",
             "LABELANCHOR: every label box is the same width, so equal anchors prove nothing — "
             "the fixture must vary the description text",
             sourceLine);
        return false;
      }
    } else if (what == "PAPERLINE") {
      // EXPECT PAPERLINE <layout> <line> <x0> <y0> <x1> <y1> — paper-inch endpoints in one
      // specific layout. Counts alone cannot prove TRIM shortened a paper line or stayed out of
      // another layout, so this reads the same layout-owned line store the renderer and document JSON payload writer use.
      std::istringstream is(arg);
      long layoutIx = -1, lineIx = -1;
      double want[4] = {};
      if (!(is >> layoutIx >> lineIx >> want[0] >> want[1] >> want[2] >> want[3])) {
        Fail(run, "parse", "EXPECT PAPERLINE needs <layout> <line> <x0> <y0> <x1> <y1>", sourceLine);
        return false;
      }
      if (layoutIx < 0 || static_cast<size_t>(layoutIx) >= run.st.drawing.paperLayouts.size() || lineIx < 0) {
        Fail(run, "expect", "PAPERLINE: layout or line index is out of range", sourceLine);
        return false;
      }
      const auto& lines = run.st.drawing.paperLayouts[static_cast<size_t>(layoutIx)].paperLines;
      const size_t base = static_cast<size_t>(lineIx) * 6;
      if (base + 4 >= lines.size()) {
        Fail(run, "expect", "PAPERLINE: line index is out of range", sourceLine);
        return false;
      }
      const double got[4] = {lines[base], lines[base + 1], lines[base + 3], lines[base + 4]};
      const char* names[4] = {"x0", "y0", "x1", "y1"};
      for (int k = 0; k < 4; ++k) {
        if (std::fabs(got[k] - want[k]) > 0.01) {
          char msg[256];
          std::snprintf(msg, sizeof(msg), "PAPERLINE %ld %ld: %s is %.6f, expected %.6f", layoutIx,
                        lineIx, names[k], got[k], want[k]);
          Fail(run, "expect", msg, sourceLine);
          return false;
        }
      }
    } else if (what == "PAPERPOLYLINE") {
      // EXPECT PAPERPOLYLINE <layout> <polyline> <x0> <y0> <x1> <y1> — assert the two
      // endpoints of a trimmed open paper polyline, including which side the pick retained.
      std::istringstream is(arg);
      long layoutIx = -1, polyIx = -1;
      double want[4] = {};
      if (!(is >> layoutIx >> polyIx >> want[0] >> want[1] >> want[2] >> want[3])) {
        Fail(run, "parse", "EXPECT PAPERPOLYLINE needs <layout> <polyline> <x0> <y0> <x1> <y1>", sourceLine);
        return false;
      }
      if (layoutIx < 0 || static_cast<size_t>(layoutIx) >= run.st.drawing.paperLayouts.size() || polyIx < 0) {
        Fail(run, "expect", "PAPERPOLYLINE: layout or polyline index is out of range", sourceLine);
        return false;
      }
      const auto& layout = run.st.drawing.paperLayouts[static_cast<size_t>(layoutIx)];
      const size_t index = static_cast<size_t>(polyIx);
      if (index + 1 >= layout.paperPolyOffsets.size()) {
        Fail(run, "expect", "PAPERPOLYLINE: polyline index is out of range", sourceLine);
        return false;
      }
      const int begin = layout.paperPolyOffsets[index], end = layout.paperPolyOffsets[index + 1];
      if (end - begin != 2) {
        Fail(run, "expect", "PAPERPOLYLINE: expected exactly two vertices after trimming", sourceLine);
        return false;
      }
      const size_t base = static_cast<size_t>(begin) * 3;
      const double got[4] = {layout.paperPolyVerts[base], layout.paperPolyVerts[base + 1],
                             layout.paperPolyVerts[base + 3], layout.paperPolyVerts[base + 4]};
      const char* names[4] = {"x0", "y0", "x1", "y1"};
      for (int k = 0; k < 4; ++k) {
        if (std::fabs(got[k] - want[k]) > 0.01) {
          char msg[256];
          std::snprintf(msg, sizeof(msg), "PAPERPOLYLINE %ld %ld: %s is %.6f, expected %.6f", layoutIx,
                        polyIx, names[k], got[k], want[k]);
          Fail(run, "expect", msg, sourceLine);
          return false;
        }
      }
    } else {
      long want = 0;
      std::istringstream is(arg);
      if (!(is >> want)) {
        Fail(run, "parse", "EXPECT " + what + " needs a count", sourceLine);
        return false;
      }
      long got = -1;
      if (what == "LINES")
        got = static_cast<long>(run.st.drawing.userLinesFlat.size() / 6);
      else if (what == "CIRCLES")
        got = static_cast<long>(run.st.drawing.userCirclesCxCyZR.size() / 4);
      else if (what == "POLYLINES")
        got = static_cast<long>(PolylineCountOf(run.st));
      // Paper-space counts, so a transcript can say WHICH SPACE geometry landed in rather than only
      // how much of it exists. A draw command that writes to the wrong store leaves the model count
      // right and the paper count zero, which is invisible to every model-side count above — that is
      // issue #84 exactly, and REQ-039 (6) ("none of these paper edits change model geometry") has
      // no other way to be stated as something a transcript can fail. Both verbs sum across every
      // layout (merge reconciliation, D-2026-08-25-l) rather than reading layout 0 only, so a
      // multi-layout drawing is checkable the same way a single-layout one already was.
      else if (what == "PAPERPOLYLINES") {
        got = 0;
        for (const PaperLayout& L : run.st.drawing.paperLayouts)
          got += static_cast<long>(L.paperPolyOffsets.empty() ? 0 : L.paperPolyOffsets.size() - 1);
      } else if (what == "PAPERLINES") {
        got = 0;
        for (const PaperLayout& L : run.st.drawing.paperLayouts)
          got += static_cast<long>(L.paperLines.size() / 6);
      }
      // Sum of every layout's paper-space circles/arcs/ellipses (REQ-039 / issue #86), the same
      // model-vs-paper split PAPERPOLYLINES established for issue #84.
      else if (what == "PAPERCIRCLES") {
        got = 0;
        for (const PaperLayout& L : run.st.drawing.paperLayouts)
          got += static_cast<long>(L.paperCircles.size() / 3);
      } else if (what == "PAPERARCS") {
        got = 0;
        for (const PaperLayout& L : run.st.drawing.paperLayouts)
          got += static_cast<long>(L.paperArcs.size());
      } else if (what == "PAPERELLIPSES") {
        got = 0;
        for (const PaperLayout& L : run.st.drawing.paperLayouts)
          got += static_cast<long>(L.paperEllipses.size());
      }
      else if (what == "ARCS")
        got = static_cast<long>(run.st.drawing.userArcs.size());
      else if (what == "ELLIPSES")
        got = static_cast<long>(run.st.drawing.userEllipses.size());
      else if (what == "ANNOTATIONS")
        got = static_cast<long>(run.st.drawing.cadAnnotations.size());
      else if (what == "TABLES")
        got = static_cast<long>(run.st.drawing.cadTables.size());
      else if (what == "SURVEYPOINTS")
        got = static_cast<long>(run.st.drawing.surveyPoints.size());
      // Not a geometry count: what the drawing currently considers picked. It is the only way to
      // assert that something is NOT selectable — REQ-084's isolation gate, where the object is
      // still in the drawing and must simply refuse to be picked.
      else if (what == "SELECTED")
        got = static_cast<long>(run.st.selection.size());
      // How many FACES / EDGES / VERTICES of solids are selected (REQ-318 increment 2). A separate
      // count from SELECTED and not a subset of it: the two stores are mutually exclusive by
      // decision (D-2026-09-04-a), so "SELECTED 0 / SUBOBJECTS 1" is the assertion that says the
      // sub-object selection did not leak into the entity one — which is #148's criterion 2 stated
      // as a number rather than as a promise.
      else if (what == "SUBOBJECTS")
        got = static_cast<long>(run.st.subObjectSelection.size());
      // Whether a translate gizmo is drawn at all (REQ-060 acceptance 3: "no gizmo is drawn when
      // the selection is empty"). Asserted through `CadGizmoVisible`, which is the same predicate
      // `BuildGizmoOverlay` early-outs on — so this is the drawing decision itself, not a
      // restatement of it that could drift.
      else if (what == "GIZMO")
        got = CadGizmoVisible(run.st) ? 1L : 0L;
      // Which handle is armed: -1 none, 0 X, 1 Y, 2 Z. "A drag is armed" and "the drag is along the
      // axis you aimed at" are different claims, and the second is the one a mis-projected pick
      // breaks silently.
      else if (what == "GIZMOAXIS")
        got = static_cast<long>(run.st.gizmoDragActive ? run.st.gizmoDragAxis : -1);
      // Which OPERATION the gizmo is set to: 0 move, 1 rotate, 2 scale (TASK-232). Its own verb
      // because the operation is a stored SETTING rather than something derived from the selection,
      // so nothing else a transcript can read would reveal it.
      else if (what == "GIZMOOP")
        got = run.st.gizmoOp == CadGizmoOp::Translate ? 0L
              : run.st.gizmoOp == CadGizmoOp::Rotate  ? 1L
                                                      : 2L;
      // How many handles the gizmo has: 3 on an entity selection, 1 on a solid FACE, 0 for none.
      // The count is the difference between the two modes made assertable — a face gizmo that grew
      // a second handle would be offering a direction `brep::PushPullFace` cannot move a face in.
      else if (what == "GIZMOAXES")
        got = static_cast<long>(CadGizmoAxisCountFor(run.st));
      else if (what == "SUBOBJECTFACES" || what == "SUBOBJECTEDGES" || what == "SUBOBJECTVERTICES") {
        const solidpick::Kind want = what == "SUBOBJECTFACES"   ? solidpick::Kind::Face
                                     : what == "SUBOBJECTEDGES" ? solidpick::Kind::Edge
                                                                : solidpick::Kind::Vertex;
        // By KIND, because "one sub-object is selected" and "the selected sub-object is the face
        // you aimed at" are different claims — the same distinction SELECTEDSURFACES draws below,
        // and here it is load-bearing: precedence is vertex, then edge, then face, so a pick that
        // silently returned the wrong KIND is precisely the failure this increment can have.
        got = static_cast<long>(std::count_if(
            run.st.subObjectSelection.begin(), run.st.subObjectSelection.end(),
            [&](const SelectedSubObject& s) { return s.kind == want; }));
      }
      else if (what == "SURFACES")
        got = static_cast<long>(run.st.drawing.cadSurfaces.size());
      // How many of the CURRENT selection are TIN surfaces (REQ-068 / ADR-036 (b)). Distinct from
      // SELECTED on purpose: "1 object is selected" and "the selected object is the surface" are
      // different claims, and a surface pick that silently returned the polyline underneath it would
      // satisfy the first. It is also the only way to assert a REFUSAL — that MOVE dropped the
      // surface and kept everything else — which is ADR-036 (c)'s whole obligation.
      else if (what == "SELECTEDSURFACES")
        got = static_cast<long>(std::count_if(
            run.st.selection.begin(), run.st.selection.end(),
            [](const SelectedEntity& e) { return e.type == SelectedEntity::Type::Surface; }));
      // Border segments the display cache holds for surface 0 (ADR-036 (e)). Asserts the cache is
      // POPULATED, which is what the selection highlight reads; a highlight that silently drew
      // nothing would otherwise look exactly like a surface that was never selected.
      else if (what == "SURFACEBORDERSEGS") {
        const std::vector<float>* b = run.st.drawing.cadSurfaces.empty() ? nullptr : SurfaceBorderEdges(run.st, 0);
        got = b ? static_cast<long>(b->size() / 6) : 0;
      }
      // The rest of surface 0's generated display geometry (REQ-070 / ADR-036 (e)). These are what
      // make REQ-070's toggle matrix assertable — "triangles off and contours on draws only
      // contours" is a claim about which of these buffers is EMPTY, and a renderer that skipped a
      // component it had nonetheless generated would pass an eyes-only check of the same thing.
      else if (what == "SURFACETRISEGS")
        got = static_cast<long>(SurfaceCacheSegs(run.st, &AppCommandState::SurfaceDisplayCacheEntry::triangleEdges));
      else if (what == "SURFACEMINORSEGS")
        got = static_cast<long>(SurfaceCacheSegs(run.st, &AppCommandState::SurfaceDisplayCacheEntry::minorContours));
      else if (what == "SURFACEMAJORSEGS")
        got = static_cast<long>(SurfaceCacheSegs(run.st, &AppCommandState::SurfaceDisplayCacheEntry::majorContours));
      // How many batches the renderer would be handed, across every visible surface. Zero means
      // nothing is drawn for surfaces at all, which is how "a surface on a frozen layer" and "a
      // style with everything switched off" are told apart from a cache that simply never filled.
      else if (what == "SOLIDS")
        got = static_cast<long>(run.st.drawing.cadSolids.size());
      // How many solids the renderer would be handed this frame — the cache and the visibility
      // filter, not the document. A solid on a frozen layer counts in SOLIDS and not in SOLIDBATCHES,
      // which is the only way a transcript can state REQ-084 (d) for a solid.
      else if (what == "SOLIDBATCHES")
        got = static_cast<long>(run.st.solidDisplayGeometry.solids.size());
      // How many visible solids feed the batches this frame — the visibility filter's output BEFORE
      // GitHub #194's coalescing merges solids that share an appearance. SOLIDBATCHES went from "one
      // per drawn solid" to "one per resolved colour/lineweight"; this is what still lets a transcript
      // count what layer off/freeze removed. Derived the same way the assembly pass does it.
      else if (what == "SOLIDVISIBLE") {
        got = 0;
        for (size_t si = 0; si < run.st.drawing.cadSolids.size(); ++si) {
          if (!SolidVisible(run.st, si))
            continue;
          const CadSolidPtr& sp = run.st.drawing.cadSolids[si];
          const auto ce = std::find_if(run.st.solidDisplayCache.begin(), run.st.solidDisplayCache.end(),
                                       [&](const CadSolidTessellation& e) { return e.key.lock() == sp; });
          if (ce != run.st.solidDisplayCache.end() && !ce->empty())
            ++got;
        }
      }
      // Distinct (re)tessellations across the run — #120's "do not regenerate a solid's render mesh
      // every frame" expressed as a count. Paired with SOLIDTRIS: the cache HAS content and is not
      // being silently rebuilt behind an orbit.
      else if (what == "SOLIDTESSGEN")
        got = static_cast<long>(run.st.solidDisplayRegenCount);
      // Triangles in the whole solid tessellation cache. #120 asks that the render mesh not be
      // regenerated every frame; this is what lets a transcript assert the cache HAS content and,
      // paired with SOLIDTESSGEN below, that it is not being rebuilt behind the scenes.
      // Segments in the solid wireframe the renderer is handed - edges PLUS isolines, which share one
      // buffer. This is how a transcript can say that ISOLINES actually reaches the display rather
      // than only being stored.
      else if (what == "SOLIDEDGESEGS") {
        got = 0;
        for (const CadSolidTessellation& e : run.st.solidDisplayCache)
          got += static_cast<long>(e.edgeVerts.size() / 6);
      }
      else if (what == "SOLIDTRIS") {
        got = 0;
        for (const CadSolidTessellation& e : run.st.solidDisplayCache)
          got += static_cast<long>(e.triVerts.size() / 9);
      }
      else if (what == "SURFACEBATCHES")
        got = static_cast<long>(run.st.surfaceDisplayGeometry.lines.size());
      // REQ-072 band-fill and slope-arrow geometry, surface 0's cache entry only — see
      // SurfaceCacheBandTriCount / SurfaceCacheArrowSegCount above for what "one" counts as.
      else if (what == "SURFACEBANDTRIS")
        got = static_cast<long>(SurfaceCacheBandTriCount(run.st));
      else if (what == "SURFACEARROWSEGS")
        got = static_cast<long>(SurfaceCacheArrowSegCount(run.st));
      // How many REQ-072 band batches the renderer would be handed, across every visible surface —
      // the band-fill twin of SURFACEBATCHES.
      else if (what == "SURFACEBANDBATCHES")
        got = static_cast<long>(run.st.surfaceDisplayGeometry.bandTriangles.size());
      // How many DISTINCT triangulations surface 0 has had since the transcript began. This is the
      // only direct way to assert REQ-070's central condition — "changing the contour interval
      // updates the display **without rebuilding the triangulation**". Segment counts cannot say it:
      // a retriangulation that produced the same number of edges would pass one, and this cannot be
      // satisfied by anything except the triangulation genuinely not being rebuilt.
      else if (what == "SURFACETINGEN")
        got = static_cast<long>(run.surfaceTinGeneration);
      // 1 when the drawing's polylines carry exactly the segments the display cache is showing as
      // contours (REQ-071). This is the acceptance condition that cannot be expressed as a count: a
      // wrong-but-plausible extraction — one interval out, or the previous style's contours — has the
      // same polyline count as a right one.
      else if (what == "EXTRACTMATCHESDISPLAY")
        got = ExtractedContoursMatchDisplay(run.st) ? 1 : 0;
      else {
        Fail(run, "parse",
             "EXPECT: unknown quantity " + what +
                 " (LINES CIRCLES POLYLINES ARCS ELLIPSES ANNOTATIONS TABLES SURVEYPOINTS SELECTED"
                 " SURFACES SELECTEDSURFACES SURFACEBORDERSEGS SURFACETRISEGS SURFACEMINORSEGS"
                 " EXTRACTMATCHESDISPLAY"
                 " SURFACEMAJORSEGS SURFACEBATCHES SURFACETINGEN SURFACEBANDTRIS SURFACEARROWSEGS"
                 " SURFACEBANDBATCHES SOLIDS SOLIDBATCHES SOLIDTRIS SOLIDEDGESEGS)",
             sourceLine);
        return false;
      }
      if (got != want) {
        Fail(run, "expect",
             what + ": expected " + std::to_string(want) + ", got " + std::to_string(got),
             sourceLine);
        return false;
      }
    }

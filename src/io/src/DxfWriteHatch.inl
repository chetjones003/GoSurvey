// A HATCH as DXF states it, for model space, sheets and block definitions alike.

/// Names the patterns used in model space, on sheets and in \p blocks that the pattern library does not have.
/// \p effect: what becomes of those hatches.
void LogMissingHatchPatterns(const AppCommandState& st, const std::vector<const CadBlockDefinition*>& blocks, const char* source, const char* effect,
                             std::vector<std::string>* log) {
  std::map<std::string, std::string> missing;  // by name in lower case, as the library is searched
  const auto check = [&](const std::vector<CadFilledRegion>& regions) {
    for (const CadFilledRegion& fr : regions)
      if (!fr.isSolid() && !hatchpat::Find(st.hatchPatternLibrary, fr.patternName))
        missing.emplace(StringUtil::toLowerAsciiCopy(fr.patternName), fr.patternName);
  };
  check(st.drawing.cadFilledRegions);
  for (const PaperLayout& layout : st.drawing.paperLayouts)
    check(layout.paperFilledRegions);
  for (const CadBlockDefinition* def : blocks)
    check(def->content.cadFilledRegions);
  if (missing.empty())
    return;
  std::string names;
  for (const auto& [key, name] : missing)
    names += (names.empty() ? "" : ", ") + name;
  log->push_back(std::string(source) + " — hatches with these patterns " + effect +
                 ", because the pattern library does not have them: " + names + ".");
}

/// Groups 52, 41, 77 and 78, then each line family of \p def as DXF wants it: turned and scaled to the hatch, with
/// its base point \p phase away, where the pattern starts. Without \p def the hatch has its name but no lines.
void DxfAppendHatchPattern(const CadFilledRegion& fr, const hatchpat::Def* def, const ucs::Point2D& phase,
                           std::vector<DxfOutPair>* out) {
  const auto num = [out](int code, double v) { out->push_back({code, DxfFormatDouble(v)}); };
  const double scale = std::max(0.01, fr.patternScale);  // the least the pattern is drawn at
  num(52, fr.patternAngleDeg);
  num(41, scale);
  out->push_back({77, "0"});  // not doubled
  out->push_back({78, std::to_string(def ? def->lines.size() : 0)});
  if (!def)
    return;
  const auto turned = [&](double x, double y, double deg) {
    const double c = std::cos(deg * kDegToRad), s = std::sin(deg * kDegToRad);
    return ucs::Point2D{scale * (x * c - y * s), scale * (x * s + y * c)};
  };
  for (const hatchpat::Line& line : def->lines) {
    const double lineDeg = line.angleDeg + fr.patternAngleDeg;
    const ucs::Point2D base = turned(line.x0, line.y0, fr.patternAngleDeg), step = turned(line.dx, line.dy, lineDeg);
    num(53, lineDeg);
    num(43, base.x + phase.x);
    num(44, base.y + phase.y);
    num(45, step.x);
    num(46, step.y);
    out->push_back({79, std::to_string(line.dashes.size())});
    for (const double dash : line.dashes)
      num(49, dash * scale);
  }
}

/// Everything of a HATCH from its AcDbHatch marker on. \p ox and \p oy take the region's coordinates to the file's.
/// A tilted hatch (issue #1700) is written in its OCS: group 210 is its normal, the boundary its Arbitrary Axis
/// Algorithm X/Y, and the elevation point its distance along the normal.
void DxfAppendHatchBody(const CadFilledRegion& fr, const std::vector<hatchpat::Def>& library, double ox, double oy,
                        std::vector<DxfOutPair>* out) {
  const auto add = [out](int code, std::string v) { out->push_back({code, std::move(v)}); };
  ucs::Ucs ocs;
  const bool tilted = !hatchgeom::IsFlat(fr) && ucs::FromNormal({0.0, 0.0, 0.0}, {fr.nx, fr.ny, fr.nz}, &ocs);
  const auto inPlane = [&](double x, double y, double z) {
    return tilted ? ucs::WorldToPlane(ocs, {x, y, z}) : ucs::Point2D{x, y};
  };
  const auto corner = [&](int v) {
    const double* p = fr.vertsXyz.data() + static_cast<size_t>(v) * 3;
    return inPlane(p[0] + ox, p[1] + oy, p[2]);
  };
  const double* first = fr.vertsXyz.data();
  const double elevation = tilted ? ray3d::Dot({first[0] + ox, first[1] + oy, first[2]}, ocs.zAxis) : first[2];
  std::vector<size_t> loops;
  for (size_t i = 0; i < fr.loopStart.size(); ++i)
    if (fr.loopCount(i) >= 3)
      loops.push_back(i);

  add(100, "AcDbHatch");
  add(10, "0.0");
  add(20, "0.0");
  add(30, elevation == 0.0 ? "0.0" : DxfFormatDouble(elevation));
  // Every digit of the normal counts (REQ-312): the reader rebuilds the OCS from it.
  add(210, tilted ? DxfFormatDouble(fr.nx) : "0.0");
  add(220, tilted ? DxfFormatDouble(fr.ny) : "0.0");
  add(230, tilted ? DxfFormatDouble(fr.nz) : "1.0");
  add(2, fr.isSolid() ? "SOLID" : fr.patternName);
  add(70, fr.isSolid() ? "1" : "0");
  add(71, "0");  // non-associative
  add(91, std::to_string(loops.size()));
  for (const size_t i : loops) {
    add(92, "3");  // external (1) + polyline (2)
    add(72, "0");  // no bulges: arcs are kept as short chords
    add(73, "1");  // closed
    add(93, std::to_string(fr.loopCount(i)));
    for (int v = 0; v < fr.loopCount(i); ++v) {
      const ucs::Point2D p = corner(fr.loopStart[i] + v);
      add(10, DxfFormatDouble(p.x));
      add(20, DxfFormatDouble(p.y));
    }
    add(97, "0");  // number of source boundary objects
  }
  add(75, "0");  // hatch style = normal
  add(76, "1");  // predefined pattern type
  if (!fr.isSolid())
    DxfAppendHatchPattern(fr, hatchpat::Find(library, fr.patternName), inPlane(ox, oy, 0.0), out);
  add(98, "1");  // one seed point
  add(10, DxfFormatDouble(corner(0).x));
  add(20, DxfFormatDouble(corner(0).y));
}

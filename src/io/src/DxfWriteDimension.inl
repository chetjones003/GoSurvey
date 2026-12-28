// A dimension as other programs see it: a LINE per stroke and a TEXT, whose extended data holds the definition
// GoSurvey reads back (ADR 0015). Model space, sheets and block definitions all write it this way.

/// The strokes of \p an. A sheet is in plotted inches; anywhere else is at the current annotation scale with the
/// drawing's arrow multiplier (issue #1676). False when there is nothing to draw.
bool DxfDimensionStrokes(const AppCommandState& st, const CadAnnotation& an, bool onSheet, CadDimStrokeParams* params,
                         CadDimWorldStrokes* strokes) {
  const DimensionStyle& style = CadDimensionStyleForAnnotation(st, an);
  *params = onSheet ? CadDimStrokeParamsFor(an, style, 1.0, nullptr, -1, nullptr, false, st.viewportDimArrowScale)
                    : CadDimStrokeParamsFor(an, style, st.drawing.modelUnitsPerPlottedInch, &st.drawing.annotationScales,
                                            st.currentAnnotationScaleIndex, nullptr, true, st.viewportDimArrowScale);
  return CadDimBuildWorldStrokes(an, *params, strokes);
}

/// How many handles \p an takes: one per stroke and one for its label.
uint64_t DxfDimensionEntityCount(const AppCommandState& st, const CadAnnotation& an, bool onSheet) {
  CadDimStrokeParams params;
  CadDimWorldStrokes strokes;
  return DxfDimensionStrokes(st, an, onSheet, &params, &strokes) ? strokes.segs.size() + 1u : 0u;
}

/// The LINEs, each naming the label it belongs to. \p beginLine writes a LINE's header, \p emit one pair.
/// strokes.segs already has each arrowhead's outline; strokes.arrows repeats those edges for filled drawing.
template <class BeginLine, class Emit>
void DxfWriteDimensionLines(const CadAnnotation& an, const CadDimWorldStrokes& strokes, double ox, double oy,
                            const std::string& labelHandle, const BeginLine& beginLine, const Emit& emit) {
  for (const CadDimWorldSeg& seg : strokes.segs) {
    beginLine();
    emit(100, "AcDbLine");
    // The strokes sit on the dimension's own plane (REQ-057, issue #1700).
    const ray3d::Vec3 a = CadAnnotationPlaneToLocal(an, seg.x0, seg.y0), b = CadAnnotationPlaneToLocal(an, seg.x1, seg.y1);
    emit(10, DxfFormatDouble(a.x + ox));
    emit(20, DxfFormatDouble(a.y + oy));
    emit(30, DxfFormatDouble(a.z));
    emit(11, DxfFormatDouble(b.x + ox));
    emit(21, DxfFormatDouble(b.y + oy));
    emit(31, DxfFormatDouble(b.z));
    emit(210, "0.0");
    emit(220, "0.0");
    emit(230, "1.0");
    emit(1001, "GOSURVEY");
    emit(1000, dxf_dimension::kMarker);
    emit(1000, labelHandle);
  }
}

/// Fills in the label, whose header \p rec already has. It goes where the strokes put it: for an angular dimension
/// that is on the arc, not at the insertion point.
void DxfPlaceDimensionLabel(const AppCommandState& st, const CadAnnotation& an, const CadDimWorldStrokes& strokes,
                            const CadDimStrokeParams& params, double ox, double oy, DxfTextRecord* rec) {
  rec->x = DxfFormatDouble(strokes.labelX + ox);
  rec->y = DxfFormatDouble(strokes.labelY + oy);
  rec->z = DxfFormatDouble(an.insZ);
  if (CadAnnotationTilted(an)) {  // groups 10/20/30 and 50 are in the OCS of group 210 (issue #1700)
    const ray3d::Vec3 at = CadAnnotationPlaneToLocal(an, strokes.labelX, strokes.labelY);
    const ray3d::Vec3 q = ucs::WorldToUcs(CadAnnotationPlaneAxes(an), {at.x + ox, at.y + oy, at.z});
    rec->x = DxfFormatDouble(q.x);
    rec->y = DxfFormatDouble(q.y);
    rec->z = DxfFormatDouble(q.z);
    rec->extrusionX = DxfFormatDouble(an.nx);
    rec->extrusionY = DxfFormatDouble(an.ny);
    rec->extrusionZ = DxfFormatDouble(an.nz);
  }
  rec->height = DxfFormatDouble(
      CadDimTextHeightWorld(an, &CadDimensionStyleForAnnotation(st, an), params.modelUnitsPerPlottedInch));  // issue #1676
  rec->text = MtextRichFlattenToPlain(CadAnnotationResolvedText(st, an));
  for (char& c : rec->text)
    if (c == '\r' || c == '\n')
      c = ' ';
  rec->rotationDeg = DxfFormatDouble(strokes.labelRotRad * (180.0 / kPi));
}

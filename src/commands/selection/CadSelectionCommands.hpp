/// Issue #1624: erase local vertex \p local of model polyline \p pi, keeping bulges and normals aligned.
void CadPolylineEraseVertex(AppCommandState& st, int pi, int local);
/// Issue #1805: whether \p e sits on a locked layer, so no grip may edit it (as in AutoCAD). When it does and
/// \p log is non-null, says so there, prefixed with \p action. Every entity grip edit asks this: the grab in
/// TryBeginEntityGripAtLocal (Stretch, Lengthen and the plain drag) and the grip menu's Add Vertex and Remove
/// Vertex. Issue #1814: the viewport also asks it to draw a padlock instead of grips, to skip the text, MText and
/// dimension grip grab, and to open no grip menu; alignment station-label drags ask it too.
[[nodiscard]] bool CadEntityGripEditLocked(const AppCommandState& st, const SelectedEntity& e,
                                           std::vector<std::string>* log, const char* action = "Grip edit");
/// Issue #1624, the grip menu's Add Vertex: insert a vertex after vertex grip \p which (or into the segment of
/// an edge / bulge grip) and arm a drag that places it. False, with a message, when nothing was added.
bool CadGripMenuAddPolylineVertex(AppCommandState& st, int pi, int which, std::vector<std::string>* log);
/// Issue #1624, the grip menu's Remove Vertex. Refused when the polyline would be left too short.
bool CadGripMenuRemovePolylineVertex(AppCommandState& st, int pi, int which, std::vector<std::string>* log);

inline void ClearEntityGripInteraction(AppCommandState& st) {
  st.entityGripCompanions.clear();
  st.entityGripInsertedPolyVertex = -1;
  st.entityGripMoveActive = false;
  st.entityGripEntityIndex = -1;
  st.entityGripWhich = -1;
  st.entityGripDownWorldX = 0.0;
  st.entityGripDownWorldY = 0.0;
  st.entityGripTypedDistanceValid = false;
  st.entityGripLengthenMode = false;
}

void RefreshAlignmentOffsets(AppCommandState& st, std::vector<std::string>& log);

/// Whether circle \p ci shows its radius grip. The grip sits at centre + (r, 0) and its drag sets the
/// radius in plan, which is only on the circle when the circle lies flat. A tilted circle keeps just its
/// centre grip, the rule tilted ellipses already follow (`EllipseHasGrips`).
[[nodiscard]] inline bool CircleHasRadiusGrip(const AppCommandState& st, size_t ci) {
  const auto& normals = st.drawing.userCircleNormals;
  if (ci * 3 + 2 >= normals.size()) return true;
  return IsFlatNormal(normals[ci * 3], normals[ci * 3 + 1], normals[ci * 3 + 2]);
}

inline void RestoreEntityGripOriginal(AppCommandState& st) {
  if (!st.entityGripMoveActive)
    return;
  for (const auto& c : st.entityGripCompanions) {  // issue #1624: joined ends and stretched edges
    if (c.type == SelectedEntity::Type::LineSeg && c.index >= 0 && static_cast<size_t>(c.index) < st.drawing.lineCount()) {
      const size_t k = static_cast<size_t>(c.index);
      st.drawing.lineComponent(k, c.which == 0 ? CadLineComponent::X0 : CadLineComponent::X1) = c.origX;
      st.drawing.lineComponent(k, c.which == 0 ? CadLineComponent::Y0 : CadLineComponent::Y1) = c.origY;
    } else if (c.type == SelectedEntity::Type::Polyline && c.index >= 0 &&
               static_cast<size_t>(c.index) + 1 < st.drawing.userPolylineOffsets.size()) {
      const size_t v = static_cast<size_t>(st.drawing.userPolylineOffsets[static_cast<size_t>(c.index)] + c.which);
      if (v < st.drawing.vertexCount()) {
        st.drawing.vertexComponent(v, CadVertexComponent::X) = c.origX;
        st.drawing.vertexComponent(v, CadVertexComponent::Y) = c.origY;
      }
    }
  }
  const int idx = st.entityGripEntityIndex;
  switch (st.entityGripType) {
  case SelectedEntity::Type::LineSeg: {
    if (idx < 0 || static_cast<size_t>(idx) >= st.drawing.lineCount()) return;
    CadLineRecord ln = st.drawing.line(static_cast<size_t>(idx));
    ln.x0 = st.entityGripOrigX0;
    ln.y0 = st.entityGripOrigY0;
    ln.x1 = st.entityGripOrigX1;
    ln.y1 = st.entityGripOrigY1;
    st.drawing.setLine(static_cast<size_t>(idx), ln);
    break;
  }
  case SelectedEntity::Type::Circle: {
    if (idx < 0 || static_cast<size_t>(idx) >= st.drawing.circleCount()) return;
    CadCircleRecord cr = st.drawing.circle(static_cast<size_t>(idx));
    cr.cx = st.entityGripOrigCx;
    cr.cy = st.entityGripOrigCy;
    cr.r = st.entityGripOrigR;  // cz is Z — a grip drag does not change it
    st.drawing.setCircle(static_cast<size_t>(idx), cr);
    break;
  }
  case SelectedEntity::Type::Spline: {  // REQ-443
    if (idx < 0 || static_cast<size_t>(idx) >= st.drawing.cadSplines.size())
      return;
    st.drawing.cadSplines[static_cast<size_t>(idx)] = st.entityGripOrigSpline;
    break;
  }
  case SelectedEntity::Type::Alignment: {  // REQ-487.1
    if (idx < 0 || static_cast<size_t>(idx) >= st.drawing.alignments.size())
      return;
    st.drawing.alignments[static_cast<size_t>(idx)] = st.entityGripOrigAlignment;
    std::vector<std::string> quiet;
    RefreshAlignmentOffsets(st, quiet);  // the linked offsets followed the drag; put them back with it
    break;
  }
  case SelectedEntity::Type::Polyline: {
    if (st.entityGripInsertedPolyVertex >= 0 && idx >= 0 &&
        static_cast<size_t>(idx) + 1 < st.drawing.userPolylineOffsets.size()) {  // issue #1624: undo Add Vertex
      CadPolylineEraseVertex(st, idx, st.entityGripInsertedPolyVertex - st.drawing.userPolylineOffsets[static_cast<size_t>(idx)]);
      st.entityGripInsertedPolyVertex = -1;
      if (st.entityGripOrigPolyBulgeVi >= 0 &&  // the arc the new vertex split
          static_cast<size_t>(st.entityGripOrigPolyBulgeVi) < st.drawing.userPolylineVertsBulge.size())
        st.drawing.userPolylineVertsBulge[static_cast<size_t>(st.entityGripOrigPolyBulgeVi)] = st.entityGripOrigPolyBulge;
      break;
    }
    if (st.entityGripOrigPolyBulgeVi >= 0) {  // REQ-316 / ADR-047: an arc-segment bulge grip
      if (static_cast<size_t>(st.entityGripOrigPolyBulgeVi) < st.drawing.userPolylineVertsBulge.size())
        st.drawing.userPolylineVertsBulge[static_cast<size_t>(st.entityGripOrigPolyBulgeVi)] = st.entityGripOrigPolyBulge;
      break;
    }
    if (st.entityGripOrigPolylineXIdx < 0)
      return;
    const size_t vIdx = static_cast<size_t>(st.entityGripOrigPolylineXIdx);
    if (vIdx >= st.drawing.vertexCount())
      return;
    st.drawing.vertexComponent(vIdx, CadVertexComponent::X) = st.entityGripOrigPolyVertX;
    st.drawing.vertexComponent(vIdx, CadVertexComponent::Y) = st.entityGripOrigPolyVertY;
    break;
  }
  case SelectedEntity::Type::Arc: {
    if (idx < 0 || static_cast<size_t>(idx) >= st.drawing.userArcs.size())
      return;
    CadArc& a = st.drawing.userArcs[static_cast<size_t>(idx)];
    a.cx = st.entityGripOrigCx;
    a.cy = st.entityGripOrigCy;
    a.r = st.entityGripOrigR;
    a.startRad = st.entityGripOrigStartRad;
    a.sweepRad = st.entityGripOrigSweepRad;
    break;
  }
  case SelectedEntity::Type::Ellipse: {
    if (idx < 0 || static_cast<size_t>(idx) >= st.drawing.userEllipses.size())
      return;
    CadEllipse& el = st.drawing.userEllipses[static_cast<size_t>(idx)];
    el.cx = st.entityGripOrigEllCx;
    el.cy = st.entityGripOrigEllCy;
    el.majVx = st.entityGripOrigEllMajVx;
    el.majVy = st.entityGripOrigEllMajVy;
    el.ratio = st.entityGripOrigEllRatio;
    break;
  }
  case SelectedEntity::Type::BlockRef: {
    if (idx < 0 || static_cast<size_t>(idx) >= st.drawing.cadBlockRefs.size())
      return;
    CadBlockRef& r = st.drawing.cadBlockRefs[static_cast<size_t>(idx)];
    CadBlockParamSet(&r, "DistNeg", st.entityGripOrigX0);
    CadBlockParamSet(&r, "DistPos", st.entityGripOrigY0);
    CadBlockParamSet(&r, "SheetOff", st.entityGripOrigX1);
    CadBlockParamSet(&r, "NorthOff", st.entityGripOrigY1);
    CadBlockParamSet(&r, "Flip", st.entityGripOrigR);
    r.xf.x = st.entityGripOrigCx;
    r.xf.y = st.entityGripOrigCy;
    break;
  }
  default:
    break;
  }
}

/// Closest CAD entity within tolerance (later draw order wins on tie). False if none.
/// \param outDistSq Optional: pass null when only the entity matters, not how near the pick was.
/// \param pickRay When non-null AND valid, entities are measured against this world ray in 3D
///        instead of against \p wx,\p wy in plan (REQ-058). Pass it whenever the camera is
///        orbited: the ray crosses the work plane at one XY and an elevated entity at another, so
///        the plan test would measure to the wrong place. Null (the default) keeps the exact
///        pre-3D behaviour, which is what plan view continues to use.
bool PickClosestCadEntity(const AppCommandState& st, double wx, double wy, double tolWorld, SelectedEntity* out,
                          double* outDistSq, const ray3d::Ray* pickRay = nullptr,
                          std::vector<CadPickCandidate>* allCandidates = nullptr);
/// From a non-empty candidate list, pick the entity nearest the camera (ray mode) or highest Z (plan).
bool PickCadEntityByDepth(const std::vector<CadPickCandidate>& candidates, SelectedEntity* out,
                          const ray3d::Ray* pickRay);
/// The nearest whole SOLID under \p ray, as a `SelectedEntity` of `Type::Solid`. False if none.
///
/// **`PickClosestCadEntity` above cannot answer this and never could**: it returns only `LineSeg`,
/// `Arc`, `Circle`, `Ellipse` and `Polyline`. Every consumer of it — the hover pre-highlight and
/// every click that selects one entity — therefore behaved as though solids were not there, and the
/// only thing that ever put a solid in a selection was `ComputeSelectionFromRect`. So a solid could
/// be selected by dragging a rectangle around it and by nothing else, with no highlight beforehand,
/// in every command and when idle. Reported from the real app twice in one session, as two separate
/// complaints that turned out to be this one gap.
///
/// Built on \ref PickSubObjectAcrossSolids, which already does ray-versus-solid hit testing for the
/// `Ctrl`+click sub-object pick (REQ-318): the geometry was there, only a whole-solid caller was
/// missing. **Which hit names the solid follows the visual style, as in AutoCAD** (D-2026-09-16-b):
/// in 2D Wireframe no face is drawn, so only an edge or a vertex answers — a click inside the
/// outline starts a selection box, and an edge seen through the solid can be clicked. In Hidden and
/// Shaded a visible face answers too. Clicking anywhere on a face in plan view had been taking
/// clicks meant for survey points and selection boxes inside a building pad (code review on #478,
/// finding 4).
///
/// Geometry the live section clip has hidden does not answer (finding 5) — see
/// \ref PickSubObjectAcrossSolids.
///
/// Like the sub-object pick it never tessellates (REQ-318 item 7) — a solid absent from the display
/// cache is simply not picked.
///
/// \p outMiss receives how far the ray passes from the hit: zero on a face, the cursor's distance
/// from the edge or vertex otherwise. \p skipSolids is passed to \ref PickSubObjectAcrossSolids.
[[nodiscard]] bool PickClosestSolidEntity(const AppCommandState& st, const ray3d::Ray& ray, double tolWorld,
                                          SelectedEntity* out, double* outRayT = nullptr,
                                          double* outMiss = nullptr,
                                          const std::vector<int>* skipSolids = nullptr);

/// Which kind of thing \ref ResolveViewportPick found under the cursor (GitHub issue #564 §2).
enum class ViewportPickFamily : std::uint8_t {
  None,
  SurveyPoint,
  Table,
  Annotation,
  Linework,
  Solid,
  FilledRegion,
  PdfUnderlay
};

/// The inputs a viewport hover or click already has, gathered so both ask the SAME question.
struct ViewportPickRequest {
  /// The cursor on the work plane — the plan-view pick point, exactly as before.
  double rawX = 0.0;
  double rawY = 0.0;
  /// The orbited-view ray the linework, text and fill picks measure against (REQ-058); null in plan
  /// view, which keeps every pre-3D XY test byte-identical.
  const ray3d::Ray* orbitRay = nullptr;
  /// The camera ray through the pixel, in every view — what the solid pick and every DEPTH
  /// comparison use.
  ray3d::Ray eyeRay{};
  bool eyeRayValid = false;
  /// Linework tolerance: the hover's tight one or the click's wider one.
  double lineTol = 0.0;
  /// For the text / table tolerance (pixel aperture → world).
  float orthoHalfH = 50.f;
  double viewportHeightPx = 700.0;
  double viewportWidthPx = 0.0;
  double screenX = 0.0, screenY = 0.0;
  bool modelSpace = true;
  /// A survey point is under the cursor: solids yield to it, as they always have.
  bool surveyPointUnderCursor = false;
  /// Solids that neither answer nor hide anything (issue #1796): SUBTRACT's source while it asks
  /// what to subtract. See \ref BooleanPickSkippedSolids.
  const std::vector<int>* skipSolids = nullptr;
};

struct SurveyLabelLeader {
  ray3d::Vec3 label, elbow, tip, arrowLeft, arrowRight;
};

// Returns projected points when given a camera, or plan coordinates for a world-space fence.
std::optional<SurveyLabelLeader> BuildSurveyLabelLeader(
    const AppCommandState& st, const SurveyPoint& point, const CadAnnotation& label,
    double modelUnitsPerPlottedInch, const Camera* camera, double width, double height);

struct ViewportPickResult {
  ViewportPickFamily family = ViewportPickFamily::None;
  SelectedEntity entity{};
  /// For \c Linework: the candidates within tolerance that are VISIBLE (not behind an opaque
  /// solid), for the disambiguation popup. Empty otherwise.
  std::vector<CadPickCandidate> candidates;
  /// For \c SurveyPoint: the winning index into \c st.drawing.surveyPoints, and all visible
  /// survey points within tolerance (nearest first) for MULTI selection cycling.
  int surveyPointIndex = -1;
  std::vector<int> surveyPointCandidates;
};

/// Finds the closest visible survey point whose drawn marker (custom shape, overlays, or marker
/// block) lies within \p tolWorld of the cursor. Matches \c DrawQtSurveyPoints visibility and
/// marker geometry so hover and click hit-testing agree with what is drawn on screen.
[[nodiscard]] int PickClosestSurveyPoint(const AppCommandState& st, double rawX, double rawY, double tolWorld,
                                         const ray3d::Ray* orbitRay = nullptr, float orthoHalfH = 50.f,
                                         double* outDistSq = nullptr,
                                         std::vector<int>* outCandidates = nullptr,
                                         std::vector<double>* outCandidateDistances = nullptr);

/// What visible thing is under this pixel (GitHub issue #564 §2, D-2026-09-28-e). The ONE resolution
/// the viewport hover and both click paths use, so what pre-highlights is what a click takes.
///
/// Families keep their long-standing precedence — table, text, linework, solid, fill — with one rule
/// added: **nothing behind an opaque solid answers.** In Hidden and Shaded a solid's surface is found
/// along the camera ray and any candidate farther than it (beyond the pick tolerance) is dropped; and
/// where a solid is nearer the eye than the linework under the cursor, the solid wins. In 2D
/// Wireframe a solid is see-through (D-2026-09-16-b, Q1 answered 2026-09-28): only its EDGES answer,
/// by the same nearer-wins rule, and it hides nothing. With no solids in the drawing, every step is
/// the pre-change call with the pre-change arguments.
ViewportPickResult ResolveViewportPick(const AppCommandState& st, const ViewportPickRequest& rq);

/// The CLICK's answer (issue #564 §2): the hover's own question first — \p rq with the hover's
/// \p hoverLineTol — and only when that finds nothing, \p rq as given (the click's wider linework
/// tolerance). So whatever pre-highlighted is exactly what the click takes, while a click that lands
/// just outside the aperture keeps the forgiving radius it always had. With only linework under the
/// cursor this is the pre-change answer: the nearest entity inside the tight radius is also the
/// nearest inside the wide one. A linework answer carries the WIDE query's visible candidates, as
/// the disambiguation popup always has.
ViewportPickResult ResolveViewportClickPick(const AppCommandState& st, const ViewportPickRequest& rq,
                                            double hoverLineTol);

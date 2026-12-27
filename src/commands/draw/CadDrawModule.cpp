// ADR-0012 / Issue #1578 (Track B Batch 2): Step-engine command modules for the
// Draw, Annotation, Inquiry, and DrawInquiry command families.

#include "CadCommandsInternal.hpp"
#include "draw/CadDrawInternal.hpp"
#include "annotation/CadAnnotationInternal.hpp"
#include "inquiry/CadInquiryInternal.hpp"
#include "input/CadInputInternal.hpp"
#include "engine/CommandRegistry.hpp"
#include "engine/StepEngine.hpp"
#include "CadCoordinateFrame.hpp"

#include <GoSurvey/Core/StringUtil.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

bool SubmitLineVertex(AppCommandState& st, double x, double y, std::vector<std::string>& log);
bool SubmitPolylineVertex(AppCommandState& st, double x, double y, std::vector<std::string>& log);
void CommitRectangle(AppCommandState& st, double x1, double y1, double z, double x2, double y2,
                     std::vector<std::string>& log);
void CommitMleaderLandingAt(AppCommandState& st, double landX, double landY, std::vector<std::string>& log);
void CommitMleaderAddLeaderAt(AppCommandState& st, double tipX, double tipY, std::vector<std::string>& log);
void AbandonJustPlacedMultileader(AppCommandState& st);
void HandlePointCommandText(const std::string& lineIn, AppCommandState& st, std::vector<std::string>& log);
void HandleLeaderCommandText(const std::string& lineIn, AppCommandState& st, std::vector<std::string>& log);
void SubmitLeaderViewportPick(AppCommandState& st, double wx, double wy, std::vector<std::string>& log);
void HandlePeditCommandText(const std::string& lineIn, AppCommandState& st, std::vector<std::string>& log);
void SubmitPeditViewportPick(AppCommandState& st, double wx, double wy, std::vector<std::string>& log);
void HandleMeasureDivideCommandText(const std::string& lineIn, AppCommandState& st, std::vector<std::string>& log);
void SubmitMeasureDivideViewportPick(AppCommandState& st, double wx, double wy, std::vector<std::string>& log);
void HandleAreaCommandText(const std::string& lineIn, AppCommandState& st, std::vector<std::string>& log);
void SubmitAreaViewportPick(AppCommandState& st, double wx, double wy, std::vector<std::string>& log);
void HandleListCommandText(const std::string& lineIn, AppCommandState& st, std::vector<std::string>& log);
void SubmitListViewportPick(AppCommandState& st, double wx, double wy, std::vector<std::string>& log);
void HandleDataExtractCommandText(const std::string& lineIn, AppCommandState& st, std::vector<std::string>& log);
void HandleTableCommandText(const std::string& lineIn, AppCommandState& st, std::vector<std::string>& log);
void SubmitTableViewportPick(AppCommandState& st, double wx, double wy, std::vector<std::string>& log);
void HandlePointTableCommandText(const std::string& lineIn, AppCommandState& st, std::vector<std::string>& log);
void SubmitPointTableViewportPick(AppCommandState& st, double wx, double wy, std::vector<std::string>& log);

namespace stepengine {

namespace {

// A typed distance, kept in double: it is added to a double anchor (ADR-054).
bool ParseDistanceToken(const AppCommandState& st, const std::string& raw, double* out) {
  return CadParseLinear(st, raw, out);
}

bool ParseSingleFloatTokenLocal(const AppCommandState& st, const std::string& raw, double* out) {
  return CadParseLinear(st, raw, out);
}

bool HandleSegmentAnglePreText(AppCommandState& st, SegmentAngleState& ang, bool inNextPt,
                               const std::string& line, std::vector<std::string>& log) {
  if (!inNextPt)
    return false;
  if (ang.pickPhase == SegmentAnglePickPhase::WaitAdjustOrCommit) {
    if (line.empty()) {
      CommitSegmentAnglePickLock(st, log);
      return true;
    }
    const std::string t = StringUtil::trimCopy(line);
    if (!t.empty() && (t[0] == '+' || t[0] == '-')) {
      double dlt = 0.0;
      if (!ParseAngleDegreesInternal(t, &dlt)) {
        log.push_back("Bearing pick — invalid adjustment (decimal/DMS). Blank Enter locks; +/- adds turn.");
        return true;
      }
      ang.pickDraftBearingDeg = NormalizeBearingDegreesCwNorth(ang.pickDraftBearingDeg + dlt);
      CommitSegmentAnglePickLock(st, log);
      return true;
    }
    log.push_back("Bearing pick — blank Enter to lock, or +90 / -45 first (° clockwise from north).");
    return true;
  }
  if (ang.keyboardAwaitBearing) {
    if (line.empty()) {
      ang.keyboardAwaitBearing = false;
      log.push_back("Bearing entry canceled.");
      return true;
    }
    double combined = 0.0;
    if (!ParseBearingCwNorthStringWithOptionalDelta(line, &combined, log))
      return true;
    const double theta = MathAngleRadFromBearingCwNorthDegD(combined);
    ang.lockUx = std::cos(theta);
    ang.lockUy = std::sin(theta);
    ang.lockActive = true;
    ang.pickPhase = SegmentAnglePickPhase::Idle;
    ang.keyboardAwaitBearing = false;
    char bufKb[144];
    std::snprintf(bufKb, sizeof(bufKb),
                  "Bearing lock %.6g° clockwise from north — distance (+/- along ray) or click (A clears).",
                  static_cast<double>(combined));
    log.push_back(bufKb);
    return true;
  }
  return false;
}

bool ApplySegmentAnglePick(AppCommandState& st, SegmentAngleState& ang, double& wx, double& wy,
                           bool inNextPtPhase, std::vector<std::string>& log) {
  if (!inNextPtPhase)
    return false;
  if (ang.keyboardAwaitBearing) {
    log.push_back("Finish bearing entry on the command line (blank Enter cancels) before viewport picks.");
    return true;
  }
  if (ang.pickPhase == SegmentAnglePickPhase::WaitP1) {
    ang.pickRefX1 = wx;
    ang.pickRefY1 = wy;
    ang.pickPhase = SegmentAnglePickPhase::WaitP2;
    log.push_back("Bearing pick — second reference point:");
    return true;
  }
  if (ang.pickPhase == SegmentAnglePickPhase::WaitP2) {
    const double dx = wx - ang.pickRefX1;
    const double dy = wy - ang.pickRefY1;
    if (std::hypot(dx, dy) < 1e-8) {
      log.push_back("Bearing pick — points coincide; pick again.");
    } else {
      ang.pickDraftBearingDeg = BearingCwNorthDegFromMathAngleRadD(std::atan2(dy, dx));
      ang.pickPhase = SegmentAnglePickPhase::WaitAdjustOrCommit;
      log.push_back("Bearing from picks — Enter locks as-is; type +90 / -45 (° CW from N) to adjust and lock (one line).");
    }
    return true;
  }
  if (ang.pickPhase == SegmentAnglePickPhase::WaitAdjustOrCommit) {
    log.push_back("Bearing pick — press Enter to lock (or type +90 / -45); viewport click ignored in this step.");
    return true;
  }
  // Both stay double end to end: a click (often an object snap onto stored geometry) must commit
  // exactly where it landed, ORTHO or not (ADR-054).
  if (ang.lockActive) {
    ApplySegmentAngleLockToWorldPick(st.anchorX, st.anchorY, ang.lockUx, ang.lockUy, &wx, &wy, false);
  } else {
    ApplyOrthoConstrainFromAnchor(st, st.anchorX, st.anchorY, &wx, &wy, st.orthoMode, st.anchorZ,
                                  st.resolvedPointZ, &st.resolvedPointZ);
    st.resolvedPointZValid = true;
  }
  return false;
}

} // namespace

// ============================================================================
// LINE
// ============================================================================

StepDescriptor LineSession::currentStep(const AppCommandState& st) const {
  StepDynInputSpec dyn;
  const char* prompt = "";
  if (phase == LinePhase::NeedFirstPoint) {
    dyn.pointEntry = true;
    prompt = "LINE: First point — click or X,Y | ESC ends command";
  } else {
    dyn.pointEntry = !(angle.keyboardAwaitBearing || angle.lockActive ||
                       angle.pickPhase != SegmentAnglePickPhase::Idle);
    dyn.haveBase = true;
    dyn.basePoint = ray3d::Vec3{st.anchorX, st.anchorY, st.anchorZ};
    dyn.initialRelativePolar = true;
    dyn.directDistance = st.orthoMode;
    if (angle.keyboardAwaitBearing)
      prompt = "LINE: Type bearing ° CW from N (decimal/DMS) | blank Enter cancels | ESC ends command";
    else if (angle.pickPhase == SegmentAnglePickPhase::WaitP1)
      prompt = "LINE bearing pick: First direction point — click | 2P started | ESC cancels pick";
    else if (angle.pickPhase == SegmentAnglePickPhase::WaitP2)
      prompt = "LINE bearing pick: Second point — direction | ESC cancels pick";
    else if (angle.pickPhase == SegmentAnglePickPhase::WaitAdjustOrCommit)
      prompt = "LINE bearing pick: Enter locks | +90/-45 adjust+lock | ESC cancels pick";
    else if (angle.lockActive)
      prompt = "LINE (bearing lock): distance ± along ray | click on line | X,Y | @dx,dy | [A] clears";
    else
      prompt = "Next: click; X, Y; @dx,dy; [A]zimuth, [2P];";
  }
  return StepDescriptor::Point(prompt, dyn, BlankEnterPolicy::Custom);
}

/// A distance typed along a bearing or an ortho axis is a level one: 100 ft from a point at elevation 10 ends at
/// elevation 10, not on the work plane (issue #1908).
static void StayLevelWithAnchor(AppCommandState& st) {
  if (!CadWorkPlaneIsWorldXy(st)) return;
  st.resolvedPointZ = st.anchorZ;
  st.resolvedPointZValid = st.resolvedPointZTyped = true;
  st.viewportSnapPickValid = false;
}

StepSubmitResult LineSession::onText(AppCommandState& st, const std::string& trimmedLine,
                                     std::vector<std::string>& log) {
  const bool allowRel = (phase == LinePhase::NeedNextPoint);
  if (HandleSegmentAnglePreText(st, angle, allowRel, trimmedLine, log))
    return StepSubmitResult::Handled;

  if (allowRel && TryParseSegmentAngleLockCommand(st, trimmedLine, log))
    return StepSubmitResult::Handled;

  double px = 0.0, py = 0.0;
  if (ParseStoragePoint(st, trimmedLine, &px, &py, allowRel, st.anchorX, st.anchorY, &st.anchorZ)) {
    SubmitLineVertex(st, px, py, log);
    return StepSubmitResult::Handled;
  }
  if (!st.alignmentStationSnapRejectReason.empty()) {
    log.push_back(st.alignmentStationSnapRejectReason);
    st.alignmentStationSnapRejectReason.clear();
    return StepSubmitResult::Handled;
  }

  if (allowRel && angle.lockActive) {
    double dist = 0.0;
    if (ParseDistanceToken(st, trimmedLine, &dist)) {
      if (std::fabs(dist) < 1e-20)
        log.push_back("LINE — distance must be non-zero.");
      else {
        StayLevelWithAnchor(st);
        SubmitLineVertex(st, st.anchorX + angle.lockUx * dist, st.anchorY + angle.lockUy * dist, log);
      }
      return StepSubmitResult::Handled;
    }
  }

  if (allowRel && st.orthoMode) {
    double dist = 0.0;
    if (ParseDistanceToken(st, trimmedLine, &dist)) {
      if (std::fabs(dist) < 1e-20) {
        log.push_back("Ortho distance must be non-zero.");
      } else if (OrthoUsesFlatWorldAxes(st)) {
        double ux = 0.0, uy = 0.0;
        if (!OrthoUnitTowardUiCursorFromAnchor(st, &ux, &uy))
          log.push_back("Ortho distance needs cursor direction — move crosshair away from anchor, then enter distance.");
        else {
          StayLevelWithAnchor(st);
          SubmitLineVertex(st, st.anchorX + ux * dist, st.anchorY + uy * dist, log);
        }
      } else {
        if (!OrthoUcsDirectDistancePoint(st, dist, &px, &py))
          log.push_back("Ortho distance needs cursor direction — move crosshair away from anchor, then enter distance.");
        else
          SubmitLineVertex(st, px, py, log);
      }
      return StepSubmitResult::Handled;
    }
  }

  ReportUnparsedInput(
      st, trimmedLine,
      std::string("Could not parse point. Use X,Y or X Y") +
          (allowRel ? "; @dx,dy; A / 2P (two picks); A 45 +90; ortho distance toward cursor." : "."),
      log, log.size());
  return StepSubmitResult::Handled;
}

StepSubmitResult LineSession::onBlankEnter(AppCommandState& st, std::vector<std::string>& log) {
  const bool nextPt = (phase == LinePhase::NeedNextPoint);
  if (HandleSegmentAnglePreText(st, angle, nextPt, "", log))
    return StepSubmitResult::Handled;
  if (nextPt) {
    angle.reset();
    phase = LinePhase::NeedFirstPoint;
    draftSegments = 0;
    log.push_back("LINE — specify first point (click or type X,Y / X Y). ESC to cancel.");
  }
  return StepSubmitResult::Handled;
}

void LineSession::onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                 std::vector<std::string>& log) {
  double wx = pick.localX;
  double wy = pick.localY;
  const bool nextPt = (phase == LinePhase::NeedNextPoint);
  if (!ApplySegmentAnglePick(st, angle, wx, wy, nextPt, log))
    SubmitLineVertex(st, wx, wy, log);
}

void LineSession::onCancel(AppCommandState&, std::vector<std::string>& log) {
  log.push_back("LINE canceled.");
}

// ============================================================================
// POLYLINE / 3DPOLY
// ============================================================================

StepDescriptor PolylineSession::currentStep(const AppCommandState& st) const {
  StepDynInputSpec dyn;
  const char* prompt = "";
  if (phase == PolylinePhase::NeedFirstPoint) {
    dyn.pointEntry = true;
    prompt = "POLYLINE: First point — click or X,Y | [CLOSE] closes | ESC cancel";
  } else {
    dyn.pointEntry = !(angle.keyboardAwaitBearing || angle.lockActive ||
                       angle.pickPhase != SegmentAnglePickPhase::Idle);
    dyn.haveBase = true;
    dyn.basePoint = ray3d::Vec3{st.anchorX, st.anchorY, st.anchorZ};
    dyn.initialRelativePolar = true;
    dyn.directDistance = st.orthoMode;
    if (angle.keyboardAwaitBearing)
      prompt = "POLYLINE: Type bearing ° CW from N | blank Enter cancels | ESC cancel";
    else if (angle.pickPhase == SegmentAnglePickPhase::WaitP1)
      prompt = "POLYLINE bearing pick: First direction click | ESC cancels pick";
    else if (angle.pickPhase == SegmentAnglePickPhase::WaitP2)
      prompt = "POLYLINE bearing pick: Second point | ESC cancels pick";
    else if (angle.pickPhase == SegmentAnglePickPhase::WaitAdjustOrCommit)
      prompt = "POLYLINE bearing pick: Enter locks | +90/-45 adjust+lock | ESC cancels pick";
    else if (angle.lockActive)
      prompt = "POLYLINE (bearing lock): distance ± | click on ray | X,Y | [A] clears | [CLOSE] / [END]";
    else
      prompt = "POLYLINE: Next — click | X,Y | @dx,dy | [A]/[2P] | [CLOSE] / [END] | ESC";
  }
  return StepDescriptor::Point(prompt, dyn, BlankEnterPolicy::Custom);
}

StepSubmitResult PolylineSession::onText(AppCommandState& st, const std::string& trimmedLine,
                                         std::vector<std::string>& log) {
  const bool allowRel = (phase == PolylinePhase::NeedNextPoint);
  if (HandleSegmentAnglePreText(st, angle, allowRel, trimmedLine, log))
    return StepSubmitResult::Handled;

  const std::string low = StringUtil::toLowerAsciiCopy(trimmedLine);

  std::string pointText = trimmedLine;
  if (draft3d) {
    const size_t c1 = trimmedLine.find(',');
    const size_t c2 = (c1 == std::string::npos) ? std::string::npos : trimmedLine.find(',', c1 + 1);
    if (c2 != std::string::npos) {
      if (trimmedLine.find(',', c2 + 1) != std::string::npos) {
        log.push_back("3DPOLY — too many coordinates: X,Y,Z or @dx,dy,dz.");
        return StepSubmitResult::Handled;
      }
      const std::string zText = StringUtil::trimCopy(trimmedLine.substr(c2 + 1));
      double zv = 0.0;
      if (CadParseLinear(st, zText, &zv)) {
        st.polylineTypedZ = zv;
        st.polylineTypedZRelative = !trimmedLine.empty() && trimmedLine[0] == '@';
        st.polylineTypedZValid = true;
        pointText = trimmedLine.substr(0, c2);
      } else {
        log.push_back("3DPOLY — elevation must be a number: X,Y,Z or @dx,dy,dz.");
        return StepSubmitResult::Handled;
      }
    }
  }

  if (!draft3d) {
    if (low == "arc") {
      arcMode = true;
      log.push_back("POLYLINE — arc mode. Next segment is a circular arc (LINE to switch back).");
      return StepSubmitResult::Handled;
    }
    if (low == "line") {
      arcMode = false;
      arcRadius = 0.0;
      arcAngleValid = false;
      log.push_back("POLYLINE — line mode.");
      return StepSubmitResult::Handled;
    }
    if (arcMode && (low.rfind("radius", 0) == 0 || low.rfind("rad ", 0) == 0 ||
                    (low.size() > 1 && low[0] == 'r' &&
                     (std::isdigit(static_cast<unsigned char>(low[1])) || low[1] == '-' || low[1] == '.')))) {
      const size_t sp = low.find_first_of(" 0123456789-.");
      double rv = 0.0;
      if (sp != std::string::npos && ParseSingleFloatTokenLocal(st, StringUtil::trimCopy(trimmedLine.substr(sp)), &rv) &&
          rv > 1e-9) {
        arcRadius = rv;
        arcAngleValid = false;
        log.push_back("POLYLINE arc — radius set; pick the arc end point.");
      } else {
        log.push_back("POLYLINE arc — RADIUS <value>.");
      }
      return StepSubmitResult::Handled;
    }
    if (arcMode && (low.rfind("cangle", 0) == 0 || low.rfind("ca ", 0) == 0)) {
      const size_t sp = low.find_first_of(" 0123456789-.");
      double av = 0.0;
      if (sp != std::string::npos && ParseSingleFloatTokenLocal(st, StringUtil::trimCopy(trimmedLine.substr(sp)), &av) &&
          std::fabs(av) > 1e-6) {
        arcAngleDeg = av;
        arcAngleValid = true;
        arcRadius = 0.0;
        log.push_back("POLYLINE arc — included angle set; pick the arc end point.");
      } else {
        log.push_back("POLYLINE arc — CANGLE <degrees>.");
      }
      return StepSubmitResult::Handled;
    }
  }

  if (low == "undo" || low == "u") {
    if (phase != PolylinePhase::NeedNextPoint || draftVerts.size() < 6) {
      log.push_back("POLYLINE — nothing to undo.");
      return StepSubmitResult::Handled;
    }
    draftVerts.resize(draftVerts.size() - 3);
    if (!draftBulge.empty())
      draftBulge.pop_back();
    if (!draftBulge.empty())
      draftBulge.back() = 0.0;
    if (draftSegments > 0)
      --draftSegments;
    const size_t n = draftVerts.size();
    st.anchorX = draftVerts[n - 3];
    st.anchorY = draftVerts[n - 2];
    st.anchorZ = draftVerts[n - 1];
    log.push_back("POLYLINE — last vertex removed.");
    return StepSubmitResult::Handled;
  }

  if (low == "close" || low == "cl" || low == "c") {
    CancelSegmentAnglePick(st, nullptr);
    if (phase != PolylinePhase::NeedNextPoint || draftSegments == 0) {
      log.push_back("POLYLINE CLOSE — need at least one segment after the start point.");
      return StepSubmitResult::Handled;
    }
    if (arcMode && !draftBulge.empty())
      draftBulge.back() = CadPolylineDraftBulgeForNextPoint(st, firstX, firstY);
    CommitPolylineDraft(st, true, log);
    return st.active == CadCommandKind::None ? StepSubmitResult::Finished : StepSubmitResult::Handled;
  }

  if (low == "end") {
    CancelSegmentAnglePick(st, nullptr);
    if (phase != PolylinePhase::NeedNextPoint || draftSegments == 0) {
      log.push_back("POLYLINE END — need at least one segment after the start point.");
      return StepSubmitResult::Handled;
    }
    CommitPolylineDraft(st, false, log);
    return st.active == CadCommandKind::None ? StepSubmitResult::Finished : StepSubmitResult::Handled;
  }

  if (allowRel && TryParseSegmentAngleLockCommand(st, trimmedLine, log))
    return StepSubmitResult::Handled;

  double px = 0.0, py = 0.0;
  if (ParseStoragePoint(st, pointText, &px, &py, allowRel, st.anchorX, st.anchorY, &st.anchorZ)) {
    SubmitPolylineVertex(st, px, py, log);
    return st.active == CadCommandKind::None ? StepSubmitResult::Finished : StepSubmitResult::Handled;
  }

  if (allowRel && angle.lockActive) {
    double dist = 0.0;
    if (ParseDistanceToken(st, trimmedLine, &dist)) {
      if (std::fabs(dist) < 1e-20)
        log.push_back("POLYLINE — distance must be non-zero.");
      else {
        StayLevelWithAnchor(st);
        SubmitPolylineVertex(st, st.anchorX + angle.lockUx * dist, st.anchorY + angle.lockUy * dist, log);
      }
      return st.active == CadCommandKind::None ? StepSubmitResult::Finished : StepSubmitResult::Handled;
    }
  }

  if (allowRel && st.orthoMode) {
    double dist = 0.0;
    if (ParseDistanceToken(st, trimmedLine, &dist)) {
      if (std::fabs(dist) < 1e-20) {
        log.push_back("Ortho distance must be non-zero.");
      } else if (OrthoUsesFlatWorldAxes(st)) {
        double ux = 0.0, uy = 0.0;
        if (!OrthoUnitTowardUiCursorFromAnchor(st, &ux, &uy))
          log.push_back("Ortho distance needs cursor direction — move crosshair away from anchor, then enter distance.");
        else {
          StayLevelWithAnchor(st);
          SubmitPolylineVertex(st, st.anchorX + ux * dist, st.anchorY + uy * dist, log);
        }
      } else {
        if (!OrthoUcsDirectDistancePoint(st, dist, &px, &py))
          log.push_back("Ortho distance needs cursor direction — move crosshair away from anchor, then enter distance.");
        else
          SubmitPolylineVertex(st, px, py, log);
      }
      return st.active == CadCommandKind::None ? StepSubmitResult::Finished : StepSubmitResult::Handled;
    }
  }

  st.polylineTypedZValid = false;
  log.push_back("POLYLINE — X,Y / @dx,dy / A or 2P bearing / ARC / LINE / UNDO / CLOSE / END / ortho distance.");
  return StepSubmitResult::Handled;
}

StepSubmitResult PolylineSession::onBlankEnter(AppCommandState& st, std::vector<std::string>& log) {
  const bool nextPt = (phase == PolylinePhase::NeedNextPoint);
  if (HandleSegmentAnglePreText(st, angle, nextPt, "", log))
    return StepSubmitResult::Handled;
  if (nextPt) {
    CancelSegmentAnglePick(st, nullptr);
    angle.reset();
    if (draftSegments == 0) {
      log.push_back("POLYLINE END — need at least one segment after the start point.");
      return StepSubmitResult::Handled;
    }
    CommitPolylineDraft(st, /*closed=*/false, log);
    return st.active == CadCommandKind::None ? StepSubmitResult::Finished : StepSubmitResult::Handled;
  }
  return StepSubmitResult::Handled;
}

void PolylineSession::onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                     std::vector<std::string>& log) {
  double wx = pick.localX;
  double wy = pick.localY;
  const bool nextPt = (phase == PolylinePhase::NeedNextPoint);
  // Seen from above, a click on the first point is the first point, whatever its elevation. From an angle, a point
  // straight above it is a different one.
  if (nextPt && draftVerts.size() >= 3 && wx == firstX && wy == firstY &&
      (CadViewIsPlan(st) || std::fabs(CadCommitElevation(st) - draftVerts[2]) <= 1e-4)) {
    if (draftSegments == 0)
      log.push_back("POLYLINE CLOSE — need at least one segment after the start point.");
    else
      CommitPolylineDraft(st, /*closed=*/true, log);
    return;
  }
  if (!ApplySegmentAnglePick(st, angle, wx, wy, nextPt, log))
    SubmitPolylineVertex(st, wx, wy, log);
}

void PolylineSession::onCancel(AppCommandState&, std::vector<std::string>& log) {
  log.push_back("POLYLINE canceled.");
}

void PolylineSession::onReset(AppCommandState& st) {
  st.polylineTypedZValid = false;
  st.polylineTypedZRelative = false;
  st.polylineTypedZ = 0.0;
}

// ============================================================================
// CIRCLE
// ============================================================================

StepDescriptor CircleSession::currentStep(const AppCommandState&) const {
  StepDynInputSpec dyn;
  dyn.pointEntry = (phase == CirclePhase::WaitCenterOrMode || phase == CirclePhase::ThreeP_WaitP1 ||
                    phase == CirclePhase::ThreeP_WaitP2 || phase == CirclePhase::ThreeP_WaitP3);
  const char* prompt = "";
  switch (phase) {
  case CirclePhase::WaitCenterOrMode:
    prompt = "CIRCLE: Click or type center | Type [3P] for three-point circle | ESC cancel";
    break;
  case CirclePhase::WaitRadius:
    prompt = "CIRCLE: Click edge for radius | Type radius | D <value> or D<value> for diameter | ESC cancel";
    break;
  case CirclePhase::ThreeP_WaitP1:
    prompt = "CIRCLE (3P): Point 1 of 3 — click or X,Y | ESC cancel";
    break;
  case CirclePhase::ThreeP_WaitP2:
    prompt = "CIRCLE (3P): Point 2 of 3 — click or X,Y | ESC cancel";
    break;
  case CirclePhase::ThreeP_WaitP3:
    prompt = "CIRCLE (3P): Point 3 of 3 — click or X,Y | ESC cancel";
    break;
  }
  return StepDescriptor::Custom(prompt, StepClickRoute::SnappedPointPick, BlankEnterPolicy::Custom,
                                false, false, dyn);
}

StepSubmitResult CircleSession::onText(AppCommandState& st, const std::string& trimmedLine,
                                       std::vector<std::string>& log) {
  return HandleCircleTextInput(trimmedLine, st, log) ? StepSubmitResult::Handled : StepSubmitResult::Unparsed;
}

StepSubmitResult CircleSession::onBlankEnter(AppCommandState&, std::vector<std::string>&) {
  return StepSubmitResult::Handled;
}

void CircleSession::onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                   std::vector<std::string>& log) {
  const double wx = pick.localX;
  const double wy = pick.localY;
  switch (phase) {
  case CirclePhase::WaitCenterOrMode:
    cx = wx;
    cy = wy;
    cz = CadCommitElevation(st);
    phase = CirclePhase::WaitRadius;
    log.push_back("Center set — specify radius (click near edge), type radius, or D + diameter.");
    break;
  case CirclePhase::WaitRadius:
    CommitCircleFromRimPick(st, cx, cy, cz, wx, wy, CadCommitElevation(st), log);
    break;
  case CirclePhase::ThreeP_WaitP1:
    c3p1x = wx;
    c3p1y = wy;
    c3p1z = CadCommitElevation(st);
    phase = CirclePhase::ThreeP_WaitP2;
    log.push_back("Second point of circle:");
    break;
  case CirclePhase::ThreeP_WaitP2:
    c3p2x = wx;
    c3p2y = wy;
    c3p2z = CadCommitElevation(st);
    phase = CirclePhase::ThreeP_WaitP3;
    log.push_back("Third point of circle:");
    break;
  case CirclePhase::ThreeP_WaitP3:
    if (!CommitCircleThreePoints(st, c3p1x, c3p1y, c3p1z, c3p2x, c3p2y, c3p2z, wx, wy,
                                 CadCommitElevation(st), log))
      log.push_back("Points are collinear — pick a non-collinear third point.");
    break;
  }
}

void CircleSession::onCancel(AppCommandState&, std::vector<std::string>& log) {
  log.push_back("CIRCLE canceled.");
}

// ============================================================================
// ARC
// ============================================================================

StepDescriptor ArcSession::currentStep(const AppCommandState&) const {
  const char* prompt = "";
  switch (phase) {
  case ArcPhase::WaitStart: prompt = "ARC: Start point | ESC cancel"; break;
  case ArcPhase::WaitMid:   prompt = "ARC: Point on arc | ESC cancel"; break;
  case ArcPhase::WaitEnd:   prompt = "ARC: End point | ESC cancel"; break;
  }
  StepDynInputSpec dyn;
  dyn.pointEntry = true;
  return StepDescriptor::Point(prompt, dyn, BlankEnterPolicy::Custom);
}

StepSubmitResult ArcSession::onText(AppCommandState& st, const std::string& trimmedLine,
                                    std::vector<std::string>& log) {
  double px = 0.0, py = 0.0;
  if (ParseStoragePoint(st, trimmedLine, &px, &py, false, 0.0, 0.0)) {
    StepPickInput p;
    p.localX = px;
    p.localY = py;
    onViewportPick(st, p, log);
    return StepSubmitResult::Handled;
  }
  return StepSubmitResult::Unparsed;
}

StepSubmitResult ArcSession::onBlankEnter(AppCommandState&, std::vector<std::string>&) {
  return StepSubmitResult::Handled;
}

void ArcSession::onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                std::vector<std::string>& log) {
  const double wx = pick.localX;
  const double wy = pick.localY;
  switch (phase) {
  case ArcPhase::WaitStart:
    ax = wx;
    ay = wy;
    az = CadCommitElevation(st);
    phase = ArcPhase::WaitMid;
    log.push_back("ARC — pick middle point on arc:");
    break;
  case ArcPhase::WaitMid:
    bx = wx;
    by = wy;
    bz = CadCommitElevation(st);
    phase = ArcPhase::WaitEnd;
    log.push_back("ARC — pick end point:");
    break;
  case ArcPhase::WaitEnd:
    CommitArcThreePoints(st, ax, ay, az, bx, by, bz, wx, wy, CadCommitElevation(st), log);
    break;
  }
}

void ArcSession::onCancel(AppCommandState&, std::vector<std::string>& log) {
  log.push_back("ARC canceled.");
}

// ============================================================================
// ELLIPSE
// ============================================================================

StepDescriptor EllipseSession::currentStep(const AppCommandState&) const {
  StepDynInputSpec dyn;
  dyn.pointEntry = (phase == EllipsePhase::WaitCenter || phase == EllipsePhase::WaitMajorEnd);
  const char* prompt = "";
  switch (phase) {
  case EllipsePhase::WaitCenter:   prompt = "ELLIPSE: Center | ESC cancel"; break;
  case EllipsePhase::WaitMajorEnd: prompt = "ELLIPSE: Major axis end | ESC cancel"; break;
  case EllipsePhase::WaitRatio:    prompt = "ELLIPSE: Ratio (0-1] on command line | Enter = 0.5 | ESC cancel"; break;
  }
  return StepDescriptor::Custom(prompt, StepClickRoute::SnappedPointPick, BlankEnterPolicy::Custom,
                                false, false, dyn);
}

StepSubmitResult EllipseSession::onText(AppCommandState& st, const std::string& trimmedLine,
                                        std::vector<std::string>& log) {
  if (phase == EllipsePhase::WaitRatio) {
    double ratio = 0.5;
    if (!trimmedLine.empty() && !ParseSingleFloatTokenLocal(st, trimmedLine, &ratio)) {
      log.push_back("ELLIPSE — enter one number for minor/major ratio (0-1], or blank for 0.5.");
      return StepSubmitResult::Handled;
    }
    FinishEllipseFromRatio(st, ratio, log);
    return st.active == CadCommandKind::None ? StepSubmitResult::Finished : StepSubmitResult::Handled;
  }
  double px = 0.0, py = 0.0;
  if (ParseStoragePoint(st, trimmedLine, &px, &py, false, 0.0, 0.0)) {
    StepPickInput p;
    p.localX = px;
    p.localY = py;
    onViewportPick(st, p, log);
    return StepSubmitResult::Handled;
  }
  return StepSubmitResult::Unparsed;
}

StepSubmitResult EllipseSession::onBlankEnter(AppCommandState& st, std::vector<std::string>& log) {
  if (phase == EllipsePhase::WaitRatio) {
    FinishEllipseFromRatio(st, 0.5, log);
    return st.active == CadCommandKind::None ? StepSubmitResult::Finished : StepSubmitResult::Handled;
  }
  return StepSubmitResult::Handled;
}

void EllipseSession::onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                    std::vector<std::string>& log) {
  const double wx = pick.localX;
  const double wy = pick.localY;
  switch (phase) {
  case EllipsePhase::WaitCenter:
    cx = wx;
    cy = wy;
    cz = CadCommitElevation(st);
    phase = EllipsePhase::WaitMajorEnd;
    log.push_back("ELLIPSE — major axis endpoint:");
    break;
  case EllipsePhase::WaitMajorEnd:
    majEx = wx;
    majEy = wy;
    majEz = CadCommitElevation(st);
    phase = EllipsePhase::WaitRatio;
    log.push_back("ELLIPSE — type minor/major ratio (0-1], or Enter for 0.5:");
    break;
  case EllipsePhase::WaitRatio:
    log.push_back("ELLIPSE — type ratio on command line (middle mouse pick ignored here).");
    break;
  }
}

void EllipseSession::onCancel(AppCommandState&, std::vector<std::string>& log) {
  log.push_back("ELLIPSE canceled.");
}

// ============================================================================
// RECT
// ============================================================================

StepDescriptor RectSession::currentStep(const AppCommandState& st) const {
  StepDynInputSpec dyn;
  dyn.pointEntry = true;
  if (phase == RectPhase::WaitSecondCorner) {
    dyn.haveBase = true;
    dyn.basePoint = ray3d::Vec3{x1, y1, z1};
    // The boxes promise the rectangle's own sides, so they open on Length / Width only where the typed
    // frame's axes are the ones CadRectCorners draws along.
    dyn.initialDimensions =
        CadUcsIsWorld(st) || (CadWorkPlaneIsWorldXy(st) && ActivePaperGeometryTarget(st) == nullptr);
  }
  const char* prompt = (phase == RectPhase::WaitFirstCorner)
                           ? "RECT: First corner — click or X,Y | ESC cancel"
                       : dyn.initialDimensions
                           ? "RECT: Opposite corner — click, or type Length, Tab, Width, Enter | X,Y | @dx,dy | ESC cancel"
                           : "RECT: Opposite corner — click or X,Y / @dx,dy | ESC cancel";
  return StepDescriptor::Point(prompt, dyn, BlankEnterPolicy::Custom);
}

StepSubmitResult RectSession::onText(AppCommandState& st, const std::string& trimmedLine,
                                     std::vector<std::string>& log) {
  const bool second = (phase == RectPhase::WaitSecondCorner);
  double px = 0.0, py = 0.0;
  if (ParseStoragePoint(st, trimmedLine, &px, &py, second, x1, y1)) {
    if (second) {
      CommitRectangle(st, x1, y1, z1, px, py, log);
    } else {
      x1 = px;
      y1 = py;
      z1 = CadWorkPlaneElevation(st);
      st.anchorX = px;
      st.anchorY = py;
      phase = RectPhase::WaitSecondCorner;
      log.push_back("RECT — pick the opposite corner (or type X,Y / @dx,dy):");
    }
    return StepSubmitResult::Handled;
  }
  log.push_back(std::string("RECT — could not parse point. Use X,Y") +
                (second ? " or @dx,dy for an exact width x height." : "."));
  return StepSubmitResult::Handled;
}

StepSubmitResult RectSession::onBlankEnter(AppCommandState&, std::vector<std::string>&) {
  return StepSubmitResult::Handled;
}

void RectSession::onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                 std::vector<std::string>& log) {
  const double wx = pick.localX;
  const double wy = pick.localY;
  if (phase == RectPhase::WaitFirstCorner) {
    x1 = wx;
    y1 = wy;
    z1 = CadCommitElevation(st);
    phase = RectPhase::WaitSecondCorner;
    st.anchorX = wx;
    st.anchorY = wy;
    log.push_back("RECT — pick the opposite corner (or type X,Y / @dx,dy):");
  } else {
    CommitRectangle(st, x1, y1, z1, wx, wy, log);
  }
}

void RectSession::onCancel(AppCommandState&, std::vector<std::string>& log) {
  log.push_back("RECT canceled.");
}

// ============================================================================
// SPLINE
// ============================================================================

StepDescriptor SplineSession::currentStep(const AppCommandState&) const {
  char buf[160];
  std::snprintf(buf, sizeof(buf),
                "SPLINE: %zu points — click or type X,Y | CV / Fit | Close / End / Undo | ESC cancel",
                draftPoints.size());
  StepDynInputSpec dyn;
  dyn.pointEntry = false;
  return StepDescriptor::Custom(buf, StepClickRoute::SnappedPointPick, BlankEnterPolicy::Custom,
                                false, false, dyn);
}

StepSubmitResult SplineSession::onText(AppCommandState& st, const std::string& trimmedLine,
                                       std::vector<std::string>& log) {
  (void)HandleSplineTextInput(trimmedLine, st, log);
  return st.active == CadCommandKind::None ? StepSubmitResult::Finished : StepSubmitResult::Handled;
}

StepSubmitResult SplineSession::onBlankEnter(AppCommandState& st, std::vector<std::string>& log) {
  (void)HandleSplineTextInput("", st, log);
  return st.active == CadCommandKind::None ? StepSubmitResult::Finished : StepSubmitResult::Handled;
}

void SplineSession::onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                   std::vector<std::string>& log) {
  draftPoints.push_back({pick.localX, pick.localY, CadCommitElevation(st)});
  log.push_back("SPLINE — point added. Pick next point, or type Close / End / Undo:");
}

void SplineSession::onCancel(AppCommandState&, std::vector<std::string>& log) {
  log.push_back("SPLINE canceled — nothing was added.");
}

// ============================================================================
// HATCH
// ============================================================================

StepDescriptor HatchSession::currentStep(const AppCommandState&) const {
  return StepDescriptor::Custom("HATCH: Pick an internal point inside a closed area | ENTER or ESC to end",
                                StepClickRoute::HatchPick, BlankEnterPolicy::Custom);
}

StepSubmitResult HatchSession::onText(AppCommandState&, const std::string&, std::vector<std::string>&) {
  return StepSubmitResult::Unparsed;
}

StepSubmitResult HatchSession::onBlankEnter(AppCommandState& st, std::vector<std::string>&) {
  EndSession(st);
  return StepSubmitResult::Handled;
}

void HatchSession::onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                  std::vector<std::string>& log) {
  CadFilledRegion region;
  if (CadHatchTraceAt(st, pick.localX, pick.localY, &region) && CadHatchCommitRegion(st, std::move(region), log)) {
    EndSession(st);
  } else {
    log.push_back("HATCH — no closed boundary found there; click inside a closed area (Esc to cancel).");
  }
}

void HatchSession::onCancel(AppCommandState&, std::vector<std::string>&) {}

// ============================================================================
// TEXT
// ============================================================================

StepDescriptor TextSession::currentStep(const AppCommandState&) const {
  StepDynInputSpec dyn;
  dyn.pointEntry = (phase == TextCmdPhase::WaitInsertion);
  const char* prompt = "";
  switch (phase) {
  case TextCmdPhase::WaitInsertion: prompt = "TEXT: Insertion — click or X,Y | ESC cancel"; break;
  case TextCmdPhase::WaitHeight:    prompt = "TEXT: Height — Enter for plot-scale default | ESC cancel"; break;
  case TextCmdPhase::WaitRotation:  prompt = "TEXT: Rotation ° CW from north — decimal/DMS or Enter=0 | ESC cancel"; break;
  case TextCmdPhase::WaitString:    prompt = "TEXT: Enter content | ESC cancel"; break;
  }
  return StepDescriptor::Custom(prompt, StepClickRoute::SnappedPointPick, BlankEnterPolicy::Custom,
                                false, false, dyn);
}

static StepSubmitResult HandleTextSessionInput(TextSession& sess, AppCommandState& st,
                                               const std::string& line, std::vector<std::string>& log) {
  if (sess.phase == TextCmdPhase::WaitInsertion) {
    double px = 0.0, py = 0.0;
    if (!ParseStoragePoint(st, line, &px, &py, false, 0.0, 0.0)) {
      log.push_back("TEXT — type insertion X,Y or click in viewport.");
      return StepSubmitResult::Handled;
    }
    sess.insX = px;
    sess.insY = py;
    sess.phase = TextCmdPhase::WaitHeight;
    log.push_back("TEXT height — Enter for plot-scale default:");
    return StepSubmitResult::Handled;
  }
  if (sess.phase == TextCmdPhase::WaitHeight) {
    const bool paperText = ActivePaperGeometryTarget(st) != nullptr;
    const std::string tr = StringUtil::trimCopy(line);
    if (tr.empty())
      sess.heightDraft = paperText ? st.drawing.defaultPlottedTextHeightInches : DefaultAnnotationTextHeightWorld(st);
    else if (!ParseSingleFloatTokenLocal(st, tr, &sess.heightDraft) || !std::isfinite(sess.heightDraft) ||
             sess.heightDraft <= 0.0) {
      log.push_back("TEXT — invalid height.");
      return StepSubmitResult::Handled;
    }
    sess.phase = TextCmdPhase::WaitRotation;
    log.push_back("TEXT rotation ° clockwise from north (decimal/DMS) — Enter for 90 (horizontal):");
    return StepSubmitResult::Handled;
  }
  if (sess.phase == TextCmdPhase::WaitRotation) {
    const std::string tr = StringUtil::trimCopy(line);
    double deg = 90.0;
    if (!tr.empty() && (!ParseAngleDegrees(tr, &deg) || !std::isfinite(deg))) {
      log.push_back("TEXT — could not parse angle.");
      return StepSubmitResult::Handled;
    }
    sess.rotDraft = MathAngleRadFromBearingCwNorthDeg(deg);
    sess.phase = TextCmdPhase::WaitString;
    log.push_back("TEXT — enter content:");
    return StepSubmitResult::Handled;
  }
  // WaitString
  CadAnnotation ann;
  ann.kind = CadAnnotation::Kind::Text;
  ann.insX = sess.insX;
  ann.insY = sess.insY;
  ann.rotationRad = sess.rotDraft;
  ann.text = line;
  if (!ann.text.empty()) {
    const bool paperTarget = ActivePaperGeometryTarget(st) != nullptr;
    const double plottedHeightInches =
        paperTarget ? sess.heightDraft
                    : sess.heightDraft / std::max(st.drawing.modelUnitsPerPlottedInch, 1.e-6f);
    const double insZ = paperTarget ? 0.0 : CadCommitElevation(st);
    ann.plottedHeightInches = plottedHeightInches;
    double rbMnX = 0.0, rbMnY = 0.0, rbMxX = 0.0, rbMxY = 0.0;
    CadAnnotationRoughBounds(ann, st.drawing.modelUnitsPerPlottedInch, &rbMnX, &rbMnY, &rbMxX, &rbMxY);
    if (!std::isfinite(ann.insX) || !std::isfinite(ann.insY) || !std::isfinite(insZ) ||
        !std::isfinite(ann.rotationRad) || !std::isfinite(plottedHeightInches) ||
        plottedHeightInches <= 0.0 || !CadCoord::IsStorablePoint(rbMnX, rbMnY) ||
        !CadCoord::IsStorablePoint(rbMxX, rbMxY)) {
      log.push_back("TEXT rejected - the insertion point, elevation, rotation, or height is not a finite number in the supported range.");
      EndSession(st);
      return StepSubmitResult::Finished;
    }
    PushUndoSnapshot(st, "Text");
    if (PaperLayout* L = ActivePaperGeometryTarget(st)) {
      L->paperTexts.push_back(std::move(ann));
      L->paperTextAttrs.push_back(MakeNewEntityAttrs(st));
    } else {
      ann.insZ = insZ;
      StampActiveTextStyleOnNewText(st, ann);
      st.drawing.cadAnnotations.push_back(std::move(ann));
      st.drawing.cadAnnotationAttrs.push_back(MakeNewEntityAttrs(st));
    }
    BumpCadGpuCache(st);
    log.push_back("TEXT placed.");
  } else {
    log.push_back("TEXT — empty; canceled.");
  }
  EndSession(st);
  return StepSubmitResult::Finished;
}

StepSubmitResult TextSession::onText(AppCommandState& st, const std::string& trimmedLine,
                                     std::vector<std::string>& log) {
  return HandleTextSessionInput(*this, st, trimmedLine, log);
}

StepSubmitResult TextSession::onBlankEnter(AppCommandState& st, std::vector<std::string>& log) {
  if (phase == TextCmdPhase::WaitInsertion)
    return StepSubmitResult::Handled;
  return HandleTextSessionInput(*this, st, "", log);
}

void TextSession::onViewportPick(AppCommandState&, const StepPickInput& pick,
                                 std::vector<std::string>& log) {
  if (phase == TextCmdPhase::WaitInsertion) {
    insX = pick.localX;
    insY = pick.localY;
    phase = TextCmdPhase::WaitHeight;
    log.push_back("TEXT — height (Enter = plot-scale default):");
  } else {
    log.push_back("TEXT — continue on command line (height / rotation / text).");
  }
}

void TextSession::onCancel(AppCommandState&, std::vector<std::string>& log) {
  log.push_back("TEXT canceled.");
}

// ============================================================================
// MTEXT
// ============================================================================

StepDescriptor MtextSession::currentStep(const AppCommandState&) const {
  StepDynInputSpec dyn;
  dyn.pointEntry = (phase == MtextPhase::WaitCorner1 || phase == MtextPhase::WaitCorner2);
  const char* prompt = "";
  switch (phase) {
  case MtextPhase::WaitCorner1: prompt = "MTEXT: First corner | ESC cancel"; break;
  case MtextPhase::WaitCorner2: prompt = "MTEXT: Opposite corner | ESC cancel"; break;
  case MtextPhase::WaitString:  prompt = "MTEXT: Type in the box — Ctrl+Enter or click outside to place | Esc cancel"; break;
  }
  return StepDescriptor::Custom(prompt, StepClickRoute::SnappedPointPick, BlankEnterPolicy::Custom,
                                false, false, dyn);
}

StepSubmitResult MtextSession::onText(AppCommandState& st, const std::string& trimmedLine,
                                      std::vector<std::string>& log) {
  if (phase == MtextPhase::WaitString) {
    log.push_back("MTEXT — type in the box over the drawing; Ctrl+Enter or a click outside places it.");
    return StepSubmitResult::Handled;
  }
  double px = 0.0, py = 0.0;
  if (ParseStoragePoint(st, trimmedLine, &px, &py, false, 0.0, 0.0)) {
    StepPickInput p;
    p.localX = px;
    p.localY = py;
    onViewportPick(st, p, log);
    return StepSubmitResult::Handled;
  }
  return StepSubmitResult::Unparsed;
}

StepSubmitResult MtextSession::onBlankEnter(AppCommandState&, std::vector<std::string>&) {
  return StepSubmitResult::Handled;
}

void MtextSession::onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                  std::vector<std::string>& log) {
  const double wx = pick.localX;
  const double wy = pick.localY;
  switch (phase) {
  case MtextPhase::WaitCorner1:
    x1 = wx;
    y1 = wy;
    phase = MtextPhase::WaitCorner2;
    log.push_back("MTEXT — opposite corner:");
    break;
  case MtextPhase::WaitCorner2:
    x2 = wx;
    y2 = wy;
    phase = MtextPhase::WaitString;
    OpenMtextRichEditorForPlacement(st, &log);
    break;
  case MtextPhase::WaitString:
    break;
  }
}

void MtextSession::onCancel(AppCommandState& st, std::vector<std::string>& log) {
  CloseMtextRichEditorUi(st);
  log.push_back("MTEXT canceled.");
}

void MtextSession::onReset(AppCommandState& st) {
  CloseMtextRichEditorUi(st);
}

// ============================================================================
// MLEADER & MLEADERADDLEADER
// ============================================================================

StepDescriptor MleaderSession::currentStep(const AppCommandState&) const {
  const char* prompt = "";
  switch (phase) {
  case MleaderPhase::WaitArrowTip: prompt = "MLEADER: Arrowhead location | ESC cancel"; break;
  case MleaderPhase::WaitLanding:  prompt = "MLEADER: Landing location (text side) | ESC cancel"; break;
  case MleaderPhase::WaitLabel:    prompt = "MLEADER: Type the label — Ctrl+Enter or click outside to place | Esc cancel"; break;
  }
  return StepDescriptor::Custom(prompt,
                                phase == MleaderPhase::WaitLabel ? StepClickRoute::Ignore
                                                                 : StepClickRoute::SnappedPointPick,
                                BlankEnterPolicy::Custom);
}

StepSubmitResult MleaderSession::onText(AppCommandState& st, const std::string& trimmedLine,
                                        std::vector<std::string>& log) {
  if (phase == MleaderPhase::WaitLabel)
    return StepSubmitResult::Handled;
  double px = 0.0, py = 0.0;
  if (ParseStoragePoint(st, trimmedLine, &px, &py, false, 0.0, 0.0)) {
    StepPickInput p;
    p.localX = px;
    p.localY = py;
    onViewportPick(st, p, log);
    return StepSubmitResult::Handled;
  }
  return StepSubmitResult::Unparsed;
}

StepSubmitResult MleaderSession::onBlankEnter(AppCommandState&, std::vector<std::string>&) {
  return StepSubmitResult::Handled;
}

void MleaderSession::onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                    std::vector<std::string>& log) {
  const double wx = pick.localX;
  const double wy = pick.localY;
  switch (phase) {
  case MleaderPhase::WaitArrowTip:
    tipX = wx;
    tipY = wy;
    tipZ = CadCommitElevation(st);
    phase = MleaderPhase::WaitLanding;
    log.push_back("MLEADER — specify landing location (text side):");
    break;
  case MleaderPhase::WaitLanding:
    CommitMleaderLandingAt(st, wx, wy, log);
    break;
  case MleaderPhase::WaitLabel:
    break;
  }
}

void MleaderSession::onCancel(AppCommandState& st, std::vector<std::string>& log) {
  if (st.mtextRichEditorMultileaderJustPlaced)
    AbandonJustPlacedMultileader(st);
  CloseMtextRichEditorUi(st);
  log.push_back("MLEADER canceled.");
}

void MleaderSession::onReset(AppCommandState& st) {
  if (st.mtextRichEditorMultileaderIndex >= 0 && st.mtextRichEditorMultileaderJustPlaced)
    AbandonJustPlacedMultileader(st);
  if (st.mtextRichEditorMultileaderIndex >= 0)
    CloseMtextRichEditorUi(st);
}

StepDescriptor MleaderAddLeaderSession::currentStep(const AppCommandState&) const {
  return StepDescriptor::Custom("Add Leader: Arrowhead location | ESC cancel",
                                StepClickRoute::SnappedPointPick, BlankEnterPolicy::Custom);
}

StepSubmitResult MleaderAddLeaderSession::onText(AppCommandState& st, const std::string& trimmedLine,
                                                 std::vector<std::string>& log) {
  double px = 0.0, py = 0.0;
  if (ParseStoragePoint(st, trimmedLine, &px, &py, false, 0.0, 0.0)) {
    CommitMleaderAddLeaderAt(st, px, py, log);
    return StepSubmitResult::Finished;
  }
  return StepSubmitResult::Unparsed;
}

StepSubmitResult MleaderAddLeaderSession::onBlankEnter(AppCommandState&, std::vector<std::string>&) {
  return StepSubmitResult::Handled;
}

void MleaderAddLeaderSession::onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                             std::vector<std::string>& log) {
  CommitMleaderAddLeaderAt(st, pick.localX, pick.localY, log);
}

void MleaderAddLeaderSession::onCancel(AppCommandState&, std::vector<std::string>& log) {
  log.push_back("Add Leader canceled.");
}

// ============================================================================
// DIMALIGNED / DIMLINEAR
// ============================================================================

StepDescriptor DimSession::currentStep(const AppCommandState&) const {
  StepDynInputSpec dyn;
  dyn.pointEntry = true;
  const char* prompt = "";
  switch (phase) {
  case DimPhase::WaitExt1:
    prompt = linear ? "DIMLINEAR: Extension 1 | ESC cancel" : "DIMALIGNED: Extension 1 | ESC cancel";
    break;
  case DimPhase::WaitExt2:
    prompt = linear ? "DIMLINEAR: Extension 2 | ESC cancel" : "DIMALIGNED: Extension 2 | ESC cancel";
    break;
  case DimPhase::WaitDimLinePt:
    if (linear && awaitingRotationAngle) {
      // AutoCAD DIMLINEAR Rotated: a typed angle, not a point (dynamic input must not build "x,y").
      StepDynInputSpec angle;
      angle.pointEntry = false;
      return StepDescriptor::Point("DIMLINEAR: Specify angle of dimension line | ESC", angle,
                                   BlankEnterPolicy::Custom);
    }
    prompt = linear
                 ? "DIMLINEAR: Line — dominant X vs Y from chord mid; [H] / [V] / [R]otated; X,Y | @ from chord mid | ESC"
                 : "DIMALIGNED: Offset — click | X,Y | @ from chord mid | ESC";
    break;
  }
  return StepDescriptor::Point(prompt, dyn, BlankEnterPolicy::Custom);
}

StepSubmitResult DimSession::onText(AppCommandState& st, const std::string& trimmedLine,
                                    std::vector<std::string>& log) {
  const std::string dimLow = StringUtil::toLowerAsciiCopy(trimmedLine);
  if (linear && phase == DimPhase::WaitDimLinePt && awaitingRotationAngle) {
    // AutoCAD DIMLINEAR Rotated: "Specify angle of dimension line".
    double deg = 0.0, rad = 0.0;
    if (!ParseAngleToken(trimmedLine, &deg, &rad)) {
      log.push_back("DIMLINEAR — specify angle of dimension line:");
      return StepSubmitResult::Handled;
    }
    awaitingRotationAngle = false;
    linearRotated = true;
    linearRotationRad = CadDimLinearNormalizedAngle(rad);
    log.push_back("DIMLINEAR — rotated; pick dimension line position.");
    BumpCadGpuCache(st);
    return StepSubmitResult::Handled;
  }
  if (linear && phase == DimPhase::WaitDimLinePt && (dimLow == "h" || dimLow == "v")) {
    CadDimLinearApplyHVHotkey(st, dimLow == "v", log);
    return StepSubmitResult::Handled;
  }
  if (linear && phase == DimPhase::WaitDimLinePt && (dimLow == "r" || dimLow == "rotated")) {
    awaitingRotationAngle = true;
    log.push_back("DIMLINEAR — specify angle of dimension line:");
    return StepSubmitResult::Handled;
  }
  double px = 0.0, py = 0.0;  // double: a typed extension point is a measured point (issue #1668)
  bool allowRel = false;
  double ax = 0.0, ay = 0.0;
  if (phase == DimPhase::WaitExt2) {
    allowRel = true;
    ax = e1x;
    ay = e1y;
  } else if (phase == DimPhase::WaitDimLinePt) {
    allowRel = true;
    ax = 0.5 * (e1x + e2x);
    ay = 0.5 * (e1y + e2y);
  }
  if (!ParseStoragePoint(st, trimmedLine, &px, &py, allowRel, ax, ay)) {
    log.push_back(linear ? "DIMLINEAR — X,Y or @dx,dy from chord mid; H / V locks orientation, R rotates it."
                         : "DIMALIGNED — X,Y or @dx,dy from chord mid.");
    return StepSubmitResult::Handled;
  }
  StepPickInput p;
  p.localX = px;
  p.localY = py;
  onViewportPick(st, p, log);
  return StepSubmitResult::Handled;
}

StepSubmitResult DimSession::onBlankEnter(AppCommandState& st, std::vector<std::string>& log) {
  if (phase == DimPhase::WaitDimLinePt && linear && awaitingRotationAngle) {
    log.push_back("DIMLINEAR — specify angle of dimension line:");
    return StepSubmitResult::Handled;
  }
  if (phase == DimPhase::WaitDimLinePt) {
    double lx = 0.0, ly = 0.0;
    CadCoord::LocalFromWorld(st, static_cast<double>(st.uiCursorWorldX),
                             static_cast<double>(st.uiCursorWorldY), &lx, &ly);
    if (linear)
      CommitDimLinearAt(st, lx, ly, log);
    else
      CommitDimAlignedAt(st, lx, ly, log);
  }
  return StepSubmitResult::Handled;
}

void DimSession::onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                std::vector<std::string>& log) {
  const double wx = pick.localX;
  const double wy = pick.localY;
  switch (phase) {
  case DimPhase::WaitExt1:
    e1x = pick.localX;
    e1y = pick.localY;
    phase = DimPhase::WaitExt2;
    log.push_back(std::string(linear ? "DIMLINEAR" : "DIMALIGNED") + " — second extension point:");
    break;
  case DimPhase::WaitExt2:
    e2x = pick.localX;
    e2y = pick.localY;
    phase = DimPhase::WaitDimLinePt;
    if (linear) {
      linearOrientUserLock = false;
      CadDimLinearUpdateDraftOrientation(st, wx, wy);
      log.push_back("DIMLINEAR — pick dimension line position (horizontal vs vertical follows cursor; H / V to lock, R for Rotated); type X,Y or @dx,dy from chord mid.");
    } else {
      log.push_back("DIMALIGNED — pick dimension line position (offset from measured segment).");
    }
    break;
  case DimPhase::WaitDimLinePt:
    if (linear && awaitingRotationAngle) {
      log.push_back("DIMLINEAR — specify angle of dimension line:");  // the R option waits for its angle
      break;
    }
    if (linear)
      CommitDimLinearAt(st, wx, wy, log);
    else
      CommitDimAlignedAt(st, wx, wy, log);
    break;
  }
}

void DimSession::onCancel(AppCommandState&, std::vector<std::string>& log) {
  log.push_back(linear ? "DIMLINEAR canceled." : "DIMALIGNED canceled.");
}

// ============================================================================
// DIMANGULAR
// ============================================================================

StepDescriptor DimAngularSession::currentStep(const AppCommandState&) const {
  StepDynInputSpec dyn;
  dyn.pointEntry = (phase == DimAngularPhase::WaitVertex || phase == DimAngularPhase::WaitRay1 ||
                    phase == DimAngularPhase::WaitRay2);
  const char* prompt = "";
  switch (phase) {
  case DimAngularPhase::WaitVertex: prompt = "DIMANGULAR: Vertex | X,Y | ESC cancel"; break;
  case DimAngularPhase::WaitRay1:   prompt = "DIMANGULAR: First ray point | X,Y | @ from vertex | ESC"; break;
  case DimAngularPhase::WaitRay2:   prompt = "DIMANGULAR: Second ray point | X,Y | @ from vertex | ESC"; break;
  case DimAngularPhase::WaitArc:    prompt = "DIMANGULAR: Arc radius (bisector) | click | X,Y | @ from vertex | ESC"; break;
  }
  return StepDescriptor::Custom(prompt, StepClickRoute::SnappedPointPick, BlankEnterPolicy::Custom,
                                false, false, dyn);
}

StepSubmitResult DimAngularSession::onText(AppCommandState& st, const std::string& trimmedLine,
                                           std::vector<std::string>& log) {
  double px = 0.0, py = 0.0;  // double: typed vertex and ray points (issue #1668)
  const bool allowRel = (phase != DimAngularPhase::WaitVertex);
  if (!ParseStoragePoint(st, trimmedLine, &px, &py, allowRel, vx, vy)) {
    log.push_back("DIMANGULAR — X,Y or @dx,dy from vertex.");
    return StepSubmitResult::Handled;
  }
  StepPickInput p;
  p.localX = px;
  p.localY = py;
  onViewportPick(st, p, log);
  return StepSubmitResult::Handled;
}

StepSubmitResult DimAngularSession::onBlankEnter(AppCommandState&, std::vector<std::string>&) {
  return StepSubmitResult::Handled;
}

void DimAngularSession::onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                       std::vector<std::string>& log) {
  const double wx = pick.localX;
  const double wy = pick.localY;
  switch (phase) {
  case DimAngularPhase::WaitVertex:
    vx = pick.localX;
    vy = pick.localY;
    phase = DimAngularPhase::WaitRay1;
    log.push_back("DIMANGULAR — first ray point (on first leg):");
    break;
  case DimAngularPhase::WaitRay1:
    e1x = pick.localX;
    e1y = pick.localY;
    phase = DimAngularPhase::WaitRay2;
    log.push_back("DIMANGULAR — second ray point (on second leg):");
    break;
  case DimAngularPhase::WaitRay2:
    e2x = pick.localX;
    e2y = pick.localY;
    phase = DimAngularPhase::WaitArc;
    log.push_back("DIMANGULAR — pick arc / label side (radius along angle bisector); type X,Y or @dx,dy from vertex.");
    break;
  case DimAngularPhase::WaitArc:
    CommitDimAngularAt(st, wx, wy, log);
    break;
  }
}

void DimAngularSession::onCancel(AppCommandState&, std::vector<std::string>& log) {
  log.push_back("DIMANGULAR canceled.");
}

// ============================================================================
// ID / INVERSE / DIST
// ============================================================================

StepDescriptor IdPointSession::currentStep(const AppCommandState&) const {
  StepDynInputSpec dyn;
  dyn.pointEntry = true;
  return StepDescriptor::Point("ID: Pick point (OSNAP when enabled) or type X,Y — logs UCS World | ESC cancel",
                               dyn, BlankEnterPolicy::Custom);
}

StepSubmitResult IdPointSession::onText(AppCommandState& st, const std::string& trimmedLine,
                                        std::vector<std::string>& log) {
  double px = 0.0, py = 0.0;
  if (!ParseStoragePoint(st, trimmedLine, &px, &py, false, 0.0, 0.0)) {
    log.push_back("ID — pick in viewport or type X,Y (model units, UCS World).");
    return StepSubmitResult::Handled;
  }
  CommitIdPointAt(st, px, py, log);
  return StepSubmitResult::Finished;
}

StepSubmitResult IdPointSession::onBlankEnter(AppCommandState&, std::vector<std::string>&) {
  return StepSubmitResult::Handled;
}

void IdPointSession::onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                    std::vector<std::string>& log) {
  CommitIdPointAt(st, pick.localX, pick.localY, log);
}

void IdPointSession::onCancel(AppCommandState&, std::vector<std::string>& log) {
  log.push_back("ID canceled.");
}

StepDescriptor SurveyInverseSession::currentStep(const AppCommandState&) const {
  StepDynInputSpec dyn;
  dyn.pointEntry = true;
  const char* prompt = (phase == SurveyInversePhase::WaitFrom)
                           ? "INVERSE: First point — pick or X,Y (Easting, Northing) | ESC cancel"
                           : "INVERSE: Second point — pick or X,Y / @ from first | ESC cancel";
  return StepDescriptor::Point(prompt, dyn, BlankEnterPolicy::Custom);
}

StepSubmitResult SurveyInverseSession::onText(AppCommandState& st, const std::string& trimmedLine,
                                              std::vector<std::string>& log) {
  double px = 0.0, py = 0.0;
  if (phase == SurveyInversePhase::WaitFrom) {
    if (!ParseStoragePoint(st, trimmedLine, &px, &py, false, 0.0, 0.0)) {
      log.push_back("INVERSE — type X,Y (World) or pick first point in Drawing1.");
      return StepSubmitResult::Handled;
    }
    fromX = px;
    fromY = py;
    phase = SurveyInversePhase::WaitTo;
    log.push_back("INVERSE — second point (X,Y or @dx,dy from first).");
    return StepSubmitResult::Handled;
  }
  if (!ParseStoragePoint(st, trimmedLine, &px, &py, true, fromX, fromY)) {
    log.push_back("INVERSE — type X,Y or @dx,dy from first point.");
    return StepSubmitResult::Handled;
  }
  CommitSurveyInverseSecondPoint(st, px, py, log);
  return st.active == CadCommandKind::None ? StepSubmitResult::Finished : StepSubmitResult::Handled;
}

StepSubmitResult SurveyInverseSession::onBlankEnter(AppCommandState&, std::vector<std::string>&) {
  return StepSubmitResult::Handled;
}

void SurveyInverseSession::onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                          std::vector<std::string>& log) {
  const double wx = pick.localX;
  const double wy = pick.localY;
  if (phase == SurveyInversePhase::WaitFrom) {
    fromX = wx;
    fromY = wy;
    phase = SurveyInversePhase::WaitTo;
    log.push_back("INVERSE — second point (pick or type X,Y; @dx,dy from first):");
    return;
  }
  CommitSurveyInverseSecondPoint(st, wx, wy, log);
}

void SurveyInverseSession::onCancel(AppCommandState&, std::vector<std::string>& log) {
  log.push_back("INVERSE canceled.");
}

StepDescriptor DistSession::currentStep(const AppCommandState&) const {
  StepDynInputSpec dyn;
  dyn.pointEntry = true;
  const char* prompt = (phase == DistPhase::WaitFrom)
                           ? "DIST: First point — pick or X,Y | ESC cancel"
                           : "DIST: Second point — pick or X,Y / @ from first | ESC cancel";
  return StepDescriptor::Point(prompt, dyn, BlankEnterPolicy::Custom);
}

StepSubmitResult DistSession::onText(AppCommandState& st, const std::string& trimmedLine,
                                     std::vector<std::string>& log) {
  double px = 0.0, py = 0.0;
  if (phase == DistPhase::WaitFrom) {
    if (!ParseStoragePoint(st, trimmedLine, &px, &py, false, 0.0, 0.0)) {
      log.push_back("DIST — type X,Y (World) or pick first point in Drawing1.");
      return StepSubmitResult::Handled;
    }
    fromX = px;
    fromY = py;
    fromZ = CadCommitElevation(st);
    phase = DistPhase::WaitTo;
    log.push_back("DIST — second point (X,Y or @dx,dy from first).");
    return StepSubmitResult::Handled;
  }
  if (!ParseStoragePoint(st, trimmedLine, &px, &py, true, fromX, fromY)) {
    log.push_back("DIST — type X,Y or @dx,dy from first point.");
    return StepSubmitResult::Handled;
  }
  CommitDistSecondPoint(st, fromX, fromY, fromZ, px, py, CadCommitElevation(st), log);
  return st.active == CadCommandKind::None ? StepSubmitResult::Finished : StepSubmitResult::Handled;
}

StepSubmitResult DistSession::onBlankEnter(AppCommandState&, std::vector<std::string>&) {
  return StepSubmitResult::Handled;
}

void DistSession::onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                 std::vector<std::string>& log) {
  const double wx = pick.localX;
  const double wy = pick.localY;
  if (phase == DistPhase::WaitFrom) {
    fromX = wx;
    fromY = wy;
    fromZ = CadCommitElevation(st);
    phase = DistPhase::WaitTo;
    log.push_back("DIST — second point (pick or type X,Y; @dx,dy from first):");
    return;
  }
  CommitDistSecondPoint(st, fromX, fromY, fromZ, wx, wy, CadCommitElevation(st), log);
}

void DistSession::onCancel(AppCommandState&, std::vector<std::string>& log) {
  log.push_back("DIST canceled.");
}

// ============================================================================
// DRAWINQUIRY: POINT, LEADER, PEDIT, MEASURE, DIVIDE, AREA, LIST, DATAEXTRACT, TABLE, POINTTABLE
// ============================================================================

StepDescriptor PointSession::currentStep(const AppCommandState&) const {
  return StepDescriptor::Custom("POINT: click or X,Y | Enter ends | ESC cancel",
                                StepClickRoute::SnappedPointPick, BlankEnterPolicy::Custom);
}

StepSubmitResult PointSession::onText(AppCommandState& st, const std::string& trimmedLine,
                                      std::vector<std::string>& log) {
  HandlePointCommandText(trimmedLine, st, log);
  return st.active == CadCommandKind::None ? StepSubmitResult::Finished : StepSubmitResult::Handled;
}

StepSubmitResult PointSession::onBlankEnter(AppCommandState& st, std::vector<std::string>& log) {
  HandlePointCommandText("", st, log);
  return st.active == CadCommandKind::None ? StepSubmitResult::Finished : StepSubmitResult::Handled;
}

void PointSession::onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                  std::vector<std::string>& log) {
  CommitCadPointAt(st, pick.localX, pick.localY, CadCommitElevation(st), log);
}

void PointSession::onCancel(AppCommandState&, std::vector<std::string>& log) {
  log.push_back("POINT canceled.");
}

StepDescriptor LeaderSession::currentStep(const AppCommandState&) const {
  const StepClickRoute route =
      (phase == LeaderPhase::WaitAnnotation || phase == LeaderPhase::WaitFormat)
          ? StepClickRoute::Ignore
          : StepClickRoute::SnappedPointPick;
  return StepDescriptor::Custom("LEADER: next point | Annotation / Format | Enter finishes | ESC cancel",
                                route, BlankEnterPolicy::Custom);
}

StepSubmitResult LeaderSession::onText(AppCommandState& st, const std::string& trimmedLine,
                                       std::vector<std::string>& log) {
  HandleLeaderCommandText(trimmedLine, st, log);
  return st.active == CadCommandKind::None ? StepSubmitResult::Finished : StepSubmitResult::Handled;
}

StepSubmitResult LeaderSession::onBlankEnter(AppCommandState& st, std::vector<std::string>& log) {
  HandleLeaderCommandText("", st, log);
  return st.active == CadCommandKind::None ? StepSubmitResult::Finished : StepSubmitResult::Handled;
}

void LeaderSession::onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                   std::vector<std::string>& log) {
  SubmitLeaderViewportPick(st, pick.localX, pick.localY, log);
}

void LeaderSession::onCancel(AppCommandState&, std::vector<std::string>& log) {
  log.push_back("LEADER canceled — nothing was added.");
}

StepDescriptor PeditSession::currentStep(const AppCommandState&) const {
  StepClickRoute route = StepClickRoute::Ignore;
  if (phase == PeditPhase::WaitObject || phase == PeditPhase::WaitJoin)
    route = StepClickRoute::RawEntityPick;
  else if (phase == PeditPhase::WaitVertexMove || phase == PeditPhase::WaitVertexInsert)
    route = StepClickRoute::SnappedPointPick;
  return StepDescriptor::Custom(
      "PEDIT: pick polyline, or Close/Open/Edit/Fit/Spline/Decurve/Reverse | ESC cancel",
      route, BlankEnterPolicy::Custom);
}

StepSubmitResult PeditSession::onText(AppCommandState& st, const std::string& trimmedLine,
                                      std::vector<std::string>& log) {
  HandlePeditCommandText(trimmedLine, st, log);
  return st.active == CadCommandKind::None ? StepSubmitResult::Finished : StepSubmitResult::Handled;
}

StepSubmitResult PeditSession::onBlankEnter(AppCommandState& st, std::vector<std::string>& log) {
  HandlePeditCommandText("", st, log);
  return st.active == CadCommandKind::None ? StepSubmitResult::Finished : StepSubmitResult::Handled;
}

void PeditSession::onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                  std::vector<std::string>& log) {
  SubmitPeditViewportPick(st, pick.localX, pick.localY, log);
}

void PeditSession::onCancel(AppCommandState&, std::vector<std::string>& log) {
  log.push_back("PEDIT canceled.");
}

StepDescriptor MeasureDivideSession::currentStep(const AppCommandState&) const {
  const char* prompt = divide ? "DIVIDE: pick object, then number of segments | ESC cancel"
                              : "MEASURE: pick object, then length | ESC cancel";
  const StepClickRoute route =
      (phase == MeasurePhase::WaitObject) ? StepClickRoute::RawEntityPick : StepClickRoute::Ignore;
  return StepDescriptor::Custom(prompt, route, BlankEnterPolicy::Custom);
}

StepSubmitResult MeasureDivideSession::onText(AppCommandState& st, const std::string& trimmedLine,
                                              std::vector<std::string>& log) {
  HandleMeasureDivideCommandText(trimmedLine, st, log);
  return st.active == CadCommandKind::None ? StepSubmitResult::Finished : StepSubmitResult::Handled;
}

StepSubmitResult MeasureDivideSession::onBlankEnter(AppCommandState& st, std::vector<std::string>& log) {
  HandleMeasureDivideCommandText("", st, log);
  return st.active == CadCommandKind::None ? StepSubmitResult::Finished : StepSubmitResult::Handled;
}

void MeasureDivideSession::onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                          std::vector<std::string>& log) {
  SubmitMeasureDivideViewportPick(st, pick.localX, pick.localY, log);
}

void MeasureDivideSession::onCancel(AppCommandState&, std::vector<std::string>& log) {
  log.push_back(divide ? "DIVIDE canceled." : "MEASURE canceled.");
}

StepDescriptor AreaSession::currentStep(const AppCommandState&) const {
  const StepClickRoute route =
      (phase == AreaPhase::WaitObject) ? StepClickRoute::RawEntityPick : StepClickRoute::SnappedPointPick;
  return StepDescriptor::Custom("AREA: points | Object | Add | Subtract | Enter reports | ESC cancel",
                                route, BlankEnterPolicy::Custom);
}

StepSubmitResult AreaSession::onText(AppCommandState& st, const std::string& trimmedLine,
                                     std::vector<std::string>& log) {
  HandleAreaCommandText(trimmedLine, st, log);
  return st.active == CadCommandKind::None ? StepSubmitResult::Finished : StepSubmitResult::Handled;
}

StepSubmitResult AreaSession::onBlankEnter(AppCommandState& st, std::vector<std::string>& log) {
  HandleAreaCommandText("", st, log);
  return st.active == CadCommandKind::None ? StepSubmitResult::Finished : StepSubmitResult::Handled;
}

void AreaSession::onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                 std::vector<std::string>& log) {
  SubmitAreaViewportPick(st, pick.localX, pick.localY, log);
}

void AreaSession::onCancel(AppCommandState&, std::vector<std::string>& log) {
  log.push_back("AREA canceled.");
}

StepDescriptor ListSession::currentStep(const AppCommandState&) const {
  return StepDescriptor::Custom("LIST: pick objects | Enter ends | ESC cancel",
                                StepClickRoute::RawEntityPick, BlankEnterPolicy::Custom);
}

StepSubmitResult ListSession::onText(AppCommandState& st, const std::string& trimmedLine,
                                     std::vector<std::string>& log) {
  HandleListCommandText(trimmedLine, st, log);
  return st.active == CadCommandKind::None ? StepSubmitResult::Finished : StepSubmitResult::Handled;
}

StepSubmitResult ListSession::onBlankEnter(AppCommandState& st, std::vector<std::string>& log) {
  HandleListCommandText("", st, log);
  return st.active == CadCommandKind::None ? StepSubmitResult::Finished : StepSubmitResult::Handled;
}

void ListSession::onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                 std::vector<std::string>& log) {
  SubmitListViewportPick(st, pick.localX, pick.localY, log);
}

void ListSession::onCancel(AppCommandState&, std::vector<std::string>& log) {
  log.push_back("LIST canceled.");
}

StepDescriptor DataExtractSession::currentStep(const AppCommandState&) const {
  return StepDescriptor::Custom("", StepClickRoute::Ignore, BlankEnterPolicy::Custom);
}

StepSubmitResult DataExtractSession::onText(AppCommandState& st, const std::string& trimmedLine,
                                            std::vector<std::string>& log) {
  HandleDataExtractCommandText(trimmedLine, st, log);
  return st.active == CadCommandKind::None ? StepSubmitResult::Finished : StepSubmitResult::Handled;
}

StepSubmitResult DataExtractSession::onBlankEnter(AppCommandState& st, std::vector<std::string>& log) {
  HandleDataExtractCommandText("", st, log);
  return st.active == CadCommandKind::None ? StepSubmitResult::Finished : StepSubmitResult::Handled;
}

void DataExtractSession::onViewportPick(AppCommandState&, const StepPickInput&, std::vector<std::string>&) {}

void DataExtractSession::onCancel(AppCommandState&, std::vector<std::string>& log) {
  log.push_back("DATAEXTRACTION canceled.");
}

StepDescriptor TableSession::currentStep(const AppCommandState&) const {
  return StepDescriptor::Custom("", stage == 3 ? StepClickRoute::SnappedPointPick : StepClickRoute::Ignore,
                                BlankEnterPolicy::Custom);
}

StepSubmitResult TableSession::onText(AppCommandState& st, const std::string& trimmedLine,
                                      std::vector<std::string>& log) {
  HandleTableCommandText(trimmedLine, st, log);
  return st.active == CadCommandKind::None ? StepSubmitResult::Finished : StepSubmitResult::Handled;
}

StepSubmitResult TableSession::onBlankEnter(AppCommandState& st, std::vector<std::string>& log) {
  HandleTableCommandText("", st, log);
  return st.active == CadCommandKind::None ? StepSubmitResult::Finished : StepSubmitResult::Handled;
}

void TableSession::onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                  std::vector<std::string>& log) {
  SubmitTableViewportPick(st, pick.localX, pick.localY, log);
}

void TableSession::onCancel(AppCommandState&, std::vector<std::string>& log) {
  log.push_back("TABLE canceled.");
}

StepDescriptor PointTableSession::currentStep(const AppCommandState&) const {
  return StepDescriptor::Custom("", stage == 2 ? StepClickRoute::SnappedPointPick : StepClickRoute::Ignore,
                                BlankEnterPolicy::Custom);
}

StepSubmitResult PointTableSession::onText(AppCommandState& st, const std::string& trimmedLine,
                                           std::vector<std::string>& log) {
  HandlePointTableCommandText(trimmedLine, st, log);
  return st.active == CadCommandKind::None ? StepSubmitResult::Finished : StepSubmitResult::Handled;
}

StepSubmitResult PointTableSession::onBlankEnter(AppCommandState& st, std::vector<std::string>& log) {
  HandlePointTableCommandText("", st, log);
  return st.active == CadCommandKind::None ? StepSubmitResult::Finished : StepSubmitResult::Handled;
}

void PointTableSession::onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                       std::vector<std::string>& log) {
  SubmitPointTableViewportPick(st, pick.localX, pick.localY, log);
}

void PointTableSession::onCancel(AppCommandState&, std::vector<std::string>& log) {
  log.push_back("ADDPOINTTABLE canceled.");
}

// ============================================================================
// Registration
// ============================================================================

void RegisterDrawCommands(CommandRegistry& reg) {
  reg.Add({"line", "l", "Draw line segments", CadCommandKind::Line, true, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             StartLineCommand(st, log);
           }});
  reg.Add({"centermark", "", "Add a center mark to the selected circles and arcs", CadCommandKind::None, false, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             ExecuteCenterMarkFromSelection(st, log);
           }});
  reg.Add({"centerline", "", "Draw a centerline between the two selected lines", CadCommandKind::None, false, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             ExecuteCenterlineFromSelection(st, log);
           }});
  reg.Add({"circle", "c", "Draw a circle", CadCommandKind::Circle, true, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             StartCircleCommand(st, log);
           }});
  reg.Add({"polyline", "pl, pline", "Draw a connected polyline", CadCommandKind::Polyline, true, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             StartPolylineCommand(st, log);
           }});
  reg.Add({"3dpoly", "3dp, 3dpolyline", "Draw a polyline whose vertices each carry their own elevation",
           CadCommandKind::None, false, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             StartPolyline3dCommand(st, log);
           }});
  reg.Add({"rect", "rec, rectang, rectangle", "Draw a rectangle (two opposite corners, or a corner with a length and width)", CadCommandKind::Rect, true, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             StartRectCommand(st, log);
           }});
  reg.Add({"arc", "", "Draw an arc", CadCommandKind::Arc, true, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             StartArcCommand(st, log);
           }});
  reg.Add({"ellipse", "el", "Draw an ellipse", CadCommandKind::Ellipse, true, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             StartEllipseCommand(st, log);
           }});
  reg.Add({"spline", "spl", "Draw a fit-point or control-vertex spline (CV, Close, End, Undo)",
           CadCommandKind::Spline, true, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             StartSplineCommand(st, log);
           }});
  reg.Add({"point", "", "Place CAD point entities (PDMODE / PDSIZE control the marker)", CadCommandKind::Point, true, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             StartPointCommand(st, log);
           }});
  reg.Add({"pdmode", "", "Point display mode: 0 dot, 1 none, 2 plus, 3 X, 4 tick; +32 circle, +64 square",
           CadCommandKind::None, false, true,
           [](AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
             ExecutePdModeCommand(st, args, log);
           }});
  reg.Add({"pdsize", "", "Point display size: 0 = 5% of view, negative = percent, positive = drawing units",
           CadCommandKind::None, false, true,
           [](AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
             ExecutePdSizeCommand(st, args, log);
           }});
  reg.Add({"leader", "le", "Draw a leader: points, then Mtext or None annotation", CadCommandKind::Leader, true, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             StartLeaderCommand(st, log);
           }});
  reg.Add({"mleader", "ml", "Draw a multileader: arrow tip, landing, then label", CadCommandKind::Mleader, true, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             StartMleaderCommand(st, log);
           }});
  reg.Add({"pedit", "pe", "Edit a polyline (Close, Open, Join, Reverse, Edit vertex, Fit, Spline, Decurve)",
           CadCommandKind::Pedit, true, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             StartPeditCommand(st, log);
           }});
  reg.Add({"measure", "me", "Place points at a measured interval along an object", CadCommandKind::Measure, true, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             StartMeasureCommand(st, log);
           }});
  reg.Add({"divide", "div", "Place points that divide an object into equal segments", CadCommandKind::Divide, true, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             StartDivideCommand(st, log);
           }});
  reg.Add({"area", "aa", "Measure the area and perimeter of points or a closed object", CadCommandKind::Area, true, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             StartAreaCommand(st, log);
           }});
  reg.Add({"list", "li", "List type, layer, space and geometry of selected objects", CadCommandKind::List, true, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             StartListCommand(st, log);
           }});
  reg.Add({"dataextraction", "", "Extract selected objects to an Excel or CSV file: type, layer, text, coordinates",
           CadCommandKind::DataExtract, true, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             StartDataExtractCommand(st, log);
           }});
  reg.Add({"table", "", "Insert an empty table: style, columns, rows, then the insertion point",
           CadCommandKind::Table, true, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             StartTableCommand(st, log);
           }});
  reg.Add({"addpointtable", "", "Add a point table of survey points in a point table style (dialog in the editor)",
           CadCommandKind::PointTable, true, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             StartAddPointTableCommand(st, log);
           }});
  reg.Add({"hatch", "h, bhatch", "Fill a closed area (pick an internal point)", CadCommandKind::Hatch, true, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             StartHatchCommand(st, log);
           }});
  reg.Add({"text", "", "Place single-line text", CadCommandKind::Text, true, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             StartTextCommand(st, log);
           }});
  reg.Add({"mtext", "mt", "Place multiline text", CadCommandKind::Mtext, true, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             StartMtextCommand(st, log);
           }});
  reg.Add({"dimaligned", "dal", "Aligned dimension", CadCommandKind::DimAligned, true, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             StartDimAlignedCommand(st, log);
           }});
  reg.Add({"dimlinear", "dli", "Linear dimension", CadCommandKind::DimLinear, true, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             StartDimLinearCommand(st, log);
           }});
  reg.Add({"dimangular", "dan", "Angular dimension", CadCommandKind::DimAngular, true, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             StartDimAngularCommand(st, log);
           }});
  reg.Add({"dimsty", "dimstyle, dsty", "Dimension style editor", CadCommandKind::None, false, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             StartDimStyleCommand(st, log);
           }});
  reg.Add({"tablestyle", "tsty", "Drawing table style manager", CadCommandKind::None, false, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             st.showTableStyleDialog = true;
             log.push_back("TABLESTYLE — table style manager opened.");
           }});
  reg.Add({"msty", "mleaderstyle, mlsty", "Multileader style editor", CadCommandKind::None, false, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             StartMleaderStyleCommand(st, log);
           }});
  reg.Add({"id", "", "Identify point coordinates", CadCommandKind::IdPoint, false, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             StartIdPointCommand(st, log);
           }});
  reg.Add({"inverse", "inv", "Inverse between two points", CadCommandKind::SurveyInverse, false, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             StartSurveyInverseCommand(st, log);
           }});
  reg.Add({"dist", "di", "3D distance between two points: dX, dY, dZ, slope distance", CadCommandKind::Dist, false, true,
           [](AppCommandState& st, const std::string&, std::vector<std::string>& log) {
             StartDistCommand(st, log);
           }});
}

} // namespace stepengine

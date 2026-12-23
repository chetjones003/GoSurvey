#pragma once
// ADR-0012 / Issue #1578 (Track B Batch 2): Active-command sessions for the Draw,
// Annotation, Inquiry, and DrawInquiry command families.

#include "engine/CommandSession.hpp"

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace stepengine {

enum class LinePhase : std::uint8_t { NeedFirstPoint, NeedNextPoint };
enum class PolylinePhase : std::uint8_t { NeedFirstPoint, NeedNextPoint };
enum class SegmentAnglePickPhase : std::uint8_t { Idle, WaitP1, WaitP2, WaitAdjustOrCommit };
enum class CircleStyle : std::uint8_t { CenterRadius, ThreePoint };
enum class CirclePhase : std::uint8_t {
  WaitCenterOrMode,
  WaitRadius,
  ThreeP_WaitP1,
  ThreeP_WaitP2,
  ThreeP_WaitP3,
};
enum class ArcPhase : std::uint8_t { WaitStart, WaitMid, WaitEnd };
enum class EllipsePhase : std::uint8_t { WaitCenter, WaitMajorEnd, WaitRatio };
enum class RectPhase : std::uint8_t { WaitFirstCorner, WaitSecondCorner };
enum class SplineMethod : std::uint8_t { Fit, Control };
enum class TextCmdPhase : std::uint8_t { WaitInsertion, WaitHeight, WaitRotation, WaitString };
enum class MtextPhase : std::uint8_t { WaitCorner1, WaitCorner2, WaitString };
enum class MleaderPhase : std::uint8_t { WaitArrowTip, WaitLanding, WaitLabel };
enum class DimPhase : std::uint8_t { WaitExt1, WaitExt2, WaitDimLinePt };
enum class DimAngularPhase : std::uint8_t { WaitVertex, WaitRay1, WaitRay2, WaitArc };
enum class SurveyInversePhase : std::uint8_t { WaitFrom, WaitTo };
enum class DistPhase : std::uint8_t { WaitFrom, WaitTo };
enum class LeaderAnnotation : std::uint8_t { Mtext, None };
enum class LeaderPathStyle : std::uint8_t { Straight, Spline };
enum class LeaderPhase : std::uint8_t { WaitFirst, WaitNext, WaitAnnotation, WaitFormat };
enum class PeditPhase : std::uint8_t {
  WaitObject,
  WaitOption,
  WaitVertex,
  WaitJoin,
  WaitVertexMove,
  WaitVertexInsert,
};
enum class MeasurePhase : std::uint8_t { WaitObject, WaitValue };
enum class AreaPhase : std::uint8_t { WaitFirst, WaitNext, WaitObject };

/// Shared bearing-lock / 2-point bearing-pick state owned by LineSession and PolylineSession.
struct SegmentAngleState {
  SegmentAnglePickPhase pickPhase = SegmentAnglePickPhase::Idle;
  double pickRefX1 = 0.0;
  double pickRefY1 = 0.0;
  double pickDraftBearingDeg = 0.0;
  bool lockActive = false;
  double lockUx = 1.0;
  double lockUy = 0.0;
  bool keyboardAwaitBearing = false;

  void reset() {
    lockActive = false;
    lockUx = 1.0;
    lockUy = 0.0;
    pickPhase = SegmentAnglePickPhase::Idle;
    keyboardAwaitBearing = false;
  }
};

class LineSession final : public CommandSession {
 public:
  LinePhase phase = LinePhase::NeedFirstPoint;
  std::uint32_t draftSegments = 0;
  SegmentAngleState angle;

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::Line; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

class PolylineSession final : public CommandSession {
 public:
  explicit PolylineSession(bool is3d = false) : draft3d(is3d) {}

  PolylinePhase phase = PolylinePhase::NeedFirstPoint;
  bool draft3d = false;
  double firstX = 0.0;
  double firstY = 0.0;
  std::uint32_t draftSegments = 0;
  std::vector<double> draftVerts;  ///< x,y,z per vertex; double like userPolylineVerts (ADR-054)
  std::vector<double> draftBulge;
  bool arcMode = false;
  double arcRadius = 0.0;
  double arcAngleDeg = 0.0;
  bool arcAngleValid = false;
  SegmentAngleState angle;

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::Polyline; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
  void onReset(AppCommandState& st) override;
};

class CircleSession final : public CommandSession {
 public:
  CircleStyle style = CircleStyle::CenterRadius;
  CirclePhase phase = CirclePhase::WaitCenterOrMode;
  double cx = 0.0, cy = 0.0, cz = 0.0;
  double c3p1x = 0.0, c3p1y = 0.0, c3p1z = 0.0;
  double c3p2x = 0.0, c3p2y = 0.0, c3p2z = 0.0;

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::Circle; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
  [[nodiscard]] const char* unparsedFallback() const override {
    return "Could not parse input for current CIRCLE step — see hint below.";
  }
};

class ArcSession final : public CommandSession {
 public:
  ArcPhase phase = ArcPhase::WaitStart;
  double ax = 0.0, ay = 0.0, az = 0.0;
  double bx = 0.0, by = 0.0, bz = 0.0;

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::Arc; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

class EllipseSession final : public CommandSession {
 public:
  EllipsePhase phase = EllipsePhase::WaitCenter;
  double cx = 0.0, cy = 0.0, cz = 0.0;
  double majEx = 0.0, majEy = 0.0, majEz = 0.0;

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::Ellipse; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

class RectSession final : public CommandSession {
 public:
  RectPhase phase = RectPhase::WaitFirstCorner;
  double x1 = 0.0, y1 = 0.0;

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::Rect; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

/// The rectangle RECT draws between two opposite corners, as counter-clockwise storage-space corners,
/// with its sides along the active UCS axes (a drawing under the WCS, a paper sheet and a tilted work
/// plane use the storage axes). The commit and the preview both read this. False when it has no area.
[[nodiscard]] bool CadRectCorners(const AppCommandState& st, double x1, double y1, double x2, double y2, double outX[4],
                                  double outY[4], double* length, double* width);

class SplineSession final : public CommandSession {
 public:
  SplineMethod method = SplineMethod::Fit;
  std::vector<spline::Vec3> draftPoints;

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::Spline; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

class HatchSession final : public CommandSession {
 public:
  /// The area under the cursor and its pattern lines (x,y,z pairs), as a click would hatch it.
  CadFilledRegion hoverRegion;
  std::vector<double> hoverPattern;
  bool hoverValid = false;
  double hoverX = 0.0, hoverY = 0.0;                        ///< the point last traced
  std::uint64_t hoverRevision = ~0ull;                      ///< drawing revision it was traced in
  std::chrono::steady_clock::time_point hoverNotBefore{};  ///< earliest next trace

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::Hatch; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

class TextSession final : public CommandSession {
 public:
  explicit TextSession(double defaultHeight = 1.0) : heightDraft(defaultHeight) {}

  TextCmdPhase phase = TextCmdPhase::WaitInsertion;
  double insX = 0.0, insY = 0.0;
  double heightDraft = 1.0;
  double rotDraft = 0.0;

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::Text; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

class MtextSession final : public CommandSession {
 public:
  MtextPhase phase = MtextPhase::WaitCorner1;
  double x1 = 0.0, y1 = 0.0;
  double x2 = 0.0, y2 = 0.0;

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::Mtext; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
  void onReset(AppCommandState& st) override;
};

class MleaderSession final : public CommandSession {
 public:
  MleaderPhase phase = MleaderPhase::WaitArrowTip;
  double tipX = 0.0, tipY = 0.0, tipZ = 0.0;

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::Mleader; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
  void onReset(AppCommandState& st) override;
};

class MleaderAddLeaderSession final : public CommandSession {
 public:
  explicit MleaderAddLeaderSession(int idx = -1) : editIndex(idx) {}

  int editIndex = -1;

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::MleaderAddLeader; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

class DimSession final : public CommandSession {
 public:
  explicit DimSession(bool isLinear = false) : linear(isLinear) {}

  bool linear = false;
  DimPhase phase = DimPhase::WaitExt1;
  // Double (issue #1668): the measured points; a float near 5,000 ft is ~0.0005 ft coarse.
  double e1x = 0.0, e1y = 0.0;
  double e2x = 0.0, e2y = 0.0;
  bool linearDraftVertical = false;
  bool linearOrientUserLock = false;
  double lockCursorWx = 0.0, lockCursorWy = 0.0;
  /// DIMLINEAR Rotated (AutoCAD's R option): a fixed angle for the dimension line, in radians.
  bool linearRotated = false;
  double linearRotationRad = 0.0;
  bool awaitingRotationAngle = false;

  /// The dimension line's angle the draft and the commit use: the Rotated angle, else H or V.
  [[nodiscard]] double linearAngleRad() const {
    return linearRotated ? linearRotationRad : (linearDraftVertical ? 1.57079632679489661923 : 0.0);
  }

  void resetDraft() {
    phase = DimPhase::WaitExt1;
    e1x = e1y = e2x = e2y = 0.0;
    linearDraftVertical = false;
    linearOrientUserLock = false;
    lockCursorWx = lockCursorWy = 0.0;
    linearRotated = false;
    linearRotationRad = 0.0;
    awaitingRotationAngle = false;
  }

  [[nodiscard]] CadCommandKind kind() const override {
    return linear ? CadCommandKind::DimLinear : CadCommandKind::DimAligned;
  }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

class DimAngularSession final : public CommandSession {
 public:
  DimAngularPhase phase = DimAngularPhase::WaitVertex;
  // Double (issue #1668): in float these picks put a minute of arc of error into the angle.
  double vx = 0.0, vy = 0.0;
  double e1x = 0.0, e1y = 0.0;
  double e2x = 0.0, e2y = 0.0;

  void resetDraft() {
    phase = DimAngularPhase::WaitVertex;
    vx = vy = 0.0;
    e1x = e1y = e2x = e2y = 0.0;
  }

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::DimAngular; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

class IdPointSession final : public CommandSession {
 public:
  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::IdPoint; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

class SurveyInverseSession final : public CommandSession {
 public:
  SurveyInversePhase phase = SurveyInversePhase::WaitFrom;
  double fromX = 0.0, fromY = 0.0;  ///< local; double so the inverse reads the true distance (ADR-054)

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::SurveyInverse; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

class DistSession final : public CommandSession {
 public:
  DistPhase phase = DistPhase::WaitFrom;
  double fromX = 0.0, fromY = 0.0;  ///< local; double so DIST reads the true distance (ADR-054)
  double fromZ = 0.0;

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::Dist; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

class PointSession final : public CommandSession {
 public:
  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::Point; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

class LeaderSession final : public CommandSession {
 public:
  LeaderAnnotation annotation = LeaderAnnotation::Mtext;
  LeaderPathStyle pathStyle = LeaderPathStyle::Straight;
  bool showArrow = true;
  LeaderPhase phase = LeaderPhase::WaitFirst;
  bool finishAfterAnnotation = false;
  std::vector<spline::Vec3> draftPoints;

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::Leader; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

class PeditSession final : public CommandSession {
 public:
  PeditPhase phase = PeditPhase::WaitObject;
  int index = -1;
  int vertex = 0;
  bool paper = false;

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::Pedit; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

class MeasureDivideSession final : public CommandSession {
 public:
  explicit MeasureDivideSession(bool isDivide = false) : divide(isDivide) {}

  bool divide = false;
  MeasurePhase phase = MeasurePhase::WaitObject;
  SelectedEntity target{};
  bool paper = false;
  PaperEntityRef paperTarget{PaperEntityRef::Type::Line, -1};
  double pickX = 0.0;
  double pickY = 0.0;

  [[nodiscard]] CadCommandKind kind() const override {
    return divide ? CadCommandKind::Divide : CadCommandKind::Measure;
  }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

class AreaSession final : public CommandSession {
 public:
  AreaPhase phase = AreaPhase::WaitFirst;
  std::vector<spline::Vec3> draftPoints;
  double running = 0.0;
  bool subtract = false;
  bool accumulate = false;

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::Area; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

class ListSession final : public CommandSession {
 public:
  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::List; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

class DataExtractSession final : public CommandSession {
 public:
  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::DataExtract; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

class TableSession final : public CommandSession {
 public:
  int stage = 0;

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::Table; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

class PointTableSession final : public CommandSession {
 public:
  int stage = 0;
  std::string style;
  std::vector<int> ids;          ///< Every row, sorted: explicitIds plus the groups' members.
  std::vector<int> explicitIds;  ///< Points chosen individually.
  std::vector<std::string> groups;

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::PointTable; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

inline SegmentAngleState* ActiveSegmentAngleState(AppCommandState& st) {
  if (auto* ln = st.sessionAs<LineSession>())
    return &ln->angle;
  if (auto* pl = st.sessionAs<PolylineSession>())
    return &pl->angle;
  return nullptr;
}

inline const SegmentAngleState* ActiveSegmentAngleState(const AppCommandState& st) {
  if (const auto* ln = st.sessionAs<LineSession>())
    return &ln->angle;
  if (const auto* pl = st.sessionAs<PolylineSession>())
    return &pl->angle;
  return nullptr;
}

} // namespace stepengine

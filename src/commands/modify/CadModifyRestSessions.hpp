#pragma once
// ADR-0012 / Issue #1578 (Track B Batch 1): Active-command sessions for the remaining
// Modify family (ARRAY, LENGTHEN, EXTEND, BREAK, FILLET, CHAMFER, TRIM, TRIMSTATE,
// OFFSET, DELETE, JOIN) and ALIGN.

#include "engine/CommandSession.hpp"

#include <cstdint>
#include <vector>

namespace stepengine {

enum class ArrayType : std::uint8_t { Rectangular, Polar };

enum class ArrayPhase : std::uint8_t {
  PickSelection,
  WaitType,
  Rect_WaitColumns,
  Rect_WaitColumnSpacing,
  Rect_WaitRows,
  Rect_WaitRowSpacing,
  Rect_WaitLevels,
  Rect_WaitLevelSpacing,
  Polar_WaitCenter,
  Polar_WaitItemCount,
  Polar_WaitAngle,
  Polar_WaitRotateAnswer,
};

enum class LengthenPhase : std::uint8_t {
  WaitSelectOrMode,
  WaitDeltaValue,
  WaitPercentValue,
  WaitTotalValue,
  WaitDynamicTarget,
};

enum class ExtendPhase : std::uint8_t {
  SelectBoundaries,
  SelectTargets,
};

enum class BreakPhase : std::uint8_t {
  SelectFirstPoint,
  SelectSecondPoint,
};

enum class FilletPhase : std::uint8_t {
  WaitFirstEntity,
  WaitSecondEntity,
};

enum class ChamferPhase : std::uint8_t {
  WaitFirstEntity,
  WaitSecondEntity,
};

enum class TrimPhase : std::uint8_t {
  Quick,  ///< every object cuts; a click removes the piece under it
  SelectCuttingEdges,
  CuttingLine_WaitP1,
  CuttingLine_WaitP2,
  SelectTrimTargets,
};

enum class OffsetPhase : std::uint8_t {
  WaitDistanceOrThrough,
  WaitSelectEntity,
  WaitSidePick,
  WaitThroughPick,
};

enum class AlignPhase : std::uint8_t {
  PickSelection,
  PickSrc,
  PickDst,
};

/// Active session for ARRAY (rectangular and polar, model and paper space).
class ArraySession final : public CommandSession {
 public:
  explicit ArraySession(bool paper, ArrayPhase initialPhase = ArrayPhase::PickSelection)
      : onPaper(paper), phase(initialPhase) {}

  bool onPaper = false;
  ArrayType type = ArrayType::Rectangular;
  ArrayPhase phase = ArrayPhase::PickSelection;
  int cols = 0;
  int rows = 0;
  double colSpacing = 0.0;
  double rowSpacing = 0.0;
  int levels = 1;
  double levelSpacing = 0.0;
  double anchorX = 0.0;
  double anchorY = 0.0;
  double anchorZ = 0.0;
  double centerX = 0.0;
  double centerY = 0.0;
  double centerZ = 0.0;
  int itemCount = 0;
  double fillAngleDeg = 360.0;
  bool rotateItems = true;

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::Array; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
  [[nodiscard]] const char* unparsedFallback() const override {
    return "Could not parse ARRAY input — see command hints.";
  }
};

/// Active session for LENGTHEN.
class LengthenSession final : public CommandSession {
 public:
  LengthenSession() = default;

  LengthenPhase phase = LengthenPhase::WaitSelectOrMode;
  SelectedEntity pendingEntity{};
  bool pendingNearFirst = false;
  double pendingCurrentLength = 0.0;
  bool pendingApplyOnValue = false;

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::Lengthen; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
  [[nodiscard]] const char* unparsedFallback() const override {
    return "Could not parse LENGTHEN input — see command hints.";
  }
};

/// Active session for EXTEND.
class ExtendSession final : public CommandSession {
 public:
  ExtendSession() = default;

  ExtendPhase phase = ExtendPhase::SelectBoundaries;
  std::vector<SelectedEntity> boundaries;

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::Extend; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

/// Active session for BREAK.
class BreakSession final : public CommandSession {
 public:
  BreakSession() = default;

  BreakPhase phase = BreakPhase::SelectFirstPoint;
  SelectedEntity entity{};
  BreakPoint p1{};

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::Break; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

/// Active session for FILLET (both 2D curve fillet and prompted solid-edge fillet).
class FilletSession final : public CommandSession {
 public:
  explicit FilletSession(bool solidPrompt = false) : solidAwaitingRadius(solidPrompt) {}

  FilletPhase phase = FilletPhase::WaitFirstEntity;
  SelectedEntity firstEntity{};
  int firstPolySeg = -1;
  double firstPickX = 0.0;
  double firstPickY = 0.0;
  ray3d::Ray firstPickRay{};
  bool textAwaitingRadius = false;
  bool textAwaitingTrim = false;
  bool solidAwaitingRadius = false;

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::Fillet; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
  [[nodiscard]] const char* unparsedFallback() const override {
    return "Could not parse FILLET input — see command hints.";
  }
};

/// Active session for CHAMFER (both 2D curve chamfer and prompted solid-edge chamfer).
class ChamferSession final : public CommandSession {
 public:
  explicit ChamferSession(bool solidPrompt = false) : solidAwaitingDistance(solidPrompt) {}

  ChamferPhase phase = ChamferPhase::WaitFirstEntity;
  SelectedEntity firstEntity{};
  int firstPolySeg = -1;
  double firstPickX = 0.0;
  double firstPickY = 0.0;
  ray3d::Ray firstPickRay{};
  bool textAwaitingFirstValue = false;
  bool textAwaitingSecondDist = false;
  bool textAwaitingAngle = false;
  bool textAwaitingTrim = false;
  bool solidAwaitingDistance = false;

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::Chamfer; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
  [[nodiscard]] const char* unparsedFallback() const override {
    return "Could not parse CHAMFER input — see command hints.";
  }
};

/// Active session for TRIM (smart line trim and classic cutting-edges trim, model and paper).
class TrimSession final : public CommandSession {
 public:
  explicit TrimSession(TrimPhase initialPhase) : phase(initialPhase) {}

  TrimPhase phase = TrimPhase::SelectCuttingEdges;
  std::vector<SelectedEntity> cutters;
  std::vector<PaperEntityRef> paperCutters;
  /// Quick: a first fence point has been picked in empty space; the next click trims what the fence crosses.
  bool fence = false;
  double fenceX = 0.0, fenceY = 0.0;
  double cutInfP1x = 0.0;
  double cutInfP1y = 0.0;
  double cutInfP1z = 0.0;
  double cutInfP2x = 0.0;
  double cutInfP2y = 0.0;
  double cutInfP2z = 0.0;

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::Trim; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

/// Active session for TRIMSTATE prompt.
class TrimStateSession final : public CommandSession {
 public:
  TrimStateSession() = default;

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::TrimState; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

/// Active session for OFFSET (model and paper space).
class OffsetSession final : public CommandSession {
 public:
  OffsetSession() = default;

  OffsetPhase phase = OffsetPhase::WaitDistanceOrThrough;
  bool entityValid = false;
  SelectedEntity entity{};
  bool hoverHighlightValid = false;
  SelectedEntity hoverEntity{};
  double typedDistance = 0.0;
  bool throughMode = false;
  int paperLayoutIndex = -1;

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::Offset; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

/// Active session for DELETE (selection accumulation until Enter).
class DeleteSession final : public CommandSession {
 public:
  DeleteSession() = default;

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::Delete; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

/// Active session for JOIN (selection accumulation until Enter).
class JoinSession final : public CommandSession {
 public:
  JoinSession() = default;

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::Join; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

/// Active session for ALIGN (2D Helmert similarity transformation).
class AlignSession final : public CommandSession {
 public:
  explicit AlignSession(AlignPhase initialPhase) : phase(initialPhase) {}

  AlignPhase phase = AlignPhase::PickSrc;

  [[nodiscard]] CadCommandKind kind() const override { return CadCommandKind::Align; }
  [[nodiscard]] StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

} // namespace stepengine

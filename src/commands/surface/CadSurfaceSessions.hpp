#pragma once

#include "CadEntities.hpp"
#include "engine/CommandSession.hpp"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace stepengine {

enum class SurfaceElevPhase : std::uint8_t { WaitFirst, WaitSecond };

class SurfaceElevGradeSession final : public CommandSession {
public:
  SurfaceElevPhase phase = SurfaceElevPhase::WaitFirst;
  double fromX = 0.0;
  double fromY = 0.0;
  std::vector<std::pair<std::string, double>> fromZ;

  CadCommandKind kind() const override { return CadCommandKind::SurfaceElevGrade; }
  StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

class WaterDropSession final : public CommandSession {
public:
  std::string surfaceName;

  CadCommandKind kind() const override { return CadCommandKind::WaterDrop; }
  StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

class CatchmentSession final : public CommandSession {
public:
  std::string surfaceName;

  CadCommandKind kind() const override { return CadCommandKind::Catchment; }
  StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

class SwapTinEdgeSession final : public CommandSession {
public:
  std::string surfaceName;

  CadCommandKind kind() const override { return CadCommandKind::SwapTinEdge; }
  StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

class AddTinPointSession final : public CommandSession {
public:
  std::string surfaceName;
  bool waitingForZ = false;  ///< The plan position is known; the next input is its elevation.
  double atX = 0.0;
  double atY = 0.0;
  double defaultZ = 0.0;     ///< What a blank Enter accepts.

  CadCommandKind kind() const override { return CadCommandKind::AddTinPoint; }
  StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;

private:
  void commit(AppCommandState& st, double z, std::vector<std::string>& log);
};

class DelTinPointSession final : public CommandSession {
public:
  std::string surfaceName;

  CadCommandKind kind() const override { return CadCommandKind::DelTinPoint; }
  StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

enum class MoveTinPointPhase : std::uint8_t { WaitFrom, WaitTo, WaitZ };

class MoveTinPointSession final : public CommandSession {
public:
  MoveTinPointPhase phase = MoveTinPointPhase::WaitFrom;
  std::string surfaceName;
  double fromX = 0.0;
  double fromY = 0.0;
  double toX = 0.0;
  double toY = 0.0;
  double defaultZ = 0.0;  ///< What a blank Enter accepts.

  CadCommandKind kind() const override { return CadCommandKind::MoveTinPoint; }
  StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;

private:
  void takePoint(AppCommandState& st, double x, double y, std::vector<std::string>& log);
  void commit(AppCommandState& st, double z, std::vector<std::string>& log);
};

class DelTinLineSession final : public CommandSession {
public:
  std::string surfaceName;

  CadCommandKind kind() const override { return CadCommandKind::DelTinLine; }
  StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

/// What a SURFLABEL, SURFACELEGEND, SURFACEVISIBILITY or VOLTABLE run without coordinates asks for in the drawing.
enum class SurfacePickMode : std::uint8_t {
  LabelSpot, LabelSlope, LabelContour, LabelContourLine, Legend, SightLine, ViewArea, VolumeTable
};

class SurfacePickSession final : public CommandSession {
public:
  SurfacePickMode mode = SurfacePickMode::LabelSpot;
  std::string surfaceName;
  std::string legendKind;  ///< Legend only: ELEVATION, SLOPE, SLOPEARROW, CONTOUR or WATERSHED.
  /// The point the next click is measured from, or null.
  const std::pair<double, double>* dragFrom() const {
    return points.empty() || asks() == Asks::Height ? nullptr : &points.back();
  }
  bool asksRadius() const { return asks() == Asks::Radius; }

  CadCommandKind kind() const override;
  StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  StepSubmitResult onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;

private:
  enum class Asks : std::uint8_t { Point, Height, Radius };
  Asks asks() const;
  double defaultHeight(const AppCommandState& st) const;
  StepSubmitResult advance(AppCommandState& st, std::vector<std::string>& log);
  StepSubmitResult finish(AppCommandState& st, std::vector<std::string>& log);

  int step = 0;
  std::vector<std::pair<double, double>> points;  ///< Drawing-local.
  std::vector<double> heights;                    ///< Eye, then target.
  double radius = 0.0;
};

enum class QuickProfilePhase : std::uint8_t { WaitFirst, WaitSecond };

class QuickProfileSession final : public CommandSession {
public:
  QuickProfilePhase phase = QuickProfilePhase::WaitFirst;
  std::string surfaceName;
  double fromX = 0.0;
  double fromY = 0.0;

  CadCommandKind kind() const override { return CadCommandKind::QuickProfile; }
  StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

class DesignateBreaklineSession final : public CommandSession {
public:
  std::string surfaceName;
  bool contourSource = false;

  CadCommandKind kind() const override { return CadCommandKind::DesignateBreakline; }
  StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

class DesignateBoundarySession final : public CommandSession {
public:
  std::string surfaceName;
  CadBoundaryKind boundaryKind = CadBoundaryKind::Outer;

  CadCommandKind kind() const override { return CadCommandKind::DesignateBoundary; }
  StepDescriptor currentStep(const AppCommandState& st) const override;
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine,
                          std::vector<std::string>& log) override;
  void onViewportPick(AppCommandState& st, const StepPickInput& pick,
                      std::vector<std::string>& log) override;
  void onCancel(AppCommandState& st, std::vector<std::string>& log) override;
};

} // namespace stepengine

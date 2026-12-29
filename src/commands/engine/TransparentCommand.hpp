#pragma once
// Surveyor-first Transparent Commands ('BD, 'AD, 'SS, 'ZD, 'DD, 'NE, 'GN, 'LL, 'PN, 'PA, 'PO,
// 'SO, 'SE, 'GR, 'BI, 'DI, 'BDX, 'ML, 'MR) hosted as a nested 1-deep session in StepEngine.

#include "engine/CommandSession.hpp"

#include <GoSurvey/Math/ray3d.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct AppCommandState;

namespace stepengine {

/// What kind of value a transparent command produces for its parent StepEngine command.
enum class TransparentTarget : std::uint8_t {
  Point,     ///< Produces one or more 3D points (local X, local Y, world Z).
  Distance,  ///< Produces a scalar distance/radius value.
  Any,       ///< Produces either a 3D point or a scalar (e.g. 'CAL).
};

/// One entry in the transparent command catalog (used by dispatch and the `'` quick-picker).
struct TransparentCommandInfo {
  const char* code = "";         ///< Canonical code with leading apostrophe, e.g. "'BD".
  const char* name = "";         ///< Human name, e.g. "Bearing & Distance".
  const char* category = "";     ///< Group label: Direction, Coords, Points, Alignment, COGO, Match.
  const char* description = "";  ///< Short 1-line summary for picker / help.
  TransparentTarget target = TransparentTarget::Point;
  bool sticky = true;            ///< Stays active across multiple shots until Esc.
};

/// Result returned by TransparentSession::onText / onViewportPick.
struct TransparentStepOutput {
  bool handled = false;
  bool exitTransparent = false;  ///< Pop transparent session and return to parent command.
  bool closeToStart = false;     ///< Shortcut from 'BD/'AD/'DD: feed "C" to parent command.
  /// Resolved 3D points in local XY + world Z (one for most commands, N for 'PN ranges).
  std::vector<ray3d::Vec3> pointsLocal;
  bool hasPointZ = false;        ///< True when pointsLocal[i].z should override work-plane Z.
  bool hasDistance = false;
  double distance = 0.0;
};

/// Toolkit-neutral live preview model rendered by Viewport / Command Bar.
struct TransparentPreview {
  bool active = false;
  std::string code;              ///< e.g. "'BD"
  std::string title;             ///< e.g. "Bearing-Distance"
  std::string liveParsed;        ///< e.g. "✓ Q1 · N 67°00′15″ E · 179.25"
  bool liveParsedValid = false;

  // Direction / compass / backsight overlay (all coordinates in drawing-local space)
  bool showCompass = false;
  int activeQuadrant = 0;        ///< 1=NE, 2=SE, 3=SW, 4=NW, 0=none
  ray3d::Vec3 occupiedLocal{};
  bool hasOccupied = false;

  bool showBacksight = false;
  ray3d::Vec3 backsightLocal{};
  double backsightAzDeg = 0.0;
  double turnedAngleDeg = 0.0;
  bool turnedRight = true;
  bool showTurnedArc = false;

  // Target ghost point & HUD callout
  bool hasTarget = false;
  ray3d::Vec3 targetLocal{};
  std::string calloutLine1;
  std::string calloutLine2;

  // Secondary solution ghost (for 'DI / 'BDX 2-solution intersections)
  bool hasAltTarget = false;
  ray3d::Vec3 altTargetLocal{};

  // Point-chain ghost preview (for 'PN ranges/lists)
  std::vector<ray3d::Vec3> chainLocal;
  std::vector<std::string> chainLabels;

  // Alignment station/offset rail (for 'SO)
  bool showStationRail = false;
  ray3d::Vec3 stationCenterLocal{};
  std::string alignmentName;

  // Live closure readout (when chaining inside LINE / PLINE)
  bool hasClosure = false;
  ray3d::Vec3 pobLocal{};
  double closureDist = 0.0;
  double perimeter = 0.0;
  int segmentCount = 0;

  // Surveyor settings badges
  bool ddmmssMode = true;
  bool groundMode = false;
  double combinedScaleFactor = 1.0;
};

/// Base contract for an active transparent command nested inside a parent CommandSession.
class TransparentSession {
 public:
  virtual ~TransparentSession() = default;

  [[nodiscard]] virtual const TransparentCommandInfo& info() const = 0;
  [[nodiscard]] virtual std::string prompt(const AppCommandState& st) const = 0;
  [[nodiscard]] virtual StepClickRoute clickRoute(const AppCommandState& st) const = 0;

  virtual TransparentStepOutput onText(AppCommandState& st, const std::string& trimmedLine,
                                       std::vector<std::string>& log) = 0;
  virtual TransparentStepOutput onBlankEnter(AppCommandState& st, std::vector<std::string>& log) = 0;
  virtual TransparentStepOutput onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                               std::vector<std::string>& log) = 0;

  /// Updates live preview from current typed text and cursor position (drawing-local).
  virtual void updateLivePreview(const AppCommandState& st, const std::string& liveText,
                                 double cursorLocalX, double cursorLocalY,
                                 TransparentPreview* out) const = 0;

  /// Notified by StepEngine after a resolved point is delivered to the parent session.
  virtual void onPointDelivered(const AppCommandState& st, const ray3d::Vec3& localPt) {
    (void)st;
    (void)localPt;
  }
};

/// Complete catalog of registered transparent commands.
[[nodiscard]] const std::vector<TransparentCommandInfo>& AllTransparentCommands();

/// Returns transparent commands matching \p query (with or without leading `'`), optionally
/// filtered to those valid for the active parent step.
[[nodiscard]] std::vector<TransparentCommandInfo> FilterTransparentCommands(
    const AppCommandState& st, const std::string& query);

/// True when the active command's current step can host a transparent command of \p target.
[[nodiscard]] bool ParentAcceptsTransparentTarget(const AppCommandState& st, TransparentTarget target);

/// True when the active command's current step can host any transparent command (for `'` picker).
[[nodiscard]] bool ParentAcceptsAnyTransparent(const AppCommandState& st);

/// Looks up a transparent command by code (case-insensitive, with leading `'`).
[[nodiscard]] const TransparentCommandInfo* FindTransparentCommand(const std::string& code);

/// Attempts to start a transparent command from a raw line starting with `'` (e.g. "'bd" or "'pn 101-106").
/// If inline arguments follow the code, they are executed immediately in the same submit.
[[nodiscard]] bool TryStartTransparentCommand(AppCommandState& st, const std::string& trimmedLine,
                                              std::vector<std::string>& log,
                                              TransparentStepOutput* immediateOutput);

/// Computes the current live TransparentPreview for the viewport & command bar.
[[nodiscard]] TransparentPreview BuildTransparentPreview(const AppCommandState& st,
                                                         const std::string& liveText,
                                                         double cursorLocalX,
                                                         double cursorLocalY);

/// Badge text for the active transparent command (e.g. "'BD Bearing-Distance"), or empty if none.
[[nodiscard]] std::string ActiveTransparentBadge(const AppCommandState& st);

/// Active transparent command code (e.g. "'BD"), or empty if none.
[[nodiscard]] std::string ActiveTransparentCode(const AppCommandState& st);

}  // namespace stepengine

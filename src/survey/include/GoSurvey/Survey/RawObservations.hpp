#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace GoSurvey::Survey::rawobs {

/// Origin record type of one raw field observation stored with the drawing (issue #1861).
enum class RawRecordKind : std::uint8_t {
  SideShot = 0,      ///< Total-station radial sideshot (RW5 SS / FD / FR).
  TraverseLeg = 1,   ///< Total-station traverse foresight (RW5 TR); updates downstream station coords.
  GnssShot = 2,      ///< GNSS/RTK stored shot (RW5 GS / GPS) with editable antenna/rod height.
  ControlPoint = 3,  ///< Known control point (RW5 SP).
};

/// Known/control coordinate record from a raw file (e.g. RW5 SP).
struct RawKnownPoint {
  std::string name;
  int pointId = 0;
  double easting = 0.0;
  double northing = 0.0;
  double elevation = 0.0;
  bool hasElevation = false;
  std::string rawCode;
  int sourceLine = 0;
  std::string timestampIso;  ///< Normalized capture timestamp "YYYY-MM-DD HH:MM:SS" if present (#1869).

  [[nodiscard]] bool operator==(const RawKnownPoint& o) const {
    return name == o.name && pointId == o.pointId && easting == o.easting && northing == o.northing &&
           elevation == o.elevation && hasElevation == o.hasElevation && rawCode == o.rawCode &&
           sourceLine == o.sourceLine && timestampIso == o.timestampIso;
  }
  [[nodiscard]] bool operator!=(const RawKnownPoint& o) const { return !(*this == o); }
};

/// One total-station occupy/backsight setup (RW5 OC + BK + active LS HI).
struct RawSetup {
  int setupNumber = 1;
  std::string occupiedName;
  int occupiedPointId = 0;
  bool hasExplicitCoords = false;
  double explicitEasting = 0.0;
  double explicitNorthing = 0.0;
  double explicitElevation = 0.0;
  bool hasExplicitElevation = false;

  std::string backsightName;
  bool hasBacksightAzimuth = false;
  double backsightAzimuthDeg = 0.0;
  double backsightCircleDeg = 0.0;

  double origInstrumentHeight = 0.0;
  double instrumentHeight = 0.0;
  bool hasInstrumentHeight = false;
  int sourceLine = 0;
  std::string timestampIso;  ///< Setup timestamp "YYYY-MM-DD HH:MM:SS" if present in raw file (#1869).

  // Computed by ReduceRawObservations:
  double computedEasting = 0.0;
  double computedNorthing = 0.0;
  double computedElevation = 0.0;
  double computedBackAzimuthDeg = 0.0;
  bool resolved = false;
  std::string errorMsg;

  [[nodiscard]] bool operator==(const RawSetup& o) const {
    return setupNumber == o.setupNumber && occupiedName == o.occupiedName &&
           occupiedPointId == o.occupiedPointId && hasExplicitCoords == o.hasExplicitCoords &&
           explicitEasting == o.explicitEasting && explicitNorthing == o.explicitNorthing &&
           explicitElevation == o.explicitElevation && hasExplicitElevation == o.hasExplicitElevation &&
           backsightName == o.backsightName && hasBacksightAzimuth == o.hasBacksightAzimuth &&
           backsightAzimuthDeg == o.backsightAzimuthDeg && backsightCircleDeg == o.backsightCircleDeg &&
           origInstrumentHeight == o.origInstrumentHeight && instrumentHeight == o.instrumentHeight &&
           hasInstrumentHeight == o.hasInstrumentHeight && sourceLine == o.sourceLine &&
           timestampIso == o.timestampIso;
  }
  [[nodiscard]] bool operator!=(const RawSetup& o) const { return !(*this == o); }
};

/// One raw field shot preserved with the drawing so HI/HR edits recompute exact coordinates (issue #1861).
struct RawShot {
  int pointId = 0;          ///< Linked SurveyPoint::id in the drawing.
  std::string pointName;    ///< Original point name/number from the raw file.
  std::string rawCode;      ///< Raw field code / description (from RW5 -- note).
  RawRecordKind kind = RawRecordKind::SideShot;
  int setupIndex = -1;      ///< Index into RawObservationBook::setups, or -1 for standalone GNSS/control.
  int sourceLine = 0;       ///< 1-based line number in the imported raw file.
  int shotOrder = 0;        ///< 1-based capture sequence order from the imported raw file (#1869).
  std::string timestampIso; ///< Normalized capture timestamp "YYYY-MM-DD HH:MM:SS" if present (#1869).

  // Total-station raw measurement (reduced to Face-1 CW frame relative to backsight):
  double horizAngleDeg = 0.0;
  bool hasHorizAngle = false;
  double vertAngleDeg = 90.0;
  bool isZenithAngle = true;
  bool hasVertAngle = false;
  double slopeDist = 0.0;
  bool hasSlopeDist = false;
  double horizDist = 0.0;
  bool hasHorizDist = false;
  double prismConstant = 0.0;
  bool hasPrismConstant = false;
  bool curvRefEnabled = false;

  // Standalone GNSS/stored shot baseline coordinates (at origRodHeight):
  double baseEasting = 0.0;
  double baseNorthing = 0.0;
  double baseElevation = 0.0;

  // Instrument & rod heights (originals preserved for audit & reset):
  bool usesSetupInstrumentHeight = true;
  double origInstrumentHeight = 0.0;
  double instrumentHeight = 0.0;
  bool hasInstrumentHeight = false;
  double origRodHeight = 0.0;
  double rodHeight = 0.0;
  bool hasRodHeight = false;

  // Reduced coordinates (computed by ReduceRawObservations):
  double computedEasting = 0.0;
  double computedNorthing = 0.0;
  double computedElevation = 0.0;
  bool computed = false;
  std::string errorMsg;

  // Last coordinates written to the drawing's SurveyPoint (used to detect manual user hand-edits):
  double lastAppliedEasting = 0.0;
  double lastAppliedNorthing = 0.0;
  double lastAppliedElevation = 0.0;
  bool hasLastApplied = false;

  [[nodiscard]] bool operator==(const RawShot& o) const {
    return pointId == o.pointId && pointName == o.pointName && rawCode == o.rawCode && kind == o.kind &&
           setupIndex == o.setupIndex && sourceLine == o.sourceLine && shotOrder == o.shotOrder &&
           timestampIso == o.timestampIso && horizAngleDeg == o.horizAngleDeg &&
           hasHorizAngle == o.hasHorizAngle && vertAngleDeg == o.vertAngleDeg &&
           isZenithAngle == o.isZenithAngle && hasVertAngle == o.hasVertAngle && slopeDist == o.slopeDist &&
           hasSlopeDist == o.hasSlopeDist && horizDist == o.horizDist && hasHorizDist == o.hasHorizDist &&
           prismConstant == o.prismConstant && hasPrismConstant == o.hasPrismConstant &&
           curvRefEnabled == o.curvRefEnabled && baseEasting == o.baseEasting &&
           baseNorthing == o.baseNorthing && baseElevation == o.baseElevation &&
           usesSetupInstrumentHeight == o.usesSetupInstrumentHeight &&
           origInstrumentHeight == o.origInstrumentHeight && instrumentHeight == o.instrumentHeight &&
           hasInstrumentHeight == o.hasInstrumentHeight && origRodHeight == o.origRodHeight &&
           rodHeight == o.rodHeight && hasRodHeight == o.hasRodHeight &&
           lastAppliedEasting == o.lastAppliedEasting && lastAppliedNorthing == o.lastAppliedNorthing &&
           lastAppliedElevation == o.lastAppliedElevation && hasLastApplied == o.hasLastApplied;
  }
  [[nodiscard]] bool operator!=(const RawShot& o) const { return !(*this == o); }
};

/// Point-level last-applied drawing coordinate baseline used for hand-edit detection across repeated shots.
struct RawPointBaseline {
  double easting = 0.0;
  double northing = 0.0;
  double elevation = 0.0;

  [[nodiscard]] bool operator==(const RawPointBaseline& o) const {
    return easting == o.easting && northing == o.northing && elevation == o.elevation;
  }
  [[nodiscard]] bool operator!=(const RawPointBaseline& o) const { return !(*this == o); }
};

/// Movement recorded for a single survey point during a raw-observation recompute.
struct RawObsPointDelta {
  int pointId = 0;
  int shotIndex = -1;
  std::string pointName;
  double previousHeight = 0.0;
  bool hasPreviousHeight = false;
  double dE = 0.0;
  double dN = 0.0;
  double dZ = 0.0;
  double dist3d = 0.0;
  bool skippedHandEdited = false;

  [[nodiscard]] bool operator==(const RawObsPointDelta& o) const {
    return pointId == o.pointId && shotIndex == o.shotIndex && pointName == o.pointName &&
           previousHeight == o.previousHeight && hasPreviousHeight == o.hasPreviousHeight &&
           dE == o.dE && dN == o.dN && dZ == o.dZ && dist3d == o.dist3d &&
           skippedHandEdited == o.skippedHandEdited;
  }
  [[nodiscard]] bool operator!=(const RawObsPointDelta& o) const { return !(*this == o); }
};

/// One immutable audit record logged whenever a user edits an HI or HR in the raw data.
struct RawObsAuditEntry {
  std::string timestampIso;
  std::string userName;
  std::string field;        ///< e.g. "Rod Height (HR)" or "Instrument Height (HI)".
  std::string scopeLabel;   ///< e.g. "Pt 300..312 (13 shots)" or "Setup 1 (Stn 100)".
  double originalValue = 0.0;
  double newValue = 0.0;
  std::vector<RawObsPointDelta> affectedPoints;

  [[nodiscard]] bool operator==(const RawObsAuditEntry& o) const {
    return timestampIso == o.timestampIso && userName == o.userName && field == o.field &&
           scopeLabel == o.scopeLabel && originalValue == o.originalValue && newValue == o.newValue &&
           affectedPoints == o.affectedPoints;
  }
  [[nodiscard]] bool operator!=(const RawObsAuditEntry& o) const { return !(*this == o); }
};

/// Drawing-owned raw observation book preserved from RW5 import (undoable & serialized with the drawing).
struct RawObservationBook {
  std::string sourceFileName;
  double metersPerUnit = 0.3048;  ///< Linear unit of all stored coordinates/distances/heights.
  double scaleFactor = 1.0;
  double refractionCoeff = 0.14;
  std::vector<RawKnownPoint> knownPoints;
  std::vector<RawSetup> setups;
  std::vector<RawShot> shots;
  std::vector<RawObsAuditEntry> auditTrail;
  /// Point-level last-applied coordinate baseline (SurveyPoint::id -> last raw-reduced N/E/Z written to drawing).
  std::map<int, RawPointBaseline> lastAppliedByPointId;

  [[nodiscard]] bool empty() const {
    return knownPoints.empty() && setups.empty() && shots.empty();
  }

  [[nodiscard]] bool operator==(const RawObservationBook& o) const {
    return sourceFileName == o.sourceFileName && metersPerUnit == o.metersPerUnit &&
           scaleFactor == o.scaleFactor && refractionCoeff == o.refractionCoeff &&
           knownPoints == o.knownPoints && setups == o.setups && shots == o.shots &&
           auditTrail == o.auditTrail && lastAppliedByPointId == o.lastAppliedByPointId;
  }
  [[nodiscard]] bool operator!=(const RawObservationBook& o) const { return !(*this == o); }
};

/// Reduces every setup and raw shot in \p book in observation sequence order using TraverseCalc math.
/// Traverse legs (TR) update their foresight station coordinates so downstream setups occupied on them
/// propagate HI/HR edits automatically.
void ReduceRawObservations(RawObservationBook& book);

/// Returns the effective instrument height currently active for \p shot (either its setup's HI or its own).
[[nodiscard]] double EffectiveInstrumentHeight(const RawObservationBook& book, const RawShot& shot,
                                               bool* outHasHi = nullptr);

/// Returns true when \p shot's rod height or effective HI differs from its original imported value.
[[nodiscard]] bool IsRawShotHeightEdited(const RawObservationBook& book, const RawShot& shot);

/// Human-readable label for a RawRecordKind.
[[nodiscard]] const char* RawRecordKindLabel(RawRecordKind kind);

}  // namespace GoSurvey::Survey::rawobs

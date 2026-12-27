#include <GoSurvey/Survey/RawObservations.hpp>

#include <GoSurvey/Survey/TraverseCalcPublic.hpp>

#include <cmath>
#include <unordered_map>
#include <unordered_set>

namespace GoSurvey::Survey::rawobs {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kDeg2Rad = kPi / 180.0;
constexpr double kRad2Deg = 180.0 / kPi;

struct StationPos {
  double e = 0.0;
  double n = 0.0;
  double z = 0.0;
  bool hasZ = false;
};

}  // namespace

const char* RawRecordKindLabel(RawRecordKind kind) {
  switch (kind) {
  case RawRecordKind::SideShot: return "SS";
  case RawRecordKind::TraverseLeg: return "TR";
  case RawRecordKind::GnssShot: return "GS";
  case RawRecordKind::ControlPoint: return "SP";
  }
  return "SS";
}

double EffectiveInstrumentHeight(const RawObservationBook& book, const RawShot& shot, bool* outHasHi) {
  if (shot.usesSetupInstrumentHeight && shot.setupIndex >= 0 &&
      static_cast<std::size_t>(shot.setupIndex) < book.setups.size()) {
    const RawSetup& setup = book.setups[static_cast<std::size_t>(shot.setupIndex)];
    if (setup.hasInstrumentHeight) {
      if (outHasHi) *outHasHi = true;
      return setup.instrumentHeight;
    }
  }
  if (shot.hasInstrumentHeight) {
    if (outHasHi) *outHasHi = true;
    return shot.instrumentHeight;
  }
  if (outHasHi) *outHasHi = false;
  return 0.0;
}

bool IsRawShotHeightEdited(const RawObservationBook& book, const RawShot& shot) {
  if (shot.hasRodHeight && std::fabs(shot.rodHeight - shot.origRodHeight) > 1e-6) return true;
  bool hasHi = false;
  const double curHi = EffectiveInstrumentHeight(book, shot, &hasHi);
  if (hasHi && std::fabs(curHi - shot.origInstrumentHeight) > 1e-6) return true;
  return false;
}

void ReduceRawObservations(RawObservationBook& book) {
  std::unordered_map<std::string, StationPos> stationCoords;
  std::unordered_set<std::string> liveComputedStations;
  stationCoords.reserve(book.knownPoints.size() + book.setups.size() + book.shots.size());

  for (const RawKnownPoint& kp : book.knownPoints) {
    if (kp.name.empty()) continue;
    stationCoords[kp.name] = StationPos{kp.easting, kp.northing, kp.elevation, kp.hasElevation};
  }
  for (RawSetup& setup : book.setups) {
    setup.resolved = false;
    setup.errorMsg.clear();
    if (setup.hasExplicitCoords && !setup.occupiedName.empty() &&
        stationCoords.find(setup.occupiedName) == stationCoords.end()) {
      stationCoords[setup.occupiedName] =
          StationPos{setup.explicitEasting, setup.explicitNorthing, setup.explicitElevation, setup.hasExplicitElevation};
    }
  }

  const double earthRadiusUnits = (book.metersPerUnit > 1e-9) ? (6371000.0 / book.metersPerUnit) : 20902231.0;

  auto resolveSetup = [&](std::size_t setupIdx) -> RawSetup* {
    if (setupIdx >= book.setups.size()) return nullptr;
    RawSetup& setup = book.setups[setupIdx];
    if (setup.resolved) return &setup;

    // 1. Occupied station coordinates: if computed by an earlier live shot (TR/SS/GS), use the live reduced
    //    coordinates (even if the collector echoed stale N/E/EL on OC) so HI/HR edits propagate downstream;
    //    otherwise use explicit OC coords (preserving known SP elevation when OC omits EL) or SP known points.
    StationPos occ;
    if (liveComputedStations.find(setup.occupiedName) != liveComputedStations.end()) {
      occ = stationCoords.at(setup.occupiedName);
    } else if (setup.hasExplicitCoords) {
      occ = StationPos{setup.explicitEasting, setup.explicitNorthing, setup.explicitElevation,
                       setup.hasExplicitElevation};
      if (!occ.hasZ) {
        if (const auto it = stationCoords.find(setup.occupiedName); it != stationCoords.end()) {
          occ.z = it->second.z;
          occ.hasZ = it->second.hasZ;
        }
      }
    } else if (const auto it = stationCoords.find(setup.occupiedName); it != stationCoords.end()) {
      occ = it->second;
    } else {
      setup.errorMsg = "Occupied station \"" + setup.occupiedName + "\" has no known coordinates.";
      return &setup;
    }
    setup.computedEasting = occ.e;
    setup.computedNorthing = occ.n;
    setup.computedElevation = occ.z;

    // 2. Backsight azimuth: explicit BS azimuth, else inverse from occupied -> backsight station.
    if (setup.hasBacksightAzimuth) {
      setup.computedBackAzimuthDeg = TraverseNormBearing(setup.backsightAzimuthDeg);
      setup.resolved = true;
    } else if (!setup.backsightName.empty()) {
      if (const auto bsIt = stationCoords.find(setup.backsightName); bsIt != stationCoords.end()) {
        const double dE = bsIt->second.e - occ.e;
        const double dN = bsIt->second.n - occ.n;
        if (std::hypot(dE, dN) > 1e-9) {
          setup.computedBackAzimuthDeg = TraverseNormBearing(std::atan2(dE, dN) * kRad2Deg);
          setup.resolved = true;
        } else {
          setup.errorMsg = "Backsight \"" + setup.backsightName + "\" coincides with occupied station.";
        }
      } else {
        setup.errorMsg = "Backsight station \"" + setup.backsightName + "\" has no known coordinates.";
      }
    } else {
      setup.errorMsg = "Setup has neither a backsight azimuth nor a known backsight station.";
    }
    return &setup;
  };

  for (RawShot& shot : book.shots) {
    shot.computed = false;
    shot.errorMsg.clear();

    if (shot.kind == RawRecordKind::ControlPoint) {
      shot.computedEasting = shot.baseEasting;
      shot.computedNorthing = shot.baseNorthing;
      shot.computedElevation = shot.baseElevation;
      shot.computed = true;
      if (!shot.pointName.empty()) {
        stationCoords[shot.pointName] = StationPos{shot.computedEasting, shot.computedNorthing,
                                                   shot.computedElevation, true};
      }
      continue;
    }

    if (shot.kind == RawRecordKind::GnssShot) {
      const double hrDelta = shot.hasRodHeight ? (shot.rodHeight - shot.origRodHeight) : 0.0;
      shot.computedEasting = shot.baseEasting;
      shot.computedNorthing = shot.baseNorthing;
      shot.computedElevation = shot.baseElevation - hrDelta;
      shot.computed = true;
      if (!shot.pointName.empty()) {
        stationCoords[shot.pointName] = StationPos{shot.computedEasting, shot.computedNorthing,
                                                   shot.computedElevation, true};
        liveComputedStations.insert(shot.pointName);
      }
      continue;
    }

    // Total-station SideShot or TraverseLeg:
    if (shot.setupIndex < 0 || static_cast<std::size_t>(shot.setupIndex) >= book.setups.size()) {
      shot.errorMsg = "Shot has no valid setup.";
      continue;
    }
    RawSetup* setup = resolveSetup(static_cast<std::size_t>(shot.setupIndex));
    if (!setup || !setup->resolved) {
      shot.errorMsg = setup ? setup->errorMsg : "Setup could not be resolved.";
      continue;
    }
    if (!shot.hasHorizAngle) {
      shot.errorMsg = "Horizontal angle required.";
      continue;
    }

    double hd = 0.0;
    double dz = 0.0;
    bool hasHd = false;
    bool hasVa = false;

    if (shot.hasSlopeDist) {
      if (!shot.hasVertAngle) {
        shot.errorMsg = "Slope distance requires vertical/zenith angle.";
        continue;
      }
      hasVa = true;
      const double corrSd = shot.slopeDist + (shot.hasPrismConstant ? shot.prismConstant : 0.0);
      hd = TraverseReduceToHoriz(corrSd, shot.vertAngleDeg, shot.isZenithAngle);
      dz = TraverseReduceToVert(corrSd, shot.vertAngleDeg, shot.isZenithAngle);
      hasHd = true;
    } else if (shot.hasHorizDist) {
      hd = shot.horizDist;
      hasHd = true;
      if (shot.hasVertAngle) {
        hasVa = true;
        if (shot.isZenithAngle) {
          const double sinZ = std::sin(shot.vertAngleDeg * kDeg2Rad);
          dz = (std::fabs(sinZ) > 1e-10) ? (hd * std::cos(shot.vertAngleDeg * kDeg2Rad) / sinZ) : 0.0;
        } else {
          dz = hd * std::tan(shot.vertAngleDeg * kDeg2Rad);
        }
      }
    }

    if (!hasHd || hd < 0.0) {
      shot.errorMsg = "Horizontal or slope distance required.";
      continue;
    }

    if (shot.curvRefEnabled && hasVa) {
      dz += (1.0 - book.refractionCoeff) * hd * hd / (2.0 * earthRadiusUnits);
    }

    bool hasHi = false;
    const double effHi = EffectiveInstrumentHeight(book, shot, &hasHi);
    if (hasHi) dz += effHi;
    if (shot.hasRodHeight) dz -= shot.rodHeight;

    const double fwdAzDeg = TraverseNormBearing(setup->computedBackAzimuthDeg + shot.horizAngleDeg);
    const double fwdRad = fwdAzDeg * kDeg2Rad;
    const double gridHd = hd * ((book.scaleFactor > 1e-9) ? book.scaleFactor : 1.0);

    shot.computedEasting = setup->computedEasting + gridHd * std::sin(fwdRad);
    shot.computedNorthing = setup->computedNorthing + gridHd * std::cos(fwdRad);
    shot.computedElevation = setup->computedElevation + dz;
    shot.computed = true;

    // Any computed total-station shot (TR or SS) updates station coordinates so later setups
    // occupied on this station inherit its live reduced position when HI/HR changes.
    if (!shot.pointName.empty()) {
      stationCoords[shot.pointName] = StationPos{shot.computedEasting, shot.computedNorthing,
                                                 shot.computedElevation, true};
      liveComputedStations.insert(shot.pointName);
    }
  }

  // Also resolve any trailing setups that had no shots so the UI displays them cleanly.
  for (std::size_t i = 0; i < book.setups.size(); ++i) {
    (void)resolveSetup(i);
  }
}

}  // namespace GoSurvey::Survey::rawobs

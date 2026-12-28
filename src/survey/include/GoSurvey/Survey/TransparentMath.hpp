#pragma once

// Pure surveyor math for transparent commands ('BD, 'AD, 'SS, 'ZD, 'DD, 'PN, 'SO, 'GR, 'BI, 'DI, 'BDX).
// All geometry is in double precision (ADR-0021); azimuths are degrees clockwise from North (+Y).

#include <string>
#include <vector>

namespace survey::transparent {

struct Point2 {
  double x = 0.0;  ///< Easting
  double y = 0.0;  ///< Northing
};

/// Parses an angle string in either DD.MMSS (surveyor dot notation, e.g. 45.3015 = 45°30'15")
/// or explicit DMS (45d30'15", 45d30m15s, 45°30′15″, "45 30 15") or decimal degrees.
/// When \p ddmmssDefault is true, bare decimal numbers like `45.3015` are interpreted as DD.MMSS;
/// explicit degree/minute/second markers always parse as DMS regardless of \p ddmmssDefault.
[[nodiscard]] bool ParseAngleDeg(const std::string& raw, bool ddmmssDefault, double* outDegrees);

/// Parses a latitude or longitude: signed decimal degrees or DMS, with an optional N, S, E or W at the end
/// (S and W are negative). \p latitude picks which pair of letters is allowed.
[[nodiscard]] bool ParseLatLonDeg(const std::string& raw, bool latitude, double* outDegrees);

/// Converts a quadrant (1=NE, 2=SE, 3=SW, 4=NW) and bearing angle in [0, 90] degrees to
/// azimuth clockwise from North in [0, 360).
[[nodiscard]] bool AzimuthFromQuadrantBearing(int quadrant, double bearingDeg, double* outAzimuthDeg);

/// Parses a quadrant bearing such as:
///   - "N45.3015E", "N 45d30'15\" E", "S 12 30 00 W", "NE 45.3015"
///   - "1 45.3015" (quadrant 1..4 followed by bearing)
/// Outputs azimuth in [0, 360) CW from North and quadrant in 1..4.
[[nodiscard]] bool ParseBearing(const std::string& raw, bool ddmmssDefault,
                                double* outAzimuthDeg, int* outQuadrant = nullptr);

/// Parses a one-shot bearing + distance entry such as:
///   - "N67.0015E 179.25"
///   - "N 67d00'15\" E 179.25"
///   - "1 67.0015 179.25"
///   - "NE 67.0015 179.25"
[[nodiscard]] bool ParseBearingDistanceOneShot(const std::string& raw, bool ddmmssDefault,
                                               double* outAzimuthDeg, int* outQuadrant,
                                               double* outDistance);

/// Parses a quadrant-only token: "1".."4" or "NE"/"SE"/"SW"/"NW". Returns 1..4 or 0 if not a quadrant.
[[nodiscard]] int ParseQuadrantToken(const std::string& raw);

/// Normalizes an azimuth to [0, 360).
[[nodiscard]] double NormalizeAzimuthDeg(double deg);

/// Computes azimuth in [0, 360) CW from North for vector (from -> to). Returns false if coincident.
[[nodiscard]] bool AzimuthBetween(Point2 from, Point2 to, double* outAzimuthDeg);

/// Computes target point from origin along azimuth (degrees CW from North) at horizontal distance.
[[nodiscard]] Point2 PointFromAzimuthDistance(Point2 origin, double azimuthDegCwNorth, double distance);

/// Computes target point from an occupied point and backsight using a turned horizontal angle.
/// \p turnRight = true turns clockwise (Angle Right); false turns counter-clockwise (Angle Left).
[[nodiscard]] bool PointFromTurnedAngle(Point2 occupied, Point2 backsight, double turnedAngleDeg,
                                        bool turnRight, double distance, Point2* outTarget,
                                        double* outForesightAzDeg = nullptr);

/// Computes target point by deflection angle from the incoming segment (prev -> current).
/// \p turnRight = true deflects clockwise; false deflects counter-clockwise.
[[nodiscard]] bool PointFromDeflection(Point2 prev, Point2 current, double deflectionDeg,
                                       bool turnRight, double distance, Point2* outTarget,
                                       double* outForesightAzDeg = nullptr);

/// Bearing-Bearing intersection ('BI): intersection of two lines defined by point + azimuth (CW from N).
/// Returns false if parallel or nearly parallel.
[[nodiscard]] bool IntersectBearingBearing(Point2 p1, double az1Deg, Point2 p2, double az2Deg,
                                           Point2* outIntersection);

/// Distance-Distance intersection ('DI): intersection of two circles (p1, r1) and (p2, r2).
/// Returns number of real intersections (0, 1, or 2).
[[nodiscard]] int IntersectDistanceDistance(Point2 p1, double r1, Point2 p2, double r2,
                                            Point2* outSol1, Point2* outSol2);

/// Bearing-Distance intersection ('BDX): intersection of line (p1, az1Deg) with circle (p2, r2).
/// Returns number of real intersections (0, 1, or 2), ordered along the ray direction.
[[nodiscard]] int IntersectBearingDistance(Point2 p1, double az1Deg, Point2 p2, double r2,
                                           Point2* outSol1, Point2* outSol2);

/// Parses a COGO point number specification: single ("104"), comma list ("104,108,112"),
/// range ("101-106", or descending "106-101"), or combinations ("101-103, 110, 115-113").
/// Rejects ranges exceeding \p maxPoints to guard against accidental huge ranges.
[[nodiscard]] bool ParsePointNumberList(const std::string& raw, std::vector<int>* outIds,
                                        int maxPoints = 5000);

/// Parses a station string such as "12+50", "12+50.25", "-0+25.5", or plain numeric "1250.25".
[[nodiscard]] bool ParseStation(const std::string& raw, double* outStation);

/// Parses a grade percentage ("2.5%", "-3%") or H:V slope ratio ("3:1", "-4:1") into vertical/horizontal ratio.
[[nodiscard]] bool ParseGradeOrSlope(const std::string& raw, double* outSlopeRatio);

/// Formats an azimuth [0, 360) as a surveyor quadrant bearing, e.g. "N 67°00′15″ E".
[[nodiscard]] std::string FormatBearingDms(double azimuthDeg);

/// Formats an angle in degrees as DMS, e.g. "118°24′30″".
[[nodiscard]] std::string FormatAngleDms(double degrees);

/// Formats a station value as "12+50.00".
[[nodiscard]] std::string FormatStation(double station);

}  // namespace survey::transparent

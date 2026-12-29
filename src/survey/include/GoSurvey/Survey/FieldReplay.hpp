#pragma once

#include "GoSurvey/Survey/RawObservations.hpp"
#include "GoSurvey/Survey/SurveyPointRecords.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace GoSurvey::Survey {

/// Options controlling how a Field Day Replay timeline is built from survey points (issue #1869).
struct FieldReplayOptions {
  /// Minimum elapsed seconds between consecutive shots to classify as a gap (default 15 minutes).
  std::int64_t gapThresholdSeconds = 900;
  /// Setup filter: -1 = all shots, 0 = GNSS / control / unassigned, >0 = specific 1-based setupNumber.
  int setupFilter = -1;
};

/// One shot on the Field Day Replay timeline, ordered chronologically (or by capture sequence).
struct FieldReplayShot {
  int pointIndex = -1;          ///< Index into the drawing's surveyPoints vector.
  int pointId = 0;              ///< SurveyPoint::id.
  double easting = 0.0;
  double northing = 0.0;
  double elevation = 0.0;
  std::string rawCode;
  std::string description;
  std::string timestampIso;     ///< Normalized "YYYY-MM-DD HH:MM:SS" when available.
  std::int64_t epochSeconds = 0;
  bool hasTimestamp = false;
  int shotOrder = 0;            ///< 1-based original capture order from raw/CSV import.
  int setupNumber = 0;          ///< 1-based setup number, or 0 for GNSS / unassigned.
  std::string setupLabel;       ///< e.g. "Setup 1 (Stn 100)" or "GNSS / Control".
  std::int64_t deltaPrevSeconds = 0;
  bool isGapAfterPrev = false;
  bool isSetupChangeAfterPrev = false;
  bool startsNewSegment = false; ///< Breaks the crew travel trail polyline.
  bool isOutOfSequence = false;  ///< True when pointId < previous shot's pointId.
  double timelineFraction = 0.0; ///< Normalized [0, 1] position along the timeline scrubber.
};

/// A detected idle gap (lunch, travel, setup move) along the timeline.
struct FieldReplayGap {
  int afterShotIndex = -1;       ///< Index in FieldReplayTimeline::shots immediately before the gap.
  int beforeShotIndex = -1;      ///< Index in FieldReplayTimeline::shots immediately after the gap.
  double startFraction = 0.0;
  double endFraction = 0.0;
  std::int64_t durationSeconds = 0;
  bool isSetupMove = false;
  std::string startClock;
  std::string endClock;
  std::string label;
};

/// Summary of one instrument setup (or GNSS/unassigned group) available for filtering.
struct FieldReplaySetupInfo {
  int setupNumber = 0;           ///< 0 = GNSS / unassigned, >0 = 1-based setup number.
  std::string occupiedName;
  std::string label;
  int shotCount = 0;
  int firstShotIndex = -1;       ///< Index in the filtered timeline (or -1 if filtered out).
  double startFraction = 0.0;
};

/// Complete Field Day Replay timeline computed from drawing points + optional raw observations.
struct FieldReplayTimeline {
  std::vector<FieldReplayShot> shots;
  std::vector<FieldReplayGap> gaps;
  std::vector<FieldReplaySetupInfo> setups;  ///< All setups present in the drawing (for filter dropdown).
  std::vector<int> outOfSequenceShotIndices;

  bool hasRealTimestamps = false;
  int totalDrawingPoints = 0;
  int timestampedCount = 0;
  int untimestampedCount = 0;
  int outOfSequenceCount = 0;
  std::int64_t startEpochSeconds = 0;
  std::int64_t endEpochSeconds = 0;
  std::int64_t totalSpanSeconds = 0;
  std::string startTimestampIso;
  std::string endTimestampIso;
};

/// Parses a date string ("YYYY-MM-DD", "MM-DD-YYYY", "MM/DD/YYYY", "YYYY:MM:DD", optional "DT" prefix)
/// into canonical "YYYY-MM-DD". Returns false if no valid calendar date is found.
[[nodiscard]] bool ExtractFieldDateYmd(std::string_view text, std::string* outYmd);

/// Parses a time-of-day string ("HH:MM:SS", "H:MM:SS AM/PM", "HH:MM", optional "TM" prefix)
/// into canonical "HH:MM:SS" (24-hour). Returns false if no valid clock time is found.
[[nodiscard]] bool ExtractFieldTimeHms(std::string_view text, std::string* outHms);

/// Parses a timestamp string (ISO-8601, EXIF, US date+time, or time-only with \p fallbackDateYmd)
/// into canonical "YYYY-MM-DD HH:MM:SS" and civil epoch seconds. Returns false if invalid.
[[nodiscard]] bool ParseFieldTimestampIso(std::string_view text, std::string_view fallbackDateYmd,
                                          std::string* outIso, std::int64_t* outEpochSec = nullptr);

/// Converts a canonical "YYYY-MM-DD HH:MM:SS" (or ISO-8601) timestamp to civil epoch seconds.
[[nodiscard]] bool ParseIsoTimestampSeconds(std::string_view iso, std::int64_t* outEpochSec);

/// Formats an elapsed duration in seconds into a concise human string ("45s", "18m", "1h 22m").
[[nodiscard]] std::string FormatReplayDuration(std::int64_t seconds);

/// Returns the "HH:MM:SS" clock portion of a canonical timestamp string, or empty if absent.
[[nodiscard]] std::string FormatReplayClock(std::string_view iso);

/// Builds a chronological (or sequence-ordered) Field Day Replay timeline from \p points and optional \p rawBook.
[[nodiscard]] FieldReplayTimeline BuildFieldReplayTimeline(
    const std::vector<SurveyPoint>& points,
    const rawobs::RawObservationBook* rawBook = nullptr,
    const FieldReplayOptions& opts = {});

/// Finds the shot index in \p timeline corresponding to \p pointId, or -1 if absent.
[[nodiscard]] int FindFieldReplayShotByPointId(const FieldReplayTimeline& timeline, int pointId);

/// Finds the shot index in \p timeline closest to scrubber position \p fraction in [0, 1].
[[nodiscard]] int FindFieldReplayShotAtFraction(const FieldReplayTimeline& timeline, double fraction);

}  // namespace GoSurvey::Survey

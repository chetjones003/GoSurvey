#pragma once

/// Pipe run solid generation (GitHub issue #486 increment B1 / REQ-345), extended with automatic
/// bend filleting (increment B2 follow-up, user-requested 2026-09-17) and with a HOLLOW bore of a
/// stated wall thickness (D-2026-09-23-a, user-requested). Header-only so Catch2 can
/// cover the NPS lookup and the swept solids without GL, the same reason cadblock.hpp is.
///
/// A `CadPipeRun` (CadEntities.hpp) stores only its path and a nominal-size LABEL — never a
/// solid. This file is the one place that label becomes a physical radius and the path becomes a
/// swept pipe, so nothing else in the codebase invents a second NPS table, a second fillet-radius
/// formula, or a second sweep.

#include "CadEntities.hpp"
#include <GoSurvey/Geometry/brep.hpp>
#include <GoSurvey/Document/CadSolidPtr.hpp>
#include <GoSurvey/Math/ray3d.hpp>
#include <GoSurvey/Math/ucs.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

/// One entry of the standard NPS (nominal pipe size) table: the outer diameter a run of that size
/// is modelled at, and the **schedule 40** wall thickness used when the user does not state one
/// (D-2026-09-23-a). The OD is what the swept solid's outside comes from; the wall is what makes it
/// hollow, and is a DEFAULT here rather than a fact about the run — a run carries its own thickness
/// (`CadPipeRun::wallThicknessIn`), because a real line is specified by schedule or by wall, not by
/// size alone.
struct CadPipeNpsEntry {
  double nps;         ///< nominal size in inches, e.g. 4.0 for "4in"
  double odIn;        ///< outer diameter in inches
  double sch40WallIn; ///< schedule 40 wall thickness in inches (ASME B36.10M) — except 22in, see
                      ///< the note on \ref kCadPipeNpsTable
  const char* colorHex; ///< the size's default display colour, `#RRGGBB` (GitHub issue #564 §7)
};

/// Standard-wall NPS → OD + schedule-40 wall + default colour table for the sizes this codebase
/// models (issue #486; extended to 21 sizes by GitHub issue #564 §7 / REQ-353). Deliberately
/// exact-match only: a size the table does not carry is a SPEC GAP for the catalog, not something
/// to interpolate or guess.
///
/// **22in has no schedule 40** in ASME B36.10M (it goes Sch 30 0.500 → Sch 60 0.875), so its row
/// carries the STANDARD-weight wall, 0.375, instead (D-2026-09-28-i) — the only row where the
/// `sch40WallIn` column is not literally schedule 40.
///
/// The colour column IS the size palette (REQ-353, D-2026-09-28-i, issue #564 Q5 "built-in, one
/// table"): a new run is stamped with its size's colour, so a size and its colour live on one line
/// and cannot drift apart. It is a default, not a lock — the run's colour is an ordinary entity
/// colour afterwards, and an edit (or `ByLayer`) wins.
inline constexpr CadPipeNpsEntry kCadPipeNpsTable[] = {
    {0.5, 0.840, 0.109, "#FF3B30"},    // red
    {0.75, 1.050, 0.113, "#FF7A00"},   // orange
    {1.0, 1.315, 0.133, "#FFC400"},    // amber
    {1.25, 1.660, 0.140, "#E8E80F"},   // yellow
    {1.5, 1.900, 0.145, "#A8E00F"},    // yellow-green
    {2.0, 2.375, 0.154, "#2ECC40"},    // green
    {2.5, 2.875, 0.203, "#00C49A"},    // teal
    {3.0, 3.500, 0.216, "#00BCD4"},    // cyan
    {3.5, 4.000, 0.226, "#00A2FF"},    // azure
    {4.0, 4.500, 0.237, "#2D6CDF"},    // blue
    {5.0, 5.563, 0.258, "#5A4FE0"},    // indigo
    {6.0, 6.625, 0.280, "#8E44E0"},    // violet
    {8.0, 8.625, 0.322, "#C44FE0"},    // purple
    {10.0, 10.750, 0.365, "#E84393"},  // magenta
    {12.0, 12.750, 0.406, "#E0466B"},  // rose
    {14.0, 14.000, 0.438, "#A0522D"},  // sienna
    {16.0, 16.000, 0.500, "#C87137"},  // copper
    {18.0, 18.000, 0.562, "#8D6E63"},  // taupe
    {20.0, 20.000, 0.594, "#6C8EBF"},  // steel blue
    {22.0, 22.000, 0.375, "#B0A160"},  // olive — STD wall, B36.10M has no Sch 40 at 22in
    {24.0, 24.000, 0.688, "#B0B7C3"},  // light slate
};

/// Parses an NPS label like `"4in"` or `"1.5in"` into inches. Returns false for anything that
/// doesn't parse as `<number>in` (case-insensitive, optional whitespace before "in") — a label
/// like a raw fraction ("1/2in") is out of scope until the catalog work needs it (SPEC GAP, not
/// guessed here).
[[nodiscard]] inline bool CadParsePipeNominalSizeInches(std::string_view label, double* outInches) {
  if (!outInches)
    return false;
  size_t end = label.size();
  while (end > 0 && (label[end - 1] == ' ' || label[end - 1] == '\t'))
    --end;
  if (end < 3)
    return false;
  const char c0 = label[end - 2];
  const char c1 = label[end - 1];
  const bool hasIn = (c0 == 'i' || c0 == 'I') && (c1 == 'n' || c1 == 'N');
  if (!hasIn)
    return false;
  std::string numPart(label.substr(0, end - 2));
  while (!numPart.empty() && (numPart.back() == ' ' || numPart.back() == '\t'))
    numPart.pop_back();
  if (numPart.empty())
    return false;
  char* parseEnd = nullptr;
  const double v = std::strtod(numPart.c_str(), &parseEnd);
  if (parseEnd == numPart.c_str() || parseEnd != numPart.c_str() + numPart.size())
    return false;
  if (!(v > 0.0))
    return false;
  *outInches = v;
  return true;
}

/// Looks up a pipe run's `nominalSize` label in \ref kCadPipeNpsTable and returns its outer
/// diameter in FEET (drawing units, D-2026-09-12 decision 4 — NPS labels display in inches, run
/// geometry is in feet). Returns false (and leaves `*odFeet` untouched) for an unparsable label or
/// a size the table does not carry.
[[nodiscard]] inline bool CadPipeNominalOdFeet(std::string_view nominalSize, double* odFeet) {
  if (!odFeet)
    return false;
  double nps = 0.0;
  if (!CadParsePipeNominalSizeInches(nominalSize, &nps))
    return false;
  for (const CadPipeNpsEntry& e : kCadPipeNpsTable) {
    if (std::fabs(e.nps - nps) < 1e-9) {
      *odFeet = (e.odIn / 12.0);
      return true;
    }
  }
  return false;
}

/// The outside diameter \p run is drawn at, in feet: the one measured on a scan, or its size's. False (and `*odFeet`
/// untouched) for a size the table does not carry, measured or not: its parts and its wall are looked up by size.
[[nodiscard]] inline bool CadPipeRunOdFeet(const CadPipeRun& run, double* odFeet) {
  if (!CadPipeNominalOdFeet(run.nominalSize, odFeet))
    return false;
  if (run.measuredOdIn > 0.0)
    *odFeet = run.measuredOdIn / 12.0;
  return true;
}

/// Whether a part marked \p partSize goes on pipe of \p pipeSize. An unmarked part goes on any.
[[nodiscard]] inline bool CadPipeSizeSuits(std::string_view partSize, std::string_view pipeSize) {
  double part = 0.0;
  double pipe = 0.0;
  return partSize.empty() || (CadParsePipeNominalSizeInches(partSize, &part) &&
                              CadParsePipeNominalSizeInches(pipeSize, &pipe) && std::fabs(part - pipe) < 1e-9);
}

/// The table row for \p nominalSize (a label like `"4in"`), or nullptr for an unparsable label or a
/// size the table does not carry.
[[nodiscard]] inline const CadPipeNpsEntry* CadPipeNpsFind(std::string_view nominalSize) {
  double nps = 0.0;
  if (!CadParsePipeNominalSizeInches(nominalSize, &nps))
    return nullptr;
  for (const CadPipeNpsEntry& e : kCadPipeNpsTable) {
    if (std::fabs(e.nps - nps) < 1e-9)
      return &e;
  }
  return nullptr;
}

/// \p nominalSize's default display colour from the size palette (REQ-353), as the `#RRGGBB`
/// entity colour a new run is stamped with. Returns false (leaving `*outHex` untouched) for a size
/// the table does not carry — the run then keeps the ordinary new-entity colour, `ByLayer`.
[[nodiscard]] inline bool CadPipeNominalSizeColor(std::string_view nominalSize, std::string* outHex) {
  if (!outHex)
    return false;
  const CadPipeNpsEntry* e = CadPipeNpsFind(nominalSize);
  if (!e)
    return false;
  *outHex = e->colorHex;
  return true;
}

/// The label of a nominal size: "4in", "1.5in". Part names and lookups go by it.
[[nodiscard]] inline std::string CadPipeNpsLabel(double nps) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%gin", nps);
  return buf;
}

/// Every size the table carries, as the labels PIPERUN accepts ("0.5in, 0.75in, ... 24in") — read
/// from the table so the prompt's list cannot fall behind it.
[[nodiscard]] inline std::string CadPipeKnownNominalSizesText() {
  std::string out;
  for (const CadPipeNpsEntry& e : kCadPipeNpsTable) {
    if (!out.empty())
      out += ", ";
    out += CadPipeNpsLabel(e.nps);
  }
  return out;
}

/// The **schedule 40** wall thickness in INCHES for \p nominalSize — the wall `PIPERUN` offers when
/// the user presses Enter at its wall-thickness prompt, and the wall a run that carries none of its
/// own is built at (D-2026-09-23-a: a drawing saved before pipes were hollow becomes hollow at the
/// standard weight rather than staying a rod). Returns false for a label the NPS table does not
/// carry, exactly as \ref CadPipeNominalOdFeet does and for the same reason — a size this codebase
/// has no OD for has no wall either, and neither is guessed.
[[nodiscard]] inline bool CadPipeStandardWallThicknessInches(std::string_view nominalSize,
                                                             double* outInches) {
  if (!outInches)
    return false;
  double nps = 0.0;
  if (!CadParsePipeNominalSizeInches(nominalSize, &nps))
    return false;
  for (const CadPipeNpsEntry& e : kCadPipeNpsTable) {
    if (std::fabs(e.nps - nps) < 1e-9) {
      *outInches = e.sch40WallIn;
      return true;
    }
  }
  return false;
}

/// The wall thickness in FEET a \p run is actually built at: its own `wallThicknessIn` when it
/// states one, otherwise the schedule-40 default for its size. One place resolves this, so the
/// render path, the command's prompt and any report cannot disagree about how thick a given run is.
///
/// Refuses (leaving `*outFeet` untouched) a wall that is not a wall: zero or negative after the
/// default is applied, or one at least half the outside diameter — that leaves no bore, and a
/// "solid pipe" is not a thing this models. A refusal here refuses the whole run (REQ-201), the
/// same as an unresolvable size.
[[nodiscard]] inline bool CadPipeRunWallThicknessFeet(const CadPipeRun& run, double* outFeet) {
  if (!outFeet)
    return false;
  double odFeet = 0.0;
  if (!CadPipeRunOdFeet(run, &odFeet))
    return false;
  double wallIn = run.wallThicknessIn;
  if (!(wallIn > 0.0) && !CadPipeStandardWallThicknessInches(run.nominalSize, &wallIn))
    return false;
  const double wallFeet = wallIn / 12.0;
  if (!(wallFeet > 0.0) || !(wallFeet < odFeet * 0.5))
    return false;
  *outFeet = wallFeet;
  return true;
}

namespace cadpiperun_detail {

inline constexpr double kPi = 3.14159265358979323846;
inline constexpr double kDegToRad = kPi / 180.0;

/// Below this, a routed bend is treated as collinear (no fitting needed) rather than filleted to
/// the smallest standard angle — a click a fraction of a degree off straight should not sprout a
/// visible bend.
inline constexpr double kMinFilletTurnRad = 1.0 * kDegToRad;

/// Long-radius elbow takeoff (industry-standard formula, user-specified 2026-09-17): centreline
/// bend radius = 1.5 x nominal pipe size.
inline constexpr double kFilletTakeoffFactor = 1.5;

} // namespace cadpiperun_detail

/// Standard fitting bend angles a routed corner auto-fillets to (product decision, user-specified
/// 2026-09-17): the nearest of these, by absolute degree difference, is used for every bend
/// regardless of the corner's own exact clicked angle — the same "round to the nearest available
/// catalog part" a real pipefitter does.
inline constexpr double kCadPipeFilletStandardAnglesDeg[] = {90.0, 60.0, 45.0, 30.0, 22.5, 11.25};

/// Long-radius elbow takeoff radius in FEET (drawing units) for nominal size \p npsInches inches —
/// 1.5x the nominal size, the standard long-radius fitting formula.
[[nodiscard]] inline double CadPipeFilletRadiusFeet(double npsInches) {
  return (cadpiperun_detail::kFilletTakeoffFactor * npsInches) / 12.0;
}

/// Snaps a raw bend angle (radians) to the nearest entry of \ref kCadPipeFilletStandardAnglesDeg,
/// returned in radians.
[[nodiscard]] inline double CadPipeSnapFilletAngleRad(double rawAngleRad) {
  const double rawDeg = rawAngleRad / cadpiperun_detail::kDegToRad;
  double best = kCadPipeFilletStandardAnglesDeg[0];
  double bestDiff = std::fabs(rawDeg - best);
  for (double cand : kCadPipeFilletStandardAnglesDeg) {
    const double diff = std::fabs(rawDeg - cand);
    if (diff < bestDiff) {
      bestDiff = diff;
      best = cand;
    }
  }
  return best * cadpiperun_detail::kDegToRad;
}

/// A round pipe cross-section profile of \p radiusFt, centred at \p atPoint with its plane
/// perpendicular to \p tangentDir — the same "two opposite vertices, two half-turn arc edges" shape
/// `ExtrudeProfileFromSelection`'s own circle branch builds (CadCommands.cpp), which is what a
/// `brep::Sweep`/`brep::Extrude` profile requires (REQ-314/315). The profile's own world position
/// is a placement convenience only — `brep::Sweep` re-derives every ring from the path, never the
/// profile's original location (see `SweepFrameAt`), so any point on the path would do equally
/// well; the path start is simplest to reason about.
[[nodiscard]] inline bool CadBuildPipeProfile(double radiusFt, const ray3d::Vec3& atPoint,
                                              const ray3d::Vec3& tangentDir, brep::Profile* out) {
  if (!out || !(radiusFt > 0.0))
    return false;
  ucs::Ucs plane;
  if (!ucs::FromNormal(atPoint, tangentDir, &plane))
    return false;
  out->plane = plane;
  out->vertices = {ucs::UcsToWorld(plane, ray3d::Vec3{radiusFt, 0.0, 0.0}),
                   ucs::UcsToWorld(plane, ray3d::Vec3{-radiusFt, 0.0, 0.0})};
  brep::ProfileEdge e;
  e.arc = true;
  e.centre = atPoint;
  e.sweep = cadpiperun_detail::kPi;
  out->edges = {e, e};
  return true;
}

/// The way through every one of \p corners, turning by the real angle at each (ADR 0028): as \p bendRadius says where there
/// is room for it, and tighter where the straights are too short. False for a run that doubles back on itself, or one
/// with two corners in one place.
[[nodiscard]] inline bool CadBuildExactSweepPath(const std::vector<ray3d::Vec3>& corners, double bendRadius,
                                                 brep::SweepPath* out, ray3d::Vec3* startTangent, ray3d::Vec3* endTangent) {
  // A turn slighter than this cannot be told from straight; a sweep needs its pieces to be tangent.
  constexpr double kStraightRad = 1e-5;
  const std::size_t n = corners.size();
  if (n < 2 || !(bendRadius > 0.0))
    return false;
  std::vector<ray3d::Vec3> dir(n - 1);
  std::vector<double> length(n - 1), turn(n, 0.0), back(n, 0.0);  // back: from the corner to where its bend starts and ends
  for (std::size_t i = 0; i + 1 < n; ++i) {
    const ray3d::Vec3 d = ray3d::Sub(corners[i + 1], corners[i]);
    length[i] = ray3d::Length(d);
    if (!(length[i] > 1e-9))
      return false;
    dir[i] = ray3d::Scale(d, 1.0 / length[i]);
  }
  for (std::size_t i = 1; i + 1 < n; ++i) {
    turn[i] = std::atan2(ray3d::Length(ray3d::Cross(dir[i - 1], dir[i])), ray3d::Dot(dir[i - 1], dir[i]));
    if (turn[i] > 175.0 * cadpiperun_detail::kDegToRad)
      return false;
    back[i] = turn[i] > kStraightRad ? bendRadius * std::tan(0.5 * turn[i]) : 0.0;
  }
  // Bends that want more than the straight between them share it as they would have used it.
  std::vector<double> room(n, 1.0);
  for (std::size_t i = 0; i + 1 < n; ++i)
    if (const double wanted = back[i] + back[i + 1]; wanted > length[i]) {
      room[i] = std::min(room[i], length[i] / wanted);
      room[i + 1] = std::min(room[i + 1], length[i] / wanted);
    }
  std::vector<ray3d::Vec3> points{corners[0]};
  std::vector<brep::SweepSegment> segments;
  const auto straightTo = [&](const ray3d::Vec3& p) {
    if (ray3d::Length(ray3d::Sub(p, points.back())) > 1e-7) {
      points.push_back(p);
      segments.push_back(brep::SweepSegment{});
    }
  };
  for (std::size_t i = 1; i + 1 < n; ++i) {
    if (!(turn[i] > kStraightRad)) {
      straightTo(corners[i]);
      continue;
    }
    const double tangent = back[i] * room[i], radius = tangent / std::tan(0.5 * turn[i]);
    if (!(tangent > 1e-9))
      return false;
    straightTo(ray3d::Sub(corners[i], ray3d::Scale(dir[i - 1], tangent)));
    brep::SweepSegment bend;
    bend.arc = true;
    bend.normal = ray3d::Normalize(ray3d::Cross(dir[i - 1], dir[i]));
    bend.centre = ray3d::Add(points.back(), ray3d::Scale(ray3d::Cross(bend.normal, dir[i - 1]), radius));
    bend.sweep = turn[i];
    points.push_back(ray3d::Add(corners[i], ray3d::Scale(dir[i], tangent)));
    segments.push_back(bend);
  }
  straightTo(corners[n - 1]);
  if (points.size() < 2)
    return false;
  *startTangent = dir.front();
  *endTangent = dir.back();
  out->points = std::move(points);
  out->segments = std::move(segments);
  return true;
}

/// Builds ONE swept pipe solid for \p run's entire path, with an automatic fillet at every
/// direction change greater than \ref cadpiperun_detail::kMinFilletTurnRad: the corner's bend
/// radius is the long-radius elbow takeoff (\ref CadPipeFilletRadiusFeet, 1.5x nominal size), its
/// SWEEP ANGLE is snapped to the nearest standard fitting (\ref CadPipeSnapFilletAngleRad) — not
/// the corner's own exact clicked angle — because a round-pipe sweep cannot mitre an untreated
/// sharp corner at all (`brep::Sweep`'s mitre path is polygonal-profile only) and because that is
/// literally what was asked for: route to the nearest AVAILABLE catalog fitting, the way a real
/// pipefitter does, rather than to an arbitrary angle no elbow is stocked in.
///
/// **A snapped angle cannot also hit the exact clicked vertex.** Each corner turns from the
/// direction the pipe is ACTUALLY travelling (which already carries any upstream snapping error)
/// toward the ORIGINAL next-vertex direction, by the SNAPPED amount — so a route with several
/// close-together bends can drift visibly from the clicked polyline, and the run's own endpoint may
/// land near, not exactly on, the last clicked point. This is the honest, stated consequence of
/// snapping to a small angle set, not a bug: the alternative (hitting every vertex exactly) needs
/// an off-angle, non-catalog fitting at every bend, which defeats the point of snapping at all.
///
/// A corner whose fillet cannot fit — the tangent setback needed would eat more than roughly half
/// of an adjoining leg — refuses the WHOLE run rather than silently drawing an overlapping or
/// truncated bend (REQ-201): route with more spacing around a tight corner, or accept the nearest
/// smaller standard angle by routing a second, shallower bend instead.
///
/// A run with \ref CadPipeRun::exactBends keeps its own angles and passes through every vertex (\ref CadBuildExactSweepPath).
///
/// Split out of \ref CadBuildPipeRunSweptSolid (rather than duplicated) so a connection-port query
/// (\ref CadPipeRunEndPorts) reads EXACTLY the same geometry that gets rendered — no second path
/// computation to ever drift out of sync with the first.
[[nodiscard]] inline bool CadBuildPipeRunSweepPath(const CadPipeRun& run, brep::SweepPath* outPath,
                                                    double* outPipeRadius, ray3d::Vec3* outStartTangent,
                                                    ray3d::Vec3* outEndTangent) {
  if (!outPath || !outPipeRadius || !outStartTangent || !outEndTangent)
    return false;
  double npsIn = 0.0;
  if (!CadParsePipeNominalSizeInches(run.nominalSize, &npsIn))
    return false;
  double odFeet = 0.0;
  if (!CadPipeRunOdFeet(run, &odFeet))
    return false;
  const double pipeRadius = odFeet * 0.5;
  if (!(pipeRadius > 0.0))
    return false;
  const double bendRadiusNominal = CadPipeFilletRadiusFeet(npsIn);

  const size_t nVerts = run.vertsXyz.size() / 3;
  if (nVerts < 2)
    return false;

  std::vector<ray3d::Vec3> v(nVerts);
  for (size_t i = 0; i < nVerts; ++i)
    v[i] = ray3d::Vec3{run.vertsXyz[i * 3 + 0], run.vertsXyz[i * 3 + 1], run.vertsXyz[i * 3 + 2]};

  if (run.exactBends) {
    *outPipeRadius = pipeRadius;
    return CadBuildExactSweepPath(v, run.bendRadiusFt > 0.0 ? run.bendRadiusFt : bendRadiusNominal, outPath,
                                  outStartTangent, outEndTangent);
  }

  std::vector<double> legLen(nVerts - 1);
  std::vector<ray3d::Vec3> legDir(nVerts - 1);
  for (size_t i = 0; i + 1 < nVerts; ++i) {
    const ray3d::Vec3 d = ray3d::Sub(v[i + 1], v[i]);
    legLen[i] = ray3d::Length(d);
    if (!(legLen[i] > 1e-9))
      return false;  // coincident vertices — no segment to sweep
    legDir[i] = ray3d::Scale(d, 1.0 / legLen[i]);
  }

  std::vector<ray3d::Vec3> pathPoints;
  std::vector<brep::SweepSegment> pathSegments;
  ray3d::Vec3 curPoint = v[0];
  ray3d::Vec3 curDir = legDir[0];
  pathPoints.push_back(curPoint);

  for (size_t i = 1; i + 1 < nVerts; ++i) {
    const ray3d::Vec3 dOutTarget = legDir[i];
    const double cosA = std::clamp(ray3d::Dot(curDir, dOutTarget), -1.0, 1.0);
    const double turnRad = std::acos(cosA);
    if (turnRad < cadpiperun_detail::kMinFilletTurnRad)
      continue;  // collinear enough to pass straight through — no fitting needed here

    const ray3d::Vec3 rawAxis = ray3d::Cross(curDir, dOutTarget);
    const double axisLen = ray3d::Length(rawAxis);
    if (axisLen < 1e-9)
      return false;  // a reversal has no well-defined bend plane; refuse rather than guess one
    const ray3d::Vec3 planeNormal = ray3d::Scale(rawAxis, 1.0 / axisLen);

    const double snappedRad = CadPipeSnapFilletAngleRad(turnRad);
    const double tanHalf = std::tan(snappedRad * 0.5);
    if (!(tanHalf > 1e-9))
      return false;
    const double idealTangent = bendRadiusNominal * tanHalf;
    // The available budget on each side, read from the ORIGINAL vertex spacing (an approximation —
    // see the function's own doc comment on drift): half of each adjoining leg, so two fillets
    // sharing one leg can never together claim more than the whole of it.
    const double availIn = ray3d::Length(ray3d::Sub(v[i], curPoint));
    const double availOut = legLen[i];
    const double maxTangent = 0.49 * std::min(availIn, availOut);
    const double tangentLen = std::min(idealTangent, maxTangent);
    if (!(tangentLen > 1e-6))
      return false;  // too tight to fillet at all — refuse the whole run rather than fake a corner
    const double effectiveRadius = tangentLen / tanHalf;

    const double straightLen = availIn - tangentLen;
    if (straightLen > 1e-9) {
      curPoint = ray3d::Add(curPoint, ray3d::Scale(curDir, straightLen));
      pathPoints.push_back(curPoint);
      pathSegments.push_back(brep::SweepSegment{});  // arc=false: straight
    }

    const ray3d::Vec3 inward = ray3d::Normalize(ray3d::Cross(planeNormal, curDir));
    const ray3d::Vec3 centre = ray3d::Add(curPoint, ray3d::Scale(inward, effectiveRadius));
    const ray3d::Vec3 r0 = ray3d::Sub(curPoint, centre);
    const ray3d::Vec3 r1 = ray3d::RotateVectorAboutAxis(r0, planeNormal, snappedRad);
    const ray3d::Vec3 arcEnd = ray3d::Add(centre, r1);
    const ray3d::Vec3 exitDir = ray3d::RotateVectorAboutAxis(curDir, planeNormal, snappedRad);

    brep::SweepSegment arcSeg;
    arcSeg.arc = true;
    arcSeg.centre = centre;
    arcSeg.normal = planeNormal;
    arcSeg.sweep = snappedRad;
    pathPoints.push_back(arcEnd);
    pathSegments.push_back(arcSeg);

    curPoint = arcEnd;
    curDir = exitDir;
  }

  // Final straight run to the last vertex, along the CURRENT (possibly bend-rotated) direction —
  // the endpoint is wherever that direction actually leads, not necessarily bit-identical to
  // v.back(), for the reason the function's own doc comment states.
  const double finalLen = ray3d::Length(ray3d::Sub(v[nVerts - 1], curPoint));
  if (finalLen > 1e-9) {
    curPoint = ray3d::Add(curPoint, ray3d::Scale(curDir, finalLen));
    pathPoints.push_back(curPoint);
    pathSegments.push_back(brep::SweepSegment{});
  }

  if (pathPoints.size() < 2)
    return false;

  *outPipeRadius = pipeRadius;
  *outStartTangent = legDir[0];
  *outEndTangent = curDir;
  outPath->points = std::move(pathPoints);
  outPath->segments = std::move(pathSegments);
  return true;
}

/// Builds \p run's swept pipe solid — a **hollow** one (D-2026-09-23-a): the wall between the
/// nominal OD and a bore that much smaller, so a cut or an end shows the wall the way a real pipe
/// does and the volume is the pipe's own, not a rod's. The wall comes from
/// \ref CadPipeRunWallThicknessFeet (the run's own, or schedule 40 for its size). Auto-filleted at
/// every real bend over \ref cadpiperun_detail::kMinFilletTurnRad — see
/// \ref CadBuildPipeRunSweepPath for the marching algorithm. A run with fewer than 2 vertices, an
/// unresolvable nominal size, a wall that leaves no bore, or a corner that cannot be filleted
/// contributes nothing (REQ-201: nothing invalid is ever stored).
///
/// **A snapped angle cannot also hit the exact clicked vertex.** Each corner turns from the
/// direction the pipe is ACTUALLY travelling (which already carries any upstream snapping error)
/// toward the ORIGINAL next-vertex direction, by the SNAPPED amount — so a route with several
/// close-together bends can drift visibly from the clicked polyline, and the run's own endpoint may
/// land near, not exactly on, the last clicked point. This is the honest, stated consequence of
/// snapping to a small angle set, not a bug: the alternative (hitting every vertex exactly) needs
/// an off-angle, non-catalog fitting at every bend, which defeats the point of snapping at all.
///
/// A corner whose fillet cannot fit — the tangent setback needed would eat more than roughly half
/// of an adjoining leg — refuses the WHOLE run rather than silently drawing an overlapping or
/// truncated bend (REQ-201): route with more spacing around a tight corner, or accept the nearest
/// smaller standard angle by routing a second, shallower bend instead.
[[nodiscard]] inline bool CadBuildPipeRunSweptSolid(const CadPipeRun& run, brep::Solid* out) {
  if (!out)
    return false;
  brep::SweepPath path;
  double pipeRadius = 0.0;
  ray3d::Vec3 startTangent{};
  ray3d::Vec3 endTangent{};
  if (!CadBuildPipeRunSweepPath(run, &path, &pipeRadius, &startTangent, &endTangent))
    return false;

  double wallFeet = 0.0;
  if (!CadPipeRunWallThicknessFeet(run, &wallFeet))
    return false;
  const double boreRadius = pipeRadius - wallFeet;
  if (!(boreRadius > 0.0))
    return false;  // guarded by CadPipeRunWallThicknessFeet; belt and braces before the kernel call

  brep::Profile outerProfile;
  if (!CadBuildPipeProfile(pipeRadius, path.points[0], startTangent, &outerProfile))
    return false;
  brep::Profile boreProfile;
  if (!CadBuildPipeProfile(boreRadius, path.points[0], startTangent, &boreProfile))
    return false;

  brep::Problem why = brep::Problem::Ok;
  return brep::SweepTube(outerProfile, boreProfile, path, brep::SweepOptions{}, out, &why);
}

/// A pipe run's own "pipe end" connection point (user-specified 2026-09-17): the centre of the
/// pipe's actual end FACE — not necessarily the raw clicked vertex, since fillet-angle snapping can
/// move it slightly (see \ref CadBuildPipeRunSweepPath) — with an outward unit normal pointing AWAY
/// from the pipe, matching the sense `CadBlockConnection::nx/ny/nz` and `FindNearestPipeEndpoint`'s
/// own bare-line endpoints already use (CadBlocks.cpp), so a fitting orienting against one behaves
/// identically to orienting against the other.
struct CadPipeRunEndPort {
  ray3d::Vec3 point;
  ray3d::Vec3 outwardNormal;
};

/// Computes \p run's two end ports. Returns false for the same reasons the swept solid itself would
/// refuse to build — reading the SAME path computation (\ref CadBuildPipeRunSweepPath), so a port
/// this reports always matches where the rendered pipe actually ends, never a second, independently
/// (and potentially inconsistently) derived answer.
[[nodiscard]] inline bool CadPipeRunEndPorts(const CadPipeRun& run, CadPipeRunEndPort* start,
                                             CadPipeRunEndPort* end) {
  if (!start || !end)
    return false;
  brep::SweepPath path;
  double pipeRadius = 0.0;
  ray3d::Vec3 startTangent{};
  ray3d::Vec3 endTangent{};
  if (!CadBuildPipeRunSweepPath(run, &path, &pipeRadius, &startTangent, &endTangent))
    return false;
  if (path.points.size() < 2)
    return false;
  start->point = path.points.front();
  start->outwardNormal = ray3d::Normalize(ray3d::Scale(startTangent, -1.0));
  end->point = path.points.back();
  end->outwardNormal = ray3d::Normalize(endTangent);
  return true;
}

/// \p run's true centreline length (issue #486, hover/Properties follow-up) — the ACTUAL built path
/// (straight legs + fillet arcs), reading the same \ref CadBuildPipeRunSweepPath geometry
/// everything else in this file does, not a straight-line sum over the raw clicked vertices (which
/// would overstate it: a fillet always shortens the straight run on both sides of a bend by more
/// than the arc itself adds back). Returns false for the same reasons the swept solid would refuse.
[[nodiscard]] inline bool CadPipeRunLength(const CadPipeRun& run, double* outLength) {
  if (!outLength)
    return false;
  brep::SweepPath path;
  double pipeRadius = 0.0;
  ray3d::Vec3 startTangent{};
  ray3d::Vec3 endTangent{};
  if (!CadBuildPipeRunSweepPath(run, &path, &pipeRadius, &startTangent, &endTangent))
    return false;
  double total = 0.0;
  for (size_t i = 0; i + 1 < path.points.size(); ++i) {
    const brep::SweepSegment& seg = path.segments[i];
    if (seg.arc) {
      const double r = ray3d::Length(ray3d::Sub(path.points[i], seg.centre));
      total += r * std::fabs(seg.sweep);
    } else {
      total += ray3d::Length(ray3d::Sub(path.points[i + 1], path.points[i]));
    }
  }
  *outLength = total;
  return true;
}

/// Builds \p run's swept pipe solid (auto-filleted at every real bend, \ref
/// CadBuildPipeRunSweptSolid) and appends it to \p out (does not clear it first; always at most one
/// element on success). A run with fewer than 2 vertices, an unresolvable nominal size, or a corner
/// that cannot be filleted (see \ref CadBuildPipeRunSweptSolid) contributes nothing — the caller
/// sees an empty append rather than a crash or an invalid/self-intersecting solid, consistent with
/// REQ-201 (nothing invalid is ever stored). Returns true iff a solid was appended. Kept as a
/// vector-appending function (rather than returning one `CadSolidPtr` directly) because every
/// caller — `RebuildPipeRunWorldSolids`, the rubber preview, the PIPERUN command — already expects
/// this shape from increment B1, and a run building to more than one solid remains a live
/// possibility for a future increment (e.g. an unfillable corner that still builds the two straight
/// legs either side of it, kept open for now rather than pre-committed to).
[[nodiscard]] inline bool CadBuildPipeRunSolids(const CadPipeRun& run, std::vector<CadSolidPtr>* out) {
  if (!out)
    return false;
  brep::Solid solid;
  if (!CadBuildPipeRunSweptSolid(run, &solid))
    return false;
  out->push_back(std::make_shared<const brep::Solid>(std::move(solid)));
  return true;
}

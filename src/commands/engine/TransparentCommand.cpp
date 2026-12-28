#include "engine/TransparentCommand.hpp"

#include "CadCommands.hpp"
#include "CadCoordinateFrame.hpp"
#include "draw/CadDrawSessions.hpp"

#include <GoSurvey/Core/StringUtil.hpp>
#include <GoSurvey/Survey/CoordinateSystems.hpp>
#include <GoSurvey/Survey/SurveyCalc.hpp>
#include <GoSurvey/Survey/TransparentMath.hpp>
#include <GoSurvey/Terrain/tinbuild.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <sstream>

namespace stepengine {

namespace {

namespace stmath = survey::transparent;

constexpr double kPi = 3.14159265358979323846;

std::string Upper(const std::string& s) {
  std::string out = s;
  for (char& c : out)
    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
  return out;
}

bool ParseDouble(const std::string& raw, double* out) {
  const std::string s = StringUtil::trimCopy(raw);
  if (s.empty() || !out) return false;
  char* end = nullptr;
  const double v = std::strtod(s.c_str(), &end);
  if (!end || *end != '\0' || !std::isfinite(v)) return false;
  *out = v;
  return true;
}

std::string FormatNum(double v, int decimals = 2) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.*f", decimals, v);
  return std::string(buf);
}

/// Resolves the active parent command's anchor/base point in local XY + world Z, if any.
bool ParentBaseLocal(const AppCommandState& st, ray3d::Vec3* outLocal) {
  if (!st.activeSession || !outLocal) return false;
  const StepDynInputSpec dyn = st.activeSession->currentStep(st).dynInput;
  if (!dyn.haveBase) return false;
  if (dyn.baseIsWorld) {
    double lx = 0.0, ly = 0.0;
    CadCoord::LocalFromWorld(st, dyn.basePoint.x, dyn.basePoint.y, &lx, &ly);
    *outLocal = {lx, ly, dyn.basePoint.z};
  } else {
    *outLocal = dyn.basePoint;
  }
  return true;
}

/// Resolves the previous segment direction (prev -> current) for 'DD deflection or 'AD auto-backsight.
bool ParentIncomingSegmentLocal(const AppCommandState& st, ray3d::Vec3* outPrev, ray3d::Vec3* outCurr) {
  if (!outPrev || !outCurr) return false;
  if (const auto* pl = st.sessionAs<PolylineSession>(); pl && pl->draftVerts.size() >= 6) {
    const std::size_t n = pl->draftVerts.size();
    *outPrev = {pl->draftVerts[n - 6], pl->draftVerts[n - 5], pl->draftVerts[n - 4]};
    *outCurr = {pl->draftVerts[n - 3], pl->draftVerts[n - 2], pl->draftVerts[n - 1]};
    return true;
  }
  if (const auto* ln = st.sessionAs<LineSession>(); ln && ln->draftSegments > 0 && st.drawing.lineCount() > 0) {
    const CadLineRecord last = st.drawing.line(st.drawing.lineCount() - 1);
    *outPrev = {last.x0, last.y0, last.z0};
    *outCurr = {last.x1, last.y1, last.z1};
    return true;
  }
  return false;
}

/// Fills live closure stats when chaining inside PolylineSession.
void PopulateClosurePreview(const AppCommandState& st, const ray3d::Vec3* pendingTarget,
                            TransparentPreview* out) {
  if (!out) return;
  const auto* pl = st.sessionAs<PolylineSession>();
  if (!pl || pl->draftVerts.size() < 6) return;
  const std::size_t vertCount = pl->draftVerts.size() / 3;
  const ray3d::Vec3 pob{pl->draftVerts[0], pl->draftVerts[1], pl->draftVerts[2]};
  double perim = 0.0;
  for (std::size_t i = 1; i < vertCount; ++i) {
    const double dx = pl->draftVerts[i * 3] - pl->draftVerts[(i - 1) * 3];
    const double dy = pl->draftVerts[i * 3 + 1] - pl->draftVerts[(i - 1) * 3 + 1];
    perim += std::hypot(dx, dy);
  }
  ray3d::Vec3 endPt{pl->draftVerts[(vertCount - 1) * 3], pl->draftVerts[(vertCount - 1) * 3 + 1],
                    pl->draftVerts[(vertCount - 1) * 3 + 2]};
  int segs = static_cast<int>(vertCount) - 1;
  if (pendingTarget) {
    perim += std::hypot(pendingTarget->x - endPt.x, pendingTarget->y - endPt.y);
    endPt = *pendingTarget;
    ++segs;
  }
  out->hasClosure = true;
  out->pobLocal = pob;
  out->closureDist = std::hypot(endPt.x - pob.x, endPt.y - pob.y);
  out->perimeter = perim;
  out->segmentCount = segs;
}

/// Returns the drawing's active combined scale factor (CSF) if configured, else 1.0.
double ActiveCombinedScaleFactor(const AppCommandState& st) {
  const DrawingSettings& ds = st.drawing.drawingSettings;
  if (!ds.transform.apply && ds.zoneCode.empty()) return 1.0;
  const DrawingTransformFactors f = ResolveDrawingTransform(ds, st.drawing.drawingInsUnits, true);
  if (f.ok && f.transformOk && std::isfinite(f.combined) && f.combined > 0.0)
    return f.combined;
  if (std::isfinite(ds.transform.userScaleFactor) && ds.transform.userScaleFactor > 0.0)
    return ds.transform.userScaleFactor;
  return 1.0;
}

/// Converts a ground distance to drawing distance when groundMode is enabled.
double ScaleGroundToDrawing(double dist, bool groundMode, double csf) {
  if (!groundMode || !std::isfinite(csf) || csf <= 0.0) return dist;
  return dist * csf;
}

/// Finds the nearest SurveyPoint to local (lx, ly) within tolerance, or -1.
int FindNearestSurveyPoint(const AppCommandState& st, double lx, double ly, double maxDist = 1e30) {
  int best = -1;
  double bestD = maxDist;
  for (std::size_t i = 0; i < st.drawing.surveyPoints.size(); ++i) {
    const SurveyPoint& sp = st.drawing.surveyPoints[i];
    const double d = std::hypot(sp.easting - lx, sp.northing - ly);
    if (d < bestD) {
      bestD = d;
      best = static_cast<int>(i);
    }
  }
  return best;
}

/// Finds a SurveyPoint by numeric id.
const SurveyPoint* FindSurveyPointById(const AppCommandState& st, int id) {
  for (const SurveyPoint& sp : st.drawing.surveyPoints) {
    if (sp.id == id) return &sp;
  }
  return nullptr;
}

/// Samples the first built TIN surface (or index \p surfIdx) at local (lx, ly).
bool SampleSurfaceElevation(const AppCommandState& st, int surfIdx, double lx, double ly, double* outZ,
                            std::string* outName = nullptr) {
  if (!outZ || st.drawing.cadSurfaces.empty()) return false;
  auto tryIdx = [&](int idx) -> bool {
    if (idx < 0 || static_cast<std::size_t>(idx) >= st.drawing.cadSurfaces.size()) return false;
    const CadSurface& s = st.drawing.cadSurfaces[static_cast<std::size_t>(idx)];
    if (!s.tin || s.tin->indices.empty()) return false;
    double z = 0.0;
    if (!TinElevationAt(s.tin->vertsXyz, s.tin->indices, lx, ly, &z)) return false;
    *outZ = z;
    if (outName) *outName = s.name;
    return true;
  };
  if (surfIdx >= 0) return tryIdx(surfIdx);
  for (int i = 0; i < static_cast<int>(st.drawing.cadSurfaces.size()); ++i) {
    if (tryIdx(i)) return true;
  }
  return false;
}

/// Finds the nearest alignment to local (lx, ly).
int FindNearestAlignment(const AppCommandState& st, double lx, double ly) {
  int best = -1;
  double bestDist = std::numeric_limits<double>::max();
  for (std::size_t i = 0; i < st.drawing.alignments.size(); ++i) {
    const alignment::Alignment& al = st.drawing.alignments[i];
    if (al.Entities().empty()) continue;
    const alignment::StationOffset so = al.GetStationOffset(lx, ly);
    const double d = std::fabs(so.offset);
    if (d < bestDist) {
      bestDist = d;
      best = static_cast<int>(i);
    }
  }
  return best;
}

/// Parses "a,b[,c]" or "a b [c]" into 2 or 3 doubles.
bool ParseTwoOrThreeDoubles(const std::string& raw, double* a, double* b, double* c, bool* hasC) {
  std::string work = raw;
  for (char& ch : work)
    if (ch == ',') ch = ' ';
  std::istringstream iss(work);
  std::vector<double> vals;
  std::string tok;
  while (iss >> tok) {
    double v = 0.0;
    if (!ParseDouble(tok, &v)) return false;
    vals.push_back(v);
  }
  if (vals.size() < 2 || vals.size() > 3) return false;
  *a = vals[0];
  *b = vals[1];
  if (hasC) *hasC = (vals.size() == 3);
  if (c && vals.size() == 3) *c = vals[2];
  return true;
}

// ---------------------------------------------------------------------------
// Catalog
// ---------------------------------------------------------------------------

const std::vector<TransparentCommandInfo>& Catalog() {
  static const std::vector<TransparentCommandInfo> kCatalog = {
      // Direction & Traverse
      {"'BD", "Bearing & Distance", "Direction",
       "Quadrant (1-4) + bearing + distance, or one-shot N45.3015E 125.5",
       TransparentTarget::Point, true},
      {"'AD", "Angle & Distance", "Direction",
       "Turned horizontal angle Right/Left from backsight + distance",
       TransparentTarget::Point, true},
      {"'SS", "Side Shot", "Direction",
       "Fixed occupied + backsight for rapid radial angle & distance shots",
       TransparentTarget::Point, true},
      {"'ZD", "Azimuth & Distance", "Direction",
       "Azimuth clockwise from North + horizontal distance",
       TransparentTarget::Point, true},
      {"'DD", "Deflection & Distance", "Direction",
       "Deflection angle Right/Left from previous segment + distance",
       TransparentTarget::Point, true},
      // Coordinates & Elevation
      {"'NE", "Northing / Easting", "Coords",
       "Surveyor N, E [, Z] coordinate entry",
       TransparentTarget::Point, true},
      {"'GN", "Grid Northing / Easting", "Coords",
       "Projected CRS Grid N, E [, Z] converted to drawing frame",
       TransparentTarget::Point, true},
      {"'LL", "Latitude / Longitude", "Coords",
       "Geographic Lat, Lon (decimal or DMS) via active CRS",
       TransparentTarget::Point, true},
      {"'SE", "Surface Elevation", "Elevation",
       "Pick or type XY and pull Z live from TIN surface (+ optional offset)",
       TransparentTarget::Point, true},
      {"'GR", "Grade / Slope", "Elevation",
       "Set next point Z by % grade (2.5%) or H:V slope (3:1) from last point",
       TransparentTarget::Point, true},
      // COGO Points & Alignments
      {"'PN", "Point Number", "Points",
       "COGO point number, comma list, or range (e.g. 101-106 or 101-150 EP)",
       TransparentTarget::Point, true},
      {"'PA", "Point Name", "Points",
       "Find COGO point by description / name prefix",
       TransparentTarget::Point, true},
      {"'PO", "Point Object", "Points",
       "Pick any COGO point to feed its exact 3D N, E, Z",
       TransparentTarget::Point, true},
      {"'SO", "Station & Offset", "Alignment",
       "Alignment station + signed offset (e.g. 12+50 -25 for 25' LT)",
       TransparentTarget::Point, true},
      // COGO Intersections
      {"'BI", "Bearing-Bearing Intersect", "COGO",
       "Intersection of two bearing rays (P1 + B1, P2 + B2)",
       TransparentTarget::Point, false},
      {"'DI", "Distance-Distance Intersect", "COGO",
       "Intersection of two distances from control points (flip with F)",
       TransparentTarget::Point, false},
      {"'BDX", "Bearing-Distance Intersect", "COGO",
       "Intersection of a bearing ray and a distance circle (flip with F)",
       TransparentTarget::Point, false},
      // Value Matchers & Inline Calculator
      {"'CAL", "Inline Calculator", "Calc",
       "Evaluate math/vector/snap expression (e.g. end + cen + int + [0,1,0])",
       TransparentTarget::Any, false},
      {"'ML", "Match Length", "Match",
       "Click a line or polyline segment to inject its length into a distance prompt",
       TransparentTarget::Distance, false},
      {"'MR", "Match Radius", "Match",
       "Click an arc or circle to inject its radius into a distance/radius prompt",
       TransparentTarget::Distance, false},
  };
  return kCatalog;
}

const TransparentCommandInfo& InfoByCode(const char* code) {
  for (const auto& c : Catalog()) {
    if (std::string(c.code) == code) return c;
  }
  return Catalog().front();
}

// ---------------------------------------------------------------------------
// 1. 'BD — Bearing & Distance
// ---------------------------------------------------------------------------

class BearingDistanceSession final : public TransparentSession {
 public:
  enum class Phase : std::uint8_t { NeedOrigin, NeedQuadrantOrOneShot, NeedBearing, NeedDistance };

  explicit BearingDistanceSession(const AppCommandState& st) {
    if (ParentBaseLocal(st, &origin_)) {
      hasOrigin_ = true;
      phase_ = Phase::NeedQuadrantOrOneShot;
    } else {
      phase_ = Phase::NeedOrigin;
    }
    csf_ = ActiveCombinedScaleFactor(st);
    groundMode_ = st.drawing.drawingSettings.transform.apply;
    ddmmss_ = st.angleInputDdmmss;
  }

  const TransparentCommandInfo& info() const override { return InfoByCode("'BD"); }

  std::string prompt(const AppCommandState&) const override {
    switch (phase_) {
      case Phase::NeedOrigin:
        return "'BD — Pick start/occupied point (Esc to exit):";
      case Phase::NeedQuadrantOrOneShot:
        return "'BD — Quadrant (1=NE 2=SE 3=SW 4=NW) or N45.3015E 125.5 [Reverse/Grid/Dms/Close]:";
      case Phase::NeedBearing:
        return "'BD — Bearing angle in Q" + std::to_string(quadrant_) +
               (ddmmss_ ? " (DD.MMSS)" : " (decimal deg)") + " [Reverse/Dms]:";
      case Phase::NeedDistance:
        return "'BD — Distance along " + stmath::FormatBearingDms(azimuthDeg_) +
               (groundMode_ ? " (Ground)" : "") + " [Reverse/Grid]:";
    }
    return "'BD — Bearing & Distance:";
  }

  StepClickRoute clickRoute(const AppCommandState&) const override {
    return StepClickRoute::SnappedPointPick;
  }

  TransparentStepOutput onText(AppCommandState& st, const std::string& line,
                               std::vector<std::string>& log) override {
    TransparentStepOutput out;
    const std::string u = Upper(line);
    if (u == "G" || u == "GRID" || u == "GROUND") {
      groundMode_ = !groundMode_;
      csf_ = ActiveCombinedScaleFactor(st);
      log.push_back(std::string("'BD — Distance mode: ") +
                    (groundMode_ ? ("GROUND (CSF " + FormatNum(csf_, 7) + ")") : "GRID (1.0)"));
      out.handled = true;
      return out;
    }
    if (u == "D" || u == "DMS" || u == "DEC") {
      ddmmss_ = !ddmmss_;
      log.push_back(std::string("'BD — Angle entry: ") + (ddmmss_ ? "DD.MMSS" : "Decimal degrees"));
      out.handled = true;
      return out;
    }
    if (u == "C" || u == "CLOSE") {
      out.handled = true;
      out.closeToStart = true;
      out.exitTransparent = true;
      return out;
    }
    if (u == "R" || u == "REV" || u == "REVERSE") {
      if (phase_ == Phase::NeedDistance) {
        azimuthDeg_ = stmath::NormalizeAzimuthDeg(azimuthDeg_ + 180.0);
        quadrant_ = ((quadrant_ + 1) % 4) + 1;
        log.push_back("'BD — Reversed bearing to " + stmath::FormatBearingDms(azimuthDeg_) + ".");
      } else if (quadrant_ >= 1 && quadrant_ <= 4) {
        quadrant_ = ((quadrant_ + 1) % 4) + 1;
        log.push_back("'BD — Reversed quadrant to Q" + std::to_string(quadrant_) + ".");
      } else {
        log.push_back("'BD — Enter a quadrant or bearing first to reverse.");
      }
      out.handled = true;
      return out;
    }

    if (phase_ == Phase::NeedOrigin) {
      double lx = 0.0, ly = 0.0;
      if (ParseStoragePoint(st, line, &lx, &ly, false, 0.0, 0.0)) {
        origin_ = {lx, ly, static_cast<double>(CadCommitElevation(st))};
        hasOrigin_ = true;
        phase_ = Phase::NeedQuadrantOrOneShot;
        out.handled = true;
        return out;
      }
      log.push_back("'BD — Pick or type a starting point first.");
      out.handled = true;
      return out;
    }

    // One-shot "N67.0015E 179.25" or "1 67.0015 179.25" works from Quadrant or Bearing phase
    if (phase_ == Phase::NeedQuadrantOrOneShot || phase_ == Phase::NeedBearing) {
      double az = 0.0, dist = 0.0;
      int q = 0;
      if (stmath::ParseBearingDistanceOneShot(line, ddmmss_, &az, &q, &dist)) {
        return CommitShot(st, az, q, dist, log);
      }
      if (stmath::ParseBearing(line, ddmmss_, &az, &q)) {
        azimuthDeg_ = az;
        quadrant_ = q;
        phase_ = Phase::NeedDistance;
        log.push_back("'BD — Bearing locked: " + stmath::FormatBearingDms(azimuthDeg_) + ". Enter distance:");
        out.handled = true;
        return out;
      }
    }

    if (phase_ == Phase::NeedQuadrantOrOneShot) {
      const int q = stmath::ParseQuadrantToken(line);
      if (q != 0) {
        quadrant_ = q;
        phase_ = Phase::NeedBearing;
        out.handled = true;
        return out;
      }
      log.push_back("'BD — Enter quadrant (1=NE, 2=SE, 3=SW, 4=NW) or full bearing & distance (e.g. N45.3015E 125.5).");
      out.handled = true;
      return out;
    }

    if (phase_ == Phase::NeedBearing) {
      // Allow "45.3015 125.5" (bearing + distance in one shot once quadrant is chosen)
      const std::size_t sp = line.find_last_of(" \t");
      if (sp != std::string::npos) {
        double b = 0.0, dist = 0.0, az = 0.0;
        if (stmath::ParseAngleDeg(line.substr(0, sp), ddmmss_, &b) &&
            ParseDouble(line.substr(sp + 1), &dist) && dist > 0.0 &&
            stmath::AzimuthFromQuadrantBearing(quadrant_, b, &az)) {
          return CommitShot(st, az, quadrant_, dist, log);
        }
      }
      double b = 0.0, az = 0.0;
      if (stmath::ParseAngleDeg(line, ddmmss_, &b) &&
          stmath::AzimuthFromQuadrantBearing(quadrant_, b, &az)) {
        azimuthDeg_ = az;
        phase_ = Phase::NeedDistance;
        out.handled = true;
        return out;
      }
      log.push_back("'BD — Invalid bearing angle (must be 0°–90°).");
      out.handled = true;
      return out;
    }

    if (phase_ == Phase::NeedDistance) {
      double dist = 0.0;
      if (ParseDouble(line, &dist) && dist > 0.0) {
        return CommitShot(st, azimuthDeg_, quadrant_, dist, log);
      }
      log.push_back("'BD — Enter a positive distance.");
      out.handled = true;
      return out;
    }

    return out;
  }

  TransparentStepOutput onBlankEnter(AppCommandState&, std::vector<std::string>&) override {
    TransparentStepOutput out;
    out.handled = true;
    out.exitTransparent = true;
    return out;
  }

  TransparentStepOutput onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                       std::vector<std::string>& log) override {
    TransparentStepOutput out;
    out.handled = true;
    if (phase_ == Phase::NeedOrigin) {
      origin_ = {pick.localX, pick.localY, static_cast<double>(CadCommitElevation(st))};
      hasOrigin_ = true;
      phase_ = Phase::NeedQuadrantOrOneShot;
      return out;
    }
    if (phase_ == Phase::NeedQuadrantOrOneShot) {
      const double dx = pick.localX - origin_.x;
      const double dy = pick.localY - origin_.y;
      quadrant_ = (dy >= 0.0) ? (dx >= 0.0 ? 1 : 4) : (dx >= 0.0 ? 2 : 3);
      phase_ = Phase::NeedBearing;
      log.push_back("'BD — Quadrant Q" + std::to_string(quadrant_) + " selected. Enter bearing:");
      return out;
    }
    if (phase_ == Phase::NeedDistance) {
      const double d = std::hypot(pick.localX - origin_.x, pick.localY - origin_.y);
      if (d > 1e-9) return CommitShot(st, azimuthDeg_, quadrant_, d, log);
    }
    return out;
  }

  void onPointDelivered(const AppCommandState& st, const ray3d::Vec3& localPt) override {
    origin_ = localPt;
    hasOrigin_ = true;
    csf_ = ActiveCombinedScaleFactor(st);
    phase_ = Phase::NeedQuadrantOrOneShot;
    quadrant_ = 0;
  }

  void updateLivePreview(const AppCommandState& st, const std::string& liveText,
                         double cursorLocalX, double cursorLocalY,
                         TransparentPreview* out) const override {
    out->active = true;
    out->code = "'BD";
    out->title = "Bearing-Distance";
    out->ddmmssMode = ddmmss_;
    out->groundMode = groundMode_;
    out->combinedScaleFactor = csf_;
    out->hasOccupied = hasOrigin_;
    out->occupiedLocal = origin_;
    out->showCompass = hasOrigin_;
    out->activeQuadrant = quadrant_;

    if (!hasOrigin_) return;
    if (phase_ == Phase::NeedQuadrantOrOneShot && quadrant_ == 0 && liveText.empty()) {
      const double dx = cursorLocalX - origin_.x;
      const double dy = cursorLocalY - origin_.y;
      if (std::hypot(dx, dy) > 1e-6) {
        out->activeQuadrant = (dy >= 0.0) ? (dx >= 0.0 ? 1 : 4) : (dx >= 0.0 ? 2 : 3);
      }
    }

    const std::string trimmed = StringUtil::trimCopy(liveText);
    double previewAz = azimuthDeg_;
    int previewQ = quadrant_;
    double previewDist = 0.0;
    bool haveAz = (phase_ == Phase::NeedDistance);
    bool haveDist = false;

    if (!trimmed.empty()) {
      double az = 0.0, d = 0.0;
      int q = 0;
      if (stmath::ParseBearingDistanceOneShot(trimmed, ddmmss_, &az, &q, &d)) {
        previewAz = az; previewQ = q; previewDist = d;
        haveAz = true; haveDist = true;
      } else if (stmath::ParseBearing(trimmed, ddmmss_, &az, &q)) {
        previewAz = az; previewQ = q;
        haveAz = true;
      } else if (phase_ == Phase::NeedQuadrantOrOneShot) {
        const int qt = stmath::ParseQuadrantToken(trimmed);
        if (qt != 0) previewQ = qt;
      } else if (phase_ == Phase::NeedBearing) {
        double b = 0.0;
        if (stmath::ParseAngleDeg(trimmed, ddmmss_, &b) &&
            stmath::AzimuthFromQuadrantBearing(quadrant_, b, &az)) {
          previewAz = az; previewQ = quadrant_;
          haveAz = true;
        }
      } else if (phase_ == Phase::NeedDistance) {
        if (ParseDouble(trimmed, &d) && d > 0.0) {
          previewDist = d; haveDist = true;
        }
      }
    }

    if (previewQ != 0) out->activeQuadrant = previewQ;
    if (haveAz) {
      const double distToShow = haveDist ? ScaleGroundToDrawing(previewDist, groundMode_, csf_)
                                         : std::max(1.0, std::hypot(cursorLocalX - origin_.x, cursorLocalY - origin_.y));
      const stmath::Point2 tgt = stmath::PointFromAzimuthDistance({origin_.x, origin_.y}, previewAz, distToShow);
      out->hasTarget = true;
      out->targetLocal = {tgt.x, tgt.y, origin_.z};
      out->calloutLine1 = stmath::FormatBearingDms(previewAz);
      out->calloutLine2 = FormatNum(haveDist ? previewDist : distToShow) + (groundMode_ ? " (Ground)" : "");
      out->liveParsedValid = true;
      out->liveParsed = "Q" + std::to_string(previewQ) + " · " + out->calloutLine1 +
                        (haveDist ? (" · " + FormatNum(previewDist)) : "");
    } else if (previewQ != 0 && !trimmed.empty()) {
      out->liveParsedValid = true;
      out->liveParsed = "Quadrant Q" + std::to_string(previewQ);
    }

    PopulateClosurePreview(st, out->hasTarget ? &out->targetLocal : nullptr, out);
  }

 private:
  TransparentStepOutput CommitShot(const AppCommandState& st, double azDeg, int q, double rawDist,
                                   std::vector<std::string>& log) {
    TransparentStepOutput out;
    out.handled = true;
    const double scaledDist = ScaleGroundToDrawing(rawDist, groundMode_, csf_);
    const stmath::Point2 pt = stmath::PointFromAzimuthDistance({origin_.x, origin_.y}, azDeg, scaledDist);
    out.pointsLocal.push_back({pt.x, pt.y, origin_.z});
    log.push_back("'BD — Q" + std::to_string(q) + " " + stmath::FormatBearingDms(azDeg) +
                  " · " + FormatNum(rawDist) + (groundMode_ ? " (Ground)" : "") + ".");
    (void)st;
    return out;
  }

  Phase phase_ = Phase::NeedQuadrantOrOneShot;
  bool hasOrigin_ = false;
  ray3d::Vec3 origin_{};
  int quadrant_ = 0;
  double azimuthDeg_ = 0.0;
  bool ddmmss_ = true;
  bool groundMode_ = false;
  double csf_ = 1.0;
};

// ---------------------------------------------------------------------------
// 2. 'AD — Angle & Distance  &  3. 'SS — Side Shot
// ---------------------------------------------------------------------------

class AngleDistanceSession final : public TransparentSession {
 public:
  enum class Phase : std::uint8_t { NeedOccupied, NeedBacksight, NeedAngle, NeedDistance };

  AngleDistanceSession(const AppCommandState& st, bool sideShotMode)
      : sideShot_(sideShotMode) {
    csf_ = ActiveCombinedScaleFactor(st);
    groundMode_ = st.drawing.drawingSettings.transform.apply;
    ddmmss_ = st.angleInputDdmmss;
    ray3d::Vec3 prev{}, curr{};
    if (ParentIncomingSegmentLocal(st, &prev, &curr)) {
      occupied_ = curr;
      backsight_ = prev;
      hasOccupied_ = true;
      hasBacksight_ = true;
      (void)stmath::AzimuthBetween({occupied_.x, occupied_.y}, {backsight_.x, backsight_.y}, &bsAzDeg_);
      phase_ = Phase::NeedAngle;
    } else if (ParentBaseLocal(st, &curr)) {
      occupied_ = curr;
      hasOccupied_ = true;
      phase_ = Phase::NeedBacksight;
    } else {
      phase_ = Phase::NeedOccupied;
    }
  }

  const TransparentCommandInfo& info() const override {
    return InfoByCode(sideShot_ ? "'SS" : "'AD");
  }

  std::string prompt(const AppCommandState&) const override {
    const std::string tag = sideShot_ ? "'SS" : "'AD";
    switch (phase_) {
      case Phase::NeedOccupied:
        return tag + " — Pick occupied point:";
      case Phase::NeedBacksight:
        return tag + " — Pick backsight reference point:";
      case Phase::NeedAngle:
        return tag + " — Turned angle " + (turnRight_ ? "Right (CW)" : "Left (CCW)") +
               " [Left/Right/Backsight/Dms]:";
      case Phase::NeedDistance:
        return tag + " — Distance along " + stmath::FormatAngleDms(turnedDeg_) +
               (turnRight_ ? " R" : " L") + " [Left/Right/Backsight]:";
    }
    return tag + " — Angle & Distance:";
  }

  StepClickRoute clickRoute(const AppCommandState&) const override {
    return StepClickRoute::SnappedPointPick;
  }

  TransparentStepOutput onText(AppCommandState& st, const std::string& line,
                               std::vector<std::string>& log) override {
    TransparentStepOutput out;
    out.handled = true;
    const std::string tag = sideShot_ ? "'SS" : "'AD";
    const std::string u = Upper(line);

    if (u == "L" || u == "LEFT" || u == "CCW") {
      turnRight_ = false;
      log.push_back(tag + " — Switched to Angle Left (CCW).");
      return out;
    }
    if (u == "R" || u == "RIGHT" || u == "CW") {
      turnRight_ = true;
      log.push_back(tag + " — Switched to Angle Right (CW).");
      return out;
    }
    if (u == "B" || u == "BS" || u == "BACKSIGHT") {
      phase_ = Phase::NeedBacksight;
      hasBacksight_ = false;
      log.push_back(tag + " — Pick new backsight point.");
      return out;
    }
    if (u == "D" || u == "DMS") {
      ddmmss_ = !ddmmss_;
      log.push_back(tag + " — Angle entry: " + (ddmmss_ ? "DD.MMSS" : "Decimal degrees"));
      return out;
    }
    if (u == "C" || u == "CLOSE") {
      out.closeToStart = true;
      out.exitTransparent = true;
      return out;
    }

    if (phase_ == Phase::NeedOccupied || phase_ == Phase::NeedBacksight) {
      double lx = 0.0, ly = 0.0;
      if (!ParseStoragePoint(st, line, &lx, &ly, false, 0.0, 0.0)) {
        log.push_back(tag + " — Pick a point or type coordinates.");
        return out;
      }
      StepPickInput p;
      p.localX = lx;
      p.localY = ly;
      return onViewportPick(st, p, log);
    }

    if (phase_ == Phase::NeedAngle) {
      // One-shot: "118.2430 164.50"
      const std::size_t sp = line.find_last_of(" \t");
      if (sp != std::string::npos) {
        double ang = 0.0, dist = 0.0;
        if (stmath::ParseAngleDeg(line.substr(0, sp), ddmmss_, &ang) &&
            ParseDouble(line.substr(sp + 1), &dist) && dist > 0.0) {
          return CommitShot(ang, dist, log);
        }
      }
      double ang = 0.0;
      if (stmath::ParseAngleDeg(line, ddmmss_, &ang)) {
        turnedDeg_ = ang;
        phase_ = Phase::NeedDistance;
        return out;
      }
      log.push_back(tag + " — Invalid angle. Type DD.MMSS (e.g. 118.2430) or angle & distance.");
      return out;
    }

    if (phase_ == Phase::NeedDistance) {
      double dist = 0.0;
      if (ParseDouble(line, &dist) && dist > 0.0) {
        return CommitShot(turnedDeg_, dist, log);
      }
      log.push_back(tag + " — Enter a positive distance.");
      return out;
    }
    return out;
  }

  TransparentStepOutput onBlankEnter(AppCommandState&, std::vector<std::string>&) override {
    TransparentStepOutput out;
    out.handled = true;
    out.exitTransparent = true;
    return out;
  }

  TransparentStepOutput onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                       std::vector<std::string>& log) override {
    TransparentStepOutput out;
    out.handled = true;
    const std::string tag = sideShot_ ? "'SS" : "'AD";
    const double z = static_cast<double>(CadCommitElevation(st));
    if (phase_ == Phase::NeedOccupied) {
      occupied_ = {pick.localX, pick.localY, z};
      hasOccupied_ = true;
      phase_ = Phase::NeedBacksight;
      return out;
    }
    if (phase_ == Phase::NeedBacksight) {
      if (!stmath::AzimuthBetween({occupied_.x, occupied_.y}, {pick.localX, pick.localY}, &bsAzDeg_)) {
        log.push_back(tag + " — Backsight cannot coincide with occupied point.");
        return out;
      }
      backsight_ = {pick.localX, pick.localY, z};
      hasBacksight_ = true;
      phase_ = Phase::NeedAngle;
      log.push_back(tag + " — Backsight locked (Az " + stmath::FormatAngleDms(bsAzDeg_) + ").");
      return out;
    }
    if (phase_ == Phase::NeedDistance) {
      const double d = std::hypot(pick.localX - occupied_.x, pick.localY - occupied_.y);
      if (d > 1e-9) return CommitShot(turnedDeg_, d, log);
    }
    return out;
  }

  void onPointDelivered(const AppCommandState&, const ray3d::Vec3& localPt) override {
    if (!sideShot_) {
      backsight_ = occupied_;
      occupied_ = localPt;
      hasOccupied_ = true;
      hasBacksight_ = true;
      (void)stmath::AzimuthBetween({occupied_.x, occupied_.y}, {backsight_.x, backsight_.y}, &bsAzDeg_);
    }
    phase_ = Phase::NeedAngle;
  }

  void updateLivePreview(const AppCommandState& st, const std::string& liveText,
                         double cursorLocalX, double cursorLocalY,
                         TransparentPreview* out) const override {
    out->active = true;
    out->code = sideShot_ ? "'SS" : "'AD";
    out->title = sideShot_ ? "Side Shot" : "Angle-Distance";
    out->ddmmssMode = ddmmss_;
    out->groundMode = groundMode_;
    out->combinedScaleFactor = csf_;
    out->hasOccupied = hasOccupied_;
    out->occupiedLocal = occupied_;
    out->showBacksight = hasOccupied_ && hasBacksight_;
    out->backsightLocal = backsight_;
    out->backsightAzDeg = bsAzDeg_;
    out->turnedRight = turnRight_;

    if (!hasOccupied_ || !hasBacksight_) return;

    const std::string trimmed = StringUtil::trimCopy(liveText);
    double previewAng = turnedDeg_;
    double previewDist = 0.0;
    bool haveAng = (phase_ == Phase::NeedDistance);
    bool haveDist = false;

    if (!trimmed.empty()) {
      const std::size_t sp = trimmed.find_last_of(" \t");
      if (phase_ == Phase::NeedAngle && sp != std::string::npos) {
        double a = 0.0, d = 0.0;
        if (stmath::ParseAngleDeg(trimmed.substr(0, sp), ddmmss_, &a) &&
            ParseDouble(trimmed.substr(sp + 1), &d) && d > 0.0) {
          previewAng = a; previewDist = d; haveAng = true; haveDist = true;
        }
      } else if (phase_ == Phase::NeedAngle) {
        double a = 0.0;
        if (stmath::ParseAngleDeg(trimmed, ddmmss_, &a)) {
          previewAng = a; haveAng = true;
        }
      } else if (phase_ == Phase::NeedDistance) {
        double d = 0.0;
        if (ParseDouble(trimmed, &d) && d > 0.0) {
          previewDist = d; haveDist = true;
        }
      }
    }

    if (haveAng) {
      out->showTurnedArc = true;
      out->turnedAngleDeg = previewAng;
      const double distToShow = haveDist ? ScaleGroundToDrawing(previewDist, groundMode_, csf_)
                                         : std::max(1.0, std::hypot(cursorLocalX - occupied_.x, cursorLocalY - occupied_.y));
      stmath::Point2 tgt{};
      double fsAz = 0.0;
      if (stmath::PointFromTurnedAngle({occupied_.x, occupied_.y}, {backsight_.x, backsight_.y},
                                       previewAng, turnRight_, distToShow, &tgt, &fsAz)) {
        out->hasTarget = true;
        out->targetLocal = {tgt.x, tgt.y, occupied_.z};
        out->calloutLine1 = std::string(turnRight_ ? "AR " : "AL ") + stmath::FormatAngleDms(previewAng) +
                            " · " + FormatNum(haveDist ? previewDist : distToShow);
        out->calloutLine2 = "Az " + stmath::FormatAngleDms(fsAz) + " (" + stmath::FormatBearingDms(fsAz) + ")";
        out->liveParsedValid = true;
        out->liveParsed = stmath::FormatAngleDms(previewAng) + (turnRight_ ? " R" : " L") +
                          (haveDist ? (" · " + FormatNum(previewDist)) : "");
      }
    }
    PopulateClosurePreview(st, out->hasTarget ? &out->targetLocal : nullptr, out);
  }

 private:
  TransparentStepOutput CommitShot(double angDeg, double rawDist, std::vector<std::string>& log) {
    TransparentStepOutput out;
    out.handled = true;
    const std::string tag = sideShot_ ? "'SS" : "'AD";
    const double scaledDist = ScaleGroundToDrawing(rawDist, groundMode_, csf_);
    stmath::Point2 tgt{};
    double fsAz = 0.0;
    if (!stmath::PointFromTurnedAngle({occupied_.x, occupied_.y}, {backsight_.x, backsight_.y},
                                      angDeg, turnRight_, scaledDist, &tgt, &fsAz)) {
      log.push_back(tag + " — Could not compute turned angle.");
      return out;
    }
    out.pointsLocal.push_back({tgt.x, tgt.y, occupied_.z});
    log.push_back(tag + " — " + stmath::FormatAngleDms(angDeg) + (turnRight_ ? " R" : " L") +
                  " · " + FormatNum(rawDist) + " (Az " + stmath::FormatAngleDms(fsAz) + ").");
    return out;
  }

  bool sideShot_ = false;
  Phase phase_ = Phase::NeedOccupied;
  bool hasOccupied_ = false;
  bool hasBacksight_ = false;
  ray3d::Vec3 occupied_{};
  ray3d::Vec3 backsight_{};
  double bsAzDeg_ = 0.0;
  double turnedDeg_ = 0.0;
  bool turnRight_ = true;
  bool ddmmss_ = true;
  bool groundMode_ = false;
  double csf_ = 1.0;
};

// ---------------------------------------------------------------------------
// 4. 'ZD — Azimuth & Distance
// ---------------------------------------------------------------------------

class AzimuthDistanceSession final : public TransparentSession {
 public:
  enum class Phase : std::uint8_t { NeedOrigin, NeedAzimuth, NeedDistance };

  explicit AzimuthDistanceSession(const AppCommandState& st) {
    if (ParentBaseLocal(st, &origin_)) {
      hasOrigin_ = true;
      phase_ = Phase::NeedAzimuth;
    }
    csf_ = ActiveCombinedScaleFactor(st);
    groundMode_ = st.drawing.drawingSettings.transform.apply;
    ddmmss_ = st.angleInputDdmmss;
  }

  const TransparentCommandInfo& info() const override { return InfoByCode("'ZD"); }

  std::string prompt(const AppCommandState&) const override {
    if (phase_ == Phase::NeedOrigin) return "'ZD — Pick occupied point:";
    if (phase_ == Phase::NeedAzimuth) return "'ZD — Azimuth CW from North (or Azimuth Distance) [Dms/Grid]:";
    return "'ZD — Distance along Az " + stmath::FormatAngleDms(azDeg_) + ":";
  }

  StepClickRoute clickRoute(const AppCommandState&) const override { return StepClickRoute::SnappedPointPick; }

  TransparentStepOutput onText(AppCommandState& st, const std::string& line,
                               std::vector<std::string>& log) override {
    TransparentStepOutput out;
    out.handled = true;
    const std::string u = Upper(line);
    if (u == "D" || u == "DMS") { ddmmss_ = !ddmmss_; return out; }
    if (u == "G" || u == "GRID" || u == "GROUND") { groundMode_ = !groundMode_; return out; }
    if (phase_ == Phase::NeedOrigin) {
      double lx = 0.0, ly = 0.0;
      if (ParseStoragePoint(st, line, &lx, &ly, false, 0.0, 0.0)) {
        origin_ = {lx, ly, static_cast<double>(CadCommitElevation(st))};
        hasOrigin_ = true;
        phase_ = Phase::NeedAzimuth;
      }
      return out;
    }
    if (phase_ == Phase::NeedAzimuth) {
      const std::size_t sp = line.find_last_of(" \t");
      if (sp != std::string::npos) {
        double a = 0.0, d = 0.0;
        if (stmath::ParseAngleDeg(line.substr(0, sp), ddmmss_, &a) &&
            ParseDouble(line.substr(sp + 1), &d) && d > 0.0) {
          return Commit(stmath::NormalizeAzimuthDeg(a), d, log);
        }
      }
      double a = 0.0;
      if (stmath::ParseAngleDeg(line, ddmmss_, &a)) {
        azDeg_ = stmath::NormalizeAzimuthDeg(a);
        phase_ = Phase::NeedDistance;
      } else {
        log.push_back("'ZD — Invalid azimuth.");
      }
      return out;
    }
    double d = 0.0;
    if (ParseDouble(line, &d) && d > 0.0) return Commit(azDeg_, d, log);
    log.push_back("'ZD — Enter a positive distance.");
    return out;
  }

  TransparentStepOutput onBlankEnter(AppCommandState&, std::vector<std::string>&) override {
    return {true, true, false, {}, false, false, 0.0};
  }

  TransparentStepOutput onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                       std::vector<std::string>& log) override {
    if (phase_ == Phase::NeedOrigin) {
      origin_ = {pick.localX, pick.localY, static_cast<double>(CadCommitElevation(st))};
      hasOrigin_ = true;
      phase_ = Phase::NeedAzimuth;
      return {true, false, false, {}, false, false, 0.0};
    }
    if (phase_ == Phase::NeedDistance) {
      const double d = std::hypot(pick.localX - origin_.x, pick.localY - origin_.y);
      if (d > 1e-9) return Commit(azDeg_, d, log);
    }
    return {true, false, false, {}, false, false, 0.0};
  }

  void onPointDelivered(const AppCommandState&, const ray3d::Vec3& localPt) override {
    origin_ = localPt;
    hasOrigin_ = true;
    phase_ = Phase::NeedAzimuth;
  }

  void updateLivePreview(const AppCommandState& st, const std::string& liveText,
                         double cursorLocalX, double cursorLocalY,
                         TransparentPreview* out) const override {
    out->active = true;
    out->code = "'ZD";
    out->title = "Azimuth-Distance";
    out->showCompass = hasOrigin_;
    out->hasOccupied = hasOrigin_;
    out->occupiedLocal = origin_;
    out->ddmmssMode = ddmmss_;
    out->groundMode = groundMode_;
    out->combinedScaleFactor = csf_;
    if (!hasOrigin_) return;
    double az = azDeg_, d = 0.0;
    bool haveAz = (phase_ == Phase::NeedDistance), haveD = false;
    const std::string t = StringUtil::trimCopy(liveText);
    if (!t.empty()) {
      const std::size_t sp = t.find_last_of(" \t");
      if (phase_ == Phase::NeedAzimuth && sp != std::string::npos) {
        if (stmath::ParseAngleDeg(t.substr(0, sp), ddmmss_, &az) && ParseDouble(t.substr(sp + 1), &d) && d > 0.0) {
          az = stmath::NormalizeAzimuthDeg(az); haveAz = true; haveD = true;
        }
      } else if (phase_ == Phase::NeedAzimuth && stmath::ParseAngleDeg(t, ddmmss_, &az)) {
        az = stmath::NormalizeAzimuthDeg(az); haveAz = true;
      } else if (phase_ == Phase::NeedDistance && ParseDouble(t, &d) && d > 0.0) {
        haveD = true;
      }
    }
    if (haveAz) {
      const double dist = haveD ? ScaleGroundToDrawing(d, groundMode_, csf_)
                                : std::max(1.0, std::hypot(cursorLocalX - origin_.x, cursorLocalY - origin_.y));
      const stmath::Point2 tgt = stmath::PointFromAzimuthDistance({origin_.x, origin_.y}, az, dist);
      out->hasTarget = true;
      out->targetLocal = {tgt.x, tgt.y, origin_.z};
      out->calloutLine1 = "Az " + stmath::FormatAngleDms(az);
      out->calloutLine2 = FormatNum(haveD ? d : dist);
      out->liveParsedValid = true;
      out->liveParsed = out->calloutLine1 + (haveD ? (" · " + FormatNum(d)) : "");
    }
    PopulateClosurePreview(st, out->hasTarget ? &out->targetLocal : nullptr, out);
  }

 private:
  TransparentStepOutput Commit(double az, double rawDist, std::vector<std::string>& log) {
    TransparentStepOutput out;
    out.handled = true;
    const stmath::Point2 pt = stmath::PointFromAzimuthDistance({origin_.x, origin_.y}, az,
                                                               ScaleGroundToDrawing(rawDist, groundMode_, csf_));
    out.pointsLocal.push_back({pt.x, pt.y, origin_.z});
    log.push_back("'ZD — Az " + stmath::FormatAngleDms(az) + " · " + FormatNum(rawDist) + ".");
    return out;
  }

  Phase phase_ = Phase::NeedOrigin;
  bool hasOrigin_ = false;
  ray3d::Vec3 origin_{};
  double azDeg_ = 0.0;
  bool ddmmss_ = true;
  bool groundMode_ = false;
  double csf_ = 1.0;
};

// ---------------------------------------------------------------------------
// 5. 'DD — Deflection & Distance
// ---------------------------------------------------------------------------

class DeflectionDistanceSession final : public TransparentSession {
 public:
  enum class Phase : std::uint8_t { NeedRefStart, NeedRefEnd, NeedDeflection, NeedDistance };

  explicit DeflectionDistanceSession(const AppCommandState& st) {
    ddmmss_ = st.angleInputDdmmss;
    if (ParentIncomingSegmentLocal(st, &prev_, &curr_)) {
      hasRef_ = true;
      phase_ = Phase::NeedDeflection;
    } else if (ParentBaseLocal(st, &curr_)) {
      prev_ = curr_;
      phase_ = Phase::NeedRefStart;
    }
  }

  const TransparentCommandInfo& info() const override { return InfoByCode("'DD"); }

  std::string prompt(const AppCommandState&) const override {
    if (phase_ == Phase::NeedRefStart) return "'DD — Pick reference line start point:";
    if (phase_ == Phase::NeedRefEnd) return "'DD — Pick current/vertex point:";
    if (phase_ == Phase::NeedDeflection)
      return "'DD — Deflection angle " + std::string(turnRight_ ? "Right (+)" : "Left (-)") +
             " [Left/Right/Dms]:";
    return "'DD — Distance along deflection " + stmath::FormatAngleDms(deflDeg_) +
           (turnRight_ ? " R:" : " L:");
  }

  StepClickRoute clickRoute(const AppCommandState&) const override { return StepClickRoute::SnappedPointPick; }

  TransparentStepOutput onText(AppCommandState&, const std::string& line,
                               std::vector<std::string>& log) override {
    TransparentStepOutput out;
    out.handled = true;
    const std::string u = Upper(line);
    if (u == "L" || u == "LEFT") { turnRight_ = false; return out; }
    if (u == "R" || u == "RIGHT") { turnRight_ = true; return out; }
    if (u == "D" || u == "DMS") { ddmmss_ = !ddmmss_; return out; }
    if (phase_ == Phase::NeedDeflection) {
      const std::size_t sp = line.find_last_of(" \t");
      if (sp != std::string::npos) {
        double a = 0.0, d = 0.0;
        if (stmath::ParseAngleDeg(line.substr(0, sp), ddmmss_, &a) &&
            ParseDouble(line.substr(sp + 1), &d) && d > 0.0) {
          const bool right = (a >= 0.0) ? turnRight_ : !turnRight_;
          return Commit(std::fabs(a), right, d, log);
        }
      }
      double a = 0.0;
      if (stmath::ParseAngleDeg(line, ddmmss_, &a)) {
        if (a < 0.0) { turnRight_ = !turnRight_; a = -a; }
        deflDeg_ = a;
        phase_ = Phase::NeedDistance;
      } else {
        log.push_back("'DD — Invalid deflection angle.");
      }
      return out;
    }
    if (phase_ == Phase::NeedDistance) {
      double d = 0.0;
      if (ParseDouble(line, &d) && d > 0.0) return Commit(deflDeg_, turnRight_, d, log);
      log.push_back("'DD — Enter a positive distance.");
    }
    return out;
  }

  TransparentStepOutput onBlankEnter(AppCommandState&, std::vector<std::string>&) override {
    return {true, true, false, {}, false, false, 0.0};
  }

  TransparentStepOutput onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                       std::vector<std::string>& log) override {
    const double z = static_cast<double>(CadCommitElevation(st));
    if (phase_ == Phase::NeedRefStart) {
      prev_ = {pick.localX, pick.localY, z};
      phase_ = Phase::NeedRefEnd;
      return {true, false, false, {}, false, false, 0.0};
    }
    if (phase_ == Phase::NeedRefEnd) {
      curr_ = {pick.localX, pick.localY, z};
      hasRef_ = true;
      phase_ = Phase::NeedDeflection;
      return {true, false, false, {}, false, false, 0.0};
    }
    if (phase_ == Phase::NeedDistance) {
      const double d = std::hypot(pick.localX - curr_.x, pick.localY - curr_.y);
      if (d > 1e-9) return Commit(deflDeg_, turnRight_, d, log);
    }
    return {true, false, false, {}, false, false, 0.0};
  }

  void onPointDelivered(const AppCommandState&, const ray3d::Vec3& localPt) override {
    prev_ = curr_;
    curr_ = localPt;
    hasRef_ = true;
    phase_ = Phase::NeedDeflection;
  }

  void updateLivePreview(const AppCommandState& st, const std::string& liveText,
                         double cursorLocalX, double cursorLocalY,
                         TransparentPreview* out) const override {
    out->active = true;
    out->code = "'DD";
    out->title = "Deflection-Distance";
    out->hasOccupied = hasRef_;
    out->occupiedLocal = curr_;
    out->showBacksight = hasRef_;
    out->backsightLocal = prev_;
    out->turnedRight = turnRight_;
    if (!hasRef_) return;
    double a = deflDeg_, d = 0.0;
    bool haveA = (phase_ == Phase::NeedDistance), haveD = false;
    const std::string t = StringUtil::trimCopy(liveText);
    if (!t.empty()) {
      const std::size_t sp = t.find_last_of(" \t");
      if (phase_ == Phase::NeedDeflection && sp != std::string::npos) {
        if (stmath::ParseAngleDeg(t.substr(0, sp), ddmmss_, &a) && ParseDouble(t.substr(sp + 1), &d) && d > 0.0) {
          haveA = true; haveD = true;
        }
      } else if (phase_ == Phase::NeedDeflection && stmath::ParseAngleDeg(t, ddmmss_, &a)) {
        haveA = true;
      } else if (phase_ == Phase::NeedDistance && ParseDouble(t, &d) && d > 0.0) {
        haveD = true;
      }
    }
    if (haveA) {
      const double dist = haveD ? d : std::max(1.0, std::hypot(cursorLocalX - curr_.x, cursorLocalY - curr_.y));
      stmath::Point2 tgt{};
      double fsAz = 0.0;
      const bool right = (a >= 0.0) ? turnRight_ : !turnRight_;
      if (stmath::PointFromDeflection({prev_.x, prev_.y}, {curr_.x, curr_.y}, std::fabs(a), right, dist, &tgt, &fsAz)) {
        out->hasTarget = true;
        out->targetLocal = {tgt.x, tgt.y, curr_.z};
        out->calloutLine1 = "Defl " + stmath::FormatAngleDms(std::fabs(a)) + (right ? " R" : " L");
        out->calloutLine2 = FormatNum(haveD ? d : dist);
        out->liveParsedValid = true;
        out->liveParsed = out->calloutLine1 + (haveD ? (" · " + FormatNum(d)) : "");
      }
    }
    PopulateClosurePreview(st, out->hasTarget ? &out->targetLocal : nullptr, out);
  }

 private:
  TransparentStepOutput Commit(double deg, bool right, double dist, std::vector<std::string>& log) {
    TransparentStepOutput out;
    out.handled = true;
    stmath::Point2 tgt{};
    double fsAz = 0.0;
    if (!stmath::PointFromDeflection({prev_.x, prev_.y}, {curr_.x, curr_.y}, deg, right, dist, &tgt, &fsAz)) {
      log.push_back("'DD — Reference segment has zero length.");
      return out;
    }
    out.pointsLocal.push_back({tgt.x, tgt.y, curr_.z});
    log.push_back("'DD — Deflection " + stmath::FormatAngleDms(deg) + (right ? " R" : " L") +
                  " · " + FormatNum(dist) + ".");
    return out;
  }

  Phase phase_ = Phase::NeedRefStart;
  bool hasRef_ = false;
  ray3d::Vec3 prev_{};
  ray3d::Vec3 curr_{};
  double deflDeg_ = 0.0;
  bool turnRight_ = true;
  bool ddmmss_ = true;
};

// ---------------------------------------------------------------------------
// 6. 'NE (Northing/Easting), 7. 'GN (Grid N/E), 8. 'LL (Lat/Lon)
// ---------------------------------------------------------------------------

class CoordEntrySession final : public TransparentSession {
 public:
  enum class Mode : std::uint8_t { NorthingEasting, GridNE, LatLon };

  explicit CoordEntrySession(Mode m) : mode_(m) {}

  const TransparentCommandInfo& info() const override {
    if (mode_ == Mode::NorthingEasting) return InfoByCode("'NE");
    if (mode_ == Mode::GridNE) return InfoByCode("'GN");
    return InfoByCode("'LL");
  }

  std::string prompt(const AppCommandState&) const override {
    if (mode_ == Mode::NorthingEasting)
      return haveFirst_ ? "'NE — Easting (X):" : "'NE — Northing, Easting [, Z] (or Northing):";
    if (mode_ == Mode::GridNE)
      return haveFirst_ ? "'GN — Grid Easting:" : "'GN — Grid Northing, Grid Easting [, Z]:";
    return haveFirst_ ? "'LL — Longitude (decimal or DMS):" : "'LL — Latitude, Longitude (decimal or DMS):";
  }

  StepClickRoute clickRoute(const AppCommandState&) const override { return StepClickRoute::Ignore; }

  TransparentStepOutput onText(AppCommandState& st, const std::string& line,
                               std::vector<std::string>& log) override {
    TransparentStepOutput out;
    out.handled = true;
    if (mode_ == Mode::LatLon) {
      double lat = 0.0, lon = 0.0;
      const std::size_t comma = line.find(',');
      const std::size_t sep = comma != std::string::npos ? comma : line.find_first_of(" \t");
      if (!haveFirst_ && sep != std::string::npos) {
        if (stmath::ParseLatLonDeg(line.substr(0, sep), true, &lat) &&
            stmath::ParseLatLonDeg(line.substr(sep + 1), false, &lon)) {
          return CommitLatLon(st, lat, lon, log);
        }
      }
      double v = 0.0;
      if (stmath::ParseLatLonDeg(line, !haveFirst_, &v)) {
        if (!haveFirst_) { firstVal_ = v; haveFirst_ = true; return out; }
        haveFirst_ = false;
        return CommitLatLon(st, firstVal_, v, log);
      }
      log.push_back("'LL — Enter Latitude, Longitude (e.g. 39.7392, -104.9903).");
      return out;
    }

    double n = 0.0, e = 0.0, z = 0.0;
    bool hasZ = false;
    if (!haveFirst_ && ParseTwoOrThreeDoubles(line, &n, &e, &z, &hasZ)) {
      return CommitNE(st, n, e, z, hasZ, log);
    }
    double v = 0.0;
    if (ParseDouble(line, &v)) {
      if (!haveFirst_) { firstVal_ = v; haveFirst_ = true; return out; }
      haveFirst_ = false;
      return CommitNE(st, firstVal_, v, 0.0, false, log);
    }
    log.push_back(std::string(info().code) + " — Enter Northing, Easting [, Z].");
    return out;
  }

  TransparentStepOutput onBlankEnter(AppCommandState&, std::vector<std::string>&) override {
    return {true, true, false, {}, false, false, 0.0};
  }

  TransparentStepOutput onViewportPick(AppCommandState&, const StepPickInput&,
                                       std::vector<std::string>&) override {
    return {true, false, false, {}, false, false, 0.0};
  }

  void updateLivePreview(const AppCommandState& st, const std::string& liveText,
                         double, double, TransparentPreview* out) const override {
    out->active = true;
    out->code = info().code;
    out->title = info().name;
    double a = 0.0, b = 0.0, c = 0.0;
    bool hasZ = false;
    if (mode_ != Mode::LatLon && !haveFirst_ && ParseTwoOrThreeDoubles(liveText, &a, &b, &c, &hasZ)) {
      double lx = 0.0, ly = 0.0;
      if (mode_ == Mode::NorthingEasting) {
        CadCoord::LocalFromWorld(st, b, a, &lx, &ly);
        out->hasTarget = true;
        out->targetLocal = {lx, ly, hasZ ? c : static_cast<double>(CadCommitElevation(st))};
        out->calloutLine1 = "N " + FormatNum(a) + "  E " + FormatNum(b);
        out->liveParsedValid = true;
        out->liveParsed = out->calloutLine1;
      }
    }
  }

 private:
  TransparentStepOutput CommitNE(const AppCommandState& st, double n, double e, double z, bool hasZ,
                                 std::vector<std::string>& log) {
    TransparentStepOutput out;
    out.handled = true;
    double lx = 0.0, ly = 0.0;
    if (mode_ == Mode::GridNE) {
      const geo::GeoResult r = GridToDrawingPoint(st, e, n);
      if (!r.ok) {
        log.push_back("'GN — " + (r.error.empty() ? "No active coordinate transform." : r.error));
        return out;
      }
      lx = r.x; ly = r.y;
    } else {
      CadCoord::LocalFromWorld(st, e, n, &lx, &ly);
    }
    const double rz = hasZ ? z : static_cast<double>(CadCommitElevation(st));
    out.pointsLocal.push_back({lx, ly, rz});
    out.hasPointZ = hasZ;
    log.push_back(std::string(info().code) + " — N " + FormatNum(n) + ", E " + FormatNum(e) +
                  (hasZ ? (", Z " + FormatNum(z)) : "") + ".");
    return out;
  }

  TransparentStepOutput CommitLatLon(const AppCommandState& st, double lat, double lon,
                                     std::vector<std::string>& log) {
    TransparentStepOutput out;
    out.handled = true;
    if (st.drawing.drawingSettings.zoneCode.empty()) {
      log.push_back("'LL — Assign a coordinate system in Drawing Settings first.");
      return out;
    }
    const geo::GeoResult grid = geo::LatLongToGrid(st.drawing.drawingSettings.zoneCode, lon, lat);
    if (!grid.ok) {
      log.push_back("'LL — " + grid.error);
      return out;
    }
    const geo::GeoResult local = GridToDrawingPoint(st, grid.x, grid.y);
    if (!local.ok) {
      log.push_back("'LL — " + local.error);
      return out;
    }
    out.pointsLocal.push_back({local.x, local.y, static_cast<double>(CadCommitElevation(st))});
    log.push_back("'LL — Lat " + FormatNum(lat, 6) + ", Lon " + FormatNum(lon, 6) + ".");
    return out;
  }

  Mode mode_;
  bool haveFirst_ = false;
  double firstVal_ = 0.0;
};

// ---------------------------------------------------------------------------
// 9. 'PN — Point Number, 10. 'PA — Point Name, 11. 'PO — Point Object
// ---------------------------------------------------------------------------

class PointNumberSession final : public TransparentSession {
 public:
  explicit PointNumberSession(bool byName = false) : byName_(byName) {}

  const TransparentCommandInfo& info() const override {
    return InfoByCode(byName_ ? "'PA" : "'PN");
  }

  std::string prompt(const AppCommandState&) const override {
    if (byName_) return "'PA — Point description/name [3D]:";
    return "'PN — Point number, list, or range (e.g. 101-106 or 101-150 EP) [3D/Close]:";
  }

  StepClickRoute clickRoute(const AppCommandState&) const override { return StepClickRoute::Ignore; }

  TransparentStepOutput onText(AppCommandState& st, const std::string& line,
                               std::vector<std::string>& log) override {
    TransparentStepOutput out;
    out.handled = true;
    const std::string u = Upper(line);
    if (u == "3D") {
      keep3d_ = !keep3d_;
      log.push_back(std::string(info().code) + " — 3D point elevation: " + (keep3d_ ? "ON" : "OFF"));
      return out;
    }
    if (u == "C" || u == "CLOSE") {
      out.closeToStart = true;
      out.exitTransparent = true;
      return out;
    }

    std::vector<const SurveyPoint*> matched;
    if (byName_) {
      const std::string needle = Upper(line);
      for (const SurveyPoint& sp : st.drawing.surveyPoints) {
        if (Upper(sp.description) == needle || Upper(sp.rawDescription) == needle) {
          matched.push_back(&sp);
          break;
        }
      }
      if (matched.empty()) {
        for (const SurveyPoint& sp : st.drawing.surveyPoints) {
          if (Upper(sp.description).find(needle) != std::string::npos ||
              Upper(sp.rawDescription).find(needle) != std::string::npos) {
            matched.push_back(&sp);
            break;
          }
        }
      }
    } else {
      matched = MatchPointSpec(st, line);
    }

    if (matched.empty()) {
      log.push_back(std::string(info().code) + " — No matching COGO points for \"" + line + "\".");
      return out;
    }
    for (const SurveyPoint* sp : matched) {
      out.pointsLocal.push_back({sp->easting, sp->northing,
                                 keep3d_ ? sp->elevation : static_cast<double>(CadCommitElevation(st))});
    }
    out.hasPointZ = keep3d_;
    log.push_back(std::string(info().code) + " — Resolved " + std::to_string(matched.size()) +
                  (matched.size() == 1 ? " COGO point." : " COGO points."));
    return out;
  }

  TransparentStepOutput onBlankEnter(AppCommandState&, std::vector<std::string>&) override {
    return {true, true, false, {}, false, false, 0.0};
  }

  TransparentStepOutput onViewportPick(AppCommandState&, const StepPickInput&,
                                       std::vector<std::string>&) override {
    return {true, false, false, {}, false, false, 0.0};
  }

  void updateLivePreview(const AppCommandState& st, const std::string& liveText,
                         double, double, TransparentPreview* out) const override {
    out->active = true;
    out->code = info().code;
    out->title = info().name;
    const std::string trimmed = StringUtil::trimCopy(liveText);
    if (trimmed.empty()) return;
    const std::vector<const SurveyPoint*> matched = byName_ ? std::vector<const SurveyPoint*>{} : MatchPointSpec(st, trimmed);
    if (matched.empty()) return;
    double chainLen = 0.0;
    for (std::size_t i = 0; i < matched.size(); ++i) {
      const SurveyPoint* sp = matched[i];
      out->chainLocal.push_back({sp->easting, sp->northing, sp->elevation});
      const std::string code = !sp->rawDescription.empty() ? sp->rawDescription : sp->description;
      out->chainLabels.push_back(std::to_string(sp->id) + (code.empty() ? "" : (" · " + code)));
      if (i > 0) {
        chainLen += std::hypot(sp->easting - matched[i - 1]->easting,
                               sp->northing - matched[i - 1]->northing);
      }
    }
    out->liveParsedValid = true;
    out->liveParsed = std::to_string(matched.size()) +
                      (matched.size() == 1 ? " pt" : (" pts · " + FormatNum(chainLen))) +
                      " · Enter to commit";
  }

 private:
  static std::vector<const SurveyPoint*> MatchPointSpec(const AppCommandState& st, const std::string& raw) {
    std::vector<const SurveyPoint*> out;
    const std::string trimmed = StringUtil::trimCopy(raw);
    if (trimmed.empty()) return out;
    // Optional trailing description filter: "101-150 EP"
    std::string rangePart = trimmed;
    std::string codeFilter;
    const std::size_t sp = trimmed.find_last_of(" \t");
    if (sp != std::string::npos) {
      const std::string tail = StringUtil::trimCopy(trimmed.substr(sp + 1));
      bool hasAlpha = false;
      for (char c : tail)
        if (std::isalpha(static_cast<unsigned char>(c))) hasAlpha = true;
      if (hasAlpha) {
        rangePart = StringUtil::trimCopy(trimmed.substr(0, sp));
        codeFilter = Upper(tail);
      }
    }
    std::vector<int> ids;
    if (!stmath::ParsePointNumberList(rangePart, &ids)) return out;
    for (int id : ids) {
      const SurveyPoint* pt = FindSurveyPointById(st, id);
      if (!pt) continue;
      if (!codeFilter.empty()) {
        const std::string desc = Upper(!pt->rawDescription.empty() ? pt->rawDescription : pt->description);
        if (desc.find(codeFilter) == std::string::npos) continue;
      }
      out.push_back(pt);
    }
    return out;
  }

  bool byName_ = false;
  bool keep3d_ = true;
};

class PointObjectSession final : public TransparentSession {
 public:
  const TransparentCommandInfo& info() const override { return InfoByCode("'PO"); }
  std::string prompt(const AppCommandState&) const override {
    return "'PO — Click a COGO survey point (Esc to exit):";
  }
  StepClickRoute clickRoute(const AppCommandState&) const override { return StepClickRoute::SnappedPointPick; }

  TransparentStepOutput onText(AppCommandState&, const std::string&, std::vector<std::string>& log) override {
    log.push_back("'PO — Click a COGO point in the viewport (or Esc to exit).");
    return {true, false, false, {}, false, false, 0.0};
  }
  TransparentStepOutput onBlankEnter(AppCommandState&, std::vector<std::string>&) override {
    return {true, true, false, {}, false, false, 0.0};
  }
  TransparentStepOutput onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                       std::vector<std::string>& log) override {
    TransparentStepOutput out;
    out.handled = true;
    const int idx = FindNearestSurveyPoint(st, pick.localX, pick.localY);
    if (idx < 0) {
      log.push_back("'PO — No survey points in drawing.");
      return out;
    }
    const SurveyPoint& sp = st.drawing.surveyPoints[static_cast<std::size_t>(idx)];
    out.pointsLocal.push_back({sp.easting, sp.northing, sp.elevation});
    out.hasPointZ = true;
    log.push_back("'PO — Picked Pt " + std::to_string(sp.id) + " (Z " + FormatNum(sp.elevation) + ").");
    return out;
  }
  void updateLivePreview(const AppCommandState& st, const std::string&,
                         double cursorLocalX, double cursorLocalY,
                         TransparentPreview* out) const override {
    out->active = true;
    out->code = "'PO";
    out->title = "Point Object";
    const int idx = FindNearestSurveyPoint(st, cursorLocalX, cursorLocalY);
    if (idx >= 0) {
      const SurveyPoint& sp = st.drawing.surveyPoints[static_cast<std::size_t>(idx)];
      out->hasTarget = true;
      out->targetLocal = {sp.easting, sp.northing, sp.elevation};
      out->calloutLine1 = "Pt " + std::to_string(sp.id) + (sp.description.empty() ? "" : (" · " + sp.description));
      out->calloutLine2 = "Z " + FormatNum(sp.elevation);
    }
  }
};

// ---------------------------------------------------------------------------
// 12. 'SO — Station & Offset
// ---------------------------------------------------------------------------

class StationOffsetSession final : public TransparentSession {
 public:
  explicit StationOffsetSession(const AppCommandState& st) {
    if (st.drawing.alignments.size() == 1 && !st.drawing.alignments[0].Entities().empty()) {
      alignIndex_ = 0;
    }
  }

  const TransparentCommandInfo& info() const override { return InfoByCode("'SO"); }

  std::string prompt(const AppCommandState& st) const override {
    if (alignIndex_ < 0 || static_cast<std::size_t>(alignIndex_) >= st.drawing.alignments.size())
      return "'SO — Click an alignment (or type its name):";
    const std::string& name = st.drawing.alignments[static_cast<std::size_t>(alignIndex_)].name;
    if (haveStation_)
      return "'SO (" + name + ") — Offset at STA " + stmath::FormatStation(station_) + " (-LT / +RT):";
    return "'SO (" + name + ") — Station & Offset (e.g. 12+50 -25) [Align/Surface]:";
  }

  StepClickRoute clickRoute(const AppCommandState&) const override { return StepClickRoute::SnappedPointPick; }

  TransparentStepOutput onText(AppCommandState& st, const std::string& line,
                               std::vector<std::string>& log) override {
    TransparentStepOutput out;
    out.handled = true;
    const std::string u = Upper(line);
    if (u == "A" || u == "ALIGN") {
      alignIndex_ = -1;
      haveStation_ = false;
      log.push_back("'SO — Click or type alignment name.");
      return out;
    }
    if (u == "S" || u == "SURFACE") {
      sampleSurface_ = !sampleSurface_;
      log.push_back(std::string("'SO — Live surface Z sampling: ") + (sampleSurface_ ? "ON" : "OFF"));
      return out;
    }
    if (alignIndex_ < 0) {
      for (std::size_t i = 0; i < st.drawing.alignments.size(); ++i) {
        if (Upper(st.drawing.alignments[i].name) == u) {
          alignIndex_ = static_cast<int>(i);
          log.push_back("'SO — Alignment \"" + st.drawing.alignments[i].name + "\" selected.");
          return out;
        }
      }
      log.push_back("'SO — Alignment not found. Click an alignment in the viewport.");
      return out;
    }

    // One-shot "12+50 -25" or "12+50, -25"
    if (!haveStation_) {
      std::string work = line;
      for (char& c : work)
        if (c == ',') c = ' ';
      std::istringstream iss(work);
      std::string sTok, oTok;
      if ((iss >> sTok >> oTok)) {
        double sta = 0.0, off = 0.0;
        if (stmath::ParseStation(sTok, &sta) && ParseDouble(oTok, &off)) {
          return CommitSO(st, sta, off, log);
        }
      }
      double sta = 0.0;
      if (stmath::ParseStation(line, &sta)) {
        station_ = sta;
        haveStation_ = true;
        return out;
      }
      log.push_back("'SO — Invalid station (e.g. 12+50 or 12+50 -25).");
      return out;
    }

    double off = 0.0;
    if (ParseDouble(line, &off)) {
      haveStation_ = false;
      return CommitSO(st, station_, off, log);
    }
    log.push_back("'SO — Invalid offset.");
    return out;
  }

  TransparentStepOutput onBlankEnter(AppCommandState&, std::vector<std::string>&) override {
    return {true, true, false, {}, false, false, 0.0};
  }

  TransparentStepOutput onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                       std::vector<std::string>& log) override {
    TransparentStepOutput out;
    out.handled = true;
    if (alignIndex_ < 0) {
      const int idx = FindNearestAlignment(st, pick.localX, pick.localY);
      if (idx < 0) {
        log.push_back("'SO — No alignments in drawing.");
        return out;
      }
      alignIndex_ = idx;
      log.push_back("'SO — Alignment \"" + st.drawing.alignments[static_cast<std::size_t>(idx)].name + "\" selected.");
      return out;
    }
    const alignment::Alignment& al = st.drawing.alignments[static_cast<std::size_t>(alignIndex_)];
    const alignment::StationOffset so = al.GetStationOffset(pick.localX, pick.localY);
    if (!haveStation_) {
      station_ = so.internalStation;
      haveStation_ = true;
      log.push_back("'SO — Station " + stmath::FormatStation(station_) + " picked. Enter offset:");
      return out;
    }
    haveStation_ = false;
    return CommitSO(st, station_, so.offset, log);
  }

  void updateLivePreview(const AppCommandState& st, const std::string& liveText,
                         double, double, TransparentPreview* out) const override {
    out->active = true;
    out->code = "'SO";
    out->title = "Station-Offset";
    if (alignIndex_ < 0 || static_cast<std::size_t>(alignIndex_) >= st.drawing.alignments.size()) return;
    const alignment::Alignment& al = st.drawing.alignments[static_cast<std::size_t>(alignIndex_)];
    out->alignmentName = al.name;

    double sta = station_, off = 0.0;
    bool haveSta = haveStation_, haveOff = false;
    std::string work = StringUtil::trimCopy(liveText);
    for (char& c : work)
      if (c == ',') c = ' ';
    std::istringstream iss(work);
    std::string t1, t2;
    if (!haveStation_ && (iss >> t1)) {
      if (stmath::ParseStation(t1, &sta)) {
        haveSta = true;
        if ((iss >> t2) && ParseDouble(t2, &off)) haveOff = true;
      }
    } else if (haveStation_ && ParseDouble(work, &off)) {
      haveOff = true;
    }
    if (haveSta) {
      const alignment::Point2 cl = al.GetPointAtStation(sta);
      const alignment::Point2 pt = al.GetPointFromStationOffset(sta, haveOff ? off : 0.0);
      out->showStationRail = true;
      out->stationCenterLocal = {cl.x, cl.y, 0.0};
      out->hasTarget = true;
      out->targetLocal = {pt.x, pt.y, 0.0};
      out->calloutLine1 = "STA " + stmath::FormatStation(sta) + " · OFF " + FormatNum(haveOff ? off : 0.0);
      out->calloutLine2 = (off < 0.0 ? "LT" : (off > 0.0 ? "RT" : "CL")) + std::string(" of ") + al.name;
      out->liveParsedValid = true;
      out->liveParsed = out->calloutLine1;
    }
  }

 private:
  TransparentStepOutput CommitSO(const AppCommandState& st, double sta, double off,
                                 std::vector<std::string>& log) {
    TransparentStepOutput out;
    out.handled = true;
    const alignment::Alignment& al = st.drawing.alignments[static_cast<std::size_t>(alignIndex_)];
    const alignment::Point2 pt = al.GetPointFromStationOffset(sta, off);
    double z = static_cast<double>(CadCommitElevation(st));
    bool sampled = false;
    std::string surfName;
    if (sampleSurface_ && SampleSurfaceElevation(st, -1, pt.x, pt.y, &z, &surfName)) {
      sampled = true;
    }
    out.pointsLocal.push_back({pt.x, pt.y, z});
    out.hasPointZ = sampled;
    log.push_back("'SO — STA " + stmath::FormatStation(sta) + ", OFF " + FormatNum(off) +
                  (sampled ? (", Z " + FormatNum(z) + " (" + surfName + ")") : "") + ".");
    return out;
  }

  int alignIndex_ = -1;
  bool haveStation_ = false;
  double station_ = 0.0;
  bool sampleSurface_ = false;
};

// ---------------------------------------------------------------------------
// 13. 'SE (Surface Elevation) & 14. 'GR (Grade / Slope)
// ---------------------------------------------------------------------------

class SurfaceElevationSession final : public TransparentSession {
 public:
  const TransparentCommandInfo& info() const override { return InfoByCode("'SE"); }
  std::string prompt(const AppCommandState&) const override {
    return "'SE — Pick/type XY to sample surface Z (vertical offset " + FormatNum(offsetZ_) + ") [Offset]:";
  }
  StepClickRoute clickRoute(const AppCommandState&) const override { return StepClickRoute::SnappedPointPick; }

  TransparentStepOutput onText(AppCommandState& st, const std::string& line,
                               std::vector<std::string>& log) override {
    TransparentStepOutput out;
    out.handled = true;
    if (awaitOffset_) {
      double dz = 0.0;
      if (ParseDouble(line, &dz)) {
        offsetZ_ = dz;
        awaitOffset_ = false;
        log.push_back("'SE — Vertical offset set to " + FormatNum(offsetZ_) + ".");
      }
      return out;
    }
    if (Upper(line) == "O" || Upper(line) == "OFFSET") {
      awaitOffset_ = true;
      log.push_back("'SE — Enter vertical offset (e.g. -0.50 for subgrade):");
      return out;
    }
    double lx = 0.0, ly = 0.0;
    if (ParseStoragePoint(st, line, &lx, &ly, false, 0.0, 0.0)) {
      StepPickInput p; p.localX = lx; p.localY = ly;
      return onViewportPick(st, p, log);
    }
    log.push_back("'SE — Pick a point or type X,Y.");
    return out;
  }

  TransparentStepOutput onBlankEnter(AppCommandState&, std::vector<std::string>&) override {
    return {true, true, false, {}, false, false, 0.0};
  }

  TransparentStepOutput onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                       std::vector<std::string>& log) override {
    TransparentStepOutput out;
    out.handled = true;
    double z = 0.0;
    std::string surfName;
    if (!SampleSurfaceElevation(st, -1, pick.localX, pick.localY, &z, &surfName)) {
      log.push_back("'SE — Point is outside any built TIN surface.");
      return out;
    }
    z += offsetZ_;
    out.pointsLocal.push_back({pick.localX, pick.localY, z});
    out.hasPointZ = true;
    log.push_back("'SE — Sampled Z " + FormatNum(z) + " from " + surfName + ".");
    return out;
  }

  void updateLivePreview(const AppCommandState& st, const std::string&,
                         double cursorLocalX, double cursorLocalY,
                         TransparentPreview* out) const override {
    out->active = true;
    out->code = "'SE";
    out->title = "Surface Elevation";
    double z = 0.0;
    std::string surfName;
    if (SampleSurfaceElevation(st, -1, cursorLocalX, cursorLocalY, &z, &surfName)) {
      out->hasTarget = true;
      out->targetLocal = {cursorLocalX, cursorLocalY, z + offsetZ_};
      out->calloutLine1 = "Z " + FormatNum(z + offsetZ_);
      out->calloutLine2 = surfName;
    }
  }

 private:
  bool awaitOffset_ = false;
  double offsetZ_ = 0.0;
};

class GradeSlopeSession final : public TransparentSession {
 public:
  explicit GradeSlopeSession(const AppCommandState& st) {
    hasOrigin_ = ParentBaseLocal(st, &origin_);
  }
  const TransparentCommandInfo& info() const override { return InfoByCode("'GR"); }
  std::string prompt(const AppCommandState&) const override {
    if (!haveSlope_) return "'GR — Enter grade (%) or slope (H:V, e.g. 2.5% or -3:1):";
    return "'GR (" + FormatNum(slopeRatio_ * 100.0) + "%) — Pick/type next XY [Grade]:";
  }
  StepClickRoute clickRoute(const AppCommandState&) const override { return StepClickRoute::SnappedPointPick; }

  TransparentStepOutput onText(AppCommandState& st, const std::string& line,
                               std::vector<std::string>& log) override {
    TransparentStepOutput out;
    out.handled = true;
    if (Upper(line) == "G" || Upper(line) == "GRADE") { haveSlope_ = false; return out; }
    if (!haveSlope_) {
      double r = 0.0;
      if (stmath::ParseGradeOrSlope(line, &r)) {
        slopeRatio_ = r;
        haveSlope_ = true;
        log.push_back("'GR — Grade locked at " + FormatNum(slopeRatio_ * 100.0) + "%.");
      } else {
        log.push_back("'GR — Enter grade like 2.5% or slope like 3:1.");
      }
      return out;
    }
    double lx = 0.0, ly = 0.0;
    if (ParseStoragePoint(st, line, &lx, &ly, hasOrigin_, origin_.x, origin_.y)) {
      StepPickInput p; p.localX = lx; p.localY = ly;
      return onViewportPick(st, p, log);
    }
    return out;
  }

  TransparentStepOutput onBlankEnter(AppCommandState&, std::vector<std::string>&) override {
    return {true, true, false, {}, false, false, 0.0};
  }

  TransparentStepOutput onViewportPick(AppCommandState&, const StepPickInput& pick,
                                       std::vector<std::string>& log) override {
    TransparentStepOutput out;
    out.handled = true;
    if (!haveSlope_) return out;
    const double hd = hasOrigin_ ? std::hypot(pick.localX - origin_.x, pick.localY - origin_.y) : 0.0;
    const double z = (hasOrigin_ ? origin_.z : 0.0) + hd * slopeRatio_;
    out.pointsLocal.push_back({pick.localX, pick.localY, z});
    out.hasPointZ = true;
    log.push_back("'GR — Z " + FormatNum(z) + " (" + FormatNum(slopeRatio_ * 100.0) + "% over " + FormatNum(hd) + ").");
    return out;
  }

  void onPointDelivered(const AppCommandState&, const ray3d::Vec3& localPt) override {
    origin_ = localPt;
    hasOrigin_ = true;
  }

  void updateLivePreview(const AppCommandState&, const std::string&,
                         double cursorLocalX, double cursorLocalY,
                         TransparentPreview* out) const override {
    out->active = true;
    out->code = "'GR";
    out->title = "Grade-Slope";
    if (haveSlope_ && hasOrigin_) {
      const double hd = std::hypot(cursorLocalX - origin_.x, cursorLocalY - origin_.y);
      const double z = origin_.z + hd * slopeRatio_;
      out->hasOccupied = true;
      out->occupiedLocal = origin_;
      out->hasTarget = true;
      out->targetLocal = {cursorLocalX, cursorLocalY, z};
      out->calloutLine1 = "Z " + FormatNum(z);
      out->calloutLine2 = FormatNum(slopeRatio_ * 100.0) + "% · " + FormatNum(hd);
    }
  }

 private:
  bool hasOrigin_ = false;
  ray3d::Vec3 origin_{};
  bool haveSlope_ = false;
  double slopeRatio_ = 0.0;
};

// ---------------------------------------------------------------------------
// 15. 'BI (Bearing-Bearing), 16. 'DI (Dist-Dist), 17. 'BDX (Bearing-Dist)
// ---------------------------------------------------------------------------

class CogoIntersectSession final : public TransparentSession {
 public:
  enum class Kind : std::uint8_t { BearingBearing, DistDist, BearingDist };
  enum class Phase : std::uint8_t { P1, V1, P2, V2, ChooseSolution };

  explicit CogoIntersectSession(Kind k) : kind_(k) {}

  const TransparentCommandInfo& info() const override {
    if (kind_ == Kind::BearingBearing) return InfoByCode("'BI");
    if (kind_ == Kind::DistDist) return InfoByCode("'DI");
    return InfoByCode("'BDX");
  }

  std::string prompt(const AppCommandState&) const override {
    const std::string tag = info().code;
    switch (phase_) {
      case Phase::P1: return tag + " — Pick/type Point 1:";
      case Phase::V1: return tag + (kind_ == Kind::DistDist ? " — Distance 1 from P1:" : " — Bearing 1 from P1 (e.g. N45.30E):");
      case Phase::P2: return tag + " — Pick/type Point 2:";
      case Phase::V2: return tag + (kind_ == Kind::BearingBearing ? " — Bearing 2 from P2:" : " — Distance 2 from P2:");
      case Phase::ChooseSolution: return tag + " — 2 solutions found. Enter to accept [Flip]:";
    }
    return tag;
  }

  StepClickRoute clickRoute(const AppCommandState&) const override { return StepClickRoute::SnappedPointPick; }

  TransparentStepOutput onText(AppCommandState& st, const std::string& line,
                               std::vector<std::string>& log) override {
    TransparentStepOutput out;
    out.handled = true;
    const std::string tag = info().code;
    if (phase_ == Phase::ChooseSolution) {
      if (Upper(line) == "F" || Upper(line) == "FLIP") {
        pickSecond_ = !pickSecond_;
        log.push_back(tag + " — Flipped to solution " + std::string(pickSecond_ ? "2." : "1."));
        return out;
      }
      return AcceptSolution(st, log);
    }
    if (phase_ == Phase::P1 || phase_ == Phase::P2) {
      double lx = 0.0, ly = 0.0;
      if (ParseStoragePoint(st, line, &lx, &ly, false, 0.0, 0.0)) {
        StepPickInput p; p.localX = lx; p.localY = ly;
        return onViewportPick(st, p, log);
      }
      log.push_back(tag + " — Pick or type a point.");
      return out;
    }
    if (phase_ == Phase::V1) {
      if (kind_ == Kind::DistDist) {
        if (ParseDouble(line, &v1_) && v1_ > 0.0) { phase_ = Phase::P2; return out; }
        log.push_back(tag + " — Enter a positive distance.");
      } else {
        if (stmath::ParseBearing(line, st.angleInputDdmmss, &v1_) || stmath::ParseAngleDeg(line, st.angleInputDdmmss, &v1_)) {
          v1_ = stmath::NormalizeAzimuthDeg(v1_);
          phase_ = Phase::P2;
          return out;
        }
        log.push_back(tag + " — Enter a bearing (e.g. N45d30'30\"E or N45-30-30E) or azimuth.");
      }
      return out;
    }
    if (phase_ == Phase::V2) {
      if (kind_ == Kind::BearingBearing) {
        if (stmath::ParseBearing(line, st.angleInputDdmmss, &v2_) || stmath::ParseAngleDeg(line, st.angleInputDdmmss, &v2_)) {
          v2_ = stmath::NormalizeAzimuthDeg(v2_);
          return Solve(st, log);
        }
        log.push_back(tag + " — Enter a bearing or azimuth.");
      } else {
        if (ParseDouble(line, &v2_) && v2_ > 0.0) return Solve(st, log);
        log.push_back(tag + " — Enter a positive distance.");
      }
    }
    return out;
  }

  TransparentStepOutput onBlankEnter(AppCommandState& st, std::vector<std::string>& log) override {
    if (phase_ == Phase::ChooseSolution) return AcceptSolution(st, log);
    return {true, true, false, {}, false, false, 0.0};
  }

  TransparentStepOutput onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                       std::vector<std::string>& log) override {
    if (phase_ == Phase::P1) { p1_ = {pick.localX, pick.localY}; phase_ = Phase::V1; }
    else if (phase_ == Phase::P2) { p2_ = {pick.localX, pick.localY}; phase_ = Phase::V2; }
    else if (phase_ == Phase::ChooseSolution) {
      const double d1 = std::hypot(pick.localX - sol1_.x, pick.localY - sol1_.y);
      const double d2 = std::hypot(pick.localX - sol2_.x, pick.localY - sol2_.y);
      pickSecond_ = (d2 < d1);
      return AcceptSolution(st, log);
    }
    return {true, false, false, {}, false, false, 0.0};
  }

  void updateLivePreview(const AppCommandState&, const std::string&, double, double,
                         TransparentPreview* out) const override {
    out->active = true;
    out->code = info().code;
    out->title = info().name;
    if (phase_ == Phase::ChooseSolution) {
      const stmath::Point2 active = pickSecond_ ? sol2_ : sol1_;
      const stmath::Point2 alt = pickSecond_ ? sol1_ : sol2_;
      out->hasTarget = true;
      out->targetLocal = {active.x, active.y, 0.0};
      out->hasAltTarget = true;
      out->altTargetLocal = {alt.x, alt.y, 0.0};
      out->calloutLine1 = std::string(info().code) + " Solution " + (pickSecond_ ? "2" : "1");
      out->calloutLine2 = "Enter to accept · F to flip";
    }
  }

 private:
  TransparentStepOutput Solve(const AppCommandState& st, std::vector<std::string>& log) {
    TransparentStepOutput out;
    out.handled = true;
    const std::string tag = info().code;
    int count = 0;
    if (kind_ == Kind::BearingBearing) {
      count = stmath::IntersectBearingBearing(p1_, v1_, p2_, v2_, &sol1_) ? 1 : 0;
    } else if (kind_ == Kind::DistDist) {
      count = stmath::IntersectDistanceDistance(p1_, v1_, p2_, v2_, &sol1_, &sol2_);
    } else {
      count = stmath::IntersectBearingDistance(p1_, v1_, p2_, v2_, &sol1_, &sol2_);
    }
    if (count == 0) {
      log.push_back(tag + " — No real intersection found.");
      out.exitTransparent = true;
      return out;
    }
    if (count == 1) {
      pickSecond_ = false;
      return AcceptSolution(st, log);
    }
    phase_ = Phase::ChooseSolution;
    log.push_back(tag + " — 2 intersections found. Press Enter to accept, F to flip, or click nearer solution.");
    return out;
  }

  TransparentStepOutput AcceptSolution(const AppCommandState& st, std::vector<std::string>& log) {
    TransparentStepOutput out;
    out.handled = true;
    out.exitTransparent = true;
    const stmath::Point2 s = pickSecond_ ? sol2_ : sol1_;
    out.pointsLocal.push_back({s.x, s.y, static_cast<double>(CadCommitElevation(st))});
    log.push_back(std::string(info().code) + " — Intersection resolved.");
    return out;
  }

  Kind kind_;
  Phase phase_ = Phase::P1;
  stmath::Point2 p1_{}, p2_{};
  double v1_ = 0.0, v2_ = 0.0;
  stmath::Point2 sol1_{}, sol2_{};
  bool pickSecond_ = false;
};

// ---------------------------------------------------------------------------
// 18. 'ML (Match Length) & 19. 'MR (Match Radius)
// ---------------------------------------------------------------------------

class MatchScalarSession final : public TransparentSession {
 public:
  explicit MatchScalarSession(bool matchRadius) : matchRadius_(matchRadius) {}

  const TransparentCommandInfo& info() const override {
    return InfoByCode(matchRadius_ ? "'MR" : "'ML");
  }
  std::string prompt(const AppCommandState&) const override {
    return matchRadius_ ? "'MR — Click an arc or circle to match its radius:"
                        : "'ML — Click a line or polyline segment to match its length:";
  }
  StepClickRoute clickRoute(const AppCommandState&) const override { return StepClickRoute::SnappedPointPick; }

  TransparentStepOutput onText(AppCommandState&, const std::string&, std::vector<std::string>& log) override {
    log.push_back(std::string(info().code) + " — Click an entity in the viewport (or Esc to exit).");
    return {true, false, false, {}, false, false, 0.0};
  }
  TransparentStepOutput onBlankEnter(AppCommandState&, std::vector<std::string>&) override {
    return {true, true, false, {}, false, false, 0.0};
  }
  TransparentStepOutput onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                       std::vector<std::string>& log) override {
    TransparentStepOutput out;
    out.handled = true;
    double bestDist = std::numeric_limits<double>::max();
    double matchedVal = 0.0;
    bool found = false;

    if (matchRadius_) {
      for (std::size_t i = 0; i < st.drawing.circleCount(); ++i) {
        const CadCircleRecord c = st.drawing.circle(i);
        const double d = std::fabs(std::hypot(pick.localX - c.cx, pick.localY - c.cy) - c.r);
        if (d < bestDist) { bestDist = d; matchedVal = c.r; found = true; }
      }
      for (const CadArc& a : st.drawing.userArcs) {
        const double d = std::fabs(std::hypot(pick.localX - a.cx, pick.localY - a.cy) - a.r);
        if (d < bestDist) { bestDist = d; matchedVal = a.r; found = true; }
      }
    } else {
      auto ptSegDist = [](double px, double py, double x1, double y1, double x2, double y2) {
        const double dx = x2 - x1, dy = y2 - y1;
        const double lenSq = dx * dx + dy * dy;
        double t = lenSq > 1e-18 ? ((px - x1) * dx + (py - y1) * dy) / lenSq : 0.0;
        t = std::clamp(t, 0.0, 1.0);
        return std::hypot(px - (x1 + t * dx), py - (y1 + t * dy));
      };
      for (std::size_t i = 0; i < st.drawing.lineCount(); ++i) {
        const CadLineRecord ln = st.drawing.line(i);
        const double d = ptSegDist(pick.localX, pick.localY, ln.x0, ln.y0, ln.x1, ln.y1);
        const double len = std::hypot(ln.x1 - ln.x0, ln.y1 - ln.y0);
        if (len > 1e-12 && d < bestDist) { bestDist = d; matchedVal = len; found = true; }
      }
      for (std::size_t p = 0; p + 1 < st.drawing.userPolylineOffsets.size(); ++p) {
        const int first = st.drawing.userPolylineOffsets[p];
        const int last = st.drawing.userPolylineOffsets[p + 1];
        for (int i = first; i + 1 < last; ++i) {
          const CadPolyVertex v1 = st.drawing.vertex(static_cast<std::size_t>(i));
          const CadPolyVertex v2 = st.drawing.vertex(static_cast<std::size_t>(i + 1));
          const double d = ptSegDist(pick.localX, pick.localY, v1.x, v1.y, v2.x, v2.y);
          const double len = std::hypot(v2.x - v1.x, v2.y - v1.y);
          if (len > 1e-12 && d < bestDist) { bestDist = d; matchedVal = len; found = true; }
        }
      }
    }

    if (!found) {
      log.push_back(std::string(info().code) + " — No matching entity found.");
      return out;
    }
    out.hasDistance = true;
    out.distance = matchedVal;
    out.exitTransparent = true;
    log.push_back(std::string(info().code) + " — Matched " + FormatNum(matchedVal) + ".");
    return out;
  }

  void updateLivePreview(const AppCommandState&, const std::string&, double, double,
                         TransparentPreview* out) const override {
    out->active = true;
    out->code = info().code;
    out->title = info().name;
  }

 private:
  bool matchRadius_ = false;
};

// ---------------------------------------------------------------------------
// 20. 'CAL — Inline Expression & Snap Calculator
// ---------------------------------------------------------------------------

class CalTransparentSession final : public TransparentSession {
 public:
  const TransparentCommandInfo& info() const override { return InfoByCode("'CAL"); }

  std::string prompt(const AppCommandState&) const override {
    if (!hasPlan_) {
      return "'CAL — Expression (e.g. end + cen + int + [0,1,0], dist(end,end)/2):";
    }
    if (picks_.size() < plan_.snapRequests.size()) {
      const auto& req = plan_.snapRequests[picks_.size()];
      return "'CAL — Select " + req.label + " (" + std::to_string(picks_.size() + 1) +
             " of " + std::to_string(plan_.snapRequests.size()) + "):";
    }
    return "'CAL — Evaluating...";
  }

  StepClickRoute clickRoute(const AppCommandState&) const override {
    return hasPlan_ ? StepClickRoute::SnappedPointPick : StepClickRoute::Ignore;
  }

  TransparentStepOutput onText(AppCommandState& st, const std::string& line,
                               std::vector<std::string>& log) override {
    TransparentStepOutput out;
    out.handled = true;
    if (!hasPlan_) {
      std::string err;
      if (!survey::calc::ParseExpression(line, &plan_, &err)) {
        log.push_back("'CAL — " + err);
        return out;
      }
      hasPlan_ = true;
      picks_.clear();
      if (plan_.snapRequests.empty()) {
        return FinishEval(st, log);
      }
      ArmNextSnap(st, log);
      return out;
    }
    // Allow typing coordinates while waiting for a snap pick
    double lx = 0.0, ly = 0.0;
    if (ParseStoragePoint(st, line, &lx, &ly, false, 0.0, 0.0)) {
      StepPickInput p;
      p.localX = lx;
      p.localY = ly;
      return onViewportPick(st, p, log);
    }
    log.push_back("'CAL — Pick the requested snap point in the viewport (or type X,Y).");
    return out;
  }

  TransparentStepOutput onBlankEnter(AppCommandState& st, std::vector<std::string>&) override {
    ClearPendingOneShotObjectSnap(st);
    return {true, true, false, {}, false, false, 0.0};
  }

  TransparentStepOutput onViewportPick(AppCommandState& st, const StepPickInput& pick,
                                       std::vector<std::string>& log) override {
    TransparentStepOutput out;
    out.handled = true;
    if (!hasPlan_ || picks_.size() >= plan_.snapRequests.size()) return out;
    double wx = 0.0, wy = 0.0;
    CadCoord::WorldFromLocal(st, pick.localX, pick.localY, &wx, &wy);
    const double wz = static_cast<double>(CadCommitElevation(st));
    const auto& req = plan_.snapRequests[picks_.size()];
    picks_.push_back({wx, wy, wz});
    log.push_back("'CAL — " + req.token + " = [" + FormatNum(wx) + ", " + FormatNum(wy) + ", " + FormatNum(wz) + "]");
    if (picks_.size() < plan_.snapRequests.size()) {
      ArmNextSnap(st, log);
      return out;
    }
    return FinishEval(st, log);
  }

  void updateLivePreview(const AppCommandState& st, const std::string& liveText,
                         double, double, TransparentPreview* out) const override {
    out->active = true;
    out->code = "'CAL";
    out->title = "Inline Calculator";
    if (!hasPlan_) {
      const std::string t = StringUtil::trimCopy(liveText);
      if (t.empty()) return;
      survey::calc::CalcPlan previewPlan;
      if (!survey::calc::ParseExpression(t, &previewPlan)) return;
      if (previewPlan.snapRequests.empty()) {
        survey::calc::CalcValue val;
        if (survey::calc::EvaluatePlan(previewPlan, {}, &val)) {
          out->liveParsedValid = true;
          out->liveParsed = "= " + survey::calc::FormatCalcValue(val, 4);
          if (val.isPoint) {
            double lx = 0.0, ly = 0.0;
            CadCoord::LocalFromWorld(st, val.point.x, val.point.y, &lx, &ly);
            out->hasTarget = true;
            out->targetLocal = {lx, ly, val.point.z};
            out->calloutLine1 = "'CAL";
            out->calloutLine2 = out->liveParsed;
          }
        }
      } else {
        std::string list;
        for (std::size_t i = 0; i < previewPlan.snapRequests.size(); ++i) {
          if (i) list += " -> ";
          list += previewPlan.snapRequests[i].token;
        }
        out->liveParsedValid = true;
        out->liveParsed = "Picks: " + list;
      }
      return;
    }
    // Show already-picked snap points as a glowing preview chain
    for (std::size_t i = 0; i < picks_.size(); ++i) {
      double lx = 0.0, ly = 0.0;
      CadCoord::LocalFromWorld(st, picks_[i].x, picks_[i].y, &lx, &ly);
      out->chainLocal.push_back({lx, ly, picks_[i].z});
      out->chainLabels.push_back(plan_.snapRequests[i].token);
    }
  }

 private:
  void ArmNextSnap(AppCommandState& st, std::vector<std::string>& log) {
    const auto& req = plan_.snapRequests[picks_.size()];
    if (req.snapKindOrdinal >= 0) {
      st.objectSnapKindOverrideValid = true;
      st.objectSnapKindOverrideKind = req.snapKindOrdinal;
    } else {
      ClearPendingOneShotObjectSnap(st);
    }
    log.push_back("'CAL — Select " + req.label + " (" + std::to_string(picks_.size() + 1) +
                  " of " + std::to_string(plan_.snapRequests.size()) + ").");
  }

  TransparentStepOutput FinishEval(AppCommandState& st, std::vector<std::string>& log) {
    ClearPendingOneShotObjectSnap(st);
    TransparentStepOutput out;
    out.handled = true;
    out.exitTransparent = true;
    survey::calc::CalcValue val;
    std::string err;
    if (!survey::calc::EvaluatePlan(plan_, picks_, &val, &err)) {
      log.push_back("'CAL — " + err);
      return out;
    }
    log.push_back("'CAL = " + survey::calc::FormatCalcValue(val, 4));
    if (val.isPoint) {
      double lx = 0.0, ly = 0.0;
      CadCoord::LocalFromWorld(st, val.point.x, val.point.y, &lx, &ly);
      out.pointsLocal.push_back({lx, ly, val.point.z});
      out.hasPointZ = true;
    } else {
      out.hasDistance = true;
      out.distance = val.scalar;
    }
    return out;
  }

  bool hasPlan_ = false;
  survey::calc::CalcPlan plan_;
  std::vector<survey::calc::Vec3> picks_;
};

std::unique_ptr<TransparentSession> CreateSession(const AppCommandState& st, const std::string& upperCode) {
  if (upperCode == "'CAL") return std::make_unique<CalTransparentSession>();
  if (upperCode == "'BD") return std::make_unique<BearingDistanceSession>(st);
  if (upperCode == "'AD") return std::make_unique<AngleDistanceSession>(st, false);
  if (upperCode == "'SS") return std::make_unique<AngleDistanceSession>(st, true);
  if (upperCode == "'ZD") return std::make_unique<AzimuthDistanceSession>(st);
  if (upperCode == "'DD") return std::make_unique<DeflectionDistanceSession>(st);
  if (upperCode == "'NE") return std::make_unique<CoordEntrySession>(CoordEntrySession::Mode::NorthingEasting);
  if (upperCode == "'GN") return std::make_unique<CoordEntrySession>(CoordEntrySession::Mode::GridNE);
  if (upperCode == "'LL") return std::make_unique<CoordEntrySession>(CoordEntrySession::Mode::LatLon);
  if (upperCode == "'PN") return std::make_unique<PointNumberSession>(false);
  if (upperCode == "'PA") return std::make_unique<PointNumberSession>(true);
  if (upperCode == "'PO") return std::make_unique<PointObjectSession>();
  if (upperCode == "'SO") return std::make_unique<StationOffsetSession>(st);
  if (upperCode == "'SE") return std::make_unique<SurfaceElevationSession>();
  if (upperCode == "'GR") return std::make_unique<GradeSlopeSession>(st);
  if (upperCode == "'BI") return std::make_unique<CogoIntersectSession>(CogoIntersectSession::Kind::BearingBearing);
  if (upperCode == "'DI") return std::make_unique<CogoIntersectSession>(CogoIntersectSession::Kind::DistDist);
  if (upperCode == "'BDX") return std::make_unique<CogoIntersectSession>(CogoIntersectSession::Kind::BearingDist);
  if (upperCode == "'ML") return std::make_unique<MatchScalarSession>(false);
  if (upperCode == "'MR") return std::make_unique<MatchScalarSession>(true);
  return nullptr;
}

}  // namespace

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

const std::vector<TransparentCommandInfo>& AllTransparentCommands() {
  return Catalog();
}

const TransparentCommandInfo* FindTransparentCommand(const std::string& code) {
  const std::string u = Upper(StringUtil::trimCopy(code));
  for (const auto& c : Catalog()) {
    if (u == c.code) return &c;
  }
  return nullptr;
}

bool ParentAcceptsTransparentTarget(const AppCommandState& st, TransparentTarget target) {
  if (!st.activeSession) return false;
  const StepDescriptor step = st.activeSession->currentStep(st);
  if (target == TransparentTarget::Any) {
    return step.kind == StepKind::Point || step.kind == StepKind::Distance || step.kind == StepKind::Angle ||
           step.dynInput.pointEntry || step.clickRoute == StepClickRoute::SnappedPointPick;
  }
  if (target == TransparentTarget::Point) {
    return step.kind == StepKind::Point || step.dynInput.pointEntry ||
           step.clickRoute == StepClickRoute::SnappedPointPick;
  }
  if (target == TransparentTarget::Distance) {
    return step.kind == StepKind::Distance || step.kind == StepKind::Point ||
           step.dynInput.pointEntry || step.clickRoute == StepClickRoute::SnappedPointPick;
  }
  return false;
}

bool ParentAcceptsAnyTransparent(const AppCommandState& st) {
  return ParentAcceptsTransparentTarget(st, TransparentTarget::Any);
}

std::vector<TransparentCommandInfo> FilterTransparentCommands(const AppCommandState& st,
                                                              const std::string& query) {
  std::string q = Upper(StringUtil::trimCopy(query));
  if (!q.empty() && q[0] == '\'') q.erase(q.begin());
  std::vector<TransparentCommandInfo> out;
  for (const auto& c : Catalog()) {
    if (!ParentAcceptsTransparentTarget(st, c.target)) continue;
    std::string codeNoQuote = c.code;
    if (!codeNoQuote.empty() && codeNoQuote[0] == '\'') codeNoQuote.erase(codeNoQuote.begin());
    const std::string nameUpper = Upper(c.name);
    const std::string catUpper = Upper(c.category);
    if (q.empty() || codeNoQuote.find(q) == 0 || nameUpper.find(q) != std::string::npos ||
        catUpper.find(q) != std::string::npos) {
      out.push_back(c);
    }
  }
  return out;
}

bool TryStartTransparentCommand(AppCommandState& st, const std::string& trimmedLine,
                                std::vector<std::string>& log,
                                TransparentStepOutput* immediateOutput) {
  if (trimmedLine.empty() || trimmedLine[0] != '\'' || !st.activeSession)
    return false;
  const std::size_t sp = trimmedLine.find_first_of(" \t");
  const std::string tok = Upper(sp == std::string::npos ? trimmedLine : trimmedLine.substr(0, sp));
  const std::string rest = sp == std::string::npos ? std::string{} : StringUtil::trimCopy(trimmedLine.substr(sp + 1));

  const TransparentCommandInfo* info = FindTransparentCommand(tok);
  if (!info) {
    log.push_back("Unknown transparent command \"" + tok + "\". Type ' to see available transparent commands.");
    if (immediateOutput) immediateOutput->handled = true;
    return true;
  }
  if (!ParentAcceptsTransparentTarget(st, info->target)) {
    log.push_back(std::string(info->code) + " (" + info->name + ") is not valid at the current " +
                  AppCommandState::KindName(st.active) + " prompt.");
    if (immediateOutput) immediateOutput->handled = true;
    return true;
  }

  auto session = CreateSession(st, tok);
  if (!session) return false;
  st.transparentSession = std::move(session);
  log.push_back(std::string(AppCommandState::KindName(st.active)) + " › " + info->code + " (" + info->name + ") started.");

  if (!rest.empty() && immediateOutput) {
    *immediateOutput = st.transparentSession->onText(st, rest, log);
  } else if (immediateOutput) {
    immediateOutput->handled = true;
  }
  return true;
}

TransparentPreview BuildTransparentPreview(const AppCommandState& st,
                                           const std::string& liveText,
                                           double cursorLocalX,
                                           double cursorLocalY) {
  TransparentPreview p;
  if (!st.transparentSession) return p;
  st.transparentSession->updateLivePreview(st, liveText, cursorLocalX, cursorLocalY, &p);
  return p;
}

std::string ActiveTransparentBadge(const AppCommandState& st) {
  if (!st.transparentSession) return {};
  const auto& info = st.transparentSession->info();
  return std::string(info.code) + " " + info.name;
}

std::string ActiveTransparentCode(const AppCommandState& st) {
  if (!st.transparentSession) return {};
  return st.transparentSession->info().code;
}

}  // namespace stepengine

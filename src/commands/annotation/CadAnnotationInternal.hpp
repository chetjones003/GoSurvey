#include "CadCommandsInternal.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>


static double CadDimAngularPickRadius(double vx, double vy, double bisx, double bisy, double pickx, double picky,
                                      double rMin, double rMax) {
  const double wx = pickx - vx;
  const double wy = picky - vy;
  double t = wx * bisx + wy * bisy;
  if (t <= 1.e-8) {
    t = wx * -bisx + wy * -bisy;
    if (t <= 1.e-8)
      t = rMin;
  }
  return std::clamp(t, rMin, rMax);
}


static void CadDimAlignedPlaceTextBeyondDimLine(double chordMidX, double chordMidY, double dimMidX, double dimMidY,
                                                double n0x, double n0y, double hWorld, double* outIx, double* outIy) {
  const double dOff = (dimMidX - chordMidX) * n0x + (dimMidY - chordMidY) * n0y;
  double s = 1.0;
  if (dOff > 1.0e-8)
    s = 1.0;
  else if (dOff < -1.0e-8)
    s = -1.0;
  // Slightly more than half the annotation height so the label clears the dim line but still reads "just above" it.
  const double lift = 1.08 * hWorld;
  *outIx = dimMidX + n0x * (s * lift);
  *outIy = dimMidY + n0y * (s * lift);
}


static inline void CommitDimAngularAt(AppCommandState& st, double wx, double wy, std::vector<std::string>& log) {
  auto* ds = st.sessionAs<stepengine::DimAngularSession>();
  if (!ds)
    return;
  CadAnnotation d{};
  d.kind = CadAnnotation::Kind::DimAngular;
  d.dimensionStyleName = st.drawing.activeDimensionStyle.name;
  d.insZ = CadCommitElevation(st);
  d.dimAngVertexX = ds->vx;
  d.dimAngVertexY = ds->vy;
  d.dimExt1X = ds->e1x;
  d.dimExt1Y = ds->e1y;
  d.dimExt2X = ds->e2x;
  d.dimExt2Y = ds->e2y;
  CadDimAngularMeasureSideOf(&d, wx, wy);
  double a1 = 0.0, a2 = 0.0, sweep = 0.0, bisx = 0.0, bisy = 0.0;
  double theta = 0.0;
  // Rays in one direction, to within the rounding of a coordinate, have no angle between them.
  constexpr double kNoAngle = 1e-9;
  if (!CadDimAngularComputeFrame(d, &a1, &a2, &sweep, &bisx, &bisy, &theta) || theta < kNoAngle ||
      theta > 2.0 * 3.14159265358979323846 - kNoAngle) {
    log.push_back("DIMANGULAR — points are degenerate or collinear.");
    return;
  }
  const double vx = ds->vx, vy = ds->vy;
  const double leg = std::min(std::hypot(ds->e1x - vx, ds->e1y - vy), std::hypot(ds->e2x - vx, ds->e2y - vy));
  const double rMax = std::max(1.e-4, 0.92 * leg);
  const double rMin = std::max(1.e-4, 0.02 * leg);
  d.dimSignedOffset = CadDimAngularPickRadius(vx, vy, bisx, bisy, wx, wy, rMin, rMax);
  d.plottedHeightInches = std::max(st.drawing.activeDimensionStyle.textSizeInches, 1.0e-6);
  d.fontFamily = st.drawing.activeDimensionStyle.textFont;
  d.text = FormatCurveAngle(theta * (180.0 / 3.14159265358979323846), CadAngleDisplaySettings(st));
  CadDimAngularSyncTextPlacement(&d, st.drawing.modelUnitsPerPlottedInch);
  EntityAttributes at = MakeNewEntityAttrs(st);
  at.color = "#e1b12c";
  PushUndoSnapshot(st, "DIMANGULAR");
  st.drawing.cadAnnotations.push_back(std::move(d));
  st.drawing.cadAnnotationAttrs.push_back(at);
  BumpCadGpuCache(st);
  ds->resetDraft();
  log.push_back("DIMANGULAR complete.");
  log.push_back("DIMANGULAR — vertex, two ray points, then arc position. ESC to exit.");
}


static std::string DimStyleEntityColor(const DimensionStyle& sty, const EntityAttributes& base) {
  if (!sty.dimLineColor.empty() && sty.dimLineColor != "ByLayer" && sty.dimLineColor != "ByBlock")
    return sty.dimLineColor;
  if (!base.color.empty() && base.color != "ByLayer" && base.color != "ByBlock")
    return base.color;
  return std::string("ByLayer");
}

static inline void CommitDimAlignedAt(AppCommandState& st, double lx, double ly, std::vector<std::string>& log) {
  auto* ds = st.sessionAs<stepengine::DimSession>();
  if (!ds)
    return;
  const double x1 = ds->e1x, y1 = ds->e1y;
  const double x2 = ds->e2x, y2 = ds->e2y;
  double vx = x2 - x1;
  double vy = y2 - y1;
  const double len = std::hypot(vx, vy);
  if (len < 1e-8) {
    log.push_back("DIMALIGNED — extension points coincide.");
    return;
  }
  vx /= len;
  vy /= len;
  const double cmx = 0.5 * (x1 + x2);
  const double cmy = 0.5 * (y1 + y2);
  const double n0x = -vy;
  const double n0y = vx;
  const double dOff = (lx - cmx) * n0x + (ly - cmy) * n0y;
  const double dmx = cmx + n0x * dOff;
  const double dmy = cmy + n0y * dOff;
  CadAnnotation ann;
  ann.kind = CadAnnotation::Kind::DimAligned;
  ann.dimensionStyleName = st.drawing.activeDimensionStyle.name;
  ann.insZ = CadCommitElevation(st);
  ann.dimExt1X = x1;
  ann.dimExt1Y = y1;
  ann.dimExt2X = x2;
  ann.dimExt2Y = y2;
  ann.dimSignedOffset = dOff;
  ann.rotationRad = CadDimReadableTextRotation(std::atan2(vy, vx));
  DimensionStyles::BakeTextOntoDimension(ann, st.drawing.activeDimensionStyle);
  CadDimRefreshMeasurementText(&ann, CadDimensionStyleForAnnotation(st, ann), CadAngleDisplaySettings(st));
  const double hWorld = CadAnnotationHeightWorld(ann, st.drawing.modelUnitsPerPlottedInch);
  CadDimAlignedPlaceTextBeyondDimLine(cmx, cmy, dmx, dmy, n0x, n0y, hWorld, &ann.insX, &ann.insY);
  EntityAttributes at = MakeNewEntityAttrs(st);
  const std::string preferredLayer = at.layer;
  at.layer = CadVisibleLayerForNewEntity(st, preferredLayer);
  if (at.layer != preferredLayer)
    log.push_back("DIMALIGNED — current layer is off or frozen; dimension placed on layer \"" + at.layer + "\".");
  at.color = DimStyleEntityColor(st.drawing.activeDimensionStyle, at);
  PushUndoSnapshot(st, "DIMALIGNED");
  st.drawing.cadAnnotations.push_back(std::move(ann));
  st.drawing.cadAnnotationAttrs.push_back(at);
  ClearCadSelection(st);
  st.selection.push_back({SelectedEntity::Type::Annotation, static_cast<int>(st.drawing.cadAnnotations.size()) - 1});
  BumpCadGpuCache(st);
  ds->resetDraft();
  log.push_back("DIMALIGNED complete.");
  log.push_back("DIMALIGNED — extension 1, extension 2, then offset. ESC to exit.");
}

static inline void CommitDimLinearAt(AppCommandState& st, double lx, double ly, std::vector<std::string>& log) {
  auto* ds = st.sessionAs<stepengine::DimSession>();
  if (!ds)
    return;
  CadDimLinearUpdateDraftOrientation(st, lx, ly);
  const double x1 = ds->e1x, y1 = ds->e1y;
  const double x2 = ds->e2x, y2 = ds->e2y;
  const double cmx = 0.5 * (x1 + x2);
  const double cmy = 0.5 * (y1 + y2);
  const double ang = ds->linearAngleRad();
  double ux = 1.0, uy = 0.0;
  CadDimLinearAxis(ang, &ux, &uy);  // exact at H and V
  const double meas = std::fabs((x2 - x1) * ux + (y2 - y1) * uy);
  if (meas < 1e-8) {
    log.push_back(ds->linearRotated ? "DIMLINEAR — the extension points have no span along the rotated direction."
                  : ds->linearDraftVertical ? "DIMLINEAR — extension points have the same Y (zero vertical span)."
                                            : "DIMLINEAR — extension points have the same X (zero horizontal span).");
    return;
  }
  const double n0x = -uy;
  const double n0y = ux;
  const double dOff = (lx - cmx) * n0x + (ly - cmy) * n0y;
  const double dmx = cmx + n0x * dOff;
  const double dmy = cmy + n0y * dOff;
  CadAnnotation ann;
  ann.kind = CadAnnotation::Kind::DimLinear;
  ann.dimensionStyleName = st.drawing.activeDimensionStyle.name;
  ann.insZ = CadCommitElevation(st);
  ann.dimExt1X = x1;
  ann.dimExt1Y = y1;
  ann.dimExt2X = x2;
  ann.dimExt2Y = y2;
  ann.dimSignedOffset = dOff;
  ann.dimLinearRotationRad = ang;
  ann.rotationRad = CadDimReadableTextRotation(std::atan2(uy, ux));
  DimensionStyles::BakeTextOntoDimension(ann, st.drawing.activeDimensionStyle);
  CadDimRefreshMeasurementText(&ann, CadDimensionStyleForAnnotation(st, ann), CadAngleDisplaySettings(st));
  const double hWorld = CadAnnotationHeightWorld(ann, st.drawing.modelUnitsPerPlottedInch);
  CadDimAlignedPlaceTextBeyondDimLine(cmx, cmy, dmx, dmy, n0x, n0y, hWorld, &ann.insX, &ann.insY);
  EntityAttributes at = MakeNewEntityAttrs(st);
  const std::string preferredLayer = at.layer;
  at.layer = CadVisibleLayerForNewEntity(st, preferredLayer);
  if (at.layer != preferredLayer)
    log.push_back("DIMLINEAR — current layer is off or frozen; dimension placed on layer \"" + at.layer + "\".");
  at.color = DimStyleEntityColor(st.drawing.activeDimensionStyle, at);
  PushUndoSnapshot(st, "DIMLINEAR");
  st.drawing.cadAnnotations.push_back(std::move(ann));
  st.drawing.cadAnnotationAttrs.push_back(at);
  ClearCadSelection(st);
  st.selection.push_back({SelectedEntity::Type::Annotation, static_cast<int>(st.drawing.cadAnnotations.size()) - 1});
  BumpCadGpuCache(st);
  ds->resetDraft();
  log.push_back("DIMLINEAR complete.");
  log.push_back("DIMLINEAR — extension 1, extension 2, then dimension line. ESC to exit.");
}

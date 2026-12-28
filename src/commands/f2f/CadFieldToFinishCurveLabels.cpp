#include "f2f/CadFieldToFinishCurveLabels.hpp"

#include "CadCommandsInternal.hpp"
#include "annotation/CadLineLabels.hpp"

#include <GoSurvey/Core/AngleFormat.hpp>
#include <GoSurvey/Survey/FieldToFinish.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace f2f = GoSurvey::Survey::f2f;

namespace {

constexpr double kPi = 3.14159265358979323846;
/// Frame height of one text line, as a multiple of the text height.
constexpr double kLineFrame = 1.667;
/// MTEXT attachment points (DXF 71).
constexpr int kAttachTopCentre = 2;
constexpr int kAttachBottomCentre = 8;

double TextHeight(const AppCommandState& st, const CadAnnotation& label) {
  return std::max<double>(CadAnnotationHeightWorld(label, st.drawing.modelUnitsPerPlottedInch), 1.e-6);
}

std::string CurveText(const AppCommandState& st, const f2f::FittedCurve& c) {
  // A curve fitted to a tenth of a foot is not known to four decimals or to a tenth of a second.
  const int decimals = std::min(st.displayLinearPrecision, 2);
  std::string text = "R=" + LineLabelDistanceText(st, c.radius, decimals);
  if (st.drawing.fieldToFinish.curveLabels == DrawingContent::CurveLabelContent::RadiusLengthDelta) {
    text += "\nL=" + LineLabelDistanceText(st, c.radius * std::fabs(c.sweepRad), decimals);
    AngleDisplaySettings angle = CadAngleDisplaySettings(st);
    if (angle.type != AngleDisplayType::DecimalDegrees) angle.precision = 0;
    text += "\nD=" + FormatCurveAngle(std::fabs(c.sweepRad) * 180.0 / kPi, angle);
  }
  return text;
}

void PlaceFrame(const AppCommandState& st, CadAnnotation& label) {
  const double h = TextHeight(st, label);
  std::size_t longest = 0, lines = 0;
  for (std::size_t start = 0; start != std::string::npos; ++lines) {
    const std::size_t end = label.text.find('\n', start);
    longest = std::max(longest, (end == std::string::npos ? label.text.size() : end) - start);
    start = end == std::string::npos ? end : end + 1;
  }
  CadMtextPlaceFrame(label, (static_cast<double>(longest) + 2.0) * h, kLineFrame * static_cast<double>(lines) * h);
}

/// True when the arc \p c has a segment in common with the arc of the label \p key. Neither end has to match: shots
/// may have been added or deleted at both. Shots run in ascending point order, once around for a closed string.
bool SameArc(const f2f::ParsedFieldToFinishKey& key, const f2f::GeneratedString& gs, const f2f::FittedCurve& c) {
  if (key.code != gs.code || key.stringNumber != gs.stringNumber) return false;
  const int from = key.curveFromPointId, to = key.curveToPointId;
  const auto inKey = [&](int id) { return from < to ? id >= from && id <= to : id >= from || id <= to; };
  const std::size_t n = gs.vertexCount();
  for (std::size_t k = 0; k + 1 < c.shotCount; ++k)
    if (inKey(gs.pointIds[(c.fromVertex + k) % n]) && inKey(gs.pointIds[(c.fromVertex + k + 1) % n])) return true;
  return false;
}

/// Puts the label outside the middle of the curve, along its tangent and never upside down.
void PlaceLabel(const AppCommandState& st, const f2f::FittedCurve& c, double z, CadAnnotation& label) {
  const double middle = c.startAngleRad + 0.5 * c.sweepRad;
  double angle = middle - 0.5 * kPi;
  angle = std::atan2(std::sin(angle), std::cos(angle));
  const bool below = std::cos(angle) < -1.e-9 || (std::fabs(std::cos(angle)) <= 1.e-9 && std::sin(angle) < 0.0);
  if (below) angle += angle > 0.0 ? -kPi : kPi;
  label.kind = CadAnnotation::Kind::Mtext;
  label.text = CurveText(st, c);
  label.rotationRad = angle;
  label.mtextAttach = below ? kAttachTopCentre : kAttachBottomCentre;  // hangs under the curve or stands on it
  const double reach = c.radius + 0.5 * TextHeight(st, label);
  label.insX = c.centerX + reach * std::cos(middle);
  label.insY = c.centerY + reach * std::sin(middle);
  label.insZ = z;
  PlaceFrame(st, label);
}

}  // namespace

void SyncFieldToFinishCurveLabels(AppCommandState& st, const f2f::FieldToFinishResult& built) {
  auto& d = st.drawing;
  struct Wanted {
    const f2f::GeneratedString* string;
    const f2f::FittedCurve* curve;
  };
  std::vector<std::pair<std::string, Wanted>> wanted;
  if (d.fieldToFinish.curveLabels != DrawingContent::CurveLabelContent::Off) {
    // A detached label still stands for its arc when the arc gains or loses shots.
    std::vector<f2f::ParsedFieldToFinishKey> detached;
    for (const std::string& key : d.fieldToFinish.detachedKeys)
      if (f2f::ParsedFieldToFinishKey parsed = f2f::ParseFieldToFinishKey(key); parsed.isCurveLabel)
        detached.push_back(std::move(parsed));
    for (const f2f::GeneratedString& gs : built.strings) {
      for (const f2f::FittedCurve& c : gs.curves) {
        if (c.keptStraight) continue;
        const int from = gs.pointIds[c.fromVertex], to = gs.pointIds[c.toVertex];
        const bool freed = std::any_of(detached.begin(), detached.end(),
                                       [&](const f2f::ParsedFieldToFinishKey& k) { return SameArc(k, gs, c); });
        std::string key = f2f::CurveLabelKey(gs.stringKey, from, to);
        if (!freed) wanted.emplace_back(std::move(key), Wanted{&gs, &c});
      }
    }
  }
  std::unordered_map<std::string, std::size_t> wantedAt;
  for (std::size_t i = 0; i < wanted.size(); ++i) wantedAt.emplace(wanted[i].first, i);

  const auto place = [&](const Wanted& w, CadAnnotation& label, EntityAttributes& attrs) {
    const std::size_t middle = (w.curve->fromVertex + w.curve->shotCount / 2) % w.string->vertexCount();
    PlaceLabel(st, *w.curve, w.string->vertsXyz[middle * 3 + 2], label);
    attrs.layer = w.string->layer;
  };
  std::vector<char> present(wanted.size(), 0);
  for (std::size_t i = std::min(d.cadAnnotations.size(), d.cadAnnotationAttrs.size()); i-- > 0;) {
    const std::string& key = d.cadAnnotationAttrs[i].fieldToFinishKey;
    if (key.empty() || !f2f::ParseFieldToFinishKey(key).isCurveLabel) continue;
    const auto it = wantedAt.find(key);
    if (it == wantedAt.end() || present[it->second]) {
      EraseCadAnnotationAtIndex(st, i);
      continue;
    }
    present[it->second] = 1;
    place(wanted[it->second].second, d.cadAnnotations[i], d.cadAnnotationAttrs[i]);
  }
  for (std::size_t i = 0; i < wanted.size(); ++i) {
    if (present[i]) continue;
    CadAnnotation label;
    label.plottedHeightInches = d.defaultPlottedTextHeightInches;
    StampActiveTextStyleOnNewText(st, label);
    EntityAttributes attrs;
    attrs.fieldToFinishKey = wanted[i].first;
    place(wanted[i].second, label, attrs);
    d.cadAnnotations.push_back(std::move(label));
    d.cadAnnotationAttrs.push_back(std::move(attrs));
  }
}

void RescaleFieldToFinishCurveLabels(AppCommandState& st) {
  auto& d = st.drawing;
  for (std::size_t i = 0; i < std::min(d.cadAnnotations.size(), d.cadAnnotationAttrs.size()); ++i) {
    const std::string& key = d.cadAnnotationAttrs[i].fieldToFinishKey;
    if (key.empty()) continue;
    const f2f::ParsedFieldToFinishKey parsed = f2f::ParseFieldToFinishKey(key);
    if (!parsed.isCurveLabel && !parsed.isUtilityLabel && !parsed.isTreeLabel) continue;
    CadAnnotation& label = d.cadAnnotations[i];
    const double lines = 1.0 + static_cast<double>(std::count(label.text.begin(), label.text.end(), '\n'));
    const double oldHeight = std::fabs(label.boxMaxY - label.boxMinY) / (kLineFrame * lines);
    const double shift = 0.5 * (TextHeight(st, label) - oldHeight) * (label.mtextAttach == kAttachTopCentre ? -1.0 : 1.0);
    label.insX -= shift * std::sin(label.rotationRad);
    label.insY += shift * std::cos(label.rotationRad);
    PlaceFrame(st, label);
  }
}

void RefreshFieldToFinishCurveLabels(AppCommandState& st) {
  const auto& attrs = st.drawing.cadAnnotationAttrs;
  if (std::any_of(attrs.begin(), attrs.end(), [](const EntityAttributes& a) { return !a.fieldToFinishKey.empty(); }))
    RebuildFieldToFinish(st);
}

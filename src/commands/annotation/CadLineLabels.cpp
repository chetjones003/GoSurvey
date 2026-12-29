#include "annotation/CadLineLabels.hpp"

#include "CadCommandsInternal.hpp"
#include "alignment/CadAlignmentCommands.hpp"  // ActiveProjectPointsReadOnly
#include "engine/CommandRegistry.hpp"
#include "engine/StepEngine.hpp"
#include <GoSurvey/Core/AngleFormat.hpp>
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>
#include <GoSurvey/Geometry/geom2d.hpp>
#include <GoSurvey/Survey/CoordinateSystems.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

// No shared pi constant is public to Commands (Document and Survey keep theirs in detail namespaces).
constexpr double kPi = 3.14159265358979323846;
constexpr double kRadToDeg = 180.0 / kPi;
constexpr const char* kReadOnly = "ADDLINELABELS - the project is read-only; nothing was labelled.";

/// What a style shows, and from which north its directions are measured.
enum class Measure : std::uint8_t { None, Bearing, Azimuth, Distance, Grade, Slope };
enum class North : std::uint8_t { Drawing, Grid, Geodetic };
struct StyleDef {
  const char* name;
  North north;
  Measure first;
  Measure second;  ///< None: a one-line style.
  bool sameLine;   ///< first and second on one line ("Bearing and Distance").
};

/// In LineLabelStyle order: kStyles[style - 1].
constexpr StyleDef kStyles[] = {
    {"Bearing and Distance", North::Drawing, Measure::Bearing, Measure::Distance, true},
    {"Bearing Only", North::Drawing, Measure::Bearing, Measure::None, false},
    {"Bearing over Distance", North::Drawing, Measure::Bearing, Measure::Distance, false},
    {"Distance Only", North::Drawing, Measure::Distance, Measure::None, false},
    {"Geodetic Azimuth over Distance", North::Geodetic, Measure::Azimuth, Measure::Distance, false},
    {"Geodetic Bearing over Distance", North::Geodetic, Measure::Bearing, Measure::Distance, false},
    {"Grade Only", North::Drawing, Measure::Grade, Measure::None, false},
    {"Grade over Distance", North::Drawing, Measure::Grade, Measure::Distance, false},
    {"Grid Azimuth over Distance", North::Grid, Measure::Azimuth, Measure::Distance, false},
    {"Grid Bearing over Distance", North::Grid, Measure::Bearing, Measure::Distance, false},
    {"Slope Only", North::Drawing, Measure::Slope, Measure::None, false},
    {"Slope over Distance", North::Drawing, Measure::Slope, Measure::Distance, false},
};
static_assert(std::size(kStyles) == kLineLabelStyleCount);

const StyleDef* FindStyleDef(int style) {
  return style >= 1 && style <= kLineLabelStyleCount ? &kStyles[style - 1] : nullptr;
}

std::string Squeezed(const std::string& s) {
  std::string out;
  for (const char c : s)
    if (!std::isspace(static_cast<unsigned char>(c))) out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
  return out;
}

double Normalize360(double deg) {
  deg = std::fmod(deg, 360.0);
  return deg < 0.0 ? deg + 360.0 : deg;
}

/// Clockwise-from-north degrees of the direction (dx, dy).
double AzimuthDeg(double dx, double dy) { return Normalize360(std::atan2(dx, dy) * kRadToDeg); }

/// The segment's direction, clockwise from \p north in degrees. Falls back to the drawing's own
/// direction when the drawing has no location or the zone cannot convert the points, so a label
/// always reads something sensible.
double DirectionDeg(const AppCommandState& st, const double a[3], const double b[3], North north) {
  const double plain = AzimuthDeg(b[0] - a[0], b[1] - a[1]);
  if (north == North::Drawing || !st.drawing.drawingSettings.Geolocated()) return plain;
  const geo::GeoResult ga = DrawingPointToGrid(st, a[0], a[1]);
  const geo::GeoResult gb = DrawingPointToGrid(st, b[0], b[1]);
  if (!ga.ok || !gb.ok) return plain;
  const double gridAz = AzimuthDeg(gb.x - ga.x, gb.y - ga.y);
  if (north == North::Grid) return gridAz;
  // True north at the midpoint, seen in the grid: from as far south of it to as far north. The step is long
  // enough (0.7 mile) to bury the last figures of the zone conversion, and even, so the meridian's bend cancels.
  constexpr double kStepDeg = 0.01;
  const std::string& zone = st.drawing.drawingSettings.zoneCode;
  const double me = 0.5 * (ga.x + gb.x), mn = 0.5 * (ga.y + gb.y);
  const geo::GeoResult ll = geo::GridToLatLong(zone, me, mn);
  if (!ll.ok) return gridAz;
  const geo::GeoResult up = geo::LatLongToGrid(zone, ll.x, ll.y + kStepDeg);
  const geo::GeoResult down = geo::LatLongToGrid(zone, ll.x, ll.y - kStepDeg);
  if (!up.ok || !down.ok) return gridAz;
  return Normalize360(gridAz - AzimuthDeg(up.x - down.x, up.y - down.y));
}

std::string MeasureText(const AppCommandState& st, Measure m, North north, const double a[3], const double b[3]) {
  const double run = std::hypot(b[0] - a[0], b[1] - a[1]);
  const double rise = b[2] - a[2];
  AngleDisplaySettings angle = CadAngleDisplaySettings(st);
  switch (m) {
    case Measure::None: return {};
    case Measure::Bearing:
      angle.type = AngleDisplayType::Surveyor;
      return FormatBearing(DirectionDeg(st, a, b, north), angle);
    case Measure::Azimuth:
      if (angle.type == AngleDisplayType::Surveyor) angle.type = AngleDisplayType::DegMinSec;
      angle.clockwise = true;
      angle.baseDeg = 0.0;
      return FormatBearing(DirectionDeg(st, a, b, north), angle);
    case Measure::Distance: return LineLabelDistanceText(st, run, st.displayLinearPrecision);
    case Measure::Grade:
      return run > 1.e-9 ? FormatLinear(rise / run * 100.0, st.displayLinearPrecision) + "%" : "Vertical";
    case Measure::Slope:
      return std::fabs(rise) <= 1.e-9 ? "Flat" : FormatLinear(run / std::fabs(rise), st.displayLinearPrecision) + ":1";
  }
  return {};
}

/// A labelled segment's ends, LOCAL coordinates.
struct Segment {
  double a[3]{};
  double b[3]{};
};

/// Normalized position of (x, y) projected onto \p s, clamped to [0, 1].
double SegmentParam(const Segment& s, double x, double y) {
  const double dx = s.b[0] - s.a[0], dy = s.b[1] - s.a[1];
  const double len2 = dx * dx + dy * dy;
  return len2 > 0.0 ? std::clamp(((x - s.a[0]) * dx + (y - s.a[1]) * dy) / len2, 0.0, 1.0) : 0.5;
}

/// One polyline's vertex range, checked against the store's arrays.
struct PolylineView {
  int begin = 0;
  int count = 0;
  int segments = 0;
};

bool ViewPolyline(const AppCommandState& st, int pl, PolylineView* out) {
  const auto& d = st.drawing;
  if (pl < 0 || static_cast<std::size_t>(pl) + 1 >= d.userPolylineOffsets.size()) return false;
  const int begin = d.userPolylineOffsets[static_cast<std::size_t>(pl)];
  const int end = d.userPolylineOffsets[static_cast<std::size_t>(pl) + 1];
  if (begin < 0 || end < begin || static_cast<std::size_t>(end) * 3 > d.userPolylineVerts.size()) return false;
  const bool closed = static_cast<std::size_t>(pl) < d.userPolylineClosed.size() &&
                      d.userPolylineClosed[static_cast<std::size_t>(pl)] != 0;
  out->begin = begin;
  out->count = end - begin;
  out->segments = out->count < 2 ? 0 : closed ? out->count : out->count - 1;
  return true;
}

/// Segment \p segment of \p view. False when there is no such segment; \p bulge is non-zero when it is an arc.
bool PolylineSegment(const AppCommandState& st, const PolylineView& view, int segment, Segment* out, double* bulge) {
  if (segment < 0 || segment >= view.segments) return false;
  const auto& d = st.drawing;
  const std::size_t v0 = static_cast<std::size_t>(view.begin + segment);
  const std::size_t v1 = static_cast<std::size_t>(view.begin + (segment + 1) % view.count);
  *bulge = v0 < d.userPolylineVertsBulge.size() ? d.userPolylineVertsBulge[v0] : 0.0;
  std::copy(&d.userPolylineVerts[v0 * 3], &d.userPolylineVerts[v0 * 3] + 3, out->a);
  std::copy(&d.userPolylineVerts[v1 * 3], &d.userPolylineVerts[v1 * 3] + 3, out->b);
  return true;
}

/// The segment of \p view nearest (x, y) in plan, or -1. Arc segments are measured against their actual curve.
int NearestSegment(const AppCommandState& st, const PolylineView& view, double x, double y) {
  int best = -1;
  double bestD2 = 0.0;
  for (int i = 0; i < view.segments; ++i) {
    Segment s;
    double bulge = 0.0;
    if (!PolylineSegment(st, view, i, &s, &bulge)) continue;
    double d2 = 0.0;
    const BulgeArcSpan span =
        bulge != 0.0 ? BulgeArc(s.a[0], s.a[1], s.b[0], s.b[1], static_cast<double>(bulge)) : BulgeArcSpan{};
    if (span.valid) {
      d2 = PointArcDistanceSq(x, y, span);
    } else {
      const double ex = s.b[0] - s.a[0], ey = s.b[1] - s.a[1];
      const double len2 = ex * ex + ey * ey;
      const double u = len2 > 0.0 ? std::clamp(((x - s.a[0]) * ex + (y - s.a[1]) * ey) / len2, 0.0, 1.0) : 0.0;
      const double cx = s.a[0] + u * ex - x, cy = s.a[1] + u * ey - y;
      d2 = cx * cx + cy * cy;
    }
    if (best < 0 || d2 < bestD2) { best = i; bestD2 = d2; }
  }
  return best;
}

/// Where a LINE or polyline is, by stable id.
struct LineRef {
  bool polyline = false;
  int index = 0;
};

std::unordered_map<std::uint64_t, LineRef> LinesById(const AppCommandState& st) {
  std::unordered_map<std::uint64_t, LineRef> byId;
  const auto& d = st.drawing;
  const std::size_t lines = std::min(d.userLinesFlat.size() / 6, d.userLineAttrs.size());
  for (std::size_t i = 0; i < lines; ++i)
    if (d.userLineAttrs[i].id != 0) byId[d.userLineAttrs[i].id] = {false, static_cast<int>(i)};
  const std::size_t polylines = d.userPolylineOffsets.empty() ? 0 : d.userPolylineOffsets.size() - 1;
  for (std::size_t i = 0; i < std::min(polylines, d.userPolylineAttrs.size()); ++i)
    if (d.userPolylineAttrs[i].id != 0) byId[d.userPolylineAttrs[i].id] = {true, static_cast<int>(i)};
  return byId;
}

/// The segment \p link labels now. A polyline whose vertex count changed since the label was placed
/// is searched again for the segment nearest the label (near (x, y)), so an added or removed vertex
/// does not move the label onto some other segment. False when the segment is gone or is an arc.
bool ResolveSegment(const AppCommandState& st, const LineRef& ref, CadLineLabelLink& link, double x, double y, Segment* out) {
  if (!ref.polyline) {
    if (link.segment != 0) return false;
    const double* p = &st.drawing.userLinesFlat[static_cast<std::size_t>(ref.index) * 6];
    std::copy(p, p + 3, out->a);
    std::copy(p + 3, p + 6, out->b);
    return true;
  }
  PolylineView view;
  if (!ViewPolyline(st, ref.index, &view)) return false;
  if (link.vertexCount != 0 && link.vertexCount != view.count) link.segment = NearestSegment(st, view, x, y);
  link.vertexCount = view.count;
  double bulge = 0.0;
  return PolylineSegment(st, view, link.segment, out, &bulge) && bulge == 0.0;
}

/// The text of part \p part of a label: a one-line style has only part 0; an "over" style has its top
/// line as part 0 and its bottom line as part 1. Empty when the style has no such part.
std::string PartText(const std::string& text, int part) {
  const std::size_t split = text.find('\n');
  if (split == std::string::npos) return part == 0 ? text : std::string{};
  return part == 0 ? text.substr(0, split) : part == 1 ? text.substr(split + 1) : std::string{};
}

enum class Placed { Same, Changed, Gone };

/// Writes text, position and angle of \p label for its segment. A label the user moved along its line
/// keeps its new place there. Gone when its style has no such part.
Placed PlaceLabel(const AppCommandState& st, CadAnnotation& label, const Segment& s) {
  CadLineLabelLink link = label.lineLabel;
  const double dx = s.b[0] - s.a[0], dy = s.b[1] - s.a[1];
  const double len2 = dx * dx + dy * dy;
  if (link.placed && (label.insX != link.placedX || label.insY != link.placedY) && len2 > 0.0)
    link.param = std::clamp(((label.insX - s.a[0]) * dx + (label.insY - s.a[1]) * dy) / len2, 0.0, 1.0);
  const double t = std::clamp(link.param, 0.0, 1.0);
  // Along the line, turned so it never reads upside down.
  double angle = std::atan2(dy, dx);
  if (std::cos(angle) < -1.e-9 || (std::fabs(std::cos(angle)) <= 1.e-9 && std::sin(angle) < 0.0)) angle += kPi;
  if (angle > kPi) angle -= 2.0 * kPi;
  const std::string text = PartText(LineLabelText(st, link.style, s.a, s.b), link.part);
  if (text.empty()) return Placed::Gone;

  CadAnnotation placed = label;
  placed.kind = CadAnnotation::Kind::Mtext;
  placed.text = text;
  placed.rotationRad = angle;
  const double h = std::max<double>(CadAnnotationHeightWorld(placed, st.drawing.modelUnitsPerPlottedInch), 1.e-6f);
  // Part 0 stands on the line (bottom centre), part 1 hangs under it (top centre), a little clear of it.
  const bool under = link.part == 1;
  placed.mtextAttach = under ? 2 : 8;
  const double lift = (under ? -0.5 : 0.5) * h;
  placed.insX = s.a[0] + t * dx - lift * std::sin(angle);
  placed.insY = s.a[1] + t * dy + lift * std::cos(angle);
  placed.insZ = s.a[2] + t * (s.b[2] - s.a[2]);
  // A frame wide enough never to wrap: the text is centred in it.
  double width = (static_cast<double>(text.size()) + 2.0) * h;
  if (st.measureAnnotationText) {
    float pw = 0.f, ph = 0.f;
    st.measureAnnotationText(100.f, text, placed.fontFamily, &pw, &ph);
    if (pw > 0.0) width = std::max(width, pw * h / 100.0 + 2.0 * h);
  }
  CadMtextPlaceFrame(placed, width, 1.667 * h);
  link.placed = true;
  link.placedX = placed.insX;
  link.placedY = placed.insY;
  placed.lineLabel = link;

  const bool changed = placed.text != label.text || placed.kind != label.kind ||
                       placed.mtextAttach != label.mtextAttach || placed.rotationRad != label.rotationRad ||
                       placed.insX != label.insX || placed.insY != label.insY || placed.insZ != label.insZ ||
                       placed.boxMinX != label.boxMinX || placed.boxMaxX != label.boxMaxX ||
                       placed.boxMinY != label.boxMinY || placed.boxMaxY != label.boxMaxY ||
                       placed.lineLabel != label.lineLabel;
  if (changed) label = std::move(placed);
  return changed ? Placed::Changed : Placed::Same;
}

std::string Prompt(int style) {
  return std::string("ADDLINELABELS: Select a line or polyline segment to label (") + LineLabelStyleName(style) +
         ") or type a style name | Enter or ESC ends";
}

} // namespace

const char* LineLabelStyleName(int style) {
  const StyleDef* def = FindStyleDef(style);
  return def ? def->name : "";
}

std::string LineLabelDistanceText(const AppCommandState& st, double length, int decimals) {
  const std::string text = FormatLinear(length, decimals);
  const int units = st.drawing.drawingInsUnits;
  if (units == 2 || units == 21) return text + "'";  // feet and US survey feet: the surveyor's foot mark
  const std::string abbrev = CadDrawingInsUnitsAbbrev(units);
  return abbrev.empty() ? text : text + " " + abbrev;
}

int FindLineLabelStyle(const std::string& name) {
  const std::string key = Squeezed(name);
  if (key.empty()) return 0;
  if (std::all_of(key.begin(), key.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; })) {
    const int n = key.size() <= 2 ? std::stoi(key) : 0;
    return FindStyleDef(n) ? n : 0;
  }
  for (int i = 1; i <= kLineLabelStyleCount; ++i)
    if (Squeezed(kStyles[i - 1].name) == key) return i;
  return 0;
}

std::string LineLabelText(const AppCommandState& st, int style, const double a[3], const double b[3]) {
  const StyleDef* def = FindStyleDef(style);
  if (!def) return {};
  const std::string first = MeasureText(st, def->first, def->north, a, b);
  if (def->second == Measure::None) return first;
  return first + (def->sameLine ? "  " : "\n") + MeasureText(st, def->second, def->north, a, b);
}

bool AddLineLabelAt(AppCommandState& st, double localX, double localY, int style, std::vector<std::string>& log) {
  if (ActiveProjectPointsReadOnly(st)) {
    log.push_back(kReadOnly);
    return false;
  }
  if (!FindStyleDef(style)) {
    log.push_back("ADDLINELABELS - choose a line label style first.");
    return false;
  }
  SelectedEntity hit{};
  double d2 = 0.0;
  if (!PickClosestCadEntity(st, localX, localY, CadOffsetEntityPickTolWorld(st), &hit, &d2)) {
    log.push_back("ADDLINELABELS - nothing under the cursor; pick a line or a polyline segment.");
    return false;
  }
  EnsureEntityIds(st);
  CadLineLabelLink link;
  link.style = static_cast<std::uint8_t>(style);
  if (hit.type == SelectedEntity::Type::Annotation && hit.index >= 0 &&
      static_cast<std::size_t>(hit.index) < st.drawing.cadAnnotations.size() &&
      st.drawing.cadAnnotations[static_cast<std::size_t>(hit.index)].lineLabel.lineId != 0) {
    // A click on a label already on the line labels that line again.
    const CadLineLabelLink& on = st.drawing.cadAnnotations[static_cast<std::size_t>(hit.index)].lineLabel;
    link.lineId = on.lineId;
    link.segment = on.segment;
  } else if (hit.type == SelectedEntity::Type::LineSeg || hit.type == SelectedEntity::Type::Polyline) {
    const auto& attrs = hit.type == SelectedEntity::Type::LineSeg ? st.drawing.userLineAttrs : st.drawing.userPolylineAttrs;
    if (hit.index < 0 || static_cast<std::size_t>(hit.index) >= attrs.size() || attrs[static_cast<std::size_t>(hit.index)].id == 0) {
      log.push_back("ADDLINELABELS - that line has no stable drawing identifier.");
      return false;
    }
    link.lineId = attrs[static_cast<std::size_t>(hit.index)].id;
    if (hit.type == SelectedEntity::Type::Polyline) {
      PolylineView view;
      if (!ViewPolyline(st, hit.index, &view) || (link.segment = NearestSegment(st, view, localX, localY)) < 0) {
        log.push_back("ADDLINELABELS - that polyline has no segments.");
        return false;
      }
    }
  } else {
    log.push_back("ADDLINELABELS - pick a line or a straight polyline segment.");
    return false;
  }
  const auto byId = LinesById(st);
  const auto it = byId.find(link.lineId);
  Segment s;
  if (it != byId.end() && it->second.polyline) {
    PolylineView view;
    double bulge = 0.0;
    if (ViewPolyline(st, it->second.index, &view) && PolylineSegment(st, view, link.segment, &s, &bulge) && bulge != 0.0) {
      log.push_back("ADDLINELABELS - that segment is an arc; curve labels are not available yet. Pick a straight segment.");
      return false;
    }
  }
  if (it == byId.end() || !ResolveSegment(st, it->second, link, localX, localY, &s)) {
    log.push_back("ADDLINELABELS - that segment cannot be labelled.");
    return false;
  }
  link.param = SegmentParam(s, localX, localY);
  link.groupId = AllocEntityId(st);
  PushUndoSnapshot(st, "Add line label");
  CadAnnotation label;
  label.kind = CadAnnotation::Kind::Mtext;
  label.plottedHeightInches = st.drawing.defaultPlottedTextHeightInches;
  StampActiveTextStyleOnNewText(st, label);
  // An "over" style is two one-line MTEXTs, one each side of the line, so the line always runs between them.
  std::string shown;
  for (std::uint8_t part = 0; part < 2; ++part) {
    CadAnnotation placed = label;
    placed.lineLabel = link;
    placed.lineLabel.part = part;
    if (PlaceLabel(st, placed, s) == Placed::Gone) break;
    shown += (part == 0 ? "" : " / ") + placed.text;
    st.drawing.cadAnnotations.push_back(std::move(placed));
    st.drawing.cadAnnotationAttrs.push_back(MakeNewEntityAttrs(st));
  }
  log.push_back("ADDLINELABELS - " + std::string(LineLabelStyleName(style)) + ": " + shown);
  BumpCadGpuCache(st);
  return true;
}

void RefreshLineLabels(AppCommandState& st) {
  // Block editing swaps the model geometry for the block's: the labels' lines are only stashed.
  if (st.blockEditActive) return;
  auto& annotations = st.drawing.cadAnnotations;
  if (std::none_of(annotations.begin(), annotations.end(), [](const CadAnnotation& a) { return a.lineLabel.lineId != 0; }))
    return;
  const auto byId = LinesById(st);
  bool changed = false;
  // Pass 1: resolve segments (re-associating after polyline vertex edits) and erase labels whose line/segment is gone.
  for (std::size_t i = annotations.size(); i-- > 0;) {
    CadAnnotation& label = annotations[i];
    if (label.lineLabel.lineId == 0) continue;
    const auto it = byId.find(label.lineLabel.lineId);
    Segment s;
    CadLineLabelLink link = label.lineLabel;
    if (it == byId.end() || !ResolveSegment(st, it->second, link, label.insX, label.insY, &s)) {
      EraseCadAnnotationAtIndex(st, i);
      changed = true;
      continue;
    }
    if (link != label.lineLabel) {
      label.lineLabel = link;
      changed = true;
    }
  }
  // Pass 2: synchronize segment and user drags across parts that share a logical label groupId.
  std::unordered_map<std::uint64_t, int> groupSegment;
  std::unordered_map<std::uint64_t, double> movedGroupParam;
  for (const CadAnnotation& label : annotations) {
    const CadLineLabelLink& link = label.lineLabel;
    if (link.lineId == 0 || link.groupId == 0) continue;
    if (link.part == 0 || groupSegment.find(link.groupId) == groupSegment.end())
      groupSegment[link.groupId] = link.segment;
  }
  for (CadAnnotation& label : annotations) {
    CadLineLabelLink& link = label.lineLabel;
    if (link.lineId == 0 || link.groupId == 0) continue;
    const auto segIt = groupSegment.find(link.groupId);
    if (segIt != groupSegment.end() && link.segment != segIt->second) {
      link.segment = segIt->second;
      changed = true;
    }
    if (link.placed && (label.insX != link.placedX || label.insY != link.placedY)) {
      const auto it = byId.find(link.lineId);
      Segment s;
      CadLineLabelLink tmp = link;
      if (it != byId.end() && ResolveSegment(st, it->second, tmp, label.insX, label.insY, &s))
        movedGroupParam[link.groupId] = SegmentParam(s, label.insX, label.insY);
    }
  }
  // Pass 3: place every surviving label, applying any synchronized group move.
  for (std::size_t i = annotations.size(); i-- > 0;) {
    CadAnnotation& label = annotations[i];
    if (label.lineLabel.lineId == 0) continue;
    const auto it = byId.find(label.lineLabel.lineId);
    Segment s;
    CadLineLabelLink link = label.lineLabel;
    if (it == byId.end() || !ResolveSegment(st, it->second, link, label.insX, label.insY, &s)) {
      EraseCadAnnotationAtIndex(st, i);
      changed = true;
      continue;
    }
    if (link.groupId != 0) {
      const auto movedIt = movedGroupParam.find(link.groupId);
      if (movedIt != movedGroupParam.end()) {
        link.param = movedIt->second;
        link.placed = false;
      }
    }
    label.lineLabel = link;
    const Placed placed = PlaceLabel(st, label, s);
    if (placed == Placed::Gone) EraseCadAnnotationAtIndex(st, i);
    changed = changed || placed != Placed::Same;
  }
  if (changed) BumpCadGpuCacheOnly(st);
}

void RefreshLineLabels(AppCommandState& st, std::uint64_t renderRevision) {
  if (renderRevision == st.lineLabelsRevisionSeen) return;
  st.lineLabelsRevisionSeen = renderRevision;
  RefreshLineLabels(st);
}

namespace stepengine {

/// Picks lines until Enter or ESC. The style is \c AppCommandState::lineLabelStyle, read at every pick,
/// so a style chosen in the Add Labels window applies to the next pick.
class AddLineLabelsSession final : public CommandSession {
public:
  CadCommandKind kind() const override { return CadCommandKind::AddLineLabels; }
  StepDescriptor currentStep(const AppCommandState& st) const override {
    return StepDescriptor::Custom(Prompt(st.lineLabelStyle), StepClickRoute::RawEntityPick, BlankEnterPolicy::Custom);
  }
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine, std::vector<std::string>& log) override {
    const int found = FindLineLabelStyle(trimmedLine);
    if (found == 0) {
      log.push_back("ADDLINELABELS - no line label style \"" + trimmedLine + "\"; pick a line, or press Enter to end.");
      return StepSubmitResult::Handled;
    }
    st.lineLabelStyle = found;
    log.push_back(Prompt(found));
    return StepSubmitResult::Handled;
  }
  StepSubmitResult onBlankEnter(AppCommandState&, std::vector<std::string>& log) override {
    log.push_back("ADDLINELABELS ended.");
    return StepSubmitResult::Finished;
  }
  void onViewportPick(AppCommandState& st, const StepPickInput& pick, std::vector<std::string>& log) override {
    (void)AddLineLabelAt(st, pick.localX, pick.localY, st.lineLabelStyle, log);
  }
  void onCancel(AppCommandState&, std::vector<std::string>& log) override { log.push_back("ADDLINELABELS ended."); }
};

} // namespace stepengine

void RunAddLineLabels(AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
  if (ActiveProjectPointsReadOnly(st)) {
    log.push_back(kReadOnly);
    return;
  }
  int style = st.lineLabelStyle;
  const std::string requested = StringUtil::trimCopy(args);
  if (!requested.empty()) {
    style = FindLineLabelStyle(requested);
    if (style == 0) {
      log.push_back("ADDLINELABELS - no line label style \"" + requested + "\". Styles: 1-" +
                    std::to_string(kLineLabelStyleCount) + " or a name such as \"Bearing over Distance\".");
      return;
    }
  }
  if (!FindStyleDef(style)) style = static_cast<int>(LineLabelStyle::BearingOverDistance);
  st.lineLabelStyle = style;
  if (st.active != CadCommandKind::None) stepengine::CancelActiveSession(st, log);
  stepengine::BeginSession(st, std::make_unique<stepengine::AddLineLabelsSession>(), true);
  if (++st.lineLabelSessionId == 0) st.lineLabelSessionId = 1;
  log.push_back(Prompt(style));
}

namespace stepengine {

void RegisterLineLabelCommands(CommandRegistry& reg) {
  reg.Add({"addlinelabels", "linelabel, addlinelabel",
           "Label lines and straight polyline segments (Annotate > Add Labels > Line and Curve): ADDLINELABELS [<style>], then pick until Enter",
           CadCommandKind::AddLineLabels, true, true,
           [](AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
             RunAddLineLabels(st, args, log);
           }});
}

} // namespace stepengine

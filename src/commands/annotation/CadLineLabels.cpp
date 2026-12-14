#include "annotation/CadLineLabels.hpp"

#include "CadCommandsInternal.hpp"
#include "alignment/CadAlignmentCommands.hpp"
#include "engine/CommandRegistry.hpp"
#include "engine/StepEngine.hpp"
#include <GoSurvey/Core/AngleFormat.hpp>
#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/StringUtil.hpp>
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

constexpr double kPi = 3.14159265358979323846;
constexpr double kRadToDeg = 180.0 / kPi;

const char* const kStyleNames[kLineLabelStyleCount] = {
    "Bearing and Distance",
    "Bearing Only",
    "Bearing over Distance",
    "Distance Only",
    "Geodetic Azimuth over Distance",
    "Geodetic Bearing over Distance",
    "Grade Only",
    "Grade over Distance",
    "Grid Azimuth over Distance",
    "Grid Bearing over Distance",
    "Slope Only",
    "Slope over Distance",
};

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

/// The segment's direction in the zone's grid (\p geodetic: from true north instead), clockwise from
/// north in degrees. Falls back to the drawing's own direction when the drawing has no location or the
/// zone cannot convert the points, so a label always reads something sensible.
double DirectionDeg(const AppCommandState& st, const double a[3], const double b[3], bool grid, bool geodetic) {
  const double plain = AzimuthDeg(b[0] - a[0], b[1] - a[1]);
  if (!grid || !st.drawing.drawingSettings.Geolocated()) return plain;
  const geo::GeoResult ga = DrawingPointToGrid(st, a[0], a[1]);
  const geo::GeoResult gb = DrawingPointToGrid(st, b[0], b[1]);
  if (!ga.ok || !gb.ok) return plain;
  const double gridAz = AzimuthDeg(gb.x - ga.x, gb.y - ga.y);
  if (!geodetic) return gridAz;
  // True north at the midpoint, seen in the grid: step a little north in latitude and back to grid.
  const std::string& zone = st.drawing.drawingSettings.zoneCode;
  const double me = 0.5 * (ga.x + gb.x), mn = 0.5 * (ga.y + gb.y);
  const geo::GeoResult ll = geo::GridToLatLong(zone, me, mn);
  if (!ll.ok) return gridAz;
  const geo::GeoResult north = geo::LatLongToGrid(zone, ll.x, ll.y + 1.e-4);
  if (!north.ok) return gridAz;
  return Normalize360(gridAz - AzimuthDeg(north.x - me, north.y - mn));
}

std::string DistanceText(const AppCommandState& st, double length) {
  std::string text = FormatLinear(length, st.displayLinearPrecision);
  const int units = st.drawing.drawingInsUnits;
  if (units == 2 || units == 21) text += "'";  // feet, US survey feet
  else if (units == 6) text += " m";
  return text;
}

/// One end of a labelled segment, LOCAL coordinates.
struct Segment {
  double a[3]{};
  double b[3]{};
};

/// Segment \p segment of the LINE or polyline with stable id \p id. False when the line, or that
/// segment of it, is gone or is an arc.
bool FindSegment(const AppCommandState& st, const std::unordered_map<std::uint64_t, std::pair<int, int>>& byId,
                 std::uint64_t id, int segment, Segment* out) {
  const auto it = byId.find(id);
  if (it == byId.end()) return false;
  const auto& d = st.drawing;
  const int index = it->second.second;
  if (it->second.first == 0) {
    if (segment != 0) return false;
    const double* p = &d.userLinesFlat[static_cast<std::size_t>(index) * 6];
    std::copy(p, p + 3, out->a);
    std::copy(p + 3, p + 6, out->b);
    return true;
  }
  const int begin = d.userPolylineOffsets[static_cast<std::size_t>(index)];
  const int end = d.userPolylineOffsets[static_cast<std::size_t>(index) + 1];
  const int count = end - begin;
  const bool closed = static_cast<std::size_t>(index) < d.userPolylineClosed.size() &&
                      d.userPolylineClosed[static_cast<std::size_t>(index)] != 0;
  const int segments = closed ? count : count - 1;
  if (segment < 0 || segment >= segments || count < 2) return false;
  const int v0 = begin + segment;
  const int v1 = begin + (segment + 1) % count;
  if (static_cast<std::size_t>(v0) < d.userPolylineVertsBulge.size() &&
      d.userPolylineVertsBulge[static_cast<std::size_t>(v0)] != 0.f)
    return false;
  std::copy(&d.userPolylineVerts[static_cast<std::size_t>(v0) * 3], &d.userPolylineVerts[static_cast<std::size_t>(v0) * 3] + 3, out->a);
  std::copy(&d.userPolylineVerts[static_cast<std::size_t>(v1) * 3], &d.userPolylineVerts[static_cast<std::size_t>(v1) * 3] + 3, out->b);
  return true;
}

/// Stable id → (0 = LINE / 1 = polyline, index).
std::unordered_map<std::uint64_t, std::pair<int, int>> LinesById(const AppCommandState& st) {
  std::unordered_map<std::uint64_t, std::pair<int, int>> byId;
  const auto& d = st.drawing;
  const std::size_t lines = std::min(d.userLinesFlat.size() / 6, d.userLineAttrs.size());
  for (std::size_t i = 0; i < lines; ++i)
    if (d.userLineAttrs[i].id != 0) byId[d.userLineAttrs[i].id] = {0, static_cast<int>(i)};
  const std::size_t polylines = d.userPolylineOffsets.empty() ? 0 : d.userPolylineOffsets.size() - 1;
  for (std::size_t i = 0; i < std::min(polylines, d.userPolylineAttrs.size()); ++i)
    if (d.userPolylineAttrs[i].id != 0) byId[d.userPolylineAttrs[i].id] = {1, static_cast<int>(i)};
  return byId;
}

/// The text of part \p part of a label: a one-line style has only part 0; an "over" style has its top
/// line as part 0 and its bottom line as part 1. Empty when the style has no such part.
std::string PartText(const std::string& text, int part) {
  const std::size_t split = text.find('\n');
  if (split == std::string::npos) return part == 0 ? text : std::string{};
  return part == 0 ? text.substr(0, split) : part == 1 ? text.substr(split + 1) : std::string{};
}

enum class Placed { Same, Changed, Gone };

/// Writes text, position and angle of \p label for its segment. Gone when its style has no such part.
Placed PlaceLabel(const AppCommandState& st, CadAnnotation& label, const Segment& s) {
  const double t = std::clamp(label.lineLabelParam, 0.0, 1.0);
  const double dx = s.b[0] - s.a[0], dy = s.b[1] - s.a[1];
  // Along the line, turned so it never reads upside down.
  double angle = std::atan2(dy, dx);
  if (std::cos(angle) < -1.e-9 || (std::fabs(std::cos(angle)) <= 1.e-9 && std::sin(angle) < 0.0)) angle += kPi;
  if (angle > kPi) angle -= 2.0 * kPi;
  const std::string text = PartText(LineLabelText(st, label.lineLabelStyle, s.a, s.b), label.lineLabelPart);
  if (text.empty()) return Placed::Gone;

  CadAnnotation placed = label;
  placed.kind = CadAnnotation::Kind::Mtext;
  placed.text = text;
  placed.rotationRad = static_cast<float>(angle);
  const float h = std::max(CadAnnotationHeightWorld(placed, st.drawing.modelUnitsPerPlottedInch), 1.e-6f);
  // Part 0 stands on the line (bottom centre), part 1 hangs under it (top centre), a little clear of it.
  const bool under = label.lineLabelPart == 1;
  placed.mtextAttach = under ? 2 : 8;
  const double lift = (under ? -0.5 : 0.5) * h;
  placed.insX = static_cast<float>(s.a[0] + t * dx - lift * std::sin(angle));
  placed.insY = static_cast<float>(s.a[1] + t * dy + lift * std::cos(angle));
  placed.insZ = static_cast<float>(s.a[2] + t * (s.b[2] - s.a[2]));
  // A frame wide enough never to wrap: the text is centred in it.
  float width = (static_cast<float>(text.size()) + 2.f) * h;
  if (st.measureAnnotationText) {
    float pw = 0.f, ph = 0.f;
    st.measureAnnotationText(100.f, text, placed.fontFamily, &pw, &ph);
    if (pw > 0.f) width = std::max(width, pw * h / 100.f + 2.f * h);
  }
  CadMtextPlaceFrame(placed, width, 1.667f * h);

  const bool changed = placed.text != label.text || placed.kind != label.kind ||
                       placed.mtextAttach != label.mtextAttach || placed.rotationRad != label.rotationRad ||
                       placed.insX != label.insX || placed.insY != label.insY || placed.insZ != label.insZ ||
                       placed.boxMinX != label.boxMinX || placed.boxMaxX != label.boxMaxX ||
                       placed.boxMinY != label.boxMinY || placed.boxMaxY != label.boxMaxY;
  if (changed) label = std::move(placed);
  return changed ? Placed::Changed : Placed::Same;
}

/// Index of the straight segment of polyline \p pl nearest (x, y), or -1; \p arc is set when the
/// nearest segment is an arc.
int NearestPolylineSegment(const AppCommandState& st, int pl, double x, double y, bool* arc) {
  const auto& d = st.drawing;
  const int begin = d.userPolylineOffsets[static_cast<std::size_t>(pl)];
  const int count = d.userPolylineOffsets[static_cast<std::size_t>(pl) + 1] - begin;
  const bool closed = static_cast<std::size_t>(pl) < d.userPolylineClosed.size() && d.userPolylineClosed[static_cast<std::size_t>(pl)] != 0;
  const int segments = count < 2 ? 0 : closed ? count : count - 1;
  int best = -1;
  double bestD2 = 0.0;
  for (int i = 0; i < segments; ++i) {
    const double* p = &d.userPolylineVerts[static_cast<std::size_t>(begin + i) * 3];
    const double* q = &d.userPolylineVerts[static_cast<std::size_t>(begin + (i + 1) % count) * 3];
    const double ex = q[0] - p[0], ey = q[1] - p[1];
    const double len2 = ex * ex + ey * ey;
    const double u = len2 > 0.0 ? std::clamp(((x - p[0]) * ex + (y - p[1]) * ey) / len2, 0.0, 1.0) : 0.0;
    const double cx = p[0] + u * ex - x, cy = p[1] + u * ey - y;
    const double d2 = cx * cx + cy * cy;
    if (best < 0 || d2 < bestD2) { best = i; bestD2 = d2; }
  }
  *arc = best >= 0 && static_cast<std::size_t>(begin + best) < d.userPolylineVertsBulge.size() &&
         d.userPolylineVertsBulge[static_cast<std::size_t>(begin + best)] != 0.f;
  return best;
}

std::string Prompt(int style) {
  return std::string("ADDLINELABELS: Select a line or polyline segment to label (") + LineLabelStyleName(style) +
         ") or type a style name | Enter or ESC ends";
}

} // namespace

const char* LineLabelStyleName(int style) {
  return style >= 1 && style <= kLineLabelStyleCount ? kStyleNames[style - 1] : "";
}

int FindLineLabelStyle(const std::string& name) {
  const std::string key = Squeezed(name);
  if (key.empty()) return 0;
  if (std::all_of(key.begin(), key.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; })) {
    const int n = key.size() <= 2 ? std::stoi(key) : 0;
    return n >= 1 && n <= kLineLabelStyleCount ? n : 0;
  }
  for (int i = 1; i <= kLineLabelStyleCount; ++i)
    if (Squeezed(kStyleNames[i - 1]) == key) return i;
  return 0;
}

std::string LineLabelText(const AppCommandState& st, int style, const double a[3], const double b[3]) {
  using S = LineLabelStyle;
  const S s = static_cast<S>(style);
  const double run = std::hypot(b[0] - a[0], b[1] - a[1]);
  const double rise = b[2] - a[2];
  const AngleDisplaySettings user = CadAngleDisplaySettings(st);
  AngleDisplaySettings bearing = user;
  bearing.type = AngleDisplayType::Surveyor;
  AngleDisplaySettings azimuth = user;
  azimuth.type = user.type == AngleDisplayType::DecimalDegrees ? AngleDisplayType::DecimalDegrees : AngleDisplayType::DegMinSec;
  azimuth.clockwise = true;
  azimuth.baseDeg = 0.0;
  const bool grid = s == S::GridAzimuthOverDistance || s == S::GridBearingOverDistance ||
                    s == S::GeodeticAzimuthOverDistance || s == S::GeodeticBearingOverDistance;
  const bool geodetic = s == S::GeodeticAzimuthOverDistance || s == S::GeodeticBearingOverDistance;
  const double direction = DirectionDeg(st, a, b, grid, geodetic);
  const std::string distance = DistanceText(st, run);
  const std::string grade = run > 1.e-9 ? FormatLinear(rise / run * 100.0, st.displayLinearPrecision) + "%" : "Vertical";
  const std::string slope = std::fabs(rise) <= 1.e-9 ? "Flat"
                            : FormatLinear(run / std::fabs(rise), st.displayLinearPrecision) + ":1";
  switch (s) {
    case S::BearingAndDistance: return FormatBearing(direction, bearing) + "  " + distance;
    case S::BearingOnly: return FormatBearing(direction, bearing);
    case S::BearingOverDistance:
    case S::GeodeticBearingOverDistance:
    case S::GridBearingOverDistance: return FormatBearing(direction, bearing) + "\n" + distance;
    case S::DistanceOnly: return distance;
    case S::GeodeticAzimuthOverDistance:
    case S::GridAzimuthOverDistance: return FormatBearing(direction, azimuth) + "\n" + distance;
    case S::GradeOnly: return grade;
    case S::GradeOverDistance: return grade + "\n" + distance;
    case S::SlopeOnly: return slope;
    case S::SlopeOverDistance: return slope + "\n" + distance;
  }
  return distance;
}

bool AddLineLabelAt(AppCommandState& st, double localX, double localY, int style, std::vector<std::string>& log) {
  if (ActiveProjectPointsReadOnly(st)) {
    log.push_back("ADDLINELABELS - the project is read-only; nothing was labelled.");
    return false;
  }
  if (style < 1 || style > kLineLabelStyleCount) {
    log.push_back("ADDLINELABELS - choose a line label style first.");
    return false;
  }
  SelectedEntity hit{};
  float d2 = 0.f;
  if (!PickClosestCadEntity(st, localX, localY, CadOffsetEntityPickTolWorld(st), &hit, &d2)) {
    log.push_back("ADDLINELABELS - nothing under the cursor; pick a line or a polyline segment.");
    return false;
  }
  int segment = 0;
  if (hit.type == SelectedEntity::Type::Polyline) {
    bool arc = false;
    segment = NearestPolylineSegment(st, hit.index, localX, localY, &arc);
    if (segment < 0) {
      log.push_back("ADDLINELABELS - that polyline has no segments.");
      return false;
    }
    if (arc) {
      log.push_back("ADDLINELABELS - that segment is an arc; curve labels are not available yet. Pick a straight segment.");
      return false;
    }
  } else if (hit.type != SelectedEntity::Type::LineSeg) {
    log.push_back("ADDLINELABELS - pick a line or a straight polyline segment.");
    return false;
  }
  EnsureEntityIds(st);
  const auto& attrs = hit.type == SelectedEntity::Type::LineSeg ? st.drawing.userLineAttrs : st.drawing.userPolylineAttrs;
  if (hit.index < 0 || static_cast<std::size_t>(hit.index) >= attrs.size() || attrs[static_cast<std::size_t>(hit.index)].id == 0) {
    log.push_back("ADDLINELABELS - that line has no stable drawing identifier.");
    return false;
  }
  const std::uint64_t id = attrs[static_cast<std::size_t>(hit.index)].id;
  Segment s;
  if (!FindSegment(st, LinesById(st), id, segment, &s)) {
    log.push_back("ADDLINELABELS - that segment cannot be labelled.");
    return false;
  }
  PushUndoSnapshot(st, "Add line label");
  CadAnnotation label;
  label.kind = CadAnnotation::Kind::Mtext;
  label.lineLabelForId = id;
  label.lineLabelSegment = segment;
  label.lineLabelParam = 0.5;
  label.lineLabelStyle = static_cast<std::uint8_t>(style);
  label.plottedHeightInches = st.drawing.defaultPlottedTextHeightInches;
  StampActiveTextStyleOnNewText(st, label);
  // An "over" style is two one-line MTEXTs, one each side of the line, so the line always runs between them.
  std::string shown;
  for (std::uint8_t part = 0; part < 2; ++part) {
    CadAnnotation placed = label;
    placed.lineLabelPart = part;
    if (PlaceLabel(st, placed, s) == Placed::Gone) break;
    shown += (part == 0 ? "" : " / ") + placed.text;
    st.drawing.cadAnnotations.push_back(std::move(placed));
    st.drawing.cadAnnotationAttrs.push_back(MakeNewEntityAttrs(st));
  }
  log.push_back("ADDLINELABELS - " + std::string(LineLabelStyleName(style)) + ": " + shown);
  BumpCadGpuCache(st);
  return true;
}

void RefreshLineLabels(AppCommandState& st, std::uint64_t renderRevision) {
  if (renderRevision == st.lineLabelsRevisionSeen) return;
  st.lineLabelsRevisionSeen = renderRevision;
  // Block editing swaps the model geometry for the block's: the labels' lines are only stashed.
  if (st.blockEditActive) return;
  auto& annotations = st.drawing.cadAnnotations;
  if (std::none_of(annotations.begin(), annotations.end(), [](const CadAnnotation& a) { return a.lineLabelForId != 0; }))
    return;
  const auto byId = LinesById(st);
  bool changed = false;
  for (std::size_t i = annotations.size(); i-- > 0;) {
    CadAnnotation& label = annotations[i];
    if (label.lineLabelForId == 0) continue;
    Segment s;
    if (!FindSegment(st, byId, label.lineLabelForId, label.lineLabelSegment, &s)) {
      EraseCadAnnotationAtIndex(st, i);
      changed = true;
      continue;
    }
    const Placed placed = PlaceLabel(st, label, s);
    if (placed == Placed::Gone) EraseCadAnnotationAtIndex(st, i);
    changed = changed || placed != Placed::Same;
  }
  if (changed) BumpCadGpuCacheOnly(st);
}

namespace stepengine {

class AddLineLabelsSession final : public CommandSession {
public:
  int style = static_cast<int>(LineLabelStyle::BearingOverDistance);

  CadCommandKind kind() const override { return CadCommandKind::AddLineLabels; }
  StepDescriptor currentStep(const AppCommandState&) const override {
    return StepDescriptor::Custom(Prompt(style), StepClickRoute::RawEntityPick, BlankEnterPolicy::Custom);
  }
  StepSubmitResult onText(AppCommandState& st, const std::string& trimmedLine, std::vector<std::string>& log) override {
    const int found = FindLineLabelStyle(trimmedLine);
    if (found == 0) {
      log.push_back("ADDLINELABELS - no line label style \"" + trimmedLine + "\"; pick a line, or press Enter to end.");
      return StepSubmitResult::Handled;
    }
    style = found;
    st.lineLabelStyle = found;
    log.push_back(Prompt(style));
    return StepSubmitResult::Handled;
  }
  StepSubmitResult onBlankEnter(AppCommandState&, std::vector<std::string>& log) override {
    log.push_back("ADDLINELABELS ended.");
    return StepSubmitResult::Finished;
  }
  void onViewportPick(AppCommandState& st, const StepPickInput& pick, std::vector<std::string>& log) override {
    (void)AddLineLabelAt(st, pick.localX, pick.localY, style, log);
  }
  void onCancel(AppCommandState&, std::vector<std::string>& log) override { log.push_back("ADDLINELABELS ended."); }
};

} // namespace stepengine

void RunAddLineLabels(AppCommandState& st, const std::string& args, std::vector<std::string>& log) {
  if (ActiveProjectPointsReadOnly(st)) {
    log.push_back("ADDLINELABELS - the project is read-only; nothing was labelled.");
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
  if (style < 1 || style > kLineLabelStyleCount) style = static_cast<int>(LineLabelStyle::BearingOverDistance);
  st.lineLabelStyle = style;
  if (st.active != CadCommandKind::None) stepengine::CancelActiveSession(st, log);
  auto session = std::make_unique<stepengine::AddLineLabelsSession>();
  session->style = style;
  stepengine::BeginSession(st, std::move(session), true);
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

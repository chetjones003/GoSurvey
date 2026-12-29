#include "CadCommandsInternal.hpp"
#include "CadCoordinateFrame.hpp"
#include "SurveyPointActions.hpp"
#include "surface/CadSurfaceInternal.hpp"

#include <GoSurvey/Terrain/surfacequery.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <map>
#include <optional>
#include <sstream>
#include <unordered_set>

namespace {

enum class SpotKind { Extremum, GradeBreak };

struct AutoSpotCandidate {
  double x, y, z, strength;
  SpotKind kind;
};

constexpr double kCoincidentSpotTolerance = 1.e-6;

class SpotSpacingGrid {
public:
  explicit SpotSpacingGrid(double cellWidth) : m_cellWidth(cellWidth) {}

  void Add(const AutoSpotCandidate& spot) {
    m_cells[CellAt(spot.x, spot.y)].push_back(spot);
  }

  template <typename Matches>
  bool HasNearby(const AutoSpotCandidate& spot, Matches matches) const {
    const auto [x, y] = CellAt(spot.x, spot.y);
    for (int dx = -1; dx <= 1; ++dx) {
      for (int dy = -1; dy <= 1; ++dy) {
        const auto cell = m_cells.find({x + dx, y + dy});
        if (cell == m_cells.end()) continue;
        for (const auto& other : cell->second)
          if (matches(other)) return true;
      }
    }
    return false;
  }

private:
  using Cell = std::pair<double, double>;

  Cell CellAt(double x, double y) const {
    return {std::floor(x / m_cellWidth), std::floor(y / m_cellWidth)};
  }

  double m_cellWidth;
  std::map<Cell, std::vector<AutoSpotCandidate>> m_cells;
};

std::vector<AutoSpotCandidate> SurfaceAutoSpotCandidates(const AppCommandState& st, const CadSurface& surface) {
  const auto& options = surface.autoSpots;
  if (!options.enabled || !surface.tin || surface.tin->indices.empty()) return {};
  const auto& xyz = surface.tin->vertsXyz;
  const auto& indices = surface.tin->indices;
  const std::size_t count = xyz.size() / 3;
  const double infinity = std::numeric_limits<double>::infinity();
  std::vector<AutoSpotCandidate> candidates;
  if (options.highs || options.lows) {
    std::vector<double> low(count, infinity), high(count, -infinity);
    for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
      for (std::size_t corner = 0; corner < 3; ++corner) {
        const std::size_t a = indices[i + corner], b = indices[i + (corner + 1) % 3];
        if (a >= count || b >= count || a == b) continue;
        const double za = xyz[3 * a + 2], zb = xyz[3 * b + 2];
        low[a] = std::min(low[a], zb);
        high[a] = std::max(high[a], zb);
        low[b] = std::min(low[b], za);
        high[b] = std::max(high[b], za);
      }
    }
    for (std::size_t i = 0; i < count; ++i) {
      if (!std::isfinite(low[i])) continue;
      const double z = xyz[3 * i + 2];
      const double peak = z - high[i], pit = low[i] - z;
      if (options.highs && peak > 0.0 && peak >= options.minimumRelief)
        candidates.push_back({xyz[3 * i], xyz[3 * i + 1], z, peak, SpotKind::Extremum});
      if (options.lows && pit > 0.0 && pit >= options.minimumRelief)
        candidates.push_back({xyz[3 * i], xyz[3 * i + 1], z, pit, SpotKind::Extremum});
    }
  }
  if (options.gradeBreaks) {
    const TinSurfaceQuery query(xyz, indices);
    std::unordered_set<std::uint64_t> visited;
    const auto addChain = [&](std::uint64_t id) {
      if (!visited.insert(id).second) return;
      ResolvedChain chain;
      if (!ResolveDefinitionChain(st, id, false, chain) || chain.verts.size() < 3) return;
      std::vector<std::optional<double>> elevations;
      elevations.reserve(chain.verts.size());
      for (auto& vertex : chain.verts) {
        CadCoord::LocalFromWorld(st, vertex[0], vertex[1], &vertex[0], &vertex[1]);
        double z = 0.0;
        elevations.push_back(query.elevationAt(vertex[0], vertex[1], &z) ? std::optional(z) : std::nullopt);
      }
      const std::size_t n = chain.verts.size();
      for (std::size_t i = chain.closed ? 0 : 1; i < (chain.closed ? n : n - 1); ++i) {
        const std::size_t prev = (i + n - 1) % n, next = (i + 1) % n;
        if (!elevations[prev] || !elevations[i] || !elevations[next]) continue;
        const auto& a = chain.verts[prev];
        const auto& b = chain.verts[i];
        const auto& c = chain.verts[next];
        const double runIn = std::hypot(b[0] - a[0], b[1] - a[1]);
        const double runOut = std::hypot(c[0] - b[0], c[1] - b[1]);
        if (runIn <= 1.e-9 || runOut <= 1.e-9) continue;
        const double z = *elevations[i];
        const double change = 100.0 * std::abs((*elevations[next] - z) / runOut -
                                               (z - *elevations[prev]) / runIn);
        if (change > 0.0 && change >= options.minimumSlopeChangePercent)
          candidates.push_back({b[0], b[1], z, change, SpotKind::GradeBreak});
      }
    };
    for (const auto& line : surface.breaklines) addChain(line.entityId);
    for (const auto& line : surface.corridorFeatureLines) addChain(line.entityId);
    if (surface.fieldToFinishBreaklines)
      for (const auto& attr : st.drawing.userPolylineAttrs)
        if (IsFieldBreakline(attr, st.drawing.fieldToFinish.library)) addChain(attr.id);
  }
  std::sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
    if (a.kind != b.kind) return a.kind < b.kind;
    if (a.strength != b.strength) return a.strength > b.strength;
    if (a.x != b.x) return a.x < b.x;
    return a.y < b.y;
  });
  return candidates;
}

}  // namespace

bool RefreshAutomaticSurfaceSpots(AppCommandState& st, const CadSurface& surface, std::uint64_t id) {
  const auto owned = [&](const CadAnnotation& label) {
    return label.surfaceLabelForId == id && label.surfaceLabelKind == kAutoSpotLabelKind;
  };
  std::vector<AutoSpotCandidate> selected;
  const auto candidates = SurfaceAutoSpotCandidates(st, surface);
  SpotSpacingGrid shots(kCoincidentSpotTolerance);
  if (!candidates.empty()) {
    std::unordered_set<int> visibleLabels;
    for (std::size_t i = 0; i < st.drawing.cadAnnotations.size(); ++i) {
      const auto& label = st.drawing.cadAnnotations[i];
      if (label.surveyPointLabelForId < 0 || label.text.empty()) continue;
      const auto* layer = i < st.drawing.cadAnnotationAttrs.size()
          ? FindDrawingLayerRowCi(st, st.drawing.cadAnnotationAttrs[i].layer) : nullptr;
      if (!layer || (layer->on && !layer->frozen)) visibleLabels.insert(label.surveyPointLabelForId);
    }
    for (const auto& point : st.drawing.surveyPoints) {
      if (!visibleLabels.count(point.id) || point.labelSuppressed) continue;
      const auto* layer = FindDrawingLayerRowCi(st, point.layer);
      if (layer && (!layer->on || layer->frozen)) continue;
      const auto& drawing = st.drawing;
      const auto style = std::find_if(drawing.surveyPointLabelStyles.begin(), drawing.surveyPointLabelStyles.end(),
                                      [&](const auto& value) { return value.name == point.labelStyleName; });
      const bool named = style != drawing.surveyPointLabelStyles.end() &&
                         (!style->components.empty() || !style->civilTextContents.empty());
      if (named && !style->civilTextContents.empty()) {
        const auto* marker = FindSurveyPointStyle(drawing.surveyPointStyles, point.styleName);
        const auto* labelLayer = FindDrawingLayerRowCi(st, CivilSurveyLabelLayer(point, *style, marker));
        if ((labelLayer && (!labelLayer->on || labelLayer->frozen)) ||
            (marker && marker->hasExplicitMarkerGeometry && !marker->displayComponents[1].visible)) continue;
      }
      const auto render = [&](const SurveyPoint& shot) {
        return named ? FormatSurveyPointWithLabelStyle(shot, *style, st.surveyPointDisplayPrecision,
                          drawing.worldDocumentOriginX, drawing.worldDocumentOriginY, SurveyPointLabelFormatOf(drawing))
                     : FormatSurveyPointLabelPlain(shot, shot.labelStyle, drawing.display.surveyLabelTemplates,
                          st.surveyPointDisplayPrecision, drawing.worldDocumentOriginX, drawing.worldDocumentOriginY);
      };
      // Use the same formatter as the shot's annotation so custom text and hidden components count correctly.
      SurveyPoint probe = point;
      probe.elevation += 1000.0;
      const std::string body = render(point);
      if (body.empty() || body == render(probe)) continue;
      shots.Add({point.easting, point.northing, point.elevation, 0, SpotKind::Extremum});
    }
    const double spacing = surface.autoSpots.minimumSpacing;
    SpotSpacingGrid generated(std::max(spacing, kCoincidentSpotTolerance));
    for (const auto& candidate : candidates) {
      const auto distance = [&](const AutoSpotCandidate& other) {
        return std::hypot(candidate.x - other.x, candidate.y - other.y);
      };
      if (shots.HasNearby(candidate, [&](const auto& other) {
            return distance(other) <= kCoincidentSpotTolerance &&
                   std::abs(candidate.z - other.z) <= kCoincidentSpotTolerance;
          }) || generated.HasNearby(candidate, [&](const auto& other) {
            const double gap = distance(other);
            return gap <= kCoincidentSpotTolerance || gap < spacing;
          })) continue;
      generated.Add(candidate);
      selected.push_back(candidate);
    }
  }
  std::vector<std::size_t> existing;
  for (std::size_t i = 0; i < st.drawing.cadAnnotations.size(); ++i)
    if (owned(st.drawing.cadAnnotations[i])) existing.push_back(i);
  const auto text = [&](double z) { return "Elev " + FormatLinear(z, st.displayLinearPrecision); };
  if (existing.size() == selected.size() &&
      std::equal(existing.begin(), existing.end(), selected.begin(), [&](std::size_t i, const auto& spot) {
        const auto& label = st.drawing.cadAnnotations[i];
        return label.insX == spot.x && label.insY == spot.y && label.text == text(spot.z);
      })) return false;

  for (auto it = existing.rbegin(); it != existing.rend(); ++it) EraseCadAnnotationAtIndex(st, *it);
  for (const auto& spot : selected) {
    CadAnnotation label;
    label.insX = spot.x;
    label.insY = spot.y;
    label.text = text(spot.z);
    label.plottedHeightInches = st.drawing.defaultPlottedTextHeightInches;
    label.surfaceLabelForId = id;
    label.surfaceLabelKind = kAutoSpotLabelKind;
    StampActiveTextStyleOnNewText(st, label);
    st.drawing.cadAnnotations.push_back(std::move(label));
    EntityAttributes attrs;
    attrs.layer = "0";
    attrs.id = AllocEntityId(st);
    st.drawing.cadAnnotationAttrs.push_back(std::move(attrs));
  }
  return true;
}

void RunAutomaticSurfaceSpots(AppCommandState& st, CadSurface& surface,
                              const std::vector<std::string>& f, std::vector<std::string>& log) {
  auto settings = surface.autoSpots;
  settings.enabled = true;
  if (f.size() == 3 && StringUtil::toLowerAsciiCopy(f[2]) == "off") {
    settings.enabled = false;
  } else if (f.size() != 2) {
    const auto threshold = [&](size_t i, double& value) {
      char* end = nullptr;
      value = std::strtod(f[i].c_str(), &end);
      return end != f[i].c_str() && *end == '\0' && std::isfinite(value) && value >= 0.0;
    };
    if (f.size() != 6 || !threshold(2, settings.minimumRelief) ||
        !threshold(3, settings.minimumSlopeChangePercent) || !threshold(4, settings.minimumSpacing)) {
      log.push_back("SURFLABEL — use AUTO[, relief, slope-change-percent, spacing, HIGH+LOW+BREAK] or AUTO, OFF.");
      return;
    }
    settings.highs = settings.lows = settings.gradeBreaks = false;
    std::istringstream types(StringUtil::toLowerAsciiCopy(f[5]));
    for (std::string type; std::getline(types, type, '+');) {
      type = StringUtil::trimCopy(type);
      if (type == "high") settings.highs = true;
      else if (type == "low") settings.lows = true;
      else if (type == "break") settings.gradeBreaks = true;
      else { log.push_back("SURFLABEL — choose HIGH, LOW or BREAK, joined with +."); return; }
    }
    if (!settings.highs && !settings.lows && !settings.gradeBreaks) {
      log.push_back("SURFLABEL — choose at least one label type.");
      return;
    }
  }
  PushUndoSnapshot(st, "Automatic surface spot elevations");
  EnsureEntityIds(st);
  surface.autoSpots = settings;
  const auto index = static_cast<std::size_t>(&surface - st.drawing.cadSurfaces.data());
  RefreshAutomaticSurfaceSpots(st, surface, st.drawing.cadSurfaceAttrs[index].id);
  BumpCadGpuCache(st);
  log.push_back(settings.enabled ? "SURFLABEL — automatic spot elevations enabled." :
                                  "SURFLABEL — automatic spot elevations disabled.");
}

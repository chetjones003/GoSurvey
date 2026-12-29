#include "CadCommands.hpp"

#include <GoSurvey/Core/StringUtil.hpp>
#include <GoSurvey/Core/Units.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <nlohmann/json.hpp>
#include <filesystem>
#include <unordered_set>
#include <limits>
#include <atomic>
#include <chrono>
#include <stdexcept>
#include <unordered_map>

namespace {

/// Point numbers a dynamic point table lists now, before any split: its listed points that still
/// exist, plus the current members of its point groups (then sorted by point number).
std::vector<int> SurveyPointTableIds(const AppCommandState& st, const CadTable& table,
                                     const std::unordered_map<int, const SurveyPoint*>& points) {
  std::vector<int> ids;
  for (int id : table.surveyPointIds)
    if (points.count(id) != 0) ids.push_back(id);
  if (!table.surveyPointGroups.empty()) {
    for (const std::string& name : table.surveyPointGroups) {
      const int group = FindPointGroupIndex(st, name);
      if (group < 0) continue;
      for (int index : ResolvePointGroup(st, st.drawing.pointGroups[static_cast<std::size_t>(group)]))
        ids.push_back(st.drawing.surveyPoints[static_cast<std::size_t>(index)].id);
    }
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
  }
  return ids;
}

/// Fills one table (or split segment) with its slice of \p ids.
void FillSurveyPointTable(const AppCommandState& st, CadTable& table, const CadTableStyle& style,
                          const std::vector<int>& ids, const std::unordered_map<int, const SurveyPoint*>& points) {
  const std::size_t first = std::min(ids.size(), static_cast<std::size_t>(std::max(0, table.pointSplit.firstRow)));
  const std::size_t last = table.pointSplit.maxRows > 0
      ? std::min(ids.size(), first + static_cast<std::size_t>(table.pointSplit.maxRows)) : ids.size();
  std::vector<CadTablePointRow> rows;
  for (std::size_t i = first; i < last; ++i) {
    const SurveyPoint& point = *points.at(ids[i]);
    rows.push_back({point.id, point.northing + st.drawing.worldDocumentOriginY,
                    point.easting + st.drawing.worldDocumentOriginX, point.elevation,
                    style.civilStyleName.empty() ? point.description : point.rawDescription});
  }
  auto cells = CadPointTableCells(style, rows, table.surveyPointPrecision);
  cells.erase(cells.begin(), cells.begin() + table.cols);  // the style's header row
  CadPointTableReplaceDataRows(&table, style, cells, st.drawing.modelUnitsPerPlottedInch);
}

/// Places split segment \p k (0-based) after the \p segments before it. A set made by
/// ADDPOINTTABLE tiles by its stack settings; an imported one continues its last two segments' spacing.
void PlaceSplitSegment(CadTable& table, std::size_t k, const std::vector<const CadTable*>& segments,
                       double maxWidth, double maxHeight) {
  const CadPointTableSplit& split = table.pointSplit;
  const CadTable& first = *segments.front();
  if (split.stack > 0) {
    const std::size_t stack = k / static_cast<std::size_t>(split.stack), tile = k % static_cast<std::size_t>(split.stack);
    const auto column = split.tileAcross ? tile : stack, row = split.tileAcross ? stack : tile;
    table.insX = first.insX + static_cast<double>(column) * (maxWidth + split.gap);
    table.insY = first.insY - static_cast<double>(row) * (maxHeight + split.gap);
    return;
  }
  const CadTable& last = *segments.back();
  if (segments.size() >= 2) {
    const CadTable& before = *segments[segments.size() - 2];
    table.insX = last.insX + (last.insX - before.insX);
    table.insY = last.insY + (last.insY - before.insY);
  } else {
    table.insX = last.insX + last.width + split.gap;
    table.insY = last.insY;
  }
}

}  // namespace

void RefreshSurveyPointTableValues(AppCommandState& st) {
  std::unordered_map<int, const SurveyPoint*> points;
  bool pointsMapped = false;
  std::vector<std::uint64_t> sets;  // split sets already refreshed
  for (std::size_t i = 0; i < st.drawing.cadTables.size(); ++i) {
    CadTable& table = st.drawing.cadTables[i];
    if (!CadTableIsDynamicPointTable(table) || table.cols <= 0) continue;
    const auto* style = CadTableFindStyle(st.drawing.tableStyles, table.styleName);
    if (!style || style->pointColumns.size() != static_cast<std::size_t>(table.cols)) continue;
    if (!pointsMapped) {
      for (const auto& point : st.drawing.surveyPoints) points.emplace(point.id, &point);
      pointsMapped = true;
    }
    const std::uint64_t setId = table.pointSplit.setId;
    if (setId == 0 || table.pointSplit.maxRows <= 0) {
      FillSurveyPointTable(st, table, *style, SurveyPointTableIds(st, table, points), points);
      continue;
    }
    if (std::find(sets.begin(), sets.end(), setId) != sets.end()) continue;
    sets.push_back(setId);
    // A split table: as many segments as its rows need (at least one), each filled with its slice.
    const std::vector<int> ids = SurveyPointTableIds(st, table, points);
    const auto limit = static_cast<std::size_t>(table.pointSplit.maxRows);
    const std::size_t needed = std::max<std::size_t>(1, (ids.size() + limit - 1) / limit);
    auto segmentIndices = [&] {
      std::vector<std::size_t> found;
      for (std::size_t j = 0; j < st.drawing.cadTables.size(); ++j)
        if (st.drawing.cadTables[j].pointSplit.setId == setId) found.push_back(j);
      std::sort(found.begin(), found.end(), [&](std::size_t a, std::size_t b) {
        return st.drawing.cadTables[a].pointSplit.firstRow < st.drawing.cadTables[b].pointSplit.firstRow;
      });
      return found;
    };
    std::vector<std::size_t> segments = segmentIndices();
    const std::size_t originalCount = segments.size();
    while (segments.size() > needed) {  // segments.back() has the highest firstRow
      const std::size_t drop = segments.back();
      segments.pop_back();
      EraseCadTableAtIndex(st, drop);
      for (auto& index : segments) if (index > drop) --index;
    }
    while (segments.size() < needed) {
      CadTable added = st.drawing.cadTables[segments.back()];
      added.pointSplit.firstRow = static_cast<int>(segments.size() * limit);
      const EntityAttributes attrs = segments.back() < st.drawing.cadTableAttrs.size()
          ? st.drawing.cadTableAttrs[segments.back()] : EntityAttributes{};
      st.drawing.cadTables.push_back(std::move(added));
      AppendNewObjectAttrs(st, st.drawing.cadTableAttrs, st.drawing.cadTables.size(), ObjectLayerKind::Table, {});
      const auto entityId = st.drawing.cadTableAttrs.back().id;  // a copy of the segment's look, with its own id
      st.drawing.cadTableAttrs.back() = attrs;
      st.drawing.cadTableAttrs.back().id = entityId;
      segments.push_back(st.drawing.cadTables.size() - 1);
    }
    for (std::size_t index : segments)
      FillSurveyPointTable(st, st.drawing.cadTables[index], *style, ids, points);
    if (segments.size() == originalCount) continue;
    double maxWidth = 0.0, maxHeight = 0.0;
    for (std::size_t index : segments) {
      maxWidth = std::max(maxWidth, st.drawing.cadTables[index].width);
      maxHeight = std::max(maxHeight, st.drawing.cadTables[index].height);
    }
    // A set made by ADDPOINTTABLE is retiled; an imported set keeps its segments and places new ones.
    std::vector<const CadTable*> placed{&st.drawing.cadTables[segments.front()]};
    for (std::size_t k = 1; k < segments.size(); ++k) {
      CadTable& segment = st.drawing.cadTables[segments[k]];
      if (segment.pointSplit.stack > 0 || k >= originalCount) PlaceSplitSegment(segment, k, placed, maxWidth, maxHeight);
      placed.push_back(&segment);
    }
    i = static_cast<std::size_t>(-1);  // tables moved: start over; finished sets are skipped
  }
}

int FindSurveyPointIndexById(const std::vector<SurveyPoint>& pts, int id) {
  for (size_t i = 0; i < pts.size(); ++i)
    if (pts[i].id == id)
      return static_cast<int>(i);
  return -1;
}

namespace {

bool SurveyIdExists(const std::vector<SurveyPoint>& pts, int id) {
  return FindSurveyPointIndexById(pts, id) >= 0;
}

int NextFreeId(const std::vector<SurveyPoint>& pts, int start, int step) {
  const int inc = step != 0 ? std::abs(step) : 1;
  const int dir = step >= 0 ? 1 : -1;
  int id = start;
  int guard = 0;
  while (SurveyIdExists(pts, id) && guard < 1000000) {
    id += dir * inc;
    ++guard;
  }
  return id;
}

} // namespace

std::vector<int> ResolvePointGroup(const AppCommandState& st, const PointGroup& group,
                                   std::vector<std::string>* log) {
  std::vector<std::string> badTokens;
  const std::vector<PointIdRange> ranges = ParseIdRanges(group.rule.idRangesText, &badTokens);
  if (log && !badTokens.empty()) {
    std::string msg = "Point group \"" + group.name + "\": ignored unparseable id range(s):";
    for (const std::string& t : badTokens)
      msg += " \"" + t + "\"";
    log->push_back(msg);
  }

  std::vector<int> out;
  for (size_t i = 0; i < st.drawing.surveyPoints.size(); ++i) {
    const SurveyPoint& p = st.drawing.surveyPoints[i];
    if (PointMatchesRule(group.rule, ranges, p.id, p.description, p.rawDescription))
      out.push_back(static_cast<int>(i));
  }

  // A configured rule that finds nothing is a legitimate result, not an error — but it is also the
  // single most confusing outcome to meet in silence, so it is said out loud (REQ-201). An *empty*
  // rule is not reported here: it resolves to nothing by definition, and the editor shows that.
  if (log && out.empty() && !group.rule.empty())
    log->push_back("Point group \"" + group.name + "\" matches no points.");
  return out;
}

int FindPointGroupIndex(const AppCommandState& st, const std::string& name) {
  auto eqCI = [](const std::string& a, const std::string& b) {
    if (a.size() != b.size())
      return false;
    for (size_t i = 0; i < a.size(); ++i)
      if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
        return false;
    return true;
  };
  for (size_t i = 0; i < st.drawing.pointGroups.size(); ++i)
    if (eqCI(st.drawing.pointGroups[i].name, name))
      return static_cast<int>(i);
  return -1;
}

void ResetCreatePointsNextIdFromSettings(AppCommandState& st) {
  st.drawing.createPointsNextId = st.drawing.createPointsOpts.startNumber;
}

std::string CreatePointsLayer(AppCommandState& st) {
  const std::string typed = StringUtil::trimCopy(st.drawing.createPointsOpts.layer);
  if (typed.empty() || st.drawing.drawingSettings.ObjectLayer(ObjectLayerKind::SurveyPoint).locked)
    return EnsureObjectLayer(st, ObjectLayerKind::SurveyPoint, {});
  return EnsureDrawingLayer(st, typed);
}

/// Adds the point and its label. What the user typed is the raw code too (REQ-066); they diverge only when the description
/// is edited later.
static void AppendNewSurveyPoint(AppCommandState& st, int id, double easting, double northing, double elevation,
                                 const std::string& layer, const std::string& description, std::vector<std::string>* log) {
  SurveyPoint p{};
  p.id = id;
  p.easting = easting;
  p.northing = northing;
  p.elevation = elevation;
  p.layer = layer;
  p.description = p.rawDescription = description;
  st.drawing.surveyPoints.push_back(std::move(p));
  EnsureSurveyPointLabelMtext(st, st.drawing.surveyPoints.size() - 1, log);
}

std::string PlaceNewSurveyPoints(AppCommandState& st, const std::vector<double>& xyz, const std::string& description) {
  std::unordered_set<int> used;
  for (const SurveyPoint& p : st.drawing.surveyPoints)
    used.insert(p.id);
  const int offset = st.drawing.createPointsOpts.pointNumberOffset;
  const int step = offset != 0 ? offset : 1;
  const std::string layer = CreatePointsLayer(st);
  int id = st.drawing.createPointsNextId;
  int first = id, last = id;
  for (size_t i = 0; i + 2 < xyz.size(); i += 3) {
    while (!used.insert(id).second)
      id += step;
    AppendNewSurveyPoint(st, id, xyz[i], xyz[i + 1], xyz[i + 2], layer, description, nullptr);
    if (i == 0)
      first = id;
    last = id;
  }
  if (st.drawing.createPointsOpts.sequentialNumbering)
    st.drawing.createPointsNextId = last + step;
  RebuildFieldToFinish(st, nullptr);
  return first == last ? "number " + std::to_string(first) : "numbers " + std::to_string(first) + " to " + std::to_string(last);
}

bool TryPlaceSurveyPoint(AppCommandState& st, double easting, double northing, double elevation,
                         std::vector<std::string>& log, bool pushUndo) {
  auto& opts = st.drawing.createPointsOpts;
  const int idTry = st.drawing.createPointsNextId;
  const int step = opts.pointNumberOffset != 0 ? opts.pointNumberOffset : 1;

  auto advanceSequential = [&](int placedId) {
    if (opts.sequentialNumbering)
      st.drawing.createPointsNextId = placedId + step;
  };

  auto commitNew = [&](int id) {
    // One undo step: the point, its label and any Object Layers layer they create (REQ-361).
    if (pushUndo)
      PushUndoSnapshot(st, "Create point");
    log.push_back("Survey point " + std::to_string(id) + " — E " +
                  FormatLinear(easting + st.drawing.worldDocumentOriginX, st.surveyPointDisplayPrecision) + " N " +
                  FormatLinear(northing + st.drawing.worldDocumentOriginY, st.surveyPointDisplayPrecision) + " Z " +
                  FormatLinear(elevation, st.surveyPointDisplayPrecision));
    advanceSequential(id);
    AppendNewSurveyPoint(st, id, easting, northing, elevation, CreatePointsLayer(st), opts.defaultDescription, &log);
    RebuildFieldToFinish(st, nullptr);
  };

  if (!SurveyIdExists(st.drawing.surveyPoints, idTry)) {
    commitNew(idTry);
    return true;
  }

  switch (opts.duplicatePolicy) {
  case SurveyDuplicatePolicy::Notify:
    log.push_back("Survey point ID " + std::to_string(idTry) + " already exists — not placed (Notify).");
    return false;

  case SurveyDuplicatePolicy::Renumber: {
    const int nid = NextFreeId(st.drawing.surveyPoints, idTry, step);
    commitNew(nid);
    log.push_back("ID " + std::to_string(idTry) + " taken — stored as " + std::to_string(nid) + ".");
    return true;
  }

  case SurveyDuplicatePolicy::Merge: {
    const int ix = FindSurveyPointIndexById(st.drawing.surveyPoints, idTry);
    if (pushUndo)
      PushUndoSnapshot(st, "Merge point");
    SurveyPoint& p = st.drawing.surveyPoints[static_cast<size_t>(ix)];
    p.easting = easting;
    p.northing = northing;
    p.elevation = elevation;
    if (!opts.defaultDescription.empty()) {
      if (!p.description.empty())
        p.description += "; ";
      p.description += opts.defaultDescription;
    }
    log.push_back("Survey point " + std::to_string(idTry) + " merged (coordinates/description updated).");
    advanceSequential(idTry);
    EnsureSurveyPointLabelMtext(st, static_cast<size_t>(ix), &log);
    RebuildFieldToFinish(st, nullptr);
    return true;
  }

  case SurveyDuplicatePolicy::Overwrite: {
    const int ix = FindSurveyPointIndexById(st.drawing.surveyPoints, idTry);
    if (pushUndo)
      PushUndoSnapshot(st, "Create point");
    SurveyPoint& p = st.drawing.surveyPoints[static_cast<size_t>(ix)];
    p.easting = easting;
    p.northing = northing;
    p.elevation = elevation;
    p.layer = CreatePointsLayer(st);  // replaced: a new point (REQ-361)
    p.description = opts.defaultDescription;
    // Overwrite replaces the point, so the raw code is replaced with it. Merge (above) deliberately
    // does NOT touch rawDescription: it appends to the description of a point that keeps its
    // original field code, and REQ-066 says the raw code is not rewritten by description edits.
    p.rawDescription = opts.defaultDescription;
    log.push_back("Survey point " + std::to_string(idTry) + " overwritten.");
    advanceSequential(idTry);
    EnsureSurveyPointLabelMtext(st, static_cast<size_t>(ix), &log);
    RebuildFieldToFinish(st, nullptr);
    return true;
  }
  }
  return false;
}

void DuplicateSelectedSurveyPointsTranslated(AppCommandState& st, double dx, double dy, double dz,
                                             SurveyDuplicatePolicy policy, std::vector<std::string>& log) {
  auto& pts = st.drawing.surveyPoints;
  auto& buffers = st.surveyPointIdBuffers;
  std::vector<int> ix = st.selectedSurveyPointIndices;
  std::sort(ix.begin(), ix.end());
  ix.erase(std::unique(ix.begin(), ix.end()), ix.end());

  const int step = st.drawing.createPointsOpts.pointNumberOffset != 0 ? st.drawing.createPointsOpts.pointNumberOffset : 1;
  int added = 0;
  int skipped = 0;
  int merged = 0;
  int overwrote = 0;

  for (int i : ix) {
    if (i < 0 || static_cast<size_t>(i) >= pts.size())
      continue;

    SurveyPoint copy = pts[static_cast<size_t>(i)];
    copy.easting += dx;
    copy.northing += dy;
    copy.elevation += dz;
    const int srcId = copy.id;

    auto findOtherWithId = [&](int id) -> int {
      for (size_t j = 0; j < pts.size(); ++j)
        if (static_cast<int>(j) != i && pts[j].id == id)
          return static_cast<int>(j);
      return -1;
    };

    switch (policy) {
    case SurveyDuplicatePolicy::Notify: {
      if (findOtherWithId(srcId) >= 0) {
        ++skipped;
        continue;
      }
      const int nid = NextFreeId(pts, srcId, step);
      copy.id = nid;
      copy.labelMtextAnnId = 0;   // a copied point is a new point: it owns no label yet (REQ-076)
      pts.push_back(std::move(copy));
      buffers.push_back(std::to_string(nid));
      ++added;
      EnsureSurveyPointLabelMtext(st, pts.size() - 1, &log);
      break;
    }
    case SurveyDuplicatePolicy::Renumber: {
      const int nid = NextFreeId(pts, srcId, step);
      copy.id = nid;
      copy.labelMtextAnnId = 0;   // a copied point is a new point: it owns no label yet (REQ-076)
      pts.push_back(std::move(copy));
      buffers.push_back(std::to_string(nid));
      ++added;
      EnsureSurveyPointLabelMtext(st, pts.size() - 1, &log);
      break;
    }
    case SurveyDuplicatePolicy::Merge: {
      const int other = findOtherWithId(srcId);
      if (other >= 0) {
        SurveyPoint& tgt = pts[static_cast<size_t>(other)];
        tgt.easting = copy.easting;
        tgt.northing = copy.northing;
        tgt.elevation = copy.elevation;
        if (!copy.description.empty()) {
          if (!tgt.description.empty())
            tgt.description += "; ";
          tgt.description += copy.description;
        }
        if (!copy.layer.empty())
          tgt.layer = copy.layer;
        ++merged;
        EnsureSurveyPointLabelMtext(st, static_cast<size_t>(other), &log);
      } else {
        const int nid = NextFreeId(pts, srcId, step);
        copy.id = nid;
        copy.labelMtextAnnId = 0;   // a copied point is a new point: it owns no label yet (REQ-076)
        pts.push_back(std::move(copy));
        buffers.push_back(std::to_string(nid));
        ++added;
        EnsureSurveyPointLabelMtext(st, pts.size() - 1, &log);
      }
      break;
    }
    case SurveyDuplicatePolicy::Overwrite: {
      const int other = findOtherWithId(srcId);
      if (other >= 0) {
        pts[static_cast<size_t>(other)] = copy;
        if (static_cast<size_t>(other) < buffers.size())
          buffers[static_cast<size_t>(other)] = std::to_string(copy.id);
        ++overwrote;
        EnsureSurveyPointLabelMtext(st, static_cast<size_t>(other), &log);
      } else {
        const int nid = NextFreeId(pts, srcId, step);
        copy.id = nid;
        copy.labelMtextAnnId = 0;   // a copied point is a new point: it owns no label yet (REQ-076)
        pts.push_back(std::move(copy));
        buffers.push_back(std::to_string(nid));
        ++added;
        EnsureSurveyPointLabelMtext(st, pts.size() - 1, &log);
      }
      break;
    }
    }
  }

  if (added || skipped || merged || overwrote) {
    std::string msg = "COPY survey — ";
    if (added)
      msg += std::to_string(added) + " added";
    if (merged) {
      if (added)
        msg += ", ";
      msg += std::to_string(merged) + " merged";
    }
    if (overwrote) {
      if (added || merged)
        msg += ", ";
      msg += std::to_string(overwrote) + " overwritten";
    }
    if (skipped) {
      if (added || merged || overwrote)
        msg += ", ";
      msg += std::to_string(skipped) + " skipped (duplicate ID)";
    }
    msg += ".";
    log.push_back(msg);
  }
}

namespace {

void RotateSurveyCoords(double bx, double by, double rad, double* x, double* y) {
  const double c = std::cos(rad);
  const double s = std::sin(rad);
  double dx = *x - bx;
  double dy = *y - by;
  *x = bx + c * dx - s * dy;
  *y = by + s * dx + c * dy;
}

/// Reflects (*x,*y) across the line through (x0,y0)-(x1,y1). A degenerate (near-zero-length)
/// mirror line leaves the point unchanged rather than dividing by ~0 — callers require two
/// distinct points before a mirror commits, so this is a safety net, not a user-facing path.
void ReflectSurveyCoords(double x0, double y0, double x1, double y1, double* x, double* y) {
  const double dx = x1 - x0;
  const double dy = y1 - y0;
  const double len2 = dx * dx + dy * dy;
  if (len2 < 1e-12)
    return;
  const double t = ((*x - x0) * dx + (*y - y0) * dy) / len2;
  const double projX = x0 + t * dx;
  const double projY = y0 + t * dy;
  *x = 2.0 * projX - *x;
  *y = 2.0 * projY - *y;
}

} // namespace

void DuplicateSelectedSurveyPointsRotated(AppCommandState& st, double bx, double by, double rad,
                                            SurveyDuplicatePolicy policy, std::vector<std::string>& log) {
  auto& pts = st.drawing.surveyPoints;
  auto& buffers = st.surveyPointIdBuffers;
  std::vector<int> ix = st.selectedSurveyPointIndices;
  std::sort(ix.begin(), ix.end());
  ix.erase(std::unique(ix.begin(), ix.end()), ix.end());

  const int step = st.drawing.createPointsOpts.pointNumberOffset != 0 ? st.drawing.createPointsOpts.pointNumberOffset : 1;
  int added = 0;
  int skipped = 0;
  int merged = 0;
  int overwrote = 0;

  for (int i : ix) {
    if (i < 0 || static_cast<size_t>(i) >= pts.size())
      continue;

    SurveyPoint copy = pts[static_cast<size_t>(i)];
    RotateSurveyCoords(bx, by, rad, &copy.easting, &copy.northing);
    const int srcId = copy.id;

    auto findOtherWithId = [&](int id) -> int {
      for (size_t j = 0; j < pts.size(); ++j)
        if (static_cast<int>(j) != i && pts[j].id == id)
          return static_cast<int>(j);
      return -1;
    };

    switch (policy) {
    case SurveyDuplicatePolicy::Notify: {
      if (findOtherWithId(srcId) >= 0) {
        ++skipped;
        continue;
      }
      const int nid = NextFreeId(pts, srcId, step);
      copy.id = nid;
      copy.labelMtextAnnId = 0;   // a copied point is a new point: it owns no label yet (REQ-076)
      pts.push_back(std::move(copy));
      buffers.push_back(std::to_string(nid));
      ++added;
      EnsureSurveyPointLabelMtext(st, pts.size() - 1, &log);
      break;
    }
    case SurveyDuplicatePolicy::Renumber: {
      const int nid = NextFreeId(pts, srcId, step);
      copy.id = nid;
      copy.labelMtextAnnId = 0;   // a copied point is a new point: it owns no label yet (REQ-076)
      pts.push_back(std::move(copy));
      buffers.push_back(std::to_string(nid));
      ++added;
      EnsureSurveyPointLabelMtext(st, pts.size() - 1, &log);
      break;
    }
    case SurveyDuplicatePolicy::Merge: {
      const int other = findOtherWithId(srcId);
      if (other >= 0) {
        SurveyPoint& tgt = pts[static_cast<size_t>(other)];
        tgt.easting = copy.easting;
        tgt.northing = copy.northing;
        tgt.elevation = copy.elevation;
        if (!copy.description.empty()) {
          if (!tgt.description.empty())
            tgt.description += "; ";
          tgt.description += copy.description;
        }
        if (!copy.layer.empty())
          tgt.layer = copy.layer;
        ++merged;
        EnsureSurveyPointLabelMtext(st, static_cast<size_t>(other), &log);
      } else {
        const int nid = NextFreeId(pts, srcId, step);
        copy.id = nid;
        copy.labelMtextAnnId = 0;   // a copied point is a new point: it owns no label yet (REQ-076)
        pts.push_back(std::move(copy));
        buffers.push_back(std::to_string(nid));
        ++added;
        EnsureSurveyPointLabelMtext(st, pts.size() - 1, &log);
      }
      break;
    }
    case SurveyDuplicatePolicy::Overwrite: {
      const int other = findOtherWithId(srcId);
      if (other >= 0) {
        pts[static_cast<size_t>(other)] = copy;
        if (static_cast<size_t>(other) < buffers.size())
          buffers[static_cast<size_t>(other)] = std::to_string(copy.id);
        ++overwrote;
        EnsureSurveyPointLabelMtext(st, static_cast<size_t>(other), &log);
      } else {
        const int nid = NextFreeId(pts, srcId, step);
        copy.id = nid;
        copy.labelMtextAnnId = 0;   // a copied point is a new point: it owns no label yet (REQ-076)
        pts.push_back(std::move(copy));
        buffers.push_back(std::to_string(nid));
        ++added;
        EnsureSurveyPointLabelMtext(st, pts.size() - 1, &log);
      }
      break;
    }
    }
  }

  if (added || skipped || merged || overwrote) {
    std::string msg = "ROTATE COPY survey — ";
    if (added)
      msg += std::to_string(added) + " added";
    if (merged) {
      if (added)
        msg += ", ";
      msg += std::to_string(merged) + " merged";
    }
    if (overwrote) {
      if (added || merged)
        msg += ", ";
      msg += std::to_string(overwrote) + " overwritten";
    }
    if (skipped) {
      if (added || merged || overwrote)
        msg += ", ";
      msg += std::to_string(skipped) + " skipped (duplicate ID)";
    }
    msg += ".";
    log.push_back(msg);
  }
}

void DuplicateSelectedSurveyPointsReflected(AppCommandState& st, double x0, double y0, double x1, double y1,
                                            SurveyDuplicatePolicy policy, std::vector<std::string>& log) {
  auto& pts = st.drawing.surveyPoints;
  auto& buffers = st.surveyPointIdBuffers;
  std::vector<int> ix = st.selectedSurveyPointIndices;
  std::sort(ix.begin(), ix.end());
  ix.erase(std::unique(ix.begin(), ix.end()), ix.end());

  const int step = st.drawing.createPointsOpts.pointNumberOffset != 0 ? st.drawing.createPointsOpts.pointNumberOffset : 1;
  int added = 0;
  int skipped = 0;
  int merged = 0;
  int overwrote = 0;

  for (int i : ix) {
    if (i < 0 || static_cast<size_t>(i) >= pts.size())
      continue;

    SurveyPoint copy = pts[static_cast<size_t>(i)];
    ReflectSurveyCoords(x0, y0, x1, y1, &copy.easting, &copy.northing);
    const int srcId = copy.id;

    auto findOtherWithId = [&](int id) -> int {
      for (size_t j = 0; j < pts.size(); ++j)
        if (static_cast<int>(j) != i && pts[j].id == id)
          return static_cast<int>(j);
      return -1;
    };

    switch (policy) {
    case SurveyDuplicatePolicy::Notify: {
      if (findOtherWithId(srcId) >= 0) {
        ++skipped;
        continue;
      }
      const int nid = NextFreeId(pts, srcId, step);
      copy.id = nid;
      copy.labelMtextAnnId = 0;   // a copied point is a new point: it owns no label yet (REQ-076)
      pts.push_back(std::move(copy));
      buffers.push_back(std::to_string(nid));
      ++added;
      EnsureSurveyPointLabelMtext(st, pts.size() - 1, &log);
      break;
    }
    case SurveyDuplicatePolicy::Renumber: {
      const int nid = NextFreeId(pts, srcId, step);
      copy.id = nid;
      copy.labelMtextAnnId = 0;   // a copied point is a new point: it owns no label yet (REQ-076)
      pts.push_back(std::move(copy));
      buffers.push_back(std::to_string(nid));
      ++added;
      EnsureSurveyPointLabelMtext(st, pts.size() - 1, &log);
      break;
    }
    case SurveyDuplicatePolicy::Merge: {
      const int other = findOtherWithId(srcId);
      if (other >= 0) {
        SurveyPoint& tgt = pts[static_cast<size_t>(other)];
        tgt.easting = copy.easting;
        tgt.northing = copy.northing;
        tgt.elevation = copy.elevation;
        if (!copy.description.empty()) {
          if (!tgt.description.empty())
            tgt.description += "; ";
          tgt.description += copy.description;
        }
        if (!copy.layer.empty())
          tgt.layer = copy.layer;
        ++merged;
        EnsureSurveyPointLabelMtext(st, static_cast<size_t>(other), &log);
      } else {
        const int nid = NextFreeId(pts, srcId, step);
        copy.id = nid;
        copy.labelMtextAnnId = 0;   // a copied point is a new point: it owns no label yet (REQ-076)
        pts.push_back(std::move(copy));
        buffers.push_back(std::to_string(nid));
        ++added;
        EnsureSurveyPointLabelMtext(st, pts.size() - 1, &log);
      }
      break;
    }
    case SurveyDuplicatePolicy::Overwrite: {
      const int other = findOtherWithId(srcId);
      if (other >= 0) {
        pts[static_cast<size_t>(other)] = copy;
        if (static_cast<size_t>(other) < buffers.size())
          buffers[static_cast<size_t>(other)] = std::to_string(copy.id);
        ++overwrote;
        EnsureSurveyPointLabelMtext(st, static_cast<size_t>(other), &log);
      } else {
        const int nid = NextFreeId(pts, srcId, step);
        copy.id = nid;
        copy.labelMtextAnnId = 0;   // a copied point is a new point: it owns no label yet (REQ-076)
        pts.push_back(std::move(copy));
        buffers.push_back(std::to_string(nid));
        ++added;
        EnsureSurveyPointLabelMtext(st, pts.size() - 1, &log);
      }
      break;
    }
    }
  }

  if (added || skipped || merged || overwrote) {
    std::string msg = "MIRROR COPY survey — ";
    if (added)
      msg += std::to_string(added) + " added";
    if (merged) {
      if (added)
        msg += ", ";
      msg += std::to_string(merged) + " merged";
    }
    if (overwrote) {
      if (added || merged)
        msg += ", ";
      msg += std::to_string(overwrote) + " overwritten";
    }
    if (skipped) {
      if (added || merged || overwrote)
        msg += ", ";
      msg += std::to_string(skipped) + " skipped (duplicate ID)";
    }
    msg += ".";
    log.push_back(msg);
  }
}

int FindSurveyLabelAnnIndex(const AppCommandState& st, const SurveyPoint& p) {
  if (p.labelMtextAnnId == 0)
    return -1;
  const EntityRef r = FindEntityById(st, p.labelMtextAnnId);
  // An id that resolves to some other entity kind means the annotation was erased and the id was
  // never issued again — so this is "no label", not "look somewhere else" (REQ-076).
  if (!r.valid() || r.kind != EntityKind::Annotation)
    return -1;
  return r.index;
}

int SurveyPointIndexForId(const AppCommandState& st, int surveyPointId) {
  if (surveyPointId < 0)
    return -1;
  return FindSurveyPointIndexById(st.drawing.surveyPoints, surveyPointId);
}

void RemoveSurveyPointAt(AppCommandState& st, size_t index) {
  if (index >= st.drawing.surveyPoints.size())
    return;
  const int doomedPointId = st.drawing.surveyPoints[index].id;
  int annIx = FindSurveyLabelAnnIndex(st, st.drawing.surveyPoints[index]);
  // Also honour a label that claims this point but is not claimed back — the two halves can
  // disagree after an import, and dropping such a label is what keeps an orphan off the screen.
  for (size_t ai = 0; ai < st.drawing.cadAnnotations.size(); ++ai) {
    if (st.drawing.cadAnnotations[ai].kind == CadAnnotation::Kind::Mtext &&
        st.drawing.cadAnnotations[ai].surveyPointLabelForId == doomedPointId)
      annIx = static_cast<int>(ai);
  }
  if (annIx >= 0 && static_cast<size_t>(annIx) < st.drawing.cadAnnotations.size())
    EraseCadAnnotationAtIndex(st, static_cast<size_t>(annIx));

  // Clear only the links that named *this* point. No renumbering pass: the back-link is a point id
  // (REQ-076), and erasing an earlier point no longer changes what any other link means — which is
  // the entire reason this is an id and not the index it used to be.
  for (CadAnnotation& a : st.drawing.cadAnnotations)
    if (a.surveyPointLabelForId == doomedPointId)
      a.surveyPointLabelForId = -1;

  st.drawing.surveyPoints.erase(st.drawing.surveyPoints.begin() + static_cast<std::ptrdiff_t>(index));
  if (index < st.surveyPointIdBuffers.size())
    st.surveyPointIdBuffers.erase(st.surveyPointIdBuffers.begin() + static_cast<std::ptrdiff_t>(index));
  auto& sv = st.selectedSurveyPointIndices;
  sv.erase(std::remove_if(sv.begin(), sv.end(), [&](int i) { return i == static_cast<int>(index); }), sv.end());
  for (int& i : sv) {
    if (i > static_cast<int>(index))
      --i;
  }
  BumpCadGpuCache(st);
}

std::vector<SurveyPointLabelPlacedPart> PlaceSurveyPointLabelParts(
    const AppCommandState& st, const SurveyPoint& p, const SurveyPointLabelStyleDefinition& style,
    const CadAnnotation& label, double orientationDegrees) {
  const SurveyPointStyleDefinition* markerStyle = FindSurveyPointStyle(st.drawing.surveyPointStyles, p.styleName);
  const double markerHalfIn =
      0.5 * static_cast<double>(markerStyle != nullptr && markerStyle->hasExplicitMarkerGeometry
                                    ? markerStyle->crossSpanPlottedInches
                                    : st.drawing.display.surveyPointCrossSpanPlottedInches);
  SurveyPointLabelMeasureFn measureIn;
  if (st.measureAnnotationText) {
    measureIn = [&](const std::string& text, double heightIn, double* outW, double* outH) {
      const std::string& font = style.fontFamily.empty() ? label.fontFamily : style.fontFamily;
      float pwPart = 0.f, phPart = 0.f;
      st.measureAnnotationText(kSurveyLabelLayoutCapPixels, text, font, &pwPart, &phPart);
      const double inchesPerLayoutPx = static_cast<double>(heightIn) / kSurveyLabelLayoutCapPixels;
      *outW = pwPart * inchesPerLayoutPx;
      *outH = phPart * inchesPerLayoutPx;
    };
  }
  SurveyPointLabelFormat format = SurveyPointLabelFormatOf(st.drawing);
  format.orientationDegrees = orientationDegrees;
  return LayoutSurveyPointLabelComponents(
      p, style, markerHalfIn, st.surveyPointDisplayPrecision,
      st.drawing.worldDocumentOriginX, st.drawing.worldDocumentOriginY, measureIn, label.surveyLabelHasUserOffset,
      format);
}

void RepositionSurveyLabelMtextForPoint(AppCommandState& st, size_t pointIndex) {
  if (pointIndex >= st.drawing.surveyPoints.size())
    return;
  const SurveyPoint& p = st.drawing.surveyPoints[pointIndex];
  const int aix = FindSurveyLabelAnnIndex(st, p);
  if (aix < 0)
    return;
  CadAnnotation& a = st.drawing.cadAnnotations[static_cast<size_t>(aix)];
  if (a.kind != CadAnnotation::Kind::Mtext)
    return;

  const double mup = std::max<double>(AnnotativeModelUnitsPerPlottedInch(
      a, nullptr, st.drawing.modelUnitsPerPlottedInch, &st.drawing.annotationScales,
      st.currentAnnotationScaleIndex), 1.0e-6);
  const double hWorld = CadAnnotationHeightWorld(a, mup);
  const double worldPerLayoutPx = hWorld / kSurveyLabelLayoutCapPixels;
  float pw = static_cast<float>(kSurveyLabelLayoutCapPixels * 0.8);
  float ph = static_cast<float>(kSurveyLabelLayoutCapPixels * 1.22);
  if (st.measureAnnotationText)
    st.measureAnnotationText(kSurveyLabelLayoutCapPixels, a.text, a.fontFamily, &pw, &ph);

  const double bw = pw * worldPerLayoutPx;
  const double bh = ph * worldPerLayoutPx;

  const double minDim = std::max(0.04 * hWorld, 1.0e-4 * mup);
  const double bwClamped = std::max(bw, minDim);
  const double bhClamped = std::max(bh, minDim);

  const SurveyPointLabelStyleDefinition* namedStyle = nullptr;
  for (const auto& candidate : st.drawing.surveyPointLabelStyles) {
    if (candidate.name == p.labelStyleName) {
      namedStyle = &candidate;
      break;
    }
  }
  const bool useNamedStyle = namedStyle != nullptr &&
                             (!namedStyle->components.empty() || !namedStyle->civilTextContents.empty());

  if (useNamedStyle) {
    const auto parts = PlaceSurveyPointLabelParts(st, p, *namedStyle, a, 0.0);
    if (!parts.empty()) {
      double uMinX = parts[0].minX, uMinY = parts[0].minY;
      double uMaxX = parts[0].maxX, uMaxY = parts[0].maxY;
      for (const auto& part : parts) {
        uMinX = std::min(uMinX, part.minX);
        uMinY = std::min(uMinY, part.minY);
        uMaxX = std::max(uMaxX, part.maxX);
        uMaxY = std::max(uMaxY, part.maxY);
      }
      const double padIn = 0.015;
      const double bwStyle = std::max((uMaxX - uMinX + 2.0 * padIn) * mup, minDim);
      const double bhStyle = std::max((uMaxY - uMinY + 2.0 * padIn) * mup, minDim);
      if (a.surveyLabelHasUserOffset) {
        const double ax = static_cast<double>(p.easting) + a.surveyLabelUserOffsetEast;
        const double cy = static_cast<double>(p.northing) + a.surveyLabelUserOffsetNorth;
        a.boxMinX = ax;
        a.boxMaxX = ax + bwStyle;
        a.boxMaxY = cy + bhStyle * 0.5;
        a.boxMinY = cy - bhStyle * 0.5;
      } else {
        a.boxMinX = p.easting + (uMinX - padIn) * mup;
        a.boxMaxX = p.easting + (uMaxX + padIn) * mup;
        a.boxMinY = p.northing + (uMinY - padIn) * mup;
        a.boxMaxY = p.northing + (uMaxY + padIn) * mup;
      }
      a.insX = a.boxMinX;
      a.insY = a.boxMinY;
      a.insZ = p.elevation;
      return;
    }
  }

  const double offsetE = a.surveyLabelHasUserOffset ? a.surveyLabelUserOffsetEast
                                                    : st.drawing.display.surveyLabelOffsetEastPlottedIn * mup;
  const double offsetN = a.surveyLabelHasUserOffset ? a.surveyLabelUserOffsetNorth
                                                    : st.drawing.display.surveyLabelOffsetNorthPlottedIn * mup;
  // X anchors the box's LEFT edge; Y centres the box on the point.
  //
  // The two axes differ because the marker is only ever in danger from one of them. A longer
  // description grows the box east, and the left edge must not move while it does — that was the
  // defect: a centred X sent half of every added character back west, until a long description
  // swallowed the very point it described. Y has no such exposure. The box already stands
  // `offsetE` clear to the east, so it cannot touch the marker no matter how tall it gets, and
  // centring there is what puts the label beside the point rather than hanging beneath it.
  // Annotation boxes are a float store (CadAnnotation, not one of the four core coordinate stores
  // widened by Phase A) — narrow the double survey-point coordinate here, at this established
  // boundary, per ADR-054 (b).
  const double ax = static_cast<double>(p.easting) + offsetE;
  const double cy = static_cast<double>(p.northing) + offsetN;
  a.boxMinX = ax;
  a.boxMaxX = ax + bwClamped;
  a.boxMaxY = cy + bhClamped * 0.5;
  a.boxMinY = cy - bhClamped * 0.5;
  a.insX = a.boxMinX;
  a.insY = a.boxMinY;
  // The label sits at its POINT's elevation (REQ-057/058). Without this, insZ keeps its 0 default —
  // and insZ is absolute (ADR-025 D2), so every label was pinned to the datum while its point moved
  // to real elevation, which is exactly what an orbit made visible. The draw path already reads
  // insZ everywhere; this assignment was the only thing missing.
  a.insZ = p.elevation;
}

static int ResettableSurveyLabel(const AppCommandState& st, int index) {
  if (index < 0 || static_cast<size_t>(index) >= st.drawing.surveyPoints.size()) return -1;
  const auto& point = st.drawing.surveyPoints[static_cast<size_t>(index)];
  const auto* pointLayer = FindDrawingLayerRowCi(st, point.layer);
  if (pointLayer && pointLayer->locked) return -1;
  const int labelIndex = FindSurveyLabelAnnIndex(st, point);
  if (labelIndex < 0 || !st.drawing.cadAnnotations[static_cast<size_t>(labelIndex)].surveyLabelHasUserOffset) return -1;
  if (static_cast<size_t>(labelIndex) < st.drawing.cadAnnotationAttrs.size()) {
    const auto* layer = FindDrawingLayerRowCi(st, st.drawing.cadAnnotationAttrs[static_cast<size_t>(labelIndex)].layer);
    if (layer && layer->locked) return -1;
  }
  return labelIndex;
}

bool CanResetSelectedSurveyLabelPositions(const AppCommandState& st) {
  return !ActiveProjectPointsReadOnly(st) && std::any_of(st.selectedSurveyPointIndices.begin(),
      st.selectedSurveyPointIndices.end(), [&](int index) { return ResettableSurveyLabel(st, index) >= 0; });
}

void ResetSelectedSurveyLabelPositions(AppCommandState& st) {
  if (!CanResetSelectedSurveyLabelPositions(st)) return;
  PushUndoSnapshot(st, "Reset survey point label position");
  for (int index : st.selectedSurveyPointIndices) {
    const int labelIndex = ResettableSurveyLabel(st, index);
    if (labelIndex < 0) continue;
    auto& label = st.drawing.cadAnnotations[static_cast<size_t>(labelIndex)];
    label.surveyLabelHasUserOffset = false;
    label.surveyLabelUserOffsetEast = label.surveyLabelUserOffsetNorth = 0.0;
    RepositionSurveyLabelMtextForPoint(st, static_cast<size_t>(index));
  }
  BumpCadGpuCache(st);
}

void RepositionAllSurveyPointLabels(AppCommandState& st) {
  for (size_t i = 0; i < st.drawing.surveyPoints.size(); ++i)
    RepositionSurveyLabelMtextForPoint(st, i);
}

void RegenerateAllSurveyPointLabels(AppCommandState& st) {
  // Rebuilds label text (so {north}/{east} reflect the current document origin) and repositions.
  for (size_t i = 0; i < st.drawing.surveyPoints.size(); ++i)
    EnsureSurveyPointLabelMtext(st, i, nullptr);
}

void ResolveConflictingWorldSurveyPoints(AppCommandState& st, const std::vector<SurveyPoint>& conflictsWorld,
                                         bool overwrite, int offset, std::vector<std::string>* log) {
  for (const SurveyPoint& w : conflictsWorld) {
    int id = w.id;
    if (overwrite) {
      const int idx = FindSurveyPointIndexById(st.drawing.surveyPoints, id);
      if (idx >= 0)
        RemoveSurveyPointAt(st, static_cast<size_t>(idx));
    } else {
      id = w.id + offset;
      int guard = 0;
      while (SurveyIdExists(st.drawing.surveyPoints, id) && guard++ < 1000000)
        ++id;
    }
    SurveyPoint sp = w;
    sp.id = id;
    sp.easting = w.easting - st.drawing.worldDocumentOriginX;
    sp.northing = w.northing - st.drawing.worldDocumentOriginY;
    sp.labelMtextAnnId = 0;
    st.drawing.surveyPoints.push_back(sp);
    EnsureSurveyPointLabelMtext(st, st.drawing.surveyPoints.size() - 1, log);
  }
  if (!conflictsWorld.empty())
    RebuildFieldToFinish(st, log);
}

SurveyPointLabelFormat SurveyPointLabelFormatOf(const DrawingContent& drawing) {
  const bool us = drawing.drawingSettings.footDefinition == DrawingSettings::FootDefinition::UsSurvey;
  constexpr int kInches = 1, kFeet = 2;
  // A drawing in inches is in international ones, twelve to its foot whatever the foot definition.
  return {GoSurvey::Core::MetersPerInsUnit(drawing.drawingInsUnits, us), &drawing.display.surveyLabelTemplates, 0.0,
          GoSurvey::Core::MetersPerInsUnit(kFeet, us && drawing.drawingInsUnits != kInches)};
}

void EnsureSurveyPointLabelMtext(AppCommandState& st, size_t pointIndex, std::vector<std::string>* log) {
  if (pointIndex >= st.drawing.surveyPoints.size())
    return;
  SurveyPoint& p = st.drawing.surveyPoints[pointIndex];
  if (p.labelSuppressed || p.labelStyle == SurveyPointLabelStyle::None) {
    const int existing = FindSurveyLabelAnnIndex(st, p);
    if (existing >= 0)
      EraseCadAnnotationAtIndex(st, static_cast<size_t>(existing));
    p.labelMtextAnnId = 0;
    BumpCadGpuCache(st);
    return;
  }

  const SurveyPointLabelStyleDefinition* namedStyle = nullptr;
  for (const auto& candidate : st.drawing.surveyPointLabelStyles) {
    if (candidate.name == p.labelStyleName) {
      namedStyle = &candidate;
      break;
    }
  }
  const bool useNamedStyle = namedStyle != nullptr &&
                             (!namedStyle->components.empty() || !namedStyle->civilTextContents.empty());
  const std::string body = useNamedStyle
      ? FormatSurveyPointWithLabelStyle(p, *namedStyle, st.surveyPointDisplayPrecision,
                                        st.drawing.worldDocumentOriginX, st.drawing.worldDocumentOriginY,
                                        SurveyPointLabelFormatOf(st.drawing))
      : FormatSurveyPointLabelPlain(p, p.labelStyle, st.drawing.display.surveyLabelTemplates, st.surveyPointDisplayPrecision,
                                    st.drawing.worldDocumentOriginX, st.drawing.worldDocumentOriginY);
  if (body.empty()) {
    const int existing = FindSurveyLabelAnnIndex(st, p);
    if (existing >= 0)
      EraseCadAnnotationAtIndex(st, static_cast<size_t>(existing));
    p.labelMtextAnnId = 0;
    BumpCadGpuCache(st);
    return;
  }
  double labelHeightIn = std::max<double>(st.drawing.display.surveyPointLabelPlottedHeightInches, 0.04);
  std::string labelFont;
  std::string labelColor;
  std::string labelLayer;
  double labelRotationRad = 0.0;
  if (useNamedStyle) {
    if (namedStyle->textHeightPlottedInches > 0.f)
      labelHeightIn = std::max(namedStyle->textHeightPlottedInches, 0.02f);
    if (!namedStyle->components.empty()) {
      for (const auto& comp : namedStyle->components) {
        if (!comp.visible) continue;
        if (comp.textHeightPlottedInches > 0.f)
          labelHeightIn = std::max(comp.textHeightPlottedInches, 0.02f);
        labelRotationRad = comp.rotationDeg * 3.14159265358979323846 / 180.0;
        if (!comp.color.empty() && comp.color != "ByBlock" && comp.color != "ByLayer")
          labelColor = comp.color;
        break;
      }
    }
    if (labelColor.empty()) {
      if (!namedStyle->color.empty() && namedStyle->color != "ByBlock")
        labelColor = namedStyle->color;
      else
        labelColor = "ByLayer";
    }
    labelFont = namedStyle->fontFamily;
    labelLayer = namedStyle->layer;
    if (!namedStyle->civilTextContents.empty()) {
      const auto* marker = FindSurveyPointStyle(st.drawing.surveyPointStyles, p.styleName);
      labelLayer = CivilSurveyLabelLayer(p, *namedStyle, marker);
      if (labelColor == "ByLayer")
        labelColor = CivilSurveyLabelColor(*namedStyle, marker);
      if (labelColor == "ByBlock") {  // the point's own color, whatever layer the label is on
        labelColor = p.color.empty() ? "ByLayer" : p.color;
        const CadLayerRow* pointLayer = FindDrawingLayerRowCi(st, p.layer);
        if (labelColor == "ByLayer" && pointLayer != nullptr && labelLayer != p.layer) labelColor = pointLayer->color;
      }
    }
  }
  const int existing = FindSurveyLabelAnnIndex(st, p);
  if (existing >= 0) {
    CadAnnotation& a = st.drawing.cadAnnotations[static_cast<size_t>(existing)];
    if (a.kind == CadAnnotation::Kind::Mtext) {
      a.text = body;
      a.surveyPointLabelForId = p.id;
      a.plottedHeightInches = labelHeightIn;
      a.rotationRad = labelRotationRad;
      if (!labelFont.empty()) a.fontFamily = labelFont;
      if (static_cast<size_t>(existing) < st.drawing.cadAnnotationAttrs.size()) {
        if (!labelLayer.empty())
          st.drawing.cadAnnotationAttrs[static_cast<size_t>(existing)].layer = EnsureDrawingLayer(st, labelLayer);
        if (!labelColor.empty())
          st.drawing.cadAnnotationAttrs[static_cast<size_t>(existing)].color = labelColor;
      }
      RepositionSurveyLabelMtextForPoint(st, pointIndex);
      BumpCadGpuCache(st);
      return;
    }
    p.labelMtextAnnId = 0;
  }

  CadAnnotation ann{};
  ann.kind = CadAnnotation::Kind::Mtext;
  ann.text = body;
  ann.plottedHeightInches = labelHeightIn;
  ann.rotationRad = labelRotationRad;
  if (!labelFont.empty()) ann.fontFamily = labelFont;
  ann.surveyPointLabelForId = p.id;
  ann.annotative = true;  // survey point labels are annotative by default (D-2026-11-06-a)
  st.drawing.cadAnnotations.push_back(std::move(ann));
  while (st.drawing.cadAnnotationAttrs.size() < st.drawing.cadAnnotations.size())
    st.drawing.cadAnnotationAttrs.emplace_back();
  // A new label goes on the style's layer when set, else the Object Layers Survey point label layer (REQ-361).
  st.drawing.cadAnnotationAttrs.back().layer =
      !labelLayer.empty() ? EnsureDrawingLayer(st, labelLayer)
                          : EnsureObjectLayer(st, ObjectLayerKind::SurveyPointLabel, {});
  if (!labelColor.empty())
    st.drawing.cadAnnotationAttrs.back().color = labelColor;
  // Allocate eagerly rather than waiting for the sweep: the point records the id in the next line,
  // and a reference to id 0 would be a reference to nothing (REQ-076).
  const std::uint64_t labelId = AllocEntityId(st);
  st.drawing.cadAnnotationAttrs.back().id = labelId;
  p.labelMtextAnnId = labelId;
  RepositionSurveyLabelMtextForPoint(st, pointIndex);
  if (log)
    log->push_back("Survey label MTEXT created for point " + std::to_string(p.id) + ".");
  BumpCadGpuCache(st);
}

namespace {
using PointJson = nlohmann::json;

int PointJsonInteger(const PointJson& value) {
  if (!value.is_number_integer()) throw std::runtime_error("Expected a whole number.");
  if (value.is_number_unsigned()) {
    const auto number = value.get<std::uint64_t>();
    if (number > static_cast<std::uint64_t>(std::numeric_limits<int>::max())) throw std::runtime_error("Point number is out of range.");
    return static_cast<int>(number);
  }
  const auto number = value.get<std::int64_t>();
  if (number < std::numeric_limits<int>::min() || number > std::numeric_limits<int>::max()) throw std::runtime_error("Point number is out of range.");
  return static_cast<int>(number);
}

double PointJsonCoordinate(const PointJson& value) {
  if (!value.is_number()) throw std::runtime_error("Expected a coordinate.");
  const double number = value.get<double>();
  if (!std::isfinite(number)) throw std::runtime_error("Coordinates must be finite.");
  return number;
}
}

bool SaveSurveyPointsToJsonFile(const AppCommandState& st, const char* path, std::vector<std::string>& log) {
  std::filesystem::path temporary;
  try {
    if (!path || !*path) throw std::runtime_error("Choose a file path.");
    PointJson root;
    root["formatVersion"] = 1;
    root["originX"] = PointJsonCoordinate(st.drawing.worldDocumentOriginX);
    root["originY"] = PointJsonCoordinate(st.drawing.worldDocumentOriginY);
    root["points"] = PointJson::array();
    std::unordered_set<int> ids;
    for (const auto& point : st.drawing.surveyPoints) {
      if (!ids.insert(point.id).second) throw std::runtime_error("Duplicate point numbers cannot be saved.");
      const int style = static_cast<int>(point.labelStyle);
      if (style < 0 || style > static_cast<int>(SurveyPointLabelStyle::ElevDesc)) throw std::runtime_error("Invalid point label style.");
      PointJson row = {{"id", point.id}, {"easting", PointJsonCoordinate(point.easting)},
          {"northing", PointJsonCoordinate(point.northing)}, {"elevation", PointJsonCoordinate(point.elevation)},
          {"description", point.description}, {"rawDescription", point.rawDescription},
          {"layer", point.layer}, {"labelStyle", style}};
      if (!point.capturedAtIso.empty()) row["capturedAtIso"] = point.capturedAtIso;
      if (point.shotOrder > 0) row["shotOrder"] = point.shotOrder;
      if (point.setupNumber > 0) row["setupNumber"] = point.setupNumber;
      root["points"].push_back(std::move(row));
    }
    // Serialize before opening any output: invalid UTF-8 must not damage an existing file.
    const auto bytes = root.dump(2) + "\n";
    const auto destination = std::filesystem::u8path(path);
    static std::atomic<std::uint64_t> sequence{0};
    temporary = destination;
    temporary += ".tmp-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" + std::to_string(sequence++);
    {
      std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
      stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
      stream.flush();
      if (!stream) throw std::runtime_error("The points file could not be written.");
      stream.close();
      if (!stream) throw std::runtime_error("The points file could not be closed.");
    }
    std::filesystem::rename(temporary, destination);
    log.push_back("Saved " + std::to_string(st.drawing.surveyPoints.size()) + " survey point(s) to " + path);
    return true;
  } catch (const std::exception& error) {
    std::error_code ignored;
    if (!temporary.empty()) std::filesystem::remove(temporary, ignored);
    log.push_back(std::string("Survey points save failed: ") + error.what());
    return false;
  }
}

bool LoadSurveyPointsFromJsonFile(AppCommandState& st, const char* path, std::vector<std::string>& log) {
  std::vector<SurveyPoint> points;
  try {
    if (!path || !*path) throw std::runtime_error("Choose a file path.");
    if (st.activeDrawingIdx > 0 && st.activeDrawingIdx < static_cast<int>(st.drawingTabs.size())) {
      const auto uid = st.drawingTabs[st.activeDrawingIdx].projectUid;
      for (const auto& session : st.openProjects) if (session.uid == uid && session.readOnly) throw std::runtime_error("The project is read-only.");
    }
    std::ifstream stream(std::filesystem::u8path(path), std::ios::binary);
    if (!stream) throw std::runtime_error("The points file could not be opened.");
    const auto root = PointJson::parse(stream);
    if (stream.bad()) throw std::runtime_error("The points file could not be read.");
    if (!root.is_object() || !root.contains("points") || !root.at("points").is_array()) throw std::runtime_error("Expected an object containing a points array.");
    if (root.contains("formatVersion") && PointJsonInteger(root.at("formatVersion")) != 1) throw std::runtime_error("Unsupported points file version.");
    if (root.contains("originX") != root.contains("originY")) throw std::runtime_error("Both coordinate origin values are required.");
    // Old files contained drawing-local coordinates and no origin metadata.
    const double dx = root.contains("originX") ? PointJsonCoordinate(root.at("originX")) - st.drawing.worldDocumentOriginX : 0;
    const double dy = root.contains("originY") ? PointJsonCoordinate(root.at("originY")) - st.drawing.worldDocumentOriginY : 0;
    std::unordered_set<int> ids;
    for (const auto& item : root.at("points")) {
      SurveyPoint point;
      point.id = PointJsonInteger(item.at("id"));
      if (!ids.insert(point.id).second) throw std::runtime_error("Duplicate point numbers in the points file.");
      point.easting = PointJsonCoordinate(item.at("easting")) + dx;
      point.northing = PointJsonCoordinate(item.at("northing")) + dy;
      point.elevation = PointJsonCoordinate(item.at("elevation"));
      if (!std::isfinite(point.easting) || !std::isfinite(point.northing)) throw std::runtime_error("Converted coordinates are out of range.");
      point.description = item.value("description", std::string());
      point.rawDescription = item.value("rawDescription", point.description);
      point.layer = item.value("layer", std::string());
      const int style = item.contains("labelStyle") ? PointJsonInteger(item.at("labelStyle")) : static_cast<int>(SurveyPointLabelStyle::NumberDesc);
      if (style < 0 || style > static_cast<int>(SurveyPointLabelStyle::ElevDesc)) throw std::runtime_error("Invalid point label style.");
      point.labelStyle = static_cast<SurveyPointLabelStyle>(style);
      if (item.contains("capturedAtIso") && item["capturedAtIso"].is_string())
        point.capturedAtIso = item["capturedAtIso"].get<std::string>();
      point.shotOrder = item.value("shotOrder", 0);
      point.setupNumber = item.value("setupNumber", 0);
      points.push_back(std::move(point));
    }
  } catch (const std::exception& error) {
    log.push_back(std::string("Survey points load failed: ") + error.what());
    return false;
  }
  PushUndoSnapshot(st, "Load survey points");
  // Remove the old points through their owner so no orphaned MTEXT labels survive replacement.
  while (!st.drawing.surveyPoints.empty()) RemoveSurveyPointAt(st, st.drawing.surveyPoints.size() - 1);
  ClearSelection(st);
  st.drawing.surveyPoints = std::move(points);
  st.surveyPointIdBuffers.clear();
  for (auto& point : st.drawing.surveyPoints) {
    if (point.layer.empty()) point.layer = EnsureObjectLayer(st, ObjectLayerKind::SurveyPoint, {});
    st.surveyPointIdBuffers.push_back(std::to_string(point.id));
  }
  for (size_t i = 0; i < st.drawing.surveyPoints.size(); ++i) EnsureSurveyPointLabelMtext(st, i, &log);
  BumpCadGpuCache(st);
  log.push_back("Loaded " + std::to_string(st.drawing.surveyPoints.size()) + " survey point(s) from " + path);
  return true;
}

void StartCreatePointsCommand(AppCommandState& st, std::vector<std::string>& log) {
  st.showCreatePointsWindow = true;
  st.selBoxWaitingSecond = false;
  ResetCreatePointsNextIdFromSettings(st);
  log.push_back("CREATEPOINTS — click in the drawing to place points. ESC closes. VIEWPOINTS for table.");
}

void StartViewPointsCommand(AppCommandState& st, std::vector<std::string>& log) {
  st.showViewPointsWindow = true;
  log.push_back("VIEWPOINTS — survey points table opened.");
}

void StartImportPointsCommand(AppCommandState& st, std::vector<std::string>& log) {
  st.showImportPointsWindow = true;
  st.surveyImportPreviewDirty = true;
  // REQ-083: the importer accepts .csv and .txt alike, so the hint names both.
  log.push_back("IMPORTPOINTS — choose CSV or TXT file, column order, and preview.");
}

void StartExportPointsCommand(AppCommandState& st, std::vector<std::string>& log) {
  st.showExportPointsWindow = true;
  log.push_back("EXPORTPOINTS — choose save path and column order.");
}

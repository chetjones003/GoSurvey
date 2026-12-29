#include <GoSurvey/Core/NumFormat.hpp>
#include <GoSurvey/Core/Units.hpp>

#include "ProjectWarnings.hpp"

#include "ConvertDrawing.hpp"
#include "ProjectPoints.hpp"
#include <GoSurvey/Survey/DrawingConversion.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <unordered_map>
#include <unordered_set>

namespace fs = std::filesystem;

namespace {

using Session = AppCommandState::ProjectSession;

const Session* SessionOf(const AppCommandState& st, std::uint32_t uid) {
  for (const Session& s : st.openProjects)
    if (s.uid == uid)
      return &s;
  return nullptr;
}

std::string LowerExt(const fs::path& p) {
  std::string e = p.extension().u8string();
  std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return e;
}

std::string TabFilePath(const AppCommandState& st, size_t i) {
  if (static_cast<int>(i) == st.activeDrawingIdx)
    return st.activeDocFilePath;
  return i < st.documents.size() ? st.documents[i].filePath : std::string();
}

const PointGroupRule* GroupRuleOf(const std::vector<PointGroup>& groups, const projpts::Rules& r) {
  if (r.group.empty())
    return nullptr;
  for (const PointGroup& g : groups)
    if (g.name == r.group)
      return &g.rule;
  return nullptr;
}

double MetersPerUnitOf(const AppCommandState& st) {
  return GoSurvey::Core::MetersPerInsUnit(st.drawing.drawingInsUnits,
                               st.drawing.drawingSettings.footDefinition == DrawingSettings::FootDefinition::UsSurvey);
}

}  // namespace

PointEditRisks FindPointEditRisks(const std::vector<SurveyPoint>& baseWorld, const std::vector<SurveyPoint>& curWorld,
                                  const projpts::Db& db) {
  PointEditRisks r;
  std::unordered_set<int> baseIds, curIds;
  baseIds.reserve(baseWorld.size());
  curIds.reserve(curWorld.size());
  for (const SurveyPoint& p : baseWorld)
    baseIds.insert(p.id);
  for (const SurveyPoint& p : curWorld)
    curIds.insert(p.id);
  std::unordered_map<int, const SurveyPoint*> dbById;
  dbById.reserve(db.points.size());
  for (const projpts::Entry& e : db.points)
    dbById[e.point.id] = &e.point;

  for (const SurveyPoint& p : baseWorld)
    if (!curIds.count(p.id) && dbById.count(p.id))
      r.removed.push_back(p.id);
  for (const SurveyPoint& p : curWorld) {
    if (baseIds.count(p.id))
      continue;
    const auto d = dbById.find(p.id);
    if (d != dbById.end() && !projpts::SamePointIgnoringShotOrder(*d->second, p))
      r.conflicts.push_back(p.id);
  }
  return r;
}

OtherDrawings CountOtherDrawings(const AppCommandState& st, std::uint32_t projectUid, int thisTabIdx,
                                 const std::vector<int>& removedIds) {
  OtherDrawings out;
  const Session* s = SessionOf(st, projectUid);
  if (!s || !s->points)
    return out;
  std::vector<const projpts::Entry*> doomed;
  {
    const std::unordered_set<int> ids(removedIds.begin(), removedIds.end());
    for (const projpts::Entry& e : s->points->points)
      if (ids.count(e.point.id))
        doomed.push_back(&e);
  }

  std::unordered_set<std::string> openPaths;  // generic, lexically normal
  for (size_t i = 1; i < st.drawingTabs.size(); ++i) {
    if (st.drawingTabs[i].projectUid != projectUid)
      continue;
    const std::string path = TabFilePath(st, i);
    if (!path.empty())
      openPaths.insert(fs::u8path(path).lexically_normal().generic_u8string());
    if (static_cast<int>(i) == thisTabIdx)
      continue;
    if (st.drawingTabs[i].pointsMode != AppCommandState::DrawingTab::PointsMode::Shared)
      continue;  // it holds its own points (or has not joined yet): nothing here is its to lose
    const bool active = static_cast<int>(i) == st.activeDrawingIdx;
    if (!active && i >= st.documents.size())
      continue;
    const projpts::Rules& rules = active ? st.drawing.pointVisibility : st.documents[i].content.pointVisibility;
    const auto& groups = active ? st.drawing.pointGroups : st.documents[i].content.pointGroups;
    const PointGroupRule* g = GroupRuleOf(groups, rules);
    if (std::any_of(doomed.begin(), doomed.end(),
                    [&](const projpts::Entry* e) { return projpts::ShowsEntry(rules, g, *e); })) {
      ++out.open;
      out.names.push_back(st.drawingTabs[i].name);
    }
  }

  // Drawings of the project that are not open: their rules are saved inside the DWG, so all that can be
  // said honestly is that they might show these points.
  const auto lay = s->project.layout.find("drawings");
  const fs::path dir = s->project.Folder() / (lay != s->project.layout.end() ? lay->second : std::string("Drawings"));
  std::error_code ec;
  if (fs::is_directory(dir, ec)) {
    for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
      std::error_code fe;
      if (!it->is_regular_file(fe) || LowerExt(it->path()) != ".dwg")
        continue;
      if (!openPaths.count(it->path().lexically_normal().generic_u8string()))
        ++out.closedMaybe;
    }
  }
  return out;
}

int NextFreePointNumber(const projpts::Db& db, const std::vector<SurveyPoint>& drawingPoints, int floorId) {
  int m = floorId;
  for (const projpts::Entry& e : db.points)
    m = std::max(m, e.point.id);
  for (const SurveyPoint& p : drawingPoints)
    m = std::max(m, p.id);
  return m + 1;
}

void AnswerPointEdit(AppCommandState& st, bool deleteQuestion, AppCommandState::PointEditPrompt::Answer a) {
  if (!st.pointEditPrompt.active)
    return;
  (deleteQuestion ? st.pointEditPrompt.deleteAnswer : st.pointEditPrompt.conflictAnswer) = a;
}

std::vector<UnsavedProject> ProjectsWithUnsavedPoints(AppCommandState& st, std::uint32_t onlyUid,
                                                      std::vector<std::string>& log) {
  std::vector<UnsavedProject> out;
  for (Session& s : st.openProjects) {
    if (onlyUid != 0 && s.uid != onlyUid)
      continue;
    if (!s.points || !s.points->dirty || s.readOnly)
      continue;
    if (FlushProjectPointDb(s, log))
      continue;
    UnsavedProject u;
    u.name = s.project.name;
    for (size_t i = 1; i < st.drawingTabs.size(); ++i)
      if (st.drawingTabs[i].projectUid == s.uid)
        u.drawings.push_back(st.drawingTabs[i].name);
    out.push_back(std::move(u));
  }
  return out;
}

void TagClipboardOrigin(AppCommandState& st) {
  CadClipboard& cb = st.clipboard;
  const int i = st.activeDrawingIdx;
  cb.srcProjectUid = (i >= 1 && i < static_cast<int>(st.drawingTabs.size())) ? st.drawingTabs[static_cast<size_t>(i)].projectUid : 0u;
  const Session* s = cb.srcProjectUid ? SessionOf(st, cb.srcProjectUid) : nullptr;
  cb.srcProjectName = s ? s->project.name : std::string();
  cb.srcProjectFolder = s ? s->project.Folder().u8string() : std::string();
  cb.srcZone = st.drawing.drawingSettings.zoneCode;
  cb.srcMetersPerUnit = MetersPerUnitOf(st);
  cb.srcTransformApplied = st.drawing.drawingSettings.transform.apply;
  cb.srcOriginX = st.drawing.worldDocumentOriginX;
  cb.srcOriginY = st.drawing.worldDocumentOriginY;
  cb.content.drawingLayerTable = st.drawing.drawingLayerTable;  // see AddClipboardLayers
}

namespace {

/// What converting the clipboard into the ACTIVE drawing would take, and what stands in the way (why).
geo::ConversionPlan PlanClipboardConversion(const AppCommandState& st, std::string& why) {
  const CadClipboard& cb = st.clipboard;
  geo::ConversionInput in;
  in.fromZone = cb.srcZone;
  in.toZone = st.drawing.drawingSettings.zoneCode;
  in.fromMetersPerUnit = cb.srcMetersPerUnit;
  in.toMetersPerUnit = MetersPerUnitOf(st);
  ClipboardWorldExtents(cb, &in.minX, &in.maxX, &in.minY, &in.maxY);
  geo::ConversionPlan plan = geo::PlanConversion(in);
  if (cb.fromPaper) {
    plan.ok = false;
    why = "A copy from a paper layout has no ground coordinates to convert.";
    return plan;
  }
  if (!plan.ok) {
    why = plan.error;
    return plan;
  }
  std::vector<std::string> blockers = UnconvertibleKinds(cb, plan.zoneDiffers);
  if (plan.zoneDiffers && st.drawing.drawingSettings.transform.apply && !cb.srcTransformApplied)
    blockers.push_back("into a drawing with a ground-to-grid transformation");
  if (!blockers.empty()) {
    plan.ok = false;
    why = "Convert cannot move";
    for (size_t i = 0; i < blockers.size(); ++i)
      why += (i == 0 ? " " : ", ") + blockers[i];
    why += ".";
  }
  return plan;
}

}  // namespace

PasteCheck CheckClipboardPaste(const AppCommandState& st) {
  PasteCheck pc;
  const CadClipboard& cb = st.clipboard;
  const int i = st.activeDrawingIdx;
  const std::uint32_t dest =
      (i >= 1 && i < static_cast<int>(st.drawingTabs.size())) ? st.drawingTabs[static_cast<size_t>(i)].projectUid : 0u;

  const double destUnit = MetersPerUnitOf(st);
  const bool unitsDiffer = cb.srcMetersPerUnit > 0.0 && destUnit > 0.0 && std::fabs(cb.srcMetersPerUnit - destUnit) > 1e-12;

  const Session* ds = dest ? SessionOf(st, dest) : nullptr;
  std::string destName = ds ? ds->project.name : std::string("(no project)");
  std::string srcName = cb.srcProjectName.empty() ? std::string("(no project)") : cb.srcProjectName;
  // Two open projects can share a name (a received copy of a project you also have open): then the name
  // alone does not say which is which, so each is shown with its folder (issue #726).
  if (ds != nullptr && cb.srcProjectUid != 0 && cb.srcProjectUid != dest && destName == srcName) {
    destName += " (" + ds->project.Folder().u8string() + ")";
    srcName += " (" + cb.srcProjectFolder + ")";
  }

  const bool zoneDiffers = !cb.srcZone.empty() && !st.drawing.drawingSettings.zoneCode.empty() &&
                           cb.srcZone != st.drawing.drawingSettings.zoneCode;

  if (zoneDiffers) {
    pc.verdict = PasteCheck::Verdict::Block;
    const std::string destination = dest ? "this drawing (project " + destName + ")" : "this standalone drawing";
    pc.text = "The copied objects use the coordinate system " + cb.srcZone + ", but " + destination + " uses " +
              st.drawing.drawingSettings.zoneCode +
              ". Pasting them as they are would put them in the wrong place on the ground, so this paste is blocked.";
    std::string why;
    const geo::ConversionPlan plan = PlanClipboardConversion(st, why);
    pc.canConvert = plan.ok;
    if (plan.ok) {
      char buf[96];
      PrintRounded(buf, sizeof buf, " The leftover error after converting is %.4f m.", plan.residualMeters);
      pc.text += " Convert moves them into this drawing's coordinate system and units, keeping their place on the ground." +
                 std::string(buf);
    } else {
      pc.text += " They cannot be converted: " + why;
    }
    return pc;
  }

  if (cb.srcProjectUid == 0 && dest == 0) {
    // Standalone drawings still offer AutoCAD-compatible unit conversion, never silently. A defined
    // coordinate-system mismatch is handled above with the existing Convert / Cancel flow.
    if (!unitsDiffer)
      return pc;
    pc.verdict = PasteCheck::Verdict::Warn;
    pc.text = "The copied objects are drawn in a different unit than this drawing, so they will come in at the wrong "
              "size unless you convert them.\n";
    std::string why;
    pc.canConvert = PlanClipboardConversion(st, why).ok;
    return pc;
  }
  std::string text;
  if (cb.srcProjectUid != 0 && dest != 0 && cb.srcProjectUid != dest)
    text += "The copied objects come from project \"" + srcName + "\" and are being pasted into project \"" + destName +
            "\". Anything pasted becomes part of the destination project, and point numbers that collide there are "
            "renumbered or you are asked.\n";
  if (unitsDiffer) {
    text += "The copied objects are drawn in a different unit than this drawing, so they will come in at the wrong size "
            "unless you convert them.\n";
    std::string why;
    pc.canConvert = PlanClipboardConversion(st, why).ok;
  }
  if (!text.empty()) {
    pc.verdict = PasteCheck::Verdict::Warn;
    pc.text = std::move(text);
  }
  return pc;
}

bool ConvertClipboardForPaste(AppCommandState& st, std::vector<std::string>& log) {
  std::string why;
  const geo::ConversionPlan plan = PlanClipboardConversion(st, why);
  if (!plan.Needed()) {
    log.push_back("PASTE - nothing to convert: the copied objects already match this drawing.");
    return true;
  }
  if (!plan.ok) {
    log.push_back("PASTE - not converted: " + why);
    return false;
  }
  CadClipboard& cb = st.clipboard;
  ApplyClipboardConversion(cb, plan.transform, st.drawing.worldDocumentOriginX, st.drawing.worldDocumentOriginY);
  cb.srcZone = st.drawing.drawingSettings.zoneCode;
  cb.srcMetersPerUnit = MetersPerUnitOf(st);
  char buf[96];
  PrintRounded(buf, sizeof buf, " (leftover error %.4f m).", plan.residualMeters);
  std::string what = plan.zoneDiffers ? "coordinate system" : "unit";
  if (plan.zoneDiffers && plan.unitsDiffer)
    what += " and unit";
  log.push_back("PASTE - the copied objects were converted to this drawing's " + what + buf);
  return true;
}

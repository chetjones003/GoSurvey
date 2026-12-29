#include "ProjectPoints.hpp"

#include "ProjectWarnings.hpp"

#include <algorithm>
#include <filesystem>
#include <unordered_map>
#include <unordered_set>

namespace fs = std::filesystem;

namespace {

constexpr double kSaveDelaySeconds = 0.75;  // collect a burst of edits into one write
constexpr double kRetrySeconds = 5.0;       // after a failed write

using Tab = AppCommandState::DrawingTab;

AppCommandState::ProjectSession* SessionOf(AppCommandState& st, std::uint32_t uid) {
  for (auto& s : st.openProjects)
    if (s.uid == uid)
      return &s;
  return nullptr;
}

std::string PointsFolder(const gsproj::Project& p) {
  const auto it = p.layout.find("points");
  return it != p.layout.end() ? it->second : std::string("Points");
}

fs::path DbFile(const AppCommandState::ProjectSession& s) {
  return projpts::DbPath(s.project.Folder(), PointsFolder(s.project));
}

/// REQ-376 clause 3: the drawing that creates a point is named by its project-relative path, or by the
/// tab's name while it has never been saved.
std::string SourceKey(const AppCommandState& st, const AppCommandState::ProjectSession& s, int tabIdx) {
  if (!st.activeDocFilePath.empty()) {
    const fs::path rel = fs::u8path(st.activeDocFilePath).lexically_relative(s.project.Folder());
    const std::string r = rel.generic_u8string();
    if (!rel.empty() && r.rfind("..", 0) != 0)
      return r;
  }
  return st.drawingTabs[static_cast<size_t>(tabIdx)].name;
}

/// The drawing's point group named by its rules, or null (a missing group matches nothing).
const PointGroupRule* RuleGroupOf(const AppCommandState& st) {
  if (st.drawing.pointVisibility.group.empty())
    return nullptr;
  const int gi = FindPointGroupIndex(st, st.drawing.pointVisibility.group);
  return gi >= 0 ? &st.drawing.pointGroups[static_cast<size_t>(gi)].rule : nullptr;
}

/// The index of the label MTEXT that \p look names, or -1 when it is gone or belongs to a point already.
int UnclaimedLabelIndex(const AppCommandState& st, const projpts::PointLook& look) {
  if (look.labelMtextAnnId == 0)
    return -1;
  const EntityRef r = FindEntityById(st, look.labelMtextAnnId);
  if (!r.valid() || r.kind != EntityKind::Annotation)
    return -1;
  const CadAnnotation& a = st.drawing.cadAnnotations[static_cast<size_t>(r.index)];
  return a.kind == CadAnnotation::Kind::Mtext && a.surveyPointLabelForId < 0 ? r.index : -1;
}

/// Keeps the styles of points that leave the view but stay in the project, and drops the looks and labels
/// of points that are not coming back.
void StashLooks(AppCommandState& st, const projpts::Db& db, const std::unordered_map<int, size_t>& shown) {
  std::unordered_set<int> known;
  known.reserve(db.points.size());
  for (const projpts::Entry& e : db.points)
    known.insert(e.point.id);
  projpts::PointLooks& looks = st.drawing.pointLooks;
  for (const SurveyPoint& p : st.drawing.surveyPoints)
    if (!shown.count(p.id))
      if (const auto kept = looks.try_emplace(p.id, projpts::LookOf(p)); kept.second)  // else it was refused a hidden number
        kept.first->second.labelMtextAnnId = 0;  // its label is erased with it
  for (auto it = looks.begin(); it != looks.end();) {
    if (!shown.count(it->first)) {
      if (const int label = UnclaimedLabelIndex(st, it->second); label >= 0)
        EraseCadAnnotationAtIndex(st, static_cast<size_t>(label));
      it->second.labelMtextAnnId = 0;
    }
    it = known.count(it->first) ? std::next(it) : looks.erase(it);
  }
}

/// Carries what \p drawing shows for point \p from over to its new number \p to, before the next pull.
void RenumberLook(DrawingContent& drawing, int from, int to) {
  projpts::Rules& rules = drawing.pointVisibility;
  const int fi = FindSurveyPointIndexById(drawing.surveyPoints, from);
  const int ti = FindSurveyPointIndexById(drawing.surveyPoints, to);
  if (projpts::HasId(rules.hidden, from)) {
    projpts::RemoveId(&rules.hidden, from);
    projpts::AddId(&rules.hidden, to);
  } else {
    projpts::RemoveId(&rules.hidden, to);  // the point that was hidden under this number is gone
    if (projpts::HasId(rules.shown, from) || (fi >= 0 && !rules.idRanges.empty()))
      projpts::AddId(&rules.shown, to);
  }
  projpts::RemoveId(&rules.shown, from);

  projpts::PointLook look;
  if (fi >= 0) {
    SurveyPoint& p = drawing.surveyPoints[static_cast<size_t>(fi)];
    const std::uint64_t replaced = ti >= 0 ? drawing.surveyPoints[static_cast<size_t>(ti)].labelMtextAnnId : 0;
    look = projpts::LookOf(p);
    p.labelMtextAnnId = replaced;  // goes with the old number at the next pull
    for (CadAnnotation& a : drawing.cadAnnotations) {
      if (a.surveyPointLabelForId == from)
        a.surveyPointLabelForId = ti >= 0 ? to : -1;
      else if (a.surveyPointLabelForId == to)
        a.surveyPointLabelForId = from;
    }
  } else if (const auto it = drawing.pointLooks.find(from); it != drawing.pointLooks.end()) {
    look = it->second;
    drawing.pointLooks.erase(it);
  } else {
    return;
  }
  if (ti < 0) {
    drawing.pointLooks[to] = std::move(look);
    return;
  }
  // The point that had this number was overwritten; its place in the drawing takes the new look.
  SurveyPoint& taken = drawing.surveyPoints[static_cast<size_t>(ti)];
  projpts::ApplyLook(look, &taken);
  if (fi >= 0)
    taken.labelMtextAnnId = look.labelMtextAnnId;
}

/// Keeps the styles of the points in \p base that the drawing no longer holds, for when they come back.
void RememberMissing(AppCommandState& st, const std::vector<SurveyPoint>& base) {
  std::unordered_set<int> held;
  held.reserve(st.drawing.surveyPoints.size());
  for (const SurveyPoint& p : st.drawing.surveyPoints)
    held.insert(p.id);
  for (const SurveyPoint& p : base)
    if (!held.count(p.id))
      st.drawing.pointLooks[p.id] = projpts::LookOf(p);
}

/// Makes the tab's points exactly what the database holds AND the drawing's rules show (REQ-377).
/// Points that are no longer shown go (with their label MTEXT); new and changed ones get their label
/// rebuilt; everything else keeps its label link. Styles are the drawing's own (projpts::PointLook).
void Pull(AppCommandState& st, Tab& tab, const projpts::Db& db) {
  const double ox = st.drawing.worldDocumentOriginX;
  const double oy = st.drawing.worldDocumentOriginY;
  const std::vector<const projpts::Entry*> shown = projpts::Visible(st.drawing.pointVisibility, RuleGroupOf(st), db);
  std::unordered_map<int, size_t> inDb;
  inDb.reserve(shown.size());
  for (size_t i = 0; i < shown.size(); ++i)
    inDb[shown[i]->point.id] = i;
  StashLooks(st, db, inDb);

  for (size_t i = st.drawing.surveyPoints.size(); i-- > 0;)
    if (!inDb.count(st.drawing.surveyPoints[i].id))
      RemoveSurveyPointAt(st, i);

  std::unordered_map<int, const SurveyPoint*> old;
  old.reserve(st.drawing.surveyPoints.size());
  for (const SurveyPoint& p : st.drawing.surveyPoints)
    old[p.id] = &p;

  std::vector<SurveyPoint> next;
  next.reserve(shown.size());
  std::vector<size_t> relabel;
  std::vector<SurveyPoint> base;
  base.reserve(shown.size());
  int maxId = 0;
  for (const projpts::Entry* ep : shown) {
    const projpts::Entry& e = *ep;
    SurveyPoint p = e.point;
    p.easting -= ox;
    p.northing -= oy;
    maxId = std::max(maxId, p.id);
    const auto o = old.find(p.id);
    if (o != old.end()) {
      SurveyPoint ow = *o->second;
      ow.easting += ox;
      ow.northing += oy;
      projpts::ApplyLook(projpts::LookOf(*o->second), &p);
      p.labelMtextAnnId = o->second->labelMtextAnnId;
      if (!projpts::SamePoint(ow, e.point))
        relabel.push_back(next.size());
    } else {
      if (const auto look = st.drawing.pointLooks.find(p.id); look != st.drawing.pointLooks.end()) {
        projpts::ApplyLook(look->second, &p);
        if (const int label = UnclaimedLabelIndex(st, look->second); label >= 0) {
          p.labelMtextAnnId = look->second.labelMtextAnnId;
          st.drawing.cadAnnotations[static_cast<size_t>(label)].surveyPointLabelForId = p.id;
        }
      }
      relabel.push_back(next.size());
    }
    st.drawing.pointLooks.erase(p.id);  // the point carries it now
    base.push_back(e.point);
    projpts::ApplyLook(projpts::LookOf(p), &base.back());
    next.push_back(std::move(p));
  }
  st.drawing.surveyPoints = std::move(next);
  st.surveyPointIdBuffers.clear();
  st.selectedSurveyPointIndices.clear();
  for (const size_t i : relabel)
    EnsureSurveyPointLabelMtext(st, i, nullptr);
  for (const projpts::Entry& e : db.points)  // a number hidden in this drawing is still taken (REQ-376 clause 4)
    maxId = std::max(maxId, e.point.id);
  st.drawing.createPointsNextId = std::max(st.drawing.createPointsNextId, maxId + 1);
  tab.pointsBaseWorld = std::move(base);
  tab.pointsRevision = db.revision;
  tab.pointsRulesApplied = st.drawing.pointVisibility;
  RebuildFieldToFinish(st, nullptr);
  BumpCadGpuCache(st);
}

/// REQ-383: shows the question for this edit. Answers already given for the same edit are kept, so a
/// delete question can follow a number-conflict question.
void RaisePointEditPrompt(AppCommandState& st, const AppCommandState::ProjectSession& s, int tabIdx,
                          const PointEditRisks& risks, const OtherDrawings& others) {
  auto& p = st.pointEditPrompt;
  if (!p.active) {
    p = {};
    p.active = true;
  }
  p.projectUid = s.uid;
  p.tabIdx = tabIdx;
  p.projectName = s.project.name;
  p.removed = risks.removed;
  p.conflicts = risks.conflicts;
  p.othersOpenShowing = others.open;
  p.othersClosedMaybe = others.closedMaybe;
  p.otherNames = others.names;
  p.deletePending = others.Total() > 0 && !risks.removed.empty();
}

}  // namespace

void OpenProjectPointDb(AppCommandState::ProjectSession& s, std::vector<std::string>& log) {
  auto db = std::make_shared<projpts::Db>();
  std::string err;
  if (!projpts::Load(DbFile(s), s.project.id, db.get(), &err)) {
    s.points.reset();
    s.pointsError = err;
    log.push_back("Project " + s.project.name + " - " + err +
                  " Its drawings keep their points in the DWG, and the file was not changed.");
    return;
  }
  s.points = std::move(db);
  s.pointsError.clear();
}

bool FlushProjectPointDb(AppCommandState::ProjectSession& s, std::vector<std::string>& log) {
  if (!s.points || !s.points->dirty || s.readOnly)
    return true;
  std::string err;
  if (!projpts::Save(DbFile(s), *s.points, &err)) {
    log.push_back("Project " + s.project.name + " - the point database could not be saved (" + err + ").");
    return false;
  }
  s.points->dirty = false;
  return true;
}

void SyncProjectPoints(AppCommandState& st, std::vector<std::string>& log, double now) {
  if (st.openProjects.empty())
    return;

  // Debounced save of every open project's database (REQ-376 clause 7: with the project, not only on
  // drawing save).
  for (auto& s : st.openProjects) {
    projpts::Db* db = s.points.get();
    if (!db || !db->dirty || s.readOnly || now - db->dirtySince < kSaveDelaySeconds || now < db->nextRetry)
      continue;
    if (!FlushProjectPointDb(s, log))
      db->nextRetry = now + kRetrySeconds;
  }

  const int idx = st.activeDrawingIdx;
  if (st.pointEditPrompt.active && st.pointEditPrompt.tabIdx != idx)
    st.pointEditPrompt = {};  // the user left the drawing; its edit asks again when they return
  if (idx < 1 || idx >= static_cast<int>(st.drawingTabs.size()) || idx != st.prevDrawingIdx || st.blockEditActive)
    return;  // Start tab, a tab switch still pending, or BEDIT holding the model arrays
  Tab& tab = st.drawingTabs[static_cast<size_t>(idx)];
  if (tab.projectUid == 0 || tab.pointsMode == Tab::PointsMode::Detached)
    return;
  AppCommandState::ProjectSession* s = SessionOf(st, tab.projectUid);
  if (!s || !s->points)
    return;
  projpts::Db& db = *s->points;

  if (tab.pointsMode == Tab::PointsMode::Unattached) {
    if (!st.drawing.surveyPoints.empty()) {
      tab.pointsMode = Tab::PointsMode::Detached;
      log.push_back("Project " + s->project.name + " - \"" + tab.name + "\" holds " +
                    std::to_string(st.drawing.surveyPoints.size()) +
                    " point(s) of its own. They stay in the drawing and are not shared with the project; "
                    "Add Drawing to Project merges them.");
      return;
    }
    tab.pointsMode = Tab::PointsMode::Shared;
    Pull(st, tab, db);
    return;
  }

  const double ox = st.drawing.worldDocumentOriginX;
  const double oy = st.drawing.worldDocumentOriginY;
  if (!projpts::EqualsWorld(st.drawing.surveyPoints, ox, oy, tab.pointsBaseWorld)) {
    if (s->readOnly) {
      log.push_back("Project " + s->project.name + " is open read-only; the point change was undone.");
      RememberMissing(st, tab.pointsBaseWorld);
      Pull(st, tab, db);
      return;
    }
    std::vector<SurveyPoint> cur = projpts::ToWorld(st.drawing.surveyPoints, ox, oy);
    auto& ask = st.pointEditPrompt;
    using Answer = AppCommandState::PointEditPrompt::Answer;

    // REQ-377 / REQ-383: the drawing holds only the points its rules show, so a number it "adds" may
    // already be in the database, hidden here, and a point it deletes may be shown by other drawings.
    // Either would silently damage shared data, so the edit waits for the user's answer (clauses 2
    // and 4); cancelling puts the view back (REQ-201).
    const PointEditRisks risks = FindPointEditRisks(tab.pointsBaseWorld, cur, db);
    // Still waiting for the answer to the same edit: nothing to recompute (the folder scan below is not
    // something to repeat every frame while a dialog is open).
    if (ask.active && ask.tabIdx == idx && ask.removed == risks.removed && ask.conflicts == risks.conflicts &&
        ((!risks.conflicts.empty() && ask.conflictAnswer == Answer::None) ||
         (ask.deletePending && ask.deleteAnswer == Answer::None)))
      return;
    std::vector<SurveyPoint> keptForDb;  // deleted here but kept in the database ("hide in this drawing only")
    std::vector<int> hideIds;

    if (!risks.conflicts.empty()) {
      if (ask.conflictAnswer == Answer::None) {
        RaisePointEditPrompt(st, *s, idx, risks, OtherDrawings{});
        return;
      }
      if (ask.conflictAnswer == Answer::Cancel) {
        log.push_back("Project " + s->project.name + " - point number " + std::to_string(risks.conflicts.front()) +
                      " already exists in the project (hidden in this drawing); the change was cancelled.");
        ask = {};
        RememberMissing(st, tab.pointsBaseWorld);
        Pull(st, tab, db);
        return;
      }
      if (ask.conflictAnswer == Answer::Renumber) {
        int next = NextFreePointNumber(db, cur, st.drawing.createPointsNextId - 1);
        for (const int oldId : risks.conflicts) {
          const int j = SurveyPointIndexForId(st, oldId);
          if (j < 0)
            continue;
          for (CadAnnotation& a : st.drawing.cadAnnotations)
            if (a.surveyPointLabelForId == oldId)
              a.surveyPointLabelForId = next;
          st.drawing.surveyPoints[static_cast<size_t>(j)].id = next;
          cur[static_cast<size_t>(j)].id = next;
          MigrateFieldToFinishPointId(st, oldId, next);
          EnsureSurveyPointLabelMtext(st, static_cast<size_t>(j), nullptr);
          log.push_back("Project " + s->project.name + " - point number " + std::to_string(oldId) +
                        " already exists in the project; the new point was renumbered " + std::to_string(next) + ".");
          ++next;
        }
        st.surveyPointIdBuffers.clear();
        st.drawing.createPointsNextId = std::max(st.drawing.createPointsNextId, next);
      }
      // Proceed = overwrite: ApplyChanges replaces the database's point and says so in the log.
    }

    if (!risks.removed.empty()) {
      const OtherDrawings others = CountOtherDrawings(st, tab.projectUid, idx, risks.removed);
      if (others.Total() > 0) {
        if (ask.deleteAnswer == Answer::None) {
          RaisePointEditPrompt(st, *s, idx, risks, others);
          return;
        }
        if (ask.deleteAnswer == Answer::Cancel) {
          log.push_back("Project " + s->project.name + " - the delete was cancelled; " +
                        std::to_string(risks.removed.size()) + " point(s) stay in the project.");
          ask = {};
          RememberMissing(st, tab.pointsBaseWorld);
          Pull(st, tab, db);
          return;
        }
        if (ask.deleteAnswer == Answer::HideHere) {
          std::unordered_set<int> keep(risks.removed.begin(), risks.removed.end());
          for (const SurveyPoint& p : tab.pointsBaseWorld)
            if (keep.count(p.id))
              keptForDb.push_back(p);
          hideIds = risks.removed;
          RememberMissing(st, tab.pointsBaseWorld);
        }
      }
    }
    ask = {};

    std::unordered_set<int> baseIds;
    baseIds.reserve(tab.pointsBaseWorld.size());
    for (const SurveyPoint& p : tab.pointsBaseWorld)
      baseIds.insert(p.id);
    std::vector<int> freshIds;  // numbers this drawing did not have a frame ago
    for (const SurveyPoint& p : cur)
      if (!baseIds.count(p.id))
        freshIds.push_back(p.id);

    const bool upToDate = tab.pointsRevision == db.revision;
    if (keptForDb.empty()) {
      projpts::ApplyChanges(&db, tab.pointsBaseWorld, cur, SourceKey(st, *s, idx), now, &log);
    } else {  // the database still holds what this drawing only hides
      std::vector<SurveyPoint> forDb = cur;
      forDb.insert(forDb.end(), keptForDb.begin(), keptForDb.end());
      projpts::ApplyChanges(&db, tab.pointsBaseWorld, forDb, SourceKey(st, *s, idx), now, &log);
      for (const int id : hideIds)
        projpts::AddId(&st.drawing.pointVisibility.hidden, id);
      BumpCadGpuCache(st);  // the rules are part of the drawing: it now has unsaved changes
      log.push_back("Project " + s->project.name + " - " + std::to_string(hideIds.size()) +
                    " point(s) hidden in this drawing only; other drawings still show them.");
    }
    // REQ-377 clause 2: a point that appears in this drawing is shown here from now on, whatever the
    // filters say. Points the user removed from view are not touched (they were deleted).
    const bool rulesInSync = tab.pointsRulesApplied == st.drawing.pointVisibility;
    // Issue #725: a number the user hid here and then created again (Overwrite, or a point that was
    // hidden and re-added) is a deliberate later action. Left in `hidden` it would win over the pin
    // (REQ-377: hidden beats pinned) and the point would vanish the next time the view is rebuilt,
    // e.g. when the drawing is reopened.
    bool unhid = false;
    for (const int id : freshIds)
      if (projpts::HasId(st.drawing.pointVisibility.hidden, id)) {
        projpts::RemoveId(&st.drawing.pointVisibility.hidden, id);
        unhid = true;
      }
    if (unhid)
      BumpCadGpuCache(st);  // the rules are part of the drawing: it now has unsaved changes
    for (const int id : freshIds)
      projpts::AddId(&st.drawing.pointVisibility.shown, id);
    if (rulesInSync)
      tab.pointsRulesApplied = st.drawing.pointVisibility;  // pinning a point changes nothing on screen
    tab.pointsBaseWorld = std::move(cur);
    if (upToDate)
      tab.pointsRevision = db.revision;
  } else {
    for (size_t i = 0; i < tab.pointsBaseWorld.size(); ++i)  // same points in the same order
      projpts::ApplyLook(projpts::LookOf(st.drawing.surveyPoints[i]), &tab.pointsBaseWorld[i]);
    if (st.pointEditPrompt.active)
      st.pointEditPrompt = {};  // the edit that raised the question is gone (undone, or the drawing was reloaded)
  }
  if (tab.pointsRevision != db.revision || tab.pointsRulesApplied != st.drawing.pointVisibility)
    Pull(st, tab, db);
}

projpts::Db* ActiveProjectDb(AppCommandState& st) {
  const int i = st.activeDrawingIdx;
  if (i < 1) {
    AppCommandState::ProjectSession* home = SessionOf(st, st.projectHomeUid);  // the project Home page (#1931)
    return home ? home->points.get() : nullptr;
  }
  if (i >= static_cast<int>(st.drawingTabs.size()))
    return nullptr;
  const Tab& tab = st.drawingTabs[static_cast<size_t>(i)];
  if (tab.projectUid == 0 || tab.pointsMode != Tab::PointsMode::Shared)
    return nullptr;
  AppCommandState::ProjectSession* s = SessionOf(st, tab.projectUid);
  return s ? s->points.get() : nullptr;
}

ProjectPointCounts CountProjectPoints(AppCommandState& st) {
  ProjectPointCounts c;
  const projpts::Db* db = ActiveProjectDb(st);
  if (!db)
    return c;
  c.total = db->points.size();
  c.hidden = projpts::HiddenCount(st.drawing.pointVisibility, RuleGroupOf(st), *db);
  c.shown = c.total - c.hidden;
  return c;
}

std::vector<std::string> ProjectPointSources(AppCommandState& st) {
  std::vector<std::string> out;
  const projpts::Db* db = ActiveProjectDb(st);
  if (!db)
    return out;
  std::unordered_set<std::string> seen;
  for (const projpts::Entry& e : db->points)
    if (!e.sourceDrawing.empty() && seen.insert(e.sourceDrawing).second)
      out.push_back(e.sourceDrawing);
  std::sort(out.begin(), out.end());
  return out;
}

EditDatabasePointResult EditDatabasePoint(AppCommandState& st, int pointNumber, const SurveyPoint& newValues,
                                          double now, std::vector<std::string>& log) {
  EditDatabasePointResult r;
  if (!ActiveProjectDb(st))
    return r;
  AppCommandState::ProjectSession* s = SessionOf(st, ActiveOrHomeProjectUid(st));
  if (s->readOnly) {
    r.status = EditDatabasePointStatus::ReadOnly;
    return r;
  }
  projpts::Db& db = *s->points;
  const auto it = std::find_if(db.points.begin(), db.points.end(),
                               [&](const projpts::Entry& e) { return e.point.id == pointNumber; });
  if (it == db.points.end())
    return r;
  if (newValues.id != pointNumber) {
    const auto collide = std::find_if(db.points.begin(), db.points.end(),
                                      [&](const projpts::Entry& e) { return e.point.id == newValues.id; });
    if (collide != db.points.end()) {
      r.status = EditDatabasePointStatus::Collision;
      return r;
    }
  }
  const std::string renamedFrom = it->point.id != newValues.id ? std::to_string(it->point.id) : std::string();
  const int oldId = it->point.id;
  it->point.id = newValues.id;
  it->point.easting = newValues.easting;
  it->point.northing = newValues.northing;
  it->point.elevation = newValues.elevation;
  it->point.description = newValues.description;
  it->point.rawDescription = newValues.rawDescription;
  MigrateFieldToFinishPointId(st, oldId, newValues.id);
  if (oldId != newValues.id)
    for (size_t i = 1; i < st.drawingTabs.size(); ++i) {
      if (st.drawingTabs[i].projectUid != s->uid || st.drawingTabs[i].pointsMode != Tab::PointsMode::Shared)
        continue;
      if (static_cast<int>(i) == st.activeDrawingIdx)
        RenumberLook(st.drawing, oldId, newValues.id);
      else if (i < st.documents.size())
        RenumberLook(st.documents[i].content, oldId, newValues.id);
    }
  ++db.revision;
  if (!db.dirty) {
    db.dirty = true;
    db.dirtySince = now;
  }
  if (!renamedFrom.empty())
    log.push_back("Survey Point Database - point " + renamedFrom + " renumbered " + std::to_string(newValues.id) + ".");
  r.status = EditDatabasePointStatus::Applied;
  return r;
}

int SelectDatabasePoints(AppCommandState& st, const std::vector<int>& pointNumbers) {
  st.selectedSurveyPointIndices.clear();
  std::unordered_set<int> want(pointNumbers.begin(), pointNumbers.end());
  std::unordered_set<int> found;
  for (size_t i = 0; i < st.drawing.surveyPoints.size(); ++i)
    if (want.count(st.drawing.surveyPoints[i].id)) {
      st.selectedSurveyPointIndices.push_back(static_cast<int>(i));
      found.insert(st.drawing.surveyPoints[i].id);
    }
  int refused = 0;
  for (const int id : pointNumbers)
    if (!found.count(id))
      ++refused;
  return refused;
}

void ResolveGridNumberConflict(AppCommandState& st, GridConflictAnswer answer, double now,
                               std::vector<std::string>& log) {
  auto& c = st.surveyPointGridConflict;
  if (!c.active)
    return;
  if (answer == GridConflictAnswer::Cancel) {
    log.push_back("Survey Point Database - renumber cancelled; point " + std::to_string(c.oldNumber) +
                  " unchanged.");
    c = {};
    return;
  }
  projpts::Db* db = ActiveProjectDb(st);
  if (!db) {
    c = {};
    return;
  }
  SurveyPoint values = c.pendingValues;
  if (answer == GridConflictAnswer::Overwrite) {
    const int overwritten = c.newNumber;
    db->points.erase(std::remove_if(db->points.begin(), db->points.end(),
                                    [&](const projpts::Entry& e) {
                                      return e.point.id == overwritten && e.point.id != c.oldNumber;
                                    }),
                     db->points.end());
    log.push_back("Survey Point Database - point " + std::to_string(overwritten) +
                  " was overwritten by renumbering point " + std::to_string(c.oldNumber) + ".");
  } else {  // Renumber: the colliding entry keeps its number; the edited point gets a fresh one instead
    std::unordered_set<int> used;
    for (const projpts::Entry& e : db->points)
      used.insert(e.point.id);
    int next = 1;
    while (used.count(next))
      ++next;
    log.push_back("Survey Point Database - point " + std::to_string(c.newNumber) +
                  " already exists; point " + std::to_string(c.oldNumber) + " was renumbered " +
                  std::to_string(next) + " instead.");
    values.id = next;
  }
  EditDatabasePoint(st, c.oldNumber, values, now, log);
  c = {};
}

int HideSelectedPointsHere(AppCommandState& st) {
  if (!ActiveProjectDb(st))
    return 0;
  int n = 0;
  for (const int idx : st.selectedSurveyPointIndices)
    if (idx >= 0 && idx < static_cast<int>(st.drawing.surveyPoints.size())) {
      projpts::AddId(&st.drawing.pointVisibility.hidden, st.drawing.surveyPoints[static_cast<size_t>(idx)].id);
      ++n;
    }
  if (n > 0)
    BumpCadGpuCache(st);  // the rules are part of the drawing: it now has unsaved changes
  return n;
}

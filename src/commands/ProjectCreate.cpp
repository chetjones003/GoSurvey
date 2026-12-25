// A new project with the files the user already has (#1931): what each file will do in the project, shown on the
// New Project form before anything is written, and the all-or-nothing creation itself. Declared in
// ProjectAddFlow.hpp: drawings go through the same check, convert and copy steps as Add Drawing to Project.

#include "ProjectAddFlow.hpp"

#include "ProjectFiles.hpp"
#include "ProjectPoints.hpp"
#include "GoSurvey/IO/SurveyCsv.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <unordered_map>

namespace fs = std::filesystem;

namespace {

using File = NewProjectFile;
using Kind = NewProjectFile::Kind;
using State = NewProjectFile::State;
using Session = AppCommandState::ProjectSession;

constexpr std::uint32_t kScratchUid = 1;

std::string Counted(size_t n, const char* one, const char* many) {
  std::string digits = std::to_string(n);
  for (size_t at = digits.size(); at > 3;) digits.insert(at -= 3, ",");
  return digits + ' ' + (n == 1 ? one : many);
}

Kind KindOf(const fs::path& path) {
  std::string e = path.extension().u8string();
  std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  if (e == ".dwg") return Kind::Drawing;
  if (e == ".csv" || e == ".txt") return Kind::Points;
  if (e == ".pdf") return Kind::Pdf;
  if (e == ".gscloud") return Kind::Unsupported;  // the cache of a scan, not the scan
  return projfiles::RoleForFile(path) == projfiles::Role::PointCloud ? Kind::PointCloud : Kind::Unsupported;
}

/// A state holding one project and nothing else, for the add flow to work on: the user's open work is not touched.
std::unique_ptr<AppCommandState> ScratchState(gsproj::Project project, const ProjectSettings& settings) {
  auto st = std::make_unique<AppCommandState>();
  Session s;
  s.uid = kScratchUid;
  s.points = std::make_shared<projpts::Db>();
  s.points->projectId = project.id;
  s.project = std::move(project);
  s.settings = std::make_shared<ProjectSettings>(settings);
  st->openProjects.push_back(std::move(s));
  st->drawing.drawingSettings = settings.defaults;
  return st;
}

/// The file's points as the project will hold them: on the project's point layer, and numbered on from the
/// project's highest number when the file has no numbers of its own. A number the file uses again for another
/// point gets a free one, counted in \p renumbered.
std::vector<SurveyPoint> PointsFor(AppCommandState& st, const File& f, size_t* renumbered) {
  std::vector<SurveyPoint> points = f.points;
  const SurveyCsvLayout layout = SurveyCsvLayoutFromUiIndex(f.pointLayout);
  int next = 0;
  if (layout == SurveyCsvLayout::NEZ || layout == SurveyCsvLayout::ENZ)
    for (const projpts::Entry& e : st.openProjects[0].points->points)
      next = std::max(next, e.point.id);
  if (next > std::numeric_limits<int>::max() - static_cast<int>(points.size()))
    next = 0;
  const std::string layer = points.empty() ? std::string() : EnsureObjectLayer(st, ObjectLayerKind::SurveyPoint, {});
  int last = 0;
  for (SurveyPoint& p : points) {
    p.id += next;
    p.layer = layer;
    last = std::max(last, p.id);
  }
  for (const projpts::Entry& e : st.openProjects[0].points->points) last = std::max(last, e.point.id);
  std::unordered_map<int, const SurveyPoint*> first;
  *renumbered = 0;
  for (SurveyPoint& p : points) {
    const auto [at, fresh] = first.emplace(p.id, &p);
    if (fresh || projpts::SamePoint(*at->second, p) || last == std::numeric_limits<int>::max()) continue;
    p.id = ++last;
    ++*renumbered;
  }
  return points;
}

/// No point is ever lost to a number that is already taken: it gets the next free one.
std::map<int, projadd::Choice> RenumberAll(const projadd::Summary& summary) {
  std::map<int, projadd::Choice> choices;
  for (const projadd::Conflict& c : summary.conflicts)
    choices[c.id] = projadd::Choice::Renumber;
  return choices;
}

std::string FileName(const std::string& path) { return fs::u8path(path).filename().u8string(); }

void Note(File* f, State state, std::string note) {
  f->state = state;
  f->note = std::move(note);
}

/// "412 points", plus what will not come in unchanged.
void NotePoints(File* f, std::string lead, const projadd::Summary& s, size_t renumbered, int badRows) {
  std::string note = std::move(lead);
  if (s.total > 0)
    note += (note.empty() ? "" : ". ") + Counted(s.total, "point", "points");
  const auto add = [&](size_t n, const char* one, const char* many) {
    if (n == 0) return;
    note += "; " + Counted(n, one, many);
    f->state = State::Changed;
  };
  add(s.differing + renumbered, "number already used, so it gets a new one", "numbers already used, so they get new ones");
  add(s.duplicates, "repeated number left out", "repeated numbers left out");
  add(static_cast<size_t>(badRows), "row could not be read", "rows could not be read");
  f->note = std::move(note);
}

void CheckDrawing(AppCommandState& st, File* f) {
  AddDrawingPlan& plan = *f->drawing;
  if (!CheckAddDrawing(st, kScratchUid, &plan)) {
    Note(f, State::Blocked, "This drawing cannot be checked.");
    return;
  }
  const ProjectSettings& settings = *st.openProjects[0].settings;
  if (plan.Blocked() && !plan.CanConvert()) {
    std::string why = plan.conversion.zoneDiffers ? "Another coordinate system" : "Other units";
    if (!plan.blockers.empty()) {
      why += ", and it cannot be converted because it has ";
      for (size_t i = 0; i < plan.blockers.size(); ++i)
        why += (i ? ", " : "") + plan.blockers[i];
    } else if (!plan.conversion.error.empty()) {
      why += ", and it cannot be converted: " + plan.conversion.error;
    }
    Note(f, State::Blocked, why);
    return;
  }
  f->state = plan.Blocked() ? State::Changed : State::Ready;
  std::string lead;
  const bool takesZone = !settings.zoneCode.empty() && f->zoneCode.empty();
  if (plan.Blocked())
    lead = plan.conversion.zoneDiffers ? "Copy is converted to the project's coordinates" : "Copy is converted to the project's units";
  if (takesZone) {
    lead += lead.empty() ? "" : ". ";
    lead += "Has no coordinate system, so it takes the project's";
    f->state = State::Changed;
  }
  if (lead.empty())
    lead = settings.zoneCode.empty() ? "Ready" : "Matches the project's coordinates";
  NotePoints(f, std::move(lead), plan.summary, 0, 0);
}

std::string SizeText(std::uintmax_t bytes) {
  const double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
  char buf[48];
  if (mb >= 1024.0) std::snprintf(buf, sizeof(buf), "%.1f GB", mb / 1024.0);
  else if (mb >= 0.1) std::snprintf(buf, sizeof(buf), "%.1f MB", mb);
  else std::snprintf(buf, sizeof(buf), "%.0f KB", std::max(1.0, mb * 1024.0));
  return buf;
}

/// What a creation wrote, so a failed one can be taken back without touching anything that was there before.
class Rollback {
 public:
  explicit Rollback(const fs::path& folder) {
    std::error_code ec;
    for (fs::path dir = folder; !dir.empty() && !fs::exists(dir, ec); dir = dir.parent_path()) {
      m_NewFolders.push_back(dir);
      if (dir == dir.parent_path()) break;
    }
    for (const auto& kv : gsproj::StandardLayout())
      if (!fs::exists(folder / fs::u8path(kv.second), ec))
        m_NewFolders.insert(m_NewFolders.begin(), folder / fs::u8path(kv.second));
  }
  /// Call before \p file is written; one that exists already is the user's and stays.
  void Will(const fs::path& file) {
    std::error_code ec;
    if (!fs::exists(file, ec)) Wrote(file);
  }
  void Wrote(const fs::path& file) { m_Files.push_back(file); }
  void Undo() {
    std::error_code ec;
    for (const fs::path& file : m_Files) fs::remove(file, ec);
    for (const fs::path& dir : m_NewFolders) fs::remove(dir, ec);  // refuses a folder that is not empty
  }

 private:
  std::vector<fs::path> m_Files, m_NewFolders;
};

bool BringIn(AppCommandState& st, File* f, double now, Rollback* rollback, std::string* err, std::vector<std::string>& log) {
  Session& s = st.openProjects[0];
  const auto fail = [&](const std::string& why) {
    *err = FileName(f->path) + " could not be brought in: " + why;
    return false;
  };
  if (f->kind == Kind::Points) {
    size_t repeated = 0;
    const std::vector<SurveyPoint> points = PointsFor(st, *f, &repeated);
    const auto choices = RenumberAll(projadd::Analyze(*s.points, points));
    const projadd::Outcome done = projadd::Apply(s.points.get(), points, choices, FileName(f->path), now);
    log.push_back("New project - " + Counted(static_cast<size_t>(done.added + done.renumbered), "point", "points") + " from " + FileName(f->path) +
                  (done.renumbered + repeated ? ", " + std::to_string(done.renumbered + repeated) + " with a new number." : "."));
    return true;
  }
  if (f->kind == Kind::Drawing) {
    AddDrawingPlan& plan = *f->drawing;
    if (!CheckAddDrawing(st, kScratchUid, &plan))
      return fail("it cannot be checked.");
    if (plan.Blocked() && !ChooseAddConvert(st, &plan, log))
      return fail(log.empty() ? "it cannot be converted." : log.back());
    plan.choices = RenumberAll(plan.summary);
    AddDrawingResult result;
    // The copy's free name is chosen inside the commit, so note what the folder holds around it.
    const fs::path folder = s.project.Folder() / fs::u8path(s.project.layout.at("drawings"));
    std::vector<fs::path> before;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) before.push_back(it->path());
    const bool ok = CommitAddDrawing(st, plan, now, &result, log);
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
      if (std::find(before.begin(), before.end(), it->path()) == before.end()) rollback->Wrote(it->path());
    if (!ok)
      return fail(plan.error.empty() ? "the copy could not be written." : plan.error);
    projfiles::TrackFile(&s.project, fs::u8path(result.destPath));
    return true;
  }
  const auto role = f->kind == Kind::Pdf ? projfiles::Role::Pdf : projfiles::Role::PointCloud;
  projfiles::AttachPlan plan;
  std::string why;
  if (!projfiles::PlanAttach(s.project, fs::u8path(f->path), role, &plan, &why))
    return fail(why);
  if (!plan.alreadyInProject && !plan.reuseExisting) {
    rollback->Will(plan.dest);
    rollback->Will(fs::u8path(plan.dest.u8string() + ".gscloud"));
    if (!projfiles::CopyIn(plan, role, &why))
      return fail(why);
  }
  projfiles::TrackFile(&s.project, plan.dest);
  return true;
}

}  // namespace

void ReadNewProjectPoints(NewProjectFile* file) {
  file->error.clear();
  std::string err;
  if (!SurveyCsvReadPoints(file->path.c_str(), SurveyCsvLayoutFromUiIndex(file->pointLayout), file->pointHeader,
                           &file->points, &file->badRows, &err))
    file->error = "This file cannot be read: " + err + ".";
  else if (file->points.empty())
    file->error = "No points found with this column order. Columns must be separated by commas.";
}

NewProjectFile ReadNewProjectFile(const std::string& path, std::vector<std::string>& log) {
  NewProjectFile f;
  f.path = path;
  const fs::path file = fs::u8path(path);
  f.kind = KindOf(file);
  std::error_code ec;
  if (!fs::is_regular_file(file, ec)) {
    f.error = fs::is_directory(file, ec) ? "This is a folder. Add the files in it instead." : "This file was not found.";
    return f;
  }
  f.sizeBytes = fs::file_size(file, ec);
  if (f.kind == Kind::Unsupported) {
    f.error = "Only DWG drawings, CSV or TXT point files, PDFs and scans can be brought in.";
  } else if (f.kind == Kind::Points) {
    SurveyCsvLayout layout = SurveyCsvLayout::PENZD_PN;
    SurveyCsvGuessLayout(path.c_str(), &layout, &f.pointHeader);
    f.pointLayout = static_cast<int>(layout);  // the UI index and the enum are in the same order
    ReadNewProjectPoints(&f);
  } else if (f.kind == Kind::Drawing) {
    f.drawing = std::make_unique<AddDrawingPlan>();
    if (!LoadAddDrawing(path, f.drawing.get(), log)) {
      f.error = "This drawing could not be read.";
      f.drawing.reset();
    } else {
      const auto& d = f.drawing->drawing->drawing;
      f.zoneCode = d.drawingSettings.zoneCode;
      f.insUnits = d.drawingInsUnits;
      f.usSurveyFoot = d.drawingSettings.footDefinition == DrawingSettings::FootDefinition::UsSurvey;
    }
  } else {
    std::ifstream probe(file, std::ios::binary);
    if (!probe)
      f.error = "This file cannot be opened. It may be in use by another program.";
  }
  return f;
}

void CheckNewProjectFiles(const ProjectSettings& settings, std::vector<NewProjectFile>* files) {
  gsproj::Project project;
  project.layout = gsproj::StandardLayout();
  const auto st = ScratchState(std::move(project), settings);
  projpts::Db& db = *st->openProjects[0].points;
  for (File& f : *files) {
    f.state = State::Ready;
    f.note.clear();
    std::error_code ec;
    if (!f.error.empty()) {
      Note(&f, State::Blocked, f.error);
    } else if (!fs::is_regular_file(fs::u8path(f.path), ec)) {
      Note(&f, State::Blocked, "This file is no longer there.");
    } else if (f.kind == Kind::Drawing) {
      CheckDrawing(*st, &f);
      if (f.include && f.state != State::Blocked)
        projadd::Apply(&db, f.drawing->pointsWorld, RenumberAll(f.drawing->summary), FileName(f.path), 0.0);
    } else if (f.kind == Kind::Points) {
      size_t repeated = 0;
      const std::vector<SurveyPoint> points = PointsFor(*st, f, &repeated);
      const projadd::Summary summary = projadd::Analyze(db, points);
      NotePoints(&f, {}, summary, repeated, f.badRows);
      if (f.include)
        projadd::Apply(&db, points, RenumberAll(summary), FileName(f.path), 0.0);
    } else {
      f.note = SizeText(f.sizeBytes) + ", copied into the project";
    }
  }
}

bool CreateNewProject(const NewProjectRequest& request, std::vector<NewProjectFile>* files, double now,
                      const std::function<void(std::size_t)>& progress, std::string* projectFile, std::string* err,
                      std::vector<std::string>& log) {
  const fs::path parent = fs::u8path(request.parentFolder);
  if (*err = gsproj::CreateProblem(parent, request.name); !err->empty())
    return false;
  CheckNewProjectFiles(request.settings, files);  // they may have changed since the form last looked
  const fs::path folder = parent / fs::u8path(request.name);
  Rollback rollback(folder);
  gsproj::Project project;
  const std::string settingsJson = WriteProjectSettings(request.settingsJson, request.settings);
  for (const char* suffix : {"", ".tmp"}) {
    rollback.Will(folder / fs::u8path(request.name + gsproj::kExtension + suffix));
    rollback.Will(fs::u8path(projpts::DbPath(folder, "Points").u8string() + suffix));
  }
  bool ok = false;
  bool drawingsUsed = false;
  try {
    ok = gsproj::Create(parent, request.name, &project, err, request.details, settingsJson);
    if (ok) {
      const auto st = ScratchState(std::move(project), request.settings);
      for (std::size_t i = 0; ok && i < files->size(); ++i) {
        File& f = (*files)[i];
        if (!f.include) continue;
        if (progress) progress(i);
        if (f.state == State::Blocked || !f.error.empty()) {
          *err = FileName(f.path) + " cannot be brought in: " + f.note;
          ok = false;
          break;
        }
        drawingsUsed = drawingsUsed || f.kind == Kind::Drawing;
        ok = BringIn(*st, &f, now, &rollback, err, log);
      }
      Session& s = st->openProjects[0];
      if (ok && !FlushProjectPointDb(s, log)) {
        *err = "The project's survey points could not be saved.";
        ok = false;
      }
      if (ok) ok = gsproj::Save(s.project, err);
      if (ok) *projectFile = s.project.file.u8string();
    }
  } catch (const std::exception& error) {
    *err = std::string("The project could not be written: ") + error.what();
    ok = false;
  }
  if (!ok) {
    rollback.Undo();
    log.push_back("New project - nothing was created: " + *err);
    // Converting and copying rearranges a loaded drawing, so load it again for the next try.
    if (drawingsUsed)
      for (File& f : *files)
        if (f.kind == Kind::Drawing && f.drawing) {
          const bool include = f.include;
          f = ReadNewProjectFile(f.path, log);
          f.include = include;
        }
    CheckNewProjectFiles(request.settings, files);
  }
  return ok;
}

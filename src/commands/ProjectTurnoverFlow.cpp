// Making a turnover (#1931, #1883), declared in ProjectFiles.hpp. Sheets are plotted from a private copy of each
// saved drawing, so the user's open work is never touched.

#include "ProjectFiles.hpp"

#include "CadLinetype.hpp"
#include "GoSurvey/Document/cadblock.hpp"
#include "GoSurvey/IO/PdfPlot.hpp"
#include "GoSurvey/IO/SurveyCsv.hpp"
#include "GoSurvey/Survey/CoordinateSystems.hpp"
#include "ProjectAddFlow.hpp"
#include "ProjectPoints.hpp"
#include "ProjectSettings.hpp"
#include "ProjectText.hpp"
#include "annotation/CadLineLabels.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <set>
#include <thread>

namespace fs = std::filesystem;

namespace {

using Row = TurnoverRow;
using Kind = TurnoverRow::Kind;
using Session = AppCommandState::ProjectSession;
using projtext::Counted;
using projtext::FileName;

const Session* FindSession(const AppCommandState& st, std::uint32_t uid) {
  for (const Session& s : st.openProjects)
    if (s.uid == uid)
      return &s;
  return nullptr;
}

std::string Lower(std::string text) {
  for (char& c : text)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return text;
}

/// Where the project keeps its shared points, as a path in the project.
std::string PointsPath(const gsproj::Project& p) {
  const auto at = p.layout.find("points");
  return projpts::DbPath({}, at != p.layout.end() ? at->second : std::string("Points")).generic_u8string();
}

bool HasContent(const PaperLayout& sheet) {
  return !sheet.viewports.empty() || !sheet.paperLines.empty() || !sheet.paperTexts.empty() || !sheet.paperCircles.empty() ||
         !sheet.paperArcs.empty() || !sheet.paperEllipses.empty() || !sheet.paperPolyVerts.empty() ||
         !sheet.paperFilledRegions.empty() || !sheet.paperBlockRefs.empty() || !sheet.paperMultileaders.empty() ||
         !sheet.paperTables.empty() || !sheet.paperSplines.empty() || !sheet.paperPoints.empty() ||
         !sheet.paperImages.empty();
}

/// What the editor does to a drawing between opening it and first showing it, done here at once: ids, surfaces
/// built from their sources, and line labels.
void FinishOpening(AppCommandState& d, std::vector<std::string>& log) {
  EnsureEntityIds(d);
  // A volume surface waits for its parents, so go on until a pass starts nothing and changes nothing.
  for (int idle = 0; idle < 20;) {
    const auto before = d.cadGpuRevision;
    TickSurfaceRebuilds(d, log);
    if (!d.surfaceRebuildAsync.empty()) {
      idle = 0;
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    } else {
      idle = d.cadGpuRevision == before ? 20 : idle + 1;
    }
  }
  RefreshLineLabels(d);
}

/// Linetypes are looked up in one place for the whole program: \p plotted's while this lives, then \p shown's again.
class LinetypesOf {
 public:
  LinetypesOf(const AppCommandState& plotted, const AppCommandState& shown) : m_Shown(shown) {
    CadLinetypeUseDrawing(plotted.drawing.linetypes);
  }
  ~LinetypesOf() { CadLinetypeUseDrawing(m_Shown.drawing.linetypes); }
  LinetypesOf(const LinetypesOf&) = delete;
  LinetypesOf& operator=(const LinetypesOf&) = delete;

 private:
  const AppCommandState& m_Shown;
};

/// The saved drawing as it looks in the project, opened apart from the user's work: the shared points it
/// shows, the project's settings and its attached files are all in place. Null when it cannot be read.
std::unique_ptr<AppCommandState> OpenApart(const AppCommandState& st, const Session& session, const std::string& file,
                                           std::vector<std::string>& log) {
  AddDrawingPlan plan;
  if (!LoadAddDrawing(file, &plan, log))
    return nullptr;
  std::unique_ptr<AppCommandState> d = std::move(plan.drawing);
  d->measureAnnotationText = st.measureAnnotationText;
  d->measureMtextHeight = st.measureMtextHeight;
  d->measureDrawnText = st.measureDrawnText;
  d->hatchPatternLibrary = st.hatchPatternLibrary;
  d->hatchPatternLibrarySig = st.hatchPatternLibrarySig;
  Session mine = session;
  mine.readOnly = true;
  if (session.points) mine.points = std::make_shared<projpts::Db>(*session.points);
  if (session.settings) mine.settings = std::make_shared<ProjectSettings>(*session.settings);
  d->openProjects.assign(1, std::move(mine));
  d->drawingTabs.resize(2);
  d->documents.resize(2);
  d->drawingTabs[1].projectUid = session.uid;
  d->drawingTabs[1].pointsMode = AppCommandState::DrawingTab::PointsMode::Unattached;
  d->activeDrawingIdx = d->prevDrawingIdx = 1;
  d->activeDocFilePath = file;
  ApplyProjectFilesOnOpen(*d, session.uid, file, log, !d->drawing.pdfAttachments.empty());
  d->openProjects[0].readOnly = false;  // a read-only project keeps the surfaces it was saved with; this only reads
  RefreshProjectSurfaceReferences(*d, session.uid, log);
  d->openProjects[0].readOnly = true;
  EnforceProjectSettings(*d, log);
  SyncProjectPoints(*d, log, 0.0);
  FinishOpening(*d, log);
  return d;
}

/// True when the drawing shows the project's shared points, not points of its own.
bool IsSharingPoints(const AppCommandState& d) {
  return d.drawingTabs[1].pointsMode == AppCommandState::DrawingTab::PointsMode::Shared && !d.drawing.surveyPoints.empty();
}

/// The folder sheets and the point file are made in before they go into the package.
class WorkFolder {
 public:
  WorkFolder() {
    std::error_code ec;
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    for (int n = 0; n < 100; ++n) {
      const fs::path folder = fs::temp_directory_path(ec) / ("GoSurvey-turnover-" + std::to_string(stamp + n));
      if (!ec && fs::create_directory(folder, ec) && !ec) {
        m_Folder = folder;
        return;
      }
    }
  }
  ~WorkFolder() {
    std::error_code ec;
    if (!m_Folder.empty()) fs::remove_all(m_Folder, ec);
  }
  WorkFolder(const WorkFolder&) = delete;
  WorkFolder& operator=(const WorkFolder&) = delete;
  bool Ok() const { return !m_Folder.empty(); }
  fs::path Next(const char* extension) { return m_Folder / (std::to_string(++m_Count) + extension); }

 private:
  fs::path m_Folder;
  int m_Count = 0;
};

/// Names in the package: no two alike, whatever the case.
class Names {
 public:
  std::string Free(const std::string& folder, const std::string& fileName) {
    const fs::path file = fs::u8path(fileName);
    const std::string stem = file.stem().u8string(), extension = file.extension().u8string();
    std::string name = folder + fileName;
    for (int n = 2; !m_Used.insert(Lower(name)).second; ++n)
      name = folder + stem + " (" + std::to_string(n) + ")" + extension;
    return name;
  }

 private:
  std::set<std::string> m_Used;
};

std::string Joined(const std::vector<std::string>& parts) {
  std::string text;
  for (const std::string& part : parts) text += (text.empty() ? "" : ", ") + part;
  return text;
}

std::string ZoneText(const std::string& code) {
  const auto zone = geo::FindCoordinateSystem(code);
  return zone && !zone->description.empty() ? zone->description + " (" + code + ")" : code;
}

/// What the page says about coordinates: the project's system, or the one its drawings agree on when the
/// project fixes none, and a note for each drawing that is something else.
std::string CoordinateSystem(const std::string& projectZone, const TurnoverRequest& request, std::vector<std::string>* notes) {
  std::vector<const Row*> drawings;
  for (const Row& row : request.rows)
    if (row.kind == Kind::Sheets && std::any_of(request.rows.begin(), request.rows.end(), [&](const Row& other) {
          return (other.kind == Kind::Sheets || other.kind == Kind::Drawing) && other.path == row.path && other.Included();
        }))
      drawings.push_back(&row);
  std::string zone = projectZone;
  bool mixed = false;
  if (zone.empty() && !drawings.empty()) {
    zone = drawings.front()->zoneCode;
    mixed = std::any_of(drawings.begin(), drawings.end(), [&](const Row* row) { return row->zoneCode != zone; });
    if (mixed) zone.clear();
  }
  for (const Row* row : drawings) {
    if (row->zoneCode != zone && (mixed || !row->zoneCode.empty()))
      notes->push_back(row->name + ".dwg is saved " + (row->zoneCode.empty() ? "without a coordinate system." : "in " + ZoneText(row->zoneCode) + "."));
    if (row->localToGrid)
      notes->push_back(row->name + ".dwg is drawn in local (ground) coordinates. The conversion to grid is saved in the drawing.");
  }
  return mixed ? "Not the same in every drawing, see the notes" : zone.empty() ? "Not stated" : ZoneText(zone);
}

/// The page that tells the recipient what they have.
contentspdf::Contents ContentsPage(const Session& session, const TurnoverRequest& request,
                                   const std::vector<projturn::DeliveryFile>& files, std::size_t pointCount) {
  const gsproj::Project& p = session.project;
  contentspdf::Contents page;
  page.kind = "Turnover package";
  page.date = request.dateText;
  page.title = p.name;
  page.subtitle = "Prepared for " + request.recipient + (request.preparedBy.empty() ? "" : " by " + request.preparedBy);
  page.logo = request.logo;
  const auto fact = [&](const char* label, const std::string& value) {
    if (!value.empty()) page.facts.emplace_back(label, value);
  };
  fact("Job number", p.details.jobNumber);
  if (Lower(p.details.client) != Lower(request.recipient)) fact("Client", p.details.client);
  fact("Location", p.details.location);
  const ProjectSettings settings = session.settings ? *session.settings : ProjectSettings{};
  fact("Coordinate system", CoordinateSystem(settings.zoneCode, request, &page.notes));
  const bool usFoot = settings.defaults.footDefinition == DrawingSettings::FootDefinition::UsSurvey;
  std::string units = settings.insUnits <= 0 ? std::string("Not stated")
                      : settings.insUnits == 2 && settings.hasDefaults ? std::string(usFoot ? "US survey feet" : "International feet")
                                                                       : CadDrawingInsUnitsName(settings.insUnits);
  if (!units.empty()) units[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(units[0])));
  fact("Units", units);

  struct Group {
    const char* kind;
    const char* title;
  };
  bool drawings = false, pointFile = false;
  std::uintmax_t total = 0;
  for (const Group& group : {Group{"sheets", "Sheets"}, Group{"drawing", "Drawings"}, Group{"points", "Survey points"},
                             Group{"file", "Other files"}}) {
    contentspdf::Contents::Group list{group.title, {}};
    for (const projturn::DeliveryFile& f : files) {
      if (f.content.kind != group.kind)
        continue;
      std::string about;
      if (f.content.kind == "sheets")
        about = Counted(f.content.sheets.size(), "sheet: ", "sheets: ") + Joined(f.content.sheets);
      else if (f.content.kind == "drawing")
        about = "AutoCAD drawing";
      else if (f.content.kind == "points")
        about = Counted(pointCount, "point", "points") + ". Columns: " +
                kPointOrders[static_cast<std::size_t>(std::clamp(request.pointLayout, 0, 3))].columns;
      std::error_code ec;
      const std::uintmax_t bytes = fs::file_size(f.file, ec);
      if (!ec) total += bytes;
      list.files.push_back({FileName(f.content.name), about, ec ? std::string() : projtext::FileSize(bytes)});
      drawings = drawings || f.content.kind == "drawing";
      pointFile = pointFile || f.content.kind == "points";
    }
    if (!list.files.empty()) page.groups.push_back(std::move(list));
  }
  fact("Package", Counted(files.size(), "file", "files") + ", " + projtext::FileSize(total));
  if (drawings && pointCount > 0)
    page.notes.push_back(pointFile ? "The project's survey points are in the point file."
                                   : "The project's survey points are not part of this package.");
  return page;
}

const char* ContentKind(Kind kind) {
  switch (kind) {
    case Kind::Sheets: return "sheets";
    case Kind::Drawing: return "drawing";
    case Kind::Points: return "points";
    default: return "file";
  }
}

}  // namespace

bool TurnoverRow::Included() const {
  return include && problem.empty() &&
         (kind != Kind::Sheets || std::any_of(sheetOn.begin(), sheetOn.end(), [](char on) { return on != 0; }));
}

std::vector<TurnoverRow> ListTurnover(const AppCommandState& st, std::uint32_t projectUid) {
  std::vector<Row> sheets, drawings, points, files;
  const Session* session = FindSession(st, projectUid);
  if (session == nullptr)
    return {};
  const gsproj::Project& p = session->project;
  for (const gsproj::TrackedItem& item : p.items) {
    if (projturn::IsRecordPath(p, item.path))
      continue;
    Row row;
    row.path = item.path;
    row.itemKind = item.kind;
    row.name = FileName(item.path);
    row.absolute = projfiles::ResolveItem(p, item);
    std::error_code ec;
    const fs::path file = fs::u8path(row.absolute);
    if (row.absolute.empty())
      row.problem = "Needs a newer GoSurvey.";
    else if (!fs::is_regular_file(file, ec))
      row.problem = "This file is missing.";
    else
      row.sizeBytes = fs::file_size(file, ec);
    if (Lower(file.extension().u8string()) != ".dwg") {
      files.push_back(std::move(row));
      continue;
    }
    for (const gsproj::TrackedItem& other : p.items)
      if (std::find(other.associations.begin(), other.associations.end(), item.path) != other.associations.end())
        row.uses.push_back(other.path);
    row.kind = Kind::Drawing;
    row.name = fs::u8path(item.path).stem().u8string();
    drawings.push_back(row);
    row.kind = Kind::Sheets;
    row.uses.clear();
    row.read = !row.problem.empty();
    sheets.push_back(std::move(row));
  }
  Row shared;
  shared.kind = Kind::Points;
  shared.path = PointsPath(p);
  shared.itemKind = gsproj::kKindInProject;
  shared.name = "Survey points";
  if (!session->points) {
    shared.problem = "The shared points could not be read.";
    points.push_back(std::move(shared));
  } else if (!session->points->points.empty()) {
    shared.points = session->points->points.size();
    points.push_back(std::move(shared));
  }
  const auto byName = [](const Row& a, const Row& b) { return Lower(a.name) < Lower(b.name); };
  std::vector<Row> rows;
  for (std::vector<Row>* group : {&sheets, &drawings, &points, &files}) {
    std::stable_sort(group->begin(), group->end(), byName);
    std::move(group->begin(), group->end(), std::back_inserter(rows));
  }
  return rows;
}

TurnoverRow ExtraTurnoverRow(const std::string& path) {
  Row row;
  row.kind = Kind::Extra;
  row.path = row.absolute = path;
  row.name = FileName(path);
  row.include = true;
  std::error_code ec;
  const fs::path file = fs::u8path(path);
  if (!fs::is_regular_file(file, ec))
    row.problem = fs::is_directory(file, ec) ? "This is a folder. Add the files in it instead." : "This file is missing.";
  else
    row.sizeBytes = fs::file_size(file, ec);
  return row;
}

void ReadTurnoverSheets(const AppCommandState& st, std::uint32_t projectUid, TurnoverRow* row, std::vector<std::string>& log) {
  row->read = true;
  row->sheets.clear();
  row->sheetOn.clear();
  row->note.clear();
  row->problem.clear();
  const Session* session = FindSession(st, projectUid);
  if (session == nullptr)
    return;
  AddDrawingPlan plan;
  if (!LoadAddDrawing(row->absolute, &plan, log)) {
    row->problem = "This drawing could not be read.";
    return;
  }
  const auto& d = plan.drawing->drawing;
  row->zoneCode = d.drawingSettings.zoneCode;
  row->localToGrid = d.drawingSettings.transform.apply;
  bool images = !d.pdfAttachments.empty() || !d.cadRasterImages.empty();
  for (const gsproj::TrackedItem& item : session->project.items)  // underlays an older drawing keeps in the project file
    images = images || (item.placementsJson != "[]" &&
                        std::find(item.associations.begin(), item.associations.end(), row->path) != item.associations.end());
  for (const PaperLayout& sheet : d.paperLayouts)
    if (HasContent(sheet)) {
      row->sheets.push_back(sheet.name);
      images = images || !sheet.paperImages.empty();
    }
  row->sheetOn.assign(row->sheets.size(), 1);
  if (row->sheets.empty())
    row->problem = "This drawing has no sheets.";
  else if (images)
    row->note = "Its images and PDF underlays are not plotted.";
}

std::string TurnoverNameLike(const std::string& earlier, const TurnoverNaming& from, const TurnoverNaming& to) {
  std::string name = earlier;
  const auto digit = [&](std::size_t at) { return at < name.size() && std::isdigit(static_cast<unsigned char>(name[at])) != 0; };
  if (const std::size_t open = name.rfind(" ("); open != std::string::npos && name.back() == ')' && digit(open + 2) &&
                                                 name.find_first_not_of("0123456789", open + 2) == name.size() - 1)
    name.erase(open);
  // Marked first and filled in after, so a job number is not found inside a date or a new name.
  const auto mark = [&](const std::string& text, char with) {
    const std::size_t at = text.empty() ? std::string::npos : name.find(text);
    if (at != std::string::npos) name.replace(at, text.size(), 1, with);
    return at != std::string::npos;
  };
  for (std::size_t at = 0; at + 10 <= name.size(); ++at) {
    bool date = true;
    for (std::size_t i = 0; i < 10; ++i) date = date && (i == 4 || i == 7 ? name[at + i] == '-' : digit(at + i));
    if (date) {
      name.replace(at, 10, 1, '\x03');
      break;
    }
  }
  const bool project = mark(from.project, '\x01'), job = mark(from.job, '\x02');
  if (!project && !job)
    return {};
  std::string out;
  for (const char c : name) out += c == '\x01' ? to.project : c == '\x02' ? to.job : c == '\x03' ? to.date : std::string(1, c);
  const std::size_t first = out.find_first_not_of(' '), last = out.find_last_not_of(' ');
  return first == std::string::npos ? std::string() : out.substr(first, last - first + 1);
}

bool CreateTurnover(AppCommandState& st, std::uint32_t projectUid, const TurnoverRequest& request,
                    const std::function<void(const std::string&)>& progress, projturn::Record* out, std::string* err,
                    std::vector<std::string>& log) {
  const auto fail = [&](const std::string& why) {
    *err = why;
    log.push_back("Turnover - nothing was created: " + why);
    return false;
  };
  Session* session = nullptr;
  for (Session& s : st.openProjects)
    if (s.uid == projectUid) session = &s;
  if (session == nullptr || session->readOnly)
    return fail("The project is read-only.");
  const gsproj::Project& p = session->project;
  if (const std::string problem = projturn::PackageNameProblem(p, request.packageName); !problem.empty())
    return fail(problem);
  if (request.recipient.find_first_not_of(" \t\r\n") == std::string::npos)
    return fail("A turnover needs a recipient.");
  if (std::none_of(request.rows.begin(), request.rows.end(), [](const Row& row) { return row.Included(); }))
    return fail("Choose at least one file to hand over.");
  // Saves edits the user has already made, as autosave does moments later; it stays saved if the package fails.
  if (!FlushProjectPointDb(*session, log))
    return fail("The project's survey points could not be saved first.");

  projturn::Delivery delivery;
  delivery.recipient = request.recipient;
  delivery.preset = request.preset;
  delivery.packageName = request.packageName;
  delivery.nowUnix = request.nowUnix;
  WorkFolder work;
  if (!work.Ok())
    return fail("The temporary folder cannot be written to.");
  Names names;
  names.Free({}, "Contents.pdf");
  // The shared points as the sheets show them, so the turnover is no longer current once a point changes.
  const projturn::Entry sharedPoints = projturn::Fingerprint(p, PointsPath(p), gsproj::kKindInProject);
  const std::size_t pointCount = session->points ? session->points->points.size() : 0;
  try {
    for (const Row& row : request.rows) {
      if (!row.Included())
        continue;
      if (progress) progress(row.name);
      projturn::DeliveryFile f;
      f.content.kind = ContentKind(row.kind);
      f.file = fs::u8path(row.absolute);
      if (row.kind != Kind::Extra) {
        f.content.from = row.path;
        f.source = projturn::Fingerprint(p, row.path, row.itemKind);
        if (f.source.missing)
          return fail(row.name + " could not be read.");
      }
      if (row.kind == Kind::Sheets) {
        f.content.name = names.Free("Sheets/", row.name + ".pdf");
        f.file = work.Next(".pdf");
        const auto drawing = OpenApart(st, *session, row.absolute, log);
        if (!drawing)
          return fail(row.name + " could not be read.");
        if (IsSharingPoints(*drawing) && !sharedPoints.missing)
          f.shows.push_back(sharedPoints);
        for (const CadSurface& surface : drawing->drawing.cadSurfaces)
          if (surface.dataShortcutReadOnly && gsproj::IsSafeRelativePath(surface.dataShortcutDrawing))
            if (projturn::Entry from = projturn::Fingerprint(p, surface.dataShortcutDrawing, gsproj::kKindInProject); !from.missing)
              f.shows.push_back(std::move(from));
        std::vector<int> layouts;
        const auto& sheets = drawing->drawing.paperLayouts;
        for (std::size_t i = 0; i < row.sheets.size(); ++i) {
          if (!row.sheetOn[i])
            continue;
          const auto at = std::find_if(sheets.begin(), sheets.end(), [&](const PaperLayout& s) { return s.name == row.sheets[i]; });
          if (at == sheets.end())
            return fail("Sheet " + row.sheets[i] + " is no longer in " + row.name + ".");
          layouts.push_back(static_cast<int>(at - sheets.begin()));
          f.content.sheets.push_back(row.sheets[i]);
        }
        std::vector<std::string> plotLog;
        const LinetypesOf linetypes(*drawing, st);
        const bool plotted = PlotLayoutsToPdf(*drawing, layouts, f.file.u8string().c_str(), plotLog);
        const std::string last = plotLog.empty() ? std::string() : plotLog.back();
        log.insert(log.end(), plotLog.begin(), plotLog.end());
        if (!plotted)
          return fail("The sheets of " + row.name + " could not be plotted. " + last);
      } else if (row.kind == Kind::Points) {
        f.content.pointLayout = request.pointLayout;
        f.content.name = names.Free("Points/", request.packageName + " points.csv");
        f.file = work.Next(".csv");
        if (!SurveyCsvWritePoints(f.file.u8string().c_str(), SurveyCsvLayoutFromUiIndex(request.pointLayout), true,
                                  projpts::View(*session->points), err))
          return fail("The survey points could not be written: " + *err);
      } else {
        f.content.name = names.Free(row.kind == Kind::Drawing ? "Drawings/" : "Files/", FileName(row.absolute));
      }
      delivery.files.push_back(std::move(f));
    }
    if (!delivery.files.empty()) {
      projturn::DeliveryFile contents;
      contents.content.name = "Contents.pdf";
      contents.content.kind = "contents";
      contents.file = work.Next(".pdf");
      if (!contentspdf::Write(contents.file.u8string(), ContentsPage(*session, request, delivery.files, pointCount), *err))
        return fail("The contents list could not be written: " + *err);
      delivery.files.insert(delivery.files.begin(), std::move(contents));
    }
    projturn::Record record;
    if (!projturn::Deliver(&session->project, delivery,
                           [&](std::size_t i) { if (progress) progress(delivery.files[i].content.name); }, &record, err))
      return fail(*err);
    log.push_back("Turnover - " + Counted(record.contents.size(), "file", "files") + " for " + record.recipient + " in " +
                  record.package + ".");
    if (out) *out = std::move(record);
  } catch (const std::exception& error) {
    return fail(std::string("The package could not be made: ") + error.what());
  }
  return true;
}

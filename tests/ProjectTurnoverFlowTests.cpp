// Making a turnover from a real project (#1931, #1883): the package holds every file it says, with the points and
// drawings as the project has them.

#include "CadCommands.hpp"
#include "CadLinetype.hpp"
#include "GoSurvey/IO/ContentsPagePdf.hpp"
#include "GoSurvey/IO/PdfPlot.hpp"
#include "GoSurvey/IO/SurveyCsv.hpp"
#include "commands/ProjectAddFlow.hpp"
#include "commands/ProjectPoints.hpp"
#include "commands/ProjectFiles.hpp"
#include "commands/CadSurfaceEdit.hpp"
#include "io/src/DwgIo.hpp"
#include "io/src/Project.hpp"
#include "io/src/ProjectPack.hpp"

#include <catch2/catch_test_macros.hpp>
#include <fpdf_text.h>
#include <fpdfview.h>
#include <miniz.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace fs = std::filesystem;
using Kind = TurnoverRow::Kind;

namespace {

struct TempDir {
  fs::path path = fs::temp_directory_path() / "gs-turnover-flow";
  TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
    fs::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
};

std::string ReadBytes(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

std::string Unzip(const fs::path& zip, const std::string& name) {
  const std::string bytes = ReadBytes(zip);
  mz_zip_archive z{};
  if (!mz_zip_reader_init_mem(&z, bytes.data(), bytes.size(), 0)) return {};
  std::size_t size = 0;
  void* data = mz_zip_reader_extract_file_to_heap(&z, name.c_str(), &size, 0);
  std::string text = data ? std::string(static_cast<const char*>(data), size) : std::string();
  mz_free(data);
  mz_zip_reader_end(&z);
  return text;
}

/// All the text in a PDF, page by page, without spaces or line ends so a wrapped line still matches.
std::vector<std::u16string> PdfPages(const fs::path& file) {
  std::vector<std::u16string> pages;
  const std::string bytes = ReadBytes(file);
  FPDF_InitLibrary();
  FPDF_DOCUMENT doc = FPDF_LoadMemDocument(bytes.data(), static_cast<int>(bytes.size()), nullptr);
  if (!doc) return pages;
  for (int i = 0; i < FPDF_GetPageCount(doc); ++i) {
    FPDF_PAGE page = FPDF_LoadPage(doc, i);
    FPDF_TEXTPAGE text = FPDFText_LoadPage(page);
    std::u16string all;
    for (int at = 0; at < FPDFText_CountChars(text); ++at)
      if (const unsigned c = FPDFText_GetUnicode(text, at); c > 32) all += static_cast<char16_t>(c);
    pages.push_back(all);
    FPDFText_ClosePage(text);
    FPDF_ClosePage(page);
  }
  FPDF_CloseDocument(doc);
  return pages;
}

/// An open project with one drawing (two sheets, one empty layout) and two points.
void OpenProject(AppCommandState& st, const fs::path& parent) {
  std::vector<std::string> log;
  const std::string dwg = (parent / "Plat.dwg").u8string();
  {
    AppCommandState d;
    d.drawing.drawingInsUnits = 2;
    for (const char* name : {"P-1", "P-2", "Empty"}) {
      PaperLayout sheet;
      sheet.name = name;
      if (sheet.name != "Empty") {
        sheet.paperLines = {1, 1, 0, 5, 5, 0};
        sheet.paperLineAttrs.resize(1);
      }
      d.drawing.paperLayouts.push_back(sheet);
    }
    REQUIRE(SaveDrawingDocument(d, dwg.c_str(), log));
  }
  std::ofstream(parent / "field.csv") << "1,2000.125,3000.5,10.25,\"IP, found\"\n7,2001,3001,11,EP\n";
  std::vector<NewProjectFile> files;
  files.push_back(ReadNewProjectFile(dwg, log));
  files.push_back(ReadNewProjectFile((parent / "field.csv").u8string(), log));
  NewProjectRequest request;
  request.parentFolder = parent.u8string();
  request.name = "Miller";
  request.settings.insUnits = 2;
  std::string file, err;
  REQUIRE(CreateNewProject(request, &files, 0.0, {}, &file, &err, log));
  AppCommandState::ProjectSession session;
  session.uid = 1;
  REQUIRE(gsproj::Load(fs::u8path(file), &session.project, &err));
  session.settings = std::make_shared<ProjectSettings>(request.settings);
  OpenProjectPointDb(session, log);
  st.openProjects.push_back(std::move(session));
}

}  // namespace

TEST_CASE("[issue1931] a turnover holds the sheets, drawing, points and contents list", "[issue1931]") {
  TempDir tmp;
  AppCommandState st;
  OpenProject(st, tmp.path);
  std::vector<std::string> log;
  TurnoverRequest request;
  request.recipient = "Acme";
  request.packageName = "Miller 1";
  request.nowUnix = 1791201600;
  request.rows = ListTurnover(st, 1);
  REQUIRE(request.rows.size() == 3);
  CHECK(request.rows[0].kind == Kind::Sheets);
  ReadTurnoverSheets(st, 1, &request.rows[0], log);
  REQUIRE(request.rows[0].sheets == std::vector<std::string>{"P-1", "P-2"});  // the empty layout is not a sheet
  request.rows[0].sheetOn = {0, 1};
  for (TurnoverRow& row : request.rows) row.include = true;
  std::ofstream(tmp.path / "Closure.txt") << "closes flat";
  request.rows.push_back(ExtraTurnoverRow((tmp.path / "Closure.txt").u8string()));

  projturn::Record rec;
  std::string err;
  const std::string drawingBefore = ReadBytes(fs::u8path(request.rows[1].absolute));
  const bool made = CreateTurnover(st, 1, request, {}, &rec, &err, log);
  INFO(err);
  REQUIRE(made);
  const fs::path zip = st.openProjects[0].project.Folder() / fs::u8path(rec.package);
  std::vector<std::string> names;
  for (const auto& c : rec.contents) names.push_back(c.name);
  CHECK(names == std::vector<std::string>{"Contents.pdf", "Sheets/Plat.pdf", "Drawings/Plat.dwg",
                                          "Points/Miller 1 points.csv", "Files/Closure.txt"});
  CHECK(Unzip(zip, "Drawings/Plat.dwg") == drawingBefore);
  CHECK(ReadBytes(fs::u8path(request.rows[1].absolute)) == drawingBefore);
  CHECK(Unzip(zip, "Files/Closure.txt") == "closes flat");
  CHECK(Unzip(zip, "Sheets/Plat.pdf").rfind("%PDF", 0) == 0);
  const fs::path contents = tmp.path / "Contents.pdf";
  std::ofstream(contents, std::ios::binary) << Unzip(zip, "Contents.pdf");
  std::u16string listed;
  for (const auto& page : PdfPages(contents)) listed += page;
  for (const char16_t* name : {u"Plat.pdf", u"Plat.dwg", u"Miller1points.csv", u"Closure.txt"})
    CHECK(listed.find(name) != std::u16string::npos);
  CHECK(rec.contents[1].sheets == std::vector<std::string>{"P-2"});

  // Every point comes back from the package exactly as the project has it.
  const fs::path csv = tmp.path / "back.csv";
  std::ofstream(csv, std::ios::binary) << Unzip(zip, "Points/Miller 1 points.csv");
  std::vector<SurveyPoint> points;
  int bad = 0;
  REQUIRE(SurveyCsvReadPoints(csv.u8string().c_str(), SurveyCsvLayout::PENZD_PN, true, &points, &bad, &err));
  CHECK(bad == 0);
  REQUIRE(points.size() == 2);
  CHECK(points[0].id == 1);
  CHECK(points[0].northing == 2000.125);
  CHECK(points[0].easting == 3000.5);
  CHECK(points[0].elevation == 10.25);
  CHECK(points[0].description == "IP, found");
  CHECK(points[1].id == 7);

  // Current until something it was made from changes. Sheets count through their drawing, points through the project's.
  const gsproj::Project& project = st.openProjects[0].project;
  CHECK(projturn::CompareWithDisk(project, rec, nullptr).Current());
  st.openProjects[0].points->points[0].point.elevation = 10.5;
  st.openProjects[0].points->dirty = true;
  REQUIRE(FlushProjectPointDb(st.openProjects[0], log));
  CHECK(projturn::CompareWithDisk(project, rec, nullptr).changed == std::vector<std::string>{"Points/survey-points.gspdb"});
}

TEST_CASE("[issue1931] a turnover is refused, whole, when a chosen file is gone or the project is read-only", "[issue1931]") {
  TempDir tmp;
  AppCommandState st;
  OpenProject(st, tmp.path);
  std::vector<std::string> log;
  TurnoverRequest request;
  request.recipient = "Acme";
  request.packageName = "Miller 1";
  request.rows = ListTurnover(st, 1);
  for (TurnoverRow& row : request.rows) row.include = row.kind != Kind::Sheets;
  projturn::Record rec;
  std::string err;
  st.openProjects[0].readOnly = true;
  CHECK_FALSE(CreateTurnover(st, 1, request, {}, &rec, &err, log));
  st.openProjects[0].readOnly = false;
  fs::remove(fs::u8path(request.rows[1].absolute));
  CHECK_FALSE(CreateTurnover(st, 1, request, {}, &rec, &err, log));
  CHECK(fs::is_empty(st.openProjects[0].project.Folder() / "Turnovers"));
  CHECK(ListTurnover(st, 1)[1].problem == "This file is missing.");
}

TEST_CASE("[issue1931] a turnover's sheets are the sheets Plot makes of that drawing", "[issue1931]") {
  TempDir tmp;
  AppCommandState st;
  OpenProject(st, tmp.path);
  std::vector<std::string> log;
  const std::string dwg = ListTurnover(st, 1)[1].absolute;
  {
    AppCommandState d;
    REQUIRE(OpenDrawingDocument(d, dwg.c_str(), log));
    d.drawing.linetypes.push_back({"SHORTS", "", {0.1, -0.05}, {}});
    PaperLayout& sheet = d.drawing.paperLayouts[0];
    sheet.paperLineAttrs[0].linetype = "SHORTS";
    CadFilledRegion hatch;
    hatch.vertsXyz = {6, 6, 0, 8, 6, 0, 8, 8, 0, 6, 8, 0};
    hatch.loopStart = {0};
    hatch.patternName = "ANSI31";
    sheet.paperFilledRegions.push_back(hatch);
    sheet.paperFilledRegionAttrs.resize(1);
    Viewport view;
    view.modelCenterX = view.modelCenterY = 50;
    sheet.viewports.push_back(view);
    CadSurface surface;
    surface.name = "Ground";
    for (int x = 0; x <= 100; x += 20)
      for (int y = 0; y <= 100; y += 20)
        surface.addedPointXyz.insert(surface.addedPointXyz.end(), {double(x), double(y), 0.1 * x + 0.05 * y});
    d.drawing.cadSurfaces.push_back(surface);
    d.drawing.cadSurfaceAttrs.resize(1);
    EnsureEntityIds(d);
    REQUIRE(SaveDrawingDocument(d, dwg.c_str(), log));
  }
  // What Plot makes of the drawing once the editor has it open. Each step adds something to the sheet.
  AppCommandState open;
  REQUIRE(OpenDrawingDocument(open, dwg.c_str(), log));
  const std::string plot = (tmp.path / "plot.pdf").u8string();
  const auto plottedSize = [&] {
    REQUIRE(PlotLayoutsToPdf(open, {0}, plot.c_str(), log));
    return fs::file_size(fs::u8path(plot));
  };
  CadLinetypeUseDrawing({});
  const auto bare = plottedSize();
  EnsureEntityIds(open);
  surfedit::RebuildSurface(open, 0, log);
  const auto withSurface = plottedSize();
  REQUIRE(withSurface > bare);
  const char* patterns = "*ANSI31, lines\n45, 0,0, 0,.125\n";
  SetHatchPatternLibrary(open, patterns);
  const auto withHatch = plottedSize();
  REQUIRE(withHatch > withSurface);
  CadLinetypeUseDrawing(open.drawing.linetypes);
  const auto full = plottedSize();
  REQUIRE(full > withHatch);

  // Another drawing is on screen, with its own idea of that linetype.
  st.drawing.linetypes.push_back({"SHORTS", "", {2.0, -1.0}, {}});
  CadLinetypeUseDrawing(st.drawing.linetypes);
  SetHatchPatternLibrary(st, patterns);
  TurnoverRequest request;
  request.recipient = "Acme";
  request.packageName = "Miller 1";
  request.rows = ListTurnover(st, 1);
  request.rows.resize(1);
  ReadTurnoverSheets(st, 1, &request.rows[0], log);
  request.rows[0].sheetOn = {1, 0};
  request.rows[0].include = true;
  projturn::Record rec;
  std::string err;
  REQUIRE(CreateTurnover(st, 1, request, {}, &rec, &err, log));
  const std::string sent = Unzip(st.openProjects[0].project.Folder() / fs::u8path(rec.package), "Sheets/Plat.pdf");
  CHECK(sent.size() == full);
  CHECK_FALSE(CadLinetypeUseDrawing(st.drawing.linetypes));  // the drawing on screen has its own back
  CadLinetypeUseDrawing({});
}

TEST_CASE("[issue1931] a turnover of sheets alone is out of date once a shared point changes", "[issue1931]") {
  TempDir tmp;
  AppCommandState st;
  OpenProject(st, tmp.path);
  std::vector<std::string> log;
  TurnoverRequest request;
  request.recipient = "Acme";
  request.packageName = "Sheets";
  request.nowUnix = 1791201600;
  request.rows = ListTurnover(st, 1);
  request.rows[0].problem = "This drawing has no sheets.";  // as found before the drawing was saved again
  ReadTurnoverSheets(st, 1, &request.rows[0], log);
  CHECK(request.rows[0].problem.empty());
  request.rows[0].include = true;
  projturn::Record rec;
  std::string err;
  REQUIRE(CreateTurnover(st, 1, request, {}, &rec, &err, log));
  auto& session = st.openProjects[0];
  CHECK(projturn::CompareWithDisk(session.project, rec, nullptr).Current());
  session.points->points.front().point.northing += 1.0;
  session.points->dirty = true;
  REQUIRE(FlushProjectPointDb(session, log));
  CHECK(projturn::CompareWithDisk(session.project, rec, nullptr).changed.size() == 1);
}

TEST_CASE("[issue1931] a turnover that cannot be made is refused before the project is saved", "[issue1931]") {
  TempDir tmp;
  AppCommandState st;
  OpenProject(st, tmp.path);
  std::vector<std::string> log;
  TurnoverRequest good;
  good.recipient = "Acme";
  good.packageName = "Sheets";
  good.rows = ListTurnover(st, 1);
  good.rows[1].include = true;
  TurnoverRequest badName = good, nobody = good, nothing = good;
  badName.packageName = "a:b";
  nobody.recipient = "  ";
  nothing.rows[1].include = false;
  auto& points = *st.openProjects[0].points;
  points.dirty = true;
  for (const TurnoverRequest* request : {&badName, &nobody, &nothing}) {
    std::string err;
    CHECK_FALSE(CreateTurnover(st, 1, *request, {}, nullptr, &err, log));
    CHECK_FALSE(err.empty());
    CHECK(points.dirty);
  }
}

TEST_CASE("[issue1931] the next turnover is named like the last one", "[issue1931]") {
  const TurnoverNaming old{"Miller Ranch", "26", "2026-01-02"}, now{"Oak Hill", "27-26", "2026-12-25"};
  CHECK(TurnoverNameLike("Plat Miller Ranch 2026-01-02 (3)", old, now) == "Plat Oak Hill 2026-12-25");
  CHECK(TurnoverNameLike("2026-01-02_26_Miller Ranch", old, now) == "2026-12-25_27-26_Oak Hill");
  CHECK(TurnoverNameLike("26 Miller Ranch", old, {"Oak Hill", "", "2026-12-25"}) == "Oak Hill");
  CHECK(TurnoverNameLike("Final plat", old, now).empty());
}

TEST_CASE("[issue1931] a turnover's contents page lists every file, however many there are", "[issue1931]") {
  TempDir tmp;
  contentspdf::Contents page;
  page.kind = "Turnover package";
  page.title = "Miller Ranch";
  page.subtitle = "Prepared for \xC5\x81ukasz";  // outside Western European
  page.facts = {{"Units", "US survey feet"}};
  contentspdf::Contents::Group group{"Sheets", {}};
  for (int i = 100; i < 180; ++i) group.files.push_back({"File" + std::to_string(i) + ".pdf", "Layout1", "12 KB"});
  std::string sheets;
  for (int i = 1000; i < 1600; ++i) sheets += "Sheet" + std::to_string(i) + ", ";  // taller than a page on its own
  group.files.push_back({"Long.pdf", sheets, "9 MB"});
  page.groups = {group, {"Drawings", {{"Last.dwg", {}, "1 MB"}}}};
  page.notes = {"The end"};
  page.logo = {2, 1, {200, 30, 40, 20, 90, 210}};
  std::string err;
  const fs::path file = tmp.path / "Contents.pdf";
  REQUIRE(contentspdf::Write(file.u8string(), page, err));

  const std::vector<std::u16string> pages = PdfPages(file);
  REQUIRE(pages.size() > 3);
  std::u16string all;
  for (const auto& p : pages) all += p;
  const auto has = [&](const std::string& text) { return all.find(std::u16string(text.begin(), text.end())) != std::u16string::npos; };
  CHECK(all.find(u"\u0141ukasz") != std::u16string::npos);
  for (int i = 100; i < 180; ++i) CHECK(has("File" + std::to_string(i) + ".pdf"));
  for (int i = 1000; i < 1600; ++i) CHECK(has("Sheet" + std::to_string(i)));
  CHECK(has("Last.dwg"));
  CHECK(ReadBytes(file).find("/Subtype/Image") != std::string::npos);
  CHECK(has("Theend"));
  CHECK(has("Page1of" + std::to_string(pages.size())));
}

TEST_CASE("[issue1931] a turnover's sheets show a referenced surface as its own drawing has it now", "[issue1931]") {
  TempDir tmp;
  AppCommandState st;
  OpenProject(st, tmp.path);
  std::vector<std::string> log;
  const std::string plat = ListTurnover(st, 1)[1].absolute;
  const std::string ground = (fs::u8path(plat).parent_path() / "Ground.dwg").u8string();
  const std::string groundRel = fs::u8path(ground).lexically_relative(st.openProjects[0].project.Folder()).generic_u8string();
  const auto saveGround = [&](int step) {
    AppCommandState d;
    CadSurface surface;
    surface.name = "Ground";
    for (int x = 0; x <= 100; x += step)
      for (int y = 0; y <= 100; y += step)
        surface.addedPointXyz.insert(surface.addedPointXyz.end(), {double(x), double(y), 0.1 * x + 0.05 * y});
    d.drawing.cadSurfaces.push_back(surface);
    d.drawing.cadSurfaceAttrs.resize(1);
    EnsureEntityIds(d);
    surfedit::RebuildSurface(d, 0, log);
    REQUIRE(SaveDrawingDocument(d, ground.c_str(), log));
    return d.drawing.cadSurfaceAttrs[0].id;
  };
  {
    AppCommandState d;
    REQUIRE(OpenDrawingDocument(d, plat.c_str(), log));
    Viewport view;
    view.modelCenterX = view.modelCenterY = 50;
    d.drawing.paperLayouts[0].viewports.push_back(view);
    CadSurface reference;
    reference.name = "Ground";
    reference.dataShortcutReadOnly = true;
    reference.dataShortcutDrawing = groundRel;
    reference.dataShortcutSurfaceId = saveGround(50);
    d.drawing.cadSurfaces.push_back(reference);
    d.drawing.cadSurfaceAttrs.resize(1);
    EnsureEntityIds(d);
    REQUIRE(SaveDrawingDocument(d, plat.c_str(), log));
  }
  const auto send = [&](const char* name) {
    TurnoverRequest request;
    request.recipient = "Acme";
    request.packageName = name;
    request.rows = ListTurnover(st, 1);
    request.rows.resize(1);
    ReadTurnoverSheets(st, 1, &request.rows[0], log);
    request.rows[0].include = true;
    projturn::Record rec;
    std::string err;
    REQUIRE(CreateTurnover(st, 1, request, {}, &rec, &err, log));
    return rec;
  };
  const auto sheet = [&](const projturn::Record& rec) {
    return Unzip(st.openProjects[0].project.Folder() / fs::u8path(rec.package), "Sheets/Plat.pdf").size();
  };
  const projturn::Record first = send("One");
  CHECK(projturn::CompareWithDisk(st.openProjects[0].project, first, nullptr).Current());
  saveGround(10);
  CHECK(projturn::CompareWithDisk(st.openProjects[0].project, first, nullptr).changed == std::vector<std::string>{groundRel});
  CHECK(sheet(send("Two")) > sheet(first));
}

// REQ-379 (issue #696 P6) — the drawing-level half of file tracking: the copy / link question, the
// record written when a project drawing is saved, and what opening it does with that record. Domain
// only: AppCommandState and real files in a temp folder, no window.

#include "CadCommands.hpp"
#include "commands/ProjectFiles.hpp"
#include "io/src/DwgIo.hpp"
#include "io/src/GsIo.hpp"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using nlohmann::json;
using Kind = AppCommandState::ProjectAttachPrompt::Kind;

namespace {

struct TempDir {
  fs::path path;
  explicit TempDir(const char* stem) {
    path = fs::temp_directory_path() / (std::string("gosurvey-filesflow-test-") + stem);
    std::error_code ec;
    fs::remove_all(path, ec);
    fs::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
};

void WriteText(const fs::path& p, const std::string& s) {
  fs::create_directories(p.parent_path());
  std::ofstream f(p, std::ios::binary | std::ios::trunc);
  f << s;
}

/// A project in \p dir opened as session 7, with the ACTIVE tab (index 1) belonging to it.
AppCommandState::ProjectSession& OpenProjectTab(AppCommandState& st, const fs::path& dir, bool readOnly = false) {
  AppCommandState::ProjectSession s;
  s.uid = 7;
  std::string err;
  REQUIRE(gsproj::Create(dir, "Job", &s.project, &err));
  s.readOnly = readOnly;
  st.openProjects.push_back(std::move(s));
  st.drawingTabs.resize(2);
  st.drawingTabs[1].projectUid = 7;
  st.activeDrawingIdx = 1;
  return st.openProjects.back();
}

std::shared_ptr<const CadPointCloud> Cloud(const std::string& source) {
  auto pc = std::make_shared<CadPointCloud>();
  pc->sourcePath = source;
  pc->pointsXyz = {0, 0, 0, 1, 1, 1};
  pc->totalPointCount = 2;
  return pc;
}

}  // namespace

TEST_CASE("req379 attach question only appears for a writable project drawing and an outside file", "[req379]") {
  TempDir root("prompt");
  const fs::path outside = root.path / "outside" / "site.e57";
  WriteText(outside, "scan");
  std::vector<std::string> log;

  AppCommandState standalone;
  CHECK_FALSE(RequestProjectAttach(standalone, Kind::PointCloud, outside.u8string(), log));  // as before projects

  AppCommandState ro;
  OpenProjectTab(ro, root.path / "ro", /*readOnly=*/true);
  CHECK_FALSE(RequestProjectAttach(ro, Kind::PointCloud, outside.u8string(), log));

  AppCommandState st;
  auto& s = OpenProjectTab(st, root.path / "proj");
  const fs::path inside = s.project.Folder() / "PointClouds" / "in.e57";
  WriteText(inside, "scan");
  CHECK_FALSE(RequestProjectAttach(st, Kind::PointCloud, inside.u8string(), log));  // nothing to ask
  CHECK_FALSE(RequestProjectAttach(st, Kind::PointCloud, (root.path / "missing.e57").u8string(), log));

  REQUIRE(RequestProjectAttach(st, Kind::PointCloud, outside.u8string(), log));
  CHECK(st.projectAttachPrompt.kind == Kind::PointCloud);
  CHECK(st.projectAttachPrompt.destRel == "PointClouds/site.e57");
  CHECK(st.projectAttachPrompt.sizeBytes == 4);
}

TEST_CASE("req379 Copy puts the file in the project, Link leaves it and says so", "[req379]") {
  TempDir root("resolve");
  const fs::path outside = root.path / "outside" / "plan.pdf";
  WriteText(outside, "pdf-bytes");
  std::vector<std::string> log;
  AppCommandState st;
  auto& s = OpenProjectTab(st, root.path / "proj");

  REQUIRE(RequestProjectAttach(st, Kind::Pdf, outside.u8string(), log));
  std::string finalPath;
  REQUIRE(ResolveProjectAttach(st, /*copy=*/true, log, &finalPath));
  CHECK(fs::u8path(finalPath) == s.project.Folder() / "PDFs" / "plan.pdf");
  CHECK(fs::exists(finalPath));
  CHECK(st.projectAttachPrompt.kind == Kind::None);  // answered

  REQUIRE(RequestProjectAttach(st, Kind::Pdf, outside.u8string(), log));
  REQUIRE(ResolveProjectAttach(st, /*copy=*/false, log, &finalPath));
  CHECK(finalPath == outside.u8string());
  CHECK(log.back().find("will not travel") != std::string::npos);
  CHECK(fs::exists(outside));
}

TEST_CASE("req379 an attach whose project went read-only attaches nothing", "[req379]") {
  TempDir root("lost");
  const fs::path outside = root.path / "outside" / "plan.pdf";
  WriteText(outside, "pdf-bytes");
  std::vector<std::string> log;
  AppCommandState st;
  auto& s = OpenProjectTab(st, root.path / "proj");
  REQUIRE(RequestProjectAttach(st, Kind::Pdf, outside.u8string(), log));
  s.readOnly = true;
  std::string finalPath;
  CHECK_FALSE(ResolveProjectAttach(st, true, log, &finalPath));
  CHECK_FALSE(fs::exists(s.project.Folder() / "PDFs" / "plan.pdf"));
}

TEST_CASE("req379 CompleteProjectAttach carries each answer through to the attach that asked", "[req379][issue888]") {
  TempDir root("complete");
  const fs::path outside = root.path / "outside" / "plan.pdf";
  WriteText(outside, "pdf-bytes");
  std::vector<std::string> log;
  AppCommandState st;
  auto& s = OpenProjectTab(st, root.path / "proj");
  std::string pdfPath;

  // Cancel: nothing is copied, tracked or handed back, and the question is gone.
  REQUIRE(RequestProjectAttach(st, Kind::PdfTrack, outside.u8string(), log));
  CHECK_FALSE(CompleteProjectAttach(st, AttachAnswer::Cancel, log, &pdfPath));
  CHECK(st.projectAttachPrompt.kind == Kind::None);
  CHECK_FALSE(fs::exists(s.project.Folder() / "PDFs" / "plan.pdf"));
  CHECK(s.project.items.empty());
  CHECK(log.back() == "Attach cancelled.");

  // Add PDF + Copy: the copy is tracked as in-project and no placement is requested.
  REQUIRE(RequestProjectAttach(st, Kind::PdfTrack, outside.u8string(), log));
  CHECK(CompleteProjectAttach(st, AttachAnswer::Copy, log, &pdfPath));
  CHECK(pdfPath.empty());
  REQUIRE(s.project.items.size() == 1);
  CHECK(s.project.items[0].kind == gsproj::kKindInProject);
  CHECK(fs::exists(s.project.Folder() / "PDFs" / "plan.pdf"));

  // Add PDF + Link: tracked in place, flagged local-link, the original untouched.
  const fs::path other = root.path / "outside" / "survey.pdf";
  WriteText(other, "more-pdf");
  REQUIRE(RequestProjectAttach(st, Kind::PdfTrack, other.u8string(), log));
  CHECK(CompleteProjectAttach(st, AttachAnswer::Link, log, &pdfPath));
  REQUIRE(s.project.items.size() == 2);
  CHECK(s.project.items[1].kind == gsproj::kKindLocalLink);
  CHECK_FALSE(fs::exists(s.project.Folder() / "PDFs" / "survey.pdf"));
  CHECK(fs::exists(other));

  // A PDF placement is handed back to the caller, which starts it.
  const fs::path placed = root.path / "outside" / "sheet.pdf";
  WriteText(placed, "sheet");
  REQUIRE(RequestProjectAttach(st, Kind::Pdf, placed.u8string(), log));
  CHECK(CompleteProjectAttach(st, AttachAnswer::Link, log, &pdfPath));
  CHECK(pdfPath == placed.u8string());

  // An answer with no question pending does nothing.
  pdfPath.clear();
  CHECK_FALSE(CompleteProjectAttach(st, AttachAnswer::Copy, log, &pdfPath));
  CHECK(pdfPath.empty());

  // A project that went read-only before the answer attaches nothing.
  const fs::path late = root.path / "outside" / "late.pdf";
  WriteText(late, "late");
  REQUIRE(RequestProjectAttach(st, Kind::PdfTrack, late.u8string(), log));
  s.readOnly = true;
  CHECK_FALSE(CompleteProjectAttach(st, AttachAnswer::Copy, log, &pdfPath));
  CHECK(s.project.items.size() == 2);
  CHECK_FALSE(fs::exists(s.project.Folder() / "PDFs" / "late.pdf"));
}

TEST_CASE("req379 saving records the drawing's clouds and PDFs; opening finds them under another path",
          "[req379]") {
  TempDir root("saveopen");
  std::vector<std::string> log;
  AppCommandState st;
  auto& s = OpenProjectTab(st, root.path / "proj");
  const fs::path cloud = s.project.Folder() / "PointClouds" / "site.e57";
  const fs::path pdf = s.project.Folder() / "PDFs" / "plan.pdf";
  const fs::path dwg = s.project.Folder() / "Drawings" / "EG.dwg";
  WriteText(cloud, "scan");
  WriteText(pdf, "pdf");
  WriteText(dwg, "dwg");

  st.drawing.worldDocumentOriginX = 1000.0;
  st.drawing.worldDocumentOriginY = 2000.0;
  st.drawing.cadPointClouds.push_back(Cloud(cloud.u8string()));
  PdfAttachment att;
  att.filePath = pdf.u8string();
  att.pageIndex = 2;
  att.insertX = 5.f;
  att.insertY = 6.f;
  att.scale = 0.5f;
  att.rotationDeg = 30.f;
  att.pageWidthPts = 72.f;
  att.texW = 150;
  st.drawing.pdfAttachments.push_back(att);

  SyncProjectFilesOnSave(st, 1, dwg.u8string(), st.drawing, log);
  gsproj::Project onDisk;
  std::string err;
  REQUIRE(gsproj::Load(s.project.file, &onDisk, &err));  // written to the .gsproj, not just memory
  const auto placements = projfiles::PlacementsFor(onDisk, "Drawings/EG.dwg");
  REQUIRE(placements.size() == 1);
  const json pl = json::parse(placements[0].second);
  CHECK(pl["page"] == 2);
  CHECK(pl["x"] == 1005.0);  // stored in world coordinates, so a different local origin still lines up
  CHECK(pl["y"] == 2006.0);
  CHECK(pl["rotationDeg"] == 30.0);
  CHECK(pl["dpi"] == 150.0);

  // "Another machine": the drawing remembers a path that does not exist here.
  AppCommandState other;
  other.openProjects = {s};
  other.drawingTabs.resize(2);
  other.drawingTabs[1].projectUid = 7;
  other.activeDrawingIdx = 1;
  other.drawing.worldDocumentOriginX = 1000.0;
  other.drawing.worldDocumentOriginY = 2000.0;
  other.drawing.cadPointClouds.push_back(Cloud("D:\\Jobs\\Smith\\PointClouds\\site.e57"));
  log.clear();
  ApplyProjectFilesOnOpen(other, 7, dwg.u8string(), log);
  CHECK(fs::u8path(other.drawing.cadPointClouds[0]->sourcePath) == cloud);
  CHECK(fs::u8path(other.drawing.cadPointClouds[0]->cloudCachePath) == fs::u8path(cloud.u8string() + ".gscloud"));
  CHECK(other.drawing.cadPointClouds[0]->pointsXyz.size() == 6);  // the preview sample survives the remap
  REQUIRE(other.drawing.pdfAttachments.size() == 1);
  const auto& restored = other.drawing.pdfAttachments.front();
  CHECK(fs::u8path(restored.filePath) == pdf);
  CHECK(restored.pageIndex == 2);
  CHECK(restored.insertX == 5.f);
  CHECK(restored.insertY == 6.f);
  CHECK(restored.scale == 0.5f);
  CHECK(restored.needsReload);

  other.drawing.pdfAttachments.front().filePath = "D:\\Jobs\\Smith\\PDFs\\plan.pdf";
  ApplyProjectFilesOnOpen(other, 7, dwg.u8string(), log, /*hasPdfPlacements=*/true);
  REQUIRE(other.drawing.pdfAttachments.size() == 1);
  CHECK(fs::u8path(other.drawing.pdfAttachments.front().filePath) == pdf);

  // New drawings use their own placement list even when the manifest still has older records.
  other.drawing.pdfAttachments.clear();
  ApplyProjectFilesOnOpen(other, 7, dwg.u8string(), log, /*hasPdfPlacements=*/true);
  CHECK(other.drawing.pdfAttachments.empty());
}

TEST_CASE("DWG saves and reopens PDF underlay placements", "[dwg][pdf][issue1554]") {
  TempDir root("dwg-pdf");
  const std::string dwg = (root.path / "underlays.dwg").u8string();
  AppCommandState source;
  source.drawing.worldDocumentOriginX = 2'000'000.0;
  source.drawing.worldDocumentOriginY = 3'000'000.0;
  PdfAttachment pdf;
  pdf.filePath = (root.path / fs::u8path(u8"plan-é.pdf")).u8string();
  pdf.pageIndex = 2;
  pdf.insertX = 1.25f;
  pdf.insertY = -7.5f;
  pdf.scale = 0.25f;
  pdf.rotationDeg = 35.f;
  pdf.pageWidthPts = 612.f;
  pdf.pageHeightPts = 792.f;
  pdf.rasterDpi = 200.f;
  pdf.layer = "0";
  pdf.fade = 0.4f;
  pdf.showBackground = true;
  pdf.snapEnabled = false;
  pdf.snapCircles = false;
  pdf.snapText = false;
  pdf.glTexId = 42;
  pdf.texW = 1700;
  pdf.snapData = std::make_shared<PdfAttachment::SnapData>();
  source.drawing.pdfAttachments = {pdf};
  pdf.pageIndex = 4;
  pdf.insertX = 30.f;
  source.drawing.pdfAttachments.push_back(pdf);

  std::vector<std::string> log;
  REQUIRE(SaveDrawingDocument(source, dwg.c_str(), log));
  AppCommandState reopened;
  bool hasPdfPlacements = false;
  REQUIRE(OpenDrawingDocument(reopened, dwg.c_str(), log, &hasPdfPlacements));
  REQUIRE(hasPdfPlacements);
  REQUIRE(reopened.drawing.pdfAttachments.size() == 2);
  const auto& restored = reopened.drawing.pdfAttachments.front();
  CHECK(restored.filePath == pdf.filePath);
  CHECK(restored.pageIndex == 2);
  CHECK(restored.insertX == 1.25f);
  CHECK(restored.insertY == pdf.insertY);
  CHECK(restored.scale == pdf.scale);
  CHECK(restored.rotationDeg == pdf.rotationDeg);
  CHECK(restored.pageWidthPts == pdf.pageWidthPts);
  CHECK(restored.pageHeightPts == pdf.pageHeightPts);
  CHECK(restored.rasterDpi == pdf.rasterDpi);
  CHECK(restored.layer == pdf.layer);
  CHECK(restored.fade == pdf.fade);
  CHECK(restored.showBackground);
  CHECK_FALSE(restored.snapEnabled);
  CHECK(restored.snapLines);
  CHECK_FALSE(restored.snapCircles);
  CHECK_FALSE(restored.snapText);
  CHECK(restored.glTexId == 0);
  CHECK(restored.texW == 0);
  CHECK_FALSE(restored.snapData);
  CHECK(restored.needsReload);
  CHECK(reopened.drawing.pdfAttachments.back().pageIndex == 4);
  CHECK(reopened.drawing.pdfAttachments.back().insertX == 30.f);

  auto legacy = json::parse(SerializeGoSurveyJson(source));
  legacy["document"].erase("pdfAttachments");
  REQUIRE(LoadGoSurveyFromJsonUtf8(reopened, legacy.dump(), log, &hasPdfPlacements));
  CHECK_FALSE(hasPdfPlacements);
  CHECK(reopened.drawing.pdfAttachments.empty());

  auto mixed = json::parse(SerializeGoSurveyJson(source));
  mixed["document"]["pdfAttachments"][0]["page"] = 0x1'0000'0000ULL;
  REQUIRE(LoadGoSurveyFromJsonUtf8(reopened, mixed.dump(), log));
  REQUIRE(reopened.drawing.pdfAttachments.size() == 1);
  CHECK(reopened.drawing.pdfAttachments.front().pageIndex == 4);

  const std::string gst = (root.path / "template.gst").u8string();
  REQUIRE(SaveGoSurveyTemplateFile(source, gst.c_str(), log));
  REQUIRE(LoadGoSurveyTemplateFile(reopened, gst.c_str(), log));
  CHECK(reopened.drawing.pdfAttachments.empty());
}

TEST_CASE("req379 a missing tracked PDF or cloud is reported and the drawing still opens", "[req379]") {
  TempDir root("missing");
  std::vector<std::string> log;
  AppCommandState st;
  auto& s = OpenProjectTab(st, root.path / "proj");
  const fs::path cloud = s.project.Folder() / "PointClouds" / "site.e57";
  const fs::path pdf = s.project.Folder() / "PDFs" / "plan.pdf";
  const fs::path dwg = s.project.Folder() / "Drawings" / "EG.dwg";
  WriteText(dwg, "dwg"); // Sync runs after a drawing was saved, before attachments disappear.
  WriteText(cloud, "scan");
  WriteText(pdf, "pdf");
  st.drawing.cadPointClouds.push_back(Cloud(cloud.u8string()));
  PdfAttachment att;
  att.filePath = pdf.u8string();
  st.drawing.pdfAttachments.push_back(att);
  SyncProjectFilesOnSave(st, 1, dwg.u8string(), st.drawing, log);

  fs::remove(cloud);
  fs::remove(pdf);
  AppCommandState reopened;
  reopened.openProjects = {s};
  reopened.drawingTabs.resize(2);
  reopened.drawingTabs[1].projectUid = 7;
  reopened.activeDrawingIdx = 1;
  reopened.drawing.cadPointClouds.push_back(Cloud(cloud.u8string()));
  log.clear();
  ApplyProjectFilesOnOpen(reopened, 7, dwg.u8string(), log);
  REQUIRE(reopened.drawing.cadPointClouds.size() == 1);  // still there: preview sample only
  CHECK(reopened.drawing.pdfAttachments.empty());
  CHECK(log.size() >= 2);
  const projfiles::Health h = ProjectHealthFor(reopened, 7);
  CHECK(h.missing.size() >= 2);
}

TEST_CASE("req380 a point cloud left out of a pack opens as unavailable, not as a missing-file error",
          "[req380]") {
  TempDir root("omitted");
  std::vector<std::string> log;
  AppCommandState st;
  auto& s = OpenProjectTab(st, root.path / "proj");
  const fs::path cloud = s.project.Folder() / "PointClouds" / "site.e57";
  const fs::path dwg = s.project.Folder() / "Drawings" / "EG.dwg";
  WriteText(cloud, "scan");
  WriteText(dwg, "drawing");
  st.drawing.cadPointClouds.push_back(Cloud(cloud.u8string()));
  SyncProjectFilesOnSave(st, 1, dwg.u8string(), st.drawing, log);

  // The pack was opened without the cloud: it is recorded as left out and is not on disk.
  fs::remove(cloud);
  projfiles::SetPackOmitted(&s.project, {"PointClouds/site.e57"});
  AppCommandState reopened;
  reopened.openProjects = {s};
  reopened.drawingTabs.resize(2);
  reopened.drawingTabs[1].projectUid = 7;
  reopened.activeDrawingIdx = 1;
  reopened.drawing.cadPointClouds.push_back(Cloud(cloud.u8string()));
  log.clear();
  ApplyProjectFilesOnOpen(reopened, 7, dwg.u8string(), log);
  REQUIRE(reopened.drawing.cadPointClouds.size() == 1);  // the drawing opens either way
  bool unavailable = false;
  for (const std::string& l : log) {
    CHECK(l.find("is missing") == std::string::npos);
    if (l.find("unavailable") != std::string::npos)
      unavailable = true;
  }
  CHECK(unavailable);
  const projfiles::Health h = ProjectHealthFor(reopened, 7);
  CHECK(h.missing.empty());
  CHECK(h.omitted.size() == 1);
}

TEST_CASE("req379 a standalone drawing, a read-only project and a drawing outside the folder record nothing",
          "[req379]") {
  TempDir root("noop");
  std::vector<std::string> log;
  const fs::path cloud = root.path / "site.e57";
  WriteText(cloud, "scan");

  AppCommandState standalone;
  standalone.drawingTabs.resize(2);
  standalone.activeDrawingIdx = 1;
  standalone.drawing.cadPointClouds.push_back(Cloud(cloud.u8string()));
  SyncProjectFilesOnSave(standalone, 1, (root.path / "a.dwg").u8string(), standalone.drawing, log);  // must not crash or write
  CHECK(standalone.openProjects.empty());

  AppCommandState ro;
  auto& rs = OpenProjectTab(ro, root.path / "ro", /*readOnly=*/true);
  ro.drawing.cadPointClouds.push_back(Cloud(cloud.u8string()));
  SyncProjectFilesOnSave(ro, 1, (rs.project.Folder() / "Drawings" / "a.dwg").u8string(), ro.drawing, log);
  CHECK(rs.project.items.empty());

  AppCommandState st;
  auto& s = OpenProjectTab(st, root.path / "proj");
  st.drawing.cadPointClouds.push_back(Cloud(cloud.u8string()));
  SyncProjectFilesOnSave(st, 1, (root.path / "elsewhere.dwg").u8string(), st.drawing, log);  // not inside the project
  CHECK(s.project.items.empty());
}

TEST_CASE("req379 Project Health counts unsaved project drawings and Copy Links In saves the project", "[req379]") {
  TempDir root("healthflow");
  std::vector<std::string> log;
  AppCommandState st;
  auto& s = OpenProjectTab(st, root.path / "proj");
  st.drawingTabs[1].name = "EG";
  st.cadGpuRevision = 5;
  st.activeDocSavedRevision = 4;  // changed since the last save
  CHECK(ProjectHealthFor(st, 7).unsaved == std::vector<std::string>{"EG"});
  st.activeDocSavedRevision = 5;
  CHECK(ProjectHealthFor(st, 7).unsaved.empty());

  const fs::path outside = root.path / "outside" / "site.e57";
  WriteText(outside, "scan");
  gsproj::TrackedItem link;
  link.path = outside.u8string();
  link.kind = gsproj::kKindLocalLink;
  s.project.items.push_back(link);
  CHECK(ProjectHealthFor(st, 7).linked.size() == 1);

  size_t converted = 0;
  REQUIRE(CopyProjectLinksIn(st, 7, log, &converted));
  CHECK(converted == 1);
  gsproj::Project onDisk;
  std::string err;
  REQUIRE(gsproj::Load(s.project.file, &onDisk, &err));
  REQUIRE(onDisk.items.size() == 1);
  CHECK(onDisk.items[0].kind == gsproj::kKindInProject);
  CHECK(onDisk.items[0].path == "PointClouds/site.e57");
  CHECK(ProjectHealthFor(st, 7).linked.empty());

  s.readOnly = true;
  CHECK_FALSE(CopyProjectLinksIn(st, 7, log, &converted));  // a read-only project is never written
}

TEST_CASE("req379 one file open in two tabs is listed once under unsaved drawings", "[req379][issue726]") {
  TempDir root("issue726");
  AppCommandState st;
  OpenProjectTab(st, root.path);
  st.drawingTabs[1].name = "FG";
  st.drawingTabs.resize(4);
  st.drawingTabs[2].name = "FG";  // the same file, open a second time
  st.drawingTabs[2].projectUid = 7;
  st.drawingTabs[3].name = "HG";  // a different drawing
  st.drawingTabs[3].projectUid = 7;
  st.documents.resize(4);
  st.activeDocFilePath = (root.path / "Job" / "Drawings" / "FG.dwg").u8string();
  st.cadGpuRevision = 5;
  st.activeDocSavedRevision = 4;
  st.documents[2].filePath = st.activeDocFilePath;
  st.documents[2].cadGpuRevision = 3;
  st.documents[2].savedRevision = 1;
  st.documents[3].filePath = (root.path / "Job" / "Drawings" / "HG.dwg").u8string();
  st.documents[3].cadGpuRevision = 2;
  st.documents[3].savedRevision = 1;
  CHECK(ProjectHealthFor(st, 7).unsaved == std::vector<std::string>{"FG", "HG"});
}

TEST_CASE("req379 Copy Links In repoints open drawings so the next save does not record the link again",
          "[req379][issue724]") {
  TempDir root("issue724");
  AppCommandState st;
  AppCommandState::ProjectSession& s = OpenProjectTab(st, root.path);
  st.drawingTabs.resize(3);  // tab 2 is a second drawing of the project, held in its document snapshot
  st.drawingTabs[2].projectUid = 7;
  st.documents.resize(3);
  std::vector<std::string> log;

  const fs::path outPdf = root.path / "outside" / "plan.pdf";
  const fs::path outCloud = root.path / "outside" / "site.e57";
  const fs::path outRaster = root.path / "outside" / "ortho.png";
  WriteText(outPdf, "%PDF-1.4 stand-in");
  WriteText(outCloud, "scan");
  WriteText(outRaster, "png stand-in");
  PdfAttachment pdf;
  pdf.filePath = outPdf.u8string();
  st.drawing.pdfAttachments.push_back(pdf);  // active tab
  st.drawing.cadPointClouds.push_back(Cloud(outCloud.u8string()));
  CadRasterImage raster;
  raster.path = outRaster.u8string();
  st.drawing.cadRasterImages.push_back(raster);
  st.documents[2].content.pdfAttachments.push_back(pdf);  // the other tab holds the same link
  st.documents[2].content.cadPointClouds.push_back(Cloud(outCloud.u8string()));
  st.documents[2].content.cadRasterImages.push_back(raster);

  const std::string egDwg = (s.project.Folder() / "Drawings" / "EG.dwg").u8string();
  WriteText(fs::u8path(egDwg), "dwg");
  SyncProjectFilesOnSave(st, 1, egDwg, st.drawing, log);
  REQUIRE(ProjectHealthFor(st, 7).linked.size() == 3);

  size_t converted = 0;
  REQUIRE(CopyProjectLinksIn(st, 7, log, &converted));
  CHECK(converted == 3);

  const std::string pdfCopy = (s.project.Folder() / "PDFs" / "plan.pdf").u8string();
  const std::string cloudCopy = (s.project.Folder() / "PointClouds" / "site.e57").u8string();
  const std::string rasterCopy = (s.project.Folder() / "Points" / "ortho.png").u8string();
  REQUIRE(st.drawing.pdfAttachments.size() == 1);
  CHECK(st.drawing.pdfAttachments[0].filePath == pdfCopy);  // active tab
  REQUIRE(st.drawing.cadPointClouds.size() == 1);
  CHECK(st.drawing.cadPointClouds[0]->sourcePath == cloudCopy);
  REQUIRE(st.drawing.cadRasterImages.size() == 1);
  CHECK(fs::u8path(st.drawing.cadRasterImages[0].path) == fs::u8path(rasterCopy));
  REQUIRE(st.documents[2].content.pdfAttachments.size() == 1);
  CHECK(st.documents[2].content.pdfAttachments[0].filePath == pdfCopy);  // the tab that is not showing
  REQUIRE(st.documents[2].content.cadPointClouds.size() == 1);
  CHECK(st.documents[2].content.cadPointClouds[0]->sourcePath == cloudCopy);
  REQUIRE(st.documents[2].content.cadRasterImages.size() == 1);
  CHECK(fs::u8path(st.documents[2].content.cadRasterImages[0].path) == fs::u8path(rasterCopy));

  // Reopening a packaged drawing resolves the source-machine path through its project attachment.
  st.drawing.cadRasterImages[0].path = outRaster.u8string();
  ApplyProjectFilesOnOpen(st, 7, egDwg, log);
  CHECK(fs::u8path(st.drawing.cadRasterImages[0].path) == fs::u8path(rasterCopy));

  // The point of the fix: saving afterwards must not turn the copies back into links.
  SyncProjectFilesOnSave(st, 1, egDwg, st.drawing, log);
  CHECK(ProjectHealthFor(st, 7).linked.empty());
  gsproj::Project onDisk;
  std::string err;
  REQUIRE(gsproj::Load(s.project.file, &onDisk, &err));
  for (const gsproj::TrackedItem& it : onDisk.items)
    CHECK(it.kind != gsproj::kKindLocalLink);
}

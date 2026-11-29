// One transform path for MOVE, COPY, ROTATE, SCALE, MIRROR and ARRAY (ADR-0011 / issue #1577 PR 2).
//
// The phase 0 table (tests/EntityKindOpsTests.cpp) covers one entity of each kind through each
// command. These cases cover what the table cannot: mixed selections, the grouped refusal log,
// MIRROR's erase-source for kinds MIRROR newly copies, and a duplicated PDF underlay.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "CadCommands.hpp"
#include <GoSurvey/Document/EntityRef.hpp>

// MIRROR's commit (CadCommandsInternal.hpp, which holds internal-linkage helpers a test should not
// pull in). Declared here so the degenerate-line guard can be driven directly.
void FinishMirrorTransform(AppCommandState& st, float x0, float y0, float z0, float x1, float y1, float z1,
                           bool eraseSource, std::vector<std::string>& log);
// The one transform path every modify command commits through (modify/CadModifyInternal.hpp).
void TransformSelection(AppCommandState& st, const GoSurvey::Document::SimilarityTransform& xf,
                        GoSurvey::Document::EntityOp op, const char* commandName, bool duplicate,
                        std::vector<std::string>& log);

namespace {

void SubmitLine(AppCommandState& st, const std::string& line, std::vector<std::string>& log) {
  char buf[512] = {};
  std::snprintf(buf, sizeof(buf), "%s", line.c_str());
  ProcessCommandLineSubmit(buf, static_cast<int>(sizeof(buf)), st, log);
}

size_t CountLogLines(const std::vector<std::string>& log, const std::string& needle) {
  size_t n = 0;
  for (const std::string& line : log)
    if (line.find(needle) != std::string::npos)
      ++n;
  return n;
}

void AddHatch(AppCommandState& st, double x0) {
  CadFilledRegion fr;
  fr.vertsXyz = {x0, 12.0, 0.0, x0 + 4.0, 12.0, 0.0, x0, 15.0, 0.0};
  fr.loopStart = {0};
  fr.patternName = "ANSI31";
  st.drawing.cadFilledRegions.push_back(fr);
  st.drawing.cadFilledRegionAttrs.push_back(EntityAttributes{});
}

void AddMultileader(AppCommandState& st) {
  CadMultileader ml;
  ml.pathXyz = {16.f, 12.f, 0.f, 19.f, 14.f, 0.f};
  ml.label.kind = CadAnnotation::Kind::Mtext;
  ml.label.mtextAttach = 7;
  ml.label.insX = 19.f;
  ml.label.insY = 13.f;
  ml.label.boxMinX = 19.f;
  ml.label.boxMinY = 13.f;
  ml.label.boxMaxX = 22.f;
  ml.label.boxMaxY = 15.f;
  ml.label.text = "ML";
  st.drawing.cadMultileaders.push_back(ml);
  st.drawing.cadMultileaderAttrs.push_back(EntityAttributes{});
}

}  // namespace

TEST_CASE("MIRROR with erase-source removes the originals of every kind it now copies",
          "[issue1577][mirror]") {
  AppCommandState st;
  std::vector<std::string> log;
  AddHatch(st, 16.0);
  AddMultileader(st);
  auto mesh = std::make_shared<CadMesh>();
  mesh->vertsXyz = {16.f, 12.f, 0.f, 20.f, 12.f, 0.f, 16.f, 15.f, 0.f};
  mesh->indices = {0, 1, 2};
  st.drawing.cadMeshes.push_back(mesh);
  st.drawing.cadMeshAttrs.push_back(EntityAttributes{});
  st.selection = {{SelectedEntity::Type::FilledRegion, 0},
                  {SelectedEntity::Type::Multileader, 0},
                  {SelectedEntity::Type::Mesh, 0}};

  REQUIRE(DispatchByPrimaryForTest("mirror", st, log));
  SubmitLine(st, "0,0", log);
  SubmitLine(st, "0,10", log);
  SubmitLine(st, "y", log);  // erase source

  INFO("log: " << (log.empty() ? std::string() : log.back()));
  REQUIRE(st.drawing.cadFilledRegions.size() == 1);
  REQUIRE(st.drawing.cadMultileaders.size() == 1);
  REQUIRE(st.drawing.cadMeshes.size() == 1);
  CHECK(st.drawing.cadFilledRegionAttrs.size() == 1);
  CHECK(st.drawing.cadMultileaderAttrs.size() == 1);
  CHECK(st.drawing.cadMeshAttrs.size() == 1);
  // What is left is the mirror image, not the source.
  CHECK(st.drawing.cadFilledRegions[0].vertsXyz[0] == Catch::Approx(-16.0));
  CHECK(st.drawing.cadMultileaders[0].pathXyz[0] == Catch::Approx(-16.f));
  CHECK(st.drawing.cadMeshes[0]->vertsXyz[0] == Catch::Approx(-16.f));
}

TEST_CASE("MIRROR with coincident mirror points never erases the source", "[issue1577][mirror]") {
  AppCommandState st;
  std::vector<std::string> log;
  AddHatch(st, 16.0);
  st.drawing.pushLine(CadLineRecord{1.0, 2.0, 0.0, 5.0, 6.0, 0.0});
  st.drawing.userLineAttrs.push_back(EntityAttributes{});
  st.selection = {{SelectedEntity::Type::FilledRegion, 0}, {SelectedEntity::Type::LineSeg, 0}};

  // Typed points go through the step engine, which may reject the second point outright; the
  // direct call covers the commit itself with a degenerate line.
  FinishMirrorTransform(st, 3.f, 4.f, 0.f, 3.f, 4.f, 0.f, /*eraseSource=*/true, log);

  REQUIRE(st.drawing.cadFilledRegions.size() == 1);
  REQUIRE(st.drawing.lineCount() == 1);
  CHECK(st.drawing.cadFilledRegions[0].vertsXyz[0] == Catch::Approx(16.0));
  CHECK(st.drawing.line(0).x0 == Catch::Approx(1.0));
  CHECK(CountLogLines(log, "mirror-line points coincide") == 1);
}

TEST_CASE("A mixed selection transforms what it can and names each refused kind once",
          "[issue1577][refusal]") {
  AppCommandState st;
  std::vector<std::string> log;
  st.drawing.pushLine(CadLineRecord{0.0, 0.0, 0.0, 10.0, 0.0, 0.0});
  st.drawing.userLineAttrs.push_back(EntityAttributes{});
  for (int i = 0; i < 2; ++i) {
    CadPositionMarker pm;
    pm.x = 5.0 + i;
    pm.label.kind = CadAnnotation::Kind::Mtext;
    st.drawing.cadPositionMarkers.push_back(pm);
    st.drawing.cadPositionMarkerAttrs.push_back(EntityAttributes{});
  }
  AddMultileader(st);
  st.selection = {{SelectedEntity::Type::LineSeg, 0},
                  {SelectedEntity::Type::PositionMarker, 0},
                  {SelectedEntity::Type::PositionMarker, 1},
                  {SelectedEntity::Type::Multileader, 0}};

  REQUIRE(DispatchByPrimaryForTest("rotate", st, log));
  SubmitLine(st, "0,0", log);
  SubmitLine(st, "90", log);  // clockwise from north: -90 deg CCW

  // One line for both markers, with the count and the reason.
  CHECK(CountLogLines(log, "ROTATE — 2 Position Marker(s) excluded: a Position Marker can only be moved") == 1);
  // The rest of the selection still turned: the line and the multileader (AutoCAD rotates it).
  const CadLineRecord ln = st.drawing.line(0);
  CHECK(ln.x1 == Catch::Approx(0.0).margin(1e-9));
  CHECK(ln.y1 == Catch::Approx(-10.0));
  CHECK(st.drawing.cadMultileaders[0].pathXyz[0] == Catch::Approx(12.f));
  CHECK(st.drawing.cadMultileaders[0].pathXyz[1] == Catch::Approx(-16.f));
  CHECK(st.drawing.cadPositionMarkers[0].x == Catch::Approx(5.0));
}

TEST_CASE("COPY duplicates a PDF underlay without sharing its GPU texture", "[issue1577][pdf]") {
  AppCommandState st;
  std::vector<std::string> log;
  PdfAttachment pdf;
  pdf.filePath = "plan.pdf";
  pdf.insertX = 16.f;
  pdf.insertY = 12.f;
  pdf.glTexId = 7;  // pretend the source is on the GPU
  pdf.texW = 640;
  pdf.texH = 480;
  st.drawing.pdfAttachments.push_back(pdf);
  st.selection = {{SelectedEntity::Type::PdfUnderlay, 0}};

  REQUIRE(DispatchByPrimaryForTest("copy", st, log));
  SubmitLine(st, "0,0", log);
  SubmitLine(st, "10,20", log);

  REQUIRE(st.drawing.pdfAttachments.size() == 2);
  const PdfAttachment& src = st.drawing.pdfAttachments[0];
  const PdfAttachment& copy = st.drawing.pdfAttachments[1];
  CHECK(src.glTexId == 7u);
  CHECK(copy.glTexId == 0u);  // erasing one can never release the other's texture
  CHECK(copy.needsReload);
  CHECK(copy.filePath == "plan.pdf");
  CHECK(copy.insertX == Catch::Approx(26.f));
  CHECK(copy.insertY == Catch::Approx(32.f));
  st.drawing.pdfAttachments[0].glTexId = 0;  // the test owns no real texture
}

TEST_CASE("ARRAY copies hatch fills and multileaders, and refuses Position Markers by name",
          "[issue1577][array]") {
  AppCommandState st;
  std::vector<std::string> log;
  AddHatch(st, 0.0);
  AddMultileader(st);
  CadPositionMarker pm;
  pm.label.kind = CadAnnotation::Kind::Mtext;
  st.drawing.cadPositionMarkers.push_back(pm);
  st.drawing.cadPositionMarkerAttrs.push_back(EntityAttributes{});
  st.selection = {{SelectedEntity::Type::FilledRegion, 0},
                  {SelectedEntity::Type::Multileader, 0},
                  {SelectedEntity::Type::PositionMarker, 0}};

  REQUIRE(DispatchByPrimaryForTest("array", st, log));
  SubmitLine(st, "p", log);   // polar
  SubmitLine(st, "0,0", log); // centre
  SubmitLine(st, "4", log);   // items
  SubmitLine(st, "360", log); // fill angle
  SubmitLine(st, "y", log);   // rotate items

  INFO("log: " << (log.empty() ? std::string() : log.back()));
  CHECK(CountLogLines(log, "1 Position Marker(s) excluded") == 1);
  CHECK(st.drawing.cadFilledRegions.size() == 4);
  CHECK(st.drawing.cadMultileaders.size() == 4);
  CHECK(st.drawing.cadPositionMarkers.size() == 1);
}

namespace {

namespace pcdoc = GoSurvey::Document;

// The oracle's point cloud: placed at (16,12,0) with unit axes; its preview holds the placement
// origin and the cache point (4,3,2) placed.
void AddOraclePointCloud(AppCommandState& st) {
  auto pc = std::make_shared<CadPointCloud>();
  pc->sourcePath = "scan.e57";
  pc->placement.origin[0] = 16.0;
  pc->placement.origin[1] = 12.0;
  pc->pointsXyz = {16.0, 12.0, 0.0, 20.0, 15.0, 2.0};
  st.drawing.cadPointClouds.push_back(pc);
  st.drawing.cadPointCloudAttrs.push_back(EntityAttributes{});
  st.selection = {{SelectedEntity::Type::PointCloud, 0}};
}

void CheckV3(const double* v, double x, double y, double z) {
  CHECK(v[0] == Catch::Approx(x).margin(1e-9));
  CHECK(v[1] == Catch::Approx(y).margin(1e-9));
  CHECK(v[2] == Catch::Approx(z).margin(1e-9));
}

constexpr double kPcPi = 3.14159265358979323846;

}  // namespace

TEST_CASE("A point cloud's placement follows AutoCAD 2025's MOVE, ROTATE, ROTATE3D and SCALE",
          "[issue1700][pointcloud]") {
  AppCommandState st;
  std::vector<std::string> log;
  AddOraclePointCloud(st);
  const auto placed = [&]() -> const pointcloud::Placement& { return st.drawing.cadPointClouds[0]->placement; };

  SECTION("MOVE 3,4,5 -> origin (19,16,5)") {
    TransformSelection(st, pcdoc::SimilarityTransform::Translation({3, 4, 5}), pcdoc::EntityOp::Move, "MOVE", false, log);
    CheckV3(placed().origin, 19.0, 16.0, 5.0);
    CheckV3(placed().xAxis, 1.0, 0.0, 0.0);
    CHECK(st.drawing.cadPointClouds[0]->pointsXyz[3] == Catch::Approx(23.0));  // the preview follows
  }
  SECTION("ROTATE 30 about 0,0 -> origin (7.8564,18.3923,0), X axis (0.866,0.5,0)") {
    TransformSelection(st, pcdoc::SimilarityTransform::RotationZ(0, 0, kPcPi / 6.0), pcdoc::EntityOp::RotatePlan, "ROTATE",
                       false, log);
    CheckV3(placed().origin, 7.85640646055102, 18.39230484541326, 0.0);
    CheckV3(placed().xAxis, 0.8660254037844387, 0.5, 0.0);
    CheckV3(placed().yAxis, -0.5, 0.8660254037844387, 0.0);
    CheckV3(placed().zAxis, 0.0, 0.0, 1.0);
  }
  SECTION("ROTATE 185 -> X axis (-0.9962,-0.0872,0)") {
    TransformSelection(st, pcdoc::SimilarityTransform::RotationZ(0, 0, 185.0 * kPcPi / 180.0), pcdoc::EntityOp::RotatePlan,
                       "ROTATE", false, log);
    CheckV3(placed().origin, -14.89324625649603, -13.34882826106347, 0.0);
    CheckV3(placed().xAxis, -0.9961946980917455, -0.087155742747658, 0.0);
  }
  SECTION("SCALE 2 -> origin (32,24,0), every axis length 2") {
    TransformSelection(st, pcdoc::SimilarityTransform::UniformScale({0, 0, 0}, 2.0), pcdoc::EntityOp::Scale, "SCALE", false,
                       log);
    CheckV3(placed().origin, 32.0, 24.0, 0.0);
    CheckV3(placed().xAxis, 2.0, 0.0, 0.0);
    CheckV3(placed().yAxis, 0.0, 2.0, 0.0);
    CheckV3(placed().zAxis, 0.0, 0.0, 2.0);
    CHECK(placed().scale() == Catch::Approx(2.0));
  }
  SECTION("ROTATE3D Y 90 -> origin (0,12,-16), X (0,0,-1), Z (1,0,0)") {
    TransformSelection(st, pcdoc::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {0, 1, 0}, kPcPi / 2.0),
                       pcdoc::EntityOp::Rotate3d, "3DROTATE", false, log);
    CheckV3(placed().origin, 0.0, 12.0, -16.0);
    CheckV3(placed().xAxis, 0.0, 0.0, -1.0);
    CheckV3(placed().yAxis, 0.0, 1.0, 0.0);
    CheckV3(placed().zAxis, 1.0, 0.0, 0.0);
  }
  SECTION("ROTATE3D X 30 -> origin (16,10.3923,6), Y (0,0.866,0.5), Z (0,-0.5,0.866)") {
    TransformSelection(st, pcdoc::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {1, 0, 0}, kPcPi / 6.0),
                       pcdoc::EntityOp::Rotate3d, "3DROTATE", false, log);
    CheckV3(placed().origin, 16.0, 10.39230484541326, 6.0);
    CheckV3(placed().yAxis, 0.0, 0.8660254037844387, 0.5);
    CheckV3(placed().zAxis, 0.0, -0.5, 0.8660254037844387);
    // The cache point (4,3,2) is where the preview put it.
    double q[3];
    placed().toDrawing(4.0, 3.0, 2.0, q);
    const auto& v = st.drawing.cadPointClouds[0]->pointsXyz;
    CHECK(q[0] == Catch::Approx(v[3]));
    CHECK(q[1] == Catch::Approx(v[4]));
    CHECK(q[2] == Catch::Approx(v[5]));
  }
  SECTION("SCALE 0.001 then a state-plane MOVE keeps the axes exact enough to reload") {
    TransformSelection(st, pcdoc::SimilarityTransform::UniformScale({0, 0, 0}, 0.001), pcdoc::EntityOp::Scale, "SCALE",
                       false, log);
    st.selection = {{SelectedEntity::Type::PointCloud, 0}};
    TransformSelection(st, pcdoc::SimilarityTransform::Translation({10000000.0, 20000000.0, 0.0}), pcdoc::EntityOp::Move,
                       "MOVE", false, log);
    CHECK(placed().isSimilarity(1e-12));
    CHECK(placed().xAxis[0] == Catch::Approx(0.001).epsilon(1e-12));
    CHECK(placed().yAxis[1] == Catch::Approx(0.001).epsilon(1e-12));
  }
  SECTION("COPY makes a second cloud reading the same cache, with its own placement and a new id") {
    st.drawing.cadPointCloudAttrs[0].id = 41;
    TransformSelection(st, pcdoc::SimilarityTransform::Translation({3, 4, 0}), pcdoc::EntityOp::Copy, "COPY", true, log);
    REQUIRE(st.drawing.cadPointClouds.size() == 2);
    REQUIRE(st.drawing.cadPointCloudAttrs.size() == 2);
    CheckV3(st.drawing.cadPointClouds[0]->placement.origin, 16.0, 12.0, 0.0);
    CheckV3(st.drawing.cadPointClouds[1]->placement.origin, 19.0, 16.0, 0.0);
    CHECK(st.drawing.cadPointClouds[1]->sourcePath == "scan.e57");
    CHECK(st.drawing.cadPointCloudAttrs[1].id != 41u);
  }
}

TEST_CASE("MIRROR and STRETCH leave a point cloud where it is, as AutoCAD 2025 does", "[issue1700][pointcloud]") {
  AppCommandState st;
  std::vector<std::string> log;
  AddOraclePointCloud(st);
  AddHatch(st, 16.0);
  st.selection.push_back({SelectedEntity::Type::FilledRegion, 0});

  REQUIRE(DispatchByPrimaryForTest("mirror", st, log));
  SubmitLine(st, "0,0", log);
  SubmitLine(st, "0,10", log);
  SubmitLine(st, "y", log);  // erase source: the cloud is not a source, so it stays

  REQUIRE(st.drawing.cadPointClouds.size() == 1);
  CheckV3(st.drawing.cadPointClouds[0]->placement.origin, 16.0, 12.0, 0.0);
  CHECK(st.drawing.cadPointClouds[0]->pointsXyz[0] == Catch::Approx(16.0));
  CHECK(CountLogLines(log, "AutoCAD does not mirror a point cloud") == 1);
  REQUIRE(st.drawing.cadFilledRegions.size() == 1);
  CHECK(st.drawing.cadFilledRegions[0].vertsXyz[0] == Catch::Approx(-16.0));  // the hatch did mirror

  CHECK_FALSE(pcdoc::CheckOpSupport(pcdoc::EntityKind::PointCloud, pcdoc::EntityOp::Stretch).supported);
  CHECK(pcdoc::CheckOpSupport(pcdoc::EntityKind::PointCloud, pcdoc::EntityOp::Array).supported);
  CHECK(pcdoc::CheckOpSupport(pcdoc::EntityKind::PointCloud, pcdoc::EntityOp::Rotate3d).supported);
}

TEST_CASE("ROTATE3D tilts TEXT and a linear dimension, and names the angular ones it leaves in plan (issue #1700)",
          "[issue1700][annotation]") {
  AppCommandState st;
  std::vector<std::string> log;
  CadAnnotation t;
  t.kind = CadAnnotation::Kind::Text;
  t.insX = 16.f;
  t.insY = 12.f;
  t.text = "AB";
  CadAnnotation d;
  d.kind = CadAnnotation::Kind::DimLinear;
  d.dimExt1X = 16.0;
  d.dimExt1Y = 12.0;
  d.dimExt2X = 20.0;
  d.dimExt2Y = 12.0;
  CadAnnotation g;
  g.kind = CadAnnotation::Kind::DimAngular;
  g.dimAngVertexX = 16.0;
  g.dimAngVertexY = 12.0;
  g.dimExt1X = 20.0;
  g.dimExt1Y = 12.0;
  g.dimExt2X = 16.0;
  g.dimExt2Y = 16.0;
  g.dimSignedOffset = 2.0;
  st.drawing.cadAnnotations = {t, d, g};
  st.drawing.cadAnnotationAttrs.resize(3);
  st.selection = {{SelectedEntity::Type::Annotation, 0}, {SelectedEntity::Type::Annotation, 1},
                  {SelectedEntity::Type::Annotation, 2}};
  TransformSelection(st, GoSurvey::Document::SimilarityTransform::RotationAboutAxis({0, 0, 0}, {0, 1, 0}, 3.14159265358979323846 / 2.0),
                     GoSurvey::Document::EntityOp::Rotate3d, "3DROTATE", false, log);
  CHECK(CadAnnotationTilted(st.drawing.cadAnnotations[0]));
  CHECK(st.drawing.cadAnnotations[0].nx == Catch::Approx(1.f));
  CHECK(CadAnnotationTilted(st.drawing.cadAnnotations[1]));  // a linear dimension stands up too
  CHECK(st.drawing.cadAnnotations[2].dimExt1X == Catch::Approx(20.0));  // the angular one stays
  CHECK(CountLogLines(log, "angular dimension(s) excluded") == 1);
}

// E57 point-cloud reader (REQ-172, ADR-042 (d)).
//
// A fixture E57 is written with libE57Format's own Simple Writer rather than committing a binary
// sample to the repo — the acceptance this pins is "N points in, N points out, within REQ-101",
// and the writer/reader pairing is the smallest way to prove that without a real scan on disk.
// Malformed/missing-file refusal is REQ-001's "no partial cloud, no crash" acceptance.

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <E57SimpleData.h>
#include <E57SimpleWriter.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <thread>
#include <vector>

#include "CadCommandsInternal.hpp"
#include "CadCoordinateFrame.hpp"
#include "GoSurvey/PointCloud/Cache.hpp"
#include "io/src/CadPointCloudE57.hpp"

using Catch::Approx;

namespace {

std::filesystem::path TempE57Path(const char *name) {
  return std::filesystem::temp_directory_path() / name;
}

/// On Windows, a file handle libE57Format opened internally can outlive the exception it threw
/// by a few milliseconds (the OS releases the handle asynchronously on process/thread cleanup),
/// so a `remove()` immediately after a refused open can race it. This is a test-cleanup detail,
/// not a production code path — `ReadE57File` never deletes anything.
void RemoveWithRetry(const std::filesystem::path &path) {
  std::error_code ec;
  for (int attempt = 0; attempt < 10; ++attempt) {
    std::filesystem::remove(path, ec);
    if (!ec) return;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
}

/// Adds a scan with `count` points on a line, plus RGB colour, using the vendored writer.
void AddScan(e57::Writer &writer, int count, const e57::RigidBodyTransform &pose,
             const char *guid = "") {
  e57::Data3D header;
  header.pose = pose;
  header.guid = guid;
  header.pointFields.cartesianXField = true;
  header.pointFields.cartesianYField = true;
  header.pointFields.cartesianZField = true;
  header.pointFields.colorRedField = true;
  header.pointFields.colorGreenField = true;
  header.pointFields.colorBlueField = true;
  header.pointCount = static_cast<std::size_t>(count);
  header.colorLimits.colorRedMinimum = 0;
  header.colorLimits.colorRedMaximum = 255;
  header.colorLimits.colorGreenMinimum = 0;
  header.colorLimits.colorGreenMaximum = 255;
  header.colorLimits.colorBlueMinimum = 0;
  header.colorLimits.colorBlueMaximum = 255;

  const std::int64_t scanIndex = writer.NewData3D(header);

  e57::Data3DPointsData_t<double> buffers(header);
  for (int i = 0; i < count; ++i) {
    buffers.cartesianX[i] = static_cast<double>(i);
    buffers.cartesianY[i] = static_cast<double>(i) * 2.0;
    buffers.cartesianZ[i] = static_cast<double>(i) * 3.0;
    buffers.colorRed[i] = static_cast<std::uint16_t>(i % 256);
    buffers.colorGreen[i] = static_cast<std::uint16_t>((i * 2) % 256);
    buffers.colorBlue[i] = static_cast<std::uint16_t>((i * 3) % 256);
  }

  e57::CompressedVectorWriter vectorWriter =
      writer.SetUpData3DPointsData(scanIndex, static_cast<std::size_t>(count), buffers);
  vectorWriter.write(static_cast<std::size_t>(count));
  vectorWriter.close();
}

/// Writes a small E57 with a scan for each of \p poses.
void WriteFixtureE57(const std::filesystem::path &path, int count,
                     const std::vector<e57::RigidBodyTransform> &poses = {e57::RigidBodyTransform::identity()}) {
  e57::Writer writer(path.string(), e57::WriterOptions{});
  for (const e57::RigidBodyTransform &pose : poses) AddScan(writer, count, pose);
  writer.Close();
}

void Attach(AppCommandState &st, const std::filesystem::path &path) {
  std::vector<std::string> log;
  REQUIRE(StartPointCloudImportAsync(st, path.string(), log));
  for (int i = 0; i < 1000 && st.pointCloudImportAsync; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    TickPointCloudImport(st, log);
  }
  REQUIRE_FALSE(st.pointCloudImportAsync);
  REQUIRE_FALSE(st.drawing.cadPointClouds.empty());
}

/// Whether \p cloud has a point at \p x, \p y, \p z of the world.
bool HasPointAt(const AppCommandState &st, const CadPointCloud &cloud, double x, double y, double z) {
  for (std::size_t i = 0; i + 2 < cloud.pointsXyz.size(); i += 3)
    if (std::fabs(cloud.pointsXyz[i] + st.drawing.worldDocumentOriginX - x) < 1e-4 &&
        std::fabs(cloud.pointsXyz[i + 1] + st.drawing.worldDocumentOriginY - y) < 1e-4 && std::fabs(cloud.pointsXyz[i + 2] - z) < 1e-4)
      return true;
  return false;
}

}  // namespace

TEST_CASE("E57 setup catalog locates scanners in the cache frame and associates images by GUID",
          "[pointcloud][e57]") {
  const auto path = TempE57Path("gosurvey_test_setup_images.e57");
  const std::vector<std::uint8_t> imageBytes{1, 2, 3, 4};
  {
    e57::Writer writer(path.string(), e57::WriterOptions{});
    e57::RigidBodyTransform first, second;
    first.translation = {1000, 2000, 5};
    first.rotation = {std::sqrt(0.5), 0, 0, std::sqrt(0.5)};
    second.translation = {1010, 2020, 8};
    AddScan(writer, 2, first, "first");
    AddScan(writer, 2, second, "second");
    AddScan(writer, 2, e57::RigidBodyTransform::identity());
    AddScan(writer, 2, e57::RigidBodyTransform::identity(), "unposed");
    e57::Image2D image;
    image.guid = "panorama";
    image.associatedData3DGuid = "second";
    image.pose.translation = {1025, 2027, 12};
    image.sphericalRepresentation.imageWidth = 4;
    image.sphericalRepresentation.imageHeight = 2;
    image.sphericalRepresentation.pixelWidth = 1.5;
    image.sphericalRepresentation.pixelHeight = 1.5;
    image.sphericalRepresentation.jpegImageSize = imageBytes.size();
    const auto index = writer.NewImage2D(image);
    auto bytes = imageBytes;
    writer.WriteImage2DData(index, e57::ImageJPEG, e57::ProjectionSpherical, bytes.data(), 0, bytes.size());
    image.guid = "unposed-panorama";
    image.associatedData3DGuid = "unposed";
    const auto unposedIndex = writer.NewImage2D(image);
    writer.WriteImage2DData(unposedIndex, e57::ImageJPEG, e57::ProjectionSpherical, bytes.data(), 0, bytes.size());
    writer.Close();
  }

  std::vector<pointcloud_e57::Setup> setups;
  const auto summary = pointcloud_e57::ReadSetups(path.string(), &setups);
  REQUIRE(summary.readable);
  REQUIRE(summary.sourceVersion != 0);
  CHECK(summary.apart);
  REQUIRE(setups.size() == 3);  // An unposed scan with no panorama position is omitted.
  REQUIRE(setups[0].placement);
  CHECK(setups[0].placement->isIdentity());
  CHECK(setups[0].images.empty());
  REQUIRE(setups[1].placement);
  CHECK(setups[1].placement->origin[0] == Approx(20));
  CHECK(setups[1].placement->origin[1] == Approx(-10));
  CHECK(setups[1].placement->origin[2] == Approx(3));
  REQUIRE(setups[1].images.size() == 1);
  CHECK(setups[1].images[0].panorama);
  REQUIRE(setups[1].images[0].panoramaPlacement);
  const auto &panorama = *setups[1].images[0].panoramaPlacement;
  CHECK(panorama.origin[0] == Approx(27));
  CHECK(panorama.origin[1] == Approx(-25));
  CHECK(panorama.origin[2] == Approx(7));
  CHECK_FALSE(setups[2].placement);
  REQUIRE(setups[2].images.size() == 1);
  REQUIRE(setups[2].images[0].panoramaPlacement);
  CHECK(setups[2].images[0].panoramaPlacement->origin[0] == Approx(27));
  CHECK(pointcloud_e57::ReadSetupImage(path.string(), setups[1].images[0], summary.sourceVersion) == imageBytes);
  const std::uint64_t differentVersion = summary.sourceVersion == 1 ? 2 : 1;
  CHECK(pointcloud_e57::ReadSetupImage(path.string(), setups[1].images[0], differentVersion).empty());
  auto wrongImage = setups[1].images[0];
  wrongImage.guid = "changed";
  CHECK(pointcloud_e57::ReadSetupImage(path.string(), wrongImage, summary.sourceVersion).empty());
  RemoveWithRetry(path);
  CHECK(pointcloud_e57::ReadSetupImage(path.string(), setups[1].images[0], summary.sourceVersion).empty());
}

TEST_CASE("ReadE57File: a known-good fixture round-trips point count and XYZ",
          "[pointcloud][e57]") {
  const auto path = TempE57Path("gosurvey_test_fixture_good.e57");
  constexpr int kCount = 500;
  WriteFixtureE57(path, kCount);

  const auto result = pointcloud_e57::ReadE57File(path.string());
  RemoveWithRetry(path);

  REQUIRE(result.ok);
  REQUIRE(result.pointCount() == kCount);
  REQUIRE(result.pointsXyz.size() == static_cast<std::size_t>(kCount) * 3);
  REQUIRE(result.colorsRgb.size() == static_cast<std::size_t>(kCount) * 3);

  // REQ-101 tolerance (±0.002 ft) is far looser than what a lossless double round-trip needs —
  // this is checking the reader did not silently transpose or scale an axis, not measuring noise.
  for (int i = 0; i < kCount; ++i) {
    CHECK(result.pointsXyz[static_cast<std::size_t>(i) * 3 + 0] == Approx(static_cast<double>(i)));
    CHECK(result.pointsXyz[static_cast<std::size_t>(i) * 3 + 1] ==
          Approx(static_cast<double>(i) * 2.0));
    CHECK(result.pointsXyz[static_cast<std::size_t>(i) * 3 + 2] ==
          Approx(static_cast<double>(i) * 3.0));
  }
  CHECK(result.colorsRgb[3] == Approx(1.0f / 255.0f));  // point 1's red channel
}

TEST_CASE("ReadE57File: a truncated/malformed file is refused, not partially imported",
          "[pointcloud][e57]") {
  const auto path = TempE57Path("gosurvey_test_fixture_garbage.e57");
  {
    std::ofstream out(path, std::ios::binary);
    out << "this is not an E57 file, just garbage bytes to force a parse failure 0123456789";
  }

  const auto result = pointcloud_e57::ReadE57File(path.string());
  RemoveWithRetry(path);

  CHECK_FALSE(result.ok);
  CHECK_FALSE(result.errorMessage.empty());
  CHECK(result.pointsXyz.empty());
}

TEST_CASE("ReadE57File: a missing file path is refused without crashing", "[pointcloud][e57]") {
  const auto result = pointcloud_e57::ReadE57File("Z:\\path\\that\\does\\not\\exist.e57");
  CHECK_FALSE(result.ok);
  CHECK_FALSE(result.errorMessage.empty());
  CHECK(result.pointsXyz.empty());
}

TEST_CASE("ReadE57File: an empty path is refused without crashing", "[pointcloud][e57]") {
  const auto result = pointcloud_e57::ReadE57File("");
  CHECK_FALSE(result.ok);
  CHECK_FALSE(result.errorMessage.empty());
}

TEST_CASE("An attached E57 is where its scans stood, in the units of the drawing", "[pointcloud][e57]") {
  const auto path = TempE57Path("gosurvey_test_fixture_poses.e57");
  const auto cache = std::filesystem::path(path.string() + pointcloud_e57::kPlacedCacheSuffix);
  const auto older = std::filesystem::path(path.string() + ".gscloud");
  RemoveWithRetry(cache);
  RemoveWithRetry(older);
  // The second one is turned a quarter to the left. Point i of a scan is at i, 2i, 3i of its own.
  e57::RigidBodyTransform first, second;
  first.translation = {88000.0, 434000.0, 7.0};
  second.translation = {88100.0, 434050.0, 9.0};
  second.rotation = {std::sqrt(0.5), 0.0, 0.0, std::sqrt(0.5)};
  WriteFixtureE57(path, 20, {first, second});
  const double unit = GENERATE(1.0, 1.0 / 0.3048);  // meters, feet

  AppCommandState st;
  st.drawing.drawingInsUnits = unit == 1.0 ? 6 : 2;
  const double unitUsed = unit == 1.0 ? 1.0 : 1.0 / GoSurvey::Core::MetersPerInsUnit(2, CadUsSurveyFoot(st));
  const auto inPlace = [&](const AppCommandState &in, const CadPointCloud &cloud) {
    CHECK(cloud.pointCount() == 40);
    CHECK(HasPointAt(in, cloud, 88010.0 * unitUsed, 434020.0 * unitUsed, 37.0 * unitUsed));
    CHECK(HasPointAt(in, cloud, 88080.0 * unitUsed, 434060.0 * unitUsed, 39.0 * unitUsed));
  };
  Attach(st, path);
  std::vector<pointcloud_e57::Setup> setups;
  const auto catalog = pointcloud_e57::ReadSetups(path.string(), &setups);
  CHECK(catalog.sourceVersion == st.drawing.cadPointClouds.front()->scanVersion);
  inPlace(st, *st.drawing.cadPointClouds.front());
  CHECK(std::fabs(st.drawing.cadPointClouds.front()->placement.origin[1]) < 1000.0);  // near the drawing's own origin
  CHECK(st.pendingZoomExtents);

  // Into a drawing that already keeps its numbers about some other place, and has the scan from before its setups were put in
  // place. Work can be drawn on that one, so it stays as it is, and so does its cache.
  std::filesystem::rename(cache, older);
  auto before = std::make_shared<CadPointCloud>(*st.drawing.cadPointClouds.front());
  before->cloudCachePath = older.string();
  st.drawing.cadPointClouds.front() = before;
  st.pointCloudOpenCaches.clear();
  const auto written = std::filesystem::last_write_time(older);
  st.pendingZoomExtents = false;
  CadCoord::ApplyDocumentOriginRebase(st, 5000.0, 6000.0, nullptr);
  Attach(st, path);
  REQUIRE(st.drawing.cadPointClouds.size() == 2);
  inPlace(st, *st.drawing.cadPointClouds.back());
  CHECK(st.drawing.cadPointClouds.back()->cloudCachePath == cache.string());
  CHECK(st.drawing.cadPointClouds.front()->cloudCachePath == older.string());
  CHECK_FALSE(st.drawing.cadPointClouds.front()->sampleStale);
  CHECK(std::filesystem::last_write_time(older) == written);
  CHECK_FALSE(st.pendingZoomExtents);

  // Undone, the drawing is as empty as it was.
  AppCommandState fresh;
  Attach(fresh, path);
  REQUIRE(fresh.drawing.worldDocumentOriginX != 0.0);
  std::vector<std::string> log;
  DoUndo(fresh, log);
  CHECK(fresh.drawing.cadPointClouds.empty());
  CHECK(fresh.drawing.worldDocumentOriginX == 0.0);

  // While a command holds a point the drawing stays under it.
  AppCommandState busy;
  busy.drawing.drawingInsUnits = st.drawing.drawingInsUnits;
  const auto type = [&](const char *line) {
    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "%s", line);
    ProcessCommandLineSubmit(buf, static_cast<int>(sizeof(buf)), busy, log);
  };
  type("LINE");
  type("1,2");
  Attach(busy, path);
  CHECK(busy.drawing.worldDocumentOriginX == 0.0);
  CHECK_FALSE(busy.pendingZoomExtents);
  CancelActiveCommand(busy, log);
  TickPointCloudImport(busy, log);
  CHECK(busy.drawing.worldDocumentOriginX != 0.0);
  CHECK(busy.pendingZoomExtents);
  inPlace(busy, *busy.drawing.cadPointClouds.back());
  RemoveWithRetry(path);
  RemoveWithRetry(cache);
  RemoveWithRetry(older);
}

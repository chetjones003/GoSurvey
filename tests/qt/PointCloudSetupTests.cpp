#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <E57SimpleWriter.h>

#include "EditorViewport.hpp"
#include "EditorWindow.hpp"

#include <QApplication>
#include <QBuffer>
#include <QComboBox>
#include <QDockWidget>
#include <QListWidget>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollArea>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <cstdio>

TEST_CASE("Clicking an E57 setup visits the placed scanner and shows its embedded image", "[qt][pointcloud-setups]") {
  QStandardPaths::setTestModeEnabled(true);
  QTemporaryDir folder;
  REQUIRE(folder.isValid());
  for (const char* variable : {"APPDATA", "LOCALAPPDATA"}) qputenv(variable, folder.path().toLocal8Bit());
  int argc = 1;
  char name[] = "GoSurveyQtTests";
  char* argv[] = {name, nullptr};
  std::unique_ptr<QApplication> app;
  if (!QApplication::instance()) app = std::make_unique<QApplication>(argc, argv);
  QApplication::setOrganizationName("GoSurveyTests");
  QApplication::setApplicationName("PointCloudSetups");
  const auto path = folder.filePath("setups.e57").toUtf8().toStdString();

  {
    e57::Writer writer(path, e57::WriterOptions{});
    for (int i = 0; i < 2; ++i) {
      e57::Data3D scan;
      scan.guid = i == 0 ? "first" : "second";
      scan.pose.translation = {100.0 + i * 5.0, 200.0, 3.0};
      scan.pointCount = 1;
      scan.pointFields.cartesianXField = true;
      scan.pointFields.cartesianYField = true;
      scan.pointFields.cartesianZField = true;
      const auto index = writer.NewData3D(scan);
      e57::Data3DPointsData_t<double> points(scan);
      points.cartesianX[0] = points.cartesianY[0] = points.cartesianZ[0] = 1;
      auto stream = writer.SetUpData3DPointsData(index, 1, points);
      stream.write(1);
      stream.close();
    }

    QImage photo(8, 4, QImage::Format_RGB32);
    photo.fill(Qt::yellow);
    QBuffer buffer;
    REQUIRE(buffer.open(QIODevice::WriteOnly));
    REQUIRE(photo.save(&buffer, "PNG"));
    auto png = buffer.data();
    e57::Image2D image;
    image.guid = "photo";
    image.associatedData3DGuid = "second";
    image.visualReferenceRepresentation.imageWidth = photo.width();
    image.visualReferenceRepresentation.imageHeight = photo.height();
    image.visualReferenceRepresentation.pngImageSize = png.size();
    const auto index = writer.NewImage2D(image);
    REQUIRE(writer.WriteImage2DData(index, e57::ImagePNG, e57::ProjectionVisual, png.data(), 0, png.size()) == png.size());
    writer.Close();
  }

  EditorWindow window;
  window.resize(1200, 800);
  auto& state = window.State();
  std::snprintf(state.defaultDrawingTemplatePathUtf8, sizeof(state.defaultDrawingTemplatePathUtf8),
                "%s", GOSURVEY_DEFAULT_TEMPLATE);
  window.Submit("NEW");
  REQUIRE(state.activeDrawingIdx > 0);

  auto cloud = std::make_shared<CadPointCloud>();
  cloud->sourcePath = path;
  cloud->cloudCachePath = path + ".gscloud.setups.gscloud";
  cloud->placement = {{10, 20, 2}, {0, 3, 0}, {-3, 0, 0}, {0, 0, 3}};
  state.drawing.cadPointClouds.push_back(cloud);
  state.viewportPanX = 10;
  state.viewportPanY = 35;
  state.viewportZoom = 1;
  const Camera overview = CadViewCamera(state);

  window.show();
  window.Submit("POINTCLOUDSETUPS");
  QCoreApplication::processEvents();
  auto* dock = window.findChild<QDockWidget*>("scannerSetupsDock");
  REQUIRE(dock);
  auto* setups = dock->findChild<QListWidget*>();
  REQUIRE(setups);
  REQUIRE(setups->count() == 2);
  auto* viewport = static_cast<EditorViewport*>(window.findChild<QOpenGLWidget*>());
  REQUIRE(viewport);
  const QPointF center = viewport->rect().center();
  const QPointF global = viewport->mapToGlobal(center.toPoint());
  QMouseEvent press(QEvent::MouseButtonPress, center, global, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
  QMouseEvent release(QEvent::MouseButtonRelease, center, global, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
  QApplication::sendEvent(viewport, &press);
  QApplication::sendEvent(viewport, &release);

  REQUIRE(setups->currentRow() == 1);
  CHECK(dock->findChild<QComboBox*>()->count() == 1);
  const auto* image = dock->findChild<QScrollArea*>();
  REQUIRE(image);
  CHECK(image->isVisible());
  const Camera camera = CadViewCamera(state);
  REQUIRE(camera.projection == Camera::Projection::Perspective);
  const auto eye = camera.ScreenRay(center.x(), center.y(), viewport->width(), viewport->height()).origin;
  CHECK(eye.x == Catch::Approx(10));
  CHECK(eye.y == Catch::Approx(35));
  CHECK(eye.z == Catch::Approx(2));

  state.viewportPanX += 100;
  setups->itemClicked(setups->currentItem());
  CHECK(CadViewCamera(state).targetX == Catch::Approx(camera.targetX));

  dock->findChild<QPushButton*>()->click();
  CHECK(CadViewCamera(state).projection == overview.projection);
  CHECK(CadViewCamera(state).targetY == overview.targetY);

  auto staleCloud = std::make_shared<CadPointCloud>(*cloud);
  staleCloud->scanVersion = 1;  // No longer the version of the source E57.
  state.drawing.cadPointClouds[0] = staleCloud;
  window.Submit("POINTCLOUDSETUPS");
  CHECK(setups->count() == 0);
}

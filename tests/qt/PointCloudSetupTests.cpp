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
#include <QTemporaryDir>

TEST_CASE("Clicking an E57 setup visits the placed scanner and shows its embedded image", "[qt][pointcloud-setups]") {
  int argc = 1;
  char name[] = "GoSurveyQtTests";
  char* argv[] = {name, nullptr};
  std::unique_ptr<QApplication> app;
  if (!QApplication::instance()) app = std::make_unique<QApplication>(argc, argv);
  QTemporaryDir folder;
  REQUIRE(folder.isValid());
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
  window.Submit("NEW");
  auto& state = window.State();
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
  REQUIRE(dock->findChild<QListWidget*>()->count() == 2);
  auto* viewport = static_cast<EditorViewport*>(window.findChild<QOpenGLWidget*>());
  REQUIRE(viewport);
  const QPointF center = viewport->rect().center();
  const QPointF global = viewport->mapToGlobal(center.toPoint());
  QMouseEvent press(QEvent::MouseButtonPress, center, global, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
  QMouseEvent release(QEvent::MouseButtonRelease, center, global, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
  QApplication::sendEvent(viewport, &press);
  QApplication::sendEvent(viewport, &release);

  CHECK(dock->findChild<QListWidget*>()->currentRow() == 1);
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

  dock->findChild<QPushButton*>()->click();
  CHECK(CadViewCamera(state).projection == overview.projection);
  CHECK(CadViewCamera(state).targetY == overview.targetY);
}

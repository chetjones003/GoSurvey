#include "app/ScannerSetups.hpp"

#include <GoSurvey/IO/E57Setups.hpp>
#include <GoSurvey/Qt/EditorViewport.hpp>

#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QDockWidget>
#include <QFileInfo>
#include <QImageReader>
#include <QLabel>
#include <QLineF>
#include <QListWidget>
#include <QMainWindow>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStringList>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <map>

namespace {

constexpr double kMarkerRadius = 8.0;
constexpr double kPanoramaMarkerRadius = 3.5;
constexpr double kRadians = 0.017453292519943295;

class SetupImageView final : public QScrollArea {
public:
  explicit SetupImageView(QWidget* parent) : QScrollArea(parent), m_Label(new QLabel) {
    setAlignment(Qt::AlignCenter);
    setWidget(m_Label);
    m_Label->setScaledContents(true);
    m_Label->resize(0, 0);
  }

  void SetImage(QPixmap image) {
    m_Size = image.size();
    m_Label->setPixmap(std::move(image));
    FitImage();
  }

  void SetFullSize(bool fullSize) {
    m_FullSize = fullSize;
    FitImage();
  }

protected:
  void resizeEvent(QResizeEvent* event) override {
    QScrollArea::resizeEvent(event);
    FitImage();
  }

private:
  void FitImage() {
    QSize size = m_Size.expandedTo(QSize(0, 0));
    if (!m_FullSize && (size.width() > viewport()->width() || size.height() > viewport()->height()))
      size.scale(maximumViewportSize(), Qt::KeepAspectRatio);
    m_Label->resize(size);
  }

  QLabel* m_Label;
  QSize m_Size{0, 0};
  bool m_FullSize = false;
};

struct SetupCatalog {
  pointcloud_e57::Setups summary;
  std::vector<pointcloud_e57::Setup> setups;
};

struct SetupRow {
  std::size_t cloudIndex;
  const pointcloud_e57::Setup* setup;
  std::uint64_t sourceVersion;
  int scanRow;
  int imageIndex = -1;
};

class ScannerSetupsDock final : public QDockWidget {
public:
  ScannerSetupsDock(AppCommandState& state, EditorViewport& viewport, std::function<void()> refresh, QWidget* parent)
      : QDockWidget("Scanner Setups", parent), m_State(state), m_Viewport(viewport), m_Refresh(std::move(refresh)) {
    setObjectName("scannerSetupsDock");
    setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    auto* contents = new QWidget(this);
    auto* layout = new QVBoxLayout(contents);
    m_Status = new QLabel(contents);
    m_Status->setWordWrap(true);
    layout->addWidget(m_Status);
    m_List = new QListWidget(contents);
    m_List->setAccessibleName("Scanner setups");
    m_List->setTextElideMode(Qt::ElideMiddle);
    layout->addWidget(m_List, 1);
    m_OverviewButton = new QPushButton("Return to overview", contents);
    m_OverviewButton->setEnabled(false);
    layout->addWidget(m_OverviewButton);
    m_Images = new QComboBox(contents);
    m_Images->setAccessibleName("Setup image");
    layout->addWidget(m_Images);
    m_FullSize = new QCheckBox("Actual size", contents);
    layout->addWidget(m_FullSize);
    m_ImageStatus = new QLabel(contents);
    m_ImageStatus->setWordWrap(true);
    layout->addWidget(m_ImageStatus);
    m_Image = new SetupImageView(contents);
    layout->addWidget(m_Image, 2);
    setWidget(contents);
    contents->setMinimumWidth(270);

    connect(m_List, &QListWidget::currentRowChanged, this, [this](int row) { OpenSetup(row); });
    const auto visitItem = [this](QListWidgetItem* item) { VisitSetup(m_List->row(item)); };
    connect(m_List, &QListWidget::itemClicked, this, visitItem);
    connect(m_List, &QListWidget::itemActivated, this, visitItem);
    connect(m_Images, &QComboBox::activated, this, [this](int index) { SelectImage(index); });
    connect(m_FullSize, &QCheckBox::toggled, m_Image, &SetupImageView::SetFullSize);
    connect(m_OverviewButton, &QPushButton::clicked, this, [this] {
      if (m_Overview && CanNavigate()) {
        ApplyCamera(*m_Overview);
        m_Overview.reset();
        m_OverviewButton->setEnabled(false);
        m_List->setCurrentRow(-1);
      }
    });
    m_Viewport.setupMarkerClicked = [this](int row) {
      m_List->setCurrentRow(row);
      VisitSetup(row);
    };
    connect(this, &QDockWidget::visibilityChanged, this, [this](bool visible) {
      if (visible) Sync(true);
      else m_Viewport.SetSetupMarkers({});
    });
  }

  void Reload() {
    m_Catalogs.clear();
    Sync(true);
  }

  void Sync(bool force = false) {
    if (!isVisible()) return;
    const auto uid = DrawingUid();
    const bool inModel = uid != 0 && m_State.activeSpaceIndex == kModelSpaceIndex;
    std::vector<std::shared_ptr<const CadPointCloud>> clouds;
    if (inModel) {
      clouds.resize(m_State.drawing.cadPointClouds.size());
      for (std::size_t i = 0; i < clouds.size(); ++i)
        if (PointCloudVisible(m_State, i)) clouds[i] = m_State.drawing.cadPointClouds[i];
    }
    if (!force && m_DrawingUid == uid && m_InModel == inModel && m_Clouds == clouds) return;
    if (m_DrawingUid != uid) {
      m_Overview.reset();
      m_OverviewButton->setEnabled(false);
      m_Catalogs.clear();
    }
    m_DrawingUid = uid;
    m_InModel = inModel;
    m_OverviewButton->setEnabled(inModel && m_Overview.has_value());
    m_Clouds = std::move(clouds);
    m_Rows.clear();
    const QSignalBlocker block(m_List);
    m_List->clear();
    std::vector<EditorViewport::SetupMarker> markers;
    QStringList unavailable;
    for (std::size_t i = 0; i < m_Clouds.size(); ++i) {
      const auto& cloud = m_Clouds[i];
      if (!cloud) continue;
      const QFileInfo source(QString::fromUtf8(cloud->sourcePath.c_str()));
      if (source.suffix().compare("e57", Qt::CaseInsensitive) != 0) continue;
      auto [catalog, inserted] = m_Catalogs.try_emplace({cloud->sourcePath, cloud->scanVersion});
      if (inserted)
        catalog->second.summary = pointcloud_e57::ReadSetups(cloud->sourcePath, &catalog->second.setups);
      const auto& [summary, setups] = catalog->second;
      if (!summary.readable) {
        unavailable.append(tr("%1: source E57 could not be read.").arg(source.fileName()));
      } else if (cloud->scanVersion != 0 && summary.sourceVersion != cloud->scanVersion) {
        unavailable.append(tr("%1: the source E57 has changed. Reattach it to browse its setups.").arg(source.fileName()));
      } else if (summary.apart && !pointcloud_e57::IsPlacedCache(cloud->cloudCachePath)) {
        unavailable.append(tr("%1: reattach this E57 to browse its registered setups.").arg(source.fileName()));
      } else {
        for (const auto& setup : setups) {
          const QString name = setup.name.empty() ? (setup.placement ? tr("Setup %1") : tr("Scan %1")).arg(setup.number)
                                                  : QString::fromUtf8(setup.name.c_str());
          auto* item = new QListWidgetItem(tr("%1 · %2").arg(source.fileName(), name), m_List);
          item->setToolTip(item->text());
          const int scanRow = static_cast<int>(m_Rows.size());
          m_Rows.push_back({i, &setup, summary.sourceVersion, scanRow});
          if (setup.placement) {
            const auto& p = setup.placement->origin;
            markers.push_back({scanRow, i, cloud, {p[0], p[1], p[2]}});
          }
          for (std::size_t imageIndex = 0; imageIndex < setup.images.size(); ++imageIndex) {
            const auto& image = setup.images[imageIndex];
            if (!image.panoramaPlacement) continue;
            const QString label = image.name.empty() ? tr("Panorama %1").arg(imageIndex + 1)
                                                     : tr("Panorama · %1").arg(QString::fromUtf8(image.name.c_str()));
            auto* capture = new QListWidgetItem(QStringLiteral("    ") + label, m_List);
            capture->setToolTip(tr("%1 · %2").arg(name, label));
            const int row = static_cast<int>(m_Rows.size());
            m_Rows.push_back({i, &setup, summary.sourceVersion, scanRow, static_cast<int>(imageIndex)});
            const auto& position = image.panoramaPlacement->origin;
            markers.push_back({row, i, cloud, {position[0], position[1], position[2]}, true});
          }
        }
      }
    }
    m_Viewport.SetSetupMarkers(std::move(markers));
    OpenSetup(-1);
    if (!inModel)
      m_Status->setText("Switch to Model space to browse scanner setups.");
    else if (!unavailable.isEmpty())
      m_Status->setText(unavailable.join('\n'));
    else if (m_Rows.empty())
      m_Status->setText("No recorded scanner positions in the visible E57 clouds.");
    else
      m_Status->clear();
    m_Status->setVisible(!m_Status->text().isEmpty());
  }

private:
  std::uint32_t DrawingUid() const {
    const int index = m_State.activeDrawingIdx;
    return index > 0 && static_cast<std::size_t>(index) < m_State.drawingTabs.size()
        ? m_State.drawingTabs[index].uid : 0;
  }

  bool CanNavigate() const {
    return DrawingUid() == m_DrawingUid && m_InModel && m_State.activeSpaceIndex == kModelSpaceIndex &&
           m_State.active == AppCommandState::Kind::None && !m_Viewport.pointPick;
  }

  void ApplyCamera(const Camera& camera) {
    m_Viewport.SetModelCamera(camera);
    m_Refresh();
  }

  void GoToSetup(const CadPointCloud& cloud, const pointcloud::Placement& pose) {
    if (!CanNavigate() || !cloud.placement.isSimilarity()) return;
    if (!m_Overview) {
      m_Overview = CadViewCamera(m_State);
      m_OverviewButton->setEnabled(true);
    }
    double eye[3], axis[3];
    cloud.placement.toDrawing(pose.origin[0], pose.origin[1], pose.origin[2], eye);
    cloud.placement.directionToDrawing(pose.xAxis[0], pose.xAxis[1], pose.xAxis[2], axis);
    const auto forward = ray3d::Normalize({axis[0], axis[1], axis[2]});
    Camera camera;
    camera.azimuthDeg = static_cast<float>(std::atan2(forward.x, forward.y) / kRadians);
    if (camera.azimuthDeg < 0.f) camera.azimuthDeg += 360.f;
    camera.elevationDeg = static_cast<float>(-std::asin(std::clamp(forward.z, -1.0, 1.0)) / kRadians);
    camera.projection = Camera::Projection::Perspective;
    camera.fovDeg = 65.f;
    const double desiredDistance = 10.0 * cloud.placement.scale();
    const double halfFovTangent = std::tan(0.5 * camera.fovDeg * kRadians);
    camera.orthoHalfH = static_cast<float>(std::clamp(desiredDistance * halfFovTangent, 0.01, 1.e6));
    // The viewport's perspective camera derives its eye from the target and view scale.
    const double distance = camera.orthoHalfH / halfFovTangent;
    const auto viewForward = camera.ForwardWorld();
    camera.targetX = eye[0] + distance * viewForward.x;
    camera.targetY = eye[1] + distance * viewForward.y;
    camera.targetZ = eye[2] + distance * viewForward.z;
    ApplyCamera(camera);
  }

  const SetupRow* CurrentSetup(int row) const {
    if (!m_InModel || DrawingUid() != m_DrawingUid || m_State.activeSpaceIndex != kModelSpaceIndex ||
        row < 0 || static_cast<std::size_t>(row) >= m_Rows.size()) return nullptr;
    const auto& entry = m_Rows[row];
    if (!PointCloudVisible(m_State, entry.cloudIndex) ||
        m_State.drawing.cadPointClouds[entry.cloudIndex] != m_Clouds[entry.cloudIndex]) return nullptr;
    return &entry;
  }

  void VisitSetup(int row) {
    if (const auto* entry = CurrentSetup(row)) {
      const auto& pose = entry->imageIndex < 0 ? entry->setup->placement
          : entry->setup->images[entry->imageIndex].panoramaPlacement;
      if (pose) GoToSetup(*m_Clouds[entry->cloudIndex], *pose);
    }
  }

  void OpenSetup(int row) {
    const QSignalBlocker block(m_Images);
    m_Images->clear();
    if (const auto* entry = CurrentSetup(row)) {
      int number = 0;
      for (const auto& image : entry->setup->images) {
        ++number;
        const QString type = image.panorama ? tr("Panorama") : tr("Photo");
        m_Images->addItem(image.name.empty() ? tr("%1 %2").arg(type).arg(number)
                                             : tr("%1 · %2").arg(type, QString::fromUtf8(image.name.c_str())));
      }
      if (entry->imageIndex >= 0) m_Images->setCurrentIndex(entry->imageIndex);
    }
    m_Images->setVisible(m_Images->count() > 0);
    OpenImage(m_Images->currentIndex());
  }

  void SelectImage(int index) {
    const auto* entry = CurrentSetup(m_List->currentRow());
    if (!entry || index < 0) return;
    int row = entry->scanRow;
    for (int i = row + 1; i < static_cast<int>(m_Rows.size()) && m_Rows[i].scanRow == entry->scanRow; ++i) {
      if (m_Rows[i].imageIndex != index) continue;
      row = i;
      break;
    }
    {
      const QSignalBlocker block(m_List);
      m_List->setCurrentRow(row);
    }
    if (m_Rows[row].imageIndex >= 0) VisitSetup(row);
    OpenImage(index);
  }

  void OpenImage(int index) {
    QPixmap pixmap;
    QString message;
    if (const auto* entry = CurrentSetup(m_List->currentRow())) {
      if (index < 0) {
        message = "This setup has no linked images.";
      } else if (static_cast<std::size_t>(index) < entry->setup->images.size()) {
        const auto bytes = pointcloud_e57::ReadSetupImage(m_Clouds[entry->cloudIndex]->sourcePath,
                                                        entry->setup->images[index], entry->sourceVersion);
        QBuffer buffer;
        buffer.setData(QByteArray::fromRawData(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&buffer);
        const QSize size = reader.size();
        constexpr QSize kImageLimit(8192, 4096);
        if (size.width() > kImageLimit.width() || size.height() > kImageLimit.height())
          reader.setScaledSize(size.scaled(kImageLimit, Qt::KeepAspectRatio));
        pixmap = QPixmap::fromImage(reader.read());
        if (pixmap.isNull()) message = "The embedded image could not be opened.";
      }
    }
    m_Image->setVisible(!pixmap.isNull());
    m_FullSize->setVisible(!pixmap.isNull());
    m_Image->SetImage(std::move(pixmap));
    m_ImageStatus->setText(message);
    m_ImageStatus->setVisible(!message.isEmpty());
  }

  AppCommandState& m_State;
  EditorViewport& m_Viewport;
  std::function<void()> m_Refresh;
  QLabel* m_Status;
  QListWidget* m_List;
  QPushButton* m_OverviewButton;
  QComboBox* m_Images;
  QCheckBox* m_FullSize;
  QLabel* m_ImageStatus;
  SetupImageView* m_Image;
  std::uint32_t m_DrawingUid = 0;
  bool m_InModel = false;
  std::optional<Camera> m_Overview;
  std::vector<std::shared_ptr<const CadPointCloud>> m_Clouds;
  std::map<std::pair<std::string, std::uint64_t>, SetupCatalog> m_Catalogs;
  std::vector<SetupRow> m_Rows;
};

}  // namespace

void ShowScannerSetups(QMainWindow& window, AppCommandState& state, EditorViewport& viewport,
                       std::function<void()> refresh) {
  if (auto* dock = window.findChild<QDockWidget*>("scannerSetupsDock")) {
    static_cast<ScannerSetupsDock*>(dock)->Reload();
    dock->show();
    dock->raise();
    return;
  }
  auto* dock = new ScannerSetupsDock(state, viewport, std::move(refresh), &window);
  window.addDockWidget(Qt::RightDockWidgetArea, dock);
  dock->show();
}

void SyncScannerSetups(QMainWindow& window) {
  if (auto* dock = window.findChild<QDockWidget*>("scannerSetupsDock"))
    static_cast<ScannerSetupsDock*>(dock)->Sync();
}

void EditorViewport::SetSetupMarkers(std::vector<SetupMarker> markers) {
  m_SetupMarkers = std::move(markers);
  m_PressedSetupMarker = -1;
  update();
}

void EditorViewport::SetModelCamera(const Camera& camera) {
  CancelPanZoomAnimation(false);
  m_State.viewAnimActive = false;
  m_State.viewportPanX = camera.targetX;
  m_State.viewportPanY = camera.targetY;
  m_State.viewportPanZ = camera.targetZ;
  m_State.viewportAzimuthDeg = camera.azimuthDeg;
  m_State.viewportElevationDeg = camera.elevationDeg;
  m_State.viewportRollDeg = camera.rollDeg;
  m_State.viewportProjection = camera.projection;
  m_State.viewportFovDeg = camera.fovDeg;
  m_State.viewportZoom = 50.f / camera.orthoHalfH;
  NoteCameraShown();
  update();
}

std::optional<QPointF> EditorViewport::SetupMarkerScreenPosition(const SetupMarker& marker, const Camera& camera) const {
  const auto cloud = marker.cloud.lock();
  if (!cloud || !PointCloudVisible(m_State, marker.cloudIndex) || m_State.drawing.cadPointClouds[marker.cloudIndex] != cloud)
    return std::nullopt;
  const auto& p = marker.cachePosition;
  double xyz[3];
  cloud->placement.toDrawing(p.x, p.y, p.z, xyz);
  double x = 0, y = 0, depth = 0;
  camera.WorldToScreen(xyz[0], xyz[1], xyz[2], width(), height(), &x, &y, &depth);
  if (camera.projection == Camera::Projection::Perspective) {
    const double distance = camera.orthoHalfH / std::tan(0.5 * camera.fovDeg * kRadians);
    if (depth > 1.e29 || depth + distance <= distance * 0.01) return std::nullopt;
  }
  const QPointF position(x, y);
  if (!QRectF(rect()).contains(position)) return std::nullopt;
  return position;
}

void EditorViewport::DrawSetupMarkers(QPainter& painter) const {
  if (m_SetupMarkers.empty() || m_State.activeSpaceIndex != kModelSpaceIndex) return;
  const Camera camera = CadViewCamera(m_State);
  painter.save();
  for (const auto& marker : m_SetupMarkers) {
    const auto position = SetupMarkerScreenPosition(marker, camera);
    if (!position) continue;
    painter.setBrush(marker.panorama ? QColor("#68d7fa") : QColor("#f8c761"));
    painter.setPen(QPen(QColor("#292317"), marker.panorama ? 1.0 : 1.5));
    const double radius = marker.panorama ? kPanoramaMarkerRadius : kMarkerRadius;
    painter.drawEllipse(*position, radius, radius);
    if (!marker.panorama) {
      painter.setBrush(QColor("#292317"));
      painter.drawEllipse(*position, 2.4, 2.4);
    }
  }
  painter.restore();
}

int EditorViewport::SetupMarkerAt(QPointF position) const {
  if (m_SetupMarkers.empty() || m_State.activeSpaceIndex != kModelSpaceIndex) return -1;
  const Camera camera = CadViewCamera(m_State);
  int closest = -1;
  double distance = kMarkerRadius;
  for (const auto& marker : m_SetupMarkers) {
    const auto screen = SetupMarkerScreenPosition(marker, camera);
    if (!screen) continue;
    const double candidate = QLineF(position, *screen).length();
    const double radius = marker.panorama ? kPanoramaMarkerRadius + 2.0 : kMarkerRadius;
    if (candidate <= radius && candidate <= distance) {
      distance = candidate;
      closest = marker.row;
    }
  }
  return closest;
}

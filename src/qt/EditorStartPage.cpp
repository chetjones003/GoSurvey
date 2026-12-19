#include "EditorWindow.hpp"
#include "RecentDrawings.hpp"
#include "QtTheme.hpp"
#include "TopographicArtwork.hpp"
#include "Project.hpp"
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDebug>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QStackedWidget>
#include <QStyle>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <exception>
#include <filesystem>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace {

class TopographicStartBody final : public QWidget {
 public:
  explicit TopographicStartBody(QWidget* parent = nullptr) : QWidget(parent) {}

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    const bool dark = !qApp->property("cadLightTheme").toBool();
    painter.fillRect(rect(), QColor(QtNeutral(dark, 2, 2)));
    if (!dark) return;
    const qreal cornerWidth = width() * .35;
    const qreal cornerHeight = cornerWidth * 220.0 / 300.0;
    qtArtwork::DrawTerrainContours(painter,
        QRectF(width() - cornerWidth, -cornerHeight * .30, cornerWidth, cornerHeight), true, .70);
    qtArtwork::DrawTerrainContours(painter,
        QRectF(0, height() - cornerHeight, cornerWidth, cornerHeight), false, .75);
  }

};

enum class StartActionIcon { NewDrawing, OpenDrawing, NewProject, OpenProject };

QIcon StartActionGlyph(StartActionIcon action) {
  QIcon icon;
  const bool folder = action == StartActionIcon::NewProject || action == StartActionIcon::OpenProject;
  const bool create = action == StartActionIcon::NewDrawing || action == StartActionIcon::NewProject;
  for (int scale : {1, 2, 3}) {
    QPixmap pixmap(20 * scale, 20 * scale);
    pixmap.setDevicePixelRatio(scale);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(action == StartActionIcon::NewDrawing ? QColor(Qt::white) : QColor("#6394aa"),
                        1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    QPainterPath outline;
    if (folder) {
      outline.moveTo(2.5, 15.5);
      outline.lineTo(2.5, 5.5);
      outline.lineTo(7.5, 5.5);
      outline.lineTo(9, 7);
      outline.lineTo(17.5, 7);
      outline.lineTo(17.5, 15.5);
    } else {
      outline.moveTo(4.5, 17.5);
      outline.lineTo(4.5, 2.5);
      outline.lineTo(11.5, 2.5);
      outline.lineTo(15.5, 6.5);
      outline.lineTo(15.5, 17.5);
    }
    outline.closeSubpath();
    painter.drawPath(outline);
    if (!folder) painter.drawPolyline(QPolygonF{QPointF(11.5, 2.5), QPointF(11.5, 6.5), QPointF(15.5, 6.5)});
    const qreal y = folder ? 11.5 : 12.5;
    painter.drawLine(QPointF(7.5, y), QPointF(12.5, y));
    if (create)
      painter.drawLine(QPointF(10, y - 2.5), QPointF(10, y + 2.5));
    else
      painter.drawPolyline(QPolygonF{QPointF(10.5, y - 2), QPointF(12.5, y), QPointF(10.5, y + 2)});
    painter.end();
    icon.addPixmap(pixmap);
  }
  return icon;
}

class StartHero final : public QWidget {
public:
  explicit StartHero(QWidget* parent) : QWidget(parent) {}

protected:
  void paintEvent(QPaintEvent*) override {
    const bool dark = !qApp->property("cadLightTheme").toBool();
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF frame = QRectF(rect()).adjusted(.5, .5, -.5, -.5);
    QPainterPath outline;
    outline.addRoundedRect(frame, 15, 15);
    QLinearGradient surface(frame.topLeft(), frame.topRight());
    const QColor base(QtNeutral(dark, 4, 1));
    surface.setColorAt(0, base);
    surface.setColorAt(.64, base);
    surface.setColorAt(1, QColor(dark ? "#1b3942" : "#d6e7e8"));
    painter.fillPath(outline, surface);
    painter.save();
    painter.setClipPath(outline);
    const int mapWidth = qMin(620, width() * 48 / 100);
    const QRectF map(width() - mapWidth, 0, mapWidth, height());
    painter.setPen(QColor(119, 162, 175, 34));
    for (int x = width() - 28; x > map.left(); x -= 28) painter.drawLine(x, 0, x, height());
    for (int y = 20; y < height(); y += 28)
      painter.drawLine(QPointF(map.left(), y), QPointF(width(), y));
    qtArtwork::DrawTerrainContours(painter, map.adjusted(0, -mapWidth * .26, 0, mapWidth * .27), true, .93);
    QLinearGradient fade(map.left(), 0, map.left() + map.width() * .45, 0);
    fade.setColorAt(0, base);
    fade.setColorAt(1, Qt::transparent);
    painter.fillRect(map, fade);
    painter.restore();
    painter.setPen(QColor(QtNeutral(dark, 7, 5)));
    painter.drawPath(outline);
  }
};

class RecentDrawingShelf final : public QWidget {
public:
  explicit RecentDrawingShelf(QWidget* parent) : QWidget(parent) {}

  void SetColumns(bool cards) {
    auto* grid = static_cast<QGridLayout*>(layout());
    const int columns = cards ? std::clamp((width() + 12) / 228, 1, 3) : 1;
    if (!grid || m_Columns == columns) return;
    m_Columns = columns;
    std::vector<QWidget*> items;
    while (auto* item = grid->takeAt(0)) {
      items.push_back(item->widget());
      delete item;
    }
    for (int column = 0; column < 3; ++column) grid->setColumnStretch(column, column < columns ? 1 : 0);
    if (items.size() == 1 && items.front()->objectName() == "recentDrawingEmptyState") {
      grid->addWidget(items.front(), 0, 0, 1, columns);
    } else {
      for (std::size_t index = 0; index < items.size(); ++index)
        grid->addWidget(items[index], int(index) / columns, int(index) % columns);
    }
  }

  void SetCardView(bool cards) {
    m_Cards = cards;
    m_Columns = 0;
    SetColumns(cards);
  }

protected:
  void resizeEvent(QResizeEvent* event) override {
    QWidget::resizeEvent(event);
    SetColumns(m_Cards);
  }

private:
  bool m_Cards = true;
  int m_Columns = 0;
};

QPixmap FitRecentDrawingPreview(const QImage& source, const QSize& bounds, qreal deviceScale) {
  if (source.isNull() || bounds.isEmpty()) return {};
  const QSize target = source.size().scaled(bounds * deviceScale, Qt::KeepAspectRatio);
  if (target.isEmpty()) return {};
  QImage preview = source.scaled(target, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
  const QRgb background = source.pixel(0, 0);
  if (qGray(background) < 80) {
    const QImage pixels = source.convertToFormat(QImage::Format_RGB32);
    preview = preview.convertToFormat(QImage::Format_RGB32);
    const auto contrast = [background](QRgb pixel) {
      return std::max({std::abs(qRed(pixel) - qRed(background)), std::abs(qGreen(pixel) - qGreen(background)),
                       std::abs(qBlue(pixel) - qBlue(background))});
    };
    for (int y = 0; y < target.height(); ++y) {
      const int beginY = y * pixels.height() / target.height();
      const int endY = std::max(beginY + 1, (y + 1) * pixels.height() / target.height());
      for (int x = 0; x < target.width(); ++x) {
        const int beginX = x * pixels.width() / target.width();
        const int endX = std::max(beginX + 1, (x + 1) * pixels.width() / target.width());
        QRgb stroke = preview.pixel(x, y);
        int peakContrast = contrast(stroke);
        if (peakContrast >= 80) continue;  // Already readable at the display size.
        // Thin CAD strokes can disappear when a thumbnail is averaged down to card or list size.
        for (int sy = beginY; sy < endY; ++sy) {
          const auto* row = reinterpret_cast<const QRgb*>(pixels.constScanLine(sy));
          for (int sx = beginX; sx < endX; ++sx) {
            const int candidate = contrast(row[sx]);
            if (candidate > peakContrast) {
              peakContrast = candidate;
              stroke = row[sx];
            }
          }
        }
        if (peakContrast < 14) continue;  // Keep the low-contrast drafting grid subdued.
        const int gray = qGray(stroke);
        const int lift = std::clamp((peakContrast - 13) * 4, 0, 104 - std::min(gray, 104));
        const auto brighten = [gray, lift](int channel) {
          return channel + (255 - channel) * lift / std::max(1, 255 - gray);
        };
        preview.setPixel(x, y, qRgb(brighten(qRed(stroke)), brighten(qGreen(stroke)), brighten(qBlue(stroke))));
      }
    }
  }
  QPixmap pixmap = QPixmap::fromImage(preview);
  pixmap.setDevicePixelRatio(deviceScale);
  return pixmap;
}

class RecentDrawingPreview final : public QWidget {
public:
  RecentDrawingPreview(const QImage& image, QWidget* parent) : QWidget(parent), m_Image(image) {
    setFixedHeight(116);
    setAttribute(Qt::WA_TransparentForMouseEvents);
  }

protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    QPainterPath clip;
    clip.addRoundedRect(QRectF(rect()), 7, 7);
    painter.setClipPath(clip);
    const bool dark = !qApp->property("cadLightTheme").toBool();
    painter.fillRect(rect(), QColor(QtNeutral(dark, 1, 3)));
    if (m_RenderedBounds != size() || m_Rendered.devicePixelRatio() != devicePixelRatioF()) {
      m_Rendered = FitRecentDrawingPreview(m_Image, size(), devicePixelRatioF());
      m_RenderedBounds = size();
    }
    const QSize fitted = m_Rendered.deviceIndependentSize().toSize();
    QRect dest(QPoint(), fitted);
    dest.moveCenter(rect().center());
    painter.drawPixmap(dest, m_Rendered);
  }

private:
  QImage m_Image;
  QPixmap m_Rendered;
  QSize m_RenderedBounds;
};

template <typename Action>
void RunUiActionSafely(Action&& action) noexcept {
  try {
    std::forward<Action>(action)();
  } catch (const std::exception& error) {
    qWarning() << "Recent item action failed:" << error.what();
  } catch (...) {
    qWarning() << "Recent item action failed with an unknown exception.";
  }
}

QString DrawingProjectTag(const QString& drawingPath) {
  const auto found = gsproj::FindProjectFor(std::filesystem::path(drawingPath.toStdWString()));
  if (found.state == gsproj::FindState::Damaged) return "Project (damaged)";
  if (found.state != gsproj::FindState::Found) return "Standalone";
  gsproj::Project project;
  return gsproj::Load(found.file, &project, nullptr) ? QString::fromUtf8(project.name.c_str()) : "Project";
}

} // namespace

bool EditorWindow::HasVisibleDrawingPreview(const QImage& image) {
  if (image.isNull()) return false;
  const QRgb background = image.pixel(0, 0);
  // A line may occupy only a few pixels. Judge it against the canvas tone
  // and allow for the low-contrast grid drawn over an empty viewport.
  for (int y = 0; y < image.height(); ++y) {
    for (int x = 0; x < image.width(); ++x) {
      const QRgb pixel = image.pixel(x, y);
      if (std::max({std::abs(qRed(pixel) - qRed(background)),
                    std::abs(qGreen(pixel) - qGreen(background)),
                    std::abs(qBlue(pixel) - qBlue(background))}) >= 18)
        return true;
    }
  }
  return false;
}

void EditorWindow::CreateStartPage(std::filesystem::path dataDir) {
  m_StartDataDirectory = dataDir.empty() ? std::filesystem::path(".") : std::move(dataDir);
  auto* start = new QWidget(m_Pages);
  start->setObjectName("startScreen");
  auto* startLayout = new QVBoxLayout(start);
  startLayout->setContentsMargins(0, 0, 0, 0);
  startLayout->setSpacing(0);
  const QString cardColor = "palette(alternate-base)";
  const QString edgeColor = "palette(mid)";
  const QString textColor = "palette(window-text)";
  const QString mutedColor = "palette(placeholder-text)";
  const QString primaryAccent = "palette(link)";
  const QString searchIcon = qApp->palette().color(QPalette::Window).lightness() < 128
      ? "icons/search_dark.svg" : "icons/search_light.svg";

  auto* pageScroll = new QScrollArea(start);
  pageScroll->setObjectName("startPageScroll");
  pageScroll->setFrameShape(QFrame::NoFrame);
  pageScroll->setWidgetResizable(true);
  pageScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  auto* body = new TopographicStartBody(pageScroll);
  body->setObjectName("startPageBody");
  auto* bodyLayout = new QVBoxLayout(body);
  bodyLayout->setContentsMargins(28, 24, 28, 24);
  bodyLayout->setSpacing(24);

  auto* welcome = new StartHero(body);
  auto* welcomeLayout = new QVBoxLayout(welcome);
  welcomeLayout->setContentsMargins(26, 24, 26, 24);
  welcomeLayout->setSpacing(16);
  auto* welcomeTitle = new QLabel("Drawing workspace", welcome);
  welcomeTitle->setObjectName("startWelcomeTitle");
  welcomeTitle->setStyleSheet(QString("font-size:36px; font-weight:700; color:%1; border:0;").arg(textColor));
  welcomeLayout->addWidget(welcomeTitle);
  bodyLayout->addWidget(welcome);

  auto* actionRow = new QHBoxLayout();
  actionRow->setContentsMargins(0, 0, 0, 0);
  actionRow->setSpacing(10);
  actionRow->setSizeConstraint(QLayout::SetMinimumSize);
  auto addActionCard = [&](const QString& name, StartActionIcon icon, const QString& titleText,
                           std::function<void()> action) {
    auto* card = new QPushButton(titleText, welcome);
    card->setObjectName(name);
    card->setAccessibleName(titleText);
    card->setCursor(Qt::PointingHandCursor);
    card->setProperty("startHeroAction", true);
    card->setIcon(StartActionGlyph(icon));
    card->setIconSize(QSize(20, 20));
    connect(card, &QPushButton::clicked, this, [action = std::move(action)] { action(); });
    actionRow->addWidget(card);
  };
  addActionCard("startNewDrawing", StartActionIcon::NewDrawing, "New drawing",
                [this] { NewDrawing(); });
  addActionCard("startOpenDrawing", StartActionIcon::OpenDrawing, "Open drawing",
                [this] { Submit("OPEN"); });
  actionRow->addSpacing(3);
  addActionCard("startNewProject", StartActionIcon::NewProject, "New project",
                [this] { NewProject(); });
  addActionCard("startOpenProject", StartActionIcon::OpenProject, "Open project",
                [this] { Submit("OPENPROJECT"); });
  actionRow->addStretch(1);
  welcomeLayout->addLayout(actionRow);

  auto* columns = new QBoxLayout(QBoxLayout::LeftToRight);
  columns->setObjectName("startContentColumns");
  columns->setSpacing(22);
  auto* drawingsPanel = new QWidget(body);
  drawingsPanel->setObjectName("startRecentDrawingsPanel");
  auto* drawingsLayout = new QVBoxLayout(drawingsPanel);
  drawingsLayout->setContentsMargins(0, 0, 0, 0);
  drawingsLayout->setSpacing(12);
  auto* recentHeader = new QHBoxLayout();
  auto* drawingsHeading = new QLabel("Recent drawings", drawingsPanel);
  drawingsHeading->setStyleSheet(QString("font-size:23px; font-weight:700; color:%1;").arg(textColor));
  recentHeader->addWidget(drawingsHeading, 1);
  m_RecentSearch = new QLineEdit(drawingsPanel);
  m_RecentSearch->setObjectName("recentDrawingSearch");
  m_RecentSearch->setAccessibleName("Search recent drawings");
  m_RecentSearch->setAccessibleDescription("Filter recent drawings by name or file path.");
  m_RecentSearch->setPlaceholderText("Search drawings");
  m_RecentSearch->setMaximumWidth(280);
  auto* drawingSearchIcon = m_RecentSearch->addAction(QIcon(QtAsset(searchIcon)), QLineEdit::LeadingPosition);
  drawingSearchIcon->setObjectName("recentDrawingSearchIcon");
  auto* clearDrawingSearch = m_RecentSearch->addAction(style()->standardIcon(QStyle::SP_LineEditClearButton), QLineEdit::TrailingPosition);
  clearDrawingSearch->setObjectName("recentDrawingSearchClear");
  clearDrawingSearch->setText("Clear drawing search");
  clearDrawingSearch->setToolTip("Clear drawing search");
  clearDrawingSearch->setVisible(false);
  connect(m_RecentSearch, &QLineEdit::textChanged, clearDrawingSearch,
          [clearDrawingSearch](const QString& text) { clearDrawingSearch->setVisible(!text.isEmpty()); });
  connect(clearDrawingSearch, &QAction::triggered, m_RecentSearch, &QLineEdit::clear);
  recentHeader->addWidget(m_RecentSearch);
  auto* seeAllRecent = new QToolButton(drawingsPanel);
  seeAllRecent->setObjectName("recentSeeAll");
  seeAllRecent->setText("See all  ›");
  seeAllRecent->setCursor(Qt::PointingHandCursor);
  seeAllRecent->setStyleSheet(QString("QToolButton { color:%1; font-weight:600; border:0; padding:5px; } QToolButton:hover { color:%2; }").arg(primaryAccent, "palette(link)"));
  recentHeader->addWidget(seeAllRecent);
  drawingsLayout->addLayout(recentHeader);

  auto* recentOptions = new QWidget(drawingsPanel);
  recentOptions->setObjectName("recentDrawingOptions");
  auto* recentOptionsLayout = new QHBoxLayout(recentOptions);
  recentOptionsLayout->setContentsMargins(0, 0, 0, 0);
  recentOptionsLayout->setSpacing(7);
  auto* gridMode = new QToolButton(drawingsPanel);
  gridMode->setObjectName("recentGridMode");
  gridMode->setText("Cards");
  gridMode->setCheckable(true);
  auto* listMode = new QToolButton(drawingsPanel);
  listMode->setObjectName("recentListMode");
  listMode->setText("List");
  listMode->setCheckable(true);
  gridMode->setChecked(!m_RecentListView);
  listMode->setChecked(m_RecentListView);
  connect(gridMode, &QToolButton::clicked, this, [this, gridMode, listMode] {
    m_RecentListView = false;
    gridMode->setChecked(true);
    listMode->setChecked(false);
    RefreshRecentDrawings();
  });
  connect(listMode, &QToolButton::clicked, this, [this, gridMode, listMode] {
    m_RecentListView = true;
    gridMode->setChecked(false);
    listMode->setChecked(true);
    RefreshRecentDrawings();
  });
  recentOptionsLayout->addWidget(gridMode);
  recentOptionsLayout->addWidget(listMode);
  auto* sort = new QComboBox(drawingsPanel);
  sort->setObjectName("recentDrawingSort");
  sort->addItems({"Last opened", "Name"});
  sort->setMaximumWidth(120);
  recentOptionsLayout->addWidget(sort);
  recentOptionsLayout->addStretch();
  drawingsLayout->addWidget(recentOptions);
  connect(seeAllRecent, &QToolButton::clicked, this, [this, seeAllRecent] {
    m_RecentShowAll = !m_RecentShowAll;
    seeAllRecent->setText(m_RecentShowAll ? "Show less  ‹" : "See all  ›");
    RefreshRecentDrawings();
  });
  auto* recentColumnsWidget = new QWidget(drawingsPanel);
  recentColumnsWidget->setObjectName("recentDrawingColumnHeaders");
  auto* recentColumns = new QHBoxLayout(recentColumnsWidget);
  recentColumns->setContentsMargins(8, 2, 8, 3);
  auto addRecentColumn = [&](const QString& text, int stretch) {
    auto* label = new QLabel(text, drawingsPanel);
    label->setStyleSheet(QString("font-size:11px; font-weight:650; letter-spacing:0.5px; color:%1; border:0;").arg(mutedColor));
    recentColumns->addWidget(label, stretch);
  };
  addRecentColumn("NAME", 2);
  addRecentColumn("PREVIEW", 1);
  addRecentColumn("MODIFIED", 1);
  addRecentColumn("LOCATION", 2);
  recentColumns->addSpacing(30);
  drawingsLayout->addWidget(recentColumnsWidget);
  m_RecentTiles = new RecentDrawingShelf(drawingsPanel);
  m_RecentTiles->setObjectName("recentDrawingTiles");
  drawingsLayout->addWidget(m_RecentTiles);
  drawingsLayout->addStretch(1);
  connect(m_RecentSearch, &QLineEdit::textChanged, this, [this] { RefreshRecentDrawings(); });
  connect(sort, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) { RefreshRecentDrawings(); });
  columns->addWidget(drawingsPanel, 2);

  auto* sidePanel = new QWidget(body);
  sidePanel->setObjectName("startRightColumn");
  sidePanel->setMinimumWidth(340);
  sidePanel->setMaximumWidth(370);
  auto* sideColumn = new QVBoxLayout(sidePanel);
  sideColumn->setContentsMargins(0, 0, 0, 0);
  sideColumn->setSpacing(12);

  auto* projectsCard = new QFrame(sidePanel);
  projectsCard->setObjectName("startProjectsCard");
  projectsCard->setStyleSheet(QString("QFrame#startProjectsCard { background:%1; border:1px solid %2; border-radius:8px; }").arg(cardColor, edgeColor));
  auto* projectsLayout = new QVBoxLayout(projectsCard);
  projectsLayout->setContentsMargins(14, 12, 14, 12);
  projectsLayout->setSpacing(8);
  auto* projectsHeader = new QHBoxLayout();
  auto* projectsHeading = new QLabel("Projects", projectsCard);
  projectsHeading->setStyleSheet(QString("font-size:13px; font-weight:650; color:%1; border:0;").arg(textColor));
  projectsHeader->addWidget(projectsHeading, 1);
  auto* projectsSeeAll = new QToolButton(projectsCard);
  projectsSeeAll->setObjectName("projectsSeeAll");
  projectsSeeAll->setText("View all  ›");
  projectsSeeAll->setCursor(Qt::PointingHandCursor);
  projectsSeeAll->setStyleSheet(QString("QToolButton { color:%1; font-weight:600; border:0; padding:4px; } QToolButton:hover { color:%2; }").arg(primaryAccent, "palette(link)"));
  projectsHeader->addWidget(projectsSeeAll);
  projectsLayout->addLayout(projectsHeader);
  auto* projectSearch = new QLineEdit(projectsCard);
  projectSearch->setObjectName("recentProjectSearch");
  projectSearch->setAccessibleName("Search recent projects");
  projectSearch->setAccessibleDescription("Filter recent projects by name or folder.");
  projectSearch->setPlaceholderText("Search projects");
  auto* projectSearchIcon = projectSearch->addAction(QIcon(QtAsset(searchIcon)), QLineEdit::LeadingPosition);
  projectSearchIcon->setObjectName("recentProjectSearchIcon");
  auto* clearProjectSearch = projectSearch->addAction(style()->standardIcon(QStyle::SP_LineEditClearButton), QLineEdit::TrailingPosition);
  clearProjectSearch->setObjectName("recentProjectSearchClear");
  clearProjectSearch->setText("Clear project search");
  clearProjectSearch->setToolTip("Clear project search");
  clearProjectSearch->setVisible(false);
  connect(projectSearch, &QLineEdit::textChanged, clearProjectSearch,
          [clearProjectSearch](const QString& text) { clearProjectSearch->setVisible(!text.isEmpty()); });
  connect(clearProjectSearch, &QAction::triggered, projectSearch, &QLineEdit::clear);
  projectsLayout->addWidget(projectSearch);
  m_ProjectTiles = new QWidget(projectsCard);
  m_ProjectTiles->setObjectName("recentProjectTiles");
  auto* projectsScroll = new QScrollArea(projectsCard);
  projectsScroll->setObjectName("recentProjectsScroll");
  projectsScroll->setFrameShape(QFrame::NoFrame);
  projectsScroll->setWidgetResizable(true);
  projectsScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  projectsScroll->setWidget(m_ProjectTiles);
  projectsScroll->setFrameShape(QFrame::NoFrame);
  projectsScroll->viewport()->setAutoFillBackground(false);
  projectsScroll->setStyleSheet("QScrollArea#recentProjectsScroll { background:transparent; border:0; }");
  projectsScroll->setMinimumHeight(54);
  projectsScroll->setMaximumHeight(90);
  projectsLayout->addWidget(projectsScroll);
  connect(projectSearch, &QLineEdit::textChanged, this, [this] { RefreshRecentProjects(); });
  connect(projectsSeeAll, &QToolButton::clicked, this, [this, projectsSeeAll] {
    m_ShowAllProjects = !m_ShowAllProjects;
    projectsSeeAll->setText(m_ShowAllProjects ? "Show less  ‹" : "View all  ›");
    RefreshRecentProjects();
  });
  sideColumn->addWidget(projectsCard);

  auto sidebarHeading = [](const QString& title, QWidget* parent) {
    auto* heading = new QLabel(title, parent);
    heading->setObjectName("startSidebarHeading");
    return heading;
  };
  auto sidebarLink = [&](QWidget* parent, const QString& title, const QString& detail,
                         const QString& iconName, bool resource) {
    auto* link = new QToolButton(parent);
    link->setProperty("startSidebarLink", true);
    link->setAccessibleName(title);
    link->setAccessibleDescription(detail);
    link->setToolTip(detail);
    link->setCursor(Qt::PointingHandCursor);
    link->setMinimumHeight(resource ? 55 : 70);
    link->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto* layout = new QBoxLayout(resource ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom, link);
    layout->setContentsMargins(9, 7, 9, 7);
    layout->setSpacing(resource ? 9 : 5);
    auto* icon = new QLabel(link);
    icon->setObjectName("startLinkIcon");
    icon->setAlignment(Qt::AlignCenter);
    icon->setFixedSize(30, 30);
    icon->setProperty("cadIcon", iconName);
    icon->setProperty("cadIconSize", QSize(17, 17));
    icon->setPixmap(CadCommandIcon(iconName).pixmap(17, 17));
    icon->setAttribute(Qt::WA_TransparentForMouseEvents);
    layout->addWidget(icon, 0, resource ? Qt::AlignVCenter : Qt::AlignLeft);
    auto* caption = new QVBoxLayout;
    caption->setSpacing(2);
    auto* label = new QLabel(title, link);
    label->setObjectName("startLinkTitle");
    label->setAttribute(Qt::WA_TransparentForMouseEvents);
    caption->addWidget(label);
    if (resource) {
      auto* summary = new QLabel(detail, link);
      summary->setObjectName("startLinkDetail");
      summary->setWordWrap(true);
      summary->setAttribute(Qt::WA_TransparentForMouseEvents);
      caption->addWidget(summary);
    }
    layout->addLayout(caption, 1);
    if (resource) {
      auto* arrow = new QLabel("↗", link);
      arrow->setObjectName("startLinkArrow");
      arrow->setAttribute(Qt::WA_TransparentForMouseEvents);
      layout->addWidget(arrow);
    }
    return link;
  };

  auto* quickCard = new QFrame(sidePanel);
  quickCard->setObjectName("startQuickLinksCard");
  auto* quickLayout = new QVBoxLayout(quickCard);
  quickLayout->setContentsMargins(13, 12, 13, 13);
  quickLayout->setSpacing(10);
  quickLayout->addWidget(sidebarHeading("Quick links", quickCard));
  auto* quickGrid = new QGridLayout;
  quickGrid->setSpacing(8);
  quickGrid->setColumnStretch(0, 1);
  quickGrid->setColumnStretch(1, 1);
  auto addQuickLink = [&](const QString& label, const QString& detail, const QString& icon, int index,
                          std::function<void()> action) {
    auto* link = sidebarLink(quickCard, label, detail, icon, false);
    link->setObjectName("startQuickLink");
    connect(link, &QToolButton::clicked, this, [action = std::move(action)] { action(); });
    quickGrid->addWidget(link, index / 2, index % 2);
  };
  addQuickLink("Templates", "Start with a survey template", "c3d_newfolder.png", 0,
               [this] { NewDrawing(); });
  addQuickLink("Survey setup", "Drawing units and plot scale", "c3d_dwgsettings.png", 1,
               [this] { ShowUnits(); });
  addQuickLink("Import points", "Import a survey point file", "Import.png", 2,
               [this] { Submit("IMPORTPOINTS"); });
  addQuickLink("Settings", "Customize GoSurvey", "settings.png", 3,
               [this] { ShowSettings(); });
  quickLayout->addLayout(quickGrid);
  sideColumn->addWidget(quickCard);

  auto* resourcesCard = new QFrame(sidePanel);
  resourcesCard->setObjectName("startLearningCard");
  auto* resourcesLayout = new QVBoxLayout(resourcesCard);
  resourcesLayout->setContentsMargins(13, 12, 13, 13);
  resourcesLayout->setSpacing(8);
  auto* resourcesHeader = new QHBoxLayout;
  resourcesHeader->addWidget(sidebarHeading("Learning resources", resourcesCard), 1);
  auto* resourcesSeeAll = new QToolButton(resourcesCard);
  resourcesSeeAll->setText("View all  ›");
  resourcesSeeAll->setCursor(Qt::PointingHandCursor);
  resourcesSeeAll->setStyleSheet(QString("QToolButton { color:%1; border:0; padding:3px; }").arg(primaryAccent));
  resourcesHeader->addWidget(resourcesSeeAll);
  resourcesLayout->addLayout(resourcesHeader);
  auto addResourceLink = [&](const QString& title, const QString& detail, const QString& icon,
                             const QString& url, const QString& objectName) {
    auto* link = sidebarLink(resourcesCard, title, detail, icon, true);
    link->setObjectName(objectName);
    connect(link, &QToolButton::clicked, this, [url] { QDesktopServices::openUrl(QUrl(url)); });
    resourcesLayout->addWidget(link);
  };
  addResourceLink("Getting started", "Make your first drawing", "app.png",
                  "https://gosurveycad.com/docs/getting-started", "startGettingStartedLink");
  addResourceLink("User guide", "Workflows and command reference", "Web_Light.png",
                  "https://gosurveycad.com/docs/", "startUserGuideLink");
  addResourceLink("Help & support", "Ask a question or report an issue", "info.png",
                  "https://github.com/chetjones003/GoSurvey/issues/new", "startFeedbackLink");
  connect(resourcesSeeAll, &QToolButton::clicked, this, [] {
    QDesktopServices::openUrl(QUrl("https://gosurveycad.com/docs/"));
  });
  sideColumn->addWidget(resourcesCard);
  sideColumn->addStretch(1);
  columns->addWidget(sidePanel, 1);
  bodyLayout->addLayout(columns, 1);

  pageScroll->setWidget(body);
  startLayout->addWidget(pageScroll);
  RefreshRecentDrawings();
  RefreshRecentProjects();
  m_Pages->addWidget(start);
}

void EditorWindow::RefreshRecentDrawings() {
  if (!m_RecentTiles) return;
  if (auto* old = m_RecentTiles->layout()) {
    while (auto* item = old->takeAt(0)) {
      if (auto* widget = item->widget()) {
        widget->hide();
        widget->deleteLater();
      }
      delete item;
    }
    delete old;
  }
  auto* rows = new QGridLayout(m_RecentTiles);
  rows->setContentsMargins(0, 0, 0, 0);
  rows->setSpacing(m_RecentListView ? 4 : 12);
  const auto& dir = m_StartDataDirectory;
  auto entries = recent::Load(dir / "gosurvey-recent.json");
  const QString query = m_RecentSearch ? m_RecentSearch->text().trimmed() : QString();
  if (!query.isEmpty())
    entries.erase(std::remove_if(entries.begin(), entries.end(), [&](const auto& entry) {
      return !QString::fromUtf8(entry.name.c_str()).contains(query, Qt::CaseInsensitive) &&
             !QString::fromUtf8(entry.path.c_str()).contains(query, Qt::CaseInsensitive);
    }), entries.end());
  if (auto* sort = findChild<QComboBox*>("recentDrawingSort"); sort && sort->currentIndex() == 1)
    std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
  if (auto* gridMode = findChild<QToolButton*>("recentGridMode")) gridMode->setChecked(!m_RecentListView);
  if (auto* listMode = findChild<QToolButton*>("recentListMode")) listMode->setChecked(m_RecentListView);
  constexpr size_t previewLimit = 6;
  const size_t visibleEntries = (m_RecentShowAll || !query.isEmpty()) ? entries.size() : std::min(previewLimit, entries.size());
  if (auto* seeAll = findChild<QToolButton*>("recentSeeAll"))
    seeAll->setVisible(entries.size() > previewLimit || m_RecentShowAll);
  if (auto* columnHeaders = findChild<QWidget*>("recentDrawingColumnHeaders"))
    columnHeaders->setVisible(m_RecentListView && visibleEntries > 0);
  const auto recentDrawingStore = std::make_shared<const std::filesystem::path>(dir / "gosurvey-recent.json");
  const bool dark = qApp->palette().color(QPalette::Window).lightness() < 128;
  const QString cardBg = QtNeutral(dark, 4, 1);
  const QString cardEdge = QtNeutral(dark, 6, 5);
  const QString cardHover = QtNeutral(dark, 5, 2);
  size_t index = 0;
  for (const auto& entry : entries) {
    if (index >= visibleEntries) break;
    const QString name = QString::fromUtf8(entry.name.c_str());
    const QString path = QString::fromUtf8(entry.path.c_str());
    const auto opened = QDateTime::fromSecsSinceEpoch(entry.lastOpenedUnix);
    const QString lastOpened = opened.toString("d MMM yyyy\nHH:mm");
    const QString projectTag = DrawingProjectTag(path);
    const QString folder = QDir::toNativeSeparators(QFileInfo(path).absolutePath());
    QImage savedThumbnail;
    if (!entry.thumb.empty()) {
      const auto thumbPath = dir / "thumbnails" / std::filesystem::u8path(entry.thumb);
      savedThumbnail.load(QString::fromStdWString(thumbPath.wstring()));
    }
    QImage thumbnail;
    if (HasVisibleDrawingPreview(savedThumbnail)) {
      thumbnail = savedThumbnail;
    } else {
      thumbnail = QImage(320, 144, QImage::Format_RGB32);
      thumbnail.fill(QColor(QtNeutral(dark, 1, 3)));
      QPainter painter(&thumbnail);
      painter.setRenderHint(QPainter::Antialiasing);
      qtArtwork::DrawTerrainContours(painter, QRectF(0, 0, 320, 180), true, .55);
      painter.setPen(QColor(QtAccentFor(dark).strong));
      painter.setFont(QFont("Segoe UI", 19, QFont::DemiBold));
      painter.drawText(thumbnail.rect(), Qt::AlignCenter, QFileInfo(path).suffix().toUpper());
    }
    const auto openRecentDrawing = [this, path, recentDrawingStore]() noexcept {
      RunUiActionSafely([&] {
        const auto before = m_State.drawingTabs.size();
        OpenDrawing(path);
        if (m_State.drawingTabs.size() == before &&
            QMessageBox::question(this, "Remove Recent Drawing?",
                                  "This drawing could not be opened. Remove it from Recent Drawings?",
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes) {
          recent::Remove(*recentDrawingStore, path.toUtf8().toStdString());
          RefreshRecentDrawings();
        }
      });
    };
    auto showDrawingMenu = [this, path, recentDrawingStore, openRecentDrawing](QWidget* owner, const QPoint& globalPosition) noexcept {
      RunUiActionSafely([&] {
      const bool fileExists = QFileInfo::exists(path);
      QMenu menu(owner);
      auto* openAction = menu.addAction("Open");
      openAction->setEnabled(fileExists);
      auto* folderAction = menu.addAction("Open Containing Folder", this, [path, fileExists]() noexcept {
        RunUiActionSafely([&] {
          if (fileExists) QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
        });
      });
      folderAction->setEnabled(fileExists);
      menu.addAction("Copy Full Path", this, [path]() noexcept {
        RunUiActionSafely([&] { QApplication::clipboard()->setText(path); });
      });
      menu.addSeparator();
      menu.addAction("Remove From List", this, [this, path, recentDrawingStore]() noexcept {
        RunUiActionSafely([&] {
          recent::Remove(*recentDrawingStore, path.toUtf8().toStdString());
          RefreshRecentDrawings();
        });
      });
      menu.addAction("Clear All Recent…", this, [this, recentDrawingStore]() noexcept {
        RunUiActionSafely([&] {
          if (QMessageBox::question(this, "Clear Recent Drawings?",
                                    "Remove every drawing from the Recent list?\nThis cannot be undone.",
                                    QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Yes) {
            recent::Clear(*recentDrawingStore);
            RefreshRecentDrawings();
          }
        });
      });
      connect(openAction, &QAction::triggered, this, openRecentDrawing);
      menu.exec(globalPosition);
      });
    };
    if (!m_RecentListView) {
      auto* tile = new QToolButton(m_RecentTiles);
      tile->setObjectName("recentDrawingTile");
      tile->setAccessibleName("Open " + name);
      tile->setToolTip(path);
      tile->setCursor(Qt::PointingHandCursor);
      tile->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
      tile->setMinimumHeight(200);
      tile->setStyleSheet(QString("QToolButton#recentDrawingTile { border:1px solid %1; border-radius:11px; background:%2; padding:0; } QToolButton#recentDrawingTile:hover, QToolButton#recentDrawingTile:focus { border-color:%4; background:%3; }")
                              .arg(cardEdge, cardBg, cardHover, QtAccentFor(dark).strong));
      auto* card = new QVBoxLayout(tile);
      card->setContentsMargins(8, 8, 8, 9);
      card->setSpacing(6);
      card->addWidget(new RecentDrawingPreview(thumbnail, tile));
      auto* caption = new QHBoxLayout;
      auto* nameLabel = new QLabel(name, tile);
      nameLabel->setTextFormat(Qt::PlainText);
      nameLabel->setStyleSheet("font-size:15px; font-weight:650;");
      nameLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
      nameLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
      caption->addWidget(nameLabel, 1);
      auto* more = new QToolButton(tile);
      more->setText("⋮");
      more->setAccessibleName("Actions for " + name);
      more->setToolTip("Drawing actions");
      more->setFixedSize(26, 24);
      connect(more, &QToolButton::clicked, this, [more, showDrawingMenu] {
        showDrawingMenu(more, more->mapToGlobal(QPoint(0, more->height())));
      });
      caption->addWidget(more);
      card->addLayout(caption);
      const QString details = QString("%1  ·  %2")
          .arg(QFileInfo(path).suffix().toUpper(), opened.toString("d MMM yyyy"));
      auto* metadata = new QLabel(details, tile);
      metadata->setStyleSheet(QString("font-size:12px; color:%1;").arg(QtNeutral(dark, 15, 13)));
      metadata->setAttribute(Qt::WA_TransparentForMouseEvents);
      card->addWidget(metadata);
      tile->setContextMenuPolicy(Qt::CustomContextMenu);
      connect(tile, &QWidget::customContextMenuRequested, this, [tile, showDrawingMenu](const QPoint& pos) {
        showDrawingMenu(tile, tile->mapToGlobal(pos));
      });
      connect(tile, &QToolButton::clicked, this, openRecentDrawing);
      rows->addWidget(tile, int(index), 0);
      ++index;
      continue;
    }
    auto* tile = new QToolButton(m_RecentTiles);
    tile->setObjectName("recentDrawingTile");
    tile->setCursor(Qt::PointingHandCursor);
    tile->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    tile->setMinimumHeight(44);
    tile->setMaximumHeight(68);
    tile->setStyleSheet(QString("QToolButton#recentDrawingTile { text-align:left; border:1px solid %1; border-radius:7px; background:%2; padding:0; } QToolButton#recentDrawingTile:hover { border-color:%4; background:%3; }")
                            .arg(cardEdge, cardBg, cardHover, QtAccentFor(dark).strong));
    auto* row = new QHBoxLayout(tile);
    row->setContentsMargins(6, 4, 7, 4);
    row->setSpacing(6);
    auto* fileIcon = new QLabel(tile);
    fileIcon->setPixmap(CadCommandIcon("Active_File.png").pixmap(24, 24));
    fileIcon->setAttribute(Qt::WA_TransparentForMouseEvents);
    row->addWidget(fileIcon);
    auto* identity = new QWidget(tile);
    auto* identityLayout = new QVBoxLayout(identity);
    identityLayout->setContentsMargins(0, 0, 0, 0);
    identityLayout->setSpacing(1);
    auto* title = new QLabel(name, identity);
    title->setStyleSheet(QString("font-size:13px; font-weight:650; color:%1; border:0;").arg(QtNeutral(dark, 19)));
    title->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto* fileName = new QLabel(QFileInfo(path).fileName(), identity);
    fileName->setStyleSheet(QString("font-size:11px; color:%1; border:0;").arg(QtNeutral(dark, 14, 12)));
    fileName->setAttribute(Qt::WA_TransparentForMouseEvents);
    identityLayout->addWidget(title);
    identityLayout->addWidget(fileName);
    row->addWidget(identity, 2);
    auto* preview = new QLabel(tile);
    preview->setFixedSize(92, 36);
    preview->setPixmap(FitRecentDrawingPreview(thumbnail, preview->size(), preview->devicePixelRatioF()));
    preview->setAlignment(Qt::AlignCenter);
    preview->setStyleSheet(QString("background:%1; border:1px solid %2; border-radius:5px;").arg(QtNeutral(dark, 3, 2), cardEdge));
    preview->setAttribute(Qt::WA_TransparentForMouseEvents);
    row->addWidget(preview, 1);
    auto* modified = new QLabel(lastOpened, tile);
    modified->setStyleSheet(QString("font-size:11px; line-height:1.3; color:%1; border:0;").arg(QtNeutral(dark, 17, 15)));
    modified->setAttribute(Qt::WA_TransparentForMouseEvents);
    row->addWidget(modified, 1);
    auto* location = new QWidget(tile);
    auto* locationLayout = new QHBoxLayout(location);
    locationLayout->setContentsMargins(0, 0, 0, 0);
    locationLayout->setSpacing(7);
    auto* folderIcon = new QLabel(location);
    folderIcon->setPixmap(style()->standardIcon(QStyle::SP_DirIcon).pixmap(20, 20));
    folderIcon->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto* folderText = new QLabel(tile->fontMetrics().elidedText(folder, Qt::ElideMiddle, 250), location);
    folderText->setStyleSheet(QString("font-size:11px; color:%1; border:0;").arg(QtNeutral(dark, 17, 15)));
    folderText->setAttribute(Qt::WA_TransparentForMouseEvents);
    locationLayout->addWidget(folderIcon);
    locationLayout->addWidget(folderText, 1);
    location->setAttribute(Qt::WA_TransparentForMouseEvents);
    row->addWidget(location, 2);
    auto* more = new QToolButton(tile);
    more->setText("⋮");
    more->setAccessibleName("Recent drawing actions");
    more->setToolTip(name + " actions");
    more->setAutoRaise(true);
    connect(more, &QToolButton::clicked, this, [more, showDrawingMenu] {
      showDrawingMenu(more, more->mapToGlobal(QPoint(0, more->height())));
    });
    row->addWidget(more);
    tile->setToolTip(name + "\n" + path + "\n" + lastOpened + " · " + projectTag);
    tile->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tile, &QWidget::customContextMenuRequested, this, [tile, showDrawingMenu](const QPoint& pos) {
      showDrawingMenu(tile, tile->mapToGlobal(pos));
    });
    connect(tile, &QToolButton::clicked, this, openRecentDrawing);
    rows->addWidget(tile, int(index), 0);
    ++index;
  }
  if (!index) {
    auto* empty = new QLabel(!query.isEmpty()
        ? "No drawings match this search. Clear the search to see recent drawings."
        : "No recent drawings yet. Choose Open drawing above to get started.", m_RecentTiles);
    empty->setObjectName("recentDrawingEmptyState");
    empty->setWordWrap(true);
    empty->setStyleSheet(QString("color:%1; background:%2; border:1px solid %3; border-radius:7px; padding:6px; font-size:13px;")
        .arg(QtNeutral(dark, 16, 14), cardBg, cardEdge));
    empty->setMinimumHeight(76);
    rows->addWidget(empty, 0, 0);
  }
  static_cast<RecentDrawingShelf*>(m_RecentTiles)->SetCardView(!m_RecentListView);
}

void EditorWindow::RefreshRecentProjects() {
  if (!m_ProjectTiles) return;
  if (auto* old = m_ProjectTiles->layout()) {
    while (auto* item = old->takeAt(0)) {
      if (item->widget()) item->widget()->deleteLater();
      delete item;
    }
    delete old;
  }
  auto* grid = new QGridLayout(m_ProjectTiles);
  grid->setContentsMargins(0, 0, 0, 0);
  grid->setSpacing(3);
  grid->setAlignment(Qt::AlignLeft | Qt::AlignTop);
  grid->setColumnStretch(0, 1);
  const auto store = m_StartDataDirectory / "gosurvey-recent-projects.json";
  const auto recentProjectStore = std::make_shared<const std::filesystem::path>(store);
  auto entries = recent::Load(store);
  QString query;
  if (auto* search = findChild<QLineEdit*>("recentProjectSearch")) {
    query = search->text().trimmed();
    if (!query.isEmpty())
      entries.erase(std::remove_if(entries.begin(), entries.end(), [&](const auto& entry) {
        return !QString::fromUtf8(entry.name.c_str()).contains(query, Qt::CaseInsensitive) &&
               !QString::fromUtf8(entry.path.c_str()).contains(query, Qt::CaseInsensitive);
      }), entries.end());
  }
  if (auto* scroll = findChild<QScrollArea*>("recentProjectsScroll")) {
    const bool hasRecentProjects = !entries.empty();
    if (hasRecentProjects) {
      scroll->setMinimumHeight(120);
      scroll->setMaximumHeight(258);
    } else {
      // The empty-state card itself supplies the guidance; avoid leaving a blank
      // scroll-area band beneath it when there are no project tiles to scroll.
      scroll->setMinimumHeight(54);
      scroll->setMaximumHeight(54);
    }
    if (auto* seeAll = findChild<QToolButton*>("projectsSeeAll"))
      seeAll->setVisible(hasRecentProjects);
  }
  const size_t projectLimit = m_ShowAllProjects ? entries.size() : std::min<size_t>(5, entries.size());
  const int columns = 1;
  int index = 0;
  for (const auto& entry : entries) {
    if (static_cast<size_t>(index) >= projectLimit) break;
    const QString name = QString::fromUtf8(entry.name.c_str());
    const QString path = QString::fromUtf8(entry.path.c_str());
    const QString lastOpened = QDateTime::fromSecsSinceEpoch(entry.lastOpenedUnix).toString("d MMM yyyy");
    const QString projectFolder = QFileInfo(path).absolutePath();
    auto* tile = new QToolButton(m_ProjectTiles);
    tile->setObjectName("recentProjectTile");
    tile->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    const QString folderLabel = tile->fontMetrics().elidedText(QDir::toNativeSeparators(projectFolder),
                                                               Qt::ElideMiddle, 270);
    tile->setText(name + "\n" + folderLabel + " · " + lastOpened);
    tile->setIcon(style()->standardIcon(QStyle::SP_DirIcon));
    tile->setIconSize(QSize(20, 20));
    tile->setMinimumHeight(34);
    tile->setMaximumHeight(48);
    tile->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    const bool dark = qApp->palette().color(QPalette::Window).lightness() < 128;
    tile->setStyleSheet(dark
        ? QtApplyTheme("QToolButton { text-align:left; padding:3px 8px; border:0; border-bottom:1px solid @n6@; border-radius:0; background:transparent; } QToolButton:hover { background:@n5@; }", true)
        : QtApplyTheme("QToolButton { text-align:left; padding:3px 8px; border:1px solid @n5@; border-radius:6px; background:@n1@; } QToolButton:hover { border-color:@n9@; background:@n2@; }", false));

    tile->setToolTip(name + "\n" + projectFolder + "\n" + lastOpened);
    const auto openRecentProject = [this, path, recentProjectStore]() noexcept {
      RunUiActionSafely([&] {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(std::filesystem::path(path.toStdWString()), ec)) {
          if (QMessageBox::question(this, "Remove Recent Project?",
                                    "This project file could not be found. Remove it from Recent Projects?",
                                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes) {
            recent::Remove(*recentProjectStore, path.toUtf8().toStdString());
            RefreshRecentProjects();
          }
          return;
        }
        OpenProject(path, true);
      });
    };
    tile->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tile, &QWidget::customContextMenuRequested, this,
            [this, tile, path, recentProjectStore, openRecentProject](const QPoint& position) noexcept {
      RunUiActionSafely([&] {
      QMenu menu(tile);
      menu.addAction("Open", this, openRecentProject);
      menu.addAction("Remove From List", this, [this, path, recentProjectStore]() noexcept {
        RunUiActionSafely([&] {
          recent::Remove(*recentProjectStore, path.toUtf8().toStdString());
          RefreshRecentProjects();
        });
      });
      menu.exec(tile->mapToGlobal(position));
      });
    });
    connect(tile, &QToolButton::clicked, this, openRecentProject);
    grid->addWidget(tile, index / columns, index % columns);
    ++index;
  }
  if (!index) {
    auto* empty = new QLabel(!query.isEmpty()
        ? QString("No recent projects match “%1”. Choose New/Open project, or clear the search.").arg(query)
        : "No recent projects yet. Choose New project or Open project above to get started.", m_ProjectTiles);
    empty->setObjectName("recentProjectsEmptyState");
    empty->setWordWrap(true);
    empty->setMinimumHeight(54);
    empty->setMaximumHeight(54);
    empty->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);
    empty->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    empty->setStyleSheet("padding:3px; color:palette(text); background:palette(base); border:1px solid palette(mid); border-radius:6px;");
    grid->addWidget(empty, 0, 0);
  }
}

#include "EditorWindow.hpp"
#include "EditorViewFrameDialog.hpp"  // REQ-517.1
#include "EditorSheetsDialog.hpp"  // REQ-518.1
#include "EditorSampleLinesDialog.hpp"  // REQ-519.1
#include "EditorSectionSheetsDialog.hpp"  // REQ-519.3
#include "DrawingDocumentTabBar.hpp"
#include "StylePreview.hpp"
#include <GoSurvey/Qt/QtTheme.hpp>
#include "EditorChrome.hpp"
#include "QtAppearance.hpp"
#include "TopographicArtwork.hpp"
#include <QActionGroup>
#include <QScrollArea>
#include <QTreeWidgetItemIterator>
#include <QSet>
#include <QStyle>
#include <QAbstractButton>
#include <QButtonGroup>
#include <QAbstractSpinBox>
#include <QDebug>
#include <QElapsedTimer>
#include <QTextEdit>
#include <QFontComboBox>
#include <QTextCursor>
#include <QColorDialog>
#include <QKeySequenceEdit>
#include <QShowEvent>
#include <utility>
#include "EditorViewport.hpp"
#include "AdjustmentWindow.hpp"
#include "QtText.hpp"
#include "GoSurvey/Survey/SurveyPointRecords.hpp"
#include "CadBlocks.hpp"
#include "DwgIo.hpp"
#include "GsIo.hpp"
#include "AppPaths.hpp"
#include <GoSurvey/Survey/CoordinateSystems.hpp>
#include "UserPrefs.hpp"
#include "ViewportZoomScale.hpp"
#include <QInputDialog>
#include "RecentDrawings.hpp"
#include "ThumbnailCache.hpp"
#include "WhatsNewLogic.hpp"
#include "Project.hpp"
#include "update/UpdateService.hpp"
#include "telemetry/TelemetryService.hpp"
#include "platform/HttpFetch.hpp"
#include "ProjectFiles.hpp"
#include "ProjectPoints.hpp"
#include "ProjectWarnings.hpp"
#include "GoSurvey/Document/PlotScales.hpp"
#include "GoSurvey/Document/MtextRichFormat.hpp"
#include <GoSurvey/Qt/EditorToolspace.hpp>
#include "ToolspaceCatalog.hpp"
#include "Version.hpp"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QEvent>
#include <QComboBox>
#include <QAbstractItemView>
#include <QHash>
#include <QListView>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QFormLayout>
#include <QDoubleSpinBox>
#include <QCheckBox>
#include <QHeaderView>
#include <QInputDialog>
#include <QImage>
#include <QKeyEvent>
#include <QShortcut>
#include <QSizeGrip>
#include <QTimer>
#include <QLabel>
#include <QEnterEvent>
#include <QEventLoop>
#include <QMouseEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QSettings>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTextBrowser>
#include <QUrl>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QPdfWriter>
#include <QPainter>
#include <QPainterPath>
#include <QResizeEvent>
#include <QScrollArea>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QStandardItemModel>
#include <QStandardItem>
#include <QVBoxLayout>
#include <QBoxLayout>
#include <QGridLayout>
#include <QCheckBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QClipboard>
#include <QDir>
#include <QFrame>
#include <exception>
#include <cstring>
#include <array>
#include <cmath>
#ifdef _WIN32
#include <windows.h>
#endif

QString QtAsset(const QString& relative) {
  QString resolved = relative;
  if (relative == "icons/New.png") resolved = "icons/New_Drawing.png";
  else if (relative == "icons/circle.png") resolved = "icons/Circle_Center_Radius.png";
  else if (relative == "icons/Zoom_Extents.png") resolved = "icons/Zoom_Extensis.png";
  else if (relative == "icons/Point.png") resolved = "icons/c3d_point.png";
  const auto path = ResolveBundledAssetPath(std::filesystem::path("resources") /
      std::filesystem::path(resolved.toStdWString()));
  return QString::fromStdWString(path.wstring());
}

namespace {

class VisibleSizeGrip final : public QSizeGrip {
public:
  explicit VisibleSizeGrip(QWidget* parent) : QSizeGrip(parent) {
    setObjectName("editorResizeGrip");
    setFixedSize(24, 24);
    setCursor(Qt::SizeFDiagCursor);
    setToolTip("Drag to resize window");
  }

protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor("#9aabb8"), 1.6, Qt::SolidLine, Qt::RoundCap));
    for (int offset : {0, 5, 10})
      painter.drawLine(width() - 4 - offset, height() - 3,
                       width() - 3, height() - 4 - offset);
  }
};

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

class RecentDrawingPreview final : public QWidget {
public:
  RecentDrawingPreview(const QPixmap& image, QWidget* parent) : QWidget(parent), m_Image(image) {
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
    const QSize fitted = m_Image.size().scaled(size(), Qt::KeepAspectRatio);
    QRect dest(QPoint(), fitted);
    dest.moveCenter(rect().center());
    painter.drawPixmap(dest, m_Image);
  }

private:
  QPixmap m_Image;
};

struct DrawingTemplateChoice {
  QString label;
  QString path;
  bool blank = false;
};

QVector<DrawingTemplateChoice> DiscoverDrawingTemplates() {
  QVector<DrawingTemplateChoice> choices;
  choices.push_back({"Blank Drawing", {}, true});

  const auto bundled = ResolveBundledAssetPath(std::filesystem::path("resources") / "drawing-templates");
  const auto userData = UserDataDirectory();
  const std::array<std::pair<std::filesystem::path, QString>, 2> roots{{
      {bundled, "Bundled"},
      {userData.empty() ? std::filesystem::path{} : userData / "drawing-templates", "Personal"}}};
  for (const auto& [root, origin] : roots) {
    if (root.empty()) continue;
    std::error_code ec;
    std::filesystem::directory_iterator it(root, ec), end;
    if (ec) continue;
    for (; it != end; it.increment(ec)) {
      if (ec) { ec.clear(); continue; }
      std::error_code fileError;
      if (!it->is_regular_file(fileError) || fileError) continue;
      QString extension = QString::fromStdWString(it->path().extension().wstring());
      if (extension.compare(".gst", Qt::CaseInsensitive) != 0) continue;
      const QString stem = QString::fromStdWString(it->path().stem().wstring());
      const QString path = QString::fromStdWString(it->path().wstring());
      choices.push_back({QString("%1 — %2").arg(stem, origin), path, false});
    }
  }
  std::sort(choices.begin() + 1, choices.end(), [](const auto& a, const auto& b) {
    const int byLabel = QString::compare(a.label, b.label, Qt::CaseInsensitive);
    return byLabel == 0 ? a.path.compare(b.path, Qt::CaseInsensitive) < 0 : byLabel < 0;
  });
  return choices;
}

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

bool HasVisibleDrawingPreview(const QImage& image) {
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

void QueueRecentDrawing(AppCommandState& state, const std::string& path) {
  if (path.empty()) return;
  const auto dataDir = UserDataDirectory().empty() ? std::filesystem::path(".") : UserDataDirectory();
  recent::Note(dataDir / "gosurvey-recent.json", path, "", QDateTime::currentSecsSinceEpoch());
  state.pendingThumbnailPath = path;
  state.pendingThumbnailTabIdx = state.activeDrawingIdx;
}
}

void EditorWindow::LoadCoordinateSystemDictionaries() {
  if (geo::DictionariesLoaded()) return;
  std::string directory;
  try {
    directory = ResolveBundledAssetPath(std::filesystem::path("resources") / "csmap").string();
  } catch (const std::exception& error) {
    qWarning() << "Unable to locate the bundled coordinate-system dictionary:" << error.what();
  }
  geo::LoadDictionaries(directory);
}

void InstallDrawingDocumentTabStripImpl(QMainWindow* window, QTabBar* tabs) {
  if (window == nullptr || tabs == nullptr) return;
  auto* wrapper = window->findChild<QWidget*>("ribbonWrapper");
  if (wrapper == nullptr) return;
  if (wrapper->property("drawingTabStripInstalled").toBool()) return;
  QLayout* strip = wrapper->layout();
  if (strip == nullptr) return;

  auto* outer = new QVBoxLayout;
  outer->setObjectName("ribbonOuterLayout");
  outer->setContentsMargins(0, 0, 0, 0);
  outer->setSpacing(0);

  auto* ribbonRow = new QHBoxLayout;
  ribbonRow->setContentsMargins(6, 3, 6, 4);
  ribbonRow->setSpacing(6);
  while (QLayoutItem* item = strip->takeAt(0)) ribbonRow->addItem(item);
  delete strip;
  outer->addLayout(ribbonRow);

  auto* docStrip = new QWidget(wrapper);
  docStrip->setObjectName("drawingTabRow");
  docStrip->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  const int tabHeight = tabs->height();
  docStrip->setFixedHeight(tabHeight);
  auto* docLayout = new QHBoxLayout(docStrip);
  docLayout->setContentsMargins(6, 0, 6, 0);
  docLayout->setSpacing(2);
  tabs->setParent(docStrip);
  tabs->setExpanding(false);
  tabs->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
  docLayout->addWidget(tabs, 0);
  auto* newDrawingTab = new QToolButton(docStrip);
  newDrawingTab->setObjectName("drawingTabNew");
  newDrawingTab->setText("+");
  newDrawingTab->setToolTip("New drawing");
  newDrawingTab->setFixedSize(24, 24);
  newDrawingTab->setAutoRaise(true);
  docLayout->addWidget(newDrawingTab, 0, Qt::AlignVCenter);
  docLayout->addStretch(1);
  outer->addWidget(docStrip);
  wrapper->setLayout(outer);
  wrapper->setProperty("drawingTabStripInstalled", true);

  if (auto* ribbon = window->findChild<QTabWidget*>("ribbon")) {
    wrapper->setMinimumHeight(ribbon->height() + tabHeight);
    wrapper->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  }
}

EditorWindow::EditorWindow(QString developmentBranchLabel)
    : m_DevelopmentBranchLabel(std::move(developmentBranchLabel)) {
  m_State.measureAnnotationText = MeasureQtText;
  // ADDPOINTTABLE opens the point table dialog in this editor rather than asking typed prompts (REQ-474).
  m_State.addPointTableDialogAvailable = true;
  // REQ-485: ALIGNMENT with no arguments and CREATEALIGNMENTFROMOBJECTS open the Create Alignment dialogs.
  m_State.createAlignmentDialogAvailable = true;
  // Issue #1083: before any drawing can open, so the zone, grid readouts and the online map work
  // without Drawing Settings having been opened first.
  LoadCoordinateSystemDictionaries();
  InitUpdates(); InitAutosave(UserDataDirectory());
  setObjectName("GoSurveyQtEditor");
  const QString title = m_DevelopmentBranchLabel.isEmpty()
      ? QString("GoSurvey") : QString("GoSurvey — ") + m_DevelopmentBranchLabel;
  setWindowTitle(title);
  setWindowFlag(Qt::FramelessWindowHint);
  setMinimumSize(820, 540);
  setWindowIcon(QIcon(QtAsset("icons/app.ico")));
  resize(1500, 950);
  setDockNestingEnabled(true);
  // Tab zero is the Start page; a drawing becomes active only after the user opens one.
  m_State.activeDrawingIdx = 0;
  // The state type keeps a drawing slot for engine-only callers, but the editor must not expose
  // or initialize a drawing until the user chooses New Drawing (or opens an existing file).
  if (m_State.drawingTabs.size() > 1) m_State.drawingTabs.pop_back();
  if (m_State.documents.size() > 1) m_State.documents.pop_back();
  m_State.nextDrawingNumber = 1;
  m_State.prevDrawingIdx = 0;
  LoadBundledBlockLibrary(m_State, m_Log);

  auto* center = new QWidget(this);
  auto* centerLayout = new QVBoxLayout(center);
  centerLayout->setContentsMargins(0, 0, 0, 0);
  centerLayout->setSpacing(0);
  m_Tabs = new DrawingDocumentTabBar(this);
  m_Tabs->setObjectName("drawingTabs");
  m_Tabs->setAutoHide(false);
  m_Tabs->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
  m_Pages = new QStackedWidget(center);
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

  auto* modelPage = new QWidget(m_Pages);
  auto* modelLayout = new QVBoxLayout(modelPage);
  modelLayout->setContentsMargins(0, 0, 0, 0);
  m_Viewport = new EditorViewport(m_State, m_Log, modelPage);
  m_Viewport->changed = [this] { ResetDraftingInput(); Refresh(); };
  m_Viewport->refreshRequested = [this] { Refresh(); };
  // Issue #1084: a part picture finished inside the viewport's paint; update the palette afterwards.
  m_Viewport->partThumbnailsChanged = [this] {
    QTimer::singleShot(0, this, [this] {
      if (auto* palette = findChild<QDialog*>("pipeFittingPalette"); palette && palette->isVisible())
        RefreshPipeFittingPalette(palette);
    });
  };
  m_Viewport->contextMenuRequested = [this](const QPoint& position) { ShowDrawingContextMenu(position); };
  m_Viewport->thumbnailReady = [this] {
    QTimer::singleShot(0, this, [this] { RefreshRecentDrawings(); });
  };
  m_Viewport->textEntered = [this](const QString& text) { if (m_CommandBar->isHidden()) m_CommandBar->ToggleVisible(); m_Command->setFocus(); m_Command->insert(text); };
  m_Viewport->cursorChanged = [this](double x, double y, double z) {
    m_DynamicCursor = {x + m_State.drawing.worldDocumentOriginX, y + m_State.drawing.worldDocumentOriginY, z};
    const auto local = ucs::WorldToTypedPoint(m_State.activeUcs, m_DynamicCursor);  // as typed (#1797)
    const QString readout = QString("%1  X %2   Y %3   Z %4").arg(CadUcsIsWorld(m_State) ? "WCS" : "UCS")
        .arg(local.x, 0, 'f', 4).arg(local.y, 0, 'f', 4).arg(local.z, 0, 'f', 4)
        + (m_State.alignmentCursorReadout.empty() ? QString() : QString("   |   ") + QString::fromUtf8(m_State.alignmentCursorReadout.c_str()));
    // Elided, never clipped: a coordinate missing its first digits would read as a valid one.
    m_Coordinates->setText(m_Coordinates->fontMetrics().elidedText(readout, Qt::ElideRight, m_Coordinates->contentsRect().width()));
    m_Coordinates->setToolTip(readout);
    RefreshDraftingInput();
  };
  modelLayout->addWidget(m_Viewport, 1);
  m_Pages->addWidget(modelPage);
  centerLayout->addWidget(m_Pages, 1);
  // The layout tabs share the status bar's row, so the drawing keeps the height of a row of their own.
  auto* spaceBar = new QWidget(this);
  spaceBar->setObjectName("paperSpaceBar");
  spaceBar->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  auto* spaceRow = new QHBoxLayout(spaceBar);
  spaceRow->setContentsMargins(2, 0, 8, 0);
  spaceRow->setSpacing(4);
  m_SpaceTabs = new DrawingDocumentTabBar(spaceBar, DrawingDocumentTabBar::Kind::Space);
  m_SpaceTabs->setObjectName("paperSpaceTabs");
  m_SpaceTabs->setContextMenuPolicy(Qt::CustomContextMenu);
  spaceRow->addWidget(m_SpaceTabs);
  auto* manageLayouts = new QToolButton(spaceBar);
  manageLayouts->setObjectName("manageLayoutsButton");
  manageLayouts->setText("☰");
  manageLayouts->setToolTip("Manage layouts");
  manageLayouts->setAccessibleName("Manage layouts");
  manageLayouts->setFixedSize(22, 20);
  manageLayouts->setAutoRaise(true);
  spaceRow->addWidget(manageLayouts);
  spaceRow->addStretch(1);
  setCentralWidget(center);
  BuildRibbon();
  BuildDocks();
  UpdateChromeIcons();
  m_Coordinates = new QLabel(this);
  m_Coordinates->setObjectName("statusCoordinates");
  statusBar()->setMinimumHeight(28);
  // All permanent: QStatusBar hides its other items while a message shows, and the layout tabs must stay.
  statusBar()->addPermanentWidget(spaceBar, 1);
  auto* notice = new QLabel(this);
  notice->setObjectName("statusNotice");
  notice->hide();
  statusBar()->addPermanentWidget(notice);
  m_Coordinates->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  m_Coordinates->setMinimumWidth(0);
  m_Coordinates->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred); // the readout gives way, never the tools
  statusBar()->setSizeGripEnabled(false);
  BuildDraftingInput();
  auto* grid = new QToolButton(this);
  grid->setObjectName("draftGrid"); grid->setText("GRID"); grid->setCheckable(true); grid->setChecked(true);
  grid->setProperty("draftingMode", true);
  statusBar()->addPermanentWidget(grid);
  connect(grid, &QToolButton::toggled, this, [this](bool on) { m_Viewport->SetGrid(on); });
  auto* annotationScale = new QComboBox(this);
  annotationScale->setObjectName("statusAnnotationScale");
  annotationScale->setMinimumWidth(80);
  annotationScale->setAccessibleName("Annotation scale");
  annotationScale->setToolTip("Current annotation scale");
  annotationScale->setMaxVisibleItems(14);
  annotationScale->setStyleSheet(PopupComboStyleSheet());
  statusBar()->addPermanentWidget(annotationScale);
  connect(annotationScale, &QComboBox::activated, this, [this](int index) {
    if (index < 0 || index >= static_cast<int>(m_State.drawing.annotationScales.size()) ||
        index == m_State.currentAnnotationScaleIndex) return;
    SetCurrentAnnotationScaleIndex(m_State, index);
    Refresh();
  });
  // The model-space zoom presets (REQ-458) are replaced by the annotation scale control (D-2026-11-06-a):
  // choosing a scale resizes annotative objects and never moves the view.
  auto* multiSelect = new QToolButton(this);
  multiSelect->setText("MULTI"); multiSelect->setCheckable(true);
  multiSelect->setProperty("draftingMode", true);
  multiSelect->setChecked(m_State.multiSelectionEnabled);
  multiSelect->setAccessibleName("Multi Selection");
  multiSelect->setToolTip("Multi Selection: disambiguate overlapping linework picks.");
  statusBar()->addPermanentWidget(multiSelect);
  connect(multiSelect, &QToolButton::toggled, this, [this](bool on) {
    m_State.multiSelectionEnabled = on;
    if (!on) { m_State.viewportPickCandidates.clear(); m_State.viewportPickAmbiguous = false; }
    m_Viewport->update();
  });
  statusBar()->addPermanentWidget(m_Coordinates, 1);
  statusBar()->addPermanentWidget(new VisibleSizeGrip(this));
  connect(new QShortcut(QKeySequence(Qt::Key_F7), this), &QShortcut::activated, grid, &QToolButton::toggle);
  auto* service = new QTimer(this);
  service->setInterval(33);
  connect(service, &QTimer::timeout, this, [this] {
    ServiceTelemetry();
    ServiceUpdate();
    const auto before = m_State.cadGpuRevision;
    const auto logSize = m_Log.size();
    TickSurfaceRebuilds(m_State, m_Log); ServicePointCloudImport(); TickVolumeDashboard(m_State);
    RefreshProjects();
    if (before != m_State.cadGpuRevision || logSize != m_Log.size()) Refresh();
    else ServiceUiRequests();
  });
  service->start();
  connect(m_Tabs, &QTabBar::currentChanged, this, [this](int index) { if (!m_Refreshing) SwitchDrawing(index); });
  connect(m_Tabs, &QTabBar::tabCloseRequested, this, [this](int index) { CloseDrawing(index); });
  connect(m_SpaceTabs, &QTabBar::currentChanged, this, [this](int tab) {
    if (m_Refreshing || tab < 0 || m_State.activeDrawingIdx == 0) return;
    const int space = tab == 0 ? kModelSpaceIndex : tab - 1;
    if (space != m_State.activeSpaceIndex) { SetActiveSpace(m_State, space); Refresh(); }
  });
  connect(m_SpaceTabs, &QTabBar::customContextMenuRequested, this, [this](const QPoint& pos) {
    const int tab = m_SpaceTabs->tabAt(pos);
    if (tab <= 0) return;
    const int layoutIndex = tab - 1;
    QMenu menu(this);
    menu.setObjectName("layoutTabContextMenu");
    menu.addAction("Set Current", this, [this, layoutIndex] { SetActiveSpace(m_State, layoutIndex); Refresh(); });
    menu.addAction("Page Setup Manager…", this, [this, layoutIndex] { ShowPageSetupManager(layoutIndex); });
    menu.addAction("Viewports…", this, [this, layoutIndex] { SetActiveSpace(m_State, layoutIndex); m_State.showViewportsWindow = true; Refresh(); });
    menu.addSeparator();
    auto* duplicate = menu.addAction("Duplicate", this, [this, layoutIndex] {
      if (ActiveDrawingReadOnly() || layoutIndex >= static_cast<int>(m_State.drawing.paperLayouts.size())) return;
      CopyPaperLayout(m_State, layoutIndex, {}, m_Log);
      Refresh();
    });
    duplicate->setEnabled(!ActiveDrawingReadOnly());
    menu.addSeparator();
    menu.addAction("Rename…", this, [this, layoutIndex] {
      if (ActiveDrawingReadOnly()) return;
      bool ok = false;
      const QString name = QInputDialog::getText(this, "Rename Layout", "Layout name:", QLineEdit::Normal,
          QString::fromUtf8(m_State.drawing.paperLayouts[static_cast<size_t>(layoutIndex)].name.c_str()), &ok).trimmed();
      if (!ok || name.isEmpty()) return;
      const auto before = m_Log.size();
      HandleLayoutCommand("RENAME " + m_State.drawing.paperLayouts[static_cast<size_t>(layoutIndex)].name + " " + name.toUtf8().toStdString(), m_State, m_Log);
      if (m_Log.size() > before && m_Log.back().find("renamed") == std::string::npos) QMessageBox::warning(this, "Rename Layout", QString::fromUtf8(m_Log.back().c_str()));
      Refresh();
    });
    menu.addAction("Delete", this, [this, layoutIndex] {
      if (ActiveDrawingReadOnly() || layoutIndex >= static_cast<int>(m_State.drawing.paperLayouts.size())) return;
      const QString name = QString::fromUtf8(m_State.drawing.paperLayouts[static_cast<size_t>(layoutIndex)].name.c_str());
      if (QMessageBox::question(this, "Delete Layout", "Delete layout “" + name + "”? This can be undone.") != QMessageBox::Yes) return;
      DeletePaperLayout(m_State, layoutIndex); Refresh();
    });
    menu.exec(m_SpaceTabs->mapToGlobal(pos));
  });
  connect(manageLayouts, &QToolButton::clicked, this, &EditorWindow::ShowLayoutManager);
  QSettings settings;
  restoreGeometry(settings.value("editor/geometry").toByteArray());
  // Comfortable side panels by default; a saved layout keeps the widths the user chose.
  resizeDocks({m_PropertiesDock, m_ToolspaceDock}, {260, 260}, Qt::Horizontal);
  restoreState(settings.value("editor/layout").toByteArray(), 2);
  Refresh();
  qApp->installEventFilter(this);
}

void EditorWindow::EnableTelemetry() {
  if (m_TelemetryTask)
    return;
  const char* channel = m_State.updatePrefs.useBetaChannel ? "beta" : "stable";
  try {
    m_TelemetryTask = telemetry::BeginTelemetryPing(GOSURVEY_VERSION_FULL, channel);
  } catch (...) {
    // Telemetry is best effort; even worker creation failure is invisible to the user.
  }
}

void EditorWindow::ServiceTelemetry() {
  telemetry::PollTelemetryTask(m_TelemetryTask);
}
void EditorWindow::InitializeStartup() {
  m_StartupInitialized = true;
  StartAutosave();
  // The entry point exits its splash wait when the worker marks the task done, before the UI
  // thread has consumed that result. Resolve it here so only a confirmed offer takes priority;
  // a completed no-update check must return to Idle before REQ-336 evaluates startup eligibility.
  ServiceUpdate();
  // REQ-078 before REQ-336: when the startup check found an update or recovery ran, What's New does not auto-open.
  if (CheckForAutosaveRecovery(false) || UpdateBlocksLaunch()) m_WhatsNewAutoOpened = true;
  MaybeAutoOpenWhatsNew();
}

void EditorWindow::MaybeAutoOpenWhatsNew() {
  if (!m_StartupInitialized || m_WhatsNewAutoOpened || m_State.activeDrawingIdx != 0 ||
      !WhatsNewShouldAutoOpen(GOSURVEY_VERSION_FULL, m_State.whatsNewDismissedVersion, false))
    return;
  m_WhatsNewAutoOpened = true;
  ShowWhatsNew();
}

namespace {
}  // namespace

void EditorWindow::ShowViewportsManager() {
  const int layoutIndex = m_State.activeSpaceIndex;
  if (layoutIndex < 0 || layoutIndex >= static_cast<int>(m_State.drawing.paperLayouts.size())) {
    QMessageBox::information(this, "Viewports", "Switch to a paper layout first."); return;
  }
  QDialog dialog(this); dialog.setObjectName("viewportsManager"); dialog.setWindowTitle("Viewports — " + QString::fromUtf8(m_State.drawing.paperLayouts[static_cast<size_t>(layoutIndex)].name.c_str())); dialog.resize(450, 350);
  auto* outer = new QVBoxLayout(&dialog);
  auto* list = new QListWidget(&dialog); list->setObjectName("viewportsList");
  list->setSelectionMode(QAbstractItemView::ExtendedSelection); outer->addWidget(list, 1);
  auto* controlRow = new QHBoxLayout(); outer->addLayout(controlRow);
  auto* viewportOn = new QCheckBox("On", &dialog); viewportOn->setObjectName("viewportOn"); controlRow->addWidget(viewportOn);
  auto* viewportLock = new QCheckBox("Display locked", &dialog); viewportLock->setObjectName("viewportDisplayLock"); controlRow->addWidget(viewportLock);
  auto* viewportHidePlot = new QCheckBox("Hide in plots", &dialog); viewportHidePlot->setObjectName("viewportHidePlot"); controlRow->addWidget(viewportHidePlot);
  auto* annotationScaleRow = new QHBoxLayout(); outer->addLayout(annotationScaleRow);
  annotationScaleRow->addWidget(new QLabel("Annotative scale:", &dialog));
  auto* annotationScale = new QComboBox(&dialog); annotationScale->setObjectName("viewportAnnotationScale");
  for (const CadAnnotationScale& scale : m_State.drawing.annotationScales)
    annotationScale->addItem(QString::fromUtf8(scale.name.c_str()), QString::fromUtf8(scale.name.c_str()));
  if (annotationScale->count() == 0) {
    annotationScale->addItem("No annotation scales");
    annotationScale->setEnabled(false);
  }
  annotationScaleRow->addWidget(annotationScale, 1);
  auto* drawingScaleRow = new QHBoxLayout(); outer->addLayout(drawingScaleRow);
  drawingScaleRow->addWidget(new QLabel("Viewport drawing scale:", &dialog));
  auto* drawingScale = new QComboBox(&dialog); drawingScale->setObjectName("viewportDrawingScale");
  for (const CadAnnotationScale& scale : m_State.drawing.annotationScales)
    drawingScale->addItem(QString::fromUtf8(scale.name.c_str()), QString::fromUtf8(scale.name.c_str()));
  if (drawingScale->count() == 0) {
    drawingScale->addItem("No drawing scales");
    drawingScale->setEnabled(false);
  }
  drawingScaleRow->addWidget(drawingScale, 1);
  auto* row = new QHBoxLayout(); outer->addLayout(row);
  auto* add = new QPushButton("Add viewport", &dialog); add->setObjectName("viewportAdd");
  auto* scale = new QPushButton("Set scale…", &dialog); scale->setObjectName("viewportScale");
  auto* remove = new QPushButton("Delete viewport", &dialog); remove->setObjectName("viewportDelete");
  auto* close = new QPushButton("Close", &dialog); close->setObjectName("viewportClose");
  row->addWidget(add); row->addWidget(scale); row->addWidget(remove); row->addStretch(); row->addWidget(close);
  const bool writable = !ActiveDrawingReadOnly(); add->setEnabled(writable); scale->setEnabled(writable); remove->setEnabled(writable);
  auto refill = [&] {
    list->clear(); const auto& viewports = m_State.drawing.paperLayouts[static_cast<size_t>(layoutIndex)].viewports;
    for (size_t i = 0; i < viewports.size(); ++i) {
      const auto& vp = viewports[i];
      list->addItem(QString("Viewport %1 — %2 · %3 × %4 in")
          .arg(i + 1).arg(QString::fromUtf8(PlotScaleLabel(m_State.drawing.drawingInsUnits, vp.safeScale()).c_str()))
          .arg(vp.paperWIn, 0, 'f', 2).arg(vp.paperHIn, 0, 'f', 2));
    }
    if (list->count() > 0) list->setCurrentRow(std::clamp(m_State.selectedViewportIndex, 0, list->count() - 1));
    if (list->selectedItems().empty() && list->currentItem()) list->currentItem()->setSelected(true);
    {
      std::vector<int> selected;
      for (QListWidgetItem* item : list->selectedItems()) selected.push_back(list->row(item));
      std::sort(selected.begin(), selected.end());
      m_State.selectedViewports = selected;
      m_State.selectedViewportIndex = selected.empty() ? -1 : selected.back();
      m_State.selectedViewportLayout = selected.empty() ? -1 : layoutIndex;
    }
    const int selected = list->currentRow();
    const bool hasViewport = selected >= 0 && static_cast<size_t>(selected) < viewports.size();
    const QSignalBlocker onBlock(viewportOn), lockBlock(viewportLock), hidePlotBlock(viewportHidePlot);
    viewportOn->setChecked(hasViewport && viewports[static_cast<size_t>(selected)].on);
    viewportLock->setChecked(hasViewport && viewports[static_cast<size_t>(selected)].locked);
    viewportHidePlot->setChecked(hasViewport && viewports[static_cast<size_t>(selected)].hidePlot);
    viewportOn->setEnabled(writable && hasViewport);
    viewportLock->setEnabled(writable && hasViewport);
    viewportHidePlot->setEnabled(writable && hasViewport);
    const std::string effectiveScale = hasViewport
        ? CadActiveAnnotationScaleName(&m_State.drawing.annotationScales, m_State.currentAnnotationScaleIndex,
                                       &viewports[static_cast<size_t>(selected)], m_State.drawing.modelUnitsPerPlottedInch)
        : std::string{};
    const QSignalBlocker block(annotationScale);
    const int scaleIndex = annotationScale->findData(QString::fromUtf8(effectiveScale.c_str()));
    annotationScale->setCurrentIndex(scaleIndex);
    annotationScale->setEnabled(writable && hasViewport && scaleIndex >= 0);
    int drawingScaleIndex = -1;
    if (hasViewport) {
      const float actual = viewports[static_cast<size_t>(selected)].scaleModelPerPaperIn;
      for (int i = 0; i < static_cast<int>(m_State.drawing.annotationScales.size()); ++i) {
        const float ratio = CadAnnotationScaleModelUnitsPerPlottedInch(m_State.drawing.annotationScales[static_cast<size_t>(i)]);
        if (std::fabs(actual - ratio) <= std::max(1.e-5f, std::fabs(ratio) * 1.e-5f)) {
          drawingScaleIndex = i;
          break;
        }
      }
    }
    const QSignalBlocker drawingScaleBlock(drawingScale);
    drawingScale->setCurrentIndex(drawingScaleIndex);
    drawingScale->setEnabled(writable && !m_State.drawing.annotationScales.empty() && !m_State.selectedViewports.empty());
    const bool canScale = writable && hasViewport && !viewports[static_cast<size_t>(selected)].locked;
    scale->setEnabled(canScale); remove->setEnabled(writable && list->currentRow() >= 0);
  };
  refill();
  auto applyViewportControl = [&](bool Viewport::*field, bool value, const char* description) {
    const int rowIndex = list->currentRow();
    auto& viewports = m_State.drawing.paperLayouts[static_cast<size_t>(layoutIndex)].viewports;
    if (!writable || rowIndex < 0 || static_cast<size_t>(rowIndex) >= viewports.size()) return;
    Viewport& viewport = viewports[static_cast<size_t>(rowIndex)];
    if (viewport.*field == value) return;
    PushUndoSnapshot(m_State, description);
    viewport.*field = value;
    BumpCadGpuCache(m_State);
    Refresh();
    refill();
  };
  connect(viewportOn, &QCheckBox::toggled, &dialog,
          [&, applyViewportControl](bool value) { applyViewportControl(&Viewport::on, value, "Viewport on/off"); });
  connect(viewportLock, &QCheckBox::toggled, &dialog,
          [&, applyViewportControl](bool value) { applyViewportControl(&Viewport::locked, value, "Viewport display lock"); });
  connect(viewportHidePlot, &QCheckBox::toggled, &dialog,
          [&, applyViewportControl](bool value) { applyViewportControl(&Viewport::hidePlot, value, "Viewport hide plot"); });
  connect(list, &QListWidget::currentRowChanged, &dialog, [&, writable](int rowIndex) {
    const auto& viewports = m_State.drawing.paperLayouts[static_cast<size_t>(layoutIndex)].viewports;
    const bool hasViewport = rowIndex >= 0 && static_cast<size_t>(rowIndex) < viewports.size();
    scale->setEnabled(writable && hasViewport && !viewports[static_cast<size_t>(rowIndex)].locked);
    remove->setEnabled(writable && rowIndex >= 0);
    const std::string effectiveScale = hasViewport
        ? CadActiveAnnotationScaleName(&m_State.drawing.annotationScales, m_State.currentAnnotationScaleIndex,
                                       &viewports[static_cast<size_t>(rowIndex)], m_State.drawing.modelUnitsPerPlottedInch)
        : std::string{};
    const QSignalBlocker block(annotationScale);
    annotationScale->setCurrentIndex(annotationScale->findData(QString::fromUtf8(effectiveScale.c_str())));
    annotationScale->setEnabled(writable && hasViewport && annotationScale->currentIndex() >= 0);
    const QSignalBlocker drawingScaleBlock(drawingScale);
    int drawingScaleIndex = -1;
    if (hasViewport) {
      const float actual = viewports[static_cast<size_t>(rowIndex)].scaleModelPerPaperIn;
      for (int i = 0; i < static_cast<int>(m_State.drawing.annotationScales.size()); ++i) {
        const float ratio = CadAnnotationScaleModelUnitsPerPlottedInch(m_State.drawing.annotationScales[static_cast<size_t>(i)]);
        if (std::fabs(actual - ratio) <= std::max(1.e-5f, std::fabs(ratio) * 1.e-5f)) { drawingScaleIndex = i; break; }
      }
    }
    drawingScale->setCurrentIndex(drawingScaleIndex);
    drawingScale->setEnabled(writable && !m_State.drawing.annotationScales.empty() && !list->selectedItems().isEmpty());
  });
  connect(list, &QListWidget::itemSelectionChanged, &dialog, [&, writable] {
    std::vector<int> selected;
    for (QListWidgetItem* item : list->selectedItems()) selected.push_back(list->row(item));
    std::sort(selected.begin(), selected.end());
    m_State.selectedViewports = selected;
    m_State.selectedViewportIndex = selected.empty() ? -1 : selected.back();
    m_State.selectedViewportLayout = selected.empty() ? -1 : layoutIndex;
    drawingScale->setEnabled(writable && !m_State.drawing.annotationScales.empty() && !selected.empty());
  });
  connect(drawingScale, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, [&, writable](int index) {
    if (!writable || index < 0 || list->selectedItems().isEmpty()) return;
    const std::string name = drawingScale->itemData(index).toString().toUtf8().toStdString();
    HandleVpMatchScaleCommand(name, m_State, m_Log);
    BumpCadGpuCache(m_State);
    Refresh();
    refill();
    for (QListWidgetItem* item : list->selectedItems()) item->setSelected(true);
  });
  connect(annotationScale, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, [&, writable](int index) {
    const int viewportIndex = list->currentRow();
    if (!writable || index < 0 || viewportIndex < 0)
      return;
    auto& viewports = m_State.drawing.paperLayouts[static_cast<size_t>(layoutIndex)].viewports;
    if (static_cast<size_t>(viewportIndex) >= viewports.size())
      return;
    const std::string name = annotationScale->itemData(index).toString().toUtf8().toStdString();
    Viewport& viewport = viewports[static_cast<size_t>(viewportIndex)];
    if (viewport.annotationScaleName == name)
      return;
    PushUndoSnapshot(m_State, "Viewport annotative scale");
    viewport.annotationScaleName = name;
    BumpCadGpuCache(m_State);
    Refresh();
  });
  connect(add, &QPushButton::clicked, &dialog, [&] {
    PushUndoSnapshot(m_State, "Create viewport");
    const int index = AddViewport(m_State, layoutIndex); Refresh(); refill(); list->setCurrentRow(index);
  });
  connect(scale, &QPushButton::clicked, &dialog, [&] {
    const int index = list->currentRow(); if (index < 0) return;
    SelectViewport(m_State, index, false);
    bool ok = false;
    const auto& viewport = m_State.drawing.paperLayouts[static_cast<size_t>(layoutIndex)].viewports[static_cast<size_t>(index)];
    const QString value = QInputDialog::getText(&dialog, "Viewport Scale", "Scale (for example 1:50 or 50 model units/in):", QLineEdit::Normal,
        QString::fromUtf8(PlotScaleLabel(m_State.drawing.drawingInsUnits, viewport.safeScale()).c_str()), &ok);
    if (!ok) return;
    const auto previous = m_Log.size(); HandleVpscaleCommand(value.toUtf8().toStdString(), m_State, m_Log);
    if (m_Log.size() > previous && m_Log.back().find("could not read") != std::string::npos)
      QMessageBox::warning(&dialog, "Viewport Scale", QString::fromUtf8(m_Log.back().c_str()));
    Refresh(); refill(); list->setCurrentRow(index);
  });
  connect(remove, &QPushButton::clicked, &dialog, [&] {
    const int index = list->currentRow(); if (index < 0) return;
    if (QMessageBox::question(&dialog, "Delete Viewport", "Delete the selected viewport? This can be undone.") != QMessageBox::Yes) return;
    PushUndoSnapshot(m_State, "Delete viewport"); DeleteViewport(m_State, layoutIndex, index); Refresh(); refill();
  });
  connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
  dialog.exec(); Refresh();
}

void EditorWindow::showEvent(QShowEvent* event) {
  QMainWindow::showEvent(event);
#ifdef _WIN32
  // Qt reapplies the frameless flag while first showing the native window, so
  // restore the shell-facing styles after that transition.
  const HWND hwnd = reinterpret_cast<HWND>(winId());
  const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
  SetWindowLongPtrW(hwnd, GWL_STYLE, style | WS_CAPTION | WS_THICKFRAME | WS_SYSMENU |
      WS_MINIMIZEBOX | WS_MAXIMIZEBOX);
  SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
      SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
#endif
  if (auto* grip = findChild<QSizeGrip*>("editorResizeGrip"))
    grip->setVisible(!isMaximized() && !isFullScreen());
  if (statusBar() != nullptr && statusBar()->layout() != nullptr)
    statusBar()->layout()->setContentsMargins(2, 1, 2, 1);
  m_Tabs->updateGeometry();
  if (centralWidget()->layout()) centralWidget()->layout()->activate();
  m_Tabs->update();
  UpdateAdaptiveDocks();
  RefreshRecentProjects();
  RefreshRecentDrawings();
}

void EditorWindow::NewDrawing(std::uint32_t projectUid) {
  RefreshProjects();
  if (projectUid == 0 && m_State.activeDrawingIdx > 0 &&
      m_State.activeDrawingIdx < static_cast<int>(m_State.drawingTabs.size()))
    projectUid = m_State.drawingTabs[static_cast<size_t>(m_State.activeDrawingIdx)].projectUid;
  if (projectUid == 0) {
    QString templatePath = QString::fromUtf8(m_State.defaultDrawingTemplatePathUtf8);
    if (templatePath.isEmpty()) {
      const auto bundled = ResolveDefaultWorkspaceTemplateGstPath();
      if (bundled.empty()) {
        QMessageBox::warning(this, "New drawing", "GoSurvey’s default drawing template could not be found.");
        return;
      }
      templatePath = QString::fromStdWString(bundled.wstring());
    }
    CreateDrawingFromTemplate(0, templatePath);
    return;
  }
  CreateDrawingFromTemplate(projectUid);
}

bool EditorWindow::CreateDrawingFromTemplate(std::uint32_t projectUid, const QString& templatePath) {
  if (RefuseDrawingChangeDuringBlockEdit("New drawing")) return false;
  ++m_DocumentGeneration;
  RefreshProjects();
  const int previous = m_State.activeDrawingIdx;
  SaveDocumentToSnapshot(m_State, m_State.activeDrawingIdx);
  const int index = static_cast<int>(m_State.drawingTabs.size());
  m_State.drawingTabs.push_back({"Drawing " + std::to_string(m_State.nextDrawingNumber++), m_State.nextTabUid++});
  m_State.drawingTabs.back().projectUid = projectUid;
  m_State.documents.emplace_back();
  m_State.documents.back().content.display = m_State.defaultDrawingDisplay;
  RestoreDocumentFromSnapshot(m_State, index);
  m_State.activeDrawingIdx = index;
  m_State.prevDrawingIdx = index;
  LoadBundledBlockLibrary(m_State, m_Log);
  if (!templatePath.isEmpty()) {
    const QByteArray pathUtf8 = templatePath.toUtf8();
    const bool loaded = LoadGoSurveyTemplateFile(m_State, pathUtf8.constData(), m_Log);
    if (!loaded) {
      m_State.drawingTabs.pop_back();
      m_State.documents.pop_back();
      RestoreDocumentFromSnapshot(m_State, previous);
      m_State.activeDrawingIdx = previous;
      m_State.prevDrawingIdx = previous;
      m_Viewport->InvalidateGeometry();
      Refresh();
      QMessageBox::warning(this, "New drawing", "The selected template could not be loaded or validated. See the command log.");
      return false;
    }
    m_State.activeDocFilePath.clear();
    m_State.activeDocSavedRevision = m_State.cadGpuRevision;
  }
  m_Viewport->InvalidateGeometry();
  Refresh();
  return true;
}

void EditorWindow::ShowDrawingTemplateChooser() {
  QDialog dialog(this);
  dialog.setObjectName("drawingTemplateDialog");
  dialog.setWindowTitle("New Drawing");
  dialog.setMinimumSize(540, 300);
  auto* layout = new QVBoxLayout(&dialog);
  auto* heading = new QLabel("New Drawing", &dialog);
  heading->setStyleSheet("font-size:15px; font-weight:600;");
  layout->addWidget(heading);
  auto* intro = new QLabel("Choose a blank drawing or start from a template.", &dialog);
  layout->addWidget(intro);
  auto* list = new QListWidget(&dialog);
  list->setObjectName("drawingTemplateList");
  const auto choices = DiscoverDrawingTemplates();
  for (const auto& choice : choices) {
    auto* item = new QListWidgetItem(choice.label, list);
    item->setData(Qt::UserRole, choice.path);
    item->setData(Qt::UserRole + 1, choice.blank);
  }
  if (list->count()) list->setCurrentRow(0);
  list->hide();
  auto* tiles = new QWidget(&dialog);
  auto* grid = new QGridLayout(tiles);
  grid->setSpacing(8);
  // Let the empty-state card fill the viewport so no bare scroll-area strip is left below it.
  grid->setAlignment(Qt::AlignLeft);
  auto* group = new QButtonGroup(tiles);
  group->setExclusive(true);
  for (int row = 0; row < choices.size(); ++row) {
    const auto& choice = choices[row];
    auto* tile = new QPushButton(choice.label + "\n\n" + (choice.blank ?
        "Start with an empty drawing" : "Use this drawing template"), tiles);
    tile->setObjectName(QString("drawingTemplateTile%1").arg(row));
    tile->setCheckable(true);
    tile->setFixedSize(168, 84);
    tile->setIcon(style()->standardIcon(choice.blank ? QStyle::SP_FileIcon : QStyle::SP_DirIcon));
    tile->setIconSize(QSize(24, 24));
    group->addButton(tile, row);
    grid->addWidget(tile, row / 3, row % 3);
    connect(tile, &QPushButton::clicked, &dialog, [list, row] { list->setCurrentRow(row); });
    if (row == 0) tile->setChecked(true);
  }
  connect(list, &QListWidget::currentRowChanged, &dialog, [group](int row) {
    if (auto* button = group->button(row)) button->setChecked(true);
  });
  layout->addWidget(tiles, 1);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel | QDialogButtonBox::Open, &dialog);
  buttons->setObjectName("drawingTemplateButtons");
  buttons->button(QDialogButtonBox::Open)->setText("Create Drawing");
  buttons->button(QDialogButtonBox::Open)->setEnabled(list->currentItem() != nullptr);
  connect(list, &QListWidget::currentRowChanged, &dialog, [buttons](int row) {
    buttons->button(QDialogButtonBox::Open)->setEnabled(row >= 0);
  });
  connect(list, &QListWidget::itemDoubleClicked, &dialog, [&dialog](QListWidgetItem*) { dialog.accept(); });
  connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  layout->addWidget(buttons);
  m_ModalOpen = true;
  if (dialog.exec() == QDialog::Accepted && list->currentItem()) {
    const bool blank = list->currentItem()->data(Qt::UserRole + 1).toBool();
    CreateDrawingFromTemplate(0, blank ? QString{} : list->currentItem()->data(Qt::UserRole).toString());
  }
  m_ModalOpen = false;
}

void EditorWindow::OpenDrawing(const QString& path) {
  if (RefuseDrawingChangeDuringBlockEdit("Open drawing")) return;
  ++m_DocumentGeneration;
  const auto found = gsproj::FindProjectFor(std::filesystem::path(path.toStdWString()));
  std::uint32_t uid = 0;
  if (found.state == gsproj::FindState::Damaged) {
    QMessageBox::warning(this, "Open drawing", QString::fromUtf8(found.message.c_str()));
    return;
  }
  if (found.state == gsproj::FindState::Found) {
    uid = OpenProject(QString::fromStdWString(found.file.wstring()), false);
    if (!uid) return;
  }
  const int previous = m_State.activeDrawingIdx;
  bool hasPdfPlacements = false;
  if (!CreateDrawingFromTemplate(uid)) return;
  // Decide shared versus detached points from the loaded DWG to avoid treating opens as deletions.
  auto& openingTab = m_State.drawingTabs[m_State.activeDrawingIdx];
  openingTab.pointsMode = AppCommandState::DrawingTab::PointsMode::Unattached;
  openingTab.pointsBaseWorld.clear();
  openingTab.pointsRevision = 0;
  if (!OpenDrawingDocument(m_State, path.toUtf8().constData(), m_Log, &hasPdfPlacements)) {
    m_State.drawingTabs.pop_back();
    m_State.documents.pop_back();
    RestoreDocumentFromSnapshot(m_State, previous);
    m_State.activeDrawingIdx = previous;
    m_State.prevDrawingIdx = previous;
    QMessageBox::warning(this, "Open drawing", "The drawing could not be opened. See the command log.");
  } else {
    m_State.activeDocFilePath = path.toUtf8().toStdString();
    if (uid) {
      ApplyProjectFilesOnOpen(m_State, uid, m_State.activeDocFilePath, m_Log, hasPdfPlacements);
      RefreshProjectSurfaceReferences(m_State, uid, m_Log);
    }
    m_State.activeDocSavedRevision = m_State.cadGpuRevision;
    m_State.drawingTabs[m_State.activeDrawingIdx].name = QFileInfo(path).completeBaseName().toUtf8().toStdString();
    std::error_code ec;
    const auto abs = std::filesystem::absolute(std::filesystem::path(path.toStdWString()), ec);
    const auto recentPath = ec ? std::filesystem::path(path.toStdWString()) : abs;
    QueueRecentDrawing(m_State, QString::fromStdWString(recentPath.wstring()).toUtf8().toStdString());
    RefreshRecentDrawings();
  }
  m_Viewport->InvalidateGeometry();
  Refresh();
}

bool EditorWindow::SaveDrawing(DrawingSaveMode mode, bool command, const DrawingSavePrompt* destination) {
  if (m_State.activeDrawingIdx == 0) return true;
  if (WarnIfDrawingSaveRefused("Save drawing")) return false;
  RefreshProjects();
  const auto projectUid = m_State.drawingTabs[m_State.activeDrawingIdx].projectUid;
  for (const auto& session : m_State.openProjects) {
    if (session.uid == projectUid && session.readOnly) {
      QMessageBox::warning(this, "Read-only project", "This project was opened read-only. The drawing cannot be saved into it.");
      return false;
    }
  }
  RefreshLineLabels(m_State);  // the file holds what the drawing shows, even before the next repaint
  QString path = QString::fromUtf8(m_State.activeDocFilePath.c_str());
  size_t formatCount = 0;
  const auto* formats = DwgExportFormatRows(&formatCount);
  DwgSaveVersion version = DwgSaveVersion::R2018;
  if (!path.isEmpty()) {
    const std::string versionName = DwgVersionName(m_State.activeDocFilePath.c_str());
    for (size_t i = 0; i < formatCount; ++i) {
      if (formats[i].selectable && versionName == formats[i].displayName) {
        version = formats[i].version;
        break;
      }
    }
  }
  const bool saveCopy = mode == DrawingSaveMode::SaveCopy && !path.isEmpty();
  const bool defaultDxf = destination ? destination->dxf : path.endsWith(".dxf", Qt::CaseInsensitive);
  if (destination) version = destination->version;
  if (destination && !destination->path.isEmpty()) {
    path = destination->path;
  } else if (mode != DrawingSaveMode::QuickSave || path.isEmpty()) {
    if (command && !QSettings().value("editor/fileDialog", true).toBool()) {
      CancelActiveCommand(m_State, m_Log);
      m_DrawingSavePrompt.emplace(DrawingSavePrompt{mode, DrawingSavePrompt::Step::Format, version,
          m_State.drawingTabs[m_State.activeDrawingIdx].uid, {}, defaultDxf});
      m_Log.push_back("Enter file format [2018/2013/2010/2004/2000/DXF] <" +
          std::string(defaultDxf ? "DXF" : DwgSaveVersionDisplayName(version)) + ">, or ~ for the dialog:");
      m_Command->setFocus();
      return false;
    }
    const QString initial = path.isEmpty() ? QString::fromUtf8(m_State.drawingTabs[m_State.activeDrawingIdx].recoverySuggestedPath.c_str()) : path;
    QFileDialog dialog(this, "Save Drawing As", initial);
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    const QString dxfFilter = "AutoCAD 2018 ASCII DXF (*.dxf)";
    const auto applySuffix = [&dialog, dxfFilter](const QString& filter) {
      dialog.setDefaultSuffix(filter == dxfFilter ? "dxf" : "dwg");
    };
    connect(&dialog, &QFileDialog::filterSelected, &dialog, applySuffix);
    QStringList filters;
    std::vector<DwgSaveVersion> versions;
    for (size_t i = 0; i < formatCount; ++i) {
      if (!formats[i].selectable) continue;
      filters.push_back(QString::fromUtf8(formats[i].displayName) + " Drawing (*.dwg)");
      versions.push_back(formats[i].version);
    }
    filters.push_back(dxfFilter);
    dialog.setNameFilters(filters);
    const auto currentVersion = std::find(versions.begin(), versions.end(), version);
    if (defaultDxf)
      dialog.selectNameFilter(dxfFilter);
    else if (currentVersion != versions.end())
      dialog.selectNameFilter(filters.at(std::distance(versions.begin(), currentVersion)));
    applySuffix(dialog.selectedNameFilter());
    if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty()) return false;
    path = dialog.selectedFiles().first();
    const auto selectedFormat = filters.indexOf(dialog.selectedNameFilter());
    if (selectedFormat >= 0 && static_cast<size_t>(selectedFormat) < versions.size())
      version = versions[static_cast<size_t>(selectedFormat)];
    const QString extension = dialog.selectedNameFilter() == dxfFilter ? ".dxf" : ".dwg";
    if (!path.endsWith(extension, Qt::CaseInsensitive)) {
      QMessageBox::warning(this, "Save drawing", "Choose a filename ending in " + extension + ".");
      return false;
    }
  }
  if (path.endsWith(".dxf", Qt::CaseInsensitive) &&
      QMessageBox::warning(this, "Save DXF",
          "DXF can omit GoSurvey-specific drawing data. Use DWG to keep the complete drawing. Save as DXF?",
          QMessageBox::Save | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Save)
    return false;
  const bool dwgSave = !path.endsWith(".dxf", Qt::CaseInsensitive);
  const auto sourceLosses = dwgSave ? ComputeDwgSourceExportLosses(m_State, version) : std::vector<DwgExportLoss>{};
  const bool hasDwgLoss = !sourceLosses.empty();
  if (hasDwgLoss) {
    QStringList lines;
    for (const auto& loss : sourceLosses)
      lines.append(QString("%1 %2").arg(loss.count).arg(QString::fromUtf8(loss.label.c_str())));
    QMessageBox warning(QMessageBox::Warning, "Save drawing",
                        "Saving this DWG will omit some objects or object data. Save anyway?",
                        QMessageBox::Save | QMessageBox::Cancel, this);
    warning.setInformativeText("Choose Show Details for the affected classes and counts.");
    warning.setDetailedText(lines.join('\n'));
    warning.setDefaultButton(QMessageBox::Cancel);
    if (warning.exec() != QMessageBox::Save)
      return false;
  }
  const auto exportVersion = std::exchange(m_State.dwgExportVersion, version);
  const std::size_t logBefore = m_Log.size();
  const bool saved = SaveDrawingDocument(m_State, path.toUtf8().constData(), m_Log, hasDwgLoss);
  m_State.dwgExportVersion = exportVersion;
  if (!saved) {
    const QString detail = m_Log.size() > logBefore ? QString::fromUtf8(m_Log.back().c_str()) : QStringLiteral("The drawing could not be saved. See the command log.");
    QMessageBox::warning(this, "Save drawing", detail); Refresh(); return false;
  }
  if (saveCopy) {
    Refresh();
    return true;
  }
  if (hasDwgLoss) {
    m_State.drawing.sourceDrawing.skippedClasses.clear();
    auto& doc = m_State.documents[static_cast<size_t>(m_State.activeDrawingIdx)];
    for (auto& snapshot : doc.undoStack)
      snapshot.content.sourceDrawing.skippedClasses.clear();
    for (auto& snapshot : doc.redoStack)
      snapshot.content.sourceDrawing.skippedClasses.clear();
  }
  m_State.activeDocFilePath = path.toUtf8().toStdString(); m_State.activeDocSavedRevision = m_State.cadGpuRevision;
  m_State.drawingTabs[m_State.activeDrawingIdx].recoverySuggestedPath.clear(); OnDrawingSaved(m_State.drawingTabs[m_State.activeDrawingIdx].uid);
  SyncProjectFilesOnSave(m_State, m_State.activeDrawingIdx, path.toUtf8().toStdString(), m_Log);
  m_State.drawingTabs[m_State.activeDrawingIdx].name = QFileInfo(path).completeBaseName().toUtf8().toStdString();
  std::error_code ec;
  const auto abs = std::filesystem::absolute(std::filesystem::path(path.toStdWString()), ec);
  const auto recentPath = ec ? std::filesystem::path(path.toStdWString()) : abs;
  QueueRecentDrawing(m_State, QString::fromStdWString(recentPath.wstring()).toUtf8().toStdString());
  SaveDocumentToSnapshot(m_State, m_State.activeDrawingIdx);
  RefreshRecentDrawings();
  Refresh();
  return true;
}

bool EditorWindow::SaveDrawingTemplate() {
  if (m_State.activeDrawingIdx <= 0 || m_State.activeDrawingIdx >= static_cast<int>(m_State.drawingTabs.size())) {
    QMessageBox::information(this, "Save as Template", "Open a drawing before saving a template.");
    return false;
  }
  if (WarnIfDrawingSaveRefused("Save as Template")) return false;

  const auto userDataDirectory = UserDataDirectory();
  if (userDataDirectory.empty()) {
    QMessageBox::warning(this, "Save as Template", "The personal GoSurvey data folder is unavailable.");
    return false;
  }
  const auto templateDirectory = userDataDirectory / "drawing-templates";
  std::error_code directoryError;
  std::filesystem::create_directories(templateDirectory, directoryError);
  if (directoryError) {
    QMessageBox::warning(this, "Save as Template", "The personal template folder could not be created.");
    return false;
  }

  const auto& tab = m_State.drawingTabs[static_cast<size_t>(m_State.activeDrawingIdx)];
  QString baseName = QString::fromUtf8(tab.name.c_str()).trimmed();
  if (!m_State.activeDocFilePath.empty())
    baseName = QFileInfo(QString::fromUtf8(m_State.activeDocFilePath.c_str())).completeBaseName();
  if (baseName.isEmpty()) baseName = "Drawing Template";
  const QString initialPath = QString::fromStdWString((templateDirectory / (baseName + ".gst").toStdWString()).wstring());
  QFileDialog dialog(this, "Save as Template", initialPath, "GoSurvey template (*.gst)");
  dialog.setObjectName("saveDrawingTemplateDialog");
  dialog.setAcceptMode(QFileDialog::AcceptSave);
  dialog.setFileMode(QFileDialog::AnyFile);
  dialog.setDefaultSuffix("gst");
  dialog.setOption(QFileDialog::DontUseNativeDialog, true);

  m_ModalOpen = true;
  const bool accepted = dialog.exec() == QDialog::Accepted;
  m_ModalOpen = false;
  if (!accepted) return false;

  QString path = dialog.selectedFiles().value(0);
  if (path.isEmpty()) return false;
  if (!path.endsWith(".gst", Qt::CaseInsensitive)) path += ".gst";
  if (!SaveGoSurveyTemplateFile(m_State, path.toUtf8().constData(), m_Log)) {
    QMessageBox::warning(this, "Save as Template", "The template could not be saved. See the command log.");
    return false;
  }
  return true;
}

void EditorWindow::CloseDrawing(int index) {
  if (index <= 0) return;
  if (RefuseDrawingChangeDuringBlockEdit("Close drawing") || !SwitchDrawing(index)) return;
  if (!ConfirmSave()) return;
  const auto uid = m_State.drawingTabs[index].projectUid;
  if (uid && !ProjectsWithUnsavedPoints(m_State, uid, m_Log).empty()) {
    QMessageBox::warning(this, "Unsaved project points", "Project points could not be saved. Resolve the write error before closing this drawing.");
    return;
  }
  CancelActiveCommand(m_State, m_Log); OnDrawingClosed(m_State.drawingTabs[index].uid);
  m_State.drawingTabs.erase(m_State.drawingTabs.begin() + index);
  m_State.documents.erase(m_State.documents.begin() + index);
  const int next = std::min(index, static_cast<int>(m_State.drawingTabs.size()) - 1);
  ++m_DocumentGeneration;
  RestoreDocumentFromSnapshot(m_State, next);
  m_State.activeDrawingIdx = next;
  m_State.prevDrawingIdx = next;
  for (auto it = m_State.openProjects.begin(); it != m_State.openProjects.end();) {
    const bool used = std::any_of(m_State.drawingTabs.begin(), m_State.drawingTabs.end(),
        [&](const auto& tab) { return tab.projectUid == it->uid; });
    if (used) { ++it; continue; }
    FlushProjectPointDb(*it, m_Log);
    if (!it->readOnly) gsproj::Release(it->project.file, it->me);
    it = m_State.openProjects.erase(it);
  }
  m_Viewport->InvalidateGeometry();
  Refresh();
}

void EditorWindow::closeEvent(QCloseEvent* event) {
  if (RefuseDrawingChangeDuringBlockEdit("Exit GoSurvey")) { event->ignore(); return; }
  for (auto* child : findChildren<QMainWindow*>())
    if (child->parentWidget() == this && !child->close()) { event->ignore(); return; }
  const int previous = m_State.activeDrawingIdx;
  for (int i = 1; i < static_cast<int>(m_State.drawingTabs.size()); ++i) {
    SwitchDrawing(i);
    if (!ConfirmSave()) { SwitchDrawing(previous); event->ignore(); return; }
  }
  if (!ProjectsWithUnsavedPoints(m_State, 0, m_Log).empty()) {
    QMessageBox::warning(this, "Unsaved project points", "Project points could not be saved. Resolve the write error before exiting.");
    SwitchDrawing(previous);
    event->ignore();
    return;
  }
  QSettings settings;
  settings.setValue("editor/geometry", saveGeometry());
  settings.setValue("editor/layout", saveState(1));
  // REQ-078: the installer starts only once every save prompt is settled, as the last step
  // before closing. If it cannot start (the user declined elevation, or the launch failed) the
  // application stays open and the update dialog reports why, rather than quitting without
  // having updated.
  if (m_UpdateExitPending && !m_LaunchInstaller(*m_Update)) {
    m_UpdateExitPending = false;
    // A declined elevation prompt reports "back to the offer", but the installer is already
    // downloaded and verified: offer Install again, not a second download.
    if (m_Update->phase == update::Phase::UpdateReady) m_Update->phase = update::Phase::ReadyToLaunch;
    SwitchDrawing(previous);
    event->ignore();
    return;
  }
  ShutdownAutosave(); event->accept();
}

namespace {
// The labels from the root down to \p item, used to find the same row again after a rebuild.
QString ToolspaceItemPath(const QTreeWidgetItem* item) {
  QStringList parts;
  for (; item; item = item->parent()) parts.prepend(item->text(0));
  return parts.join(QChar(0x1f));
}

// A tracked file's glyph follows its kind: PDFs, drawings, point clouds, and anything else as a plain file.
toolspace::Glyph TrackedItemGlyph(const QString& path) {
  const QString suffix = QFileInfo(path).suffix().toLower();
  if (suffix == "pdf") return toolspace::Glyph::PdfFile;
  if (suffix == "dwg") return toolspace::Glyph::Drawing;
  if (suffix == "e57" || suffix == "las" || suffix == "laz" || suffix == "pts" || suffix == "ptx")
    return toolspace::Glyph::PointCloudFile;
  return toolspace::Glyph::GenericFile;
}

// Rebuilds one Toolspace tree with \p fill. Rows that were expanded or selected stay so, unless the tree is new.
// Rows that did not exist before keep the state \p fill gave them, so a new folder opens by default.
template <typename Fill>
void RebuildToolspaceTree(QTreeWidget* tree, Fill fill) {
  const bool initialTree = tree->topLevelItemCount() == 0;
  QSet<QString> previous;
  QSet<QString> expanded;
  QString currentItem;
  for (QTreeWidgetItemIterator it(tree); *it; ++it) {
    previous.insert(ToolspaceItemPath(*it));
    if ((*it)->isExpanded()) expanded.insert(ToolspaceItemPath(*it));
    if ((*it) == tree->currentItem()) currentItem = ToolspaceItemPath(*it);
  }
  tree->clear();
  fill();
  if (!initialTree) for (QTreeWidgetItemIterator it(tree); *it; ++it) {
    const QString path = ToolspaceItemPath(*it);
    if (previous.contains(path)) (*it)->setExpanded(expanded.contains(path));
    if (path == currentItem) tree->setCurrentItem(*it);
  }
}
}  // namespace

void EditorWindow::RefreshToolspace() {
  // The Toolspace trees and buttons exist only after BuildDocks(); a refresh before that has nothing to update.
  if (!m_ToolspaceRefresh || !m_ToolspaceProjectHealth || !m_ToolspaceAddPdf || !m_ToolspaceProject || !m_Toolspace || !m_ToolspaceSettings) return;
  const int drawingIdx = m_State.activeDrawingIdx;
  const bool drawingOpen = drawingIdx > 0 && drawingIdx < static_cast<int>(m_State.drawingTabs.size());
  const std::uint32_t activeProject = drawingOpen ? m_State.drawingTabs[static_cast<size_t>(drawingIdx)].projectUid : 0;
  const bool dark = !qApp->property("cadLightTheme").toBool();
  // Button state is cheap, so it is set before the key check that skips rebuilding the trees.
  m_ToolspaceProjectHealth->setEnabled(activeProject != 0);
  m_ToolspaceRefresh->setEnabled(activeProject != 0 && !ActiveDrawingReadOnly());
  m_ToolspaceAddPdf->setEnabled(activeProject != 0 && !ActiveDrawingReadOnly());
  QStringList key;
  key << (dark ? "#dark" : "#light") << "#activeIdx" << QString::number(drawingIdx);
  for (const auto& session : m_State.openProjects) {
    key << QString::fromUtf8(session.project.name.c_str()) + (session.readOnly ? "|ro" : "|rw");
    for (const auto& item : session.project.items) key << QString::fromUtf8(item.path.c_str()) << QString::fromUtf8(item.kind.c_str());
  }
  key << "#drawings";
  for (std::size_t i = 1; i < m_State.drawingTabs.size(); ++i)
    key << QString::fromUtf8(m_State.drawingTabs[i].name.c_str()) << QString::number(m_State.drawingTabs[i].projectUid);
  key << "#points" + QString::number(m_State.drawing.surveyPoints.size()) << "#groups";
  for (const auto& group : m_State.drawing.pointGroups) key << QString::fromUtf8(group.name.c_str());
  key << "#surfaces";
  for (const auto& surface : m_State.drawing.cadSurfaces) key << QString::fromUtf8(surface.name.c_str());
  key << "#styles";
  for (const auto& surfaceStyle : m_State.drawing.surfaceStyles) key << QString::fromUtf8(surfaceStyle.name.c_str());
  key << "#blocks";
  for (const auto& block : m_State.drawing.blockDefs) key << QString::fromUtf8(block.name.c_str());
  key << "#text";
  for (const auto& textStyle : m_State.drawing.textStyles) key << QString::fromUtf8(textStyle.name.c_str());
  key << "#layers";
  for (const auto& row : m_State.drawing.drawingLayerTable) key << QString::fromUtf8(row.name.c_str());
  key << "#dimension" << QString::fromUtf8(m_State.drawing.activeDimensionStyle.name.c_str());
  key << "#mleader" << QString::fromUtf8(m_State.drawing.activeMultileaderStyle.name.c_str());
  // The Settings tree lists every style table, so its names belong in the key too.
  key << "#dimstyles";
  for (const auto& style : m_State.drawing.dimensionStyles) key << QString::fromUtf8(style.name.c_str());
  key << "#mleaderstyles";
  for (const auto& style : m_State.drawing.multileaderStyles) key << QString::fromUtf8(style.name.c_str());
  key << "#tablestyles";
  for (const auto& style : m_State.drawing.tableStyles) key << QString::fromUtf8(style.name.c_str()) + (style.point ? "|p" : "|d");
  key << "#pointstyles";
  for (const auto& style : m_State.drawing.surveyPointStyles) key << QString::fromUtf8(style.name.c_str());
  key << "#pointlabelstyles";
  for (const auto& style : m_State.drawing.surveyPointLabelStyles) key << QString::fromUtf8(style.name.c_str());
  key << "#root" << QString::fromStdString(ToolspaceActiveDrawingName(m_State));
  key << "#featurelines" << QString::number(ToolspaceFeatureLineCount(m_State));
  key << "#alignments";
  for (const auto& al : m_State.drawing.alignments) key << QString::fromStdString(al.name);
  for (size_t i = 0; i < m_State.drawing.featureLineInfo.size(); ++i) key << QString::fromStdString(m_State.drawing.featureLineInfo[i].name);
  key << (drawingOpen ? "#open" : "#closed");
  // The Toolspace trees are rebuilt only when what they list changes. Refresh() runs on every viewport click,
  // and rebuilding the trees (icons and all) took ~100 ms of each one.
  if (m_ToolspaceKey == key && m_Toolspace->topLevelItemCount() > 0) return;
  m_ToolspaceKey = key;

  using toolspace::Glyph;
  using toolspace::RowKind;
  using toolspace::TagTone;

  RebuildToolspaceTree(m_ToolspaceProject, [this, dark, drawingIdx] {
    if (m_State.openProjects.empty()) {
      auto* empty = new QTreeWidgetItem(m_ToolspaceProject, {"No project is open"});
      toolspace::StyleItem(empty, Glyph::Info, RowKind::EmptyState, dark);
    } else {
      auto* projects = new QTreeWidgetItem(m_ToolspaceProject, {"Projects"});
      toolspace::StyleItem(projects, Glyph::Folder, RowKind::Root, dark,
                           static_cast<int>(m_State.openProjects.size()));
      projects->setData(0, Qt::UserRole + 1, "projectsFolder");
      for (const auto& session : m_State.openProjects) {
        auto* project = new QTreeWidgetItem(projects, {QString::fromUtf8(session.project.name.c_str())});
        toolspace::StyleItem(project, Glyph::Project, RowKind::Category, dark,
                             static_cast<int>(session.project.items.size()),
                             session.readOnly ? QStringLiteral("read-only") : QString(),
                             TagTone::Neutral);
        project->setData(0, Qt::UserRole + 1, "project");
        project->setData(0, Qt::UserRole + 4, session.uid);
        // Tracked items by folder (REQ-379 clause 3). Linked files sit under "Linked files" with a link badge; the
        // rest sit under the first folder of their project path, or directly under the project at the root.
        QHash<QString, QTreeWidgetItem*> folders;
        for (const auto& item : session.project.items) {
          const QString path = QString::fromUtf8(item.path.c_str());
          const bool linked = item.kind == gsproj::kKindLocalLink;
          // Linked files use a key that no folder name can have (it starts with a control character), so a real folder called
          // "Linked files" is not merged into the linked group.
          const QString folder = linked ? QStringLiteral("linked") : (path.contains('/') ? path.section('/', 0, 0) : QString());
          QTreeWidgetItem* parent = project;
          if (!folder.isEmpty()) {
            if (!folders.contains(folder)) {
              auto* node = new QTreeWidgetItem(project, {linked ? QStringLiteral("Linked files") : folder});
              toolspace::StyleItem(node, linked ? Glyph::LinkedFolder : Glyph::Folder, RowKind::Category, dark);
              node->setData(0, Qt::UserRole + 1, linked ? "linkedFolder" : "projectFolder");
              folders.insert(folder, node);
            }
            parent = folders.value(folder);
          }
          const QString label = linked ? QFileInfo(path).fileName() : (folder.isEmpty() ? path : path.section('/', 1));
          auto* row = new QTreeWidgetItem(parent, {label});
          row->setToolTip(0, linked ? path + "\nLinked file: does not travel with the project" : path);
          toolspace::StyleItem(row, TrackedItemGlyph(path), RowKind::Leaf, dark, -1,
                               linked ? QStringLiteral("link") : QString(), TagTone::Info);
          row->setData(0, Qt::UserRole + 1, "trackedItem");
          row->setData(0, Qt::UserRole + 5, linked ? path : QString::fromStdWString(session.project.Folder().wstring()) + "/" + path);
          row->setData(0, Qt::UserRole + 6, linked);
        }
        for (auto it = folders.begin(); it != folders.end(); ++it) {
          const bool linkedFolder = it.value()->data(0, Qt::UserRole + 1).toString() == QStringLiteral("linkedFolder");
          toolspace::StyleItem(it.value(), linkedFolder ? Glyph::LinkedFolder : Glyph::Folder,
                               RowKind::Category, dark, it.value()->childCount());
        }
        project->setExpanded(true);
      }
      projects->setExpanded(true);
    }
    int projectDrawingCount = 0;
    for (int i = 1; i < static_cast<int>(m_State.drawingTabs.size()); ++i)
      if (m_State.drawingTabs[static_cast<size_t>(i)].projectUid != 0) ++projectDrawingCount;
    auto* drawings = new QTreeWidgetItem(m_ToolspaceProject, {"Drawings"});
    toolspace::StyleItem(drawings, Glyph::Folder, RowKind::Root, dark, projectDrawingCount);
    drawings->setData(0, Qt::UserRole + 1, "drawingsFolder");
    for (int i = 1; i < static_cast<int>(m_State.drawingTabs.size()); ++i) {
      if (m_State.drawingTabs[static_cast<size_t>(i)].projectUid == 0) continue;  // project drawings only (REQ-142)
      auto* drawing = new QTreeWidgetItem(drawings, {QString::fromUtf8(m_State.drawingTabs[i].name.c_str())});
      drawing->setData(0, Qt::UserRole, i);
      drawing->setData(0, Qt::UserRole + 1, "projectDrawing");
      toolspace::StyleItem(drawing, Glyph::Drawing, RowKind::Leaf, dark, -1,
                           i == drawingIdx ? QStringLiteral("active") : QString(), TagTone::Accent);
    }
    drawings->setExpanded(true);
  });

  RebuildToolspaceTree(m_Toolspace, [this, drawingOpen, dark] {
    if (!drawingOpen) {
      auto* empty = new QTreeWidgetItem(m_Toolspace, {"No drawing is open"});
      toolspace::StyleItem(empty, Glyph::Info, RowKind::EmptyState, dark);
      return;
    }
    // REQ-142: Prospector is rooted at the active drawing's name; its collections sit under that root.
    auto* root = new QTreeWidgetItem(m_Toolspace, {QString::fromStdString(ToolspaceActiveDrawingName(m_State))});
    toolspace::StyleItem(root, Glyph::Drawing, RowKind::Root, dark);
    root->setData(0, Qt::UserRole + 1, "drawingRoot");
    root->setExpanded(true);
    auto* points = new QTreeWidgetItem(root, {"Survey Points"});
    toolspace::StyleItem(points, Glyph::SurveyPoints, RowKind::Category, dark,
                         static_cast<int>(m_State.drawing.surveyPoints.size()));
    points->setData(0, Qt::UserRole + 1, "points");
    auto* pointGroups = new QTreeWidgetItem(root, {"Point Groups"});
    toolspace::StyleItem(pointGroups, Glyph::PointGroups, RowKind::Category, dark,
                         static_cast<int>(m_State.drawing.pointGroups.size()));
    pointGroups->setData(0, Qt::UserRole + 1, "pointGroupsFolder");
    for (const auto& group : m_State.drawing.pointGroups) {
      auto* entry = new QTreeWidgetItem(pointGroups, {QString::fromUtf8(group.name.c_str())});
      toolspace::StyleItem(entry, Glyph::PointGroups, RowKind::Leaf, dark);
      entry->setData(0, Qt::UserRole + 1, "pointGroup");
    }
    auto* surfaces = new QTreeWidgetItem(root, {"Surfaces"});
    toolspace::StyleItem(surfaces, Glyph::Surface, RowKind::Category, dark,
                         static_cast<int>(m_State.drawing.cadSurfaces.size()));
    surfaces->setData(0, Qt::UserRole + 1, "surfacesFolder");
    for (int i = 0; i < static_cast<int>(m_State.drawing.cadSurfaces.size()); ++i) {
      auto* surface = new QTreeWidgetItem(surfaces, {QString::fromUtf8(m_State.drawing.cadSurfaces[static_cast<size_t>(i)].name.c_str())});
      toolspace::StyleItem(surface, Glyph::Surface, RowKind::Category, dark);
      surface->setData(0, Qt::UserRole + 1, "surface");  // Qt::UserRole itself is the drawing-tab index
      surface->setData(0, Qt::UserRole + 2, i);
      // Civil 3D's surface branch: Masks, Watersheds and a Definition node listing what builds it.
      // These are informational nodes; their data lives in the surface's properties.
      const CadSurface& source = m_State.drawing.cadSurfaces[static_cast<size_t>(i)];
      const auto folder = [&](QTreeWidgetItem* parent, const QString& label, Glyph glyph,
                              RowKind rk = RowKind::SubtleLeaf, int count = -1) {
        auto* node = new QTreeWidgetItem(parent, {label});
        toolspace::StyleItem(node, glyph, rk, dark, count);
        node->setData(0, Qt::UserRole + 1, "surfaceDefinitionNode");
        node->setData(0, Qt::UserRole + 2, i);
        return node;
      };
      folder(surface, "Masks", Glyph::Mask);
      folder(surface, "Watersheds", Glyph::Watershed);
      auto* definition = folder(surface, "Definition", Glyph::Folder, RowKind::Category);
      folder(definition, "Boundaries", Glyph::Boundary);
      folder(definition, "Breaklines", Glyph::Breakline);
      folder(definition, "Contours", Glyph::Contour);
      folder(definition, "DEM Files", Glyph::GridDem);
      folder(definition, "Drawing Objects", Glyph::DrawingObjects);
      folder(definition, "Edits", Glyph::EditTool);
      folder(definition, "Point Files", Glyph::GenericFile);
      const bool hasDefGroups = !source.sourcePointGroups.empty();
      auto* definitionGroups = folder(definition, "Point Groups", Glyph::PointGroups,
                                      hasDefGroups ? RowKind::Category : RowKind::SubtleLeaf,
                                      hasDefGroups ? static_cast<int>(source.sourcePointGroups.size()) : -1);
      for (const std::string& groupName : source.sourcePointGroups) {
        folder(definitionGroups, QString::fromUtf8(groupName.c_str()), Glyph::PointGroups, RowKind::Leaf);
      }
      folder(definition, "Point Survey Queries", Glyph::QueryFilter);
      folder(definition, "Figure Survey Queries", Glyph::QueryFilter);
    }
    auto* blocks = new QTreeWidgetItem(root, {"Blocks"});
    toolspace::StyleItem(blocks, Glyph::Blocks, RowKind::Category, dark,
                         static_cast<int>(m_State.drawing.blockDefs.size()));
    blocks->setData(0, Qt::UserRole + 1, "blocksFolder");
    for (const auto& block : m_State.drawing.blockDefs) {
      auto* entry = new QTreeWidgetItem(blocks, {QString::fromUtf8(block.name.c_str())});
      toolspace::StyleItem(entry, Glyph::BlockItem, RowKind::Leaf, dark);
      entry->setData(0, Qt::UserRole + 1, "block");
      entry->setData(0, Qt::UserRole + 3, QString::fromUtf8(block.name.c_str()));
    }
    // Feature lines are named when they have a name, otherwise numbered (same rule as TOOLSPACE LIST).
    const size_t featureLineCount = ToolspaceFeatureLineCount(m_State);
    auto* featureLines = new QTreeWidgetItem(root, {"Feature Lines"});
    toolspace::StyleItem(featureLines, Glyph::FeatureLines, RowKind::Category, dark,
                         static_cast<int>(featureLineCount));
    featureLines->setData(0, Qt::UserRole + 1, "featureLinesFolder");
    for (size_t i = 0; i < featureLineCount; ++i) {
      const QString name = i < m_State.drawing.featureLineInfo.size() && !m_State.drawing.featureLineInfo[i].name.empty()
          ? QString::fromStdString(m_State.drawing.featureLineInfo[i].name) : "Feature Line " + QString::number(i + 1);
      auto* entry = new QTreeWidgetItem(featureLines, {name});
      toolspace::StyleItem(entry, Glyph::FeatureLines, RowKind::Leaf, dark);
      entry->setData(0, Qt::UserRole + 1, "featureLine");
      entry->setData(0, Qt::UserRole + 2, static_cast<int>(i));
    }
    // Alignments (REQ-480.4): listed only when the drawing has at least one.
    if (!m_State.drawing.alignments.empty()) {
      auto* alignments = new QTreeWidgetItem(root, {"Alignments"});
      toolspace::StyleItem(alignments, Glyph::Alignments, RowKind::Category, dark,
                           static_cast<int>(m_State.drawing.alignments.size()));
      alignments->setData(0, Qt::UserRole + 1, "alignmentsFolder");
      for (size_t i = 0; i < m_State.drawing.alignments.size(); ++i) {
        auto* entry = new QTreeWidgetItem(alignments, {QString::fromStdString(m_State.drawing.alignments[i].name)});
        toolspace::StyleItem(entry, Glyph::Alignments, RowKind::Leaf, dark);
        entry->setData(0, Qt::UserRole + 1, "alignment");
        entry->setData(0, Qt::UserRole + 2, static_cast<int>(i));
      }
    }
  });

  // Drawing-level style tables only (REQ-142). App-wide preferences stay in View → Settings.
  RebuildToolspaceTree(m_ToolspaceSettings, [this, drawingOpen, dark] {
    if (!drawingOpen) {
      auto* empty = new QTreeWidgetItem(m_ToolspaceSettings, {"No drawing is open"});
      toolspace::StyleItem(empty, Glyph::Info, RowKind::EmptyState, dark);
      return;
    }
    // Civil 3D's Settings tab: General / Point / Surface collections, each with its own folders.
    const auto settingsFolder = [dark](QTreeWidgetItem* parent, const QString& label,
                                       const char* role = "settingsFolder",
                                       Glyph glyph = Glyph::Folder, int count = -1,
                                       RowKind rowKind = RowKind::Category) {
      auto* node = new QTreeWidgetItem(parent, {label});
      toolspace::StyleItem(node, glyph, rowKind, dark, count);
      node->setData(0, Qt::UserRole + 1, role);
      return node;
    };
    auto* general = new QTreeWidgetItem(m_ToolspaceSettings, {"General"});
    toolspace::StyleItem(general, Glyph::Settings, RowKind::Root, dark);
    general->setData(0, Qt::UserRole + 1, "generalFolder");
    auto* multipurpose = settingsFolder(general, "Multipurpose Styles");
    settingsFolder(general, "Label Styles", "settingsFolder", Glyph::Folder, -1, RowKind::SubtleLeaf);
    settingsFolder(general, "Commands", "settingsFolder", Glyph::Commands, -1, RowKind::SubtleLeaf);
    auto* textStyles = settingsFolder(multipurpose, "Text Styles", "textStylesFolder",
                                      Glyph::TextStyle, static_cast<int>(m_State.drawing.textStyles.size()));
    for (const auto& textStyle : m_State.drawing.textStyles) {
      auto* entry = new QTreeWidgetItem(textStyles, {QString::fromUtf8(textStyle.name.c_str())});
      toolspace::StyleItem(entry, Glyph::TextStyle, RowKind::Leaf, dark);
      entry->setData(0, Qt::UserRole + 1, "textStyle");
      entry->setData(0, Qt::UserRole + 3, QString::fromUtf8(textStyle.name.c_str()));
    }
    auto* layers = settingsFolder(multipurpose, "Layers", "layersFolder",
                                  Glyph::Layer, static_cast<int>(m_State.drawing.drawingLayerTable.size()));
    for (const auto& row : m_State.drawing.drawingLayerTable) {
      auto* entry = new QTreeWidgetItem(layers, {QString::fromUtf8(row.name.c_str())});
      toolspace::StyleItem(entry, Glyph::Layer, RowKind::Leaf, dark);
      entry->setData(0, Qt::UserRole + 1, "layer");
      entry->setData(0, Qt::UserRole + 3, QString::fromUtf8(row.name.c_str()));
    }
    auto* dimensionStyles = settingsFolder(multipurpose, "Dimension Styles", "dimensionFolder",
                                           Glyph::DimensionStyle, static_cast<int>(m_State.drawing.dimensionStyles.size()));
    for (const auto& dimensionStyle : m_State.drawing.dimensionStyles) {
      const bool isCurrent = dimensionStyle.name == m_State.drawing.activeDimensionStyle.name;
      auto* entry = new QTreeWidgetItem(dimensionStyles, {QString::fromUtf8(dimensionStyle.name.c_str())});
      toolspace::StyleItem(entry, Glyph::DimensionStyle, RowKind::Leaf, dark, -1,
                           isCurrent ? QStringLiteral("current") : QString(), TagTone::Accent);
      entry->setData(0, Qt::UserRole + 1, "dimensionStyle");
      entry->setData(0, Qt::UserRole + 3, QString::fromUtf8(dimensionStyle.name.c_str()));
    }
    auto* multileaderStyles = settingsFolder(multipurpose, "Multileader Styles", "multileaderStylesFolder",
                                             Glyph::MultileaderStyle, static_cast<int>(m_State.drawing.multileaderStyles.size()));
    for (const auto& mleaderStyle : m_State.drawing.multileaderStyles) {
      const bool isCurrent = mleaderStyle.name == m_State.drawing.activeMultileaderStyle.name;
      auto* entry = new QTreeWidgetItem(multileaderStyles, {QString::fromUtf8(mleaderStyle.name.c_str())});
      toolspace::StyleItem(entry, Glyph::MultileaderStyle, RowKind::Leaf, dark, -1,
                           isCurrent ? QStringLiteral("current") : QString(), TagTone::Accent);
      entry->setData(0, Qt::UserRole + 1, "multileaderStyle");
      entry->setData(0, Qt::UserRole + 3, QString::fromUtf8(mleaderStyle.name.c_str()));
    }
    multipurpose->setExpanded(true);
    general->setExpanded(true);
    auto* point = new QTreeWidgetItem(m_ToolspaceSettings, {"Point"});
    toolspace::StyleItem(point, Glyph::SurveyPoints, RowKind::Root, dark);
    point->setData(0, Qt::UserRole + 1, "pointSettingsFolder");
    settingsFolder(point, "User-Defined Property Classifications", "settingsFolder", Glyph::Folder, -1, RowKind::SubtleLeaf);
    auto* pointStyleFolder = settingsFolder(point, "Point Styles", "pointStylesFolder",
                                            Glyph::PointStyle, static_cast<int>(m_State.drawing.surveyPointStyles.size()));
    for (const auto& pointStyle : m_State.drawing.surveyPointStyles) {
      auto* entry = new QTreeWidgetItem(pointStyleFolder, {QString::fromUtf8(pointStyle.name.c_str())});
      toolspace::StyleItem(entry, Glyph::PointStyle, RowKind::Leaf, dark);
      entry->setData(0, Qt::UserRole + 1, "pointStyle");
      entry->setData(0, Qt::UserRole + 3, QString::fromUtf8(pointStyle.name.c_str()));
    }
    auto* pointLabelFolder = settingsFolder(point, "Label Styles", "pointLabelStylesFolder",
                                            Glyph::TextStyle, static_cast<int>(m_State.drawing.surveyPointLabelStyles.size()));
    for (const auto& labelStyle : m_State.drawing.surveyPointLabelStyles) {
      auto* entry = new QTreeWidgetItem(pointLabelFolder, {QString::fromUtf8(labelStyle.name.c_str())});
      toolspace::StyleItem(entry, Glyph::TextStyle, RowKind::Leaf, dark);
      entry->setData(0, Qt::UserRole + 1, "pointLabelStyle");
      entry->setData(0, Qt::UserRole + 3, QString::fromUtf8(labelStyle.name.c_str()));
    }
    settingsFolder(point, "Point File Formats", "settingsFolder", Glyph::GenericFile, -1, RowKind::SubtleLeaf);
    settingsFolder(point, "Description Key Sets", "settingsFolder", Glyph::Folder, -1, RowKind::SubtleLeaf);
    settingsFolder(point, "External Data References", "settingsFolder", Glyph::LinkedFolder, -1, RowKind::SubtleLeaf);
    int pointTableStyleCount = 0;
    for (const auto& tableStyle : m_State.drawing.tableStyles)
      if (tableStyle.point) ++pointTableStyleCount;
    auto* pointTableStyles = settingsFolder(point, "Table Styles", "tableStylesFolder",
                                            Glyph::TableStyle, pointTableStyleCount);
    for (const auto& tableStyle : m_State.drawing.tableStyles) {
      if (!tableStyle.point) continue;
      auto* entry = new QTreeWidgetItem(pointTableStyles, {QString::fromUtf8(tableStyle.name.c_str())});
      toolspace::StyleItem(entry, Glyph::TableStyle, RowKind::Leaf, dark);
      entry->setData(0, Qt::UserRole + 1, "tableStyle");
      entry->setData(0, Qt::UserRole + 3, QString::fromUtf8(tableStyle.name.c_str()));
    }
    settingsFolder(point, "Commands", "settingsFolder", Glyph::Commands, -1, RowKind::SubtleLeaf);
    point->setExpanded(true);
    auto* surface = new QTreeWidgetItem(m_ToolspaceSettings, {"Surface"});
    toolspace::StyleItem(surface, Glyph::Surface, RowKind::Root, dark);
    surface->setData(0, Qt::UserRole + 1, "surfaceSettingsFolder");
    auto* surfaceStyles = settingsFolder(surface, "Surface Styles", "stylesFolder",
                                         Glyph::SurfaceStyle, static_cast<int>(m_State.drawing.surfaceStyles.size()));
    for (const auto& surfaceStyle : m_State.drawing.surfaceStyles) {
      auto* entry = new QTreeWidgetItem(surfaceStyles, {QString::fromUtf8(surfaceStyle.name.c_str())});
      toolspace::StyleItem(entry, Glyph::SurfaceStyle, RowKind::Leaf, dark);
      entry->setData(0, Qt::UserRole + 1, "style");
      entry->setData(0, Qt::UserRole + 3, QString::fromUtf8(surfaceStyle.name.c_str()));
    }
    settingsFolder(surface, "Label Styles", "settingsFolder", Glyph::Folder, -1, RowKind::SubtleLeaf);
    settingsFolder(surface, "Table Styles", "settingsFolder", Glyph::TableStyle, -1, RowKind::SubtleLeaf);
    settingsFolder(surface, "Commands", "settingsFolder", Glyph::Commands, -1, RowKind::SubtleLeaf);
    surface->setExpanded(true);
  });

  if (auto* filter = findChild<QLineEdit*>("toolspaceProjectFilter"); filter && !filter->text().isEmpty())
    toolspace::ApplyTreeFilter(m_ToolspaceProject, filter->text());
  if (auto* filter = findChild<QLineEdit*>("toolspaceProspectorFilter"); filter && !filter->text().isEmpty())
    toolspace::ApplyTreeFilter(m_Toolspace, filter->text());
  if (auto* filter = findChild<QLineEdit*>("toolspaceSettingsFilter"); filter && !filter->text().isEmpty())
    toolspace::ApplyTreeFilter(m_ToolspaceSettings, filter->text());
  toolspace::RefreshSelectionFooter(m_ToolspaceDock);
}

void EditorWindow::Refresh() {
  if (m_Refreshing) return;
  m_Refreshing = true;
  if (auto* annotationScale = findChild<QComboBox*>("statusAnnotationScale")) {
    // AutoCAD's Default Scale List, imperial or metric by the drawing's units (D-2026-11-06-a). Only a drawing
    // that has no list gets one; a list the user or a file defined is kept.
    if (m_State.activeDrawingIdx > 0 && m_State.drawing.annotationScales.empty()) {
      EnsureStandardAnnotationScales(m_State.drawing.annotationScales, m_State.drawing.drawingInsUnits);
      SyncCurrentAnnotationScaleIndex(m_State);  // the entry nearest the drawing's plot scale, as on load
    }
    const QSignalBlocker block(annotationScale);
    annotationScale->clear();
    for (const auto& scale : m_State.drawing.annotationScales)
      annotationScale->addItem(QString::fromUtf8(CadAnnotationScaleStatusLabel(scale).c_str()));
    const bool hasScales = !m_State.drawing.annotationScales.empty();
    if (m_State.drawing.annotationScales.empty()) {
      // No scale list in this drawing: still show the plot scale it is drawn at, read-only.
      annotationScale->addItem(QString::fromUtf8(PlotScaleLabel(m_State.drawing.drawingInsUnits, m_State.drawing.modelUnitsPerPlottedInch).c_str()));
      annotationScale->setCurrentIndex(0);
    } else {
      annotationScale->setCurrentIndex(m_State.currentAnnotationScaleIndex);
    }
    annotationScale->setEnabled(hasScales);
    annotationScale->setVisible(true);  // AutoCAD shows the annotation scale in model space and paper space
  }
  RefreshProjects();
  SyncSurveyPointDisplay();
  SyncAlignmentLayout();  // REQ-486: the docked layout table follows undo, grips, commands and tab switches
  SyncAlignmentLayoutTools();  // REQ-485.1: the layout toolbar follows the alignment being laid out
  const QSignalBlocker tabBlock(m_Tabs);
  while (m_Tabs->count() > static_cast<int>(m_State.drawingTabs.size())) m_Tabs->removeTab(m_Tabs->count() - 1);
  for (int i = 0; i < static_cast<int>(m_State.drawingTabs.size()); ++i) {
    QString title = QString::fromUtf8(m_State.drawingTabs[i].name.c_str());
    const bool dirty = i == m_State.activeDrawingIdx ? m_State.cadGpuRevision != m_State.activeDocSavedRevision :
        m_State.documents[i].cadGpuRevision != m_State.documents[i].savedRevision;
    if (i > 0 && dirty) title += " *";
    if (i == m_Tabs->count()) m_Tabs->addTab(title); else m_Tabs->setTabText(i, title);
  }
  m_Tabs->setTabButton(0, QTabBar::RightSide, nullptr);
  if (m_Tabs->count() > 0)
    m_Tabs->setTabIcon(0, windowIcon().pixmap(16, 16));
  m_Tabs->setCurrentIndex(m_State.activeDrawingIdx);
  {
    const QSignalBlocker spaceBlock(m_SpaceTabs);
    while (m_SpaceTabs->count() > static_cast<int>(m_State.drawing.paperLayouts.size()) + 1)
      m_SpaceTabs->removeTab(m_SpaceTabs->count() - 1);
    const QString modelLabel = m_State.floatingViewportIndex >= 0 ? "Model (Floating)" : "Model";
    if (m_SpaceTabs->count() == 0) m_SpaceTabs->addTab(modelLabel);
    else m_SpaceTabs->setTabText(0, modelLabel);
    for (int i = 0; i < static_cast<int>(m_State.drawing.paperLayouts.size()); ++i) {
      const QString name = QString::fromUtf8(m_State.drawing.paperLayouts[static_cast<size_t>(i)].name.c_str());
      if (i + 1 == m_SpaceTabs->count()) m_SpaceTabs->addTab(name);
      else m_SpaceTabs->setTabText(i + 1, name);
    }
    m_SpaceTabs->setCurrentIndex(m_State.activeSpaceIndex < 0 ? 0 : m_State.activeSpaceIndex + 1);
  }
  if (auto* spaceBar = findChild<QWidget*>("paperSpaceBar"))
    spaceBar->setVisible(m_State.activeDrawingIdx > 0);
  if (auto* drawingTabRow = findChild<QWidget*>("drawingTabRow"))
    drawingTabRow->setVisible(true);
  m_Tabs->update();
  m_Pages->setCurrentIndex(m_State.activeDrawingIdx == 0 ? 0 : 1);
  const bool drawingActive = m_State.activeDrawingIdx > 0;
  if (auto* drawingSettings = findChild<QAction*>("command_DRAWINGSETTINGS"))
    drawingSettings->setEnabled(drawingActive);
  if (auto* ribbon = findChild<QToolBar*>("ribbonBar")) ribbon->setVisible(drawingActive);
  m_Tabs->setVisible(true);
  statusBar()->setVisible(drawingActive);
  if (auto* quick = findChild<QWidget*>("titleQuickActions")) quick->setVisible(drawingActive);
  if (auto* title = findChild<QLabel*>("titleActiveDrawing"))
    title->setText(drawingActive ? m_Tabs->tabText(m_State.activeDrawingIdx) : QString());
  const bool toolspaceRequested = m_State.toolspaceVisibilityRequested;
  if (toolspaceRequested) {
    m_State.toolspaceVisibilityRequested = false;
    m_ToolspaceDockWanted = m_State.showToolspaceWindow;
    m_ToolspaceDockExpandedCompact = m_ToolspaceDockWanted && width() < kAdaptiveDockWidthThreshold;
    if (m_ToolspaceDockExpandedCompact) m_PropertiesDockExpandedCompact = false;
  }
  UpdateAdaptiveDocks();
  if (toolspaceRequested && drawingActive && m_ToolspaceDockWanted) m_ToolspaceDock->raise();
  bool compatibilityNoticeShown = false;
  while (m_LogShown < m_Log.size()) {
    QString line = QString::fromUtf8(m_Log[m_LogShown++].c_str());
    static const QString templatePrefix = "Opened GoSurvey template (.gst): ";
    if (line.startsWith(templatePrefix))
      line = "Opened GoSurvey template: " + QFileInfo(line.mid(templatePrefix.size())).fileName();
    else if (line.startsWith("internal document payload: migrated format version ")) {
      if (compatibilityNoticeShown) continue;
      compatibilityNoticeShown = true;
      line = "Drawing data was updated for compatibility with this version of GoSurvey.";
    }
    m_CommandBar->Append(line);
  }
  if (auto* toolspaceTabs = findChild<QTabWidget*>("toolspaceTabs")) {
    const QSignalBlocker toolspaceBlock(toolspaceTabs);
    toolspaceTabs->setCurrentIndex(ToolspaceTabIndex(m_State.toolspaceTab));
  }
  const std::string activePrompt = ActiveCommandPromptHint(m_State);
  const QString commandHint = QString::fromUtf8(activePrompt.data(), static_cast<int>(activePrompt.size()));
  RefreshCommandBarPrompt(commandHint);
  RefreshDraftingInput(commandHint);
  RefreshProperties();
  RefreshLayers();
  RefreshToolspace();
  RefreshRibbon();
  m_Viewport->RefreshCommandCursor();
  m_Viewport->update();
  m_Refreshing = false;
  ServiceUiRequests();
  if (m_State.mtextRichEditorOpen && !m_TextDialogOpen) OpenInPlaceTextEditor();
}

void EditorWindow::ShowWhatsNew() {
  if (auto* existing = findChild<QDialog*>("whatsNewDialog")) {
    existing->show();
    existing->raise();
    existing->activateWindow();
    return;
  }
  auto* dialog = new QDialog(this);
  dialog->setObjectName("whatsNewDialog");
  dialog->setAttribute(Qt::WA_DeleteOnClose);
  dialog->setWindowTitle("What's New in GoSurvey");
  dialog->resize(680, 500);
  auto* layout = new QVBoxLayout(dialog);
  layout->setContentsMargins(10, 8, 10, 8);
  layout->setSpacing(8);
  auto* heading = new QLabel("What's New", dialog);
  heading->setObjectName("whatsNewHeading");
  QFont headingFont = heading->font();
  headingFont.setPointSize(14);
  headingFont.setBold(true);
  heading->setFont(headingFont);
  layout->addWidget(heading);
  auto* version = new QLabel("GoSurvey " + QString::fromUtf8(GOSURVEY_VERSION_FULL), dialog);
  version->setObjectName("whatsNewVersion");
  version->setStyleSheet("color:#62758a;");
  layout->addWidget(version);
  auto* browser = new QTextBrowser(dialog);
  browser->setObjectName("whatsNewReleaseNotes");
  browser->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  QFile markdown(QtAsset("whats-new.md"));
  QString notes;
  QStringList imageNames;
  if (markdown.open(QIODevice::ReadOnly)) {
    notes = QString::fromUtf8(markdown.readAll());
    // QTextBrowser has no handler for the Markdown's custom `whats-new:` image URLs.
    const QRegularExpression imageUrl(R"(whats-new:([A-Za-z0-9_.-]+))");
    auto match = imageUrl.globalMatch(notes);
    while (match.hasNext()) {
      const auto found = match.next();
      const QString name = found.captured(1);
      if (!imageNames.contains(name)) imageNames.push_back(name);
    }
  }
  if (notes.trimmed().isEmpty())
    notes = "What's New content could not be loaded from resources/whats-new.md for GoSurvey " +
            QString::fromUtf8(GOSURVEY_VERSION_FULL) + ". You can view the release notes online below.";
  browser->setMarkdown(notes);
  // setMarkdown clears document resources, so install bundled images afterward. Scaling wide
  // screenshots keeps them inside the release-notes pane.
  for (const auto& name : imageNames) {
    QImage image(QtAsset("whats-new/" + name));
    if (image.isNull()) continue;
    if (image.width() > 460) image = image.scaledToWidth(460, Qt::SmoothTransformation);
    browser->document()->addResource(QTextDocument::ImageResource, QUrl("whats-new:" + name), image);
  }
  browser->document()->markContentsDirty(0, browser->document()->characterCount());
  browser->setOpenExternalLinks(true);
  layout->addWidget(browser, 1);
  auto* releases = new QLabel(
      "<a href=\"https://github.com/chetjones003/GoSurvey/releases\">View all GoSurvey releases</a>", dialog);
  releases->setObjectName("whatsNewReleasesLink");
  releases->setOpenExternalLinks(true);
  layout->addWidget(releases);
  auto* dontShow = new QCheckBox("Don't show this again for GoSurvey " + QString::fromUtf8(GOSURVEY_VERSION_FULL), dialog);
  dontShow->setObjectName("whatsNewDontShowAgain");
  dontShow->setChecked(WhatsNewDismissCheckboxChecked(GOSURVEY_VERSION_FULL, m_State.whatsNewDismissedVersion));
  layout->addWidget(dontShow);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
  connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
  connect(dialog, &QDialog::finished, this, [this, dontShow] {
    m_State.whatsNewDismissedVersion = dontShow->isChecked() ? GOSURVEY_VERSION_FULL : "";
    (void)SaveUserStartupPrefs(m_State);
  });
  layout->addWidget(buttons);
  dialog->show();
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
  const auto dir = UserDataDirectory().empty() ? std::filesystem::path(".") : UserDataDirectory();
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
    QPixmap thumbnail;
    if (HasVisibleDrawingPreview(savedThumbnail)) {
      thumbnail = QPixmap::fromImage(savedThumbnail);
    } else {
      thumbnail = QPixmap(320, 144);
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
    preview->setPixmap(thumbnail.scaled(preview->size(), Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation));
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
  const auto dataDir = UserDataDirectory();
  const auto store = (dataDir.empty() ? std::filesystem::path(".") : dataDir) /
                     "gosurvey-recent-projects.json";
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

bool EditorWindow::RunSmokeChecks(QString& error) {
  QImage sparseThumbnail(512, 280, QImage::Format_RGB32);
  sparseThumbnail.fill(QColor("#202428"));
  for (int x = 250; x < 270; ++x) sparseThumbnail.setPixelColor(x, 140, QColor("#a8b8c4"));
  QImage emptyThumbnail(sparseThumbnail.size(), QImage::Format_RGB32);
  emptyThumbnail.fill(QColor("#eff2f5"));
  if (!HasVisibleDrawingPreview(sparseThumbnail) || HasVisibleDrawingPreview(emptyThumbnail)) {
    error = "Recent drawing previews must keep sparse geometry and reject an empty light background";
    return false;
  }
  if (const QString capture = qEnvironmentVariable("GOSURVEY_CAPTURE_START_PNG"); !capture.isEmpty())
    grab().save(capture);
  auto* cardsButton = findChild<QToolButton*>("recentGridMode");
  auto* listButton = findChild<QToolButton*>("recentListMode");
  if (!cardsButton || !listButton || !cardsButton->isChecked()) {
    error = "Start did not default to recent drawing cards";
    return false;
  }
  listButton->click();
  const bool listSelected = m_RecentListView && listButton->isChecked();
  cardsButton->click();
  m_RecentSearch->setText("GoSurvey smoke search with no matching drawing {8a07f938}");
  const auto* searchResult = m_RecentTiles->layout()->itemAt(0);
  const bool searchEmpty = searchResult && searchResult->widget() &&
                           searchResult->widget()->objectName() == "recentDrawingEmptyState";
  m_RecentSearch->clear();
  if (!listSelected || m_RecentListView || !searchEmpty) {
    error = "Start did not switch drawing views or filter the recent drawings";
    return false;
  }
  // The window opens on the Start tab alone, whose viewport is never shown, so its renderer cannot
  // start. Open the first drawing, and give the renderer the event loop it needs to initialize.
  if (m_State.drawingTabs.size() < 2) CreateDrawingFromTemplate();
  SwitchDrawing(1);
  if (m_State.activeDrawingIdx != 1) { error = "Smoke test could not open a drawing"; return false; }
  auto* ribbon = findChild<QTabWidget*>("ribbon");
  auto* featurePage = findChild<QWidget*>("ribbonPage_FeatureLineCtx");
  if (!ribbon || !featurePage || ribbon->isTabVisible(ribbon->indexOf(featurePage))) {
    error = "Feature Line ribbon must start hidden"; return false;
  }
  auto* initialRibbonPage = ribbon->currentWidget();
  m_State.drawing.featureLineOffsets = {0, 3};
  m_State.drawing.featureLineVerts = {0, 0, 0, 5, 0, 1, 10, 0, 2};
  m_State.drawing.featureLineElevPt = {0, 1, 0};
  m_State.drawing.featureLineClosed = {0};
  m_State.drawing.featureLineAttrs.resize(1);
  m_State.drawing.featureLineAttrs.front().id = AllocEntityId(m_State);
  m_State.drawing.featureLineInfo.resize(1);
  SelectedEntity feature{};
  feature.type = SelectedEntity::Type::FeatureLine;
  feature.index = 0;
  m_State.selection.push_back(feature);
  RefreshRibbon();
  if (ribbon->currentWidget() != featurePage || !ribbon->isTabVisible(ribbon->indexOf(featurePage))) {
    error = "Selecting a feature line did not activate its ribbon"; return false;
  }
  ShowFeatureLineElevations();
  auto* elevations = findChild<QDialog*>("featureLineElevations");
  auto* table = elevations ? elevations->findChild<QTableWidget*>("featureLineElevationsTable") : nullptr;
  auto* remove = elevations ? elevations->findChild<QPushButton*>("featureLineElevDelete") : nullptr;
  if (!table || !remove || table->rowCount() != 3) {
    error = QString("Feature Line Elevations expected three rows, got %1").arg(table ? table->rowCount() : -1);
    return false;
  }
  table->setCurrentCell(0, 1);
  if (remove->isEnabled()) { error = "Feature Line Elevations allowed deleting a PI"; return false; }
  if (!(table->item(0, 1)->flags() & Qt::ItemIsEditable) ||
      (table->item(0, 0)->flags() & Qt::ItemIsEditable)) {
    error = "Feature Line Elevations did not distinguish editable elevations and derived stations"; return false;
  }
  table->setCurrentCell(1, 1);
  if (!remove->isEnabled() || table->item(1, 5)->text() != "Elevation point") {
    error = "Selecting an elevation point did not enable Delete"; return false;
  }
  delete elevations;
  m_State.selection.clear();
  m_State.drawing.featureLineOffsets.clear();
  m_State.drawing.featureLineVerts.clear();
  m_State.drawing.featureLineElevPt.clear();
  m_State.drawing.featureLineClosed.clear();
  m_State.drawing.featureLineAttrs.clear();
  m_State.drawing.featureLineInfo.clear();
  RefreshRibbon();
  if (ribbon->isTabVisible(ribbon->indexOf(featurePage)) || ribbon->currentWidget() != initialRibbonPage) {
    error = "Clearing the feature line selection did not restore the ribbon"; return false;
  }
  QElapsedTimer renderWait; renderWait.start();
  while (!m_Viewport->IsRendererReady() && renderWait.elapsed() < 5000)
    QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
  if (!m_Viewport->IsRendererReady()) { error = "OpenGL renderer failed to initialize"; return false; }
  ShowLayers();
  if (auto* layerDock = findChild<QDockWidget*>("layerManagerDock")) {
    auto* title = layerDock->titleBarWidget();
    const QRect panelRect = layerDock->widget()->geometry();
    bool controlsVisible = true;
    for (const auto* name : {"toolspaceFloatBtn", "toolspaceCloseBtn"}) {
      auto* button = title->findChild<QToolButton*>(name);
      controlsVisible &= button && button->visibleRegion().contains(button->rect()) &&
                         !panelRect.intersects(QRect(button->mapTo(layerDock, QPoint()), button->size()));
    }
    delete layerDock;
    if (!controlsVisible)
      error = "Layer Properties title controls overlap the panel or are clipped";
  } else {
    error = "Layer Properties did not open";
  }
  if (!m_Viewport->VerifyFullViewportCrosshair()) {
    if (!error.isEmpty()) error += "\n";
    error += "A 100% crosshair must reach all four viewport edges and use one physical pixel per line";
  }
  if (!error.isEmpty()) {
    return false;
  }
  const QPoint cursor(m_Viewport->width() / 2, m_Viewport->height() / 2);
  SurveyPoint hoverPoint;
  hoverPoint.id = 741;
  hoverPoint.easting = m_State.viewportPanX;
  hoverPoint.northing = m_State.viewportPanY;
  hoverPoint.rawDescription = "Rollover check";
  m_State.drawing.surveyPoints.push_back(hoverPoint);
  const QPoint globalCursor = m_Viewport->mapToGlobal(cursor);
  const bool rolloverOriginallyEnabled = m_State.displayShowRolloverTooltips;
  m_State.displayShowRolloverTooltips = true;
  QEnterEvent enter(cursor, cursor, globalCursor);
  QCoreApplication::sendEvent(m_Viewport, &enter);
  QMouseEvent move(QEvent::MouseMove, cursor, cursor, globalCursor, Qt::NoButton, Qt::NoButton, Qt::NoModifier);
  QCoreApplication::sendEvent(m_Viewport, &move);
  QEventLoop hoverWait;
  QTimer::singleShot(650, &hoverWait, &QEventLoop::quit);
  hoverWait.exec();
  m_State.displayShowRolloverTooltips = rolloverOriginallyEnabled;
  const auto* hoverCard = m_Viewport->findChild<QLabel*>("viewportObjectHoverCard");
  const bool hoverVisible = hoverCard && hoverCard->isVisible() && hoverCard->text().contains("Survey point 741");
  bool navigationSnap = false;
  for (const auto kind : {AppCommandState::Kind::Pan, AppCommandState::Kind::Orbit}) {
    const QString command = kind == AppCommandState::Kind::Pan ? QStringLiteral("PAN") : QStringLiteral("ORBIT");
    m_State.viewportSnapPickValid = true;  // A snap left by the preceding drawing command.
    Submit(command);
    if (m_State.active != kind) { error = command + " did not activate"; return false; }
    navigationSnap |= m_State.viewportSnapPickValid;
    QCoreApplication::sendEvent(m_Viewport, &move);
    navigationSnap |= m_State.viewportSnapPickValid;
    CancelActiveCommand(m_State, m_Log);
  }
  QEvent leave(QEvent::Leave);
  QCoreApplication::sendEvent(m_Viewport, &leave);
  m_State.drawing.surveyPoints.pop_back();
  if (!hoverVisible || hoverCard->isVisible()) {
    error = "Survey point rollover did not appear after dwelling and clear on leave";
    return false;
  }
  if (navigationSnap) {
    error = "PAN and ORBIT must clear object snaps";
    return false;
  }
  {
    // An empty capture keeps the map timer active without requesting network tiles.
    auto& settings = m_State.drawing.drawingSettings;
    const auto savedSettings = settings;
    settings.zoneCode = "HARN/TX.TX-CF";
    settings.onlineMap = DrawingSettings::OnlineMap::Off;
    settings.capturedAreas.emplace_back();
    const auto lineCount = m_State.drawing.lineCount();
    Submit("LINE");
    Submit("0,0");
    QEnterEvent enterDrawing(cursor, cursor, globalCursor);
    QCoreApplication::sendEvent(m_Viewport, &enterDrawing);
    m_DynamicFields[0]->selectAll();
    QKeyEvent coordinate(QEvent::KeyPress, Qt::Key_unknown, Qt::NoModifier, "1234,56");
    QCoreApplication::sendEvent(m_DynamicFields[0], &coordinate);
    QKeyEvent tab(QEvent::KeyPress, Qt::Key_Tab, Qt::NoModifier);
    QCoreApplication::sendEvent(m_DynamicFields[0], &tab);
    if (m_DynamicFields[0]->text() != "1234") {
      error = "LINE did not accept the typed dynamic coordinate"; return false;
    }
    m_Log.push_back("Map refresh during LINE dynamic input");
    QElapsedTimer mapWait;
    mapWait.start();
    while (m_LogShown < m_Log.size() && mapWait.elapsed() < 2000)
      QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    if (m_LogShown < m_Log.size()) {
      error = "Map timer did not show the new command log entry"; return false;
    }
    if (m_DynamicFields[0]->text() != "1234") {
      error = "Map timer cleared the typed LINE coordinate"; return false;
    }

    const bool wasTimeSensitive = m_State.rightClickTimeSensitive;
    const int savedHoldDelay = m_State.rightClickLongerClickMs;
    m_State.rightClickTimeSensitive = true;
    m_State.rightClickLongerClickMs = AppCommandState::kRightClickMinMs;
    QMouseEvent rightPress(QEvent::MouseButtonPress, cursor, cursor, globalCursor,
                           Qt::RightButton, Qt::RightButton, Qt::NoModifier);
    QCoreApplication::sendEvent(m_Viewport, &rightPress);
    QElapsedTimer menuWait;
    menuWait.start();
    while (!QApplication::activePopupWidget() && menuWait.elapsed() < 2000)
      QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    auto* menu = findChild<QMenu*>("drawingContextMenu");
    if (!menu || !menu->isVisible()) {
      error = "Holding the right mouse button did not open the command shortcut menu"; return false;
    }
    menu->close();
    m_State.rightClickTimeSensitive = wasTimeSensitive;
    m_State.rightClickLongerClickMs = savedHoldDelay;
    settings = savedSettings;
    QKeyEvent commit(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QCoreApplication::sendEvent(m_DynamicFields[1], &commit);
    if (m_State.drawing.lineCount() != lineCount + 1 || m_State.drawing.line(lineCount).x1 != 1234 ||
        m_State.drawing.line(lineCount).y1 != 56) {
      error = "Enter did not commit the locked LINE coordinate after the shortcut menu"; return false;
    }
    CancelDraftingInput();
    DoUndo(m_State, m_Log);

    Submit("CIRCLE");
    m_DynamicFields[0]->selectAll();
    QCoreApplication::sendEvent(m_DynamicFields[0], &coordinate);
    ShowDrawingContextMenu(globalCursor);
    const auto* circleMenu = QApplication::activePopupWidget();
    auto* enterAction = circleMenu ? circleMenu->findChild<QAction*>("ctxEnter") : nullptr;
    if (!enterAction || m_DynamicFields[0]->text() != "1234") {
      error = "The CIRCLE shortcut menu did not preserve the pending coordinate"; return false;
    }
    enterAction->trigger();
    if (auto* popup = QApplication::activePopupWidget()) popup->close();
    if (m_State.active != AppCommandState::Kind::Circle || m_DynamicFields[0]->text() == "1234") {
      error = "Shortcut menu Enter must clear the typed coordinate while CIRCLE still awaits its center";
      return false;
    }
    CancelDraftingInput();
  }
  Submit("TS SETTINGS");
  auto* toolspaceTabs = findChild<QTabWidget*>("toolspaceTabs");
  if (!toolspaceTabs || m_ToolspaceDock->isHidden() || toolspaceTabs->tabText(toolspaceTabs->currentIndex()) != "Settings") {
    error = "TS SETTINGS did not open Toolspace on Settings"; return false;
  }
  Submit("TOOLSPACE CLOSE");
  Submit("TOOLSPACE LIST");
  if (!m_ToolspaceDock->isHidden()) { error = "TOOLSPACE did not stay closed after LIST"; return false; }
  Submit("toolspace project");
  if (m_ToolspaceDock->isHidden() || toolspaceTabs->tabText(toolspaceTabs->currentIndex()) != "Project") {
    error = "TOOLSPACE PROJECT did not reopen Toolspace on Project"; return false;
  }
  Submit("TOOLSPACE");
  if (toolspaceTabs->tabText(toolspaceTabs->currentIndex()) != "Prospector") {
    error = "TOOLSPACE did not select Prospector by default"; return false;
  }
  if (!m_Toolspace->isHeaderHidden() || !m_ToolspaceProject->isHeaderHidden() || !m_ToolspaceSettings->isHeaderHidden()) {
    error = "Toolspace trees should hide their redundant single-column header"; return false;
  }
  if (auto* filter = findChild<QLineEdit*>("toolspaceProspectorFilter")) {
    filter->setText("Surfaces");
    QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    auto* rootItem = m_Toolspace->topLevelItem(0);
    bool surfacesVisible = false;
    bool blocksHidden = false;
    if (rootItem) {
      for (int i = 0; i < rootItem->childCount(); ++i) {
        auto* child = rootItem->child(i);
        if (child->text(0) == "Surfaces") surfacesVisible = !child->isHidden();
        if (child->text(0) == "Blocks") blocksHidden = child->isHidden();
      }
    }
    filter->clear();
    QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    if (!surfacesVisible || !blocksHidden) {
      error = "Toolspace Prospector filter did not keep matching branch and hide non-matching branch";
      return false;
    }
  } else {
    error = "Toolspace Prospector filter input is missing"; return false;
  }
  const bool perfHudWasVisible = m_State.perfHudVisible;
  Submit("PERFHUD");
  if (m_State.perfHudVisible == perfHudWasVisible) { error = "PERFHUD did not toggle"; return false; }
  Submit("FRAMESTATS");
  if (m_State.perfHudVisible != perfHudWasVisible) { error = "FRAMESTATS did not toggle"; return false; }
  Submit("PDFSPLIT");
  if (m_Log.empty() || m_Log.back().find("open or activate a PDF") == std::string::npos) {
    error = "PDFSPLIT did not explain that a viewer is required"; return false;
  }
  Submit("LINE"); Submit("0,0"); Submit("10,0");
  CancelActiveCommand(m_State, m_Log);
  if (m_State.drawing.lineCount() != 1) { error = "LINE did not create one segment"; return false; }
  Submit("UNDO");
  if (!m_State.drawing.userLinesFlat.empty()) { error = "UNDO did not remove segment"; return false; }
  Submit("REDO");
  if (m_State.drawing.lineCount() != 1) { error = "REDO did not restore segment"; return false; }
  CreateDrawingFromTemplate();  // Open Drawing starts with an empty tab before loading the file.
  if (!m_State.drawing.userLinesFlat.empty()) { error = "New document inherited geometry"; return false; }
  const int secondDrawing = m_State.activeDrawingIdx;
  SwitchDrawing(1);
  if (m_State.drawing.lineCount() != 1) { error = "Document switch lost geometry"; return false; }
  CadBlockDefinition block;
  block.name = "SMOKE_BLOCK_EDIT";
  m_State.drawing.blockDefs.push_back(block);
  Submit("BEDIT SMOKE_BLOCK_EDIT");
  if (!m_State.blockEditActive || m_State.drawing.lineCount() != 0) {
    error = "Smoke test could not enter the block editor"; return false;
  }
  const auto expectBlockEditRefusal = [&](auto action, const QString& mode = "BCLOSE") {
    bool refused = false;
    QTimer dismiss;
    connect(&dismiss, &QTimer::timeout, this, [&] {
      if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
        const auto* warning = qobject_cast<QMessageBox*>(dialog);
        refused = warning && warning->text().contains(mode) && warning->text().contains("BCLOSE") &&
                  !warning->button(QMessageBox::Save);
        dialog->reject();
      }
    });
    dismiss.start(1);
    action();
    return refused;
  };
  if (!expectBlockEditRefusal([&] { m_Tabs->setCurrentIndex(secondDrawing); }) ||
      m_Tabs->currentIndex() != 1 || m_State.activeDrawingIdx != 1 || !m_State.blockEditActive) {
    error = "BEDIT did not keep the active drawing tab selected"; return false;
  }
  if (!expectBlockEditRefusal([&] { CreateDrawingFromTemplate(); }) ||
      !expectBlockEditRefusal([&] { OpenDrawing("unused.dwg"); }) ||
      m_State.drawingTabs.size() != 3 || m_State.activeDrawingIdx != 1) {
    error = "BEDIT did not refuse new or open drawing"; return false;
  }
  if (!expectBlockEditRefusal([&] { RunRibbonAction("@exportDwg"); }) ||
      !expectBlockEditRefusal([&] { RunRibbonAction("@exportDxf"); }) ||
      !expectBlockEditRefusal([&] { SaveDrawingTemplate(); })) {
    error = "BEDIT did not refuse a drawing export or template save"; return false;
  }
  if (!expectBlockEditRefusal([&] { CloseDrawing(1); }) ||
      !expectBlockEditRefusal([&] { CloseDrawing(secondDrawing); }) ||
      !expectBlockEditRefusal([&] { close(); }) || m_State.drawingTabs.size() != 3 ||
      m_State.activeDrawingIdx != 1 || !m_State.blockEditActive) {
    error = "BEDIT did not refuse drawing or window close"; return false;
  }
  Submit("MKLINE 0,0, 1,1");
  RunRibbonAction("##BeTest");
  if (!m_State.blockTest || m_State.drawing.cadBlockRefs.size() != 1 ||
      m_State.drawing.lineCount() != 0) {
    error = "BTESTBLOCK did not preview the unsaved block"; return false;
  }
  const auto quickSaveActions = findChildren<QAction*>("command_QSAVE");
  const auto saveAsActions = findChildren<QAction*>("command_SAVEAS");
  if (quickSaveActions.isEmpty() || saveAsActions.isEmpty() ||
      !expectBlockEditRefusal([&] { quickSaveActions.first()->trigger(); }, "Test Block") ||
      !expectBlockEditRefusal([&] { saveAsActions.first()->trigger(); }, "Test Block") ||
      !expectBlockEditRefusal([&] { Submit("SAVE"); }, "Test Block") ||
      !expectBlockEditRefusal([&] { Submit("SAVEAS"); }, "Test Block")) {
    error = "Test Block did not refuse drawing saves from the menu or command line"; return false;
  }
  RunRibbonAction("##BeCloseTest");
  if (m_State.blockTest || !m_State.blockEditActive || m_State.drawing.lineCount() != 1) {
    error = "Closing Test Block did not restore the unsaved block editor"; return false;
  }
  Submit("BCLOSE discard");
  if (m_State.blockEditActive || !SwitchDrawing(secondDrawing) || m_State.drawing.lineCount() != 0 ||
      !SwitchDrawing(1) || m_State.drawing.lineCount() != 1) {
    error = "BCLOSE did not restore normal drawing tab behavior"; return false;
  }
  QTemporaryDir temporary;
  if (!temporary.isValid()) { error = "Cannot create smoke-test temporary directory"; return false; }
  const QString drawingPath = temporary.filePath("roundtrip.dwg");
  const auto submitWithDestination = [&](const QString& command, const QString& destination,
                                         const QString& format = {}) {
    QTimer choose;
    bool destinationSelected = false;
    connect(&choose, &QTimer::timeout, this, [&] {
      if (auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
        if (destinationSelected) return;
        destinationSelected = true;
        if (!format.isEmpty()) dialog->selectNameFilter(format);
        dialog->selectFile(destination);
        QMetaObject::invokeMethod(dialog, "accept", Qt::QueuedConnection);
        QTimer::singleShot(2000, dialog, &QDialog::reject);
      } else if (auto* modal = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
        auto* warning = qobject_cast<QMessageBox*>(modal);
        if (destinationSelected && warning && warning->windowTitle() == "Save DXF" &&
            warning->button(QMessageBox::Save))
          warning->button(QMessageBox::Save)->click();
        else
          modal->reject();
      }
    });
    choose.start(1);
    QSettings settings;
    const auto fileDialog = settings.value("editor/fileDialog");
    settings.setValue("editor/fileDialog", true);
    Submit(command);
    if (fileDialog.isValid()) settings.setValue("editor/fileDialog", fileDialog);
    else settings.remove("editor/fileDialog");
  };
  submitWithDestination("SAVE", drawingPath);
  if (m_State.activeDocFilePath != drawingPath.toUtf8().toStdString() ||
      m_State.activeDocSavedRevision != m_State.cadGpuRevision) {
    error = "First SAVE did not name the drawing and mark it saved"; return false;
  }
  m_Viewport->grabFramebuffer();
  const auto recentEntries = recent::Load(UserDataDirectory() / "gosurvey-recent.json");
  const auto savedEntry = std::find_if(recentEntries.begin(), recentEntries.end(), [&](const recent::Entry& entry) {
    return QDir::fromNativeSeparators(QString::fromUtf8(entry.path.c_str())) == drawingPath;
  });
  if (savedEntry == recentEntries.end() || savedEntry->thumb.empty() ||
      !HasVisibleDrawingPreview(QImage(QString::fromStdWString(
          (UserDataDirectory() / "thumbnails" / std::filesystem::u8path(savedEntry->thumb)).wstring())))) {
    error = "The saved drawing did not get a visible recent thumbnail";
    return false;
  }
  auto loaded = std::make_unique<AppCommandState>();
  if (!OpenDrawingDocument(*loaded, drawingPath.toUtf8().constData(), m_Log) || loaded->drawing.lineCount() != 1) {
    error = "DWG round trip lost line geometry"; return false;
  }
  Submit("MKLINE 3,3, 4,4");
  const auto savedRevision = m_State.activeDocSavedRevision;
  const QString copyPath = temporary.filePath("copy.dwg");
  submitWithDestination("SAVE", copyPath);
  if (m_State.activeDocFilePath != drawingPath.toUtf8().toStdString() ||
      m_State.activeDocSavedRevision != savedRevision ||
      !OpenDrawingDocument(*loaded, copyPath.toUtf8().constData(), m_Log) ||
      loaded->drawing.lineCount() != 2) {
    error = "SAVE did not write a copy while keeping the original active and dirty"; return false;
  }
  const QString saveAsPath = temporary.filePath("renamed.dwg");
  submitWithDestination("SAVEAS", saveAsPath, "AutoCAD 2013 Drawing (*.dwg)");
  if (m_State.activeDocFilePath != saveAsPath.toUtf8().toStdString() ||
      m_State.activeDocSavedRevision != m_State.cadGpuRevision ||
      DwgVersionName(saveAsPath.toUtf8().constData()) != "AutoCAD 2013" ||
      !OpenDrawingDocument(*loaded, saveAsPath.toUtf8().constData(), m_Log) ||
      loaded->drawing.lineCount() != 2 ||
      !OpenDrawingDocument(*loaded, drawingPath.toUtf8().constData(), m_Log) ||
      loaded->drawing.lineCount() != 1) {
    error = "SAVEAS did not rebind the drawing and preserve the old file"; return false;
  }
  Submit("MKLINE 5,5, 6,6");
  quickSaveActions.first()->trigger();
  if (m_State.activeDocSavedRevision != m_State.cadGpuRevision ||
      DwgVersionName(saveAsPath.toUtf8().constData()) != "AutoCAD 2013" ||
      !OpenDrawingDocument(*loaded, saveAsPath.toUtf8().constData(), m_Log) ||
      loaded->drawing.lineCount() != 3) {
    error = "The File menu's Save did not quick-save the current DWG in its existing version"; return false;
  }
  QSettings saveSettings;
  const auto savedFileDialog = saveSettings.value("editor/fileDialog");
  Submit("FILEDIA");
  Submit("0", true);
  const QString promptedPath = temporary.filePath("prompted copy.dwg");
  Submit("SAVEAS");
  Submit("2010", true);
  m_Command->setText(QStringLiteral("\"%1\"").arg(promptedPath));
  QKeyEvent acceptSavePath(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
  QApplication::sendEvent(m_Command, &acceptSavePath);
  const bool promptedSaveWorked = m_State.activeDocFilePath == promptedPath.toUtf8().toStdString() &&
      DwgVersionName(promptedPath.toUtf8().constData()) == "AutoCAD 2010";
  Submit("SAVE");
  Submit("", true);
  Submit(promptedPath, true);
  Submit("NO", true);
  const bool overwriteDeclined = !m_DrawingSavePrompt && !m_Log.empty() && m_Log.back() == "Save canceled.";
  if (savedFileDialog.isValid()) saveSettings.setValue("editor/fileDialog", savedFileDialog);
  else saveSettings.remove("editor/fileDialog");
  if (!promptedSaveWorked || !overwriteDeclined) {
    error = "FILEDIA 0 did not save the requested DWG version or honor overwrite refusal"; return false;
  }
  QTimer confirmDxf;
  connect(&confirmDxf, &QTimer::timeout, this, [] {
    auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
    if (!box) return;
    if (auto* save = box->button(QMessageBox::Save)) save->click();
    else box->reject();
  });
  const QString dxfPath = temporary.filePath("saved.dxf");
  submitWithDestination("SAVEAS", dxfPath, "AutoCAD 2018 ASCII DXF (*.dxf)");
  confirmDxf.start(1);
  const bool dxfAdopted = m_State.activeDocFilePath == dxfPath.toUtf8().toStdString();
  if (dxfAdopted) {
    Submit("MKLINE 7,7, 8,8");
    Submit("QSAVE");
  }
  const QString dxfCopy = temporary.filePath(QString::fromUtf8(u8"copie d’été.dxf"));
  Submit("FILEDIA 0");
  Submit("SAVE");
  Submit("DXF", true);
  Submit(dxfCopy, true);
  if (savedFileDialog.isValid()) saveSettings.setValue("editor/fileDialog", savedFileDialog);
  else saveSettings.remove("editor/fileDialog");
  confirmDxf.stop();
  const auto reportDxfFailure = [&](const QString& step) {
    error = step;
    for (size_t i = m_Log.size() > 12 ? m_Log.size() - 12 : 0; i < m_Log.size(); ++i)
      error += "\n" + QString::fromUtf8(m_Log[i].c_str());
    return false;
  };
  if (!dxfAdopted)
    return reportDxfFailure("DXF SAVEAS did not make the destination current");
  if (m_State.activeDocFilePath != dxfPath.toUtf8().toStdString())
    return reportDxfFailure("DXF SAVE changed the current drawing");
  if (!OpenDrawingDocument(*loaded, dxfPath.toUtf8().constData(), m_Log) || loaded->drawing.lineCount() != 4)
    return reportDxfFailure(QString("DXF QSAVE round trip expected four lines and found %1").arg(loaded->drawing.lineCount()));
  if (!OpenDrawingDocument(*loaded, dxfCopy.toUtf8().constData(), m_Log) || loaded->drawing.lineCount() != 4)
    return reportDxfFailure(QString("DXF SAVE copy expected four lines and found %1").arg(loaded->drawing.lineCount()));
  const QString pdfPath = temporary.filePath("viewer.pdf");
  {
    QPdfWriter writer(pdfPath);
    QPainter painter(&writer);
    painter.drawText(100, 100, "GoSurvey Qt PDF smoke test");
  }
  if (!RunPdfSmokeChecks(pdfPath, error)) return false;
  TraverseData traverse;
  traverse.hasStartBearing = true;
  traverse.isClosedLoop = true;
  traverse.startStationId = 0;
  for (int station : {1, 2, 3, 0}) {
    TraverseLeg leg;
    leg.stationId = station;
    leg.hasHorizAngle = true; leg.horizAngleDeg = 90;
    leg.hasHorizDist = true; leg.horizDist = station == 1 ? 100.1 : 100;
    traverse.legs.push_back(leg);
  }
  ComputeTraverse(traverse);
  m_State.traverseData = traverse;
  auto* adjustment = new AdjustmentWindow(m_State, m_Log, this);
  if (!adjustment->RunSmokeChecks(error)) { delete adjustment; return false; }
  delete adjustment;
  // Verify the in-place MTEXT editor, floating Text Formatting toolbar, ruler and contextual ribbon tab.
  Submit("MTEXT");
  Submit("-15,12");
  Submit("35,0");
  QCoreApplication::processEvents(QEventLoop::AllEvents, 100);
  if (!m_InPlaceText || !m_TextToolbar || !m_TextRuler) {
    error = "MTEXT did not open the in-place editor, toolbar and ruler"; return false;
  }
  m_InPlaceText->setPlainText("WARNING: Survey Note 1/2\nSecond line of MTEXT");
  QCoreApplication::processEvents(QEventLoop::AllEvents, 100);
  if (const QString shot = qEnvironmentVariable("GOSURVEY_CAPTURE_MTEXT_PNG"); !shot.isEmpty())
    grab().save(shot);
  CloseInPlaceTextEditor(false);
  if (!VerifySurveyPointDisplayUndoSync(error)) return false;
  const QColor previousBackground = m_Viewport->ModelBackgroundColor();
  const bool hadCustomBackground = m_State.viewportUseCustomBackground;
  const QColor testBackground("#374d63");
  const auto chooseBackground = [&](QPushButton* button, const QColor& color) {
    QTimer::singleShot(0, this, [color] {
      if (auto* picker = qobject_cast<QColorDialog*>(QApplication::activeModalWidget())) {
        picker->setCurrentColor(color);
        QMetaObject::invokeMethod(picker, "accept");
      }
    });
    button->click();
  };
  ShowSettings();
  auto* settingsDialog = findChild<QDialog*>("applicationSettings");
  auto* backgroundButton = settingsDialog ? settingsDialog->findChild<QPushButton*>("settingsViewportBackground") : nullptr;
  auto* categories = settingsDialog ? settingsDialog->findChild<QListWidget*>("settingsCategories") : nullptr;
  if (!backgroundButton || !categories || categories->findItems("Display", Qt::MatchExactly).isEmpty()) {
    error = "Settings did not expose the viewport background under Display";
    return false;
  }
  categories->setCurrentItem(categories->findItems("Display", Qt::MatchExactly).front());
  if (const QString capture = qEnvironmentVariable("GOSURVEY_CAPTURE_SETTINGS_PNG"); !capture.isEmpty())
    settingsDialog->grab().save(capture);
  chooseBackground(backgroundButton, testBackground);
  const bool staged = m_Viewport->ModelBackgroundColor() == previousBackground;
  settingsDialog->findChild<QPushButton*>("settingsApply")->click();
  const QImage backgroundFrame = m_Viewport->grabFramebuffer();
  const QColor renderedBackground = backgroundFrame.pixelColor(3, 3);
  auto reloadedSettings = std::make_unique<AppCommandState>();
  LoadUserStartupPrefs(*reloadedSettings);
  const bool savedBackground = reloadedSettings->viewportUseCustomBackground &&
      QColor::fromRgbF(reloadedSettings->viewportBgR, reloadedSettings->viewportBgG,
                      reloadedSettings->viewportBgB).name() == testBackground.name();
  if (hadCustomBackground) chooseBackground(backgroundButton, previousBackground);
  else settingsDialog->findChild<QPushButton*>("settingsResetViewportBackground")->click();
  settingsDialog->findChild<QPushButton*>("settingsOk")->click();
  if (!staged || !savedBackground || renderedBackground.name() != testBackground.name()) {
    error = "The viewport background was not staged, saved, and rendered through Settings";
    return false;
  }
  Refresh();
  return true;
}

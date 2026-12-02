#include "EditorWindow.hpp"
#include "EditorViewFrameDialog.hpp"  // REQ-517.1
#include "EditorSheetsDialog.hpp"  // REQ-518.1
#include "EditorSampleLinesDialog.hpp"  // REQ-519.1
#include "EditorSectionSheetsDialog.hpp"  // REQ-519.3
#include "DrawingDocumentTabBar.hpp"
#include "StylePreview.hpp"
#include "QtAccent.hpp"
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
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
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
constexpr int kAdaptiveDockWidthThreshold = 1320;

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

class TopographicTreeWidget final : public QTreeWidget {
 public:
  explicit TopographicTreeWidget(bool rightCorner, QWidget* parent = nullptr)
      : QTreeWidget(parent), m_RightCorner(rightCorner) {}

 protected:
  void paintEvent(QPaintEvent* event) override {
    QTreeWidget::paintEvent(event);
    if (qApp->property("cadLightTheme").toBool()) return;
    // The tree owns the background. Exclude occupied rows so decoration can never
    // cover a value, selection highlight, or an expanded project entry.
    QRegion openBackground(viewport()->rect());
    for (QTreeWidgetItemIterator it(this); *it; ++it) {
      const QRect row = visualItemRect(*it);
      if (row.isEmpty()) continue;
      QRect content = row;
      if (m_RightCorner && !(*it)->isSelected())
        content.setRight(qMin(row.right(), row.left() + fontMetrics().horizontalAdvance((*it)->text(0)) + 30));
      openBackground -= content.adjusted(-2, -1, 2, 1);
    }
    QPainter painter(viewport());
    painter.setClipRegion(openBackground);
    const qreal artWidth = viewport()->width() * (m_RightCorner ? .82 : 1.0);
    const qreal artHeight = artWidth * (m_RightCorner ? 120.0 / 220.0 : 220.0 / 300.0);
    const QRectF area(m_RightCorner ? viewport()->width() - artWidth : 0,
                      viewport()->height() - artHeight, artWidth, artHeight);
    if (m_RightCorner) qtArtwork::DrawRisingContours(painter, area);
    else qtArtwork::DrawTerrainContours(painter, area);
  }

 private:
  bool m_RightCorner;
};

class TopographicStartBody final : public QWidget {
 public:
  explicit TopographicStartBody(QWidget* parent = nullptr) : QWidget(parent) {}

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    const bool dark = !qApp->property("cadLightTheme").toBool();
    painter.fillRect(rect(), dark ? QColor("#1c2024") : QColor("#f5f6f7"));
    if (!dark) return;
    const qreal cornerWidth = width() * .35;
    const qreal cornerHeight = cornerWidth * 220.0 / 300.0;
    qtArtwork::DrawTerrainContours(painter,
        QRectF(width() - cornerWidth, -cornerHeight * .30, cornerWidth, cornerHeight), true, .70);
    qtArtwork::DrawTerrainContours(painter,
        QRectF(0, height() - cornerHeight, cornerWidth, cornerHeight), false, .75);
  }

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
  const int stepX = std::max(1, image.width() / 240);
  const int stepY = std::max(1, image.height() / 160);
  int visible = 0;
  int samples = 0;
  for (int y = 0; y < image.height(); y += stepY) {
    for (int x = 0; x < image.width(); x += stepX) {
      const auto c = image.pixelColor(x, y);
      const int high = std::max({c.red(), c.green(), c.blue()});
      const int low = std::min({c.red(), c.green(), c.blue()});
      if (high > 58 || high - low > 24) ++visible;
      ++samples;
    }
  }
  return samples > 0 && visible > samples / 1000;
}

void QueueRecentDrawing(AppCommandState& state, const std::string& path) {
  if (path.empty()) return;
  const auto dataDir = UserDataDirectory().empty() ? std::filesystem::path(".") : UserDataDirectory();
  recent::Note(dataDir / "gosurvey-recent.json", path, "", QDateTime::currentSecsSinceEpoch());
  state.pendingThumbnailPath = path;
  state.pendingThumbnailTabIdx = state.activeDrawingIdx;
}
}

QIcon CadCommandIcon(const QString& icon) {
  const auto path = QtAsset("icons/" + icon);
  if (path.isEmpty()) return {};
  auto image = QImage(path).convertToFormat(QImage::Format_ARGB32);
  // Keep the supplied icon artwork; give its neutral white strokes contrast on light controls.
  if (qApp->palette().color(QPalette::Window).lightness() > 128) {
    for (int y = 0; y < image.height(); ++y) for (int x = 0; x < image.width(); ++x) {
      const auto color = image.pixelColor(x, y);
      if (color.alpha() && std::max({color.red(), color.green(), color.blue()}) - std::min({color.red(), color.green(), color.blue()}) < 28)
        image.setPixelColor(x, y, QColor(48, 57, 66, color.alpha()));
    }
  } else {
    // Keep command artwork neutral-light on the graphite workspace while preserving semantic colors
    // such as the amber accents in the supplied icon set.
    for (int y = 0; y < image.height(); ++y) for (int x = 0; x < image.width(); ++x) {
      const auto color = image.pixelColor(x, y);
      const int high = std::max({color.red(), color.green(), color.blue()});
      const int low = std::min({color.red(), color.green(), color.blue()});
      if (color.alpha() && high - low < 32)
        image.setPixelColor(x, y, QColor(226, 230, 234, color.alpha()));
    }
  }
  const QPixmap normal = QPixmap::fromImage(image);
  QIcon result(normal);
  QImage disabled = image;
  const QColor disabledInk = qApp->palette().color(QPalette::Window).lightness() > 128
      ? QColor("#666666") : QColor("#92a6b5");
  for (int y = 0; y < disabled.height(); ++y) for (int x = 0; x < disabled.width(); ++x) {
    auto color = disabled.pixelColor(x, y);
    if (color.alpha()) disabled.setPixelColor(x, y, QColor(disabledInk.red(), disabledInk.green(),
                                                           disabledInk.blue(), color.alpha()));
  }
  result.addPixmap(QPixmap::fromImage(disabled), QIcon::Disabled);
  return result;
}

QString NormalizedCommandIconName(QString name) {
  name = name.toLower();
  name.remove(QRegularExpression("[^a-z0-9]"));
  return name;
}

QString GeneratedCommandIconFamily(const QString& name, const QString& description) {
  const QString text = (name + " " + description).toLower();
  if (text.contains("surface") || text.contains("terrain") || text.contains("grading") ||
      text.contains("contour") || text.contains("watershed") || text.contains("catchment")) return "terrain";
  if (text.contains("point") || text.contains("survey") || text.contains("traverse") ||
      text.contains("station") || text.contains("bearing") || text.contains("elevation")) return "survey";
  if (text.contains("layer")) return "layers";
  if (text.contains("dimension") || text.contains("measure") || text.contains("distance") ||
      text.contains("volume") || text.contains("massprop") || text.contains("angle")) return "dimension";
  if (text.contains("block") || text.contains("solid") || text.contains("mesh") ||
      text.contains("box") || text.contains("cylinder") || text.contains("sphere")) return "solid";
  if (text.contains("import") || text.contains("export") || text.contains("open") ||
      text.contains("save") || text.contains("file") || text.contains("project")) return "file";
  if (text.contains("view") || text.contains("zoom") || text.contains("orbit") ||
      text.contains("camera") || text.contains("perspective") || text.contains("fov")) return "view";
  if (text.contains("setting") || text.contains("option") || text.contains("unit") ||
      text.contains("style") || text.contains("config")) return "settings";
  if (text.contains("delete") || text.contains("erase") || text.contains("trim") ||
      text.contains("remove") || text.contains("purge")) return "edit";
  if (text.contains("move") || text.contains("copy") || text.contains("rotate") ||
      text.contains("scale") || text.contains("mirror") || text.contains("array") ||
      text.contains("offset")) return "transform";
  if (text.contains("leader")) return "dimension";
  if (text.contains("line") || text.contains("poly") || text.contains("curve") ||
      text.contains("spline") || text.contains("arc")) return "geometry";
  if (text.contains("list") || text.contains("table") || text.contains("report") ||
      text.contains("search") || text.contains("stats") || text.contains("catalog")) return "data";
  if (text.contains("pipe") || text.contains("fitting")) return "pipe";
  return "utility";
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
  ribbonRow->setContentsMargins(0, 0, 0, 0);
  ribbonRow->setSpacing(2);
  while (QLayoutItem* item = strip->takeAt(0)) ribbonRow->addItem(item);
  delete strip;
  outer->addLayout(ribbonRow);

  auto* docStrip = new QWidget(wrapper);
  docStrip->setObjectName("drawingTabRow");
  docStrip->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  const int tabHeight = tabs->height();
  docStrip->setFixedHeight(tabHeight);
  auto* docLayout = new QHBoxLayout(docStrip);
  docLayout->setContentsMargins(0, 0, 0, 0);
  docLayout->setSpacing(0);
  tabs->setParent(docStrip);
  tabs->setExpanding(false);
  tabs->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
  docLayout->addWidget(tabs, 0);
  auto* newDrawingTab = new QToolButton(docStrip);
  newDrawingTab->setObjectName("drawingTabNew");
  newDrawingTab->setText("+");
  newDrawingTab->setToolTip("New drawing");
  newDrawingTab->setFixedSize(22, 22);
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
  startLayout->setContentsMargins(6, 6, 6, 6);
  startLayout->setSpacing(0);
  const QString cardColor = "palette(alternate-base)";
  const QString edgeColor = "palette(mid)";
  const QString textColor = "palette(window-text)";
  const QString mutedColor = "palette(placeholder-text)";
  const QString primaryAccent = "palette(link)";
  const QString secondaryAccent = "palette(mid)";
  const QString searchIcon = qApp->palette().color(QPalette::Window).lightness() < 128
      ? "icons/search_dark.svg" : "icons/search_light.svg";

  auto* pageScroll = new QScrollArea(start);
  pageScroll->setObjectName("startPageScroll");
  pageScroll->setFrameShape(QFrame::NoFrame);
  pageScroll->setWidgetResizable(true);
  pageScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  pageScroll->setStyleSheet("QScrollArea#startPageScroll { border:1px solid palette(mid); border-radius:6px; background:palette(window); }");
  auto* body = new TopographicStartBody(pageScroll);
  body->setObjectName("startPageBody");
  auto* bodyLayout = new QVBoxLayout(body);
  bodyLayout->setContentsMargins(10, 7, 10, 6);
  bodyLayout->setSpacing(6);

  auto* welcome = new QWidget(body);
  auto* welcomeLayout = new QVBoxLayout(welcome);
  welcomeLayout->setContentsMargins(0, 0, 0, 0);
  welcomeLayout->setSpacing(1);
  auto* welcomeTitle = new QLabel("Welcome to GoSurvey", welcome);
  welcomeTitle->setObjectName("startWelcomeTitle");
  welcomeTitle->setStyleSheet(QString("font-size:22px; font-weight:700; color:%1; border:0;").arg(textColor));
  welcomeLayout->addWidget(welcomeTitle);
  bodyLayout->addWidget(welcome);

  auto* actionRow = new QHBoxLayout();
  actionRow->setSpacing(8);
  auto addActionCard = [&](const QString& name, const QString& iconName, const QString& titleText,
                           const QString& description, const QString& accent,
                           std::function<void()> action) {
    auto* card = new QPushButton(body);
    card->setObjectName(name);
    card->setAccessibleName(titleText);
    card->setCursor(Qt::PointingHandCursor);
    card->setMinimumHeight(48);
    card->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    card->setStyleSheet(QString(
        "QPushButton#%1 { text-align:left; background:%2; border:1px solid %3; border-left:3px solid %4; border-radius:8px; padding:0; }"
        "QPushButton#%1:hover { background:%5; border-color:%6; }"
        "QPushButton#%1:pressed { background:%7; }")
        .arg(name, cardColor, edgeColor, accent,
             "palette(midlight)", accent, "palette(mid)"));
    auto* top = new QHBoxLayout(card);
    top->setContentsMargins(8, 4, 8, 4);
    top->setSpacing(8);
    auto* icon = new QLabel(card);
    icon->setObjectName(name + "Icon");
    icon->setProperty("cadIcon", iconName);
    icon->setProperty("cadIconSize", QSize(26, 26));
    icon->setPixmap(CadCommandIcon(iconName).pixmap(26, 26));
    icon->setAttribute(Qt::WA_TransparentForMouseEvents);
    top->addWidget(icon);
    auto* cardLayout = new QVBoxLayout();
    cardLayout->setSpacing(0);
    top->addLayout(cardLayout, 1);
    auto* arrow = new QLabel("→", card);
    arrow->setStyleSheet(QString("font-size:15px; color:%1; border:0;").arg(mutedColor));
    arrow->setAttribute(Qt::WA_TransparentForMouseEvents);
    top->addWidget(arrow);
    auto* heading = new QLabel(titleText, card);
    heading->setStyleSheet(QString("font-size:14px; font-weight:650; color:%1; border:0;").arg(textColor));
    heading->setAttribute(Qt::WA_TransparentForMouseEvents);
    cardLayout->addWidget(heading);
    auto* copy = new QLabel(description, card);
    copy->setWordWrap(true);
    copy->setStyleSheet(QString("color:%1; border:0;").arg(mutedColor));
    copy->setAttribute(Qt::WA_TransparentForMouseEvents);
    cardLayout->addWidget(copy);
    connect(card, &QPushButton::clicked, this, [action = std::move(action)] { action(); });
    actionRow->addWidget(card, 1);
  };
  addActionCard("startNewDrawing", "New_Drawing.png", "New drawing",
                "Start a fresh survey drawing with a template.", primaryAccent,
                [this] { NewDrawing(); });
  addActionCard("startOpenDrawing", "Open.png", "Open drawing",
                "Browse your files and open an existing drawing.", primaryAccent,
                [this] { Submit("OPEN"); });
  addActionCard("startNewProject", "New_Drawing.png", "New project",
                "Create a project and its first drawing.", primaryAccent,
                [this] { NewProject(); });
  addActionCard("startOpenProject", "Open.png", "Open project",
                "Open an existing GoSurvey project.", primaryAccent,
                [this] { Submit("OPENPROJECT"); });
  bodyLayout->addLayout(actionRow);

  auto* columns = new QBoxLayout(QBoxLayout::LeftToRight);
  columns->setObjectName("startContentColumns");
  columns->setSpacing(8);
  auto* drawingsPanel = new QWidget(body);
  drawingsPanel->setObjectName("startRecentDrawingsPanel");
  auto* drawingsLayout = new QVBoxLayout(drawingsPanel);
  drawingsLayout->setContentsMargins(0, 0, 0, 0);
  drawingsLayout->setSpacing(6);
  auto* recentHeader = new QHBoxLayout();
  auto* drawingsHeading = new QLabel("Recent drawings", drawingsPanel);
  drawingsHeading->setStyleSheet(QString("font-size:15px; font-weight:650; color:%1;").arg(textColor));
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
  gridMode->setText("Grid");
  gridMode->setCheckable(true);
  auto* listMode = new QToolButton(drawingsPanel);
  listMode->setObjectName("recentListMode");
  listMode->setText("List");
  listMode->setCheckable(true);
  m_RecentListView = true;
  listMode->setChecked(true);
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
  recentOptions->hide();
  drawingsLayout->addWidget(recentOptions);
  connect(seeAllRecent, &QToolButton::clicked, this, [this, seeAllRecent, recentOptions] {
    m_RecentShowAll = !m_RecentShowAll;
    seeAllRecent->setText(m_RecentShowAll ? "Show less  ‹" : "See all  ›");
    recentOptions->setVisible(m_RecentShowAll);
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
  m_RecentTiles = new QWidget(drawingsPanel);
  m_RecentTiles->setObjectName("recentDrawingTiles");
  auto* recentScroll = new QScrollArea(drawingsPanel);
  recentScroll->setObjectName("recentDrawingsScroll");
  recentScroll->setFrameShape(QFrame::NoFrame);
  recentScroll->setWidgetResizable(true);
  recentScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  recentScroll->setWidget(m_RecentTiles);
  // QScrollArea makes its content opaque by default; keep the terrain visible
  // through the open space between drawing cards.
  m_RecentTiles->setAutoFillBackground(false);
  recentScroll->viewport()->setAutoFillBackground(false);
  recentScroll->setStyleSheet("QScrollArea#recentDrawingsScroll { background:transparent; border:0; }");
  recentScroll->setMinimumHeight(54);
  recentScroll->setMaximumHeight(80);
  recentScroll->setMaximumHeight(QWIDGETSIZE_MAX);
  drawingsLayout->addWidget(recentScroll, 1);
  connect(m_RecentSearch, &QLineEdit::textChanged, this, [this] { RefreshRecentDrawings(); });
  connect(sort, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) { RefreshRecentDrawings(); });
  columns->addWidget(drawingsPanel, 2);

  auto* sidePanel = new QWidget(body);
  sidePanel->setObjectName("startRightColumn");
  sidePanel->setMinimumWidth(340);
  sidePanel->setMaximumWidth(560);
  auto* sideColumn = new QVBoxLayout(sidePanel);
  sideColumn->setContentsMargins(0, 0, 0, 0);
  sideColumn->setSpacing(4);

  auto* projectsCard = new QFrame(sidePanel);
  projectsCard->setObjectName("startProjectsCard");
  projectsCard->setStyleSheet(QString("QFrame#startProjectsCard { background:%1; border:1px solid %2; border-radius:8px; }").arg(cardColor, edgeColor));
  auto* projectsLayout = new QVBoxLayout(projectsCard);
  projectsLayout->setContentsMargins(6, 5, 6, 5);
  projectsLayout->setSpacing(3);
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

  auto* quickCard = new QFrame(sidePanel);
  quickCard->setObjectName("startQuickLinksCard");
  quickCard->setStyleSheet(QString("QFrame#startQuickLinksCard { background:%1; border:1px solid %2; border-radius:8px; }").arg(cardColor, edgeColor));
  auto* quickLayout = new QVBoxLayout(quickCard);
  quickLayout->setContentsMargins(6, 5, 6, 5);
  quickLayout->setSpacing(3);
  auto* quickHeading = new QLabel("Quick links", quickCard);
  quickHeading->setStyleSheet(QString("font-size:13px; font-weight:650; color:%1; border:0;").arg(textColor));
  quickLayout->addWidget(quickHeading);
  auto* quickGrid = new QGridLayout();
  quickGrid->setSpacing(5);
  auto addQuickLink = [&](const QString& label, const QString& detail, const QString& icon, int column,
                          const QString& accent, std::function<void()> action) {
    auto* link = new QToolButton(quickCard);
    link->setObjectName("startQuickLink");
    link->setAccessibleName(label);
    link->setAccessibleDescription(detail);
    link->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    QString linkText = label;
    linkText.replace("&", "&&");
    link->setText(linkText);
    link->setToolTip(label + " — " + detail);
    link->setIcon(CadCommandIcon(icon));
    link->setProperty("cadIcon", icon);
    link->setIconSize(QSize(20, 20));
    link->setMinimumHeight(44);
    link->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  link->setStyleSheet(QString("QToolButton { color:%1; background:transparent; border:0; border-radius:6px; padding:3px 3px; font-size:12px; font-weight:600; } QToolButton:hover { background:palette(midlight); border:0; }")
                            .arg(textColor, accent));
    connect(link, &QToolButton::clicked, this, [action = std::move(action)] { action(); });
    quickGrid->addWidget(link, 0, column);
  };
  addQuickLink("Templates", "Use a survey template", "c3d_newfolder.png", 0, secondaryAccent,
               [this] { NewDrawing(); });
  addQuickLink("Survey setup", "Drawing units & plot scale", "c3d_dwgsettings.png", 1, secondaryAccent,
               [this] { ShowUnits(); });
  addQuickLink("Import points", "Import survey point files", "Import.png", 2, secondaryAccent,
               [this] { Submit("IMPORTPOINTS"); });
  addQuickLink("Application settings", "Customize GoSurvey", "settings.png", 3, secondaryAccent,
               [this] { ShowSettings(); });
  quickLayout->addLayout(quickGrid);
  sideColumn->addWidget(quickCard);

  auto* resourcesCard = new QFrame(sidePanel);
  resourcesCard->setObjectName("startLearningCard");
  resourcesCard->setStyleSheet(QString("QFrame#startLearningCard { background:%1; border:1px solid %2; border-radius:8px; }").arg(cardColor, edgeColor));
  auto* resourcesLayout = new QVBoxLayout(resourcesCard);
  resourcesLayout->setContentsMargins(6, 5, 6, 5);
  resourcesLayout->setSpacing(1);
  auto* resourcesHeader = new QHBoxLayout();
  auto* resourcesHeading = new QLabel("Learning resources", resourcesCard);
  resourcesHeading->setStyleSheet(QString("font-size:13px; font-weight:650; color:%1; border:0;").arg(textColor));
  resourcesHeader->addWidget(resourcesHeading, 1);
  auto* resourcesSeeAll = new QToolButton(resourcesCard);
  resourcesSeeAll->setText("View all  ›");
  resourcesSeeAll->setCursor(Qt::PointingHandCursor);
  resourcesSeeAll->setStyleSheet(QString("QToolButton { color:%1; border:0; padding:3px; } QToolButton:hover { color:%2; }").arg(primaryAccent, "palette(link)"));
  resourcesHeader->addWidget(resourcesSeeAll);
  resourcesLayout->addLayout(resourcesHeader);
  auto addResourceLink = [&](const QString& title, const QString& detail, const QString& icon,
                             const QString& url, const QString& objectName) {
    auto* link = new QToolButton(resourcesCard);
    link->setObjectName(objectName);
    link->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    link->setIcon(CadCommandIcon(icon));
    link->setProperty("cadIcon", icon);
    link->setIconSize(QSize(16, 16));
    QString linkTitle = title;
    linkTitle.replace("&", "&&");
    link->setText(linkTitle + "    ›");
    link->setToolTip(title + " — " + detail);
    link->setAccessibleName(title);
    link->setAccessibleDescription(detail);
    link->setMinimumHeight(24);
    link->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    link->setStyleSheet(QString("QToolButton { text-align:left; color:%1; background:transparent; border:0;  padding:1px 4px; font-size:12px; font-weight:550; } QToolButton:hover { background:%2; }")
                            .arg(textColor, "palette(midlight)", secondaryAccent));
    connect(link, &QToolButton::clicked, this, [url] { QDesktopServices::openUrl(QUrl(url)); });
    resourcesLayout->addWidget(link);
  };
  addResourceLink("Getting started", "Install and make your first drawing", "app.png",
                  "https://gosurveycad.com/docs/", "startGettingStartedLink");
  addResourceLink("User guide", "Guides, reference and workflows", "app.png",
                  "https://gosurveycad.com/docs/", "startUserGuideLink");
  addResourceLink("Help & support", "Find answers and contact support", "app.png",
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
    const auto local = ucs::WorldToUcs(m_State.activeUcs, m_DynamicCursor);
    const QString readout = QString("%1  X %2   Y %3   Z %4").arg(CadUcsIsWorld(m_State) ? "WCS" : "UCS")
        .arg(local.x, 0, 'f', 4).arg(local.y, 0, 'f', 4).arg(local.z, 0, 'f', 4)
        + (m_State.alignmentCursorReadout.empty() ? QString() : QString("   |   ") + QString::fromUtf8(m_State.alignmentCursorReadout.c_str()));
    // Elided, never clipped: a coordinate missing its first digits would read as a valid one.
    m_Coordinates->setText(m_Coordinates->fontMetrics().elidedText(readout, Qt::ElideRight, m_Coordinates->width()));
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
  spaceRow->setContentsMargins(0, 0, 4, 0);
  spaceRow->setSpacing(2);
  m_SpaceTabs = new DrawingDocumentTabBar(spaceBar, DrawingDocumentTabBar::Kind::Space);
  m_SpaceTabs->setObjectName("paperSpaceTabs");
  m_SpaceTabs->setContextMenuPolicy(Qt::CustomContextMenu);
  spaceRow->addWidget(m_SpaceTabs);
  auto* manageLayouts = new QToolButton(spaceBar);
  manageLayouts->setObjectName("manageLayoutsButton");
  manageLayouts->setText("☰");
  manageLayouts->setToolTip("Manage layouts");
  manageLayouts->setAccessibleName("Manage layouts");
  manageLayouts->setFixedSize(20, 18);
  manageLayouts->setAutoRaise(true);
  spaceRow->addWidget(manageLayouts);
  spaceRow->addStretch(1);
  setCentralWidget(center);
  BuildRibbon();
  BuildDocks();
  UpdateChromeIcons();
  m_Coordinates = new QLabel(this);
  statusBar()->setMinimumHeight(24);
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
  // Narrow side panels by default; a saved layout keeps the widths the user chose.
  resizeDocks({m_PropertiesDock, m_ToolspaceDock}, {210, 210}, Qt::Horizontal);
  restoreState(settings.value("editor/layout").toByteArray(), 2);
  Refresh();
  qApp->installEventFilter(this);
}

void EditorWindow::ShowStatusNotice(const QString& text, int milliseconds) {
  auto* notice = findChild<QLabel*>("statusNotice");
  if (!notice) return;
  notice->setText(text);
  notice->show();
  auto* timer = notice->findChild<QTimer*>();
  if (!timer) {
    timer = new QTimer(notice);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, notice, &QWidget::hide);
  }
  timer->start(milliseconds);
}

QAction* EditorWindow::CommandAction(const QString& label, const QString& icon,
                                    const QString& command, const QKeySequence& shortcut) {
  auto* action = new QAction(CadCommandIcon(icon), label, this);
  action->setProperty("cadIcon", icon);
  if (action->icon().isNull()) action->setIcon(QIcon(QtAsset("icons/app.png")));
  action->setObjectName("command_" + command);
  action->setToolTip(label + " (" + command + ")");
  action->setShortcut(shortcut);
  addAction(action);
  connect(action, &QAction::triggered, this, [this, command] { Submit(command); });
  return action;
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

void EditorWindow::UpdateChromeIcons() {
  for (auto* command : findChildren<QAction*>())
    if (command->property("cadIcon").isValid()) command->setIcon(CadCommandIcon(command->property("cadIcon").toString()));
  for (auto* button : findChildren<QAbstractButton*>())
    if (button->property("cadIcon").isValid()) button->setIcon(CadCommandIcon(button->property("cadIcon").toString()));
  for (auto* label : findChildren<QLabel*>()) if (label->property("cadIcon").isValid()) {
    QSize size = label->property("cadIconSize").toSize();
    if (!size.isValid()) size = QSize(24, 24);
    label->setPixmap(CadCommandIcon(label->property("cadIcon").toString()).pixmap(size));
  }
  for (auto* dock : findChildren<QDockWidget*>()) for (auto* button : dock->findChildren<QAbstractButton*>()) {
    if (button->objectName() != "qt_dockwidget_closebutton" && button->objectName() != "qt_dockwidget_floatbutton") continue;
    auto glyph = button->icon().pixmap(32, 32);
    if (glyph.isNull()) continue;
    QPainter painter(&glyph); painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    painter.fillRect(glyph.rect(), palette().color(QPalette::WindowText)); painter.end();
    button->setIcon(QIcon(glyph));
  }
  for (auto* button : findChildren<QToolButton*>())
    if (button->objectName().startsWith("collapsed_") && button->menu() && !button->menu()->actions().isEmpty()) {
      button->setIcon(button->menu()->actions().front()->icon());
      button->menu()->setIcon(button->icon());
    }
}

void EditorWindow::BuildRibbon() {
  auto* applicationMenu = new QMenu(this);
  applicationMenu->setObjectName("goSurveyApplicationMenu");
  auto* file = applicationMenu->addMenu("&File");
  file->setObjectName("fileMenu");
  file->addAction(CommandAction("&New", "New.png", "NEW", QKeySequence::New));
  file->addAction(CommandAction("&Open...", "Open.png", "OPEN", QKeySequence::Open));
  file->addAction(CommandAction("&Save", "Save.png", "QSAVE", QKeySequence::Save));
  file->addAction(CommandAction("Save &as...", "Save_As.png", "SAVEAS", QKeySequence::SaveAs));
  file->addAction(CommandAction("Save as &Template...", "Save_As.png", "SAVETEMPLATE")); file->addAction(CommandAction("Drawing &Recovery...", "Open.png", "DRAWINGRECOVERY"));
  file->addSeparator();
  file->addAction(CommandAction("Drawing Settings...", "settings.png", "DRAWINGSETTINGS"));
  file->addSeparator();
  file->addAction(CommandAction("New project...", "New_Drawing.png", "NEWPROJECT"));
  file->addAction(CommandAction("Open project...", "Open.png", "OPENPROJECT"));
  file->addAction(CommandAction("Project Settings...", "settings.png", "PROJECTSETTINGS"));
  file->addAction(CommandAction("Project Health...", "settings.png", "PROJECTHEALTH"));
  file->addAction(CommandAction("Refresh Project Files...", "Refresh.png", "REFRESH"));
  file->addAction(CommandAction("Pack Project...", "Save.png", "PACKPROJECT"));
  file->addAction(CommandAction("Open Packed Project...", "Open.png", "OPENPACK"));
  file->addAction(CommandAction("Create Turnover...", "Active_File.png", "TURNOVER"));
  file->addAction(CommandAction("Add PDF to project...", "Pdf.png", "ADDPDFTOPROJECT"));
  file->addAction(CommandAction("Add Drawing to Project...", "Active_File.png", "ADDDRAWING"));
  file->addSeparator();
  file->addAction(CommandAction("PDF viewer...", "Pdf.png", "PDFVIEW"));
  file->addSeparator();
  file->addAction("Exit", this, &QWidget::close);
  auto* edit = applicationMenu->addMenu("&Edit");
  edit->addAction(CommandAction("Undo", "Undo.png", "UNDO", QKeySequence::Undo));
  edit->addAction(CommandAction("Redo", "Redo.png", "REDO", QKeySequence::Redo));
  edit->addAction(CommandAction("Copy", "Copy.png", "COPYCLIP", QKeySequence::Copy));
  edit->addAction(CommandAction("Paste", "Paste.png", "PASTE", QKeySequence::Paste));
  auto* viewMenu = applicationMenu->addMenu("&View"); viewMenu->setObjectName("viewMenu");
  auto* surveyReports = viewMenu->addAction("Survey reports");
  surveyReports->setObjectName("viewSurveyReports");
  connect(surveyReports, &QAction::triggered, this, [this] { ShowSurveyReports(); });
  auto* orientation = viewMenu->addMenu("Orientation");
  orientation->setObjectName("viewOrientation");
  struct View { const char* name; float azimuth; float elevation; };
  for (const auto& view : {View{"Top", 0, 90}, View{"Front", 0, 0}, View{"Right", 90, 0},
      View{"Back", 180, 0}, View{"Left", -90, 0}, View{"Bottom", 0, -90}, View{"Home", 45, 35.264f}})
    connect(orientation->addAction(view.name), &QAction::triggered, this, [this, view] { m_Viewport->SetOrientation(view.azimuth, view.elevation); });
  auto* zoomExtents = CommandAction("Zoom extents", "Zoom_Extents.png", "ZOOMEXTENTS");
  zoomExtents->setObjectName("viewZoomExtents");
  viewMenu->addAction(zoomExtents);
  auto* appearance = viewMenu->addMenu("Appearance");
  auto* themes = new QActionGroup(this); themes->setExclusive(true);
  for (bool light : {false, true}) {
    auto* action = appearance->addAction(light ? "Classic light" : "Graphite");
    action->setCheckable(true); action->setChecked(qApp->property("cadLightTheme").toBool() == light); themes->addAction(action);
    connect(action, &QAction::triggered, this, [this, light] {
      ApplyQtAppearance(*qApp, light);
      QSettings settings; settings.setValue("editor/lightTheme", light);
      UpdateChromeIcons();
      Refresh();
    });
  }
  viewMenu->addSeparator();
  connect(viewMenu->addAction("Settings…"), &QAction::triggered, this, [this] { ShowSettings(); });
  viewMenu->addSeparator();
  applicationMenu->addMenu("&Survey")->addAction(CommandAction("Least-squares adjustment...", "Adjust.png", "LSA"));
  auto* help = applicationMenu->addMenu("&Help");
  auto* whatsNewAction = help->addAction("What's new", this, [this] { ShowWhatsNew(); });
  whatsNewAction->setObjectName("helpWhatsNewAction");
  auto* aboutAction = help->addAction("About GoSurvey", this, [this] { ShowWhatsNew(); });
  aboutAction->setObjectName("aboutGoSurveyAction");
  BuildTitleBar(applicationMenu);
  BuildRibbonPages();
  InstallDrawingDocumentTabStripImpl(this, m_Tabs);
  if (auto* newTab = findChild<QToolButton*>("drawingTabNew"))
    connect(newTab, &QToolButton::clicked, this, [this] { NewDrawing(); });
}

// Tab order in the Toolspace: Project, Prospector, Settings (REQ-142).
namespace {
int ToolspaceTabIndex(AppCommandState::ToolspaceTab tab) {
  switch (tab) {
    case AppCommandState::ToolspaceTab::Project: return 0;
    case AppCommandState::ToolspaceTab::Settings: return 2;
    case AppCommandState::ToolspaceTab::Prospector: break;
  }
  return 1;
}

AppCommandState::ToolspaceTab ToolspaceTabFromIndex(int index) {
  if (index == 0) return AppCommandState::ToolspaceTab::Project;
  if (index == 2) return AppCommandState::ToolspaceTab::Settings;
  return AppCommandState::ToolspaceTab::Prospector;
}
}  // namespace

void EditorWindow::BuildDocks() {
  auto makeDock = [&](const char* title, const char* name, Qt::DockWidgetArea area, QWidget* widget) {
    auto* dock = new QDockWidget(title, this);
    dock->setObjectName(name);
    dock->setWidget(widget);
    addDockWidget(area, dock);
    for (auto* menu : findChildren<QMenu*>())
      if (menu->objectName() == "viewMenu") menu->addAction(dock->toggleViewAction());
    return dock;
  };
  // One tree per tab (REQ-142). Prospector is created first so it stays the dock's first tree; the tab order is set below.
  auto makeToolspaceTree = [this](const char* name, const char* header) {
    auto* tree = new TopographicTreeWidget(true, this);
    tree->setObjectName(name);
    tree->setHeaderLabel(header);
    tree->setUniformRowHeights(true);
    tree->setIndentation(14);
    tree->setMinimumWidth(0);
    tree->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tree, &QWidget::customContextMenuRequested, this, [this, tree](const QPoint& position) { ShowToolspaceContextMenu(tree, position); });
    connect(tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item, int) {
      const auto index = item->data(0, Qt::UserRole);
      if (index.isValid()) SwitchDrawing(index.toInt());
    });
    return tree;
  };
  m_Toolspace = makeToolspaceTree("toolspaceProspectorTree", "Prospector");
  m_ToolspaceProject = makeToolspaceTree("toolspaceProjectTree", "Project");
  m_ToolspaceSettings = makeToolspaceTree("toolspaceSettingsTree", "Settings");
  auto* projectPage = new QWidget(this);
  projectPage->setObjectName("toolspaceProjectPage");
  auto* projectLayout = new QVBoxLayout(projectPage);
  projectLayout->setContentsMargins(2, 2, 2, 2);
  auto* projectButtons = new QGridLayout();  // two rows, so the buttons do not set the dock's width
  m_ToolspaceRefresh = new QPushButton("Refresh", projectPage);
  m_ToolspaceRefresh->setObjectName("toolspaceRefresh");
  connect(m_ToolspaceRefresh, &QPushButton::clicked, this, [this] { Submit("REFRESH"); });
  m_ToolspaceProjectHealth = new QPushButton("Project Health", projectPage);
  m_ToolspaceProjectHealth->setObjectName("toolspaceProjectHealth");
  connect(m_ToolspaceProjectHealth, &QPushButton::clicked, this, [this] { Submit("PROJECTHEALTH"); });
  projectButtons->addWidget(m_ToolspaceRefresh, 0, 0);
  projectButtons->addWidget(m_ToolspaceProjectHealth, 1, 0, 1, 2);
  m_ToolspaceAddPdf = new QPushButton("Add PDF...", projectPage);
  m_ToolspaceAddPdf->setObjectName("toolspaceAddPdf");
  connect(m_ToolspaceAddPdf, &QPushButton::clicked, this, [this] { Submit("ADDPDFTOPROJECT"); });
  projectButtons->addWidget(m_ToolspaceAddPdf, 0, 1);
  projectLayout->addLayout(projectButtons);
  projectLayout->addWidget(m_ToolspaceProject);
  auto* toolspaceTabs = new QTabWidget(this);
  toolspaceTabs->setObjectName("toolspaceTabs");
  toolspaceTabs->addTab(projectPage, "Project");
  toolspaceTabs->addTab(m_Toolspace, "Prospector");
  toolspaceTabs->addTab(m_ToolspaceSettings, "Settings");
  toolspaceTabs->setCurrentIndex(ToolspaceTabIndex(AppCommandState::ToolspaceTab::Prospector));
  // Connected after the initial tabs exist, so building the tab bar does not overwrite the saved tab.
  connect(toolspaceTabs, &QTabWidget::currentChanged, this, [this](int index) { m_State.toolspaceTab = ToolspaceTabFromIndex(index); });
  m_ToolspaceDock = makeDock("Toolspace", "toolspaceDock", Qt::RightDockWidgetArea, toolspaceTabs);
  BuildPropertiesPanel();
  m_PropertiesScroll->setMinimumWidth(0);
  m_PropertiesDock = makeDock("Properties", "propertiesDock", Qt::LeftDockWidgetArea, m_PropertiesScroll);
  m_PropertiesDock->setMinimumWidth(0);
  m_PropertiesDock->raise();

  auto makeRail = [this](const QString& title, const char* objectName, Qt::ToolBarArea area, QDockWidget* dock) {
    auto* rail = new QToolBar(title, this);
    rail->setObjectName(objectName);
    rail->setMovable(false);
    rail->setFloatable(false);
    rail->setAllowedAreas(area);
    rail->setOrientation(Qt::Vertical);
    rail->setToolButtonStyle(Qt::ToolButtonIconOnly);
    rail->setIconSize(QSize(18, 18));
    rail->setMinimumWidth(28);
    rail->setMaximumWidth(28);
    rail->setStyleSheet(
        "QToolBar#adaptivePropertiesRail, QToolBar#adaptiveToolspaceRail { border:0; padding:2px 1px; spacing:2px; background:palette(window); }"
        "QToolBar#adaptivePropertiesRail QToolButton, QToolBar#adaptiveToolspaceRail QToolButton { min-width:20px; min-height:22px; padding:2px; border:1px solid palette(mid); border-radius:5px; background:palette(button); }"
        "QToolBar#adaptivePropertiesRail QToolButton:hover, QToolBar#adaptiveToolspaceRail QToolButton:hover { border-color:palette(highlight); background:palette(midlight); }");
    auto* toggle = dock->toggleViewAction();
    const QString iconName = dock == m_PropertiesDock ? "c3d_properties.png" : "toolspace.png";
    toggle->setText(title);
    toggle->setProperty("cadIcon", iconName);
    toggle->setToolTip(QString("Show or hide the %1 panel").arg(title));
    QIcon railIcon = CadCommandIcon(iconName);
    if (railIcon.isNull())
      railIcon = style()->standardIcon(dock == m_PropertiesDock
          ? QStyle::SP_FileDialogDetailedView : QStyle::SP_DirOpenIcon);
    toggle->setIcon(railIcon);
    rail->addAction(toggle);
    addToolBar(area, rail);
    if (dock == m_PropertiesDock) m_PropertiesRailInstalled = true;
    else m_ToolspaceRailInstalled = true;
    connect(toggle, &QAction::toggled, this, [this, dock](bool visible) {
      if (!m_UpdatingAdaptiveDocks) {
        if (dock == m_PropertiesDock) {
          m_PropertiesDockWanted = visible;
          if (width() < kAdaptiveDockWidthThreshold) {
            m_PropertiesDockExpandedCompact = visible;
            if (visible) m_ToolspaceDockExpandedCompact = false;
          }
        } else {
          m_ToolspaceDockWanted = visible;
          if (width() < kAdaptiveDockWidthThreshold) {
            m_ToolspaceDockExpandedCompact = visible;
            if (visible) m_PropertiesDockExpandedCompact = false;
          }
        }
        if (visible && width() < kAdaptiveDockWidthThreshold)
          resizeDocks({dock}, {dock == m_PropertiesDock ? 220 : 260}, Qt::Horizontal);
        UpdateAdaptiveDocks();
      }
    });
    return rail;
  };
  m_PropertiesRail = makeRail("Properties", "adaptivePropertiesRail", Qt::LeftToolBarArea, m_PropertiesDock);
  m_ToolspaceRail = makeRail("Toolspace", "adaptiveToolspaceRail", Qt::RightToolBarArea, m_ToolspaceDock);
  m_PropertiesRail->hide();
  m_ToolspaceRail->hide();
  m_CommandBar = new FloatingCommandBar(m_Viewport);
  m_CommandBar->refreshViewportCursor = [this] { m_Viewport->RefreshCommandCursor(); };
  m_CommandBar->optionSelected = [this](const QString& shortcut) { Submit(shortcut); m_Command->setFocus(); };
  m_Transcript = m_CommandBar->Transcript();
  m_Command = m_CommandBar->Input();
  connect(new QShortcut(QKeySequence(Qt::Key_F2), this), &QShortcut::activated, this, [this] { m_CommandBar->ToggleConsole(); });
  auto* toggleCommand = new QAction("Command line", this);
  toggleCommand->setShortcut(QKeySequence("Ctrl+9")); addAction(toggleCommand);
  connect(toggleCommand, &QAction::triggered, this, [this] { m_CommandBar->ToggleVisible(); });
  if (auto* view = findChild<QMenu*>("viewMenu")) view->addAction(toggleCommand);
  toggleCommand->setObjectName("viewCommandLine");
  m_Command->setPlaceholderText("Type a command or coordinates");
  m_CommandSuggestions = new QListView(this);
  m_CommandSuggestions->setObjectName("commandSuggestionPopup");
  // A Qt::Popup grabs subsequent key presses after the first character opened suggestions,
  // preventing the focused command line from receiving the rest of a typed query.
  m_CommandSuggestions->setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
  m_CommandSuggestions->setAttribute(Qt::WA_ShowWithoutActivating);
  m_CommandSuggestions->setFocusPolicy(Qt::NoFocus);
  m_CommandSuggestions->setFrameShape(QFrame::NoFrame);
  m_CommandSuggestions->setSelectionMode(QAbstractItemView::SingleSelection);
  m_CommandSuggestions->setEditTriggers(QAbstractItemView::NoEditTriggers);
  m_CommandSuggestions->setIconSize(QSize(18, 18));
  m_CommandSuggestions->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
  m_CommandSuggestions->setStyleSheet(
      "QListView#commandSuggestionPopup { background: palette(base); color: palette(text); "
      "border: 1px solid palette(mid); border-radius: 8px; padding: 4px; outline: none; }"
      "QListView#commandSuggestionPopup::item { padding: 3px 9px; min-height: 18px; border-radius: 4px; }"
      "QListView#commandSuggestionPopup::item:selected { background: palette(highlight); "
      "color: palette(highlighted-text); }");
  m_CommandSuggestionModel = new QStandardItemModel(m_CommandSuggestions);
  m_CommandSuggestions->setModel(m_CommandSuggestionModel);

  QHash<QString, QIcon> commandIcons;
  for (const auto* action : findChildren<QAction*>()) {
    QString name = action->property("ribbonCommand").toString();
    if (name.isEmpty() && action->objectName().startsWith("command_"))
      name = action->objectName().mid(QString("command_").size());
    if (name.isEmpty()) continue;
    const QString iconName = action->property("cadIcon").toString();
    const QIcon icon = iconName.isEmpty() ? action->icon() : CadCommandIcon(iconName);
    if (!icon.isNull()) commandIcons.insert(name.toUpper(), icon);
  }
  static const QHash<QString, QString> resourceIcons = [] {
    QHash<QString, QString> icons;
    const QDir commandIconDirectory(QtAsset("icons"));
    for (const auto& entry : commandIconDirectory.entryInfoList({"*.png", "*.svg"}, QDir::Files)) {
      const QString key = NormalizedCommandIconName(entry.completeBaseName());
      if (!key.isEmpty() && !icons.contains(key)) icons.insert(key, entry.fileName());
    }
    return icons;
  }();
  const QHash<QString, QString> semanticIconNames{
      {"CIRCLE", "Circle_Center_Radius.png"}, {"3DPOLY", "3D_Polyline.png"},
      {"FEATURELINE", "c3d_featureline.png"}, {"GRADING", "c3d_grading.png"},
      {"TRIMSTATE", "Auto_Trimming.png"}, {"EXPORTPTS", "c3d_exportpoints.png"},
      {"EXPORTPOINTS", "c3d_exportpoints.png"}, {"QUICKPROFILE", "c3d_quickprofile.png"},
      {"SURFACECREATE", "c3d_surfaces.png"}, {"ZOOMEXTENTS", "Zoom_Extensis.png"},
      {"MOVESEL", "3D_Move.png"}, {"ROTATESEL", "3D_Rotate.png"},
      {"SCALESEL", "Scale.png"}, {"MIRRORSEL", "3D_Mirror.png"},
      {"DELETE", "erase.png"}, {"MATCHPROP", "Match_Properties.png"},
      {"DRAWINGSETTINGS", "c3d_dwgsettings.png"}, {"PROJECTSETTINGS", "settings.png"},
      {"PROJECTHEALTH", "settings.png"}, {"PACKPROJECT", "Save.png"},
      {"TURNOVER", "Active_File.png"}, {"OPENPACK", "Open.png"},
      {"BLOCKLIST", "Blocks_Palette.png"}, {"BLOCKLIB", "Blocks_Palette.png"},
      {"BLOCKFAV", "Blocks_Palette.png"}, {"BLOCKRECENT", "Blocks_Palette.png"},
      {"COPYCLIP", "Copy_Clip.png"}, {"PASTEBLOCK", "Paste.png"},
      {"PDFATTACH", "Pdf.png"}, {"PDFVIEW", "Pdf.png"}, {"PDFSPLIT", "Pdf.png"},
      {"IMPORTPOINTS", "c3d_transferpoints.png"}, {"EXPORTLANDXML", "c3d_exportto.png"},
      {"VOLDASH", "c3d_surfaces.png"}, {"SURFACEIMPORTFILE", "c3d_surfaces.png"},
      {"PIPERUN", "c3d_pipenet.png"}, {"PIPESYS", "c3d_pipenet.png"},
      {"PIPECATALOG", "c3d_pipenet.png"}, {"BEDIT", "Block_Editor.png"},
      {"BSAVE", "Save.png"}, {"BSAVEAS", "Save_As.png"}};
  connect(m_Command, &QLineEdit::textEdited, this,
          [this, commandIcons, semanticIconNames](const QString& text) mutable {
    if (m_DrawingSavePrompt || m_SetFileDialogPending) {
      m_CommandSuggestions->hide();
      return;
    }
    if (DynamicInputAcceptsInput()) {
      m_CommandSuggestions->hide();
      UpdateDraftingInputFromCommandLine(text);
      return;
    }
    m_CommandSuggestionModel->clear();
    const QString query = text.trimmed();
    const auto suggestions = query.isEmpty()
        ? std::vector<CommandSuggestion>{}
        : FuzzyCommandSuggestions(query.toUtf8().toStdString(), 30);
    for (const auto& suggestion : suggestions) {
      const QString name = QString::fromUtf8(suggestion.name.c_str());
      QIcon icon = commandIcons.value(name);
      if (icon.isNull()) {
        const QString semanticFile = semanticIconNames.value(name);
        if (!semanticFile.isEmpty()) icon = CadCommandIcon(semanticFile);
      }
      if (icon.isNull()) {
        const QString resourceFile = resourceIcons.value(NormalizedCommandIconName(name));
        if (!resourceFile.isEmpty()) icon = CadCommandIcon(resourceFile);
      }
      if (icon.isNull()) {
        const QString generated = GeneratedCommandIconFamily(name, QString::fromUtf8(suggestion.description.c_str()));
        icon = CadCommandIcon("commands/" + generated + ".svg");
      }
      commandIcons.insert(name, icon);
      auto* item = new QStandardItem(icon, name);
      item->setEditable(false);
      item->setToolTip(QString::fromUtf8(suggestion.description.c_str()));
      m_CommandSuggestionModel->appendRow(item);
    }
    const int rows = m_CommandSuggestionModel->rowCount();
    if (rows == 0) { m_CommandSuggestions->hide(); return; }
    const int visibleRows = std::min(rows, 8);
    const int popupHeight = visibleRows * 32 + 10;
    const QPoint inputTop = m_Command->mapToGlobal(QPoint(0, 0));
    m_CommandSuggestions->setGeometry(inputTop.x(), inputTop.y() - popupHeight,
                                      m_Command->width(), popupHeight);
    const QModelIndex first = m_CommandSuggestionModel->index(0, 0);
    m_CommandSuggestions->setCurrentIndex(first);
    m_CommandSuggestions->scrollToTop();
    m_CommandSuggestions->show();
    m_CommandSuggestions->raise();
  });
  connect(m_CommandSuggestions, &QListView::clicked, this, [this](const QModelIndex& index) {
    if (!index.isValid() || (DynamicInputAcceptsInput())) return;
    if (m_State.activeDrawingIdx == 0) {
      m_CommandSuggestions->hide();
      m_Command->clear();
      m_CommandBar->Append("Open or create a drawing before entering commands.");
      return;
    }
    const QString command = index.data(Qt::DisplayRole).toString();
    m_CommandSuggestions->hide();
    m_Command->clear();
    Submit(command);
    m_Command->setFocus(Qt::OtherFocusReason);
  });
}

void EditorWindow::UpdateAdaptiveDocks() {
  const bool drawingActive = m_State.activeDrawingIdx > 0;
  const bool compact = width() < kAdaptiveDockWidthThreshold;
  // The View-menu dock toggles are unavailable on Start because there is no drawing workspace to show them in.
  if (m_PropertiesDock) {
    auto* action = m_PropertiesDock->toggleViewAction();
    action->setEnabled(drawingActive);
    action->setText(drawingActive ? "Properties" : "Properties (open a drawing)");
    action->setToolTip(drawingActive ? "Show or hide the Properties panel." : "Open a drawing to use the Properties panel.");
  }
  if (m_ToolspaceDock) {
    auto* action = m_ToolspaceDock->toggleViewAction();
    action->setEnabled(drawingActive);
    action->setText(drawingActive ? "Toolspace" : "Toolspace (open a drawing)");
    action->setToolTip(drawingActive ? "Show or hide the Toolspace panel." : "Open a drawing to use Toolspace.");
  }
  if (auto* view = findChild<QMenu*>("viewMenu")) {
    if (auto* orientation = view->findChild<QMenu*>("viewOrientation")) {
      orientation->setEnabled(drawingActive);
      orientation->setTitle(drawingActive ? "Orientation" : "Orientation (open a drawing)");
    }
    if (auto* zoom = findChild<QAction*>("viewZoomExtents")) {
      zoom->setEnabled(drawingActive);
      zoom->setText(drawingActive ? "Zoom extents" : "Zoom extents (open a drawing)");
    }
    if (auto* commandLine = findChild<QAction*>("viewCommandLine")) {
      commandLine->setEnabled(drawingActive);
      commandLine->setText(drawingActive ? "Command line" : "Command line (open a drawing)");
    }
  }
  m_UpdatingAdaptiveDocks = true;
  if (m_PropertiesDock) m_PropertiesDock->setVisible(drawingActive && m_PropertiesDockWanted && (!compact || m_PropertiesDockExpandedCompact));
  if (m_ToolspaceDock) m_ToolspaceDock->setVisible(drawingActive && m_ToolspaceDockWanted && (!compact || m_ToolspaceDockExpandedCompact));
  const bool showPropertiesRail = drawingActive && compact && !m_PropertiesDockExpandedCompact;
  const bool showToolspaceRail = drawingActive && compact && !m_ToolspaceDockExpandedCompact;
  auto updateRail = [this](QToolBar* rail, Qt::ToolBarArea area, bool shouldShow, bool& installed) {
    if (!rail) return;
    if (shouldShow && !installed) {
      rail->setMinimumWidth(28);
      rail->setMaximumWidth(28);
      addToolBar(area, rail);
      installed = true;
    } else if (!shouldShow && installed) {
      removeToolBar(rail);
      rail->setMinimumWidth(0);
      rail->setMaximumWidth(0);
      installed = false;
    }
    rail->setVisible(shouldShow);
  };
  updateRail(m_PropertiesRail, Qt::LeftToolBarArea, showPropertiesRail, m_PropertiesRailInstalled);
  updateRail(m_ToolspaceRail, Qt::RightToolBarArea, showToolspaceRail, m_ToolspaceRailInstalled);
  m_UpdatingAdaptiveDocks = false;
  if (compact && m_PropertiesDockExpandedCompact && m_ToolspaceDockExpandedCompact) {
    if (m_PropertiesDock) m_PropertiesDock->setVisible(false);
    m_PropertiesDockExpandedCompact = false;
  }
  if (m_CommandBar) m_CommandBar->SetAdaptiveFullWidth(compact);
  // QMainWindow can defer dock/toolbar geometry until the next event pass. Keep
  // the viewport size current before callers project world coordinates or hit-test it.
  if (layout()) layout()->activate();
}

void EditorWindow::Submit(const QString& command, bool fromCommandLine) {
  ResetDraftingInput();
  if (!command.trimmed().isEmpty()) {
    if (m_CommandHistory.isEmpty() || m_CommandHistory.last() != command) m_CommandHistory.push_back(command);
    if (m_CommandHistory.size() > 500) m_CommandHistory.removeFirst();
    m_HistoryIndex = static_cast<int>(m_CommandHistory.size());
    if (m_CommandBar) m_CommandBar->Append("Command: " + command.trimmed());
  }
  const QString verb = command.trimmed().toUpper();
  if (!fromCommandLine && (m_DrawingSavePrompt || m_SetFileDialogPending)) {
    m_DrawingSavePrompt.reset();
    m_SetFileDialogPending = false;
    m_Log.push_back("Command canceled.");
  }
  if (m_DrawingSavePrompt) {
    SubmitDrawingSavePrompt(command.trimmed());
    Refresh();
    return;
  }
  if (m_SetFileDialogPending || verb == "FILEDIA" || verb.startsWith("FILEDIA ")) {
    QSettings settings;
    const bool current = settings.value("editor/fileDialog", true).toBool();
    if (!m_SetFileDialogPending && verb == "FILEDIA") {
      CancelActiveCommand(m_State, m_Log);
      m_SetFileDialogPending = true;
      m_Log.push_back(current ? "Enter new value for FILEDIA <1>:" :
                               "Enter new value for FILEDIA <0>:");
      m_Command->setFocus();
      Refresh();
      return;
    }
    const QString value = m_SetFileDialogPending ? verb : verb.mid(7).trimmed();
    if (value == "0" || value == "1") {
      settings.setValue("editor/fileDialog", value == "1");
    } else if (!value.isEmpty()) {
      m_Log.push_back("FILEDIA expects 0 or 1.");
      Refresh();
      return;
    }
    m_SetFileDialogPending = false;
    m_Log.push_back(settings.value("editor/fileDialog", true).toBool() ? "FILEDIA = 1" : "FILEDIA = 0");
    Refresh();
    return;
  }
  if (verb == "LAYOUT") { ShowLayoutManager(); return; }
  if (verb.startsWith("LAYOUT ")) {
    if (m_State.activeDrawingIdx == 0) { m_Log.push_back("LAYOUT - open a drawing first."); Refresh(); return; }
    if (ActiveDrawingReadOnly()) { QMessageBox::information(this, "Read-only drawing", "Layouts cannot be changed in a read-only drawing."); return; }
    HandleLayoutCommand(command.mid(7).toUtf8().toStdString(), m_State, m_Log); Refresh(); return;
  }
  if (verb == "PAGESETUP") { StartPageSetupCommand(m_State, m_Log); if (m_State.showPageSetupManager) ShowPageSetupManager(); else Refresh(); return; }
  if ((verb == "PIPERUN" || verb == "PIPE") && m_State.active == AppCommandState::Kind::None && m_State.activeDrawingIdx > 0) {
    const QString commandText = RunPipeRunDialog();  // no arguments opens the dialog; it submits the command
    if (!commandText.isEmpty()) Submit(commandText);
    return;
  }
  if (verb == "CREATEVIEWFRAMES") {  // REQ-517.1: no arguments opens the dialog; the dialog then submits the command
    if (m_State.activeDrawingIdx == 0) { m_Log.push_back("CREATEVIEWFRAMES - open a drawing first."); Refresh(); return; }
    if (ActiveDrawingReadOnly()) { QMessageBox::information(this, "Read-only drawing", "View frames cannot be created in a read-only drawing."); return; }
    if (m_State.drawing.alignments.empty()) { m_Log.push_back("CREATEVIEWFRAMES - this drawing has no alignment to frame."); Refresh(); return; }
    const QString commandText = RunCreateViewFramesDialog(this, m_State);
    if (!commandText.isEmpty()) Submit(commandText);
    return;
  }
  if (verb == "CREATESHEETS") {  // REQ-518.1: no arguments opens the dialog; the dialog then submits the command
    if (m_State.activeDrawingIdx == 0) { m_Log.push_back("CREATESHEETS - open a drawing first."); Refresh(); return; }
    if (ActiveDrawingReadOnly()) { QMessageBox::information(this, "Read-only drawing", "Sheets cannot be created in a read-only drawing."); return; }
    const QString commandText = RunCreateSheetsDialog(this, m_State);
    if (!commandText.isEmpty()) Submit(commandText);
    return;
  }
  if (verb == "CREATESAMPLELINES") {  // REQ-519.1: no arguments opens the dialog; the dialog then submits the command
    if (m_State.activeDrawingIdx == 0) { m_Log.push_back("CREATESAMPLELINES - open a drawing first."); Refresh(); return; }
    if (ActiveDrawingReadOnly()) { QMessageBox::information(this, "Read-only drawing", "Sample lines cannot be created in a read-only drawing."); return; }
    const QString commandText = RunCreateSampleLinesDialog(this, m_State);
    if (!commandText.isEmpty()) Submit(commandText);
    return;
  }
  if (verb == "CREATESECTIONSHEETS") {  // REQ-519.3: no arguments opens the dialog; the dialog then submits the command
    if (m_State.activeDrawingIdx == 0) { m_Log.push_back("CREATESECTIONSHEETS - open a drawing first."); Refresh(); return; }
    if (ActiveDrawingReadOnly()) { QMessageBox::information(this, "Read-only drawing", "Sheets cannot be created in a read-only drawing."); return; }
    const QString commandText = RunCreateSectionSheetsDialog(this, m_State);
    if (!commandText.isEmpty()) Submit(commandText);
    return;
  }
  if (verb == "VPSCALE" || verb.startsWith("VPSCALE ")) {
    const QString value = command.trimmed().mid(7).trimmed();
    if (value.isEmpty()) ShowViewportScale();
    else if (ActiveDrawingReadOnly()) QMessageBox::information(this, "Read-only drawing", "Viewport scale cannot be changed in a read-only drawing.");
    else { HandleVpscaleCommand(value.toUtf8().toStdString(), m_State, m_Log); Refresh(); }
    return;
  }
  if (verb == "NEW") NewDrawing();
  else if (verb == "COPYCLIP") CopySelectionToClipboard(m_State, m_Log);
  else if (verb == "CUT") CutSelection();
  else if (verb == "PASTECLIP") StartPasteCommand(m_State, m_Log);
  else if (verb == "NEWPROJECT") NewProject();
  else if (verb == "OPENPROJECT") {
    const auto path = QFileDialog::getOpenFileName(this, "Open project", {}, "GoSurvey project (*.gsproj)");
    if (!path.isEmpty()) OpenProject(path, true);
  }
  else if (verb == "PROJECTSETTINGS") {
    if (m_State.activeDrawingIdx > 0 &&
        m_State.activeDrawingIdx < static_cast<int>(m_State.drawingTabs.size()) &&
        m_State.drawingTabs[static_cast<size_t>(m_State.activeDrawingIdx)].projectUid != 0) {
      ShowProjectSettings(m_State.drawingTabs[static_cast<size_t>(m_State.activeDrawingIdx)].projectUid);
    } else {
      QMessageBox::information(this, "Project Settings", "Open a drawing that belongs to a project first.");
    }
  }
  else if (verb == "ADDPDFTOPROJECT") AddPdfToProjectFromDisk();
  else if (verb == "POINTCLOUDATTACH" || verb == "IMPORTPOINTCLOUD") ShowPointCloudAttach();
  else if ((verb.startsWith("POINTCLOUDATTACH ") || verb.startsWith("IMPORTPOINTCLOUD ")) && ActiveDrawingReadOnly())
    QMessageBox::information(this, "Attach Point Cloud", "This drawing is read-only. No point cloud was attached.");
  else if (verb == "EXPORTPTS") ShowPointCloudExport(0);
  else if (verb == "EXPORTPTX") ShowPointCloudExport(1);
  else if (verb == "EXPORTLAS") ShowPointCloudExport(2);
  else if (verb == "EXPORTLAZ") ShowPointCloudExport(3);
  else if (verb == "EXPORTLANDXML") {
    if (m_State.activeDrawingIdx == 0) QMessageBox::information(this, "Export to LandXML", "Open a drawing to export first.");
    else {
      QString path = QFileDialog::getSaveFileName(this, "Export to LandXML", {}, "LandXML (*.xml)");
      if (!path.isEmpty()) {
        if (QFileInfo(path).suffix().isEmpty()) path += ".xml";
        Submit("EXPORTLANDXML \"" + QDir::toNativeSeparators(path) + "\"");
      }
    }
  }
  else if (verb == "IMPORTLANDXML") {
    if (m_State.activeDrawingIdx == 0) QMessageBox::information(this, "Import LandXML", "Open a drawing to import into first.");
    else if (ActiveDrawingReadOnly()) QMessageBox::information(this, "Read-only drawing", "LandXML cannot be imported into a read-only drawing.");
    else {
      QString path = QFileDialog::getOpenFileName(this, "Import LandXML", {}, "LandXML (*.xml *.landxml)");
      if (!path.isEmpty()) Submit("IMPORTLANDXML \"" + QDir::toNativeSeparators(path) + "\"");
    }
  }
  else if (verb == "PROJECTHEALTH" || verb == "PACKPROJECT" || verb == "TURNOVER" || verb == "REFRESH") {
    const auto idx = m_State.activeDrawingIdx;
    const std::uint32_t uid = idx > 0 && idx < static_cast<int>(m_State.drawingTabs.size())
        ? m_State.drawingTabs[static_cast<size_t>(idx)].projectUid : 0;
    if (!uid) QMessageBox::information(this, "Project", "Open a drawing that belongs to a project first.");
    else if (verb == "PROJECTHEALTH") ShowProjectHealth(uid);
    else if (verb == "PACKPROJECT") ShowProjectPack(uid);
    else if (verb == "TURNOVER") ShowProjectTurnover(uid);
    else RefreshProjectFiles();
  }
  else if (verb == "OPENPACK") OpenPackedProject();
  else if (verb == "OPEN") {
    const QString path = QFileDialog::getOpenFileName(this, "Open drawing", {}, "Drawing (*.dwg *.dxf)");
    if (!path.isEmpty()) OpenDrawing(path);
  } else if (verb == "QSAVE") SaveDrawing(DrawingSaveMode::QuickSave, true);
  else if (verb == "SAVE") SaveDrawing(DrawingSaveMode::SaveCopy, true);
  else if (verb == "SAVEAS") SaveDrawing(DrawingSaveMode::SaveAs, true);
  else if (verb == "SAVETEMPLATE") SaveDrawingTemplate();
  else if (verb == "DRAWINGRECOVERY" || verb == "RECOVER") ShowAutosaveRecoveryDialog(true);
  else if (verb == "PDFVIEW") ShowPdf();
  else if (verb == "PDFSPLIT") ShowPdfSplit();
  else if (verb == "LSA" || verb == "TRAVERSE") ShowAdjustment();
  else if (verb == "POINTDATABASE") ShowPoints(true);
  else {
    if (m_State.activeDrawingIdx == 0) NewDrawing();
    const QByteArray input = verb == "CLOSE" && m_State.blockTest ? QByteArray("BCLOSE") : command.toUtf8();
    std::vector<char> buffer(input.begin(), input.end());
    buffer.push_back('\0');
    ProcessCommandLineSubmit(buffer.data(), static_cast<int>(buffer.size()), m_State, m_Log);
    if (m_State.blockEditPickerOpen) ShowBlockEditorPicker();
    if (!m_State.pendingLandXmlConflictPoints.empty()) AskLandXmlPointConflicts();
  }
  Refresh();
}

void EditorWindow::AskLandXmlPointConflicts() {
  auto& pending = m_State.pendingLandXmlConflictPoints;
  QStringList numbers;
  for (const SurveyPoint& point : pending) numbers << QString::number(point.id);
  QMessageBox box(QMessageBox::Question, "LandXML point numbers already exist",
                  QString("%1 imported point number(s) already exist in this drawing: %2.\n"
                          "Overwrite replaces the existing points. Offset keeps both.")
                      .arg(pending.size()).arg(numbers.join(", ")),
                  QMessageBox::NoButton, this);
  auto* overwrite = box.addButton("Overwrite", QMessageBox::DestructiveRole);
  auto* offset = box.addButton("Offset", QMessageBox::AcceptRole);
  box.addButton(QMessageBox::Cancel);
  box.exec();
  int offsetBy = 0;
  bool answered = box.clickedButton() == overwrite || box.clickedButton() == offset;
  if (box.clickedButton() == offset) {
    int maxId = 0;
    for (const SurveyPoint& point : m_State.drawing.surveyPoints) maxId = std::max(maxId, point.id);
    bool ok = false;
    offsetBy = QInputDialog::getInt(this, "Offset point numbers", "ID offset", std::max(maxId, 1), 0, 1000000, 1, &ok);
    answered = ok;
  }
  if (!answered) {
    m_Log.push_back("IMPORTLANDXML — " + std::to_string(pending.size()) + " conflicting point(s) not written.");
  } else {
    PushUndoSnapshot(m_State, "Import LandXML points");
    ResolveConflictingWorldSurveyPoints(m_State, pending, box.clickedButton() == overwrite, offsetBy, &m_Log);
  }
  pending.clear();
  Refresh();
}

bool EditorWindow::ActiveDrawingReadOnly() const {
  if (m_State.activeDrawingIdx <= 0 || m_State.activeDrawingIdx >= static_cast<int>(m_State.drawingTabs.size())) return false;
  const auto uid = m_State.drawingTabs[static_cast<size_t>(m_State.activeDrawingIdx)].projectUid;
  for (const auto& session : m_State.openProjects) if (session.uid == uid) return session.readOnly;
  return false;
}

void EditorWindow::CutSelection() {
  // Cut erases what it copies, so a read-only drawing refuses it (REQ-382). DELETE does not check this yet.
  if (ActiveDrawingReadOnly()) { QMessageBox::information(this, "Read-only drawing", "Objects cannot be cut from a read-only drawing."); return; }
  CutSelectionToClipboard(m_State, m_Log);
  Refresh();
}

void EditorWindow::ShowLayoutManager() {
  if (m_State.activeDrawingIdx == 0) { QMessageBox::information(this, "Layout Manager", "Open a drawing to manage its layouts."); return; }
  QDialog dialog(this); dialog.setObjectName("layoutManager"); dialog.setWindowTitle("Layout Manager"); dialog.resize(420, 260);
  auto* outer = new QVBoxLayout(&dialog);
  auto* description = new QLabel("Switch between model space and paper layouts, or manage the drawing’s sheets.", &dialog);
  description->setWordWrap(true); outer->addWidget(description);
  auto* list = new QListWidget(&dialog); list->setObjectName("layoutManagerList"); outer->addWidget(list, 1);
  auto* row = new QHBoxLayout(); outer->addLayout(row);
  auto* setCurrent = new QPushButton("Set Current", &dialog); setCurrent->setObjectName("layoutSetCurrent");
  auto* add = new QPushButton("New", &dialog); add->setObjectName("layoutNew");
  auto* rename = new QPushButton("Rename…", &dialog); rename->setObjectName("layoutRename");
  auto* remove = new QPushButton("Delete", &dialog); remove->setObjectName("layoutDelete");
  auto* setup = new QPushButton("Page Setup…", &dialog); setup->setObjectName("layoutPageSetup");
  row->addWidget(setCurrent); row->addWidget(add); row->addWidget(rename); row->addWidget(remove); row->addWidget(setup); row->addStretch();
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog); outer->addWidget(buttons);
  const bool writable = !ActiveDrawingReadOnly();
  for (auto* b : {add, rename, remove}) b->setEnabled(writable);
  auto refill = [&] {
    list->clear();
    list->addItem("Model");
    for (const auto& layout : m_State.drawing.paperLayouts) list->addItem(QString::fromUtf8(layout.name.c_str()));
    list->setCurrentRow(m_State.activeSpaceIndex < 0 ? 0 : m_State.activeSpaceIndex + 1);
    setup->setEnabled(list->currentRow() > 0);
  };
  refill();
  connect(setCurrent, &QPushButton::clicked, &dialog, [&] {
    const int rowIndex = list->currentRow();
    if (rowIndex >= 0) { SetActiveSpace(m_State, rowIndex == 0 ? kModelSpaceIndex : rowIndex - 1); Refresh(); refill(); }
  });
  connect(list, &QListWidget::currentRowChanged, &dialog, [&, list, setup](int rowIndex) { setup->setEnabled(rowIndex > 0); });
  connect(list, &QListWidget::itemDoubleClicked, &dialog, [&, list](QListWidgetItem*) {
    const int rowIndex = list->currentRow();
    SetActiveSpace(m_State, rowIndex == 0 ? kModelSpaceIndex : rowIndex - 1); Refresh();
  });
  connect(add, &QPushButton::clicked, &dialog, [&] {
    PushUndoSnapshot(m_State, "Create layout");
    const int index = AddPaperLayout(m_State);
    SetActiveSpace(m_State, index); Refresh(); refill(); list->setCurrentRow(index + 1);
  });
  connect(rename, &QPushButton::clicked, &dialog, [&] {
    const int rowIndex = list->currentRow(); if (rowIndex <= 0) return;
    const int index = rowIndex - 1;
    bool ok = false;
    const QString name = QInputDialog::getText(&dialog, "Rename Layout", "Layout name:", QLineEdit::Normal,
        QString::fromUtf8(m_State.drawing.paperLayouts[static_cast<size_t>(index)].name.c_str()), &ok).trimmed();
    if (!ok) return;
    const auto previous = m_Log.size();
    HandleLayoutCommand("RENAME " + m_State.drawing.paperLayouts[static_cast<size_t>(index)].name + " " + name.toUtf8().toStdString(), m_State, m_Log);
    if (m_Log.size() > previous && m_Log.back().find("renamed") == std::string::npos)
      QMessageBox::warning(&dialog, "Rename Layout", QString::fromUtf8(m_Log.back().c_str()));
    Refresh(); refill(); list->setCurrentRow(index + 1);
  });
  connect(remove, &QPushButton::clicked, &dialog, [&] {
    const int rowIndex = list->currentRow(); if (rowIndex <= 0) return;
    const int index = rowIndex - 1;
    const QString name = list->currentItem()->text();
    if (QMessageBox::question(&dialog, "Delete Layout", "Delete layout “" + name + "”? This can be undone.") != QMessageBox::Yes) return;
    DeletePaperLayout(m_State, index); Refresh(); refill();
  });
  connect(setup, &QPushButton::clicked, &dialog, [&] { const int rowIndex = list->currentRow(); if (rowIndex > 0) ShowPageSetupManager(rowIndex - 1); });
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::accept);
  dialog.exec();
}

void EditorWindow::ShowPageSetupEditor(int targetIndex) {
  const int layoutIndex = m_State.pageSetupLayoutIdx;
  const bool saved = targetIndex >= 0 && targetIndex < static_cast<int>(m_State.drawing.savedPageSetups.size());
  if (!saved && (layoutIndex < 0 || layoutIndex >= static_cast<int>(m_State.drawing.paperLayouts.size()))) return;
  PageSetup draft = saved ? m_State.drawing.savedPageSetups[static_cast<size_t>(targetIndex)]
      : PageSetupFromLayout(m_State.drawing.paperLayouts[static_cast<size_t>(layoutIndex)], "*" + m_State.drawing.paperLayouts[static_cast<size_t>(layoutIndex)].name + "*");
  QDialog dialog(this); dialog.setObjectName("pageSetupEditor"); dialog.setWindowTitle("Page Setup — " + QString::fromUtf8(draft.name.c_str()));
  auto* form = new QFormLayout(&dialog);
  auto* paper = new QComboBox(&dialog); paper->setObjectName("pageSetupPaper");
  for (int i = 0; i < kPaperSizePresetCount; ++i) paper->addItem(QString::fromUtf8(kPaperSizePresets[i].name), i);
  paper->addItem("Custom", -1); paper->setCurrentIndex(std::max(0, draft.presetIdx < 0 ? paper->count() - 1 : draft.presetIdx)); form->addRow("Paper size", paper);
  auto* orientation = new QComboBox(&dialog); orientation->addItems({"Portrait", "Landscape"}); orientation->setCurrentIndex(draft.landscape ? 1 : 0); form->addRow("Orientation", orientation);
  auto* customWidth = new QDoubleSpinBox(&dialog); customWidth->setRange(0.1, 1e5); customWidth->setDecimals(3); customWidth->setSuffix(" in"); customWidth->setValue(draft.portraitWidthIn); form->addRow("Custom width", customWidth);
  auto* customHeight = new QDoubleSpinBox(&dialog); customHeight->setRange(0.1, 1e5); customHeight->setDecimals(3); customHeight->setSuffix(" in"); customHeight->setValue(draft.portraitHeightIn); form->addRow("Custom height", customHeight);
  auto* fit = new QCheckBox("Fit to paper", &dialog); fit->setChecked(draft.fitToPaper); form->addRow("Plot scale", fit);
  auto* scale = new QDoubleSpinBox(&dialog); scale->setRange(0.0001, 1e9); scale->setDecimals(4); scale->setValue(std::max(0.0001f, draft.scaleModelPerPaperIn)); form->addRow("Plot ratio (1 : N)", scale);
  auto* offsetX = new QDoubleSpinBox(&dialog); offsetX->setRange(-1e6, 1e6); offsetX->setDecimals(3); offsetX->setValue(draft.offsetXIn); form->addRow("Offset X (in)", offsetX);
  auto* offsetY = new QDoubleSpinBox(&dialog); offsetY->setRange(-1e6, 1e6); offsetY->setDecimals(3); offsetY->setValue(draft.offsetYIn); form->addRow("Offset Y (in)", offsetY);
  auto* center = new QCheckBox("Center the plot", &dialog); center->setChecked(draft.centerPlot); form->addRow("Placement", center);
  auto* plotStylePath = new QLineEdit(QString::fromUtf8(draft.plotStyleTablePath.c_str()), &dialog);
  plotStylePath->setObjectName("pageSetupPlotStyleTablePath");
  auto* browsePlotStyle = new QPushButton("Browse…", &dialog);
  auto* plotStyleRow = new QWidget(&dialog); auto* plotStyleRowLayout = new QHBoxLayout(plotStyleRow);
  plotStyleRowLayout->setContentsMargins(0, 0, 0, 0); plotStyleRowLayout->addWidget(plotStylePath); plotStyleRowLayout->addWidget(browsePlotStyle);
  form->addRow("Plot style table", plotStyleRow);
  connect(browsePlotStyle, &QPushButton::clicked, &dialog, [this, plotStylePath] {
    const QString path = QFileDialog::getOpenFileName(this, "Select plot style table", plotStylePath->text(),
                                                       "Plot style tables (*.ctb *.stb)");
    if (!path.isEmpty()) plotStylePath->setText(path);
  });
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog); form->addRow(buttons);
  const bool writable = !ActiveDrawingReadOnly();
  for (QWidget* widget : {static_cast<QWidget*>(paper), static_cast<QWidget*>(orientation), static_cast<QWidget*>(customWidth), static_cast<QWidget*>(customHeight), static_cast<QWidget*>(fit), static_cast<QWidget*>(scale), static_cast<QWidget*>(offsetX), static_cast<QWidget*>(offsetY), static_cast<QWidget*>(center), static_cast<QWidget*>(plotStylePath), static_cast<QWidget*>(browsePlotStyle)}) widget->setEnabled(writable);
  auto updateCustom = [paper, customWidth, customHeight, writable] {
    const bool custom = paper->currentData().toInt() < 0;
    customWidth->setEnabled(custom && writable);
    customHeight->setEnabled(custom && writable);
  };
  connect(paper, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, [updateCustom](int) { updateCustom(); });
  updateCustom();
  connect(fit, &QCheckBox::toggled, scale, &QWidget::setDisabled);
  scale->setDisabled(!writable || draft.fitToPaper);
  connect(paper, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, [&](int index) {
    const int preset = paper->itemData(index).toInt(); if (preset >= 0 && preset < kPaperSizePresetCount) {
      draft.presetIdx = preset; draft.portraitWidthIn = kPaperSizePresets[preset].widthIn; draft.portraitHeightIn = kPaperSizePresets[preset].heightIn;
    } else draft.presetIdx = -1;
  });
  connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  if (dialog.exec() != QDialog::Accepted || !writable) { ShowPageSetupManager(layoutIndex); return; }
  const int preset = paper->currentData().toInt(); draft.presetIdx = preset;
  if (preset >= 0 && preset < kPaperSizePresetCount) { draft.portraitWidthIn = kPaperSizePresets[preset].widthIn; draft.portraitHeightIn = kPaperSizePresets[preset].heightIn; }
  else { draft.portraitWidthIn = static_cast<float>(customWidth->value()); draft.portraitHeightIn = static_cast<float>(customHeight->value()); }
  draft.landscape = orientation->currentIndex() == 1; draft.fitToPaper = fit->isChecked(); draft.scaleModelPerPaperIn = static_cast<float>(scale->value());
  draft.offsetXIn = static_cast<float>(offsetX->value()); draft.offsetYIn = static_cast<float>(offsetY->value()); draft.centerPlot = center->isChecked();
  draft.plotStyleTablePath = plotStylePath->text().trimmed().toUtf8().toStdString();
  if (saved) m_State.drawing.savedPageSetups[static_cast<size_t>(targetIndex)] = draft;
  else {
    PushUndoSnapshot(m_State, "Modify page setup");
    ApplyPageSetupToLayout(m_State.drawing.paperLayouts[static_cast<size_t>(layoutIndex)], draft);
  }
  BumpCadGpuCache(m_State); Refresh(); ShowPageSetupManager(layoutIndex);
}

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

bool EditorWindow::eventFilter(QObject* watched, QEvent* event) {
  PropertiesInputEvent(watched, event);
  if (event->type() == QEvent::MouseButtonPress && m_CommandSuggestions && m_CommandSuggestions->isVisible()) {
    auto* clicked = qobject_cast<QWidget*>(watched);
    const bool inSuggestions = clicked &&
        (clicked == m_CommandSuggestions || m_CommandSuggestions->isAncestorOf(clicked));
    const bool inCommand = clicked && (clicked == m_Command || m_Command->isAncestorOf(clicked));
    if (!inSuggestions && !inCommand) m_CommandSuggestions->hide();
  }
  if (DraftingInputEvent(watched, event)) return true;
  auto* keyWidget = qobject_cast<QWidget*>(watched);
  const bool suggestionPopupWidget = keyWidget && m_CommandSuggestions &&
      (keyWidget == m_CommandSuggestions || m_CommandSuggestions->isAncestorOf(keyWidget));
  if ((watched == m_Command || suggestionPopupWidget) && event->type() == QEvent::KeyPress) {
    auto* key = static_cast<QKeyEvent*>(event);
    if (key->key() == Qt::Key_Escape) {
      if (m_CommandSuggestions && m_CommandSuggestions->isVisible()) {
        m_CommandSuggestions->hide();
        m_Command->clear();
        return true;
      }
      m_State.showCreatePointsWindow = false;
      m_DrawingSavePrompt.reset();
      m_SetFileDialogPending = false;
      CancelActiveCommand(m_State, m_Log);
      m_Command->clear(); m_Viewport->InvalidateGeometry(); Refresh();
      return true;
    }
    if (key->key() == Qt::Key_Up || key->key() == Qt::Key_Down) {
      if (m_CommandSuggestions && m_CommandSuggestions->isVisible() && m_CommandSuggestionModel &&
          m_CommandSuggestionModel->rowCount() > 0) {
        int row = m_CommandSuggestions->currentIndex().row();
        if (row < 0) row = 0;
        else row = std::clamp(row + (key->key() == Qt::Key_Up ? -1 : 1), 0,
                              m_CommandSuggestionModel->rowCount() - 1);
        const QModelIndex next = m_CommandSuggestionModel->index(row, 0);
        m_CommandSuggestions->setCurrentIndex(next);
        m_CommandSuggestions->scrollTo(next);
        return true;
      }
      m_HistoryIndex = std::clamp(m_HistoryIndex + (key->key() == Qt::Key_Up ? -1 : 1), 0, static_cast<int>(m_CommandHistory.size()));
      m_Command->setText(m_HistoryIndex < m_CommandHistory.size() ? m_CommandHistory[m_HistoryIndex] : QString{});
      return true;
    }
  }
  if (event->type() == QEvent::KeyPress && m_Command && watched != m_Command &&
      !QApplication::activeModalWidget() && !QApplication::activePopupWidget()) {
    auto* widget = qobject_cast<QWidget*>(watched);
    auto* key = static_cast<QKeyEvent*>(event);
    auto* floatingDock = widget ? qobject_cast<QDockWidget*>(widget->window()) : nullptr;
    const bool editorWindow = widget && (widget->window() == this ||
        (floatingDock && findChildren<QDockWidget*>().contains(floatingDock)));
    bool editing = false;
    for (auto* focus = QApplication::focusWidget(); focus; focus = focus->parentWidget()) {
      const auto* line = qobject_cast<QLineEdit*>(focus);
      const auto* text = qobject_cast<QTextEdit*>(focus);
      const auto* plain = qobject_cast<QPlainTextEdit*>(focus);
      if ((line && !line->isReadOnly()) || (text && !text->isReadOnly()) ||
          (plain && !plain->isReadOnly()) || qobject_cast<QAbstractSpinBox*>(focus) ||
          qobject_cast<QComboBox*>(focus) || qobject_cast<QKeySequenceEdit*>(focus)) { editing = true; break; }
      if (focus->isWindow()) break;
    }
    if (editorWindow && !editing && !(key->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) &&
        !key->text().isEmpty() && key->text().front().isPrint() && key->key() != Qt::Key_Space) {
      if (m_State.activeDrawingIdx == 0) NewDrawing();
      if (m_CommandBar->isHidden()) m_CommandBar->ToggleVisible();
      if (widget->window() != this) {
        raise(); activateWindow();
        QTimer::singleShot(0, this, [this] {
          if (!QApplication::activeModalWidget() && !QApplication::activePopupWidget())
            m_Command->setFocus(Qt::OtherFocusReason);
        });
      }
      m_Command->setFocus(Qt::OtherFocusReason);
      QKeyEvent input(key->type(), key->key(), key->modifiers(), key->text(), key->isAutoRepeat(), key->count());
      QApplication::sendEvent(m_Command, &input);
      key->accept();
      return true;
    }
  }
  return QMainWindow::eventFilter(watched, event);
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

void EditorWindow::changeEvent(QEvent* event) {
  QMainWindow::changeEvent(event);
  if (event->type() == QEvent::ApplicationPaletteChange || event->type() == QEvent::StyleChange) {
    UpdateChromeIcons();
    RefreshRecentDrawings();
    RefreshRecentProjects();
    const bool dark = !qApp->property("cadLightTheme").toBool();
    const QIcon searchIcon(QtAsset(dark ? "icons/search_dark.svg" : "icons/search_light.svg"));
    if (auto* search = findChild<QLineEdit*>("recentDrawingSearch"))
      if (auto* icon = search->findChild<QAction*>("recentDrawingSearchIcon")) icon->setIcon(searchIcon);
    if (auto* search = findChild<QLineEdit*>("recentProjectSearch"))
      if (auto* icon = search->findChild<QAction*>("recentProjectSearchIcon")) icon->setIcon(searchIcon);
    for (auto* heading : findChildren<QLabel*>("propertiesSectionHeading"))
      heading->setStyleSheet(QtPropertiesSectionHeadingStyle(dark));
    for (auto* value : findChildren<QLabel*>())
      if (value->property("propertiesReadOnly").toBool())
        value->setStyleSheet(QString("color:%1; font-weight:500;").arg(dark ? "#b6c0c6" : "#46515a"));
    for (auto* badge : findChildren<QLabel*>()) {
      const QString axis = badge->property("propertiesAxisBadge").toString();
      if (axis.isEmpty()) continue;
      const QString background = axis == "X" ? (dark ? "#492d2b" : "#f6ecea")
          : axis == "Y" ? (dark ? "#294033" : "#edf5ef") : (dark ? "#29384b" : "#edf2f8");
      const QString color = axis == "X" ? (dark ? "#ff9c91" : "#8f3b35")
          : axis == "Y" ? (dark ? "#92d9a6" : "#356648") : (dark ? "#9bc2ff" : "#3b5c83");
      const QString edge = axis == "X" ? (dark ? "#68413e" : "#e1c6c3")
          : axis == "Y" ? (dark ? "#3b5b45" : "#c5d8ca") : (dark ? "#3b506a" : "#c4d0df");
      badge->setStyleSheet(QString("background:%1; color:%2; border:1px solid %3; border-radius:3px; font-weight:600;")
                               .arg(background, color, edge));
    }
  }
  if (event->type() == QEvent::WindowStateChange) {
    if (auto* grip = findChild<QSizeGrip*>("editorResizeGrip"))
      grip->setVisible(!isMaximized() && !isFullScreen());
  }
}

void EditorWindow::resizeEvent(QResizeEvent* event) {
  QMainWindow::resizeEvent(event);
  if (m_Viewport) m_Viewport->UpdateWindowResizePreviewGeometry();
  UpdateAdaptiveDocks();
  const bool compact = width() < 1120;
  if (auto* columns = findChild<QBoxLayout*>("startContentColumns")) {
    const auto direction = compact ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight;
    if (columns->direction() != direction) columns->setDirection(direction);
  }
  if (auto* sidePanel = findChild<QWidget*>("startRightColumn")) {
    const int maximum = compact ? QWIDGETSIZE_MAX : 460;
    const int minimum = compact ? 0 : 340;
    if (sidePanel->maximumWidth() != maximum) sidePanel->setMaximumWidth(maximum);
    if (sidePanel->minimumWidth() != minimum) sidePanel->setMinimumWidth(minimum);
  }
}

void EditorWindow::BeginInteractiveResize() {
  if (m_Viewport) m_Viewport->BeginWindowResizePreview();
}

void EditorWindow::EndInteractiveResize() {
  if (m_Viewport) m_Viewport->EndWindowResizePreview();
}

bool EditorWindow::RefuseDrawingChangeDuringBlockEdit(const QString& title) {
  if (!m_State.blockEditActive) return false;
  QMessageBox::warning(this, title, "Run BCLOSE to close the block editor first.");
  return true;
}

bool EditorWindow::SwitchDrawing(int index) {
  if (index < 0 || index >= static_cast<int>(m_State.drawingTabs.size())) return false;
  if (index == m_State.activeDrawingIdx) return true;
  if (m_State.blockEditActive) {
    {
      const QSignalBlocker blocker(m_Tabs);
      m_Tabs->setCurrentIndex(m_State.activeDrawingIdx);
    }
    RefuseDrawingChangeDuringBlockEdit("Switch drawing");
    return false;
  }
  ++m_DocumentGeneration;
  CancelActiveCommand(m_State, m_Log);
  RefreshProjects();
  SaveDocumentToSnapshot(m_State, m_State.activeDrawingIdx);
  RestoreDocumentFromSnapshot(m_State, index);
  m_State.activeDrawingIdx = index;
  m_State.prevDrawingIdx = index;
  RefreshProjects();
  m_Viewport->InvalidateGeometry();
  Refresh();
  return true;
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
  RestoreDocumentFromSnapshot(m_State, index);
  m_State.activeDrawingIdx = index;
  m_State.prevDrawingIdx = index;
  LoadBundledBlockLibrary(m_State, m_Log);
  if (!templatePath.isEmpty()) {
    const QByteArray pathUtf8 = templatePath.toUtf8();
    // REQ-450: the cursor and snap aperture are app-wide preferences; the template's copy must not win.
    const float crosshairR = m_State.viewportCrosshairR, crosshairG = m_State.viewportCrosshairG,
                crosshairB = m_State.viewportCrosshairB;
    const float pickHalfX = m_State.viewportCrosshairPickHalfPxX, pickHalfY = m_State.viewportCrosshairPickHalfPxY;
    const float snapAperture = m_State.objectSnapAperturePx;
    const bool loaded = LoadGoSurveyTemplateFile(m_State, pathUtf8.constData(), m_Log);
    m_State.objectSnapAperturePx = snapAperture;
    m_State.viewportCrosshairR = crosshairR; m_State.viewportCrosshairG = crosshairG;
    m_State.viewportCrosshairB = crosshairB;
    m_State.viewportCrosshairPickHalfPxX = pickHalfX; m_State.viewportCrosshairPickHalfPxY = pickHalfY;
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

bool EditorWindow::WarnIfDrawingSaveRefused(const QString& title) {
  const char* refusal = DrawingSaveRefusal(m_State);
  if (!refusal) return false;
  m_Log.push_back(refusal);
  QMessageBox::warning(this, title, QString::fromUtf8(refusal));
  return true;
}

void EditorWindow::SubmitDrawingSavePrompt(const QString& input) {
  auto& prompt = *m_DrawingSavePrompt;
  if (m_State.activeDrawingIdx <= 0 ||
      m_State.drawingTabs[m_State.activeDrawingIdx].uid != prompt.drawingUid) {
    m_DrawingSavePrompt.reset();
    m_Log.push_back("Save canceled because the active drawing changed.");
    return;
  }
  if (input == "~" && prompt.step != DrawingSavePrompt::Step::Replace) {
    const auto destination = std::move(prompt);
    m_DrawingSavePrompt.reset();
    SaveDrawing(destination.mode, false, &destination);
    return;
  }
  if (prompt.step == DrawingSavePrompt::Step::Format) {
    if (input.compare("DXF", Qt::CaseInsensitive) == 0) {
      prompt.dxf = true;
    } else if (!input.isEmpty()) {
      size_t count = 0;
      const auto* formats = DwgExportFormatRows(&count);
      const auto* format = std::find_if(formats, formats + count, [&](const auto& row) {
        const QString name = QString::fromUtf8(row.displayName);
        return row.selectable && (input.compare(name, Qt::CaseInsensitive) == 0 ||
            input.compare(name.section(' ', -1), Qt::CaseInsensitive) == 0 ||
            input.compare(QString::fromUtf8(row.acTag), Qt::CaseInsensitive) == 0);
      });
      if (format == formats + count) {
        m_Log.push_back("Enter a supported format [2018/2013/2010/2004/2000/DXF], or ~ for the dialog.");
        return;
      }
      prompt.version = format->version;
      prompt.dxf = false;
    }
    prompt.step = DrawingSavePrompt::Step::Filename;
    m_Log.push_back("Enter drawing filename, or ~ for the dialog:");
    return;
  }
  if (prompt.step == DrawingSavePrompt::Step::Filename) {
    QString path = input;
    if (path.size() >= 2 && path.startsWith('"') && path.endsWith('"'))
      path = path.mid(1, path.size() - 2);
    if (path.isEmpty()) {
      m_Log.push_back("Enter drawing filename, or ~ for the dialog:");
      return;
    }
    const QString extension = prompt.dxf ? ".dxf" : ".dwg";
    if (QFileInfo(path).suffix().isEmpty()) path += extension;
    if (!path.endsWith(extension, Qt::CaseInsensitive)) {
      m_Log.push_back(prompt.dxf ? "Choose a destination with the .dxf extension." :
                                  "Choose a destination with the .dwg extension.");
      return;
    }
    prompt.path = QFileInfo(path).absoluteFilePath();
    if (QFileInfo::exists(prompt.path)) {
      prompt.step = DrawingSavePrompt::Step::Replace;
      m_Log.push_back("Drawing already exists. Replace it? [Yes/No] <No>:");
      return;
    }
  } else if (input.compare("Yes", Qt::CaseInsensitive) != 0 &&
             input.compare("Y", Qt::CaseInsensitive) != 0) {
    if (!input.isEmpty() && input.compare("No", Qt::CaseInsensitive) != 0 &&
        input.compare("N", Qt::CaseInsensitive) != 0) {
      m_Log.push_back("Replace the existing drawing? [Yes/No] <No>:");
      return;
    }
    m_DrawingSavePrompt.reset();
    m_Log.push_back("Save canceled.");
    return;
  }
  const auto destination = std::move(prompt);
  m_DrawingSavePrompt.reset();
  SaveDrawing(destination.mode, false, &destination);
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
  const auto exportVersion = std::exchange(m_State.dwgExportVersion, version);
  const bool saved = SaveDrawingDocument(m_State, path.toUtf8().constData(), m_Log);
  m_State.dwgExportVersion = exportVersion;
  if (!saved) {
    QMessageBox::warning(this, "Save drawing", "The drawing could not be saved. See the command log."); Refresh(); return false;
  }
  if (saveCopy) {
    Refresh();
    return true;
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

bool EditorWindow::ConfirmSave() {
  if (m_State.activeDrawingIdx == 0 || m_State.cadGpuRevision == m_State.activeDocSavedRevision) return true;
  const auto answer = QMessageBox::question(this, "Unsaved drawing",
      "Save changes to " + QString::fromUtf8(m_State.drawingTabs[m_State.activeDrawingIdx].name.c_str()) + "?",
      QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
  if (answer == QMessageBox::Cancel) return false;
  return answer != QMessageBox::Save || SaveDrawing();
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

// Icon for a Toolspace row (REQ-142). CadCommandIcon recolours its strokes for the current palette, so each
// icon is cached per theme; otherwise a tree with hundreds of layers would recolour every icon on every refresh.
QIcon ToolspaceIcon(const QString& file) {
  static QHash<QString, QIcon> cache;
  const QString key = file + (qApp->palette().color(QPalette::Window).lightness() > 128 ? QStringLiteral("|light") : QStringLiteral("|dark"));
  const auto found = cache.constFind(key);
  if (found != cache.constEnd()) return found.value();
  const QIcon icon = CadCommandIcon(file);
  cache.insert(key, icon);
  return icon;
}

// A tracked file's icon follows its kind: PDFs, drawings, point clouds, and anything else as a plain file.
QIcon TrackedItemIcon(const QString& path) {
  const QString suffix = QFileInfo(path).suffix().toLower();
  if (suffix == "pdf") return ToolspaceIcon("PDF.png");
  if (suffix == "dwg") return ToolspaceIcon("Active_File.png");
  if (suffix == "e57" || suffix == "las" || suffix == "laz" || suffix == "pts" || suffix == "ptx") return ToolspaceIcon("point_cloud.png");
  return ToolspaceIcon("file.png");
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
  // Button state is cheap, so it is set before the key check that skips rebuilding the trees.
  m_ToolspaceProjectHealth->setEnabled(activeProject != 0);
  m_ToolspaceRefresh->setEnabled(activeProject != 0 && !ActiveDrawingReadOnly());
  m_ToolspaceAddPdf->setEnabled(activeProject != 0 && !ActiveDrawingReadOnly());
  QStringList key;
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

  RebuildToolspaceTree(m_ToolspaceProject, [this] {
    if (m_State.openProjects.empty()) {
      (new QTreeWidgetItem(m_ToolspaceProject, {"No project is open"}))->setIcon(0, ToolspaceIcon("info.png"));
    } else {
      auto* projects = new QTreeWidgetItem(m_ToolspaceProject, {"Projects"});
      projects->setIcon(0, ToolspaceIcon("c3d_workfolder.png"));
      projects->setData(0, Qt::UserRole + 1, "projectsFolder");
      for (const auto& session : m_State.openProjects) {
        auto* project = new QTreeWidgetItem(projects, {QString::fromUtf8(session.project.name.c_str()) +
            (session.readOnly ? " (read-only)" : "")});
        project->setIcon(0, ToolspaceIcon("project.png"));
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
              node->setIcon(0, ToolspaceIcon("c3d_setfolder.png"));
              node->setData(0, Qt::UserRole + 1, linked ? "linkedFolder" : "projectFolder");
              folders.insert(folder, node);
            }
            parent = folders.value(folder);
          }
          const QString label = linked ? QFileInfo(path).fileName() + " (link)" : (folder.isEmpty() ? path : path.section('/', 1));
          auto* row = new QTreeWidgetItem(parent, {label});
          row->setToolTip(0, linked ? path + "\nLinked file: does not travel with the project" : path);
          row->setIcon(0, TrackedItemIcon(path));
          row->setData(0, Qt::UserRole + 1, "trackedItem");
          row->setData(0, Qt::UserRole + 5, linked ? path : QString::fromStdWString(session.project.Folder().wstring()) + "/" + path);
          row->setData(0, Qt::UserRole + 6, linked);
        }
      }
      projects->setExpanded(true);
    }
    auto* drawings = new QTreeWidgetItem(m_ToolspaceProject, {"Drawings"});
    drawings->setIcon(0, ToolspaceIcon("c3d_setfolder.png"));
    drawings->setData(0, Qt::UserRole + 1, "drawingsFolder");
    for (int i = 1; i < static_cast<int>(m_State.drawingTabs.size()); ++i) {
      if (m_State.drawingTabs[static_cast<size_t>(i)].projectUid == 0) continue;  // project drawings only (REQ-142)
      auto* drawing = new QTreeWidgetItem(drawings, {QString::fromUtf8(m_State.drawingTabs[i].name.c_str())});
      drawing->setData(0, Qt::UserRole, i);
      drawing->setData(0, Qt::UserRole + 1, "projectDrawing");
      drawing->setIcon(0, ToolspaceIcon("Active_File.png"));
    }
    drawings->setExpanded(true);
  });

  RebuildToolspaceTree(m_Toolspace, [this, drawingOpen] {
    if (!drawingOpen) { (new QTreeWidgetItem(m_Toolspace, {"No drawing is open"}))->setIcon(0, ToolspaceIcon("info.png")); return; }
    // REQ-142: Prospector is rooted at the active drawing's name; its collections sit under that root.
    auto* root = new QTreeWidgetItem(m_Toolspace, {QString::fromStdString(ToolspaceActiveDrawingName(m_State))});
    root->setIcon(0, ToolspaceIcon("Active_File.png"));
    root->setData(0, Qt::UserRole + 1, "drawingRoot");
    root->setExpanded(true);
    auto* points = new QTreeWidgetItem(root, {"Survey points (" + QString::number(m_State.drawing.surveyPoints.size()) + ")"});
    points->setIcon(0, ToolspaceIcon("Point.png"));
    points->setData(0, Qt::UserRole + 1, "points");
    auto* pointGroups = new QTreeWidgetItem(root, {"Point Groups"});
    pointGroups->setIcon(0, ToolspaceIcon("Group.png"));
    pointGroups->setData(0, Qt::UserRole + 1, "pointGroupsFolder");
    for (const auto& group : m_State.drawing.pointGroups) {
      auto* entry = new QTreeWidgetItem(pointGroups, {QString::fromUtf8(group.name.c_str())});
      entry->setIcon(0, ToolspaceIcon("Group.png"));
      entry->setData(0, Qt::UserRole + 1, "pointGroup");
    }
    auto* surfaces = new QTreeWidgetItem(root, {"Surfaces"});
    surfaces->setIcon(0, ToolspaceIcon("c3d_surfaces.png"));
    surfaces->setData(0, Qt::UserRole + 1, "surfacesFolder");
    for (int i = 0; i < static_cast<int>(m_State.drawing.cadSurfaces.size()); ++i) {
      auto* surface = new QTreeWidgetItem(surfaces, {QString::fromUtf8(m_State.drawing.cadSurfaces[static_cast<size_t>(i)].name.c_str())});
      surface->setIcon(0, ToolspaceIcon("c3d_surfaces.png"));
      surface->setData(0, Qt::UserRole + 1, "surface");  // Qt::UserRole itself is the drawing-tab index
      surface->setData(0, Qt::UserRole + 2, i);
      // Civil 3D's surface branch: Masks, Watersheds and a Definition node listing what builds it.
      // These are informational nodes; their data lives in the surface's properties.
      const CadSurface& source = m_State.drawing.cadSurfaces[static_cast<size_t>(i)];
      const auto folder = [&](QTreeWidgetItem* parent, const QString& label) {
        auto* node = new QTreeWidgetItem(parent, {label});
        node->setIcon(0, ToolspaceIcon("c3d_surfaces.png"));
        node->setData(0, Qt::UserRole + 1, "surfaceDefinitionNode");
        node->setData(0, Qt::UserRole + 2, i);
        return node;
      };
      folder(surface, "Masks");
      folder(surface, "Watersheds");
      auto* definition = folder(surface, "Definition");
      folder(definition, "Boundaries");
      folder(definition, "Breaklines");
      folder(definition, "Contours");
      folder(definition, "DEM Files");
      folder(definition, "Drawing Objects");
      folder(definition, "Edits");
      folder(definition, "Point Files");
      auto* definitionGroups = folder(definition, "Point Groups");
      for (const std::string& groupName : source.sourcePointGroups) folder(definitionGroups, QString::fromUtf8(groupName.c_str()));
      folder(definition, "Point Survey Queries");
      folder(definition, "Figure Survey Queries");
    }
    auto* blocks = new QTreeWidgetItem(root, {"Blocks"});
    blocks->setIcon(0, ToolspaceIcon("block.png"));
    blocks->setData(0, Qt::UserRole + 1, "blocksFolder");
    for (const auto& block : m_State.drawing.blockDefs) {
      auto* entry = new QTreeWidgetItem(blocks, {QString::fromUtf8(block.name.c_str())});
      entry->setIcon(0, ToolspaceIcon("Block_Base.png"));
      entry->setData(0, Qt::UserRole + 1, "block");
      entry->setData(0, Qt::UserRole + 3, QString::fromUtf8(block.name.c_str()));
    }
    // Feature lines are named when they have a name, otherwise numbered (same rule as TOOLSPACE LIST).
    auto* featureLines = new QTreeWidgetItem(root, {"Feature Lines"});
    featureLines->setIcon(0, ToolspaceIcon("c3d_featureline.png"));
    featureLines->setData(0, Qt::UserRole + 1, "featureLinesFolder");
    for (size_t i = 0; i < ToolspaceFeatureLineCount(m_State); ++i) {
      const QString name = i < m_State.drawing.featureLineInfo.size() && !m_State.drawing.featureLineInfo[i].name.empty()
          ? QString::fromStdString(m_State.drawing.featureLineInfo[i].name) : "Feature Line " + QString::number(i + 1);
      auto* entry = new QTreeWidgetItem(featureLines, {name});
      entry->setIcon(0, ToolspaceIcon("c3d_featureline.png"));
      entry->setData(0, Qt::UserRole + 1, "featureLine");
      entry->setData(0, Qt::UserRole + 2, static_cast<int>(i));
    }
    // Alignments (REQ-480.4): listed only when the drawing has at least one.
    if (!m_State.drawing.alignments.empty()) {
      auto* alignments = new QTreeWidgetItem(root, {"Alignments"});
      alignments->setIcon(0, ToolspaceIcon("c3d_featureline.png"));
      alignments->setData(0, Qt::UserRole + 1, "alignmentsFolder");
      for (size_t i = 0; i < m_State.drawing.alignments.size(); ++i) {
        auto* entry = new QTreeWidgetItem(alignments, {QString::fromStdString(m_State.drawing.alignments[i].name)});
        entry->setIcon(0, ToolspaceIcon("c3d_featureline.png"));
        entry->setData(0, Qt::UserRole + 1, "alignment");
        entry->setData(0, Qt::UserRole + 2, static_cast<int>(i));
      }
    }
  });

  // Drawing-level style tables only (REQ-142). App-wide preferences stay in View → Settings.
  RebuildToolspaceTree(m_ToolspaceSettings, [this, drawingOpen] {
    if (!drawingOpen) { (new QTreeWidgetItem(m_ToolspaceSettings, {"No drawing is open"}))->setIcon(0, ToolspaceIcon("info.png")); return; }
    // Civil 3D's Settings tab: General / Point / Surface collections, each with its own folders.
    const auto settingsFolder = [](QTreeWidgetItem* parent, const QString& label, const char* role = "settingsFolder") {
      auto* node = new QTreeWidgetItem(parent, {label});
      node->setIcon(0, ToolspaceIcon("c3d_workfolder.png"));
      node->setData(0, Qt::UserRole + 1, role);
      return node;
    };
    auto* general = new QTreeWidgetItem(m_ToolspaceSettings, {"General"});
    general->setIcon(0, ToolspaceIcon("settings.png"));
    general->setData(0, Qt::UserRole + 1, "generalFolder");
    auto* multipurpose = settingsFolder(general, "Multipurpose Styles");
    settingsFolder(general, "Label Styles");
    settingsFolder(general, "Commands");
    auto* textStyles = new QTreeWidgetItem(multipurpose, {"Text Styles"});
    textStyles->setIcon(0, ToolspaceIcon("Text_Style.png"));
    textStyles->setData(0, Qt::UserRole + 1, "textStylesFolder");
    for (const auto& textStyle : m_State.drawing.textStyles) {
      auto* entry = new QTreeWidgetItem(textStyles, {QString::fromUtf8(textStyle.name.c_str())});
      entry->setIcon(0, ToolspaceIcon("text.png"));
      entry->setData(0, Qt::UserRole + 1, "textStyle");
      entry->setData(0, Qt::UserRole + 3, QString::fromUtf8(textStyle.name.c_str()));
    }
    auto* layers = new QTreeWidgetItem(multipurpose, {"Layers"});
    layers->setIcon(0, ToolspaceIcon("layers.png"));
    layers->setData(0, Qt::UserRole + 1, "layersFolder");
    for (const auto& row : m_State.drawing.drawingLayerTable) {
      auto* entry = new QTreeWidgetItem(layers, {QString::fromUtf8(row.name.c_str())});
      entry->setIcon(0, ToolspaceIcon("Layer_Properties.png"));
      entry->setData(0, Qt::UserRole + 1, "layer");
      entry->setData(0, Qt::UserRole + 3, QString::fromUtf8(row.name.c_str()));
    }
    auto* dimensionStyles = new QTreeWidgetItem(multipurpose, {"Dimension Styles"});
    dimensionStyles->setIcon(0, ToolspaceIcon("Dim_Style.png"));
    dimensionStyles->setData(0, Qt::UserRole + 1, "dimensionFolder");
    for (const auto& dimensionStyle : m_State.drawing.dimensionStyles) {
      QString label = QString::fromUtf8(dimensionStyle.name.c_str());
      if (dimensionStyle.name == m_State.drawing.activeDimensionStyle.name)
        label += QStringLiteral(" (current)");
      auto* entry = new QTreeWidgetItem(dimensionStyles, {label});
      entry->setIcon(0, ToolspaceIcon("dimstyle.png"));
      entry->setData(0, Qt::UserRole + 1, "dimensionStyle");
      entry->setData(0, Qt::UserRole + 3, QString::fromUtf8(dimensionStyle.name.c_str()));
    }
    auto* multileaderStyles = new QTreeWidgetItem(multipurpose, {"Multileader Styles"});
    multileaderStyles->setIcon(0, ToolspaceIcon("Multileader.png"));
    multileaderStyles->setData(0, Qt::UserRole + 1, "multileaderStylesFolder");
    for (const auto& mleaderStyle : m_State.drawing.multileaderStyles) {
      QString label = QString::fromUtf8(mleaderStyle.name.c_str());
      if (mleaderStyle.name == m_State.drawing.activeMultileaderStyle.name)
        label += QStringLiteral(" (current)");
      auto* entry = new QTreeWidgetItem(multileaderStyles, {label});
      entry->setIcon(0, ToolspaceIcon("Multileader.png"));
      entry->setData(0, Qt::UserRole + 1, "multileaderStyle");
      entry->setData(0, Qt::UserRole + 3, QString::fromUtf8(mleaderStyle.name.c_str()));
    }
    multipurpose->setExpanded(true);
    general->setExpanded(true);
    auto* point = new QTreeWidgetItem(m_ToolspaceSettings, {"Point"});
    point->setIcon(0, ToolspaceIcon("Single_Point.png"));
    point->setData(0, Qt::UserRole + 1, "pointSettingsFolder");
    settingsFolder(point, "User-Defined Property Classifications");
    auto* pointStyleFolder = settingsFolder(point, "Point Styles");
    for (const auto& pointStyle : m_State.drawing.surveyPointStyles) {
      auto* entry = new QTreeWidgetItem(pointStyleFolder, {QString::fromUtf8(pointStyle.name.c_str())});
      entry->setIcon(0, ToolspaceIcon("Single_Point.png"));
      entry->setData(0, Qt::UserRole + 1, "pointStyle");
    }
    auto* pointLabelFolder = settingsFolder(point, "Label Styles");
    for (const auto& labelStyle : m_State.drawing.surveyPointLabelStyles) {
      auto* entry = new QTreeWidgetItem(pointLabelFolder, {QString::fromUtf8(labelStyle.name.c_str())});
      entry->setIcon(0, ToolspaceIcon("text.png"));
      entry->setData(0, Qt::UserRole + 1, "pointLabelStyle");
    }
    settingsFolder(point, "Point File Formats");
    settingsFolder(point, "Description Key Sets");
    settingsFolder(point, "External Data References");
    auto* pointTableStyles = settingsFolder(point, "Table Styles", "tableStylesFolder");
    for (const auto& tableStyle : m_State.drawing.tableStyles) {
      if (!tableStyle.point) continue;
      auto* entry = new QTreeWidgetItem(pointTableStyles, {QString::fromUtf8(tableStyle.name.c_str())});
      entry->setIcon(0, ToolspaceIcon("Table.png"));
      entry->setData(0, Qt::UserRole + 1, "tableStyle");
      entry->setData(0, Qt::UserRole + 3, QString::fromUtf8(tableStyle.name.c_str()));
    }
    settingsFolder(point, "Commands");
    point->setExpanded(true);
    auto* surface = new QTreeWidgetItem(m_ToolspaceSettings, {"Surface"});
    surface->setIcon(0, ToolspaceIcon("c3d_surfaces.png"));
    surface->setData(0, Qt::UserRole + 1, "surfaceSettingsFolder");
    auto* surfaceStyles = settingsFolder(surface, "Surface Styles", "stylesFolder");
    for (const auto& surfaceStyle : m_State.drawing.surfaceStyles) {
      auto* entry = new QTreeWidgetItem(surfaceStyles, {QString::fromUtf8(surfaceStyle.name.c_str())});
      entry->setIcon(0, ToolspaceIcon("Tint.png"));
      entry->setData(0, Qt::UserRole + 1, "style");
      entry->setData(0, Qt::UserRole + 3, QString::fromUtf8(surfaceStyle.name.c_str()));
    }
    settingsFolder(surface, "Label Styles");
    settingsFolder(surface, "Table Styles");
    settingsFolder(surface, "Commands");
    surface->setExpanded(true);
  });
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
  for (auto* button : findChildren<QToolButton*>())
    if (button->objectName().startsWith("quick_")) button->setVisible(drawingActive);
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
  m_CommandBar->SetHint(commandHint);
  RefreshDraftingInput(commandHint);
  if (m_WindowTitle) {
    const auto title = m_DevelopmentBranchLabel.isEmpty()
        ? QString("GoSurvey") : QString("GoSurvey — ") + m_DevelopmentBranchLabel;
    m_WindowTitle->setText(title); setWindowTitle(title);
  }
  RefreshProperties();
  RefreshLayers();
  RefreshToolspace();
  RefreshRibbon();
  m_Viewport->RefreshCommandCursor();
  m_Viewport->update();
  m_Refreshing = false;
  ServiceUiRequests();
  if (m_State.mtextRichEditorOpen && !m_TextDialogOpen) ShowTextEditor();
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
      if (item->widget()) item->widget()->deleteLater();
      delete item;
    }
    delete old;
  }
  auto* rows = new QVBoxLayout(m_RecentTiles);
  rows->setContentsMargins(0, 0, 0, 0);
  rows->setSpacing(3);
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
  const size_t visibleEntries = (m_RecentShowAll || !query.isEmpty()) ? entries.size() : std::min<size_t>(5, entries.size());
  if (auto* seeAll = findChild<QToolButton*>("recentSeeAll"))
    seeAll->setVisible(!entries.empty());
  if (auto* scroll = findChild<QScrollArea*>("recentDrawingsScroll")) {
    const bool hasVisibleRecentDrawings = visibleEntries > 0;
    scroll->setMinimumHeight(hasVisibleRecentDrawings ? 200 : 54);
    scroll->setMaximumHeight(hasVisibleRecentDrawings ? QWIDGETSIZE_MAX : 80);
    if (auto* panel = findChild<QWidget*>("startRecentDrawingsPanel"); panel && panel->layout())
      panel->layout()->setAlignment(scroll, hasVisibleRecentDrawings ? Qt::Alignment{} : Qt::AlignTop);
    if (auto* columnHeaders = findChild<QWidget*>("recentDrawingColumnHeaders"))
      columnHeaders->setVisible(hasVisibleRecentDrawings);
  }
  const auto recentDrawingStore = std::make_shared<const std::filesystem::path>(dir / "gosurvey-recent.json");
  const bool dark = qApp->palette().color(QPalette::Window).lightness() < 128;
  const QString cardBg = dark ? "#242a2f" : "#ffffff";
  const QString cardEdge = dark ? "#3c444a" : "#c5c8cb";
  const QString cardHover = dark ? "#30373c" : "#f0f1f2";
  size_t index = 0;
  for (const auto& entry : entries) {
    if (index >= visibleEntries) break;
    const QString name = QString::fromUtf8(entry.name.c_str());
    const QString path = QString::fromUtf8(entry.path.c_str());
    const auto opened = QDateTime::fromSecsSinceEpoch(entry.lastOpenedUnix);
    const QString lastOpened = opened.toString("d MMM yyyy\nHH:mm");
    const QString projectTag = DrawingProjectTag(path);
    const QString folder = QDir::toNativeSeparators(QFileInfo(path).absolutePath());
    const auto thumbPath = dir / "thumbnails" / std::filesystem::path(QString::fromUtf8(entry.thumb.c_str()).toStdWString());
    const QImage savedThumbnail(QString::fromStdWString(thumbPath.wstring()));
    QPixmap thumbnail;
    if (HasVisibleDrawingPreview(savedThumbnail)) {
      thumbnail = QPixmap::fromImage(savedThumbnail);
    } else {
      thumbnail = QPixmap(320, 144);
      thumbnail.fill(QColor(dark ? "#171b1e" : "#303234"));
      QPainter painter(&thumbnail);
      painter.setRenderHint(QPainter::Antialiasing);
      painter.setPen(QColor(dark ? QtAccentFor(true).strong : "#c8cbce"));
      painter.setFont(QFont("Segoe UI", 24, QFont::DemiBold));
      painter.drawText(thumbnail.rect(), Qt::AlignCenter, "DWG");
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
      tile->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
      tile->setText(name + "\n" + opened.toString("d MMM yyyy"));
      tile->setIcon(QIcon(thumbnail));
      tile->setIconSize(QSize(132, 52));
      tile->setFixedSize(150, 104);
      tile->setStyleSheet(QString("QToolButton#recentDrawingTile { border:1px solid %1; border-radius:7px; background:%2; padding:7px; } QToolButton#recentDrawingTile:hover { border-color:%4; background:%3; }")
                              .arg(cardEdge, cardBg, cardHover, QtAccentFor(dark).strong));
      tile->setContextMenuPolicy(Qt::CustomContextMenu);
      connect(tile, &QWidget::customContextMenuRequested, this, [tile, showDrawingMenu](const QPoint& pos) {
        showDrawingMenu(tile, tile->mapToGlobal(pos));
      });
      connect(tile, &QToolButton::clicked, this, openRecentDrawing);
      rows->addWidget(tile);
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
    title->setStyleSheet(QString("font-size:13px; font-weight:650; color:%1; border:0;").arg(dark ? "#f1f8fc" : "#202b36"));
    title->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto* fileName = new QLabel(QFileInfo(path).fileName(), identity);
    fileName->setStyleSheet(QString("font-size:11px; color:%1; border:0;").arg(dark ? "#9db5c5" : "#6b7884"));
    fileName->setAttribute(Qt::WA_TransparentForMouseEvents);
    identityLayout->addWidget(title);
    identityLayout->addWidget(fileName);
    row->addWidget(identity, 2);
    auto* preview = new QLabel(tile);
    preview->setFixedSize(92, 36);
    preview->setPixmap(thumbnail.scaled(preview->size(), Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation));
    preview->setAlignment(Qt::AlignCenter);
    preview->setStyleSheet(QString("background:%1; border:1px solid %2; border-radius:5px;").arg(dark ? "#171b1e" : "#edf1f4", cardEdge));
    preview->setAttribute(Qt::WA_TransparentForMouseEvents);
    row->addWidget(preview, 1);
    auto* modified = new QLabel(lastOpened, tile);
    modified->setStyleSheet(QString("font-size:11px; line-height:1.3; color:%1; border:0;").arg(dark ? "#d1e0e9" : "#45525e"));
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
    folderText->setStyleSheet(QString("font-size:11px; color:%1; border:0;").arg(dark ? "#d1e0e9" : "#45525e"));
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
    rows->addWidget(tile);
    ++index;
  }
  if (!index) {
    auto* empty = new QLabel(!query.isEmpty()
        ? "No drawings match this search. Clear the search to see recent drawings."
        : "No recent drawings yet. Choose Open drawing above to get started.", m_RecentTiles);
    empty->setObjectName("recentDrawingEmptyState");
    empty->setWordWrap(true);
    empty->setStyleSheet(QString("color:%1; background:%2; border:1px solid %3; border-radius:7px; padding:6px; font-size:13px;")
        .arg(dark ? "#c0cbd2" : "#4e5963", cardBg, cardEdge));
    rows->addWidget(empty);
  } else {
    rows->addStretch(1);
  }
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
        ? QtApplyAccent("QToolButton { text-align:left; padding:3px 8px; border:0; border-bottom:1px solid #3c444a; border-radius:0; background:transparent; } QToolButton:hover { background:#30373c; }", true)
        : "QToolButton { text-align:left; padding:3px 8px; border:1px solid #c5c8cb; border-radius:6px; background:#ffffff; } QToolButton:hover { border-color:#92979c; background:#f0f1f2; }");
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

// REQ-487: display the active layout's effective settings without entering the mutable setup manager.
void EditorWindow::ShowActiveLayoutDetails() {
  const int layoutIndex = m_State.activeSpaceIndex;
  if (InFloatingModelSpace(m_State) || layoutIndex < 0 ||
      static_cast<size_t>(layoutIndex) >= m_State.drawing.paperLayouts.size())
    return;

  const PaperLayout& layout = m_State.drawing.paperLayouts[static_cast<size_t>(layoutIndex)];
  const PageSetup setup = PageSetupFromLayout(layout, layout.pageSetupName);
  const QString paperName = setup.presetIdx >= 0 && setup.presetIdx < kPaperSizePresetCount
      ? QString::fromUtf8(kPaperSizePresets[setup.presetIdx].name) : QStringLiteral("Custom");
  const QString pageSetupName = setup.name.empty()
      ? QStringLiteral("No named Page Setup (layout settings)") : QString::fromUtf8(setup.name.c_str());
  const QString paperSize = QStringLiteral("%1 — %2 × %3 in")
      .arg(paperName).arg(layout.sheetWidthIn(), 0, 'f', 2).arg(layout.sheetHeightIn(), 0, 'f', 2);
  const QString plotArea = setup.plotArea == 0 ? QStringLiteral("Layout")
      : QStringLiteral("Unknown (%1)").arg(setup.plotArea);
  const QString plotScale = setup.fitToPaper ? QStringLiteral("Fit to paper")
      : QStringLiteral("1 : %1").arg(setup.scaleModelPerPaperIn, 0, 'g', 6);
  const QString placement = QStringLiteral("Center: %1; offsets: X %2 in, Y %3 in")
      .arg(setup.centerPlot ? QStringLiteral("Yes") : QStringLiteral("No"))
      .arg(setup.offsetXIn, 0, 'f', 3).arg(setup.offsetYIn, 0, 'f', 3);
  const QString plotStyle = setup.plotStyleTablePath.empty()
      ? QStringLiteral("No plot style table") : QString::fromUtf8(setup.plotStyleTablePath.c_str());

  QDialog dialog(this);
  dialog.setObjectName("activeLayoutDetailsDialog");
  dialog.setWindowTitle("View Details — " + QString::fromUtf8(layout.name.c_str()));
  auto* form = new QFormLayout(&dialog);
  auto addValue = [&](const char* objectName, const QString& title, const QString& value) {
    auto* label = new QLabel(value, &dialog);
    label->setObjectName(QString::fromLatin1(objectName));
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    form->addRow(title, label);
  };
  addValue("layoutDetailsPageSetup", QStringLiteral("Page Setup"), pageSetupName);
  addValue("layoutDetailsDevice", QStringLiteral("Output device"), QStringLiteral("GoSurvey PDF (vector)"));
  addValue("layoutDetailsPaper", QStringLiteral("Paper size"), paperSize);
  addValue("layoutDetailsOrientation", QStringLiteral("Orientation"),
           setup.landscape ? QStringLiteral("Landscape") : QStringLiteral("Portrait"));
  addValue("layoutDetailsPlotArea", QStringLiteral("Plot area"), plotArea);
  addValue("layoutDetailsScale", QStringLiteral("Scale"), plotScale);
  addValue("layoutDetailsPlacement", QStringLiteral("Placement"), placement);
  addValue("layoutDetailsPlotStyle", QStringLiteral("Plot style table"), plotStyle);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
  form->addRow(buttons);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::accept);
  dialog.exec();
}

bool EditorWindow::CommitPdfCoordinate(const pdfview::CoordCandidate& c) {
  if (!CreatePdfCoordinate(c)) return false;
  FinishPdfCoordinates();
  return true;
}

// Accept all: every candidate is created first and the view is framed and redrawn once at the end, so a long list
// does not flash the drawing once per point. Stops at the first candidate that could not be created.
std::size_t EditorWindow::CommitPdfCoordinates(const std::vector<pdfview::CoordCandidate>& candidates) {
  std::size_t created = 0;
  for (const auto& candidate : candidates) {
    if (!CreatePdfCoordinate(candidate)) break;
    ++created;
  }
  if (created) FinishPdfCoordinates();
  return created;
}

void EditorWindow::FinishPdfCoordinates() {
  StartZoomExtentsCommand(m_State, m_Log);
  m_State.requestMainWindowFocus = true;
  Refresh();
  raise(); activateWindow();
}

bool EditorWindow::CreatePdfCoordinate(const pdfview::CoordCandidate& c) {
  if (m_State.activeDrawingIdx <= 0 || m_State.activeDrawingIdx >= static_cast<int>(m_State.drawingTabs.size())) {
    QMessageBox::information(this, "Extract Coordinates", "Open a drawing before accepting extracted coordinates.");
    return false;
  }
  if (ActiveDrawingReadOnly()) {
    QMessageBox::information(this, "Read-only drawing", "Extracted coordinates cannot change a read-only drawing.");
    return false;
  }
  if (c.IsSurveyPoint()) {
    int id = c.pointNumber.value_or(1);
    if (!c.pointNumber.has_value()) while (std::any_of(m_State.drawing.surveyPoints.begin(), m_State.drawing.surveyPoints.end(),
        [id](const SurveyPoint& p) { return p.id == id; })) ++id;
    SurveyPoint point{};
    point.id = id; point.easting = c.easting; point.northing = c.northing;
    point.elevation = c.elevation.value_or(0.0); point.description = c.description; point.rawDescription = c.description;
    if (std::any_of(m_State.drawing.surveyPoints.begin(), m_State.drawing.surveyPoints.end(), [id](const SurveyPoint& p) { return p.id == id; })) {
      QMessageBox box(QMessageBox::Warning, "Point number already exists",
                      QString("Point %1 already exists. Choose how to resolve the conflict.").arg(id), QMessageBox::NoButton, this);
      auto* overwrite = box.addButton("Overwrite", QMessageBox::AcceptRole);
      auto* offset = box.addButton("Offset", QMessageBox::ActionRole);
      box.addButton(QMessageBox::Cancel);
      box.exec();
      if (box.clickedButton() != overwrite && box.clickedButton() != offset) return false;
      int offsetBy = 0;
      if (box.clickedButton() == offset) {
        int maxId = 0; for (const auto& p : m_State.drawing.surveyPoints) maxId = std::max(maxId, p.id);
        bool ok = false;
        offsetBy = QInputDialog::getInt(this, "Offset point number", "ID offset", std::max(maxId, 1), 0, 1000000, 1, &ok);
        if (!ok) return false;
      }
      PushUndoSnapshot(m_State, "Extract coordinates");
      ResolveConflictingWorldSurveyPoints(m_State, {point}, box.clickedButton() == overwrite, offsetBy, &m_Log);
    } else {
      PushUndoSnapshot(m_State, "Extract coordinates");
      point.easting -= m_State.drawing.worldDocumentOriginX; point.northing -= m_State.drawing.worldDocumentOriginY;
      point.layer = CreatePointsLayer(m_State);
      m_State.drawing.surveyPoints.push_back(point);
      EnsureSurveyPointLabelMtext(m_State, m_State.drawing.surveyPoints.size() - 1, &m_Log);
    }
    m_Log.push_back("Extract Coordinates — survey point " + std::to_string(id) + " created.");
  } else {
    const float radius = SurveyPointCrossHalfWorldFromPaper(m_State.surveyPointCrossSpanPlottedInches,
                                                              m_State.drawing.modelUnitsPerPlottedInch);
    CommitCircleExternal(m_State, static_cast<float>(c.easting - m_State.drawing.worldDocumentOriginX),
                         static_cast<float>(c.northing - m_State.drawing.worldDocumentOriginY),
                         static_cast<float>(c.elevation.value_or(0.0)), radius, 0.f, 0.f, 1.f, m_Log);
  }
  return true;
}
void EditorWindow::ShowAdjustment() {
  if (auto* existing = findChild<QMainWindow*>("adjustmentWindow")) { existing->show(); existing->raise(); return; }
  auto* window = new AdjustmentWindow(m_State, m_Log, this);
  window->drawingChanged = [this] { Refresh(); };
  window->setObjectName("adjustmentWindow");
  window->show();
}

bool EditorWindow::RunSmokeChecks(QString& error) {
  // The window opens on the Start tab alone, whose viewport is never shown, so its renderer cannot
  // start. Open the first drawing, and give the renderer the event loop it needs to initialize.
  if (m_State.drawingTabs.size() < 2) CreateDrawingFromTemplate();
  SwitchDrawing(1);
  if (m_State.activeDrawingIdx != 1) { error = "Smoke test could not open a drawing"; return false; }
  QElapsedTimer renderWait; renderWait.start();
  while (!m_Viewport->IsRendererReady() && renderWait.elapsed() < 5000)
    QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
  if (!m_Viewport->IsRendererReady()) { error = "OpenGL renderer failed to initialize"; return false; }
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
  Refresh();
  return true;
}

void EditorWindow::ShowTextEditor() {
  m_TextDialogOpen = true;
  QDialog dialog(this);
  dialog.setObjectName("mtextEditor");
  dialog.setWindowTitle(m_State.mtextRichEditorPlain ? "Edit text" : "Text formatting");
  dialog.resize(700, 360);
  auto* layout = new QVBoxLayout(&dialog);
  auto* editor = new QTextEdit(&dialog);
  editor->setObjectName("mtextContents");
  const bool plain = m_State.mtextRichEditorPlain;
  editor->setAcceptRichText(!plain);
  if (plain) editor->setPlainText(QString::fromUtf8(m_State.mtextRichEditorBuf.c_str()));
  else {
    const auto* target = MtextRichEditorTargetAnnotation(m_State);
    PopulateQtText(*editor->document(), 18, m_State.mtextRichEditorBuf,
        target ? target->fontFamily : "Arial", dialog.palette().color(QPalette::Text), true);
  }
  editor->document()->setModified(false);
  if (!plain) {
    auto* tools = new QHBoxLayout;
    auto* family = new QFontComboBox(&dialog);
    family->setObjectName("mtextFont"); family->setToolTip("Font for the selected text");
    tools->addWidget(family, 1);
    connect(family, &QFontComboBox::currentFontChanged, editor, [editor](const QFont& font) {
      QTextCharFormat format; format.setFontFamilies({font.family()}); editor->mergeCurrentCharFormat(format);
    });
    const auto toggle = [&](const QString& label, const QString& name, auto apply) {
      auto* button = new QToolButton(&dialog); button->setText(label); button->setObjectName(name);
      button->setCheckable(true); button->setFocusPolicy(Qt::NoFocus); tools->addWidget(button);
      connect(button, &QToolButton::clicked, editor, [editor, apply](bool on) {
        QTextCharFormat format; apply(format, on); editor->mergeCurrentCharFormat(format);
      });
      return button;
    };
    auto* bold = toggle("Bold", "mtextBold", [](auto& f, bool on) { f.setFontWeight(on ? QFont::Bold : QFont::Normal); });
    auto* italic = toggle("Italic", "mtextItalic", [](auto& f, bool on) { f.setFontItalic(on); });
    auto* underline = toggle("Underline", "mtextUnderline", [](auto& f, bool on) { f.setFontUnderline(on); });
    const auto syncFormat = [=](const QTextCharFormat& format) {  // the controls show the text's format
      const QSignalBlocker b(bold), i(italic), u(underline), f(family);
      bold->setChecked(format.fontWeight() >= QFont::Bold); italic->setChecked(format.fontItalic());
      underline->setChecked(format.fontUnderline()); family->setCurrentFont(format.font());
    };
    connect(editor, &QTextEdit::currentCharFormatChanged, &dialog, syncFormat); syncFormat(editor->currentCharFormat());
    auto* color = new QPushButton("Color...", &dialog); tools->addWidget(color);
    connect(color, &QPushButton::clicked, &dialog, [editor, &dialog] {
      const auto chosen = QColorDialog::getColor(editor->textColor(), &dialog, "Text color");
      if (chosen.isValid()) editor->setTextColor(chosen);
    });
    layout->addLayout(tools);
  }
  layout->addWidget(editor, 1);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
  layout->addWidget(buttons);
  connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept); connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  editor->setFocus();
  if (dialog.exec() == QDialog::Accepted) {
    // A Save without edits preserves original wire tags and inherited appearance exactly.
    if (editor->document()->isModified()) m_State.mtextRichEditorBuf = plain
        ? editor->toPlainText().toUtf8().toStdString() : QtTextToMtextWire(*editor->document());
    CommitMtextRichEditor(m_State, m_Log);
  } else CancelMtextRichEditor(m_State, &m_Log);
  m_TextDialogOpen = false;
  Refresh();
}

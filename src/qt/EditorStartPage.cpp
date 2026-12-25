#include "EditorWindow.hpp"
#include "RecentDrawings.hpp"
#include "QtTheme.hpp"
#include "TopographicArtwork.hpp"
#include "ProjectHomePage.hpp"
#include "Project.hpp"
#include "Version.hpp"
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
#include <QGraphicsDropShadowEffect>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QStackedWidget>
#include <QStyle>
#include <QTimer>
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

constexpr int kCardGap = 18;
constexpr int kCardMinWidth = 190;
constexpr int kCardMaxColumns = 8;
constexpr int kCardFooterHeight = 56;
constexpr int kCardFooterWithLinkHeight = 76;
/// Room a shelf keeps around its cards so their shadows are not cut off.
constexpr QMargins kShadowRoom(16, 8, 16, 26);

/// The page behind the recent work: the flat page colour with faint contours in its lower right corner.
class TopographicStartBody final : public QWidget {
 public:
  explicit TopographicStartBody(QWidget* parent = nullptr) : QWidget(parent) {}

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    const bool dark = !qApp->property("cadLightTheme").toBool();
    painter.fillRect(rect(), QColor(QtNeutral(dark, 2, 2)));
    const qreal artWidth = qMin(560.0, width() * .5);
    const qreal artHeight = artWidth * 220.0 / 300.0;
    qtArtwork::DrawTerrainContours(painter,
        QRectF(width() - artWidth, height() - artHeight * .72, artWidth, artHeight), true, dark ? .5 : .28);
  }
};

/// The accent-filled New project button needs a white icon; the theme-tinted icons follow the text colour.
QIcon WhiteIcon(const QString& name) {
  QIcon icon;
  for (int scale : {1, 2, 3}) {
    QPixmap pixmap = CadCommandIcon(name).pixmap(QSize(16, 16), qreal(scale));
    QPainter painter(&pixmap);
    painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    painter.fillRect(QRect(QPoint(), pixmap.deviceIndependentSize().toSize()), Qt::white);
    painter.end();
    icon.addPixmap(pixmap);
  }
  return icon;
}

QString RelativeDay(const QDateTime& when, bool time = true) {
  const qint64 days = when.date().daysTo(QDate::currentDate());
  if (days == 0 && !time) return "Today";
  if (days == 0) return "Today, " + QLocale().toString(when.time(), QLocale::ShortFormat);
  if (days == 1) return "Yesterday";
  return when.toString("d MMM yyyy");
}

/// A recent drawing or project. In the card view it casts a shadow that deepens under the pointer.
class RecentTile final : public QToolButton {
public:
  RecentTile(QWidget* parent, bool card) : QToolButton(parent) {
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    if (!card) return;
    m_Shadow = new QGraphicsDropShadowEffect(this);
    setGraphicsEffect(m_Shadow);
    Lift(false);
  }

protected:
  void enterEvent(QEnterEvent* event) override {
    QToolButton::enterEvent(event);
    Lift(true);
  }
  void leaveEvent(QEvent* event) override {
    QToolButton::leaveEvent(event);
    Lift(false);
  }

private:
  void Lift(bool raised) {
    if (!m_Shadow) return;
    const bool dark = !qApp->property("cadLightTheme").toBool();
    m_Shadow->setBlurRadius(raised ? 40 : 30);
    m_Shadow->setOffset(0, raised ? 12 : 8);
    m_Shadow->setColor(dark ? QColor(0, 0, 0, raised ? 255 : 240) : QColor(38, 48, 66, raised ? 120 : 84));
  }
  QGraphicsDropShadowEffect* m_Shadow = nullptr;
};

/// Lays recent drawings or projects out as square cards or as full-width rows.
class RecentShelf final : public QWidget {
public:
  explicit RecentShelf(QWidget* parent) : QWidget(parent) {}

  void SetColumns(bool cards) {
    auto* grid = static_cast<QGridLayout*>(layout());
    if (!grid) return;
    const int room = width() - kShadowRoom.left() - kShadowRoom.right();
    const int columns = cards ? std::clamp((room + kCardGap) / (kCardMinWidth + kCardGap), 1, kCardMaxColumns) : 1;
    if (cards) {
      // Square cards: the height follows the column width.
      const int side = (room - kCardGap * (columns - 1)) / columns;
      for (int index = 0; index < grid->count(); ++index)
        if (auto* tile = qobject_cast<QToolButton*>(grid->itemAt(index)->widget()))
          tile->setFixedHeight(std::max(side, kCardMinWidth));
      // This runs while the page is placing the shelf, too late for the new height to count; ask again after.
      QTimer::singleShot(0, this, [this] {
        if (layout()) layout()->invalidate();
        updateGeometry();
        if (auto* page = parentWidget() ? parentWidget()->layout() : nullptr) page->activate();
      });
    }
    if (m_Columns == columns) return;
    m_Columns = columns;
    std::vector<QWidget*> items;
    while (auto* item = grid->takeAt(0)) {
      if (item->widget()->objectName() == kFillerName) delete item->widget();
      else items.push_back(item->widget());
      delete item;
    }
    for (int column = 0; column < kCardMaxColumns; ++column) grid->setColumnStretch(column, column < columns ? 1 : 0);
    if (items.size() == 1 && qobject_cast<QLabel*>(items.front())) {
      grid->addWidget(items.front(), 0, 0, 1, columns);
    } else {
      for (std::size_t index = 0; index < items.size(); ++index)
        grid->addWidget(items[index], int(index) / columns, int(index) % columns);
      // A first row that is not full keeps its empty columns, so every shelf's cards are the same size.
      for (int column = int(items.size()); cards && column < columns; ++column) {
        auto* filler = new QWidget(this);
        filler->setObjectName(kFillerName);
        filler->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        filler->setAttribute(Qt::WA_TransparentForMouseEvents);
        grid->addWidget(filler, 0, column);
        filler->show();
      }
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
  static constexpr const char* kFillerName = "recentShelfFiller";
  bool m_Cards = true;
  int m_Columns = 0;
};

/// The part of a saved thumbnail to show in a `bounds` sized preview: the drawn area with a small margin, widened to the
/// preview's shape so the picture fills it. Never so small that the pixels would be enlarged.
QImage CropToDrawing(const QImage& source, const QSize& bounds, qreal deviceScale) {
  if (source.isNull() || bounds.isEmpty()) return source;
  const QImage pixels = source.convertToFormat(QImage::Format_RGB32);
  const QRgb background = pixels.pixel(0, 0);
  int left = pixels.width(), top = pixels.height(), right = -1, bottom = -1;
  for (int y = 0; y < pixels.height(); ++y) {
    const auto* row = reinterpret_cast<const QRgb*>(pixels.constScanLine(y));
    for (int x = 0; x < pixels.width(); ++x) {
      if (std::max({std::abs(qRed(row[x]) - qRed(background)), std::abs(qGreen(row[x]) - qGreen(background)),
                    std::abs(qBlue(row[x]) - qBlue(background))}) < 18) continue;
      left = std::min(left, x);
      right = std::max(right, x);
      top = std::min(top, y);
      bottom = std::max(bottom, y);
    }
  }
  if (right < left) return source;
  const double aspect = double(bounds.width()) / bounds.height();
  double cropWidth = std::max((right - left + 1) * 1.12, bounds.width() * deviceScale);
  double cropHeight = std::max((bottom - top + 1) * 1.12, bounds.height() * deviceScale);
  if (cropWidth < cropHeight * aspect) cropWidth = cropHeight * aspect;
  else cropHeight = cropWidth / aspect;
  QImage crop(qRound(cropWidth), qRound(cropHeight), QImage::Format_RGB32);
  crop.fill(background);
  QPainter painter(&crop);
  painter.drawImage(QPoint(crop.width() / 2 - (left + right) / 2, crop.height() / 2 - (top + bottom) / 2), pixels);
  return crop;
}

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
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setAttribute(Qt::WA_TransparentForMouseEvents);
  }

protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    QPainterPath clip;
    // Rounded at the top only; the card's caption sits directly below.
    clip.addRoundedRect(QRectF(rect()).adjusted(0, 0, 0, 7), 7, 7);
    painter.setClipPath(clip);
    painter.fillRect(rect(), m_Image.pixelColor(0, 0));
    if (m_RenderedBounds != size() || m_Rendered.devicePixelRatio() != devicePixelRatioF()) {
      m_Rendered = FitRecentDrawingPreview(CropToDrawing(m_Image, size(), devicePixelRatioF()), size(),
                                           devicePixelRatioF());
      m_RenderedBounds = size();
    }
    const QSize fitted = m_Rendered.deviceIndependentSize().toSize();
    QRect dest(QPoint(), fitted);
    dest.moveCenter(rect().center());
    painter.drawPixmap(dest, m_Rendered);
    const bool dark = !qApp->property("cadLightTheme").toBool();
    painter.fillRect(0, height() - 1, width(), 1, QColor(QtNeutral(dark, 5, 4)));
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

/// One line of text on a recent-work tile. It elides instead of widening the tile, and lets clicks through to it.
class TileLabel final : public QLabel {
public:
  using QLabel::QLabel;

protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setPen(palette().color(QPalette::WindowText));
    painter.drawText(contentsRect(), Qt::AlignLeft | Qt::AlignVCenter,
                     fontMetrics().elidedText(text(), Qt::ElideMiddle, contentsRect().width()));
  }
};

QLabel* MakeTileLabel(const QString& text, const char* objectName, QWidget* parent) {
  auto* label = new TileLabel(text, parent);
  label->setObjectName(objectName);
  label->setTextFormat(Qt::PlainText);
  label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  label->setAttribute(Qt::WA_TransparentForMouseEvents);
  return label;
}

/// A square card: the picture, then a caption with a title, a detail line and the actions button. `last` (may be null)
/// is a third caption line.
RecentTile* MakeCard(QWidget* parent, const char* objectName, const QImage& picture, const QString& title,
                     const QString& detail, QToolButton* more, QWidget* last = nullptr) {
  auto* tile = new RecentTile(parent, true);
  tile->setObjectName(objectName);
  auto* card = new QVBoxLayout(tile);
  card->setContentsMargins(1, 1, 1, 1);
  card->setSpacing(0);
  card->addWidget(new RecentDrawingPreview(picture, tile), 1);
  auto* footer = new QWidget(tile);
  footer->setFixedHeight(last ? kCardFooterWithLinkHeight : kCardFooterHeight);
  auto* caption = new QHBoxLayout(footer);
  caption->setContentsMargins(11, 8, 6, 8);
  caption->setSpacing(4);
  auto* text = new QVBoxLayout;
  text->setSpacing(1);
  text->addWidget(MakeTileLabel(title, "startTileTitle", footer));
  text->addWidget(MakeTileLabel(detail, "startTileDetail", footer));
  if (last) text->addWidget(last);
  caption->addLayout(text, 1);
  caption->addWidget(more);
  card->addWidget(footer);
  return tile;
}

/// The "⋮" button on a tile. `showMenu` gets the button and the point below it.
template <typename ShowMenu>
QToolButton* MakeMoreButton(QWidget* parent, const QString& name, const QString& tip, const ShowMenu& showMenu) {
  auto* more = new QToolButton(parent);
  more->setObjectName("recentDrawingMore");
  more->setText("⋮");
  more->setAccessibleName("Actions for " + name);
  more->setToolTip(tip);
  more->setFixedSize(24, 26);
  QObject::connect(more, &QToolButton::clicked, more, [more, showMenu] {
    showMenu(more, more->mapToGlobal(QPoint(0, more->height())));
  });
  return more;
}

QImage LoadThumbnail(const std::filesystem::path& dataDir, const recent::Entry& entry) {
  QImage image;
  if (!entry.thumb.empty())
    image.load(QString::fromStdWString((dataDir / "thumbnails" / std::filesystem::u8path(entry.thumb)).wstring()));
  return image;
}

/// The picture for a card without a saved thumbnail: faint contours that `draw` adds its mark to.
template <typename Draw>
QImage PlaceholderPicture(bool dark, Draw&& draw) {
  QImage image(512, 400, QImage::Format_RGB32);
  image.fill(QColor(QtNeutral(dark, 1, 3)));
  QPainter painter(&image);
  painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
  qtArtwork::DrawTerrainContours(painter, QRectF(1, 1, 510, 398), true, .55);
  draw(painter);
  return image;
}

/// The project a drawing belongs to, in words, or empty for a loose drawing.
QString DrawingProjectTag(const QString& drawingPath) {
  const auto found = gsproj::FindProjectFor(std::filesystem::path(drawingPath.toStdWString()));
  if (found.state == gsproj::FindState::Damaged) return "In a damaged project";
  if (found.state != gsproj::FindState::Found) return {};
  gsproj::Project project;
  return gsproj::Load(found.file, &project, nullptr) ? "In " + QString::fromUtf8(project.name.c_str()) : "In a project";
}

} // namespace

QWidget* MakeDrawingPreview(const QImage& picture, QWidget* parent) {
  if (!picture.isNull()) return new RecentDrawingPreview(picture, parent);
  const bool dark = !qApp->property("cadLightTheme").toBool();
  return new RecentDrawingPreview(PlaceholderPicture(dark, [](QPainter& painter) {
    CadCommandIcon("file-active.svg").paint(&painter, QRect(196, 140, 120, 120));
  }), parent);
}

QImage EditorWindow::DrawingThumbnail(const QString& drawingPath, const std::vector<recent::Entry>& recents) const {
  std::error_code ec;
  const std::filesystem::path file(drawingPath.toStdWString());
  for (const auto& entry : recents) {
    if (!std::filesystem::equivalent(std::filesystem::u8path(entry.path), file, ec) || ec) continue;
    QImage image = LoadThumbnail(m_StartDataDirectory, entry);
    return HasVisibleDrawingPreview(image) ? image : QImage();
  }
  return {};
}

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
  const QString searchIcon = qApp->palette().color(QPalette::Window).lightness() < 128
      ? "icons/search_dark.svg" : "icons/search_light.svg";
  auto* page = new QHBoxLayout();
  page->setContentsMargins(0, 0, 0, 0);
  page->setSpacing(0);
  startLayout->addLayout(page);

  // Left rail: every way to start or set up work. It scrolls when the window is too short for it.
  auto* sidebar = new QScrollArea(start);
  sidebar->setObjectName("startSidebar");
  sidebar->setFrameShape(QFrame::NoFrame);
  sidebar->setWidgetResizable(true);
  sidebar->setFixedWidth(216);
  sidebar->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  auto* sidebarBody = new QWidget(sidebar);
  sidebarBody->setObjectName("startSidebarBody");
  auto* rail = new QVBoxLayout(sidebarBody);
  rail->setContentsMargins(12, 16, 12, 12);
  rail->setSpacing(2);
  const auto addCaption = [&](const QString& text) {
    rail->addSpacing(12);
    auto* caption = new QLabel(text, sidebarBody);
    caption->setObjectName("startSidebarCaption");
    rail->addWidget(caption);
  };
  const auto addNav = [&](const QString& name, const QString& icon, const QString& text, const QString& detail,
                          std::function<void()> action) {
    auto* button = new QPushButton(text, sidebarBody);
    button->setObjectName(name);
    button->setProperty("startNav", true);
    button->setAccessibleName(text);
    button->setAccessibleDescription(detail);
    button->setToolTip(detail);
    button->setCursor(Qt::PointingHandCursor);
    button->setIconSize(QSize(16, 16));
    button->setIcon(CadCommandIcon(icon));
    connect(button, &QPushButton::clicked, this, [action = std::move(action)] { action(); });
    rail->addWidget(button);
    return button;
  };
  addNav("startNewProject", "folder-new.svg", "New project…", "Keep a job's drawings, points and files together",
         [this] { NewProject(); })->setIcon(WhiteIcon("folder-new.svg"));
  rail->addSpacing(4);
  addNav("startOpenProject", "file-open.svg", "Open project…", "Open a GoSurvey project",
         [this] { Submit("OPENPROJECT"); });
  addCaption("DRAWINGS");
  addNav("startNewDrawing", "file-new.svg", "New drawing", "Start a drawing from a survey template",
         [this] { NewDrawing(); });
  addNav("startOpenDrawing", "file-open.svg", "Open drawing…", "Open a DWG or DXF drawing", [this] { Submit("OPEN"); });
  addCaption("TOOLS");
  addNav("startImportPoints", "file-import.svg", "Import points…", "Import a survey point file",
         [this] { Submit("IMPORTPOINTS"); });
  addNav("startSurveySetup", "drawing-settings.svg", "Survey setup…", "Drawing units and plot scale",
         [this] { ShowUnits(); });
  addNav("startSettings", "settings.svg", "Settings…", "Customize GoSurvey", [this] { ShowSettings(); });
  addCaption("LEARN");
  const auto addLink = [&](const QString& name, const QString& icon, const QString& text, const QString& detail,
                           const QString& url) {
    addNav(name, icon, text, detail + " (opens in your browser)", [url] { QDesktopServices::openUrl(QUrl(url)); });
  };
  addLink("startGettingStartedLink", "file-active.svg", "Getting started", "Make your first drawing",
          "https://gosurveycad.com/docs/getting-started");
  addLink("startUserGuideLink", "web.svg", "User guide", "Workflows and command reference",
          "https://gosurveycad.com/docs/");
  addLink("startFeedbackLink", "info.svg", "Help and support", "Ask a question or report an issue",
          "https://github.com/chetjones003/GoSurvey/issues/new");
  rail->addStretch(1);
  rail->addSpacing(10);
  auto* version = new QLabel("Version " GOSURVEY_VERSION_FULL, sidebarBody);
  version->setObjectName("startVersion");
  rail->addWidget(version);
  sidebar->setWidget(sidebarBody);
  sidebar->viewport()->setAutoFillBackground(false);
  sidebarBody->setAutoFillBackground(false);
  page->addWidget(sidebar);

  auto* pageScroll = new QScrollArea(start);
  pageScroll->setObjectName("startPageScroll");
  pageScroll->setFrameShape(QFrame::NoFrame);
  pageScroll->setWidgetResizable(true);
  pageScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  auto* body = new TopographicStartBody(pageScroll);
  body->setObjectName("startPageBody");
  auto* bodyLayout = new QVBoxLayout(body);
  bodyLayout->setContentsMargins(24 - kShadowRoom.left(), 16, 24 - kShadowRoom.right(), 20 - kShadowRoom.bottom() / 2);
  bodyLayout->setSpacing(6);

  // A section title with a "Show all" link, on a row the caller can add to.
  const auto addSection = [&](const QString& title, const QString& linkName, bool& showAll, auto refresh) {
    auto* header = new QHBoxLayout();
    header->setContentsMargins(kShadowRoom.left(), 0, kShadowRoom.right(), 0);
    header->setSpacing(8);
    auto* heading = new QLabel(title, body);
    heading->setObjectName("startSectionHeading");
    header->addWidget(heading);
    auto* link = new QToolButton(body);
    link->setObjectName(linkName);
    link->setText("Show all");
    link->setCursor(Qt::PointingHandCursor);
    connect(link, &QToolButton::clicked, this, [link, &showAll, refresh] {
      showAll = !showAll;
      link->setText(showAll ? "Show fewer" : "Show all");
      refresh();
    });
    header->addWidget(link);
    header->addStretch(1);
    bodyLayout->addLayout(header);
    return header;
  };

  auto* projectsHeader = addSection("Projects", "projectsSeeAll", m_ShowAllProjects, [this] { RefreshRecentProjects(); });
  m_RecentSearch = new QLineEdit(body);
  m_RecentSearch->setObjectName("recentDrawingSearch");
  m_RecentSearch->setAccessibleName("Search recent drawings and projects");
  m_RecentSearch->setAccessibleDescription("Filter projects by name, job number, client or location, and drawings by name or file path.");
  m_RecentSearch->setPlaceholderText("Search recent work");
  m_RecentSearch->setMinimumWidth(130);
  m_RecentSearch->setMaximumWidth(230);
  auto* drawingSearchIcon = m_RecentSearch->addAction(QIcon(QtAsset(searchIcon)), QLineEdit::LeadingPosition);
  drawingSearchIcon->setObjectName("recentDrawingSearchIcon");
  auto* clearDrawingSearch = m_RecentSearch->addAction(style()->standardIcon(QStyle::SP_LineEditClearButton), QLineEdit::TrailingPosition);
  clearDrawingSearch->setObjectName("recentDrawingSearchClear");
  clearDrawingSearch->setText("Clear search");
  clearDrawingSearch->setToolTip("Clear search");
  clearDrawingSearch->setVisible(false);
  connect(m_RecentSearch, &QLineEdit::textChanged, clearDrawingSearch,
          [clearDrawingSearch](const QString& text) { clearDrawingSearch->setVisible(!text.isEmpty()); });
  connect(clearDrawingSearch, &QAction::triggered, m_RecentSearch, &QLineEdit::clear);
  projectsHeader->addWidget(m_RecentSearch, 2);
  m_ProjectTiles = new RecentShelf(body);
  m_ProjectTiles->setObjectName("recentProjectTiles");
  bodyLayout->addWidget(m_ProjectTiles);

  auto* recentHeader = addSection("Recent drawings", "recentSeeAll", m_RecentShowAll, [this] { RefreshRecentDrawings(); });
  auto* sort = new QComboBox(body);
  sort->setObjectName("recentDrawingSort");
  sort->setAccessibleName("Sort recent drawings");
  sort->addItems({"Last opened", "Name"});
  sort->setMaximumWidth(120);
  recentHeader->addWidget(sort);
  auto* viewSwitch = new QFrame(body);
  viewSwitch->setObjectName("recentViewSwitch");
  auto* viewSwitchLayout = new QHBoxLayout(viewSwitch);
  viewSwitchLayout->setContentsMargins(2, 2, 2, 2);
  viewSwitchLayout->setSpacing(2);
  // RefreshRecentDrawings keeps the two buttons in step with the view.
  const auto addViewButton = [&](const QString& name, const QString& text, bool list) {
    auto* button = new QToolButton(viewSwitch);
    button->setObjectName(name);
    button->setText(text);
    button->setCheckable(true);
    connect(button, &QToolButton::clicked, this, [this, list] { m_RecentListView = list; RefreshRecentDrawings(); RefreshRecentProjects(); });
    viewSwitchLayout->addWidget(button);
  };
  addViewButton("recentGridMode", "Cards", false);
  addViewButton("recentListMode", "List", true);
  projectsHeader->addWidget(viewSwitch);
  m_RecentTiles = new RecentShelf(body);
  m_RecentTiles->setObjectName("recentDrawingTiles");
  bodyLayout->addWidget(m_RecentTiles);
  connect(sort, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) { RefreshRecentDrawings(); });
  bodyLayout->addStretch(1);
  auto* searchPause = new QTimer(m_RecentSearch);
  searchPause->setSingleShot(true);
  searchPause->setInterval(150);
  connect(m_RecentSearch, &QLineEdit::textChanged, searchPause, qOverload<>(&QTimer::start));
  connect(searchPause, &QTimer::timeout, this, [this] { RefreshRecentDrawings(); RefreshRecentProjects(true); });

  pageScroll->setWidget(body);
  page->addWidget(pageScroll, 1);
  // In the window before the tiles are filled: the refreshes look the page's controls up by name.
  m_Pages->addWidget(start);
  RefreshRecentDrawings();
  RefreshRecentProjects();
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
  rows->setContentsMargins(kShadowRoom);
  rows->setSpacing(m_RecentListView ? 4 : kCardGap);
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
  constexpr size_t previewLimit = 12;
  const size_t visibleEntries = (m_RecentShowAll || !query.isEmpty()) ? entries.size() : std::min(previewLimit, entries.size());
  if (auto* seeAll = findChild<QToolButton*>("recentSeeAll"))
    seeAll->setVisible(entries.size() > previewLimit && query.isEmpty());
  const auto recentDrawingStore = std::make_shared<const std::filesystem::path>(dir / "gosurvey-recent.json");
  const bool dark = qApp->palette().color(QPalette::Window).lightness() < 128;
  size_t index = 0;
  for (const auto& entry : entries) {
    if (index >= visibleEntries) break;
    const QString name = QString::fromUtf8(entry.name.c_str());
    const QString path = QString::fromUtf8(entry.path.c_str());
    const auto opened = QDateTime::fromSecsSinceEpoch(entry.lastOpenedUnix);
    const QString lastOpened = RelativeDay(opened);
    const QString projectTag = DrawingProjectTag(path);
    const QString folder = QDir::toNativeSeparators(QFileInfo(path).absolutePath());
    const QString tip = name + "\n" + path + "\n" + lastOpened + (projectTag.isEmpty() ? QString() : " · " + projectTag);
    const bool canStartProject = projectTag.isEmpty() && QFileInfo(path).suffix().compare("dwg", Qt::CaseInsensitive) == 0;
    QImage thumbnail = LoadThumbnail(dir, entry);
    if (!HasVisibleDrawingPreview(thumbnail)) {
      // No saved picture yet: show the file type.
      thumbnail = PlaceholderPicture(dark, [&](QPainter& painter) {
        QFont font("Segoe UI");
        font.setPixelSize(52);
        font.setWeight(QFont::DemiBold);
        painter.setFont(font);
        painter.setPen(QColor(QtNeutral(dark, 11)));
        painter.drawText(QRect(0, 0, 512, 400), Qt::AlignCenter, QFileInfo(path).suffix().toUpper());
      });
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
    auto showDrawingMenu = [this, path, recentDrawingStore, openRecentDrawing, canStartProject](QWidget* owner, const QPoint& globalPosition) noexcept {
      RunUiActionSafely([&] {
      const bool fileExists = QFileInfo::exists(path);
      QMenu menu(owner);
      auto* openAction = menu.addAction("Open");
      openAction->setEnabled(fileExists);
      if (canStartProject)
        menu.addAction("Make a Project From This…", this, [this, path]() noexcept { RunUiActionSafely([&] { NewProject({path}); }); })
            ->setEnabled(fileExists);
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
    // Which project the drawing is in, or for a loose one the way to give it one.
    const auto projectLine = [&](QWidget* parent) -> QWidget* {
      if (!canStartProject || !QFileInfo::exists(path)) return MakeTileLabel(projectTag, "startTileDetail", parent);
      auto* link = new QPushButton("Make a project from this", parent);
      link->setObjectName("startTileLink");
      link->setAccessibleName("Make a project from " + name);
      link->setCursor(Qt::PointingHandCursor);
      link->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
      // Later: creating the project fills this page again, which deletes the link.
      connect(link, &QPushButton::clicked, this, [this, path] { NewProject({path}); }, Qt::QueuedConnection);
      return link;
    };
    if (!m_RecentListView) {
      auto* tile = MakeCard(m_RecentTiles, "recentDrawingTile", thumbnail, name,
                            QFileInfo(path).suffix().toUpper() + "  ·  " + lastOpened,
                            MakeMoreButton(m_RecentTiles, name, "Drawing actions", showDrawingMenu), projectLine(m_RecentTiles));
      tile->setAccessibleName("Open " + name);
      tile->setToolTip(tip);
      tile->setContextMenuPolicy(Qt::CustomContextMenu);
      connect(tile, &QWidget::customContextMenuRequested, this, [tile, showDrawingMenu](const QPoint& pos) {
        showDrawingMenu(tile, tile->mapToGlobal(pos));
      });
      connect(tile, &QToolButton::clicked, this, openRecentDrawing);
      rows->addWidget(tile, int(index), 0);
      ++index;
      continue;
    }
    auto* tile = new RecentTile(m_RecentTiles, false);
    tile->setObjectName("recentDrawingTile");
    tile->setAccessibleName("Open " + name);
    tile->setFixedHeight(48);
    auto* row = new QHBoxLayout(tile);
    row->setContentsMargins(6, 5, 6, 5);
    row->setSpacing(12);
    auto* preview = new QLabel(tile);
    preview->setFixedSize(52, 36);
    preview->setPixmap(FitRecentDrawingPreview(CropToDrawing(thumbnail, preview->size(), devicePixelRatioF()),
                                               preview->size(), devicePixelRatioF()));
    preview->setAttribute(Qt::WA_TransparentForMouseEvents);
    row->addWidget(preview);
    auto* identity = new QVBoxLayout;
    identity->setSpacing(1);
    identity->addWidget(MakeTileLabel(name, "startTileTitle", tile));
    identity->addWidget(MakeTileLabel(folder, "startTileDetail", tile));
    row->addLayout(identity, 1);
    auto* project = projectLine(tile);
    if (!canStartProject) {
      project->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
      project->setMaximumWidth(200);
    }
    row->addWidget(project);
    auto* modified = MakeTileLabel(lastOpened, "startTileDetail", tile);
    modified->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    row->addWidget(modified);
    row->addWidget(MakeMoreButton(tile, name, "Drawing actions", showDrawingMenu));
    tile->setToolTip(tip);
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
        : "No recent drawings yet. Choose New drawing or Open drawing to get started.", m_RecentTiles);
    empty->setObjectName("recentDrawingEmptyState");
    empty->setWordWrap(true);
    rows->addWidget(empty, 0, 0);
  }
  static_cast<RecentShelf*>(m_RecentTiles)->SetCardView(!m_RecentListView);
}

void EditorWindow::RefreshRecentProjects(bool keepPictures) {
  if (!m_ProjectTiles) return;
  if (auto* old = m_ProjectTiles->layout()) {
    while (auto* item = old->takeAt(0)) {
      if (auto* widget = item->widget()) {
        widget->hide();
        widget->deleteLater();
      }
      delete item;
    }
    delete old;
  }
  auto* rows = new QGridLayout(m_ProjectTiles);
  rows->setContentsMargins(kShadowRoom);
  rows->setSpacing(m_RecentListView ? 4 : kCardGap);
  const bool dark = qApp->palette().color(QPalette::Window).lightness() < 128;
  const auto recentProjectStore =
      std::make_shared<const std::filesystem::path>(m_StartDataDirectory / "gosurvey-recent-projects.json");
  auto entries = recent::Load(*recentProjectStore);
  if (!keepPictures) {
    m_ProjectFacts.clear();
    for (const auto& entry : entries) {
      gsproj::Project project;
      if (!gsproj::Load(std::filesystem::u8path(entry.path), &project, nullptr)) continue;
      const auto text = [](const std::string& value) { return QString::fromUtf8(value.c_str()); };
      const auto drawings = std::count_if(project.items.begin(), project.items.end(), [&](const auto& item) {
        return text(item.path).endsWith(".dwg", Qt::CaseInsensitive);
      });
      m_ProjectFacts[entry.path] = {text(project.details.jobNumber), text(project.details.client),
                                    text(project.details.location), static_cast<int>(drawings)};
    }
  }
  const auto factsOf = [this](const recent::Entry& entry) {
    const auto found = m_ProjectFacts.find(entry.path);
    return found == m_ProjectFacts.end() ? RecentProjectFacts{} : found->second;
  };
  const QString query = m_RecentSearch ? m_RecentSearch->text().trimmed() : QString();
  if (!query.isEmpty())
    entries.erase(std::remove_if(entries.begin(), entries.end(), [&](const auto& entry) {
      const auto facts = factsOf(entry);
      const QStringList searched{QString::fromUtf8(entry.name.c_str()), QString::fromUtf8(entry.path.c_str()),
                                 facts.jobNumber, facts.client, facts.location};
      return std::none_of(searched.begin(), searched.end(),
                          [&](const QString& text) { return text.contains(query, Qt::CaseInsensitive); });
    }), entries.end());
  constexpr size_t projectLimit = 6;
  if (auto* seeAll = findChild<QToolButton*>("projectsSeeAll"))
    seeAll->setVisible(entries.size() > projectLimit && query.isEmpty());
  if (!m_ShowAllProjects && query.isEmpty() && entries.size() > projectLimit) entries.resize(projectLimit);
  // A project card shows the project's most recently opened drawing that has a picture.
  // Finding them walks the folders above each drawing, which a search as you type must not repeat.
  if (!m_RecentListView && !keepPictures) {
    m_ProjectPictures.clear();
    for (const auto& drawing : recent::Load(m_StartDataDirectory / "gosurvey-recent.json")) {
      const auto found = gsproj::FindProjectFor(std::filesystem::u8path(drawing.path));
      if (found.state != gsproj::FindState::Found) continue;
      QImage image = LoadThumbnail(m_StartDataDirectory, drawing);
      if (HasVisibleDrawingPreview(image)) m_ProjectPictures.emplace_back(found.file, std::move(image));
    }
  }
  const auto projectPicture = [&](const QString& path) {
    for (const auto& [file, image] : m_ProjectPictures) {
      std::error_code ec;
      if (std::filesystem::equivalent(file, std::filesystem::path(path.toStdWString()), ec) && !ec) return image;
    }
    return PlaceholderPicture(dark, [](QPainter& painter) {
      CadCommandIcon("file-open.svg").paint(&painter, QRect(186, 130, 140, 140));
    });
  };
  int index = 0;
  for (const auto& entry : entries) {
    const QString name = QString::fromUtf8(entry.name.c_str());
    const QString path = QString::fromUtf8(entry.path.c_str());
    const QString lastOpened = RelativeDay(QDateTime::fromSecsSinceEpoch(entry.lastOpenedUnix));
    const auto facts = factsOf(entry);
    QStringList about;
    if (!facts.jobNumber.isEmpty()) about << facts.jobNumber;
    if (facts.drawings >= 0) about << (facts.drawings == 0 ? QString("No drawings") : facts.drawings == 1 ? QString("1 drawing") : QString("%1 drawings").arg(facts.drawings));
    QStringList who;
    for (const QString& value : {facts.client, facts.location})
      if (!value.isEmpty()) who << value;
    const QString projectFolder = QDir::toNativeSeparators(QFileInfo(path).absolutePath());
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
    const auto showProjectMenu = [this, path, recentProjectStore, openRecentProject](QWidget* owner, const QPoint& position) noexcept {
      RunUiActionSafely([&] {
        QMenu menu(owner);
        menu.addAction("Open", this, openRecentProject);
        menu.addAction("Remove From List", this, [this, path, recentProjectStore]() noexcept {
          RunUiActionSafely([&] {
            recent::Remove(*recentProjectStore, path.toUtf8().toStdString());
            RefreshRecentProjects();
          });
        });
        menu.exec(position);
      });
    };
    RecentTile* tile = nullptr;
    if (m_RecentListView) {
      tile = new RecentTile(m_ProjectTiles, false);
      tile->setObjectName("recentProjectTile");
      tile->setFixedHeight(46);
      auto* row = new QHBoxLayout(tile);
      row->setContentsMargins(12, 5, 6, 5);
      row->setSpacing(12);
      auto* icon = new QLabel(tile);
      icon->setPixmap(CadCommandIcon("file-open.svg").pixmap(QSize(20, 20), devicePixelRatioF()));
      icon->setAttribute(Qt::WA_TransparentForMouseEvents);
      row->addWidget(icon);
      auto* identity = new QVBoxLayout;
      identity->setSpacing(1);
      identity->addWidget(MakeTileLabel(name, "startTileTitle", tile));
      identity->addWidget(MakeTileLabel((about + who + QStringList{projectFolder}).join("  ·  "), "startTileDetail", tile));
      row->addLayout(identity, 1);
      auto* opened = MakeTileLabel(lastOpened, "startTileDetail", tile);
      opened->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
      row->addWidget(opened);
      row->addWidget(MakeMoreButton(tile, name, "Project actions", showProjectMenu));
    } else {
      tile = MakeCard(m_ProjectTiles, "recentProjectTile", projectPicture(path), name, (about + QStringList{RelativeDay(QDateTime::fromSecsSinceEpoch(entry.lastOpenedUnix), false)}).join("  ·  "),
                      MakeMoreButton(m_ProjectTiles, name, "Project actions", showProjectMenu));
    }
    tile->setAccessibleName("Open project " + name);
    tile->setToolTip((QStringList{name} + (who.isEmpty() ? who : QStringList{who.join("  ·  ").toHtmlEscaped()}) + QStringList{projectFolder, lastOpened}).join("\n"));
    tile->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tile, &QWidget::customContextMenuRequested, this, [tile, showProjectMenu](const QPoint& position) {
      showProjectMenu(tile, tile->mapToGlobal(position));
    });
    connect(tile, &QToolButton::clicked, this, openRecentProject);
    rows->addWidget(tile, index++, 0);
  }
  if (entries.empty()) {
    auto* empty = new QLabel(!query.isEmpty() ? "No projects match this search."
        : "No projects yet. A project keeps a job's drawings, survey points and files together. Choose New project to start one.", m_ProjectTiles);
    empty->setObjectName("recentProjectsEmptyState");
    empty->setWordWrap(true);
    rows->addWidget(empty, 0, 0);
  }
  static_cast<RecentShelf*>(m_ProjectTiles)->SetCardView(!m_RecentListView);
}

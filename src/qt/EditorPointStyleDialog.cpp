// Modal Civil 3D-style Point Style dialog (Toolspace -> Settings -> Point -> Point Styles): the
// Information, Marker, 3D Geometry, Display and Summary tabs over one SurveyPointStyleDefinition.
#include "EditorStyleDialogKit.hpp"
#include "EditorWindow.hpp"
#include "GoSurvey/Qt/QtTheme.hpp"

#include "GoSurvey/Survey/SurveyPointRecords.hpp"
#include "GoSurvey/Survey/SurveyPointStyleEdit.hpp"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

using namespace styledialog;

constexpr double kPi = 3.14159265358979323846;

QString Utf8(const std::string& value) { return QString::fromUtf8(value.c_str()); }
std::string StdUtf8(const QString& value) { return value.toUtf8().toStdString(); }
QString BoolLabel(bool value) { return value ? QStringLiteral("True") : QStringLiteral("False"); }

// Civil 3D's Size Options order, mapped to SurveyPointStyleDefinition::markerSizeType.
struct SizeOptionRow {
  const char* label;
  SurveyPointMarkerSizeOption option;
  const char* unit;
};
constexpr std::array<SizeOptionRow, 4> kSizeOptions = {{
    {"Use drawing scale", SurveyPointMarkerSizeOption::DrawingScale, "inches"},
    {"Use fixed scale", SurveyPointMarkerSizeOption::FixedScale, "inches"},
    {"Use size in absolute units", SurveyPointMarkerSizeOption::AbsoluteUnits, "units"},
    {"Use size relative to screen", SurveyPointMarkerSizeOption::RelativeToScreen, "percent"},
}};

const char* const kCustomMarkerNames[] = {"Dot", "None", "Plus", "X", "Vertical tick"};
const char* const kOrientationNames[] = {"Object", "View", "World Coordinate System"};
const char* const kDisplayModeNames[] = {"Use Point Elevation", "Flatten Points to Elevation",
                                         "Exaggerate Points by Scale Factor"};
const char* const kViewNames[] = {"Plan", "Model", "Section"};

// AutoCAD lineweights in hundredths of a millimetre; -1 ByLayer, -2 ByBlock, -3 Default.
constexpr int kLineweights[] = {-1, -2, -3, 0, 5, 9, 13, 15, 18, 20, 25, 30, 35, 40, 50, 53, 60, 70, 80, 90,
                                100, 106, 120, 140, 158, 200, 211};

QString LineweightLabel(int lineweight) {
  if (lineweight == -1) return QStringLiteral("ByLayer");
  if (lineweight == -2) return QStringLiteral("ByBlock");
  if (lineweight == -3) return QStringLiteral("Default");
  return QString::number(lineweight / 100.0, 'f', 2) + QStringLiteral(" mm");
}

double SizeValue(const SurveyPointStyleDefinition& style) {
  switch (static_cast<SurveyPointMarkerSizeOption>(style.markerSizeType)) {
    case SurveyPointMarkerSizeOption::RelativeToScreen:
    case SurveyPointMarkerSizeOption::AbsoluteUnits:
      return style.markerSize;
    default:
      return style.crossSpanPlottedInches;
  }
}

void SetSizeValue(SurveyPointStyleDefinition& style, double value) {
  switch (static_cast<SurveyPointMarkerSizeOption>(style.markerSizeType)) {
    case SurveyPointMarkerSizeOption::RelativeToScreen:
    case SurveyPointMarkerSizeOption::AbsoluteUnits:
      style.markerSize = value;
      break;
    default:
      style.crossSpanPlottedInches = static_cast<float>(value);
      break;
  }
}

/// Draws block \p name with its base point at the origin, scaled so its larger side is 2 * \p half
/// (as the viewport sizes block markers). Returns false when the block has nothing to draw.
bool PaintBlock(QPainter& painter, const std::vector<CadBlockDefinition>& blocks, const std::string& name,
                double half) {
  CadBlockRef ref;
  ref.defName = name;
  std::vector<CadBlockWorldSeg> segments;
  CadBlockCollectWorldLines(blocks, ref, EntityAttributes{}, &segments);
  if (segments.empty()) return false;
  double minX = segments[0].x0, maxX = minX, minY = segments[0].y0, maxY = minY;
  for (const auto& seg : segments) {
    minX = std::min({minX, seg.x0, seg.x1});
    maxX = std::max({maxX, seg.x0, seg.x1});
    minY = std::min({minY, seg.y0, seg.y1});
    maxY = std::max({maxY, seg.y0, seg.y1});
  }
  const double extent = std::max(maxX - minX, maxY - minY);
  const double scale = extent > 1.e-12 ? 2.0 * half / extent : 1.0;
  for (const auto& seg : segments)
    painter.drawLine(QPointF(seg.x0 * scale, -seg.y0 * scale), QPointF(seg.x1 * scale, -seg.y1 * scale));
  return true;
}

/// The marker glyph, centred at the origin with arm length \p half. Shared by the preview and the
/// custom-marker buttons so both draw exactly what the viewport draws. \p blocks supplies a block
/// marker's geometry; without it (or without the block) a placeholder is drawn.
void PaintMarker(QPainter& painter, const SurveyPointStyleDefinition& style, double half,
                 const std::vector<CadBlockDefinition>* blocks = nullptr) {
  if (style.markerType == 0) {
    painter.drawEllipse(QPointF(0, 0), 1.2, 1.2);
    return;
  }
  if (style.markerType == 2) {
    if (blocks != nullptr && PaintBlock(painter, *blocks, style.markerBlockName, half)) return;
    QPen pen = painter.pen();
    pen.setStyle(Qt::DashLine);
    painter.save();
    painter.setPen(pen);
    painter.drawRect(QRectF(-half, -half, half * 2, half * 2));
    painter.restore();
    painter.drawLine(QPointF(-half * 0.3, 0), QPointF(half * 0.3, 0));
    painter.drawLine(QPointF(0, -half * 0.3), QPointF(0, half * 0.3));
    return;
  }
  switch (style.customMarker) {
    case 0: painter.drawEllipse(QPointF(0, 0), 1.2, 1.2); break;
    case 2:
      painter.drawLine(QPointF(-half, 0), QPointF(half, 0));
      painter.drawLine(QPointF(0, -half), QPointF(0, half));
      break;
    case 3:
      painter.drawLine(QPointF(-half, -half), QPointF(half, half));
      painter.drawLine(QPointF(-half, half), QPointF(half, -half));
      break;
    case 4: painter.drawLine(QPointF(0, -half), QPointF(0, half)); break;
    default: break;
  }
  if ((style.markerOverlay & 1u) != 0) painter.drawEllipse(QRectF(-half, -half, half * 2, half * 2));
  if ((style.markerOverlay & 2u) != 0) painter.drawRect(QRectF(-half, -half, half * 2, half * 2));
}

QColor ComponentColor(const SurveyPointStyleComponent& component) {
  QColor color(236, 240, 244);
  if (component.color != "ByLayer" && component.color != "ByBlock") EditorWindow::CadColorOf(component.color, &color);
  return color;
}

/// Plan-view preview: the marker with a point number and description beside it, as in Civil 3D.
class PointStylePreview : public QWidget {
 public:
  explicit PointStylePreview(QWidget* parent) : QWidget(parent) { setMinimumSize(260, 150); }

  /// \p blocks holds the block marker's definition (and what it nests); it must outlive the preview.
  void SetStyle(const SurveyPointStyleDefinition& style, const std::vector<CadBlockDefinition>* blocks) {
    m_Style = style;
    m_Blocks = blocks;
    update();
  }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.fillRect(rect(), QColor(33, 40, 48));
    const auto& marker = m_Style.displayComponents[SurveyPointStyleMarkerComponent(SurveyPointStyleView::Plan)];
    const auto& label = m_Style.displayComponents[SurveyPointStyleLabelComponent(SurveyPointStyleView::Plan)];
    const double half = std::min(width(), height()) * 0.18;
    const QPointF origin(width() * 0.28, height() * 0.5);
    if (marker.visible) {
      painter.save();
      painter.translate(origin);
      painter.rotate(-m_Style.markerRotationRad * 180.0 / kPi);
      painter.setPen(QPen(ComponentColor(marker), 1.6));
      PaintMarker(painter, m_Style, half, m_Blocks);
      painter.restore();
    }
    if (label.visible) {
      painter.setPen(ComponentColor(label));
      QFont font = painter.font();
      font.setPixelSize(std::max(10, static_cast<int>(half * 0.75)));
      painter.setFont(font);
      const double x = origin.x() + half + 8;
      painter.drawText(QPointF(x, origin.y() - 4), QStringLiteral("1"));
      painter.drawText(QPointF(x, origin.y() + QFontMetricsF(font).height()), QStringLiteral("Description"));
    }
    if (!marker.visible && !label.visible) {
      painter.setPen(QColor(139, 153, 167));
      painter.drawText(rect(), Qt::AlignCenter, QStringLiteral("Marker and label are hidden in plan"));
    }
  }

 private:
  SurveyPointStyleDefinition m_Style;
  const std::vector<CadBlockDefinition>* m_Blocks = nullptr;
};

QIcon CustomMarkerIcon(unsigned customMarker, unsigned overlay, bool dark) {
  QPixmap pm(28, 28);
  pm.fill(Qt::transparent);
  QPainter painter(&pm);
  painter.setRenderHint(QPainter::Antialiasing, true);
  painter.setPen(QPen(dark ? QColor(220, 227, 234) : QColor(42, 50, 60), 1.3));
  painter.translate(14, 14);
  SurveyPointStyleDefinition glyph;
  glyph.markerType = 1;
  glyph.customMarker = customMarker;
  glyph.markerOverlay = overlay;
  PaintMarker(painter, glyph, 7.0);
  return QIcon(pm);
}

/// Outlined toggle tiles for the custom-marker and overlay buttons, as Civil 3D draws them.
QString MarkerButtonStylesheet(bool dark) {
  const QString qss = dark ? QStringLiteral(R"(
    QToolButton[psMarkerTile="true"] {
      background: @n3@;
      border: 1px solid @n6@;
      border-radius: 4px;
    }
    QToolButton[psMarkerTile="true"]:hover { border-color: @n9@; background: @n4@; }
    QToolButton[psMarkerTile="true"]:checked { border: 1px solid @strong@; background: @tint@; }
    QToolButton[psMarkerTile="true"]:disabled { border-color: @n5@; background: @n3@; }
  )")
                           : QStringLiteral(R"(
    QToolButton[psMarkerTile="true"] {
      background: @n1@;
      border: 1px solid @n7@;
      border-radius: 4px;
    }
    QToolButton[psMarkerTile="true"]:hover { border-color: @n10@; background: @n2@; }
    QToolButton[psMarkerTile="true"]:checked { border: 1px solid @strong@; background: @tint@; }
    QToolButton[psMarkerTile="true"]:disabled { border-color: @n4@; background: @n2@; }
  )");
  return QtApplyTheme(qss, dark);
}

QFrame* MakeCard(QWidget* parent, const QString& title, QVBoxLayout** body) {
  auto* card = new QFrame(parent);
  card->setObjectName(QStringLiteral("lscCard"));
  auto* layout = new QVBoxLayout(card);
  layout->setContentsMargins(12, 10, 12, 12);
  layout->setSpacing(8);
  if (!title.isEmpty()) {
    auto* heading = new QLabel(title, card);
    heading->setObjectName(QStringLiteral("lscToolbarLabel"));
    layout->addWidget(heading);
  }
  *body = layout;
  return card;
}

SelectAllDoubleSpinBox* MakeSpin(QWidget* parent, double min, double max, int decimals, double step,
                                 const QString& suffix, bool readOnly) {
  auto* spin = new SelectAllDoubleSpinBox(parent);
  spin->setRange(min, max);
  spin->setDecimals(decimals);
  spin->setSingleStep(step);
  spin->setSuffix(suffix);
  spin->setEnabled(!readOnly);
  return spin;
}

bool RunPointStyleDialog(EditorWindow* window, AppCommandState& state, SurveyPointStyleDefinition initialStyle,
                         const std::string& originalName, bool readOnly, std::function<void()> onApplied) {
  const bool dark = IsDarkTheme();
  SurveyPointStyleDefinition working =
      SurveyPointStyleForEditing(std::move(initialStyle), state.drawing.display.surveyPointCrossSpanPlottedInches);
  if (working.createdBy.empty()) working.createdBy = "GoSurvey";
  // The name the drawing holds this style under; empty until a new style is first applied.
  std::string committedName = originalName;

  NoEscDialog dialog(window);
  dialog.setObjectName(QStringLiteral("pointStyleDialog"));
  dialog.setProperty("gsStyleDialog", true);
  dialog.setWindowModality(Qt::WindowModal);
  dialog.setWindowTitle(QStringLiteral("Point Style - ") + Utf8(working.name));
  dialog.setStyleSheet(StyleDialogStylesheet(dark) + MarkerButtonStylesheet(dark));
  dialog.setMinimumSize(800, 560);
  dialog.resize(900, 620);

  auto* root = new QVBoxLayout(&dialog);
  root->setContentsMargins(12, 12, 12, 12);
  root->setSpacing(10);
  auto* tabs = new QTabWidget(&dialog);
  tabs->setObjectName(QStringLiteral("pointStyleTabs"));
  tabs->setProperty("gsStyleDialog", true);
  root->addWidget(tabs, 1);

  // --- Information ---
  auto* infoPage = new QWidget(&dialog);
  auto* infoOuter = new QVBoxLayout(infoPage);
  infoOuter->setContentsMargins(14, 14, 14, 14);
  QVBoxLayout* infoBody = nullptr;
  auto* infoCard = MakeCard(infoPage, QString(), &infoBody);
  auto* infoForm = new QFormLayout;
  infoForm->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
  infoForm->setHorizontalSpacing(16);
  infoForm->setVerticalSpacing(10);
  auto* nameEdit = new QLineEdit(Utf8(working.name), infoCard);
  nameEdit->setObjectName(QStringLiteral("psNameEdit"));
  nameEdit->setFixedHeight(28);
  nameEdit->setReadOnly(readOnly);
  infoForm->addRow(QStringLiteral("Name:"), nameEdit);
  auto* validationLabel = new QLabel(infoCard);
  validationLabel->setObjectName(QStringLiteral("psValidationLabel"));
  validationLabel->setStyleSheet(QStringLiteral("color:#e06c5c; font-size:11px;"));
  validationLabel->setVisible(false);
  infoForm->addRow(QString(), validationLabel);
  auto* descEdit = new QPlainTextEdit(Utf8(working.description), infoCard);
  descEdit->setObjectName(QStringLiteral("psDescriptionEdit"));
  descEdit->setMaximumHeight(110);
  descEdit->setReadOnly(readOnly);
  infoForm->addRow(QStringLiteral("Description:"), descEdit);
  auto* createdByEdit = new QLineEdit(Utf8(working.createdBy), infoCard);
  createdByEdit->setFixedHeight(28);
  createdByEdit->setReadOnly(readOnly);
  infoForm->addRow(QStringLiteral("Created by:"), createdByEdit);
  auto* modifiedByEdit = new QLineEdit(Utf8(working.lastModifiedBy), infoCard);
  modifiedByEdit->setFixedHeight(28);
  modifiedByEdit->setReadOnly(readOnly);
  infoForm->addRow(QStringLiteral("Last modified by:"), modifiedByEdit);
  infoBody->addLayout(infoForm);
  infoOuter->addWidget(infoCard);
  infoOuter->addStretch(1);
  tabs->addTab(infoPage, QStringLiteral("Information"));

  // --- Marker ---
  auto* markerPage = new QWidget(&dialog);
  auto* markerGrid = new QHBoxLayout(markerPage);
  markerGrid->setContentsMargins(12, 12, 12, 12);
  markerGrid->setSpacing(12);
  auto* markerLeft = new QVBoxLayout;
  markerLeft->setSpacing(10);
  auto* markerRight = new QVBoxLayout;
  markerRight->setSpacing(10);
  markerGrid->addLayout(markerLeft, 1);
  markerGrid->addLayout(markerRight, 1);

  QVBoxLayout* typeBody = nullptr;
  auto* typeCard = MakeCard(markerPage, QStringLiteral("Marker"), &typeBody);
  auto* typeGroup = new QButtonGroup(&dialog);
  auto* pointRadio = new QRadioButton(QStringLiteral("Use AutoCAD POINT for marker"), typeCard);
  pointRadio->setObjectName(QStringLiteral("psMarkerPointRadio"));
  auto* customRadio = new QRadioButton(QStringLiteral("Use custom marker"), typeCard);
  customRadio->setObjectName(QStringLiteral("psMarkerCustomRadio"));
  auto* blockRadio = new QRadioButton(QStringLiteral("Use AutoCAD BLOCK symbol for marker"), typeCard);
  blockRadio->setObjectName(QStringLiteral("psMarkerBlockRadio"));
  typeGroup->addButton(pointRadio, 0);
  typeGroup->addButton(customRadio, 1);
  typeGroup->addButton(blockRadio, 2);
  for (auto* radio : {pointRadio, customRadio, blockRadio}) radio->setEnabled(!readOnly);
  typeBody->addWidget(pointRadio);
  typeBody->addWidget(customRadio);

  auto* customRow = new QHBoxLayout;
  customRow->setContentsMargins(22, 0, 0, 0);
  customRow->setSpacing(4);
  auto* shapeGroup = new QButtonGroup(&dialog);
  shapeGroup->setExclusive(true);
  std::array<QToolButton*, 5> shapeButtons{};
  for (unsigned i = 0; i < shapeButtons.size(); ++i) {
    auto* button = new QToolButton(typeCard);
    button->setObjectName(QStringLiteral("psCustomMarker%1").arg(i));
    button->setProperty("psMarkerTile", true);
    button->setCheckable(true);
    button->setIcon(CustomMarkerIcon(i, 0, dark));
    button->setIconSize(QSize(28, 28));
    button->setFixedSize(38, 38);
    button->setToolTip(QString::fromLatin1(kCustomMarkerNames[i]));
    shapeGroup->addButton(button, static_cast<int>(i));
    customRow->addWidget(button);
    shapeButtons[i] = button;
  }
  auto* overlaySep = new QFrame(typeCard);
  overlaySep->setFrameShape(QFrame::VLine);
  overlaySep->setFixedHeight(28);
  customRow->addSpacing(6);
  customRow->addWidget(overlaySep);
  customRow->addSpacing(6);
  auto makeOverlay = [&](const char* name, unsigned bit, const QString& tip) {
    auto* button = new QToolButton(typeCard);
    button->setObjectName(QString::fromLatin1(name));
    button->setProperty("psMarkerTile", true);
    button->setCheckable(true);
    button->setIcon(CustomMarkerIcon(1, bit, dark));
    button->setIconSize(QSize(28, 28));
    button->setFixedSize(38, 38);
    button->setToolTip(tip);
    customRow->addWidget(button);
    return button;
  };
  auto* squareButton = makeOverlay("psOverlaySquare", 2u, QStringLiteral("Square"));
  auto* circleButton = makeOverlay("psOverlayCircle", 1u, QStringLiteral("Circle"));
  customRow->addStretch(1);
  typeBody->addLayout(customRow);
  typeBody->addWidget(blockRadio);

  // Block symbols: the drawing's own blocks, GoSurvey's bundled symbol library, the user's symbol
  // folder, and files added with Browse. Library blocks are read on demand and copied into the
  // drawing on Apply.
  constexpr int kBlockNameRole = Qt::UserRole;
  constexpr int kBlockSourceRole = Qt::UserRole + 1;  // library file path; empty for the drawing
  constexpr int kLazyFileRole = Qt::UserRole + 2;     // a file node whose blocks are not read yet
  std::map<std::string, std::vector<CadBlockDefinition>> libraryCache;
  std::map<std::string, std::string> libraryErrors;  // why a library file could not be read
  std::string blockSource;  // where working.markerBlockName comes from; empty = the drawing
  const std::filesystem::path userSymbolDir = CadUserPointMarkerDir();
  auto libraryBlocks = [&](const std::string& path) -> const std::vector<CadBlockDefinition>* {
    auto found = libraryCache.find(path);
    if (found == libraryCache.end()) {
      std::vector<CadBlockDefinition> blocks;
      std::vector<std::string> log;
      if (!CadReadBlockLibraryFile(path, state.drawing.modelUnitsPerPlottedInch, &blocks, log)) {
        blocks.clear();
        libraryErrors[path] = log.empty() ? std::string("the file could not be read") : log.back();
      }
      found = libraryCache.emplace(path, std::move(blocks)).first;
    }
    return &found->second;
  };

  auto* blockTree = new QTreeWidget(typeCard);
  blockTree->setObjectName(QStringLiteral("psBlockTree"));
  blockTree->setHeaderHidden(true);
  blockTree->setMinimumHeight(150);
  blockTree->setUniformRowHeights(true);
  auto addGroup = [&](const QString& title) {
    auto* group = new QTreeWidgetItem(blockTree, {title});
    group->setFlags(Qt::ItemIsEnabled);
    QFont font = group->font(0);
    font.setBold(true);
    group->setFont(0, font);
    return group;
  };
  auto addBlockItem = [&](QTreeWidgetItem* parent, const QString& name, const std::string& source) {
    auto* item = new QTreeWidgetItem(parent, {name});
    item->setData(0, kBlockNameRole, name);
    item->setData(0, kBlockSourceRole, Utf8(source));
    return item;
  };
  // A multi-block file: listed collapsed, read when first expanded.
  auto addLazyFile = [&](QTreeWidgetItem* parent, const QString& label, const std::string& path) {
    auto* file = new QTreeWidgetItem(parent, {label});
    file->setFlags(Qt::ItemIsEnabled);
    file->setData(0, kLazyFileRole, Utf8(path));
    file->setToolTip(0, Utf8(path));
    file->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
    return file;
  };
  auto fillLazyFile = [&](QTreeWidgetItem* file) {
    const QString path = file->data(0, kLazyFileRole).toString();
    if (path.isEmpty()) return;
    file->setData(0, kLazyFileRole, QVariant());
    const auto* blocks = libraryBlocks(StdUtf8(path));
    std::vector<QString> names;
    for (const auto& definition : *blocks)
      if (CadBlockListedAsSymbol(definition)) names.push_back(Utf8(definition.name));
    std::sort(names.begin(), names.end(), [](const QString& a, const QString& b) {
      return a.compare(b, Qt::CaseInsensitive) < 0;
    });
    for (const auto& name : names) addBlockItem(file, name, StdUtf8(path));
    if (names.empty()) {
      const auto error = libraryErrors.find(StdUtf8(path));
      const QString text = error == libraryErrors.end() ? QStringLiteral("(no blocks)")
                                                        : QStringLiteral("(could not read: %1)").arg(Utf8(error->second));
      auto* none = new QTreeWidgetItem(file, {text});
      none->setFlags(Qt::NoItemFlags);
      none->setToolTip(0, text);
    }
    file->setChildIndicatorPolicy(QTreeWidgetItem::DontShowIndicatorWhenChildless);
  };
  {
    auto* drawingGroup = addGroup(QStringLiteral("This Drawing"));
    std::vector<QString> names;
    for (const auto& definition : state.drawing.blockDefs)
      if (CadBlockListedAsSymbol(definition)) names.push_back(Utf8(definition.name));
    std::sort(names.begin(), names.end(), [](const QString& a, const QString& b) {
      return a.compare(b, Qt::CaseInsensitive) < 0;
    });
    for (const auto& name : names) addBlockItem(drawingGroup, name, {});
    if (names.empty()) {
      auto* none = new QTreeWidgetItem(drawingGroup, {QStringLiteral("(no blocks in this drawing)")});
      none->setFlags(Qt::NoItemFlags);
    }
    drawingGroup->setExpanded(true);

    std::map<std::string, QTreeWidgetItem*> categories;
    const auto files = CadPointMarkerLibraryFilesIn(CadBundledPointMarkerDir(), userSymbolDir);
    for (const auto& file : files) {
      QTreeWidgetItem*& group = categories[file.category];
      if (group == nullptr) group = addGroup(Utf8(file.category));
      if (file.singleSymbol)
        addBlockItem(group, Utf8(file.label), file.pathUtf8);
      else
        addLazyFile(group, Utf8(file.label), file.pathUtf8);
    }
  }
  QTreeWidgetItem* browsedGroup = nullptr;
  QObject::connect(blockTree, &QTreeWidget::itemExpanded, &dialog, [&](QTreeWidgetItem* item) { fillLazyFile(item); });

  auto* blockButtons = new QHBoxLayout;
  blockButtons->setSpacing(6);
  auto* browseButton = new QPushButton(QStringLiteral("Browse..."), typeCard);
  browseButton->setObjectName(QStringLiteral("psBlockBrowse"));
  browseButton->setToolTip(QStringLiteral("Add blocks from a DWG or DXF file"));
  browseButton->setEnabled(!readOnly);
  auto* symbolFolderButton = new QPushButton(QStringLiteral("Open Symbols Folder"), typeCard);
  symbolFolderButton->setObjectName(QStringLiteral("psBlockOpenFolder"));
  symbolFolderButton->setToolTip(QStringLiteral("DWG and DXF files placed here list under User Symbols"));
  symbolFolderButton->setEnabled(!userSymbolDir.empty());
  blockButtons->addWidget(browseButton);
  blockButtons->addWidget(symbolFolderButton);
  blockButtons->addStretch(1);

  auto* blockListBox = new QVBoxLayout;
  blockListBox->setContentsMargins(22, 0, 0, 0);
  blockListBox->setSpacing(6);
  blockListBox->addWidget(blockTree, 1);
  blockListBox->addLayout(blockButtons);
  typeBody->addLayout(blockListBox, 1);
  markerLeft->addWidget(typeCard, 1);

  QVBoxLayout* rotationBody = nullptr;
  auto* rotationCard = MakeCard(markerPage, QStringLiteral("Marker rotation angle"), &rotationBody);
  auto* rotationSpin = MakeSpin(rotationCard, -360.0, 360.0, 4, 15.0, QStringLiteral(" (d)"), readOnly);
  rotationSpin->setObjectName(QStringLiteral("psRotationSpin"));
  rotationBody->addWidget(rotationSpin);
  markerLeft->addWidget(rotationCard);

  QVBoxLayout* sizeBody = nullptr;
  auto* sizeCard = MakeCard(markerPage, QStringLiteral("Size"), &sizeBody);
  auto* sizeGrid = new QGridLayout;
  sizeGrid->setHorizontalSpacing(8);
  sizeGrid->setVerticalSpacing(6);
  sizeGrid->addWidget(new QLabel(QStringLiteral("Options:"), sizeCard), 0, 0);
  auto* sizeUnitLabel = new QLabel(sizeCard);
  sizeGrid->addWidget(sizeUnitLabel, 0, 1);
  auto* sizeCombo = new QComboBox(sizeCard);
  sizeCombo->setObjectName(QStringLiteral("psSizeOptionCombo"));
  for (const auto& row : kSizeOptions) sizeCombo->addItem(QString::fromLatin1(row.label));
  sizeCombo->setEnabled(!readOnly);
  sizeGrid->addWidget(sizeCombo, 1, 0);
  auto* sizeSpin = MakeSpin(sizeCard, 0.0001, 1.0e6, 4, 0.01, QString(), readOnly);
  sizeSpin->setObjectName(QStringLiteral("psSizeSpin"));
  sizeGrid->addWidget(sizeSpin, 1, 1);
  sizeGrid->setColumnStretch(0, 3);
  sizeGrid->setColumnStretch(1, 2);
  sizeBody->addLayout(sizeGrid);
  auto* fixedLabel = new QLabel(QStringLiteral("Fixed Scale"), sizeCard);
  sizeBody->addWidget(fixedLabel);
  auto* fixedRow = new QGridLayout;
  std::array<SelectAllDoubleSpinBox*, 3> fixedSpins{};
  for (int axis = 0; axis < 3; ++axis) {
    fixedRow->addWidget(new QLabel(QString(QChar('X' + axis)) + QStringLiteral(":"), sizeCard), 0, axis);
    fixedSpins[axis] = MakeSpin(sizeCard, -1.0e6, 1.0e6, 4, 0.1, QString(), readOnly);
    fixedSpins[axis]->setObjectName(QStringLiteral("psFixedScale%1").arg(QChar('X' + axis)));
    fixedRow->addWidget(fixedSpins[axis], 1, axis);
  }
  sizeBody->addLayout(fixedRow);
  markerRight->addWidget(sizeCard);

  QVBoxLayout* previewBody = nullptr;
  auto* previewCard = MakeCard(markerPage, QStringLiteral("Preview"), &previewBody);
  auto* preview = new PointStylePreview(previewCard);
  preview->setObjectName(QStringLiteral("psPreview"));
  previewBody->addWidget(preview, 1);
  markerRight->addWidget(previewCard, 1);

  QVBoxLayout* orientBody = nullptr;
  auto* orientCard = MakeCard(markerPage, QStringLiteral("Orientation Reference"), &orientBody);
  auto* orientCombo = new QComboBox(orientCard);
  orientCombo->setObjectName(QStringLiteral("psOrientationCombo"));
  for (const char* name : kOrientationNames) orientCombo->addItem(QString::fromLatin1(name));
  orientCombo->setEnabled(!readOnly);
  orientBody->addWidget(orientCombo);
  markerRight->addWidget(orientCard);
  tabs->addTab(markerPage, QStringLiteral("Marker"));

  // --- 3D Geometry ---
  auto* geometryPage = new QWidget(&dialog);
  auto* geometryLayout = new QVBoxLayout(geometryPage);
  geometryLayout->setContentsMargins(12, 12, 12, 12);
  auto* geometryTree = MakePropertyTree(geometryPage, "psGeometryTree");
  geometryTree->setColumnWidth(0, 240);
  auto* geometryCat = AddCategoryRow(geometryTree, QStringLiteral("3D Geometry"), dark);
  auto* displayModeCombo = new QComboBox(geometryTree);
  displayModeCombo->setObjectName(QStringLiteral("psDisplayModeCombo"));
  for (const char* name : kDisplayModeNames) displayModeCombo->addItem(QString::fromLatin1(name));
  displayModeCombo->setEnabled(!readOnly);
  AddPropRow(geometryCat, QStringLiteral("Point Display Mode"), displayModeCombo);
  auto* elevationSpin = MakeSpin(geometryTree, -1.0e7, 1.0e7, 3, 1.0, QString(), readOnly);
  elevationSpin->setObjectName(QStringLiteral("psPointElevationSpin"));
  AddPropRow(geometryCat, QStringLiteral("Point Elevation"), elevationSpin);
  auto* scaleFactorSpin = MakeSpin(geometryTree, -1.0e4, 1.0e4, 3, 0.1, QString(), readOnly);
  scaleFactorSpin->setObjectName(QStringLiteral("psScaleFactorSpin"));
  AddPropRow(geometryCat, QStringLiteral("Scale Factor"), scaleFactorSpin);
  geometryLayout->addWidget(geometryTree, 1);
  tabs->addTab(geometryPage, QStringLiteral("3D Geometry"));

  // --- Display ---
  auto* displayPage = new QWidget(&dialog);
  auto* displayLayout = new QVBoxLayout(displayPage);
  displayLayout->setContentsMargins(12, 12, 12, 12);
  displayLayout->setSpacing(8);
  displayLayout->addWidget(new QLabel(QStringLiteral("View Direction:"), displayPage));
  auto* viewCombo = new QComboBox(displayPage);
  viewCombo->setObjectName(QStringLiteral("psViewDirectionCombo"));
  for (const char* name : kViewNames) viewCombo->addItem(QString::fromLatin1(name));
  viewCombo->setMaximumWidth(260);
  displayLayout->addWidget(viewCombo);
  displayLayout->addWidget(new QLabel(QStringLiteral("Component display:"), displayPage));
  auto* displayTable = new QTreeWidget(displayPage);
  displayTable->setObjectName(QStringLiteral("psDisplayTable"));
  displayTable->setProperty("gsStyleDialog", true);
  displayTable->setRootIsDecorated(false);
  displayTable->setSelectionMode(QAbstractItemView::NoSelection);
  displayTable->setFocusPolicy(Qt::NoFocus);
  displayTable->setHeaderLabels({QStringLiteral("Component"), QStringLiteral("Visible"), QStringLiteral("Layer"),
                                 QStringLiteral("Color"), QStringLiteral("Linetype"), QStringLiteral("LT Scale"),
                                 QStringLiteral("Lineweight"), QStringLiteral("Plot Style")});
  displayTable->header()->setStretchLastSection(true);
  const int columnWidths[] = {100, 64, 150, 120, 120, 90, 110};
  for (int c = 0; c < 7; ++c) displayTable->setColumnWidth(c, columnWidths[c]);
  displayLayout->addWidget(displayTable, 1);

  struct ComponentRow {
    QCheckBox* visible = nullptr;
    QComboBox* layer = nullptr;
    QPushButton* color = nullptr;
    QComboBox* linetype = nullptr;
    SelectAllDoubleSpinBox* ltScale = nullptr;
    QComboBox* lineweight = nullptr;
  };
  std::array<ComponentRow, 2> componentRows{};
  auto addCell = [&](QTreeWidgetItem* row, int column, QWidget* editor) {
    auto* cell = new QWidget(displayTable);
    auto* lay = new QHBoxLayout(cell);
    lay->setContentsMargins(3, 2, 3, 2);
    lay->addWidget(editor, 1);
    displayTable->setItemWidget(row, column, cell);
  };
  for (int r = 0; r < 2; ++r) {
    auto* row = new QTreeWidgetItem(displayTable, {r == 0 ? QStringLiteral("Marker") : QStringLiteral("Label")});
    row->setSizeHint(0, QSize(0, 32));
    row->setForeground(7, QColor(139, 153, 167));
    row->setText(7, QStringLiteral("ByBlock"));
    row->setToolTip(7, QStringLiteral("Plot styles are not used by GoSurvey."));
    ComponentRow& ui = componentRows[r];
    const QString prefix = r == 0 ? QStringLiteral("psMarker") : QStringLiteral("psLabel");
    ui.visible = new QCheckBox(displayTable);
    ui.visible->setObjectName(prefix + QStringLiteral("Visible"));
    ui.visible->setEnabled(!readOnly);
    addCell(row, 1, ui.visible);
    ui.layer = new QComboBox(displayTable);
    ui.layer->setObjectName(prefix + QStringLiteral("Layer"));
    ui.layer->setEditable(true);
    ui.layer->addItem(QStringLiteral("0"));
    for (const auto& layer : state.drawing.drawingLayerTable)
      if (layer.name != "0") ui.layer->addItem(Utf8(layer.name));
    ui.layer->setEnabled(!readOnly);
    addCell(row, 2, ui.layer);
    ui.color = new QPushButton(displayTable);
    ui.color->setObjectName(QStringLiteral("lscColorBtn"));
    ui.color->setEnabled(!readOnly);
    addCell(row, 3, ui.color);
    ui.linetype = new QComboBox(displayTable);
    ui.linetype->setObjectName(prefix + QStringLiteral("Linetype"));
    ui.linetype->setEditable(true);
    ui.linetype->addItems({QStringLiteral("ByLayer"), QStringLiteral("ByBlock"), QStringLiteral("Continuous")});
    for (const auto& linetype : state.drawing.linetypes)
      if (ui.linetype->findText(Utf8(linetype.name), Qt::MatchFixedString) < 0) ui.linetype->addItem(Utf8(linetype.name));
    ui.linetype->setEnabled(!readOnly);
    addCell(row, 4, ui.linetype);
    ui.ltScale = MakeSpin(displayTable, 0.0001, 1.0e4, 4, 0.1, QString(), readOnly);
    ui.ltScale->setObjectName(prefix + QStringLiteral("LtScale"));
    addCell(row, 5, ui.ltScale);
    ui.lineweight = new QComboBox(displayTable);
    ui.lineweight->setObjectName(prefix + QStringLiteral("Lineweight"));
    for (const int weight : kLineweights) ui.lineweight->addItem(LineweightLabel(weight), weight);
    ui.lineweight->setEnabled(!readOnly);
    addCell(row, 6, ui.lineweight);
  }
  tabs->addTab(displayPage, QStringLiteral("Display"));

  // --- Summary ---
  auto* summaryPage = new QWidget(&dialog);
  auto* summaryLayout = new QVBoxLayout(summaryPage);
  summaryLayout->setContentsMargins(12, 12, 12, 12);
  auto* summaryTree = MakePropertyTree(summaryPage, "psSummaryTree");
  summaryTree->setColumnWidth(0, 240);
  summaryLayout->addWidget(summaryTree, 1);
  tabs->addTab(summaryPage, QStringLiteral("Summary"));
  const int summaryTabIndex = tabs->count() - 1;

  // --- Footer ---
  auto* footerDivider = new QFrame(&dialog);
  footerDivider->setObjectName(QStringLiteral("lscDivider"));
  root->addWidget(footerDivider);
  auto* buttons = new QHBoxLayout;
  buttons->setContentsMargins(2, 2, 2, 0);
  buttons->setSpacing(8);
  auto* footerHint = new QLabel(readOnly ? QStringLiteral("Drawing is read-only — style changes cannot be saved.")
                                         : QStringLiteral("Applies live to all survey points using this point style."),
                                &dialog);
  footerHint->setObjectName(QStringLiteral("lscFooterHint"));
  buttons->addWidget(footerHint);
  buttons->addStretch(1);
  auto* okBtn = new QPushButton(QStringLiteral("OK"), &dialog);
  okBtn->setObjectName(QStringLiteral("lscOkButton"));
  okBtn->setDefault(true);
  auto* cancelBtn = new QPushButton(QStringLiteral("Cancel"), &dialog);
  cancelBtn->setObjectName(QStringLiteral("lscCancelButton"));
  auto* applyBtn = new QPushButton(QStringLiteral("Apply"), &dialog);
  applyBtn->setObjectName(QStringLiteral("lscApplyButton"));
  okBtn->setEnabled(!readOnly);
  applyBtn->setEnabled(!readOnly);
  buttons->addWidget(okBtn);
  buttons->addWidget(cancelBtn);
  buttons->addWidget(applyBtn);
  root->addLayout(buttons);

  // --- State -> controls ---
  auto currentView = [&]() { return static_cast<SurveyPointStyleView>(std::clamp(viewCombo->currentIndex(), 0, 2)); };
  auto componentFor = [&](int row) -> SurveyPointStyleComponent& {
    const auto view = currentView();
    return working.displayComponents[row == 0 ? SurveyPointStyleMarkerComponent(view)
                                              : SurveyPointStyleLabelComponent(view)];
  };
  auto loadDisplayRows = [&]() {
    for (int r = 0; r < 2; ++r) {
      const SurveyPointStyleComponent& component = componentFor(r);
      ComponentRow& ui = componentRows[r];
      const QSignalBlocker b0(ui.visible), b1(ui.layer), b2(ui.linetype), b3(ui.ltScale), b4(ui.lineweight);
      ui.visible->setChecked(component.visible);
      SetComboByTextInsensitive(ui.layer, component.layer.empty() ? std::string("0") : component.layer);
      UpdateColorButton(ui.color, component.color);
      SetComboByTextInsensitive(ui.linetype, component.linetype);
      ui.ltScale->setValue(component.linetypeScale);
      const int weightIndex = ui.lineweight->findData(component.lineweight);
      ui.lineweight->setCurrentIndex(weightIndex >= 0 ? weightIndex : ui.lineweight->findData(-2));
    }
  };
  auto syncMarkerEnables = [&]() {
    const bool custom = working.markerType == 1;
    for (auto* button : shapeButtons) button->setEnabled(!readOnly && custom);
    squareButton->setEnabled(!readOnly && custom);
    circleButton->setEnabled(!readOnly && custom);
    blockTree->setEnabled(working.markerType == 2);
    browseButton->setEnabled(!readOnly && working.markerType == 2);
    const auto option = static_cast<SurveyPointMarkerSizeOption>(working.markerSizeType);
    for (auto* spin : fixedSpins) spin->setEnabled(!readOnly && option == SurveyPointMarkerSizeOption::FixedScale);
    fixedLabel->setEnabled(option == SurveyPointMarkerSizeOption::FixedScale);
    elevationSpin->setEnabled(!readOnly && working.markerDisplay3dType == 1);
    scaleFactorSpin->setEnabled(!readOnly && working.markerDisplay3dType == 2);
  };
  auto loadSize = [&]() {
    const QSignalBlocker block(sizeSpin);
    const char* unit = "inches";
    for (const auto& row : kSizeOptions)
      if (static_cast<unsigned>(row.option) == working.markerSizeType) unit = row.unit;
    sizeUnitLabel->setText(QString::fromLatin1(unit));
    sizeSpin->setSuffix(working.markerSizeType == static_cast<unsigned>(SurveyPointMarkerSizeOption::RelativeToScreen)
                            ? QStringLiteral(" %")
                            : working.markerSizeType == static_cast<unsigned>(SurveyPointMarkerSizeOption::AbsoluteUnits)
                                  ? QString()
                                  : QStringLiteral("\""));
    sizeSpin->setValue(SizeValue(working));
  };
  // The blocks the marker draws from: the drawing's when it has the block (as the viewport will),
  // otherwise the library file it was picked from.
  auto markerBlocks = [&]() -> const std::vector<CadBlockDefinition>* {
    if (blockSource.empty() || CadBlockFindDef(state.drawing.blockDefs, working.markerBlockName) >= 0)
      return &state.drawing.blockDefs;
    return libraryBlocks(blockSource);
  };
  auto refreshPreview = [&]() { preview->SetStyle(working, markerBlocks()); };
  auto firstBlockItem = [&]() -> QTreeWidgetItem* {
    for (QTreeWidgetItemIterator it(blockTree); *it; ++it)
      if ((*it)->data(0, kBlockNameRole).isValid()) return *it;
    return nullptr;
  };

  {
    const QSignalBlocker b0(typeGroup), b1(shapeGroup), b2(squareButton), b3(circleButton), b4(sizeCombo),
        b5(rotationSpin), b6(orientCombo), b7(displayModeCombo), b8(elevationSpin), b9(scaleFactorSpin),
        b10(blockTree);
    if (auto* button = typeGroup->button(static_cast<int>(std::min(working.markerType, 2u)))) button->setChecked(true);
    if (auto* button = shapeGroup->button(static_cast<int>(std::min(working.customMarker, 4u)))) button->setChecked(true);
    squareButton->setChecked((working.markerOverlay & 2u) != 0);
    circleButton->setChecked((working.markerOverlay & 1u) != 0);
    for (int i = 0; i < static_cast<int>(kSizeOptions.size()); ++i)
      if (static_cast<unsigned>(kSizeOptions[static_cast<std::size_t>(i)].option) == working.markerSizeType)
        sizeCombo->setCurrentIndex(i);
    for (int axis = 0; axis < 3; ++axis) {
      const QSignalBlocker block(fixedSpins[axis]);
      fixedSpins[axis]->setValue(working.markerFixedScale[static_cast<std::size_t>(axis)]);
    }
    rotationSpin->setValue(working.markerRotationRad * 180.0 / kPi);
    orientCombo->setCurrentIndex(static_cast<int>(std::min(working.markerOrientation, 2u)));
    displayModeCombo->setCurrentIndex(static_cast<int>(std::min(working.markerDisplay3dType, 2u)));
    elevationSpin->setValue(working.markerElevation);
    scaleFactorSpin->setValue(working.markerScaleFactor);
    // The style's block is the drawing's. List it there even if the drawing lacks it, so it shows.
    if (!working.markerBlockName.empty()) {
      QTreeWidgetItem* drawingGroup = blockTree->topLevelItem(0);
      QTreeWidgetItem* match = nullptr;
      for (int i = 0; i < drawingGroup->childCount() && match == nullptr; ++i)
        if (drawingGroup->child(i)->data(0, kBlockNameRole).toString().compare(
                Utf8(working.markerBlockName), Qt::CaseInsensitive) == 0)
          match = drawingGroup->child(i);
      if (match == nullptr) {
        match = addBlockItem(drawingGroup, Utf8(working.markerBlockName), {});
        match->setToolTip(0, QStringLiteral("This block is not defined in the drawing."));
      }
      blockTree->setCurrentItem(match);
    }
  }
  loadSize();
  loadDisplayRows();
  syncMarkerEnables();
  refreshPreview();

  auto validateName = [&]() -> bool {
    const std::string problem =
        SurveyPointStyleNameProblem(state.drawing.surveyPointStyles, StdUtf8(nameEdit->text()), committedName);
    validationLabel->setText(Utf8(problem));
    validationLabel->setVisible(!problem.empty());
    if (!readOnly) {
      okBtn->setEnabled(problem.empty());
      applyBtn->setEnabled(problem.empty());
    }
    return problem.empty();
  };

  auto refreshSummary = [&]() {
    summaryTree->clear();
    auto addRow = [&](QTreeWidgetItem* parent, const QString& property, const QString& value) {
      auto* row = new QTreeWidgetItem(parent, {property, value});
      row->setFlags(Qt::ItemIsEnabled);
      row->setSizeHint(0, QSize(0, 27));
      row->setForeground(1, dark ? QColor(200, 212, 224) : QColor(42, 52, 64));
    };
    auto* info = AddCategoryRow(summaryTree, QStringLiteral("Information"), dark);
    addRow(info, QStringLiteral("Name"), nameEdit->text());
    addRow(info, QStringLiteral("Description"),
           descEdit->toPlainText().isEmpty() ? QStringLiteral("—") : descEdit->toPlainText());
    addRow(info, QStringLiteral("Created by"), createdByEdit->text());
    addRow(info, QStringLiteral("Last modified by"),
           modifiedByEdit->text().isEmpty() ? QStringLiteral("—") : modifiedByEdit->text());
    auto* marker = AddCategoryRow(summaryTree, QStringLiteral("Marker"), dark);
    const QString type = working.markerType == 0 ? QStringLiteral("AutoCAD POINT")
                         : working.markerType == 2 ? QStringLiteral("AutoCAD BLOCK symbol")
                                                   : QStringLiteral("Custom marker");
    addRow(marker, QStringLiteral("Marker type"), type);
    if (working.markerType == 1) {
      QString shape = QString::fromLatin1(kCustomMarkerNames[std::min(working.customMarker, 4u)]);
      if ((working.markerOverlay & 2u) != 0) shape += QStringLiteral(" + square");
      if ((working.markerOverlay & 1u) != 0) shape += QStringLiteral(" + circle");
      addRow(marker, QStringLiteral("Custom marker style"), shape);
    }
    if (working.markerType == 2)
      addRow(marker, QStringLiteral("Block name"),
             working.markerBlockName.empty() ? QStringLiteral("—") : Utf8(working.markerBlockName));
    addRow(marker, QStringLiteral("Size options"), sizeCombo->currentText());
    addRow(marker, QStringLiteral("Size"), sizeSpin->text());
    if (working.markerSizeType == static_cast<unsigned>(SurveyPointMarkerSizeOption::FixedScale))
      addRow(marker, QStringLiteral("Fixed scale"),
             QStringLiteral("%1, %2, %3")
                 .arg(working.markerFixedScale[0])
                 .arg(working.markerFixedScale[1])
                 .arg(working.markerFixedScale[2]));
    addRow(marker, QStringLiteral("Marker rotation angle"), rotationSpin->text());
    addRow(marker, QStringLiteral("Orientation reference"), orientCombo->currentText());
    auto* geometry = AddCategoryRow(summaryTree, QStringLiteral("3D Geometry"), dark);
    addRow(geometry, QStringLiteral("Point display mode"), displayModeCombo->currentText());
    addRow(geometry, QStringLiteral("Point elevation"), QString::number(working.markerElevation, 'f', 3));
    addRow(geometry, QStringLiteral("Scale factor"), QString::number(working.markerScaleFactor, 'f', 3));
    auto* display = AddCategoryRow(summaryTree, QStringLiteral("Display"), dark);
    for (const auto view : {SurveyPointStyleView::Plan, SurveyPointStyleView::Model, SurveyPointStyleView::Section}) {
      const QString viewName = QString::fromLatin1(kViewNames[static_cast<std::size_t>(view)]);
      const auto& m = working.displayComponents[SurveyPointStyleMarkerComponent(view)];
      const auto& l = working.displayComponents[SurveyPointStyleLabelComponent(view)];
      addRow(display, viewName + QStringLiteral(" marker"),
             BoolLabel(m.visible) + QStringLiteral(" · ") + Utf8(m.layer.empty() ? "0" : m.layer) +
                 QStringLiteral(" · ") + Utf8(NormalizeColorDisplay(m.color)));
      addRow(display, viewName + QStringLiteral(" label"),
             BoolLabel(l.visible) + QStringLiteral(" · ") + Utf8(l.layer.empty() ? "0" : l.layer) +
                 QStringLiteral(" · ") + Utf8(NormalizeColorDisplay(l.color)));
    }
  };

  // --- Controls -> state ---
  QObject::connect(nameEdit, &QLineEdit::textChanged, &dialog, [&](const QString& text) {
    dialog.setWindowTitle(QStringLiteral("Point Style - ") + text.trimmed());
    validateName();
  });
  QObject::connect(typeGroup, &QButtonGroup::idClicked, &dialog, [&](int id) {
    working.markerType = static_cast<unsigned>(id);
    if (id == 2 && working.markerBlockName.empty())
      if (QTreeWidgetItem* first = firstBlockItem()) blockTree->setCurrentItem(first);
    syncMarkerEnables();
    refreshPreview();
  });
  QObject::connect(shapeGroup, &QButtonGroup::idClicked, &dialog, [&](int id) {
    working.customMarker = static_cast<unsigned>(id);
    refreshPreview();
  });
  auto setOverlay = [&](unsigned bit, bool on) {
    working.markerOverlay = on ? (working.markerOverlay | bit) : (working.markerOverlay & ~bit);
    refreshPreview();
  };
  QObject::connect(squareButton, &QToolButton::toggled, &dialog, [&](bool on) { setOverlay(2u, on); });
  QObject::connect(circleButton, &QToolButton::toggled, &dialog, [&](bool on) { setOverlay(1u, on); });
  QObject::connect(blockTree, &QTreeWidget::currentItemChanged, &dialog, [&](QTreeWidgetItem* item, QTreeWidgetItem*) {
    if (item == nullptr || !item->data(0, kBlockNameRole).isValid()) return;
    working.markerBlockName = StdUtf8(item->data(0, kBlockNameRole).toString());
    blockSource = StdUtf8(item->data(0, kBlockSourceRole).toString());
    refreshPreview();
  });
  QObject::connect(browseButton, &QPushButton::clicked, &dialog, [&]() {
    const QString path = QFileDialog::getOpenFileName(&dialog, QStringLiteral("Select Block Symbol File"), QString(),
                                                      QStringLiteral("Drawings (*.dwg *.dxf)"));
    if (path.isEmpty()) return;
    if (browsedGroup == nullptr) browsedGroup = addGroup(QStringLiteral("Browsed Files"));
    browsedGroup->setExpanded(true);
    auto* file = addLazyFile(browsedGroup, QFileInfo(path).completeBaseName(), StdUtf8(path));
    file->setExpanded(true);  // reads the file
    if (file->childCount() > 0 && file->child(0)->data(0, kBlockNameRole).isValid())
      blockTree->setCurrentItem(file->child(0));
    blockTree->scrollToItem(file);
  });
  QObject::connect(symbolFolderButton, &QPushButton::clicked, &dialog, [&]() {
    std::error_code ec;
    std::filesystem::create_directories(userSymbolDir, ec);
    QDesktopServices::openUrl(QUrl::fromLocalFile(Utf8(userSymbolDir.u8string())));
  });
  QObject::connect(rotationSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), &dialog, [&](double degrees) {
    working.markerRotationRad = degrees * kPi / 180.0;
    refreshPreview();
  });
  QObject::connect(sizeCombo, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, [&](int index) {
    if (index < 0 || index >= static_cast<int>(kSizeOptions.size())) return;
    working.markerSizeType = static_cast<unsigned>(kSizeOptions[static_cast<std::size_t>(index)].option);
    // Screen-relative and absolute sizes start from Civil 3D's defaults when they have none yet.
    if (working.markerSize <= 0.0 &&
        working.markerSizeType == static_cast<unsigned>(SurveyPointMarkerSizeOption::RelativeToScreen))
      working.markerSize = 5.0;
    if (working.markerSize <= 0.0 &&
        working.markerSizeType == static_cast<unsigned>(SurveyPointMarkerSizeOption::AbsoluteUnits))
      working.markerSize = 1.0;
    loadSize();
    syncMarkerEnables();
  });
  QObject::connect(sizeSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), &dialog,
                   [&](double value) { SetSizeValue(working, value); });
  for (int axis = 0; axis < 3; ++axis)
    QObject::connect(fixedSpins[axis], qOverload<double>(&QDoubleSpinBox::valueChanged), &dialog,
                     [&, axis](double value) { working.markerFixedScale[static_cast<std::size_t>(axis)] = value; });
  QObject::connect(orientCombo, qOverload<int>(&QComboBox::currentIndexChanged), &dialog,
                   [&](int index) { working.markerOrientation = static_cast<unsigned>(std::max(index, 0)); });
  QObject::connect(displayModeCombo, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, [&](int index) {
    working.markerDisplay3dType = static_cast<unsigned>(std::max(index, 0));
    syncMarkerEnables();
  });
  QObject::connect(elevationSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), &dialog,
                   [&](double value) { working.markerElevation = value; });
  QObject::connect(scaleFactorSpin, qOverload<double>(&QDoubleSpinBox::valueChanged), &dialog,
                   [&](double value) { working.markerScaleFactor = value; });
  QObject::connect(viewCombo, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, [&](int) { loadDisplayRows(); });
  for (int r = 0; r < 2; ++r) {
    ComponentRow& ui = componentRows[r];
    QObject::connect(ui.visible, &QCheckBox::toggled, &dialog, [&, r](bool on) {
      componentFor(r).visible = on;
      refreshPreview();
    });
    QObject::connect(ui.layer, &QComboBox::currentTextChanged, &dialog,
                     [&, r](const QString& text) { componentFor(r).layer = StdUtf8(text.trimmed()); });
    QObject::connect(ui.color, &QPushButton::clicked, &dialog, [&, r]() {
      std::string storage = componentFor(r).color.empty() ? std::string("ByLayer") : componentFor(r).color;
      if (!EditorWindow::PickCadColor(&dialog, QStringLiteral("Select Color"), &storage, true)) return;
      componentFor(r).color = storage;
      UpdateColorButton(componentRows[r].color, storage);
      refreshPreview();
    });
    QObject::connect(ui.linetype, &QComboBox::currentTextChanged, &dialog,
                     [&, r](const QString& text) { componentFor(r).linetype = StdUtf8(text.trimmed()); });
    QObject::connect(ui.ltScale, qOverload<double>(&QDoubleSpinBox::valueChanged), &dialog,
                     [&, r](double value) { componentFor(r).linetypeScale = value; });
    QObject::connect(ui.lineweight, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, [&, r](int index) {
      if (index >= 0) componentFor(r).lineweight = componentRows[r].lineweight->itemData(index).toInt();
    });
  }
  QObject::connect(tabs, &QTabWidget::currentChanged, &dialog, [&](int index) {
    if (index == summaryTabIndex) refreshSummary();
  });

  // --- Apply ---
  auto styleFromDialog = [&]() {
    SurveyPointStyleDefinition stored = working;
    stored.name = StdUtf8(nameEdit->text());
    stored.description = StdUtf8(descEdit->toPlainText());
    stored.createdBy = StdUtf8(createdByEdit->text().trimmed());
    stored.lastModifiedBy = StdUtf8(modifiedByEdit->text().trimmed());
    FinalizeEditedSurveyPointStyle(stored);
    return stored;
  };
  auto lastApplied = styleFromDialog();

  auto applyToDrawing = [&]() -> bool {
    if (readOnly || !validateName()) return false;
    SurveyPointStyleDefinition stored = styleFromDialog();

    auto& styles = state.drawing.surveyPointStyles;
    const auto existing = committedName.empty()
        ? styles.end()
        : std::find_if(styles.begin(), styles.end(),
                       [&](const SurveyPointStyleDefinition& s) { return s.name == committedName; });
    auto& drawingBlocks = state.drawing.blockDefs;
    std::optional<std::vector<CadBlockDefinition>> importedBlocks;
    if (stored.markerType == 2 && CadBlockFindDef(drawingBlocks, stored.markerBlockName) < 0) {
      // An existing style may retain its unresolved reference when editing other settings.
      const bool keptMissing = blockSource.empty() && existing != styles.end() &&
                               existing->markerType == 2 && existing->markerBlockName == stored.markerBlockName;
      QString problem;
      if (stored.markerBlockName.empty() && !keptMissing) {
        problem = QStringLiteral("Choose a block for the marker.");
      } else if (!keptMissing) {
        if (!blockSource.empty())
          importedBlocks = CadBlocksForMarkerImport(drawingBlocks, *libraryBlocks(blockSource), stored.markerBlockName);
        if (!importedBlocks)
          problem = QStringLiteral("Block \"%1\" could not be read from its symbol file. Choose another block.")
                        .arg(Utf8(stored.markerBlockName));
      }
      if (!problem.isEmpty()) {
        tabs->setCurrentWidget(markerPage);
        QMessageBox::warning(&dialog, QStringLiteral("Point Style"), problem);
        return false;
      }
    }

    // Nothing changed since the last Apply (or since opening): no second undo step.
    if (existing != styles.end() && !importedBlocks && SurveyPointStylesIdentical(lastApplied, stored)) return true;
    PushUndoSnapshot(state, existing == styles.end() ? "Create point style" : "Edit point style");
    if (importedBlocks)
      for (auto& block : *importedBlocks) drawingBlocks.push_back(std::move(block));
    if (existing == styles.end())
      styles.push_back(stored);
    else
      *existing = stored;
    if (!committedName.empty())
      (void)ReassignSurveyPointStyle(state.drawing.surveyPoints, state.drawing.pointGroups, committedName, stored.name);
    committedName = stored.name;
    lastApplied = stored;

    // Labels sit beside the marker and take its layer and colour, so points using this style relabel.
    std::vector<char> selectedMask(state.drawing.surveyPoints.size(), 0);
    for (const int index : state.selectedSurveyPointIndices)
      if (index >= 0 && static_cast<std::size_t>(index) < selectedMask.size())
        selectedMask[static_cast<std::size_t>(index)] = 1;
    std::vector<std::size_t> pointsToSync;
    for (std::size_t i = 0; i < state.drawing.surveyPoints.size(); ++i) {
      SurveyPoint& point = state.drawing.surveyPoints[i];
      if (!SurveyPointStyleNameEquals(point.styleName, stored.name)) continue;
      point.labelStyle =
          ResolveSurveyPointLabelStyle(point, state.drawing.surveyPointStyles, state.drawing.surveyPointLabelStyles);
      EnsureSurveyPointLabelMtext(state, i, nullptr);
      if (selectedMask[i] != 0 && point.labelStyle != SurveyPointLabelStyle::None)
        pointsToSync.push_back(i);
    }
    // Resolve the final annotation indices after relabeling, which can remove annotations.
    if (!pointsToSync.empty()) {
      std::unordered_set<int> selectedAnnotations;
      for (const SelectedEntity& entity : state.selection)
        if (entity.type == SelectedEntity::Type::Annotation) selectedAnnotations.insert(entity.index);
      for (const std::size_t index : pointsToSync) {
        const int annotation = FindSurveyLabelAnnIndex(state, state.drawing.surveyPoints[index]);
        if (annotation >= 0 && selectedAnnotations.insert(annotation).second)
          state.selection.push_back({SelectedEntity::Type::Annotation, annotation});
      }
    }
    BumpCadGpuCache(state);
    if (onApplied) onApplied();
    return true;
  };

  QObject::connect(applyBtn, &QPushButton::clicked, &dialog, [&]() { (void)applyToDrawing(); });
  QObject::connect(okBtn, &QPushButton::clicked, &dialog, [&]() {
    if (applyToDrawing()) dialog.accept();
  });
  QObject::connect(cancelBtn, &QPushButton::clicked, &dialog, &QDialog::reject);

  tabs->setCurrentIndex(originalName.empty() ? 0 : 1);
  validateName();
  return dialog.exec() == QDialog::Accepted;
}

/// Sets the modal flag for the dialog's lifetime, restoring the outer value afterwards.
struct ModalScope {
  bool& flag;
  bool previous;
  explicit ModalScope(bool& f) : flag(f), previous(f) { flag = true; }
  ~ModalScope() { flag = previous; }
};

}  // namespace

void EditorWindow::EditPointStyle(const QString& styleName) {
  if (findChild<QDialog*>("pointStyleDialog")) return;
  const auto* style = FindSurveyPointStyle(m_State.drawing.surveyPointStyles, StdUtf8(styleName));
  if (style == nullptr) return;
  const ModalScope modal(m_ModalOpen);
  RunPointStyleDialog(this, m_State, *style, style->name, ActiveDrawingReadOnly(), [this] { Refresh(); });
}

void EditorWindow::CopyPointStyle(const QString& styleName) {
  if (ActiveDrawingReadOnly() || findChild<QDialog*>("pointStyleDialog")) return;
  const auto* style = FindSurveyPointStyle(m_State.drawing.surveyPointStyles, StdUtf8(styleName));
  if (style == nullptr) return;
  SurveyPointStyleDefinition copy = *style;
  copy.name = UniqueSurveyPointStyleName(m_State.drawing.surveyPointStyles, style->name + " (Copy)");
  copy.lastModifiedBy.clear();
  const ModalScope modal(m_ModalOpen);
  RunPointStyleDialog(this, m_State, std::move(copy), /*originalName=*/"", /*readOnly=*/false, [this] { Refresh(); });
}

void EditorWindow::CreatePointStyle() {
  if (ActiveDrawingReadOnly() || findChild<QDialog*>("pointStyleDialog")) return;
  SurveyPointStyleDefinition created;
  created.name = UniqueSurveyPointStyleName(m_State.drawing.surveyPointStyles, "New Point Style");
  const ModalScope modal(m_ModalOpen);
  RunPointStyleDialog(this, m_State, std::move(created), /*originalName=*/"", /*readOnly=*/false,
                      [this] { Refresh(); });
}

void EditorWindow::DeletePointStyle(const QString& styleName) {
  if (ActiveDrawingReadOnly() || m_State.drawing.surveyPointStyles.size() <= 1) return;
  const std::string target = StdUtf8(styleName);
  auto& styles = m_State.drawing.surveyPointStyles;
  const auto it = std::find_if(styles.begin(), styles.end(),
                               [&](const SurveyPointStyleDefinition& s) { return s.name == target; });
  if (it == styles.end()) return;
  if (SurveyPointStyleIsStandard(target)) {
    QMessageBox::information(this, QStringLiteral("Delete Point Style"),
                             QStringLiteral("The Standard point style cannot be deleted. New points use it."));
    return;
  }
  int referencing = 0;
  for (const auto& point : m_State.drawing.surveyPoints)
    if (SurveyPointStyleNameEquals(point.styleName, target)) ++referencing;
  int referencingGroups = 0;
  for (const auto& group : m_State.drawing.pointGroups)
    if (SurveyPointStyleNameEquals(group.pointStyleName, target)) ++referencingGroups;
  // The prompt is modal; the drawing cannot change under it, so the lookup below stays valid.
  const std::string fallback = SurveyPointStyleDeleteFallback(styles, target);
  QString prompt = QStringLiteral("Delete point style \"%1\"?").arg(styleName);
  if (referencing > 0 || referencingGroups > 0)
    prompt += QStringLiteral(" %1 survey point(s) and %2 point group(s) using it will switch to \"%3\".")
                  .arg(referencing)
                  .arg(referencingGroups)
                  .arg(Utf8(fallback));
  if (QMessageBox::question(this, QStringLiteral("Delete Point Style"), prompt, QMessageBox::Yes | QMessageBox::No,
                            QMessageBox::No) != QMessageBox::Yes)
    return;

  std::vector<std::size_t> moved;
  for (std::size_t i = 0; i < m_State.drawing.surveyPoints.size(); ++i)
    if (SurveyPointStyleNameEquals(m_State.drawing.surveyPoints[i].styleName, target)) moved.push_back(i);

  PushUndoSnapshot(m_State, "Delete point style");
  styles.erase(std::find_if(styles.begin(), styles.end(),
                            [&](const SurveyPointStyleDefinition& s) { return s.name == target; }));
  (void)ReassignSurveyPointStyle(m_State.drawing.surveyPoints, m_State.drawing.pointGroups, target, fallback);
  for (const std::size_t i : moved) {
    SurveyPoint& point = m_State.drawing.surveyPoints[i];
    point.labelStyle =
        ResolveSurveyPointLabelStyle(point, m_State.drawing.surveyPointStyles, m_State.drawing.surveyPointLabelStyles);
    EnsureSurveyPointLabelMtext(m_State, i, nullptr);
  }
  BumpCadGpuCache(m_State);
  Refresh();
}

// REQ-172 (issue #916) — the Qt side of point-cloud attach and export, of a scan's classes, and of the background work
// of the tools that read a whole scan (issue #1953).
//
// The shared command layer already reads E57 / LAS / LAZ / PTS / PTX (`StartPointCloudImportAsync`,
// reaped by `TickPointCloudImport`) and writes PTS / PTX / LAS / LAZ (`ExportPointCloudsToFile`). This
// file only asks the user what to import or export, checks the choice before anything starts, shows
// progress with a Cancel button for the background import, and reports failures. E57 is import-only:
// no E57 writer exists in 0.7.4.
#include "EditorViewport.hpp"
#include "EditorWindow.hpp"
#include "NonDismissableDialog.hpp"
#include "ProjectFiles.hpp"
#include "QtTheme.hpp"
#include "io/src/CadPointCloudE57.hpp"
#include "io/src/CadPointCloudLas.hpp"
#include "io/src/CadPointCloudLaz.hpp"
#include "io/src/CadPointCloudPts.hpp"
#include "io/src/CadPointCloudPtx.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFrame>
#include <QDir>
#include <GoSurvey/Qt/QtFilePicker.hpp>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QAbstractItemView>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <filesystem>
#include <functional>
#include <iterator>
#include <memory>
#include <utility>
#include <vector>

namespace {
using Prompt = AppCommandState::ProjectAttachPrompt;
using SourceFormat = AppCommandState::PointCloudImportAsync::SourceFormat;

struct ScanFileCheck {
  bool ok = false;
  QString format;     // "ASPRS LAS" ...
  QString error;      // empty when ok or when nothing was entered yet
  qint64 bytes = 0;
  qint64 points = 0;  // 0 = unknown
};

QString FormatSize(qint64 bytes) {
  const double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
  if (mb >= 1024.0) return QString("%1 GB").arg(mb / 1024.0, 0, 'f', 2);
  if (mb >= 1.0) return QString("%1 MB").arg(mb, 0, 'f', 1);
  return QString("%1 KB").arg(std::max<qint64>(1, bytes / 1024));
}

/// Checks a chosen scan before the import starts. The shared importer treats any unknown extension
/// as E57, so an unsupported file would only fail after a background job; the dialog refuses it here.
ScanFileCheck CheckScanFile(const QString& path) {
  ScanFileCheck check;
  if (path.trimmed().isEmpty()) return check;
  const QFileInfo info(path.trimmed());
  if (!info.exists()) { check.error = "That file does not exist."; return check; }
  if (!info.isFile()) { check.error = "That path is a folder, not a scan file."; return check; }
  const QString ext = info.suffix().toLower();
  const std::string utf8 = info.absoluteFilePath().toUtf8().toStdString();
  if (ext == "e57") { check.format = "ASTM E57"; check.points = pointcloud_e57::QuickPointCountEstimate(utf8); }
  else if (ext == "las") { check.format = "ASPRS LAS"; check.points = pointcloud_las::QuickPointCountEstimate(utf8); }
  else if (ext == "laz") { check.format = "LAS compressed (LAZ)"; check.points = pointcloud_laz::QuickPointCountEstimate(utf8); }
  else if (ext == "pts") { check.format = "PTS text scan"; check.points = pointcloud_pts::QuickPointCountEstimate(utf8); }
  else if (ext == "ptx") { check.format = "PTX text scan"; check.points = pointcloud_ptx::QuickPointCountEstimate(utf8); }
  else {
    check.error = QString("GoSurvey cannot attach .%1 files. Choose an E57, LAS, LAZ, PTS or PTX scan.").arg(ext);
    return check;
  }
  check.bytes = info.size();
  if (check.bytes <= 0) { check.error = "That file is empty."; return check; }
  if (!info.isReadable()) { check.error = "That file cannot be read. Check its permissions."; return check; }
  check.ok = true;
  return check;
}

struct ExportFormatRow {
  PointCloudExportFormat format;
  const char* name;
  const char* extension;
  const char* description;
};
constexpr ExportFormatRow kExportFormats[] = {
    {PointCloudExportFormat::Pts, "PTS", "pts", "Text file of X Y Z, with colour and intensity when the cloud has them."},
    {PointCloudExportFormat::Ptx, "PTX", "ptx", "Text scan file written as one scan block with no setup transform."},
    {PointCloudExportFormat::Las, "LAS", "las", "ASPRS LAS binary point file, uncompressed."},
    {PointCloudExportFormat::Laz, "LAZ", "laz", "Compressed LAS (LASzip). Smaller files, same points."},
};

QString CountText(qint64 count) { return QLocale().toString(count); }

QString PointCloudErrorStyle(bool dark) {
  return QString("color:%1;").arg(QtErrorText(dark));
}
QString PointCloudNoteStyle(bool dark) {
  return QtApplyTheme(QStringLiteral("color:@n13@;"), dark);
}
QString PointCloudDialogStyle(bool dark) {
  return "QFrame#pointCloudCard { " + QtCardRules(dark) + " }";
}

/// The progress window of a background job on a scan. Its parts are named \p name + File, Phase, Bar, Eta and Cancel.
QDialog* ShowPointCloudProgress(QWidget* parent, const QString& name, const QString& title, const QString& heading,
                                std::function<void()> cancelJob) {
  const bool dark = !qApp->property("cadLightTheme").toBool();
  auto* dialog = new NonDismissableDialog(parent);
  dialog->setObjectName(name + "Progress");
  dialog->setStyleSheet(PointCloudDialogStyle(dark));
  dialog->setWindowTitle(title);
  dialog->setWindowModality(Qt::WindowModal);
  dialog->setMinimumWidth(460);
  auto* layout = new QVBoxLayout(dialog);
  layout->setContentsMargins(14, 12, 14, 12);
  layout->setSpacing(8);
  auto* file = new QLabel(heading, dialog);
  file->setObjectName(name + "File");
  layout->addWidget(file);
  auto* phase = new QLabel(dialog);
  phase->setObjectName(name + "Phase");
  layout->addWidget(phase);
  auto* bar = new QProgressBar(dialog);
  bar->setObjectName(name + "Bar");
  bar->setTextVisible(false);
  layout->addWidget(bar);
  auto* eta = new QLabel(dialog);
  eta->setObjectName(name + "Eta");
  eta->setStyleSheet(PointCloudNoteStyle(dark));
  layout->addWidget(eta);
  auto* cancel = new QPushButton("Cancel", dialog);
  cancel->setObjectName(name + "Cancel");
  layout->addWidget(cancel, 0, Qt::AlignRight);
  QObject::connect(cancel, &QPushButton::clicked, dialog, [cancel, cancelJob = std::move(cancelJob)] {
    cancelJob();
    cancel->setEnabled(false);
    cancel->setText("Cancelling...");
  });
  dialog->show();
  return dialog;
}

/// \p fraction is 0 to 1, or negative while it is not known.
void SetPointCloudProgress(QDialog* dialog, const QString& name, const QString& phase, float fraction,
                           const QString& eta) {
  dialog->findChild<QLabel*>(name + "Phase")->setText(phase);
  auto* bar = dialog->findChild<QProgressBar*>(name + "Bar");
  bar->setRange(0, fraction < 0.f ? 0 : 1000);
  if (fraction >= 0.f) bar->setValue(static_cast<int>(fraction * 1000.f));
  dialog->findChild<QLabel*>(name + "Eta")->setText(eta);
}

QString ClassLabel(int cls) {
  return QString("%1  %2").arg(cls).arg(QString::fromStdString(pointcloud::ClassName(static_cast<std::uint8_t>(cls))));
}

QIcon ClassSwatch(int cls) {
  const auto rgb = pointcloud::ClassColor(static_cast<std::uint8_t>(cls));
  QPixmap swatch(12, 12);
  swatch.fill(QColor::fromRgbF(rgb[0], rgb[1], rgb[2]));
  return QIcon(swatch);
}

/// The Point Cloud tab's Classes window. It stays open beside the drawing and follows the selected scans.
class PointCloudClassesWindow final : public QDialog {
 public:
  /// \p run ends whatever command is active and runs the one it is given.
  PointCloudClassesWindow(AppCommandState& state, std::function<void(const QString&)> run,
                          std::function<void()> colorsChanged, QWidget* parent)
      : QDialog(parent), m_State(state), m_Run(std::move(run)) {
    setObjectName("pointCloudClassesDialog");
    setWindowTitle("Point Cloud Classes");
    setAttribute(Qt::WA_DeleteOnClose);
    resize(330, 380);
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(8, 8, 8, 8);
    root->setSpacing(6);

    m_Summary = new QLabel(this);
    m_Summary->setObjectName("pointCloudClassesSummary");
    m_Summary->setWordWrap(true);
    root->addWidget(m_Summary);

    m_List = new QTreeWidget(this);
    m_List->setObjectName("pointCloudClassesList");
    m_List->setHeaderLabels({"Class", "Share"});
    m_List->setRootIsDecorated(false);
    m_List->setUniformRowHeights(true);
    m_List->header()->setStretchLastSection(false);
    m_List->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_List->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_List->setToolTip("Clear a box to hide the points of that class. Hidden points are left out of snaps, "
                       "extraction and exports. The scan itself is not changed.");
    root->addWidget(m_List, 1);
    connect(m_List, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int) {
      const bool show = item->checkState(0) == Qt::Checked;
      RunLater(QString("POINTCLOUDCLASSES %1 %2").arg(show ? "SHOW" : "HIDE").arg(ClassOf(item)));
    });

    auto* showRow = new QHBoxLayout;
    auto button = [this](QHBoxLayout* row, const QString& name, const QString& label, const QString& tip) {
      auto* b = new QPushButton(label, this);
      b->setObjectName(name);
      b->setToolTip(tip);
      b->setAutoDefault(false);
      row->addWidget(b);
      return b;
    };
    auto* only = button(showRow, "pointCloudClassesOnly", "Show Only This", "Hide every class but the one picked in the list.");
    connect(only, &QPushButton::clicked, this, [this] {
      if (const auto* item = m_List->currentItem()) m_Run(QString("POINTCLOUDCLASSES ONLY %1").arg(ClassOf(item)));
    });
    only->setEnabled(false);
    connect(m_List, &QTreeWidget::currentItemChanged, only, [only](QTreeWidgetItem* item) { only->setEnabled(item); });
    m_ShowAll = button(showRow, "pointCloudClassesAll", "Show All", "Show every class.");
    connect(m_ShowAll, &QPushButton::clicked, this, [this] { m_Run("POINTCLOUDCLASSES SHOW ALL"); });
    showRow->addStretch();
    m_ColorByClass = new QCheckBox("Color by class", this);
    m_ColorByClass->setObjectName("pointCloudClassesColor");
    connect(m_ColorByClass, &QCheckBox::clicked, this, [this, colorsChanged](bool on) {
      if (on) m_OtherColors = m_State.pointCloudDisplay.colorScheme;
      m_State.pointCloudDisplay.colorScheme = on ? PointCloudColorScheme::Classification : m_OtherColors;
      colorsChanged();
    });
    showRow->addWidget(m_ColorByClass);
    root->addLayout(showRow);

    auto* classRow = new QHBoxLayout;
    classRow->addWidget(new QLabel("Change points to", this));
    m_PaintClass = new QComboBox(this);
    m_PaintClass->setObjectName("pointCloudClassesPaint");
    for (int c = 0; c < 256; ++c) m_PaintClass->addItem(ClassSwatch(c), ClassLabel(c), c);
    classRow->addWidget(m_PaintClass, 1);
    connect(m_PaintClass, &QComboBox::activated, this,
            [this] { m_State.pointCloudPaintClass = m_PaintClass->currentData().toInt(); });
    root->addLayout(classRow);
    auto* paintRow = new QHBoxLayout;
    for (const char* shape : {"Rectangle", "Polygon", "Box"}) {
      auto* paint = button(paintRow, QString("pointCloudClassesPaint") + shape, shape,
                           QString("Draw a %1 in the drawing. The points shown inside it change to this class.").arg(QString(shape).toLower()));
      connect(paint, &QPushButton::clicked, this, [this, shape = QString(shape)] {
        m_Run(QString("POINTCLOUDCLASS %1 %2").arg(m_PaintClass->currentData().toInt()).arg(shape));
        // Keys, Enter among them, now belong to the drawing.
        parentWidget()->activateWindow();
      });
    }
    paintRow->addStretch();
    root->addLayout(paintRow);
    Sync();
  }

  /// Brings the window up to date. Cheap when nothing changed, so it can be called every tick.
  void Sync() {
    const QSignalBlocker blockColor(m_ColorByClass);
    m_ColorByClass->setChecked(m_State.pointCloudDisplay.colorScheme == PointCloudColorScheme::Classification);
    if (m_PaintClass->currentIndex() != m_State.pointCloudPaintClass && !m_PaintClass->view()->isVisible())
      m_PaintClass->setCurrentIndex(m_State.pointCloudPaintClass);  // a row for each class, in order

    const auto workedOn = PointCloudsWorkedOn(m_State);
    Clouds clouds(workedOn.begin(), workedOn.end());
    if (m_Filled && Same(clouds, m_Clouds)) return;
    m_Clouds = std::move(clouds);
    Fill(PointCloudClassesInUse(m_State));
  }

 private:
  /// Weak, so an open window does not keep a scan in memory.
  using Clouds = std::vector<std::weak_ptr<const CadPointCloud>>;

  static bool Same(const Clouds& a, const Clouds& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(),
                      [](const auto& x, const auto& y) { return !x.owner_before(y) && !y.owner_before(x); });
  }
  static int ClassOf(const QTreeWidgetItem* item) { return item->data(0, Qt::UserRole).toInt(); }

  void Fill(const PointCloudClassUse& use) {
    m_Filled = true;
    const QSignalBlocker block(m_List);
    const int current = m_List->currentItem() ? ClassOf(m_List->currentItem()) : -1;
    m_List->clear();
    // A hidden class too rare for the sample is listed as well, or it could not be shown again from here. Not after Show
    // Only This, which hides every class there could be: Show All brings those back.
    const bool listHidden = use.hidden.count() <= pointcloud::kNamedClassCount;
    for (int c = 0; c < 256; ++c) {
      const double share = use.share[static_cast<std::size_t>(c)];
      const bool hidden = use.hidden[static_cast<std::size_t>(c)];
      if (!(share > 0.0) && !(hidden && listHidden)) continue;
      auto* item = new QTreeWidgetItem(m_List, {ClassLabel(c), share < 0.001 ? QString("under 0.1 %") : QString("%1 %").arg(share * 100.0, 0, 'f', 1)});
      item->setData(0, Qt::UserRole, c);
      item->setIcon(0, ClassSwatch(c));
      item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
      item->setCheckState(0, hidden ? Qt::Unchecked : Qt::Checked);
      if (c == current) m_List->setCurrentItem(item);
    }
    findChild<QPushButton*>("pointCloudClassesOnly")->setEnabled(m_List->currentItem());
    m_ShowAll->setEnabled(use.anyHidden);
    m_Summary->setText(use.cloudCount == 0 ? QString("The drawing has no point clouds to show.")
                       : use.cloudCount == 1 ? QString("Classes in the point cloud.")
                                             : QString("Classes in %1 point clouds together.").arg(use.cloudCount));
    if (use.unread)
      m_Summary->setText(m_Summary->text() + " A LAS or LAZ scan here was indexed before GoSurvey read classes. Attach it again to read them.");
  }

  /// After the list is done with the click: the command refills it.
  void RunLater(const QString& command) {
    QMetaObject::invokeMethod(this, [this, command] { m_Run(command); m_Filled = false; }, Qt::QueuedConnection);
  }

  AppCommandState& m_State;
  std::function<void(const QString&)> m_Run;
  QLabel* m_Summary = nullptr;
  QTreeWidget* m_List = nullptr;
  QPushButton* m_ShowAll = nullptr;
  QCheckBox* m_ColorByClass = nullptr;
  QComboBox* m_PaintClass = nullptr;
  PointCloudColorScheme m_OtherColors = PointCloudColorScheme::Rgb;  ///< to go back to
  Clouds m_Clouds;       ///< the scans the list was filled from
  bool m_Filled = false;  ///< false makes the next Sync fill it again
};
}  // namespace

void EditorWindow::ShowPointCloudAttach() {
  if (m_ModalOpen) return;
  if (m_State.pointCloudImportAsync) {
    QMessageBox::information(this, "Attach Point Cloud", "A point cloud is still being imported. Wait for it to finish, or cancel it, before attaching another.");
    return;
  }
  if (m_State.activeDrawingIdx == 0) NewDrawing();
  if (ActiveDrawingReadOnly()) {
    QMessageBox::information(this, "Attach Point Cloud", "This drawing is read-only. No point cloud was attached.");
    return;
  }

  m_ModalOpen = true;
  const bool dark = !qApp->property("cadLightTheme").toBool();
  QDialog dialog(this);
  dialog.setObjectName("pointCloudAttachDialog");
  dialog.setStyleSheet(PointCloudDialogStyle(dark));
  dialog.setWindowTitle("Attach Point Cloud");
  dialog.setWindowModality(Qt::ApplicationModal);
  dialog.setMinimumWidth(560);
  auto* root = new QVBoxLayout(&dialog);
  root->setContentsMargins(14, 12, 14, 12);
  root->setSpacing(10);
  auto* intro = new QLabel("Attach a laser scan to this drawing as reference geometry. GoSurvey indexes large scans in the background so the drawing stays responsive.", &dialog);
  intro->setObjectName("pointCloudAttachIntro");
  intro->setWordWrap(true);
  root->addWidget(intro);

  auto* pathRow = new QHBoxLayout;
  pathRow->setSpacing(6);
  auto* path = new QLineEdit(&dialog);
  path->setObjectName("pointCloudAttachPath");
  path->setPlaceholderText("E57, LAS, LAZ, PTS or PTX file");
  auto* browse = new QPushButton("Browse...", &dialog);
  browse->setObjectName("pointCloudAttachBrowse");
  pathRow->addWidget(path, 1);
  pathRow->addWidget(browse);
  root->addLayout(pathRow);

  auto* card = new QFrame(&dialog);
  card->setObjectName("pointCloudCard");
  auto* cardLayout = new QVBoxLayout(card);
  cardLayout->setContentsMargins(12, 9, 12, 9);
  auto* details = new QLabel("Choose a scan to see its format, size and point count.", card);
  details->setObjectName("pointCloudAttachDetails");
  details->setWordWrap(true);
  details->setTextFormat(Qt::RichText);
  cardLayout->addWidget(details);
  root->addWidget(card);
  auto* status = new QLabel(&dialog);
  status->setObjectName("pointCloudAttachStatus");
  status->setWordWrap(true);
  root->addWidget(status);

  auto* buttons = new QDialogButtonBox(&dialog);
  auto* attach = buttons->addButton("Attach", QDialogButtonBox::AcceptRole);
  attach->setObjectName("pointCloudAttachConfirm");
  attach->setProperty("primaryAction", true);
  attach->setDefault(true);
  attach->setEnabled(false);
  auto* cancel = buttons->addButton(QDialogButtonBox::Cancel);
  cancel->setObjectName("pointCloudAttachCancel");
  root->addWidget(buttons);

  auto validate = [&] {
    const ScanFileCheck check = CheckScanFile(path->text());
    attach->setEnabled(check.ok);
    if (check.ok) {
      const QString points = check.points > 0 ? QString("about %1 points").arg(CountText(check.points)) : QString("point count not known until it is read");
      details->setText(QString("<b>%1</b> &nbsp;·&nbsp; %2 &nbsp;·&nbsp; %3").arg(check.format.toHtmlEscaped(), FormatSize(check.bytes), points));
      status->setText("Ready to attach. You can cancel while it imports.");
      status->setStyleSheet(PointCloudNoteStyle(dark));
    } else {
      details->setText("Choose a scan to see its format, size and point count.");
      status->setText(check.error);
      status->setStyleSheet(check.error.isEmpty() ? QString() : PointCloudErrorStyle(dark));
    }
  };
  connect(path, &QLineEdit::textChanged, &dialog, validate);
  connect(browse, &QPushButton::clicked, &dialog, [&] {
    const QString selected = QtFilePicker::getOpenFileName(&dialog, "Select point cloud", path->text(),
        "Point clouds (*.e57 *.las *.laz *.pts *.ptx);;E57 (*.e57);;LAS (*.las);;LAZ (*.laz);;PTS (*.pts);;PTX (*.ptx);;All files (*)");
    if (!selected.isEmpty()) path->setText(QDir::toNativeSeparators(selected));
  });
  connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
  connect(attach, &QPushButton::clicked, &dialog, [&] {
    // Re-checked at the moment of attaching: the file may have changed since it was typed.
    const ScanFileCheck check = CheckScanFile(path->text());
    if (!check.ok) { validate(); return; }
    const std::string utf8 = QFileInfo(path->text().trimmed()).absoluteFilePath().toUtf8().toStdString();
    const std::size_t logged = m_Log.size();
    // A project drawing asks Copy / Link / Cancel first for a file outside the project; the answer
    // starts the import (shared `CompleteProjectAttach`).
    if (RequestProjectAttach(m_State, Prompt::Kind::PointCloud, utf8, m_Log)) { dialog.accept(); return; }
    if (m_Log.size() > logged) {
      status->setText(QString::fromUtf8(m_Log.back().c_str()));
      status->setStyleSheet(PointCloudErrorStyle(dark));
      return;
    }
    if (!StartPointCloudImportAsync(m_State, utf8, m_Log)) {
      status->setText(QString::fromUtf8(m_Log.back().c_str()));
      status->setStyleSheet(PointCloudErrorStyle(dark));
      return;
    }
    dialog.accept();
  });
  dialog.exec();
  m_ModalOpen = false;
  Refresh();
}

void EditorWindow::ShowPointCloudExport(int formatIndex) {
  if (m_ModalOpen) return;
  if (m_State.activeDrawingIdx == 0 || m_State.drawing.cadPointClouds.empty()) {
    QMessageBox::information(this, "Export Point Cloud", "The drawing has no point clouds. Attach one first.");
    return;
  }

  m_ModalOpen = true;
  const bool dark = !qApp->property("cadLightTheme").toBool();
  QDialog dialog(this);
  dialog.setObjectName("pointCloudExportDialog");
  dialog.setStyleSheet(PointCloudDialogStyle(dark));
  dialog.setWindowTitle("Export Point Cloud");
  dialog.setWindowModality(Qt::ApplicationModal);
  dialog.setMinimumWidth(560);
  auto* root = new QVBoxLayout(&dialog);
  root->setContentsMargins(14, 12, 14, 12);
  root->setSpacing(10);
  auto* card = new QFrame(&dialog);
  card->setObjectName("pointCloudCard");
  auto* cardLayout = new QVBoxLayout(card);
  cardLayout->setContentsMargins(12, 9, 12, 9);
  auto* summary = new QLabel(card);
  summary->setObjectName("pointCloudExportSummary");
  summary->setWordWrap(true);
  cardLayout->addWidget(summary);
  root->addWidget(card);

  auto* formatRow = new QHBoxLayout;
  formatRow->addWidget(new QLabel("Format", &dialog));
  auto* format = new QComboBox(&dialog);
  format->setObjectName("pointCloudExportFormat");
  for (const auto& row : kExportFormats) format->addItem(QString("%1 (*.%2)").arg(row.name, row.extension));
  format->setCurrentIndex(std::clamp(formatIndex, 0, static_cast<int>(std::size(kExportFormats)) - 1));
  formatRow->addWidget(format, 1);
  root->addLayout(formatRow);
  auto* description = new QLabel(&dialog);
  description->setObjectName("pointCloudExportDescription");
  description->setWordWrap(true);
  description->setStyleSheet(PointCloudNoteStyle(dark));
  root->addWidget(description);

  auto* pathRow = new QHBoxLayout;
  pathRow->setSpacing(6);
  auto* path = new QLineEdit(&dialog);
  path->setObjectName("pointCloudExportPath");
  auto* browse = new QPushButton("Browse...", &dialog);
  browse->setObjectName("pointCloudExportBrowse");
  pathRow->addWidget(path, 1);
  pathRow->addWidget(browse);
  root->addLayout(pathRow);
  auto* note = new QLabel("E57 scans can be attached but not exported.", &dialog);
  note->setObjectName("pointCloudExportNote");
  note->setStyleSheet(PointCloudNoteStyle(dark));
  root->addWidget(note);
  auto* status = new QLabel(&dialog);
  status->setObjectName("pointCloudExportStatus");
  status->setWordWrap(true);
  root->addWidget(status);

  auto* buttons = new QDialogButtonBox(&dialog);
  auto* exportButton = buttons->addButton("Export", QDialogButtonBox::AcceptRole);
  exportButton->setObjectName("pointCloudExportConfirm");
  exportButton->setProperty("primaryAction", true);
  exportButton->setDefault(true);
  auto* cancel = buttons->addButton(QDialogButtonBox::Cancel);
  cancel->setObjectName("pointCloudExportCancel");
  root->addWidget(buttons);

  // The folder of the first cloud that will be exported, else Documents.
  auto defaultFolder = [&] {
    for (const auto& item : m_State.selection)
      if (item.type == SelectedEntity::Type::PointCloud && item.index >= 0 && item.index < static_cast<int>(m_State.drawing.cadPointClouds.size())) {
        const QFileInfo source(QString::fromUtf8(m_State.drawing.cadPointClouds[static_cast<std::size_t>(item.index)]->sourcePath.c_str()));
        if (source.dir().exists()) return source.absolutePath();
        break;
      }
    const QFileInfo source(QString::fromUtf8(m_State.drawing.cadPointClouds.front()->sourcePath.c_str()));
    return source.dir().exists() ? source.absolutePath() : QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
  };
  const QString folder = defaultFolder();
  auto currentFormat = [&]() -> const ExportFormatRow& { return kExportFormats[static_cast<std::size_t>(format->currentIndex())]; };
  auto refresh = [&] {
    const auto& row = currentFormat();
    const PointCloudExportPlan plan = PlanPointCloudExport(m_State, row.format);
    summary->setText(plan.fromSelection
        ? QString("Exporting the %1 selected point cloud%2 (about %3 points) into one file.").arg(plan.cloudCount).arg(plan.cloudCount == 1 ? "" : "s").arg(CountText(plan.pointCount))
        : QString("No point cloud is selected, so all %1 in this drawing (about %2 points) will be exported into one file.").arg(plan.cloudCount).arg(CountText(plan.pointCount)));
    description->setText(row.description);
    path->setText(QDir::toNativeSeparators(QDir(folder).filePath(QString::fromUtf8(plan.defaultFileName.c_str()))));
    status->clear();
  };
  refresh();
  connect(format, qOverload<int>(&QComboBox::currentIndexChanged), &dialog, [&](int) { refresh(); });
  connect(browse, &QPushButton::clicked, &dialog, [&] {
    const auto& row = currentFormat();
    const QString selected = QtFilePicker::getSaveFileName(&dialog, "Export point cloud", path->text(),
        QString("%1 (*.%2)").arg(row.name, row.extension));
    if (!selected.isEmpty()) path->setText(QDir::toNativeSeparators(selected));
  });
  connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
  QString result;
  connect(exportButton, &QPushButton::clicked, &dialog, [&] {
    const auto& row = currentFormat();
    QString target = path->text().trimmed();
    if (target.isEmpty()) { status->setText("Choose where to save the file."); status->setStyleSheet(PointCloudErrorStyle(dark)); return; }
    if (QFileInfo(target).suffix().compare(row.extension, Qt::CaseInsensitive) != 0) target += QString(".") + row.extension;
    const QFileInfo info(target);
    if (!info.absoluteDir().exists()) { status->setText("That folder does not exist."); status->setStyleSheet(PointCloudErrorStyle(dark)); return; }
    if (info.isDir()) { status->setText("That path is a folder. Enter a file name."); status->setStyleSheet(PointCloudErrorStyle(dark)); return; }
    if (info.exists() && QMessageBox::question(&dialog, "Export Point Cloud",
            QString("%1 already exists. Replace it?").arg(info.fileName()), QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
      return;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool wrote = ExportPointCloudsToFile(m_State, row.format, info.absoluteFilePath().toUtf8().toStdString(), m_Log);
    QApplication::restoreOverrideCursor();
    const QString message = QString::fromUtf8(m_Log.back().c_str());
    if (!wrote) { status->setText(message); status->setStyleSheet(PointCloudErrorStyle(dark)); return; }
    result = message;
    dialog.accept();
  });
  dialog.exec();
  m_ModalOpen = false;
  if (!result.isEmpty()) QMessageBox::information(this, "Export Point Cloud", result);
  Refresh();
}

// Called every service tick. Reaps the background import (shared `TickPointCloudImport`), shows a
// progress window with Cancel while one runs, and reports a failed import. A cancelled one is not a
// failure: the user asked for it, so the log line is enough.
void EditorWindow::ServicePointCloudImport() {
  QString failure;
  if (const auto* job = m_State.pointCloudImportAsync.get();
      job && job->done.load(std::memory_order_acquire) && !job->ok && !job->cancelRequested.load(std::memory_order_acquire))
    failure = QString::fromUtf8(job->errorMessage.c_str());
  TickPointCloudImport(m_State, m_Log);

  auto* progressDialog = findChild<QDialog*>("pointCloudImportProgress");
  auto* job = m_State.pointCloudImportAsync.get();
  if (!job) {
    if (progressDialog) progressDialog->deleteLater();
  } else {
    if (!progressDialog)
      progressDialog = ShowPointCloudProgress(this, "pointCloudImport", "Importing Point Cloud",
          QFileInfo(QString::fromUtf8(job->sourcePath.c_str())).fileName(), [this] {
            if (m_State.pointCloudImportAsync) m_State.pointCloudImportAsync->cancelRequested.store(true, std::memory_order_release);
          });
    const PointCloudImportProgress progress = UpdatePointCloudImportProgress(*job);
    SetPointCloudProgress(progressDialog, "pointCloudImport", QString::fromUtf8(progress.phase), progress.fraction,
                          QString::fromUtf8(progress.eta.c_str()));
  }
  if (!failure.isEmpty()) {
    QMessageBox::warning(this, "Attach Point Cloud", failure);
  }
}

void EditorWindow::ShowPointCloudClasses() {
  if (m_State.activeDrawingIdx == 0 || m_State.drawing.cadPointClouds.empty()) {
    QMessageBox::information(this, "Point Cloud Classes", "The drawing has no point clouds. Attach one first.");
    return;
  }
  if (auto* open = findChild<QDialog*>("pointCloudClassesDialog")) {
    open->raise();
    open->activateWindow();
    return;
  }
  (new PointCloudClassesWindow(m_State, [this](const QString& command) { RunPointCloudTool(command); }, [this] { Refresh(); }, this))->show();
}

namespace {

/// The progress window of the job in \p slot, while there is one.
template <class Job>
void ServiceJobProgress(EditorWindow* window, std::unique_ptr<Job>& slot, const QString& name, const QString& title,
                        const std::vector<std::shared_ptr<const CadPointCloud>>& clouds, const QString& afterReading) {
  auto* dialog = window->findChild<QDialog*>(name + "Progress");
  if (!slot) {
    if (dialog) dialog->deleteLater();
    return;
  }
  if (!dialog)
    dialog = ShowPointCloudProgress(window, name, title,
        clouds.size() == 1 ? QFileInfo(QString::fromUtf8(clouds.front()->sourcePath.c_str())).fileName()
                           : QString("%1 point clouds").arg(clouds.size()),
        [&slot] { if (slot) slot->cancelRequested.store(true, std::memory_order_release); });
  const auto toRead = slot->pointsToRead.load(std::memory_order_relaxed), read = slot->pointsRead.load(std::memory_order_relaxed);
  const bool reading = read < toRead;
  SetPointCloudProgress(dialog, name, reading ? QString("Reading the scan") : afterReading,
                        reading ? static_cast<float>(static_cast<double>(read) / static_cast<double>(toRead)) : -1.f, {});
}

}  // namespace

// Called every service tick: reaps what the background tools found, shows their progress while they run, and keeps the
// Classes window up to date.
void EditorWindow::ServicePointCloudTools() {
  if (TickPointCloudClassify(m_State, m_Log)) ShowPointCloudClasses();
  TickPointCloudSurfaces(m_State, m_Log);
  TickPointCloudGrid(m_State, m_Log);
  TickPointCloudRefresh(m_State, m_Log);

  std::vector<std::shared_ptr<const CadPointCloud>> clouds;
  bool ground = false;
  if (const auto& run = m_State.pointCloudClassifyAsync) {
    ground = run->kind == AppCommandState::PointCloudClassifyAsync::Kind::Ground;
    for (const auto& target : run->targets) clouds.push_back(target.cloud);
  }
  ServiceJobProgress(this, m_State.pointCloudClassifyAsync, "pointCloudClassify", ground ? "Finding the Ground" : "Finding Stray Points",
                     clouds, ground ? "Working out the ground" : "Looking for stray points");
  clouds.clear();
  if (const auto& run = m_State.pointCloudSurfaceAsync)
    for (const auto& target : run->targets) clouds.insert(clouds.end(), target.clouds.begin(), target.clouds.end());
  ServiceJobProgress(this, m_State.pointCloudSurfaceAsync, "pointCloudSurface", "Reading the Scan for a Surface", clouds, "Thinning the points");
  clouds = m_State.pointCloudGridAsync ? m_State.pointCloudGridAsync->clouds : decltype(clouds){};
  ServiceJobProgress(this, m_State.pointCloudGridAsync, "pointCloudGrid", "Adding a Grid of Points", clouds, "Adding the points");
  const auto& check = m_State.pointCloudCompareAsync;
  clouds = check ? check->check->clouds : decltype(clouds){};
  ServiceJobProgress(this, m_State.pointCloudCompareAsync, "pointCloudCompare",
                     check ? check->check->working : "", clouds, "Working on the result");
  clouds = m_State.pointCloudFitAsync ? m_State.pointCloudFitAsync->clouds : decltype(clouds){};
  ServiceJobProgress(this, m_State.pointCloudFitAsync, "pointCloudFit", "Fitting the Scan", clouds, "Laying the scan on the others");
  if (auto* classes = findChild<QDialog*>("pointCloudClassesDialog"))
    static_cast<PointCloudClassesWindow*>(classes)->Sync();
}

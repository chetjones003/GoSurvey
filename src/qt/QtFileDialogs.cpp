#include <GoSurvey/UI/FileDialogs.hpp>
#include <GoSurvey/UI/PointFileExt.hpp>

#include <GoSurvey/Qt/QtFilePicker.hpp>
#include "SvgIconEngine.hpp"

#include <QAbstractItemDelegate>
#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListView>
#include <QMouseEvent>
#include <QPainter>
#include <QPersistentModelIndex>
#include <QPointer>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QScreen>
#include <QSettings>
#include <QSplitter>
#include <QStyleOptionViewItem>
#include <QToolButton>
#include <QTreeView>
#include <QUrl>
#include <algorithm>
#include <functional>
#include <memory>
#include <utility>

#ifdef Q_OS_WIN
#include <shlobj.h>
#include <wrl/client.h>
#endif

namespace {

class FilePickerIconProvider final : public QObject, public QFileIconProvider {
public:
  FilePickerIconProvider(QFileSystemModel* model, QIcon folder)
      : QObject(model), m_Folder(std::move(folder)) {}

  QIcon icon(IconType type) const override {
    return type == Folder ? m_Folder : QFileIconProvider::icon(type);
  }

  QIcon icon(const QFileInfo& info) const override {
    if (!info.isDir() || info.isRoot()) return QFileIconProvider::icon(info);
#ifdef Q_OS_WIN
    // The file model can pass drive entries as bare letters, such as "J:".
    const auto path = QDir::fromNativeSeparators(info.filePath());
    if ((path.size() == 2 || (path.size() == 3 && path.endsWith(u'/'))) && path.at(1) == u':')
      return QFileIconProvider::icon(info);
#endif
    return m_Folder;
  }

private:
  const QIcon m_Folder;
};

void SetUpFilePickerIcons(QtFilePicker& dialog) {
  const auto icons = QApplication::applicationDirPath() + QStringLiteral("/resources/icons/");
  const auto folder = MakeSvgIcon(icons + QStringLiteral("file-open.svg"), SvgIconTint::Accent);
  if (!folder.isNull()) {
    // The file model keeps a non-owning pointer to its icon provider.
    if (auto* model = dialog.findChild<QFileSystemModel*>())
      dialog.setIconProvider(new FilePickerIconProvider(model, folder));
  }
  const auto newFolder = MakeSvgIcon(icons + QStringLiteral("folder-new.svg"), SvgIconTint::Accent);
  if (auto* button = dialog.findChild<QToolButton*>("newFolderButton"); button && !newFolder.isNull())
    button->setIcon(newFolder);
}

class FilePickerSidebarDelegate final : public QAbstractItemDelegate {
public:
  FilePickerSidebarDelegate(QListView* sidebar, const QModelIndex& quickAccess, const QModelIndex& computer)
      : QAbstractItemDelegate(sidebar), m_Delegate(sidebar->itemDelegate()),
        m_QuickAccess(quickAccess), m_Computer(computer) {
    sidebar->installEventFilter(this);
    sidebar->viewport()->installEventFilter(this);
  }

  QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
    auto size = m_Delegate->sizeHint(option, index);
    size.setHeight(std::max(size.height(), 28) + SpaceAbove(option.fontMetrics.height(), index));
    return size;
  }

  void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
    QStyleOptionViewItem row(option);
    const int spacing = SpaceAbove(option.fontMetrics.height(), index);
    row.rect.adjust(0, spacing, 0, 0);
    if (spacing > 0) {
      const auto bounds = option.rect.adjusted(8, 0, -8, 0);
      painter->save();
      painter->setPen(option.palette.mid().color());
      painter->drawLine(bounds.left(), bounds.top() + 5, bounds.right(), bounds.top() + 5);
      if (index == m_QuickAccess) {
        QFont font = option.font;
        font.setWeight(QFont::DemiBold);
        painter->setFont(font);
        painter->setPen(option.palette.placeholderText().color());
        painter->drawText(QRect(bounds.left(), bounds.top() + 9, bounds.width(), spacing - 9),
                          Qt::AlignVCenter | Qt::AlignLeading, QtFilePicker::tr("Quick Access"));
      }
      painter->restore();
    }
    m_Delegate->paint(painter, row, index);
  }

protected:
  bool eventFilter(QObject* watched, QEvent* event) override {
    auto* sidebar = static_cast<QListView*>(parent());
    if (watched == sidebar && (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease))
      return static_cast<QKeyEvent*>(event)->key() == Qt::Key_Delete;
    if (watched != sidebar->viewport()) return false;
    if (event->type() != QEvent::MouseButtonPress && event->type() != QEvent::MouseButtonRelease &&
        event->type() != QEvent::MouseButtonDblClick)
      return false;
    const auto pos = static_cast<QMouseEvent*>(event)->position().toPoint();
    const auto index = sidebar->indexAt(pos);
    return index.isValid() &&
           pos.y() - sidebar->visualRect(index).top() < SpaceAbove(sidebar->fontMetrics().height(), index);
  }

private:
  int SpaceAbove(int fontHeight, const QModelIndex& index) const {
    if (index == m_QuickAccess) return fontHeight + 14;
    return index == m_Computer ? 12 : 0;
  }

  QAbstractItemDelegate* m_Delegate;
  QPersistentModelIndex m_QuickAccess;
  QPersistentModelIndex m_Computer;
};

QList<QUrl> ExplorerQuickAccessFolders() {
  QList<QUrl> folders;
#ifdef Q_OS_WIN
  const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  if (FAILED(init) && init != RPC_E_CHANGED_MODE) return folders;
  struct ComScope {
    HRESULT result;
    ~ComScope() { if (SUCCEEDED(result)) CoUninitialize(); }
  } comScope{init};

  using Microsoft::WRL::ComPtr;
  ComPtr<IShellItem> quickAccess;
  // Explorer exposes both pinned and frequent folders through this Shell namespace.
  constexpr auto location = L"shell:::{679F85CB-0220-4080-B29B-5540CC05AAB6}";
  if (FAILED(SHCreateItemFromParsingName(location, nullptr, IID_PPV_ARGS(quickAccess.GetAddressOf()))))
    return folders;
  ComPtr<IEnumShellItems> items;
  if (FAILED(quickAccess->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(items.GetAddressOf()))))
    return folders;

  ComPtr<IShellItem> item;
  while (items->Next(1, item.ReleaseAndGetAddressOf(), nullptr) == S_OK) {
    SFGAOF attributes = 0;
    if (FAILED(item->GetAttributes(SFGAO_FOLDER | SFGAO_FILESYSTEM, &attributes)) ||
        attributes != (SFGAO_FOLDER | SFGAO_FILESYSTEM))
      continue;
    PWSTR rawPath = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &rawPath)) || !rawPath) continue;
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> shellPath(rawPath, CoTaskMemFree);
    const QString path = QDir::cleanPath(QDir::fromNativeSeparators(QString::fromWCharArray(shellPath.get())));
    folders.append(QUrl::fromLocalFile(path));
  }
#endif
  return folders;
}

void SetUpFilePickerSidebar(QtFilePicker& dialog) {
  // Qt restores the saved sidebar between sessions. Read Explorer on each open.
  const auto home = QUrl::fromLocalFile(QDir::homePath());
  const QUrl computer(QStringLiteral("file:"));
  QList<QUrl> links{home};
  for (const auto& path : ExplorerQuickAccessFolders()) {
    if (!links.contains(path)) links.append(path);
  }
  links.append(computer);
  for (const auto& drive : QDir::drives()) {
    const auto location = QUrl::fromLocalFile(drive.absoluteFilePath());
    if (!links.contains(location)) links.append(location);
  }
  dialog.setSidebarUrls(links);

  // Keep QFileDialog's navigation, selection, and icons in its existing sidebar.
  auto* sidebar = dialog.findChild<QListView*>("sidebar");
  if (!sidebar) return;
  const auto computerRow = static_cast<int>(dialog.sidebarUrls().indexOf(computer));
  const auto computerIndex = sidebar->model()->index(computerRow, 0);
  const auto quickAccess = computerRow > 1 ? sidebar->model()->index(1, 0) : QModelIndex();
  sidebar->model()->setData(computerIndex, QtFilePicker::tr("This PC"), Qt::DisplayRole);
  sidebar->setUniformItemSizes(false);
  sidebar->setIconSize(QSize(20, 20));
  sidebar->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  sidebar->setTextElideMode(Qt::ElideRight);
  sidebar->setDragDropMode(QAbstractItemView::NoDragDrop);
  sidebar->setContextMenuPolicy(Qt::NoContextMenu);
  sidebar->setItemDelegate(new FilePickerSidebarDelegate(sidebar, quickAccess, computerIndex));
}

QString FilePickerHistoryKey(const QString& title, const QString& filter,
                             QFileDialog::FileMode mode, QFileDialog::AcceptMode accept) {
  const QString kind = mode == QFileDialog::Directory ? "folder" :
      accept == QFileDialog::AcceptSave ? "save" : "open";
  // Different formats can share a caption. Hash the filter to keep long filter lists out of registry key names.
  const auto format = QCryptographicHash::hash(filter.toUtf8(), QCryptographicHash::Sha256).toHex();
  return QStringLiteral("filePicker/") + kind + '/' + QString::fromLatin1(QUrl::toPercentEncoding(title)) +
         '/' + QString::fromLatin1(format);
}

void RememberPickerFolder(const QString& key, const QString& path, QFileDialog::FileMode mode) {
  const QFileInfo selected(path);
  if (!selected.isAbsolute()) return;
  const QString folder = mode == QFileDialog::Directory ? selected.absoluteFilePath() : selected.absolutePath();
  if (QFileInfo(folder).isDir()) QSettings().setValue(key, folder);
}

constexpr auto kPointFileFilter = "Point file (*.csv *.txt);;CSV (*.csv);;Text (*.txt);;All files (*)";

QStringList PickFiles(QtFilePicker* picker, QString* selectedFilter = nullptr) {
  QPointer<QtFilePicker> dialog = picker;
  const auto cleanup = qScopeGuard([&] { delete dialog.data(); });
  if (selectedFilter && !selectedFilter->isEmpty()) dialog->selectNameFilter(*selectedFilter);
  if (dialog->exec() != QDialog::Accepted || !dialog) return {};
  if (selectedFilter) *selectedFilter = dialog->selectedNameFilter();
  return dialog->selectedFiles();
}

bool CopyPath(const QString& path, char* output, size_t capacity) {
  const QByteArray bytes = path.toUtf8();
  const auto length = static_cast<size_t>(bytes.size());
  if (bytes.isEmpty() || length >= capacity) return false;
  std::copy_n(bytes.constData(), length + 1, output);
  return true;
}

bool OpenFile(char* output, size_t capacity, const QString& filter, const QString& title = "Open file") {
  if (!output || capacity < 4) return false;
  return CopyPath(QtFilePicker::getOpenFileName(QApplication::activeWindow(), title, {}, filter), output, capacity);
}

bool OpenFiles(std::vector<std::string>& output, const QString& filter) {
  output.clear();
  const auto files = QtFilePicker::getOpenFileNames(QApplication::activeWindow(), "Open files", {}, filter);
  for (const auto& file : files) output.push_back(file.toUtf8().toStdString());
  return !output.empty();
}

using SavePath = std::function<QString(const QString&, const QString&)>;

class SaveFileDialog final : public QtFilePicker {
public:
  SaveFileDialog(QWidget* parent, const QString& title, const QString& initial, const QString& filter, SavePath path)
      : QtFilePicker(parent, title, initial, filter, AnyFile, AcceptSave),
        m_Path(std::move(path)) {}

protected:
  void accept() override {
    const QString typed = selectedFiles().value(0);
    if (!typed.isEmpty() && !QFileInfo(typed).isDir()) {
      const QString corrected = m_Path(typed, selectedNameFilter());
      // Let QFileDialog confirm overwrites against the final name.
      if (corrected != typed) {
        // selectFile leaves the text alone while the filename field has focus.
        if (auto* name = findChild<QLineEdit*>("fileNameEdit")) name->setText(corrected);
        else selectFile(corrected);
      }
    }
    QFileDialog::accept();
  }

private:
  SavePath m_Path;
};

bool SaveFile(char* output, size_t capacity, const char* suggested, const QString& fallback,
              const QString& filter, SavePath path) {
  if (!output || capacity < 4) return false;
  const auto initial = suggested && *suggested ? QString::fromUtf8(suggested) : fallback;
  return CopyPath(PickFiles(new SaveFileDialog(QApplication::activeWindow(), "Save file", initial, filter,
                                               std::move(path))).value(0), output, capacity);
}

QString SavePathForFilter(const QString& path, const QString& filter, QtFilePicker::SaveSuffix policy) {
  if (policy == QtFilePicker::SaveSuffix::IfMissing && !QFileInfo(path).suffix().isEmpty()) return path;
  const auto patternStart = filter.lastIndexOf(u'(');
  if (patternStart < 0) return path;
  static const QRegularExpression suffixPattern(QStringLiteral(R"(\(\s*\*(\.[\w-]+(?:\.[\w-]+)*)(?=\s|\)))"));
  const auto suffix = suffixPattern.match(filter, patternStart).captured(1);
  return suffix.isEmpty() || path.endsWith(suffix, Qt::CaseInsensitive) ? path : path + suffix;
}

bool SaveFileWithSuffix(char* output, size_t capacity, const char* suggested, const QString& fallback,
                        const QString& filter, const QString& suffix) {
  return SaveFile(output, capacity, suggested, fallback, filter, [suffix](const QString& path, const QString&) {
    return path.endsWith(suffix, Qt::CaseInsensitive) ? path : path + suffix;
  });
}

} // namespace

QtFilePicker::QtFilePicker(QWidget* parent, const QString& title, const QString& initial,
                           const QString& filter, FileMode mode, AcceptMode accept)
    : QFileDialog(parent) {
  setOption(DontUseNativeDialog);
  SetUpFilePickerIcons(*this);
  setWindowTitle(title);
  setAcceptMode(accept);
  setFileMode(mode);
  if (mode == Directory) setOption(ShowDirsOnly);
  if (!filter.isEmpty()) setNameFilter(filter);

  const auto key = FilePickerHistoryKey(title, filter, mode, accept);
  const QFileInfo suggested(initial);
  const bool hasDirectory = !initial.isEmpty() && suggested.isDir();
  QString folder;
  if (hasDirectory)
    folder = suggested.absoluteFilePath();
  else if (mode != Directory && (suggested.isAbsolute() || initial.contains(u'/') || initial.contains(u'\\')))
    folder = suggested.absolutePath();
  if (!QFileInfo(folder).isDir()) folder = QSettings().value(key).toString();
  if (!QFileInfo(folder).isAbsolute() || !QFileInfo(folder).isDir()) folder = QDir::homePath();
  setDirectory(folder);
  if (mode != Directory && !hasDirectory && !initial.isEmpty())
    selectFile(suggested.fileName());

  SetUpFilePickerSidebar(*this);
  QSize openingSize(960, 620);
  if (const auto* display = parent ? parent->screen() : screen()) {
    openingSize = openingSize.boundedTo(display->availableGeometry().size() - QSize(32, 56));
  }
  resize(openingSize);
  if (auto* splitter = findChild<QSplitter*>("splitter")) {
    const int sidebarWidth = std::clamp(openingSize.width() / 4, 150, 220);
    splitter->setSizes({sidebarWidth, openingSize.width() - sidebarWidth});
    splitter->setCollapsible(0, false);
  }
  if (auto* details = findChild<QTreeView*>("treeView")) {
    details->header()->setStretchLastSection(true);
  }
  connect(this, &QDialog::accepted, this, [this, key, mode] {
    RememberPickerFolder(key, selectedFiles().value(0), mode);
  });
}

QString QtFilePicker::getOpenFileName(QWidget* parent, const QString& title,
                                      const QString& initial, const QString& filter) {
  return PickFiles(new QtFilePicker(parent, title, initial, filter)).value(0);
}

QStringList QtFilePicker::getOpenFileNames(QWidget* parent, const QString& title,
                                           const QString& initial, const QString& filter) {
  return PickFiles(new QtFilePicker(parent, title, initial, filter, ExistingFiles));
}

QString QtFilePicker::getSaveFileName(QWidget* parent, const QString& title, const QString& initial,
                                      const QString& filter, QString* selectedFilter, SaveSuffix suffix) {
  return PickFiles(new SaveFileDialog(parent, title, initial, filter, [suffix](const QString& path, const QString& format) {
    return SavePathForFilter(path, format, suffix);
  }), selectedFilter).value(0);
}

QString QtFilePicker::getExistingDirectory(QWidget* parent, const QString& title, const QString& initial) {
  return PickFiles(new QtFilePicker(parent, title, initial, {}, Directory)).value(0);
}

void QtFilePicker::RememberOpenFile(const QString& title, const QString& filter, const QString& path) {
  RememberPickerFolder(FilePickerHistoryKey(title, filter, ExistingFile, AcceptOpen), path, ExistingFile);
}

bool BrowseOpenFileCsvUtf8(char* utf8Out, size_t utf8Cap) {
  return OpenFile(utf8Out, utf8Cap, kPointFileFilter);
}

bool BrowseOpenFileDxfUtf8(char* utf8Out, size_t utf8Cap) {
  return OpenFile(utf8Out, utf8Cap, "Drawing Exchange (*.dxf);;All files (*)");
}

bool BrowseOpenFileDwgUtf8(char* utf8Out, size_t utf8Cap) {
  return OpenFile(utf8Out, utf8Cap, "AutoCAD Drawing (*.dwg);;All files (*)");
}

bool BrowseSaveFileDwgUtf8(char* utf8Out, size_t utf8Cap, const char* defaultNameUtf8) {
  return SaveFileWithSuffix(utf8Out, utf8Cap, defaultNameUtf8, "drawing.dwg",
                            "AutoCAD Drawing (*.dwg);;All files (*)", ".dwg");
}

bool BrowseOpenFileGstUtf8(char* utf8Out, size_t utf8Cap) {
  return OpenFile(utf8Out, utf8Cap, "GoSurvey Template (*.gst);;All files (*)");
}

bool BrowseOpenFileGsprojUtf8(char* utf8Out, size_t utf8Cap) {
  return OpenFile(utf8Out, utf8Cap, "GoSurvey Project (*.gsproj);;All files (*)");
}

bool BrowseFolderUtf8(char* utf8Out, size_t utf8Cap) {
  if (!utf8Out || utf8Cap < 4) return false;
  return CopyPath(QtFilePicker::getExistingDirectory(QApplication::activeWindow(), "Choose folder"), utf8Out, utf8Cap);
}

bool BrowseOpenFilePdfUtf8(char* utf8Out, size_t utf8Cap) {
  return OpenFile(utf8Out, utf8Cap, "PDF (*.pdf);;All files (*)");
}

bool BrowseOpenFileFbkUtf8(char* utf8Out, size_t utf8Cap) {
  return OpenFile(utf8Out, utf8Cap, "Autodesk Field Book (*.fbk);;All files (*)");
}

bool BrowseOpenFileStarNetUtf8(char* utf8Out, size_t utf8Cap) {
  return OpenFile(utf8Out, utf8Cap, "STAR*NET Data (*.dat);;All files (*)");
}

bool BrowseOpenFileRw5Utf8(char* utf8Out, size_t utf8Cap) {
  return OpenFile(utf8Out, utf8Cap, "Carlson RW5 (*.rw5);;All files (*)");
}

bool BrowseOpenFileJobXmlUtf8(char* utf8Out, size_t utf8Cap) {
  return OpenFile(utf8Out, utf8Cap, "Trimble JobXML (*.jxl *.xml);;All files (*)");
}

bool BrowseOpenFilesFbkUtf8(std::vector<std::string>& outPaths) {
  return OpenFiles(outPaths, "Autodesk Field Book (*.fbk);;All files (*)");
}

bool BrowseOpenFilesStarNetUtf8(std::vector<std::string>& outPaths) {
  return OpenFiles(outPaths, "STAR*NET Data (*.dat);;All files (*)");
}

bool BrowseOpenFilesRw5Utf8(std::vector<std::string>& outPaths) {
  return OpenFiles(outPaths, "Carlson RW5 (*.rw5);;All files (*)");
}

bool BrowseOpenFilesJobXmlUtf8(std::vector<std::string>& outPaths) {
  return OpenFiles(outPaths, "Trimble JobXML (*.jxl *.xml);;All files (*)");
}

bool BrowseOpenFilePointCloudUtf8(char* utf8Out, size_t utf8Cap) {
  return OpenFile(utf8Out, utf8Cap,
                  "Point clouds (*.e57 *.pts *.ptx *.las *.laz);;"
                  "E57 (*.e57);;"
                  "PTS (*.pts);;"
                  "PTX (*.ptx);;"
                  "LAS (*.las);;"
                  "LAZ (*.laz);;"
                  "All files (*)");
}

bool BrowseSaveFilePtsUtf8(char* utf8Out, size_t utf8Cap, const char* defaultNameUtf8) {
  return SaveFileWithSuffix(utf8Out, utf8Cap, defaultNameUtf8, "pointcloud.pts",
                            "PTS point cloud (*.pts);;All files (*)", ".pts");
}

bool BrowseSaveFilePtxUtf8(char* utf8Out, size_t utf8Cap, const char* defaultNameUtf8) {
  return SaveFileWithSuffix(utf8Out, utf8Cap, defaultNameUtf8, "pointcloud.ptx",
                            "PTX point cloud (*.ptx);;All files (*)", ".ptx");
}

bool BrowseSaveFileLasUtf8(char* utf8Out, size_t utf8Cap, const char* defaultNameUtf8) {
  return SaveFileWithSuffix(utf8Out, utf8Cap, defaultNameUtf8, "pointcloud.las",
                            "LAS point cloud (*.las);;All files (*)", ".las");
}

bool BrowseSaveFileLazUtf8(char* utf8Out, size_t utf8Cap, const char* defaultNameUtf8) {
  return SaveFileWithSuffix(utf8Out, utf8Cap, defaultNameUtf8, "pointcloud.laz",
                            "LAZ point cloud (*.laz);;All files (*)", ".laz");
}

bool BrowseOpenFileGltfUtf8(char* utf8Out, size_t utf8Cap) {
  return OpenFile(utf8Out, utf8Cap,
                  "3D models (*.glb *.gltf *.stl *.dwg);;"
                  "glTF (*.glb *.gltf);;"
                  "STL (*.stl);;"
                  "AutoCAD drawing (*.dwg);;"
                  "All files (*)");
}

bool BrowseOpenFileBlockUtf8(char* utf8Out, size_t utf8Cap) {
  return OpenFile(utf8Out, utf8Cap,
                  "Blocks (*.dxf *.dwg *.sat);;"
                  "Drawing Exchange (*.dxf);;"
                  "AutoCAD Drawing (*.dwg);;"
                  "ACIS solid (*.sat);;"
                  "All files (*)", "Import Block");
}

bool BrowseSaveFileDxfUtf8(char* utf8Out, size_t utf8Cap, const char* defaultNameUtf8) {
  return SaveFileWithSuffix(utf8Out, utf8Cap, defaultNameUtf8, "drawing.dxf",
                            "Drawing Exchange (*.dxf);;All files (*)", ".dxf");
}

bool BrowseSaveFilePdfUtf8(char* utf8Out, size_t utf8Cap, const char* defaultNameUtf8) {
  return SaveFileWithSuffix(utf8Out, utf8Cap, defaultNameUtf8, "plot.pdf",
                            "PDF (*.pdf);;All files (*)", ".pdf");
}

bool BrowseOpenFileGspackUtf8(char* utf8Out, size_t utf8Cap) {
  return OpenFile(utf8Out, utf8Cap, "GoSurvey Pack (*.gspack);;All files (*)");
}

bool BrowseSaveFileGspackUtf8(char* utf8Out, size_t utf8Cap, const char* defaultNameUtf8) {
  return SaveFileWithSuffix(utf8Out, utf8Cap, defaultNameUtf8, "project.gspack",
                            "GoSurvey Pack (*.gspack);;All files (*)", ".gspack");
}

bool BrowseOpenFileGstravUtf8(char* utf8Out, size_t utf8Cap) {
  return OpenFile(utf8Out, utf8Cap, "GoSurvey Traverse (*.gstrav);;All files (*)");
}

bool BrowseSaveFileGstravUtf8(char* utf8Out, size_t utf8Cap, const char* defaultNameUtf8) {
  return SaveFileWithSuffix(utf8Out, utf8Cap, defaultNameUtf8, "traverse.gstrav",
                            "GoSurvey Traverse (*.gstrav);;All files (*)", ".gstrav");
}

bool BrowseSaveFileTxtUtf8(char* utf8Out, size_t utf8Cap, const char* defaultNameUtf8) {
  return SaveFileWithSuffix(utf8Out, utf8Cap, defaultNameUtf8, "report.txt",
                            "Text (*.txt);;All files (*)", ".txt");
}

bool BrowseSaveFileRtfUtf8(char* utf8Out, size_t utf8Cap, const char* defaultNameUtf8) {
  return SaveFileWithSuffix(utf8Out, utf8Cap, defaultNameUtf8, "report.rtf",
                            "Rich Text (*.rtf);;All files (*)", ".rtf");
}

bool BrowseOpenFileGsdatUtf8(char* utf8Out, size_t utf8Cap) {
  return OpenFile(utf8Out, utf8Cap, "GoSurvey Traverse Command (*.gsdat);;All files (*)");
}

bool BrowseSaveFileGsdatUtf8(char* utf8Out, size_t utf8Cap, const char* defaultNameUtf8) {
  return SaveFileWithSuffix(utf8Out, utf8Cap, defaultNameUtf8, "traverse.gsdat",
                            "GoSurvey Traverse Command (*.gsdat);;All files (*)", ".gsdat");
}

bool BrowseSaveFileCsvUtf8(char* utf8Out, size_t utf8Cap, const char* defaultNameUtf8) {
  return SaveFile(utf8Out, utf8Cap, defaultNameUtf8, "points.csv", kPointFileFilter,
                  [](const QString& path, const QString& filter) {
    const auto suffix = pointfile::ExtensionToAppend(path.toUtf8().toStdString(), filter == "Text (*.txt)");
    return path + QString::fromLatin1(suffix.data(), static_cast<qsizetype>(suffix.size()));
  });
}

bool BrowseSaveFileSpreadsheetUtf8(char* utf8Out, size_t utf8Cap, const char* defaultNameUtf8) {
  return SaveFile(utf8Out, utf8Cap, defaultNameUtf8, "extract.xlsx", "Excel workbook (*.xlsx);;CSV (*.csv)",
                  [](const QString& path, const QString& filter) {
    if (path.endsWith(".xlsx", Qt::CaseInsensitive) || path.endsWith(".csv", Qt::CaseInsensitive))
      return path;
    return path + (filter == "CSV (*.csv)" ? ".csv" : ".xlsx");
  });
}

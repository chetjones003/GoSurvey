#include <GoSurvey/UI/FileDialogs.hpp>
#include <GoSurvey/UI/PointFileExt.hpp>

#include <QApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QLineEdit>
#include <algorithm>
#include <functional>
#include <utility>

namespace {

constexpr auto kPointFileFilter = "Point file (*.csv *.txt);;CSV (*.csv);;Text (*.txt);;All files (*)";

bool CopyPath(const QString& path, char* output, size_t capacity) {
  const QByteArray bytes = path.toUtf8();
  const auto length = static_cast<size_t>(bytes.size());
  if (bytes.isEmpty() || length >= capacity) return false;
  std::copy_n(bytes.constData(), length + 1, output);
  return true;
}

bool OpenFile(char* output, size_t capacity, const QString& filter, const QString& title = "Open file") {
  if (!output || capacity < 4) return false;
  return CopyPath(QFileDialog::getOpenFileName(QApplication::activeWindow(), title, {}, filter), output, capacity);
}

bool OpenFiles(std::vector<std::string>& output, const QString& filter) {
  output.clear();
  const auto files = QFileDialog::getOpenFileNames(QApplication::activeWindow(), "Open files", {}, filter);
  for (const auto& file : files) output.push_back(file.toUtf8().toStdString());
  return !output.empty();
}

using SavePath = std::function<QString(const QString&, const QString&)>;

class SaveFileDialog final : public QFileDialog {
public:
  explicit SaveFileDialog(SavePath path)
      : QFileDialog(QApplication::activeWindow(), "Save file"), m_Path(std::move(path)) {
    setOption(DontUseNativeDialog);
    setAcceptMode(AcceptSave);
  }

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
  SaveFileDialog dialog(std::move(path));
  dialog.setNameFilter(filter);
  dialog.selectFile(suggested && *suggested ? QString::fromUtf8(suggested) : fallback);
  return dialog.exec() == QDialog::Accepted && CopyPath(dialog.selectedFiles().value(0), output, capacity);
}

bool SaveFileWithSuffix(char* output, size_t capacity, const char* suggested, const QString& fallback,
                        const QString& filter, const QString& suffix) {
  return SaveFile(output, capacity, suggested, fallback, filter, [suffix](const QString& path, const QString&) {
    return path.endsWith(suffix, Qt::CaseInsensitive) ? path : path + suffix;
  });
}

} // namespace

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
  return CopyPath(QFileDialog::getExistingDirectory(QApplication::activeWindow(), "Choose folder"), utf8Out, utf8Cap);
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

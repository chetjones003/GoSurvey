#include <catch2/catch_test_macros.hpp>

#include <GoSurvey/Qt/QtFilePicker.hpp>
#include "EditorWindow.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QFile>
#include <QLineEdit>
#include <QListView>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QScopeGuard>
#include <QScreen>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QUuid>
#include <QUrl>

#include <algorithm>
#include <cstdio>

TEST_CASE("Import Points remembers the file picker folder", "[qt][file-picker]") {
  QStandardPaths::setTestModeEnabled(true);
  QTemporaryDir temp;
  REQUIRE(temp.isValid());
  const auto appData = qgetenv("APPDATA");
  const auto localAppData = qgetenv("LOCALAPPDATA");
  const auto restoreEnvironment = qScopeGuard([&] {
    if (appData.isNull()) qunsetenv("APPDATA");
    else qputenv("APPDATA", appData);
    if (localAppData.isNull()) qunsetenv("LOCALAPPDATA");
    else qputenv("LOCALAPPDATA", localAppData);
  });
  qputenv("APPDATA", temp.path().toLocal8Bit());
  qputenv("LOCALAPPDATA", temp.path().toLocal8Bit());
  int argc = 1;
  char name[] = "GoSurveyQtTests";
  char* argv[] = {name, nullptr};
  QApplication app(argc, argv);
  app.setOrganizationName("GoSurveyTests");
  app.setApplicationName("FilePicker-" + QUuid::createUuid().toString(QUuid::WithoutBraces));
  const auto clearSettings = qScopeGuard([] { QSettings().clear(); });

  const QDir root(temp.path());
  REQUIRE(root.mkdir("points"));
  REQUIRE(root.mkdir("other"));
  const auto pointFolder = root.filePath("points");
  const auto pointFile = root.filePath("points/points.csv");
  QFile csv(pointFile);
  REQUIRE(csv.open(QIODevice::WriteOnly));
  REQUIRE(csv.write("1,100,200,30,TEST\n") > 0);
  csv.close();

  EditorWindow window;
  auto& state = window.State();
  std::snprintf(state.defaultDrawingTemplatePathUtf8, sizeof(state.defaultDrawingTemplatePathUtf8),
                "%s", GOSURVEY_DEFAULT_TEMPLATE);
  window.Submit("NEW");
  REQUIRE(state.activeDrawingIdx > 0);

  const auto browse = [&](const QString& expected, bool chooseFile) {
    QString openedIn;
    QTimer::singleShot(0, &app, [&] {
      auto* transfer = qobject_cast<QDialog*>(QApplication::activeModalWidget());
      if (!transfer) return;
      auto* button = transfer->findChild<QPushButton*>("browsePointFile");
      if (button) {
        QTimer::singleShot(0, transfer, [&] {
          auto* picker = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
          if (!picker) return;
          openedIn = picker->directory().absolutePath();
          if (chooseFile) {
            const auto workArea = picker->screen()->availableGeometry().size();
            CHECK(picker->width() >= std::min(900, workArea.width() - 40));
            CHECK(picker->width() <= workArea.width());
            CHECK(picker->height() <= workArea.height());
            auto* sidebar = picker->findChild<QListView*>("sidebar");
            CHECK(sidebar != nullptr);
            if (sidebar) {
              CHECK(sidebar->width() >= picker->width() / 5);
              const auto links = picker->sidebarUrls();
              CHECK(links.value(0) == QUrl::fromLocalFile(QDir::homePath()));
              const int computer = static_cast<int>(links.indexOf(QUrl("file:")));
              CHECK(computer > 0);
              if (computer > 0) {
                const auto pc = sidebar->model()->index(computer, 0);
                CHECK(sidebar->sizeHintForIndex(pc).height() > sidebar->sizeHintForRow(0));
                sidebar->scrollTo(pc);
                const QPoint click = sidebar->visualRect(pc).topLeft() + QPoint(10, 4);
                QMouseEvent press(QEvent::MouseButtonPress, click, sidebar->viewport()->mapToGlobal(click),
                                  Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                QApplication::sendEvent(sidebar->viewport(), &press);
                QMouseEvent release(QEvent::MouseButtonRelease, click, sidebar->viewport()->mapToGlobal(click),
                                    Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
                QApplication::sendEvent(sidebar->viewport(), &release);
                CHECK(picker->directory().absolutePath() == openedIn);
              }
            }
            picker->setDirectory(pointFolder);
            picker->selectFile("points.csv");
            QMetaObject::invokeMethod(picker, "accept");
          } else {
            picker->setDirectory(root.filePath("other"));
          }
          if (picker->isVisible()) picker->reject();
        });
        button->click();
      }
      if (chooseFile) {
        if (auto* header = transfer->findChild<QCheckBox*>("pointFileHeader")) header->setChecked(false);
        if (auto* apply = transfer->findChild<QPushButton*>("applyPointFile")) apply->click();
      }
      transfer->reject();
    });
    window.Submit("IMPORTPOINTS");
    CHECK(openedIn == expected);
  };

  browse(QDir::homePath(), true);
  CHECK(state.drawing.surveyPoints.size() == 1);
  browse(pointFolder, false);
  browse(pointFolder, false);
  CHECK(QtFilePicker(nullptr, "Open PDF").directory().absolutePath() == QDir::homePath());
  QtFilePicker::RememberOpenFile("Open file", "PDF (*.pdf)", pointFile);
  CHECK(QtFilePicker(nullptr, "Open file", {}, "PDF (*.pdf)").directory().absolutePath() == pointFolder);
  CHECK(QtFilePicker(nullptr, "Open file", {}, "Drawings (*.dwg)").directory().absolutePath() == QDir::homePath());
  CHECK(QFile::remove(pointFile));
  CHECK(root.rmdir("points"));
  browse(QDir::homePath(), false);

  auto* owner = new QWidget;
  QTimer::singleShot(0, owner, &QObject::deleteLater);
  CHECK(QtFilePicker::getOpenFileName(owner, "Open drawing").isEmpty());

  {
    const auto oldDirectory = QDir::currentPath();
    const auto restoreDirectory = qScopeGuard([&] { QDir::setCurrent(oldDirectory); });
    REQUIRE(QDir::setCurrent(root.absolutePath()));
    QtFilePicker relativeFile(nullptr, "Select point cloud", "other\\site.e57", "Point cloud (*.e57)");
    CHECK(relativeFile.directory().absolutePath() == root.filePath("other"));
    CHECK(relativeFile.selectedFiles().value(0) == root.filePath("other/site.e57"));
    QtFilePicker relativeDirectory(nullptr, "Choose project folder", "other", {}, QFileDialog::Directory);
    CHECK(relativeDirectory.directory().absolutePath() == root.filePath("other"));
    QtFilePicker bareName(nullptr, "Save report", "report", "PDF (*.pdf)", QFileDialog::AnyFile, QFileDialog::AcceptSave);
    CHECK(bareName.directory().absolutePath() == QDir::homePath());
  }

  const QString filters = "PDF (*.pdf);;Text (*.txt);;All files (*)";
  const auto save = [&](const QString& typed, const QString& format, bool expectOverwrite,
                        QtFilePicker::SaveSuffix suffix = QtFilePicker::SaveSuffix::IfMissing) {
    bool overwriteShown = false;
    QTimer::singleShot(0, &app, [&] {
      auto* picker = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
      if (!picker) return;
      picker->selectNameFilter(format);
      if (auto* field = picker->findChild<QLineEdit*>("fileNameEdit")) field->setText(typed);
      if (expectOverwrite) {
        QTimer::singleShot(0, picker, [&] {
          if (auto* confirm = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
            overwriteShown = confirm->standardButtons().testFlag(QMessageBox::Yes);
            confirm->done(QMessageBox::No);
          }
        });
      }
      QMetaObject::invokeMethod(picker, "accept");
      if (picker->isVisible()) picker->reject();
    });
    QString selected = "PDF (*.pdf)";
    const auto result = QtFilePicker::getSaveFileName(nullptr, "Save report", root.absolutePath(),
                                                    filters, &selected, suffix);
    CHECK(overwriteShown == expectOverwrite);
    if (!result.isEmpty()) CHECK(selected == format);
    return result;
  };

  CHECK(save("report", "Text (*.txt)", false) == root.filePath("report.txt"));
  CHECK(save("report", "All files (*)", false) == root.filePath("report"));
  CHECK(save("report.CSV", "Text (*.txt)", false) == root.filePath("report.CSV"));
  QFile report(root.filePath("report.pdf"));
  REQUIRE(report.open(QIODevice::WriteOnly));
  report.close();
  CHECK(save("report", "PDF (*.pdf)", true).isEmpty());
  QFile namedReport(root.filePath("report.txt.pdf"));
  REQUIRE(namedReport.open(QIODevice::WriteOnly));
  namedReport.close();
  CHECK(save("report.txt", "PDF (*.pdf)", true, QtFilePicker::SaveSuffix::Required).isEmpty());
}

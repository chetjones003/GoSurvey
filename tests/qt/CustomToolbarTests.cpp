#include <catch2/catch_test_macros.hpp>

#include "EditorCustomToolbars.hpp"
#include "EditorWindow.hpp"

#include <QApplication>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QScreen>
#include <QSettings>
#include <QStyle>
#include <QStyleOptionToolBar>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>

TEST_CASE("Custom toolbar edits become available only after saving", "[qt][toolbars]") {
  int argc = 1;
  char name[] = "toolbar-test";
  char* argv[] = {name, nullptr};
  QApplication app(argc, argv);
  QTemporaryDir settingsDirectory;
  REQUIRE(settingsDirectory.isValid());
  QSettings settings(settingsDirectory.filePath("editor.ini"), QSettings::IniFormat);
  QMainWindow window;
  window.show();
  QMenu view(&window);
  QString submitted;
  EditorCustomToolbars toolbars(window, view, settings,
      {{"line", "LINE", "Create a line", "L", "line"}, {"inverse", "INVERSE", {}, {}, {}}},
      [&](const QString& command) { submitted = command; }, {},
      [](const QString&) { return QApplication::style()->standardIcon(QStyle::SP_ArrowRight); });

  auto edit = [&](bool save) {
    QTimer::singleShot(0, &window, [save] {
      auto* dialog = QApplication::activeModalWidget();
      REQUIRE(dialog);
      dialog->findChild<QPushButton*>("customToolbarNew")->click();
      auto* name = dialog->findChild<QLineEdit*>("customToolbarName");
      QKeyEvent rename(QEvent::KeyPress, 0, Qt::NoModifier, "Drafting");
      QApplication::sendEvent(name, &rename);
      auto* commands = dialog->findChild<QListWidget*>("customToolbarCommands");
      REQUIRE(commands->count() == 2);
      CHECK(commands->item(0)->icon().isNull());
      CHECK_FALSE(commands->item(1)->icon().isNull());
      commands->setCurrentRow(1);
      dialog->findChild<QPushButton*>("customToolbarAdd")->click();
      auto* entries = dialog->findChild<QListWidget*>("customToolbarEntries");
      REQUIRE(entries->count() == 1);
      CHECK_FALSE(entries->item(0)->icon().isNull());
      dialog->findChild<QDialogButtonBox*>()->button(
          save ? QDialogButtonBox::Save : QDialogButtonBox::Cancel)->click();
    });
    view.actions().first()->menu()->actions().first()->trigger();
  };

  edit(false);
  CHECK(window.findChildren<QToolBar*>().isEmpty());
  edit(true);
  const auto bars = window.findChildren<QToolBar*>();
  REQUIRE(bars.size() == 1);
  CHECK(bars.first()->isVisible());
  CHECK(bars.first()->windowTitle() == "Drafting");
  REQUIRE(bars.first()->actions().size() == 1);
  auto* button = qobject_cast<QToolButton*>(bars.first()->widgetForAction(bars.first()->actions().first()));
  REQUIRE(button);
  CHECK(button->text() == "LINE");
  button->click();
  CHECK(submitted == "line");

  window.addToolBar(Qt::LeftToolBarArea, bars.first());
  window.show();
  QApplication::processEvents();
  const auto toolbarMenu = view.actions().first()->menu();
  const auto toggle = toolbarMenu->actions().last();
  toggle->trigger();
  CHECK(bars.first()->isHidden());
  toolbars.Save(settings);
  const auto layout = window.saveState();
  QMainWindow restarted;
  QMenu restartedView(&restarted);
  EditorCustomToolbars restored(restarted, restartedView, settings,
      {{"line", "LINE", "Create a line", "L", {}}}, [](const QString&) {});
  REQUIRE(restarted.restoreState(layout));
  restarted.show();
  QApplication::processEvents();
  const auto restoredBars = restarted.findChildren<QToolBar*>();
  REQUIRE(restoredBars.size() == 1);
  CHECK(restarted.toolBarArea(restoredBars.first()) == Qt::LeftToolBarArea);
  CHECK(restoredBars.first()->isHidden());
  restartedView.actions().first()->menu()->actions().last()->trigger();
  CHECK_FALSE(restoredBars.first()->isHidden());

  auto* floating = restoredBars.first();
  QApplication::processEvents();
  QStyleOptionToolBar toolbarStyle;
  toolbarStyle.initFrom(floating);
  toolbarStyle.features = QStyleOptionToolBar::Movable;
  const QPoint handle = floating->style()->subElementRect(QStyle::SE_ToolBarHandle, &toolbarStyle, floating).center();
  const QPoint screenPoint = floating->mapToGlobal(handle);
  const QPoint disconnected = restarted.screen()->availableGeometry().bottomRight() + QPoint(150, 150);
  auto drag = [&](QEvent::Type type, const QPoint& point, Qt::MouseButton button, Qt::MouseButtons held) {
    QMouseEvent event(type, floating->mapFromGlobal(point), point, button, held, Qt::NoModifier);
    QApplication::sendEvent(floating, &event);
  };
  drag(QEvent::MouseButtonPress, screenPoint, Qt::LeftButton, Qt::LeftButton);
  drag(QEvent::MouseMove, disconnected, Qt::NoButton, Qt::LeftButton);
  drag(QEvent::MouseMove, disconnected + QPoint(10, 10), Qt::NoButton, Qt::LeftButton);
  drag(QEvent::MouseButtonRelease, disconnected + QPoint(10, 10), Qt::LeftButton, Qt::NoButton);
  REQUIRE(floating->isFloating());
  floating->move(disconnected);
  const auto floatingLayout = restarted.saveState();
  QMainWindow moved;
  QMenu movedView(&moved);
  EditorCustomToolbars movedToolbars(moved, movedView, settings,
      {{"line", "LINE", {}, {}, {}}}, [](const QString&) {});
  REQUIRE(moved.restoreState(floatingLayout));
  const auto movedBars = moved.findChildren<QToolBar*>();
  REQUIRE(movedBars.size() == 1);
  REQUIRE(movedBars.first()->isFloating());
  movedToolbars.RecoverFloatingToolbars();
  const QRect available = moved.screen()->availableGeometry();
  QToolBar* recovered = movedBars.first();
  CHECK(available.contains(recovered->frameGeometry().topLeft()));

  recovered->move(available.right(), available.center().y());
  REQUIRE(recovered->frameGeometry().left() == available.right());
  movedToolbars.RecoverFloatingToolbars();
  CHECK(recovered->frameGeometry().left() < available.right());

  recovered->move(available.topLeft() + QPoint(80, 80));
  const auto reachable = recovered->frameGeometry();
  movedToolbars.RecoverFloatingToolbars();
  CHECK(recovered->frameGeometry() == reachable);
}

TEST_CASE("Toolbar import keeps unavailable commands and defaults to keeping both names", "[qt][toolbars]") {
  int argc = 1;
  char name[] = "toolbar-test";
  char* argv[] = {name, nullptr};
  QApplication app(argc, argv);
  QTemporaryDir directory;
  REQUIRE(directory.isValid());
  const auto path = directory.filePath("field.gstoolbar");
  const auto exportedPath = directory.filePath("field-out");
  QFile file(path);
  REQUIRE(file.open(QIODevice::WriteOnly));
  const QByteArray contents = R"({"format":"GoSurveyToolbar","version":1,"toolbar":{
      "name":"Field","display":"icons","entries":["futurestakeout",null,"line"]}})";
  REQUIRE(file.write(contents) == contents.size());
  file.close();

  QSettings settings(directory.filePath("editor.ini"), QSettings::IniFormat);
  QMainWindow window;
  QMenu view(&window);
  EditorCustomToolbars toolbars(window, view, settings,
      {{"line", "LINE", "Create a line", "L", {}}}, [](const QString&) {});
  QTimer::singleShot(0, &window, [&] {
    auto* dialog = QApplication::activeModalWidget();
    REQUIRE(dialog);
    auto import = [&](bool duplicate) {
      QTimer::singleShot(0, dialog, [&, duplicate] {
        auto* picker = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
        REQUIRE(picker);
        picker->selectFile(path);
        QMetaObject::invokeMethod(picker, "accept");
        if (duplicate) QTimer::singleShot(0, dialog, [] {
          auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
          REQUIRE(box);
          REQUIRE(box->defaultButton());
          CHECK(box->defaultButton()->text() == "Keep Both");
          box->defaultButton()->click();
        });
      });
      dialog->findChild<QPushButton*>("customToolbarImport")->click();
    };
    import(false);
    import(true);
    QTimer::singleShot(0, dialog, [&] {
      auto* picker = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
      REQUIRE(picker);
      picker->selectFile(exportedPath);
      QMetaObject::invokeMethod(picker, "accept");
    });
    dialog->findChild<QPushButton*>("customToolbarExport")->click();
    dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
  });
  view.actions().first()->menu()->actions().first()->trigger();
  QFile exported(exportedPath + ".gstoolbar");
  REQUIRE(exported.open(QIODevice::ReadOnly));
  const auto exportedToolbar = QJsonDocument::fromJson(exported.readAll()).object().value("toolbar").toObject();
  CHECK(exportedToolbar.value("name").toString() == "Field (2)");
  CHECK(exportedToolbar.value("display").toString() == "icons");
  const auto exportedEntries = exportedToolbar.value("entries").toArray();
  REQUIRE(exportedEntries.size() == 3);
  CHECK(exportedEntries[0].toString() == "futurestakeout");
  CHECK(exportedEntries[1].isNull());
  CHECK(exportedEntries[2].toString() == "line");
  const auto bars = window.findChildren<QToolBar*>();
  REQUIRE(bars.size() == 2);
  CHECK(bars[0]->windowTitle() == "Field");
  CHECK(bars[1]->windowTitle() == "Field (2)");
  const auto actions = bars.first()->actions();
  REQUIRE(actions.size() == 3);
  CHECK(actions[0]->text() == "FUTURESTAKEOUT");
  CHECK_FALSE(actions[0]->isEnabled());
  CHECK(actions[1]->isSeparator());
  CHECK(actions[2]->isEnabled());

  toolbars.Save(settings);
  QMainWindow upgraded;
  QMenu upgradedView(&upgraded);
  EditorCustomToolbars upgradedToolbars(upgraded, upgradedView, settings,
      {{"line", "LINE", {}, {}, {}}, {"futurestakeout", "Stakeout", {}, {}, {}}}, [](const QString&) {});
  const auto upgradedBars = upgraded.findChildren<QToolBar*>();
  REQUIRE(upgradedBars.size() == 2);
  REQUIRE(upgradedBars.first()->actions().size() == 3);
  CHECK(upgradedBars.first()->actions().first()->isEnabled());
  CHECK(upgradedBars.first()->actions().first()->text() == "Stakeout");
}

TEST_CASE("The editor offers both ribbon and command-line commands in the customizer", "[qt][toolbars]") {
  int argc = 1;
  char name[] = "toolbar-command-test";
  char* argv[] = {name, nullptr};
  QApplication app(argc, argv);
  EditorWindow window;
  auto* view = window.findChild<QMenu*>("viewMenu");
  REQUIRE(view);
  QMenu* toolbars = nullptr;
  for (auto* action : view->actions())
    if (action->text() == "Toolbars") toolbars = action->menu();
  REQUIRE(toolbars);
  QTimer::singleShot(0, &window, [] {
    auto* dialog = QApplication::activeModalWidget();
    REQUIRE(dialog);
    const auto* commands = dialog->findChild<QListWidget*>("customToolbarCommands");
    REQUIRE(commands);
    QStringList ids;
    for (int row = 0; row < commands->count(); ++row)
      ids.append(commands->item(row)->data(Qt::UserRole).toString());
    CHECK(ids.contains("plot"));
    CHECK(ids.contains("filedia"));
    CHECK(ids.contains("line"));
    dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Cancel)->click();
  });
  toolbars->actions().first()->trigger();
}

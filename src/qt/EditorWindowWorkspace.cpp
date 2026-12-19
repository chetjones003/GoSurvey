#include "EditorWindow.hpp"
#include "EditorViewFrameDialog.hpp"
#include "EditorSheetsDialog.hpp"
#include "EditorSampleLinesDialog.hpp"
#include "EditorSectionSheetsDialog.hpp"
#include "EditorViewport.hpp"
#include "AdjustmentWindow.hpp"
#include "DrawingDocumentTabBar.hpp"
#include "EditorChrome.hpp"
#include <GoSurvey/Qt/EditorToolspace.hpp>
#include "QtTheme.hpp"
#include "QtAppearance.hpp"
#include "QtText.hpp"
#include "UserPrefs.hpp"
#include <QAbstractButton>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QColor>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QInputDialog>
#include <QKeyEvent>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QPalette>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSizeGrip>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QStatusBar>
#include <QStyle>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>
#include <QWidgetAction>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <utility>

void InstallDrawingDocumentTabStripImpl(QMainWindow* window, QTabBar* tabs);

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
  const bool darkPalette = qApp->palette().color(QPalette::Window).lightness() <= 128;
  const QColor disabledInk(QtNeutral(darkPalette, 13));
  for (int y = 0; y < disabled.height(); ++y) for (int x = 0; x < disabled.width(); ++x) {
    auto color = disabled.pixelColor(x, y);
    if (color.alpha()) disabled.setPixelColor(x, y, QColor(disabledInk.red(), disabledInk.green(),
                                                           disabledInk.blue(), color.alpha()));
  }
  result.addPixmap(QPixmap::fromImage(disabled), QIcon::Disabled);
  return result;
}

void ApplyCommandSuggestionAppearance(QListView* suggestions, bool dark) {
  if (!suggestions) return;
  const QColor background = QColor(QtNeutral(dark, 3, 1));
  QPalette palette = suggestions->palette();
  palette.setColor(QPalette::Window, background);
  palette.setColor(QPalette::Base, background);
  suggestions->setPalette(palette);
  suggestions->setAutoFillBackground(true);
  if (auto* viewport = suggestions->viewport()) {
    viewport->setPalette(palette);
    viewport->setAutoFillBackground(true);
  }
  suggestions->setStyleSheet(QtApplyTheme(dark ? QString::fromLatin1(
      "QListView#commandSuggestionPopup { background-color:@n3@; color:@n18@; "
      "border:1px solid @n6@; border-radius:7px; padding:4px; outline:none; }"
      "QListView#commandSuggestionPopup::viewport { background-color:@n3@; }"
      "QListView#commandSuggestionPopup::item { padding:4px 10px; min-height:22px; border:1px solid transparent; border-radius:4px; margin:1px 0; }"
      "QListView#commandSuggestionPopup::item:hover { background:rgba(255,255,255,14); color:@n19@; }"
      "QListView#commandSuggestionPopup::item:selected { background:@selection@; color:#fff8f0; border:1px solid @edge@; }")
      : QString::fromLatin1(
      "QListView#commandSuggestionPopup { background-color:@n1@; color:@n19@; "
      "border:1px solid @n5@; border-radius:7px; padding:4px; outline:none; }"
      "QListView#commandSuggestionPopup::viewport { background-color:@n1@; }"
      "QListView#commandSuggestionPopup::item { padding:4px 10px; min-height:22px; border:1px solid transparent; border-radius:4px; margin:1px 0; }"
      "QListView#commandSuggestionPopup::item:hover { background:rgba(24,38,56,10); color:@n20@; }"
      "QListView#commandSuggestionPopup::item:selected { background:@selection@; color:@n19@; border:1px solid @edge@; }"), dark));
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
  themes->setObjectName("editorAppearanceActions");
  for (bool light : {false, true}) {
    auto* action = appearance->addAction(light ? "Classic light" : "Graphite");
    action->setCheckable(true); action->setChecked(qApp->property("cadLightTheme").toBool() == light); themes->addAction(action);
    action->setData(light);
    connect(action, &QAction::triggered, this, [this, light] { SetEditorAppearance(light); });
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
  // One tree per tab (REQ-142). Prospector is created first inside toolspace::BuildPanel so it stays the dock's first tree.
  toolspace::PanelCallbacks toolspaceCallbacks;
  toolspaceCallbacks.contextMenu = [this](QTreeWidget* tree, const QPoint& position) {
    ShowToolspaceContextMenu(tree, position);
  };
  toolspaceCallbacks.itemActivated = [this](QTreeWidgetItem* item) {
    if (item == nullptr) return;
    const auto index = item->data(0, Qt::UserRole);
    if (index.isValid()) {
      SwitchDrawing(index.toInt());
      return;
    }
    const QString kind = item->data(0, Qt::UserRole + 1).toString();
    if (kind == QStringLiteral("pointLabelStyle")) {
      const QString styleName = item->data(0, Qt::UserRole + 3).toString();
      if (!styleName.isEmpty()) EditPointLabelStyle(styleName);
    }
    if (kind == QStringLiteral("pointStyle")) {
      const QString styleName = item->data(0, Qt::UserRole + 3).toString();
      if (!styleName.isEmpty()) EditPointStyle(styleName);
    }
  };
  toolspaceCallbacks.describeSelection = [this](QTreeWidget* tree, QTreeWidgetItem* item) {
    return DescribeToolspaceSelection(tree, item);
  };
  toolspaceCallbacks.refreshProject = [this] { Submit("REFRESH"); };
  toolspaceCallbacks.addPdf = [this] { Submit("ADDPDFTOPROJECT"); };
  toolspaceCallbacks.projectHealth = [this] { Submit("PROJECTHEALTH"); };

  const toolspace::PanelWidgets ts = toolspace::BuildPanel(this, toolspaceCallbacks);
  m_Toolspace = ts.prospectorTree;
  m_ToolspaceProject = ts.projectTree;
  m_ToolspaceSettings = ts.settingsTree;
  m_ToolspaceRefresh = ts.refreshButton;
  m_ToolspaceAddPdf = ts.addPdfButton;
  m_ToolspaceProjectHealth = ts.projectHealthButton;
  ts.tabs->setCurrentIndex(ToolspaceTabIndex(AppCommandState::ToolspaceTab::Prospector));
  // Connected after the initial tabs exist, so building the tab bar does not overwrite the saved tab.
  connect(ts.tabs, &QTabWidget::currentChanged, this, [this](int index) { m_State.toolspaceTab = ToolspaceTabFromIndex(index); });
  m_ToolspaceDock = makeDock("Toolspace", "toolspaceDock", Qt::RightDockWidgetArea, ts.container);
  toolspace::InstallDockTitleBar(m_ToolspaceDock, "Toolspace", toolspace::DockEmblem::Toolspace);
  BuildPropertiesPanel();
  m_PropertiesScroll->setMinimumWidth(0);
  m_PropertiesDock = makeDock("Properties", "propertiesDock", Qt::LeftDockWidgetArea, m_PropertiesScroll);
  toolspace::InstallDockTitleBar(m_PropertiesDock, "Properties", toolspace::DockEmblem::Properties);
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
          resizeDocks({dock}, {dock == m_PropertiesDock ? 260 : 260}, Qt::Horizontal);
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
  m_Command->setPlaceholderText("Type a command");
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
  m_CommandSuggestions->setAttribute(Qt::WA_TranslucentBackground, false);
  ApplyCommandSuggestionAppearance(m_CommandSuggestions, !qApp->property("cadLightTheme").toBool());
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

bool EditorWindow::eventFilter(QObject* watched, QEvent* event) {
  if (InPlaceTextEditorEvent(watched, event)) return true;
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

void EditorWindow::changeEvent(QEvent* event) {
  QMainWindow::changeEvent(event);
  if (event->type() == QEvent::ApplicationPaletteChange || event->type() == QEvent::StyleChange) {
    UpdateChromeIcons();
    RefreshRecentDrawings();
    RefreshRecentProjects();
    const bool dark = !qApp->property("cadLightTheme").toBool();
    if (m_ToolspaceDock) toolspace::ApplyAppearance(m_ToolspaceDock, dark);
    if (m_PropertiesDock) toolspace::ApplyDockTitleBarAppearance(m_PropertiesDock, dark);
    if (auto* layersDock = findChild<QDockWidget*>("layerManagerDock"))
      toolspace::ApplyDockTitleBarAppearance(layersDock, dark);
    if (auto* alignDock = findChild<QDockWidget*>("alignmentLayoutDock"))
      toolspace::ApplyDockTitleBarAppearance(alignDock, dark);
    if (auto* outlierDock = findChild<QDockWidget*>("outlierInspector"))
      toolspace::ApplyDockTitleBarAppearance(outlierDock, dark);
    if (auto* pipePalette = findChild<QDialog*>("pipeFittingPalette"); pipePalette && pipePalette->isVisible())
      ShowPipeFittingPalette();
    ApplySurveyReportsAppearance(dark);
    ApplyRibbonAppearance(dark);
    ApplyCommandSuggestionAppearance(m_CommandSuggestions, dark);
    const QIcon searchIcon(QtAsset(dark ? "icons/search_dark.svg" : "icons/search_light.svg"));
    if (auto* search = findChild<QLineEdit*>("recentDrawingSearch"))
      if (auto* icon = search->findChild<QAction*>("recentDrawingSearchIcon")) icon->setIcon(searchIcon);
    if (auto* search = findChild<QLineEdit*>("recentProjectSearch"))
      if (auto* icon = search->findChild<QAction*>("recentProjectSearchIcon")) icon->setIcon(searchIcon);
    for (auto* heading : findChildren<QLabel*>("propertiesSectionHeading"))
      heading->setStyleSheet(QtPropertiesSectionHeadingStyle(dark));
    for (auto* value : findChildren<QLabel*>())
      if (value->property("propertiesReadOnly").toBool())
        value->setStyleSheet(QString("color:%1; font-weight:500;").arg(QtNeutral(dark, 15)));
    for (auto* badge : findChildren<QLabel*>()) {
      const QString axis = badge->property("propertiesAxisBadge").toString();
      if (axis.isEmpty()) continue;
      const QString background = axis == "X" ? (dark ? "#663f3c" : QtNeutral(dark, 2))
          : axis == "Y" ? (dark ? "#3d5e4b" : QtNeutral(dark, 2)) : (dark ? "#394e69" : QtNeutral(dark, 2));
      const QString color = axis == "X" ? (dark ? "#ff9c91" : "#8f3b35")
          : axis == "Y" ? (dark ? "#92d9a6" : "#356648") : (dark ? "#9bc2ff" : "#3b5c83");
      const QString edge = axis == "X" ? (dark ? "#7b4d49" : "#e1c6c3")
          : axis == "Y" ? (dark ? "#497055" : "#c5d8ca") : (dark ? "#465f7d" : QtNeutral(dark, 5));
      badge->setStyleSheet(QString("background:%1; color:%2; border:1px solid %3; border-radius:3px; font-weight:600;")
                               .arg(background, color, edge));
    }
  }
  if (event->type() == QEvent::WindowStateChange) {
    if (auto* grip = findChild<QSizeGrip*>("editorResizeGrip"))
      grip->setVisible(!isMaximized() && !isFullScreen());
  }
}

void EditorWindow::SetEditorAppearance(bool light) {
  if (qApp->property("cadLightTheme").toBool() == light) return;
  ApplyQtAppearance(*qApp, light);
  QSettings().setValue("editor/lightTheme", light);
  if (auto* themes = findChild<QActionGroup*>("editorAppearanceActions")) {
    for (auto* action : themes->actions())
      action->setChecked(action->data().toBool() == light);
  }
  UpdateChromeIcons();
  RefreshRecentDrawings();
  RefreshRecentProjects();
  Refresh();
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
    const int maximum = compact ? QWIDGETSIZE_MAX : 370;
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

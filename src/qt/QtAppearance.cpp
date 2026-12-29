#include "QtAppearance.hpp"
#include "CompactStyle.hpp"
#include "GoSurvey/Qt/WindowPlacement.hpp"
#include <GoSurvey/Qt/WindowChrome.hpp>
#include "QtTheme.hpp"
#include <QApplication>
#include <QFont>
#include <QPalette>

namespace {
QString StartPageStyle(bool dark) {
  return QtApplyTheme(QString::fromLatin1(R"(
  QScrollArea#startSidebar { background:@n3/2@; border:0; border-right:1px solid @n5/4@; }
  QWidget#startSidebarBody, QScrollArea#startPageScroll { background:transparent; border:0; }
  QPushButton[startNav="true"] { text-align:left; color:@n17@; background:transparent; border:1px solid transparent; border-radius:6px; padding:0 10px; min-height:28px; font-size:12px; font-weight:500; }
  QPushButton[startNav="true"]:hover { background:@n5/3@; color:@n20@; }
  QPushButton[startNav="true"]:pressed { background:@selection@; color:@onTint@; }
  QPushButton[startNav="true"]:focus { border-color:@strong@; }
  QPushButton#startNewProject { color:white; background:@fill@; border-color:@strong@; min-height:32px; font-weight:600; }
  QPushButton#startNewProject:hover { color:white; background:@fillHover@; }
  QPushButton#startNewProject:pressed { color:white; background:@fillPressed@; }
  QPushButton#startNewProject:focus { border-color:@linkHover@; }
  QLabel#startSidebarCaption { color:@n11/12@; font-size:11px; font-weight:600; letter-spacing:1px; padding:0 0 2px 11px; background:transparent; }
  QLabel#startVersion { color:@n11/12@; font-size:11px; padding-left:11px; background:transparent; }
  QLabel#startSectionHeading { color:@n20@; font-size:16px; font-weight:600; background:transparent; }
  QToolButton#recentSeeAll, QToolButton#projectsSeeAll { color:@link@; background:transparent; border:1px solid transparent; font-size:12px; font-weight:600; padding:3px 6px; }
  QToolButton#recentSeeAll:hover, QToolButton#projectsSeeAll:hover { color:@linkHover@; }
  QToolButton#recentSeeAll:focus, QToolButton#projectsSeeAll:focus { border-color:@strong@; }
  QFrame#recentViewSwitch { background:@n3/2@; border:1px solid @n6/5@; border-radius:6px; }
  QFrame#recentViewSwitch QToolButton { color:@n13@; background:transparent; border:1px solid transparent; border-radius:4px; padding:2px 9px; font-size:12px; }
  QFrame#recentViewSwitch QToolButton:hover { color:@n19@; }
  QFrame#recentViewSwitch QToolButton:checked { color:@n20@; background:@n5/1@; border-color:@n7/5@; }
  QFrame#recentViewSwitch QToolButton:focus { border-color:@strong@; }
  QToolButton#recentDrawingTile, QToolButton#recentProjectTile { background:@n4/1@; border:1px solid @n6/4@; border-top-color:@n7/4@; border-radius:8px; padding:0; }
  QToolButton#recentDrawingTile:hover, QToolButton#recentProjectTile:hover { background:@n5/1@; border-color:@n8/8@; }
  QToolButton#recentDrawingTile:focus, QToolButton#recentProjectTile:focus { border-color:@strong@; }
  QLabel#startTileTitle { color:@n19@; font-size:13px; font-weight:600; background:transparent; }
  QPushButton#startTileLink { color:@link@; background:transparent; border:0; padding:0; min-width:0; min-height:0; font-size:11px; font-weight:600; text-align:left; }
  QPushButton#startTileLink:hover, QPushButton#startTileLink:focus { color:@linkHover@; text-decoration:underline; }
  QLabel#startTileDetail { color:@n13@; font-size:11px; background:transparent; }
  QToolButton#recentDrawingMore { color:@n14@; background:transparent; border:1px solid transparent; border-radius:4px; padding:0; font-size:16px; }
  QToolButton#recentDrawingMore:hover { color:@n20@; background:@n6/3@; }
  QToolButton#recentDrawingMore:focus { border-color:@strong@; }
  QLabel#recentDrawingEmptyState, QLabel#recentProjectsEmptyState { color:@n13@; background:transparent; border:1px solid @n5/4@; border-radius:8px; padding:14px; font-size:12px; }
  QWidget#projectHomePage { background:@n2@; }
  QWidget#projectHomeBody, QScrollArea#projectHomeScroll { background:transparent; border:0; }
  QLabel#projectHomeTitle { color:@n20@; font-size:16px; font-weight:600; background:transparent; }
  QLabel#projectHomeHeading { color:@n20@; font-size:13px; font-weight:600; background:transparent; }
  QLabel#projectHomeText { color:@n19@; font-size:12px; background:transparent; }
  QLabel#projectHomeDetail, QLabel#projectHomeNote { color:@n13@; font-size:12px; background:transparent; }
  QLabel#projectHomeTag { color:@warn@; border:1px solid @warn@; border-radius:6px; padding:2px 8px; font-size:11px; font-weight:600; }
  QFrame#projectHomePanel { background:@n4/1@; border:1px solid @n6/4@; border-top-color:@n7/4@; border-radius:8px; }
  QWidget#projectHomeFirstRow { background:transparent; border:0; }
  QWidget#projectHomeRow { background:transparent; border:0; border-top:1px solid @n6/3@; }
  QPushButton#projectHomeLink { color:@link@; background:transparent; border:1px solid transparent; border-radius:5px; padding:1px 5px; min-width:0; min-height:0; font-size:12px; font-weight:600; }
  QPushButton#projectHomeLink:hover { color:@linkHover@; background:@n6/3@; }
  QPushButton#projectHomeLink:focus { border-color:@strong@; }
  QPushButton#projectHomeLink:disabled { color:@n9/10@; background:transparent; }
  QPushButton#projectHomeLink[quiet="true"] { color:@n13@; }
  QPushButton#projectHomeLink[quiet="true"]:hover { color:@n19@; }
  QToolButton#projectHomeDrawing { background:@n4/1@; border:1px solid @n6/4@; border-top-color:@n7/4@; border-radius:8px; padding:0; }
  QToolButton#projectHomeDrawing:hover { background:@n5/1@; border-color:@n8/8@; }
  QToolButton#projectHomeDrawing:focus { border-color:@strong@; }
)"), dark);
}

/// A ribbon: its buttons and fields, and a recessed tray holding one raised card per panel. The main window's ribbon, the
/// Layers panel beside it and the PDF window's ribbon all take these rules.
QString RibbonStyle(bool dark) {
  QString style;
  for (const char* deck : {"#ribbon", "#ribbonSharedLayers", "#pdfRibbon"})
    style += QtApplyTheme(QString::fromLatin1(R"(
    %1::pane { border:1px solid @n5/4@; border-radius:7px; background:@n2/3@; top:-1px; }
    %1 QTabBar { background:transparent; }
    %1 QToolButton { font-size:11px; color:@n18@; padding:1px 4px; border:1px solid transparent; border-radius:5px; background:transparent; }
    %1 QToolButton[popupMode="1"] { padding-right:16px; }
    %1 QToolButton:hover { background:@n6/2@; border-color:@n8/5@; color:@n20@; }
    %1 QToolButton:pressed, %1 QToolButton:checked, %1 QToolButton:open { background:@selection@; border-color:@strong@; color:%3; }
    %1 QToolButton:disabled { color:@n11/9@; background:transparent; border-color:transparent; }
    %1 QToolButton::menu-indicator { subcontrol-origin:padding; subcontrol-position:right center; right:3px; width:8px; height:8px; }
    %1 QToolButton::menu-button { border:0; width:12px; }
    %1 QComboBox { font-size:11px; padding:0 20px 0 6px; min-height:16px; border-radius:4px; background:@n3/1@; border:1px solid @n5@; }
    %1 QAbstractSpinBox { font-size:11px; padding:0 22px 0 6px; min-height:16px; border-radius:4px; background:@n3/1@; border:1px solid @n5@; }
    %1 QComboBox:hover, %1 QAbstractSpinBox:hover { background:@n4/1@; border-color:@n7/8@; }
    %1 QComboBox:on, %1 QComboBox:focus { border-color:@strong@; }
    %1 QWidget[ribbonPanel="true"], %1 QToolButton[ribbonCard="true"] { %2 }
    %1 QToolButton[ribbonCard="true"]:hover { background:@n6/2@; border-color:@edge@; }
    %1 QToolButton[ribbonCard="true"]:open { background:@selection@; border-color:@strong@; }
)").arg(QLatin1String(deck), QtCardRules(dark), dark ? "#fff7ec" : QtNeutral(false, 19)), dark);
  return style + QtApplyTheme(QStringLiteral(R"(
    #ribbonSharedLayers { border:1px solid @n5/4@; border-radius:7px; background:@n2/3@; }
    #ribbonMinimize { border:1px solid transparent; border-radius:5px; padding:0; background:transparent; }
    #ribbonMinimize:hover { background:@n5/3@; border-color:@n7/5@; }
    #ribbonPanelLabel { color:@n13/12@; font-size:10px; font-weight:600; border:0; background:transparent; padding:0 4px; }
)"), dark);
}

/// Dialogs and tool windows, built from the ribbon's pieces: raised cards, flat tabs with an amber bar, soft buttons.
QString DialogStyle(bool dark) {
  return QtApplyTheme(QString::fromLatin1(R"(
    QGroupBox, QFrame[card="true"] { %1 }
    QGroupBox { margin-top:0; padding:25px 10px 9px 10px; font-weight:600; color:@n19@; }
    QGroupBox[title=""] { padding-top:9px; }
    QGroupBox::title { subcontrol-origin:padding; subcontrol-position:top left; left:0; padding:6px 10px 0 10px; color:@n16/15@; background:transparent; font-size:11px; font-weight:600; }
    QGroupBox QGroupBox { background:@n3/2@; border-color:@n5/4@; }
    QTabBar::tab:top { background:transparent; color:@n14@; border:0; border-bottom:2px solid transparent; border-radius:0; padding:5px 13px; margin-right:2px; font-weight:500; }
    QTabBar::tab:top:selected { background:qlineargradient(x1:0,y1:0,x2:0,y2:1,stop:0 transparent,stop:1 @selection@); color:@n20@; border:0; border-bottom:2px solid @strong@; font-weight:600; }
    QTabBar::tab:top:hover:!selected { background:@n5/3@; color:@n19@; border:0; border-bottom:2px solid @n8/6@; }
    QMessageBox QLabel#qt_msgbox_label { padding:10px 12px 8px 4px; }
    QMessageBox QLabel#qt_msgboxex_icon_label { padding:8px 4px 8px 8px; }
    QLabel[dialogTitle="true"] { color:@n20@; font-size:17px; font-weight:600; background:transparent; }
    QScrollArea#projectFormScroll, QWidget#projectFormBody { background:transparent; border:0; }
    QLabel#projectFormHeading { font-size:12px; font-weight:600; background:transparent; }
    QLabel#projectFormHint { font-size:11px; background:transparent; }
    QLabel#projectFormFileName { font-weight:600; background:transparent; }
    QFrame#projectFormDrop { border:1px dashed @n8/7@; border-radius:6px; background:transparent; }
    QFrame#projectFormDrop[over="true"] { border-color:@strong@; background:@selection@; }
    QToolButton#turnoverLogo { color:@n18@; background:@n4/1@; border:1px solid @n6/4@; border-radius:5px; padding:3px 8px; font-size:12px; }
    QToolButton#turnoverLogo:hover { background:@n5/1@; border-color:@n8/8@; }
    QToolButton#turnoverLogo:focus { border-color:@strong@; }
    QToolButton#turnoverLogo::menu-indicator { image:none; width:0; }
    QToolButton#turnoverSheets { color:@n18@; background:@n4/1@; border:1px solid @n6/4@; border-radius:5px; padding:2px 16px 2px 8px; font-size:12px; }
    QToolButton#turnoverSheets:hover { background:@n5/1@; border-color:@n8/8@; }
    QToolButton#turnoverSheets:focus { border-color:@strong@; }
    QToolButton#turnoverSheets::menu-indicator { subcontrol-origin:padding; subcontrol-position:right center; right:4px; width:8px; height:8px; }
    QFrame#projectFormFooter { background:transparent; border:0; border-top:1px solid @n6/4@; }
    QLabel[cardTitle="true"] { color:@n16/15@; font-size:11px; font-weight:600; background:transparent; }
    QLabel[tone="secondary"] { color:@n13@; }
    QLabel[tone="warning"] { color:@warn@; }
    QLabel[tone="error"] { color:%2; }
    QLabel[tone="good"] { color:%3; }
)").arg(QtCardRules(dark), QtErrorText(dark), dark ? "#7fd1a0" : "#1e7e45"), dark);
}

/// The command line and its log: a raised card as in the ribbon, floating over the drawing.
QString CommandLineStyle(bool dark) {
  return QtApplyTheme(QString::fromLatin1(R"(
    #commandRow { %1 }
    #commandRow { border-radius:8px; }
    #commandRow[focused="true"] { border-color:@strong@; }
    #commandRecent { background:@n3/1@; border:1px solid @n5/4@; border-radius:8px; padding:6px 11px; font-size:11px; }
    #commandHint { background:transparent; border-bottom:1px solid @n6/3@; }
    #commandInstruction { color:@n19@; background:transparent; font-size:12px; }
    #commandNotes { color:@n12@; background:transparent; font-size:11px; }
    #commandBadge { color:@link@; background:transparent; font-size:11px; font-weight:700; padding-right:3px; }
    #commandTransparentSep { color:@n11@; background:transparent; font-size:11px; font-weight:700; padding:0 2px; }
    #commandTransparentBadge { color:@strong@; background:@selection@; border:1px solid @edge@; border-radius:4px; font-size:11px; font-weight:700; padding:1px 6px; }
    #commandIcon, #commandDragGrip, #commandResizeGrip { background:transparent; }
    #commandInput { background:transparent; border:0; color:@n19@; padding:3px 4px; font-size:13px; selection-background-color:@fill@; }
    #commandInput:hover, #commandInput:focus { background:transparent; border:0; }
    #commandRow QToolButton { background:transparent; border:1px solid transparent; border-radius:5px; padding:0; color:@n14@; }
    #commandRow QToolButton:hover { background:@n6/3@; border-color:@n7/4@; color:@n19@; }
    #commandRow QToolButton:pressed { background:@tint@; border-color:@edge@; }
    #commandRow QToolButton::menu-indicator { image:none; width:0; }
    #commandRow QToolButton#commandLogCopy { padding:1px 8px; font-size:11px; }
    #commandLogPanel { background:transparent; border-bottom:1px solid @n6/3@; }
    #commandLogHeader { background:transparent; border-bottom:1px solid @n6/3@; }
    #commandLogTitle { color:@n17/16@; background:transparent; font-size:11px; font-weight:600; }
    #commandConsole { background:@n2/1@; color:@n15/14@; border:0; border-radius:0; padding:5px 8px; selection-background-color:@fill@; }
    #promptChip { color:@n17/16@; background:@n6/2@; border:1px solid @n7/4@; border-radius:5px; padding:1px 7px 2px 7px; font-size:11px; }
    #promptChip[clickable="true"]:hover, #promptChip[clickable="true"]:focus { color:@n19@; background:@tint@; border-color:@strong@; }
)").arg(QtCardRules(dark)), dark);
}

QString WindowChromeStyle(bool dark) {
  return QtApplyTheme(QString::fromLatin1(R"(
    #editorTitleBar QToolButton { background:transparent; color:@n18@; border:1px solid transparent; border-radius:5px; padding:0; }
    #editorTitleBar QToolButton:hover { background:@n5/4@; border-color:@n7/5@; color:@n20@; }
    #editorTitleBar QToolButton:pressed, #editorTitleBar QToolButton:open { background:@selection@; border-color:@edge@; }
    #editorTitleBar QToolButton:focus { border-color:@strong@; }
    #editorTitleBar #applicationMenu { background:transparent; color:@n20@; padding:0 20px 0 5px; font-size:14px; font-weight:700; }
    #editorTitleBar #applicationMenu:hover, #editorTitleBar #applicationMenu:open { background:@n5/3@; border-color:@edge@; }
    #applicationMenu::menu-indicator { subcontrol-origin:padding; subcontrol-position:right center; right:7px; width:8px; height:8px; image:url(%1/resources/icons/spin_down_%2.svg); }
    #titleQuickDivider { background:@n6/5@; border:0; }
    #titleActiveDrawing { color:@n17@; font-size:12px; font-weight:600; }
    #titleBranch { color:@n14/13@; padding-right:8px; font-size:11px; }
    #windowBrandTitle { color:@n19@; font-size:13px; font-weight:600; background:transparent; }
    #editorTitleBar #windowClose:hover { background:#c42b1c; color:white; border-color:#c42b1c; }
  )").arg(QApplication::applicationDirPath(), dark ? "dark" : "light"), dark);
}
} // namespace

void ApplyQtAppearance(QApplication& app, bool light) {
  app.setAttribute(Qt::AA_DontUseNativeDialogs);
  app.setStyle(new CompactStyle);
  InstallWindowPlacement();
  InstallWindowChrome();
  InstallWheelNeedsFocus();
  InstallWidgetPolish();
  app.setFont(QFont("Segoe UI", 9));
  app.setProperty("defaultQtStyle", true);
  app.setProperty("cadLightTheme", light);
  if (light) {
  // Explicit light roles keep Fusion light even when Windows uses dark mode.
  QPalette palette(QColor(QtNeutral(false, 2)));
  palette.setColor(QPalette::Window, QColor(QtNeutral(false, 2)));
  palette.setColor(QPalette::WindowText, QColor(QtNeutral(false, 19)));
  palette.setColor(QPalette::Base, QColor(QtNeutral(false, 1)));
  palette.setColor(QPalette::AlternateBase, QColor(QtNeutral(false, 2)));
  palette.setColor(QPalette::Text, QColor(QtNeutral(false, 19)));
  palette.setColor(QPalette::Button, QColor(QtNeutral(false, 2)));
  palette.setColor(QPalette::ButtonText, QColor(QtNeutral(false, 19)));
  palette.setColor(QPalette::Highlight, QColor(QtAccentFor(false).fill));
  palette.setColor(QPalette::HighlightedText, Qt::white);
  palette.setColor(QPalette::Link, QColor(QtAccentFor(false).link));
  palette.setColor(QPalette::PlaceholderText, QColor(QtNeutral(false, 13)));
  palette.setColor(QPalette::ToolTipBase, QColor("#ffffe1"));
  palette.setColor(QPalette::ToolTipText, Qt::black);
  palette.setColor(QPalette::Disabled, QPalette::Text, QColor(QtNeutral(false, 13)));
  palette.setColor(QPalette::Disabled, QPalette::WindowText, QColor(QtNeutral(false, 13)));
  palette.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(QtNeutral(false, 13)));
  palette.setColor(QPalette::Disabled, QPalette::Highlight, QColor(QtNeutral(false, 4)));
  palette.setColor(QPalette::Disabled, QPalette::HighlightedText, QColor(QtNeutral(false, 11)));
  app.setPalette(palette);
  app.setStyleSheet(QtApplyTheme(QString::fromLatin1(R"(
    QDialog, QMessageBox { background:@n2@; color:@n19@; }
    QMainWindow::separator { background:@n5@; width:3px; height:3px; }
    QMainWindow#GoSurveyQtEditor::separator { background:@n4@; border-left:1px solid @n1@; border-right:1px solid @n6@; border-top:1px solid @n1@; border-bottom:1px solid @n6@; width:4px; height:4px; }
    QToolBar { border:0; spacing:1px; padding:0; background:@n3@; }
    QToolBar#ribbonBar { background:@n2@; border-top:1px solid @n4@; border-bottom:1px solid @n5@; }
    QToolButton { border:1px solid transparent; border-radius:6px; padding:2px 5px; }
    QToolButton:hover { background:@n2@; border-color:@n5@; }
    QToolButton:pressed, QToolButton:checked { background:@selection@; border-color:@strong@; color:@n19@; }
    QToolButton:focus { border:1px solid @strong@; }
    #statusAnnotationScale { font-size:11px; padding:0 6px; min-height:20px; }
    #ribbonTabMenu, #ribbonCompactLayers { background:@n1@; color:@n18@; border:1px solid @n5@; border-radius:5px; padding:1px 9px; font-size:11px; font-weight:500; }
    #ribbonTabMenu:hover, #ribbonCompactLayers:hover { background:@n2@; border-color:@n8@; }
    QGroupBox QLabel, QGroupBox QCheckBox, QGroupBox QRadioButton { background:transparent; }
    QTabWidget::pane { border:1px solid @n4@; border-radius:6px; background:@n1@; top:-1px; }
    QTabBar::tab { background:@n3@; color:@n14@; border:1px solid @n4@; border-bottom:2px solid transparent; border-top-left-radius:5px; border-top-right-radius:5px; padding:4px 12px; margin-right:2px; font-weight:500; }
    QTabBar::tab:selected { background:@n1@; color:@n19@; border-color:@n5@; border-bottom:2px solid @strong@; font-weight:600; }
    QTabBar::tab:hover:!selected { background:@n2@; color:@n19@; border-color:@n5@; }
    QTabBar::tab:right { border-radius:0 5px 5px 0; border-bottom:1px solid @n4@; border-left:2px solid transparent; padding:10px 4px; margin-right:0; margin-bottom:2px; }
    QTabBar::tab:right:selected { background:@n1@; color:@n19@; border-color:@n5@; border-left:2px solid @strong@; font-weight:600; }
    QTabBar::tab:left { border-radius:5px 0 0 5px; border-bottom:1px solid @n4@; border-right:2px solid transparent; padding:10px 4px; margin-right:0; margin-bottom:2px; }
    QTabBar::tab:left:selected { background:@n1@; color:@n19@; border-color:@n5@; border-right:2px solid @strong@; font-weight:600; }
    #drawingTabs::tab { padding:1px 8px; }
    #drawingTabRow { background:@n2@; border-top:1px solid @n4@; border-bottom:1px solid @n5@; }
    QTabBar#drawingTabs { background:transparent; qproperty-drawBase:0; qproperty-expanding:0; }
    QTabBar#drawingTabs::tab { background:transparent; border:0; margin:0; padding:0 16px; }
    QTabBar#drawingTabs::tab:selected, QTabBar#drawingTabs::tab:hover { background:transparent; border:0; }
    QToolButton#drawingTabClose { color:@n16@; font-size:16px; background:transparent; border:0; padding:0; border-radius:3px; }
    QToolButton#drawingTabClose:hover, QToolButton#drawingTabClose:focus { color:@n19@; background:@n6@; }
    QToolButton#drawingTabNew { color:@n12@; font-size:15px; font-weight:500; border:1px solid transparent; border-radius:4px; padding:0; margin-left:2px; }
    QToolButton#drawingTabNew:hover { color:@strong@; background:@n3@; border-color:@n4@; }
    QToolButton#manageLayoutsButton { color:@n12@; border:1px solid transparent; border-radius:4px; padding:0; background:transparent; }
    QToolButton#manageLayoutsButton:hover { color:@n19@; background:@n3@; border-color:@n4@; }
    #paperSpaceBar { background:transparent; border:0; }
    #paperSpaceTabs::tab { padding:1px 10px; min-height:18px; }
    QDockWidget#propertiesDock, QDockWidget#toolspaceDock, QDockWidget#surveyReports, QDockWidget#layerManagerDock, QDockWidget#alignmentLayoutDock { background:@n1@; border:1px solid @n5@; border-top-color:@n1@; border-left-color:@n2@; border-radius:5px; }
    QLabel#viewportObjectHoverCard { background:@n1@; border:1px solid @n5@; border-radius:6px; }
    QDockWidget::title { background:qlineargradient(x1:0,y1:0,x2:0,y2:1,stop:0 @n2@,stop:1 @n3@); border:1px solid @n4@; padding:5px 10px; color:@n19@; font-weight:600; }
    QDockWidget#propertiesDock::title, QDockWidget#toolspaceDock::title, QDockWidget#surveyReports::title, QDockWidget#layerManagerDock::title, QDockWidget#alignmentLayoutDock::title { border-radius:5px 5px 0 0; }
    QTreeView, QTableView, QTableWidget, QListView, QListWidget { background:@n1@; alternate-background-color:@n2@; color:@n19@; border:1px solid @n4@; border-radius:6px; outline:0; gridline-color:@n3@; selection-background-color:@selection@; selection-color:@n19@; }
    QTreeView::item, QListView::item, QListWidget::item { min-height:20px; padding:2px 6px; border-radius:4px; }
    QTreeView::item:hover:!selected, QListView::item:hover:!selected, QListWidget::item:hover:!selected { background:rgba(34, 37, 45,8); }
    QTreeView::item:selected, QListView::item:selected, QListWidget::item:selected { background:@selection@; color:@n19@; }
    QTableView::item, QTableWidget::item { padding:2px 6px; }
    QTableView::item:selected, QTableWidget::item:selected { background:@selection@; color:@n19@; }
    QHeaderView::section { background:@n2@; border:0; border-right:1px solid @n4@; border-bottom:1px solid @n4@; padding:4px 7px; color:@n15@; font-size:11px; font-weight:600; }
    QLineEdit, QPlainTextEdit, QTextEdit { background:@n1@; color:@n19@; border:1px solid @n5@; border-radius:6px; padding:3px 8px; min-height:22px; selection-background-color:@fill@; selection-color:white; }
    QAbstractSpinBox { background:@n1@; color:@n19@; border:1px solid @n5@; border-radius:6px; padding:3px 24px 3px 8px; min-height:22px; selection-background-color:@fill@; selection-color:white; }
    QLineEdit:hover, QAbstractSpinBox:hover, QPlainTextEdit:hover, QTextEdit:hover { border-color:@n8@; }
    QComboBox { background:@n1@; color:@n19@; border:1px solid @n5@; border-radius:6px; padding:3px 24px 3px 8px; min-height:22px; selection-background-color:@fill@; selection-color:white; }
    QComboBox:hover { background:@n1@; border-color:@n8@; }
    QComboBox:on, QComboBox:focus { background:@n1@; border:1px solid @strong@; }
    QFrame#comboPopupFrame { background:transparent; border:0; }
    QComboBox QAbstractItemView { background:@n1@; color:@n19@; border:1px solid @n5@; border-radius:6px; padding:4px; outline:0; selection-background-color:transparent; selection-color:@n19@; }
    QComboBox QAbstractItemView::item { min-height:24px; padding:3px 10px; border:1px solid transparent; border-radius:4px; margin:1px 0; }
    QComboBox QAbstractItemView::item:hover { background:rgba(34, 37, 45,10); color:@n20@; }
    QComboBox QAbstractItemView::item:selected { background:@selection@; color:@n19@; border:1px solid @edge@; }
    QComboBox QAbstractItemView QScrollBar:vertical { background:transparent; width:7px; margin:4px 1px 4px 0; }
    QComboBox QAbstractItemView QScrollBar::handle:vertical { background:@scroll@; min-height:24px; border-radius:3px; margin:0; }
    QComboBox QAbstractItemView QScrollBar::handle:vertical:hover { background:@scrollHover@; }
    QComboBox QAbstractItemView QScrollBar::add-line:vertical, QComboBox QAbstractItemView QScrollBar::sub-line:vertical, QComboBox QAbstractItemView QScrollBar::add-page:vertical, QComboBox QAbstractItemView QScrollBar::sub-page:vertical { background:transparent; height:0; }
    QLineEdit:focus, QAbstractSpinBox:focus, QPlainTextEdit:focus, QTextEdit:focus { border:1px solid @strong@; }
    QTextEdit[readOnly="true"]:focus, QPlainTextEdit[readOnly="true"]:focus, QTableWidget:focus, QTableView:focus, QTreeView:focus, QListWidget:focus { border:1px solid @n9@; }
    QLineEdit:disabled, QComboBox:disabled, QAbstractSpinBox:disabled, QPlainTextEdit:disabled, QTextEdit:disabled { background:@n2@; color:@n10@; border-color:@n4@; }
    QPushButton { background:qlineargradient(x1:0,y1:0,x2:0,y2:1,stop:0 @n1@,stop:1 @n2@); color:@n19@; border:1px solid @n5@; border-radius:6px; padding:4px 12px; min-height:20px; font-size:12px; font-weight:500; }
    QPushButton:hover { background:@n1@; border-color:@n8@; color:@n20@; }
    QPushButton:focus { border-color:@strong@; }
    QPushButton:pressed, QPushButton:checked { background:@selection@; border-color:@strong@; color:@n19@; }
    QPushButton:flat { background:transparent; border-color:transparent; }
    QPushButton:flat:hover { background:@n2@; border-color:@n4@; }
    QDialogButtonBox QPushButton:default, QPushButton#settingsOk, QPushButton#pdfAttachConfirm, QPushButton[primaryAction="true"], QPushButton[primary="true"] { background:@fill@; color:@n1@; border:1px solid @strong@; font-weight:600; }
    QDialogButtonBox QPushButton:default:hover, QPushButton#settingsOk:hover, QPushButton#pdfAttachConfirm:hover, QPushButton[primaryAction="true"]:hover, QPushButton[primary="true"]:hover { background:@fillHover@; border-color:@strong@; color:@n1@; }
    QDialogButtonBox QPushButton:default:pressed, QPushButton#settingsOk:pressed, QPushButton#pdfAttachConfirm:pressed, QPushButton[primaryAction="true"]:pressed, QPushButton[primary="true"]:pressed { background:@fillPressed@; color:@n1@; }
    QPushButton:disabled, QDialogButtonBox QPushButton:default:disabled, QPushButton[primaryAction="true"]:disabled, QPushButton[primary="true"]:disabled { background:@n2@; color:@n9@; border-color:@n4@; font-weight:500; }
    QAbstractItemView::indicator { width:14px; height:14px; border-radius:3px; border:1px solid @n8@; background:@n1@; }
    QAbstractItemView::indicator:hover { border-color:@strong@; }
    QAbstractItemView::indicator:checked { background:@fill@; border-color:@strong@; }
    QCheckBox, QRadioButton { color:@n18@; spacing:6px; }
    QRadioButton::indicator { width:14px; height:14px; border:1px solid @n7@; border-radius:7px; background:@n1@; }
    QRadioButton::indicator:hover { border-color:@strong@; }
    QRadioButton::indicator:checked { width:8px; height:8px; border:4px solid @strong@; background:@n1@; }
    QProgressBar { background:@n3@; color:@n19@; border:1px solid @n4@; border-radius:6px; text-align:center; min-height:14px; font-size:11px; }
    QProgressBar::chunk { background:@fill@; border-radius:5px; }
    QSlider::groove:horizontal { height:4px; background:@n4@; border-radius:2px; }
    QSlider::sub-page:horizontal { background:@strong@; border-radius:2px; }
    QSlider::handle:horizontal { width:12px; height:12px; margin:-4px 0; border-radius:6px; background:@n1@; border:2px solid @strong@; }
    QScrollBar:vertical { background:transparent; width:8px; margin:2px 1px; }
    QScrollBar::handle:vertical { background:@scroll@; min-height:28px; border-radius:3px; margin:0; }
    QScrollBar::handle:vertical:hover { background:@scrollHover@; }
    QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical, QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background:transparent; height:0; }
    QScrollBar:horizontal { background:transparent; height:8px; margin:1px 2px; }
    QScrollBar::handle:horizontal { background:@scroll@; min-width:28px; border-radius:3px; margin:0; }
    QScrollBar::handle:horizontal:hover { background:@scrollHover@; }
    QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal, QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background:transparent; width:0; }
    QSplitter::handle { background:@n4@; }
    QStatusBar { background:@n2@; border-top:1px solid @n5@; padding:0 10px 0 4px; min-height:28px; }
    QStatusBar QLabel#statusCoordinates { padding:0 8px 0 12px; }
    QStatusBar::item { border:0; }
    QStatusBar QLabel { color:@n17@; font-size:11px; }
    QStatusBar QToolButton[draftingMode="true"] { background:transparent; color:@n13@; border:1px solid transparent; border-radius:6px; padding:0 8px; min-height:22px; margin:0 1px; font-size:11px; font-weight:500; }
    QStatusBar QToolButton[draftingMode="true"]:hover { background:@n3@; border-color:transparent; color:@n19@; }
    QStatusBar QToolButton[draftingMode="true"]:checked { background:@selection@; border-color:transparent; color:@n19@; font-weight:600; }
    QToolTip { background:@n1@; color:@n19@; border:1px solid @n5@; border-radius:6px; padding:4px 8px; }
    QMenu { background:@n1@; color:@n19@; border:1px solid @n5@; border-radius:6px; padding:5px; }
    QMenu::item { padding:5px 24px 5px 24px; border:1px solid transparent; border-radius:4px; margin:1px 0; background:transparent; }
    QMenu::item:disabled { color:@n9@; background:transparent; border-color:transparent; }
    QMenu::item:selected { background:@selection@; color:@n19@; border:1px solid @edge@; }
    QMenu::separator { height:1px; background:@n3@; margin:5px 8px; }
    QMenu::icon { padding-left:6px; }
    QMenu::indicator { width:13px; height:13px; left:6px; border-radius:3px; border:1px solid @n6@; background:@n1@; }
    QMenu::indicator:checked { background:@fill@; border-color:@strong@; }
    QMenu::indicator:exclusive:checked { border-radius:6px; background:@strong@; border:3px solid @selection@; }
  )") + WindowChromeStyle(false) + RibbonStyle(false) + DialogStyle(false) + CommandLineStyle(false) + StartPageStyle(false) + QtInputSubcontrolStyle(false) +
      QtTabCloseButtonStyle(false) + QtCheckBoxIndicatorStyle(false), false));
  } else {
  // Graphite surfaces with topo-line amber interaction states (REQ-436); see QtTheme.hpp.
  QPalette palette(QColor(QtNeutral(true, 3)));
  palette.setColor(QPalette::Window, QColor(QtNeutral(true, 3)));
  palette.setColor(QPalette::WindowText, QColor(QtNeutral(true, 19)));
  palette.setColor(QPalette::Base, QColor(QtNeutral(true, 2)));
  palette.setColor(QPalette::AlternateBase, QColor(QtNeutral(true, 4)));
  palette.setColor(QPalette::Text, QColor(QtNeutral(true, 19)));
  palette.setColor(QPalette::Light, QColor(QtNeutral(true, 7)));
  palette.setColor(QPalette::Midlight, QColor(QtNeutral(true, 6)));
  palette.setColor(QPalette::Mid, QColor(QtNeutral(true, 5)));
  palette.setColor(QPalette::Dark, QColor(QtNeutral(true, 2)));
  palette.setColor(QPalette::Shadow, QColor(QtNeutral(true, 1)));
  palette.setColor(QPalette::PlaceholderText, QColor(QtNeutral(true, 14)));
  palette.setColor(QPalette::Button, QColor(QtNeutral(true, 5)));
  palette.setColor(QPalette::ButtonText, QColor(QtNeutral(true, 19)));
  palette.setColor(QPalette::Highlight, QColor(QtAccentFor(true).fill));
  palette.setColor(QPalette::HighlightedText, Qt::white);
  palette.setColor(QPalette::Link, QColor(QtAccentFor(true).link));
  palette.setColor(QPalette::ToolTipBase, QColor(QtNeutral(true, 5)));
  palette.setColor(QPalette::ToolTipText, QColor(QtNeutral(true, 19)));
  palette.setColor(QPalette::Disabled, QPalette::Text, QColor(QtNeutral(true, 13)));
  palette.setColor(QPalette::Disabled, QPalette::WindowText, QColor(QtNeutral(true, 13)));
  palette.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(QtNeutral(true, 13)));
  palette.setColor(QPalette::Disabled, QPalette::Highlight, QColor(QtNeutral(true, 6)));
  palette.setColor(QPalette::Disabled, QPalette::HighlightedText, QColor(QtNeutral(true, 13)));
  app.setPalette(palette);
  app.setStyleSheet(QtApplyTheme(QString::fromLatin1(R"(
    QDialog, QMessageBox { background:@n3@; color:@n19@; }
    QMainWindow::separator { background:@n6@; width:3px; height:3px; }
    QMainWindow#GoSurveyQtEditor::separator { background:@n5@; border-left:1px solid @n8@; border-right:1px solid @n2@; border-top:1px solid @n8@; border-bottom:1px solid @n2@; width:4px; height:4px; }
    QToolBar { border:0; spacing:1px; padding:0; background:@n2@; }
    QToolButton { border:1px solid transparent; border-radius:6px; padding:2px 5px; }
    QToolButton:hover { background:@n5@; border-color:@n7@; }
    QToolButton:pressed, QToolButton:checked { background:@selection@; border-color:@strong@; color:#fff8f0; }
    #ribbonBar { background:@n3@; border-top:1px solid @n5@; border-bottom:1px solid @n5@; }
    #statusAnnotationScale { font-size:11px; padding:0 6px; min-height:20px; }
    #ribbonTabMenu, #ribbonCompactLayers { background:@n4@; color:@n18@; border:1px solid @n6@; border-radius:5px; padding:1px 9px; font-size:11px; font-weight:500; }
    #ribbonTabMenu:hover, #ribbonCompactLayers:hover { background:@n5@; border-color:@n7@; }
    QGroupBox QLabel, QGroupBox QCheckBox, QGroupBox QRadioButton { background:transparent; }
    QTabWidget::pane { border:1px solid @n5@; border-radius:6px; background:@n3@; top:-1px; }
    QTabBar::tab { background:@n3@; color:@n13@; border:1px solid @n5@; border-bottom:2px solid transparent; border-top-left-radius:5px; border-top-right-radius:5px; padding:4px 12px; margin-right:2px; font-weight:500; }
    QTabBar::tab:selected { background:@n4@; color:@n19@; border-color:@n6@; border-bottom:2px solid @strong@; font-weight:600; }
    QTabBar::tab:hover:!selected { background:@n4@; color:@n18@; border-color:@n6@; }
    QTabBar::tab:right { border-radius:0 5px 5px 0; border-bottom:1px solid @n5@; border-left:2px solid transparent; padding:10px 4px; margin-right:0; margin-bottom:2px; }
    QTabBar::tab:right:selected { background:@n4@; color:@n19@; border-color:@n6@; border-left:2px solid @strong@; font-weight:600; }
    QTabBar::tab:left { border-radius:5px 0 0 5px; border-bottom:1px solid @n5@; border-right:2px solid transparent; padding:10px 4px; margin-right:0; margin-bottom:2px; }
    QTabBar::tab:left:selected { background:@n4@; color:@n19@; border-color:@n6@; border-right:2px solid @strong@; font-weight:600; }
    #drawingTabRow { background:@n3@; border-top:1px solid @n5@; border-bottom:1px solid @n6@; }
    QTabBar#drawingTabs { background:transparent; qproperty-drawBase:0; qproperty-expanding:0; }
    QTabBar#drawingTabs::tab { background:transparent; border:0; margin:0; padding:0 16px; }
    QTabBar#drawingTabs::tab:selected, QTabBar#drawingTabs::tab:hover { background:transparent; border:0; }
    QToolButton#drawingTabClose { color:@n18@; font-size:16px; background:transparent; border:0; padding:0; border-radius:3px; }
    QToolButton#drawingTabClose:hover, QToolButton#drawingTabClose:focus { color:white; background:@n9@; }
    QToolButton#drawingTabNew { color:@n12@; font-size:15px; font-weight:500; border:1px solid transparent; border-radius:4px; padding:0; margin-left:2px; }
    QToolButton#drawingTabNew:hover { color:@strong@; background:@n4@; border-color:@n6@; }
    QToolButton#manageLayoutsButton { color:@n12@; border:1px solid transparent; border-radius:4px; padding:0; background:transparent; }
    QToolButton#manageLayoutsButton:hover { color:@n19@; background:@n4@; border-color:@n6@; }
    #paperSpaceBar { background:transparent; border:0; }
    #paperSpaceTabs::tab { padding:1px 10px; min-height:18px; }
    QDockWidget { background:@n3@; border:1px solid @n6@; }
    QDockWidget#propertiesDock, QDockWidget#toolspaceDock, QDockWidget#surveyReports, QDockWidget#layerManagerDock, QDockWidget#alignmentLayoutDock { background:@n3@; border:1px solid @n6@; border-top-color:@n8@; border-left-color:@n7@; border-radius:5px; }
    QLabel#viewportObjectHoverCard { background:@n3@; border:1px solid @n6@; border-radius:6px; }
    QDockWidget::title { background:qlineargradient(x1:0,y1:0,x2:0,y2:1,stop:0 @n4@,stop:1 @n3@); border:0; border-bottom:1px solid @n5@; padding:5px 10px; color:@n19@; font-weight:600; }
    QDockWidget#propertiesDock::title, QDockWidget#toolspaceDock::title, QDockWidget#surveyReports::title, QDockWidget#layerManagerDock::title, QDockWidget#alignmentLayoutDock::title { border-radius:5px 5px 0 0; }
    QTreeView, QTableView, QTableWidget, QListView, QListWidget { background:@n2@; alternate-background-color:@n3@; color:@n19@; border:1px solid @n5@; border-radius:6px; outline:0; gridline-color:@n5@; selection-background-color:@selection@; selection-color:#fff8f0; }
    QTreeView::item, QListView::item, QListWidget::item { min-height:20px; padding:2px 6px; border-radius:4px; }
    QTreeView::item:hover:!selected, QListView::item:hover:!selected, QListWidget::item:hover:!selected { background:rgba(255,255,255,10); }
    QTreeView::item:selected, QListView::item:selected, QListWidget::item:selected { background:@selection@; color:#fff8f0; }
    QTableView::item, QTableWidget::item { padding:2px 6px; }
    QTableView::item:selected, QTableWidget::item:selected { background:@selection@; color:#fff8f0; }
    QHeaderView::section { background:@n4@; border:0; border-right:1px solid @n5@; border-bottom:1px solid @n6@; padding:4px 7px; color:@n17@; font-size:11px; font-weight:600; }
    QLineEdit, QPlainTextEdit, QTextEdit { background:@n2@; color:@n19@; border:1px solid @n6@; border-radius:6px; padding:3px 8px; min-height:22px; selection-background-color:@fill@; selection-color:white; }
    QAbstractSpinBox { background:@n2@; color:@n19@; border:1px solid @n6@; border-radius:6px; padding:3px 24px 3px 8px; min-height:22px; selection-background-color:@fill@; selection-color:white; }
    QLineEdit:hover, QAbstractSpinBox:hover, QPlainTextEdit:hover, QTextEdit:hover { border-color:@n8@; }
    QComboBox { background:@n3@; color:@n19@; border:1px solid @n6@; border-radius:6px; padding:3px 24px 3px 8px; min-height:22px; selection-background-color:@fill@; selection-color:white; }
    QComboBox:hover { background:@n4@; border-color:@n8@; }
    QComboBox:on, QComboBox:focus { background:@n3@; border:1px solid @strong@; }
    QFrame#comboPopupFrame { background:transparent; border:0; }
    QComboBox QAbstractItemView { background:@n3@; color:@n18@; border:1px solid @n6@; border-radius:6px; padding:4px; outline:0; selection-background-color:transparent; selection-color:#fff8f0; }
    QComboBox QAbstractItemView::item { min-height:24px; padding:3px 10px; border:1px solid transparent; border-radius:4px; margin:1px 0; }
    QComboBox QAbstractItemView::item:hover { background:rgba(255,255,255,14); color:@n19@; }
    QComboBox QAbstractItemView::item:selected { background:@selection@; color:#fff8f0; border:1px solid @edge@; }
    QComboBox QAbstractItemView QScrollBar:vertical { background:transparent; width:7px; margin:4px 1px 4px 0; }
    QComboBox QAbstractItemView QScrollBar::handle:vertical { background:@scroll@; min-height:24px; border-radius:3px; margin:0; }
    QComboBox QAbstractItemView QScrollBar::handle:vertical:hover { background:@scrollHover@; }
    QComboBox QAbstractItemView QScrollBar::add-line:vertical, QComboBox QAbstractItemView QScrollBar::sub-line:vertical, QComboBox QAbstractItemView QScrollBar::add-page:vertical, QComboBox QAbstractItemView QScrollBar::sub-page:vertical { background:transparent; height:0; }
    QLineEdit:focus, QAbstractSpinBox:focus, QPlainTextEdit:focus, QTextEdit:focus { border:1px solid @strong@; }
    QTextEdit[readOnly="true"]:focus, QPlainTextEdit[readOnly="true"]:focus, QTableWidget:focus, QTableView:focus, QTreeView:focus, QListWidget:focus { border:1px solid @n9@; }
    QLineEdit:disabled, QComboBox:disabled, QAbstractSpinBox:disabled, QPlainTextEdit:disabled, QTextEdit:disabled { background:@n3@; color:@n11@; border-color:@n5@; }
    QPushButton { background:qlineargradient(x1:0,y1:0,x2:0,y2:1,stop:0 @n6@,stop:1 @n5@); color:@n19@; border:1px solid @n7@; border-radius:6px; padding:4px 12px; min-height:20px; font-size:12px; font-weight:500; }
    QPushButton:hover { background:qlineargradient(x1:0,y1:0,x2:0,y2:1,stop:0 @n7@,stop:1 @n6@); border-color:@n9@; color:@n20@; }
    QPushButton:focus { border-color:@strong@; }
    QPushButton:pressed, QPushButton:checked { background:@selection@; border-color:@strong@; color:@onTint@; }
    QPushButton:flat { background:transparent; border-color:transparent; }
    QPushButton:flat:hover { background:@n5@; border-color:@n6@; }
    QDialogButtonBox QPushButton:default, QPushButton#settingsOk, QPushButton#pdfAttachConfirm, QPushButton[primaryAction="true"], QPushButton[primary="true"] { background:@fill@; color:@n20@; border:1px solid @strong@; font-weight:600; }
    QDialogButtonBox QPushButton:default:hover, QPushButton#settingsOk:hover, QPushButton#pdfAttachConfirm:hover, QPushButton[primaryAction="true"]:hover, QPushButton[primary="true"]:hover { background:@fillHover@; border-color:@link@; color:@n20@; }
    QDialogButtonBox QPushButton:default:pressed, QPushButton#settingsOk:pressed, QPushButton#pdfAttachConfirm:pressed, QPushButton[primaryAction="true"]:pressed, QPushButton[primary="true"]:pressed { background:@fillPressed@; color:@n20@; }
    QPushButton:disabled, QDialogButtonBox QPushButton:default:disabled, QPushButton[primaryAction="true"]:disabled, QPushButton[primary="true"]:disabled { background:@n4@; color:@n11@; border-color:@n5@; font-weight:500; }
    QAbstractItemView::indicator { width:14px; height:14px; border-radius:3px; border:1px solid @n8@; background:@n3@; }
    QAbstractItemView::indicator:hover { border-color:@strong@; }
    QAbstractItemView::indicator:checked { background:@fill@; border-color:@strong@; }
    QCheckBox, QRadioButton { color:@n18@; spacing:6px; }
    QRadioButton::indicator { width:14px; height:14px; border:1px solid @n8@; border-radius:7px; background:@n2@; }
    QRadioButton::indicator:hover { border-color:@strong@; }
    QRadioButton::indicator:checked { width:8px; height:8px; border:4px solid @strong@; background:#fff4e5; }
    QProgressBar { background:@n2@; color:@n19@; border:1px solid @n6@; border-radius:6px; text-align:center; min-height:14px; font-size:11px; }
    QProgressBar::chunk { background:@strong@; border-radius:5px; }
    QSlider::groove:horizontal { height:4px; background:@n5@; border-radius:2px; }
    QSlider::sub-page:horizontal { background:@strong@; border-radius:2px; }
    QSlider::handle:horizontal { width:12px; height:12px; margin:-4px 0; border-radius:6px; background:@n19@; border:2px solid @strong@; }
    QScrollBar:vertical { background:transparent; width:8px; margin:2px 1px; }
    QScrollBar::handle:vertical { background:@scroll@; min-height:28px; border-radius:3px; margin:0; }
    QScrollBar::handle:vertical:hover { background:@scrollHover@; }
    QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical, QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background:transparent; height:0; }
    QScrollBar:horizontal { background:transparent; height:8px; margin:1px 2px; }
    QScrollBar::handle:horizontal { background:@scroll@; min-width:28px; border-radius:3px; margin:0; }
    QScrollBar::handle:horizontal:hover { background:@scrollHover@; }
    QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal, QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background:transparent; width:0; }
    QSplitter::handle { background:@n5@; }
    QStatusBar { background:@n3@; border-top:1px solid @n5@; padding:0 10px 0 4px; min-height:28px; }
    QStatusBar QLabel#statusCoordinates { padding:0 8px 0 12px; }
    QStatusBar::item { border:0; }
    QStatusBar QLabel { color:@n17@; font-size:11px; }
    QStatusBar QToolButton[draftingMode="true"] { background:transparent; color:@n12@; border:1px solid transparent; border-radius:6px; padding:0 8px; min-height:22px; margin:0 1px; font-size:11px; font-weight:500; }
    QStatusBar QToolButton[draftingMode="true"]:hover { background:@n4@; border-color:transparent; color:@n19@; }
    QStatusBar QToolButton[draftingMode="true"]:checked { background:rgba(242,155,68,0.14); border-color:transparent; color:@n19@; font-weight:600; }
    QMenu { background:@n3@; color:@n19@; border:1px solid @n6@; border-radius:6px; padding:5px; }
    QMenu::item { padding:5px 24px 5px 24px; border:1px solid transparent; border-radius:4px; margin:1px 0; background:transparent; }
    QMenu::item:disabled { color:@n11@; background:transparent; border-color:transparent; }
    QMenu::item:selected { background:@selection@; color:#fff8f0; border:1px solid @edge@; }
    QMenu::separator { height:1px; background:@n5@; margin:5px 8px; }
    QMenu::icon { padding-left:6px; }
    QMenu::indicator { width:13px; height:13px; left:6px; border-radius:3px; border:1px solid @n7@; background:@n2@; }
    QMenu::indicator:checked { background:@fill@; border-color:@strong@; }
    QMenu::indicator:exclusive:checked { border-radius:6px; background:@strong@; border:3px solid @selection@; }
    QToolTip { background:@n3@; color:@n19@; border:1px solid @n6@; border-radius:6px; padding:4px 8px; }
  )") + WindowChromeStyle(true) + RibbonStyle(true) + DialogStyle(true) + CommandLineStyle(true) + StartPageStyle(true) + QtInputSubcontrolStyle(true) +
      QtTabCloseButtonStyle(true) + QtCheckBoxIndicatorStyle(true), true));
  }
}
